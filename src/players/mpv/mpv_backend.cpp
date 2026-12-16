#include "players/mpv/mpv_backend.h"

#include <QDebug>
#include <QFileInfo>
#include <QMetaObject>
#include <QStringList>

#include <utility>
#include <vector>

namespace {

QString errorText(int code)
{
    const char* text = mpv_error_string(code);
    return text ? QString::fromUtf8(text) : QStringLiteral("Unknown mpv error %1").arg(code);
}

} // namespace

MpvBackend::MpvBackend(QString ytdlpPath, QString cookiesFile, QObject* parent)
    : IPlayerBackend(parent)
    , m_ytdlpPath(std::move(ytdlpPath))
    , m_cookiesFile(std::move(cookiesFile))
{
    m_mpv = mpv_create();
    if (!m_mpv) {
        qCritical("Could not create an mpv instance.");
        return;
    }

    mpv_set_option_string(m_mpv, "vo", "libmpv");
    mpv_set_option_string(m_mpv, "idle", "yes");
    mpv_set_option_string(m_mpv, "keep-open", "no");
    mpv_set_option_string(m_mpv, "force-window", "no");
    mpv_set_option_string(m_mpv, "terminal", "no");
    mpv_set_option_string(m_mpv, "osc", "no");
    mpv_set_option_string(m_mpv, "input-default-bindings", "no");
    mpv_set_option_string(m_mpv, "input-vo-keyboard", "no");
    mpv_set_option_string(m_mpv, "hwdec", "auto-safe");
    mpv_set_option_string(m_mpv, "msg-level", "all=warn");
    mpv_set_option_string(m_mpv, "audio-client-name", "Stream Viewer");
    mpv_set_option_string(m_mpv, "volume", "100");

    if (!m_ytdlpPath.isEmpty() && QFileInfo::exists(m_ytdlpPath)) {
        mpv_set_option_string(m_mpv, "ytdl", "yes");
        const QString scriptOptions = QStringLiteral("ytdl_hook-ytdl_path=%1").arg(m_ytdlpPath);
        const QByteArray scriptOptionsUtf8 = scriptOptions.toUtf8();
        mpv_set_option_string(m_mpv, "script-opts", scriptOptionsUtf8.constData());
    } else {
        mpv_set_option_string(m_mpv, "ytdl", "no");
    }

    if (!m_cookiesFile.isEmpty() && QFileInfo::exists(m_cookiesFile)) {
        const QString rawOptions = QStringLiteral("cookies=%1").arg(m_cookiesFile);
        const QByteArray rawOptionsUtf8 = rawOptions.toUtf8();
        mpv_set_option_string(m_mpv, "ytdl-raw-options", rawOptionsUtf8.constData());
    }

    const int result = mpv_initialize(m_mpv);
    if (result < 0) {
        qCritical("mpv_initialize failed: %s", qPrintable(errorText(result)));
        mpv_terminate_destroy(m_mpv);
        m_mpv = nullptr;
        return;
    }

    mpv_set_property_string(m_mpv, "pause", "yes");
    mpv_observe_property(m_mpv, 0, "time-pos", MPV_FORMAT_DOUBLE);
    m_thread = std::thread(&MpvBackend::threadLoop, this);
}

MpvBackend::~MpvBackend()
{
    release();
}

void MpvBackend::load(const QString& url, bool useYtdl, const QString& formatSelector)
{
    loadInternal(url, useYtdl, formatSelector, -1.0);
}

void MpvBackend::loadFromRecording(const QString& url, double startSeconds)
{
    loadInternal(url, false, QString(), startSeconds);
}

void MpvBackend::loadInternal(const QString& url, bool useYtdl, const QString& formatSelector,
                              double startSeconds)
{
    if (!m_mpv) {
        postError(QStringLiteral("The mpv instance is not available."));
        return;
    }

    setPropertyString("ytdl", useYtdl ? QStringLiteral("yes") : QStringLiteral("no"));
    if (useYtdl) {
        setPropertyString("ytdl-format", formatSelector.isEmpty()
                                              ? QStringLiteral("bv*+ba/b")
                                              : formatSelector);
    }

    m_loadingFile = true;
    m_position = -1.0;
    setPropertyString("pause", QStringLiteral("no"));
    setPropertyString("start", startSeconds > 0.0 ? QString::number(startSeconds, 'f', 3)
                                                  : QStringLiteral("none"));

    QByteArray urlBytes = url.toUtf8();
    QByteArray commandName = QByteArrayLiteral("loadfile");
    QByteArray replace = QByteArrayLiteral("replace");
    const char* arguments[] = {commandName.constData(), urlBytes.constData(), replace.constData(), nullptr};
    const int result = mpv_command(m_mpv, arguments);
    if (result < 0) {
        m_loadingFile = false;
        postError(QStringLiteral("Could not load the stream: %1").arg(errorText(result)));
        postState(PlaybackState::Error);
    }
}

void MpvBackend::seek(double seconds)
{
    if (!m_mpv || seconds < 0.0) {
        return;
    }
    const QByteArray target = QString::number(seconds, 'f', 3).toUtf8();
    const QByteArray commandName = QByteArrayLiteral("seek");
    const QByteArray flags = QByteArrayLiteral("absolute+exact");
    const char* arguments[] = {commandName.constData(), target.constData(), flags.constData(), nullptr};
    const int result = mpv_command(m_mpv, arguments);
    if (result < 0) {
        qWarning("mpv: could not seek: %s", qPrintable(errorText(result)));
    }
}

double MpvBackend::position() const
{
    return m_position.load();
}

void MpvBackend::play()
{
    if (!m_mpv) {
        return;
    }
    setPropertyString("pause", QStringLiteral("no"));
    postState(PlaybackState::Playing);
}

void MpvBackend::pause()
{
    if (!m_mpv) {
        return;
    }
    setPropertyString("pause", QStringLiteral("yes"));
    postState(PlaybackState::Paused);
}

void MpvBackend::stop()
{
    if (!m_mpv) {
        return;
    }

    // End the file instead of pausing it; play() reloads the stream.
    m_loadingFile = false;
    QByteArray commandName = QByteArrayLiteral("stop");
    const char* arguments[] = {commandName.constData(), nullptr};
    const int result = mpv_command(m_mpv, arguments);
    if (result < 0) {
        postError(QStringLiteral("Could not stop playback: %1").arg(errorText(result)));
        return;
    }
    postState(PlaybackState::Stopped);
}

void MpvBackend::setVolume(int volume)
{
    m_volume = qBound(0, volume, 150);
    if (m_mpv) {
        setProperty("volume", m_volume.load());
    }
}

void MpvBackend::setMute(bool muted)
{
    m_muted = muted;
    if (m_mpv) {
        setPropertyString("mute", muted ? QStringLiteral("yes") : QStringLiteral("no"));
    }
}

int MpvBackend::volume() const
{
    return m_volume.load();
}

bool MpvBackend::muted() const
{
    return m_muted.load();
}

void MpvBackend::release()
{
    if (m_released.exchange(true)) {
        return;
    }

    m_stopping = true;
    if (m_mpv) {
        mpv_wakeup(m_mpv);
    }
    if (m_thread.joinable()) {
        m_thread.join();
    }
    if (m_mpv) {
        mpv_terminate_destroy(m_mpv);
        m_mpv = nullptr;
    }
}

void MpvBackend::threadLoop()
{
    while (!m_stopping.load() && m_mpv) {
        mpv_event* event = mpv_wait_event(m_mpv, 0.25);
        if (!event || event->event_id == MPV_EVENT_NONE) {
            continue;
        }
        handleEvent(event);
    }
}

void MpvBackend::handleEvent(mpv_event* event)
{
    if (!event) {
        return;
    }

    switch (event->event_id) {
    case MPV_EVENT_START_FILE:
        postState(PlaybackState::Starting);
        break;

    case MPV_EVENT_FILE_LOADED:
        m_loadingFile = false;
        postState(getFlag("pause") ? PlaybackState::Paused : PlaybackState::Playing);
        break;

    case MPV_EVENT_PROPERTY_CHANGE: {
        auto* property = static_cast<mpv_event_property*>(event->data);
        if (property && property->name) {
            const QString name = QString::fromUtf8(property->name);
            if (name == QStringLiteral("pause")) {
                if (!m_loadingFile.load()) {
                    postState(getFlag("pause") ? PlaybackState::Paused : PlaybackState::Playing);
                }
            } else if (name == QStringLiteral("time-pos")) {
                if (property->data && property->format == MPV_FORMAT_DOUBLE) {
                    m_position = *static_cast<double*>(property->data);
                } else {
                    m_position = -1.0;
                }
            }
        }
        break;
    }

    case MPV_EVENT_END_FILE: {
        auto* end = static_cast<mpv_event_end_file*>(event->data);
        if (!end) {
            break;
        }
        if (end->reason == MPV_END_FILE_REASON_STOP) {
            break;
        }
        if (m_loadingFile.load() && end->error >= 0) {
            // Replacing the stream produces a non-error end-file event for the
            // old file; the new load reports its own result.
            break;
        }
        if (end->error < 0) {
            postError(QStringLiteral("Playback stopped: %1").arg(errorText(end->error)));
            postState(PlaybackState::Error);
        } else {
            postState(PlaybackState::Stopped);
        }
        break;
    }

    case MPV_EVENT_SHUTDOWN:
        m_stopping = true;
        break;

    default:
        break;
    }
}

void MpvBackend::postState(PlaybackState state)
{
    QMetaObject::invokeMethod(this, [this, state]() { emit stateChanged(state); }, Qt::QueuedConnection);
}

void MpvBackend::postError(const QString& message)
{
    const QString copy = message;
    QMetaObject::invokeMethod(this, [this, copy]() { emit errorOccurred(copy); }, Qt::QueuedConnection);
}

void MpvBackend::setPropertyString(const char* name, const QString& value)
{
    if (!m_mpv) {
        return;
    }
    const QByteArray data = value.toUtf8();
    const int result = mpv_set_property_string(m_mpv, name, data.constData());
    if (result < 0) {
        qWarning("mpv: could not set %s: %s", name, qPrintable(errorText(result)));
    }
}

bool MpvBackend::setProperty(const char* name, double value)
{
    if (!m_mpv) {
        return false;
    }
    const int result = mpv_set_property(m_mpv, name, MPV_FORMAT_DOUBLE, &value);
    return result >= 0;
}

bool MpvBackend::getFlag(const char* name) const
{
    if (!m_mpv) {
        return false;
    }
    int value = 0;
    if (mpv_get_property(m_mpv, name, MPV_FORMAT_FLAG, &value) < 0) {
        return false;
    }
    return value != 0;
}
