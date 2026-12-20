#pragma once

#include "core/channel/channel.h"

#include <QHash>
#include <QImage>
#include <QWidget>

class ChannelCatalog;
class ChannelTile;
class NewChatButton;
class PlatformRegistry;
class QGridLayout;
class QHideEvent;
class QLabel;
class QLineEdit;
class QResizeEvent;
class QScrollArea;
class QShowEvent;
class QTimer;
class QToolButton;
class QVBoxLayout;

// Channel browser used both as the full page and as a one-column sidebar.
// A narrow sidebar switches its tiles from previews to compact avatars.
class ChannelBrowserPage final : public QWidget
{
    Q_OBJECT

public:
    enum class Mode {
        FullPage,
        Sidebar,
    };

    ChannelBrowserPage(const PlatformRegistry& registry, ChannelCatalog& catalog, int columns,
                       Mode mode = Mode::FullPage, QWidget* parent = nullptr);

    void setChannels(const QList<Channel>& sortedChannels);
    // Enables or disables the sidebar New chat button depending on whether
    // the WebView2 runtime is available.
    void setChatAvailable(bool available);
    void setPreview(qint64 channelId, const QImage& image);
    void setPreviewUnavailable(qint64 channelId);
    void setAvatar(qint64 channelId, const QImage& image);
    void setAvatarUnavailable(qint64 channelId);

signals:
    void channelOpenRequested(qint64 channelId);
    void channelAddRequested(qint64 channelId);
    void channelRemoveRequested(qint64 channelId);
    void channelCopyUrlRequested(qint64 channelId);
    // Emitted by the sidebar-only New chat button.
    void newChatRequested();

    // Emitted by the sidebar-only expand button.
    void expandRequested();

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;
    void showEvent(QShowEvent* event) override;
    void hideEvent(QHideEvent* event) override;

private:
    void rebuildTiles();
    void updateTileSizes();
    void applyCompactMode(bool compact);
    bool addChannelUrl(const QString& text, QString* error);
    void submitUrl();
    void promptForUrl();
    void showNotice(const QString& message, bool error);
    void showContextMenu(qint64 channelId, const QPoint& globalPosition);

    const PlatformRegistry& m_registry;
    ChannelCatalog& m_catalog;
    int m_columns = 2;
    Mode m_mode = Mode::FullPage;
    bool m_compact = false;
    bool m_chatAvailable = true;

    QVBoxLayout* m_rootLayout = nullptr;
    QWidget* m_addRow = nullptr;
    QToolButton* m_compactAddButton = nullptr;
    NewChatButton* m_newChatButton = nullptr;
    QLineEdit* m_urlInput = nullptr;
    QLabel* m_notice = nullptr;
    QScrollArea* m_scrollArea = nullptr;
    QWidget* m_scrollContent = nullptr;
    QGridLayout* m_grid = nullptr;
    QLabel* m_emptyLabel = nullptr;

    QList<Channel> m_channels;
    QHash<qint64, ChannelTile*> m_tiles;
    QHash<qint64, QImage> m_previews;
    QHash<qint64, QImage> m_avatars;
    QTimer* m_uptimeTimer = nullptr;
};
