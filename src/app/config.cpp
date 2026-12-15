#include "app/config.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QSaveFile>
#include <QSettings>
#include <QStandardPaths>

namespace {

int clampedInt(const QSettings& settings, const QString& key, int fallback, int minimum, int maximum)
{
    bool ok = false;
    const int value = settings.value(key, fallback).toInt(&ok);
    if (!ok) {
        return fallback;
    }
    return qBound(minimum, value, maximum);
}

QString normalizedString(const QSettings& settings, const QString& key)
{
    return settings.value(key, QString()).toString().trimmed();
}

} // namespace

QString Config::appDataDir()
{
    const QString localAppData = qEnvironmentVariable("LOCALAPPDATA");
    if (!localAppData.isEmpty()) {
        return QDir(localAppData).filePath(QStringLiteral("StreamViewer"));
    }
    return QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation);
}

QString Config::logsDir()
{
    return QDir(appDataDir()).filePath(QStringLiteral("logs"));
}

QString Config::databasePath()
{
    return QDir(appDataDir()).filePath(QStringLiteral("channels.db"));
}

QString Config::defaultPath()
{
    const QString besideExe = QDir(QCoreApplication::applicationDirPath()).filePath(QStringLiteral("config.ini"));
    QFileInfo info(besideExe);

    // The application folder is considered writable when an existing file is
    // writable, or when a probe file can be created next to the executable.
    if (info.exists()) {
        if (info.isWritable()) {
            return besideExe;
        }
    } else {
        QFile probe(besideExe + QStringLiteral(".probe"));
        if (probe.open(QIODevice::WriteOnly)) {
            probe.close();
            probe.remove();
            return besideExe;
        }
    }

    return QDir(appDataDir()).filePath(QStringLiteral("config.ini"));
}

Config Config::load(const QString& path)
{
    Config config;
    config.filePath = path;

    const QFileInfo info(path);
    if (!info.exists()) {
        QDir().mkpath(info.absolutePath());
        QString error;
        if (!writeDefaultFile(path, &error)) {
            qWarning("Could not create %s: %s", qPrintable(path), qPrintable(error));
        }
    }

    QSettings settings(path, QSettings::IniFormat);

    config.ui.columns = clampedInt(settings, QStringLiteral("ui/columns"), 2, 1, 10);
    config.ui.sidebarWidth = clampedInt(settings, QStringLiteral("ui/sidebar_width"),
                                        kSidebarDefaultWidth, kSidebarMinWidth, kSidebarMaxWidth);
    config.preview.intervalMs = clampedInt(settings, QStringLiteral("preview/interval_ms"), 5000, 500, 3600000);
    config.preview.concurrency = clampedInt(settings, QStringLiteral("preview/concurrency"), 3, 1, 8);
    config.preview.resolveTtlMinutes = clampedInt(settings, QStringLiteral("preview/resolve_ttl_minutes"), 3, 1, 60);
    config.status.intervalSeconds = clampedInt(settings, QStringLiteral("status/interval_seconds"), 60, 10, 3600);
    config.media.ytdlpPath = normalizedString(settings, QStringLiteral("media/ytdlp_path"));
    config.media.ffmpegPath = normalizedString(settings, QStringLiteral("media/ffmpeg_path"));
    config.playback.defaultQuality = settings.value(QStringLiteral("playback/default_quality"), QStringLiteral("best")).toString().trimmed();
    if (config.playback.defaultQuality.isEmpty()) {
        config.playback.defaultQuality = QStringLiteral("best");
    }
    config.playback.staleUrlMinutes = clampedInt(settings, QStringLiteral("playback/stale_url_minutes"), 10, 1, 1440);
    config.network.cookiesFile = normalizedString(settings, QStringLiteral("network/cookies_file"));
    config.avatars.refreshHours = clampedInt(settings, QStringLiteral("avatars/refresh_hours"), 24, 1, 720);
    config.logging.level = settings.value(QStringLiteral("logging/level"), QStringLiteral("info")).toString().trimmed().toLower();
    if (config.logging.level.isEmpty()) {
        config.logging.level = QStringLiteral("info");
    }

    return config;
}

bool Config::saveSidebarWidth(const QString& path, int width)
{
    if (path.isEmpty()) {
        return false;
    }

    QSettings settings(path, QSettings::IniFormat);
    settings.setValue(QStringLiteral("ui/sidebar_width"),
                      qBound(kSidebarMinWidth, width, kSidebarMaxWidth));
    settings.sync();
    return settings.status() == QSettings::NoError;
}

QString Config::ytdlpPath() const
{
    if (!media.ytdlpPath.isEmpty()) {
        return media.ytdlpPath;
    }
    return QDir(QCoreApplication::applicationDirPath()).filePath(QStringLiteral("yt-dlp.exe"));
}

QString Config::ffmpegPath() const
{
    if (!media.ffmpegPath.isEmpty()) {
        return media.ffmpegPath;
    }
    return QDir(QCoreApplication::applicationDirPath()).filePath(QStringLiteral("ffmpeg.exe"));
}

bool Config::writeDefaultFile(const QString& path, QString* error)
{
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Text)) {
        if (error) {
            *error = file.errorString();
        }
        return false;
    }
    file.write(defaultFileContents().toUtf8());
    if (!file.commit()) {
        if (error) {
            *error = file.errorString();
        }
        return false;
    }
    return true;
}

QString Config::defaultFileContents()
{
    return QStringLiteral(
        "; Stream Viewer configuration.\n"
        "; Edit this file and restart the application. Unknown keys are preserved.\n"
        "\n"
        "[ui]\n"
        "; Channel browser column count.\n"
        "columns=2\n"
        "; Remembered sidebar width in pixels; updated when the application closes.\n"
        "sidebar_width=340\n"
        "\n"
        "[preview]\n"
        "; Preview refresh interval in milliseconds.\n"
        "interval_ms=5000\n"
        "; Maximum concurrent capture jobs.\n"
        "concurrency=3\n"
        "; How long a resolved preview source is cached, in minutes.\n"
        "resolve_ttl_minutes=3\n"
        "\n"
        "[status]\n"
        "; Online-status probe interval per channel, in seconds.\n"
        "interval_seconds=60\n"
        "\n"
        "[media]\n"
        "; Override for yt-dlp.exe. Empty means next to the executable.\n"
        "ytdlp_path=\n"
        "; Override for ffmpeg.exe. Empty means next to the executable.\n"
        "ffmpeg_path=\n"
        "\n"
        "[playback]\n"
        "; Initial quality selection: best, or a quality id such as 1080p.\n"
        "default_quality=best\n"
        "; Age after which a resolved stream URL must be re-extracted, in minutes.\n"
        "stale_url_minutes=10\n"
        "\n"
        "[network]\n"
        "; Optional cookies file passed to extractors. Empty disables cookies.\n"
        "cookies_file=\n"
        "\n"
        "[avatars]\n"
        "; Age after which a stored channel avatar is refreshed, in hours.\n"
        "refresh_hours=24\n"
        "\n"
        "[logging]\n"
        "; error, warn, info, or debug.\n"
        "level=info\n");
}
