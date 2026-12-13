#include "platforms/kick/kick_adapter.h"

#include "core/platform/url_utils.h"

#include <QJsonDocument>
#include <QJsonObject>
#include <QSet>

namespace {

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

QUrl KickAdapter::avatarLookupUrl(const QString&, const QString& platformChannelId) const
{
    return QUrl(QStringLiteral("https://kick.com/api/v2/channels/") + platformChannelId);
}

QString KickAdapter::avatarUrlFromResponse(const QByteArray& response) const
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
