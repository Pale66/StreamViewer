#pragma once

#include <QByteArray>
#include <QString>
#include <QtGlobal>

// MIME payload used when dragging an existing multi-view pane onto another
// pane. The payload is the opaque layout-tree leaf ID.
namespace pane_drag {

inline const QString kMimeType = QStringLiteral("application/x-streamviewer-pane-id");

QByteArray encodePaneId(const QString& paneId);
bool decodePaneId(const QByteArray& payload, QString* paneId);

} // namespace pane_drag
