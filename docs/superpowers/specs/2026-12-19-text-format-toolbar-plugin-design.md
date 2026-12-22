# 文字格式悬浮工具栏插件（设计）

## 背景与目标

要新增一个插件：启用后，在节点编辑时的悬浮编辑工具栏上增加：

- `A+`、`A-` 两个字号按钮；
- 一个文字颜色按钮，带下拉箭头，选色方式参考现有「高亮」按钮，使用 `QColorDialog`。

当前状态（2026-12-19，`main` 工作区）：

- 悬浮编辑工具栏由宿主内部的 `FloatingEditToolbar` 维护，按钮和信号都直接写在 `MainWindow` 中，插件拿不到它。
- 插件 API 已有 `LeapHost`、`LeapEventSink`、`LeapDocumentEditor`、`LeapDocumentWriter`、`LeapNavigator`、`LeapIndexedEditor`、`LeapCommandHost` 等接口，但没有「当前编辑文本块的选区 / 字符格式」能力。
- 宿主已有 `FormatTextCommand` 和 `QTextCursor` 的格式修改逻辑，可以复用，不需要修改文件格式。

所以功能**可行，但需要先扩展宿主接口**：新增 API 6 的可选接口，插件通过它操作当前编辑文本的字号/颜色，并向悬浮工具栏登记按钮。

## API 6：`LeapTextFormatHost`

按现有惯例，新能力做成独立可选接口，不改动已有接口的虚函数表。`LEAP_PLUGIN_API_VERSION` 从 5 升到 6，宿主继续接受 API 2~6 的插件。

```cpp
#define LEAP_TEXT_FORMAT_HOST_IID "com.xi2mu2.leap.textformathost/1.0"

struct LeapTextFormatButtonSpec {
    QString text;      // 按钮文字，例如 "A+"；dropdown 为 true 时留空
    QString tooltip;   // 悬停提示，也用作可访问名称
    bool dropdown = false; // true 时渲染为窄的向下箭头按钮
};

class LeapTextFormatHost {
public:
    virtual ~LeapTextFormatHost() = default;

    // 调整当前编辑文本选区或后续输入的字号；delta 为增量（pt）。
    // 宿主把结果限制在 [6, 96]，有选区时作用于整个选区。
    // 没有编辑中的文本时返回 false，文档不动。
    virtual bool adjustEditingFontPointSize(qreal delta) = 0;

    // 设置当前编辑文本选区或后续输入的文字颜色；有选区时作用于整个选区。
    // 颜色无效或没有编辑中的文本时返回 false，文档不动。
    virtual bool setEditingTextColor(const QColor& color) = 0;

    // 在悬浮编辑工具栏里追加一个按钮，显示在现有按钮之后、「完成」之前。
    // 返回的 QAction 归宿主所有，插件只 connect；返回 nullptr 表示失败。
    virtual QAction* addTextFormatToolbarButton(const LeapTextFormatButtonSpec& spec) = 0;

    // 设置按钮底部颜色条（文字颜色按钮用来显示当前颜色）。
    // color 无效时清除颜色条。action 不是本接口登记的就忽略。
    virtual void setTextFormatToolbarButtonColor(QAction* action, const QColor& color) = 0;
};
```

插件只在使用时通过 `dynamic_cast<LeapTextFormatHost*>(host)` 获取；宿主不支持时，插件在 `activate()` 返回 `false`，由插件列表显示原因，不影响其他插件。

## 插件行为

插件目录：`plugins/text_format/`，DLL：`leap_text_format_plugin.dll`，显示名：「文字格式」。

- 加载成功后向悬浮工具栏登记四个按钮，顺序为 `A+`、`A-`、文字颜色主按钮、颜色下拉箭头，都位于「完成」按钮之前。
- `A+` / `A-`：字号增量分别为 `+1pt` / `-1pt`，宿主限制在 6~96pt。
- 文字颜色：
  - 主按钮：把插件记住的当前颜色应用到选区或后续输入；
  - 下拉箭头：弹出 `QColorDialog`，取消不改动任何文字；确认后只更新记住的颜色和按钮底部颜色条，不立即套用到文字——与高亮按钮「主按钮应用、箭头选色」的分工一致；
  - 初始颜色取宿主的 `LeapHost::textColor()`（当前主题文字色）。
- 有选区时字号/颜色作用于整个选区；没有选区时作用于光标后续输入。
- 字号和颜色操作在选区上生效时走宿主撤销栈，一次点击对应一条 `FormatTextCommand`，能撤销、重做。没有选区、只改“后续输入格式”时与现有加粗/高亮按钮一样，不产生撤销条目。
- 字号基准取光标所在位置的字符格式字号；该格式没有显式字号时退回文本项当前字号。
- 插件不添加侧边栏按钮；悬浮工具栏只在编辑节点时显示，因此按钮也只在编辑时可见。
- 插件帮助文档/设置页不需要；启用和停用沿用现有插件机制（设置里关闭后重启生效）。
- 颜色状态只保存在本次运行中，不持久化（与现有高亮颜色的行为一致）。

## 宿主改动

1. `LeapPluginApi.h`：新增 `LeapTextFormatHost`、`LeapTextFormatButtonSpec`、IID，版本升到 6，并补版本注释。
2. 新增 `MindMapTextFormat.h/.cpp`：封装编辑文本的字号/颜色修改，避免把 `QTextCursor` / `FormatTextCommand` 细节写进插件桥接层。
   - 提供 `adjustFontPointSize`、`setTextColor` 两个函数；第三个参数是 `QGraphicsScene*`、`QUndoStack*`。
   - 无编辑文本时返回 `false`、不改文档。
   - 修改时保存旧 HTML、光标位置；有选区时合并字符格式，无选区时合并当前输入格式；旧新 HTML 不同且撤销栈存在时推入 `FormatTextCommand`，结束后把焦点还给文本项。
3. `LeapHostBridge`：实现 `LeapTextFormatHost`，把调用转发给 `MindMapTextFormat`。
4. `FloatingEditToolbar`：增加方法，把文字按钮或向下箭头按钮插入到「完成」按钮之前，并支持设置按钮底部颜色条。
5. `LeapHostBridge` 增加悬浮工具栏引用，在 `MainWindow::setupPlugins()` 里把 `m_floatingEditToolbar` 交给桥接层；点击登记过的按钮会触发对应的 `QAction::triggered`。
6. 插件登记的悬浮工具栏按钮算作界面入口，`PluginManager` 的「此插件没有界面入口」提示不应出现。
7. 不改动现有加粗、斜体、下划线、高亮按钮的行为；新建的格式 helper 只供新接口使用。

## 不改的部分

- 不改已有插件接口的签名、vtable 或必需接口。
- 不改文档 JSON/文件格式。
- 不改现有主工具栏、侧边栏和插件加载/启用机制。
- 不加画布内的临时字号/颜色控件，只在悬浮编辑工具栏加按钮。

## 验证

- 宿主 API 测试：非编辑状态返回 false 且不改文档、只改选区不改选区外字符、6~96 限制、颜色设置、撤销/重做、无效颜色、无选区时后续输入采用新格式。
- 工具栏登记测试：按钮在「完成」之前、点击按钮触发 `QAction`、箭头按钮样式、颜色条设置和清除、无悬浮工具栏时返回失败。
- 插件本身只做接线和弹窗，行为由宿主接口测试覆盖；构建后在真实 leap 中手动验证插件激活、按钮、选色和撤销。
- 手动验证：设置里关闭插件并重启后按钮消失；选色对话框取消不改动；主题切换后按钮可读；无侧边栏入口提示。

## 范围判断

这是宿主 API 6 的一次小扩展加一个新插件，不改文档模型。预计改 `LeapPluginApi.h`、`LeapHostBridge`、`FloatingEditToolbar`、`MainWindow`、`CMakeLists.txt`、`build_release.bat`、插件文档和测试；新增 `MindMapTextFormat` 与 `plugins/text_format/`。

> 当前工作区有大量未提交的窗口/主题重构改动（`MainWindow.cpp`、`FloatingEditToolbar.cpp` 等也在其中）。实现和提交本功能时只应包含本功能的改动，不能把这些既有改动一并提交或回退。
