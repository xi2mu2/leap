#include "MindMapSummaryItem.h"
#include "MindMapNode.h"
#include "MindMapView.h"
#include <QPainter>
#include <QPainterPath>
#include <QStyleOptionGraphicsItem>

namespace {

// 存活登记表：见头文件里的说明。这里不用 QPointer 是因为本项不是 QObject；
// 也不用 QGraphicsScene 反查，因为场景被 clear 之后连反查的机会都没有。
QSet<const MindMapSummaryItem*>& liveItemRegistry() {
    static QSet<const MindMapSummaryItem*> registry;
    return registry;
}

}  // namespace

bool MindMapSummaryItem::isLive(const MindMapSummaryItem* item) {
    if (!item) return false;
    return liveItemRegistry().contains(item);
}

MindMapSummaryItem::MindMapSummaryItem(MindMapNode* summaryNode)
    : m_summaryNode(summaryNode) {
    liveItemRegistry().insert(this);
    // 作用框只需要被画出来；所有鼠标交互（拖动上下边界、选中概要节点）
    // 都由 MindMapView / MindMapNode 处理，本项不能拦截事件。
    setAcceptedMouseButtons(Qt::NoButton);
    setFlag(QGraphicsItem::ItemIsSelectable, false);
    setFlag(QGraphicsItem::ItemIsFocusable, false);
    // 连线是 -1；作用框要压在连线之上、节点之下。
    setZValue(-0.5);
}

MindMapSummaryItem::~MindMapSummaryItem() {
    liveItemRegistry().remove(this);
    // 无条件通知视图摘掉指向本项的反向裸指针（m_hoveredCoverItem）。
    // 不能依赖 scene()->views()：作用框可能先被 removeItem 摘出场景
    // （命令暂存/清场景过程中）再析构，那时 scene() 已是空指针。
    MindMapView::notifySummaryItemGoingAway(this);
    m_summaryNode = nullptr;
}

void MindMapSummaryItem::setGeometry(const QRectF& coverBox, qreal braceX) {
    if (m_coverBox == coverBox && qFuzzyCompare(m_braceX + 1.0, braceX + 1.0)) return;
    prepareGeometryChange();
    m_coverBox = coverBox;
    m_braceX = braceX;
    update();
}

void MindMapSummaryItem::setCoverHovered(bool hovered) {
    if (m_coverHovered == hovered) return;
    m_coverHovered = hovered;
    update();
}

int MindMapSummaryItem::hitTestBoundary(const QPointF& scenePos, qreal toleranceY) const {
    if (!m_coverBox.isValid()) return 0;
    // 横向：整条上下边都能抓（含两端各 1px 余量），这样用户不用瞄准中间的手柄。
    // 纵向：给一个比手柄高一些的容差，鼠标偏一点也不会失手。
    if (scenePos.x() < m_coverBox.left() - 1.0 ||
        scenePos.x() > m_coverBox.right() + 1.0) {
        return 0;
    }
    if (qAbs(scenePos.y() - m_coverBox.top()) <= toleranceY) return 1;
    if (qAbs(scenePos.y() - m_coverBox.bottom()) <= toleranceY) return 2;
    return 0;
}

QPainterPath MindMapSummaryItem::bracePath() const {
    QPainterPath path;
    const qreal top = m_coverBox.top();
    const qreal bottom = m_coverBox.bottom();
    if (bottom <= top) return path;

    const qreal midY = (top + bottom) / 2.0;
    const qreal half = (bottom - top) / 2.0;
    const qreal x0 = m_braceX;                // 上下两端的收口位置（最左）
    const qreal x1 = m_braceX + BRACE_W;      // 中点的凸起位置（最右）

    // 瘦长的大括号：端点是一小段朝右的水平收口（hook），随后曲线迅速贴到 x1，
    // 剩下的大半段几乎竖直地走到中点。参考图里括号的横向宽度只占纵向高度的 1/15 左右，
    // 旧实现（控制点在 x0、0.55 处折返）画出来是中间鼓起的胖括号，形状不符。
    path.moveTo(x0, top);
    path.cubicTo(x1, top + half * 0.10, x1, midY - half * 0.45, x1, midY);
    // 下臂与上臂镜像。
    path.cubicTo(x1, midY + half * 0.45, x1, bottom - half * 0.10, x0, bottom);
    return path;
}

QRectF MindMapSummaryItem::boundingRect() const {
    if (!m_coverBox.isValid()) return QRectF();
    // 手柄半个高度 8px + 描边，向外统一留 10px；大括号和最右的连线都包含进来。
    const qreal pad = 10.0;
    QRectF r = m_coverBox;
    r.setRight(m_braceX + BRACE_W + LINE_LEN);
    return r.adjusted(-pad, -pad, pad, pad);
}

void MindMapSummaryItem::paintBoundaryHandles(QPainter* painter) const {
    if (!m_coverBox.isValid() || m_coverBox.width() <= HANDLE_W) return;
    const qreal midX = (m_coverBox.left() + m_coverBox.right()) / 2.0;
    const QColor accent = MindMapNode::themeHighlight();

    for (int edge = 0; edge < 2; ++edge) {
        const qreal centerY = (edge == 0) ? m_coverBox.top() : m_coverBox.bottom();
        const QRectF handle(midX - HANDLE_W / 2.0,
                            centerY - HANDLE_H / 2.0,
                            HANDLE_W,
                            HANDLE_H);
        // 胶囊底：先铺一层背景色，再用高亮色描边，避免手柄和框线糊在一起。
        QPainterPath capsule;
        capsule.addRoundedRect(handle, HANDLE_H / 2.0, HANDLE_H / 2.0);
        painter->fillPath(capsule, MindMapNode::themeNodeFill());
        QPen handlePen(accent);
        handlePen.setWidthF(2.0);
        painter->setPen(handlePen);
        painter->setBrush(Qt::NoBrush);
        painter->drawPath(capsule);

        // 两条短竖线，明确「可以上下拖」。
        QPen gripPen(accent);
        gripPen.setWidthF(1.5);
        painter->setPen(gripPen);
        const qreal gripH = HANDLE_H * 0.45;
        const qreal gripX = HANDLE_W * 0.15;
        painter->drawLine(QPointF(midX - gripX, centerY - gripH / 2.0),
                          QPointF(midX - gripX, centerY + gripH / 2.0));
        painter->drawLine(QPointF(midX + gripX, centerY - gripH / 2.0),
                          QPointF(midX + gripX, centerY + gripH / 2.0));
    }
}

void MindMapSummaryItem::paint(QPainter* painter, const QStyleOptionGraphicsItem* option,
                               QWidget* widget) {
    Q_UNUSED(option)
    Q_UNUSED(widget)
    if (!m_coverBox.isValid()) return;

    painter->setRenderHint(QPainter::Antialiasing);

    const bool selected = m_summaryNode && m_summaryNode->isNodeSelected();
    const bool hovered = m_coverHovered || (m_summaryNode && m_summaryNode->isHovered());

    // 1) 作用框边框：选中实线（带上下拖动手柄）、悬停虚线，其余情况不画。
    //    框内不再填充底色，避免未选中时整块区域泛蓝。
    if (selected) {
        QPen pen(MindMapNode::themeHighlight());
        pen.setWidth(3);
        pen.setStyle(Qt::SolidLine);
        painter->setPen(pen);
        painter->setBrush(Qt::NoBrush);
        painter->drawRect(m_coverBox);
        paintBoundaryHandles(painter);
    } else if (hovered) {
        // 虚线用高亮色降透明度：themeHover() 太浅，浅色背景下几乎看不见。
        QColor dashColor = MindMapNode::themeHighlight();
        dashColor.setAlpha(170);
        QPen pen(dashColor);
        pen.setWidth(2);
        pen.setStyle(Qt::DashLine);
        painter->setPen(pen);
        painter->setBrush(Qt::NoBrush);
        painter->drawRect(m_coverBox);
    }

    // 2) 大括号 + 指向概要节点的横线。
    //    粗细与节点之间连线一致（updateEdges 里同样是 3px、圆头）。
    QPen bracePen(MindMapNode::themeEdgeColor());
    bracePen.setWidth(3);
    bracePen.setCapStyle(Qt::RoundCap);
    bracePen.setJoinStyle(Qt::RoundJoin);
    painter->setPen(bracePen);
    painter->setBrush(Qt::NoBrush);
    painter->drawPath(bracePath());

    const qreal midY = (m_coverBox.top() + m_coverBox.bottom()) / 2.0;
    painter->drawLine(QPointF(m_braceX + BRACE_W, midY),
                      QPointF(m_braceX + BRACE_W + LINE_LEN, midY));
}
