#include "core/chat/chat_drag.h"

namespace new_chat_drag {

namespace {

constexpr char kPayload[] = "new-chat";

} // namespace

QByteArray encodeNewChat()
{
    return QByteArray(kPayload);
}

bool decodeNewChat(const QByteArray& payload)
{
    return payload == QByteArray(kPayload);
}

} // namespace new_chat_drag
