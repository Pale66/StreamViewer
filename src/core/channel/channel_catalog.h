#pragma once

#include "core/channel/channel.h"
#include "core/platform/platform_adapter.h"

#include <QList>
#include <QObject>
#include <QString>

class IChannelStore;

// In-memory channel list backed by the persistence layer.
class ChannelCatalog : public QObject
{
    Q_OBJECT

public:
    explicit ChannelCatalog(IChannelStore& store, QObject* parent = nullptr);

    bool load(QString* error = nullptr);

    QList<Channel> channels() const { return m_channels; }
    QList<Channel> sortedChannels() const;

    const Channel* find(qint64 channelId) const;
    const Channel* findByIdentity(const QString& platformId, const QString& platformChannelId) const;

    bool add(const ChannelUrl& url, QString* error = nullptr);
    bool remove(qint64 channelId, QString* error = nullptr);
    bool applyStatus(qint64 channelId, bool online, const QDateTime& startedAt,
                     const QDateTime& checkedAt);

    // Drops saved online state at startup so every channel starts offline and
    // its status is re-probed.
    bool invalidateStatuses(QString* error = nullptr);

signals:
    void channelsChanged();
    void channelAdded(qint64 channelId);
    void channelRemoved(qint64 channelId);
    void channelUpdated(qint64 channelId);

private:
    IChannelStore& m_store;
    QList<Channel> m_channels;
};
