#include "core/platform/platform_registry.h"
#include "services/preview_service.h"
#include "services/process_runner.h"

#include <QBuffer>
#include <QHostAddress>
#include <QImage>
#include <QNetworkAccessManager>
#include <QSignalSpy>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTest>

#include <memory>

namespace {

class ImageServer final : public QObject
{
public:
    explicit ImageServer(QByteArray responseBody)
        : m_body(std::move(responseBody))
    {
        connect(&m_server, &QTcpServer::newConnection, this, [this]() { accept(); });
        m_server.listen(QHostAddress::LocalHost, 0);
    }

    QString url() const
    {
        return QStringLiteral("http://127.0.0.1:%1/thumb.png").arg(m_server.serverPort());
    }

    int hits = 0;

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
        m_buffers.remove(socket);
        socket->disconnect(this);
        ++hits;

        socket->write("HTTP/1.1 200 OK\r\nContent-Type: image/png\r\nContent-Length: "
                      + QByteArray::number(m_body.size()) + "\r\nConnection: close\r\n\r\n" + m_body);
        socket->disconnectFromHost();
    }

    QTcpServer m_server;
    QHash<QTcpSocket*, QByteArray> m_buffers;
    QByteArray m_body;
};

class FakePreviewAdapter final : public IPlatformAdapter
{
public:
    FakePreviewAdapter(QString id, QString thumbnail)
        : m_id(std::move(id))
        , m_thumbnail(std::move(thumbnail))
    {
    }

    QString id() const override { return m_id; }
    QString displayName() const override { return QStringLiteral("Fake"); }
    bool matches(const QUrl&) const override { return false; }
    std::optional<ChannelUrl> parse(const QString&) const override { return std::nullopt; }
    QString thumbnailUrl(const QString&) const override { return m_thumbnail; }

private:
    QString m_id;
    QString m_thumbnail;
};

QByteArray pngBytes()
{
    QImage image(8, 8, QImage::Format_RGB32);
    image.fill(Qt::red);
    QByteArray bytes;
    QBuffer buffer(&bytes);
    buffer.open(QIODevice::WriteOnly);
    image.save(&buffer, "PNG");
    return bytes;
}

Channel makeChannel(qint64 id, bool online, const QString& platformId = QStringLiteral("fake"))
{
    Channel channel;
    channel.id = id;
    channel.platformId = platformId;
    channel.platformChannelId = QStringLiteral("chan");
    channel.canonicalUrl = QStringLiteral("https://example.test/@chan");
    channel.probeUrl = QStringLiteral("https://example.test/@chan/live");
    channel.displayName = QStringLiteral("Chan");
    channel.online = online;
    return channel;
}

} // namespace

class PreviewTest : public QObject
{
    Q_OBJECT

private slots:
    void dueAfterStatusCheck();
    void resolutionUsesProbeUrl();
    void previewFollowsOnlineChecks();
    void platformEnabledCanBeDisabled();
};

void PreviewTest::dueAfterStatusCheck()
{
    QVERIFY(!previewDueAfterStatusCheck(0, 5, true));
    QVERIFY(previewDueAfterStatusCheck(1, 5, false));
    QVERIFY(previewDueAfterStatusCheck(2, 5, false));
    QVERIFY(!previewDueAfterStatusCheck(1, 5, true));
    QVERIFY(!previewDueAfterStatusCheck(4, 5, true));
    QVERIFY(previewDueAfterStatusCheck(5, 5, true));
    QVERIFY(previewDueAfterStatusCheck(2, 1, true));
}

void PreviewTest::resolutionUsesProbeUrl()
{
    const Channel channel = makeChannel(1, true);
    QCOMPARE(previewResolutionUrl(channel), channel.probeUrl);

    Channel video = channel;
    video.probeUrl.clear();
    QCOMPARE(previewResolutionUrl(video), video.canonicalUrl);
}

void PreviewTest::previewFollowsOnlineChecks()
{
    const QByteArray image = pngBytes();
    QVERIFY(!image.isEmpty());
    ImageServer server(image);

    PlatformRegistry registry;
    registry.registerAdapter(std::make_unique<FakePreviewAdapter>(QStringLiteral("fake"), server.url()));

    ProcessRunner runner;
    QNetworkAccessManager network;
    PreviewService service(runner, registry, network, QStringLiteral("C:/missing/yt-dlp.exe"),
                           QStringLiteral("C:/missing/ffmpeg.exe"), QString());
    service.setEveryNStatusChecks(5);
    service.setConcurrency(3);
    service.setResolveTtlMinutes(3);

    QSignalSpy ready(&service, &PreviewService::previewReady);
    QSignalSpy unavailable(&service, &PreviewService::previewUnavailable);

    Channel channel = makeChannel(1, false);
    service.setChannels({channel});
    service.setActive(true);

    // The first online check with no preview retrieves one.
    channel.online = true;
    service.setChannels({channel});
    service.recordStatusCheck(channel.id, true);
    QTRY_COMPARE(ready.count(), 1);
    QCOMPARE(server.hits, 1);

    // Nothing runs on a timer while no status check is due.
    QTest::qWait(100);
    QCOMPARE(server.hits, 1);

    // Checks 2 through 4 do not refresh an existing preview.
    for (int check = 2; check <= 4; ++check) {
        service.recordStatusCheck(channel.id, true);
        QTest::qWait(20);
        QCOMPARE(server.hits, 1);
    }

    // The fifth successful online check refreshes it.
    service.recordStatusCheck(channel.id, true);
    QTRY_COMPARE(ready.count(), 2);
    QCOMPARE(server.hits, 2);

    // Offline status drops the old preview and resets the check count.
    channel.online = false;
    service.setChannels({channel});
    service.recordStatusCheck(channel.id, false);
    QCOMPARE(unavailable.count(), 1);

    // Coming back online retrieves a fresh preview on its first check.
    channel.online = true;
    service.setChannels({channel});
    service.recordStatusCheck(channel.id, true);
    QTRY_COMPARE(ready.count(), 3);
    QCOMPARE(server.hits, 3);

    // A refresh that becomes due while hidden waits until the view is active.
    service.setActive(false);
    for (int check = 2; check <= 5; ++check) {
        service.recordStatusCheck(channel.id, true);
    }
    QTest::qWait(50);
    QCOMPARE(server.hits, 3);
    service.setActive(true);
    QTRY_COMPARE(ready.count(), 4);
    QCOMPARE(server.hits, 4);
}

void PreviewTest::platformEnabledCanBeDisabled()
{
    const QByteArray image = pngBytes();
    QVERIFY(!image.isEmpty());
    ImageServer server(image);

    PlatformRegistry registry;
    registry.registerAdapter(std::make_unique<FakePreviewAdapter>(QStringLiteral("fake"), server.url()));
    registry.registerAdapter(std::make_unique<FakePreviewAdapter>(QStringLiteral("other"), server.url()));

    ProcessRunner runner;
    QNetworkAccessManager network;
    PreviewService service(runner, registry, network, QStringLiteral("C:/missing/yt-dlp.exe"),
                           QStringLiteral("C:/missing/ffmpeg.exe"), QString());
    service.setPlatformEnabled(QStringLiteral(" FAKE "), false);
    QVERIFY(!service.platformEnabled(QStringLiteral("fake")));
    QVERIFY(service.platformEnabled(QStringLiteral("other")));

    QSignalSpy ready(&service, &PreviewService::previewReady);
    const Channel fake = makeChannel(1, true, QStringLiteral("fake"));
    const Channel other = makeChannel(2, true, QStringLiteral("other"));
    service.setChannels({fake, other});
    service.setActive(true);

    service.recordStatusCheck(fake.id, true);
    service.recordStatusCheck(fake.id, true);
    service.recordStatusCheck(other.id, true);
    QTRY_COMPARE(ready.count(), 1);
    QCOMPARE(ready.first().at(0).toLongLong(), other.id);
    QCOMPARE(server.hits, 1);

    // Repeated checks and reactivation never fetch a disabled platform.
    service.setActive(false);
    service.setActive(true);
    service.recordStatusCheck(fake.id, true);
    QTest::qWait(50);
    QCOMPARE(ready.count(), 1);
    QCOMPARE(server.hits, 1);

    // Enabling the platform again resumes fetching on the next online check.
    service.setPlatformEnabled(QStringLiteral("fake"), true);
    service.recordStatusCheck(fake.id, true);
    QTRY_COMPARE(ready.count(), 2);
    QCOMPARE(ready.last().at(0).toLongLong(), fake.id);
    QCOMPARE(server.hits, 2);
}

QTEST_GUILESS_MAIN(PreviewTest)

#include "test_preview.moc"
