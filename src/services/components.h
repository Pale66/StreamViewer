#pragma once

#include <QByteArray>
#include <QString>
#include <QStringList>
#include <QUrl>

#include <optional>

// Runtime components installed on demand under
// <application directory>\Third party\<component>\<version>.
enum class ComponentKind {
    YtDlp,
    Ffmpeg,
    WebView2,
};

QString componentId(ComponentKind kind);
QString componentDisplayName(ComponentKind kind);
QString componentExpectedExecutable(ComponentKind kind);

struct ComponentRelease
{
    ComponentKind kind = ComponentKind::YtDlp;
    QString version;
    QUrl downloadUrl;
    QString sha256;
    QString fileName;

    bool hasChecksum() const { return sha256.size() == 64; }
};

// Parse the latest upstream release documents. Return std::nullopt when the
// document no longer identifies a usable official asset.
std::optional<ComponentRelease> parseYtDlpLatestRelease(const QByteArray& json);
std::optional<ComponentRelease> parseFfmpegLatestRelease(const QByteArray& json);
std::optional<ComponentRelease> parseWebView2RuntimePage(const QByteArray& html);

// Compare dotted release versions. Falls back to a plain inequality check for
// non-numeric tags such as "latest".
int compareComponentVersions(const QString& first, const QString& second);
bool isNewerComponentVersion(const QString& candidate, const QString& installed);

// Component store layout helpers. All component kinds use the same layout:
//   <root>/<component>/<version>/<files>
//   <root>/<component>/current           (contains the active version)
// Returns <parentDirectory>/components. Kept generic for callers and tests that
// build a component store under an arbitrary root.
QString managedComponentsRoot(const QString& parentDirectory);
QString managedComponentDir(const QString& root, ComponentKind kind);
QString managedVersionDir(const QString& root, ComponentKind kind, const QString& version);
QString componentVersionDirectoryName(const QString& version);
QString componentCurrentMarker(const QString& root, ComponentKind kind);

// Returns the active version recorded by the current marker when the version
// folder and its required executable exist; otherwise an empty string.
QString installedComponentVersion(const QString& root, ComponentKind kind);
QString installedComponentExecutable(const QString& root, ComponentKind kind);
QString installedRuntimeFolder(const QString& root);

// Searches each directory for the component's expected executable
// (yt-dlp.exe or ffmpeg.exe), ignoring empty entries and surrounding quotes
// around PATH entries. Returns the executable path or an empty string when the
// component is WebView2 or the executable is not found.
QString componentExecutableInPaths(ComponentKind kind, const QStringList& searchPaths);

// Searches the PATH environment variable for the component's executable.
QString componentExecutableInPath(ComponentKind kind);

// Validates stagedDir, moves it atomically into the version store, and swaps
// the current marker. On failure the previously active version stays active.
bool activateComponent(const QString& root, ComponentKind kind, const QString& version,
                       const QString& stagedDir, QString* error = nullptr);

// Removes every managed version of one component. Callers enforce runtime
// usage rules before invoking this.
bool removeComponent(const QString& root, ComponentKind kind, QString* error = nullptr);

// SHA-256 of a file as lowercase hexadecimal, or an empty string on failure.
QString fileSha256Hex(const QString& path);
