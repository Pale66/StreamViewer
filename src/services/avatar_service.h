#pragma once

#include "core/channel/channel.h"

#include <QDateTime>
#include <QHash>
#include <QImage>
#include <QObject>
#include <QString>
#include <QStringList>

class IAvatarStore;
class PlatformRegistry;
class QNetworkAccessManager;
class QNetworkReply;
class QTimer;

// Fetches and caches channel profile images.
//
// Avatars are independent from previews and from playback: they are looked up
// for every saved channel regardless of its online state or of which browser
// view is visible. Persisted avatars are loaded synchronously at startup and
// rendered before any network work; the network is only used for channels
// without a stored image and to refresh images older than the configured TTL.
class AvatarService : public QObject
{
    Q_OBJECT

public:
    AvatarService(IAvatarStore& store, const PlatformRegistry& registry, QNetworkAccessManager& network,
                  int refreshHours, QObject* parent = nullptr);
    ~AvatarService() override;

    // Loads the persisted avatars into memory. Called once at startup, before
    // the UI is built.
    void load();

    // Reconciles the service with the saved channel list. New channels without
    // a stored avatar are queued immediately; removed channels are cancelled.
    void setChannels(const QList<Channel>& channels);

    // Forces every idle channel's avatar to be looked up and downloaded again
    // on the next tick, keeping the last good image until a new one arrives.
    void refreshAll();

signals:
    void avatarReady(qint64 channelId, const QImage& image);
    void avatarUnavailable(qint64 channelId);

private:
    enum class Stage {
        Idle,
        LookingUp,
        Downloading,
    };

    struct CachedAvatar {
        QImage image;
        QString sourceUrl;
        QDateTime fetchedAt;
    };

    struct Entry {
        Channel channel;
        QStringList lookupUrls;
        QString imageUrl;
        QDateTime nextDue;
        int lookupIndex = 0;
        int failures = 0;
        Stage stage = Stage::Idle;
        QNetworkReply* reply = nullptr;
    };

    void tick();
    void startAttempt(Entry& entry);
    void requestLookup(Entry& entry);
    void requestDownload(Entry& entry);
    void handleLookup(Entry& entry, QNetworkReply* reply);
    void handleDownload(Entry& entry, QNetworkReply* reply);
    void failAttempt(Entry& entry);
    void cancelEntry(Entry& entry);
    Entry* entryForReply(QNetworkReply* reply);
    int runningCount() const;

    IAvatarStore& m_store;
    const PlatformRegistry& m_registry;
    QNetworkAccessManager& m_network;
    QHash<qint64, CachedAvatar> m_cached;
    QHash<qint64, Entry> m_entries;
    QTimer* m_timer = nullptr;
    int m_refreshHours = 24;
    bool m_loaded = false;
};
