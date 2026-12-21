#include "services/component_service.h"
#include "services/components.h"
#include "services/process_runner.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QNetworkAccessManager>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>
#include <QUuid>

namespace {

QByteArray validSha()
{
    return QByteArrayLiteral("4ecf269cf8d492df9a1e5c8b52658a2b531bb18cb7739045229707fa3d8c76b6");
}

QString makeStage(const QTemporaryDir& directory, const QStringList& relativeFiles)
{
    const QString stage = QDir(directory.path()).filePath(
        QStringLiteral("stage-%1").arg(QUuid::createUuid().toString(QUuid::WithoutBraces)));
    if (!QDir().mkpath(stage)) {
        return {};
    }
    for (const QString& relative : relativeFiles) {
        const QString path = QDir(stage).filePath(relative);
        if (!QDir().mkpath(QFileInfo(path).absolutePath())) {
            return {};
        }
        QFile file(path);
        if (!file.open(QIODevice::WriteOnly) || file.write("stub") <= 0) {
            return {};
        }
        file.close();
    }
    return stage;
}

} // namespace

class ComponentsTest : public QObject
{
    Q_OBJECT

private slots:
    void parsesYtDlpRelease();
    void rejectsMalformedYtDlpRelease();
    void parsesFfmpegRelease();
    void parsesWebView2RuntimePage();
    void comparesVersions();
    void sanitizesVersionDirectoryNames();
    void activatesReplacesAndRemovesComponents();
    void resolvesExecutablesInPath();
    void computesFileSha256();
    void componentServiceReportsAndRemoves();
};

void ComponentsTest::parsesYtDlpRelease()
{
    const QByteArray json = QByteArrayLiteral(R"({
        "tag_name": "2026.12.12",
        "assets": [
            {"name": "yt-dlp", "browser_download_url": "https://example.com/yt-dlp"},
            {"name": "yt-dlp.exe",
             "browser_download_url": "https://github.com/yt-dlp/yt-dlp/releases/download/2026.12.12/yt-dlp.exe",
             "digest": "sha256:4ECF269CF8D492DF9A1E5C8B52658A2B531BB18CB7739045229707FA3D8C76B6"}
        ]
    })");
    const std::optional<ComponentRelease> release = parseYtDlpLatestRelease(json);
    QVERIFY(release.has_value());
    QVERIFY(release->kind == ComponentKind::YtDlp);
    QCOMPARE(release->version, QStringLiteral("2026.12.12"));
    QCOMPARE(release->downloadUrl.toString(),
             QStringLiteral("https://github.com/yt-dlp/yt-dlp/releases/download/2026.12.12/yt-dlp.exe"));
    QCOMPARE(release->sha256, QString::fromLatin1(validSha().toLower()));
    QCOMPARE(release->fileName, QStringLiteral("yt-dlp.exe"));
    QVERIFY(release->hasChecksum());

    const QByteArray withoutDigest = QByteArrayLiteral(R"({
        "tag_name": "2026.12.12",
        "assets": [
            {"name": "yt-dlp.exe",
             "browser_download_url": "https://github.com/yt-dlp/yt-dlp/releases/download/2026.12.12/yt-dlp.exe"}
        ]
    })");
    const std::optional<ComponentRelease> unchecked = parseYtDlpLatestRelease(withoutDigest);
    QVERIFY(unchecked.has_value());
    QVERIFY(unchecked->sha256.isEmpty());
    QVERIFY(!unchecked->hasChecksum());
}

void ComponentsTest::rejectsMalformedYtDlpRelease()
{
    QVERIFY(!parseYtDlpLatestRelease(QByteArrayLiteral("not json")).has_value());
    QVERIFY(!parseYtDlpLatestRelease(QByteArrayLiteral(R"({"tag_name":"1","assets":[]})")).has_value());
    QVERIFY(!parseYtDlpLatestRelease(QByteArrayLiteral(R"({
        "tag_name": "1",
        "assets": [{"name": "yt-dlp.exe", "browser_download_url": "https://example.com/yt-dlp.exe",
                    "digest": "md5:deadbeef"}]
    })")).has_value());
    QVERIFY(!parseYtDlpLatestRelease(QByteArrayLiteral(R"({
        "tag_name": "1",
        "assets": [{"name": "yt-dlp.exe", "browser_download_url": "https://example.com/yt-dlp.exe",
                    "digest": "sha256:xyz"}]
    })")).has_value());

    const QByteArray missingScheme = QByteArrayLiteral(R"({
        "tag_name": "1",
        "assets": [{"name": "yt-dlp.exe", "browser_download_url": "ftp://example.com/yt-dlp.exe",
                    "digest": "sha256:4ecf269cf8d492df9a1e5c8b52658a2b531bb18cb7739045229707fa3d8c76b6"}]
    })");
    QVERIFY(!parseYtDlpLatestRelease(missingScheme).has_value());
}

void ComponentsTest::parsesFfmpegRelease()
{
    const QByteArray json = QByteArrayLiteral(R"({
        "tag_name": "latest",
        "assets": [
            {"name": "ffmpeg-master-latest-win64-gpl-shared.zip",
             "browser_download_url": "https://github.com/BtbN/FFmpeg-Builds/releases/download/latest/ffmpeg-master-latest-win64-gpl-shared.zip",
             "digest": "sha256:4ecf269cf8d492df9a1e5c8b52658a2b531bb18cb7739045229707fa3d8c76b6",
             "updated_at": "2026-12-20T13:58:30Z"},
            {"name": "ffmpeg-master-latest-win64-gpl.zip",
             "browser_download_url": "https://example.com/other.zip"}
        ]
    })");
    const std::optional<ComponentRelease> release = parseFfmpegLatestRelease(json);
    QVERIFY(release.has_value());
    QVERIFY(release->kind == ComponentKind::Ffmpeg);
    QCOMPARE(release->version, QStringLiteral("latest-20261220T135830Z"));
    QCOMPARE(release->fileName, QStringLiteral("ffmpeg-master-latest-win64-gpl-shared.zip"));
    QVERIFY(release->hasChecksum());
    QVERIFY(isNewerComponentVersion(release->version, QStringLiteral("latest-20261219T135830Z")));

    QVERIFY(!parseFfmpegLatestRelease(QByteArrayLiteral(R"({
        "tag_name": "latest",
        "assets": [{"name": "ffmpeg-master-latest-win64-gpl.zip",
                    "browser_download_url": "https://example.com/other.zip"}]
    })")).has_value());
}

void ComponentsTest::parsesWebView2RuntimePage()
{
    const QByteArray html = QByteArrayLiteral(R"HTML(
        <script>
        {"version":"158.0.4370.61","builds":[
          {"architecture":"x86","url":"https:\u002F\u002Fmsedge.sf.dl.delivery.mp.microsoft.com\u002Ffiles\u002F1\u002FMicrosoft.WebView2.FixedVersionRuntime.158.0.4370.61.x86.cab"},
          {"architecture":"x64","url":"https:\u002F\u002Fmsedge.sf.dl.delivery.mp.microsoft.com\u002Ffiles\u002F1\u002FMicrosoft.WebView2.FixedVersionRuntime.158.0.4370.61.x64.cab"}]}
        {"version":"159.0.4402.72","builds":[
          {"architecture":"x64","url":"https:\u002F\u002Fmsedge.sf.dl.delivery.mp.microsoft.com\u002Ffiles\u002F2\u002FMicrosoft.WebView2.FixedVersionRuntime.159.0.4402.72.x64.cab"}],
         "x64":"https:\u002F\u002Fmsedge.sf.dl.delivery.mp.microsoft.com\u002Ffiles\u002F3\u002FMicrosoft.WebView2.FixedVersionRuntime.159.0.4402.9.x64.cab"}
        </script>
    )HTML");

    const std::optional<ComponentRelease> release = parseWebView2RuntimePage(html);
    QVERIFY(release.has_value());
    QVERIFY(release->kind == ComponentKind::WebView2);
    QCOMPARE(release->version, QStringLiteral("159.0.4402.72"));
    QCOMPARE(release->downloadUrl.toString(),
             QStringLiteral("https://msedge.sf.dl.delivery.mp.microsoft.com/files/2/"
                            "Microsoft.WebView2.FixedVersionRuntime.159.0.4402.72.x64.cab"));
    QCOMPARE(release->fileName,
             QStringLiteral("Microsoft.WebView2.FixedVersionRuntime.159.0.4402.72.x64.cab"));
    QVERIFY(!release->hasChecksum());

    const QByteArray unescaped = QByteArrayLiteral(
        "<a href=\"https://example.com/Microsoft.WebView2.FixedVersionRuntime.159.0.4402.72.x64.cab\">");
    const std::optional<ComponentRelease> plain = parseWebView2RuntimePage(unescaped);
    QVERIFY(plain.has_value());
    QCOMPARE(plain->version, QStringLiteral("159.0.4402.72"));
    QVERIFY(plain->downloadUrl.toString().startsWith(QStringLiteral("https://example.com/")));

    QVERIFY(!parseWebView2RuntimePage(QByteArrayLiteral(
        "https://example.com/Microsoft.WebView2.FixedVersionRuntime.159.0.4402.72.arm64.cab")).has_value());
    QVERIFY(!parseWebView2RuntimePage(QByteArrayLiteral("no runtime links here")).has_value());
}

void ComponentsTest::comparesVersions()
{
    QVERIFY(compareComponentVersions(QStringLiteral("2026.12.12"), QStringLiteral("2026.12.2")) > 0);
    QVERIFY(compareComponentVersions(QStringLiteral("159.0.4402.72"), QStringLiteral("158.0.4370.61")) > 0);
    QCOMPARE(compareComponentVersions(QStringLiteral("2026.12"), QStringLiteral("2026.12.0")), 0);
    QCOMPARE(compareComponentVersions(QStringLiteral("latest"), QStringLiteral("latest")), 0);
    QVERIFY(compareComponentVersions(QStringLiteral("latest"), QStringLiteral("beta")) > 0);

    QVERIFY(isNewerComponentVersion(QStringLiteral("2026.12.12"), QStringLiteral("2026.11.30")));
    QVERIFY(!isNewerComponentVersion(QStringLiteral("2026.12.12"), QStringLiteral("2026.12.12")));
    QVERIFY(isNewerComponentVersion(QStringLiteral("2026.12.12"), QString()));
    QVERIFY(!isNewerComponentVersion(QString(), QStringLiteral("2026.12.12")));
}

void ComponentsTest::sanitizesVersionDirectoryNames()
{
    QCOMPARE(componentVersionDirectoryName(QStringLiteral("159.0.4402.72")),
             QStringLiteral("159.0.4402.72"));
    QCOMPARE(componentVersionDirectoryName(QStringLiteral("a/b:c")), QStringLiteral("a_b_c"));
    QCOMPARE(componentVersionDirectoryName(QStringLiteral("   ")), QStringLiteral("unknown"));
    QCOMPARE(componentVersionDirectoryName(QStringLiteral("..")), QStringLiteral("unknown"));
    QCOMPARE(componentVersionDirectoryName(QStringLiteral("1.. ")), QStringLiteral("1"));
}

void ComponentsTest::activatesReplacesAndRemovesComponents()
{
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    const QString root = managedComponentsRoot(directory.filePath(QStringLiteral("components")));

    QVERIFY(installedComponentVersion(root, ComponentKind::YtDlp).isEmpty());
    QVERIFY(installedComponentExecutable(root, ComponentKind::YtDlp).isEmpty());

    const QString firstStage = makeStage(directory, {QStringLiteral("yt-dlp.exe")});
    QVERIFY(!firstStage.isEmpty());
    QString error = QStringLiteral("stale");
    QVERIFY2(activateComponent(root, ComponentKind::YtDlp, QStringLiteral("2026.12.12"),
                               firstStage, &error),
             qPrintable(error));
    QVERIFY(error.isEmpty());
    QCOMPARE(installedComponentVersion(root, ComponentKind::YtDlp), QStringLiteral("2026.12.12"));
    QCOMPARE(installedComponentExecutable(root, ComponentKind::YtDlp),
             QDir(managedVersionDir(root, ComponentKind::YtDlp, QStringLiteral("2026.12.12")))
                 .filePath(QStringLiteral("yt-dlp.exe")));
    QVERIFY(QFileInfo::exists(componentCurrentMarker(root, ComponentKind::YtDlp)));
    QVERIFY(!QFileInfo::exists(firstStage));

    const QString secondStage = makeStage(directory, {QStringLiteral("yt-dlp.exe")});
    QVERIFY(!secondStage.isEmpty());
    QVERIFY2(activateComponent(root, ComponentKind::YtDlp, QStringLiteral("2026.12.19"),
                               secondStage, &error),
             qPrintable(error));
    QCOMPARE(installedComponentVersion(root, ComponentKind::YtDlp), QStringLiteral("2026.12.19"));
    QVERIFY(QFileInfo::exists(
        managedVersionDir(root, ComponentKind::YtDlp, QStringLiteral("2026.12.12"))
        + QStringLiteral("/yt-dlp.exe")));

    const QString invalidStage = makeStage(directory, {QStringLiteral("readme.txt")});
    QVERIFY(!invalidStage.isEmpty());
    error.clear();
    QVERIFY(!activateComponent(root, ComponentKind::YtDlp, QStringLiteral("2027.01.01"),
                               invalidStage, &error));
    QVERIFY(!error.isEmpty());
    QCOMPARE(installedComponentVersion(root, ComponentKind::YtDlp), QStringLiteral("2026.12.19"));

    const QString webViewStage = makeStage(directory, {QStringLiteral("msedgewebview2.exe")});
    QVERIFY(!webViewStage.isEmpty());
    QVERIFY2(activateComponent(root, ComponentKind::WebView2, QStringLiteral("159.0.4402.72"),
                               webViewStage, &error),
             qPrintable(error));
    QCOMPARE(installedRuntimeFolder(root),
             managedVersionDir(root, ComponentKind::WebView2, QStringLiteral("159.0.4402.72")));

    QVERIFY2(removeComponent(root, ComponentKind::YtDlp, &error), qPrintable(error));
    QVERIFY(error.isEmpty());
    QVERIFY(installedComponentVersion(root, ComponentKind::YtDlp).isEmpty());
    QVERIFY(!QFileInfo::exists(managedComponentDir(root, ComponentKind::YtDlp)));
    QVERIFY(removeComponent(root, ComponentKind::YtDlp, &error));
    QVERIFY(error.isEmpty());
    QVERIFY(!installedComponentVersion(root, ComponentKind::WebView2).isEmpty());
}

void ComponentsTest::resolvesExecutablesInPath()
{
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    const QString firstDir = directory.filePath(QStringLiteral("first"));
    const QString secondDir = directory.filePath(QStringLiteral("second"));
    QVERIFY(QDir().mkpath(firstDir));
    QVERIFY(QDir().mkpath(secondDir));

    const auto writeStub = [](const QString& dir, const QString& name) {
        QFile file(QDir(dir).filePath(name));
        return file.open(QIODevice::WriteOnly) && file.write("stub") > 0;
    };
    QVERIFY(writeStub(secondDir, QStringLiteral("yt-dlp.exe")));
    QVERIFY(writeStub(secondDir, QStringLiteral("ffmpeg.exe")));

    const QString expectedYtdlp
        = QDir::cleanPath(QFileInfo(QDir(secondDir).filePath(QStringLiteral("yt-dlp.exe")))
                              .absoluteFilePath());
    const QString expectedFfmpeg
        = QDir::cleanPath(QFileInfo(QDir(secondDir).filePath(QStringLiteral("ffmpeg.exe")))
                              .absoluteFilePath());
    const QStringList searchPaths = {QStringLiteral(" "), firstDir, secondDir};
    QCOMPARE(componentExecutableInPaths(ComponentKind::YtDlp, searchPaths), expectedYtdlp);
    QCOMPARE(componentExecutableInPaths(ComponentKind::Ffmpeg, searchPaths), expectedFfmpeg);

    // PATH directories are commonly wrapped in quotes on Windows.
    QCOMPARE(componentExecutableInPaths(ComponentKind::YtDlp,
                                        {QStringLiteral("\"%1\"").arg(firstDir), secondDir}),
             expectedYtdlp);

    // WebView2 is never resolved from PATH and missing tools stay empty.
    QVERIFY(componentExecutableInPaths(ComponentKind::WebView2, {secondDir}).isEmpty());
    QVERIFY(componentExecutableInPaths(ComponentKind::YtDlp, {firstDir}).isEmpty());
}

void ComponentsTest::computesFileSha256()
{
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    const QString path = directory.filePath(QStringLiteral("sample.bin"));
    QFile file(path);
    QVERIFY(file.open(QIODevice::WriteOnly));
    QCOMPARE(file.write("abc"), qint64(3));
    file.close();
    QCOMPARE(fileSha256Hex(path),
             QStringLiteral("ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad"));
    QVERIFY(fileSha256Hex(directory.filePath(QStringLiteral("missing.bin"))).isEmpty());
}

void ComponentsTest::componentServiceReportsAndRemoves()
{
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    const QString root = managedComponentsRoot(directory.filePath(QStringLiteral("components")));

    const QString stage = makeStage(directory, {QStringLiteral("yt-dlp.exe")});
    QVERIFY(!stage.isEmpty());
    QString error;
    QVERIFY2(activateComponent(root, ComponentKind::YtDlp, QStringLiteral("2026.12.12"),
                               stage, &error),
             qPrintable(error));

    QNetworkAccessManager network;
    ProcessRunner runner;
    ComponentService service(root, network, runner);
    QVERIFY2(QDir(root).exists(), qPrintable(root));
    QVERIFY2(QDir(service.root()).exists(), qPrintable(service.root()));

    const ComponentState initial = service.state(ComponentKind::YtDlp);
    QVERIFY(initial.installed());
    QVERIFY(!initial.busy());
    QCOMPARE(initial.installedVersion, QStringLiteral("2026.12.12"));
    QVERIFY(service.state(ComponentKind::Ffmpeg).phase == ComponentInstallPhase::Missing);
    QVERIFY(service.state(ComponentKind::WebView2).phase == ComponentInstallPhase::Missing);

    int completedCount = 0;
    bool lastSuccess = false;
    QString lastMessage;
    QObject::connect(&service, &ComponentService::completed, this,
                     [&](ComponentKind kind, bool success, const QString& message) {
                         if (kind == ComponentKind::YtDlp) {
                             ++completedCount;
                             lastSuccess = success;
                             lastMessage = message;
                         }
                     });
    service.install(ComponentKind::YtDlp);
    QCOMPARE(completedCount, 1);
    QVERIFY(lastSuccess);
    QVERIFY(!lastMessage.isEmpty());

    QVERIFY2(service.remove(ComponentKind::YtDlp, &error), qPrintable(error));
    QVERIFY(error.isEmpty());
    QVERIFY(service.installedVersion(ComponentKind::YtDlp).isEmpty());
    QVERIFY(service.state(ComponentKind::YtDlp).phase == ComponentInstallPhase::Missing);
    QVERIFY(!QFileInfo::exists(managedComponentDir(root, ComponentKind::YtDlp)));

    service.cancel(ComponentKind::YtDlp);
    QVERIFY(!service.state(ComponentKind::YtDlp).busy());
    service.shutdown();
}

QTEST_GUILESS_MAIN(ComponentsTest)

#include "test_components.moc"
