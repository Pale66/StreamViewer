#pragma once

#include <QJsonObject>
#include <QList>
#include <QPointF>
#include <QRectF>
#include <QString>
#include <QStringList>
#include <QVector>

#include <memory>
#include <optional>

// Authoritative split-tree layout model for the multi-view workspace.
//
// A leaf holds one player-session id. An internal node holds an orientation,
// a ratio, and exactly two children. Pane rectangles are computed from the
// tree and the available workspace rectangle.
class LayoutTree
{
public:
    enum class Orientation {
        Horizontal, // children side by side
        Vertical,   // children stacked
    };

    // Where a new pane is placed relative to an existing pane.
    enum class Side {
        Left,
        Right,
        Top,
        Bottom,
    };

    // Drop zones for moving an existing pane. Center swaps sessions; the side
    // zones relocate the dragged session by splitting the target.
    enum class DropZone {
        Center,
        Left,
        Right,
        Top,
        Bottom,
    };

    struct Node {
        bool isLeaf = true;
        QString sessionId;

        Orientation orientation = Orientation::Horizontal;
        double ratio = 0.5;
        std::unique_ptr<Node> first;
        std::unique_ptr<Node> second;
    };

    struct SplitLine {
        Orientation orientation = Orientation::Horizontal;
        QRectF rect; // grab area, in workspace coordinates
        QRectF area; // rectangle of the split node itself
        QVector<int> path; // child indexes from the root (0 = first, 1 = second)
    };

    LayoutTree();
    ~LayoutTree();
    LayoutTree(const LayoutTree&) = delete;
    LayoutTree& operator=(const LayoutTree&) = delete;
    LayoutTree(LayoutTree&&) noexcept;
    LayoutTree& operator=(LayoutTree&&) noexcept;

    bool isEmpty() const;
    void clear();

    bool contains(const QString& sessionId) const;
    QStringList sessions() const;
    int sessionCount() const;

    // Creates a single-leaf root.
    void setRootSession(const QString& sessionId);

    // Replaces the target leaf with a split containing the target and the new
    // session. The target stays first and the new session is placed second
    // (to the right or below).
    bool split(const QString& targetSessionId, const QString& newSessionId, Orientation orientation);

    // Like split(), but places the new session on the requested side of the
    // target. Left/right use a horizontal split; top/bottom use a vertical one.
    bool splitAt(const QString& targetSessionId, const QString& newSessionId, Side side);

    // Chooses the pane side closest to a pointer position inside the pane.
    // Distances are normalised by the pane's width and height so wide panes do
    // not bias drops toward the top or bottom. Ties prefer Left, then Right,
    // then Top, then Bottom. Returns nullopt outside the pane.
    static std::optional<Side> sideForPoint(const QRectF& pane, const QPointF& position);

    // Five-zone lookup for dragging an existing pane. The middle 40% of the
    // pane's width and height is the Center zone; everywhere else uses the
    // same normalised side selection as sideForPoint().
    static std::optional<DropZone> moveZoneForPoint(const QRectF& pane, const QPointF& position);

    // Exchanges the session ids of two leaves without changing any split,
    // ratio or geometry. Fails when either session is missing or they match.
    bool swap(const QString& firstSessionId, const QString& secondSessionId);

    // Moves an existing session to a side of another pane. The source leaf is
    // removed first so its sibling expands into the freed space, then the
    // target is split with the moved session at 50/50. Fails without modifying
    // the tree when a session is missing or source and target are the same.
    bool moveToSide(const QString& sessionId, const QString& targetSessionId, Side side);

    // Removes a leaf. Its parent collapses and the sibling takes the freed
    // space. Removing the last leaf leaves the tree empty.
    bool remove(const QString& sessionId);

    // Workspace rectangle occupied by a session. Returns a null rect when the
    // session is not part of the tree.
    QRectF rectFor(const QString& sessionId, const QRectF& workspace) const;

    // Grab areas for all splitter handles.
    QList<SplitLine> splitLines(const QRectF& workspace, double handleWidth = 7.0) const;

    // Updates the ratio of the split at the path. The ratio is clamped so that
    // neither side collapses.
    bool setRatio(const QVector<int>& path, double ratio);
    double ratioAt(const QVector<int>& path) const;

    // Serialization is implemented even though v1 does not persist the
    // multi-view state, so a future feature can store it without redesign.
    QJsonObject toJson() const;
    bool fromJson(const QJsonObject& json, QString* error = nullptr);

    const Node* root() const { return m_root.get(); }

    static double clampRatio(double ratio);

private:
    bool splitWithOrder(const QString& targetSessionId, const QString& newSessionId,
                        Orientation orientation, bool newSessionFirst);
    static Node* findLeaf(Node* node, const QString& sessionId);
    static const Node* findLeaf(const Node* node, const QString& sessionId);
    static void computeRects(const Node* node, const QRectF& rect, double gap, QHash<QString, QRectF>* rects);
    static void collectSplitLines(const Node* node, const QRectF& rect, double gap, double handleWidth,
                                  const QVector<int>& path, QList<SplitLine>* lines);
    static Node* nodeAtPath(Node* node, const QVector<int>& path);
    static const Node* nodeAtPath(const Node* node, const QVector<int>& path);
    static QJsonObject nodeToJson(const Node* node);
    static std::unique_ptr<Node> nodeFromJson(const QJsonObject& json, QString* error);
    static QStringList collectSessions(const Node* node);

    std::unique_ptr<Node> m_root;
};
