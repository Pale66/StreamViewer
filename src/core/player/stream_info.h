#pragma once

#include <QDateTime>
#include <QHash>
#include <QJsonArray>
#include <QList>
#include <QString>

// A selectable playback quality derived from the formats that yt-dlp actually
// returned for a stream.
struct QualityOption
{
    QString id;
    QString label;
    int height = 0;
    int fps = 0;
    qint64 bitrate = 0;
    bool best = false;

    bool isValid() const { return best || height > 0; }
};

// One selected media URL and the headers needed to request it. A stream may
// need two inputs (video-only and audio-only); the DVR recorder copies them
// into one local recording without contacting the platform separately.
struct MediaInput
{
    QString url;
    QHash<QString, QString> httpHeaders;
    bool hasVideo = true;
    bool hasAudio = true;
};

// Extracted stream information for one playback attempt.
struct StreamInfo
{
    QString title;
    QString pageUrl;
    QString playbackUrl;
    bool useMpvYtdl = false;
    bool live = true;
    // Start of the current live broadcast, when the platform exposes it.
    // Invalid for offline or scheduled streams.
    QDateTime startedAt;
    QDateTime extractedAt;
    QList<QualityOption> qualities;
    QString qualityId = QStringLiteral("best");
    QList<MediaInput> recordingInputs;
};

struct StreamParseResult
{
    bool ok = false;
    StreamInfo stream;
    QString error;
};

// Groups formats by resolution and meaningful frame-rate difference, keeps the
// best bitrate per group, and always puts "Best" first.
QList<QualityOption> buildQualityOptions(const QJsonArray& formats);

const QualityOption* findQuality(const QList<QualityOption>& qualities, const QString& id);

// Maps a quality to a yt-dlp format selection expression.
QString formatSelector(const QualityOption& quality);
QString formatSelectorForId(const QList<QualityOption>& qualities, const QString& id);

// Builds a selector directly from a quality id such as "best", "1080p" or
// "1080p60", for use when the format list is not available yet.
QString formatSelectorForQualityId(const QString& id);

// Staleness policy for a resolved stream URL.
bool isStreamUrlStale(const StreamInfo& stream, int staleMinutes, const QDateTime& now);

// Parses `yt-dlp --dump-single-json` output.
//
// When `preferPagePlayback` is true the playback URL is the page URL and
// `useMpvYtdl` is set, because the platform exposes separate audio and video
// renditions that only the player's yt-dlp integration can combine.
StreamParseResult parseYtdlpJson(const QByteArray& json,
                                 const QString& pageUrl,
                                 bool preferPagePlayback,
                                 const QString& qualityId);
