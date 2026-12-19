#pragma once

#include <QObject>
#include <QString>
#include <QUrl>

#include <functional>
#include <memory>

class QWidget;

// Owns the bundled WebView2 environment and one ephemeral browser profile per
// application run. All chat WebViews share this runtime. The WebView2 COM
// interfaces stay behind PIMPL so UI headers never include the SDK.
class WebView2Runtime final : public QObject
{
    Q_OBJECT

public:
    explicit WebView2Runtime(QObject* parent = nullptr);
    ~WebView2Runtime() override;

    // Creates a live chat WebView. The runtime starts the environment lazily
    // on the first view. The caller owns the returned view and must close or
    // delete it before the runtime is shut down.
    class WebView2View* createView(const QUrl& initialUrl,
                                   std::function<bool(const QUrl&)> allowNavigation);

    // Closes every remaining view, releases the WebView2 environment, and
    // waits briefly for the browser process to exit. The ephemeral profile is
    // kept so a later chat tile can restart the runtime with the same profile.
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
