#pragma once

#include "core/channel/channel.h"

#include <QElapsedTimer>
#include <QFrame>
#include <QPoint>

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
    // Existing panes can be dragged onto another pane unless a focus mode is
    // active. Disabling this also cancels an unfinished press.
    void setDragEnabled(bool enabled);
    bool isDragEnabled() const { return m_dragEnabled; }
    void refresh();

signals:
    void activated(const QString& sessionId);
    void disconnectRequested(const QString& sessionId);
    void maximizeRequested(const QString& sessionId);
    void fullscreenRequested(const QString& sessionId);

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;
    void showEvent(QShowEvent* event) override;
    void hideEvent(QHideEvent* event) override;

private:
    void buildUi();
    void ensureRenderSurface();
    void installClickFilters(QWidget* widget);
    void updateControlsVisibility();
    void setControlsVisible(bool visible);
    void updateCursorVisibility();
    void updateOverlayStacking();
    void updateQualityChoices();
    void updateMuteAppearance(bool muted);
    void updateUptime();
    void updateDvrControls();
    void updateSeekPositionLabel(int sliderSeconds);
    void commitDvrSeek(int sliderSeconds);
    void setStateMessage(const QString& message, bool showRetry);
    bool isInteractiveControl(QWidget* widget) const;
    void startDrag();
    void clearDragState();

    PlayerManager& m_manager;
    QString m_sessionId;
    Channel m_channel;

    QWidget* m_videoArea = nullptr;
    QWidget* m_controls = nullptr;
    QWidget* m_dvrRow = nullptr;
    QWidget* m_statusOverlay = nullptr;
    QLabel* m_statusText = nullptr;
    MpvRenderWidget* m_render = nullptr;
    // Polls the pointer so the bar appears only over its own area; see
    // updateControlsVisibility().
    QTimer* m_revealTimer = nullptr;
    // Ticks the live uptime once per second while the pane is visible.
    QTimer* m_uptimeTimer = nullptr;
    // Counts how long the pointer has been away from that area.
    QElapsedTimer m_outsideTimer;
    // Counts how long the pointer has been still, for hiding it in full screen.
    QElapsedTimer m_cursorIdleTimer;
    QPoint m_lastCursorPos;
    int m_barHeight = 0;

    QLabel* m_titleLabel = nullptr;
    QLabel* m_uptimeLabel = nullptr;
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
    QLabel* m_dvrNoticeLabel = nullptr;
    QSlider* m_seekSlider = nullptr;
    QLabel* m_seekPositionLabel = nullptr;
    QToolButton* m_goLiveButton = nullptr;

    bool m_active = false;
    bool m_updating = false;
    bool m_fullscreen = false;
    bool m_cursorHidden = false;
    bool m_dragEnabled = true;
    bool m_dragPending = false;
    QPoint m_dragPressPosition;
    QStringList m_lastQualityIds;
};
