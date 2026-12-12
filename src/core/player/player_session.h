#pragma once

#include "core/channel/channel.h"
#include "core/player/iplayer_backend.h"
#include "core/player/playback_state.h"
#include "core/player/stream_info.h"

#include <QString>

#include <memory>

// One multi-view player session. The session id is independent from the
// channel id, so the same channel can later be opened in several sessions.
struct PlayerSession
{
    QString id;
    int number = 0;
    Channel channel;
    PlaybackState state = PlaybackState::Idle;
    QString qualityId = QStringLiteral("best");
    StreamInfo stream;
    QString error;
    int volume = 100;
    bool muted = false;
    bool stopRequested = false;
    QString pendingRequestId;
    std::unique_ptr<IPlayerBackend> backend;

    bool isPlaying() const { return state == PlaybackState::Playing; }
};
