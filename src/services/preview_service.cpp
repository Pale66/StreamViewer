#include "services/preview_service.h"

#include "core/platform/avatar_source.h"
#include "core/platform/platform_registry.h"
#include "services/process_runner.h"

#include <QFileInfo>
#include <QLoggingCategory>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QTimer>

#include <algorithm>
#include <utility>

namespace {

constexpr int kMaxActions = 1024;

// Some platform pages only expose the profile image to a browser-like client.
constexpr char kBrowserUserAgent[] =
    "Mozilla/5.0 (Windows NT 10.0; Win64; x64) AppleWebKit/537.36 (KHTML, like Gecko) "
    "Chrome/131.0.0.0 Safari/537.36 StreamViewer/0.1";

QString firstLine(const QByteArray& data)
{
    const QString text = QString::fromUtf8(data).trimmed();
    if (text.isEmpty()) {
        return QString();
    }
    return text.split(QLatin1Char('\n'), Qt::SkipEmptyParts).first().trimmed();
}

} // namespace

PreviewService::PreviewService(ProcessRunner& runner, const PlatformRegistry& registry,
                               QNetworkAccessManager& network, QString ytdlpPath, QString ffmpegPath,
                               QString cookiesFile, QObject* parent)
    : QObject(parent)
    , m_runner(runner)
    , m_registry(registry)
    , m_network(network)
    , m_ytdlpPath(std::move(ytdlpPath))
    , m_ffmpegPath(std::move(ffmpegPath))
    , m_cookiesFile(std::move(cookiesFile))
{
    m_timer = new QTimer(this);
    m_timer->setInterval(500);
    connect(m_timer, &QTimer::timeout, this, &PreviewService::tick);

    connect(&m_runner, &ProcessRunner::finished, this,
            [this](const QString& jobId, const ProcessResult& result) {
                Entry* entry = entryForJob(jobId);
                if (!entry) {
                    return;
                }
                entry->jobId.clear();

                if (entry->stage == Stage::Resolving) {
                    if (!result.succeeded()) {
                        entry->stage = Stage::Idle;
                        entry->nextDue = QDateTime::currentDateTimeUtc().addMSecs(m_intervalMs);
                        if (entry->lastGood.isNull()) {
                            emit previewUnavailable(entry->channel.id);
                        }
                        return;
                    }

                    const QString url = firstLine(result.standardOutput);
                    if (url.isEmpty()) {
                        entry->stage = Stage::Idle;
                        entry->nextDue = QDateTime::currentDateTimeUtc().addMSecs(m_intervalMs);
                        if (entry->lastGood.isNull()) {
                            emit previewUnavailable(entry->channel.id);
                        }
                        return;
                    }

                    entry->streamUrl = url;
                    entry->streamResolvedAt = QDateTime::currentDateTimeUtc();
                    entry->stage = Stage::CapturingFfmpeg;
                    startFrameCapture(*entry);
                    return;
                }

                if (entry->stage == Stage::CapturingFfmpeg) {
                    if (!result.succeeded() || result.standardOutput.isEmpty()) {
                        entry->stage = Stage::Idle;
                        entry->nextDue = QDateTime::currentDateTimeUtc().addMSecs(m_intervalMs);
                        if (entry->lastGood.isNull()) {
                            emit previewUnavailable(entry->channel.id);
                        }
                        return;
                    }

                    QImage image;
                    if (!image.loadFromData(result.standardOutput)) {
                        entry->stage = Stage::Idle;
                        entry->nextDue = QDateTime::currentDateTimeUtc().addMSecs(m_intervalMs);
                        if (entry->lastGood.isNull()) {
                            emit previewUnavailable(entry->channel.id);
                        }
                        return;
                    }

                    finishEntry(*entry, image);
                }
            });
}

PreviewService::~PreviewService()
{
    m_active = false;
    if (m_timer) {
        m_timer->stop();
    }
    for (Entry& entry : m_entries) {
        cancelEntry(entry);
    }
    m_entries.clear();
}

void PreviewService::setChannels(const QList<Channel>& channels)
{
    QHash<qint64, Entry> updated;
    const QDateTime now = QDateTime::currentDateTimeUtc();

    for (const Channel& channel : channels) {
        const auto existing = m_entries.find(channel.id);
        if (existing != m_entries.end()) {
            Entry entry = existing.value();
            const bool wasOnline = entry.channel.online;
            entry.channel = channel;
            if (wasOnline != channel.online) {
                // A stopped live preview or an in-flight avatar lookup does
                // not carry over into the other state.
                cancelEntry(entry);
                entry.nextDue = now;
                if (channel.online) {
                    entry.streamUrl.clear();
                    entry.streamResolvedAt = QDateTime();
                }
            }
            updated.insert(channel.id, entry);
            m_entries.erase(existing);
        } else {
            Entry entry;
            entry.channel = channel;
            entry.nextDue = now;
            updated.insert(channel.id, entry);
        }
    }

    for (Entry& removed : m_entries) {
        cancelEntry(removed);
    }

    m_entries = updated;
    if (m_active) {
        tick();
    }
}

void PreviewService::setActive(bool active)
{
    if (m_active == active) {
        return;
    }
    m_active = active;

    if (!active) {
        m_timer->stop();
        for (Entry& entry : m_entries) {
            cancelEntry(entry);
        }
        return;
    }

    m_startedAt = QDateTime::currentDateTimeUtc();
    const QDateTime now = m_startedAt;
    const int onlineCount = static_cast<int>(std::count_if(m_entries.cbegin(), m_entries.cend(), [](const Entry& entry) {
        return entry.channel.online;
    }));

    int position = 0;
    const int divisor = qMax(1, onlineCount);
    for (Entry& entry : m_entries) {
        if (entry.channel.online) {
            entry.nextDue = now.addMSecs(static_cast<qint64>(position) * m_intervalMs / divisor);
            ++position;
        } else if (entry.avatar.isNull() && !entry.avatarUnsupported) {
            entry.nextDue = now;
        }
    }

    m_timer->start();
    tick();
}

void PreviewService::setIntervalMs(int intervalMs)
{
    m_intervalMs = qBound(500, intervalMs, 3600000);
}

void PreviewService::setConcurrency(int concurrency)
{
    m_concurrency = qBound(1, concurrency, 8);
}

void PreviewService::setResolveTtlMinutes(int minutes)
{
    m_resolveTtlMinutes = qBound(1, minutes, 60);
}

void PreviewService::tick()
{
    if (!m_active) {
        return;
    }

    const QDateTime now = QDateTime::currentDateTimeUtc();
    int running = runningCount();
    int actions = 0;

    for (Entry& entry : m_entries) {
        if (actions >= kMaxActions) {
            break;
        }
        if (entry.stage != Stage::Idle) {
            continue;
        }
        if (entry.channel.online) {
            // Live previews refresh on the regular interval.
        } else if (entry.avatar.isNull() && !entry.avatarUnsupported) {
            // Offline channels only need the profile image once.
        } else {
            continue;
        }
        if (entry.nextDue > now) {
            continue;
        }
        if (running >= m_concurrency) {
            break;
        }

        if (entry.channel.online) {
            startForEntry(entry);
        } else {
            startAvatarForEntry(entry);
        }
        ++running;
        ++actions;
    }
}

void PreviewService::startForEntry(Entry& entry)
{
    const IPlatformAdapter* adapter = m_registry.adapterForId(entry.channel.platformId);

    // The platform thumbnail is the primary path. If it failed recently, fall
    // back to a resolved stream frame until the retry time passes.
    const QDateTime now = QDateTime::currentDateTimeUtc();
    const bool thumbnailAllowed = !entry.thumbnailRetryAt.isValid() || entry.thumbnailRetryAt <= now;

    QString thumbnail;
    if (thumbnailAllowed) {
        thumbnail = entry.channel.thumbnailUrl;
        if (thumbnail.isEmpty() && adapter) {
            thumbnail = adapter->thumbnailUrl(entry.channel.platformChannelId);
        }
    }

    if (!thumbnail.isEmpty()) {
        entry.imageUrl = thumbnail;
        entry.stage = Stage::CapturingNetwork;
        startThumbnail(entry);
        return;
    }

    const bool streamExpired = !entry.streamResolvedAt.isValid()
        || entry.streamResolvedAt.secsTo(now) >= static_cast<qint64>(m_resolveTtlMinutes) * 60;

    if (entry.streamUrl.isEmpty() || streamExpired) {
        entry.stage = Stage::Resolving;
        startResolve(entry);
        return;
    }

    entry.stage = Stage::CapturingFfmpeg;
    startFrameCapture(entry);
}

void PreviewService::startResolve(Entry& entry)
{
    QStringList arguments;
    arguments << QStringLiteral("--no-config") << QStringLiteral("--no-warnings")
              << QStringLiteral("--no-playlist") << QStringLiteral("--no-progress")
              << QStringLiteral("--socket-timeout") << QStringLiteral("20")
              << QStringLiteral("-g") << QStringLiteral("-f") << QStringLiteral("bestvideo/best");
    if (!m_cookiesFile.isEmpty() && QFileInfo::exists(m_cookiesFile)) {
        arguments << QStringLiteral("--cookies") << m_cookiesFile;
    }
    arguments << entry.channel.canonicalUrl;

    entry.jobId = m_runner.run(m_ytdlpPath, arguments, 45000);
}

void PreviewService::startThumbnail(Entry& entry)
{
    QNetworkRequest request{QUrl(entry.imageUrl)};
    request.setHeader(QNetworkRequest::UserAgentHeader, QStringLiteral("StreamViewer/0.1"));
    request.setTransferTimeout(10000);
    request.setMaximumRedirectsAllowed(5);
    // Live thumbnails change server-side; never serve a cached response.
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
        found->stage = Stage::Idle;

        if (reply->error() == QNetworkReply::NoError) {
            QImage image;
            const QByteArray data = reply->readAll();
            if (data.size() <= 8 * 1024 * 1024 && image.loadFromData(data)) {
                finishEntry(*found, image);
                reply->deleteLater();
                return;
            }
        }

        // Fall back to a resolved stream frame and retry the thumbnail after
        // the resolve cache expires.
        found->thumbnailRetryAt = QDateTime::currentDateTimeUtc().addSecs(m_resolveTtlMinutes * 60);
        found->nextDue = QDateTime::currentDateTimeUtc().addMSecs(m_intervalMs);
        if (found->lastGood.isNull()) {
            emit previewUnavailable(found->channel.id);
        }
        reply->deleteLater();
    });
}

void PreviewService::startFrameCapture(Entry& entry)
{
    QStringList arguments;
    arguments << QStringLiteral("-hide_banner") << QStringLiteral("-loglevel") << QStringLiteral("error")
              << QStringLiteral("-nostdin")
              << QStringLiteral("-rw_timeout") << QStringLiteral("10000000")
              << QStringLiteral("-ss") << QStringLiteral("0")
              << QStringLiteral("-i") << entry.streamUrl
              << QStringLiteral("-frames:v") << QStringLiteral("1")
              << QStringLiteral("-vf") << QStringLiteral("scale=320:180:force_original_aspect_ratio=decrease")
              << QStringLiteral("-f") << QStringLiteral("image2pipe")
              << QStringLiteral("-vcodec") << QStringLiteral("png")
              << QStringLiteral("pipe:1");

    entry.jobId = m_runner.run(m_ffmpegPath, arguments, 15000);
}

void PreviewService::startAvatarForEntry(Entry& entry)
{
    if (entry.channel.online) {
        return;
    }

    const IPlatformAdapter* adapter = m_registry.adapterForId(entry.channel.platformId);
    const IAvatarSource* source = adapter ? adapter->avatarSource() : nullptr;
    const QList<QUrl> lookups = source
        ? source->lookupUrls(entry.channel.canonicalUrl, entry.channel.platformChannelId)
        : QList<QUrl>();

    if (lookups.isEmpty() || !lookups.first().isValid()) {
        // Retrying cannot help when the platform has no public lookup.
        entry.stage = Stage::Idle;
        entry.avatarUnsupported = true;
        entry.nextDue = QDateTime::currentDateTimeUtc().addDays(1);
        if (entry.avatar.isNull()) {
            emit avatarUnavailable(entry.channel.id);
        }
        return;
    }

    entry.imageUrl = lookups.first().toString();
    entry.stage = Stage::ResolvingAvatar;
    startAvatarLookup(entry);
}

void PreviewService::startAvatarLookup(Entry& entry)
{
    QNetworkRequest request{entry.imageUrl};
    request.setHeader(QNetworkRequest::UserAgentHeader, QString::fromLatin1(kBrowserUserAgent));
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

        if (found->stage != Stage::ResolvingAvatar) {
            reply->deleteLater();
            return;
        }

        QString avatarUrl;
        if (reply->error() == QNetworkReply::NoError) {
            const QByteArray data = reply->readAll();
            const IPlatformAdapter* adapter = m_registry.adapterForId(found->channel.platformId);
            const IAvatarSource* source = adapter ? adapter->avatarSource() : nullptr;
            if (data.size() <= 4 * 1024 * 1024 && source) {
                avatarUrl = source->avatarUrl(0, data);
            }
        }
        reply->deleteLater();

        const QUrl parsed(avatarUrl);
        if (!parsed.isValid() || parsed.isEmpty()) {
            failAvatar(*found);
            return;
        }

        found->imageUrl = parsed.toString();
        found->stage = Stage::CapturingAvatar;
        startAvatarDownload(*found);
    });
}

void PreviewService::startAvatarDownload(Entry& entry)
{
    QNetworkRequest request{QUrl(entry.imageUrl)};
    request.setHeader(QNetworkRequest::UserAgentHeader, QString::fromLatin1(kBrowserUserAgent));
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

        if (found->stage != Stage::CapturingAvatar) {
            reply->deleteLater();
            return;
        }

        bool loaded = false;
        if (reply->error() == QNetworkReply::NoError) {
            const QByteArray data = reply->readAll();
            QImage image;
            if (data.size() <= 8 * 1024 * 1024 && image.loadFromData(data)) {
                found->avatar = image;
                found->stage = Stage::Idle;
                found->nextDue = QDateTime::currentDateTimeUtc().addMSecs(m_intervalMs);
                emit avatarReady(found->channel.id, image);
                loaded = true;
            }
        }
        reply->deleteLater();

        if (!loaded) {
            failAvatar(*found);
        }
    });
}

void PreviewService::failAvatar(Entry& entry)
{
    entry.stage = Stage::Idle;
    entry.nextDue = QDateTime::currentDateTimeUtc().addSecs(15 * 60);
    if (entry.avatar.isNull()) {
        emit avatarUnavailable(entry.channel.id);
    }
}

void PreviewService::cancelEntry(Entry& entry)
{
    if (entry.reply) {
        QObject::disconnect(entry.reply, nullptr, this, nullptr);
        entry.reply->abort();
        entry.reply->deleteLater();
        entry.reply = nullptr;
    }
    if (!entry.jobId.isEmpty()) {
        m_runner.cancel(entry.jobId);
        entry.jobId.clear();
    }
    entry.stage = Stage::Idle;
}

void PreviewService::finishEntry(Entry& entry, const QImage& image)
{
    entry.stage = Stage::Idle;
    entry.lastGood = image;
    entry.nextDue = QDateTime::currentDateTimeUtc().addMSecs(m_intervalMs);
    emit previewReady(entry.channel.id, image);
}

PreviewService::Entry* PreviewService::entryForJob(const QString& jobId)
{
    if (jobId.isEmpty()) {
        return nullptr;
    }
    for (Entry& entry : m_entries) {
        if (entry.jobId == jobId) {
            return &entry;
        }
    }
    return nullptr;
}

PreviewService::Entry* PreviewService::entryForReply(QNetworkReply* reply)
{
    for (Entry& entry : m_entries) {
        if (entry.reply == reply) {
            return &entry;
        }
    }
    return nullptr;
}

int PreviewService::runningCount() const
{
    int running = 0;
    for (const Entry& entry : m_entries) {
        if (entry.stage != Stage::Idle) {
            ++running;
        }
    }
    return running;
}
