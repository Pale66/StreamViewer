#pragma once

#include "core/layout/layout_tree.h"

#include <QHash>
#include <QWidget>

#include <functional>
#include <optional>

class Pane;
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
    // the pane or leaf ID is already attached.
    bool addPane(const QString& paneId, Pane* pane);
    // Adds a pane on the requested side of an existing pane. The rest of the
    // tree is untouched; only geometry changes.
    bool addPaneAt(const QString& paneId, Pane* pane, const QString& targetPaneId,
                   LayoutTree::Side side);
    // True when a drop could currently target this pane. In a focus mode only
    // the focused, visible pane is a valid target.
    bool canInsertAt(const QString& targetPaneId) const;
    // Supplied by the owner to say whether a channel still needs a new pane.
    // False hides the insertion highlight but still allows the drop to focus
    // an already-open channel instead of duplicating it.
    void setChannelInsertValidator(std::function<bool(qint64)> validator);
    void removePane(const QString& paneId);
    void clearPanes();

    Pane* pane(const QString& paneId) const;
    QString activePane() const { return m_activePane; }
    void setActivePane(const QString& paneId);
    bool isEmpty() const { return m_tree.isEmpty(); }

    // Shows one pane over the whole workspace and hides the others. The tree
    // and all other panes stay untouched, so clearing the focus restores the
    // exact previous layout. An empty id clears the focus.
    void setFocusedPane(const QString& paneId);
    QString focusedPane() const { return m_focusedPane; }

    const LayoutTree& tree() const { return m_tree; }

signals:
    // Emitted after a valid sidebar channel is dropped on a pane. The receiver
    // creates or focuses the session and then inserts the pane at the side.
    void channelDropRequested(qint64 channelId, const QString& targetPaneId, LayoutTree::Side side);
    // Emitted after the sidebar's New chat button is dropped on a pane.
    void newChatDropRequested(const QString& targetPaneId, LayoutTree::Side side);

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
        NewChat,
        Pane,
    };

    void relayout();
    void updateCursor(const QPoint& position);
    const LayoutTree::SplitLine* hitTest(const QPoint& position) const;
    bool decodeDropChannel(const QMimeData* mimeData, qint64* channelId) const;
    bool decodeDropNewChat(const QMimeData* mimeData) const;
    bool decodeDropPane(const QMimeData* mimeData, QString* paneId) const;
    bool updateSideDropPreview(DropKind kind, qint64 channelId, const QPointF& position);
    bool updateChannelDropPreview(qint64 channelId, const QPointF& position);
    bool updateNewChatDropPreview(const QPointF& position);
    bool updatePaneDropPreview(const QString& sourcePaneId, const QPointF& position);
    void clearDropPreview();
    void setDropOverlayActive(bool active);

    LayoutTree m_tree;
    QHash<QString, Pane*> m_panes;
    QString m_activePane;
    QString m_focusedPane;
    std::function<bool(qint64)> m_channelInsertValidator;
    QWidget* m_dropIndicator = nullptr;
    DropKind m_dropKind = DropKind::None;
    QString m_dropSourcePane;
    QString m_dropTargetPane;
    std::optional<LayoutTree::Side> m_dropSide;
    std::optional<LayoutTree::DropZone> m_dropZone;
    QList<LayoutTree::SplitLine> m_splitLines;
    bool m_dropOverlayActive = false;
    bool m_dragging = false;
    bool m_hoveringHandle = false;
    QVector<int> m_hoverPath;
    QVector<int> m_dragPath;
    QPoint m_dragStart;
    double m_dragStartRatio = 0.5;
    double m_dragUsableSize = 1.0;
};
