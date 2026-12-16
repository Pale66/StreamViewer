#include "core/dvr/dvr_buffer.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QSaveFile>
#include <QTextStream>

#include <algorithm>
#include <cmath>

namespace {

constexpr const char* kPlaylistName = "playback.m3u8";
constexpr const char* kSourcePlaylistName = "source.m3u8";

double segmentContainingStart(const QList<DvrSegment>& segments, double position)
{
    for (const DvrSegment& segment : segments) {
        if (position < segment.end() - 1e-6) {
            return segment.start;
        }
    }
    return segments.isEmpty() ? position : segments.last().start;
}

} // namespace

DvrBuffer::DvrBuffer(QString directory)
    : m_directory(std::move(directory))
{
}

DvrBuffer::~DvrBuffer()
{
    removeFiles();
}

QString DvrBuffer::playlistPath() const
{
    return QDir(m_directory).filePath(QString::fromLatin1(kPlaylistName));
}

QString DvrBuffer::sourcePlaylistPath() const
{
    return QDir(m_directory).filePath(QString::fromLatin1(kSourcePlaylistName));
}

void DvrBuffer::appendSegment(qint64 sequence, double duration, const QString& fileName, qint64 bytes)
{
    if (fileName.isEmpty() || duration <= 0.0) {
        return;
    }
    for (const DvrSegment& existing : std::as_const(m_segments)) {
        if (existing.sequence == sequence) {
            return;
        }
    }

    DvrSegment segment;
    segment.sequence = sequence;
    segment.start = m_recordedEnd;
    segment.duration = duration;
    segment.bytes = qMax<qint64>(0, bytes);
    segment.fileName = QFileInfo(fileName).fileName();
    m_segments.append(segment);
    m_recordedEnd += duration;
    m_totalBytes += segment.bytes;
    writePlaylist();
}

bool DvrBuffer::setPinnedPosition(double seconds)
{
    const bool valid = !m_segments.isEmpty() && seconds >= 0.0 && !std::isnan(seconds);
    if (!valid) {
        clearPinnedPosition();
        return false;
    }
    m_hasPinned = true;
    m_pinnedPosition = qBound(0.0, seconds, m_recordedEnd);
    return true;
}

void DvrBuffer::clearPinnedPosition()
{
    m_hasPinned = false;
    m_pinnedPosition = 0.0;
}

int DvrBuffer::trimToWindow(int windowSeconds)
{
    if (windowSeconds <= 0 || m_segments.isEmpty()) {
        return 0;
    }

    double allowedEnd = m_recordedEnd - static_cast<double>(windowSeconds);
    if (m_hasPinned) {
        allowedEnd = qMin(allowedEnd, segmentContainingStart(m_segments, m_pinnedPosition));
    }

    int removed = 0;
    while (!m_segments.isEmpty() && m_segments.first().end() <= allowedEnd + 1e-6) {
        if (!trimOldestBefore(allowedEnd)) {
            break;
        }
        ++removed;
    }
    return removed;
}

bool DvrBuffer::trimOldestBefore(double allowedEnd)
{
    // At least one segment must remain to keep playback usable.
    if (m_segments.size() <= 1 || m_segments.first().end() > allowedEnd + 1e-6) {
        return false;
    }

    const DvrSegment first = m_segments.first();
    if (m_hasPinned && first.end() > segmentContainingStart(m_segments, m_pinnedPosition) + 1e-6) {
        return false;
    }

    const QString path = QDir(m_directory).filePath(first.fileName);
    if (QFileInfo::exists(path) && !QFile::remove(path)) {
        m_lastError = QStringLiteral("Could not remove old DVR segment: %1").arg(path);
        return false;
    }

    m_segments.removeFirst();
    m_totalBytes -= first.bytes;
    if (m_totalBytes < 0) {
        m_totalBytes = 0;
    }
    writePlaylist();
    return true;
}

double DvrBuffer::removableUntil() const
{
    if (m_segments.isEmpty()) {
        return -1.0;
    }
    // Never make the buffer empty: the newest segment is always retained.
    const double newestStart = m_segments.last().start;
    if (!m_hasPinned) {
        return newestStart;
    }
    return qMin(newestStart, segmentContainingStart(m_segments, m_pinnedPosition));
}

void DvrBuffer::markInputEnded()
{
    m_inputEnded = true;
    writePlaylist();
}

void DvrBuffer::writePlaylist()
{
    const QString directoryPath = m_directory;
    if (directoryPath.isEmpty()) {
        return;
    }
    if (!QDir().mkpath(directoryPath)) {
        m_lastError = QStringLiteral("Could not create DVR directory: %1").arg(directoryPath);
        return;
    }

    QSaveFile file(playlistPath());
    if (!file.open(QIODevice::WriteOnly | QIODevice::Text)) {
        m_lastError = QStringLiteral("Could not write DVR playlist: %1").arg(file.errorString());
        return;
    }

    double targetDuration = 2.0;
    for (const DvrSegment& segment : std::as_const(m_segments)) {
        targetDuration = qMax(targetDuration, segment.duration);
    }

    QTextStream out(&file);
    out << "#EXTM3U\n";
    out << "#EXT-X-VERSION:3\n";
    out << "#EXT-X-TARGETDURATION:" << static_cast<qint64>(std::ceil(targetDuration)) << "\n";
    out << "#EXT-X-MEDIA-SEQUENCE:" << (m_segments.isEmpty() ? 0 : m_segments.first().sequence) << "\n";
    for (const DvrSegment& segment : std::as_const(m_segments)) {
        out << "#EXTINF:" << QString::number(segment.duration, 'f', 3) << ",\n";
        out << segment.fileName << "\n";
    }
    if (m_inputEnded) {
        out << "#EXT-X-ENDLIST\n";
    }
    out.flush();

    if (!file.commit()) {
        m_lastError = QStringLiteral("Could not commit DVR playlist: %1").arg(file.errorString());
        return;
    }
    m_lastError.clear();
    m_playlistWritten = true;
}

void DvrBuffer::removeFiles()
{
    if (m_directory.isEmpty()) {
        return;
    }
    removeSessionDirectory(m_directory);
    m_playlistWritten = false;
}

void DvrBuffer::removeSessionDirectory(const QString& directory)
{
    if (directory.isEmpty()) {
        return;
    }
    QDir dir(directory);
    if (dir.exists()) {
        dir.removeRecursively();
    }
}

void DvrBuffer::recomputeTotals()
{
    m_totalBytes = 0;
    for (const DvrSegment& segment : std::as_const(m_segments)) {
        m_totalBytes += segment.bytes;
    }
}

double DvrBuffer::retainedDuration() const
{
    double duration = 0.0;
    for (const DvrSegment& segment : std::as_const(m_segments)) {
        duration += segment.duration;
    }
    return duration;
}

void DvrBuffer::deleteMediaFile(const QString& fileName)
{
    const QString path = QDir(m_directory).filePath(fileName);
    if (QFileInfo::exists(path)) {
        QFile::remove(path);
    }
}
