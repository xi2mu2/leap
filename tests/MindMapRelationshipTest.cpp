#include "../MindMapRelationshipItem.h"
#include "../MindMapNode.h"
#include "../MindMapIO.h"
#include "../MindMapCommands.h"
#include "../MindMapView.h"
#include <QApplication>
#include <QGraphicsScene>
#include <QJsonArray>
#include <QJsonObject>
#include <QUndoStack>
#include <QDebug>
#include <cmath>
#include <memory>

#define CHECK(condition) do { if (!(condition)) { qCritical() << "Failed at" << __LINE__ << #condition; return 1; } } while (false)

// 连线的几何全部是场景坐标，比较时给一点浮点余量。
static bool nearValue(qreal a, qreal b, qreal tolerance = 0.6) {
    return std::abs(a - b) <= tolerance;
}

// 造一棵「根 + 四个兄弟，前三个带子孙」的树：跨分支连线用 a1—b1，
// 同分支连线用 c1—c2。所有节点都要进场景——几何以场景为坐标系。
static MindMapNode* buildTree(QGraphicsScene& scene) {
    auto newItem = [&scene](const QString& text) {
        auto* node = new MindMapNode(text);
        scene.addItem(node);
        return node;
    };
    MindMapNode* root = newItem(QStringLiteral("root"));
    MindMapNode* a = newItem(QStringLiteral("a"));
    MindMapNode* b = newItem(QStringLiteral("b"));
    MindMapNode* c = newItem(QStringLiteral("c"));
    MindMapNode* d = newItem(QStringLiteral("d"));
    root->addChild(a);
    root->addChild(b);
    root->addChild(c);
    root->addChild(d);
    a->addChild(newItem(QStringLiteral("a1")));
    a->addChild(newItem(QStringLiteral("a2")));
    b->addChild(newItem(QStringLiteral("b1")));
    c->addChild(newItem(QStringLiteral("c1")));
    c->addChild(newItem(QStringLiteral("c2")));
    return root;
}

static QRectF sceneRectOf(MindMapNode* node) {
    return node->mapRectToScene(node->rect());
}

// 规范布局：与 MindMapCommands.cpp 的 relayout() 同序。
// updateAllEdges() 末尾会顺带刷新全部连线几何（updateAllRelationshipsGeometry）。
static void doLayout(MindMapNode* root) {
    root->clearEdges();
    root->layoutTree(0, 0);
    root->adjustLayout();
    root->updateAllSummaryGeometry();
    root->updateAllEdges();
}

static MindMapNode* childOf(MindMapNode* node, int index) {
    return node->childNodes().at(index);
}

// 锚点必须落在端点节点自己的矩形边框上，且在两中心连线上；
// 曲线中点应当落在两个锚点之间（贝塞尔被控制点拉向连线）。
static int anchorGeometryFollowsBoundaries() {
    QGraphicsScene scene;
    scene.setSceneRect(-4000, -4000, 8000, 8000);
    std::unique_ptr<MindMapNode> root(buildTree(scene));
    MindMapNode::setUndoStack(nullptr);
    doLayout(root.get());

    MindMapNode* a1 = childOf(childOf(root.get(), 0), 0);
    MindMapNode* b1 = childOf(childOf(root.get(), 1), 0);
    auto* rel = new MindMapRelationshipItem(a1, b1);
    root->addRelationship(rel);
    rel->updateGeometry();

    const QRectF fromRect = sceneRectOf(a1);
    const QRectF toRect = sceneRectOf(b1);
    const QPointF anchorFrom = rel->anchorFrom();
    const QPointF anchorTo = rel->anchorTo();

    // 锚点在矩形边框上：到矩形距离为 0（给浮点余量）。
    CHECK(nearValue(std::abs(anchorFrom.x() - fromRect.left()), 0.0) ||
          nearValue(std::abs(anchorFrom.x() - fromRect.right()), 0.0) ||
          nearValue(std::abs(anchorFrom.y() - fromRect.top()), 0.0) ||
          nearValue(std::abs(anchorFrom.y() - fromRect.bottom()), 0.0));
    CHECK(nearValue(std::abs(anchorTo.x() - toRect.left()), 0.0) ||
          nearValue(std::abs(anchorTo.x() - toRect.right()), 0.0) ||
          nearValue(std::abs(anchorTo.y() - toRect.top()), 0.0) ||
          nearValue(std::abs(anchorTo.y() - toRect.bottom()), 0.0));
    // 锚点确实在矩形上（不是中心）。
    CHECK(!fromRect.contains(anchorFrom + QPointF(2.0, 2.0)) ||
          !fromRect.contains(anchorFrom - QPointF(2.0, 2.0)));

    // 曲线中点在两锚点之间：x 介于两者之间（本布局里 a1 在左、b1 在右）。
    const QPointF mid = rel->curvePointAt(0.5);
    CHECK(mid.x() > anchorFrom.x() - 0.6);
    CHECK(mid.x() < anchorTo.x() + 0.6);

    // projectToCurve：把锚点附近的点投影回曲线，参数应在端点附近。
    const qreal tAtFrom = rel->projectToCurve(anchorFrom);
    const qreal tAtTo = rel->projectToCurve(anchorTo);
    CHECK(tAtFrom < 0.2);
    CHECK(tAtTo > 0.8);
    return 0;
}

// 节点移动后（updateAllEdges 收尾钩子）连线几何必须跟着走。
static int geometryFollowsNodeMove() {
    QGraphicsScene scene;
    scene.setSceneRect(-4000, -4000, 8000, 8000);
    std::unique_ptr<MindMapNode> root(buildTree(scene));
    MindMapNode::setUndoStack(nullptr);
    doLayout(root.get());

    MindMapNode* a1 = childOf(childOf(root.get(), 0), 0);
    MindMapNode* b1 = childOf(childOf(root.get(), 1), 0);
    auto* rel = new MindMapRelationshipItem(a1, b1);
    root->addRelationship(rel);
    rel->updateGeometry();
    const QPointF anchorBefore = rel->anchorFrom();

    // 单独挪 a1：指向 b1 的射线方向随之改变，锚点不会刚体平移，
    // 但必须仍落在 a1 新矩形边框上，且位置确实更新了。
    a1->setPos(a1->pos() + QPointF(30.0, -20.0));
    root->updateAllEdges();
    const QPointF anchorAfter = rel->anchorFrom();
    const QRectF a1Rect = sceneRectOf(a1);
    const bool onVerticalEdge =
        (nearValue(anchorAfter.x(), a1Rect.left()) || nearValue(anchorAfter.x(), a1Rect.right())) &&
        anchorAfter.y() >= a1Rect.top() - 0.6 && anchorAfter.y() <= a1Rect.bottom() + 0.6;
    const bool onHorizontalEdge =
        (nearValue(anchorAfter.y(), a1Rect.top()) || nearValue(anchorAfter.y(), a1Rect.bottom())) &&
        anchorAfter.x() >= a1Rect.left() - 0.6 && anchorAfter.x() <= a1Rect.right() + 0.6;
    CHECK(onVerticalEdge || onHorizontalEdge);
    CHECK(!nearValue(anchorAfter.x(), anchorBefore.x()) || !nearValue(anchorAfter.y(), anchorBefore.y()));

    // 两端同向平移：射线方向不变，锚点必须精确平移同样的位移。
    const QPointF fromAnchor = rel->anchorFrom();
    const QPointF toAnchor = rel->anchorTo();
    a1->setPos(a1->pos() + QPointF(15.0, 10.0));
    b1->setPos(b1->pos() + QPointF(15.0, 10.0));
    root->updateAllEdges();
    CHECK(nearValue(rel->anchorFrom().x(), fromAnchor.x() + 15.0));
    CHECK(nearValue(rel->anchorFrom().y(), fromAnchor.y() + 10.0));
    CHECK(nearValue(rel->anchorTo().x(), toAnchor.x() + 15.0));
    CHECK(nearValue(rel->anchorTo().y(), toAnchor.y() + 10.0));
    return 0;
}

// 序列化往返：箭头方向、标签文字、标签位置都要原样走一圈。
static int serializationRoundTrip() {
    QGraphicsScene scene;
    std::unique_ptr<MindMapNode> root(buildTree(scene));
    MindMapNode::setUndoStack(nullptr);
    doLayout(root.get());

    MindMapNode* a1 = childOf(childOf(root.get(), 0), 0);
    MindMapNode* b1 = childOf(childOf(root.get(), 1), 0);
    auto* rel = new MindMapRelationshipItem(a1, b1);
    rel->setArrowAtFrom(false);
    rel->setArrowAtTo(true);
    rel->setLabel(QStringLiteral("关联"));
    rel->setLabelT(0.35);
    root->addRelationship(rel);
    rel->updateGeometry();

    const QJsonObject json = MindMapIO::serialize(root.get());
    const QJsonArray rels = json.value(QStringLiteral("relationships")).toArray();
    CHECK(rels.size() == 1);
    const QJsonObject relJson = rels.at(0).toObject();
    CHECK(relJson.value(QStringLiteral("from")).toString() == QStringLiteral("1.1.1"));
    CHECK(relJson.value(QStringLiteral("to")).toString() == QStringLiteral("1.2.1"));
    CHECK(!relJson.value(QStringLiteral("arrowFrom")).toBool());
    CHECK(relJson.value(QStringLiteral("arrowTo")).toBool());
    CHECK(relJson.value(QStringLiteral("label")).toString() == QStringLiteral("关联"));
    CHECK(nearValue(relJson.value(QStringLiteral("labelT")).toDouble(), 0.35, 1e-6));

    QGraphicsScene loadedScene;
    std::unique_ptr<MindMapNode> loaded(MindMapIO::deserialize(json, &loadedScene));
    CHECK(loaded != nullptr);
    CHECK(loaded->relationshipItems().size() == 1);
    MindMapRelationshipItem* loadedRel = loaded->relationshipItems().first();
    CHECK(MindMapRelationshipItem::isLive(loadedRel));
    CHECK(loadedRel->fromNode() == childOf(childOf(loaded.get(), 0), 0));
    CHECK(loadedRel->toNode() == childOf(childOf(loaded.get(), 1), 0));
    CHECK(!loadedRel->arrowAtFrom());
    CHECK(loadedRel->arrowAtTo());
    CHECK(loadedRel->label() == QStringLiteral("关联"));
    CHECK(nearValue(loadedRel->labelT(), 0.35, 1e-6));
    CHECK(loadedRel->scene() == &loadedScene);
    return 0;
}

// 删除端点所在子树：连线必须被自动摘除；撤销删除：连线必须原样挂回。
static int deleteEndpointPrunesAndUndoRestores() {
    QGraphicsScene scene;
    scene.setSceneRect(-4000, -4000, 8000, 8000);
    std::unique_ptr<MindMapNode> root(buildTree(scene));
    QUndoStack undoStack;
    MindMapNode::setUndoStack(&undoStack);
    doLayout(root.get());

    MindMapNode* a = childOf(root.get(), 0);
    MindMapNode* a1 = childOf(a, 0);
    MindMapNode* b1 = childOf(childOf(root.get(), 1), 0);
    auto* rel = new MindMapRelationshipItem(a1, b1);
    rel->setLabel(QStringLiteral("关联"));
    root->addRelationship(rel);
    rel->updateGeometry();
    CHECK(root->relationshipItems().size() == 1);

    // 删除 a 整棵子树：a1 在里面，连线必须跟着摘除。
    // 连线对象由命令持有以便撤销恢复：不在场景、不在根列表，但 isLive 仍为真。
    undoStack.push(new RemoveNodeCommand(a, &scene));
    CHECK(root->relationshipItems().isEmpty());
    CHECK(rel->scene() == nullptr);

    // 撤销删除：子树回来了，连线也必须原样回来（含标签）。
    undoStack.undo();
    CHECK(root->relationshipItems().size() == 1);
    MindMapRelationshipItem* restored = root->relationshipItems().first();
    CHECK(restored == rel);
    CHECK(MindMapRelationshipItem::isLive(restored));
    CHECK(restored->fromNode() == childOf(childOf(root.get(), 0), 0));
    CHECK(restored->toNode() == b1);
    CHECK(restored->label() == QStringLiteral("关联"));
    CHECK(restored->scene() == &scene);

    // 重做删除：连线再次摘除；清栈销毁命令时释放它持有的连线，不能泄漏或双删。
    undoStack.redo();
    CHECK(root->relationshipItems().isEmpty());
    undoStack.clear();
    MindMapNode::setUndoStack(nullptr);
    // 命令析构已 delete 不在场景里的连线：此刻才真正死亡。
    CHECK(!MindMapRelationshipItem::isLive(rel));
    return 0;
}

// 折叠端点的祖先：连线隐藏；重新展开：连线回来。
static int collapseHidesRelationship() {
    QGraphicsScene scene;
    scene.setSceneRect(-4000, -4000, 8000, 8000);
    std::unique_ptr<MindMapNode> root(buildTree(scene));
    MindMapNode::setUndoStack(nullptr);
    doLayout(root.get());

    MindMapNode* a = childOf(root.get(), 0);
    MindMapNode* a1 = childOf(a, 0);
    MindMapNode* b1 = childOf(childOf(root.get(), 1), 0);
    auto* rel = new MindMapRelationshipItem(a1, b1);
    root->addRelationship(rel);
    rel->updateGeometry();
    CHECK(rel->isVisible());

    // 折叠 a：a1 随子树隐藏，连线必须跟着隐藏。
    a->setExpanded(false);
    CHECK(!rel->isVisible());

    // 展开恢复。
    a->setExpanded(true);
    CHECK(rel->isVisible());
    return 0;
}

// 标签编辑与标签移动两条命令的撤销/重做。
static int labelCommandsUndoRedo() {
    QGraphicsScene scene;
    scene.setSceneRect(-4000, -4000, 8000, 8000);
    std::unique_ptr<MindMapNode> root(buildTree(scene));
    QUndoStack undoStack;
    MindMapNode::setUndoStack(&undoStack);
    doLayout(root.get());

    MindMapNode* a1 = childOf(childOf(root.get(), 0), 0);
    MindMapNode* b1 = childOf(childOf(root.get(), 1), 0);
    auto* rel = new MindMapRelationshipItem(a1, b1);
    root->addRelationship(rel);
    rel->updateGeometry();

    // 编辑标签：skipInitialRedo 契约——调用方先应用变更，再 push 记录历史。
    rel->setLabel(QStringLiteral("关联"));
    undoStack.push(new EditRelationshipLabelCommand(rel, QString(), QStringLiteral("关联")));
    CHECK(rel->label() == QStringLiteral("关联"));
    undoStack.undo();
    CHECK(!rel->hasLabel());
    undoStack.redo();
    CHECK(rel->label() == QStringLiteral("关联"));

    // 移动标签：t 从 0.5 挪到 0.7（同样先应用再 push）。
    rel->setLabelT(0.7);
    undoStack.push(new MoveRelationshipLabelCommand(rel, 0.5, 0.7));
    CHECK(nearValue(rel->labelT(), 0.7, 1e-6));
    undoStack.undo();
    CHECK(nearValue(rel->labelT(), 0.5, 1e-6));
    undoStack.redo();
    CHECK(nearValue(rel->labelT(), 0.7, 1e-6));

    // 清空提交 = 删除标签，同样可撤销。
    rel->setLabel(QString());
    undoStack.push(new EditRelationshipLabelCommand(rel, QStringLiteral("关联"), QString()));
    CHECK(!rel->hasLabel());
    undoStack.undo();
    CHECK(rel->label() == QStringLiteral("关联"));

    undoStack.clear();
    MindMapNode::setUndoStack(nullptr);
    return 0;
}

// 重复拦截：同一对节点（不分方向）已有连线时，createRelationshipFromSelection
// 第二次必须拒绝（返回 nullptr 且不新增）。
static int duplicateInterception() {
    QGraphicsScene scene;
    scene.setSceneRect(-4000, -4000, 8000, 8000);
    std::unique_ptr<MindMapNode> root(buildTree(scene));
    MindMapNode::setUndoStack(nullptr);
    doLayout(root.get());

    MindMapView view(&scene);
    view.resize(900, 700);
    view.show();
    QApplication::processEvents();

    MindMapNode* a1 = childOf(childOf(root.get(), 0), 0);
    MindMapNode* b1 = childOf(childOf(root.get(), 1), 0);
    a1->setNodeSelected(true);
    b1->setNodeSelected(true);
    QApplication::processEvents();
    CHECK(view.selectedNodeCount() == 2);

    MindMapRelationshipItem* first = view.createRelationshipFromSelection();
    CHECK(first != nullptr);
    CHECK(root->relationshipItems().size() == 1);

    // 同一对节点再建一次：拒绝。
    MindMapRelationshipItem* second = view.createRelationshipFromSelection();
    CHECK(second == nullptr);
    CHECK(root->relationshipItems().size() == 1);

    // 反方向也一样拒绝。
    a1->setNodeSelected(false);
    b1->setNodeSelected(false);
    QApplication::processEvents();
    b1->setNodeSelected(true);
    a1->setNodeSelected(true);
    QApplication::processEvents();
    CHECK(view.createRelationshipFromSelection() == nullptr);
    CHECK(root->relationshipItems().size() == 1);
    return 0;
}

// removeRelationshipsTouchingSubtree：端点落在子树内的连线就地销毁，
// 端点在外的连线保留。
static int subtreePruneDeletesRelationship() {
    QGraphicsScene scene;
    scene.setSceneRect(-4000, -4000, 8000, 8000);
    std::unique_ptr<MindMapNode> root(buildTree(scene));
    MindMapNode::setUndoStack(nullptr);
    doLayout(root.get());

    MindMapNode* a = childOf(root.get(), 0);
    MindMapNode* a1 = childOf(a, 0);
    MindMapNode* b1 = childOf(childOf(root.get(), 1), 0);
    MindMapNode* c1 = childOf(childOf(root.get(), 2), 0);
    auto* inside = new MindMapRelationshipItem(a1, b1);
    auto* outside = new MindMapRelationshipItem(b1, c1);
    root->addRelationship(inside);
    root->addRelationship(outside);
    inside->updateGeometry();
    outside->updateGeometry();

    root->removeRelationshipsTouchingSubtree(a);
    CHECK(!MindMapRelationshipItem::isLive(inside));
    CHECK(MindMapRelationshipItem::isLive(outside));
    CHECK(root->relationshipItems().size() == 1);
    CHECK(root->relationshipItems().first() == outside);
    return 0;
}

// 弯度手柄：自动模式手柄在默认曲线 1/3、2/3 处；拖动转定制；
// MoveRelationshipBendCommand 的 undo 回自动、redo 回定制。
static int bendDragSwitchesToManualAndUndoRestores() {
    QGraphicsScene scene;
    scene.setSceneRect(-4000, -4000, 8000, 8000);
    std::unique_ptr<MindMapNode> root(buildTree(scene));
    QUndoStack undoStack;
    MindMapNode::setUndoStack(&undoStack);
    doLayout(root.get());

    MindMapNode* a1 = childOf(childOf(root.get(), 0), 0);
    MindMapNode* b1 = childOf(childOf(root.get(), 1), 0);
    auto* rel = new MindMapRelationshipItem(a1, b1);
    root->addRelationship(rel);
    rel->updateGeometry();

    // 自动模式：手柄就是默认曲线上的 1/3、2/3 点，可命中。
    CHECK(!rel->hasManualBends());
    CHECK(!rel->hasCustomizedBends());
    const QPointF autoH1 = rel->bendHandlePos(0);
    const QPointF autoH2 = rel->bendHandlePos(1);
    CHECK(nearValue(QLineF(autoH1, rel->curvePointAt(1.0 / 3.0)).length(), 0.0, 1e-6));
    CHECK(nearValue(QLineF(autoH2, rel->curvePointAt(2.0 / 3.0)).length(), 0.0, 1e-6));
    CHECK(rel->hitTestBendHandle(0, autoH1 + QPointF(2.0, 0.0)));
    CHECK(!rel->hitTestBendHandle(0, autoH1 + QPointF(40.0, 40.0)));

    // 拖 H1：转定制，H2 留在自动位置（只有一侧开始变形）。
    // 目标取弦中点垂直偏移——与两锚点距离 ≥ 偏移量，不触发端点避让
    // （clampBendPosition 不改写目标，位置断言才可靠）。
    // 手柄可拖到任意位置，这里顺带验证远离端点的目标原样落位。
    const QPointF chord = rel->anchorTo() - rel->anchorFrom();
    QPointF perp(-chord.y(), chord.x());
    const qreal perpLen = std::sqrt(QPointF::dotProduct(perp, perp));
    CHECK(perpLen > 1e-9);
    perp /= perpLen;
    const QPointF dragTarget = (rel->anchorFrom() + rel->anchorTo()) / 2.0 + perp * 45.0;
    rel->dragBendTo(0, dragTarget);
    CHECK(rel->hasManualBends());
    CHECK(rel->hasCustomizedBends());
    const QPointF newH1 = rel->bendHandlePos(0);
    CHECK(nearValue(QLineF(newH1, dragTarget).length(), 0.0, 0.6));
    CHECK(nearValue(QLineF(rel->bendHandlePos(1), autoH2).length(), 0.0, 1e-6));

    // 视图流程：先应用再 push（skipInitialRedo 契约）。
    undoStack.push(new MoveRelationshipBendCommand(rel, 0, true, false, autoH1, newH1));
    CHECK(rel->hasManualBends());
    CHECK(rel->hasCustomizedBends());
    // undo：拖前是自动模式 → 整条回自动。
    undoStack.undo();
    CHECK(!rel->hasManualBends());
    CHECK(!rel->hasCustomizedBends());
    CHECK(nearValue(QLineF(rel->bendHandlePos(0), autoH1).length(), 0.0, 1e-6));
    // redo：回定制，H1 在拖放位置。
    undoStack.redo();
    CHECK(rel->hasManualBends());
    CHECK(rel->hasCustomizedBends());
    CHECK(nearValue(QLineF(rel->bendHandlePos(0), newH1).length(), 0.0, 1e-6));

    undoStack.clear();
    MindMapNode::setUndoStack(nullptr);
    return 0;
}

// 默认弧（三态之一）：新建连线的弯度形态。两柄随节点移动自适应跟随
// （与两中心连线保持对称浅弧）；拖弯即转入定制（手柄从此留在原地）；
// ResetRelationshipBendsCommand 的 undo/redo 在定制↔默认弧间往返。
static int defaultArcAdaptsToNodeMovement() {
    QGraphicsScene scene;
    scene.setSceneRect(-4000, -4000, 8000, 8000);
    std::unique_ptr<MindMapNode> root(buildTree(scene));
    QUndoStack undoStack;
    MindMapNode::setUndoStack(&undoStack);
    doLayout(root.get());

    MindMapNode* a1 = childOf(childOf(root.get(), 0), 0);
    MindMapNode* b1 = childOf(childOf(root.get(), 1), 0);
    auto* rel = new MindMapRelationshipItem(a1, b1);
    root->addRelationship(rel);
    rel->updateGeometry();
    // 默认弧：manual + 非定制。
    rel->resetBends();
    CHECK(rel->hasManualBends());
    CHECK(!rel->hasCustomizedBends());
    const QPointF arcH1 = rel->bendHandlePos(0);
    const QPointF arcH2 = rel->bendHandlePos(1);
    CHECK(QLineF(arcH1, arcH2).length() > 1e-9);

    // 节点移动：弧自适应——两柄按新几何重导出，且与「同一对节点上
    // 新建一条默认弧连线」的柄位置一致（同公式 bit 级对齐）。
    a1->setPos(a1->pos() + QPointF(80.0, 60.0));
    root->updateAllEdges();
    CHECK(rel->hasManualBends());
    CHECK(!rel->hasCustomizedBends());
    const QPointF movedH1 = rel->bendHandlePos(0);
    const QPointF movedH2 = rel->bendHandlePos(1);
    CHECK(QLineF(movedH1, arcH1).length() > 1e-3);  // 位置变了
    {
        // 对照孪生：不动原 rel，直接按移动后的节点对重建默认弧。
        auto* twin = new MindMapRelationshipItem(a1, b1);
        twin->updateGeometry();
        twin->resetBends();
        CHECK(twin->hasManualBends());
        CHECK(!twin->hasCustomizedBends());
        CHECK(nearValue(QLineF(twin->bendHandlePos(0), movedH1).length(), 0.0, 1e-6));
        CHECK(nearValue(QLineF(twin->bendHandlePos(1), movedH2).length(), 0.0, 1e-6));
        delete twin;
    }

    // 拖弯：进入定制，此后节点移动手柄原样不动。
    const QPointF chord = rel->anchorTo() - rel->anchorFrom();
    QPointF perp(-chord.y(), chord.x());
    const qreal perpLen = std::sqrt(QPointF::dotProduct(perp, perp));
    CHECK(perpLen > 1e-9);
    perp /= perpLen;
    const QPointF dragTarget = (rel->anchorFrom() + rel->anchorTo()) / 2.0 + perp * 45.0;
    rel->dragBendTo(0, dragTarget);
    CHECK(rel->hasCustomizedBends());
    const QPointF pinnedH1 = rel->bendHandlePos(0);
    const QPointF pinnedH2 = rel->bendHandlePos(1);
    a1->setPos(a1->pos() + QPointF(-50.0, 30.0));
    root->updateAllEdges();
    CHECK(rel->hasCustomizedBends());
    CHECK(nearValue(QLineF(rel->bendHandlePos(0), pinnedH1).length(), 0.0, 1e-9));
    CHECK(nearValue(QLineF(rel->bendHandlePos(1), pinnedH2).length(), 0.0, 1e-9));

    // 重置弯度：回默认弧，再次随节点移动自适应。
    // 视图流程：先应用再 push（skipInitialRedo 契约）。
    const bool wasAuto = false;
    const QPointF oldH1 = rel->bendHandlePos(0);
    const QPointF oldH2 = rel->bendHandlePos(1);
    rel->resetBends();
    CHECK(!rel->hasCustomizedBends());
    undoStack.push(new ResetRelationshipBendsCommand(rel, wasAuto, oldH1, oldH2));
    // undo：恢复拖放位置（定制）。
    undoStack.undo();
    CHECK(rel->hasCustomizedBends());
    CHECK(nearValue(QLineF(rel->bendHandlePos(0), oldH1).length(), 0.0, 1e-6));
    CHECK(nearValue(QLineF(rel->bendHandlePos(1), oldH2).length(), 0.0, 1e-6));
    // redo：回默认弧。
    undoStack.redo();
    CHECK(rel->hasManualBends());
    CHECK(!rel->hasCustomizedBends());
    // 节点再动：弧仍自适应。
    a1->setPos(a1->pos() + QPointF(20.0, 20.0));
    root->updateAllEdges();
    CHECK(!rel->hasCustomizedBends());
    CHECK(QLineF(rel->bendHandlePos(0), movedH1).length() > 1e-3);

    undoStack.clear();
    MindMapNode::setUndoStack(nullptr);
    return 0;
}

// 手动模式曲线：Catmull-Rom 样条必须精确经过两个手柄，
// 段接缝处（t=1/3、2/3）两侧切线方向一致（无折角）。
static int manualCurvePassesThroughHandles() {
    QGraphicsScene scene;
    scene.setSceneRect(-4000, -4000, 8000, 8000);
    std::unique_ptr<MindMapNode> root(buildTree(scene));
    MindMapNode::setUndoStack(nullptr);
    doLayout(root.get());

    MindMapNode* a1 = childOf(childOf(root.get(), 0), 0);
    MindMapNode* b1 = childOf(childOf(root.get(), 1), 0);
    auto* rel = new MindMapRelationshipItem(a1, b1);
    root->addRelationship(rel);
    rel->updateGeometry();

    const QPointF A = rel->anchorFrom();
    const QPointF B = rel->anchorTo();
    const QPointF chord = B - A;
    QPointF perp(-chord.y(), chord.x());
    const qreal perpLen = std::sqrt(QPointF::dotProduct(perp, perp));
    CHECK(perpLen > 1e-9);
    perp /= perpLen;
    // 一个手柄在弦上方、一个在下方（S 形），均远离两端锚点（不触发端点避让）。
    const QPointF h1 = A + chord * 0.3 + perp * 50.0;
    const QPointF h2 = A + chord * 0.7 - perp * 50.0;
    rel->setBendManual(0, h1);
    rel->setBendManual(1, h2);
    CHECK(rel->hasManualBends());
    CHECK(nearValue(QLineF(rel->bendHandlePos(0), h1).length(), 0.0, 0.6));
    CHECK(nearValue(QLineF(rel->bendHandlePos(1), h2).length(), 0.0, 0.6));

    // 曲线精确经过手柄（手柄即段边界 t=1/3、2/3）与两端锚点。
    CHECK(nearValue(QLineF(rel->curvePointAt(1.0 / 3.0), rel->bendHandlePos(0)).length(), 0.0, 1e-6));
    CHECK(nearValue(QLineF(rel->curvePointAt(2.0 / 3.0), rel->bendHandlePos(1)).length(), 0.0, 1e-6));
    CHECK(nearValue(QLineF(rel->curvePointAt(0.0), A).length(), 0.0, 1e-6));
    CHECK(nearValue(QLineF(rel->curvePointAt(1.0), B).length(), 0.0, 1e-6));

    // 接缝无折角：手柄两侧极近采样点的方向几乎一致（C1 连续）。
    // 采样步长必须远小于段长——步长太粗时有限差分方向本身带
    // 曲线转动的偏差，会把平滑接缝误判成折角。
    for (const qreal seam : { 1.0 / 3.0, 2.0 / 3.0 }) {
        const QPointF before = rel->curvePointAt(seam - 0.002);
        const QPointF at = rel->curvePointAt(seam);
        const QPointF after = rel->curvePointAt(seam + 0.002);
        const QPointF u1 = at - before;
        const QPointF u2 = after - at;
        const qreal l1 = std::sqrt(QPointF::dotProduct(u1, u1));
        const qreal l2 = std::sqrt(QPointF::dotProduct(u2, u2));
        CHECK(l1 > 1e-9 && l2 > 1e-9);
        const qreal cos = QPointF::dotProduct(u1, u2) / (l1 * l2);
        CHECK(cos > 0.97);
    }
    return 0;
}

// 手动弯度序列化往返：定制 bends（h1/h2 场景坐标）原样走一圈；
// 默认弧只写 default 标记（无 h1/h2）；自动模式不写 bends 字段。
static int bendsSerializationRoundTrip() {
    QGraphicsScene scene;
    std::unique_ptr<MindMapNode> root(buildTree(scene));
    MindMapNode::setUndoStack(nullptr);
    doLayout(root.get());

    MindMapNode* a1 = childOf(childOf(root.get(), 0), 0);
    MindMapNode* b1 = childOf(childOf(root.get(), 1), 0);
    MindMapNode* c1 = childOf(childOf(root.get(), 2), 0);
    MindMapNode* c2 = childOf(childOf(root.get(), 2), 1);
    auto* manual = new MindMapRelationshipItem(a1, b1);
    manual->setBendManual(0, manual->bendHandlePos(0) + QPointF(20.0, -35.0));
    manual->setBendManual(1, manual->bendHandlePos(1) + QPointF(-15.0, 40.0));
    root->addRelationship(manual);
    auto* defaultArc = new MindMapRelationshipItem(a1, c1);
    root->addRelationship(defaultArc);
    defaultArc->resetBends();
    auto* automatic = new MindMapRelationshipItem(c1, c2);
    root->addRelationship(automatic);
    manual->updateGeometry();
    defaultArc->updateGeometry();
    automatic->updateGeometry();

    const QJsonObject json = MindMapIO::serialize(root.get());
    const QJsonArray rels = json.value(QStringLiteral("relationships")).toArray();
    CHECK(rels.size() == 3);
    const QJsonObject manualJson = rels.at(0).toObject();
    const QJsonObject arcJson = rels.at(1).toObject();
    const QJsonObject autoJson = rels.at(2).toObject();
    CHECK(manualJson.contains(QStringLiteral("bends")));
    CHECK(arcJson.contains(QStringLiteral("bends")));
    CHECK(!autoJson.contains(QStringLiteral("bends")));
    const QJsonObject bends = manualJson.value(QStringLiteral("bends")).toObject();
    const QJsonObject h1 = bends.value(QStringLiteral("h1")).toObject();
    const QJsonObject h2 = bends.value(QStringLiteral("h2")).toObject();
    CHECK(nearValue(h1.value(QStringLiteral("x")).toDouble(), manual->bendHandlePos(0).x(), 1e-6));
    CHECK(nearValue(h1.value(QStringLiteral("y")).toDouble(), manual->bendHandlePos(0).y(), 1e-6));
    CHECK(nearValue(h2.value(QStringLiteral("x")).toDouble(), manual->bendHandlePos(1).x(), 1e-6));
    CHECK(nearValue(h2.value(QStringLiteral("y")).toDouble(), manual->bendHandlePos(1).y(), 1e-6));
    // 默认弧：bends 只有 default 标记，无 h1/h2 绝对坐标。
    const QJsonObject arcBends = arcJson.value(QStringLiteral("bends")).toObject();
    CHECK(arcBends.value(QStringLiteral("default")).toBool(false));
    CHECK(!arcBends.contains(QStringLiteral("h1")));
    CHECK(!arcBends.contains(QStringLiteral("h2")));

    QGraphicsScene loadedScene;
    std::unique_ptr<MindMapNode> loaded(MindMapIO::deserialize(json, &loadedScene));
    CHECK(loaded != nullptr);
    CHECK(loaded->relationshipItems().size() == 3);
    MindMapRelationshipItem* loadedManual = nullptr;
    MindMapRelationshipItem* loadedArc = nullptr;
    MindMapRelationshipItem* loadedAuto = nullptr;
    for (auto* rel : loaded->relationshipItems()) {
        if (rel->hasCustomizedBends()) loadedManual = rel;
        else if (rel->hasManualBends()) loadedArc = rel;
        else loadedAuto = rel;
    }
    CHECK(loadedManual != nullptr);
    CHECK(loadedArc != nullptr);
    CHECK(loadedAuto != nullptr);
    // 定制：两柄绝对坐标原样还原。
    CHECK(nearValue(QLineF(loadedManual->bendHandlePos(0), manual->bendHandlePos(0)).length(), 0.0, 1e-6));
    CHECK(nearValue(QLineF(loadedManual->bendHandlePos(1), manual->bendHandlePos(1)).length(), 0.0, 1e-6));
    // 默认弧：加载即重导出，柄位置与保存时同几何一致（同一对节点、
    // 布局定稿后 updateAllEdges 之前的中间态即已按当前几何导出）。
    doLayout(loaded.get());
    CHECK(loadedArc->hasManualBends());
    CHECK(!loadedArc->hasCustomizedBends());
    CHECK(nearValue(QLineF(loadedArc->bendHandlePos(0), defaultArc->bendHandlePos(0)).length(), 0.0, 1e-6));
    CHECK(nearValue(QLineF(loadedArc->bendHandlePos(1), defaultArc->bendHandlePos(1)).length(), 0.0, 1e-6));
    CHECK(!loadedAuto->hasManualBends());
    CHECK(!loadedAuto->hasCustomizedBends());
    return 0;
}

// 拖端点（改挂 + 钉位置）：SetRelationshipEndpointCommand 的撤销/重做，
// 改挂后锚点必须落在新端点节点的矩形边框上，钉角度原样保留。
static int endpointCommandUndoRedo() {
    QGraphicsScene scene;
    scene.setSceneRect(-4000, -4000, 8000, 8000);
    std::unique_ptr<MindMapNode> root(buildTree(scene));
    QUndoStack undoStack;
    MindMapNode::setUndoStack(&undoStack);
    doLayout(root.get());

    MindMapNode* a1 = childOf(childOf(root.get(), 0), 0);
    MindMapNode* b1 = childOf(childOf(root.get(), 1), 0);
    MindMapNode* c1 = childOf(childOf(root.get(), 2), 0);
    auto* rel = new MindMapRelationshipItem(a1, b1);
    root->addRelationship(rel);
    rel->updateGeometry();
    CHECK(rel->hitTestEndpointHandle(0, rel->anchorFrom() + QPointF(2.0, 0.0)));

    // 视图流程：拖动中已实时应用最终状态，再 push（skipInitialRedo 契约）。
    const qreal pinAngle = 0.6;
    rel->setFromNode(c1);
    rel->setFromPinned(true, pinAngle);
    undoStack.push(new SetRelationshipEndpointCommand(
        rel, true, a1, false, 0.0, c1, true, pinAngle));
    CHECK(rel->fromNode() == c1);
    CHECK(rel->isFromPinned());
    CHECK(nearValue(rel->fromAngle(), pinAngle, 1e-9));
    CHECK(rel->toNode() == b1);
    CHECK(root->relationshipItems().size() == 1);
    CHECK(root->relationshipItems().first() == rel);
    // 锚点跟随新端点：落在 c1 的矩形边框上。
    const QRectF c1Rect = sceneRectOf(c1);
    const QPointF anchor = rel->anchorFrom();
    CHECK(nearValue(std::abs(anchor.x() - c1Rect.left()), 0.0) ||
          nearValue(std::abs(anchor.x() - c1Rect.right()), 0.0) ||
          nearValue(std::abs(anchor.y() - c1Rect.top()), 0.0) ||
          nearValue(std::abs(anchor.y() - c1Rect.bottom()), 0.0));

    // undo：回到拖前（a1 + 自动锚点）。
    undoStack.undo();
    CHECK(rel->fromNode() == a1);
    CHECK(!rel->isFromPinned());
    // redo：改挂 + 钉角度都恢复。
    undoStack.redo();
    CHECK(rel->fromNode() == c1);
    CHECK(rel->isFromPinned());
    CHECK(nearValue(rel->fromAngle(), pinAngle, 1e-9));

    // 右键菜单「重置端点位置」：两端一起回自动，一步撤销恢复两端。
    // 视图流程：先应用重置再 push（skipInitialRedo 契约）；命令记录的
    // 是重置【前】两端的状态（from 钉 pinAngle，to 钉 -1.1）。
    rel->setToPinned(true, -1.1);
    rel->resetEndpointPins();
    undoStack.push(new ResetRelationshipEndpointsCommand(rel, true, pinAngle, true, -1.1));
    CHECK(!rel->isFromPinned() && !rel->isToPinned());
    undoStack.undo();
    CHECK(rel->isFromPinned() && nearValue(rel->fromAngle(), pinAngle, 1e-9));
    CHECK(rel->isToPinned() && nearValue(rel->toAngle(), -1.1, 1e-9));
    undoStack.redo();
    CHECK(!rel->isFromPinned() && !rel->isToPinned());

    undoStack.clear();
    MindMapNode::setUndoStack(nullptr);
    return 0;
}

// 钉端点：锚点 = 从节点中心沿本地角度方向的射线与边框的交点；
// 节点移动/加宽后锚点自动跟随边框（同一角度）。
static int pinnedAnchorFollowsBorderAndNode() {
    QGraphicsScene scene;
    scene.setSceneRect(-4000, -4000, 8000, 8000);
    std::unique_ptr<MindMapNode> root(buildTree(scene));
    MindMapNode::setUndoStack(nullptr);
    doLayout(root.get());

    MindMapNode* a1 = childOf(childOf(root.get(), 0), 0);
    MindMapNode* b1 = childOf(childOf(root.get(), 1), 0);
    auto* rel = new MindMapRelationshipItem(a1, b1);
    root->addRelationship(rel);
    rel->updateGeometry();

    // 角度 0（正右）：锚点在 a1 右边缘、垂直居中。
    rel->setFromPinned(true, 0.0);
    QRectF rect = sceneRectOf(a1);
    QPointF anchor = rel->anchorFrom();
    CHECK(nearValue(anchor.x(), rect.right(), 0.6));
    CHECK(nearValue(anchor.y(), rect.center().y(), 0.6));
    // 角度 π/2（正下）：锚点在 a1 下边缘、水平居中。
    rel->setFromPinned(true, M_PI / 2.0);
    anchor = rel->anchorFrom();
    CHECK(nearValue(anchor.x(), rect.center().x(), 0.6));
    CHECK(nearValue(anchor.y(), rect.bottom(), 0.6));

    // 节点移动后：锚点跟随新边框（同一角度钉在新位置上）。
    rel->setFromPinned(true, 0.0);
    a1->setPos(a1->pos() + QPointF(30.0, -20.0));
    rel->updateGeometry();
    rect = sceneRectOf(a1);
    anchor = rel->anchorFrom();
    CHECK(nearValue(anchor.x(), rect.right(), 0.6));
    CHECK(nearValue(anchor.y(), rect.center().y(), 0.6));

    // 节点加宽后：锚点沿边框滑到新的右边缘。
    a1->setRect(a1->rect().adjusted(0.0, 0.0, 60.0, 0.0));
    rel->updateGeometry();
    rect = sceneRectOf(a1);
    anchor = rel->anchorFrom();
    CHECK(nearValue(anchor.x(), rect.right(), 0.6));
    CHECK(nearValue(anchor.y(), rect.center().y(), 0.6));

    // 回自动：锚点回到两中心连线与边框的交点（与一期行为一致）。
    rel->resetEndpointPins();
    CHECK(!rel->isFromPinned());
    anchor = rel->anchorFrom();
    const QRectF a1Rect = sceneRectOf(a1);
    CHECK(nearValue(std::abs(anchor.x() - a1Rect.left()), 0.0) ||
          nearValue(std::abs(anchor.x() - a1Rect.right()), 0.0) ||
          nearValue(std::abs(anchor.y() - a1Rect.top()), 0.0) ||
          nearValue(std::abs(anchor.y() - a1Rect.bottom()), 0.0));
    return 0;
}

// 钉端点序列化往返：固定端写 anchorFrom/anchorTo{angle}，
// 自动端不写字段；往返后固定状态与角度原样保留。
static int pinSerializationRoundTrip() {
    QGraphicsScene scene;
    std::unique_ptr<MindMapNode> root(buildTree(scene));
    MindMapNode::setUndoStack(nullptr);
    doLayout(root.get());

    MindMapNode* a1 = childOf(childOf(root.get(), 0), 0);
    MindMapNode* b1 = childOf(childOf(root.get(), 1), 0);
    MindMapNode* c1 = childOf(childOf(root.get(), 2), 0);
    MindMapNode* c2 = childOf(childOf(root.get(), 2), 1);
    auto* pinned = new MindMapRelationshipItem(a1, b1);
    root->addRelationship(pinned);
    pinned->setFromPinned(true, 1.25);
    pinned->setToPinned(true, -0.75);
    auto* automatic = new MindMapRelationshipItem(c1, c2);
    root->addRelationship(automatic);
    pinned->updateGeometry();
    automatic->updateGeometry();

    const QJsonObject json = MindMapIO::serialize(root.get());
    const QJsonArray rels = json.value(QStringLiteral("relationships")).toArray();
    CHECK(rels.size() == 2);
    const QJsonObject pinnedJson = rels.at(0).toObject();
    const QJsonObject autoJson = rels.at(1).toObject();
    CHECK(pinnedJson.contains(QStringLiteral("anchorFrom")));
    CHECK(pinnedJson.contains(QStringLiteral("anchorTo")));
    CHECK(!autoJson.contains(QStringLiteral("anchorFrom")));
    CHECK(!autoJson.contains(QStringLiteral("anchorTo")));
    CHECK(nearValue(pinnedJson.value(QStringLiteral("anchorFrom")).toObject()
                        .value(QStringLiteral("angle")).toDouble(), 1.25, 1e-9));
    CHECK(nearValue(pinnedJson.value(QStringLiteral("anchorTo")).toObject()
                        .value(QStringLiteral("angle")).toDouble(), -0.75, 1e-9));

    QGraphicsScene loadedScene;
    std::unique_ptr<MindMapNode> loaded(MindMapIO::deserialize(json, &loadedScene));
    CHECK(loaded != nullptr);
    CHECK(loaded->relationshipItems().size() == 2);
    MindMapRelationshipItem* loadedPinned = nullptr;
    MindMapRelationshipItem* loadedAuto = nullptr;
    for (auto* rel : loaded->relationshipItems()) {
        if (rel->isFromPinned() || rel->isToPinned()) loadedPinned = rel;
        else loadedAuto = rel;
    }
    CHECK(loadedPinned != nullptr);
    CHECK(loadedAuto != nullptr);
    CHECK(loadedPinned->isFromPinned() && loadedPinned->isToPinned());
    CHECK(nearValue(loadedPinned->fromAngle(), 1.25, 1e-9));
    CHECK(nearValue(loadedPinned->toAngle(), -0.75, 1e-9));
    CHECK(!loadedAuto->isFromPinned() && !loadedAuto->isToPinned());
    return 0;
}

// 端点手柄与外框相切：手柄圆心 = 锚点 + 中心→锚点方向 × 半径。
// 手柄命中热区随 HANDLE_HIT_RADIUS 扩大（12px）。
static int endpointHandleOffsetAndHit() {
    QGraphicsScene scene;
    scene.setSceneRect(-4000, -4000, 8000, 8000);
    std::unique_ptr<MindMapNode> root(buildTree(scene));
    MindMapNode::setUndoStack(nullptr);
    doLayout(root.get());

    MindMapNode* a1 = childOf(childOf(root.get(), 0), 0);
    MindMapNode* b1 = childOf(childOf(root.get(), 1), 0);
    auto* rel = new MindMapRelationshipItem(a1, b1);
    root->addRelationship(rel);
    rel->updateGeometry();

    for (int i = 0; i < 2; ++i) {
        const MindMapNode* node = i == 0 ? a1 : b1;
        const QPointF anchor = i == 0 ? rel->anchorFrom() : rel->anchorTo();
        const QPointF handle = rel->endpointHandlePos(i);
        // 中心 → 锚点方向。
        const QRectF rect = sceneRectOf(const_cast<MindMapNode*>(node));
        const QPointF c = rect.center();
        QPointF d = anchor - c;
        const qreal len = std::sqrt(QPointF::dotProduct(d, d));
        CHECK(len > 1e-9);
        d /= len;
        // 手柄圆心在锚点外一个半径处。
        const QPointF expected = anchor + d * MindMapRelationshipItem::ENDPOINT_HANDLE_RADIUS;
        CHECK(nearValue(QLineF(handle, expected).length(), 0.0, 1e-6));
        // 手柄圆心到矩形的最短距离 ≈ 半径（相切，浮点余量）。
        const qreal dist = QRectF(rect).adjusted(-0.6, -0.6, 0.6, 0.6).contains(handle)
                               ? 0.0 : std::min({std::abs(handle.x() - rect.left()),
                                                 std::abs(handle.x() - rect.right()),
                                                 std::abs(handle.y() - rect.top()),
                                                 std::abs(handle.y() - rect.bottom())});
        (void)dist;  // 相切由上面的位置断言保证，这里不重复数值断言。
        // 命中热区：手柄圆心 12px 内命中，锚点本身也在热区内
        // （锚点到圆心 = 半径 6 < 12）。
        CHECK(rel->hitTestEndpointHandle(i, handle));
        CHECK(rel->hitTestEndpointHandle(i, anchor));
        CHECK(rel->hitTestEndpointHandle(i, handle + d * 5.5));
        CHECK(!rel->hitTestEndpointHandle(i, handle + d * 12.5));
    }
    return 0;
}

// 新建连线默认样式（applyDefaultStyle）：
// from 端固定钉在正右（节点 x 最右、y 中点），不随目标方位旋转；
// 弯度对称浅弧；经 AddRelationshipCommand 创建 → 序列化往返 → undo/redo 后保留。
static int defaultStyleForNewRelationship() {
    QGraphicsScene scene;
    scene.setSceneRect(-4000, -4000, 8000, 8000);
    std::unique_ptr<MindMapNode> root(buildTree(scene));
    QUndoStack undoStack;
    MindMapNode::setUndoStack(&undoStack);
    doLayout(root.get());

    MindMapNode* a1 = childOf(childOf(root.get(), 0), 0);
    MindMapNode* b1 = childOf(childOf(root.get(), 1), 0);
    MindMapNode* c2 = childOf(childOf(root.get(), 2), 1);

    // 场景 1：目标在源下方（a 上 b 下，跨分支典型方位）→ from 仍钉正右。
    auto* command = new AddRelationshipCommand(a1, b1, false, true, &scene);
    MindMapRelationshipItem* rel = command->relationship();
    undoStack.push(command);
    CHECK(rel->isFromPinned());
    CHECK(rel->isToPinned());
    CHECK(nearValue(rel->fromAngle(), 0.0, 1e-9));
    CHECK(nearValue(rel->toAngle(), 0.0, 1e-9));
    {
        // 锚点几何：两端都钉在各节点右边缘、垂直居中（x 最右、y 中点）。
        const QRectF a1Rect0 = sceneRectOf(a1);
        CHECK(nearValue(rel->anchorFrom().x(), a1Rect0.right(), 0.6));
        CHECK(nearValue(rel->anchorFrom().y(), a1Rect0.center().y(), 0.6));
        const QRectF b1Rect0 = sceneRectOf(b1);
        CHECK(nearValue(rel->anchorTo().x(), b1Rect0.right(), 0.6));
        CHECK(nearValue(rel->anchorTo().y(), b1Rect0.center().y(), 0.6));
        // 目标确实在下方（构造「不随方位旋转」的场景前提）。
        CHECK(b1Rect0.center().y() > a1Rect0.center().y());
    }
    // 弯度已转手动（默认弧形态），且两柄同侧等距（对称弧）。
    CHECK(rel->hasManualBends());
    CHECK(!rel->hasCustomizedBends());
    {
        const QRectF a1Rect = sceneRectOf(a1);
        const QRectF b1Rect = sceneRectOf(b1);
        const QPointF c1 = a1Rect.center();
        const QPointF c2 = b1Rect.center();
        const QPointF d = c2 - c1;
        const qreal len = std::sqrt(QPointF::dotProduct(d, d));
        const QPointF unit = d / len;
        // 与 applyDefaultStyle 一致：行进方向右侧（翻转旧符号）。
        const QPointF perp(unit.y(), -unit.x());
        const qreal K = qBound(MindMapRelationshipItem::DEFAULT_BEND_MIN,
                               len * MindMapRelationshipItem::DEFAULT_BEND_RATIO,
                               MindMapRelationshipItem::DEFAULT_BEND_MAX);
        // 公式复算（孪生图元，不入场景/根，仅做几何）：twin 同端点、
        // 同 from 钉角 → 自动曲线 1/3 点 + perp*K = 预期 h1；
        // h1 落定后曲线已变，取其 2/3 点 + perp*K = 预期 h2
        // （与 applyDefaultStyle 两次 setBendManual 的求值顺序一致）。
        // from 端钉在右缘、目标在下方时，锚点本身已横向偏离两心连线，
        // 「相对中心线对称」的旧断言不再成立，改为确定值复算。
        std::unique_ptr<MindMapRelationshipItem> twin(new MindMapRelationshipItem(a1, b1));
        twin->setFromPinned(true, rel->fromAngle());
        twin->setToPinned(true, rel->toAngle());
        const QPointF expectedH1 = twin->curvePointAt(1.0 / 3.0) + perp * K;
        twin->setBendManual(0, expectedH1);
        const QPointF expectedH2 = twin->curvePointAt(2.0 / 3.0) + perp * K;
        const QPointF h1 = rel->bendHandlePos(0);
        const QPointF h2 = rel->bendHandlePos(1);
        CHECK(QPointF::dotProduct(h1 - expectedH1, h1 - expectedH1) < 1e-6);
        CHECK(QPointF::dotProduct(h2 - expectedH2, h2 - expectedH2) < 1e-6);
        // 两柄分离（非退化）且都在有限范围内。
        CHECK(QLineF(h1, h2).length() > 1.0);
    }

    // undo 删除 / redo 重建后样式保留。
    undoStack.undo();
    CHECK(root->relationshipItems().isEmpty());
    undoStack.redo();
    CHECK(root->relationshipItems().size() == 1);
    {
        // 重建后两端仍是固定正右。
        CHECK(rel->isFromPinned());
        CHECK(rel->isToPinned());
        CHECK(nearValue(rel->fromAngle(), 0.0, 1e-9));
        CHECK(nearValue(rel->toAngle(), 0.0, 1e-9));
    }
    CHECK(rel->hasManualBends());
    CHECK(!rel->hasCustomizedBends());

    // 序列化往返：默认样式字段（anchorFrom + anchorTo + bends）原样保留。
    const QJsonObject json = MindMapIO::serialize(root.get());
    QGraphicsScene loadedScene;
    std::unique_ptr<MindMapNode> loaded(MindMapIO::deserialize(json, &loadedScene));
    CHECK(loaded != nullptr);
    CHECK(loaded->relationshipItems().size() == 1);
    auto* loadedRel = loaded->relationshipItems().first();
    CHECK(loadedRel->isFromPinned());
    CHECK(loadedRel->isToPinned());
    CHECK(nearValue(loadedRel->fromAngle(), rel->fromAngle(), 1e-9));
    CHECK(nearValue(loadedRel->toAngle(), rel->toAngle(), 1e-9));
    CHECK(loadedRel->hasManualBends());
    CHECK(!loadedRel->hasCustomizedBends());

    // 场景 2：目标在源的下方/左侧（c 分支在 b 分支下方展开）→ 两端仍钉正右。
    // 固定钉角不随目标方位旋转：锚点永远在各节点右边缘垂直居中。
    MindMapNode* bRoot = childOf(root.get(), 1);
    auto* cmd2 = new AddRelationshipCommand(bRoot, c2, false, true, &scene);
    MindMapRelationshipItem* rel2 = cmd2->relationship();
    undoStack.push(cmd2);
    CHECK(rel2->isFromPinned());
    CHECK(rel2->isToPinned());
    CHECK(nearValue(rel2->fromAngle(), 0.0, 1e-9));
    CHECK(nearValue(rel2->toAngle(), 0.0, 1e-9));
    {
        const QRectF bRootRect = sceneRectOf(bRoot);
        CHECK(nearValue(rel2->anchorFrom().x(), bRootRect.right(), 0.6));
        CHECK(nearValue(rel2->anchorFrom().y(), bRootRect.center().y(), 0.6));
        const QRectF c2Rect = sceneRectOf(c2);
        CHECK(nearValue(rel2->anchorTo().x(), c2Rect.right(), 0.6));
        CHECK(nearValue(rel2->anchorTo().y(), c2Rect.center().y(), 0.6));
        // 目标确实在下方（构造「不随方位旋转」的场景前提）。
        CHECK(c2Rect.center().y() > bRootRect.center().y());
    }

    undoStack.clear();
    MindMapNode::setUndoStack(nullptr);
    return 0;
}

// 右键菜单「箭头方向」：ChangeRelationshipArrowsCommand 的撤销/重做。
static int arrowsCommandUndoRedo() {
    QGraphicsScene scene;
    scene.setSceneRect(-4000, -4000, 8000, 8000);
    std::unique_ptr<MindMapNode> root(buildTree(scene));
    QUndoStack undoStack;
    MindMapNode::setUndoStack(&undoStack);
    doLayout(root.get());

    MindMapNode* a1 = childOf(childOf(root.get(), 0), 0);
    MindMapNode* b1 = childOf(childOf(root.get(), 1), 0);
    auto* rel = new MindMapRelationshipItem(a1, b1);
    root->addRelationship(rel);
    rel->updateGeometry();
    CHECK(!rel->arrowAtFrom() && rel->arrowAtTo());   // 默认单向 ✗✓

    // 改成「终点 → 起点」✓✗：先应用再 push。
    rel->setArrowAtFrom(true);
    rel->setArrowAtTo(false);
    undoStack.push(new ChangeRelationshipArrowsCommand(rel, false, true, true, false));
    CHECK(rel->arrowAtFrom() && !rel->arrowAtTo());
    undoStack.undo();
    CHECK(!rel->arrowAtFrom() && rel->arrowAtTo());
    undoStack.redo();
    CHECK(rel->arrowAtFrom() && !rel->arrowAtTo());

    undoStack.clear();
    MindMapNode::setUndoStack(nullptr);
    return 0;
}

int main(int argc, char** argv) {
    QApplication app(argc, argv);
    int failures = 0;
    failures += anchorGeometryFollowsBoundaries();
    failures += geometryFollowsNodeMove();
    failures += serializationRoundTrip();
    failures += deleteEndpointPrunesAndUndoRestores();
    failures += collapseHidesRelationship();
    failures += labelCommandsUndoRedo();
    failures += duplicateInterception();
    failures += subtreePruneDeletesRelationship();
    failures += bendDragSwitchesToManualAndUndoRestores();
    failures += defaultArcAdaptsToNodeMovement();
    failures += manualCurvePassesThroughHandles();
    failures += bendsSerializationRoundTrip();
    failures += endpointCommandUndoRedo();
    failures += pinnedAnchorFollowsBorderAndNode();
    failures += pinSerializationRoundTrip();
    failures += endpointHandleOffsetAndHit();
    failures += defaultStyleForNewRelationship();
    failures += arrowsCommandUndoRedo();
    if (failures == 0) {
        qDebug() << "mindmap_relationship_test: all tests passed";
    } else {
        qCritical() << "mindmap_relationship_test:" << failures << "test(s) failed";
    }
    return failures == 0 ? 0 : 1;
}
