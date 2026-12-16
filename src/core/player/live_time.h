#pragma once

#include <QDateTime>
#include <QString>

// Helpers for the elapsed time of the current live broadcast.
//
// Platforms report the start of the broadcast as a fixed timestamp, so the
// current duration is always derived locally instead of polling for a value.
namespace live_time {

// Converts an epoch-seconds value from yt-dlp into a UTC timestamp. Returns an
// invalid value for zero and negative input, which is what yt-dlp reports for
// fields that the extractor did not fill in.
QDateTime fromEpochSeconds(qint64 seconds);

// True when the timestamp can be shown as an elapsed live duration.
bool isDisplayable(const QDateTime& startedAt, const QDateTime& now);

// Formats the elapsed live time as `H:MM:SS` when `withSeconds` is set and as
// the coarsest useful pair (`2h 13m`, `13m`) otherwise. Returns an empty string
// when the start time is unknown, in the future, or under a minute in the
// coarser format.
QString formatUptime(const QDateTime& startedAt, const QDateTime& now, bool withSeconds);

} // namespace live_time
