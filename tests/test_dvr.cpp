#include "core/dvr/dvr_buffer.h"
#include "core/dvr/i_dvr_recorder.h"
#include "services/dvr_recorder.h"
#include "services/dvr_recorder_arguments.h"
#include "services/process_runner.h"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>

namespace {

void writeSegment(const QString& directory, const QString& fileName, int bytes = 16)
{
    QFile file(QDir(directory).filePath(fileName));
    QVERIFY(file.open(QIODevice::WriteOnly));
    file.write(QByteArray(bytes, 'x'));
    file.close();
}

QString readPlaylist(const DvrBuffer& buffer)
{
    QFile file(buffer.playlistPath());
    if (!file.open(QIODevice::ReadOnly)) {
        return QString();
    }
    QString text = QString::fromUtf8(file.readAll());
    text.replace(QStringLiteral("\r\n"), QStringLiteral("\n"));
    return text;
}

MediaInput makeInput(const QString& url, bool video, bool audio)
{
    MediaInput input;
    input.url = url;
    input.hasVideo = video;
    input.hasAudio = audio;
    return input;
}

int indexOfArgument(const QStringList& arguments, const QString& value)
{
    return arguments.indexOf(value);
}

} // namespace

class DvrTest : public QObject
{
    Q_OBJECT

private slots:
    void appendsSegmentsAndPublishesPlaylist();
    void trimsWholeSegmentsToTimeWindow();
    void pinnedPositionProtectsNeededSegments();
    void keepsNewestSegmentDuringTrimming();
    void removesOwnedFiles();
    void buildsRecorderArgumentsForSplitInputs();
    void buildsRecorderArgumentsForCombinedInput();
    void reportsStartupFailureFromRecorder();
};

void DvrTest::appendsSegmentsAndPublishesPlaylist()
{
    QTemporaryDir root;
    QVERIFY(root.isValid());
    const QString directory = root.filePath(QStringLiteral("session-1-1"));
    QVERIFY(QDir().mkpath(directory));

    DvrBuffer buffer(directory);
    QCOMPARE(buffer.playlistPath(), QDir(directory).filePath(QStringLiteral("playback.m3u8")));
    QVERIFY(buffer.isEmpty());

    writeSegment(directory, QStringLiteral("segment_000000.ts"));
    writeSegment(directory, QStringLiteral("segment_000001.ts"));
    buffer.appendSegment(0, 2.5, QStringLiteral("segment_000000.ts"), 1000);
    buffer.appendSegment(1, 3.0, QStringLiteral("segment_000001.ts"), 1500);

    // Duplicate sequence numbers are ignored.
    buffer.appendSegment(1, 3.0, QStringLiteral("segment_000001.ts"), 1500);

    QCOMPARE(buffer.segments().size(), 2);
    QCOMPARE(buffer.recordedEnd(), 5.5);
    QCOMPARE(buffer.retainedStart(), 0.0);
    QCOMPARE(buffer.totalBytes(), qint64(2500));
    QVERIFY(!buffer.inputEnded());

    QString playlist = readPlaylist(buffer);
    QVERIFY(playlist.startsWith(QStringLiteral("#EXTM3U\n")));
    QVERIFY(playlist.contains(QStringLiteral("#EXT-X-TARGETDURATION:3\n")));
    QVERIFY(playlist.contains(QStringLiteral("#EXT-X-MEDIA-SEQUENCE:0\n")));
    QVERIFY(playlist.contains(QStringLiteral("#EXTINF:2.500,\nsegment_000000.ts\n")));
    QVERIFY(playlist.contains(QStringLiteral("#EXTINF:3.000,\nsegment_000001.ts\n")));
    QVERIFY(!playlist.contains(QStringLiteral("#EXT-X-ENDLIST")));

    buffer.markInputEnded();
    playlist = readPlaylist(buffer);
    QVERIFY(playlist.contains(QStringLiteral("#EXT-X-ENDLIST\n")));
}

void DvrTest::trimsWholeSegmentsToTimeWindow()
{
    QTemporaryDir root;
    QVERIFY(root.isValid());
    const QString directory = root.filePath(QStringLiteral("session-2-1"));
    QVERIFY(QDir().mkpath(directory));

    DvrBuffer buffer(directory);
    for (int index = 0; index < 4; ++index) {
        const QString name = QStringLiteral("segment_%1.ts").arg(index, 6, 10, QLatin1Char('0'));
        writeSegment(directory, name);
        buffer.appendSegment(index, 2.0, name, 100);
    }
    QCOMPARE(buffer.recordedEnd(), 8.0);

    // A 5 second window at recorded end 8 allows removing segments ending <= 3.
    QCOMPARE(buffer.trimToWindow(5), 1);
    QCOMPARE(buffer.segments().size(), 3);
    QCOMPARE(buffer.retainedStart(), 2.0);
    QCOMPARE(buffer.totalBytes(), qint64(300));
    QVERIFY(!QFileInfo::exists(QDir(directory).filePath(QStringLiteral("segment_000000.ts"))));
    QVERIFY(QFileInfo::exists(QDir(directory).filePath(QStringLiteral("segment_000001.ts"))));
    const QString playlist = readPlaylist(buffer);
    QVERIFY(playlist.contains(QStringLiteral("#EXT-X-MEDIA-SEQUENCE:1\n")));
    QVERIFY(!playlist.contains(QStringLiteral("segment_000000.ts")));
    QVERIFY(playlist.contains(QStringLiteral("segment_000001.ts")));

    // Zero disables the time limit.
    QCOMPARE(buffer.trimToWindow(0), 0);
    QCOMPARE(buffer.segments().size(), 3);
}

void DvrTest::pinnedPositionProtectsNeededSegments()
{
    QTemporaryDir root;
    QVERIFY(root.isValid());
    const QString directory = root.filePath(QStringLiteral("session-3-1"));
    QVERIFY(QDir().mkpath(directory));

    DvrBuffer buffer(directory);
    for (int index = 0; index < 5; ++index) {
        const QString name = QStringLiteral("segment_%1.ts").arg(index, 6, 10, QLatin1Char('0'));
        writeSegment(directory, name);
        buffer.appendSegment(index, 2.0, name, 100);
    }
    QCOMPARE(buffer.recordedEnd(), 10.0);

    // Pinned at 3.0, inside segment 1 (2..4). Segment 0 may go; segment 1 stays.
    QVERIFY(buffer.setPinnedPosition(3.0));
    QVERIFY(buffer.hasPinnedPosition());
    const double allowed = buffer.removableUntil();
    QCOMPARE(allowed, 2.0);
    QCOMPARE(buffer.trimToWindow(2), 1);
    QCOMPARE(buffer.segments().size(), 4);
    QCOMPARE(buffer.segments().first().sequence, qint64(1));
    QVERIFY(QFileInfo::exists(QDir(directory).filePath(QStringLiteral("segment_000001.ts"))));
    QVERIFY(!QFileInfo::exists(QDir(directory).filePath(QStringLiteral("segment_000000.ts"))));

    // Near the live head, older segments outside the 4 second window are removed.
    QVERIFY(buffer.setPinnedPosition(9.0));
    QCOMPARE(buffer.trimToWindow(4), 2);
    QCOMPARE(buffer.segments().size(), 2);
    QCOMPARE(buffer.segments().first().sequence, qint64(3));
    QCOMPARE(buffer.retainedStart(), 6.0);

    // A paused position in the oldest segment blocks trimming beyond it.
    QVERIFY(buffer.setPinnedPosition(6.5));
    QCOMPARE(buffer.trimToWindow(1), 0);
    QCOMPARE(buffer.segments().first().sequence, qint64(3));

    buffer.clearPinnedPosition();
    QVERIFY(!buffer.hasPinnedPosition());
}

void DvrTest::keepsNewestSegmentDuringTrimming()
{
    QTemporaryDir root;
    QVERIFY(root.isValid());
    const QString directory = root.filePath(QStringLiteral("session-4-1"));
    QVERIFY(QDir().mkpath(directory));

    DvrBuffer buffer(directory);
    writeSegment(directory, QStringLiteral("segment_000000.ts"));
    writeSegment(directory, QStringLiteral("segment_000001.ts"));
    buffer.appendSegment(0, 2.0, QStringLiteral("segment_000000.ts"), 100);
    buffer.appendSegment(1, 2.0, QStringLiteral("segment_000001.ts"), 100);

    // Without a pinned position only completed segments before the newest one
    // are removable; the newest segment is always kept.
    QCOMPARE(buffer.removableUntil(), 2.0);
    QVERIFY(buffer.trimOldestBefore(buffer.removableUntil()));
    QCOMPARE(buffer.segments().size(), 1);
    QCOMPARE(buffer.segments().first().sequence, qint64(1));
    QVERIFY(!QFileInfo::exists(QDir(directory).filePath(QStringLiteral("segment_000000.ts"))));
    QVERIFY(!buffer.trimOldestBefore(buffer.removableUntil()));
    QCOMPARE(buffer.segments().size(), 1);
}

void DvrTest::removesOwnedFiles()
{
    QTemporaryDir root;
    QVERIFY(root.isValid());
    const QString directory = root.filePath(QStringLiteral("session-5-1"));
    QVERIFY(QDir().mkpath(directory));
    writeSegment(directory, QStringLiteral("segment_000000.ts"));
    {
        DvrBuffer buffer(directory);
        buffer.appendSegment(0, 2.0, QStringLiteral("segment_000000.ts"), 100);
        QVERIFY(QFileInfo::exists(buffer.playlistPath()));
    }
    QVERIFY(!QDir(directory).exists());
    QVERIFY(QDir(root.path()).exists());
}

void DvrTest::buildsRecorderArgumentsForSplitInputs()
{
    QTemporaryDir root;
    QVERIFY(root.isValid());
    const QString cookiesPath = root.filePath(QStringLiteral("cookies.txt"));
    {
        QFile cookies(cookiesPath);
        QVERIFY(cookies.open(QIODevice::WriteOnly | QIODevice::Text));
        cookies.write("# Netscape HTTP Cookie File\n");
        cookies.write(".twitch.tv\tTRUE\t/\tTRUE\t4102444800\tauth-token\tsecret\n");
        cookies.write(".expired.example\tTRUE\t/\tTRUE\t1\told\tvalue\n");
    }

    MediaInput video = makeInput(QStringLiteral("https://cdn.example/video.m3u8"), true, false);
    video.httpHeaders.insert(QStringLiteral("User-Agent"), QStringLiteral("StreamViewer/1.0"));
    video.httpHeaders.insert(QStringLiteral("Referer"), QStringLiteral("https://player.example/"));
    video.httpHeaders.insert(QStringLiteral("Origin"), QStringLiteral("https://player.example"));
    MediaInput audio = makeInput(QStringLiteral("https://cdn.example/audio.m3u8"), false, true);
    audio.httpHeaders.insert(QStringLiteral("User-Agent"), QStringLiteral("StreamViewer/1.0"));

    const QString directory = root.filePath(QStringLiteral("session-arguments"));
    const QStringList arguments = buildDvrRecorderArguments({video, audio}, directory, cookiesPath);

    QVERIFY(arguments.contains(QStringLiteral("-hide_banner")));
    QVERIFY(arguments.contains(QStringLiteral("-nostdin")));
    QCOMPARE(arguments.count(QStringLiteral("-user_agent")), 2);
    QCOMPARE(arguments.value(indexOfArgument(arguments, QStringLiteral("-user_agent")) + 1),
             QStringLiteral("StreamViewer/1.0"));

    const int headersIndex = indexOfArgument(arguments, QStringLiteral("-headers"));
    QVERIFY(headersIndex >= 0);
    const QString headers = arguments.value(headersIndex + 1);
    QVERIFY(headers.contains(QStringLiteral("Referer: https://player.example/\r\n")));
    QVERIFY(headers.contains(QStringLiteral("Origin: https://player.example\r\n")));
    QVERIFY(!headers.contains(QStringLiteral("User-Agent:")));

    const int cookiesIndex = indexOfArgument(arguments, QStringLiteral("-cookies"));
    QVERIFY(cookiesIndex >= 0);
    const QString cookies = arguments.value(cookiesIndex + 1);
    QVERIFY(cookies.contains(QStringLiteral("auth-token=secret")));
    QVERIFY(cookies.contains(QStringLiteral("Domain=.twitch.tv")));
    QVERIFY(!cookies.contains(QStringLiteral("old=value")));

    const QStringList expectedInputs {QStringLiteral("https://cdn.example/video.m3u8"),
                                      QStringLiteral("https://cdn.example/audio.m3u8")};
    QStringList actualInputs;
    for (int index = 0; index < arguments.size(); ++index) {
        if (arguments.at(index) == QStringLiteral("-i")) {
            actualInputs.append(arguments.value(index + 1));
        }
    }
    QCOMPARE(actualInputs, expectedInputs);

    const int mapIndex = indexOfArgument(arguments, QStringLiteral("-map"));
    QCOMPARE(arguments.value(mapIndex + 1), QStringLiteral("0:v:0?"));
    QCOMPARE(arguments.value(mapIndex + 3), QStringLiteral("1:a:0?"));
    QVERIFY(arguments.contains(QStringLiteral("copy")));
    QCOMPARE(arguments.value(indexOfArgument(arguments, QStringLiteral("-f")) + 1), QStringLiteral("hls"));
    QCOMPARE(arguments.value(indexOfArgument(arguments, QStringLiteral("-hls_time")) + 1), QStringLiteral("2"));
    QCOMPARE(arguments.value(indexOfArgument(arguments, QStringLiteral("-hls_list_size")) + 1),
             QStringLiteral("0"));
    QCOMPARE(arguments.value(indexOfArgument(arguments, QStringLiteral("-hls_flags")) + 1),
             QStringLiteral("independent_segments+temp_file"));
    QCOMPARE(arguments.value(indexOfArgument(arguments, QStringLiteral("-hls_segment_filename")) + 1),
             QDir(directory).filePath(QStringLiteral("segment_%06d.ts")));
    QCOMPARE(arguments.last(), QDir(directory).filePath(QStringLiteral("source.m3u8")));
}

void DvrTest::buildsRecorderArgumentsForCombinedInput()
{
    QTemporaryDir root;
    QVERIFY(root.isValid());
    const QString directory = root.filePath(QStringLiteral("session-combined"));
    MediaInput combined = makeInput(QStringLiteral("https://cdn.example/stream.ts"), true, true);
    const QStringList arguments = buildDvrRecorderArguments({combined}, directory);

    QCOMPARE(arguments.count(QStringLiteral("-map")), 2);
    const int mapIndex = indexOfArgument(arguments, QStringLiteral("-map"));
    QCOMPARE(arguments.value(mapIndex + 1), QStringLiteral("0:v:0?"));
    QCOMPARE(arguments.value(mapIndex + 3), QStringLiteral("0:a:0?"));
    QVERIFY(!arguments.contains(QStringLiteral("-cookies")));
    QCOMPARE(arguments.count(QStringLiteral("-i")), 1);
}

void DvrTest::reportsStartupFailureFromRecorder()
{
    QTemporaryDir root;
    QVERIFY(root.isValid());
    ProcessRunner runner;
    DvrRecorder recorder(runner, root.filePath(QStringLiteral("missing-ffmpeg.exe")));
    QSignalSpy failedSpy(&recorder, &IDvrRecorder::failed);
    QSignalSpy segmentSpy(&recorder, &IDvrRecorder::segmentReady);

    recorder.start(root.filePath(QStringLiteral("session-fail")),
                   {makeInput(QStringLiteral("https://cdn.example/stream.ts"), true, true)});

    QVERIFY(failedSpy.wait(5000));
    QCOMPARE(failedSpy.count(), 1);
    QCOMPARE(segmentSpy.count(), 0);
    QVERIFY(failedSpy.first().first().toString().contains(QStringLiteral("FFmpeg")));
    recorder.stop();
}

QTEST_GUILESS_MAIN(DvrTest)

#include "test_dvr.moc"
