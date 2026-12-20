#pragma once

#include "services/components.h"

#include <QObject>
#include <QString>

#include <memory>

class ProcessRunner;
class QNetworkAccessManager;

enum class ComponentInstallPhase {
    Missing,
    Resolving,
    Downloading,
    Extracting,
    Installing,
    Ready,
    Failed,
};

struct ComponentState
{
    ComponentInstallPhase phase = ComponentInstallPhase::Missing;
    QString installedVersion;
    QString targetVersion;
    QString message;
    qint64 received = 0;
    qint64 total = -1;

    bool busy() const
    {
        return phase == ComponentInstallPhase::Resolving || phase == ComponentInstallPhase::Downloading
            || phase == ComponentInstallPhase::Extracting || phase == ComponentInstallPhase::Installing;
    }
    bool installed() const { return !installedVersion.isEmpty(); }
};

// Resolves official upstream releases, downloads and verifies them, extracts
// with the Windows inbox tools, and activates versioned components under
// %LOCALAPPDATA%\StreamViewer\components\<component>\<version>.
class ComponentService final : public QObject
{
    Q_OBJECT

public:
    ComponentService(QString root, QNetworkAccessManager& network, ProcessRunner& runner,
                     QObject* parent = nullptr);
    ~ComponentService() override;

    QString root() const;

    ComponentState state(ComponentKind kind) const;
    bool isBusy(ComponentKind kind) const;
    QString installedVersion(ComponentKind kind) const;

    // Installs the latest release when the component is missing. When it is
    // already installed this only refreshes the reported state.
    void install(ComponentKind kind);

    // Explicitly checks the upstream latest release. Installs the release when
    // missing or newer; reports "up to date" otherwise. Never runs on a timer.
    void checkForUpdates(ComponentKind kind);

    // Removes every installed version of the component. Callers enforce any
    // usage restrictions (such as open chat tiles) first.
    bool remove(ComponentKind kind, QString* error = nullptr);

    void cancel(ComponentKind kind);

    // Cancels in-flight work, aborts network replies, and removes staging and
    // partially downloaded files. Installed versions stay in place.
    void shutdown();

signals:
    void stateChanged(ComponentKind kind);
    void completed(ComponentKind kind, bool success, const QString& message);

private:
    struct Impl;
    std::unique_ptr<Impl> m_impl;
};
