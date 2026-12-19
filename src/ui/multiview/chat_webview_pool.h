#pragma once

#include "core/chat/chat_tabs.h"

#include <QHash>
#include <QList>
#include <QObject>
#include <QPointer>
#include <QString>

class PlatformRegistry;
class QWidget;
class WebView2Runtime;
class WebView2View;

// Owns one session-live WebView per chat-capable open stream and shares it
// across every chat tile. Each tile attaches the shared view for its selected
// tab; while several tiles select the same session at once, the additional
// tiles receive temporary duplicate live views. When the conflict ends,
// duplicates are closed and the remaining tile continues on the shared view.
class ChatWebViewPool final : public QObject
{
    Q_OBJECT

public:
    ChatWebViewPool(WebView2Runtime& runtime, const PlatformRegistry& registry,
                    QObject* parent = nullptr);
    ~ChatWebViewPool() override;

    void setTabs(const QList<chat_tabs::ChatTab>& tabs);
    void registerTile(const QString& paneId, QWidget* host);
    void unregisterTile(const QString& paneId);
    void setTileSelection(const QString& paneId, const QString& sessionId);
    void setTileSuppressed(const QString& paneId, bool suppressed);
    void refreshTile(const QString& paneId);
    QString tileError(const QString& paneId) const;
    void releaseAll();

signals:
    void tileChanged(const QString& paneId);
    void tileActivated(const QString& paneId);

private:
    struct SessionState
    {
        chat_tabs::ChatTab tab;
        WebView2View* shared = nullptr;
        QString sharedOwner;
        QString sharedError;
    };

    struct TileState
    {
        QString paneId;
        QPointer<QWidget> host;
        QString selectedSessionId;
        bool suppressed = false;
        WebView2View* view = nullptr;
        bool sharedView = false;
        QString boundSessionId;
        QString duplicateError;
    };

    WebView2View* createRawView(const chat_tabs::ChatTab& tab);
    void destroyView(WebView2View* view);
    void ensureSharedView(const QString& sessionId);
    void unbindTile(TileState& tile);
    void bindShared(const QString& paneId, const QString& sessionId);
    void bindDuplicate(const QString& paneId, const QString& sessionId);
    void rebalanceSession(const QString& sessionId);
    void updateTileView(const QString& paneId);
    void releaseAllViews();
    void notifySharedTiles(const QString& sessionId, WebView2View* view);
    void onSharedFailed(const QString& sessionId, WebView2View* view, const QString& message);
    void onDuplicateFailed(const QString& paneId, const QString& sessionId, WebView2View* view,
                           const QString& message);
    void onFocus(WebView2View* view);
    QList<QString> selectingTiles(const QString& sessionId) const;
    QString errorForTile(const TileState& tile) const;

    WebView2Runtime& m_runtime;
    const PlatformRegistry& m_registry;
    QList<chat_tabs::ChatTab> m_tabs;
    QList<QString> m_tileOrder;
    QHash<QString, SessionState> m_sessions;
    QHash<QString, TileState> m_tiles;
};
