#include "MindMapNode.h"
#include "MindMapNodeGeometry.h"
#include "MindMapSummaryItem.h"
#include "MindMapRelationshipItem.h"
#include "MindMapImageItem.h"
#include "MindMapIO.h"
#include "MindMapFormulaDialog.h"
#include "MindMapCommands.h"
#include "MindMapView.h"
#include "MindMapHoverTracker.h"
#include "PerformanceMetrics.h"
#include <QPainter>
#include <QPainterPath>
#include <QGraphicsScene>
#include <QGraphicsSceneMouseEvent>
#include <QTextCursor>
#include <QTextDocumentFragment>
#include <QTextFragment>
#include <QTextBlock>
#include <QTextLayout>
#include <QApplication>
#include <QGuiApplication>
#include <QInputMethod>
#include <QGraphicsView>
#include <QLineF>
#include <QObject>
#include <QMenu>
#include <QTextOption>
#include <QTextBlockFormat>
#include <QTextDocument>
#include <QFontMetricsF>
#include <QSettings>
#include <algorithm>

// ==================== 静态成员 ====================
QUndoStack* MindMapNode::s_undoStack = nullptr;
QJsonObject MindMapNode::s_clipboardData;
bool MindMapNode::s_hasClipboard = false;
bool MindMapNode::s_darkMode = false;

namespace {

// 存活登记表：见 MindMapNode.h 里 isLive() 的说明。
QSet<const MindMapNode*>& nodeLiveRegistry() {
    static QSet<const MindMapNode*> registry;
    return registry;
}

}  // namespace

bool MindMapNode::isLive(const MindMapNode* node) {
    if (!node) return false;
    return nodeLiveRegistry().contains(node);
}

// ==================== 全局辅助 ====================

MindMapNode* MindMapNode::findEditingNode(QGraphicsScene* scene) {
    if (!scene) return nullptr;
    for (auto* item : scene->items()) {
        if (auto* node = dynamic_cast<MindMapNode*>(item)) {
            if (node->isEditing()) return node;
        }
    }
    return nullptr;
}

// 【新增】辅助函数：将相邻的文本块合并为一个
// 策略：只合并连续的文本块，非文本块作为分隔
// 例如: {text1}{text2}{image}{text3} -> {text1+text2}{image}{text3}
QString MindMapNode::mergeHtmlBlocks(const QVector<TextBlock*>& blocks) {
    if (blocks.isEmpty()) return "";
    if (blocks.size() == 1) return blocks[0]->toHtml();

    // 用逐段落复制代替 HTML 往返，保证段落级格式（对齐/行距/缩进）不丢失
    QTextDocument mergedDoc;
    mergedDoc.setDefaultFont(blocks.first()->textItem()->document()->defaultFont());
    QTextCursor cursor(&mergedDoc);
    for (int i = 0; i < blocks.size(); ++i) {
        TextBlock::copyParagraphs(cursor, blocks[i]->textItem()->document(), i == 0);
    }
    return mergedDoc.toHtml();
}

// 【新增】进入编辑时：只合并相邻的文本块
// 例如: {text1}{text2}{image}{text3} -> {text1+text2}{image}{text3}
// 返回包含原始 block 所在组合并后的 TextBlock 指针
TextBlock* MindMapNode::mergeTextBlocksForEditing(TextBlock* originalBlock) {
    // 按相邻文本块分组，每组分别合并
    // 遍历 m_blocks，找到所有连续的文本块区间
    struct TextGroup {
        int startIndex;      // 在 m_blocks 中的起始索引
        int count;           // 连续文本块的数量
        QVector<TextBlock*> blocks;
    };
    QVector<TextGroup> groups;

    for (int i = 0; i < m_blocks.size(); ++i) {
        if (m_blocks[i]->type() == BlockType::Text) {
            if (groups.isEmpty() || groups.last().startIndex + groups.last().count != i) {
                // 开始一个新的连续文本块组
                TextGroup group;
                group.startIndex = i;
                group.count = 1;
                group.blocks.append(static_cast<TextBlock*>(m_blocks[i]));
                groups.append(group);
            } else {
                // 延续上一个连续组
                groups.last().count++;
                groups.last().blocks.append(static_cast<TextBlock*>(m_blocks[i]));
            }
        }
    }

    TextBlock* resultBlock = nullptr;

    // 从后往前处理每组，避免索引变化问题
    for (int g = groups.size() - 1; g >= 0; --g) {
        const TextGroup& group = groups[g];
        if (group.blocks.size() <= 1) {
            // 单个文本块不需要合并，检查是否是原始块所在的组
            if (group.blocks.contains(originalBlock)) {
                resultBlock = group.blocks.first();
            }
            continue;
        }

        // 合并这组相邻文本块
        QString mergedHtml = mergeHtmlBlocks(group.blocks);
        TextBlock* mergedBlock = new TextBlock(this);
        mergedBlock->setHtml(mergedHtml);

        // 检查原始块是否在这组中
        if (group.blocks.contains(originalBlock)) {
            resultBlock = mergedBlock;
        }

        // 删除这组中的所有旧文本块
        for (auto* tb : group.blocks) {
            if (QGraphicsItem* gi = tb->graphicsItem()) {
                m_childOldZValues.remove(gi);
            }
            if (m_selectedBlock == tb) m_selectedBlock = nullptr;
            if (m_editingTextBlock == tb) m_editingTextBlock = nullptr;
            delete tb;
        }

        // 在组的起始位置插入合并后的块
        m_blocks.insert(group.startIndex, mergedBlock);
        // 删除原来组中剩余的块（已经 delete 了，这里只是从列表移除）
        for (int i = 0; i < group.count; ++i) {
            m_blocks.removeAt(group.startIndex + 1);
        }
    }

    calcNodeSize();
    updateBlockLayout();
    return resultBlock;
}

// 【新增】退出编辑时：按段落拆分每个合并后的文本块
// 注意：每个之前被合并的相邻文本块组现在是一个单独的文本块，按段落拆分它
void MindMapNode::splitTextBlocksAfterEditing() {
    // 从后往前处理，避免索引变化
    for (int i = m_blocks.size() - 1; i >= 0; --i) {
        if (m_blocks[i]->type() != BlockType::Text) continue;

        TextBlock* textBlock = static_cast<TextBlock*>(m_blocks[i]);
        QTextDocument* doc = textBlock->textItem()->document();
        int paragraphCount = doc->blockCount();
        if (paragraphCount <= 1) continue;  // 只有一个段落，不需要拆分

        // 收集光标位置信息
        int cursorPos = textBlock->cursorPosition();
        int targetBlockIndex = 0;
        int targetBlockPos = 0;

        // 按段落拆分
        QVector<TextBlock*> newBlocks;
        for (int p = 0; p < paragraphCount; ++p) {
            QTextBlock para = doc->findBlockByNumber(p);
            int blockStart = para.position();
            int blockEnd = blockStart + para.length() - 1;  // 去掉段落结尾的换行符

            // 提取该段落的 HTML
            QTextCursor extractCursor(doc);
            extractCursor.setPosition(blockStart);
            extractCursor.setPosition(blockEnd, QTextCursor::KeepAnchor);
            QString paraHtml = extractCursor.selection().toHtml();

            // 如果段落为空，创建空文本块
            if (paraHtml.isEmpty() || para.text().isEmpty()) {
                paraHtml = "<p></p>";
            }

            TextBlock* newBlock = new TextBlock(this);
            newBlock->setHtml(paraHtml);
            newBlocks.append(newBlock);

            // 计算光标应该落在哪个新块中
            if (cursorPos >= blockStart && cursorPos <= blockEnd) {
                targetBlockIndex = p;
                targetBlockPos = cursorPos - blockStart;
            }
        }

        // 从 z-value 备份中移除旧块的 item
        if (QGraphicsItem* gi = textBlock->graphicsItem()) {
            m_childOldZValues.remove(gi);
        }
        if (m_selectedBlock == textBlock) m_selectedBlock = nullptr;
        if (m_editingTextBlock == textBlock) m_editingTextBlock = nullptr;
        delete textBlock;

        // 在原位置插入拆分后的块
        m_blocks.removeAt(i);
        for (int j = newBlocks.size() - 1; j >= 0; --j) {
            m_blocks.insert(i, newBlocks[j]);
        }
    }

    calcNodeSize();
    updateBlockLayout();
}

QVector<MindMapBlock*> MindMapNode::splitTextBlocksForMediaDrag() {
    QVector<MindMapBlock*> original = m_blocks;
    m_mediaDragTransientBlocks.clear();
    for (int i = m_blocks.size() - 1; i >= 0; --i) {
        if (m_blocks[i]->type() != BlockType::Text) continue;
        auto* textBlock = static_cast<TextBlock*>(m_blocks[i]);
        QTextDocument* doc = textBlock->textItem()->document();
        if (doc->blockCount() <= 1) continue;
        QVector<TextBlock*> paragraphs;
        for (int p = 0; p < doc->blockCount(); ++p) {
            const QTextBlock para = doc->findBlockByNumber(p);
            auto* part = new TextBlock(this);
            QTextDocument* partDoc = part->textItem()->document();
            // 继承原文档的默认字体与默认字色：没有显式字符格式的文字
            // （编辑时新敲入的内容）否则会回落到应用默认字体
            partDoc->setDefaultFont(doc->defaultFont());
            part->textItem()->setDefaultTextColor(textBlock->textItem()->defaultTextColor());
            // 逐段落复制（含 QTextBlockFormat），不再用 selection().toHtml()
            QTextCursor dst(partDoc);
            dst.movePosition(QTextCursor::Start);
            TextBlock::copyParagraph(dst, para, doc, true);
            paragraphs.append(part);
            m_mediaDragTransientBlocks.append(part);
        }
        m_blocks.removeAt(i);
        textBlock->textItem()->setVisible(false);
        for (TextBlock* part : paragraphs) part->textItem()->setVisible(true);
        for (int p = paragraphs.size() - 1; p >= 0; --p) m_blocks.insert(i, paragraphs[p]);
    }
    invalidateSerializationCache();
    calcNodeSize();
    updateBlockLayout();
    return original;
}

QVector<MindMapBlock*> MindMapNode::takeMediaDragTransientBlocks() {
    QVector<MindMapBlock*> blocks = m_mediaDragTransientBlocks;
    m_mediaDragTransientBlocks.clear();
    return blocks;
}

void MindMapNode::mergeAdjacentTextBlocksForMediaDrag() {
    for (int i = m_blocks.size() - 1; i > 0; --i) {
        if (m_blocks[i]->type() != BlockType::Text || m_blocks[i - 1]->type() != BlockType::Text)
            continue;
        auto* previous = static_cast<TextBlock*>(m_blocks[i - 1]);
        auto* current = static_cast<TextBlock*>(m_blocks[i]);
        // 就地把 current 的段落追加到 previous 的文档里：
        // 保留 previous 的文档（默认字体/默认字色），并逐段复制段落格式，
        // 避免 mergeHtmlBlocks 走 HTML 时丢掉 align / line-height。
        QTextCursor cursor(previous->textItem()->document());
        cursor.movePosition(QTextCursor::End);
        TextBlock::copyParagraphs(cursor, current->textItem()->document(), false);
        if (m_selectedBlock == current) m_selectedBlock = previous;
        if (m_editingTextBlock == current) m_editingTextBlock = previous;
        m_childOldZValues.remove(current->graphicsItem());
        m_blocks.removeAt(i);
        current->textItem()->setVisible(false);
        // Keep detached blocks alive so the undo command can restore the exact objects.
    }
    invalidateSerializationCache();
    calcNodeSize();
    updateBlockLayout();
}

void MindMapNode::restoreBlockSequence(const QVector<MindMapBlock*>& blocks) {
    m_blocks = blocks;
    for (MindMapBlock* block : m_blocks) {
        block->setParentNode(this);
        if (QGraphicsItem* item = block->graphicsItem()) {
            if ((block->type() == BlockType::Image || block->type() == BlockType::Formula) &&
                item->parentItem() != this) {
                item->setParentItem(this);
            }
            item->setVisible(true);
        }
    }
    invalidateSerializationCache();
    calcNodeSize();
    updateBlockLayout();
}

static void notifyViewButtonState(MindMapNode* node) {
    if (!node || !node->scene()) return;
    if (!node->scene()->views().isEmpty()) {
        if (auto* view = dynamic_cast<MindMapView*>(node->scene()->views().first())) {
            view->updateInsertImageButtonState();
        }
    }
}

static void collectNodes(MindMapNode* node, QVector<MindMapNode*>& out) {
    if (!node) return;
    out.append(node);
    if (node->isExpanded()) {
        for (auto* child : node->childNodes()) {
            collectNodes(child, out);
        }
    }
}

static bool compareNodeX(MindMapNode* a, MindMapNode* b) {
    return a->x() < b->x();
}

// 定义在布局段落里，概要节点定位时需要提前用到。
static void refreshSubtreeNodeSizes(MindMapNode* node);

// 概要素的父节点子树在场景里的最右边界（不含右端节点自己的子节点以外的任何东西，
// 也绝不含任何概要素——否则概要素会把作用框越推越宽，形成自反馈）。
static qreal topicRightEdge(MindMapNode* node) {
    if (!node) return 0;
    qreal right = node->mapRectToScene(node->rect()).right();
    if (node->isExpanded()) {
        for (auto* child : node->childNodes()) {
            right = qMax(right, topicRightEdge(child));
        }
    }
    return right;
}

// 区间内某个节点「整棵子树」（含自身）在场景里的上下极值。
// 作用框要把概览的子树一起框住，所以不能只看端点节点自己的矩形。
static void topicVerticalExtent(MindMapNode* node, qreal* top, qreal* bottom) {
    if (!node) return;
    const QRectF rect = node->mapRectToScene(node->rect());
    *top = qMin(*top, rect.top());
    *bottom = qMax(*bottom, rect.bottom());
    if (node->isExpanded()) {
        for (auto* child : node->childNodes()) {
            topicVerticalExtent(child, top, bottom);
        }
        // 节点自己的概要子树也在它的纵向范围内：外层概要（或上层节点的
        // 概要）要把这些子树一起框住，否则作用框会切掉内层概要子树。
        for (auto* summary : node->summaryNodes()) {
            if (summary) topicVerticalExtent(summary, top, bottom);
        }
    }
}

// 计算概要覆盖区间的几何。端点全部是同一父节点下的普通兄弟节点。
// 返回 false 表示区间当前无法解析（端点丢失或区间为空）。
static bool resolveCoverRange(MindMapNode* summary, MindMapNode** first, MindMapNode** last) {
    *first = nullptr;
    *last = nullptr;
    if (!summary || !summary->parentNode()) return false;

    MindMapNode* parent = summary->parentNode();
    const QVector<MindMapNode*> siblings = parent->childNodes();
    if (siblings.isEmpty()) return false;

    // 下标才是权威：插入/删除兄弟时由 addChild/insertChild/removeChild 统一维护，
    // 指针只是外部查询用的缓存。缓存可能是兄弟节点被删除后遗留的悬空指针，
    // 所以回落到指针之前必须先用存活登记确认它还在。
    int fi = summary->coverFirstIndex();
    int li = summary->coverLastIndex();
    if (fi < 0 && MindMapNode::isLive(summary->coverFirst())) {
        fi = siblings.indexOf(summary->coverFirst());
    }
    if (li < 0 && MindMapNode::isLive(summary->coverLast())) {
        li = siblings.indexOf(summary->coverLast());
    }

    // 区间退化时按单节点处理，再夹紧到合法下标。
    if (fi < 0 && li >= 0) fi = li;
    if (li < 0 && fi >= 0) li = fi;
    if (fi < 0 || li < 0) return false;
    if (fi > li) return false;   // 区间已空：由命令层负责清理这条概要

    fi = qBound(0, fi, siblings.size() - 1);
    li = qBound(0, li, siblings.size() - 1);

    *first = siblings.at(fi);
    *last = siblings.at(li);
    return *first && *last;
}

// ==================== 构造 / 析构 ====================

MindMapNode::MindMapNode(const QString& text, MindMapNode* parent)
    : QGraphicsRectItem(nullptr), m_parent(parent), m_editingTextBlock(nullptr) {
    nodeLiveRegistry().insert(this);
    setFlag(QGraphicsItem::ItemIsSelectable, false);
    setFlag(QGraphicsItem::ItemIsFocusable);

    // 创建初始文本块
    TextBlock* textBlock = new TextBlock(this);
    textBlock->setPlainText(text);
    m_blocks.append(textBlock);

    calcNodeSize();

    if (m_parent) {
        m_parent->addChild(this);
    }
    applyStyle(styleForCurrentLevel(), false);
}

MindMapNode::~MindMapNode() {
    nodeLiveRegistry().remove(this);

    // 关系连线兜底回收：正常路径由命令的 RelationshipPrune 在删除前
    // 摘除；这里只兜「仍挂在文档树上却直接析构」的端点（此时 m_parent
    // 尚在，能沿父链找到根）。本节点连同子孙即将一起消失，故按子树
    // 匹配端点。
    if (m_parent) {
        if (MindMapNode* root = getRoot()) root->removeRelationshipsTouchingSubtree(this);
    }

    if (m_hoverOwner) {
        MindMapHoverTracker* hoverOwner = m_hoverOwner;
        m_hoverOwner = nullptr;
        hoverOwner->forgetNode(this);
    }

    // 视图为节点/作用框保留了一批反向裸指针（拖动、框选、概要边界拖拽、
    // 悬停作用框、连线起点与端点拖动原节点）。撤销删除时子树已被
    // removeItem 摘出场景，此时 scene() 是空指针，旧写法靠 scene()->views()
    // 一个视图都通知不到，裸指针就留在了视图里 —— 下一次 mouseMove 解引用
    // 即 0xc0000005 闪退。改为按存活视图表无条件通知。
    MindMapView::notifyNodeGoingAway(this);
    if (m_summaryItem) MindMapView::notifySummaryItemGoingAway(m_summaryItem);

    if (m_parent) {
        // 概要节点挂在 m_summaries 上，普通节点的 m_children 里没有它。
        if (isSummary()) m_parent->removeSummary(this);
        else m_parent->removeChild(this);
    }

    // 作用框/括号是挂在场景上的独立图元，必须在这里显式回收。
    detachSummaryItem();

    // 关系连线图元由根节点持有。根析构时子节点的 m_parent 会先被置空，
    // 端点析构将找不到根，所以必须在这里、子节点消亡之前整体回收
    // （连线析构会自行通知视图 forgetRelationshipItem 并从场景摘除）。
    // 非根节点走到这里时列表必为空（连线只挂根）。
    if (m_parent == nullptr) {
        QVector<MindMapRelationshipItem*> relationships = m_relationshipItems;
        m_relationshipItems.clear();
        for (auto* rel : relationships) {
            delete rel;
        }
    }

    // 【修复】清理所有 Block 之前，先解除 Image/Formula item 的 Qt 父子关系
    // 避免 block 析构时和 MindMapNode 析构时的 double-free
    for (auto* block : m_blocks) {
        if (block->type() == BlockType::Image) {
            auto* ib = static_cast<ImageBlock*>(block);
            if (ib->imageItem()) {
                ib->imageItem()->setParentItem(nullptr);
            }
        } else if (block->type() == BlockType::Formula) {
            auto* fb = static_cast<FormulaBlock*>(block);
            if (fb->pixmapItem()) {
                fb->pixmapItem()->setParentItem(nullptr);
            }
        }
    }

    // 清理所有 Block
    for (auto* block : m_blocks) {
        delete block;
    }
    m_blocks.clear();

    for (auto* edge : m_edgeItems) {
        if (edge && edge->scene()) edge->scene()->removeItem(edge);
        delete edge;
    }
    m_edgeItems.clear();

    QVector<MindMapNode*> childrenCopy = m_children;
    m_children.clear();
    for (auto* child : childrenCopy) {
        child->m_parent = nullptr;
        delete child;
    }

    // 概要节点没有子节点（需求上不允许再给概要做概要），但保险起见一并回收。
    QVector<MindMapNode*> summariesCopy = m_summaries;
    m_summaries.clear();
    for (auto* summary : summariesCopy) {
        summary->m_parent = nullptr;
        delete summary;
    }
}

// ==================== boundingRect 扩展 ====================

QRectF MindMapNode::boundingRect() const {
    return MindMapNodeGeometry::boundingRect(rect(), !m_children.isEmpty(),
                                             HIGHLIGHT_MARGIN, 3.0,
                                             H_GAP / 2, INDICATOR_HIT_RADIUS);
}

QPainterPath MindMapNode::shape() const {
    QPainterPath path;
    if (m_shape == MindMapNodeShape::Rect) path.addRect(rect());
    else path.addRoundedRect(rect(), CORNER_RADIUS, CORNER_RADIUS);

    // QGraphicsScene::items(point) uses shape() for hit testing.  The
    // expand/collapse indicator is painted just outside the node rectangle,
    // so include its clickable area here as well as in boundingRect().
    if (!m_children.isEmpty()) {
        const QPointF center(rect().width() + H_GAP / 2, rect().height() / 2);
        path.addEllipse(center, INDICATOR_HIT_RADIUS, INDICATOR_HIT_RADIUS);
    }
    return path;
}

MindMapNode* MindMapNode::styleRoot() const {
    const MindMapNode* node = this;
    while (node->m_parent) node = node->m_parent;
    return const_cast<MindMapNode*>(node);
}

int MindMapNode::styleLevel() const {
    int depth = 0;
    for (const MindMapNode* node = m_parent; node; node = node->m_parent) ++depth;
    return depth == 0 ? 0 : (depth == 1 ? 1 : 2);
}

int MindMapNode::styleBranchIndex() const {
    // 根节点本身不属于任何分支；连到根上的那层（1 级）按它在根的子列表里的位置取色。
    if (!m_parent) return -1;
    const MindMapNode* branch = this;
    while (branch->m_parent && branch->m_parent->m_parent) {
        branch = branch->m_parent;
    }
    const MindMapNode* root = branch->m_parent;
    if (!root) return -1;
    // 概要不挂在 m_children 里，indexOf 只会得到 -1。概要自己（直接挂在根上时）
    // 和它的子节点都要沿用「被概括区间首节点」所在的分支，否则概要子树会退回
    // 第 0 个分支的颜色。
    if (branch->isSummary()) {
        const int probe = branch->m_coverFirstIndex >= 0 ? branch->m_coverFirstIndex
                                                         : branch->m_coverLastIndex;
        if (probe >= 0 && probe < root->m_children.size()) {
            const MindMapNode* first = root->m_children.at(probe);
            return first == this ? -1 : first->styleBranchIndex();
        }
        return -1;
    }
    const int index = root->m_children.indexOf(const_cast<MindMapNode*>(branch));
    return index < 0 ? 0 : index;
}

MindMapStyle MindMapNode::styleForCurrentLevel() const {
    const MindMapLevelStyles& styles = styleRoot()->m_levelStyles;
    // 概要节点不参与层级配色，始终用独立的概要样式（白底、独立字号）。
    // 但开启彩虹分支时，边框与字色跟着所属分支走：
    //   边框 = 该分支「1 级子节点」的填充色；
    //   字色 = 该分支「2 级及更深」节点的字色。
    if (isSummary()) {
        // 填充沿用用户在设置里给概要配的颜色（出厂是白色），这里只派生边框与字色。
        MindMapStyle s = styles.summary;
        if (!styles.rainbow.enabled || !m_parent) {
            // 不开彩虹：默认黑框黑字（出厂样式本身就是黑框黑字，用户改过就按用户的）。
            return s;
        }
        // 概要自己不在 m_children 里，styleBranchIndex() 会把父节点当成分支，
        // 所以改用「区间第一个节点」所在的分支，这样概括根节点的子节点时也对得上。
        int branch = styleBranchIndex();
        const int count = m_parent->m_children.size();
        const int probe = m_coverFirstIndex >= 0 ? m_coverFirstIndex : m_coverLastIndex;
        if (count > 0 && probe >= 0 && probe < count) {
            branch = m_parent->m_children.at(probe)->styleBranchIndex();
        }
        const MindMapStyle branchHead = styles.rainbow.styleFor(styles.firstChild, branch, 1);
        const MindMapStyle branchDeep = styles.rainbow.styleFor(styles.deeper, branch, 2);
        if (branchHead.fillColor.isValid()) s.borderColor = branchHead.fillColor;
        if (branchDeep.textColor.isValid()) s.textColor = branchDeep.textColor;
        s.borderFollowsFill = false;
        return s;
    }
    const int level = styleLevel();
    const MindMapStyle& base =
        level == 0 ? styles.root : (level == 1 ? styles.firstChild : styles.deeper);
    // 彩虹分支只改填充 / 边框 / 字色三个角色，字号、行距、形状仍取层级样式，
    // 因此开关彩虹不会影响节点尺寸与布局。
    if (!styles.rainbow.enabled || level == 0) return base;
    return styles.rainbow.styleFor(base, styleBranchIndex(), level);
}

void MindMapNode::reapplyStylesToSubtree() {
    applyStyle(styleForCurrentLevel());
    for (auto* child : m_children) {
        if (child) child->reapplyStylesToSubtree();
    }
    for (auto* summary : m_summaries) {
        if (summary) summary->reapplyStylesToSubtree();
    }
}

const MindMapLevelStyles& MindMapNode::levelStyles() const { return styleRoot()->m_levelStyles; }
MindMapLevelStyles& MindMapNode::levelStyles() {
    MindMapNode* root = styleRoot();
    root->invalidateSerializationCache();
    return root->m_levelStyles;
}
void MindMapNode::setLevelStyles(const MindMapLevelStyles& styles) {
    MindMapNode* root = styleRoot();
    root->m_levelStyles = styles;
    root->invalidateSerializationCache();
}

void MindMapNode::invalidateSerializationCache() {
    m_serializationCache = QJsonObject();
    m_hasSerializationCache = false;
}

void MindMapNode::setSerializationCache(const QJsonObject& cache) {
    m_serializationCache = cache;
    m_hasSerializationCache = true;
}

void MindMapNode::applyStyle(const MindMapStyle& style, bool updateText, bool respectExplicitTextFormats) {
    m_fillColor = style.fillColor;
    m_borderColor = style.effectiveBorderColor();
    m_borderWidth = style.borderWidth;
    m_textColor = style.textColor;
    m_shape = style.shape;
    if (updateText) {
        // 打开文件时不要用样式默认值覆盖文件里显式保存的段落/字符格式
        const bool preserveExplicit = respectExplicitTextFormats || MindMapIO::isLoading();
        for (auto* block : m_blocks) {
            if (block->type() != BlockType::Text) continue;
            auto* textBlock = static_cast<TextBlock*>(block);
            QTextDocument* document = textBlock->textItem()->document();
            // 把“用户手动切换的粗体/常规”与“沿用样式字重”区分开：
            // 段落里显式写出的字重若与旧默认字重不同，就是手动格式，换层级/样式时要保留；
            // 与旧默认相同（含 Qt 加载 HTML 时把 body 字重摊到每个片段的情况）则跟着样式走。
            QVector<QPair<int, QPair<int, int>>> manualWeights; // 起点、长度、字重
            if (!preserveExplicit) {
                const int oldDefaultWeight = textBlock->textItem()->font().weight();
                for (QTextBlock paragraph = document->begin(); paragraph.isValid();
                     paragraph = paragraph.next()) {
                    for (auto it = paragraph.begin(); !it.atEnd(); ++it) {
                        const QTextFragment fragment = it.fragment();
                        if (!fragment.isValid()) continue;
                        const QTextCharFormat format = fragment.charFormat();
                        if (format.hasProperty(QTextFormat::FontWeight) &&
                            format.fontWeight() != oldDefaultWeight) {
                            manualWeights.append(qMakePair(fragment.position(),
                                                           qMakePair(fragment.length(), format.fontWeight())));
                        }
                    }
                }
            }
            textBlock->textItem()->setFont(style.font());
            textBlock->textItem()->setDefaultTextColor(style.textColor);
            if (!preserveExplicit) {
                // Character formats embedded in HTML override item defaults.
                QTextCharFormat charFormat;
                charFormat.setFontFamilies({style.font().family()});
                charFormat.setFontPointSize(style.font().pointSizeF());
                charFormat.setFontWeight(static_cast<QFont::Weight>(style.font().weight()));
                charFormat.setForeground(style.textColor);
                QTextCursor textCursor(document);
                textCursor.select(QTextCursor::Document);
                textCursor.mergeCharFormat(charFormat);
                // 恢复手动字重（样式默认字重不固定在文字里，让下一次层级变化还能生效）。
                for (const auto& range : manualWeights) {
                    QTextCursor cursor(document);
                    cursor.setPosition(range.first);
                    cursor.setPosition(range.first + range.second.first, QTextCursor::KeepAnchor);
                    QTextCharFormat manual;
                    manual.setFontWeight(static_cast<QFont::Weight>(range.second.second));
                    cursor.mergeCharFormat(manual);
                }
            }
            for (QTextBlock paragraph = document->begin(); paragraph.isValid(); paragraph = paragraph.next()) {
                QTextBlockFormat format = paragraph.blockFormat();
                // 打开文件时保留文档里显式存下来的对齐/行距，别用主题默认值覆盖
                // （主题切换、层级变化等其它路径仍然强制套用样式）。
                if (preserveExplicit &&
                    (format.hasProperty(QTextFormat::BlockAlignment) ||
                     format.hasProperty(QTextFormat::LineHeight))) {
                    continue;
                }
                format.setAlignment(style.alignment);
                format.setLineHeight(style.lineSpacing * 100.0, QTextBlockFormat::ProportionalHeight);
                QTextCursor cursor(paragraph);
                cursor.setBlockFormat(format);
            }
        }
    }
    calcNodeSize();
    update();
}

void MindMapNode::applyLevelStyles(const MindMapLevelStyles& styles) {
    MindMapNode* root = styleRoot();
    root->m_levelStyles = styles;
    root->invalidateSerializationCache();
    std::function<void(MindMapNode*)> visit = [&](MindMapNode* node) {
        if (!node) return;
        node->applyStyle(node->styleForCurrentLevel());
        for (auto* child : node->m_children) visit(child);
        // 概要节点不在 m_children 里，但同样要跟着主题换样式。
        for (auto* summary : node->m_summaries) visit(summary);
    };
    visit(root);
}

// ==================== 基础操作 ====================

void MindMapNode::addChild(MindMapNode* child) {
    if (!m_children.contains(child)) {
        prepareGeometryChange();
        m_children.append(child);
        child->m_parent = this;
        // The child may already have descendants when it is attached (for
        // example during file loading). Refresh the whole subtree now that
        // every node has its real parent and level.
        std::function<void(MindMapNode*)> refreshStyles =
            [&](MindMapNode* node) {
                if (!node) return;
                node->applyStyle(node->styleForCurrentLevel());
                for (auto* descendant : node->m_children) {
                    refreshStyles(descendant);
                }
                // 概要不在 m_children 里，但同样依赖父链查样式：反序列化时子树
                // 先挂在游离节点上刷过一次，这里必须一起重刷，否则概要及其子节点
                // 会保留“未开彩虹”的默认配色。
                for (auto* summary : node->m_summaries) {
                    refreshStyles(summary);
                }
            };
        refreshStyles(child);
        // 【修复】如果父节点当前处于折叠状态，新子节点应同步隐藏
        if (!m_expanded) {
            child->setVisible(false);
            child->setSubtreeVisible(false);
        }
    }
}
void MindMapNode::insertChild(int index, MindMapNode* child) {
    if (!child || m_children.contains(child)) return;
    prepareGeometryChange();
    if (index < 0) index = 0;
    if (index > m_children.size()) index = m_children.size();
    m_children.insert(index, child);
    child->m_parent = this;
    // 概要区间按兄弟下标记录，插入点之后的所有区间端点都要右移一格。
    for (auto* summary : m_summaries) {
        if (!summary) continue;
        if (summary->m_coverFirstIndex >= index) ++summary->m_coverFirstIndex;
        if (summary->m_coverLastIndex >= index) ++summary->m_coverLastIndex;
        // 下标变了，端点指针缓存必须跟着重算，否则会指向前一个兄弟。
        summary->refreshCoverEndpoints();
    }
    // 插入的子树可能已经带着后代（拖拽换父、撤销恢复）。彩虹分支的颜色取决于
    // 它落在哪个 1 级分支下，所以整棵子树都要重新套用样式，不能只刷新 child。
    // 关掉彩虹时只需要刷新 child 自身，和原来的开销一致。
    if (styleRoot()->m_levelStyles.rainbow.enabled) {
        child->reapplyStylesToSubtree();
        // 只有根插子节点才会让后面兄弟的分支序号整体后移；更深的插入不影响序号。
        if (!m_parent) {
            for (int i = index + 1; i < m_children.size(); ++i) {
                if (m_children.at(i)) m_children.at(i)->reapplyStylesToSubtree();
            }
        }
    } else {
        child->applyStyle(child->styleForCurrentLevel());
    }
}

void MindMapNode::removeChild(MindMapNode* child) {
    prepareGeometryChange();
    const bool wasChild = m_children.contains(child);
    const int removedIndex = wasChild ? m_children.indexOf(child) : -1;
    m_children.removeAll(child);
    if (child && child->m_parent == this) {
        child->m_parent = nullptr;
    }
    // 概要区间按兄弟下标记录：删掉一格后，区间端点整体左移；
    // 被删的正好是端点时，区间自动收缩一格（收缩到空则由命令层清理这条概要）。
    // 首末端点的判据不同：删掉首端点时它应该指向后继兄弟（下标不变），
    // 删掉末端点时则要左移一格，这样区间长度才正好少一。
    if (removedIndex >= 0) {
        for (auto* summary : m_summaries) {
            if (!summary) continue;
            if (summary->m_coverFirstIndex > removedIndex) --summary->m_coverFirstIndex;
            if (summary->m_coverLastIndex >= removedIndex) --summary->m_coverLastIndex;
            // 被删的兄弟可能正是某个端点：指针缓存现在指向已释放节点，
            // 必须按新下标重新对齐（越界时置空）。
            summary->refreshCoverEndpoints();
        }
    }
    // 删掉一个 1 级分支后，它后面兄弟的分支序号会前移，彩虹色必须跟着重排，
    // 否则颜色就不再对应“第几个分支”。分支序号取自根的子列表，所以只有根删除
    // 子节点时才需要重排；更深层的增删不影响任何节点的序号。
    if (wasChild && !m_parent && styleRoot()->m_levelStyles.rainbow.enabled) {
        for (auto* sibling : m_children) {
            if (sibling) sibling->reapplyStylesToSubtree();
        }
    }
}

// ==================== 概要节点 ====================

void MindMapNode::addSummary(MindMapNode* summary, int firstIndex, int lastIndex) {
    if (!summary || m_summaries.contains(summary)) return;
    prepareGeometryChange();
    m_summaries.append(summary);
    summary->m_parent = this;
    summary->m_role = NodeRole::Summary;
    summary->m_coverFirstIndex = qMin(firstIndex, lastIndex);
    summary->m_coverLastIndex = qMax(firstIndex, lastIndex);
    // 先清掉旧缓存再按新下标对齐：概要被撤销后重做时，上一次的端点指针
    // 可能已经指向被删除的兄弟，绝不能留着。
    summary->m_coverFirst = nullptr;
    summary->m_coverLast = nullptr;
    summary->refreshCoverEndpoints();
    // 概要节点不吃层级样式，始终用概要样式。
    // 概要可能自带子树（反序列化、撤销恢复时都是先建好子树再挂上来），
    // 这些子节点在挂载前按“自己就是根”的默认样式刷过，必须整棵重刷，
    // 否则它们会停在未开彩虹的配色上（概要在 m_children 之外，addChild 的补偿刷不到）。
    summary->reapplyStylesToSubtree();
    if (!m_expanded) {
        summary->setVisible(false);
        summary->setSubtreeVisible(false);
    }
    invalidateSerializationCache();
}

void MindMapNode::removeSummary(MindMapNode* summary) {
    if (!summary) return;
    prepareGeometryChange();
    m_summaries.removeAll(summary);
    if (summary->m_parent == this) summary->m_parent = nullptr;
    invalidateSerializationCache();
}

void MindMapNode::setCoverRange(MindMapNode* first, MindMapNode* last,
                                int firstIndex, int lastIndex) {
    m_coverFirst = first;
    m_coverLast = last;
    m_coverFirstIndex = firstIndex;
    m_coverLastIndex = lastIndex;
    // 端点变了，序列化缓存里存的范围就过期了。
    invalidateSerializationCache();
    update();
}

bool MindMapNode::hasCoverRange() const {
    return m_coverFirst || m_coverLast || m_coverFirstIndex >= 0 || m_coverLastIndex >= 0;
}

bool MindMapNode::summaryRangeEmpty() const {
    if (!m_parent) return true;
    const int count = m_parent->m_children.size();
    if (count == 0) return true;
    return m_coverFirstIndex > m_coverLastIndex;
}

void MindMapNode::adoptCoverIndicesFromEndpoints() {
    if (!m_parent) return;
    if (MindMapNode::isLive(m_coverFirst)) {
        const int idx = m_parent->m_children.indexOf(m_coverFirst);
        if (idx >= 0) m_coverFirstIndex = idx;
    }
    if (MindMapNode::isLive(m_coverLast)) {
        const int idx = m_parent->m_children.indexOf(m_coverLast);
        if (idx >= 0) m_coverLastIndex = idx;
    }
}

void MindMapNode::refreshCoverEndpoints() {
    if (!m_parent) return;
    const QVector<MindMapNode*> siblings = m_parent->m_children;
    // 下标是权威。越界就清空缓存，绝不留一个指向已删除兄弟的指针。
    if (m_coverFirstIndex >= 0 && m_coverFirstIndex < siblings.size()) {
        m_coverFirst = siblings.at(m_coverFirstIndex);
    } else {
        m_coverFirst = nullptr;
    }
    if (m_coverLastIndex >= 0 && m_coverLastIndex < siblings.size()) {
        m_coverLast = siblings.at(m_coverLastIndex);
    } else {
        m_coverLast = nullptr;
    }
}

MindMapNode* MindMapNode::coverFirst() const { return m_coverFirst; }
MindMapNode* MindMapNode::coverLast() const { return m_coverLast; }
int MindMapNode::coverFirstIndex() const { return m_coverFirstIndex; }
int MindMapNode::coverLastIndex() const { return m_coverLastIndex; }

bool MindMapNode::updateSummaryGeometry(qreal rightExtent) {
    if (!isSummary() || !m_parent) return false;

    MindMapNode* first = nullptr;
    MindMapNode* last = nullptr;
    if (!resolveCoverRange(this, &first, &last)) {
        if (m_summaryItem) m_summaryItem->setGeometry(QRectF(), 0);
        return false;
    }

    // 端点下标每次重算后回写，保证结构变化（插入/删除兄弟）后仍能兜底。
    const QVector<MindMapNode*> siblings = m_parent->childNodes();
    const int fi = siblings.indexOf(first);
    const int li = siblings.indexOf(last);
    if (fi >= 0 && li >= 0) {
        m_coverFirstIndex = fi;
        m_coverLastIndex = li;
    }
    // 下标刚被校正过，端点指针缓存同步一次，别让它继续指着旧兄弟。
    refreshCoverEndpoints();

    const QRectF firstRect = first->mapRectToScene(first->rect());

    const int i0 = qMax(0, fi >= 0 ? fi : m_coverFirstIndex);
    const int i1 = qMin(li >= 0 ? li : m_coverLastIndex, siblings.size() - 1);

    // 上下边界取「区间内每个节点连同它整棵子树」的极值：概览的是子树，
    // 只看端点节点自身会让框漏掉它们展开的子孙。
    qreal top = firstRect.top();
    qreal bottom = firstRect.bottom();
    qreal left = firstRect.left();
    for (int i = i0; i <= i1; ++i) {
        MindMapNode* node = siblings.at(i);
        if (!node) continue;
        topicVerticalExtent(node, &top, &bottom);
        left = qMin(left, node->mapRectToScene(node->rect()).left());
    }
    top -= MindMapSummaryItem::BOX_PAD;
    bottom += MindMapSummaryItem::BOX_PAD;
    left -= MindMapSummaryItem::BOX_PAD;

    if (rightExtent < 0) {
        rightExtent = firstRect.right();
        for (int i = i0; i <= i1; ++i) {
            rightExtent = qMax(rightExtent, topicRightEdge(siblings.at(i)));
        }
    }
    const qreal right = rightExtent + MindMapSummaryItem::BOX_PAD;

    // 有严格包含本区间的同父概要素时，向右让出一档，避免括号叠在一起。
    int level = 0;
    for (auto* other : m_parent->summaryNodes()) {
        if (!other || other == this) continue;
        MindMapNode* of = nullptr;
        MindMapNode* ol = nullptr;
        if (!resolveCoverRange(other, &of, &ol)) continue;
        const int ofi = siblings.indexOf(of);
        const int oli = siblings.indexOf(ol);
        if (ofi < 0 || oli < 0) continue;
        const int thisFi = fi >= 0 ? fi : m_coverFirstIndex;
        const int thisLi = li >= 0 ? li : m_coverLastIndex;
        if (ofi <= thisFi && oli >= thisLi && (ofi < thisFi || oli > thisLi)) {
            ++level;
        }
    }

    const QRectF coverBox(left, top, right - left, bottom - top);
    const qreal braceX = right + MindMapSummaryItem::BOX_PAD +
                         level * MindMapSummaryItem::LEVEL_STEP;

    if (!m_summaryItem) {
        m_summaryItem = new MindMapSummaryItem(this);
        if (scene()) scene()->addItem(m_summaryItem);
    } else if (!m_summaryItem->scene() && scene()) {
        scene()->addItem(m_summaryItem);
    }
    m_summaryItem->setGeometry(coverBox, braceX);

    const qreal summaryX = braceX + MindMapSummaryItem::BRACE_W +
                           MindMapSummaryItem::LINE_LEN;
    const qreal summaryY = (top + bottom) / 2.0 - rect().height() / 2.0;
    if (!qFuzzyCompare(x() + 1.0, summaryX + 1.0) ||
        !qFuzzyCompare(y() + 1.0, summaryY + 1.0)) {
        setPos(summaryX, summaryY);
    }
    return true;
}

void MindMapNode::detachSummaryItem() {
    if (!m_summaryItem) return;
    // 先断开图元指回本节点的裸指针，再销毁：paint() 里会读 m_summaryNode
    // 判断选中/悬停状态，若图元在场景里还活着而本节点已经析构，就是 UAF。
    m_summaryItem->detachSummaryNode();
    if (m_summaryItem->scene()) m_summaryItem->scene()->removeItem(m_summaryItem);
    delete m_summaryItem;
    m_summaryItem = nullptr;
}

void MindMapNode::updateAllSummaryGeometry() {
    PerformanceMetrics::ScopedTimer timer(PerformanceMetrics::Stage::SummaryGeometry, m_parent == nullptr);

    // 1) 先递归普通子节点，保证它们的最终位置已经确定。
    for (auto* child : m_children) child->updateAllSummaryGeometry();

    if (m_summaries.isEmpty()) return;

    // 2) 一次性算出每个 1 级兄弟子树的右边界，供所有概要素按区间取最大值。
    QVector<qreal> rightEdges;
    rightEdges.reserve(m_children.size());
    for (auto* child : m_children) rightEdges.append(topicRightEdge(child));

    for (auto* summary : m_summaries) {
        if (!summary) continue;
        MindMapNode* first = nullptr;
        MindMapNode* last = nullptr;
        if (!resolveCoverRange(summary, &first, &last)) {
            summary->updateSummaryGeometry();
            continue;
        }
        const int fi = m_children.indexOf(first);
        const int li = m_children.indexOf(last);
        qreal extent = -1;
        if (fi >= 0 && li >= 0) {
            const int i0 = qMin(fi, li);
            const int i1 = qMax(fi, li);
            extent = rightEdges.at(i0);
            for (int i = i0; i <= i1; ++i) extent = qMax(extent, rightEdges.at(i));
        }
        summary->updateSummaryGeometry(extent);

        // 3) 概要节点自己的子树（允许有子节点）跟着概要节点重新摆放。
        //    注意：layoutTree(x, y) 会把「自己」也 setPos 到 (x, y)，所以这里的 x
        //    必须是概要节点自己的 x，不能是子节点的 x，否则每加一个子节点概要
        //    就会向右平移一个（自身宽度 + H_GAP）。
        if (summary->isExpanded() && !summary->childNodes().isEmpty()) {
            const QRectF box = summary->summaryItem()
                ? summary->summaryItem()->coverBox() : QRectF();
            const qreal boxCenterY = box.isValid()
                ? box.center().y()
                : (first->mapRectToScene(first->rect()).top() +
                   last->mapRectToScene(last->rect()).bottom()) / 2.0;
            const qreal summaryX = summary->x();
            // 用概要节点自己的 x 布局子树：layoutTree 会按子树高度重新定位自身 y，
            // 列位置仍是几何算出的那个 x。
            summary->layoutTree(summaryX,
                                boxCenterY - summary->calcRequiredHeight() / 2.0);
        }
        summary->updateAllSummaryGeometry();
    }
}

// ==================== Block 管理 ====================

void MindMapNode::addBlock(MindMapBlock* block, int index) {
    if (!block) return;
    if (m_blocks.contains(block)) return;

    prepareGeometryChange();
    block->setParentNode(this);

    if (index < 0 || index > m_blocks.size()) {
        m_blocks.append(block);
    } else {
        m_blocks.insert(index, block);
    }
    invalidateSerializationCache();
    calcNodeSize();
}

void MindMapNode::removeBlock(MindMapBlock* block) {
    if (!block) return;
    int idx = m_blocks.indexOf(block);
    if (idx >= 0) {
        removeBlockAt(idx);
    }
}

void MindMapNode::clearBlockSelectionAndUpdate() {
    if (m_selectedBlock) {
        clearBlockSelection();
        if (scene()) scene()->update();
    }
}

void MindMapNode::clearBlocks() {
    invalidateSerializationCache();
    // 从后往前删除，避免索引变化
    for (int i = m_blocks.size() - 1; i >= 0; --i) {
        auto* block = m_blocks[i];
        // 【修复】清理 z-value 备份中的悬空指针
        if (QGraphicsItem* gi = block->graphicsItem()) {
            m_childOldZValues.remove(gi);
        }
        // 【修复】解除 Image/Formula item 的 Qt 父子关系，让 block 析构时安全 delete item
        if (block->type() == BlockType::Image) {
            auto* ib = static_cast<ImageBlock*>(block);
            if (ib->imageItem()) {
                ib->imageItem()->setParentItem(nullptr);
            }
        } else if (block->type() == BlockType::Formula) {
            auto* fb = static_cast<FormulaBlock*>(block);
            if (fb->pixmapItem()) {
                fb->pixmapItem()->setParentItem(nullptr);
            }
        }
        m_blocks.removeAt(i);
        delete block;
    }
    m_selectedBlock = nullptr;
    m_editingTextBlock = nullptr;
    m_isEditing = false;
    calcNodeSize();
}

void MindMapNode::removeBlockAt(int index) {
    if (index < 0 || index >= m_blocks.size()) return;

    invalidateSerializationCache();

    prepareGeometryChange();
    auto* block = m_blocks[index];

    // 【修复】从 z-value 备份中移除该 block 的 graphicsItem，防止后续恢复时访问悬空指针
    if (QGraphicsItem* gi = block->graphicsItem()) {
        m_childOldZValues.remove(gi);
    }

    // 【修复】解除 Image/Formula item 的 Qt 父子关系，让 block 析构时安全 delete item
    if (block->type() == BlockType::Image) {
        auto* ib = static_cast<ImageBlock*>(block);
        if (ib->imageItem()) {
            ib->imageItem()->setParentItem(nullptr);
        }
    } else if (block->type() == BlockType::Formula) {
        auto* fb = static_cast<FormulaBlock*>(block);
        if (fb->pixmapItem()) {
            fb->pixmapItem()->setParentItem(nullptr);
        }
    }

    if (m_selectedBlock == block) {
        m_selectedBlock = nullptr;
    }
    if (block->type() == BlockType::Text) {
        auto* tb = static_cast<TextBlock*>(block);
        if (m_editingTextBlock == tb) {
            m_editingTextBlock = nullptr;
            m_isEditing = false;
        }
    }

    m_blocks.removeAt(index);
    delete block;

    // 合并相邻的空文本块
    mergeEmptyTextBlocks();
    calcNodeSize();
    MindMapNode* root = getRoot();
    if (root) {
        relayout(root);
    }
    if (scene()) scene()->update();
}

// 【新增】takeBlockAt：从节点中移除 block 但不删除，返回 block 指针
MindMapBlock* MindMapNode::takeBlockAt(int index) {
    if (index < 0 || index >= m_blocks.size()) return nullptr;

    invalidateSerializationCache();

    prepareGeometryChange();
    auto* block = m_blocks[index];

    // 从 z-value 备份中移除
    if (QGraphicsItem* gi = block->graphicsItem()) {
        m_childOldZValues.remove(gi);
    }

    if (m_selectedBlock == block) {
        m_selectedBlock = nullptr;
    }
    if (block->type() == BlockType::Text) {
        auto* tb = static_cast<TextBlock*>(block);
        if (m_editingTextBlock == tb) {
            m_editingTextBlock = nullptr;
            m_isEditing = false;
        }
    }

    m_blocks.removeAt(index);
    calcNodeSize();
    // 注意：不触发重布局，不合并空文本块，不 delete block
    // 调用者负责后续处理
    return block;
}

void MindMapNode::moveBlock(int fromIndex, int toIndex) {
    if (fromIndex < 0 || fromIndex >= m_blocks.size()) return;
    if (toIndex < 0 || toIndex > m_blocks.size()) return;
    if (fromIndex == toIndex) return;

    invalidateSerializationCache();

    prepareGeometryChange();
    auto* block = m_blocks.takeAt(fromIndex);
    // 调整目标索引（如果目标在移除后）
    if (toIndex > fromIndex) toIndex--;
    m_blocks.insert(toIndex, block);
    calcNodeSize();
    if (scene()) scene()->update();
}

void MindMapNode::moveBlock(MindMapBlock* block, int newIndex) {
    int idx = blockIndex(block);
    if (idx >= 0) {
        moveBlock(idx, newIndex);
    }
}

int MindMapNode::blockIndex(MindMapBlock* block) const {
    return m_blocks.indexOf(block);
}

void MindMapNode::setSelectedBlock(MindMapBlock* block) {
    if (m_selectedBlock && !m_blocks.contains(m_selectedBlock)) {
        m_selectedBlock = nullptr;
    }
    if (block && !m_blocks.contains(block)) {
        block = nullptr;
    }
    // 清理所有旧的块选中状态。图形项自身还可能保留绘制选中标记，不能只依赖指针。
    for (auto* current : m_blocks) {
        if (current != block && current->isBlockSelected()) {
            current->setBlockSelected(false);
        }
    }
    m_selectedBlock = block;
    if (block) {
        block->setBlockSelected(true);
    }
}

void MindMapNode::clearBlockSelection() {
    // 清理所有块的绘制选中状态，避免 m_selectedBlock 指针与图形项状态不同步。
    for (auto* block : m_blocks) {
        if (block && block->isBlockSelected()) {
            block->setBlockSelected(false);
        }
    }
    m_selectedBlock = nullptr;
}

void MindMapNode::insertBlockAfter(MindMapBlock* refBlock, MindMapBlock* newBlock) {
    int idx = blockIndex(refBlock);
    if (idx >= 0) {
        addBlock(newBlock, idx + 1);
    } else {
        addBlock(newBlock);
    }
}

void MindMapNode::insertBlockBefore(MindMapBlock* refBlock, MindMapBlock* newBlock) {
    int idx = blockIndex(refBlock);
    if (idx >= 0) {
        addBlock(newBlock, idx);
    } else {
        addBlock(newBlock);
    }
}

void MindMapNode::splitTextBlockAtCursor(TextBlock* block) {
    if (!block || !block->isEditing()) return;

    // Shift+Enter 应创建新的内容块，便于图片/公式在段落之间移动。
    // 只修改并保留当前 TextBlock，不合并或销毁当前 QGraphicsTextItem，
    // 避免在当前键盘事件尚未返回时产生悬空对象。
    const int index = blockIndex(block);
    if (index < 0) return;

    // 拆分点直接用文档坐标，兼容“一个文本块内含多个段落”的情况；
    // 不能用 toPlainText() 的下标（文档坐标把块分隔符也算进去）。
    const int cursorPosition = block->cursorPosition();

    if (s_undoStack && scene()) {
        s_undoStack->push(new SplitTextBlockCommand(
            this, block, index, cursorPosition, scene()));
    } else {
        auto* newBlock = block->splitAtCursorPreservingFormats();
        if (!newBlock) return;
        addBlock(newBlock, index + 1);
        startEditBlock(newBlock);
    }
}

bool MindMapNode::mergeTextBlockWithPrevious(TextBlock* block) {
    if (!block || !block->isEditing()) return false;
    const int index = blockIndex(block);
    if (index <= 0 || m_blocks[index - 1]->type() != BlockType::Text) return false;
    if (s_undoStack && scene()) {
        s_undoStack->push(new MergeTextBlockCommand(this, index,
                                                     MergeTextBlockCommand::WithPrevious, scene()));
    } else {
        auto* previous = static_cast<TextBlock*>(m_blocks[index - 1]);
        const int cursorPosition = previous->toPlainText().length();
        previous->mergeWith(block);
        removeBlockAt(index);
        startEditBlock(previous);
        previous->setCursorPosition(cursorPosition);
    }
    return true;
}

bool MindMapNode::mergeTextBlockWithNext(TextBlock* block) {
    if (!block || !block->isEditing()) return false;
    const int index = blockIndex(block);
    if (index < 0 || index + 1 >= m_blocks.size() || m_blocks[index + 1]->type() != BlockType::Text) return false;
    if (s_undoStack && scene()) {
        s_undoStack->push(new MergeTextBlockCommand(this, index,
                                                     MergeTextBlockCommand::WithNext, scene()));
    } else {
        auto* next = static_cast<TextBlock*>(m_blocks[index + 1]);
        const int cursorPosition = block->toPlainText().length();
        block->mergeWith(next);
        removeBlockAt(index + 1);
        startEditBlock(block);
        block->setCursorPosition(cursorPosition);
    }
    return true;
}

void MindMapNode::mergeEmptyTextBlocks() {
    for (int i = m_blocks.size() - 2; i >= 0; --i) {
        auto* block1 = m_blocks[i];
        auto* block2 = m_blocks[i + 1];

        if (block1->type() == BlockType::Text && block2->type() == BlockType::Text) {
            auto* tb1 = static_cast<TextBlock*>(block1);
            auto* tb2 = static_cast<TextBlock*>(block2);

            if (tb1->isEmpty() && tb2->isEmpty()) {
                // 两个都空，删除第二个
                removeBlockAt(i + 1);
            } else if (tb2->isEmpty()) {
                // 第二个空，删除它
                removeBlockAt(i + 1);
            } else if (tb1->isEmpty()) {
                // 第一个空，删除它
                removeBlockAt(i);
            }
        }
    }
}

// ==================== 文本内容 API ====================

QString MindMapNode::allText() const {
    QStringList texts;
    for (auto* block : m_blocks) {
        if (block->type() == BlockType::Text) {
            texts.append(static_cast<TextBlock*>(block)->toPlainText());
        }
    }
    return texts.join("\n");
}

QString MindMapNode::allHtml() const {
    QStringList htmls;
    for (auto* block : m_blocks) {
        if (block->type() == BlockType::Text) {
            htmls.append(static_cast<TextBlock*>(block)->toHtml());
        }
    }
    return htmls.join("<!--BLOCK-->");
}

void MindMapNode::setAllText(const QString& text) {
    invalidateSerializationCache();
    // 清除所有块
    for (auto* block : m_blocks) {
        delete block;
    }
    m_blocks.clear();

    // 创建单个文本块
    TextBlock* textBlock = new TextBlock(this);
    textBlock->setPlainText(text);
    m_blocks.append(textBlock);
    calcNodeSize();
}

void MindMapNode::setAllHtml(const QString& html) {
    invalidateSerializationCache();
    // 简化处理：先清除，再创建单个文本块
    for (auto* block : m_blocks) {
        delete block;
    }
    m_blocks.clear();

    TextBlock* textBlock = new TextBlock(this);
    textBlock->setHtml(html);
    m_blocks.append(textBlock);
    calcNodeSize();
}

// 兼容旧接口
QString MindMapNode::nodeText() const {
    return allText();
}

void MindMapNode::setNodeText(const QString& text) {
    setAllText(text);
}

QString MindMapNode::nodeHtml() const {
    return allHtml();
}

void MindMapNode::setNodeHtml(const QString& html) {
    setAllHtml(html);
}

// ==================== 图片 API ====================

void MindMapNode::addImage(const QImage& image) {
    if (image.isNull()) return;

    // 完整保留原始图像，不在插入时压缩
    ImageBlock* imgBlock = new ImageBlock(image, this);
    static qint64 imgCounter = 0;
    imgBlock->setImageName(QString("mmimg_%1").arg(++imgCounter));

    // 默认插入到顶端；如果节点内有明确选中的块，则插入到该块之后
    int insertIdx = 0;
    if (m_selectedBlock) {
        insertIdx = blockIndex(m_selectedBlock) + 1;
    }

    addBlock(imgBlock, insertIdx);
    imgBlock->imageItem()->setImageBlock(imgBlock);
    setSelectedBlock(imgBlock);

    // 【新增】插入图片后，自动调整文本块宽度与节点一致
    autoFitTextBlockWidths();
    calcNodeSize();
    MindMapNode* root = getRoot();
    if (root) {
        relayout(root);
    }
    if (scene()) scene()->update();
}

void MindMapNode::removeImage(MindMapImageItem* imageItem) {
    if (!imageItem) return;

    for (int i = 0; i < m_blocks.size(); ++i) {
        if (m_blocks[i]->type() == BlockType::Image) {
            auto* ib = static_cast<ImageBlock*>(m_blocks[i]);
            if (ib->imageItem() == imageItem) {
                removeBlockAt(i);
                // 【新增】删除图片后，自动调整文本块宽度与节点一致
                autoFitTextBlockWidths();
                calcNodeSize();
                MindMapNode* root = getRoot();
                if (root) {
                    relayout(root);
                }
                if (scene()) scene()->update();
                return;
            }
        }
    }
}

QVector<QPair<QString, QPair<QSizeF, QImage>>> MindMapNode::extractImages() const {
    QVector<QPair<QString, QPair<QSizeF, QImage>>> result;
    for (auto* block : m_blocks) {
        if (block->type() == BlockType::Image) {
            auto* ib = static_cast<ImageBlock*>(block);
            result.append(qMakePair(ib->imageName(),
                                    qMakePair(ib->imageItem()->imageSize(), ib->originalImage())));
        }
    }
    return result;
}

void MindMapNode::injectImages(const QVector<QPair<QString, QPair<QSizeF, QImage>>>& images) {
    for (const auto& pair : images) {
        const QString& name = pair.first;
        const QSizeF& size = pair.second.first;
        const QImage& image = pair.second.second;

        if (image.isNull()) continue;

        ImageBlock* imgBlock = new ImageBlock(image, this);
        imgBlock->setImageName(name);
        imgBlock->setImageSize(size);
        addBlock(imgBlock);
    }
    // 【新增】注入图片后，自动调整文本块宽度与节点一致
    autoFitTextBlockWidths();
    calcNodeSize();
    MindMapNode* root = getRoot();
    if (root) {
        relayout(root);
    }
}

// ==================== 公式 API ====================

void MindMapNode::insertFormula(const QString& latexCode) {
    if (latexCode.trimmed().isEmpty()) return;
    QImage image = MindMapFormulaDialog::renderLatexToImage(latexCode, 16);
    if (image.isNull()) return;

    QPixmap pixmap = QPixmap::fromImage(image);
    pixmap.setDevicePixelRatio(image.devicePixelRatio());

    FormulaBlock* formulaBlock = new FormulaBlock(pixmap, latexCode, this);

    // 默认插入到顶端；如果节点内有明确选中的块，则插入到该块之后
    int insertIdx = 0;
    if (m_selectedBlock) {
        insertIdx = blockIndex(m_selectedBlock) + 1;
    }

    addBlock(formulaBlock, insertIdx);
    formulaBlock->pixmapItem()->setFormulaBlock(formulaBlock);

    // 【新增】插入公式后，自动调整文本块宽度与节点一致
    autoFitTextBlockWidths();
    calcNodeSize();
    MindMapNode* root = getRoot();
    if (root) {
        relayout(root);
    }
    if (scene()) scene()->update();
}

void MindMapNode::editFormula(int index) {
    if (index < 0 || index >= m_blocks.size()) return;
    if (m_blocks[index]->type() != BlockType::Formula) return;

    auto* fb = static_cast<FormulaBlock*>(m_blocks[index]);
    fb->editFormula();
}

void MindMapNode::removeFormula(int index) {
    if (index < 0 || index >= m_blocks.size()) return;
    if (m_blocks[index]->type() != BlockType::Formula) return;
    removeBlockAt(index);
    // 【新增】删除公式后，自动调整文本块宽度与节点一致
    autoFitTextBlockWidths();
    calcNodeSize();
    MindMapNode* root = getRoot();
    if (root) {
        relayout(root);
    }
    if (scene()) scene()->update();
}

QVector<QString> MindMapNode::extractFormulas() const {
    QVector<QString> result;
    for (auto* block : m_blocks) {
        if (block->type() == BlockType::Formula) {
            result.append(static_cast<FormulaBlock*>(block)->latexCode());
        }
    }
    return result;
}

void MindMapNode::injectFormulas(const QVector<QString>& formulas) {
    for (const QString& latex : formulas) {
        if (!latex.isEmpty()) {
            insertFormula(latex);
        }
    }
    // insertFormula 内部已经调用了 autoFitTextBlockWidths，这里不需要重复调用
}

// ==================== 尺寸计算 ====================

qreal MindMapNode::horizontalTextMargin() const {
    return qMax<qreal>(MARGIN_H, styleForCurrentLevel().font().pointSizeF() * 0.9);
}

qreal MindMapNode::verticalTextMargin() const {
    return qMax<qreal>(4.0, styleForCurrentLevel().font().pointSizeF() * 0.45);
}

void MindMapNode::calcNodeSize() {
    const qreal textHMargin = horizontalTextMargin();
    // 尺寸计算必须使用当前层级样式，否则这里会覆盖设置对话框应用的字体。
    const QFont font = styleForCurrentLevel().font();

    qreal totalHeight = 0;
    qreal maxContentWidth = 0;

    // 先计算非文本块（图片/公式）的最大宽度
    for (auto* block : m_blocks) {
        if (block->type() != BlockType::Text) {
            qreal w = block->width();
            if (w > maxContentWidth) maxContentWidth = w;
        }
    }

    // 确定文本块宽度
    qreal textWidth;
    if (m_textBlockWidth > 0) {
        textWidth = m_textBlockWidth;
    } else {
        qreal textNaturalWidth = 0;
        for (auto* block : m_blocks) {
            if (block->type() == BlockType::Text) {
                auto* tb = static_cast<TextBlock*>(block);
                qreal naturalW = 0;
                QTextDocument* document = tb->textItem()->document();
                for (QTextBlock paragraph = document->begin(); paragraph.isValid(); paragraph = paragraph.next()) {
                    qreal paragraphWidth = 0;
                    // 输入法预输入（拼音）不在 QTextDocument 的正文里，而是叠在光标
                    // 所在块的 QTextLayout preedit area 上。尺寸计算必须把它当成
                    // 已经提交的字符：按布局行宽求和即可得到自然宽度；预输入替换
                    // 选区时，布局已经按替换后的内容计算，无需另行扣减。
                    QTextLayout* paragraphLayout = paragraph.layout();
                    if (paragraphLayout && !paragraphLayout->preeditAreaText().isEmpty()) {
                        for (int line = 0; line < paragraphLayout->lineCount(); ++line) {
                            paragraphWidth += paragraphLayout->lineAt(line).naturalTextWidth();
                        }
                    } else {
                        for (auto it = paragraph.begin(); !it.atEnd(); ++it) {
                            const QTextFragment fragment = it.fragment();
                            if (!fragment.isValid()) continue;
                            QFont fragmentFont = font;
                            const QTextCharFormat format = fragment.charFormat();
                            const QStringList families = format.fontFamilies().toStringList();
                            if (format.hasProperty(QTextFormat::FontFamilies) && !families.isEmpty())
                                fragmentFont.setFamily(families.first());
                            if (format.hasProperty(QTextFormat::FontPointSize))
                                fragmentFont.setPointSizeF(format.fontPointSize());
                            if (format.hasProperty(QTextFormat::FontWeight))
                                fragmentFont.setWeight(static_cast<QFont::Weight>(format.fontWeight()));
                            if (format.hasProperty(QTextFormat::FontItalic))
                                fragmentFont.setItalic(format.fontItalic());
                            paragraphWidth += QFontMetricsF(fragmentFont).horizontalAdvance(fragment.text());
                        }
                    }
                    naturalW = qMax(naturalW, paragraphWidth);
                }
                if (naturalW > textNaturalWidth) textNaturalWidth = naturalW;
            }
        }
        constexpr qreal TEXT_LAYOUT_SAFETY_MARGIN = 10.0;
        const qreal maxTextWidth = qMax<qreal>(
            54.0, QSettings().value(QStringLiteral("textLineWidth"), 200).toReal());
        textWidth = qMax<qreal>(60.0, qMin(textNaturalWidth + TEXT_LAYOUT_SAFETY_MARGIN, maxTextWidth));
        if (maxContentWidth > maxTextWidth) textWidth = maxContentWidth;
    }

    if (maxContentWidth > textWidth) {
        textWidth = maxContentWidth;
    }

    if (textWidth < 60) textWidth = 60;

    // 设置所有文本块的固定宽度
    for (auto* block : m_blocks) {
        if (block->type() == BlockType::Text) {
            auto* tb = static_cast<TextBlock*>(block);
            tb->textItem()->setFixedTextWidth(textWidth);
        }
    }

    qreal nodeContentWidth = qMax(textWidth, maxContentWidth);
    qreal nodeWidth = nodeContentWidth + textHMargin;

    for (auto* block : m_blocks) {
        qreal h = block->height();
        totalHeight += h;
        block->setCachedHeight(h);
    }

    // Keep vertical breathing room proportional to the active font size.
    qreal h = totalHeight + verticalTextMargin();
    if (h < 40) h = 40;

    // 空节点与一般节点走同一条尺寸通道：宽度只由文字宽度/内容宽度决定，
    // 高度由实际文本布局决定。预输入已经计入自然宽度，因此拼音阶段与
    // 已提交文字的排版完全一致。
    setRect(0, 0, nodeWidth, h);
    updateBlockLayout();
    m_nodeSizeCache.markClean();
}

void MindMapNode::invalidateNodeSize() {
    m_nodeSizeCache.invalidate();
}

void MindMapNode::refreshNodeSizeIfNeeded() {
    if (m_nodeSizeCache.consumeDirty()) {
        calcNodeSize();
    }
}

void MindMapNode::updateBlockLayout() {
    qreal contentHeight = 0;
    for (auto* block : m_blocks) {
        contentHeight += block->cachedHeight();
    }

    qreal currentY = (rect().height() - contentHeight) / 2;
    qreal nodeContentWidth = rect().width() - horizontalTextMargin();

    for (auto* block : m_blocks) {
        // 【修复】文本块使用节点内容宽度，避免短文本时 boundingRect 返回实际宽度
        qreal blockWidth = (block->type() == BlockType::Text)
                               ? nodeContentWidth
                               : block->width();
        qreal x = (rect().width() - blockWidth) / 2;
        block->setBlockPos(QPointF(x, currentY));
        currentY += block->cachedHeight();
    }
}

// 计算子节点流：每个普通子节点的块高、每个子节点边界上的额外纵向留白，
// 以及纯内容高度。留白规则（同一父节点下多条概要允许重叠）：
//   - 每条概要的覆盖区间 [a,b] 当前纵向范围为起点块顶 → 终点块底；
//   - 概要子树比该范围高时，超出部分上下平分，分别记到边界 a 和 b+1；
//   - 同一边界上多条概要只取最大值，不累加；
//   - 迭代到稳定，使嵌套/重叠概要的留白也计入彼此的覆盖范围。
void MindMapNode::computeChildFlow(QVector<qreal>& childHeights, QVector<qreal>& gaps,
                                   qreal& contentHeight) const {
    childHeights.clear();
    gaps.clear();
    contentHeight = 0.0;

    const int n = m_children.size();
    if (!m_expanded || n == 0) return;

    childHeights.reserve(n);
    for (auto* child : m_children) {
        childHeights.append(child ? child->calcRequiredHeight() : 0.0);
    }

    // 收集当前节点上的概要及其覆盖区间（以子节点下标表示）。
    QVector<int> firsts;
    QVector<int> lasts;
    QVector<qreal> summaryHeights;
    for (auto* summary : m_summaries) {
        if (!summary) continue;
        MindMapNode* first = nullptr;
        MindMapNode* last = nullptr;
        if (!resolveCoverRange(summary, &first, &last)) continue;
        int a = m_children.indexOf(first);
        int b = m_children.indexOf(last);
        if (a < 0 || b < 0) continue;
        if (a > b) qSwap(a, b);
        firsts.append(a);
        lasts.append(b);
        summaryHeights.append(summary->calcRequiredHeight());
    }

    gaps.fill(0.0, n + 1);
    if (!firsts.isEmpty()) {
        // 边界留白会改变覆盖区间的实际范围，范围变大又会改变所需留白，
        // 因此迭代求稳定值。留白只取最大需求，几轮即可收敛。
        for (int iter = 0; iter < 8; ++iter) {
            QVector<qreal> tops(n, 0.0);
            qreal y = 0.0;
            for (int i = 0; i < n; ++i) {
                y += gaps.at(i);
                tops[i] = y;
                y += childHeights.at(i);
                if (i + 1 < n) y += V_GAP;
            }

            QVector<qreal> next(n + 1, 0.0);
            for (int j = 0; j < firsts.size(); ++j) {
                const int a = firsts.at(j);
                const int b = lasts.at(j);
                const qreal rangeTop = tops.at(a);
                const qreal rangeBottom = tops.at(b) + childHeights.at(b);
                const qreal rangeHeight = rangeBottom - rangeTop;
                // 概要子树以作用框中心（与覆盖区间纵向中心相同）居中。
                // 子树比覆盖区间高出的部分上下平分，分别作为区间上、下
                // 边界的额外留白，使“有效纵向范围”成为两者的并集。
                const qreal need = summaryHeights.at(j) - rangeHeight;
                if (need <= 0.0) continue;
                const qreal up = need / 2.0;
                const qreal down = need - up;
                next[a] = qMax(next.at(a), up);
                next[b + 1] = qMax(next.at(b + 1), down);
            }

            // 单调只增：某个边界的留白一旦定下就不再收缩，嵌套/互相重叠的
            // 概要不会来回振荡，至多几轮即可停止。
            qreal maxDelta = 0.0;
            for (int k = 0; k <= n; ++k) {
                next[k] = qMax(next.at(k), gaps.at(k));
                maxDelta = qMax(maxDelta, qAbs(next.at(k) - gaps.at(k)));
            }
            gaps = next;
            if (maxDelta < 0.01) break;
        }
    }

    qreal total = 0.0;
    for (qreal h : childHeights) total += h;
    total += (n - 1) * V_GAP;
    for (qreal g : gaps) total += g;
    contentHeight = total;
}

qreal MindMapNode::calcRequiredHeight() const {
    if (!m_expanded || m_children.isEmpty()) return rect().height();
    QVector<qreal> heights;
    QVector<qreal> gaps;
    qreal contentHeight = 0.0;
    computeChildFlow(heights, gaps, contentHeight);
    return qMax(contentHeight, rect().height());
}

// 在计算任意父节点的子树高度前，先让所有后代使用最新字体、行距和文本宽度完成尺寸计算。
static void refreshSubtreeNodeSizes(MindMapNode* node) {
    if (!node) return;
    node->refreshNodeSizeIfNeeded();
    for (auto* child : node->childNodes()) {
        refreshSubtreeNodeSizes(child);
    }
    // 概要子树的高度也参与父节点布局，尺寸缓存必须先刷新，否则预留间隙会
    // 按上一轮的旧尺寸计算，导致概要子树与相邻分支重叠。
    for (auto* summary : node->summaryNodes()) {
        if (summary) refreshSubtreeNodeSizes(summary);
    }
}

// ==================== 核心布局 ====================

void MindMapNode::layoutTree(qreal x, qreal y) {
    PerformanceMetrics::ScopedTimer totalTimer(PerformanceMetrics::Stage::LayoutTree);
    {
        PerformanceMetrics::ScopedTimer timer(PerformanceMetrics::Stage::LayoutNodeSizeRefresh);
        refreshSubtreeNodeSizes(this);
    }
    {
        PerformanceMetrics::ScopedTimer timer(PerformanceMetrics::Stage::LayoutPositions);
        layoutTreeRecursive(x, y);
    }
}

void MindMapNode::layoutTreeRecursive(qreal x, qreal y) {
    // 样式应用会改变文本高度；只在最外层布局入口刷新一次整棵树。
    // 递归子调用复用已计算的 cachedHeight，避免每层重复扫描整个子树。
    qreal subtreeHeight = calcRequiredHeight();
    qreal nodeY = y + (subtreeHeight - rect().height()) / 2;
    setPos(x, nodeY);

    if (!m_expanded || m_children.isEmpty()) return;

    // 与 calcRequiredHeight() 共用同一份流计算：普通子节点块高 + 原有 V_GAP
    // + 概要子树超出覆盖区间时在各边界预留的额外留白。
    QVector<qreal> childHeights;
    QVector<qreal> gaps;
    qreal totalChildrenHeight = 0.0;
    computeChildFlow(childHeights, gaps, totalChildrenHeight);

    qreal childAreaTop = y + (subtreeHeight - totalChildrenHeight) / 2;
    qreal currentY = childAreaTop + gaps.at(0);
    qreal childX = x + rect().width() + H_GAP;

    for (int i = 0; i < m_children.size(); ++i) {
        m_children[i]->layoutTreeRecursive(childX, currentY);
        currentY += childHeights[i] + V_GAP + gaps.at(i + 1);
    }
}

void MindMapNode::shiftSubtree(qreal dy) {
    setY(y() + dy);
    for (auto* child : m_children) {
        child->shiftSubtree(dy);
    }
}

void MindMapNode::adjustLayout() {
    PerformanceMetrics::ScopedTimer timer(PerformanceMetrics::Stage::LayoutAdjust);
    QVector<MindMapNode*> all;
    collectNodes(this, all);
    std::sort(all.begin(), all.end(), compareNodeX);

    int i = 0;
    while (i < all.size()) {
        int j = i + 1;
        while (j < all.size() && qAbs(all[j]->x() - all[i]->x()) < 1.0) {
            ++j;
        }
        std::sort(all.begin() + i, all.begin() + j, [](MindMapNode* a, MindMapNode* b) {
            return a->y() < b->y();
        });
        for (int k = i + 1; k < j; ++k) {
            qreal prevBottom = all[k - 1]->y() + all[k - 1]->rect().height();
            qreal minY = prevBottom + V_GAP;
            if (all[k]->y() < minY) {
                qreal shift = minY - all[k]->y();
                all[k]->shiftSubtree(shift);
            }
        }
        i = j;
    }
}

// ==================== 选中 / 编辑 ====================

void MindMapNode::setNodeSelected(bool selected) {
    if (m_isSelected == selected) return;
    m_isSelected = selected;
    update();
    // 作用框的实线/手柄取决于概要节点的选中状态，需同步重绘。
    if (m_summaryItem) m_summaryItem->refreshState();
    if (selected) {
        setFocus();
    }
    // 选中集合变化通知视图（零延时 timer 合并防抖），视图发
    // nodeSelectionChanged 信号，工具栏连线按钮据此刷新灰/亮。
    if (scene()) {
        const auto views = scene()->views();
        for (auto* view : views) {
            if (auto* mapView = dynamic_cast<MindMapView*>(view)) {
                mapView->notifyNodeSelectionChanged();
            }
        }
    }
}

void MindMapNode::startEdit() {
    if (m_isEditing) return;

    // 【修改】找到最后一个文本块进行编辑
    TextBlock* targetBlock = nullptr;
    for (int i = m_blocks.size() - 1; i >= 0; --i) {
        if (m_blocks[i]->type() == BlockType::Text) {
            targetBlock = static_cast<TextBlock*>(m_blocks[i]);
            break;
        }
    }

    // 如果没有文本块，在末尾创建一个
    if (!targetBlock) {
        targetBlock = new TextBlock(this);
        m_blocks.append(targetBlock);
        calcNodeSize();
    }

    startEditBlock(targetBlock);
    // 【修复】确保光标在文本末尾（startEditBlock 中 setCursorAtStart 会覆盖，所以在这里重新设置）
    // 注意：合并后 targetBlock 指针可能已失效，需要重新获取
    if (m_editingTextBlock) {
        m_editingTextBlock->setCursorAtEnd();
    }
}

void MindMapNode::startEditBlock(TextBlock* block) {
    if (!block) return;
    const bool enteringEdit = !m_isEditing;

    // 【修复】如果之前有未清理的 z-value 备份（异常情况），先安全恢复并清空
    if (!m_childOldZValues.isEmpty()) {
        for (auto* child : childItems()) {
            auto it = m_childOldZValues.find(child);
            if (it != m_childOldZValues.end()) {
                child->setZValue(it.value());
            }
        }
        m_childOldZValues.clear();
    }

    // 编辑过程中保持 TextBlock/QGraphicsTextItem 对象稳定。
    // 进入/切换编辑时销毁文本项会让当前鼠标事件继续访问悬空对象，
    // 从而产生幽灵光标和随机崩溃。
    if (m_isEditing && m_editingTextBlock && m_editingTextBlock != block) {
        m_editingTextBlock->setEditing(false);
        QObject::disconnect(m_textConnection);
        m_isEditing = false;
        m_editingTextBlock = nullptr;
    }

    if (!block || blockIndex(block) < 0) {
        return;
    }

    m_isEditing = true;
    m_editingTextBlock = block;
    // 将编辑中的节点及其所有子 item 提升到画布顶层
    m_oldZValue = zValue();
    setZValue(1000);
    for (auto* child : childItems()) {
        if (child) {
            m_childOldZValues[child] = child->zValue();
            child->setZValue(1000);
        }
    }
    // 每次进入编辑状态都重新备份所有文本块内容
    if (enteringEdit) {
        m_editBackup.clear();
        for (auto* b : m_blocks) {
            if (b->type() == BlockType::Text) {
                m_editBackup.append(static_cast<TextBlock*>(b)->toHtml());  // 【修复】toHtml() 保留格式
            }
        }
    }
    notifyViewButtonState(this);

    // 非当前文本块虽然不启用文本编辑，但必须继续接收点击并显示 I-beam，
    // 才能在同一节点的多个文本块之间切换焦点。
    for (auto* b : m_blocks) {
        if (b->type() == BlockType::Text) {
            auto* textBlock = static_cast<TextBlock*>(b);
            if (textBlock != block) {
                textBlock->setEditing(false);
            }
            textBlock->textItem()->setAcceptedMouseButtons(Qt::LeftButton);
            textBlock->textItem()->setCursor(Qt::IBeamCursor);
        }
    }

    // 临时屏蔽 focusOut，防止 setFocus 触发 finishEdit
    m_blockFocusOut = true;
    block->setEditing(true);
    // 【修改】根据原始光标位置设置焦点位置
    // 如果之前没有编辑过，光标放在末尾；否则放在之前的位置
    if (m_editBackup.isEmpty()) {
        block->setCursorAtEnd();
    } else {
        // 尝试恢复到最后一个文本块的末尾位置
        block->setCursorAtEnd();
    }
    m_blockFocusOut = false;

    m_textConnection = QObject::connect(block->textItem()->document(), &QTextDocument::contentsChanged,
                                        [this]() { onDocumentChanged(); });
    onDocumentChanged();
    if (enteringEdit && scene() && !scene()->views().isEmpty()) {
        if (auto* view = dynamic_cast<MindMapView*>(scene()->views().first())) {
            view->ensureNodeInEditSafeZone(this);
        }
    }
    update();
}


void MindMapNode::focusPrevBlock() {
    if (!m_isEditing || !m_editingTextBlock) return;
    const int currentIndex = blockIndex(m_editingTextBlock);
    for (int i = currentIndex - 1; i >= 0; --i) {
        if (m_blocks[i]->type() == BlockType::Text) {
            auto* previousBlock = static_cast<TextBlock*>(m_blocks[i]);
            startEditBlock(previousBlock);
            previousBlock->setCursorAtEnd();
            return;
        }
    }
    m_editingTextBlock->setCursorAtStart();
}

void MindMapNode::focusNextBlock() {
    if (!m_isEditing || !m_editingTextBlock) return;
    const int currentIndex = blockIndex(m_editingTextBlock);
    for (int i = currentIndex + 1; i < m_blocks.size(); ++i) {
        if (m_blocks[i]->type() == BlockType::Text) {
            auto* nextBlock = static_cast<TextBlock*>(m_blocks[i]);
            startEditBlock(nextBlock);
            nextBlock->setCursorAtStart();
            return;
        }
    }
    m_editingTextBlock->setCursorAtEnd();
}

void MindMapNode::finishEdit(bool ensureVisible) {
    if (!m_isEditing || !m_editingTextBlock) return;

    // 未提交的输入法预编辑不属于正文：先清掉显示层，等文本项失焦后再重置
    // 平台输入法组合，避免残留组合状态或把原始拼音串到下一个编辑节点。
    bool hadPreedit = false;
    for (auto* block : m_blocks) {
        if (block->type() != BlockType::Text) continue;
        auto* textBlock = static_cast<TextBlock*>(block);
        if (textBlock->textItem() && textBlock->textItem()->hasActivePreedit()) {
            hadPreedit = true;
            textBlock->textItem()->discardPreedit();
        }
    }

    // 不再在结束编辑时拆分并销毁文本块，避免当前文本项事件栈中出现悬空对象。
    QStringList newBlocks;
    for (auto* block : m_blocks) {
        if (block->type() == BlockType::Text) {
            newBlocks.append(static_cast<TextBlock*>(block)->toHtml());  // 【修复】toHtml() 保留格式
        }
    }

    TextBlock* editingBlock = m_editingTextBlock;
    m_isEditing = false;
    m_editingTextBlock = nullptr;
    notifyViewButtonState(this);

    QObject::disconnect(m_textConnection);

    editingBlock->setEditing(false);
    if (hadPreedit) QGuiApplication::inputMethod()->reset();

    // 结束编辑时取消块选中
    clearBlockSelection();
    // 恢复节点和所有子 item 的 z-value
    setZValue(m_oldZValue);
    // 【修复】只遍历当前实际存在的 childItems()，避免访问已删除 block 的悬空指针
    for (auto* child : childItems()) {
        auto it = m_childOldZValues.find(child);
        if (it != m_childOldZValues.end()) {
            child->setZValue(it.value());
        }
    }
    m_childOldZValues.clear();
    // External clicks transfer focus to their target after editing ends. Do
    // not focus an off-screen node here, since Qt may scroll it into view.
    if (ensureVisible) setFocus();

    // 恢复所有文本块的鼠标状态
    for (auto* block : m_blocks) {
        if (block->type() == BlockType::Text) {
            auto* tb = static_cast<TextBlock*>(block);
            tb->textItem()->setAcceptedMouseButtons(Qt::NoButton);
            tb->textItem()->unsetCursor();
        }
    }

    // 重新收集当前文本块内容
    QStringList finalBlocks;
    for (auto* block : m_blocks) {
        if (block->type() == BlockType::Text) {
            finalBlocks.append(static_cast<TextBlock*>(block)->toHtml());  // 【修复】toHtml() 保留格式
        }
    }

    if (finalBlocks != m_editBackup && s_undoStack) {
        s_undoStack->push(new EditTextCommand(this, m_editBackup, finalBlocks, ensureVisible));
    } else {
        calcNodeSize();
        MindMapNode* root = getRoot();
        // 收尾编辑后的重排必须保持视口不动：layoutTree() 会把根节点放回
        // 规范原点，直接调用会让整张图相对屏幕弹跳（尤其是点了画布空白
        // 结束编辑时）。
        relayout(root);
        if (ensureVisible && m_isSelected && scene() && !scene()->views().isEmpty()) {
            scene()->views().first()->ensureVisible(this, 50, 50);
        }
        if (scene()) scene()->update();
    }
}


void MindMapNode::cancelEdit() {
    if (!m_isEditing || !m_editingTextBlock) return;

    // 取消编辑时同样丢弃未提交的输入法预编辑，避免布局里留下幽灵拼音。
    bool hadPreedit = false;
    for (auto* block : m_blocks) {
        if (block->type() != BlockType::Text) continue;
        auto* textBlock = static_cast<TextBlock*>(block);
        if (textBlock->textItem() && textBlock->textItem()->hasActivePreedit()) {
            hadPreedit = true;
            textBlock->textItem()->discardPreedit();
        }
    }

    m_isEditing = false;
    TextBlock* editingBlock = m_editingTextBlock;
    m_editingTextBlock = nullptr;
    notifyViewButtonState(this);

    QObject::disconnect(m_textConnection);
    editingBlock->setEditing(false);
    if (hadPreedit) QGuiApplication::inputMethod()->reset();
    // 取消编辑时取消块选中
    clearBlockSelection();
    // 恢复节点和所有子 item 的 z-value
    setZValue(m_oldZValue);
    // 【修复】只遍历当前实际存在的 childItems()，避免访问已删除 block 的悬空指针
    for (auto* child : childItems()) {
        auto it = m_childOldZValues.find(child);
        if (it != m_childOldZValues.end()) {
            child->setZValue(it.value());
        }
    }
    m_childOldZValues.clear();

    // 恢复所有文本块的鼠标状态
    for (auto* block : m_blocks) {
        if (block->type() == BlockType::Text) {
            auto* tb = static_cast<TextBlock*>(block);
            tb->textItem()->setAcceptedMouseButtons(Qt::NoButton);
            tb->textItem()->unsetCursor();
        }
    }

    // 就地恢复已有文本项，不能在其自身键盘事件尚未返回时销毁它们。
    int backupIndex = 0;
    for (auto* block : m_blocks) {
        if (block->type() != BlockType::Text) continue;
        auto* textBlock = static_cast<TextBlock*>(block);
        if (backupIndex < m_editBackup.size()) {
            textBlock->setHtml(m_editBackup.at(backupIndex));
        }
        ++backupIndex;
    }

    setFocus();

    calcNodeSize();
    MindMapNode* root = getRoot();
    relayout(root);

    if (m_isSelected && scene() && !scene()->views().isEmpty()) {
        scene()->views().first()->ensureVisible(this, 50, 50);
    }
    if (scene()) scene()->update();
}


void MindMapNode::handleEditTab(bool shiftPressed) {
    if (!m_isEditing || !m_editingTextBlock) return;
    if (shiftPressed) {
        m_editingTextBlock->insertText("\t");
    } else {
        finishEdit();
    }
}

// ==================== 编辑过程中实时调整 ====================

void MindMapNode::onDocumentChanged() {
    PerformanceMetrics::ScopedTimer timer(PerformanceMetrics::Stage::TextChange);
    if (!m_isEditing || !m_editingTextBlock) return;

    // 编辑态也沿用当前层级样式，避免进入编辑时把动态字体改回旧默认值。
    const QFont font = styleForCurrentLevel().font();
    m_editingTextBlock->textItem()->setFont(font);
    qreal textWidth = m_textBlockWidth > 0 ? m_textBlockWidth : (rect().width() - MARGIN_H);
    if (textWidth < 60) textWidth = 60;
    m_editingTextBlock->textItem()->setFixedTextWidth(textWidth);
    // 【修复】移除 adjustSize()，避免文档 size() 被收缩
    // m_editingTextBlock->textItem()->document()->adjustSize();

    calcNodeSize();
    update();
}

// ==================== 展开 / 折叠 ====================

void MindMapNode::setSubtreeVisible(bool visible) {
    for (auto* child : m_children) {
        child->setVisible(visible);
        child->setSubtreeVisible(visible && child->isExpanded());
    }
    // 折叠父节点时，挂在它身上的概要节点和它们的括号一起隐藏。
    for (auto* summary : m_summaries) {
        if (!summary) continue;
        summary->setVisible(visible);
        summary->setSubtreeVisible(visible && summary->isExpanded());
        if (summary->summaryItem()) summary->summaryItem()->setVisible(visible);
    }
}

void MindMapNode::setExpanded(bool expanded) {
    if (m_expanded == expanded) return;
    m_expanded = expanded;

    for (auto* child : m_children) {
        child->setVisible(expanded);
        child->setSubtreeVisible(expanded && child->isExpanded());
    }

    for (auto* summary : m_summaries) {
        if (!summary) continue;
        summary->setVisible(expanded);
        summary->setSubtreeVisible(expanded && summary->isExpanded());
        if (summary->summaryItem()) summary->summaryItem()->setVisible(expanded);
    }

    if (MindMapNode* root = getRoot()) {
        relayout(root);
    }

    if (scene() && !scene()->views().isEmpty()) {
        if (auto* view = scene()->views().first()) {
            view->centerOn(this);
        }
    }
}

// ==================== 节点宽度拖拽调整（类似XMind）====================

MindMapNode::ResizeEdge MindMapNode::hitTestResizeEdge(const QPointF& pos) const {
    // 只在选中状态下检测（编辑状态也可以拖动边界）
    if (!m_isSelected || m_isEditing) return ResizeEdge::None;

    // 使用节点矩形本身（不扩展高亮框）
    QRectF r = rect();

    // 检测左右边缘（扩大判定范围到 15 像素）
    qreal edgeThreshold = 15; // 边缘检测阈值（像素）

    // 垂直方向：在整个节点高度范围内都可检测（包括高亮框扩展区域）
    qreal detectTop = r.top() - HIGHLIGHT_MARGIN;
    qreal detectBottom = r.bottom() + HIGHLIGHT_MARGIN;

    // 左边缘检测
    if (qAbs(pos.x() - r.left()) <= edgeThreshold &&
        pos.y() >= detectTop && pos.y() <= detectBottom) {
        return ResizeEdge::Left;
    }
    // 右边缘检测
    if (qAbs(pos.x() - r.right()) <= edgeThreshold &&
        pos.y() >= detectTop && pos.y() <= detectBottom) {
        return ResizeEdge::Right;
    }
    return ResizeEdge::None;
}

void MindMapNode::updateResizeCursor(ResizeEdge edge) {
    switch (edge) {
    case ResizeEdge::Left:
    case ResizeEdge::Right:
        setCursor(Qt::SizeHorCursor);
        break;
    default:
        unsetCursor();
        break;
    }
}

void MindMapNode::startNodeResize(ResizeEdge edge, const QPointF& pos) {
    if (m_isEditing || edge == ResizeEdge::None) return;
    m_isResizing = true;
    m_resizeEdge = edge;
    m_resizeStartPos = pos;
    m_resizeStartWidth = rect().width();
}

void MindMapNode::doNodeResize(const QPointF& pos) {
    if (!m_isResizing) return;

    qreal delta = 0;
    if (m_resizeEdge == ResizeEdge::Right) {
        delta = pos.x() - m_resizeStartPos.x();
    } else {
        // 左边缘：向右拖动增加宽度，向左拖动减小宽度
        delta = m_resizeStartPos.x() - pos.x();
    }

    qreal newWidth = m_resizeStartWidth + delta;
    newWidth = qBound(m_nodeMinWidth, newWidth, m_nodeMaxWidth);

    setNodeContentWidth(newWidth);
}

void MindMapNode::endNodeResize() {
    m_isResizing = false;
    m_resizeEdge = ResizeEdge::None;
    unsetCursor();
}

void MindMapNode::setTextBlockWidth(qreal width) {
    // 限制在有效范围内
    width = qBound(m_nodeMinWidth - MARGIN_H, width, m_nodeMaxWidth - MARGIN_H);
    m_textBlockWidth = width;
    invalidateSerializationCache();

    // 重新计算布局（calcNodeSize 会根据 m_textBlockWidth 设置文本块宽度）
    calcNodeSize();
    updateBlockLayout();
    update();
}

qreal MindMapNode::textBlockWidth() const {
    return m_textBlockWidth;
}

// 【保留兼容】setNodeContentWidth 现在也是设置文本块宽度
void MindMapNode::setNodeContentWidth(qreal width) {
    setTextBlockWidth(width - MARGIN_H);
}

void MindMapNode::applyTextLineWidthPreferenceToSubtree() {
    invalidateNodeSize();
    refreshNodeSizeIfNeeded();
    for (MindMapNode* child : m_children) child->applyTextLineWidthPreferenceToSubtree();
}

qreal MindMapNode::nodeContentWidth() const {
    return rect().width() - MARGIN_H;
}

// ==================== 导航辅助 ====================

MindMapNode* MindMapNode::getPrevSibling() const {
    if (!m_parent) return nullptr;
    auto siblings = m_parent->childNodes();
    int idx = siblings.indexOf(const_cast<MindMapNode*>(this));
    if (idx > 0) return siblings[idx - 1];
    return nullptr;
}

MindMapNode* MindMapNode::getNextSibling() const {
    if (!m_parent) return nullptr;
    auto siblings = m_parent->childNodes();
    int idx = siblings.indexOf(const_cast<MindMapNode*>(this));
    if (idx >= 0 && idx < siblings.size() - 1) return siblings[idx + 1];
    return nullptr;
}

MindMapNode* MindMapNode::getFirstChild() const {
    if (!m_expanded || m_children.isEmpty()) return nullptr;
    return m_children.first();
}

MindMapNode* MindMapNode::getRoot() {
    MindMapNode* root = this;
    while (root->m_parent) root = root->m_parent;
    return root;
}

// ==================== 连线 ====================

void MindMapNode::clearEdges() {
    PerformanceMetrics::ScopedTimer timer(PerformanceMetrics::Stage::EdgeClear, m_parent == nullptr);
    for (auto* child : m_children) {
        child->clearEdges();
    }
    // 概要节点允许有自己的子节点，它们的连线也要一起清掉。
    for (auto* summary : m_summaries) {
        if (summary) summary->clearEdges();
    }
    for (auto* edge : m_edgeItems) {
        if (edge && edge->scene()) edge->scene()->removeItem(edge);
        delete edge;
    }
    m_edgeItems.clear();
}

void MindMapNode::updateAllEdges() {
    PerformanceMetrics::ScopedTimer timer(PerformanceMetrics::Stage::EdgeRebuild, m_parent == nullptr);
    for (auto* child : m_children) {
        child->updateAllEdges();
    }
    for (auto* summary : m_summaries) {
        if (summary) summary->updateAllEdges();
    }
    updateEdges();
    // 关系连线几何跟随一切节点位置变化：挂在 updateAllEdges() 末尾
    // （仅根执行），单点覆盖 relayout/折叠/拖拽/方向键/宽度调整等
    // 全部路径——这些路径最终都会走到 updateAllEdges()。
    if (m_parent == nullptr) updateAllRelationshipsGeometry();
}

void MindMapNode::addRelationship(MindMapRelationshipItem* item) {
    if (!item || m_relationshipItems.contains(item)) return;
    m_relationshipItems.append(item);
    if (scene() && item->scene() != scene()) scene()->addItem(item);
    item->updateGeometry();
}

void MindMapNode::removeRelationship(MindMapRelationshipItem* item) {
    if (!item) return;
    const int idx = m_relationshipItems.indexOf(item);
    if (idx < 0) return;
    m_relationshipItems.removeAt(idx);
    // 图元与本节点脱钩（可能仍被调用方暂存）：先让视图忘掉它。
    MindMapView::notifyRelationshipItemGoingAway(item);
    if (item->scene()) item->scene()->removeItem(item);
}

void MindMapNode::updateAllRelationshipsGeometry() {
    // 仅根节点持有连线列表；防御性早退。
    if (m_parent != nullptr) return;
    for (auto* rel : m_relationshipItems) {
        if (rel && MindMapRelationshipItem::isLive(rel)) rel->updateGeometry();
    }
}

QVector<MindMapRelationshipItem*> MindMapNode::takeRelationshipsTouchingSubtree(MindMapNode* subtreeRoot) {
    QVector<MindMapRelationshipItem*> taken;
    if (m_parent != nullptr || !subtreeRoot) return taken;
    const auto endpointInside = [subtreeRoot](MindMapNode* endpoint) {
        for (MindMapNode* n = endpoint; n; n = n->parentNode()) {
            if (n == subtreeRoot) return true;
        }
        return false;
    };
    for (int i = m_relationshipItems.size() - 1; i >= 0; --i) {
        MindMapRelationshipItem* rel = m_relationshipItems.at(i);
        if (!rel || !MindMapRelationshipItem::isLive(rel)) continue;
        if (endpointInside(rel->fromNode()) || endpointInside(rel->toNode())) {
            taken.prepend(rel);
            m_relationshipItems.removeAt(i);
        }
    }
    return taken;
}

void MindMapNode::removeRelationshipsTouchingSubtree(MindMapNode* subtreeRoot) {
    const auto taken = takeRelationshipsTouchingSubtree(subtreeRoot);
    for (auto* rel : taken) {
        // 即将 delete：析构里会无条件通知视图，这里不必重复。
        if (rel && rel->scene()) rel->scene()->removeItem(rel);
        delete rel;
    }
}

void MindMapNode::updateEdges() {
    for (auto* edge : m_edgeItems) {
        if (edge && edge->scene()) edge->scene()->removeItem(edge);
        delete edge;
    }
    m_edgeItems.clear();

    if (!isVisible()) return;
    if (!scene()) return;
    if (m_children.isEmpty()) return;

    if (!m_expanded) {
        QPointF start = connectionPointRight();
        QPointF end   = mapToScene(rect().width() + H_GAP / 2, rect().height() / 2);

        auto* line = new QGraphicsLineItem(start.x(), start.y(), end.x(), end.y());
        QPen pen(themeEdgeColor());
        pen.setWidth(3);
        pen.setCapStyle(Qt::RoundCap);
        pen.setJoinStyle(Qt::RoundJoin);
        line->setPen(pen);
        line->setZValue(-1);
        scene()->addItem(line);
        m_edgeItems.append(line);
        return;
    }

    QPointF start = connectionPointRight();

    for (auto* child : m_children) {
        if (!child->scene()) continue;
        QPointF end = child->connectionPointLeft();
        qreal midX = start.x() + (end.x() - start.x()) / 2;

        auto* line1 = new QGraphicsLineItem(start.x(), start.y(), midX, start.y());
        auto* line2 = new QGraphicsLineItem(midX, start.y(), midX, end.y());
        auto* line3 = new QGraphicsLineItem(midX, end.y(), end.x(), end.y());

        QPen pen(themeEdgeColor());
        pen.setWidth(3);
        pen.setCapStyle(Qt::RoundCap);
        pen.setJoinStyle(Qt::RoundJoin);
        line1->setPen(pen);
        line2->setPen(pen);
        line3->setPen(pen);

        line1->setZValue(-1);
        line2->setZValue(-1);
        line3->setZValue(-1);

        scene()->addItem(line1);
        scene()->addItem(line2);
        scene()->addItem(line3);

        m_edgeItems.append(line1);
        m_edgeItems.append(line2);
        m_edgeItems.append(line3);
    }
}

QPointF MindMapNode::connectionPointRight() const {
    return mapToScene(rect().width(), rect().height() / 2);
}

QPointF MindMapNode::connectionPointLeft() const {
    return mapToScene(0, rect().height() / 2);
}

// ==================== 悬停与指示器检测 ====================

bool MindMapNode::updateHoverState(const QPointF& nodePos) {
    bool shouldHover = false;
    if (!m_isEditing && !m_isSelected) {
        QRectF r = rect();
        qreal top = -INDICATOR_HIT_RADIUS;
        qreal bottom = r.height() + INDICATOR_HIT_RADIUS;
        qreal right = r.width() + H_GAP / 2;
        qreal left = -INDICATOR_HIT_RADIUS;

        if (nodePos.y() >= top && nodePos.y() <= bottom
            && nodePos.x() >= left && nodePos.x() <= right) {
            shouldHover = true;
        }
    }
    if (m_isHovered != shouldHover) {
        m_isHovered = shouldHover;
        update();
        // 悬停概要节点时作用框显示为虚线。
        if (m_summaryItem) m_summaryItem->refreshState();
    }
    return shouldHover;
}

bool MindMapNode::hitIndicator(const QPointF& nodePos) const {
    if (m_children.isEmpty()) return false;
    QPointF indicatorCenter(rect().width() + H_GAP / 2, rect().height() / 2);
    return QLineF(nodePos, indicatorCenter).length() <= INDICATOR_HIT_RADIUS;
}

// ==================== 拖动重排序支持 ====================

int MindMapNode::calculateBlockInsertIndex(qreal localY) const {
    if (m_blocks.isEmpty()) return 0;

    qreal contentHeight = 0;
    for (auto* block : m_blocks) {
        contentHeight += block->cachedHeight();
    }
    contentHeight += (m_blocks.size() - 1) * BLOCK_SPACING;

    qreal contentTop = (rect().height() - contentHeight) / 2;

    for (int i = 0; i < m_blocks.size(); ++i) {
        qreal blockTop = contentTop;
        qreal blockBottom = blockTop + m_blocks[i]->cachedHeight();
        qreal midY = (blockTop + blockBottom) / 2;

        if (localY < midY) {
            return i;
        }
        contentTop += m_blocks[i]->cachedHeight() + BLOCK_SPACING;
    }

    return m_blocks.size();
}

void MindMapNode::showDragIndicator(int index) {
    if (m_blocks.isEmpty() || index < 0 || index > m_blocks.size()) {
        hideDragIndicator();
        return;
    }

    qreal contentHeight = 0;
    for (auto* block : m_blocks) {
        contentHeight += block->cachedHeight();
    }
    contentHeight += (m_blocks.size() - 1) * BLOCK_SPACING;

    qreal contentTop = (rect().height() - contentHeight) / 2;
    qreal indicatorY = contentTop;

    for (int i = 0; i < index && i < m_blocks.size(); ++i) {
        indicatorY += m_blocks[i]->cachedHeight() + BLOCK_SPACING;
    }

    const QLineF line(MARGIN_H / 2, indicatorY,
                      rect().width() - MARGIN_H / 2, indicatorY);
    if (!m_dragIndicator) {
        m_dragIndicator = new QGraphicsLineItem(line, this);
        QPen pen(QColor(0, 120, 255));
        pen.setWidth(2);
        pen.setStyle(Qt::DashLine);
        m_dragIndicator->setPen(pen);
        m_dragIndicator->setZValue(100);
    } else if (m_dragIndicator->line() != line) {
        m_dragIndicator->setLine(line);
    }
    m_dragIndicator->setVisible(true);
}

void MindMapNode::hideDragIndicator() {
    if (m_dragIndicator) m_dragIndicator->setVisible(false);
}

// ==================== 事件处理 ====================

void MindMapNode::handleChildPressEvent(QGraphicsSceneMouseEvent* event) {
    if (m_isEditing) {
        event->ignore();
        return;
    }

    // 取消其他节点的选中
    if (scene()) {
        for (auto* item : scene()->items()) {
            if (auto* node = dynamic_cast<MindMapNode*>(item)) {
                if (node != this) node->setNodeSelected(false);
            }
        }
    }

    // 如果当前有块被选中，点击节点空白位置则取消选中
    if (m_selectedBlock) {
        QPointF clickPos = event->pos();
        bool clickedOnBlock = false;
        for (auto* block : m_blocks) {
            if (block->type() == BlockType::Image) {
                auto* ib = static_cast<ImageBlock*>(block);
                if (ib->imageItem() && ib->imageItem()->boundingRect().translated(ib->blockPos()).contains(clickPos)) {
                    clickedOnBlock = true;
                    break;
                }
            } else if (block->type() == BlockType::Formula) {
                auto* fb = static_cast<FormulaBlock*>(block);
                if (fb->pixmapItem() && fb->pixmapItem()->boundingRect().translated(fb->blockPos()).contains(clickPos)) {
                    clickedOnBlock = true;
                    break;
                }
            }
        }
        if (!clickedOnBlock) {
            clearBlockSelection();
            MindMapNode* root = getRoot();
            relayout(root);
            if (scene()) scene()->update();
        }
    }

    setNodeSelected(true);
    QGraphicsRectItem::mousePressEvent(event);
}

void MindMapNode::handleChildMoveEvent(QGraphicsSceneMouseEvent* event) {
    QPointF nodePos = event->pos();
    updateHoverState(nodePos);
}

void MindMapNode::handleChildReleaseEvent(QGraphicsSceneMouseEvent* event) {
    Q_UNUSED(event)
}

void MindMapNode::mousePressEvent(QGraphicsSceneMouseEvent* event) {
    // 结束其他节点的编辑
    if (scene()) {
        for (auto* item : scene()->items()) {
            if (auto* node = dynamic_cast<MindMapNode*>(item)) {
                if (node != this && node->isEditing()) {
                    node->finishEdit();
                }
            }
        }
    }

    // 编辑状态下点击节点内部：不退出编辑，让子文本块自己处理焦点切换
    // 但如果点击的是图片或公式块，则先退出编辑（拆分），再处理点击
    if (m_isEditing && event->button() == Qt::LeftButton) {
        QPointF localPos = event->pos();
        bool onNonTextBlock = false;
        for (auto* block : m_blocks) {
            if (block->type() == BlockType::Image) {
                auto* ib = static_cast<ImageBlock*>(block);
                if (ib->imageItem() && ib->imageItem()->boundingRect().translated(ib->blockPos()).contains(localPos)) {
                    onNonTextBlock = true;
                    break;
                }
            } else if (block->type() == BlockType::Formula) {
                auto* fb = static_cast<FormulaBlock*>(block);
                if (fb->pixmapItem() && fb->pixmapItem()->boundingRect().translated(fb->blockPos()).contains(localPos)) {
                    onNonTextBlock = true;
                    break;
                }
            }
        }
        if (onNonTextBlock) {
            // 点击了图片/公式块：先退出编辑（拆分），然后处理点击
            // 【注意】finishEdit 会自动拆分文本块
            finishEdit();
            // 重新选中当前节点，让子 item 处理点击事件
            setNodeSelected(true);
            QGraphicsRectItem::mousePressEvent(event);
            return;
        }
        // 点击文本区域或空白处：不退出编辑
        if (rect().contains(localPos)) {
            event->accept();
            return;
        }
    }

    handleChildPressEvent(event);
}

void MindMapNode::mouseMoveEvent(QGraphicsSceneMouseEvent* event) {
    // 【新增】处理节点宽度拖拽
    if (m_isResizing) {
        doNodeResize(event->pos());
        event->accept();
        return;
    }

    // 【新增】悬停时检测高亮框边缘并更新光标
    if (m_isSelected && !m_isEditing) {
        ResizeEdge edge = hitTestResizeEdge(event->pos());
        updateResizeCursor(edge);
    }

    QGraphicsRectItem::mouseMoveEvent(event);
}

void MindMapNode::mouseReleaseEvent(QGraphicsSceneMouseEvent* event) {
    // 【新增】结束节点宽度拖拽
    if (m_isResizing && event->button() == Qt::LeftButton) {
        endNodeResize();
        // 【新增】触发全局重新布局
        MindMapNode* root = getRoot();
        if (root) {
            relayout(root);
        }
        if (scene()) scene()->update();
        event->accept();
        return;
    }

    QGraphicsRectItem::mouseReleaseEvent(event);
}

void MindMapNode::mouseDoubleClickEvent(QGraphicsSceneMouseEvent* event) {
    if (!m_isEditing) {
        setNodeSelected(true);
        startEdit();
    }
    QGraphicsRectItem::mouseDoubleClickEvent(event);
}

void MindMapNode::keyPressEvent(QKeyEvent* event) {
    if (m_isEditing) {
        // 编辑状态下优先处理选中的块（图片/公式）
        if (m_selectedBlock) {
            if (event->key() == Qt::Key_Delete || event->key() == Qt::Key_Backspace) {
                int idx = blockIndex(m_selectedBlock);
                if (idx >= 0) {
                    // 【修复】使用 RemoveBlockCommand 进入 undo 栈
                    if (s_undoStack && scene()) {
                        s_undoStack->push(new RemoveBlockCommand(this, idx, scene()));
                    } else {
                        removeBlockAt(idx);
                        // 【新增】删除块后，自动调整文本块宽度与节点一致
                        autoFitTextBlockWidths();
                        calcNodeSize();
                        MindMapNode* root = getRoot();
                        if (root) {
                            relayout(root);
                        }
                        if (scene()) scene()->update();
                    }
                    event->accept();
                    return;
                }
            }
            // Shift+Enter：在选中块下方插入空文本块
            if ((event->key() == Qt::Key_Return || event->key() == Qt::Key_Enter)
                && (event->modifiers() & Qt::ShiftModifier)) {
                int idx = blockIndex(m_selectedBlock);
                if (idx >= 0) {
                    // 【修复】使用 InsertBlockCommand 进入 undo 栈
                    TextBlock* newBlock = new TextBlock(this);
                    if (s_undoStack && scene()) {
                        s_undoStack->push(new InsertBlockCommand(this, newBlock, idx + 1, scene()));
                    } else {
                        addBlock(newBlock, idx + 1);
                    }
                    startEditBlock(newBlock);
                    clearBlockSelection();
                    event->accept();
                    return;
                }
            }
        }
        // 【修改】Shift+Enter 在合并状态下插入段落分隔
        if ((event->key() == Qt::Key_Return || event->key() == Qt::Key_Enter)
            && (event->modifiers() & Qt::ShiftModifier)) {
            if (m_editingTextBlock) {
                if (!(event->modifiers() & Qt::ControlModifier)) {
                    QTextCursor cursor = m_editingTextBlock->textItem()->textCursor();
                    cursor.insertBlock();
                    m_editingTextBlock->textItem()->setTextCursor(cursor);
                } else {
                    splitTextBlockAtCursor(m_editingTextBlock);
                }
            }
            event->accept();
            return;
        }
        QGraphicsRectItem::keyPressEvent(event);
        return;
    }

    if (!m_isSelected) {
        QGraphicsRectItem::keyPressEvent(event);
        return;
    }

    MindMapNode* root = getRoot();

    // 节点选中态下，Shift+Enter 在当前选中图片/公式下方插入文本块并进入编辑。
    if (m_selectedBlock
        && (event->key() == Qt::Key_Return || event->key() == Qt::Key_Enter)
        && (event->modifiers() & Qt::ShiftModifier)) {
        const int idx = blockIndex(m_selectedBlock);
        if (idx >= 0) {
            auto* newBlock = new TextBlock(this);
            if (s_undoStack && scene()) {
                s_undoStack->push(new InsertBlockCommand(this, newBlock, idx + 1, scene()));
            } else {
                addBlock(newBlock, idx + 1);
                applyStyle(styleForCurrentLevel());
            }
            // InsertBlockCommand::redo() performs the insertion; enter editing explicitly
            // afterward so both undo-enabled and direct paths have identical behavior.
            startEditBlock(newBlock);
            clearBlockSelection();
            event->accept();
            return;
        }
    }

    switch (event->key()) {
    case Qt::Key_Return:
    case Qt::Key_Enter: {
        // 概要节点不能有同级节点，Enter 直接忽略（Tab 建子节点仍然允许）。
        if (isSummary()) {
            event->accept();
            return;
        }
        if (!event->modifiers().testFlag(Qt::ShiftModifier)) {
            if (s_undoStack && scene()) {
                s_undoStack->push(new AddSiblingCommand(this, scene()));
            } else {
                MindMapNode* newNode = nullptr;
                if (m_parent) {
                    auto siblings = m_parent->childNodes();
                    int idx = siblings.indexOf(const_cast<MindMapNode*>(this));
                    newNode = new MindMapNode("", nullptr);
                    if (idx >= 0) {
                        m_parent->insertChild(idx + 1, newNode);
                    } else {
                        m_parent->addChild(newNode);
                    }
                } else {
                    newNode = new MindMapNode("", this);
                }
                if (newNode) {
                    if (scene()) scene()->addItem(newNode);
                    relayout(root);
                    setNodeSelected(false);
                    newNode->setNodeSelected(true);
                }
            }
            event->accept();  // 【修复】
        }
        break;
    }
    case Qt::Key_Tab: {
        if (!event->modifiers().testFlag(Qt::ShiftModifier)) {
            if (s_undoStack && scene()) {
                s_undoStack->push(new AddChildCommand(this, scene()));
            } else {
                auto* newNode = new MindMapNode("", this);
                if (scene()) scene()->addItem(newNode);
                relayout(root);
                setNodeSelected(false);
                newNode->setNodeSelected(true);
            }
            event->accept();  // 【修复】
        }
        break;
    }
    case Qt::Key_Delete:
    case Qt::Key_Backspace: {
        // 概要节点不是普通子节点，菜单/快捷键删除走自己的命令。
        if (isSummary()) {
            if (m_parent && scene() && s_undoStack) {
                s_undoStack->push(new RemoveSummaryCommand(this, scene()));
                event->accept();
                return;
            }
            if (m_parent) {
                MindMapNode* parent = m_parent;
                MindMapNode* fallback = parent;
                parent->removeSummary(this);
                detachSummaryItem();
                if (scene()) scene()->removeItem(this);
                setNodeSelected(false);
                if (fallback) fallback->setNodeSelected(true);
                relayout(parent->getRoot());
                delete this;
                event->accept();
                return;
            }
            event->accept();
            return;
        }
        // 优先删除选中的块
        if (m_selectedBlock) {
            int idx = blockIndex(m_selectedBlock);
            if (idx >= 0) {
                // 【修复】使用 RemoveBlockCommand 进入 undo 栈
                if (s_undoStack && scene()) {
                    s_undoStack->push(new RemoveBlockCommand(this, idx, scene()));
                } else {
                    removeBlockAt(idx);
                }
            }
            event->accept();
            return;
        }
        if (m_parent && scene()) {
            if (s_undoStack) {
                s_undoStack->push(new RemoveNodeCommand(this, scene()));
                event->accept();
                return;
            } else {
                auto* parent = m_parent;
                auto siblings = parent->childNodes();
                int idx = siblings.indexOf(const_cast<MindMapNode*>(this));

                MindMapNode* newSelected = nullptr;
                if (idx < siblings.size() - 1) {
                    newSelected = siblings[idx + 1];
                } else if (idx > 0) {
                    newSelected = siblings[idx - 1];
                } else {
                    newSelected = parent;
                }

                parent->removeChild(this);
                m_parent = nullptr;
                delete this;

                if (newSelected) {
                    newSelected->setNodeSelected(true);
                    root = newSelected->getRoot();
                    relayout(root);
                }
                event->accept();
                return;
            }
        }
        break;
    }
    case Qt::Key_Up: {
        auto* prev = getPrevSibling();
        if (prev) {
            setNodeSelected(false);
            prev->setNodeSelected(true);
            event->accept();  // 【修复】
        }
        break;
    }
    case Qt::Key_Down: {
        auto* next = getNextSibling();
        if (next) {
            setNodeSelected(false);
            next->setNodeSelected(true);
            event->accept();  // 【修复】
        }
        break;
    }
    case Qt::Key_Left: {
        if (m_parent) {
            setNodeSelected(false);
            m_parent->setNodeSelected(true);
            event->accept();  // 【修复】
        }
        break;
    }
    case Qt::Key_Right: {
        auto* firstChild = getFirstChild();
        if (firstChild) {
            setNodeSelected(false);
            firstChild->setNodeSelected(true);
            event->accept();  // 【修复】
        }
        break;
    }
    case Qt::Key_F2:
    case Qt::Key_Space: {
        startEdit();
        event->accept();  // 【修复】
        break;
    }
    default:
        QGraphicsRectItem::keyPressEvent(event);
    }
}

// ==================== 绘制 ====================

void MindMapNode::paint(QPainter* painter, const QStyleOptionGraphicsItem* option, QWidget* widget) {
    PerformanceMetrics::ScopedTimer timer(PerformanceMetrics::Stage::NodePaint);
    Q_UNUSED(option)
    Q_UNUSED(widget)

    painter->setRenderHint(QPainter::Antialiasing);

    QRectF r = rect();

    if (m_isHovered && !m_isSelected && !m_isEditing) {
        QRectF hr = r.adjusted(-HIGHLIGHT_MARGIN, -HIGHLIGHT_MARGIN,
                               HIGHLIGHT_MARGIN, HIGHLIGHT_MARGIN);
        QPen pen(themeHover());
        pen.setWidth(2);
        pen.setStyle(Qt::DashLine);
        painter->setPen(pen);
        if (m_shape == MindMapNodeShape::Rect) painter->drawRect(hr);
        else painter->drawRoundedRect(hr, CORNER_RADIUS + 3, CORNER_RADIUS + 3);
    }

    // 编辑状态下也显示蓝色选中框；节点本身样式保持不变。
    if (m_isSelected) {
        QRectF hr = r.adjusted(-HIGHLIGHT_MARGIN, -HIGHLIGHT_MARGIN,
                               HIGHLIGHT_MARGIN, HIGHLIGHT_MARGIN);
        QPen pen(themeHighlight());
        pen.setWidth(3);
        painter->setPen(pen);
        if (m_shape == MindMapNodeShape::Rect) painter->drawRect(hr);
        else painter->drawRoundedRect(hr, CORNER_RADIUS + 3, CORNER_RADIUS + 3);
    }

    QPainterPath path;
    if (m_shape == MindMapNodeShape::Rect) path.addRect(r);
    else path.addRoundedRect(r, CORNER_RADIUS, CORNER_RADIUS);
    painter->fillPath(path, m_fillColor);

    QPen pen(m_borderColor);
    pen.setWidth(m_borderWidth);
    painter->setPen(pen);
    const QRectF borderRect = r.adjusted(m_borderWidth / 2.0, m_borderWidth / 2.0,
                                         -m_borderWidth / 2.0, -m_borderWidth / 2.0);
    if (borderRect.isValid()) {
        if (m_shape == MindMapNodeShape::Rect) painter->drawRect(borderRect);
        else painter->drawRoundedRect(borderRect,
                                      qMax<qreal>(0, CORNER_RADIUS - m_borderWidth / 2.0),
                                      qMax<qreal>(0, CORNER_RADIUS - m_borderWidth / 2.0));
    }

    // 折叠/展开指示器（保持不变）
    if (!m_children.isEmpty() && (m_isHovered || m_isSelected)) {
        QPointF center(r.width() + H_GAP / 2, r.height() / 2);
        qreal rad = INDICATOR_RADIUS;

        painter->setBrush(Qt::white);
        QPen borderPen(themeEdgeColor());
        borderPen.setWidth(1);
        painter->setPen(borderPen);
        painter->drawEllipse(center, rad, rad);

        QPen symPen(themeEdgeColor());
        symPen.setWidth(2);
        painter->setPen(symPen);
        qreal half = rad * 0.5;

        painter->drawLine(QPointF(center.x() - half, center.y()),
                          QPointF(center.x() + half, center.y()));

        if (!m_expanded) {
            painter->drawLine(QPointF(center.x(), center.y() - half),
                              QPointF(center.x(), center.y() + half));
        }
    }
}

void MindMapNode::handleKeyPress(QKeyEvent* event) {
    keyPressEvent(event);
}

// ==================== 深拷贝 ====================

MindMapNode* MindMapNode::cloneSubtree() const {
    QJsonObject json = MindMapIO::serialize(const_cast<MindMapNode*>(this), "copy");
    MindMapNode* clone = MindMapIO::deserialize(json, nullptr);
    if (clone) {
        clone->m_parent = nullptr;
        clone->m_isSelected = false;
        clone->m_isEditing = false;
        clone->m_isHovered = false;
    }
    return clone;
}

// ==================== 主题颜色静态方法 ====================

void MindMapNode::setDarkMode(bool dark) {
    s_darkMode = dark;
}

bool MindMapNode::isDarkMode() {
    return s_darkMode;
}

QColor MindMapNode::themeEdgeColor() {
    // 【修复】深色模式下连接线改为浅蓝色，浅色模式下保持深蓝色
    return s_darkMode ? QColor(100, 160, 220) : QColor(0, 0, 139);
}

QColor MindMapNode::themeNodeFill() {
    // 【修复】深色模式下节点和连线颜色保持不变，沿用浅色模式颜色
    return QColor(211, 234, 253);
}

QColor MindMapNode::themeNodeBorder() {
    // 【修复】深色模式下节点和连线颜色保持不变，沿用浅色模式颜色
    return QColor(211, 234, 253);
}

QColor MindMapNode::themeNodeText() {
    // 【修复】深色模式下节点和连线颜色保持不变，沿用浅色模式颜色
    return QColor(5, 56, 96);
}

QColor MindMapNode::themeHighlight() {
    // 【修复】深色模式下节点和连线颜色保持不变，沿用浅色模式颜色
    return QColor(0, 120, 255);
}

QColor MindMapNode::themeHover() {
    // 【修复】深色模式下节点和连线颜色保持不变，沿用浅色模式颜色
    return QColor(180, 210, 240);
}

void MindMapNode::applyThemeColors() {
    if (!m_parent) {
        // 根节点保持原有样式
        return;
    }
    // 文档节点样式由 MindMapLevelStyles 管理，主题切换不得覆盖它们。
    m_highlightColor = themeHighlight();
    m_hoverColor = themeHover();

    // 【修复】只在非编辑状态下更新文本块颜色，避免与编辑状态冲突
    if (!m_isEditing) {
        for (auto* block : m_blocks) {
            if (block->type() == BlockType::Text) {
                auto* tb = static_cast<TextBlock*>(block);
                tb->textItem()->setDefaultTextColor(m_textColor);
            }
        }
        update();
    }
    // 编辑状态下：颜色变量已更新，但不修改textItem和调用update()
    // 等退出编辑后自然生效
}

// 【新增】自动调整所有文本块宽度与当前节点内容宽度一致
// 现在由 calcNodeSize 统一管理，此函数保留但不再重复设置
void MindMapNode::autoFitTextBlockWidths() {
    // calcNodeSize 已确保文本块宽度与节点一致，无需额外操作
}

    // calcNodeSize 已经确保文本块宽度与节点一致，无需额外操作
