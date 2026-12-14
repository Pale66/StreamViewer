#include "platforms/youtube/youtube_adapter.h"

#include "core/platform/avatar_source.h"
#include "core/platform/url_utils.h"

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

bool YouTubeAdapter::prefersPagePlayback() const
{
    // YouTube live streams above 720p are exposed as separate video and audio
    // renditions. libmpv's yt-dlp integration resolves and muxes them, while a
    // single extracted URL would lose audio. Our extractor still provides the
    // quality list and status; the player receives the page URL and the
    // ytdl-format selector.
    return true;
}
