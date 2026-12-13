#include "app/config.h"
#include "core/player/iplayer_backend.h"
#include "core/player/istream_extractor.h"
#include "core/player/player_manager.h"
#include "core/player/player_session.h"

#include <QDateTime>
#include <QSignalSpy>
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
    best.label = QStringLiteral("Best available");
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
    return stream;
}

class FakeBackend final : public IPlayerBackend
{
public:
    explicit FakeBackend(int* releaseCounter)
        : m_releaseCounter(releaseCounter)
    {
    }

    int loadCount = 0;
    int playCount = 0;
    int pauseCount = 0;
    int stopCount = 0;
    QString lastUrl;
    QString lastSelector;
    bool lastUseYtdl = false;

    void load(const QString& url, bool useYtdl, const QString& formatSelector) override
    {
        ++loadCount;
        lastUrl = url;
        lastUseYtdl = useYtdl;
        lastSelector = formatSelector;
    }
    void play() override { ++playCount; }
    void pause() override { ++pauseCount; }
    void stop() override { ++stopCount; }
    void setVolume(int volume) override { m_volume = volume; }
    void setMute(bool muted) override { m_muted = muted; }
    int volume() const override { return m_volume; }
    bool muted() const override { return m_muted; }
    void release() override { ++*m_releaseCounter; }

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

QTEST_GUILESS_MAIN(PlayerManagerTest)

#include "test_player_manager.moc"
