#include "core/player/live_time.h"
#include "services/status_service.h"

#include <QDateTime>
#include <QTest>
#include <QTimeZone>

class LiveTimeTest : public QObject
{
    Q_OBJECT

private slots:
    void formatsCoarseUptime();
    void formatsUptimeWithSeconds();
    void hidesUnknownOrFutureStart();
    void convertsEpochSeconds();
    void parsesProbeOutput();
    void parsesLegacyProbeOutput();
    void rejectsOfflineProbeOutput();
};

void LiveTimeTest::formatsCoarseUptime()
{
    const QDateTime now = QDateTime::fromString(QStringLiteral("2026-12-16T12:00:00Z"), Qt::ISODate);
    QVERIFY(now.isValid());

    QCOMPARE(live_time::formatUptime(now.addSecs(-59), now, false), QString());
    QCOMPARE(live_time::formatUptime(now.addSecs(-60), now, false), QStringLiteral("1m"));
    QCOMPARE(live_time::formatUptime(now.addSecs(-13 * 60 - 5), now, false), QStringLiteral("13m"));
    QCOMPARE(live_time::formatUptime(now.addSecs(-2 * 3600 - 13 * 60), now, false),
             QStringLiteral("2h 13m"));
    QCOMPARE(live_time::formatUptime(now.addSecs(-26 * 3600), now, false), QStringLiteral("26h 0m"));
}

void LiveTimeTest::formatsUptimeWithSeconds()
{
    const QDateTime now = QDateTime::fromString(QStringLiteral("2026-12-16T12:00:00Z"), Qt::ISODate);
    QVERIFY(now.isValid());

    QCOMPARE(live_time::formatUptime(now.addSecs(-5), now, true), QStringLiteral("0:00:05"));
    QCOMPARE(live_time::formatUptime(now.addSecs(-3725), now, true), QStringLiteral("1:02:05"));
    QCOMPARE(live_time::formatUptime(now.addSecs(-90061), now, true), QStringLiteral("25:01:01"));
}

void LiveTimeTest::hidesUnknownOrFutureStart()
{
    const QDateTime now = QDateTime::fromString(QStringLiteral("2026-12-16T12:00:00Z"), Qt::ISODate);
    QVERIFY(now.isValid());

    QVERIFY(live_time::formatUptime(QDateTime(), now, true).isEmpty());
    QVERIFY(live_time::formatUptime(now.addSecs(60), now, true).isEmpty());
    QVERIFY(live_time::formatUptime(now.addSecs(-10), QDateTime(), true).isEmpty());
    QVERIFY(!live_time::isDisplayable(QDateTime(), now));
    QVERIFY(live_time::isDisplayable(now.addSecs(-10), now));
}

void LiveTimeTest::convertsEpochSeconds()
{
    QVERIFY(!live_time::fromEpochSeconds(0).isValid());
    QVERIFY(!live_time::fromEpochSeconds(-1).isValid());
    QCOMPARE(live_time::fromEpochSeconds(1797358869),
             QDateTime::fromSecsSinceEpoch(1797358869, QTimeZone::UTC));
}

void LiveTimeTest::parsesProbeOutput()
{
    // Twitch fills release_timestamp with NA and timestamp with the start.
    const StatusProbeResult twitch = parseStatusProbeOutput(QStringLiteral("True|NA|1797358869\n"));
    QVERIFY(twitch.online);
    QCOMPARE(twitch.startedAt, QDateTime::fromSecsSinceEpoch(1797358869, QTimeZone::UTC));

    // YouTube and Kick report the broadcast start in release_timestamp.
    const StatusProbeResult youtube =
        parseStatusProbeOutput(QStringLiteral("True|1797371258|1797329553"));
    QVERIFY(youtube.online);
    QCOMPARE(youtube.startedAt, QDateTime::fromSecsSinceEpoch(1797371258, QTimeZone::UTC));

    const StatusProbeResult withoutStart = parseStatusProbeOutput(QStringLiteral("True|NA|NA"));
    QVERIFY(withoutStart.online);
    QVERIFY(!withoutStart.startedAt.isValid());
}

void LiveTimeTest::parsesLegacyProbeOutput()
{
    const StatusProbeResult online = parseStatusProbeOutput(QStringLiteral("  True  "));
    QVERIFY(online.online);
    QVERIFY(!online.startedAt.isValid());

    const StatusProbeResult offline = parseStatusProbeOutput(QStringLiteral("False"));
    QVERIFY(!offline.online);
}

void LiveTimeTest::rejectsOfflineProbeOutput()
{
    QVERIFY(!parseStatusProbeOutput(QStringLiteral("False|1797358869|1797358869")).online);
    QVERIFY(!parseStatusProbeOutput(QString()).online);
    QVERIFY(!parseStatusProbeOutput(QStringLiteral("\n\n")).online);
}

QTEST_GUILESS_MAIN(LiveTimeTest)

#include "test_live_time.moc"
