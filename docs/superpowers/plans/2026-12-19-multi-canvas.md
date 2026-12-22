# 单文件多画布 Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** 在一个 `.leap` 文件内支持多张相互独立、可新建、切换、重命名、复制、删除的画布，删除底部原文件名显示并将其替换为画布栏；导入追加画布，导出只作用于当前画布。

**Architecture:** 新增 `MindMapDocument` 管理画布列表和持久化 JSON；新增 `CanvasWorkspace` 管理每张画布的 `QGraphicsScene`、`MindMapView`、`QUndoStack`，通过 `QStackedWidget` 显示当前画布并按需加载。`MainWindow` 保留现有编辑入口，但把“当前场景/视图/撤销栈”和文档生命周期委托给这两个对象。

**Tech Stack:** Qt 6.5.3 / C++17 / CMake / QUndoStack / QGraphicsScene

**Spec:** `docs/superpowers/specs/2026-12-19-multi-canvas-design.md`

## Global Constraints

- 首版只做 5 项核心画布操作：新建、切换、重命名、复制、删除；不实现从主题/模板新建、画布另存为、拖拽排序、跨画布移动。
- 新画布只放一个空文本根节点，不写入“根节点”或默认子节点；新建文档沿用现有默认节点树。
- 画布是同一文档的一部分，必须一起保存、备份、打开和关闭；文件路径由文档保存，不再挂在单个 view 上。
- 画布增删改复制属于文档级操作，不进入节点撤销栈。删除前确认；至少保留一张画布；删除当前画布后切到相邻画布。
- 旧版单根 `.leap` 文件必须能打开；保存统一写新格式；`MindMapIO::CURRENT_VERSION` 作为文件 schema 版本随格式升级。
- 导出只输出当前画布；Mermaid/Markdown 导入追加一张新画布，不覆盖现有画布，并保留当前文档路径。
- 现有插件接口签名不变；切换画布后插件读写必须落到当前画布。
- 切换或删除画布前结束编辑并释放视图交互态，避免已销毁节点/作用框/关系线的裸指针残留。

## Review Focus

- 画布切换发生在节点编辑或连线拖拽进行中：预期先收尾当前交互，不崩溃，也不把旧节点引用带给新画布。
- 在非当前画布上编辑后切回并撤销：预期该画布自身的撤销栈生效，其他画布不变，撤销按钮重新绑定到当前画布。
- 复制画布后修改副本：预期原画布不变，节点、关系连线、样式、宽度、折叠、概要都不共享对象。
- 保存包含从未切过去的新画布、刚修改过的当前画布、刚重命名或复制的画布：预期所有最新内容都写入文件。
- 旧文件、重复/缺失画布 id、空画布列表、只读目标、损坏画布 root：预期明确拒绝或安全兜底，不破坏当前文档。

## Task 1: MindMapDocument 与多画布文件格式

**Files:**
- Create: `MindMapDocument.h`, `MindMapDocument.cpp`
- Modify: `MindMapIO.h`, `MindMapIO.cpp`（仅提供单根 JSON 校验/空根构造等可复用辅助，不改节点块 schema）
- Test: create `tests/MindMapDocumentTest.cpp`
- Modify: `CMakeLists.txt`

**Interfaces:**
- Consumes: `MindMapIO::serialize(MindMapNode*)`、`MindMapIO::deserialize(...)`、现有单根文件格式。
- Produces:
  ```cpp
  struct CanvasData { QString id; QString name; QJsonObject root; };

  class MindMapDocument {
  public:
      static MindMapDocument createNew();                    // 一张带现有默认节点树的画布，名“未命名”
      static bool loadFromFile(const QString& path, MindMapDocument* out, QString* error);
      bool saveToFile(const QString& path, QString* error) const;

      QVector<CanvasData> canvases() const;                   // 顺序即底栏顺序
      const CanvasData* canvas(const QString& id) const;
      QString currentCanvasId() const;
      bool setCurrentCanvasId(const QString& id);             // 只改活动画布，不置脏
      QString addCanvas();                                    // 插在当前之后并切过去
      bool renameCanvas(const QString& id, const QString& name);
      QString duplicateCanvas(const QString& id);             // 返回新 id，插在源之后并切过去
      bool removeCanvas(const QString& id);                   // 最后一张拒绝；返回是否删除
      bool setCanvasRoot(const QString& id, const QJsonObject& root); // 回写 runtime 最新 JSON
      bool isDirty() const;                                   // 仅文档列表/名称变化，不含节点编辑
      void setFileDirty(bool dirty);                          // 读取/浏览入口设置
      void markClean();
      QString filePath() const;
      void setFilePath(const QString& path);
  };
  ```
- 自动名称：`下一名称(base)` 依次找 `base`、`base 2`、`base 3`… 中第一个未使用的名字；新增画布用 base“未命名”，复制用 base“原名 副本”。显式重命名允许重名；trim 后为空拒绝。
- `.leap`：`format: "mindmap"`、递增后的 `version`（原 11 → 12）、`activeCanvasId`、`canvases: [{id, name, root}]`。`root` 是一张导图的现有 JSON。
- 读：有 `canvases` 则读新格式；只有 `root` 则迁成一张“未命名”画布，id 新生成。要求至少一张画布、id 非空且唯一、`activeCanvasId` 存在、每张 root 是非空对象；任何一项失败则加载失败且不改 `out`。不在此处反序列化节点树。
- id 用 `QUuid::createUuid().toString(QUuid::WithoutBraces)`；复制/新增不得复用已有 id。
- 空根 JSON：用 `new MindMapNode(QString())` 序列化得到单节点、空文本、无 children 的 root，节点数恰为 1。实现后销毁临时节点。
- 保存用 `QSaveFile`，写失败不留下半截文件，也不改内存状态。序列化时不依赖任何 scene/view。

- [ ] **Step 1: 写失败的测试**  
  在 `tests/MindMapDocumentTest.cpp` 覆盖：新建文档保持现有默认节点树；单独 addCanvas 只产生空根单节点；连续 addCanvas 后插入位置和当前 id；自动名/重名规则；重命名 trim、空值拒绝；duplicateCanvas 后 JSON 深度相等但修改副本的每个字段不影响源；removeCanvas 的最后一张拒绝、删除当前选前一张否则后一张、删除非当前保持当前；旧单根文件加载为单画布、保存后为 `canvases` 新格式；重复 id/空列表/缺失当前 id/坏 JSON/只读目标失败且不改原文档。

- [ ] **Step 2: 跑测试确认失败**  
  Run: `cmake --build build/Desktop_Qt_6_5_3_MinGW_64_bit-Release --target mindmap_document_test`  
  Expected: 编译失败或测试失败，因为新类未实现。

- [ ] **Step 3: 实现 MindMapDocument 和格式迁移**  
  把 `MindMapDocument.cpp/.h` 加到 `leap` 源列表，按现有 `${LEAP_CACHE_TEST_SOURCES}` 模式添加 `mindmap_document_test` 并设 `QT_QPA_PLATFORM=offscreen`。

- [ ] **Step 4: 跑测试确认通过**  
  Run: `cmake --build build/Desktop_Qt_6_5_3_MinGW_64_bit-Release --target mindmap_document_test; build/Desktop_Qt_6_5_3_MinGW_64_bit-Release/mindmap_document_test.exe`  
  Expected: 退出码 0，全部 CHECK 通过。

- [ ] **Step 5: 提交**  
  `git add MindMapDocument.h MindMapDocument.cpp MindMapIO.h MindMapIO.cpp tests/MindMapDocumentTest.cpp CMakeLists.txt; git commit -m "add multi-canvas document model"`

## Task 2: CanvasWorkspace：每画布独立 scene/view/undoStack

**Files:**
- Create: `CanvasWorkspace.h`, `CanvasWorkspace.cpp`
- Modify: `MindMapView.h`, `MindMapView.cpp`（增加切换前收尾交互的方法，不改内部交互逻辑）
- Test: create `tests/MindMapCanvasWorkspaceTest.cpp`
- Modify: `CMakeLists.txt`

**Interfaces:**
- Consumes: Task 1 的 `MindMapDocument`、`CanvasData`；`MindMapIO::deserialize()`。
- Produces:
  ```cpp
  class CanvasWorkspace : public QWidget {
  public:
      explicit CanvasWorkspace(QWidget* parent = nullptr);
      void setDocument(MindMapDocument* doc);   // 释放旧运行时，只加载并显示当前画布
      bool activateCanvas(const QString& id);   // 懒加载 + 切换；失败留在原画布
      void releaseCanvas(const QString& id);
      void releaseAll();
      bool syncLoadedCanvases();                // 把每个已加载画布的 serialize(root) 写回 doc
      bool canvasHasUnsavedChanges(const QString& id) const;
      int loadedCanvasCount() const;
      QGraphicsScene* currentScene() const;
      MindMapView* currentView() const;
      QUndoStack* currentUndoStack() const;
  signals:
      void viewCreated(MindMapView* view);      // 每个新视图创建后触发一次
      void currentCanvasChanged(const QString& id);
      void canvasModifiedChanged(const QString& id, bool modified);
  };
  ```
- 内部每个运行时包含 `QGraphicsScene*`、`MindMapView*`、`QUndoStack*`，全部以 workspace/stack  widget 为 QObject 父对象；视图加入 `QStackedWidget`。`activateCanvas` 成功后更新 `doc->setCurrentCanvasId(id)` 并显示对应 view。
- 首次访问：从 `CanvasData.root` 反序列化到新 scene，布局（`layoutTree(0,0)`、`adjustLayout`、`updateAllSummaryGeometry`、`updateAllEdges`）、建默认 scene rect、视图 `centerOn(root)`，且新 stack 为 clean。不得复用其他画布任何对象。反序列化失败时删除刚建的临时对象并返回 false。
- 切换前（当前画布 runtime 存在）：用节点 `finishEdit()` 收尾编辑，再让 view 调用新增的 `MindMapView::endInteractionForCanvasSwitch()`；该方法清除拖拽/连线/悬停等瞬态但保留 zoom、滚动位置、选中和撤销栈。不要调用会清场景的方法。
- `syncLoadedCanvases` 只回写已加载 runtime；未加载画布保持原 JSON。`releaseCanvas` 先收尾该画布（若为当前则先切走）、清空对应 undo stack 且不把 cleanChanged 当作用户修改，再删除 view、scene、stack；移除 runtime 记录。
- `releaseAll` 释放所有运行时，供打开/新建文档替换时使用。

- [ ] **Step 1: 写失败的测试**  
  `MindMapCanvasWorkspaceTest` 用两张画布：修改各自根节点文本后切换，内容互不串；每张保留独立 undo/redo 栈（A 编辑后可 undo，B 的历史不被 A 污染）；切换前后 zoom 和滚动条值保持；未访问画布 `loadedCanvasCount` 不增加；`syncLoadedCanvases` 只覆盖已加载画布；release 删除画布后当前画布正确。测试可用根文本变化与 stack 条目数验证。

- [ ] **Step 2: 跑测试确认失败**  
  Run: `cmake --build build/Desktop_Qt_6_5_3_MinGW_64_bit-Release --target mindmap_canvas_workspace_test`  
  Expected: 编译/测试失败。

- [ ] **Step 3: 实现 CanvasWorkspace 与视图收尾入口**  
  实现时确保 `QUndoStack::cleanChanged` 仅在状态真变化时转发 `canvasModifiedChanged`，释放画布不得把文档标脏。把源文件加入 CMake，并按现有缓存测试源列表添加测试。

- [ ] **Step 4: 跑测试确认通过**  
  Run: 构建并运行 `mindmap_canvas_workspace_test.exe`；同时运行既有 `mindmap_viewport_stability_test` 确认视图状态重置没有改变旧行为。

- [ ] **Step 5: 提交**  
  `git add CanvasWorkspace.h CanvasWorkspace.cpp MindMapView.h MindMapView.cpp tests/MindMapCanvasWorkspaceTest.cpp CMakeLists.txt; git commit -m "isolate runtime state per canvas"`

## Task 3: 主窗口接入文档与当前画布生命周期

**Files:**
- Modify: `MainWindow.h`, `MainWindow.cpp`
- Modify: `LeapHostBridge.h`, `LeapHostBridge.cpp`（给宿主桥增加切换当前指针的方法；不改 `LeapPluginApi.h` 中任何 vtable）
- Test: 手工回归 + 现有测试；若主窗口逻辑可抽纯函数则补到 `MindMapDocumentTest`

**Interfaces:**
- Consumes: `MindMapDocument`、`CanvasWorkspace`。
- Produces:
  - `MainWindow` 新增 `MindMapDocument* m_document` 和 `CanvasWorkspace* m_workspace`；`m_scene/m_view/m_undoStack/m_statusFileLabel` 的单一假设全部改为从当前画布/文档获取。
  - `bindCurrentCanvas()`：设置 `MindMapNode::setUndoStack(currentStack)`；把撤销/重做按钮、缩放显示和浮动编辑工具栏指向当前 view；调用 `m_pluginHost->setCurrentCanvas(scene, stack, view)`；刷新标题与脏点。运行时创建/切换后必须调用。
  - 避免所有 `m_scene` 使用点手工改：保留成员指针作为“当前画布指针”，在 `bindCurrentCanvas()` 同步；但生命周期、查找、切换必须经 workspace，不能直接 delete 它们。
  - `documentIsModified()`：返回 `m_document->isDirty()` 或任一已加载画布 stack 非 clean；任何 stack cleanChanged、画布增删改名复制、runtime 编辑保存后都要刷新标题脏点。
  - `syncLoadedCanvasesAndDocument()`：保存前调用 workspace 回写；保存成功后对所有已加载 stack `setClean()` 并 `m_document->markClean()`。

- [ ] **Step 1: 先接线再替换入口**  
  把视图容器改为 `CanvasWorkspace`（放进原 `contentRow`，替代裸 `m_view`）；构造时创建 `createNew()` 文档、`setDocument`、连接 `viewCreated` 到现有 view 信号（save/open/new、向导、缩放、选中、按钮状态），每次新 view 都连一次。不要在连接前假定 m_view 存在。

- [ ] **Step 2: 让编辑入口始终使用当前画布**  
  所有节点命令、格式化、图片/公式、排版、设置窗口、查找插件继续读当前 `m_scene/m_view/m_undoStack`；切换画布时调用 `bindCurrentCanvas()`。撤销/重做按钮和 Ctrl+Z/Ctrl+Y 绑定当前 stack；不能在旧 stack 上残留 enabled 状态或把旧画布操作作用到新画布。切换/删除前收尾交互由 workspace 负责。

- [ ] **Step 3: 替换文档生命周期 IO**  
  - `onNew`：按现有流程询问一次保存；新建一张带默认节点树的文档、清空运行时和路径、`bindCurrentCanvas()`、插件 `notifyDocumentLoaded(QString())`。
  - `performSave(path)`：先 `syncLoadedCanvasesAndDocument()`，再 `m_document->saveToFile(path)`；成功后所有 stack clean、文档 clean、设置文档路径、记录最近文件、删旧备份；失败保持 dirty 并弹现有错误。`onSaveAs` 成功后改文档路径，不依赖 view 路径。
  - `performOpen(path)`：先读成临时文档（此时不销毁旧文档），再按现有保存确认；成功替换文档与 workspace，失败/取消保留原文档。不要用 XML/JSON 单根 `loadFromFile` 的旧路径破坏多画布。
  - `performAutoBackup`：文档修改且路径非空时，`syncLoadedCanvasesAndDocument()` 后保存整个文档到现有备份路径。`askSaveChanges`、窗口标题、关闭提示改用文档路径和 `documentIsModified()`；关闭只询问一次。
  - 原 `onImport` 相关路径在本任务只确保编译（真正的导入改写放在 Task 5）。

- [ ] **Step 4: 插件与全局状态**  
  在 `LeapHostBridge` 增加 `setCurrentCanvas(QGraphicsScene*, QUndoStack*, MindMapView*)`，只更新桥内部指针；原有插件接口签名不变。画布切换后调用它；连接新 stack 的 `indexChanged` 到 `notifyDocumentChanged`，但仅当前画布变化应通知；clean 变化统一刷新文档脏状态。`documentToJson` 仍返回当前画布单根 JSON。

- [ ] **Step 5: 验证**  
  构建 `leap`，运行现有 document replace / serialization / viewport 测试；手工验证保存多画布、未加载画布保留、切换后撤销作用于当前画布、关闭只问一次、插件/设置仍操作当前画布。

- [ ] **Step 6: 提交**  
  `git add MainWindow.h MainWindow.cpp LeapHostBridge.h LeapHostBridge.cpp; git commit -m "run document lifecycle on multi-canvas workspace"`

## Task 4: CanvasBar 与五项画布操作

**Files:**
- Create: `CanvasBar.h`, `CanvasBar.cpp`
- Modify: `MainWindow.h`, `MainWindow.cpp`（`setupStatusBar`、主题、画布操作槽）
- Modify: `CMakeLists.txt`
- Test: create `tests/CanvasBarTest.cpp`（widget 测试）；画布操作语义已由 Task 1/2 测试覆盖

**Interfaces:**
- Consumes: Task 1 操作接口、Task 2 workspace、Task 3 主窗口绑定。
- Produces:
  ```cpp
  class CanvasBar : public QWidget {
  public:
      struct Item { QString id; QString name; };
      void setCanvasItems(const QVector<Item>& items, const QString& currentId);
      void beginRename(const QString& id);
      // signals
      void addRequested();
      void canvasActivated(const QString& id);
      void renameRequested(const QString& id, const QString& name);
      void duplicateRequested(const QString& id);
      void deleteRequested(const QString& id);
  };
  ```
- 布局：左侧 `+` 按钮，其后是 `QScrollArea` 中的画布按钮条；右侧由状态栏现有缩放控件占用，画布区 `stretch` 吸收空间并横向滚动。按钮显示存储名的截断文本，tooltip 完整名（当前画布 tooltip 可附文件路径）；当前按钮有选中态。
- 交互：单击按钮发 `canvasActivated`；双击进入内联 `QLineEdit`，Enter/失焦提交仅当非空且变化，Esc 取消；空名则由主窗口刷新回原名。右键按钮弹“重命名 / 复制画布 / 删除画布”；右键空白不弹。删除点击只发 `deleteRequested`，主窗口弹确认。
- 主窗口连接：新增→`m_document->addCanvas()`；切换→`workspace->activateCanvas(id)`；重命名→`renameCanvas`；复制→先回写源画布，再 `duplicateCanvas`；删除→确认后 `removeCanvas`，再释放对应 runtime。每次文档结构变化后刷新 bar，重新 `bindCurrentCanvas()`。画布操作不得 push 到任何节点的 `QUndoStack`。
- 底部原 `m_statusFileLabel` 删除，`updateDocumentStatus` 不再取文件名；只保留脏点/画布/缩放状态。不要保留隐藏重复标签。
- 主题：`applyTheme`/状态栏 QSS 给 CanvasBar 的按钮、当前态、输入框补明暗颜色；不再使用已删 `statusFile` 样式。

- [ ] **Step 1: 写失败 widget 测试**  
  用 3 张画布的 `CanvasBar` 验证：按钮数、当前高亮、`+` 发 addRequested、点击发正确 id、双击输入非空发 renameRequested、清空不发、Esc 不发、右键菜单存在且只对按钮触发、长名称时按钮区可滚动。运行 expected 失败。

- [ ] **Step 2: 实现 CanvasBar**  
  将新增源加入 CMake；测试按现有 Widgets 测试方式添加并设 offscreen。

- [ ] **Step 3: 接入状态栏并替换文件名区域**  
  删除 `m_statusFileLabel` 及相关 QSS/文本更新；把 CanvasBar 放到状态栏原左侧位置并保持 28px 高。主窗口完成五项操作和删除确认，删除最后一张按钮禁用或提示“至少保留一张画布”。复制前 `syncLoadedCanvases()` 确保源画布最新（若源可能非当前，Task 2 的 ensure/sync 接口负责）；副本运行时由懒加载从新 JSON 建立，不复制原 undo stack。

- [ ] **Step 4: 验证**  
  构建 `leap` 并跑 `mindmap_canvas_bar_test`；手工验证点击/双击/右键/删除最后一张/长名称滚动/明暗主题，确认底部没有文件名。

- [ ] **Step 5: 提交**  
  `git add CanvasBar.h CanvasBar.cpp MainWindow.h MainWindow.cpp CMakeLists.txt tests/CanvasBarTest.cpp; git commit -m "add canvas bar and core canvas actions"`

## Task 5: 导入追加画布、当前画布导出与插件回归

**Files:**
- Modify: `MainWindow.cpp`（`performImportMermaid`、`performImportOutline`、`replaceDocumentWithJson`、所有导出入口）
- Test: 扩展已有导入测试或 create `tests/MindMapCanvasImportTest.cpp`；导出以手工回归为主
- Modify: `CMakeLists.txt`（如需新测试目标）

**Interfaces:**
- Consumes: Task 1 文档添加画布/回写、Task 2 当前 canvas、Task 3 生命周期。
- Produces: 导入解析成功→追加画布并切换；解析失败不改文档也不弹保存询问。导出只取当前画布 root/scene。新增画布名为导入文件名（不含扩展名；空则“导入的画布”，重名用现有自动编号）；导入成功后保留当前文档路径，只置脏。若文档路径为空，保存时照常另存。不再为导入把已有 `.leap` 路径清空。
- 插件接口无需改动：Task 3 的桥切换已使 read/write/navigator/undo 作用于当前画布；本任务只补验证，若发现隐藏 scene 被写入则修复绑定。

- [ ] **Step 1: 写失败测试**  
  对纯逻辑/可测路径验证：已有文档追加导入后原画布不变、新画布内容等于解析 JSON、当前切换到新画布、文档变脏但路径不变；解析失败不改变画布列表。导出入口若易测，用两个不同根文本画布验证导出数据来自当前画布（如 Mermaid/Markdown 文本输出）；否则按 Step 3 手工检查并记录结果。

- [ ] **Step 2: 改写导入**  
  Mermaid 和 Markdown 两条路径共用“追加导入画布”辅助，不再在导入时覆盖当前 scene、不再清空旧 scene/undo stack、不再调用单文档替换。保留解析失败时的清楚错误提示。`replaceDocumentWithJson` 若只为插件保留则不能用于导入；如无其他用途，改窄名称或不在这条路径调用。更新/删除不再使用的 `setupDefaultTree` 单根构造路径（新的空根构造集中在文档模型）。

- [ ] **Step 3: 验证导出与插件**  
  分别导出 PNG/PDF/SVG/PPT/Mermaid/Markdown，确认只包含当前画布；切换另一画布再导出，确认内容随之变化。切画布后使用查找替换/插件编辑器验证只作用当前画布，旧的隐藏画布不变。构建并运行完整测试。

- [ ] **Step 4: 提交**  
  `git add MainWindow.cpp tests/... CMakeLists.txt; git commit -m "append imported maps as canvases and export active canvas"`

## Task 6: 完整回归与交付检查

**Files:**
- Modify: 仅修复发现的实现问题；不扩范围。
- Test: 运行全部 CTest。

- [ ] **Step 1: 构建并运行全部测试**  
  Run: `ctest --test-dir build/Desktop_Qt_6_5_3_MinGW_64_bit-Release --output-on-failure`  
  Expected: 全部通过；任何失败先定位问题，不跳过。

- [ ] **Step 2: 手工 UX 清单**  
  - 底部栏左侧有 `+`，其后每画布一个按钮；无原文件名显示；当前画布高亮；长名称可读、提示完整名。
  - 新建 3 张画布，分别编辑，切换后内容、缩放、滚动、撤销历史各自保留。
  - 复制画布后修改副本，原画布不变；删除当前画布后切到相邻画布；最后一张无法删除；确认对话框可取消。
  - 双击重命名、Esc/空名不破坏原名；右键空白不弹菜单。
  - 编辑节点/连线进行中切换画布不崩溃、不留链路虚线或旧选中。
  - 多画布保存重开（含活动画布）、旧版本文件打开、自动备份、关闭只询问一次。
  - Mermaid/Markdown 导入追加画布且原画布不变；六种导出均只出当前画布。
  - 明暗主题下画布栏可读；插件查找/编辑作用当前画布。

- [ ] **Step 3: 提交（如有修复）**  
  只提交多画布相关修复，不顺手改版本号或无关文件。
