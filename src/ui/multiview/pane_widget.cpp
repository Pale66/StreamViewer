#include "ui/multiview/pane_widget.h"

#include "core/player/player_manager.h"
#include "core/player/player_session.h"
#include "players/mpv/mpv_backend.h"
#include "players/mpv/mpv_render_widget.h"

#include <QAbstractItemView>
#include <QApplication>
#include <QComboBox>
#include <QCursor>
#include <QEvent>
#include <QGridLayout>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QIcon>
#include <QLabel>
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
// Delay before the control bar hides after the pointer leaves it.
constexpr int kControlsHideDelayMs = 2000;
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
    refresh();
}

PaneWidget::~PaneWidget()
{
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

    // Transparent strip: it is the only way to notice the pointer reaching the
    // bottom edge while the control bar itself is hidden.
    m_hoverZone = new QWidget(m_videoArea);
    m_hoverZone->setObjectName(QStringLiteral("paneHoverZone"));
    m_hoverZone->setAutoFillBackground(false);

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

    auto* controlsLayout = new QHBoxLayout(controls);
    controlsLayout->setContentsMargins(6, 4, 6, 4);
    controlsLayout->setSpacing(6);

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

    controlsLayout->addWidget(m_playButton);
    controlsLayout->addWidget(m_pauseButton);
    controlsLayout->addWidget(m_stopButton);
    controlsLayout->addWidget(m_restartButton);
    controlsLayout->addWidget(m_titleLabel, 1);
    controlsLayout->addWidget(m_stateLabel);
    controlsLayout->addWidget(m_qualityCombo);
    controlsLayout->addWidget(m_muteButton);
    controlsLayout->addWidget(m_volumeSlider);
    controlsLayout->addWidget(m_maximizeButton);
    controlsLayout->addWidget(m_fullscreenButton);
    controlsLayout->addWidget(m_disconnectButton);

    videoLayout->addWidget(m_controls, 0, 0, Qt::AlignBottom);
    videoLayout->addWidget(m_hoverZone, 0, 0, Qt::AlignBottom);
    // The reveal strip covers exactly the bar, so revealing and hiding cannot
    // fight each other as the pointer crosses the edge.
    m_hoverZone->setFixedHeight(m_controls->sizeHint().height());
    updateOverlayStacking();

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

    connect(m_muteButton, &QToolButton::toggled, this, [this](bool muted) {
        if (!m_updating) {
            m_manager.setMute(m_sessionId, muted);
        }
        updateMuteAppearance(muted);
    });

    m_hideTimer = new QTimer(this);
    m_hideTimer->setSingleShot(true);
    m_hideTimer->setInterval(kControlsHideDelayMs);
    connect(m_hideTimer, &QTimer::timeout, this, &PaneWidget::hideControlsIfIdle);

    installHoverTracking(m_videoArea);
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

// Hover tracking has to reach every widget that can sit under the pointer:
// the pane frame itself never sees enter/leave because its children take them.
void PaneWidget::installHoverTracking(QWidget* widget)
{
    if (!widget) {
        return;
    }
    widget->installEventFilter(this);
    const auto children = widget->findChildren<QWidget*>(QString(), Qt::FindDirectChildrenOnly);
    for (QWidget* child : children) {
        installHoverTracking(child);
    }
}

// The render surface and the status overlay are raised when they appear; the
// reveal strip must stay above both and the bar above the strip.
void PaneWidget::updateOverlayStacking()
{
    m_statusOverlay->raise();
    m_hoverZone->raise();
    m_controls->raise();
}

void PaneWidget::showControls()
{
    m_hideTimer->stop();
    setControlsVisible(true);
}

void PaneWidget::scheduleControlsHide()
{
    m_hideTimer->start();
}

void PaneWidget::hideControlsIfIdle()
{
    // Never pull the bar away during a drag or from under an open popup; check
    // again later instead, so the bar still hides once that interaction ends.
    if (QApplication::mouseButtons() != Qt::NoButton || QApplication::activePopupWidget()) {
        m_hideTimer->start();
        return;
    }
    const QWidget* focus = QApplication::focusWidget();
    if (focus && (focus == m_controls || m_controls->isAncestorOf(focus))) {
        return;
    }
    const QPoint cursor = QCursor::pos();
    const QRect controlsRect(m_controls->mapToGlobal(QPoint(0, 0)), m_controls->size());
    if (controlsRect.contains(cursor)) {
        return;
    }
    setControlsVisible(false);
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
}

void PaneWidget::updateMuteAppearance(bool muted)
{
    m_muteButton->setIcon(standardControlIcon(
        this, muted ? QStyle::SP_MediaVolumeMuted : QStyle::SP_MediaVolume, controlIconColor()));
    m_muteButton->setAccessibleName(muted ? QStringLiteral("Unmute") : QStringLiteral("Mute"));
    m_muteButton->setToolTip(muted ? QStringLiteral("Unmute this stream")
                                   : QStringLiteral("Mute this stream"));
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
    auto* widget = qobject_cast<QWidget*>(watched);
    const bool onControls = widget && (widget == m_controls || m_controls->isAncestorOf(widget));
    const bool onHoverZone = widget && widget == m_hoverZone;

    switch (event->type()) {
    case QEvent::Enter:
        if (onControls || onHoverZone) {
            showControls();
        }
        break;
    case QEvent::Leave:
        if (onControls || onHoverZone) {
            scheduleControlsHide();
        }
        break;
    case QEvent::MouseButtonPress:
        if (!onControls) {
            emit activated(m_sessionId);
        }
        break;
    default:
        break;
    }
    return QFrame::eventFilter(watched, event);
}
