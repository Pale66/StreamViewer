#include "core/channel/channel_drag.h"

namespace channel_drag {

QByteArray encodeChannelId(qint64 channelId)
{
    if (channelId <= 0) {
        return {};
    }
    return QByteArray::number(channelId);
}

bool decodeChannelId(const QByteArray& payload, qint64* channelId)
{
    if (payload.isEmpty()) {
        return false;
    }

    bool ok = false;
    const qlonglong value = payload.toLongLong(&ok);
    if (!ok || value <= 0) {
        return false;
    }
    if (channelId) {
        *channelId = static_cast<qint64>(value);
    }
    return true;
}

} // namespace channel_drag
