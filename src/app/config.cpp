#include "app/config.h"

#include "services/components.h"

#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QSettings>
#include <QStandardPaths>

namespace {

int clampedInt(const QHash<QString, QString>& values, const QString& key, int fallback,
               int minimum, int maximum)
{
    const QString raw = values.value(key).trimmed();
    if (raw.isEmpty()) {
        return fallback;
    }

    bool ok = false;
    const int value = raw.toInt(&ok);
    if (!ok) {
        return fallback;
    }
    return qBound(minimum, value, maximum);
}

QString normalizedString(const QHash<QString, QString>& values, const QString& key)
{
    return values.value(key).trimmed();
}

bool boolValue(const QHash<QString, QString>& values, const QString& key, bool fallback)
{
    const QString raw = values.value(key).trimmed().toLower();
    if (raw == QStringLiteral("true") || raw == QStringLiteral("1") || raw == QStringLiteral("yes")
        || raw == QStringLiteral("on")) {
        return true;
    }
    if (raw == QStringLiteral("false") || raw == QStringLiteral("0") || raw == QStringLiteral("no")
        || raw == QStringLiteral("off")) {
        return false;
    }
    return fallback;
}

QString boolString(bool value)
{
    return value ? QStringLiteral("true") : QStringLiteral("false");
}

} // namespace

QString Config::appDataDir()
{
    const QString localAppData = qEnvironmentVariable("LOCALAPPDATA");
    if (!localAppData.isEmpty()) {
        return QDir(localAppData).filePath(QStringLiteral("StreamTile"));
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

QString Config::componentsRoot()
{
    return QDir(QCoreApplication::applicationDirPath()).filePath(QStringLiteral("Third party"));
}

QString Config::legacyPath()
{
    const QString besideExe = QDir(QCoreApplication::applicationDirPath()).filePath(QStringLiteral("config.ini"));
    if (QFileInfo::exists(besideExe)) {
        return besideExe;
    }

    const QString appDataIni = QDir(appDataDir()).filePath(QStringLiteral("config.ini"));
    if (QFileInfo::exists(appDataIni)) {
        return appDataIni;
    }
    return besideExe;
}

Config Config::loadIni(const QString& path)
{
    if (path.isEmpty() || !QFileInfo::exists(path)) {
        return Config{};
    }

    QSettings settings(path, QSettings::IniFormat);
    QHash<QString, QString> values;
    const QStringList keys = settings.allKeys();
    for (const QString& key : keys) {
        values.insert(key, settings.value(key).toString());
    }
    return fromValues(values);
}

Config Config::fromValues(const QHash<QString, QString>& values)
{
    Config config;
    config.ui.columns = clampedInt(values, QStringLiteral("ui/columns"), 2, 1, 10);
    config.ui.sidebarWidth = clampedInt(values, QStringLiteral("ui/sidebar_width"),
                                        kSidebarDefaultWidth, kSidebarMinWidth, kSidebarMaxWidth);
    config.preview.everyNStatusChecks = clampedInt(values, QStringLiteral("preview/every_n_status_checks"),
                                                   5, 1, 3600);
    config.preview.concurrency = clampedInt(values, QStringLiteral("preview/concurrency"), 3, 1, 8);
    config.preview.resolveTtlMinutes = clampedInt(values, QStringLiteral("preview/resolve_ttl_minutes"), 3, 1, 60);
    config.preview.twitchEnabled = boolValue(values, QStringLiteral("preview/twitch_enabled"), true);
    config.preview.kickEnabled = boolValue(values, QStringLiteral("preview/kick_enabled"), true);
    config.preview.youtubeEnabled = boolValue(values, QStringLiteral("preview/youtube_enabled"), true);
    config.status.intervalSeconds = clampedInt(values, QStringLiteral("status/interval_seconds"), 60, 5, 3600);
    config.media.ytdlpPath = normalizedString(values, QStringLiteral("media/ytdlp_path"));
    config.media.ffmpegPath = normalizedString(values, QStringLiteral("media/ffmpeg_path"));
    config.webview.runtimePath = normalizedString(values, QStringLiteral("webview/runtime_path"));
    config.playback.defaultQuality = values.value(QStringLiteral("playback/default_quality")).trimmed();
    if (config.playback.defaultQuality.isEmpty()) {
        config.playback.defaultQuality = QStringLiteral("best");
    }
    config.playback.staleUrlMinutes = clampedInt(values, QStringLiteral("playback/stale_url_minutes"), 10, 1, 1440);
    config.dvr.mode = dvrModeFromValue(values.value(QStringLiteral("dvr/mode")));
    config.dvr.directory = normalizedString(values, QStringLiteral("dvr/directory"));
    config.dvr.windowMinutes = clampedInt(values, QStringLiteral("dvr/window_minutes"), 0, 0, 525600);
    config.dvr.diskLimitMb = clampedInt(values, QStringLiteral("dvr/disk_limit_mb"), 0, 0, 1048576);
    config.network.cookiesFile = normalizedString(values, QStringLiteral("network/cookies_file"));
    config.avatars.refreshHours = clampedInt(values, QStringLiteral("avatars/refresh_hours"), 24, 1, 720);
    config.logging.level = values.value(QStringLiteral("logging/level")).trimmed().toLower();
    if (config.logging.level.isEmpty()) {
        config.logging.level = QStringLiteral("info");
    }
    return config;
}

QHash<QString, QString> Config::toValues(const Config& config)
{
    QHash<QString, QString> values;
    values.insert(QStringLiteral("ui/columns"), QString::number(qBound(1, config.ui.columns, 10)));
    values.insert(QStringLiteral("ui/sidebar_width"),
                  QString::number(qBound(kSidebarMinWidth, config.ui.sidebarWidth, kSidebarMaxWidth)));
    values.insert(QStringLiteral("preview/every_n_status_checks"),
                  QString::number(qBound(1, config.preview.everyNStatusChecks, 3600)));
    values.insert(QStringLiteral("preview/concurrency"),
                  QString::number(qBound(1, config.preview.concurrency, 8)));
    values.insert(QStringLiteral("preview/resolve_ttl_minutes"),
                  QString::number(qBound(1, config.preview.resolveTtlMinutes, 60)));
    values.insert(QStringLiteral("preview/twitch_enabled"), boolString(config.preview.twitchEnabled));
    values.insert(QStringLiteral("preview/kick_enabled"), boolString(config.preview.kickEnabled));
    values.insert(QStringLiteral("preview/youtube_enabled"), boolString(config.preview.youtubeEnabled));
    values.insert(QStringLiteral("status/interval_seconds"),
                  QString::number(qBound(5, config.status.intervalSeconds, 3600)));
    values.insert(QStringLiteral("media/ytdlp_path"), config.media.ytdlpPath.trimmed());
    values.insert(QStringLiteral("media/ffmpeg_path"), config.media.ffmpegPath.trimmed());
    values.insert(QStringLiteral("webview/runtime_path"), config.webview.runtimePath.trimmed());

    QString defaultQuality = config.playback.defaultQuality.trimmed();
    if (defaultQuality.isEmpty()) {
        defaultQuality = QStringLiteral("best");
    }
    values.insert(QStringLiteral("playback/default_quality"), defaultQuality);
    values.insert(QStringLiteral("playback/stale_url_minutes"),
                  QString::number(qBound(1, config.playback.staleUrlMinutes, 1440)));
    values.insert(QStringLiteral("dvr/mode"), dvrModeToValue(config.dvr.mode));
    values.insert(QStringLiteral("dvr/directory"), config.dvr.directory.trimmed());
    values.insert(QStringLiteral("dvr/window_minutes"),
                  QString::number(qBound(0, config.dvr.windowMinutes, 525600)));
    values.insert(QStringLiteral("dvr/disk_limit_mb"),
                  QString::number(qBound(0, config.dvr.diskLimitMb, 1048576)));
    values.insert(QStringLiteral("network/cookies_file"), config.network.cookiesFile.trimmed());
    values.insert(QStringLiteral("avatars/refresh_hours"),
                  QString::number(qBound(1, config.avatars.refreshHours, 720)));

    QString level = config.logging.level.trimmed().toLower();
    if (level.isEmpty()) {
        level = QStringLiteral("info");
    }
    values.insert(QStringLiteral("logging/level"), level);
    return values;
}

QString Config::dvrRoot() const
{
    const QString configured = dvr.directory.trimmed();
    if (!configured.isEmpty()) {
        return QDir::cleanPath(configured);
    }
    return QDir(QDir::tempPath()).filePath(QStringLiteral("StreamTile/dvr"));
}

QString Config::ytdlpPath() const
{
    const QString overridePath = media.ytdlpPath.trimmed();
    if (!overridePath.isEmpty()) {
        return overridePath;
    }
    const QString managedPath = installedComponentExecutable(componentsRoot(), ComponentKind::YtDlp);
    if (!managedPath.isEmpty()) {
        return managedPath;
    }
    return componentExecutableInPath(ComponentKind::YtDlp);
}

QString Config::ffmpegPath() const
{
    const QString overridePath = media.ffmpegPath.trimmed();
    if (!overridePath.isEmpty()) {
        return overridePath;
    }
    const QString managedPath = installedComponentExecutable(componentsRoot(), ComponentKind::Ffmpeg);
    if (!managedPath.isEmpty()) {
        return managedPath;
    }
    return componentExecutableInPath(ComponentKind::Ffmpeg);
}

QString Config::webviewRuntimeOverride() const
{
    return webview.runtimePath.trimmed();
}

QString Config::webviewManagedRuntimeFolder() const
{
    return installedRuntimeFolder(componentsRoot());
}

bool Config::hasYtdlpOverride() const
{
    return !media.ytdlpPath.trimmed().isEmpty();
}

bool Config::hasFfmpegOverride() const
{
    return !media.ffmpegPath.trimmed().isEmpty();
}

bool Config::hasWebViewRuntimeOverride() const
{
    return !webview.runtimePath.trimmed().isEmpty();
}
