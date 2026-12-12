#pragma once

#include "core/platform/platform_adapter.h"

#include <memory>
#include <vector>

// Owns the platform adapters and resolves URLs to the matching adapter.
class PlatformRegistry
{
public:
    PlatformRegistry();
    ~PlatformRegistry();

    PlatformRegistry(const PlatformRegistry&) = delete;
    PlatformRegistry& operator=(const PlatformRegistry&) = delete;

    void registerAdapter(std::unique_ptr<IPlatformAdapter> adapter);

    const IPlatformAdapter* adapter(const QString& platformId) const;
    const IPlatformAdapter* adapterForUrl(const QString& input) const;
    const IPlatformAdapter* adapterForId(const QString& platformId) const;

    // Parses a pasted URL, returning std::nullopt when no adapter recognizes
    // it or the URL is not a supported channel form.
    std::optional<ChannelUrl> parse(const QString& input) const;

    QStringList platformIds() const;

private:
    std::vector<std::unique_ptr<IPlatformAdapter>> m_adapters;
};
