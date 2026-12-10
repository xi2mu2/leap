#include "MindMapRelationshipItem.h"

#include "MindMapNode.h"
#include "MindMapStyle.h"
#include "MindMapView.h"

#include <QFontMetricsF>
#include <QGraphicsScene>
#include <QGraphicsTextItem>
#include <QKeyEvent>
#include <QPainter>
#include <QSettings>
#include <QTextCursor>
#include <QVector>

#include <cmath>
#include <limits>

// MinGW 下 <cmath> 未必随 USE_MISC 弃用宏放开 M_PI（MSVC 长期约定俗成）。
// 统一定义一次，与 tests/MindMapRelationshipTest.cpp 的 M_PI 断言兼容。
#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

// ============================================================
// RelationshipLabelEditor - 连线标签的原地编辑器
//
// 挂在连线图元下的 QGraphicsTextItem（子项坐标即场景坐标，
// 因为连线图元恒在原点）。Enter/Tab 提交、Esc 取消、失焦提交；
// 提交/取消统一走 MindMapView::finishRelationshipLabelEdit，
// 由视图负责压撤销命令。不用 MindMapTextItem：它深度绑定
// MindMapNode 的块编辑逻辑（Enter→finishEdit 等），父项不是
// MindMapNode 时全部失效。
// ============================================================

namespace {
QSet<const MindMapRelationshipItem*>& liveItemRegistry() {
    static QSet<const MindMapRelationshipItem*> registry;
    return registry;
}

// 连线外观偏好（设置「连线」页）：进程内缓存，paint 只读这里。
struct RelationshipStylePrefs {
    bool colorFollowsTheme = true;
    QColor customColor = QColor(0, 0, 139);
    qreal width = 2.5;
    bool dashed = false;
    bool loaded = false;
};
RelationshipStylePrefs& relationshipStylePrefs() {
    static RelationshipStylePrefs prefs;
    return prefs;
}
// 首次访问时自动从 QSettings 载入（之后由设置页显式重载）。
const RelationshipStylePrefs& relationshipPrefs() {
    RelationshipStylePrefs& prefs = relationshipStylePrefs();
    if (!prefs.loaded) MindMapRelationshipItem::loadStylePreferences();
    return prefs;
}

// 场景的首个 MindMapView（本工程一个场景只有一个视图）。
MindMapView* firstMapView(QGraphicsScene* scene) {
    if (!scene) return nullptr;
    const auto views = scene->views();
    for (auto* view : views) {
        if (auto* mapView = dynamic_cast<MindMapView*>(view)) return mapView;
    }
    return nullptr;
}

// 端点及其祖先的可见标志全开才算可见（折叠用 setVisible(false)
// 递归到子孙，检查端点自身标志再沿父链兜底）。
bool nodeEffectivelyVisible(const MindMapNode* node) {
    for (const MindMapNode* n = node; n; n = n->parentNode()) {
        if (!n->isVisible()) return false;
    }
    return true;
}
} // namespace

class RelationshipLabelEditor : public QGraphicsTextItem {
public:
    explicit RelationshipLabelEditor(MindMapRelationshipItem* owner)
        : QGraphicsTextItem(owner), m_owner(owner) {
        setFlag(QGraphicsItem::ItemIsFocusable, true);
        setFlag(QGraphicsItem::ItemIsSelectable, false);
        setTextInteractionFlags(Qt::TextEditorInteraction);
        setTabChangesFocus(false);
        setAcceptHoverEvents(false);
        setZValue(1); // 画在曲线与胶囊之上
    }

    // 提交/取消已处理，后续 focusOut 不再回环。
    void markFinished() { m_finished = true; }

protected:
    void keyPressEvent(QKeyEvent* event) override {
        const int key = event->key();
        if (key == Qt::Key_Return || key == Qt::Key_Enter || key == Qt::Key_Tab) {
            event->accept();
            if (auto* view = firstMapView(scene())) view->finishRelationshipLabelEdit(true);
            else m_owner->commitLabelEdit(true);
            return;
        }
        if (key == Qt::Key_Escape) {
            event->accept();
            if (auto* view = firstMapView(scene())) view->finishRelationshipLabelEdit(false);
            else m_owner->commitLabelEdit(false);
            return;
        }
        QGraphicsTextItem::keyPressEvent(event);
        m_owner->onEditorTextChanged();
    }

    void focusOutEvent(QFocusEvent* event) override {
        QGraphicsTextItem::focusOutEvent(event);
        if (m_finished) return;
        // 点击别处、窗口失焦等：按提交处理（与节点编辑一致）。
        if (auto* view = firstMapView(scene())) view->finishRelationshipLabelEdit(true);
        else m_owner->commitLabelEdit(true);
    }

private:
    MindMapRelationshipItem* m_owner = nullptr;
    bool m_finished = false;
};

// ============================================================
// MindMapRelationshipItem
// ============================================================

MindMapRelationshipItem::MindMapRelationshipItem(MindMapNode* fromNode, MindMapNode* toNode)
    : m_fromNode(fromNode), m_toNode(toNode) {
    liveItemRegistry().insert(this);
    // 纯绘制图元：不接收任何输入，交互由 MindMapView 统一驱动。
    setAcceptedMouseButtons(Qt::NoButton);
    setFlag(QGraphicsItem::ItemIsSelectable, false);
    setFlag(QGraphicsItem::ItemIsFocusable, false);
    // 分支连线（z=-1）之上、节点（z=0）之下，与概要作用框同层。
    setZValue(-0.5);
}

MindMapRelationshipItem::~MindMapRelationshipItem() {
    // 先从存活表摘除：编辑器析构触发的 focusOut 会因 isLive=false 短路，
    // 不会再回调到正在析构的本对象。
    liveItemRegistry().remove(this);
    if (m_labelEditor) {
        RelationshipLabelEditor* editor = m_labelEditor;
        m_labelEditor = nullptr;
        editor->markFinished();
        delete editor;
    }
    // 视图为选中/悬停/标签拖拽保留了反向裸指针，析构前通知清空，防悬空。
    // 【关键】不能只走 `if (scene())` 那条路：连线被 prune 出场景
    // （removeItem 但未 delete，由命令暂存）之后再被命令析构时 scene() 已是
    // 空指针，视图就永远收不到通知，留下的裸指针在下一次鼠标事件里被
    // dynamic_cast/解引用即 0xc0000005 闪退。所以先无条件按存活视图表通知。
    MindMapView::notifyRelationshipItemGoingAway(this);
    if (scene()) {
        const auto views = scene()->views();
        for (auto* view : views) {
            if (auto* mapView = dynamic_cast<MindMapView*>(view)) {
                mapView->forgetRelationshipItem(this);
            }
        }
    }
    detachNodes();
}

bool MindMapRelationshipItem::isLive(const MindMapRelationshipItem* item) {
    return item && liveItemRegistry().contains(item);
}

// ============================================================
// 全局外观偏好（设置「连线」页）
// ============================================================

void MindMapRelationshipItem::loadStylePreferences() {
    RelationshipStylePrefs& prefs = relationshipStylePrefs();
    QSettings settings;
    prefs.colorFollowsTheme =
        settings.value(QStringLiteral("relationshipColorFollowTheme"), true).toBool();
    prefs.customColor = QColor(settings.value(QStringLiteral("relationshipColor"),
                                             QStringLiteral("#00008b")).toString());
    if (!prefs.customColor.isValid()) prefs.customColor = QColor(0, 0, 139);
    prefs.width = qBound(1.0, settings.value(QStringLiteral("relationshipLineWidth"), 2.5).toDouble(), 5.0);
    prefs.dashed = settings.value(QStringLiteral("relationshipLineStyle"),
                                  QStringLiteral("solid")).toString() == QLatin1String("dashed");
    prefs.loaded = true;
}

void MindMapRelationshipItem::refreshAllAppearance() {
    // 登记表存的是 const 指针（isLive 契约），这里都是存活对象，安全去 const。
    for (auto* item : liveItemRegistry()) {
        if (auto* rel = const_cast<MindMapRelationshipItem*>(item)) rel->updateGeometry();
    }
}

QColor MindMapRelationshipItem::curveColor() {
    const RelationshipStylePrefs& prefs = relationshipPrefs();
    return prefs.colorFollowsTheme ? MindMapNode::themeEdgeColor() : prefs.customColor;
}

qreal MindMapRelationshipItem::curveWidth() {
    return relationshipPrefs().width;
}

Qt::PenStyle MindMapRelationshipItem::curvePenStyle() {
    return relationshipPrefs().dashed ? Qt::DashLine : Qt::SolidLine;
}

void MindMapRelationshipItem::setFromNode(MindMapNode* node) {
    if (!MindMapNode::isLive(node) || m_fromNode == node) return;
    m_fromNode = node;
    updateGeometry();
}

void MindMapRelationshipItem::setToNode(MindMapNode* node) {
    if (!MindMapNode::isLive(node) || m_toNode == node) return;
    m_toNode = node;
    updateGeometry();
}

void MindMapRelationshipItem::detachNodes() {
    m_fromNode = nullptr;
    m_toNode = nullptr;
}

void MindMapRelationshipItem::setFromPinned(bool pinned, qreal angle) {
    m_fromPinned = pinned;
    m_fromAngle = angle;
    updateGeometry();
}

void MindMapRelationshipItem::setToPinned(bool pinned, qreal angle) {
    m_toPinned = pinned;
    m_toAngle = angle;
    updateGeometry();
}

void MindMapRelationshipItem::resetEndpointPins() {
    m_fromPinned = false;
    m_toPinned = false;
    updateGeometry();
}

void MindMapRelationshipItem::applyDefaultStyle() {
    if (!MindMapNode::isLive(m_fromNode) || !MindMapNode::isLive(m_toNode)) return;
    const QRectF fromRect = m_fromNode->mapRectToScene(m_fromNode->rect());
    const QRectF toRect = m_toNode->mapRectToScene(m_toNode->rect());
    const QPointF c1 = fromRect.center();
    const QPointF c2 = toRect.center();
    const QPointF d = c2 - c1;
    const qreal len = std::sqrt(QPointF::dotProduct(d, d));
    if (len < 1e-9) return;  // 两心重合：无方向可依，保持默认样式
    // from 端固定钉在正右（用户原案：节点 x 最右、y 中点），
    // 不随目标方位旋转：跨分支连线目标多在下方/右方，起点始终
    // 从右缘出发（与思维导图右向生长一致），弧线自己弯过去接目标。
    setFromPinned(true, 0.0);
    // to 端同样固定钉正右（用户 m01805）：终点手柄也在目标节点的
    // x 最右、y 中点，两端对称。弧线从两端右缘各自弯出去接起来。
    setToPinned(true, 0.0);
    // 弯度：默认弧。resetBends() 转手动 + 弧形标记（非定制），
    // 两柄位置由 computeDefaultArcBends() 每次按当前几何重导出——
    // 默认段曲线 1/3、2/3 处沿两中心连线垂直方向各偏移 K，两柄
    // 同侧等距（对称浅弧）；K 随距离成比例且有上下限，短连线
    // 含蓄、长连线舒展。节点移动时弧自适应跟随。
    resetBends();
}

void MindMapRelationshipItem::setArrowAtFrom(bool on) {
    if (m_arrowAtFrom == on) return;
    m_arrowAtFrom = on;
    updateGeometry();
}

void MindMapRelationshipItem::setArrowAtTo(bool on) {
    if (m_arrowAtTo == on) return;
    m_arrowAtTo = on;
    updateGeometry();
}

void MindMapRelationshipItem::setLabel(const QString& label) {
    if (m_label == label) return;
    m_label = label;
    updateGeometry();
}

void MindMapRelationshipItem::setLabelT(qreal t) {
    const qreal clamped = qBound(LABEL_T_MIN, t, LABEL_T_MAX);
    if (qFuzzyCompare(m_labelT + 1.0, clamped + 1.0)) return;
    m_labelT = clamped;
    updateGeometry();
}

bool MindMapRelationshipItem::hitTestLabel(const QPointF& scenePos) const {
    // 本图元恒在原点，场景坐标即本地坐标。
    return !m_labelRect.isEmpty() && m_labelRect.contains(scenePos);
}

void MindMapRelationshipItem::dragLabelTo(const QPointF& scenePos) {
    if (m_curvePath.isEmpty()) return;
    setLabelT(projectToCurve(scenePos));
}

// ============================================================
// 弯度手柄 / 端点手柄
// ============================================================

QPointF MindMapRelationshipItem::bendHandlePos(int index) const {
    // 自动模式：手柄在默认曲线的 1/3、2/3 处（仅预览，拖动即转手动）。
    if (!m_bendsManual) return curvePointAt(index == 0 ? 1.0 / 3.0 : 2.0 / 3.0);
    return index == 0 ? m_bend1 : m_bend2;
}

QPointF MindMapRelationshipItem::clampBendPosition(const QPointF& pos) const {
    // 手柄可拖到任意位置，只避开两端锚点：与锚点保持最小距离，
    // 避免产生过短的退化段（手柄压在端点上时曲线难看且难以抓取）。
    QPointF p = pos;
    const auto pushAway = [&p](const QPointF& anchor) {
        const QLineF line(anchor, p);
        if (line.length() >= BEND_MIN_ANCHOR_DIST) return;
        if (line.length() > 1e-9) {
            const QPointF dir = (p - anchor) / line.length();
            p = anchor + dir * BEND_MIN_ANCHOR_DIST;
        } else {
            p = anchor + QPointF(BEND_MIN_ANCHOR_DIST, 0);
        }
    };
    pushAway(m_anchorFrom);
    pushAway(m_anchorTo);
    return p;
}

void MindMapRelationshipItem::dragBendTo(int index, const QPointF& scenePos) {
    if (m_segments.isEmpty()) return;
    if (index != 0 && index != 1) return;
    if (!m_bendsManual) {
        // 自动转手动：两个手柄先落在各自自动位置，再移动被拖的那个，
        // 未被拖的手柄保持原位（曲线只在一侧开始变形）。
        m_bend1 = curvePointAt(1.0 / 3.0);
        m_bend2 = curvePointAt(2.0 / 3.0);
        m_bendsManual = true;
    }
    // 用户拖动 = 进入定制：手柄从此固定在绝对位置，不再随节点
    // 移动自适应（默认弧模式被拖弯即「掰弯定型」）。
    m_bendsCustomized = true;
    const QPointF clamped = clampBendPosition(scenePos);
    if (index == 0) m_bend1 = clamped;
    else m_bend2 = clamped;
    updateGeometry();
}

void MindMapRelationshipItem::setBendManual(int index, const QPointF& scenePos) {
    if (index != 0 && index != 1) return;
    if (!m_bendsManual) {
        m_bend1 = curvePointAt(1.0 / 3.0);
        m_bend2 = curvePointAt(2.0 / 3.0);
        m_bendsManual = true;
    }
    // 显式绝对落位（命令 redo、反序列化）一律视为定制手柄。
    m_bendsCustomized = true;
    const QPointF clamped = clampBendPosition(scenePos);
    if (index == 0) m_bend1 = clamped;
    else m_bend2 = clamped;
    updateGeometry();
}

void MindMapRelationshipItem::resetBends() {
    // 回默认弧（与新建连线一致）：手动 + 弧形标记，两柄位置由
    // computeCurve 每次按当前几何重导出（节点移动时弧自适应跟随）。
    // 从自动模式调用同样成立（一期浅 S → 默认弧）。
    if (m_bendsManual && !m_bendsCustomized) return;  // 已是默认弧
    m_bendsManual = true;
    m_bendsCustomized = false;
    updateGeometry();
}

void MindMapRelationshipItem::setBendsAutomatic() {
    // 回一期自动模式（单段浅 S，无弧）：命令 undo 恢复拖弯前的
    // 旧自动态专用；菜单不暴露。
    if (!m_bendsManual && !m_bendsCustomized) return;  // 已是自动
    m_bendsManual = false;
    m_bendsCustomized = false;
    m_bend1 = QPointF();
    m_bend2 = QPointF();
    updateGeometry();
}

bool MindMapRelationshipItem::hitTestBendHandle(int index, const QPointF& scenePos) const {
    if (m_segments.isEmpty()) return false;
    const QPointF h = bendHandlePos(index);
    return QLineF(h, scenePos).length() <= HANDLE_HIT_RADIUS;
}

QPointF MindMapRelationshipItem::endpointHandlePos(int index) const {
    // 手柄圆心在锚点外侧一个半径处（与节点边框相切）：
    // 方向 = 节点中心 → 锚点，避免遮住边框与连线真实端点。
    const MindMapNode* node = index == 0 ? m_fromNode : m_toNode;
    const QPointF anchor = index == 0 ? m_anchorFrom : m_anchorTo;
    if (!MindMapNode::isLive(node)) return anchor;
    const QRectF r = node->mapRectToScene(node->rect());
    const QPointF c = r.center();
    QPointF d = anchor - c;
    const qreal len = std::sqrt(d.x() * d.x() + d.y() * d.y());
    if (len < 1e-9) return anchor;
    d /= len;
    return anchor + d * ENDPOINT_HANDLE_RADIUS;
}

bool MindMapRelationshipItem::hitTestEndpointHandle(int index, const QPointF& scenePos) const {
    if (m_segments.isEmpty()) return false;
    const QPointF h = endpointHandlePos(index);
    return QLineF(h, scenePos).length() <= HANDLE_HIT_RADIUS;
}

void MindMapRelationshipItem::setRelationshipSelected(bool selected) {
    if (m_isSelected == selected) return;
    m_isSelected = selected;
    updateGeometry();
}

// ============================================================
// 几何
// ============================================================

QPointF MindMapRelationshipItem::anchorPointFor(MindMapNode* node, const QPointF& toward) {
    if (!node) return toward;
    const QRectF r = node->mapRectToScene(node->rect());
    const QPointF c = r.center();
    const QPointF d = toward - c;
    if (qFuzzyIsNull(d.x()) && qFuzzyIsNull(d.y())) return c;
    // 从中心出发的射线与矩形四条边求交，取最近的正参数。
    // 中心必在自身矩形内，射线恰好穿出一条边。
    qreal bestT = -1.0;
    const auto consider = [&](qreal t, const QPointF& p) {
        if (t < 1e-9) return;
        if (bestT >= 0.0 && t >= bestT) return;
        if (p.x() < r.left() - 0.5 || p.x() > r.right() + 0.5) return;
        if (p.y() < r.top() - 0.5 || p.y() > r.bottom() + 0.5) return;
        bestT = t;
    };
    if (d.x() > 0) consider((r.right() - c.x()) / d.x(), QPointF(r.right(), c.y() + (r.right() - c.x()) / d.x() * d.y()));
    if (d.x() < 0) consider((r.left() - c.x()) / d.x(), QPointF(r.left(), c.y() + (r.left() - c.x()) / d.x() * d.y()));
    if (d.y() > 0) consider((r.bottom() - c.y()) / d.y(), QPointF(c.x() + (r.bottom() - c.y()) / d.y() * d.x(), r.bottom()));
    if (d.y() < 0) consider((r.top() - c.y()) / d.y(), QPointF(c.x() + (r.top() - c.y()) / d.y() * d.x(), r.top()));
    if (bestT < 0.0) return c;
    return c + d * bestT;
}

void MindMapRelationshipItem::computeCurve() {
    m_segments.clear();
    if (!MindMapNode::isLive(m_fromNode) || !MindMapNode::isLive(m_toNode)) {
        m_curvePath = QPainterPath();
        return;
    }
    const QPointF c1 = m_fromNode->mapRectToScene(m_fromNode->rect()).center();
    const QPointF c2 = m_toNode->mapRectToScene(m_toNode->rect()).center();
    // 固定端：锚点 = 从节点中心沿本地角度方向的射线与边框的交点
    // （toward = 中心 + 单位向量，结构上不会退化，无除零风险）；
    // 自动端：锚点 = 两中心连线与边框的交点（一期行为）。
    m_anchorFrom = m_fromPinned
        ? anchorPointFor(m_fromNode, c1 + QPointF(std::cos(m_fromAngle), std::sin(m_fromAngle)))
        : anchorPointFor(m_fromNode, c2);
    m_anchorTo = m_toPinned
        ? anchorPointFor(m_toNode, c2 + QPointF(std::cos(m_toAngle), std::sin(m_toAngle)))
        : anchorPointFor(m_toNode, c1);
    if (!m_bendsManual) {
        // 自动模式：单段三次贝塞尔，控制点沿两中心连线方向外伸，
        // 长度随距离成比例——曲线在任意相对位置下都是平滑的浅 S 形
        // （与一期完全一致，零视觉回归）。
        const QPointF delta = c2 - c1;
        CurveSegment seg;
        seg.p0 = m_anchorFrom;
        seg.c1 = m_anchorFrom + delta * 0.25;
        seg.c2 = m_anchorTo - delta * 0.25;
        seg.p3 = m_anchorTo;
        m_segments.append(seg);
    } else {
        // 默认弧模式（manual + !customized）：两柄位置每次按当前两端
        // 几何重新导出——节点移动/缩放时弧自适应跟随（对称浅弧），
        // 与 applyDefaultStyle 的新建样式时刻保持一致。
        if (!m_bendsCustomized) computeDefaultArcBends();
        // 手动模式：Catmull-Rom 样条过 (A, H1, H2, B) 四点，逐段转三次
        // 贝塞尔。首尾没有邻点，用端点自身重复（切线只由内侧邻点决定）。
        // 段 k 的控制点：C1 = P1 + (P2 - P0)/6，C2 = P2 - (P3 - P1)/6；
        // 接缝两侧切线同向（如 H1 处均为 (H2 - A)/2），C1 连续无折角。
        const QPointF& A = m_anchorFrom;
        const QPointF& P1 = m_bend1;
        const QPointF& P2 = m_bend2;
        const QPointF& B = m_anchorTo;
        CurveSegment s1;
        s1.p0 = A;
        s1.c1 = A + (P1 - A) / 6.0;
        s1.c2 = P1 - (P2 - A) / 6.0;
        s1.p3 = P1;
        m_segments.append(s1);
        CurveSegment s2;
        s2.p0 = P1;
        s2.c1 = P1 + (P2 - A) / 6.0;
        s2.c2 = P2 - (B - P1) / 6.0;
        s2.p3 = P2;
        m_segments.append(s2);
        CurveSegment s3;
        s3.p0 = P2;
        s3.c1 = P2 + (B - P1) / 6.0;
        s3.c2 = B - (B - P2) / 6.0;
        s3.p3 = B;
        m_segments.append(s3);
    }
    m_curvePath = QPainterPath();
    m_curvePath.moveTo(m_segments.first().p0);
    for (const CurveSegment& s : m_segments) {
        m_curvePath.cubicTo(s.c1, s.c2, s.p3);
    }
}

void MindMapRelationshipItem::computeDefaultArcBends() {
    // 默认弧手柄重导出：不依赖既有 m_bend1/m_bend2，纯按当前几何推。
    // 与旧 applyDefaultStyle 的创建路径 bit 级一致：
    //   两柄 = 自动段曲线（p0=anchorFrom, p3=anchorTo,
    //   c1/c2 沿两中心连线外伸 0.25）的 t=1/3、2/3 点，
    //   再沿 center→center 连线的垂直方向（行进方向右侧）各偏移 K；
    //   K = 两心距离 × DEFAULT_BEND_RATIO，夹在 [MIN, MAX]。
    // 两柄同侧等距 = 对称浅弧；短连线含蓄、长连线舒展。
    const QPointF c1 = m_fromNode->mapRectToScene(m_fromNode->rect()).center();
    const QPointF c2 = m_toNode->mapRectToScene(m_toNode->rect()).center();
    const QPointF d = c2 - c1;
    const qreal len = std::sqrt(QPointF::dotProduct(d, d));
    if (len < 1e-9) return;  // 两心重合：无方向可依，保持现柄
    // 自动段曲线（与 !m_bendsManual 分支同一公式）：
    const QPointF d0 = m_anchorFrom;
    const QPointF d3 = m_anchorTo;
    const QPointF dC1 = m_anchorFrom + d * 0.25;
    const QPointF dC2 = m_anchorTo - d * 0.25;
    const auto cubicAt = [](const QPointF& p0, const QPointF& c1,
                            const QPointF& c2, const QPointF& p3, qreal t) {
        const qreal u = 1.0 - t;
        return u * u * u * p0 + 3.0 * u * u * t * c1
             + 3.0 * u * t * t * c2 + t * t * t * p3;
    };
    const QPointF unit = d / len;
    const qreal K = qBound(DEFAULT_BEND_MIN, len * DEFAULT_BEND_RATIO, DEFAULT_BEND_MAX);
    const QPointF perp(unit.y(), -unit.x());
    // 与旧路径一致：1/3 处直接取曲线点；2/3 处也取曲线点（旧
    // applyDefaultStyle 第二柄在首柄落位后取，但首柄只影响手动段
    // 曲线，自动段 2/3 点与本式 bit 级相同）。
    m_bend1 = clampBendPosition(cubicAt(d0, dC1, dC2, d3, 1.0 / 3.0) + perp * K);
    m_bend2 = clampBendPosition(cubicAt(d0, dC1, dC2, d3, 2.0 / 3.0) + perp * K);
}

void MindMapRelationshipItem::computeLabelGeometry() {
    m_labelPoint = curvePointAt(m_labelT);
    if (m_labelEditor) {
        // 编辑中：胶囊与编辑器同尺寸，编辑器叠在胶囊上。
        QRectF editorRect = m_labelEditor->boundingRect();
        if (editorRect.width() > LABEL_MAX_WIDTH) {
            m_labelEditor->setTextWidth(LABEL_MAX_WIDTH);
            editorRect = m_labelEditor->boundingRect();
        } else if (m_labelEditor->textWidth() > 0) {
            m_labelEditor->setTextWidth(-1);
            editorRect = m_labelEditor->boundingRect();
        }
        m_labelRect = editorRect;
        m_labelRect.moveCenter(m_labelPoint);
        return;
    }
    QString text;
    if (!m_label.isEmpty()) {
        text = m_label;
    } else {
        // 无标签不再显示「双击添加标签」提示胶囊（用户指定）：
        // 添加入口 = 双击连线 / 选中连线按空格。
        m_labelRect = QRectF();
        return;
    }
    const MindMapStyle& st = summaryStyle();
    const QFontMetricsF fm(st.font());
    const qreal textW = fm.horizontalAdvance(text);
    const qreal textH = fm.height();
    m_labelRect = QRectF(0, 0, textW + 2 * LABEL_PAD_H, textH + 2 * LABEL_PAD_V);
    m_labelRect.moveCenter(m_labelPoint);
}

void MindMapRelationshipItem::updateGeometry() {
    prepareGeometryChange();
    if (!MindMapNode::isLive(m_fromNode) || !MindMapNode::isLive(m_toNode)) {
        m_curvePath = QPainterPath();
        m_labelRect = QRectF();
        m_cachedBoundingRect = QRectF();
        hide();
        return;
    }
    computeCurve();
    computeLabelGeometry();
    if (m_labelEditor) m_labelEditor->setPos(m_labelRect.topLeft());
    QRectF bounds = m_curvePath.boundingRect();
    if (!m_labelRect.isEmpty()) bounds = bounds.united(m_labelRect);
    // 命中带 + 手柄都在曲线上，但线宽调小时命中带变窄，
    // 手柄圆（半径 6px）可能露出边界，取两者较大值防裁剪。
    const qreal pad = qMax<qreal>(CURVE_HIT_WIDTH / 2.0 + curveWidth(),
                                  BEND_HANDLE_RADIUS + 2.0);
    bounds.adjust(-pad, -pad, pad, pad);
    m_cachedBoundingRect = bounds;
    // 折叠隐藏：任一端点（含其祖先）不可见则整条连线隐藏。
    setVisible(nodeEffectivelyVisible(m_fromNode) && nodeEffectivelyVisible(m_toNode));
    update();
}

QPointF MindMapRelationshipItem::curvePointAt(qreal t) const {
    if (m_segments.isEmpty()) return QPointF();
    // 参数空间在段间均匀划分（t=0.5 即第二段中点），与单段时期语义一致。
    const qreal clamped = qBound(0.0, t, 1.0);
    const qreal scaled = clamped * m_segments.size();
    int index = int(scaled);
    if (index >= m_segments.size()) index = m_segments.size() - 1;
    const qreal local = scaled - index;
    const CurveSegment& s = m_segments.at(index);
    const qreal u = 1.0 - local;
    return u * u * u * s.p0 + 3 * u * u * local * s.c1 +
           3 * u * local * local * s.c2 + local * local * local * s.p3;
}

QPointF MindMapRelationshipItem::tangentAt(qreal t) const {
    if (m_segments.isEmpty()) return QPointF(1, 0);
    const qreal clamped = qBound(0.0, t, 1.0);
    const qreal scaled = clamped * m_segments.size();
    int index = int(scaled);
    if (index >= m_segments.size()) index = m_segments.size() - 1;
    const qreal local = scaled - index;
    const CurveSegment& s = m_segments.at(index);
    // 三次贝塞尔导数：3(1-t)²(C1-P0) + 6(1-t)t(C2-C1) + 3t²(P3-C2)。
    // 只取方向（箭头/手柄），全局参数的 3 倍缩放不影响方向。
    const qreal u = 1.0 - local;
    return 3 * u * u * (s.c1 - s.p0) +
           6 * u * local * (s.c2 - s.c1) +
           3 * local * local * (s.p3 - s.c2);
}

qreal MindMapRelationshipItem::projectToCurve(const QPointF& scenePos) const {
    if (m_curvePath.isEmpty()) return m_labelT;
    qreal bestT = m_labelT;
    qreal bestDist = std::numeric_limits<qreal>::max();
    const int samples = 128;
    for (int i = 0; i <= samples; ++i) {
        const qreal t = qreal(i) / samples;
        const QPointF d = curvePointAt(t) - scenePos;
        const qreal dist = d.x() * d.x() + d.y() * d.y();
        if (dist < bestDist) {
            bestDist = dist;
            bestT = t;
        }
    }
    return bestT;
}

QPolygonF MindMapRelationshipItem::arrowHeadPolygon(const QPointF& tip, const QPointF& direction) const {
    QPolygonF head;
    const qreal len = std::sqrt(QPointF::dotProduct(direction, direction));
    if (len < 1e-9) return head;
    const QPointF d = direction / len;
    const QPointF back = tip - d * ARROW_LENGTH;
    const QPointF perp(-d.y(), d.x());
    head << tip << (back + perp * ARROW_HALF_WIDTH) << (back - perp * ARROW_HALF_WIDTH);
    return head;
}

// ============================================================
// 标签编辑
// ============================================================

void MindMapRelationshipItem::startLabelEdit() {
    if (m_labelEditor) return; // 已在编辑
    m_labelEditor = new RelationshipLabelEditor(this);
    const MindMapStyle& st = summaryStyle();
    m_labelEditor->setFont(st.font());
    m_labelEditor->setDefaultTextColor(st.textColor);
    m_labelEditor->setPlainText(m_label);
    updateGeometry(); // 胶囊按编辑器尺寸重算并定位编辑器
    // 全选已有文字，直接输入即覆盖。
    QTextCursor cursor = m_labelEditor->textCursor();
    cursor.select(QTextCursor::Document);
    m_labelEditor->setTextCursor(cursor);
    m_labelEditor->setFocus();
}

void MindMapRelationshipItem::commitLabelEdit(bool accept) {
    if (!m_labelEditor) return;
    const QString text = m_labelEditor->toPlainText();
    RelationshipLabelEditor* editor = m_labelEditor;
    m_labelEditor = nullptr;
    editor->markFinished();
    editor->setParentItem(nullptr);
    if (editor->scene()) editor->scene()->removeItem(editor);
    delete editor;
    if (accept) {
        setLabel(text.trimmed()); // 清空文字提交 = 删除标签
    } else {
        updateGeometry();
    }
}

void MindMapRelationshipItem::onEditorTextChanged() {
    updateGeometry();
}

// ============================================================
// 绘制
// ============================================================

const MindMapStyle& MindMapRelationshipItem::summaryStyle() const {
    // 标签样式与概要节点完全一致（用户指定复用概要样式，不另写一套）：
    // 取根节点文档级样式里的 summary 档，主题/彩虹切换时自动跟随。
    const MindMapNode* root = nullptr;
    if (MindMapNode::isLive(m_fromNode)) root = m_fromNode->getRoot();
    else if (MindMapNode::isLive(m_toNode)) root = m_toNode->getRoot();
    if (root) return root->levelStyles().summary;
    static const MindMapStyle fallback = [] {
        MindMapLevelStyles styles;
        return styles.summary;
    }();
    return fallback;
}

QRectF MindMapRelationshipItem::boundingRect() const {
    return m_cachedBoundingRect;
}

QPainterPath MindMapRelationshipItem::shape() const {
    // 命中带：曲线加粗描边 + 箭头 + 标签胶囊。本图元不接收鼠标事件，
    // shape() 只服务于场景 items() 查询（视图据此做命中测试）。
    QPainterPath path;
    if (!m_curvePath.isEmpty()) {
        QPainterPathStroker stroker;
        stroker.setWidth(CURVE_HIT_WIDTH);
        stroker.setCapStyle(Qt::RoundCap);
        stroker.setJoinStyle(Qt::RoundJoin);
        path = stroker.createStroke(m_curvePath);
        if (m_arrowAtTo) {
            const QPolygonF head = arrowHeadPolygon(m_anchorTo, tangentAt(1.0));
            if (!head.isEmpty()) path.addPolygon(head);
        }
        if (m_arrowAtFrom) {
            const QPolygonF head = arrowHeadPolygon(m_anchorFrom, -tangentAt(0.0));
            if (!head.isEmpty()) path.addPolygon(head);
        }
    }
    if (!m_labelRect.isEmpty()) path.addRect(m_labelRect);
    return path;
}

void MindMapRelationshipItem::paint(QPainter* painter, const QStyleOptionGraphicsItem*, QWidget*) {
    painter->setRenderHint(QPainter::Antialiasing);
    if (m_curvePath.isEmpty()) return;
    const QColor lineColor = m_isSelected ? MindMapNode::themeHighlight()
                                          : curveColor();
    QPen pen(lineColor, curveWidth(), curvePenStyle(), Qt::RoundCap, Qt::RoundJoin);
    painter->setPen(pen);
    painter->setBrush(Qt::NoBrush);
    painter->drawPath(m_curvePath);
    // 箭头：指向各自端点节点（单向 from→to 只在 to 端画）。
    painter->setPen(Qt::NoPen);
    painter->setBrush(lineColor);
    if (m_arrowAtTo) {
        const QPolygonF head = arrowHeadPolygon(m_anchorTo, tangentAt(1.0));
        if (!head.isEmpty()) painter->drawPolygon(head);
    }
    if (m_arrowAtFrom) {
        const QPolygonF head = arrowHeadPolygon(m_anchorFrom, -tangentAt(0.0));
        if (!head.isEmpty()) painter->drawPolygon(head);
    }
    // 标签胶囊（编辑中由编辑器叠在上面画文字，这里只画底）。
    if (!m_labelRect.isEmpty()) {
        const MindMapStyle& st = summaryStyle();
        QPainterPath capsule;
        const qreal radius = qMin<qreal>(LABEL_CORNER_RADIUS, m_labelRect.height() / 2.0);
        capsule.addRoundedRect(m_labelRect, radius, radius);
        // 颜色/字体与概要节点同源；胶囊小，边框按比例减细（2px）。
        painter->setPen(QPen(st.effectiveBorderColor(), 2.0,
                             Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        painter->setBrush(st.fillColor);
        painter->drawPath(capsule);
        if (!m_labelEditor) {
            painter->setPen(QPen(st.textColor));
            painter->setFont(st.font());
            painter->drawText(m_labelRect, Qt::AlignCenter, m_label);
        }
    }
    // 选中手柄（仅选中时显示）：端点=空心圆（拖动改挂到另一节点），
    // 弯度=实心圆（拖动弯曲线；自动模式下位于默认曲线 1/3、2/3 处）。
    if (m_isSelected && !m_curvePath.isEmpty()) {
        for (int i = 0; i < 2; ++i) {
            const QPointF p = endpointHandlePos(i);
            painter->setPen(QPen(MindMapNode::themeHighlight(), 2.0));
            painter->setBrush(MindMapNode::themeNodeFill());
            painter->drawEllipse(p, ENDPOINT_HANDLE_RADIUS, ENDPOINT_HANDLE_RADIUS);
        }
        for (int i = 0; i < 2; ++i) {
            const QPointF p = bendHandlePos(i);
            painter->setPen(Qt::NoPen);
            painter->setBrush(MindMapNode::themeHighlight());
            painter->drawEllipse(p, BEND_HANDLE_RADIUS, BEND_HANDLE_RADIUS);
        }
    }
}
