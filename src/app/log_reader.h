#pragma once

#include <QDateTime>
#include <QString>
#include <QStringList>

// Read-only access to the rotating log files written by Logger.
//
// The reader is deliberately independent of the UI so the tail and rotation
// rules can be unit tested without a widget or a running logger.
class LogReader
{
public:
    struct Tail {
        QString text;
        bool exists = false;
        bool truncated = false;
        qint64 fileSize = 0;
        QDateTime modifiedAt;
    };

    // Current log first, then the rotated files that exist, newest first.
    // The current path is always present so the caller can show a stable
    // empty state before the first write.
    static QStringList files();
    static QStringList files(const QString& currentPath);

    // Human-readable label for a path returned by files().
    static QString displayName(const QString& path);
    static QString displayName(const QString& path, const QString& currentPath);

    // Reads the end of the file, keeping at most maxLines lines and at most
    // maxBytes bytes. When the byte window does not start on a line boundary
    // the first partial line is dropped. The returned text ends with a
    // newline when it is not empty.
    static Tail readTail(const QString& path, int maxLines = 5000,
                         qint64 maxBytes = 512 * 1024);
};
