#include "ui/multiview/multiview_page.h"

#include "core/player/player_manager.h"
#include "ui/multiview/layout_view.h"
#include "ui/multiview/pane_widget.h"

#include <QVBoxLayout>

MultiViewPage::MultiViewPage(PlayerManager& manager, QWidget* parent)
    : QWidget(parent)
    , m_manager(manager)
{
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);

    m_layout = new LayoutView(this);
    layout->addWidget(m_layout, 1);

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
        m_layout->setActiveSession(result.sessionId);
    }
    return result.sessionId;
}

void MultiViewPage::closeAll()
{
    m_closing = true;
    m_panes.clear();
    if (m_layout) {
        m_layout->clearPanes();
    }
}

void MultiViewPage::addPaneForSession(const QString& sessionId)
{
    if (m_panes.contains(sessionId) || m_closing) {
        return;
    }

    auto* pane = new PaneWidget(sessionId, m_manager, m_layout);
    connect(pane, &PaneWidget::activated, this, [this](const QString& id) {
        m_layout->setActiveSession(id);
        m_manager.activate(id);
    });
    connect(pane, &PaneWidget::disconnectRequested, this, [this](const QString& id) {
        m_manager.closeSession(id);
    });

    m_panes.insert(sessionId, pane);
    m_layout->addPane(sessionId, pane);
}

void MultiViewPage::onSessionRemoved(const QString& sessionId)
{
    if (m_closing) {
        return;
    }
    m_panes.remove(sessionId);
    if (m_layout) {
        m_layout->removePane(sessionId);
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
