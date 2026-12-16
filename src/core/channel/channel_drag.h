#pragma once

#include <QByteArray>
#include <QString>
#include <QtGlobal>

// MIME payload used when dragging a channel from the browser onto a player.
namespace channel_drag {

inline const QString kMimeType = QStringLiteral("application/x-streamviewer-channel-id");

QByteArray encodeChannelId(qint64 channelId);
bool decodeChannelId(const QByteArray& payload, qint64* channelId);

} // namespace channel_drag
