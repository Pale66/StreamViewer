#pragma once

#include "core/platform/platform_adapter.h"

class TwitchAdapter final : public IPlatformAdapter
{
public:
    QString id() const override;
    QString displayName() const override;
    bool matches(const QUrl& url) const override;
    std::optional<ChannelUrl> parse(const QString& input) const override;
    QString thumbnailUrl(const QString& platformChannelId) const override;
    QUrl avatarLookupUrl(const QString& canonicalUrl, const QString& platformChannelId) const override;
    QString avatarUrlFromResponse(const QByteArray& response) const override;
};
