#pragma once

#include <QByteArray>
#include <QString>
#include <QtGlobal>

// MIME payload used when dragging an existing player pane onto another pane.
namespace session_drag {

inline const QString kMimeType = QStringLiteral("application/x-streamviewer-session-id");

QByteArray encodeSessionId(const QString& sessionId);
bool decodeSessionId(const QByteArray& payload, QString* sessionId);

} // namespace session_drag
