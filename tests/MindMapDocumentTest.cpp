// 多画布文档模型：画布列表/命名/复制/删除与 v12 文件格式迁移。
//
// 这里的测试直接构造和检查文档模型，不依赖 scene/view：
//   - 新建文档仍是原来的默认节点树；
//   - 新画布只含一个空文本根节点；
//   - 画布的新增/复制/删除顺序、自动命名、当前画布规则；
//   - 旧单根文件迁移为新格式，新格式往返保留任意 root 字段；
//   - 所有损坏/重复 id/空列表/坏 JSON/只读目标失败都不破坏原文档。

#include "../MindMapDocument.h"
#include "../MindMapIO.h"
#include "../MindMapNode.h"

#include <QApplication>
#include <QBuffer>
#include <QDebug>
#include <QImage>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSet>
#include <QStringList>
#include <QTemporaryDir>
#include <QUuid>
#include <memory>

#define CHECK(condition)                                                       \
    do {                                                                       \
        if (!(condition)) {                                                    \
            qCritical() << "Failed at" << __LINE__ << #condition;              \
            return 1;                                                          \
        }                                                                      \
    } while (false)

namespace {

QByteArray readFileBytes(const QString& path) {
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) return QByteArray();
    return file.readAll();
}

bool writeFileBytes(const QString& path, const QByteArray& data) {
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly)) return false;
    return file.write(data) == data.size();
}

bool writeJson(const QString& path, const QJsonObject& object) {
    return writeFileBytes(path, QJsonDocument(object).toJson(QJsonDocument::Indented));
}

QJsonObject readJsonObject(const QString& path) {
    const QJsonDocument document = QJsonDocument::fromJson(readFileBytes(path));
    return document.object();
}

bool sameCanvases(const QVector<CanvasData>& left, const QVector<CanvasData>& right) {
    if (left.size() != right.size()) return false;
    for (int i = 0; i < left.size(); ++i) {
        if (left.at(i).id != right.at(i).id) return false;
        if (left.at(i).name != right.at(i).name) return false;
        if (left.at(i).root != right.at(i).root) return false;
    }
    return true;
}

bool sameDocumentState(const MindMapDocument& document,
                       const QVector<CanvasData>& canvases,
                       const QString& currentId,
                       const QString& filePath,
                       bool dirty) {
    return sameCanvases(document.canvases(), canvases)
        && document.currentCanvasId() == currentId
        && document.filePath() == filePath
        && document.isDirty() == dirty;
}

int canvasIndex(const MindMapDocument& document, const QString& id) {
    const QVector<CanvasData> canvases = document.canvases();
    for (int i = 0; i < canvases.size(); ++i) {
        if (canvases.at(i).id == id) return i;
    }
    return -1;
}

bool hasName(const MindMapDocument& document, const QString& name) {
    const QVector<CanvasData> canvases = document.canvases();
    for (const CanvasData& canvas : canvases) {
        if (canvas.name == name) return true;
    }
    return false;
}

bool isUuidWithoutBraces(const QString& id) {
    if (id.isEmpty()) return false;
    if (id.contains(QLatin1Char('{')) || id.contains(QLatin1Char('}'))) return false;
    return !QUuid::fromString(id).isNull();
}

QJsonObject serializedRoot(const QString& rootText, const QStringList& childTexts = {}) {
    std::unique_ptr<MindMapNode> root(new MindMapNode(rootText));
    for (const QString& childText : childTexts) {
        root->addChild(new MindMapNode(childText));
    }
    return MindMapIO::serialize(root.get());
}

int countNodes(const QJsonObject& node) {
    int count = 1;
    for (const QJsonValue& child : node.value("children").toArray()) {
        count += countNodes(child.toObject());
    }
    for (const QJsonValue& summary : node.value("summaries").toArray()) {
        count += countNodes(summary.toObject());
    }
    return count;
}

QJsonObject canvasObject(const QString& id, const QString& name, const QJsonObject& root) {
    QJsonObject object;
    object["id"] = id;
    object["name"] = name;
    object["root"] = root;
    return object;
}

QJsonObject newFormatObject(const QJsonArray& canvases, const QString& activeId) {
    QJsonObject object;
    object["format"] = QString(MindMapIO::FILE_FORMAT);
    object["version"] = MindMapIO::CURRENT_VERSION;
    object["activeCanvasId"] = activeId;
    object["canvases"] = canvases;
    return object;
}

QJsonObject legacyObject(const QJsonObject& root, int version = 11) {
    QJsonObject object;
    object["format"] = QString(MindMapIO::FILE_FORMAT);
    object["version"] = version;
    object["root"] = root;
    return object;
}

// 给真实序列化出来的 root 加任意位置的自定义字段（含嵌套 children），
// 文件格式升级不允许丢掉这些字段。
QJsonObject rootWithCustomFields() {
    QJsonObject root = serializedRoot(QStringLiteral("源根"), {QStringLiteral("源子")});
    root["textBlockWidth"] = 321.0;
    root["expanded"] = false;
    root["futureTopField"] = QJsonObject{{"nested", QJsonArray{1, 2, 3}}};
    QJsonArray children = root.value("children").toArray();
    QJsonObject child = children.at(0).toObject();
    child["futureChildField"] = "preserved-child-field";
    child["futureChildObject"] = QJsonObject{{"flag", true}};
    children[0] = child;
    root["children"] = children;
    return root;
}

// ---------------------------------------------------------------- 测试组

static int versionChecks() {
    // 文件 schema 版本必须正好是 13；节点块版本与它保持同步。
    CHECK(MindMapIO::CURRENT_VERSION == 13);
    const QJsonObject emptyRoot = MindMapIO::createEmptyRootJson();
    CHECK(emptyRoot.value("version").toInt() == 13);
    CHECK(MindMapIO::isValidRootJson(emptyRoot));
    CHECK(!MindMapIO::isValidRootJson(QJsonObject()));
    return 0;
}

static int defaultTreeChecks() {
    MindMapDocument document = MindMapDocument::createNew();
    CHECK(document.canvases().size() == 1);
    const CanvasData canvas = document.canvases().at(0);
    CHECK(!canvas.id.isEmpty());
    CHECK(isUuidWithoutBraces(canvas.id));
    CHECK(canvas.name == QStringLiteral("未命名"));
    CHECK(document.currentCanvasId() == canvas.id);
    const CanvasData* found = document.canvas(canvas.id);
    CHECK(found != nullptr);
    CHECK(found->id == canvas.id);
    CHECK(found->root == canvas.root);
    CHECK(document.canvas(QStringLiteral("missing")) == nullptr);
    CHECK(!document.isDirty());
    CHECK(document.filePath().isEmpty());

    // 仍是原有的默认节点树：根节点 / 子节点1 / 子节点2 / 孙节点1 / 孙节点2。
    std::unique_ptr<MindMapNode> root(MindMapIO::deserialize(canvas.root));
    CHECK(root != nullptr);
    CHECK(root->allText() == QStringLiteral("根节点"));
    CHECK(root->childNodes().size() == 2);
    MindMapNode* child1 = root->childNodes().at(0);
    MindMapNode* child2 = root->childNodes().at(1);
    CHECK(child1->allText() == QStringLiteral("子节点1"));
    CHECK(child2->allText() == QStringLiteral("子节点2"));
    CHECK(child1->childNodes().size() == 2);
    CHECK(child1->childNodes().at(0)->allText() == QStringLiteral("孙节点1"));
    CHECK(child1->childNodes().at(1)->allText() == QStringLiteral("孙节点2"));
    CHECK(child2->childNodes().isEmpty());
    CHECK(countNodes(canvas.root) == 5);
    return 0;
}

static int addCanvasChecks() {
    MindMapDocument document = MindMapDocument::createNew();
    const QString firstId = document.currentCanvasId();

    // 不传 baseName：空根单节点，名称 未命名 2，插在当前之后并切过去。
    const QString addedId = document.addCanvas();
    CHECK(isUuidWithoutBraces(addedId));
    CHECK(addedId != firstId);
    CHECK(document.canvases().size() == 2);
    CHECK(document.canvases().at(0).id == firstId);
    CHECK(document.canvases().at(1).id == addedId);
    CHECK(document.currentCanvasId() == addedId);
    CHECK(document.canvases().at(1).name == QStringLiteral("未命名 2"));
    CHECK(document.isDirty());

    const CanvasData* added = document.canvas(addedId);
    CHECK(added != nullptr);
    CHECK(added->root.value("children").isArray());
    CHECK(added->root.value("children").toArray().isEmpty());
    CHECK(!added->root.contains("summaries"));
    CHECK(countNodes(added->root) == 1);
    CHECK(added->root.value("blocks").toArray().size() == 1);
    const QJsonObject block = added->root.value("blocks").toArray().at(0).toObject();
    CHECK(block.value("type").toString() == QStringLiteral("text"));
    CHECK(block.value("text").toString().isEmpty());
    CHECK(added->root.value("text").toString().isEmpty());
    CHECK(added->root.value("version").toInt() == 13);
    {
        std::unique_ptr<MindMapNode> root(MindMapIO::deserialize(added->root));
        CHECK(root != nullptr);
        CHECK(root->allText().isEmpty());
        CHECK(root->childNodes().isEmpty());
        CHECK(root->summaryNodes().isEmpty());
        CHECK(root->blocks().size() == 1);
    }

    // 连续 addCanvas：始终插在当前之后，当前跟着新画布走。
    const QString added2Id = document.addCanvas();
    CHECK(document.canvases().size() == 3);
    CHECK(document.canvases().at(0).id == firstId);
    CHECK(document.canvases().at(1).id == addedId);
    CHECK(document.canvases().at(2).id == added2Id);
    CHECK(document.currentCanvasId() == added2Id);
    CHECK(document.canvases().at(2).name == QStringLiteral("未命名 3"));

    // 切回第一张再新增：新画布插在第一张之后，而不是列表末尾。
    CHECK(document.setCurrentCanvasId(firstId));
    const QString insertedId = document.addCanvas(QStringLiteral("导入"));
    CHECK(document.canvases().size() == 4);
    CHECK(document.canvases().at(0).id == firstId);
    CHECK(document.canvases().at(1).id == insertedId);
    CHECK(document.canvases().at(2).id == addedId);
    CHECK(document.canvases().at(3).id == added2Id);
    CHECK(document.currentCanvasId() == insertedId);
    CHECK(document.canvas(insertedId)->name == QStringLiteral("导入"));

    // base 冲突追加数字；显式 baseName 以 trim 后的文本为准。
    const QString conflictId = document.addCanvas(QStringLiteral("  导入  "));
    CHECK(document.canvas(conflictId)->name == QStringLiteral("导入 2"));
    CHECK(document.canvases().at(2).id == conflictId); // 插在 导入 后面
    CHECK(document.currentCanvasId() == conflictId);

    const QString conflict2Id = document.addCanvas(QStringLiteral("导入"));
    CHECK(document.canvas(conflict2Id)->name == QStringLiteral("导入 3"));

    // 空白 baseName 兜底为 未命名，并继续编号（未命名 / 2 / 3 已存在）。
    const QString blankId = document.addCanvas(QStringLiteral("   "));
    CHECK(document.canvas(blankId)->name == QStringLiteral("未命名 4"));

    // 所有新增 id 都不同，且没有复用已有 id。
    QSet<QString> ids;
    for (const CanvasData& canvas : document.canvases()) {
        CHECK(!ids.contains(canvas.id));
        ids.insert(canvas.id);
        CHECK(isUuidWithoutBraces(canvas.id));
    }
    CHECK(document.canvases().size() == 7);
    return 0;
}

static int namingChecks() {
    MindMapDocument document = MindMapDocument::createNew();
    const QString firstId = document.currentCanvasId();
    document.markClean();
    CHECK(!document.isDirty());

    // 重命名 trim 后保存；名称变化置脏。
    CHECK(document.renameCanvas(firstId, QStringLiteral("  甲  ")));
    CHECK(document.canvas(firstId)->name == QStringLiteral("甲"));
    CHECK(document.isDirty());

    // 空/纯空白拒绝，不改名也不置脏；未知 id 同样拒绝。
    document.markClean();
    CHECK(!document.renameCanvas(firstId, QStringLiteral("   ")));
    CHECK(!document.renameCanvas(firstId, QString()));
    CHECK(document.canvas(firstId)->name == QStringLiteral("甲"));
    CHECK(!document.isDirty());
    CHECK(!document.renameCanvas(QStringLiteral("missing"), QStringLiteral("乙")));
    CHECK(!document.isDirty());

    // 显式重命名允许重名。
    const QString secondId = document.addCanvas();
    CHECK(document.renameCanvas(secondId, QStringLiteral("甲")));
    CHECK(document.canvas(secondId)->name == QStringLiteral("甲"));
    CHECK(hasName(document, QStringLiteral("甲")));

    // 自动命名跳过已占用的 base、base 2 …；显式重名不影响自动编号。
    const QString thirdId = document.addCanvas(QStringLiteral("甲"));
    CHECK(document.canvas(thirdId)->name == QStringLiteral("甲 2"));
    CHECK(document.canvases().at(canvasIndex(document, thirdId)).id == thirdId);
    const QString fourthId = document.addCanvas(QStringLiteral("甲"));
    CHECK(document.canvas(fourthId)->name == QStringLiteral("甲 3"));

    // 复制命名：原名 副本 / 原名 副本 2。
    const QString dup1 = document.duplicateCanvas(firstId);
    CHECK(document.canvas(dup1)->name == QStringLiteral("甲 副本"));
    const QString dup2 = document.duplicateCanvas(firstId);
    CHECK(document.canvas(dup2)->name == QStringLiteral("甲 副本 2"));

    // 同值重命名是无操作：不改名，也不重新置脏。
    document.markClean();
    CHECK(document.renameCanvas(firstId, QStringLiteral("甲")));
    CHECK(!document.isDirty());

    // 自动编号取第一个未使用的后缀，中间有空号时不会顺延到最后。
    MindMapDocument gap = MindMapDocument::createNew();
    CHECK(gap.canvas(gap.currentCanvasId())->name == QStringLiteral("未命名"));
    const QString gapSecond = gap.addCanvas();
    CHECK(gap.canvas(gapSecond)->name == QStringLiteral("未命名 2"));
    CHECK(gap.renameCanvas(gapSecond, QStringLiteral("未命名 3")));
    const QString gapThird = gap.addCanvas();
    CHECK(gap.canvas(gapThird)->name == QStringLiteral("未命名 2"));

    // 画布名是用户输入，自动编号不能把名字里的 %1/%2 当成 arg 占位符。
    MindMapDocument placeholders = MindMapDocument::createNew();
    const QString sourceId = placeholders.currentCanvasId();
    CHECK(placeholders.renameCanvas(sourceId, QStringLiteral("100% %2")));
    const QString placeholderCopy = placeholders.duplicateCanvas(sourceId);
    CHECK(placeholders.canvas(placeholderCopy)->name == QStringLiteral("100% %2 副本"));
    const QString placeholderAdded = placeholders.addCanvas(QStringLiteral("50% %1"));
    CHECK(placeholders.canvas(placeholderAdded)->name == QStringLiteral("50% %1"));
    const QString placeholderAdded2 = placeholders.addCanvas(QStringLiteral("50% %1"));
    CHECK(placeholders.canvas(placeholderAdded2)->name == QStringLiteral("50% %1 2"));
    return 0;
}

static int duplicateChecks() {
    MindMapDocument document = MindMapDocument::createNew();
    const QString sourceId = document.currentCanvasId();
    const QJsonObject sourceRoot = rootWithCustomFields();
    CHECK(document.setCanvasRoot(sourceId, sourceRoot));
    document.markClean();

    const QString duplicateId = document.duplicateCanvas(sourceId);
    CHECK(isUuidWithoutBraces(duplicateId));
    CHECK(duplicateId != sourceId);
    CHECK(document.canvases().size() == 2);
    CHECK(document.canvases().at(0).id == sourceId);
    CHECK(document.canvases().at(1).id == duplicateId);
    CHECK(canvasIndex(document, duplicateId) == canvasIndex(document, sourceId) + 1);
    CHECK(document.currentCanvasId() == duplicateId);
    CHECK(document.isDirty());

    const CanvasData* duplicate = document.canvas(duplicateId);
    CHECK(duplicate != nullptr);
    CHECK(duplicate->name == QStringLiteral("未命名 副本"));
    CHECK(duplicate->root == sourceRoot); // JSON 深度相等

    // 改副本的每一个顶层字段、块字段、子节点字段、样式与自定义字段，
    // 源画布必须保持逐字段不变。
    document.markClean();
    QJsonObject changed = duplicate->root;
    changed["text"] = QStringLiteral("改过的根");
    changed["expanded"] = true;
    changed["textBlockWidth"] = 999.0;
    changed["futureTopField"] = QJsonObject{{"changed", true}};
    QJsonArray blocks = changed.value("blocks").toArray();
    QJsonObject block = blocks.at(0).toObject();
    block["text"] = QStringLiteral("改过的根文本块");
    blocks[0] = block;
    changed["blocks"] = blocks;
    QJsonArray children = changed.value("children").toArray();
    QJsonObject child = children.at(0).toObject();
    child["text"] = QStringLiteral("改过的子节点");
    child["expanded"] = false;
    child["futureChildField"] = QStringLiteral("changed-child-field");
    child["futureChildObject"] = QJsonObject{{"flag", false}};
    QJsonArray childBlocks = child.value("blocks").toArray();
    QJsonObject childBlock = childBlocks.at(0).toObject();
    childBlock["text"] = QStringLiteral("改过的子节点文本块");
    childBlocks[0] = childBlock;
    child["blocks"] = childBlocks;
    children[0] = child;
    changed["children"] = children;
    QJsonObject styles = changed.value("styles").toObject();
    styles["changedStyleField"] = QStringLiteral("only-in-copy");
    changed["styles"] = styles;
    CHECK(document.setCanvasRoot(duplicateId, changed));
    CHECK(document.canvas(sourceId)->root == sourceRoot);
    CHECK(document.canvas(duplicateId)->root == changed);
    // 回写节点 JSON 不属于文档列表/名称变化，不应置脏。
    CHECK(!document.isDirty());

    // 源画布仍能反序列化出原来的节点树。
    {
        std::unique_ptr<MindMapNode> sourceTree(
            MindMapIO::deserialize(document.canvas(sourceId)->root));
        CHECK(sourceTree != nullptr);
        CHECK(sourceTree->allText() == QStringLiteral("源根"));
        CHECK(sourceTree->childNodes().size() == 1);
        CHECK(sourceTree->childNodes().at(0)->allText() == QStringLiteral("源子"));
    }

    // 从未访问过的画布复制出来的画布也独立，且插在源之后。
    const QString middleId = document.addCanvas(QStringLiteral("中间"));
    const QString otherId = document.addCanvas(QStringLiteral("末尾"));
    document.markClean();
    const int sourceIndexBefore = canvasIndex(document, sourceId);
    const int middleIndexBefore = canvasIndex(document, middleId);
    const QVector<CanvasData> before = document.canvases();
    const QString middleDuplicate = document.duplicateCanvas(middleId);
    CHECK(!middleDuplicate.isEmpty());
    CHECK(canvasIndex(document, middleDuplicate) == middleIndexBefore + 1);
    CHECK(canvasIndex(document, middleId) == middleIndexBefore);
    CHECK(canvasIndex(document, otherId) == middleIndexBefore + 2);
    CHECK(document.canvas(middleDuplicate)->root == document.canvas(middleId)->root);
    CHECK(document.currentCanvasId() == middleDuplicate);
    CHECK(sourceIndexBefore == 0);
    CHECK(before.size() + 1 == document.canvases().size());

    // 缺失的源 id：返回空、不改列表/当前/脏状态。
    document.markClean();
    const QVector<CanvasData> stable = document.canvases();
    const QString stableCurrent = document.currentCanvasId();
    CHECK(document.duplicateCanvas(QStringLiteral("missing")).isEmpty());
    CHECK(sameCanvases(document.canvases(), stable));
    CHECK(document.currentCanvasId() == stableCurrent);
    CHECK(!document.isDirty());

    // 复制名称冲突自动编号。
    const QString firstDuplicateName = document.duplicateCanvas(sourceId);
    CHECK(document.canvas(firstDuplicateName)->name == QStringLiteral("未命名 副本 2"));
    return 0;
}

static int removeChecks() {
    MindMapDocument document = MindMapDocument::createNew();
    const QString firstId = document.currentCanvasId();

    // 最后一张拒绝删除，不置脏。
    document.markClean();
    CHECK(!document.removeCanvas(firstId));
    CHECK(document.canvases().size() == 1);
    CHECK(document.currentCanvasId() == firstId);
    CHECK(!document.isDirty());
    CHECK(!document.removeCanvas(QStringLiteral("missing")));
    CHECK(!document.isDirty());

    const QString secondId = document.addCanvas();
    const QString thirdId = document.addCanvas();
    CHECK(document.canvases().size() == 3);
    document.markClean();

    // 删除当前中间画布：切到前一张。
    CHECK(document.setCurrentCanvasId(secondId));
    CHECK(!document.isDirty());
    CHECK(document.removeCanvas(secondId));
    CHECK(document.canvases().size() == 2);
    CHECK(document.canvases().at(0).id == firstId);
    CHECK(document.canvases().at(1).id == thirdId);
    CHECK(document.currentCanvasId() == firstId);
    CHECK(document.canvas(secondId) == nullptr);
    CHECK(document.isDirty());

    // 删除非当前画布：当前不变。
    CHECK(document.removeCanvas(thirdId));
    CHECK(document.canvases().size() == 1);
    CHECK(document.currentCanvasId() == firstId);

    // 删除当前第一张：切到后一张（删除后仍至少有一张）。
    const QString afterId = document.addCanvas();
    const QString lastId = document.addCanvas();
    CHECK(document.canvases().size() == 3); // firstId, afterId, lastId
    CHECK(document.setCurrentCanvasId(firstId));
    document.markClean();
    CHECK(document.removeCanvas(firstId));
    CHECK(document.canvases().size() == 2);
    CHECK(document.canvases().at(0).id == afterId);
    CHECK(document.canvases().at(1).id == lastId);
    CHECK(document.currentCanvasId() == afterId);
    CHECK(document.isDirty());

    // 删除当前最后一张：切到前一张。
    CHECK(document.setCurrentCanvasId(lastId));
    CHECK(document.removeCanvas(lastId));
    CHECK(document.canvases().size() == 1);
    CHECK(document.currentCanvasId() == afterId);
    CHECK(!document.removeCanvas(afterId)); // 已是最后一张
    CHECK(document.canvases().size() == 1);
    CHECK(document.currentCanvasId() == afterId);
    return 0;
}

static int currentDirtyAndRootChecks() {
    MindMapDocument document = MindMapDocument::createNew();
    const QString firstId = document.currentCanvasId();
    const QString secondId = document.addCanvas();
    document.markClean();

    // 切换当前画布不置脏；同一张或未知 id 的行为明确。
    CHECK(document.setCurrentCanvasId(secondId));
    CHECK(!document.isDirty());
    CHECK(document.setCurrentCanvasId(firstId));
    CHECK(!document.isDirty());
    CHECK(document.currentCanvasId() == firstId);
    CHECK(document.setCurrentCanvasId(firstId));
    CHECK(!document.isDirty());
    CHECK(!document.setCurrentCanvasId(QStringLiteral("missing")));
    CHECK(document.currentCanvasId() == firstId);
    CHECK(!document.isDirty());

    // 显式脏标记与路径：路径变化本身不置脏。
    document.setFileDirty(true);
    CHECK(document.isDirty());
    document.setFileDirty(false);
    CHECK(!document.isDirty());
    document.markClean();
    document.setFilePath(QStringLiteral("some/path.leap"));
    CHECK(document.filePath() == QStringLiteral("some/path.leap"));
    CHECK(!document.isDirty());
    document.setFileDirty(true);
    CHECK(document.isDirty());
    document.markClean();
    CHECK(!document.isDirty());

    // setCanvasRoot：回写最新 JSON，不置脏；缺失 id/空根拒绝且不改原内容。
    QJsonObject root = document.canvas(firstId)->root;
    root["customField"] = QStringLiteral("v1");
    CHECK(document.setCanvasRoot(firstId, root));
    CHECK(document.canvas(firstId)->root.value("customField").toString() == QStringLiteral("v1"));
    CHECK(!document.isDirty());
    CHECK(!document.setCanvasRoot(QStringLiteral("missing"), root));
    CHECK(!document.setCanvasRoot(firstId, QJsonObject()));
    CHECK(document.canvas(firstId)->root.value("customField").toString() == QStringLiteral("v1"));
    CHECK(!document.isDirty());
    CHECK(document.canvas(secondId) != nullptr);
    CHECK(document.canvas(secondId)->root.value("customField").isUndefined());
    return 0;
}

// 加号按钮的新建画布：无论当前在哪张，都追加到画布列表末尾并切过去。
static int appendCanvasChecks() {
    MindMapDocument document = MindMapDocument::createNew();
    const QString firstId = document.currentCanvasId();
    const QString secondId = document.addCanvas(QStringLiteral("第二张"));
    const QString thirdId = document.addCanvas(QStringLiteral("第三张"));
    CHECK(document.setCurrentCanvasId(firstId));
    document.markClean();

    const QString appendedId = document.appendCanvas(QStringLiteral("末尾画布"));
    CHECK(!appendedId.isEmpty());
    CHECK(isUuidWithoutBraces(appendedId));
    CHECK(document.canvases().size() == 4);
    CHECK(document.canvases().at(0).id == firstId);
    CHECK(document.canvases().at(1).id == secondId);
    CHECK(document.canvases().at(2).id == thirdId);
    CHECK(document.canvases().at(3).id == appendedId);
    CHECK(document.currentCanvasId() == appendedId);
    CHECK(document.canvas(appendedId)->name == QStringLiteral("末尾画布"));
    CHECK(countNodes(document.canvas(appendedId)->root) == 1);
    CHECK(document.isDirty());

    // 连续追加仍留在末尾；默认基名沿用自动编号。
    const QString appended2Id = document.appendCanvas();
    CHECK(document.canvases().size() == 5);
    CHECK(document.canvases().at(4).id == appended2Id);
    CHECK(document.canvas(appended2Id)->name == QStringLiteral("未命名 2"));
    CHECK(document.currentCanvasId() == appended2Id);
    return 0;
}

// 画布排序：移动只改顺序与脏状态，当前画布 id 不变；索引越界/未知 id 拒绝。
static int moveCanvasChecks() {
    MindMapDocument document = MindMapDocument::createNew();
    const QString a = document.currentCanvasId();
    const QString b = document.addCanvas(QStringLiteral("B"));
    const QString c = document.addCanvas(QStringLiteral("C"));
    CHECK(document.setCurrentCanvasId(b));
    document.markClean();

    CHECK(document.moveCanvas(a, 2));
    CHECK(document.canvases().at(0).id == b);
    CHECK(document.canvases().at(1).id == c);
    CHECK(document.canvases().at(2).id == a);
    CHECK(document.currentCanvasId() == b);
    CHECK(document.isDirty());

    // 放到原位是合法操作，但不应重新置脏。
    document.markClean();
    CHECK(document.moveCanvas(a, 2));
    CHECK(!document.isDirty());
    CHECK(document.currentCanvasId() == b);

    // 移动当前画布也不改变当前 id。
    CHECK(document.moveCanvas(b, 1));
    CHECK(document.canvases().at(0).id == c);
    CHECK(document.canvases().at(1).id == b);
    CHECK(document.canvases().at(2).id == a);
    CHECK(document.currentCanvasId() == b);
    CHECK(document.isDirty());

    document.markClean();
    const QVector<CanvasData> before = document.canvases();
    CHECK(!document.moveCanvas(QStringLiteral("missing"), 0));
    CHECK(!document.moveCanvas(b, -1));
    CHECK(!document.moveCanvas(b, 3));
    CHECK(sameCanvases(document.canvases(), before));
    CHECK(document.currentCanvasId() == b);
    CHECK(!document.isDirty());

    // 顺序随文件保存/打开往返，当前画布仍是 b。
    QTemporaryDir dir;
    CHECK(dir.isValid());
    const QString path = dir.filePath(QStringLiteral("order.leap"));
    QString error = QStringLiteral("stale-error");
    CHECK(document.saveToFile(path, &error));
    CHECK(error.isEmpty());
    MindMapDocument loaded;
    CHECK(MindMapDocument::loadFromFile(path, &loaded, &error));
    CHECK(error.isEmpty());
    CHECK(loaded.canvases().size() == 3);
    CHECK(loaded.canvases().at(0).id == c);
    CHECK(loaded.canvases().at(1).id == b);
    CHECK(loaded.canvases().at(2).id == a);
    CHECK(loaded.canvas(a)->name == QStringLiteral("未命名"));
    CHECK(loaded.canvas(b)->name == QStringLiteral("B"));
    CHECK(loaded.canvas(c)->name == QStringLiteral("C"));
    CHECK(loaded.currentCanvasId() == b);
    return 0;
}

static int importedCanvasChecks() {
    MindMapDocument document = MindMapDocument::createNew();
    const QString firstId = document.currentCanvasId();
    document.setFilePath(QStringLiteral("existing.leap"));
    document.markClean();

    // 模拟“导入追加”：先用自定义基名新增一张空画布，再写入解析得到的根 JSON。
    const QJsonObject importedRoot = serializedRoot(QStringLiteral("导入根"), {QStringLiteral("导入子")});
    const QString secondId = document.addCanvas(QStringLiteral("大纲"));
    CHECK(!secondId.isEmpty());
    CHECK(document.isDirty());
    CHECK(document.currentCanvasId() == secondId);
    CHECK(document.filePath() == QStringLiteral("existing.leap"));
    CHECK(document.canvas(firstId)->root != importedRoot);
    const int firstIndex = canvasIndex(document, firstId);
    const int secondIndex = canvasIndex(document, secondId);
    CHECK(secondIndex == firstIndex + 1);
    CHECK(document.setCanvasRoot(secondId, importedRoot));
    CHECK(document.canvas(secondId)->root == importedRoot);
    CHECK(document.currentCanvasId() == secondId);

    // 同名导入由文档自动编号，原画布不变。
    const QString thirdId = document.addCanvas(QStringLiteral("大纲"));
    CHECK(thirdId != secondId);
    CHECK(document.canvas(thirdId)->name == QStringLiteral("大纲 2"));
    CHECK(document.canvas(secondId)->root == importedRoot);
    CHECK(document.canvas(firstId)->root != importedRoot);

    // 切回原画布后，导入的画布内容仍保留；路径没被导入清空。
    CHECK(document.setCurrentCanvasId(firstId));
    CHECK(!document.isDirty() == false);
    CHECK(document.canvas(thirdId)->root.value("children").toArray().isEmpty());
    CHECK(document.filePath() == QStringLiteral("existing.leap"));
    return 0;
}

static int legacyMigrationChecks() {
    QTemporaryDir dir;
    CHECK(dir.isValid());

    QJsonObject root = serializedRoot(QStringLiteral("旧根"), {QStringLiteral("旧子")});
    root["unknownRootField"] = QJsonObject{{"nested", true}};
    // 真实的旧文件（v11）节点也带着旧版本号，迁移时 root 必须原样保留。
    root["version"] = 11;
    QJsonArray children = root.value("children").toArray();
    QJsonObject child = children.at(0).toObject();
    child["unknownChildField"] = QStringLiteral("keep-me");
    child["version"] = 11;
    children[0] = child;
    root["children"] = children;

    const QString legacyPath = dir.filePath(QStringLiteral("legacy.leap"));
    CHECK(writeJson(legacyPath, legacyObject(root, 11)));

    QString error = QStringLiteral("stale-error");
    MindMapDocument loaded;
    CHECK(MindMapDocument::loadFromFile(legacyPath, &loaded, &error));
    CHECK(error.isEmpty());
    CHECK(loaded.canvases().size() == 1);
    const CanvasData migrated = loaded.canvases().at(0);
    CHECK(!migrated.id.isEmpty());
    CHECK(isUuidWithoutBraces(migrated.id));
    CHECK(migrated.name == QStringLiteral("未命名"));
    CHECK(migrated.root == root); // 旧单根 JSON 原样保留，任意字段不丢
    CHECK(loaded.currentCanvasId() == migrated.id);
    CHECK(!loaded.isDirty());
    CHECK(loaded.filePath() == legacyPath);

    // 旧文件加载后保存统一变成 canvases 新格式。
    const QString newPath = dir.filePath(QStringLiteral("migrated.leap"));
    error = QStringLiteral("stale-error");
    loaded.setFilePath(QStringLiteral("caller-path.leap"));
    loaded.setFileDirty(true);
    const QVector<CanvasData> beforeSave = loaded.canvases();
    CHECK(loaded.saveToFile(newPath, &error));
    CHECK(error.isEmpty());
    // 保存是 const，且不改内存里的画布/活动 id/路径/脏状态。
    CHECK(sameCanvases(loaded.canvases(), beforeSave));
    CHECK(loaded.currentCanvasId() == migrated.id);
    CHECK(loaded.filePath() == QStringLiteral("caller-path.leap"));
    CHECK(loaded.isDirty());

    const QJsonObject saved = readJsonObject(newPath);
    CHECK(!saved.isEmpty());
    CHECK(saved.value("format").toString() == QStringLiteral("mindmap"));
    CHECK(saved.value("version").toInt() == 13);
    CHECK(saved.value("activeCanvasId").toString() == migrated.id);
    CHECK(!saved.contains("root"));
    CHECK(saved.contains("canvases"));
    const QJsonArray savedCanvases = saved.value("canvases").toArray();
    CHECK(savedCanvases.size() == 1);
    const QJsonObject savedCanvas = savedCanvases.at(0).toObject();
    CHECK(savedCanvas.value("id").toString() == migrated.id);
    CHECK(savedCanvas.value("name").toString() == QStringLiteral("未命名"));
    CHECK(savedCanvas.value("root").toObject() == root);

    // 新格式重新打开：画布数据、活动画布与干净状态一致。
    error = QStringLiteral("stale-error");
    MindMapDocument reopened;
    CHECK(MindMapDocument::loadFromFile(newPath, &reopened, &error));
    CHECK(error.isEmpty());
    CHECK(reopened.canvases().size() == 1);
    CHECK(reopened.currentCanvasId() == migrated.id);
    CHECK(reopened.canvases().at(0).root == root);
    CHECK(reopened.canvases().at(0).name == QStringLiteral("未命名"));
    CHECK(!reopened.isDirty());
    CHECK(reopened.filePath() == newPath);
    // 旧根里任意自定义字段经过保存/重开/反序列化仍然在。
    {
        std::unique_ptr<MindMapNode> tree(MindMapIO::deserialize(reopened.canvases().at(0).root));
        CHECK(tree != nullptr);
        CHECK(tree->allText() == QStringLiteral("旧根"));
        CHECK(tree->childNodes().size() == 1);
        CHECK(tree->childNodes().at(0)->allText() == QStringLiteral("旧子"));
    }
    return 0;
}

static int multiCanvasFormatChecks() {
    QTemporaryDir dir;
    CHECK(dir.isValid());

    MindMapDocument document = MindMapDocument::createNew();
    const QString firstId = document.currentCanvasId();
    const QJsonObject firstRoot = rootWithCustomFields();
    CHECK(document.setCanvasRoot(firstId, firstRoot));

    const QString secondId = document.addCanvas(QStringLiteral("乙画布"));
    QJsonObject secondRoot = serializedRoot(QStringLiteral("乙根"), {QStringLiteral("乙子")});
    secondRoot["secondCustom"] = QStringLiteral("keep-second");
    CHECK(document.setCanvasRoot(secondId, secondRoot));

    const QString thirdId = document.addCanvas();
    CHECK(document.canvas(thirdId)->name == QStringLiteral("未命名 2"));
    const QJsonObject thirdRoot = serializedRoot(QStringLiteral("丙根"));
    CHECK(document.setCanvasRoot(thirdId, thirdRoot));

    CHECK(document.setCurrentCanvasId(secondId));
    CHECK(document.isDirty());
    const QVector<CanvasData> beforeSave = document.canvases();
    const QString path = dir.filePath(QStringLiteral("multi.leap"));
    QString error = QStringLiteral("stale-error");
    CHECK(document.saveToFile(path, &error));
    CHECK(error.isEmpty());
    // 不依赖任何 scene/view，且保存不改当前画布/画布数据/脏状态/路径。
    CHECK(sameCanvases(document.canvases(), beforeSave));
    CHECK(document.currentCanvasId() == secondId);
    CHECK(document.isDirty());
    CHECK(document.filePath().isEmpty());

    const QJsonObject saved = readJsonObject(path);
    CHECK(saved.value("format").toString() == QStringLiteral("mindmap"));
    CHECK(saved.value("version").toInt() == 13);
    CHECK(saved.value("activeCanvasId").toString() == secondId);
    const QJsonArray savedCanvases = saved.value("canvases").toArray();
    CHECK(savedCanvases.size() == 3);
    for (int i = 0; i < savedCanvases.size(); ++i) {
        const QJsonObject savedCanvas = savedCanvases.at(i).toObject();
        const CanvasData& expected = beforeSave.at(i);
        CHECK(savedCanvas.value("id").toString() == expected.id);
        CHECK(savedCanvas.value("name").toString() == expected.name);
        CHECK(savedCanvas.value("root").toObject() == expected.root);
    }
    CHECK(savedCanvases.at(0).toObject().value("root").toObject() == firstRoot);
    CHECK(savedCanvases.at(1).toObject().value("root").toObject() == secondRoot);
    // 保存的文件里所有画布都在，不是只写当前画布。
    CHECK(savedCanvases.at(0).toObject().value("id").toString() == firstId);
    CHECK(savedCanvases.at(1).toObject().value("id").toString() == secondId);
    CHECK(savedCanvases.at(2).toObject().value("id").toString() == thirdId);

    error = QStringLiteral("stale-error");
    MindMapDocument reopened;
    CHECK(MindMapDocument::loadFromFile(path, &reopened, &error));
    CHECK(error.isEmpty());
    CHECK(reopened.canvases().size() == 3);
    CHECK(sameCanvases(reopened.canvases(), beforeSave));
    CHECK(reopened.currentCanvasId() == secondId); // activeCanvasId 原样恢复
    CHECK(!reopened.isDirty());
    CHECK(reopened.filePath() == path);
    {
        std::unique_ptr<MindMapNode> firstTree(
            MindMapIO::deserialize(reopened.canvas(firstId)->root));
        std::unique_ptr<MindMapNode> secondTree(
            MindMapIO::deserialize(reopened.canvas(secondId)->root));
        std::unique_ptr<MindMapNode> thirdTree(
            MindMapIO::deserialize(reopened.canvas(thirdId)->root));
        CHECK(firstTree && firstTree->allText() == QStringLiteral("源根"));
        CHECK(secondTree && secondTree->allText() == QStringLiteral("乙根"));
        CHECK(thirdTree && thirdTree->allText() == QStringLiteral("丙根"));
    }
    return 0;
}

static int loadProgressChecks() {
    QTemporaryDir dir;
    CHECK(dir.isValid());

    // 两份画布的文件：读取→解析→解析完成都会收到进度，且加载结果与不传回调一致。
    MindMapDocument source = MindMapDocument::createNew();
    const QString firstId = source.currentCanvasId();
    CHECK(source.setCanvasRoot(firstId, serializedRoot(QStringLiteral("进度根"),
                                                       {QStringLiteral("进度子")})));
    const QString secondId = source.addCanvas(QStringLiteral("第二张"));
    CHECK(source.setCanvasRoot(secondId, serializedRoot(QStringLiteral("第二根"))));
    CHECK(source.setCurrentCanvasId(secondId));
    const QString path = dir.filePath(QStringLiteral("progress.leap"));
    QString saveError;
    CHECK(source.saveToFile(path, &saveError));
    CHECK(saveError.isEmpty());

    QVector<MindMapDocument::LoadProgress::Stage> stages;
    MindMapDocument loaded;
    QString error = QStringLiteral("stale-error");
    CHECK(MindMapDocument::loadFromFile(
        path, &loaded, &error, [&](const MindMapDocument::LoadProgress& progress) {
            stages.append(progress.stage);
            return true;
        }));
    CHECK(error.isEmpty());
    CHECK(stages.size() >= 3);
    CHECK(stages.first() == MindMapDocument::LoadProgress::Stage::Reading);
    CHECK(stages.at(1) == MindMapDocument::LoadProgress::Stage::Parsing);
    CHECK(stages.last() == MindMapDocument::LoadProgress::Stage::Parsing);
    CHECK(loaded.canvases().size() == 2);
    CHECK(loaded.currentCanvasId() == secondId);
    CHECK(!loaded.isDirty());
    CHECK(loaded.filePath() == path);

    // 在读取阶段取消：out 保持原样、error 为空、文件内容不写回。
    MindMapDocument sentinel = MindMapDocument::createNew();
    const QString sentinelPath = dir.filePath(QStringLiteral("sentinel.leap"));
    sentinel.setFilePath(sentinelPath);
    sentinel.setFileDirty(true);
    const QString sentinelCurrent = sentinel.currentCanvasId();
    const QVector<CanvasData> sentinelCanvases = sentinel.canvases();
    int calls = 0;
    QString cancelError = QStringLiteral("stale-error");
    CHECK(!MindMapDocument::loadFromFile(
        path, &sentinel, &cancelError, [&](const MindMapDocument::LoadProgress&) {
            ++calls;
            return false;
        }));
    CHECK(calls == 1);
    CHECK(cancelError.isEmpty());
    CHECK(sameDocumentState(sentinel, sentinelCanvases, sentinelCurrent, sentinelPath, true));

    // 在读完文件后的解析阶段取消：out 仍保持原样。
    calls = 0;
    cancelError = QStringLiteral("stale-error");
    CHECK(!MindMapDocument::loadFromFile(
        path, &sentinel, &cancelError, [&](const MindMapDocument::LoadProgress& progress) {
            ++calls;
            return progress.stage != MindMapDocument::LoadProgress::Stage::Parsing || calls < 2;
        }));
    CHECK(calls >= 2);
    CHECK(cancelError.isEmpty());
    CHECK(sameDocumentState(sentinel, sentinelCanvases, sentinelCurrent, sentinelPath, true));

    // 在解析完成前（最后一次 Parsing 回调）取消：结果仍不采用。
    calls = 0;
    cancelError = QStringLiteral("stale-error");
    CHECK(!MindMapDocument::loadFromFile(
        path, &sentinel, &cancelError, [&](const MindMapDocument::LoadProgress&) {
            ++calls;
            return calls < 3;
        }));
    CHECK(sameDocumentState(sentinel, sentinelCanvases, sentinelCurrent, sentinelPath, true));

    // 损坏文件：错误信息非空；进度至少报过读取/解析。
    const QString brokenPath = dir.filePath(QStringLiteral("broken.leap"));
    CHECK(writeFileBytes(brokenPath, QByteArrayLiteral("{ not json")));
    MindMapDocument broken;
    QString brokenError;
    int brokenCalls = 0;
    CHECK(!MindMapDocument::loadFromFile(
        brokenPath, &broken, &brokenError, [&](const MindMapDocument::LoadProgress&) {
            ++brokenCalls;
            return true;
        }));
    CHECK(brokenCalls >= 2);
    CHECK(!brokenError.isEmpty());
    CHECK(broken.canvases().isEmpty());
    return 0;
}

static int loadFailureChecks() {
    QTemporaryDir dir;
    CHECK(dir.isValid());

    // 失败加载必须完全不动调用方的文档：画布、顺序、当前、路径、脏状态。
    MindMapDocument sentinel = MindMapDocument::createNew();
    const QString sentinelFirst = sentinel.currentCanvasId();
    const QString keptId = sentinel.addCanvas(QStringLiteral("保留画布"));
    CHECK(sentinel.setCanvasRoot(keptId, serializedRoot(QStringLiteral("保留根"))));
    CHECK(sentinel.setCurrentCanvasId(sentinelFirst));
    const QString sentinelPath = dir.filePath(QStringLiteral("sentinel.leap"));
    sentinel.setFilePath(sentinelPath);
    sentinel.setFileDirty(true);
    const QString sentinelCurrent = sentinel.currentCanvasId();
    const QVector<CanvasData> sentinelCanvases = sentinel.canvases();

    auto unchanged = [&]() {
        return sameDocumentState(sentinel, sentinelCanvases, sentinelCurrent,
                                 sentinelPath, true);
    };
    auto loadMustFail = [&](const QString& path) {
        QString error = QStringLiteral("stale-error");
        const bool loaded = MindMapDocument::loadFromFile(path, &sentinel, &error);
        return !loaded && !error.isEmpty() && error != QStringLiteral("stale-error")
            && unchanged();
    };

    const QJsonObject goodRoot = serializedRoot(QStringLiteral("好根"));
    QJsonObject canvasA = canvasObject(QStringLiteral("canvas-a"), QStringLiteral("甲"), goodRoot);
    QJsonObject canvasB = canvasObject(QStringLiteral("canvas-b"), QStringLiteral("乙"), goodRoot);

    // 重复 id。
    {
        const QString path = dir.filePath(QStringLiteral("duplicate-id.leap"));
        QJsonObject duplicate = canvasB;
        duplicate["id"] = QStringLiteral("canvas-a");
        CHECK(writeJson(path, newFormatObject(QJsonArray{canvasA, duplicate},
                                               QStringLiteral("canvas-a"))));
        CHECK(loadMustFail(path));
    }
    // 空画布列表。
    {
        const QString path = dir.filePath(QStringLiteral("empty-canvases.leap"));
        CHECK(writeJson(path, newFormatObject(QJsonArray(), QStringLiteral("canvas-a"))));
        CHECK(loadMustFail(path));
    }
    // 缺少 activeCanvasId（含 key 存在但为空/非字符串）。
    {
        const QString path = dir.filePath(QStringLiteral("missing-active.leap"));
        QJsonObject object = newFormatObject(QJsonArray{canvasA}, QString());
        object.remove("activeCanvasId");
        CHECK(writeJson(path, object));
        CHECK(loadMustFail(path));
    }
    {
        const QString path = dir.filePath(QStringLiteral("empty-active.leap"));
        CHECK(writeJson(path, newFormatObject(QJsonArray{canvasA}, QString())));
        CHECK(loadMustFail(path));
    }
    {
        const QString path = dir.filePath(QStringLiteral("nonstring-active.leap"));
        QJsonObject object = newFormatObject(QJsonArray{canvasA}, QStringLiteral("canvas-a"));
        object["activeCanvasId"] = 17;
        CHECK(writeJson(path, object));
        CHECK(loadMustFail(path));
    }
    // activeCanvasId 指向不存在的画布。
    {
        const QString path = dir.filePath(QStringLiteral("unknown-active.leap"));
        CHECK(writeJson(path, newFormatObject(QJsonArray{canvasA, canvasB},
                                               QStringLiteral("ghost"))));
        CHECK(loadMustFail(path));
    }
    // 画布 id 为空、非字符串、缺失。
    {
        const QString path = dir.filePath(QStringLiteral("empty-id.leap"));
        QJsonObject canvas = canvasA;
        canvas["id"] = QString();
        CHECK(writeJson(path, newFormatObject(QJsonArray{canvas}, QString())));
        CHECK(loadMustFail(path));
    }
    {
        const QString path = dir.filePath(QStringLiteral("nonstring-id.leap"));
        QJsonObject canvas = canvasA;
        canvas["id"] = 3;
        CHECK(writeJson(path, newFormatObject(QJsonArray{canvas}, QStringLiteral("canvas-a"))));
        CHECK(loadMustFail(path));
    }
    {
        const QString path = dir.filePath(QStringLiteral("missing-id.leap"));
        QJsonObject canvas = canvasA;
        canvas.remove("id");
        CHECK(writeJson(path, newFormatObject(QJsonArray{canvas}, QStringLiteral("canvas-a"))));
        CHECK(loadMustFail(path));
    }
    // 每张 root 必须是非空对象。
    {
        const QString path = dir.filePath(QStringLiteral("empty-root.leap"));
        QJsonObject canvas = canvasA;
        canvas["root"] = QJsonObject();
        CHECK(writeJson(path, newFormatObject(QJsonArray{canvas}, QStringLiteral("canvas-a"))));
        CHECK(loadMustFail(path));
    }
    {
        const QString path = dir.filePath(QStringLiteral("nonobject-root.leap"));
        QJsonObject canvas = canvasA;
        canvas["root"] = QStringLiteral("not-an-object");
        CHECK(writeJson(path, newFormatObject(QJsonArray{canvas}, QStringLiteral("canvas-a"))));
        CHECK(loadMustFail(path));
    }
    {
        const QString path = dir.filePath(QStringLiteral("missing-root.leap"));
        QJsonObject canvas = canvasA;
        canvas.remove("root");
        CHECK(writeJson(path, newFormatObject(QJsonArray{canvas}, QStringLiteral("canvas-a"))));
        CHECK(loadMustFail(path));
    }
    // canvases 不是数组、元素不是对象。
    {
        const QString path = dir.filePath(QStringLiteral("canvases-not-array.leap"));
        QJsonObject object = newFormatObject(QJsonArray{canvasA}, QStringLiteral("canvas-a"));
        object["canvases"] = 5;
        CHECK(writeJson(path, object));
        CHECK(loadMustFail(path));
    }
    {
        const QString path = dir.filePath(QStringLiteral("canvas-not-object.leap"));
        QJsonObject object = newFormatObject(QJsonArray{QStringLiteral("bad")},
                                             QStringLiteral("canvas-a"));
        CHECK(writeJson(path, object));
        CHECK(loadMustFail(path));
    }
    // 坏 JSON / 顶层不是对象 / 空文件 / 格式名不对。
    {
        const QString path = dir.filePath(QStringLiteral("bad-json.leap"));
        CHECK(writeFileBytes(path, QByteArray("{ this is not json")));
        CHECK(loadMustFail(path));
    }
    {
        const QString path = dir.filePath(QStringLiteral("array-top.leap"));
        CHECK(writeFileBytes(path, QByteArray("[1, 2, 3]")));
        CHECK(loadMustFail(path));
    }
    {
        const QString path = dir.filePath(QStringLiteral("empty-file.leap"));
        CHECK(writeFileBytes(path, QByteArray()));
        CHECK(loadMustFail(path));
    }
    {
        const QString path = dir.filePath(QStringLiteral("wrong-format.leap"));
        QJsonObject object = legacyObject(goodRoot);
        object["format"] = QStringLiteral("other");
        CHECK(writeJson(path, object));
        CHECK(loadMustFail(path));
    }
    // 旧格式兼容路径的坏数据：缺 root、空 root、root 非对象、既无 root 也无 canvases。
    {
        const QString path = dir.filePath(QStringLiteral("legacy-missing-root.leap"));
        QJsonObject object = legacyObject(goodRoot);
        object.remove("root");
        CHECK(writeJson(path, object));
        CHECK(loadMustFail(path));
    }
    {
        const QString path = dir.filePath(QStringLiteral("legacy-empty-root.leap"));
        CHECK(writeJson(path, legacyObject(QJsonObject())));
        CHECK(loadMustFail(path));
    }
    {
        const QString path = dir.filePath(QStringLiteral("legacy-nonobject-root.leap"));
        QJsonObject object = legacyObject(goodRoot);
        object["root"] = 9;
        CHECK(writeJson(path, object));
        CHECK(loadMustFail(path));
    }
    {
        const QString path = dir.filePath(QStringLiteral("neither-root-nor-canvases.leap"));
        QJsonObject object;
        object["format"] = QStringLiteral("mindmap");
        object["version"] = 13;
        CHECK(writeJson(path, object));
        CHECK(loadMustFail(path));
    }
    // 不存在的文件。
    {
        const QString path = dir.filePath(QStringLiteral("does-not-exist.leap"));
        CHECK(loadMustFail(path));
    }

    // out 为空指针时失败但不崩溃（error 仍能收到原因）。
    {
        QString error = QStringLiteral("stale-error");
        const bool loaded = MindMapDocument::loadFromFile(
            dir.filePath(QStringLiteral("duplicate-id.leap")), nullptr, &error);
        CHECK(!loaded);
        CHECK(!error.isEmpty());
        CHECK(error != QStringLiteral("stale-error"));
    }

    CHECK(unchanged());
    return 0;
}

static int saveFailureChecks() {
    QTemporaryDir dir;
    CHECK(dir.isValid());

    MindMapDocument document = MindMapDocument::createNew();
    const QString firstId = document.currentCanvasId();
    CHECK(document.setCanvasRoot(firstId, serializedRoot(QStringLiteral("保存根"))));
    const QString secondId = document.addCanvas(QStringLiteral("第二画布"));
    document.setCurrentCanvasId(firstId);
    document.setFilePath(QStringLiteral("original-path.leap"));
    document.setFileDirty(true);
    const QString currentId = document.currentCanvasId();
    const QVector<CanvasData> before = document.canvases();
    auto unchanged = [&]() {
        return sameDocumentState(document, before, currentId,
                                 QStringLiteral("original-path.leap"), true);
    };

    // 只读目标：保存失败，原文件保持原样，内存文档不变。
    {
        const QString target = dir.filePath(QStringLiteral("readonly.leap"));
        const QByteArray original("ORIGINAL CONTENT - MUST SURVIVE");
        CHECK(writeFileBytes(target, original));
        CHECK(QFile::setPermissions(target, QFileDevice::ReadOwner
                                                | QFileDevice::ReadGroup
                                                | QFileDevice::ReadOther));
        QString error = QStringLiteral("stale-error");
        const bool saved = document.saveToFile(target, &error);
        CHECK(!saved);
        CHECK(!error.isEmpty());
        CHECK(error != QStringLiteral("stale-error"));
        CHECK(readFileBytes(target) == original);
        CHECK(unchanged());
        CHECK(QFile::setPermissions(target, QFileDevice::ReadOwner
                                                | QFileDevice::WriteOwner
                                                | QFileDevice::ReadGroup
                                                | QFileDevice::WriteGroup
                                                | QFileDevice::ReadOther
                                                | QFileDevice::WriteOther));
    }

    // 目录不存在：失败，不创建半截文件，内存文档不变。
    {
        const QString missingDir = dir.filePath(QStringLiteral("no-such-dir"));
        const QString target = missingDir + QStringLiteral("/out.leap");
        QString error = QStringLiteral("stale-error");
        CHECK(!document.saveToFile(target, &error));
        CHECK(!error.isEmpty());
        CHECK(error != QStringLiteral("stale-error"));
        CHECK(!QFileInfo::exists(target));
        CHECK(unchanged());
    }

    // 目标是目录：失败且内存文档不变。
    {
        const QString target = dir.filePath(QStringLiteral("target-directory"));
        CHECK(QDir().mkpath(target));
        QString error = QStringLiteral("stale-error");
        CHECK(!document.saveToFile(target, &error));
        CHECK(!error.isEmpty());
        CHECK(error != QStringLiteral("stale-error"));
        CHECK(unchanged());
    }

    // 对照：同样的内存文档写到可写目标能成功，且不置脏、不改路径/当前。
    {
        const QString target = dir.filePath(QStringLiteral("writable.leap"));
        QString error = QStringLiteral("stale-error");
        CHECK(document.saveToFile(target, &error));
        CHECK(error.isEmpty());
        CHECK(QJsonDocument::fromJson(readFileBytes(target)).isObject());
        CHECK(unchanged());
    }
    return 0;
}

// 真实可解码的小 PNG 字节：背景序列化解析会用 QImage 校验图片有效性。
QByteArray tinyPngBytes() {
    QImage image(4, 4, QImage::Format_ARGB32);
    image.fill(QColor(10, 20, 30));
    QByteArray bytes;
    QBuffer buffer(&bytes);
    buffer.open(QIODevice::WriteOnly);
    image.save(&buffer, "PNG");
    return bytes;
}

// 画布背景：默认/图片(带 crop)往返；缺失键、未知 type、坏 base64、非法 crop 均按默认处理。
static int canvasBackgroundChecks() {
    MindMapDocument document = MindMapDocument::createNew();
    const QString id = document.currentCanvasId();
    CHECK(document.canvasBackground(id).type == CanvasBackground::Type::Default);
    CHECK(document.backgroundUnified()); // 默认统一开启
    CHECK(document.canvasBackground(QStringLiteral("missing")).type
          == CanvasBackground::Type::Default);

    CanvasBackground image;
    image.type = CanvasBackground::Type::Image;
    image.imageName = QStringLiteral("bg.png");
    image.imageFormat = QStringLiteral("png");
    image.imageData = tinyPngBytes();
    image.crop = QRectF(0.1, 0.2, 0.5, 0.6);
    CHECK(document.setCanvasBackground(id, image));
    CHECK(document.canvasBackground(id).isImage());
    CHECK(document.canvasBackground(id).crop == QRectF(0.1, 0.2, 0.5, 0.6));
    CHECK(document.isDirty());

    // 同值不重复置脏。
    document.markClean();
    CHECK(document.setCanvasBackground(id, image));
    CHECK(!document.isDirty());
    CHECK(!document.setCanvasBackground(QStringLiteral("missing"), image));

    // 复制画布带背景。
    const QString copyId = document.duplicateCanvas(id);
    CHECK(document.canvasBackground(copyId).imageData == image.imageData);
    CHECK(document.canvasBackground(copyId).crop == image.crop);

    // 未知 type / 空 data 的图片背景按默认处理。
    CanvasBackground unknown;
    unknown.type = static_cast<CanvasBackground::Type>(99);
    unknown.imageData = image.imageData;
    CHECK(!unknown.isImage());
    CanvasBackground noData;
    noData.type = CanvasBackground::Type::Image;
    CHECK(!noData.isImage());

    // 保存/重开往返：背景、crop 与统一开关保留。
    QTemporaryDir dir;
    CHECK(dir.isValid());
    const QString path = dir.filePath("bg.leap");
    QString error;
    document.setBackgroundUnified(false);
    CHECK(!document.backgroundUnified());
    CHECK(document.saveToFile(path, &error));
    MindMapDocument loaded;
    CHECK(MindMapDocument::loadFromFile(path, &loaded, &error));
    CHECK(loaded.canvasBackground(id).imageData == image.imageData);
    CHECK(loaded.canvasBackground(id).crop == image.crop);
    CHECK(loaded.canvasBackground(id).imageName == image.imageName);
    CHECK(loaded.canvasBackground(id).imageFormat == image.imageFormat);
    CHECK(!loaded.backgroundUnified());

    // 快照/恢复：恢复后回到旧值并置脏。
    const QVector<CanvasBackground> snapshot = document.canvasBackgroundsSnapshot();
    CHECK(snapshot.size() == document.canvases().size());
    CanvasBackground other;
    other.type = CanvasBackground::Type::Image;
    other.imageData = tinyPngBytes();
    other.imageFormat = QStringLiteral("png");
    CHECK(document.applyBackgroundToAllCanvases(other));
    CHECK(document.canvasBackground(id).imageData == other.imageData);
    CHECK(document.restoreCanvasBackgrounds(snapshot));
    CHECK(document.canvasBackground(id).imageData == image.imageData);
    CHECK(!document.restoreCanvasBackgrounds(QVector<CanvasBackground>()));

    // 裁剪窗口允许缩到铺满的 25%：crop 超出 [0,1] 也能保存/重开。
    CanvasBackground wideCrop = image;
    wideCrop.crop = QRectF(-0.25, -0.25, 1.5, 1.5);
    CHECK(document.setCanvasBackground(id, wideCrop));
    CHECK(document.saveToFile(path, &error));
    MindMapDocument wideLoaded;
    CHECK(MindMapDocument::loadFromFile(path, &wideLoaded, &error));
    CHECK(wideLoaded.canvasBackground(id).crop == QRectF(-0.25, -0.25, 1.5, 1.5));
    CHECK(document.setCanvasBackground(id, image));
    CHECK(document.saveToFile(path, &error));
    CHECK(MindMapDocument::loadFromFile(path, &loaded, &error));

    // 坏数据：未知 type、坏 base64、非法 crop 都回退到默认背景，不影响打开。
    QJsonObject doc = readJsonObject(path);
    QJsonArray canvases = doc.value("canvases").toArray();
    QJsonObject first = canvases.at(0).toObject();
    first["background"] = QJsonObject{{"type", "image"}, {"data", "@@@not-base64@@@"}};
    canvases[0] = first;
    doc["canvases"] = canvases;
    CHECK(writeJson(path, doc));
    CHECK(MindMapDocument::loadFromFile(path, &loaded, &error));
    CHECK(loaded.canvasBackground(id).type == CanvasBackground::Type::Default);

    // crop 非法（w <= 0）回退整图，但图片仍保留。
    QJsonObject badCrop = readJsonObject(path);
    QJsonArray canvases2 = badCrop.value("canvases").toArray();
    QJsonObject first2 = canvases2.at(0).toObject();
    first2["background"] = QJsonObject{
        {"type", "image"}, {"format", "png"}, {"data", QString::fromLatin1(tinyPngBytes().toBase64())},
        {"crop", QJsonArray{0.2, 0.2, 0, 0.5}}};
    canvases2[0] = first2;
    badCrop["canvases"] = canvases2;
    CHECK(writeJson(path, badCrop));
    CHECK(MindMapDocument::loadFromFile(path, &loaded, &error));
    CHECK(loaded.canvasBackground(id).crop == QRectF(0, 0, 1, 1));
    CHECK(loaded.canvasBackground(id).imageData == tinyPngBytes());

    // 旧文件（无 backgroundUnified 键）默认统一开启。
    QJsonObject noUnified = readJsonObject(path);
    noUnified.remove(QStringLiteral("backgroundUnified"));
    CHECK(writeJson(path, noUnified));
    CHECK(MindMapDocument::loadFromFile(path, &loaded, &error));
    CHECK(loaded.backgroundUnified());
    return 0;
}

} // namespace

int main(int argc, char** argv) {    QApplication app(argc, argv);
    CHECK(versionChecks() == 0);
    CHECK(defaultTreeChecks() == 0);
    CHECK(addCanvasChecks() == 0);
    CHECK(appendCanvasChecks() == 0);
    CHECK(moveCanvasChecks() == 0);
    CHECK(namingChecks() == 0);
    CHECK(duplicateChecks() == 0);
    CHECK(removeChecks() == 0);
    CHECK(currentDirtyAndRootChecks() == 0);
    CHECK(importedCanvasChecks() == 0);
    CHECK(legacyMigrationChecks() == 0);
    CHECK(multiCanvasFormatChecks() == 0);
    CHECK(loadProgressChecks() == 0);
    CHECK(loadFailureChecks() == 0);
    CHECK(saveFailureChecks() == 0);
    CHECK(canvasBackgroundChecks() == 0);
    qInfo() << "MindMapDocument checks passed";
    return 0;
}
