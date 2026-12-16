#include "../LeapHostBridge.h"
#include "../LeapPluginApi.h"
#include "../MindMapCommands.h"
#include "../MindMapIO.h"
#include "../MindMapNode.h"
#include "../MindMapView.h"

#include <QApplication>
#include <QDebug>
#include <QGraphicsScene>
#include <QJsonArray>
#include <QJsonObject>
#include <QUndoStack>

#include <memory>

// API 5 测试：按节点 id 定位/读写（LeapNavigator / LeapIndexedEditor）与
// 命令派发（LeapCommandHost）。全部通过插件看到的同一套纯虚接口来验证，
// 而不是直接摸内部节点。

#define CHECK(condition) do { \
    if (!(condition)) { \
        qCritical() << "Failed at" << __LINE__ << #condition; \
        return 1; \
    } \
} while (false)

namespace {

// 造一棵树：root -> a -> a1, a2；root -> b。id 分别是 "1"、"1.1"、"1.1.1"、"1.1.2"、"1.2"。
std::unique_ptr<MindMapNode> buildTree(QGraphicsScene* scene) {
    std::unique_ptr<MindMapNode> root(new MindMapNode("root"));
    scene->addItem(root.get());

    auto* a = new MindMapNode("a");
    scene->addItem(a);
    root->addChild(a);
    auto* a1 = new MindMapNode("a1");
    scene->addItem(a1);
    a->addChild(a1);
    auto* a2 = new MindMapNode("a2");
    scene->addItem(a2);
    a->addChild(a2);

    auto* b = new MindMapNode("b");
    scene->addItem(b);
    root->addChild(b);

    root->layoutTree(0, 0);
    root->adjustLayout();
    root->updateAllEdges();
    return root;
}

int idMappingIsConsistent() {
    QGraphicsScene scene;
    scene.setSceneRect(-2000, -2000, 4000, 4000);
    std::unique_ptr<MindMapNode> root = buildTree(&scene);

    CHECK(MindMapIO::idForNode(root.get()) == QStringLiteral("1"));
    const auto children = root->childNodes();
    CHECK(MindMapIO::idForNode(children.at(0)) == QStringLiteral("1.1"));
    CHECK(MindMapIO::idForNode(children.at(1)) == QStringLiteral("1.2"));
    CHECK(MindMapIO::idForNode(children.at(0)->childNodes().at(0)) == QStringLiteral("1.1.1"));
    CHECK(MindMapIO::idForNode(children.at(0)->childNodes().at(1)) == QStringLiteral("1.1.2"));

    const QHash<QString, MindMapNode*> map = MindMapIO::nodeIdMap(root.get());
    CHECK(map.size() == 5);
    CHECK(map.value(QStringLiteral("1.2")) == children.at(1));

    // 与 documentToJson() 里的 id 一致
    const QJsonObject doc = MindMapIO::serialize(root.get());
    CHECK(doc.value(QStringLiteral("id")).toString() == QStringLiteral("1"));
    CHECK(doc.value(QStringLiteral("children")).toArray().at(1).toObject()
              .value(QStringLiteral("id")).toString() == QStringLiteral("1.2"));
    return 0;
}

int navigatorAndEditor() {
    QGraphicsScene scene;
    scene.setSceneRect(-2000, -2000, 4000, 4000);
    std::unique_ptr<MindMapNode> root = buildTree(&scene);
    MindMapView view(&scene);
    view.resize(800, 600);
    QUndoStack undoStack;

    LeapHostBridge bridge(nullptr, nullptr, nullptr, &scene, &undoStack, &view, nullptr);

    LeapNavigator* nav = &bridge;
    LeapIndexedEditor* editor = &bridge;

    // 初始无选中
    CHECK(nav->selectedNodeId().isEmpty());

    // selectNodeById 选中并返回 id
    CHECK(nav->selectNodeById(QStringLiteral("1.1.2")));
    CHECK(nav->selectedNodeId() == QStringLiteral("1.1.2"));
    CHECK(!nav->selectNodeById(QStringLiteral("9.9.9")));
    CHECK(nav->selectedNodeId() == QStringLiteral("1.1.2"));   // 失败不改选中

    // 按 id 读节点文本
    CHECK(editor->nodeTextById(QStringLiteral("1.1.2")) == QStringLiteral("a2"));
    CHECK(editor->nodeTextById(QStringLiteral("9.9")).isEmpty());
    CHECK(editor->nodeByIdExists(QStringLiteral("1.1")));
    CHECK(!editor->nodeByIdExists(QStringLiteral("9.9")));

    // 按 id 改文本，可撤销
    CHECK(editor->setNodeTextById(QStringLiteral("1.1"), QStringLiteral("A")));
    CHECK(editor->nodeTextById(QStringLiteral("1.1")) == QStringLiteral("A"));
    CHECK(undoStack.canUndo());
    undoStack.undo();
    CHECK(editor->nodeTextById(QStringLiteral("1.1")) == QStringLiteral("a"));
    undoStack.redo();
    CHECK(editor->nodeTextById(QStringLiteral("1.1")) == QStringLiteral("A"));

    // 按 id 加子节点
    CHECK(editor->addChildById(QStringLiteral("1.2"), QStringLiteral("b1")));
    CHECK(editor->nodeByIdExists(QStringLiteral("1.2.1")));
    CHECK(editor->nodeTextById(QStringLiteral("1.2.1")) == QStringLiteral("b1"));

    // 按 id 折叠/展开
    CHECK(editor->setNodeExpandedById(QStringLiteral("1.1"), false));
    CHECK(!root->childNodes().at(0)->isExpanded());
    CHECK(editor->setNodeExpandedById(QStringLiteral("1.1"), true));
    CHECK(root->childNodes().at(0)->isExpanded());
    CHECK(!editor->setNodeExpandedById(QStringLiteral("9.9"), true));

    // 按 id 删除节点；根节点被拒绝
    CHECK(!editor->removeNodeById(QStringLiteral("1")));
    CHECK(editor->nodeByIdExists(QStringLiteral("1")));
    CHECK(editor->removeNodeById(QStringLiteral("1.2.1")));
    CHECK(!editor->nodeByIdExists(QStringLiteral("1.2.1")));

    // 删除后 id 会移位：原来的 "1.2" 还在，但 "1.2.1" 消失了
    CHECK(editor->nodeByIdExists(QStringLiteral("1.2")));

    // reveal 不存在的 id 返回 false，也不改选中（先选一个已知节点再试）
    CHECK(nav->selectNodeById(QStringLiteral("1.1.2")));
    CHECK(!nav->revealNodeById(QStringLiteral("9.9")));
    CHECK(nav->selectedNodeId() == QStringLiteral("1.1.2"));

    return 0;
}

int commandHostDispatch() {
    QGraphicsScene scene;
    scene.setSceneRect(-2000, -2000, 4000, 4000);
    std::unique_ptr<MindMapNode> root = buildTree(&scene);
    QUndoStack undoStack;

    LeapHostBridge bridge(nullptr, nullptr, nullptr, &scene, &undoStack, nullptr, nullptr);
    LeapCommandHost* cmd = &bridge;

    QStringList received;
    bool accept = true;
    bridge.setCommandHandler([&received, &accept](const QString& commandId) -> bool {
        received.append(commandId);
        return accept;
    });

    CHECK(cmd->triggerCommand(QStringLiteral("save")));
    CHECK(received == QStringList({QStringLiteral("save")}));
    CHECK(cmd->triggerCommand(QStringLiteral("arrange")));
    CHECK(received.size() == 2);

    accept = false;
    CHECK(!cmd->triggerCommand(QStringLiteral("open")));
    CHECK(received.last() == QStringLiteral("open"));

    // 未注入 handler 时返回 false（而不是崩）
    LeapHostBridge bare(nullptr, nullptr, nullptr, &scene, &undoStack, nullptr, nullptr);
    LeapCommandHost* bareCmd = &bare;
    CHECK(!bareCmd->triggerCommand(QStringLiteral("save")));

    // undo/redo 走撤销栈
    CHECK(!cmd->canUndo());
    CHECK(!cmd->canRedo());
    CHECK(!cmd->undo());
    CHECK(!cmd->redo());
    return 0;
}

} // namespace

int main(int argc, char** argv) {
    QApplication app(argc, argv);

    if (idMappingIsConsistent() != 0) return 1;
    if (navigatorAndEditor() != 0) return 1;
    if (commandHostDispatch() != 0) return 1;

    qInfo() << "MindMapPluginApiTest passed";
    return 0;
}
