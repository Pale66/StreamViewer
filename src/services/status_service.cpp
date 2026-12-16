#include "services/status_service.h"

#include "core/player/live_time.h"
#include "services/process_runner.h"

#include <QFileInfo>
#include <QLoggingCategory>
#include <QTimer>

#include <utility>

namespace {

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

StatusService::StatusService(ProcessRunner& runner, QString ytdlpPath, QString cookiesFile, QObject* parent)
    : QObject(parent)
    , m_runner(runner)
    , m_ytdlpPath(std::move(ytdlpPath))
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
    m_intervalSeconds = qBound(10, intervalSeconds, 3600);

    QHash<qint64, Entry> updated;
    const int count = qMax(1, channels.size());

    int position = 0;
    const QDateTime now = QDateTime::currentDateTimeUtc();
    for (const Channel& channel : channels) {
        Entry entry;
        const auto existing = m_entries.constFind(channel.id);
        if (existing != m_entries.constEnd()) {
            entry = existing.value();
            entry.probeUrl = channel.probeUrl;
        } else {
            entry.channelId = channel.id;
            entry.probeUrl = channel.probeUrl;
            const qint64 staggerMs = static_cast<qint64>(position) * m_intervalSeconds * 1000 / count;
            entry.nextDue = now.addMSecs(staggerMs);
        }
        updated.insert(channel.id, entry);
        ++position;
    }

    for (const Entry& entry : std::as_const(m_entries)) {
        if (!updated.contains(entry.channelId)) {
            if (!entry.jobId.isEmpty()) {
                m_runner.cancel(entry.jobId);
            }
        }
    }

    m_entries = updated;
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
        if (!entry.jobId.isEmpty()) {
            m_runner.cancel(entry.jobId);
            entry.jobId.clear();
            entry.inFlight = false;
        }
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
    if (entry.probeUrl.isEmpty() || entry.jobId.isEmpty() == false) {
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

    entry.inFlight = true;
    entry.jobId = m_runner.run(m_ytdlpPath, arguments, 45000);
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

StatusService::Entry* StatusService::entryForJob(const QString& jobId)
{
    for (Entry& entry : m_entries) {
        if (entry.jobId == jobId) {
            return &entry;
        }
    }
    return nullptr;
}
