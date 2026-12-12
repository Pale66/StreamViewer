#pragma once

#include <QString>

// Explicit, testable pane state transitions.
enum class PlaybackState {
    Idle,
    Resolving,
    Starting,
    Playing,
    Paused,
    Stopped,
    Error,
    Unavailable,
};

QString playbackStateName(PlaybackState state);

bool isPlaybackActive(PlaybackState state);
bool isPlaybackTransitional(PlaybackState state);
