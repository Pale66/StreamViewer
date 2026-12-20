#include "services/ytdlp_extractor.h"

#include "core/platform/platform_registry.h"
#include "core/player/stream_info.h"
#include "services/process_runner.h"

#include <QFileInfo>
#include <QFutureWatcher>
#include <QLoggingCategory>
#include <QTimer>
#include <QtConcurrent>

#include <utility>

namespace {

QString failureMessage(const ProcessResult& result)
{
    if (!result.started) {
        return QStringLiteral("Could not start yt-dlp: %1").arg(result.error);
    }
    if (result.timedOut) {
        return QStringLiteral("Stream extraction timed out.");
    }
    if (result.cancelled) {
        return QStringLiteral("Stream extraction was cancelled.");
    }

    QString detail = QString::fromUtf8(result.standardError).trimmed();
    if (detail.isEmpty()) {
        detail = QString::fromUtf8(result.standardOutput).trimmed();
    }
    if (detail.size() > 1500) {
        detail = detail.right(1500);
    }
    if (detail.isEmpty()) {
        detail = QStringLiteral("no diagnostic output");
    }
    return QStringLiteral("yt-dlp failed (exit code %1): %2").arg(result.exitCode).arg(detail);
}

} // namespace

YtdlpExtractor::YtdlpExtractor(ProcessRunner& runner, const PlatformRegistry& registry, QString ytdlpPath,
                               QString cookiesFile, QObject* parent)
    : YtdlpExtractor(runner, registry, [path = std::move(ytdlpPath)]() { return path; },
                     std::move(cookiesFile), parent)
{
}

YtdlpExtractor::YtdlpExtractor(ProcessRunner& runner, const PlatformRegistry& registry,
                               std::function<QString()> ytdlpPathProvider, QString cookiesFile,
                               QObject* parent)
    : IStreamExtractor(parent)
    , m_runner(runner)
    , m_registry(registry)
    , m_ytdlpPath(std::move(ytdlpPathProvider))
    , m_cookiesFile(std::move(cookiesFile))
{
    connect(&m_runner, &ProcessRunner::finished, this,
            [this](const QString& jobId, const ProcessResult& result) { onProcessFinished(jobId, result); });
}

void YtdlpExtractor::extract(const Channel& channel, const QString& qualityId, const QString& requestId)
{
    Request request;
    request.requestId = requestId;
    request.channel = channel;
    request.qualityId = qualityId;

    const IPlatformAdapter* adapter = m_registry.adapterForId(channel.platformId);
    const bool preferPagePlayback = adapter ? adapter->prefersPagePlayback() : false;

    // Platforms may expose a dedicated status/live URL. YouTube, for example,
    // uses a channel page for browsing but a "/live" URL to extract the stream
    // that is currently running.
    request.targetUrl = channel.probeUrl.isEmpty() ? channel.canonicalUrl : channel.probeUrl;

    const QString ytdlpPath = m_ytdlpPath ? m_ytdlpPath().trimmed() : QString();
    if (ytdlpPath.isEmpty() || !QFileInfo::exists(ytdlpPath)) {
        const QString message = ytdlpPath.isEmpty()
            ? QStringLiteral("yt-dlp is not installed yet. Open Settings > Components to install it.")
            : QStringLiteral("yt-dlp was not found at %1. Open Settings > Components or fix the "
                             "media/ytdlp_path override.").arg(ytdlpPath);
        qWarning("Stream extraction for %s failed: %s", qPrintable(channel.canonicalUrl),
                 qPrintable(message));
        QTimer::singleShot(0, this, [this, requestId, channel, message]() {
            emit failed(requestId, channel, message);
        });
        return;
    }

    QStringList arguments;
    arguments << QStringLiteral("--no-config") << QStringLiteral("--no-warnings")
              << QStringLiteral("--no-playlist") << QStringLiteral("--no-progress")
              << QStringLiteral("--socket-timeout") << QStringLiteral("30")
              << QStringLiteral("--dump-single-json")
              << QStringLiteral("-f") << formatSelectorForQualityId(qualityId);

    if (!m_cookiesFile.isEmpty() && QFileInfo::exists(m_cookiesFile)) {
        arguments << QStringLiteral("--cookies") << m_cookiesFile;
    }
    arguments << request.targetUrl;

    qDebug("Extracting %s (quality %s, ytdl playback: %s)",
           qPrintable(request.targetUrl),
           qPrintable(qualityId),
           preferPagePlayback ? "yes" : "no");

    request.jobId = m_runner.run(ytdlpPath, arguments, 90000);
    m_requests.insert(requestId, request);
    m_jobRequests.insert(request.jobId, requestId);
}

void YtdlpExtractor::cancel(const QString& requestId)
{
    const auto iterator = m_requests.find(requestId);
    if (iterator == m_requests.end()) {
        return;
    }

    const QString jobId = iterator->jobId;
    m_requests.erase(iterator);
    if (!jobId.isEmpty()) {
        m_jobRequests.remove(jobId);
        m_runner.cancel(jobId);
    }
}

void YtdlpExtractor::onProcessFinished(const QString& jobId, const ProcessResult& result)
{
    const QString requestId = m_jobRequests.take(jobId);
    if (requestId.isEmpty()) {
        return;
    }

    const auto iterator = m_requests.find(requestId);
    if (iterator == m_requests.end()) {
        return;
    }
    const Request request = *iterator;
    iterator->jobId.clear();

    if (!result.succeeded()) {
        const QString message = failureMessage(result);
        qWarning("Extraction failed for %s: %s", qPrintable(request.targetUrl), qPrintable(message));
        m_requests.erase(m_requests.find(requestId));
        emit failed(requestId, request.channel, message);
        return;
    }

    const IPlatformAdapter* adapter = m_registry.adapterForId(request.channel.platformId);
    const bool preferPagePlayback = adapter ? adapter->prefersPagePlayback() : false;
    const QByteArray output = result.standardOutput;
    const QString pageUrl = request.targetUrl;
    const QString qualityId = request.qualityId;

    auto* watcher = new QFutureWatcher<StreamParseResult>(this);
    connect(watcher, &QFutureWatcherBase::finished, this, [this, watcher, requestId]() {
        const StreamParseResult parsed = watcher->result();
        watcher->deleteLater();
        deliverResult(requestId, parsed);
    });
    watcher->setFuture(QtConcurrent::run([output, pageUrl, preferPagePlayback, qualityId]() {
        return parseYtdlpJson(output, pageUrl, preferPagePlayback, qualityId);
    }));
}

void YtdlpExtractor::deliverResult(const QString& requestId, StreamParseResult parsed)
{
    const auto iterator = m_requests.find(requestId);
    if (iterator == m_requests.end()) {
        return;
    }

    const Request request = *iterator;
    m_requests.erase(iterator);

    if (!parsed.ok) {
        qWarning("Could not parse extraction for %s: %s",
                 qPrintable(request.targetUrl),
                 qPrintable(parsed.error));
        emit failed(requestId, request.channel, parsed.error);
        return;
    }

    emit completed(requestId, request.channel, parsed.stream);
}
