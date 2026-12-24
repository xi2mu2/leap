#pragma once

#include "IconTextButton.h"
#include "MindMapDocument.h"
#include "MindMapIO.h"

#include <QWidget>
#include <QEvent>
#include <QResizeEvent>
#include <QShortcut>
#include <QStringList>

class QLabel;
class QHBoxLayout;
class QFrame;
class QToolButton;
class QScrollArea;
class QPushButton;
class QVBoxLayout;
class QGraphicsScene;
class QUndoStack;
class QTimer;
class QMenu;
class MindMapView;
class MindMapNode;
class MindMapDocument;
class CanvasWorkspace;
class CanvasBar;
class FloatingEditToolbar;
class NewUserGuideController;
class PluginManager;
class LeapHostBridge;
class WindowCaptionButton;
class LoadingOverlay;
class FocusExitButton;

namespace QWK {
class WidgetWindowAgent;
}

class MainWindow : public QWidget {
    Q_OBJECT
public:
    explicit MainWindow(QWidget* parent = nullptr);
    ~MainWindow() override;
    bool openFile(const QString& filePath);
    void openFileAtStartup(const QString& filePath);
    static QStringList recentFiles();
    static void addRecentFile(const QString& filePath);
    Q_INVOKABLE void startNewUserGuide();

    // 【新增】保存确认对话框的返回结果
    enum class SaveChoice { Saved, Discarded, Cancelled };

private slots:
    void onNew();
    void onSave();
    void onSaveAs();
    void onOpen();
    void onInsertImage();
    void onInsertFormula();
    void onExportPng();
    void onExportPdf();
    void onExportSvg();
    void onExportPpt();
    void onExportOutline();
    // 【新增】Mermaid 导入 / 导出
    void onImportMermaid();
    void onExportMermaid();
    // 【新增】Markdown 大纲导入
    void onImportOutline();
    void onHelp();
    void onAbout();
    void onBold();
    void onItalic();
    void onTextColor();
    // 【新增】对齐方式槽函数
    void onAlignLeft();
    void onAlignCenter();
    void onAlignRight();
    void onAlignJustify();
    // 【新增】高亮（背景色）槽函数
    void onHighlight();
    void onHighlightColorRequested();
    // 【新增】下划线槽函数
    void onUnderline();
    // 【新增】节点操作槽函数
    void onAddSibling();
    void onAddChild();
    // 【新增】为选中的多个节点创建概要
    void onAddSummary();
    // 【新增】为选中的节点创建关系连线（1 个=连线模式，2 个=直接双向连线）
    void onAddLink();
    // 【新增】按节点选中数量刷新连线按钮可用态（0/≥3 禁用，1/2 启用）
    void updateAddLinkButtonState();
    void onArrange();
    void onSettings();
    // 打开设置并直接停在某一页（插件侧边栏的「管理插件…」用这个）。
    // 按页 id 而不是下标：插页后下标会漂移，id 不会。
    void openSettingsAtPage(const QString& pageId);
protected:
    void closeEvent(QCloseEvent* event) override;
    void dragEnterEvent(QDragEnterEvent* event) override;
    void dropEvent(QDropEvent* event) override;

private:
    QColor m_highlightColor{255, 255, 0};
    void checkEULA();
    SaveChoice askSaveChanges();
    bool performSave(const QString& filePath);
    bool performOpen(const QString& filePath);
    // 把 Mermaid 文本解析成文档并替换当前场景（失败时保留原文档）
    bool performImportMermaid(const QString& filePath);
    // 把 Markdown 大纲解析成文档并替换当前场景（失败时保留原文档）
    bool performImportOutline(const QString& filePath);
    // 导出/导入时询问「是否保留图片」；返回 0 取消、1 仅文字、2 保留图片
    int askImageExportChoice(int imageCount, qint64 imageBytes, bool* remember);
    int askImageImportChoice(int imageCount, bool* remember);
    // 把一份导入格式的根节点 JSON 追加为当前文档的一张新画布并切过去（失败时保留原文档）。
    bool appendImportedCanvas(const QJsonObject& rootJson, const QString& sourceFileName,
                              const QStringList& warnings);
    // 交给 CanvasWorkspace 按需创建的每个画布视图接线（save/open/new、向导、缩放、选中、插件事件）。
    void onCanvasViewCreated(MindMapView* view);
    // 把 m_scene/m_view/m_undoStack 同步为当前画布，并刷新撤销按钮、缩放、插件桥、标题脏点。
    void bindCurrentCanvas();
    // 文档被替换（新建/打开/导入）后统一走这里：释放旧运行时、接管新文档并重新绑定当前画布。
    // 新文档当前画布应由 preloadCanvas() 预先建好（release 旧运行时不会丢弃它）。
    void replaceDocument(MindMapDocument* newDoc);
    // 加载浮层（主窗口画布区顶部）。加载期间锁定所有用户输入且不提供取消。
    void beginLoading(const QString& title, const QString& detail);
    void endLoading();
    // 记录进度文案里的“画布 N”：打开时是即将替换进来的文档，切换时是当前文档。
    void setLoadingContext(const MindMapDocument* document, const QString& canvasId);
    void setLoadingDetail(const QString& detail, bool determinate,
                          int current = 0, int total = 0);
    bool reportLoadingProgress(const MindMapIO::LoadProgress& progress);
    bool reportDocumentLoadingProgress(const MindMapDocument::LoadProgress& progress);
    void pumpLoadingUi();
    // 切换到指定画布；未加载的画布用浮层显示进度。失败时当前画布保持不变。
    bool activateCanvasWithOverlay(const QString& id, const QString& title);
    // 底部画布栏的五项操作（新建/切换/重命名/复制/删除），都不进入节点撤销栈。
    void onAddCanvas();
    void onActivateCanvas(const QString& id);
    void onRenameCanvas(const QString& id, const QString& name);
    void onDuplicateCanvas(const QString& id);
    void onDeleteCanvas(const QString& id);
    void onMoveCanvas(const QString& id, int targetIndex);
    // 把文档里每张画布的背景同步到对应已加载视图。
    void applyCanvasBackgroundToViews();
    // 专注模式：全屏并隐藏顶部/底部工具栏与插件侧边栏，右下角保留退出按钮。
    void enterFocusMode();
    void exitFocusMode();
    void positionFocusExitButton();
    void refreshFocusExitProximity();
    void refreshCanvasBar();
    bool documentIsModified() const;
    // 保存前把所有已加载画布序列化回文档；任一画布失败返回 false。
    bool syncLoadedCanvasesAndDocument();
    // 给指定视图套用当前主题（背景、滚动条、节点/连线颜色）；也会在每次新视图创建时调用。
    void applyCanvasViewTheme(MindMapView* view, bool dark);
    void performAutoBackup();
    bool shouldPromptForBackup(const QString& filePath) const;
    bool confirmBackupRestore(const QString& filePath, QString* pathToOpen);
    QString backupFilePathFor(const QString& filePath) const;
    bool deleteBackupForFile(const QString& filePath);
    MindMapNode* findRoot() const;
    void updateTitle();
    void setupToolbar();

    // 【优化】响应式工具栏
    void setupResponsiveToolbar();
    QHBoxLayout* m_toolbarLayout = nullptr;
    QToolButton* m_moreBtn = nullptr;

    // 【新增】插件系统：扫描 plugins/ 目录并激活插件
    void setupPlugins();
    // 左侧插件侧边栏：骨架在 setupToolbar() 里建好，插件按钮由 LeapHostBridge 填。
    void setupPluginSidebar();
    // 开关侧边栏（工具栏上的「插件」按钮和底部「管理插件…」都走这里）。
    void setPluginSidebarVisible(bool visible);
    // 侧边栏自身的配色（背景、边框、滚动条、分组标题）。
    // 插件分组是在 applyTheme() 之后才创建的，所以加载完插件要再刷一次。
    void applyPluginSidebarTheme(bool dark);
    // 侧边栏本体（固定宽度：可滚动区 + 底部常驻入口），没有插件时整体隐藏。
    QWidget* m_pluginSidebar = nullptr;
    // 把插件提供的导出器挂到「文件 → 导出」子菜单里（加载完插件后调用）。
    void appendPluginExporters();
    // 「文件 → 导出」子菜单（插件导出器追加到这里）。
    QMenu* m_exportSubMenu = nullptr;
    // 侧边栏里的滚动区。
    QScrollArea* m_pluginSidebarScroll = nullptr;
    // 侧边栏里真正容纳插件分组的容器，交给 LeapHostBridge。
    QWidget* m_pluginSidebarBody = nullptr;
    // 侧边栏根布局（分组追加到这里）。
    QVBoxLayout* m_pluginSidebarLayout = nullptr;
    // 工具栏上的「插件」开关按钮。
    IconTextButton* m_pluginToggleBtn = nullptr;
    bool m_pluginSidebarVisible = false;
    // 「文件」下拉菜单，提成成员后插件才能往里加菜单项
    QMenu* m_fileMenu = nullptr;
    PluginManager* m_pluginManager = nullptr;
    LeapHostBridge* m_pluginHost = nullptr;

    // 【优化】缩放指示器
    void updateZoomLabel();
    QLabel* m_zoomLabel = nullptr;

    // 主窗口自绘标题栏 / 底部状态栏
    void setupStatusBar();
    void updateDocumentStatus();
    void updateWindowChrome(bool dark);
    void updateMenuStyles(bool dark);
    void setWindowsTitleBarDark(bool dark);

    // 【优化】主题切换
    void applyTheme(bool dark);
    // 【新增】更新所有工具栏按钮样式
    void updateToolbarButtonStyles();
    // 【新增】更新编辑按钮显示状态
    void updateEditButtonsVisibility();
    void updateFloatingEditToolbar();
    // 把键盘焦点交回当前画布；有正在编辑的节点时保留文本编辑焦点。
    void focusCurrentCanvas();


    // 有关闭模态对话框/弹出菜单后延迟交回画布焦点的请求。
    bool m_canvasFocusPending = false;

    // 当前画布指针：生命周期由 CanvasWorkspace 管理，这里只是同步出来的只读视图。
    QGraphicsScene* m_scene = nullptr;
    MindMapView* m_view = nullptr;
    QUndoStack* m_undoStack = nullptr;
    // 文档与每画布运行时。m_document 可被新建/打开/导入整体替换。
    MindMapDocument* m_document = nullptr;
    CanvasWorkspace* m_workspace = nullptr;
    // 画布区顶部的加载浮层；加载期间 m_loading 为 true，所有交互入口据此拒绝重入。
    LoadingOverlay* m_loadingOverlay = nullptr;
    bool m_loading = false;
    QString m_loadingTitle;
    QString m_loadingCanvasLabel;
    qint64 m_loadingLastUiMs = 0;
    int m_loadingLastStage = -1;
    // 撤销/重做按钮只跟随当前画布的撤销栈；换栈时断开上一组连接，避免旧栈状态串台。
    QMetaObject::Connection m_undoCanUndoConnection;
    QMetaObject::Connection m_undoCanRedoConnection;
    // 上一次绑定/通知时的当前画布 id，用于只在画布真正切换时补发选中通知。
    QString m_boundCanvasId;
    // 文档替换（新建/打开/导入）过程中为 true：抑制 workspace 发来的"画布切换"
    // 插件通知，由替换流程在最后统一发 notifyDocumentLoaded。
    bool m_replacingDocument = false;
    // viewCreated 刚为本次切换新建了视图；currentCanvasChanged 消费它，避免对新视图
    // 的根默认选中与切换时的显式选中通知重复。
    bool m_newCanvasViewJustCreated = false;
    // 工具栏里的隐藏图片按钮，新视图创建后也要指向它，插件/节点选中刷新才有效。
    QPushButton* m_insertImageButton = nullptr;
    QTimer* m_autoBackupTimer = nullptr;

    // 窗口框架
    QWK::WidgetWindowAgent* m_windowAgent = nullptr;
    WindowCaptionButton* m_minimizeButton = nullptr;
    WindowCaptionButton* m_maximizeButton = nullptr;
    WindowCaptionButton* m_closeButton = nullptr;
    bool m_initialWindowPlacementApplied = false;

    // 【重构】工具栏相关
    QFrame* m_toolbar = nullptr;
    QFrame* m_statusBar = nullptr;
    QLabel* m_toolbarDirtyDot = nullptr;

    // 状态栏
    CanvasBar* m_canvasBar = nullptr;
    QToolButton* m_zoomOutBtn = nullptr;
    QToolButton* m_zoomInBtn = nullptr;
    QToolButton* m_focusBtn = nullptr;

    // 专注模式状态（不持久化）。
    FocusExitButton* m_focusExitButton = nullptr;
    QTimer* m_focusHoverTimer = nullptr;
    bool m_focusMode = false;
    bool m_focusWasMaximized = false;
    bool m_focusWasFullScreen = false;
    QRect m_focusNormalGeometry;

    // 【新增】节点操作按钮（始终显示，在公式按钮和编辑按钮之间）
    IconTextButton* m_addSiblingBtn = nullptr;
    IconTextButton* m_addChildBtn = nullptr;
    IconTextButton* m_addSummaryBtn = nullptr;
    // 【新增】关系连线按钮（0/≥3 个选中节点时禁用）
    IconTextButton* m_addLinkBtn = nullptr;
    // 【新增】全局快捷键
    QShortcut* m_insertImageShortcut = nullptr;
    QShortcut* m_insertFormulaShortcut = nullptr;
    QShortcut* m_arrangeShortcut = nullptr;
    QShortcut* m_addSummaryShortcut = nullptr;
    QShortcut* m_addLinkShortcut = nullptr;
    QShortcut* m_zoomInShortcut = nullptr;
    QShortcut* m_zoomOutShortcut = nullptr;
    QShortcut* m_settingsShortcut = nullptr;
    QShortcut* m_helpShortcut = nullptr;

    // 【修复】撤销/恢复按钮改为 IconTextButton，支持主题切换
    IconTextButton* m_undoBtn = nullptr;
    IconTextButton* m_redoBtn = nullptr;

    // 【修复】公式按钮指针，用于主题切换时更新图标颜色
    IconTextButton* m_formulaBtn = nullptr;
    FloatingEditToolbar* m_floatingEditToolbar = nullptr;
    NewUserGuideController* m_newUserGuide = nullptr;

protected:
    void showEvent(QShowEvent* event) override;
    void changeEvent(QEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;
    bool eventFilter(QObject* watched, QEvent* event) override;
};
