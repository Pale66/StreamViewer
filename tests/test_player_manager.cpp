#include "app/config.h"
#include "core/dvr/dvr_buffer.h"
#include "core/dvr/i_dvr_recorder.h"
#include "core/player/iplayer_backend.h"
#include "core/player/istream_extractor.h"
#include "core/player/player_manager.h"
#include "core/player/player_session.h"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QPointer>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>

#include <memory>

namespace {

Channel makeChannel(const QString& platformChannelId, const QString& displayName = QString())
{
    Channel channel;
    channel.platformId = QStringLiteral("twitch");
    channel.platformChannelId = platformChannelId;
    channel.canonicalUrl = QStringLiteral("https://www.twitch.tv/%1").arg(platformChannelId);
    channel.displayName = displayName.isEmpty() ? platformChannelId : displayName;
    channel.probeUrl = channel.canonicalUrl;
    return channel;
}

StreamInfo makeStream(qint64 ageSeconds = 0)
{
    StreamInfo stream;
    stream.title = QStringLiteral("Live");
    stream.pageUrl = QStringLiteral("https://www.twitch.tv/streamer");
    stream.playbackUrl = QStringLiteral("https://cdn.example/stream.m3u8");
    stream.useMpvYtdl = false;
    stream.live = true;
    stream.extractedAt = QDateTime::currentDateTimeUtc().addSecs(-ageSeconds);
    stream.qualityId = QStringLiteral("best");

    QualityOption best;
    best.id = QStringLiteral("best");
    best.label = QStringLiteral("Best");
    best.best = true;

    QualityOption high;
    high.id = QStringLiteral("1080p60");
    high.label = high.id;
    high.height = 1080;
    high.fps = 60;

    QualityOption low;
    low.id = QStringLiteral("720p");
    low.label = low.id;
    low.height = 720;
    low.fps = 30;

    stream.qualities << best << high << low;

    MediaInput recordingInput;
    recordingInput.url = QStringLiteral("https://cdn.example/media.ts");
    recordingInput.hasVideo = true;
    recordingInput.hasAudio = true;
    recordingInput.httpHeaders.insert(QStringLiteral("User-Agent"), QStringLiteral("StreamViewer/1.0"));
    stream.recordingInputs.append(recordingInput);
    return stream;
}

QString segmentFileName(qint64 sequence)
{
    return QStringLiteral("segment_%1.ts").arg(sequence, 6, 10, QLatin1Char('0'));
}

class FakeBackend final : public IPlayerBackend
{
public:
    explicit FakeBackend(int* releaseCounter)
        : m_releaseCounter(releaseCounter)
    {
    }

    int loadCount = 0;
    int loadRecordingCount = 0;
    int playCount = 0;
    int pauseCount = 0;
    int stopCount = 0;
    int seekCount = 0;
    QString lastUrl;
    QString lastRecordingUrl;
    QString lastSelector;
    bool lastUseYtdl = false;
    double lastStartSeconds = -1.0;
    double lastSeekSeconds = -1.0;
    double positionValue = -1.0;

    void load(const QString& url, bool useYtdl, const QString& formatSelector) override
    {
        ++loadCount;
        lastUrl = url;
        lastUseYtdl = useYtdl;
        lastSelector = formatSelector;
        positionValue = 0.0;
    }
    void loadFromRecording(const QString& url, double startSeconds) override
    {
        ++loadRecordingCount;
        lastRecordingUrl = url;
        lastStartSeconds = startSeconds;
        positionValue = startSeconds;
    }
    void seek(double seconds) override
    {
        ++seekCount;
        lastSeekSeconds = seconds;
        positionValue = seconds;
    }
    double position() const override { return positionValue; }
    void play() override { ++playCount; }
    void pause() override { ++pauseCount; }
    void stop() override { ++stopCount; }
    void setVolume(int volume) override { m_volume = volume; }
    void setMute(bool muted) override { m_muted = muted; }
    int volume() const override { return m_volume; }
    bool muted() const override { return m_muted; }
    void release() override { ++*m_releaseCounter; }

    void setPosition(double seconds) { positionValue = seconds; }
    void emitState(PlaybackState state) { emit stateChanged(state); }
    void emitError(const QString& message) { emit errorOccurred(message); }

private:
    int* m_releaseCounter = nullptr;
    int m_volume = 100;
    bool m_muted = false;
};

class FakeBackendFactory final : public IPlayerBackendFactory
{
public:
    QList<FakeBackend*> created;
    QList<std::shared_ptr<int>> releaseCounts;
    bool returnNull = false;

    IPlayerBackend* create(QObject*) override
    {
        if (returnNull) {
            return nullptr;
        }
        auto counter = std::make_shared<int>(0);
        releaseCounts.append(counter);
        auto* backend = new FakeBackend(counter.get());
        created.append(backend);
        return backend;
    }
};

struct FakeRecorderState
{
    int startCount = 0;
    int stopCount = 0;
    QString directory;
    QList<MediaInput> inputs;
    bool alive = true;
};

class FakeRecorder final : public IDvrRecorder
{
public:
    explicit FakeRecorder(std::shared_ptr<FakeRecorderState> state, QObject* parent = nullptr)
        : IDvrRecorder(parent)
        , m_state(std::move(state))
    {
    }

    ~FakeRecorder() override { m_state->alive = false; }

    void start(const QString& directory, const QList<MediaInput>& inputs) override
    {
        ++m_state->startCount;
        m_state->directory = directory;
        m_state->inputs = inputs;
    }
    void stop() override { ++m_state->stopCount; }

    void emitSegment(qint64 sequence, double duration, const QString& fileName, qint64 bytes)
    {
        emit segmentReady(sequence, duration, fileName, bytes);
    }
    void emitFailed(const QString& message) { emit failed(message); }
    void emitEnded(const QString& message) { emit ended(message); }

private:
    std::shared_ptr<FakeRecorderState> m_state;
};

class FakeRecorderFactory final : public IDvrRecorderFactory
{
public:
    QList<QPointer<FakeRecorder>> recorders;
    QList<std::shared_ptr<FakeRecorderState>> states;

    IDvrRecorder* create(QObject* parent) override
    {
        auto state = std::make_shared<FakeRecorderState>();
        auto* recorder = new FakeRecorder(state, parent);
        states.append(state);
        recorders.append(recorder);
        return recorder;
    }

    FakeRecorder* lastRecorder() const
    {
        return recorders.isEmpty() ? nullptr : recorders.last().data();
    }
    std::shared_ptr<FakeRecorderState> lastState() const
    {
        return states.isEmpty() ? nullptr : states.last();
    }
};

void emitSegment(FakeRecorder* recorder, const FakeRecorderState& state, qint64 sequence, double duration,
                 qint64 bytes = 1000)
{
    const QString fileName = segmentFileName(sequence);
    QFile file(QDir(state.directory).filePath(fileName));
    if (file.open(QIODevice::WriteOnly)) {
        file.write(QByteArray(16, 'x'));
        file.close();
    }
    recorder->emitSegment(sequence, duration, fileName, bytes);
}

Config makeDvrConfig(const QTemporaryDir& root, DvrMode mode)
{
    Config config;
    config.dvr.mode = mode;
    config.dvr.directory = root.filePath(QStringLiteral("dvr"));
    return config;
}

class FakeExtractor final : public IStreamExtractor
{
public:
    int extractCount = 0;
    int cancelCount = 0;
    QString lastRequestId;
    QString lastQualityId;
    Channel lastChannel;
    QHash<QString, Channel> pendingChannels;

    void extract(const Channel& channel, const QString& qualityId, const QString& requestId) override
    {
        ++extractCount;
        lastChannel = channel;
        lastQualityId = qualityId;
        lastRequestId = requestId;
        pendingChannels.insert(requestId, channel);
    }

    void cancel(const QString& requestId) override
    {
        ++cancelCount;
        pendingChannels.remove(requestId);
    }

    void complete(const QString& requestId, const StreamInfo& stream)
    {
        const Channel channel = pendingChannels.take(requestId);
        emit completed(requestId, channel, stream);
    }

    void complete(const StreamInfo& stream) { complete(lastRequestId, stream); }

    void fail(const QString& requestId, const QString& message)
    {
        const Channel channel = pendingChannels.take(requestId);
        emit failed(requestId, channel, message);
    }

    void fail(const QString& message) { fail(lastRequestId, message); }
};

} // namespace

class PlayerManagerTest : public QObject
{
    Q_OBJECT

private slots:
    void opensSessionAndExtracts();
    void focusesExistingSessionForDuplicateChannel();
    void completesExtractionAndStartsPlayback();
    void pauseKeepsStreamLoadedAndResumes();
    void stopEndsPlaybackAndReloadsOnPlay();
    void stopWhileResolvingCancelsExtraction();
    void restartReextractsAndReloads();
    void disconnectsOnlyTheTargetSession();
    void volumeAndMuteAreIndependent();
    void qualityChangeReextractsOnlyTargetSession();
    void failureProducesErrorAndRetry();
    void staleStreamIsReextractedOnPlay();
    void backendErrorSurfacesAndRetries();
    void missingBackendProducesError();

    void dvrOffStartsNoRecorder();
    void sweepsOnlyMarkedSessionDirectories();
    void bufferModeWaitsForFirstSegmentThenPlaysRecording();
    void bufferModeSeeksPausesAndGoesLive();
    void bufferModeFallsBackWhenRecorderFails();
    void bufferModeKeepsBufferAfterMidStreamFailure();
    void bufferTimeWindowStopsRecordingWhenPausedPositionBlocksTrim();
    void bufferDiskLimitStopsRecordingWhenPausedPositionBlocksTrim();
    void separateModeStartsDirectAndRecorderTogether();
    void separateModeSeekAndGoLiveSwitchSources();
    void separateModePauseResumesFromRecording();
    void separateModeKeepsDirectPlaybackOnRecorderFailure();
    void separateModeDiskLimitTrimsOldestUnpinnedSegment();
    void dvrCleanupOnStopRestartQualityAndDisconnect();
    void dvrCleanupOnManagerDestruction();
};

void PlayerManagerTest::opensSessionAndExtracts()
{
    Config config;
    FakeBackendFactory factory;
    FakeExtractor extractor;
    PlayerManager manager(factory, extractor, config);
    QSignalSpy createdSpy(&manager, &PlayerManager::sessionCreated);

    const OpenSessionResult result = manager.openChannel(makeChannel(QStringLiteral("streamer")));
    QVERIFY(result.created);
    QVERIFY(!result.sessionId.isEmpty());
    QCOMPARE(createdSpy.count(), 1);
    QCOMPARE(manager.sessionCount(), 1);

    const PlayerSession* session = manager.session(result.sessionId);
    QVERIFY(session != nullptr);
    QVERIFY(session->state == PlaybackState::Resolving);
    QCOMPARE(session->channel.platformChannelId, QStringLiteral("streamer"));
    QCOMPARE(session->qualityId, QStringLiteral("best"));
    QCOMPARE(session->volume, 100);
    QVERIFY(!session->muted);

    QCOMPARE(extractor.extractCount, 1);
    QCOMPARE(extractor.lastQualityId, QStringLiteral("best"));
    QVERIFY(!extractor.lastRequestId.isEmpty());
    QCOMPARE(factory.created.size(), 1);
    QCOMPARE(factory.created.first()->volume(), 100);
}

void PlayerManagerTest::focusesExistingSessionForDuplicateChannel()
{
    Config config;
    FakeBackendFactory factory;
    FakeExtractor extractor;
    PlayerManager manager(factory, extractor, config);
    QSignalSpy activatedSpy(&manager, &PlayerManager::sessionActivated);

    const OpenSessionResult first = manager.openChannel(makeChannel(QStringLiteral("streamer")));
    const OpenSessionResult second = manager.openChannel(makeChannel(QStringLiteral("streamer")));

    QVERIFY(!second.created);
    QCOMPARE(second.sessionId, first.sessionId);
    QCOMPARE(manager.sessionCount(), 1);
    QCOMPARE(extractor.extractCount, 1);
    QCOMPARE(factory.created.size(), 1);
    QCOMPARE(activatedSpy.count(), 1);
}

void PlayerManagerTest::completesExtractionAndStartsPlayback()
{
    Config config;
    FakeBackendFactory factory;
    FakeExtractor extractor;
    PlayerManager manager(factory, extractor, config);

    const auto result = manager.openChannel(makeChannel(QStringLiteral("streamer")));
    FakeBackend* backend = factory.created.first();

    const StreamInfo stream = makeStream();
    extractor.complete(stream);

    const PlayerSession* session = manager.session(result.sessionId);
    QVERIFY(session->state == PlaybackState::Starting);
    QCOMPARE(session->stream.playbackUrl, stream.playbackUrl);
    QCOMPARE(backend->loadCount, 1);
    QCOMPARE(backend->lastUrl, stream.playbackUrl);
    QVERIFY(!backend->lastUseYtdl);
    QCOMPARE(backend->lastSelector, QStringLiteral("bv*+ba/b"));

    backend->emitState(PlaybackState::Playing);
    QVERIFY(manager.session(result.sessionId)->state == PlaybackState::Playing);
}

void PlayerManagerTest::pauseKeepsStreamLoadedAndResumes()
{
    Config config;
    FakeBackendFactory factory;
    FakeExtractor extractor;
    PlayerManager manager(factory, extractor, config);

    const auto result = manager.openChannel(makeChannel(QStringLiteral("streamer")));
    FakeBackend* backend = factory.created.first();
    extractor.complete(makeStream());
    backend->emitState(PlaybackState::Playing);

    manager.pause(result.sessionId);

    QCOMPARE(manager.sessionCount(), 1);
    QCOMPARE(backend->pauseCount, 1);
    QCOMPARE(backend->stopCount, 0);
    QCOMPARE(backend->loadCount, 1);
    QCOMPARE(*factory.releaseCounts.first(), 0);
    QVERIFY(manager.session(result.sessionId)->state == PlaybackState::Paused);

    // Resuming a paused stream does not reload or re-extract it.
    manager.play(result.sessionId);
    QCOMPARE(backend->playCount, 1);
    QCOMPARE(backend->loadCount, 1);
    QCOMPARE(extractor.extractCount, 1);
    backend->emitState(PlaybackState::Playing);
    QVERIFY(manager.session(result.sessionId)->state == PlaybackState::Playing);
}

void PlayerManagerTest::stopEndsPlaybackAndReloadsOnPlay()
{
    Config config;
    FakeBackendFactory factory;
    FakeExtractor extractor;
    PlayerManager manager(factory, extractor, config);

    const auto result = manager.openChannel(makeChannel(QStringLiteral("streamer")));
    FakeBackend* backend = factory.created.first();
    extractor.complete(makeStream());
    backend->emitState(PlaybackState::Playing);

    manager.stop(result.sessionId);

    QCOMPARE(manager.sessionCount(), 1);
    QCOMPARE(backend->stopCount, 1);
    QCOMPARE(backend->pauseCount, 0);
    QCOMPARE(*factory.releaseCounts.first(), 0);
    QCOMPARE(backend->loadCount, 1);
    QVERIFY(manager.session(result.sessionId)->state == PlaybackState::Stopped);

    // A fresh stream is loaded again because the stop released the file.
    manager.play(result.sessionId);
    QCOMPARE(backend->playCount, 0);
    QCOMPARE(backend->loadCount, 2);
    QVERIFY(manager.session(result.sessionId)->state == PlaybackState::Starting);
    backend->emitState(PlaybackState::Playing);
    QVERIFY(manager.session(result.sessionId)->state == PlaybackState::Playing);
}

void PlayerManagerTest::stopWhileResolvingCancelsExtraction()
{
    Config config;
    FakeBackendFactory factory;
    FakeExtractor extractor;
    PlayerManager manager(factory, extractor, config);

    const auto result = manager.openChannel(makeChannel(QStringLiteral("streamer")));
    FakeBackend* backend = factory.created.first();
    QVERIFY(manager.session(result.sessionId)->state == PlaybackState::Resolving);
    QCOMPARE(extractor.extractCount, 1);

    manager.stop(result.sessionId);

    QCOMPARE(backend->stopCount, 1);
    QCOMPARE(extractor.cancelCount, 1);
    QVERIFY(manager.session(result.sessionId)->state == PlaybackState::Stopped);

    // A late result for the cancelled request must not start playback.
    extractor.complete(makeStream());
    QVERIFY(manager.session(result.sessionId)->state == PlaybackState::Stopped);
    QCOMPARE(backend->loadCount, 0);
}

void PlayerManagerTest::restartReextractsAndReloads()
{
    Config config;
    FakeBackendFactory factory;
    FakeExtractor extractor;
    PlayerManager manager(factory, extractor, config);

    const auto result = manager.openChannel(makeChannel(QStringLiteral("streamer")));
    FakeBackend* backend = factory.created.first();
    extractor.complete(makeStream());
    backend->emitState(PlaybackState::Playing);
    QCOMPARE(extractor.extractCount, 1);

    manager.restart(result.sessionId);

    QCOMPARE(backend->stopCount, 1);
    QCOMPARE(extractor.extractCount, 2);
    QVERIFY(manager.session(result.sessionId)->state == PlaybackState::Resolving);

    // The stop event of the previous file must not override Resolving.
    backend->emitState(PlaybackState::Stopped);
    QVERIFY(manager.session(result.sessionId)->state == PlaybackState::Resolving);

    extractor.complete(makeStream());
    QCOMPARE(backend->loadCount, 2);
    QVERIFY(manager.session(result.sessionId)->state == PlaybackState::Starting);
    backend->emitState(PlaybackState::Playing);
    QVERIFY(manager.session(result.sessionId)->state == PlaybackState::Playing);
}

void PlayerManagerTest::disconnectsOnlyTheTargetSession()
{
    Config config;
    FakeBackendFactory factory;
    FakeExtractor extractor;
    PlayerManager manager(factory, extractor, config);
    QSignalSpy removedSpy(&manager, &PlayerManager::sessionRemoved);

    const auto first = manager.openChannel(makeChannel(QStringLiteral("one")));
    const auto second = manager.openChannel(makeChannel(QStringLiteral("two")));
    QCOMPARE(manager.sessionCount(), 2);

    manager.closeSession(first.sessionId);

    QCOMPARE(removedSpy.count(), 1);
    QCOMPARE(removedSpy.first().first().toString(), first.sessionId);
    QCOMPARE(manager.sessionCount(), 1);
    QVERIFY(manager.session(first.sessionId) == nullptr);
    QVERIFY(manager.session(second.sessionId) != nullptr);
    QCOMPARE(*factory.releaseCounts.at(0), 1);
    QCOMPARE(*factory.releaseCounts.at(1), 0);
    QCOMPARE(extractor.cancelCount, 1);

    manager.closeSession(second.sessionId);
    QCOMPARE(manager.sessionCount(), 0);
    QCOMPARE(*factory.releaseCounts.at(1), 1);
    QVERIFY(manager.sessionIds().isEmpty());
}

void PlayerManagerTest::volumeAndMuteAreIndependent()
{
    Config config;
    FakeBackendFactory factory;
    FakeExtractor extractor;
    PlayerManager manager(factory, extractor, config);

    const auto first = manager.openChannel(makeChannel(QStringLiteral("one")));
    const auto second = manager.openChannel(makeChannel(QStringLiteral("two")));
    FakeBackend* firstBackend = factory.created.at(0);
    FakeBackend* secondBackend = factory.created.at(1);

    manager.setVolume(first.sessionId, 40);
    manager.setMute(first.sessionId, true);

    QCOMPARE(firstBackend->volume(), 40);
    QVERIFY(firstBackend->muted());
    QCOMPARE(manager.session(first.sessionId)->volume, 40);
    QVERIFY(manager.session(first.sessionId)->muted);

    QCOMPARE(secondBackend->volume(), 100);
    QVERIFY(!secondBackend->muted());
    QCOMPARE(manager.session(second.sessionId)->volume, 100);
    QVERIFY(!manager.session(second.sessionId)->muted);

    manager.setVolume(first.sessionId, 500);
    QCOMPARE(manager.session(first.sessionId)->volume, 150);
    manager.setVolume(first.sessionId, -20);
    QCOMPARE(manager.session(first.sessionId)->volume, 0);
}

void PlayerManagerTest::qualityChangeReextractsOnlyTargetSession()
{
    Config config;
    FakeBackendFactory factory;
    FakeExtractor extractor;
    PlayerManager manager(factory, extractor, config);

    const auto first = manager.openChannel(makeChannel(QStringLiteral("one")));
    const QString firstRequest = extractor.lastRequestId;
    const auto second = manager.openChannel(makeChannel(QStringLiteral("two")));
    const QString secondRequest = extractor.lastRequestId;

    FakeBackend* firstBackend = factory.created.at(0);
    FakeBackend* secondBackend = factory.created.at(1);

    extractor.complete(firstRequest, makeStream());
    firstBackend->emitState(PlaybackState::Playing);
    QCOMPARE(firstBackend->loadCount, 1);

    const int before = extractor.extractCount;
    manager.setQuality(first.sessionId, QStringLiteral("720p"));

    QCOMPARE(extractor.extractCount, before + 1);
    QCOMPARE(extractor.lastQualityId, QStringLiteral("720p"));
    QVERIFY(manager.session(first.sessionId)->state == PlaybackState::Resolving);
    QCOMPARE(manager.session(first.sessionId)->qualityId, QStringLiteral("720p"));
    QVERIFY(manager.session(second.sessionId)->state == PlaybackState::Resolving);
    QCOMPARE(secondBackend->loadCount, 0);

    // Selecting the same quality again with a resolved URL is a no-op.
    extractor.complete(extractor.lastRequestId, makeStream());
    QCOMPARE(firstBackend->loadCount, 2);
    const int afterCompletion = extractor.extractCount;
    manager.setQuality(first.sessionId, QStringLiteral("best"));
    QCOMPARE(extractor.extractCount, afterCompletion);

    // The second session is untouched by the first session's quality change.
    QVERIFY(manager.session(second.sessionId)->state == PlaybackState::Resolving);
    QVERIFY(extractor.pendingChannels.contains(secondRequest));
}

void PlayerManagerTest::failureProducesErrorAndRetry()
{
    Config config;
    FakeBackendFactory factory;
    FakeExtractor extractor;
    PlayerManager manager(factory, extractor, config);
    QSignalSpy errorSpy(&manager, &PlayerManager::sessionError);

    const auto result = manager.openChannel(makeChannel(QStringLiteral("streamer")));
    extractor.fail(QStringLiteral("The channel is offline."));

    const PlayerSession* session = manager.session(result.sessionId);
    QVERIFY(session->state == PlaybackState::Error);
    QCOMPARE(session->error, QStringLiteral("The channel is offline."));
    QCOMPARE(errorSpy.count(), 1);

    manager.retry(result.sessionId);
    QCOMPARE(extractor.extractCount, 2);
    QVERIFY(manager.session(result.sessionId)->state == PlaybackState::Resolving);
    QVERIFY(manager.session(result.sessionId)->error.isEmpty());

    extractor.complete(makeStream());
    QVERIFY(manager.session(result.sessionId)->state == PlaybackState::Starting);
}

void PlayerManagerTest::staleStreamIsReextractedOnPlay()
{
    Config config;
    FakeBackendFactory factory;
    FakeExtractor extractor;
    PlayerManager manager(factory, extractor, config);

    const auto result = manager.openChannel(makeChannel(QStringLiteral("streamer")));
    FakeBackend* backend = factory.created.first();

    extractor.complete(makeStream(30 * 60));
    backend->emitState(PlaybackState::Playing);
    QCOMPARE(extractor.extractCount, 1);

    manager.stop(result.sessionId);
    manager.play(result.sessionId);

    QCOMPARE(extractor.extractCount, 2);
    QVERIFY(manager.session(result.sessionId)->state == PlaybackState::Resolving);
    QCOMPARE(backend->playCount, 0);

    extractor.complete(makeStream());
    QCOMPARE(backend->loadCount, 2);
}

void PlayerManagerTest::backendErrorSurfacesAndRetries()
{
    Config config;
    FakeBackendFactory factory;
    FakeExtractor extractor;
    PlayerManager manager(factory, extractor, config);

    const auto result = manager.openChannel(makeChannel(QStringLiteral("streamer")));
    FakeBackend* backend = factory.created.first();
    extractor.complete(makeStream());
    backend->emitState(PlaybackState::Playing);

    QSignalSpy errorSpy(&manager, &PlayerManager::sessionError);
    backend->emitError(QStringLiteral("Decoding failed."));

    QVERIFY(manager.session(result.sessionId)->state == PlaybackState::Error);
    QCOMPARE(manager.session(result.sessionId)->error, QStringLiteral("Decoding failed."));
    QCOMPARE(errorSpy.count(), 1);

    manager.play(result.sessionId);
    QCOMPARE(extractor.extractCount, 2);
}

void PlayerManagerTest::missingBackendProducesError()
{
    Config config;
    FakeBackendFactory factory;
    factory.returnNull = true;
    FakeExtractor extractor;
    PlayerManager manager(factory, extractor, config);

    const auto result = manager.openChannel(makeChannel(QStringLiteral("streamer")));
    QVERIFY(result.created);
    QCOMPARE(manager.sessionCount(), 1);
    QVERIFY(manager.session(result.sessionId)->state == PlaybackState::Error);
    QVERIFY(!manager.session(result.sessionId)->error.isEmpty());
    QCOMPARE(extractor.extractCount, 0);
}

void PlayerManagerTest::dvrOffStartsNoRecorder()
{
    QTemporaryDir root;
    QVERIFY(root.isValid());
    Config config = makeDvrConfig(root, DvrMode::Off);
    FakeBackendFactory factory;
    FakeExtractor extractor;
    FakeRecorderFactory recorderFactory;
    PlayerManager manager(factory, extractor, config, &recorderFactory);

    const auto result = manager.openChannel(makeChannel(QStringLiteral("streamer")));
    FakeBackend* backend = factory.created.first();
    extractor.complete(makeStream());

    QCOMPARE(recorderFactory.recorders.size(), 0);
    QCOMPARE(backend->loadCount, 1);
    QCOMPARE(backend->lastUrl, QStringLiteral("https://cdn.example/stream.m3u8"));
    QCOMPARE(backend->loadRecordingCount, 0);

    const PlayerSession* session = manager.session(result.sessionId);
    QVERIFY(session->dvr.mode == DvrMode::Off);
    QVERIFY(!session->dvr.available);
    QVERIFY(session->buffer == nullptr);

    manager.seekDvr(result.sessionId, 4.0);
    QCOMPARE(backend->seekCount, 0);
    manager.goLive(result.sessionId);
    QCOMPARE(backend->loadCount, 1);
}

void PlayerManagerTest::sweepsOnlyMarkedSessionDirectories()
{
    QTemporaryDir root;
    QVERIFY(root.isValid());
    Config config = makeDvrConfig(root, DvrMode::Off);
    const QDir dvrRoot(config.dvrRoot());
    QVERIFY(QDir().mkpath(dvrRoot.filePath(QStringLiteral("session-99-1"))));
    QVERIFY(QDir().mkpath(dvrRoot.filePath(QStringLiteral("session-99-2"))));
    QVERIFY(QDir().mkpath(dvrRoot.filePath(QStringLiteral("unrelated"))));

    {
        QFile marker(dvrRoot.filePath(QStringLiteral("session-99-1/.streamviewer-dvr")));
        QVERIFY(marker.open(QIODevice::WriteOnly));
    }
    {
        QFile userFile(dvrRoot.filePath(QStringLiteral("session-99-2/notes.txt")));
        QVERIFY(userFile.open(QIODevice::WriteOnly));
        userFile.write("keep");
    }

    FakeBackendFactory factory;
    FakeExtractor extractor;
    PlayerManager manager(factory, extractor, config);

    QVERIFY(!QDir(dvrRoot.filePath(QStringLiteral("session-99-1"))).exists());
    QVERIFY(QFileInfo::exists(dvrRoot.filePath(QStringLiteral("session-99-2/notes.txt"))));
    QVERIFY(QDir(dvrRoot.filePath(QStringLiteral("unrelated"))).exists());
}

void PlayerManagerTest::bufferModeWaitsForFirstSegmentThenPlaysRecording()
{
    QTemporaryDir root;
    QVERIFY(root.isValid());
    Config config = makeDvrConfig(root, DvrMode::Buffer);
    FakeBackendFactory factory;
    FakeExtractor extractor;
    FakeRecorderFactory recorderFactory;
    PlayerManager manager(factory, extractor, config, &recorderFactory);

    const auto result = manager.openChannel(makeChannel(QStringLiteral("streamer")));
    FakeBackend* backend = factory.created.first();
    extractor.complete(makeStream());

    const PlayerSession* session = manager.session(result.sessionId);
    QVERIFY(session->state == PlaybackState::Starting);
    QCOMPARE(recorderFactory.recorders.size(), 1);
    FakeRecorder* recorder = recorderFactory.lastRecorder();
    const auto recState = recorderFactory.lastState();
    QCOMPARE(recState->startCount, 1);
    QCOMPARE(recState->inputs.size(), 1);
    QCOMPARE(recState->directory, QDir(config.dvrRoot()).filePath(QStringLiteral("session-1-1")));
    QVERIFY(QFileInfo::exists(QDir(recState->directory).filePath(QStringLiteral(".streamviewer-dvr"))));
    QCOMPARE(backend->loadCount, 0);
    QCOMPARE(backend->loadRecordingCount, 0);
    QVERIFY(session->dvr.recording);
    QVERIFY(!session->dvr.available);
    QVERIFY(session->dvr.source == DvrSource::None);

    emitSegment(recorder, *recState, 0, 2.0, 1200);
    session = manager.session(result.sessionId);
    QCOMPARE(backend->loadRecordingCount, 1);
    QCOMPARE(backend->loadCount, 0);
    QVERIFY(session->buffer != nullptr);
    QCOMPARE(backend->lastRecordingUrl, session->buffer->playlistPath());
    QCOMPARE(backend->lastStartSeconds, 0.0);
    QVERIFY(session->dvr.available);
    QVERIFY(session->dvr.source == DvrSource::Buffer);
    QCOMPARE(session->dvr.rangeStart, 0.0);
    QCOMPARE(session->dvr.rangeEnd, 2.0);
    QVERIFY(session->state == PlaybackState::Starting);
    QVERIFY(QFileInfo::exists(session->buffer->playlistPath()));

    backend->emitState(PlaybackState::Playing);
    QVERIFY(manager.session(result.sessionId)->state == PlaybackState::Playing);
}

void PlayerManagerTest::bufferModeSeeksPausesAndGoesLive()
{
    QTemporaryDir root;
    QVERIFY(root.isValid());
    Config config = makeDvrConfig(root, DvrMode::Buffer);
    FakeBackendFactory factory;
    FakeExtractor extractor;
    FakeRecorderFactory recorderFactory;
    PlayerManager manager(factory, extractor, config, &recorderFactory);

    const auto result = manager.openChannel(makeChannel(QStringLiteral("streamer")));
    FakeBackend* backend = factory.created.first();
    extractor.complete(makeStream());
    FakeRecorder* recorder = recorderFactory.lastRecorder();
    const auto recState = recorderFactory.lastState();
    for (qint64 sequence = 0; sequence < 5; ++sequence) {
        emitSegment(recorder, *recState, sequence, 2.0);
    }
    backend->emitState(PlaybackState::Playing);

    const PlayerSession* session = manager.session(result.sessionId);
    QCOMPARE(session->dvr.rangeEnd, 10.0);

    manager.seekDvr(result.sessionId, 4.0);
    session = manager.session(result.sessionId);
    QCOMPARE(backend->seekCount, 1);
    QCOMPARE(backend->lastSeekSeconds, 4.0);
    QCOMPARE(session->dvr.position, 4.0);
    QVERIFY(session->dvr.behindLive);
    QVERIFY(session->dvr.source == DvrSource::Buffer);

    manager.goLive(result.sessionId);
    session = manager.session(result.sessionId);
    QCOMPARE(backend->seekCount, 2);
    QVERIFY(backend->lastSeekSeconds > 9.9);
    QVERIFY(!session->dvr.behindLive);
    QVERIFY(session->dvr.position > 9.9);

    manager.pause(result.sessionId);
    QCOMPARE(backend->pauseCount, 1);
    QVERIFY(manager.session(result.sessionId)->state == PlaybackState::Paused);
    QCOMPARE(recorderFactory.lastState()->stopCount, 0);
    QVERIFY(manager.session(result.sessionId)->dvr.recording);

    manager.play(result.sessionId);
    QCOMPARE(backend->playCount, 1);
    backend->emitState(PlaybackState::Playing);
    QVERIFY(manager.session(result.sessionId)->state == PlaybackState::Playing);
    QCOMPARE(backend->loadRecordingCount, 1);
}

void PlayerManagerTest::bufferModeFallsBackWhenRecorderFails()
{
    QTemporaryDir root;
    QVERIFY(root.isValid());
    Config config = makeDvrConfig(root, DvrMode::Buffer);
    FakeBackendFactory factory;
    FakeExtractor extractor;
    FakeRecorderFactory recorderFactory;
    PlayerManager manager(factory, extractor, config, &recorderFactory);

    const auto result = manager.openChannel(makeChannel(QStringLiteral("streamer")));
    FakeBackend* backend = factory.created.first();
    extractor.complete(makeStream());
    FakeRecorder* recorder = recorderFactory.lastRecorder();
    const auto recState = recorderFactory.lastState();
    QVERIFY(QDir(recState->directory).exists());

    recorder->emitFailed(QStringLiteral("encoder gone"));

    const PlayerSession* session = manager.session(result.sessionId);
    QVERIFY(!session->dvr.recording);
    QVERIFY(!session->dvr.available);
    QCOMPARE(session->dvr.notice, QStringLiteral("encoder gone"));
    QVERIFY(session->dvr.source == DvrSource::Direct);
    QVERIFY(session->buffer == nullptr);
    QCOMPARE(backend->loadCount, 1);
    QCOMPARE(backend->lastUrl, QStringLiteral("https://cdn.example/stream.m3u8"));
    QVERIFY(session->state == PlaybackState::Starting);
    QVERIFY(!QDir(recState->directory).exists());

    backend->emitState(PlaybackState::Playing);
    QVERIFY(manager.session(result.sessionId)->state == PlaybackState::Playing);
}

void PlayerManagerTest::bufferModeKeepsBufferAfterMidStreamFailure()
{
    QTemporaryDir root;
    QVERIFY(root.isValid());
    Config config = makeDvrConfig(root, DvrMode::Buffer);
    FakeBackendFactory factory;
    FakeExtractor extractor;
    FakeRecorderFactory recorderFactory;
    PlayerManager manager(factory, extractor, config, &recorderFactory);

    const auto result = manager.openChannel(makeChannel(QStringLiteral("streamer")));
    FakeBackend* backend = factory.created.first();
    extractor.complete(makeStream());
    FakeRecorder* recorder = recorderFactory.lastRecorder();
    const auto recState = recorderFactory.lastState();
    emitSegment(recorder, *recState, 0, 2.0);
    backend->emitState(PlaybackState::Playing);

    recorder->emitFailed(QStringLiteral("network dropped"));

    const PlayerSession* session = manager.session(result.sessionId);
    QVERIFY(!session->dvr.recording);
    QVERIFY(session->dvr.available);
    QCOMPARE(session->dvr.notice, QStringLiteral("network dropped"));
    QVERIFY(session->dvr.source == DvrSource::Buffer);
    QCOMPARE(backend->stopCount, 0);
    QVERIFY(session->state == PlaybackState::Playing);
    QVERIFY(session->buffer != nullptr);
    QVERIFY(QFileInfo::exists(session->buffer->playlistPath()));

    QFile playlist(session->buffer->playlistPath());
    QVERIFY(playlist.open(QIODevice::ReadOnly));
    QVERIFY(QString::fromUtf8(playlist.readAll()).contains(QStringLiteral("#EXT-X-ENDLIST")));
}

void PlayerManagerTest::bufferTimeWindowStopsRecordingWhenPausedPositionBlocksTrim()
{
    QTemporaryDir root;
    QVERIFY(root.isValid());
    Config config = makeDvrConfig(root, DvrMode::Buffer);
    config.dvr.windowMinutes = 1;
    FakeBackendFactory factory;
    FakeExtractor extractor;
    FakeRecorderFactory recorderFactory;
    PlayerManager manager(factory, extractor, config, &recorderFactory);

    const auto result = manager.openChannel(makeChannel(QStringLiteral("streamer")));
    FakeBackend* backend = factory.created.first();
    extractor.complete(makeStream());
    FakeRecorder* recorder = recorderFactory.lastRecorder();
    const auto recState = recorderFactory.lastState();

    emitSegment(recorder, *recState, 0, 30.0);
    backend->emitState(PlaybackState::Playing);
    for (qint64 sequence = 1; sequence <= 6; ++sequence) {
        manager.goLive(result.sessionId);
        emitSegment(recorder, *recState, sequence, 30.0);
        QVERIFY(manager.session(result.sessionId)->dvr.recording);
    }

    const PlayerSession* session = manager.session(result.sessionId);
    QCOMPARE(session->dvr.rangeEnd, 210.0);
    QVERIFY(!session->dvr.notice.contains(QStringLiteral("limit")));

    manager.pause(result.sessionId);
    emitSegment(recorder, *recState, 7, 30.0);

    session = manager.session(result.sessionId);
    QVERIFY(!session->dvr.recording);
    QVERIFY(session->dvr.available);
    QVERIFY(session->dvr.notice.contains(QStringLiteral("time limit")));
    QCOMPARE(session->dvr.rangeEnd, 240.0);
    QVERIFY(session->state == PlaybackState::Paused);
    QCOMPARE(backend->stopCount, 0);
    QCOMPARE(recorderFactory.lastState()->stopCount, 1);
    QVERIFY(QFileInfo::exists(session->buffer->playlistPath()));
    QVERIFY(session->buffer->inputEnded());
}

void PlayerManagerTest::bufferDiskLimitStopsRecordingWhenPausedPositionBlocksTrim()
{
    QTemporaryDir root;
    QVERIFY(root.isValid());
    Config config = makeDvrConfig(root, DvrMode::Buffer);
    config.dvr.diskLimitMb = 1;
    FakeBackendFactory factory;
    FakeExtractor extractor;
    FakeRecorderFactory recorderFactory;
    PlayerManager manager(factory, extractor, config, &recorderFactory);

    const auto result = manager.openChannel(makeChannel(QStringLiteral("streamer")));
    FakeBackend* backend = factory.created.first();
    extractor.complete(makeStream());
    FakeRecorder* recorder = recorderFactory.lastRecorder();
    const auto recState = recorderFactory.lastState();

    emitSegment(recorder, *recState, 0, 2.0, 400000);
    backend->emitState(PlaybackState::Playing);
    manager.pause(result.sessionId);
    emitSegment(recorder, *recState, 1, 2.0, 400000);
    QVERIFY(manager.session(result.sessionId)->dvr.recording);

    emitSegment(recorder, *recState, 2, 2.0, 400000);
    const PlayerSession* session = manager.session(result.sessionId);
    QVERIFY(!session->dvr.recording);
    QVERIFY(session->dvr.available);
    QVERIFY(session->dvr.notice.contains(QStringLiteral("storage limit")));
    QCOMPARE(session->buffer->segments().size(), 3);
    QCOMPARE(backend->stopCount, 0);
    QVERIFY(session->state == PlaybackState::Paused);
    QCOMPARE(recorderFactory.lastState()->stopCount, 1);
    for (qint64 sequence = 0; sequence < 3; ++sequence) {
        QVERIFY(QFileInfo::exists(QDir(recState->directory).filePath(segmentFileName(sequence))));
    }
}

void PlayerManagerTest::separateModeStartsDirectAndRecorderTogether()
{
    QTemporaryDir root;
    QVERIFY(root.isValid());
    Config config = makeDvrConfig(root, DvrMode::Separate);
    FakeBackendFactory factory;
    FakeExtractor extractor;
    FakeRecorderFactory recorderFactory;
    PlayerManager manager(factory, extractor, config, &recorderFactory);

    const auto result = manager.openChannel(makeChannel(QStringLiteral("streamer")));
    FakeBackend* backend = factory.created.first();
    extractor.complete(makeStream());

    const PlayerSession* session = manager.session(result.sessionId);
    QVERIFY(session->state == PlaybackState::Starting);
    QCOMPARE(backend->loadCount, 1);
    QCOMPARE(backend->lastUrl, QStringLiteral("https://cdn.example/stream.m3u8"));
    QVERIFY(session->dvr.source == DvrSource::Direct);
    QVERIFY(session->dvr.recording);
    QCOMPARE(recorderFactory.recorders.size(), 1);
    QCOMPARE(recorderFactory.lastState()->startCount, 1);

    backend->emitState(PlaybackState::Playing);
    FakeRecorder* recorder = recorderFactory.lastRecorder();
    const auto recState = recorderFactory.lastState();
    emitSegment(recorder, *recState, 0, 2.0);
    emitSegment(recorder, *recState, 1, 2.0);

    session = manager.session(result.sessionId);
    QVERIFY(session->dvr.source == DvrSource::Direct);
    QVERIFY(session->dvr.available);
    QCOMPARE(session->dvr.rangeEnd, 4.0);
    QCOMPARE(session->dvr.position, 4.0);
    QVERIFY(!session->dvr.behindLive);
    QCOMPARE(backend->loadCount, 1);
    QCOMPARE(backend->loadRecordingCount, 0);
    QVERIFY(session->state == PlaybackState::Playing);
}

void PlayerManagerTest::separateModeSeekAndGoLiveSwitchSources()
{
    QTemporaryDir root;
    QVERIFY(root.isValid());
    Config config = makeDvrConfig(root, DvrMode::Separate);
    FakeBackendFactory factory;
    FakeExtractor extractor;
    FakeRecorderFactory recorderFactory;
    PlayerManager manager(factory, extractor, config, &recorderFactory);

    const auto result = manager.openChannel(makeChannel(QStringLiteral("streamer")));
    FakeBackend* backend = factory.created.first();
    extractor.complete(makeStream());
    backend->emitState(PlaybackState::Playing);
    FakeRecorder* recorder = recorderFactory.lastRecorder();
    const auto recState = recorderFactory.lastState();
    for (qint64 sequence = 0; sequence < 3; ++sequence) {
        emitSegment(recorder, *recState, sequence, 2.0);
    }

    manager.seekDvr(result.sessionId, 3.0);
    const PlayerSession* session = manager.session(result.sessionId);
    QCOMPARE(backend->loadRecordingCount, 1);
    QCOMPARE(backend->loadCount, 1);
    QVERIFY(session->buffer != nullptr);
    QCOMPARE(backend->lastRecordingUrl, session->buffer->playlistPath());
    QCOMPARE(backend->lastStartSeconds, 3.0);
    QVERIFY(session->dvr.source == DvrSource::Buffer);
    QVERIFY(session->dvr.behindLive);
    QVERIFY(session->state == PlaybackState::Starting);

    backend->emitState(PlaybackState::Playing);
    QVERIFY(manager.session(result.sessionId)->state == PlaybackState::Playing);

    manager.seekDvr(result.sessionId, 4.0);
    QCOMPARE(backend->seekCount, 1);
    QCOMPARE(backend->lastSeekSeconds, 4.0);
    QCOMPARE(manager.session(result.sessionId)->dvr.position, 4.0);

    manager.goLive(result.sessionId);
    session = manager.session(result.sessionId);
    QCOMPARE(backend->loadCount, 2);
    QCOMPARE(backend->lastUrl, QStringLiteral("https://cdn.example/stream.m3u8"));
    QVERIFY(session->dvr.source == DvrSource::Direct);
    QVERIFY(!session->dvr.behindLive);
    QCOMPARE(session->dvr.position, 6.0);
    QVERIFY(session->state == PlaybackState::Starting);
}

void PlayerManagerTest::separateModePauseResumesFromRecording()
{
    QTemporaryDir root;
    QVERIFY(root.isValid());
    Config config = makeDvrConfig(root, DvrMode::Separate);
    FakeBackendFactory factory;
    FakeExtractor extractor;
    FakeRecorderFactory recorderFactory;
    PlayerManager manager(factory, extractor, config, &recorderFactory);

    const auto result = manager.openChannel(makeChannel(QStringLiteral("streamer")));
    FakeBackend* backend = factory.created.first();
    extractor.complete(makeStream());
    backend->emitState(PlaybackState::Playing);
    FakeRecorder* recorder = recorderFactory.lastRecorder();
    const auto recState = recorderFactory.lastState();
    for (qint64 sequence = 0; sequence < 3; ++sequence) {
        emitSegment(recorder, *recState, sequence, 2.0);
    }

    manager.pause(result.sessionId);
    const PlayerSession* session = manager.session(result.sessionId);
    QVERIFY(session->state == PlaybackState::Paused);
    QCOMPARE(backend->pauseCount, 1);
    QVERIFY(session->dvr.recording);
    QVERIFY(session->dvr.source == DvrSource::Direct);
    QVERIFY(session->pendingResumePosition > 5.9);
    QCOMPARE(session->dvr.position, session->pendingResumePosition);

    emitSegment(recorder, *recState, 3, 2.0);
    emitSegment(recorder, *recState, 4, 2.0);
    session = manager.session(result.sessionId);
    QCOMPARE(session->dvr.rangeEnd, 10.0);
    QVERIFY(session->pendingResumePosition > 5.9);

    // Seeking while direct playback is paused moves the buffered resume point.
    manager.seekDvr(result.sessionId, 2.0);
    session = manager.session(result.sessionId);
    QCOMPARE(session->pendingResumePosition, 2.0);
    QCOMPARE(session->dvr.position, 2.0);
    QVERIFY(session->dvr.behindLive);
    QCOMPARE(backend->loadRecordingCount, 0);
    QCOMPARE(backend->seekCount, 0);

    emitSegment(recorder, *recState, 5, 2.0);
    QCOMPARE(manager.session(result.sessionId)->dvr.position, 2.0);

    manager.play(result.sessionId);
    session = manager.session(result.sessionId);
    QCOMPARE(backend->loadRecordingCount, 1);
    QCOMPARE(backend->lastStartSeconds, 2.0);
    QVERIFY(session->dvr.source == DvrSource::Buffer);
    QVERIFY(session->pendingResumePosition < 0.0);
    QVERIFY(session->state == PlaybackState::Starting);
    backend->emitState(PlaybackState::Playing);

    // Go Live returns to direct playback, and also works while paused direct.
    manager.goLive(result.sessionId);
    QCOMPARE(backend->loadCount, 2);
    backend->emitState(PlaybackState::Playing);
    manager.pause(result.sessionId);
    QVERIFY(manager.session(result.sessionId)->pendingResumePosition >= 0.0);
    manager.goLive(result.sessionId);
    session = manager.session(result.sessionId);
    QCOMPARE(backend->loadCount, 3);
    QVERIFY(session->pendingResumePosition < 0.0);
    QVERIFY(session->dvr.source == DvrSource::Direct);
    QVERIFY(session->state == PlaybackState::Starting);
}

void PlayerManagerTest::separateModeKeepsDirectPlaybackOnRecorderFailure()
{
    QTemporaryDir root;
    QVERIFY(root.isValid());
    Config config = makeDvrConfig(root, DvrMode::Separate);
    FakeBackendFactory factory;
    FakeExtractor extractor;
    FakeRecorderFactory recorderFactory;
    PlayerManager manager(factory, extractor, config, &recorderFactory);

    const auto result = manager.openChannel(makeChannel(QStringLiteral("streamer")));
    FakeBackend* backend = factory.created.first();
    extractor.complete(makeStream());
    backend->emitState(PlaybackState::Playing);
    FakeRecorder* recorder = recorderFactory.lastRecorder();
    const auto recState = recorderFactory.lastState();
    QVERIFY(QDir(recState->directory).exists());

    recorder->emitFailed(QStringLiteral("dvr down"));

    const PlayerSession* session = manager.session(result.sessionId);
    QVERIFY(session->state == PlaybackState::Playing);
    QVERIFY(session->dvr.source == DvrSource::Direct);
    QVERIFY(!session->dvr.recording);
    QVERIFY(!session->dvr.available);
    QCOMPARE(session->dvr.notice, QStringLiteral("dvr down"));
    QCOMPARE(backend->loadCount, 1);
    QCOMPARE(backend->stopCount, 0);
    QVERIFY(session->buffer == nullptr);
    QVERIFY(!QDir(recState->directory).exists());
}

void PlayerManagerTest::separateModeDiskLimitTrimsOldestUnpinnedSegment()
{
    QTemporaryDir root;
    QVERIFY(root.isValid());
    Config config = makeDvrConfig(root, DvrMode::Separate);
    config.dvr.diskLimitMb = 1;
    FakeBackendFactory factory;
    FakeExtractor extractor;
    FakeRecorderFactory recorderFactory;
    PlayerManager manager(factory, extractor, config, &recorderFactory);

    const auto result = manager.openChannel(makeChannel(QStringLiteral("streamer")));
    FakeBackend* backend = factory.created.first();
    extractor.complete(makeStream());
    backend->emitState(PlaybackState::Playing);
    FakeRecorder* recorder = recorderFactory.lastRecorder();
    const auto recState = recorderFactory.lastState();

    emitSegment(recorder, *recState, 0, 2.0, 400000);
    emitSegment(recorder, *recState, 1, 2.0, 400000);
    emitSegment(recorder, *recState, 2, 2.0, 400000);

    const PlayerSession* session = manager.session(result.sessionId);
    QVERIFY(session->dvr.recording);
    QVERIFY(session->dvr.available);
    QCOMPARE(session->dvr.rangeStart, 2.0);
    QCOMPARE(session->dvr.rangeEnd, 6.0);
    QCOMPARE(session->buffer->segments().size(), 2);
    QCOMPARE(session->buffer->segments().first().sequence, qint64(1));
    QCOMPARE(session->buffer->totalBytes(), qint64(800000));
    QVERIFY(!QFileInfo::exists(QDir(recState->directory).filePath(segmentFileName(0))));
    QVERIFY(QFileInfo::exists(QDir(recState->directory).filePath(segmentFileName(2))));
    QCOMPARE(backend->loadCount, 1);
    QCOMPARE(recorderFactory.lastState()->stopCount, 0);
}

void PlayerManagerTest::dvrCleanupOnStopRestartQualityAndDisconnect()
{
    QTemporaryDir root;
    QVERIFY(root.isValid());
    Config config = makeDvrConfig(root, DvrMode::Separate);
    FakeBackendFactory factory;
    FakeExtractor extractor;
    FakeRecorderFactory recorderFactory;
    PlayerManager manager(factory, extractor, config, &recorderFactory);

    const auto result = manager.openChannel(makeChannel(QStringLiteral("streamer")));
    FakeBackend* backend = factory.created.first();
    extractor.complete(makeStream());
    QCOMPARE(recorderFactory.states.size(), 1);
    const auto firstState = recorderFactory.states.at(0);
    QVERIFY(QDir(firstState->directory).exists());

    manager.stop(result.sessionId);
    QCOMPARE(firstState->stopCount, 1);
    QVERIFY(!QDir(firstState->directory).exists());
    QVERIFY(manager.session(result.sessionId)->state == PlaybackState::Stopped);
    QVERIFY(!manager.session(result.sessionId)->dvr.available);

    manager.play(result.sessionId);
    QCOMPARE(recorderFactory.states.size(), 2);
    const auto secondState = recorderFactory.states.at(1);
    QCOMPARE(secondState->startCount, 1);
    QVERIFY(QDir(secondState->directory).exists());
    QVERIFY(secondState->directory != firstState->directory);

    const int stopBeforeRestart = backend->stopCount;
    manager.restart(result.sessionId);
    QCOMPARE(secondState->stopCount, 1);
    QVERIFY(!QDir(secondState->directory).exists());
    QCOMPARE(backend->stopCount, stopBeforeRestart + 1);
    QCOMPARE(extractor.extractCount, 2);
    QVERIFY(manager.session(result.sessionId)->state == PlaybackState::Resolving);

    extractor.complete(makeStream());
    QCOMPARE(recorderFactory.states.size(), 3);
    const auto thirdState = recorderFactory.states.at(2);
    QVERIFY(QDir(thirdState->directory).exists());

    const int stopBeforeQuality = backend->stopCount;
    manager.setQuality(result.sessionId, QStringLiteral("720p"));
    QCOMPARE(thirdState->stopCount, 1);
    QVERIFY(!QDir(thirdState->directory).exists());
    QCOMPARE(backend->stopCount, stopBeforeQuality + 1);
    QCOMPARE(extractor.extractCount, 3);
    QVERIFY(manager.session(result.sessionId)->state == PlaybackState::Resolving);
    QVERIFY(!manager.session(result.sessionId)->dvr.available);

    extractor.complete(makeStream());
    QCOMPARE(recorderFactory.states.size(), 4);
    const auto fourthState = recorderFactory.states.at(3);
    QVERIFY(QDir(fourthState->directory).exists());

    manager.closeSession(result.sessionId);
    QCOMPARE(fourthState->stopCount, 1);
    QVERIFY(!QDir(fourthState->directory).exists());
    QCOMPARE(manager.sessionCount(), 0);
}

void PlayerManagerTest::dvrCleanupOnManagerDestruction()
{
    QTemporaryDir root;
    QVERIFY(root.isValid());
    Config config = makeDvrConfig(root, DvrMode::Separate);
    FakeBackendFactory factory;
    FakeExtractor extractor;
    FakeRecorderFactory recorderFactory;
    QString directory;

    {
        PlayerManager manager(factory, extractor, config, &recorderFactory);
        const auto result = manager.openChannel(makeChannel(QStringLiteral("streamer")));
        extractor.complete(makeStream());
        FakeRecorder* recorder = recorderFactory.lastRecorder();
        const auto recState = recorderFactory.lastState();
        directory = recState->directory;
        emitSegment(recorder, *recState, 0, 2.0);
        QVERIFY(QDir(directory).exists());
    }

    QCOMPARE(recorderFactory.lastState()->stopCount, 1);
    QVERIFY(!recorderFactory.lastState()->alive);
    QVERIFY(!QDir(directory).exists());
}

QTEST_GUILESS_MAIN(PlayerManagerTest)

#include "test_player_manager.moc"
