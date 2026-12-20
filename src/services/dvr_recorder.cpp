#include "services/dvr_recorder.h"

#include "services/dvr_recorder_arguments.h"
#include "services/process_runner.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QTimer>

#include <utility>

namespace {

constexpr int kPollIntervalMs = 250;
constexpr int kStartupTimeoutMs = 30000;
constexpr int kStallTimeoutMs = 45000;

QString resultDetail(const ProcessResult& result)
{
    if (!result.started) {
        return QStringLiteral("Could not start FFmpeg: %1").arg(result.error);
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
    return detail;
}

} // namespace

DvrRecorder::DvrRecorder(ProcessRunner& runner, QString ffmpegPath, QString cookiesFile, QObject* parent)
    : DvrRecorder(runner, [path = std::move(ffmpegPath)]() { return path; }, std::move(cookiesFile), parent)
{
}

DvrRecorder::DvrRecorder(ProcessRunner& runner, std::function<QString()> ffmpegPathProvider,
                         QString cookiesFile, QObject* parent)
    : IDvrRecorder(parent)
    , m_runner(runner)
    , m_ffmpegPath(std::move(ffmpegPathProvider))
    , m_cookiesFile(std::move(cookiesFile))
{
    m_pollTimer = new QTimer(this);
    m_pollTimer->setInterval(kPollIntervalMs);
    connect(m_pollTimer, &QTimer::timeout, this, &DvrRecorder::pollSourcePlaylist);

    m_watchdog = new QTimer(this);
    m_watchdog->setSingleShot(true);
    connect(m_watchdog, &QTimer::timeout, this, &DvrRecorder::onWatchdog);

    connect(&m_runner, &ProcessRunner::finished, this,
            [this](const QString& jobId, const ProcessResult& result) {
                if (jobId != m_jobId) {
                    return;
                }
                onProcessFinished(jobId, result.exitCode, result.succeeded(), result.cancelled,
                                  resultDetail(result));
            });
}

DvrRecorder::~DvrRecorder()
{
    stop();
}

void DvrRecorder::start(const QString& directory, const QList<MediaInput>& inputs)
{
    if (m_stopping || m_finished || !m_jobId.isEmpty()) {
        return;
    }

    m_directory = directory;
    m_sourcePlaylist = QDir(directory).filePath(QStringLiteral("source.m3u8"));

    if (inputs.isEmpty()) {
        QTimer::singleShot(0, this, [this]() { fail(QStringLiteral("No media formats are available for recording.")); });
        return;
    }

    const QString ffmpegPath = m_ffmpegPath ? m_ffmpegPath().trimmed() : QString();
    if (ffmpegPath.isEmpty() || !QFileInfo::exists(ffmpegPath)) {
        const QString message = ffmpegPath.isEmpty()
            ? QStringLiteral("DVR is unavailable: FFmpeg is not installed yet. Open Settings > Components "
                             "to install it.")
            : QStringLiteral("DVR is unavailable: FFmpeg was not found at %1. Open Settings > Components "
                             "or fix the media/ffmpeg_path override.").arg(ffmpegPath);
        QTimer::singleShot(0, this, [this, message]() { fail(message); });
        return;
    }

    if (!QDir().mkpath(directory)) {
        QTimer::singleShot(0, this, [this]() {
            fail(QStringLiteral("Could not create the DVR folder: %1").arg(m_directory));
        });
        return;
    }

    const QStringList arguments = buildDvrRecorderArguments(inputs, directory, m_cookiesFile);
    m_jobId = m_runner.run(ffmpegPath, arguments, 0);
    m_pollTimer->start();
    armWatchdog(kStartupTimeoutMs);
    pollSourcePlaylist();
}

void DvrRecorder::stop()
{
    if (m_stopping) {
        return;
    }
    m_stopping = true;
    m_finished = true;
    if (m_pollTimer) {
        m_pollTimer->stop();
    }
    if (m_watchdog) {
        m_watchdog->stop();
    }
    if (!m_jobId.isEmpty()) {
        m_runner.cancel(m_jobId);
    }
}

void DvrRecorder::pollSourcePlaylist()
{
    if (m_stopping || m_finished || m_sourcePlaylist.isEmpty()) {
        return;
    }

    QFile file(m_sourcePlaylist);
    if (!file.open(QIODevice::ReadOnly | QIODevice::Text)) {
        return;
    }

    const QList<QByteArray> lines = file.readAll().split('\n');
    qint64 mediaSequence = 0;
    qint64 entryIndex = 0;
    double pendingDuration = 0.0;
    bool hasDuration = false;

    for (QByteArray line : lines) {
        line = line.trimmed();
        if (line.isEmpty()) {
            continue;
        }
        if (line.startsWith("#EXT-X-MEDIA-SEQUENCE:")) {
            bool ok = false;
            const qint64 parsed = line.mid(QByteArrayLiteral("#EXT-X-MEDIA-SEQUENCE:").size()).trimmed().toLongLong(&ok);
            if (ok) {
                mediaSequence = parsed;
            }
            continue;
        }
        if (line.startsWith("#EXTINF:")) {
            const QByteArray value = line.mid(8);
            const int comma = value.indexOf(',');
            bool ok = false;
            const double parsed = (comma >= 0 ? value.left(comma) : value).trimmed().toDouble(&ok);
            pendingDuration = ok && parsed > 0.0 ? parsed : 0.0;
            hasDuration = pendingDuration > 0.0;
            continue;
        }
        if (line.startsWith('#')) {
            continue;
        }

        const qint64 sequence = mediaSequence + entryIndex;
        ++entryIndex;
        if (!hasDuration) {
            continue;
        }
        const double duration = pendingDuration;
        hasDuration = false;
        pendingDuration = 0.0;

        if (sequence <= m_lastEmittedSequence || m_seenSequences.contains(sequence)) {
            continue;
        }

        const QString fileName = QFileInfo(QString::fromUtf8(line)).fileName();
        const QFileInfo segmentInfo(QDir(m_directory).filePath(fileName));
        if (fileName.isEmpty() || !segmentInfo.exists() || segmentInfo.size() <= 0) {
            continue;
        }

        m_seenSequences.insert(sequence);
        m_lastEmittedSequence = qMax(m_lastEmittedSequence, sequence);
        m_started = true;
        armWatchdog(kStallTimeoutMs);
        emit segmentReady(sequence, duration, fileName, segmentInfo.size());
        if (m_stopping || m_finished) {
            return;
        }
    }
}

void DvrRecorder::onProcessFinished(const QString& jobId, int exitCode, bool succeeded, bool cancelled,
                                    const QString& detail)
{
    if (jobId != m_jobId || m_stopping || m_finished) {
        return;
    }
    pollSourcePlaylist();
    if (m_stopping || m_finished) {
        return;
    }
    m_finished = true;
    m_pollTimer->stop();
    m_watchdog->stop();

    if (cancelled) {
        return;
    }
    if (succeeded && exitCode == 0) {
        emit ended(QStringLiteral("The stream ended; recording stopped."));
        return;
    }
    emit failed(QStringLiteral("DVR recording failed (FFmpeg exit code %1): %2").arg(exitCode).arg(detail));
}

void DvrRecorder::onWatchdog()
{
    if (m_finished || m_stopping) {
        return;
    }
    fail(m_started ? QStringLiteral("DVR recording stalled: no new segment was written in time.")
                   : QStringLiteral("DVR recording did not produce a playable segment in time."));
}

void DvrRecorder::fail(const QString& message)
{
    if (m_finished || m_stopping) {
        return;
    }
    m_finished = true;
    m_pollTimer->stop();
    m_watchdog->stop();
    if (!m_jobId.isEmpty()) {
        m_runner.cancel(m_jobId);
    }
    emit failed(message);
}

void DvrRecorder::armWatchdog(int milliseconds)
{
    m_watchdog->start(milliseconds);
}

DvrRecorderFactory::DvrRecorderFactory(ProcessRunner& runner, QString ffmpegPath, QString cookiesFile)
    : DvrRecorderFactory(runner, [path = std::move(ffmpegPath)]() { return path; }, std::move(cookiesFile))
{
}

DvrRecorderFactory::DvrRecorderFactory(ProcessRunner& runner,
                                       std::function<QString()> ffmpegPathProvider,
                                       QString cookiesFile)
    : m_runner(runner)
    , m_ffmpegPath(std::move(ffmpegPathProvider))
    , m_cookiesFile(std::move(cookiesFile))
{
}

IDvrRecorder* DvrRecorderFactory::create(QObject* parent)
{
    return new DvrRecorder(m_runner, m_ffmpegPath, m_cookiesFile, parent);
}
