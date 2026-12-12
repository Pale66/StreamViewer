#pragma once

#include "core/channel/channel.h"

#include <QDateTime>
#include <QHash>
#include <QObject>
#include <QString>

class ProcessRunner;
struct ProcessResult;
class QTimer;

// Periodic online-status probing through yt-dlp, staggered across channels,
// with exponential backoff on repeated probe failures.
class StatusService : public QObject
{
    Q_OBJECT

public:
    StatusService(ProcessRunner& runner, QString ytdlpPath, QString cookiesFile, QObject* parent = nullptr);
    ~StatusService() override;

    void setChannels(const QList<Channel>& channels, int intervalSeconds);
    void start();
    void stop();

signals:
    void statusUpdated(qint64 channelId, bool online, const QDateTime& checkedAt);
    void probeFailed(qint64 channelId, const QString& message);

private:
    struct Entry {
        qint64 channelId = 0;
        QString probeUrl;
        QDateTime nextDue;
        int failures = 0;
        QString jobId;
        bool inFlight = false;
    };

    void tick();
    void startProbe(Entry& entry);
    void onFinished(const QString& jobId, const ProcessResult& result);
    Entry* entryForJob(const QString& jobId);

    ProcessRunner& m_runner;
    QString m_ytdlpPath;
    QString m_cookiesFile;
    QHash<qint64, Entry> m_entries;
    int m_intervalSeconds = 60;
    QTimer* m_timer = nullptr;
    bool m_running = false;
};
