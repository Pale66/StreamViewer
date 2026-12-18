#include "core/channel/channel_catalog.h"

#include "core/platform/platform_registry.h"
#include "database/channel_store.h"

#include <QDateTime>

#include <algorithm>

ChannelCatalog::ChannelCatalog(IChannelStore& store, QObject* parent)
    : QObject(parent)
    , m_store(store)
{
}

bool ChannelCatalog::load(QString* error)
{
    m_channels = m_store.load(error);
    emit channelsChanged();
    return error == nullptr || error->isEmpty();
}

void ChannelCatalog::refreshDerivedData(const PlatformRegistry& registry)
{
    for (Channel& channel : m_channels) {
        channel.probeUrl = channel.canonicalUrl;
        channel.thumbnailUrl.clear();

        const IPlatformAdapter* adapter = registry.adapterForId(channel.platformId);
        if (!adapter) {
            continue;
        }

        const std::optional<ChannelUrl> parsed = adapter->parse(channel.canonicalUrl);
        if (parsed && parsed->platformId.compare(channel.platformId, Qt::CaseInsensitive) == 0
            && parsed->platformChannelId == channel.platformChannelId
            && !parsed->probeUrl.isEmpty()) {
            channel.probeUrl = parsed->probeUrl;
        }

        const QString thumbnail = adapter->thumbnailUrl(channel.platformChannelId);
        if (!thumbnail.isEmpty()) {
            channel.thumbnailUrl = thumbnail;
        }
    }

    emit channelsChanged();
}

QList<Channel> ChannelCatalog::sortedChannels() const
{
    QList<Channel> sorted = m_channels;
    std::sort(sorted.begin(), sorted.end(), channelLessThan);
    return sorted;
}

const Channel* ChannelCatalog::find(qint64 channelId) const
{
    for (const Channel& channel : m_channels) {
        if (channel.id == channelId) {
            return &channel;
        }
    }
    return nullptr;
}

const Channel* ChannelCatalog::findByIdentity(const QString& platformId, const QString& platformChannelId) const
{
    for (const Channel& channel : m_channels) {
        if (channel.platformId.compare(platformId, Qt::CaseInsensitive) == 0
            && channel.platformChannelId == platformChannelId) {
            return &channel;
        }
    }
    return nullptr;
}

bool ChannelCatalog::add(const ChannelUrl& url, QString* error)
{
    if (!url.isValid()) {
        if (error) {
            *error = QStringLiteral("The URL does not identify a supported channel.");
        }
        return false;
    }

    if (findByIdentity(url.platformId, url.platformChannelId)) {
        if (error) {
            *error = QStringLiteral("This channel is already saved.");
        }
        return false;
    }

    Channel channel;
    channel.platformId = url.platformId;
    channel.platformChannelId = url.platformChannelId;
    channel.canonicalUrl = url.canonicalUrl;
    channel.displayName = url.displayName;
    channel.probeUrl = url.probeUrl;
    channel.thumbnailUrl = url.thumbnailUrl;
    channel.addedAt = QDateTime::currentDateTimeUtc();

    if (!m_store.add(&channel, error)) {
        return false;
    }

    m_channels.append(channel);
    emit channelAdded(channel.id);
    emit channelsChanged();
    return true;
}

bool ChannelCatalog::remove(qint64 channelId, QString* error)
{
    if (!find(channelId)) {
        if (error) {
            *error = QStringLiteral("The channel was not found.");
        }
        return false;
    }

    if (!m_store.remove(channelId, error)) {
        return false;
    }

    m_channels.erase(std::remove_if(m_channels.begin(), m_channels.end(),
                                    [channelId](const Channel& channel) { return channel.id == channelId; }),
                     m_channels.end());
    emit channelRemoved(channelId);
    emit channelsChanged();
    return true;
}

bool ChannelCatalog::applyStatus(qint64 channelId, bool online, const QDateTime& startedAt,
                                 const QDateTime& checkedAt)
{
    for (Channel& channel : m_channels) {
        if (channel.id != channelId) {
            continue;
        }
        channel.online = online;
        channel.lastChecked = checkedAt;
        channel.liveSince = online ? startedAt : QDateTime();

        emit channelUpdated(channelId);
        return true;
    }
    return false;
}
