#include "services/status_service.h"

#include "core/platform/platform_adapter.h"
#include "core/platform/platform_registry.h"
#include "core/player/live_time.h"
#include "services/process_runner.h"

#include <QFileInfo>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QTimer>

#include <utility>

namespace {

// Platform pages only hand their embedded data to a browser-like client.
constexpr char kBrowserUserAgent[] =
    "Mozilla/5.0 (Windows NT 10.0; Win64; x64) AppleWebKit/537.36 (KHTML, like Gecko) "
    "Chrome/131.0.0.0 Safari/537.36 StreamViewer/0.1";

constexpr int kLookupPayloadLimit = 4 * 1024 * 1024;

bool usableField(const QString& value)
{
    const QString trimmed = value.trimmed();
    return !trimmed.isEmpty()
        && trimmed.compare(QStringLiteral("NA"), Qt::CaseInsensitive) != 0
        && trimmed.compare(QStringLiteral("None"), Qt::CaseInsensitive) != 0
        && trimmed.compare(QStringLiteral("null"), Qt::CaseInsensitive) != 0;
}

} // namespace

StatusProbeResult parseStatusProbeOutput(const QString& output)
{
    StatusProbeResult result;

    QString line = output.trimmed();
    if (line.contains(QLatin1Char('\n'))) {
        line = line.split(QLatin1Char('\n'), Qt::SkipEmptyParts).last().trimmed();
    }
    if (line.isEmpty()) {
        return result;
    }

    const QStringList fields = line.split(QLatin1Char('|'));
    result.online = fields.first().trimmed().compare(QStringLiteral("True"), Qt::CaseInsensitive) == 0;
    if (!result.online) {
        return result;
    }

    // release_timestamp is the start of the broadcast on YouTube and Kick;
    // Twitch only fills timestamp, which carries the same meaning there.
    for (int index = 1; index < fields.size() && !result.startedAt.isValid(); ++index) {
        if (!usableField(fields.at(index))) {
            continue;
        }
        bool ok = false;
        const qint64 seconds = fields.at(index).trimmed().toLongLong(&ok);
        if (ok) {
            result.startedAt = live_time::fromEpochSeconds(seconds);
        }
    }
    return result;
}

StatusService::StatusService(ProcessRunner& runner, const PlatformRegistry& registry,
                             QNetworkAccessManager& network, QString ytdlpPath, QString cookiesFile,
                             QObject* parent)
    : StatusService(runner, registry, network,
                    [path = std::move(ytdlpPath)]() { return path; }, std::move(cookiesFile), parent)
{
}

StatusService::StatusService(ProcessRunner& runner, const PlatformRegistry& registry,
                             QNetworkAccessManager& network,
                             std::function<QString()> ytdlpPathProvider, QString cookiesFile,
                             QObject* parent)
    : QObject(parent)
    , m_runner(runner)
    , m_registry(registry)
    , m_network(network)
    , m_ytdlpPath(std::move(ytdlpPathProvider))
    , m_cookiesFile(std::move(cookiesFile))
{
    m_timer = new QTimer(this);
    m_timer->setInterval(1000);
    connect(m_timer, &QTimer::timeout, this, &StatusService::tick);
    connect(&m_runner, &ProcessRunner::finished, this,
            [this](const QString& jobId, const ProcessResult& result) { onFinished(jobId, result); });
}

StatusService::~StatusService()
{
    stop();
}

void StatusService::setChannels(const QList<Channel>& channels, int intervalSeconds)
{
    m_intervalSeconds = qBound(5, intervalSeconds, 3600);

    QHash<qint64, Entry> updated;
    const int count = qMax(1, channels.size());

    int position = 0;
    const QDateTime now = QDateTime::currentDateTimeUtc();
    for (const Channel& channel : channels) {
        Entry entry;
        const auto existing = m_entries.constFind(channel.id);
        if (existing != m_entries.constEnd()) {
            entry = existing.value();
            entry.platformId = channel.platformId;
            entry.platformChannelId = channel.platformChannelId;
            entry.probeUrl = channel.probeUrl;
        } else {
            entry.channelId = channel.id;
            entry.platformId = channel.platformId;
            entry.platformChannelId = channel.platformChannelId;
            entry.probeUrl = channel.probeUrl;
            const qint64 staggerMs = static_cast<qint64>(position) * m_intervalSeconds * 1000 / count;
            entry.nextDue = now.addMSecs(staggerMs);
        }
        updated.insert(channel.id, entry);
        ++position;
    }

    for (Entry& removed : m_entries) {
        if (!updated.contains(removed.channelId)) {
            cancelProbe(removed);
        }
    }

    m_entries = updated;
}

void StatusService::recheckAll()
{
    const QDateTime now = QDateTime::currentDateTimeUtc();
    for (Entry& entry : m_entries) {
        entry.failures = 0;
        if (!entry.inFlight) {
            entry.nextDue = now;
        }
    }
    if (m_running) {
        tick();
    }
}

void StatusService::start()
{
    if (m_running) {
        return;
    }
    m_running = true;
    m_timer->start();
    tick();
}

void StatusService::stop()
{
    if (!m_running) {
        return;
    }
    m_running = false;
    m_timer->stop();
    for (Entry& entry : m_entries) {
        cancelProbe(entry);
    }
}

void StatusService::tick()
{
    if (!m_running) {
        return;
    }
    const QDateTime now = QDateTime::currentDateTimeUtc();
    for (Entry& entry : m_entries) {
        if (!entry.inFlight && entry.nextDue <= now) {
            startProbe(entry);
        }
    }
}

void StatusService::startProbe(Entry& entry)
{
    if (entry.inFlight) {
        return;
    }
    if (entry.probeUrl.isEmpty()) {
        entry.nextDue = QDateTime::currentDateTimeUtc().addSecs(m_intervalSeconds);
        return;
    }

    const IPlatformAdapter* adapter = m_registry.adapterForId(entry.platformId);
    const IStatusSource* source = adapter ? adapter->statusSource() : nullptr;
    if (source) {
        QList<StatusLookupRequest> requests = source->lookupRequests(entry.probeUrl, entry.platformChannelId);
        requests.removeIf([](const StatusLookupRequest& request) {
            return !request.url.isValid() || request.url.isEmpty();
        });
        if (!requests.isEmpty()) {
            entry.lookupRequests = requests;
            entry.lookupIndex = 0;
            entry.inFlight = true;
            startHttpLookup(entry);
            return;
        }
    }

    entry.inFlight = true;
    startYtDlpProbe(entry);
}

void StatusService::startHttpLookup(Entry& entry)
{
    const StatusLookupRequest& lookup = entry.lookupRequests.at(entry.lookupIndex);

    QNetworkRequest request{lookup.url};
    request.setHeader(QNetworkRequest::UserAgentHeader, QString::fromLatin1(kBrowserUserAgent));
    request.setRawHeader("Accept", "application/json,text/html;q=0.9,*/*;q=0.8");
    request.setRawHeader("Accept-Language", "en-US,en;q=0.9");
    for (const auto& header : lookup.headers) {
        request.setRawHeader(header.first, header.second);
    }
    request.setTransferTimeout(15000);
    request.setMaximumRedirectsAllowed(5);
    request.setAttribute(QNetworkRequest::CacheLoadControlAttribute, QNetworkRequest::AlwaysNetwork);

    const QByteArray method = lookup.method.isEmpty() ? QByteArrayLiteral("GET") : lookup.method.toUpper();
    QNetworkReply* reply = method == QByteArrayLiteral("POST")
        ? m_network.post(request, lookup.body)
        : m_network.get(request);
    entry.reply = reply;

    connect(reply, &QNetworkReply::finished, this, [this, reply]() {
        Entry* found = entryForReply(reply);
        if (!found) {
            reply->deleteLater();
            return;
        }
        found->reply = nullptr;
        handleHttpFinished(*found, reply);
        reply->deleteLater();
    });
}

void StatusService::handleHttpFinished(Entry& entry, QNetworkReply* reply)
{
    const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    const QByteArray data = reply->readAll();
    const QNetworkReply::NetworkError error = reply->error();
    const bool usable = error == QNetworkReply::NoError && !data.isEmpty()
        && data.size() <= kLookupPayloadLimit;

    if (usable) {
        const IPlatformAdapter* adapter = m_registry.adapterForId(entry.platformId);
        const IStatusSource* source = adapter ? adapter->statusSource() : nullptr;
        const std::optional<StatusProbeResult> probe = source
            ? source->parseStatus(entry.lookupIndex, data)
            : std::nullopt;
        if (probe) {
            entry.lookupRequests.clear();
            entry.lookupIndex = 0;
            entry.inFlight = false;

            const QDateTime now = QDateTime::currentDateTimeUtc();
            entry.failures = 0;
            entry.nextDue = now.addSecs(m_intervalSeconds);
            emit statusUpdated(entry.channelId, probe->online, probe->startedAt, now);
            return;
        }
        qDebug("Status lookup for channel %lld returned an indeterminate document: %s (%lld bytes).",
               static_cast<long long>(entry.channelId),
               qPrintable(entry.lookupRequests.at(entry.lookupIndex).url.toString()),
               static_cast<long long>(data.size()));
    } else {
        qDebug("Status lookup for channel %lld failed: %s (http %d, %lld bytes, %s)",
               static_cast<long long>(entry.channelId),
               qPrintable(entry.lookupRequests.at(entry.lookupIndex).url.toString()), status,
               static_cast<long long>(data.size()), qPrintable(reply->errorString()));
    }

    ++entry.lookupIndex;
    if (entry.lookupIndex < entry.lookupRequests.size()) {
        startHttpLookup(entry);
        return;
    }

    qDebug("Status lookup for channel %lld falling back to yt-dlp.",
           static_cast<long long>(entry.channelId));
    entry.lookupRequests.clear();
    entry.lookupIndex = 0;
    startYtDlpProbe(entry);
}

void StatusService::startYtDlpProbe(Entry& entry)
{
    if (entry.probeUrl.isEmpty()) {
        entry.inFlight = false;
        entry.nextDue = QDateTime::currentDateTimeUtc().addSecs(m_intervalSeconds);
        return;
    }

    const QString ytdlpPath = m_ytdlpPath ? m_ytdlpPath().trimmed() : QString();
    if (ytdlpPath.isEmpty() || !QFileInfo::exists(ytdlpPath)) {
        entry.inFlight = false;
        entry.nextDue = QDateTime::currentDateTimeUtc().addSecs(m_intervalSeconds);
        const QString message = ytdlpPath.isEmpty()
            ? QStringLiteral("yt-dlp is not installed yet. Open Settings > Components to install it.")
            : QStringLiteral("yt-dlp was not found at %1.").arg(ytdlpPath);
        qWarning("Status probe for channel %lld failed: %s",
                 static_cast<long long>(entry.channelId), qPrintable(message));
        emit probeFailed(entry.channelId, message);
        return;
    }

    QStringList arguments;
    arguments << QStringLiteral("--no-config") << QStringLiteral("--no-warnings")
              << QStringLiteral("--no-playlist") << QStringLiteral("--simulate")
              << QStringLiteral("--socket-timeout") << QStringLiteral("20")
              << QStringLiteral("--print")
              << QStringLiteral("%(is_live)s|%(release_timestamp)s|%(timestamp)s");
    if (!m_cookiesFile.isEmpty() && QFileInfo::exists(m_cookiesFile)) {
        arguments << QStringLiteral("--cookies") << m_cookiesFile;
    }
    arguments << entry.probeUrl;

    entry.jobId = m_runner.run(ytdlpPath, arguments, 45000);
}

void StatusService::onFinished(const QString& jobId, const ProcessResult& result)
{
    Entry* entry = entryForJob(jobId);
    if (!entry) {
        return;
    }

    entry->inFlight = false;
    entry->jobId.clear();

    const QDateTime now = QDateTime::currentDateTimeUtc();

    if (!result.succeeded()) {
        if (!result.started || result.timedOut) {
            ++entry->failures;
            const int backoffSteps = qMin(entry->failures, 5);
            const qint64 delaySeconds = static_cast<qint64>(m_intervalSeconds) * (1LL << backoffSteps);
            entry->nextDue = now.addSecs(qMin<qint64>(delaySeconds, 3600));

            const QString message = result.timedOut
                ? QStringLiteral("Status probe timed out.")
                : QStringLiteral("Could not start yt-dlp: %1").arg(result.error);
            qWarning("Status probe for channel %lld failed: %s",
                     static_cast<long long>(entry->channelId),
                     qPrintable(message));
            emit probeFailed(entry->channelId, message);
            return;
        }
        // A normal non-zero exit usually means that the channel is not live.
    }

    const StatusProbeResult probe = parseStatusProbeOutput(QString::fromUtf8(result.standardOutput));

    entry->failures = 0;
    entry->nextDue = now.addSecs(m_intervalSeconds);

    emit statusUpdated(entry->channelId, probe.online, probe.startedAt, now);
}

void StatusService::cancelProbe(Entry& entry)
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
    entry.lookupRequests.clear();
    entry.lookupIndex = 0;
    entry.inFlight = false;
}

StatusService::Entry* StatusService::entryForJob(const QString& jobId)
{
    for (Entry& entry : m_entries) {
        if (entry.jobId == jobId) {
            return &entry;
        }
    }
    return nullptr;
}

StatusService::Entry* StatusService::entryForReply(QNetworkReply* reply)
{
    for (Entry& entry : m_entries) {
        if (entry.reply == reply) {
            return &entry;
        }
    }
    return nullptr;
}
