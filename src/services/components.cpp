#include "services/components.h"

#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonValue>
#include <QRegularExpression>
#include <QSaveFile>

#include <algorithm>

namespace {

constexpr int kSha256HexLength = 64;

bool isHexString(const QString& value)
{
    if (value.size() != kSha256HexLength) {
        return false;
    }
    for (const QChar character : value) {
        const ushort code = character.unicode();
        const bool digit = code >= '0' && code <= '9';
        const bool lower = code >= 'a' && code <= 'f';
        const bool upper = code >= 'A' && code <= 'F';
        if (!digit && !lower && !upper) {
            return false;
        }
    }
    return true;
}

QString cleanSha256(const QJsonValue& value)
{
    if (!value.isString()) {
        return {};
    }
    return value.toString().trimmed().toLower();
}

QString digestSha256(const QJsonObject& asset, bool* malformed)
{
    *malformed = false;
    const QJsonValue digestValue = asset.value(QStringLiteral("digest"));
    if (digestValue.isUndefined() || digestValue.isNull()) {
        return {};
    }
    if (!digestValue.isString()) {
        *malformed = true;
        return {};
    }
    const QString digest = digestValue.toString().trimmed();
    if (digest.isEmpty()) {
        return {};
    }
    if (!digest.startsWith(QStringLiteral("sha256:"), Qt::CaseInsensitive)) {
        *malformed = true;
        return {};
    }
    const QString sha = digest.mid(7).trimmed().toLower();
    if (!isHexString(sha)) {
        *malformed = true;
        return {};
    }
    return sha;
}

std::optional<ComponentRelease> findGithubAssetRelease(const QByteArray& json, ComponentKind kind,
                                                       const QString& assetName)
{
    QJsonParseError parseError;
    const QJsonDocument document = QJsonDocument::fromJson(json, &parseError);
    if (parseError.error != QJsonParseError::NoError || !document.isObject()) {
        return std::nullopt;
    }
    const QJsonObject root = document.object();
    QString version = root.value(QStringLiteral("tag_name")).toString().trimmed();
    if (version.isEmpty()) {
        version = root.value(QStringLiteral("name")).toString().trimmed();
    }
    if (version.isEmpty()) {
        return std::nullopt;
    }

    const QJsonArray assets = root.value(QStringLiteral("assets")).toArray();
    for (const QJsonValue& value : assets) {
        if (!value.isObject()) {
            continue;
        }
        const QJsonObject asset = value.toObject();
        if (asset.value(QStringLiteral("name")).toString() != assetName) {
            continue;
        }
        const QUrl url(asset.value(QStringLiteral("browser_download_url")).toString().trimmed());
        if (!url.isValid() || url.isEmpty()) {
            continue;
        }
        const QString scheme = url.scheme().toLower();
        if (scheme != QStringLiteral("https") && scheme != QStringLiteral("http")) {
            continue;
        }

        bool malformedDigest = false;
        const QString sha = digestSha256(asset, &malformedDigest);
        if (malformedDigest) {
            return std::nullopt;
        }

        // Mutable tags such as BtbN FFmpeg's "latest" release reuse the same
        // version string while the asset is rebuilt. Fold the asset timestamp
        // into the version so manual update checks can see a newer build.
        if (version.compare(QStringLiteral("latest"), Qt::CaseInsensitive) == 0) {
            const QDateTime updatedAt = QDateTime::fromString(
                asset.value(QStringLiteral("updated_at")).toString().trimmed(), Qt::ISODate);
            if (updatedAt.isValid()) {
                version = QStringLiteral("latest-%1").arg(
                    updatedAt.toUTC().toString(QStringLiteral("yyyyMMdd'T'HHmmss'Z'")));
            }
        }

        ComponentRelease release;
        release.kind = kind;
        release.version = version;
        release.downloadUrl = url;
        release.sha256 = sha;
        release.fileName = assetName;
        return release;
    }
    return std::nullopt;
}

QString unescapeDocumentText(const QByteArray& bytes)
{
    QString text = QString::fromUtf8(bytes);
    text.replace(QStringLiteral("\\/"), QStringLiteral("/"));
    text.replace(QStringLiteral("\\u002f"), QStringLiteral("/"), Qt::CaseInsensitive);
    text.replace(QStringLiteral("\\u0026"), QStringLiteral("&"), Qt::CaseInsensitive);
    text.replace(QStringLiteral("\\u003d"), QStringLiteral("="), Qt::CaseInsensitive);
    text.replace(QStringLiteral("\\u003a"), QStringLiteral(":"), Qt::CaseInsensitive);
    text.replace(QStringLiteral("&amp;"), QStringLiteral("&"), Qt::CaseInsensitive);
    return text;
}

QList<int> numericVersionParts(const QString& version)
{
    QList<int> parts;
    const QStringList fields = version.split(QLatin1Char('.'), Qt::SkipEmptyParts);
    for (const QString& field : fields) {
        bool ok = false;
        const int value = field.toInt(&ok);
        if (!ok) {
            return {};
        }
        parts.append(value);
    }
    return parts;
}

} // namespace

QString componentId(ComponentKind kind)
{
    switch (kind) {
    case ComponentKind::YtDlp:
        return QStringLiteral("yt-dlp");
    case ComponentKind::Ffmpeg:
        return QStringLiteral("ffmpeg");
    case ComponentKind::WebView2:
        return QStringLiteral("webview2");
    }
    return QString();
}

QString componentDisplayName(ComponentKind kind)
{
    switch (kind) {
    case ComponentKind::YtDlp:
        return QStringLiteral("yt-dlp");
    case ComponentKind::Ffmpeg:
        return QStringLiteral("FFmpeg");
    case ComponentKind::WebView2:
        return QStringLiteral("WebView2 runtime");
    }
    return QString();
}

QString componentExpectedExecutable(ComponentKind kind)
{
    switch (kind) {
    case ComponentKind::YtDlp:
        return QStringLiteral("yt-dlp.exe");
    case ComponentKind::Ffmpeg:
        return QStringLiteral("ffmpeg.exe");
    case ComponentKind::WebView2:
        return QStringLiteral("msedgewebview2.exe");
    }
    return QString();
}

std::optional<ComponentRelease> parseYtDlpLatestRelease(const QByteArray& json)
{
    return findGithubAssetRelease(json, ComponentKind::YtDlp, QStringLiteral("yt-dlp.exe"));
}

std::optional<ComponentRelease> parseFfmpegLatestRelease(const QByteArray& json)
{
    return findGithubAssetRelease(json, ComponentKind::Ffmpeg,
                                  QStringLiteral("ffmpeg-master-latest-win64-gpl-shared.zip"));
}

std::optional<ComponentRelease> parseWebView2RuntimePage(const QByteArray& html)
{
    const QString text = unescapeDocumentText(html);
    static const QRegularExpression pattern(
        QStringLiteral("(https?://[^\\s\"'<>\\\\]*Microsoft\\.WebView2\\.FixedVersionRuntime\\."
                       "([0-9]+(?:\\.[0-9]+)+)\\.x64\\.cab)"),
        QRegularExpression::CaseInsensitiveOption);

    QString bestUrl;
    QString bestVersion;
    QList<int> bestParts;
    QRegularExpressionMatchIterator iterator = pattern.globalMatch(text);
    while (iterator.hasNext()) {
        const QRegularExpressionMatch match = iterator.next();
        QString urlText = match.captured(1).trimmed();
        while (urlText.endsWith(QLatin1Char('.')) || urlText.endsWith(QLatin1Char(','))
               || urlText.endsWith(QLatin1Char(')'))) {
            urlText.chop(1);
        }
        const QUrl url(urlText);
        if (!url.isValid() || url.isEmpty() || url.scheme().compare(QStringLiteral("https"), Qt::CaseInsensitive) != 0) {
            continue;
        }
        const QString version = match.captured(2);
        const QList<int> parts = numericVersionParts(version);
        if (parts.isEmpty()) {
            continue;
        }
        if (bestVersion.isEmpty() || parts > bestParts) {
            bestVersion = version;
            bestParts = parts;
            bestUrl = url.toString();
        }
    }
    if (bestVersion.isEmpty()) {
        return std::nullopt;
    }

    ComponentRelease release;
    release.kind = ComponentKind::WebView2;
    release.version = bestVersion;
    release.downloadUrl = QUrl(bestUrl);
    release.fileName = QFileInfo(release.downloadUrl.path()).fileName();
    if (release.fileName.isEmpty()) {
        release.fileName = QStringLiteral("Microsoft.WebView2.FixedVersionRuntime.%1.x64.cab").arg(bestVersion);
    }
    return release;
}

int compareComponentVersions(const QString& first, const QString& second)
{
    const QList<int> firstParts = numericVersionParts(first);
    const QList<int> secondParts = numericVersionParts(second);
    if (!firstParts.isEmpty() && !secondParts.isEmpty()) {
        const int count = qMax(firstParts.size(), secondParts.size());
        for (int index = 0; index < count; ++index) {
            const int left = index < firstParts.size() ? firstParts.at(index) : 0;
            const int right = index < secondParts.size() ? secondParts.at(index) : 0;
            if (left < right) {
                return -1;
            }
            if (left > right) {
                return 1;
            }
        }
        return 0;
    }
    const int compared = QString::compare(first, second, Qt::CaseInsensitive);
    return compared < 0 ? -1 : (compared > 0 ? 1 : 0);
}

bool isNewerComponentVersion(const QString& candidate, const QString& installed)
{
    if (installed.trimmed().isEmpty()) {
        return !candidate.trimmed().isEmpty();
    }
    return compareComponentVersions(candidate.trimmed(), installed.trimmed()) > 0;
}

QString managedComponentsRoot(const QString& parentDirectory)
{
    return QDir(parentDirectory).filePath(QStringLiteral("components"));
}

QString managedComponentDir(const QString& root, ComponentKind kind)
{
    return QDir(root).filePath(componentId(kind));
}

QString componentVersionDirectoryName(const QString& version)
{
    QString cleaned = version.trimmed();
    for (QChar& character : cleaned) {
        const ushort code = character.unicode();
        const bool safe = (code >= '0' && code <= '9') || (code >= 'a' && code <= 'z')
            || (code >= 'A' && code <= 'Z') || character == QLatin1Char('.')
            || character == QLatin1Char('-') || character == QLatin1Char('_');
        if (!safe) {
            character = QLatin1Char('_');
        }
    }
    while (cleaned.endsWith(QLatin1Char('.')) || cleaned.endsWith(QLatin1Char(' '))) {
        cleaned.chop(1);
    }
    if (cleaned.isEmpty() || cleaned == QStringLiteral(".") || cleaned == QStringLiteral("..")) {
        return QStringLiteral("unknown");
    }
    return cleaned;
}

QString managedVersionDir(const QString& root, ComponentKind kind, const QString& version)
{
    return QDir(managedComponentDir(root, kind)).filePath(componentVersionDirectoryName(version));
}

QString componentCurrentMarker(const QString& root, ComponentKind kind)
{
    return QDir(managedComponentDir(root, kind)).filePath(QStringLiteral("current"));
}

QString installedComponentVersion(const QString& root, ComponentKind kind)
{
    if (root.trimmed().isEmpty()) {
        return {};
    }
    QFile marker(componentCurrentMarker(root, kind));
    if (!marker.open(QIODevice::ReadOnly | QIODevice::Text)) {
        return {};
    }
    const QString version = QString::fromUtf8(marker.readAll()).trimmed();
    if (version.isEmpty()) {
        return {};
    }
    const QString directory = managedVersionDir(root, kind, version);
    const QString executable = QDir(directory).filePath(componentExpectedExecutable(kind));
    if (!QFileInfo(executable).isFile()) {
        return {};
    }
    return version;
}

QString installedComponentExecutable(const QString& root, ComponentKind kind)
{
    const QString version = installedComponentVersion(root, kind);
    if (version.isEmpty()) {
        return {};
    }
    return QDir(managedVersionDir(root, kind, version)).filePath(componentExpectedExecutable(kind));
}

QString installedRuntimeFolder(const QString& root)
{
    const QString version = installedComponentVersion(root, ComponentKind::WebView2);
    if (version.isEmpty()) {
        return {};
    }
    return managedVersionDir(root, ComponentKind::WebView2, version);
}

QString componentExecutableInPaths(ComponentKind kind, const QStringList& searchPaths)
{
    if (kind == ComponentKind::WebView2) {
        return {};
    }
    const QString executableName = componentExpectedExecutable(kind);
    for (const QString& rawDirectory : searchPaths) {
        QString directory = rawDirectory.trimmed();
        if (directory.size() >= 2 && directory.startsWith(QLatin1Char('"'))
            && directory.endsWith(QLatin1Char('"'))) {
            directory = directory.mid(1, directory.size() - 2).trimmed();
        }
        if (directory.isEmpty()) {
            continue;
        }
        const QString candidate = QDir(directory).filePath(executableName);
        const QFileInfo info(candidate);
        if (info.isFile()) {
            return QDir::cleanPath(info.absoluteFilePath());
        }
    }
    return {};
}

QString componentExecutableInPath(ComponentKind kind)
{
    const QString path = qEnvironmentVariable("PATH");
    return componentExecutableInPaths(kind, path.split(QDir::listSeparator(), Qt::SkipEmptyParts));
}

bool activateComponent(const QString& root, ComponentKind kind, const QString& version,
                       const QString& stagedDir, QString* error)
{
    auto fail = [error](const QString& message) {
        if (error) {
            *error = message;
        }
        return false;
    };

    const QString trimmedVersion = version.trimmed();
    if (trimmedVersion.isEmpty()) {
        return fail(QStringLiteral("The component version is empty."));
    }
    const QString expectedExecutable = componentExpectedExecutable(kind);
    const QFileInfo stagedExecutable(QDir(stagedDir).filePath(expectedExecutable));
    if (stagedDir.trimmed().isEmpty() || !stagedExecutable.isFile()) {
        return fail(QStringLiteral("The staged %1 component does not contain %2.")
                        .arg(componentDisplayName(kind), expectedExecutable));
    }

    const QString componentDir = managedComponentDir(root, kind);
    if (!QDir().mkpath(componentDir)) {
        return fail(QStringLiteral("Could not create the component directory: %1").arg(componentDir));
    }

    const QString destination = managedVersionDir(root, kind, trimmedVersion);
    const QString backup = destination + QStringLiteral(".previous-") + QString::number(QDateTime::currentMSecsSinceEpoch());
    const bool hadDestination = QFileInfo::exists(destination);
    if (hadDestination && !QDir().rename(destination, backup)) {
        return fail(QStringLiteral("Could not set aside the existing %1 version.").arg(componentDisplayName(kind)));
    }
    auto restoreBackup = [&]() {
        if (QFileInfo::exists(destination)) {
            QDir(destination).removeRecursively();
        }
        if (hadDestination && QFileInfo::exists(backup)) {
            QDir().rename(backup, destination);
        }
    };

    if (!QDir().rename(stagedDir, destination)) {
        restoreBackup();
        return fail(QStringLiteral("Could not move the staged %1 version into the component store.")
                        .arg(componentDisplayName(kind)));
    }

    // Write the marker atomically; a crash before commit keeps the old one.
    QSaveFile marker(componentCurrentMarker(root, kind));
    const QByteArray payload = trimmedVersion.toUtf8() + '\n';
    if (!marker.open(QIODevice::WriteOnly | QIODevice::Text)
        || marker.write(payload) != payload.size() || !marker.commit()) {
        marker.cancelWriting();
        if (QDir().rename(destination, stagedDir)) {
            restoreBackup();
        } else {
            QDir(destination).removeRecursively();
            restoreBackup();
        }
        return fail(QStringLiteral("Could not activate the %1 component.").arg(componentDisplayName(kind)));
    }

    if (hadDestination) {
        QDir(backup).removeRecursively();
    }
    if (error) {
        error->clear();
    }
    return true;
}

bool removeComponent(const QString& root, ComponentKind kind, QString* error)
{
    const QString directory = managedComponentDir(root, kind);
    if (!QFileInfo::exists(directory)) {
        if (error) {
            error->clear();
        }
        return true;
    }
    if (!QDir(directory).removeRecursively()) {
        if (error) {
            *error = QStringLiteral("Could not remove %1 from %2. Close any program using it and try again.")
                         .arg(componentDisplayName(kind), directory);
        }
        return false;
    }
    if (error) {
        error->clear();
    }
    return true;
}

QString fileSha256Hex(const QString& path)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        return {};
    }
    QCryptographicHash hash(QCryptographicHash::Sha256);
    if (!hash.addData(&file)) {
        return {};
    }
    return QString::fromLatin1(hash.result().toHex());
}
