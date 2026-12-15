#include "ui/sidebar_toggle_button.h"

#include <QCursor>
#include <QEvent>
#include <QIcon>
#include <QPainter>
#include <QPen>
#include <QPixmap>
#include <QPropertyAnimation>
#include <QTimer>

namespace {

constexpr int kButtonSize = 36;
constexpr int kButtonMargin = 8;
// The hot zone is deliberately larger than the button so the pointer does not
// have to hit the button exactly to bring it back.
constexpr int kHotZoneWidth = 104;
constexpr int kHotZoneHeight = 72;
constexpr int kHideDelayMs = 2000;
constexpr int kSlideDurationMs = 180;
constexpr int kPointerPollMs = 100;

QIcon makeMenuIcon()
{
    QPixmap pixmap(36, 36);
    pixmap.fill(Qt::transparent);

    QPainter painter(&pixmap);
    painter.setRenderHint(QPainter::Antialiasing, true);
    QPen pen(QColor(0xe6, 0xe8, 0xec));
    pen.setWidthF(2.4);
    pen.setCapStyle(Qt::RoundCap);
    painter.setPen(pen);

    for (qreal y : {11.0, 18.0, 25.0}) {
        painter.drawLine(QPointF(8.0, y), QPointF(28.0, y));
    }
    return QIcon(pixmap);
}

} // namespace

SidebarToggleButton::SidebarToggleButton(QWidget* parent)
    : QToolButton(parent)
{
    setObjectName(QStringLiteral("sidebarToggleButton"));
    setFixedSize(kButtonSize, kButtonSize);
    setIcon(makeMenuIcon());
    setIconSize(QSize(18, 18));
    setCursor(Qt::PointingHandCursor);
    setToolTip(QStringLiteral("Show or hide the channel browser"));
    setAccessibleName(QStringLiteral("Toggle channel browser"));
    setStyleSheet(QStringLiteral(
        "QToolButton { background: rgba(16, 18, 22, 150); border: 1px solid rgba(255, 255, 255, 40);"
        " border-radius: 6px; }"
        "QToolButton:hover { background: rgba(32, 36, 44, 220); border-color: rgba(255, 255, 255, 80); }"
        "QToolButton:pressed { background: rgba(61, 126, 255, 200); border-color: #3d7eff; }"));

    m_slide = new QPropertyAnimation(this, "pos", this);
    m_slide->setDuration(kSlideDurationMs);
    m_slide->setEasingCurve(QEasingCurve::InOutCubic);
    connect(m_slide, &QPropertyAnimation::finished, this, [this]() {
        if (!m_desiredVisible) {
            hide();
        }
    });

    m_pointerTimer = new QTimer(this);
    m_pointerTimer->setInterval(kPointerPollMs);
    connect(m_pointerTimer, &QTimer::timeout, this, &SidebarToggleButton::updatePointer);

    m_hideTimer = new QTimer(this);
    m_hideTimer->setSingleShot(true);
    m_hideTimer->setInterval(kHideDelayMs);
    connect(m_hideTimer, &QTimer::timeout, this, &SidebarToggleButton::conceal);

    connect(this, &QToolButton::clicked, this, [this]() {
        if (m_available) {
            m_hideTimer->start();
        }
    });

    move(-width(), kButtonMargin);
    hide();
    if (parent) {
        parent->installEventFilter(this);
    }
}

void SidebarToggleButton::setAvailable(bool available)
{
    if (m_available == available) {
        return;
    }
    m_available = available;

    if (!available) {
        m_pointerTimer->stop();
        m_hideTimer->stop();
        m_slide->stop();
        m_desiredVisible = false;
        hide();
        return;
    }

    m_pointerTimer->start();
    if (parentWidget() && parentWidget()->isVisible()) {
        reveal();
        m_hideTimer->start();
    }
}

bool SidebarToggleButton::eventFilter(QObject* watched, QEvent* event)
{
    if (watched == parentWidget()) {
        if (event->type() == QEvent::Show && m_available) {
            m_pointerTimer->start();
            reveal();
            m_hideTimer->start();
        } else if (event->type() == QEvent::Hide && m_available) {
            m_pointerTimer->stop();
            m_hideTimer->stop();
            m_slide->stop();
            m_desiredVisible = false;
            hide();
        }
    }
    return QToolButton::eventFilter(watched, event);
}

void SidebarToggleButton::updatePointer()
{
    QWidget* host = parentWidget();
    if (!m_available || !host || !host->isVisible()) {
        return;
    }

    const QPoint local = host->mapFromGlobal(QCursor::pos());
    const QRect hotZone(0, 0, kHotZoneWidth, kHotZoneHeight);
    const QRect buttonRect(pos(), size());
    const bool insideZone = hotZone.contains(local);
    const bool overButton = isVisible() && buttonRect.contains(local);

    if (insideZone || overButton) {
        m_hideTimer->stop();
        if (!m_desiredVisible) {
            reveal();
        }
    } else if (m_desiredVisible && !m_hideTimer->isActive()) {
        m_hideTimer->start();
    }
}

void SidebarToggleButton::reveal()
{
    m_desiredVisible = true;
    m_slide->stop();

    if (!isVisible()) {
        move(-width(), kButtonMargin);
        show();
    }
    raise();

    const QPoint target(kButtonMargin, kButtonMargin);
    if (pos() == target) {
        return;
    }

    m_slide->setStartValue(pos());
    m_slide->setEndValue(target);
    m_slide->start();
}

void SidebarToggleButton::conceal()
{
    if (!isVisible()) {
        m_desiredVisible = false;
        return;
    }

    m_desiredVisible = false;
    m_slide->stop();

    const QPoint target(-width(), kButtonMargin);
    if (pos() == target) {
        hide();
        return;
    }

    m_slide->setStartValue(pos());
    m_slide->setEndValue(target);
    m_slide->start();
}
