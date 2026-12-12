#pragma once

#include "core/channel/channel.h"

#include <QFrame>

class PlayerManager;
class MpvRenderWidget;
class QComboBox;
class QLabel;
class QPushButton;
class QSlider;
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
    void updateQualityChoices();
    void updateControls();
    void setStateMessage(const QString& message, bool showRetry);

    PlayerManager& m_manager;
    QString m_sessionId;
    Channel m_channel;

    QWidget* m_videoArea = nullptr;
    QWidget* m_statusOverlay = nullptr;
    QLabel* m_statusText = nullptr;
    MpvRenderWidget* m_render = nullptr;

    QLabel* m_titleLabel = nullptr;
    QLabel* m_stateLabel = nullptr;
    QPushButton* m_playButton = nullptr;
    QPushButton* m_stopButton = nullptr;
    QPushButton* m_retryButton = nullptr;
    QPushButton* m_muteButton = nullptr;
    QPushButton* m_maximizeButton = nullptr;
    QPushButton* m_fullscreenButton = nullptr;
    QPushButton* m_disconnectButton = nullptr;
    QComboBox* m_qualityCombo = nullptr;
    QSlider* m_volumeSlider = nullptr;

    bool m_active = false;
    bool m_updating = false;
    QStringList m_lastQualityIds;
};
