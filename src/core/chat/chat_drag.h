#pragma once

#include <QByteArray>
#include <QString>

// MIME payload for dragging the sidebar's New chat button onto a pane to
// create an independent chat tile on the nearest side.
namespace new_chat_drag {

inline const QString kMimeType = QStringLiteral("application/x-streamviewer-new-chat");

QByteArray encodeNewChat();
bool decodeNewChat(const QByteArray& payload);

} // namespace new_chat_drag
