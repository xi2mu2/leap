#pragma once

#include "MindMapHoverTracker.h"
#include "CanvasBackground.h"
#include <QGraphicsView>
#include <QPixmap>
#include <QList>
#include <QSet>
#include <QLineF>
#include <QMap>
#include <QVector>

class QGraphicsScene;
class QPushButton;
class QTimer;
class MindMapNode;
class MindMapMiniMap;
class MindMapSummaryItem;
class MindMapRelationshipItem;
class QGraphicsRectItem;
class QParallelAnimationGroup;

// 自定义思维导图视图
class MindMapView : public QGraphicsView {
    Q_OBJECT
public:
    explicit MindMapView(QGraphicsScene* scene, QWidget* parent = nullptr);
    ~MindMapView() override;

    void setCurrentFilePath(const QString& path) { m_currentFilePath = path; }
    QString currentFilePath() const { return m_currentFilePath; }

    void ensureSceneRectContains();
    void ensureNodeVisible(MindMapNode* node, qreal margin = 50);
    // 重排整棵树，同时把内容钉在屏幕原位（滚动补偿）。
    // 收尾编辑、撤销/重做、宽度拖拽等「结构性重排」必须走这里：
    // layoutTree() 会把根节点放回规范原点，直接重排会让画面整体位移。
    void relayoutKeepingViewport(MindMapNode* root);
    // 仅当节点超出编辑安全区时调整视野；安全区内保持当前视野。
    void ensureNodeInEditSafeZone(MindMapNode* node, qreal horizontalMargin = 120,
                                  qreal verticalMargin = 80);

    void setInsertImageButton(QPushButton* btn) { m_insertImgBtn = btn; }
    void updateInsertImageButtonState();
    void notifyGuideEditingExitedByKey();
    // 小地图"传送"：把视口中心移到 sceneCenter。animated 为真走平滑过渡，
    // 为假直接改滚动条（拖拽跟踪要跟手）。只改视野，不动缩放与选中。
    void panToSceneCenter(const QPointF& sceneCenter, bool animated);
    // 按 QSettings 里的 minimapMode 重新应用小地图的显示方式。
    void reloadMiniMapSettings();
    // 画布背景：默认背景走 backgroundBrush；图片背景固定在视口上，不随视野移动。
    void setCanvasBackground(const CanvasBackground& background);
    const CanvasBackground& canvasBackground() const { return m_canvasBackground; }
    void invalidateBackgroundCache();
    // 专注模式：临时隐藏小地图，不改保存的 minimapMode；解除后按设置恢复。
    void setMiniMapSuppressed(bool suppressed);
    bool isMiniMapSuppressed() const { return m_miniMapSuppressed; }
    // 当前视图是否有自己的 ESC 处理（连线模式/端点拖动/关系标签编辑/连线选中）。
    // 主窗口用它决定专注模式的 ESC 是交给视图还是退出专注模式。
    bool hasLocalEscapeHandler() const;
    // 小地图尺寸百分比（100 = 默认）。给插件接口用，宿主会负责持久化。
    int miniMapSizePercent() const;
    void setMiniMapSizePercent(int percent);
    // 缩放百分比（100 = 原始大小）。
    int zoomPercent() const;
    void setZoomPercent(int percent);
    // 缩放到适应窗口，供插件视图控制接口使用。
    void fitToWindow();
    // 清理场景前释放所有交互态，避免鼠标事件继续持有已删除节点指针。
    void resetForSceneChange();
    // 切换画布前收尾视图交互态：清除拖拽/框选/连线模式与预览/概要边界拖拽与悬停/
    // 关系线的标签、弯度、端点拖动等瞬态引用；保留缩放、滚动位置、节点选中与撤销栈。
    // 与 resetForSceneChange() 不同，它不会清掉任何场景内容，也不重置视野。
    void endInteractionForCanvasSwitch();
    // 某个节点即将被销毁时调用：把这个节点从视图的所有交互态里摘掉。
    // 概要功能引入了几条「视图 -> 图元」的反向裸指针（作用框边界拖拽、作用框悬停），
    // 撤销/删除/清场景都可能把节点连同作用框一起销毁，必须在这里统一失联。
    void forgetNode(MindMapNode* node);
    // 某个作用框图元即将被销毁时调用（场景批量 clear 时用）。
    void forgetSummaryItem(MindMapSummaryItem* item);
    // 某条关系连线即将被销毁时调用：把它从视图的选中/拖动等交互态里摘掉。
    void forgetRelationshipItem(MindMapRelationshipItem* item);

    // ===== 图元析构/摘出场景时的无条件失联通知 =====
    // forgetXxx() 依赖「图元还在场景里」才能通过 scene()->views() 找到视图，
    // 但连线被 prune 出场景（removeItem，未 delete）之后 scene() 就是 nullptr，
    // 命令析构再 delete 时就再也通知不到视图 —— 视图留下的裸指针会在下一次
    // 鼠标事件里被 dynamic_cast / 解引用，直接闪退（0xc0000005 in __dynamic_cast）。
    // 因此这里额外维护一张「存活视图表」，图元自身析构时无条件遍历通知，
    // 不依赖它当时还在不在场景里。摘出场景的路径也应主动调用一次。
    static void notifySummaryItemGoingAway(MindMapSummaryItem* item);
    static void notifyRelationshipItemGoingAway(MindMapRelationshipItem* item);
    // 节点同理：删除命令会先把子树 removeItem 出场景再在析构里 delete，
    // 那一刻 scene() 已是空指针，靠 scene()->views() 找不到视图，
    // m_draggedNode / m_summaryBoundaryNode 等就会被留在视图里。
    static void notifyNodeGoingAway(MindMapNode* node);
    int selectedNodeCount() const;
    void clearNodeSelection(MindMapNode* exceptNode = nullptr);
    QVector<MindMapNode*> selectedNodes() const;

    // ===== 关系连线（XMind 式跨分支连线）=====

    // 节点选中状态变化时由 MindMapNode::setNodeSelected 通知到这里；
    // 视图用零延时定时器把一次交互里的多次变化合并成一次信号。
    void notifyNodeSelectionChanged();
    // 连线模式：从 fromNode 出发，等用户点击目标节点后建一条单向箭头连线。
    void startLinkMode(MindMapNode* fromNode);
    void cancelLinkMode();
    bool isInLinkMode() const { return m_linkMode; }
    // 选中恰好两个节点时调用：直接建一条双向箭头连线。
    MindMapRelationshipItem* createRelationshipFromSelection();
    // 当前选中的连线（没有则返回 nullptr）。
    MindMapRelationshipItem* selectedRelationship() const { return m_selectedRelationship; }
    // 提交/放弃正在进行的连线标签编辑（编辑框回车/失焦/取消时调用）。
    void finishRelationshipLabelEdit(bool accept);

signals:
    void saveRequested();
    void openRequested();
    void newRequested();
    void zoomChanged();           // 【优化】缩放变化时发出信号
    void editStateChanged(bool isEditing);  // 【优化】编辑状态变化
    void guideNodeSelected();
    void guideChildCreated();
    void guideSiblingCreated();
    void guideEditingStarted();
    void guideEditingExitedByKey();
    void guideViewportDragged();
    // 节点选中集合发生变化（合并防抖后）。MainWindow 用它刷新连线按钮的可用态。
    void nodeSelectionChanged();

protected:
    void paintEvent(QPaintEvent* event) override;
    void drawBackground(QPainter* painter, const QRectF& rect) override;
    void wheelEvent(QWheelEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseDoubleClickEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;
    void keyPressEvent(QKeyEvent* event) override;
    bool event(QEvent* event) override;
    void contextMenuEvent(QContextMenuEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;
    bool focusNextPrevChild(bool next) override;

private:
    void rebuildBackgroundCache();

    bool m_dragging;
    QPoint m_lastPos;
    QPoint m_rightDragStartPos;
    bool m_rightDragReported = false;
    QString m_currentFilePath;
    QPushButton* m_insertImgBtn = nullptr;
    MindMapMiniMap* m_miniMap = nullptr;
    MindMapHoverTracker m_hoverTracker;
    QRectF m_hoverQueryRect;
    QList<QGraphicsItem*> m_hoverQueryItems;
    bool m_hasHoverQueryCache = false;
    bool m_hoverQueryCacheDirty = false;
    bool m_miniMapUpdatePending = false;
    bool m_miniMapSuppressed = false;
    // 每张画布各自的背景（默认或图片）与按视口尺寸缓存的已适配位图。
    CanvasBackground m_canvasBackground;
    QPixmap m_backgroundCache;
    QSize m_backgroundCacheViewport;
    qreal m_backgroundCacheDpr = 0.0;
    // 图片背景要求整视口重绘：否则 Qt 滚动时直接平移已画好的视口内容，背景会跟着移动。
    QGraphicsView::ViewportUpdateMode m_defaultViewportUpdateMode = QGraphicsView::SmartViewportUpdate;
    bool m_backgroundForcesFullViewport = false;
    QParallelAnimationGroup* m_viewportAnimation = nullptr;
    static const QSet<int> s_navKeys;

    bool m_isDraggingNode = false;
    MindMapNode* m_draggedNode = nullptr;
    MindMapNode* m_dropTargetNode = nullptr;
    int m_dropInsertIndex = -1;
    QPointF m_dragStartPos;
    QGraphicsItem* m_dropIndicator = nullptr;
    QGraphicsPathItem* m_dragProxy = nullptr;

    // 【新增】节点宽度拖拽调整状态
    bool m_isResizingNode = false;
    MindMapNode* m_resizingNode = nullptr;
    int m_resizeEdge = 0;  // 0=None, 1=Left, 2=Right
    QPointF m_resizeStartPos;
    qreal m_resizeStartWidth = 0;
    // 【新增】记录拖动开始时节点中心在视野中的位置，用于重新布局后恢复视野
    QPoint m_resizeViewportCenterPos;

    bool m_dragCandidate = false;
    QPoint m_dragCandidateStartViewportPos;
    MindMapNode* m_clickCandidateNode = nullptr;
    // 选中即编辑模式的独立点击候选：按下时只记录，松开时才验证是否进入编辑。
    // 不复用 m_dragCandidate，后者只覆盖有父节点的普通子节点。
    MindMapNode* m_autoEditClickCandidate = nullptr;
    QPoint m_autoEditClickStartPos;
    bool m_isRubberSelecting = false;
    QPointF m_rubberBandStart;
    QGraphicsRectItem* m_rubberBandItem = nullptr;
    bool m_isDraggingSelection = false;
    QVector<MindMapNode*> m_multiDragNodes;
    QVector<QPointF> m_multiDragStartPositions;


    void updateDropIndicator();
    void resetDragState();

    // ===== 选中即编辑 =====
    void recordAutoEditClickCandidate(MindMapNode* node, const QPoint& pressViewportPos);
    void maybeAutoEditAfterClick(const QPoint& releaseViewportPos);
    void startEditingNewSelection(MindMapNode* previousNode);

    // ===== 节点右键菜单 / 共享剪贴板动作 =====
    bool copySelectionForClipboard();
    bool cutSelectionForClipboard();
    void showNodeContextMenu(const QPoint& globalPos);

    void updateRubberBandSelection(const QRectF& selectionRect);
    bool hasSelectedAncestor(MindMapNode* node, const QVector<MindMapNode*>& nodes) const;
    QVector<MindMapNode*> selectedRootNodes() const;
    void copySelectedNodesToClipboard();
    void pasteMultiClipboardTo(MindMapNode* targetNode);
    MindMapNode* firstSelectedNode() const;
    void deleteSelectedNodes();

    // ===== 概要节点 =====

public:
    // 当前选中状态是否允许创建一个新的概要节点。
    // 判据：选中根的父节点互不相同、含概要节点、或有区间完全相同的已有概要时返回 false。
    bool canCreateSummary() const;
    // 按当前选中状态创建概要节点（内部会做同样的校验，失败时返回 nullptr）。
    MindMapNode* createSummaryFromSelection();

private:
    // 把 sceneY 落到父节点某个兄弟节点的下标上（用于拖动作用框上下边）。
    int summaryBoundaryIndexAt(MindMapNode* parent, qreal sceneY) const;
    // 拖动作用框上下边时的实时刷新（只重算这条概要的几何，不触发整树重排）。
    void updateSummaryBoundaryDrag(const QPointF& scenePos);
    void cancelSummaryBoundaryDrag();

    MindMapNode* m_summaryBoundaryNode = nullptr;
    int m_summaryBoundaryEdge = 0;  // 0=无，1=上边，2=下边
    int m_summaryBoundaryStartFirst = -1;
    int m_summaryBoundaryStartLast = -1;
    // 鼠标当前悬浮其边界的作用框（用来把作用框显示成虚线）。
    MindMapSummaryItem* m_hoveredCoverItem = nullptr;
    void updateSummaryCoverHover(const QPoint& viewportPos);

    // ===== 关系连线交互态 =====
    // 连线模式：从 m_linkFromNode 出发等用户点目标；期间画虚线预览。
    bool m_linkMode = false;
    MindMapNode* m_linkFromNode = nullptr;
    QGraphicsPathItem* m_linkPreviewItem = nullptr;
    // 连线模式刚完成的那次点击会紧跟一次双击事件，用它吞掉，避免误开节点编辑。
    bool m_linkJustCompleted = false;
    // 当前选中的连线（与节点选中互斥）。
    MindMapRelationshipItem* m_selectedRelationship = nullptr;
    // 标签拖动：按住标签沿曲线滑动，松手压成一步撤销。
    MindMapRelationshipItem* m_labelDragRelationship = nullptr;
    bool m_labelDragMoved = false;
    qreal m_labelDragStartT = 0.5;
    QPointF m_labelDragStartScenePos;
    // 弯度手柄拖动：超过阈值才真正开始；拖动即从任意状态转定制。
    MindMapRelationshipItem* m_bendDragRelationship = nullptr;
    int m_bendDragIndex = 0;          // 0=H1（1/3 处），1=H2（2/3 处）
    bool m_bendDragMoved = false;
    bool m_bendDragWasAuto = true;    // 拖前是否自动模式（undo 据此回退）
    bool m_bendDragWasDefaultArc = false;  // 拖前是否默认弧（undo 回弧形）
    QPointF m_bendDragStartScenePos;
    QPointF m_bendDragOldPos;         // 拖前手柄位置（定制模式下记录）
    // 端点手柄拖动（钉端点/改挂）：端点实时贴着鼠标沿节点边框滑动，
    // 鼠标移到其他节点上方时端点换到那个节点的边框上（预览改挂），
    // 松手即定稿（改挂或钉在自己边框的松手位置）。
    MindMapRelationshipItem* m_endpointDragRelationship = nullptr;
    bool m_endpointDragFromEnd = true;       // true=拖 from 端点，false=to 端点
    MindMapNode* m_endpointDragOrigNode = nullptr;   // 拖前节点（取消时恢复）
    bool m_endpointDragOrigPinned = false;   // 拖前固定状态
    qreal m_endpointDragOrigAngle = 0.0;     // 拖前角度
    QPointF m_endpointDragStartScenePos;      // 阈值判定起点
    QPointF m_endpointDragLastDir;            // 上一帧有效方向（鼠标压中心时沿用）
    bool m_endpointDragHadDir = false;
    bool m_endpointDragMoved = false;        // 超过 startDragDistance 才算真拖
    // 右键取消拖动后紧跟的 contextMenuEvent 要吞掉（防误弹右键菜单）。
    bool m_endpointDragRightCancel = false;
    // 节点选中变化通知的合并定时器（零延时，一次交互只发一次信号）。
    QTimer* m_selectionNotifyTimer = nullptr;

    // 命中测试：scenePos 处的连线（不含被节点/概要盖住的位置；点到标签编辑框时返回 nullptr）。
    MindMapRelationshipItem* relationshipAt(const QPointF& scenePos) const;
    // 当前正在编辑标签的连线（同一时刻最多一条；没有则返回 nullptr）。
    MindMapRelationshipItem* findLabelEditingRelationship() const;
    // a、b 之间是否已有连线（不分方向）；exclude 用于拖端点时排除自身。
    MindMapRelationshipItem* relationshipBetween(MindMapNode* a, MindMapNode* b,
                                                 const MindMapRelationshipItem* exclude = nullptr) const;
    // 选中一条连线（同时清掉节点选中）；传 nullptr 表示只清空。
    void setRelationshipSelection(MindMapRelationshipItem* rel);
    // 连线模式里按下鼠标：点节点建线、点空白取消。
    void handleLinkModePress(const QPointF& scenePos);
    // 光标附近的图元集合（带查询缓存）。
    const QList<QGraphicsItem*>& nearbyItemsAt(const QPointF& scenePos);
    // 刷新节点的悬停态（虚线外框、折叠指示器都读它）。
    void updateNodeHoverState(const QPointF& scenePos);
    // 刷新连线模式的虚线预览（从起点锚点到鼠标处）。
    void updateLinkPreview(const QPointF& scenePos);
    // 端点拖动：把端点贴到鼠标与当前节点中心连线的边框交点上
    // （悬停其他节点时切换目标节点）。
    void updateEndpointDrag(const QPointF& scenePos);
    // 取消端点拖动：恢复拖前状态（Esc/右键/重复对）。
    void cancelEndpointDrag();
    // 选中连线右键菜单（箭头方向/编辑标签/重置弯度/删除）。
    void showRelationshipContextMenu(const QPoint& globalPos);
    // 提交任何打开中的连线标签编辑（点击别处时先收尾再处理新的交互）。
    void commitAnyRelationshipLabelEdit();
    // 零延时定时器回调：互斥清理 + 发 nodeSelectionChanged。
    void flushSelectionNotification();

    void resetStateForSceneChange();
    void updateMiniMapGeometry();
    void showMiniMapForViewportChange();
    void scheduleMiniMapForViewportChange();
    void invalidateHoverQueryCache();
    void animateViewportTo(int horizontalValue, int verticalValue);
    void stopViewportAnimation();




};


