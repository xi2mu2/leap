# 画布背景设置（设计）

日期：2026-12-24

## 意图

用户希望在「设置 → 主题」里选择画布背景：内置背景（目前只有跟随主题的默认纯色）或上传一张自己的图片。背景图片只是主界面的装饰：不随视野滚动/缩放，不参与任何导出。背景按文档里的画布保存，并带一个「统一到所有画布」开关（默认开启）。

## 目标 / 非目标

目标：

- 「设置 → 主题」新增「画布背景」卡片：默认 / 图片两张卡片二选一、图片操作（重新裁剪、移除）、统一开关。
- 每张画布保存自己的背景；文档级保存“统一到所有画布”开关。
- 图片内嵌进 `.leap`，随文档迁移；不写应用数据目录，不依赖原始文件路径。
- 图片按“裁剪框内内容永远完整、不够时从原图向外扩展补满”的规则绘制在视图上，固定于窗口，不随视野移动；扩展后仍不够（原图边角用完）时露出主题底色。
- 所有导出（PNG/PDF/SVG/PPT/Markdown/Mermaid）都不包含背景图片，保持现状。
- 选择立即生效并落盘（文档置脏），「取消」时回滚到打开设置前的状态。

非目标：

- 不新增内置背景样式（只保留默认的跟随主题纯色）。
- 不给背景图片做缩放位置/模糊等调节。
- 不进入节点撤销栈；不持久化到 QSettings（背景属于文档）。
- 不处理动态 GIF/视频，不修改小地图。

## 约束与现状

- 画布背景目前由 `MainWindow::applyCanvasViewTheme()` 调用 `MindMapView::setBackgroundBrush(dark ? QColor(30,30,30) : Qt::white)` 设置，主题切换和新建视图时都会调用。
- 导出走 `QGraphicsScene::render()`（PNG/PDF/SVG）和 `MindMapPptExporter`（读场景图元），只渲染场景内容；视图上的 `drawBackground` 不会进入导出。
- 文档结构：`MindMapDocument` 保存 `QVector<CanvasData>`；`CanvasData` 含 `id/name/root`，节点 JSON 版本 `MindMapIO::CURRENT_VERSION = 13`。新增的画布级字段是可选的，不改变节点根 JSON，不提升节点版本号。
- 设置窗口：`MindMapSettingsDialog` 的「主题」页已在 `buildThemePage()` 搭建；主题切换即时生效，打开时记下 `m_committedMode`，取消时 `rollbackThemeMode()`。
- 多画布：`CanvasWorkspace` 懒加载画布，`loadedViews()` 遍历所有已加载视图；视图创建走 `MainWindow::onCanvasViewCreated()`，随后 `applyCanvasViewTheme()`。
- 文档脏状态：`MindMapDocument::isDirty()` 只覆盖画布列表级变更；节点编辑由撤销栈管理。标题和脏点由 `documentIsModified()` 合并。

## 方案

选用方案 A（已确认）：在视图层绘制。

- **A. 视图层 `drawBackground`**：`MindMapView` 覆盖 `drawBackground()`。有图片时先铺主题底色，再以视口坐标绘制缓存图（按下面的“绘制适配规则”），与场景变换解耦；没有图片时保持现有 `backgroundBrush` 行为。导出走场景渲染，天然不含背景。仅改视图层，多画布、小地图、浮动工具栏都不受影响。**采用。**
- B. 视图透明 + 背后固定控件：需要处理透明、刷新闪烁、事件穿透和堆叠，改动大且容易在滚动时抖动。不采用。
- C. 场景内固定图元：会进入场景 items，可能被框选、计入布局/小地图/itemsBoundingRect，导出还需特殊排除，脆弱。不采用。

## 数据模型

新增共享结构（放 `CanvasBackground.h`，由 `MindMapDocument` 与视图/设置窗口共用）：

```cpp
struct CanvasBackground {
    enum class Type { Default, Image };
    Type type = Type::Default;
    // 保存的是规范化后的完整图片，外加一个在原图坐标系里归一化的裁剪矩形
    // （x/y/w/h 取值 0..1，默认整张图）。之后在设置里“重新裁剪”不需要原文件。
    QString imageName;    // 原文件名，仅用于显示
    QString imageFormat;  // "png" 或 "jpg"
    QByteArray imageData; // 完整图片字节（PNG 或 JPEG，最长边 ≤ 2560）
    QRectF crop = QRectF(0, 0, 1, 1); // 归一化裁剪矩形；非法时按整张图处理
    bool isImage() const { return type == Type::Image && !imageData.isEmpty(); }
};
```

- `CanvasBackground::cropRect(const QSize& imageSize)` 之类的辅助把归一化矩形换算为像素矩形并夹到图片范围内。
- `CanvasData` 增加 `CanvasBackground background;`。
- `MindMapDocument` 增加：
  - `const CanvasBackground& canvasBackground(const QString& id) const`（未知 id 返回默认）
  - `bool setCanvasBackground(const QString& id, const CanvasBackground& bg)`（未知 id 返回 false；值不变返回 true 且不置脏；变化置脏）
  - `bool setBackgroundUnified(bool)`（变化置脏）
  - `bool backgroundUnified() const`（默认 true）
  - `bool applyBackgroundToAllCanvases(const CanvasBackground&)`（逐个置为同一背景，变化置脏）
  - 供取消回滚使用：`QVector<CanvasBackground> canvasBackgroundsSnapshot() const` 与 `bool restoreCanvasBackgrounds(const QVector<CanvasBackground>&)`（数量/id 顺序一致才恢复，置脏）。
- 序列化：每张画布的 JSON 增加可选键：
  - `"background": { "type": "default" }` 或 `{ "type": "image", "name": "...", "format": "png|jpg", "data": "<base64>", "crop": [x, y, w, h] }`（`crop` 缺省为 `[0,0,1,1]`，归一化坐标）
  - 文档根增加 `"backgroundUnified": true|false`（缺失时默认 true）。
  - 旧文件缺这些键 → 默认背景 + 统一开启；坏数据（type 未知、data 为空或 base64 解不出图）→ 忽略背景按默认处理，不导致打开失败；`crop` 非法（非 4 个数、w/h ≤ 0 或明显越界）→ 回退到整张图。裁剪窗口允许缩小到铺满尺寸的 25%，所以合法的 `crop` 可以超出 `[0,1]`（w/h 最大约为 4、x/y 可低至约 -3）。
- 不提升 `MindMapIO::CURRENT_VERSION`（节点根 JSON 未变）；测试中钉死 13 的断言保持不变。
- 新建画布（`addCanvas` / `appendCanvas`）：若文档 `backgroundUnified` 为真，继承“统一背景”（以创建时的当前画布背景为准，保证与全文档一致），否则用默认背景。由 MainWindow 在创建后套用并置脏，避免 Document 层依赖“当前画布”之外的状态。
- 复制画布：`duplicateCanvas()` 复制源画布的 `background`（不论统一开关）。
- 统一开关语义（已确认）：开 = 全文档统一。打开开关时立刻把当前画布背景应用到所有画布；之后选择背景覆盖全部画布；新建画布继承统一背景。关 = 只改当前画布；新建画布默认背景；复制画布沿用源背景。开关随文档保存，默认开启，不进撤销栈。

## 图片导入与裁剪窗口

- 入口：点击「图片」卡片，文件对话框过滤 `图片 (*.png *.jpg *.jpeg *.webp *.bmp)`。
- 读取用 `QImageReader`（按 EXIF 方向自动旋转如可用，建议 `setAutoTransform(true)`）；失败或尺寸非法给一条错误提示，不改变现状。
- 源文件上限 50 MB（防止误选巨大文件），超过直接提示拒绝。
- 缩放：若最长边 > 2560 像素，等比缩小到最长边 2560（`SmoothTransformation`）。
- 编码：图片含 alpha（`hasAlphaChannel()`）→ PNG；否则 JPEG（质量 88）；运行环境没有可用 JPEG 写入插件时退回 PNG，并记录实际格式 `imageFormat`（"png"）。生成新的 `imageData` 与 `imageFormat`。
- 读取 JPG/JPEG 依赖 Qt 的 JPEG 图片插件（`plugins/imageformats/qjpeg.dll`）：leap 的构建后部署命令必须把它复制到 `imageformats/`，否则只认 PNG；相关测试目标同样部署，保证测试覆盖 JPG 读取。
- 预检：解码失败或编码后为空则报错。
- `imageName` 取源文件名用于显示。
- 规范化后不直接使用，而是弹出裁剪窗口（新增 `CanvasBackgroundCropDialog`，放在 `CanvasBackgroundCropDialog.h/.cpp`）：
  - 裁剪框：固定大小、按当前主窗口**画布显示区域**的宽高比（`m_view->viewport()` 的宽高比，取打开设置前/当前的最终画布区域；模态设置窗不会改变它）居中放置；四周显示暗化遮罩。
  - 图片初始按“刚好铺满裁剪框”等比缩放并居中；裁剪框的宽高比取当前画布区域，所以此刻裁剪框内看到的构图就是当时画布上会看到的效果。
  - 交互：鼠标左键拖动图片位置；滚轮和滑块等比例缩放；最小缩放 = 刚好铺满裁剪框的 25%（可以小于裁剪框，此时框内原图之外的区域显示主题底色；图片居中不可拖动），最大缩放 400%；提供「重置」。图片可超出裁剪框，框外部分只是暗化显示，不进入结果。
  - 窗口底部「确定 / 取消」。取消不改任何文档内容；确定后计算图片在裁剪框内实际可见的源矩形，归一化后写入 `CanvasBackground::crop`。图片数据仍是完整规范化图，不单独裁掉字节。
  - 若当前没有可用视图（理论上不会发生），退化用 16:9 的裁剪框。
  - 在设置页中已有图片时再点「重新裁剪」可再次打开本窗口：初始位置/缩放由已保存的 `crop` 反推（用统一的换算公式，重新确定时结果尽量不变）。
  - 裁剪框宽高比只是当时画布区域的比例：主窗口大小、侧边栏或专注模式改变后，按下面的“绘制适配规则”处理——裁剪框内内容保持完整，不够的部分从原图向外扩展。

## 渲染（MindMapView）

- 新增成员：`CanvasBackground m_background;`、缓存 `QPixmap m_backgroundCache;`、`QSize m_backgroundCacheViewport;`、`qreal m_backgroundCacheDpr;`。
- 接口：
  - `void setCanvasBackground(const CanvasBackground& bg)`：值不变则 no-op；变化时更新、清缓存、`viewport()->update()`。
  - `const CanvasBackground& canvasBackground() const`。
  - `void invalidateBackgroundCache()`。
- `drawBackground(QPainter* painter, const QRectF& rect)`：
  - 无图片：沿用 `QGraphicsView::drawBackground()`（填充 `backgroundBrush`）。
  - 有图片：先 `painter->fillRect` 视口矩形为主题底色（浅色白 / 深色 `#1e1e1e`），再以视口坐标绘制缓存图：`painter->save(); painter->setWorldTransform(QTransform());`，目标矩形为 `(0,0,viewport()->size())`。
  - **绘制适配规则**（已确认）：裁剪框内容永远完整显示，不因窗口比例变化被裁掉；需要铺满时优先从原图向外扩展。设裁剪矩形像素尺寸为 `C`（完整图片尺寸为 `I`），视口尺寸为 `V`：
    - 缩放比 `s = min(V.w / C.w, V.h / C.h)`（裁剪框内容按 `s` 完整放进视口）。
    - 要显示的原图窗口尺寸 `W = (V.w / s, V.h / s)`，以裁剪框中心为中心，保证 `W` 包含 `C`（比例不同的一边会向外扩）。
    - 把 `W` 夹到图片范围内（放不下时居中贴边）；若 `W` 在某一维大于图片，该侧用主题底色补齐，不拉伸、不裁掉裁剪框内容。
    - 绘制：按 `s` 的比例把 `W` 画到视口（必要时以物理像素生成缓存图，`setDevicePixelRatio`），裁剪框中心保持居中。
    - 当视口比例与裁剪框比例一致时，这个规则退化为“原图 cover”：裁剪框铺满视口。裁剪框为整张图时等价于原先的整图 cover。
  - 缓存键包含背景图片版本（数据+crop）、视口物理尺寸和 DPR；`resizeEvent`、`setCanvasBackground`、DPR 改变时清缓存。隐藏的/未绘制的视图不生成缓存。
  - 小地图、浮动工具栏、节点均在其上层，不受影响；专注模式也照常显示背景图。
- 主题切换：`MainWindow::applyCanvasViewTheme()` 仍设置 `backgroundBrush`（默认底色），并确保每个视图持有各自的 `CanvasBackground`；图片背景不随主题改色，只影响底色与裁剪。
- 视图创建时：`MainWindow::onCanvasViewCreated()` 在 `applyCanvasViewTheme()` 之后调用 `view->setCanvasBackground(doc->canvasBackground(当前画布 id))`。
- 切换画布/任何视图刷新：`bindCurrentCanvas()` 之后或 `currentCanvasChanged` 时给当前视图同步背景（保证设置页修改后当前视图立即更新）。

## 设置页（主题页）

在 `buildThemePage()` 的「外观主题」卡片之后追加「画布背景」卡片，仍属主题页，不新增导航页：

- 两张等大的卡片二选一：`默认` 与 `图片`（`QToolButton`，112×104，与「外观主题」的主题卡片同一套 `themeCard` 外观：圆角、2px 边框、选中强调色），互斥。`默认` 的缩略图是一块跟随当前主题的纯色画布（浅色白 / 深色 #1e1e1e）；`图片` 卡片在没有图片时显示加号占位，已有图片时显示按 `crop` 绘制的缩略图（超出原图的区域露出画布主题底色）。
- `图片` 卡片没有图片时就是「选择图片」入口；已有图片时点击它重新选择图片。点击 `默认` 先确认再切换（已经是默认时不弹窗也不发信号）。
- 两张卡片下方常驻一行次要按钮：`重新裁剪`、`移除图片`（当前为默认背景时置灰，不隐藏，避免布局跳动）。这些按钮使用与设置窗口其它卡片一致的次要按钮样式（透明背景、悬停浅色底、与「保存色卡 / 删除色卡」同款），不是系统默认按钮外观。`移除图片` 等价于把当前画布背景设为默认（统一开启时同时作用于全部画布），移除前弹出确认；移除会丢弃图片数据。
- 选择图片的流程：选文件 → 规范化 → 裁剪窗口 → 确定后写入图片 + `crop`；重新裁剪只改 `crop`，不动图片字节。
- 一行 `统一到所有画布` 开关（`ToggleSwitch`，objectName `canvasBackgroundUnifiedToggle`），默认从文档读取；开关即时生效。开启前若文档内存在背景与当前画布不同的其它画布，先弹确认（默认按钮为「否」），取消则开关回到关闭状态且不发信号；所有画布背景已经一致时不弹窗。
- 提示文案（两短句）：统一开关下「开启后，当前背景会应用到所有画布。」；卡片底部「图片固定在窗口上，不随视野移动，也不参与导出；随文档保存。」
- 交互（即时）：选择内置/图片/移除或切换统一开关后立刻：
  1. 更新对话框内的两张卡片缩略图；
  2. 通知 MainWindow 应用并刷新画布、标题脏状态；
  3. 写回文档（文档置脏，等待用户保存）。
- 取消语义（已改为不回滚）：画布背景的改动即时生效并直接写入文档；设置窗口点「确定」「取消」或关闭窗口都不回退（只有主题模式按原逻辑回滚）。文档因背景修改而置脏，需要用户保存。
- 设为默认/移除图片前弹出确认（`QMessageBox::question`，默认按钮为「否」）；已经是默认背景时点「默认」不弹窗也不发信号。
- 对话框与 MainWindow 的通信：新增信号
  `void canvasBackgroundChanged(const QString& canvasId, const CanvasBackground& background, bool unifyToAll);`
  以及（用于统一开关单独切换时）`void backgroundUnificationChanged(bool unified);`
  或合并为一个信号由 MainWindow 按文档当前状态处理。更简单的做法：对话框构造时传入 `MindMapDocument*`（可空）读取当前画布背景；信号只携带“目标背景 + 是否统一”，MainWindow 调 `setCanvasBackground`/`applyBackgroundToAllCanvases`/`setBackgroundUnified` 并刷新视图与标题。取消回滚由 MainWindow 用快照完成。
  - 若对话框需要知道他处已经改过的文档状态（例如统一开关打开后所有画布都变了），直接向传入的文档查询，不缓存过期副本。设置页打开期间禁止从外部切画布（模态对话框 + 加载遮罩已保证），但确定/取消后一切以文档当前 `currentCanvasId` 为准。
- 对话框没有文档时（理论上不会发生）：卡片禁用或按默认展示。
- 布局宽度复用现有卡片/表单行（`addFormRow`），缩略图尺寸 88×54 与主题卡片一致；深色主题下样式与主题卡片一致。

## MainWindow 接线

- `openSettingsAtPage()` 打开设置窗口，传入 `m_document`；连接新信号到应用函数；`exec()` 结束后不做任何背景回滚（背景改动即时落盘）。同步逻辑抽在 `CanvasBackgroundController`（`applyAll` / `backgroundForNewCanvas`），`CanvasWorkspace::loadedViewEntries()` 提供画布 id 与视图的对应关系，便于单测。
- 新增 `applyCanvasBackgroundToViews()`：遍历 `m_workspace->loadedViews()`，按各自画布 id 从文档取背景并 `view->setCanvasBackground()`；当前视图的 `setCanvasBackground` 会触发重绘。
- `applyCanvasViewTheme()` 之后保留背景设置不被主题覆盖（背景数据只影响是否需要图片层，底色由 `backgroundBrush` 决定）。
- 新建/复制/删除画布后：新建/复制画布按上述规则获得背景并同步到新视图；删除画布无需特殊处理。统一开关开启时新建画布继承统一背景（在创建后立即设置并置脏）。
- 载入文档（`replaceDocument` / `setDocument` 之后）同步一次背景到当前视图；`bindCurrentCanvas()` 中也同步当前视图。
- 脏状态刷新沿用 `updateDocumentStatus()`/`updateTitle()`；背景修改只置 `MindMapDocument::m_dirty`，不碰撤销栈。

## 测试

- `MindMapDocument` 序列化测试：背景默认/图片往返；`crop` 归一化往返、缺省与非法值回退；缺失键默认；坏 base64/未知 type 按默认且不失败；`backgroundUnified` 默认/往返；复制画布带背景；删除/排序不丢背景。
- 裁剪窗口测试（离屏，直接对 `CanvasBackgroundCropDialog` 或抽出的换算函数）：初始位置/缩放使图片铺满裁剪框并居中；拖动后 `crop` 按预期变化；缩放边界（最小铺满、最大 400%）不越界；取消不改结果；已存 `crop` 重新打开再确定，结果保持一致（往返稳定）。
- `MindMapView` 渲染测试（离屏）：设置图片背景后 `grab()` 或渲染出的像素在空白区与默认背景不同；滚动/缩放后背景像素不变（取视口角落颜色）；调整窗口大小/比例后裁剪框内内容仍完整显示、视口被铺满（原图足够时无底色漏出，不够时底色可见且不拉伸）；导出 `scene->render()` 出来的图不含背景（与默认背景一致/相应区域仍是底色）。注意测试需可稳定判断颜色。
- 设置页/Demo 测试（可在 `MindMapSettingsDialog` 构造或 MainWindow 集成测试）：统一开关默认开；选择背景后所有画布背景一致；关闭后仅当前画布变化；新建画布继承/默认规则；重新裁剪只改 `crop`。
- 现有测试全绿；`cmake` 构建无新告警。

## 待实现者决定

- 缓存图的精确裁切实现（预缩放裁切 vs 绘制时源矩形裁切），只要满足上面的“绘制适配规则”。
- 裁剪窗口的交互细节（拖动灵敏度、滚轮步长、滑块样式、窗口尺寸），以及把 `crop` 反推为初始缩放/位置的精确换算（两向换算必须一致）。
- 视口比例与裁剪框比例差异极大（如超宽屏 vs 竖屏）时向外扩展的边界处理细节（贴边/居中/底色留边），按上述规则实现。
- 图片编码质量（JPEG 88）、最大源文件 50 MB 的具体常量位置。
- 缩略图生成的细节（用小尺寸 `QImage` 缩放）。
- 错误提示的文案与具体控件（`QMessageBox::warning` 即可）。
