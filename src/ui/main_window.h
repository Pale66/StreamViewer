#pragma once

#include "core/chat/webview2_runtime_choice.h"

#include <QMainWindow>
#include <QString>

#include <functional>

class ChannelCatalog;
class AvatarService;
class ChannelBrowserPage;
class ComponentService;
class Config;
class MultiViewPage;
class PlayerManager;
class PlatformRegistry;
class PreviewService;
class SettingsStore;
class StatusService;
class QKeyEvent;
class QPushButton;
class QSplitter;
class QStackedWidget;
class QVariantAnimation;
class SettingsPage;
class SidebarToggleButton;

class MainWindow final : public QMainWindow
{
    Q_OBJECT

public:
    MainWindow(const Config& config, SettingsStore& settingsStore, const PlatformRegistry& registry,
               ChannelCatalog& catalog, PlayerManager& playerManager, StatusService& statusService,
               AvatarService& avatarService, PreviewService& previewService,
               ComponentService& componentService,
               std::function<webview2_runtime::Locations()> webViewRuntimeLocationsProvider,
               QWidget* parent = nullptr);

    // Destroys the render surfaces before player backends are released.
    void prepareShutdown();

protected:
    void keyPressEvent(QKeyEvent* event) override;

private:
    void buildUi(const Config& config);
    void wireServices();
    void refreshChannels();
    void refreshBrowser();
    void showPlayerPage();
    void showFullBrowser();
    void showSettingsPage();
    void toggleBrowser();
    void setSidebarVisible(bool visible);
    void syncSidebarInstant();
    void startSidebarAnimation(int fromWidth, int toWidth);
    void applySidebarSplitterWidth(int width);
    void finishSidebarAnimation();
    void updatePreviewActivity();
    void refreshChatAvailability();
    void openChannel(qint64 channelId, bool switchToMultiView);
    void removeChannel(qint64 channelId);
    void setFullScreenMode(bool fullscreen);

    const PlatformRegistry& m_registry;
    ChannelCatalog& m_catalog;
    SettingsStore& m_settingsStore;
    PlayerManager& m_playerManager;
    StatusService& m_statusService;
    AvatarService& m_avatarService;
    PreviewService& m_previewService;
    ComponentService& m_componentService;
    std::function<webview2_runtime::Locations()> m_webViewRuntimeLocationsProvider;

    QStackedWidget* m_stack = nullptr;
    QSplitter* m_contentSplitter = nullptr;
    QWidget* m_navigation = nullptr;
    ChannelBrowserPage* m_browser = nullptr;
    ChannelBrowserPage* m_sidebar = nullptr;
    MultiViewPage* m_multiView = nullptr;
    SettingsPage* m_settingsPage = nullptr;
    QPushButton* m_multiViewButton = nullptr;
    QPushButton* m_channelsButton = nullptr;
    QPushButton* m_settingsButton = nullptr;
    SidebarToggleButton* m_sidebarToggle = nullptr;
    QVariantAnimation* m_sidebarAnimation = nullptr;
    int m_sidebarWidth = 340;
    int m_statusIntervalSeconds = 60;
    bool m_sidebarVisible = true;
    bool m_fullScreen = false;
    bool m_wasMaximized = false;
    bool m_shuttingDown = false;
};
