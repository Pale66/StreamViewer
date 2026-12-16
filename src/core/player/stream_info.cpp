#include "core/player/stream_info.h"

#include "core/player/live_time.h"

#include <QHash>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonValue>
#include <QRegularExpression>
#include <QSet>

#include <algorithm>
#include <utility>

namespace {

double numberValue(const QJsonObject& object, const QString& key)
{
    const QJsonValue value = object.value(key);
    if (value.isDouble()) {
        return value.toDouble();
    }
    if (value.isString()) {
        bool ok = false;
        const double parsed = value.toString().toDouble(&ok);
        return ok ? parsed : 0.0;
    }
    return 0.0;
}

// yt-dlp reports the start of the current broadcast in different fields:
// YouTube and Kick set release_timestamp, while Twitch only sets timestamp
// (the stream's createdAt). Both carry epoch seconds.
QDateTime liveStartFrom(const QJsonObject& object)
{
    for (const QString& key : {QStringLiteral("release_timestamp"), QStringLiteral("timestamp")}) {
        const QJsonValue value = object.value(key);
        qint64 seconds = 0;
        if (value.isDouble()) {
            seconds = static_cast<qint64>(value.toDouble());
        } else {
            bool ok = false;
            seconds = value.toString().trimmed().toLongLong(&ok);
            if (!ok) {
                continue;
            }
        }

        const QDateTime parsed = live_time::fromEpochSeconds(seconds);
        if (parsed.isValid()) {
            return parsed;
        }
    }
    return QDateTime();
}

int fpsBucket(double fps)
{
    if (fps >= 55.0) {
        return 60;
    }
    if (fps >= 45.0) {
        return 50;
    }
    return 30;
}

QString qualityIdFor(int height, int bucket)
{
    if (bucket >= 50) {
        return QStringLiteral("%1p%2").arg(height).arg(bucket);
    }
    return QStringLiteral("%1p").arg(height);
}

} // namespace

QList<QualityOption> buildQualityOptions(const QJsonArray& formats)
{
    QHash<QString, QualityOption> groups;

    for (const QJsonValue& value : formats) {
        if (!value.isObject()) {
            continue;
        }
        const QJsonObject format = value.toObject();

        const QString protocol = format.value(QStringLiteral("protocol")).toString();
        if (protocol == QStringLiteral("mhtml") || protocol == QStringLiteral("none")) {
            continue;
        }
        if (format.value(QStringLiteral("url")).toString().isEmpty()) {
            continue;
        }
        if (format.value(QStringLiteral("vcodec")).toString() == QStringLiteral("none")) {
            continue;
        }

        const int height = format.value(QStringLiteral("height")).toInt();
        if (height <= 0) {
            continue;
        }

        double fps = numberValue(format, QStringLiteral("fps"));
        if (fps <= 0.0) {
            fps = 30.0;
        }
        const int bucket = fpsBucket(fps);

        qint64 bitrate = static_cast<qint64>(numberValue(format, QStringLiteral("tbr")));
        if (bitrate <= 0) {
            bitrate = static_cast<qint64>(numberValue(format, QStringLiteral("vbr")));
        }

        const QString key = QStringLiteral("%1_%2").arg(height).arg(bucket);
        QualityOption option;
        option.id = qualityIdFor(height, bucket);
        option.label = option.id;
        option.height = height;
        option.fps = bucket;
        option.bitrate = bitrate;

        const auto existing = groups.constFind(key);
        if (existing == groups.constEnd() || bitrate > existing->bitrate) {
            groups.insert(key, option);
        }
    }

    QList<QualityOption> result;
    result.reserve(groups.size());
    for (const QualityOption& option : std::as_const(groups)) {
        result.append(option);
    }

    std::sort(result.begin(), result.end(), [](const QualityOption& first, const QualityOption& second) {
        if (first.height != second.height) {
            return first.height > second.height;
        }
        return first.fps > second.fps;
    });

    QualityOption best;
    best.id = QStringLiteral("best");
    best.label = QStringLiteral("Best");
    best.best = true;
    result.prepend(best);

    return result;
}

const QualityOption* findQuality(const QList<QualityOption>& qualities, const QString& id)
{
    for (const QualityOption& quality : qualities) {
        if (quality.id.compare(id, Qt::CaseInsensitive) == 0) {
            return &quality;
        }
    }
    return nullptr;
}

QString formatSelector(const QualityOption& quality)
{
    if (quality.best || quality.height <= 0) {
        return QStringLiteral("bv*+ba/b");
    }

    const QString fpsFilter = quality.fps >= 50 ? QStringLiteral("[fps>=45]") : QStringLiteral("[fps<45]");
    return QStringLiteral("bv*[height=%1]%2+ba/b[height=%1]%2/best[height=%1]/best")
        .arg(quality.height)
        .arg(fpsFilter);
}

QString formatSelectorForId(const QList<QualityOption>& qualities, const QString& id)
{
    const QualityOption* quality = findQuality(qualities, id);
    if (!quality) {
        QualityOption best;
        best.best = true;
        return formatSelector(best);
    }
    return formatSelector(*quality);
}

QString formatSelectorForQualityId(const QString& id)
{
    if (id.isEmpty() || id.compare(QStringLiteral("best"), Qt::CaseInsensitive) == 0) {
        QualityOption best;
        best.best = true;
        return formatSelector(best);
    }

    const QRegularExpression pattern(QStringLiteral("^(\\d{3,4})p(\\d{2})?$"));
    const QRegularExpressionMatch match = pattern.match(id);
    if (!match.hasMatch()) {
        QualityOption best;
        best.best = true;
        return formatSelector(best);
    }

    QualityOption option;
    option.height = match.captured(1).toInt();
    option.fps = match.captured(2).isEmpty() ? 30 : match.captured(2).toInt();
    return formatSelector(option);
}

bool isStreamUrlStale(const StreamInfo& stream, int staleMinutes, const QDateTime& now)
{
    if (!stream.extractedAt.isValid()) {
        return true;
    }
    const qint64 ageSeconds = stream.extractedAt.secsTo(now);
    return ageSeconds >= static_cast<qint64>(staleMinutes) * 60;
}

StreamParseResult parseYtdlpJson(const QByteArray& json,
                                 const QString& pageUrl,
                                 bool preferPagePlayback,
                                 const QString& qualityId)
{
    StreamParseResult result;

    QJsonParseError parseError;
    const QJsonDocument document = QJsonDocument::fromJson(json, &parseError);
    if (parseError.error != QJsonParseError::NoError) {
        result.error = QStringLiteral("Could not parse yt-dlp output: %1").arg(parseError.errorString());
        return result;
    }

    QJsonObject object;
    if (document.isObject()) {
        object = document.object();
        if (object.value(QStringLiteral("_type")).toString() == QStringLiteral("playlist")) {
            const QJsonArray entries = object.value(QStringLiteral("entries")).toArray();
            if (entries.isEmpty() || !entries.first().isObject()) {
                result.error = QStringLiteral("The channel is not live or has no playable entries.");
                return result;
            }
            object = entries.first().toObject();
        }
    } else {
        result.error = QStringLiteral("yt-dlp did not return a JSON object.");
        return result;
    }

    StreamInfo stream;
    stream.title = object.value(QStringLiteral("title")).toString();
    if (stream.title.isEmpty()) {
        stream.title = object.value(QStringLiteral("id")).toString();
    }
    stream.live = object.value(QStringLiteral("is_live")).toBool(false);
    if (stream.live) {
        stream.startedAt = liveStartFrom(object);
    }
    stream.extractedAt = QDateTime::currentDateTimeUtc();
    // yt-dlp may resolve a channel or "/live" URL to a concrete video page.
    // Prefer that page for page-based playback so the player opens the exact
    // live broadcast instead of the channel landing page.
    stream.pageUrl = object.value(QStringLiteral("webpage_url")).toString();
    if (stream.pageUrl.isEmpty()) {
        stream.pageUrl = pageUrl;
    }

    stream.qualities = buildQualityOptions(object.value(QStringLiteral("formats")).toArray());

    if (stream.qualities.size() <= 1) {
        const int height = object.value(QStringLiteral("height")).toInt();
        if (height > 0) {
            QualityOption option;
            option.height = height;
            option.fps = fpsBucket(numberValue(object, QStringLiteral("fps")));
            option.label = qualityIdFor(height, option.fps);
            option.id = option.label;
            stream.qualities.append(option);
        }
    }

    if (qualityId.isEmpty()) {
        stream.qualityId = QStringLiteral("best");
    } else if (findQuality(stream.qualities, qualityId)) {
        stream.qualityId = qualityId;
    } else {
        stream.qualityId = QStringLiteral("best");
    }

    const QJsonArray requested = object.value(QStringLiteral("requested_formats")).toArray();
    QList<QJsonObject> selectedFormats;
    for (const QJsonValue& value : requested) {
        if (value.isObject()) {
            selectedFormats.append(value.toObject());
        }
    }
    if (selectedFormats.isEmpty()) {
        selectedFormats.append(object);
    }

    for (const QJsonObject& format : std::as_const(selectedFormats)) {
        MediaInput input;
        input.url = format.value(QStringLiteral("url")).toString();
        if (input.url.isEmpty()) {
            continue;
        }
        const QJsonObject headers = format.value(QStringLiteral("http_headers")).toObject();
        for (auto iterator = headers.constBegin(); iterator != headers.constEnd(); ++iterator) {
            const QString headerValue = iterator.value().toString();
            if (!headerValue.isEmpty()) {
                input.httpHeaders.insert(iterator.key(), headerValue);
            }
        }
        const QJsonValue videoValue = format.value(QStringLiteral("vcodec"));
        const QJsonValue audioValue = format.value(QStringLiteral("acodec"));
        input.hasVideo = videoValue.isUndefined() || videoValue.toString() != QStringLiteral("none");
        input.hasAudio = audioValue.isUndefined() || audioValue.toString() != QStringLiteral("none");
        stream.recordingInputs.append(input);
    }

    QString directUrl = object.value(QStringLiteral("url")).toString();
    if (directUrl.isEmpty() && requested.size() == 1 && requested.first().isObject()) {
        directUrl = requested.first().toObject().value(QStringLiteral("url")).toString();
    }

    if (!preferPagePlayback && !directUrl.isEmpty()) {
        stream.playbackUrl = directUrl;
        stream.useMpvYtdl = false;
    } else if (!stream.pageUrl.isEmpty()) {
        stream.playbackUrl = stream.pageUrl;
        stream.useMpvYtdl = true;
    } else if (!directUrl.isEmpty()) {
        stream.playbackUrl = directUrl;
        stream.useMpvYtdl = false;
    }

    if (stream.playbackUrl.isEmpty()) {
        result.error = QStringLiteral("No playable stream URL was returned by yt-dlp.");
        return result;
    }

    result.ok = true;
    result.stream = stream;
    return result;
}
