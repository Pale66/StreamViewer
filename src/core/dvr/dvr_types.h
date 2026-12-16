#pragma once

#include <QString>

// User-selected DVR behavior for new playback sessions.
enum class DvrMode {
    Off,
    Buffer,
    Separate,
};

// Which source the session backend is currently playing.
enum class DvrSource {
    None,
    Direct,
    Buffer,
};

QString dvrModeToValue(DvrMode mode);
DvrMode dvrModeFromValue(const QString& value);
