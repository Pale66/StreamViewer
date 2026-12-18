#pragma once

#include <QObject>
#include <QString>
#include <QUrl>
#include <QWidget>

#include <functional>
#include <memory>

// Owns the bundled WebView2 environment and one ephemeral browser profile per
// application run. All chat tile WebViews share this runtime. The WebView2 COM
// interfaces stay behind PIMPL so UI headers never include the SDK.
class WebView2Runtime final : public QObject
{
    Q_OBJECT

public:
    explicit WebView2Runtime(QObject* parent = nullptr);
    ~WebView2Runtime() override;

    // Creates a chat WebView widget. The runtime starts the environment
    // lazily on the first view. The returned widget is owned by parent.
    class WebView2View* createView(const QUrl& initialUrl,
                                   std::function<bool(const QUrl&)> allowNavigation,
                                   QWidget* parent = nullptr);

    // Deterministically closes every view, releases the environment, and
    // removes the ephemeral profile directory.
    void shutdown();

    bool isFailed() const;
    QString errorString() const;

signals:
    void failed(const QString& message);
    void environmentReady();

private:
    friend class WebView2View;
    struct Impl;
    std::unique_ptr<Impl> m_impl;
};

// One native-hosted WebView2 child. Hidden views stay alive and keep receiving
// chat messages; show/hide and drop-preview suppression only toggle the native
// controller visibility, never its navigation state.
class WebView2View final : public QWidget
{
    Q_OBJECT

public:
    WebView2View(WebView2Runtime& runtime, const QUrl& initialUrl,
                 std::function<bool(const QUrl&)> allowNavigation, QWidget* parent = nullptr);
    ~WebView2View() override;

    // Temporarily hides the native content while a Qt overlay (such as a drop
    // preview) needs to appear above it. Restoring does not navigate.
    void setSuppressed(bool suppressed);
    // Closes the controller and releases all WebView2 resources immediately.
    void closeView();
    bool isReady() const;

signals:
    void externalUrlRequested(const QUrl& url);
    void focusRequested();
    void loadFailed(const QString& message);

protected:
    void resizeEvent(QResizeEvent* event) override;
    void showEvent(QShowEvent* event) override;
    void hideEvent(QHideEvent* event) override;

private:
    friend class WebView2Runtime;
    struct Impl;
    void attachEnvironment();
    void attachController(void* controller);
    void syncBounds();
    void updateVisibility();
    std::unique_ptr<Impl> m_impl;
};
