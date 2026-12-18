#include "webview/webview2_runtime.h"

#include <QCoreApplication>
#include <QDir>
#include <QEventLoop>
#include <QFileInfo>
#include <QMetaObject>
#include <QPointer>
#include <QResizeEvent>
#include <QStandardPaths>
#include <QThread>
#include <QTimer>
#include <QUuid>

#include <windows.h>
#include <objbase.h>
#include <wrl/client.h>
#include <wrl/event.h>
#include <wrl/implements.h>
#include <WebView2.h>

#include <cmath>
#include <set>
#include <string>
#include <vector>

using Microsoft::WRL::ComPtr;

namespace {

QString resolveRuntimeFolder()
{
    const QString packaged = QDir(QCoreApplication::applicationDirPath())
                                 .filePath(QStringLiteral("WebView2Runtime"));
    if (QFileInfo::exists(packaged + QStringLiteral("/msedgewebview2.exe"))) {
        return packaged;
    }
#ifdef STREAMVIEWER_WEBVIEW2_DEV_RUNTIME_DIR
    const QString dev = QString::fromUtf8(STREAMVIEWER_WEBVIEW2_DEV_RUNTIME_DIR);
    if (QFileInfo::exists(dev + QStringLiteral("/msedgewebview2.exe"))) {
        return dev;
    }
#endif
    return {};
}

QUrl urlFromCoString(LPWSTR raw)
{
    if (!raw) {
        return {};
    }
    const QString text = QString::fromWCharArray(raw);
    CoTaskMemFree(raw);
    return QUrl(text);
}

QString stringFromCoString(LPWSTR raw)
{
    if (!raw) {
        return {};
    }
    const QString text = QString::fromWCharArray(raw);
    CoTaskMemFree(raw);
    return text;
}

bool isExternalWebUrl(const QUrl& url)
{
    const QString scheme = url.scheme().toLower();
    return url.isValid() && (scheme == QStringLiteral("http") || scheme == QStringLiteral("https"))
        && !url.host().isEmpty();
}

QString hresultError(const QString& action, HRESULT result)
{
    return QStringLiteral("%1 (0x%2)").arg(action).arg(static_cast<qulonglong>(static_cast<unsigned long>(result)),
                                                      0, 16);
}

} // namespace

struct WebView2Runtime::Impl
{
    WebView2Runtime* q = nullptr;
    QString runtimeFolder;
    QString profileDir;
    ComPtr<ICoreWebView2Environment> environment;
    QList<QPointer<WebView2View>> views;
    bool comInitialized = false;
    bool started = false;
    bool shutdown = false;
    bool failed = false;
    QString error;

    void fail(const QString& message)
    {
        failed = true;
        error = message;
        emit q->failed(message);
    }
};

struct WebView2View::Impl
{
    QPointer<WebView2Runtime> runtime = nullptr;
    QUrl initialUrl;
    std::function<bool(const QUrl&)> allowNavigation;
    ComPtr<ICoreWebView2Controller> controller;
    ComPtr<ICoreWebView2> webView;
    ComPtr<ICoreWebView2_4> webView4;

    ComPtr<ICoreWebView2NavigationStartingEventHandler> navigationStartingHandler;
    EventRegistrationToken navigationStartingToken{};
    bool navigationStartingRegistered = false;

    ComPtr<ICoreWebView2NewWindowRequestedEventHandler> newWindowHandler;
    EventRegistrationToken newWindowToken{};
    bool newWindowRegistered = false;

    ComPtr<ICoreWebView2PermissionRequestedEventHandler> permissionHandler;
    EventRegistrationToken permissionToken{};
    bool permissionRegistered = false;

    ComPtr<ICoreWebView2DownloadStartingEventHandler> downloadHandler;
    EventRegistrationToken downloadToken{};
    bool downloadRegistered = false;

    ComPtr<ICoreWebView2ProcessFailedEventHandler> processFailedHandler;
    EventRegistrationToken processFailedToken{};
    bool processFailedRegistered = false;

    ComPtr<ICoreWebView2FocusChangedEventHandler> gotFocusHandler;
    EventRegistrationToken gotFocusToken{};
    bool gotFocusRegistered = false;

    bool suppressed = false;
    bool closed = false;
    bool controllerRequested = false;
    bool ready = false;

    void removeEvents()
    {
        if (!webView) {
            return;
        }
        if (navigationStartingRegistered) {
            webView->remove_NavigationStarting(navigationStartingToken);
            navigationStartingRegistered = false;
        }
        if (newWindowRegistered) {
            webView->remove_NewWindowRequested(newWindowToken);
            newWindowRegistered = false;
        }
        if (permissionRegistered) {
            webView->remove_PermissionRequested(permissionToken);
            permissionRegistered = false;
        }
        if (downloadRegistered) {
            if (webView4) {
                webView4->remove_DownloadStarting(downloadToken);
            }
            downloadRegistered = false;
        }
        if (processFailedRegistered) {
            webView->remove_ProcessFailed(processFailedToken);
            processFailedRegistered = false;
        }
        if (gotFocusRegistered) {
            if (controller) {
                controller->remove_GotFocus(gotFocusToken);
            }
            gotFocusRegistered = false;
        }
    }
};

WebView2Runtime::WebView2Runtime(QObject* parent)
    : QObject(parent)
    , m_impl(std::make_unique<Impl>())
{
    m_impl->q = this;
    m_impl->runtimeFolder = resolveRuntimeFolder();
}

WebView2Runtime::~WebView2Runtime()
{
    shutdown();
}

bool WebView2Runtime::isFailed() const
{
    return m_impl->failed;
}

QString WebView2Runtime::errorString() const
{
    return m_impl->error;
}

WebView2View* WebView2Runtime::createView(const QUrl& initialUrl,
                                          std::function<bool(const QUrl&)> allowNavigation,
                                          QWidget* parent)
{
    if (m_impl->shutdown) {
        return nullptr;
    }

    if (!m_impl->started) {
        m_impl->started = true;
        if (m_impl->runtimeFolder.isEmpty()
            || !QFileInfo::exists(m_impl->runtimeFolder + QStringLiteral("/msedgewebview2.exe"))) {
            m_impl->fail(QStringLiteral("The bundled WebView2 runtime was not found."));
        } else {
            const QString base = QStandardPaths::writableLocation(QStandardPaths::TempLocation);
            m_impl->profileDir = QDir(base).filePath(
                QStringLiteral("StreamViewer/webview2-%1").arg(
                    QUuid::createUuid().toString(QUuid::WithoutBraces)));
            if (!QDir().mkpath(m_impl->profileDir)) {
                m_impl->fail(QStringLiteral("Could not create the temporary WebView2 profile directory."));
            } else {
                const HRESULT comResult = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
                m_impl->comInitialized = SUCCEEDED(comResult);
                const std::wstring runtimeWide = QDir::toNativeSeparators(m_impl->runtimeFolder).toStdWString();
                const std::wstring profileWide = QDir::toNativeSeparators(m_impl->profileDir).toStdWString();
                QPointer<WebView2Runtime> self(this);
                auto handler = Microsoft::WRL::Callback<
                    ICoreWebView2CreateCoreWebView2EnvironmentCompletedHandler>(
                    [self](HRESULT result, ICoreWebView2Environment* environment) -> HRESULT {
                        if (!self) {
                            return S_OK;
                        }
                        Impl& impl = *self->m_impl;
                        if (FAILED(result) || !environment) {
                            impl.fail(hresultError(QStringLiteral("WebView2 environment creation failed"), result));
                            return S_OK;
                        }
                        if (impl.shutdown) {
                            return S_OK;
                        }
                        impl.environment = environment;
                        emit self->environmentReady();
                        return S_OK;
                    });
                const HRESULT hr = CreateCoreWebView2EnvironmentWithOptions(
                    runtimeWide.c_str(), profileWide.c_str(), nullptr, handler.Get());
                if (FAILED(hr)) {
                    m_impl->fail(hresultError(QStringLiteral("Could not start the bundled WebView2 runtime"), hr));
                }
            }
        }
    }

    auto* view = new WebView2View(*this, initialUrl, std::move(allowNavigation), parent);
    return view;
}

void WebView2Runtime::shutdown()
{
    if (m_impl->shutdown) {
        return;
    }
    m_impl->shutdown = true;

    const QList<QPointer<WebView2View>> views = m_impl->views;
    m_impl->views.clear();

    std::set<unsigned long> browserProcessIds;
    for (const QPointer<WebView2View>& view : views) {
        if (!view || !view->m_impl || !view->m_impl->webView) {
            continue;
        }
        UINT32 processId = 0;
        if (SUCCEEDED(view->m_impl->webView->get_BrowserProcessId(&processId)) && processId != 0) {
            browserProcessIds.insert(static_cast<unsigned long>(processId));
        }
    }

    for (const QPointer<WebView2View>& view : views) {
        if (view) {
            view->closeView();
        }
    }
    m_impl->environment.Reset();

    // The fixed-version browser process exits shortly after its last controller
    // and environment are released. Give it a bounded chance to exit before
    // deleting the ephemeral profile so no process or profile is left behind.
    std::vector<HANDLE> processHandles;
    for (unsigned long processId : browserProcessIds) {
        if (HANDLE handle = OpenProcess(SYNCHRONIZE, FALSE, static_cast<DWORD>(processId))) {
            processHandles.push_back(handle);
        }
    }
    for (int attempt = 0; attempt < 100 && !processHandles.empty(); ++attempt) {
        QCoreApplication::processEvents(QEventLoop::ExcludeUserInputEvents);
        bool allExited = true;
        for (HANDLE handle : processHandles) {
            if (WaitForSingleObject(handle, 0) != WAIT_OBJECT_0) {
                allExited = false;
                break;
            }
        }
        if (allExited) {
            break;
        }
        QThread::msleep(20);
    }
    for (HANDLE handle : processHandles) {
        CloseHandle(handle);
    }

    if (!m_impl->profileDir.isEmpty()) {
        bool removed = false;
        for (int attempt = 0; attempt < 50; ++attempt) {
            QCoreApplication::processEvents(QEventLoop::ExcludeUserInputEvents);
            QDir dir(m_impl->profileDir);
            if (!dir.exists() || dir.removeRecursively()) {
                removed = true;
                break;
            }
            QThread::msleep(20);
        }
        if (!removed) {
            qWarning("Could not remove the temporary WebView2 profile directory: %s",
                     qPrintable(m_impl->profileDir));
        }
        m_impl->profileDir.clear();
    }

    if (m_impl->comInitialized) {
        CoUninitialize();
        m_impl->comInitialized = false;
    }
}

WebView2View::WebView2View(WebView2Runtime& runtime, const QUrl& initialUrl,
                           std::function<bool(const QUrl&)> allowNavigation, QWidget* parent)
    : QWidget(parent)
    , m_impl(std::make_unique<Impl>())
{
    m_impl->runtime = &runtime;
    m_impl->initialUrl = initialUrl;
    m_impl->allowNavigation = std::move(allowNavigation);

    setObjectName(QStringLiteral("chatWebView"));
    setAttribute(Qt::WA_NativeWindow, true);
    setAttribute(Qt::WA_NoSystemBackground, true);
    setAutoFillBackground(true);
    setFocusPolicy(Qt::StrongFocus);
    setStyleSheet(QStringLiteral("QWidget#chatWebView { background: #0e0f12; }"));

    if (runtime.m_impl) {
        runtime.m_impl->views.append(this);
    }

    connect(&runtime, &WebView2Runtime::failed, this, [this](const QString& message) {
        if (!m_impl->closed) {
            emit loadFailed(message);
        }
    });
    connect(&runtime, &WebView2Runtime::environmentReady, this, [this]() {
        if (!m_impl->closed) {
            attachEnvironment();
        }
    });

    if (runtime.isFailed()) {
        QPointer<WebView2View> self(this);
        QTimer::singleShot(0, this, [self]() {
            if (self && !self->m_impl->closed) {
                emit self->loadFailed(self->m_impl->runtime->errorString());
            }
        });
    } else if (runtime.m_impl && runtime.m_impl->environment) {
        QTimer::singleShot(0, this, [this]() {
            if (!m_impl->closed) {
                attachEnvironment();
            }
        });
    }

    // Force native handle creation so WebView2 can parent its child window now.
    winId();
}

WebView2View::~WebView2View()
{
    closeView();
    if (m_impl && m_impl->runtime && m_impl->runtime->m_impl) {
        m_impl->runtime->m_impl->views.removeAll(this);
    }
}

bool WebView2View::isReady() const
{
    return m_impl->ready;
}

void WebView2View::setSuppressed(bool suppressed)
{
    if (m_impl->suppressed == suppressed) {
        return;
    }
    m_impl->suppressed = suppressed;
    updateVisibility();
}

void WebView2View::closeView()
{
    if (m_impl->closed) {
        return;
    }
    m_impl->closed = true;
    m_impl->ready = false;
    m_impl->removeEvents();
    if (m_impl->controller) {
        m_impl->controller->Close();
    }
    m_impl->webView.Reset();
    m_impl->webView4.Reset();
    m_impl->controller.Reset();
    m_impl->navigationStartingHandler.Reset();
    m_impl->newWindowHandler.Reset();
    m_impl->permissionHandler.Reset();
    m_impl->downloadHandler.Reset();
    m_impl->processFailedHandler.Reset();
    m_impl->gotFocusHandler.Reset();
    if (m_impl->runtime && m_impl->runtime->m_impl) {
        m_impl->runtime->m_impl->views.removeAll(this);
    }
}

void WebView2View::attachEnvironment()
{
    if (m_impl->closed || m_impl->controllerRequested) {
        return;
    }
    if (!m_impl->runtime || !m_impl->runtime->m_impl || !m_impl->runtime->m_impl->environment) {
        return;
    }
    m_impl->controllerRequested = true;

    ComPtr<ICoreWebView2Environment> environment = m_impl->runtime->m_impl->environment;
    const HWND parentWindow = reinterpret_cast<HWND>(winId());
    QPointer<WebView2View> self(this);
    auto handler = Microsoft::WRL::Callback<ICoreWebView2CreateCoreWebView2ControllerCompletedHandler>(
        [self](HRESULT result, ICoreWebView2Controller* controller) -> HRESULT {
            if (!self || self->m_impl->closed) {
                if (controller) {
                    controller->Close();
                }
                return S_OK;
            }
            if (FAILED(result) || !controller) {
                emit self->loadFailed(hresultError(QStringLiteral("Could not create the chat view"), result));
                return S_OK;
            }
            self->attachController(controller);
            return S_OK;
        });

    const HRESULT hr = environment->CreateCoreWebView2Controller(parentWindow, handler.Get());
    if (FAILED(hr)) {
        emit loadFailed(hresultError(QStringLiteral("Could not create the chat view"), hr));
    }
}

void WebView2View::attachController(void* rawController)
{
    auto* controller = static_cast<ICoreWebView2Controller*>(rawController);
    if (!controller) {
        return;
    }
    Impl& impl = *m_impl;
    impl.controller = controller;
    if (FAILED(controller->get_CoreWebView2(&impl.webView)) || !impl.webView) {
        emit loadFailed(QStringLiteral("The WebView2 controller did not expose a web view."));
        return;
    }
    impl.webView.As(&impl.webView4);

    ComPtr<ICoreWebView2Settings> settings;
    if (SUCCEEDED(impl.webView->get_Settings(&settings)) && settings) {
        settings->put_IsScriptEnabled(TRUE);
        settings->put_IsWebMessageEnabled(FALSE);
        settings->put_AreDefaultScriptDialogsEnabled(FALSE);
        settings->put_IsStatusBarEnabled(FALSE);
        settings->put_AreDevToolsEnabled(FALSE);
        settings->put_AreDefaultContextMenusEnabled(FALSE);
        settings->put_IsZoomControlEnabled(FALSE);
        ComPtr<ICoreWebView2Settings4> settings4;
        if (SUCCEEDED(settings.As(&settings4)) && settings4) {
            settings4->put_IsPasswordAutosaveEnabled(FALSE);
            settings4->put_IsGeneralAutofillEnabled(FALSE);
        }
    }

    QPointer<WebView2View> self(this);

    impl.navigationStartingHandler = Microsoft::WRL::Callback<
        ICoreWebView2NavigationStartingEventHandler>(
        [self](ICoreWebView2*, ICoreWebView2NavigationStartingEventArgs* args) -> HRESULT {
            if (!self || !args) {
                return S_OK;
            }
            LPWSTR raw = nullptr;
            args->get_Uri(&raw);
            const QUrl url = urlFromCoString(raw);
            if (!self->m_impl->allowNavigation || !self->m_impl->allowNavigation(url)) {
                args->put_Cancel(TRUE);
                if (isExternalWebUrl(url)) {
                    emit self->externalUrlRequested(url);
                }
            }
            return S_OK;
        });
    if (SUCCEEDED(impl.webView->add_NavigationStarting(impl.navigationStartingHandler.Get(),
                                                       &impl.navigationStartingToken))) {
        impl.navigationStartingRegistered = true;
    }

    impl.newWindowHandler = Microsoft::WRL::Callback<ICoreWebView2NewWindowRequestedEventHandler>(
        [self](ICoreWebView2*, ICoreWebView2NewWindowRequestedEventArgs* args) -> HRESULT {
            if (!self || !args) {
                return S_OK;
            }
            LPWSTR raw = nullptr;
            args->get_Uri(&raw);
            const QUrl url = urlFromCoString(raw);
            args->put_Handled(TRUE);
            if (isExternalWebUrl(url)) {
                emit self->externalUrlRequested(url);
            }
            return S_OK;
        });
    if (SUCCEEDED(impl.webView->add_NewWindowRequested(impl.newWindowHandler.Get(),
                                                       &impl.newWindowToken))) {
        impl.newWindowRegistered = true;
    }

    impl.permissionHandler = Microsoft::WRL::Callback<ICoreWebView2PermissionRequestedEventHandler>(
        [](ICoreWebView2*, ICoreWebView2PermissionRequestedEventArgs* args) -> HRESULT {
            if (args) {
                args->put_State(COREWEBVIEW2_PERMISSION_STATE_DENY);
            }
            return S_OK;
        });
    if (SUCCEEDED(impl.webView->add_PermissionRequested(impl.permissionHandler.Get(),
                                                        &impl.permissionToken))) {
        impl.permissionRegistered = true;
    }

    impl.downloadHandler = Microsoft::WRL::Callback<ICoreWebView2DownloadStartingEventHandler>(
        [](ICoreWebView2*, ICoreWebView2DownloadStartingEventArgs* args) -> HRESULT {
            if (args) {
                args->put_Cancel(TRUE);
            }
            return S_OK;
        });
    if (impl.webView4
        && SUCCEEDED(impl.webView4->add_DownloadStarting(impl.downloadHandler.Get(),
                                                         &impl.downloadToken))) {
        impl.downloadRegistered = true;
    }

    impl.processFailedHandler = Microsoft::WRL::Callback<ICoreWebView2ProcessFailedEventHandler>(
        [self](ICoreWebView2*, ICoreWebView2ProcessFailedEventArgs*) -> HRESULT {
            if (self && !self->m_impl->closed) {
                emit self->loadFailed(QStringLiteral("The chat page stopped unexpectedly."));
            }
            return S_OK;
        });
    if (SUCCEEDED(impl.webView->add_ProcessFailed(impl.processFailedHandler.Get(),
                                                  &impl.processFailedToken))) {
        impl.processFailedRegistered = true;
    }

    impl.gotFocusHandler = Microsoft::WRL::Callback<ICoreWebView2FocusChangedEventHandler>(
        [self](ICoreWebView2Controller*, IUnknown*) -> HRESULT {
            if (self && !self->m_impl->closed) {
                emit self->focusRequested();
            }
            return S_OK;
        });
    if (SUCCEEDED(impl.controller->add_GotFocus(impl.gotFocusHandler.Get(), &impl.gotFocusToken))) {
        impl.gotFocusRegistered = true;
    }

    syncBounds();
    updateVisibility();
    if (impl.initialUrl.isValid()) {
        const std::wstring url = impl.initialUrl.toString().toStdWString();
        impl.webView->Navigate(url.c_str());
    }
    impl.ready = true;
}

void WebView2View::syncBounds()
{
    if (!m_impl->controller) {
        return;
    }
    const qreal scale = devicePixelRatioF() > 0.0 ? devicePixelRatioF() : 1.0;
    RECT bounds{};
    bounds.left = 0;
    bounds.top = 0;
    bounds.right = qMax(0, static_cast<LONG>(std::lround(width() * scale)));
    bounds.bottom = qMax(0, static_cast<LONG>(std::lround(height() * scale)));
    m_impl->controller->put_Bounds(bounds);
}

void WebView2View::updateVisibility()
{
    if (!m_impl->controller || m_impl->closed) {
        return;
    }
    const BOOL visible = (isVisible() && !m_impl->suppressed) ? TRUE : FALSE;
    m_impl->controller->put_IsVisible(visible);
    if (visible) {
        syncBounds();
        m_impl->controller->NotifyParentWindowPositionChanged();
    }
}

void WebView2View::resizeEvent(QResizeEvent* event)
{
    QWidget::resizeEvent(event);
    syncBounds();
}

void WebView2View::showEvent(QShowEvent* event)
{
    QWidget::showEvent(event);
    updateVisibility();
}

void WebView2View::hideEvent(QHideEvent* event)
{
    QWidget::hideEvent(event);
    updateVisibility();
}
