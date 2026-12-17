#pragma once

#include "core/channel/channel.h"

#include <QList>
#include <QString>

#include <optional>

class Database;

// Persistence-facing channel operations, kept behind an interface so the
// catalog can be tested with an in-memory implementation.
class IChannelStore
{
public:
    virtual ~IChannelStore() = default;

    virtual QList<Channel> load(QString* error = nullptr) = 0;
    virtual bool add(Channel* channel, QString* error = nullptr) = 0;
    virtual bool remove(qint64 channelId, QString* error = nullptr) = 0;
    virtual bool updateStatus(qint64 channelId, bool online, const QDateTime& lastChecked,
                              QString* error = nullptr) = 0;
    virtual bool clearStatuses(QString* error = nullptr) = 0;
};

class ChannelStore final : public IChannelStore
{
public:
    explicit ChannelStore(Database& database);

    QList<Channel> load(QString* error = nullptr) override;
    bool add(Channel* channel, QString* error = nullptr) override;
    bool remove(qint64 channelId, QString* error = nullptr) override;
    bool updateStatus(qint64 channelId, bool online, const QDateTime& lastChecked,
                      QString* error = nullptr) override;
    bool clearStatuses(QString* error = nullptr) override;

private:
    Database& m_database;
};
