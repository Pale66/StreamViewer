#include "platforms/youtube/youtube_adapter.h"

#include "core/platform/avatar_source.h"
#include "core/platform/chat_source.h"
#include "core/platform/status_source.h"
#include "core/platform/url_utils.h"

#include <QRegularExpression>
#include <QUrlQuery>

QString YouTubeAdapter::id() const
{
    return QStringLiteral("youtube");
}

QString YouTubeAdapter::displayName() const
{
    return QStringLiteral("YouTube");
}

bool YouTubeAdapter::matches(const QUrl& url) const
{
    return platform_url::isHostOrSubdomain(url, QStringLiteral("youtube.com"))
        || platform_url::isHost(url, QStringLiteral("youtu.be"));
}

namespace {

// A single video has no channel profile to read an avatar from, so it reports
// no lookup at all and the UI keeps the generated placeholder.
class YouTubeAvatarSource final : public IAvatarSource
{
public:
    QList<QUrl> lookupUrls(const QString& canonicalUrl, const QString& platformChannelId) const override
    {
        if (platformChannelId.startsWith(QStringLiteral("video:"))) {
            return {};
        }
        return {QUrl(canonicalUrl)};
    }

    QString avatarUrl(int lookupIndex, const QByteArray& response) const override
    {
        return m_page.avatarUrl(lookupIndex, response);
    }

private:
    OpenGraphAvatarSource m_page;
};

const YouTubeAvatarSource kYouTubeAvatarSource;

// The channel's /live URL either redirects to the live watch page, whose
// embedded data marks the broadcast as live and carries its start time, or
// renders the normal channel page. Both the live data and the markers of a
// normal page are embedded in escaped JSON inside the HTML. A page without
// either marker (for example a bot or consent stub) is indeterminate and
// falls back to yt-dlp.
class YouTubeStatusSource final : public IStatusSource
{
public:
    QList<StatusLookupRequest> lookupRequests(const QString& probeUrl, const QString&) const override
    {
        if (probeUrl.isEmpty()) {
            return {};
        }
        StatusLookupRequest request;
        request.url = QUrl(probeUrl);
        return {request};
    }

    std::optional<StatusProbeResult> parseStatus(int lookupIndex, const QByteArray& response) const override
    {
        if (lookupIndex != 0) {
            return std::nullopt;
        }

        const QString html = QString::fromUtf8(response);
        if (html.isEmpty()) {
            return std::nullopt;
        }

        static const QRegularExpression liveDetailsPattern(
            QStringLiteral(R"(\\?"liveBroadcastDetails\\?"\s*:\s*\{([^{}]*)\})"));
        static const QRegularExpression isLiveNowPattern(
            QStringLiteral(R"(\\?"isLiveNow\\?"\s*:\s*true)"));
        static const QRegularExpression startTimestampPattern(
            QStringLiteral(R"(\\?"startTimestamp\\?"\s*:\s*\\?"([^"\\]+)\\?)"));
        static const QRegularExpression channelMarkerPattern(
            QStringLiteral(R"(\\?"channelMetadataRenderer\\?")"));
        static const QRegularExpression videoMarkerPattern(
            QStringLiteral(R"(\\?"videoDetails\\?")"));

        const QRegularExpressionMatch liveDetails = liveDetailsPattern.match(html);
        if (liveDetails.hasMatch()) {
            const QString details = liveDetails.captured(1);
            if (isLiveNowPattern.match(details).hasMatch()) {
                StatusProbeResult result;
                result.online = true;
                const QRegularExpressionMatch start = startTimestampPattern.match(details);
                if (start.hasMatch()) {
                    const QDateTime startedAt = QDateTime::fromString(start.captured(1), Qt::ISODate);
                    if (startedAt.isValid()) {
                        result.startedAt = startedAt.toUTC();
                    }
                }
                return result;
            }
        }

        if (channelMarkerPattern.match(html).hasMatch() || videoMarkerPattern.match(html).hasMatch()) {
            return StatusProbeResult{false, QDateTime()};
        }
        return std::nullopt;
    }
};

const YouTubeStatusSource kYouTubeStatusSource;

QString videoIdPattern()
{
    return QStringLiteral("^[A-Za-z0-9_-]{6,20}$");
}

// Extracts the live video id from a resolved watch, live, embed, shorts, or
// youtu.be page URL. Channel and handle pages carry no specific broadcast.
QString videoIdFromPageUrl(const QUrl& pageUrl)
{
    if (!pageUrl.isValid()) {
        return {};
    }
    const QString scheme = pageUrl.scheme().toLower();
    if (scheme != QStringLiteral("http") && scheme != QStringLiteral("https")) {
        return {};
    }

    const QString host = platform_url::host(pageUrl);
    const QStringList parts = platform_url::segments(pageUrl);
    QString videoId;
    if (host == QStringLiteral("youtu.be")) {
        if (parts.size() == 1) {
            videoId = parts.first();
        }
    } else if (host == QStringLiteral("youtube.com") || host == QStringLiteral("www.youtube.com")
               || host == QStringLiteral("m.youtube.com")) {
        if (parts.isEmpty()) {
            return {};
        }
        const QString first = parts.first();
        if (first == QStringLiteral("watch")) {
            videoId = QUrlQuery(pageUrl).queryItemValue(QStringLiteral("v"));
        } else if ((first == QStringLiteral("live") || first == QStringLiteral("embed")
                    || first == QStringLiteral("shorts") || first == QStringLiteral("v"))
                   && parts.size() >= 2) {
            videoId = parts.at(1);
        }
    }

    return platform_url::matchesName(videoId, videoIdPattern()) ? videoId : QString();
}

class YouTubeChatSource final : public IChatSource
{
public:
    QUrl chatUrl(const QString& platformChannelId, const QUrl& resolvedPageUrl) const override
    {
        QString videoId;
        const QString prefix = QStringLiteral("video:");
        if (platformChannelId.startsWith(prefix)) {
            videoId = platformChannelId.mid(prefix.size());
            if (!platform_url::matchesName(videoId, videoIdPattern())) {
                return {};
            }
        } else {
            videoId = videoIdFromPageUrl(resolvedPageUrl);
        }
        if (videoId.isEmpty()) {
            return {};
        }
        return QUrl(QStringLiteral("https://www.youtube.com/live_chat?v=%1&is_popout=1").arg(videoId));
    }

    bool isAllowedChatUrl(const QUrl& url) const override
    {
        if (!url.isValid() || url.scheme().compare(QStringLiteral("https"), Qt::CaseInsensitive) != 0
            || platform_url::host(url) != QStringLiteral("www.youtube.com")) {
            return false;
        }
        const QString path = url.path();
        if (path.compare(QStringLiteral("/live_chat"), Qt::CaseInsensitive) != 0
            && path.compare(QStringLiteral("/live_chat/"), Qt::CaseInsensitive) != 0) {
            return false;
        }
        const QString videoId = QUrlQuery(url).queryItemValue(QStringLiteral("v"));
        return platform_url::matchesName(videoId, videoIdPattern());
    }
};

const YouTubeChatSource kYouTubeChatSource;

} // namespace

std::optional<ChannelUrl> YouTubeAdapter::makeVideo(const QString& videoId)
{
    if (videoId.isEmpty() || !platform_url::matchesName(videoId, QStringLiteral("^[A-Za-z0-9_-]{6,20}$"))) {
        return std::nullopt;
    }

    ChannelUrl result;
    result.platformId = QStringLiteral("youtube");
    result.platformChannelId = QStringLiteral("video:") + videoId;
    result.canonicalUrl = QStringLiteral("https://www.youtube.com/watch?v=") + videoId;
    result.displayName = QStringLiteral("YouTube video %1").arg(videoId);
    result.probeUrl = result.canonicalUrl;
    result.thumbnailUrl = QStringLiteral("https://i.ytimg.com/vi/%1/hqdefault.jpg").arg(videoId);
    return result;
}

std::optional<ChannelUrl> YouTubeAdapter::parse(const QString& input) const
{
    const QUrl url = platform_url::normalize(input);
    if (!url.isValid() || !matches(url)) {
        return std::nullopt;
    }

    const QStringList parts = platform_url::segments(url);

    if (platform_url::isHost(url, QStringLiteral("youtu.be"))) {
        if (parts.size() != 1) {
            return std::nullopt;
        }
        return makeVideo(parts.first());
    }

    if (parts.isEmpty()) {
        return std::nullopt;
    }

    const QString first = parts.first();

    if (first == QStringLiteral("watch")) {
        const QUrlQuery query(url);
        const QString videoId = query.queryItemValue(QStringLiteral("v"));
        return makeVideo(videoId);
    }

    if (first == QStringLiteral("live") || first == QStringLiteral("embed")
        || first == QStringLiteral("shorts") || first == QStringLiteral("v")) {
        if (parts.size() < 2) {
            return std::nullopt;
        }
        return makeVideo(parts.at(1));
    }

    if (first.startsWith(QLatin1Char('@'))) {
        if (!platform_url::matchesName(first, QStringLiteral("^@[A-Za-z0-9._-]{3,30}$"))) {
            return std::nullopt;
        }
        ChannelUrl result;
        result.platformId = id();
        result.platformChannelId = QStringLiteral("handle:") + first.mid(1).toLower();
        result.canonicalUrl = QStringLiteral("https://www.youtube.com/") + first;
        result.displayName = first;
        result.probeUrl = result.canonicalUrl + QStringLiteral("/live");
        return result;
    }

    if (first == QStringLiteral("channel") || first == QStringLiteral("c") || first == QStringLiteral("user")) {
        if (parts.size() != 2) {
            return std::nullopt;
        }
        const QString name = parts.at(1);
        if (!platform_url::matchesName(name, QStringLiteral("^[A-Za-z0-9._-]{1,64}$"))) {
            return std::nullopt;
        }

        ChannelUrl result;
        result.platformId = id();
        result.platformChannelId = first + QLatin1Char(':') + name;
        result.canonicalUrl = QStringLiteral("https://www.youtube.com/%1/%2").arg(first, name);
        result.displayName = first == QStringLiteral("channel") ? QStringLiteral("Channel %1").arg(name) : name;
        result.probeUrl = result.canonicalUrl + QStringLiteral("/live");
        return result;
    }

    return std::nullopt;
}

QString YouTubeAdapter::thumbnailUrl(const QString& platformChannelId) const
{
    if (platformChannelId.startsWith(QStringLiteral("video:"))) {
        return QStringLiteral("https://i.ytimg.com/vi/%1/hqdefault.jpg")
            .arg(platformChannelId.mid(QStringLiteral("video:").size()));
    }
    return QString();
}

const IAvatarSource* YouTubeAdapter::avatarSource() const
{
    // Channel and handle pages expose the profile image as their Open Graph
    // image. A single video has no channel profile to read one from.
    static const YouTubeAvatarSource source;
    return &source;
}

const IStatusSource* YouTubeAdapter::statusSource() const
{
    return &kYouTubeStatusSource;
}

const IChatSource* YouTubeAdapter::chatSource() const
{
    return &kYouTubeChatSource;
}

bool YouTubeAdapter::prefersPagePlayback() const
{
    // YouTube live streams above 720p are exposed as separate video and audio
    // renditions. libmpv's yt-dlp integration resolves and muxes them, while a
    // single extracted URL would lose audio. Our extractor still provides the
    // quality list and status; the player receives the page URL and the
    // ytdl-format selector.
    return true;
}
