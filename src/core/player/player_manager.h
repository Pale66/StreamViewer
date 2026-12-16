#pragma once

#include "core/channel/channel.h"
#include "core/dvr/i_dvr_recorder.h"
#include "core/player/iplayer_backend.h"
#include "core/player/player_session.h"
#include "core/player/stream_info.h"

#include <QMap>
#include <QObject>
#include <QString>
#include <QStringList>

class DvrBuffer;
class IStreamExtractor;
class Config;
class QTimer;

struct OpenSessionResult
{
    QString sessionId;
    bool created = false;
};

// Owns active playback sessions and their lifecycle. Independent of any view:
// switching pages must never stop, pause, mute, or recreate a session. It also
// owns each session's DVR recorder, buffer, and playback-source policy.
class PlayerManager : public QObject
{
    Q_OBJECT

public:
    PlayerManager(IPlayerBackendFactory& backendFactory, IStreamExtractor& extractor, const Config& config,
                  IDvrRecorderFactory* dvrRecorderFactory = nullptr, QObject* parent = nullptr);
    ~PlayerManager() override;

    OpenSessionResult openChannel(const Channel& channel);

    // Disconnect: destroys the backend, removes the session and releases its
    // resources. No other session is affected.
    void closeSession(const QString& sessionId);

    // Pause: keeps the stream loaded and resumes instantly. In separate DVR
    // mode, pausing direct playback remembers a recorded resume position.
    void pause(const QString& sessionId);

    // Stop: ends the current playback completely while keeping the session and
    // pane, and discards its DVR buffer. Play afterwards reloads the stream.
    void stop(const QString& sessionId);

    // Play/resume. Reloads after a stop and re-extracts when the resolved URL
    // is stale.
    void play(const QString& sessionId);

    // Restart: ends the current playback and resolves a fresh stream URL.
    void restart(const QString& sessionId);

    void setQuality(const QString& sessionId, const QString& qualityId);
    void setVolume(const QString& sessionId, int volume);
    void setMute(const QString& sessionId, bool muted);
    void retry(const QString& sessionId);

    // Seek within the session's recorded timeline.
    void seekDvr(const QString& sessionId, double seconds);
    // In buffer mode, seek to the recorded live edge. In separate mode, switch
    // back from the recording to direct live playback.
    void goLive(const QString& sessionId);

    void activate(const QString& sessionId);

    const PlayerSession* session(const QString& sessionId) const;
    QStringList sessionIds() const;
    QString sessionForChannel(const QString& platformId, const QString& platformChannelId) const;
    IPlayerBackend* backend(const QString& sessionId) const;

    int sessionCount() const { return m_sessions.size(); }

signals:
    void sessionCreated(const QString& sessionId);
    void sessionRemoved(const QString& sessionId);
    void sessionStateChanged(const QString& sessionId);
    void sessionStreamChanged(const QString& sessionId);
    void sessionDvrChanged(const QString& sessionId);
    void sessionError(const QString& sessionId, const QString& message);
    void sessionActivated(const QString& sessionId);

private slots:
    void onExtractionCompleted(const QString& requestId, const Channel& channel, const StreamInfo& stream);
    void onExtractionFailed(const QString& requestId, const Channel& channel, const QString& message);
    void onDvrTimer();

private:
    PlayerSession* findSession(const QString& sessionId);
    const PlayerSession* findSession(const QString& sessionId) const;
    PlayerSession* sessionForRequest(const QString& requestId);
    void connectBackend(PlayerSession& session);
    void beginExtraction(PlayerSession& session, const QString& qualityId);
    void startPlayback(PlayerSession& session);
    bool isStreamStale(const StreamInfo& stream) const;
    void setState(PlayerSession& session, PlaybackState state);
    void setError(PlayerSession& session, const QString& message);

    void loadDirect(PlayerSession& session);
    void startDvrAttempt(PlayerSession& session);
    void stopDvr(PlayerSession& session);
    void onDvrSegment(PlayerSession& session, qint64 sequence, double duration, const QString& fileName,
                      qint64 bytes);
    void onDvrFailed(PlayerSession& session, const QString& message);
    void onDvrEnded(PlayerSession& session, const QString& message);
    void loadBufferSource(PlayerSession& session, double targetSeconds);
    void syncPinnedPosition(PlayerSession& session);
    void refreshDvrState(PlayerSession& session);
    void trimTimeWindow(PlayerSession& session);
    void enforceDiskLimit();
    void stopRecordingForLimit(PlayerSession& session, const QString& message);
    void emitDvrChanged(PlayerSession& session);
    void sweepStaleBuffers();

    IPlayerBackendFactory& m_backendFactory;
    IStreamExtractor& m_extractor;
    const Config& m_config;
    IDvrRecorderFactory* m_dvrRecorderFactory = nullptr;
    QMap<QString, std::shared_ptr<PlayerSession>> m_sessions;
    int m_nextSessionNumber = 1;
    QString m_dvrRoot;
    QTimer* m_dvrTimer = nullptr;
};
