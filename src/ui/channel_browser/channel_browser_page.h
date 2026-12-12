#pragma once

#include "core/channel/channel.h"

#include <QHash>
#include <QImage>
#include <QWidget>

class ChannelCatalog;
class ChannelTile;
class PlatformRegistry;
class QGridLayout;
class QLabel;
class QLineEdit;

// Two-column (configurable) channel browser with previews and paste-a-URL add.
class ChannelBrowserPage final : public QWidget
{
    Q_OBJECT

public:
    ChannelBrowserPage(const PlatformRegistry& registry, ChannelCatalog& catalog, int columns,
                       QWidget* parent = nullptr);

    void setChannels(const QList<Channel>& sortedChannels);
    void setPreview(qint64 channelId, const QImage& image);
    void setPreviewUnavailable(qint64 channelId);

signals:
    void channelOpenRequested(qint64 channelId);
    void channelAddRequested(qint64 channelId);
    void channelRemoveRequested(qint64 channelId);
    void channelCopyUrlRequested(qint64 channelId);

private:
    void rebuildTiles();
    void submitUrl();
    void showNotice(const QString& message, bool error);
    void showContextMenu(qint64 channelId, const QPoint& globalPosition);

    const PlatformRegistry& m_registry;
    ChannelCatalog& m_catalog;
    int m_columns = 2;

    QLineEdit* m_urlInput = nullptr;
    QLabel* m_notice = nullptr;
    QWidget* m_scrollContent = nullptr;
    QGridLayout* m_grid = nullptr;
    QLabel* m_emptyLabel = nullptr;

    QList<Channel> m_channels;
    QHash<qint64, ChannelTile*> m_tiles;
    QHash<qint64, QImage> m_previews;
};
