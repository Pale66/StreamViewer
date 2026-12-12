#pragma once

#include <QMainWindow>

class ChannelCatalog;
class ChannelBrowserPage;
class Config;
class MultiViewPage;
class PlayerManager;
class PlatformRegistry;
class PreviewService;
class StatusService;
class QPushButton;
class QStackedWidget;

class MainWindow final : public QMainWindow
{
    Q_OBJECT

public:
    MainWindow(const Config& config, const PlatformRegistry& registry, ChannelCatalog& catalog,
               PlayerManager& playerManager, StatusService& statusService, PreviewService& previewService,
               QWidget* parent = nullptr);

    // Destroys the render surfaces before player backends are released.
    void prepareShutdown();

private:
    void buildUi(const Config& config);
    void wireServices();
    void refreshChannels();
    void refreshBrowser();
    void showPage(int index);
    void openChannel(qint64 channelId, bool switchToMultiView);
    void removeChannel(qint64 channelId);

    const PlatformRegistry& m_registry;
    ChannelCatalog& m_catalog;
    PlayerManager& m_playerManager;
    StatusService& m_statusService;
    PreviewService& m_previewService;

    QStackedWidget* m_stack = nullptr;
    ChannelBrowserPage* m_browser = nullptr;
    MultiViewPage* m_multiView = nullptr;
    QPushButton* m_browserButton = nullptr;
    QPushButton* m_multiViewButton = nullptr;
    int m_statusIntervalSeconds = 60;
};
