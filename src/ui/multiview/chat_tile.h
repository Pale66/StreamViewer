#pragma once

#include "core/chat/chat_tabs.h"
#include "ui/multiview/pane.h"

#include <QHash>
#include <QSet>
#include <QString>

class PlatformRegistry;
class QLabel;
class QTabBar;
class QToolButton;
class QWidget;
class WebView2Runtime;
class WebView2View;

// A session-only multi-view pane hosting Twitch popout chat tabs. Every open
// Twitch stream session contributes one tab, and every tab keeps its own live
// WebView alive even while another tab is selected.
class ChatTile final : public Pane
{
    Q_OBJECT

public:
    ChatTile(const QString& paneId, WebView2Runtime& runtime, const PlatformRegistry& registry,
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
    void resizeEvent(QResizeEvent* event) override;

private:
    void buildUi();
    void createView(const chat_tabs::ChatTab& tab);
    void removeView(const QString& sessionId);
    void applySelection();
    void layoutViews();
    void updateStatus();
    void updateTabBar();
    void clearDragState();
    void startDrag();

    QString m_paneId;
    WebView2Runtime& m_runtime;
    const PlatformRegistry& m_registry;
    chat_tabs::Selection m_selection;

    QWidget* m_topBar = nullptr;
    QTabBar* m_tabBar = nullptr;
    QWidget* m_content = nullptr;
    QLabel* m_statusLabel = nullptr;
    QToolButton* m_maximizeButton = nullptr;
    QToolButton* m_fullscreenButton = nullptr;
    QToolButton* m_closeButton = nullptr;

    QHash<QString, WebView2View*> m_views;
    QHash<QString, QString> m_errors;
    bool m_active = false;
    bool m_dragEnabled = true;
    bool m_dropPreviewActive = false;
    bool m_closed = false;
    bool m_updatingTabs = false;
    bool m_dragPending = false;
    QPoint m_dragPressPosition;
};
