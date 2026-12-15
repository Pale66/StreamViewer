#include "ui/main_window.h"

#include "app/config.h"
#include "core/channel/channel_catalog.h"
#include "core/platform/platform_registry.h"
#include "core/player/player_manager.h"
#include "services/avatar_service.h"
#include "services/preview_service.h"
#include "services/status_service.h"
#include "ui/channel_browser/channel_browser_page.h"
#include "ui/multiview/multiview_page.h"

#include <QHBoxLayout>
#include <QKeyEvent>
#include <QMessageBox>
#include <QOpenGLWidget>
#include <QPushButton>
#include <QSplitter>
#include <QStackedWidget>
#include <QStatusBar>
#include <QVBoxLayout>

MainWindow::MainWindow(const Config& config, const PlatformRegistry& registry, ChannelCatalog& catalog,
                       PlayerManager& playerManager, StatusService& statusService,
                       AvatarService& avatarService, PreviewService& previewService, QWidget* parent)
    : QMainWindow(parent)
    , m_registry(registry)
    , m_catalog(catalog)
    , m_playerManager(playerManager)
    , m_statusService(statusService)
    , m_avatarService(avatarService)
    , m_previewService(previewService)
{
    m_statusIntervalSeconds = config.status.intervalSeconds;
    buildUi(config);
    wireServices();
    refreshChannels();
}

void MainWindow::buildUi(const Config& config)
{
    setWindowTitle(QStringLiteral("Stream Viewer"));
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

    m_browserButton = new QPushButton(QStringLiteral("Channel Browser"), m_navigation);
    m_multiViewButton = new QPushButton(QStringLiteral("Player"), m_navigation);
    for (QPushButton* button : {m_browserButton, m_multiViewButton}) {
        button->setCheckable(true);
        button->setMinimumWidth(140);
        button->setStyleSheet(QStringLiteral(
            "QPushButton { background: transparent; color: #c6cad2; border: 1px solid #333842;"
            " border-radius: 4px; padding: 6px 14px; }"
            "QPushButton:checked { background: #3d7eff; color: white; border-color: #3d7eff; }"
            "QPushButton:hover:!checked { border-color: #4b5160; }"));
    }

    navigationLayout->addWidget(m_browserButton);
    navigationLayout->addWidget(m_multiViewButton);
    navigationLayout->addStretch(1);
    layout->addWidget(m_navigation);

    m_stack = new QStackedWidget(central);
    m_browser = new ChannelBrowserPage(m_registry, m_catalog, config.ui.columns,
                                       ChannelBrowserPage::Mode::FullPage, m_stack);
    m_multiView = new MultiViewPage(m_playerManager, m_stack);
    m_stack->addWidget(m_browser);
    m_stack->addWidget(m_multiView);

    // The sidebar is a narrow, one-column browser that sits next to the Player.
    // It shares the services with the full page but keeps its own widget state.
    m_sidebar = new ChannelBrowserPage(m_registry, m_catalog, 1,
                                       ChannelBrowserPage::Mode::Sidebar, central);
    m_sidebar->setMinimumWidth(260);

    m_contentSplitter = new QSplitter(Qt::Horizontal, central);
    m_contentSplitter->setObjectName(QStringLiteral("contentSplitter"));
    m_contentSplitter->setChildrenCollapsible(false);
    m_contentSplitter->addWidget(m_sidebar);
    m_contentSplitter->addWidget(m_stack);
    m_contentSplitter->setStretchFactor(0, 0);
    m_contentSplitter->setStretchFactor(1, 1);
    m_contentSplitter->setSizes({340, 1000});
    layout->addWidget(m_contentSplitter, 1);

    setCentralWidget(central);

    // The first QOpenGLWidget shown in a window makes Qt on Windows recreate
    // the native top-level window to switch it to an own-DC window class. Keep
    // a hidden one alive from the start so that switch happens before the
    // window is shown, instead of flickering when the first stream is opened.
    auto* openglWarmup = new QOpenGLWidget(central);
    openglWarmup->hide();

    connect(m_browserButton, &QPushButton::clicked, this, &MainWindow::toggleBrowser);
    connect(m_multiViewButton, &QPushButton::clicked, this, &MainWindow::showPlayerPage);

    for (ChannelBrowserPage* page : {m_browser, m_sidebar}) {
        connect(page, &ChannelBrowserPage::channelOpenRequested, this,
                [this](qint64 channelId) { openChannel(channelId, true); });
        connect(page, &ChannelBrowserPage::channelAddRequested, this,
                [this](qint64 channelId) { openChannel(channelId, false); });
        connect(page, &ChannelBrowserPage::channelRemoveRequested, this, &MainWindow::removeChannel);
    }
    connect(m_sidebar, &ChannelBrowserPage::expandRequested, this, &MainWindow::showFullBrowser);
    connect(m_multiView, &MultiViewPage::fullscreenRequested, this, &MainWindow::setFullScreenMode);

    showPlayerPage();
}

void MainWindow::wireServices()
{
    connect(&m_catalog, &ChannelCatalog::channelsChanged, this, &MainWindow::refreshChannels);
    connect(&m_catalog, &ChannelCatalog::channelUpdated, this, &MainWindow::refreshBrowser);

    connect(&m_statusService, &StatusService::statusUpdated, this,
            [this](qint64 channelId, bool online, const QDateTime& checkedAt) {
                m_catalog.applyStatus(channelId, online, checkedAt);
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
    m_stack->setCurrentWidget(m_multiView);
    m_sidebar->setVisible(m_sidebarVisible);
    m_browserButton->setChecked(m_sidebarVisible);
    m_multiViewButton->hide();
    m_multiViewButton->setChecked(false);
    updatePreviewActivity();
}

void MainWindow::showFullBrowser()
{
    m_stack->setCurrentWidget(m_browser);
    m_sidebar->hide();
    m_browserButton->setChecked(true);
    m_multiViewButton->show();
    m_multiViewButton->setChecked(false);
    updatePreviewActivity();
}

void MainWindow::toggleBrowser()
{
    if (m_stack->currentWidget() == m_browser) {
        m_sidebarVisible = true;
        showPlayerPage();
        return;
    }
    setSidebarVisible(!m_sidebarVisible);
}

void MainWindow::setSidebarVisible(bool visible)
{
    m_sidebarVisible = visible;
    if (m_stack->currentWidget() != m_browser) {
        m_sidebar->setVisible(visible);
    }
    m_browserButton->setChecked(visible || m_stack->currentWidget() == m_browser);
    updatePreviewActivity();
}

void MainWindow::updatePreviewActivity()
{
    const bool onFullBrowser = m_stack->currentWidget() == m_browser;
    const bool onPlayerWithSidebar =
        m_stack->currentWidget() == m_multiView && !m_sidebar->isHidden();
    m_previewService.setActive(onFullBrowser || onPlayerWithSidebar);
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
        m_sidebar->hide();
        updatePreviewActivity();
        showFullScreen();
    } else {
        m_navigation->show();
        statusBar()->show();
        if (m_stack->currentWidget() == m_multiView) {
            m_sidebar->setVisible(m_sidebarVisible);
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
    if (m_multiView) {
        m_multiView->closeAll();
    }
}
