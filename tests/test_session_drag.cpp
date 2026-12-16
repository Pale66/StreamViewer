#include "core/player/session_drag.h"

#include <QTest>

class SessionDragTest : public QObject
{
    Q_OBJECT

private slots:
    void roundTripSessionId();
    void rejectsInvalidPayloads();
};

void SessionDragTest::roundTripSessionId()
{
    const QStringList ids = {QStringLiteral("ses_1"), QStringLiteral("session with spaces"),
                             QStringLiteral("сессия-42")};
    for (const QString& id : ids) {
        const QByteArray payload = session_drag::encodeSessionId(id);
        QVERIFY(!payload.isEmpty());

        QString decoded;
        QVERIFY(session_drag::decodeSessionId(payload, &decoded));
        QCOMPARE(decoded, id);
    }
}

void SessionDragTest::rejectsInvalidPayloads()
{
    QVERIFY(session_drag::encodeSessionId(QString()).isEmpty());
    QVERIFY(session_drag::encodeSessionId(QStringLiteral("bad\nid")).isEmpty());
    QVERIFY(session_drag::encodeSessionId(QStringLiteral("bad\x7f" "id")).isEmpty());

    QString decoded;
    QVERIFY(!session_drag::decodeSessionId(QByteArray(), &decoded));
    QVERIFY(!session_drag::decodeSessionId(QByteArrayLiteral("bad\tid"), &decoded));
    QVERIFY(!session_drag::decodeSessionId(QByteArrayLiteral("\xff\xfe"), &decoded));
    QVERIFY(decoded.isEmpty());
}

QTEST_GUILESS_MAIN(SessionDragTest)

#include "test_session_drag.moc"
