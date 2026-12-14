#include "platforms/kick/kick_adapter.h"

#include "core/platform/avatar_source.h"
#include "core/platform/url_utils.h"

#include <QJsonDocument>
#include <QJsonObject>
#include <QSet>

namespace {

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
