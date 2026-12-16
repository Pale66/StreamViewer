#include "ui/multiview/multiview_page.h"

#include "core/player/player_manager.h"
#include "core/player/player_session.h"
#include "ui/multiview/layout_view.h"
#include "ui/multiview/pane_widget.h"

#include <QVBoxLayout>

#include <utility>

MultiViewPage::MultiViewPage(PlayerManager& manager, QWidget* parent)
    : QWidget(parent)
    , m_manager(manager)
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

    connect(&m_manager, &PlayerManager::sessionStateChanged, this, &MultiViewPage::refreshPane);
    connect(&m_manager, &PlayerManager::sessionStreamChanged, this, &MultiViewPage::refreshPane);
    connect(&m_manager, &PlayerManager::sessionActivated, this, [this](const QString& sessionId) {
        if (!m_closing) {
            m_layout->setActiveSession(sessionId);
        }
    });
    connect(&m_manager, &PlayerManager::sessionRemoved, this, &MultiViewPage::onSessionRemoved);
}

MultiViewPage::~MultiViewPage()
{
    closeAll();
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
        m_layout->setActiveSession(result.sessionId);
    }
    return result.sessionId;
}

QString MultiViewPage::openChannelAt(const Channel& channel, const QString& targetSessionId,
                                     LayoutTree::Side side)
{
    if (m_closing || !m_layout || !m_layout->canInsertAt(targetSessionId)) {
        return {};
    }

    const OpenSessionResult result = m_manager.openChannel(channel);
    if (result.created) {
        addPaneForSessionAt(result.sessionId, targetSessionId, side);
    } else if (!m_closing) {
        if (m_focusMode != FocusMode::None) {
            setFocusMode(FocusMode::None, QString());
        }
        m_layout->setActiveSession(result.sessionId);
    }
    return result.sessionId;
}

void MultiViewPage::closeAll()
{
    m_closing = true;
    if (m_focusMode == FocusMode::Fullscreen) {
        emit fullscreenRequested(false);
    }
    m_focusMode = FocusMode::None;
    m_focusSession.clear();
    m_panes.clear();
    if (m_layout) {
        m_layout->setFocusedPane(QString());
        m_layout->clearPanes();
    }
}

PaneWidget* MultiViewPage::createPane(const QString& sessionId)
{
    auto* pane = new PaneWidget(sessionId, m_manager, m_layout);
    connect(pane, &PaneWidget::activated, this, [this](const QString& id) {
        m_layout->setActiveSession(id);
        m_manager.activate(id);
    });
    connect(pane, &PaneWidget::disconnectRequested, this, [this](const QString& id) {
        m_manager.closeSession(id);
    });
    connect(pane, &PaneWidget::maximizeRequested, this, &MultiViewPage::toggleMaximize);
    connect(pane, &PaneWidget::fullscreenRequested, this, &MultiViewPage::toggleFullscreen);
    pane->setDragEnabled(m_focusMode == FocusMode::None);
    return pane;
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

void MultiViewPage::addPaneForSessionAt(const QString& sessionId, const QString& targetSessionId,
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
    bool placed = m_layout->addPaneAt(sessionId, pane, targetSessionId, side);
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

    const bool removedFocused = m_focusSession == sessionId;
    m_panes.remove(sessionId);
    if (m_layout) {
        m_layout->removePane(sessionId);
    }
    if (removedFocused) {
        setFocusMode(FocusMode::None, QString());
    }
}

bool MultiViewPage::exitFocusMode()
{
    if (m_focusMode == FocusMode::None) {
        return false;
    }
    setFocusMode(FocusMode::None, QString());
    return true;
}

void MultiViewPage::toggleMaximize(const QString& sessionId)
{
    if (!m_panes.contains(sessionId)) {
        return;
    }
    if (m_focusMode == FocusMode::Maximized && m_focusSession == sessionId) {
        setFocusMode(FocusMode::None, QString());
    } else {
        setFocusMode(FocusMode::Maximized, sessionId);
    }
}

void MultiViewPage::toggleFullscreen(const QString& sessionId)
{
    if (!m_panes.contains(sessionId)) {
        return;
    }
    if (m_focusMode == FocusMode::Fullscreen && m_focusSession == sessionId) {
        setFocusMode(FocusMode::None, QString());
    } else {
        setFocusMode(FocusMode::Fullscreen, sessionId);
    }
}

void MultiViewPage::setFocusMode(FocusMode mode, const QString& sessionId)
{
    if (mode != FocusMode::None && !m_panes.contains(sessionId)) {
        return;
    }

    const FocusMode previousMode = m_focusMode;
    const QString previousSession = m_focusSession;

    if (previousMode == FocusMode::Fullscreen && mode != FocusMode::Fullscreen) {
        emit fullscreenRequested(false);
    }

    m_focusMode = mode;
    m_focusSession = mode == FocusMode::None ? QString() : sessionId;

    if (PaneWidget* previous = m_panes.value(previousSession)) {
        if (previousSession != m_focusSession || previousMode != m_focusMode) {
            previous->setFocusState(false, false);
        }
    }

    m_layout->setFocusedPane(m_focusSession);

    // Existing-pane dragging only makes sense in the tiled workspace. Sidebar
    // channel drops are still handled by LayoutView while maximized.
    for (PaneWidget* pane : std::as_const(m_panes)) {
        if (pane) {
            pane->setDragEnabled(mode == FocusMode::None);
        }
    }

    if (PaneWidget* pane = m_panes.value(m_focusSession)) {
        pane->setFocusState(mode == FocusMode::Maximized, mode == FocusMode::Fullscreen);
        m_layout->setActiveSession(m_focusSession);
        m_manager.activate(m_focusSession);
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
    if (PaneWidget* pane = m_panes.value(sessionId)) {
        pane->refresh();
    }
}
