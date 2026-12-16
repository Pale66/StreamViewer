#include "core/player/session_drag.h"

namespace {

bool isValidSessionId(const QString& sessionId)
{
    if (sessionId.isEmpty()) {
        return false;
    }
    for (const QChar character : sessionId) {
        const char16_t code = character.unicode();
        if (code < 0x20 || code == 0x7f) {
            return false;
        }
    }
    return true;
}

} // namespace

namespace session_drag {

QByteArray encodeSessionId(const QString& sessionId)
{
    if (!isValidSessionId(sessionId)) {
        return {};
    }
    return sessionId.toUtf8();
}

bool decodeSessionId(const QByteArray& payload, QString* sessionId)
{
    if (payload.isEmpty()) {
        return false;
    }

    const QString decoded = QString::fromUtf8(payload);
    // Invalid UTF-8 is replaced during decoding, so require an exact round trip.
    if (!isValidSessionId(decoded) || decoded.toUtf8() != payload) {
        return false;
    }
    if (sessionId) {
        *sessionId = decoded;
    }
    return true;
}

} // namespace session_drag
