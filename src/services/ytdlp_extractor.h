#pragma once

#include "core/player/istream_extractor.h"

#include <QHash>
#include <QString>

#include <functional>

class ProcessRunner;
class PlatformRegistry;
struct ProcessResult;

// yt-dlp based stream extraction with quality enumeration.
class YtdlpExtractor final : public IStreamExtractor
{
    Q_OBJECT

public:
    YtdlpExtractor(ProcessRunner& runner, const PlatformRegistry& registry, QString ytdlpPath, QString cookiesFile,
                   QObject* parent = nullptr);
    YtdlpExtractor(ProcessRunner& runner, const PlatformRegistry& registry,
                   std::function<QString()> ytdlpPathProvider, QString cookiesFile,
                   QObject* parent = nullptr);

    void extract(const Channel& channel, const QString& qualityId, const QString& requestId) override;
    void cancel(const QString& requestId) override;

private:
    struct Request {
        QString requestId;
        Channel channel;
        QString qualityId;
        QString targetUrl;
        QString jobId;
    };

    void onProcessFinished(const QString& jobId, const ProcessResult& result);
    void deliverResult(const QString& requestId, StreamParseResult parsed);

    ProcessRunner& m_runner;
    const PlatformRegistry& m_registry;
    std::function<QString()> m_ytdlpPath;
    QString m_cookiesFile;
    QHash<QString, Request> m_requests; // by request id
    QHash<QString, QString> m_jobRequests; // job id -> request id
};
