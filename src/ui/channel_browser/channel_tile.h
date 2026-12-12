#pragma once

#include "core/channel/channel.h"

#include <QFrame>
#include <QImage>

class QLabel;
class QToolButton;

// One channel tile in the browser. Clicking the tile opens the channel in the
// multi-view; the overlay button adds it without triggering the tile click.
class ChannelTile final : public QFrame
{
    Q_OBJECT

public:
    explicit ChannelTile(QWidget* parent = nullptr);

    void setChannel(const Channel& channel);
    void setPreview(const QImage& image);
    void clearPreview();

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
    void applyPreviewPixmap();

    qint64 m_channelId = 0;
    QImage m_preview;
    QLabel* m_previewLabel = nullptr;
    QLabel* m_nameLabel = nullptr;
    QLabel* m_platformLabel = nullptr;
    QLabel* m_statusLabel = nullptr;
    QToolButton* m_addButton = nullptr;
};
