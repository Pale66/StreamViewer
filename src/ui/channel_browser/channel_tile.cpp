#include "ui/channel_browser/channel_tile.h"

#include "core/channel/channel_drag.h"
#include "core/player/live_time.h"

#include <QApplication>
#include <QContextMenuEvent>
#include <QDrag>
#include <QFont>
#include <QFontMetrics>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QLinearGradient>
#include <QMimeData>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPixmap>
#include <QResizeEvent>
#include <QStringList>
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

// A small name badge follows the pointer while a channel is dragged.
QPixmap makeDragPixmap(const QString& displayName)
{
    QFont font;
    font.setBold(true);
    font.setPointSize(9);
    const QFontMetrics metrics(font);
    const QString text = metrics.elidedText(displayName, Qt::ElideRight, 180);
    const QSize size(qBound(80, metrics.horizontalAdvance(text) + 28, 220), 34);

    QPixmap pixmap(size);
    pixmap.fill(Qt::transparent);

    QPainter painter(&pixmap);
    painter.setRenderHint(QPainter::Antialiasing, true);
    painter.setPen(QPen(QColor(0x3d, 0x7e, 0xff), 1.5));
    painter.setBrush(QColor(24, 26, 30, 225));
    painter.drawRoundedRect(QRectF(0.75, 0.75, size.width() - 1.5, size.height() - 1.5), 8.0, 8.0);

    painter.setFont(font);
    painter.setPen(QColor(0xe6, 0xe8, 0xec));
    painter.drawText(pixmap.rect(), Qt::AlignCenter, text);
    return pixmap;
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

    m_layout = new QVBoxLayout(this);
    m_layout->setContentsMargins(0, 0, 0, 8);
    m_layout->setSpacing(4);

    m_previewLabel = new PreviewLabel(this);
    m_previewLabel->setObjectName(QStringLiteral("channelPreview"));
    m_previewLabel->setAlignment(Qt::AlignCenter);
    m_previewLabel->setMinimumHeight(0);
    m_previewLabel->setText(QStringLiteral("Preview unavailable"));
    m_previewLabel->setStyleSheet(QStringLiteral("background: #202329; color: #7a7f8a;"));
    m_previewLabel->setAttribute(Qt::WA_TransparentForMouseEvents, true);
    m_layout->addWidget(m_previewLabel);

    m_infoWidget = new QWidget(this);
    auto* infoLayout = new QVBoxLayout(m_infoWidget);
    infoLayout->setContentsMargins(8, 0, 8, 0);
    infoLayout->setSpacing(2);

    auto* topRow = new QHBoxLayout();
    topRow->setSpacing(6);

    m_nameLabel = new QLabel(m_infoWidget);
    m_nameLabel->setObjectName(QStringLiteral("channelName"));
    QFont nameFont = m_nameLabel->font();
    nameFont.setBold(true);
    m_nameLabel->setFont(nameFont);
    m_nameLabel->setTextInteractionFlags(Qt::NoTextInteraction);
    m_nameLabel->setAttribute(Qt::WA_TransparentForMouseEvents, true);

    m_statusLabel = new QLabel(m_infoWidget);
    m_statusLabel->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    m_statusLabel->setAttribute(Qt::WA_TransparentForMouseEvents, true);

    topRow->addWidget(m_nameLabel, 1);
    topRow->addWidget(m_statusLabel);

    m_platformLabel = new QLabel(m_infoWidget);
    m_platformLabel->setStyleSheet(QStringLiteral("color: #7a7f8a;"));
    m_platformLabel->setAttribute(Qt::WA_TransparentForMouseEvents, true);

    infoLayout->addLayout(topRow);
    infoLayout->addWidget(m_platformLabel);
    m_layout->addWidget(m_infoWidget);

    m_addButton = new QToolButton(this);
    m_addButton->setText(QStringLiteral("+"));
    m_addButton->setToolTip(QStringLiteral("Add to Player"));
    m_addButton->setAccessibleName(QStringLiteral("Add to Player"));
    m_addButton->setCursor(Qt::PointingHandCursor);
    updateAddButtonStyle();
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
    m_channelUrl = channel.canonicalUrl;
    m_liveSince = channel.liveSince;

    m_nameLabel->setText(channel.displayName);
    m_platformLabel->setText(channel.platformId);
    m_statusLabel->setText(channel.online ? QStringLiteral("● Online") : QStringLiteral("● Offline"));
    m_statusLabel->setStyleSheet(channel.online ? QStringLiteral("color: #37d67a;")
                                                : QStringLiteral("color: #7a7f8a;"));
    updateToolTip();
    setAccessibleName(QStringLiteral("%1, %2, %3")
                          .arg(channel.displayName, channel.platformId,
                               channel.online ? QStringLiteral("online") : QStringLiteral("offline")));
    setAccessibleDescription(m_dragEnabled
                                 ? QStringLiteral("Press Enter to open in Player, or drag onto a player "
                                                  "pane to split it there. Use the add button to open it "
                                                  "without switching views.")
                                 : QStringLiteral("Press Enter to open in Player. "
                                                  "Use the add button to open it without switching views."));

    refreshPreview();
}

void ChannelTile::setDragEnabled(bool enabled)
{
    if (m_dragEnabled == enabled) {
        return;
    }
    m_dragEnabled = enabled;
    if (!enabled) {
        m_leftPressed = false;
        m_dragStarted = false;
    }
    updateToolTip();
    setAccessibleDescription(m_dragEnabled
                                 ? QStringLiteral("Press Enter to open in Player, or drag onto a player "
                                                  "pane to split it there. Use the add button to open it "
                                                  "without switching views.")
                                 : QStringLiteral("Press Enter to open in Player. "
                                                  "Use the add button to open it without switching views."));
}

void ChannelTile::updateLiveUptime()
{
    updateToolTip();
    refreshPreview();
}

void ChannelTile::updateToolTip()
{
    const QString uptime = m_online
        ? live_time::formatUptime(m_liveSince, QDateTime::currentDateTimeUtc(), false)
        : QString();

    QStringList lines {m_displayName};
    if (!uptime.isEmpty()) {
        lines.append(QStringLiteral("Live for %1").arg(uptime));
    }
    lines.append(m_channelUrl);
    if (m_dragEnabled) {
        lines.append(QStringLiteral("Drag onto a player pane to add it there."));
    }
    setToolTip(lines.join(QLatin1Char('\n')));
}

void ChannelTile::setCompact(bool compact)
{
    if (m_compact == compact) {
        return;
    }
    m_compact = compact;

    setMinimumHeight(compact ? 0 : 140);
    m_infoWidget->setVisible(!compact);
    m_addButton->setVisible(!compact);
    m_layout->setContentsMargins(0, 0, 0, compact ? 0 : 8);
    m_layout->setSpacing(compact ? 0 : 4);
    updateAddButtonStyle();

    if (compact) {
        setStyleSheet(QStringLiteral(
            "QFrame#channelTile { background: transparent; border: 1px solid transparent;"
            " border-radius: 6px; }"
            "QFrame#channelTile:hover { background: #262a31; border-color: #333842; }"
            "QFrame#channelTile:focus { border-color: #3d7eff; }"));
    } else {
        setStyleSheet(QStringLiteral(
            "QFrame#channelTile { background: #262a31; border: 1px solid #333842; border-radius: 6px; }"
            "QFrame#channelTile:hover { border-color: #4b5160; }"
            "QFrame#channelTile:focus { border-color: #3d7eff; }"
            "QLabel { color: #e6e8ec; }"
            "QLabel#channelName { font-size: 14px; }"));
    }

    refreshPreview();
}

void ChannelTile::updateAddButtonStyle()
{
    if (m_compact) {
        m_addButton->setFixedSize(20, 20);
        m_addButton->setStyleSheet(QStringLiteral(
            "QToolButton { background: rgba(20, 22, 26, 210); color: white; border-radius: 10px;"
            " font-size: 14px; font-weight: bold; }"
            "QToolButton:hover { background: #3d7eff; }"));
    } else {
        m_addButton->setFixedSize(28, 28);
        m_addButton->setStyleSheet(QStringLiteral(
            "QToolButton { background: rgba(20, 22, 26, 200); color: white; border-radius: 14px;"
            " font-size: 18px; font-weight: bold; }"
            "QToolButton:hover { background: #3d7eff; }"));
    }
}

void ChannelTile::fitToWidth(int width)
{
    width = qMax(1, width);
    const int previewHeight = m_compact ? width : qMax(1, qRound(width / kPreviewAspectRatio));
    m_previewLabel->setFixedSize(width, previewHeight);

    // The tile height follows from the fixed preview plus the info block, so
    // the surrounding grid reserves exactly the space a 16:9 preview needs.
    m_layout->invalidate();
    m_layout->activate();
    const int tileHeight = m_layout->sizeHint().height();
    setFixedSize(width, qMax(tileHeight, previewHeight));

    refreshPreview();
}

void ChannelTile::setPreview(const QImage& image)
{
    if (image.isNull()) {
        return;
    }
    m_preview = image;
    if (!m_compact && m_online) {
        refreshPreview();
    }
}

void ChannelTile::setAvatar(const QImage& image)
{
    if (image.isNull()) {
        return;
    }
    m_avatar = image;
    if (m_compact || !m_online) {
        refreshPreview();
    }
}

void ChannelTile::clearPreview()
{
    m_preview = QImage();
    if (!m_compact && m_online) {
        refreshPreview();
    }
}

void ChannelTile::clearAvatar()
{
    m_avatar = QImage();
    if (m_compact || !m_online) {
        refreshPreview();
    }
}

void ChannelTile::mousePressEvent(QMouseEvent* event)
{
    if (m_dragEnabled && event->button() == Qt::LeftButton) {
        m_leftPressed = true;
        m_dragStarted = false;
        m_pressPosition = event->position().toPoint();
        event->accept();
        return;
    }
    m_dragStarted = false;
    QFrame::mousePressEvent(event);
}

void ChannelTile::mouseMoveEvent(QMouseEvent* event)
{
    if (!m_dragEnabled || !m_leftPressed || m_dragStarted
        || !event->buttons().testFlag(Qt::LeftButton)) {
        QFrame::mouseMoveEvent(event);
        return;
    }

    const QPoint position = event->position().toPoint();
    if ((position - m_pressPosition).manhattanLength() < QApplication::startDragDistance()) {
        event->accept();
        return;
    }

    m_leftPressed = false;
    m_dragStarted = true;

    auto* drag = new QDrag(this);
    auto* mime = new QMimeData();
    mime->setData(channel_drag::kMimeType, channel_drag::encodeChannelId(m_channelId));
    drag->setMimeData(mime);

    const QPixmap pixmap = makeDragPixmap(m_displayName);
    drag->setPixmap(pixmap);
    drag->setHotSpot(pixmap.rect().center());
    drag->exec(Qt::CopyAction, Qt::CopyAction);
    event->accept();
}

void ChannelTile::mouseReleaseEvent(QMouseEvent* event)
{
    if (event->button() == Qt::LeftButton) {
        m_leftPressed = false;
        if (m_dragStarted) {
            // Releasing after a drag ends on the tile must not also open it.
            m_dragStarted = false;
            event->accept();
            return;
        }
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

    if (m_compact) {
        const int buttonMargin = 3;
        m_addButton->move(width() - m_addButton->width() - buttonMargin,
                          m_previewLabel->y() + m_previewLabel->height()
                              - m_addButton->height() - buttonMargin);
    } else {
        const int buttonMargin = 8;
        m_addButton->move(width() - m_addButton->width() - buttonMargin,
                          m_previewLabel->y() + buttonMargin);
    }
    m_addButton->raise();

    refreshPreview();
}

void ChannelTile::refreshPreview()
{
    if (m_compact) {
        refreshCompactAvatar();
        return;
    }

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

void ChannelTile::refreshCompactAvatar()
{
    const QSize target = m_previewLabel->size();
    if (target.isEmpty()) {
        return;
    }
    m_previewLabel->setStyleSheet(QStringLiteral("background: transparent;"));
    m_previewLabel->setText(QString());
    m_previewLabel->setPixmap(QPixmap::fromImage(renderCompactAvatar(target)));
}

QImage ChannelTile::renderCompactAvatar(const QSize& size) const
{
    if (size.isEmpty()) {
        return QImage();
    }

    QImage canvas(size, QImage::Format_ARGB32_Premultiplied);
    canvas.fill(Qt::transparent);
    QPainter painter(&canvas);
    painter.setRenderHint(QPainter::Antialiasing, true);
    painter.setRenderHint(QPainter::SmoothPixmapTransform, true);

    const qreal side = qMin(size.width(), size.height());
    const qreal ringStroke = qMax(1.25, side * 0.04);
    const qreal outerInset = qMax(ringStroke / 2.0, side * 0.03);
    const QRectF ringRect((size.width() - side) / 2.0 + outerInset,
                          (size.height() - side) / 2.0 + outerInset,
                          side - outerInset * 2.0, side - outerInset * 2.0);

    const QColor ringColor = m_online ? QColor(0x37, 0xd6, 0x7a) : QColor(0x4b, 0x51, 0x60);
    painter.setBrush(Qt::NoBrush);
    painter.setPen(QPen(ringColor, ringStroke));
    painter.drawEllipse(ringRect);

    const qreal gap = qMax(1.5, side * 0.035);
    const qreal avatarInset = outerInset + ringStroke / 2.0 + gap;
    const QRectF avatarRect((size.width() - side) / 2.0 + avatarInset,
                            (size.height() - side) / 2.0 + avatarInset,
                            side - avatarInset * 2.0, side - avatarInset * 2.0);
    if (avatarRect.width() <= 0 || avatarRect.height() <= 0) {
        return canvas;
    }

    QPainterPath clip;
    clip.addEllipse(avatarRect);
    painter.save();
    painter.setClipPath(clip);
    if (!m_avatar.isNull()) {
        const QSize targetSize(qMax(1, qRound(avatarRect.width())),
                               qMax(1, qRound(avatarRect.height())));
        QImage scaled = m_avatar.scaled(targetSize, Qt::KeepAspectRatioByExpanding,
                                        Qt::SmoothTransformation);
        const QRect crop((scaled.width() - targetSize.width()) / 2,
                         (scaled.height() - targetSize.height()) / 2,
                         targetSize.width(), targetSize.height());
        painter.drawImage(avatarRect, scaled.copy(crop));
    } else {
        painter.fillRect(avatarRect, QColor(0x36, 0x3b, 0x45));
        QFont letterFont = font();
        letterFont.setBold(true);
        letterFont.setPixelSize(qMax(10, qRound(avatarRect.width() * 0.42)));
        painter.setFont(letterFont);
        painter.setPen(m_online ? QColor(0xe6, 0xe8, 0xec) : QColor(0x9a, 0xa2, 0xb1));
        const QString initial = m_displayName.trimmed().isEmpty()
            ? QStringLiteral("?")
            : m_displayName.trimmed().left(1).toUpper();
        painter.drawText(avatarRect, Qt::AlignCenter, initial);
    }
    painter.restore();

    // Compact tiles have no info block, so the uptime is a small pill over the
    // bottom of the avatar.
    const QString uptime = live_time::formatUptime(m_liveSince, QDateTime::currentDateTimeUtc(), false);
    if (m_online && !uptime.isEmpty()) {
        QFont badgeFont = font();
        badgeFont.setBold(true);
        badgeFont.setPixelSize(qMax(8, qRound(side * 0.14)));
        const QFontMetrics metrics(badgeFont);
        const qreal padding = qMax(4.0, side * 0.06);
        const qreal badgeWidth = metrics.horizontalAdvance(uptime) + padding * 2.0;
        const qreal badgeHeight = metrics.height() + 2.0;
        const QRectF badge((size.width() - badgeWidth) / 2.0,
                           size.height() - badgeHeight - 1.0, badgeWidth, badgeHeight);
        paintLiveBadge(painter, badge, badgeFont, uptime);
    }
    return canvas;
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
    QImage composed = scaled.copy(crop);

    // The live uptime belongs to the preview itself, so it is drawn into the
    // frame and refreshed together with it.
    const QString uptime = live_time::formatUptime(m_liveSince, QDateTime::currentDateTimeUtc(), false);
    if (!uptime.isEmpty()) {
        QPainter painter(&composed);
        painter.setRenderHint(QPainter::Antialiasing, true);
        QFont badgeFont = font();
        badgeFont.setBold(true);
        badgeFont.setPixelSize(qBound(9, qRound(target.height() * 0.08), 14));
        const QFontMetrics metrics(badgeFont);
        const QString text = QStringLiteral("LIVE %1").arg(uptime);
        const QRectF badge(6, 6, metrics.horizontalAdvance(text) + 12, metrics.height() + 6);
        paintLiveBadge(painter, badge, badgeFont, text);
    }

    m_previewLabel->setPixmap(QPixmap::fromImage(composed));
}

void ChannelTile::paintLiveBadge(QPainter& painter, const QRectF& rect, const QFont& badgeFont,
                                 const QString& text) const
{
    painter.setFont(badgeFont);
    painter.setPen(Qt::NoPen);
    painter.setBrush(QColor(0, 0, 0, 170));
    painter.drawRoundedRect(rect, 3, 3);
    painter.setPen(QColor(0x37, 0xd6, 0x7a));
    painter.drawText(rect, Qt::AlignCenter, text);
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
