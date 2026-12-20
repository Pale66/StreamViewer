#pragma once

#include "core/chat/webview2_runtime_choice.h"

#include <QObject>
#include <QString>
#include <QUrl>

#include <functional>
#include <memory>

class QWidget;

// Version of the installed system (Evergreen) WebView2 runtime, or empty when
// none is available. Uses the WebView2Loader lookup, which also finds per-user
// and per-machine installations.
QString installedSystemWebView2Version();

// Owns the WebView2 environment and one ephemeral browser profile per
// application run. All chat WebViews share this runtime. The runtime source is
// resolved each time an environment starts: an explicit webview/runtime_path
// override is exclusive; otherwise the system Evergreen runtime is preferred
// and the app-managed Fixed Version runtime is the fallback. The locations are
// resolved through a provider so installing or removing the app-managed copy
// takes effect without restarting. The WebView2 COM interfaces stay behind
// PIMPL so UI headers never include the SDK.
class WebView2Runtime final : public QObject
{
    Q_OBJECT

public:
    explicit WebView2Runtime(std::function<webview2_runtime::Locations()> runtimeLocationsProvider,
                             QObject* parent = nullptr);
    ~WebView2Runtime() override;

    // True when an explicit override is valid, the system runtime is
    // installed, or the app-managed Fixed Version runtime is installed.
    bool isAvailable() const;

    // Creates a live chat WebView. The runtime starts the environment lazily
    // on the first view. The caller owns the returned view and must close or
    // delete it before the runtime is shut down.
    class WebView2View* createView(const QUrl& initialUrl,
                                   std::function<bool(const QUrl&)> allowNavigation);

    // Closes every remaining view, releases the WebView2 environment, and
    // waits briefly for the browser process to exit. The ephemeral profile is
    // kept so a later chat tile can restart the runtime with the same profile.
    // A later startup resolves the runtime folder provider again and clears a
    // previous startup failure.
    void releaseEnvironment();

    // Deterministically closes every view, releases the environment, removes
    // the ephemeral profile directory, and prevents further view creation.
    void shutdown();

    bool isFailed() const;
    QString errorString() const;

signals:
    void failed(const QString& message);
    void environmentReady();

private:
    friend class WebView2View;
    void startEnvironment();
    void tryNextCandidate();
    struct Impl;
    std::unique_ptr<Impl> m_impl;
};

// One native WebView2 controller that can be attached to a chat tile's stable
// host widget and detached back to the runtime's hidden parking host. Hidden
// views stay alive and keep receiving chat messages; attach, detach, show/hide,
// and drop-preview suppression never navigate or destroy the page.
class WebView2View final : public QObject
{
    Q_OBJECT

public:
    WebView2View(WebView2Runtime& runtime, const QUrl& initialUrl,
                 std::function<bool(const QUrl&)> allowNavigation, QObject* parent = nullptr);
    ~WebView2View() override;

    // Moves the native controller under host and fills its client area. The
    // controller is hidden until setShown(true) and the host is visible.
    void attachTo(QWidget* host);
    // Detaches the controller to the runtime's hidden parking host and hides it.
    void detach();
    void setShown(bool shown);
    // Temporarily hides the native content while a Qt overlay (such as a drop
    // preview) needs to appear above it. Restoring does not navigate.
    void setSuppressed(bool suppressed);
    // Re-applies bounds and visibility after host geometry or visibility changes.
    void refresh();
    // Closes the controller and releases all WebView2 resources immediately.
    void closeView();
    bool isReady() const;

signals:
    void externalUrlRequested(const QUrl& url);
    void focusRequested();
    void loadFailed(const QString& message);

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    friend class WebView2Runtime;
    struct Impl;
    void attachEnvironment();
    void attachController(void* controller);
    void syncBounds();
    void updateVisibility();
    std::unique_ptr<Impl> m_impl;
};
