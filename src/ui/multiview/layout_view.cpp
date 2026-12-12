#include "ui/multiview/layout_view.h"

#include "ui/multiview/pane_widget.h"

#include <QMouseEvent>
#include <QPaintEvent>
#include <QPainter>
#include <QResizeEvent>

#include <utility>

LayoutView::LayoutView(QWidget* parent)
    : QWidget(parent)
{
    setMouseTracking(true);
    setAutoFillBackground(true);
    setMinimumSize(320, 200);
}

void LayoutView::addPane(const QString& sessionId, PaneWidget* pane)
{
    if (!pane || m_panes.contains(sessionId)) {
        return;
    }

    pane->setParent(this);
    pane->show();
    m_panes.insert(sessionId, pane);

    if (m_tree.isEmpty()) {
        m_tree.setRootSession(sessionId);
    } else {
        QString target = m_activeSession;
        if (target.isEmpty() || !m_tree.contains(target)) {
            target = m_tree.sessions().value(0);
        }

        const QRectF targetRect = m_tree.rectFor(target, QRectF(rect()));
        const LayoutTree::Orientation orientation = targetRect.width() >= targetRect.height()
            ? LayoutTree::Orientation::Horizontal
            : LayoutTree::Orientation::Vertical;
        if (!m_tree.split(target, sessionId, orientation)) {
            return;
        }
    }

    setActiveSession(sessionId);
    relayout();
    update();
}

void LayoutView::removePane(const QString& sessionId)
{
    PaneWidget* pane = m_panes.take(sessionId);
    if (!pane) {
        return;
    }

    pane->releaseRenderSurface();
    pane->hide();
    pane->deleteLater();

    m_tree.remove(sessionId);

    if (m_activeSession == sessionId) {
        m_activeSession = m_tree.sessions().value(0);
        if (PaneWidget* next = m_panes.value(m_activeSession)) {
            next->setActive(true);
        }
    }
    if (m_focusedSession == sessionId) {
        m_focusedSession.clear();
    }

    relayout();
    update();
}

void LayoutView::clearPanes()
{
    const auto panes = m_panes;
    m_panes.clear();
    m_tree.clear();
    m_activeSession.clear();
    m_focusedSession.clear();

    for (PaneWidget* pane : panes) {
        if (!pane) {
            continue;
        }
        pane->releaseRenderSurface();
        delete pane;
    }
    update();
}

PaneWidget* LayoutView::pane(const QString& sessionId) const
{
    return m_panes.value(sessionId);
}

void LayoutView::setActiveSession(const QString& sessionId)
{
    if (m_activeSession == sessionId) {
        if (PaneWidget* active = m_panes.value(sessionId)) {
            active->setActive(true);
            active->raise();
        }
        return;
    }

    if (PaneWidget* previous = m_panes.value(m_activeSession)) {
        previous->setActive(false);
    }

    m_activeSession = sessionId;
    if (PaneWidget* active = m_panes.value(sessionId)) {
        active->setActive(true);
        active->raise();
    }
    update();
}

void LayoutView::setFocusedPane(const QString& sessionId)
{
    const QString wanted = m_panes.contains(sessionId) ? sessionId : QString();
    if (m_focusedSession == wanted) {
        return;
    }

    m_focusedSession = wanted;
    m_dragging = false;
    m_hoveringHandle = false;
    m_hoverPath.clear();
    unsetCursor();
    relayout();
    update();
}

void LayoutView::paintEvent(QPaintEvent* event)
{
    Q_UNUSED(event);
    QPainter painter(this);
    painter.fillRect(rect(), QColor(24, 26, 30));

    if (m_tree.isEmpty()) {
        painter.setPen(QColor(122, 127, 138));
        QFont font = painter.font();
        font.setPointSize(14);
        painter.setFont(font);
        painter.drawText(rect().adjusted(24, 24, -24, -24),
                         Qt::AlignCenter | Qt::TextWordWrap,
                         QStringLiteral("No streams open.\n"
                                        "Pick a channel in the browser, or use the + button "
                                        "on a channel tile."));
        return;
    }

    // Splitter handles occupy the gap between panes and are the drag targets.
    for (const LayoutTree::SplitLine& line : m_splitLines) {
        QColor color(48, 52, 61);
        if (m_dragging && line.path == m_dragPath) {
            color = QColor(61, 126, 255);
        } else if (line.path == m_hoverPath) {
            color = QColor(96, 103, 118);
        }
        painter.fillRect(line.rect, color);
    }
}

void LayoutView::resizeEvent(QResizeEvent* event)
{
    QWidget::resizeEvent(event);
    relayout();
}

void LayoutView::mousePressEvent(QMouseEvent* event)
{
    if (event->button() != Qt::LeftButton) {
        QWidget::mousePressEvent(event);
        return;
    }

    const LayoutTree::SplitLine* line = hitTest(event->position().toPoint());
    if (!line) {
        QWidget::mousePressEvent(event);
        return;
    }

    m_dragging = true;
    m_dragPath = line->path;
    m_dragStart = event->position().toPoint();
    m_dragStartRatio = m_tree.ratioAt(line->path);
    m_dragUsableSize = line->orientation == LayoutTree::Orientation::Horizontal
        ? qMax(1.0, line->area.width() - 3.0)
        : qMax(1.0, line->area.height() - 3.0);
    update();
    event->accept();
}

void LayoutView::mouseMoveEvent(QMouseEvent* event)
{
    if (!m_dragging) {
        updateCursor(event->position().toPoint());
        QWidget::mouseMoveEvent(event);
        return;
    }

    const QPoint position = event->position().toPoint();
    const LayoutTree::SplitLine* line = nullptr;
    for (const LayoutTree::SplitLine& candidate : std::as_const(m_splitLines)) {
        if (candidate.path == m_dragPath) {
            line = &candidate;
            break;
        }
    }

    if (!line) {
        return;
    }

    const double delta = line->orientation == LayoutTree::Orientation::Horizontal
        ? static_cast<double>(position.x() - m_dragStart.x())
        : static_cast<double>(position.y() - m_dragStart.y());
    const double ratio = m_dragStartRatio + delta / m_dragUsableSize;
    if (m_tree.setRatio(m_dragPath, ratio)) {
        relayout();
        update();
    }
    event->accept();
}

void LayoutView::mouseReleaseEvent(QMouseEvent* event)
{
    if (m_dragging) {
        m_dragging = false;
        update();
        event->accept();
        return;
    }
    QWidget::mouseReleaseEvent(event);
}

void LayoutView::leaveEvent(QEvent* event)
{
    if (!m_dragging) {
        m_hoveringHandle = false;
        m_hoverPath.clear();
        unsetCursor();
        update();
    }
    QWidget::leaveEvent(event);
}

void LayoutView::relayout()
{
    if (!m_focusedSession.isEmpty()
        && (!m_panes.contains(m_focusedSession) || !m_tree.contains(m_focusedSession))) {
        m_focusedSession.clear();
    }

    if (!m_focusedSession.isEmpty()) {
        // One pane covers the workspace; the other players stay alive (decoding
        // and audio continue) but are not drawn or laid out.
        m_splitLines.clear();
        const QStringList sessions = m_tree.sessions();
        for (const QString& sessionId : sessions) {
            PaneWidget* pane = m_panes.value(sessionId);
            if (!pane) {
                continue;
            }
            if (sessionId == m_focusedSession) {
                pane->setGeometry(rect());
                pane->show();
                pane->raise();
            } else {
                pane->hide();
            }
        }
        return;
    }

    m_splitLines = m_tree.splitLines(QRectF(rect()), 7.0);
    const QStringList sessions = m_tree.sessions();
    for (const QString& sessionId : sessions) {
        PaneWidget* pane = m_panes.value(sessionId);
        if (!pane) {
            continue;
        }
        const QRectF geometry = m_tree.rectFor(sessionId, QRectF(rect()));
        pane->setGeometry(geometry.toAlignedRect());
        pane->show();
    }
}

void LayoutView::updateCursor(const QPoint& position)
{
    const LayoutTree::SplitLine* line = hitTest(position);
    if (!line) {
        if (m_hoveringHandle || !m_hoverPath.isEmpty()) {
            m_hoveringHandle = false;
            m_hoverPath.clear();
            unsetCursor();
            update();
        }
        return;
    }

    const bool changed = m_hoverPath != line->path;
    m_hoveringHandle = true;
    m_hoverPath = line->path;
    setCursor(line->orientation == LayoutTree::Orientation::Horizontal ? Qt::SizeHorCursor
                                                                      : Qt::SizeVerCursor);
    if (changed) {
        update();
    }
}

const LayoutTree::SplitLine* LayoutView::hitTest(const QPoint& position) const
{
    for (const LayoutTree::SplitLine& line : m_splitLines) {
        if (line.rect.contains(position)) {
            return &line;
        }
    }
    return nullptr;
}
