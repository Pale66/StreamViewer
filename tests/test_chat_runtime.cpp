#include "core/chat/webview2_runtime_choice.h"

#include <QTest>

namespace {

webview2_runtime::Inventory inventoryWith(bool system, bool managed)
{
    webview2_runtime::Inventory inventory;
    if (system) {
        inventory.systemVersion = QStringLiteral("159.0.4402.72");
    }
    if (managed) {
        inventory.managedFolder = QStringLiteral("C:/StreamTile/Third party/webview2/158.0.0");
    }
    return inventory;
}

} // namespace

class ChatRuntimeTest final : public QObject
{
    Q_OBJECT

private slots:
    void prefersSystemRuntimeOverManaged();
    void fallsBackToManagedWithoutSystem();
    void reportsUnavailableWithoutAnyRuntime();
    void overrideWinsExclusively();
    void invalidOverrideDoesNotFallBack();
};

void ChatRuntimeTest::prefersSystemRuntimeOverManaged()
{
    const webview2_runtime::Inventory inventory = inventoryWith(true, true);
    const QList<webview2_runtime::Candidate> candidates = webview2_runtime::candidates(inventory);
    QCOMPARE(candidates.size(), 2);
    QVERIFY(candidates.at(0).source == webview2_runtime::Source::System);
    QVERIFY(candidates.at(0).folder.isEmpty());
    QCOMPARE(candidates.at(0).version, QStringLiteral("159.0.4402.72"));
    QVERIFY(candidates.at(1).source == webview2_runtime::Source::Managed);
    QCOMPARE(candidates.at(1).folder, inventory.managedFolder);
    QVERIFY(webview2_runtime::available(inventory));
}

void ChatRuntimeTest::fallsBackToManagedWithoutSystem()
{
    webview2_runtime::Inventory managedOnly = inventoryWith(false, true);
    const QList<webview2_runtime::Candidate> candidates = webview2_runtime::candidates(managedOnly);
    QCOMPARE(candidates.size(), 1);
    QVERIFY(candidates.at(0).source == webview2_runtime::Source::Managed);
    QCOMPARE(candidates.at(0).folder, managedOnly.managedFolder);
    QVERIFY(webview2_runtime::available(managedOnly));
}

void ChatRuntimeTest::reportsUnavailableWithoutAnyRuntime()
{
    const webview2_runtime::Inventory inventory = inventoryWith(false, false);
    QVERIFY(webview2_runtime::candidates(inventory).isEmpty());
    QVERIFY(!webview2_runtime::available(inventory));
}

void ChatRuntimeTest::overrideWinsExclusively()
{
    webview2_runtime::Inventory inventory = inventoryWith(true, true);
    inventory.overrideFolder = QStringLiteral("D:/WebView2/Fixed");
    inventory.overrideValid = true;
    const QList<webview2_runtime::Candidate> candidates = webview2_runtime::candidates(inventory);
    QCOMPARE(candidates.size(), 1);
    QVERIFY(candidates.at(0).source == webview2_runtime::Source::Override);
    QCOMPARE(candidates.at(0).folder, QStringLiteral("D:/WebView2/Fixed"));
    QVERIFY(webview2_runtime::available(inventory));
}

void ChatRuntimeTest::invalidOverrideDoesNotFallBack()
{
    webview2_runtime::Inventory inventory = inventoryWith(true, true);
    inventory.overrideFolder = QStringLiteral("D:/Missing/WebView2");
    inventory.overrideValid = false;
    QVERIFY(webview2_runtime::candidates(inventory).isEmpty());
    QVERIFY(!webview2_runtime::available(inventory));
}

QTEST_MAIN(ChatRuntimeTest)
#include "test_chat_runtime.moc"
