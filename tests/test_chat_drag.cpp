#include "core/chat/chat_drag.h"

#include <QTest>

class ChatDragTest : public QObject
{
    Q_OBJECT

private slots:
    void roundTripNewChat();
    void rejectsInvalidPayloads();
};

void ChatDragTest::roundTripNewChat()
{
    const QByteArray payload = new_chat_drag::encodeNewChat();
    QVERIFY(!payload.isEmpty());
    QVERIFY(new_chat_drag::decodeNewChat(payload));

    QCOMPARE(new_chat_drag::kMimeType, QStringLiteral("application/x-streamviewer-new-chat"));
}

void ChatDragTest::rejectsInvalidPayloads()
{
    QVERIFY(!new_chat_drag::decodeNewChat(QByteArray()));
    QVERIFY(!new_chat_drag::decodeNewChat(QByteArrayLiteral("new-chat ")));
    QVERIFY(!new_chat_drag::decodeNewChat(QByteArrayLiteral("0")));
}

QTEST_GUILESS_MAIN(ChatDragTest)

#include "test_chat_drag.moc"
