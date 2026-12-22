# 专注模式实施计划

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** 底部状态栏新增「专注模式」按钮，进入全屏无干扰视图并在右下角提供悬停提亮的退出按钮；ESC 改为退出专注模式，不再用于节点编辑。

**Architecture:** 新增独立的 `FocusExitButton` 控件负责 50%↔100% 的透明度动画；`MainWindow` 负责窗口状态/工具栏/侧边栏的保存恢复、退出按钮定位、鼠标靠近检测和 ESC 分发；`MindMapView` 增加小地图抑制开关，供专注模式隐藏小地图。节点编辑相关的 ESC 分支全部移除，保留连线/端点/关系标签等非编辑 ESC。

**Tech Stack:** Qt 6.5.3 Widgets / QGraphicsView / QPropertyAnimation / QGraphicsOpacityEffect / QTimer；MinGW Makefiles 构建、ctest offscreen。

**Spec:** `docs/superpowers/specs/2026-12-22-focus-mode-design.md`

## Global Constraints

- 专注模式只在本次运行有效，不写 QSettings。
- 节点编辑只能由 Tab / Enter 结束；ESC 不再用于节点编辑，也不再在选中节点时退出应用。
- 连线模式取消、端点拖动取消、关系标签编辑取消的 ESC 行为保留；专注模式中它们优先于 ESC 退出专注模式。
- 专注模式保留浮动格式工具栏；隐藏小地图但不修改 `minimapMode` 设置值。
- 退出专注模式后恢复进入前的窗口状态（最大化或原位置/尺寸）与插件侧边栏显隐状态。

## Review Focus

- 专注模式下正在编辑节点时按 ESC：应退出专注模式但节点仍留在编辑态，不应崩溃或丢字。
- 专注模式下连线模式/端点拖动/关系标签编辑中按 ESC：应只取消该局部状态，不应提前退出专注模式。
- 打开模态对话框时按 ESC：应关闭对话框而不是退出专注模式。
- 专注模式期间新建画布（如拖放导入）产生的新视图：小地图也应被抑制。
- 退出专注模式后退出按钮隐藏、工具栏/状态栏/侧边栏恢复、小地图按原设置恢复。
- 未进入专注模式时按 ESC 选中节点：不应退出应用。

---

### Task 1: FocusExitButton 控件

**Files:**
- Create: `FocusExitButton.h`, `FocusExitButton.cpp`
- Test: `tests/FocusExitButtonTest.cpp`
- Modify: `CMakeLists.txt`（leap 源列表 + 新测试目标）

**Interfaces:**
- Produces: `class FocusExitButton : public QToolButton`，`explicit FocusExitButton(QWidget* parent = nullptr);`，`void setNearby(bool nearby);`，`qreal opacity() const;`，`void applyTheme(bool dark);`，signal `exitRequested()`。

- [ ] Step 1: 写测试：初始 opacity≈0.5；`setNearby(true)` 160ms 后 >0.95；`setNearby(false)` 120ms 后仍 >0.55（慢速淡出），650ms 后 ≈0.5；鼠标 enter/leave 同样生效；按钮文本为「退出」。
- [ ] Step 2: 构建测试目标确认失败（找不到 FocusExitButton）。
- [ ] Step 3: 实现 FocusExitButton（QGraphicsOpacityEffect + QPropertyAnimation，快速 100ms、慢速 500ms，objectName `focusExit`，点击发 `exitRequested`）。
- [ ] Step 4: 构建并运行 `mindmap_focus_exit_button_test` 通过。
- [ ] Step 5: 提交（只含本任务文件）。

### Task 2: 小地图抑制与节点编辑 ESC 移除

**Files:**
- Modify: `MindMapView.h/.cpp`（新增 `void setMiniMapSuppressed(bool);`、`bool isMiniMapSuppressed() const;`、`bool hasLocalEscapeHandler() const;`，`reloadMiniMapSettings()` 尊重抑制状态；移除编辑节点 ESC 的 finishEdit）
- Modify: `MindMapBlock.cpp`（移除 `MindMapTextItem::keyPressEvent` 的 ESC cancelEdit 分支）
- Modify: `MindMapNode.cpp`（移除编辑态 ESC cancelEdit 与选中态 `QApplication::quit()` 分支）
- Test: `tests/MindMapCanvasWorkspaceTest.cpp`

**Interfaces:**
- Produces: `MindMapView::setMiniMapSuppressed(bool)`；`MindMapView::isMiniMapSuppressed() const`；`MindMapView::hasLocalEscapeHandler() const`。

- [ ] Step 1: 写测试：
  - 小地图：临时 QSettings `minimapMode=always`，view show 并 reload 后小地图可见；`setMiniMapSuppressed(true)` 后隐藏且 `isMiniMapSuppressed()`；`setMiniMapSuppressed(false)` 后恢复可见。
  - ESC：启动节点编辑后向文本项/视图发送 ESC，节点仍在编辑；随后发送 Enter 退出编辑。
  - ESC：节点选中未编辑时发送 ESC，节点仍选中且不改变（作为移除 quit 的回归检查）。
- [ ] Step 2: 构建 `mindmap_canvas_workspace_test` 确认失败（缺接口/测试断言失败）。
- [ ] Step 3: 实现接口与 ESC 移除。
- [ ] Step 4: 运行 `mindmap_canvas_workspace_test` 通过。
- [ ] Step 5: 提交（只含本任务文件）。

### Task 3: MainWindow 专注模式

**Files:**
- Modify: `MainWindow.h/.cpp`（入口按钮「专注模式」、退出按钮、进入/退出、ESC 过滤、侧边栏/窗口状态恢复、小地图同步、主题样式）
- Modify: `CMakeLists.txt`（若 Task 1 尚未加入 leap 源列表则此处加入）
- Test: `tests/MindMapCanvasWorkspaceTest.cpp`

**Interfaces:**
- Consumes: `FocusExitButton`（Task 1），`MindMapView::setMiniMapSuppressed/hasLocalEscapeHandler`（Task 2）。
- Produces: 入口按钮 objectName `statusFocus`，退出按钮 objectName `focusExit`。

- [ ] Step 1: 写测试：构造隔离 QSettings 的 MainWindow；存在「专注模式」按钮；点击后 `isFullScreen()` 为真、工具栏（`commandBar`）与状态栏（`statusBar`）隐藏、退出按钮可见且位于右下角；点击退出按钮恢复普通窗口、工具栏/状态栏可见、退出按钮隐藏；再次进入后发送 ESC 退出；专注模式下进入连线模式时 ESC 只取消连线（窗口仍全屏），再按 ESC 退出专注模式；节点编辑中按 ESC 退出专注模式且节点仍在编辑（可选若太耦合则单独测）。
- [ ] Step 2: 构建测试目标确认失败。
- [ ] Step 3: 实现 MainWindow 专注模式。
- [ ] Step 4: 构建并运行测试。
- [ ] Step 5: 全量构建 + ctest。
- [ ] Step 6: 提交（只含本任务相关文件）。

### Task 4: 文档与收尾

**Files:**
- 文档：spec 已存在；必要时更新帮助文本（不强制）。

- [ ] Step 1: 确认帮助/快捷键无过时描述。
- [ ] Step 2: 运行全量 ctest，确认退出码 0。
- [ ] Step 3: 汇报结果与实机验证注意点（全屏、悬停观感）。
