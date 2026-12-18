#include "webp_fixture.h"

#include "core/platform/avatar_source.h"
#include "core/platform/platform_registry.h"
#include "database/avatar_store.h"
#include "services/avatar_service.h"

#include <QDateTime>
#include <QHash>
#include <QHostAddress>
#include <QImage>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QSignalSpy>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTest>

namespace {

Channel makeChannel(qint64 id, bool online)
{
    Channel channel;
    channel.id = id;
    channel.platformId = QStringLiteral("fake");
    channel.platformChannelId = QStringLiteral("chan");
    channel.canonicalUrl = QStringLiteral("https://example.test/chan");
    channel.displayName = QStringLiteral("Chan");
    channel.online = online;
    return channel;
}

class FakeAvatarStore final : public IAvatarStore
{
public:
    QList<StoredAvatar> avatars;

    QList<StoredAvatar> load(QString*) override { return avatars; }

    bool save(const StoredAvatar& avatar, QString*) override
    {
        for (StoredAvatar& existing : avatars) {
            if (existing.channelId == avatar.channelId) {
                existing = avatar;
                return true;
            }
        }
        avatars.append(avatar);
        return true;
    }

    bool remove(qint64 channelId, QString*) override
    {
        avatars.removeIf([channelId](const StoredAvatar& avatar) {
            return avatar.channelId == channelId;
        });
        return true;
    }
};

class TestAvatarSource final : public IAvatarSource
{
public:
    QStringList urls;
    bool jsonFirst = false;

    QList<QUrl> lookupUrls(const QString&, const QString&) const override
    {
        QList<QUrl> result;
        for (const QString& url : urls) {
            result.append(QUrl(url));
        }
        return result;
    }

    QString avatarUrl(int lookupIndex, const QByteArray& response) const override
    {
        if (lookupIndex == 0 && jsonFirst) {
            const QJsonDocument document = QJsonDocument::fromJson(response);
            if (!document.isObject()) {
                return QString();
            }
            return document.object()
                .value(QStringLiteral("user"))
                .toObject()
                .value(QStringLiteral("profile_pic"))
                .toString();
        }
        return platform_metadata::openGraphImage(response);
    }
};

class TestAdapter final : public IPlatformAdapter
{
public:
    TestAvatarSource source;

    QString id() const override { return QStringLiteral("fake"); }
    QString displayName() const override { return QStringLiteral("Fake"); }
    bool matches(const QUrl&) const override { return false; }
    std::optional<ChannelUrl> parse(const QString&) const override { return std::nullopt; }
    const IAvatarSource* avatarSource() const override { return &source; }
};

// Minimal loopback HTTP server that answers the avatar lookups used by the
// tests. It never talks to the internet.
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
        const QByteArray path = requestLine.value(1);
        m_buffers.remove(socket);
        socket->disconnect(this);
        hits.append(QString::fromUtf8(path));

        QByteArray contentType = "text/plain";
        QByteArray body;
        QByteArray status = "200 OK";

        if (path == "/api") {
            contentType = "application/json";
            body = QStringLiteral("{\"user\":{\"profile_pic\":\"%1/image.webp\"}}")
                       .arg(baseUrl())
                       .toUtf8();
        } else if (path == "/page") {
            contentType = "text/html";
            body = QStringLiteral("<html><head><meta property=\"og:image\" content=\"%1/image.webp\">"
                                  "</head></html>")
                       .arg(baseUrl())
                       .toUtf8();
        } else if (path == "/image.webp") {
            contentType = "image/webp";
            body = webpFixture();
        } else {
            status = "404 Not Found";
            body = "missing";
        }

        socket->write("HTTP/1.1 " + status + "\r\nContent-Type: " + contentType
                      + "\r\nContent-Length: " + QByteArray::number(body.size())
                      + "\r\nConnection: close\r\n\r\n" + body);
        socket->disconnectFromHost();
    }

    QTcpServer m_server;
    QHash<QTcpSocket*, QByteArray> m_buffers;
};

std::unique_ptr<PlatformRegistry> makeRegistry(TestAdapter** adapter)
{
    auto registry = std::make_unique<PlatformRegistry>();
    auto owned = std::make_unique<TestAdapter>();
    *adapter = owned.get();
    registry->registerAdapter(std::move(owned));
    return registry;
}} // namespace

class AvatarServiceTest : public QObject
{
    Q_OBJECT

private slots:
    void loadsStoredAvatarWithoutNetwork();
    void manualRefreshRefetchesStoredAvatar();
    void fetchesAvatarForOnlineChannel();
    void fallsBackToTheNextLookup();
    void reportsUnavailableWhenNoSourceExists();
};

void AvatarServiceTest::loadsStoredAvatarWithoutNetwork()
{
    TestServer server;
    TestAdapter* adapter = nullptr;
    const auto registry = makeRegistry(&adapter);
    Q_UNUSED(adapter);

    QImage image(8, 8, QImage::Format_ARGB32);
    image.fill(Qt::red);
    FakeAvatarStore store;
    store.avatars.append({7, image, QStringLiteral("https://example.test/avatar.webp"),
                          QDateTime::currentDateTimeUtc()});

    QNetworkAccessManager network;
    AvatarService service(store, *registry, network, 24);
    QSignalSpy ready(&service, &AvatarService::avatarReady);

    service.load();
    service.setChannels({makeChannel(7, false)});

    QCOMPARE(ready.count(), 1);
    const QImage shown = ready.first().at(1).value<QImage>();
    QCOMPARE(shown.size(), image.size());
    QCOMPARE(shown.pixelColor(0, 0), image.pixelColor(0, 0));
    QVERIFY(server.hits.isEmpty());

    // A second reconciliation keeps the tiles in place and does not re-emit.
    service.setChannels({makeChannel(7, false)});
    QCOMPARE(ready.count(), 1);
    QVERIFY(server.hits.isEmpty());
}

void AvatarServiceTest::manualRefreshRefetchesStoredAvatar()
{
    TestServer server;
    TestAdapter* adapter = nullptr;
    const auto registry = makeRegistry(&adapter);
    adapter->source.urls = {server.baseUrl() + QStringLiteral("/api")};
    adapter->source.jsonFirst = true;

    QImage image(8, 8, QImage::Format_ARGB32);
    image.fill(Qt::blue);
    FakeAvatarStore store;
    store.avatars.append({9, image, QStringLiteral("https://example.test/old.webp"),
                          QDateTime::currentDateTimeUtc()});

    QNetworkAccessManager network;
    AvatarService service(store, *registry, network, 24);
    QSignalSpy ready(&service, &AvatarService::avatarReady);

    service.load();
    service.setChannels({makeChannel(9, false)});
    QCOMPARE(ready.count(), 1);
    QVERIFY(server.hits.isEmpty());

    service.refreshAll();

    QTRY_COMPARE_WITH_TIMEOUT(ready.count(), 2, 8000);
    QCOMPARE(server.hits.count(QStringLiteral("/api")), 1);
    QCOMPARE(server.hits.count(QStringLiteral("/image.webp")), 1);
    QCOMPARE(store.avatars.first().sourceUrl, server.baseUrl() + QStringLiteral("/image.webp"));
}

void AvatarServiceTest::fetchesAvatarForOnlineChannel()
{
    TestServer server;
    TestAdapter* adapter = nullptr;
    const auto registry = makeRegistry(&adapter);
    adapter->source.urls = {server.baseUrl() + QStringLiteral("/api")};
    adapter->source.jsonFirst = true;

    FakeAvatarStore store;
    QNetworkAccessManager network;
    AvatarService service(store, *registry, network, 24);
    QSignalSpy ready(&service, &AvatarService::avatarReady);
    QSignalSpy unavailable(&service, &AvatarService::avatarUnavailable);

    // Online channels have a live preview and still get an avatar, because the
    // profile image is also used outside the browser tile.
    service.setChannels({makeChannel(11, true)});

    QTRY_COMPARE_WITH_TIMEOUT(ready.count(), 1, 8000);
    QCOMPARE(unavailable.count(), 0);
    QCOMPARE(server.hits.count(QStringLiteral("/api")), 1);
    QCOMPARE(server.hits.count(QStringLiteral("/image.webp")), 1);

    QCOMPARE(store.avatars.size(), 1);
    QCOMPARE(store.avatars.first().channelId, 11);
    QCOMPARE(store.avatars.first().sourceUrl, server.baseUrl() + QStringLiteral("/image.webp"));
    QVERIFY(!store.avatars.first().image.isNull());
    QVERIFY(store.avatars.first().fetchedAt.isValid());
}

void AvatarServiceTest::fallsBackToTheNextLookup()
{
    TestServer server;
    TestAdapter* adapter = nullptr;
    const auto registry = makeRegistry(&adapter);
    adapter->source.urls = {server.baseUrl() + QStringLiteral("/missing"),
                            server.baseUrl() + QStringLiteral("/page")};

    FakeAvatarStore store;
    QNetworkAccessManager network;
    AvatarService service(store, *registry, network, 24);
    QSignalSpy ready(&service, &AvatarService::avatarReady);
    QSignalSpy unavailable(&service, &AvatarService::avatarUnavailable);

    service.setChannels({makeChannel(12, false)});

    QTRY_COMPARE_WITH_TIMEOUT(ready.count(), 1, 8000);
    QCOMPARE(unavailable.count(), 0);

    // The first document failed, so the page fallback supplied the image.
    QVERIFY(server.hits.contains(QStringLiteral("/missing")));
    QVERIFY(server.hits.contains(QStringLiteral("/page")));
    QCOMPARE(server.hits.count(QStringLiteral("/image.webp")), 1);
    QCOMPARE(store.avatars.size(), 1);
}

void AvatarServiceTest::reportsUnavailableWhenNoSourceExists()
{
    TestServer server;
    PlatformRegistry registry;

    FakeAvatarStore store;
    QNetworkAccessManager network;
    AvatarService service(store, registry, network, 24);
    QSignalSpy ready(&service, &AvatarService::avatarReady);
    QSignalSpy unavailable(&service, &AvatarService::avatarUnavailable);

    Channel channel = makeChannel(13, false);
    channel.platformId = QStringLiteral("unknown");
    service.setChannels({channel});

    QCOMPARE(unavailable.count(), 1);
    QCOMPARE(ready.count(), 0);

    // Unsupported platforms are not retried on the next tick.
    QTest::qWait(1200);
    QCOMPARE(unavailable.count(), 1);
    QVERIFY(server.hits.isEmpty());
}

QTEST_GUILESS_MAIN(AvatarServiceTest)

#include "test_avatar.moc"
