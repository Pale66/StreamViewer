#pragma once

#include "core/channel/channel.h"

#include <QDateTime>
#include <QHash>
#include <QImage>
#include <QObject>
#include <QSet>
#include <QString>

#include <functional>

class ProcessRunner;
class PlatformRegistry;
class QNetworkAccessManager;
class QNetworkReply;
struct ProcessResult;

// True when the given successful online status check should request a preview.
// Check numbers start at 1 for the current online period. A channel with no
// preview is retried on every successful online check; otherwise a preview is
// requested on each Nth check.
bool previewDueAfterStatusCheck(int onlineCheckNumber, int everyNStatusChecks, bool hasPreview);

// The URL yt-dlp resolves for a preview: the status probe URL when present
// (for example a YouTube /live page), otherwise the canonical channel URL.
QString previewResolutionUrl(const Channel& channel);

// Two-stage preview pipeline:
//   1. resolve a preview source (platform thumbnail URL, or a stream URL
//      resolved through yt-dlp and cached with a TTL);
//   2. capture an image (HTTP download, or a single FFmpeg frame).
//
// Captures are triggered by successful online status checks rather than by a
// timer. Previews are isolated from playback: no libmpv instance is created, at
// most one job per channel runs at a time, and the concurrency limit applies to
// the whole service.
class PreviewService : public QObject
{
    Q_OBJECT

public:
    PreviewService(ProcessRunner& runner, const PlatformRegistry& registry, QNetworkAccessManager& network,
                   QString ytdlpPath, QString ffmpegPath, QString cookiesFile, QObject* parent = nullptr);
    PreviewService(ProcessRunner& runner, const PlatformRegistry& registry, QNetworkAccessManager& network,
                   std::function<QString()> ytdlpPathProvider, std::function<QString()> ffmpegPathProvider,
                   QString cookiesFile, QObject* parent = nullptr);
    ~PreviewService() override;

    void setChannels(const QList<Channel>& channels);
    void setActive(bool active);
    void recordStatusCheck(qint64 channelId, bool online);
    void setEveryNStatusChecks(int checks);
    void setConcurrency(int concurrency);
    void setResolveTtlMinutes(int minutes);
    // Per-platform killswitch. Disabling a platform cancels its in-flight
    // preview work and suppresses any further resolve or capture requests.
    void setPlatformEnabled(const QString& platformId, bool enabled);
    bool platformEnabled(const QString& platformId) const;

signals:
    // Emitted for a successful capture. The browser keeps the last good image
    // when a later capture fails.
    void previewReady(qint64 channelId, const QImage& image);

    // Emitted when there is no cached image for the channel, including when an
    // old preview is discarded because the channel went offline.
    void previewUnavailable(qint64 channelId);

private:
    enum class Stage {
        Idle,
        Resolving,
        CapturingNetwork,
        CapturingFfmpeg,
    };

    struct Entry {
        Channel channel;
        QImage lastGood;
        QString imageUrl;
        QString streamUrl;
        QDateTime streamResolvedAt;
        QDateTime thumbnailRetryAt;
        Stage stage = Stage::Idle;
        QString jobId;
        QNetworkReply* reply = nullptr;
        int onlineChecks = 0;
        bool pending = false;
        bool retryOnNextStatusCheck = false;
    };

    void pump();
    void startForEntry(Entry& entry);
    void startResolve(Entry& entry);
    void startThumbnail(Entry& entry);
    void startFrameCapture(Entry& entry);
    void cancelEntry(Entry& entry);
    void finishEntry(Entry& entry, const QImage& image);
    void failEntry(Entry& entry);
    Entry* entryForJob(const QString& jobId);
    Entry* entryForReply(QNetworkReply* reply);
    int runningCount() const;

    ProcessRunner& m_runner;
    const PlatformRegistry& m_registry;
    QNetworkAccessManager& m_network;
    std::function<QString()> m_ytdlpPath;
    std::function<QString()> m_ffmpegPath;
    QString m_cookiesFile;
    QHash<qint64, Entry> m_entries;
    bool m_active = false;
    int m_everyNStatusChecks = 5;
    int m_concurrency = 3;
    int m_resolveTtlMinutes = 3;
    QSet<QString> m_disabledPlatforms;
};
