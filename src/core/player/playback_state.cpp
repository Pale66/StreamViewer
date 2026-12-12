#include "core/player/playback_state.h"

QString playbackStateName(PlaybackState state)
{
    switch (state) {
    case PlaybackState::Idle:
        return QStringLiteral("Idle");
    case PlaybackState::Resolving:
        return QStringLiteral("Resolving");
    case PlaybackState::Starting:
        return QStringLiteral("Starting");
    case PlaybackState::Playing:
        return QStringLiteral("Playing");
    case PlaybackState::Paused:
        return QStringLiteral("Paused");
    case PlaybackState::Stopped:
        return QStringLiteral("Stopped");
    case PlaybackState::Error:
        return QStringLiteral("Error");
    case PlaybackState::Unavailable:
        return QStringLiteral("Unavailable");
    }
    return QStringLiteral("Unknown");
}

bool isPlaybackActive(PlaybackState state)
{
    return state == PlaybackState::Playing || state == PlaybackState::Paused
        || state == PlaybackState::Starting;
}

bool isPlaybackTransitional(PlaybackState state)
{
    return state == PlaybackState::Resolving || state == PlaybackState::Starting;
}
