// 节点剪贴板回归测试：节点数据写入系统剪贴板自定义 MIME 格式。
//
// 重点覆盖：
//   - 节点剪贴板 + 图片同时在系统剪贴板时，粘贴优先选择节点而不是图片；
//   - 单选节点复制/剪切/粘贴仍工作；
//   - 多选剪切后系统剪贴板仍保留节点数据且原节点被删除；
//   - 只有图片（没有节点格式）时仍走图片粘贴回退。
#include "../MindMapBlock.h"
#include "../MindMapCommands.h"
#include "../MindMapIO.h"
#include "../MindMapNode.h"
#include "../MindMapView.h"

#include <QApplication>
#include <QClipboard>
#include <QDebug>
#include <QGraphicsScene>
#include <QImage>
#include <QKeyEvent>
#include <QMimeData>
#include <QUndoStack>

#define CHECK(condition) do { \
    if (!(condition)) { \
        qCritical() << "Failed at" << __LINE__ << #condition; \
        return 1; \
    } \
} while (false)

namespace {

const QString kNodesMime = QStringLiteral("application/x-leap-nodes+json");

QStringList childTexts(MindMapNode* node) {
    QStringList texts;
    for (MindMapNode* child : node->childNodes()) texts.append(child->allText());
    return texts;
}

void sendKey(MindMapView& view, Qt::Key key) {
    QKeyEvent event(QEvent::KeyPress, key, Qt::ControlModifier);
    QApplication::sendEvent(&view, &event);
    QApplication::processEvents();
}

struct Fixture {
    QGraphicsScene scene;
    MindMapNode* root = nullptr;
    QVector<MindMapNode*> children;
    QUndoStack stack;
    MindMapView* view = nullptr;

    Fixture() {
        root = new MindMapNode(QStringLiteral("root"));
        scene.addItem(root);
        for (const QString& name : {QStringLiteral("A"), QStringLiteral("B"), QStringLiteral("C"), QStringLiteral("D")}) {
            auto* child = new MindMapNode(name);
            scene.addItem(child);
            root->addChild(child);
            children.append(child);
        }
        root->layoutTree(0, 0);
        root->adjustLayout();
        root->updateAllEdges();
        MindMapNode::setUndoStack(&stack);
        view = new MindMapView(&scene);
        view->resize(800, 600);
        view->show();
        QApplication::processEvents();
    }

    MindMapNode* addTarget() {
        auto* target = new MindMapNode(QStringLiteral("target"));
        scene.addItem(target);
        root->addChild(target);
        root->layoutTree(0, 0);
        root->adjustLayout();
        return target;
    }

    void selectOnly(MindMapNode* node) {
        view->clearNodeSelection();
        node->setNodeSelected(true);
    }

    void selectAllChildren() {
        for (auto* child : children) child->setNodeSelected(true);
    }
};

// 节点数据与图片同时存在：必须优先粘贴节点，不插入图片块。
int nodeClipboardBeatsImage() {
    Fixture f;
    f.selectAllChildren();
    sendKey(*f.view, Qt::Key_C);
    const QMimeData* copied = QApplication::clipboard()->mimeData();
    CHECK(copied && copied->hasFormat(kNodesMime));
    const QByteArray payload = copied->data(kNodesMime);

    QImage image(4, 4, QImage::Format_ARGB32);
    image.fill(Qt::red);
    auto* both = new QMimeData();
    both->setData(kNodesMime, payload);
    both->setImageData(image);
    QApplication::clipboard()->setMimeData(both);

    MindMapNode* target = f.addTarget();
    f.selectOnly(target);
    sendKey(*f.view, Qt::Key_V);

    // 节点粘贴：目标应有 4 个子节点，且节点本身仍只有原来的 1 个文本块，没有图片块。
    CHECK(target->childNodes().size() == 4);
    CHECK(target->blocks().size() == 1);
    CHECK(target->blocks().first()->type() == BlockType::Text);
    return 0;
}

// 单选节点复制/粘贴。
int singleNodeCopyPaste() {
    Fixture f;
    f.selectOnly(f.children.at(0));
    sendKey(*f.view, Qt::Key_C);
    const QMimeData* copied = QApplication::clipboard()->mimeData();
    CHECK(copied && copied->hasFormat(kNodesMime));

    MindMapNode* target = f.addTarget();
    f.selectOnly(target);
    sendKey(*f.view, Qt::Key_V);
    CHECK(childTexts(target) == QStringList{QStringLiteral("A")});
    return 0;
}

// 多选剪切：剪贴板保留节点数据，原节点被删除。
int multiCutKeepsClipboard() {
    Fixture f;
    f.selectOnly(f.children.at(0));
    f.children.at(1)->setNodeSelected(true);
    sendKey(*f.view, Qt::Key_X);
    const QMimeData* copied = QApplication::clipboard()->mimeData();
    CHECK(copied && copied->hasFormat(kNodesMime));
    CHECK(f.root->childNodes().contains(f.children.at(0)) == false);
    CHECK(f.root->childNodes().contains(f.children.at(1)) == false);
    CHECK(f.root->childNodes().size() == 2); // 原 4 个子节点剪掉 2 个

    MindMapNode* target = f.addTarget();
    f.selectOnly(target);
    sendKey(*f.view, Qt::Key_V);
    CHECK(target->childNodes().size() == 2);
    return 0;
}

// 多选复制后粘贴：新父节点的直接子节点保持原树顺序，节点内部子树顺序也不变。
int pastePreservesTreeOrder() {
    Fixture f;
    // 给 A、C 各挂两个子节点，确认粘贴时只排顶层列表、子树顺序保持原样。
    auto* a1 = new MindMapNode(QStringLiteral("A1"));
    auto* a2 = new MindMapNode(QStringLiteral("A2"));
    f.scene.addItem(a1);
    f.scene.addItem(a2);
    f.children.at(0)->addChild(a1);
    f.children.at(0)->addChild(a2);
    auto* c1 = new MindMapNode(QStringLiteral("C1"));
    auto* c2 = new MindMapNode(QStringLiteral("C2"));
    f.scene.addItem(c1);
    f.scene.addItem(c2);
    f.children.at(2)->addChild(c1);
    f.children.at(2)->addChild(c2);
    f.root->layoutTree(0, 0);
    f.root->adjustLayout();
    f.root->updateAllEdges();

    f.selectAllChildren();
    sendKey(*f.view, Qt::Key_C);

    MindMapNode* target = f.addTarget();
    f.selectOnly(target);
    sendKey(*f.view, Qt::Key_V);

    // 直接子节点：A B C D（而不是 Z 序的 D C B A）。
    CHECK(childTexts(target) == (QStringList{QStringLiteral("A"), QStringLiteral("B"),
                                             QStringLiteral("C"), QStringLiteral("D")}));
    // 每个节点的内部子树顺序不受顶层排序影响。
    CHECK(childTexts(target->childNodes().at(0)) ==
          (QStringList{QStringLiteral("A1"), QStringLiteral("A2")}));
    CHECK(childTexts(target->childNodes().at(2)) ==
          (QStringList{QStringLiteral("C1"), QStringLiteral("C2")}));
    CHECK(target->childNodes().at(1)->childNodes().isEmpty());
    return 0;
}

// 仅图片（无节点格式）仍回退到图片粘贴。
int imageOnlyStillPastesImage() {
    Fixture f;
    QImage image(4, 4, QImage::Format_ARGB32);
    image.fill(Qt::blue);
    QApplication::clipboard()->setImage(image);
    MindMapNode* target = f.addTarget();
    f.selectOnly(target);
    sendKey(*f.view, Qt::Key_V);
    bool hasImageBlock = false;
    for (MindMapBlock* block : target->blocks()) {
        if (block->type() == BlockType::Image) hasImageBlock = true;
    }
    CHECK(hasImageBlock);
    return 0;
}

} // namespace

int main(int argc, char** argv) {
    QApplication app(argc, argv);
    if (nodeClipboardBeatsImage() != 0) return 1;
    if (singleNodeCopyPaste() != 0) return 1;
    if (multiCutKeepsClipboard() != 0) return 1;
    if (pastePreservesTreeOrder() != 0) return 1;
    if (imageOnlyStillPastesImage() != 0) return 1;
    qInfo() << "MindMapClipboardTest passed";
    return 0;
}
