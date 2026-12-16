#pragma once

#include "core/player/stream_info.h"

#include <QObject>
#include <QString>

// One recording attempt for one playback session. Implementations write media
// segments and report each completed segment; the caller owns the buffer and
// playback policy. Exactly one of failed() or ended() is emitted for a
// non-cancelled attempt, unless stop() was requested.
class IDvrRecorder : public QObject
{
    Q_OBJECT

public:
    explicit IDvrRecorder(QObject* parent = nullptr)
        : QObject(parent)
    {
    }

    ~IDvrRecorder() override = default;

    virtual void start(const QString& directory, const QList<MediaInput>& inputs) = 0;
    virtual void stop() = 0;

signals:
    void segmentReady(qint64 sequence, double duration, const QString& fileName, qint64 bytes);
    void failed(const QString& message);
    void ended(const QString& message);
};

class IDvrRecorderFactory
{
public:
    virtual ~IDvrRecorderFactory() = default;
    virtual IDvrRecorder* create(QObject* parent) = 0;
};
