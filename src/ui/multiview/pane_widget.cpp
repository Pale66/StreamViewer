#include "ui/multiview/pane_widget.h"

#include "core/player/live_time.h"
#include "core/player/player_manager.h"
#include "core/player/player_session.h"
#include "core/player/session_drag.h"
#include "players/mpv/mpv_backend.h"
#include "players/mpv/mpv_render_widget.h"

#include <QAbstractItemView>
#include <QApplication>
#include <QComboBox>
#include <QCursor>
#include <QDrag>
#include <QEvent>
#include <QGridLayout>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QIcon>
#include <QLabel>
#include <QMimeData>
#include <QMouseEvent>
#include <QPainter>
#include <QPixmap>
#include <QScreen>
#include <QSignalBlocker>
#include <QSlider>
#include <QStyle>
#include <QTimer>
#include <QToolButton>
#include <QVBoxLayout>

namespace {

constexpr int kControlIconSize = 16;
constexpr int kOverlayIconSize = 22;
// How often the pointer position is checked to reveal or hide the control bar.
constexpr int kRevealPollIntervalMs = 100;
// The bar hides this long after the pointer leaves its area.
constexpr int kControlsHideDelayMs = 2000;
// Tolerance above the bar's top edge, so its first pixels still count as the
// bar area (the pane frame border and small height differences).
constexpr int kBarAreaSlack = 6;
// Gap between the quality flyout and the control bar it opens above.
constexpr int kQualityPopupGap = 2;

QColor controlIconColor()
{
    return QColor(0xd8, 0xdb, 0xe2);
}

// Recolors a style-provided glyph so it stays visible on the dark control bar.
QPixmap tintedStandardIcon(const QWidget* widget, QStyle::StandardPixmap standard, const QColor& color,
                           int size)
{
    QPixmap pixmap(size, size);
    pixmap.fill(Qt::transparent);

    const QPixmap source = widget->style()->standardIcon(standard, nullptr, widget).pixmap(QSize(size, size));
    QPainter painter(&pixmap);
    painter.drawPixmap(0, 0, source.scaled(size, size, Qt::KeepAspectRatio, Qt::SmoothTransformation));
    painter.setCompositionMode(QPainter::CompositionMode_SourceIn);
    painter.fillRect(pixmap.rect(), color);
    return pixmap;
}

QIcon standardControlIcon(const QWidget* widget, QStyle::StandardPixmap standard, const QColor& color)
{
    QIcon icon;
    for (int size : {16, 24, 32}) {
        icon.addPixmap(tintedStandardIcon(widget, standard, color, size));
    }
    return icon;
}

// Corner brackets for full screen; the exit variant pulls them toward the center.
QPixmap fullscreenPixmap(int size, const QColor& color, bool exit)
{
    QPixmap pixmap(size, size);
    pixmap.fill(Qt::transparent);

    QPainter painter(&pixmap);
    painter.setRenderHint(QPainter::Antialiasing, true);

    QPen pen(color);
    pen.setWidthF(size / 10.0);
    pen.setCapStyle(Qt::FlatCap);
    painter.setPen(pen);

    const qreal scale = static_cast<qreal>(size) / 16.0;
    const qreal inset = (exit ? 4.0 : 2.0) * scale;
    const qreal arm = 4.0 * scale;
    const qreal far = size - inset;
    const QPointF corners[4] = {{inset, inset}, {far, inset}, {inset, far}, {far, far}};
    const qreal horizontal[4] = {1, -1, 1, -1};
    const qreal vertical[4] = {1, 1, -1, -1};

    for (int i = 0; i < 4; ++i) {
        painter.drawLine(corners[i], QPointF(corners[i].x() + horizontal[i] * arm, corners[i].y()));
        painter.drawLine(corners[i], QPointF(corners[i].x(), corners[i].y() + vertical[i] * arm));
    }
    return pixmap;
}

QIcon fullscreenIcon(const QColor& color, bool exit)
{
    QIcon icon;
    for (int size : {16, 24, 32}) {
        icon.addPixmap(fullscreenPixmap(size, color, exit));
    }
    return icon;
}

QToolButton* createControlButton(QWidget* parent, const QString& name, const QIcon& icon,
                                 const QString& tooltip)
{
    auto* button = new QToolButton(parent);
    button->setIcon(icon);
    button->setIconSize(QSize(kControlIconSize, kControlIconSize));
    button->setToolButtonStyle(Qt::ToolButtonIconOnly);
    button->setAutoRaise(true);
    button->setFixedSize(28, 26);
    button->setAccessibleName(name);
    button->setToolTip(tooltip);
    return button;
}

// Quality selector whose flyout opens upward: the last item always sits just
// above the pane control bar, so the list can never run off the bottom of the
// screen and never hides the control it belongs to.
class QualityComboBox final : public QComboBox
{
public:
    QualityComboBox(QWidget* anchor, QWidget* parent)
        : QComboBox(parent)
        , m_anchor(anchor)
    {
    }

    void showPopup() override
    {
        QComboBox::showPopup();

        QAbstractItemView* popupView = view();
        QWidget* popup = popupView ? popupView->window() : nullptr;
        if (!popup || popup == this || !m_anchor) {
            return;
        }

        const QRect anchorRect(m_anchor->mapToGlobal(QPoint(0, 0)), m_anchor->size());
        const QScreen* popupScreen = QGuiApplication::screenAt(anchorRect.center());
        if (!popupScreen) {
            popupScreen = screen();
        }
        const QRect available = popupScreen ? popupScreen->availableGeometry() : QRect();

        QRect popupRect = popup->geometry();
        const int comboLeft = mapToGlobal(QPoint(0, 0)).x();
        // Bottom-anchored above the bar, then clamped so nothing leaves the screen.
        int top = anchorRect.top() - kQualityPopupGap - popupRect.height();
        int left = comboLeft;
        if (available.isValid()) {
            const int maxTop = qMax(available.top(), available.bottom() - popupRect.height() + 1);
            const int maxLeft = qMax(available.left(), available.right() - popupRect.width() + 1);
            top = qBound(available.top(), top, maxTop);
            left = qBound(available.left(), left, maxLeft);
        }

        popupRect.moveTo(left, top);
        popup->setGeometry(popupRect);
    }

private:
    QWidget* m_anchor = nullptr;
};

// A small name badge follows the pointer while an existing pane is dragged.
QPixmap makePaneDragPixmap(const QString& displayName)
{
    QFont font;
    font.setBold(true);
    font.setPointSize(9);
    const QFontMetrics metrics(font);
    const QString text = metrics.elidedText(displayName, Qt::ElideRight, 180);
    const QSize size(qBound(80, metrics.horizontalAdvance(text) + 28, 220), 34);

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

PaneWidget::PaneWidget(const QString& sessionId, PlayerManager& manager, QWidget* parent)
    : QFrame(parent)
    , m_manager(manager)
    , m_sessionId(sessionId)
{
    if (const PlayerSession* session = m_manager.session(sessionId)) {
        m_channel = session->channel;
    }

    buildUi();
    ensureRenderSurface();
    connect(&m_manager, &PlayerManager::sessionDvrChanged, this, [this](const QString& sessionId) {
        if (sessionId == m_sessionId) {
            updateDvrControls();
        }
    });
    refresh();
}

PaneWidget::~PaneWidget()
{
    if (m_cursorHidden) {
        unsetCursor();
    }
    releaseRenderSurface();
}

void PaneWidget::buildUi()
{
    setObjectName(QStringLiteral("paneWidget"));
    setFrameShape(QFrame::NoFrame);
    setStyleSheet(QStringLiteral(
        "QFrame#paneWidget { background: #101114; border: 2px solid #2a2e36; }"
        "QToolButton { background: transparent; border: 1px solid transparent; border-radius: 3px; }"
        "QToolButton:hover:!disabled { background: #262b34; border-color: #3a404c; }"
        "QToolButton:pressed { background: #333a46; }"
        "QToolButton:checked { background: #2f4d80; border-color: #3d7eff; }"));

    auto* outer = new QVBoxLayout(this);
    outer->setContentsMargins(0, 0, 0, 0);
    outer->setSpacing(0);

    m_videoArea = new QWidget(this);
    m_videoArea->setObjectName(QStringLiteral("paneVideoArea"));
    m_videoArea->setStyleSheet(QStringLiteral("QWidget#paneVideoArea { background: black; }"));
    auto* videoLayout = new QGridLayout(m_videoArea);
    videoLayout->setContentsMargins(0, 0, 0, 0);
    videoLayout->setSpacing(0);

    m_controls = new QWidget(m_videoArea);
    m_controls->setObjectName(QStringLiteral("paneControls"));
    m_controls->setStyleSheet(QStringLiteral("QWidget#paneControls { background: rgba(16, 18, 22, 205); }"));
    m_controls->setAttribute(Qt::WA_StyledBackground, true);
    m_controls->setVisible(false);
    QWidget* controls = m_controls;

    m_statusOverlay = new QWidget(m_videoArea);
    m_statusOverlay->setStyleSheet(QStringLiteral("background: rgba(10, 12, 16, 200);"));
    auto* overlayLayout = new QVBoxLayout(m_statusOverlay);
    overlayLayout->setAlignment(Qt::AlignCenter);
    overlayLayout->setSpacing(10);

    m_statusText = new QLabel(m_statusOverlay);
    m_statusText->setAlignment(Qt::AlignCenter);
    m_statusText->setWordWrap(true);
    m_statusText->setStyleSheet(QStringLiteral("color: #d8dbe2; font-size: 13px; background: transparent;"));
    m_statusText->setMaximumWidth(520);

    m_retryButton = new QToolButton(m_statusOverlay);
    m_retryButton->setIcon(standardControlIcon(this, QStyle::SP_BrowserReload, controlIconColor()));
    m_retryButton->setIconSize(QSize(kOverlayIconSize, kOverlayIconSize));
    m_retryButton->setToolButtonStyle(Qt::ToolButtonIconOnly);
    m_retryButton->setFixedSize(36, 36);
    m_retryButton->setAccessibleName(QStringLiteral("Retry"));
    m_retryButton->setToolTip(QStringLiteral("Retry this stream"));
    m_retryButton->setVisible(false);

    overlayLayout->addWidget(m_statusText, 0, Qt::AlignCenter);
    overlayLayout->addWidget(m_retryButton, 0, Qt::AlignCenter);

    videoLayout->addWidget(m_statusOverlay, 0, 0);

    outer->addWidget(m_videoArea, 1);

    auto* controlsLayout = new QVBoxLayout(controls);
    controlsLayout->setContentsMargins(6, 4, 6, 4);
    controlsLayout->setSpacing(2);

    m_dvrRow = new QWidget(controls);
    m_dvrRow->setObjectName(QStringLiteral("dvrRow"));
    m_dvrRow->setVisible(false);
    auto* dvrLayout = new QHBoxLayout(m_dvrRow);
    dvrLayout->setContentsMargins(0, 0, 0, 0);
    dvrLayout->setSpacing(6);

    m_seekSlider = new QSlider(Qt::Horizontal, m_dvrRow);
    m_seekSlider->setRange(0, 0);
    m_seekSlider->setAccessibleName(QStringLiteral("DVR position"));
    m_seekSlider->setToolTip(QStringLiteral("Seek within the recorded buffer"));
    m_seekSlider->setStyleSheet(QStringLiteral(
        "QSlider::groove:horizontal { height: 4px; background: #39404c; border-radius: 2px; }"
        "QSlider::sub-page:horizontal { background: #3d7eff; border-radius: 2px; }"
        "QSlider::handle:horizontal { width: 12px; margin: -4px 0; border-radius: 6px; background: #e6e8ec; }"
        "QSlider::handle:horizontal:hover { background: #ffffff; }"));
    m_seekPositionLabel = new QLabel(m_dvrRow);
    m_seekPositionLabel->setMinimumWidth(48);
    m_seekPositionLabel->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    m_seekPositionLabel->setStyleSheet(QStringLiteral("background: transparent; font-weight: bold;"));
    m_goLiveButton = new QToolButton(m_dvrRow);
    m_goLiveButton->setText(QStringLiteral("Go Live"));
    m_goLiveButton->setAccessibleName(QStringLiteral("Go live"));
    m_goLiveButton->setToolTip(QStringLiteral("Return to the live edge"));
    m_goLiveButton->setToolButtonStyle(Qt::ToolButtonTextOnly);
    m_goLiveButton->setStyleSheet(QStringLiteral(
        "QToolButton { color: #e6e8ec; padding: 1px 7px; }"
        "QToolButton:hover { border-color: #37d67a; }"));
    m_goLiveButton->setVisible(false);
    m_dvrNoticeLabel = new QLabel(m_dvrRow);
    m_dvrNoticeLabel->setStyleSheet(QStringLiteral("color: #f2b84b; background: transparent;"));
    m_dvrNoticeLabel->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    m_dvrNoticeLabel->setVisible(false);

    dvrLayout->addWidget(m_seekSlider, 1);
    dvrLayout->addWidget(m_seekPositionLabel);
    dvrLayout->addWidget(m_goLiveButton);
    dvrLayout->addWidget(m_dvrNoticeLabel, 1);
    controlsLayout->addWidget(m_dvrRow);

    auto* buttonsRow = new QWidget(controls);
    auto* buttonsLayout = new QHBoxLayout(buttonsRow);
    buttonsLayout->setContentsMargins(0, 0, 0, 0);
    buttonsLayout->setSpacing(6);

    m_playButton = createControlButton(controls, QStringLiteral("Play"),
                                       standardControlIcon(this, QStyle::SP_MediaPlay, controlIconColor()),
                                       QStringLiteral("Play or resume this stream"));
    m_pauseButton = createControlButton(controls, QStringLiteral("Pause"),
                                        standardControlIcon(this, QStyle::SP_MediaPause, controlIconColor()),
                                        QStringLiteral("Pause this stream and keep the pane"));
    m_pauseButton->setVisible(false);
    m_stopButton = createControlButton(controls, QStringLiteral("Stop"),
                                       standardControlIcon(this, QStyle::SP_MediaStop, controlIconColor()),
                                       QStringLiteral("Stop this stream completely but keep the pane"));
    m_restartButton = createControlButton(controls, QStringLiteral("Restart"),
                                          standardControlIcon(this, QStyle::SP_BrowserReload, controlIconColor()),
                                          QStringLiteral("Restart this stream from the beginning"));

    m_titleLabel = new QLabel(controls);
    m_titleLabel->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    m_titleLabel->setStyleSheet(QStringLiteral("color: #e6e8ec; font-weight: bold; background: transparent;"));

    m_uptimeLabel = new QLabel(controls);
    m_uptimeLabel->setStyleSheet(
        QStringLiteral("color: #37d67a; font-weight: bold; background: transparent;"));
    m_uptimeLabel->setVisible(false);

    m_stateLabel = new QLabel(controls);
    m_stateLabel->setStyleSheet(QStringLiteral("color: #9aa0ab; background: transparent;"));

    m_qualityCombo = new QualityComboBox(controls /*popup anchor*/, controls);
    m_qualityCombo->setMinimumContentsLength(8);
    m_qualityCombo->setToolTip(QStringLiteral("Stream quality"));

    m_muteButton = createControlButton(controls, QStringLiteral("Mute"),
                                       standardControlIcon(this, QStyle::SP_MediaVolume, controlIconColor()),
                                       QStringLiteral("Mute this stream"));
    m_muteButton->setCheckable(true);

    m_volumeSlider = new QSlider(Qt::Horizontal, controls);
    m_volumeSlider->setRange(0, 100);
    m_volumeSlider->setValue(100);
    m_volumeSlider->setFixedWidth(80);
    m_volumeSlider->setToolTip(QStringLiteral("Volume"));

    m_maximizeButton = createControlButton(
        controls, QStringLiteral("Maximize"),
        standardControlIcon(this, QStyle::SP_TitleBarMaxButton, controlIconColor()),
        QStringLiteral("Maximize this player over the Player page."));

    m_fullscreenButton = createControlButton(controls, QStringLiteral("Full screen"),
                                             fullscreenIcon(controlIconColor(), false),
                                             QStringLiteral("Show this player in screen-wide full screen."));

    m_disconnectButton = createControlButton(
        controls, QStringLiteral("Disconnect"),
        standardControlIcon(this, QStyle::SP_DialogCloseButton, QColor(0xff, 0x6b, 0x6b)),
        QStringLiteral("Disconnect and close this pane"));

    buttonsLayout->addWidget(m_playButton);
    buttonsLayout->addWidget(m_pauseButton);
    buttonsLayout->addWidget(m_stopButton);
    buttonsLayout->addWidget(m_restartButton);
    buttonsLayout->addWidget(m_titleLabel, 1);
    buttonsLayout->addWidget(m_uptimeLabel);
    buttonsLayout->addWidget(m_stateLabel);
    buttonsLayout->addWidget(m_qualityCombo);
    buttonsLayout->addWidget(m_muteButton);
    buttonsLayout->addWidget(m_volumeSlider);
    buttonsLayout->addWidget(m_maximizeButton);
    buttonsLayout->addWidget(m_fullscreenButton);
    buttonsLayout->addWidget(m_disconnectButton);
    controlsLayout->addWidget(buttonsRow);

    videoLayout->addWidget(m_controls, 0, 0, Qt::AlignBottom);
    // The reveal area is exactly where the bar sits, so the pointer has to
    // reach the bottom strip of the pane to bring it back.
    m_barHeight = qMax(m_controls->sizeHint().height(), m_controls->minimumSizeHint().height());
    updateOverlayStacking();

    m_uptimeTimer = new QTimer(this);
    m_uptimeTimer->setInterval(1000);
    connect(m_uptimeTimer, &QTimer::timeout, this, &PaneWidget::updateUptime);

    connect(m_playButton, &QToolButton::clicked, this, [this]() { m_manager.play(m_sessionId); });
    connect(m_pauseButton, &QToolButton::clicked, this, [this]() { m_manager.pause(m_sessionId); });
    connect(m_stopButton, &QToolButton::clicked, this, [this]() { m_manager.stop(m_sessionId); });
    connect(m_restartButton, &QToolButton::clicked, this, [this]() { m_manager.restart(m_sessionId); });
    connect(m_retryButton, &QToolButton::clicked, this, [this]() { m_manager.retry(m_sessionId); });
    connect(m_disconnectButton, &QToolButton::clicked, this,
            [this]() { emit disconnectRequested(m_sessionId); });
    connect(m_maximizeButton, &QToolButton::clicked, this,
            [this]() { emit maximizeRequested(m_sessionId); });
    connect(m_fullscreenButton, &QToolButton::clicked, this,
            [this]() { emit fullscreenRequested(m_sessionId); });

    connect(m_qualityCombo, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this](int index) {
        if (m_updating || index < 0) {
            return;
        }
        const QString qualityId = m_qualityCombo->itemData(index).toString();
        if (!qualityId.isEmpty()) {
            m_manager.setQuality(m_sessionId, qualityId);
        }
    });

    connect(m_volumeSlider, &QSlider::valueChanged, this, [this](int value) {
        if (!m_updating) {
            m_manager.setVolume(m_sessionId, value);
        }
    });

    connect(m_seekSlider, &QSlider::valueChanged, this, [this](int value) {
        if (m_updating) {
            return;
        }
        updateSeekPositionLabel(value);
        if (!m_seekSlider->isSliderDown()) {
            commitDvrSeek(value);
        }
    });
    connect(m_seekSlider, &QSlider::sliderReleased, this, [this]() {
        commitDvrSeek(m_seekSlider->value());
    });
    connect(m_goLiveButton, &QToolButton::clicked, this, [this]() { m_manager.goLive(m_sessionId); });

    connect(m_muteButton, &QToolButton::toggled, this, [this](bool muted) {
        if (!m_updating) {
            m_manager.setMute(m_sessionId, muted);
        }
        updateMuteAppearance(muted);
    });

    m_revealTimer = new QTimer(this);
    m_revealTimer->setInterval(kRevealPollIntervalMs);
    connect(m_revealTimer, &QTimer::timeout, this, &PaneWidget::updateControlsVisibility);

    m_cursorIdleTimer.start();
    m_lastCursorPos = QCursor::pos();

    installClickFilters(m_videoArea);
}

void PaneWidget::ensureRenderSurface()
{
    if (m_render) {
        return;
    }

    IPlayerBackend* backend = m_manager.backend(m_sessionId);
    auto* mpv = dynamic_cast<MpvBackend*>(backend);
    if (!mpv || !mpv->handle()) {
        updateOverlayStacking();
        return;
    }

    auto* layout = qobject_cast<QGridLayout*>(m_videoArea->layout());
    m_render = new MpvRenderWidget(mpv->handle(), m_videoArea);
    layout->addWidget(m_render, 0, 0);
    m_render->show();
    m_render->installEventFilter(this);
    updateOverlayStacking();
}

// Presses anywhere in the video area activate the pane; the filters make sure
// clicks on the render surface and on the overlays are not lost.
void PaneWidget::installClickFilters(QWidget* widget)
{
    if (!widget) {
        return;
    }
    widget->installEventFilter(this);
    const auto children = widget->findChildren<QWidget*>(QString(), Qt::FindDirectChildrenOnly);
    for (QWidget* child : children) {
        installClickFilters(child);
    }
}

// The render surface and the status overlay are raised when they appear; the
// control bar has to stay above both.
void PaneWidget::updateOverlayStacking()
{
    m_statusOverlay->raise();
    m_controls->raise();
}

// The bar belongs to the bottom strip of the pane: it is shown while the
// pointer is over that strip and hides once the pointer has been away for a
// couple of seconds. Polling the pointer keeps both directions symmetric, which
// widget enter/leave events cannot do reliably for an overlay.
void PaneWidget::updateControlsVisibility()
{
    if (!isVisible()) {
        return;
    }

    const int barHeight = m_controls->height() > 0 ? m_controls->height() : m_barHeight;
    const QPoint cursor = QCursor::pos();
    if (cursor != m_lastCursorPos) {
        m_lastCursorPos = cursor;
        m_cursorIdleTimer.restart();
    }
    const QPoint local = mapFromGlobal(cursor);
    const bool insideBarArea = rect().contains(local) && local.y() >= height() - barHeight - kBarAreaSlack;

    if (insideBarArea) {
        m_outsideTimer.invalidate();
        setControlsVisible(true);
        updateCursorVisibility();
        return;
    }

    // An open quality list, an active seek drag, or keyboard focus inside the
    // bar keeps it on screen; the countdown starts over once it is released.
    QWidget* focus = QApplication::focusWidget();
    const bool focusInControls = focus && (focus == m_controls || m_controls->isAncestorOf(focus));
    if (QApplication::activePopupWidget() || focusInControls || m_seekSlider->isSliderDown()
        || !m_controls->isVisible()) {
        m_outsideTimer.invalidate();
        updateCursorVisibility();
        return;
    }

    if (!m_outsideTimer.isValid()) {
        m_outsideTimer.start();
    }
    if (m_outsideTimer.elapsed() >= kControlsHideDelayMs) {
        setControlsVisible(false);
        m_outsideTimer.invalidate();
    }
    updateCursorVisibility();
}

void PaneWidget::setControlsVisible(bool visible)
{
    if (m_controls->isVisible() == visible) {
        return;
    }
    m_controls->setVisible(visible);
    if (visible) {
        m_controls->raise();
    }
    updateCursorVisibility();
}

// In screen-wide full screen the pointer disappears once it has been still for
// a moment and the bar is not showing, so the picture stays clean.
void PaneWidget::updateCursorVisibility()
{
    const bool hide = m_fullscreen && !m_controls->isVisible()
        && m_cursorIdleTimer.elapsed() >= kControlsHideDelayMs;
    if (hide == m_cursorHidden) {
        return;
    }
    m_cursorHidden = hide;
    if (hide) {
        setCursor(Qt::BlankCursor);
    } else {
        unsetCursor();
    }
}

void PaneWidget::releaseRenderSurface()
{
    if (!m_render) {
        return;
    }
    m_render->releaseContext();
    delete m_render;
    m_render = nullptr;
}

void PaneWidget::setActive(bool active)
{
    if (m_active == active) {
        return;
    }
    m_active = active;
    setProperty("active", active);
    style()->unpolish(this);
    style()->polish(this);
    update();
}

void PaneWidget::setFocusState(bool maximized, bool fullscreen)
{
    m_maximizeButton->setIcon(
        standardControlIcon(this, maximized ? QStyle::SP_TitleBarNormalButton : QStyle::SP_TitleBarMaxButton,
                            controlIconColor()));
    m_maximizeButton->setAccessibleName(maximized ? QStringLiteral("Restore")
                                                  : QStringLiteral("Maximize"));
    m_maximizeButton->setToolTip(maximized
        ? QStringLiteral("Return to the tiled Player layout.")
        : QStringLiteral("Maximize this player over the Player page."));

    m_fullscreenButton->setIcon(fullscreenIcon(controlIconColor(), fullscreen));
    m_fullscreenButton->setAccessibleName(fullscreen ? QStringLiteral("Exit full screen")
                                                     : QStringLiteral("Full screen"));
    m_fullscreenButton->setToolTip(fullscreen
        ? QStringLiteral("Leave screen-wide full screen.")
        : QStringLiteral("Show this player in screen-wide full screen."));

    m_fullscreen = fullscreen;
    if (fullscreen) {
        m_lastCursorPos = QCursor::pos();
        m_cursorIdleTimer.restart();
    }
    updateCursorVisibility();
}

void PaneWidget::setDragEnabled(bool enabled)
{
    if (m_dragEnabled == enabled) {
        return;
    }
    m_dragEnabled = enabled;
    if (!enabled) {
        clearDragState();
    }
}

bool PaneWidget::isInteractiveControl(QWidget* widget) const
{
    if (!widget) {
        return false;
    }
    if (widget == m_controls || m_controls->isAncestorOf(widget)) {
        return true;
    }
    return widget == m_retryButton || m_retryButton->isAncestorOf(widget);
}

void PaneWidget::clearDragState()
{
    m_dragPending = false;
}

void PaneWidget::startDrag()
{
    m_dragPending = false;
    const QByteArray payload = session_drag::encodeSessionId(m_sessionId);
    if (payload.isEmpty()) {
        return;
    }

    auto* drag = new QDrag(this);
    auto* mime = new QMimeData();
    mime->setData(session_drag::kMimeType, payload);
    drag->setMimeData(mime);

    const QPixmap pixmap = makePaneDragPixmap(m_channel.displayName);
    drag->setPixmap(pixmap);
    drag->setHotSpot(pixmap.rect().center());
    drag->exec(Qt::MoveAction, Qt::MoveAction);
}

void PaneWidget::updateMuteAppearance(bool muted)
{
    m_muteButton->setIcon(standardControlIcon(
        this, muted ? QStyle::SP_MediaVolumeMuted : QStyle::SP_MediaVolume, controlIconColor()));
    m_muteButton->setAccessibleName(muted ? QStringLiteral("Unmute") : QStringLiteral("Mute"));
    m_muteButton->setToolTip(muted ? QStringLiteral("Unmute this stream")
                                   : QStringLiteral("Mute this stream"));
}

namespace {

QString formatDvrTime(double seconds)
{
    const int total = qMax(0, static_cast<int>(seconds + 0.5));
    const int hours = total / 3600;
    const int minutes = (total % 3600) / 60;
    const int remainder = total % 60;
    if (hours > 0) {
        return QStringLiteral("%1:%2:%3")
            .arg(hours)
            .arg(minutes, 2, 10, QLatin1Char('0'))
            .arg(remainder, 2, 10, QLatin1Char('0'));
    }
    return QStringLiteral("%1:%2").arg(minutes).arg(remainder, 2, 10, QLatin1Char('0'));
}

} // namespace

void PaneWidget::updateDvrControls()
{
    const PlayerSession* session = m_manager.session(m_sessionId);
    if (!session) {
        m_dvrRow->setVisible(false);
        return;
    }

    const DvrPlaybackState& dvr = session->dvr;
    const bool active = dvr.mode != DvrMode::Off;
    m_dvrRow->setVisible(active);
    if (!active) {
        m_barHeight = qMax(m_controls->sizeHint().height(), m_controls->minimumSizeHint().height());
        return;
    }

    const bool hasContent = dvr.available && dvr.rangeEnd > dvr.rangeStart;
    m_seekSlider->setEnabled(hasContent);
    m_seekPositionLabel->setVisible(hasContent);
    m_seekSlider->setVisible(hasContent);
    const bool separateBuffered = dvr.mode == DvrMode::Separate
        && (dvr.source == DvrSource::Buffer
            || (dvr.source == DvrSource::Direct && session->pendingResumePosition >= 0.0));
    m_goLiveButton->setVisible(separateBuffered || (dvr.mode == DvrMode::Buffer && dvr.behindLive));

    const QString notice = dvr.notice;
    m_dvrNoticeLabel->setText(notice);
    m_dvrNoticeLabel->setToolTip(notice);
    m_dvrNoticeLabel->setVisible(!notice.isEmpty());

    if (hasContent) {
        const int rangeStart = static_cast<int>(qMax(0.0, dvr.rangeStart) * 1000.0);
        const int rangeEnd = static_cast<int>(qMax(0.0, dvr.rangeEnd) * 1000.0);
        const int maxPosition = qMax(rangeStart, rangeEnd);
        m_updating = true;
        if (m_seekSlider->maximum() != maxPosition) {
            m_seekSlider->setRange(rangeStart, maxPosition);
        } else if (m_seekSlider->minimum() != rangeStart) {
            m_seekSlider->setMinimum(rangeStart);
        }
        if (!m_seekSlider->isSliderDown()) {
            m_seekSlider->setValue(qBound(rangeStart, static_cast<int>(dvr.position * 1000.0), maxPosition));
        }
        m_updating = false;

        const double position = m_seekSlider->value() / 1000.0;
        updateSeekPositionLabel(m_seekSlider->value());

        const QString rangeText = QStringLiteral("Buffered %1 to %2")
            .arg(formatDvrTime(dvr.rangeStart), formatDvrTime(dvr.rangeEnd));
        const double behind = qMax(0.0, dvr.rangeEnd - position);
        const QString behindText = dvr.behindLive && behind > 0.5
            ? QStringLiteral("%1 behind live").arg(formatDvrTime(behind))
            : QStringLiteral("at the recorded edge");
        m_seekSlider->setAccessibleDescription(QStringLiteral("%1, %2").arg(rangeText, behindText));
        m_seekSlider->setToolTip(QStringLiteral("%1 · %2").arg(rangeText, behindText));
    } else {
        m_seekSlider->setRange(0, 0);
        m_seekPositionLabel->setText(QString());
    }

    m_barHeight = qMax(m_controls->sizeHint().height(), m_controls->minimumSizeHint().height());
}

void PaneWidget::updateSeekPositionLabel(int sliderSeconds)
{
    const PlayerSession* session = m_manager.session(m_sessionId);
    if (!session) {
        return;
    }

    const DvrPlaybackState& dvr = session->dvr;
    const double position = sliderSeconds / 1000.0;
    const double behind = qMax(0.0, dvr.rangeEnd - position);
    if (dvr.behindLive && behind > 0.5) {
        m_seekPositionLabel->setText(QStringLiteral("%1 (−%2)")
                                         .arg(formatDvrTime(position), formatDvrTime(behind)));
        m_seekPositionLabel->setToolTip(
            QStringLiteral("%1 behind the recorded live edge").arg(formatDvrTime(behind)));
    } else {
        m_seekPositionLabel->setText(formatDvrTime(position));
        m_seekPositionLabel->setToolTip(QStringLiteral("Current recorded position"));
    }
    m_seekPositionLabel->setAccessibleName(
        QStringLiteral("DVR position %1").arg(formatDvrTime(position)));
}

void PaneWidget::commitDvrSeek(int sliderSeconds)
{
    const PlayerSession* session = m_manager.session(m_sessionId);
    if (!session || session->dvr.mode == DvrMode::Off || !session->dvr.available) {
        return;
    }
    m_manager.seekDvr(m_sessionId, sliderSeconds / 1000.0);
}

void PaneWidget::updateUptime()
{
    const PlayerSession* session = m_manager.session(m_sessionId);
    const QDateTime startedAt = session ? session->stream.startedAt : QDateTime();

    // The start time describes the broadcast that is currently loaded. It is
    // stale once playback was stopped or failed, so the label is hidden then.
    const bool hasBroadcast = session
        && (session->state == PlaybackState::Playing || session->state == PlaybackState::Paused
            || session->state == PlaybackState::Starting);
    const QString uptime = hasBroadcast
        ? live_time::formatUptime(startedAt, QDateTime::currentDateTimeUtc(), true)
        : QString();

    m_uptimeLabel->setVisible(!uptime.isEmpty());
    m_uptimeLabel->setText(uptime.isEmpty() ? QString() : QStringLiteral("LIVE %1").arg(uptime));

    if (!uptime.isEmpty() && isVisible()) {
        if (!m_uptimeTimer->isActive()) {
            m_uptimeTimer->start();
        }
    } else {
        m_uptimeTimer->stop();
    }
}

void PaneWidget::refresh()
{
    const PlayerSession* session = m_manager.session(m_sessionId);
    if (!session) {
        setStateMessage(QStringLiteral("Session closed."), false);
        return;
    }

    m_channel = session->channel;

    m_updating = true;
    m_titleLabel->setText(m_channel.displayName);
    m_titleLabel->setToolTip(session->stream.title.isEmpty() ? m_channel.canonicalUrl : session->stream.title);
    m_stateLabel->setText(playbackStateName(session->state));
    updateUptime();

    updateQualityChoices();

    const bool playing = session->state == PlaybackState::Playing;
    m_playButton->setVisible(!playing);
    m_pauseButton->setVisible(playing);

    m_playButton->setEnabled(session->state == PlaybackState::Stopped
                             || session->state == PlaybackState::Paused
                             || session->state == PlaybackState::Error
                             || session->state == PlaybackState::Unavailable
                             || session->state == PlaybackState::Idle);
    m_pauseButton->setEnabled(playing);
    m_stopButton->setEnabled(session->state == PlaybackState::Playing
                             || session->state == PlaybackState::Starting
                             || session->state == PlaybackState::Paused
                             || session->state == PlaybackState::Resolving);
    m_restartButton->setEnabled(session->state != PlaybackState::Resolving
                                && session->state != PlaybackState::Starting);
    m_qualityCombo->setEnabled(!session->stream.qualities.isEmpty()
                               && session->state != PlaybackState::Resolving);

    m_volumeSlider->setValue(session->volume);
    m_muteButton->setChecked(session->muted);
    updateMuteAppearance(session->muted);
    m_updating = false;

    switch (session->state) {
    case PlaybackState::Resolving:
        setStateMessage(QStringLiteral("Resolving stream…"), false);
        break;
    case PlaybackState::Starting:
        setStateMessage(QStringLiteral("Starting playback…"), false);
        break;
    case PlaybackState::Playing:
        setStateMessage(QString(), false);
        break;
    case PlaybackState::Paused:
        setStateMessage(QStringLiteral("Paused\nPress Play to resume."), false);
        break;
    case PlaybackState::Stopped:
        setStateMessage(QStringLiteral("Stopped\nPress Play to restart."), false);
        break;
    case PlaybackState::Error:
        setStateMessage(QStringLiteral("Playback error\n%1").arg(session->error), true);
        break;
    case PlaybackState::Unavailable:
        setStateMessage(QStringLiteral("Stream unavailable\n%1").arg(session->error), true);
        break;
    case PlaybackState::Idle:
        setStateMessage(QStringLiteral("Idle"), false);
        break;
    }

    updateDvrControls();
}

void PaneWidget::updateQualityChoices()
{
    const PlayerSession* session = m_manager.session(m_sessionId);
    if (!session) {
        return;
    }

    QStringList ids;
    for (const QualityOption& option : session->stream.qualities) {
        ids.append(option.id);
    }

    const bool needsRebuild = ids != m_lastQualityIds || m_qualityCombo->count() != ids.size();

    if (needsRebuild) {
        const QSignalBlocker blocker(m_qualityCombo);
        m_qualityCombo->clear();
        for (const QualityOption& option : session->stream.qualities) {
            m_qualityCombo->addItem(option.label, option.id);
        }
        m_lastQualityIds = ids;

        const int index = m_qualityCombo->findData(session->qualityId);
        if (index >= 0) {
            m_qualityCombo->setCurrentIndex(index);
        }
    } else {
        const int index = m_qualityCombo->findData(session->qualityId);
        if (index >= 0 && m_qualityCombo->currentIndex() != index) {
            const QSignalBlocker blocker(m_qualityCombo);
            m_qualityCombo->setCurrentIndex(index);
        }
    }
}

void PaneWidget::setStateMessage(const QString& message, bool showRetry)
{
    const bool visible = !message.isEmpty();
    m_statusText->setText(message);
    m_statusOverlay->setVisible(visible);
    m_retryButton->setVisible(visible && showRetry);
    if (visible) {
        updateOverlayStacking();
    }
}

bool PaneWidget::eventFilter(QObject* watched, QEvent* event)
{
    if (event->type() == QEvent::MouseButtonPress) {
        auto* mouse = static_cast<QMouseEvent*>(event);
        auto* widget = qobject_cast<QWidget*>(watched);
        const bool onControls = isInteractiveControl(widget);
        // The retry button lives outside the control bar, but still activates
        // the pane like any other press outside the bar.
        const bool controlsBar = widget && (widget == m_controls || m_controls->isAncestorOf(widget));
        if (!controlsBar) {
            emit activated(m_sessionId);
        }

        if (mouse->button() == Qt::LeftButton && m_dragEnabled && !onControls) {
            if (!m_dragPending) {
                m_dragPending = true;
                m_dragPressPosition = mouse->globalPosition().toPoint();
            }
        } else {
            clearDragState();
        }
    } else if (event->type() == QEvent::MouseMove && m_dragPending) {
        auto* mouse = static_cast<QMouseEvent*>(event);
        if (!m_dragEnabled || !mouse->buttons().testFlag(Qt::LeftButton)) {
            clearDragState();
        } else if ((mouse->globalPosition().toPoint() - m_dragPressPosition).manhattanLength()
                   >= QApplication::startDragDistance()) {
            startDrag();
            return true;
        }
    } else if (event->type() == QEvent::MouseButtonRelease && m_dragPending) {
        auto* mouse = static_cast<QMouseEvent*>(event);
        if (mouse->button() == Qt::LeftButton) {
            clearDragState();
        }
    }
    return QFrame::eventFilter(watched, event);
}

void PaneWidget::showEvent(QShowEvent* event)
{
    QFrame::showEvent(event);
    m_revealTimer->start();
    m_outsideTimer.invalidate();
    m_lastCursorPos = QCursor::pos();
    m_cursorIdleTimer.restart();
    updateUptime();
}

void PaneWidget::hideEvent(QHideEvent* event)
{
    QFrame::hideEvent(event);
    m_revealTimer->stop();
    m_uptimeTimer->stop();
    m_outsideTimer.invalidate();
    setControlsVisible(false);
    // A hidden pane is not under the pointer, so never leave a blank cursor set.
    if (m_cursorHidden) {
        m_cursorHidden = false;
        unsetCursor();
    }
}
