#include "core/chat/chat_tabs.h"

#include "core/platform/chat_source.h"
#include "core/platform/platform_adapter.h"
#include "core/platform/platform_registry.h"
#include "core/player/player_session.h"

#include <algorithm>

namespace chat_tabs {

QList<ChatTab> buildTabs(const QList<const PlayerSession*>& sessions,
                         const PlatformRegistry& registry)
{
    QList<const PlayerSession*> ordered;
    ordered.reserve(sessions.size());
    for (const PlayerSession* session : sessions) {
        if (session) {
            ordered.append(session);
        }
    }
    std::sort(ordered.begin(), ordered.end(), [](const PlayerSession* first, const PlayerSession* second) {
        if (first->number != second->number) {
            return first->number < second->number;
        }
        return first->id < second->id;
    });

    QList<ChatTab> tabs;
    for (const PlayerSession* session : ordered) {
        const IPlatformAdapter* adapter = registry.adapterForId(session->channel.platformId);
        if (!adapter) {
            continue;
        }
        const IChatSource* source = adapter->chatSource();
        if (!source) {
            continue;
        }
        const QUrl url = source->chatUrl(session->channel.platformChannelId,
                                         QUrl(session->stream.pageUrl));
        if (!url.isValid()) {
            continue;
        }
        ChatTab tab;
        tab.sessionId = session->id;
        tab.title = session->channel.displayName.isEmpty() ? session->channel.platformChannelId
                                                           : session->channel.displayName;
        tab.url = url;
        tab.platformId = session->channel.platformId;
        tabs.append(tab);
    }
    return tabs;
}

void Selection::setTabs(const QList<ChatTab>& tabs)
{
    int previousIndex = -1;
    for (int i = 0; i < m_tabs.size(); ++i) {
        if (m_tabs.at(i).sessionId == m_selectedSessionId) {
            previousIndex = i;
            break;
        }
    }

    m_tabs = tabs;

    auto contains = [this](const QString& sessionId) {
        for (const ChatTab& tab : std::as_const(m_tabs)) {
            if (tab.sessionId == sessionId) {
                return true;
            }
        }
        return false;
    };

    if (!m_selectedSessionId.isEmpty() && contains(m_selectedSessionId)) {
        return;
    }

    if (m_tabs.isEmpty()) {
        m_selectedSessionId.clear();
        return;
    }

    // Prefer the tab that now occupies the removed selection's slot (the next
    // tab), then the previous tab, then the first remaining tab.
    int nextIndex = previousIndex < 0 ? 0 : previousIndex;
    if (nextIndex >= m_tabs.size()) {
        nextIndex = m_tabs.size() - 1;
    }
    m_selectedSessionId = m_tabs.at(nextIndex).sessionId;
}

const ChatTab* Selection::selectedTab() const
{
    for (const ChatTab& tab : m_tabs) {
        if (tab.sessionId == m_selectedSessionId) {
            return &tab;
        }
    }
    return nullptr;
}

bool Selection::select(const QString& sessionId)
{
    for (const ChatTab& tab : m_tabs) {
        if (tab.sessionId == sessionId) {
            m_selectedSessionId = sessionId;
            return true;
        }
    }
    return false;
}

} // namespace chat_tabs
