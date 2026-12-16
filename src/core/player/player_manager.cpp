#include "core/player/player_manager.h"

#include "app/config.h"
#include "core/dvr/dvr_buffer.h"
#include "core/player/istream_extractor.h"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QLoggingCategory>
#include <QTimer>
#include <QUuid>

#include <cmath>
#include <limits>

namespace {

constexpr double kBufferLiveToleranceSeconds = 3.0;
constexpr double kHeadSafetySeconds = 0.05;
constexpr int kDvrUpdateIntervalMs = 250;
constexpr const char* kSessionMarkerName = ".streamviewer-dvr";

bool dvrStateEquals(const DvrPlaybackState& first, const DvrPlaybackState& second)
{
    return first.mode == second.mode && first.source == second.source && first.available == second.available
        && first.recording == second.recording && first.behindLive == second.behindLive
        && qAbs(first.rangeStart - second.rangeStart) < 0.01 && qAbs(first.rangeEnd - second.rangeEnd) < 0.01
        && qAbs(first.position - second.position) < 0.05 && first.notice == second.notice;
}

} // namespace

PlayerManager::PlayerManager(IPlayerBackendFactory& backendFactory, IStreamExtractor& extractor, const Config& config,
                             IDvrRecorderFactory* dvrRecorderFactory, QObject* parent)
    : QObject(parent)
    , m_backendFactory(backendFactory)
    , m_extractor(extractor)
    , m_config(config)
    , m_dvrRecorderFactory(dvrRecorderFactory)
    , m_dvrRoot(config.dvrRoot())
{
    sweepStaleBuffers();

    m_dvrTimer = new QTimer(this);
    m_dvrTimer->setInterval(kDvrUpdateIntervalMs);
    connect(m_dvrTimer, &QTimer::timeout, this, &PlayerManager::onDvrTimer);
    m_dvrTimer->start();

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
            session->backend.reset();
        }
        stopDvr(*session);
    }
    m_sessions.clear();
}

void PlayerManager::sweepStaleBuffers()
{
    if (m_dvrRoot.isEmpty()) {
        return;
    }
    QDir root(m_dvrRoot);
    if (!root.exists()) {
        return;
    }
    const QFileInfoList entries = root.entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot);
    for (const QFileInfo& entry : entries) {
        if (!entry.fileName().startsWith(QStringLiteral("session-"))) {
            continue;
        }
        // Only remove directories this application created and marked.
        const QString markerPath = QDir(entry.absoluteFilePath()).filePath(QString::fromLatin1(kSessionMarkerName));
        if (QFileInfo::exists(markerPath)) {
            QDir(entry.absoluteFilePath()).removeRecursively();
        }
    }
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
    session->dvr.mode = m_config.dvr.mode;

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
    stopDvr(*session);
}

void PlayerManager::stopDvr(PlayerSession& session)
{
    const DvrMode mode = session.dvr.mode;
    if (session.recorder) {
        QObject::disconnect(session.recorder.get(), nullptr, this, nullptr);
        session.recorder->stop();
        session.recorder.reset();
    }
    session.buffer.reset();

    session.dvr = DvrPlaybackState{};
    session.dvr.mode = mode;
    session.bufferBase = 0.0;
    session.pendingResumePosition = -1.0;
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

    if (session->dvr.mode == DvrMode::Separate && session->dvr.source == DvrSource::Direct
        && session->dvr.available && session->buffer && !session->buffer->isEmpty()) {
        const double resume = qBound(session->dvr.rangeStart,
                                     session->dvr.rangeEnd - kHeadSafetySeconds,
                                     session->dvr.rangeEnd);
        session->pendingResumePosition = qMax(session->dvr.rangeStart, resume);
        session->dvr.position = session->pendingResumePosition;
        session->dvr.behindLive =
            (session->dvr.rangeEnd - session->pendingResumePosition) > kBufferLiveToleranceSeconds;
        session->backend->pause();
        setState(*session, PlaybackState::Paused);
        emitDvrChanged(*session);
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
    stopDvr(*session);
    setState(*session, PlaybackState::Stopped);
    emitDvrChanged(*session);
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

    if (session->state == PlaybackState::Paused && session->dvr.mode == DvrMode::Separate
        && session->dvr.source == DvrSource::Direct && session->pendingResumePosition >= 0.0
        && session->dvr.available && session->buffer && !session->buffer->isEmpty()) {
        const double target = session->pendingResumePosition;
        session->pendingResumePosition = -1.0;
        loadBufferSource(*session, target);
        return;
    }

    // Resuming direct playback has no buffered position to preserve.
    session->pendingResumePosition = -1.0;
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
    stopDvr(*session);
    beginExtraction(*session, session->qualityId);
    emitDvrChanged(*session);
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

    if (session->dvr.mode != DvrMode::Off) {
        if (session->backend) {
            session->backend->stop();
        }
        stopDvr(*session);
        emitDvrChanged(*session);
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

void PlayerManager::seekDvr(const QString& sessionId, double seconds)
{
    PlayerSession* session = findSession(sessionId);
    if (!session || !session->backend || !session->buffer || session->buffer->isEmpty()
        || !session->dvr.available || session->dvr.mode == DvrMode::Off) {
        return;
    }
    if (!std::isfinite(seconds)) {
        return;
    }

    const double maxTarget = qMax(session->dvr.rangeStart,
                                  session->dvr.rangeEnd - kHeadSafetySeconds);
    const double target = qBound(session->dvr.rangeStart, seconds, maxTarget);

    // Paused direct playback has no live backend position to seek; remember the
    // requested recorded position and resume there when Play is pressed.
    if (session->dvr.mode == DvrMode::Separate && session->dvr.source == DvrSource::Direct
        && session->state == PlaybackState::Paused && session->pendingResumePosition >= 0.0) {
        session->pendingResumePosition = target;
        session->dvr.position = target;
        session->dvr.behindLive = (session->dvr.rangeEnd - target) > kBufferLiveToleranceSeconds;
        emitDvrChanged(*session);
        return;
    }

    if (session->dvr.source == DvrSource::Buffer) {
        if (target < session->bufferBase - 0.05) {
            loadBufferSource(*session, target);
            return;
        }
        session->backend->seek(qMax(0.0, target - session->bufferBase));
        session->dvr.position = target;
        session->dvr.behindLive = session->dvr.mode == DvrMode::Separate
            || (session->dvr.rangeEnd - target) > kBufferLiveToleranceSeconds;
        emitDvrChanged(*session);
        return;
    }

    if (session->dvr.mode == DvrMode::Separate && session->dvr.source == DvrSource::Direct) {
        loadBufferSource(*session, target);
    }
}

void PlayerManager::goLive(const QString& sessionId)
{
    PlayerSession* session = findSession(sessionId);
    if (!session || !session->backend || !session->dvr.available) {
        return;
    }

    if (session->dvr.mode == DvrMode::Buffer) {
        if (session->dvr.source != DvrSource::Buffer || !session->buffer || session->buffer->isEmpty()) {
            return;
        }
        const double target = qMax(session->dvr.rangeStart,
                                   session->dvr.rangeEnd - kHeadSafetySeconds);
        session->backend->seek(qMax(0.0, target - session->bufferBase));
        session->dvr.position = target;
        session->dvr.behindLive = false;
        emitDvrChanged(*session);
        return;
    }

    if (session->dvr.mode == DvrMode::Separate
        && (session->dvr.source == DvrSource::Buffer
            || (session->dvr.source == DvrSource::Direct && session->pendingResumePosition >= 0.0))) {
        const double rangeEnd = session->dvr.rangeEnd;
        loadDirect(*session);
        session->dvr.position = rangeEnd;
        session->dvr.behindLive = false;
        session->dvr.source = DvrSource::Direct;
        emitDvrChanged(*session);
    }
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

    stopDvr(session);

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

    stopDvr(session);

    if (session.dvr.mode == DvrMode::Off) {
        loadDirect(session);
        emitDvrChanged(session);
        return;
    }

    if (!m_dvrRecorderFactory || session.stream.recordingInputs.isEmpty()) {
        session.dvr.notice = QStringLiteral("DVR is unavailable for this stream.");
        session.dvr.available = false;
        session.dvr.source = DvrSource::Direct;
        loadDirect(session);
        emitDvrChanged(session);
        return;
    }

    startDvrAttempt(session);
}

void PlayerManager::loadDirect(PlayerSession& session)
{
    if (!session.backend) {
        return;
    }

    const QString selector = formatSelectorForId(session.stream.qualities, session.stream.qualityId);
    session.dvr.source = DvrSource::Direct;
    session.pendingResumePosition = -1.0;
    setState(session, PlaybackState::Starting);
    session.backend->load(session.stream.playbackUrl, session.stream.useMpvYtdl, selector);
}

void PlayerManager::startDvrAttempt(PlayerSession& session)
{
    session.dvr.notice.clear();
    session.dvr.available = false;
    session.dvr.recording = true;
    session.dvr.behindLive = false;
    session.dvr.rangeStart = 0.0;
    session.dvr.rangeEnd = 0.0;
    session.dvr.position = 0.0;
    session.dvr.source = DvrSource::None;
    session.bufferBase = 0.0;
    session.pendingResumePosition = -1.0;

    const QString directory = QDir(m_dvrRoot).filePath(
        QStringLiteral("session-%1-%2").arg(session.number).arg(++session.dvrAttempt));
    if (!QDir().mkpath(directory)) {
        session.dvr.recording = false;
        session.dvr.notice = QStringLiteral("DVR is unavailable: could not create %1").arg(directory);
        loadDirect(session);
        emitDvrChanged(session);
        return;
    }
    QFile marker(QDir(directory).filePath(QString::fromLatin1(kSessionMarkerName)));
    if (!marker.open(QIODevice::WriteOnly)) {
        QDir(directory).removeRecursively();
        session.dvr.recording = false;
        session.dvr.notice = QStringLiteral("DVR is unavailable: could not write to %1").arg(directory);
        loadDirect(session);
        emitDvrChanged(session);
        return;
    }
    marker.close();

    session.buffer = std::make_unique<DvrBuffer>(directory);
    IDvrRecorder* recorder = m_dvrRecorderFactory ? m_dvrRecorderFactory->create(nullptr) : nullptr;
    if (!recorder) {
        session.buffer.reset();
        session.dvr.recording = false;
        session.dvr.notice = QStringLiteral("DVR is unavailable: the recorder could not be created.");
        loadDirect(session);
        emitDvrChanged(session);
        return;
    }
    session.recorder.reset(recorder);

    PlayerSession* raw = &session;
    const QString sessionId = session.id;
    connect(recorder, &IDvrRecorder::segmentReady, this,
            [this, raw, recorder, sessionId](qint64 sequence, double duration, const QString& fileName, qint64 bytes) {
                if (findSession(sessionId) != raw || raw->recorder.get() != recorder) {
                    return;
                }
                onDvrSegment(*raw, sequence, duration, fileName, bytes);
            });
    connect(recorder, &IDvrRecorder::failed, this, [this, raw, recorder, sessionId](const QString& message) {
        if (findSession(sessionId) != raw || raw->recorder.get() != recorder) {
            return;
        }
        onDvrFailed(*raw, message);
    });
    connect(recorder, &IDvrRecorder::ended, this, [this, raw, recorder, sessionId](const QString& message) {
        if (findSession(sessionId) != raw || raw->recorder.get() != recorder) {
            return;
        }
        onDvrEnded(*raw, message);
    });

    if (session.dvr.mode == DvrMode::Separate) {
        loadDirect(session);
    } else {
        setState(session, PlaybackState::Starting);
    }

    recorder->start(directory, session.stream.recordingInputs);
    emitDvrChanged(session);
}

void PlayerManager::onDvrSegment(PlayerSession& session, qint64 sequence, double duration, const QString& fileName,
                                 qint64 bytes)
{
    if (!session.buffer) {
        return;
    }

    session.buffer->appendSegment(sequence, duration, fileName, bytes);
    session.dvr.recording = true;
    session.dvr.available = !session.buffer->isEmpty();
    session.dvr.rangeStart = session.buffer->retainedStart();
    session.dvr.rangeEnd = session.buffer->recordedEnd();

    if (session.dvr.mode == DvrMode::Buffer && session.dvr.source == DvrSource::None
        && session.dvr.available) {
        loadBufferSource(session, 0.0);
    } else if (session.dvr.mode == DvrMode::Separate && session.dvr.source == DvrSource::Direct) {
        if (session.pendingResumePosition >= 0.0 && session.state == PlaybackState::Paused) {
            session.dvr.position = qBound(session.dvr.rangeStart, session.pendingResumePosition,
                                          session.dvr.rangeEnd);
        } else {
            session.dvr.position = session.dvr.rangeEnd;
        }
    }

    refreshDvrState(session);
    trimTimeWindow(session);
    refreshDvrState(session);
    enforceDiskLimit();
    emitDvrChanged(session);
}

void PlayerManager::onDvrFailed(PlayerSession& session, const QString& message)
{
    if (session.recorder) {
        QObject::disconnect(session.recorder.get(), nullptr, this, nullptr);
    }
    session.dvr.recording = false;

    if (session.buffer && !session.buffer->isEmpty()) {
        session.buffer->markInputEnded();
        session.dvr.notice = message;
        refreshDvrState(session);
        emitDvrChanged(session);
        return;
    }

    const bool needsDirectFallback = session.dvr.mode == DvrMode::Buffer
        && session.dvr.source == DvrSource::None;
    session.buffer.reset();
    session.dvr.available = false;
    session.dvr.behindLive = false;
    session.pendingResumePosition = -1.0;
    session.dvr.notice = message;
    session.dvr.rangeStart = 0.0;
    session.dvr.rangeEnd = 0.0;
    session.dvr.position = 0.0;

    if (needsDirectFallback) {
        session.dvr.source = DvrSource::None;
        loadDirect(session);
    } else {
        session.dvr.source = DvrSource::Direct;
    }
    emitDvrChanged(session);
}

void PlayerManager::onDvrEnded(PlayerSession& session, const QString& message)
{
    if (session.recorder) {
        QObject::disconnect(session.recorder.get(), nullptr, this, nullptr);
    }
    session.dvr.recording = false;
    if (session.buffer) {
        session.buffer->markInputEnded();
    }
    session.dvr.notice = message;

    if (!session.buffer || session.buffer->isEmpty()) {
        session.dvr.available = false;
        session.dvr.rangeStart = 0.0;
        session.dvr.rangeEnd = 0.0;
        session.dvr.position = 0.0;
        if (session.dvr.mode == DvrMode::Buffer && session.dvr.source == DvrSource::None) {
            loadDirect(session);
        }
        emitDvrChanged(session);
        return;
    }

    refreshDvrState(session);
    emitDvrChanged(session);
}

void PlayerManager::loadBufferSource(PlayerSession& session, double targetSeconds)
{
    if (!session.backend || !session.buffer || session.buffer->isEmpty()) {
        return;
    }

    const double maxTarget = qMax(session.dvr.rangeStart,
                                  session.dvr.rangeEnd - kHeadSafetySeconds);
    const double target = qBound(session.dvr.rangeStart, targetSeconds, maxTarget);

    session.buffer->writePlaylist();
    session.bufferBase = session.buffer->retainedStart();
    const double offset = qMax(0.0, target - session.bufferBase);

    session.dvr.source = DvrSource::Buffer;
    session.dvr.position = target;
    session.dvr.available = true;
    session.dvr.behindLive = session.dvr.mode == DvrMode::Separate
        || (session.dvr.rangeEnd - target) > kBufferLiveToleranceSeconds;
    session.pendingResumePosition = -1.0;

    setState(session, PlaybackState::Starting);
    session.backend->loadFromRecording(session.buffer->playlistPath(), offset);
    emitDvrChanged(session);
}

void PlayerManager::syncPinnedPosition(PlayerSession& session)
{
    if (!session.buffer) {
        return;
    }

    if (session.dvr.source == DvrSource::Buffer
        && (session.state == PlaybackState::Playing || session.state == PlaybackState::Paused
            || session.state == PlaybackState::Starting)) {
        session.buffer->setPinnedPosition(session.dvr.position);
    } else if (session.dvr.mode == DvrMode::Separate && session.dvr.source == DvrSource::Direct
               && session.pendingResumePosition >= 0.0) {
        session.buffer->setPinnedPosition(session.pendingResumePosition);
    } else {
        session.buffer->clearPinnedPosition();
    }
}

void PlayerManager::refreshDvrState(PlayerSession& session)
{
    if (session.dvr.mode == DvrMode::Off || !session.buffer) {
        return;
    }

    session.dvr.available = !session.buffer->isEmpty();
    session.dvr.rangeStart = session.buffer->retainedStart();
    session.dvr.rangeEnd = session.buffer->recordedEnd();
    if (session.buffer->isEmpty()) {
        return;
    }

    syncPinnedPosition(session);

    if (session.dvr.source == DvrSource::Buffer) {
        if (session.backend
            && (session.state == PlaybackState::Playing || session.state == PlaybackState::Paused)) {
            const double raw = session.backend->position();
            if (raw >= 0.0) {
                session.dvr.position = qBound(session.dvr.rangeStart, session.bufferBase + raw,
                                              session.dvr.rangeEnd);
            }
        }
        session.dvr.position = qBound(session.dvr.rangeStart, session.dvr.position, session.dvr.rangeEnd);
        session.dvr.behindLive = session.dvr.mode == DvrMode::Separate
            || (session.dvr.rangeEnd - session.dvr.position) > kBufferLiveToleranceSeconds;
    } else if (session.dvr.source == DvrSource::Direct) {
        if (session.pendingResumePosition >= 0.0 && session.state == PlaybackState::Paused) {
            session.dvr.position = qBound(session.dvr.rangeStart, session.pendingResumePosition,
                                          session.dvr.rangeEnd);
            session.dvr.behindLive =
                (session.dvr.rangeEnd - session.dvr.position) > kBufferLiveToleranceSeconds;
        } else {
            session.dvr.position = session.dvr.rangeEnd;
            session.dvr.behindLive = false;
        }
    }
}

void PlayerManager::trimTimeWindow(PlayerSession& session)
{
    const int windowMinutes = m_config.dvr.windowMinutes;
    if (windowMinutes <= 0 || !session.buffer || session.buffer->isEmpty()) {
        return;
    }

    syncPinnedPosition(session);
    const int windowSeconds = windowMinutes * 60;
    const double windowBoundary = session.buffer->recordedEnd() - windowSeconds;
    session.buffer->trimToWindow(windowSeconds);

    // If a pinned playback position keeps a segment that lies outside the
    // configured window, stop the recorder instead of removing needed media.
    if (session.buffer->hasPinnedPosition() && !session.buffer->isEmpty()
        && session.buffer->lastError().isEmpty()
        && session.buffer->segments().first().end() <= windowBoundary + 1e-6) {
        stopRecordingForLimit(
            session,
            QStringLiteral("DVR recording stopped: the time limit was reached while "
                           "buffered playback still needs the oldest segment."));
    }
}

void PlayerManager::enforceDiskLimit()
{
    const qint64 limitBytes = static_cast<qint64>(m_config.dvr.diskLimitMb) * 1024LL * 1024LL;
    if (limitBytes <= 0) {
        return;
    }

    for (;;) {
        qint64 totalBytes = 0;
        PlayerSession* candidate = nullptr;
        double oldestStart = std::numeric_limits<double>::infinity();
        for (const auto& session : std::as_const(m_sessions)) {
            if (!session->buffer) {
                continue;
            }
            totalBytes += session->buffer->totalBytes();
            if (session->buffer->isEmpty()) {
                continue;
            }
            const DvrSegment& first = session->buffer->segments().first();
            const double allowed = session->buffer->removableUntil();
            if (first.end() <= allowed + 1e-6 && first.start < oldestStart) {
                oldestStart = first.start;
                candidate = session.get();
            }
        }

        if (totalBytes <= limitBytes) {
            return;
        }
        if (!candidate) {
            // The limit is reached and nothing can be removed without losing
            // content the current playback position still needs. Stop recording
            // but keep the buffered playback intact.
            bool stoppedAny = false;
            for (const auto& session : std::as_const(m_sessions)) {
                if (session->recorder && session->dvr.recording && session->buffer
                    && !session->buffer->isEmpty()) {
                    stopRecordingForLimit(
                        *session,
                        QStringLiteral("DVR recording stopped: the storage limit was reached while "
                                       "buffered playback still needs the oldest segments."));
                    stoppedAny = true;
                }
            }
            if (stoppedAny) {
                break;
            }
            return;
        }

        syncPinnedPosition(*candidate);
        const double allowed = candidate->buffer->removableUntil();
        if (!candidate->buffer->trimOldestBefore(allowed)) {
            // A transient file lock (for example mpv still closing a segment on
            // Windows) must not be mistaken for a retention dead end.
            return;
        }
        refreshDvrState(*candidate);
        emitDvrChanged(*candidate);
    }
}

void PlayerManager::stopRecordingForLimit(PlayerSession& session, const QString& message)
{
    if (!session.recorder || !session.dvr.recording) {
        return;
    }

    // This can be called from a recorder signal, so defer destroying the sender.
    IDvrRecorder* recorder = session.recorder.release();
    QObject::disconnect(recorder, nullptr, nullptr, nullptr);
    recorder->stop();
    recorder->deleteLater();

    session.dvr.recording = false;
    session.dvr.notice = message;
    if (session.buffer && !session.buffer->isEmpty()) {
        session.buffer->markInputEnded();
    }
    refreshDvrState(session);
    emitDvrChanged(session);
}

void PlayerManager::onDvrTimer()
{
    for (const auto& session : std::as_const(m_sessions)) {
        if (session->dvr.mode == DvrMode::Off || !session->buffer) {
            continue;
        }
        const DvrPlaybackState before = session->dvr;

        refreshDvrState(*session);
        trimTimeWindow(*session);
        enforceDiskLimit();
        refreshDvrState(*session);

        if (!dvrStateEquals(before, session->dvr)) {
            emitDvrChanged(*session);
        }
    }
}

void PlayerManager::emitDvrChanged(PlayerSession& session)
{
    if (m_sessions.value(session.id).get() != &session) {
        return;
    }
    emit sessionDvrChanged(session.id);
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
