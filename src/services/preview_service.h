#pragma once

#include "core/channel/channel.h"

#include <QDateTime>
#include <QHash>
#include <QImage>
#include <QObject>
#include <QString>

class ProcessRunner;
class PlatformRegistry;
class QNetworkAccessManager;
class QNetworkReply;
class QTimer;
struct ProcessResult;

// Two-stage preview pipeline:
//   1. resolve a preview source (platform thumbnail URL, or a stream URL
//      resolved through yt-dlp and cached with a TTL);
//   2. capture an image (HTTP download, or a single FFmpeg frame).
//
// Previews are isolated from playback: no libmpv instance is created, at most
// one job per channel runs at a time, and the concurrency limit applies to the
// whole service.
class PreviewService : public QObject
{
    Q_OBJECT

public:
    PreviewService(ProcessRunner& runner, const PlatformRegistry& registry, QNetworkAccessManager& network,
                   QString ytdlpPath, QString ffmpegPath, QString cookiesFile, QObject* parent = nullptr);
    ~PreviewService() override;

    void setChannels(const QList<Channel>& channels);
    void setActive(bool active);
    void setIntervalMs(int intervalMs);
    void setConcurrency(int concurrency);
    void setResolveTtlMinutes(int minutes);

signals:
    // Emitted for a successful capture. The browser keeps the last good image
    // when a later capture fails.
    void previewReady(qint64 channelId, const QImage& image);

    // Emitted only when there is no cached image for the channel.
    void previewUnavailable(qint64 channelId);

    // Offline channels have no live frame, so the service looks up the
    // platform profile image instead. The UI falls back to a generated
    // placeholder when the avatar is unavailable.
    void avatarReady(qint64 channelId, const QImage& image);
    void avatarUnavailable(qint64 channelId);

private:
    enum class Stage {
        Idle,
        Resolving,
        CapturingNetwork,
        CapturingFfmpeg,
        ResolvingAvatar,
        CapturingAvatar,
    };

    struct Entry {
        Channel channel;
        QImage lastGood;
        QImage avatar;
        QString imageUrl;
        QString streamUrl;
        QDateTime streamResolvedAt;
        QDateTime nextDue;
        QDateTime thumbnailRetryAt;
        Stage stage = Stage::Idle;
        bool avatarUnsupported = false;
        QString jobId;
        QNetworkReply* reply = nullptr;
    };

    void tick();
    void startForEntry(Entry& entry);
    void startResolve(Entry& entry);
    void startThumbnail(Entry& entry);
    void startFrameCapture(Entry& entry);
    void startAvatarForEntry(Entry& entry);
    void startAvatarLookup(Entry& entry);
    void startAvatarDownload(Entry& entry);
    void failAvatar(Entry& entry);
    void cancelEntry(Entry& entry);
    void finishEntry(Entry& entry, const QImage& image);
    Entry* entryForJob(const QString& jobId);
    Entry* entryForReply(QNetworkReply* reply);
    int runningCount() const;

    ProcessRunner& m_runner;
    const PlatformRegistry& m_registry;
    QNetworkAccessManager& m_network;
    QString m_ytdlpPath;
    QString m_ffmpegPath;
    QString m_cookiesFile;
    QHash<qint64, Entry> m_entries;
    QTimer* m_timer = nullptr;
    bool m_active = false;
    int m_intervalMs = 5000;
    int m_concurrency = 3;
    int m_resolveTtlMinutes = 3;
    QDateTime m_startedAt;
};
