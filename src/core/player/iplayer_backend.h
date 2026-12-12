#pragma once

#include "core/player/playback_state.h"

#include <QObject>
#include <QString>

// Abstract playback backend. The real implementation wraps libmpv; tests use a
// fake implementation so the player-manager lifecycle is exercised without a
// GPU or a real stream.
class IPlayerBackend : public QObject
{
    Q_OBJECT

public:
    explicit IPlayerBackend(QObject* parent = nullptr)
        : QObject(parent)
    {
    }

    ~IPlayerBackend() override = default;

    virtual void load(const QString& url, bool useYtdl, const QString& formatSelector) = 0;
    virtual void play() = 0;
    virtual void pause() = 0;
    virtual void stop() = 0;
    virtual void setVolume(int volume) = 0;
    virtual void setMute(bool muted) = 0;
    virtual int volume() const = 0;
    virtual bool muted() const = 0;
    virtual void release() = 0;

signals:
    void stateChanged(PlaybackState state);
    void errorOccurred(const QString& message);
};

class IPlayerBackendFactory
{
public:
    virtual ~IPlayerBackendFactory() = default;
    virtual IPlayerBackend* create(QObject* parent) = 0;
};
