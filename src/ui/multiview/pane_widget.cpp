#include "ui/multiview/pane_widget.h"

#include "core/player/player_manager.h"
#include "core/player/player_session.h"
#include "players/mpv/mpv_backend.h"
#include "players/mpv/mpv_render_widget.h"

#include <QComboBox>
#include <QEvent>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QSignalBlocker>
#include <QSlider>
#include <QStyle>
#include <QVBoxLayout>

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
        "QFrame#paneWidget[active=\"true\"] { border: 2px solid #3d7eff; }"
        "QPushButton { padding: 2px 8px; }"));

    auto* outer = new QVBoxLayout(this);
    outer->setContentsMargins(0, 0, 0, 0);
    outer->setSpacing(0);

    m_videoArea = new QWidget(this);
    m_videoArea->setStyleSheet(QStringLiteral("background: black;"));
    auto* videoLayout = new QGridLayout(m_videoArea);
    videoLayout->setContentsMargins(0, 0, 0, 0);
    videoLayout->setSpacing(0);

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

    m_retryButton = new QPushButton(QStringLiteral("Retry"), m_statusOverlay);
    m_retryButton->setVisible(false);

    overlayLayout->addWidget(m_statusText, 0, Qt::AlignCenter);
    overlayLayout->addWidget(m_retryButton, 0, Qt::AlignCenter);

    videoLayout->addWidget(m_statusOverlay, 0, 0);

    outer->addWidget(m_videoArea, 1);

    auto* controls = new QWidget(this);
    controls->setStyleSheet(QStringLiteral("background: #1b1e24;"));
    auto* controlsLayout = new QHBoxLayout(controls);
    controlsLayout->setContentsMargins(6, 4, 6, 4);
    controlsLayout->setSpacing(6);

    m_playButton = new QPushButton(QStringLiteral("Play"), controls);
    m_stopButton = new QPushButton(QStringLiteral("Stop"), controls);

    m_titleLabel = new QLabel(controls);
    m_titleLabel->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    m_titleLabel->setStyleSheet(QStringLiteral("color: #e6e8ec; font-weight: bold; background: transparent;"));

    m_stateLabel = new QLabel(controls);
    m_stateLabel->setStyleSheet(QStringLiteral("color: #9aa0ab; background: transparent;"));

    m_qualityCombo = new QComboBox(controls);
    m_qualityCombo->setMinimumContentsLength(8);
    m_qualityCombo->setToolTip(QStringLiteral("Stream quality"));

    m_muteButton = new QPushButton(QStringLiteral("Mute"), controls);
    m_muteButton->setCheckable(true);

    m_volumeSlider = new QSlider(Qt::Horizontal, controls);
    m_volumeSlider->setRange(0, 100);
    m_volumeSlider->setValue(100);
    m_volumeSlider->setFixedWidth(80);
    m_volumeSlider->setToolTip(QStringLiteral("Volume"));

    m_maximizeButton = new QPushButton(QStringLiteral("Maximize"), controls);
    m_maximizeButton->setToolTip(
        QStringLiteral("Fill the multi-view with this player, above the other players."));

    m_fullscreenButton = new QPushButton(QStringLiteral("Full screen"), controls);
    m_fullscreenButton->setToolTip(QStringLiteral("Show this player in screen-wide full screen."));

    m_disconnectButton = new QPushButton(QStringLiteral("Disconnect"), controls);
    m_disconnectButton->setStyleSheet(QStringLiteral("color: #ff6b6b;"));

    controlsLayout->addWidget(m_playButton);
    controlsLayout->addWidget(m_stopButton);
    controlsLayout->addWidget(m_titleLabel, 1);
    controlsLayout->addWidget(m_stateLabel);
    controlsLayout->addWidget(m_qualityCombo);
    controlsLayout->addWidget(m_muteButton);
    controlsLayout->addWidget(m_volumeSlider);
    controlsLayout->addWidget(m_maximizeButton);
    controlsLayout->addWidget(m_fullscreenButton);
    controlsLayout->addWidget(m_disconnectButton);

    outer->addWidget(controls);

    connect(m_playButton, &QPushButton::clicked, this, [this]() { m_manager.play(m_sessionId); });
    connect(m_stopButton, &QPushButton::clicked, this, [this]() { m_manager.stop(m_sessionId); });
    connect(m_retryButton, &QPushButton::clicked, this, [this]() { m_manager.retry(m_sessionId); });
    connect(m_disconnectButton, &QPushButton::clicked, this,
            [this]() { emit disconnectRequested(m_sessionId); });
    connect(m_maximizeButton, &QPushButton::clicked, this,
            [this]() { emit maximizeRequested(m_sessionId); });
    connect(m_fullscreenButton, &QPushButton::clicked, this,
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

    connect(m_muteButton, &QPushButton::toggled, this, [this](bool muted) {
        if (!m_updating) {
            m_manager.setMute(m_sessionId, muted);
        }
        m_muteButton->setText(muted ? QStringLiteral("Unmute") : QStringLiteral("Mute"));
    });

    m_videoArea->installEventFilter(this);
    m_statusOverlay->installEventFilter(this);
    m_statusText->installEventFilter(this);
}

void PaneWidget::ensureRenderSurface()
{
    if (m_render) {
        return;
    }

    IPlayerBackend* backend = m_manager.backend(m_sessionId);
    auto* mpv = dynamic_cast<MpvBackend*>(backend);
    if (!mpv || !mpv->handle()) {
        m_statusOverlay->raise();
        return;
    }

    auto* layout = qobject_cast<QGridLayout*>(m_videoArea->layout());
    m_render = new MpvRenderWidget(mpv->handle(), m_videoArea);
    layout->addWidget(m_render, 0, 0);
    m_render->show();
    m_render->installEventFilter(this);
    m_statusOverlay->raise();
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
    m_maximizeButton->setText(maximized ? QStringLiteral("Restore") : QStringLiteral("Maximize"));
    m_maximizeButton->setToolTip(maximized
        ? QStringLiteral("Return to the tiled multi-view layout.")
        : QStringLiteral("Fill the multi-view with this player, above the other players."));

    m_fullscreenButton->setText(fullscreen ? QStringLiteral("Exit full screen")
                                           : QStringLiteral("Full screen"));
    m_fullscreenButton->setToolTip(fullscreen
        ? QStringLiteral("Leave screen-wide full screen.")
        : QStringLiteral("Show this player in screen-wide full screen."));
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

    m_playButton->setEnabled(session->state == PlaybackState::Stopped
                             || session->state == PlaybackState::Paused
                             || session->state == PlaybackState::Error
                             || session->state == PlaybackState::Unavailable
                             || session->state == PlaybackState::Idle);
    m_stopButton->setEnabled(session->state == PlaybackState::Playing
                             || session->state == PlaybackState::Starting
                             || session->state == PlaybackState::Paused);
    m_qualityCombo->setEnabled(!session->stream.qualities.isEmpty()
                               && session->state != PlaybackState::Resolving);

    m_volumeSlider->setValue(session->volume);
    m_muteButton->setChecked(session->muted);
    m_muteButton->setText(session->muted ? QStringLiteral("Unmute") : QStringLiteral("Mute"));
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
        setStateMessage(QStringLiteral("Paused"), false);
        break;
    case PlaybackState::Stopped:
        setStateMessage(QStringLiteral("Stopped\nPress Play to resume."), false);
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
        m_statusOverlay->raise();
    }
}

bool PaneWidget::eventFilter(QObject* watched, QEvent* event)
{
    if (event->type() == QEvent::MouseButtonPress) {
        emit activated(m_sessionId);
    }
    return QFrame::eventFilter(watched, event);
}
