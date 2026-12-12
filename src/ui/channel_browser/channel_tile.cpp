#include "ui/channel_browser/channel_tile.h"

#include <QContextMenuEvent>
#include <QFont>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QMouseEvent>
#include <QPixmap>
#include <QResizeEvent>
#include <QToolButton>
#include <QVBoxLayout>

ChannelTile::ChannelTile(QWidget* parent)
    : QFrame(parent)
{
    setObjectName(QStringLiteral("channelTile"));
    setFrameShape(QFrame::StyledPanel);
    setCursor(Qt::PointingHandCursor);
    setMinimumHeight(200);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
    setFocusPolicy(Qt::StrongFocus);

    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 8);
    layout->setSpacing(4);

    m_previewLabel = new QLabel(this);
    m_previewLabel->setObjectName(QStringLiteral("channelPreview"));
    m_previewLabel->setAlignment(Qt::AlignCenter);
    m_previewLabel->setMinimumHeight(140);
    m_previewLabel->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Expanding);
    m_previewLabel->setText(QStringLiteral("Preview unavailable"));
    m_previewLabel->setStyleSheet(QStringLiteral("background: #202329; color: #7a7f8a;"));
    m_previewLabel->setAttribute(Qt::WA_TransparentForMouseEvents, true);
    layout->addWidget(m_previewLabel, 1);

    auto* infoLayout = new QVBoxLayout();
    infoLayout->setContentsMargins(8, 0, 8, 0);
    infoLayout->setSpacing(2);

    auto* topRow = new QHBoxLayout();
    topRow->setSpacing(6);

    m_nameLabel = new QLabel(this);
    m_nameLabel->setObjectName(QStringLiteral("channelName"));
    QFont nameFont = m_nameLabel->font();
    nameFont.setBold(true);
    m_nameLabel->setFont(nameFont);
    m_nameLabel->setTextInteractionFlags(Qt::NoTextInteraction);
    m_nameLabel->setAttribute(Qt::WA_TransparentForMouseEvents, true);

    m_statusLabel = new QLabel(this);
    m_statusLabel->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    m_statusLabel->setAttribute(Qt::WA_TransparentForMouseEvents, true);

    topRow->addWidget(m_nameLabel, 1);
    topRow->addWidget(m_statusLabel);

    m_platformLabel = new QLabel(this);
    m_platformLabel->setStyleSheet(QStringLiteral("color: #7a7f8a;"));
    m_platformLabel->setAttribute(Qt::WA_TransparentForMouseEvents, true);

    infoLayout->addLayout(topRow);
    infoLayout->addWidget(m_platformLabel);
    layout->addLayout(infoLayout);

    m_addButton = new QToolButton(this);
    m_addButton->setText(QStringLiteral("+"));
    m_addButton->setToolTip(QStringLiteral("Add to multi-view"));
    m_addButton->setAccessibleName(QStringLiteral("Add to multi-view"));
    m_addButton->setCursor(Qt::PointingHandCursor);
    m_addButton->setFixedSize(28, 28);
    m_addButton->setStyleSheet(QStringLiteral(
        "QToolButton { background: rgba(20, 22, 26, 200); color: white; border-radius: 14px;"
        " font-size: 18px; font-weight: bold; }"
        "QToolButton:hover { background: #3d7eff; }"));
    m_addButton->raise();

    connect(m_addButton, &QToolButton::clicked, this, [this]() { emit addRequested(m_channelId); });

    setStyleSheet(QStringLiteral(
        "QFrame#channelTile { background: #262a31; border: 1px solid #333842; border-radius: 6px; }"
        "QFrame#channelTile:hover { border-color: #4b5160; }"
        "QFrame#channelTile:focus { border-color: #3d7eff; }"
        "QLabel { color: #e6e8ec; }"
        "QLabel#channelName { font-size: 14px; }"));
}

void ChannelTile::setChannel(const Channel& channel)
{
    m_channelId = channel.id;
    m_nameLabel->setText(channel.displayName);
    m_platformLabel->setText(channel.platformId);
    m_statusLabel->setText(channel.online ? QStringLiteral("● Online") : QStringLiteral("● Offline"));
    m_statusLabel->setStyleSheet(channel.online ? QStringLiteral("color: #37d67a;")
                                                : QStringLiteral("color: #7a7f8a;"));
    setToolTip(QStringLiteral("%1\n%2").arg(channel.displayName, channel.canonicalUrl));
    setAccessibleName(QStringLiteral("%1, %2, %3")
                          .arg(channel.displayName, channel.platformId,
                               channel.online ? QStringLiteral("online") : QStringLiteral("offline")));
    setAccessibleDescription(QStringLiteral("Press Enter to open in multi-view. "
                                            "Use the add button to open it without switching views."));
    if (m_preview.isNull()) {
        m_previewLabel->setText(QStringLiteral("Preview unavailable"));
    }
}

void ChannelTile::setPreview(const QImage& image)
{
    if (image.isNull()) {
        return;
    }
    m_preview = image;
    m_previewLabel->setText(QString());
    applyPreviewPixmap();
}

void ChannelTile::clearPreview()
{
    m_preview = QImage();
    m_previewLabel->setPixmap(QPixmap());
    m_previewLabel->setText(QStringLiteral("Preview unavailable"));
}

void ChannelTile::mouseReleaseEvent(QMouseEvent* event)
{
    if (event->button() == Qt::LeftButton) {
        setFocus(Qt::MouseFocusReason);
        emit openRequested(m_channelId);
        event->accept();
        return;
    }
    QFrame::mouseReleaseEvent(event);
}

void ChannelTile::keyPressEvent(QKeyEvent* event)
{
    switch (event->key()) {
    case Qt::Key_Return:
    case Qt::Key_Enter:
    case Qt::Key_Space:
        emit openRequested(m_channelId);
        event->accept();
        return;
    case Qt::Key_Menu:
        emit contextMenuRequested(m_channelId, mapToGlobal(rect().center()));
        event->accept();
        return;
    case Qt::Key_F10:
        if (event->modifiers().testFlag(Qt::ShiftModifier)) {
            emit contextMenuRequested(m_channelId, mapToGlobal(rect().center()));
            event->accept();
            return;
        }
        break;
    default:
        break;
    }
    QFrame::keyPressEvent(event);
}

void ChannelTile::contextMenuEvent(QContextMenuEvent* event)
{
    emit contextMenuRequested(m_channelId, event->globalPos());
    event->accept();
}

void ChannelTile::resizeEvent(QResizeEvent* event)
{
    QFrame::resizeEvent(event);

    const int buttonMargin = 8;
    m_addButton->move(width() - m_addButton->width() - buttonMargin,
                      m_previewLabel->y() + buttonMargin);
    m_addButton->raise();

    applyPreviewPixmap();
}

void ChannelTile::applyPreviewPixmap()
{
    if (m_preview.isNull()) {
        return;
    }
    const QSize target = m_previewLabel->size();
    if (target.width() <= 0 || target.height() <= 0) {
        return;
    }
    m_previewLabel->setPixmap(QPixmap::fromImage(
        m_preview.scaled(target, Qt::KeepAspectRatioByExpanding, Qt::SmoothTransformation)));
}
