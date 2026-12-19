#pragma once

#include "core/chat/chat_tabs.h"
#include "ui/multiview/pane.h"

#include <QString>

class ChatWebViewPool;
class QLabel;
class QTabBar;
class QToolButton;
class QWidget;

// A session-only multi-view pane hosting provider popout chat tabs. Every
// open stream session whose platform exposes an IChatSource contributes one
// tab. The tile attaches the shared session WebView owned by ChatWebViewPool
// for its selected tab; unselected tabs stay live in the pool without
// recreating or navigating when switching.
class ChatTile final : public Pane
{
    Q_OBJECT

public:
    ChatTile(const QString& paneId, ChatWebViewPool& pool,
             const QList<chat_tabs::ChatTab>& tabs, QWidget* parent = nullptr);
    ~ChatTile() override;

    QString paneId() const override { return m_paneId; }
    void prepareForClose() override;
    void setActive(bool active) override;
    void setFocusState(bool maximized, bool fullscreen) override;
    void setDragEnabled(bool enabled) override;
    bool isDragEnabled() const override { return m_dragEnabled; }
    void setDropPreviewActive(bool active) override;

    void setTabs(const QList<chat_tabs::ChatTab>& tabs);
    QString selectedSessionId() const { return m_selection.selectedSessionId(); }

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;
    void showEvent(QShowEvent* event) override;
    void hideEvent(QHideEvent* event) override;

private:
    void buildUi();
    void applySelection();
    void updateStatus();
    void updateTabBar();
    void clearDragState();
    void startDrag();

    QString m_paneId;
    ChatWebViewPool& m_pool;
    chat_tabs::Selection m_selection;

    QWidget* m_topBar = nullptr;
    QTabBar* m_tabBar = nullptr;
    QWidget* m_content = nullptr;
    QLabel* m_statusLabel = nullptr;
    QToolButton* m_maximizeButton = nullptr;
    QToolButton* m_fullscreenButton = nullptr;
    QToolButton* m_closeButton = nullptr;

    bool m_active = false;
    bool m_dragEnabled = true;
    bool m_dropPreviewActive = false;
    bool m_closed = false;
    bool m_updatingTabs = false;
    bool m_dragPending = false;
    QPoint m_dragPressPosition;
};
