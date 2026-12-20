#include "ui/multiview/multiview_page.h"

#include "core/platform/platform_registry.h"
#include "core/player/player_manager.h"
#include "core/player/player_session.h"
#include "ui/multiview/chat_tile.h"
#include "ui/multiview/chat_webview_pool.h"
#include "ui/multiview/layout_view.h"
#include "ui/multiview/pane.h"
#include "ui/multiview/pane_widget.h"
#include "webview/webview2_runtime.h"

#include <QVBoxLayout>

#include <utility>

MultiViewPage::MultiViewPage(PlayerManager& manager, const PlatformRegistry& registry,
                             std::function<webview2_runtime::Locations()> webViewRuntimeLocationsProvider,
                             QWidget* parent)
    : QWidget(parent)
    , m_manager(manager)
    , m_registry(registry)
    , m_chatRuntime(std::make_unique<WebView2Runtime>(std::move(webViewRuntimeLocationsProvider)))
    , m_chatPool(std::make_unique<ChatWebViewPool>(*m_chatRuntime, registry))
{
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);

    m_layout = new LayoutView(this);
    layout->addWidget(m_layout, 1);

    // A channel that already has a pane is focused on drop, not duplicated.
    m_layout->setChannelInsertValidator([this](qint64 channelId) {
        if (m_closing || channelId <= 0) {
            return false;
        }
        const QStringList sessionIds = m_manager.sessionIds();
        for (const QString& sessionId : sessionIds) {
            if (!m_panes.contains(sessionId)) {
                continue;
            }
            const PlayerSession* session = m_manager.session(sessionId);
            if (session && session->channel.id == channelId) {
                return false;
            }
        }
        return true;
    });
    connect(m_layout, &LayoutView::channelDropRequested, this,
            &MultiViewPage::channelDropRequested);
    connect(m_layout, &LayoutView::newChatDropRequested, this,
            [this](const QString& targetPaneId, LayoutTree::Side side) {
                createChatTileAt(targetPaneId, side);
            });

    connect(&m_manager, &PlayerManager::sessionCreated, this, [this](const QString&) {
        refreshChatTabs();
    });
    connect(&m_manager, &PlayerManager::sessionStateChanged, this, &MultiViewPage::refreshPane);
    connect(&m_manager, &PlayerManager::sessionStreamChanged, this, &MultiViewPage::refreshPane);
    connect(&m_manager, &PlayerManager::sessionStreamChanged, this, [this](const QString&) {
        refreshChatTabs();
    });
    connect(&m_manager, &PlayerManager::sessionActivated, this, [this](const QString& sessionId) {
        if (!m_closing) {
            m_layout->setActivePane(sessionId);
        }
    });
    connect(&m_manager, &PlayerManager::sessionRemoved, this, &MultiViewPage::onSessionRemoved);
}

MultiViewPage::~MultiViewPage()
{
    closeAll();
}

bool MultiViewPage::isChatAvailable() const
{
    return !m_closing && m_chatRuntime && m_chatRuntime->isAvailable();
}

int MultiViewPage::chatTileCount() const
{
    int count = 0;
    for (Pane* pane : m_panes) {
        if (dynamic_cast<ChatTile*>(pane)) {
            ++count;
        }
    }
    return count;
}

void MultiViewPage::releaseChatResources()
{
    if (m_closing || chatTileCount() > 0) {
        return;
    }
    if (m_chatPool) {
        m_chatPool->releaseAll();
    } else if (m_chatRuntime) {
        m_chatRuntime->releaseEnvironment();
    }
}

QString MultiViewPage::openChannel(const Channel& channel)
{
    const OpenSessionResult result = m_manager.openChannel(channel);
    if (result.created) {
        addPaneForSession(result.sessionId);
    } else if (!m_closing) {
        // Opening an already visible channel should bring it back into view.
        if (m_focusMode != FocusMode::None) {
            setFocusMode(FocusMode::None, QString());
        }
        m_layout->setActivePane(result.sessionId);
    }
    return result.sessionId;
}

QString MultiViewPage::openChannelAt(const Channel& channel, const QString& targetPaneId,
                                     LayoutTree::Side side)
{
    if (m_closing || !m_layout || !m_layout->canInsertAt(targetPaneId)) {
        return {};
    }

    const OpenSessionResult result = m_manager.openChannel(channel);
    if (result.created) {
        addPaneForSessionAt(result.sessionId, targetPaneId, side);
    } else if (!m_closing) {
        if (m_focusMode != FocusMode::None) {
            setFocusMode(FocusMode::None, QString());
        }
        m_layout->setActivePane(result.sessionId);
    }
    return result.sessionId;
}

QString MultiViewPage::createChatTile()
{
    if (m_closing || !m_layout || !isChatAvailable()) {
        return {};
    }

    // A newly created tile is meant to be seen: leave a focused view first.
    if (m_focusMode != FocusMode::None) {
        setFocusMode(FocusMode::None, QString());
    }

    const QString paneId = nextChatPaneId();
    ChatTile* pane = createChatPane(paneId);
    if (m_layout->addPane(paneId, pane)) {
        m_panes.insert(paneId, pane);
        return paneId;
    }
    delete pane;
    return {};
}

QString MultiViewPage::createChatTileAt(const QString& targetPaneId, LayoutTree::Side side)
{
    if (m_closing || !m_layout || !isChatAvailable() || !m_layout->canInsertAt(targetPaneId)) {
        return {};
    }

    // A successful drop leaves a focused view so the new split is visible.
    if (m_focusMode != FocusMode::None) {
        setFocusMode(FocusMode::None, QString());
    }

    const QString paneId = nextChatPaneId();
    ChatTile* pane = createChatPane(paneId);
    bool placed = m_layout->addPaneAt(paneId, pane, targetPaneId, side);
    if (!placed) {
        // The target disappeared between validation and insertion.
        placed = m_layout->addPane(paneId, pane);
    }
    if (placed) {
        m_panes.insert(paneId, pane);
        return paneId;
    }
    delete pane;
    return {};
}

void MultiViewPage::closeAll()
{
    m_closing = true;
    if (m_focusMode == FocusMode::Fullscreen) {
        emit fullscreenRequested(false);
    }
    m_focusMode = FocusMode::None;
    m_focusPane.clear();
    m_panes.clear();
    if (m_layout) {
        m_layout->setFocusedPane(QString());
        m_layout->clearPanes();
    }
    if (m_chatRuntime) {
        m_chatRuntime->shutdown();
    }
}

void MultiViewPage::wirePane(Pane* pane)
{
    connect(pane, &Pane::activated, this, [this](const QString& id) {
        m_layout->setActivePane(id);
        m_manager.activate(id);
    });
    connect(pane, &Pane::closeRequested, this, [this](const QString& id) {
        if (m_manager.session(id)) {
            m_manager.closeSession(id);
        } else {
            removeChatTile(id);
        }
    });
    connect(pane, &Pane::maximizeRequested, this, &MultiViewPage::toggleMaximize);
    connect(pane, &Pane::fullscreenRequested, this, &MultiViewPage::toggleFullscreen);
    pane->setDragEnabled(m_focusMode == FocusMode::None);
}

PaneWidget* MultiViewPage::createPane(const QString& sessionId)
{
    auto* pane = new PaneWidget(sessionId, m_manager, m_layout);
    wirePane(pane);
    return pane;
}

ChatTile* MultiViewPage::createChatPane(const QString& paneId)
{
    const QList<chat_tabs::ChatTab> tabs = currentChatTabs();
    if (m_chatPool) {
        m_chatPool->setTabs(tabs);
    }
    auto* pane = new ChatTile(paneId, *m_chatPool, tabs, m_layout);
    wirePane(pane);
    return pane;
}

void MultiViewPage::removeChatTile(const QString& paneId)
{
    if (m_closing) {
        return;
    }

    const bool removedFocused = m_focusPane == paneId;
    m_panes.remove(paneId);
    if (m_layout) {
        m_layout->removePane(paneId);
    }
    if (removedFocused) {
        setFocusMode(FocusMode::None, QString());
    }
}

QList<chat_tabs::ChatTab> MultiViewPage::currentChatTabs() const
{
    QList<const PlayerSession*> sessions;
    const QStringList sessionIds = m_manager.sessionIds();
    for (const QString& sessionId : sessionIds) {
        if (const PlayerSession* session = m_manager.session(sessionId)) {
            sessions.append(session);
        }
    }
    return chat_tabs::buildTabs(sessions, m_registry);
}

void MultiViewPage::refreshChatTabs()
{
    if (m_closing) {
        return;
    }
    const QList<chat_tabs::ChatTab> tabs = currentChatTabs();
    if (m_chatPool) {
        m_chatPool->setTabs(tabs);
    }
    for (Pane* pane : std::as_const(m_panes)) {
        if (auto* chat = dynamic_cast<ChatTile*>(pane)) {
            chat->setTabs(tabs);
        }
    }
}

QString MultiViewPage::nextChatPaneId()
{
    return QStringLiteral("chat_%1").arg(m_nextChatNumber++);
}

void MultiViewPage::addPaneForSession(const QString& sessionId)
{
    if (m_panes.contains(sessionId) || m_closing) {
        return;
    }

    // A newly opened stream is meant to be seen: leave a focused view first.
    if (m_focusMode != FocusMode::None) {
        setFocusMode(FocusMode::None, QString());
    }

    PaneWidget* pane = createPane(sessionId);
    if (m_layout->addPane(sessionId, pane)) {
        m_panes.insert(sessionId, pane);
    } else {
        delete pane;
    }
}

void MultiViewPage::addPaneForSessionAt(const QString& sessionId, const QString& targetPaneId,
                                        LayoutTree::Side side)
{
    if (m_panes.contains(sessionId) || m_closing) {
        return;
    }

    // A successful drop leaves a focused view so the new split is visible.
    if (m_focusMode != FocusMode::None) {
        setFocusMode(FocusMode::None, QString());
    }

    PaneWidget* pane = createPane(sessionId);
    bool placed = m_layout->addPaneAt(sessionId, pane, targetPaneId, side);
    if (!placed) {
        // The target disappeared between validation and insertion. Fall back
        // to the normal placement rather than leaving the session without a pane.
        placed = m_layout->addPane(sessionId, pane);
    }
    if (placed) {
        m_panes.insert(sessionId, pane);
    } else {
        delete pane;
    }
}

void MultiViewPage::onSessionRemoved(const QString& sessionId)
{
    if (m_closing) {
        return;
    }

    const bool removedFocused = m_focusPane == sessionId;
    m_panes.remove(sessionId);
    if (m_layout) {
        m_layout->removePane(sessionId);
    }
    if (removedFocused) {
        setFocusMode(FocusMode::None, QString());
    }
    refreshChatTabs();
}

bool MultiViewPage::exitFocusMode()
{
    if (m_focusMode == FocusMode::None) {
        return false;
    }
    setFocusMode(FocusMode::None, QString());
    return true;
}

void MultiViewPage::toggleMaximize(const QString& paneId)
{
    if (!m_panes.contains(paneId)) {
        return;
    }
    if (m_focusMode == FocusMode::Maximized && m_focusPane == paneId) {
        setFocusMode(FocusMode::None, QString());
    } else {
        setFocusMode(FocusMode::Maximized, paneId);
    }
}

void MultiViewPage::toggleFullscreen(const QString& paneId)
{
    if (!m_panes.contains(paneId)) {
        return;
    }
    if (m_focusMode == FocusMode::Fullscreen && m_focusPane == paneId) {
        setFocusMode(FocusMode::None, QString());
    } else {
        setFocusMode(FocusMode::Fullscreen, paneId);
    }
}

void MultiViewPage::setFocusMode(FocusMode mode, const QString& paneId)
{
    if (mode != FocusMode::None && !m_panes.contains(paneId)) {
        return;
    }

    const FocusMode previousMode = m_focusMode;
    const QString previousPane = m_focusPane;

    if (previousMode == FocusMode::Fullscreen && mode != FocusMode::Fullscreen) {
        emit fullscreenRequested(false);
    }

    m_focusMode = mode;
    m_focusPane = mode == FocusMode::None ? QString() : paneId;

    if (Pane* previous = m_panes.value(previousPane)) {
        if (previousPane != m_focusPane || previousMode != m_focusMode) {
            previous->setFocusState(false, false);
        }
    }

    m_layout->setFocusedPane(m_focusPane);

    // Existing-pane dragging only makes sense in the tiled workspace. Sidebar
    // channel drops are still handled by LayoutView while maximized.
    for (Pane* pane : std::as_const(m_panes)) {
        if (pane) {
            pane->setDragEnabled(mode == FocusMode::None);
        }
    }

    if (Pane* pane = m_panes.value(m_focusPane)) {
        pane->setFocusState(mode == FocusMode::Maximized, mode == FocusMode::Fullscreen);
        m_layout->setActivePane(m_focusPane);
        m_manager.activate(m_focusPane);
    }

    if (mode == FocusMode::Fullscreen && previousMode != FocusMode::Fullscreen) {
        emit fullscreenRequested(true);
    }
}

void MultiViewPage::refreshPane(const QString& sessionId)
{
    if (m_closing) {
        return;
    }
    if (auto* pane = dynamic_cast<PaneWidget*>(m_panes.value(sessionId))) {
        pane->refresh();
    }
}
