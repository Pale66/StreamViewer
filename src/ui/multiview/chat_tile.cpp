#include "ui/multiview/chat_tile.h"

#include "core/layout/pane_drag.h"
#include "core/platform/chat_source.h"
#include "core/platform/platform_adapter.h"
#include "core/platform/platform_registry.h"
#include "webview/webview2_runtime.h"

#include <QApplication>
#include <QDesktopServices>
#include <QDrag>
#include <QEvent>
#include <QHBoxLayout>
#include <QIcon>
#include <QLabel>
#include <QMimeData>
#include <QMouseEvent>
#include <QPainter>
#include <QPixmap>
#include <QResizeEvent>
#include <QStyle>
#include <QTabBar>
#include <QToolButton>
#include <QVBoxLayout>

#include <functional>
#include <utility>

namespace {

constexpr int kBarIconSize = 16;

QColor iconColor()
{
    return QColor(0xd8, 0xdb, 0xe2);
}

QPixmap tintedStandardIcon(const QWidget* widget, QStyle::StandardPixmap standard, const QColor& color,
                           int size)
{
    QPixmap pixmap(size, size);
    pixmap.fill(Qt::transparent);

    const QPixmap source = widget->style()->standardIcon(standard, nullptr, widget).pixmap(QSize(size, size));
    QPainter painter(&pixmap);
    painter.drawPixmap(0, 0, source.scaled(size, size, Qt::KeepAspectRatio, Qt::SmoothTransformation));
    painter.setCompositionMode(QPainter::CompositionMode_SourceIn);
    painter.fillRect(pixmap.rect(), color);
    return pixmap;
}

QIcon standardIcon(const QWidget* widget, QStyle::StandardPixmap standard, const QColor& color)
{
    QIcon icon;
    for (int size : {16, 24, 32}) {
        icon.addPixmap(tintedStandardIcon(widget, standard, color, size));
    }
    return icon;
}

QPixmap fullscreenPixmap(int size, const QColor& color, bool exit)
{
    QPixmap pixmap(size, size);
    pixmap.fill(Qt::transparent);

    QPainter painter(&pixmap);
    painter.setRenderHint(QPainter::Antialiasing, true);

    QPen pen(color);
    pen.setWidthF(size / 10.0);
    pen.setCapStyle(Qt::FlatCap);
    painter.setPen(pen);

    const qreal scale = static_cast<qreal>(size) / 16.0;
    const qreal inset = (exit ? 4.0 : 2.0) * scale;
    const qreal arm = 4.0 * scale;
    const qreal far = size - inset;
    const QPointF corners[4] = {{inset, inset}, {far, inset}, {inset, far}, {far, far}};
    const qreal horizontal[4] = {1, -1, 1, -1};
    const qreal vertical[4] = {1, 1, -1, -1};

    for (int i = 0; i < 4; ++i) {
        painter.drawLine(corners[i], QPointF(corners[i].x() + horizontal[i] * arm, corners[i].y()));
        painter.drawLine(corners[i], QPointF(corners[i].x(), corners[i].y() + vertical[i] * arm));
    }
    return pixmap;
}

QIcon fullscreenIcon(const QColor& color, bool exit)
{
    QIcon icon;
    for (int size : {16, 24, 32}) {
        icon.addPixmap(fullscreenPixmap(size, color, exit));
    }
    return icon;
}

QToolButton* createBarButton(QWidget* parent, const QString& name, const QIcon& icon,
                             const QString& tooltip)
{
    auto* button = new QToolButton(parent);
    button->setIcon(icon);
    button->setIconSize(QSize(kBarIconSize, kBarIconSize));
    button->setToolButtonStyle(Qt::ToolButtonIconOnly);
    button->setAutoRaise(true);
    button->setFixedSize(26, 24);
    button->setAccessibleName(name);
    button->setToolTip(tooltip);
    return button;
}

QPixmap makeDragPixmap(const QString& label)
{
    QFont font;
    font.setBold(true);
    font.setPointSize(9);
    const QFontMetrics metrics(font);
    const QString text = metrics.elidedText(label, Qt::ElideRight, 180);
    const QSize size(qBound(64, metrics.horizontalAdvance(text) + 28, 220), 34);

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

ChatTile::ChatTile(const QString& paneId, WebView2Runtime& runtime, const PlatformRegistry& registry,
                   const QList<chat_tabs::ChatTab>& tabs, QWidget* parent)
    : Pane(parent)
    , m_paneId(paneId)
    , m_runtime(runtime)
    , m_registry(registry)
{
    buildUi();
    setTabs(tabs);
}

ChatTile::~ChatTile()
{
    prepareForClose();
}

void ChatTile::buildUi()
{
    setObjectName(QStringLiteral("chatTile"));
    setFrameShape(QFrame::NoFrame);
    setMinimumSize(220, 140);
    setStyleSheet(QStringLiteral(
        "QFrame#chatTile { background: #101114; border: 2px solid #2a2e36; }"
        "QFrame#chatTile[active=\"true\"] { border-color: #3d7eff; }"
        "QToolButton { background: transparent; border: 1px solid transparent; border-radius: 3px; }"
        "QToolButton:hover { background: #262b34; border-color: #3a404c; }"
        "QToolButton:pressed { background: #333a46; }"));

    auto* outer = new QVBoxLayout(this);
    outer->setContentsMargins(0, 0, 0, 0);
    outer->setSpacing(0);

    m_topBar = new QWidget(this);
    m_topBar->setObjectName(QStringLiteral("chatTileBar"));
    m_topBar->setAttribute(Qt::WA_StyledBackground, true);
    m_topBar->setFixedHeight(34);
    m_topBar->setStyleSheet(QStringLiteral(
        "QWidget#chatTileBar { background: #181a20; border-bottom: 1px solid #2a2e36; }"));
    m_topBar->installEventFilter(this);

    auto* barLayout = new QHBoxLayout(m_topBar);
    barLayout->setContentsMargins(4, 2, 2, 2);
    barLayout->setSpacing(2);

    m_tabBar = new QTabBar(m_topBar);
    m_tabBar->setDrawBase(false);
    m_tabBar->setExpanding(false);
    m_tabBar->setElideMode(Qt::ElideRight);
    m_tabBar->setUsesScrollButtons(true);
    m_tabBar->setFocusPolicy(Qt::StrongFocus);
    m_tabBar->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    m_tabBar->setStyleSheet(QStringLiteral(
        "QTabBar { background: transparent; }"
        "QTabBar::tab { background: #22262e; color: #c6cad2; padding: 3px 10px; margin-right: 2px;"
        " border: 1px solid #2e333d; border-bottom: none; border-top-left-radius: 4px;"
        " border-top-right-radius: 4px; min-height: 18px; max-width: 190px; }"
        "QTabBar::tab:selected { background: #101114; color: #ffffff; border-color: #3d7eff; }"
        "QTabBar::tab:hover:!selected { background: #2c313b; }"));
    m_tabBar->installEventFilter(this);
    barLayout->addWidget(m_tabBar, 1);

    m_maximizeButton = createBarButton(
        m_topBar, QStringLiteral("Maximize"),
        standardIcon(this, QStyle::SP_TitleBarMaxButton, iconColor()),
        QStringLiteral("Maximize this chat over the Player page."));
    m_fullscreenButton = createBarButton(m_topBar, QStringLiteral("Full screen"),
                                         fullscreenIcon(iconColor(), false),
                                         QStringLiteral("Show this chat in screen-wide full screen."));
    m_closeButton = createBarButton(
        m_topBar, QStringLiteral("Close chat"),
        standardIcon(this, QStyle::SP_DialogCloseButton, QColor(0xff, 0x6b, 0x6b)),
        QStringLiteral("Close this chat tile"));
    barLayout->addWidget(m_maximizeButton);
    barLayout->addWidget(m_fullscreenButton);
    barLayout->addWidget(m_closeButton);

    outer->addWidget(m_topBar);

    m_content = new QWidget(this);
    m_content->setObjectName(QStringLiteral("chatTileContent"));
    m_content->setStyleSheet(QStringLiteral(
        "QWidget#chatTileContent { background: #0e0f12; }"
        "QLabel#chatStatus { color: #8f95a1; font-size: 14px; background: transparent; }"));
    m_content->installEventFilter(this);
    auto* contentLayout = new QVBoxLayout(m_content);
    contentLayout->setContentsMargins(24, 24, 24, 24);
    contentLayout->setSpacing(0);

    m_statusLabel = new QLabel(m_content);
    m_statusLabel->setObjectName(QStringLiteral("chatStatus"));
    m_statusLabel->setAlignment(Qt::AlignCenter);
    m_statusLabel->setWordWrap(true);
    m_statusLabel->setMaximumWidth(560);
    m_statusLabel->setVisible(false);
    contentLayout->addWidget(m_statusLabel, 0, Qt::AlignCenter);

    outer->addWidget(m_content, 1);

    connect(m_tabBar, &QTabBar::currentChanged, this, [this](int index) {
        if (m_updatingTabs || index < 0 || index >= m_selection.tabs().size()) {
            return;
        }
        const QString sessionId = m_selection.tabs().at(index).sessionId;
        if (m_selection.select(sessionId)) {
            applySelection();
            emit activated(m_paneId);
        }
    });
    connect(m_maximizeButton, &QToolButton::clicked, this, [this]() { emit maximizeRequested(m_paneId); });
    connect(m_fullscreenButton, &QToolButton::clicked, this,
            [this]() { emit fullscreenRequested(m_paneId); });
    connect(m_closeButton, &QToolButton::clicked, this, [this]() { emit closeRequested(m_paneId); });
}

void ChatTile::setTabs(const QList<chat_tabs::ChatTab>& tabs)
{
    if (m_closed) {
        return;
    }

    QSet<QString> wanted;
    for (const chat_tabs::ChatTab& tab : tabs) {
        wanted.insert(tab.sessionId);
    }

    const QStringList existing = m_views.keys();
    for (const QString& sessionId : existing) {
        if (!wanted.contains(sessionId)) {
            removeView(sessionId);
        }
    }
    for (auto iterator = m_errors.begin(); iterator != m_errors.end();) {
        if (!wanted.contains(iterator.key())) {
            iterator = m_errors.erase(iterator);
        } else {
            ++iterator;
        }
    }

    for (const chat_tabs::ChatTab& tab : tabs) {
        if (!m_views.contains(tab.sessionId)) {
            createView(tab);
        }
    }

    m_selection.setTabs(tabs);
    updateTabBar();
    applySelection();
}

void ChatTile::createView(const chat_tabs::ChatTab& tab)
{
    if (m_closed || !m_content) {
        return;
    }

    const IPlatformAdapter* adapter = m_registry.adapterForId(tab.platformId);
    const IChatSource* source = adapter ? adapter->chatSource() : nullptr;
    std::function<bool(const QUrl&)> allowNavigation = [source](const QUrl& url) {
        return source && source->isAllowedChatUrl(url);
    };

    WebView2View* view = m_runtime.createView(tab.url, std::move(allowNavigation), m_content);
    if (!view) {
        m_errors.insert(tab.sessionId, QStringLiteral("Chat is unavailable."));
        return;
    }

    const QString sessionId = tab.sessionId;
    view->hide();
    connect(view, &WebView2View::externalUrlRequested, this, [](const QUrl& url) {
        if (url.isValid()) {
            QDesktopServices::openUrl(url);
        }
    });
    connect(view, &WebView2View::focusRequested, this, [this]() { emit activated(m_paneId); });
    connect(view, &WebView2View::loadFailed, this, [this, sessionId](const QString& message) {
        if (m_closed || !m_views.contains(sessionId)) {
            return;
        }
        m_errors.insert(sessionId, message.isEmpty() ? QStringLiteral("Chat is unavailable.") : message);
        applySelection();
    });

    m_views.insert(sessionId, view);
    layoutViews();
}

void ChatTile::removeView(const QString& sessionId)
{
    WebView2View* view = m_views.take(sessionId);
    m_errors.remove(sessionId);
    if (!view) {
        return;
    }
    view->closeView();
    view->hide();
    view->deleteLater();
}

void ChatTile::updateTabBar()
{
    if (!m_tabBar) {
        return;
    }

    m_updatingTabs = true;
    while (m_tabBar->count() > 0) {
        m_tabBar->removeTab(0);
    }
    const QList<chat_tabs::ChatTab>& tabs = m_selection.tabs();
    int selectedIndex = -1;
    for (int index = 0; index < tabs.size(); ++index) {
        m_tabBar->addTab(tabs.at(index).title);
        m_tabBar->setTabToolTip(index, tabs.at(index).title);
        if (tabs.at(index).sessionId == m_selection.selectedSessionId()) {
            selectedIndex = index;
        }
    }
    m_tabBar->setCurrentIndex(selectedIndex);
    m_updatingTabs = false;
}

void ChatTile::applySelection()
{
    if (m_closed) {
        return;
    }

    const QString selected = m_selection.selectedSessionId();
    for (auto iterator = m_views.begin(); iterator != m_views.end(); ++iterator) {
        WebView2View* view = iterator.value();
        if (!view) {
            continue;
        }
        const bool show = !m_dropPreviewActive && iterator.key() == selected
            && !m_errors.contains(iterator.key());
        if (view->isVisible() != show) {
            view->setVisible(show);
        }
    }
    updateStatus();
}

void ChatTile::updateStatus()
{
    QString message;
    const chat_tabs::ChatTab* selected = m_selection.selectedTab();
    if (!selected) {
        message = QStringLiteral("No open Twitch streams.\nOpen a Twitch stream to show its chat here.");
    } else if (m_errors.contains(selected->sessionId)) {
        message = QStringLiteral("Chat unavailable\n%1").arg(m_errors.value(selected->sessionId));
    }
    m_statusLabel->setText(message);
    m_statusLabel->setVisible(!message.isEmpty());
}

void ChatTile::layoutViews()
{
    if (!m_content) {
        return;
    }
    const QRect area = m_content->rect();
    for (WebView2View* view : std::as_const(m_views)) {
        if (view) {
            view->setGeometry(area);
        }
    }
}

void ChatTile::prepareForClose()
{
    if (m_closed) {
        return;
    }
    m_closed = true;
    m_dragPending = false;
    for (WebView2View* view : std::as_const(m_views)) {
        if (view) {
            view->closeView();
        }
    }
}

void ChatTile::setActive(bool active)
{
    if (m_active == active) {
        return;
    }
    m_active = active;
    setProperty("active", active);
    style()->unpolish(this);
    style()->polish(this);
    update();
}

void ChatTile::setFocusState(bool maximized, bool fullscreen)
{
    if (m_maximizeButton) {
        m_maximizeButton->setIcon(standardIcon(
            this, maximized ? QStyle::SP_TitleBarNormalButton : QStyle::SP_TitleBarMaxButton, iconColor()));
        m_maximizeButton->setAccessibleName(maximized ? QStringLiteral("Restore")
                                                      : QStringLiteral("Maximize"));
        m_maximizeButton->setToolTip(maximized
                                         ? QStringLiteral("Return to the tiled Player layout.")
                                         : QStringLiteral("Maximize this chat over the Player page."));
    }
    if (m_fullscreenButton) {
        m_fullscreenButton->setIcon(fullscreenIcon(iconColor(), fullscreen));
        m_fullscreenButton->setAccessibleName(fullscreen ? QStringLiteral("Exit full screen")
                                                         : QStringLiteral("Full screen"));
        m_fullscreenButton->setToolTip(fullscreen
                                           ? QStringLiteral("Leave screen-wide full screen.")
                                           : QStringLiteral("Show this chat in screen-wide full screen."));
    }
}

void ChatTile::setDragEnabled(bool enabled)
{
    if (m_dragEnabled == enabled) {
        return;
    }
    m_dragEnabled = enabled;
    if (!enabled) {
        clearDragState();
    }
}

void ChatTile::setDropPreviewActive(bool active)
{
    if (m_dropPreviewActive == active) {
        return;
    }
    m_dropPreviewActive = active;
    for (WebView2View* view : std::as_const(m_views)) {
        if (view) {
            view->setSuppressed(active);
        }
    }
    applySelection();
}

void ChatTile::resizeEvent(QResizeEvent* event)
{
    Pane::resizeEvent(event);
    layoutViews();
}

bool ChatTile::eventFilter(QObject* watched, QEvent* event)
{
    if (watched == m_content && event->type() == QEvent::Resize) {
        layoutViews();
        return false;
    }

    const bool dragSource = watched == m_topBar || watched == m_tabBar;
    if (!dragSource) {
        return Pane::eventFilter(watched, event);
    }

    if (event->type() == QEvent::MouseButtonPress) {
        auto* mouse = static_cast<QMouseEvent*>(event);
        if (mouse->button() == Qt::LeftButton) {
            const bool onTab = watched == m_tabBar
                && m_tabBar->tabAt(mouse->position().toPoint()) >= 0;
            if (onTab) {
                emit activated(m_paneId);
                return false;
            }
            if (m_dragEnabled) {
                m_dragPending = true;
                m_dragPressPosition = mouse->globalPosition().toPoint();
                emit activated(m_paneId);
            }
        }
        return false;
    }
    if (event->type() == QEvent::MouseMove && m_dragPending) {
        auto* mouse = static_cast<QMouseEvent*>(event);
        if (!m_dragEnabled || !mouse->buttons().testFlag(Qt::LeftButton)) {
            clearDragState();
        } else if ((mouse->globalPosition().toPoint() - m_dragPressPosition).manhattanLength()
                   >= QApplication::startDragDistance()) {
            clearDragState();
            startDrag();
            return true;
        }
        return false;
    }
    if (event->type() == QEvent::MouseButtonRelease && m_dragPending) {
        auto* mouse = static_cast<QMouseEvent*>(event);
        if (mouse->button() == Qt::LeftButton) {
            clearDragState();
        }
        return false;
    }
    return false;
}

void ChatTile::clearDragState()
{
    m_dragPending = false;
}

void ChatTile::startDrag()
{
    if (!m_dragEnabled) {
        return;
    }
    const QByteArray payload = pane_drag::encodePaneId(m_paneId);
    if (payload.isEmpty()) {
        return;
    }

    auto* drag = new QDrag(this);
    auto* mime = new QMimeData();
    mime->setData(pane_drag::kMimeType, payload);
    drag->setMimeData(mime);

    QString label = QStringLiteral("Chat");
    if (const chat_tabs::ChatTab* selected = m_selection.selectedTab()) {
        if (!selected->title.isEmpty()) {
            label = selected->title;
        }
    }
    const QPixmap pixmap = makeDragPixmap(label);
    drag->setPixmap(pixmap);
    drag->setHotSpot(pixmap.rect().center());
    drag->exec(Qt::MoveAction, Qt::MoveAction);
}
