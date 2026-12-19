#include "ui/multiview/chat_webview_pool.h"

#include "core/platform/chat_source.h"
#include "core/platform/platform_adapter.h"
#include "core/platform/platform_registry.h"
#include "webview/webview2_runtime.h"

#include <QDesktopServices>
#include <QWidget>

#include <utility>

ChatWebViewPool::ChatWebViewPool(WebView2Runtime& runtime, const PlatformRegistry& registry,
                                 QObject* parent)
    : QObject(parent)
    , m_runtime(runtime)
    , m_registry(registry)
{
}

ChatWebViewPool::~ChatWebViewPool()
{
    releaseAll();
}

void ChatWebViewPool::setTabs(const QList<chat_tabs::ChatTab>& tabs)
{
    m_tabs = tabs;

    QHash<QString, chat_tabs::ChatTab> wanted;
    for (const chat_tabs::ChatTab& tab : tabs) {
        wanted.insert(tab.sessionId, tab);
    }

    QList<QString> changedSessions;
    const QStringList existing = m_sessions.keys();
    for (const QString& sessionId : existing) {
        auto sessionIt = m_sessions.find(sessionId);
        if (sessionIt == m_sessions.end()) {
            continue;
        }

        if (!wanted.contains(sessionId)) {
            WebView2View* shared = sessionIt->shared;
            const QList<QString> ids = m_tileOrder;
            for (const QString& id : ids) {
                auto tileIt = m_tiles.find(id);
                if (tileIt != m_tiles.end() && tileIt->boundSessionId == sessionId) {
                    unbindTile(tileIt.value());
                }
            }
            if (shared) {
                shared->setShown(false);
                shared->setSuppressed(false);
                shared->detach();
                destroyView(shared);
            }
            m_sessions.remove(sessionId);
            continue;
        }

        const chat_tabs::ChatTab next = wanted.value(sessionId);
        if (sessionIt->tab.url == next.url && sessionIt->tab.platformId == next.platformId) {
            sessionIt->tab = next;
            continue;
        }

        // A platform may resolve a different chat page for the same session
        // (for example a YouTube channel that starts a new live broadcast).
        // Replace its views without touching other sessions.
        WebView2View* shared = sessionIt->shared;
        const QList<QString> ids = m_tileOrder;
        for (const QString& id : ids) {
            auto tileIt = m_tiles.find(id);
            if (tileIt != m_tiles.end() && tileIt->boundSessionId == sessionId) {
                unbindTile(tileIt.value());
            }
        }
        if (shared) {
            shared->setShown(false);
            shared->setSuppressed(false);
            shared->detach();
            destroyView(shared);
        }
        sessionIt = m_sessions.find(sessionId);
        if (sessionIt == m_sessions.end()) {
            continue;
        }
        sessionIt->shared = nullptr;
        sessionIt->sharedOwner.clear();
        sessionIt->sharedError.clear();
        sessionIt->tab = next;
        changedSessions.append(sessionId);
    }

    for (const chat_tabs::ChatTab& tab : tabs) {
        auto it = m_sessions.find(tab.sessionId);
        if (it == m_sessions.end()) {
            SessionState state;
            state.tab = tab;
            m_sessions.insert(tab.sessionId, state);
        } else {
            it->tab = tab;
        }
    }

    if (!m_tiles.isEmpty()) {
        for (const chat_tabs::ChatTab& tab : tabs) {
            ensureSharedView(tab.sessionId);
        }
        for (const QString& sessionId : std::as_const(changedSessions)) {
            rebalanceSession(sessionId);
        }
    }
}

void ChatWebViewPool::registerTile(const QString& paneId, QWidget* host)
{
    auto existing = m_tiles.find(paneId);
    if (existing != m_tiles.end()) {
        existing->host = host;
        refreshTile(paneId);
        return;
    }

    TileState tile;
    tile.paneId = paneId;
    tile.host = host;
    m_tiles.insert(paneId, tile);
    m_tileOrder.append(paneId);

    for (const chat_tabs::ChatTab& tab : std::as_const(m_tabs)) {
        ensureSharedView(tab.sessionId);
    }
}

void ChatWebViewPool::unregisterTile(const QString& paneId)
{
    auto it = m_tiles.find(paneId);
    if (it == m_tiles.end()) {
        return;
    }

    const QString oldSession = it->selectedSessionId;
    if (!it->boundSessionId.isEmpty()) {
        unbindTile(it.value());
    }
    m_tiles.erase(it);
    m_tileOrder.removeAll(paneId);

    if (!oldSession.isEmpty()) {
        rebalanceSession(oldSession);
    }
    if (m_tiles.isEmpty()) {
        releaseAllViews();
    }
}

void ChatWebViewPool::setTileSelection(const QString& paneId, const QString& sessionId)
{
    auto it = m_tiles.find(paneId);
    if (it == m_tiles.end()) {
        return;
    }

    const QString oldSession = it->selectedSessionId;
    if (oldSession == sessionId) {
        if (!sessionId.isEmpty()
            && (it->boundSessionId != sessionId || it->view == nullptr)) {
            rebalanceSession(sessionId);
        } else {
            updateTileView(paneId);
        }
        return;
    }

    if (!it->boundSessionId.isEmpty()) {
        unbindTile(it.value());
    }
    it = m_tiles.find(paneId);
    if (it == m_tiles.end()) {
        return;
    }
    it->selectedSessionId = sessionId;

    if (!oldSession.isEmpty()) {
        rebalanceSession(oldSession);
    }
    if (!sessionId.isEmpty()) {
        rebalanceSession(sessionId);
    }
}

void ChatWebViewPool::setTileSuppressed(const QString& paneId, bool suppressed)
{
    auto it = m_tiles.find(paneId);
    if (it == m_tiles.end()) {
        return;
    }
    it->suppressed = suppressed;
    if (it->view) {
        it->view->setSuppressed(suppressed);
    }
}

void ChatWebViewPool::refreshTile(const QString& paneId)
{
    updateTileView(paneId);
    auto it = m_tiles.find(paneId);
    if (it != m_tiles.end() && it->view) {
        it->view->refresh();
    }
}

QString ChatWebViewPool::tileError(const QString& paneId) const
{
    auto it = m_tiles.constFind(paneId);
    if (it == m_tiles.constEnd()) {
        return {};
    }
    if (it->selectedSessionId.isEmpty() || it->boundSessionId != it->selectedSessionId) {
        return {};
    }
    return errorForTile(it.value());
}

void ChatWebViewPool::releaseAll()
{
    const QList<QString> ids = m_tileOrder;
    for (const QString& id : ids) {
        auto it = m_tiles.find(id);
        if (it != m_tiles.end() && !it->boundSessionId.isEmpty()) {
            unbindTile(it.value());
        }
    }
    releaseAllViews();
}

WebView2View* ChatWebViewPool::createRawView(const chat_tabs::ChatTab& tab)
{
    const IPlatformAdapter* adapter = m_registry.adapterForId(tab.platformId);
    const IChatSource* source = adapter ? adapter->chatSource() : nullptr;
    std::function<bool(const QUrl&)> allowNavigation = [source](const QUrl& url) {
        return source && source->isAllowedChatUrl(url);
    };

    WebView2View* view = m_runtime.createView(tab.url, std::move(allowNavigation));
    if (!view) {
        return nullptr;
    }
    connect(view, &WebView2View::externalUrlRequested, view, [](const QUrl& url) {
        if (url.isValid()) {
            QDesktopServices::openUrl(url);
        }
    });
    return view;
}

void ChatWebViewPool::destroyView(WebView2View* view)
{
    if (!view) {
        return;
    }
    view->closeView();
    delete view;
}

void ChatWebViewPool::ensureSharedView(const QString& sessionId)
{
    auto it = m_sessions.find(sessionId);
    if (it == m_sessions.end() || it->shared || m_tiles.isEmpty()) {
        return;
    }

    const chat_tabs::ChatTab tab = it->tab;
    WebView2View* view = createRawView(tab);
    if (!view) {
        it->sharedError = QStringLiteral("Chat is unavailable.");
        return;
    }

    connect(view, &WebView2View::focusRequested, this, [this, view]() { onFocus(view); });
    connect(view, &WebView2View::loadFailed, this,
            [this, sessionId, view](const QString& message) {
                onSharedFailed(sessionId, view, message);
            });

    it = m_sessions.find(sessionId);
    if (it == m_sessions.end()) {
        destroyView(view);
        return;
    }
    it->shared = view;
    it->sharedError.clear();
    view->setShown(false);
}

void ChatWebViewPool::unbindTile(TileState& tile)
{
    if (tile.boundSessionId.isEmpty()) {
        tile.view = nullptr;
        tile.sharedView = false;
        return;
    }

    const QString paneId = tile.paneId;
    const QString boundSession = tile.boundSessionId;
    WebView2View* view = tile.view;
    const bool shared = tile.sharedView;
    tile.view = nullptr;
    tile.sharedView = false;
    tile.boundSessionId.clear();
    tile.duplicateError.clear();

    if (shared) {
        if (view) {
            view->setShown(false);
            view->setSuppressed(false);
            view->detach();
        }
        auto sessionIt = m_sessions.find(boundSession);
        if (sessionIt != m_sessions.end() && sessionIt->sharedOwner == paneId) {
            sessionIt->sharedOwner.clear();
        }
    } else if (view) {
        destroyView(view);
    }
}

void ChatWebViewPool::bindShared(const QString& paneId, const QString& sessionId)
{
    auto tileIt = m_tiles.find(paneId);
    if (tileIt == m_tiles.end()) {
        return;
    }
    if (tileIt->boundSessionId == sessionId && tileIt->sharedView) {
        updateTileView(paneId);
        return;
    }
    if (!tileIt->boundSessionId.isEmpty()) {
        unbindTile(tileIt.value());
    }

    ensureSharedView(sessionId);

    auto sessionIt = m_sessions.find(sessionId);
    tileIt = m_tiles.find(paneId);
    if (sessionIt == m_sessions.end() || tileIt == m_tiles.end()) {
        return;
    }

    WebView2View* view = sessionIt->shared;
    tileIt->view = view;
    tileIt->sharedView = true;
    tileIt->boundSessionId = sessionId;
    tileIt->duplicateError.clear();
    sessionIt->sharedOwner = paneId;

    if (view) {
        view->setSuppressed(tileIt->suppressed);
        view->attachTo(tileIt->host);
    }
    updateTileView(paneId);
    emit tileChanged(paneId);
}

void ChatWebViewPool::bindDuplicate(const QString& paneId, const QString& sessionId)
{
    auto tileIt = m_tiles.find(paneId);
    if (tileIt == m_tiles.end()) {
        return;
    }
    if (tileIt->boundSessionId == sessionId && !tileIt->sharedView
        && (tileIt->view || !tileIt->duplicateError.isEmpty())) {
        updateTileView(paneId);
        return;
    }
    if (!tileIt->boundSessionId.isEmpty()) {
        unbindTile(tileIt.value());
    }

    auto sessionIt = m_sessions.find(sessionId);
    if (sessionIt == m_sessions.end()) {
        return;
    }
    const chat_tabs::ChatTab tab = sessionIt->tab;
    WebView2View* view = createRawView(tab);

    tileIt = m_tiles.find(paneId);
    if (tileIt == m_tiles.end()) {
        destroyView(view);
        return;
    }

    tileIt->view = view;
    tileIt->sharedView = false;
    tileIt->boundSessionId = sessionId;
    tileIt->duplicateError.clear();

    if (!view) {
        tileIt->duplicateError = QStringLiteral("Chat is unavailable.");
    } else {
        connect(view, &WebView2View::focusRequested, this, [this, view]() { onFocus(view); });
        connect(view, &WebView2View::loadFailed, this,
                [this, paneId, sessionId, view](const QString& message) {
                    onDuplicateFailed(paneId, sessionId, view, message);
                });
        view->setSuppressed(tileIt->suppressed);
        view->attachTo(tileIt->host);
    }

    updateTileView(paneId);
    emit tileChanged(paneId);
}

void ChatWebViewPool::rebalanceSession(const QString& sessionId)
{
    auto sessionIt = m_sessions.find(sessionId);
    if (sessionIt == m_sessions.end()) {
        return;
    }

    const QList<QString> selecting = selectingTiles(sessionId);
    QString expected = sessionIt->sharedOwner;
    if (expected.isEmpty() || !selecting.contains(expected)) {
        expected = selecting.isEmpty() ? QString() : selecting.first();
    }

    if (sessionIt->sharedOwner != expected) {
        const QString oldOwner = sessionIt->sharedOwner;
        sessionIt->sharedOwner = expected;
        if (!oldOwner.isEmpty()) {
            auto oldTile = m_tiles.find(oldOwner);
            if (oldTile != m_tiles.end() && oldTile->sharedView
                && oldTile->boundSessionId == sessionId) {
                unbindTile(oldTile.value());
                auto updated = m_sessions.find(sessionId);
                if (updated != m_sessions.end()) {
                    updated->sharedOwner = expected;
                }
            } else if (sessionIt->shared) {
                sessionIt->shared->setShown(false);
                sessionIt->shared->setSuppressed(false);
                sessionIt->shared->detach();
            }
        }
    }

    const QList<QString> ids = m_tileOrder;
    for (const QString& id : ids) {
        auto tileIt = m_tiles.find(id);
        if (tileIt == m_tiles.end() || tileIt->boundSessionId != sessionId) {
            continue;
        }
        const bool selects = selecting.contains(id);
        if (!selects) {
            unbindTile(tileIt.value());
            continue;
        }
        const bool shouldUseShared = id == expected;
        if (shouldUseShared != tileIt->sharedView) {
            unbindTile(tileIt.value());
        }
    }

    sessionIt = m_sessions.find(sessionId);
    if (sessionIt == m_sessions.end()) {
        return;
    }
    if (expected.isEmpty()) {
        if (sessionIt->shared) {
            sessionIt->shared->setShown(false);
            sessionIt->shared->setSuppressed(false);
            sessionIt->shared->detach();
        }
        return;
    }

    bindShared(expected, sessionId);

    for (const QString& id : selecting) {
        if (id == expected) {
            continue;
        }
        auto tileIt = m_tiles.find(id);
        if (tileIt == m_tiles.end()) {
            continue;
        }
        if (tileIt->boundSessionId == sessionId && !tileIt->sharedView
            && (tileIt->view || !tileIt->duplicateError.isEmpty())) {
            updateTileView(id);
        } else {
            bindDuplicate(id, sessionId);
        }
    }
}

void ChatWebViewPool::updateTileView(const QString& paneId)
{
    auto it = m_tiles.find(paneId);
    if (it == m_tiles.end() || !it->view) {
        return;
    }
    it->view->setSuppressed(it->suppressed);
    const bool shown = !it->selectedSessionId.isEmpty()
        && it->boundSessionId == it->selectedSessionId
        && errorForTile(it.value()).isEmpty();
    it->view->setShown(shown);
}

void ChatWebViewPool::releaseAllViews()
{
    for (auto it = m_sessions.begin(); it != m_sessions.end(); ++it) {
        if (it->shared) {
            it->shared->setShown(false);
            it->shared->setSuppressed(false);
            it->shared->detach();
            destroyView(it->shared);
            it->shared = nullptr;
        }
        it->sharedOwner.clear();
        it->sharedError.clear();
    }
    m_runtime.releaseEnvironment();
}

void ChatWebViewPool::notifySharedTiles(const QString& sessionId, WebView2View* view)
{
    for (const QString& id : std::as_const(m_tileOrder)) {
        auto it = m_tiles.find(id);
        if (it != m_tiles.end() && it->sharedView && it->boundSessionId == sessionId
            && it->view == view) {
            emit tileChanged(id);
        }
    }
}

void ChatWebViewPool::onSharedFailed(const QString& sessionId, WebView2View* view,
                                     const QString& message)
{
    auto it = m_sessions.find(sessionId);
    if (it == m_sessions.end() || it->shared != view) {
        return;
    }
    it->sharedError = message.isEmpty() ? QStringLiteral("Chat is unavailable.") : message;
    view->setShown(false);
    notifySharedTiles(sessionId, view);
}

void ChatWebViewPool::onDuplicateFailed(const QString& paneId, const QString& sessionId,
                                        WebView2View* view, const QString& message)
{
    auto it = m_tiles.find(paneId);
    if (it == m_tiles.end() || it->sharedView || it->boundSessionId != sessionId
        || it->view != view) {
        return;
    }
    it->duplicateError = message.isEmpty() ? QStringLiteral("Chat is unavailable.") : message;
    view->setShown(false);
    emit tileChanged(paneId);
}

void ChatWebViewPool::onFocus(WebView2View* view)
{
    for (const QString& id : std::as_const(m_tileOrder)) {
        auto it = m_tiles.constFind(id);
        if (it != m_tiles.constEnd() && it->view == view) {
            emit tileActivated(id);
            return;
        }
    }
}

QList<QString> ChatWebViewPool::selectingTiles(const QString& sessionId) const
{
    QList<QString> selecting;
    for (const QString& id : m_tileOrder) {
        auto it = m_tiles.constFind(id);
        if (it != m_tiles.constEnd() && it->selectedSessionId == sessionId) {
            selecting.append(id);
        }
    }
    return selecting;
}

QString ChatWebViewPool::errorForTile(const TileState& tile) const
{
    if (tile.boundSessionId.isEmpty()) {
        return {};
    }
    if (tile.sharedView) {
        auto it = m_sessions.constFind(tile.boundSessionId);
        return it == m_sessions.constEnd() ? QString() : it->sharedError;
    }
    return tile.duplicateError;
}
