#include "services/preview_service.h"

#include "core/platform/platform_registry.h"
#include "services/process_runner.h"

#include <QFileInfo>
#include <QLoggingCategory>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>

#include <utility>

namespace {

constexpr int kMaxActions = 1024;

QString firstLine(const QByteArray& data)
{
    const QString text = QString::fromUtf8(data).trimmed();
    if (text.isEmpty()) {
        return QString();
    }
    return text.split(QLatin1Char('\n'), Qt::SkipEmptyParts).first().trimmed();
}

} // namespace

bool previewDueAfterStatusCheck(int onlineCheckNumber, int everyNStatusChecks, bool hasPreview)
{
    if (onlineCheckNumber <= 0) {
        return false;
    }
    if (!hasPreview) {
        return true;
    }
    return onlineCheckNumber % qMax(1, everyNStatusChecks) == 0;
}

QString previewResolutionUrl(const Channel& channel)
{
    return channel.probeUrl.isEmpty() ? channel.canonicalUrl : channel.probeUrl;
}

PreviewService::PreviewService(ProcessRunner& runner, const PlatformRegistry& registry,
                               QNetworkAccessManager& network, QString ytdlpPath, QString ffmpegPath,
                               QString cookiesFile, QObject* parent)
    : PreviewService(runner, registry, network, [path = std::move(ytdlpPath)]() { return path; },
                     [path = std::move(ffmpegPath)]() { return path; }, std::move(cookiesFile), parent)
{
}

PreviewService::PreviewService(ProcessRunner& runner, const PlatformRegistry& registry,
                               QNetworkAccessManager& network,
                               std::function<QString()> ytdlpPathProvider,
                               std::function<QString()> ffmpegPathProvider, QString cookiesFile,
                               QObject* parent)
    : QObject(parent)
    , m_runner(runner)
    , m_registry(registry)
    , m_network(network)
    , m_ytdlpPath(std::move(ytdlpPathProvider))
    , m_ffmpegPath(std::move(ffmpegPathProvider))
    , m_cookiesFile(std::move(cookiesFile))
{
    connect(&m_runner, &ProcessRunner::finished, this,
            [this](const QString& jobId, const ProcessResult& result) {
                Entry* entry = entryForJob(jobId);
                if (!entry) {
                    return;
                }
                entry->jobId.clear();

                if (entry->stage == Stage::Resolving) {
                    if (!result.succeeded()) {
                        failEntry(*entry);
                        return;
                    }

                    const QString url = firstLine(result.standardOutput);
                    if (url.isEmpty()) {
                        failEntry(*entry);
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
                        failEntry(*entry);
                        return;
                    }

                    QImage image;
                    if (!image.loadFromData(result.standardOutput)) {
                        failEntry(*entry);
                        return;
                    }

                    finishEntry(*entry, image);
                }
            });
}

PreviewService::~PreviewService()
{
    m_active = false;
    for (Entry& entry : m_entries) {
        cancelEntry(entry);
    }
    m_entries.clear();
}

void PreviewService::setChannels(const QList<Channel>& channels)
{
    QHash<qint64, Entry> updated;
    QList<qint64> discarded;

    for (const Channel& channel : channels) {
        const auto existing = m_entries.find(channel.id);
        if (existing != m_entries.end()) {
            Entry entry = existing.value();
            const bool wasOnline = entry.channel.online;
            entry.channel = channel;
            if (wasOnline != channel.online) {
                // A stopped live preview does not carry over into the other
                // state.
                cancelEntry(entry);
                entry.pending = false;
                entry.retryOnNextStatusCheck = false;
                entry.onlineChecks = 0;
                entry.thumbnailRetryAt = QDateTime();
                entry.streamUrl.clear();
                entry.streamResolvedAt = QDateTime();
                if (!entry.lastGood.isNull()) {
                    entry.lastGood = QImage();
                    discarded.append(channel.id);
                }
            }
            updated.insert(channel.id, entry);
            m_entries.erase(existing);
        } else {
            Entry entry;
            entry.channel = channel;
            updated.insert(channel.id, entry);
        }
    }

    for (Entry& removed : m_entries) {
        cancelEntry(removed);
    }

    m_entries = updated;
    for (qint64 channelId : discarded) {
        emit previewUnavailable(channelId);
    }
    if (m_active) {
        pump();
    }
}

void PreviewService::setActive(bool active)
{
    if (m_active == active) {
        return;
    }
    m_active = active;

    if (!active) {
        for (Entry& entry : m_entries) {
            const bool hadWork = entry.stage != Stage::Idle;
            cancelEntry(entry);
            if (hadWork && entry.channel.online) {
                entry.pending = true;
            }
        }
        return;
    }

    pump();
}

void PreviewService::recordStatusCheck(qint64 channelId, bool online)
{
    const auto found = m_entries.find(channelId);
    if (found == m_entries.end()) {
        return;
    }

    Entry& entry = found.value();
    if (!online) {
        entry.onlineChecks = 0;
        entry.pending = false;
        entry.retryOnNextStatusCheck = false;
        cancelEntry(entry);
        if (!entry.lastGood.isNull()) {
            entry.lastGood = QImage();
            entry.thumbnailRetryAt = QDateTime();
            entry.streamUrl.clear();
            entry.streamResolvedAt = QDateTime();
            emit previewUnavailable(channelId);
        }
        return;
    }

    if (!entry.channel.online) {
        return;
    }
    if (!platformEnabled(entry.channel.platformId)) {
        return;
    }

    ++entry.onlineChecks;
    if (entry.stage != Stage::Idle) {
        // A capture is already running for this channel; its result is newer
        // than another capture started by this status check would be.
        return;
    }
    if (!entry.retryOnNextStatusCheck
        && !previewDueAfterStatusCheck(entry.onlineChecks, m_everyNStatusChecks, !entry.lastGood.isNull())) {
        return;
    }

    entry.pending = true;
    pump();
}

void PreviewService::setEveryNStatusChecks(int checks)
{
    m_everyNStatusChecks = qBound(1, checks, 3600);
}

void PreviewService::setConcurrency(int concurrency)
{
    m_concurrency = qBound(1, concurrency, 8);
}

void PreviewService::setResolveTtlMinutes(int minutes)
{
    m_resolveTtlMinutes = qBound(1, minutes, 60);
}

void PreviewService::setPlatformEnabled(const QString& platformId, bool enabled)
{
    const QString key = platformId.trimmed().toLower();
    if (key.isEmpty()) {
        return;
    }

    if (enabled) {
        m_disabledPlatforms.remove(key);
        if (m_active) {
            pump();
        }
        return;
    }

    m_disabledPlatforms.insert(key);
    for (Entry& entry : m_entries) {
        if (entry.channel.platformId.trimmed().toLower() != key) {
            continue;
        }
        cancelEntry(entry);
        entry.pending = false;
        entry.retryOnNextStatusCheck = false;
        entry.onlineChecks = 0;
    }
}

bool PreviewService::platformEnabled(const QString& platformId) const
{
    return !m_disabledPlatforms.contains(platformId.trimmed().toLower());
}

void PreviewService::pump()
{
    if (!m_active) {
        return;
    }

    int running = runningCount();
    int actions = 0;

    for (Entry& entry : m_entries) {
        if (actions >= kMaxActions) {
            break;
        }
        if (entry.stage != Stage::Idle) {
            continue;
        }
        if (!entry.channel.online || !entry.pending) {
            continue;
        }
        if (!platformEnabled(entry.channel.platformId)) {
            entry.pending = false;
            entry.retryOnNextStatusCheck = false;
            continue;
        }
        if (running >= m_concurrency) {
            break;
        }

        entry.pending = false;
        entry.retryOnNextStatusCheck = false;
        startForEntry(entry);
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
    const QString ytdlpPath = m_ytdlpPath ? m_ytdlpPath().trimmed() : QString();
    if (ytdlpPath.isEmpty() || !QFileInfo::exists(ytdlpPath)) {
        qWarning("Preview resolution for channel %lld skipped: %s",
                 static_cast<long long>(entry.channel.id),
                 ytdlpPath.isEmpty()
                     ? "yt-dlp is not installed yet; install it in Settings > Components."
                     : qPrintable(QStringLiteral("yt-dlp was not found at %1.").arg(ytdlpPath)));
        failEntry(entry);
        return;
    }

    QStringList arguments;
    arguments << QStringLiteral("--no-config") << QStringLiteral("--no-warnings")
              << QStringLiteral("--no-playlist") << QStringLiteral("--no-progress")
              << QStringLiteral("--socket-timeout") << QStringLiteral("20")
              << QStringLiteral("-g") << QStringLiteral("-f") << QStringLiteral("bestvideo/best");
    if (!m_cookiesFile.isEmpty() && QFileInfo::exists(m_cookiesFile)) {
        arguments << QStringLiteral("--cookies") << m_cookiesFile;
    }
    arguments << previewResolutionUrl(entry.channel);

    entry.jobId = m_runner.run(ytdlpPath, arguments, 45000);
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
                reply->deleteLater();
                finishEntry(*found, image);
                return;
            }
        }

        // Fall back to a resolved stream frame and retry the thumbnail after
        // the resolve cache expires.
        found->thumbnailRetryAt = QDateTime::currentDateTimeUtc().addSecs(m_resolveTtlMinutes * 60);
        reply->deleteLater();
        failEntry(*found);
    });
}

void PreviewService::startFrameCapture(Entry& entry)
{
    const QString ffmpegPath = m_ffmpegPath ? m_ffmpegPath().trimmed() : QString();
    if (ffmpegPath.isEmpty() || !QFileInfo::exists(ffmpegPath)) {
        qWarning("Preview frame capture for channel %lld skipped: %s",
                 static_cast<long long>(entry.channel.id),
                 ffmpegPath.isEmpty()
                     ? "FFmpeg is not installed yet; install it in Settings > Components."
                     : qPrintable(QStringLiteral("FFmpeg was not found at %1.").arg(ffmpegPath)));
        failEntry(entry);
        return;
    }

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

    entry.jobId = m_runner.run(ffmpegPath, arguments, 15000);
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
    entry.retryOnNextStatusCheck = false;
    emit previewReady(entry.channel.id, image);
    pump();
}

void PreviewService::failEntry(Entry& entry)
{
    entry.stage = Stage::Idle;
    entry.retryOnNextStatusCheck = true;
    if (entry.lastGood.isNull()) {
        emit previewUnavailable(entry.channel.id);
    }
    pump();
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
