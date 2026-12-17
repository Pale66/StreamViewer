#include "database/avatar_store.h"
#include "database/channel_store.h"
#include "database/database.h"

#include <QDateTime>
#include <QFileInfo>
#include <QImage>
#include <QSqlDatabase>
#include <QSqlError>
#include <QSqlQuery>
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
    void storesAndLoadsAvatars();
    void removesAvatarWithChannel();
    void upgradesVersionOneDatabase();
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
    error.clear();
    QVERIFY(!store.clearStatuses(&error));
    QVERIFY(!error.isEmpty());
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

    QVERIFY2(store.clearStatuses(&error), qPrintable(error));
    loaded = store.load(&error);
    QCOMPARE(loaded.size(), 1);
    QVERIFY(!loaded.first().online);
    QVERIFY(!loaded.first().lastChecked.isValid());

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

void DatabaseTest::storesAndLoadsAvatars()
{
    QTemporaryDir directory;
    QVERIFY(directory.isValid());

    Database database(directory.filePath(QStringLiteral("channels.db")));
    QString error;
    QVERIFY2(database.open(&error), qPrintable(error));
    QVERIFY2(database.migrate(&error), qPrintable(error));

    ChannelStore channels(database);
    Channel channel = sampleChannel();
    QVERIFY2(channels.add(&channel, &error), qPrintable(error));

    AvatarStore avatars(database);
    QVERIFY(avatars.load(&error).isEmpty());

    QImage image(4, 4, QImage::Format_ARGB32);
    image.fill(QColor(0x3d, 0x7e, 0xff));
    const QDateTime fetchedAt =
        QDateTime::fromString(QStringLiteral("2026-12-14T08:15:30.250Z"), Qt::ISODateWithMs);

    const StoredAvatar stored{channel.id, image, QStringLiteral("https://files.kick.com/a.webp"), fetchedAt};
    QVERIFY2(avatars.save(stored, &error), qPrintable(error));

    const QList<StoredAvatar> loaded = avatars.load(&error);
    QCOMPARE(loaded.size(), 1);
    QCOMPARE(loaded.first().channelId, channel.id);
    QCOMPARE(loaded.first().image.size(), image.size());
    QCOMPARE(loaded.first().image.pixelColor(0, 0), image.pixelColor(0, 0));
    QCOMPARE(loaded.first().sourceUrl, stored.sourceUrl);
    QCOMPARE(loaded.first().fetchedAt.toUTC(), fetchedAt.toUTC());

    // Saving again updates the single row instead of adding another one.
    QImage replacement(2, 2, QImage::Format_ARGB32);
    replacement.fill(Qt::red);
    QVERIFY2(avatars.save({channel.id, replacement, QStringLiteral("https://files.kick.com/b.png"),
                           fetchedAt.addDays(1)},
                          &error),
             qPrintable(error));
    const QList<StoredAvatar> updated = avatars.load(&error);
    QCOMPARE(updated.size(), 1);
    QCOMPARE(updated.first().image.size(), replacement.size());
    QCOMPARE(updated.first().sourceUrl, QStringLiteral("https://files.kick.com/b.png"));

    QVERIFY2(avatars.remove(channel.id, &error), qPrintable(error));
    QVERIFY(avatars.load(&error).isEmpty());

    QVERIFY(!avatars.save(StoredAvatar{}, &error));
    QVERIFY(!error.isEmpty());
}

void DatabaseTest::removesAvatarWithChannel()
{
    QTemporaryDir directory;
    QVERIFY(directory.isValid());

    Database database(directory.filePath(QStringLiteral("channels.db")));
    QString error;
    QVERIFY2(database.open(&error), qPrintable(error));
    QVERIFY2(database.migrate(&error), qPrintable(error));

    ChannelStore channels(database);
    Channel channel = sampleChannel();
    QVERIFY2(channels.add(&channel, &error), qPrintable(error));

    AvatarStore avatars(database);
    QImage image(4, 4, QImage::Format_ARGB32);
    image.fill(Qt::green);
    QVERIFY2(avatars.save({channel.id, image, QStringLiteral("https://example/avatar.png"),
                           QDateTime::currentDateTimeUtc()},
                          &error),
             qPrintable(error));

    QVERIFY2(channels.remove(channel.id, &error), qPrintable(error));
    QVERIFY(avatars.load(&error).isEmpty());
}

void DatabaseTest::upgradesVersionOneDatabase()
{
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    const QString path = directory.filePath(QStringLiteral("channels.db"));

    // Recreate the version 1 schema exactly as the previous release left it.
    {
        QSqlDatabase legacy = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"),
                                                        QStringLiteral("legacy-v1"));
        legacy.setDatabaseName(path);
        QVERIFY2(legacy.open(), qPrintable(legacy.lastError().text()));

        QSqlQuery query(legacy);
        QVERIFY(query.exec(QStringLiteral(
            "CREATE TABLE channels ("
            " id INTEGER PRIMARY KEY AUTOINCREMENT,"
            " platform_id TEXT NOT NULL,"
            " platform_channel_id TEXT NOT NULL,"
            " canonical_url TEXT NOT NULL,"
            " display_name TEXT NOT NULL,"
            " probe_url TEXT NOT NULL,"
            " thumbnail_url TEXT NOT NULL DEFAULT '',"
            " online INTEGER NOT NULL DEFAULT 0,"
            " last_checked TEXT,"
            " added_at TEXT NOT NULL,"
            " UNIQUE(platform_id, platform_channel_id));")));
        QVERIFY(query.exec(QStringLiteral(
            "INSERT INTO channels (platform_id, platform_channel_id, canonical_url, display_name,"
            " probe_url, added_at) VALUES ('twitch', 'streamer', 'https://www.twitch.tv/streamer',"
            " 'Streamer', 'https://www.twitch.tv/streamer', '2026-12-01T00:00:00.000Z');")));
        QVERIFY(query.exec(QStringLiteral("PRAGMA user_version=1;")));
        legacy.close();
    }
    QSqlDatabase::removeDatabase(QStringLiteral("legacy-v1"));

    Database database(path);
    QString error;
    QVERIFY2(database.open(&error), qPrintable(error));
    QCOMPARE(database.schemaVersion(), 1);
    QVERIFY2(database.migrate(&error), qPrintable(error));
    QCOMPARE(database.schemaVersion(), Database::kSchemaVersion);

    ChannelStore channels(database);
    const QList<Channel> loaded = channels.load(&error);
    QCOMPARE(loaded.size(), 1);
    QCOMPARE(loaded.first().displayName, QStringLiteral("Streamer"));

    AvatarStore avatars(database);
    QVERIFY(avatars.load(&error).isEmpty());
    QImage image(2, 2, QImage::Format_ARGB32);
    image.fill(Qt::blue);
    QVERIFY2(avatars.save({loaded.first().id, image, QStringLiteral("https://example/avatar.png"),
                           QDateTime::currentDateTimeUtc()},
                          &error),
             qPrintable(error));
    QCOMPARE(avatars.load(&error).size(), 1);
}

QTEST_GUILESS_MAIN(DatabaseTest)

#include "test_database.moc"
