#pragma once

#include "core/layout/layout_tree.h"

#include <QHash>
#include <QWidget>

#include <functional>
#include <optional>

class PaneWidget;
class QDragEnterEvent;
class QDragLeaveEvent;
class QDragMoveEvent;
class QDropEvent;
class QMimeData;

// Stable container for all multi-view panes. Pane widgets are created once and
// never reparented; only their geometry changes when the tree changes.
class LayoutView final : public QWidget
{
    Q_OBJECT

public:
    explicit LayoutView(QWidget* parent = nullptr);

    // Adds a pane using the normal split of the active pane. Returns false if
    // the pane or session is already attached.
    bool addPane(const QString& sessionId, PaneWidget* pane);
    // Adds a pane on the requested side of an existing pane. The rest of the
    // tree is untouched; only geometry changes.
    bool addPaneAt(const QString& sessionId, PaneWidget* pane, const QString& targetSessionId,
                   LayoutTree::Side side);
    // True when a drop could currently target this session. In a focus mode
    // only the focused, visible pane is a valid target.
    bool canInsertAt(const QString& targetSessionId) const;
    // Supplied by the owner to say whether a channel still needs a new pane.
    // False hides the insertion highlight but still allows the drop to focus
    // an already-open channel instead of duplicating it.
    void setChannelInsertValidator(std::function<bool(qint64)> validator);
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

signals:
    // Emitted after a valid sidebar channel is dropped on a pane. The receiver
    // creates or focuses the session and then inserts the pane at the side.
    void channelDropRequested(qint64 channelId, const QString& targetSessionId, LayoutTree::Side side);

protected:
    void paintEvent(QPaintEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;
    void leaveEvent(QEvent* event) override;
    void dragEnterEvent(QDragEnterEvent* event) override;
    void dragMoveEvent(QDragMoveEvent* event) override;
    void dragLeaveEvent(QDragLeaveEvent* event) override;
    void dropEvent(QDropEvent* event) override;

private:
    enum class DropKind {
        None,
        Channel,
        Pane,
    };

    void relayout();
    void updateCursor(const QPoint& position);
    const LayoutTree::SplitLine* hitTest(const QPoint& position) const;
    bool decodeDropChannel(const QMimeData* mimeData, qint64* channelId) const;
    bool decodeDropSession(const QMimeData* mimeData, QString* sessionId) const;
    bool updateChannelDropPreview(qint64 channelId, const QPointF& position);
    bool updatePaneDropPreview(const QString& sourceSessionId, const QPointF& position);
    void clearDropPreview();

    LayoutTree m_tree;
    QHash<QString, PaneWidget*> m_panes;
    QString m_activeSession;
    QString m_focusedSession;
    std::function<bool(qint64)> m_channelInsertValidator;
    QWidget* m_dropIndicator = nullptr;
    DropKind m_dropKind = DropKind::None;
    QString m_dropSourceSession;
    QString m_dropTargetSession;
    std::optional<LayoutTree::Side> m_dropSide;
    std::optional<LayoutTree::DropZone> m_dropZone;
    QList<LayoutTree::SplitLine> m_splitLines;
    bool m_dragging = false;
    bool m_hoveringHandle = false;
    QVector<int> m_hoverPath;
    QVector<int> m_dragPath;
    QPoint m_dragStart;
    double m_dragStartRatio = 0.5;
    double m_dragUsableSize = 1.0;
};
