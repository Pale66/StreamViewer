#pragma once

#include "app/config.h"
#include "core/channel/channel_catalog.h"
#include "core/platform/platform_registry.h"
#include "core/player/player_manager.h"
#include "database/channel_store.h"
#include "database/avatar_store.h"
#include "database/database.h"
#include "database/settings_store.h"
#include "players/mpv/mpv_backend_factory.h"
#include "services/avatar_service.h"
#include "services/component_service.h"
#include "services/dvr_recorder.h"
#include "services/preview_service.h"
#include "services/process_runner.h"
#include "services/status_service.h"
#include "services/ytdlp_extractor.h"

#include <QNetworkAccessManager>
#include <QObject>

#include <memory>

class MainWindow;

// Application bootstrap and service wiring. Lives as long as the QApplication.
class Application final : public QObject
{
    Q_OBJECT

public:
    explicit Application(Config config, Database database, QObject* parent = nullptr);
    ~Application() override;

    bool initialize(QString* error = nullptr);
    void show();
    void shutdown();

private:
    Config m_config;
    PlatformRegistry m_registry;
    Database m_database;
    SettingsStore m_settingsStore;
    ChannelStore m_channelStore;
    ChannelCatalog m_catalog;
    ProcessRunner m_processRunner;
    QNetworkAccessManager m_network;
    ComponentService m_componentService;
    MpvBackendFactory m_backendFactory;
    DvrRecorderFactory m_dvrRecorderFactory;
    YtdlpExtractor m_extractor;
    PlayerManager m_playerManager;
    StatusService m_statusService;
    AvatarStore m_avatarStore;
    AvatarService m_avatarService;
    PreviewService m_previewService;
    std::unique_ptr<MainWindow> m_window;
    bool m_shutdown = false;
};
