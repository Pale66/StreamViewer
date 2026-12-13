#pragma once

#include "core/channel/channel.h"

#include <QFrame>
#include <QImage>
#include <QString>

class QLabel;
class QToolButton;

// One channel tile in the browser. Clicking the tile opens the channel in the
// Player page; the overlay button adds it without triggering the tile click.
//
// The preview area always occupies a 16:9 box. Online channels show the live
// frame; offline channels show the platform avatar when one could be resolved,
// otherwise a generated placeholder.
class ChannelTile final : public QFrame
{
    Q_OBJECT

public:
    explicit ChannelTile(QWidget* parent = nullptr);

    void setChannel(const Channel& channel);
    // Sizes the tile so the preview keeps a strict 16:9 box at this width.
    void fitToWidth(int width);
    void setPreview(const QImage& image);
    void setAvatar(const QImage& image);
    void clearPreview();
    void clearAvatar();

    qint64 channelId() const { return m_channelId; }

signals:
    void openRequested(qint64 channelId);
    void addRequested(qint64 channelId);
    void contextMenuRequested(qint64 channelId, const QPoint& globalPosition);

protected:
    void mouseReleaseEvent(QMouseEvent* event) override;
    void contextMenuEvent(QContextMenuEvent* event) override;
    void keyPressEvent(QKeyEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;

private:
    void refreshPreview();
    void applyLivePreview();
    QImage renderAvatarCard(const QImage& avatar, const QSize& size) const;
    QImage renderOfflinePlaceholder(const QSize& size) const;

    qint64 m_channelId = 0;
    bool m_online = false;
    QString m_displayName;
    QImage m_preview;
    QImage m_avatar;
    QLabel* m_previewLabel = nullptr;
    QLabel* m_nameLabel = nullptr;
    QLabel* m_platformLabel = nullptr;
    QLabel* m_statusLabel = nullptr;
    QToolButton* m_addButton = nullptr;
};
