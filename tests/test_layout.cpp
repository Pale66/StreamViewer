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
