# 文字格式悬浮工具栏插件 Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** 新增 API 6 可选接口，让插件能在悬浮编辑工具栏加入字号和文字颜色按钮，并让一个新插件启用后提供 `A+`、`A-` 和文字颜色选择。

**Architecture:** `LeapPluginApi.h` 增加独立可选接口 `LeapTextFormatHost`；宿主侧的 `MindMapTextFormat` 复用现有 `FormatTextCommand` 实现格式修改，`LeapHostBridge` 实现接口，`FloatingEditToolbar` 接纳插件按钮；`plugins/text_format/` 是只做接线和弹窗的薄插件。

**Tech Stack:** C++17、Qt 6.5.3（Core / Gui / Widgets）、CMake、MinGW-w64 GCC 11.2.0、leap 插件 API 6。

**Spec:** `docs/superpowers/specs/2026-12-19-text-format-toolbar-plugin-design.md`

## Global Constraints

- **不要执行任何 `git commit`**：用户明确说过本次改动由他在对话结束时统一提交。也不要回退、stash 或整理工作区里已有的未提交改动。
- 只修改本计划列出的文件；工作区里 `MainWindow.cpp`、`FloatingEditToolbar.cpp` 等已有大量未提交改动，编辑时保留它们的现状，只追加本功能需要的行。
- 插件源码只 include `LeapPluginApi.h` 与 Qt 头文件，不 include leap 内部头文件。
- 新能力只放独立可选接口，不改 `LeapHost`、`LeapPlugin` 或任何已有接口的签名；`LEAP_PLUGIN_API_VERSION` 升为 6，宿主仍接受 API 2~6。
- 字号增量 1pt，结果限制在 **[6, 96]**；颜色无效或没有编辑中的文本时修改返回 `false` 且文档不动。
- 有选区时只改选区字符格式；无选区时只改后续输入格式；有选区时旧新 HTML 不同才推入一条 `FormatTextCommand`。
- 按钮顺序固定为 `A+`、`A-`、文字颜色主按钮、颜色下拉箭头，全部位于「完成」按钮之前。
- 颜色按钮的主按钮应用上次选中的颜色，下拉箭头只负责弹 `QColorDialog` 选色，不立即套用；初始颜色为 `LeapHost::textColor()`。
- 新按钮不添加侧边栏入口，也不触发「此插件没有界面入口」的提示。
- 工具链固定为 `C:\Qt\6.5.3\mingw_64` 和 `C:\Qt\Tools\mingw1120_64`。

## Review Focus

- 没有编辑中的文本时调用字号/颜色修改：返回 `false`，文档与撤销栈不变，不能崩溃 → Task 1 `noEditingTextReturnsFalse`。
- 有选区时只改选区内的文字，选区外字符的格式必须保持原样 → Task 1 `fontSizeAndColorOnlyAffectSelection`。
- 字号加减跨过 6 / 96 边界时应停在边界上 → Task 1 `fontSizeIsClamped`。
- 格式修改后撤销再重做，文字内容与格式都应恢复/重现 → Task 1 `formatChangesAreUndoable`。
- 无选区时改动只影响后续输入，不改已有字符的格式 → Task 1 `noSelectionChangesTypingFormatOnly`。
- 工具栏按钮必须插在「完成」之前，箭头按钮为窄下拉样式，颜色条设置/清除有效；没有悬浮工具栏时登记返回 `nullptr` 而不是崩溃 → Task 2 `toolbarButtonsAreInsertedBeforeDone`、`buttonColorStripCanBeSetAndCleared`、`noToolbarReturnsNull`。
- 点击登记返回的 `QAction` 必须真的触发（按钮和动作已连接）→ Task 2 `toolbarButtonTriggersAction`。
- 用插件登记了工具栏按钮但不加侧边栏按钮时，插件分组不能出现「此插件没有界面入口」→ 手动冒烟验证。

---

### Task 1: API 6 格式接口与宿主格式操作

**Files:**
- Modify: `LeapPluginApi.h`
- Create: `MindMapTextFormat.h`
- Create: `MindMapTextFormat.cpp`
- Modify: `LeapHostBridge.h`
- Modify: `LeapHostBridge.cpp`
- Modify: `CMakeLists.txt`
- Create: `tests/MindMapTextFormatTest.cpp`

**Interfaces:**
- Consumes: `MindMapNode::findEditingNode(QGraphicsScene*)`、`MindMapNode::editingTextBlock()`、`MindMapNode::blockIndex(MindMapBlock*)`、`TextBlock` / `MindMapTextItem`、`FormatTextCommand`、`QUndoStack`。
- Produces:
  - `LEAP_TEXT_FORMAT_HOST_IID`、`struct LeapTextFormatButtonSpec { QString text; QString tooltip; bool dropdown = false; }`、`class LeapTextFormatHost`（四个纯虚函数见下）、`LEAP_PLUGIN_API_VERSION 6`、`Q_DECLARE_INTERFACE(LeapTextFormatHost, LEAP_TEXT_FORMAT_HOST_IID)`。
  - `namespace MindMapTextFormat { bool adjustFontPointSize(QGraphicsScene* scene, QUndoStack* undoStack, qreal delta); bool setTextColor(QGraphicsScene* scene, QUndoStack* undoStack, const QColor& color); }`，声明在 `MindMapTextFormat.h`。
  - `LeapHostBridge` 继承 `LeapTextFormatHost`，实现 `adjustEditingFontPointSize` / `setEditingTextColor`。

- [ ] **Step 1: 写宿主格式接口测试**

新建 `tests/MindMapTextFormatTest.cpp`，沿用 `tests/MindMapPluginApiTest.cpp` 的风格（`QApplication` + `QGraphicsScene` + `std::unique_ptr<MindMapNode>` + 宏 `CHECK`），先加入以下测试函数和 `main`：

```cpp
#include "../LeapHostBridge.h"
#include "../MindMapBlock.h"
#include "../MindMapNode.h"

#include <QApplication>
#include <QColor>
#include <QDebug>
#include <QFont>
#include <QGraphicsScene>
#include <QTextBlock>
#include <QTextCursor>
#include <QTextDocument>
#include <QUndoStack>

#include <memory>

#define CHECK(condition) do { \
    if (!(condition)) { \
        qCritical() << "Failed at" << __LINE__ << #condition; \
        return 1; \
    } \
} while (false)

namespace {

struct EditingFixture {
    QGraphicsScene scene;
    std::unique_ptr<MindMapNode> root{new MindMapNode(QStringLiteral("hello"))};
    QUndoStack undo;
    MindMapNode* node = nullptr;
    MindMapTextItem* item = nullptr;

    EditingFixture() {
        scene.setSceneRect(-2000, -2000, 4000, 4000);
        scene.addItem(root.get());
        root->startEdit();
        node = root.get();
        item = node->editingTextBlock()->textItem();
        item->document()->setDefaultFont(QFont(QStringLiteral("Sans Serif"), 16));
    }

    void select(int from, int to) {
        QTextCursor cursor = item->textCursor();
        cursor.setPosition(from);
        cursor.setPosition(to, QTextCursor::KeepAnchor);
        item->setTextCursor(cursor);
    }

    void caret(int position) {
        QTextCursor cursor = item->textCursor();
        cursor.setPosition(position);
        item->setTextCursor(cursor);
    }
};

// 读取指定字符位置所在 fragment 的显式字符格式；未设置字号的字符没有
// FontPointSize 属性，不能拿 charFormat().fontPointSize() 直接和 16 比。
QTextCharFormat formatAt(QTextDocument* document, int position) {
    for (QTextBlock block = document->begin(); block.isValid(); block = block.next()) {
        for (QTextBlock::iterator it = block.begin(); it != block.end(); ++it) {
            const QTextFragment fragment = it.fragment();
            if (!fragment.isValid()) continue;
            const int start = fragment.position();
            if (position >= start && position < start + fragment.length()) {
                return fragment.charFormat();
            }
        }
    }
    return QTextCharFormat();
}

int noEditingTextReturnsFalse() {
    EditingFixture f;
    f.node->finishEdit();
    const QString textBefore = f.item->toPlainText();
    LeapHostBridge bridge(nullptr, nullptr, nullptr, &f.scene, &f.undo, nullptr, nullptr);
    LeapTextFormatHost* format = &bridge;
    CHECK(!format->adjustEditingFontPointSize(1));
    CHECK(!format->setEditingTextColor(QColor(Qt::red)));
    CHECK(!f.undo.canUndo());
    CHECK(f.item->toPlainText() == textBefore);
    return 0;
}

int fontSizeAndColorOnlyAffectSelection() {
    EditingFixture f;
    f.select(0, 2);
    LeapHostBridge bridge(nullptr, nullptr, nullptr, &f.scene, &f.undo, nullptr, nullptr);
    LeapTextFormatHost* format = &bridge;

    CHECK(format->adjustEditingFontPointSize(1));
    CHECK(formatAt(f.item->document(), 0).fontPointSize() == 17);
    CHECK(formatAt(f.item->document(), 1).fontPointSize() == 17);
    CHECK(formatAt(f.item->document(), 2).fontPointSize() != 17);

    f.select(0, 2);
    CHECK(format->setEditingTextColor(QColor(Qt::red)));
    CHECK(formatAt(f.item->document(), 0).foreground().color() == QColor(Qt::red));
    CHECK(formatAt(f.item->document(), 1).foreground().color() == QColor(Qt::red));
    CHECK(formatAt(f.item->document(), 2).foreground().color() != QColor(Qt::red));
    return 0;
}

int fontSizeIsClamped() {
    EditingFixture f;
    f.select(0, 5);
    LeapHostBridge bridge(nullptr, nullptr, nullptr, &f.scene, &f.undo, nullptr, nullptr);
    LeapTextFormatHost* format = &bridge;
    CHECK(format->adjustEditingFontPointSize(1000));
    CHECK(formatAt(f.item->document(), 0).fontPointSize() == 96);
    CHECK(format->adjustEditingFontPointSize(-1000));
    CHECK(formatAt(f.item->document(), 0).fontPointSize() == 6);
    return 0;
}

int formatChangesAreUndoable() {
    EditingFixture f;
    f.select(0, 2);
    LeapHostBridge bridge(nullptr, nullptr, nullptr, &f.scene, &f.undo, nullptr, nullptr);
    LeapTextFormatHost* format = &bridge;
    CHECK(format->adjustEditingFontPointSize(1));
    CHECK(format->setEditingTextColor(QColor(Qt::red)));
    CHECK(f.undo.count() == 2);
    CHECK(formatAt(f.item->document(), 0).foreground().color() == QColor(Qt::red));

    f.undo.undo();
    CHECK(formatAt(f.item->document(), 0).foreground().color() != QColor(Qt::red));
    CHECK(formatAt(f.item->document(), 0).fontPointSize() == 17);
    f.undo.undo();
    CHECK(formatAt(f.item->document(), 0).fontPointSize() != 17);
    f.undo.redo();
    CHECK(formatAt(f.item->document(), 0).fontPointSize() == 17);
    return 0;
}

int noSelectionChangesTypingFormatOnly() {
    EditingFixture f;
    f.caret(0);
    LeapHostBridge bridge(nullptr, nullptr, nullptr, &f.scene, &f.undo, nullptr, nullptr);
    LeapTextFormatHost* format = &bridge;
    CHECK(format->adjustEditingFontPointSize(1));
    CHECK(f.undo.count() == 0);
    CHECK(f.item->textCursor().charFormat().fontPointSize() == 17);
    CHECK(formatAt(f.item->document(), 0).fontPointSize() != 17);
    return 0;
}

int invalidColorIsRejected() {
    EditingFixture f;
    f.select(0, 2);
    LeapHostBridge bridge(nullptr, nullptr, nullptr, &f.scene, &f.undo, nullptr, nullptr);
    LeapTextFormatHost* format = &bridge;
    CHECK(!format->setEditingTextColor(QColor()));
    CHECK(!f.undo.canUndo());
    return 0;
}

} // namespace

int main(int argc, char** argv) {
    QApplication app(argc, argv);
    if (noEditingTextReturnsFalse() != 0) return 1;
    if (fontSizeAndColorOnlyAffectSelection() != 0) return 1;
    if (fontSizeIsClamped() != 0) return 1;
    if (formatChangesAreUndoable() != 0) return 1;
    if (noSelectionChangesTypingFormatOnly() != 0) return 1;
    if (invalidColorIsRejected() != 0) return 1;
    qInfo() << "MindMapTextFormatTest passed";
    return 0;
}
```

说明：`formatAt` 返回 fragment 的显式格式；没有显式字号属性时 `fontPointSize()` 为 0，所以断言只有“等于新字号”和“不等于新字号”两种，不和继承字号 16 直接比较。

- [ ] **Step 2: 注册测试目标并确认先失败**

在 `CMakeLists.txt` 的 `if(BUILD_TESTING)` 末尾（`mindmap_find_replace_panel_test` 之后）加入：

```cmake
    # API 6：编辑态文字格式（LeapTextFormatHost）。
    add_executable(mindmap_text_format_test
        tests/MindMapTextFormatTest.cpp ${LEAP_CACHE_TEST_SOURCES})
    target_include_directories(mindmap_text_format_test PRIVATE
        "${CMAKE_SOURCE_DIR}" "${CMAKE_SOURCE_DIR}/libs" "${LEAP_GENERATED_DIR}")
    target_link_libraries(mindmap_text_format_test PRIVATE ${LEAP_MAIN_TEST_LINK_LIBS})
    if(WIN32)
        target_link_libraries(mindmap_text_format_test PRIVATE dwmapi bcrypt)
    endif()
    add_test(NAME mindmap_text_format_test COMMAND mindmap_text_format_test)
    set_tests_properties(mindmap_text_format_test PROPERTIES
        ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
```

运行：

```powershell
$env:Path = "C:\Qt\6.5.3\mingw_64\bin;C:\Qt\Tools\mingw1120_64\bin;$env:Path"
cmake --build build-fr --target mindmap_text_format_test -j 8
```
Expected: 编译失败，`LeapTextFormatHost` 未定义，`LeapHostBridge` 没有 `adjustEditingFontPointSize`。

- [ ] **Step 3: 在 API 头文件增加 API 6 接口**

在 `LeapPluginApi.h` 的 `LEAP_COMMAND_HOST_IID` 后追加：

```cpp
// 编辑态文字格式（API 6）：修改当前编辑文本块的字号/颜色，并向悬浮编辑工具栏登记按钮。
#define LEAP_TEXT_FORMAT_HOST_IID "com.xi2mu2.leap.textformathost/1.0"

struct LeapTextFormatButtonSpec {
    QString text;          // 按钮文字；dropdown 为 true 时留空
    QString tooltip;       // 悬停提示，也用作可访问名称
    bool dropdown = false; // true 时渲染为窄的向下箭头按钮
};

// 主机只在节点编辑时显示悬浮编辑工具栏；插件用本接口登记按钮并修改编辑中的文字。
// 修改入口作用于当前选区；没有选区时作用于光标后续输入。有选区时走宿主撤销栈。
class LeapTextFormatHost {
public:
    virtual ~LeapTextFormatHost() = default;

    // 调整当前编辑文本选区或后续输入的字号，delta 为增量（pt）。
    // 结果限制在 [6, 96]。没有编辑中的文本时返回 false，文档不动。
    virtual bool adjustEditingFontPointSize(qreal delta) = 0;

    // 设置当前编辑文本选区或后续输入的文字颜色。
    // 颜色无效或没有编辑中的文本时返回 false，文档不动。
    virtual bool setEditingTextColor(const QColor& color) = 0;

    // 在悬浮编辑工具栏里追加一个按钮（位于现有按钮之后、「完成」之前）。
    // 返回的 QAction 归宿主所有，插件只 connect；返回 nullptr 表示登记失败。
    virtual QAction* addTextFormatToolbarButton(const LeapTextFormatButtonSpec& spec) = 0;

    // 设置登记按钮底部的颜色条（颜色按钮显示当前颜色）；颜色无效时清除。
    // action 不是本接口登记的则忽略。
    virtual void setTextFormatToolbarButtonColor(QAction* action, const QColor& color) = 0;
};
```

把 `#define LEAP_PLUGIN_API_VERSION 5` 改为 `6`，并在版本注释里追加：

```cpp
// 6：新增 LeapTextFormatHost（编辑态字号/颜色与悬浮工具栏按钮）。宿主接受 2~6。
```

在文件末尾 `Q_DECLARE_INTERFACE` 列表追加：

```cpp
Q_DECLARE_INTERFACE(LeapTextFormatHost, LEAP_TEXT_FORMAT_HOST_IID)
```

- [ ] **Step 4: 实现 `MindMapTextFormat`**

`MindMapTextFormat.h`：

```cpp
#pragma once

#include <QColor>
#include <QtGlobal>

class QGraphicsScene;
class QUndoStack;

namespace MindMapTextFormat {

// 调整当前编辑文本的字号；成功（有编辑文本且文档确实变化）返回 true。
bool adjustFontPointSize(QGraphicsScene* scene, QUndoStack* undoStack, qreal delta);

// 设置当前编辑文本的文字颜色；参数无效或没有编辑文本时返回 false。
bool setTextColor(QGraphicsScene* scene, QUndoStack* undoStack, const QColor& color);

} // namespace MindMapTextFormat
```

`MindMapTextFormat.cpp` 实现要点（两个函数共用同样的收尾逻辑）：

- `MindMapNode* node = MindMapNode::findEditingNode(scene);` 为空或没有 `editingTextBlock()` 或 `textItem()` 时返回 `false`。
- 取 `QTextCursor cursor = item->textCursor();`、`int blockIndex = node->blockIndex(node->editingTextBlock());`、`QString oldHtml = item->toHtml();`、`int cursorPos = cursor.position();`。
- 字号：`base = cursor.charFormat().hasProperty(QTextFormat::FontPointSize) ? cursor.charFormat().fontPointSize() : item->document()->defaultFont().pointSizeF();`，若 `base <= 0` 再退回 `item->font().pointSizeF()`；`newSize = qBound(6.0, base + delta, 96.0)`；若 `newSize == base` 直接返回 `false`。`QTextCharFormat fmt; fmt.setFontPointSize(newSize);`。
- 颜色：`if (!color.isValid()) return false;`；`QTextCharFormat fmt; fmt.setForeground(color);`。
- 应用：没有选区时调用 `item->mergeCurrentCharFormat(fmt)`；有选区时 `cursor.mergeCharFormat(fmt); item->setTextCursor(cursor);`。
- 收尾：`QString newHtml = item->toHtml();`，`if (oldHtml != newHtml && undoStack && blockIndex >= 0) undoStack->push(new FormatTextCommand(node, blockIndex, oldHtml, newHtml, cursorPos, scene));`，最后 `item->setFocus(); return oldHtml != newHtml;`。

把这两个新文件加入 `CMakeLists.txt` 的 `leap` 源列表（紧跟 `MindMapNode.h` 之后）：

```cmake
    MindMapTextFormat.cpp
    MindMapTextFormat.h
```

- [ ] **Step 5: 让桥接层实现格式接口**

`LeapHostBridge.h`：
- `#include "LeapPluginApi.h"` 后不需要新 include（`QColor` 已在 API 头里）。
- 继承列表追加 `public LeapTextFormatHost`。
- 在 `LeapCommandHost` 方法组后追加：

```cpp
    // ---- LeapTextFormatHost 实现 ----
    bool adjustEditingFontPointSize(qreal delta) override;
    bool setEditingTextColor(const QColor& color) override;
    QAction* addTextFormatToolbarButton(const LeapTextFormatButtonSpec& spec) override;
    void setTextFormatToolbarButtonColor(QAction* action, const QColor& color) override;
```

- `LeapHostBridge.cpp` include `MindMapTextFormat.h`，并实现：

```cpp
bool LeapHostBridge::adjustEditingFontPointSize(qreal delta) {
    return MindMapTextFormat::adjustFontPointSize(m_scene, m_undoStack, delta);
}

bool LeapHostBridge::setEditingTextColor(const QColor& color) {
    return MindMapTextFormat::setTextColor(m_scene, m_undoStack, color);
}

QAction* LeapHostBridge::addTextFormatToolbarButton(const LeapTextFormatButtonSpec&) {
    return nullptr; // Task 2 接入悬浮工具栏后替换
}

void LeapHostBridge::setTextFormatToolbarButtonColor(QAction*, const QColor&) {
    // Task 2 接入悬浮工具栏后替换
}
```

- [ ] **Step 6: 构建并运行格式测试**

```powershell
$env:Path = "C:\Qt\6.5.3\mingw_64\bin;C:\Qt\Tools\mingw1120_64\bin;$env:Path"
cmake --build build-fr --target mindmap_text_format_test -j 8
ctest --test-dir build-fr -R mindmap_text_format_test --output-on-failure
```
Expected: `100% tests passed`，输出 `MindMapTextFormatTest passed`。同时确认现有 `mindmap_plugin_api_test` 仍能编译通过：

```powershell
ctest --test-dir build-fr -R mindmap_plugin_api_test --output-on-failure
```

---

### Task 2: 悬浮工具栏接纳插件按钮

**Files:**
- Modify: `FloatingEditToolbar.h`
- Modify: `FloatingEditToolbar.cpp`
- Modify: `LeapHostBridge.h`
- Modify: `LeapHostBridge.cpp`
- Modify: `MainWindow.cpp`
- Modify: `tests/MindMapTextFormatTest.cpp`

**Interfaces:**
- Consumes: Task 1 的 `LeapTextFormatHost`、`LeapTextFormatButtonSpec`；现有 `FloatingEditToolbar`（`m_doneButton`、`layout()`、`QToolButton`）。
- Produces:
  - `QToolButton* FloatingEditToolbar::addPluginButton(const QString& text, const QString& tooltip, bool dropdown = false);`
  - `void FloatingEditToolbar::setPluginButtonColor(QToolButton* button, const QColor& color);`
  - `void LeapHostBridge::setFloatingEditToolbar(FloatingEditToolbar* toolbar);`
  - `LeapHostBridge` 完整实现 `addTextFormatToolbarButton` / `setTextFormatToolbarButtonColor`。

- [ ] **Step 1: 写工具栏测试**

在 `tests/MindMapTextFormatTest.cpp` 的 include 区加入：

```cpp
#include "../FloatingEditToolbar.h"

#include <QToolButton>
```

在匿名 namespace 里、`main` 之前追加：

```cpp
int toolbarButtonsAreInsertedBeforeDone() {
    FloatingEditToolbar toolbar;
    QToolButton* plus = toolbar.addPluginButton(QStringLiteral("A+"), QStringLiteral("增大字号"));
    QToolButton* minus = toolbar.addPluginButton(QStringLiteral("A-"), QStringLiteral("减小字号"));
    QToolButton* color = toolbar.addPluginButton(QStringLiteral("A"), QStringLiteral("应用文字颜色"));
    QToolButton* drop = toolbar.addPluginButton(QString(), QStringLiteral("选择文字颜色"), true);
    CHECK(plus && minus && color && drop);
    CHECK(plus->text() == QStringLiteral("A+"));
    CHECK(drop->arrowType() == Qt::DownArrow);
    CHECK(drop->text().isEmpty());

    auto* done = toolbar.findChild<QToolButton*>(QStringLiteral("doneButton"));
    CHECK(done != nullptr);
    const auto* box = qobject_cast<QHBoxLayout*>(toolbar.layout());
    CHECK(box != nullptr);
    CHECK(box->indexOf(plus) < box->indexOf(done));
    CHECK(box->indexOf(minus) < box->indexOf(done));
    CHECK(box->indexOf(color) < box->indexOf(done));
    CHECK(box->indexOf(drop) < box->indexOf(done));
    return 0;
}

int buttonColorStripCanBeSetAndCleared() {
    FloatingEditToolbar toolbar;
    QToolButton* color = toolbar.addPluginButton(QStringLiteral("A"), QStringLiteral("应用文字颜色"));
    CHECK(color != nullptr);
    toolbar.setPluginButtonColor(color, QColor(QStringLiteral("#ff0000")));
    CHECK(color->styleSheet().contains(QStringLiteral("#ff0000")));
    CHECK(color->styleSheet().contains(QStringLiteral("border-bottom")));
    toolbar.setPluginButtonColor(color, QColor());
    CHECK(color->styleSheet().isEmpty());
    return 0;
}

int bridgeRegistersToolbarButtons() {
    QGraphicsScene scene;
    scene.setSceneRect(-2000, -2000, 4000, 4000);
    std::unique_ptr<MindMapNode> root(new MindMapNode(QStringLiteral("hello")));
    scene.addItem(root.get());
    QUndoStack undo;
    FloatingEditToolbar toolbar;
    LeapHostBridge bridge(nullptr, nullptr, nullptr, &scene, &undo, nullptr, nullptr);
    bridge.setFloatingEditToolbar(&toolbar);
    LeapTextFormatHost* format = &bridge;

    int triggered = 0;
    QAction* action = format->addTextFormatToolbarButton(
        LeapTextFormatButtonSpec{QStringLiteral("A+"), QStringLiteral("增大字号"), false});
    CHECK(action != nullptr);
    QObject::connect(action, &QAction::triggered, [&triggered]() { ++triggered; });
    QToolButton* button = nullptr;
    for (QToolButton* candidate : toolbar.findChildren<QToolButton*>()) {
        if (candidate->toolTip() == QStringLiteral("增大字号")) button = candidate;
    }
    CHECK(button != nullptr);
    button->click();
    CHECK(triggered == 1);

    format->setTextFormatToolbarButtonColor(action, QColor(QStringLiteral("#00ff00")));
    CHECK(button->styleSheet().contains(QStringLiteral("#00ff00")));
    format->setTextFormatToolbarButtonColor(action, QColor());
    CHECK(button->styleSheet().isEmpty());
    return 0;
}

int noToolbarReturnsNull() {
    LeapHostBridge bridge(nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr);
    LeapTextFormatHost* format = &bridge;
    CHECK(format->addTextFormatToolbarButton(
              LeapTextFormatButtonSpec{QStringLiteral("A+"), QStringLiteral("增大字号"), false})
          == nullptr);
    format->setTextFormatToolbarButtonColor(nullptr, QColor(Qt::red)); // 不应崩溃
    return 0;
}
```

include 区同时补 `#include <QAction>`、`#include <QHBoxLayout>`。在 `main` 中追加对应调用。

- [ ] **Step 2: 运行测试确认失败**

```powershell
$env:Path = "C:\Qt\6.5.3\mingw_64\bin;C:\Qt\Tools\mingw1120_64\bin;$env:Path"
cmake --build build-fr --target mindmap_text_format_test -j 8
```
Expected: 编译失败，`FloatingEditToolbar` 没有 `addPluginButton` / `setPluginButtonColor`，`LeapHostBridge` 没有 `setFloatingEditToolbar`。

- [ ] **Step 3: 扩展 `FloatingEditToolbar`**

`FloatingEditToolbar.h` 的 public 区追加：

```cpp
    // 在「完成」之前插入插件按钮；dropdown 为 true 时显示向下箭头。
    QToolButton* addPluginButton(const QString& text, const QString& tooltip,
                                 bool dropdown = false);
    // 设置按钮底部颜色条；color 无效时清除。
    void setPluginButtonColor(QToolButton* button, const QColor& color);
```

`FloatingEditToolbar.cpp` 实现：

- `addPluginButton`：创建 `QToolButton* button = new QToolButton(this);`。`dropdown` 为 true 时 `setArrowType(Qt::DownArrow)`、`setFixedSize(16, 28)`、`setToolTip(tooltip)`、`setAccessibleName(tooltip)`、`setFocusPolicy(Qt::StrongFocus)`；否则 `setText(text)`、`setToolTip(tooltip)`、`setAccessibleName(tooltip)`、`setFixedSize(30, 30)`、`setCursor(Qt::PointingHandCursor)`、`setFocusPolicy(Qt::StrongFocus)`。两个分支都 `setAutoRaise(false)`。
- 插入位置：`auto* box = qobject_cast<QHBoxLayout*>(layout());`，`int index = box ? box->indexOf(m_doneButton) : -1;`；`index >= 0` 时 `box->insertWidget(index, button)`，否则 `layout()->addWidget(button)`。
- `setPluginButtonColor`：`if (!button) return;`；颜色无效时 `button->setStyleSheet(QString());`；有效时 `button->setStyleSheet(QStringLiteral("QToolButton { border-bottom: 3px solid %1; }").arg(color.name()));`。
- 新按钮没有 `iconName` 属性，现有 `updateButtonIcons()` 会自动跳过；`applyTheme()` 的父级样式表对新按钮同样生效。

- [ ] **Step 4: 桥接层接入工具栏**

`LeapHostBridge.h`：
- 前置声明 `class FloatingEditToolbar;`、`class QToolButton;`。
- public 区追加 `void setFloatingEditToolbar(FloatingEditToolbar* toolbar);`。
- private 区追加 `FloatingEditToolbar* m_floatingToolbar = nullptr;` 与 `QHash<QAction*, QToolButton*> m_formatButtons;`。

`LeapHostBridge.cpp` include `FloatingEditToolbar.h` 与 `<QToolButton>`，把 Task 1 的两个占位实现替换为：

```cpp
QAction* LeapHostBridge::addTextFormatToolbarButton(const LeapTextFormatButtonSpec& spec) {
    if (!m_floatingToolbar) return nullptr;
    auto* action = new QAction(spec.text.isEmpty() ? spec.tooltip : spec.text, this);
    QToolButton* button = m_floatingToolbar->addPluginButton(spec.text, spec.tooltip, spec.dropdown);
    if (!button) {
        delete action;
        return nullptr;
    }
    connect(button, &QToolButton::clicked, action, &QAction::trigger);
    m_formatButtons.insert(action, button);
    // 登记悬浮工具栏按钮也算界面入口，避免 finishCurrentPlugin() 补「没有界面入口」。
    ++m_groupButtonCounts[m_currentPluginName.isEmpty() ? QStringLiteral("插件") : m_currentPluginName];
    return action;
}

void LeapHostBridge::setTextFormatToolbarButtonColor(QAction* action, const QColor& color) {
    if (!action) return;
    QToolButton* button = m_formatButtons.value(action, nullptr);
    if (!button) return;
    m_floatingToolbar->setPluginButtonColor(button, color);
}

void LeapHostBridge::setFloatingEditToolbar(FloatingEditToolbar* toolbar) {
    m_floatingToolbar = toolbar;
}
```

注意：`addTextFormatToolbarButton` 可能在 `m_groupGrids` 从未创建的情况下调用；`finishCurrentPlugin()` 只因 `m_groupButtonCounts[key] > 0` 提前返回，不会创建空分组，符合「不在侧边栏加按钮」。

`MainWindow.cpp` 的 `setupPlugins()` 中，在 `m_pluginHost = new LeapHostBridge(...)` 之后、`m_pluginManager->loadAll(...)` 之前加一行：

```cpp
    m_pluginHost->setFloatingEditToolbar(m_floatingEditToolbar);
```

- [ ] **Step 5: 构建并运行测试**

```powershell
$env:Path = "C:\Qt\6.5.3\mingw_64\bin;C:\Qt\Tools\mingw1120_64\bin;$env:Path"
cmake --build build-fr --target mindmap_text_format_test leap -j 8
ctest --test-dir build-fr -R mindmap_text_format_test --output-on-failure
```
Expected: `100% tests passed`。如果 `leap` 构建时报 `MainWindow.cpp` 错误，先确认是否只是工作区已有改动引起的既有错误，不要顺手改无关代码。

---

### Task 3: 文字格式插件与构建/文档

**Files:**
- Create: `plugins/text_format/TextFormatPlugin.cpp`
- Create: `plugins/text_format/plugin.json`
- Create: `plugins/text_format/README.md`
- Create: `plugins/text_format/CMakeLists.txt`
- Modify: `CMakeLists.txt`
- Modify: `build_release.bat`
- Modify: `docs/PLUGINS.md`
- Modify: `README.md`

**Interfaces:**
- Consumes: Task 1/2 的 `LeapTextFormatHost`、`LeapTextFormatButtonSpec`、`LeapHost::textColor()`。
- Produces: `leap_text_format_plugin` 目标，产物 `<build>/plugins/text_format/leap_text_format_plugin.dll`。

- [ ] **Step 1: 写插件源码**

`plugins/text_format/plugin.json`：

```json
{
  "name": "文字格式",
  "apiVersion": 6,
  "version": "1.0.0",
  "author": "leap",
  "description": "在节点编辑时的悬浮工具栏里调整字号和文字颜色。"
}
```

`plugins/text_format/TextFormatPlugin.cpp`：

```cpp
#include "LeapPluginApi.h"

#include <QAction>
#include <QApplication>
#include <QColor>
#include <QColorDialog>
#include <QObject>
#include <QString>

class TextFormatPlugin : public QObject, public LeapPlugin {
    Q_OBJECT
    Q_PLUGIN_METADATA(IID LEAP_PLUGIN_IID FILE "plugin.json")
    Q_INTERFACES(LeapPlugin)

public:
    bool activate(LeapHost* host, QString* errorMessage) override;
    void deactivate() override {}

private:
    LeapHost* m_host = nullptr;
    LeapTextFormatHost* m_format = nullptr;
    QColor m_color;
    QAction* m_colorAction = nullptr;
};
```

`activate` 的实现：

1. `host` 为空则报错返回 `false`。
2. `m_format = dynamic_cast<LeapTextFormatHost*>(host);`，为空时 `*errorMessage = QStringLiteral("宿主没有提供 LeapTextFormatHost（API 6+）");` 并返回 `false`。
3. `m_host = host; m_color = host->textColor();`
4. 依次登记四个按钮，规格分别为 `{"A+", "增大字号", false}`、`{"A-", "减小字号", false}`、`{"A", "应用文字颜色", false}`、`{"", "选择文字颜色", true}`；任一返回 `nullptr` 时报错「无法在悬浮编辑工具栏登记按钮」并返回 `false`。
5. `m_colorAction` 是第三个按钮的 `QAction`；调用 `m_format->setTextFormatToolbarButtonColor(m_colorAction, m_color)`。
6. 连接：
   - `A+` → `m_format->adjustEditingFontPointSize(1)`
   - `A-` → `m_format->adjustEditingFontPointSize(-1)`
   - 颜色主按钮 → `m_format->setEditingTextColor(m_color)`
   - 下拉箭头 → 弹 `QColorDialog::getColor(m_color, QApplication::activeWindow(), QStringLiteral("选择文字颜色"))`；只有 `color.isValid()` 时才 `m_color = color;` 和 `setTextFormatToolbarButtonColor(m_colorAction, m_color);`，不调用 `setEditingTextColor`。

文件末尾加 `#include "TextFormatPlugin.moc"`。

- [ ] **Step 2: 加入独立构建**

`plugins/text_format/CMakeLists.txt` 复制 `plugins/find_replace/CMakeLists.txt` 的结构，改成：

```cmake
project(leap_text_format_plugin LANGUAGES CXX)
# ... 同样的 Qt6 查找与 LeapPluginApi.h 查找 ...
add_library(leap_text_format_plugin MODULE
    TextFormatPlugin.cpp
    plugin.json
)
target_include_directories(leap_text_format_plugin PRIVATE "${LEAP_PLUGIN_API_DIR}")
target_link_libraries(leap_text_format_plugin PRIVATE Qt6::Core Qt6::Gui Qt6::Widgets)
set_target_properties(leap_text_format_plugin PROPERTIES
    PREFIX ""
    LIBRARY_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}"
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}"
)
# 同样的 plugin.json 复制命令
```

根 `CMakeLists.txt` 在 `leap_find_replace_plugin` 之后加：

```cmake
# text_format：文字格式悬浮工具栏插件（API 6）。
#     cmake --build . --target leap_text_format_plugin
add_library(leap_text_format_plugin MODULE EXCLUDE_FROM_ALL
    plugins/text_format/TextFormatPlugin.cpp
    plugins/text_format/plugin.json
    LeapPluginApi.h
)
target_include_directories(leap_text_format_plugin PRIVATE
    "${CMAKE_SOURCE_DIR}"
    "${CMAKE_SOURCE_DIR}/plugins/text_format"
)
target_link_libraries(leap_text_format_plugin PRIVATE Qt6::Core Qt6::Gui Qt6::Widgets)
set_target_properties(leap_text_format_plugin PROPERTIES
    PREFIX ""
    LIBRARY_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/plugins/text_format"
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/plugins/text_format"
)
```

- [ ] **Step 3: 打包与文档**

`build_release.bat`：
- 第 86 行构建目标追加 `leap_text_format_plugin`。
- 在第 111 行查找替换插件打包块之后，加入同样的 `if exist "%BUILD_DIR%\plugins\text_format\leap_text_format_plugin.dll"` 块，复制 dll 和 `plugins/text_format/README.md` 到 `%PACKAGE_DIR%\plugins\text_format\`。

`plugins/text_format/README.md`：说明启用方式（把 dll 放进 `plugins/text_format/`）、四个按钮、字号范围 6~96、颜色主按钮/下拉箭头分工、仅编辑节点时可见、没有侧边栏入口。

`docs/PLUGINS.md`：
- 「扩展点」界面表格加一行：`LeapTextFormatHost` | 在节点编辑的悬浮工具栏登记按钮，并修改编辑文本的字号/颜色。
- 能力接口表加一行并说明是 API 6。
- 接口版本段落：`LEAP_PLUGIN_API_VERSION` 当前为 `6`，宿主接受 **2~6**；加「版本 5 → 6」说明。
- 补一个 `LeapTextFormatHost` 的简短示例（`dynamic_cast`、登记按钮、connect、调 `adjustEditingFontPointSize`）。
- 编译示例的 apiVersion 改为 6，并提到 `plugins/text_format/` 是 API 6 参考插件。

`README.md` 的插件介绍加一句「还能在节点编辑的悬浮工具栏里调整字号和文字颜色」。

- [ ] **Step 4: 构建插件并跑测试**

```powershell
$env:Path = "C:\Qt\6.5.3\mingw_64\bin;C:\Qt\Tools\mingw1120_64\bin;$env:Path"
cmake --build build-fr --target leap leap_text_format_plugin mindmap_text_format_test mindmap_plugin_api_test -j 8
ctest --test-dir build-fr -R "mindmap_text_format_test|mindmap_plugin_api_test" --output-on-failure
```
Expected: 插件构建成功，产物为 `build-fr/plugins/text_format/leap_text_format_plugin.dll`；测试通过。

- [ ] **Step 5: 手动冒烟验证**

先确认 `build-fr/leap.exe` 和 `build-fr/plugins/text_format/leap_text_format_plugin.dll` 存在，然后启动：

```powershell
cmd /c start "" /D "D:\projects\leap_current\build-fr" "D:\projects\leap_current\build-fr\leap.exe"
```

在 leap 中：
1. 双击节点进入编辑，确认悬浮工具栏在「完成」之前出现 `A+`、`A-`、文字颜色主按钮和下拉箭头。
2. 选中一段文字，按 `A+`，选中文字变大；再按 `A-` 恢复。撤销一次应恢复原字号，重做再次生效。
3. 点文字颜色下拉箭头，选红色后确认：文字暂不变色、按钮底部颜色条变红；点主按钮后选中文字变红。
4. 选色对话框点取消：颜色条和文字颜色都不变。
5. 多次按 `A+` 直到 96pt、多次按 `A-` 直到 6pt，不再继续变化。
6. 设置里关闭「文字格式」插件并重启 leap，悬浮工具栏不再出现这几个按钮；插件侧边栏不出现空白分组或「此插件没有界面入口」。
7. 切换明暗主题后按钮文字与图标清晰可见。

- [ ] **Step 6: 收尾**

不要 `git commit`。在最终回复中列出本次改动的文件，交给用户统一提交；同时报告自动化测试与手动验证的结果。
