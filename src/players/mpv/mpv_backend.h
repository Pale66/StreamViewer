#pragma once

#include "core/player/iplayer_backend.h"

#include <mpv/client.h>

#include <atomic>
#include <thread>

// libmpv playback backend. Rendering is handled separately by MpvRenderWidget
// through mpv_render_context; this class owns the mpv instance and its event
// loop only.
class MpvBackend final : public IPlayerBackend
{
    Q_OBJECT

public:
    explicit MpvBackend(QString ytdlpPath, QString cookiesFile, QObject* parent = nullptr);
    ~MpvBackend() override;

    void load(const QString& url, bool useYtdl, const QString& formatSelector) override;
    void loadFromRecording(const QString& url, double startSeconds) override;
    void seek(double seconds) override;
    double position() const override;
    void play() override;
    void pause() override;
    void stop() override;
    void setVolume(int volume) override;
    void setMute(bool muted) override;
    int volume() const override;
    bool muted() const override;
    void release() override;

    mpv_handle* handle() const { return m_mpv; }

private:
    void loadInternal(const QString& url, bool useYtdl, const QString& formatSelector, double startSeconds);
    void threadLoop();
    void handleEvent(mpv_event* event);
    void postState(PlaybackState state);
    void postError(const QString& message);
    void setPropertyString(const char* name, const QString& value);
    bool setProperty(const char* name, double value);
    bool getFlag(const char* name) const;

    mpv_handle* m_mpv = nullptr;
    std::thread m_thread;
    std::atomic<bool> m_stopping {false};
    std::atomic<bool> m_released {false};
    std::atomic<bool> m_loadingFile {false};
    std::atomic<int> m_volume {100};
    std::atomic<bool> m_muted {false};
    std::atomic<double> m_position {-1.0};
    QString m_ytdlpPath;
    QString m_cookiesFile;
};
