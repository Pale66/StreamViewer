#include "services/component_service.h"

#include "services/process_runner.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QPointer>
#include <QRegularExpression>
#include <QSaveFile>
#include <QStandardPaths>
#include <QUrl>
#include <QUuid>
#include <QVariant>

#include <algorithm>
#include <array>
#include <optional>
#include <utility>

namespace {

constexpr int kMetadataTimeoutMs = 30000;
constexpr int kDownloadTimeoutMs = 60000;
constexpr int kExtractTimeoutMs = 10 * 60 * 1000;
constexpr qint64 kMaxMetadataBytes = 8 * 1024 * 1024;
constexpr qint64 kProgressEmitBytes = 256 * 1024;

int kindIndex(ComponentKind kind)
{
    switch (kind) {
    case ComponentKind::YtDlp:
        return 0;
    case ComponentKind::Ffmpeg:
        return 1;
    case ComponentKind::WebView2:
        return 2;
    }
    return 0;
}

QString systemToolPath(const QString& name)
{
    const QString systemRoot = qEnvironmentVariable("SystemRoot", QStringLiteral("C:\\Windows"));
    return QDir(systemRoot).filePath(QStringLiteral("System32/%1").arg(name));
}

QUrl metadataUrl(ComponentKind kind)
{
    switch (kind) {
    case ComponentKind::YtDlp:
        return QUrl(QStringLiteral("https://api.github.com/repos/yt-dlp/yt-dlp/releases/latest"));
    case ComponentKind::Ffmpeg:
        return QUrl(QStringLiteral("https://api.github.com/repos/BtbN/FFmpeg-Builds/releases/latest"));
    case ComponentKind::WebView2:
        return QUrl(QStringLiteral("https://developer.microsoft.com/en-us/microsoft-edge/webview2/"));
    }
    return {};
}

QString archiveExtension(ComponentKind kind)
{
    switch (kind) {
    case ComponentKind::YtDlp:
        return QStringLiteral(".exe");
    case ComponentKind::Ffmpeg:
        return QStringLiteral(".zip");
    case ComponentKind::WebView2:
        return QStringLiteral(".cab");
    }
    return QString();
}

QString describePhase(ComponentKind kind, ComponentInstallPhase phase)
{
    const QString name = componentDisplayName(kind);
    switch (phase) {
    case ComponentInstallPhase::Missing:
        return QStringLiteral("%1 is not installed.").arg(name);
    case ComponentInstallPhase::Resolving:
        return QStringLiteral("Looking up the latest %1 release...").arg(name);
    case ComponentInstallPhase::Downloading:
        return QStringLiteral("Downloading %1...").arg(name);
    case ComponentInstallPhase::Extracting:
        return QStringLiteral("Extracting %1...").arg(name);
    case ComponentInstallPhase::Installing:
        return QStringLiteral("Activating %1...").arg(name);
    case ComponentInstallPhase::Ready:
        return QStringLiteral("%1 is ready.").arg(name);
    case ComponentInstallPhase::Failed:
        return QStringLiteral("%1 installation failed.").arg(name);
    }
    return {};
}

bool copyDirectoryContents(const QString& sourceDirPath, const QString& destinationDirPath,
                           QString* error)
{
    const QDir source(sourceDirPath);
    if (!source.exists()) {
        if (error) {
            *error = QStringLiteral("The extracted folder is missing: %1").arg(sourceDirPath);
        }
        return false;
    }
    if (!QDir().mkpath(destinationDirPath)) {
        if (error) {
            *error = QStringLiteral("Could not create the staging folder: %1").arg(destinationDirPath);
        }
        return false;
    }

    const QFileInfoList entries = source.entryInfoList(QDir::NoDotAndDotDot | QDir::AllEntries);
    for (const QFileInfo& entry : entries) {
        const QString destination =
            QDir(destinationDirPath).filePath(entry.fileName());
        if (entry.isDir()) {
            if (!copyDirectoryContents(entry.absoluteFilePath(), destination, error)) {
                return false;
            }
        } else if (!QFile::copy(entry.absoluteFilePath(), destination)) {
            if (error) {
                *error = QStringLiteral("Could not copy %1 to %2.").arg(entry.absoluteFilePath(), destination);
            }
            return false;
        }
    }
    return true;
}

QString findFileRecursively(const QString& directory, const QString& fileName)
{
    QDirIterator iterator(directory, QDir::Files, QDirIterator::Subdirectories);
    while (iterator.hasNext()) {
        const QString path = iterator.next();
        if (QFileInfo(path).fileName().compare(fileName, Qt::CaseInsensitive) == 0) {
            return path;
        }
    }
    return {};
}

void removePath(const QString& path)
{
    if (path.isEmpty()) {
        return;
    }
    const QFileInfo info(path);
    if (!info.exists()) {
        return;
    }
    if (info.isDir()) {
        QDir(path).removeRecursively();
    } else {
        QFile::remove(path);
    }
}

} // namespace

struct ComponentService::Impl
{
    struct Entry
    {
        ComponentInstallPhase phase = ComponentInstallPhase::Missing;
        QString targetVersion;
        QString message;
        qint64 received = 0;
        qint64 total = -1;
        qint64 lastProgressEmitted = 0;
        int generation = 0;
        ComponentRelease release;

        QPointer<QNetworkReply> metadataReply;
        QPointer<QNetworkReply> downloadReply;
        QFile* downloadFile = nullptr;
        QString downloadPath;
        QString extractDir;
        QString stagingDir;
        QString extractJobId;
        bool updateCheck = false;
        bool cancelling = false;
        bool extractingWebView2 = false;
    };

    ComponentService* q = nullptr;
    QString root;
    QNetworkAccessManager* network = nullptr;
    ProcessRunner* runner = nullptr;
    std::array<Entry, 3> entries;
    bool shuttingDown = false;

    Entry& entry(ComponentKind kind) { return entries.at(static_cast<size_t>(kindIndex(kind))); }
    const Entry& entry(ComponentKind kind) const
    {
        return entries.at(static_cast<size_t>(kindIndex(kind)));
    }

    ComponentState snapshot(ComponentKind kind) const
    {
        ComponentState state;
        const Entry& item = entry(kind);
        state.phase = item.phase;
        state.targetVersion = item.targetVersion;
        state.message = item.message;
        state.received = item.received;
        state.total = item.total;
        state.installedVersion = installedComponentVersion(root, kind);
        if (!state.busy() && state.phase == ComponentInstallPhase::Missing && state.installed()) {
            state.phase = ComponentInstallPhase::Ready;
        }
        return state;
    }

    void emitChanged(ComponentKind kind)
    {
        if (q && !shuttingDown) {
            emit q->stateChanged(kind);
        }
    }
    void emitCompleted(ComponentKind kind, bool success, const QString& message)
    {
        if (q && !shuttingDown) {
            emit q->completed(kind, success, message);
        }
    }

    void setPhase(ComponentKind kind, ComponentInstallPhase phase, const QString& message)
    {
        Entry& item = entry(kind);
        item.phase = phase;
        item.message = message;
        emitChanged(kind);
    }

    void closeDownloadFile(Entry& item, bool removeFile)
    {
        if (item.downloadFile) {
            if (item.downloadFile->isOpen()) {
                item.downloadFile->close();
            }
            delete item.downloadFile;
            item.downloadFile = nullptr;
        }
        if (removeFile) {
            removePath(item.downloadPath);
        }
        item.downloadPath.clear();
    }

    void clearTempFiles(Entry& item, bool removeDownload)
    {
        if (removeDownload) {
            closeDownloadFile(item, true);
        }
        if (!item.extractDir.isEmpty()) {
            removePath(item.extractDir);
            item.extractDir.clear();
        }
        if (!item.stagingDir.isEmpty()) {
            removePath(item.stagingDir);
            item.stagingDir.clear();
        }
        item.extractJobId.clear();
    }

    void abortNetwork(Entry& item)
    {
        if (item.metadataReply) {
            QNetworkReply* reply = item.metadataReply;
            item.metadataReply = nullptr;
            reply->disconnect(q);
            reply->abort();
            reply->deleteLater();
        }
        if (item.downloadReply) {
            QNetworkReply* reply = item.downloadReply;
            item.downloadReply = nullptr;
            reply->disconnect(q);
            reply->abort();
            reply->deleteLater();
        }
    }

    void resetAfterCancel(ComponentKind kind)
    {
        Entry& item = entry(kind);
        ++item.generation;
        abortNetwork(item);
        clearTempFiles(item, true);
        item.cancelling = false;
        item.release = {};
        const QString installed = installedComponentVersion(root, kind);
        item.phase = installed.isEmpty() ? ComponentInstallPhase::Missing
                                         : ComponentInstallPhase::Ready;
        item.message = QStringLiteral("Installation cancelled.");
        emitChanged(kind);
        emitCompleted(kind, false, item.message);
    }

    void fail(ComponentKind kind, const QString& message)
    {
        Entry& item = entry(kind);
        ++item.generation;
        abortNetwork(item);
        clearTempFiles(item, true);
        item.cancelling = false;
        item.phase = ComponentInstallPhase::Failed;
        item.message = message;
        qWarning("%s", qPrintable(message));
        emitChanged(kind);
        emitCompleted(kind, false, message);
    }

    void beginResolve(ComponentKind kind, bool updateCheck)
    {
        Entry& item = entry(kind);
        const int generation = ++item.generation;
        item.updateCheck = updateCheck;
        item.release = {};
        item.targetVersion.clear();
        item.received = 0;
        item.total = -1;
        item.lastProgressEmitted = 0;

        const QUrl url = metadataUrl(kind);
        QNetworkRequest request(url);
        request.setHeader(QNetworkRequest::UserAgentHeader, QStringLiteral("StreamViewer/0.1"));
        request.setRawHeader("Accept", "application/vnd.github+json, text/html;q=0.9, */*;q=0.1");
        request.setTransferTimeout(kMetadataTimeoutMs);
        request.setMaximumRedirectsAllowed(5);
        request.setAttribute(QNetworkRequest::CacheLoadControlAttribute, QNetworkRequest::AlwaysNetwork);

        setPhase(kind, ComponentInstallPhase::Resolving,
                 describePhase(kind, ComponentInstallPhase::Resolving));
        const QPointer<ComponentService> self(q);
        QNetworkReply* reply = network->get(request);
        item.metadataReply = reply;
        QObject::connect(reply, &QNetworkReply::finished, q, [self, kind, generation, reply]() {
            if (!self) {
                reply->deleteLater();
                return;
            }
            Impl& impl = *self->m_impl;
            Entry& entry = impl.entry(kind);
            if (generation != entry.generation) {
                reply->deleteLater();
                return;
            }
            entry.metadataReply = nullptr;
            const QByteArray body = reply->readAll();
            const bool networkError = reply->error() != QNetworkReply::NoError;
            const int httpStatus = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
            const QString errorText = reply->errorString();
            reply->deleteLater();

            if (networkError || (httpStatus != 0 && (httpStatus < 200 || httpStatus >= 300))
                || body.size() > kMaxMetadataBytes) {
                impl.fail(kind, QStringLiteral("Could not look up the latest %1 release: %2")
                                    .arg(componentDisplayName(kind),
                                         networkError ? errorText
                                                      : QStringLiteral("HTTP %1").arg(httpStatus)));
                return;
            }

            std::optional<ComponentRelease> release;
            switch (kind) {
            case ComponentKind::YtDlp:
                release = parseYtDlpLatestRelease(body);
                break;
            case ComponentKind::Ffmpeg:
                release = parseFfmpegLatestRelease(body);
                break;
            case ComponentKind::WebView2:
                release = parseWebView2RuntimePage(body);
                break;
            }
            if (!release) {
                impl.fail(kind, QStringLiteral(
                                    "The upstream %1 release page did not contain a supported x64 asset. "
                                    "The provider layout may have changed.")
                                    .arg(componentDisplayName(kind)));
                return;
            }

            const QString installed = installedComponentVersion(impl.root, kind);
            if (entry.updateCheck && !installed.isEmpty()
                && !isNewerComponentVersion(release->version, installed)) {
                entry.phase = installed.isEmpty() ? ComponentInstallPhase::Missing
                                                  : ComponentInstallPhase::Ready;
                entry.targetVersion = release->version;
                entry.message = QStringLiteral("%1 %2 is already the latest installed version.")
                                    .arg(componentDisplayName(kind), installed);
                impl.emitChanged(kind);
                impl.emitCompleted(kind, true, entry.message);
                return;
            }

            entry.release = *release;
            entry.targetVersion = release->version;
            qInfo("Installing %s %s from %s", qPrintable(componentDisplayName(kind)),
                  qPrintable(release->version), qPrintable(release->downloadUrl.toString()));
            impl.beginDownload(kind);
        });
    }

    void beginDownload(ComponentKind kind)
    {
        Entry& item = entry(kind);
        const int generation = item.generation;
        const QString downloadsDir = QDir(root).filePath(QStringLiteral(".downloads"));
        if (!QDir().mkpath(downloadsDir)) {
            fail(kind, QStringLiteral("Could not create the component download folder: %1")
                           .arg(downloadsDir));
            return;
        }

        QString safeName = item.release.fileName;
        if (safeName.isEmpty()) {
            safeName = QStringLiteral("%1%2").arg(componentId(kind), archiveExtension(kind));
        }
        safeName.replace(QRegularExpression(QStringLiteral("[^A-Za-z0-9._-]")), QStringLiteral("_"));
        item.downloadPath = QDir(downloadsDir).filePath(
            QStringLiteral("%1-%2-%3").arg(componentId(kind),
                                            QUuid::createUuid().toString(QUuid::WithoutBraces).left(8),
                                            safeName));
        item.downloadFile = new QFile(item.downloadPath);
        if (!item.downloadFile->open(QIODevice::WriteOnly)) {
            const QString error = item.downloadFile->errorString();
            closeDownloadFile(item, true);
            fail(kind, QStringLiteral("Could not create the download file: %1").arg(error));
            return;
        }

        item.received = 0;
        item.total = -1;
        item.lastProgressEmitted = 0;

        QNetworkRequest request(item.release.downloadUrl);
        request.setHeader(QNetworkRequest::UserAgentHeader, QStringLiteral("StreamViewer/0.1"));
        request.setTransferTimeout(kDownloadTimeoutMs);
        request.setMaximumRedirectsAllowed(5);
        request.setAttribute(QNetworkRequest::CacheLoadControlAttribute, QNetworkRequest::AlwaysNetwork);

        setPhase(kind, ComponentInstallPhase::Downloading,
                 describePhase(kind, ComponentInstallPhase::Downloading));
        const QPointer<ComponentService> self(q);
        QNetworkReply* reply = network->get(request);
        item.downloadReply = reply;

        QObject::connect(reply, &QNetworkReply::metaDataChanged, q, [self, kind, generation, reply]() {
            if (!self) {
                return;
            }
            Impl& impl = *self->m_impl;
            Entry& entry = impl.entry(kind);
            if (generation != entry.generation || entry.downloadReply != reply) {
                return;
            }
            const QVariant length = reply->header(QNetworkRequest::ContentLengthHeader);
            if (length.isValid()) {
                entry.total = length.toLongLong();
            }
            impl.emitChanged(kind);
        });
        QObject::connect(reply, &QNetworkReply::readyRead, q, [self, kind, generation, reply]() {
            if (!self) {
                return;
            }
            Impl& impl = *self->m_impl;
            Entry& entry = impl.entry(kind);
            if (generation != entry.generation || entry.downloadReply != reply || !entry.downloadFile) {
                return;
            }
            const QByteArray chunk = reply->readAll();
            if (!chunk.isEmpty()) {
                if (entry.downloadFile->write(chunk) != chunk.size()) {
                    impl.fail(kind, QStringLiteral("Could not write the downloaded %1 file: %2")
                                        .arg(componentDisplayName(kind),
                                             entry.downloadFile->errorString()));
                    return;
                }
                entry.received += chunk.size();
                if (entry.received - entry.lastProgressEmitted >= kProgressEmitBytes) {
                    entry.lastProgressEmitted = entry.received;
                    impl.emitChanged(kind);
                }
            }
        });
        QObject::connect(reply, &QNetworkReply::downloadProgress, q,
                         [self, kind, generation, reply](qint64 received, qint64 total) {
                             if (!self) {
                                 return;
                             }
                             Impl& impl = *self->m_impl;
                             Entry& entry = impl.entry(kind);
                             if (generation != entry.generation || entry.downloadReply != reply) {
                                 return;
                             }
                             if (total > 0) {
                                 entry.total = total;
                             }
                             if (received - entry.lastProgressEmitted >= kProgressEmitBytes) {
                                 entry.lastProgressEmitted = received;
                                 impl.emitChanged(kind);
                             }
                         });
        QObject::connect(reply, &QNetworkReply::finished, q, [self, kind, generation, reply]() {
            if (!self) {
                reply->deleteLater();
                return;
            }
            Impl& impl = *self->m_impl;
            Entry& entry = impl.entry(kind);
            if (generation != entry.generation || entry.downloadReply != reply) {
                reply->deleteLater();
                return;
            }
            entry.downloadReply = nullptr;

            const QNetworkReply::NetworkError error = reply->error();
            const QString errorText = reply->errorString();
            const int httpStatus = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
            const QByteArray tail = reply->readAll();
            reply->deleteLater();

            if (entry.downloadFile) {
                if (!tail.isEmpty()) {
                    if (entry.downloadFile->write(tail) != tail.size()) {
                        impl.fail(kind, QStringLiteral("Could not write the downloaded %1 file.")
                                            .arg(componentDisplayName(kind)));
                        return;
                    }
                    entry.received += tail.size();
                }
                entry.downloadFile->close();
                delete entry.downloadFile;
                entry.downloadFile = nullptr;
            }

            if (error != QNetworkReply::NoError || (httpStatus != 0 && (httpStatus < 200 || httpStatus >= 300))) {
                impl.fail(kind, QStringLiteral("Downloading %1 failed: %2")
                                    .arg(componentDisplayName(kind),
                                         error != QNetworkReply::NoError
                                             ? errorText
                                             : QStringLiteral("HTTP %1").arg(httpStatus)));
                return;
            }

            if (entry.release.hasChecksum()) {
                const QString actual = fileSha256Hex(entry.downloadPath);
                if (actual.compare(entry.release.sha256, Qt::CaseInsensitive) != 0) {
                    impl.fail(kind, QStringLiteral(
                                        "The downloaded %1 file failed SHA-256 verification "
                                        "(expected %2, got %3). The partial download was removed.")
                                        .arg(componentDisplayName(kind), entry.release.sha256,
                                             actual.isEmpty() ? QStringLiteral("unreadable") : actual));
                    return;
                }
                qInfo("Verified %s %s (SHA-256 %s)", qPrintable(componentDisplayName(kind)),
                      qPrintable(entry.release.version), qPrintable(actual));
            } else {
                qInfo("%s %s was downloaded from the official source; no checksum is published in "
                      "the release document.", qPrintable(componentDisplayName(kind)),
                      qPrintable(entry.release.version));
            }

            impl.beginExtract(kind);
        });
    }

    void beginExtract(ComponentKind kind)
    {
        Entry& item = entry(kind);
        const QString componentDir = managedComponentDir(root, kind);
        if (!QDir().mkpath(componentDir)) {
            fail(kind, QStringLiteral("Could not create the component folder: %1").arg(componentDir));
            return;
        }
        const QString suffix = QUuid::createUuid().toString(QUuid::WithoutBraces).left(8);
        item.stagingDir = QDir(componentDir).filePath(QStringLiteral(".staging-%1").arg(suffix));
        if (!QDir().mkpath(item.stagingDir)) {
            fail(kind, QStringLiteral("Could not create the staging folder: %1").arg(item.stagingDir));
            return;
        }

        if (kind == ComponentKind::YtDlp) {
            setPhase(kind, ComponentInstallPhase::Installing,
                     describePhase(kind, ComponentInstallPhase::Installing));
            const QString destination =
                QDir(item.stagingDir).filePath(componentExpectedExecutable(kind));
            if (!QFile::copy(item.downloadPath, destination)) {
                fail(kind, QStringLiteral("Could not stage yt-dlp.exe for activation."));
                return;
            }
            removePath(item.downloadPath);
            item.downloadPath.clear();
            finishExtraction(kind);
            return;
        }

        item.extractDir = QDir(componentDir).filePath(QStringLiteral(".extract-%1").arg(suffix));
        if (!QDir().mkpath(item.extractDir)) {
            fail(kind, QStringLiteral("Could not create the extraction folder: %1").arg(item.extractDir));
            return;
        }

        setPhase(kind, ComponentInstallPhase::Extracting,
                 describePhase(kind, ComponentInstallPhase::Extracting));

        QString program;
        QStringList arguments;
        if (kind == ComponentKind::Ffmpeg) {
            program = systemToolPath(QStringLiteral("tar.exe"));
            arguments << QStringLiteral("-xf") << item.downloadPath << QStringLiteral("-C")
                      << item.extractDir;
        } else {
            program = systemToolPath(QStringLiteral("expand.exe"));
            arguments << QStringLiteral("-F:*") << item.downloadPath << item.extractDir;
        }

        const QString jobId = runner->run(program, arguments, kExtractTimeoutMs);
        item.extractJobId = jobId;
        item.extractingWebView2 = kind == ComponentKind::WebView2;

        const int generation = item.generation;
        const QPointer<ComponentService> self(q);
        QObject::connect(runner, &ProcessRunner::finished, q,
                         [self, kind, generation](const QString& finishedJobId, const ProcessResult& result) {
                             if (!self) {
                                 return;
                             }
                             Impl& impl = *self->m_impl;
                             Entry& entry = impl.entry(kind);
                             if (generation != entry.generation || finishedJobId != entry.extractJobId) {
                                 return;
                             }
                             entry.extractJobId.clear();
                             if (entry.cancelling || result.cancelled) {
                                 impl.resetAfterCancel(kind);
                                 return;
                             }
                             if (!result.succeeded()) {
                                 QString detail = QString::fromUtf8(result.standardError).trimmed();
                                 if (detail.isEmpty()) {
                                     detail = QString::fromUtf8(result.standardOutput).trimmed();
                                 }
                                 if (detail.size() > 1000) {
                                     detail = detail.right(1000);
                                 }
                                 impl.fail(kind,
                                           QStringLiteral("Could not extract %1 %2 (exit code %3): %4")
                                               .arg(componentDisplayName(kind), entry.release.version)
                                               .arg(result.exitCode)
                                               .arg(detail.isEmpty()
                                                        ? QStringLiteral("no diagnostic output")
                                                        : detail));
                                 return;
                             }
                             impl.finishExtraction(kind);
                         });
    }

    void finishExtraction(ComponentKind kind)
    {
        Entry& item = entry(kind);
        const QString expectedExecutable = componentExpectedExecutable(kind);

        if (kind == ComponentKind::Ffmpeg || kind == ComponentKind::WebView2) {
            setPhase(kind, ComponentInstallPhase::Installing,
                     describePhase(kind, ComponentInstallPhase::Installing));
            const QString extracted = findFileRecursively(item.extractDir, expectedExecutable);
            if (extracted.isEmpty()) {
                fail(kind, QStringLiteral("The extracted %1 archive did not contain %2.")
                               .arg(componentDisplayName(kind), expectedExecutable));
                return;
            }
            const QString sourceDir = QFileInfo(extracted).absolutePath();
            QString copyError;
            if (!copyDirectoryContents(sourceDir, item.stagingDir, &copyError)) {
                fail(kind, QStringLiteral("Could not prepare %1 for activation: %2")
                               .arg(componentDisplayName(kind), copyError));
                return;
            }
        }

        const QFileInfo stagedExecutable(QDir(item.stagingDir).filePath(expectedExecutable));
        if (!stagedExecutable.isFile()) {
            fail(kind, QStringLiteral("The staged %1 is missing %2.")
                           .arg(componentDisplayName(kind), expectedExecutable));
            return;
        }

        const QString version = item.release.version;
        QString activationError;
        if (!activateComponent(root, kind, version, item.stagingDir, &activationError)) {
            fail(kind, activationError);
            return;
        }
        item.stagingDir.clear();
        if (!item.extractDir.isEmpty()) {
            removePath(item.extractDir);
            item.extractDir.clear();
        }
        removePath(item.downloadPath);
        item.downloadPath.clear();
        pruneOldVersions(kind, version);

        item.phase = ComponentInstallPhase::Ready;
        item.message = QStringLiteral("Installed %1 %2.").arg(componentDisplayName(kind), version);
        item.received = item.total > 0 ? item.total : item.received;
        item.targetVersion.clear();
        qInfo("%s", qPrintable(item.message));
        emitChanged(kind);
        emitCompleted(kind, true, item.message);
    }

    void pruneOldVersions(ComponentKind kind, const QString& keepVersion)
    {
        // Keep the newly active version and the most recent older version so
        // an interrupted or in-use prior version remains available; remove
        // strictly older leftovers.
        const QString componentDir = managedComponentDir(root, kind);
        QDir dir(componentDir);
        const QStringList names = dir.entryList(QDir::Dirs | QDir::NoDotAndDotDot);
        QStringList versions;
        for (const QString& name : names) {
            if (name == QStringLiteral("current") || name.startsWith(QLatin1Char('.'))) {
                continue;
            }
            versions.append(name);
        }
        std::sort(versions.begin(), versions.end(), [](const QString& first, const QString& second) {
            return compareComponentVersions(first, second) > 0;
        });

        const QString keepCurrent = componentVersionDirectoryName(keepVersion);
        QString previous;
        for (const QString& name : versions) {
            if (name == keepCurrent) {
                continue;
            }
            if (previous.isEmpty() && compareComponentVersions(name, keepCurrent) < 0) {
                previous = name;
                continue;
            }
            if (!previous.isEmpty() && name == previous) {
                continue;
            }
            if (compareComponentVersions(name, keepCurrent) >= 0) {
                // A newer leftover from a previous interrupted run; keep it
                // only when it is not older than the active version.
                previous = previous.isEmpty() ? name : previous;
                continue;
            }
            removePath(dir.filePath(name));
        }
    }
};

ComponentService::ComponentService(QString root, QNetworkAccessManager& network, ProcessRunner& runner,
                                   QObject* parent)
    : QObject(parent)
    , m_impl(std::make_unique<Impl>())
{
    m_impl->q = this;
    m_impl->root = QDir::cleanPath(root);
    m_impl->network = &network;
    m_impl->runner = &runner;

    if (!m_impl->root.isEmpty() && !QDir().mkpath(m_impl->root)) {
        qWarning("Could not create the component folder %s. Component installation may fail "
                 "until the application folder is writable.",
                 qPrintable(m_impl->root));
    }

    for (ComponentKind kind : {ComponentKind::YtDlp, ComponentKind::Ffmpeg, ComponentKind::WebView2}) {
        Impl::Entry& item = m_impl->entry(kind);
        const QString installed = installedComponentVersion(m_impl->root, kind);
        item.phase = installed.isEmpty() ? ComponentInstallPhase::Missing : ComponentInstallPhase::Ready;
        item.message = describePhase(kind, item.phase);
    }
}

ComponentService::~ComponentService()
{
    shutdown();
}

QString ComponentService::root() const
{
    return m_impl->root;
}

ComponentState ComponentService::state(ComponentKind kind) const
{
    return m_impl->snapshot(kind);
}

bool ComponentService::isBusy(ComponentKind kind) const
{
    return m_impl->entry(kind).phase == ComponentInstallPhase::Resolving
        || m_impl->entry(kind).phase == ComponentInstallPhase::Downloading
        || m_impl->entry(kind).phase == ComponentInstallPhase::Extracting
        || m_impl->entry(kind).phase == ComponentInstallPhase::Installing;
}

QString ComponentService::installedVersion(ComponentKind kind) const
{
    return installedComponentVersion(m_impl->root, kind);
}

void ComponentService::install(ComponentKind kind)
{
    if (m_impl->shuttingDown || isBusy(kind)) {
        return;
    }
    const QString installed = installedComponentVersion(m_impl->root, kind);
    if (!installed.isEmpty()) {
        Impl::Entry& item = m_impl->entry(kind);
        item.phase = ComponentInstallPhase::Ready;
        item.message = QStringLiteral("%1 %2 is installed.")
                           .arg(componentDisplayName(kind), installed);
        m_impl->emitChanged(kind);
        m_impl->emitCompleted(kind, true, item.message);
        return;
    }
    m_impl->beginResolve(kind, false);
}

void ComponentService::checkForUpdates(ComponentKind kind)
{
    if (m_impl->shuttingDown || isBusy(kind)) {
        return;
    }
    m_impl->beginResolve(kind, true);
}

bool ComponentService::remove(ComponentKind kind, QString* error)
{
    if (isBusy(kind)) {
        if (error) {
            *error = QStringLiteral("Wait for the current %1 operation to finish or cancel it first.")
                         .arg(componentDisplayName(kind));
        }
        return false;
    }
    Impl::Entry& item = m_impl->entry(kind);
    ++item.generation;
    m_impl->abortNetwork(item);
    m_impl->clearTempFiles(item, true);
    item.cancelling = false;
    item.release = {};
    item.targetVersion.clear();

    QString removeError;
    if (!removeComponent(m_impl->root, kind, &removeError)) {
        item.phase = ComponentInstallPhase::Failed;
        item.message = removeError;
        m_impl->emitChanged(kind);
        if (error) {
            *error = removeError;
        }
        return false;
    }

    item.phase = ComponentInstallPhase::Missing;
    item.message = QStringLiteral("%1 was removed.").arg(componentDisplayName(kind));
    item.received = 0;
    item.total = -1;
    qInfo("%s", qPrintable(item.message));
    m_impl->emitChanged(kind);
    m_impl->emitCompleted(kind, true, item.message);
    if (error) {
        error->clear();
    }
    return true;
}

void ComponentService::cancel(ComponentKind kind)
{
    Impl::Entry& item = m_impl->entry(kind);
    if (!isBusy(kind)) {
        return;
    }
    if (!item.extractJobId.isEmpty()) {
        item.cancelling = true;
        m_impl->runner->cancel(item.extractJobId);
        return;
    }
    m_impl->resetAfterCancel(kind);
}

void ComponentService::shutdown()
{
    if (!m_impl || m_impl->shuttingDown) {
        return;
    }
    m_impl->shuttingDown = true;
    for (ComponentKind kind : {ComponentKind::YtDlp, ComponentKind::Ffmpeg, ComponentKind::WebView2}) {
        Impl::Entry& item = m_impl->entry(kind);
        ++item.generation;
        m_impl->abortNetwork(item);
        if (!item.extractJobId.isEmpty()) {
            m_impl->runner->cancel(item.extractJobId);
            item.extractJobId.clear();
        }
        m_impl->clearTempFiles(item, true);
    }
}
