#include "../MindMapSummaryItem.h"
#include "../MindMapNode.h"
#include "../MindMapIO.h"
#include "../MindMapCommands.h"
#include "../MindMapView.h"
#include <QApplication>
#include <QGraphicsScene>
#include <QJsonArray>
#include <QJsonObject>
#include <QDebug>
#include <QMouseEvent>
#include <cmath>
#include <memory>

#define CHECK(condition) do { if (!(condition)) { qCritical() << "Failed at" << __LINE__ << #condition; return 1; } } while (false)

// 概要的几何全部是场景坐标，比较时给一点浮点余量。
static bool nearValue(qreal a, qreal b, qreal tolerance = 0.6) {
    return std::abs(a - b) <= tolerance;
}

// 造一棵「根 + 四个兄弟，前三个带子孙」的树：兄弟多、子孙宽窄不同，
// 才能验证作用框右边界取的是区间内子树的最右端而不是端点自身。
// 所有节点都要进场景——选中态、命中和几何都以场景为坐标系。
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

// 规范布局：与 MindMapCommands.cpp 的 relayout() 同序，末尾补概要几何。
static void doLayout(MindMapNode* root) {
    root->clearEdges();
    root->layoutTree(0, 0);
    root->adjustLayout();
    root->updateAllSummaryGeometry();
    root->updateAllEdges();
}

// 区间内某棵子树在场景里的上下极值（含自身），与实现里的 topicVerticalExtent 对应。
static void subtreeExtent(MindMapNode* node, qreal* top, qreal* bottom) {
    const QRectF r = sceneRectOf(node);
    *top = qMin(*top, r.top());
    *bottom = qMax(*bottom, r.bottom());
    for (auto* child : node->childNodes()) subtreeExtent(child, top, bottom);
}

// 作用框的上下边界必须包住「区间内每个节点连同它整棵子树」，右边界取区间内
// 子树最右端；概要节点自己站在大括号横线右端、垂直居中于作用框。
static int coverBoxFollowsEndpoints() {
    QGraphicsScene scene;
    scene.setSceneRect(-4000, -4000, 8000, 8000);
    std::unique_ptr<MindMapNode> root(buildTree(scene));
    MindMapNode::setUndoStack(nullptr);

    // 根节点的前两个兄弟 a、b（下标 0..1）。
    auto* summary = new MindMapNode(QString());
    root->addSummary(summary, 0, 1);
    scene.addItem(summary);
    doLayout(root.get());

    const auto siblings = root->childNodes();
    const QRectF firstRect = sceneRectOf(siblings.at(0));
    const QRectF lastRect = sceneRectOf(siblings.at(1));

    CHECK(summary->summaryItem() != nullptr);
    const QRectF box = summary->summaryItem()->coverBox();

    // 上下边界要跟着子树走：a 有 a1/a2、b 有 b1，只贴端点矩形是不够的。
    qreal expectTop = firstRect.top();
    qreal expectBottom = firstRect.bottom();
    qreal expectLeft = firstRect.left();
    for (int i = 0; i <= 1; ++i) {
        subtreeExtent(siblings.at(i), &expectTop, &expectBottom);
        expectLeft = qMin(expectLeft, sceneRectOf(siblings.at(i)).left());
    }
    CHECK(nearValue(box.top(), expectTop - MindMapSummaryItem::BOX_PAD));
    CHECK(nearValue(box.bottom(), expectBottom + MindMapSummaryItem::BOX_PAD));
    CHECK(nearValue(box.left(), expectLeft - MindMapSummaryItem::BOX_PAD));

    // 右边界 = 区间内子树最右端（a 有 a1/a2，比 b 更右）。
    qreal expectedRight = firstRect.right();
    for (int i = 0; i <= 1; ++i) {
        qreal right = sceneRectOf(siblings.at(i)).right();
        for (auto* child : siblings.at(i)->childNodes()) {
            right = qMax(right, sceneRectOf(child).right());
        }
        expectedRight = qMax(expectedRight, right);
    }
    CHECK(nearValue(box.right(), expectedRight + MindMapSummaryItem::BOX_PAD));

    const qreal braceRight = summary->summaryItem()->braceX() +
                             MindMapSummaryItem::BRACE_W + MindMapSummaryItem::LINE_LEN;
    CHECK(nearValue(summary->pos().x(), braceRight));
    CHECK(nearValue(summary->pos().y() + summary->rect().height() / 2.0,
                    (box.top() + box.bottom()) / 2.0, 1.0));
    return 0;
}

// 严格包含本区间的同父概要素会让外层的括号向右让开一档；彼此不包含的两条
// 概要则停在各自的基准列——这是 XMind 的层次感来源。判据用「括号相对作用框
// 右缘的偏移」，因为每条概要的基准列本身不同。
static int nestedSummaryShiftsBrace() {
    QGraphicsScene scene;
    scene.setSceneRect(-4000, -4000, 8000, 8000);
    std::unique_ptr<MindMapNode> root(buildTree(scene));
    MindMapNode::setUndoStack(nullptr);

    auto* upper = new MindMapNode(QString());   // 覆盖 0..1
    auto* lower = new MindMapNode(QString());   // 覆盖 2..3
    auto* whole = new MindMapNode(QString());   // 覆盖 0..3，严格包含上面两条
    root->addSummary(upper, 0, 1);
    root->addSummary(lower, 2, 3);
    root->addSummary(whole, 0, 3);
    scene.addItem(upper);
    scene.addItem(lower);
    scene.addItem(whole);
    doLayout(root.get());

    CHECK(upper->summaryItem() != nullptr);
    CHECK(lower->summaryItem() != nullptr);
    CHECK(whole->summaryItem() != nullptr);
    auto gapOf = [](MindMapNode* node) {
        return node->summaryItem()->braceX() - node->summaryItem()->coverBox().right();
    };
    // whole 覆盖 0..3 且没有更外层的概要：留在基准列。
    CHECK(nearValue(gapOf(whole), MindMapSummaryItem::BOX_PAD));
    // upper/lower 都被 whole 严格包含：各向右让开一档。
    CHECK(nearValue(gapOf(upper),
                    MindMapSummaryItem::BOX_PAD + MindMapSummaryItem::LEVEL_STEP));
    CHECK(nearValue(gapOf(lower),
                    MindMapSummaryItem::BOX_PAD + MindMapSummaryItem::LEVEL_STEP));
    return 0;
}

// 删除首端点应让区间收缩一格；删到区间为空时由 SummaryPrune 把概要整条摘掉，
// 撤销路径再把节点和原区间一起恢复。
static int coverShrinksAndPrunes() {
    QGraphicsScene scene;
    scene.setSceneRect(-4000, -4000, 8000, 8000);
    std::unique_ptr<MindMapNode> root(buildTree(scene));
    MindMapNode::setUndoStack(nullptr);

    auto* summary = new MindMapNode(QString());
    root->addSummary(summary, 1, 2);
    scene.addItem(summary);
    doLayout(root.get());
    CHECK(summary->coverFirstIndex() == 1);
    CHECK(summary->coverLastIndex() == 2);

    MindMapNode* b = root->childNodes().at(1);
    MindMapNode* c = root->childNodes().at(2);

    // 删掉区间首端点 b：后继顶上，区间变成 [1,1]（只剩 c）。
    root->removeChild(b);
    CHECK(summary->coverFirstIndex() == 1);
    CHECK(summary->coverLastIndex() == 1);
    CHECK(!summary->summaryRangeEmpty());

    // 再删 c：区间空了，命令层据此把概要摘除。
    QVector<SummaryPrune> prunes;
    collectPrunableSummaries(QVector<MindMapNode*>{c}, prunes);
    CHECK(prunes.size() == 1);
    root->removeChild(c);
    applySummaryPrunes(prunes);
    CHECK(root->summaryNodes().isEmpty());
    CHECK(summary->parentNode() == nullptr);

    // 撤销：先把 c 插回原位，再恢复父节点关系与原区间。
    root->insertChild(1, c);
    restoreSummaryPrunes(prunes);
    CHECK(root->summaryNodes().size() == 1);
    CHECK(summary->parentNode() == root.get());
    CHECK(summary->coverFirst() == c);
    CHECK(summary->coverLast() == c);

    delete b;
    return 0;
}

// 区间被删空时自动清理：概要的括号和它自己的子树都要一起离场，
// 撤销时两者都要完整回来。
static int pruneTakesChildrenAndBrace() {
    QGraphicsScene scene;
    scene.setSceneRect(-4000, -4000, 8000, 8000);
    std::unique_ptr<MindMapNode> root(buildTree(scene));
    MindMapNode::setUndoStack(nullptr);

    auto* summary = new MindMapNode(QString());
    root->addSummary(summary, 2, 3);
    scene.addItem(summary);
    auto* detail = new MindMapNode(QStringLiteral("概要子节点"));
    summary->addChild(detail);
    scene.addItem(detail);
    doLayout(root.get());
    CHECK(summary->summaryItem() != nullptr);
    CHECK(summary->summaryItem()->scene() != nullptr);

    MindMapNode* c = root->childNodes().at(2);
    MindMapNode* d = root->childNodes().at(3);

    // 先把区间删到只剩一个节点，再删空。
    QVector<SummaryPrune> prunes;
    collectPrunableSummaries(QVector<MindMapNode*>{c}, prunes);
    root->removeChild(c);
    applySummaryPrunes(prunes);
    CHECK(root->summaryNodes().size() == 1);

    collectPrunableSummaries(QVector<MindMapNode*>{d}, prunes);
    root->removeChild(d);
    applySummaryPrunes(prunes);
    CHECK(root->summaryNodes().isEmpty());
    // 括号离场、子树一起离场。
    CHECK(summary->summaryItem() == nullptr);
    CHECK(detail->scene() == nullptr);

    // 撤销：先插回节点，再恢复概要。
    root->insertChild(3, d);
    root->insertChild(2, c);
    restoreSummaryPrunes(prunes);
    CHECK(root->summaryNodes().size() == 1);
    CHECK(summary->parentNode() == root.get());
    CHECK(summary->coverFirst() == c);
    CHECK(summary->coverLast() == d);
    CHECK(detail->scene() == &scene);
    doLayout(root.get());
    CHECK(summary->summaryItem() != nullptr);
    CHECK(summary->summaryItem()->scene() == &scene);
    return 0;
}

// 概要节点允许有自己的子节点，位置跟着概要节点走。
static int summaryWithChildren() {
    QGraphicsScene scene;
    scene.setSceneRect(-4000, -4000, 8000, 8000);
    std::unique_ptr<MindMapNode> root(buildTree(scene));
    MindMapNode::setUndoStack(nullptr);

    auto* summary = new MindMapNode(QString());
    root->addSummary(summary, 0, 1);
    scene.addItem(summary);
    auto* detail = new MindMapNode(QStringLiteral("detail"));
    summary->addChild(detail);
    scene.addItem(detail);
    doLayout(root.get());

    CHECK(summary->childNodes().size() == 1);
    CHECK(nearValue(detail->pos().x(), summary->pos().x() + summary->rect().width() +
                                            MindMapNode::H_GAP));
    // 子节点纵向居中于作用框，而不是对齐概要节点的顶边。
    const QRectF box = summary->summaryItem()->coverBox();
    CHECK(nearValue(detail->pos().y() + detail->rect().height() / 2.0,
                    (box.top() + box.bottom()) / 2.0, 1.5));
    return 0;
}

// 序列化往返：区间、文字、子节点都要回来。
static int serializationRoundTrip() {
    QGraphicsScene scene;
    std::unique_ptr<MindMapNode> root(buildTree(scene));
    MindMapNode::setUndoStack(nullptr);

    auto* summary = new MindMapNode(QStringLiteral("概要"));
    root->addSummary(summary, 1, 2);
    scene.addItem(summary);
    auto* detail = new MindMapNode(QStringLiteral("detail"));
    summary->addChild(detail);
    scene.addItem(detail);

    const QJsonObject json = MindMapIO::serialize(root.get());
    const QJsonArray summaries = json.value(QStringLiteral("summaries")).toArray();
    CHECK(summaries.size() == 1);
    CHECK(summaries.at(0).toObject().value(QStringLiteral("coverFrom")).toInt() == 1);
    CHECK(summaries.at(0).toObject().value(QStringLiteral("coverTo")).toInt() == 2);

    QGraphicsScene loadedScene;
    std::unique_ptr<MindMapNode> loaded(MindMapIO::deserialize(json, &loadedScene));
    CHECK(loaded != nullptr);
    CHECK(loaded->childNodes().size() == 4);
    CHECK(loaded->summaryNodes().size() == 1);
    MindMapNode* loadedSummary = loaded->summaryNodes().first();
    CHECK(loadedSummary->isSummary());
    CHECK(loadedSummary->coverFirstIndex() == 1);
    CHECK(loadedSummary->coverLastIndex() == 2);
    CHECK(loadedSummary->allText() == QStringLiteral("概要"));
    CHECK(loadedSummary->childNodes().size() == 1);
    return 0;
}

// 开了彩虹分支后存盘再打开：概要节点和它自己的子节点必须保留分支配色，
// 不能退回「未开彩虹」的默认样式。
// 反序列化是自底向上建树的，节点在被父节点收养之前就刷过一次样式，那时
// styleRoot() 还指向自己，读到的是默认（未开彩虹）配置；概要在 m_children
// 之外，addChild 的补偿重刷也扫不到它。
static int rainbowStylesSurviveRoundTrip() {
    QGraphicsScene scene;
    std::unique_ptr<MindMapNode> root(buildTree(scene));
    MindMapNode::setUndoStack(nullptr);

    MindMapLevelStyles styles = root->levelStyles();
    styles.rainbow.enabled = true;
    root->applyLevelStyles(styles);

    // 概要挂在第二个 1 级分支（b）上，并自带一个子节点。
    auto* summary = new MindMapNode(QStringLiteral("概要"));
    root->addSummary(summary, 1, 1);
    scene.addItem(summary);
    auto* detail = new MindMapNode(QStringLiteral("detail"));
    summary->addChild(detail);
    scene.addItem(detail);
    doLayout(root.get());

    const MindMapStyle branchHead = styles.rainbow.styleFor(styles.firstChild, 1, 1);
    const MindMapStyle branchDeep = styles.rainbow.styleFor(styles.deeper, 1, 2);
    CHECK(summary->appliedBorderColor() == branchHead.fillColor);
    CHECK(summary->appliedTextColor() == branchDeep.textColor);

    const QJsonObject json = MindMapIO::serialize(root.get());
    QGraphicsScene loadedScene;
    std::unique_ptr<MindMapNode> loaded(MindMapIO::deserialize(json, &loadedScene));
    CHECK(loaded != nullptr);
    CHECK(loaded->summaryNodes().size() == 1);
    MindMapNode* loadedSummary = loaded->summaryNodes().first();
    CHECK(loadedSummary->childNodes().size() == 1);

    // 断言「已经刷到节点上的颜色」，而不是 styleForCurrentLevel()——后者按父链
    // 实时计算，无论有没有重刷都返回同一份，测不出回退。
    const QColor expectedBorder = branchHead.fillColor;
    const QColor expectedText = branchDeep.textColor;
    CHECK(loadedSummary->appliedBorderColor() == expectedBorder);
    CHECK(loadedSummary->appliedTextColor() == expectedText);
    // 概要不吃层级样式：自己的填充仍是概要样式里的白色，不能被分支色顶掉。
    CHECK(loadedSummary->appliedFillColor() == styles.summary.fillColor);
    // 概要的子节点在彩虹下属于「2 级及更深」，必须用分支的浅色而不是默认 deeper。
    CHECK(loadedSummary->childNodes().first()->appliedFillColor() == branchDeep.fillColor);
    return 0;
}

// canCreateSummary 的判据：父节点必须唯一、不能含概要自己、不能与已有区间重复。
static int canCreateSummaryRules() {
    QGraphicsScene scene;
    scene.setSceneRect(-4000, -4000, 8000, 8000);
    std::unique_ptr<MindMapNode> root(buildTree(scene));
    // 这里需要撤销栈：创建概要走 AddSummaryCommand，下面的回归要 undo 验证
    // 「多选状态还原」。
    QUndoStack undoStack;
    MindMapNode::setUndoStack(&undoStack);
    doLayout(root.get());

    MindMapView view(&scene);
    view.resize(900, 700);
    view.show();
    QApplication::processEvents();

    // 没有选中任何节点。
    view.clearNodeSelection();
    CHECK(!view.canCreateSummary());

    // 同一个父节点下的两个兄弟：可以。
    auto siblings = root->childNodes();
    siblings.at(0)->setNodeSelected(true);
    siblings.at(1)->setNodeSelected(true);
    CHECK(view.selectedNodeCount() == 2);
    CHECK(view.canCreateSummary());

    // 父 + 子一起选中时，选中根只剩父，仍然可以（区间就是父自己）。
    siblings.at(0)->setNodeSelected(true);
    siblings.at(0)->childNodes().at(0)->setNodeSelected(true);
    CHECK(view.canCreateSummary());

    // 两个选中根的父节点不同（a1 的父是 a，b1 的父是 b）：不行。
    view.clearNodeSelection();
    siblings.at(0)->childNodes().at(0)->setNodeSelected(true);
    siblings.at(1)->childNodes().at(0)->setNodeSelected(true);
    CHECK(view.selectedNodeCount() == 2);
    CHECK(!view.canCreateSummary());

    // 与已有概要区间完全相同：不行。
    view.clearNodeSelection();
    auto* existing = new MindMapNode(QString());
    root->addSummary(existing, 0, 1);
    scene.addItem(existing);
    doLayout(root.get());
    root->childNodes().at(0)->setNodeSelected(true);
    root->childNodes().at(1)->setNodeSelected(true);
    CHECK(!view.canCreateSummary());

    // 概要节点自己不能再被概要。
    view.clearNodeSelection();
    existing->setNodeSelected(true);
    CHECK(!view.canCreateSummary());

    // 通过视图创建：区间取选中根的下标范围。
    view.clearNodeSelection();
    root->childNodes().at(2)->setNodeSelected(true);
    root->childNodes().at(3)->setNodeSelected(true);
    CHECK(view.selectedNodeCount() == 2);
    MindMapNode* created = view.createSummaryFromSelection();
    CHECK(created != nullptr);
    CHECK(created->isSummary());
    CHECK(created->parentNode() == root.get());
    CHECK(created->coverFirstIndex() == 2);
    CHECK(created->coverLastIndex() == 3);
    CHECK(root->summaryNodes().size() == 2);
    // 回归：创建概要后必须只剩概要节点自己选中。
    // 之前被概要的两个兄弟仍保持选中，选中数变成 3，视图 keyPressEvent 会走
    // 多选分支把 Space 吞掉，导致新建概要按 F2/Space 进不了编辑。
    CHECK(view.selectedNodeCount() == 1);
    CHECK(created->isNodeSelected());
    CHECK(!root->childNodes().at(2)->isNodeSelected());
    CHECK(!root->childNodes().at(3)->isNodeSelected());

    // 撤销概要：多选状态还原成创建前的那两个兄弟。
    MindMapNode::s_undoStack->undo();
    CHECK(view.selectedNodeCount() == 2);
    CHECK(root->childNodes().at(2)->isNodeSelected());
    CHECK(root->childNodes().at(3)->isNodeSelected());
    return 0;
}

// 回归：概要的作用框图元与概要节点是两条互相引用的裸指针，视图自己还另存了
// 「当前悬停的作用框」和「正在拖边界的作用框所属节点」。概要节点被删除
// （撤销、Delete、插件替换文档）时，这些指针必须一起失效，否则下一次
// mouseMove/mouseRelease 就会访问已释放内存——表现就是随机闪退。
// 这里直接复现并确认：删掉概要之后继续移动鼠标不再触碰旧图元。
static int hoverPointerSurvivesSummaryDeletion() {
    QGraphicsScene scene;
    scene.setSceneRect(-4000, -4000, 8000, 8000);
    std::unique_ptr<MindMapNode> root(buildTree(scene));
    MindMapNode::setUndoStack(nullptr);

    auto* summary = new MindMapNode(QStringLiteral("概要"));
    root->addSummary(summary, 0, 2);
    scene.addItem(summary);
    doLayout(root.get());

    MindMapView view(&scene);
    view.resize(900, 700);
    view.show();
    QApplication::processEvents();

    summary->setNodeSelected(true);
    MindMapSummaryItem* item = summary->summaryItem();
    CHECK(item != nullptr);
    CHECK(MindMapSummaryItem::isLive(item));

    // 把鼠标挪到作用框上边界：视图会记住这条作用框用于悬停反馈。
    const QRectF box = item->coverBox();
    const QPointF edgePoint(box.center().x(), box.top());
    const QPoint onEdge = view.mapFromScene(edgePoint);
    {
        QMouseEvent moveEvent(QEvent::MouseMove, QPointF(onEdge),
                              QPointF(view.viewport()->mapToGlobal(onEdge)),
                              Qt::NoButton, Qt::NoButton, Qt::NoModifier);
        QApplication::sendEvent(view.viewport(), &moveEvent);
        QApplication::processEvents();
    }
    CHECK(item->coverHovered());

    // 模拟撤销/删除把概要节点连同作用框一起销毁。
    root->removeSummary(summary);
    summary->detachSummaryItem();
    scene.removeItem(summary);
    delete summary;
    CHECK(!MindMapSummaryItem::isLive(item));

    // 再动一下鼠标：修复前这里会 setCoverHovered(false) 写已释放内存。
    const QPoint elsewhere = view.mapFromScene(QPointF(box.center().x() + 40.0, box.center().y()));
    {
        QMouseEvent moveEvent(QEvent::MouseMove, QPointF(elsewhere),
                              QPointF(view.viewport()->mapToGlobal(elsewhere)),
                              Qt::NoButton, Qt::NoButton, Qt::NoModifier);
        QApplication::sendEvent(view.viewport(), &moveEvent);
        QApplication::processEvents();
    }
    return 0;
}

// 回归：拖住作用框上下边界的过程中被撤销（Ctrl+Z），松手时不能再去读
// 那个已经被销毁的概要节点——这是用户实测到的闪退路径。
static int boundaryDragReleaseAfterUndo() {
    QGraphicsScene scene;
    scene.setSceneRect(-4000, -4000, 8000, 8000);
    std::unique_ptr<MindMapNode> root(buildTree(scene));
    MindMapNode::setUndoStack(nullptr);

    auto* summary = new MindMapNode(QStringLiteral("概要"));
    root->addSummary(summary, 0, 2);
    scene.addItem(summary);
    doLayout(root.get());

    MindMapView view(&scene);
    view.resize(900, 700);
    view.show();
    QApplication::processEvents();

    summary->setNodeSelected(true);
    MindMapSummaryItem* item = summary->summaryItem();
    CHECK(item != nullptr);
    const QRectF box = item->coverBox();
    const QPoint onTopEdge = view.mapFromScene(QPointF(box.center().x(), box.top()));

    // 按住上边界。
    {
        QMouseEvent pressEvent(QEvent::MouseButtonPress, QPointF(onTopEdge),
                               QPointF(view.viewport()->mapToGlobal(onTopEdge)),
                               Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
        QApplication::sendEvent(view.viewport(), &pressEvent);
        QApplication::processEvents();
    }
    // 往下拖到第二个兄弟节点的中心：区间起点应当挪到它上面。
    const int firstBeforeDrag = summary->coverFirstIndex();
    const auto siblings = root->childNodes();
    const QRectF secondRect = sceneRectOf(siblings.at(1));
    const QPoint dragTarget =
        view.mapFromScene(QPointF(box.center().x(), secondRect.center().y()));
    {
        QMouseEvent moveEvent(QEvent::MouseMove, QPointF(dragTarget),
                              QPointF(view.viewport()->mapToGlobal(dragTarget)),
                              Qt::NoButton, Qt::LeftButton, Qt::NoModifier);
        QApplication::sendEvent(view.viewport(), &moveEvent);
        QApplication::processEvents();
    }
    CHECK(summary->coverFirstIndex() == firstBeforeDrag + 1);
    // 抖动期间撤销：概要节点被删除。
    root->removeSummary(summary);
    summary->detachSummaryItem();
    scene.removeItem(summary);
    delete summary;

    // 松手：修复前这里会直接解引用已销毁的 m_summaryBoundaryNode。
    {
        QMouseEvent releaseEvent(QEvent::MouseButtonRelease, QPointF(dragTarget),
                                 QPointF(view.viewport()->mapToGlobal(dragTarget)),
                                 Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
        QApplication::sendEvent(view.viewport(), &releaseEvent);
        QApplication::processEvents();
    }
    CHECK(root->summaryNodes().isEmpty());
    return 0;
}

int main(int argc, char** argv) {
    QApplication app(argc, argv);
    int failures = 0;
    failures += coverBoxFollowsEndpoints();
    failures += nestedSummaryShiftsBrace();
    failures += coverShrinksAndPrunes();
    failures += pruneTakesChildrenAndBrace();
    failures += summaryWithChildren();
    failures += serializationRoundTrip();
    failures += rainbowStylesSurviveRoundTrip();
    failures += canCreateSummaryRules();
    failures += hoverPointerSurvivesSummaryDeletion();
    failures += boundaryDragReleaseAfterUndo();
    if (failures == 0) {
        qInfo() << "MindMapSummaryTest: all cases passed";
    }
    return failures == 0 ? 0 : 1;
}
