#pragma once

#include <QString>

// Application configuration loaded from config.ini.
//
// The file is created with documented defaults on first start. Missing keys
// fall back to the defaults below; unknown keys are preserved because the
// existing file is never rewritten.
class Config
{
public:
    struct Ui {
        int columns = 2;
    };
    struct Preview {
        int intervalMs = 5000;
        int concurrency = 3;
        int resolveTtlMinutes = 3;
    };
    struct Status {
        int intervalSeconds = 60;
    };
    struct Media {
        QString ytdlpPath;
        QString ffmpegPath;
    };
    struct Playback {
        QString defaultQuality = QStringLiteral("best");
        int staleUrlMinutes = 10;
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
    Playback playback;
    Network network;
    Avatars avatars;
    Logging logging;

    QString filePath;

    // Loads the configuration, creating the file with documented defaults
    // when it does not exist yet.
    static Config load(const QString& path);

    // config.ini next to the executable, or in %LOCALAPPDATA%\StreamViewer
    // when the application folder is not writable.
    static QString defaultPath();

    static QString appDataDir();
    static QString logsDir();
    static QString databasePath();

    // Resolved executable paths: explicit override, otherwise next to the
    // application executable.
    QString ytdlpPath() const;
    QString ffmpegPath() const;

private:
    static bool writeDefaultFile(const QString& path, QString* error);
    static QString defaultFileContents();
};
