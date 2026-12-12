#include "ui/main_window.h"

#include "app/config.h"
#include "core/channel/channel_catalog.h"
#include "core/platform/platform_registry.h"
#include "core/player/player_manager.h"
#include "services/preview_service.h"
#include "services/status_service.h"
#include "ui/channel_browser/channel_browser_page.h"
#include "ui/multiview/multiview_page.h"

#include <QButtonGroup>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QMessageBox>
#include <QPushButton>
#include <QStackedWidget>
#include <QStatusBar>
#include <QVBoxLayout>

MainWindow::MainWindow(const Config& config, const PlatformRegistry& registry, ChannelCatalog& catalog,
                       PlayerManager& playerManager, StatusService& statusService,
                       PreviewService& previewService, QWidget* parent)
    : QMainWindow(parent)
    , m_registry(registry)
    , m_catalog(catalog)
    , m_playerManager(playerManager)
    , m_statusService(statusService)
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
    m_multiViewButton = new QPushButton(QStringLiteral("Multi-view"), m_navigation);
    for (QPushButton* button : {m_browserButton, m_multiViewButton}) {
        button->setCheckable(true);
        button->setMinimumWidth(140);
        button->setStyleSheet(QStringLiteral(
            "QPushButton { background: transparent; color: #c6cad2; border: 1px solid #333842;"
            " border-radius: 4px; padding: 6px 14px; }"
            "QPushButton:checked { background: #3d7eff; color: white; border-color: #3d7eff; }"
            "QPushButton:hover:!checked { border-color: #4b5160; }"));
    }

    auto* buttonGroup = new QButtonGroup(m_navigation);
    buttonGroup->setExclusive(true);
    buttonGroup->addButton(m_browserButton, 0);
    buttonGroup->addButton(m_multiViewButton, 1);

    navigationLayout->addWidget(m_browserButton);
    navigationLayout->addWidget(m_multiViewButton);
    navigationLayout->addStretch(1);
    layout->addWidget(m_navigation);

    m_stack = new QStackedWidget(central);
    m_browser = new ChannelBrowserPage(m_registry, m_catalog, config.ui.columns, m_stack);
    m_multiView = new MultiViewPage(m_playerManager, m_stack);
    m_stack->addWidget(m_browser);
    m_stack->addWidget(m_multiView);
    layout->addWidget(m_stack, 1);

    setCentralWidget(central);

    connect(buttonGroup, QOverload<int>::of(&QButtonGroup::idClicked), this, &MainWindow::showPage);

    connect(m_browser, &ChannelBrowserPage::channelOpenRequested, this,
            [this](qint64 channelId) { openChannel(channelId, true); });
    connect(m_browser, &ChannelBrowserPage::channelAddRequested, this,
            [this](qint64 channelId) { openChannel(channelId, false); });
    connect(m_browser, &ChannelBrowserPage::channelRemoveRequested, this, &MainWindow::removeChannel);
    connect(m_multiView, &MultiViewPage::fullscreenRequested, this, &MainWindow::setFullScreenMode);

    m_browserButton->setChecked(true);
    showPage(0);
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
            [this](qint64 channelId, const QImage& image) { m_browser->setPreview(channelId, image); });
    connect(&m_previewService, &PreviewService::previewUnavailable, this,
            [this](qint64 channelId) { m_browser->setPreviewUnavailable(channelId); });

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
    m_browser->setChannels(m_catalog.sortedChannels());
    m_previewService.setChannels(m_catalog.channels());
}

void MainWindow::showPage(int index)
{
    m_stack->setCurrentIndex(index);
    m_browserButton->setChecked(index == 0);
    m_multiViewButton->setChecked(index == 1);
    m_previewService.setActive(index == 0);
}

void MainWindow::openChannel(qint64 channelId, bool switchToMultiView)
{
    const Channel* channel = m_catalog.find(channelId);
    if (!channel) {
        return;
    }

    m_multiView->openChannel(*channel);
    if (switchToMultiView) {
        showPage(1);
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
        showFullScreen();
    } else {
        m_navigation->show();
        statusBar()->show();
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
