#include "core/layout/pane_drag.h"

namespace {

bool isValidPaneId(const QString& paneId)
{
    if (paneId.isEmpty()) {
        return false;
    }
    for (const QChar character : paneId) {
        const char16_t code = character.unicode();
        if (code < 0x20 || code == 0x7f) {
            return false;
        }
    }
    return true;
}

} // namespace

namespace pane_drag {

QByteArray encodePaneId(const QString& paneId)
{
    if (!isValidPaneId(paneId)) {
        return {};
    }
    return paneId.toUtf8();
}

bool decodePaneId(const QByteArray& payload, QString* paneId)
{
    if (payload.isEmpty()) {
        return false;
    }

    const QString decoded = QString::fromUtf8(payload);
    // Invalid UTF-8 is replaced during decoding, so require an exact round trip.
    if (!isValidPaneId(decoded) || decoded.toUtf8() != payload) {
        return false;
    }
    if (paneId) {
        *paneId = decoded;
    }
    return true;
}

} // namespace pane_drag
