#include "services/avatar_service.h"

#include "core/platform/avatar_source.h"
#include "core/platform/platform_registry.h"
#include "database/avatar_store.h"

#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QTimer>
#include <QUrl>

namespace {

// Platform pages only hand the profile image to a browser-like client.
constexpr char kBrowserUserAgent[] =
    "Mozilla/5.0 (Windows NT 10.0; Win64; x64) AppleWebKit/537.36 (KHTML, like Gecko) "
    "Chrome/131.0.0.0 Safari/537.36 StreamViewer/0.1";

constexpr int kMaxConcurrentRequests = 2;
constexpr int kMaxActionsPerTick = 16;
constexpr int kLookupPayloadLimit = 4 * 1024 * 1024;
constexpr int kImagePayloadLimit = 8 * 1024 * 1024;
constexpr int kStartupRefreshDelaySeconds = 10;
constexpr int kAvatarMaxDimension = 256;
constexpr int kUnsupportedRetrySeconds = 24 * 60 * 60;

// Failed lookups back off instead of spinning: 15 minutes, then 1, 6 and 24
// hours.
qint64 retryDelaySeconds(int failures)
{
    static const qint64 delays[] = {15 * 60, 60 * 60, 6 * 60 * 60, 24 * 60 * 60};
    const int index = qBound(0, failures - 1, static_cast<int>(std::size(delays)) - 1);
    return delays[index];
}

QUrl imageUrlFrom(const QUrl& lookupUrl, const QString& avatarUrl)
{
    const QUrl resolved = lookupUrl.resolved(QUrl(avatarUrl));
    if (!resolved.isValid() || resolved.isEmpty()) {
        return QUrl();
    }
    if (resolved.scheme() != QStringLiteral("http") && resolved.scheme() != QStringLiteral("https")) {
        return QUrl();
    }
    return resolved;
}

} // namespace

AvatarService::AvatarService(IAvatarStore& store, const PlatformRegistry& registry,
                             QNetworkAccessManager& network, int refreshHours, QObject* parent)
    : QObject(parent)
    , m_store(store)
    , m_registry(registry)
    , m_network(network)
    , m_refreshHours(qBound(1, refreshHours, 24 * 30))
{
    m_timer = new QTimer(this);
    m_timer->setInterval(1000);
    connect(m_timer, &QTimer::timeout, this, &AvatarService::tick);
}

AvatarService::~AvatarService()
{
    m_timer->stop();
    for (Entry& entry : m_entries) {
        cancelEntry(entry);
    }
    m_entries.clear();
}

void AvatarService::load()
{
    if (m_loaded) {
        return;
    }
    m_loaded = true;

    QString error;
    const QList<StoredAvatar> stored = m_store.load(&error);
    if (!error.isEmpty()) {
        qWarning("Could not load stored avatars: %s", qPrintable(error));
        return;
    }

    for (const StoredAvatar& avatar : stored) {
        m_cached.insert(avatar.channelId,
                        CachedAvatar{avatar.image, avatar.sourceUrl, avatar.fetchedAt});
    }
    qInfo("Loaded %lld stored avatar(s).", static_cast<long long>(stored.size()));
}

void AvatarService::setChannels(const QList<Channel>& channels)
{
    QHash<qint64, Entry> updated;
    QList<QPair<qint64, QImage>> cachedReady;
    const QDateTime now = QDateTime::currentDateTimeUtc();
    int newChannels = 0;

    for (const Channel& channel : channels) {
        const auto existing = m_entries.find(channel.id);
        if (existing != m_entries.end()) {
            Entry entry = existing.value();
            entry.channel = channel;
            updated.insert(channel.id, entry);
            m_entries.erase(existing);
            continue;
        }

        Entry entry;
        entry.channel = channel;

        const auto cached = m_cached.constFind(channel.id);
        if (cached != m_cached.cend()) {
            // Show the stored image right away and only refresh it in the
            // background once it is older than the TTL.
            cachedReady.append({channel.id, cached->image});
            const QDateTime staleAt = cached->fetchedAt.addSecs(
                static_cast<qint64>(m_refreshHours) * 60 * 60);
            entry.nextDue = staleAt > now ? staleAt : now.addSecs(kStartupRefreshDelaySeconds);
        } else {
            // A newly added channel is fetched immediately; spread a cold start
            // over a few slots so a large list does not burst at once.
            entry.nextDue = now.addMSecs(static_cast<qint64>(newChannels) * 250);
            ++newChannels;
        }
        updated.insert(channel.id, entry);
    }

    for (Entry& removed : m_entries) {
        cancelEntry(removed);
        m_cached.remove(removed.channel.id);
    }

    m_entries = updated;

    if (m_entries.isEmpty()) {
        m_timer->stop();
    } else if (!m_timer->isActive()) {
        m_timer->start();
    }

    for (const auto& ready : cachedReady) {
        emit avatarReady(ready.first, ready.second);
    }

    tick();
}

void AvatarService::refreshAll()
{
    const QDateTime now = QDateTime::currentDateTimeUtc();
    bool anyIdle = false;
    for (Entry& entry : m_entries) {
        if (entry.stage != Stage::Idle) {
            continue;
        }
        entry.lookupIndex = 0;
        entry.failures = 0;
        entry.nextDue = now;
        anyIdle = true;
    }

    if (m_entries.isEmpty()) {
        return;
    }
    if (!m_timer->isActive()) {
        m_timer->start();
    }
    if (anyIdle) {
        tick();
    }
}

void AvatarService::tick()
{
    const QDateTime now = QDateTime::currentDateTimeUtc();
    int running = runningCount();
    int actions = 0;

    for (Entry& entry : m_entries) {
        if (actions >= kMaxActionsPerTick) {
            break;
        }
        if (entry.stage != Stage::Idle || entry.nextDue > now) {
            continue;
        }
        if (running >= kMaxConcurrentRequests) {
            break;
        }

        startAttempt(entry);
        ++running;
        ++actions;
    }
}

void AvatarService::startAttempt(Entry& entry)
{
    const IPlatformAdapter* adapter = m_registry.adapterForId(entry.channel.platformId);
    const IAvatarSource* source = adapter ? adapter->avatarSource() : nullptr;
    const QList<QUrl> lookups = source
        ? source->lookupUrls(entry.channel.canonicalUrl, entry.channel.platformChannelId)
        : QList<QUrl>();

    QStringList urls;
    for (const QUrl& lookup : lookups) {
        if (lookup.isValid() && !lookup.isEmpty()) {
            urls.append(lookup.toString());
        }
    }

    if (urls.isEmpty()) {
        // Nothing can be retried until the platform gains a public source.
        entry.stage = Stage::Idle;
        entry.nextDue = QDateTime::currentDateTimeUtc().addSecs(kUnsupportedRetrySeconds);
        if (!m_cached.contains(entry.channel.id)) {
            emit avatarUnavailable(entry.channel.id);
        }
        return;
    }

    entry.lookupUrls = urls;
    entry.lookupIndex = 0;
    entry.stage = Stage::LookingUp;
    requestLookup(entry);
}

void AvatarService::requestLookup(Entry& entry)
{
    QNetworkRequest request{QUrl(entry.lookupUrls.at(entry.lookupIndex))};
    request.setHeader(QNetworkRequest::UserAgentHeader, QString::fromLatin1(kBrowserUserAgent));
    request.setRawHeader("Accept", "application/json,text/html;q=0.9,*/*;q=0.8");
    request.setRawHeader("Accept-Language", "en-US,en;q=0.9");
    request.setTransferTimeout(15000);
    request.setMaximumRedirectsAllowed(5);
    request.setAttribute(QNetworkRequest::CacheLoadControlAttribute, QNetworkRequest::AlwaysNetwork);

    QNetworkReply* reply = m_network.get(request);
    entry.reply = reply;

    connect(reply, &QNetworkReply::finished, this, [this, reply]() {
        Entry* found = entryForReply(reply);
        if (!found) {
            reply->deleteLater();
            return;
        }
        found->reply = nullptr;
        handleLookup(*found, reply);
        reply->deleteLater();
    });
}

void AvatarService::handleLookup(Entry& entry, QNetworkReply* reply)
{
    if (entry.stage != Stage::LookingUp) {
        return;
    }

    const QString lookupUrl = entry.lookupUrls.at(entry.lookupIndex);
    const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    const QByteArray data = reply->readAll();
    const QNetworkReply::NetworkError error = reply->error();

    QUrl avatarUrl;
    if (error == QNetworkReply::NoError && data.size() <= kLookupPayloadLimit) {
        const IPlatformAdapter* adapter = m_registry.adapterForId(entry.channel.platformId);
        const IAvatarSource* source = adapter ? adapter->avatarSource() : nullptr;
        if (source) {
            avatarUrl = imageUrlFrom(QUrl(lookupUrl), source->avatarUrl(entry.lookupIndex, data));
        }
    } else {
        qDebug("Avatar lookup for channel %lld failed: %s (http %d, %lld bytes, %s)",
               static_cast<long long>(entry.channel.id), qPrintable(lookupUrl), status,
               static_cast<long long>(data.size()), qPrintable(reply->errorString()));
    }

    if (!avatarUrl.isEmpty()) {
        entry.imageUrl = avatarUrl.toString();
        entry.stage = Stage::Downloading;
        requestDownload(entry);
        return;
    }

    ++entry.lookupIndex;
    if (entry.lookupIndex < entry.lookupUrls.size()) {
        requestLookup(entry);
        return;
    }

    failAttempt(entry);
}

void AvatarService::requestDownload(Entry& entry)
{
    QNetworkRequest request{QUrl(entry.imageUrl)};
    request.setHeader(QNetworkRequest::UserAgentHeader, QString::fromLatin1(kBrowserUserAgent));
    request.setRawHeader("Accept", "image/avif,image/webp,image/png,image/*;q=0.8,*/*;q=0.5");
    request.setTransferTimeout(10000);
    request.setMaximumRedirectsAllowed(5);
    request.setAttribute(QNetworkRequest::CacheLoadControlAttribute, QNetworkRequest::AlwaysNetwork);

    QNetworkReply* reply = m_network.get(request);
    entry.reply = reply;

    connect(reply, &QNetworkReply::finished, this, [this, reply]() {
        Entry* found = entryForReply(reply);
        if (!found) {
            reply->deleteLater();
            return;
        }
        found->reply = nullptr;
        handleDownload(*found, reply);
        reply->deleteLater();
    });
}

void AvatarService::handleDownload(Entry& entry, QNetworkReply* reply)
{
    if (entry.stage != Stage::Downloading) {
        return;
    }

    const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    const QByteArray data = reply->readAll();
    const QNetworkReply::NetworkError error = reply->error();

    QImage image;
    bool loaded = false;
    if (error == QNetworkReply::NoError && !data.isEmpty() && data.size() <= kImagePayloadLimit) {
        loaded = image.loadFromData(data);
    }

    if (!loaded) {
        qWarning("Avatar download for channel %lld failed: %s (http %d, %lld bytes, %s)",
                 static_cast<long long>(entry.channel.id), qPrintable(entry.imageUrl), status,
                 static_cast<long long>(data.size()),
                 error == QNetworkReply::NoError ? "decode failed" : qPrintable(reply->errorString()));
        failAttempt(entry);
        return;
    }

    if (image.width() > kAvatarMaxDimension || image.height() > kAvatarMaxDimension) {
        image = image.scaled(kAvatarMaxDimension, kAvatarMaxDimension, Qt::KeepAspectRatio,
                             Qt::SmoothTransformation);
    }

    const QDateTime now = QDateTime::currentDateTimeUtc();
    const CachedAvatar cached{image, entry.imageUrl, now};
    m_cached.insert(entry.channel.id, cached);

    QString storeError;
    if (!m_store.save(StoredAvatar{entry.channel.id, image, entry.imageUrl, now}, &storeError)) {
        qWarning("Could not persist the avatar for channel %lld: %s",
                 static_cast<long long>(entry.channel.id), qPrintable(storeError));
    }

    entry.failures = 0;
    entry.stage = Stage::Idle;
    entry.nextDue = now.addSecs(static_cast<qint64>(m_refreshHours) * 60 * 60);
    emit avatarReady(entry.channel.id, image);
}

void AvatarService::failAttempt(Entry& entry)
{
    ++entry.failures;
    entry.stage = Stage::Idle;
    const qint64 delay = retryDelaySeconds(entry.failures);
    entry.nextDue = QDateTime::currentDateTimeUtc().addSecs(delay);
    qWarning("No avatar found for channel %lld after trying %lld lookup(s); retrying in %llds.",
             static_cast<long long>(entry.channel.id),
             static_cast<long long>(entry.lookupUrls.size()), static_cast<long long>(delay));

    // Keep a previously stored image; only an empty tile falls back.
    if (!m_cached.contains(entry.channel.id)) {
        emit avatarUnavailable(entry.channel.id);
    }
}

void AvatarService::cancelEntry(Entry& entry)
{
    if (entry.reply) {
        QObject::disconnect(entry.reply, nullptr, this, nullptr);
        entry.reply->abort();
        entry.reply->deleteLater();
        entry.reply = nullptr;
    }
    entry.stage = Stage::Idle;
}

AvatarService::Entry* AvatarService::entryForReply(QNetworkReply* reply)
{
    for (Entry& entry : m_entries) {
        if (entry.reply == reply) {
            return &entry;
        }
    }
    return nullptr;
}

int AvatarService::runningCount() const
{
    int running = 0;
    for (const Entry& entry : m_entries) {
        if (entry.stage != Stage::Idle) {
            ++running;
        }
    }
    return running;
}
