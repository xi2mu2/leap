#include "MainWindow.h"
#include "UiColors.h"
#include "UiIcon.h"
#include "UiTheme.h"
#include "LeapVersion.h"
#include "WindowCaptionButton.h"
#include <QWKWidgets/widgetwindowagent.h>
#include <QQueue>
#include <functional>
#include <utility>

// UiColors 全局状态定义
bool UiColors::s_isDark = false;
#include "IconTextButton.h"
#include "MindMapView.h"
#include "MindMapNode.h"
#include "MindMapBlock.h"
#include "MindMapIO.h"
#include "MindMapDocument.h"
#include "CanvasWorkspace.h"
#include "CanvasBar.h"
#include "CanvasBackgroundController.h"
#include "FocusExitButton.h"
#include "LoadingOverlay.h"
#include "PerformanceMetrics.h"
#include "MindMapImageItem.h"
#include "MindMapFormulaDialog.h"
#include "MindMapCommands.h"
#include "MindMapRelationshipItem.h"
#include "MindMapPptExporter.h"
#include "MindMapMermaid.h"
#include "MindMapMarkdown.h"
#include "FloatingEditToolbar.h"
#include "MindMapSettingsDialog.h"
#include "NewUserGuide.h"
#include "PluginManager.h"
#include "LeapHostBridge.h"
#include <QGraphicsScene>
#include <QJsonObject>
#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QPushButton>
#include <QAction>
#include <QKeySequence>
#include <QUndoStack>
#include <QFileDialog>
#include <QMessageBox>
#include <QStandardPaths>
#include <QFileInfo>
#include <QSaveFile>
#include <QFile>
#include <QDir>
#include <QCryptographicHash>
#include <QDateTime>
#include <QEventLoop>
#include <QDebug>
#include <QToolButton>
#include <QAbstractButton>
#include <QMenu>
#include <QPainter>
#include <QImage>
#include <QBuffer>
#include <QPdfWriter>
#include <QPageSize>
#include <QSvgGenerator>
#include <QSettings>
#include <QSignalBlocker>
#include <QStyleHints>
#include <QApplication>
#include <QGuiApplication>
#include <QScreen>
#include <QWindow>
#include <QTimer>
#include <QDialog>
#include <QPlainTextEdit>
#include <QLabel>
#include <QCoreApplication>
#include <QCloseEvent>
#include <QDragEnterEvent>
#include <QDropEvent>
#include <QMimeData>
#include <QUrl>
#include <QFrame>
#include <QGridLayout>
#include <QScrollArea>
#include <QTextCursor>
#include <QTextCharFormat>
#include <QTextDocument>
#include <QTextBlock>
#include <QTextFragment>
#include <QProgressDialog>
#include <QColorDialog>
#include <QCheckBox>
#include <QCursor>
#include <QUndoCommand>
#include <QDesktopServices>

#ifdef Q_OS_WIN
#include <windows.h>
#include <dwmapi.h>
#ifndef DWMWA_USE_IMMERSIVE_DARK_MODE
#define DWMWA_USE_IMMERSIVE_DARK_MODE 20
#endif
#ifndef DWMWA_USE_IMMERSIVE_DARK_MODE_20H1
#define DWMWA_USE_IMMERSIVE_DARK_MODE_20H1 20
#endif
#ifndef DWMWA_USE_IMMERSIVE_DARK_MODE_22H2
#define DWMWA_USE_IMMERSIVE_DARK_MODE_22H2 38
#endif
#endif

static const QString AUTHOR_NAME = QString("刘羽林");
static const QString AUTHOR_EMAIL = QString("1022645285@qq.com");
static const QString AUTHOR_URL = QString("https://github.com/xi2mu2/leap");
static const QString ORG_NAME = QString("刘羽林");
static const QString APP_VERSION = QStringLiteral(LEAP_VERSION_DISPLAY);
static const QString RECENT_FILES_KEY = QString("recentFiles");
static const int MAX_RECENT_FILES = 10;
static const int AUTO_BACKUP_INTERVAL_MS = 120000;

class ApplyStylesCommand final : public QUndoCommand {
public:
    ApplyStylesCommand(MindMapNode* root, const MindMapLevelStyles& before,
                       const MindMapLevelStyles& after, std::function<void()> refresh)
        : m_root(root), m_before(before), m_after(after), m_refresh(std::move(refresh)) {
        setText(QStringLiteral("修改节点样式"));
    }
    void undo() override { if (m_root) m_root->applyLevelStyles(m_before); if (m_refresh) m_refresh(); }
    void redo() override { if (m_root) m_root->applyLevelStyles(m_after); if (m_refresh) m_refresh(); }
private:
    MindMapNode* m_root;
    MindMapLevelStyles m_before;
    MindMapLevelStyles m_after;
    std::function<void()> m_refresh;
};

// 「应用到所有画布」：一次撤销/重做让所有被修改的画布一起回退/重做。
// 命令只存画布 id 与样式快照，执行时按 id 找当前文档里的画布，删除过的画布自动跳过。
class ApplyStylesToAllCanvasesCommand final : public QUndoCommand {
public:
    struct Change {
        QString canvasId;
        MindMapLevelStyles before;
        MindMapLevelStyles after;
    };
    ApplyStylesToAllCanvasesCommand(QVector<Change> changes, bool previousDocumentDirty,
                                    std::function<bool(const QString&, const MindMapLevelStyles&)> apply,
                                    std::function<void(bool)> setDocumentDirty,
                                    std::function<void()> refresh)
        : m_changes(std::move(changes)), m_previousDocumentDirty(previousDocumentDirty),
          m_apply(std::move(apply)), m_setDocumentDirty(std::move(setDocumentDirty)),
          m_refresh(std::move(refresh)) {
        setText(QStringLiteral("将画布格式应用到所有画布"));
    }
    void undo() override {
        for (int i = m_changes.size() - 1; i >= 0; --i) {
            if (m_apply) m_apply(m_changes.at(i).canvasId, m_changes.at(i).before);
        }
        if (m_setDocumentDirty) m_setDocumentDirty(m_previousDocumentDirty);
        if (m_refresh) m_refresh();
    }
    void redo() override {
        for (const Change& change : m_changes) {
            if (m_apply) m_apply(change.canvasId, change.after);
        }
        if (m_setDocumentDirty) m_setDocumentDirty(true);
        if (m_refresh) m_refresh();
    }
private:
    QVector<Change> m_changes;
    bool m_previousDocumentDirty = false;
    std::function<bool(const QString&, const MindMapLevelStyles&)> m_apply;
    std::function<void(bool)> m_setDocumentDirty;
    std::function<void()> m_refresh;
};


static QString buildEulaText() {
    QStringList lines;
    lines << QString("leap 思维导图 以 GNU General Public License v3.0（GPL-3.0）发布。");
    lines << QString("");
    lines << QString("您享有以下自由：");
    lines << QString("   - 出于任何目的运行本软件；");
    lines << QString("   - 学习并修改本软件的源代码；");
    lines << QString("   - 复制并分发本软件的副本；");
    lines << QString("   - 分发您修改后的版本。");
    lines << QString("");
    lines << QString("分发本软件或其衍生作品时，您必须：");
    lines << QString("   - 同样以 GPL-3.0 许可并开放源代码；");
    lines << QString("   - 保留原有的著作权声明和许可证声明；");
    lines << QString("   - 向接收者提供完整的许可证文本（详见 LICENSE 文件）。");
    lines << QString("");
    lines << QString("本软件按\"原样\"提供，不附带任何担保。完整条款见 LICENSE 文件，");
    lines << QString("或访问 https://www.gnu.org/licenses/gpl-3.0.html");
    lines << QString("");
    lines << QString("如需在闭源商业产品中使用本软件，请联系 %1 获取商业授权。").arg(AUTHOR_EMAIL);
    lines << QString("");
    lines << QString("版权所有 (c) 2026 %1").arg(AUTHOR_NAME);
    lines << QString("");
    lines << QString("点击\"同意\"继续使用。");
    return lines.join(QString("\n"));
}

static QString buildAboutText() {
    QString urlLine;
    if (!AUTHOR_URL.isEmpty()) {
        urlLine = QString("<p><b>项目主页：</b>%1</p>").arg(AUTHOR_URL);
    }
    return QString(
               "<h2>leap 思维导图 %1</h2>"
               "<p>一个简洁、高效的思维导图工具</p>"
               "<hr>"
               "<p><b>作者：</b>%2</p>"
               "<p><b>联系方式：</b>%3</p>"
               "%4"
               "<hr>"
               "<p>版权所有 &copy; 2026 %2，以 GPL-3.0 发布。</p>"
               "<p>本软件是自由软件，你可以在 GPL-3.0 条款下使用、修改和分发。</p>"
               "<p>完整条款见随附的 LICENSE 文件。</p>"
               "<hr>"
               "<p>本软件按\"原样\"提供，不作任何明示或暗示的担保。</p>"
               ).arg(APP_VERSION, AUTHOR_NAME, AUTHOR_EMAIL, urlLine);
}

// 【新增】创建垂直分隔线（支持主题色）
static QFrame* createVSeparator() {
    QFrame* line = new QFrame();
    line->setFrameShape(QFrame::VLine);
    line->setFrameShadow(QFrame::Plain);
    line->setFixedHeight(22);
    return line;
}

// 【新增】更新分隔线颜色
static void updateSeparatorStyle(QFrame* line) {
    if (!line) return;
    QString color = UiColors::isDarkMode() ? "#444444" : "#e2e8f0";
    line->setStyleSheet(QString("color: %1;").arg(color));
}

static QRectF subtreeSceneRect(MindMapNode* node) {
    if (!node) return QRectF();

    QRectF result = node->mapRectToScene(node->boundingRect());
    if (node->isExpanded()) {
        for (auto* child : node->childNodes()) {
            result = result.united(subtreeSceneRect(child));
        }
    }
    return result;
}

MainWindow::MainWindow(QWidget* parent)
    : QWidget(parent) {

    // 只有用户主动关闭系统标题栏时才启用 QWindowKit。默认保留系统标题栏，
    // 避免不熟悉自绘标题栏的用户失去系统原生的拖动、吸附和多显示器行为。
    if (QSettings().value(QStringLiteral("framelessWindow"), false).toBool()) {
        m_windowAgent = new QWK::WidgetWindowAgent(this);
        m_windowAgent->setup(this);
    }

    // 向导控制器要在视图创建前存在：每个画布视图创建时都要接一次向导信号。
    m_newUserGuide = new NewUserGuideController(this, this);

    // 文档与每画布运行时先于工具栏建立：setupToolbar() 需要当前画布视图存在，
    // 而撤销/重做按钮和快捷键都在 setupToolbar() 里创建，然后由 bindCurrentCanvas()
    // 绑定到当前撤销栈。初始文档与旧 onNew() 一样是带默认节点树的未命名文档。
    m_document = new MindMapDocument(MindMapDocument::createNew());
    m_workspace = new CanvasWorkspace(this);
    connect(m_workspace, &CanvasWorkspace::viewCreated, this, &MainWindow::onCanvasViewCreated);
    connect(m_workspace, &CanvasWorkspace::currentCanvasChanged, this, [this](const QString&) {
        // 旧绑定 id 与文档/工作区新当前 id 不同 = 真正的画布切换（不是重复绑定）。
        const bool canvasChanged = (m_boundCanvasId != m_document->currentCanvasId());
        // 新视图的默认根选中会经 nodeSelectionChanged（零延时合并）单独通知插件，
        // 这里就不重复发一次 selectionChanged。
        const bool newView = m_newCanvasViewJustCreated;
        m_newCanvasViewJustCreated = false;
        bindCurrentCanvas();
        // 画布切换属于"当前文档内容范围变了"：通知插件重新读取当前画布，但不伪装成
        // 打开文件（不发 documentLoaded）。文档替换由 replaceDocument() 抑制，等调用方
        // 明确发 documentLoaded 或导入通知。
        if (canvasChanged && !m_replacingDocument && m_pluginHost) {
            m_pluginHost->notifyDocumentChanged();
            if (!newView) {
                m_pluginHost->notifySelectionChanged(m_view && m_view->selectedNodeCount() > 0);
            }
        }
    });
    connect(m_workspace, &CanvasWorkspace::canvasModifiedChanged, this, [this](const QString&, bool) {
        // 任一已加载画布 clean 状态变化都要刷新文档级脏点/标题。
        updateTitle();
    });
    // setDocument() 会同步创建初始视图并发 viewCreated/currentCanvasChanged；
    // 连接必须在这之前完成（见上）。
    m_workspace->setDocument(m_document);

    // ========== 主布局：垂直排列，零边距 ==========
    QVBoxLayout* mainLayout = new QVBoxLayout(this);
    mainLayout->setContentsMargins(0, 0, 0, 0);
    mainLayout->setSpacing(0);

    setupToolbar();

    // ========== 组装主布局 ==========
    setupPluginSidebar();
    mainLayout->addWidget(m_toolbar);
    {
        // 侧边栏与画布并排：侧边栏是兄弟控件而不是悬浮层，
        // 这样不会遮住节点，也不需要手算它的位置。
        auto* contentRow = new QHBoxLayout();
        contentRow->setContentsMargins(0, 0, 0, 0);
        contentRow->setSpacing(0);
        contentRow->addWidget(m_pluginSidebar);
        contentRow->addWidget(m_workspace, 1);
        mainLayout->addLayout(contentRow, 1);
    }
    setupStatusBar();
    mainLayout->addWidget(m_statusBar);
    setLayout(mainLayout);

    // 加载浮层只盖住画布区（工具栏/状态栏/侧边栏仍可见），由本类按加载状态控制。
    m_loadingOverlay = new LoadingOverlay(m_workspace);
    qApp->installEventFilter(this);

    // 专注模式的退出按钮：挂在窗口上而不是状态栏里，状态栏隐藏后仍能显示。
    m_focusExitButton = new FocusExitButton(this);
    m_focusExitButton->hide();
    connect(m_focusExitButton, &FocusExitButton::exitRequested, this, &MainWindow::exitFocusMode);
    m_focusHoverTimer = new QTimer(this);
    m_focusHoverTimer->setInterval(50);
    connect(m_focusHoverTimer, &QTimer::timeout, this, &MainWindow::refreshFocusExitProximity);

    m_floatingEditToolbar = new FloatingEditToolbar(this);
    connect(m_floatingEditToolbar, &FloatingEditToolbar::boldRequested, this, &MainWindow::onBold);
    connect(m_floatingEditToolbar, &FloatingEditToolbar::italicRequested, this, &MainWindow::onItalic);
    connect(m_floatingEditToolbar, &FloatingEditToolbar::underlineRequested, this, &MainWindow::onUnderline);
    connect(m_floatingEditToolbar, &FloatingEditToolbar::highlightRequested, this, &MainWindow::onHighlight);
    connect(m_floatingEditToolbar, &FloatingEditToolbar::alignLeftRequested, this, &MainWindow::onAlignLeft);
    connect(m_floatingEditToolbar, &FloatingEditToolbar::alignRightRequested, this, &MainWindow::onAlignRight);
    connect(m_floatingEditToolbar, &FloatingEditToolbar::doneRequested, this, [this]() {
        if (auto* editingNode = MindMapNode::findEditingNode(m_scene)) {
            editingNode->finishEdit();
        }
        focusCurrentCanvas();
    });
    connect(m_floatingEditToolbar, &FloatingEditToolbar::highlightColorRequested, this, [this]() {
        onHighlightColorRequested();
        focusCurrentCanvas();
    });
    // 悬浮格式条由键盘触发时，同样在动作结束后回到画布/编辑文本。
    for (auto signal : {&FloatingEditToolbar::boldRequested, &FloatingEditToolbar::italicRequested,
                        &FloatingEditToolbar::underlineRequested, &FloatingEditToolbar::highlightRequested,
                        &FloatingEditToolbar::alignLeftRequested,
                        &FloatingEditToolbar::alignRightRequested}) {
        connect(m_floatingEditToolbar, signal, this, [this]() { focusCurrentCanvas(); });
    }

    setAcceptDrops(true);

    checkEULA();

    // 默认窗口铺满主屏工作区。窗口外框的最终尺寸会在首次显示后扣除
    // 系统标题栏/边框再确定，见 showEvent()；这里先给一个与工作区一致的初值。
    if (const QScreen* screen = QGuiApplication::primaryScreen()) {
        const QRect workArea = screen->availableGeometry();
        resize(workArea.width(), workArea.height());
        move(workArea.left(), workArea.top());
    } else {
        resize(1400, 900);
    }
    // 初始文档与工作区已在 setupToolbar() 之前创建并绑定了首个视图；
    // 这里不再调用 onNew()（那会再弹一次默认文档或触发保存询问），只把
    // 工具栏创建后才存在的按钮/桥接状态重新绑定一次。
    bindCurrentCanvas();
    if (m_view) {
        m_view->updateInsertImageButtonState();
        m_view->setFocus();
    }

    // 【优化】初始化响应式工具栏
    setupResponsiveToolbar();

    // 【修复】统一初始化所有 IconTextButton 的样式
    updateToolbarButtonStyles();
    // 【新增】注册全局快捷键（即使焦点在 QGraphicsTextItem 上也能触发）
    m_insertImageShortcut = new QShortcut(QKeySequence("Ctrl+Shift+I"), this);
    m_insertFormulaShortcut = new QShortcut(QKeySequence("Ctrl+Shift+F"), this);
    connect(m_insertImageShortcut, &QShortcut::activated, this, [this]() {
        onInsertImage();
        focusCurrentCanvas();
    });
    connect(m_insertFormulaShortcut, &QShortcut::activated, this, [this]() {
        onInsertFormula();
        focusCurrentCanvas();
    });

    // 【新增】整理布局快捷键
    m_arrangeShortcut = new QShortcut(QKeySequence("Ctrl+Shift+A"), this);
    connect(m_arrangeShortcut, &QShortcut::activated, this, [this]() {
        onArrange();
        focusCurrentCanvas();
    });

    // 概要 / 连线快捷键：走与工具栏按钮相同的处理函数，单选/多选规则一致。
    m_addSummaryShortcut = new QShortcut(QKeySequence(QStringLiteral("Ctrl+Shift+S")), this);
    m_addSummaryShortcut->setObjectName(QStringLiteral("shortcutAddSummary"));
    connect(m_addSummaryShortcut, &QShortcut::activated, this, [this]() {
        onAddSummary();
        focusCurrentCanvas();
    });

    m_addLinkShortcut = new QShortcut(QKeySequence(QStringLiteral("Ctrl+Shift+L")), this);
    m_addLinkShortcut->setObjectName(QStringLiteral("shortcutAddLink"));
    connect(m_addLinkShortcut, &QShortcut::activated, this, [this]() {
        onAddLink();
        focusCurrentCanvas();
    });

    // 缩放快捷键：与状态栏按钮同样的 10% 步长。
    m_zoomInShortcut = new QShortcut(QKeySequence(Qt::CTRL | Qt::Key_Equal), this);
    m_zoomInShortcut->setObjectName(QStringLiteral("shortcutZoomIn"));
    connect(m_zoomInShortcut, &QShortcut::activated, this, [this]() {
        if (!m_view) return;
        m_view->setZoomPercent(m_view->zoomPercent() + 10);
        focusCurrentCanvas();
    });

    m_zoomOutShortcut = new QShortcut(QKeySequence(Qt::CTRL | Qt::Key_Minus), this);
    m_zoomOutShortcut->setObjectName(QStringLiteral("shortcutZoomOut"));
    connect(m_zoomOutShortcut, &QShortcut::activated, this, [this]() {
        if (!m_view) return;
        m_view->setZoomPercent(m_view->zoomPercent() - 10);
        focusCurrentCanvas();
    });

    // 设置 / 帮助：与工具栏右侧按钮一致。
    m_settingsShortcut = new QShortcut(QKeySequence(Qt::CTRL | Qt::Key_Comma), this);
    m_settingsShortcut->setObjectName(QStringLiteral("shortcutSettings"));
    connect(m_settingsShortcut, &QShortcut::activated, this, [this]() {
        onSettings();
        focusCurrentCanvas();
    });

    m_helpShortcut = new QShortcut(QKeySequence(Qt::Key_F1), this);
    m_helpShortcut->setObjectName(QStringLiteral("shortcutHelp"));
    connect(m_helpShortcut, &QShortcut::activated, this, [this]() {
        onHelp();
        focusCurrentCanvas();
    });

    updateZoomLabel();
    // 主题以 themeMode 为准（light / dark / system）；没有该键时回退旧的 darkTheme 布尔。
    QSettings startupSettings;
    const QString savedThemeMode = startupSettings.value(QStringLiteral("themeMode")).toString();
    bool savedDarkTheme = startupSettings.value(QStringLiteral("darkTheme"), false).toBool();
    if (savedThemeMode == QLatin1String("system")) {
        savedDarkTheme = QGuiApplication::styleHints()->colorScheme() == Qt::ColorScheme::Dark;
    } else if (savedThemeMode == QLatin1String("light") || savedThemeMode == QLatin1String("dark")) {
        savedDarkTheme = savedThemeMode == QLatin1String("dark");
    }
    UiColors::setDarkMode(savedDarkTheme);
    applyTheme(savedDarkTheme);

    // 【新增】插件必须在主题确定之后加载：插件按钮创建时就要拿到正确配色。
    setupPlugins();

    // “跟随系统”时，系统明暗在运行中变化也要生效。
    if (QStyleHints* hints = QGuiApplication::styleHints()) {
        connect(hints, &QStyleHints::colorSchemeChanged, this, [this](Qt::ColorScheme) {
            QSettings settings;
            if (settings.value(QStringLiteral("themeMode")).toString() != QLatin1String("system"))
                return;
            const bool dark = QGuiApplication::styleHints()->colorScheme() == Qt::ColorScheme::Dark;
            UiColors::setDarkMode(dark);
            applyTheme(dark);
        });
    }

    // 每个视图创建时都会接 zoomChanged（onCanvasViewCreated），这里不再单独连接初始视图。

    // 【优化】定时检测编辑状态，切换编辑按钮显示
    m_autoBackupTimer = new QTimer(this);
    m_autoBackupTimer->setInterval(AUTO_BACKUP_INTERVAL_MS);
    connect(m_autoBackupTimer, &QTimer::timeout, this, &MainWindow::performAutoBackup);
    m_autoBackupTimer->start();

    QTimer* editCheckTimer = new QTimer(this);
    editCheckTimer->setInterval(100);
    connect(editCheckTimer, &QTimer::timeout, this, &MainWindow::updateEditButtonsVisibility);
    editCheckTimer->start();
}

void MainWindow::setupToolbar() {
    m_toolbar = new QFrame(this);
    m_toolbar->setObjectName(QStringLiteral("commandBar"));
    m_toolbar->setAccessibleName(QStringLiteral("主工具栏"));
    m_toolbar->setFixedHeight(48);

    m_toolbarLayout = new QHBoxLayout(m_toolbar);
    m_toolbarLayout->setContentsMargins(10, 0, m_windowAgent ? 0 : 10, 0);
    m_toolbarLayout->setSpacing(3);

    // 未保存指示固定占位：圆点隐藏时槽位仍保留，按钮不会左右跳动。
    auto* dirtyIndicatorSlot = new QWidget(m_toolbar);
    dirtyIndicatorSlot->setFixedWidth(16);
    dirtyIndicatorSlot->setAttribute(Qt::WA_TransparentForMouseEvents, true);
    auto* dirtyIndicatorLayout = new QHBoxLayout(dirtyIndicatorSlot);
    dirtyIndicatorLayout->setContentsMargins(0, 0, 0, 0);
    m_toolbarDirtyDot = new QLabel(dirtyIndicatorSlot);
    m_toolbarDirtyDot->setFixedSize(8, 8);
    m_toolbarDirtyDot->setAttribute(Qt::WA_TransparentForMouseEvents, true);
    m_toolbarDirtyDot->setToolTip(QStringLiteral("有未保存的更改"));
    m_toolbarDirtyDot->setAccessibleName(QStringLiteral("有未保存的更改"));
    dirtyIndicatorLayout->addWidget(m_toolbarDirtyDot, 0, Qt::AlignCenter);
    m_toolbarLayout->addWidget(dirtyIndicatorSlot);

    auto addSeparator = [this]() {
        QFrame* separator = createVSeparator();
        m_toolbarLayout->addWidget(separator);
        return separator;
    };

    // 菜单动作执行完（包括模态对话框关闭）后把焦点交回画布；
    // 否则键盘打开菜单再触发动作时，焦点会停留在工具栏按钮上。
    auto addMenuAction = [this](QMenu* menu, const QString& text, auto method) {
        QAction* action = menu->addAction(text);
        connect(action, &QAction::triggered, this, [this, method]() {
            (this->*method)();
            focusCurrentCanvas();
        });
        return action;
    };

    // 文件菜单。它现在也是自绘标题栏中的第一个入口。
    IconTextButton* fileBtn = new IconTextButton(QStringLiteral("file"), QStringLiteral("文件"));
    fileBtn->setToolTip(QStringLiteral("文件菜单"));
    fileBtn->setPopupMode(QToolButton::InstantPopup);

    QMenu* fileMenu = new QMenu(fileBtn);
    m_fileMenu = fileMenu;
    addMenuAction(fileMenu, QStringLiteral("新建"), &MainWindow::onNew);
    addMenuAction(fileMenu, QStringLiteral("打开"), &MainWindow::onOpen);
    addMenuAction(fileMenu, QStringLiteral("另存为"), &MainWindow::onSaveAs);
    fileMenu->addSeparator();
    QMenu* exportSubMenu = fileMenu->addMenu(QStringLiteral("导出"));
    m_exportSubMenu = exportSubMenu;
    addMenuAction(exportSubMenu, QStringLiteral("导出 PNG"), &MainWindow::onExportPng);
    addMenuAction(exportSubMenu, QStringLiteral("导出 PDF"), &MainWindow::onExportPdf);
    addMenuAction(exportSubMenu, QStringLiteral("导出 SVG"), &MainWindow::onExportSvg);
    addMenuAction(exportSubMenu, QStringLiteral("导出 PPT"), &MainWindow::onExportPpt);
    addMenuAction(exportSubMenu, QStringLiteral("导出大纲"), &MainWindow::onExportOutline);
    addMenuAction(exportSubMenu, QStringLiteral("导出 Mermaid"), &MainWindow::onExportMermaid);
    QMenu* importSubMenu = fileMenu->addMenu(QStringLiteral("导入"));
    importSubMenu->setToolTipsVisible(true);
    addMenuAction(importSubMenu, QStringLiteral("Mermaid"), &MainWindow::onImportMermaid);
    addMenuAction(importSubMenu, QStringLiteral("大纲(.md)"), &MainWindow::onImportOutline);
    connect(fileMenu, &QMenu::aboutToHide, this, [this]() {
        // 取消菜单或菜单由键盘打开后关闭；等菜单完全隐藏后再交回画布，
        // 此时 activePopupWidget() 已经清空，不会误判为仍有弹层。
        QTimer::singleShot(0, this, [this]() {
            if (isActiveWindow()) focusCurrentCanvas();
        });
    });
    fileBtn->setMenu(fileMenu);
    m_toolbarLayout->addWidget(fileBtn);

    IconTextButton* saveBtn = new IconTextButton(QStringLiteral("save"), QStringLiteral("保存"));
    saveBtn->setToolTip(QStringLiteral("保存 (Ctrl+S)"));
    connect(saveBtn, &QToolButton::clicked, this, [this]() {
        onSave();
        focusCurrentCanvas();
    });
    m_toolbarLayout->addWidget(saveBtn);

    addSeparator();

    m_undoBtn = new IconTextButton(QStringLiteral("undo"), QStringLiteral("撤销"));
    m_redoBtn = new IconTextButton(QStringLiteral("redo"), QStringLiteral("恢复"));
    m_undoBtn->setToolTip(QStringLiteral("撤销 (Ctrl+Z)"));
    m_redoBtn->setToolTip(QStringLiteral("恢复 (Ctrl+Y)"));
    m_undoBtn->setEnabled(false);
    m_redoBtn->setEnabled(false);
    // 撤销/重做按钮与快捷键始终作用于"当前画布"的撤销栈。真正的栈连接在
    // bindCurrentCanvas() 里建立/断开，这里只留长生命周期分发器，避免切换画布后
    // 旧栈的 canUndoChanged/enabled 状态残留。
    connect(m_undoBtn, &QToolButton::clicked, this, [this]() {
        if (m_undoStack) m_undoStack->undo();
        focusCurrentCanvas();
    });
    connect(m_redoBtn, &QToolButton::clicked, this, [this]() {
        if (m_undoStack) m_undoStack->redo();
        focusCurrentCanvas();
    });

    auto* undoShortcut = new QShortcut(QKeySequence(QStringLiteral("Ctrl+Z")), this);
    auto* redoShortcut = new QShortcut(QKeySequence(QStringLiteral("Ctrl+Y")), this);
    undoShortcut->setContext(Qt::ApplicationShortcut);
    redoShortcut->setContext(Qt::ApplicationShortcut);
    connect(undoShortcut, &QShortcut::activated, this, [this]() {
        if (!m_undoStack || !m_undoStack->canUndo()) return;
        m_undoStack->undo();
        if (m_view) m_view->setFocus();
    });
    connect(redoShortcut, &QShortcut::activated, this, [this]() {
        if (!m_undoStack || !m_undoStack->canRedo()) return;
        m_undoStack->redo();
        if (m_view) m_view->setFocus();
    });

    m_toolbarLayout->addWidget(m_undoBtn);
    m_toolbarLayout->addWidget(m_redoBtn);

    addSeparator();

    IconTextButton* insertImgBtn = new IconTextButton(QStringLiteral("image"), QStringLiteral("图片"));
    m_formulaBtn = new IconTextButton(QStringLiteral("formula"), QStringLiteral("公式"));
    insertImgBtn->setToolTip(QStringLiteral("插入图片 (Ctrl+Shift+I)"));
    m_formulaBtn->setToolTip(QStringLiteral("插入公式 (Ctrl+Shift+F)"));

    QPushButton* hiddenImgBtn = new QPushButton(this);
    hiddenImgBtn->hide();
    m_insertImageButton = hiddenImgBtn;
    if (m_view) m_view->setInsertImageButton(hiddenImgBtn);

    connect(insertImgBtn, &QToolButton::clicked, this, [this]() {
        onInsertImage();
        focusCurrentCanvas();
    });
    connect(m_formulaBtn, &QToolButton::clicked, this, [this]() {
        onInsertFormula();
        focusCurrentCanvas();
    });

    m_toolbarLayout->addWidget(insertImgBtn);
    m_toolbarLayout->addWidget(m_formulaBtn);

    addSeparator();

    m_addSiblingBtn = new IconTextButton(QStringLiteral("sibling"), QStringLiteral("同级"));
    m_addChildBtn = new IconTextButton(QStringLiteral("child"), QStringLiteral("子节点"));
    m_addSummaryBtn = new IconTextButton(QStringLiteral("summary"), QStringLiteral("概要"));
    m_addLinkBtn = new IconTextButton(QStringLiteral("link"), QStringLiteral("连线"));
    m_addSiblingBtn->setToolTip(QStringLiteral("添加同级节点 (Enter)"));
    m_addChildBtn->setToolTip(QStringLiteral("添加子节点 (Tab)"));
    m_addSummaryBtn->setToolTip(QStringLiteral("为选中的多个节点添加概要 (Ctrl+Shift+S)"));
    m_addLinkBtn->setToolTip(QStringLiteral("选中一个节点后点击进入连线模式；选中两个节点直接建立双向连线 (Ctrl+Shift+L)"));
    connect(m_addSiblingBtn, &QToolButton::clicked, this, [this]() {
        onAddSibling();
        focusCurrentCanvas();
    });
    connect(m_addChildBtn, &QToolButton::clicked, this, [this]() {
        onAddChild();
        focusCurrentCanvas();
    });
    connect(m_addSummaryBtn, &QToolButton::clicked, this, [this]() {
        onAddSummary();
        focusCurrentCanvas();
    });
    connect(m_addLinkBtn, &QToolButton::clicked, this, [this]() {
        onAddLink();
        focusCurrentCanvas();
    });
    m_toolbarLayout->addWidget(m_addSiblingBtn);
    m_toolbarLayout->addWidget(m_addChildBtn);
    m_toolbarLayout->addWidget(m_addSummaryBtn);
    m_toolbarLayout->addWidget(m_addLinkBtn);
    // nodeSelectionChanged 在每个视图创建时按 viewCreated 连接（onCanvasViewCreated）。
    updateAddLinkButtonState();

    m_toolbarLayout->addStretch(1);

    // 插件开关：没有插件时隐藏。无文字按钮仍保留可访问名称。
    m_pluginToggleBtn = new IconTextButton(QStringLiteral("plugin"), QStringLiteral("插件"));
    m_pluginToggleBtn->setIconOnly(true);
    m_pluginToggleBtn->setCheckable(true);
    m_pluginToggleBtn->setToolTip(QStringLiteral("显示或隐藏插件侧边栏"));
    connect(m_pluginToggleBtn, &QToolButton::toggled, this, [this](bool checked) {
        setPluginSidebarVisible(checked);
    });
    // 只有用户点击开关时才回收焦点；程序化恢复侧边栏状态不抢焦点。
    connect(m_pluginToggleBtn, &QToolButton::clicked, this, [this]() { focusCurrentCanvas(); });
    m_pluginToggleBtn->setVisible(false);

    IconTextButton* helpBtn = new IconTextButton(QStringLiteral("help"), QStringLiteral("帮助"));
    helpBtn->setIconOnly(true);
    helpBtn->setToolTip(QStringLiteral("帮助与关于 (F1)"));
    connect(helpBtn, &QToolButton::clicked, this, [this]() {
        onHelp();
        focusCurrentCanvas();
    });

    auto* settingsBtn = new IconTextButton(QStringLiteral("settings"), QStringLiteral("设置"));
    settingsBtn->setIconOnly(true);
    settingsBtn->setToolTip(QStringLiteral("打开设置 (Ctrl+,)"));
    connect(settingsBtn, &QToolButton::clicked, this, [this]() {
        onSettings();
        focusCurrentCanvas();
    });

    m_toolbarLayout->addWidget(m_pluginToggleBtn);
    m_toolbarLayout->addWidget(helpBtn);
    m_toolbarLayout->addWidget(settingsBtn);

    // 系统标题栏模式下不要创建第二套最小化/最大化/关闭按钮。
    // 自绘模式才需要命令栏右边的窗口按钮，以及 QWindowKit 的拖动/命中注册。
    if (m_windowAgent) {
        addSeparator();

        auto* captionBox = new QWidget(m_toolbar);
        captionBox->setFixedHeight(48);
        auto* captionLayout = new QHBoxLayout(captionBox);
        captionLayout->setContentsMargins(0, 0, 0, 0);
        captionLayout->setSpacing(0);

        m_minimizeButton = new WindowCaptionButton(WindowCaptionButton::Kind::Minimize, captionBox);
        m_maximizeButton = new WindowCaptionButton(WindowCaptionButton::Kind::Maximize, captionBox);
        m_closeButton = new WindowCaptionButton(WindowCaptionButton::Kind::Close, captionBox);
        captionLayout->addWidget(m_minimizeButton);
        captionLayout->addWidget(m_maximizeButton);
        captionLayout->addWidget(m_closeButton);
        m_toolbarLayout->addWidget(captionBox);

        connect(m_minimizeButton, &QAbstractButton::clicked, this, &QWidget::showMinimized);
        connect(m_maximizeButton, &QAbstractButton::clicked, this, [this]() {
            if (isMaximized()) {
                showNormal();
            } else {
                showMaximized();
            }
        });
        connect(m_closeButton, &QAbstractButton::clicked, this, &QWidget::close);

        // QWindowKit：命令栏是拖动/双击区域；只让真正的按钮接收鼠标事件。
        m_windowAgent->setTitleBar(m_toolbar);
        m_windowAgent->setSystemButton(QWK::WindowAgentBase::Minimize, m_minimizeButton);
        m_windowAgent->setSystemButton(QWK::WindowAgentBase::Maximize, m_maximizeButton);
        m_windowAgent->setSystemButton(QWK::WindowAgentBase::Close, m_closeButton);
        for (QAbstractButton* button : m_toolbar->findChildren<QAbstractButton*>()) {
            if (button == m_minimizeButton || button == m_maximizeButton || button == m_closeButton) {
                continue;
            }
            m_windowAgent->setHitTestVisible(button, true);
        }
    }
}

void MainWindow::setupStatusBar() {
    m_statusBar = new QFrame(this);
    m_statusBar->setObjectName(QStringLiteral("statusBar"));
    m_statusBar->setFixedHeight(28);

    auto* layout = new QHBoxLayout(m_statusBar);
    layout->setContentsMargins(14, 0, 10, 0);
    layout->setSpacing(6);

    m_canvasBar = new CanvasBar(m_statusBar);
    layout->addWidget(m_canvasBar, 1);
    connect(m_canvasBar, &CanvasBar::addRequested, this, [this]() {
        onAddCanvas();
        focusCurrentCanvas();
    });
    connect(m_canvasBar, &CanvasBar::canvasActivated, this, [this](const QString& id) {
        onActivateCanvas(id);
        focusCurrentCanvas();
    });
    connect(m_canvasBar, &CanvasBar::renameRequested, this, [this](const QString& id, const QString& name) {
        onRenameCanvas(id, name);
        focusCurrentCanvas();
    });
    connect(m_canvasBar, &CanvasBar::duplicateRequested, this, [this](const QString& id) {
        onDuplicateCanvas(id);
        focusCurrentCanvas();
    });
    connect(m_canvasBar, &CanvasBar::deleteRequested, this, [this](const QString& id) {
        onDeleteCanvas(id);
        focusCurrentCanvas();
    });
    connect(m_canvasBar, &CanvasBar::canvasMoveRequested, this, [this](const QString& id, int target) {
        onMoveCanvas(id, target);
        focusCurrentCanvas();
    });
    refreshCanvasBar();

    m_zoomOutBtn = new QToolButton(m_statusBar);
    m_zoomOutBtn->setObjectName(QStringLiteral("statusZoom"));
    m_zoomOutBtn->setText(QStringLiteral("−"));
    m_zoomOutBtn->setToolTip(QStringLiteral("缩小 (Ctrl+-)"));
    m_zoomOutBtn->setFixedSize(24, 24);
    layout->addWidget(m_zoomOutBtn);

    m_zoomLabel = new QLabel(QStringLiteral("100%"), m_statusBar);
    m_zoomLabel->setObjectName(QStringLiteral("zoomValue"));
    m_zoomLabel->setAlignment(Qt::AlignCenter);
    m_zoomLabel->setMinimumWidth(40);
    m_zoomLabel->setToolTip(QStringLiteral("当前缩放比例"));
    layout->addWidget(m_zoomLabel);

    m_zoomInBtn = new QToolButton(m_statusBar);
    m_zoomInBtn->setObjectName(QStringLiteral("statusZoom"));
    m_zoomInBtn->setText(QStringLiteral("+"));
    m_zoomInBtn->setToolTip(QStringLiteral("放大 (Ctrl+=)"));
    m_zoomInBtn->setFixedSize(24, 24);
    layout->addWidget(m_zoomInBtn);
    m_zoomOutBtn->setFocusPolicy(Qt::TabFocus);
    m_zoomInBtn->setFocusPolicy(Qt::TabFocus);

    m_focusBtn = new QToolButton(m_statusBar);
    m_focusBtn->setObjectName(QStringLiteral("statusFocus"));
    m_focusBtn->setText(QStringLiteral("专注模式"));
    m_focusBtn->setToolTip(QStringLiteral("进入专注模式（全屏，Esc 退出）"));
    m_focusBtn->setFixedHeight(24);
    m_focusBtn->setCursor(Qt::PointingHandCursor);
    m_focusBtn->setAutoRaise(true);
    m_focusBtn->setFocusPolicy(Qt::TabFocus);
    layout->addWidget(m_focusBtn);
    connect(m_focusBtn, &QToolButton::clicked, this, [this]() {
        enterFocusMode();
        focusCurrentCanvas();
    });

    // 文档脏状态由 bindCurrentCanvas() 里对当前 stack 的 cleanChanged 与
    // workspace 的 canvasModifiedChanged 统一刷新，这里不再连旧栈。
    connect(m_zoomOutBtn, &QToolButton::clicked, this, [this]() {
        if (!m_view) return;
        m_view->setZoomPercent(m_view->zoomPercent() - 10);
        focusCurrentCanvas();
    });
    connect(m_zoomInBtn, &QToolButton::clicked, this, [this]() {
        if (!m_view) return;
        m_view->setZoomPercent(m_view->zoomPercent() + 10);
        focusCurrentCanvas();
    });
    updateDocumentStatus();
}

void MainWindow::updateDocumentStatus() {
    if (m_toolbarDirtyDot) {
        m_toolbarDirtyDot->setVisible(documentIsModified());
    }
}

void MainWindow::enterFocusMode() {
    if (m_focusMode || m_loading) return;
    m_focusMode = true;
    m_focusWasMaximized = isMaximized();
    m_focusWasFullScreen = isFullScreen();
    m_focusNormalGeometry = normalGeometry();

    if (m_toolbar) m_toolbar->hide();
    if (m_statusBar) m_statusBar->hide();
    if (m_pluginSidebar) m_pluginSidebar->hide();

    if (m_workspace) {
        const auto views = m_workspace->loadedViews();
        for (MindMapView* view : views) view->setMiniMapSuppressed(true);
    }

    if (m_focusExitButton) {
        m_focusExitButton->show();
        positionFocusExitButton();
        m_focusExitButton->raise();
        m_focusExitButton->setNearby(false);
    }
    showFullScreen();
    positionFocusExitButton();
    if (m_focusHoverTimer) m_focusHoverTimer->start();
    focusCurrentCanvas();
}

void MainWindow::exitFocusMode() {
    if (!m_focusMode) return;
    m_focusMode = false;
    if (m_focusHoverTimer) m_focusHoverTimer->stop();
    if (m_focusExitButton) m_focusExitButton->hide();

    if (m_workspace) {
        const auto views = m_workspace->loadedViews();
        for (MindMapView* view : views) view->setMiniMapSuppressed(false);
    }

    if (m_focusWasFullScreen) {
        showFullScreen();
    } else if (m_focusWasMaximized) {
        showMaximized();
    } else {
        showNormal();
        if (m_focusNormalGeometry.isValid()) setGeometry(m_focusNormalGeometry);
    }

    if (m_toolbar) m_toolbar->show();
    if (m_statusBar) m_statusBar->show();
    if (m_pluginSidebar) m_pluginSidebar->setVisible(m_pluginSidebarVisible);
    updateFloatingEditToolbar();
    focusCurrentCanvas();
}

void MainWindow::positionFocusExitButton() {
    if (!m_focusExitButton) return;
    const int margin = 24;
    const QSize size = m_focusExitButton->sizeHint().expandedTo(QSize(54, 20));
    if (m_focusExitButton->size() != size) m_focusExitButton->resize(size);
    m_focusExitButton->move(qMax(margin, width() - size.width() - margin),
                            qMax(margin, height() - size.height() - margin));
}

void MainWindow::refreshFocusExitProximity() {
    if (!m_focusMode || !m_focusExitButton) return;
    const QPoint cursor = QCursor::pos();
    const QRect buttonRect(m_focusExitButton->mapToGlobal(QPoint(0, 0)),
                           m_focusExitButton->size());
    const QRect hoverZone = buttonRect.adjusted(-40, -40, 40, 40);
    const bool inside = hoverZone.contains(cursor);
    // 只在状态真正变化时启动动画：每 50ms 重启动画会让淡出永远到不了 50%。
    if (m_focusExitButton->isNearby() != inside) m_focusExitButton->setNearby(inside);
}

void MainWindow::refreshCanvasBar() {
    if (!m_canvasBar) return;
    QVector<CanvasBar::Item> items;
    QString currentId;
    if (m_document) {
        currentId = m_document->currentCanvasId();
        const auto canvases = m_document->canvases();
        items.reserve(canvases.size());
        for (const CanvasData& canvas : canvases) {
            items.append(CanvasBar::Item{canvas.id, canvas.name.trimmed().isEmpty() ? QStringLiteral("未命名") : canvas.name});
        }
    }
    m_canvasBar->setCanvasItems(items, currentId);
}

void MainWindow::onActivateCanvas(const QString& id) {
    if (!m_workspace || !m_document || id.isEmpty() || m_loading) return;
    if (id == m_document->currentCanvasId()) {
        refreshCanvasBar();
        return;
    }
    activateCanvasWithOverlay(id, QStringLiteral("正在载入画布"));
}

void MainWindow::onAddCanvas() {
    if (!m_document || !m_workspace || m_loading) return;
    const bool wasDirty = m_document->isDirty();
    const QString previousCurrentId = m_document->currentCanvasId();
    // 统一开关打开时，新画布继承创建前当前画布的背景；关闭时用默认背景。
    const CanvasBackground inherited =
        CanvasBackgroundController::backgroundForNewCanvas(*m_document);
    // 底部“+”按钮：新画布始终追加到列表末尾，不插在当前画布之后。
    const QString id = m_document->appendCanvas();
    if (id.isEmpty()) return;
    m_document->setCanvasBackground(id, inherited);
    if (!activateCanvasWithOverlay(id, QStringLiteral("正在载入画布"))) {
        // 新画布无法创建运行时时回滚，避免底栏高亮与可见画布不一致。
        m_document->removeCanvas(id);
        if (m_document->canvas(previousCurrentId)) {
            m_document->setCurrentCanvasId(previousCurrentId);
        }
        m_document->setFileDirty(wasDirty);
        refreshCanvasBar();
        QMessageBox::warning(this, QStringLiteral("新建画布"),
                             QStringLiteral("无法创建这张画布，已取消本次新建。"));
        return;
    }
    refreshCanvasBar();
    if (m_view) m_view->setFocus();
    updateTitle();
}

void MainWindow::onRenameCanvas(const QString& id, const QString& name) {
    if (!m_document || m_loading) return;
    if (m_document->renameCanvas(id, name)) {
        refreshCanvasBar();
        updateTitle();
    } else {
        refreshCanvasBar();
    }
}

void MainWindow::onDuplicateCanvas(const QString& id) {
    if (!m_document || !m_workspace || m_loading) return;
    // 先把所有已加载画布的最新内容写回文档，副本从最新 JSON 深拷贝。
    if (!m_workspace->syncLoadedCanvases()) {
        QMessageBox::warning(this, QStringLiteral("复制画布"),
                             QStringLiteral("无法读取当前画布内容，未复制。"));
        return;
    }
    const bool wasDirty = m_document->isDirty();
    const QString previousCurrentId = m_document->currentCanvasId();
    const QString newId = m_document->duplicateCanvas(id);
    if (!m_document->canvas(newId)) return;
    if (!activateCanvasWithOverlay(newId, QStringLiteral("正在载入画布"))) {
        m_document->removeCanvas(newId);
        if (m_document->canvas(previousCurrentId)) m_document->setCurrentCanvasId(previousCurrentId);
        m_document->setFileDirty(wasDirty);
        refreshCanvasBar();
        QMessageBox::warning(this, QStringLiteral("复制画布"),
                             QStringLiteral("无法显示复制出的画布，已取消本次复制。"));
        return;
    }
    refreshCanvasBar();
    if (m_view) m_view->setFocus();
    updateTitle();
}

void MainWindow::onMoveCanvas(const QString& id, int targetIndex) {
    if (!m_document || !m_workspace || m_loading) return;
    // 拖动只改画布顺序，不切换当前画布，也不重建任何运行时或进入节点撤销栈。
    if (!m_document->moveCanvas(id, targetIndex)) {
        refreshCanvasBar();
        return;
    }
    refreshCanvasBar();
    updateTitle();
}

void MainWindow::onDeleteCanvas(const QString& id) {
    if (!m_document || !m_workspace || m_loading) return;
    if (!m_document->canvas(id)) return;
    if (m_document->canvases().size() <= 1) {
        QMessageBox::information(this, QStringLiteral("删除画布"), QStringLiteral("至少保留一张画布。"));
        return;
    }
    const CanvasData* canvas = m_document->canvas(id);
    const QString name = canvas && !canvas->name.trimmed().isEmpty() ? canvas->name : QStringLiteral("未命名");
    const auto choice = QMessageBox::question(
        this, QStringLiteral("删除画布"),
        QStringLiteral("确定删除画布“%1”吗？其内容将一并删除。").arg(name),
        QMessageBox::Yes | QMessageBox::No, QMessageBox::No);
    if (choice != QMessageBox::Yes) {
        refreshCanvasBar();
        return;
    }
    // 工作区负责把旧运行时收尾释放：先让文档移除画布（文档会把当前 id 指向相邻画布），
    // 再释放旧运行时；releaseCanvas 会先切到文档当前画布再销毁。删除操作不进入节点撤销栈。
    if (!m_document->removeCanvas(id)) {
        refreshCanvasBar();
        return;
    }
    // 相邻画布尚未加载时才需要显示进度；已加载画布是瞬时切换。
    const QString nextId = m_document->currentCanvasId();
    const bool loadingNext = !nextId.isEmpty() && !m_workspace->isCanvasLoaded(nextId);
    if (loadingNext) {
        beginLoading(QStringLiteral("正在载入画布"), QStringLiteral("正在准备画布…"));
        setLoadingContext(m_document, nextId);
    }
    m_workspace->releaseCanvas(id, [this](const MindMapIO::LoadProgress& progress) {
        return reportLoadingProgress(progress);
    });
    if (loadingNext) endLoading();
    if (!m_workspace->currentView()) {
        // 相邻画布未能加载：工作区已清空当前运行时，这里同步清掉窗口里借用的
        // 旧画布指针，避免后续使用悬空指针。画布仍在，用户可从底栏重试切换。
        bindCurrentCanvas();
    }
    refreshCanvasBar();
    if (m_view) m_view->setFocus();
    updateTitle();
}

void MainWindow::updateMenuStyles(bool dark) {
    const UiTheme::Tokens t = dark ? UiTheme::dark() : UiTheme::light();
    const QString style = QStringLiteral(
        "QMenu { background-color: %1; border: 1px solid %2; border-radius: 8px; padding: 6px; }"
        "QMenu::item { padding: 8px 24px; border-radius: 4px; color: %3; font-size: 14px; }"
        "QMenu::item:selected { background-color: %4; color: %5; }"
        "QMenu::item:disabled { color: %6; }"
        "QMenu::separator { height: 1px; background-color: %2; margin: 5px 8px; }"
        ).arg(UiTheme::css(t.card),
              UiTheme::css(t.border),
              UiTheme::css(t.textLabel),
              UiTheme::css(t.accentSoft),
              UiTheme::css(t.accent),
              UiTheme::css(t.textDisabled));

    if (m_fileMenu) {
        m_fileMenu->setStyleSheet(style);
        const auto submenus = m_fileMenu->findChildren<QMenu*>();
        for (QMenu* menu : submenus) {
            menu->setStyleSheet(style);
        }
    }
    if (m_moreBtn && m_moreBtn->menu()) {
        m_moreBtn->menu()->setStyleSheet(style);
    }
}

void MainWindow::updateWindowChrome(bool dark) {
    const UiTheme::Tokens t = dark ? UiTheme::dark() : UiTheme::light();
    const QColor chromeBackground = dark ? t.navBg : t.card;

    if (m_toolbar) {
        m_toolbar->setStyleSheet(QStringLiteral(
            "QFrame#commandBar { background-color: %1; border: 0; border-bottom: 1px solid %2; }"
            ).arg(UiTheme::css(chromeBackground), UiTheme::css(t.border)));

        const auto separators = m_toolbar->findChildren<QFrame*>();
        for (QFrame* separator : separators) {
            if (separator->frameShape() == QFrame::VLine) {
                separator->setStyleSheet(QStringLiteral("color: %1;").arg(UiTheme::css(t.border)));
            }
        }
    }

    if (m_minimizeButton) {
        const QColor pressed = dark ? t.navHover.lighter(114) : t.navHover.darker(108);
        m_minimizeButton->setColors(chromeBackground, t.textPrimary, t.navHover, pressed,
                                    QColor(QStringLiteral("#e81123")), Qt::white, t.focusRing);
    }
    if (m_maximizeButton) {
        const QColor pressed = dark ? t.navHover.lighter(114) : t.navHover.darker(108);
        m_maximizeButton->setColors(chromeBackground, t.textPrimary, t.navHover, pressed,
                                    QColor(QStringLiteral("#e81123")), Qt::white, t.focusRing);
    }
    if (m_closeButton) {
        const QColor pressed = dark ? t.navHover.lighter(114) : t.navHover.darker(108);
        m_closeButton->setColors(chromeBackground, t.textPrimary, t.navHover, pressed,
                                 QColor(QStringLiteral("#e81123")), Qt::white, t.focusRing);
    }

    // 更新状态栏：画布栏/缩放仍是状态栏内的子控件；旧的 statusFile 样式随文件名标签一起删除。
    if (m_canvasBar) m_canvasBar->applyTheme(dark);
    if (m_statusBar) {
        m_statusBar->setStyleSheet(QStringLiteral(
            "QFrame#statusBar { background-color: %1; border: 0; border-top: 1px solid %2; }"
            "QFrame#statusBar QLabel { background: transparent; color: %3; font-size: 12px; }"
            "QFrame#statusBar QLabel#zoomValue { color: %4; }"
            "QToolButton#statusZoom { background: transparent; border: 0; border-radius: 6px; color: %3; font-size: 15px; padding: 0; }"
            "QToolButton#statusZoom:hover { background-color: %5; color: %4; }"
            "QToolButton#statusFocus { background: transparent; border: 0; border-radius: 6px; color: %3; font-size: 12px; padding: 0 8px; }"
            "QToolButton#statusFocus:hover { background-color: %5; color: %4; }"
            ).arg(UiTheme::css(t.bg),
                  UiTheme::css(t.border),
                  UiTheme::css(t.textSecondary),
                  UiTheme::css(t.textPrimary),
                  UiTheme::css(t.navHover)));
    }

    if (m_toolbarDirtyDot) {
        m_toolbarDirtyDot->setStyleSheet(QStringLiteral(
            "QLabel { background-color: rgb(249, 171, 0); border-radius: 4px; }"));
    }

    updateToolbarButtonStyles();
    updateMenuStyles(dark);
    updateDocumentStatus();
}

void MainWindow::showEvent(QShowEvent* event) {
    QWidget::showEvent(event);
    if (m_initialWindowPlacementApplied) return;
    m_initialWindowPlacementApplied = true;

    // 等首轮 show 和 QWindowKit 的窗口设置完成后再最终定位：让窗口的可视外框
    // 正好占满主屏工作区（系统标题栏模式需要先扣掉标题栏和边框厚度）。
    QTimer::singleShot(0, this, [this]() {
        const QScreen* screen = QGuiApplication::primaryScreen();
        if (!screen) return;
        const QRect workArea = screen->availableGeometry();
        QWindow* handle = windowHandle();
        if (!handle) {
            resize(workArea.size());
            move(workArea.left(), workArea.top());
            return;
        }

        const QMargins margins = handle->frameMargins();
        const int width = workArea.width() - margins.left() - margins.right();
        const int height = workArea.height() - margins.top() - margins.bottom();
        if (width > 0 && height > 0) {
            resize(width, height);
        }
        handle->setFramePosition(workArea.topLeft());
    });
}

void MainWindow::changeEvent(QEvent* event) {
    if (event->type() == QEvent::WindowStateChange && m_maximizeButton) {
        m_maximizeButton->setMaximized(isMaximized());
    }
    QWidget::changeEvent(event);
}

// 【新增】建立左侧插件侧边栏的骨架（容器、滚动、底部「管理插件…」入口）。
// 插件按钮本身不在这里创建 —— 由 LeapHostBridge 在插件 activate() 时填进去。
void MainWindow::setupPluginSidebar() {
    // 外层容器：上面是可滚动区（插件分组塞这里），底部是常驻入口。
    m_pluginSidebar = new QWidget(this);
    m_pluginSidebar->setObjectName(QStringLiteral("pluginSidebar"));
    // 普通 QWidget 默认不绘制 QSS 里的 background-color，
    // 不开这个属性的话侧边栏只会露出父窗口的灰底（浅色偏暗、深色不变黑）。
    m_pluginSidebar->setAttribute(Qt::WA_StyledBackground, true);
    // 侧边栏按钮使用横向图标 + 文字，宽度与主窗口命令栏的节奏保持一致。
    m_pluginSidebar->setFixedWidth(148);
    m_pluginSidebar->setVisible(false);
    auto* sidebarLayout = new QVBoxLayout(m_pluginSidebar);
    sidebarLayout->setContentsMargins(0, 0, 0, 0);
    sidebarLayout->setSpacing(0);

    m_pluginSidebarScroll = new QScrollArea(m_pluginSidebar);
    m_pluginSidebarScroll->setFrameShape(QFrame::NoFrame);
    m_pluginSidebarScroll->setWidgetResizable(true);
    m_pluginSidebarScroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_pluginSidebarScroll->setVerticalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    // 视口默认会用自己的 base 色铺底，盖掉侧边栏背景，这里让它透明。
    m_pluginSidebarScroll->setAttribute(Qt::WA_StyledBackground, true);
    if (m_pluginSidebarScroll->viewport()) {
        m_pluginSidebarScroll->viewport()->setAutoFillBackground(false);
    }

    m_pluginSidebarBody = new QWidget();
    m_pluginSidebarBody->setAttribute(Qt::WA_StyledBackground, true);
    m_pluginSidebarLayout = new QVBoxLayout(m_pluginSidebarBody);
    m_pluginSidebarLayout->setContentsMargins(12, 12, 12, 12);
    m_pluginSidebarLayout->setSpacing(10);
    // 靠上排列：内容少于视口高时不会把分组撑开摊平。
    m_pluginSidebarLayout->setAlignment(Qt::AlignTop);
    m_pluginSidebarScroll->setWidget(m_pluginSidebarBody);

    // 底部常驻入口：插件全都不提供界面时，用户仍然能从这里进设置看清单。
    auto* manageBtn = new QPushButton(QStringLiteral("管理插件…"), m_pluginSidebar);
    manageBtn->setObjectName(QStringLiteral("ghostButton"));
    manageBtn->setCursor(Qt::PointingHandCursor);
    manageBtn->setToolTip(QStringLiteral("打开「设置 → 插件」"));
    connect(manageBtn, &QPushButton::clicked, this, [this]() {
        openSettingsAtPage(QStringLiteral("plugins"));
        focusCurrentCanvas();
    });

    sidebarLayout->addWidget(m_pluginSidebarScroll, 1);
    sidebarLayout->addWidget(manageBtn);
}

// 【新增】开关侧边栏。工具栏按钮与「管理插件…」之外的入口都走这里。
void MainWindow::setPluginSidebarVisible(bool visible) {
    m_pluginSidebarVisible = visible;
    if (m_pluginSidebar) {
        // 专注模式期间只记偏好，不让侧边栏重新出现；退出时按偏好恢复。
        m_pluginSidebar->setVisible(visible && !m_focusMode);
    }
    // 让按钮的选中态与侧边栏状态保持一致（例如代码里主动关闭时）。
    if (m_pluginToggleBtn && m_pluginToggleBtn->isChecked() != visible) {
        const QSignalBlocker blocker(m_pluginToggleBtn);
        m_pluginToggleBtn->setChecked(visible);
    }
    // 侧边栏是兄弟控件，布局会自动让画布变窄；
    // 这里补一次缩放下限计算，避免小窗口下画布被压到不可见。
    if (m_view) {
        m_view->update();
    }
}

// 【新增】侧边栏自身的配色。applyTheme() 里调一次，插件加载完再调一次
// （插件分组是加载时才创建的，早于它们的主题设置会落空）。
void MainWindow::applyPluginSidebarTheme(bool dark) {
    if (!m_pluginSidebar) return;

    const QString scrollBarStyle = dark ? R"(
        QScrollBar:vertical { background: #2d2d2d; width: 12px; margin: 0px; border-radius: 6px; }
        QScrollBar::handle:vertical { background: #4a4a4a; min-height: 30px; border-radius: 6px; margin: 2px; }
        QScrollBar::handle:vertical:hover { background: #5a5a5a; }
        QScrollBar::add-line:vertical, QScrollBar::sub-line:vertical { height: 0px; }
    )" : R"(
        QScrollBar:vertical { background: #f0f0f0; width: 12px; margin: 0px; border-radius: 6px; }
        QScrollBar::handle:vertical { background: #c0c0c0; min-height: 30px; border-radius: 6px; margin: 2px; }
        QScrollBar::handle:vertical:hover { background: #a0a0a0; }
        QScrollBar::add-line:vertical, QScrollBar::sub-line:vertical { height: 0px; }
    )";

    const UiTheme::Tokens tokens = dark ? UiTheme::dark() : UiTheme::light();
    m_pluginSidebar->setStyleSheet(
        QStringLiteral("QWidget#pluginSidebar { background-color: %1; border-right: 1px solid %2; }"
                       "QScrollArea { background: transparent; border: 0; }"
                       "QScrollArea > QWidget > QWidget { background: transparent; }")
            .arg(UiTheme::css(tokens.card), UiTheme::css(tokens.border))
        + scrollBarStyle);
    if (m_pluginSidebarScroll) {
        m_pluginSidebarScroll->setStyleSheet(QStringLiteral("background: transparent;") + scrollBarStyle);
    }
    if (m_pluginSidebarBody) {
        m_pluginSidebarBody->setStyleSheet(QStringLiteral("background: transparent;"));
    }
    // 分组标题与「没有界面入口」的说明都是普通 QLabel，靠属性标记识别。
    const auto labels = m_pluginSidebar->findChildren<QLabel*>();
    for (auto* label : labels) {
        if (label->property("leapPluginGroupTitle").toBool()) {
            label->setStyleSheet(QStringLiteral("color: %1;").arg(UiTheme::css(tokens.textSecondary)));
        }
    }
}

// 【新增】扫描 plugins/ 并激活插件。
// 只在启动时执行一次：插件一律「重启生效」，不做热加载。
void MainWindow::setupPlugins() {
    m_pluginHost = new LeapHostBridge(this, m_pluginSidebarBody, m_fileMenu,
                                      m_scene, m_undoStack, m_view, this);
    // 插件读取当前文件路径时以文档模型为准，避免隐藏/旧视图保存的路径副本过期。
    m_pluginHost->setDocumentPathProvider([this]() {
        return m_document ? m_document->filePath() : QString();
    });
    // 插件命令落点：桥接层不 include MainWindow.h，由这里注入。
    m_pluginHost->setCommandHandler([this](const QString& commandId) -> bool {
        if (commandId == QLatin1String("new")) { onNew(); return true; }
        if (commandId == QLatin1String("open")) { onOpen(); return true; }
        if (commandId == QLatin1String("save")) { onSave(); return true; }
        if (commandId == QLatin1String("saveAs")) { onSaveAs(); return true; }
        if (commandId == QLatin1String("arrange")) { onArrange(); return true; }
        if (commandId == QLatin1String("settings")) { onSettings(); return true; }
        if (commandId == QLatin1String("showPluginSidebar")) { setPluginSidebarVisible(true); return true; }
        if (commandId == QLatin1String("togglePluginSidebar")) { setPluginSidebarVisible(!m_pluginSidebarVisible); return true; }
        return false;
    });
    m_pluginManager = new PluginManager();
    m_pluginManager->loadAll(PluginManager::defaultPluginRoot(), m_pluginHost);
    // 事件接收器要在加载完之后才拿得到（插件在 activate 里才有机会实现它）。
    m_pluginHost->setEventSinks(m_pluginManager->eventSinks());
    appendPluginExporters();

    // 桥接层在构造时缓存的指针可能已经落后（构造早于首个视图、或画布已切换）；
    // 统一以当前画布重新同步一次。
    m_pluginHost->setCurrentCanvas(m_scene, m_undoStack, m_view);

    // 事件源接线说明：
    // - 撤销栈 indexChanged / 视图 nodeSelectionChanged / 场景 selectionChanged 都按
    //   画布视图创建（onCanvasViewCreated）逐个连接，而不是只连初始对象。
    // - 切换画布本身不发 documentLoaded，只由 currentCanvasChanged 发送 documentChanged
    //   与 selectionChanged（见构造函数里的 currentCanvasChanged 连接）。
    // - 初始文档在这里之前已经创建，其视图的事件连接已在 onCanvasViewCreated 中完成。

    // 插件分组是加载时才建出来的，applyTheme() 早就跑过了，
    // 这里补一次侧边栏配色，否则浅色模式下分组标题会是默认黑、深色下偏暗。
    applyPluginSidebarTheme(UiColors::isDarkMode());

    const bool hasPlugins = m_pluginManager->loadedCount() > 0;
    // 没有加载到插件时把整个入口藏起来，避免工具栏出现一个点了没反应的按钮。
    if (m_pluginToggleBtn) {
        m_pluginToggleBtn->setVisible(hasPlugins);
    }
    if (!hasPlugins) {
        setPluginSidebarVisible(false);
        return;
    }

    // 恢复上次的开关状态（默认关闭，不打扰用户）。
    QSettings settings;
    const bool visible = settings.value(QStringLiteral("pluginSidebarVisible"), false).toBool();
    setPluginSidebarVisible(visible);
}

// 每个画布视图首次创建时接线：文件快捷键、新手指引、缩放、选中按钮、插件事件。
// CanvasWorkspace::viewCreated 在视图成为当前画布之后同步触发，但 MainWindow 的
// m_scene/m_view/m_undoStack 要到随后的 currentCanvasChanged 才刷新，所以这里只
// 连接信号，不读取 m_scene/m_view 的旧值。
void MainWindow::onCanvasViewCreated(MindMapView* view) {
    if (!view) return;
    // 专注模式中新建/切出的画布也要隐藏小地图。
    view->setMiniMapSuppressed(m_focusMode);

    // 标记本次切换带来了全新视图；紧随其后的 currentCanvasChanged 会消费并清零。
    m_newCanvasViewJustCreated = true;

    connect(view, &MindMapView::saveRequested, this, &MainWindow::onSave);
    connect(view, &MindMapView::openRequested, this, &MainWindow::onOpen);
    connect(view, &MindMapView::newRequested, this, &MainWindow::onNew);

    if (m_newUserGuide) {
        connect(view, &MindMapView::guideNodeSelected, m_newUserGuide, &NewUserGuideController::nodeSelected);
        connect(view, &MindMapView::guideChildCreated, m_newUserGuide, &NewUserGuideController::childCreated);
        connect(view, &MindMapView::guideSiblingCreated, m_newUserGuide, &NewUserGuideController::siblingCreated);
        connect(view, &MindMapView::guideEditingStarted, m_newUserGuide, &NewUserGuideController::editingStarted);
        connect(view, &MindMapView::guideEditingExitedByKey, m_newUserGuide, &NewUserGuideController::editingExitedByKey);
        connect(view, &MindMapView::guideViewportDragged, m_newUserGuide, &NewUserGuideController::viewportDragged);
    }

    // 缩放/按钮/插件通知都只跟随当前画布；隐藏画布的信号即使到达也不能改当前 UI。
    connect(view, &MindMapView::zoomChanged, this, [this, view]() {
        if (view == m_view) updateZoomLabel();
    });
    connect(view, &MindMapView::nodeSelectionChanged, this, [this, view]() {
        if (view == m_view) updateAddLinkButtonState();
    });

    // 只有当前画布的选中变化才通知插件；隐藏画布的选中不算当前文档的选中。
    connect(view, &MindMapView::nodeSelectionChanged, this, [this, view]() {
        if (!m_pluginHost || view != m_view) return;
        m_pluginHost->notifySelectionChanged(view->selectedNodeCount() > 0);
    });

    if (m_insertImageButton) view->setInsertImageButton(m_insertImageButton);

    // 插件文档变化：每条撤销栈在视图创建时连接一次，只有它是当前栈时才转发。
    if (QUndoStack* stack = m_workspace ? m_workspace->currentUndoStack() : nullptr) {
        connect(stack, &QUndoStack::indexChanged, this, [this, stack](int) {
            if (!m_pluginHost || stack != m_undoStack) return;
            m_pluginHost->notifyDocumentChanged();
        });
    }

    // Qt 原生场景选中（如关系线选中）同样只对当前画布转发。不捕获视图指针：
    // 场景销毁过程中仍可能发 selectionChanged，视图可能先于场景被删除。
    if (QGraphicsScene* scene = view->scene()) {
        connect(scene, &QGraphicsScene::selectionChanged, this, [this, scene]() {
            if (!m_pluginHost || scene != m_scene) return;
            bool hasSelection = false;
            for (auto* item : scene->items()) {
                if (auto* node = dynamic_cast<MindMapNode*>(item)) {
                    if (node->isNodeSelected()) { hasSelection = true; break; }
                }
            }
            if (!hasSelection && m_view) hasSelection = m_view->selectedNodeCount() > 0;
            m_pluginHost->notifySelectionChanged(hasSelection);
        });
    }

    // 首次载入一张画布时，与旧的“新建/打开”一致：默认选中根节点，工具按钮和
    // 新手指引有落点。已在运行的视图只在首次创建时走这里，之后切换保留各自的选中。
    if (QGraphicsScene* scene = view->scene()) {
        for (auto* item : scene->items()) {
            if (auto* node = dynamic_cast<MindMapNode*>(item)) {
                if (!node->parentNode()) { node->setNodeSelected(true); break; }
            }
        }
    }

    // 新视图默认是浅色画布样式；按当前主题补一遍，之后主题切换会走 applyTheme()。
    applyCanvasViewTheme(view, UiColors::isDarkMode());
    // 每张画布各自保存的背景（图片/默认）随视图创建一起同步。
    if (m_document) view->setCanvasBackground(
        m_document->canvasBackground(m_document->currentCanvasId()));
}

// 当前画布指针的同步中心：所有 m_scene/m_view/m_undoStack 的读取都依赖这里。
// 运行时对象的生命周期完全由 CanvasWorkspace 管理，这里只持有借用指针。
void MainWindow::bindCurrentCanvas() {
    if (!m_workspace) return;

    m_scene = m_workspace->currentScene();
    m_view = m_workspace->currentView();
    m_undoStack = m_workspace->currentUndoStack();

    // 节点命令通过静态撤销栈找到当前画布；无当前画布时必须清空，不能保留悬空栈。
    MindMapNode::setUndoStack(m_undoStack);

    // 撤销/重做按钮的 enabled 状态只跟随当前栈，换栈时先断开旧栈的连接。
    if (m_undoCanUndoConnection) {
        QObject::disconnect(m_undoCanUndoConnection);
        m_undoCanUndoConnection = QMetaObject::Connection();
    }
    if (m_undoCanRedoConnection) {
        QObject::disconnect(m_undoCanRedoConnection);
        m_undoCanRedoConnection = QMetaObject::Connection();
    }
    if (m_undoBtn && m_undoStack) {
        m_undoCanUndoConnection = connect(m_undoStack, &QUndoStack::canUndoChanged,
                                          m_undoBtn, &QToolButton::setEnabled);
    }
    if (m_redoBtn && m_undoStack) {
        m_undoCanRedoConnection = connect(m_undoStack, &QUndoStack::canRedoChanged,
                                          m_redoBtn, &QToolButton::setEnabled);
    }
    if (m_undoBtn) m_undoBtn->setEnabled(m_undoStack && m_undoStack->canUndo());
    if (m_redoBtn) m_redoBtn->setEnabled(m_undoStack && m_undoStack->canRedo());

    if (m_view) {
        if (m_insertImageButton) m_view->setInsertImageButton(m_insertImageButton);
        m_view->setCurrentFilePath(m_document ? m_document->filePath() : QString());
        // 隐藏期间画布内容可能被插件或其他入口改过选中；切回时同步隐藏图片按钮状态。
        m_view->updateInsertImageButtonState();
    }

    if (m_pluginHost) m_pluginHost->setCurrentCanvas(m_scene, m_undoStack, m_view);

    updateZoomLabel();
    updateAddLinkButtonState();
    updateFloatingEditToolbar();
    // 当前视图同步它那张画布的背景（切画布与打开文档后立即生效）。
    if (m_view && m_document) {
        m_view->setCanvasBackground(m_document->canvasBackground(m_document->currentCanvasId()));
    }

    // 记录绑定时的当前画布 id；currentCanvasChanged 用它判断是否真的切换。
    m_boundCanvasId = m_document ? m_document->currentCanvasId() : QString();
    refreshCanvasBar();
    updateTitle();
}

bool MainWindow::documentIsModified() const {
    if (m_document && m_document->isDirty()) return true;
    return m_workspace && m_workspace->hasAnyUnsavedCanvasChanges();
}

bool MainWindow::syncLoadedCanvasesAndDocument() {
    if (!m_workspace || !m_document) return false;
    return m_workspace->syncLoadedCanvases();
}

namespace {
bool isBlockingInputEvent(QEvent::Type type) {
    switch (type) {
    case QEvent::MouseButtonPress:
    case QEvent::MouseButtonRelease:
    case QEvent::MouseButtonDblClick:
    case QEvent::MouseMove:
    case QEvent::Wheel:
    case QEvent::KeyPress:
    case QEvent::KeyRelease:
    case QEvent::ShortcutOverride:
    case QEvent::Shortcut:
    case QEvent::ContextMenu:
    case QEvent::DragEnter:
    case QEvent::DragMove:
    case QEvent::DragLeave:
    case QEvent::Drop:
        return true;
    default:
        return false;
    }
}
} // namespace

bool MainWindow::eventFilter(QObject* watched, QEvent* event) {
    // 之前有动作想交回画布焦点，但当时被模态对话框/弹出菜单占着：
    // 等顶层窗口隐藏或主窗口重新激活后补做一次。
    if (m_canvasFocusPending && event) {
        const QEvent::Type type = event->type();
        if ((type == QEvent::Hide || type == QEvent::Close) && watched != this) {
            if (QWidget* widget = qobject_cast<QWidget*>(watched)) {
                if (widget->isWindow()) {
                    QTimer::singleShot(0, this, [this]() {
                        if (m_canvasFocusPending) focusCurrentCanvas();
                    });
                }
            }
        } else if (type == QEvent::WindowActivate && watched == this) {
            QTimer::singleShot(0, this, [this]() {
                if (m_canvasFocusPending) focusCurrentCanvas();
            });
        }
    }
    // 加载期间不接收任何用户输入：既避免在构建/布局中途切画布、编辑，
    // 也避免旧画布上的点击在加载结束后才生效。重绘/定时器照常。
    if (m_loading && event && isBlockingInputEvent(event->type())) return true;
    // 专注模式：ESC 退出专注模式。但模态对话框、弹出菜单、以及视图自己的局部 ESC
    // （连线模式/端点拖动/关系标签编辑/选中连线）优先，此时不退出。
    if (m_focusMode && event && event->type() == QEvent::KeyPress) {
        auto* key = static_cast<QKeyEvent*>(event);
        if (key->key() == Qt::Key_Escape && !key->modifiers()
            && !QApplication::activeModalWidget() && !QApplication::activePopupWidget()
            && !(m_view && m_view->hasLocalEscapeHandler())) {
            exitFocusMode();
            return true;
        }
    }
    return QWidget::eventFilter(watched, event);
}

void MainWindow::beginLoading(const QString& title, const QString& detail) {
    if (m_loading) return;
    m_loading = true;
    m_loadingTitle = title;
    m_loadingCanvasLabel.clear();
    m_loadingLastStage = -1;
    m_loadingLastUiMs = 0;
    if (m_floatingEditToolbar) m_floatingEditToolbar->hide();
    if (m_loadingOverlay) {
        m_loadingOverlay->begin(title, detail);
        m_loadingOverlay->raise();
    }
}

void MainWindow::endLoading() {
    if (!m_loading) return;
    // processEvents(ExcludeUserInputEvents) 会把加载期间的用户输入排队而不是丢弃；
    // 在解除锁定前先派发一轮（此时 m_loading 仍为 true，事件过滤器会拦下它们），
    // 避免加载结束后这些旧点击落到新画布/工具栏上生效。
    QApplication::processEvents();
    m_loading = false;
    m_loadingLastStage = -1;
    if (m_loadingOverlay) m_loadingOverlay->finish();
}

void MainWindow::setLoadingContext(const MindMapDocument* document, const QString& canvasId) {
    m_loadingCanvasLabel.clear();
    if (!document || canvasId.isEmpty()) return;
    const QVector<CanvasData> canvases = document->canvases();
    for (int i = 0; i < canvases.size(); ++i) {
        if (canvases.at(i).id == canvasId) {
            m_loadingCanvasLabel = QStringLiteral("画布 %1").arg(i + 1);
            return;
        }
    }
}

void MainWindow::setLoadingDetail(const QString& detail, bool determinate,
                                  int current, int total) {
    if (!m_loading || !m_loadingOverlay) return;
    m_loadingOverlay->setState(m_loadingTitle, detail, determinate, current, total);
    m_loadingOverlay->raise();
}

void MainWindow::pumpLoadingUi() {
    // 加载不提供取消，期间屏蔽用户输入，但要让重绘与浮层自身的延迟显示计时器运行。
    QApplication::processEvents(QEventLoop::ExcludeUserInputEvents);
}

bool MainWindow::reportDocumentLoadingProgress(const MindMapDocument::LoadProgress& progress) {
    if (!m_loading) return true;
    const QString detail = progress.stage == MindMapDocument::LoadProgress::Stage::Reading
        ? QStringLiteral("正在读取文件…")
        : QStringLiteral("正在解析文件…");
    setLoadingDetail(detail, false);
    pumpLoadingUi();
    m_loadingLastUiMs = QDateTime::currentMSecsSinceEpoch();
    return true;
}

bool MainWindow::reportLoadingProgress(const MindMapIO::LoadProgress& progress) {
    if (!m_loading) return true;

    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    const int stageKey = static_cast<int>(progress.stage);
    // 布局阶段只有几步（布局/整理/概要/连线），每一步都刷新，保证大画布期间界面有响应。
    const bool layoutStep = progress.stage == MindMapIO::LoadProgress::Stage::Layout;
    const bool important = layoutStep || stageKey != m_loadingLastStage || progress.current <= 1
        || (progress.total > 0 && progress.current >= progress.total);
    // 大型画布可能成千上万个节点，节流到约 30fps，避免每个节点都重排界面。
    if (!important && now - m_loadingLastUiMs < 33) return true;

    auto withCanvas = [this](const QString& text) {
        return m_loadingCanvasLabel.isEmpty()
            ? text
            : m_loadingCanvasLabel + QStringLiteral(" · ") + text;
    };

    QString detail;
    bool determinate = false;
    int current = 0;
    int total = 0;
    switch (progress.stage) {
    case MindMapIO::LoadProgress::Stage::Parsing:
        detail = withCanvas(QStringLiteral("正在读取画布…"));
        break;
    case MindMapIO::LoadProgress::Stage::BuildingNodes:
        detail = withCanvas(QStringLiteral("正在创建节点 %1 / %2")
                                .arg(progress.current).arg(progress.total));
        determinate = true;
        current = progress.current;
        total = progress.total;
        break;
    case MindMapIO::LoadProgress::Stage::Finalizing:
        detail = withCanvas(QStringLiteral("正在完成内容恢复…"));
        break;
    case MindMapIO::LoadProgress::Stage::Layout:
        detail = withCanvas(QStringLiteral("正在计算布局…"));
        break;
    }

    m_loadingLastStage = stageKey;
    m_loadingLastUiMs = now;
    setLoadingDetail(detail, determinate, current, total);
    pumpLoadingUi();
    return true;
}

bool MainWindow::activateCanvasWithOverlay(const QString& id, const QString& title) {
    if (!m_document || !m_workspace || id.isEmpty() || m_loading) return false;
    if (!m_document->canvas(id)) return false;

    // 已加载画布切换是瞬时的，不显示浮层；只有首次反序列化/布局才需要进度。
    if (m_workspace->isCanvasLoaded(id)) return m_workspace->activateCanvas(id);

    beginLoading(title, QStringLiteral("正在准备画布…"));
    setLoadingContext(m_document, id);
    const bool ok = m_workspace->activateCanvasWithProgress(
        id, [this](const MindMapIO::LoadProgress& progress) {
            return reportLoadingProgress(progress);
        });
    endLoading();
    return ok;
}

// 新建/打开/导入共用的文档替换入口：释放旧运行时，接管新文档，重新绑定当前画布。
// 调用方负责已经完成保存询问，并在成功后按来源发送插件的 documentLoaded 通知。
void MainWindow::replaceDocument(MindMapDocument* newDoc) {
    if (!newDoc || !m_workspace) {
        delete newDoc;
        return;
    }

    m_replacingDocument = true;
    // 先解除本窗口和插件桥对旧画布指针的引用：释放运行时会逐个删除视图/场景/撤销栈，
    // 期间若还有 selectionChanged 等信号到达，回调看到的是空指针而不是悬空对象。
    m_scene = nullptr;
    m_view = nullptr;
    m_undoStack = nullptr;
    if (m_pluginHost) m_pluginHost->setCurrentCanvas(nullptr, nullptr, nullptr);
    // setDocument(nullptr) 会释放全部运行时并把工作区的文档指针置空，之后再删旧文档，
    // 不会出现工作区仍指向已删除文档的过渡窗口。
    m_workspace->setDocument(nullptr);
    MindMapNode::setUndoStack(nullptr);

    delete m_document;
    m_document = newDoc;

    // setDocument 同步创建初始画布并发出 viewCreated/currentCanvasChanged；
    // 连接已在构造函数中完成，currentCanvasChanged 会调用 bindCurrentCanvas()。
    m_workspace->setDocument(m_document);
    m_replacingDocument = false;

    bindCurrentCanvas();
    updateTitle();
}

MainWindow::~MainWindow() {
    // 记住侧边栏开关状态，下次启动恢复。
    {
        QSettings settings;
        settings.setValue(QStringLiteral("pluginSidebarVisible"), m_pluginSidebarVisible);
    }
    // 先让插件有机会收手（断开自己连的信号），再销毁管理器。
    // 注意 PluginManager 故意不卸载 dll —— 详见 PluginManager.cpp 的说明。
    if (m_pluginManager) {
        m_pluginManager->shutdown();
        delete m_pluginManager;
        m_pluginManager = nullptr;
    }
    // 工作区持有文档画布的运行时对象，先解除窗口持有的画布指针，再释放运行时，
    // 最后销毁文档。工作区本身是子对象，会在窗口析构的后续阶段自动删除。
    if (m_workspace) {
        m_scene = nullptr;
        m_view = nullptr;
        m_undoStack = nullptr;
        if (m_pluginHost) m_pluginHost->setCurrentCanvas(nullptr, nullptr, nullptr);
        m_workspace->setDocument(nullptr);
    }
    delete m_document;
    m_document = nullptr;
}

// 【新增】更新编辑按钮显示状态
void MainWindow::updateEditButtonsVisibility() {
    updateFloatingEditToolbar();
}

void MainWindow::focusCurrentCanvas() {
    if (!m_view) return;
    // 模态对话框或弹出菜单仍打开时不要抢焦点；记下来，等它们关闭后再交回。
    if (QApplication::activeModalWidget() || QApplication::activePopupWidget()) {
        m_canvasFocusPending = true;
        return;
    }
    if (!isActiveWindow()) {
        m_canvasFocusPending = true;
        return;
    }
    m_canvasFocusPending = false;
    // 如果仍在节点文本编辑中，键盘焦点应回到编辑文本，而不是只回到画布。
    if (m_scene) {
        if (MindMapNode* editingNode = MindMapNode::findEditingNode(m_scene)) {
            if (editingNode->editingTextBlock() && editingNode->editingTextBlock()->textItem()) {
                editingNode->editingTextBlock()->textItem()->setFocus();
                return;
            }
        }
    }
    m_view->setFocus();
}

void MainWindow::updateFloatingEditToolbar() {
    if (!m_floatingEditToolbar || !m_view || !m_scene || !m_toolbar) return;
    if (m_loading) {
        m_floatingEditToolbar->hide();
        return;
    }

    MindMapNode* editingNode = MindMapNode::findEditingNode(m_scene);
    if (!editingNode || !editingNode->isEditing()) {
        m_floatingEditToolbar->hide();
        return;
    }

    m_floatingEditToolbar->adjustSize();
    QRectF sceneRect = editingNode->mapRectToScene(editingNode->boundingRect());
    QRect viewportRect = m_view->mapFromScene(sceneRect).boundingRect();
    QPoint topLeft = m_view->viewport()->mapTo(this, viewportRect.topLeft());
    QPoint bottomRight = m_view->viewport()->mapTo(this, viewportRect.bottomRight());
    QRect nodeRect(topLeft, bottomRight);

    QSize toolbarSize = m_floatingEditToolbar->sizeHint();
    if (!toolbarSize.isValid() || toolbarSize.isEmpty()) {
        toolbarSize = m_floatingEditToolbar->size();
    }

    const int margin = 10;
    int x = nodeRect.center().x() - toolbarSize.width() / 2;
    int y = nodeRect.top() - toolbarSize.height() - margin;
    const int minY = m_toolbar->geometry().bottom() + margin;
    if (y < minY) {
        y = nodeRect.bottom() + margin;
    }

    x = qBound(margin, x, qMax(margin, width() - toolbarSize.width() - margin));
    y = qBound(minY, y, qMax(minY, height() - toolbarSize.height() - margin));

    m_floatingEditToolbar->move(x, y);
    m_floatingEditToolbar->show();
    m_floatingEditToolbar->raise();
}

// 【新增】加粗
void MainWindow::onBold() {
    auto* editingNode = MindMapNode::findEditingNode(m_scene);
    if (!editingNode || !editingNode->editingTextBlock()) return;

    auto* textItem = editingNode->editingTextBlock()->textItem();
    int blockIdx = editingNode->blockIndex(editingNode->editingTextBlock());
    QString oldHtml = textItem->toHtml();
    int cursorPos = textItem->textCursor().position();

    QTextCursor cursor = textItem->textCursor();
    // 按“实际生效”的字重取反：默认 700 的根节点/1 级即使没有显式字符格式，
    // 也要能一键切回常规；默认 400 的节点照旧切到粗体。
    const QTextCharFormat currentFormat = cursor.charFormat();
    const bool hasExplicitWeight = currentFormat.hasProperty(QTextFormat::FontWeight);
    const bool currentlyBold = hasExplicitWeight ? currentFormat.fontWeight() >= QFont::Bold
                                                 : textItem->font().weight() >= QFont::Bold;
    if (!cursor.hasSelection()) {
        // 如果没有选中文本，设置后续输入为粗体/常规
        QTextCharFormat fmt;
        fmt.setFontWeight(currentlyBold ? QFont::Normal : QFont::Bold);
        textItem->mergeCurrentCharFormat(fmt);
    } else {
        QTextCharFormat fmt;
        fmt.setFontWeight(currentlyBold ? QFont::Normal : QFont::Bold);
        cursor.mergeCharFormat(fmt);
        textItem->setTextCursor(cursor);
    }

    // 【修复】将格式变更推入 undo 栈
    QString newHtml = textItem->toHtml();
    if (oldHtml != newHtml && m_undoStack && blockIdx >= 0) {
        m_undoStack->push(new FormatTextCommand(editingNode, blockIdx, oldHtml, newHtml, cursorPos, m_scene));
    }

    textItem->setFocus();
}

// 【新增】斜体
void MainWindow::onItalic() {
    auto* editingNode = MindMapNode::findEditingNode(m_scene);
    if (!editingNode || !editingNode->editingTextBlock()) return;

    auto* textItem = editingNode->editingTextBlock()->textItem();
    int blockIdx = editingNode->blockIndex(editingNode->editingTextBlock());
    QString oldHtml = textItem->toHtml();
    int cursorPos = textItem->textCursor().position();

    QTextCursor cursor = textItem->textCursor();
    if (!cursor.hasSelection()) {
        QTextCharFormat fmt;
        fmt.setFontItalic(!cursor.charFormat().fontItalic());
        textItem->mergeCurrentCharFormat(fmt);
    } else {
        QTextCharFormat fmt;
        fmt.setFontItalic(!cursor.charFormat().fontItalic());
        cursor.mergeCharFormat(fmt);
        textItem->setTextCursor(cursor);
    }

    // 【修复】将格式变更推入 undo 栈
    QString newHtml = textItem->toHtml();
    if (oldHtml != newHtml && m_undoStack && blockIdx >= 0) {
        m_undoStack->push(new FormatTextCommand(editingNode, blockIdx, oldHtml, newHtml, cursorPos, m_scene));
    }

    textItem->setFocus();
}

// 【新增】下划线
void MainWindow::onUnderline() {
    auto* editingNode = MindMapNode::findEditingNode(m_scene);
    if (!editingNode || !editingNode->editingTextBlock()) return;

    auto* textItem = editingNode->editingTextBlock()->textItem();
    int blockIdx = editingNode->blockIndex(editingNode->editingTextBlock());
    QString oldHtml = textItem->toHtml();
    int cursorPos = textItem->textCursor().position();

    QTextCursor cursor = textItem->textCursor();
    if (!cursor.hasSelection()) {
        QTextCharFormat fmt;
        fmt.setFontUnderline(!cursor.charFormat().fontUnderline());
        textItem->mergeCurrentCharFormat(fmt);
    } else {
        QTextCharFormat fmt;
        fmt.setFontUnderline(!cursor.charFormat().fontUnderline());
        cursor.mergeCharFormat(fmt);
        textItem->setTextCursor(cursor);
    }

    // 将格式变更推入 undo 栈
    QString newHtml = textItem->toHtml();
    if (oldHtml != newHtml && m_undoStack && blockIdx >= 0) {
        m_undoStack->push(new FormatTextCommand(editingNode, blockIdx, oldHtml, newHtml, cursorPos, m_scene));
    }

    textItem->setFocus();
}

// 【新增】文字高亮（背景色）
void MainWindow::onHighlight() {
    auto* editingNode = MindMapNode::findEditingNode(m_scene);
    if (!editingNode || !editingNode->editingTextBlock()) return;

    auto* textItem = editingNode->editingTextBlock()->textItem();
    int blockIdx = editingNode->blockIndex(editingNode->editingTextBlock());
    QString oldHtml = textItem->toHtml();
    int cursorPos = textItem->textCursor().position();

    /* Color selection is handled by the toolbar's drop-down button.
    QColor currentBg = textItem->textCursor().charFormat().background().color();
    if (!currentBg.isValid() || currentBg == Qt::transparent) {
        currentBg = QColor(255, 255, 0); // 默认黄色高亮
    }

    QColor color = QColorDialog::getColor(currentBg, this, "选择高亮颜色");
    if (!color.isValid()) return;

    */
    const QColor color = m_highlightColor;
    QTextCursor cursor = textItem->textCursor();
    bool removeHighlight = false;
    if (cursor.hasSelection()) {
        QTextDocument* document = textItem->document();
        bool hasTextCharacter = false;
        bool allCharactersMatch = true;
        const int selectionStart = cursor.selectionStart();
        const int selectionEnd = cursor.selectionEnd();
        for (QTextBlock block = document->begin(); block.isValid() && allCharactersMatch; block = block.next()) {
            for (QTextBlock::iterator iterator = block.begin(); iterator != block.end(); ++iterator) {
                const QTextFragment fragment = iterator.fragment();
                if (!fragment.isValid()) continue;

                const int fragmentStart = fragment.position();
                const int fragmentEnd = fragmentStart + fragment.length();
                if (fragmentEnd <= selectionStart || fragmentStart >= selectionEnd) continue;

                hasTextCharacter = true;
                const QBrush background = fragment.charFormat().background();
                if (background.style() == Qt::NoBrush || background.color() != color) {
                    allCharactersMatch = false;
                    break;
                }
            }
        }
        removeHighlight = hasTextCharacter && allCharactersMatch;
    }
    if (!cursor.hasSelection()) {
        QTextCharFormat fmt;
        fmt.setBackground(removeHighlight ? Qt::NoBrush : QBrush(color));
        textItem->mergeCurrentCharFormat(fmt);
    } else {
        QTextCharFormat fmt;
        fmt.setBackground(removeHighlight ? Qt::NoBrush : QBrush(color));
        cursor.mergeCharFormat(fmt);
        textItem->setTextCursor(cursor);
    }

    // 将格式变更推入 undo 栈
    QString newHtml = textItem->toHtml();
    if (oldHtml != newHtml && m_undoStack && blockIdx >= 0) {
        m_undoStack->push(new FormatTextCommand(editingNode, blockIdx, oldHtml, newHtml, cursorPos, m_scene));
    }

    textItem->setFocus();
}

// 【新增】添加同级节点
void MainWindow::onHighlightColorRequested() {
    const QColor color = QColorDialog::getColor(m_highlightColor, this, QStringLiteral("选择高亮颜色"));
    if (!color.isValid()) return;
    m_highlightColor = color;
    if (m_floatingEditToolbar) m_floatingEditToolbar->setHighlightColor(color);
}

void MainWindow::onAddSibling() {
    if (!m_scene) return;
    if (m_view && m_view->selectedNodeCount() > 1) return;
    // 查找当前选中的节点
    MindMapNode* selectedNode = nullptr;
    for (auto* item : m_scene->items()) {
        if (auto* node = dynamic_cast<MindMapNode*>(item)) {
            if (node->isNodeSelected()) {
                selectedNode = node;
                break;
            }
        }
    }
    if (!selectedNode) return;

    // 如果正在编辑，先结束编辑
    if (selectedNode->isEditing()) {
        selectedNode->finishEdit();
    }

    // 模拟 Enter 键行为
    if (m_undoStack) {
        m_undoStack->push(new AddSiblingCommand(selectedNode, m_scene));
    } else {
        MindMapNode* newNode = nullptr;
        if (selectedNode->parentNode()) {
            auto siblings = selectedNode->parentNode()->childNodes();
            int idx = siblings.indexOf(selectedNode);
            newNode = new MindMapNode("", nullptr);
            if (idx >= 0) {
                selectedNode->parentNode()->insertChild(idx + 1, newNode);
            } else {
                selectedNode->parentNode()->addChild(newNode);
            }
        } else {
            newNode = new MindMapNode("", selectedNode);
        }
        if (newNode) {
            m_scene->addItem(newNode);
            MindMapNode* root = selectedNode->getRoot();
            relayout(root);
            selectedNode->setNodeSelected(false);
            newNode->setNodeSelected(true);
        }
    }
}

// 【新增】添加子节点
void MainWindow::onAddChild() {
    if (!m_scene) return;
    if (m_view && m_view->selectedNodeCount() > 1) return;
    // 查找当前选中的节点
    MindMapNode* selectedNode = nullptr;
    for (auto* item : m_scene->items()) {
        if (auto* node = dynamic_cast<MindMapNode*>(item)) {
            if (node->isNodeSelected()) {
                selectedNode = node;
                break;
            }
        }
    }
    if (!selectedNode) return;

    // 如果正在编辑，先结束编辑
    if (selectedNode->isEditing()) {
        selectedNode->finishEdit();
    }

    // 模拟 Tab 键行为
    if (m_undoStack) {
        m_undoStack->push(new AddChildCommand(selectedNode, m_scene));
    } else {
        auto* newNode = new MindMapNode("", selectedNode);
        m_scene->addItem(newNode);
        MindMapNode* root = selectedNode->getRoot();
        relayout(root);
        selectedNode->setNodeSelected(false);
        newNode->setNodeSelected(true);
    }
}

// 【新增】为选中的多个节点创建概要
void MainWindow::onAddSummary() {
    if (!m_view || !m_scene) return;
    // 先结束编辑：创建概要要读节点的最终尺寸，编辑中的尺寸是临时的。
    for (auto* item : m_scene->items()) {
        if (auto* node = dynamic_cast<MindMapNode*>(item)) {
            if (node->isEditing()) node->finishEdit();
        }
    }
    m_view->createSummaryFromSelection();
}

// 【新增】为选中的节点创建关系连线
// 规则：0 个选中=按钮无效；1 个=进入连线模式（单向箭头，从该节点出发）；
//       2 个=直接建立双向箭头连线；≥3 个=按钮无效。
void MainWindow::onAddLink() {
    if (!m_view || !m_scene) return;
    // 已在连线模式：再点一次按钮=取消。
    if (m_view->isInLinkMode()) {
        m_view->cancelLinkMode();
        return;
    }
    const int selected = m_view->selectedNodeCount();
    if (selected == 1) {
        // 先结束编辑：连线起点取的是节点的最终位置。
        for (auto* item : m_scene->items()) {
            if (auto* node = dynamic_cast<MindMapNode*>(item)) {
                if (node->isEditing()) node->finishEdit();
            }
        }
        MindMapNode* from = m_view->selectedNodes().isEmpty() ? nullptr : m_view->selectedNodes().first();
        if (from) m_view->startLinkMode(from);
        return;
    }
    if (selected == 2) {
        for (auto* item : m_scene->items()) {
            if (auto* node = dynamic_cast<MindMapNode*>(item)) {
                if (node->isEditing()) node->finishEdit();
            }
        }
        m_view->createRelationshipFromSelection();
        return;
    }
    // 0 或 ≥3：无效，什么都不做（按钮平时也是灰的，这里兜底）。
}

// 【新增】按节点选中数量刷新连线按钮可用态
void MainWindow::updateAddLinkButtonState() {
    if (!m_addLinkBtn || !m_view) return;
    const int selected = m_view->selectedNodeCount();
    m_addLinkBtn->setEnabled(selected == 1 || selected == 2);
}

// 【新增】整理布局（全局重排）
void MainWindow::onArrange() {
    MindMapNode* root = findRoot();
    if (!root || !m_view) return;

    // 【调试】打印当前根节点位置
    qDebug() << "[onArrange] Before: root pos =" << root->pos();

    relayout(root);

    // 【调试】打印重排后根节点位置
    qDebug() << "[onArrange] After: root pos =" << root->pos();

    m_view->centerOn(root);
    m_view->ensureSceneRectContains();
    if (m_scene) m_scene->update();
}

void MainWindow::onSettings() {
    openSettingsAtPage(QStringLiteral("node"));
}

// pageId：设置窗口左侧导航的页 id（"node"/"paragraph"/"relationship"/
// "theme"/"operation"/"plugins"/"update"）。
void MainWindow::openSettingsAtPage(const QString& pageId) {
    MindMapNode* root = findRoot();
    if (!root) return;
    if (!m_document) return;
    // 背景设置即时生效；取消时按这里的快照恢复（含文档脏状态）。
    const QVector<CanvasBackground> backgroundSnapshot = m_document->canvasBackgroundsSnapshot();
    const bool unifiedSnapshot = m_document->backgroundUnified();
    const bool dirtySnapshot = m_document->isDirty();
    MindMapSettingsDialog dialog(
        root,
        m_pluginManager ? m_pluginManager->records() : QList<PluginLoadRecord>(),
        m_pluginManager ? m_pluginManager->settingsPages() : QList<PluginSettingsPage>(),
        m_document,
        m_view && m_view->viewport() ? m_view->viewport()->size() : QSize(),
        this);
    connect(&dialog, &MindMapSettingsDialog::themeChanged, this, [this](bool dark) {
        UiColors::setDarkMode(dark);
        applyTheme(dark);
    });
    auto refreshAfterStyleChange = [this, root]() {
        const QRectF previousSceneRect = m_scene ? m_scene->sceneRect() : QRectF();
        const bool canRestoreView = m_view && m_view->viewport();
        const QPoint viewportCenter = canRestoreView
            ? m_view->viewport()->rect().center() : QPoint();
        const QPointF oldRootCenter = root->mapToScene(root->boundingRect().center());
        const QPointF oldSceneCenter = canRestoreView
            ? m_view->mapToScene(viewportCenter) : QPointF();
        // 保存根节点相对视口中心的场景偏移，而不是保存绝对场景中心。
        // 节点尺寸变化会触发布局，绝对场景坐标不再对应原来的视觉内容。
        const QPointF rootOffset = oldRootCenter - oldSceneCenter;
        root->clearEdges();
        // layoutTree() 的 y 参数是「子树顶部」，规范原点是 (0, 0)。
        // 传入 root->pos() 会让根节点每次刷新都向下累积偏移，最终在别处
        // 重建布局时一次性弹回；下面的 rootOffset 补偿已经把视觉接住了。
        root->layoutTree(0, 0);
        root->adjustLayout();
        // adjustLayout 可能再移动整棵子树，概要几何必须在最终位置上重算。
        root->updateAllSummaryGeometry();
        // adjustLayout 可能再次移动整棵子树，必须在最终位置上重建连线。
        root->clearEdges();
        root->updateAllEdges();
        if (m_scene && previousSceneRect.isValid()) {
            QRectF contentRect = subtreeSceneRect(root);
            if (contentRect.isValid()) {
                contentRect.adjust(-200, -200, 200, 200);
                QRectF nextSceneRect = previousSceneRect.united(contentRect);
                // 应用样式不能让已有画布缩小，避免视口跳回初始范围。
                nextSceneRect.setWidth(qMax(nextSceneRect.width(), previousSceneRect.width()));
                nextSceneRect.setHeight(qMax(nextSceneRect.height(), previousSceneRect.height()));
                m_scene->setSceneRect(nextSceneRect);
            }
        }
        if (canRestoreView) {
            const QPointF newRootCenter = root->mapToScene(root->boundingRect().center());
            m_view->centerOn(newRootCenter - rootOffset);
        }
        if (m_scene) m_scene->update();
    };
    connect(&dialog, &MindMapSettingsDialog::stylesApplied, this,
            [this, root, refreshAfterStyleChange](const MindMapLevelStyles& before,
                                                   const MindMapLevelStyles& after) {
        if (m_undoStack) {
            m_undoStack->push(new ApplyStylesCommand(root, before, after,
                                                     refreshAfterStyleChange));
        } else {
            refreshAfterStyleChange();
        }
    });
    // 「应用到所有画布」：只处理当前文档已有的画布（含隐藏、未加载）。未加载画布没有
    // 运行时，直接更新其持久化 root JSON 里的 styles 字段；一次撤销/重做让全部画布一起回退。
    auto applyStylesToCanvas = [this](const QString& canvasId,
                                      const MindMapLevelStyles& styles) -> bool {
        if (!m_document || !m_workspace) return false;
        if (!m_document->canvas(canvasId)) return false;
        if (m_workspace->applyStylesToLoadedCanvas(canvasId, styles)) return true;
        // 未加载：从持久化 JSON 读出并替换 styles。
        QJsonObject root = m_document->canvas(canvasId)->root;
        root["styles"] = styles.toJson();
        return m_document->setCanvasRoot(canvasId, root);
    };
    connect(&dialog, &MindMapSettingsDialog::stylesAppliedToAllCanvases, this,
            [this, refreshAfterStyleChange, applyStylesToCanvas](const MindMapLevelStyles& styles) {
        if (!m_document || !m_workspace) return;
        QVector<ApplyStylesToAllCanvasesCommand::Change> changes;
        const QVector<CanvasData> canvases = m_document->canvases();
        for (const CanvasData& canvas : canvases) {
            MindMapLevelStyles before;
            if (!m_workspace->loadedCanvasStyles(canvas.id, &before)) {
                before = MindMapLevelStyles::fromJson(canvas.root.value("styles").toObject());
            }
            if (before.toJson() == styles.toJson()) continue;
            changes.append({canvas.id, before, styles});
        }
        if (changes.isEmpty()) return;
        auto setDocumentDirty = [this](bool dirty) {
            if (m_document) m_document->setFileDirty(dirty);
        };
        auto refresh = [this, refreshAfterStyleChange]() {
            refreshAfterStyleChange();
            updateTitle();
        };
        if (m_undoStack) {
            const bool previousDirty = m_document ? m_document->isDirty() : false;
            m_undoStack->push(new ApplyStylesToAllCanvasesCommand(
                changes, previousDirty, applyStylesToCanvas, setDocumentDirty, refresh));
        } else {
            for (const auto& change : changes) applyStylesToCanvas(change.canvasId, styles);
            setDocumentDirty(true);
            refresh();
        }
    });
    connect(&dialog, &MindMapSettingsDialog::layoutRefreshRequested, this,
            refreshAfterStyleChange);
    // 小地图显示方式即时生效：不必关掉对话框就能看到小地图显/隐。
    connect(&dialog, &MindMapSettingsDialog::miniMapModeChanged, this, [this]() {
        if (m_view) m_view->reloadMiniMapSettings();
    });
    // 连线外观即时生效：重载样式缓存并刷新画布上所有连线。
    connect(&dialog, &MindMapSettingsDialog::relationshipStyleChanged, this, []() {
        MindMapRelationshipItem::loadStylePreferences();
        MindMapRelationshipItem::refreshAllAppearance();
    });
    // 画布背景即时生效：写进文档、刷新已加载视图，标题/脏点跟着更新。
    connect(&dialog, &MindMapSettingsDialog::canvasBackgroundChanged, this,
            [this](const CanvasBackground& background, bool unifyToAll) {
        if (!m_document) return;
        if (unifyToAll) {
            m_document->applyBackgroundToAllCanvases(background);
        } else {
            m_document->setCanvasBackground(m_document->currentCanvasId(), background);
        }
        applyCanvasBackgroundToViews();
        updateTitle();
    });
    connect(&dialog, &MindMapSettingsDialog::backgroundUnificationChanged, this,
            [this](bool unified) {
        if (!m_document) return;
        m_document->setBackgroundUnified(unified);
        if (unified) {
            // 打开统一：把当前画布的背景立刻套到所有画布。
            m_document->applyBackgroundToAllCanvases(
                m_document->canvasBackground(m_document->currentCanvasId()));
        }
        applyCanvasBackgroundToViews();
        updateTitle();
    });
    dialog.setCurrentPageById(pageId);
    const int result = dialog.exec();
    if (result != QDialog::Accepted) {
        CanvasBackgroundController::rollback(*m_document, backgroundSnapshot, unifiedSnapshot,
                                            dirtySnapshot);
        applyCanvasBackgroundToViews();
        updateTitle();
    }
}

// 把文档里每张画布的背景同步到对应已加载视图（含隐藏画布）。
void MainWindow::applyCanvasBackgroundToViews() {
    if (!m_document || !m_workspace) return;
    QVector<CanvasBackgroundController::ViewEntry> entries;
    const auto loaded = m_workspace->loadedViewEntries();
    entries.reserve(loaded.size());
    for (const auto& entry : loaded) {
        entries.append({entry.first, entry.second});
    }
    CanvasBackgroundController::applyAll(*m_document, entries);
}

// 【新增】对齐方式辅助函数
static void applyAlignment(MindMapTextItem* textItem, Qt::Alignment alignment) {
    QTextCursor cursor = textItem->textCursor();
    if (cursor.hasSelection()) {
        // 对选中的所有段落应用对齐
        int start = cursor.selectionStart();
        int end = cursor.selectionEnd();
        cursor.setPosition(start);
        do {
            QTextBlockFormat blockFmt = cursor.blockFormat();
            blockFmt.setAlignment(alignment);
            cursor.setBlockFormat(blockFmt);
            if (!cursor.movePosition(QTextCursor::NextBlock)) break;
        } while (cursor.position() < end && cursor.position() > start);
    } else {
        // 对当前段落应用对齐
        QTextBlockFormat blockFmt = cursor.blockFormat();
        blockFmt.setAlignment(alignment);
        cursor.setBlockFormat(blockFmt);
    }
    textItem->setTextCursor(cursor);
    // 【关键】触发重绘以确保对齐效果立即显示
    textItem->update();
}

// 【新增】左对齐
void MainWindow::onAlignLeft() {
    auto* editingNode = MindMapNode::findEditingNode(m_scene);
    if (!editingNode || !editingNode->editingTextBlock()) return;

    auto* textItem = editingNode->editingTextBlock()->textItem();
    int blockIdx = editingNode->blockIndex(editingNode->editingTextBlock());
    QString oldHtml = textItem->toHtml();
    int cursorPos = textItem->textCursor().position();

    applyAlignment(textItem, Qt::AlignLeft);

    QString newHtml = textItem->toHtml();
    if (oldHtml != newHtml && m_undoStack && blockIdx >= 0) {
        m_undoStack->push(new FormatTextCommand(editingNode, blockIdx, oldHtml, newHtml, cursorPos, m_scene));
    }
    textItem->setFocus();
}

// 【新增】居中对齐
void MainWindow::onAlignCenter() {
    auto* editingNode = MindMapNode::findEditingNode(m_scene);
    if (!editingNode || !editingNode->editingTextBlock()) return;

    auto* textItem = editingNode->editingTextBlock()->textItem();
    int blockIdx = editingNode->blockIndex(editingNode->editingTextBlock());
    QString oldHtml = textItem->toHtml();
    int cursorPos = textItem->textCursor().position();

    applyAlignment(textItem, Qt::AlignCenter);

    QString newHtml = textItem->toHtml();
    if (oldHtml != newHtml && m_undoStack && blockIdx >= 0) {
        m_undoStack->push(new FormatTextCommand(editingNode, blockIdx, oldHtml, newHtml, cursorPos, m_scene));
    }
    textItem->setFocus();
}

// 【新增】右对齐
void MainWindow::onAlignRight() {
    auto* editingNode = MindMapNode::findEditingNode(m_scene);
    if (!editingNode || !editingNode->editingTextBlock()) return;

    auto* textItem = editingNode->editingTextBlock()->textItem();
    int blockIdx = editingNode->blockIndex(editingNode->editingTextBlock());
    QString oldHtml = textItem->toHtml();
    int cursorPos = textItem->textCursor().position();

    applyAlignment(textItem, Qt::AlignRight);

    QString newHtml = textItem->toHtml();
    if (oldHtml != newHtml && m_undoStack && blockIdx >= 0) {
        m_undoStack->push(new FormatTextCommand(editingNode, blockIdx, oldHtml, newHtml, cursorPos, m_scene));
    }
    textItem->setFocus();
}

// 【新增】两端对齐
void MainWindow::onAlignJustify() {
    auto* editingNode = MindMapNode::findEditingNode(m_scene);
    if (!editingNode || !editingNode->editingTextBlock()) return;

    auto* textItem = editingNode->editingTextBlock()->textItem();
    int blockIdx = editingNode->blockIndex(editingNode->editingTextBlock());
    QString oldHtml = textItem->toHtml();
    int cursorPos = textItem->textCursor().position();

    applyAlignment(textItem, Qt::AlignJustify);

    QString newHtml = textItem->toHtml();
    if (oldHtml != newHtml && m_undoStack && blockIdx >= 0) {
        m_undoStack->push(new FormatTextCommand(editingNode, blockIdx, oldHtml, newHtml, cursorPos, m_scene));
    }
    textItem->setFocus();
}

// 【新增】文字颜色
void MainWindow::onTextColor() {
    auto* editingNode = MindMapNode::findEditingNode(m_scene);
    if (!editingNode || !editingNode->editingTextBlock()) return;

    auto* textItem = editingNode->editingTextBlock()->textItem();
    int blockIdx = editingNode->blockIndex(editingNode->editingTextBlock());
    QString oldHtml = textItem->toHtml();
    int cursorPos = textItem->textCursor().position();

    QColor currentColor = textItem->textCursor().charFormat().foreground().color();
    if (!currentColor.isValid()) currentColor = Qt::black;

    QColor color = QColorDialog::getColor(currentColor, this, "选择文字颜色");
    if (!color.isValid()) return;

    QTextCursor cursor = textItem->textCursor();
    if (!cursor.hasSelection()) {
        QTextCharFormat fmt;
        fmt.setForeground(color);
        textItem->mergeCurrentCharFormat(fmt);
    } else {
        QTextCharFormat fmt;
        fmt.setForeground(color);
        cursor.mergeCharFormat(fmt);
        textItem->setTextCursor(cursor);
    }

    // 【修复】将格式变更推入 undo 栈
    QString newHtml = textItem->toHtml();
    if (oldHtml != newHtml && m_undoStack && blockIdx >= 0) {
        m_undoStack->push(new FormatTextCommand(editingNode, blockIdx, oldHtml, newHtml, cursorPos, m_scene));
    }

    textItem->setFocus();
}

// 【新增】更新工具栏按钮样式（主题切换时调用）
void MainWindow::updateToolbarButtonStyles() {
    if (!m_toolbarLayout) {
        return;
    }

    // 【修复】递归查找所有 IconTextButton（包括嵌套在容器中的，如图片/公式按钮）
    QQueue<QObject*> queue;
    for (int i = 0; i < m_toolbarLayout->count(); ++i) {
        if (QLayoutItem* item = m_toolbarLayout->itemAt(i)) {
            if (QWidget* widget = item->widget()) {
                queue.enqueue(widget);
            }
        }
    }
    // 侧边栏里的插件按钮不在工具栏布局里，单独作为根节点入队。
    if (m_pluginSidebar) {
        queue.enqueue(m_pluginSidebar);
    }

    while (!queue.isEmpty()) {
        QObject* obj = queue.dequeue();
        if (auto* btn = qobject_cast<IconTextButton*>(obj)) {
            btn->applyStyleSheet();
        }
        // 递归查找子对象
        for (QObject* child : obj->children()) {
            queue.enqueue(child);
        }
    }

}

void MainWindow::checkEULA() {
    QSettings settings(ORG_NAME, QString("leap"));
    if (settings.value(QString("eulaAccepted"), false).toBool()) return;

    QDialog eulaDlg(this);
    eulaDlg.setWindowTitle(QString("许可证"));
    eulaDlg.setMinimumSize(620, 480);

    QVBoxLayout* dlgLayout = new QVBoxLayout(&eulaDlg);

    QLabel* titleLbl = new QLabel(QString("欢迎使用 leap 思维导图！"), &eulaDlg);
    QFont tf = titleLbl->font();
    tf.setBold(true);
    tf.setPointSize(12);
    titleLbl->setFont(tf);
    dlgLayout->addWidget(titleLbl);

    QPlainTextEdit* textEdit = new QPlainTextEdit(&eulaDlg);
    textEdit->setReadOnly(true);
    textEdit->setPlainText(buildEulaText());
    dlgLayout->addWidget(textEdit);

    QHBoxLayout* btnLayout = new QHBoxLayout();
    btnLayout->addStretch();
    QPushButton* agreeBtn = new QPushButton(QString("同意"), &eulaDlg);
    QPushButton* rejectBtn = new QPushButton(QString("拒绝"), &eulaDlg);
    btnLayout->addWidget(agreeBtn);
    btnLayout->addWidget(rejectBtn);
    dlgLayout->addLayout(btnLayout);

    connect(agreeBtn, &QPushButton::clicked, &eulaDlg, &QDialog::accept);
    connect(rejectBtn, &QPushButton::clicked, &eulaDlg, &QDialog::reject);

    if (eulaDlg.exec() != QDialog::Accepted) {
        QTimer::singleShot(0, QCoreApplication::instance(), &QCoreApplication::quit);
        return;
    }
    settings.setValue(QString("eulaAccepted"), true);
}

void MainWindow::onNew() {
    if (m_loading) return;
    auto choice = askSaveChanges();
    if (choice == MainWindow::SaveChoice::Cancelled) return;

    const QString oldPath = m_document ? m_document->filePath() : QString();
    if (choice == MainWindow::SaveChoice::Discarded) {
        deleteBackupForFile(oldPath);
    }

    // 新文档：文档模型负责默认节点树；运行时由 replaceDocument() 重建。
    // 同样走预载→接管，保证新建与打开/切换的加载路径一致。
    MindMapDocument fresh = MindMapDocument::createNew();
    const QString freshId = fresh.currentCanvasId();
    beginLoading(QStringLiteral("正在打开思维导图"), QStringLiteral("正在准备画布…"));
    setLoadingContext(&fresh, freshId);
    const bool preloaded = m_workspace->preloadCanvas(
        fresh, freshId, [this](const MindMapIO::LoadProgress& progress) {
            return reportLoadingProgress(progress);
        });
    endLoading();
    if (!preloaded) {
        m_workspace->discardPreloadedCanvas();
        QMessageBox::warning(this, QStringLiteral("新建文档"),
                             QStringLiteral("无法创建默认画布，未新建文档。"));
        return;
    }
    replaceDocument(new MindMapDocument(fresh));
    updateTitle();
    if (m_pluginHost) m_pluginHost->notifyDocumentLoaded(QString());
}

void MainWindow::onSave() {
    if (m_loading) return;
    const QString filePath = m_document ? m_document->filePath() : QString();
    if (filePath.isEmpty()) {
        onSaveAs();
        return;
    }
    performSave(filePath);
}

void MainWindow::onSaveAs() {
    QString filePath = QFileDialog::getSaveFileName(this, QString("保存思维导图"),
                                                    QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation),
                                                    MindMapIO::fileFilter());
    if (filePath.isEmpty()) return;

    filePath = MindMapIO::ensureExtension(filePath);
    // performSave() 成功后会把文档路径切到新位置、清理旧路径备份并刷新标题。
    performSave(filePath);
}

bool MainWindow::performSave(const QString& filePath) {
    PerformanceMetrics::ScopedTimer timer(PerformanceMetrics::Stage::SavePerform);
    if (!m_document || m_loading) return false;

    // 先把所有已加载画布的运行时内容写回文档模型，保证未访问画布保留原 JSON、
    // 访问过的画布是最新内容，然后整份写入多画布格式。
    if (!syncLoadedCanvasesAndDocument()) {
        QMessageBox::warning(this, QString("保存失败"), QString("无法收集画布内容"));
        return false;
    }
    QString errorMessage;
    if (m_document->saveToFile(filePath, &errorMessage)) {
        const QString previousPath = m_document->filePath();
        m_document->setFilePath(filePath);
        m_document->markClean();
        if (m_workspace) m_workspace->markAllLoadedCanvasesClean();
        // 视图里的路径只是给插件读取的显示副本；事实来源是文档。保存/另存后同步
        // 所有已加载视图（含隐藏画布），插件桥读到旧隐藏视图时也不会拿到过期路径。
        if (m_workspace) {
            const auto views = m_workspace->loadedViews();
            for (MindMapView* view : views) view->setCurrentFilePath(filePath);
        }
        addRecentFile(filePath);
        if (previousPath.isEmpty() || QString::compare(previousPath, filePath, Qt::CaseInsensitive) != 0) {
            // 旧路径的备份已不再对应当前文档；新路径的备份也已完成使命。
            if (!previousPath.isEmpty()) deleteBackupForFile(previousPath);
        }
        deleteBackupForFile(filePath);
        updateTitle();
        return true;
    } else {
        qWarning().noquote() << "[save] failed:" << filePath << errorMessage;
        QString text = QStringLiteral("无法写入文件");
        if (!errorMessage.isEmpty()) text += QStringLiteral("：\n") + errorMessage;
        QMessageBox::warning(this, QString("保存失败"), text);
        return false;
    }
}

bool MainWindow::openFile(const QString& filePath) {
    if (m_loading) return false;
    // .mmd / .mermaid / .md 走导入路径，其余仍按 leap 文档打开
    if (MindMapMermaidImporter::isMermaidFilePath(filePath)) {
        return performImportMermaid(filePath);
    }
    if (MindMapMarkdownImporter::isMarkdownFilePath(filePath)) {
        return performImportOutline(filePath);
    }
    return performOpen(filePath);
}

void MainWindow::openFileAtStartup(const QString& filePath) {
    if (filePath.isEmpty()) return;
    openFile(filePath);
}

bool MainWindow::performOpen(const QString& filePath) {
    QString pathToOpen = filePath;
    if (!confirmBackupRestore(filePath, &pathToOpen)) {
        return false;
    }

    // 先把文件读进临时文档：解析失败、格式不对都不会碰当前文档，也不再需要
    // 重建旧场景来“恢复”。多画布与旧单根文件都由 MindMapDocument 统一读取。
    auto readDocument = [&](MindMapDocument* into, const QString& warningTitle) {
        MindMapDocument loaded;
        beginLoading(QStringLiteral("正在打开思维导图"), QStringLiteral("正在读取文件…"));
        QString loadError;
        const bool ok = MindMapDocument::loadFromFile(
            pathToOpen, &loaded, &loadError,
            [this](const MindMapDocument::LoadProgress& progress) {
                return reportDocumentLoadingProgress(progress);
            });
        endLoading();
        if (!ok) {
            qWarning().noquote() << "[open] failed:" << pathToOpen << loadError;
            QMessageBox::warning(this, warningTitle, QString("无法解析文件或格式不正确"));
            return false;
        }
        *into = loaded;
        return true;
    };
    MindMapDocument loaded;
    if (!readDocument(&loaded, QString("打开失败"))) return false;

    const bool modifiedBeforeAsk = documentIsModified();
    auto choice = askSaveChanges();
    if (choice == MainWindow::SaveChoice::Cancelled) return false;
    if (choice == MainWindow::SaveChoice::Discarded) {
        deleteBackupForFile(m_document ? m_document->filePath() : QString());
    }
    // 先读入再询问保存的流程有个顺序陷阱：如果用户选择保存，工作区会把当前修改
    // 写回磁盘（可能正是 pathToOpen 这个文件），而 loaded 仍是保存前读出的旧内容。
    // 因此真正保存过（文档原本就有修改）后必须重新读取一次待打开文件。
    // 未修改时 askSaveChanges() 也返回 Saved，但并没有写盘，不必重复读文件。
    if (choice == MainWindow::SaveChoice::Saved && modifiedBeforeAsk) {
        if (!readDocument(&loaded, QString("打开失败"))) return false;
    }

    // 恢复自动备份时，文档路径仍指向原文件，并把文档标脏，让用户保存时写回原文件；
    // 原来的做法是压一条“恢复自动备份”撤销命令，现在文档级脏状态同样会触发保存询问。
    const bool restoredFromBackup = (pathToOpen != filePath);
    loaded.setFilePath(filePath);
    if (restoredFromBackup) loaded.setFileDirty(true);

    // 先把新文档的当前画布建成运行时：失败时不替换旧文档，成功则 replaceDocument()
    // 会直接接管它，避免文档已经换掉却显示不出画布的过渡状态。
    const QString activeId = loaded.currentCanvasId();
    beginLoading(QStringLiteral("正在打开思维导图"), QStringLiteral("正在准备画布…"));
    setLoadingContext(&loaded, activeId);
    const bool preloaded = m_workspace->preloadCanvas(
        loaded, activeId,
        [this](const MindMapIO::LoadProgress& progress) {
            return reportLoadingProgress(progress);
        });
    endLoading();
    if (!preloaded) {
        m_workspace->discardPreloadedCanvas();
        QMessageBox::warning(this, QString("打开失败"), QString("无法显示文件中的画布内容"));
        return false;
    }

    replaceDocument(new MindMapDocument(loaded));
    addRecentFile(filePath);
    updateTitle();
    if (m_pluginHost) m_pluginHost->notifyDocumentLoaded(filePath);
    return true;
}

QStringList MainWindow::recentFiles() {
    QSettings settings(ORG_NAME, QString("leap"));
    QStringList storedFiles = settings.value(RECENT_FILES_KEY).toStringList();
    QStringList existingFiles;

    for (const QString& filePath : storedFiles) {
        QFileInfo info(filePath);
        if (!info.exists() || !info.isFile()) continue;

        const QString absolutePath = QDir::cleanPath(info.absoluteFilePath());
        if (!existingFiles.contains(absolutePath, Qt::CaseInsensitive)) {
            existingFiles.append(absolutePath);
        }
    }

    if (existingFiles != storedFiles) {
        settings.setValue(RECENT_FILES_KEY, existingFiles);
    }
    return existingFiles;
}

void MainWindow::addRecentFile(const QString& filePath) {
    QFileInfo info(filePath);
    if (!info.exists() || !info.isFile()) return;

    const QString absolutePath = QDir::cleanPath(info.absoluteFilePath());
    QStringList files = recentFiles();
    files.removeAll(absolutePath);
    for (int i = files.size() - 1; i >= 0; --i) {
        if (QString::compare(files.at(i), absolutePath, Qt::CaseInsensitive) == 0) {
            files.removeAt(i);
        }
    }
    files.prepend(absolutePath);

    while (files.size() > MAX_RECENT_FILES) {
        files.removeLast();
    }

    QSettings settings(ORG_NAME, QString("leap"));
    settings.setValue(RECENT_FILES_KEY, files);
}

QString MainWindow::backupFilePathFor(const QString& filePath) const {
    if (filePath.isEmpty()) return QString();

    const QString absolutePath = QDir::cleanPath(QFileInfo(filePath).absoluteFilePath());
    const QByteArray hash = QCryptographicHash::hash(absolutePath.toUtf8(), QCryptographicHash::Sha256).toHex();
    QString basePath = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    if (basePath.isEmpty()) {
        basePath = QDir::tempPath() + QStringLiteral("/leap");
    }

    return QDir(basePath).filePath(QStringLiteral("backups/%1.leap").arg(QString::fromLatin1(hash)));
}

bool MainWindow::deleteBackupForFile(const QString& filePath) {
    const QString backupPath = backupFilePathFor(filePath);
    if (backupPath.isEmpty() || !QFileInfo::exists(backupPath)) {
        return true;
    }
    return QFile::remove(backupPath);
}

bool MainWindow::shouldPromptForBackup(const QString& filePath) const {
    const QString backupPath = backupFilePathFor(filePath);
    QFileInfo backupInfo(backupPath);
    if (!backupInfo.exists() || !backupInfo.isFile()) {
        return false;
    }

    QFileInfo originalInfo(filePath);
    if (!originalInfo.exists() || !originalInfo.isFile()) {
        return true;
    }

    return backupInfo.lastModified() > originalInfo.lastModified();
}

bool MainWindow::confirmBackupRestore(const QString& filePath, QString* pathToOpen) {
    if (!pathToOpen) return false;
    *pathToOpen = filePath;
    if (!shouldPromptForBackup(filePath)) {
        return true;
    }

    const QString backupPath = backupFilePathFor(filePath);
    const QString backupTime = QFileInfo(backupPath).lastModified().toString(QStringLiteral("yyyy-MM-dd HH:mm:ss"));

    QMessageBox msgBox(this);
    msgBox.setWindowTitle(QStringLiteral("发现自动备份"));
    msgBox.setText(QStringLiteral("检测到这个文件存在上次异常退出留下的自动备份。"));
    msgBox.setInformativeText(QStringLiteral("备份时间：%1\n原文件：%2").arg(backupTime, QDir::toNativeSeparators(filePath)));

    QPushButton* restoreButton = msgBox.addButton(QStringLiteral("恢复备份"), QMessageBox::AcceptRole);
    QPushButton* originalButton = msgBox.addButton(QStringLiteral("打开原文件"), QMessageBox::DestructiveRole);
    QPushButton* cancelButton = msgBox.addButton(QStringLiteral("取消"), QMessageBox::RejectRole);
    msgBox.setDefaultButton(restoreButton);
    msgBox.exec();

    if (msgBox.clickedButton() == restoreButton) {
        *pathToOpen = backupPath;
        return true;
    }
    if (msgBox.clickedButton() == originalButton) {
        deleteBackupForFile(filePath);
        *pathToOpen = filePath;
        return true;
    }
    if (msgBox.clickedButton() == cancelButton) {
        return false;
    }
    return false;
}

void MainWindow::performAutoBackup() {
    if (m_loading) return;
    if (!m_document || !documentIsModified()) return;

    const QString filePath = m_document->filePath();
    if (filePath.isEmpty()) return;

    // 备份保存的是整份文档（所有画布，不只是当前画布）；未加载画布保留其 JSON。
    if (!syncLoadedCanvasesAndDocument()) return;

    const QString backupPath = backupFilePathFor(filePath);
    QDir backupDir(QFileInfo(backupPath).absolutePath());
    if (!backupDir.exists() && !backupDir.mkpath(QStringLiteral("."))) {
        qWarning() << "Failed to create auto-backup directory:" << backupDir.absolutePath();
        return;
    }

    QString error;
    if (!m_document->saveToFile(backupPath, &error)) {
        qWarning() << "Failed to write auto-backup:" << backupPath << error;
    }
}

void MainWindow::onOpen() {
    // 先选文件，真正的保存确认与加载都在 performOpen() 里：解析失败不会先丢当前
    // 文档，用户取消保存时也还停留在原来的画布上。
    QString filePath = QFileDialog::getOpenFileName(this, QString("打开思维导图"),
                                                    QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation),
                                                    MindMapMarkdownImporter::openFileFilter());
    if (filePath.isEmpty()) return;

    openFile(filePath);
}

void MainWindow::dragEnterEvent(QDragEnterEvent* event) {
    if (event->mimeData()->hasUrls()) {
        const QList<QUrl> urls = event->mimeData()->urls();
        for (const QUrl& url : urls) {
            QString filePath = url.toLocalFile();
            if (filePath.endsWith(".leap", Qt::CaseInsensitive) ||
                MindMapMermaidImporter::isMermaidFilePath(filePath) ||
                MindMapMarkdownImporter::isMarkdownFilePath(filePath)) {
                event->acceptProposedAction();
                return;
            }
        }
    }
    event->ignore();
}

void MainWindow::dropEvent(QDropEvent* event) {
    const QList<QUrl> urls = event->mimeData()->urls();
    for (const QUrl& url : urls) {
        QString filePath = url.toLocalFile();
        if (filePath.endsWith(".leap", Qt::CaseInsensitive) ||
            MindMapMermaidImporter::isMermaidFilePath(filePath) ||
            MindMapMarkdownImporter::isMarkdownFilePath(filePath)) {
            openFile(filePath);
            event->acceptProposedAction();
            return;
        }
    }
    event->ignore();
}

void MainWindow::onInsertFormula() {
    if (!m_scene) return;
    if (m_view && m_view->selectedNodeCount() > 1) return;
    MindMapNode* targetNode = nullptr;
    for (auto* item : m_scene->items()) {
        if (auto* node = dynamic_cast<MindMapNode*>(item)) {
            if (node->isNodeSelected() || node->isEditing()) {
                targetNode = node;
                break;
            }
        }
    }

    if (!targetNode) return;

    if (!targetNode->isEditing()) {
        targetNode->startEdit();
    }

    targetNode->setBlockFocusOut(true);
    MindMapFormulaDialog dialog(this);

    if (dialog.exec() == QDialog::Accepted) {
        QString latexCode = dialog.formula();
        if (!latexCode.trimmed().isEmpty()) {
            QImage image = MindMapFormulaDialog::renderLatexToImage(latexCode, 16);
            if (!image.isNull()) {
                QPixmap pixmap = QPixmap::fromImage(image);
                pixmap.setDevicePixelRatio(image.devicePixelRatio());
                FormulaBlock* formulaBlock = new FormulaBlock(pixmap, latexCode, targetNode);
                formulaBlock->pixmapItem()->setFormulaBlock(formulaBlock);

                int insertIdx = 0;
                if (targetNode->selectedBlock()) {
                    insertIdx = targetNode->blockIndex(targetNode->selectedBlock()) + 1;
                }

                if (m_undoStack) {
                    m_undoStack->push(new InsertBlockCommand(targetNode, formulaBlock, insertIdx, m_scene));
                } else {
                    targetNode->addBlock(formulaBlock, insertIdx);
                    formulaBlock->pixmapItem()->setFormulaBlock(formulaBlock);
                    targetNode->setSelectedBlock(formulaBlock);
                    MindMapNode* root = targetNode->getRoot();
                    relayout(root);
                    // 【新增】插入公式后，自动调整文本块宽度与节点一致
                    targetNode->autoFitTextBlockWidths();
                    targetNode->calcNodeSize();
                    relayout(root);
                    if (m_scene) m_scene->update();
                }
            }
        }
    }

    targetNode->setBlockFocusOut(false);
    if (targetNode->editingTextBlock()) {
        targetNode->editingTextBlock()->textItem()->setFocus();
    }
}

void MainWindow::onInsertImage() {
    if (!m_scene) return;
    if (m_view && m_view->selectedNodeCount() > 1) return;
    MindMapNode* targetNode = nullptr;
    for (auto* item : m_scene->items()) {
        if (auto* node = dynamic_cast<MindMapNode*>(item)) {
            if (node->isNodeSelected() || node->isEditing()) {
                targetNode = node;
                break;
            }
        }
    }

    if (!targetNode) return;

    if (!targetNode->isEditing()) {
        targetNode->startEdit();
    }

    QString filePath = QFileDialog::getOpenFileName(this, QString("插入图片"),
                                                    QStandardPaths::writableLocation(QStandardPaths::PicturesLocation),
                                                    QString("Images (*.png *.jpg *.jpeg *.bmp *.gif);;All files (*)"));
    if (filePath.isEmpty()) return;

    QImage image(filePath);
    if (image.isNull()) {
        QMessageBox::warning(this, QString("插入失败"), QString("无法加载图片"));
        return;
    }

    int insertIdx = 0;
    if (targetNode->selectedBlock()) {
        insertIdx = targetNode->blockIndex(targetNode->selectedBlock()) + 1;
    }
    ImageBlock* imgBlock = new ImageBlock(image, targetNode);
    static qint64 imgCounter = 0;
    imgBlock->setImageName(QString("mmimg_%1").arg(++imgCounter));
    imgBlock->imageItem()->setImageBlock(imgBlock);

    if (m_undoStack) {
        m_undoStack->push(new InsertBlockCommand(targetNode, imgBlock, insertIdx, m_scene));
    } else {
        targetNode->addBlock(imgBlock, insertIdx);
        imgBlock->imageItem()->setImageBlock(imgBlock);
        targetNode->setSelectedBlock(imgBlock);
        MindMapNode* root = targetNode->getRoot();
        relayout(root);
        // 【新增】插入图片后，自动调整文本块宽度与节点一致
        targetNode->autoFitTextBlockWidths();
        targetNode->calcNodeSize();
        relayout(root);
        if (m_scene) m_scene->update();
    }
}

void MainWindow::onHelp() {
    QDialog dialog(this);
    dialog.setWindowTitle(QStringLiteral("帮助"));
    auto* layout = new QVBoxLayout(&dialog);
    auto* guideButton = new QPushButton(QStringLiteral("入门指引"), &dialog);
    auto* pluginDirButton = new QPushButton(QStringLiteral("打开插件目录"), &dialog);
    auto* aboutButton = new QPushButton(QStringLiteral("关于 leap"), &dialog);
    auto* closeButton = new QPushButton(QStringLiteral("关闭"), &dialog);
    auto* buttons = new QHBoxLayout();
    buttons->addStretch();
    buttons->addWidget(aboutButton);
    buttons->addWidget(pluginDirButton);
    buttons->addWidget(guideButton);
    buttons->addWidget(closeButton);
    auto* helpText = new QLabel(QStringLiteral(
        "<b>快捷键说明</b><br><br>"
        "<b>空格 / 双击</b> - 编辑节点<br>"
        "<b>Enter</b> - 添加同级节点 / 退出编辑 <br>"
        "<b>Tab</b> - 添加子节点 / 退出编辑<br>"
        "<b>Shift+Enter</b> - 换行<br>"
        "<b>Delete / Backspace</b> - 删除节点<br>"
        "<b>Ctrl+Shift+S</b> - 添加概要<br>"
        "<b>Ctrl+Shift+L</b> - 添加连线<br>"
        "<b>Ctrl+= / Ctrl+-</b> - 放大 / 缩小<br>"
        "<b>Ctrl+,</b> - 打开设置<br>"
        "<b>F1</b> - 帮助<br>"
        "<b>Ctrl+S</b> - 保存 <br>"), &dialog);
    helpText->setWordWrap(true);
    layout->addWidget(helpText);

    // 【新增】插件清单：让用户能确认「插件到底装上没有」。
    // 加载失败也列出来并给出原因，否则用户只能瞎猜。
    if (m_pluginManager && !m_pluginManager->records().isEmpty()) {
        QString pluginHtml;
        for (const auto& record : m_pluginManager->records()) {
            const QString name = record.displayName.isEmpty() ? record.id : record.displayName;
            if (record.loaded) {
                pluginHtml += QStringLiteral("<br><b>%1</b> — 已加载").arg(name.toHtmlEscaped());
            } else if (record.disabled) {
                pluginHtml += QStringLiteral("<br><b>%1</b> — 已关闭（可在设置 → 插件里重新启用）")
                                  .arg(name.toHtmlEscaped());
            } else {
                pluginHtml += QStringLiteral("<br><b>%1</b> — 加载失败：%2")
                                  .arg(name.toHtmlEscaped(), record.error.toHtmlEscaped());
            }
        }
        auto* pluginLabel = new QLabel(QStringLiteral("<b>插件</b>%1").arg(pluginHtml), &dialog);
        pluginLabel->setWordWrap(true);
        pluginLabel->setTextInteractionFlags(Qt::TextSelectableByMouse);
        layout->addWidget(pluginLabel);
    }

    layout->addLayout(buttons);
    bool replay = false;
    connect(guideButton, &QPushButton::clicked, &dialog, [&] { replay = true; dialog.accept(); });
    connect(closeButton, &QPushButton::clicked, &dialog, &QDialog::accept);
    connect(aboutButton, &QPushButton::clicked, &dialog, [this, &dialog] {
        QMessageBox::about(&dialog, QStringLiteral("关于 leap"), buildAboutText());
    });
    connect(pluginDirButton, &QPushButton::clicked, &dialog, [this] {
        // 目录可能还不存在（用户没装过插件），先确保有，再交给系统资源管理器。
        const QString dir = PluginManager::defaultPluginRoot();
        QDir().mkpath(dir);
        QDesktopServices::openUrl(QUrl::fromLocalFile(dir));
    });
    dialog.exec();
    if (replay) QTimer::singleShot(0, this, &MainWindow::startNewUserGuide);
}

void MainWindow::startNewUserGuide() { if (m_newUserGuide) m_newUserGuide->start(); }

void MainWindow::onAbout() {
    QMessageBox::about(this, QString("关于 leap"), buildAboutText());
}

MindMapNode* MainWindow::findRoot() const {
    if (!m_scene) return nullptr;
    for (auto* item : m_scene->items()) {
        if (auto* node = dynamic_cast<MindMapNode*>(item)) {
            if (!node->parentNode()) return node;
        }
    }
    return nullptr;
}

void MainWindow::updateTitle() {
    QString fileName = m_document ? m_document->filePath() : QString();
    if (fileName.isEmpty()) fileName = QString("未命名");
    else fileName = QFileInfo(fileName).fileName();

    QString modifiedMark = documentIsModified() ? QString("*") : QString("");
    setWindowTitle(QString("%1%2").arg(fileName, modifiedMark));
    updateDocumentStatus();
}

void MainWindow::onExportOutline() {
    MindMapNode* root = findRoot();
    if (!root) {
        QMessageBox::warning(this, QStringLiteral("导出失败"), QStringLiteral("没有可导出的节点"));
        return;
    }

    // 先按「仅文字」算一遍：既有完整正文骨架，也能拿到图片张数。
    // 树里没有图片就不用问，用户也不会被多余的对话框打断。
    const MarkdownExportResult textOnly = MindMapMarkdownExporter::toMarkdown(root, false);

    int exportMode = 1; // 1 = 仅文字，2 = 连同图片
    if (textOnly.imageCount > 0) {
        qint64 imageBytes = 0;
        std::function<void(MindMapNode*)> sumImageBytes = [&](MindMapNode* node) {
            for (MindMapBlock* block : node->blocks()) {
                if (block->type() != BlockType::Image) continue;
                const QImage image = static_cast<ImageBlock*>(block)->originalImage();
                if (!image.isNull()) imageBytes += image.sizeInBytes();
            }
            for (MindMapNode* child : node->childNodes()) sumImageBytes(child);
        };
        sumImageBytes(root);

        bool remember = false;
        const int choice = askImageExportChoice(textOnly.imageCount, imageBytes, &remember);
        if (choice == 0) return;
        exportMode = choice;
    }

    const QString currentPath = m_document ? m_document->filePath() : QString();
    const QString defaultPath = currentPath.isEmpty()
        ? QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation) + QStringLiteral("/大纲.md")
        : QFileInfo(currentPath).absolutePath() + QStringLiteral("/") +
          QFileInfo(currentPath).completeBaseName() + QStringLiteral(".md");
    QString path = QFileDialog::getSaveFileName(this, QStringLiteral("导出大纲"),
                                               defaultPath, MindMapMarkdownImporter::fileFilter());
    if (path.isEmpty()) return;
    if (!MindMapMarkdownImporter::isMarkdownFilePath(path)) path += QStringLiteral(".md");

    const bool withImages = (exportMode == 2) && textOnly.imageCount > 0;
    const MarkdownExportResult result =
        withImages ? MindMapMarkdownExporter::toMarkdown(root, true) : textOnly;

    QString reportPath = path;
    if (withImages && !result.images.isEmpty()) {
        // 连同图片导出：建同名文件夹 {名称}/，里面放 {名称}.md + image_00N.png。
        // 先整体写到 {名称}.tmp/，写完再提交，避免半路失败留下一地半成品。
        const QFileInfo info(path);
        const QString parentDir = info.absolutePath();
        const QString baseName = info.completeBaseName();
        QDir parent(parentDir);
        const QString targetDir = parent.filePath(baseName);
        const QString tmpDir = parent.filePath(baseName + QStringLiteral(".tmp"));

        bool mergeIntoExisting = false;
        QDir existing(targetDir);
        if (existing.exists()) {
            QMessageBox box(this);
            box.setWindowTitle(QStringLiteral("导出目录已存在"));
            box.setText(QStringLiteral("“%1”文件夹已经存在。").arg(baseName));
            box.setInformativeText(
                QStringLiteral("合并：保留文件夹里的其它文件，只覆盖同名的 .md 与图片。\n"
                               "全部替换：先删除整个文件夹再重新写入。"));
            QPushButton* mergeButton = box.addButton(QStringLiteral("合并"), QMessageBox::AcceptRole);
            QPushButton* replaceButton = box.addButton(QStringLiteral("全部替换"),
                                                      QMessageBox::DestructiveRole);
            box.addButton(QStringLiteral("取消"), QMessageBox::RejectRole);
            box.exec();
            if (box.clickedButton() != mergeButton && box.clickedButton() != replaceButton) return;
            mergeIntoExisting = (box.clickedButton() == mergeButton);

            if (!mergeIntoExisting) {
                const auto confirm = QMessageBox::question(
                    this, QStringLiteral("确认替换"),
                    QStringLiteral("整个“%1”文件夹会被删除后重写，里面的其它文件也会一起消失。\n"
                                   "确定继续吗？").arg(baseName),
                    QMessageBox::Yes | QMessageBox::No, QMessageBox::No);
                if (confirm != QMessageBox::Yes) return;
            }
        }

        if (QDir(tmpDir).exists()) QDir(tmpDir).removeRecursively();
        if (!parent.mkpath(baseName + QStringLiteral(".tmp"))) {
            QMessageBox::warning(this, QStringLiteral("导出失败"),
                                 QStringLiteral("无法创建临时目录：\n%1").arg(tmpDir));
            return;
        }

        auto cleanupTmp = [&tmpDir]() { QDir(tmpDir).removeRecursively(); };

        const QString tmpMdPath = QDir(tmpDir).filePath(baseName + QStringLiteral(".md"));
        {
            QSaveFile file(tmpMdPath);
            const QByteArray data = result.text.toUtf8();
            if (!file.open(QIODevice::WriteOnly) || file.write(data) != data.size() ||
                !file.commit()) {
                const QString reason = file.errorString();
                cleanupTmp();
                QMessageBox::warning(this, QStringLiteral("导出失败"), reason);
                return;
            }
        }
        for (const MarkdownImageAsset& asset : result.images) {
            const QString imagePath = QDir(tmpDir).filePath(asset.fileName);
            if (!asset.image.save(imagePath, "PNG")) {
                cleanupTmp();
                QMessageBox::warning(this, QStringLiteral("导出失败"),
                                     QStringLiteral("无法写入图片：\n%1").arg(imagePath));
                return;
            }
        }

        if (mergeIntoExisting) {
            if (!parent.mkpath(baseName)) {
                cleanupTmp();
                QMessageBox::warning(this, QStringLiteral("导出失败"),
                                     QStringLiteral("无法创建目录：\n%1").arg(targetDir));
                return;
            }
            QStringList files = QDir(tmpDir).entryList(QDir::Files);
            files.append(QString());
            files.removeLast();
            bool ok = true;
            for (const QString& name : files) {
                const QString from = QDir(tmpDir).filePath(name);
                const QString to = QDir(targetDir).filePath(name);
                QFile::remove(to);
                if (!QFile::copy(from, to)) {
                    ok = false;
                    break;
                }
            }
            cleanupTmp();
            if (!ok) {
                QMessageBox::warning(this, QStringLiteral("导出失败"),
                                     QStringLiteral("无法把文件写进：\n%1").arg(targetDir));
                return;
            }
        } else {
            if (QDir(targetDir).exists()) QDir(targetDir).removeRecursively();
            bool moved = QDir().rename(tmpDir, targetDir);
            if (!moved && parent.mkpath(baseName)) {
                // rename 在跨盘或占用时可能失败，退化成逐个复制
                moved = true;
                const QStringList files = QDir(tmpDir).entryList(QDir::Files);
                for (const QString& name : files) {
                    if (!QFile::copy(QDir(tmpDir).filePath(name), QDir(targetDir).filePath(name))) {
                        moved = false;
                        break;
                    }
                }
                if (moved) cleanupTmp();
            }
            if (!moved) {
                cleanupTmp();
                QMessageBox::warning(this, QStringLiteral("导出失败"),
                                     QStringLiteral("无法写入目录：\n%1").arg(targetDir));
                return;
            }
        }
        reportPath = QDir(targetDir).filePath(baseName + QStringLiteral(".md"));
    } else {
        QSaveFile file(path);
        const QByteArray data = result.text.toUtf8();
        if (!file.open(QIODevice::WriteOnly) || file.write(data) != data.size() || !file.commit()) {
            QMessageBox::warning(this, QStringLiteral("导出失败"), file.errorString());
            return;
        }
    }

    QString message = QStringLiteral("已保存到：%1").arg(reportPath);
    if (!result.warnings.isEmpty()) {
        message += QStringLiteral("\n\n以下内容无法完整表达：\n· ") +
                   result.warnings.join(QStringLiteral("\n· "));
    }
    QMessageBox::information(this, QStringLiteral("导出成功"), message);
}

void MainWindow::onImportMermaid() {
    QString filePath = QFileDialog::getOpenFileName(
        this, QStringLiteral("从 Mermaid 导入"),
        QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation),
        MindMapMermaidImporter::fileFilter());
    if (filePath.isEmpty()) return;
    performImportMermaid(filePath);
}

bool MainWindow::performImportMermaid(const QString& filePath) {
    QFile file(filePath);
    if (!file.open(QIODevice::ReadOnly)) {
        QMessageBox::warning(this, QStringLiteral("导入失败"),
                             QStringLiteral("无法读取文件：\n") + file.errorString());
        return false;
    }
    const QByteArray raw = file.readAll();
    file.close();
    // Mermaid 文件按 UTF-8 保存；个别编辑器写出 GBK，兜底再试一次本地编码
    QString text = QString::fromUtf8(raw);
    if (text.isEmpty() && !raw.isEmpty()) text = QString::fromLocal8Bit(raw);

    // 先解析再问保存：解析失败时当前文档一点没动，用户不会白丢一份工作
    const MermaidParseResult parsed = MindMapMermaidImporter::parse(text);
    if (!parsed.ok || parsed.rootJson.isEmpty()) {
        QString message = QStringLiteral("无法解析这个 Mermaid 文件");
        if (!parsed.errorMessage.isEmpty()) message += QStringLiteral("：\n") + parsed.errorMessage;
        QMessageBox::warning(this, QStringLiteral("导入失败"), message);
        return false;
    }

    return appendImportedCanvas(parsed.rootJson, QFileInfo(filePath).fileName(), parsed.warnings);
}

namespace {
// 「导入 / 导出」的记忆选择与主题、小地图等设置放在同一套 QSettings 里。
const QString kImportExportRememberKey = QStringLiteral("importExport/rememberChoice");
const QString kImportExportExportImagesKey = QStringLiteral("importExport/exportWithImages");
const QString kImportExportImportImagesKey = QStringLiteral("importExport/importWithImages");

QString formatByteSize(qint64 bytes) {
    if (bytes < 1024) return QStringLiteral("%1 B").arg(bytes);
    if (bytes < 1024 * 1024) return QStringLiteral("%1 KB").arg(bytes / 1024.0, 0, 'f', 0);
    return QStringLiteral("%1 MB").arg(bytes / (1024.0 * 1024.0), 0, 'f', 1);
}
} // namespace

int MainWindow::askImageExportChoice(int imageCount, qint64 imageBytes, bool* remember) {
    if (remember) *remember = false;
    QSettings settings(ORG_NAME, QString("leap"));
    if (settings.value(kImportExportRememberKey, false).toBool()) {
        // 记忆值为真表示「保留图片」，为假表示「仅文字」；取消永远需要用户主动点。
        return settings.value(kImportExportExportImagesKey, true).toBool() ? 2 : 1;
    }

    QMessageBox box(this);
    box.setWindowTitle(QStringLiteral("导出图片"));
    box.setIcon(QMessageBox::Question);
    box.setText(QStringLiteral("这篇导图里有 %1 张图片，要一起导出吗？").arg(imageCount));
    // 弹窗只留一句问话与按钮，两个选项各自意味着什么由设置页的开关说明，
    // 不再在中间铺两段解释文字。
    if (imageCount >= 50 || imageBytes >= 200LL * 1024 * 1024) {
        box.setInformativeText(
            QStringLiteral("图片较多（%1 张，约 %2），导出可能需要较长时间。")
                .arg(imageCount)
                .arg(formatByteSize(imageBytes)));
    }
    QPushButton* keepButton = box.addButton(QStringLiteral("保留图片"), QMessageBox::AcceptRole);
    QPushButton* textOnlyButton = box.addButton(QStringLiteral("仅文字"), QMessageBox::ActionRole);
    box.addButton(QStringLiteral("取消"), QMessageBox::RejectRole);
    // 默认按钮跟着设置页的「导出大纲：保留图片」开关走：不记住时它就是用户的偏好。
    box.setDefaultButton(
        settings.value(kImportExportExportImagesKey, true).toBool() ? keepButton : textOnlyButton);
    auto* rememberBox = new QCheckBox(QStringLiteral("记住我的选择，以后不再询问"));
    box.setCheckBox(rememberBox);
    box.exec();

    if (box.clickedButton() == keepButton) {
        if (rememberBox->isChecked()) {
            settings.setValue(kImportExportRememberKey, true);
            settings.setValue(kImportExportExportImagesKey, true);
        }
        if (remember) *remember = rememberBox->isChecked();
        return 2;
    }
    // 关窗口等同于取消：既不按「保留图片」也不按「仅文字」。
    if (box.clickedButton() == textOnlyButton) {
        if (rememberBox->isChecked()) {
            settings.setValue(kImportExportRememberKey, true);
            settings.setValue(kImportExportExportImagesKey, false);
        }
        if (remember) *remember = rememberBox->isChecked();
        return 1;
    }
    return 0;
}

int MainWindow::askImageImportChoice(int imageCount, bool* remember) {
    if (remember) *remember = false;
    QSettings settings(ORG_NAME, QString("leap"));
    if (settings.value(kImportExportRememberKey, false).toBool()) {
        return settings.value(kImportExportImportImagesKey, true).toBool() ? 2 : 1;
    }

    QMessageBox box(this);
    box.setWindowTitle(QStringLiteral("导入图片"));
    box.setIcon(QMessageBox::Question);
    box.setText(QStringLiteral("这个大纲里引用了 %1 张图片，要一起导入吗？").arg(imageCount));
    QPushButton* embedButton = box.addButton(QStringLiteral("嵌入图片"), QMessageBox::AcceptRole);
    QPushButton* textOnlyButton = box.addButton(QStringLiteral("仅保留文字"), QMessageBox::ActionRole);
    box.addButton(QStringLiteral("取消"), QMessageBox::RejectRole);
    // 默认按钮跟着设置页的「导入大纲：保留图片」开关走。
    box.setDefaultButton(
        settings.value(kImportExportImportImagesKey, true).toBool() ? embedButton : textOnlyButton);
    auto* rememberBox = new QCheckBox(QStringLiteral("记住我的选择，以后不再询问"));
    box.setCheckBox(rememberBox);
    box.exec();

    if (box.clickedButton() == embedButton) {
        if (rememberBox->isChecked()) {
            settings.setValue(kImportExportRememberKey, true);
            settings.setValue(kImportExportImportImagesKey, true);
        }
        if (remember) *remember = rememberBox->isChecked();
        return 2;
    }
    if (box.clickedButton() == textOnlyButton) {
        if (rememberBox->isChecked()) {
            settings.setValue(kImportExportRememberKey, true);
            settings.setValue(kImportExportImportImagesKey, false);
        }
        if (remember) *remember = rememberBox->isChecked();
        return 1;
    }
    return 0;
}

bool MainWindow::appendImportedCanvas(const QJsonObject& rootJson, const QString& sourceFileName,
                                      const QStringList& warnings) {
    if (!m_document || !m_workspace) return false;
    // 先验证 JSON 能生成节点树：失败时当前文档一个字节都不动，也不需要保存询问。
    if (!MindMapIO::isValidRootJson(rootJson)) {
        QMessageBox::warning(this, QStringLiteral("导入失败"),
                             QStringLiteral("内容解析成功，但无法生成思维导图节点。"));
        return false;
    }
    beginLoading(QStringLiteral("正在载入画布"), QStringLiteral("正在准备画布…"));
    MindMapNode* probe = MindMapIO::deserialize(
        rootJson, nullptr, [this](const MindMapIO::LoadProgress& progress) {
            return reportLoadingProgress(progress);
        });
    endLoading();
    if (!probe) {
        QMessageBox::warning(this, QStringLiteral("导入失败"),
                             QStringLiteral("内容解析成功，但无法生成思维导图节点。"));
        return false;
    }
    delete probe;

    // 先记录导入前的文档状态，供失败回滚恢复；addCanvas 会插入新画布并切走当前画布。
    const QString previousCurrentId = m_document->currentCanvasId();
    const bool wasDirty = m_document->isDirty();
    // 导入文件只提供画布名（不含扩展名）；空名回退到固定名称，重名由文档自动编号。
    QString baseName = QFileInfo(sourceFileName).completeBaseName().trimmed();
    if (baseName.isEmpty()) baseName = QStringLiteral("导入的画布");
    // 导入的新画布同样算“新建画布”：统一开关打开时继承当前画布的背景。
    const CanvasBackground inherited =
        CanvasBackgroundController::backgroundForNewCanvas(*m_document);
    const QString newId = m_document->addCanvas(baseName);
    if (newId.isEmpty()) return false;
    m_document->setCanvasBackground(newId, inherited);

    // addCanvas 创建的是空根画布；在激活前把导入内容写进这张新画布。原画布及
    // 其撤销栈完全不动，导入也不会清空当前文档路径（保存时随当前文档一起写入）。
    if (!m_document->setCanvasRoot(newId, rootJson)) {
        // 回滚刚追加的空画布，并恢复导入前的脏状态与当前画布，保证文档看起来没变。
        if (m_document->removeCanvas(newId)) m_workspace->releaseCanvas(newId);
        m_document->setFileDirty(wasDirty);
        refreshCanvasBar();
        QMessageBox::warning(this, QStringLiteral("导入失败"),
                             QStringLiteral("内容解析成功，但无法生成思维导图节点。"));
        return false;
    }
    if (!activateCanvasWithOverlay(newId, QStringLiteral("正在载入画布"))) {
        // 新画布内容已写入文档但运行时加载失败：把文档当前画布切回导入前那张，
        // 避免标题/高亮与可见视图不一致；画布保留，用户仍可在底栏重试切换。
        if (m_document->canvas(previousCurrentId)) {
            m_document->setCurrentCanvasId(previousCurrentId);
        }
        refreshCanvasBar();
        QMessageBox::warning(this, QStringLiteral("导入失败"),
                             QStringLiteral("新画布已添加，但暂时无法显示，请稍后切换重试。"));
        return false;
    }
    refreshCanvasBar();
    updateTitle();
    if (m_view) m_view->setFocus();

    const QString canvasName = m_document->canvas(newId) ? m_document->canvas(newId)->name : baseName;
    QString message = QStringLiteral("已从 %1 导入为一张新画布“%2”。").arg(sourceFileName, canvasName);
    if (!warnings.isEmpty()) {
        message += QStringLiteral("\n\n以下内容在导入时被降级或忽略：\n· ") +
                   warnings.join(QStringLiteral("\n· "));
    }
    QMessageBox::information(this, QStringLiteral("导入完成"), message);
    return true;
}

bool MainWindow::performImportOutline(const QString& filePath) {
    QFile file(filePath);
    if (!file.open(QIODevice::ReadOnly)) {
        QMessageBox::warning(this, QStringLiteral("导入失败"),
                             QStringLiteral("无法读取文件：\n") + file.errorString());
        return false;
    }
    const QByteArray raw = file.readAll();
    file.close();
    QString text = QString::fromUtf8(raw);
    if (text.isEmpty() && !raw.isEmpty()) text = QString::fromLocal8Bit(raw);
    if (text.trimmed().isEmpty()) {
        QMessageBox::warning(this, QStringLiteral("导入失败"),
                             QStringLiteral("这个文件是空的。"));
        return false;
    }

    // 图片：先问要不要一起导入，避免问完保存再问图片打断两次
    bool includeImages = true;
    const int imageRefs = MindMapMarkdownImporter::countImageReferences(text);
    if (imageRefs > 0) {
        bool remember = false;
        const int choice = askImageImportChoice(imageRefs, &remember);
        if (choice == 0) return false;
        includeImages = (choice == 2);
    }

    // 解析阶段可能比较久（图片要解码），给一个可取消的进度框。
    QProgressDialog progress(QStringLiteral("正在读取 Markdown 大纲…"), QStringLiteral("取消"),
                             0, 100, this);
    progress.setWindowTitle(QStringLiteral("导入大纲"));
    progress.setWindowModality(Qt::WindowModal);
    progress.setMinimumDuration(0);
    progress.setValue(0);
    bool cancelled = false;
    auto onProgress = [&](int done, int total) {
        if (total <= 0) return true;
        progress.setMaximum(total);
        // QProgressDialog::setValue 在模态时自己会 processEvents，取消按钮因此有效。
        progress.setValue(done);
        if (progress.wasCanceled()) {
            cancelled = true;
            return false;
        }
        return true;
    };

    const QString baseDir = QFileInfo(filePath).absolutePath();
    const MarkdownParseResult parsed =
        MindMapMarkdownImporter::parse(text, baseDir, includeImages, onProgress);
    progress.close();

    if (cancelled) return false;
    if (!parsed.ok) {
        QString message = QStringLiteral("无法解析这个 Markdown 文件");
        if (!parsed.errorMessage.isEmpty()) message += QStringLiteral("：\n") + parsed.errorMessage;
        QMessageBox::warning(this, QStringLiteral("导入失败"), message);
        return false;
    }
    return appendImportedCanvas(parsed.rootJson, QFileInfo(filePath).fileName(), parsed.warnings);
}

void MainWindow::onImportOutline() {
    // 先选文件并解析；解析失败或图文选择取消时不会打扰当前文档。
    // 导入成功的是当前文档的一张新画布，不会弹出保存询问或覆盖当前内容。
    const QString filePath = QFileDialog::getOpenFileName(
        this, QStringLiteral("导入大纲"),
        QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation),
        MindMapMarkdownImporter::fileFilter());
    if (filePath.isEmpty()) return;

    performImportOutline(filePath);
}

void MainWindow::onExportMermaid() {
    MindMapNode* root = findRoot();
    if (!root) {
        QMessageBox::warning(this, QStringLiteral("导出失败"), QStringLiteral("没有可导出的节点"));
        return;
    }
    const QString currentPath = m_document ? m_document->filePath() : QString();
    const QString defaultPath = currentPath.isEmpty()
        ? QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation) +
              QStringLiteral("/思维导图.mmd")
        : QFileInfo(currentPath).absolutePath() + QStringLiteral("/") +
              QFileInfo(currentPath).completeBaseName() + QStringLiteral(".mmd");
    QString path = QFileDialog::getSaveFileName(this, QStringLiteral("导出 Mermaid"),
                                               defaultPath,
                                               MindMapMermaidImporter::fileFilter());
    if (path.isEmpty()) return;
    if (!MindMapMermaidImporter::isMermaidFilePath(path)) path += QStringLiteral(".mmd");

    QStringList warnings;
    const QString mermaid = MindMapMermaidExporter::toText(root, &warnings);
    QSaveFile file(path);
    const QByteArray data = mermaid.toUtf8();
    if (!file.open(QIODevice::WriteOnly) || file.write(data) != data.size() || !file.commit()) {
        QMessageBox::warning(this, QStringLiteral("导出失败"), file.errorString());
        return;
    }

    QString message = QStringLiteral("已保存到：%1").arg(path);
    if (!warnings.isEmpty()) {
        message += QStringLiteral("\n\n以下内容无法完整表达：\n· ") +
                   warnings.join(QStringLiteral("\n· "));
    }
    QMessageBox::information(this, QStringLiteral("导出成功"), message);
}

void MainWindow::onExportPng() {
    if (!m_scene) return;
    QRectF itemsRect = m_scene->itemsBoundingRect();
    if (itemsRect.isEmpty()) {
        QMessageBox::warning(this, QString("导出失败"), QString("场景为空，没有可导出的内容"));
        return;
    }
    const qreal MARGIN = 40;
    itemsRect.adjust(-MARGIN, -MARGIN, MARGIN, MARGIN);
    QString filePath = QFileDialog::getSaveFileName(this, QString("导出 PNG"),
                                                    QStandardPaths::writableLocation(QStandardPaths::PicturesLocation),
                                                    QString("PNG Images (*.png);;All files (*)"));
    if (filePath.isEmpty()) return;
    if (!filePath.endsWith(QString(".png"), Qt::CaseInsensitive)) filePath += QString(".png");
    int imgWidth = qCeil(itemsRect.width());
    int imgHeight = qCeil(itemsRect.height());
    if (imgWidth <= 0 || imgHeight <= 0) {
        QMessageBox::warning(this, QString("导出失败"), QString("计算出的图片尺寸无效"));
        return;
    }
    QImage image(imgWidth, imgHeight, QImage::Format_ARGB32);
    image.fill(Qt::white);
    QPainter painter(&image);
    painter.setRenderHint(QPainter::Antialiasing);
    m_scene->render(&painter, QRectF(), itemsRect);
    painter.end();
    if (image.save(filePath, "PNG")) {
        QMessageBox::information(this, QString("导出成功"), QString("已保存到: %1").arg(filePath));
    } else {
        QMessageBox::warning(this, QString("导出失败"), QString("无法写入文件，请检查路径和权限"));
    }
}

void MainWindow::onExportPdf() {
    if (!m_scene) return;
    QRectF itemsRect = m_scene->itemsBoundingRect();
    if (itemsRect.isEmpty()) {
        QMessageBox::warning(this, QString("导出失败"), QString("场景为空，没有可导出的内容"));
        return;
    }
    const qreal MARGIN = 40;
    itemsRect.adjust(-MARGIN, -MARGIN, MARGIN, MARGIN);
    QString filePath = QFileDialog::getSaveFileName(this, QString("导出 PDF"),
                                                    QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation),
                                                    QString("PDF Documents (*.pdf);;All files (*)"));
    if (filePath.isEmpty()) return;
    if (!filePath.endsWith(QString(".pdf"), Qt::CaseInsensitive)) filePath += QString(".pdf");
    QPdfWriter writer(filePath);
    writer.setPageSize(QPageSize(QSizeF(itemsRect.width(), itemsRect.height()), QPageSize::Point));
    writer.setPageMargins(QMarginsF(0, 0, 0, 0));
    QPainter painter(&writer);
    painter.setRenderHint(QPainter::Antialiasing);
    m_scene->render(&painter, QRectF(), itemsRect);
    painter.end();
    QMessageBox::information(this, QString("导出成功"), QString("已保存到: %1").arg(filePath));
}

void MainWindow::onExportSvg() {
    if (!m_scene) return;
    QRectF itemsRect = m_scene->itemsBoundingRect();
    if (itemsRect.isEmpty()) {
        QMessageBox::warning(this, QString("导出失败"), QString("场景为空，没有可导出的内容"));
        return;
    }
    const qreal MARGIN = 40;
    itemsRect.adjust(-MARGIN, -MARGIN, MARGIN, MARGIN);
    QString filePath = QFileDialog::getSaveFileName(this, QString("导出 SVG"),
                                                    QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation),
                                                    QString("SVG Images (*.svg);;All files (*)"));
    if (filePath.isEmpty()) return;
    if (!filePath.endsWith(QString(".svg"), Qt::CaseInsensitive)) filePath += QString(".svg");
    QSvgGenerator generator;
    generator.setFileName(filePath);
    generator.setSize(QSize(qCeil(itemsRect.width()), qCeil(itemsRect.height())));
    generator.setViewBox(QRectF(0, 0, itemsRect.width(), itemsRect.height()));
    generator.setTitle(QString("leap 思维导图"));
    generator.setDescription(QString("Exported from leap %1 by %2").arg(APP_VERSION, AUTHOR_NAME));
    QPainter painter(&generator);
    painter.setRenderHint(QPainter::Antialiasing);
    m_scene->render(&painter, QRectF(), itemsRect);
    painter.end();
    QMessageBox::information(this, QString("导出成功"), QString("已保存到: %1").arg(filePath));
}

void MainWindow::onExportPpt() {
    if (!m_scene) return;
    QRectF itemsRect = m_scene->itemsBoundingRect();
    if (itemsRect.isEmpty()) {
        QMessageBox::warning(this, QString("导出失败"), QString("场景为空，没有可导出的内容"));
        return;
    }

    QString filePath = QFileDialog::getSaveFileName(this, QString("导出 PPT"),
                                                    QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation),
                                                    QString("PowerPoint Presentations (*.pptx);;All files (*)"));
    if (filePath.isEmpty()) return;
    if (!filePath.endsWith(QString(".pptx"), Qt::CaseInsensitive)) filePath += QString(".pptx");

    QString errorMessage;
    if (MindMapPptExporter::exportToPptx(m_scene, filePath, &errorMessage)) {
        QMessageBox::information(this, QString("导出成功"), QString("已保存到: %1").arg(filePath));
    } else {
        QMessageBox::warning(this, QString("导出失败"),
                             errorMessage.isEmpty() ? QString("无法写入 PPT 文件，请检查路径和权限") : errorMessage);
    }
}

void MainWindow::setupResponsiveToolbar() {
    m_moreBtn = new QToolButton(this);
    m_moreBtn->setText("⋮");
    m_moreBtn->setFixedSize(36, 36);
    m_moreBtn->setCursor(Qt::PointingHandCursor);
    m_moreBtn->setAutoRaise(false);
    m_moreBtn->setStyleSheet(
        "QToolButton {"
        "  background-color: transparent;"
        "  border: 1px solid transparent;"
        "  border-radius: 8px;"
        "  color: #5f6368;"
        "  font-size: 16px;"
        "  font-weight: bold;"
        "}"
        "QToolButton:hover {"
        "  background-color: rgba(241, 245, 249, 0.96);"
        "  border-color: #cbd5e1;"
        "}"
    );
    m_moreBtn->setVisible(false);

    QMenu* moreMenu = new QMenu(m_moreBtn);
    moreMenu->setStyleSheet(
        "QMenu {"
        "  background-color: #ffffff;"
        "  border: 1px solid #dadce0;"
        "  border-radius: 8px;"
        "  padding: 6px;"
        "}"
        "QMenu::item {"
        "  padding: 8px 24px;"
        "  border-radius: 4px;"
        "  color: #3c4043;"
        "}"
        "QMenu::item:selected {"
        "  background-color: #e8f0fe;"
        "  color: #1a73e8;"
        "}"
    );
    m_moreBtn->setMenu(moreMenu);
    m_moreBtn->setPopupMode(QToolButton::InstantPopup);
}

void MainWindow::updateZoomLabel() {
    if (!m_view || !m_zoomLabel) return;
    m_zoomLabel->setText(QStringLiteral("%1%").arg(m_view->zoomPercent()));
}

void MainWindow::resizeEvent(QResizeEvent* event) {
    QWidget::resizeEvent(event);
    updateZoomLabel();
    updateFloatingEditToolbar();
    positionFocusExitButton();
}

// 【优化】应用主题（深色/浅色）
void MainWindow::applyTheme(bool dark) {
    if (!m_toolbar) return;

    // 1. 先设全局节点主题状态，再让每个已加载画布按新主题重绘：节点与连线
    //    的颜色查询（themeHighlight/themeHover 等）读的就是这个静态状态。
    MindMapNode::setDarkMode(dark);

    // 主题是窗口级状态：所有已加载画布（含隐藏画布）都要换背景、节点颜色与滚动条样式，
    // 否则切回隐藏画布会看到旧主题。没有当前画布时只更新窗口自身样式。
    const auto views = m_workspace ? m_workspace->loadedViews() : QVector<MindMapView*>();
    for (MindMapView* view : views) applyCanvasViewTheme(view, dark);

    // 专注模式：所有已加载与后续创建的视图都临时隐藏小地图。
    for (MindMapView* view : views) view->setMiniMapSuppressed(m_focusMode);
    if (m_focusMode) {
        positionFocusExitButton();
        if (m_focusExitButton) m_focusExitButton->raise();
    }

    // 2. 主窗口自绘标题栏、命令栏、状态栏、菜单和按钮
    if (m_loadingOverlay) m_loadingOverlay->applyTheme(dark);
    updateWindowChrome(dark);
    // 侧边栏与画布同处一层，滚动条与背景各自套一份同样的样式，
    // 否则深色模式下侧边栏会是一条亮色竖条。
    applyPluginSidebarTheme(dark);
    if (m_floatingEditToolbar) {
        m_floatingEditToolbar->applyTheme(dark);
    }
    if (m_focusExitButton) m_focusExitButton->applyTheme(dark);

    // 3. 插件主题通知放到最后（updateWindowChrome 内部会刷新文档状态）
    if (m_pluginHost) m_pluginHost->notifyThemeChanged(dark);
}

// 给一个画布视图套用主题：背景、滚动条与节点/连线颜色。视图可能当前未显示，
// 所以不能依赖 m_view/m_scene 指针，也不改变任何画布的选中或当前状态。
void MainWindow::applyCanvasViewTheme(MindMapView* view, bool dark) {
    if (!view) return;

    view->setBackgroundBrush(QBrush(dark ? QColor(30, 30, 30) : Qt::white));

    // 滚动条样式与旧版 applyTheme 保持一致，也应用到隐藏视图。
    const QString scrollBarStyle = dark ? R"(
        QScrollBar:vertical { background: #2d2d2d; width: 12px; margin: 0px; border-radius: 6px; }
        QScrollBar::handle:vertical { background: #4a4a4a; min-height: 30px; border-radius: 6px; margin: 2px; }
        QScrollBar::handle:vertical:hover { background: #5a5a5a; }
        QScrollBar::add-line:vertical, QScrollBar::sub-line:vertical { height: 0px; }
        QScrollBar:horizontal { background: #2d2d2d; height: 12px; margin: 0px; border-radius: 6px; }
        QScrollBar::handle:horizontal { background: #4a4a4a; min-width: 30px; border-radius: 6px; margin: 2px; }
        QScrollBar::handle:horizontal:hover { background: #5a5a5a; }
        QScrollBar::add-line:horizontal, QScrollBar::sub-line:horizontal { width: 0px; }
    )" : R"(
        QScrollBar:vertical { background: #f0f0f0; width: 12px; margin: 0px; border-radius: 6px; }
        QScrollBar::handle:vertical { background: #c0c0c0; min-height: 30px; border-radius: 6px; margin: 2px; }
        QScrollBar::handle:vertical:hover { background: #a0a0a0; }
        QScrollBar::add-line:vertical, QScrollBar::sub-line:vertical { height: 0px; }
        QScrollBar:horizontal { background: #f0f0f0; height: 12px; margin: 0px; border-radius: 6px; }
        QScrollBar::handle:horizontal { background: #c0c0c0; min-width: 30px; border-radius: 6px; margin: 2px; }
        QScrollBar::handle:horizontal:hover { background: #a0a0a0; }
        QScrollBar::add-line:horizontal, QScrollBar::sub-line:horizontal { width: 0px; }
    )";
    view->setStyleSheet(scrollBarStyle);

    QGraphicsScene* scene = view->scene();
    if (!scene) return;
    // 更新所有节点颜色，并重建连接线。
    for (auto* item : scene->items()) {
        if (auto* node = dynamic_cast<MindMapNode*>(item)) {
            node->applyThemeColors();
        }
    }
    QVector<MindMapNode*> rootNodes;
    for (auto* item : scene->items()) {
        if (auto* node = dynamic_cast<MindMapNode*>(item)) {
            if (!node->parentNode()) rootNodes.append(node);
        }
    }
    for (auto* root : rootNodes) {
        root->clearEdges();
        root->updateAllEdges();
    }
    scene->update();
}

// 【新增】设置Windows标题栏深色模式
void MainWindow::setWindowsTitleBarDark(bool dark) {
    qDebug() << "[DEBUG] setWindowsTitleBarDark called, dark=" << dark;
#ifdef Q_OS_WIN
    HWND hwnd = reinterpret_cast<HWND>(winId());
    if (!hwnd) return;

    BOOL value = dark ? TRUE : FALSE;

    // 【修复】尝试两个不同的 DWM attribute 值（兼容不同 Windows 版本）
    HRESULT hr = DwmSetWindowAttribute(hwnd, DWMWA_USE_IMMERSIVE_DARK_MODE_22H2, &value, sizeof(value));
    if (FAILED(hr)) {
        hr = DwmSetWindowAttribute(hwnd, DWMWA_USE_IMMERSIVE_DARK_MODE_20H1, &value, sizeof(value));
    }

    // 【关键修复】强制刷新标题栏：通过微调窗口尺寸触发 DWM 重绘
    // 参考: https://stackoverflow.com/questions/74667186/redraw-titlebar-after-setting-dark-mode-in-windows
    if (IsWindowVisible(hwnd) && !IsIconic(hwnd)) {
        RECT rect = {};
        ::GetWindowRect(hwnd, &rect);
        int width = rect.right - rect.left;
        int height = rect.bottom - rect.top;

        // 先缩小1像素再恢复，强制 DWM 重绘非客户区
        SetWindowPos(hwnd, nullptr, 0, 0, width - 1, height,
                     SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED);
        SetWindowPos(hwnd, nullptr, 0, 0, width, height,
                     SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED);
    } else {
        // 窗口不可见时，使用传统方式
        SetWindowPos(hwnd, nullptr, 0, 0, 0, 0,
                     SWP_FRAMECHANGED | SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOOWNERZORDER);
    }

    // 额外发送 WM_NCPAINT 强制重绘标题栏
    RedrawWindow(hwnd, nullptr, nullptr, 
                 RDW_FRAME | RDW_INVALIDATE | RDW_UPDATENOW);
#endif
}
// 【新增】询问是否保存更改，返回用户的选择结果
// 【新增】保存确认对话框的返回结果
MainWindow::SaveChoice MainWindow::askSaveChanges() {
    if (!documentIsModified()) {
        return MainWindow::SaveChoice::Saved; // 没有更改，视为已保存
    }

    QString fileName = m_document ? m_document->filePath() : QString();
    if (fileName.isEmpty()) fileName = QString("未命名");
    else fileName = QFileInfo(fileName).fileName();

    QMessageBox msgBox(this);
    msgBox.setStyleSheet(QStringLiteral(R"(
        QMessageBox { background: #f8fafc; }
        QLabel { color: #1f2937; font-size: 14px; }
        QPushButton { min-width: 86px; min-height: 24px; max-height: 24px; padding: 3px 12px; font-size: 15px; font-weight: 500; border: 1px solid #cbd5e1; border-radius: 6px; background: #ffffff; color: #1f2937; }
        QPushButton:hover { background: #eff6ff; border-color: #93c5fd; }
    )"));
    msgBox.setWindowTitle(QString("leap"));
    msgBox.setText(QString("是否将更改保存到 %1？").arg(fileName));
    msgBox.setStandardButtons(QMessageBox::Save | QMessageBox::Discard | QMessageBox::Cancel);
    msgBox.setDefaultButton(QMessageBox::Save);
    msgBox.button(QMessageBox::Save)->setText(QString("保存"));
    msgBox.button(QMessageBox::Discard)->setText(QString("不保存"));
    msgBox.button(QMessageBox::Cancel)->setText(QString("取消"));
    msgBox.button(QMessageBox::Save)->setObjectName(QStringLiteral("primaryButton"));
    msgBox.setStyleSheet(msgBox.styleSheet() + QStringLiteral(R"(
        QPushButton#primaryButton { background: #2563eb; border-color: #2563eb; color: #ffffff; font-weight: 600; }
        QPushButton#primaryButton:hover { background: #1d4ed8; border-color: #1d4ed8; }
    )"));

    int ret = msgBox.exec();
    if (ret == QMessageBox::Save) {
        onSave();
        if (documentIsModified()) {
            return MainWindow::SaveChoice::Cancelled; // 保存失败或用户取消了保存对话框
        }
        return MainWindow::SaveChoice::Saved;
    } else if (ret == QMessageBox::Discard) {
        return MainWindow::SaveChoice::Discarded;
    } else {
        return MainWindow::SaveChoice::Cancelled;
    }
}

void MainWindow::closeEvent(QCloseEvent* event) {
    if (m_loading) {
        event->ignore();
        return;
    }
    auto choice = askSaveChanges();
    if (choice == MainWindow::SaveChoice::Cancelled) {
        event->ignore();
    } else {
        deleteBackupForFile(m_document ? m_document->filePath() : QString());
        event->accept();
    }
}

// 把插件提供的导出器追加到「文件 → 导出」子菜单。
// 只做导出，不做导入：导入要把外部格式映射回 Block 体系，接口面会大得多。
void MainWindow::appendPluginExporters() {
    if (!m_exportSubMenu || !m_pluginManager) return;
    const QList<PluginExporterEntry> exporters = m_pluginManager->exporters();
    if (exporters.isEmpty()) return;

    m_exportSubMenu->addSeparator();
    for (const PluginExporterEntry& entry : exporters) {
        LeapExporter* exporter = entry.exporter;
        if (!exporter) continue;
        const QString text = exporter->menuText();
        if (text.isEmpty()) continue;
        // 每个 action 单独捕获自己的 exporter，避免循环变量失效。
        connect(m_exportSubMenu->addAction(text), &QAction::triggered, this,
                [this, exporter, text]() {
                    const QString filter = exporter->fileFilter();
                    QString suffix = exporter->fileSuffix();
                    if (suffix.startsWith(QLatin1Char('.'))) suffix.remove(0, 1);
                    QString path = QFileDialog::getSaveFileName(
                        this, text, QString(), filter.isEmpty() ? QString() : filter);
                    if (path.isEmpty()) {
                        focusCurrentCanvas();
                        return;
                    }
                    if (!suffix.isEmpty() && !path.endsWith(QLatin1Char('.') + suffix,
                                                             Qt::CaseInsensitive)) {
                        path += QLatin1Char('.') + suffix;
                    }
                    QString error;
                    if (!exporter->exportDocument(m_pluginHost->documentToJson(), path, &error)) {
                        QMessageBox::warning(this, text,
                                             error.isEmpty() ? QStringLiteral("导出失败。") : error);
                    }
                    focusCurrentCanvas();
                });
    }
}
