#pragma once

#include "core/dvr/dvr_types.h"

#include <QHash>
#include <QString>

// Application settings persisted in the SQLite settings table as section/key
// rows. Missing keys fall back to the defaults below.
class Config
{
public:
    static constexpr int kSidebarMinWidth = 36;
    static constexpr int kSidebarDefaultWidth = 340;
    static constexpr int kSidebarMaxWidth = 2000;

    struct Ui {
        int columns = 2;
        int sidebarWidth = kSidebarDefaultWidth;
    };
    struct Preview {
        int everyNStatusChecks = 5;
        int concurrency = 3;
        int resolveTtlMinutes = 3;
        bool twitchEnabled = true;
        bool kickEnabled = true;
        bool youtubeEnabled = true;
    };
    struct Status {
        int intervalSeconds = 60;
    };
    struct Media {
        QString ytdlpPath;
        QString ffmpegPath;
    };
    struct WebView {
        QString runtimePath;
    };
    struct Playback {
        QString defaultQuality = QStringLiteral("best");
        int staleUrlMinutes = 10;
    };
    struct Dvr {
        DvrMode mode = DvrMode::Off;
        QString directory;
        int windowMinutes = 0;
        int diskLimitMb = 0;
    };
    struct Network {
        QString cookiesFile;
    };
    struct Avatars {
        int refreshHours = 24;
    };
    struct Logging {
        QString level = QStringLiteral("info");
    };

    Ui ui;
    Preview preview;
    Status status;
    Media media;
    WebView webview;
    Playback playback;
    Dvr dvr;
    Network network;
    Avatars avatars;
    Logging logging;

    // Reads a legacy config.ini for one-time migration into the database.
    // Missing keys fall back to defaults and the file is never modified.
    static Config loadIni(const QString& path);

    // Converts between validated settings and the flat section/key map.
    static Config fromValues(const QHash<QString, QString>& values);
    static QHash<QString, QString> toValues(const Config& config);

    // Legacy config.ini location used for one-time migration: next to the
    // executable when it exists there, otherwise in %LOCALAPPDATA%\StreamTile.
    static QString legacyPath();

    static QString appDataDir();
    static QString logsDir();
    static QString databasePath();
    static QString componentsRoot();

    // Root for session DVR folders: the configured directory, or a dedicated
    // folder under the system temporary directory when the setting is empty.
    QString dvrRoot() const;

    // Resolved tool paths: explicit settings override first, then the
    // application-managed component under <application directory>\Third party,
    // then an executable found in PATH. Empty when nothing is available.
    QString ytdlpPath() const;
    QString ffmpegPath() const;
    // Raw webview/runtime_path override, empty when unset.
    QString webviewRuntimeOverride() const;
    // Folder of the installed app-managed Fixed Version runtime, or empty when
    // none is installed under <application directory>\Third party.
    QString webviewManagedRuntimeFolder() const;
    // True when Settings holds a nonempty override for the component.
    bool hasYtdlpOverride() const;
    bool hasFfmpegOverride() const;
    bool hasWebViewRuntimeOverride() const;
};
