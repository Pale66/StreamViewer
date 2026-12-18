#include "ui/multiview/layout_view.h"

#include "core/channel/channel_drag.h"
#include "core/chat/chat_drag.h"
#include "core/layout/pane_drag.h"
#include "ui/multiview/pane.h"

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

// Non-interactive overlay showing where a drop will land. Insert mode marks
// the half of the target pane the new pane will occupy. Swap mode covers the
// whole target pane and draws a swap glyph. It is raised above panes only
// during a drag.
class DropIndicator final : public QWidget
{
public:
    enum class Mode {
        Insert,
        Swap,
    };

    explicit DropIndicator(QWidget* parent)
        : QWidget(parent)
    {
        setAttribute(Qt::WA_TransparentForMouseEvents, true);
        setAttribute(Qt::WA_NoSystemBackground, true);
        setAutoFillBackground(false);
    }

    void setMode(Mode mode)
    {
        if (m_mode == mode) {
            return;
        }
        m_mode = mode;
        update();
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
        if (m_mode == Mode::Insert) {
            painter.setPen(QPen(QColor(61, 126, 255), 2.0));
            painter.setBrush(QColor(61, 126, 255, 72));
            painter.drawRoundedRect(area, 5.0, 5.0);
            return;
        }

        painter.setPen(QPen(QColor(126, 170, 255), 2.5));
        painter.setBrush(QColor(61, 126, 255, 48));
        painter.drawRoundedRect(area, 6.0, 6.0);

        // A dark badge with two opposite arrows marks a swap.
        const qreal radius = qBound(10.0, qMin(area.width(), area.height()) * 0.14, 26.0);
        const QPointF center = area.center();
        painter.setPen(QPen(QColor(126, 170, 255), 2.0));
        painter.setBrush(QColor(18, 20, 25, 220));
        painter.drawEllipse(center, radius, radius);

        QPen arrowPen(QColor(0xe6, 0xe8, 0xec), 2.0);
        arrowPen.setCapStyle(Qt::RoundCap);
        arrowPen.setJoinStyle(Qt::RoundJoin);
        painter.setPen(arrowPen);
        const qreal arm = radius * 0.55;
        const qreal offset = radius * 0.22;
        const qreal head = qMax(2.5, radius * 0.24);

        const QPointF topLeft(center.x() - arm, center.y() - offset);
        const QPointF topRight(center.x() + arm, center.y() - offset);
        painter.drawLine(topLeft, topRight);
        painter.drawLine(topRight, QPointF(topRight.x() - head, topRight.y() - head));
        painter.drawLine(topRight, QPointF(topRight.x() - head, topRight.y() + head));

        const QPointF bottomLeft(center.x() - arm, center.y() + offset);
        const QPointF bottomRight(center.x() + arm, center.y() + offset);
        painter.drawLine(bottomRight, bottomLeft);
        painter.drawLine(bottomLeft, QPointF(bottomLeft.x() + head, bottomLeft.y() - head));
        painter.drawLine(bottomLeft, QPointF(bottomLeft.x() + head, bottomLeft.y() + head));
    }

private:
    Mode m_mode = Mode::Insert;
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

std::optional<LayoutTree::Side> sideForZone(LayoutTree::DropZone zone)
{
    switch (zone) {
    case LayoutTree::DropZone::Left:
        return LayoutTree::Side::Left;
    case LayoutTree::DropZone::Right:
        return LayoutTree::Side::Right;
    case LayoutTree::DropZone::Top:
        return LayoutTree::Side::Top;
    case LayoutTree::DropZone::Bottom:
        return LayoutTree::Side::Bottom;
    case LayoutTree::DropZone::Center:
        break;
    }
    return std::nullopt;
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

bool LayoutView::addPane(const QString& paneId, Pane* pane)
{
    if (!pane || m_panes.contains(paneId) || m_tree.contains(paneId)) {
        return false;
    }

    if (m_tree.isEmpty()) {
        m_tree.setRootSession(paneId);
    } else {
        QString target = m_activePane;
        if (target.isEmpty() || !m_tree.contains(target)) {
            target = m_tree.sessions().value(0);
        }

        const QRectF targetRect = m_tree.rectFor(target, QRectF(rect()));
        const LayoutTree::Orientation orientation = targetRect.width() >= targetRect.height()
            ? LayoutTree::Orientation::Horizontal
            : LayoutTree::Orientation::Vertical;
        if (!m_tree.split(target, paneId, orientation)) {
            return false;
        }
    }

    pane->setParent(this);
    pane->show();
    m_panes.insert(paneId, pane);

    setActivePane(paneId);
    relayout();
    update();
    return true;
}

bool LayoutView::addPaneAt(const QString& paneId, Pane* pane, const QString& targetPaneId,
                           LayoutTree::Side side)
{
    if (!pane || m_panes.contains(paneId) || !m_tree.contains(targetPaneId)) {
        return false;
    }
    if (!m_tree.splitAt(targetPaneId, paneId, side)) {
        return false;
    }

    pane->setParent(this);
    pane->show();
    m_panes.insert(paneId, pane);

    setActivePane(paneId);
    relayout();
    update();
    return true;
}

bool LayoutView::canInsertAt(const QString& targetPaneId) const
{
    if (targetPaneId.isEmpty() || !m_tree.contains(targetPaneId) || !m_panes.contains(targetPaneId)) {
        return false;
    }
    return m_focusedPane.isEmpty() || m_focusedPane == targetPaneId;
}

void LayoutView::setChannelInsertValidator(std::function<bool(qint64)> validator)
{
    m_channelInsertValidator = std::move(validator);
}

void LayoutView::removePane(const QString& paneId)
{
    Pane* pane = m_panes.take(paneId);
    if (!pane) {
        return;
    }

    pane->prepareForClose();
    pane->hide();
    pane->deleteLater();

    m_tree.remove(paneId);

    if (m_activePane == paneId) {
        m_activePane = m_tree.sessions().value(0);
        if (Pane* next = m_panes.value(m_activePane)) {
            next->setActive(true);
        }
    }
    if (m_focusedPane == paneId) {
        m_focusedPane.clear();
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
    m_activePane.clear();
    m_focusedPane.clear();

    for (Pane* pane : panes) {
        if (!pane) {
            continue;
        }
        pane->prepareForClose();
        delete pane;
    }
    update();
}

Pane* LayoutView::pane(const QString& paneId) const
{
    return m_panes.value(paneId);
}

void LayoutView::setActivePane(const QString& paneId)
{
    if (m_activePane == paneId) {
        if (Pane* active = m_panes.value(paneId)) {
            active->setActive(true);
            active->raise();
        }
        if (m_dropIndicator && m_dropIndicator->isVisible()) {
            m_dropIndicator->raise();
        }
        return;
    }

    if (Pane* previous = m_panes.value(m_activePane)) {
        previous->setActive(false);
    }

    m_activePane = paneId;
    if (Pane* active = m_panes.value(paneId)) {
        active->setActive(true);
        active->raise();
    }
    if (m_dropIndicator && m_dropIndicator->isVisible()) {
        m_dropIndicator->raise();
    }
    update();
}

void LayoutView::setFocusedPane(const QString& paneId)
{
    const QString wanted = m_panes.contains(paneId) ? paneId : QString();
    if (m_focusedPane == wanted) {
        return;
    }

    m_focusedPane = wanted;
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

bool LayoutView::decodeDropNewChat(const QMimeData* mimeData) const
{
    if (!mimeData || !mimeData->hasFormat(new_chat_drag::kMimeType)) {
        return false;
    }
    return new_chat_drag::decodeNewChat(mimeData->data(new_chat_drag::kMimeType));
}

bool LayoutView::decodeDropPane(const QMimeData* mimeData, QString* paneId) const
{
    if (!mimeData || !mimeData->hasFormat(pane_drag::kMimeType)) {
        return false;
    }

    QString decoded;
    if (!pane_drag::decodePaneId(mimeData->data(pane_drag::kMimeType), &decoded)) {
        return false;
    }
    if (paneId) {
        *paneId = decoded;
    }
    return true;
}

bool LayoutView::updateSideDropPreview(DropKind kind, qint64 channelId, const QPointF& position)
{
    if (m_tree.isEmpty()) {
        clearDropPreview();
        return false;
    }

    QString target;
    QRectF targetRect;

    if (!m_focusedPane.isEmpty()) {
        if (!m_panes.contains(m_focusedPane) || !m_tree.contains(m_focusedPane)) {
            clearDropPreview();
            return false;
        }
        target = m_focusedPane;
        targetRect = QRectF(rect());
        if (!targetRect.contains(position)) {
            clearDropPreview();
            return false;
        }
    } else {
        const QStringList panes = m_tree.sessions();
        for (const QString& paneId : panes) {
            if (!m_panes.contains(paneId)) {
                continue;
            }
            const QRectF paneRect = m_tree.rectFor(paneId, QRectF(rect()));
            if (paneRect.contains(position)) {
                target = paneId;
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

    m_dropKind = kind;
    m_dropSourcePane.clear();
    m_dropTargetPane = target;
    m_dropSide = side;
    m_dropZone.reset();

    // An already-open channel still accepts the drop (to focus its pane) but
    // must not suggest that a new split will be created.
    if (kind == DropKind::Channel && m_channelInsertValidator
        && !m_channelInsertValidator(channelId)) {
        m_dropIndicator->hide();
        setDropOverlayActive(false);
        return true;
    }

    const QRectF preview = dropPreviewRect(targetRect, *side).adjusted(2.0, 2.0, -2.0, -2.0);
    if (preview.isEmpty()) {
        clearDropPreview();
        return false;
    }

    static_cast<DropIndicator*>(m_dropIndicator)->setMode(DropIndicator::Mode::Insert);
    m_dropIndicator->setGeometry(preview.toAlignedRect());
    setDropOverlayActive(true);
    m_dropIndicator->show();
    m_dropIndicator->raise();
    return true;
}

bool LayoutView::updateChannelDropPreview(qint64 channelId, const QPointF& position)
{
    return updateSideDropPreview(DropKind::Channel, channelId, position);
}

bool LayoutView::updateNewChatDropPreview(const QPointF& position)
{
    return updateSideDropPreview(DropKind::NewChat, 0, position);
}

bool LayoutView::updatePaneDropPreview(const QString& sourcePaneId, const QPointF& position)
{
    if (!m_focusedPane.isEmpty() || m_tree.isEmpty()
        || !m_tree.contains(sourcePaneId) || !m_panes.contains(sourcePaneId)) {
        clearDropPreview();
        return false;
    }

    QString target;
    QRectF targetRect;
    const QStringList panes = m_tree.sessions();
    for (const QString& paneId : panes) {
        if (paneId == sourcePaneId || !m_panes.contains(paneId)) {
            continue;
        }
        const QRectF paneRect = m_tree.rectFor(paneId, QRectF(rect()));
        if (paneRect.contains(position)) {
            target = paneId;
            targetRect = paneRect;
            break;
        }
    }
    if (target.isEmpty()) {
        clearDropPreview();
        return false;
    }

    const std::optional<LayoutTree::DropZone> zone =
        LayoutTree::moveZoneForPoint(targetRect, position);
    if (!zone) {
        clearDropPreview();
        return false;
    }

    QRectF preview;
    DropIndicator::Mode mode = DropIndicator::Mode::Insert;
    if (*zone == LayoutTree::DropZone::Center) {
        preview = targetRect;
        mode = DropIndicator::Mode::Swap;
    } else {
        const std::optional<LayoutTree::Side> side = sideForZone(*zone);
        if (!side) {
            clearDropPreview();
            return false;
        }
        preview = dropPreviewRect(targetRect, *side);
    }
    preview = preview.adjusted(2.0, 2.0, -2.0, -2.0);
    if (preview.isEmpty()) {
        clearDropPreview();
        return false;
    }

    m_dropKind = DropKind::Pane;
    m_dropSourcePane = sourcePaneId;
    m_dropTargetPane = target;
    m_dropSide.reset();
    m_dropZone = zone;

    static_cast<DropIndicator*>(m_dropIndicator)->setMode(mode);
    m_dropIndicator->setGeometry(preview.toAlignedRect());
    setDropOverlayActive(true);
    m_dropIndicator->show();
    m_dropIndicator->raise();
    return true;
}

void LayoutView::setDropOverlayActive(bool active)
{
    if (m_dropOverlayActive == active) {
        return;
    }
    m_dropOverlayActive = active;
    for (Pane* pane : std::as_const(m_panes)) {
        if (pane) {
            pane->setDropPreviewActive(active);
        }
    }
}

void LayoutView::clearDropPreview()
{
    if (m_dropIndicator) {
        m_dropIndicator->hide();
    }
    setDropOverlayActive(false);
    m_dropKind = DropKind::None;
    m_dropSourcePane.clear();
    m_dropTargetPane.clear();
    m_dropSide.reset();
    m_dropZone.reset();
}

void LayoutView::dragEnterEvent(QDragEnterEvent* event)
{
    qint64 channelId = 0;
    if (decodeDropChannel(event->mimeData(), &channelId)) {
        if (m_tree.isEmpty()) {
            clearDropPreview();
            event->ignore();
            return;
        }
        // Accepting the enter keeps LayoutView as the drop target so moves
        // keep arriving even if the pointer starts in a splitter gap.
        updateChannelDropPreview(channelId, event->position());
        event->acceptProposedAction();
        return;
    }

    if (decodeDropNewChat(event->mimeData())) {
        if (m_tree.isEmpty()) {
            clearDropPreview();
            event->ignore();
            return;
        }
        updateNewChatDropPreview(event->position());
        event->acceptProposedAction();
        return;
    }

    QString sourcePaneId;
    if (decodeDropPane(event->mimeData(), &sourcePaneId)) {
        if (!m_focusedPane.isEmpty() || !m_tree.contains(sourcePaneId)
            || !m_panes.contains(sourcePaneId)) {
            clearDropPreview();
            event->ignore();
            return;
        }
        // Keep receiving moves while over the source itself or a gap; only a
        // valid other pane accepts the move and the drop.
        updatePaneDropPreview(sourcePaneId, event->position());
        event->acceptProposedAction();
        return;
    }

    clearDropPreview();
    event->ignore();
}

void LayoutView::dragMoveEvent(QDragMoveEvent* event)
{
    qint64 channelId = 0;
    if (decodeDropChannel(event->mimeData(), &channelId)) {
        if (!updateChannelDropPreview(channelId, event->position())) {
            clearDropPreview();
            event->ignore();
            return;
        }
        event->acceptProposedAction();
        return;
    }

    if (decodeDropNewChat(event->mimeData())) {
        if (!updateNewChatDropPreview(event->position())) {
            clearDropPreview();
            event->ignore();
            return;
        }
        event->acceptProposedAction();
        return;
    }

    QString sourcePaneId;
    if (decodeDropPane(event->mimeData(), &sourcePaneId)) {
        if (!updatePaneDropPreview(sourcePaneId, event->position())) {
            clearDropPreview();
            event->ignore();
            return;
        }
        event->acceptProposedAction();
        return;
    }

    clearDropPreview();
    event->ignore();
}

void LayoutView::dragLeaveEvent(QDragLeaveEvent* event)
{
    clearDropPreview();
    event->accept();
}

void LayoutView::dropEvent(QDropEvent* event)
{
    qint64 channelId = 0;
    if (decodeDropChannel(event->mimeData(), &channelId)) {
        if (!updateChannelDropPreview(channelId, event->position())
            || m_dropKind != DropKind::Channel || m_dropTargetPane.isEmpty()
            || !m_dropSide) {
            clearDropPreview();
            event->ignore();
            return;
        }

        const QString targetPaneId = m_dropTargetPane;
        const LayoutTree::Side side = *m_dropSide;
        clearDropPreview();

        event->setDropAction(Qt::CopyAction);
        event->accept();
        emit channelDropRequested(channelId, targetPaneId, side);
        return;
    }

    if (decodeDropNewChat(event->mimeData())) {
        if (!updateNewChatDropPreview(event->position())
            || m_dropKind != DropKind::NewChat || m_dropTargetPane.isEmpty() || !m_dropSide) {
            clearDropPreview();
            event->ignore();
            return;
        }

        const QString targetPaneId = m_dropTargetPane;
        const LayoutTree::Side side = *m_dropSide;
        clearDropPreview();

        event->setDropAction(Qt::CopyAction);
        event->accept();
        emit newChatDropRequested(targetPaneId, side);
        return;
    }

    QString sourcePaneId;
    if (decodeDropPane(event->mimeData(), &sourcePaneId)) {
        if (!updatePaneDropPreview(sourcePaneId, event->position())
            || m_dropKind != DropKind::Pane || m_dropSourcePane != sourcePaneId
            || m_dropTargetPane.isEmpty() || !m_dropZone) {
            clearDropPreview();
            event->ignore();
            return;
        }

        const QString targetPaneId = m_dropTargetPane;
        const LayoutTree::DropZone zone = *m_dropZone;
        clearDropPreview();

        bool changed = false;
        if (zone == LayoutTree::DropZone::Center) {
            changed = m_tree.swap(sourcePaneId, targetPaneId);
        } else {
            const std::optional<LayoutTree::Side> side = sideForZone(zone);
            changed = side && m_tree.moveToSide(sourcePaneId, targetPaneId, *side);
        }
        if (!changed) {
            event->ignore();
            return;
        }

        setActivePane(sourcePaneId);
        relayout();
        update();
        event->setDropAction(Qt::MoveAction);
        event->accept();
        return;
    }

    clearDropPreview();
    event->ignore();
}

void LayoutView::relayout()
{
    clearDropPreview();

    if (!m_focusedPane.isEmpty()
        && (!m_panes.contains(m_focusedPane) || !m_tree.contains(m_focusedPane))) {
        m_focusedPane.clear();
    }

    if (!m_focusedPane.isEmpty()) {
        // One pane covers the workspace; the other panes stay alive (decoding
        // and audio continue) but are not drawn or laid out.
        m_splitLines.clear();
        const QStringList panes = m_tree.sessions();
        for (const QString& paneId : panes) {
            Pane* pane = m_panes.value(paneId);
            if (!pane) {
                continue;
            }
            if (paneId == m_focusedPane) {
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
    const QStringList panes = m_tree.sessions();
    for (const QString& paneId : panes) {
        Pane* pane = m_panes.value(paneId);
        if (!pane) {
            continue;
        }
        const QRectF geometry = m_tree.rectFor(paneId, QRectF(rect()));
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
