#include "core/player/stream_info.h"

#include <QDateTime>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTest>
#include <QTimeZone>

namespace {

QJsonObject format(int height, double fps, qint64 tbr, const QString& url = QStringLiteral("https://example/stream"),
                   const QString& vcodec = QStringLiteral("h264"), const QString& protocol = QStringLiteral("https"))
{
    QJsonObject object;
    object.insert(QStringLiteral("height"), height);
    object.insert(QStringLiteral("fps"), fps);
    object.insert(QStringLiteral("tbr"), static_cast<double>(tbr));
    object.insert(QStringLiteral("url"), url);
    object.insert(QStringLiteral("vcodec"), vcodec);
    object.insert(QStringLiteral("protocol"), protocol);
    return object;
}

} // namespace

class QualityTest : public QObject
{
    Q_OBJECT

private slots:
    void groupsFormatsByResolutionAndFrameRate();
    void skipsUnusableFormats();
    void findQualityMatchesCaseInsensitively();
    void mapsQualityToSelector();
    void mapsQualityIdToSelector();
    void pagePlaybackUsesResolvedVideoPage();
    void liveStartUsesReleaseTimestamp();
    void liveStartFallsBackToTimestamp();
    void liveStartIgnoresUnavailableStart();
    void stalenessUsesExtractionTime();
    void capturesSelectedFormatsForRecording();
};

void QualityTest::groupsFormatsByResolutionAndFrameRate()
{
    QJsonArray formats;
    formats.append(format(1080, 60.0, 6000));
    formats.append(format(1080, 60.0, 8000, QStringLiteral("https://example/high")));
    formats.append(format(1080, 30.0, 4000));
    formats.append(format(720, 30.0, 2500));
    formats.append(format(480, 29.97, 1200));

    const QList<QualityOption> qualities = buildQualityOptions(formats);
    QCOMPARE(qualities.size(), 5);

    QVERIFY(qualities.first().best);
    QCOMPARE(qualities.first().id, QStringLiteral("best"));
    QCOMPARE(qualities.first().label, QStringLiteral("Best"));

    QCOMPARE(qualities.at(1).id, QStringLiteral("1080p60"));
    QCOMPARE(qualities.at(1).height, 1080);
    QCOMPARE(qualities.at(1).fps, 60);
    QCOMPARE(qualities.at(1).bitrate, qint64(8000));

    QCOMPARE(qualities.at(2).id, QStringLiteral("1080p"));
    QCOMPARE(qualities.at(3).id, QStringLiteral("720p"));
    QCOMPARE(qualities.at(4).id, QStringLiteral("480p"));
}

void QualityTest::skipsUnusableFormats()
{
    QJsonArray formats;
    formats.append(format(1080, 30.0, 4000, QStringLiteral("https://example/video")));
    formats.append(format(1080, 30.0, 9000, QString(), QStringLiteral("h264")));
    formats.append(format(1080, 30.0, 9000, QStringLiteral("https://example/audio"), QStringLiteral("none")));
    formats.append(format(0, 30.0, 9000));
    formats.append(format(720, 30.0, 2000, QStringLiteral("https://example/mhtml"), QStringLiteral("h264"),
                          QStringLiteral("mhtml")));
    formats.append(format(720, 30.0, 2000, QStringLiteral("https://example/none"), QStringLiteral("h264"),
                          QStringLiteral("none")));

    const QList<QualityOption> qualities = buildQualityOptions(formats);
    QCOMPARE(qualities.size(), 2);
    QCOMPARE(qualities.at(1).id, QStringLiteral("1080p"));
}

void QualityTest::findQualityMatchesCaseInsensitively()
{
    QList<QualityOption> qualities;
    QualityOption best;
    best.id = QStringLiteral("best");
    best.best = true;
    QualityOption high;
    high.id = QStringLiteral("1080p60");
    high.height = 1080;
    high.fps = 60;
    qualities << best << high;

    QVERIFY(findQuality(qualities, QStringLiteral("BEST")) != nullptr);
    QVERIFY(findQuality(qualities, QStringLiteral("1080P60")) != nullptr);
    QCOMPARE(findQuality(qualities, QStringLiteral("1080P60"))->height, 1080);
    QVERIFY(findQuality(qualities, QStringLiteral("720p")) == nullptr);
}

void QualityTest::mapsQualityToSelector()
{
    QualityOption best;
    best.best = true;
    QCOMPARE(formatSelector(best), QStringLiteral("bv*+ba/b"));

    QualityOption high;
    high.id = QStringLiteral("1080p60");
    high.height = 1080;
    high.fps = 60;
    const QString highSelector = formatSelector(high);
    QVERIFY(highSelector.contains(QStringLiteral("height=1080")));
    QVERIFY(highSelector.contains(QStringLiteral("fps>=45")));

    QualityOption low;
    low.id = QStringLiteral("720p");
    low.height = 720;
    low.fps = 30;
    const QString lowSelector = formatSelector(low);
    QVERIFY(lowSelector.contains(QStringLiteral("height=720")));
    QVERIFY(lowSelector.contains(QStringLiteral("fps<45")));

    const QList<QualityOption> qualities {best, high};
    QCOMPARE(formatSelectorForId(qualities, QStringLiteral("best")), formatSelector(best));
    QCOMPARE(formatSelectorForId(qualities, QStringLiteral("1080p60")), formatSelector(high));
    QCOMPARE(formatSelectorForId(qualities, QStringLiteral("720p")), formatSelector(best));
}

void QualityTest::mapsQualityIdToSelector()
{
    const QString bestSelector = QStringLiteral("bv*+ba/b");
    QCOMPARE(formatSelectorForQualityId(QStringLiteral("best")), bestSelector);
    QCOMPARE(formatSelectorForQualityId(QString()), bestSelector);
    QCOMPARE(formatSelectorForQualityId(QStringLiteral("not-a-quality")), bestSelector);

    const QString high = formatSelectorForQualityId(QStringLiteral("1080p60"));
    QVERIFY(high.contains(QStringLiteral("height=1080")));
    QVERIFY(high.contains(QStringLiteral("fps>=45")));

    const QString low = formatSelectorForQualityId(QStringLiteral("480p"));
    QVERIFY(low.contains(QStringLiteral("height=480")));
    QVERIFY(low.contains(QStringLiteral("fps<45")));
}

void QualityTest::pagePlaybackUsesResolvedVideoPage()
{
    QJsonObject root;
    root.insert(QStringLiteral("is_live"), true);
    root.insert(QStringLiteral("webpage_url"), QStringLiteral("https://www.youtube.com/watch?v=live123"));
    root.insert(QStringLiteral("url"), QStringLiteral("https://example/direct"));
    root.insert(QStringLiteral("formats"), QJsonArray {format(1080, 60.0, 6000)});

    const StreamParseResult resolved = parseYtdlpJson(
        QJsonDocument(root).toJson(), QStringLiteral("https://www.youtube.com/@channel/live"), true,
        QStringLiteral("best"));
    QVERIFY2(resolved.ok, qPrintable(resolved.error));
    QCOMPARE(resolved.stream.playbackUrl, QStringLiteral("https://www.youtube.com/watch?v=live123"));
    QVERIFY(resolved.stream.useMpvYtdl);

    // Without webpage_url the requested target URL is the best page fallback.
    root.remove(QStringLiteral("webpage_url"));
    const StreamParseResult fallback = parseYtdlpJson(
        QJsonDocument(root).toJson(), QStringLiteral("https://www.youtube.com/@channel/live"), true,
        QStringLiteral("best"));
    QVERIFY2(fallback.ok, qPrintable(fallback.error));
    QCOMPARE(fallback.stream.playbackUrl, QStringLiteral("https://www.youtube.com/@channel/live"));
    QVERIFY(fallback.stream.useMpvYtdl);
}

void QualityTest::liveStartUsesReleaseTimestamp()
{
    QJsonObject root;
    root.insert(QStringLiteral("is_live"), true);
    root.insert(QStringLiteral("release_timestamp"), 1797371258.0);
    root.insert(QStringLiteral("timestamp"), 1797329553.0);
    root.insert(QStringLiteral("url"), QStringLiteral("https://example/direct"));

    const StreamParseResult parsed = parseYtdlpJson(
        QJsonDocument(root).toJson(), QStringLiteral("https://www.youtube.com/@channel/live"), false,
        QStringLiteral("best"));
    QVERIFY2(parsed.ok, qPrintable(parsed.error));
    QCOMPARE(parsed.stream.startedAt, QDateTime::fromSecsSinceEpoch(1797371258, QTimeZone::UTC));
}

void QualityTest::liveStartFallsBackToTimestamp()
{
    // Twitch fills only timestamp, which carries the broadcast start there.
    QJsonObject root;
    root.insert(QStringLiteral("is_live"), true);
    root.insert(QStringLiteral("release_timestamp"), QStringLiteral("NA"));
    root.insert(QStringLiteral("timestamp"), QStringLiteral("1797358869"));
    root.insert(QStringLiteral("url"), QStringLiteral("https://example/direct"));

    const StreamParseResult parsed = parseYtdlpJson(
        QJsonDocument(root).toJson(), QStringLiteral("https://www.twitch.tv/channel"), false,
        QStringLiteral("best"));
    QVERIFY2(parsed.ok, qPrintable(parsed.error));
    QCOMPARE(parsed.stream.startedAt, QDateTime::fromSecsSinceEpoch(1797358869, QTimeZone::UTC));
}

void QualityTest::liveStartIgnoresUnavailableStart()
{
    QJsonObject root;
    root.insert(QStringLiteral("is_live"), true);
    root.insert(QStringLiteral("release_timestamp"), QStringLiteral("NA"));
    root.insert(QStringLiteral("timestamp"), QStringLiteral("NA"));
    root.insert(QStringLiteral("url"), QStringLiteral("https://example/direct"));

    const StreamParseResult live = parseYtdlpJson(
        QJsonDocument(root).toJson(), QStringLiteral("https://www.twitch.tv/channel"), false,
        QStringLiteral("best"));
    QVERIFY2(live.ok, qPrintable(live.error));
    QVERIFY(!live.stream.startedAt.isValid());

    // An offline stream never reports a start time, even when one is present.
    root.insert(QStringLiteral("is_live"), false);
    root.insert(QStringLiteral("timestamp"), 1797358869.0);
    const StreamParseResult offline = parseYtdlpJson(
        QJsonDocument(root).toJson(), QStringLiteral("https://www.twitch.tv/channel"), false,
        QStringLiteral("best"));
    QVERIFY2(offline.ok, qPrintable(offline.error));
    QVERIFY(!offline.stream.startedAt.isValid());
}

void QualityTest::stalenessUsesExtractionTime()
{
    const QDateTime now = QDateTime::fromString(QStringLiteral("2026-12-11T12:00:00Z"), Qt::ISODate);
    QVERIFY(now.isValid());

    StreamInfo stream;
    QVERIFY(isStreamUrlStale(stream, 10, now));

    stream.extractedAt = now.addSecs(-5 * 60);
    QVERIFY(!isStreamUrlStale(stream, 10, now));

    stream.extractedAt = now.addSecs(-10 * 60);
    QVERIFY(isStreamUrlStale(stream, 10, now));

    stream.extractedAt = now.addSecs(-60);
    QVERIFY(isStreamUrlStale(stream, 1, now));
}

void QualityTest::capturesSelectedFormatsForRecording()
{
    QJsonObject headers;
    headers.insert(QStringLiteral("User-Agent"), QStringLiteral("StreamViewer/1.0"));
    headers.insert(QStringLiteral("Referer"), QStringLiteral("https://player.example/watch"));

    QJsonObject video;
    video.insert(QStringLiteral("url"), QStringLiteral("https://cdn.example/video.m3u8"));
    video.insert(QStringLiteral("vcodec"), QStringLiteral("h264"));
    video.insert(QStringLiteral("acodec"), QStringLiteral("none"));
    video.insert(QStringLiteral("http_headers"), headers);

    QJsonObject audio;
    audio.insert(QStringLiteral("url"), QStringLiteral("https://cdn.example/audio.m3u8"));
    audio.insert(QStringLiteral("vcodec"), QStringLiteral("none"));
    audio.insert(QStringLiteral("acodec"), QStringLiteral("aac"));

    QJsonObject root;
    root.insert(QStringLiteral("is_live"), true);
    root.insert(QStringLiteral("webpage_url"), QStringLiteral("https://www.youtube.com/watch?v=live123"));
    root.insert(QStringLiteral("formats"), QJsonArray {format(1080, 60.0, 6000)});
    root.insert(QStringLiteral("requested_formats"), QJsonArray {video, audio});

    const StreamParseResult parsed = parseYtdlpJson(
        QJsonDocument(root).toJson(), QStringLiteral("https://www.youtube.com/@channel/live"), true,
        QStringLiteral("best"));
    QVERIFY2(parsed.ok, qPrintable(parsed.error));
    QCOMPARE(parsed.stream.recordingInputs.size(), 2);
    QCOMPARE(parsed.stream.recordingInputs.at(0).url, QStringLiteral("https://cdn.example/video.m3u8"));
    QVERIFY(parsed.stream.recordingInputs.at(0).hasVideo);
    QVERIFY(!parsed.stream.recordingInputs.at(0).hasAudio);
    QCOMPARE(parsed.stream.recordingInputs.at(0).httpHeaders.value(QStringLiteral("User-Agent")),
             QStringLiteral("StreamViewer/1.0"));
    QCOMPARE(parsed.stream.recordingInputs.at(0).httpHeaders.value(QStringLiteral("Referer")),
             QStringLiteral("https://player.example/watch"));
    QCOMPARE(parsed.stream.recordingInputs.at(1).url, QStringLiteral("https://cdn.example/audio.m3u8"));
    QVERIFY(!parsed.stream.recordingInputs.at(1).hasVideo);
    QVERIFY(parsed.stream.recordingInputs.at(1).hasAudio);

    // A single combined format is captured directly from the root object.
    QJsonObject combined;
    combined.insert(QStringLiteral("is_live"), true);
    combined.insert(QStringLiteral("url"), QStringLiteral("https://cdn.example/combined.ts"));
    combined.insert(QStringLiteral("vcodec"), QStringLiteral("h264"));
    combined.insert(QStringLiteral("acodec"), QStringLiteral("aac"));
    const StreamParseResult single = parseYtdlpJson(
        QJsonDocument(combined).toJson(), QStringLiteral("https://example/channel"), false,
        QStringLiteral("best"));
    QVERIFY2(single.ok, qPrintable(single.error));
    QCOMPARE(single.stream.recordingInputs.size(), 1);
    QVERIFY(single.stream.recordingInputs.first().hasVideo);
    QVERIFY(single.stream.recordingInputs.first().hasAudio);
}

QTEST_GUILESS_MAIN(QualityTest)

#include "test_quality.moc"
