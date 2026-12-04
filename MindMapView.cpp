#include "MindMapView.h"
#include "MindMapMiniMap.h"
#include <algorithm>
#include "MindMapNode.h"
#include "MindMapImageItem.h"
#include "MindMapSummaryItem.h"
#include "MindMapBlock.h"
#include "MindMapCommands.h"
#include "MindMapIO.h"
#include "MindMapHoverGeometry.h"
#include "MindMapHoverTracker.h"
#include "MindMapSceneRect.h"
#include "PerformanceMetrics.h"
#include <QGraphicsScene>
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
#include <QVector>
#include <limits>

static QJsonArray s_multiClipboardData;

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
    const QString viewportUpdateMode = qEnvironmentVariable("LEAP_VIEWPORT_UPDATE_MODE").trimmed().toLower();
    if (viewportUpdateMode == QStringLiteral("minimal")) {
        setViewportUpdateMode(QGraphicsView::MinimalViewportUpdate);
    } else if (viewportUpdateMode == QStringLiteral("bounding")) {
        setViewportUpdateMode(QGraphicsView::BoundingRectViewportUpdate);
    } else if (viewportUpdateMode == QStringLiteral("smart")) {
        setViewportUpdateMode(QGraphicsView::SmartViewportUpdate);
    } else if (viewportUpdateMode == QStringLiteral("full")) {
        setViewportUpdateMode(QGraphicsView::FullViewportUpdate);
    } else {
        setViewportUpdateMode(QGraphicsView::SmartViewportUpdate);
    }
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
}

void MindMapView::resetForSceneChange() {
    resetStateForSceneChange();
}

void MindMapView::forgetNode(MindMapNode* node) {
    if (!node) return;
    // 该节点已进入析构流程：凡是本视图为它保留的交互态都要就地作废，
    // 否则后续的 mouseMove / mouseRelease / undo 会继续解引用它。
    if (m_summaryBoundaryNode == node) {
        cancelSummaryBoundaryDrag();
    }
    if (m_clickCandidateNode == node) {
        m_clickCandidateNode = nullptr;
        m_dragCandidate = false;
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
    // 框选矩形/拖拽指示器里不会存节点指针，无需处理。
}

void MindMapView::forgetSummaryItem(MindMapSummaryItem* item) {
    if (!item) return;
    if (m_hoveredCoverItem == item) {
        m_hoveredCoverItem = nullptr;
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

void MindMapView::copySelectedNodesToClipboard() {
    QVector<MindMapNode*> nodes = selectedRootNodes();
    if (nodes.isEmpty()) return;

    s_multiClipboardData = QJsonArray();
    int index = 1;
    for (MindMapNode* node : nodes) {
        if (!node || node->isEditing()) continue;
        s_multiClipboardData.append(MindMapIO::serialize(node, QStringLiteral("clipboard_%1").arg(index++)));
    }

    if (!s_multiClipboardData.isEmpty()) {
        MindMapNode::s_clipboardData = QJsonObject();
        MindMapNode::s_hasClipboard = false;
    }
}

void MindMapView::pasteMultiClipboardTo(MindMapNode* targetNode) {
    if (!targetNode || s_multiClipboardData.isEmpty() || !scene()) return;

    if (MindMapNode::s_undoStack) {
        MindMapNode::s_undoStack->beginMacro(QStringLiteral("粘贴多个节点"));
    }

    QVector<MindMapNode*> pastedNodes;
    for (const QJsonValue& value : s_multiClipboardData) {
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

    if (MindMapNode::s_undoStack) {
        MindMapNode::s_undoStack->endMacro();
    } else {
        MindMapNode* root = targetNode->getRoot();
        relayout(root);
        scene()->update();
    }

    if (!pastedNodes.isEmpty()) {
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
    if (displayMode == MindMapMiniMap::DisplayMode::Always) {
        updateMiniMapGeometry();
        m_miniMap->raise();
    }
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

void MindMapView::mousePressEvent(QMouseEvent* event) {
    frameLog().noteInput();
    stopViewportAnimation();
    invalidateHoverQueryCache();
    if (event->button() == Qt::LeftButton &&
        (m_dragCandidate || m_isDraggingNode || m_isResizingNode || m_isRubberSelecting)) {
        resetDragState();
        m_isResizingNode = false;
        m_resizingNode = nullptr;
        m_resizeEdge = 0;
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
    QGraphicsView::mousePressEvent(event);
}

void MindMapView::mouseDoubleClickEvent(QMouseEvent* event) {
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
    }
    QGraphicsView::mouseDoubleClickEvent(event);
}

void MindMapView::mouseMoveEvent(QMouseEvent* event) {
    frameLog().noteInput();
    PerformanceMetrics::ScopedTimer timer(PerformanceMetrics::Stage::MouseMove);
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
    const qreal hoverHorizontalReach = MindMapNode::INDICATOR_HIT_RADIUS + 1.0;
    const qreal hoverRightReach = MindMapNode::H_GAP / 2 + 1.0;
    const qreal hoverVerticalReach = MindMapNode::INDICATOR_HIT_RADIUS + 1.0;
    // 查询区域带缓冲，鼠标在附近小范围移动时复用结果，避免每个
    // 高频 mouseMove 都重新触发 QGraphicsScene 的项目查询。
    const QRectF queryRect = MindMapHoverGeometry::candidateSearchRect(
        hoverScenePos, hoverRightReach * 4.0, hoverHorizontalReach * 4.0,
        hoverVerticalReach * 4.0);
    if (!m_hasHoverQueryCache || m_hoverQueryCacheDirty ||
        !m_hoverQueryRect.contains(hoverScenePos)) {
        PerformanceMetrics::ScopedTimer queryTimer(PerformanceMetrics::Stage::HoverQuery);
        m_hoverQueryItems = scene()->items(queryRect, Qt::IntersectsItemBoundingRect);
        m_hoverQueryRect = queryRect;
        m_hasHoverQueryCache = true;
        m_hoverQueryCacheDirty = false;
    }
    const QList<QGraphicsItem*>& nearbyItems = m_hoverQueryItems;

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

    {
        PerformanceMetrics::ScopedTimer stateTimer(PerformanceMetrics::Stage::HoverStateUpdate);
        m_hoverTracker.update(scene(), hoverScenePos, nearbyItems);
    }
    QGraphicsView::mouseMoveEvent(event);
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
        event->accept();
        return;
    }

    // 非候选状态下的release，重置双击记录
    QGraphicsView::mouseReleaseEvent(event);
}

void MindMapView::keyPressEvent(QKeyEvent* event) {
    frameLog().noteInput();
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
            if (selectedNodeCount() > 1) {
                copySelectedNodesToClipboard();
                event->accept();
                return;
            }
            for (auto* item : scene()->items()) {
                if (auto* node = dynamic_cast<MindMapNode*>(item)) {
                    if (node->isNodeSelected() && !node->isEditing()) {
                        MindMapNode::s_clipboardData = MindMapIO::serialize(node, "clipboard");
                        MindMapNode::s_hasClipboard = true;
                        event->accept();
                        return;
                    }
                }
            }
            break;
        }
        case Qt::Key_X: {
            auto* editingNode = MindMapNode::findEditingNode(scene());
            if (editingNode) break;
            if (selectedNodeCount() > 1) {
                copySelectedNodesToClipboard();
                deleteSelectedNodes();
                event->accept();
                return;
            }
            for (auto* item : scene()->items()) {
                if (auto* node = dynamic_cast<MindMapNode*>(item)) {
                    if (node->isNodeSelected() && !node->isEditing()) {
                        MindMapNode::s_clipboardData = MindMapIO::serialize(node, "clipboard");
                        MindMapNode::s_hasClipboard = true;
                        if (node->parentNode() && MindMapNode::s_undoStack && scene()) {
                            MindMapNode::s_undoStack->push(new RemoveNodeCommand(node, scene()));
                            event->accept();
                            return;
                        }
                        break;
                    }
                }
            }
            break;
        }
        case Qt::Key_V: {
            if (selectedNodeCount() > 1 && !MindMapNode::findEditingNode(scene())) {
                MindMapNode* targetNode = firstSelectedNode();
                if (targetNode && !s_multiClipboardData.isEmpty()) {
                    pasteMultiClipboardTo(targetNode);
                }
                event->accept();
                return;
            }
            // 优先检测剪贴板图片：粘贴到当前选中/编辑节点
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

            // 剪贴板非图片：粘贴子树
            auto* editingNode = MindMapNode::findEditingNode(scene());
            if (editingNode) break;
            if (!s_multiClipboardData.isEmpty()) {
                MindMapNode* targetNode = firstSelectedNode();
                if (targetNode) {
                    pasteMultiClipboardTo(targetNode);
                    event->accept();
                    return;
                }
            }
            if (!MindMapNode::s_hasClipboard || MindMapNode::s_clipboardData.isEmpty()) break;
            for (auto* item : scene()->items()) {
                if (auto* node = dynamic_cast<MindMapNode*>(item)) {
                    if (node->isNodeSelected() && !node->isEditing()) {
                        MindMapNode* cloned = MindMapIO::deserialize(MindMapNode::s_clipboardData, nullptr);
                        if (!cloned) break;
                        if (MindMapNode::s_undoStack && scene()) {
                            MindMapNode::s_undoStack->push(new PasteSubtreeCommand(node, cloned, scene()));
                        } else {
                            node->addChild(cloned);
                            if (scene() && !cloned->scene()) scene()->addItem(cloned);
                            for (auto* child : cloned->childNodes()) {
                                if (scene() && !child->scene()) scene()->addItem(child);
                            }
                            MindMapNode* root = node->getRoot();
                            relayout(root);
                            if (scene()) scene()->update();
                            if (!scene()->views().isEmpty()) {
                                if (auto* view = dynamic_cast<MindMapView*>(scene()->views().first())) {
                                    view->ensureSceneRectContains();
                                    view->ensureNodeVisible(cloned);
                                }
                            }
                        }
                        event->accept();
                        return;
                    }
                }
            }
            break;
        }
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

    if (event->key() == Qt::Key_Escape && !event->modifiers()) {
        auto* editingNode = MindMapNode::findEditingNode(scene());
        if (editingNode) {
            editingNode->finishEdit();
            return;
        }
    }

    if (selectedNodeCount() > 1 && !MindMapNode::findEditingNode(scene())) {
        if (event->key() == Qt::Key_Delete || event->key() == Qt::Key_Backspace) {
            deleteSelectedNodes();
            event->accept();
            return;
        }
        if (event->key() == Qt::Key_Left || event->key() == Qt::Key_Right ||
            event->key() == Qt::Key_Up || event->key() == Qt::Key_Down) {
            const qreal step = (event->modifiers() & Qt::ShiftModifier) ? 24.0 : 8.0;
            QPointF delta;
            if (event->key() == Qt::Key_Left) delta.setX(-step);
            if (event->key() == Qt::Key_Right) delta.setX(step);
            if (event->key() == Qt::Key_Up) delta.setY(-step);
            if (event->key() == Qt::Key_Down) delta.setY(step);

            QVector<MindMapNode*> nodes = selectedNodes();
            QVector<QPointF> oldPositions;
            QVector<QPointF> newPositions;
            for (MindMapNode* node : nodes) {
                oldPositions.append(node->pos());
                newPositions.append(node->pos() + delta);
            }
            if (MindMapNode::s_undoStack && scene()) {
                MindMapNode::s_undoStack->push(new MultiMoveCommand(nodes, oldPositions, newPositions, scene()));
            } else {
                for (int i = 0; i < nodes.size(); ++i) {
                    nodes[i]->setPos(newPositions[i]);
                }
                if (scene()) scene()->update();
            }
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
            for (auto* item : scene()->items()) {
                if (auto* node = dynamic_cast<MindMapNode*>(item)) {
                    if (node->isNodeSelected() && !node->isEditing()) {
                        node->handleKeyPress(event);
                        if (event->key() == Qt::Key_Tab) emit guideChildCreated();
                        if (event->key() == Qt::Key_Return || event->key() == Qt::Key_Enter) emit guideSiblingCreated();
                        if (event->key() == Qt::Key_Space) emit guideEditingStarted();
                        event->accept();  // 【关键修复】阻止 Qt 默认焦点导航
                        return;
                    }
                }
            }
        }
    }

    QGraphicsView::keyPressEvent(event);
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
                return true;  // 返回true阻止默认焦点导航
            }
        }
    }

    // 没有选中节点时，执行默认的焦点导航
    return QGraphicsView::focusNextPrevChild(next);
}
