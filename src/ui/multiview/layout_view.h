#pragma once

#include "core/layout/layout_tree.h"

#include <QHash>
#include <QWidget>

class PaneWidget;

// Stable container for all multi-view panes. Pane widgets are created once and
// never reparented; only their geometry changes when the tree changes.
class LayoutView final : public QWidget
{
    Q_OBJECT

public:
    explicit LayoutView(QWidget* parent = nullptr);

    void addPane(const QString& sessionId, PaneWidget* pane);
    void removePane(const QString& sessionId);
    void clearPanes();

    PaneWidget* pane(const QString& sessionId) const;
    QString activeSession() const { return m_activeSession; }
    void setActiveSession(const QString& sessionId);
    bool isEmpty() const { return m_tree.isEmpty(); }

    // Shows one pane over the whole workspace and hides the others. The tree
    // and all player sessions stay untouched, so clearing the focus restores
    // the exact previous layout. An empty id clears the focus.
    void setFocusedPane(const QString& sessionId);
    QString focusedPane() const { return m_focusedSession; }

    const LayoutTree& tree() const { return m_tree; }

protected:
    void paintEvent(QPaintEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;
    void leaveEvent(QEvent* event) override;

private:
    void relayout();
    void updateCursor(const QPoint& position);
    const LayoutTree::SplitLine* hitTest(const QPoint& position) const;

    LayoutTree m_tree;
    QHash<QString, PaneWidget*> m_panes;
    QString m_activeSession;
    QString m_focusedSession;
    QList<LayoutTree::SplitLine> m_splitLines;
    bool m_dragging = false;
    bool m_hoveringHandle = false;
    QVector<int> m_hoverPath;
    QVector<int> m_dragPath;
    QPoint m_dragStart;
    double m_dragStartRatio = 0.5;
    double m_dragUsableSize = 1.0;
};
