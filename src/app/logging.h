#pragma once

#include <QString>

class Config;

// Minimal file logger with rotation.
//
// Logs are written to %LOCALAPPDATA%\StreamViewer\logs\streamviewer.log.
// When the file grows beyond the size limit it is rotated, keeping a small
// number of older files.
class Logger
{
public:
    static void install(const Config& config);
    static void shutdown();

    static QString logDirectory();
    static QString currentLogFile();
};
