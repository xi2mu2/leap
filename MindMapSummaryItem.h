#pragma once

#include <QGraphicsItem>
#include <QRectF>
#include <QSet>

class MindMapNode;

// 概要节点的「大括号 + 作用框」绘制项。
//
// 它不接收任何鼠标事件（拖拽作用框上下边界由 MindMapView 统一处理），
// 只负责按父节点算好的场景坐标画三样东西：
//   1) 作用框（概要节点被选中时实线 + 上下边手柄、悬停时虚线，其余情况不画）
//   2) 覆盖区间左侧的大括号
//   3) 大括号中点连到概要节点左边的短横线
//
// 几何全部是场景坐标（与 layoutTree 的绝对坐标一致），本项自身恒在 (0, 0)。
class MindMapSummaryItem : public QGraphicsItem {
public:
    explicit MindMapSummaryItem(MindMapNode* summaryNode);
    ~MindMapSummaryItem() override;

    // 概要节点析构时先断开，避免本项反向访问已销毁的对象。
    void detachSummaryNode() { m_summaryNode = nullptr; }

    // 存活登记：本项是裸 new / delete 的普通图元（不是 QObject，发不出销毁信号），
    // 而 MindMapView 会为了「作用框悬停反馈」长期持有它的裸指针。场景被批量
    // clear()、或概要节点被删除时，那个指针会立刻悬空，因此提供一张全局登记表，
    // 让持有方在解引用之前先问一句「还活着吗」。
    static bool isLive(const MindMapSummaryItem* item);

    // coverBox 为作用框（场景坐标，已含 BOX_PAD 内缩）；braceX 为大括号最左侧的 x。
    void setGeometry(const QRectF& coverBox, qreal braceX);
    QRectF coverBox() const { return m_coverBox; }
    qreal braceX() const { return m_braceX; }

    // 鼠标停在作用框上下边界时置位（用于把作用框显示成虚线并切换光标）。
    void setCoverHovered(bool hovered);
    bool coverHovered() const { return m_coverHovered; }

    // 概要节点的选中 / 悬停状态变化后由 MindMapNode 调用，触发重绘。
    void refreshState() { update(); }

    // 所属概要节点（概要节点析构后会变成 nullptr）。
    MindMapNode* summaryNode() const { return m_summaryNode; }

    // 作用框上下边命中测试（场景坐标）。返回 0 = 未命中，1 = 上边，2 = 下边。
    // 横向覆盖整条上下边（从作用框左缘到右缘都能拖），纵向给 BOUNDARY_HIT_HEIGHT
    // 的半宽，方便鼠标稍微偏一点也能抓住。
    int hitTestBoundary(const QPointF& scenePos,
                        qreal toleranceY = BOUNDARY_HIT_HEIGHT) const;

    QRectF boundingRect() const override;
    void paint(QPainter* painter, const QStyleOptionGraphicsItem* option,
               QWidget* widget) override;

    // 作用框向外留白
    static constexpr qreal BOX_PAD = 6;
    // 大括号横向宽度
    static constexpr qreal BRACE_W = 10;
    // 大括号到概要节点的横线长度
    static constexpr qreal LINE_LEN = 12;
    // 嵌套时每一层向右错开的距离
    static constexpr qreal LEVEL_STEP = 18;
    // 上下边界拖动手柄的尺寸
    static constexpr qreal HANDLE_W = 52;
    static constexpr qreal HANDLE_H = 16;
    // 上下边界的纵向命中半宽（横向不限，整条边都可拖）
    static constexpr qreal BOUNDARY_HIT_HEIGHT = 9;

private:
    QPainterPath bracePath() const;
    // 在作用框上边 / 下边中点画一个胶囊手柄（仅选中状态）。
    void paintBoundaryHandles(QPainter* painter) const;

    MindMapNode* m_summaryNode = nullptr;
    QRectF m_coverBox;
    qreal m_braceX = 0;
    bool m_coverHovered = false;
};
