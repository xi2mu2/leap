# 查找/替换插件 Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** 交付一个 leap 插件，用 `Ctrl+F` 在整份导图中查找文本，并在保留富文本格式的前提下替换匹配，整次替换可一次撤销。

**Architecture:** `FindReplaceEngine` 只处理文档 JSON 与 `QTextDocument`，负责查找、匹配和富文本替换；`FindReplacePanel` 是查找/替换窗口；`FindReplacePlugin` 连接 `LeapHost` 的文档写入、节点定位和事件接口。插件只通过 `LeapPluginApi.h` 与宿主交互。

**Tech Stack:** C++17、Qt 6.5.3（Core / Gui / Widgets）、CMake、MinGW-w64 GCC 11.2.0、leap 插件 API 5。

**Spec:** `docs/superpowers/specs/2026-12-16-find-replace-plugin-design.md`

## Global Constraints

- 插件工具链必须是 MinGW 11.2.0 + Qt 6.5.3；不要改用 MSVC 或其他 Qt 版本。
- 插件源码只 include `LeapPluginApi.h` 与 Qt 头文件，不 include leap 内部头文件，也不链接 leap 目标文件。
- `plugin.json` 的 `apiVersion` 固定为 `5`；激活时要求宿主提供 `LeapDocumentWriter` 与 `LeapNavigator`。
- 所有文档写入只走 `LeapDocumentWriter::replaceDocument()`；事件回调里只安排 `QTimer`，不直接改文档。
- 搜索范围只有 `type == "text"` 的块；不搜索图片、公式、关系连线标签；匹配不跨文本块。
- 正则替换文本按字面量写入，不解释 `$1`、`\1` 等反向引用。
- 替换必须保留未命中的文字格式；纯文本块不得凭空新增 `html` 字段。
- 不提交与任务无关的既有改动；每次提交只包含本任务列出的文件。

## Review Focus

- 零长度正则匹配（如 `x*`、`a*`）必须跳过并继续前进，不能死循环 → Task 1 `regexGuardsAndUnicode`。
- 非法正则必须给出错误且不改动文档 → Task 1 `regexGuardsAndUnicode`、Task 2 `replaceAllUsesLiteralAndKeepsOtherBlocks`。
- 过期、越界或指向非文本块的匹配必须被拒绝且文档原样不动 → Task 2 `replaceOneRejectsStaleOrNonTextMatches`。
- 正则模式下替换文本含 `$` / `\` 时必须按字面量写入 → Task 2 `replaceAllUsesLiteralAndKeepsOtherBlocks`。
- 富文本块有 `text` 与 `html` 时以 `html` 为准，替换后两者都更新，周围加粗等格式和图片/公式块不变 → Task 2 `replaceOnePreservesFormatting`、`replaceAllUsesLiteralAndKeepsOtherBlocks`。
- 纯文本块替换后仍保持没有 `html` 字段 → Task 2 `replaceOnePlainTextDoesNotAddHtml`。

---

### Task 1: 查找引擎与搜索选项

**Files:**
- Create: `plugins/find_replace/FindReplaceEngine.h`
- Create: `plugins/find_replace/FindReplaceEngine.cpp`
- Create: `tests/FindReplaceEngineTest.cpp`
- Modify: `CMakeLists.txt`（在 `if(BUILD_TESTING)` 内增加引擎测试目标）

**Interfaces:**
- Consumes: 无。
- Produces:
  - `struct FindOptions { bool caseSensitive = false; bool wholeWord = false; bool useRegex = false; };`
  - `struct FindMatch { QString nodeId; int blockIndex = -1; int start = 0; int length = 0; QString preview; };`
  - `static bool FindReplaceEngine::validatePattern(const QString& query, const FindOptions& options, QString* error = nullptr);`
  - `static QVector<FindMatch> FindReplaceEngine::findMatches(const QJsonObject& doc, const QString& query, const FindOptions& options);`

- [ ] **Step 1: 写引擎搜索测试**

```cpp
#include "../plugins/find_replace/FindReplaceEngine.h"

#include <QApplication>
#include <QDebug>
#include <QJsonArray>
#include <QJsonObject>
#include <QString>

#define CHECK(condition) do { \
    if (!(condition)) { \
        qCritical() << "Failed at" << __LINE__ << #condition; \
        return 1; \
    } \
} while (false)

namespace {

QJsonObject textBlock(const QString& text, const QString& html = QString()) {
    QJsonObject block;
    block[QStringLiteral("type")] = QStringLiteral("text");
    block[QStringLiteral("text")] = text;
    if (!html.isEmpty()) block[QStringLiteral("html")] = html;
    return block;
}

QJsonObject makeNode(const QString& id, const QJsonArray& blocks,
                     const QJsonArray& children = QJsonArray(),
                     const QJsonArray& summaries = QJsonArray()) {
    QJsonObject node;
    node[QStringLiteral("id")] = id;
    node[QStringLiteral("blocks")] = blocks;
    node[QStringLiteral("children")] = children;
    node[QStringLiteral("summaries")] = summaries;
    node[QStringLiteral("expanded")] = true;
    return node;
}

QJsonObject sampleDoc() {
    const QJsonObject child = makeNode(
        QStringLiteral("1.1"),
        QJsonArray{textBlock(QStringLiteral("find one")),
                   textBlock(QStringLiteral("FIND two"))});
    const QJsonObject summary = makeNode(
        QStringLiteral("1.s1"),
        QJsonArray{textBlock(QStringLiteral("find summary"))});
    return makeNode(QStringLiteral("1"),
                    QJsonArray{textBlock(QStringLiteral("Find root"))},
                    QJsonArray{child}, QJsonArray{summary});
}

int literalSearchAndOptions() {
    const QJsonObject doc = sampleDoc();

    const FindOptions insensitive;
    const QVector<FindMatch> matches =
        FindReplaceEngine::findMatches(doc, QStringLiteral("find"), insensitive);
    CHECK(matches.size() == 4);
    CHECK(matches[0].nodeId == QStringLiteral("1"));
    CHECK(matches[0].blockIndex == 0);
    CHECK(matches[0].start == 0 && matches[0].length == 4);
    CHECK(matches[0].preview == QStringLiteral("Find root"));
    CHECK(matches[1].nodeId == QStringLiteral("1.1"));
    CHECK(matches[1].blockIndex == 0);
    CHECK(matches[2].nodeId == QStringLiteral("1.1"));
    CHECK(matches[2].blockIndex == 1);
    CHECK(matches[3].nodeId == QStringLiteral("1.s1"));

    FindOptions sensitive;
    sensitive.caseSensitive = true;
    const QVector<FindMatch> cased =
        FindReplaceEngine::findMatches(doc, QStringLiteral("FIND"), sensitive);
    CHECK(cased.size() == 1);
    CHECK(cased[0].blockIndex == 1);

    const QJsonObject wordDoc = makeNode(
        QStringLiteral("1"),
        QJsonArray{textBlock(QStringLiteral("cat cat_x cat2 _cat cat."))});
    FindOptions whole;
    whole.wholeWord = true;
    const QVector<FindMatch> words =
        FindReplaceEngine::findMatches(wordDoc, QStringLiteral("cat"), whole);
    CHECK(words.size() == 2);
    CHECK(words[0].start == 0);
    CHECK(words[1].start == 20);
    return 0;
}

int regexGuardsAndUnicode() {
    const QJsonObject doc = makeNode(
        QStringLiteral("1"), QJsonArray{textBlock(QStringLiteral("a😀a* target"))});

    FindOptions regex;
    regex.useRegex = true;
    QString error;
    CHECK(!FindReplaceEngine::validatePattern(QStringLiteral("("), regex, &error));
    CHECK(!error.isEmpty());
    CHECK(FindReplaceEngine::findMatches(doc, QStringLiteral("("), regex).isEmpty());
    CHECK(FindReplaceEngine::findMatches(doc, QStringLiteral("x*"), regex).isEmpty());

    const QVector<FindMatch> stars =
        FindReplaceEngine::findMatches(doc, QStringLiteral("a*"), regex);
    CHECK(stars.size() == 2);
    CHECK(stars[0].start == 0 && stars[0].length == 1);
    CHECK(stars[1].start == 3 && stars[1].length == 1);

    const QVector<FindMatch> target =
        FindReplaceEngine::findMatches(doc, QStringLiteral("target"), FindOptions{});
    CHECK(target.size() == 1);
    CHECK(target[0].start == 6);
    CHECK(target[0].length == 6);

    error.clear();
    CHECK(FindReplaceEngine::validatePattern(QStringLiteral("a+"), regex, &error));
    CHECK(error.isEmpty());
    return 0;
}

} // namespace

int main(int argc, char** argv) {
    QApplication app(argc, argv);
    if (literalSearchAndOptions() != 0) return 1;
    if (regexGuardsAndUnicode() != 0) return 1;
    qInfo() << "FindReplaceEngineTest (search) passed";
    return 0;
}
```

- [ ] **Step 2: 在 `CMakeLists.txt` 的 `if(BUILD_TESTING)` 内登记测试目标**

```cmake
add_executable(mindmap_find_replace_engine_test
    tests/FindReplaceEngineTest.cpp
    plugins/find_replace/FindReplaceEngine.cpp
    plugins/find_replace/FindReplaceEngine.h)
target_include_directories(mindmap_find_replace_engine_test PRIVATE "${CMAKE_SOURCE_DIR}")
target_link_libraries(mindmap_find_replace_engine_test PRIVATE Qt6::Core Qt6::Gui Qt6::Widgets)
add_test(NAME mindmap_find_replace_engine_test COMMAND mindmap_find_replace_engine_test)
set_tests_properties(mindmap_find_replace_engine_test PROPERTIES
    ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 30)
```

- [ ] **Step 3: 先写最小桩，让测试可编译并失败**

创建 `FindReplaceEngine.h`，声明 `FindOptions`、`FindMatch` 和两个静态方法；`FindReplaceEngine.cpp` 先提供空桩：`validatePattern` 返回 `true` 且不写 `error`，`findMatches` 返回空 `QVector<FindMatch>()`。

```powershell
cmake -S . -B build-fr -G "MinGW Makefiles" -DCMAKE_BUILD_TYPE=Debug -DCMAKE_PREFIX_PATH="C:/Qt/6.5.3/mingw_64" -DBUILD_TESTING=ON
cmake --build build-fr --target mindmap_find_replace_engine_test -j 8
$env:Path = "C:\Qt\6.5.3\mingw_64\bin;C:\Qt\Tools\mingw1120_64\bin;$env:Path"
ctest --test-dir build-fr -R mindmap_find_replace_engine_test --output-on-failure
```
Expected: 编译成功，测试失败于 `matches.size() == 4`（输出 `Failed at ... matches.size() == 4`）。

- [ ] **Step 4: 实现 `FindReplaceEngine` 的搜索部分**

把桩替换为真实实现。

`FindReplaceEngine.h` 只声明 `FindOptions`、`FindMatch` 和上面的两个静态方法，不继承 `QObject`，不需要 moc。

`FindReplaceEngine.cpp` 的实现约束：

- `validatePattern`：空查询返回 `true`；非正则模式返回 `true`；正则模式用 `QRegularExpression` 编译，构造选项在 `!caseSensitive` 时加 `CaseInsensitiveOption`；非法时把 `errorString()` 写入 `error` 并返回 `false`。
- `findMatches`：查询为空或 `validatePattern` 失败时返回空列表。递归遍历节点，节点 id 按 `1`、`1.1`、`1.s1` 的规则由结构生成；先处理当前节点，再处理 `children`，最后处理 `summaries`。每个 `type == "text"` 的块单独处理。
- 文本来源：块有 `html` 时加载 `QTextDocument::setHtml()`，否则 `setPlainText()`。正则模式用 `QRegularExpression::globalMatch`；字面量模式用 `QRegularExpression::escape(query)` 后同样搜索。循环中用 `capturedEnd() > capturedStart()` 跳过零长度匹配，并根据匹配状态继续前进，不能原地重试。
- `wholeWord`：匹配起点前一字符和终点后一字符都不能是字母、数字或 `_`；越界视为边界。
- 每个结果填入 `nodeId`、`blockIndex`、UTF-16 的 `start` / `length`，`preview` 为文本块的纯文本全文。匹配按块顺序、起始位置升序返回。

- [ ] **Step 5: 运行测试并确认通过**

```powershell
$env:Path = "C:\Qt\6.5.3\mingw_64\bin;C:\Qt\Tools\mingw1120_64\bin;$env:Path"
cmake --build build-fr --target mindmap_find_replace_engine_test -j 8
ctest --test-dir build-fr -R mindmap_find_replace_engine_test --output-on-failure
```
Expected: `100% tests passed`，测试输出 `FindReplaceEngineTest (search) passed`。

- [ ] **Step 6: 提交**

```powershell
git add -- plugins/find_replace/FindReplaceEngine.h plugins/find_replace/FindReplaceEngine.cpp tests/FindReplaceEngineTest.cpp CMakeLists.txt
git commit -m "新增查找引擎搜索与测试" -- plugins/find_replace/FindReplaceEngine.h plugins/find_replace/FindReplaceEngine.cpp tests/FindReplaceEngineTest.cpp CMakeLists.txt
```

---

### Task 2: 富文本替换引擎

**Files:**
- Modify: `plugins/find_replace/FindReplaceEngine.h`
- Modify: `plugins/find_replace/FindReplaceEngine.cpp`
- Modify: `tests/FindReplaceEngineTest.cpp`

**Interfaces:**
- Consumes: Task 1 的 `FindOptions`、`FindMatch`、`FindReplaceEngine::findMatches`、`validatePattern`。
- Produces:
  - `static bool FindReplaceEngine::replaceOne(QJsonObject& doc, const FindMatch& match, const QString& replacement, QString* error = nullptr);`
  - `static int FindReplaceEngine::replaceAll(QJsonObject& doc, const QString& query, const QString& replacement, const FindOptions& options, QString* error = nullptr);`
  - 约定：失败时 `doc` 保持调用前的内容；`replaceAll` 返回成功替换的处数，非法正则时返回 `0` 且 `error` 非空。

- [ ] **Step 1: 追加替换测试**

在测试文件的匿名 namespace 中追加辅助函数：

```cpp
QJsonObject richDoc() {
    QJsonObject rich = textBlock(QStringLiteral("alpha target omega"),
        QStringLiteral("<p><b>alpha target</b> omega</p>"));
    rich[QStringLiteral("textWidth")] = 240;
    QJsonObject image;
    image[QStringLiteral("type")] = QStringLiteral("image");
    image[QStringLiteral("data")] = QStringLiteral("abc");
    QJsonObject formula;
    formula[QStringLiteral("type")] = QStringLiteral("formula");
    formula[QStringLiteral("latex")] = QStringLiteral("x^2");
    return makeNode(QStringLiteral("1"), QJsonArray{rich, image, formula});
}
```

再追加测试函数（需要新增 `#include <QFont>`、`#include <QTextCursor>`、`#include <QTextDocument>`）：

```cpp
int replaceOnePreservesFormatting() {
    QJsonObject doc = richDoc();
    const QJsonObject before = doc;
    const FindMatch match =
        FindReplaceEngine::findMatches(doc, QStringLiteral("target"), FindOptions{}).value(0);
    CHECK(match.nodeId == QStringLiteral("1") && match.start == 6 && match.length == 6);

    QString error;
    CHECK(FindReplaceEngine::replaceOne(doc, match, QStringLiteral("there"), &error));
    const QJsonArray blocks = doc[QStringLiteral("blocks")].toArray();
    const QJsonObject block = blocks.at(0).toObject();
    CHECK(block[QStringLiteral("text")].toString() == QStringLiteral("alpha there omega"));
    CHECK(block.contains(QStringLiteral("html")));
    CHECK(block[QStringLiteral("html")].toString().contains(QStringLiteral("there")));
    CHECK(!block[QStringLiteral("html")].toString().contains(QStringLiteral("target")));
    CHECK(block[QStringLiteral("textWidth")].toInt() == 240);
    CHECK(blocks.at(1) == before[QStringLiteral("blocks")].toArray().at(1));
    CHECK(blocks.at(2) == before[QStringLiteral("blocks")].toArray().at(2));

    QTextDocument parsed;
    parsed.setHtml(block[QStringLiteral("html")].toString());
    CHECK(parsed.toPlainText().trimmed() == QStringLiteral("alpha there omega"));
    QTextCursor bold(&parsed);
    bold.setPosition(0);
    bold.setPosition(1, QTextCursor::KeepAnchor);
    CHECK(bold.charFormat().fontWeight() >= QFont::Bold);
    QTextCursor plain(&parsed);
    plain.setPosition(12);
    plain.setPosition(13, QTextCursor::KeepAnchor);
    CHECK(plain.charFormat().fontWeight() < QFont::Bold);
    return 0;
}

int replaceOnePlainTextDoesNotAddHtml() {
    QJsonObject doc = makeNode(
        QStringLiteral("1"), QJsonArray{textBlock(QStringLiteral("find find"))});
    const QVector<FindMatch> matches =
        FindReplaceEngine::findMatches(doc, QStringLiteral("find"), FindOptions{});
    CHECK(matches.size() == 2);
    QString error;
    CHECK(FindReplaceEngine::replaceOne(doc, matches.at(1), QStringLiteral("there"), &error));
    const QJsonObject block =
        doc[QStringLiteral("blocks")].toArray().at(0).toObject();
    CHECK(block[QStringLiteral("text")].toString() == QStringLiteral("find there"));
    CHECK(!block.contains(QStringLiteral("html")));
    return 0;
}

int replaceAllUsesLiteralAndKeepsOtherBlocks() {
    QJsonObject doc = makeNode(
        QStringLiteral("1"),
        QJsonArray{textBlock(QStringLiteral("a1 b2")),
                   textBlock(QStringLiteral("plain a1"))});
    FindOptions regex;
    regex.useRegex = true;
    QString error;
    int count = FindReplaceEngine::replaceAll(
        doc, QStringLiteral("([a-z])(\\d)"), QStringLiteral("$2\\1"), regex, &error);
    CHECK(error.isEmpty());
    CHECK(count == 3);
    const QJsonArray blocks = doc[QStringLiteral("blocks")].toArray();
    CHECK(blocks.at(0).toObject()[QStringLiteral("text")].toString()
          == QStringLiteral("$2\\1 $2\\1"));
    CHECK(blocks.at(1).toObject()[QStringLiteral("text")].toString()
          == QStringLiteral("plain $2\\1"));
    CHECK(!blocks.at(1).toObject().contains(QStringLiteral("html")));

    QJsonObject rich = richDoc();
    const QJsonObject before = rich;
    count = FindReplaceEngine::replaceAll(
        rich, QStringLiteral("target"), QStringLiteral("there"), FindOptions{}, &error);
    CHECK(count == 1);
    CHECK(rich[QStringLiteral("blocks")].toArray().at(0).toObject()
              [QStringLiteral("html")].toString().contains(QStringLiteral("there")));
    CHECK(rich[QStringLiteral("blocks")].toArray().at(1)
          == before[QStringLiteral("blocks")].toArray().at(1));
    CHECK(rich[QStringLiteral("blocks")].toArray().at(2)
          == before[QStringLiteral("blocks")].toArray().at(2));

    QJsonObject invalid = richDoc();
    const QJsonObject invalidBefore = invalid;
    error.clear();
    count = FindReplaceEngine::replaceAll(invalid, QStringLiteral("("),
                                          QStringLiteral("x"), regex, &error);
    CHECK(count == 0);
    CHECK(!error.isEmpty());
    CHECK(invalid == invalidBefore);
    return 0;
}

int replaceOneRejectsStaleOrNonTextMatches() {
    QJsonObject doc = makeNode(
        QStringLiteral("1"), QJsonArray{textBlock(QStringLiteral("abc target"))});
    const FindMatch base =
        FindReplaceEngine::findMatches(doc, QStringLiteral("target"), FindOptions{}).value(0);
    const QJsonObject before = doc;
    QString error;

    FindMatch stale = base;
    stale.start = 999;
    CHECK(!FindReplaceEngine::replaceOne(doc, stale, QStringLiteral("x"), &error));
    CHECK(!error.isEmpty());
    CHECK(doc == before);

    FindMatch missing = base;
    missing.nodeId = QStringLiteral("9.9");
    error.clear();
    CHECK(!FindReplaceEngine::replaceOne(doc, missing, QStringLiteral("x"), &error));
    CHECK(!error.isEmpty());
    CHECK(doc == before);

    QJsonObject media;
    media[QStringLiteral("type")] = QStringLiteral("formula");
    media[QStringLiteral("latex")] = QStringLiteral("x^2");
    QJsonObject withMedia =
        makeNode(QStringLiteral("1"), QJsonArray{textBlock(QStringLiteral("abc")), media});
    const QJsonObject mediaBefore = withMedia;
    FindMatch nonText;
    nonText.nodeId = QStringLiteral("1");
    nonText.blockIndex = 1;
    nonText.start = 0;
    nonText.length = 1;
    error.clear();
    CHECK(!FindReplaceEngine::replaceOne(withMedia, nonText, QStringLiteral("x"), &error));
    CHECK(!error.isEmpty());
    CHECK(withMedia == mediaBefore);
    return 0;
}
```

在 `main` 中追加调用（放在现有两个检查之后）：

```cpp
    if (replaceOnePreservesFormatting() != 0) return 1;
    if (replaceOnePlainTextDoesNotAddHtml() != 0) return 1;
    if (replaceAllUsesLiteralAndKeepsOtherBlocks() != 0) return 1;
    if (replaceOneRejectsStaleOrNonTextMatches() != 0) return 1;
```

- [ ] **Step 2: 运行测试，确认替换断言失败**

```powershell
$env:Path = "C:\Qt\6.5.3\mingw_64\bin;C:\Qt\Tools\mingw1120_64\bin;$env:Path"
cmake --build build-fr --target mindmap_find_replace_engine_test -j 8
ctest --test-dir build-fr -R mindmap_find_replace_engine_test --output-on-failure
```
Expected: 编译失败（`replaceOne` / `replaceAll` 未声明）或测试失败。

- [ ] **Step 3: 实现 `replaceOne` 与 `replaceAll`**

实现约束：

- 所有修改先在 `QJsonObject working = doc` 的副本上进行，全部成功后才 `doc = working`；任何校验失败都写 `error` 并保持 `doc` 不变。
- `replaceOne` 按 `nodeId` 找到节点、按 `blockIndex` 找到块，并检查：节点存在、块是 `type == "text"`、`length > 0`、`start >= 0`、`start + length <= 块纯文本长度`。不满足时返回 `false` 并设置 `error`。
- 单个文本块的替换：用与搜索相同的规则载入 `QTextDocument`（有 `html` 用 `setHtml`，否则 `setPlainText`）；取匹配起点处的字符格式；用 `QTextCursor` 选中 `[start, start + length)` 并 `insertText(replacement, format)`，只替换该范围。范围按 `start` 降序处理，避免先替换前面的匹配改变后面偏移。
- 写回块时保留块的其他键；总是更新 `text`；仅当原块有 `html` 时才更新 `html`。未命中的块保持原对象不变。
- `replaceAll` 先调用 `validatePattern`；失败时写 `error` 并返回 `0`。然后找出全部匹配，按 `(nodeId, blockIndex)` 分组，每个文本块只载入一次文档并一次应用该块全部匹配；最后写回所有命中块并返回替换总数。
- `replaceAll` 在已构建工作副本时发生任何内部错误，仍不得把半成品赋回 `doc`。

- [ ] **Step 4: 运行全部引擎测试并确认通过**

```powershell
$env:Path = "C:\Qt\6.5.3\mingw_64\bin;C:\Qt\Tools\mingw1120_64\bin;$env:Path"
cmake --build build-fr --target mindmap_find_replace_engine_test -j 8
ctest --test-dir build-fr -R mindmap_find_replace_engine_test --output-on-failure
```
Expected: `100% tests passed`，测试输出 `FindReplaceEngineTest passed`（把测试文件末尾的 qInfo 文案改成这个）。

- [ ] **Step 5: 提交**

```powershell
git add -- plugins/find_replace/FindReplaceEngine.h plugins/find_replace/FindReplaceEngine.cpp tests/FindReplaceEngineTest.cpp
git commit -m "实现富文本保留格式的查找替换" -- plugins/find_replace/FindReplaceEngine.h plugins/find_replace/FindReplaceEngine.cpp tests/FindReplaceEngineTest.cpp
```

---

### Task 3: 插件入口、查找窗口与结果导航

**Files:**
- Create: `plugins/find_replace/plugin.json`
- Create: `plugins/find_replace/FindReplacePanel.h`
- Create: `plugins/find_replace/FindReplacePanel.cpp`
- Create: `plugins/find_replace/FindReplacePlugin.cpp`
- Create: `plugins/find_replace/CMakeLists.txt`
- Modify: `CMakeLists.txt`（增加插件构建目标）

**Interfaces:**
- Consumes: Task 1/2 的 `FindReplaceEngine` 搜索接口；`LeapPlugin`、`LeapHost`、`LeapDocumentWriter`、`LeapNavigator`。
- Produces（窗口接口，Task 4 会在其上增加替换控件）：

```cpp
class FindReplacePanel : public QDialog {
    Q_OBJECT
public:
    explicit FindReplacePanel(QWidget* parent = nullptr);
    QString query() const;
    FindOptions options() const;
    void setOptions(const FindOptions& options);
    void setMatches(const QVector<FindMatch>& matches, int currentIndex);
    void setStatus(const QString& text, bool error = false);
    void applyHostColors(LeapHost* host);
    void focusQuery();
signals:
    void searchChanged();
    void previousRequested();
    void nextRequested();
    void matchActivated(int index);
    void closed(const QSize& size);
protected:
    void closeEvent(QCloseEvent* event) override;
};
```

- [ ] **Step 1: 写 `plugin.json`**

```json
{
  "name": "查找替换",
  "apiVersion": 5,
  "version": "1.0.0",
  "author": "leap",
  "description": "在整份导图中查找文本并保留富文本格式替换，支持 Ctrl+F。"
}
```

- [ ] **Step 2: 实现 `FindReplacePanel`（查找部分）**

布局包含：查询 `QLineEdit`、三个复选框（区分大小写 / 全字匹配 / 正则表达式）、结果 `QListWidget`、匹配计数 `QLabel`、状态 `QLabel`、上一处/下一处按钮。窗口标题“查找和替换”，构造时 `setModal(false)`，不在这里设置 `WA_DeleteOnClose`（由插件创建时设置）。

交互约定：

- 查询文本变化、选项切换都发出 `searchChanged()`；`setOptions` 用 `QSignalBlocker` 阻止信号，只更新控件状态。
- `setMatches(matches, currentIndex)` 重建列表项：文本用 `match.preview`，空 preview 显示“（空文本）”，tooltip 显示 `nodeId`；计数显示 `currentIndex + 1 / matches.size()`，空结果显示 `0 / 0`。不要因为程序设置当前项而发出 `matchActivated`。
- 点击结果项发出 `matchActivated(row)`；上一处/下一处按钮发出对应信号；`focusQuery()` 调用 `m_query->setFocus()` 并 `selectAll()`。
- `setStatus` 设置状态文字；`error == true` 使用强调/错误颜色，否则用次要文字颜色。
- `applyHostColors(host)` 只用 `LeapHost` 的颜色令牌（`textColor`、`secondaryTextColor`、`borderColor`、`cardColor`、`windowColor`、`accentColor`）设置样式，不硬编码十六进制色值。
- `closeEvent` 发出 `closed(size())` 后调用基类实现。

- [ ] **Step 3: 实现插件的激活、窗口打开与搜索导航**

`FindReplacePlugin.cpp` 中的类：

```cpp
class FindReplacePlugin : public QObject, public LeapPlugin {
    Q_OBJECT
    Q_PLUGIN_METADATA(IID LEAP_PLUGIN_IID FILE "plugin.json")
    Q_INTERFACES(LeapPlugin)
public:
    bool activate(LeapHost* host, QString* errorMessage) override;
    void deactivate() override;
private:
    void showPanel();
    void refreshMatches(int preferredIndex = 0);
    void selectMatch(int index);
    void nextMatch();
    void previousMatch();
    LeapHost* m_host = nullptr;
    LeapDocumentWriter* m_writer = nullptr;
    LeapNavigator* m_navigator = nullptr;
    QPointer<FindReplacePanel> m_panel;
    QVector<FindMatch> m_matches;
    int m_currentIndex = -1;
};
```

行为约定：

- `activate`：`host` 为空失败；`m_writer = dynamic_cast<LeapDocumentWriter*>(host)`，为空时写“宿主没有提供 LeapDocumentWriter（API 4+）”；`m_navigator = dynamic_cast<LeapNavigator*>(host)`，为空时写“宿主没有提供 LeapNavigator（API 5）”。创建侧边栏按钮：`text = "查找"`、`tooltip = "在整份导图中查找和替换文本"`、`shortcut = "Ctrl+F"`、图标留空。按钮触发 `showPanel()`；若 `addToolbarButton` 返回空则失败。
- `showPanel`：已有面板时 `raise()`、`activateWindow()`、`focusQuery()`；没有时以 `QApplication::activeWindow()` 为父对象新建 `FindReplacePanel`，设置 `Qt::WA_DeleteOnClose`，调用 `applyHostColors(m_host)`，连接 `searchChanged → refreshMatches(0)`、`previousRequested → previousMatch`、`nextRequested → nextMatch`、`matchActivated → selectMatch`，`show()` 后 `focusQuery()`，再 `refreshMatches(0)`。
- `refreshMatches(preferredIndex)`：查询为空时清空匹配、计数并返回；非法正则时 `setStatus(error, true)`、清空匹配和计数；否则调用 `findMatches(m_host->documentToJson(), query, options)`。匹配为空时索引为 `-1`；否则 `preferredIndex` 夹到 `[0, matches.size() - 1]`。最后调用 `m_panel->setMatches(m_matches, m_currentIndex)`。刷新本身不改变画布选中节点。
- `selectMatch(index)`：越界直接返回；保存 `m_currentIndex`；调用 `m_panel->setMatches`；调用 `m_navigator->selectNodeById(m_matches.at(index).nodeId)`，失败时 `setStatus("无法定位到节点", true)`。
- `nextMatch` / `previousMatch`：无匹配直接返回；无当前项时 next 选 0、previous 选最后一项；否则循环取下一项/上一项并调用 `selectMatch`。
- `deactivate`：清空 `m_host`、`m_writer`、`m_navigator`；若 `m_panel` 存在则关闭；清空匹配。

类实现需要 `#include <QApplication>`、`#include <QPointer>`、`#include <QTimer>` 等 Qt 头文件。`deactivate`：清空 `m_host`、`m_writer`、`m_navigator`；若 `m_panel` 存在则关闭；清空匹配。

类实现末尾 `#include "FindReplacePlugin.moc"`。

- [ ] **Step 4: 增加独立构建与主工程构建目标**

`plugins/find_replace/CMakeLists.txt` 参照 `examples/markdown_import/CMakeLists.txt`：`cmake_minimum_required(VERSION 3.16)`、C++17、`AUTOMOC ON`、`find_package(Qt6 REQUIRED COMPONENTS Core Gui Widgets)`；按 `LEAP_PLUGIN_API_DIR`、本目录、`../../LeapPluginApi.h` 的顺序定位 API 头；`add_library(leap_find_replace_plugin MODULE FindReplacePlugin.cpp FindReplacePanel.cpp FindReplaceEngine.cpp plugin.json)`；链接 `Qt6::Core Qt6::Gui Qt6::Widgets`；设置 `PREFIX ""`，输出到 `${CMAKE_BINARY_DIR}`；构建后复制 `plugin.json` 到输出目录。

在根 `CMakeLists.txt` 末尾示例插件之后增加目标：

```cmake
add_library(leap_find_replace_plugin MODULE EXCLUDE_FROM_ALL
    plugins/find_replace/FindReplacePlugin.cpp
    plugins/find_replace/FindReplacePanel.cpp
    plugins/find_replace/FindReplaceEngine.cpp
    plugins/find_replace/plugin.json
    LeapPluginApi.h
)
target_include_directories(leap_find_replace_plugin PRIVATE
    "${CMAKE_SOURCE_DIR}"
    "${CMAKE_SOURCE_DIR}/plugins/find_replace"
)
target_link_libraries(leap_find_replace_plugin PRIVATE Qt6::Core Qt6::Gui Qt6::Widgets)
set_target_properties(leap_find_replace_plugin PROPERTIES
    PREFIX ""
    LIBRARY_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/plugins/find_replace"
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/plugins/find_replace"
)
```

- [ ] **Step 5: 构建并手动验证查找功能**

```powershell
cmake -S . -B build-fr -G "MinGW Makefiles" -DCMAKE_BUILD_TYPE=Debug -DCMAKE_PREFIX_PATH="C:/Qt/6.5.3/mingw_64" -DBUILD_TESTING=ON
cmake --build build-fr --target leap leap_find_replace_plugin -j 8
```
Expected: 生成 `build-fr/plugins/find_replace/leap_find_replace_plugin.dll`，构建无错误。

启动 `build-fr/leap.exe`，打开带多节点、概要节点的文档，手动检查：
- 帮助里的插件列表显示“查找替换”，设置→插件里该插件处于启用状态。
- 按 `Ctrl+F` 打开“查找和替换”窗口，同时仍能操作主窗口（非模态）。
- 搜索现有文本，计数正确；点击结果、上一处/下一处能选中并滚动到对应节点，到达末尾后循环。
- 输入非法正则时显示错误，不崩溃；输入空查询时计数为 0。

- [ ] **Step 6: 提交**

```powershell
git add -- plugins/find_replace/plugin.json plugins/find_replace/FindReplacePanel.h plugins/find_replace/FindReplacePanel.cpp plugins/find_replace/FindReplacePlugin.cpp plugins/find_replace/CMakeLists.txt CMakeLists.txt
git commit -m "新增查找替换插件入口与结果导航" -- plugins/find_replace/plugin.json plugins/find_replace/FindReplacePanel.h plugins/find_replace/FindReplacePanel.cpp plugins/find_replace/FindReplacePlugin.cpp plugins/find_replace/CMakeLists.txt CMakeLists.txt
```

---

### Task 4: 替换操作与撤销语义

**Files:**
- Modify: `plugins/find_replace/FindReplacePanel.h`
- Modify: `plugins/find_replace/FindReplacePanel.cpp`
- Modify: `plugins/find_replace/FindReplacePlugin.cpp`

**Interfaces:**
- Consumes: Task 2 的 `replaceOne` / `replaceAll`；Task 3 的面板与导航方法。
- Produces:
  - `FindReplacePanel` 新增 `QString replacement() const;`，以及信号 `void replaceRequested();`、`void replaceAllRequested();`。
  - 插件内部新增 `void replaceCurrent();`、`void replaceAll();`。

- [ ] **Step 1: 给面板增加替换输入与按钮**

在查询区域下方增加替换 `QLineEdit`，以及“替换”“全部替换”按钮；`replacement()` 返回输入文本；两个按钮分别发出 `replaceRequested` / `replaceAllRequested`。替换输入变化不触发搜索。

- [ ] **Step 2: 实现插件的替换处理**

行为约定：

- `replaceCurrent`：没有匹配或当前索引无效时 `setStatus("没有可替换的匹配", true)` 并返回。取当前 `FindMatch` 的副本；`QJsonObject doc = m_host->documentToJson()`；调用 `FindReplaceEngine::replaceOne(doc, match, panel->replacement(), &error)`，失败则显示 `error`。成功后调用 `m_writer->replaceDocument(doc)`；返回 `false` 时显示“替换文档失败”。成功后保存旧索引、`setStatus("已替换 1 处")`，用 `QTimer::singleShot(0, this, ...)` 执行：`refreshMatches(oldIndex)`；若 `m_currentIndex >= 0`，调用 `selectMatch(m_currentIndex)` 重新选中对应节点。
- `replaceAll`：`doc = m_host->documentToJson()`；调用 `FindReplaceEngine::replaceAll(doc, query, replacement, options, &error)`。`error` 非空时显示错误并返回；返回 0 时显示“没有可替换的匹配”并返回。否则调用 `m_writer->replaceDocument(doc)`，失败显示“替换文档失败”；成功后 `setStatus("已替换 N 处")`，用 `QTimer::singleShot(0, this, ...)` 执行 `refreshMatches(0)`，若仍有匹配则 `selectMatch(0)`。
- 在 `showPanel` 中把 `replaceRequested` 连到 `replaceCurrent`、`replaceAllRequested` 连到 `replaceAll`。
- 单次替换和全部替换都必须一次写入一份完整文档，保证一次撤销即可整体回退；`replaceDocument()` 的内部语义（清空重做栈、选中回到根节点）由宿主负责，插件只负责替换后重新选中对应节点。

- [ ] **Step 3: 构建并手动验证替换**

```powershell
cmake --build build-fr --target leap leap_find_replace_plugin -j 8
```
手动检查：
- 在含加粗、下划线、高亮、颜色文字的节点里替换当前匹配，周围格式与未命中文字保持原样；保存并重新打开文档后替换结果仍在。
- 点击“全部替换”后统计正确；按一次 `Ctrl+Z` 恢复替换前的整份文档。
- 在含图片、公式块的文档中替换文字，图片和公式保持不变。
- 正则模式下替换文本包含 `$1` 或反斜杠时，按字面量写入。

- [ ] **Step 4: 提交**

```powershell
git add -- plugins/find_replace/FindReplacePanel.h plugins/find_replace/FindReplacePanel.cpp plugins/find_replace/FindReplacePlugin.cpp
git commit -m "实现查找替换的替换操作与重新定位" -- plugins/find_replace/FindReplacePanel.h plugins/find_replace/FindReplacePanel.cpp plugins/find_replace/FindReplacePlugin.cpp
```

---

### Task 5: 文档事件联动、配置与主题

**Files:**
- Modify: `plugins/find_replace/FindReplacePlugin.cpp`
- Modify: `plugins/find_replace/FindReplacePanel.cpp`（仅在需要时补设置状态的调用）

**Interfaces:**
- Consumes: Task 3/4 的面板与替换方法；`LeapEventSink`、`LeapHost::pluginSetting` / `setPluginSetting`、颜色令牌。
- Produces: 插件同时实现 `LeapEventSink`；设置键固定为 `caseSensitive`、`wholeWord`、`useRegex`、`windowWidth`、`windowHeight`。

- [ ] **Step 1: 实现事件与防抖刷新**

- 类声明改为同时继承 `LeapEventSink`，`Q_INTERFACES(LeapPlugin LeapEventSink)`。
- 插件成员增加 `QTimer m_refreshTimer`。在 `activate` 中设为单次触发、间隔 150ms，`timeout` 时若面板存在则调用 `refreshMatches(m_currentIndex)`。
- 实现：
  - `onDocumentChanged()`：若面板存在，启动防抖定时器。
  - `onDocumentLoaded(const QString&)`：面板存在时立即清空 `m_matches`、`m_currentIndex = -1`、调用 `setMatches({}, -1)`，再启动防抖定时器；避免显示上一份文档的结果。
  - `onSelectionChanged(bool)`：空实现。
  - `onThemeChanged(bool)`：面板存在时调用 `applyHostColors(m_host)`。
- 回调里只读 `m_panel`、启动定时器或更新颜色，不能调用 `replaceDocument` 或其他文档写方法。
- `deactivate` 中停止定时器。

- [ ] **Step 2: 读取和保存插件设置**

- 在 `showPanel` 创建面板后：
  - 构造 `FindOptions`，按 `m_host->pluginSetting("caseSensitive", false).toBool()` 等三个键恢复选项，调用 `panel->setOptions(options)`。
  - 读取 `windowWidth`（默认 520）、`windowHeight`（默认 460），`resize` 到有效尺寸。
  - 调用 `panel->applyHostColors(m_host)`。
- 连接面板 `searchChanged`：除刷新匹配外，把当前 `panel->options()` 的三个布尔值写回 `m_host->setPluginSetting(...)`。
- 连接面板 `closed(const QSize& size)`：若宽高大于 0，写入 `windowWidth` / `windowHeight`。
- 不保存查询文本和替换文本。

- [ ] **Step 3: 构建并手动验证联动**

```powershell
cmake --build build-fr --target leap leap_find_replace_plugin -j 8
```
手动检查：
- 面板打开时在主窗口编辑节点文字，约 150ms 后计数和结果列表更新，界面不卡死。
- 撤销/重做后结果同步更新。
- 在面板打开时新建或打开另一份文档，旧结果立即消失，随后显示新文档结果。
- 切换明暗主题后，面板文字、边框和背景跟随变化。
- 关闭并重新打开面板、重启 leap 后，复选框和窗口大小保持；查询文本与替换文本不恢复。
- 通过面板替换后宿主事件触发刷新，不出现递归或重复替换。

- [ ] **Step 4: 提交**

```powershell
git add -- plugins/find_replace/FindReplacePlugin.cpp
git commit -m "联动文档变化并保存查找选项" -- plugins/find_replace/FindReplacePlugin.cpp
```

---

### Task 6: 发布接入与文档

**Files:**
- Create: `plugins/find_replace/README.md`
- Modify: `build_release.bat`
- Modify: `README.md`
- Modify: `docs/PLUGINS.md`

**Interfaces:**
- Consumes: Task 3 的 `leap_find_replace_plugin` 目标与输出目录 `plugins/find_replace/`。
- Produces: 发布包 `plugins/find_replace/leap_find_replace_plugin.dll`；用户与开发者文档。

- [ ] **Step 1: 把插件加入发布脚本**

在 `build_release.bat` 的构建命令中把目标列表改为：

```bat
cmake --build "%BUILD_DIR%" --target leap leap_formula_renderer leap_find_replace_plugin -j %NUMBER_OF_PROCESSORS%
```

在 `mkdir "%PACKAGE_DIR%\plugins"` 及其说明文字之后增加：

```bat
if exist "%BUILD_DIR%\plugins\find_replace\leap_find_replace_plugin.dll" (
    mkdir "%PACKAGE_DIR%\plugins\find_replace"
    copy /y "%BUILD_DIR%\plugins\find_replace\leap_find_replace_plugin.dll" "%PACKAGE_DIR%\plugins\find_replace\" >nul
    if exist "%PROJECT_DIR%\plugins\find_replace\README.md" copy /y "%PROJECT_DIR%\plugins\find_replace\README.md" "%PACKAGE_DIR%\plugins\find_replace\" >nul
)
```

- [ ] **Step 2: 写插件说明并更新两份文档**

`plugins/find_replace/README.md` 写清：入口为侧边栏“查找”或 `Ctrl+F`；搜索范围与选项；点击结果会选中并滚动到节点而不是高亮节点内文字；匹配不跨文本块；替换保留富文本格式、整次替换一次撤销、会清空重做栈；不搜索图片/公式/连线标签；要求 API 5；独立构建命令和手动安装路径。

`README.md` 的插件功能列表增加一句：查找/替换插件支持 `Ctrl+F`、整份导图文本查找、保留格式替换与一次撤销，并链接到 `plugins/find_replace/README.md`。

`docs/PLUGINS.md` 在示例插件列表附近增加一小段：`plugins/find_replace/` 是使用 API 5 的 `LeapDocumentWriter`、`LeapNavigator` 与 `LeapEventSink` 的完整参考插件。

- [ ] **Step 3: 验证文档、构建与关键测试**

```powershell
Select-String -Path build_release.bat -Pattern 'leap_find_replace_plugin','plugins\\find_replace'
Select-String -Path README.md,docs/PLUGINS.md -Pattern 'find_replace|查找/替换|查找替换'
$env:Path = "C:\Qt\6.5.3\mingw_64\bin;C:\Qt\Tools\mingw1120_64\bin;$env:Path"
ctest --test-dir build-fr -R "mindmap_find_replace_engine_test|mindmap_document_replace_test|mindmap_plugin_api_test" --output-on-failure
```
Expected: 两处脚本匹配存在；文档包含插件说明；三个测试全部通过。

- [ ] **Step 4: 提交**

```powershell
git add -- plugins/find_replace/README.md build_release.bat README.md docs/PLUGINS.md
git commit -m "接入查找替换插件的发布与说明" -- plugins/find_replace/README.md build_release.bat README.md docs/PLUGINS.md
```

---

## 最终验收清单

- [ ] 引擎测试全部通过：`ctest --test-dir build-fr -R mindmap_find_replace_engine_test --output-on-failure`。
- [ ] 构建 `leap_find_replace_plugin`、`leap` 成功，插件出现在“帮助”和“设置→插件”。
- [ ] 完成 Task 3、Task 4、Task 5 的手动检查项。
- [ ] 发布脚本能把插件 dll 放入 `plugins/find_replace/`。
- [ ] 文档说明了入口、限制、编译与安装方式。
