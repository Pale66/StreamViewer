#pragma once

#include "core/channel/channel.h"
#include "core/dvr/dvr_types.h"
#include "core/player/iplayer_backend.h"
#include "core/player/playback_state.h"
#include "core/player/stream_info.h"

#include <QString>

#include <memory>

class DvrBuffer;
class IDvrRecorder;

// DVR state exposed to the pane. Positions are seconds on the recording's
// session timeline, starting at zero when the first segment is written.
struct DvrPlaybackState
{
    DvrMode mode = DvrMode::Off;
    DvrSource source = DvrSource::None;
    bool available = false;
    bool recording = false;
    bool behindLive = false;
    double rangeStart = 0.0;
    double rangeEnd = 0.0;
    double position = 0.0;
    QString notice;
};

// One multi-view player session. The session id is independent from the
// channel id, so the same channel can later be opened in several sessions.
struct PlayerSession
{
    PlayerSession();
    ~PlayerSession();

    PlayerSession(const PlayerSession&) = delete;
    PlayerSession& operator=(const PlayerSession&) = delete;

    QString id;
    int number = 0;
    Channel channel;
    PlaybackState state = PlaybackState::Idle;
    QString qualityId = QStringLiteral("best");
    StreamInfo stream;
    QString error;
    int volume = 100;
    bool muted = false;
    QString pendingRequestId;
    std::unique_ptr<IPlayerBackend> backend;

    DvrPlaybackState dvr;
    std::unique_ptr<IDvrRecorder> recorder;
    std::unique_ptr<DvrBuffer> buffer;
    // Recording-timeline position that corresponds to backend position zero
    // for the buffer source currently loaded.
    double bufferBase = 0.0;
    // Set while direct playback is paused in separate mode: Play resumes from
    // this recorded position instead of the paused direct connection.
    double pendingResumePosition = -1.0;
    int dvrAttempt = 0;

    bool isPlaying() const { return state == PlaybackState::Playing; }
};
