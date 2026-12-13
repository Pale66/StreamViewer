#include "ui/channel_browser/channel_tile.h"

#include <QContextMenuEvent>
#include <QFont>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QLinearGradient>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPixmap>
#include <QResizeEvent>
#include <QToolButton>
#include <QVBoxLayout>

namespace {

constexpr qreal kPreviewAspectRatio = 16.0 / 9.0;

// A label whose height is always derived from its width, keeping previews at
// a strict 16:9 ratio. The browser page drives the exact size through
// ChannelTile::fitToWidth so the surrounding grid can compute row heights.
class PreviewLabel final : public QLabel
{
public:
    explicit PreviewLabel(QWidget* parent = nullptr)
        : QLabel(parent)
    {
        QSizePolicy policy(QSizePolicy::Ignored, QSizePolicy::Fixed);
        policy.setHeightForWidth(true);
        setSizePolicy(policy);
    }

    bool hasHeightForWidth() const override { return true; }
    int heightForWidth(int width) const override
    {
        return qMax(1, qRound(width / kPreviewAspectRatio));
    }
    QSize sizeHint() const override { return QSize(320, 180); }
    QSize minimumSizeHint() const override { return QSize(120, 68); }
};

QImage makePreviewBackground(const QSize& size)
{
    QImage canvas(size, QImage::Format_ARGB32_Premultiplied);
    QPainter painter(&canvas);
    QLinearGradient gradient(0, 0, 0, size.height());
    gradient.setColorAt(0.0, QColor(0x2a, 0x2e, 0x36));
    gradient.setColorAt(1.0, QColor(0x16, 0x18, 0x1d));
    painter.fillRect(canvas.rect(), gradient);
    return canvas;
}

} // namespace

ChannelTile::ChannelTile(QWidget* parent)
    : QFrame(parent)
{
    setObjectName(QStringLiteral("channelTile"));
    setFrameShape(QFrame::StyledPanel);
    setCursor(Qt::PointingHandCursor);
    setMinimumHeight(140);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
    setFocusPolicy(Qt::StrongFocus);

    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 8);
    layout->setSpacing(4);

    m_previewLabel = new PreviewLabel(this);
    m_previewLabel->setObjectName(QStringLiteral("channelPreview"));
    m_previewLabel->setAlignment(Qt::AlignCenter);
    m_previewLabel->setMinimumHeight(0);
    m_previewLabel->setText(QStringLiteral("Preview unavailable"));
    m_previewLabel->setStyleSheet(QStringLiteral("background: #202329; color: #7a7f8a;"));
    m_previewLabel->setAttribute(Qt::WA_TransparentForMouseEvents, true);
    layout->addWidget(m_previewLabel);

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
    m_addButton->setToolTip(QStringLiteral("Add to Player"));
    m_addButton->setAccessibleName(QStringLiteral("Add to Player"));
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
    m_online = channel.online;
    m_displayName = channel.displayName;

    m_nameLabel->setText(channel.displayName);
    m_platformLabel->setText(channel.platformId);
    m_statusLabel->setText(channel.online ? QStringLiteral("● Online") : QStringLiteral("● Offline"));
    m_statusLabel->setStyleSheet(channel.online ? QStringLiteral("color: #37d67a;")
                                                : QStringLiteral("color: #7a7f8a;"));
    setToolTip(QStringLiteral("%1\n%2").arg(channel.displayName, channel.canonicalUrl));
    setAccessibleName(QStringLiteral("%1, %2, %3")
                          .arg(channel.displayName, channel.platformId,
                               channel.online ? QStringLiteral("online") : QStringLiteral("offline")));
    setAccessibleDescription(QStringLiteral("Press Enter to open in Player. "
                                            "Use the add button to open it without switching views."));

    refreshPreview();
}

void ChannelTile::fitToWidth(int width)
{
    width = qMax(1, width);
    const int previewHeight = qMax(1, qRound(width / kPreviewAspectRatio));
    m_previewLabel->setFixedSize(width, previewHeight);

    // The tile height follows from the fixed preview plus the info block, so
    // the surrounding grid reserves exactly the space a 16:9 preview needs.
    if (QLayout* tileLayout = layout()) {
        tileLayout->invalidate();
        tileLayout->activate();
        const int tileHeight = tileLayout->sizeHint().height();
        setFixedSize(width, qMax(tileHeight, previewHeight));
    } else {
        setFixedWidth(width);
    }

    refreshPreview();
}

void ChannelTile::setPreview(const QImage& image)
{
    if (image.isNull()) {
        return;
    }
    m_preview = image;
    if (m_online) {
        refreshPreview();
    }
}

void ChannelTile::setAvatar(const QImage& image)
{
    if (image.isNull()) {
        return;
    }
    m_avatar = image;
    if (!m_online) {
        refreshPreview();
    }
}

void ChannelTile::clearPreview()
{
    m_preview = QImage();
    if (m_online) {
        refreshPreview();
    }
}

void ChannelTile::clearAvatar()
{
    m_avatar = QImage();
    if (!m_online) {
        refreshPreview();
    }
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

    refreshPreview();
}

void ChannelTile::refreshPreview()
{
    const QSize target = m_previewLabel->size();
    if (target.isEmpty()) {
        return;
    }

    if (!m_online) {
        m_previewLabel->setStyleSheet(QStringLiteral("background: #17191d;"));
        m_previewLabel->setText(QString());
        if (!m_avatar.isNull()) {
            m_previewLabel->setPixmap(QPixmap::fromImage(renderAvatarCard(m_avatar, target)));
        } else {
            m_previewLabel->setPixmap(QPixmap::fromImage(renderOfflinePlaceholder(target)));
        }
        return;
    }

    m_previewLabel->setStyleSheet(QStringLiteral("background: #202329; color: #7a7f8a;"));
    if (!m_preview.isNull()) {
        m_previewLabel->setText(QString());
        applyLivePreview();
    } else {
        m_previewLabel->setPixmap(QPixmap());
        m_previewLabel->setText(QStringLiteral("Preview unavailable"));
    }
}

void ChannelTile::applyLivePreview()
{
    if (m_preview.isNull()) {
        return;
    }
    const QSize target = m_previewLabel->size();
    if (target.width() <= 0 || target.height() <= 0) {
        return;
    }

    // Cover the 16:9 box and crop the overflow instead of distorting the frame.
    const QImage scaled = m_preview.scaled(target, Qt::KeepAspectRatioByExpanding,
                                           Qt::SmoothTransformation);
    const QRect crop((scaled.width() - target.width()) / 2,
                     (scaled.height() - target.height()) / 2,
                     target.width(), target.height());
    m_previewLabel->setPixmap(QPixmap::fromImage(scaled.copy(crop)));
}

QImage ChannelTile::renderAvatarCard(const QImage& avatar, const QSize& size) const
{
    if (avatar.isNull() || size.isEmpty()) {
        return QImage();
    }

    QImage canvas = makePreviewBackground(size);
    QPainter painter(&canvas);
    painter.setRenderHint(QPainter::Antialiasing, true);
    painter.setRenderHint(QPainter::SmoothPixmapTransform, true);

    const int maxAvatar = qMax(1, qMin(size.width(), size.height()) - 8);
    const int avatarSize = qMax(1, qMin(qRound(size.height() * 0.66), maxAvatar));

    QImage scaled = avatar.scaled(avatarSize, avatarSize, Qt::KeepAspectRatioByExpanding,
                                  Qt::SmoothTransformation);
    const QRect crop((scaled.width() - avatarSize) / 2, (scaled.height() - avatarSize) / 2,
                     avatarSize, avatarSize);
    scaled = scaled.copy(crop);

    const QRectF target((size.width() - avatarSize) / 2.0, (size.height() - avatarSize) / 2.0,
                        avatarSize, avatarSize);
    QPainterPath clip;
    clip.addRoundedRect(target, avatarSize * 0.12, avatarSize * 0.12);

    painter.save();
    painter.setClipPath(clip);
    painter.drawImage(target, scaled);
    painter.restore();

    painter.setBrush(Qt::NoBrush);
    painter.setPen(QPen(QColor(255, 255, 255, 40), 1.5));
    painter.drawPath(clip);
    return canvas;
}

QImage ChannelTile::renderOfflinePlaceholder(const QSize& size) const
{
    if (size.isEmpty()) {
        return QImage();
    }

    QImage canvas = makePreviewBackground(size);
    QPainter painter(&canvas);
    painter.setRenderHint(QPainter::Antialiasing, true);

    const int diameter = qBound(28, qRound(size.height() * 0.34), 96);
    const QRectF badge((size.width() - diameter) / 2.0,
                       (size.height() - diameter) / 2.0 - size.height() * 0.05,
                       diameter, diameter);

    painter.setPen(Qt::NoPen);
    painter.setBrush(QColor(0x36, 0x3b, 0x45));
    painter.drawEllipse(badge);

    QFont letterFont = font();
    letterFont.setBold(true);
    letterFont.setPixelSize(qMax(12, qRound(diameter * 0.46)));
    painter.setFont(letterFont);
    painter.setPen(QColor(0x9a, 0xa2, 0xb1));
    const QString initial = m_displayName.trimmed().isEmpty()
        ? QStringLiteral("?")
        : m_displayName.trimmed().left(1).toUpper();
    painter.drawText(badge, Qt::AlignCenter, initial);

    QFont captionFont = font();
    captionFont.setPixelSize(qMax(9, qRound(size.height() * 0.075)));
    painter.setFont(captionFont);
    painter.setPen(QColor(0x7a, 0x7f, 0x8a));
    const QRectF caption(0, badge.bottom() + size.height() * 0.05, size.width(),
                         size.height() * 0.2);
    painter.drawText(caption, Qt::AlignHCenter | Qt::AlignTop, QStringLiteral("Offline"));
    return canvas;
}
