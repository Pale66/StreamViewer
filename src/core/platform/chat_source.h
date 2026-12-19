#pragma once

#include <QString>
#include <QUrl>

// Describes where a platform exposes its own anonymous popout chat page.
//
// Chat tiles host that page in an embedded browser; the UI never builds or
// validates provider URLs itself. A null source means the platform has no chat
// tile support and its channels never appear in chat tabs.
class IChatSource
{
public:
    virtual ~IChatSource() = default;

    // Anonymous chat URL for the channel, or an invalid URL when the platform
    // cannot provide one for this identifier. resolvedPageUrl is the session's
    // resolved stream page when available; platforms whose chat is tied to a
    // specific broadcast (YouTube) use it to find the live video id.
    virtual QUrl chatUrl(const QString& platformChannelId,
                         const QUrl& resolvedPageUrl = QUrl()) const = 0;

    // True when a top-level navigation stays within the provider's own chat
    // pages. Anything else is handed off or blocked by the browser host.
    virtual bool isAllowedChatUrl(const QUrl& url) const = 0;
};
