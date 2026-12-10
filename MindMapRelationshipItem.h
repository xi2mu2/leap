#pragma once

#include <QGraphicsItem>
#include <QPainterPath>

class MindMapNode;
class MindMapView;
struct MindMapStyle;
class RelationshipLabelEditor;

// ============================================================
// MindMapRelationshipItem - XMind 式「连线/关系」图元
//
// 连接两个任意节点的三次贝塞尔曲线，可带单向/双向箭头与沿线标签。
// 与 MindMapSummaryItem 同一模式：
//   · 纯绘制图元，不接收任何鼠标/键盘事件，交互（选中、拖标签、
//     双击编辑）全部由 MindMapView 统一驱动；
//   · 由根节点持有（连线可跨任意分支，根是公共祖先）；
//   · 几何在每次布局定稿后由 MindMapNode::updateAllEdges() 末尾刷新；
//   · 静态存活登记表 isLive()，视图/命令持有裸指针前先问一句防悬空。
// ============================================================

class MindMapRelationshipItem : public QGraphicsItem {
public:
    explicit MindMapRelationshipItem(MindMapNode* fromNode, MindMapNode* toNode);
    ~MindMapRelationshipItem() override;

    // 存活登记：视图/命令解引用前用 isLive() 防悬空（同 MindMapSummaryItem）。
    static bool isLive(const MindMapRelationshipItem* item);

    // ===== 端点 =====
    MindMapNode* fromNode() const { return m_fromNode; }
    MindMapNode* toNode() const { return m_toNode; }
    // 节点侧清理时调用，断开端点指针。
    void detachNodes();
    // 拖端点改挂（命令 redo/undo 用；视图先做重复与自环检查）。
    void setFromNode(MindMapNode* node);
    void setToNode(MindMapNode* node);

    // ===== 端点固定（钉在节点边框上） =====
    // 自动（默认）：锚点 = 两节点中心连线与各自边框的交点；
    // 固定：锚点 = 从节点中心沿 angle 弧度方向的射线与边框的交点，
    // 节点移动/缩放时锚点自动跟随边框（角度是节点本地的）。
    // 拖端点手柄松手即固定；右键菜单「重置端点位置」回自动。
    bool isFromPinned() const { return m_fromPinned; }
    bool isToPinned() const { return m_toPinned; }
    qreal fromAngle() const { return m_fromAngle; }
    qreal toAngle() const { return m_toAngle; }
    void setFromPinned(bool pinned, qreal angle);
    void setToPinned(bool pinned, qreal angle);
    // 两端一起回自动（右键菜单「重置端点位置」）。
    void resetEndpointPins();
    // 新建连线的默认样式（连线模式点击 / 选中两节点两条创建路径统一）：
    // 两端都固定钉在正右（各节点 x 最右、y 中点，不随目标方位旋转），
    // 弯度转手动并整体向两中心连线的同一侧弓一个对称的浅弧
    // （两柄沿垂直方向各偏移，偏移量随距离成比例，见 DEFAULT_BEND_*）。
    // 两条路径在图元创建后立即调用；AddRelationshipCommand 构造里
    // 调用一次即可覆盖 undo 删除后 redo 重建的场景（图元由命令持有，
    // redo 只是重新挂回根，样式状态一直保留在图元上）。
    void applyDefaultStyle();

    // ===== 箭头方向 =====
    // 单向（from→to）：arrowAtTo=true、arrowAtFrom=false；
    // 双向：两者都为 true。箭头画在锚点处、指向各自端点节点。
    bool arrowAtFrom() const { return m_arrowAtFrom; }
    void setArrowAtFrom(bool on);
    bool arrowAtTo() const { return m_arrowAtTo; }
    void setArrowAtTo(bool on);

    // ===== 标签 =====
    QString label() const { return m_label; }
    void setLabel(const QString& label);
    // 标签在曲线上的参数位置 t∈[LABEL_T_MIN, LABEL_T_MAX]，0.5 为曲线中点。
    qreal labelT() const { return m_labelT; }
    void setLabelT(qreal t);
    bool hasLabel() const { return !m_label.isEmpty(); }
    // 标签胶囊命中（场景坐标；本图元恒在原点，场景坐标即本地坐标）。
    bool hitTestLabel(const QPointF& scenePos) const;
    // 拖动标签：把场景点投影到曲线取最近参数 t。
    void dragLabelTo(const QPointF& scenePos);

    // ===== 弯度手柄（自动 / 默认弧 / 定制三态） =====
    // 自动模式（初始、旧文件）：手柄只是预览，位于默认曲线 t=1/3、2/3 处，
    // 曲线形状与一期完全一致；单段三次贝塞尔，节点移动后重算。
    // 默认弧（新建连线）：applyDefaultStyle() 转手动 + 弧形标记，
    // 手柄位置由 computeCurve() 每次按当前两端几何重新导出——
    // 节点移动/缩放时弧自适应跟随（与两中心连线保持对称浅弧）。
    // 定制模式：手动 + customized 标记，手柄存场景绝对坐标，
    // 节点移动时手柄留在原地（Freeplane 行为）；曲线为过
    // （起点, H1, H2, 终点）的 Catmull-Rom 样条（逐段转三次贝塞尔，
    // 接缝无折角）。
    // 拖动任一手柄即从任意状态转入定制；右键菜单「重置弯度」
    // 从定制/自动回到默认弧。
    bool hasManualBends() const { return m_bendsManual; }
    // 是否处于定制模式（手动 + 手柄为绝对坐标，不再自适应）。
    bool hasCustomizedBends() const { return m_bendsCustomized; }
    // 手柄当前场景位置（自动模式 = 默认曲线上的 1/3、2/3 点）。
    QPointF bendHandlePos(int index) const;
    // 拖动手柄（实时预览）：夹取后写入并转入定制模式；自动/默认弧
    // 模式下首次拖动先把两个手柄初始化到各自当前曲线位置，
    // 再移动被拖的那个。
    void dragBendTo(int index, const QPointF& scenePos);
    // 直接设置手柄并转定制（命令 redo/undo 与反序列化用）。
    void setBendManual(int index, const QPointF& scenePos);
    // 回到默认弧（右键菜单「重置弯度」；命令 undo 恢复旧自动态用）：
    // 手动 + 弧形标记，手柄位置按当前几何自适应导出。
    void resetBends();
    // 回到自动模式（一期浅 S 曲线，无弧）：仅命令 undo 恢复拖弯前的
    // 旧自动态使用；菜单不暴露。
    void setBendsAutomatic();
    // 手柄命中（场景坐标，HANDLE_HIT_RADIUS 半径）。
    bool hitTestBendHandle(int index, const QPointF& scenePos) const;

    // ===== 端点手柄（拖端点改挂，仅选中时显示） =====
    // 端点手柄位置（场景坐标）：0=from 锚点，1=to 锚点。
    QPointF endpointHandlePos(int index) const;
    bool hitTestEndpointHandle(int index, const QPointF& scenePos) const;

    // ===== 选中（由视图管理，与节点选中互斥） =====
    bool isRelationshipSelected() const { return m_isSelected; }
    void setRelationshipSelected(bool selected);

    // ===== 几何 =====
    // 布局定稿后由根节点调用：重算锚点/曲线/标签位置，并处理折叠可见性。
    void updateGeometry();

    // ===== 标签原地编辑（视图驱动） =====
    bool isLabelEditing() const { return m_labelEditor != nullptr; }
    void startLabelEdit();
    // 结束编辑并销毁编辑器；accept=true 时把编辑器文字写进标签
    // （撤销命令由视图在调用后按需压栈）。
    void commitLabelEdit(bool accept);
    // 编辑器文字变化后重算胶囊尺寸并重新定位编辑器。
    void onEditorTextChanged();

    // ===== 曲线几何（供视图画预览与测试断言） =====
    QPointF anchorFrom() const { return m_anchorFrom; }
    QPointF anchorTo() const { return m_anchorTo; }
    QPointF curvePointAt(qreal t) const;
    // 场景点在曲线上的最近参数 t∈[0,1]。
    qreal projectToCurve(const QPointF& scenePos) const;
    // 标签胶囊矩形（场景坐标；无标签且未选中时为空矩形）。
    QRectF labelRect() const { return m_labelRect; }
    // 从 node 中心指向 toward 的锚点（node 矩形边框与中心连线的交点），
    // 连线模式的预览线复用同一套锚点算法。
    static QPointF anchorPointFor(MindMapNode* node, const QPointF& toward);

    // ===== 全局外观偏好（设置「连线」页） =====
    // 进程内缓存，paint 不读磁盘；设置「应用」后由主窗口调
    // loadStylePreferences() + refreshAllAppearance() 立即生效。
    static void loadStylePreferences();   // 从 QSettings 重载缓存
    static void refreshAllAppearance();  // 重载后刷新所有存活连线
    // 未选中时的曲线颜色（跟随主题或自定义）、线宽、实线/虚线。
    static QColor curveColor();
    static qreal curveWidth();
    static Qt::PenStyle curvePenStyle();

    // ===== 常量 =====
    static constexpr qreal CURVE_PEN_WIDTH = 2.5;   // 默认曲线线宽（分支连线为 3px，略细以区分）
    static constexpr qreal CURVE_HIT_WIDTH = 8.0;   // 曲线命中带宽
    static constexpr qreal ARROW_LENGTH = 11.0;    // 箭头长度
    static constexpr qreal ARROW_HALF_WIDTH = 4.5; // 箭头半宽
    static constexpr qreal LABEL_PAD_H = 8.0;      // 标签胶囊水平内边距
    static constexpr qreal LABEL_PAD_V = 3.0;      // 标签胶囊垂直内边距
    static constexpr qreal LABEL_CORNER_RADIUS = 8.0;
    static constexpr qreal LABEL_MAX_WIDTH = 360.0; // 超宽标签自动折行
    static constexpr qreal LABEL_T_MIN = 0.2;      // 标签可拖动范围
    static constexpr qreal LABEL_T_MAX = 0.8;
    static constexpr qreal BEND_HANDLE_RADIUS = 6.0;      // 弯度手柄圆半径
    static constexpr qreal ENDPOINT_HANDLE_RADIUS = 6.0;  // 端点手柄圆半径
    static constexpr qreal HANDLE_HIT_RADIUS = 12.0;      // 手柄命中半径
    static constexpr qreal BEND_MIN_ANCHOR_DIST = 24.0;   // 手柄与锚点最小距离
    // 默认弧的弯曲量：两中心连线距离 × 15%，夹在 [20, 60] px。
    static constexpr qreal DEFAULT_BEND_RATIO = 0.15;
    static constexpr qreal DEFAULT_BEND_MIN = 20.0;
    static constexpr qreal DEFAULT_BEND_MAX = 60.0;

    QRectF boundingRect() const override;
    QPainterPath shape() const override;
    void paint(QPainter* painter, const QStyleOptionGraphicsItem* option, QWidget* widget) override;

private:
    // 一段三次贝塞尔（自动模式 1 段；手动模式 3 段 Catmull-Rom）。
    struct CurveSegment {
        QPointF p0, c1, c2, p3;
    };

    void computeCurve();
    void computeLabelGeometry();
    // 默认弧手柄重导出：按当前两端中心连线把两柄放到对称浅弧的
    // 1/3、2/3 处（自动段曲线 + 垂直偏移 K，见 DEFAULT_BEND_*）。
    // 只写 m_bend1/m_bend2，不调 updateGeometry（computeCurve 内部用，
    // 避免递归）；死端或零距离时保持现柄不动。
    void computeDefaultArcBends();
    QPointF tangentAt(qreal t) const;
    QPolygonF arrowHeadPolygon(const QPointF& tip, const QPointF& direction) const;
    // 弯度手柄夹取：可拖到任意位置，仅与两锚点保持最小距离（避开端点）。
    QPointF clampBendPosition(const QPointF& pos) const;
    // 标签样式与概要节点保持一致（用户指定复用概要样式，不另写一套）。
    const MindMapStyle& summaryStyle() const;

    MindMapNode* m_fromNode = nullptr;
    MindMapNode* m_toNode = nullptr;
    // 端点固定状态（自动模式忽略角度）
    bool m_fromPinned = false;
    qreal m_fromAngle = 0.0;
    bool m_toPinned = false;
    qreal m_toAngle = 0.0;
    bool m_arrowAtFrom = false;
    bool m_arrowAtTo = true;
    QString m_label;
    qreal m_labelT = 0.5;
    bool m_isSelected = false;

    // 弯度手柄（手动模式存场景绝对坐标；自动模式忽略；
    // 默认弧模式 = manual + !customized，每次 computeCurve 重导出）
    bool m_bendsManual = false;
    bool m_bendsCustomized = false;
    QPointF m_bend1;
    QPointF m_bend2;

    // 几何缓存（场景坐标；本图元恒在原点）
    QPointF m_anchorFrom;
    QPointF m_anchorTo;
    QVector<CurveSegment> m_segments;
    QPainterPath m_curvePath;
    QPointF m_labelPoint;
    QRectF m_labelRect;
    QRectF m_cachedBoundingRect;

    RelationshipLabelEditor* m_labelEditor = nullptr;
};
