#include "ui/channel_browser/new_chat_button.h"

#include "core/chat/chat_drag.h"

#include <QApplication>
#include <QDrag>
#include <QFontMetrics>
#include <QIcon>
#include <QMimeData>
#include <QMouseEvent>
#include <QPainter>
#include <QPixmap>

namespace {

QPixmap dragPixmap()
{
    const QString text = QStringLiteral("New chat");
    QFont font;
    font.setBold(true);
    font.setPointSize(9);
    const QFontMetrics metrics(font);
    const QSize size(qMax(96, metrics.horizontalAdvance(text) + 32), 34);

    QPixmap pixmap(size);
    pixmap.fill(Qt::transparent);

    QPainter painter(&pixmap);
    painter.setRenderHint(QPainter::Antialiasing, true);
    painter.setPen(QPen(QColor(0x3d, 0x7e, 0xff), 1.5));
    painter.setBrush(QColor(24, 26, 30, 225));
    painter.drawRoundedRect(QRectF(0.75, 0.75, size.width() - 1.5, size.height() - 1.5), 8.0, 8.0);

    painter.setFont(font);
    painter.setPen(QColor(0xe6, 0xe8, 0xec));
    painter.drawText(pixmap.rect(), Qt::AlignCenter, text);
    return pixmap;
}

} // namespace

NewChatButton::NewChatButton(QWidget* parent)
    : QToolButton(parent)
{
    setObjectName(QStringLiteral("newChatButton"));
    setText(QStringLiteral("New chat"));
    setToolTip(QStringLiteral("Create a new chat tile. Drag onto a pane to split it there."));
    setAccessibleName(QStringLiteral("New chat"));
    setAccessibleDescription(QStringLiteral(
        "Press to create a new chat tile, or drag onto a player pane to split it on that side."));
    setCursor(Qt::PointingHandCursor);
    setMinimumHeight(28);
    setFocusPolicy(Qt::StrongFocus);
    setStyleSheet(QStringLiteral(
        "QToolButton { background: #262a31; color: #e6e8ec; border: 1px solid #3a404c;"
        " border-radius: 4px; padding: 4px 12px; font-weight: bold; }"
        "QToolButton:hover { background: #2f3440; border-color: #3d7eff; }"
        "QToolButton:pressed { background: #3d7eff; border-color: #3d7eff; }"
        "QToolButton:disabled { background: #1c1f25; color: #6b7280; border-color: #2a2e36; }"));
}

void NewChatButton::mousePressEvent(QMouseEvent* event)
{
    if (event->button() == Qt::LeftButton) {
        m_pressed = true;
        m_dragStarted = false;
        m_pressGlobal = event->globalPosition().toPoint();
    }
    QToolButton::mousePressEvent(event);
}

void NewChatButton::mouseMoveEvent(QMouseEvent* event)
{
    if (m_pressed && !m_dragStarted && event->buttons().testFlag(Qt::LeftButton)
        && (event->globalPosition().toPoint() - m_pressGlobal).manhattanLength()
               >= QApplication::startDragDistance()) {
        m_pressed = false;
        m_dragStarted = true;
        setDown(false);
        startDrag();
        event->accept();
        return;
    }
    QToolButton::mouseMoveEvent(event);
}

void NewChatButton::mouseReleaseEvent(QMouseEvent* event)
{
    if (m_dragStarted && event->button() == Qt::LeftButton) {
        m_dragStarted = false;
        m_pressed = false;
        setDown(false);
        event->accept();
        return;
    }
    if (event->button() == Qt::LeftButton) {
        m_pressed = false;
    }
    QToolButton::mouseReleaseEvent(event);
}

void NewChatButton::startDrag()
{
    auto* drag = new QDrag(this);
    auto* mime = new QMimeData();
    mime->setData(new_chat_drag::kMimeType, new_chat_drag::encodeNewChat());
    drag->setMimeData(mime);

    const QPixmap pixmap = dragPixmap();
    drag->setPixmap(pixmap);
    drag->setHotSpot(pixmap.rect().center());
    drag->exec(Qt::CopyAction, Qt::CopyAction);
}
