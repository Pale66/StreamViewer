#pragma once

#include <QDateTime>
#include <QImage>
#include <QList>
#include <QString>

class Database;

// A channel profile image as stored in the database.
struct StoredAvatar
{
    qint64 channelId = 0;
    QImage image;
    QString sourceUrl;
    QDateTime fetchedAt;

    bool isValid() const
    {
        return channelId > 0 && !image.isNull() && fetchedAt.isValid();
    }
};

// Persistence-facing avatar operations, kept behind an interface so the
// avatar service can be tested without a database.
class IAvatarStore
{
public:
    virtual ~IAvatarStore() = default;

    virtual QList<StoredAvatar> load(QString* error = nullptr) = 0;
    virtual bool save(const StoredAvatar& avatar, QString* error = nullptr) = 0;
    virtual bool remove(qint64 channelId, QString* error = nullptr) = 0;
};

// Stores avatars as PNG blobs keyed by the channel id. Rows are removed by the
// database when their channel is deleted.
class AvatarStore final : public IAvatarStore
{
public:
    explicit AvatarStore(Database& database);

    QList<StoredAvatar> load(QString* error = nullptr) override;
    bool save(const StoredAvatar& avatar, QString* error = nullptr) override;
    bool remove(qint64 channelId, QString* error = nullptr) override;

private:
    Database& m_database;
};
