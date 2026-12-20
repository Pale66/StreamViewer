#pragma once

#include "core/channel/channel.h"
#include "core/platform/status_source.h"

#include <QDateTime>
#include <QHash>
#include <QObject>
#include <QString>

#include <functional>

class PlatformRegistry;
class ProcessRunner;
struct ProcessResult;
class QNetworkAccessManager;
class QNetworkReply;
class QTimer;

// Parses status probe output. The expected last line is
// "is_live|release_timestamp|timestamp"; a bare "True"/"False" line from an
// older probe format is still accepted.
StatusProbeResult parseStatusProbeOutput(const QString& output);

// Periodic online-status probing, staggered across channels, with exponential
// backoff on repeated probe failures.
//
// Each channel first asks its adapter's IStatusSource for an HTTP lookup. When
// the platform has no source, the request fails, or the response cannot be
// interpreted, the same probe falls back to yt-dlp.
class StatusService : public QObject
{
    Q_OBJECT

public:
    StatusService(ProcessRunner& runner, const PlatformRegistry& registry, QNetworkAccessManager& network,
                  QString ytdlpPath, QString cookiesFile, QObject* parent = nullptr);
    StatusService(ProcessRunner& runner, const PlatformRegistry& registry, QNetworkAccessManager& network,
                  std::function<QString()> ytdlpPathProvider, QString cookiesFile, QObject* parent = nullptr);
    ~StatusService() override;

    void setChannels(const QList<Channel>& channels, int intervalSeconds);
    void recheckAll();
    void start();
    void stop();

signals:
    void statusUpdated(qint64 channelId, bool online, const QDateTime& startedAt,
                       const QDateTime& checkedAt);
    void probeFailed(qint64 channelId, const QString& message);

private:
    struct Entry {
        qint64 channelId = 0;
        QString platformId;
        QString platformChannelId;
        QString probeUrl;
        QList<StatusLookupRequest> lookupRequests;
        int lookupIndex = 0;
        QDateTime nextDue;
        int failures = 0;
        QString jobId;
        QNetworkReply* reply = nullptr;
        bool inFlight = false;
    };

    void tick();
    void startProbe(Entry& entry);
    void startHttpLookup(Entry& entry);
    void handleHttpFinished(Entry& entry, QNetworkReply* reply);
    void startYtDlpProbe(Entry& entry);
    void onFinished(const QString& jobId, const ProcessResult& result);
    void cancelProbe(Entry& entry);
    Entry* entryForJob(const QString& jobId);
    Entry* entryForReply(QNetworkReply* reply);

    ProcessRunner& m_runner;
    const PlatformRegistry& m_registry;
    QNetworkAccessManager& m_network;
    std::function<QString()> m_ytdlpPath;
    QString m_cookiesFile;
    QHash<qint64, Entry> m_entries;
    int m_intervalSeconds = 60;
    QTimer* m_timer = nullptr;
    bool m_running = false;
};
