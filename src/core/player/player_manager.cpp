#include "core/player/player_manager.h"

#include "app/config.h"
#include "core/player/istream_extractor.h"

#include <QDateTime>
#include <QLoggingCategory>
#include <QUuid>

PlayerManager::PlayerManager(IPlayerBackendFactory& backendFactory, IStreamExtractor& extractor, const Config& config,
                             QObject* parent)
    : QObject(parent)
    , m_backendFactory(backendFactory)
    , m_extractor(extractor)
    , m_config(config)
{
    connect(&m_extractor, &IStreamExtractor::completed, this, &PlayerManager::onExtractionCompleted);
    connect(&m_extractor, &IStreamExtractor::failed, this, &PlayerManager::onExtractionFailed);
}

PlayerManager::~PlayerManager()
{
    for (auto& session : m_sessions) {
        if (!session->pendingRequestId.isEmpty()) {
            m_extractor.cancel(session->pendingRequestId);
        }
        if (session->backend) {
            QObject::disconnect(session->backend.get(), nullptr, this, nullptr);
            session->backend->release();
        }
    }
    m_sessions.clear();
}

OpenSessionResult PlayerManager::openChannel(const Channel& channel)
{
    const QString existing = sessionForChannel(channel.platformId, channel.platformChannelId);
    if (!existing.isEmpty()) {
        activate(existing);
        return {existing, false};
    }

    auto session = std::make_shared<PlayerSession>();
    session->number = m_nextSessionNumber++;
    session->id = QStringLiteral("ses_%1").arg(session->number);
    session->channel = channel;
    session->qualityId = m_config.playback.defaultQuality;
    session->state = PlaybackState::Resolving;

    IPlayerBackend* backend = m_backendFactory.create(nullptr);
    if (backend) {
        session->backend.reset(backend);
        connectBackend(*session);
        session->backend->setVolume(session->volume);
        session->backend->setMute(session->muted);
    }

    const QString sessionId = session->id;
    PlayerSession* raw = session.get();
    m_sessions.insert(sessionId, session);

    emit sessionCreated(sessionId);
    emit sessionStateChanged(sessionId);

    if (!raw->backend) {
        setError(*raw, QStringLiteral("The playback backend is not available."));
        return {sessionId, true};
    }

    beginExtraction(*raw, raw->qualityId);
    return {sessionId, true};
}

void PlayerManager::closeSession(const QString& sessionId)
{
    auto iterator = m_sessions.find(sessionId);
    if (iterator == m_sessions.end()) {
        return;
    }

    auto session = iterator.value();
    if (!session->pendingRequestId.isEmpty()) {
        m_extractor.cancel(session->pendingRequestId);
        session->pendingRequestId.clear();
    }

    // Erase the session first, then tell the view to destroy the render
    // context, and release the mpv instance only afterwards.
    m_sessions.erase(iterator);
    emit sessionRemoved(sessionId);

    if (session->backend) {
        QObject::disconnect(session->backend.get(), nullptr, this, nullptr);
        session->backend->release();
        session->backend.reset();
    }
}

void PlayerManager::pause(const QString& sessionId)
{
    PlayerSession* session = findSession(sessionId);
    if (!session || !session->backend) {
        return;
    }
    if (session->state != PlaybackState::Playing) {
        return;
    }

    session->backend->pause();
    setState(*session, PlaybackState::Paused);
}

void PlayerManager::stop(const QString& sessionId)
{
    PlayerSession* session = findSession(sessionId);
    if (!session || !session->backend) {
        return;
    }
    if (!isPlaybackActive(session->state) && session->state != PlaybackState::Resolving) {
        return;
    }

    // A stream that is still resolving must not start playing after a stop.
    if (!session->pendingRequestId.isEmpty()) {
        m_extractor.cancel(session->pendingRequestId);
        session->pendingRequestId.clear();
    }

    session->backend->stop();
    setState(*session, PlaybackState::Stopped);
}

void PlayerManager::play(const QString& sessionId)
{
    PlayerSession* session = findSession(sessionId);
    if (!session || !session->backend) {
        return;
    }

    if (session->state == PlaybackState::Error || session->state == PlaybackState::Unavailable
        || session->stream.playbackUrl.isEmpty()) {
        retry(sessionId);
        return;
    }

    if (session->state == PlaybackState::Resolving || session->state == PlaybackState::Starting) {
        return;
    }

    if (session->state == PlaybackState::Stopped || session->state == PlaybackState::Idle) {
        // A stopped backend has no file loaded, so resume by loading the cached
        // URL again unless it is stale.
        if (isStreamStale(session->stream)) {
            beginExtraction(*session, session->qualityId);
            return;
        }
        startPlayback(*session);
        return;
    }

    session->backend->play();
}

void PlayerManager::restart(const QString& sessionId)
{
    PlayerSession* session = findSession(sessionId);
    if (!session || !session->backend) {
        return;
    }

    // End the current playback immediately and resolve a fresh stream URL.
    session->backend->stop();
    beginExtraction(*session, session->qualityId);
}

void PlayerManager::setQuality(const QString& sessionId, const QString& qualityId)
{
    PlayerSession* session = findSession(sessionId);
    if (!session) {
        return;
    }

    const QString target = qualityId.isEmpty() ? QStringLiteral("best") : qualityId;
    if (target == session->qualityId && !session->stream.playbackUrl.isEmpty()
        && session->state != PlaybackState::Error) {
        return;
    }

    beginExtraction(*session, target);
}

void PlayerManager::setVolume(const QString& sessionId, int volume)
{
    PlayerSession* session = findSession(sessionId);
    if (!session) {
        return;
    }
    session->volume = qBound(0, volume, 150);
    if (session->backend) {
        session->backend->setVolume(session->volume);
    }
}

void PlayerManager::setMute(const QString& sessionId, bool muted)
{
    PlayerSession* session = findSession(sessionId);
    if (!session) {
        return;
    }
    session->muted = muted;
    if (session->backend) {
        session->backend->setMute(muted);
    }
}

void PlayerManager::retry(const QString& sessionId)
{
    PlayerSession* session = findSession(sessionId);
    if (!session) {
        return;
    }
    beginExtraction(*session, session->qualityId);
}

void PlayerManager::activate(const QString& sessionId)
{
    if (m_sessions.contains(sessionId)) {
        emit sessionActivated(sessionId);
    }
}

const PlayerSession* PlayerManager::session(const QString& sessionId) const
{
    return findSession(sessionId);
}

QStringList PlayerManager::sessionIds() const
{
    return m_sessions.keys();
}

QString PlayerManager::sessionForChannel(const QString& platformId, const QString& platformChannelId) const
{
    for (const auto& session : m_sessions) {
        if (session->channel.platformId.compare(platformId, Qt::CaseInsensitive) == 0
            && session->channel.platformChannelId == platformChannelId) {
            return session->id;
        }
    }
    return QString();
}

IPlayerBackend* PlayerManager::backend(const QString& sessionId) const
{
    const PlayerSession* found = findSession(sessionId);
    return found ? found->backend.get() : nullptr;
}

void PlayerManager::onExtractionCompleted(const QString& requestId, const Channel& channel, const StreamInfo& stream)
{
    PlayerSession* session = sessionForRequest(requestId);
    if (!session) {
        return;
    }
    if (!sameChannelIdentity(session->channel, channel)) {
        return;
    }

    session->pendingRequestId.clear();
    session->stream = stream;
    session->qualityId = stream.qualityId;
    session->error.clear();

    emit sessionStreamChanged(session->id);
    startPlayback(*session);
}

void PlayerManager::onExtractionFailed(const QString& requestId, const Channel& channel, const QString& message)
{
    PlayerSession* session = sessionForRequest(requestId);
    if (!session) {
        return;
    }
    if (!sameChannelIdentity(session->channel, channel)) {
        return;
    }

    session->pendingRequestId.clear();
    setError(*session, message);
}

PlayerSession* PlayerManager::findSession(const QString& sessionId)
{
    const auto iterator = m_sessions.find(sessionId);
    return iterator == m_sessions.end() ? nullptr : iterator.value().get();
}

const PlayerSession* PlayerManager::findSession(const QString& sessionId) const
{
    const auto iterator = m_sessions.constFind(sessionId);
    return iterator == m_sessions.constEnd() ? nullptr : iterator.value().get();
}

PlayerSession* PlayerManager::sessionForRequest(const QString& requestId)
{
    if (requestId.isEmpty()) {
        return nullptr;
    }
    for (const auto& session : m_sessions) {
        if (session->pendingRequestId == requestId) {
            return session.get();
        }
    }
    return nullptr;
}

void PlayerManager::connectBackend(PlayerSession& session)
{
    if (!session.backend) {
        return;
    }

    IPlayerBackend* backend = session.backend.get();
    PlayerSession* rawSession = &session;
    const QString sessionId = session.id;

    connect(backend, &IPlayerBackend::stateChanged, this, [this, rawSession, sessionId](PlaybackState state) {
        // While a new URL is being resolved, the backend still reports events
        // for the previous stream; they must not override the Resolving state.
        if (!rawSession->pendingRequestId.isEmpty()) {
            return;
        }
        if (state == PlaybackState::Playing) {
            rawSession->error.clear();
        }
        if (rawSession->state == state) {
            emit sessionStateChanged(sessionId);
            return;
        }
        setState(*rawSession, state);
    });

    connect(backend, &IPlayerBackend::errorOccurred, this, [this, rawSession, sessionId](const QString& message) {
        Q_UNUSED(sessionId);
        setError(*rawSession, message);
    });
}

void PlayerManager::beginExtraction(PlayerSession& session, const QString& qualityId)
{
    if (!session.backend) {
        setError(session, QStringLiteral("The playback backend is not available."));
        return;
    }

    if (!session.pendingRequestId.isEmpty()) {
        m_extractor.cancel(session.pendingRequestId);
        session.pendingRequestId.clear();
    }

    session.qualityId = qualityId;
    session.error.clear();

    const QString requestId = QUuid::createUuid().toString(QUuid::WithoutBraces);
    session.pendingRequestId = requestId;
    setState(session, PlaybackState::Resolving);

    m_extractor.extract(session.channel, qualityId, requestId);
}

void PlayerManager::startPlayback(PlayerSession& session)
{
    if (!session.backend) {
        setError(session, QStringLiteral("The playback backend is not available."));
        return;
    }

    const QString selector = formatSelectorForId(session.stream.qualities, session.stream.qualityId);
    setState(session, PlaybackState::Starting);
    session.backend->load(session.stream.playbackUrl, session.stream.useMpvYtdl, selector);
}

bool PlayerManager::isStreamStale(const StreamInfo& stream) const
{
    return isStreamUrlStale(stream, m_config.playback.staleUrlMinutes, QDateTime::currentDateTimeUtc());
}

void PlayerManager::setState(PlayerSession& session, PlaybackState state)
{
    session.state = state;
    emit sessionStateChanged(session.id);
}

void PlayerManager::setError(PlayerSession& session, const QString& message)
{
    session.error = message;
    session.state = PlaybackState::Error;
    qWarning("Player session %s failed: %s", qPrintable(session.id), qPrintable(message));
    emit sessionError(session.id, message);
    emit sessionStateChanged(session.id);
}
