#include "core/channel/channel_drag.h"

#include <QTest>

class ChannelDragTest : public QObject
{
    Q_OBJECT

private slots:
    void roundTripChannelId();
    void rejectsInvalidPayloads();
};

void ChannelDragTest::roundTripChannelId()
{
    for (qint64 channelId : {qint64(1), qint64(42), qint64(9007199254740993LL)}) {
        const QByteArray payload = channel_drag::encodeChannelId(channelId);
        QVERIFY(!payload.isEmpty());

        qint64 decoded = 0;
        QVERIFY(channel_drag::decodeChannelId(payload, &decoded));
        QCOMPARE(decoded, channelId);
    }
}

void ChannelDragTest::rejectsInvalidPayloads()
{
    QVERIFY(channel_drag::encodeChannelId(0).isEmpty());
    QVERIFY(channel_drag::encodeChannelId(-5).isEmpty());

    qint64 decoded = 0;
    QVERIFY(!channel_drag::decodeChannelId(QByteArray(), &decoded));
    QVERIFY(!channel_drag::decodeChannelId(QByteArrayLiteral("not-a-number"), &decoded));
    QVERIFY(!channel_drag::decodeChannelId(QByteArrayLiteral("0"), &decoded));
    QVERIFY(!channel_drag::decodeChannelId(QByteArrayLiteral("-7"), &decoded));
    QVERIFY(!channel_drag::decodeChannelId(QByteArrayLiteral("999999999999999999999999"), &decoded));
    QCOMPARE(decoded, qint64(0));
}

QTEST_GUILESS_MAIN(ChannelDragTest)

#include "test_channel_drag.moc"
