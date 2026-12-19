#include "platforms/kick/kick_adapter.h"

#include "core/platform/avatar_source.h"
#include "core/platform/chat_source.h"
#include "core/platform/status_source.h"
#include "core/platform/url_utils.h"

#include <QJsonDocument>
#include <QJsonObject>
#include <QSet>
#include <QTimeZone>

namespace {

// The public channel endpoint used for avatars also carries the current
// livestream object. Kick does not document it as an external integration API,
// so an error or unexpected document falls back to yt-dlp probing.
class KickStatusSource final : public IStatusSource
{
public:
    QList<StatusLookupRequest> lookupRequests(const QString&, const QString& platformChannelId) const override
    {
        if (platformChannelId.isEmpty()) {
            return {};
        }
        StatusLookupRequest request;
        request.url = QUrl(QStringLiteral("https://kick.com/api/v2/channels/") + platformChannelId);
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
        if (!root.contains(QStringLiteral("livestream"))) {
            return std::nullopt;
        }

        const QJsonValue livestream = root.value(QStringLiteral("livestream"));
        if (livestream.isNull()) {
            return StatusProbeResult{false, QDateTime()};
        }
        if (!livestream.isObject()) {
            return std::nullopt;
        }

        const QJsonObject live = livestream.toObject();
        const QJsonValue isLive = live.value(QStringLiteral("is_live"));
        if (isLive.isBool() && !isLive.toBool()) {
            return StatusProbeResult{false, QDateTime()};
        }

        StatusProbeResult result;
        result.online = true;
        const QString createdAt = live.value(QStringLiteral("created_at")).toString();
        if (!createdAt.isEmpty()) {
            QDateTime startedAt = QDateTime::fromString(createdAt, Qt::ISODate);
            if (startedAt.isValid()) {
                // A timestamp without an explicit offset is UTC on Kick.
                result.startedAt = startedAt.timeSpec() == Qt::LocalTime
                    ? QDateTime(startedAt.date(), startedAt.time(), QTimeZone::UTC)
                    : startedAt.toUTC();
            }
        }
        return result;
    }
};

const KickStatusSource kKickStatusSource;

class KickAvatarSource final : public IAvatarSource
{
public:
    QList<QUrl> lookupUrls(const QString& canonicalUrl, const QString& platformChannelId) const override
    {
        // The public channel API is tiny and stable, so it is tried first. The
        // channel page is the fallback: its Open Graph image carries the same
        // avatar even when the API schema changes or the API is blocked.
        return {
            QUrl(QStringLiteral("https://kick.com/api/v2/channels/") + platformChannelId),
            QUrl(canonicalUrl),
        };
    }

    QString avatarUrl(int lookupIndex, const QByteArray& response) const override
    {
        if (lookupIndex == 0) {
            return profilePicFromChannelJson(response);
        }
        if (lookupIndex == 1) {
            return m_page.avatarUrl(0, response);
        }
        return QString();
    }

private:
    static QString profilePicFromChannelJson(const QByteArray& response)
    {
        const QJsonDocument document = QJsonDocument::fromJson(response);
        if (!document.isObject()) {
            return QString();
        }
        return document.object()
            .value(QStringLiteral("user"))
            .toObject()
            .value(QStringLiteral("profile_pic"))
            .toString();
    }

    OpenGraphAvatarSource m_page;
};

const KickAvatarSource kKickAvatarSource;

class KickChatSource final : public IChatSource
{
public:
    QUrl chatUrl(const QString& platformChannelId, const QUrl&) const override
    {
        const QString channel = platformChannelId.trimmed().toLower();
        if (!platform_url::matchesName(channel, QStringLiteral("^[A-Za-z0-9_-]{1,50}$"))) {
            return {};
        }
        return QUrl(QStringLiteral("https://kick.com/popout/%1/chat").arg(channel));
    }

    bool isAllowedChatUrl(const QUrl& url) const override
    {
        if (!url.isValid() || url.scheme().compare(QStringLiteral("https"), Qt::CaseInsensitive) != 0
            || platform_url::host(url) != QStringLiteral("kick.com")) {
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
        const QString channel = rest.left(slash);
        if (!platform_url::matchesName(channel, QStringLiteral("^[A-Za-z0-9_-]{1,50}$"))) {
            return false;
        }
        const QString suffix = rest.mid(slash);
        return suffix.compare(QStringLiteral("/chat"), Qt::CaseInsensitive) == 0
            || suffix.compare(QStringLiteral("/chat/"), Qt::CaseInsensitive) == 0;
    }
};

const KickChatSource kKickChatSource;

const QSet<QString>& reservedNames()
{
    static const QSet<QString> reserved = {
        QStringLiteral("about"), QStringLiteral("browse"), QStringLiteral("categories"),
        QStringLiteral("clips"), QStringLiteral("communities"), QStringLiteral("dashboard"),
        QStringLiteral("directory"), QStringLiteral("drops"), QStringLiteral("following"),
        QStringLiteral("help"), QStringLiteral("login"), QStringLiteral("messages"),
        QStringLiteral("notifications"), QStringLiteral("privacy"), QStringLiteral("rewards"),
        QStringLiteral("search"), QStringLiteral("settings"), QStringLiteral("signup"),
        QStringLiteral("subscriptions"), QStringLiteral("terms"), QStringLiteral("video"),
        QStringLiteral("videos"),
    };
    return reserved;
}

} // namespace

QString KickAdapter::id() const
{
    return QStringLiteral("kick");
}

QString KickAdapter::displayName() const
{
    return QStringLiteral("Kick");
}

bool KickAdapter::matches(const QUrl& url) const
{
    return platform_url::isHostOrSubdomain(url, QStringLiteral("kick.com"));
}

std::optional<ChannelUrl> KickAdapter::parse(const QString& input) const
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
    if (!platform_url::matchesName(name, QStringLiteral("^[A-Za-z0-9_-]{1,50}$"))) {
        return std::nullopt;
    }
    if (reservedNames().contains(name.toLower())) {
        return std::nullopt;
    }

    const QString channelId = name.toLower();
    ChannelUrl result;
    result.platformId = id();
    result.platformChannelId = channelId;
    result.canonicalUrl = QStringLiteral("https://kick.com/") + channelId;
    result.displayName = name;
    result.probeUrl = result.canonicalUrl;
    return result;
}

const IAvatarSource* KickAdapter::avatarSource() const
{
    return &kKickAvatarSource;
}

const IStatusSource* KickAdapter::statusSource() const
{
    return &kKickStatusSource;
}

const IChatSource* KickAdapter::chatSource() const
{
    return &kKickChatSource;
}
