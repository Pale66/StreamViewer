#include "core/platform/platform_registry.h"
#include "core/platform/status_source.h"
#include "services/process_runner.h"
#include "services/status_service.h"

#include <QDateTime>
#include <QHostAddress>
#include <QNetworkAccessManager>
#include <QSignalSpy>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTest>
#include <QTimeZone>

namespace {

const IStatusSource* statusSourceFor(PlatformRegistry& registry, const QString& platformId)
{
    const IPlatformAdapter* adapter = registry.adapterForId(platformId);
    return adapter ? adapter->statusSource() : nullptr;
}

QByteArray headerValue(const StatusLookupRequest& request, const QByteArray& name)
{
    for (const auto& header : request.headers) {
        if (header.first.compare(name, Qt::CaseInsensitive) == 0) {
            return header.second;
        }
    }
    return {};
}

class FakeStatusSource final : public IStatusSource
{
public:
    QString url;

    QList<StatusLookupRequest> lookupRequests(const QString& probeUrl, const QString&) const override
    {
        const QString target = !probeUrl.isEmpty() ? probeUrl : url;
        if (target.isEmpty()) {
            return {};
        }
        StatusLookupRequest request;
        request.url = QUrl(target);
        return {request};
    }

    std::optional<StatusProbeResult> parseStatus(int lookupIndex, const QByteArray& response) const override
    {
        if (lookupIndex != 0) {
            return std::nullopt;
        }
        const QString text = QString::fromUtf8(response).trimmed();
        if (text == QStringLiteral("LIVE")) {
            StatusProbeResult result;
            result.online = true;
            result.startedAt = QDateTime::fromSecsSinceEpoch(1700000000, QTimeZone::UTC);
            return result;
        }
        if (text == QStringLiteral("OFFLINE")) {
            return StatusProbeResult{};
        }
        return std::nullopt;
    }
};

class FakeStatusAdapter final : public IPlatformAdapter
{
public:
    FakeStatusSource source;

    QString id() const override { return QStringLiteral("fake"); }
    QString displayName() const override { return QStringLiteral("Fake"); }
    bool matches(const QUrl&) const override { return false; }
    std::optional<ChannelUrl> parse(const QString&) const override { return std::nullopt; }
    const IStatusSource* statusSource() const override { return &source; }
};

class TestServer final : public QObject
{
public:
    TestServer()
    {
        connect(&m_server, &QTcpServer::newConnection, this, [this]() { accept(); });
        m_server.listen(QHostAddress::LocalHost, 0);
    }

    QString baseUrl() const
    {
        return QStringLiteral("http://127.0.0.1:%1").arg(m_server.serverPort());
    }

    QByteArray body = QByteArrayLiteral("LIVE\n");
    QStringList hits;

private:
    void accept()
    {
        while (QTcpSocket* socket = m_server.nextPendingConnection()) {
            connect(socket, &QTcpSocket::readyRead, this, [this, socket]() { handle(socket); });
            connect(socket, &QTcpSocket::disconnected, socket, &QObject::deleteLater);
        }
    }

    void handle(QTcpSocket* socket)
    {
        QByteArray& buffer = m_buffers[socket];
        buffer += socket->readAll();
        const int headerEnd = buffer.indexOf("\r\n\r\n");
        if (headerEnd < 0) {
            return;
        }

        const QList<QByteArray> requestLine = buffer.left(headerEnd).split('\n').value(0).trimmed().split(' ');
        hits.append(QString::fromUtf8(requestLine.value(1)));
        m_buffers.remove(socket);
        socket->disconnect(this);

        socket->write("HTTP/1.1 200 OK\r\nContent-Type: text/plain\r\nContent-Length: "
                      + QByteArray::number(body.size()) + "\r\nConnection: close\r\n\r\n" + body);
        socket->disconnectFromHost();
    }

    QTcpServer m_server;
    QHash<QTcpSocket*, QByteArray> m_buffers;
};

Channel makeChannel(qint64 id)
{
    Channel channel;
    channel.id = id;
    channel.platformId = QStringLiteral("fake");
    channel.platformChannelId = QStringLiteral("chan");
    channel.canonicalUrl = QStringLiteral("https://example.test/chan");
    channel.displayName = QStringLiteral("Chan");
    return channel;
}

} // namespace

class StatusServiceTest : public QObject
{
    Q_OBJECT

private slots:
    void twitchStatusSource();
    void youtubeStatusSource();
    void kickStatusSource();
    void httpLookupUpdatesStatus();
    void indeterminateLookupFallsBackToYtDlp();
    void recheckAllProbesChannelsImmediately();
};

void StatusServiceTest::twitchStatusSource()
{
    PlatformRegistry registry;
    const IStatusSource* source = statusSourceFor(registry, QStringLiteral("twitch"));
    QVERIFY(source);

    const QList<StatusLookupRequest> requests = source->lookupRequests(
        QStringLiteral("https://www.twitch.tv/zackrawrr"), QStringLiteral("zackrawrr"));
    QCOMPARE(requests.size(), 1);
    QCOMPARE(requests.first().url, QUrl(QStringLiteral("https://gql.twitch.tv/gql")));
    QCOMPARE(requests.first().method, QByteArrayLiteral("POST"));
    QVERIFY(!headerValue(requests.first(), QByteArrayLiteral("Client-ID")).isEmpty());
    QVERIFY(requests.first().body.contains("zackrawrr"));

    const std::optional<StatusProbeResult> live = source->parseStatus(
        0,
        QByteArrayLiteral(R"({"data":{"users":[{"login":"zackrawrr","stream":{"id":"1","createdAt":"2026-12-16T18:55:55Z"}}]}})"));
    QVERIFY(live.has_value());
    QVERIFY(live->online);
    QCOMPARE(live->startedAt, QDateTime::fromString(QStringLiteral("2026-12-16T18:55:55Z"), Qt::ISODate).toUTC());

    const std::optional<StatusProbeResult> offline = source->parseStatus(
        0, QByteArrayLiteral(R"({"data":{"users":[{"login":"shroud","stream":null}]}})"));
    QVERIFY(offline.has_value());
    QVERIFY(!offline->online);

    // Missing users, errors, and junk are indeterminate so yt-dlp is tried.
    QVERIFY(!source->parseStatus(0, QByteArrayLiteral(R"({"data":{}})")).has_value());
    QVERIFY(!source->parseStatus(0, QByteArrayLiteral(R"({"errors":[{"message":"bad"}]})")).has_value());
    QVERIFY(!source->parseStatus(0, QByteArrayLiteral("<html>")).has_value());
}

void StatusServiceTest::youtubeStatusSource()
{
    PlatformRegistry registry;
    const IStatusSource* source = statusSourceFor(registry, QStringLiteral("youtube"));
    QVERIFY(source);

    const QList<StatusLookupRequest> requests = source->lookupRequests(
        QStringLiteral("https://www.youtube.com/@LofiGirl/live"), QStringLiteral("handle:lofigirl"));
    QCOMPARE(requests.size(), 1);
    QCOMPARE(requests.first().url, QUrl(QStringLiteral("https://www.youtube.com/@LofiGirl/live")));
    QCOMPARE(requests.first().method, QByteArrayLiteral("GET"));

    const std::optional<StatusProbeResult> live = source->parseStatus(
        0,
        QByteArrayLiteral(R"(<script>var x = {\"liveBroadcastDetails\":{\"isLiveNow\":true,\"startTimestamp\":\"2026-11-03T18:00:39+00:00\"}};</script>)"));
    QVERIFY(live.has_value());
    QVERIFY(live->online);
    QCOMPARE(live->startedAt, QDateTime::fromString(QStringLiteral("2026-11-03T18:00:39+00:00"), Qt::ISODate).toUTC());

    const std::optional<StatusProbeResult> unescaped = source->parseStatus(
        0,
        QByteArrayLiteral(R"({"liveBroadcastDetails":{"isLiveNow":true,"startTimestamp":"2026-11-03T18:00:39+00:00"}})"));
    QVERIFY(unescaped.has_value());
    QVERIFY(unescaped->online);

    const std::optional<StatusProbeResult> offlineChannel = source->parseStatus(
        0, QByteArrayLiteral(R"(<script>var x = {\"channelMetadataRenderer\":{\"title\":\"X\"}};</script>)"));
    QVERIFY(offlineChannel.has_value());
    QVERIFY(!offlineChannel->online);

    const std::optional<StatusProbeResult> offlineVideo = source->parseStatus(
        0,
        QByteArrayLiteral(R"({\"liveBroadcastDetails\":{\"isLiveNow\":false},\"videoDetails\":{}})"));
    QVERIFY(offlineVideo.has_value());
    QVERIFY(!offlineVideo->online);

    // A bare or bot page carries neither marker and must not look offline.
    QVERIFY(!source->parseStatus(0, QByteArrayLiteral("<html><title> - YouTube</title></html>")).has_value());
}

void StatusServiceTest::kickStatusSource()
{
    PlatformRegistry registry;
    const IStatusSource* source = statusSourceFor(registry, QStringLiteral("kick"));
    QVERIFY(source);

    const QList<StatusLookupRequest> requests = source->lookupRequests(
        QStringLiteral("https://kick.com/xqc"), QStringLiteral("xqc"));
    QCOMPARE(requests.size(), 1);
    QCOMPARE(requests.first().url, QUrl(QStringLiteral("https://kick.com/api/v2/channels/xqc")));
    QCOMPARE(requests.first().method, QByteArrayLiteral("GET"));

    const std::optional<StatusProbeResult> offline = source->parseStatus(
        0, QByteArrayLiteral(R"({"slug":"xqc","livestream":null})"));
    QVERIFY(offline.has_value());
    QVERIFY(!offline->online);

    const std::optional<StatusProbeResult> live = source->parseStatus(
        0,
        QByteArrayLiteral(R"({"slug":"xqc","livestream":{"is_live":true,"created_at":"2026-12-17 10:00:00"}})"));
    QVERIFY(live.has_value());
    QVERIFY(live->online);
    QCOMPARE(live->startedAt, QDateTime(QDate(2026, 12, 17), QTime(10, 0), QTimeZone::UTC));

    const std::optional<StatusProbeResult> notLive = source->parseStatus(
        0, QByteArrayLiteral(R"({"livestream":{"is_live":false}})"));
    QVERIFY(notLive.has_value());
    QVERIFY(!notLive->online);

    QVERIFY(!source->parseStatus(0, QByteArrayLiteral(R"({"slug":"xqc"})")).has_value());
    QVERIFY(!source->parseStatus(0, QByteArrayLiteral("not json")).has_value());
}

void StatusServiceTest::httpLookupUpdatesStatus()
{
    TestServer server;
    PlatformRegistry registry;
    auto adapter = std::make_unique<FakeStatusAdapter>();
    FakeStatusAdapter* fake = adapter.get();
    registry.registerAdapter(std::move(adapter));

    ProcessRunner runner;
    QNetworkAccessManager network;
    StatusService service(runner, registry, network, QStringLiteral("C:/missing/yt-dlp.exe"), QString());

    Channel channel = makeChannel(1);
    channel.probeUrl = server.baseUrl() + QStringLiteral("/status");
    fake->source.url = channel.probeUrl;

    QSignalSpy updated(&service, &StatusService::statusUpdated);
    QSignalSpy failed(&service, &StatusService::probeFailed);

    service.setChannels({channel}, 60);
    service.start();

    QTRY_COMPARE_WITH_TIMEOUT(updated.count(), 1, 8000);
    QCOMPARE(failed.count(), 0);
    QCOMPARE(server.hits.count(QStringLiteral("/status")), 1);
    QCOMPARE(updated.first().at(0).toLongLong(), 1);
    QCOMPARE(updated.first().at(1).toBool(), true);
    QCOMPARE(updated.first().at(2).value<QDateTime>(),
             QDateTime::fromSecsSinceEpoch(1700000000, QTimeZone::UTC));
    service.stop();
}

void StatusServiceTest::indeterminateLookupFallsBackToYtDlp()
{
    TestServer server;
    server.body = QByteArrayLiteral("GARBAGE\n");
    PlatformRegistry registry;
    auto adapter = std::make_unique<FakeStatusAdapter>();
    FakeStatusAdapter* fake = adapter.get();
    registry.registerAdapter(std::move(adapter));

    ProcessRunner runner;
    QNetworkAccessManager network;
    StatusService service(runner, registry, network, QStringLiteral("C:/missing/yt-dlp.exe"), QString());

    Channel channel = makeChannel(2);
    channel.probeUrl = server.baseUrl() + QStringLiteral("/status");
    fake->source.url = channel.probeUrl;

    QSignalSpy updated(&service, &StatusService::statusUpdated);
    QSignalSpy failed(&service, &StatusService::probeFailed);

    service.setChannels({channel}, 60);
    service.start();

    QTRY_COMPARE_WITH_TIMEOUT(failed.count(), 1, 8000);
    QCOMPARE(updated.count(), 0);
    QCOMPARE(server.hits.count(QStringLiteral("/status")), 1);
    QVERIFY(failed.first().at(1).toString().contains(QStringLiteral("yt-dlp")));
    service.stop();
}

void StatusServiceTest::recheckAllProbesChannelsImmediately()
{
    TestServer server;
    PlatformRegistry registry;
    auto adapter = std::make_unique<FakeStatusAdapter>();
    FakeStatusAdapter* fake = adapter.get();
    registry.registerAdapter(std::move(adapter));

    ProcessRunner runner;
    QNetworkAccessManager network;
    StatusService service(runner, registry, network, QStringLiteral("C:/missing/yt-dlp.exe"), QString());

    Channel first = makeChannel(1);
    Channel second = makeChannel(2);
    first.probeUrl = server.baseUrl() + QStringLiteral("/one");
    second.probeUrl = server.baseUrl() + QStringLiteral("/two");
    fake->source.url = server.baseUrl();

    QSignalSpy updated(&service, &StatusService::statusUpdated);
    service.setChannels({first, second}, 3600);
    service.recheckAll();
    service.start();

    QTRY_COMPARE_WITH_TIMEOUT(updated.count(), 2, 8000);
    QCOMPARE(server.hits.count(QStringLiteral("/one")), 1);
    QCOMPARE(server.hits.count(QStringLiteral("/two")), 1);
    service.stop();
}

QTEST_GUILESS_MAIN(StatusServiceTest)

#include "test_status.moc"
