#pragma once

#include "core/platform/metadata_utils.h"

#include <QByteArray>
#include <QList>
#include <QString>
#include <QUrl>

// Description of where a platform exposes a channel's profile image.
//
// A platform may offer several lookup documents; they are tried in order and
// the first one that yields an image URL wins. The interface only describes the
// lookup, the download and caching pipeline is shared by every platform, so
// adding a platform never changes that pipeline.
class IAvatarSource
{
public:
    virtual ~IAvatarSource() = default;

    // Lookup documents for the channel, most reliable first. An empty list
    // means the platform offers no unauthenticated avatar.
    virtual QList<QUrl> lookupUrls(const QString& canonicalUrl, const QString& platformChannelId) const = 0;

    // Extracts the image URL from the response of lookupUrls().at(lookupIndex).
    // Returns an empty string when that document does not contain an avatar.
    virtual QString avatarUrl(int lookupIndex, const QByteArray& response) const = 0;
};

// Platforms whose channel page exposes the profile image as its Open Graph
// image (Twitch, YouTube) share this source.
class OpenGraphAvatarSource final : public IAvatarSource
{
public:
    QList<QUrl> lookupUrls(const QString& canonicalUrl, const QString&) const override
    {
        return {QUrl(canonicalUrl)};
    }

    QString avatarUrl(int lookupIndex, const QByteArray& response) const override
    {
        if (lookupIndex != 0) {
            return QString();
        }
        return platform_metadata::openGraphImage(response);
    }
};
