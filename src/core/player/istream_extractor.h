#pragma once

#include "core/channel/channel.h"
#include "core/player/stream_info.h"

#include <QObject>
#include <QString>

// Asynchronous stream extraction. Implementations run yt-dlp off the GUI
// thread and report exactly once per request id.
class IStreamExtractor : public QObject
{
    Q_OBJECT

public:
    explicit IStreamExtractor(QObject* parent = nullptr)
        : QObject(parent)
    {
    }

    ~IStreamExtractor() override = default;

    virtual void extract(const Channel& channel, const QString& qualityId, const QString& requestId) = 0;
    virtual void cancel(const QString& requestId) = 0;

signals:
    void completed(const QString& requestId, const Channel& channel, const StreamInfo& stream);
    void failed(const QString& requestId, const Channel& channel, const QString& message);
};
