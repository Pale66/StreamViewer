#pragma once

#include "core/channel/channel.h"

#include <QFrame>

class PlayerManager;
class MpvRenderWidget;
class QComboBox;
class QLabel;
class QSlider;
class QTimer;
class QToolButton;

// One multi-view pane: render surface plus per-pane playback controls.
class PaneWidget final : public QFrame
{
    Q_OBJECT

public:
    PaneWidget(const QString& sessionId, PlayerManager& manager, QWidget* parent = nullptr);
    ~PaneWidget() override;

    QString sessionId() const { return m_sessionId; }

    // Destroys the mpv render context but leaves the mpv instance running.
    // Called before the session is released.
    void releaseRenderSurface();

    void setActive(bool active);
    // Updates the focus buttons after the workspace focus mode changes.
    void setFocusState(bool maximized, bool fullscreen);
    void refresh();

signals:
    void activated(const QString& sessionId);
    void disconnectRequested(const QString& sessionId);
    void maximizeRequested(const QString& sessionId);
    void fullscreenRequested(const QString& sessionId);

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    void buildUi();
    void ensureRenderSurface();
    void installHoverTracking(QWidget* widget);
    void showControls();
    void scheduleControlsHide();
    void hideControlsIfIdle();
    void setControlsVisible(bool visible);
    void updateOverlayStacking();
    void updateQualityChoices();
    void updateMuteAppearance(bool muted);
    void setStateMessage(const QString& message, bool showRetry);

    PlayerManager& m_manager;
    QString m_sessionId;
    Channel m_channel;

    QWidget* m_videoArea = nullptr;
    // Invisible strip at the bottom edge that reveals the control bar; it is
    // what the pointer must reach, because the bar itself is hidden.
    QWidget* m_hoverZone = nullptr;
    QWidget* m_controls = nullptr;
    QWidget* m_statusOverlay = nullptr;
    QLabel* m_statusText = nullptr;
    MpvRenderWidget* m_render = nullptr;
    QTimer* m_hideTimer = nullptr;

    QLabel* m_titleLabel = nullptr;
    QLabel* m_stateLabel = nullptr;
    QToolButton* m_playButton = nullptr;
    QToolButton* m_pauseButton = nullptr;
    QToolButton* m_stopButton = nullptr;
    QToolButton* m_restartButton = nullptr;
    QToolButton* m_retryButton = nullptr;
    QToolButton* m_muteButton = nullptr;
    QToolButton* m_maximizeButton = nullptr;
    QToolButton* m_fullscreenButton = nullptr;
    QToolButton* m_disconnectButton = nullptr;
    QComboBox* m_qualityCombo = nullptr;
    QSlider* m_volumeSlider = nullptr;

    bool m_active = false;
    bool m_updating = false;
    QStringList m_lastQualityIds;
};
