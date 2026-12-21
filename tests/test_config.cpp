#include "app/config.h"
#include "database/database.h"
#include "database/settings_store.h"
#include "services/components.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QSettings>
#include <QSqlDatabase>
#include <QSqlError>
#include <QSqlQuery>
#include <QTemporaryDir>
#include <QTest>

namespace {

bool openMigrated(Database& database, QString* error)
{
    return database.open(error) && database.migrate(error);
}

bool runSql(const QString& path, const QString& statement, QString* error)
{
    const QString connection = QStringLiteral("settings-test-sql");
    bool ok = false;
    {
        QSqlDatabase sql = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), connection);
        sql.setDatabaseName(path);
        if (!sql.open()) {
            if (error) {
                *error = sql.lastError().text();
            }
        } else {
            {
                QSqlQuery query(sql);
                ok = query.exec(statement);
                if (!ok && error) {
                    *error = query.lastError().text();
                }
            }
            sql.close();
        }
    }
    QSqlDatabase::removeDatabase(connection);
    return ok;
}

QString readSqlValue(const QString& path, const QString& statement, QString* error)
{
    const QString connection = QStringLiteral("settings-test-query");
    QString value;
    {
        QSqlDatabase sql = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), connection);
        sql.setDatabaseName(path);
        if (!sql.open()) {
            if (error) {
                *error = sql.lastError().text();
            }
        } else {
            {
                QSqlQuery query(sql);
                if (!query.exec(statement)) {
                    if (error) {
                        *error = query.lastError().text();
                    }
                } else if (query.next()) {
                    value = query.value(0).toString();
                }
            }
            sql.close();
        }
    }
    QSqlDatabase::removeDatabase(connection);
    return value;
}

} // namespace

class ConfigTest : public QObject
{
    Q_OBJECT

private slots:
    void seedsDefaultsInEmptyDatabase();
    void readsAndWritesStoredValues();
    void clampsAndNormalizesValues();
    void migratesLegacyIniOnce();
    void savesSidebarWidth();
    void preservesUnknownKeys();
    void rejectsClosedDatabase();
    void resolvesExecutablePaths();
    void resolvesDvrSettings();
    void pathsPointAtAppData();
};

void ConfigTest::seedsDefaultsInEmptyDatabase()
{
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    const QString dbPath = directory.filePath(QStringLiteral("channels.db"));
    const QString legacyPath = directory.filePath(QStringLiteral("config.ini"));

    Database database(dbPath);
    QString error;
    QVERIFY2(openMigrated(database, &error), qPrintable(error));

    SettingsStore store(database);
    Config config;
    QVERIFY2(store.loadOrMigrate(legacyPath, config, &error), qPrintable(error));

    QCOMPARE(config.ui.columns, 2);
    QCOMPARE(config.ui.sidebarWidth, 340);
    QCOMPARE(config.preview.everyNStatusChecks, 5);
    QCOMPARE(config.preview.concurrency, 3);
    QCOMPARE(config.preview.resolveTtlMinutes, 3);
    QVERIFY(config.preview.twitchEnabled);
    QVERIFY(config.preview.kickEnabled);
    QVERIFY(config.preview.youtubeEnabled);
    QCOMPARE(config.status.intervalSeconds, 60);
    QCOMPARE(config.playback.defaultQuality, QStringLiteral("best"));
    QCOMPARE(config.playback.staleUrlMinutes, 10);
    QVERIFY(config.dvr.mode == DvrMode::Off);
    QVERIFY(config.dvr.directory.isEmpty());
    QCOMPARE(config.dvr.windowMinutes, 0);
    QCOMPARE(config.dvr.diskLimitMb, 0);
    QCOMPARE(config.avatars.refreshHours, 24);
    QCOMPARE(config.logging.level, QStringLiteral("info"));
    QVERIFY(config.media.ytdlpPath.isEmpty());
    QVERIFY(config.media.ffmpegPath.isEmpty());
    QVERIFY(config.webview.runtimePath.isEmpty());
    QVERIFY(config.network.cookiesFile.isEmpty());
    QVERIFY(!QFileInfo::exists(legacyPath));

    error.clear();
    QCOMPARE(readSqlValue(dbPath, QStringLiteral("SELECT value FROM settings WHERE key='ui/columns';"), &error),
             QStringLiteral("2"));
    QVERIFY2(error.isEmpty(), qPrintable(error));

    const Config loaded = store.load(&error);
    QVERIFY2(error.isEmpty(), qPrintable(error));
    QCOMPARE(loaded.ui.columns, 2);
}

void ConfigTest::readsAndWritesStoredValues()
{
    QTemporaryDir directory;
    QVERIFY(directory.isValid());

    Database database(directory.filePath(QStringLiteral("channels.db")));
    QString error;
    QVERIFY2(openMigrated(database, &error), qPrintable(error));

    SettingsStore store(database);
    Config expected;
    expected.ui.columns = 3;
    expected.ui.sidebarWidth = 240;
    expected.preview.everyNStatusChecks = 7;
    expected.preview.concurrency = 2;
    expected.preview.resolveTtlMinutes = 5;
    expected.preview.twitchEnabled = false;
    expected.preview.kickEnabled = true;
    expected.preview.youtubeEnabled = false;
    expected.status.intervalSeconds = 90;
    expected.media.ytdlpPath = QStringLiteral("C:/tools/yt-dlp.exe");
    expected.media.ffmpegPath = QStringLiteral("C:/tools/ffmpeg.exe");
    expected.webview.runtimePath = QStringLiteral("C:/WebView2/Runtime");
    expected.playback.defaultQuality = QStringLiteral("1080p60");
    expected.playback.staleUrlMinutes = 20;
    expected.dvr.mode = DvrMode::Separate;
    expected.dvr.directory = QStringLiteral("C:/temp/dvr");
    expected.dvr.windowMinutes = 90;
    expected.dvr.diskLimitMb = 4096;
    expected.network.cookiesFile = QStringLiteral("C:/cookies.txt");
    expected.avatars.refreshHours = 6;
    expected.logging.level = QStringLiteral("warn");
    QVERIFY2(store.save(expected, &error), qPrintable(error));

    const Config loaded = store.load(&error);
    QVERIFY2(error.isEmpty(), qPrintable(error));
    QCOMPARE(loaded.ui.columns, 3);
    QCOMPARE(loaded.ui.sidebarWidth, 240);
    QCOMPARE(loaded.preview.everyNStatusChecks, 7);
    QCOMPARE(loaded.preview.concurrency, 2);
    QCOMPARE(loaded.preview.resolveTtlMinutes, 5);
    QVERIFY(!loaded.preview.twitchEnabled);
    QVERIFY(loaded.preview.kickEnabled);
    QVERIFY(!loaded.preview.youtubeEnabled);
    QCOMPARE(loaded.status.intervalSeconds, 90);
    QCOMPARE(loaded.media.ytdlpPath, QStringLiteral("C:/tools/yt-dlp.exe"));
    QCOMPARE(loaded.media.ffmpegPath, QStringLiteral("C:/tools/ffmpeg.exe"));
    QCOMPARE(loaded.webview.runtimePath, QStringLiteral("C:/WebView2/Runtime"));
    QCOMPARE(loaded.playback.defaultQuality, QStringLiteral("1080p60"));
    QCOMPARE(loaded.playback.staleUrlMinutes, 20);
    QVERIFY(loaded.dvr.mode == DvrMode::Separate);
    QCOMPARE(loaded.dvr.directory, QStringLiteral("C:/temp/dvr"));
    QCOMPARE(loaded.dvr.windowMinutes, 90);
    QCOMPARE(loaded.dvr.diskLimitMb, 4096);
    QCOMPARE(loaded.network.cookiesFile, QStringLiteral("C:/cookies.txt"));
    QCOMPARE(loaded.avatars.refreshHours, 6);
    QCOMPARE(loaded.logging.level, QStringLiteral("warn"));
}

void ConfigTest::clampsAndNormalizesValues()
{
    QHash<QString, QString> values;
    values.insert(QStringLiteral("ui/columns"), QStringLiteral("99"));
    values.insert(QStringLiteral("ui/sidebar_width"), QStringLiteral("1"));
    values.insert(QStringLiteral("preview/every_n_status_checks"), QStringLiteral("0"));
    values.insert(QStringLiteral("preview/concurrency"), QStringLiteral("0"));
    values.insert(QStringLiteral("preview/resolve_ttl_minutes"), QStringLiteral("1000"));
    values.insert(QStringLiteral("preview/twitch_enabled"), QStringLiteral("0"));
    values.insert(QStringLiteral("preview/kick_enabled"), QStringLiteral("not-a-bool"));
    values.insert(QStringLiteral("preview/youtube_enabled"), QStringLiteral(" OFF "));
    values.insert(QStringLiteral("status/interval_seconds"), QStringLiteral("1"));
    values.insert(QStringLiteral("media/ytdlp_path"), QStringLiteral("  C:/tools/yt-dlp.exe  "));
    values.insert(QStringLiteral("webview/runtime_path"), QStringLiteral("  C:/WebView2/Runtime  "));
    values.insert(QStringLiteral("playback/default_quality"), QString());
    values.insert(QStringLiteral("playback/stale_url_minutes"), QStringLiteral("0"));
    values.insert(QStringLiteral("dvr/mode"), QStringLiteral("  BUFFER "));
    values.insert(QStringLiteral("dvr/directory"), QStringLiteral("  C:/temp/dvr  "));
    values.insert(QStringLiteral("dvr/window_minutes"), QStringLiteral("-10"));
    values.insert(QStringLiteral("dvr/disk_limit_mb"), QStringLiteral("999999999"));
    values.insert(QStringLiteral("avatars/refresh_hours"), QStringLiteral("0"));
    values.insert(QStringLiteral("logging/level"), QString());

    const Config config = Config::fromValues(values);
    QCOMPARE(config.ui.columns, 10);
    QCOMPARE(config.ui.sidebarWidth, 36);
    QCOMPARE(config.preview.everyNStatusChecks, 1);
    QCOMPARE(config.preview.concurrency, 1);
    QCOMPARE(config.preview.resolveTtlMinutes, 60);
    QVERIFY(!config.preview.twitchEnabled);
    QVERIFY(config.preview.kickEnabled);
    QVERIFY(!config.preview.youtubeEnabled);
    QCOMPARE(config.status.intervalSeconds, 5);
    QCOMPARE(config.media.ytdlpPath, QStringLiteral("C:/tools/yt-dlp.exe"));
    QCOMPARE(config.webview.runtimePath, QStringLiteral("C:/WebView2/Runtime"));
    QCOMPARE(config.playback.defaultQuality, QStringLiteral("best"));
    QCOMPARE(config.playback.staleUrlMinutes, 1);
    QVERIFY(config.dvr.mode == DvrMode::Buffer);
    QCOMPARE(config.dvr.directory, QStringLiteral("C:/temp/dvr"));
    QCOMPARE(config.dvr.windowMinutes, 0);
    QCOMPARE(config.dvr.diskLimitMb, 1048576);
    QCOMPARE(config.avatars.refreshHours, 1);
    QCOMPARE(config.logging.level, QStringLiteral("info"));

    values.insert(QStringLiteral("ui/columns"), QStringLiteral("not-a-number"));
    QCOMPARE(Config::fromValues(values).ui.columns, 2);

    values.insert(QStringLiteral("dvr/mode"), QStringLiteral("recording-library"));
    QVERIFY(Config::fromValues(values).dvr.mode == DvrMode::Off);

    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    Database database(directory.filePath(QStringLiteral("channels.db")));
    QString error;
    QVERIFY2(openMigrated(database, &error), qPrintable(error));

    SettingsStore store(database);
    Config outOfRange;
    outOfRange.ui.columns = 99;
    outOfRange.ui.sidebarWidth = 1;
    outOfRange.preview.everyNStatusChecks = 99999;
    outOfRange.logging.level = QStringLiteral("DEBUG");
    QVERIFY2(store.save(outOfRange, &error), qPrintable(error));

    const Config loaded = store.load(&error);
    QVERIFY2(error.isEmpty(), qPrintable(error));
    QCOMPARE(loaded.ui.columns, 10);
    QCOMPARE(loaded.ui.sidebarWidth, 36);
    QCOMPARE(loaded.preview.everyNStatusChecks, 3600);
    QCOMPARE(loaded.logging.level, QStringLiteral("debug"));
}

void ConfigTest::migratesLegacyIniOnce()
{
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    const QString legacyPath = directory.filePath(QStringLiteral("config.ini"));

    {
        QSettings settings(legacyPath, QSettings::IniFormat);
        settings.setValue(QStringLiteral("ui/columns"), 4);
        settings.setValue(QStringLiteral("ui/sidebar_width"), 420);
        settings.setValue(QStringLiteral("preview/every_n_status_checks"), 8);
        settings.setValue(QStringLiteral("media/ffmpeg_path"), QStringLiteral("C:/legacy/ffmpeg.exe"));
        settings.setValue(QStringLiteral("webview/runtime_path"), QStringLiteral("C:/legacy/webview2"));
        settings.setValue(QStringLiteral("playback/default_quality"), QStringLiteral("720p"));
        settings.setValue(QStringLiteral("logging/level"), QStringLiteral("WARN"));
        settings.setValue(QStringLiteral("custom/keep_me"), QStringLiteral("yes"));
        settings.sync();
    }

    Database database(directory.filePath(QStringLiteral("channels.db")));
    QString error;
    QVERIFY2(openMigrated(database, &error), qPrintable(error));

    SettingsStore store(database);
    Config migrated;
    QVERIFY2(store.loadOrMigrate(legacyPath, migrated, &error), qPrintable(error));
    QCOMPARE(migrated.ui.columns, 4);
    QCOMPARE(migrated.ui.sidebarWidth, 420);
    QCOMPARE(migrated.preview.everyNStatusChecks, 8);
    QCOMPARE(migrated.media.ffmpegPath, QStringLiteral("C:/legacy/ffmpeg.exe"));
    QCOMPARE(migrated.webview.runtimePath, QStringLiteral("C:/legacy/webview2"));
    QCOMPARE(migrated.playback.defaultQuality, QStringLiteral("720p"));
    QCOMPARE(migrated.logging.level, QStringLiteral("warn"));

    // Once the database has settings, later launches no longer read the file.
    {
        QSettings settings(legacyPath, QSettings::IniFormat);
        settings.setValue(QStringLiteral("ui/columns"), 9);
        settings.sync();
    }
    Config reloaded;
    QVERIFY2(store.loadOrMigrate(legacyPath, reloaded, &error), qPrintable(error));
    QCOMPARE(reloaded.ui.columns, 4);
    QVERIFY(QFileInfo::exists(legacyPath));
}

void ConfigTest::savesSidebarWidth()
{
    QTemporaryDir directory;
    QVERIFY(directory.isValid());

    Database database(directory.filePath(QStringLiteral("channels.db")));
    QString error;
    QVERIFY2(openMigrated(database, &error), qPrintable(error));

    SettingsStore store(database);
    QVERIFY2(store.save(Config{}, &error), qPrintable(error));
    QVERIFY2(store.saveSidebarWidth(128, &error), qPrintable(error));
    QCOMPARE(store.load(&error).ui.sidebarWidth, 128);

    QVERIFY2(store.saveSidebarWidth(1, &error), qPrintable(error));
    QCOMPARE(store.load(&error).ui.sidebarWidth, Config::kSidebarMinWidth);
}

void ConfigTest::preservesUnknownKeys()
{
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    const QString dbPath = directory.filePath(QStringLiteral("channels.db"));

    QString error;
    {
        Database database(dbPath);
        QVERIFY2(openMigrated(database, &error), qPrintable(error));
        SettingsStore store(database);
        QVERIFY2(store.save(Config{}, &error), qPrintable(error));
    }

    QVERIFY2(runSql(dbPath,
                    QStringLiteral("INSERT INTO settings (key, value) VALUES ('custom/keep_me', 'yes');"),
                    &error),
             qPrintable(error));

    {
        Database database(dbPath);
        QVERIFY2(openMigrated(database, &error), qPrintable(error));
        SettingsStore store(database);
        Config config = store.load(&error);
        QCOMPARE(config.ui.columns, 2);
        config.ui.columns = 5;
        QVERIFY2(store.save(config, &error), qPrintable(error));
    }

    QCOMPARE(readSqlValue(dbPath, QStringLiteral("SELECT value FROM settings WHERE key='custom/keep_me';"), &error),
             QStringLiteral("yes"));
    QVERIFY2(error.isEmpty(), qPrintable(error));
}

void ConfigTest::rejectsClosedDatabase()
{
    QTemporaryDir directory;
    QVERIFY(directory.isValid());

    Database database(directory.filePath(QStringLiteral("channels.db")));
    SettingsStore store(database);

    QString error;
    const Config loaded = store.load(&error);
    QVERIFY(!error.isEmpty());
    QCOMPARE(loaded.ui.columns, 2);

    error.clear();
    Config config;
    QVERIFY(!store.loadOrMigrate(directory.filePath(QStringLiteral("config.ini")), config, &error));
    QVERIFY(!error.isEmpty());

    error.clear();
    QVERIFY(!store.save(config, &error));
    QVERIFY(!error.isEmpty());
}

void ConfigTest::resolvesExecutablePaths()
{
    const QString root = QDir(QCoreApplication::applicationDirPath())
                             .filePath(QStringLiteral("Third party"));
    QCOMPARE(Config::componentsRoot(), root);
    QVERIFY(root.endsWith(QStringLiteral("/Third party")) || root.endsWith(QStringLiteral("\\Third party")));

    QTemporaryDir pathDirectory;
    QVERIFY(pathDirectory.isValid());
    const QString emptyPathDirectory = pathDirectory.filePath(QStringLiteral("empty"));
    const QString toolPathDirectory = pathDirectory.filePath(QStringLiteral("tools"));
    QVERIFY(QDir().mkpath(emptyPathDirectory));
    QVERIFY(QDir().mkpath(toolPathDirectory));
    const auto writeExecutable = [](const QString& directory, const QString& fileName) {
        QFile file(QDir(directory).filePath(fileName));
        return file.open(QIODevice::WriteOnly) && file.write("stub") > 0;
    };
    QVERIFY(writeExecutable(toolPathDirectory, QStringLiteral("yt-dlp.exe")));
    QVERIFY(writeExecutable(toolPathDirectory, QStringLiteral("ffmpeg.exe")));

    const QByteArray originalPath = qgetenv("PATH");
    struct Cleanup
    {
        QString root;
        QByteArray originalPath;
        ~Cleanup()
        {
            for (ComponentKind kind : {ComponentKind::YtDlp, ComponentKind::Ffmpeg, ComponentKind::WebView2}) {
                removeComponent(root, kind);
            }
            if (originalPath.isEmpty()) {
                qunsetenv("PATH");
            } else {
                qputenv("PATH", originalPath);
            }
        }
    } cleanup{root, originalPath};
    for (ComponentKind kind : {ComponentKind::YtDlp, ComponentKind::Ffmpeg, ComponentKind::WebView2}) {
        removeComponent(root, kind);
    }

    qputenv("PATH", emptyPathDirectory.toLocal8Bit());

    Config config;
    QVERIFY(config.ytdlpPath().isEmpty());
    QVERIFY(config.ffmpegPath().isEmpty());
    QVERIFY(config.webviewRuntimeOverride().isEmpty());
    QVERIFY(config.webviewManagedRuntimeFolder().isEmpty());
    QVERIFY(!config.hasYtdlpOverride());
    QVERIFY(!config.hasFfmpegOverride());
    QVERIFY(!config.hasWebViewRuntimeOverride());

    // PATH is the last fallback when no override or app-managed copy exists.
    qputenv("PATH", toolPathDirectory.toLocal8Bit());
    const QString pathYtdlp
        = QDir::cleanPath(QFileInfo(QDir(toolPathDirectory).filePath(QStringLiteral("yt-dlp.exe")))
                              .absoluteFilePath());
    const QString pathFfmpeg
        = QDir::cleanPath(QFileInfo(QDir(toolPathDirectory).filePath(QStringLiteral("ffmpeg.exe")))
                              .absoluteFilePath());
    QCOMPARE(config.ytdlpPath(), pathYtdlp);
    QCOMPARE(config.ffmpegPath(), pathFfmpeg);

    const auto installStub = [&](ComponentKind kind, const QString& version,
                                 const QString& executable) {
        const QString staging = QDir(root).filePath(QStringLiteral(".test-stage-%1").arg(version));
        QDir(staging).removeRecursively();
        QVERIFY(QDir().mkpath(staging));
        QFile file(QDir(staging).filePath(executable));
        QVERIFY(file.open(QIODevice::WriteOnly));
        QVERIFY(file.write("stub") > 0);
        file.close();
        QString error;
        QVERIFY2(activateComponent(root, kind, version, staging, &error), qPrintable(error));
    };
    installStub(ComponentKind::YtDlp, QStringLiteral("2026.12.12"), QStringLiteral("yt-dlp.exe"));
    installStub(ComponentKind::Ffmpeg, QStringLiteral("latest"), QStringLiteral("ffmpeg.exe"));
    installStub(ComponentKind::WebView2, QStringLiteral("159.0.4402.72"),
                QStringLiteral("msedgewebview2.exe"));

    // The app-managed copy takes precedence over PATH.
    QCOMPARE(config.ytdlpPath(),
             QDir(managedVersionDir(root, ComponentKind::YtDlp, QStringLiteral("2026.12.12")))
                 .filePath(QStringLiteral("yt-dlp.exe")));
    QCOMPARE(config.ffmpegPath(),
             QDir(managedVersionDir(root, ComponentKind::Ffmpeg, QStringLiteral("latest")))
                 .filePath(QStringLiteral("ffmpeg.exe")));
    QCOMPARE(config.webviewManagedRuntimeFolder(),
             managedVersionDir(root, ComponentKind::WebView2, QStringLiteral("159.0.4402.72")));
    QVERIFY(config.webviewRuntimeOverride().isEmpty());

    config.media.ytdlpPath = QStringLiteral("  C:/tools/yt-dlp.exe  ");
    config.media.ffmpegPath = QStringLiteral("C:/tools/ffmpeg.exe");
    config.webview.runtimePath = QStringLiteral("C:/WebView2/Runtime");
    QCOMPARE(config.ytdlpPath(), QStringLiteral("C:/tools/yt-dlp.exe"));
    QCOMPARE(config.ffmpegPath(), QStringLiteral("C:/tools/ffmpeg.exe"));
    QCOMPARE(config.webviewRuntimeOverride(), QStringLiteral("C:/WebView2/Runtime"));
    QCOMPARE(config.webviewManagedRuntimeFolder(),
             managedVersionDir(root, ComponentKind::WebView2, QStringLiteral("159.0.4402.72")));
    QVERIFY(config.hasYtdlpOverride());
    QVERIFY(config.hasFfmpegOverride());
    QVERIFY(config.hasWebViewRuntimeOverride());

    config.media.ytdlpPath = QStringLiteral("   ");
    QVERIFY(!config.hasYtdlpOverride());
    QCOMPARE(config.ytdlpPath(),
             QDir(managedVersionDir(root, ComponentKind::YtDlp, QStringLiteral("2026.12.12")))
                 .filePath(QStringLiteral("yt-dlp.exe")));

    // Removing the app-managed copy falls back to PATH again.
    QString error;
    QVERIFY2(removeComponent(root, ComponentKind::YtDlp, &error), qPrintable(error));
    QCOMPARE(config.ytdlpPath(), pathYtdlp);

    // With neither app-managed copy nor PATH, the path stays empty.
    config.media.ffmpegPath.clear();
    QVERIFY(!config.hasFfmpegOverride());
    config.webview.runtimePath.clear();
    QVERIFY(!config.hasWebViewRuntimeOverride());
    qputenv("PATH", emptyPathDirectory.toLocal8Bit());
    QVERIFY(config.ytdlpPath().isEmpty());
    QVERIFY2(removeComponent(root, ComponentKind::Ffmpeg, &error), qPrintable(error));
    QVERIFY(config.ffmpegPath().isEmpty());
}

void ConfigTest::resolvesDvrSettings()
{
    Config config;
    QCOMPARE(config.dvrRoot(),
             QDir(QDir::tempPath()).filePath(QStringLiteral("StreamTile/dvr")));

    config.dvr.directory = QStringLiteral("C:/capture/dvr/");
    QCOMPARE(config.dvrRoot(), QDir::cleanPath(QStringLiteral("C:/capture/dvr/")));

    config.dvr.mode = DvrMode::Buffer;
    QCOMPARE(dvrModeToValue(config.dvr.mode), QStringLiteral("buffer"));
    QVERIFY(dvrModeFromValue(QStringLiteral("separate")) == DvrMode::Separate);
    QVERIFY(dvrModeFromValue(QStringLiteral("unknown")) == DvrMode::Off);
}

void ConfigTest::pathsPointAtAppData()
{
    const QString appData = Config::appDataDir();
    QVERIFY(!appData.isEmpty());
    QCOMPARE(Config::logsDir(), QDir(appData).filePath(QStringLiteral("logs")));
    QCOMPARE(Config::databasePath(), QDir(appData).filePath(QStringLiteral("channels.db")));
    QCOMPARE(Config::componentsRoot(),
             QDir(QCoreApplication::applicationDirPath()).filePath(QStringLiteral("Third party")));
    QVERIFY(Config::legacyPath().endsWith(QStringLiteral("config.ini")));
}

QTEST_GUILESS_MAIN(ConfigTest)

#include "test_config.moc"
