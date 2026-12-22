#include "../MindMapNode.h"
#include "../MindMapBlock.h"
#include "../MindMapInteractionSettings.h"
#include "../MindMapView.h"
#include "../MainWindow.h"
#include <QAction>
#include <QApplication>
#include <QContextMenuEvent>
#include <QMenu>
#include <QShortcut>
#include <QMouseEvent>
#include <QSettings>
#include <QTimer>
#include <QTemporaryDir>
#include <QGraphicsScene>
#include <QInputMethodEvent>
#include <QTextBlock>
#include <QTextLayout>
#include <QDebug>
#include <QPointF>
#include <QVector>
#include <cmath>
#include <memory>

#define CHECK(condition) do { if (!(condition)) { qCritical() << "Failed at" << __LINE__ << #condition; return 1; } } while (false)

// 测试隔离 QSettings：所有“选中即编辑”测试写临时 ini，不碰用户真实配置。
struct ScopedAutoEditSetting {
    QString oldOrg = QCoreApplication::organizationName();
    QString oldApp = QCoreApplication::applicationName();
    QSettings::Format oldFormat = QSettings::defaultFormat();
    QTemporaryDir dir;

    explicit ScopedAutoEditSetting(bool enabled = true) {
        QSettings::setDefaultFormat(QSettings::IniFormat);
        QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, dir.path());
        QCoreApplication::setOrganizationName(QStringLiteral("leap-tests"));
        QCoreApplication::setApplicationName(QStringLiteral("select-to-edit-test"));
        QSettings settings;
        settings.setValue(MindMapInteraction::autoEditOnSelectKey(), enabled);
        settings.sync();
    }

    ~ScopedAutoEditSetting() {
        QCoreApplication::setOrganizationName(oldOrg);
        QCoreApplication::setApplicationName(oldApp);
        QSettings::setDefaultFormat(oldFormat);
    }
};

static bool samePoint(const QPointF& a, const QPointF& b) {
    return std::abs(a.x() - b.x()) < 0.01 && std::abs(a.y() - b.y()) < 0.01;
}

// 收集整棵树的坐标，用于比较两次重排结果是否一致。
static void collectPositions(MindMapNode* node, QVector<QPointF>& out) {
    out.append(node->pos());
    for (auto* child : node->childNodes()) {
        collectPositions(child, out);
    }
}

static QVector<QPointF> collectPositions(MindMapNode* root) {
    QVector<QPointF> out;
    collectPositions(root, out);
    return out;
}

static void canonicalLayout(MindMapNode* root) {
    root->clearEdges();
    root->layoutTree(0, 0);
    root->adjustLayout();
    root->updateAllEdges();
}

// 布局入口必须是幂等的：同样的树连续重排多次，坐标不能漂移。
// 历史上 layoutTree() 的 y 参数被当作「节点 y」传入 root->pos().y()，
// 而它实际是「子树顶部」，于是每次重排根节点都向下累积半个子树高度；
// 等到别处用 layoutTree(0, 0) 重建布局时，整张图就会突然弹回。
static int layoutIsIdempotent() {
    std::unique_ptr<MindMapNode> root(new MindMapNode("root"));
    auto* a = new MindMapNode("a");
    auto* b = new MindMapNode("b");
    auto* c = new MindMapNode("c");
    root->addChild(a);
    root->addChild(b);
    root->addChild(c);
    a->addChild(new MindMapNode("a1"));
    a->addChild(new MindMapNode("a2"));
    b->addChild(new MindMapNode("b1"));

    canonicalLayout(root.get());
    const QVector<QPointF> first = collectPositions(root.get());

    canonicalLayout(root.get());
    const QVector<QPointF> second = collectPositions(root.get());
    CHECK(first.size() == second.size());
    for (int i = 0; i < first.size(); ++i) {
        CHECK(samePoint(first[i], second[i]));
    }

    // 再多跑几轮，确认没有「每轮移动一点点」的累积误差。
    for (int round = 0; round < 5; ++round) {
        canonicalLayout(root.get());
        const QVector<QPointF> again = collectPositions(root.get());
        for (int i = 0; i < first.size(); ++i) {
            CHECK(samePoint(first[i], again[i]));
        }
    }
    return 0;
}

// 规范原点与树之前的位置无关：先把根节点随便挪开，再 layoutTree(0, 0)
// 必须回到同一组坐标。设置面板刷新、命令撤销/重做、收尾编辑都依赖这条，
// 否则不同入口会得到两套绝对坐标，画面就在两者之间来回跳。
static int canonicalOriginIgnoresPriorPosition() {
    std::unique_ptr<MindMapNode> root(new MindMapNode("root"));
    auto* child = new MindMapNode("child");
    root->addChild(child);
    child->addChild(new MindMapNode("grandchild"));

    canonicalLayout(root.get());
    const QVector<QPointF> baseline = collectPositions(root.get());

    const qreal dx = 137.0;
    const qreal dy = -412.0;
    root->setPos(root->pos() + QPointF(dx, dy));
    child->setPos(child->pos() + QPointF(dx / 2.0, dy / 2.0));

    canonicalLayout(root.get());
    const QVector<QPointF> restored = collectPositions(root.get());
    CHECK(baseline.size() == restored.size());
    for (int i = 0; i < baseline.size(); ++i) {
        CHECK(samePoint(baseline[i], restored[i]));
    }
    return 0;
}

// adjustLayout() 只能向下推开重叠，不能把整棵树往上抬；重复调用同样必须幂等。
static int adjustLayoutIsIdempotent() {
    std::unique_ptr<MindMapNode> root(new MindMapNode("root"));
    auto* a = new MindMapNode("a");
    auto* b = new MindMapNode("b");
    root->addChild(a);
    root->addChild(b);

    canonicalLayout(root.get());
    const QVector<QPointF> once = collectPositions(root.get());

    root->adjustLayout();
    root->adjustLayout();
    const QVector<QPointF> thrice = collectPositions(root.get());
    CHECK(once.size() == thrice.size());
    for (int i = 0; i < once.size(); ++i) {
        CHECK(samePoint(once[i], thrice[i]));
    }
    return 0;
}

// 把 layoutTree() 的 y 语义钉住：y 是「子树顶部」，不是节点自身的 y。
// 这正是当年设置面板传入 root->pos().y() 就导致每次刷新都向下累积的原因；
// 如果以后有人改了语义，这条断言会先失败，提醒同步所有调用点。
static int layoutTreeYIsSubtreeTop() {
    std::unique_ptr<MindMapNode> root(new MindMapNode("root"));
    root->addChild(new MindMapNode("a"));
    root->addChild(new MindMapNode("b"));
    root->addChild(new MindMapNode("c"));

    canonicalLayout(root.get());
    const qreal canonicalY = root->pos().y();

    // 有子节点时，子树高度大于节点自身高度，节点在垂直方向居中，
    // 所以「规范原点的 y」会被推到 0 以下（居中在 0..height 之间）。
    CHECK(root->calcRequiredHeight() > root->rect().height());
    // 节点在子树内垂直居中：以 0 为子树顶部时，节点 y 会被推正。
    CHECK(canonicalY > 0.0);

    // 用规范 y 再重排一次不应移动：说明传 0 才是固定点。
    root->layoutTree(0, 0);
    CHECK(samePoint(QPointF(root->pos().x(), root->pos().y()), QPointF(0.0, canonicalY)));

    // 反过来，把节点自身 pos().y() 当作子树顶部传进去，根节点会被再推下去
    // 半个子树高度——这就是历史 bug 的形态（这里固化它的方向，避免调用点回退）。
    const qreal before = root->pos().y();
    root->layoutTree(0, before);
    CHECK(root->pos().y() > before);
    return 0;
}

// 布局本身不受 scene 影响：挂在场景里（有 view 的路径会走
// relayoutKeepingViewport）也不能改变节点坐标的规范性。
static int layoutWorksInsideScene() {
    QGraphicsScene scene;
    auto* root = new MindMapNode("root");
    scene.addItem(root);
    root->addChild(new MindMapNode("c1"));
    root->addChild(new MindMapNode("c2"));

    canonicalLayout(root);
    const QVector<QPointF> baseline = collectPositions(root);
    const QPointF firstRoot = root->pos();

    canonicalLayout(root);
    const QVector<QPointF> again = collectPositions(root);
    CHECK(baseline.size() == again.size());
    for (int i = 0; i < baseline.size(); ++i) {
        CHECK(samePoint(baseline[i], again[i]));
    }
    CHECK(samePoint(root->pos(), firstRoot));
    return 0;
}

// 输入法预输入（拼音）必须与已提交文字走同一套尺寸计算：拼音阶段节点
// 按预输入的自然宽度扩宽，提交后按真实文字收缩，并且文字实际高度始终
// 被节点高度容纳。历史上预输入既不算宽度也不算「有内容」，空节点因此
// 先按 20px 宽测高、再把文本宽度收窄，拼音折行后溢出到节点边框下方。
static int preeditCountsAsCommittedText() {
    QGraphicsScene scene;
    auto* node = new MindMapNode(QString());
    scene.addItem(node);
    node->startEdit();

    CHECK(!node->blocks().isEmpty());
    auto* block = static_cast<TextBlock*>(node->blocks().first());
    CHECK(block->type() == BlockType::Text);
    auto* item = block->textItem();
    CHECK(item);
    scene.setFocusItem(item);

    // 空节点与一般节点同宽：初始文本宽度为最小值 60，不再是宽高比 20。
    const qreal blankWidth = node->rect().width();
    CHECK(blankWidth >= 60.0);

    const QString pinyin = QStringLiteral("qian'zong'ren'dai");
    QInputMethodEvent preeditEvent(pinyin, {});
    QApplication::sendEvent(&scene, &preeditEvent);

    QTextLayout* layout = item->textCursor().block().layout();
    CHECK(layout && layout->preeditAreaText() == pinyin);
    CHECK(layout->lineCount() > 0);

    // 预输入计入自然宽度，节点变宽；节点高度按同一宽度下的文本高度计算。
    CHECK(node->rect().width() > blankWidth);
    CHECK(item->boundingRect().height() <= node->rect().height() + 0.5);

    const qreal preeditWidth = node->rect().width();
    QInputMethodEvent commitEvent;
    commitEvent.setCommitString(QStringLiteral("前纵韧带"));
    QApplication::sendEvent(&scene, &commitEvent);

    CHECK(item->textCursor().block().layout()->preeditAreaText().isEmpty());
    CHECK(node->rect().width() < preeditWidth);
    CHECK(node->rect().width() >= 60.0);
    CHECK(item->boundingRect().height() <= node->rect().height() + 0.5);
    return 0;
}

// 结束编辑时必须丢弃未提交的输入法预编辑：正文只保留已提交文字，布局里
// 不能继续留着预编辑，否则会残留组合状态或把拼音串到下一次编辑。
static int finishEditDiscardsPreedit() {
    QGraphicsScene scene;
    auto* node = new MindMapNode(QStringLiteral("abc"));
    scene.addItem(node);
    node->startEdit();

    CHECK(!node->blocks().isEmpty());
    auto* block = static_cast<TextBlock*>(node->blocks().first());
    auto* item = block->textItem();
    CHECK(item);
    scene.setFocusItem(item);

    const QString pinyin = QStringLiteral("ni");
    QInputMethodEvent preeditEvent(pinyin, {});
    QApplication::sendEvent(&scene, &preeditEvent);
    CHECK(item->hasActivePreedit());

    node->finishEdit(false);
    CHECK(!item->hasActivePreedit());
    CHECK(node->allText() == QStringLiteral("abc"));
    CHECK(item->toPlainText() == QStringLiteral("abc"));
    return 0;
}

// 选中态续接键的纯判定：只认无 Shift/Ctrl/Alt/Meta 的单 Enter/Tab。
static int autoContinueKeyPredicate() {
    using MindMapInteraction::isPlainEnterOrTab;
    CHECK(isPlainEnterOrTab(Qt::Key_Return, Qt::NoModifier));
    CHECK(isPlainEnterOrTab(Qt::Key_Enter, Qt::KeypadModifier));
    CHECK(isPlainEnterOrTab(Qt::Key_Tab, Qt::NoModifier));
    CHECK(!isPlainEnterOrTab(Qt::Key_Return, Qt::ShiftModifier));
    CHECK(!isPlainEnterOrTab(Qt::Key_Tab, Qt::ShiftModifier));
    CHECK(!isPlainEnterOrTab(Qt::Key_Return, Qt::ControlModifier));
    CHECK(!isPlainEnterOrTab(Qt::Key_Tab, Qt::AltModifier));
    CHECK(!isPlainEnterOrTab(Qt::Key_Return, Qt::MetaModifier));
    CHECK(!isPlainEnterOrTab(Qt::Key_A, Qt::NoModifier));
    return 0;
}

// 新流程分两步：
// 1) 编辑态按单 Enter / Tab 只退出编辑（节点保持选中，不建节点）；
// 2) 选中态再按单 Enter / Tab，新建同级/子节点并让新节点进入编辑。
// Shift+Enter、Shift+Tab、自动重复不参与。
static int enterTabTwoStepFlow() {
    ScopedAutoEditSetting settingScope;
    CHECK(settingScope.dir.isValid());

    MindMapNode::setUndoStack(nullptr);

    QGraphicsScene scene;
    MindMapView view(&scene);
    view.resize(800, 600);
    auto* root = new MindMapNode(QStringLiteral("root"));
    scene.addItem(root);
    auto* child = new MindMapNode(QStringLiteral("child"));
    root->addChild(child);
    scene.addItem(child);
    root->layoutTree(0, 0);
    root->adjustLayout();
    view.setSceneRect(scene.itemsBoundingRect().adjusted(-200, -200, 200, 200));
    view.show();
    QApplication::processEvents();

    child->setNodeSelected(true);
    child->startEdit();

    // 第一步：编辑态单 Enter 只退出编辑，不新建节点。
    QKeyEvent enter(QEvent::KeyPress, Qt::Key_Return, Qt::NoModifier);
    QApplication::sendEvent(&view, &enter);
    CHECK(!child->isEditing());
    CHECK(child->isNodeSelected());
    CHECK(root->childNodes().size() == 1);

    // 第二步：选中态单 Enter 新建同级节点并让新节点进入编辑。
    QApplication::sendEvent(&view, &enter);
    CHECK(root->childNodes().size() == 2);
    MindMapNode* sibling = root->childNodes().at(1);
    CHECK(sibling != child);
    CHECK(!child->isEditing());
    CHECK(sibling->isEditing());
    CHECK(sibling->isNodeSelected());

    // 编辑态单 Tab 只退出编辑，不建子节点。
    QKeyEvent tab(QEvent::KeyPress, Qt::Key_Tab, Qt::NoModifier);
    QApplication::sendEvent(&view, &tab);
    CHECK(!sibling->isEditing());
    CHECK(sibling->isNodeSelected());
    CHECK(sibling->childNodes().isEmpty());

    // 选中态单 Tab 新建子节点，新节点进入编辑。
    QApplication::sendEvent(&view, &tab);
    CHECK(sibling->childNodes().size() == 1);
    MindMapNode* grandchild = sibling->childNodes().first();
    CHECK(grandchild->isEditing());
    CHECK(grandchild->isNodeSelected());

    // 编辑态 Shift+Enter 仍是段内换行，不退出编辑、不建同级节点。
    const int beforeChildren = sibling->childNodes().size();
    QKeyEvent shiftEnter(QEvent::KeyPress, Qt::Key_Return, Qt::ShiftModifier);
    QApplication::sendEvent(&view, &shiftEnter);
    CHECK(grandchild->isEditing());
    CHECK(sibling->childNodes().size() == beforeChildren);

    // 自动重复的 Tab 必须被吞掉：不建节点，也不退出编辑。
    QKeyEvent repeatTab(QEvent::KeyPress, Qt::Key_Tab, Qt::NoModifier,
                        QStringLiteral("\t"), true);
    QApplication::sendEvent(&view, &repeatTab);
    CHECK(grandchild->isEditing());
    CHECK(sibling->childNodes().size() == beforeChildren);
    return 0;
}

static void sendLeftClick(MindMapView& view, const QPoint& pos,
                          Qt::KeyboardModifiers modifiers = Qt::NoModifier) {
    const QPointF global = view.viewport()->mapToGlobal(pos);
    QMouseEvent press(QEvent::MouseButtonPress, pos, global, Qt::LeftButton, Qt::LeftButton,
                      modifiers);
    QApplication::sendEvent(view.viewport(), &press);
    QMouseEvent release(QEvent::MouseButtonRelease, pos, global, Qt::LeftButton, Qt::NoButton,
                        modifiers);
    QApplication::sendEvent(view.viewport(), &release);
}

// 左键点击是唯一能触发“选中即编辑”的手势：
// 空闲节点点击进入编辑；已选中节点再次点击也进入编辑；Ctrl 点选不进编辑；
// 真正拖动节点也不进编辑。
static int clickToEditTrigger() {
    ScopedAutoEditSetting settingScope;
    CHECK(settingScope.dir.isValid());
    MindMapNode::setUndoStack(nullptr);

    QGraphicsScene scene;
    MindMapView view(&scene);
    view.resize(800, 600);
    auto* root = new MindMapNode(QStringLiteral("root"));
    scene.addItem(root);
    auto* child = new MindMapNode(QStringLiteral("child"));
    root->addChild(child);
    scene.addItem(child);
    root->layoutTree(0, 0);
    root->adjustLayout();
    view.setSceneRect(scene.itemsBoundingRect().adjusted(-200, -200, 200, 200));
    view.show();
    QApplication::processEvents();
    view.centerOn(child);
    QApplication::processEvents();

    view.clearNodeSelection();
    const QPoint pos = view.mapFromScene(child->mapToScene(child->rect().center()));

    sendLeftClick(view, pos);
    CHECK(child->isNodeSelected());
    CHECK(child->isEditing());

    // Esc 退出编辑后节点仍选中；再点一次仍应进入编辑。
    child->finishEdit(false);
    CHECK(!child->isEditing());
    CHECK(child->isNodeSelected());
    sendLeftClick(view, pos);
    CHECK(child->isEditing());

    // Ctrl 点选即使最终只有一个节点，也只选中，不进入编辑。
    child->finishEdit(false);
    view.clearNodeSelection();
    sendLeftClick(view, pos, Qt::ControlModifier);
    CHECK(child->isNodeSelected());
    CHECK(!child->isEditing());

    // 按住左键真正拖动（超过阈值）后松开，不能当成点击进入编辑。
    child->finishEdit(false);
    view.clearNodeSelection();
    const QPoint dragAway = pos + QPoint(60, 0);
    const QPointF global = view.viewport()->mapToGlobal(pos);
    QMouseEvent press(QEvent::MouseButtonPress, pos, global, Qt::LeftButton, Qt::LeftButton,
                      Qt::NoModifier);
    QApplication::sendEvent(view.viewport(), &press);
    QMouseEvent move(QEvent::MouseMove, dragAway, view.viewport()->mapToGlobal(dragAway),
                     Qt::NoButton, Qt::LeftButton, Qt::NoModifier);
    QApplication::sendEvent(view.viewport(), &move);
    QMouseEvent release(QEvent::MouseButtonRelease, dragAway,
                        view.viewport()->mapToGlobal(dragAway), Qt::LeftButton, Qt::NoButton,
                        Qt::NoModifier);
    QApplication::sendEvent(view.viewport(), &release);
    CHECK(!child->isEditing());
    return 0;
}

static void sendContextMenu(MindMapView& view, const QPoint& pos) {
    const QPoint global = view.viewport()->mapToGlobal(pos);
    QContextMenuEvent event(QContextMenuEvent::Mouse, pos, global);
    QApplication::sendEvent(view.viewport(), &event);
}

// 节点右键菜单常驻：空闲节点右键会先选中它并弹出节点菜单，不进入编辑；
// 根节点的剪切/删除禁用。菜单用定时器检查后关闭，避免测试被模态菜单卡住。
static int nodeContextMenuForIdleAndRoot() {
    ScopedAutoEditSetting settingScope;
    CHECK(settingScope.dir.isValid());

    QGraphicsScene scene;
    MindMapView view(&scene);
    view.resize(800, 600);
    auto* root = new MindMapNode(QStringLiteral("root"));
    scene.addItem(root);
    auto* child = new MindMapNode(QStringLiteral("child"));
    root->addChild(child);
    scene.addItem(child);
    root->layoutTree(0, 0);
    root->adjustLayout();
    view.setSceneRect(scene.itemsBoundingRect().adjusted(-200, -200, 200, 200));
    view.show();
    QApplication::processEvents();

    view.clearNodeSelection();
    view.centerOn(child);
    QApplication::processEvents();
    const QPoint childPos = view.mapFromScene(child->mapToScene(child->rect().center()));

    bool childMenuSeen = false;
    bool childActionsOk = false;
    QTimer::singleShot(50, &view, [&]() {
        auto* menu = qobject_cast<QMenu*>(QApplication::activePopupWidget());
        if (!menu) return;
        childMenuSeen = true;
        QAction* copy = menu->findChild<QAction*>(QStringLiteral("nodeMenuCopy"));
        QAction* cut = menu->findChild<QAction*>(QStringLiteral("nodeMenuCut"));
        QAction* del = menu->findChild<QAction*>(QStringLiteral("nodeMenuDelete"));
        childActionsOk = copy && cut && del && copy->isEnabled() && cut->isEnabled()
            && del->isEnabled();
        menu->close();
    });
    sendContextMenu(view, childPos);
    CHECK(childMenuSeen);
    CHECK(childActionsOk);
    CHECK(child->isNodeSelected());
    CHECK(!child->isEditing());

    view.centerOn(root);
    QApplication::processEvents();
    const QPoint rootPos = view.mapFromScene(root->mapToScene(root->rect().center()));
    bool rootMenuSeen = false;
    bool rootActionsOk = false;
    QTimer::singleShot(50, &view, [&]() {
        auto* menu = qobject_cast<QMenu*>(QApplication::activePopupWidget());
        if (!menu) return;
        rootMenuSeen = true;
        QAction* copy = menu->findChild<QAction*>(QStringLiteral("nodeMenuCopy"));
        QAction* cut = menu->findChild<QAction*>(QStringLiteral("nodeMenuCut"));
        QAction* del = menu->findChild<QAction*>(QStringLiteral("nodeMenuDelete"));
        rootActionsOk = copy && cut && del && copy->isEnabled() && !cut->isEnabled()
            && !del->isEnabled();
        menu->close();
    });
    sendContextMenu(view, rootPos);
    CHECK(rootMenuSeen);
    CHECK(rootActionsOk);
    CHECK(root->isNodeSelected());
    CHECK(!root->isEditing());
    return 0;
}

// 另一个节点正在编辑并带未提交预编辑时，右键空闲节点：
// 先结束旧编辑并丢弃预编辑，再只选中右键目标并弹菜单，目标不进入编辑。
static int contextMenuCommitsEditingNodeAndDropsPreedit() {
    ScopedAutoEditSetting settingScope;
    CHECK(settingScope.dir.isValid());

    QGraphicsScene scene;
    MindMapView view(&scene);
    view.resize(800, 600);
    auto* root = new MindMapNode(QStringLiteral("root"));
    scene.addItem(root);
    auto* editing = new MindMapNode(QStringLiteral("editing"));
    auto* target = new MindMapNode(QStringLiteral("target"));
    root->addChild(editing);
    root->addChild(target);
    scene.addItem(editing);
    scene.addItem(target);
    root->layoutTree(0, 0);
    root->adjustLayout();
    view.setSceneRect(scene.itemsBoundingRect().adjusted(-200, -200, 200, 200));
    view.show();
    QApplication::processEvents();

    view.clearNodeSelection();
    editing->setNodeSelected(true);
    editing->startEdit();
    auto* editingItem = static_cast<TextBlock*>(editing->blocks().first())->textItem();
    QInputMethodEvent preedit(QStringLiteral("ni"), {});
    QApplication::sendEvent(&scene, &preedit);
    CHECK(editingItem->hasActivePreedit());

    view.centerOn(target);
    QApplication::processEvents();
    const QPoint targetPos = view.mapFromScene(target->mapToScene(target->rect().center()));
    bool menuSeen = false;
    QTimer::singleShot(50, &view, [&]() {
        auto* menu = qobject_cast<QMenu*>(QApplication::activePopupWidget());
        if (!menu) return;
        menuSeen = true;
        menu->close();
    });
    sendContextMenu(view, targetPos);
    CHECK(menuSeen);
    CHECK(!editing->isEditing());
    CHECK(!editingItem->hasActivePreedit());
    CHECK(!editing->isNodeSelected());
    CHECK(target->isNodeSelected());
    CHECK(!target->isEditing());
    return 0;
}

// 方向键只做单选节点的导航；多选或无选中时按方向键必须完全没有效果
// （既不能移动节点位置，也不能把视口滚走）。
static int arrowKeysOnlyNavigateSingleSelection() {
    MindMapNode::setUndoStack(nullptr);

    QGraphicsScene scene;
    MindMapView view(&scene);
    view.resize(800, 600);
    auto* root = new MindMapNode(QStringLiteral("root"));
    scene.addItem(root);
    auto* a = new MindMapNode(QStringLiteral("a"));
    auto* b = new MindMapNode(QStringLiteral("b"));
    auto* c = new MindMapNode(QStringLiteral("c"));
    root->addChild(a);
    root->addChild(b);
    root->addChild(c);
    scene.addItem(a);
    scene.addItem(b);
    scene.addItem(c);
    root->layoutTree(0, 0);
    root->adjustLayout();
    view.setSceneRect(scene.itemsBoundingRect().adjusted(-200, -200, 200, 200));
    view.show();
    QApplication::processEvents();

    auto sendKey = [&view](int key, Qt::KeyboardModifiers mods = Qt::NoModifier) {
        QKeyEvent event(QEvent::KeyPress, key, mods);
        QApplication::sendEvent(&view, &event);
        QApplication::processEvents();
    };

    // 单选：上下方向键按兄弟顺序导航，位置不变。
    a->setNodeSelected(true);
    const QPointF aPos = a->pos();
    const QPointF bPos = b->pos();
    sendKey(Qt::Key_Down);
    CHECK(b->isNodeSelected());
    CHECK(!a->isNodeSelected());
    CHECK(a->pos() == aPos);
    CHECK(b->pos() == bPos);

    // 多选（两个兄弟 + 甚至带父节点）：方向键既不改选中，也不挪位置。
    a->setNodeSelected(true);
    CHECK(view.selectedNodeCount() == 2);
    const QPointF aBefore = a->pos();
    const QPointF bBefore = b->pos();
    sendKey(Qt::Key_Left);
    sendKey(Qt::Key_Right);
    sendKey(Qt::Key_Up);
    sendKey(Qt::Key_Down);
    sendKey(Qt::Key_Left, Qt::ShiftModifier);
    CHECK(a->isNodeSelected());
    CHECK(b->isNodeSelected());
    CHECK(!c->isNodeSelected());
    CHECK(a->pos() == aBefore);
    CHECK(b->pos() == bBefore);

    // 多选并且当前有子节点被选中时，也不能落进单选导航分支。
    view.clearNodeSelection();
    CHECK(view.selectedNodeCount() == 0);
    const QPointF cBefore = c->pos();
    sendKey(Qt::Key_Left);
    CHECK(c->pos() == cBefore);
    CHECK(view.selectedNodeCount() == 0);

    // 单选恢复：左右方向键回到「父 / 第一个子」的导航语义。
    view.clearNodeSelection();
    b->setNodeSelected(true);
    sendKey(Qt::Key_Left);
    CHECK(root->isNodeSelected());
    CHECK(!b->isNodeSelected());
    sendKey(Qt::Key_Right);
    CHECK(a->isNodeSelected());
    CHECK(!root->isNodeSelected());
    CHECK(a->pos() == aPos);
    return 0;
}

// 全局快捷键：概要(Ctrl+Shift+S)、连线(Ctrl+Shift+L)、缩放(Ctrl+= / - / 0)、
// 设置(Ctrl+,)、帮助(F1)。直接检查 QShortcut 的按键序列，并通过激活信号验证
// 它们确实连到了对应的工具栏处理路径（概要/连线/缩放）。
static int globalShortcutBindings() {
    // 隔离 QSettings：MainWindow 构造时会读 eulaAccepted、主题、小地图等设置。
    const QString oldOrg = QCoreApplication::organizationName();
    const QString oldApp = QCoreApplication::applicationName();
    const QSettings::Format oldFormat = QSettings::defaultFormat();
    QTemporaryDir dir;
    CHECK(dir.isValid());
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, dir.path());
    QCoreApplication::setOrganizationName(QStringLiteral("leap-shortcut-test"));
    QCoreApplication::setApplicationName(QStringLiteral("shortcut-test"));
    {
        QSettings eula(QStringLiteral("刘羽林"), QStringLiteral("leap"));
        eula.setValue(QStringLiteral("eulaAccepted"), true);
        eula.sync();
    }

    MindMapNode::setUndoStack(nullptr);
    {
        MainWindow window;
        window.resize(900, 700);
        MindMapView* view = window.findChild<MindMapView*>();
        CHECK(view != nullptr);

        auto shortcut = [&window](const char* name) -> QShortcut* {
            return window.findChild<QShortcut*>(QString::fromLatin1(name));
        };
        QShortcut* addSummaryShortcut = shortcut("shortcutAddSummary");
        QShortcut* addLinkShortcut = shortcut("shortcutAddLink");
        QShortcut* zoomInShortcut = shortcut("shortcutZoomIn");
        QShortcut* zoomOutShortcut = shortcut("shortcutZoomOut");
        QShortcut* fitToWindowShortcut = shortcut("shortcutFitToWindow");
        QShortcut* settingsShortcut = shortcut("shortcutSettings");
        QShortcut* helpShortcut = shortcut("shortcutHelp");
        CHECK(addSummaryShortcut && addLinkShortcut && zoomInShortcut && zoomOutShortcut
              && fitToWindowShortcut && settingsShortcut && helpShortcut);

        CHECK(addSummaryShortcut->key() == QKeySequence(QStringLiteral("Ctrl+Shift+S")));
        CHECK(addLinkShortcut->key() == QKeySequence(QStringLiteral("Ctrl+Shift+L")));
        CHECK(zoomInShortcut->key() == QKeySequence(QStringLiteral("Ctrl+=")));
        CHECK(zoomOutShortcut->key() == QKeySequence(QStringLiteral("Ctrl+-")));
        CHECK(fitToWindowShortcut->key() == QKeySequence(QStringLiteral("Ctrl+0")));
        CHECK(settingsShortcut->key() == QKeySequence(QStringLiteral("Ctrl+,")));
        CHECK(helpShortcut->key() == QKeySequence(QStringLiteral("F1")));

        QGraphicsScene* scene = view->scene();
        CHECK(scene != nullptr);
        MindMapNode* root = nullptr;
        for (auto* item : scene->items()) {
            if (auto* node = dynamic_cast<MindMapNode*>(item)) {
                if (!node->parentNode()) { root = node; break; }
            }
        }
        CHECK(root != nullptr);
        CHECK(root->childNodes().size() >= 2);
        MindMapNode* first = root->childNodes().at(0);
        MindMapNode* second = root->childNodes().at(1);
        QApplication::processEvents();

        // 连线：选中两个节点直接建连线。
        view->clearNodeSelection();
        first->setNodeSelected(true);
        second->setNodeSelected(true);
        CHECK(view->selectedNodeCount() == 2);
        QMetaObject::invokeMethod(shortcut("shortcutAddLink"), "activated");
        QApplication::processEvents();
        CHECK(root->relationshipItems().size() == 1);

        // 连线：单选时进入连线模式，再按一次取消。
        view->clearNodeSelection();
        root->setNodeSelected(true);
        QMetaObject::invokeMethod(shortcut("shortcutAddLink"), "activated");
        QApplication::processEvents();
        CHECK(view->isInLinkMode());
        QMetaObject::invokeMethod(shortcut("shortcutAddLink"), "activated");
        QApplication::processEvents();
        CHECK(!view->isInLinkMode());

        // 概要：选中两个兄弟节点后按快捷键创建概要。
        view->clearNodeSelection();
        first->setNodeSelected(true);
        second->setNodeSelected(true);
        CHECK(view->selectedNodeCount() == 2);
        QMetaObject::invokeMethod(shortcut("shortcutAddSummary"), "activated");
        QApplication::processEvents();
        CHECK(root->summaryNodes().size() == 1);

        // 缩放：+10% / -10%，再适应窗口。
        view->setZoomPercent(100);
        QMetaObject::invokeMethod(shortcut("shortcutZoomIn"), "activated");
        QApplication::processEvents();
        CHECK(view->zoomPercent() == 110);
        QMetaObject::invokeMethod(shortcut("shortcutZoomOut"), "activated");
        QApplication::processEvents();
        CHECK(view->zoomPercent() == 100);
        view->setZoomPercent(400);
        CHECK(view->zoomPercent() == 400);
        QMetaObject::invokeMethod(fitToWindowShortcut, "activated");
        QApplication::processEvents();
        CHECK(view->zoomPercent() < 400);
        CHECK(view->zoomPercent() >= 20);
        CHECK(view->zoomPercent() <= 400);
    }
    MindMapNode::setUndoStack(nullptr);
    QCoreApplication::setOrganizationName(oldOrg);
    QCoreApplication::setApplicationName(oldApp);
    QSettings::setDefaultFormat(oldFormat);
    return 0;
}

int main(int argc, char** argv) {
    QApplication app(argc, argv);

    if (layoutIsIdempotent() != 0) return 1;
    if (canonicalOriginIgnoresPriorPosition() != 0) return 1;
    if (adjustLayoutIsIdempotent() != 0) return 1;
    if (layoutTreeYIsSubtreeTop() != 0) return 1;
    if (layoutWorksInsideScene() != 0) return 1;
    if (preeditCountsAsCommittedText() != 0) return 1;
    if (finishEditDiscardsPreedit() != 0) return 1;
    if (autoContinueKeyPredicate() != 0) return 1;
    if (enterTabTwoStepFlow() != 0) return 1;
    if (clickToEditTrigger() != 0) return 1;
    if (nodeContextMenuForIdleAndRoot() != 0) return 1;
    if (contextMenuCommitsEditingNodeAndDropsPreedit() != 0) return 1;
    if (arrowKeysOnlyNavigateSingleSelection() != 0) return 1;
    if (globalShortcutBindings() != 0) return 1;

    qInfo() << "MindMapLayoutStabilityTest passed";
    return 0;
}
