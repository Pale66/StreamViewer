#pragma once

#include <QList>
#include <QString>
#include <QUrl>

class PlatformRegistry;
struct PlayerSession;

// Tabs shared by every chat tile. Each tab corresponds to one open platform
// stream pane whose adapter exposes a chat source.
namespace chat_tabs {

struct ChatTab
{
    QString sessionId;
    QString title;
    QUrl url;
    QString platformId;

    bool operator==(const ChatTab& other) const
    {
        return sessionId == other.sessionId && title == other.title && url == other.url
            && platformId == other.platformId;
    }
};

// Builds the deterministic tab list from open sessions, ordered by session
// creation (open) order. Playback state and quality are irrelevant: a pane
// contributes its tab from creation until close.
QList<ChatTab> buildTabs(const QList<const PlayerSession*>& sessions,
                         const PlatformRegistry& registry);

// One chat tile's tab selection. Tiles share the same tab list but keep
// independent selection. Updates preserve the selected session when it still
// exists; when it closes, the selection moves to the adjacent remaining tab,
// falling back to the first tab, or the empty state when no tabs remain.
class Selection
{
public:
    void setTabs(const QList<ChatTab>& tabs);
    const QList<ChatTab>& tabs() const { return m_tabs; }

    QString selectedSessionId() const { return m_selectedSessionId; }
    const ChatTab* selectedTab() const;
    bool select(const QString& sessionId);

private:
    QList<ChatTab> m_tabs;
    QString m_selectedSessionId;
};

} // namespace chat_tabs
