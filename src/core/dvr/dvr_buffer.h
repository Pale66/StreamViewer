#pragma once

#include <QList>
#include <QString>

// One completed segment of a session recorder. "start" and "end" are on the
// recording's own timeline in seconds, independent of what has been trimmed.
struct DvrSegment
{
    qint64 sequence = 0;
    double start = 0.0;
    double duration = 0.0;
    qint64 bytes = 0;
    QString fileName;

    double end() const { return start + duration; }
};

// Rolling segment store for one playback session. It owns the media files in
// its directory and the live HLS playlist that the backend reads. Nothing in
// this class refers to a pane or a platform.
class DvrBuffer
{
public:
    explicit DvrBuffer(QString directory);
    ~DvrBuffer();

    DvrBuffer(const DvrBuffer&) = delete;
    DvrBuffer& operator=(const DvrBuffer&) = delete;

    const QString& directory() const { return m_directory; }
    QString playlistPath() const;
    QString sourcePlaylistPath() const;

    void appendSegment(qint64 sequence, double duration, const QString& fileName, qint64 bytes);
    bool setPinnedPosition(double seconds);
    void clearPinnedPosition();

    // Limit retention to the newest windowSeconds (0 means no time limit).
    // Segments required by the pinned playback position and everything after it
    // are never removed.
    int trimToWindow(int windowSeconds);

    // Removes the oldest segment when it ends at or before the allowed time.
    // Returns true when a segment was removed and the playlist was rewritten.
    bool trimOldestBefore(double allowedEnd);

    // Convenience used when applying a total size limit across sessions.
    double removableUntil() const;

    void markInputEnded();
    void writePlaylist();

    const QList<DvrSegment>& segments() const { return m_segments; }
    bool isEmpty() const { return m_segments.isEmpty(); }
    double recordedEnd() const { return m_recordedEnd; }
    double retainedStart() const { return m_recordedEnd - retainedDuration(); }
    qint64 totalBytes() const { return m_totalBytes; }
    bool inputEnded() const { return m_inputEnded; }
    bool hasPinnedPosition() const { return m_hasPinned; }
    double pinnedPosition() const { return m_pinnedPosition; }
    const QString& lastError() const { return m_lastError; }

    // Removes only the media and playlist files this buffer owns.
    void removeFiles();

    static void removeSessionDirectory(const QString& directory);

private:
    double retainedDuration() const;
    void recomputeTotals();
    void deleteMediaFile(const QString& fileName);

    QString m_directory;
    QList<DvrSegment> m_segments;
    double m_recordedEnd = 0.0;
    qint64 m_totalBytes = 0;
    bool m_hasPinned = false;
    double m_pinnedPosition = 0.0;
    bool m_inputEnded = false;
    bool m_playlistWritten = false;
    QString m_lastError;
};
