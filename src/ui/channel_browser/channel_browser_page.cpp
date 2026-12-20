#include "ui/channel_browser/channel_browser_page.h"

#include "core/channel/channel_catalog.h"
#include "core/platform/platform_registry.h"
#include "ui/channel_browser/channel_tile.h"
#include "ui/channel_browser/new_chat_button.h"

#include <QClipboard>
#include <QEvent>
#include <QGridLayout>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QIcon>
#include <QInputDialog>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QMessageBox>
#include <QPainter>
#include <QPixmap>
#include <QPushButton>
#include <QResizeEvent>
#include <QScrollArea>
#include <QSet>
#include <QShowEvent>
#include <QTimer>
#include <QToolButton>
#include <QVBoxLayout>

#include <utility>

namespace {

// Sidebar widths below this threshold render avatar-only tiles.
constexpr int kCompactSidebarWidth = 180;

// Four corner brackets: "expand this panel to the full page".
QIcon makeExpandIcon()
{
    QPixmap pixmap(36, 36);
    pixmap.fill(Qt::transparent);

    QPainter painter(&pixmap);
    painter.setRenderHint(QPainter::Antialiasing, true);
    QPen pen(QColor(0xc6, 0xca, 0xd2));
    pen.setWidthF(2.0);
    pen.setCapStyle(Qt::RoundCap);
    pen.setJoinStyle(Qt::RoundJoin);
    painter.setPen(pen);

    const QRectF frame(7.0, 7.0, 22.0, 22.0);
    constexpr qreal arm = 7.0;
    painter.drawLine(QPointF(frame.left(), frame.top() + arm), QPointF(frame.left(), frame.top()));
    painter.drawLine(QPointF(frame.left(), frame.top()), QPointF(frame.left() + arm, frame.top()));
    painter.drawLine(QPointF(frame.right() - arm, frame.top()), QPointF(frame.right(), frame.top()));
    painter.drawLine(QPointF(frame.right(), frame.top()), QPointF(frame.right(), frame.top() + arm));
    painter.drawLine(QPointF(frame.right(), frame.bottom() - arm),
                     QPointF(frame.right(), frame.bottom()));
    painter.drawLine(QPointF(frame.right(), frame.bottom()),
                     QPointF(frame.right() - arm, frame.bottom()));
    painter.drawLine(QPointF(frame.left() + arm, frame.bottom()),
                     QPointF(frame.left(), frame.bottom()));
    painter.drawLine(QPointF(frame.left(), frame.bottom()),
                     QPointF(frame.left(), frame.bottom() - arm));
    return QIcon(pixmap);
}

} // namespace

ChannelBrowserPage::ChannelBrowserPage(const PlatformRegistry& registry, ChannelCatalog& catalog, int columns,
                                       Mode mode, QWidget* parent)
    : QWidget(parent)
    , m_registry(registry)
    , m_catalog(catalog)
    , m_columns(qMax(1, columns))
    , m_mode(mode)
{
    const bool sidebar = m_mode == Mode::Sidebar;
    if (sidebar) {
        m_columns = 1;
    }

    m_rootLayout = new QVBoxLayout(this);
    m_rootLayout->setSizeConstraint(QLayout::SetNoConstraint);
    m_rootLayout->setContentsMargins(sidebar ? 8 : 12, sidebar ? 8 : 12, sidebar ? 8 : 12,
                                     sidebar ? 8 : 12);
    m_rootLayout->setSpacing(sidebar ? 6 : 8);

    m_addRow = new QWidget(this);
    auto* addRow = new QHBoxLayout(m_addRow);
    addRow->setContentsMargins(0, 0, 0, 0);
    addRow->setSpacing(8);

    m_urlInput = new QLineEdit(m_addRow);
    m_urlInput->setMinimumWidth(0);
    m_urlInput->setPlaceholderText(
        sidebar ? QStringLiteral("Paste a channel URL")
                : QStringLiteral("Paste a Twitch, Kick, or YouTube channel URL"));
    m_urlInput->setClearButtonEnabled(true);

    auto* addButton = new QPushButton(sidebar ? QStringLiteral("Add") : QStringLiteral("Add channel"),
                                      m_addRow);
    addButton->setMinimumWidth(0);

    addRow->addWidget(m_urlInput, 1);
    addRow->addWidget(addButton);
    m_rootLayout->addWidget(m_addRow);

    if (sidebar) {
        m_compactAddButton = new QToolButton(this);
        m_compactAddButton->setObjectName(QStringLiteral("compactAddButton"));
        m_compactAddButton->setText(QStringLiteral("+"));
        m_compactAddButton->setToolTip(QStringLiteral("Add a channel URL"));
        m_compactAddButton->setAccessibleName(QStringLiteral("Add a channel URL"));
        m_compactAddButton->setCursor(Qt::PointingHandCursor);
        m_compactAddButton->setFixedSize(32, 32);
        m_compactAddButton->setStyleSheet(QStringLiteral(
            "QToolButton { background: transparent; color: #e6e8ec; border: 1px solid #4b5160;"
            " border-radius: 16px; font-size: 18px; font-weight: bold; padding: 0; }"
            "QToolButton:hover { background: #262a31; border-color: #3d7eff; }"
            "QToolButton:pressed { background: #3d7eff; border-color: #3d7eff; }"));
        m_compactAddButton->hide();
        m_rootLayout->addWidget(m_compactAddButton, 0, Qt::AlignHCenter);
        connect(m_compactAddButton, &QToolButton::clicked, this, &ChannelBrowserPage::promptForUrl);

        m_newChatButton = new NewChatButton(this);
        m_rootLayout->addWidget(m_newChatButton, 0, Qt::AlignHCenter);
        connect(m_newChatButton, &NewChatButton::clicked, this, &ChannelBrowserPage::newChatRequested);
    }

    m_notice = new QLabel(this);
    m_notice->setWordWrap(true);
    m_notice->setVisible(false);
    m_rootLayout->addWidget(m_notice);

    auto* scrollArea = new QScrollArea(this);
    scrollArea->setWidgetResizable(true);
    scrollArea->setFrameShape(QFrame::NoFrame);
    scrollArea->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_scrollArea = scrollArea;
    scrollArea->viewport()->installEventFilter(this);

    m_scrollContent = new QWidget(scrollArea);
    m_grid = new QGridLayout(m_scrollContent);
    m_grid->setContentsMargins(0, 0, 0, 0);
    m_grid->setHorizontalSpacing(12);
    m_grid->setVerticalSpacing(12);
    m_grid->setAlignment(Qt::AlignTop);

    m_emptyLabel = new QLabel(
        QStringLiteral("No channels yet.\nPaste a channel URL above to add a stream."), m_scrollContent);
    m_emptyLabel->setAlignment(Qt::AlignCenter);
    m_emptyLabel->setWordWrap(true);
    m_emptyLabel->setMinimumHeight(220);
    m_emptyLabel->setStyleSheet(QStringLiteral("color: #7a7f8a; font-size: 15px;"));

    scrollArea->setWidget(m_scrollContent);
    m_rootLayout->addWidget(scrollArea, 1);

    if (sidebar) {
        auto* expandRow = new QHBoxLayout();
        expandRow->addStretch(1);

        auto* expandButton = new QToolButton(this);
        expandButton->setObjectName(QStringLiteral("expandBrowserButton"));
        expandButton->setIcon(makeExpandIcon());
        expandButton->setIconSize(QSize(18, 18));
        expandButton->setFixedSize(32, 32);
        expandButton->setCursor(Qt::PointingHandCursor);
        expandButton->setToolTip(QStringLiteral("Open full channel browser"));
        expandButton->setAccessibleName(QStringLiteral("Open full channel browser"));
        expandButton->setStyleSheet(QStringLiteral(
            "QToolButton { background: transparent; border: 1px solid #333842; border-radius: 4px; }"
            "QToolButton:hover { background: #2a2f38; border-color: #4b5160; }"
            "QToolButton:pressed { background: #3d7eff; border-color: #3d7eff; }"));

        expandRow->addWidget(expandButton);
        m_rootLayout->addLayout(expandRow);

        connect(expandButton, &QToolButton::clicked, this, &ChannelBrowserPage::expandRequested);
    }

    connect(addButton, &QPushButton::clicked, this, &ChannelBrowserPage::submitUrl);
    connect(m_urlInput, &QLineEdit::returnPressed, this, &ChannelBrowserPage::submitUrl);

    // Keeps the live uptime on the tiles moving between status probes without
    // any network or subprocess work.
    m_uptimeTimer = new QTimer(this);
    m_uptimeTimer->setInterval(30000);
    connect(m_uptimeTimer, &QTimer::timeout, this, [this]() {
        for (ChannelTile* tile : std::as_const(m_tiles)) {
            tile->updateLiveUptime();
        }
    });
    m_uptimeTimer->start();

    rebuildTiles();
}

bool ChannelBrowserPage::eventFilter(QObject* watched, QEvent* event)
{
    if (m_scrollArea && watched == m_scrollArea->viewport() && event->type() == QEvent::Resize) {
        updateTileSizes();
    }
    return QWidget::eventFilter(watched, event);
}

void ChannelBrowserPage::resizeEvent(QResizeEvent* event)
{
    QWidget::resizeEvent(event);
    updateTileSizes();
}

void ChannelBrowserPage::showEvent(QShowEvent* event)
{
    QWidget::showEvent(event);
    if (m_uptimeTimer) {
        m_uptimeTimer->start();
    }
    QTimer::singleShot(0, this, &ChannelBrowserPage::updateTileSizes);
}

void ChannelBrowserPage::hideEvent(QHideEvent* event)
{
    if (m_uptimeTimer) {
        m_uptimeTimer->stop();
    }
    QWidget::hideEvent(event);
}

void ChannelBrowserPage::setChatAvailable(bool available)
{
    m_chatAvailable = available;
    if (!m_newChatButton) {
        return;
    }
    m_newChatButton->setEnabled(available);
    if (available) {
        m_newChatButton->setToolTip(
            QStringLiteral("Create a new chat tile. Drag onto a pane to split it there."));
        m_newChatButton->setAccessibleDescription(QStringLiteral(
            "Press to create a new chat tile, or drag onto a player pane to split it on that side."));
    } else {
        m_newChatButton->setToolTip(QStringLiteral(
            "Chat is disabled until the WebView2 runtime is installed in Settings > Components."));
        m_newChatButton->setAccessibleDescription(QStringLiteral(
            "New chat is disabled until the WebView2 runtime is installed in Settings > Components."));
    }
}

void ChannelBrowserPage::setChannels(const QList<Channel>& sortedChannels)
{
    bool sameOrder = m_channels.size() == sortedChannels.size();
    if (sameOrder) {
        for (int index = 0; index < sortedChannels.size(); ++index) {
            if (m_channels.at(index).id != sortedChannels.at(index).id) {
                sameOrder = false;
                break;
            }
        }
    }

    m_channels = sortedChannels;

    QSet<qint64> present;
    for (const Channel& channel : m_channels) {
        present.insert(channel.id);
    }
    for (auto iterator = m_previews.begin(); iterator != m_previews.end();) {
        if (!present.contains(iterator.key())) {
            iterator = m_previews.erase(iterator);
        } else {
            ++iterator;
        }
    }
    for (auto iterator = m_avatars.begin(); iterator != m_avatars.end();) {
        if (!present.contains(iterator.key())) {
            iterator = m_avatars.erase(iterator);
        } else {
            ++iterator;
        }
    }

    if (sameOrder) {
        // Status-only updates keep the tiles (and keyboard focus) in place.
        for (const Channel& channel : std::as_const(m_channels)) {
            if (ChannelTile* tile = m_tiles.value(channel.id)) {
                tile->setChannel(channel);
            }
        }
        return;
    }

    rebuildTiles();
}

void ChannelBrowserPage::setPreview(qint64 channelId, const QImage& image)
{
    if (image.isNull()) {
        return;
    }
    m_previews.insert(channelId, image);
    if (ChannelTile* tile = m_tiles.value(channelId)) {
        tile->setPreview(image);
    }
}

void ChannelBrowserPage::setPreviewUnavailable(qint64 channelId)
{
    m_previews.remove(channelId);
    if (ChannelTile* tile = m_tiles.value(channelId)) {
        tile->clearPreview();
    }
}

void ChannelBrowserPage::setAvatar(qint64 channelId, const QImage& image)
{
    if (image.isNull()) {
        return;
    }
    m_avatars.insert(channelId, image);
    if (ChannelTile* tile = m_tiles.value(channelId)) {
        tile->setAvatar(image);
    }
}

void ChannelBrowserPage::setAvatarUnavailable(qint64 channelId)
{
    m_avatars.remove(channelId);
    if (ChannelTile* tile = m_tiles.value(channelId)) {
        tile->clearAvatar();
    }
}

void ChannelBrowserPage::rebuildTiles()
{
    const auto tiles = m_tiles;
    for (ChannelTile* tile : tiles) {
        m_grid->removeWidget(tile);
        tile->hide();
        tile->deleteLater();
    }
    m_tiles.clear();

    if (m_emptyLabel) {
        m_grid->removeWidget(m_emptyLabel);
        m_emptyLabel->setVisible(m_channels.isEmpty());
        if (m_channels.isEmpty()) {
            m_grid->addWidget(m_emptyLabel, 0, 0, 1, m_columns);
        }
    }

    int index = 0;
    for (const Channel& channel : m_channels) {
        auto* tile = new ChannelTile(m_scrollContent);
        tile->setDragEnabled(m_mode == Mode::Sidebar);
        tile->setCompact(m_compact);
        tile->setChannel(channel);
        if (m_previews.contains(channel.id)) {
            tile->setPreview(m_previews.value(channel.id));
        }
        if (m_avatars.contains(channel.id)) {
            tile->setAvatar(m_avatars.value(channel.id));
        }

        connect(tile, &ChannelTile::openRequested, this, &ChannelBrowserPage::channelOpenRequested);
        connect(tile, &ChannelTile::addRequested, this, &ChannelBrowserPage::channelAddRequested);
        connect(tile, &ChannelTile::contextMenuRequested, this, &ChannelBrowserPage::showContextMenu);

        const int row = index / m_columns;
        const int column = index % m_columns;
        m_grid->addWidget(tile, row, column);
        m_tiles.insert(channel.id, tile);
        ++index;
    }

    // Geometry is only final after the scroll area has laid out its viewport.
    QTimer::singleShot(0, this, &ChannelBrowserPage::updateTileSizes);
}

void ChannelBrowserPage::updateTileSizes()
{
    const bool compact = m_mode == Mode::Sidebar && width() < kCompactSidebarWidth;
    if (compact != m_compact) {
        applyCompactMode(compact);
        m_rootLayout->activate();
    }

    if (!m_scrollArea || !m_grid || m_tiles.isEmpty()) {
        return;
    }

    const int available = m_scrollArea->viewport()->width();
    if (available <= 0) {
        return;
    }

    const int spacing = m_grid->horizontalSpacing();
    const int minimumTileWidth = m_compact ? 32 : 120;
    const int width = qMax(minimumTileWidth,
                           (available - spacing * (m_columns - 1)) / m_columns);
    if (m_compact && m_compactAddButton) {
        const int buttonSize = qMax(24, width);
        if (m_compactAddButton->width() != buttonSize) {
            m_compactAddButton->setFixedSize(buttonSize, buttonSize);
            const int radius = qRound(buttonSize / 2.0);
            const int fontSize = qBound(14, qRound(buttonSize * 0.56), 32);
            m_compactAddButton->setStyleSheet(QStringLiteral(
                "QToolButton { background: transparent; color: #e6e8ec; border: 1px solid #4b5160;"
                " border-radius: %1px; font-size: %2px; font-weight: bold; padding: 0; }"
                "QToolButton:hover { background: #262a31; border-color: #3d7eff; }"
                "QToolButton:pressed { background: #3d7eff; border-color: #3d7eff; }")
                .arg(radius)
                .arg(fontSize));
        }
    }
    for (ChannelTile* tile : std::as_const(m_tiles)) {
        if (tile) {
            tile->setCompact(m_compact);
            tile->fitToWidth(width);
        }
    }
}

void ChannelBrowserPage::applyCompactMode(bool compact)
{
    m_compact = compact;
    if (m_rootLayout) {
        const int margin = compact ? 2 : 8;
        m_rootLayout->setContentsMargins(margin, margin, margin, margin);
        m_rootLayout->setSpacing(compact ? 4 : 6);
    }
    if (m_scrollArea) {
        m_scrollArea->setVerticalScrollBarPolicy(compact ? Qt::ScrollBarAlwaysOff
                                                         : Qt::ScrollBarAsNeeded);
    }
    if (m_grid) {
        m_grid->setHorizontalSpacing(compact ? 0 : 12);
        m_grid->setVerticalSpacing(compact ? 8 : 12);
    }
    if (m_addRow) {
        m_addRow->setVisible(!compact);
    }
    if (m_compactAddButton) {
        m_compactAddButton->setVisible(compact);
    }
    if (m_notice) {
        m_notice->setVisible(!compact && !m_notice->text().isEmpty());
    }
    if (m_emptyLabel) {
        m_emptyLabel->setText(compact
                                  ? QStringLiteral("No channels yet.")
                                  : QStringLiteral("No channels yet.\nPaste a channel URL above to add a stream."));
    }
}

bool ChannelBrowserPage::addChannelUrl(const QString& text, QString* error)
{
    if (text.isEmpty()) {
        if (error) {
            *error = QStringLiteral("Paste a channel URL first.");
        }
        return false;
    }

    const auto parsed = m_registry.parse(text);
    if (!parsed) {
        if (error) {
            *error = QStringLiteral("This URL does not identify a supported channel. "
                                    "Twitch, Kick, and YouTube channel URLs are supported.");
        }
        return false;
    }

    QString addError;
    if (!m_catalog.add(*parsed, &addError)) {
        if (error) {
            *error = addError;
        }
        return false;
    }

    showNotice(QStringLiteral("Added %1.").arg(parsed->displayName), false);
    return true;
}

void ChannelBrowserPage::submitUrl()
{
    QString error;
    if (!addChannelUrl(m_urlInput->text().trimmed(), &error)) {
        showNotice(error, true);
        return;
    }
    m_urlInput->clear();
}

void ChannelBrowserPage::promptForUrl()
{
    bool accepted = false;
    const QString text = QInputDialog::getText(
        this, QStringLiteral("Add channel"),
        QStringLiteral("Paste a Twitch, Kick, or YouTube channel URL:"), QLineEdit::Normal,
        QString(), &accepted);
    if (!accepted) {
        return;
    }

    QString error;
    if (!addChannelUrl(text.trimmed(), &error)) {
        QMessageBox::warning(this, QStringLiteral("Add channel"), error);
    }
}

void ChannelBrowserPage::showNotice(const QString& message, bool error)
{
    m_notice->setText(message);
    m_notice->setStyleSheet(error ? QStringLiteral("color: #ff6b6b;") : QStringLiteral("color: #37d67a;"));
    m_notice->setVisible(!m_compact && !message.isEmpty());
}

void ChannelBrowserPage::showContextMenu(qint64 channelId, const QPoint& globalPosition)
{
    const Channel* channel = m_catalog.find(channelId);
    if (!channel) {
        return;
    }

    QMenu menu(this);
    QAction* openAction = menu.addAction(QStringLiteral("Open in Player"));
    QAction* copyAction = menu.addAction(QStringLiteral("Copy URL"));
    menu.addSeparator();
    QAction* removeAction = menu.addAction(QStringLiteral("Remove"));

    QAction* chosen = menu.exec(globalPosition);
    if (chosen == openAction) {
        emit channelOpenRequested(channelId);
    } else if (chosen == copyAction) {
        QGuiApplication::clipboard()->setText(channel->canonicalUrl);
        showNotice(QStringLiteral("Copied %1.").arg(channel->canonicalUrl), false);
    } else if (chosen == removeAction) {
        emit channelRemoveRequested(channelId);
    }
}
