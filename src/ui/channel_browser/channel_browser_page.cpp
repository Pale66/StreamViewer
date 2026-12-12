#include "ui/channel_browser/channel_browser_page.h"

#include "core/channel/channel_catalog.h"
#include "core/platform/platform_registry.h"
#include "ui/channel_browser/channel_tile.h"

#include <QClipboard>
#include <QGridLayout>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QPushButton>
#include <QScrollArea>
#include <QSet>
#include <QVBoxLayout>

#include <utility>

ChannelBrowserPage::ChannelBrowserPage(const PlatformRegistry& registry, ChannelCatalog& catalog, int columns,
                                       QWidget* parent)
    : QWidget(parent)
    , m_registry(registry)
    , m_catalog(catalog)
    , m_columns(qMax(1, columns))
{
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(12, 12, 12, 12);
    layout->setSpacing(8);

    auto* addRow = new QHBoxLayout();
    addRow->setSpacing(8);

    m_urlInput = new QLineEdit(this);
    m_urlInput->setPlaceholderText(
        QStringLiteral("Paste a Twitch, Kick, or YouTube channel URL"));
    m_urlInput->setClearButtonEnabled(true);

    auto* addButton = new QPushButton(QStringLiteral("Add channel"), this);
    addButton->setDefault(true);

    addRow->addWidget(m_urlInput, 1);
    addRow->addWidget(addButton);
    layout->addLayout(addRow);

    m_notice = new QLabel(this);
    m_notice->setWordWrap(true);
    m_notice->setVisible(false);
    layout->addWidget(m_notice);

    auto* scrollArea = new QScrollArea(this);
    scrollArea->setWidgetResizable(true);
    scrollArea->setFrameShape(QFrame::NoFrame);

    m_scrollContent = new QWidget(scrollArea);
    m_grid = new QGridLayout(m_scrollContent);
    m_grid->setContentsMargins(0, 0, 0, 0);
    m_grid->setHorizontalSpacing(12);
    m_grid->setVerticalSpacing(12);
    m_grid->setAlignment(Qt::AlignTop);

    m_emptyLabel = new QLabel(
        QStringLiteral("No channels yet.\nPaste a channel URL above to add a stream."), m_scrollContent);
    m_emptyLabel->setAlignment(Qt::AlignCenter);
    m_emptyLabel->setMinimumHeight(220);
    m_emptyLabel->setStyleSheet(QStringLiteral("color: #7a7f8a; font-size: 15px;"));

    scrollArea->setWidget(m_scrollContent);
    layout->addWidget(scrollArea, 1);

    connect(addButton, &QPushButton::clicked, this, &ChannelBrowserPage::submitUrl);
    connect(m_urlInput, &QLineEdit::returnPressed, this, &ChannelBrowserPage::submitUrl);

    rebuildTiles();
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
        tile->setChannel(channel);
        if (m_previews.contains(channel.id)) {
            tile->setPreview(m_previews.value(channel.id));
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

    for (int column = 0; column < m_columns; ++column) {
        m_grid->setColumnStretch(column, 1);
    }
}

void ChannelBrowserPage::submitUrl()
{
    const QString text = m_urlInput->text().trimmed();
    if (text.isEmpty()) {
        showNotice(QStringLiteral("Paste a channel URL first."), true);
        return;
    }

    const auto parsed = m_registry.parse(text);
    if (!parsed) {
        showNotice(QStringLiteral("This URL does not identify a supported channel. "
                                  "Twitch, Kick, and YouTube channel URLs are supported."),
                   true);
        return;
    }

    QString error;
    if (!m_catalog.add(*parsed, &error)) {
        showNotice(error, true);
        return;
    }

    m_urlInput->clear();
    showNotice(QStringLiteral("Added %1.").arg(parsed->displayName), false);
}

void ChannelBrowserPage::showNotice(const QString& message, bool error)
{
    m_notice->setText(message);
    m_notice->setStyleSheet(error ? QStringLiteral("color: #ff6b6b;") : QStringLiteral("color: #37d67a;"));
    m_notice->setVisible(!message.isEmpty());
}

void ChannelBrowserPage::showContextMenu(qint64 channelId, const QPoint& globalPosition)
{
    const Channel* channel = m_catalog.find(channelId);
    if (!channel) {
        return;
    }

    QMenu menu(this);
    QAction* openAction = menu.addAction(QStringLiteral("Open in multi-view"));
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
