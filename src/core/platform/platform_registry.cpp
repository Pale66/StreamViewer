#include "core/platform/platform_registry.h"

#include "core/platform/url_utils.h"

#include "platforms/kick/kick_adapter.h"
#include "platforms/twitch/twitch_adapter.h"
#include "platforms/youtube/youtube_adapter.h"

PlatformRegistry::PlatformRegistry()
{
    registerAdapter(std::make_unique<TwitchAdapter>());
    registerAdapter(std::make_unique<KickAdapter>());
    registerAdapter(std::make_unique<YouTubeAdapter>());
}

PlatformRegistry::~PlatformRegistry() = default;

void PlatformRegistry::registerAdapter(std::unique_ptr<IPlatformAdapter> adapter)
{
    if (adapter) {
        m_adapters.push_back(std::move(adapter));
    }
}

const IPlatformAdapter* PlatformRegistry::adapter(const QString& platformId) const
{
    return adapterForId(platformId);
}

const IPlatformAdapter* PlatformRegistry::adapterForUrl(const QString& input) const
{
    const QUrl url = platform_url::normalize(input);
    if (!url.isValid()) {
        return nullptr;
    }
    for (const auto& adapter : m_adapters) {
        if (adapter->matches(url)) {
            return adapter.get();
        }
    }
    return nullptr;
}

const IPlatformAdapter* PlatformRegistry::adapterForId(const QString& platformId) const
{
    for (const auto& adapter : m_adapters) {
        if (adapter->id().compare(platformId, Qt::CaseInsensitive) == 0) {
            return adapter.get();
        }
    }
    return nullptr;
}

std::optional<ChannelUrl> PlatformRegistry::parse(const QString& input) const
{
    const IPlatformAdapter* platform = adapterForUrl(input);
    if (!platform) {
        return std::nullopt;
    }
    return platform->parse(input);
}

QStringList PlatformRegistry::platformIds() const
{
    QStringList ids;
    for (const auto& adapter : m_adapters) {
        ids.append(adapter->id());
    }
    return ids;
}
