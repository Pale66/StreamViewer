#pragma once

#include "core/channel/channel.h"

#include <QDateTime>
#include <QFrame>
#include <QImage>
#include <QString>

class QFont;
class QLabel;
class QMouseEvent;
class QPainter;
class QToolButton;
class QVBoxLayout;

// One channel tile in the browser. Clicking the tile opens the channel in the
// Player page; the overlay button adds it without triggering the tile click.
// Sidebar tiles can also be dragged onto a player pane; pressing and moving far
// enough starts a drag instead of a click.
//
// In preview mode the preview area always occupies a 16:9 box. Online channels
// show the live frame; offline channels show the platform avatar when one could
// be resolved, otherwise a generated placeholder. In compact mode the tile is a
// square avatar-only button, with a green ring for online channels.
class ChannelTile final : public QFrame
{
    Q_OBJECT

public:
    explicit ChannelTile(QWidget* parent = nullptr);

    void setChannel(const Channel& channel);
    // Switches between the 16:9 preview tile and the compact avatar-only tile.
    void setCompact(bool compact);
    bool isCompact() const { return m_compact; }
    // Enables dragging the tile as a channel payload. Only the sidebar turns
    // this on, because only it has a player workspace next to it.
    void setDragEnabled(bool enabled);
    bool isDragEnabled() const { return m_dragEnabled; }
    // Sizes the tile for the given width in the current mode.
    void fitToWidth(int width);
    void setPreview(const QImage& image);
    void setAvatar(const QImage& image);
    void clearPreview();
    void clearAvatar();
    // Re-renders the live uptime from the stored start time. No network access.
    void updateLiveUptime();

    qint64 channelId() const { return m_channelId; }

signals:
    void openRequested(qint64 channelId);
    void addRequested(qint64 channelId);
    void contextMenuRequested(qint64 channelId, const QPoint& globalPosition);

protected:
    void mousePressEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;
    void contextMenuEvent(QContextMenuEvent* event) override;
    void keyPressEvent(QKeyEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;

private:
    void refreshPreview();
    void refreshCompactAvatar();
    void applyLivePreview();
    void updateAddButtonStyle();
    void updateToolTip();
    void paintLiveBadge(QPainter& painter, const QRectF& rect, const QFont& badgeFont,
                        const QString& text) const;
    QImage renderAvatarCard(const QImage& avatar, const QSize& size) const;
    QImage renderOfflinePlaceholder(const QSize& size) const;
    QImage renderCompactAvatar(const QSize& size) const;

    qint64 m_channelId = 0;
    bool m_online = false;
    bool m_compact = false;
    QString m_displayName;
    QString m_channelUrl;
    QDateTime m_liveSince;
    QPoint m_pressPosition;
    bool m_dragEnabled = false;
    bool m_leftPressed = false;
    bool m_dragStarted = false;
    QImage m_preview;
    QImage m_avatar;
    QVBoxLayout* m_layout = nullptr;
    QWidget* m_infoWidget = nullptr;
    QLabel* m_previewLabel = nullptr;
    QLabel* m_nameLabel = nullptr;
    QLabel* m_platformLabel = nullptr;
    QLabel* m_statusLabel = nullptr;
    QToolButton* m_addButton = nullptr;
};
