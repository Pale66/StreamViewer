#include "ui/main_window.h"

#include "app/config.h"
#include "core/channel/channel_catalog.h"
#include "core/platform/platform_registry.h"
#include "core/player/player_manager.h"
#include "database/settings_store.h"
#include "services/avatar_service.h"
#include "services/component_service.h"
#include "services/preview_service.h"
#include "services/status_service.h"
#include "ui/channel_browser/channel_browser_page.h"
#include "ui/multiview/multiview_page.h"
#include "ui/settings/settings_page.h"
#include "ui/sidebar_toggle_button.h"

#include <QDebug>
#include <QEasingCurve>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QMessageBox>
#include <QOpenGLWidget>
#include <QPushButton>
#include <QSplitter>
#include <QStackedWidget>
#include <QStatusBar>
#include <QTimer>
#include <QVBoxLayout>
#include <QVariantAnimation>

#include <utility>

namespace {

constexpr int kSidebarAnimationMs = 200;

QPushButton* createNavigationButton(const QString& text, QWidget* parent)
{
    auto* button = new QPushButton(text, parent);
    button->setMinimumWidth(140);
    button->setStyleSheet(QStringLiteral(
        "QPushButton { background: transparent; color: #c6cad2; border: 1px solid #333842;"
        " border-radius: 4px; padding: 6px 14px; }"
        "QPushButton:hover { border-color: #4b5160; }"));
    return button;
}

} // namespace

MainWindow::MainWindow(const Config& config, SettingsStore& settingsStore, const PlatformRegistry& registry,
                       ChannelCatalog& catalog, PlayerManager& playerManager, StatusService& statusService,
                       AvatarService& avatarService, PreviewService& previewService,
                       ComponentService& componentService,
                       std::function<webview2_runtime::Locations()> webViewRuntimeLocationsProvider,
                       QWidget* parent)
    : QMainWindow(parent)
    , m_registry(registry)
    , m_catalog(catalog)
    , m_settingsStore(settingsStore)
    , m_playerManager(playerManager)
    , m_statusService(statusService)
    , m_avatarService(avatarService)
    , m_previewService(previewService)
    , m_componentService(componentService)
    , m_webViewRuntimeLocationsProvider(std::move(webViewRuntimeLocationsProvider))
{
    m_statusIntervalSeconds = config.status.intervalSeconds;
    buildUi(config);
    wireServices();
    refreshChatAvailability();
    refreshChannels();
}

void MainWindow::buildUi(const Config& config)
{
    setWindowTitle(QStringLiteral("StreamTile"));
    resize(1280, 800);
    setMinimumSize(900, 560);

    auto* central = new QWidget(this);
    auto* layout = new QVBoxLayout(central);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);

    m_navigation = new QWidget(central);
    m_navigation->setStyleSheet(QStringLiteral("background: #16181d;"));
    auto* navigationLayout = new QHBoxLayout(m_navigation);
    navigationLayout->setContentsMargins(12, 8, 12, 8);
    navigationLayout->setSpacing(8);

    m_multiViewButton = createNavigationButton(QStringLiteral("Player"), m_navigation);
    m_channelsButton = createNavigationButton(QStringLiteral("Channels"), m_navigation);
    m_channelsButton->setToolTip(QStringLiteral("Back to the channel browser"));
    m_channelsButton->hide();
    m_settingsButton = createNavigationButton(QStringLiteral("Settings"), m_navigation);
    m_settingsButton->setToolTip(QStringLiteral("Open settings"));

    navigationLayout->addWidget(m_multiViewButton);
    navigationLayout->addWidget(m_channelsButton);
    navigationLayout->addStretch(1);
    navigationLayout->addWidget(m_settingsButton);
    layout->addWidget(m_navigation);

    m_stack = new QStackedWidget(central);
    m_browser = new ChannelBrowserPage(m_registry, m_catalog, config.ui.columns,
                                       ChannelBrowserPage::Mode::FullPage, m_stack);
    m_multiView = new MultiViewPage(m_playerManager, m_registry, m_webViewRuntimeLocationsProvider, m_stack);
    m_settingsPage = new SettingsPage(
        m_settingsStore, config, m_componentService,
        [this]() { return m_multiView ? m_multiView->chatTileCount() : 0; },
        [this]() {
            if (m_multiView) {
                m_multiView->releaseChatResources();
            }
        },
        m_stack);
    m_stack->addWidget(m_browser);
    m_stack->addWidget(m_multiView);
    m_stack->addWidget(m_settingsPage);

    // The sidebar is a narrow, one-column browser that sits next to the Player.
    // It shares the services with the full page but keeps its own widget state.
    m_sidebar = new ChannelBrowserPage(m_registry, m_catalog, 1,
                                       ChannelBrowserPage::Mode::Sidebar, central);
    m_sidebar->setMinimumWidth(Config::kSidebarMinWidth);
    m_sidebarWidth = qBound(Config::kSidebarMinWidth, config.ui.sidebarWidth,
                            Config::kSidebarMaxWidth);

    m_contentSplitter = new QSplitter(Qt::Horizontal, central);
    m_contentSplitter->setObjectName(QStringLiteral("contentSplitter"));
    m_contentSplitter->setChildrenCollapsible(false);
    m_contentSplitter->addWidget(m_sidebar);
    m_contentSplitter->addWidget(m_stack);
    m_contentSplitter->setStretchFactor(0, 0);
    m_contentSplitter->setStretchFactor(1, 1);
    m_contentSplitter->setSizes({m_sidebarWidth, 1000});
    layout->addWidget(m_contentSplitter, 1);

    m_sidebarToggle = new SidebarToggleButton(m_multiView);
    m_sidebarToggle->setAvailable(false);

    m_sidebarAnimation = new QVariantAnimation(this);
    m_sidebarAnimation->setDuration(kSidebarAnimationMs);
    m_sidebarAnimation->setEasingCurve(QEasingCurve::InOutCubic);
    connect(m_sidebarAnimation, &QVariantAnimation::valueChanged, this,
            [this](const QVariant& value) { applySidebarSplitterWidth(value.toInt()); });
    connect(m_sidebarAnimation, &QVariantAnimation::finished, this,
            &MainWindow::finishSidebarAnimation);
    connect(m_contentSplitter, &QSplitter::splitterMoved, this, [this]() {
        if (m_sidebarAnimation && m_sidebarAnimation->state() == QAbstractAnimation::Running) {
            return;
        }
        const int width = m_contentSplitter->sizes().value(0);
        if (width > 0) {
            m_sidebarWidth = width;
        }
    });

    setCentralWidget(central);

    // The first QOpenGLWidget shown in a window makes Qt on Windows recreate
    // the native top-level window to switch it to an own-DC window class. Keep
    // a hidden one alive from the start so that switch happens before the
    // window is shown, instead of flickering when the first stream is opened.
    auto* openglWarmup = new QOpenGLWidget(central);
    openglWarmup->hide();

    connect(m_sidebarToggle, &QToolButton::clicked, this, &MainWindow::toggleBrowser);
    connect(m_multiViewButton, &QPushButton::clicked, this, &MainWindow::showPlayerPage);
    connect(m_channelsButton, &QPushButton::clicked, this, &MainWindow::showFullBrowser);
    connect(m_settingsButton, &QPushButton::clicked, this, &MainWindow::showSettingsPage);

    for (ChannelBrowserPage* page : {m_browser, m_sidebar}) {
        connect(page, &ChannelBrowserPage::channelOpenRequested, this,
                [this](qint64 channelId) { openChannel(channelId, true); });
        connect(page, &ChannelBrowserPage::channelAddRequested, this,
                [this](qint64 channelId) { openChannel(channelId, false); });
        connect(page, &ChannelBrowserPage::channelRemoveRequested, this, &MainWindow::removeChannel);
    }
    connect(m_sidebar, &ChannelBrowserPage::expandRequested, this, &MainWindow::showFullBrowser);
    connect(m_sidebar, &ChannelBrowserPage::newChatRequested, this, [this]() {
        if (m_multiView->createChatTile().isEmpty()) {
            return;
        }
        if (m_stack->currentWidget() != m_multiView) {
            showPlayerPage();
        }
    });
    connect(m_multiView, &MultiViewPage::fullscreenRequested, this, &MainWindow::setFullScreenMode);
    connect(m_multiView, &MultiViewPage::channelDropRequested, this,
            [this](qint64 channelId, const QString& targetSessionId, LayoutTree::Side side) {
                const Channel* channel = m_catalog.find(channelId);
                if (!channel) {
                    return;
                }
                m_multiView->openChannelAt(*channel, targetSessionId, side);
            });

    showPlayerPage();
    // Reapply once the window has its final geometry so a restored width is not
    // scaled along with the placeholder splitter sizes above.
    QTimer::singleShot(0, this, &MainWindow::syncSidebarInstant);
}

void MainWindow::wireServices()
{
    connect(&m_catalog, &ChannelCatalog::channelsChanged, this, &MainWindow::refreshChannels);
    connect(&m_catalog, &ChannelCatalog::channelUpdated, this, &MainWindow::refreshBrowser);

    connect(&m_statusService, &StatusService::statusUpdated, this,
            [this](qint64 channelId, bool online, const QDateTime& startedAt,
                   const QDateTime& checkedAt) {
                m_catalog.applyStatus(channelId, online, startedAt, checkedAt);
                m_previewService.recordStatusCheck(channelId, online);
            });
    connect(&m_statusService, &StatusService::probeFailed, this, [](qint64, const QString&) {});

    connect(&m_previewService, &PreviewService::previewReady, this,
            [this](qint64 channelId, const QImage& image) {
                m_browser->setPreview(channelId, image);
                m_sidebar->setPreview(channelId, image);
            });
    connect(&m_previewService, &PreviewService::previewUnavailable, this, [this](qint64 channelId) {
        m_browser->setPreviewUnavailable(channelId);
        m_sidebar->setPreviewUnavailable(channelId);
    });
    connect(&m_avatarService, &AvatarService::avatarReady, this,
            [this](qint64 channelId, const QImage& image) {
                m_browser->setAvatar(channelId, image);
                m_sidebar->setAvatar(channelId, image);
            });
    connect(&m_avatarService, &AvatarService::avatarUnavailable, this, [this](qint64 channelId) {
        m_browser->setAvatarUnavailable(channelId);
        m_sidebar->setAvatarUnavailable(channelId);
    });
    connect(m_settingsPage, &SettingsPage::refreshAvatarsRequested, this,
            [this]() { m_avatarService.refreshAll(); });

    connect(&m_componentService, &ComponentService::stateChanged, this,
            [this](ComponentKind kind) {
                if (kind == ComponentKind::WebView2) {
                    refreshChatAvailability();
                }
            });

    connect(&m_playerManager, &PlayerManager::sessionError, this,
            [this](const QString&, const QString& message) {
                statusBar()->showMessage(message, 8000);
            });
}

void MainWindow::refreshChannels()
{
    refreshBrowser();
    m_statusService.setChannels(m_catalog.channels(), m_statusIntervalSeconds);
}

void MainWindow::refreshBrowser()
{
    const QList<Channel> sorted = m_catalog.sortedChannels();
    m_browser->setChannels(sorted);
    m_sidebar->setChannels(sorted);
    m_avatarService.setChannels(m_catalog.channels());
    m_previewService.setChannels(m_catalog.channels());
}

void MainWindow::showPlayerPage()
{
    const bool wasFullView = m_stack->currentWidget() != m_multiView;
    m_stack->setCurrentWidget(m_multiView);
    m_navigation->hide();
    m_multiViewButton->hide();
    if (wasFullView) {
        syncSidebarInstant();
    }
    m_sidebarToggle->setAvailable(!m_fullScreen);
    refreshChatAvailability();
    updatePreviewActivity();
}

void MainWindow::showFullBrowser()
{
    m_stack->setCurrentWidget(m_browser);
    m_navigation->show();
    m_multiViewButton->show();
    m_channelsButton->hide();
    m_settingsButton->show();
    m_sidebarToggle->setAvailable(false);
    m_sidebarAnimation->stop();
    m_sidebar->hide();
    m_sidebar->setMinimumWidth(Config::kSidebarMinWidth);
    m_sidebar->setMaximumWidth(QWIDGETSIZE_MAX);
    m_contentSplitter->setChildrenCollapsible(false);
    refreshChatAvailability();
    updatePreviewActivity();
}

void MainWindow::showSettingsPage()
{
    m_stack->setCurrentWidget(m_settingsPage);
    m_navigation->show();
    m_multiViewButton->show();
    m_channelsButton->show();
    m_settingsButton->hide();
    m_sidebarToggle->setAvailable(false);
    m_sidebarAnimation->stop();
    m_sidebar->hide();
    m_sidebar->setMinimumWidth(Config::kSidebarMinWidth);
    m_sidebar->setMaximumWidth(QWIDGETSIZE_MAX);
    m_contentSplitter->setChildrenCollapsible(false);
    m_settingsPage->reload();
    updatePreviewActivity();
}

void MainWindow::toggleBrowser()
{
    if (m_stack->currentWidget() != m_multiView || m_fullScreen) {
        return;
    }
    setSidebarVisible(!m_sidebarVisible);
}

void MainWindow::setSidebarVisible(bool visible)
{
    m_sidebarVisible = visible;

    if (m_stack->currentWidget() != m_multiView || m_fullScreen) {
        m_sidebarAnimation->stop();
        m_sidebar->hide();
        m_sidebar->setMinimumWidth(Config::kSidebarMinWidth);
        m_sidebar->setMaximumWidth(QWIDGETSIZE_MAX);
        m_contentSplitter->setChildrenCollapsible(false);
        updatePreviewActivity();
        return;
    }

    m_sidebarAnimation->stop();

    if (visible) {
        if (!m_sidebar->isHidden() && m_contentSplitter->sizes().value(0) >= m_sidebarWidth) {
            updatePreviewActivity();
            return;
        }

        const int startWidth = m_sidebar->isHidden() ? 0 : m_contentSplitter->sizes().value(0);
        m_sidebar->setMinimumWidth(0);
        m_sidebar->setMaximumWidth(QWIDGETSIZE_MAX);
        m_contentSplitter->setChildrenCollapsible(true);
        if (m_sidebar->isHidden()) {
            m_sidebar->show();
        }
        applySidebarSplitterWidth(startWidth);
        startSidebarAnimation(startWidth, m_sidebarWidth);
    } else {
        if (m_sidebar->isHidden()) {
            updatePreviewActivity();
            return;
        }

        const int startWidth = m_contentSplitter->sizes().value(0);
        m_sidebar->setMinimumWidth(0);
        m_sidebar->setMaximumWidth(QWIDGETSIZE_MAX);
        m_contentSplitter->setChildrenCollapsible(true);
        startSidebarAnimation(startWidth, 0);
    }
    updatePreviewActivity();
}

void MainWindow::syncSidebarInstant()
{
    m_sidebarAnimation->stop();
    m_sidebar->setMinimumWidth(Config::kSidebarMinWidth);
    m_sidebar->setMaximumWidth(QWIDGETSIZE_MAX);
    m_contentSplitter->setChildrenCollapsible(false);

    if (m_sidebarVisible && !m_fullScreen) {
        m_sidebar->show();
        const QList<int> sizes = m_contentSplitter->sizes();
        int total = 0;
        for (int size : sizes) {
            total += size;
        }
        if (total <= 0) {
            total = m_contentSplitter->width();
        }
        if (total > 0) {
            const int width = qBound(0, m_sidebarWidth, qMax(0, total - 1));
            m_contentSplitter->setSizes({width, qMax(0, total - width)});
        }
    } else {
        m_sidebar->hide();
    }
}

void MainWindow::startSidebarAnimation(int fromWidth, int toWidth)
{
    m_sidebarAnimation->stop();
    m_sidebarAnimation->setStartValue(fromWidth);
    m_sidebarAnimation->setEndValue(toWidth);
    m_sidebarAnimation->start();
}

void MainWindow::applySidebarSplitterWidth(int width)
{
    const QList<int> sizes = m_contentSplitter->sizes();
    int total = 0;
    for (int size : sizes) {
        total += size;
    }
    if (total <= 0) {
        total = m_contentSplitter->width();
    }
    if (total <= 0) {
        return;
    }

    const int clamped = qBound(0, width, qMax(0, total - 1));
    m_contentSplitter->setSizes({clamped, qMax(0, total - clamped)});
}

void MainWindow::finishSidebarAnimation()
{
    m_sidebar->setMinimumWidth(Config::kSidebarMinWidth);
    m_sidebar->setMaximumWidth(QWIDGETSIZE_MAX);
    m_contentSplitter->setChildrenCollapsible(false);

    if (m_sidebarVisible) {
        applySidebarSplitterWidth(m_sidebarWidth);
    } else {
        m_sidebar->hide();
    }
    updatePreviewActivity();
}

void MainWindow::updatePreviewActivity()
{
    const bool onFullBrowser = m_stack->currentWidget() == m_browser;
    const bool onPlayerWithSidebar =
        m_stack->currentWidget() == m_multiView && !m_sidebar->isHidden();
    m_previewService.setActive(onFullBrowser || onPlayerWithSidebar);
}

void MainWindow::refreshChatAvailability()
{
    const bool available = m_multiView && m_multiView->isChatAvailable();
    if (m_sidebar) {
        m_sidebar->setChatAvailable(available);
    }
}

void MainWindow::openChannel(qint64 channelId, bool switchToMultiView)
{
    const Channel* channel = m_catalog.find(channelId);
    if (!channel) {
        return;
    }

    m_multiView->openChannel(*channel);
    if (switchToMultiView) {
        showPlayerPage();
    }
}

void MainWindow::removeChannel(qint64 channelId)
{
    const Channel* channel = m_catalog.find(channelId);
    if (!channel) {
        return;
    }

    const QString name = channel->displayName;
    const auto answer = QMessageBox::question(
        this, QStringLiteral("Remove channel"),
        QStringLiteral("Remove %1 from the channel list?\n\nAn open stream for this channel "
                       "will be disconnected.")
            .arg(name),
        QMessageBox::Yes | QMessageBox::No, QMessageBox::No);
    if (answer != QMessageBox::Yes) {
        return;
    }

    const QString sessionId = m_playerManager.sessionForChannel(channel->platformId,
                                                                channel->platformChannelId);
    if (!sessionId.isEmpty()) {
        m_playerManager.closeSession(sessionId);
    }

    QString error;
    if (!m_catalog.remove(channelId, &error)) {
        QMessageBox::warning(this, QStringLiteral("Remove channel"), error);
    }
}

void MainWindow::setFullScreenMode(bool fullscreen)
{
    if (m_fullScreen == fullscreen) {
        return;
    }
    m_fullScreen = fullscreen;

    if (m_shuttingDown) {
        return;
    }

    if (fullscreen) {
        m_wasMaximized = isMaximized();
        m_navigation->hide();
        statusBar()->hide();
        m_sidebarToggle->setAvailable(false);
        m_sidebarAnimation->stop();
        m_sidebar->hide();
        m_sidebar->setMinimumWidth(Config::kSidebarMinWidth);
        m_sidebar->setMaximumWidth(QWIDGETSIZE_MAX);
        m_contentSplitter->setChildrenCollapsible(false);
        updatePreviewActivity();
        showFullScreen();
    } else {
        statusBar()->show();
        if (m_stack->currentWidget() == m_browser || m_stack->currentWidget() == m_settingsPage) {
            m_navigation->show();
        } else {
            m_navigation->hide();
        }
        if (m_stack->currentWidget() == m_multiView) {
            syncSidebarInstant();
            m_sidebarToggle->setAvailable(true);
        }
        updatePreviewActivity();
        if (m_wasMaximized) {
            showMaximized();
        } else {
            showNormal();
        }
    }
}

void MainWindow::keyPressEvent(QKeyEvent* event)
{
    if (event->key() == Qt::Key_Escape && m_multiView && m_multiView->exitFocusMode()) {
        event->accept();
        return;
    }
    QMainWindow::keyPressEvent(event);
}

void MainWindow::prepareShutdown()
{
    m_shuttingDown = true;
    if (m_sidebarAnimation) {
        m_sidebarAnimation->stop();
    }
    if (m_sidebarToggle) {
        m_sidebarToggle->setAvailable(false);
    }
    if (m_multiView) {
        m_multiView->closeAll();
    }
    QString error;
    if (!m_settingsStore.saveSidebarWidth(m_sidebarWidth, &error)) {
        qWarning("Could not save sidebar width to the settings database: %s", qPrintable(error));
    }
}
