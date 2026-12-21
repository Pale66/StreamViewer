#include "app/application.h"

#include "app/config.h"
#include "ui/main_window.h"

#include <QDebug>

#include <utility>

Application::Application(Config config, Database database, QObject* parent)
    : QObject(parent)
    , m_config(std::move(config))
    , m_database(std::move(database))
    , m_settingsStore(m_database)
    , m_channelStore(m_database)
    , m_catalog(m_channelStore)
    , m_processRunner()
    , m_network()
    , m_componentService(Config::componentsRoot(), m_network, m_processRunner)
    , m_backendFactory([this]() { return m_config.ytdlpPath(); }, m_config.network.cookiesFile)
    , m_dvrRecorderFactory(m_processRunner, [this]() { return m_config.ffmpegPath(); },
                            m_config.network.cookiesFile)
    , m_extractor(m_processRunner, m_registry, [this]() { return m_config.ytdlpPath(); },
                  m_config.network.cookiesFile)
    , m_playerManager(m_backendFactory, m_extractor, m_config, &m_dvrRecorderFactory)
    , m_statusService(m_processRunner, m_registry, m_network,
                      [this]() { return m_config.ytdlpPath(); }, m_config.network.cookiesFile)
    , m_avatarStore(m_database)
    , m_avatarService(m_avatarStore, m_registry, m_network, m_config.avatars.refreshHours)
    , m_previewService(m_processRunner, m_registry, m_network,
                       [this]() { return m_config.ytdlpPath(); },
                       [this]() { return m_config.ffmpegPath(); }, m_config.network.cookiesFile)
{
}

Application::~Application()
{
    shutdown();
}

bool Application::initialize(QString* error)
{
    auto fail = [error](const QString& message) {
        if (error) {
            *error = message;
        }
        return false;
    };

    QString databaseError;
    if (!m_database.open(&databaseError)) {
        return fail(QStringLiteral("Could not open the channel database:\n%1").arg(databaseError));
    }
    if (!m_database.migrate(&databaseError)) {
        return fail(QStringLiteral("Could not prepare the channel database:\n%1").arg(databaseError));
    }

    if (!m_catalog.load(&databaseError)) {
        return fail(QStringLiteral("Could not load the saved channels:\n%1").arg(databaseError));
    }

    // Persisted channel rows hold identity and metadata only. Rebuild the
    // platform-derived routing and thumbnail URLs in memory for this session.
    m_catalog.refreshDerivedData(m_registry);

    // Stored avatars are served from memory so the first paint already shows
    // them; the network refresh starts in the background afterwards.
    m_avatarService.load();

    m_previewService.setEveryNStatusChecks(m_config.preview.everyNStatusChecks);
    m_previewService.setConcurrency(m_config.preview.concurrency);
    m_previewService.setResolveTtlMinutes(m_config.preview.resolveTtlMinutes);
    m_previewService.setPlatformEnabled(QStringLiteral("twitch"), m_config.preview.twitchEnabled);
    m_previewService.setPlatformEnabled(QStringLiteral("kick"), m_config.preview.kickEnabled);
    m_previewService.setPlatformEnabled(QStringLiteral("youtube"), m_config.preview.youtubeEnabled);

    m_window = std::make_unique<MainWindow>(
        m_config, m_settingsStore, m_registry, m_catalog, m_playerManager, m_statusService,
        m_avatarService, m_previewService, m_componentService,
        [this]() {
            return webview2_runtime::Locations{m_config.webviewRuntimeOverride(),
                                               m_config.webviewManagedRuntimeFolder()};
        });

    connect(&m_componentService, &ComponentService::completed, this,
            [this](ComponentKind kind, bool success, const QString&) {
                if (success && kind == ComponentKind::YtDlp) {
                    m_statusService.recheckAll();
                }
            });

    // Startup provisioning is background work: missing yt-dlp and FFmpeg are
    // downloaded unless an explicit path override is configured or the tool is
    // already available from the app-managed copy or PATH. WebView2 is
    // installed only by an explicit action in Settings.
    if (m_config.ytdlpPath().isEmpty()) {
        m_componentService.install(ComponentKind::YtDlp);
    }
    if (m_config.ffmpegPath().isEmpty()) {
        m_componentService.install(ComponentKind::Ffmpeg);
    }

    m_statusService.setChannels(m_catalog.channels(), m_config.status.intervalSeconds);
    m_statusService.recheckAll();
    m_statusService.start();

    qInfo("StreamTile initialized with %lld saved channel(s).",
          static_cast<long long>(m_catalog.channels().size()));
    return true;
}

void Application::show()
{
    if (m_window) {
        m_window->show();
    }
}

void Application::shutdown()
{
    if (m_shutdown) {
        return;
    }
    m_shutdown = true;

    qInfo("Shutting down StreamTile.");
    m_previewService.setActive(false);
    m_statusService.stop();
    m_componentService.shutdown();
    m_processRunner.cancelAll();

    if (m_window) {
        m_window->prepareShutdown();
        m_window.reset();
    }
}
