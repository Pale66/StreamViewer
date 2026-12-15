#include "app/config.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QSettings>
#include <QTemporaryDir>
#include <QTest>

class ConfigTest : public QObject
{
    Q_OBJECT

private slots:
    void createsFileWithDefaults();
    void readsConfiguredValues();
    void clampsOutOfRangeValues();
    void preservesUnknownKeys();
    void savesSidebarWidth();
    void resolvesExecutablePaths();
    void pathsPointAtAppData();
};

void ConfigTest::createsFileWithDefaults()
{
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    const QString path = directory.filePath(QStringLiteral("config.ini"));

    QVERIFY(!QFile::exists(path));
    const Config config = Config::load(path);

    QVERIFY(QFile::exists(path));
    QCOMPARE(config.filePath, path);
    QCOMPARE(config.ui.columns, 2);
    QCOMPARE(config.ui.sidebarWidth, 340);
    QCOMPARE(config.preview.intervalMs, 5000);
    QCOMPARE(config.preview.concurrency, 3);
    QCOMPARE(config.preview.resolveTtlMinutes, 3);
    QCOMPARE(config.status.intervalSeconds, 60);
    QCOMPARE(config.playback.defaultQuality, QStringLiteral("best"));
    QCOMPARE(config.playback.staleUrlMinutes, 10);
    QCOMPARE(config.avatars.refreshHours, 24);
    QCOMPARE(config.logging.level, QStringLiteral("info"));
    QVERIFY(config.media.ytdlpPath.isEmpty());
    QVERIFY(config.media.ffmpegPath.isEmpty());
    QVERIFY(config.network.cookiesFile.isEmpty());
}

void ConfigTest::readsConfiguredValues()
{
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    const QString path = directory.filePath(QStringLiteral("config.ini"));

    {
        QSettings settings(path, QSettings::IniFormat);
        settings.setValue(QStringLiteral("ui/columns"), 3);
        settings.setValue(QStringLiteral("ui/sidebar_width"), 240);
        settings.setValue(QStringLiteral("preview/interval_ms"), 7500);
        settings.setValue(QStringLiteral("preview/concurrency"), 2);
        settings.setValue(QStringLiteral("preview/resolve_ttl_minutes"), 5);
        settings.setValue(QStringLiteral("status/interval_seconds"), 90);
        settings.setValue(QStringLiteral("media/ytdlp_path"), QStringLiteral("  C:/tools/yt-dlp.exe  "));
        settings.setValue(QStringLiteral("media/ffmpeg_path"), QStringLiteral("C:/tools/ffmpeg.exe"));
        settings.setValue(QStringLiteral("playback/default_quality"), QStringLiteral("1080p60"));
        settings.setValue(QStringLiteral("playback/stale_url_minutes"), 20);
        settings.setValue(QStringLiteral("network/cookies_file"), QStringLiteral("C:/cookies.txt"));
        settings.setValue(QStringLiteral("avatars/refresh_hours"), 6);
        settings.setValue(QStringLiteral("logging/level"), QStringLiteral("WARN"));
        settings.sync();
    }

    const Config config = Config::load(path);
    QCOMPARE(config.ui.columns, 3);
    QCOMPARE(config.ui.sidebarWidth, 240);
    QCOMPARE(config.preview.intervalMs, 7500);
    QCOMPARE(config.preview.concurrency, 2);
    QCOMPARE(config.preview.resolveTtlMinutes, 5);
    QCOMPARE(config.status.intervalSeconds, 90);
    QCOMPARE(config.media.ytdlpPath, QStringLiteral("C:/tools/yt-dlp.exe"));
    QCOMPARE(config.media.ffmpegPath, QStringLiteral("C:/tools/ffmpeg.exe"));
    QCOMPARE(config.playback.defaultQuality, QStringLiteral("1080p60"));
    QCOMPARE(config.playback.staleUrlMinutes, 20);
    QCOMPARE(config.network.cookiesFile, QStringLiteral("C:/cookies.txt"));
    QCOMPARE(config.avatars.refreshHours, 6);
    QCOMPARE(config.logging.level, QStringLiteral("warn"));
}

void ConfigTest::clampsOutOfRangeValues()
{
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    const QString path = directory.filePath(QStringLiteral("config.ini"));

    {
        QSettings settings(path, QSettings::IniFormat);
        settings.setValue(QStringLiteral("ui/columns"), 99);
        settings.setValue(QStringLiteral("ui/sidebar_width"), 1);
        settings.setValue(QStringLiteral("preview/interval_ms"), 1);
        settings.setValue(QStringLiteral("preview/concurrency"), 0);
        settings.setValue(QStringLiteral("preview/resolve_ttl_minutes"), 1000);
        settings.setValue(QStringLiteral("status/interval_seconds"), 1);
        settings.setValue(QStringLiteral("playback/default_quality"), QString());
        settings.setValue(QStringLiteral("playback/stale_url_minutes"), 0);
        settings.setValue(QStringLiteral("avatars/refresh_hours"), 0);
        settings.setValue(QStringLiteral("logging/level"), QString());
        settings.sync();
    }

    const Config config = Config::load(path);
    QCOMPARE(config.ui.columns, 10);
    QCOMPARE(config.ui.sidebarWidth, 36);
    QCOMPARE(config.preview.intervalMs, 500);
    QCOMPARE(config.preview.concurrency, 1);
    QCOMPARE(config.preview.resolveTtlMinutes, 60);
    QCOMPARE(config.status.intervalSeconds, 10);
    QCOMPARE(config.playback.defaultQuality, QStringLiteral("best"));
    QCOMPARE(config.playback.staleUrlMinutes, 1);
    QCOMPARE(config.avatars.refreshHours, 1);
    QCOMPARE(config.logging.level, QStringLiteral("info"));
}

void ConfigTest::preservesUnknownKeys()
{
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    const QString path = directory.filePath(QStringLiteral("config.ini"));

    {
        QSettings settings(path, QSettings::IniFormat);
        settings.setValue(QStringLiteral("ui/columns"), 2);
        settings.setValue(QStringLiteral("custom/keep_me"), QStringLiteral("yes"));
        settings.sync();
    }

    Config::load(path);

    QSettings settings(path, QSettings::IniFormat);
    QCOMPARE(settings.value(QStringLiteral("custom/keep_me")).toString(), QStringLiteral("yes"));
}

void ConfigTest::savesSidebarWidth()
{
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    const QString path = directory.filePath(QStringLiteral("config.ini"));

    {
        QSettings settings(path, QSettings::IniFormat);
        settings.setValue(QStringLiteral("custom/keep_me"), QStringLiteral("yes"));
        settings.sync();
    }

    QVERIFY(Config::saveSidebarWidth(path, 128));

    QSettings settings(path, QSettings::IniFormat);
    QCOMPARE(settings.value(QStringLiteral("ui/sidebar_width")).toInt(), 128);
    QCOMPARE(settings.value(QStringLiteral("custom/keep_me")).toString(), QStringLiteral("yes"));
    QCOMPARE(Config::load(path).ui.sidebarWidth, 128);
}

void ConfigTest::resolvesExecutablePaths()
{
    Config config;
    QCOMPARE(config.ytdlpPath(), QDir(QCoreApplication::applicationDirPath()).filePath(QStringLiteral("yt-dlp.exe")));
    QCOMPARE(config.ffmpegPath(), QDir(QCoreApplication::applicationDirPath()).filePath(QStringLiteral("ffmpeg.exe")));

    config.media.ytdlpPath = QStringLiteral("C:/tools/yt-dlp.exe");
    config.media.ffmpegPath = QStringLiteral("C:/tools/ffmpeg.exe");
    QCOMPARE(config.ytdlpPath(), QStringLiteral("C:/tools/yt-dlp.exe"));
    QCOMPARE(config.ffmpegPath(), QStringLiteral("C:/tools/ffmpeg.exe"));
}

void ConfigTest::pathsPointAtAppData()
{
    const QString appData = Config::appDataDir();
    QVERIFY(!appData.isEmpty());
    QCOMPARE(Config::logsDir(), QDir(appData).filePath(QStringLiteral("logs")));
    QCOMPARE(Config::databasePath(), QDir(appData).filePath(QStringLiteral("channels.db")));
    QVERIFY(Config::defaultPath().endsWith(QStringLiteral("config.ini")));
}

QTEST_GUILESS_MAIN(ConfigTest)

#include "test_config.moc"
