#include "MindMapView.h"
#include "MindMapMiniMap.h"
#include <algorithm>
#include "MindMapNode.h"
#include "MindMapImageItem.h"
#include "MindMapSummaryItem.h"
#include "MindMapRelationshipItem.h"
#include "MindMapBlock.h"
#include "MindMapCommands.h"
#include "MindMapIO.h"
#include "MindMapHoverGeometry.h"
#include "MindMapHoverTracker.h"
#include "MindMapInteractionSettings.h"
#include "MindMapSceneRect.h"
#include "PerformanceMetrics.h"
#include <QGraphicsScene>
#include <QAction>
#include <QMenu>
#include <QScrollBar>
#include <QSettings>
#include <QWheelEvent>
#include <QMouseEvent>
#include <QKeyEvent>
#include <QApplication>
#include <QClipboard>
#include <QMimeData>
#include <QPushButton>
#include <QGraphicsPathItem>
#include <QGraphicsItemGroup>
#include <QGraphicsRectItem>
#include <QJsonDocument>
#include <QJsonArray>
#include <QDateTime>
#include <QParallelAnimationGroup>
#include <QPropertyAnimation>
#include <QScrollBar>
#include <QResizeEvent>
#include <QPen>
#include <QTimer>
#include <QDebug>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QTextStream>
#include <QToolTip>
#include <QVector>
#include <QSet>
#include <limits>
#include <cmath>

static const QString kLeapNodesMimeType = QStringLiteral("application/x-leap-nodes+json");

// 节点剪贴板以系统剪贴板为唯一事实来源：复制节点时覆盖系统剪贴板，粘贴时先看
// 这里是否是可解析的节点数组，没有节点数据才回退到图片/文本粘贴。
static QJsonArray readNodeClipboard() {
    const QMimeData* mime = QApplication::clipboard()->mimeData();
    if (!mime || !mime->hasFormat(kLeapNodesMimeType)) return QJsonArray();
    const QJsonDocument doc = QJsonDocument::fromJson(mime->data(kLeapNodesMimeType));
    return doc.isArray() ? doc.array() : QJsonArray();
}

namespace {

// 缩放的上下限。滚轮缩放本身不夹，但插件接口按百分比设置时必须夹住，
// 否则一次 3000% 就把画布甩到不可用。
constexpr int kMinZoomPercent = 20;
constexpr int kMaxZoomPercent = 400;

// LEAP_FRAME_LOG=<path> 时记录每一帧（paintEvent）的时间戳，退出时落盘为 CSV。
// 值为 "1" 时写到系统临时目录的 leap_frames.csv。默认不启用，零开销。
struct FrameLog {
    bool active = false;
    bool written = false;
    QString path;
    QElapsedTimer clock;
    QVector<qint64> endNs;
    QVector<qint64> paintNs;
    QVector<qint64> inputLatencyNs;  // -1 表示该帧之前没有待处理的输入
    qint64 pendingInputNs = -1;

    void init(const QString& configured) {
        path = (configured == QLatin1String("1"))
                   ? QDir(QDir::tempPath()).filePath(QStringLiteral("leap_frames.csv"))
                   : configured;
        endNs.reserve(200000);
        paintNs.reserve(200000);
        inputLatencyNs.reserve(200000);
        clock.start();
        active = true;
        qInfo().noquote() << "[leap-frame-log] recording to" << path;
    }

    // 记录"最早一个还没被画出来回应"的输入时刻，用于算 输入->出帧 的延迟。
    void noteInput() {
        if (active && pendingInputNs < 0) {
            pendingInputNs = clock.nsecsElapsed();
        }
    }

    void addFrame(qint64 startNs) {
        const qint64 now = clock.nsecsElapsed();
        endNs.append(now);
        paintNs.append(now - startNs);
        inputLatencyNs.append(pendingInputNs >= 0 ? (now - pendingInputNs) : -1);
        pendingInputNs = -1;
    }

    void flush() {
        if (!active || written) return;
        written = true;
        QFile f(path);
        if (!f.open(QIODevice::WriteOnly | QIODevice::Text)) {
            qWarning().noquote() << "[leap-frame-log] cannot write" << path;
            return;
        }
        QTextStream out(&f);
        out << "frame,time_ms,delta_ms,paint_ms,input_latency_ms\n";
        for (int i = 0; i < endNs.size(); ++i) {
            const double t = endNs.at(i) / 1e6;
            const double d = (i == 0) ? 0.0 : (endNs.at(i) - endNs.at(i - 1)) / 1e6;
            const qint64 lat = (i < inputLatencyNs.size()) ? inputLatencyNs.at(i) : -1;
            out << i << ',' << QString::number(t, 'f', 3) << ','
                << QString::number(d, 'f', 3) << ','
                << QString::number(paintNs.at(i) / 1e6, 'f', 3) << ','
                << (lat < 0 ? QString() : QString::number(lat / 1e6, 'f', 3)) << '\n';
        }
        f.close();
        qInfo().noquote() << "[leap-frame-log] wrote" << endNs.size() << "frames to" << path;
    }
};

FrameLog& frameLog();

void flushFrameLogAtExit() {
    frameLog().flush();
}

FrameLog& frameLog() {
    static FrameLog log;
    static bool initialized = false;
    if (!initialized) {
        initialized = true;
        const QString configured = qEnvironmentVariable("LEAP_FRAME_LOG").trimmed();
        if (!configured.isEmpty()) {
            log.init(configured);
            if (QCoreApplication::instance()) {
                QObject::connect(QCoreApplication::instance(), &QCoreApplication::aboutToQuit,
                                 qApp, []() { frameLog().flush(); });
            }
            qAddPostRoutine(&flushFrameLogAtExit);
        }
    }
    return log;
}

}  // namespace

namespace {

// 存活 MindMapView 登记表。
// 图元析构时（尤其是已被 removeItem 摘出场景的连线）scene() 已经是空指针，
// 没法再靠 scene()->views() 反查视图；这里保留一张全局表，让图元能无条件
// 通知到每一个还活着的视图去忘掉自己。
QSet<MindMapView*>& liveViewRegistry() {
    static QSet<MindMapView*> registry;
    return registry;
}

}  // namespace

const QSet<int> MindMapView::s_navKeys = {
    Qt::Key_Tab, Qt::Key_Backtab,
    Qt::Key_Return, Qt::Key_Enter,
    Qt::Key_Delete, Qt::Key_Backspace,
    Qt::Key_Up, Qt::Key_Down, Qt::Key_Left, Qt::Key_Right,
    Qt::Key_F2, Qt::Key_Space
};

MindMapView::MindMapView(QGraphicsScene* scene, QWidget* parent)
    : QGraphicsView(scene, parent), m_dragging(false), m_insertImgBtn(nullptr) {
    if (scene) {
        // 使用场景空间索引，让视口绘制和局部命中查询按空间筛选项目。
        // 所有项目在删除前都会显式从 scene 移除，避免索引悬空。
        scene->setItemIndexMethod(QGraphicsScene::BspTreeIndex);
    }
    setRenderHint(QPainter::Antialiasing);
    const QString requestedViewportMode = qEnvironmentVariable("LEAP_VIEWPORT_UPDATE_MODE").trimmed().toLower();
    if (requestedViewportMode == QStringLiteral("minimal")) {
        setViewportUpdateMode(QGraphicsView::MinimalViewportUpdate);
    } else if (requestedViewportMode == QStringLiteral("bounding")) {
        setViewportUpdateMode(QGraphicsView::BoundingRectViewportUpdate);
    } else if (requestedViewportMode == QStringLiteral("smart")) {
        setViewportUpdateMode(QGraphicsView::SmartViewportUpdate);
    } else if (requestedViewportMode == QStringLiteral("full")) {
        setViewportUpdateMode(QGraphicsView::FullViewportUpdate);
    } else {
        setViewportUpdateMode(QGraphicsView::SmartViewportUpdate);
    }
    m_defaultViewportUpdateMode = viewportUpdateMode();
    setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOn);
    setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOn);
    setTransformationAnchor(QGraphicsView::AnchorUnderMouse);
    setResizeAnchor(QGraphicsView::AnchorViewCenter);
    setBackgroundBrush(QBrush(Qt::white));
    setMouseTracking(true);
    // 【修复】显式设置强焦点策略，确保能接收键盘事件
    setFocusPolicy(Qt::StrongFocus);

    QString scrollBarStyle = R"(
        QScrollBar:vertical {
            background: #f0f0f0;
            width: 12px;
            margin: 0px;
            border-radius: 6px;
        }
        QScrollBar::handle:vertical {
            background: #c0c0c0;
            min-height: 30px;
            border-radius: 6px;
            margin: 2px;
        }
        QScrollBar::handle:vertical:hover {
            background: #a0a0a0;
        }
        QScrollBar::add-line:vertical, QScrollBar::sub-line:vertical {
            height: 0px;
        }
        QScrollBar:horizontal {
            background: #f0f0f0;
            height: 12px;
            margin: 0px;
            border-radius: 6px;
        }
        QScrollBar::handle:horizontal {
            background: #c0c0c0;
            min-width: 30px;
            border-radius: 6px;
            margin: 2px;
        }
        QScrollBar::handle:horizontal:hover {
            background: #a0a0a0;
        }
        QScrollBar::add-line:horizontal, QScrollBar::sub-line:horizontal {
            width: 0px;
        }
    )";
    setStyleSheet(scrollBarStyle);

    // 新建/打开文档时的默认视野缩放（新用户第一眼看到的比例）。
    scale(0.7, 0.7);

    m_miniMap = new MindMapMiniMap(this);
    updateMiniMapGeometry();

    // 小地图上的单击/拖拽都走同一个入口：点击平滑传送，拖拽直接跟手。
    connect(m_miniMap, &MindMapMiniMap::panRequested, this,
            [this](const QPointF& sceneCenter, bool animated) {
                panToSceneCenter(sceneCenter, animated);
            });
    // 开始操作时先停掉正在跑的视口动画，否则缓动值会覆盖手动滚动，拖动会一顿一顿。
    connect(m_miniMap, &MindMapMiniMap::interactionStarted,
            this, &MindMapView::stopViewportAnimation);

    connect(horizontalScrollBar(), &QScrollBar::valueChanged, this,
            [this]() { scheduleMiniMapForViewportChange(); });
    connect(verticalScrollBar(), &QScrollBar::valueChanged, this,
            [this]() { scheduleMiniMapForViewportChange(); });
    if (scene) {
        connect(scene, &QGraphicsScene::changed, m_miniMap, &MindMapMiniMap::invalidateCache);
        connect(scene, &QGraphicsScene::changed, this, [this]() {
            m_hoverQueryCacheDirty = true;
        });
        connect(scene, &QObject::destroyed, this, [this]() {
            resetStateForSceneChange();
        });
    }

    // 创建后立刻按设置决定显/隐，常亮模式不必等第一次视野移动。
    reloadMiniMapSettings();

    liveViewRegistry().insert(this);
}

MindMapView::~MindMapView() {
    // 先摘表：本视图即将消失，之后图元析构不必再通知到这里。
    liveViewRegistry().remove(this);
}

void MindMapView::notifySummaryItemGoingAway(MindMapSummaryItem* item) {
    if (!item) return;
    // 遍历副本：被通知的视图在 forgetSummaryItem 里不会增删本表，
    // 但取副本可以避免任何重入意外。
    const auto views = liveViewRegistry();
    for (auto* view : views) {
        if (view) view->forgetSummaryItem(item);
    }
}

void MindMapView::notifyRelationshipItemGoingAway(MindMapRelationshipItem* item) {
    if (!item) return;
    const auto views = liveViewRegistry();
    for (auto* view : views) {
        if (view) view->forgetRelationshipItem(item);
    }
}

void MindMapView::notifyNodeGoingAway(MindMapNode* node) {
    if (!node) return;
    const auto views = liveViewRegistry();
    for (auto* view : views) {
        if (view) view->forgetNode(node);
    }
}

QVector<MindMapNode*> MindMapView::selectedNodes() const {
    QVector<MindMapNode*> nodes;
    if (!scene()) return nodes;
    for (auto* item : scene()->items()) {
        if (auto* node = dynamic_cast<MindMapNode*>(item)) {
            if (node->isNodeSelected() && !node->isEditing()) {
                nodes.append(node);
            }
        }
    }
    return nodes;
}

int MindMapView::selectedNodeCount() const {
    return selectedNodes().size();
}

void MindMapView::invalidateHoverQueryCache() {
    m_hoverQueryRect = QRectF();
    m_hoverQueryItems.clear();
    m_hasHoverQueryCache = false;
    m_hoverQueryCacheDirty = false;
}

void MindMapView::resetStateForSceneChange() {
    invalidateHoverQueryCache();
    m_hoverTracker.clear(scene());
    resetDragState();
    m_autoEditClickCandidate = nullptr;
    m_autoEditClickStartPos = QPoint();
    m_isResizingNode = false;
    m_resizingNode = nullptr;
    m_resizeEdge = 0;
    m_dragging = false;
    m_rightDragReported = false;
    // 概要作用框的两条反向裸指针也必须一起失效：
    // 场景会被整体 clear()，作用框图元和概要节点都会在这次清理中消失，
    // 之后再有人用这两个指针就是访问已释放内存（打开/替换文档后一晃鼠标即闪退）。
    cancelSummaryBoundaryDrag();
    m_hoveredCoverItem = nullptr;
    // 连线交互态同理：场景 clear 会把连线图元和预览虚线一起销毁，
    // 这里只置空不 delete（delete 会撞上场景自己的清理，双删闪退）。
    m_linkMode = false;
    m_linkFromNode = nullptr;
    m_linkPreviewItem = nullptr;
    m_linkJustCompleted = false;
    m_selectedRelationship = nullptr;
    m_labelDragRelationship = nullptr;
    m_labelDragMoved = false;
    m_bendDragRelationship = nullptr;
    m_bendDragMoved = false;
    m_bendDragWasDefaultArc = false;
    m_endpointDragRelationship = nullptr;
    m_endpointDragOrigNode = nullptr;
    m_endpointDragMoved = false;
    m_endpointDragHadDir = false;
    m_endpointDragRightCancel = false;
}

void MindMapView::resetForSceneChange() {
    resetStateForSceneChange();
}

// 画布切换前收尾：只清交互瞬态，场景内容、zoom、滚动条、选中与撤销栈全部保留。
// 与 resetStateForSceneChange() 的区别：
//   - 场景不会被清空，所以预览虚线/框选矩形等由视图拥有的临时图元要主动 delete；
//   - 拖动过程中已经实时改写的几何（概要范围/端点/标签位置/弯度/节点宽度）要
//     回滚到拖前状态，否则会留下无法撤销的变更；
//   - 保留选中（节点与连线）、当前缩放与滚动位置。
void MindMapView::endInteractionForCanvasSwitch() {
    // 正在跑的视野动画会在隐藏后继续写滚动条，先停掉；不改当前滚动位置。
    stopViewportAnimation();

    // 连线标签编辑框也是编辑态：按正常失焦语义提交，避免编辑框/焦点被带进隐藏视图。
    // commitAnyRelationshipLabelEdit() 只提交标签并压入当前画布的撤销栈，不清场景。
    commitAnyRelationshipLabelEdit();

    // 悬停态：tracker.clear() 只解除 owner，节点自身的 m_isHovered 仍需清掉，
    // 否则隐藏画布切回来时虚线悬停框会残留到下一次鼠标移动。
    if (scene()) {
        const QPointF farAway(-1.0e9, -1.0e9);
        const auto items = scene()->items();
        for (QGraphicsItem* item : items) {
            if (auto* node = dynamic_cast<MindMapNode*>(item)) {
                if (node->isHovered()) node->updateHoverState(farAway);
            }
        }
    }
    if (m_hoveredCoverItem && MindMapSummaryItem::isLive(m_hoveredCoverItem)) {
        m_hoveredCoverItem->setCoverHovered(false);
    }
    m_hoveredCoverItem = nullptr;
    m_hoverTracker.clear(scene());
    invalidateHoverQueryCache();

    // 连线模式与虚线预览：场景保留，因此必须真正删除预览图元。
    if (m_linkMode || m_linkFromNode || m_linkPreviewItem) {
        cancelLinkMode();
    }
    m_linkJustCompleted = false;

    // 连线标签拖动：回滚到拖前位置并清拖动态。
    if (m_labelDragRelationship) {
        if (MindMapRelationshipItem::isLive(m_labelDragRelationship)) {
            m_labelDragRelationship->setLabelT(m_labelDragStartT);
        }
        m_labelDragRelationship = nullptr;
        m_labelDragMoved = false;
    }
    // 弯度手柄拖动：按拖前模式恢复（与 MoveRelationshipBendCommand::undo 一致）。
    if (m_bendDragRelationship) {
        if (MindMapRelationshipItem::isLive(m_bendDragRelationship)) {
            if (m_bendDragWasAuto) {
                m_bendDragRelationship->setBendsAutomatic();
            } else if (m_bendDragWasDefaultArc) {
                m_bendDragRelationship->resetBends();
            } else {
                m_bendDragRelationship->setBendManual(m_bendDragIndex, m_bendDragOldPos);
            }
        }
        m_bendDragRelationship = nullptr;
        m_bendDragMoved = false;
        m_bendDragWasAuto = true;
        m_bendDragWasDefaultArc = false;
    }
    // 端点拖动：恢复拖前端点/固定状态并清指针。
    if (m_endpointDragRelationship) {
        cancelEndpointDrag();
    }
    m_endpointDragRelationship = nullptr;
    m_endpointDragOrigNode = nullptr;
    m_endpointDragMoved = false;
    m_endpointDragHadDir = false;
    m_endpointDragRightCancel = false;

    // 概要作用框边界拖动：回滚到拖前覆盖区间，再丢掉边界指针与悬停指针。
    if (m_summaryBoundaryNode) {
        if (MindMapNode::isLive(m_summaryBoundaryNode)) {
            MindMapNode* summary = m_summaryBoundaryNode;
            if (MindMapNode* parent = summary->parentNode()) {
                const QVector<MindMapNode*> siblings = parent->childNodes();
                if (m_summaryBoundaryStartFirst >= 0 && m_summaryBoundaryStartLast >= 0 &&
                    m_summaryBoundaryStartFirst < siblings.size() &&
                    m_summaryBoundaryStartLast < siblings.size()) {
                    summary->setCoverRange(siblings.at(m_summaryBoundaryStartFirst),
                                           siblings.at(m_summaryBoundaryStartLast),
                                           m_summaryBoundaryStartFirst,
                                           m_summaryBoundaryStartLast);
                    parent->updateAllSummaryGeometry();
                }
            }
        }
        cancelSummaryBoundaryDrag();
    }

    // 节点宽度拖动：恢复拖前宽度（预览值不进入撤销栈）。
    if (m_isResizingNode && m_resizingNode && MindMapNode::isLive(m_resizingNode)) {
        m_resizingNode->setNodeContentWidth(m_resizeStartWidth);
        if (scene()) scene()->update();
    }
    m_isResizingNode = false;
    m_resizingNode = nullptr;
    m_resizeEdge = 0;

    // 节点拖动/框选/多选拖动：归还透明度、删除拖拽代理/框选矩形/落点指示器。
    // resetDragState() 只恢复多选列表里的节点透明度，单选拖动的主节点要在这里
    // 单独恢复（mouseRelease 路径原本是在调用前手动恢复的）。
    if (m_draggedNode && MindMapNode::isLive(m_draggedNode)) {
        m_draggedNode->setOpacity(1.0);
    }
    resetDragState();
    m_autoEditClickCandidate = nullptr;
    m_autoEditClickStartPos = QPoint();
    m_dragging = false;
    m_rightDragReported = false;
    m_rightDragStartPos = QPoint();
    m_lastPos = QPoint();
    viewport()->setCursor(Qt::ArrowCursor);

    // 明确不动：节点/连线选中（m_selectedRelationship 及各节点选中态）、
    // 视图 transform/滚动条、撤销栈、场景内容。
    if (scene()) scene()->update();
}

void MindMapView::forgetNode(MindMapNode* node) {
    if (!node) return;
    // 节点即将析构：悬停查询缓存里可能还存着指向它的裸指针，立刻整体作废。
    invalidateHoverQueryCache();
    // 该节点已进入析构流程：凡是本视图为它保留的交互态都要就地作废，
    // 否则后续的 mouseMove / mouseRelease / undo 会继续解引用它。
    if (m_summaryBoundaryNode == node) {
        cancelSummaryBoundaryDrag();
    }
    if (m_clickCandidateNode == node) {
        m_clickCandidateNode = nullptr;
        m_dragCandidate = false;
    }
    if (m_autoEditClickCandidate == node) {
        m_autoEditClickCandidate = nullptr;
    }
    if (m_draggedNode == node) {
        m_draggedNode = nullptr;
        m_dragging = false;
        m_isDraggingNode = false;
    }
    if (m_dropTargetNode == node) {
        m_dropTargetNode = nullptr;
        m_dropInsertIndex = -1;
    }
    if (m_resizingNode == node) {
        m_resizingNode = nullptr;
        m_isResizingNode = false;
        m_resizeEdge = 0;
    }
    if (!m_multiDragNodes.isEmpty()) {
        for (int i = m_multiDragNodes.size() - 1; i >= 0; --i) {
            if (m_multiDragNodes.at(i) != node) continue;
            m_multiDragNodes.remove(i);
            if (i < m_multiDragStartPositions.size()) m_multiDragStartPositions.remove(i);
        }
    }
    // 连线交互态里也存了节点裸指针：连线模式起点、端点拖动改挂前的原节点。
    // 节点在拖动/建线过程中被撤销删除时不清掉，下一次 mouseMove 就会崩。
    if (m_linkFromNode == node) {
        cancelLinkMode();
    }
    if (m_endpointDragOrigNode == node) {
        m_endpointDragOrigNode = nullptr;
        m_endpointDragMoved = false;
        m_endpointDragHadDir = false;
        m_endpointDragRelationship = nullptr;
    }
    // 框选矩形/拖拽指示器里不会存节点指针，无需处理。
}

void MindMapView::forgetSummaryItem(MindMapSummaryItem* item) {
    if (!item) return;
    invalidateHoverQueryCache();
    if (m_hoveredCoverItem == item) {
        m_hoveredCoverItem = nullptr;
    }
}

void MindMapView::forgetRelationshipItem(MindMapRelationshipItem* item) {
    if (!item) return;
    invalidateHoverQueryCache();
    // 该连线已进入析构流程：把它从视图的选中/标签拖动等交互态里摘掉，
    // 否则后续的 mouseMove / keyPress 会继续解引用已释放内存。
    if (m_selectedRelationship == item) {
        m_selectedRelationship = nullptr;
    }
    if (m_labelDragRelationship == item) {
        m_labelDragRelationship = nullptr;
        m_labelDragMoved = false;
    }
    if (m_bendDragRelationship == item) {
        m_bendDragRelationship = nullptr;
        m_bendDragMoved = false;
        m_bendDragWasDefaultArc = false;
    }
    if (m_endpointDragRelationship == item) {
        // 拖动中连线被销毁：无可恢复的几何，直接作废拖动态。
        m_endpointDragRelationship = nullptr;
        m_endpointDragOrigNode = nullptr;
        m_endpointDragMoved = false;
    }
}

// ===== 关系连线：命中测试与选中 =====

MindMapRelationshipItem* MindMapView::relationshipAt(const QPointF& scenePos) const {
    if (!scene()) return nullptr;
    // 按层级从上往下找：节点(0) > 连线(-0.5) > 分支连线(-1)。
    const auto hits = scene()->items(scenePos, Qt::IntersectsItemShape, Qt::DescendingOrder);
    for (auto* item : hits) {
        // 标签编辑框优先：点击落在编辑框上时交给 Qt 路由（光标定位/选择文字）。
        if (auto* txt = dynamic_cast<QGraphicsTextItem*>(item)) {
            if (dynamic_cast<MindMapRelationshipItem*>(txt->parentItem())) return nullptr;
        }
        if (auto* rel = dynamic_cast<MindMapRelationshipItem*>(item)) {
            if (MindMapRelationshipItem::isLive(rel)) return rel;
            continue;
        }
        // 节点/概要在连线上层：命中它们就不算点在连线上。
        if (dynamic_cast<MindMapNode*>(item) || dynamic_cast<MindMapSummaryItem*>(item)) {
            return nullptr;
        }
    }
    return nullptr;
}

MindMapRelationshipItem* MindMapView::relationshipBetween(
        MindMapNode* a, MindMapNode* b, const MindMapRelationshipItem* exclude) const {
    if (!MindMapNode::isLive(a) || !MindMapNode::isLive(b)) return nullptr;
    MindMapNode* root = a->getRoot();
    if (!root) return nullptr;
    for (auto* rel : root->relationshipItems()) {
        if (!MindMapRelationshipItem::isLive(rel)) continue;
        if (rel == exclude) continue;
        MindMapNode* f = rel->fromNode();
        MindMapNode* t = rel->toNode();
        if ((f == a && t == b) || (f == b && t == a)) return rel;
    }
    return nullptr;
}

void MindMapView::setRelationshipSelection(MindMapRelationshipItem* rel) {
    if (m_selectedRelationship && m_selectedRelationship != rel &&
        MindMapRelationshipItem::isLive(m_selectedRelationship)) {
        m_selectedRelationship->setRelationshipSelected(false);
    }
    m_selectedRelationship = nullptr;
    if (rel && MindMapRelationshipItem::isLive(rel)) {
        // 连线选中与节点选中互斥：选中连线时清掉节点选中。
        clearNodeSelection();
        rel->setRelationshipSelected(true);
        m_selectedRelationship = rel;
    }
    if (scene()) scene()->update();
}

// ===== 关系连线：选中变化通知 =====

void MindMapView::notifyNodeSelectionChanged() {
    if (!m_selectionNotifyTimer) {
        m_selectionNotifyTimer = new QTimer(this);
        m_selectionNotifyTimer->setSingleShot(true);
        m_selectionNotifyTimer->setInterval(0);
        connect(m_selectionNotifyTimer, &QTimer::timeout, this,
                &MindMapView::flushSelectionNotification);
    }
    // 零延时合并：一次交互（框选/批量命令/撤销）里连续多次 setNodeSelected
    // 只在事件循环回到时发一次 nodeSelectionChanged。
    m_selectionNotifyTimer->start();
}

void MindMapView::flushSelectionNotification() {
    // 节点选中出现时，连线选中让位（两套选中互斥）。
    // 放在合并回调里做，可以统一覆盖鼠标、键盘、撤销/重做等所有改选中的路径。
    if (m_selectedRelationship && selectedNodeCount() > 0) {
        if (MindMapRelationshipItem::isLive(m_selectedRelationship)) {
            m_selectedRelationship->setRelationshipSelected(false);
        }
        m_selectedRelationship = nullptr;
    }
    emit nodeSelectionChanged();
}

// ===== 关系连线：连线模式 =====

void MindMapView::startLinkMode(MindMapNode* fromNode) {
    if (!MindMapNode::isLive(fromNode) || !scene()) return;
    cancelLinkMode();
    m_linkMode = true;
    m_linkFromNode = fromNode;
    // 起点保持选中，作为连线起点的视觉锚。
    updateLinkPreview(mapToScene(viewport()->mapFromGlobal(QCursor::pos())));
    updateNodeHoverState(mapToScene(viewport()->mapFromGlobal(QCursor::pos())));
    setFocus();
    if (scene()) scene()->update();
}

void MindMapView::cancelLinkMode() {
    m_linkMode = false;
    m_linkFromNode = nullptr;
    if (m_linkPreviewItem) {
        if (m_linkPreviewItem->scene()) m_linkPreviewItem->scene()->removeItem(m_linkPreviewItem);
        delete m_linkPreviewItem;
        m_linkPreviewItem = nullptr;
    }
    // 退出连线模式时清掉悬浮态，否则目标节点的虚线外框会一直留着。
    m_hoverTracker.clear(scene());
    invalidateHoverQueryCache();
    if (scene()) scene()->update();
}

void MindMapView::updateLinkPreview(const QPointF& scenePos) {
    if (!scene() || !MindMapNode::isLive(m_linkFromNode)) return;
    if (!m_linkPreviewItem) {
        m_linkPreviewItem = new QGraphicsPathItem;
        m_linkPreviewItem->setZValue(-0.4);   // 连线(-0.5)之上、节点(0)之下
        QPen pen(MindMapNode::themeHighlight());
        pen.setStyle(Qt::DashLine);
        pen.setWidth(2.5);
        pen.setCapStyle(Qt::RoundCap);
        pen.setJoinStyle(Qt::RoundJoin);
        m_linkPreviewItem->setPen(pen);
        scene()->addItem(m_linkPreviewItem);
    }
    const QPointF fromAnchor =
        MindMapRelationshipItem::anchorPointFor(m_linkFromNode, scenePos);
    QPainterPath path;
    path.moveTo(fromAnchor);
    path.lineTo(scenePos);
    // 鼠标端画一个小箭头，提示连线方向（箭头落在目标端）。
    QPointF dir = scenePos - fromAnchor;
    const qreal len = std::sqrt(dir.x() * dir.x() + dir.y() * dir.y());
    if (len > 1.0) {
        const QPointF unit = dir / len;
        const QPointF perp(-unit.y(), unit.x());
        const QPointF back = scenePos - unit * 11.0;
        path.moveTo(back + perp * 4.5);
        path.lineTo(scenePos);
        path.lineTo(back - perp * 4.5);
    }
    m_linkPreviewItem->setPath(path);
    m_linkPreviewItem->setVisible(true);
}

void MindMapView::handleLinkModePress(const QPointF& scenePos) {
    if (!scene() || !MindMapNode::isLive(m_linkFromNode) ||
        m_linkFromNode->scene() != scene()) {
        cancelLinkMode();
        return;
    }
    // 找点击处的节点（与主流程相同的父链解析方式）。
    MindMapNode* clickedNode = nullptr;
    const auto hits = scene()->items(scenePos, Qt::IntersectsItemShape, Qt::DescendingOrder);
    for (auto* item : hits) {
        for (QGraphicsItem* p = item; p; p = p->parentItem()) {
            if ((clickedNode = dynamic_cast<MindMapNode*>(p))) break;
        }
        if (clickedNode) break;
    }
    if (!clickedNode || !MindMapNode::isLive(clickedNode) || clickedNode->scene() != scene()) {
        // 点空白：取消连线模式。
        cancelLinkMode();
        return;
    }
    if (clickedNode == m_linkFromNode) {
        // 点回起点：保持模式，等用户点真正的目标。
        return;
    }
    // 重复拦截：同一对节点（不分方向）已连线则提示并保持模式。
    if (relationshipBetween(m_linkFromNode, clickedNode)) {
        QToolTip::showText(QCursor::pos(), QStringLiteral("这两个节点已连线"));
        return;
    }
    // 创建单向箭头连线：从起点指向目标（箭头画在目标端）。
    MindMapNode* from = m_linkFromNode;
    MindMapRelationshipItem* created = nullptr;
    if (MindMapNode::s_undoStack) {
        auto* command = new AddRelationshipCommand(from, clickedNode, false, true, scene());
        created = command->relationship();
        MindMapNode::s_undoStack->push(command);
    } else {
        created = new MindMapRelationshipItem(from, clickedNode);
        created->setArrowAtFrom(false);
        created->setArrowAtTo(true);
        created->applyDefaultStyle();
        if (MindMapNode* root = from->getRoot()) root->addRelationship(created);
    }
    cancelLinkMode();
    m_linkJustCompleted = true;
    if (created) setRelationshipSelection(created);
}

MindMapRelationshipItem* MindMapView::createRelationshipFromSelection() {
    if (!scene()) return nullptr;
    const QVector<MindMapNode*> selected = selectedNodes();
    if (selected.size() != 2) return nullptr;
    MindMapNode* a = selected.at(0);
    MindMapNode* b = selected.at(1);
    if (!MindMapNode::isLive(a) || !MindMapNode::isLive(b)) return nullptr;
    if (relationshipBetween(a, b)) {
        QToolTip::showText(QCursor::pos(), QStringLiteral("这两个节点已连线"));
        return nullptr;
    }
    MindMapRelationshipItem* created = nullptr;
    if (MindMapNode::s_undoStack) {
        auto* command = new AddRelationshipCommand(a, b, true, true, scene());
        created = command->relationship();
        MindMapNode::s_undoStack->push(command);
    } else {
        created = new MindMapRelationshipItem(a, b);
        created->setArrowAtFrom(true);
        created->setArrowAtTo(true);
        created->applyDefaultStyle();
        if (MindMapNode* root = a->getRoot()) root->addRelationship(created);
    }
    if (created) setRelationshipSelection(created);
    return created;
}

// ===== 关系连线：端点拖动（钉端点/改挂） =====

void MindMapView::updateEndpointDrag(const QPointF& scenePos) {
    MindMapRelationshipItem* rel = m_endpointDragRelationship;
    if (!scene() || !MindMapRelationshipItem::isLive(rel)) return;
    const bool fromEnd = m_endpointDragFromEnd;
    // 另一端的节点不可作改挂目标（防 from==to 自环）。
    MindMapNode* otherEnd = fromEnd ? rel->toNode() : rel->fromNode();
    if (!MindMapNode::isLive(otherEnd)) otherEnd = nullptr;
    // 悬停节点（父链解析，同 mousePressEvent 的 clickedNode 识别）。
    MindMapNode* hovered = nullptr;
    const auto hits = scene()->items(scenePos, Qt::IntersectsItemShape, Qt::DescendingOrder);
    for (auto* item : hits) {
        for (QGraphicsItem* p = item; p; p = p->parentItem()) {
            if (auto* node = dynamic_cast<MindMapNode*>(p)) {
                if (MindMapNode::isLive(node)) hovered = node;
                break;
            }
        }
        if (hovered) break;
    }
    if (hovered == otherEnd) hovered = nullptr;
    MindMapNode* target = hovered ? hovered : m_endpointDragOrigNode;
    if (!MindMapNode::isLive(target)) return;
    // 鼠标与目标节点中心的连线方向；鼠标压在中心上（<0.5px）时
    // 沿用上一帧方向（首帧则用指向另一端锚点的方向），避免除以零。
    const QPointF center = target->mapRectToScene(target->rect()).center();
    QPointF dir = scenePos - center;
    if (QPointF::dotProduct(dir, dir) < 0.25) {
        if (m_endpointDragHadDir) {
            dir = m_endpointDragLastDir;
        } else {
            dir = (fromEnd ? rel->anchorTo() : rel->anchorFrom()) - center;
            if (QPointF::dotProduct(dir, dir) < 1e-9) dir = QPointF(1, 0);
        }
    }
    const qreal len = std::sqrt(QPointF::dotProduct(dir, dir));
    if (len < 1e-9) return;
    dir /= len;
    m_endpointDragLastDir = dir;
    m_endpointDragHadDir = true;
    // 实时应用：悬停其他节点即换节点（预览改挂），端点钉在边框交点上。
    if (fromEnd) {
        if (rel->fromNode() != target) rel->setFromNode(target);
        rel->setFromPinned(true, std::atan2(dir.y(), dir.x()));
    } else {
        if (rel->toNode() != target) rel->setToNode(target);
        rel->setToPinned(true, std::atan2(dir.y(), dir.x()));
    }
}

void MindMapView::cancelEndpointDrag() {
    MindMapRelationshipItem* rel = m_endpointDragRelationship;
    const bool fromEnd = m_endpointDragFromEnd;
    MindMapNode* origNode = m_endpointDragOrigNode;
    const bool origPinned = m_endpointDragOrigPinned;
    const qreal origAngle = m_endpointDragOrigAngle;
    m_endpointDragRelationship = nullptr;
    m_endpointDragOrigNode = nullptr;
    m_endpointDragMoved = false;
    viewport()->setCursor(Qt::ArrowCursor);
    if (MindMapRelationshipItem::isLive(rel) && MindMapNode::isLive(origNode)) {
        if (fromEnd) {
            rel->setFromNode(origNode);
            rel->setFromPinned(origPinned, origAngle);
        } else {
            rel->setToNode(origNode);
            rel->setToPinned(origPinned, origAngle);
        }
    }
    if (scene()) scene()->update();
}

// ===== 关系连线：右键菜单 =====

void MindMapView::showRelationshipContextMenu(const QPoint& globalPos) {
    MindMapRelationshipItem* rel = m_selectedRelationship;
    if (!MindMapRelationshipItem::isLive(rel) || rel->isLabelEditing()) return;
    QMenu menu(this);
    menu.setObjectName(QStringLiteral("relationshipContextMenu"));

    // ---- 箭头方向（四选一，checkable 互斥）----
    const bool curFrom = rel->arrowAtFrom();
    const bool curTo = rel->arrowAtTo();
    struct ArrowOption { const char* text; bool from; bool to; };
    const ArrowOption options[] = {
        {"无箭头", false, false},
        {"起点 → 终点", false, true},
        {"终点 → 起点", true, false},
        {"双向", true, true},
    };
    QMenu* arrowsMenu = menu.addMenu(QStringLiteral("箭头方向"));
    for (const auto& opt : options) {
        QAction* act = arrowsMenu->addAction(QString::fromUtf8(opt.text), this, [this, rel, opt]() {
            if (!MindMapRelationshipItem::isLive(rel)) return;
            if (rel->arrowAtFrom() == opt.from && rel->arrowAtTo() == opt.to) return;
            const bool oldFrom = rel->arrowAtFrom();
            const bool oldTo = rel->arrowAtTo();
            rel->setArrowAtFrom(opt.from);
            rel->setArrowAtTo(opt.to);
            if (MindMapNode::s_undoStack) {
                MindMapNode::s_undoStack->push(
                    new ChangeRelationshipArrowsCommand(rel, oldFrom, oldTo, opt.from, opt.to));
            }
        });
        act->setCheckable(true);
        act->setChecked(curFrom == opt.from && curTo == opt.to);
    }

    menu.addSeparator();
    menu.addAction(QStringLiteral("编辑标签"), this, [this, rel]() {
        if (MindMapRelationshipItem::isLive(rel)) rel->startLabelEdit();
    });
    QAction* resetBends = menu.addAction(QStringLiteral("重置弯度"), this, [this, rel]() {
        if (!MindMapRelationshipItem::isLive(rel)) return;
        // 重置前状态快照：默认弧（manual+非定制）已与目标一致，跳过；
        // 其余（定制/自动）都回到默认弧。undo 按拖前模式恢复。
        if (rel->hasManualBends() && !rel->hasCustomizedBends()) return;
        const bool wasAuto = !rel->hasManualBends();
        const QPointF h1 = rel->bendHandlePos(0);
        const QPointF h2 = rel->bendHandlePos(1);
        rel->resetBends();
        if (MindMapNode::s_undoStack) {
            MindMapNode::s_undoStack->push(new ResetRelationshipBendsCommand(rel, wasAuto, h1, h2));
        }
    });
    // 默认弧状态下无可重置（已与目标一致）→ 置灰；定制/自动均可回默认弧。
    resetBends->setEnabled(rel->hasCustomizedBends() || !rel->hasManualBends());
    QAction* resetEndpoints = menu.addAction(QStringLiteral("重置端点位置"), this, [this, rel]() {
        if (!MindMapRelationshipItem::isLive(rel)) return;
        if (!rel->isFromPinned() && !rel->isToPinned()) return;
        const bool oldFromPinned = rel->isFromPinned();
        const qreal oldFromAngle = rel->fromAngle();
        const bool oldToPinned = rel->isToPinned();
        const qreal oldToAngle = rel->toAngle();
        rel->resetEndpointPins();
        if (MindMapNode::s_undoStack) {
            MindMapNode::s_undoStack->push(new ResetRelationshipEndpointsCommand(
                rel, oldFromPinned, oldFromAngle, oldToPinned, oldToAngle));
        }
    });
    resetEndpoints->setEnabled(rel->isFromPinned() || rel->isToPinned());
    menu.addSeparator();
    menu.addAction(QStringLiteral("删除连线"), this, [this, rel]() {
        if (!MindMapRelationshipItem::isLive(rel)) return;
        setRelationshipSelection(nullptr);
        if (MindMapNode::s_undoStack) {
            MindMapNode::s_undoStack->push(new RemoveRelationshipCommand(rel, scene()));
        } else {
            if (MindMapNode* root = rel->fromNode() ? rel->fromNode()->getRoot() : nullptr) {
                root->removeRelationship(rel);
            }
            delete rel;
        }
    });
    menu.exec(globalPos);
}

// ===== 关系连线：标签编辑收尾 =====

MindMapRelationshipItem* MindMapView::findLabelEditingRelationship() const {
    if (!scene()) return nullptr;
    for (auto* item : scene()->items()) {
        if (auto* rel = dynamic_cast<MindMapRelationshipItem*>(item)) {
            if (rel->isLabelEditing()) return rel;
        }
    }
    return nullptr;
}

void MindMapView::commitAnyRelationshipLabelEdit() {
    if (findLabelEditingRelationship()) {
        finishRelationshipLabelEdit(true);
    }
}

void MindMapView::finishRelationshipLabelEdit(bool accept) {
    MindMapRelationshipItem* editing = findLabelEditingRelationship();
    if (!editing) return;
    const QString oldLabel = editing->label();
    editing->commitLabelEdit(accept);
    if (!MindMapRelationshipItem::isLive(editing)) return;
    const QString newLabel = editing->label();
    // 提交且文字真的变了才进撤销栈；清空提交（=删除标签）同样可撤销。
    if (accept && newLabel != oldLabel && MindMapNode::s_undoStack) {
        MindMapNode::s_undoStack->push(
            new EditRelationshipLabelCommand(editing, oldLabel, newLabel));
    }
}

void MindMapView::paintEvent(QPaintEvent* event) {
    FrameLog& frameLogRef = frameLog();
    const qint64 frameStartNs = frameLogRef.active ? frameLogRef.clock.nsecsElapsed() : 0;
    PerformanceMetrics::ScopedTimer timer(PerformanceMetrics::Stage::ViewPaint);
    QGraphicsView::paintEvent(event);
    if (frameLogRef.active) {
        frameLogRef.addFrame(frameStartNs);
    }
}

void MindMapView::drawBackground(QPainter* painter, const QRectF& rect) {
    if (!m_canvasBackground.isImage()) {
        QGraphicsView::drawBackground(painter, rect);
        return;
    }

    // 先用主题底色铺满视口（原图边角不足时的漏边颜色），再在视口坐标画背景图。
    painter->save();
    painter->resetTransform();
    painter->fillRect(viewport()->rect(), backgroundBrush().color());

    rebuildBackgroundCache();
    if (!m_backgroundCache.isNull()) {
        painter->drawPixmap(0, 0, m_backgroundCache);
    }
    painter->restore();
}

void MindMapView::setCanvasBackground(const CanvasBackground& background) {
    const bool same = m_canvasBackground.type == background.type
        && m_canvasBackground.imageData == background.imageData
        && m_canvasBackground.crop == background.crop
        && m_canvasBackground.imageName == background.imageName
        && m_canvasBackground.imageFormat == background.imageFormat;
    if (same) return;
    m_canvasBackground = background;
    // 图片背景固定在视口上：滚动时不能复用平移过的视口内容，改为整视口重绘。
    if (background.isImage()) {
        if (!m_backgroundForcesFullViewport) {
            m_backgroundForcesFullViewport = true;
            setViewportUpdateMode(QGraphicsView::FullViewportUpdate);
        }
    } else if (m_backgroundForcesFullViewport) {
        m_backgroundForcesFullViewport = false;
        setViewportUpdateMode(m_defaultViewportUpdateMode);
    }
    invalidateBackgroundCache();
    viewport()->update();
}

void MindMapView::invalidateBackgroundCache() {
    m_backgroundCache = QPixmap();
    m_backgroundCacheViewport = QSize();
    m_backgroundCacheDpr = 0.0;
}

// 生成一张正好铺满当前视口物理像素的缓存图：
// 裁剪框内容按「完整显示」缩放并保持居中，不够的部分从原图向外扩展，
// 原图边角用尽时保持透明（绘制时先铺主题底色）。
void MindMapView::rebuildBackgroundCache() {
    const qreal dpr = devicePixelRatioF();
    const QSize viewportSize = viewport()->size();
    if (viewportSize.isEmpty()) return;
    if (!m_backgroundCache.isNull() && m_backgroundCacheViewport == viewportSize
        && qFuzzyCompare(m_backgroundCacheDpr, dpr)) {
        return;
    }

    QImage source;
    source.loadFromData(m_canvasBackground.imageData);
    if (source.isNull()) {
        m_backgroundCache = QPixmap();
        return;
    }
    // 视口物理像素尺寸（缓存图按物理像素生成，绘制时用 dpr 缩放回逻辑坐标）。
    const QSize physical(qMax(1, qRound(viewportSize.width() * dpr)),
                         qMax(1, qRound(viewportSize.height() * dpr)));
    QRectF crop = m_canvasBackground.crop;
    if (crop.width() <= 0 || crop.height() <= 0) crop = QRectF(0, 0, 1, 1);
    const QRectF cropPixels(crop.x() * source.width(), crop.y() * source.height(),
                            crop.width() * source.width(), crop.height() * source.height());

    // s：裁剪区域完整放进视口所需的最大缩放（宽高至少一边刚好贴满）。
    const qreal s = qMin(physical.width() / cropPixels.width(),
                         physical.height() / cropPixels.height());
    const QSizeF cropScaled(cropPixels.width() * s, cropPixels.height() * s);
    // 裁剪框内容居中放在视口里；整张图以这个锚点向外扩展，超出视口的部分自然裁掉。
    const QPointF cropTopLeft((physical.width() - cropScaled.width()) / 2.0,
                              (physical.height() - cropScaled.height()) / 2.0);
    const QPointF imageTopLeft(cropTopLeft.x() - cropPixels.left() * s,
                               cropTopLeft.y() - cropPixels.top() * s);
    const QSizeF imageScaled(source.width() * s, source.height() * s);

    QImage canvas(physical, QImage::Format_ARGB32_Premultiplied);
    canvas.fill(Qt::transparent);
    canvas.setDevicePixelRatio(dpr);
    {
        QPainter painter(&canvas);
        painter.setRenderHint(QPainter::SmoothPixmapTransform);
        // 目标矩形用逻辑坐标（缓存图已设 dpr）：先除以 dpr 换算回逻辑像素。
        const QRectF target(imageTopLeft.x() / dpr, imageTopLeft.y() / dpr,
                            imageScaled.width() / dpr, imageScaled.height() / dpr);
        painter.drawImage(target, source, QRectF(QPointF(0, 0), QSizeF(source.size())));
    }
    m_backgroundCache = QPixmap::fromImage(canvas);
    m_backgroundCache.setDevicePixelRatio(dpr);
    m_backgroundCacheViewport = viewportSize;
    m_backgroundCacheDpr = dpr;
}

void MindMapView::clearNodeSelection(MindMapNode* exceptNode) {
    if (!scene()) return;
    for (auto* item : scene()->items()) {
        if (auto* node = dynamic_cast<MindMapNode*>(item)) {
            if (node != exceptNode) {
                node->setNodeSelected(false);
                if (node->selectedBlock()) {
                    node->clearBlockSelectionAndUpdate();
                }
            }
        }
    }
}

void MindMapView::notifyGuideEditingExitedByKey() {
    emit guideEditingExitedByKey();
}

void MindMapView::updateRubberBandSelection(const QRectF& selectionRect) {
    if (!scene()) return;
    for (auto* item : scene()->items()) {
        if (auto* node = dynamic_cast<MindMapNode*>(item)) {
            const QRectF nodeRect = node->mapRectToScene(node->rect());
            node->setNodeSelected(selectionRect.intersects(nodeRect));
            if (node->selectedBlock()) {
                node->clearBlockSelectionAndUpdate();
            }
        }
    }
}

bool MindMapView::hasSelectedAncestor(MindMapNode* node, const QVector<MindMapNode*>& nodes) const {
    if (!node) return false;
    MindMapNode* parent = node->parentNode();
    while (parent) {
        if (nodes.contains(parent)) return true;
        parent = parent->parentNode();
    }
    return false;
}

QVector<MindMapNode*> MindMapView::selectedRootNodes() const {
    QVector<MindMapNode*> nodes = selectedNodes();
    QVector<MindMapNode*> roots;
    for (MindMapNode* node : nodes) {
        if (node && !hasSelectedAncestor(node, nodes)) {
            roots.append(node);
        }
    }
    return roots;
}

MindMapNode* MindMapView::firstSelectedNode() const {
    QVector<MindMapNode*> nodes = selectedNodes();
    return nodes.isEmpty() ? nullptr : nodes.first();
}

// ===== 概要节点 =====

// 概要的覆盖区间以兄弟下标表达，所以「父节点必须同一个」是硬性前提：
// 父节点不同就没有可以承载区间的兄弟列表。
bool MindMapView::canCreateSummary() const {
    const QVector<MindMapNode*> roots = selectedRootNodes();
    if (roots.isEmpty()) return false;

    MindMapNode* parent = nullptr;
    for (MindMapNode* node : roots) {
        if (!node) return false;
        // 概要节点自己不能再被概要；它也不在父节点的 childNodes 里，取不到下标。
        if (node->isSummary()) return false;
        MindMapNode* nodeParent = node->parentNode();
        if (!nodeParent) return false;
        if (!parent) parent = nodeParent;
        else if (parent != nodeParent) return false;
    }
    if (!parent) return false;

    const QVector<MindMapNode*> siblings = parent->childNodes();
    int first = -1;
    int last = -1;
    for (MindMapNode* node : roots) {
        const int index = siblings.indexOf(node);
        if (index < 0) return false;
        if (first < 0 || index < first) first = index;
        if (last < 0 || index > last) last = index;
    }
    if (first < 0 || last < 0) return false;

    // 与同父节点上已有概要完全相同的区间不允许重复创建。
    for (MindMapNode* summary : parent->summaryNodes()) {
        if (!summary) continue;
        if (summary->coverFirstIndex() == first && summary->coverLastIndex() == last) {
            return false;
        }
    }
    return true;
}

// 返回新建的概要节点；不满足条件时返回 nullptr 且不改动任何状态。
MindMapNode* MindMapView::createSummaryFromSelection() {
    if (!canCreateSummary() || !scene()) return nullptr;

    const QVector<MindMapNode*> roots = selectedRootNodes();
    MindMapNode* parent = roots.first()->parentNode();
    const QVector<MindMapNode*> siblings = parent->childNodes();
    int first = -1;
    int last = -1;
    for (MindMapNode* node : roots) {
        const int index = siblings.indexOf(node);
        if (index < 0) return nullptr;
        if (first < 0 || index < first) first = index;
        if (last < 0 || index > last) last = index;
    }
    if (first < 0 || last < 0) return nullptr;

    if (MindMapNode::s_undoStack) {
        auto* command = new AddSummaryCommand(parent, first, last, scene());
        MindMapNode* created = command->summaryNode();
        MindMapNode::s_undoStack->push(command);
        return created;
    }

    auto* summary = new MindMapNode(QString(), nullptr);
    parent->addSummary(summary, first, last);
    if (!summary->scene()) scene()->addItem(summary);
    for (MindMapNode* child : summary->childNodes()) {
        if (!child->scene()) scene()->addItem(child);
    }
    clearNodeSelection();
    summary->setNodeSelected(true);
    relayout(parent->getRoot());
    scene()->update();
    ensureNodeVisible(summary);
    return summary;
}

// 把鼠标处的场景 y 落到「离它最近的兄弟节点」的下标上。
int MindMapView::summaryBoundaryIndexAt(MindMapNode* parent, qreal sceneY) const {
    if (!parent) return -1;
    const QVector<MindMapNode*> siblings = parent->childNodes();
    if (siblings.isEmpty()) return -1;

    int best = -1;
    qreal bestDistance = 0;
    for (int i = 0; i < siblings.size(); ++i) {
        const QRectF rect = siblings.at(i)->mapRectToScene(siblings.at(i)->rect());
        qreal distance = 0;
        if (sceneY < rect.top()) distance = rect.top() - sceneY;
        else if (sceneY > rect.bottom()) distance = sceneY - rect.bottom();
        if (best < 0 || distance < bestDistance) {
            best = i;
            bestDistance = distance;
            if (distance <= 0) break;
        }
    }
    return best;
}

// 拖动过程中只改两端端点并就地重算这一条概要，不触发整棵树重新布局，
// 这样高频 mouseMove 也不会掉帧；松手时才 push 命令做一次正式重排。
void MindMapView::updateSummaryBoundaryDrag(const QPointF& scenePos) {
    if (!m_summaryBoundaryNode) return;
    // 拖动过程中用户可能按 Ctrl+Z / 删除节点，概要节点可能已经不在了；
    // 先确认它还挂在当前场景里，再继续用它算下标。
    if (!scene() || m_summaryBoundaryNode->scene() != scene()) {
        cancelSummaryBoundaryDrag();
        return;
    }
    MindMapNode* parent = m_summaryBoundaryNode->parentNode();
    if (!parent) {
        cancelSummaryBoundaryDrag();
        return;
    }

    const int index = summaryBoundaryIndexAt(parent, scenePos.y());
    if (index < 0) return;

    int first = m_summaryBoundaryNode->coverFirstIndex();
    int last = m_summaryBoundaryNode->coverLastIndex();
    if (m_summaryBoundaryEdge == 1) first = index;
    else if (m_summaryBoundaryEdge == 2) last = index;
    else return;

    // 上下边界不能交叉：框内至少要留一个节点。
    if (first > last) {
        if (m_summaryBoundaryEdge == 1) first = last;
        else last = first;
    }
    if (first == m_summaryBoundaryNode->coverFirstIndex() &&
        last == m_summaryBoundaryNode->coverLastIndex()) {
        return;
    }

    const QVector<MindMapNode*> siblings = parent->childNodes();
    if (first < 0 || last >= siblings.size()) return;
    m_summaryBoundaryNode->setCoverRange(siblings.at(first), siblings.at(last), first, last);
    parent->updateAllSummaryGeometry();
    if (scene()) scene()->update();
}

void MindMapView::cancelSummaryBoundaryDrag() {
    m_summaryBoundaryNode = nullptr;
    m_summaryBoundaryEdge = 0;
    m_summaryBoundaryStartFirst = -1;
    m_summaryBoundaryStartLast = -1;
}

// 鼠标停在作用框上下边界上时把作用框显示成虚线，提示这里可以拖。
// 只看鼠标附近很小的一片区域，并且只有概要节点已选中或已悬停时才画。
void MindMapView::updateSummaryCoverHover(const QPoint& viewportPos) {
    MindMapSummaryItem* hovered = nullptr;
    if (scene()) {
        const QPointF scenePos = mapToScene(viewportPos);
        const qreal reach = 8.0;
        const QRectF probe(scenePos.x() - reach, scenePos.y() - reach,
                           reach * 2.0, reach * 2.0);
        for (auto* item : scene()->items(probe, Qt::IntersectsItemBoundingRect)) {
            auto* summaryItem = dynamic_cast<MindMapSummaryItem*>(item);
            if (!summaryItem) continue;
            MindMapNode* summaryNode = summaryItem->summaryNode();
            if (!summaryNode) continue;
            if (!summaryNode->scene()) continue;
            if (summaryItem->hitTestBoundary(scenePos) == 0) continue;
            if (!summaryNode->isNodeSelected() && !summaryNode->isHovered()) continue;
            hovered = summaryItem;
            break;
        }
    }
    // m_hoveredCoverItem 可能是上一轮遗留的裸指针：场景被整体 clear()（清空文档、
    // 插件替换文档）或概要节点被删除时，作用框图元已经销毁了。
    // 解引用前先用存活登记确认，避免在这里 setCoverHovered 写已释放内存。
    if (m_hoveredCoverItem && !MindMapSummaryItem::isLive(m_hoveredCoverItem)) {
        m_hoveredCoverItem = nullptr;
    }
    const bool changed = (hovered != m_hoveredCoverItem);
    if (changed) {
        if (m_hoveredCoverItem) m_hoveredCoverItem->setCoverHovered(false);
        m_hoveredCoverItem = hovered;
        if (m_hoveredCoverItem) m_hoveredCoverItem->setCoverHovered(true);
    }
    // 光标每次移动都按当前状态重设：上面那条「节点宽度边缘」分支每帧都可能
    // 先把光标写成 Arrow，只判断变化会让这里的光标再也恢复不回来。
    if (m_hoveredCoverItem) {
        viewport()->setCursor(Qt::SizeVerCursor);
    } else if (changed && !m_dragging) {
        viewport()->setCursor(Qt::ArrowCursor);
    }
}

// 多选剪贴板里顶层节点的排列顺序必须来自节点树本身，而不是 scene()->items() 的 Z 序。
// 后者从上层到下层返回，会把 A/B/C/D 变成 D/C/B/A；粘贴按剪贴板数组顺序逐个挂到
// 目标父节点上，于是新父节点的直接子节点就倒序了。节点内部子树由 serialize 按
// childNodes() 递归保存，本身不受影响，因此这里只排序顶层列表。
static void collectSelectedRootsInTreeOrder(MindMapNode* node,
                                            const QSet<MindMapNode*>& selected,
                                            QSet<MindMapNode*>& visited,
                                            QVector<MindMapNode*>& ordered) {
    if (!node || visited.contains(node)) return;
    visited.insert(node);
    if (selected.contains(node)) ordered.append(node);
    const QVector<MindMapNode*> children = node->childNodes();
    for (MindMapNode* child : children) {
        collectSelectedRootsInTreeOrder(child, selected, visited, ordered);
    }
    const QVector<MindMapNode*> summaries = node->summaryNodes();
    for (MindMapNode* summary : summaries) {
        collectSelectedRootsInTreeOrder(summary, selected, visited, ordered);
    }
}

void MindMapView::copySelectedNodesToClipboard() {
    const QVector<MindMapNode*> selected = selectedRootNodes();
    if (selected.isEmpty()) return;

    QSet<MindMapNode*> selectedSet;
    for (MindMapNode* node : selected) {
        if (node && !node->isEditing()) selectedSet.insert(node);
    }
    if (selectedSet.isEmpty()) return;

    // 从选中节点的根开始做先序 DFS，得到与原树一致的顶层顺序；跨父节点的多选也
    // 按其在整个导图中的位置排列，而不是按 Z 序。
    QVector<MindMapNode*> ordered;
    QSet<MindMapNode*> visited;
    for (MindMapNode* node : selected) {
        if (node) collectSelectedRootsInTreeOrder(node->getRoot(), selectedSet, visited, ordered);
    }
    // 理论上上面的遍历已覆盖所有选中节点；兜底防止极端结构下漏项。
    for (MindMapNode* node : selected) {
        if (selectedSet.contains(node) && !ordered.contains(node)) ordered.append(node);
    }

    QJsonArray payload;
    int index = 1;
    for (MindMapNode* node : ordered) {
        payload.append(MindMapIO::serialize(node, QStringLiteral("clipboard_%1").arg(index++)));
    }
    if (payload.isEmpty()) return;

    // 节点剪贴板以系统剪贴板为唯一事实来源。先前只存在进程内静态变量里，
    // 系统剪贴板有图片时会被图片分支抢先；写入自定义 MIME 后，粘贴优先识别它。
    auto* mime = new QMimeData();
    mime->setData(kLeapNodesMimeType, QJsonDocument(payload).toJson(QJsonDocument::Compact));
    QApplication::clipboard()->setMimeData(mime);
}

bool MindMapView::copySelectionForClipboard() {
    if (!scene() || MindMapNode::findEditingNode(scene())) return false;
    if (selectedNodeCount() <= 0) return false;

    // 单选与多选统一写入系统剪贴板的同一个自定义格式；节点右键菜单和 Ctrl+C 共用。
    copySelectedNodesToClipboard();
    const QMimeData* mime = QApplication::clipboard()->mimeData();
    return mime && mime->hasFormat(kLeapNodesMimeType);
}

bool MindMapView::cutSelectionForClipboard() {
    if (!scene() || MindMapNode::findEditingNode(scene())) return false;
    if (selectedNodeCount() <= 0) return false;

    if (selectedNodeCount() > 1) {
        copySelectedNodesToClipboard();
        deleteSelectedNodes();
        return true;
    }
    for (auto* item : scene()->items()) {
        if (auto* node = dynamic_cast<MindMapNode*>(item)) {
            if (!node->isNodeSelected() || node->isEditing()) continue;
            copySelectedNodesToClipboard();
            if (!node->parentNode()) return false;
            if (MindMapNode::s_undoStack) {
                MindMapNode::s_undoStack->push(new RemoveNodeCommand(node, scene()));
            } else {
                deleteSelectedNodes();
            }
            return true;
        }
    }
    return false;
}

void MindMapView::pasteMultiClipboardTo(MindMapNode* targetNode) {
    const QJsonArray payload = readNodeClipboard();
    if (!targetNode || payload.isEmpty() || !scene()) return;

    const bool multi = payload.size() > 1;
    if (multi && MindMapNode::s_undoStack) {
        MindMapNode::s_undoStack->beginMacro(QStringLiteral("粘贴多个节点"));
    }

    QVector<MindMapNode*> pastedNodes;
    for (const QJsonValue& value : payload) {
        if (!value.isObject()) continue;
        MindMapNode* cloned = MindMapIO::deserialize(value.toObject(), nullptr);
        if (!cloned) continue;
        pastedNodes.append(cloned);
        if (MindMapNode::s_undoStack) {
            MindMapNode::s_undoStack->push(new PasteSubtreeCommand(targetNode, cloned, scene()));
        } else {
            targetNode->addChild(cloned);
            if (!cloned->scene()) scene()->addItem(cloned);
            for (auto* child : cloned->childNodes()) {
                if (!child->scene()) scene()->addItem(child);
            }
        }
    }

    if (multi && MindMapNode::s_undoStack) {
        MindMapNode::s_undoStack->endMacro();
    } else if (!MindMapNode::s_undoStack) {
        MindMapNode* root = targetNode->getRoot();
        relayout(root);
        scene()->update();
    }

    if (multi && !pastedNodes.isEmpty()) {
        clearNodeSelection();
        for (MindMapNode* node : pastedNodes) {
            node->setNodeSelected(true);
        }
        ensureSceneRectContains();
        ensureNodeVisible(pastedNodes.first());
    }
}

void MindMapView::deleteSelectedNodes() {
    if (!scene()) return;

    QVector<MindMapNode*> nodes = selectedNodes();
    QVector<MindMapNode*> removableNodes;
    for (MindMapNode* node : nodes) {
        if (node && node->parentNode() && !hasSelectedAncestor(node, nodes)) {
            removableNodes.append(node);
        }
    }
    if (removableNodes.isEmpty()) return;

    if (MindMapNode::s_undoStack) {
        MindMapNode::s_undoStack->beginMacro(QStringLiteral("删除多个节点"));
        for (MindMapNode* node : removableNodes) {
            MindMapNode::s_undoStack->push(new RemoveNodeCommand(node, scene()));
        }
        MindMapNode::s_undoStack->endMacro();
    } else {
        for (MindMapNode* node : removableNodes) {
            MindMapNode* parent = node->parentNode();
            if (!parent) continue;
            if (node->isSummary()) {
                // 概要节点不在 parent->m_children 里，removeChild 对它是无效操作
                // （会把 m_summaries 里的条目留下、作用框图元也留在场景里），
                // 必须走 removeSummary + detachSummaryItem。
                parent->removeSummary(node);
                node->detachSummaryItem();
            } else {
                parent->removeChild(node);
            }
            if (node->scene()) scene()->removeItem(node);
            node->setNodeSelected(false);
            MindMapNode* root = parent->getRoot();
            relayout(root);
        }
        scene()->update();
    }
}

void MindMapView::updateMiniMapGeometry() {
    if (!m_miniMap) return;

    const int margin = 18;
    const QSize size = m_miniMap->size();
    const QRect viewportRect = viewport()->geometry();
    const int x = viewportRect.right() - size.width() - margin;
    const int y = viewportRect.bottom() - size.height() - margin;
    m_miniMap->move(qMax(margin, x), qMax(margin, y));
}

void MindMapView::showMiniMapForViewportChange() {
    updateMiniMapGeometry();
    if (m_miniMap) {
        m_miniMap->showForMovement();
    }
}

void MindMapView::scheduleMiniMapForViewportChange() {
    if (m_miniMapUpdatePending) return;
    m_miniMapUpdatePending = true;
    QTimer::singleShot(0, this, [this]() {
        m_miniMapUpdatePending = false;
        showMiniMapForViewportChange();
    });
}

void MindMapView::panToSceneCenter(const QPointF& sceneCenter, bool animated) {
    if (!scene() || !viewport()) return;

    // transform().m11() 是该缩放下"场景单位 -> 视图像素"的比例。
    // 这里是等比缩放（没有旋转），所以水平和垂直共用一个系数。
    const QPointF currentCenter = mapToScene(viewport()->rect().center());
    const qreal scaleFactor = transform().m11();
    if (!(scaleFactor > 0.0)) return;

    const QPointF delta = (sceneCenter - currentCenter) * scaleFactor;
    const int targetHorizontal = horizontalScrollBar()->value() + qRound(delta.x());
    const int targetVertical = verticalScrollBar()->value() + qRound(delta.y());

    if (animated) {
        // 边界钳制与时长（smoothViewportDurationMs）都在 animateViewportTo 里，
        // 这里不重复实现，避免两处限制不一致。
        animateViewportTo(targetHorizontal, targetVertical);
        return;
    }

    horizontalScrollBar()->setValue(
        qBound(horizontalScrollBar()->minimum(), targetHorizontal, horizontalScrollBar()->maximum()));
    verticalScrollBar()->setValue(
        qBound(verticalScrollBar()->minimum(), targetVertical, verticalScrollBar()->maximum()));
}

int MindMapView::miniMapSizePercent() const {
    return m_miniMap ? m_miniMap->sizePercent() : 100;
}

void MindMapView::setMiniMapSizePercent(int percent) {
    if (!m_miniMap) return;
    if (m_miniMap->sizePercent() == qBound(MindMapMiniMap::kMinSizePercent, percent,
                                           MindMapMiniMap::kMaxSizePercent)) {
        return;
    }
    m_miniMap->setSizePercent(percent);
    updateMiniMapGeometry();
    m_miniMap->raise();
}

int MindMapView::zoomPercent() const {
    return qRound(transform().m11() * 100.0);
}

void MindMapView::setZoomPercent(int percent) {
    const int clamped = qBound(kMinZoomPercent, percent, kMaxZoomPercent);
    const qreal target = clamped / 100.0;
    const qreal current = transform().m11();
    if (target <= 0.0 || qFuzzyCompare(current, target)) return;

    // 锚点用 AnchorViewCenter：缩放前后「视口中心对应的场景点」不变，
    // 不会把用户正在看的内容甩出屏幕。
    const QGraphicsView::ViewportAnchor previousAnchor = resizeAnchor();
    setResizeAnchor(QGraphicsView::AnchorViewCenter);
    stopViewportAnimation();
    const qreal factor = target / current;
    scale(factor, factor);
    setResizeAnchor(previousAnchor);
    showMiniMapForViewportChange();
    emit zoomChanged();
}

void MindMapView::fitToWindow() {
    if (!scene()) return;
    const QRectF bounds = scene()->itemsBoundingRect();
    if (bounds.isEmpty()) return;

    stopViewportAnimation();
    fitInView(bounds, Qt::KeepAspectRatio);
    // fitInView 可能把比例算到超出上下限，夹回来保持与滚轮缩放一致。
    const qreal current = transform().m11();
    if (current > 0.0) {
        const int percent = qRound(current * 100.0);
        if (percent < kMinZoomPercent || percent > kMaxZoomPercent) {
            const int clamped = qBound(kMinZoomPercent, percent, kMaxZoomPercent);
            scale(clamped / 100.0 / current, clamped / 100.0 / current);
        }
    }
    showMiniMapForViewportChange();
    emit zoomChanged();
}

void MindMapView::reloadMiniMapSettings() {
    if (!m_miniMap) return;

    // 尺寸也得在这里恢复：小地图随 leap 启动重建，尺寸是持久化的。
    m_miniMap->setSizePercent(
        QSettings().value(QStringLiteral("minimapSizePercent"), 100).toInt());
    updateMiniMapGeometry();

    const QString mode = QSettings()
        .value(QStringLiteral("minimapMode"), QStringLiteral("onMove"))
        .toString();
    MindMapMiniMap::DisplayMode displayMode = MindMapMiniMap::DisplayMode::OnMovement;
    if (mode == QLatin1String("always")) {
        displayMode = MindMapMiniMap::DisplayMode::Always;
    } else if (mode == QLatin1String("off")) {
        displayMode = MindMapMiniMap::DisplayMode::Off;
    }

    m_miniMap->setDisplayMode(displayMode);
    // 专注模式抑制期间，配置重载也不能把刚隐藏的小地图重新叫出来。
    if (m_miniMapSuppressed) {
        m_miniMap->setDisplayMode(MindMapMiniMap::DisplayMode::Off);
    }
    if (displayMode == MindMapMiniMap::DisplayMode::Always) {
        updateMiniMapGeometry();
        m_miniMap->raise();
    }
}

void MindMapView::setMiniMapSuppressed(bool suppressed) {
    if (m_miniMapSuppressed == suppressed) return;
    m_miniMapSuppressed = suppressed;
    if (!m_miniMap) return;

    if (suppressed) {
        // DisplayMode::Off 会隐藏并停止后续按移动显现；同时复位缓存的
        // “配置模式”，解除抑制时才能按 QSettings 重新应用而不是沿用 Off。
        m_miniMap->setDisplayMode(MindMapMiniMap::DisplayMode::Off);
    } else {
        // 恢复时按保存的 minimapMode 重新应用，而不是猜测原模式。
        reloadMiniMapSettings();
    }
}

bool MindMapView::hasLocalEscapeHandler() const {
    if (m_linkMode || m_endpointDragRelationship) return true;
    if (m_selectedRelationship && MindMapRelationshipItem::isLive(m_selectedRelationship)) return true;
    return findLabelEditingRelationship() != nullptr;
}

void MindMapView::updateDropIndicator() {
    if (m_dropIndicator) {
        if (m_dropIndicator->scene()) m_dropIndicator->scene()->removeItem(m_dropIndicator);
        delete m_dropIndicator;
        m_dropIndicator = nullptr;
    }

    if (!m_dropTargetNode) return;

    QRectF targetRect = m_dropTargetNode->mapRectToScene(m_dropTargetNode->rect());
    qreal cx = targetRect.right();
    qreal cy = targetRect.top() + targetRect.height() / 2;

    qreal insertY = cy;
    auto children = m_dropTargetNode->childNodes();

    if (m_dropInsertIndex >= 0 && m_dropInsertIndex <= children.size()) {
        if (m_dropInsertIndex == 0) {
            if (!children.isEmpty()) {
                QRectF firstRect = children[0]->mapRectToScene(children[0]->rect());
                insertY = firstRect.top() - 20;
            } else {
                insertY = targetRect.bottom() + 20;
            }
        } else if (m_dropInsertIndex >= children.size()) {
            QRectF lastRect = children.last()->mapRectToScene(children.last()->rect());
            insertY = lastRect.bottom() + 20;
        } else {
            QRectF aboveRect = children[m_dropInsertIndex - 1]->mapRectToScene(children[m_dropInsertIndex - 1]->rect());
            QRectF belowRect = children[m_dropInsertIndex]->mapRectToScene(children[m_dropInsertIndex]->rect());
            insertY = (aboveRect.bottom() + belowRect.top()) / 2;
        }
    }

    QPainterPath path;
    qreal midX = cx + 40;
    path.moveTo(cx, cy);
    path.lineTo(midX, cy);
    path.lineTo(midX, insertY);
    path.lineTo(midX + 15, insertY);

    QGraphicsPathItem* pathItem = new QGraphicsPathItem(path);
    QPen pathPen(QColor(0, 120, 255));
    pathPen.setWidth(2);
    pathPen.setStyle(Qt::DashLine);
    pathItem->setPen(pathPen);
    pathItem->setZValue(1000);

    QGraphicsRectItem* boxItem = new QGraphicsRectItem(midX + 15, insertY - 15, 60, 30);
    QPen boxPen(QColor(0, 120, 255));
    boxPen.setWidth(2);
    boxPen.setStyle(Qt::DashLine);
    boxItem->setPen(boxPen);
    boxItem->setBrush(QBrush(QColor(0, 120, 255, 30)));
    boxItem->setZValue(1000);

    m_dropIndicator = new QGraphicsItemGroup();
    static_cast<QGraphicsItemGroup*>(m_dropIndicator)->addToGroup(pathItem);
    static_cast<QGraphicsItemGroup*>(m_dropIndicator)->addToGroup(boxItem);
    m_dropIndicator->setZValue(1000);
    scene()->addItem(m_dropIndicator);
}

static QRectF getSubtreeBoundingRect(MindMapNode* node) {
    if (!node) return QRectF();
    QRectF rect = node->mapRectToScene(node->rect());
    if (node->isExpanded()) {
        for (auto* child : node->childNodes()) {
            QRectF childRect = getSubtreeBoundingRect(child);
            rect = rect.united(childRect);
        }
    }
    return rect;
}

void MindMapView::ensureSceneRectContains() {
    if (!scene()) return;

    QRectF currentRect = scene()->sceneRect();
    QRectF itemsBoundingRect;
    bool hasItems = false;

    for (auto* item : scene()->items()) {
        if (auto* node = dynamic_cast<MindMapNode*>(item)) {
            QRectF nodeRect = node->mapRectToScene(node->boundingRect());
            if (!hasItems) {
                itemsBoundingRect = nodeRect;
                hasItems = true;
            } else {
                itemsBoundingRect = itemsBoundingRect.united(nodeRect);
            }
        }
    }

    if (!hasItems) return;

    const QRectF newRect = MindMapSceneRect::expandedToContain(
        currentRect, itemsBoundingRect);
    if (newRect == currentRect) return;

    QPointF oldCenter = mapToScene(viewport()->rect().center());
    scene()->setSceneRect(newRect);
    centerOn(oldCenter);
}

void MindMapView::relayoutKeepingViewport(MindMapNode* root) {
    if (!root || !scene() || !viewport()) return;

    // 正在跑的视野动画会覆盖下面的滚动条写入，先停下。
    stopViewportAnimation();

    // 用一个稳定的场景锚点记录「重排前它画在屏幕上的哪个位置」。
    // 用根节点而不是视口中心，因为重排会改变整棵树的绝对坐标，
    // 只有跟着某个具体 item 走，才能在重排后把它挪回原位。
    const QPointF anchorViewBefore = mapFromScene(root->mapToScene(root->rect().center()));

    // layoutTree() 的 y 参数语义是「子树顶部」，规范原点是 (0, 0)；
    // 传入节点自身的 pos 会让根节点每次向下累积偏移。
    root->clearEdges();
    root->layoutTree(0, 0);
    root->adjustLayout();
    // 目录坐标定稿后再定位概要节点，最后画连线。
    root->updateAllSummaryGeometry();
    root->updateAllEdges();

    // 场景矩形可能因此变大（只扩不缩），这步会重设 sceneRect 并尽量保持视野中心。
    ensureSceneRectContains();

    // 重排/sceneRect 变化都可能让内容整体位移，用滚动条把它挪回原位。
    const QPointF anchorViewAfter = mapFromScene(root->mapToScene(root->rect().center()));
    const QPoint delta = (anchorViewAfter - anchorViewBefore).toPoint();
    if (delta.isNull()) return;

    // scrollbar 的 setValue 自带边界钳制，避免自己算 min/max 出现不一致。
    horizontalScrollBar()->setValue(horizontalScrollBar()->value() + delta.x());
    verticalScrollBar()->setValue(verticalScrollBar()->value() + delta.y());
}

void MindMapView::ensureNodeVisible(MindMapNode* node, qreal margin) {
    if (!node || !scene()) return;
    QRectF nodeRect = node->mapRectToScene(node->boundingRect());
    QRectF viewRect = mapToScene(viewport()->rect()).boundingRect();

    bool needScroll = false;

    if (nodeRect.left() < viewRect.left() + margin) {
        needScroll = true;
    } else if (nodeRect.right() > viewRect.right() - margin) {
        needScroll = true;
    }

    if (nodeRect.top() < viewRect.top() + margin) {
        needScroll = true;
    } else if (nodeRect.bottom() > viewRect.bottom() - margin) {
        needScroll = true;
    }

    if (needScroll) {
        ensureVisible(node, margin, margin);
    }
}

void MindMapView::ensureNodeInEditSafeZone(MindMapNode* node, qreal horizontalMargin,
                                           qreal verticalMargin) {
    if (!node || !scene() || !viewport()) return;

    const QRect viewportRect = viewport()->rect();
    if (viewportRect.isEmpty()) return;

    // 安全区按视图像素定义，避免缩放后编辑体验随场景坐标改变。
    const QRectF safeViewport = viewportRect.adjusted(
        qRound(horizontalMargin), qRound(verticalMargin),
        -qRound(horizontalMargin), -qRound(verticalMargin));
    if (safeViewport.width() <= 0 || safeViewport.height() <= 0) {
        const QRectF nodeViewport = mapFromScene(
            node->mapRectToScene(node->boundingRect())).boundingRect();
        const qreal margin = 20.0;
        int targetX = horizontalScrollBar()->value();
        int targetY = verticalScrollBar()->value();
        if (nodeViewport.left() < margin) targetX += qRound(nodeViewport.left() - margin);
        else if (nodeViewport.right() > viewportRect.width() - margin)
            targetX += qRound(nodeViewport.right() - (viewportRect.width() - margin));
        if (nodeViewport.top() < margin) targetY += qRound(nodeViewport.top() - margin);
        else if (nodeViewport.bottom() > viewportRect.height() - margin)
            targetY += qRound(nodeViewport.bottom() - (viewportRect.height() - margin));
        animateViewportTo(targetX, targetY);
        return;
    }

    const QRectF nodeViewport = mapFromScene(
        node->mapRectToScene(node->boundingRect())).boundingRect();
    if (safeViewport.contains(nodeViewport)) return;

    const QPointF nodeCenter = node->mapRectToScene(node->boundingRect()).center();
    // 编辑目标略偏右，为左侧父节点和连接线保留空间。
    const qreal offsetPixels = qMin<qreal>(80.0, safeViewport.width() * 0.15);
    const QPoint desiredNodeViewportCenter(
        qRound(safeViewport.center().x() + offsetPixels),
        qRound(safeViewport.center().y()));
    const QPoint nodeCenterViewport = mapFromScene(nodeCenter);
    animateViewportTo(
        horizontalScrollBar()->value() + nodeCenterViewport.x() - desiredNodeViewportCenter.x(),
        verticalScrollBar()->value() + nodeCenterViewport.y() - desiredNodeViewportCenter.y());
}

void MindMapView::animateViewportTo(int horizontalValue, int verticalValue) {
    stopViewportAnimation();
    horizontalValue = qBound(horizontalScrollBar()->minimum(), horizontalValue,
                             horizontalScrollBar()->maximum());
    verticalValue = qBound(verticalScrollBar()->minimum(), verticalValue,
                           verticalScrollBar()->maximum());
    if (horizontalValue == horizontalScrollBar()->value() &&
        verticalValue == verticalScrollBar()->value()) return;

    const int durationMs = qBound(0, QSettings().value(
        QStringLiteral("smoothViewportDurationMs"), 200).toInt(), 500);
    if (durationMs == 0) {
        horizontalScrollBar()->setValue(horizontalValue);
        verticalScrollBar()->setValue(verticalValue);
        return;
    }

    auto* group = new QParallelAnimationGroup(this);
    auto* horizontal = new QPropertyAnimation(horizontalScrollBar(), "value", group);
    horizontal->setStartValue(horizontalScrollBar()->value());
    horizontal->setEndValue(horizontalValue);
    auto* vertical = new QPropertyAnimation(verticalScrollBar(), "value", group);
    vertical->setStartValue(verticalScrollBar()->value());
    vertical->setEndValue(verticalValue);
    for (auto* animation : {horizontal, vertical}) {
        animation->setDuration(durationMs);
        animation->setEasingCurve(QEasingCurve::OutCubic);
    }
    m_viewportAnimation = group;
    connect(group, &QParallelAnimationGroup::finished, this, [this, group] {
        if (m_viewportAnimation == group) m_viewportAnimation = nullptr;
        group->deleteLater();
    });
    group->start();
}

void MindMapView::stopViewportAnimation() {
    if (!m_viewportAnimation) return;
    m_viewportAnimation->stop();
    m_viewportAnimation->deleteLater();
    m_viewportAnimation = nullptr;
}

void MindMapView::updateInsertImageButtonState() {
    if (!m_insertImgBtn) return;

    bool hasSelected = false;
    if (scene()) {
        for (auto* item : scene()->items()) {
            if (auto* node = dynamic_cast<MindMapNode*>(item)) {
                if (node->isNodeSelected() || node->isEditing()) {
                    hasSelected = true;
                    break;
                }
            }
        }
    }
    m_insertImgBtn->setEnabled(hasSelected);
}

void MindMapView::wheelEvent(QWheelEvent* event) {
    frameLog().noteInput();
    stopViewportAnimation();
    if (event->modifiers() & Qt::ControlModifier) {
        qreal factor = event->angleDelta().y() > 0 ? 1.1 : 0.9;
        scale(factor, factor);
        showMiniMapForViewportChange();
        emit zoomChanged();  // 【优化】通知缩放变化
    } else {
        QGraphicsView::wheelEvent(event);
    }
}

// 辅助：重置拖拽状态
void MindMapView::resetDragState() {
    m_dragCandidate = false;
    m_isDraggingNode = false;
    m_isDraggingSelection = false;
    m_isRubberSelecting = false;
    m_clickCandidateNode = nullptr;
    m_draggedNode = nullptr;
    m_dropTargetNode = nullptr;
    m_dropInsertIndex = -1;
    for (MindMapNode* node : m_multiDragNodes) {
        if (node) node->setOpacity(1.0);
    }
    m_multiDragNodes.clear();
    m_multiDragStartPositions.clear();

    if (m_rubberBandItem) {
        if (m_rubberBandItem->scene()) m_rubberBandItem->scene()->removeItem(m_rubberBandItem);
        delete m_rubberBandItem;
        m_rubberBandItem = nullptr;
    }
    if (m_dragProxy) {
        if (m_dragProxy->scene()) m_dragProxy->scene()->removeItem(m_dragProxy);
        delete m_dragProxy;
        m_dragProxy = nullptr;
    }
    if (m_dropIndicator) {
        if (m_dropIndicator->scene()) m_dropIndicator->scene()->removeItem(m_dropIndicator);
        delete m_dropIndicator;
        m_dropIndicator = nullptr;
    }
    viewport()->setCursor(Qt::ArrowCursor);
}

void MindMapView::recordAutoEditClickCandidate(MindMapNode* node, const QPoint& pressViewportPos) {
    if (!node || node->isEditing() || !MindMapInteraction::autoEditOnSelectEnabled()) {
        m_autoEditClickCandidate = nullptr;
        return;
    }
    m_autoEditClickCandidate = node;
    m_autoEditClickStartPos = pressViewportPos;
}

void MindMapView::maybeAutoEditAfterClick(const QPoint& releaseViewportPos) {
    MindMapNode* node = m_autoEditClickCandidate;
    m_autoEditClickCandidate = nullptr;
    if (!node || !MindMapInteraction::autoEditOnSelectEnabled()) return;
    if (!MindMapNode::isLive(node) || !node->scene() || node->isEditing()) return;
    if (!scene() || MindMapNode::findEditingNode(scene())) return;
    if (selectedNodeCount() != 1 || !node->isNodeSelected()) return;
    if (QLineF(m_autoEditClickStartPos, releaseViewportPos).length()
        >= QApplication::startDragDistance()) {
        return;
    }
    node->startEdit();
}

void MindMapView::startEditingNewSelection(MindMapNode* previousNode) {
    if (!MindMapInteraction::autoEditOnSelectEnabled()) return;
    MindMapNode* next = firstSelectedNode();
    if (!next || next == previousNode || !next->isNodeSelected() || next->isEditing()) return;
    next->startEdit();
}

void MindMapView::mousePressEvent(QMouseEvent* event) {
    frameLog().noteInput();
    stopViewportAnimation();
    invalidateHoverQueryCache();
    // 上一次连线模式刚完成时吞掉紧跟而来的双击，这里任何新按下都复位。
    m_linkJustCompleted = false;
    // 任何新的鼠标按下都作废上一次未消费的点击候选项。
    m_autoEditClickCandidate = nullptr;
    // 右键取消端点拖动的标志只对紧跟的那次 contextMenuEvent 有效，
    // 任何新按下都先清掉（防平台跳过菜单事件后标志滞留误吞下一次菜单）。
    m_endpointDragRightCancel = false;
    if (event->button() == Qt::LeftButton &&
        (m_dragCandidate || m_isDraggingNode || m_isResizingNode || m_isRubberSelecting)) {
        resetDragState();
        m_isResizingNode = false;
        m_resizingNode = nullptr;
        m_resizeEdge = 0;
    }
    // 端点拖动中按右键：取消拖动（端点回到拖前位置），不启动平移；
    // 紧跟的 contextMenuEvent 由 m_endpointDragRightCancel 吞掉。
    if (m_endpointDragRelationship && event->button() == Qt::RightButton) {
        cancelEndpointDrag();
        m_endpointDragRightCancel = true;
        event->accept();
        return;
    }
    // 连线模式：左键点节点建线/点空白取消；右键直接取消（不进入平移）。
    if (m_linkMode) {
        if (event->button() == Qt::RightButton) {
            cancelLinkMode();
            event->accept();
            return;
        }
        if (event->button() == Qt::LeftButton) {
            handleLinkModePress(mapToScene(event->pos()));
            event->accept();
            return;
        }
        QGraphicsView::mousePressEvent(event);
        return;
    }
    if (event->button() == Qt::RightButton) {
        m_dragging = true;
        m_lastPos = event->pos();
        m_rightDragStartPos = event->pos();
        m_rightDragReported = false;
        setCursor(Qt::ClosedHandCursor);
        return;
    }

    if (event->button() != Qt::LeftButton) {
        QGraphicsView::mousePressEvent(event);
        return;
    }

    QPointF scenePos = mapToScene(event->pos());

    // 连线标签编辑框：点击落在编辑框上时交给 Qt 路由（光标定位/选择文字）；
    // 点击其他任何地方先提交当前标签编辑，再继续正常交互。
    if (scene()) {
        for (auto* item : scene()->items(scenePos)) {
            if (auto* txt = dynamic_cast<QGraphicsTextItem*>(item)) {
                if (dynamic_cast<MindMapRelationshipItem*>(txt->parentItem())) {
                    resetDragState();
                    QGraphicsView::mousePressEvent(event);
                    return;
                }
            }
        }
        commitAnyRelationshipLabelEdit();
    }

    auto prepareForNodeInteraction = [this](MindMapNode* targetNode) {
        if (!scene()) return;
        // finishEdit() may rebuild text blocks and mutate the scene item list.
        // Snapshot stable node pointers before changing any node state.
        QVector<MindMapNode*> nodes;
        for (auto* item : scene()->items()) {
            if (auto* node = dynamic_cast<MindMapNode*>(item)) nodes.append(node);
        }
        for (auto* node : nodes) {
            if (!node) continue;
            if (node != targetNode && node->isEditing()) {
                node->finishEdit(false);
            }
            if (node != targetNode && node->selectedBlock()) {
                node->clearBlockSelectionAndUpdate();
            }
        }
        if (scene()->mouseGrabberItem()) scene()->mouseGrabberItem()->ungrabMouse();
    };

    // 检查是否点击了图片项或公式项（优先级最高，不启动拖拽）
    for (auto* item : scene()->items(scenePos)) {
        if (dynamic_cast<MindMapImageItem*>(item) || dynamic_cast<FormulaPixmapItem*>(item)) {
            MindMapNode* targetNode = nullptr;
            if (item->parentItem()) {
                if ((targetNode = dynamic_cast<MindMapNode*>(item->parentItem()))) {
                    prepareForNodeInteraction(targetNode);
                    for (auto* other : scene()->items()) {
                        if (auto* otherNode = dynamic_cast<MindMapNode*>(other)) {
                            if (otherNode != targetNode) otherNode->setNodeSelected(false);
                        }
                    }
                    targetNode->setNodeSelected(true);
                }
            }
            // 重置任何待处理的点击状态
            resetDragState();
            QGraphicsItem* currentItem = itemAt(event->pos());
            if (currentItem && (dynamic_cast<MindMapImageItem*>(currentItem) ||
                                dynamic_cast<FormulaPixmapItem*>(currentItem))) {
                QGraphicsView::mousePressEvent(event);
            } else if (targetNode) {
                targetNode->setNodeSelected(true);
                event->accept();
            }
            return;
        }
    }

    // 概要作用框的上下边界：必须在「点空白启动框选」之前拦截，
    // 因为作用框本身不接收鼠标事件，itemAt() 在这里返回的是空。
    for (auto* item : scene()->items(scenePos)) {
        auto* summaryItem = dynamic_cast<MindMapSummaryItem*>(item);
        if (!summaryItem) continue;
        MindMapNode* summaryNode = summaryItem->summaryNode();
        if (!summaryNode || !summaryNode->scene()) continue;
        const int edge = summaryItem->hitTestBoundary(scenePos);
        if (edge == 0) continue;
        // 作用框平时是隐藏的，只有概要节点被选中（实线）或鼠标停在概要节点上
        // （虚线）时才看得到边界，那时才允许拖。
        if (!summaryNode->isNodeSelected() && !summaryNode->isHovered()) continue;
        for (auto* other : scene()->items()) {
            if (auto* otherNode = dynamic_cast<MindMapNode*>(other)) {
                if (otherNode != summaryNode) otherNode->setNodeSelected(false);
            }
        }
        summaryNode->setNodeSelected(true);
        resetDragState();
        m_summaryBoundaryNode = summaryNode;
        m_summaryBoundaryEdge = edge;
        m_summaryBoundaryStartFirst = summaryNode->coverFirstIndex();
        m_summaryBoundaryStartLast = summaryNode->coverLastIndex();
        viewport()->setCursor(Qt::SizeVerCursor);
        event->accept();
        return;
    }

    // 检查是否点击了某个节点的指示器
    for (auto* item : scene()->items(scenePos)) {
        if (auto* node = dynamic_cast<MindMapNode*>(item)) {
            QPointF nodePos = node->mapFromScene(scenePos);
            if (node->hitIndicator(nodePos)) {
                bool willExpand = !node->isExpanded();
                if (MindMapNode::s_undoStack) {
                    MindMapNode::s_undoStack->push(new ToggleExpandCommand(node, willExpand));
                } else {
                    node->setExpanded(willExpand);
                }
                for (auto* other : scene()->items()) {
                    if (auto* otherNode = dynamic_cast<MindMapNode*>(other)) {
                        if (otherNode != node) otherNode->setNodeSelected(false);
                    }
                }
                node->setNodeSelected(true);
                resetDragState();
                event->accept();
                return;
            }
        }
    }

    // 检查编辑节点
    auto* editingNode = MindMapNode::findEditingNode(scene());
    if (editingNode) {
        auto* item = itemAt(event->pos());
        // Keep the viewport stable while finishing the editor.  Finishing an
        // edit can rebuild text items, change the scene rect, or move focus;
        // none of those should scroll the view for a plain selection click.
        // finishEdit() 内部用 relayoutKeepingViewport() 把内容钉在原位，
        // 所以这里不需要再记录/恢复视口中心。
        bool onEditingNode = false;
        auto* p = item;
        while (p) {
            if (p == editingNode) {
                onEditingNode = true;
                break;
            }
            p = p->parentItem();
        }
        if (onEditingNode) {
            // 【修改】点击在编辑节点上，先检测是否点击了边界
            QPointF nodePos = editingNode->mapFromScene(scenePos);
            auto edge = editingNode->hitTestResizeEdge(nodePos);
            if (static_cast<int>(edge) != 0) {
                // 启动节点宽度调整
                m_isResizingNode = true;
                m_resizingNode = editingNode;
                m_resizeEdge = static_cast<int>(edge);
                m_resizeStartPos = nodePos;
                m_resizeStartWidth = editingNode->rect().width();
                // 【新增】记录节点中心在视野中的位置
                QPointF nodeCenterScene = editingNode->mapToScene(editingNode->rect().center());
                m_resizeViewportCenterPos = mapFromScene(nodeCenterScene);
                event->accept();
                return;
            }
            // 点击在编辑节点上但不是边界，取消块选中并让Qt正常路由事件
            editingNode->clearBlockSelectionAndUpdate();
            resetDragState();
            QGraphicsView::mousePressEvent(event);
            return;
        }
        // 点击在编辑节点外部，结束编辑（会自动拆分文本块）
        MindMapNode* targetNode = nullptr;
        // Resolve the target from the scene hit list before finishEdit() can
        // replace text graphics items.  itemAt() alone may return a transient
        // child item whose parent chain is changed during the relayout.
        for (auto* hit : scene()->items(scenePos)) {
            for (QGraphicsItem* current = hit; current; current = current->parentItem()) {
                if ((targetNode = dynamic_cast<MindMapNode*>(current))) break;
            }
            if (targetNode) break;
        }
        editingNode->finishEdit(false);
        // 关键：确保编辑节点及其子item不再grab鼠标
        if (scene()->mouseGrabberItem()) {
            scene()->mouseGrabberItem()->ungrabMouse();
        }
        if (targetNode && targetNode != editingNode) {
            prepareForNodeInteraction(targetNode);
            for (auto* other : scene()->items()) {
                if (auto* otherNode = dynamic_cast<MindMapNode*>(other)) {
                    if (otherNode != targetNode) otherNode->setNodeSelected(false);
                }
            }
            targetNode->setNodeSelected(true);
            // 不再 centerOn(clickViewportCenter)：finishEdit() 现在会用
            // relayoutKeepingViewport() 把内容钉在原位，这里再拿重排前的
            // 场景点去 centerOn 只会把视野二次推走。
            resetDragState();
            recordAutoEditClickCandidate(targetNode, event->pos());
            event->accept();
            return;
        }
    }

    // 【新增】检查是否点击了选中节点的宽度调整边缘
    // 遍历场景中的所有节点，检查鼠标是否在选中节点的边缘
    for (auto* item : scene()->items(scenePos)) {
        // 向上查找父节点
        QGraphicsItem* checkItem = item;
        while (checkItem) {
            if (auto* node = dynamic_cast<MindMapNode*>(checkItem)) {
                if (node->isNodeSelected()) {
                    QPointF nodePos = node->mapFromScene(scenePos);
                    auto edge = node->hitTestResizeEdge(nodePos);
                    if (static_cast<int>(edge) != 0) {
                        // 启动节点宽度调整
                        m_isResizingNode = true;
                        m_resizingNode = node;
                        m_resizeEdge = static_cast<int>(edge);
                        m_resizeStartPos = nodePos;
                        m_resizeStartWidth = node->rect().width();
                        // 【新增】记录节点中心在视野中的位置
                        QPointF nodeCenterScene = node->mapToScene(node->rect().center());
                        m_resizeViewportCenterPos = mapFromScene(nodeCenterScene);
                        event->accept();
                        return;
                    }
                }
                break; // 找到节点后停止向上查找
            }
            checkItem = checkItem->parentItem();
        }
    }

    // 【二期】选中连线的手柄命中：端点手柄（改挂）优先于弯度手柄（弯曲线）。
    // 必须在节点识别之前：端点手柄落在节点矩形边框上，itemAt 会先命中节点。
    if (m_selectedRelationship && MindMapRelationshipItem::isLive(m_selectedRelationship)
        && !m_selectedRelationship->isLabelEditing()) {
        MindMapRelationshipItem* rel = m_selectedRelationship;
        for (int i = 0; i < 2; ++i) {
            if (rel->hitTestEndpointHandle(i, scenePos)) {
                // 开始端点拖动：快照拖前状态（取消/重复对时恢复），
                // 初始方向 = 节点中心 → 当前锚点（首帧鼠标压中心时兜底）。
                const bool fromEnd = (i == 0);
                MindMapNode* origNode = fromEnd ? rel->fromNode() : rel->toNode();
                m_endpointDragRelationship = rel;
                m_endpointDragFromEnd = fromEnd;
                m_endpointDragOrigNode = origNode;
                m_endpointDragOrigPinned = fromEnd ? rel->isFromPinned() : rel->isToPinned();
                m_endpointDragOrigAngle = fromEnd ? rel->fromAngle() : rel->toAngle();
                m_endpointDragStartScenePos = scenePos;
                m_endpointDragMoved = false;
                if (MindMapNode::isLive(origNode)) {
                    const QPointF center = origNode->mapRectToScene(origNode->rect()).center();
                    QPointF dir = rel->endpointHandlePos(i) - center;
                    const qreal len = std::sqrt(QPointF::dotProduct(dir, dir));
                    if (len > 1e-9) {
                        m_endpointDragLastDir = dir / len;
                        m_endpointDragHadDir = true;
                    } else {
                        m_endpointDragHadDir = false;
                    }
                } else {
                    m_endpointDragHadDir = false;
                }
                resetDragState();
                event->accept();
                return;
            }
        }
        for (int i = 0; i < 2; ++i) {
            if (rel->hitTestBendHandle(i, scenePos)) {
                m_bendDragRelationship = rel;
                m_bendDragIndex = i;
                m_bendDragMoved = false;
                m_bendDragWasAuto = !rel->hasManualBends();
                m_bendDragWasDefaultArc = rel->hasManualBends() && !rel->hasCustomizedBends();
                m_bendDragStartScenePos = scenePos;
                m_bendDragOldPos = rel->bendHandlePos(i);
                resetDragState();
                event->accept();
                return;
            }
        }
    }

    // 识别点击的节点
    QGraphicsItem* topItem = itemAt(event->pos());
    MindMapNode* clickedNode = nullptr;
    bool onChildItem = false;

    if (auto* node = dynamic_cast<MindMapNode*>(topItem)) {
        clickedNode = node;
    } else if (topItem) {
        auto* p = topItem;
        while (p) {
            if (auto* node = dynamic_cast<MindMapNode*>(p)) {
                clickedNode = node;
                // 只有图片和公式块不启动拖拽，文本块可以
                if (dynamic_cast<MindMapImageItem*>(topItem) ||
                    dynamic_cast<FormulaPixmapItem*>(topItem)) {
                    onChildItem = true;
                }
                break;
            }
            p = p->parentItem();
        }
    }

    // 双击检测（必须在设置dragCandidate之前）
    if (!clickedNode) {
        // 连线命中测试：点在连线上（含标签胶囊）→ 选中连线；
        // 点在标签上再顺手准备标签拖动（拖过阈值才真正开始）。
        if (auto* rel = relationshipAt(scenePos)) {
            setRelationshipSelection(rel);
            if (rel->hitTestLabel(scenePos)) {
                m_labelDragRelationship = rel;
                m_labelDragMoved = false;
                m_labelDragStartT = rel->labelT();
                m_labelDragStartScenePos = scenePos;
            }
            resetDragState();
            event->accept();
            return;
        }
        // 没点在连线上：清掉连线选中，继续走原逻辑（框选）。
        if (m_selectedRelationship) {
            setRelationshipSelection(nullptr);
        }
        clearNodeSelection();
        m_isRubberSelecting = true;
        m_rubberBandStart = scenePos;
        if (!m_rubberBandItem && scene()) {
            m_rubberBandItem = scene()->addRect(QRectF(m_rubberBandStart, QSizeF()),
                                                QPen(QColor(37, 99, 235), 1, Qt::DashLine),
                                                QBrush(QColor(37, 99, 235, 36)));
            m_rubberBandItem->setZValue(3000);
        }
        event->accept();
        return;
    }

    prepareForNodeInteraction(clickedNode);

    if (clickedNode && !clickedNode->isEditing() && !onChildItem &&
        (event->modifiers() & Qt::ControlModifier)) {
        clickedNode->setNodeSelected(!clickedNode->isNodeSelected());
        clickedNode->clearBlockSelectionAndUpdate();
        resetDragState();
        event->accept();
        return;
    }


    // 为子节点（非根节点）启动拖拽候选
    // 概要节点的位置由作用框决定，不能像普通节点那样拖动重排。
    if (clickedNode && !clickedNode->isEditing() && !clickedNode->isSummary() &&
        clickedNode->parentNode() && !onChildItem) {
        if (!clickedNode->isNodeSelected()) {
            for (auto* other : scene()->items()) {
                if (auto* otherNode = dynamic_cast<MindMapNode*>(other)) {
                    if (otherNode != clickedNode) otherNode->setNodeSelected(false);
                }
            }
            clickedNode->setNodeSelected(true);
        }
        m_dragCandidate = true;
        m_dragCandidateStartViewportPos = event->pos();
        m_clickCandidateNode = clickedNode;
        m_draggedNode = clickedNode;
        m_multiDragNodes.clear();
        const auto selection = selectedNodes();
        for (MindMapNode* selected : selection) {
            // 概要节点不是父节点的普通子节点，它靠 m_summaries 挂载、靠覆盖区间
            // 定位；一旦混进 MultiReparentCommand 就会被当成普通子节点挪到别的
            // 父节点下，同时残留在原父节点的 m_summaries 里，之后整树重排或
            // 析构时就会双删。所以这里必须把它排除在批量拖拽之外。
            if (selected->isSummary()) continue;
            if (selected->parentNode() && !selection.contains(selected->parentNode()))
                m_multiDragNodes.append(selected);
        }
        std::stable_sort(m_multiDragNodes.begin(), m_multiDragNodes.end(),
                         [](MindMapNode* a, MindMapNode* b) {
            const QPointF pa = a->scenePos(), pb = b->scenePos();
            return pa.y() == pb.y() ? pa.x() < pb.x() : pa.y() < pb.y();
        });
        // 只记录，松开时再确认这一次到底是点击还是拖动。
        recordAutoEditClickCandidate(clickedNode, event->pos());
    }

    // 点击空白位置：清除所有节点的块选中状态
    if (!clickedNode) {
        QVector<MindMapNode*> nodesToClear;
        for (auto* item : scene()->items()) {
            if (auto* node = dynamic_cast<MindMapNode*>(item)) {
                if (node->selectedBlock()) {
                    nodesToClear.append(node);
                }
            }
        }
        for (auto* node : nodesToClear) {
            node->clearBlockSelectionAndUpdate();
        }
    }

    // 如果启动了拖拽候选，拦截事件
    if (m_dragCandidate) {
        event->accept();
        return;
    }

    // 其他情况，让事件正常传递
    if (clickedNode) recordAutoEditClickCandidate(clickedNode, event->pos());
    QGraphicsView::mousePressEvent(event);
}

void MindMapView::mouseDoubleClickEvent(QMouseEvent* event) {
    // 连线模式刚完成的那次点击会紧跟一次双击事件：吞掉，避免误开节点编辑。
    if (m_linkJustCompleted) {
        m_linkJustCompleted = false;
        event->accept();
        return;
    }
    if (event->button() == Qt::LeftButton && scene()) {
        QGraphicsItem* item = itemAt(event->pos());
        const bool onImageOrFormula = dynamic_cast<MindMapImageItem*>(item) ||
                                      dynamic_cast<FormulaPixmapItem*>(item);
        MindMapNode* clickedNode = nullptr;
        for (QGraphicsItem* current = item; current; current = current->parentItem()) {
            if (auto* node = dynamic_cast<MindMapNode*>(current)) {
                clickedNode = node;
                break;
            }
        }

        if (clickedNode && !onImageOrFormula) {
            clickedNode->setNodeSelected(true);
            clickedNode->startEdit();
            resetDragState();
            event->accept();
            return;
        }

        // 双击连线：原地编辑标签（没有标签就新建）。
        const QPointF scenePos = mapToScene(event->pos());
        if (auto* rel = relationshipAt(scenePos)) {
            setRelationshipSelection(rel);
            rel->startLabelEdit();
            resetDragState();
            event->accept();
            return;
        }
    }
    QGraphicsView::mouseDoubleClickEvent(event);
}

void MindMapView::mouseMoveEvent(QMouseEvent* event) {
    frameLog().noteInput();
    PerformanceMetrics::ScopedTimer timer(PerformanceMetrics::Stage::MouseMove);
    // 每次鼠标移动都从场景重新取一次候选集：缓存里存的是 QGraphicsItem* 裸指针，
    // 而撤销/重排会在两次鼠标事件之间同步析构并重建连线、作用框等图元。
    // QGraphicsScene::changed 是延迟投递的，靠 m_hoverQueryCacheDirty 可能在投递前
    // 就进入本函数，此时对已释放的缓存项做 dynamic_cast 会直接崩在 libstdc++ 里。
    // 本函数内部多次查询仍会复用这一次刷新出来的结果。
    invalidateHoverQueryCache();
    // 【新增】处理节点宽度拖拽
    // 【修改】拖拽调整文本块宽度
    // 【新增】处理节点宽度拖拽
    // 【修改】拖拽调整文本块宽度
    // QGraphicsItem 维护所属场景指针，直接比较即可；不要在每个
    // mouseMove 中调用 scene()->items() 扫描整张思维导图。
    auto nodeInCurrentScene = [this](MindMapNode* node) {
        // 先问存活登记：节点可能已经在撤销/删除中被销毁，
        // 那时连 node->scene() 都是对已释放内存的读取。
        return MindMapNode::isLive(node) && scene() && node->scene() == scene();
    };
    if (m_isResizingNode && m_resizingNode && !nodeInCurrentScene(m_resizingNode)) {
        m_isResizingNode = false;
        m_resizingNode = nullptr;
        m_resizeEdge = 0;
    }
    if ((m_dragCandidate || m_isDraggingNode) && m_draggedNode && !nodeInCurrentScene(m_draggedNode)) {
        resetDragState();
    }
    if (m_dropTargetNode && !nodeInCurrentScene(m_dropTargetNode)) {
        m_dropTargetNode = nullptr;
        m_dropInsertIndex = -1;
        updateDropIndicator();
    }
    if (m_summaryBoundaryNode && !nodeInCurrentScene(m_summaryBoundaryNode)) {
        cancelSummaryBoundaryDrag();
    }
    // 连线模式：虚线预览跟随鼠标。
    if (m_linkMode) {
        const QPointF scenePos = mapToScene(event->pos());
        updateLinkPreview(scenePos);
        updateNodeHoverState(scenePos);
        event->accept();
        return;
    }
    // 连线标签拖动：超过阈值才真正开始（先选中后拖）。
    if (m_labelDragRelationship && MindMapRelationshipItem::isLive(m_labelDragRelationship)) {
        const QPointF scenePos = mapToScene(event->pos());
        if (!m_labelDragMoved) {
            const qreal dist = QLineF(m_labelDragStartScenePos, scenePos).length();
            if (dist < QApplication::startDragDistance()) return;
            m_labelDragMoved = true;
            viewport()->setCursor(Qt::ClosedHandCursor);
        }
        m_labelDragRelationship->dragLabelTo(scenePos);
        event->accept();
        return;
    }
    if (m_labelDragRelationship && !MindMapRelationshipItem::isLive(m_labelDragRelationship)) {
        m_labelDragRelationship = nullptr;
        m_labelDragMoved = false;
    }
    // 弯度手柄拖动：超过阈值才真正开始（首次 dragBendTo 把自动转手动）。
    if (m_bendDragRelationship && MindMapRelationshipItem::isLive(m_bendDragRelationship)) {
        const QPointF scenePos = mapToScene(event->pos());
        if (!m_bendDragMoved) {
            const qreal dist = QLineF(m_bendDragStartScenePos, scenePos).length();
            if (dist < QApplication::startDragDistance()) return;
            m_bendDragMoved = true;
            viewport()->setCursor(Qt::ClosedHandCursor);
        }
        m_bendDragRelationship->dragBendTo(m_bendDragIndex, scenePos);
        event->accept();
        return;
    }
    if (m_bendDragRelationship && !MindMapRelationshipItem::isLive(m_bendDragRelationship)) {
        m_bendDragRelationship = nullptr;
        m_bendDragMoved = false;
        m_bendDragWasDefaultArc = false;
    }
    // 端点拖动：端点实时贴鼠标沿节点边框滑动（悬停其他节点即预览改挂）。
    if (m_endpointDragRelationship && MindMapRelationshipItem::isLive(m_endpointDragRelationship)) {
        const QPointF scenePos = mapToScene(event->pos());
        if (!m_endpointDragMoved) {
            const qreal dist = QLineF(m_endpointDragStartScenePos, scenePos).length();
            if (dist < QApplication::startDragDistance()) return;
            m_endpointDragMoved = true;
            viewport()->setCursor(Qt::ClosedHandCursor);
        }
        updateEndpointDrag(scenePos);
        event->accept();
        return;
    }
    if (m_endpointDragRelationship && !MindMapRelationshipItem::isLive(m_endpointDragRelationship)) {
        // 拖动中连线被销毁：作废拖动态（无可恢复的几何）。
        m_endpointDragRelationship = nullptr;
        m_endpointDragOrigNode = nullptr;
        m_endpointDragMoved = false;
    }
    // 拖动作用框上下边界：只改两端端点并就地重算这条概要的几何。
    if (m_summaryBoundaryNode && m_summaryBoundaryEdge != 0) {
        updateSummaryBoundaryDrag(mapToScene(event->pos()));
        viewport()->setCursor(Qt::SizeVerCursor);
        event->accept();
        return;
    }

    if (m_isResizingNode && m_resizingNode) {
        QPointF scenePos = mapToScene(event->pos());
        QPointF nodePos = m_resizingNode->mapFromScene(scenePos);
        qreal delta = 0;
        if (m_resizeEdge == 2) {
            delta = nodePos.x() - m_resizeStartPos.x();
        } else {
            delta = m_resizeStartPos.x() - nodePos.x();
        }
        qreal newWidth = m_resizeStartWidth + delta;
        newWidth = qBound(60.0, newWidth, 800.0);
        // 【修改】只更新节点宽度，不触发全局重排
        m_resizingNode->setNodeContentWidth(newWidth);
        if (scene()) scene()->update();
        event->accept();
        return;
    }

    if (m_isRubberSelecting) {
        QPointF scenePos = mapToScene(event->pos());
        QRectF selectionRect(m_rubberBandStart, scenePos);
        selectionRect = selectionRect.normalized();
        if (m_rubberBandItem) {
            m_rubberBandItem->setRect(selectionRect);
        }
        updateRubberBandSelection(selectionRect);
        event->accept();
        return;
    }



    if (m_dragging) {
        PerformanceMetrics::ScopedTimer panTimer(PerformanceMetrics::Stage::PanMouseMove);
        if (!m_rightDragReported
            && QLineF(m_rightDragStartPos, event->pos()).length() >= QApplication::startDragDistance()) {
            m_rightDragReported = true;
            emit guideViewportDragged();
        }
        QPointF delta = event->pos() - m_lastPos;
        horizontalScrollBar()->setValue(horizontalScrollBar()->value() - delta.x());
        verticalScrollBar()->setValue(verticalScrollBar()->value() - delta.y());
        m_lastPos = event->pos();
        return;
    }

    if (m_dragCandidate && !m_isDraggingNode && m_draggedNode) {
        // 使用视图坐标检测移动距离（不受缩放影响）
        qreal dist = QLineF(m_dragCandidateStartViewportPos, event->pos()).length();
        if (dist >= QApplication::startDragDistance()) {
            // 超过阈值，真正启动拖拽
            m_isDraggingNode = true;
            // 已经变成拖动，松开时不能再被当成点击去进入编辑。
            m_autoEditClickCandidate = nullptr;
            m_dragStartPos = mapToScene(m_dragCandidateStartViewportPos);

            // 取消任何Item的鼠标抓取，让View完全接管
            if (scene()->mouseGrabberItem()) {
                scene()->mouseGrabberItem()->ungrabMouse();
            }

            if (!m_dragProxy && scene()) {
                QPainterPath path;
                QRectF nodeRect = m_draggedNode->rect();
                qreal proxyW = qMax(nodeRect.width(), 100.0);
                qreal proxyH = qMax(nodeRect.height(), 40.0);
                path.addRoundedRect(0, 0, proxyW, proxyH, 8, 8);
                m_dragProxy = new QGraphicsPathItem(path);
                QColor fillColor = m_draggedNode->m_fillColor;
                fillColor.setAlpha(128);
                m_dragProxy->setBrush(fillColor);
                QPen proxyPen(m_draggedNode->m_borderColor);
                proxyPen.setWidth(1);
                m_dragProxy->setPen(proxyPen);
                m_dragProxy->setZValue(2000);
                scene()->addItem(m_dragProxy);
            }
            m_draggedNode->setOpacity(0.5);
            for (MindMapNode* node : m_multiDragNodes) node->setOpacity(0.5);
            viewport()->setCursor(Qt::ClosedHandCursor);
        }
    }

    if (m_isDraggingNode && m_draggedNode) {
        QPointF scenePos = mapToScene(event->pos());
        if (m_dragProxy) {
            QRectF proxyRect = m_dragProxy->boundingRect();
            m_dragProxy->setPos(scenePos.x() - proxyRect.width() / 2,
                                scenePos.y() - proxyRect.height() / 2);
        }

        MindMapNode* targetNode = nullptr;
        int insertIndex = -1;

        qreal bestScore = std::numeric_limits<qreal>::max();
        const qreal maxAttachDistance = 180.0;

        for (auto* item : scene()->items()) {
            if (auto* node = dynamic_cast<MindMapNode*>(item)) {
                if (m_multiDragNodes.contains(node)) continue;
                bool isDescendant = false;
                MindMapNode* p = node->parentNode();
                while (p) {
                    if (m_multiDragNodes.contains(p)) {
                        isDescendant = true;
                        break;
                    }
                    p = p->parentNode();
                }
                if (isDescendant) continue;

                const QRectF nodeRect = node->mapRectToScene(node->rect());
                const QPointF anchor(nodeRect.right(), nodeRect.center().y());
                const qreal dx = scenePos.x() - anchor.x();
                const qreal dy = scenePos.y() - anchor.y();
                if (dx < -35 || dx > maxAttachDistance) continue;

                qreal verticalAllowance = qMax<qreal>(nodeRect.height() * 1.3, 70.0);
                if (node->isExpanded() && !node->childNodes().isEmpty()) {
                    for (MindMapNode* child : node->childNodes()) {
                        QRectF childRect = child->mapRectToScene(child->rect());
                        verticalAllowance = qMax(verticalAllowance, qAbs(childRect.center().y() - anchor.y()) + 45.0);
                    }
                }
                if (qAbs(dy) > verticalAllowance) continue;

                const qreal score = qAbs(dx) * 0.8 + qAbs(dy);
                if (score < bestScore) {
                    bestScore = score;
                    targetNode = node;

                    if (node->isExpanded() && !node->childNodes().isEmpty()) {
                        auto children = node->childNodes();
                        QRectF firstRect = children[0]->mapRectToScene(children[0]->rect());
                        if (scenePos.y() < firstRect.center().y()) {
                            insertIndex = 0;
                        } else {
                            for (int i = 1; i < children.size(); ++i) {
                                QRectF childRect = children[i]->mapRectToScene(children[i]->rect());
                                if (scenePos.y() < childRect.center().y()) {
                                    insertIndex = i;
                                    break;
                                }
                            }
                            if (insertIndex < 0) {
                                insertIndex = children.size();
                            }
                        }
                    } else {
                        insertIndex = 0;
                    }
                }
            }
        }

        m_dropTargetNode = targetNode;
        m_dropInsertIndex = insertIndex;
        updateDropIndicator();
        event->accept();
        return;
    }

    QPointF hoverScenePos = mapToScene(event->pos());
    const QList<QGraphicsItem*>& nearbyItems = nearbyItemsAt(hoverScenePos);

    // 【新增】检测选中节点的宽度调整边缘悬停（更新光标）
    if (!m_isDraggingNode && !m_dragCandidate && !m_isResizingNode) {
        bool onResizeEdge = false;
        for (auto* item : nearbyItems) {
            // 向上查找父节点
            QGraphicsItem* checkItem = item;
            while (checkItem) {
                if (auto* node = dynamic_cast<MindMapNode*>(checkItem)) {
                    if (node->isNodeSelected()) {
                        QPointF nodePos = node->mapFromScene(hoverScenePos);
                        auto edge = node->hitTestResizeEdge(nodePos);
                        if (static_cast<int>(edge) != 0) {
                            viewport()->setCursor(Qt::SizeHorCursor);
                            onResizeEdge = true;
                            break;
                        }
                    }
                    break;
                }
                checkItem = checkItem->parentItem();
            }
            if (onResizeEdge) break;
        }
        if (!onResizeEdge && !m_dragging) {
            viewport()->setCursor(Qt::ArrowCursor);
        }
    }

    // 概要作用框的边界悬停反馈：放在上面之后，纵向光标不会被 ArrowCursor 覆盖。
    updateSummaryCoverHover(event->pos());

    updateNodeHoverState(hoverScenePos);
    QGraphicsView::mouseMoveEvent(event);
}

// 光标附近的图元集合。查询区域带缓冲，鼠标在附近小范围移动时复用结果，
// 避免每个高频 mouseMove 都重新触发 QGraphicsScene 的项目查询。
const QList<QGraphicsItem*>& MindMapView::nearbyItemsAt(const QPointF& scenePos) {
    const qreal hoverHorizontalReach = MindMapNode::INDICATOR_HIT_RADIUS + 1.0;
    const qreal hoverRightReach = MindMapNode::H_GAP / 2 + 1.0;
    const qreal hoverVerticalReach = MindMapNode::INDICATOR_HIT_RADIUS + 1.0;
    const QRectF queryRect = MindMapHoverGeometry::candidateSearchRect(
        scenePos, hoverRightReach * 4.0, hoverHorizontalReach * 4.0,
        hoverVerticalReach * 4.0);
    if (!m_hasHoverQueryCache || m_hoverQueryCacheDirty ||
        !m_hoverQueryRect.contains(scenePos)) {
        PerformanceMetrics::ScopedTimer queryTimer(PerformanceMetrics::Stage::HoverQuery);
        m_hoverQueryItems = scene()->items(queryRect, Qt::IntersectsItemBoundingRect);
        m_hoverQueryRect = queryRect;
        m_hasHoverQueryCache = true;
        m_hoverQueryCacheDirty = false;
    }
    return m_hoverQueryItems;
}

// 刷新节点的悬停态（虚线外框、折叠指示器都读它）。
// 主流程和连线模式分支共用：后者在 mouseMoveEvent 里提前 return，
// 若不单独调用，目标节点的 m_isHovered 永远是 false，虚线框画不出来。
void MindMapView::updateNodeHoverState(const QPointF& scenePos) {
    if (!scene()) return;
    PerformanceMetrics::ScopedTimer stateTimer(PerformanceMetrics::Stage::HoverStateUpdate);
    m_hoverTracker.update(scene(), scenePos, nearbyItemsAt(scenePos));
}

void MindMapView::mouseReleaseEvent(QMouseEvent* event) {
    frameLog().noteInput();
    invalidateHoverQueryCache();
    auto nodeInCurrentScene = [this](MindMapNode* node) {
        // 先问存活登记：节点可能已经在撤销/删除中被销毁，
        // 那时连 node->scene() 都是对已释放内存的读取。
        return MindMapNode::isLive(node) && scene() && node->scene() == scene();
    };
    if ((m_dragCandidate || m_isDraggingNode) && m_draggedNode && !nodeInCurrentScene(m_draggedNode)) {
        resetDragState();
    }
    if (m_isResizingNode && m_resizingNode && !nodeInCurrentScene(m_resizingNode)) {
        m_isResizingNode = false;
        m_resizingNode = nullptr;
        m_resizeEdge = 0;
    }
    // 松开鼠标：连线标签拖动结束，把整段滑动压成一步撤销。
    if (m_labelDragRelationship && event->button() == Qt::LeftButton) {
        MindMapRelationshipItem* rel = m_labelDragRelationship;
        const qreal startT = m_labelDragStartT;
        const bool moved = m_labelDragMoved;
        m_labelDragRelationship = nullptr;
        m_labelDragMoved = false;
        viewport()->setCursor(Qt::ArrowCursor);
        if (moved && MindMapRelationshipItem::isLive(rel)) {
            const qreal newT = rel->labelT();
            if (qAbs(newT - startT) > 1e-4 && MindMapNode::s_undoStack) {
                // 拖动过程中已经实时改过 t，命令带 skipInitialRedo：
                // push 只入栈不重做，当前状态即最终状态；undo 才回到拖动前。
                MindMapNode::s_undoStack->push(new MoveRelationshipLabelCommand(rel, startT, newT));
            }
        }
        if (scene()) scene()->update();
        event->accept();
        return;
    }
    // 松开鼠标：弯度手柄拖动结束，压成一步撤销（状态切换也记录在案）。
    if (m_bendDragRelationship && event->button() == Qt::LeftButton) {
        MindMapRelationshipItem* rel = m_bendDragRelationship;
        const int bendIndex = m_bendDragIndex;
        const bool wasAuto = m_bendDragWasAuto;
        const bool wasDefaultArc = m_bendDragWasDefaultArc;
        const bool moved = m_bendDragMoved;
        const QPointF oldPos = m_bendDragOldPos;
        m_bendDragRelationship = nullptr;
        m_bendDragMoved = false;
        m_bendDragWasDefaultArc = false;
        viewport()->setCursor(Qt::ArrowCursor);
        if (moved && MindMapRelationshipItem::isLive(rel)) {
            const QPointF newPos = rel->bendHandlePos(bendIndex);
            if (MindMapNode::s_undoStack) {
                // 拖动期间已实时改过手柄，命令带 skipInitialRedo：
                // push 只入栈不重做，当前状态即最终状态；undo 才回到拖动前
                // （拖前是自动则回自动、默认弧则回弧形、定制则回手柄位）。
                MindMapNode::s_undoStack->push(
                    new MoveRelationshipBendCommand(rel, bendIndex, wasAuto, wasDefaultArc,
                                                    oldPos, newPos));
            }
        }
        if (scene()) scene()->update();
        event->accept();
        return;
    }
    // 松开鼠标：端点拖动结束。悬停在其他节点上=改挂（重复对拦截），
    // 否则=钉在自己边框的松手位置；无变化不入栈。
    if (m_endpointDragRelationship && event->button() == Qt::LeftButton) {
        MindMapRelationshipItem* rel = m_endpointDragRelationship;
        const bool fromEnd = m_endpointDragFromEnd;
        const bool moved = m_endpointDragMoved;
        // 重复对：恢复拖前状态并提示（与连线模式同一文案）。
        // 拖动中已实时改挂，查重时须排除连线自身。
        if (moved && MindMapRelationshipItem::isLive(rel)) {
            MindMapNode* curNode = fromEnd ? rel->fromNode() : rel->toNode();
            MindMapNode* otherEnd = fromEnd ? rel->toNode() : rel->fromNode();
            if (MindMapNode::isLive(curNode) && MindMapNode::isLive(otherEnd)
                && curNode != m_endpointDragOrigNode
                && relationshipBetween(otherEnd, curNode, rel)) {
                const QPoint globalPos = event->globalPos();
                cancelEndpointDrag();
                QToolTip::showText(globalPos, QStringLiteral("这两个节点已连线"), viewport());
                event->accept();
                return;
            }
        }
        // 正常收尾：快照拖前/当前状态，清拖动态，有变化才压撤销。
        MindMapNode* origNode = m_endpointDragOrigNode;
        const bool origPinned = m_endpointDragOrigPinned;
        const qreal origAngle = m_endpointDragOrigAngle;
        m_endpointDragRelationship = nullptr;
        m_endpointDragOrigNode = nullptr;
        m_endpointDragMoved = false;
        viewport()->setCursor(Qt::ArrowCursor);
        if (moved && MindMapRelationshipItem::isLive(rel) && MindMapNode::isLive(origNode)) {
            MindMapNode* curNode = fromEnd ? rel->fromNode() : rel->toNode();
            const bool curPinned = fromEnd ? rel->isFromPinned() : rel->isToPinned();
            const qreal curAngle = fromEnd ? rel->fromAngle() : rel->toAngle();
            const bool changed = curNode != origNode || curPinned != origPinned
                                  || (curPinned && qAbs(curAngle - origAngle) > 1e-6);
            if (changed && MindMapNode::s_undoStack) {
                // 拖动期间已实时应用最终状态，命令带 skipInitialRedo：
                // push 只入栈不重做；undo 才回到拖动前。
                MindMapNode::s_undoStack->push(new SetRelationshipEndpointCommand(
                    rel, fromEnd, origNode, origPinned, origAngle,
                    curNode, curPinned, curAngle));
            }
        }
        if (scene()) scene()->update();
        event->accept();
        return;
    }
    // 【新增】结束节点宽度拖拽
    // 【修改】结束文本块宽度拖拽
    // 【新增】结束节点宽度拖拽
    // 【修改】结束文本块宽度拖拽
    // 松开鼠标：作用框边界拖拽结束，一次性把整段拖动压成一步撤销。
    if (m_summaryBoundaryNode && event->button() == Qt::LeftButton) {
        // 拖动期间可能已经撤销/删除了这个概要节点（Ctrl+Z 是典型场景），
        // 那就没有「结束拖拽」这回事，直接丢弃本次交互。
        if (!nodeInCurrentScene(m_summaryBoundaryNode)) {
            cancelSummaryBoundaryDrag();
            viewport()->setCursor(Qt::ArrowCursor);
            if (scene()) scene()->update();
            event->accept();
            return;
        }
        MindMapNode* summary = m_summaryBoundaryNode;
        const int oldFirst = m_summaryBoundaryStartFirst;
        const int oldLast = m_summaryBoundaryStartLast;
        const int newFirst = summary->coverFirstIndex();
        const int newLast = summary->coverLastIndex();
        cancelSummaryBoundaryDrag();
        viewport()->setCursor(Qt::ArrowCursor);
        if (oldFirst != newFirst || oldLast != newLast) {
            if (MindMapNode::s_undoStack) {
                // 拖动过程中已经实时改过端点，push 前先把端点还原，
                // 让命令自己的 redo() 去做那一次改动，撤销才能回到拖动前。
                if (MindMapNode* parent = summary->parentNode()) {
                    const QVector<MindMapNode*> siblings = parent->childNodes();
                    if (oldFirst >= 0 && oldLast >= 0 &&
                        oldFirst < siblings.size() && oldLast < siblings.size()) {
                        summary->setCoverRange(siblings.at(oldFirst), siblings.at(oldLast),
                                               oldFirst, oldLast);
                    }
                }
                MindMapNode::s_undoStack->push(new ChangeSummaryRangeCommand(
                    summary, oldFirst, oldLast, newFirst, newLast));
            } else if (MindMapNode* root = summary->getRoot()) {
                relayoutKeepingViewport(root);
            }
        }
        if (scene()) scene()->update();
        event->accept();
        return;
    }
    if (m_isResizingNode && event->button() == Qt::LeftButton) {
        if (m_resizingNode) {
            qreal newWidth = m_resizingNode->rect().width();
            bool pushed = false;
            // 如果宽度有变化，推入操作栈
            if (qAbs(newWidth - m_resizeStartWidth) > 0.5) {
                if (MindMapNode::s_undoStack && scene()) {
                    MindMapNode::s_undoStack->push(new ResizeNodeCommand(
                        m_resizingNode, m_resizeStartWidth, newWidth, scene()));
                    pushed = true;
                }
            }
            // 【修改】只在释放时触发一次全局重排和视野调整
            MindMapNode* root = m_resizingNode->getRoot();
            if (root) {
                // 重排会把根节点放回规范原点，必须走保持视口的版本，
                // 否则每次拖完宽度画面都会整体位移。
                relayoutKeepingViewport(root);
                // 确保被调整的节点在视野中
                ensureNodeVisible(m_resizingNode);
            }
            if (scene()) scene()->update();
        }
        m_isResizingNode = false;
        m_resizingNode = nullptr;
        m_resizeEdge = 0;
        event->accept();
        return;
    }


    if (event->button() == Qt::RightButton) {
        m_dragging = false;
        setCursor(Qt::ArrowCursor);
        return;
    }

    if (event->button() != Qt::LeftButton) {
        QGraphicsView::mouseReleaseEvent(event);
        return;
    }

    if (m_isRubberSelecting) {
        if (m_rubberBandItem) {
            if (m_rubberBandItem->scene()) m_rubberBandItem->scene()->removeItem(m_rubberBandItem);
            delete m_rubberBandItem;
            m_rubberBandItem = nullptr;
        }
        m_isRubberSelecting = false;
        event->accept();
        return;
    }

    if (m_isDraggingNode) {
        // 拖拽结束，执行放置
        if (m_draggedNode) {
            m_draggedNode->setOpacity(1.0);
        }

        if (m_dragProxy) {
            if (m_dragProxy->scene()) m_dragProxy->scene()->removeItem(m_dragProxy);
            delete m_dragProxy;
            m_dragProxy = nullptr;
        }

        viewport()->setCursor(Qt::ArrowCursor);

        if (m_dropTargetNode && !m_multiDragNodes.isEmpty()) {
            auto* command = new MultiReparentCommand(m_multiDragNodes, m_dropTargetNode,
                                                     m_dropInsertIndex, scene());
            if (MindMapNode::s_undoStack) MindMapNode::s_undoStack->push(command);
            else { command->redo(); delete command; }
        } else if (m_draggedNode && m_dropTargetNode) {
            MindMapNode* oldParent = m_draggedNode->parentNode();
            int oldIndex = -1;
            if (oldParent) {
                auto siblings = oldParent->childNodes();
                oldIndex = siblings.indexOf(m_draggedNode);
            }

            MindMapNode* newParent = m_dropTargetNode;
            int newIndex = m_dropInsertIndex;
            if (newIndex < 0) newIndex = newParent->childNodes().size();

            if (MindMapNode::s_undoStack && scene()) {
                MindMapNode::s_undoStack->push(
                    new DragMoveCommand(m_draggedNode, oldParent, oldIndex, newParent, newIndex, scene())
                    );
            } else {
                if (oldParent) oldParent->removeChild(m_draggedNode);
                newParent->insertChild(newIndex, m_draggedNode);
                if (scene()) {
                    if (!m_draggedNode->scene()) scene()->addItem(m_draggedNode);
                    for (auto* child : m_draggedNode->childNodes()) {
                        if (!child->scene()) scene()->addItem(child);
                    }
                }
                MindMapNode* root = newParent->getRoot();
                relayout(root);
                if (scene()) scene()->update();
            }
        }

        resetDragState();
        event->accept();
        return;
    }

    if (m_dragCandidate) {
        // 未真正启动拖拽，记录为一次点击（用于后续双击检测）
        m_dragCandidate = false;

        if (m_clickCandidateNode) {
            m_clickCandidateNode->setNodeSelected(true);
            emit guideNodeSelected();
            m_clickCandidateNode = nullptr;
        }
        m_draggedNode = nullptr;
        maybeAutoEditAfterClick(event->pos());
        event->accept();
        return;
    }

    // 非候选状态下的release，重置双击记录
    QGraphicsView::mouseReleaseEvent(event);
    maybeAutoEditAfterClick(event->pos());
}

bool MindMapView::event(QEvent* event) {
    // 选中即编辑模式下 Tab 由 QGraphicsView::event 先交给场景（编辑态用于退出
    // 编辑），再回退到焦点导航创建子节点。自动重复必须在这里吞掉：第一次按下
    // 退出编辑后，后续重复事件不能被当成新的 Tab 去连建子节点。
    if (event->type() == QEvent::KeyPress) {
        auto* keyEvent = static_cast<QKeyEvent*>(event);
        if (MindMapInteraction::autoEditOnSelectEnabled()
            && keyEvent->isAutoRepeat()
            && MindMapInteraction::isPlainEnterOrTab(keyEvent->key(), keyEvent->modifiers())) {
            event->accept();
            return true;
        }
    }
    return QGraphicsView::event(event);
}

void MindMapView::keyPressEvent(QKeyEvent* event) {
    frameLog().noteInput();
    // 连线模式：Esc 取消（其余按键照常透传，比如 Ctrl+Z 撤销）。
    if (m_linkMode && event->key() == Qt::Key_Escape && !event->modifiers()) {
        cancelLinkMode();
        event->accept();
        return;
    }
    // 端点拖动中：Esc 取消（端点回到拖前位置）。
    if (m_endpointDragRelationship && event->key() == Qt::Key_Escape && !event->modifiers()) {
        cancelEndpointDrag();
        event->accept();
        return;
    }

    if (event->modifiers() & Qt::ControlModifier) {
        if (event->key() == Qt::Key_A && !MindMapNode::findEditingNode(scene())) {
            if (scene()) {
                for (auto* item : scene()->items()) {
                    if (auto* node = dynamic_cast<MindMapNode*>(item)) {
                        node->setNodeSelected(true);
                        if (node->selectedBlock()) node->clearBlockSelectionAndUpdate();
                    }
                }
            }
            event->accept();
            return;
        }
        switch (event->key()) {
        case Qt::Key_S: emit saveRequested(); return;
        case Qt::Key_O: emit openRequested(); return;
        case Qt::Key_N: emit newRequested(); return;
        case Qt::Key_BracketLeft:
        case Qt::Key_BracketRight: {
            if (selectedNodeCount() > 1 && !MindMapNode::findEditingNode(scene())) {
                const bool expand = (event->key() == Qt::Key_BracketRight);
                QVector<MindMapNode*> nodes = selectedNodes();
                if (MindMapNode::s_undoStack) {
                    MindMapNode::s_undoStack->beginMacro(expand ? QStringLiteral("展开多个节点") : QStringLiteral("折叠多个节点"));
                    for (MindMapNode* node : nodes) {
                        if (node) MindMapNode::s_undoStack->push(new ToggleExpandCommand(node, expand));
                    }
                    MindMapNode::s_undoStack->endMacro();
                } else {
                    for (MindMapNode* node : nodes) {
                        if (node) node->setExpanded(expand);
                    }
                    if (scene()) scene()->update();
                }
                event->accept();
                return;
            }
            break;
        }
        case Qt::Key_C: {
            auto* editingNode = MindMapNode::findEditingNode(scene());
            if (editingNode) break;
            if (copySelectionForClipboard()) {
                event->accept();
                return;
            }
            break;
        }
        case Qt::Key_X: {
            auto* editingNode = MindMapNode::findEditingNode(scene());
            if (editingNode) break;
            if (cutSelectionForClipboard()) {
                event->accept();
                return;
            }
            break;
        }
        case Qt::Key_V: {
            // 节点剪贴板优先于图片：只有系统剪贴板里没有可解析的节点数据时，才按图片粘贴。
            // 编辑节点中仍让文本编辑框处理粘贴（图片粘贴也只在节点未编辑时进入）。
            const QJsonArray nodeClipboard = readNodeClipboard();
            if (!nodeClipboard.isEmpty() && !MindMapNode::findEditingNode(scene())) {
                MindMapNode* targetNode = firstSelectedNode();
                if (targetNode) {
                    pasteMultiClipboardTo(targetNode);
                    event->accept();
                    return;
                }
            }
            // 非节点剪贴板：检测剪贴板图片，粘贴到当前选中/编辑节点
            const QMimeData* mimeData = QApplication::clipboard()->mimeData();
            if (mimeData && mimeData->hasImage()) {
                QImage image = qvariant_cast<QImage>(mimeData->imageData());
                if (!image.isNull()) {
                    MindMapNode* targetNode = nullptr;
                    for (auto* item : scene()->items()) {
                        if (auto* node = dynamic_cast<MindMapNode*>(item)) {
                            if (node->isNodeSelected() || node->isEditing()) {
                                targetNode = node;
                                break;
                            }
                        }
                    }
                    if (targetNode) {
                        if (!targetNode->isEditing()) {
                            targetNode->startEdit();
                        }
                        // 【修复】使用 InsertBlockCommand 进入 undo 栈
                        int insertIdx = 0;
                        if (targetNode->selectedBlock()) {
                            insertIdx = targetNode->blockIndex(targetNode->selectedBlock()) + 1;
                        }
                        ImageBlock* imgBlock = new ImageBlock(image, targetNode);
                        static qint64 pasteImgCounter = 0;
                        imgBlock->setImageName(QString("pasteimg_%1").arg(++pasteImgCounter));
                        imgBlock->imageItem()->setImageBlock(imgBlock);

                        if (MindMapNode::s_undoStack && scene()) {
                            MindMapNode::s_undoStack->push(new InsertBlockCommand(targetNode, imgBlock, insertIdx, scene()));
                        } else {
                            targetNode->addBlock(imgBlock, insertIdx);
                            imgBlock->imageItem()->setImageBlock(imgBlock);
                            targetNode->setSelectedBlock(imgBlock);
                            MindMapNode* root = targetNode->getRoot();
                            relayout(root);
                            // 【新增】粘贴图片后，自动调整文本块宽度与节点一致
                            targetNode->autoFitTextBlockWidths();
                            targetNode->calcNodeSize();
                            relayout(root);
                            if (scene()) scene()->update();
                        }
                        event->accept();
                        return;
                    }
                }
            }

            // 剪贴板非图片：粘贴子树（单节点时只选中一个目标，不再要求多选）
            auto* editingNode = MindMapNode::findEditingNode(scene());
            if (editingNode) break;
            if (!nodeClipboard.isEmpty()) {
                MindMapNode* targetNode = firstSelectedNode();
                if (targetNode) {
                    pasteMultiClipboardTo(targetNode);
                    event->accept();
                    return;
                }
            }
            break;
        }
        }
    }

    // 连线选中时的键盘操作（与节点选中互斥：此时没有节点被选中）。
    // 标签编辑框打开时整块跳过——那些按键属于编辑框（Delete 删字符、Enter 提交、Esc 取消）。
    if (m_selectedRelationship && MindMapRelationshipItem::isLive(m_selectedRelationship) &&
        !findLabelEditingRelationship() &&
        !MindMapNode::findEditingNode(scene()) && selectedNodeCount() == 0) {
        const int key = event->key();
        if (key == Qt::Key_Delete || key == Qt::Key_Backspace) {
            MindMapRelationshipItem* rel = m_selectedRelationship;
            setRelationshipSelection(nullptr);
            if (MindMapNode::s_undoStack) {
                MindMapNode::s_undoStack->push(new RemoveRelationshipCommand(rel, scene()));
            } else {
                if (MindMapNode* from = rel->fromNode()) {
                    if (MindMapNode* root = from->getRoot()) root->removeRelationship(rel);
                }
                delete rel;
            }
            event->accept();
            return;
        }
        if (key == Qt::Key_Return || key == Qt::Key_Enter || key == Qt::Key_F2 ||
            key == Qt::Key_Space) {
            // Space 与节点进入编辑的键一致（用户指定只加 Space）；
            // F2/Enter 保留一期行为。无标签时即新建标签进入编辑。
            m_selectedRelationship->startLabelEdit();
            event->accept();
            return;
        }
        if (key == Qt::Key_Escape && !event->modifiers()) {
            setRelationshipSelection(nullptr);
            event->accept();
            return;
        }
    }

    if (event->key() == Qt::Key_Tab || event->key() == Qt::Key_Backtab) {
        auto* editingNode = MindMapNode::findEditingNode(scene());
        if (editingNode) {
            bool shift = (event->key() == Qt::Key_Backtab) || (event->modifiers() & Qt::ShiftModifier);
            editingNode->handleEditTab(shift);
            if (!shift) emit guideEditingExitedByKey();
            event->accept();
            return;
        }
    }

    // ESC 不再结束节点编辑；节点编辑只由 Tab / Enter 结束（专注模式用 ESC 退出）。
    if (event->key() == Qt::Key_Escape && !event->modifiers()
        && findLabelEditingRelationship()) {
        finishRelationshipLabelEdit(false);
        event->accept();
        return;
    }

    if (selectedNodeCount() > 1 && !MindMapNode::findEditingNode(scene())) {
        if (event->key() == Qt::Key_Delete || event->key() == Qt::Key_Backspace) {
            deleteSelectedNodes();
            event->accept();
            return;
        }
        // 多选时方向键不做任何事：既不移动节点，也不触发节点导航。
        if (event->key() == Qt::Key_Left || event->key() == Qt::Key_Right ||
            event->key() == Qt::Key_Up || event->key() == Qt::Key_Down) {
            event->accept();
            return;
        }
        if (event->key() == Qt::Key_Return || event->key() == Qt::Key_Enter ||
            event->key() == Qt::Key_Tab || event->key() == Qt::Key_Backtab ||
            event->key() == Qt::Key_F2 || event->key() == Qt::Key_Space) {
            event->accept();
            return;
        }
    }

    if (s_navKeys.contains(event->key())) {
        auto* editingNode = MindMapNode::findEditingNode(scene());
        if (!editingNode) {
            const bool isArrowKey = event->key() == Qt::Key_Left || event->key() == Qt::Key_Right
                || event->key() == Qt::Key_Up || event->key() == Qt::Key_Down;
            // 只有单选时方向键才是节点导航；无选中时同样吞掉，避免退化成滚动视口。
            if (isArrowKey && selectedNodeCount() != 1) {
                event->accept();
                return;
            }
            for (auto* item : scene()->items()) {
                if (auto* node = dynamic_cast<MindMapNode*>(item)) {
                    if (node->isNodeSelected() && !node->isEditing()) {
                        const bool autoContinue = MindMapInteraction::autoEditOnSelectEnabled()
                            && MindMapInteraction::isPlainEnterOrTab(event->key(), event->modifiers());
                        node->handleKeyPress(event);
                        if (event->key() == Qt::Key_Tab) emit guideChildCreated();
                        if (event->key() == Qt::Key_Return || event->key() == Qt::Key_Enter) emit guideSiblingCreated();
                        if (event->key() == Qt::Key_Space) emit guideEditingStarted();
                        if (autoContinue) startEditingNewSelection(node);
                        event->accept();  // 【关键修复】阻止 Qt 默认焦点导航
                        return;
                    }
                }
            }
        }
    }

    QGraphicsView::keyPressEvent(event);
}

// 节点菜单常驻，不依赖“选中即编辑”开关；但节点处于编辑态时不出菜单，
// 把右键留给文本项自己的复制/剪切/粘贴菜单。
void MindMapView::showNodeContextMenu(const QPoint& globalPos) {
    const QVector<MindMapNode*> nodes = selectedNodes();
    bool canCopy = false;
    bool canModify = false;
    for (MindMapNode* node : nodes) {
        if (!node) continue;
        canCopy = true;
        if (node->parentNode()) canModify = true;
    }

    QMenu menu(this);
    menu.setStyleSheet(QStringLiteral(
        "QMenu { background-color: #ffffff; border: 1px solid #dadce0; border-radius: 8px; padding: 6px; }"
        "QMenu::item { padding: 8px 24px; border-radius: 4px; color: #3c4043; }"
        "QMenu::item:selected { background-color: #e8f0fe; color: #1a73e8; }"));
    QAction* copyAction = menu.addAction(QStringLiteral("复制"));
    QAction* cutAction = menu.addAction(QStringLiteral("剪切"));
    QAction* deleteAction = menu.addAction(QStringLiteral("删除"));
    copyAction->setObjectName(QStringLiteral("nodeMenuCopy"));
    cutAction->setObjectName(QStringLiteral("nodeMenuCut"));
    deleteAction->setObjectName(QStringLiteral("nodeMenuDelete"));
    copyAction->setEnabled(canCopy);
    cutAction->setEnabled(canModify);
    deleteAction->setEnabled(canModify);

    QAction* chosen = menu.exec(globalPos);
    if (chosen == copyAction) {
        copySelectionForClipboard();
    } else if (chosen == cutAction) {
        cutSelectionForClipboard();
    } else if (chosen == deleteAction) {
        deleteSelectedNodes();
    }
}

// 右键菜单：关系连线优先，其次是节点级菜单；图片/公式与编辑中的文本仍走基类
// 分发给图元自己的菜单。右键拖动平移后松手不弹菜单（m_rightDragReported 置位）。
void MindMapView::contextMenuEvent(QContextMenuEvent* event) {
    // 端点拖动被右键取消后紧跟的菜单事件：吞掉，不弹菜单。
    if (m_endpointDragRightCancel) {
        m_endpointDragRightCancel = false;
        event->ignore();
        return;
    }
    if (m_rightDragReported || m_linkMode || !scene()) {
        event->ignore();
        return;
    }
    const QPointF scenePos = mapToScene(event->pos());
    // 已选中连线：命中本体/标签/手柄热区都算点在连线上。
    // 端点手柄落在节点边框上，relationshipAt 会让节点优先，须单独测手柄。
    if (m_selectedRelationship && MindMapRelationshipItem::isLive(m_selectedRelationship)) {
        MindMapRelationshipItem* rel = m_selectedRelationship;
        const bool onRel = relationshipAt(scenePos) == rel
            || rel->hitTestLabel(scenePos)
            || rel->hitTestBendHandle(0, scenePos) || rel->hitTestBendHandle(1, scenePos)
            || rel->hitTestEndpointHandle(0, scenePos) || rel->hitTestEndpointHandle(1, scenePos);
        if (onRel) {
            showRelationshipContextMenu(event->globalPos());
            event->accept();
            return;
        }
    }
    // 未选中任何连线：右键点在连线上 → 先选中再弹菜单。
    if (auto* rel = relationshipAt(scenePos)) {
        setRelationshipSelection(rel);
        showRelationshipContextMenu(event->globalPos());
        event->accept();
        return;
    }
    // 节点右键：目标节点处于编辑态时不弹出节点菜单，留给文本项自己的菜单。
    QGraphicsItem* topItem = itemAt(event->pos());
    if (topItem) {
        const bool onMedia = dynamic_cast<MindMapImageItem*>(topItem)
            || dynamic_cast<FormulaPixmapItem*>(topItem);
        MindMapNode* targetNode = nullptr;
        if (!onMedia) {
            for (QGraphicsItem* item = topItem; item; item = item->parentItem()) {
                if ((targetNode = dynamic_cast<MindMapNode*>(item))) break;
            }
        }
        if (targetNode) {
            if (targetNode->isEditing()) {
                QGraphicsView::contextMenuEvent(event);
                return;
            }
            MindMapNode* editingNode = MindMapNode::findEditingNode(scene());
            if (editingNode && editingNode != targetNode) {
                // 另一个节点正在编辑：先提交它（finishEdit 内部丢弃未提交预编辑），
                // 再单独选中右键目标，最后弹节点菜单。目标不进入编辑。
                editingNode->finishEdit(false);
                clearNodeSelection();
                targetNode->setNodeSelected(true);
            } else if (!targetNode->isNodeSelected()) {
                clearNodeSelection();
                targetNode->setNodeSelected(true);
            }
            showNodeContextMenu(event->globalPos());
            event->accept();
            return;
        }
    }

    // 其余情况必须交回基类：QGraphicsView::contextMenuEvent 才会把视图级的
    // QContextMenuEvent 翻译成 QGraphicsSceneContextMenuEvent 派发给场景图元，
    // 图片(MindMapImageItem)与公式(FormulaPixmapItem)的右键菜单都依赖这一步。
    // 若在这里直接 ignore()，图元的 contextMenuEvent 永远不会被调用。
    QGraphicsView::contextMenuEvent(event);
}

void MindMapView::resizeEvent(QResizeEvent* event) {
    QGraphicsView::resizeEvent(event);
    updateMiniMapGeometry();
    if (m_miniMap && m_miniMap->isVisible()) {
        m_miniMap->update();
    }
}

bool MindMapView::focusNextPrevChild(bool next) {
    // 【修复】Tab键被Qt焦点导航系统拦截的问题
    // 当没有编辑节点时，Tab应创建子节点而不是切换焦点
    auto* editingNode = MindMapNode::findEditingNode(scene());
    if (editingNode) {
        // 编辑状态下，让Qt处理Tab（插入制表符或结束编辑）
        return QGraphicsView::focusNextPrevChild(next);
    }

    if (selectedNodeCount() > 1) {
        return true;
    }

    // 非编辑状态：查找选中节点并创建子节点
    for (auto* item : scene()->items()) {
        if (auto* node = dynamic_cast<MindMapNode*>(item)) {
            if (node->isNodeSelected() && !node->isEditing()) {
                // 模拟Tab键按下，触发创建子节点
                QKeyEvent tabEvent(QEvent::KeyPress, Qt::Key_Tab, Qt::NoModifier);
                node->handleKeyPress(&tabEvent);
                emit guideChildCreated();
                if (MindMapInteraction::autoEditOnSelectEnabled()) {
                    startEditingNewSelection(node);
                }
                return true;  // 返回true阻止默认焦点导航
            }
        }
    }

    // 没有选中节点时，执行默认的焦点导航
    return QGraphicsView::focusNextPrevChild(next);
}
