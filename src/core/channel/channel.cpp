#include "core/channel/channel.h"

#include <QString>

bool sameChannelIdentity(const Channel& first, const Channel& second)
{
    return first.platformId.compare(second.platformId, Qt::CaseInsensitive) == 0
        && first.platformChannelId == second.platformChannelId;
}

bool channelLessThan(const Channel& first, const Channel& second)
{
    if (first.online != second.online) {
        return first.online;
    }

    const int nameCompare = QString::compare(first.displayName, second.displayName, Qt::CaseInsensitive);
    if (nameCompare != 0) {
        return nameCompare < 0;
    }

    const int platformCompare = QString::compare(first.platformId, second.platformId, Qt::CaseInsensitive);
    if (platformCompare != 0) {
        return platformCompare < 0;
    }

    return QString::compare(first.platformChannelId, second.platformChannelId, Qt::CaseInsensitive) < 0;
}
