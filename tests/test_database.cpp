#include "database/channel_store.h"
#include "database/database.h"

#include <QDateTime>
#include <QFileInfo>
#include <QTemporaryDir>
#include <QTest>

namespace {

Channel sampleChannel()
{
    Channel channel;
    channel.platformId = QStringLiteral("twitch");
    channel.platformChannelId = QStringLiteral("streamer");
    channel.canonicalUrl = QStringLiteral("https://www.twitch.tv/streamer");
    channel.displayName = QStringLiteral("Streamer");
    channel.probeUrl = channel.canonicalUrl;
    channel.thumbnailUrl = QStringLiteral("https://example/thumb.jpg");
    return channel;
}

} // namespace

class DatabaseTest : public QObject
{
    Q_OBJECT

private slots:
    void openAndMigrate();
    void rejectsOperationsWhenClosed();
    void addsLoadsAndRemovesChannels();
    void rejectsDuplicateChannel();
    void persistsAcrossReopen();
};

void DatabaseTest::openAndMigrate()
{
    QTemporaryDir directory;
    QVERIFY(directory.isValid());

    Database database(directory.filePath(QStringLiteral("channels.db")));
    QString error;
    QVERIFY2(database.open(&error), qPrintable(error));
    QVERIFY(database.isOpen());
    QCOMPARE(database.schemaVersion(), 0);

    QVERIFY2(database.migrate(&error), qPrintable(error));
    QCOMPARE(database.schemaVersion(), Database::kSchemaVersion);

    // Migrating an up-to-date database is a no-op.
    QVERIFY2(database.migrate(&error), qPrintable(error));
    QCOMPARE(database.schemaVersion(), Database::kSchemaVersion);
}

void DatabaseTest::rejectsOperationsWhenClosed()
{
    QTemporaryDir directory;
    QVERIFY(directory.isValid());

    Database database(directory.filePath(QStringLiteral("channels.db")));
    QVERIFY(!database.isOpen());
    QCOMPARE(database.schemaVersion(), 0);

    QString error;
    QVERIFY(!database.migrate(&error));
    QVERIFY(!error.isEmpty());

    ChannelStore store(database);
    QVERIFY(store.load(&error).isEmpty());
    QVERIFY(!error.isEmpty());

    Channel channel = sampleChannel();
    error.clear();
    QVERIFY(!store.add(&channel, &error));
    QVERIFY(!error.isEmpty());
    QVERIFY(!store.remove(1, &error));
    QVERIFY(!store.updateStatus(1, true, QDateTime::currentDateTimeUtc(), &error));
}

void DatabaseTest::addsLoadsAndRemovesChannels()
{
    QTemporaryDir directory;
    QVERIFY(directory.isValid());

    Database database(directory.filePath(QStringLiteral("channels.db")));
    QString error;
    QVERIFY2(database.open(&error), qPrintable(error));
    QVERIFY2(database.migrate(&error), qPrintable(error));

    ChannelStore store(database);
    Channel channel = sampleChannel();
    QVERIFY2(store.add(&channel, &error), qPrintable(error));
    QVERIFY(channel.id > 0);
    QVERIFY(channel.addedAt.isValid());
    QVERIFY(!channel.online);

    QList<Channel> loaded = store.load(&error);
    QCOMPARE(loaded.size(), 1);
    const Channel& restored = loaded.first();
    QCOMPARE(restored.id, channel.id);
    QCOMPARE(restored.platformId, QStringLiteral("twitch"));
    QCOMPARE(restored.platformChannelId, QStringLiteral("streamer"));
    QCOMPARE(restored.canonicalUrl, channel.canonicalUrl);
    QCOMPARE(restored.displayName, channel.displayName);
    QCOMPARE(restored.thumbnailUrl, channel.thumbnailUrl);
    QVERIFY(!restored.lastChecked.isValid());

    const QDateTime checkedAt = QDateTime::fromString(QStringLiteral("2026-12-11T09:30:00Z"), Qt::ISODate);
    QVERIFY2(store.updateStatus(channel.id, true, checkedAt, &error), qPrintable(error));
    loaded = store.load(&error);
    QCOMPARE(loaded.size(), 1);
    QVERIFY(loaded.first().online);
    QCOMPARE(loaded.first().lastChecked, checkedAt);

    QVERIFY2(store.remove(channel.id, &error), qPrintable(error));
    QVERIFY(store.load(&error).isEmpty());

    Channel invalid;
    QVERIFY(!store.add(&invalid, &error));
    QVERIFY(!error.isEmpty());
}

void DatabaseTest::rejectsDuplicateChannel()
{
    QTemporaryDir directory;
    QVERIFY(directory.isValid());

    Database database(directory.filePath(QStringLiteral("channels.db")));
    QString error;
    QVERIFY(database.open(&error));
    QVERIFY(database.migrate(&error));

    ChannelStore store(database);
    Channel first = sampleChannel();
    QVERIFY2(store.add(&first, &error), qPrintable(error));

    Channel duplicate = sampleChannel();
    error.clear();
    QVERIFY(!store.add(&duplicate, &error));
    QCOMPARE(error, QStringLiteral("This channel is already saved."));
    QCOMPARE(store.load(&error).size(), 1);
}

void DatabaseTest::persistsAcrossReopen()
{
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    const QString path = directory.filePath(QStringLiteral("channels.db"));

    {
        Database database(path);
        QString error;
        QVERIFY2(database.open(&error), qPrintable(error));
        QVERIFY2(database.migrate(&error), qPrintable(error));

        ChannelStore store(database);
        Channel channel = sampleChannel();
        QVERIFY2(store.add(&channel, &error), qPrintable(error));
    }

    QVERIFY(QFileInfo::exists(path));

    Database reopened(path);
    QString error;
    QVERIFY2(reopened.open(&error), qPrintable(error));
    QVERIFY2(reopened.migrate(&error), qPrintable(error));
    QCOMPARE(reopened.schemaVersion(), Database::kSchemaVersion);

    ChannelStore store(reopened);
    const QList<Channel> channels = store.load(&error);
    QCOMPARE(channels.size(), 1);
    QCOMPARE(channels.first().platformChannelId, QStringLiteral("streamer"));
}

QTEST_GUILESS_MAIN(DatabaseTest)

#include "test_database.moc"
