// CanvasWorkspace：每个画布独立的 scene / view / undoStack 运行时。
// 验证内容隔离、独立撤销历史、缩放与滚动位置保留、懒加载、
// sync 只回写已加载画布，以及 release 的清理与当前画布切换。
#include "../CanvasWorkspace.h"
#include "../MindMapBlock.h"
#include "../MindMapCommands.h"
#include "../MindMapDocument.h"
#include "../MindMapIO.h"
#include "../MindMapNode.h"
#include "../MindMapView.h"

#include <QApplication>
#include <QDebug>
#include <QGraphicsItem>
#include <QGraphicsScene>
#include <QJsonObject>
#include <QKeyEvent>
#include <QList>
#include <QPointer>
#include <QScrollBar>
#include <QSettings>
#include <QStringList>
#include <QTemporaryDir>
#include <QTextCursor>
#include <QUndoStack>
#include <memory>

#define CHECK(condition)                                                       \
    do {                                                                       \
        if (!(condition)) {                                                    \
            qCritical() << "Failed at" << __LINE__ << #condition;              \
            return 1;                                                          \
        }                                                                      \
    } while (false)

namespace {

MindMapNode* rootOf(QGraphicsScene* scene) {
    if (!scene) return nullptr;
    for (QGraphicsItem* item : scene->items()) {
        if (auto* node = dynamic_cast<MindMapNode*>(item)) {
            if (!node->parentNode()) return node;
        }
    }
    return nullptr;
}

// 造一份只含一个根文本节点的画布 JSON。
QJsonObject textRoot(const QString& text) {
    std::unique_ptr<MindMapNode> root(new MindMapNode(text));
    root->layoutTree(0, 0);
    root->adjustLayout();
    root->updateAllEdges();
    return MindMapIO::serialize(root.get());
}

// 造一份根 + 一个子节点的树 JSON，用来验证销毁场景时的节点树所有权。
QJsonObject treeRoot(const QString& rootText, const QString& childText) {
    std::unique_ptr<MindMapNode> root(new MindMapNode(rootText));
    root->addChild(new MindMapNode(childText));
    root->layoutTree(0, 0);
    root->adjustLayout();
    root->updateAllSummaryGeometry();
    root->updateAllEdges();
    return MindMapIO::serialize(root.get());
}

// 三张画布 A/B/C，各自根文本与画布 id 不同；当前画布回到 A。
void populateDocument(MindMapDocument& document, QString* idA, QString* idB, QString* idC) {
    document = MindMapDocument::createNew();
    const QString a = document.currentCanvasId();
    document.setCanvasRoot(a, textRoot(QStringLiteral("A")));
    const QString b = document.addCanvas(QStringLiteral("B"));
    document.setCanvasRoot(b, textRoot(QStringLiteral("B")));
    QString c;
    if (idC) {
        c = document.addCanvas(QStringLiteral("C"));
        document.setCanvasRoot(c, textRoot(QStringLiteral("C")));
    }
    document.setCurrentCanvasId(a);
    document.markClean();
    if (idA) *idA = a;
    if (idB) *idB = b;
    if (idC) *idC = c;
}

QStringList textBlockHtml(MindMapNode* node) {
    QStringList html;
    if (!node) return html;
    for (MindMapBlock* block : node->blocks()) {
        if (block->type() == BlockType::Text) {
            html.append(static_cast<TextBlock*>(block)->toHtml());
        }
    }
    return html;
}

// 模拟一次已提交的节点文本编辑：先改节点内容，再压入 EditTextCommand。
bool editNodeText(MindMapNode* node, const QString& text, QUndoStack* stack) {
    if (!node || !stack) return false;
    const QStringList before = textBlockHtml(node);
    node->setNodeText(text);
    const QStringList after = textBlockHtml(node);
    stack->push(new EditTextCommand(node, before, after, false));
    return true;
}

void showAndLoad(CanvasWorkspace& workspace, MindMapDocument& document) {
    workspace.resize(900, 700);
    workspace.show();
    QApplication::processEvents();
    workspace.setDocument(&document);
    QApplication::processEvents();
}

// 两张画布的内容互不串，撤销/重做历史彼此独立。
static int contentAndHistoryIsolation() {
    MindMapDocument document;
    QString a, b, c;
    populateDocument(document, &a, &b, &c);

    CanvasWorkspace workspace;
    showAndLoad(workspace, document);
    CHECK(workspace.loadedCanvasCount() == 1);
    CHECK(document.currentCanvasId() == a);
    CHECK(workspace.currentScene() != nullptr);
    CHECK(workspace.currentView() != nullptr);
    CHECK(workspace.currentUndoStack() != nullptr);

    QGraphicsScene* sceneA = workspace.currentScene();
    MindMapView* viewA = workspace.currentView();
    QUndoStack* stackA = workspace.currentUndoStack();
    MindMapNode* rootA = rootOf(sceneA);
    CHECK(rootA && rootA->nodeText() == QStringLiteral("A"));
    CHECK(workspace.canvasHasUnsavedChanges(a) == false);
    CHECK(stackA->isClean());

    CHECK(editNodeText(rootA, QStringLiteral("A edited"), stackA));
    CHECK(stackA->count() == 1);
    CHECK(!stackA->isClean());
    CHECK(workspace.canvasHasUnsavedChanges(a));
    CHECK(rootA->nodeText() == QStringLiteral("A edited"));

    // 切到 B：A 的改动不影响 B，B 的栈是新的空栈。
    CHECK(workspace.activateCanvas(b));
    QApplication::processEvents();
    CHECK(workspace.loadedCanvasCount() == 2);
    CHECK(workspace.currentScene() != sceneA);
    CHECK(workspace.currentView() != viewA);
    CHECK(workspace.currentUndoStack() != stackA);
    CHECK(document.currentCanvasId() == b);

    QUndoStack* stackB = workspace.currentUndoStack();
    MindMapNode* rootB = rootOf(workspace.currentScene());
    CHECK(rootB && rootB->nodeText() == QStringLiteral("B"));
    CHECK(rootB != rootA);
    CHECK(stackB->count() == 0);
    CHECK(stackB->isClean());
    CHECK(!stackB->canUndo());

    CHECK(editNodeText(rootB, QStringLiteral("B edited"), stackB));
    CHECK(stackB->count() == 1);
    CHECK(!stackB->isClean());

    // 切回 A：A 保留自己的编辑与历史，B 的编辑不受影响。
    CHECK(workspace.activateCanvas(a));
    QApplication::processEvents();
    CHECK(workspace.currentScene() == sceneA);
    CHECK(workspace.currentView() == viewA);
    CHECK(workspace.currentUndoStack() == stackA);
    CHECK(rootA->nodeText() == QStringLiteral("A edited"));
    CHECK(stackA->count() == 1);
    CHECK(stackA->canUndo());
    CHECK(stackB->count() == 1);
    CHECK(rootB->nodeText() == QStringLiteral("B edited"));
    CHECK(workspace.loadedCanvasCount() == 2); // C 从未访问，仍未加载

    // 撤销 A：只改 A，不碰 B。
    stackA->undo();
    CHECK(rootA->nodeText() == QStringLiteral("A"));
    CHECK(rootB->nodeText() == QStringLiteral("B edited"));
    CHECK(stackA->isClean());
    CHECK(workspace.canvasHasUnsavedChanges(a) == false);
    CHECK(workspace.canvasHasUnsavedChanges(b) == true);
    CHECK(stackB->count() == 1);
    CHECK(!stackB->isClean());

    // 重做 A：A 恢复，B 仍保持原样。
    stackA->redo();
    CHECK(rootA->nodeText() == QStringLiteral("A edited"));
    CHECK(rootB->nodeText() == QStringLiteral("B edited"));
    CHECK(!stackA->isClean());

    // 切回 B 撤销 B：只影响 B，A 的内容与历史不变。
    CHECK(workspace.activateCanvas(b));
    QApplication::processEvents();
    CHECK(workspace.currentUndoStack() == stackB);
    CHECK(rootB->nodeText() == QStringLiteral("B edited"));
    CHECK(stackB->count() == 1);
    stackB->undo();
    CHECK(rootB->nodeText() == QStringLiteral("B"));
    CHECK(rootA->nodeText() == QStringLiteral("A edited"));
    CHECK(stackA->count() == 1);
    CHECK(!stackA->isClean());
    CHECK(stackB->isClean());

    stackB->redo();
    CHECK(rootB->nodeText() == QStringLiteral("B edited"));
    CHECK(rootA->nodeText() == QStringLiteral("A edited"));
    CHECK(workspace.loadedCanvasCount() == 2);
    return 0;
}

// 懒加载：只加载当前与已访问画布；信号次数与「同一画布重复激活」行为正确。
static int lazyLoadingAndSignals() {
    MindMapDocument document;
    QString a, b, c;
    populateDocument(document, &a, &b, &c);

    CanvasWorkspace workspace;
    workspace.resize(900, 700);
    workspace.show();
    QApplication::processEvents();

    int viewCreatedCount = 0;
    int currentChangedCount = 0;
    int modifiedCount = 0;
    QString lastCurrent;
    QString lastModifiedId;
    bool lastModified = false;
    QList<MindMapView*> createdViews;
    QObject::connect(&workspace, &CanvasWorkspace::viewCreated,
                     [&](MindMapView* view) { ++viewCreatedCount; createdViews.append(view); });
    QObject::connect(&workspace, &CanvasWorkspace::currentCanvasChanged,
                     [&](const QString& id) { ++currentChangedCount; lastCurrent = id; });
    QObject::connect(&workspace, &CanvasWorkspace::canvasModifiedChanged,
                     [&](const QString& id, bool modified) {
                         ++modifiedCount;
                         lastModifiedId = id;
                         lastModified = modified;
                     });

    workspace.setDocument(&document);
    QApplication::processEvents();
    CHECK(workspace.loadedCanvasCount() == 1);
    CHECK(viewCreatedCount == 1);
    CHECK(createdViews.size() == 1);
    CHECK(createdViews.first() == workspace.currentView());
    CHECK(currentChangedCount == 1);
    CHECK(lastCurrent == a);
    CHECK(modifiedCount == 0);
    CHECK(document.currentCanvasId() == a);

    QGraphicsScene* sceneA = workspace.currentScene();
    MindMapView* viewA = workspace.currentView();
    QUndoStack* stackA = workspace.currentUndoStack();
    MindMapNode* rootA = rootOf(sceneA);
    CHECK(rootA);

    // 未知画布：失败并停留在当前画布。
    CHECK(!workspace.activateCanvas(QStringLiteral("does-not-exist")));
    CHECK(workspace.loadedCanvasCount() == 1);
    CHECK(viewCreatedCount == 1);
    CHECK(currentChangedCount == 1);
    CHECK(lastCurrent == a);
    CHECK(workspace.currentScene() == sceneA);
    CHECK(workspace.currentView() == viewA);
    CHECK(workspace.currentUndoStack() == stackA);
    CHECK(document.currentCanvasId() == a);

    // 第一次编辑：转发出真正的 dirty 变化。
    CHECK(editNodeText(rootA, QStringLiteral("A dirty"), stackA));
    CHECK(modifiedCount == 1);
    CHECK(lastModifiedId == a);
    CHECK(lastModified == true);
    CHECK(workspace.canvasHasUnsavedChanges(a));
    CHECK(stackA->count() == 1);

    // 切到未访问的 B：创建且仅创建一个新视图，不改变 A 的脏状态。
    CHECK(workspace.activateCanvas(b));
    QApplication::processEvents();
    CHECK(workspace.loadedCanvasCount() == 2);
    CHECK(viewCreatedCount == 2);
    CHECK(createdViews.size() == 2);
    CHECK(currentChangedCount == 2);
    CHECK(lastCurrent == b);
    CHECK(document.currentCanvasId() == b);
    CHECK(modifiedCount == 1);

    MindMapView* viewB = workspace.currentView();
    CHECK(viewB != viewA);
    CHECK(createdViews.last() == viewB);
    CHECK(workspace.currentScene() != sceneA);
    CHECK(workspace.currentUndoStack() != stackA);
    CHECK(workspace.currentScene() != nullptr);
    CHECK(workspace.currentUndoStack() != nullptr);
    CHECK(!workspace.canvasHasUnsavedChanges(b));
    CHECK(workspace.currentUndoStack()->isClean());
    CHECK(workspace.currentUndoStack()->count() == 0);

    // 切回已加载的 A：不新建视图，只切当前引用。
    CHECK(workspace.activateCanvas(a));
    QApplication::processEvents();
    CHECK(workspace.loadedCanvasCount() == 2);
    CHECK(viewCreatedCount == 2);
    CHECK(currentChangedCount == 3);
    CHECK(lastCurrent == a);
    CHECK(document.currentCanvasId() == a);
    CHECK(workspace.currentView() == viewA);
    CHECK(workspace.currentScene() == sceneA);
    CHECK(workspace.currentUndoStack() == stackA);
    CHECK(modifiedCount == 1);

    // 撤销 A 回到 clean：转发 clean 变化。
    stackA->undo();
    CHECK(modifiedCount == 2);
    CHECK(lastModifiedId == a);
    CHECK(lastModified == false);
    CHECK(workspace.canvasHasUnsavedChanges(a) == false);

    // 重复激活当前画布：不新建视图、不重复加载，也不重复发 currentCanvasChanged。
    CHECK(workspace.activateCanvas(a));
    CHECK(workspace.loadedCanvasCount() == 2);
    CHECK(viewCreatedCount == 2);
    CHECK(currentChangedCount == 3);
    CHECK(lastCurrent == a);
    CHECK(modifiedCount == 2);

    // 首次访问 C 才加载第三张画布。
    CHECK(workspace.activateCanvas(c));
    QApplication::processEvents();
    CHECK(workspace.loadedCanvasCount() == 3);
    CHECK(viewCreatedCount == 3);
    CHECK(currentChangedCount == 4);
    CHECK(lastCurrent == c);
    CHECK(document.currentCanvasId() == c);
    CHECK(workspace.currentView() != viewA);
    CHECK(workspace.currentView() != viewB);
    CHECK(workspace.currentUndoStack() != nullptr);
    CHECK(workspace.currentUndoStack()->isClean());

    CHECK(workspace.activateCanvas(c));
    CHECK(workspace.loadedCanvasCount() == 3);
    CHECK(viewCreatedCount == 3);
    CHECK(currentChangedCount == 4);
    return 0;
}

// 切走再切回：各自的缩放、滚动条数值与节点选中保持不变。
static int viewStatePersistsAcrossSwitches() {
    MindMapDocument document;
    QString a, b, c;
    populateDocument(document, &a, &b, &c);

    CanvasWorkspace workspace;
    showAndLoad(workspace, document);

    QGraphicsScene* sceneA = workspace.currentScene();
    MindMapView* viewA = workspace.currentView();
    QUndoStack* stackA = workspace.currentUndoStack();
    MindMapNode* rootA = rootOf(sceneA);
    CHECK(rootA);

    rootA->setNodeSelected(true);
    viewA->setZoomPercent(150);
    viewA->horizontalScrollBar()->setValue(viewA->horizontalScrollBar()->minimum() + 260);
    viewA->verticalScrollBar()->setValue(viewA->verticalScrollBar()->minimum() + 180);
    QApplication::processEvents();

    CHECK(viewA->zoomPercent() == 150);
    const int horizontal = viewA->horizontalScrollBar()->value();
    const int vertical = viewA->verticalScrollBar()->value();
    CHECK(rootA->isNodeSelected());

    // 连线模式也是切换前必须收尾的瞬态交互。
    viewA->startLinkMode(rootA);
    QApplication::processEvents();
    CHECK(viewA->isInLinkMode());

    CHECK(workspace.activateCanvas(b));
    QApplication::processEvents();

    // 隐藏的 A 视图：缩放与滚动位置保留，瞬态连线模式被清理，选中不变。
    CHECK(!viewA->isInLinkMode());
    CHECK(viewA->zoomPercent() == 150);
    CHECK(viewA->horizontalScrollBar()->value() == horizontal);
    CHECK(viewA->verticalScrollBar()->value() == vertical);
    CHECK(rootA->isNodeSelected());
    CHECK(stackA->count() == 0);

    MindMapView* viewB = workspace.currentView();
    CHECK(viewB != viewA);
    CHECK(viewB->zoomPercent() == 70); // MindMapView 构造默认缩放 0.7
    CHECK(workspace.currentScene() != sceneA);

    // 切回 A：仍是同一组对象与同样的视野状态。
    CHECK(workspace.activateCanvas(a));
    QApplication::processEvents();
    CHECK(workspace.currentView() == viewA);
    CHECK(workspace.currentScene() == sceneA);
    CHECK(workspace.currentUndoStack() == stackA);
    CHECK(viewA->zoomPercent() == 150);
    // 视图隐藏后重新显示，Qt 的视口按其尺寸重算滚动范围，可能出现 1px 取整差；
    // 这里断言同一滚动位置（容忍 1px），而不是重置到初始位置。
    CHECK(qAbs(viewA->horizontalScrollBar()->value() - horizontal) <= 1);
    CHECK(qAbs(viewA->verticalScrollBar()->value() - vertical) <= 1);
    CHECK(rootA->isNodeSelected());
    CHECK(!viewA->isInLinkMode());
    return 0;
}

// 直接验证视图收尾入口：清瞬态但保留 zoom、滚动条与选中。
static int directEndInteractionPreservesViewState() {
    MindMapNode::setUndoStack(nullptr);

    QGraphicsScene scene;
    scene.setSceneRect(-2000, -2000, 4000, 4000);
    auto* root = new MindMapNode(QStringLiteral("root"));
    scene.addItem(root);
    root->layoutTree(0, 0);
    root->adjustLayout();
    root->updateAllSummaryGeometry();
    root->updateAllEdges();

    MindMapView view(&scene);
    view.resize(800, 600);
    view.show();
    QApplication::processEvents();

    root->setNodeSelected(true);
    view.setZoomPercent(140);
    view.horizontalScrollBar()->setValue(view.horizontalScrollBar()->minimum() + 200);
    view.verticalScrollBar()->setValue(view.verticalScrollBar()->minimum() + 150);
    QApplication::processEvents();
    CHECK(view.zoomPercent() == 140);
    const int horizontal = view.horizontalScrollBar()->value();
    const int vertical = view.verticalScrollBar()->value();

    view.startLinkMode(root);
    QApplication::processEvents();
    CHECK(view.isInLinkMode());

    view.endInteractionForCanvasSwitch();
    QApplication::processEvents();

    CHECK(!view.isInLinkMode());
    CHECK(view.zoomPercent() == 140);
    CHECK(view.horizontalScrollBar()->value() == horizontal);
    CHECK(view.verticalScrollBar()->value() == vertical);
    CHECK(root->isNodeSelected());
    return 0;
}

// 切换时正在编辑节点：先为该画布收尾编辑并压入它自己的撤销栈，不把编辑态带给新画布。
static int switchingWhileEditingCommitsToOldCanvas() {
    MindMapDocument document;
    QString a, b;
    populateDocument(document, &a, &b, nullptr);

    CanvasWorkspace workspace;
    showAndLoad(workspace, document);

    QGraphicsScene* sceneA = workspace.currentScene();
    QUndoStack* stackA = workspace.currentUndoStack();
    MindMapNode* rootA = rootOf(sceneA);
    CHECK(rootA);
    CHECK(workspace.activateCanvas(a)); // no-op，确保仍在 A

    rootA->startEdit();
    QApplication::processEvents();
    CHECK(rootA->isEditing());
    CHECK(!rootA->blocks().isEmpty());
    auto* block = rootA->blocks().first();
    CHECK(block && block->type() == BlockType::Text);
    auto* item = static_cast<TextBlock*>(block)->textItem();
    CHECK(item);
    QTextCursor cursor(item->document());
    cursor.movePosition(QTextCursor::End);
    cursor.insertText(QStringLiteral("!"));
    QApplication::processEvents();
    CHECK(rootA->nodeText() == QStringLiteral("A!"));

    // 切到 B：A 的编辑在切换点结束，文字变化进入 A 自己的撤销栈。
    CHECK(workspace.activateCanvas(b));
    QApplication::processEvents();
    CHECK(!rootA->isEditing());
    CHECK(!MindMapNode::findEditingNode(sceneA));
    CHECK(rootA->nodeText() == QStringLiteral("A!"));
    CHECK(stackA->count() == 1);
    CHECK(!stackA->isClean());
    CHECK(workspace.canvasHasUnsavedChanges(a));
    QUndoStack* stackB = workspace.currentUndoStack();
    MindMapNode* rootB = rootOf(workspace.currentScene());
    CHECK(stackB && stackB->isClean());
    CHECK(rootB && rootB->nodeText() == QStringLiteral("B"));
    CHECK(!rootB->isEditing());

    // 切回 A 撤销这次编辑：回到 A，且只影响 A。
    CHECK(workspace.activateCanvas(a));
    QApplication::processEvents();
    CHECK(workspace.currentUndoStack() == stackA);
    CHECK(stackA->count() == 1);
    stackA->undo();
    CHECK(rootA->nodeText() == QStringLiteral("A"));
    CHECK(stackA->isClean());
    CHECK(rootB->nodeText() == QStringLiteral("B"));
    return 0;
}

// sync 只回写已加载画布；未加载画布的 JSON 原封不动，且不改变 clean 状态。
static int syncWritesOnlyLoadedCanvases() {
    MindMapDocument document;
    QString a, b, c;
    populateDocument(document, &a, &b, &c);

    CanvasWorkspace workspace;
    int modifiedCount = 0;
    QObject::connect(&workspace, &CanvasWorkspace::canvasModifiedChanged,
                     [&](const QString&, bool) { ++modifiedCount; });
    showAndLoad(workspace, document);

    CHECK(workspace.loadedCanvasCount() == 1);
    QUndoStack* stackA = workspace.currentUndoStack();
    MindMapNode* rootA = rootOf(workspace.currentScene());
    CHECK(rootA);
    CHECK(editNodeText(rootA, QStringLiteral("A synced"), stackA));

    CHECK(workspace.activateCanvas(b));
    QApplication::processEvents();
    CHECK(workspace.loadedCanvasCount() == 2);
    QUndoStack* stackB = workspace.currentUndoStack();
    MindMapNode* rootB = rootOf(workspace.currentScene());
    CHECK(rootB);
    CHECK(editNodeText(rootB, QStringLiteral("B synced"), stackB));

    // 编辑只发生在运行时；文档里的 root 仍是旧内容，直到 sync。
    CHECK(document.canvas(a)->root.value("text").toString() == QStringLiteral("A"));
    CHECK(document.canvas(b)->root.value("text").toString() == QStringLiteral("B"));
    const QJsonObject beforeC = document.canvas(c)->root;
    CHECK(beforeC.value("text").toString() == QStringLiteral("C"));

    const int modifiedBeforeSync = modifiedCount;
    CHECK(workspace.syncLoadedCanvases());

    CHECK(document.canvas(a)->root.value("text").toString() == QStringLiteral("A synced"));
    CHECK(document.canvas(b)->root.value("text").toString() == QStringLiteral("B synced"));
    CHECK(document.canvas(c)->root == beforeC);
    CHECK(document.canvas(c)->root.value("text").toString() == QStringLiteral("C"));

    CHECK(workspace.loadedCanvasCount() == 2); // C 仍未加载
    CHECK(workspace.currentUndoStack() == stackB);
    CHECK(document.currentCanvasId() == b);
    CHECK(rootA->nodeText() == QStringLiteral("A synced"));
    CHECK(rootB->nodeText() == QStringLiteral("B synced"));

    // sync 不改 clean/dirty，也不发 modified 信号。
    CHECK(workspace.canvasHasUnsavedChanges(a));
    CHECK(workspace.canvasHasUnsavedChanges(b));
    CHECK(workspace.canvasHasUnsavedChanges(c) == false);
    CHECK(modifiedCount == modifiedBeforeSync);
    CHECK(!document.isDirty());

    // 再同步一次结果不变。
    CHECK(workspace.syncLoadedCanvases());
    CHECK(modifiedCount == modifiedBeforeSync);
    CHECK(document.canvas(a)->root.value("text").toString() == QStringLiteral("A synced"));
    CHECK(document.canvas(c)->root == beforeC);
    return 0;
}

// releaseCanvas：当前画布跟随文档当前画布切换；对象销毁；clear 不伪造修改信号。
static int releaseCleansRuntimesAndCurrentSelection() {
    MindMapDocument document;
    QString a, b, c;
    populateDocument(document, &a, &b, &c);

    CanvasWorkspace workspace;
    int modifiedCount = 0;
    int currentChangedCount = 0;
    QString lastCurrent;
    bool lastModified = false;
    QObject::connect(&workspace, &CanvasWorkspace::canvasModifiedChanged,
                     [&](const QString&, bool modified) {
                         ++modifiedCount;
                         lastModified = modified;
                     });
    QObject::connect(&workspace, &CanvasWorkspace::currentCanvasChanged,
                     [&](const QString& id) { ++currentChangedCount; lastCurrent = id; });
    showAndLoad(workspace, document);

    QPointer<QGraphicsScene> sceneA(workspace.currentScene());
    QPointer<MindMapView> viewA(workspace.currentView());
    QPointer<QUndoStack> stackAGuard(workspace.currentUndoStack());
    QUndoStack* stackA = workspace.currentUndoStack();
    MindMapNode* rootA = rootOf(workspace.currentScene());
    CHECK(rootA);
    CHECK(editNodeText(rootA, QStringLiteral("A dirty"), stackA));
    CHECK(modifiedCount == 1);
    CHECK(lastModified == true);
    CHECK(workspace.canvasHasUnsavedChanges(a));

    // 与 Task 1 的删除约定一致：文档先切到相邻画布，再释放旧运行时。
    CHECK(document.removeCanvas(a));
    CHECK(document.currentCanvasId() == b);
    const int modifiedBeforeRelease = modifiedCount;
    const int currentBeforeRelease = currentChangedCount;

    workspace.releaseCanvas(a);
    QApplication::processEvents();

    CHECK(sceneA.isNull());
    CHECK(viewA.isNull());
    CHECK(stackAGuard.isNull());
    CHECK(workspace.loadedCanvasCount() == 1);
    CHECK(workspace.canvasHasUnsavedChanges(a) == false);
    CHECK(workspace.canvasHasUnsavedChanges(b) == false);
    CHECK(workspace.currentScene() != nullptr);
    CHECK(workspace.currentView() != nullptr);
    CHECK(workspace.currentUndoStack() != nullptr);
    CHECK(workspace.currentView()->zoomPercent() == 70);
    CHECK(document.currentCanvasId() == b);
    CHECK(currentChangedCount == currentBeforeRelease + 1);
    CHECK(lastCurrent == b);
    CHECK(modifiedCount == modifiedBeforeRelease);

    // 再释放一个非当前画布：先访问 C（使 B 隐藏），再释放 B。
    QPointer<QGraphicsScene> sceneB(workspace.currentScene());
    QPointer<MindMapView> viewB(workspace.currentView());
    QPointer<QUndoStack> stackBGuard(workspace.currentUndoStack());
    CHECK(workspace.activateCanvas(c));
    QApplication::processEvents();
    CHECK(workspace.loadedCanvasCount() == 2);
    CHECK(document.currentCanvasId() == c);

    const int modifiedBeforeReleaseB = modifiedCount;
    const int currentBeforeReleaseB = currentChangedCount;
    workspace.releaseCanvas(b);
    QApplication::processEvents();
    CHECK(sceneB.isNull());
    CHECK(viewB.isNull());
    CHECK(stackBGuard.isNull());
    CHECK(workspace.loadedCanvasCount() == 1);
    CHECK(workspace.canvasHasUnsavedChanges(b) == false);
    CHECK(workspace.currentScene() != nullptr);
    CHECK(workspace.currentUndoStack() != nullptr);
    CHECK(document.currentCanvasId() == c);
    CHECK(currentChangedCount == currentBeforeReleaseB);
    CHECK(modifiedCount == modifiedBeforeReleaseB);

    // 未知 id 是 no-op。
    workspace.releaseCanvas(QStringLiteral("missing"));
    CHECK(workspace.loadedCanvasCount() == 1);
    CHECK(document.currentCanvasId() == c);

    // 文档只剩最后一张 C 时释放当前运行时：没有可切换目标，当前置空。
    CHECK(document.removeCanvas(b));
    CHECK(document.canvases().size() == 1);
    CHECK(document.currentCanvasId() == c);
    QPointer<QGraphicsScene> sceneC(workspace.currentScene());
    QPointer<MindMapView> viewC(workspace.currentView());
    QPointer<QUndoStack> stackCGuard(workspace.currentUndoStack());
    const int modifiedBeforeReleaseC = modifiedCount;
    workspace.releaseCanvas(c);
    QApplication::processEvents();
    CHECK(sceneC.isNull());
    CHECK(viewC.isNull());
    CHECK(stackCGuard.isNull());
    CHECK(workspace.loadedCanvasCount() == 0);
    CHECK(workspace.currentScene() == nullptr);
    CHECK(workspace.currentView() == nullptr);
    CHECK(workspace.currentUndoStack() == nullptr);
    CHECK(workspace.canvasHasUnsavedChanges(c) == false);
    CHECK(modifiedCount == modifiedBeforeReleaseC);
    workspace.releaseCanvas(c); // 再次释放同一 id 仍为 no-op
    CHECK(workspace.loadedCanvasCount() == 0);
    return 0;
}

// releaseAll 供替换文档使用：不依赖文档当前 id，销毁全部运行时，不发伪造信号。
static int releaseAllIsSafeWhenReplacingDocument() {
    MindMapDocument document;
    QString a, b;
    populateDocument(document, &a, &b, nullptr);

    CanvasWorkspace workspace;
    int modifiedCount = 0;
    QObject::connect(&workspace, &CanvasWorkspace::canvasModifiedChanged,
                     [&](const QString&, bool) { ++modifiedCount; });
    showAndLoad(workspace, document);

    QPointer<QGraphicsScene> sceneA(workspace.currentScene());
    QPointer<MindMapView> viewA(workspace.currentView());
    QPointer<QUndoStack> stackA(workspace.currentUndoStack());
    MindMapNode* rootA = rootOf(workspace.currentScene());
    CHECK(rootA);
    CHECK(editNodeText(rootA, QStringLiteral("A dirty"), workspace.currentUndoStack()));

    CHECK(workspace.activateCanvas(b));
    QApplication::processEvents();
    QPointer<QGraphicsScene> sceneB(workspace.currentScene());
    QPointer<MindMapView> viewB(workspace.currentView());
    QPointer<QUndoStack> stackB(workspace.currentUndoStack());
    MindMapNode* rootB = rootOf(workspace.currentScene());
    CHECK(rootB);
    CHECK(editNodeText(rootB, QStringLiteral("B dirty"), workspace.currentUndoStack()));
    CHECK(modifiedCount == 2);

    const int modifiedBeforeReleaseAll = modifiedCount;
    workspace.releaseAll();
    QApplication::processEvents();

    CHECK(sceneA.isNull());
    CHECK(viewA.isNull());
    CHECK(stackA.isNull());
    CHECK(sceneB.isNull());
    CHECK(viewB.isNull());
    CHECK(stackB.isNull());
    CHECK(workspace.loadedCanvasCount() == 0);
    CHECK(workspace.currentScene() == nullptr);
    CHECK(workspace.currentView() == nullptr);
    CHECK(workspace.currentUndoStack() == nullptr);
    CHECK(modifiedCount == modifiedBeforeReleaseAll);
    CHECK(MindMapNode::s_undoStack == nullptr);

    // releaseAll 不写回文档，也不改文档状态。
    CHECK(!document.isDirty());
    CHECK(document.currentCanvasId() == b);
    CHECK(document.canvas(a)->root.value("text").toString() == QStringLiteral("A"));
    CHECK(document.canvas(b)->root.value("text").toString() == QStringLiteral("B"));

    // 重复调用与随后置空文档都必须安全。
    workspace.releaseAll();
    CHECK(workspace.loadedCanvasCount() == 0);
    workspace.setDocument(nullptr);
    QApplication::processEvents();
    CHECK(workspace.loadedCanvasCount() == 0);
    CHECK(workspace.currentScene() == nullptr);
    CHECK(modifiedCount == modifiedBeforeReleaseAll);

    // 释放后重新绑定同一文档：按文档当前画布（B）从原始 JSON 懒加载。
    workspace.setDocument(&document);
    QApplication::processEvents();
    CHECK(workspace.loadedCanvasCount() == 1);
    CHECK(document.currentCanvasId() == b);
    CHECK(workspace.currentScene() != nullptr);
    CHECK(workspace.currentView() != nullptr);
    CHECK(workspace.currentView()->zoomPercent() == 70); // 新运行时用 MindMapView 默认缩放
    MindMapNode* reloadedB = rootOf(workspace.currentScene());
    CHECK(reloadedB && reloadedB->nodeText() == QStringLiteral("B"));
    CHECK(modifiedCount == modifiedBeforeReleaseAll);
    return 0;
}

// 销毁含父子节点的画布：节点是独立 scene item，父子又互相递归 delete，
// 释放路径必须先拆树再清场景，不能双删后崩溃。
static int releaseSharedSceneTreeDoesNotDoubleFree() {
    MindMapDocument document = MindMapDocument::createNew();
    const QString a = document.currentCanvasId();
    document.setCanvasRoot(a, textRoot(QStringLiteral("A")));
    const QString b = document.addCanvas(QStringLiteral("B"));
    document.setCanvasRoot(b, treeRoot(QStringLiteral("B"), QStringLiteral("B child")));
    document.setCurrentCanvasId(a);
    document.markClean();

    CanvasWorkspace workspace;
    int modifiedCount = 0;
    QObject::connect(&workspace, &CanvasWorkspace::canvasModifiedChanged,
                     [&](const QString&, bool) { ++modifiedCount; });
    showAndLoad(workspace, document);
    CHECK(workspace.activateCanvas(b));
    QApplication::processEvents();
    CHECK(workspace.loadedCanvasCount() == 2);

    QGraphicsScene* sceneB = workspace.currentScene();
    CHECK(sceneB);
    MindMapNode* rootB = rootOf(sceneB);
    CHECK(rootB && rootB->nodeText() == QStringLiteral("B"));
    CHECK(rootB->childNodes().size() == 1);
    CHECK(rootB->childNodes().first()->nodeText() == QStringLiteral("B child"));
    // 场景中不止根一个节点 item，验证确实有多节点树被拆除。
    int nodeCount = 0;
    for (QGraphicsItem* item : sceneB->items()) {
        if (dynamic_cast<MindMapNode*>(item)) ++nodeCount;
    }
    CHECK(nodeCount == 2);

    QPointer<QGraphicsScene> sceneGuard(sceneB);
    workspace.releaseAll();
    QApplication::processEvents();
    CHECK(sceneGuard.isNull());
    CHECK(workspace.loadedCanvasCount() == 0);
    CHECK(workspace.currentScene() == nullptr);
    CHECK(MindMapNode::s_undoStack == nullptr);
    CHECK(modifiedCount == 0);
    return 0;
}

// 应用到所有画布：已加载（当前+隐藏）和未加载画布都能拿到同一套样式，
// 未加载画布通过文档 JSON 更新，且不因套样式而改动撤销栈状态。
static int applyStylesAcrossCanvases() {
    MindMapDocument document;
    QString a, b, c;
    populateDocument(document, &a, &b, &c);

    CanvasWorkspace workspace;
    showAndLoad(workspace, document);
    CHECK(workspace.loadedCanvasCount() == 1);
    CHECK(workspace.activateCanvas(b));
    CHECK(workspace.loadedCanvasCount() == 2);
    CHECK(workspace.activateCanvas(a));

    MindMapLevelStyles styles;
    styles.root.fontPointSize = 31;
    styles.root.fillColor = QColor(QStringLiteral("#123456"));
    styles.firstChild.fontPointSize = 22;
    styles.deeper.fontPointSize = 13;
    styles.rainbow.enabled = true;

    // 已加载画布（当前 A、隐藏 B）套用成功，未加载 C 返回 false。
    CHECK(workspace.applyStylesToLoadedCanvas(a, styles));
    CHECK(workspace.applyStylesToLoadedCanvas(b, styles));
    CHECK(!workspace.applyStylesToLoadedCanvas(c, styles));

    MindMapLevelStyles readA;
    CHECK(workspace.loadedCanvasStyles(a, &readA));
    CHECK(readA.root.fontPointSize == 31);
    CHECK(readA.root.fillColor == QColor(QStringLiteral("#123456")));
    CHECK(readA.rainbow.enabled);
    MindMapNode* rootA = rootOf(workspace.currentScene());
    CHECK(rootA && rootA->levelStyles().root.fontPointSize == 31);
    CHECK(rootA->levelStyles().firstChild.fontPointSize == 22);

    // 隐藏画布 B 同样已换样式。
    CHECK(workspace.activateCanvas(b));
    MindMapLevelStyles readB;
    CHECK(workspace.loadedCanvasStyles(b, &readB));
    CHECK(readB.root.fontPointSize == 31);
    CHECK(rootOf(workspace.currentScene())->levelStyles().root.fontPointSize == 31);

    // 未加载画布 C 仍读不出运行时样式；其文档 JSON 可被上层替换 styles。
    MindMapLevelStyles readC;
    CHECK(!workspace.loadedCanvasStyles(c, &readC));

    // 套样式本身不应改变撤销栈 clean 状态（A/B 无用户编辑）。
    CHECK(workspace.currentUndoStack() && workspace.currentUndoStack()->isClean());
    CHECK(!workspace.canvasHasUnsavedChanges(a));
    CHECK(!workspace.canvasHasUnsavedChanges(b));
    return 0;
}

static int progressAndPreload() {
    MindMapDocument document;
    QString a, b, c;
    populateDocument(document, &a, &b, &c);

    // 进度回调：未加载画布首次切换依次报 BuildingNodes、Finalizing 与 Layout；
    // 返回值和同步 activateCanvas() 一致，成功后当前画布切换。
    CanvasWorkspace workspace;
    showAndLoad(workspace, document);
    CHECK(workspace.currentScene() != nullptr);
    QVector<MindMapIO::LoadProgress::Stage> stages;
    int buildingCurrent = 0;
    int buildingTotal = 0;
    const bool activated = workspace.activateCanvasWithProgress(
        b, [&](const MindMapIO::LoadProgress& progress) {
            stages.append(progress.stage);
            if (progress.stage == MindMapIO::LoadProgress::Stage::BuildingNodes) {
                buildingCurrent = progress.current;
                buildingTotal = progress.total;
            }
            return true;
        });
    CHECK(activated);
    CHECK(workspace.currentScene() != nullptr);
    CHECK(document.currentCanvasId() == b);
    CHECK(workspace.loadedCanvasCount() == 2);
    CHECK(stages.size() >= 3);
    CHECK(stages.first() == MindMapIO::LoadProgress::Stage::BuildingNodes);
    CHECK(stages.contains(MindMapIO::LoadProgress::Stage::Finalizing));
    CHECK(stages.last() == MindMapIO::LoadProgress::Stage::Layout);
    CHECK(buildingTotal >= 1);
    CHECK(buildingCurrent == 1);

    // 重复激活当前画布不重建、也不报进度。
    int repeatReports = 0;
    CHECK(workspace.activateCanvasWithProgress(
        b, [&](const MindMapIO::LoadProgress&) { ++repeatReports; return true; }));
    CHECK(repeatReports == 0);

    // 取消（回调返回 false）时：当前画布不变、未加载画布不留半成品。
    const int loadedBefore = workspace.loadedCanvasCount();
    QGraphicsScene* sceneBefore = workspace.currentScene();
    CHECK(!workspace.activateCanvasWithProgress(
        c, [&](const MindMapIO::LoadProgress&) { return false; }));
    CHECK(workspace.currentScene() == sceneBefore);
    CHECK(document.currentCanvasId() == b);
    CHECK(workspace.loadedCanvasCount() == loadedBefore);
    CHECK(!workspace.isCanvasLoaded(c));

    // 布局阶段取消同样清理干净。
    CHECK(!workspace.activateCanvasWithProgress(
        c, [&](const MindMapIO::LoadProgress& progress) {
            return progress.stage != MindMapIO::LoadProgress::Stage::Layout;
        }));
    CHECK(workspace.currentScene() == sceneBefore);
    CHECK(document.currentCanvasId() == b);
    CHECK(workspace.loadedCanvasCount() == loadedBefore);
    CHECK(!workspace.isCanvasLoaded(c));

    // 预载：不改变当前文档/当前画布，不发视图或画布信号；setDocument 接管后
    // 当前画布就绪且只发出一次 viewCreated/currentCanvasChanged。
    MindMapDocument incoming = MindMapDocument::createNew();
    const QString incomingId = incoming.currentCanvasId();
    QJsonObject incomingRoot = textRoot(QStringLiteral("Incoming"));
    incomingRoot["preloadMarker"] = QStringLiteral("keep");
    CHECK(incoming.setCanvasRoot(incomingId, incomingRoot));

    CanvasWorkspace fresh;
    int viewCreatedCount = 0;
    int currentChangedCount = 0;
    QString lastCurrent;
    QObject::connect(&fresh, &CanvasWorkspace::viewCreated,
                     [&](MindMapView*) { ++viewCreatedCount; });
    QObject::connect(&fresh, &CanvasWorkspace::currentCanvasChanged,
                     [&](const QString& id) { ++currentChangedCount; lastCurrent = id; });

    MindMapDocument other = MindMapDocument::createNew();
    const QString otherId = other.currentCanvasId();
    CHECK(fresh.preloadCanvas(other, otherId));
    CHECK(fresh.currentScene() == nullptr);
    CHECK(viewCreatedCount == 0 && currentChangedCount == 0);

    // 预载与随后 setDocument 的文档/画布不一致时丢弃预载，按新文档重建。
    fresh.setDocument(&incoming);
    CHECK(fresh.currentScene() != nullptr);
    CHECK(lastCurrent == incomingId);
    CHECK(viewCreatedCount == 1);
    CHECK(fresh.loadedCanvasCount() == 1);
    CHECK(rootOf(fresh.currentScene())->nodeText() == QStringLiteral("Incoming"));
    CHECK(currentChangedCount == 1);

    // 正确的预载在 setDocument 时被接管：接管也会发一次 viewCreated/currentCanvasChanged。
    CanvasWorkspace takeover;
    int takeoverViews = 0;
    int takeoverCurrent = 0;
    QObject::connect(&takeover, &CanvasWorkspace::viewCreated,
                     [&](MindMapView*) { ++takeoverViews; });
    QObject::connect(&takeover, &CanvasWorkspace::currentCanvasChanged,
                     [&](const QString&) { ++takeoverCurrent; });
    MindMapDocument target = MindMapDocument::createNew();
    const QString targetId = target.currentCanvasId();
    CHECK(target.setCanvasRoot(targetId, textRoot(QStringLiteral("Preloaded"))));
    CHECK(takeover.preloadCanvas(target, targetId));
    // 预载已构建好节点，但还没成为当前画布。
    CHECK(takeover.currentScene() == nullptr);
    CHECK(takeover.loadedCanvasCount() == 0);
    takeover.setDocument(&target);
    CHECK(takeover.loadedCanvasCount() == 1);
    CHECK(takeover.currentScene() != nullptr);
    CHECK(rootOf(takeover.currentScene())->nodeText() == QStringLiteral("Preloaded"));
    CHECK(takeoverViews == 1);
    CHECK(takeoverCurrent == 1);

    // 未知画布预载失败；丢弃预载不影响当前文档与当前画布。
    CHECK(!takeover.preloadCanvas(target, QStringLiteral("missing-id")));
    takeover.discardPreloadedCanvas();
    CHECK(takeover.loadedCanvasCount() == 1);
    CHECK(takeover.currentScene() != nullptr);
    CHECK(takeover.activateCanvas(targetId));
    CHECK(takeover.loadedCanvasCount() == 1);
    return 0;
}

} // namespace

// 专注模式的小地图抑制：配置为常亮的小地图在抑制期间隐藏，解除后恢复按设置显示。
static int focusModeSuppressesMiniMap() {
    QTemporaryDir dir;
    CHECK(dir.isValid());
    const QSettings::Format oldFormat = QSettings::defaultFormat();
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, dir.path());
    {
        QSettings settings;
        settings.setValue(QStringLiteral("minimapMode"), QStringLiteral("always"));
    }

    QGraphicsScene scene;
    MindMapView view(&scene);
    view.resize(800, 600);
    auto* root = new MindMapNode(QStringLiteral("root"));
    scene.addItem(root);
    root->layoutTree(0, 0);
    root->adjustLayout();
    view.show();
    QApplication::processEvents();
    view.reloadMiniMapSettings();

    QWidget* miniMap = nullptr;
    for (QObject* child : view.children()) {
        if (child->inherits("MindMapMiniMap")) {
            miniMap = qobject_cast<QWidget*>(child);
            break;
        }
    }
    CHECK(miniMap != nullptr);
    CHECK(miniMap->isVisible());
    CHECK(!view.isMiniMapSuppressed());

    view.setMiniMapSuppressed(true);
    QApplication::processEvents();
    CHECK(view.isMiniMapSuppressed());
    CHECK(!miniMap->isVisible());

    // 抑制期间按设置重新加载也不能把常亮小地图叫出来。
    view.reloadMiniMapSettings();
    QApplication::processEvents();
    CHECK(!miniMap->isVisible());

    view.setMiniMapSuppressed(false);
    QApplication::processEvents();
    CHECK(!view.isMiniMapSuppressed());
    CHECK(miniMap->isVisible());

    QSettings::setDefaultFormat(oldFormat);
    return 0;
}

// ESC 不再结束节点编辑，也不在选中节点时退出应用；Enter 仍能正常结束编辑。
static int escapeKeepsNodeEditing() {
    QGraphicsScene scene;
    MindMapView view(&scene);
    view.resize(800, 600);
    auto* root = new MindMapNode(QStringLiteral("root"));
    scene.addItem(root);
    root->layoutTree(0, 0);
    root->adjustLayout();
    view.show();
    QApplication::processEvents();

    root->setNodeSelected(true);
    root->startEdit();
    QApplication::processEvents();
    CHECK(root->isEditing());
    auto* block = root->editingTextBlock();
    CHECK(block && block->textItem());

    // 文本项收到 ESC：编辑应保持。
    QKeyEvent escText(QEvent::KeyPress, Qt::Key_Escape, Qt::NoModifier);
    QApplication::sendEvent(block->textItem(), &escText);
    QApplication::processEvents();
    CHECK(root->isEditing());

    // 视图收到 ESC：编辑同样保持。
    QKeyEvent escView(QEvent::KeyPress, Qt::Key_Escape, Qt::NoModifier);
    QApplication::sendEvent(&view, &escView);
    QApplication::processEvents();
    CHECK(root->isEditing());

    // Enter 仍可结束编辑。
    QKeyEvent enter(QEvent::KeyPress, Qt::Key_Return, Qt::NoModifier);
    QApplication::sendEvent(&view, &enter);
    QApplication::processEvents();
    CHECK(!root->isEditing());
    CHECK(root->isNodeSelected());

    // 选中但未编辑时 ESC 不再退出应用。
    QKeyEvent escSelected(QEvent::KeyPress, Qt::Key_Escape, Qt::NoModifier);
    QApplication::sendEvent(&view, &escSelected);
    QApplication::processEvents();
    CHECK(root->isNodeSelected());
    CHECK(!root->isEditing());
    return 0;
}

int main(int argc, char** argv) {
    QApplication app(argc, argv);
    CHECK(contentAndHistoryIsolation() == 0);
    CHECK(lazyLoadingAndSignals() == 0);
    CHECK(viewStatePersistsAcrossSwitches() == 0);
    CHECK(directEndInteractionPreservesViewState() == 0);
    CHECK(switchingWhileEditingCommitsToOldCanvas() == 0);
    CHECK(syncWritesOnlyLoadedCanvases() == 0);
    CHECK(releaseCleansRuntimesAndCurrentSelection() == 0);
    CHECK(releaseAllIsSafeWhenReplacingDocument() == 0);
    CHECK(releaseSharedSceneTreeDoesNotDoubleFree() == 0);
    CHECK(applyStylesAcrossCanvases() == 0);
    CHECK(progressAndPreload() == 0);
    CHECK(focusModeSuppressesMiniMap() == 0);
    CHECK(escapeKeepsNodeEditing() == 0);
    qDebug() << "MindMapCanvasWorkspaceTest passed";
    return 0;
}
