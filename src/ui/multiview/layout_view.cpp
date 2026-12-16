#include "ui/multiview/layout_view.h"

#include "core/channel/channel_drag.h"
#include "ui/multiview/pane_widget.h"

#include <QDragEnterEvent>
#include <QDragLeaveEvent>
#include <QDragMoveEvent>
#include <QDropEvent>
#include <QMimeData>
#include <QMouseEvent>
#include <QPaintEvent>
#include <QPainter>
#include <QResizeEvent>

#include <utility>

namespace {

// Non-interactive overlay showing the half of the target pane the new pane
// will occupy. It is raised above panes only during a channel drag.
class DropIndicator final : public QWidget
{
public:
    explicit DropIndicator(QWidget* parent)
        : QWidget(parent)
    {
        setAttribute(Qt::WA_TransparentForMouseEvents, true);
        setAttribute(Qt::WA_NoSystemBackground, true);
        setAutoFillBackground(false);
    }

protected:
    void paintEvent(QPaintEvent* event) override
    {
        Q_UNUSED(event);
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing, true);
        const QRectF area = QRectF(rect()).adjusted(1.5, 1.5, -1.5, -1.5);
        if (area.isEmpty()) {
            return;
        }
        painter.setPen(QPen(QColor(61, 126, 255), 2.0));
        painter.setBrush(QColor(61, 126, 255, 72));
        painter.drawRoundedRect(area, 5.0, 5.0);
    }
};

QRectF dropPreviewRect(const QRectF& pane, LayoutTree::Side side)
{
    switch (side) {
    case LayoutTree::Side::Left:
        return QRectF(pane.left(), pane.top(), pane.width() / 2.0, pane.height());
    case LayoutTree::Side::Right:
        return QRectF(pane.center().x(), pane.top(), pane.width() / 2.0, pane.height());
    case LayoutTree::Side::Top:
        return QRectF(pane.left(), pane.top(), pane.width(), pane.height() / 2.0);
    case LayoutTree::Side::Bottom:
        return QRectF(pane.left(), pane.center().y(), pane.width(), pane.height() / 2.0);
    }
    return pane;
}

} // namespace

LayoutView::LayoutView(QWidget* parent)
    : QWidget(parent)
{
    setMouseTracking(true);
    setAutoFillBackground(true);
    setMinimumSize(320, 200);
    setAcceptDrops(true);

    m_dropIndicator = new DropIndicator(this);
    m_dropIndicator->hide();
}

bool LayoutView::addPane(const QString& sessionId, PaneWidget* pane)
{
    if (!pane || m_panes.contains(sessionId) || m_tree.contains(sessionId)) {
        return false;
    }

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
            return false;
        }
    }

    pane->setParent(this);
    pane->show();
    m_panes.insert(sessionId, pane);

    setActiveSession(sessionId);
    relayout();
    update();
    return true;
}

bool LayoutView::addPaneAt(const QString& sessionId, PaneWidget* pane, const QString& targetSessionId,
                           LayoutTree::Side side)
{
    if (!pane || m_panes.contains(sessionId) || !m_tree.contains(targetSessionId)) {
        return false;
    }
    if (!m_tree.splitAt(targetSessionId, sessionId, side)) {
        return false;
    }

    pane->setParent(this);
    pane->show();
    m_panes.insert(sessionId, pane);

    setActiveSession(sessionId);
    relayout();
    update();
    return true;
}

bool LayoutView::canInsertAt(const QString& targetSessionId) const
{
    if (targetSessionId.isEmpty() || !m_tree.contains(targetSessionId) || !m_panes.contains(targetSessionId)) {
        return false;
    }
    return m_focusedSession.isEmpty() || m_focusedSession == targetSessionId;
}

void LayoutView::setChannelInsertValidator(std::function<bool(qint64)> validator)
{
    m_channelInsertValidator = std::move(validator);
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
    clearDropPreview();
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
        if (m_dropIndicator && m_dropIndicator->isVisible()) {
            m_dropIndicator->raise();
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
    if (m_dropIndicator && m_dropIndicator->isVisible()) {
        m_dropIndicator->raise();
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

bool LayoutView::decodeDropChannel(const QMimeData* mimeData, qint64* channelId) const
{
    if (!mimeData || !mimeData->hasFormat(channel_drag::kMimeType)) {
        return false;
    }

    qint64 decoded = 0;
    if (!channel_drag::decodeChannelId(mimeData->data(channel_drag::kMimeType), &decoded)) {
        return false;
    }
    if (channelId) {
        *channelId = decoded;
    }
    return true;
}

bool LayoutView::updateDropPreview(qint64 channelId, const QPointF& position)
{
    Q_UNUSED(channelId);
    if (m_tree.isEmpty()) {
        clearDropPreview();
        return false;
    }

    QString target;
    QRectF targetRect;

    if (!m_focusedSession.isEmpty()) {
        if (!m_panes.contains(m_focusedSession) || !m_tree.contains(m_focusedSession)) {
            clearDropPreview();
            return false;
        }
        target = m_focusedSession;
        targetRect = QRectF(rect());
        if (!targetRect.contains(position)) {
            clearDropPreview();
            return false;
        }
    } else {
        const QStringList sessions = m_tree.sessions();
        for (const QString& sessionId : sessions) {
            if (!m_panes.contains(sessionId)) {
                continue;
            }
            const QRectF paneRect = m_tree.rectFor(sessionId, QRectF(rect()));
            if (paneRect.contains(position)) {
                target = sessionId;
                targetRect = paneRect;
                break;
            }
        }
    }

    if (target.isEmpty()) {
        clearDropPreview();
        return false;
    }

    const std::optional<LayoutTree::Side> side = LayoutTree::sideForPoint(targetRect, position);
    if (!side) {
        clearDropPreview();
        return false;
    }

    m_dropTargetSession = target;
    m_dropSide = side;

    // An already-open channel still accepts the drop (to focus its pane) but
    // must not suggest that a new split will be created.
    if (m_channelInsertValidator && !m_channelInsertValidator(channelId)) {
        m_dropIndicator->hide();
        return true;
    }

    const QRectF preview = dropPreviewRect(targetRect, *side).adjusted(2.0, 2.0, -2.0, -2.0);
    if (preview.isEmpty()) {
        clearDropPreview();
        return false;
    }

    m_dropIndicator->setGeometry(preview.toAlignedRect());
    m_dropIndicator->show();
    m_dropIndicator->raise();
    return true;
}

void LayoutView::clearDropPreview()
{
    if (m_dropIndicator) {
        m_dropIndicator->hide();
    }
    m_dropTargetSession.clear();
    m_dropSide.reset();
}

void LayoutView::dragEnterEvent(QDragEnterEvent* event)
{
    qint64 channelId = 0;
    if (!decodeDropChannel(event->mimeData(), &channelId) || m_tree.isEmpty()) {
        clearDropPreview();
        event->ignore();
        return;
    }

    // Accepting the enter keeps LayoutView as the drop target so moves keep
    // arriving even if the pointer starts in a splitter gap.
    updateDropPreview(channelId, event->position());
    event->acceptProposedAction();
}

void LayoutView::dragMoveEvent(QDragMoveEvent* event)
{
    qint64 channelId = 0;
    if (!decodeDropChannel(event->mimeData(), &channelId)
        || !updateDropPreview(channelId, event->position())) {
        clearDropPreview();
        event->ignore();
        return;
    }
    event->acceptProposedAction();
}

void LayoutView::dragLeaveEvent(QDragLeaveEvent* event)
{
    clearDropPreview();
    event->accept();
}

void LayoutView::dropEvent(QDropEvent* event)
{
    qint64 channelId = 0;
    if (!decodeDropChannel(event->mimeData(), &channelId)
        || !updateDropPreview(channelId, event->position()) || m_dropTargetSession.isEmpty()
        || !m_dropSide) {
        clearDropPreview();
        event->ignore();
        return;
    }

    const QString targetSessionId = m_dropTargetSession;
    const LayoutTree::Side side = *m_dropSide;
    clearDropPreview();

    event->setDropAction(Qt::CopyAction);
    event->accept();
    emit channelDropRequested(channelId, targetSessionId, side);
}

void LayoutView::relayout()
{
    clearDropPreview();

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
