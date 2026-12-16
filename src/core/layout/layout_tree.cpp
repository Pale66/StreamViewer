#include "core/layout/layout_tree.h"

#include <QHash>
#include <QJsonArray>

#include <algorithm>
#include <cmath>
#include <functional>

namespace {
constexpr double kSplitGap = 3.0;
}

LayoutTree::LayoutTree() = default;
LayoutTree::~LayoutTree() = default;
LayoutTree::LayoutTree(LayoutTree&&) noexcept = default;
LayoutTree& LayoutTree::operator=(LayoutTree&&) noexcept = default;

bool LayoutTree::isEmpty() const
{
    return !m_root;
}

void LayoutTree::clear()
{
    m_root.reset();
}

bool LayoutTree::contains(const QString& sessionId) const
{
    return findLeaf(m_root.get(), sessionId) != nullptr;
}

QStringList LayoutTree::sessions() const
{
    return collectSessions(m_root.get());
}

int LayoutTree::sessionCount() const
{
    return sessions().size();
}

void LayoutTree::setRootSession(const QString& sessionId)
{
    m_root = std::make_unique<Node>();
    m_root->isLeaf = true;
    m_root->sessionId = sessionId;
}

bool LayoutTree::split(const QString& targetSessionId, const QString& newSessionId, Orientation orientation)
{
    return splitWithOrder(targetSessionId, newSessionId, orientation, false);
}

bool LayoutTree::splitAt(const QString& targetSessionId, const QString& newSessionId, Side side)
{
    const Orientation orientation = side == Side::Left || side == Side::Right
        ? Orientation::Horizontal
        : Orientation::Vertical;
    const bool newSessionFirst = side == Side::Left || side == Side::Top;
    return splitWithOrder(targetSessionId, newSessionId, orientation, newSessionFirst);
}

std::optional<LayoutTree::Side> LayoutTree::sideForPoint(const QRectF& pane, const QPointF& position)
{
    if (!pane.isValid() || pane.width() <= 0.0 || pane.height() <= 0.0 || !pane.contains(position)) {
        return std::nullopt;
    }

    const double left = (position.x() - pane.left()) / pane.width();
    const double right = (pane.right() - position.x()) / pane.width();
    const double top = (position.y() - pane.top()) / pane.height();
    const double bottom = (pane.bottom() - position.y()) / pane.height();

    // Ordered by the documented tie-break priority.
    const Side sides[] = {Side::Left, Side::Right, Side::Top, Side::Bottom};
    const double distances[] = {left, right, top, bottom};
    int best = 0;
    for (int index = 1; index < 4; ++index) {
        if (distances[index] < distances[best]) {
            best = index;
        }
    }
    return sides[best];
}

std::optional<LayoutTree::DropZone> LayoutTree::moveZoneForPoint(const QRectF& pane, const QPointF& position)
{
    if (!pane.isValid() || pane.width() <= 0.0 || pane.height() <= 0.0 || !pane.contains(position)) {
        return std::nullopt;
    }

    // Center covers the middle 40% of both dimensions: 30% to 70% inclusive.
    constexpr double kCenterHalfExtent = 0.2;
    const double dx = std::abs(position.x() - pane.center().x()) / pane.width();
    const double dy = std::abs(position.y() - pane.center().y()) / pane.height();
    if (dx <= kCenterHalfExtent && dy <= kCenterHalfExtent) {
        return DropZone::Center;
    }

    const std::optional<Side> side = sideForPoint(pane, position);
    if (!side) {
        return std::nullopt;
    }
    switch (*side) {
    case Side::Left:
        return DropZone::Left;
    case Side::Right:
        return DropZone::Right;
    case Side::Top:
        return DropZone::Top;
    case Side::Bottom:
        return DropZone::Bottom;
    }
    return std::nullopt;
}

bool LayoutTree::swap(const QString& firstSessionId, const QString& secondSessionId)
{
    if (firstSessionId == secondSessionId) {
        return false;
    }
    Node* first = findLeaf(m_root.get(), firstSessionId);
    Node* second = findLeaf(m_root.get(), secondSessionId);
    if (!first || !second) {
        return false;
    }
    first->sessionId = secondSessionId;
    second->sessionId = firstSessionId;
    return true;
}

bool LayoutTree::moveToSide(const QString& sessionId, const QString& targetSessionId, Side side)
{
    if (sessionId == targetSessionId || !m_root || !contains(sessionId) || !contains(targetSessionId)) {
        return false;
    }

    // Removing the source collapses its parent into the sibling, just like
    // closing that pane. The distinct target leaf is still present afterwards.
    if (!remove(sessionId)) {
        return false;
    }
    return splitAt(targetSessionId, sessionId, side);
}

bool LayoutTree::splitWithOrder(const QString& targetSessionId, const QString& newSessionId,
                                Orientation orientation, bool newSessionFirst)
{
    Node* target = findLeaf(m_root.get(), targetSessionId);
    if (!target || contains(newSessionId)) {
        return false;
    }

    auto existing = std::make_unique<Node>();
    existing->isLeaf = true;
    existing->sessionId = targetSessionId;

    auto inserted = std::make_unique<Node>();
    inserted->isLeaf = true;
    inserted->sessionId = newSessionId;

    target->isLeaf = false;
    target->sessionId.clear();
    target->orientation = orientation;
    target->ratio = 0.5;
    if (newSessionFirst) {
        target->first = std::move(inserted);
        target->second = std::move(existing);
    } else {
        target->first = std::move(existing);
        target->second = std::move(inserted);
    }
    return true;
}

bool LayoutTree::remove(const QString& sessionId)
{
    if (!m_root) {
        return false;
    }

    if (m_root->isLeaf) {
        if (m_root->sessionId == sessionId) {
            m_root.reset();
            return true;
        }
        return false;
    }

    bool removed = false;
    const std::function<void(std::unique_ptr<Node>&)> walk = [&](std::unique_ptr<Node>& node) {
        if (!node || node->isLeaf) {
            return;
        }
        if (node->first && node->first->isLeaf && node->first->sessionId == sessionId) {
            node = std::move(node->second);
            removed = true;
            return;
        }
        if (node->second && node->second->isLeaf && node->second->sessionId == sessionId) {
            node = std::move(node->first);
            removed = true;
            return;
        }
        walk(node->first);
        if (removed) {
            return;
        }
        walk(node->second);
    };
    walk(m_root);
    return removed;
}

QRectF LayoutTree::rectFor(const QString& sessionId, const QRectF& workspace) const
{
    QHash<QString, QRectF> rects;
    computeRects(m_root.get(), workspace, kSplitGap, &rects);
    return rects.value(sessionId);
}

QList<LayoutTree::SplitLine> LayoutTree::splitLines(const QRectF& workspace, double handleWidth) const
{
    QList<SplitLine> lines;
    collectSplitLines(m_root.get(), workspace, kSplitGap, handleWidth, {}, &lines);
    return lines;
}

bool LayoutTree::setRatio(const QVector<int>& path, double ratio)
{
    Node* node = nodeAtPath(m_root.get(), path);
    if (!node || node->isLeaf) {
        return false;
    }
    node->ratio = clampRatio(ratio);
    return true;
}

double LayoutTree::ratioAt(const QVector<int>& path) const
{
    const Node* node = nodeAtPath(m_root.get(), path);
    if (!node || node->isLeaf) {
        return 0.5;
    }
    return node->ratio;
}

QJsonObject LayoutTree::toJson() const
{
    return nodeToJson(m_root.get());
}

bool LayoutTree::fromJson(const QJsonObject& json, QString* error)
{
    std::unique_ptr<Node> root = nodeFromJson(json, error);
    if (!root) {
        return false;
    }
    m_root = std::move(root);
    return true;
}

double LayoutTree::clampRatio(double ratio)
{
    if (!std::isfinite(ratio)) {
        return 0.5;
    }
    return std::clamp(ratio, 0.08, 0.92);
}

LayoutTree::Node* LayoutTree::findLeaf(Node* node, const QString& sessionId)
{
    if (!node) {
        return nullptr;
    }
    if (node->isLeaf) {
        return node->sessionId == sessionId ? node : nullptr;
    }
    if (Node* found = findLeaf(node->first.get(), sessionId)) {
        return found;
    }
    return findLeaf(node->second.get(), sessionId);
}

const LayoutTree::Node* LayoutTree::findLeaf(const Node* node, const QString& sessionId)
{
    return findLeaf(const_cast<Node*>(node), sessionId);
}

void LayoutTree::computeRects(const Node* node, const QRectF& rect, double gap, QHash<QString, QRectF>* rects)
{
    if (!node || rect.isEmpty()) {
        return;
    }
    if (node->isLeaf) {
        rects->insert(node->sessionId, rect);
        return;
    }

    if (node->orientation == Orientation::Horizontal) {
        const double usable = std::max(0.0, rect.width() - gap);
        const double firstWidth = usable * node->ratio;
        const QRectF first(rect.x(), rect.y(), firstWidth, rect.height());
        const QRectF second(rect.x() + firstWidth + gap, rect.y(), usable - firstWidth, rect.height());
        computeRects(node->first.get(), first, gap, rects);
        computeRects(node->second.get(), second, gap, rects);
    } else {
        const double usable = std::max(0.0, rect.height() - gap);
        const double firstHeight = usable * node->ratio;
        const QRectF first(rect.x(), rect.y(), rect.width(), firstHeight);
        const QRectF second(rect.x(), rect.y() + firstHeight + gap, rect.width(), usable - firstHeight);
        computeRects(node->first.get(), first, gap, rects);
        computeRects(node->second.get(), second, gap, rects);
    }
}

void LayoutTree::collectSplitLines(const Node* node, const QRectF& rect, double gap, double handleWidth,
                                   const QVector<int>& path, QList<SplitLine>* lines)
{
    if (!node || node->isLeaf) {
        return;
    }

    const double usable = std::max(0.0, (node->orientation == Orientation::Horizontal ? rect.width() : rect.height()) - gap);
    const double firstSize = usable * node->ratio;

    SplitLine line;
    line.orientation = node->orientation;
    line.path = path;
    line.area = rect;

    const double extra = (handleWidth - gap) / 2.0;
    if (node->orientation == Orientation::Horizontal) {
        line.rect = QRectF(rect.x() + firstSize - extra, rect.y(), gap + extra * 2.0, rect.height());
    } else {
        line.rect = QRectF(rect.x(), rect.y() + firstSize - extra, rect.width(), gap + extra * 2.0);
    }
    lines->append(line);

    if (node->orientation == Orientation::Horizontal) {
        QRectF first(rect.x(), rect.y(), firstSize, rect.height());
        QRectF second(rect.x() + firstSize + gap, rect.y(), usable - firstSize, rect.height());
        QVector<int> firstPath = path;
        firstPath.append(0);
        QVector<int> secondPath = path;
        secondPath.append(1);
        collectSplitLines(node->first.get(), first, gap, handleWidth, firstPath, lines);
        collectSplitLines(node->second.get(), second, gap, handleWidth, secondPath, lines);
    } else {
        QRectF first(rect.x(), rect.y(), rect.width(), firstSize);
        QRectF second(rect.x(), rect.y() + firstSize + gap, rect.width(), usable - firstSize);
        QVector<int> firstPath = path;
        firstPath.append(0);
        QVector<int> secondPath = path;
        secondPath.append(1);
        collectSplitLines(node->first.get(), first, gap, handleWidth, firstPath, lines);
        collectSplitLines(node->second.get(), second, gap, handleWidth, secondPath, lines);
    }
}

LayoutTree::Node* LayoutTree::nodeAtPath(Node* node, const QVector<int>& path)
{
    if (!node) {
        return nullptr;
    }
    Node* current = node;
    for (int index : path) {
        if (!current || current->isLeaf) {
            return nullptr;
        }
        current = index == 0 ? current->first.get() : current->second.get();
    }
    return current;
}

const LayoutTree::Node* LayoutTree::nodeAtPath(const Node* node, const QVector<int>& path)
{
    return nodeAtPath(const_cast<Node*>(node), path);
}

QJsonObject LayoutTree::nodeToJson(const Node* node)
{
    QJsonObject object;
    if (!node) {
        return object;
    }
    if (node->isLeaf) {
        object.insert(QStringLiteral("type"), QStringLiteral("leaf"));
        object.insert(QStringLiteral("session"), node->sessionId);
        return object;
    }

    object.insert(QStringLiteral("type"), QStringLiteral("split"));
    object.insert(QStringLiteral("orientation"),
                  node->orientation == Orientation::Horizontal ? QStringLiteral("horizontal")
                                                               : QStringLiteral("vertical"));
    object.insert(QStringLiteral("ratio"), node->ratio);
    object.insert(QStringLiteral("first"), nodeToJson(node->first.get()));
    object.insert(QStringLiteral("second"), nodeToJson(node->second.get()));
    return object;
}

std::unique_ptr<LayoutTree::Node> LayoutTree::nodeFromJson(const QJsonObject& json, QString* error)
{
    const QString type = json.value(QStringLiteral("type")).toString();
    if (type == QStringLiteral("leaf")) {
        const QString session = json.value(QStringLiteral("session")).toString();
        if (session.isEmpty()) {
            if (error) {
                *error = QStringLiteral("Leaf without a session id.");
            }
            return nullptr;
        }
        auto node = std::make_unique<Node>();
        node->isLeaf = true;
        node->sessionId = session;
        return node;
    }

    if (type != QStringLiteral("split")) {
        if (error) {
            *error = QStringLiteral("Unknown layout node type.");
        }
        return nullptr;
    }

    auto first = nodeFromJson(json.value(QStringLiteral("first")).toObject(), error);
    auto second = nodeFromJson(json.value(QStringLiteral("second")).toObject(), error);
    if (!first || !second) {
        if (error && error->isEmpty()) {
            *error = QStringLiteral("Split node is missing a child.");
        }
        return nullptr;
    }

    auto node = std::make_unique<Node>();
    node->isLeaf = false;
    node->orientation = json.value(QStringLiteral("orientation")).toString() == QStringLiteral("vertical")
        ? Orientation::Vertical
        : Orientation::Horizontal;
    node->ratio = clampRatio(json.value(QStringLiteral("ratio")).toDouble(0.5));
    node->first = std::move(first);
    node->second = std::move(second);
    return node;
}

QStringList LayoutTree::collectSessions(const Node* node)
{
    if (!node) {
        return QStringList();
    }
    if (node->isLeaf) {
        return {node->sessionId};
    }
    return collectSessions(node->first.get()) + collectSessions(node->second.get());
}
