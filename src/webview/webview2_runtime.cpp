#include "webview/webview2_runtime.h"

#include <QCoreApplication>
#include <QDebug>
#include <QDir>
#include <QEventLoop>
#include <QFileInfo>
#include <QMetaObject>
#include <QPointer>
#include <QStandardPaths>
#include <QStringList>
#include <QThread>
#include <QTimer>
#include <QUuid>
#include <QWidget>

#include <windows.h>
#include <objbase.h>
#include <wrl/client.h>
#include <wrl/event.h>
#include <wrl/implements.h>
#include <WebView2.h>

#include <cmath>
#include <set>
#include <string>
#include <utility>
#include <vector>

using Microsoft::WRL::ComPtr;

QString installedSystemWebView2Version()
{
    LPWSTR raw = nullptr;
    const HRESULT hr = GetAvailableCoreWebView2BrowserVersionString(nullptr, &raw);
    if (FAILED(hr) || !raw) {
        if (raw) {
            CoTaskMemFree(raw);
        }
        return {};
    }
    const QString version = QString::fromWCharArray(raw);
    CoTaskMemFree(raw);
    return version;
}

namespace {

bool hasRuntimeExecutable(const QString& folder)
{
    const QString trimmed = folder.trimmed();
    if (trimmed.isEmpty()) {
        return false;
    }
    const QString executable = QDir(trimmed).filePath(QStringLiteral("msedgewebview2.exe"));
    return QFileInfo::exists(executable);
}

webview2_runtime::Inventory buildInventory(
    const std::function<webview2_runtime::Locations()>& provider)
{
    webview2_runtime::Inventory inventory;
    if (provider) {
        const webview2_runtime::Locations locations = provider();
        const QString overrideFolder = locations.overrideFolder.trimmed();
        if (!overrideFolder.isEmpty()) {
            inventory.overrideFolder = overrideFolder;
            inventory.overrideValid = hasRuntimeExecutable(overrideFolder);
        }
        if (hasRuntimeExecutable(locations.managedFolder)) {
            inventory.managedFolder = QDir::cleanPath(locations.managedFolder.trimmed());
        }
    }
    inventory.systemVersion = installedSystemWebView2Version();
    return inventory;
}

QString sourceLabel(webview2_runtime::Source source)
{
    switch (source) {
    case webview2_runtime::Source::Override:
        return QStringLiteral("configured WebView2 runtime");
    case webview2_runtime::Source::System:
        return QStringLiteral("system WebView2 runtime");
    case webview2_runtime::Source::Managed:
        return QStringLiteral("app-managed WebView2 runtime");
    }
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

void waitForProcesses(const std::set<unsigned long>& processIds)
{
    std::vector<HANDLE> processHandles;
    for (unsigned long processId : processIds) {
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
}

} // namespace

struct WebView2Runtime::Impl
{
    WebView2Runtime* q = nullptr;
    std::function<webview2_runtime::Locations()> locationsProvider;
    QString profileDir;
    ComPtr<ICoreWebView2Environment> environment;
    QList<QPointer<WebView2View>> views;
    QList<webview2_runtime::Candidate> candidates;
    QStringList candidateErrors;
    std::set<unsigned long> browserProcessIds;
    QWidget* parkingHost = nullptr;
    bool comInitialized = false;
    bool environmentRequested = false;
    bool environmentReady = false;
    bool shutdown = false;
    bool failed = false;
    QString error;
    int candidateIndex = 0;
    int generation = 0;

    HWND parkingHwnd()
    {
        if (!parkingHost) {
            parkingHost = new QWidget(nullptr, Qt::Window | Qt::FramelessWindowHint);
            parkingHost->setObjectName(QStringLiteral("webView2ParkingHost"));
            parkingHost->setAttribute(Qt::WA_QuitOnClose, false);
            parkingHost->setAttribute(Qt::WA_ShowWithoutActivating, true);
            parkingHost->resize(1, 1);
            parkingHost->winId();
        }
        return reinterpret_cast<HWND>(parkingHost->winId());
    }

    void fail(const QString& message)
    {
        failed = true;
        error = message;
        environmentRequested = false;
        environmentReady = false;
        emit q->failed(message);
    }

    // Records why a candidate failed and moves on to the next one, or reports
    // a combined error once every candidate has been tried.
    void candidateFailed(const webview2_runtime::Candidate& candidate, HRESULT result)
    {
        const QString action = candidate.folder.isEmpty()
            ? QStringLiteral("WebView2 environment creation failed")
            : QStringLiteral("WebView2 environment creation failed for %1")
                  .arg(QDir::toNativeSeparators(candidate.folder));
        const QString detail = hresultError(action, result);
        candidateErrors.append(QStringLiteral("%1: %2").arg(sourceLabel(candidate.source), detail));
        qWarning("WebView2 runtime unavailable (%s): %s",
                 qPrintable(sourceLabel(candidate.source)), qPrintable(detail));
        ++candidateIndex;
        if (candidateIndex < candidates.size()) {
            q->tryNextCandidate();
            return;
        }
        fail(QStringLiteral("Could not start a WebView2 runtime. %1")
                 .arg(candidateErrors.join(QStringLiteral("; "))));
    }
};

struct WebView2View::Impl
{
    QPointer<WebView2Runtime> runtime = nullptr;
    QUrl initialUrl;
    std::function<bool(const QUrl&)> allowNavigation;
    QPointer<QWidget> host;
    QMetaObject::Connection hostDestroyedConnection;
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
    bool shown = false;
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

WebView2Runtime::WebView2Runtime(std::function<webview2_runtime::Locations()> runtimeLocationsProvider,
                                 QObject* parent)
    : QObject(parent)
    , m_impl(std::make_unique<Impl>())
{
    m_impl->q = this;
    m_impl->locationsProvider = std::move(runtimeLocationsProvider);
}

WebView2Runtime::~WebView2Runtime()
{
    shutdown();
}

bool WebView2Runtime::isAvailable() const
{
    if (!m_impl || m_impl->shutdown) {
        return false;
    }
    return webview2_runtime::available(buildInventory(m_impl->locationsProvider));
}

bool WebView2Runtime::isFailed() const
{
    return m_impl->failed;
}

QString WebView2Runtime::errorString() const
{
    return m_impl->error;
}

void WebView2Runtime::startEnvironment()
{
    if (m_impl->shutdown || m_impl->failed || m_impl->environmentReady || m_impl->environmentRequested) {
        return;
    }
    m_impl->environmentRequested = true;

    const webview2_runtime::Inventory inventory = buildInventory(m_impl->locationsProvider);
    m_impl->candidates = webview2_runtime::candidates(inventory);
    m_impl->candidateErrors.clear();
    m_impl->candidateIndex = 0;
    if (m_impl->candidates.isEmpty()) {
        const QString overrideFolder = inventory.overrideFolder.trimmed();
        if (!overrideFolder.isEmpty()) {
            m_impl->fail(QStringLiteral(
                "The configured WebView2 runtime path does not contain msedgewebview2.exe: %1")
                .arg(QDir::toNativeSeparators(overrideFolder)));
        } else {
            m_impl->fail(QStringLiteral(
                "No WebView2 runtime is available. Install Microsoft Edge WebView2 Runtime, or "
                "install the app-managed runtime from Settings > Components."));
        }
        return;
    }

    if (m_impl->profileDir.isEmpty()) {
        const QString base = QStandardPaths::writableLocation(QStandardPaths::TempLocation);
        m_impl->profileDir = QDir(base).filePath(
            QStringLiteral("StreamTile/webview2-%1").arg(
                QUuid::createUuid().toString(QUuid::WithoutBraces)));
    }
    if (!QDir().mkpath(m_impl->profileDir)) {
        m_impl->fail(QStringLiteral("Could not create the temporary WebView2 profile directory."));
        return;
    }

    if (!m_impl->comInitialized) {
        const HRESULT comResult = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
        m_impl->comInitialized = SUCCEEDED(comResult);
    }

    tryNextCandidate();
}

void WebView2Runtime::tryNextCandidate()
{
    if (!m_impl || m_impl->shutdown || m_impl->environmentReady
        || m_impl->candidateIndex >= m_impl->candidates.size()) {
        return;
    }
    const webview2_runtime::Candidate candidate = m_impl->candidates.at(m_impl->candidateIndex);
    const int generation = m_impl->generation;
    const std::wstring runtimeWide
        = QDir::toNativeSeparators(candidate.folder).toStdWString();
    const std::wstring profileWide = QDir::toNativeSeparators(m_impl->profileDir).toStdWString();
    QPointer<WebView2Runtime> self(this);
    auto handler = Microsoft::WRL::Callback<
        ICoreWebView2CreateCoreWebView2EnvironmentCompletedHandler>(
        [self, generation, candidate](HRESULT result, ICoreWebView2Environment* environment) -> HRESULT {
            if (!self) {
                return S_OK;
            }
            Impl& impl = *self->m_impl;
            if (impl.shutdown || generation != impl.generation) {
                return S_OK;
            }
            if (FAILED(result) || !environment) {
                impl.candidateFailed(candidate, result);
                return S_OK;
            }
            impl.environmentRequested = false;
            impl.environment = environment;
            impl.environmentReady = true;
            if (candidate.source == webview2_runtime::Source::System) {
                qInfo("Using system WebView2 runtime %s", qPrintable(candidate.version));
            } else if (candidate.source == webview2_runtime::Source::Override) {
                qInfo("Using configured WebView2 runtime: %s",
                      qPrintable(QDir::toNativeSeparators(candidate.folder)));
            } else {
                qInfo("Using app-managed WebView2 runtime: %s",
                      qPrintable(QDir::toNativeSeparators(candidate.folder)));
            }
            emit self->environmentReady();
            return S_OK;
        });
    const HRESULT hr = CreateCoreWebView2EnvironmentWithOptions(
        candidate.folder.isEmpty() ? nullptr : runtimeWide.c_str(),
        profileWide.c_str(), nullptr, handler.Get());
    if (FAILED(hr)) {
        m_impl->candidateFailed(candidate, hr);
    }
}

WebView2View* WebView2Runtime::createView(const QUrl& initialUrl,
                                          std::function<bool(const QUrl&)> allowNavigation)
{
    if (m_impl->shutdown) {
        return nullptr;
    }
    startEnvironment();
    return new WebView2View(*this, initialUrl, std::move(allowNavigation));
}

void WebView2Runtime::releaseEnvironment()
{
    if (m_impl->shutdown) {
        return;
    }
    ++m_impl->generation;
    m_impl->environmentRequested = false;

    const QList<QPointer<WebView2View>> views = m_impl->views;
    for (const QPointer<WebView2View>& view : views) {
        if (view) {
            view->closeView();
        }
    }

    m_impl->environment.Reset();
    m_impl->environmentReady = false;
    waitForProcesses(m_impl->browserProcessIds);
    m_impl->browserProcessIds.clear();
    // A later chat tile resolves the runtime source again so a newly installed
    // or removed app-managed runtime, or a newly available system runtime,
    // takes effect without restarting.
    m_impl->candidates.clear();
    m_impl->candidateErrors.clear();
    m_impl->candidateIndex = 0;
    m_impl->failed = false;
    m_impl->error.clear();
}

void WebView2Runtime::shutdown()
{
    if (m_impl->shutdown) {
        return;
    }
    releaseEnvironment();
    m_impl->shutdown = true;
    ++m_impl->generation;

    // The browser process exits shortly after its last controller and
    // environment are released. releaseEnvironment() already gave it a
    // bounded chance to exit before the ephemeral profile is removed.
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

    if (m_impl->parkingHost) {
        delete m_impl->parkingHost;
        m_impl->parkingHost = nullptr;
    }

    if (m_impl->comInitialized) {
        CoUninitialize();
        m_impl->comInitialized = false;
    }
}

WebView2View::WebView2View(WebView2Runtime& runtime, const QUrl& initialUrl,
                           std::function<bool(const QUrl&)> allowNavigation, QObject* parent)
    : QObject(parent)
    , m_impl(std::make_unique<Impl>())
{
    m_impl->runtime = &runtime;
    m_impl->initialUrl = initialUrl;
    m_impl->allowNavigation = std::move(allowNavigation);

    runtime.m_impl->views.append(this);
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
    } else if (runtime.m_impl->environmentReady) {
        QTimer::singleShot(0, this, [this]() {
            if (!m_impl->closed) {
                attachEnvironment();
            }
        });
    }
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

void WebView2View::attachTo(QWidget* host)
{
    if (m_impl->closed) {
        return;
    }
    if (!host) {
        detach();
        return;
    }
    if (m_impl->host == host) {
        if (m_impl->controller) {
            m_impl->controller->put_ParentWindow(reinterpret_cast<HWND>(host->winId()));
        }
        refresh();
        return;
    }

    if (m_impl->controller) {
        m_impl->controller->put_IsVisible(FALSE);
    }
    if (m_impl->host) {
        m_impl->host->removeEventFilter(this);
        disconnect(m_impl->hostDestroyedConnection);
    }
    m_impl->host = host;
    host->installEventFilter(this);
    m_impl->hostDestroyedConnection = connect(host, &QObject::destroyed, this, [this]() {
        m_impl->host.clear();
        m_impl->hostDestroyedConnection = {};
        if (!m_impl->closed && m_impl->controller) {
            m_impl->controller->put_IsVisible(FALSE);
            if (m_impl->runtime && m_impl->runtime->m_impl) {
                const HWND parking = m_impl->runtime->m_impl->parkingHwnd();
                if (parking) {
                    m_impl->controller->put_ParentWindow(parking);
                }
            }
        }
    });

    if (m_impl->controller) {
        m_impl->controller->put_ParentWindow(reinterpret_cast<HWND>(host->winId()));
        syncBounds();
        updateVisibility();
    }
}

void WebView2View::detach()
{
    if (m_impl->host) {
        m_impl->host->removeEventFilter(this);
        disconnect(m_impl->hostDestroyedConnection);
        m_impl->hostDestroyedConnection = {};
        m_impl->host.clear();
    }
    m_impl->shown = false;
    m_impl->suppressed = false;
    if (!m_impl->closed && m_impl->controller) {
        m_impl->controller->put_IsVisible(FALSE);
        if (m_impl->runtime && m_impl->runtime->m_impl) {
            const HWND parking = m_impl->runtime->m_impl->parkingHwnd();
            if (parking) {
                m_impl->controller->put_ParentWindow(parking);
                RECT bounds{};
                m_impl->controller->put_Bounds(bounds);
            }
        }
    }
}

void WebView2View::setShown(bool shown)
{
    if (m_impl->shown == shown) {
        return;
    }
    m_impl->shown = shown;
    updateVisibility();
}

void WebView2View::setSuppressed(bool suppressed)
{
    if (m_impl->suppressed == suppressed) {
        return;
    }
    m_impl->suppressed = suppressed;
    updateVisibility();
}

void WebView2View::refresh()
{
    if (m_impl->closed) {
        return;
    }
    if (m_impl->host && m_impl->controller) {
        syncBounds();
    }
    updateVisibility();
}

void WebView2View::closeView()
{
    if (m_impl->closed) {
        return;
    }
    m_impl->closed = true;
    m_impl->ready = false;
    m_impl->shown = false;
    m_impl->suppressed = false;

    if (m_impl->host) {
        m_impl->host->removeEventFilter(this);
        disconnect(m_impl->hostDestroyedConnection);
        m_impl->hostDestroyedConnection = {};
        m_impl->host.clear();
    }
    m_impl->removeEvents();
    if (m_impl->controller) {
        m_impl->controller->put_IsVisible(FALSE);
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

bool WebView2View::eventFilter(QObject* watched, QEvent* event)
{
    if (watched == m_impl->host) {
        switch (event->type()) {
        case QEvent::Resize:
            syncBounds();
            return false;
        case QEvent::Show:
        case QEvent::Hide:
        case QEvent::Move:
            updateVisibility();
            return false;
        case QEvent::WinIdChange:
            if (!m_impl->closed && m_impl->host && m_impl->controller) {
                m_impl->controller->put_IsVisible(FALSE);
                m_impl->controller->put_ParentWindow(reinterpret_cast<HWND>(m_impl->host->winId()));
                syncBounds();
                updateVisibility();
            }
            return false;
        default:
            break;
        }
    }
    return QObject::eventFilter(watched, event);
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
    const HWND parentWindow = m_impl->runtime->m_impl->parkingHwnd();
    if (!parentWindow) {
        emit loadFailed(QStringLiteral("Could not create the chat view."));
        return;
    }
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

    UINT32 processId = 0;
    if (SUCCEEDED(impl.webView->get_BrowserProcessId(&processId)) && processId != 0
        && impl.runtime && impl.runtime->m_impl) {
        impl.runtime->m_impl->browserProcessIds.insert(static_cast<unsigned long>(processId));
    }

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

    if (impl.host) {
        impl.controller->put_IsVisible(FALSE);
        impl.controller->put_ParentWindow(reinterpret_cast<HWND>(impl.host->winId()));
        syncBounds();
    } else if (impl.runtime && impl.runtime->m_impl) {
        impl.controller->put_ParentWindow(impl.runtime->m_impl->parkingHwnd());
    }

    if (impl.initialUrl.isValid()) {
        const std::wstring url = impl.initialUrl.toString().toStdWString();
        impl.webView->Navigate(url.c_str());
    }
    impl.ready = true;
    updateVisibility();
}

void WebView2View::syncBounds()
{
    if (!m_impl->controller || !m_impl->host) {
        return;
    }
    const qreal scale = m_impl->host->devicePixelRatioF() > 0.0 ? m_impl->host->devicePixelRatioF() : 1.0;
    RECT bounds{};
    bounds.left = 0;
    bounds.top = 0;
    bounds.right = qMax(0, static_cast<LONG>(std::lround(m_impl->host->width() * scale)));
    bounds.bottom = qMax(0, static_cast<LONG>(std::lround(m_impl->host->height() * scale)));
    m_impl->controller->put_Bounds(bounds);
}

void WebView2View::updateVisibility()
{
    if (!m_impl->controller || m_impl->closed) {
        return;
    }
    const bool visible = m_impl->shown && !m_impl->suppressed && m_impl->host
        && m_impl->host->isVisible();
    if (visible) {
        syncBounds();
    }
    m_impl->controller->put_IsVisible(visible ? TRUE : FALSE);
    if (visible) {
        m_impl->controller->NotifyParentWindowPositionChanged();
    }
}
