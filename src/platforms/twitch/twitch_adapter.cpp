#include "platforms/twitch/twitch_adapter.h"

#include "core/platform/metadata_utils.h"
#include "core/platform/url_utils.h"

#include <QSet>

namespace {

const QSet<QString>& reservedNames()
{
    static const QSet<QString> reserved = {
        QStringLiteral("about"), QStringLiteral("accessibility"), QStringLiteral("bits"),
        QStringLiteral("blog"), QStringLiteral("creatorcamp"), QStringLiteral("dashboard"),
        QStringLiteral("developers"), QStringLiteral("directory"), QStringLiteral("downloads"),
        QStringLiteral("drops"), QStringLiteral("esports"), QStringLiteral("friends"),
        QStringLiteral("gift"), QStringLiteral("inventory"), QStringLiteral("jobs"),
        QStringLiteral("legal"), QStringLiteral("login"), QStringLiteral("messages"),
        QStringLiteral("oauth"), QStringLiteral("partners"), QStringLiteral("p"),
        QStringLiteral("privacy"), QStringLiteral("prime"), QStringLiteral("search"),
        QStringLiteral("security"), QStringLiteral("settings"), QStringLiteral("signup"),
        QStringLiteral("store"), QStringLiteral("subscriptions"), QStringLiteral("team"),
        QStringLiteral("terms"), QStringLiteral("turbo"), QStringLiteral("videos"),
        QStringLiteral("wallet"),
    };
    return reserved;
}

} // namespace

QString TwitchAdapter::id() const
{
    return QStringLiteral("twitch");
}

QString TwitchAdapter::displayName() const
{
    return QStringLiteral("Twitch");
}

bool TwitchAdapter::matches(const QUrl& url) const
{
    return platform_url::isHostOrSubdomain(url, QStringLiteral("twitch.tv"));
}

std::optional<ChannelUrl> TwitchAdapter::parse(const QString& input) const
{
    const QUrl url = platform_url::normalize(input);
    if (!url.isValid() || !matches(url)) {
        return std::nullopt;
    }

    const QStringList parts = platform_url::segments(url);
    if (parts.size() != 1) {
        return std::nullopt;
    }

    const QString name = parts.first();
    if (!platform_url::matchesName(name, QStringLiteral("^[A-Za-z0-9_]{1,25}$"))) {
        return std::nullopt;
    }
    if (reservedNames().contains(name.toLower())) {
        return std::nullopt;
    }

    const QString channelId = name.toLower();
    ChannelUrl result;
    result.platformId = id();
    result.platformChannelId = channelId;
    result.canonicalUrl = QStringLiteral("https://www.twitch.tv/") + channelId;
    result.displayName = name;
    result.probeUrl = result.canonicalUrl;
    result.thumbnailUrl = thumbnailUrl(channelId);
    return result;
}

QString TwitchAdapter::thumbnailUrl(const QString& platformChannelId) const
{
    return QStringLiteral("https://static-cdn.jtvnw.net/previews-ttv/live_user_%1-320x180.jpg")
        .arg(platformChannelId.toLower());
}

QUrl TwitchAdapter::avatarLookupUrl(const QString& canonicalUrl, const QString&) const
{
    return QUrl(canonicalUrl);
}

QString TwitchAdapter::avatarUrlFromResponse(const QByteArray& response) const
{
    // The channel page exposes the profile image as its Open Graph image.
    return platform_metadata::openGraphImage(response);
}
