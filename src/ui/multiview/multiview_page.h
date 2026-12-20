#pragma once

#include "core/channel/channel.h"
#include "core/chat/chat_tabs.h"
#include "core/chat/webview2_runtime_choice.h"
#include "core/layout/layout_tree.h"

#include <QHash>
#include <QWidget>

#include <functional>
#include <memory>

class ChatTile;
class ChatWebViewPool;
class PlayerManager;
class PlatformRegistry;
class LayoutView;
class Pane;
class PaneWidget;
class WebView2Runtime;

// The multi-view page. Keeps panes alive independently of page visibility and
// owns the layout container.
class MultiViewPage final : public QWidget
{
    Q_OBJECT

public:
    MultiViewPage(PlayerManager& manager, const PlatformRegistry& registry,
                  std::function<webview2_runtime::Locations()> webViewRuntimeLocationsProvider,
                  QWidget* parent = nullptr);
    ~MultiViewPage() override;

    // True while the WebView2 runtime needed by chat tiles is available.
    bool isChatAvailable() const;
    // Number of open session-only chat tiles.
    int chatTileCount() const;
    // Releases WebView2 views and the environment while keeping the
    // application-run ephemeral profile. Refused while chat tiles are open.
    void releaseChatResources();

    QString openChannel(const Channel& channel);
    // Opens a channel and, when it is new, inserts its pane on the requested
    // side of an existing pane. An already-open channel is focused instead.
    // Returns an empty id when the target pane cannot accept the drop.
    QString openChannelAt(const Channel& channel, const QString& targetPaneId, LayoutTree::Side side);
    // Creates a new session-only chat tile and returns its pane id.
    QString createChatTile();
    QString createChatTileAt(const QString& targetPaneId, LayoutTree::Side side);
    void closeAll();

    // Leaves full screen first, then the in-window maximized mode. Returns true
    // when a focus mode was active, so the caller can consume the key.
    bool exitFocusMode();

signals:
    // True enters screen-wide full screen; false restores the normal window.
    void fullscreenRequested(bool fullscreen);
    // A sidebar channel was dropped on a visible pane. MainWindow resolves the
    // channel id and calls openChannelAt().
    void channelDropRequested(qint64 channelId, const QString& targetPaneId, LayoutTree::Side side);

private:
    enum class FocusMode {
        None,
        Maximized,
        Fullscreen,
    };

    void addPaneForSession(const QString& sessionId);
    void addPaneForSessionAt(const QString& sessionId, const QString& targetPaneId,
                             LayoutTree::Side side);
    PaneWidget* createPane(const QString& sessionId);
    ChatTile* createChatPane(const QString& paneId);
    void wirePane(Pane* pane);
    void removeChatTile(const QString& paneId);
    void onSessionRemoved(const QString& sessionId);
    void refreshPane(const QString& sessionId);
    void refreshChatTabs();
    QList<chat_tabs::ChatTab> currentChatTabs() const;
    QString nextChatPaneId();
    void toggleMaximize(const QString& paneId);
    void toggleFullscreen(const QString& paneId);
    void setFocusMode(FocusMode mode, const QString& paneId);

    PlayerManager& m_manager;
    const PlatformRegistry& m_registry;
    LayoutView* m_layout = nullptr;
    std::unique_ptr<WebView2Runtime> m_chatRuntime;
    std::unique_ptr<ChatWebViewPool> m_chatPool;
    QHash<QString, Pane*> m_panes;
    FocusMode m_focusMode = FocusMode::None;
    QString m_focusPane;
    int m_nextChatNumber = 1;
    bool m_closing = false;
};
