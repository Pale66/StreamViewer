#include "core/player/live_time.h"

#include <QTimeZone>

namespace live_time {

QDateTime fromEpochSeconds(qint64 seconds)
{
    if (seconds <= 0) {
        return QDateTime();
    }
    return QDateTime::fromSecsSinceEpoch(seconds, QTimeZone::UTC);
}

bool isDisplayable(const QDateTime& startedAt, const QDateTime& now)
{
    return startedAt.isValid() && now.isValid() && startedAt <= now;
}

QString formatUptime(const QDateTime& startedAt, const QDateTime& now, bool withSeconds)
{
    if (!isDisplayable(startedAt, now)) {
        return QString();
    }

    const qint64 totalSeconds = startedAt.secsTo(now);
    const qint64 hours = totalSeconds / 3600;
    const qint64 minutes = (totalSeconds % 3600) / 60;

    if (withSeconds) {
        return QStringLiteral("%1:%2:%3")
            .arg(hours)
            .arg(minutes, 2, 10, QLatin1Char('0'))
            .arg(totalSeconds % 60, 2, 10, QLatin1Char('0'));
    }

    if (hours > 0) {
        return QStringLiteral("%1h %2m").arg(hours).arg(minutes);
    }
    if (minutes > 0) {
        return QStringLiteral("%1m").arg(minutes);
    }
    return QString();
}

} // namespace live_time
