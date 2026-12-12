#pragma once

#include "core/channel/channel.h"

#include <QHash>
#include <QWidget>

class PlayerManager;
class LayoutView;
class PaneWidget;

// The multi-view page. Keeps panes alive independently of page visibility and
// owns the layout container.
class MultiViewPage final : public QWidget
{
    Q_OBJECT

public:
    explicit MultiViewPage(PlayerManager& manager, QWidget* parent = nullptr);
    ~MultiViewPage() override;

    QString openChannel(const Channel& channel);
    void closeAll();

    // Leaves full screen first, then the in-window maximized mode. Returns true
    // when a focus mode was active, so the caller can consume the key.
    bool exitFocusMode();

signals:
    // True enters screen-wide full screen; false restores the normal window.
    void fullscreenRequested(bool fullscreen);

private:
    enum class FocusMode {
        None,
        Maximized,
        Fullscreen,
    };

    void addPaneForSession(const QString& sessionId);
    void onSessionRemoved(const QString& sessionId);
    void refreshPane(const QString& sessionId);
    void toggleMaximize(const QString& sessionId);
    void toggleFullscreen(const QString& sessionId);
    void setFocusMode(FocusMode mode, const QString& sessionId);

    PlayerManager& m_manager;
    LayoutView* m_layout = nullptr;
    QHash<QString, PaneWidget*> m_panes;
    FocusMode m_focusMode = FocusMode::None;
    QString m_focusSession;
    bool m_closing = false;
};
