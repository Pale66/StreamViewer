#include "core/layout/pane_drag.h"

#include <QTest>

class PaneDragTest : public QObject
{
    Q_OBJECT

private slots:
    void roundTripPaneId();
    void rejectsInvalidPayloads();
};

void PaneDragTest::roundTripPaneId()
{
    const QStringList ids = {QStringLiteral("ses_1"), QStringLiteral("chat_7"),
                             QStringLiteral("pane with spaces"), QStringLiteral("pane-����-42")};
    for (const QString& id : ids) {
        const QByteArray payload = pane_drag::encodePaneId(id);
        QVERIFY(!payload.isEmpty());

        QString decoded;
        QVERIFY(pane_drag::decodePaneId(payload, &decoded));
        QCOMPARE(decoded, id);
    }
}

void PaneDragTest::rejectsInvalidPayloads()
{
    QVERIFY(pane_drag::encodePaneId(QString()).isEmpty());
    QVERIFY(pane_drag::encodePaneId(QStringLiteral("bad\nid")).isEmpty());
    QVERIFY(pane_drag::encodePaneId(QStringLiteral("bad\x7f" "id")).isEmpty());

    QString decoded;
    QVERIFY(!pane_drag::decodePaneId(QByteArray(), &decoded));
    QVERIFY(!pane_drag::decodePaneId(QByteArrayLiteral("bad\tid"), &decoded));
    QVERIFY(!pane_drag::decodePaneId(QByteArrayLiteral("\xff\xfe"), &decoded));
    QVERIFY(decoded.isEmpty());
}

QTEST_GUILESS_MAIN(PaneDragTest)

#include "test_pane_drag.moc"
