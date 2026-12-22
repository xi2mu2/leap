# 节点“选中即编辑”模式 Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** 增加一个默认关闭的操作模式：单击节点直接编辑；编辑中单 Enter / Tab 只退出编辑并保持选中，选中态再按单 Enter / Tab 才新建同级 / 子节点并让新节点进入编辑；编辑外右键节点提供复制 / 剪切 / 删除，并确保结束编辑时不残留输入法预编辑。

**Architecture:** 选中与编辑的判定仍留在 `MindMapView` 的鼠标/键盘事件层，但鼠标“选中即编辑”使用独立的点击候选状态，在松开时验证并调用现有 `startEdit()`；编辑态退出沿用原有文本项处理，选中态新建复用现有 `handleKeyPress()` 节点命令后再补 `startEdit()`；右键菜单和按键共用复制、剪切、删除实现；输入法收尾集中在 `MindMapNode` 结束编辑路径。

**Tech Stack:** Qt 6.5.3 Widgets, C++17, MinGW 11.2, CMake.

**Spec:** `docs/superpowers/specs/2026-12-18-select-to-edit-design.md`

## Global Constraints

- 不改变现有鼠标按下时的选中、拖动、框选、Ctrl 点选行为；新模式只在松开后触发。
- 框选、Ctrl 点选、拖动、图片/公式子项、宽度调整、折叠指示器、连线交互都不进入编辑。
- 编辑态 Delete/Backspace 仍然删文字；不新增删除节点快捷键。
- 编辑态单 Enter / Tab 只退出编辑并保持选中；选中态单 Enter / Tab 才新建节点并让新节点进入编辑。
- Shift+Enter、Shift+Tab、Ctrl/Alt/Meta 组合键、自动重复的 Enter/Tab 不参与新建节点。
- 输入法预编辑一律丢弃，不自动提交拼音原文。
- 节点右键菜单在编辑态不弹出；图片和公式自己的菜单保持优先。
- 开关默认关闭，键名为 `autoEditOnSelect`；右键菜单常驻，不依赖开关。
- 现有未提交的工作区改动不纳入本次改动；不新增提交。

## Review Focus

- 编辑态按住 Enter/Tab 时自动重复不能连续建出一串节点，也不能在第一次退出编辑后继续触发选中态建节点。
- 左键按住节点拖过阈值后松开不能进入编辑；未过阈值的点击应进入编辑。
- 编辑另一个节点时右键空闲节点：先提交旧编辑并丢弃预编辑，目标节点单独选中，菜单不进入编辑。
- 图片/公式上的右键必须仍然显示它们自己的菜单，不能被节点菜单截走。
- 删除节点后撤销、根节点、概要节点和当前选择状态要和原来的 Delete/Ctrl+X 一致。

---

### Task 1: 共享开关、设置页与输入法收尾

**Files:**
- Create: `MindMapInteractionSettings.h`
- Modify: `MindMapBlock.h`, `MindMapBlock.cpp`
- Modify: `MindMapNode.cpp`
- Modify: `MindMapSettingsDialog.h`, `MindMapSettingsDialog.cpp`
- Test: `tests/MindMapLayoutStabilityTest.cpp`

**Interfaces:**
- Consumes: existing `ToggleSwitch`, `addFormRow`, `QSettings` conventions, existing editing tests.
- Produces:
  - `MindMapInteraction::autoEditOnSelectKey() -> QString`
  - `MindMapInteraction::autoEditOnSelectEnabled() -> bool`
  - `MindMapInteraction::isPlainAutoContinueKey(int key, Qt::KeyboardModifiers modifiers, bool hasPreedit) -> bool`
  - `MindMapTextItem::hasActivePreedit() const -> bool`
  - `MindMapTextItem::discardPreedit() -> void`

- [ ] **Step 1: 写预编辑丢弃测试**

在 `tests/MindMapLayoutStabilityTest.cpp` 增加 `finishEditDiscardsPreedit()`：创建节点、`startEdit()`、向 scene 发送 `QInputMethodEvent(QStringLiteral("ni"), {})`，确认 `item->hasActivePreedit()`；调用 `node->finishEdit(false)` 后检查 `!item->hasActivePreedit()`、`item->textCursor().block().layout()->preeditAreaText().isEmpty()`，且节点正文不包含 `ni`。在 `main()` 末尾调用它。

- [ ] **Step 2: 跑测试确认失败**

Run: `cmake --build build/Desktop_Qt_6_5_3_MinGW_64_bit-Release --target mindmap_layout_stability_test && build/Desktop_Qt_6_5_3_MinGW_64_bit-Release/mindmap_layout_stability_test.exe`
Expected: 编译失败，因为 `hasActivePreedit()` 尚不存在。

- [ ] **Step 3: 实现预编辑检测/清除与结束编辑收尾**

- `MindMapTextItem::hasActivePreedit()` 遍历 `document()` 的 block，检查 `block.layout()->preeditAreaText()` 非空。
- `discardPreedit()` 清空所有 block 的 preedit area 与 formats，并 `update()`。
- `finishEdit()` 和 `cancelEdit()` 在改动 `m_isEditing` 前记录是否曾有预编辑并丢弃；在 `setEditing(false)` / `clearFocus()` 之后调用 `QGuiApplication::inputMethod()->reset()`。代码注释写明“丢弃未提交预编辑，防止残留或串到下一节点”。

- [ ] **Step 4: 增加设置键和设置页开关**

- 新建 `MindMapInteractionSettings.h`：只提供键名、`QSettings` 读取，以及无 QSettings 依赖的 Enter/Tab 判定函数。
- `MindMapSettingsDialog.h` 增加 `ToggleSwitch* m_autoEditOnSelectToggle = nullptr;`。
- 在 `buildOperationPage()` 中增加“节点编辑”卡片，开关文案为“选中节点时自动进入编辑”，说明为：
  `开启后，左键单击节点直接进入编辑；编辑中按 Enter 或 Tab 退出编辑，再按一次 Enter 添加同级节点、按 Tab 添加子节点，新节点进入编辑。多选、框选、Ctrl 点选和拖动不会触发。`
- 使用和导入/导出区域相同的 ToggleSwitch 行容器；如果方便，将已有 `makeToggleRow` lambda 提前到 `buildOperationPage()` 顶部复用，避免复制样式代码。
- 初始值读取 `QSettings().value(MindMapInteraction::autoEditOnSelectKey(), false)`。
- 在 `applyChanges()` 中把开关值写入 `autoEditOnSelect`（有变化才写）。

- [ ] **Step 5: 重新构建并跑测试**

Run: `cmake --build build/Desktop_Qt_6_5_3_MinGW_64_bit-Release --target leap mindmap_layout_stability_test`
Run: `build/Desktop_Qt_6_5_3_MinGW_64_bit-Release/mindmap_layout_stability_test.exe` with `QT_QPA_PLATFORM=offscreen`.
Expected: 新测试通过，原有布局/预编辑测试通过。

### Task 2: 独立的左键“点击待编辑”路径

**Files:**
- Modify: `MindMapView.h`, `MindMapView.cpp`

**Interfaces:**
- Consumes: `MindMapInteraction::autoEditOnSelectEnabled()` and existing selection/drag state.
- Produces:
  - `void recordAutoEditClickCandidate(MindMapNode* node, const QPoint& pressViewportPos)`
  - `void maybeAutoEditAfterClick(const QPoint& releaseViewportPos)`
  - members `MindMapNode* m_autoEditClickCandidate = nullptr;` and `QPoint m_autoEditClickStartPos;`

- [ ] **Step 1: 加独立候选状态**

- 在现有鼠标拖动状态旁增加独立候选成员；它不参与 `m_dragCandidate` 的判定。
- 在每次左键按下开头清空候选；真实拖动启动（`m_isDraggingNode = true`）时清空；`forgetNode()` 命中候选节点时清空；场景重置时清空。

- [ ] **Step 2: 在三个点击落点记录候选**

- 编辑节点分支中，选中另一个目标节点并 `resetDragState()` 之后记录目标节点和事件位置。
- 普通子节点进入 `m_dragCandidate` 分支时记录当前节点和事件位置。
- 根节点/概要节点在调用 `QGraphicsView::mousePressEvent(event)` 前记录节点和事件位置。
- Ctrl 点选分支、图片/公式分支、指示器、宽度边缘、关系连线都不记录。
- 记录函数仅在开关开启、节点存在且未编辑时保存；否则清空。

- [ ] **Step 3: 在松开时验证并进入编辑**

- 在 `mouseReleaseEvent` 的 `m_dragCandidate` 现有分支末尾调用 `maybeAutoEditAfterClick(event->pos())`。
- 在普通释放路径 `QGraphicsView::mouseReleaseEvent(event)` 之后调用同一方法。
- 方法先取走并清空候选，然后要求：开关开启、节点存活且在场景中、未在编辑、没有其他节点正在编辑、最终 `selectedNodeCount() == 1` 且就是该节点、按下到松开的距离小于 `QApplication::startDragDistance()`。满足时调用 `node->startEdit()`。
- 真实拖动、矩形选择、宽度调整、链接/标签交互分支照原逻辑提前返回，不能落到这个方法。

- [ ] **Step 4: 构建确认**

Run: `cmake --build build/Desktop_Qt_6_5_3_MinGW_64_bit-Release --target leap`
Expected: 编译通过。

### Task 3: 编辑态只退出，选中态新建后进入编辑

**Files:**
- Modify: `MindMapView.h`, `MindMapView.cpp`
- Modify: `MindMapInteractionSettings.h`
- Modify: `tests/MindMapLayoutStabilityTest.cpp`

**Interfaces:**
- Consumes: `MindMapInteraction::isPlainEnterOrTab(int key, Qt::KeyboardModifiers modifiers)`.
- Produces:
  - `void startEditingNewSelection(MindMapNode* previousNode)`
  - `bool MindMapView::event(QEvent* event) override`

- [ ] **Step 1: 移除编辑态接管，编辑态回归原路径**

- 删除 `finishEditAndContinue()` 以及在 `MindMapView::keyPressEvent()` 里对编辑态 Enter/Tab 的接管。
- 编辑态单 Enter / Tab 沿用 `MindMapTextItem` 的原有处理：只 `finishEdit()`，节点保持选中。
- Shift+Enter、Shift+Tab、IME 组合和原有文本编辑行为保持不变。

- [ ] **Step 2: 选中态新建后进入编辑**

- 新增 `startEditingNewSelection(previousNode)`：开关开启时取 `firstSelectedNode()`，若不是旧节点且已选中、未编辑，调用 `startEdit()`。
- `MindMapView::keyPressEvent()` 的 `s_navKeys` 分支：对开关开启下的无修饰 Enter/Tab，调用 `node->handleKeyPress(event)` 后调用 `startEditingNewSelection(node)`（自动重复已由 Step 3 的 `event()` 拦截）。
- `MindMapView::focusNextPrevChild()` 的选中态 Tab 创建子节点后，同样调用 `startEditingNewSelection(node)`。

- [ ] **Step 3: 吞掉 Enter / Tab 的自动重复**

在 `MindMapView::event()` 中，开关开启且是自动重复、无修饰的单 Enter/Tab 时直接 `accept()` 并返回。原因：`QGraphicsView::event()` 会在 `keyPressEvent()` 之前把 Tab 交给场景；第一次按下退出编辑或新建节点后，后续重复事件不能落入选中态建节点逻辑继续连发。

- [ ] **Step 4: 更新测试**

把原来的新流程测试改成两步断言：

1. 编辑态单 Enter / Tab → 只退出编辑，节点保持选中，不新建节点。
2. 选中态单 Enter → 新建同级并进入编辑；选中态单 Tab → 新建子级并进入编辑。
3. Shift+Enter 不退出编辑；自动重复 Tab 不建节点、不退出编辑。
4. 纯判定函数改为 `isPlainEnterOrTab` 的断言。

- [ ] **Step 5: 构建并跑测试**

Run: `cmake --build build/ninja_release --target leap mindmap_layout_stability_test`
Run: `build/ninja_release/mindmap_layout_stability_test.exe`
Expected: 通过。

### Task 4: 常驻节点右键菜单与共享剪贴板动作

**Files:**
- Modify: `MindMapView.h`, `MindMapView.cpp`

**Interfaces:**
- Consumes: existing `copySelectedNodesToClipboard()`, `deleteSelectedNodes()`, `selectedNodes()`, node/relationship keyboard handling.
- Produces:
  - `bool copySelectionForClipboard()`
  - `bool cutSelectionForClipboard()`
  - `void showNodeContextMenu(const QPoint& globalPos)`

- [ ] **Step 1: 抽出复制/剪切共享实现**

- `copySelectionForClipboard()`：无编辑节点时，多选走现有 `copySelectedNodesToClipboard()`；单选复制到 `MindMapNode::s_clipboardData` 并置 `s_hasClipboard`；无选中返回 `false`。
- `cutSelectionForClipboard()`：复用复制逻辑；单选有父节点时在有撤销栈时推 `RemoveNodeCommand`，否则走 `deleteSelectedNodes()`；多选复制后调用 `deleteSelectedNodes()`。根节点不删除。返回是否执行。
- 把 Ctrl+C / Ctrl+X 分支改为调用上述方法，保持原来的编辑态直接放过、快捷键事件接收行为。
- 菜单的删除直接调用 `deleteSelectedNodes()`。

- [ ] **Step 2: 右键拦截与目标选中规则**

在 `MindMapView::contextMenuEvent()` 中完成现有关系连线处理后、`QGraphicsView::contextMenuEvent(event)` 前：

- 取 `itemAt(event->pos())`；顶层是图片或公式子项时交回基类。
- 向上找所属 `MindMapNode`；找不到则交回基类。
- 目标节点 `isEditing()` 时交回基类（保留文本右键）。
- 若存在另一个正在编辑的节点：先 `finishEdit(false)`（内部处理预编辑），然后 `clearNodeSelection()` 并只选中目标。
- 否则：目标未选中则清空并只选中目标；目标已选中（多选）则保留当前选择。
- 选中状态变化不触发 Task 2 的自动编辑候选。

- [ ] **Step 3: 显示菜单并执行动作**

`showNodeContextMenu` 使用与 `MindMapImageItem::contextMenuEvent` 相同的 QMenu 样式，添加“复制 / 剪切 / 删除”：

- 没有选中节点时复制禁用；没有任何有父节点的选中项时剪切/删除禁用（根节点不能剪切/删除）。
- 选中的动作分别调用 `copySelectionForClipboard()`、`cutSelectionForClipboard()`、`deleteSelectedNodes()`。
- 右键拖动平移、连线模式、端点拖动右键取消的现有分支保持不变。

- [ ] **Step 4: 构建确认**

Run: `cmake --build build/Desktop_Qt_6_5_3_MinGW_64_bit-Release --target leap`
Expected: 编译通过。

### Task 5: 全量验证

**Files:** 无新增文件。

- [ ] **Step 1: 构建并运行相关测试**

Run:
`cmake --build build/Desktop_Qt_6_5_3_MinGW_64_bit-Release --target leap mindmap_layout_stability_test mindmap_relationship_test mindmap_summary_test mindmap_serialization_cache_test`
Run each exe with `QT_QPA_PLATFORM=offscreen`.
Expected: 全部通过。

- [ ] **Step 2: 人工验证**

启动新构建的 `leap.exe`：

1. 设置 → 操作，确认开关存在、默认关闭；开启并应用。
2. 左键单击节点进入编辑；拖动节点不进入编辑；框选、Ctrl 点选单选不进编辑；点击已选中节点进入编辑。
3. 编辑态单 Enter / Tab 只退出编辑且保持选中；选中态再按 Enter / Tab 新建同级 / 子节点并进入编辑；Shift+Enter 换行、Shift+Tab 制表符；Ctrl/Alt 组合不触发；长按不连发。
4. 右键空闲节点弹“复制 / 剪切 / 删除”；节点编辑中右键不弹节点菜单；图片/公式仍有自己的菜单；根节点剪切删除禁用。
5. 另一个节点编辑时右键空闲节点：旧编辑提交且目标单独选中，菜单出现，目标不自动进入编辑。
6. 中文输入法预输入后，用 Esc/点击其他节点退出编辑：节点只保留已提交文字，再编辑其他节点不串入残留拼音。
7. 撤销/重做与原有 Delete/Ctrl+X 行为不回归。

- [ ] **Step 3: 记录未覆盖项**

如果无法在本地人工验证某项（例如真实输入法组合），在最终交付说明中明确列出，不宣称已通过。
