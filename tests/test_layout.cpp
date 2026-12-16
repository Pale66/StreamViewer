#include "core/layout/layout_tree.h"

#include <QJsonObject>
#include <QTest>

#include <cmath>

class LayoutTest : public QObject
{
    Q_OBJECT

private slots:
    void emptyTree();
    void splitAndRects();
    void splitAtSides();
    void dropSideSelection();
    void moveDropZones();
    void swapSessions();
    void moveToSide();
    void moveToSideCollapsesSource();
    void nestedSplitAndRemove();
    void removeLastLeaf();
    void ratioClamping();
    void splitLinesAndPaths();
    void serialization();
};

void LayoutTest::emptyTree()
{
    LayoutTree tree;
    QVERIFY(tree.isEmpty());
    QCOMPARE(tree.sessionCount(), 0);
    QVERIFY(tree.rectFor(QStringLiteral("a"), QRectF(0, 0, 100, 100)).isNull());
}

void LayoutTest::splitAndRects()
{
    LayoutTree tree;
    tree.setRootSession(QStringLiteral("a"));
    QVERIFY(!tree.isEmpty());

    QVERIFY(tree.split(QStringLiteral("a"), QStringLiteral("b"), LayoutTree::Orientation::Horizontal));
    QCOMPARE(tree.sessionCount(), 2);
    QVERIFY(tree.contains(QStringLiteral("b")));
    QVERIFY(!tree.split(QStringLiteral("a"), QStringLiteral("b"), LayoutTree::Orientation::Horizontal));

    const QRectF workspace(0, 0, 100, 100);
    const QRectF a = tree.rectFor(QStringLiteral("a"), workspace);
    const QRectF b = tree.rectFor(QStringLiteral("b"), workspace);

    QVERIFY(a.width() > 0);
    QVERIFY(b.width() > 0);
    QCOMPARE(a.y(), 0.0);
    QCOMPARE(a.height(), 100.0);
    QCOMPARE(b.height(), 100.0);
    QVERIFY(std::abs(a.width() + b.width() + 3.0 - 100.0) < 0.001);
    QVERIFY(a.center().x() < b.center().x());
}

void LayoutTest::splitAtSides()
{
    using Side = LayoutTree::Side;
    const Side sides[] = {Side::Left, Side::Right, Side::Top, Side::Bottom};

    for (Side side : sides) {
        LayoutTree tree;
        tree.setRootSession(QStringLiteral("a"));
        tree.split(QStringLiteral("a"), QStringLiteral("b"), LayoutTree::Orientation::Horizontal);

        const QRectF workspace(0, 0, 200, 100);
        const QRectF aBefore = tree.rectFor(QStringLiteral("a"), workspace);
        const QRectF bBefore = tree.rectFor(QStringLiteral("b"), workspace);

        QVERIFY(tree.splitAt(QStringLiteral("b"), QStringLiteral("c"), side));
        QCOMPARE(tree.sessionCount(), 3);
        QCOMPARE(tree.rectFor(QStringLiteral("a"), workspace), aBefore);
        QVERIFY(std::abs(tree.ratioAt({1}) - 0.5) < 0.0001);

        const QRectF b = tree.rectFor(QStringLiteral("b"), workspace);
        const QRectF c = tree.rectFor(QStringLiteral("c"), workspace);
        QVERIFY(c.left() >= bBefore.left() - 0.001);
        QVERIFY(c.right() <= bBefore.right() + 0.001);
        QVERIFY(c.top() >= bBefore.top() - 0.001);
        QVERIFY(c.bottom() <= bBefore.bottom() + 0.001);

        switch (side) {
        case Side::Left:
            QCOMPARE(c.left(), bBefore.left());
            QCOMPARE(b.right(), bBefore.right());
            QVERIFY(c.center().x() < b.center().x());
            break;
        case Side::Right:
            QCOMPARE(b.left(), bBefore.left());
            QCOMPARE(c.right(), bBefore.right());
            QVERIFY(c.center().x() > b.center().x());
            break;
        case Side::Top:
            QCOMPARE(c.top(), bBefore.top());
            QCOMPARE(b.bottom(), bBefore.bottom());
            QVERIFY(c.center().y() < b.center().y());
            break;
        case Side::Bottom:
            QCOMPARE(b.top(), bBefore.top());
            QCOMPARE(c.bottom(), bBefore.bottom());
            QVERIFY(c.center().y() > b.center().y());
            break;
        }
    }

    LayoutTree tree;
    tree.setRootSession(QStringLiteral("a"));
    tree.split(QStringLiteral("a"), QStringLiteral("b"), LayoutTree::Orientation::Horizontal);
    QVERIFY(!tree.splitAt(QStringLiteral("missing"), QStringLiteral("c"), Side::Left));
    QVERIFY(!tree.splitAt(QStringLiteral("b"), QStringLiteral("a"), Side::Right));
    QCOMPARE(tree.sessionCount(), 2);
}

void LayoutTest::dropSideSelection()
{
    using Side = LayoutTree::Side;
    const QRectF wide(0, 0, 400, 100);

    auto sideAt = [&wide](const QPointF& point) {
        return LayoutTree::sideForPoint(wide, point);
    };

    QVERIFY(sideAt(QPointF(20, 50)) == Side::Left);
    QVERIFY(sideAt(QPointF(380, 50)) == Side::Right);
    QVERIFY(sideAt(QPointF(200, 5)) == Side::Top);
    QVERIFY(sideAt(QPointF(200, 95)) == Side::Bottom);

    // Normalised distances make this Left: raw distances would pick Top.
    QVERIFY(sideAt(QPointF(100, 45)) == Side::Left);

    // All distances are equal at the centre; ties prefer Left.
    QVERIFY(sideAt(QPointF(200, 50)) == Side::Left);

    const QRectF tall(0, 0, 100, 400);
    const auto tallSide = LayoutTree::sideForPoint(tall, QPointF(50, 80));
    QVERIFY(tallSide == Side::Top);

    QVERIFY(!LayoutTree::sideForPoint(wide, QPointF(-1, 50)).has_value());
    QVERIFY(!LayoutTree::sideForPoint(wide, QPointF(200, 101)).has_value());
    QVERIFY(!LayoutTree::sideForPoint(QRectF(0, 0, 0, 100), QPointF(0, 50)).has_value());
}

void LayoutTest::moveDropZones()
{
    using Zone = LayoutTree::DropZone;
    const QRectF wide(0, 0, 400, 100);

    auto zoneAt = [&wide](const QPointF& point) {
        return LayoutTree::moveZoneForPoint(wide, point);
    };

    QVERIFY(zoneAt(QPointF(200, 50)) == Zone::Center);
    // Center covers 30% to 70% of both axes, boundaries included.
    QVERIFY(zoneAt(QPointF(120, 30)) == Zone::Center);
    QVERIFY(zoneAt(QPointF(280, 70)) == Zone::Center);
    QVERIFY(zoneAt(QPointF(119.9, 50)) == Zone::Left);
    QVERIFY(zoneAt(QPointF(280.1, 50)) == Zone::Right);

    QVERIFY(zoneAt(QPointF(20, 50)) == Zone::Left);
    QVERIFY(zoneAt(QPointF(380, 50)) == Zone::Right);
    QVERIFY(zoneAt(QPointF(200, 5)) == Zone::Top);
    QVERIFY(zoneAt(QPointF(200, 95)) == Zone::Bottom);

    // Outside the center, side selection stays normalised.
    QVERIFY(zoneAt(QPointF(100, 45)) == Zone::Left);

    const QRectF tall(0, 0, 100, 400);
    QVERIFY(LayoutTree::moveZoneForPoint(tall, QPointF(50, 200)) == Zone::Center);
    QVERIFY(LayoutTree::moveZoneForPoint(tall, QPointF(50, 50)) == Zone::Top);

    QVERIFY(!LayoutTree::moveZoneForPoint(wide, QPointF(-1, 50)).has_value());
    QVERIFY(!LayoutTree::moveZoneForPoint(wide, QPointF(200, 101)).has_value());
    QVERIFY(!LayoutTree::moveZoneForPoint(QRectF(0, 0, 0, 100), QPointF(0, 50)).has_value());
}

void LayoutTest::swapSessions()
{
    LayoutTree tree;
    tree.setRootSession(QStringLiteral("a"));
    tree.split(QStringLiteral("a"), QStringLiteral("b"), LayoutTree::Orientation::Horizontal);
    tree.split(QStringLiteral("b"), QStringLiteral("c"), LayoutTree::Orientation::Vertical);
    tree.setRatio({}, 0.3);
    tree.setRatio({1}, 0.4);

    const QRectF workspace(0, 0, 200, 100);
    const QRectF aBefore = tree.rectFor(QStringLiteral("a"), workspace);
    const QRectF bBefore = tree.rectFor(QStringLiteral("b"), workspace);
    const QRectF cBefore = tree.rectFor(QStringLiteral("c"), workspace);

    QVERIFY(tree.swap(QStringLiteral("a"), QStringLiteral("c")));
    QCOMPARE(tree.rectFor(QStringLiteral("a"), workspace), cBefore);
    QCOMPARE(tree.rectFor(QStringLiteral("c"), workspace), aBefore);
    QCOMPARE(tree.rectFor(QStringLiteral("b"), workspace), bBefore);
    QVERIFY(std::abs(tree.ratioAt({}) - 0.3) < 0.0001);
    QVERIFY(std::abs(tree.ratioAt({1}) - 0.4) < 0.0001);

    const QJsonObject beforeFailure = tree.toJson();
    QVERIFY(!tree.swap(QStringLiteral("a"), QStringLiteral("a")));
    QVERIFY(!tree.swap(QStringLiteral("a"), QStringLiteral("missing")));
    QCOMPARE(tree.toJson(), beforeFailure);
}

void LayoutTest::moveToSide()
{
    using Side = LayoutTree::Side;
    const Side sides[] = {Side::Left, Side::Right, Side::Top, Side::Bottom};
    const QRectF workspace(0, 0, 200, 100);

    for (Side side : sides) {
        LayoutTree tree;
        tree.setRootSession(QStringLiteral("a"));
        tree.split(QStringLiteral("a"), QStringLiteral("b"), LayoutTree::Orientation::Horizontal);
        tree.setRatio({}, 0.3);

        QVERIFY(tree.moveToSide(QStringLiteral("a"), QStringLiteral("b"), side));
        QCOMPARE(tree.sessionCount(), 2);
        QVERIFY(tree.contains(QStringLiteral("a")));
        QVERIFY(tree.contains(QStringLiteral("b")));
        QVERIFY(std::abs(tree.ratioAt({}) - 0.5) < 0.0001);

        const QRectF a = tree.rectFor(QStringLiteral("a"), workspace);
        const QRectF b = tree.rectFor(QStringLiteral("b"), workspace);
        switch (side) {
        case Side::Left:
            QVERIFY(a.center().x() < b.center().x());
            QCOMPARE(a.center().y(), b.center().y());
            break;
        case Side::Right:
            QVERIFY(b.center().x() < a.center().x());
            QCOMPARE(a.center().y(), b.center().y());
            break;
        case Side::Top:
            QVERIFY(a.center().y() < b.center().y());
            QCOMPARE(a.center().x(), b.center().x());
            break;
        case Side::Bottom:
            QVERIFY(b.center().y() < a.center().y());
            QCOMPARE(a.center().x(), b.center().x());
            break;
        }
    }

    LayoutTree tree;
    tree.setRootSession(QStringLiteral("a"));
    tree.split(QStringLiteral("a"), QStringLiteral("b"), LayoutTree::Orientation::Horizontal);
    const QJsonObject beforeFailure = tree.toJson();
    QVERIFY(!tree.moveToSide(QStringLiteral("a"), QStringLiteral("a"), Side::Left));
    QVERIFY(!tree.moveToSide(QStringLiteral("missing"), QStringLiteral("b"), Side::Left));
    QVERIFY(!tree.moveToSide(QStringLiteral("a"), QStringLiteral("missing"), Side::Left));
    QCOMPARE(tree.toJson(), beforeFailure);
}

void LayoutTest::moveToSideCollapsesSource()
{
    const QRectF workspace(0, 0, 300, 100);
    using Side = LayoutTree::Side;

    // Source and target are siblings under the right-hand split. Moving b to
    // the right of c first lets c inherit b's old space, then splits c.
    {
        LayoutTree tree;
        tree.setRootSession(QStringLiteral("a"));
        tree.split(QStringLiteral("a"), QStringLiteral("b"), LayoutTree::Orientation::Horizontal);
        tree.split(QStringLiteral("b"), QStringLiteral("c"), LayoutTree::Orientation::Horizontal);

        const QRectF aBefore = tree.rectFor(QStringLiteral("a"), workspace);
        const QRectF bBefore = tree.rectFor(QStringLiteral("b"), workspace);
        const QRectF cBefore = tree.rectFor(QStringLiteral("c"), workspace);

        QVERIFY(tree.moveToSide(QStringLiteral("b"), QStringLiteral("c"), Side::Right));

        QCOMPARE(tree.rectFor(QStringLiteral("a"), workspace), aBefore);
        const QRectF bAfter = tree.rectFor(QStringLiteral("b"), workspace);
        const QRectF cAfter = tree.rectFor(QStringLiteral("c"), workspace);
        QCOMPARE(cAfter.left(), bBefore.left());
        QCOMPARE(bAfter.right(), cBefore.right());
        QCOMPARE(cAfter.top(), bBefore.top());
        QCOMPARE(cAfter.bottom(), cBefore.bottom());
        QVERIFY(cAfter.center().x() < bAfter.center().x());
        QVERIFY(std::abs(tree.ratioAt({1}) - 0.5) < 0.0001);
    }

    // The source's old parent is an ancestor of the target. Removing the source
    // makes the target's subtree fill the workspace, then the target is split.
    {
        LayoutTree tree;
        tree.setRootSession(QStringLiteral("a"));
        tree.split(QStringLiteral("a"), QStringLiteral("b"), LayoutTree::Orientation::Horizontal);
        tree.split(QStringLiteral("b"), QStringLiteral("c"), LayoutTree::Orientation::Vertical);

        QVERIFY(tree.moveToSide(QStringLiteral("a"), QStringLiteral("c"), Side::Left));

        const QRectF b = tree.rectFor(QStringLiteral("b"), workspace);
        const QRectF c = tree.rectFor(QStringLiteral("c"), workspace);
        const QRectF a = tree.rectFor(QStringLiteral("a"), workspace);
        QCOMPARE(b.left(), workspace.left());
        QCOMPARE(b.right(), workspace.right());
        QCOMPARE(b.width(), workspace.width());
        QCOMPARE(a.center().y(), c.center().y());
        QVERIFY(a.center().x() < c.center().x());
        QCOMPARE(c.right(), workspace.right());
        QVERIFY(b.bottom() < a.top());
        QVERIFY(std::abs(tree.ratioAt({}) - 0.5) < 0.0001);
        QVERIFY(std::abs(tree.ratioAt({1}) - 0.5) < 0.0001);
    }
}

void LayoutTest::nestedSplitAndRemove()
{
    const QRectF workspace(0, 0, 200, 100);
    LayoutTree tree;
    tree.setRootSession(QStringLiteral("a"));
    tree.split(QStringLiteral("a"), QStringLiteral("b"), LayoutTree::Orientation::Horizontal);
    const QRectF bBefore = tree.rectFor(QStringLiteral("b"), workspace);
    tree.split(QStringLiteral("b"), QStringLiteral("c"), LayoutTree::Orientation::Vertical);

    QCOMPARE(tree.sessionCount(), 3);
    QVERIFY(tree.rectFor(QStringLiteral("c"), workspace).center().y() > workspace.center().y());

    const QRectF cBefore = tree.rectFor(QStringLiteral("c"), workspace);
    QCOMPARE(cBefore.x(), bBefore.x());
    QCOMPARE(cBefore.width(), bBefore.width());

    QVERIFY(tree.remove(QStringLiteral("b")));
    QCOMPARE(tree.sessionCount(), 2);

    // c inherited the space previously occupied by b; the horizontal split at
    // the root is still in place.
    QCOMPARE(tree.rectFor(QStringLiteral("c"), workspace), bBefore);
    QCOMPARE(tree.rectFor(QStringLiteral("a"), workspace).width() + 3.0 + bBefore.width(), 200.0);
    QVERIFY(tree.rectFor(QStringLiteral("a"), workspace).center().x() < bBefore.center().x());

    QVERIFY(tree.remove(QStringLiteral("a")));
    QCOMPARE(tree.sessionCount(), 1);
    QCOMPARE(tree.rectFor(QStringLiteral("c"), workspace), workspace);
}

void LayoutTest::removeLastLeaf()
{
    LayoutTree tree;
    tree.setRootSession(QStringLiteral("only"));
    QVERIFY(tree.remove(QStringLiteral("only")));
    QVERIFY(tree.isEmpty());
    QVERIFY(!tree.remove(QStringLiteral("only")));
}

void LayoutTest::ratioClamping()
{
    LayoutTree tree;
    tree.setRootSession(QStringLiteral("a"));
    tree.split(QStringLiteral("a"), QStringLiteral("b"), LayoutTree::Orientation::Horizontal);

    const QVector<int> rootPath;
    QVERIFY(tree.setRatio(rootPath, 0.5));
    QCOMPARE(tree.ratioAt(rootPath), 0.5);

    QVERIFY(tree.setRatio(rootPath, 0.99));
    QCOMPARE(tree.ratioAt(rootPath), 0.92);

    QVERIFY(tree.setRatio(rootPath, -5.0));
    QCOMPARE(tree.ratioAt(rootPath), 0.08);

    QVERIFY(!tree.setRatio({9}, 0.5));
}

void LayoutTest::splitLinesAndPaths()
{
    LayoutTree tree;
    tree.setRootSession(QStringLiteral("a"));
    tree.split(QStringLiteral("a"), QStringLiteral("b"), LayoutTree::Orientation::Horizontal);
    tree.split(QStringLiteral("b"), QStringLiteral("c"), LayoutTree::Orientation::Vertical);

    const QList<LayoutTree::SplitLine> lines = tree.splitLines(QRectF(0, 0, 200, 100));
    QCOMPARE(lines.size(), 2);

    // The root split line has an empty path; the nested split is reached
    // through the second child of the root.
    QVERIFY(lines.at(0).path.isEmpty());
    QVERIFY(lines.at(0).orientation == LayoutTree::Orientation::Horizontal);
    QCOMPARE(lines.at(1).path, QVector<int> {1});
    QVERIFY(lines.at(1).orientation == LayoutTree::Orientation::Vertical);
}

void LayoutTest::serialization()
{
    LayoutTree tree;
    tree.setRootSession(QStringLiteral("a"));
    tree.split(QStringLiteral("a"), QStringLiteral("b"), LayoutTree::Orientation::Vertical);
    tree.split(QStringLiteral("b"), QStringLiteral("c"), LayoutTree::Orientation::Horizontal);
    tree.setRatio({0}, 0.3);

    const QJsonObject json = tree.toJson();

    LayoutTree restored;
    QString error;
    QVERIFY2(restored.fromJson(json, &error), qPrintable(error));
    QCOMPARE(restored.sessionCount(), 3);
    QCOMPARE(restored.ratioAt({0}), tree.ratioAt({0}));
    QCOMPARE(restored.toJson(), json);

    LayoutTree invalid;
    QVERIFY(!invalid.fromJson(QJsonObject {{QStringLiteral("type"), QStringLiteral("leaf")}}, &error));
    QVERIFY(!error.isEmpty());
}

QTEST_GUILESS_MAIN(LayoutTest)

#include "test_layout.moc"
