# 查找结果按节点分组 Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** 把查找/替换面板的结果列表改成按节点分组的两级树，组标题显示节点路径和匹配数，组内显示带上下文和匹配词高亮的片段。

**Architecture:** `FindReplaceEngine` 在遍历节点时把节点路径写入 `FindMatch::nodePath`；`FindReplacePanel` 把结果列表从 `QListWidget` 换成 `QTreeWidget`，按 `FindMatch::nodeId` 分组，每组一个顶层项、每个匹配一个子项，片段截取和高亮由面板负责。匹配/替换规则和插件调用接口不变。

**Tech Stack:** C++17、Qt 6.5.3（Core / Gui / Widgets）、CMake、MinGW-w64 GCC 11.2.0、leap 插件 API 5。

**Spec:** `docs/superpowers/specs/2026-12-16-find-replace-grouped-results-design.md`

## Global Constraints

- 插件源码只 include `LeapPluginApi.h` 与 Qt 头文件，不 include leap 内部头文件。
- 查找规则、替换规则、撤销行为、快捷键、窗口布局、选项持久化和 500 条上限都不变。
- 匹配顺序不变；“上一处 / 下一处”仍按 `FindMatch` 的返回顺序走。
- 组标题匹配数只统计当前显示的匹配；总匹配数、超限提示由现有计数标签和状态栏负责。
- 组内不显示“第几处 / 共几处”之类的序号。
- 颜色只使用 `LeapHost` 的颜色令牌（未应用主题时退回面板自身调色板），不硬编码十六进制色值。
- 不提交与任务无关的既有改动；每次提交只包含本任务列出的文件。

## Review Focus

- 组内片段的匹配词高亮必须在 `html` 富文本与纯文本块中都正确显示，片段包含前后文并带省略号 → Task 2 `groupingAndSnippets`。
- 用户折叠某个分组后，普通刷新不能把折叠状态丢掉；导航到该组匹配时当前项必须可见 → Task 2 `collapseStateSurvivesRefreshAndNavigationExpands`。
- 超过 500 条时只显示前 500 个匹配，组标题计数也只统计显示的部分，状态栏仍给出完整总数 → Task 2 `groupedCapPreservesTotal`。
- 空文本块、长文本块和根节点不能导致片段越界或分组错乱 → Task 1 `nodePathPopulatedAndNormalized`、Task 2 `groupingAndSnippets`。
- 点击分组标题不能触发 `matchActivated`；只有片段项能触发 → Task 2 `groupHeaderClickDoesNotActivate`。

---

### Task 1: 在匹配结果中补节点路径

**Files:**
- Modify: `plugins/find_replace/FindReplaceEngine.h`
- Modify: `plugins/find_replace/FindReplaceEngine.cpp`
- Modify: `tests/FindReplaceEngineTest.cpp`

**Interfaces:**
- Consumes: 现有 `FindMatch`、`collectMatches`、`blockPlainText`。
- Produces:
  - `FindMatch` 新增字段：`QString nodePath;`。
  - `collectMatches` 增加 `QStringList path` 参数；`appendBlockMatches` 增加 `const QString& nodePath` 参数。

- [ ] **Step 1: 写节点路径测试**

在 `tests/FindReplaceEngineTest.cpp` 的匿名 namespace 中追加：

```cpp
int nodePathPopulatedAndNormalized() {
    QJsonObject child = makeNode(
        QStringLiteral("1.1"), QJsonArray{textBlock(QStringLiteral("子节点一"))});
    QJsonObject multiline = makeNode(
        QStringLiteral("1.2"), QJsonArray{textBlock(QStringLiteral("  第一行\n第二行  "))});
    QJsonObject longNode = makeNode(
        QStringLiteral("1.3"),
        QJsonArray{textBlock(QStringLiteral(
            "这是一个超过二十四个字符的非常非常非常非常非常非常长的节点文字"))});
    QJsonObject summary = makeNode(
        QStringLiteral("1.s1"), QJsonArray{textBlock(QStringLiteral("概要匹配"))});
    QJsonObject root = makeNode(
        QStringLiteral("1"), QJsonArray{textBlock(QStringLiteral("根节点"))},
        QJsonArray{child, multiline, longNode}, QJsonArray{summary});

    QVector<FindMatch> matches =
        FindReplaceEngine::findMatches(root, QStringLiteral("根节点"), FindOptions{});
    CHECK(matches.size() == 1);
    CHECK(matches.at(0).nodePath == QStringLiteral("根节点"));

    matches = FindReplaceEngine::findMatches(root, QStringLiteral("子节点一"), FindOptions{});
    CHECK(matches.size() == 1);
    CHECK(matches.at(0).nodePath == QStringLiteral("根节点 › 子节点一"));

    matches = FindReplaceEngine::findMatches(root, QStringLiteral("第二行"), FindOptions{});
    CHECK(matches.size() == 1);
    CHECK(matches.at(0).nodePath == QStringLiteral("根节点 › 第一行 第二行"));

    matches = FindReplaceEngine::findMatches(root, QStringLiteral("概要匹配"), FindOptions{});
    CHECK(matches.size() == 1);
    CHECK(matches.at(0).nodePath == QStringLiteral("根节点 › 概要匹配"));

    matches = FindReplaceEngine::findMatches(root, QStringLiteral("非常"), FindOptions{});
    CHECK(!matches.isEmpty());
    const QStringList parts = matches.at(0).nodePath.split(QStringLiteral(" › "));
    CHECK(parts.size() == 2);
    CHECK(parts.at(1).size() == 24);
    CHECK(parts.at(1).endsWith(QStringLiteral("…")));

    QJsonObject leaf = makeNode(
        QStringLiteral("1.1.1"), QJsonArray{textBlock(QStringLiteral("叶子匹配"))});
    QJsonObject emptyParent = makeNode(
        QStringLiteral("1.1"), QJsonArray{}, QJsonArray{leaf});
    QJsonObject rootWithEmpty = makeNode(
        QStringLiteral("1"), QJsonArray{textBlock(QStringLiteral("根节点"))},
        QJsonArray{emptyParent});
    matches = FindReplaceEngine::findMatches(rootWithEmpty, QStringLiteral("叶子匹配"),
                                             FindOptions{});
    CHECK(matches.size() == 1);
    CHECK(matches.at(0).nodePath
          == QStringLiteral("根节点 › （空节点） › 叶子匹配"));
    return 0;
}
```

在 `main` 中追加调用（放在现有检查之后），并确认文件已包含 `<QStringList>`：

```cpp
    if (nodePathPopulatedAndNormalized() != 0) return 1;
```

- [ ] **Step 2: 运行测试，确认因缺少 nodePath 而失败**

```powershell
$env:Path = "C:\Qt\6.5.3\mingw_64\bin;C:\Qt\Tools\mingw1120_64\bin;$env:Path"
cmake --build build-fr --target mindmap_find_replace_engine_test -j 8
ctest --test-dir build-fr -R mindmap_find_replace_engine_test --output-on-failure
```
Expected: 编译失败，因为 `FindMatch` 没有 `nodePath` 成员。

- [ ] **Step 3: 实现路径字段与遍历填充**

`FindReplaceEngine.h` 的 `FindMatch` 追加 `QString nodePath;`。

`FindReplaceEngine.cpp` 中：

- 新增辅助函数 `QString nodePathSegment(const QJsonObject& node)`：
  - 优先取 `node.value("text")`；为空时把该节点所有 `type == "text"` 块的 `blockPlainText()` 用空格连接。
  - 用 `QString::simplified()` 归一化（合并空白、去首尾）。
  - 归一化结果为空则返回 `（空节点）`；长度超过 24 个 UTF-16 字符时取前 23 个字符加 `…`。
- `appendBlockMatches` 增加 `const QString& nodePath` 参数，把每个结果的 `nodePath` 填成该值。
- `collectMatches(const QJsonObject& node, const QString& nodeId, QStringList path, ...)`：进入节点时执行 `path.append(nodePathSegment(node))`；当前节点的匹配使用 `path.join(QStringLiteral(" › "))`；递归 children 和 summaries 时传入更新后的 `path`（按值传，子节点自动互不影响）。
- `findMatches` 顶层调用传入空的 `QStringList()`。

- [ ] **Step 4: 运行测试并确认通过**

```powershell
$env:Path = "C:\Qt\6.5.3\mingw_64\bin;C:\Qt\Tools\mingw1120_64\bin;$env:Path"
cmake --build build-fr --target mindmap_find_replace_engine_test -j 8
ctest --test-dir build-fr -R mindmap_find_replace_engine_test --output-on-failure
```
Expected: `100% tests passed`，输出 `FindReplaceEngineTest passed`。

- [ ] **Step 5: 提交**

```powershell
git add -- plugins/find_replace/FindReplaceEngine.h plugins/find_replace/FindReplaceEngine.cpp tests/FindReplaceEngineTest.cpp
git commit -m "在查找结果中记录节点路径"
```

---

### Task 2: 面板改为按节点分组的树形结果列表

**Files:**
- Modify: `plugins/find_replace/FindReplacePanel.h`
- Modify: `plugins/find_replace/FindReplacePanel.cpp`
- Modify: `tests/FindReplacePanelTest.cpp`
- Modify: `plugins/find_replace/README.md`

**Interfaces:**
- Consumes: Task 1 的 `FindMatch::nodePath`；现有 `FindReplacePanel` 的公共接口（`setMatches`、`setStatus`、`query`、`options`、`applyHostColors`、`focusQuery` 等保持不变）。
- Produces: 面板内部换成 `QTreeWidget`；公共方法签名不变，`FindReplacePlugin` 不需要修改。

- [ ] **Step 1: 更新面板测试**

把 `tests/FindReplacePanelTest.cpp` 替换为：

```cpp
#include "../plugins/find_replace/FindReplacePanel.h"

#include <QApplication>
#include <QDebug>
#include <QLabel>
#include <QString>
#include <QTreeWidget>
#include <QTreeWidgetItem>

#define CHECK(condition) do { \
    if (!(condition)) { \
        qCritical() << "Failed at" << __LINE__ << #condition; \
        return 1; \
    } \
} while (false)

namespace {

FindMatch makeMatch(const QString& nodeId, const QString& nodePath,
                    const QString& preview, int start, int length) {
    FindMatch match;
    match.nodeId = nodeId;
    match.nodePath = nodePath;
    match.blockIndex = 0;
    match.start = start;
    match.length = length;
    match.preview = preview;
    match.matchedText = preview.mid(start, length);
    return match;
}

QTreeWidget* treeOf(FindReplacePanel& panel) {
    return panel.findChild<QTreeWidget*>();
}

QString labelText(QTreeWidget* tree, QTreeWidgetItem* item) {
    auto* label = qobject_cast<QLabel*>(tree->itemWidget(item, 0));
    return label ? label->text() : QString();
}

int groupingAndSnippets() {
    FindReplacePanel panel;
    const QString longText = QStringLiteral("前面") + QString(30, QLatin1Char('x'))
        + QStringLiteral("匹配词") + QString(30, QLatin1Char('y')) + QStringLiteral("后面");
    QVector<FindMatch> matches;
    matches.append(makeMatch(QStringLiteral("1"), QStringLiteral("根节点"),
                             QStringLiteral("根节点匹配"), 0, 3));
    matches.append(makeMatch(QStringLiteral("1.1"), QStringLiteral("根节点 › 子节点"),
                             QStringLiteral("这里有匹配词和匹配词"), 3, 3));
    matches.append(makeMatch(QStringLiteral("1.1"), QStringLiteral("根节点 › 子节点"),
                             QStringLiteral("这里有匹配词和匹配词"), 8, 3));
    matches.append(makeMatch(QStringLiteral("1.2"), QStringLiteral("根节点 › 长文本"),
                             longText, 32, 3));
    matches.append(makeMatch(QStringLiteral("1.3"), QStringLiteral("根节点 › （空节点）"),
                             QString(), 0, 0));

    panel.setMatches(matches, 1);
    QTreeWidget* tree = treeOf(panel);
    CHECK(tree != nullptr);
    CHECK(tree->topLevelItemCount() == 4);
    CHECK(tree->topLevelItem(0)->text(0).contains(QStringLiteral("根节点")));
    CHECK(tree->topLevelItem(0)->text(0).contains(QStringLiteral("1 处")));
    CHECK(tree->topLevelItem(0)->childCount() == 1);
    CHECK(tree->topLevelItem(1)->text(0).contains(QStringLiteral("根节点 › 子节点")));
    CHECK(tree->topLevelItem(1)->text(0).contains(QStringLiteral("2 处")));
    CHECK(tree->topLevelItem(1)->childCount() == 2);
    CHECK(tree->topLevelItem(2)->childCount() == 1);
    CHECK(tree->topLevelItem(3)->childCount() == 1);

    const QString hit = labelText(tree, tree->topLevelItem(1)->child(0));
    CHECK(hit.contains(QStringLiteral("匹配词")));
    CHECK(hit.contains(QStringLiteral("font-weight")));

    const QString longSnippet = labelText(tree, tree->topLevelItem(2)->child(0));
    CHECK(longSnippet.contains(QStringLiteral("匹配词")));
    CHECK(longSnippet.contains(QStringLiteral("…")));

    const QString emptySnippet = labelText(tree, tree->topLevelItem(3)->child(0));
    CHECK(emptySnippet.contains(QStringLiteral("空文本")));

    CHECK(tree->currentItem() == tree->topLevelItem(1)->child(0));
    return 0;
}

int groupHeaderClickDoesNotActivate() {
    FindReplacePanel panel;
    QVector<FindMatch> matches;
    matches.append(makeMatch(QStringLiteral("1"), QStringLiteral("根"),
                             QStringLiteral("aaa"), 0, 1));
    panel.setMatches(matches, 0);
    QTreeWidget* tree = treeOf(panel);
    CHECK(tree != nullptr);

    int activated = -1;
    QObject::connect(&panel, &FindReplacePanel::matchActivated, &panel,
                     [&activated](int index) { activated = index; });
    QTreeWidgetItem* group = tree->topLevelItem(0);
    CHECK(group != nullptr);
    QTreeWidgetItem* child = group->child(0);
    CHECK(child != nullptr);

    tree->itemClicked(child, 0);
    CHECK(activated == 0);
    activated = -1;
    tree->itemClicked(group, 0);
    CHECK(activated == -1);
    return 0;
}

int collapseStateSurvivesRefreshAndNavigationExpands() {
    FindReplacePanel panel;
    QVector<FindMatch> matches;
    for (int i = 0; i < 3; ++i) {
        matches.append(makeMatch(QStringLiteral("1.%1").arg(i + 1),
                                 QStringLiteral("根 › 节点%1").arg(i + 1),
                                 QStringLiteral("匹配"), 0, 2));
    }
    panel.setMatches(matches, 0);
    QTreeWidget* tree = treeOf(panel);
    CHECK(tree != nullptr);

    tree->topLevelItem(1)->setExpanded(false);
    panel.setMatches(matches, 0);
    CHECK(!tree->topLevelItem(1)->isExpanded());

    panel.setMatches(matches, 1);
    CHECK(tree->topLevelItem(1)->isExpanded());
    CHECK(tree->currentItem() == tree->topLevelItem(1)->child(0));

    panel.setMatches(matches, 0);
    CHECK(tree->topLevelItem(1)->isExpanded());
    return 0;
}

int groupedCapPreservesTotal() {
    FindReplacePanel panel;
    QVector<FindMatch> matches;
    for (int i = 0; i < 600; ++i) {
        matches.append(makeMatch(QStringLiteral("1.%1").arg(i + 1),
                                 QStringLiteral("根 › 节点%1").arg(i + 1),
                                 QStringLiteral("item %1").arg(i), 0, 1));
    }
    panel.setMatches(matches, 0);
    QTreeWidget* tree = treeOf(panel);
    CHECK(tree != nullptr);
    int shown = 0;
    for (int i = 0; i < tree->topLevelItemCount(); ++i) {
        shown += tree->topLevelItem(i)->childCount();
    }
    CHECK(shown == 500);

    bool showsTotal = false;
    for (QLabel* label : panel.findChildren<QLabel*>()) {
        if (label->text().contains(QStringLiteral("600"))
            && label->text().contains(QStringLiteral("500"))) {
            showsTotal = true;
        }
    }
    CHECK(showsTotal);
    return 0;
}

} // namespace

int main(int argc, char** argv) {
    QApplication app(argc, argv);
    if (groupingAndSnippets() != 0) return 1;
    if (groupHeaderClickDoesNotActivate() != 0) return 1;
    if (collapseStateSurvivesRefreshAndNavigationExpands() != 0) return 1;
    if (groupedCapPreservesTotal() != 0) return 1;
    qInfo() << "FindReplacePanelTest passed";
    return 0;
}
```

- [ ] **Step 2: 运行测试，确认因面板仍是 QListWidget 而失败**

```powershell
$env:Path = "C:\Qt\6.5.3\mingw_64\bin;C:\Qt\Tools\mingw1120_64\bin;$env:Path"
cmake --build build-fr --target mindmap_find_replace_panel_test -j 8
ctest --test-dir build-fr -R mindmap_find_replace_panel_test --output-on-failure
```
Expected: 测试失败，因为面板里找不到 `QTreeWidget`。

- [ ] **Step 3: 实现树形分组结果**

`FindReplacePanel.h`：
- 把 `class QListWidget;` 和 `QListWidget* m_results` 换成 `class QTreeWidget;` 和 `QTreeWidget* m_results`。
- 增加 `#include <QSet>`、`QVector<FindMatch> m_lastMatches`、`int m_lastIndex = -1`、`QSet<QString> m_collapsedNodeIds`、`bool m_rebuilding = false`，以及私有方法 `void renderMatches();`、`QString snippetHtml(const FindMatch& match) const;`。

`FindReplacePanel.cpp`：
- 构造时创建 `QTreeWidget`：`setHeaderHidden(true)`、`setRootIsDecorated(true)`、`setSelectionMode(QAbstractItemView::SingleSelection)`；用匿名 namespace 常量定义 `kMatchIndexRole = Qt::UserRole`、`kNodeIdRole = Qt::UserRole + 1`。
- `itemClicked` 连接：从 `item->data(0, kMatchIndexRole)` 取匹配下标，`isValid()` 才发出 `matchActivated`；分组项不设置该角色，因此点击分组不触发。
- `itemExpanded` / `itemCollapsed` 连接：非重建期间根据 `kNodeIdRole` 把 nodeId 加入或移出 `m_collapsedNodeIds`。
- `setMatches`：保存 `m_lastMatches = matches`、`m_lastIndex = currentIndex`，调用 `renderMatches()`。
- `renderMatches()`：
  - 用 `QSignalBlocker` 包住树，`m_rebuilding = true`，清空树。
  - `displayed = qMin(matches.size(), 500)`；按 `nodeId` 分组，保持分组第一次出现的顺序；组标题文本为 `nodePath + "（N 处）"`（`nodePath` 为空时退回 `nodeId`），N 为该组显示的匹配数，组项设置 `kNodeIdRole`。
  - 每个子项设置 `kMatchIndexRole` 为该匹配在原始列表中的下标；用 `QLabel` 显示 `snippetHtml()`，`setTextFormat(Qt::RichText)`、`setWordWrap(false)`、`setTextInteractionFlags(Qt::NoTextInteraction)`、`setAttribute(Qt::WA_TransparentForMouseEvents)`，通过 `setItemWidget(child, 0, label)` 挂上。
  - 当前匹配 `currentIndex` 在 `[0, displayed)` 时：其所在分组的 nodeId 从 `m_collapsedNodeIds` 移除，并展开该组；`setCurrentItem` 到对应子项并 `scrollToItem`。
  - 其余分组：nodeId 在 `m_collapsedNodeIds` 中则折叠，否则展开。
  - `m_rebuilding = false`。
  - 计数标签和 500 条提示保持原逻辑：`currentIndex` 无效显示 `0 / total`，否则 `currentIndex+1 / total`；`total > 500` 时状态栏显示 `仅显示前 500 条，共 N 条`。
- `snippetHtml`：
  - 空 `preview` 返回 `（空文本）`。
  - 取 `match.start` 前后各 20 个 UTF-16 字符为窗口（不越界）；把前文、匹配文字、后文分别转义；把连续空白换成单个空格（不要先对整个 preview 做 `simplified()`，否则偏移会错位）。
  - 窗口左侧被截断时前文前加 `…`，右侧被截断时后文后加 `…`；匹配文字长度大于 0 时包进 `<span style="color: %1; font-weight: 600;">…</span>`，颜色用 `m_hasHostColors ? m_accentColor.name() : palette().text().color().name()`。
- `applyHostColors`：样式表选择器把 `QListWidget` 换成 `QTreeWidget`；样式表设置完后，若 `!m_lastMatches.isEmpty()` 调用 `renderMatches()` 重新生成片段颜色。
- 不修改 `FindReplacePlugin.cpp`。

- [ ] **Step 4: 更新插件说明**

`plugins/find_replace/README.md` 的“使用”部分，把结果相关描述改为：结果按节点分组显示节点路径和匹配数，组内显示带上下文的片段并高亮匹配词，分组可折叠；点击片段会选中并滚动到对应节点。其余限制不变。

- [ ] **Step 5: 构建并运行全部相关测试**

```powershell
$env:Path = "C:\Qt\6.5.3\mingw_64\bin;C:\Qt\Tools\mingw1120_64\bin;$env:Path"
cmake --build build-fr --target leap_find_replace_plugin mindmap_find_replace_engine_test mindmap_find_replace_panel_test -j 8
ctest --test-dir build-fr -R "mindmap_find_replace" --output-on-failure
```
Expected: 两个测试都通过，`100% tests passed`。

- [ ] **Step 6: 手动冒烟验证**

启动 `build-fr/leap.exe` 打开一份带多节点和概要节点的文档，确认：
- 查找有多个匹配的文本，结果按节点分组，组标题显示路径与匹配数。
- 组内片段有前后省略号和匹配词高亮，悬停有完整文本块提示。
- 折叠一个分组后再刷新，折叠状态保持；用“下一处”走到该分组时自动展开。
- 点击分组标题不改变画布选中节点，点击片段会选中并滚动到对应节点。
- 超过 500 条时仍显示“仅显示前 500 条，共 N 条”。

- [ ] **Step 7: 提交**

```powershell
git add -- plugins/find_replace/FindReplacePanel.h plugins/find_replace/FindReplacePanel.cpp tests/FindReplacePanelTest.cpp plugins/find_replace/README.md
git commit -m "按节点分组展示查找结果"
```

---

## 最终验收清单

- [ ] `ctest --test-dir build-fr -R "mindmap_find_replace" --output-on-failure` 全部通过。
- [ ] `leap_find_replace_plugin` 构建成功，真实 leap 中完成 Task 2 的手动冒烟检查。
- [ ] 提交只包含本计划相关改动。
