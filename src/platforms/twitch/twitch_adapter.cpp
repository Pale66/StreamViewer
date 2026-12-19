#include "platforms/twitch/twitch_adapter.h"

#include "core/platform/avatar_source.h"
#include "core/platform/chat_source.h"
#include "core/platform/status_source.h"
#include "core/platform/url_utils.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSet>

namespace {

// Public Client-ID of the Twitch web player. It is not an official API
// contract: lookups that fail or return an unexpected document fall back to
// yt-dlp probing.
constexpr char kTwitchWebClientId[] = "kimne78kx3ncx6brgo4mv6wki5h1ko";

class TwitchStatusSource final : public IStatusSource
{
public:
    QList<StatusLookupRequest> lookupRequests(const QString&, const QString& platformChannelId) const override
    {
        if (platformChannelId.isEmpty()) {
            return {};
        }

        const QString query = QStringLiteral(
            "query { users(logins: [\"%1\"]) { login stream { id createdAt } } }")
            .arg(platformChannelId);
        const QJsonObject payload{{QStringLiteral("query"), query}};

        StatusLookupRequest request;
        request.url = QUrl(QStringLiteral("https://gql.twitch.tv/gql"));
        request.method = QByteArrayLiteral("POST");
        request.body = QJsonDocument(payload).toJson(QJsonDocument::Compact);
        request.headers.append({QByteArrayLiteral("Client-ID"), QByteArray(kTwitchWebClientId)});
        request.headers.append({QByteArrayLiteral("Content-Type"), QByteArrayLiteral("application/json")});
        return {request};
    }

    std::optional<StatusProbeResult> parseStatus(int lookupIndex, const QByteArray& response) const override
    {
        if (lookupIndex != 0) {
            return std::nullopt;
        }

        const QJsonDocument document = QJsonDocument::fromJson(response);
        if (!document.isObject()) {
            return std::nullopt;
        }
        const QJsonObject root = document.object();
        if (root.contains(QStringLiteral("errors"))) {
            return std::nullopt;
        }

        const QJsonObject data = root.value(QStringLiteral("data")).toObject();
        const QJsonArray users = data.value(QStringLiteral("users")).toArray();
        if (users.isEmpty() || !users.first().isObject()) {
            return std::nullopt;
        }

        const QJsonObject user = users.first().toObject();
        if (!user.contains(QStringLiteral("stream"))) {
            return std::nullopt;
        }
        const QJsonValue stream = user.value(QStringLiteral("stream"));
        if (stream.isNull()) {
            return StatusProbeResult{false, QDateTime()};
        }
        if (!stream.isObject()) {
            return std::nullopt;
        }

        StatusProbeResult result;
        result.online = true;
        const QString createdAt = stream.toObject().value(QStringLiteral("createdAt")).toString();
        if (!createdAt.isEmpty()) {
            const QDateTime startedAt = QDateTime::fromString(createdAt, Qt::ISODate);
            if (startedAt.isValid()) {
                result.startedAt = startedAt.toUTC();
            }
        }
        return result;
    }
};

const TwitchStatusSource kTwitchStatusSource;

class TwitchChatSource final : public IChatSource
{
public:
    QUrl chatUrl(const QString& platformChannelId, const QUrl&) const override
    {
        const QString channel = platformChannelId.trimmed().toLower();
        if (channel.isEmpty()) {
            return {};
        }
        return QUrl(QStringLiteral("https://www.twitch.tv/popout/%1/chat").arg(channel));
    }

    bool isAllowedChatUrl(const QUrl& url) const override
    {
        if (!url.isValid() || url.scheme().compare(QStringLiteral("https"), Qt::CaseInsensitive) != 0
            || url.host().compare(QStringLiteral("www.twitch.tv"), Qt::CaseInsensitive) != 0) {
            return false;
        }
        const QString path = url.path();
        const QString prefix = QStringLiteral("/popout/");
        if (!path.startsWith(prefix, Qt::CaseInsensitive)) {
            return false;
        }
        const QString rest = path.mid(prefix.size());
        const int slash = rest.indexOf(QLatin1Char('/'));
        if (slash <= 0) {
            return false;
        }
        const QString suffix = rest.mid(slash);
        return suffix.compare(QStringLiteral("/chat"), Qt::CaseInsensitive) == 0
            || suffix.compare(QStringLiteral("/chat/"), Qt::CaseInsensitive) == 0;
    }
};

const TwitchChatSource kTwitchChatSource;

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

const IAvatarSource* TwitchAdapter::avatarSource() const
{
    // The channel page exposes the profile image as its Open Graph image.
    static const OpenGraphAvatarSource source;
    return &source;
}

const IStatusSource* TwitchAdapter::statusSource() const
{
    return &kTwitchStatusSource;
}

const IChatSource* TwitchAdapter::chatSource() const
{
    return &kTwitchChatSource;
}
