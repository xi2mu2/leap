#include "MindMapCommands.h"
#include "MindMapNode.h"
#include <algorithm>
#include "MindMapBlock.h"
#include "MindMapImageItem.h"
#include "MindMapImageItem.h"
#include "MindMapView.h"
#include "MindMapIO.h"
#include "MindMapSummaryItem.h"
#include "MindMapRelationshipItem.h"

static MindMapNode* findSelectedNode(QGraphicsScene* scene) {
    if (!scene) return nullptr;
    for (auto* item : scene->items()) {
        if (auto* node = dynamic_cast<MindMapNode*>(item)) {
            if (node->isNodeSelected()) return node;
        }
    }
    return nullptr;
}

// 概要是由「同时选中的多个兄弟节点」创建出来的，所以这里收集全部选中节点，
// 而不是只取第一个——撤销概要时要能把当初的多选状态原样还原。
static QVector<MindMapNode*> findSelectedNodes(QGraphicsScene* scene) {
    QVector<MindMapNode*> nodes;
    if (!scene) return nodes;
    for (auto* item : scene->items()) {
        if (auto* node = dynamic_cast<MindMapNode*>(item)) {
            if (node->isNodeSelected()) nodes.append(node);
        }
    }
    return nodes;
}

// 把场景里除 keep 之外的所有节点一律取消选中。
// 撤销/重做必须走这里，不能只「把 target 设成选中」：那样用户在撤销之后
// 改选了别的节点（再按重做）时，旧选中会和新选中并存，界面出现两个高亮，
// 后续选中/删除/坍塌等操作就会作用到意料之外的节点集合上。
static void clearSelectionExcept(QGraphicsScene* scene, MindMapNode* keep) {
    if (!scene) return;
    for (auto* item : scene->items()) {
        if (auto* node = dynamic_cast<MindMapNode*>(item)) {
            if (node != keep && node->isNodeSelected()) node->setNodeSelected(false);
        }
    }
}

// 只让 target 一个节点处于选中态（target 必须真的挂在这个场景里）；
// target 为空或已不在场景中时就是只清空选中。
static void selectOnly(QGraphicsScene* scene, MindMapNode* target) {
    if (!scene) return;
    const bool usable = target && MindMapNode::isLive(target) && target->scene() == scene;
    clearSelectionExcept(scene, usable ? target : nullptr);
    if (usable) target->setNodeSelected(true);
}

void relayout(MindMapNode* root) {
    if (!root) return;
    // 结构性重排会把根节点放回规范原点，画面会整体位移。凡是命令触发的
    // 重排都走"重排但把内容钉在屏幕原位"，需要滚动的用例自己再调
    // triggerSceneExpand() 明确滚动到目标节点。
    if (root->scene() && !root->scene()->views().isEmpty()) {
        if (auto* view = dynamic_cast<MindMapView*>(root->scene()->views().first())) {
            view->relayoutKeepingViewport(root);
            return;
        }
    }
    root->clearEdges();
    root->layoutTree(0, 0);
    root->adjustLayout();
    // 坐标定稿后再算概要节点的括号与位置，最后才画连线。
    root->updateAllSummaryGeometry();
    root->updateAllEdges();
}

// 子树离开场景时必须同时清掉整棵子树的选中标记。
// 否则被撤销/删除的子树里原本选中的后代仍保留 m_isSelected=true：
// 它们离开场景时看不见、selectedNodes() 也不统计，但一旦重做/撤销把子树挂回，
// 这些后代就会「自己亮起来」，与主节点同时选中，之后撤销/删除会误伤这些节点。
static void clearSubtreeSelection(MindMapNode* node) {
    if (!node) return;
    node->setNodeSelected(false);
    for (auto* child : node->childNodes()) clearSubtreeSelection(child);
    for (auto* summary : node->summaryNodes()) clearSubtreeSelection(summary);
}

void detachSubtree(MindMapNode* node, QGraphicsScene* scene) {
    if (!node) return;
    clearSubtreeSelection(node);
    node->clearEdges();
    if (scene && node->scene()) scene->removeItem(node);
    for (auto* child : node->childNodes()) {
        detachSubtree(child, scene);
    }
    // 概要节点不在 childNodes 里，单独摘除；它们的括号是独立 item，也要一起离场。
    for (auto* summary : node->summaryNodes()) {
        if (!summary) continue;
        if (summary->summaryItem() && summary->summaryItem()->scene()) {
            // 摘出场景时立即通知视图：作用框悬停指针要马上作废，
            // 否则撤销/删除期间的一次 mouseMove 就会去摸这条已离场的图元。
            MindMapView::notifySummaryItemGoingAway(summary->summaryItem());
            summary->summaryItem()->scene()->removeItem(summary->summaryItem());
        }
        detachSubtree(summary, scene);
    }
}

void attachSubtree(MindMapNode* node, QGraphicsScene* scene) {
    if (!node) return;
    if (scene && !node->scene()) scene->addItem(node);
    for (auto* child : node->childNodes()) {
        attachSubtree(child, scene);
    }
    for (auto* summary : node->summaryNodes()) {
        if (!summary) continue;
        attachSubtree(summary, scene);
        if (summary->summaryItem() && scene && !summary->summaryItem()->scene()) {
            scene->addItem(summary->summaryItem());
        }
    }
}

void triggerSceneExpand(MindMapNode* node, bool ensureVisible = true) {
    if (!node || !node->scene()) return;
    if (!node->scene()->views().isEmpty()) {
        if (auto* view = dynamic_cast<MindMapView*>(node->scene()->views().first())) {
            view->ensureSceneRectContains();
            if (ensureVisible) view->ensureNodeVisible(node);
        }
    }
}

// ===== EditTextCommand =====
EditTextCommand::EditTextCommand(MindMapNode* node, const QStringList& oldBlocks, const QStringList& newBlocks,
                                 bool ensureVisible)
    : m_node(node), m_oldBlocks(oldBlocks), m_newBlocks(newBlocks), m_ensureVisible(ensureVisible) {
    setText("编辑节点文本");
}

static void applyBlockTexts(MindMapNode* node, const QStringList& texts) {
    if (!node) return;

    // 收集当前所有文本块
    QVector<TextBlock*> textBlocks;
    QVector<MindMapBlock*> nonTextBlocks;
    for (auto* block : node->blocks()) {
        if (block->type() == BlockType::Text) {
            textBlocks.append(static_cast<TextBlock*>(block));
        } else {
            nonTextBlocks.append(block);
        }
    }

    // 如果文本块数量不匹配，需要增删
    if (textBlocks.size() > texts.size()) {
        // 删除多余的文本块（从后往前删）
        for (int i = textBlocks.size() - 1; i >= texts.size(); --i) {
            int idx = node->blockIndex(textBlocks[i]);
            if (idx >= 0) node->removeBlockAt(idx);
        }
        textBlocks.resize(texts.size());
    } else if (textBlocks.size() < texts.size()) {
        // 添加新的文本块
        for (int i = textBlocks.size(); i < texts.size(); ++i) {
            TextBlock* tb = new TextBlock(node);
            node->addBlock(tb);
            textBlocks.append(tb);
        }
    }

    // 更新每个文本块的内容
    for (int i = 0; i < texts.size() && i < textBlocks.size(); ++i) {
        textBlocks[i]->setHtml(texts[i]);  // 【修复】setHtml() 保留格式
    }
}

void EditTextCommand::undo() {
    if (!m_node) return;
    applyBlockTexts(m_node, m_oldBlocks);
    relayout(m_node->getRoot());
    if (m_node->scene()) m_node->scene()->update();
    triggerSceneExpand(m_node, m_ensureVisible);
}

void EditTextCommand::redo() {
    if (!m_node) return;
    if (m_skipInitialRedo) {
        m_skipInitialRedo = false;
        // The node already contains the edited HTML when the command is pushed.
        // Still perform the required layout pass because editing may have changed
        // this node's size and affected sibling/descendant positions.
        relayout(m_node->getRoot());
        if (m_node->scene()) m_node->scene()->update();
        triggerSceneExpand(m_node, m_ensureVisible);
        return;
    }
    applyBlockTexts(m_node, m_newBlocks);
    relayout(m_node->getRoot());
    if (m_node->scene()) m_node->scene()->update();
    triggerSceneExpand(m_node, m_ensureVisible);
}

// ===== AddSiblingCommand =====
AddSiblingCommand::AddSiblingCommand(MindMapNode* refNode, QGraphicsScene* scene)
    : m_parent(nullptr), m_newNode(nullptr), m_index(-1), m_scene(scene),
      m_prevSelected(nullptr), m_ownsNode(false) {
    setText("添加节点");
    if (!refNode) return;
    m_prevSelected = findSelectedNode(scene);
    m_parent = refNode->parentNode();
    if (m_parent) {
        auto siblings = m_parent->childNodes();
        int idx = siblings.indexOf(refNode);
        m_index = (idx >= 0) ? idx + 1 : m_parent->childNodes().size();
    } else {
        m_parent = refNode;
        m_index = m_parent->childNodes().size();
    }
    m_newNode = new MindMapNode("", nullptr);
}

AddSiblingCommand::~AddSiblingCommand() {
    if (m_ownsNode && m_newNode && !m_newNode->parentNode() && !m_newNode->scene()) {
        delete m_newNode;
    }
}

void AddSiblingCommand::undo() {
    if (!m_newNode || !m_parent) return;
    m_parent->removeChild(m_newNode);
    detachSubtree(m_newNode, m_scene);
    // 先清空再恢复旧选中：撤销时可能已经改选了别的节点，
    // 只设 m_prevSelected 会让两个节点同时高亮。
    // m_prevSelected 可能已经在别的命令里被删掉（悬空），必须先查存活。
    if (m_prevSelected && !MindMapNode::isLive(m_prevSelected)) m_prevSelected = nullptr;
    clearSelectionExcept(m_scene, m_prevSelected);
    if (m_prevSelected) m_prevSelected->setNodeSelected(true);
    m_newNode->setNodeSelected(false);
    relayout(m_parent->getRoot());
    m_ownsNode = true;
    triggerSceneExpand(m_parent);
}

void AddSiblingCommand::redo() {
    if (!m_newNode || !m_parent) return;
    m_parent->insertChild(m_index, m_newNode);
    attachSubtree(m_newNode, m_scene);
    selectOnly(m_scene, m_newNode);
    relayout(m_parent->getRoot());
    m_ownsNode = false;
    triggerSceneExpand(m_newNode);
    if (m_scene && !m_scene->views().isEmpty()) {
        if (auto* view = dynamic_cast<MindMapView*>(m_scene->views().first()))
            view->ensureNodeInEditSafeZone(m_newNode);
    }
}

// ===== AddChildCommand =====
AddChildCommand::AddChildCommand(MindMapNode* parent, QGraphicsScene* scene)
    : m_parent(parent), m_newNode(nullptr), m_scene(scene),
      m_prevSelected(nullptr), m_ownsNode(false) {
    setText("添加子节点");
    if (!m_parent) return;
    m_prevSelected = findSelectedNode(scene);
    m_newNode = new MindMapNode("", nullptr);
}

AddChildCommand::~AddChildCommand() {
    if (m_ownsNode && m_newNode && !m_newNode->parentNode() && !m_newNode->scene()) {
        delete m_newNode;
    }
}

void AddChildCommand::undo() {
    if (!m_newNode || !m_parent) return;
    m_parent->removeChild(m_newNode);
    detachSubtree(m_newNode, m_scene);
    // 先清空再恢复旧选中：撤销时可能已经改选了别的节点，
    // 只设 m_prevSelected 会让两个节点同时高亮。
    // m_prevSelected 可能已经在别的命令里被删掉（悬空），必须先查存活。
    if (m_prevSelected && !MindMapNode::isLive(m_prevSelected)) m_prevSelected = nullptr;
    clearSelectionExcept(m_scene, m_prevSelected);
    if (m_prevSelected) m_prevSelected->setNodeSelected(true);
    m_newNode->setNodeSelected(false);
    relayout(m_parent->getRoot());
    m_ownsNode = true;
    triggerSceneExpand(m_parent);
}

void AddChildCommand::redo() {
    if (!m_newNode || !m_parent) return;
    m_parent->addChild(m_newNode);
    attachSubtree(m_newNode, m_scene);
    selectOnly(m_scene, m_newNode);
    relayout(m_parent->getRoot());
    m_ownsNode = false;
    triggerSceneExpand(m_newNode);
    if (m_scene && !m_scene->views().isEmpty()) {
        if (auto* view = dynamic_cast<MindMapView*>(m_scene->views().first()))
            view->ensureNodeInEditSafeZone(m_newNode);
    }
}

// ===== RemoveNodeCommand =====
RemoveNodeCommand::RemoveNodeCommand(MindMapNode* node, QGraphicsScene* scene)
    : m_node(node), m_parent(nullptr), m_index(-1), m_scene(scene), m_newSelected(nullptr) {
    setText("删除节点");
    if (!m_node) return;
    m_parent = m_node->parentNode();
    m_isSummaryNode = m_node->isSummary();
    if (m_isSummaryNode) {
        // 概要节点放在父节点的 m_summaries 里，下标、邻居都在那个容器里算。
        if (m_parent) {
            m_index = m_parent->summaryNodes().indexOf(m_node);
            m_summaryFirstIndex = m_node->coverFirstIndex();
            m_summaryLastIndex = m_node->coverLastIndex();
            auto siblings = m_parent->childNodes();
            if (m_summaryLastIndex >= 0 && m_summaryLastIndex < siblings.size()) {
                m_newSelected = siblings.at(m_summaryLastIndex);
            }
            if (!m_newSelected) m_newSelected = m_parent;
        }
        return;
    }
    if (m_parent) {
        m_index = m_parent->childNodes().indexOf(m_node);
        auto siblings = m_parent->childNodes();
        int idx = m_index;
        if (idx >= 0 && idx < siblings.size() - 1) {
            m_newSelected = siblings[idx + 1];
        } else if (idx > 0) {
            m_newSelected = siblings[idx - 1];
        } else {
            m_newSelected = m_parent;
        }
        // 被删的节点可能是某条概要的端点。构造发生在真正删除之前，
        // 正好用来记录「删除前」的区间，撤销时据此原样恢复。
        m_prunes.clear();
        const auto summaries = m_parent->summaryNodes();
        for (auto* summary : summaries) {
            if (!summary) continue;
            SummaryPrune prune;
            prune.summary = summary;
            prune.parent = m_parent;
            prune.index = m_parent->summaryNodes().indexOf(summary);
            prune.firstIndex = summary->coverFirstIndex();
            prune.lastIndex = summary->coverLastIndex();
            m_prunes.append(prune);
        }
    }
}

RemoveNodeCommand::~RemoveNodeCommand() {
    // 连线图元先回收：它们只持端点裸指针，端点子树随后就要释放。
    discardRelationshipPrunes(m_relPrunes);
    if (m_node && !m_node->parentNode() && !m_node->scene()) {
        delete m_node;
    }
    discardSummaryPrunes(m_prunes);
}

void RemoveNodeCommand::undo() {
    if (!m_node) return;
    if (m_parent) {
        if (m_isSummaryNode) {
            m_parent->addSummary(m_node, m_summaryFirstIndex, m_summaryLastIndex);
            if (!m_node->scene()) m_scene->addItem(m_node);
            for (auto* child : m_node->childNodes()) attachSubtree(child, m_scene);
        } else {
            m_parent->insertChild(m_index, m_node);
            attachSubtree(m_node, m_scene);
            restoreSummaryPrunes(m_prunes);
        }
        // 端点节点已挂回树上，连线跟着挂回根列表与场景。
        restoreRelationshipPrunes(m_relPrunes);
    }
    if (m_newSelected) m_newSelected->setNodeSelected(false);
    selectOnly(m_scene, m_node);
    relayout(m_node->getRoot());
    triggerSceneExpand(m_node);
}

void RemoveNodeCommand::redo() {
    if (!m_node) return;
    // 端点落在被删子树内的连线先摘除：此时节点还挂在树上，能找到根，
    // 且必须赶在 detachSubtree 把端点移出场景之前，否则画面上会残留
    // 指向已离场节点的悬空曲线。
    m_relPrunes = pruneRelationshipsTouchingSubtree(m_node);
    if (m_parent) {
        if (m_isSummaryNode) {
            m_parent->removeSummary(m_node);
            m_node->detachSummaryItem();
            for (auto* child : m_node->childNodes()) detachSubtree(child, m_scene);
        } else {
            m_parent->removeChild(m_node);
            applySummaryPrunes(m_prunes);
        }
    }
    detachSubtree(m_node, m_scene);
    m_node->setNodeSelected(false);
    selectOnly(m_scene, m_newSelected);
    if (m_parent) relayout(m_parent->getRoot());
    else if (m_newSelected) relayout(m_newSelected->getRoot());
    triggerSceneExpand(m_newSelected ? m_newSelected : m_parent);
}

// ===== ToggleExpandCommand =====
ToggleExpandCommand::ToggleExpandCommand(MindMapNode* node, bool expanded)
    : m_node(node), m_newExpanded(expanded), m_oldExpanded(node ? node->isExpanded() : true) {
    setText(expanded ? "展开节点" : "折叠节点");
}

void ToggleExpandCommand::undo() {
    if (!m_node) return;
    m_node->setExpanded(m_oldExpanded);
    triggerSceneExpand(m_node);
}

void ToggleExpandCommand::redo() {
    if (!m_node) return;
    m_node->setExpanded(m_newExpanded);
    triggerSceneExpand(m_node);
}

// ===== DragMoveCommand =====
DragMoveCommand::DragMoveCommand(MindMapNode* node, MindMapNode* oldParent, int oldIndex,
                                 MindMapNode* newParent, int newIndex, QGraphicsScene* scene)
    : m_node(node), m_oldParent(oldParent), m_oldIndex(oldIndex),
      m_newParent(newParent), m_newIndex(newIndex), m_scene(scene) {
    setText("移动节点");
}

DragMoveCommand::~DragMoveCommand() {
    discardSummaryPrunes(m_prunes);
}

void DragMoveCommand::undo() {
    if (!m_node || !m_newParent) return;
    m_newParent->removeChild(m_node);
    if (m_oldParent) {
        if (m_oldIndex >= 0) {
            m_oldParent->insertChild(m_oldIndex, m_node);
        } else {
            m_oldParent->addChild(m_node);
        }
        // 迁走时旧父节点上被摘掉的概要素，回到原位之后重新挂上。
        restoreSummaryPrunes(m_prunes);
    }
    if (m_scene) {
        if (!m_node->scene()) m_scene->addItem(m_node);
        for (auto* child : m_node->childNodes()) {
            attachSubtree(child, m_scene);
        }
    }
    MindMapNode* root = m_node->getRoot();
    relayout(root);
    if (m_scene) m_scene->update();
    triggerSceneExpand(m_node);
}

void DragMoveCommand::redo() {
    if (!m_node || !m_newParent) return;
    // 先记录旧父节点的概要素，节点迁走之后区间可能变空。
    m_prunes.clear();
    if (m_oldParent) {
        QVector<MindMapNode*> moved;
        moved.append(m_node);
        collectPrunableSummaries(moved, m_prunes);
        m_oldParent->removeChild(m_node);
    }
    if (m_newIndex >= 0) {
        m_newParent->insertChild(m_newIndex, m_node);
    } else {
        m_newParent->addChild(m_node);
    }
    if (m_oldParent) applySummaryPrunes(m_prunes);
    if (m_scene) {
        if (!m_node->scene()) m_scene->addItem(m_node);
        for (auto* child : m_node->childNodes()) {
            attachSubtree(child, m_scene);
        }
    }
    MindMapNode* root = m_newParent->getRoot();
    relayout(root);
    if (m_scene) m_scene->update();
    triggerSceneExpand(m_node);
}

MultiReparentCommand::MultiReparentCommand(const QVector<MindMapNode*>& nodes,
                                           MindMapNode* newParent, int newIndex,
                                           QGraphicsScene* scene)
    : m_nodes(nodes), m_newParent(newParent), m_newIndex(newIndex), m_scene(scene) {
    for (MindMapNode* node : m_nodes) {
        MindMapNode* parent = node ? node->parentNode() : nullptr;
        m_oldParents.append(parent);
        m_oldIndices.append(parent ? parent->childNodes().indexOf(node) : -1);
    }
    setText(QStringLiteral("移动多个节点"));
}

void MultiReparentCommand::detachFromCurrentParents() {
    for (MindMapNode* node : m_nodes) {
        if (node && node->parentNode()) node->parentNode()->removeChild(node);
    }
}

void MultiReparentCommand::restoreOldParents() {
    QVector<int> order;
    for (int i = 0; i < m_nodes.size(); ++i) {
        if (m_nodes[i] && m_oldParents[i]) order.append(i);
    }
    std::sort(order.begin(), order.end(), [this](int a, int b) {
        if (m_oldParents[a] != m_oldParents[b])
            return quintptr(m_oldParents[a]) < quintptr(m_oldParents[b]);
        return m_oldIndices[a] < m_oldIndices[b];
    });
    for (int i : order) {
        m_oldParents[i]->insertChild(m_oldIndices[i], m_nodes[i]);
    }
}

MultiReparentCommand::~MultiReparentCommand() {
    discardSummaryPrunes(m_prunes);
}

void MultiReparentCommand::undo() {
    if (m_nodes.isEmpty()) return;
    detachFromCurrentParents();
    restoreOldParents();
    restoreSummaryPrunes(m_prunes);
    for (MindMapNode* node : m_nodes) attachSubtree(node, m_scene);
    MindMapNode* root = m_nodes.first() ? m_nodes.first()->getRoot() : nullptr;
    relayout(root);
    if (m_scene) m_scene->update();
}

void MultiReparentCommand::redo() {
    if (m_nodes.isEmpty() || !m_newParent) return;
    int adjustedIndex = m_newIndex;
    for (int i = 0; i < m_nodes.size(); ++i) {
        if (m_oldParents[i] == m_newParent && m_oldIndices[i] < m_newIndex)
            --adjustedIndex;
    }
    // 迁走之前先把各旧父节点上的概要素记下来：区间可能就此变空。
    m_prunes.clear();
    collectPrunableSummaries(m_nodes, m_prunes);
    detachFromCurrentParents();
    adjustedIndex = qBound(0, adjustedIndex, int(m_newParent->childNodes().size()));
    for (int i = 0; i < m_nodes.size(); ++i) {
        m_newParent->insertChild(adjustedIndex + i, m_nodes[i]);
        attachSubtree(m_nodes[i], m_scene);
    }
    applySummaryPrunes(m_prunes);
    MindMapNode* root = m_newParent->getRoot();
    relayout(root);
    if (m_scene) m_scene->update();
}

// ===== PasteSubtreeCommand =====
PasteSubtreeCommand::PasteSubtreeCommand(MindMapNode* targetParent, MindMapNode* clonedRoot, QGraphicsScene* scene)
    : m_targetParent(targetParent), m_clonedRoot(clonedRoot), m_scene(scene), m_ownsNode(true) {
    setText("粘贴子树");
}

PasteSubtreeCommand::~PasteSubtreeCommand() {
    if (m_ownsNode && m_clonedRoot && !m_clonedRoot->parentNode() && !m_clonedRoot->scene()) {
        delete m_clonedRoot;
    }
}

void PasteSubtreeCommand::undo() {
    if (!m_clonedRoot || !m_targetParent) return;
    m_targetParent->removeChild(m_clonedRoot);
    detachSubtree(m_clonedRoot, m_scene);
    m_ownsNode = true;
    MindMapNode* root = m_targetParent->getRoot();
    relayout(root);
    triggerSceneExpand(m_targetParent);
}

void PasteSubtreeCommand::redo() {
    if (!m_clonedRoot || !m_targetParent) return;
    m_targetParent->addChild(m_clonedRoot);
    attachSubtree(m_clonedRoot, m_scene);
    m_ownsNode = false;
    MindMapNode* root = m_targetParent->getRoot();
    relayout(root);
    triggerSceneExpand(m_clonedRoot);
}

// ===== InsertBlockCommand =====
InsertBlockCommand::InsertBlockCommand(MindMapNode* node, MindMapBlock* block, int index, QGraphicsScene* scene)
    : m_node(node), m_block(block), m_index(index), m_scene(scene), m_ownsBlock(true) {
    setText("插入内容块");
}

InsertBlockCommand::~InsertBlockCommand() {
    if (m_ownsBlock && m_block) {
        // 【修复】如果 block 有 graphicsItem 且 parentItem 是 MindMapNode，
        // 需要先解除父子关系，让 block 析构时安全 delete item
        if (m_block->type() == BlockType::Image) {
            auto* ib = static_cast<ImageBlock*>(m_block);
            if (ib->imageItem() && ib->imageItem()->parentItem()) {
                ib->imageItem()->setParentItem(nullptr);
            }
        } else if (m_block->type() == BlockType::Formula) {
            auto* fb = static_cast<FormulaBlock*>(m_block);
            if (fb->pixmapItem() && fb->pixmapItem()->parentItem()) {
                fb->pixmapItem()->setParentItem(nullptr);
            }
        }
        delete m_block;
    }
}

void InsertBlockCommand::undo() {
    if (!m_node || !m_block) return;
    int idx = m_node->blockIndex(m_block);
    if (idx >= 0) {
        // 【修复】使用 takeBlockAt 只移除不删除，避免 double-free
        MindMapBlock* taken = m_node->takeBlockAt(idx);
        // 确保取出的就是我们持有的 block
        if (taken && taken != m_block) {
            // 防御性处理：如果取出的是别的 block，删除它
            delete taken;
        }
    }
    // block 已从节点列表移除，图形项也必须脱离节点并隐藏。
    // 否则图片/公式虽然不再属于 m_blocks，仍会继续绘制，
    // 表现为撤销插入后内容没有消失。
    if (m_block->type() == BlockType::Image) {
        auto* ib = static_cast<ImageBlock*>(m_block);
        if (ib->imageItem()) {
            ib->imageItem()->setParentItem(nullptr);
            ib->imageItem()->setVisible(false);
            ib->imageItem()->setImageSelected(false);
        }
    } else if (m_block->type() == BlockType::Formula) {
        auto* fb = static_cast<FormulaBlock*>(m_block);
        if (fb->pixmapItem()) {
            fb->pixmapItem()->setParentItem(nullptr);
            fb->pixmapItem()->setVisible(false);
            fb->pixmapItem()->setFormulaSelected(false);
        }
    }
    m_ownsBlock = true;
    MindMapNode* root = m_node->getRoot();
    if (root) {
        relayout(root);
    }
    // 【新增】撤销插入后，自动调整文本块宽度与节点一致
    m_node->autoFitTextBlockWidths();
    m_node->calcNodeSize();
    if (root) {
        relayout(root);
    }
    if (m_scene) m_scene->update();
    triggerSceneExpand(m_node);
}

void InsertBlockCommand::redo() {
    if (!m_node || !m_block) return;
    // 【修复】不要从场景中移除 graphicsItem
    // ImageBlock/FormulaBlock 的 graphicsItem 是 MindMapNode 的子 item
    // 只要 MindMapNode 在场景中，它们就在场景中
    // 我们只需要确保它们在 m_blocks 列表中，updateBlockLayout 会设置位置
    m_node->addBlock(m_block, m_index);
    // 重新建立 block 与 item 的关联（图片/公式块需要）
    if (m_block->type() == BlockType::Image) {
        auto* ib = static_cast<ImageBlock*>(m_block);
        if (ib->imageItem()) {
            ib->imageItem()->setParentItem(m_node);
            ib->imageItem()->setVisible(true);
            ib->imageItem()->setImageBlock(ib);
        }
    } else if (m_block->type() == BlockType::Formula) {
        auto* fb = static_cast<FormulaBlock*>(m_block);
        if (fb->pixmapItem()) {
            fb->pixmapItem()->setParentItem(m_node);
            fb->pixmapItem()->setVisible(true);
            fb->pixmapItem()->setFormulaBlock(fb);
        }
    }
    m_ownsBlock = false;
    MindMapNode* root = m_node->getRoot();
    if (root) {
        relayout(root);
    }
    // 【新增】插入图片/公式后，自动调整文本块宽度与节点一致
    m_node->autoFitTextBlockWidths();
    m_node->calcNodeSize();
    if (root) {
        relayout(root);
    }
    if (m_scene) m_scene->update();
    triggerSceneExpand(m_node);
}

// ===== RemoveBlockCommand =====
RemoveBlockCommand::RemoveBlockCommand(MindMapNode* node, int index, QGraphicsScene* scene)
    : m_node(node), m_block(nullptr), m_index(index), m_scene(scene), m_ownsBlock(false) {
    setText("删除内容块");
    if (m_node && index >= 0 && index < m_node->blocks().size()) {
        m_block = m_node->blocks()[index];
    }
}

RemoveBlockCommand::~RemoveBlockCommand() {
    if (m_ownsBlock && m_block) {
        // 【修复】先解除父子关系，避免 block 析构时的 double-free
        if (m_block->type() == BlockType::Image) {
            auto* ib = static_cast<ImageBlock*>(m_block);
            if (ib->imageItem() && ib->imageItem()->parentItem()) {
                ib->imageItem()->setParentItem(nullptr);
            }
        } else if (m_block->type() == BlockType::Formula) {
            auto* fb = static_cast<FormulaBlock*>(m_block);
            if (fb->pixmapItem() && fb->pixmapItem()->parentItem()) {
                fb->pixmapItem()->setParentItem(nullptr);
            }
        }
        delete m_block;
    }
}

void RemoveBlockCommand::undo() {
    if (!m_node || !m_block) return;
    m_node->addBlock(m_block, m_index);
    // 【修复】撤销删除时，恢复 Image/Formula 图形项的可见性
    if (m_block->type() == BlockType::Image) {
        auto* ib = static_cast<ImageBlock*>(m_block);
        if (ib->imageItem()) {
            ib->imageItem()->setVisible(true);
            ib->imageItem()->setParentItem(m_node);
        }
    } else if (m_block->type() == BlockType::Formula) {
        auto* fb = static_cast<FormulaBlock*>(m_block);
        if (fb->pixmapItem()) {
            fb->pixmapItem()->setVisible(true);
            fb->pixmapItem()->setParentItem(m_node);
        }
    }
    m_ownsBlock = false;
    relayout(m_node->getRoot());
    // 【新增】撤销删除后，自动调整文本块宽度与节点一致
    m_node->autoFitTextBlockWidths();
    m_node->calcNodeSize();
    relayout(m_node->getRoot());
    if (m_scene) m_scene->update();
    triggerSceneExpand(m_node);
}

void RemoveBlockCommand::redo() {
    if (!m_node || !m_block) return;
    int idx = m_node->blockIndex(m_block);
    if (idx >= 0) {
        // 【修复】使用 takeBlockAt 只移除不删除，避免 double-free
        MindMapBlock* taken = m_node->takeBlockAt(idx);
        // 确保取出的就是我们持有的 block
        if (taken && taken != m_block) {
            // 防御性处理：如果取出的是别的 block，删除它
            // 先解除父子关系
            if (taken->type() == BlockType::Image) {
                auto* ib = static_cast<ImageBlock*>(taken);
                if (ib->imageItem() && ib->imageItem()->parentItem()) {
                    ib->imageItem()->setParentItem(nullptr);
                }
            } else if (taken->type() == BlockType::Formula) {
                auto* fb = static_cast<FormulaBlock*>(taken);
                if (fb->pixmapItem() && fb->pixmapItem()->parentItem()) {
                    fb->pixmapItem()->setParentItem(nullptr);
                }
            }
            delete taken;
        }
        // 【修复】删除 block 后，将 Image/Formula 的图形项从画面中隐藏，避免残留显示
        if (m_block->type() == BlockType::Image) {
            auto* ib = static_cast<ImageBlock*>(m_block);
            if (ib->imageItem()) {
                ib->imageItem()->setParentItem(nullptr);
                ib->imageItem()->setVisible(false);
            }
        } else if (m_block->type() == BlockType::Formula) {
            auto* fb = static_cast<FormulaBlock*>(m_block);
            if (fb->pixmapItem()) {
                fb->pixmapItem()->setParentItem(nullptr);
                fb->pixmapItem()->setVisible(false);
            }
        }
    }
    m_ownsBlock = true;
    relayout(m_node->getRoot());
    // 【新增】删除后，自动调整文本块宽度与节点一致
    m_node->autoFitTextBlockWidths();
    m_node->calcNodeSize();
    relayout(m_node->getRoot());
    if (m_scene) m_scene->update();
    triggerSceneExpand(m_node);
}

// ===== MoveBlockCommand =====
MoveBlockCommand::MoveBlockCommand(MindMapNode* node, int oldIndex, int newIndex, QGraphicsScene* scene)
    : m_node(node), m_oldIndex(oldIndex), m_newIndex(newIndex), m_scene(scene) {
    setText("移动内容块");
}

void MoveBlockCommand::undo() {
    if (!m_node) return;
    const int movedIndex = m_newIndex > m_oldIndex ? m_newIndex - 1 : m_newIndex;
    m_node->moveBlock(movedIndex, m_oldIndex);
    relayout(m_node->getRoot());
    if (m_scene) m_scene->update();
    triggerSceneExpand(m_node);
}

void MoveBlockCommand::redo() {
    if (!m_node) return;
    m_node->moveBlock(m_oldIndex, m_newIndex);
    relayout(m_node->getRoot());
    if (m_scene) m_scene->update();
    triggerSceneExpand(m_node);
}

MoveMediaBlockCommand::MoveMediaBlockCommand(MindMapNode* node, MindMapBlock* mediaBlock,
                                             const QVector<MindMapBlock*>& beforeBlocks,
                                             const QVector<MindMapBlock*>& afterBlocks,
                                             const QVector<MindMapBlock*>& transientBlocks,
                                             QGraphicsScene* scene)
    : m_node(node), m_mediaBlock(mediaBlock), m_beforeBlocks(beforeBlocks),
      m_afterBlocks(afterBlocks), m_scene(scene) {
    setText("移动图片或公式");
    for (MindMapBlock* block : beforeBlocks) if (!m_allBlocks.contains(block)) m_allBlocks.append(block);
    for (MindMapBlock* block : afterBlocks) if (!m_allBlocks.contains(block)) m_allBlocks.append(block);
    for (MindMapBlock* block : transientBlocks) if (!m_allBlocks.contains(block)) m_allBlocks.append(block);
}

MoveMediaBlockCommand::~MoveMediaBlockCommand() {
    if (!m_node) return;
    const QVector<MindMapBlock*> current = m_node->blocks();
    for (MindMapBlock* block : m_allBlocks) {
        if (block && !current.contains(block)) delete block;
    }
}

void MoveMediaBlockCommand::apply(const QVector<MindMapBlock*>& blocks) {
    if (!m_node) return;
    for (MindMapBlock* block : m_allBlocks) {
        if (block && !blocks.contains(block) && block->type() == BlockType::Text)
            static_cast<TextBlock*>(block)->textItem()->setVisible(false);
    }
    m_node->restoreBlockSequence(blocks);
    if (m_node->selectedBlock() && m_node->selectedBlock() != m_mediaBlock)
        m_node->setSelectedBlock(m_mediaBlock);
    relayout(m_node->getRoot());
    if (m_scene) m_scene->update();
    triggerSceneExpand(m_node);
}

void MoveMediaBlockCommand::undo() {
    apply(m_beforeBlocks);
}

void MoveMediaBlockCommand::redo() {
    if (m_skipInitialRedo) {
        m_skipInitialRedo = false;
        return;
    }
    apply(m_afterBlocks);
}

// ===== SplitTextBlockCommand =====
SplitTextBlockCommand::SplitTextBlockCommand(MindMapNode* node, TextBlock* block, int blockIndex,
                                             int cursorPosition, QGraphicsScene* scene)
    : m_node(node), m_originalBlock(block), m_newBlock(nullptr), m_blockIndex(blockIndex),
      m_cursorPosition(cursorPosition), m_scene(scene), m_ownsNewBlock(false) {
    setText("拆分文本块");
    // 拆分前的完整内容：撤销时按 html 还原，段落/字符格式一并回来。
    if (block) {
        m_originalHtml = block->toHtml();
    }
}

SplitTextBlockCommand::~SplitTextBlockCommand() {
    if (m_ownsNewBlock && m_newBlock) {
        delete m_newBlock;
    }
}

void SplitTextBlockCommand::undo() {
    if (!m_node || !m_originalBlock) return;
    // 把新块从节点上摘下（takeBlockAt 不 delete，留给 redo 复用）
    if (m_newBlock) {
        int idx = m_node->blockIndex(m_newBlock);
        if (idx >= 0) {
            m_node->takeBlockAt(idx);
        }
        m_newBlock->textItem()->setVisible(false);
    }
    // 恢复原文本块内容（含段落/字符格式）
    if (!m_originalHtml.isEmpty()) {
        m_originalBlock->setHtml(m_originalHtml);
        m_originalBlock->setCursorPosition(m_cursorPosition);
    }
    m_ownsNewBlock = true;
    relayout(m_node->getRoot());
    if (m_scene) m_scene->update();
    triggerSceneExpand(m_node);
}

void SplitTextBlockCommand::redo() {
    if (!m_node || !m_originalBlock) return;
    if (m_beforeHtml.isEmpty()) {
        // 首次执行：按文档坐标无损拆分（段落/字符格式随各自文档带走）
        m_originalBlock->setCursorPosition(m_cursorPosition);
        m_newBlock = m_originalBlock->splitAtCursorPreservingFormats();
        if (!m_newBlock) return;
        m_beforeHtml = m_originalBlock->toHtml();
        m_afterHtml = m_newBlock->toHtml();
    } else {
        m_originalBlock->setHtml(m_beforeHtml);
        if (!m_newBlock) {
            m_newBlock = new TextBlock(m_node);
        }
        m_newBlock->setHtml(m_afterHtml);
    }
    m_node->addBlock(m_newBlock, m_blockIndex + 1);
    m_newBlock->textItem()->setVisible(true);
    m_ownsNewBlock = false;
    relayout(m_node->getRoot());
    if (m_scene) m_scene->update();
    triggerSceneExpand(m_node);
    // 将焦点切换到新块
    m_node->startEditBlock(m_newBlock);
}

// ===== MergeTextBlockCommand =====
MergeTextBlockCommand::MergeTextBlockCommand(MindMapNode* node, int blockIndex, Direction dir, QGraphicsScene* scene)
    : m_node(node), m_blockIndex(blockIndex), m_direction(dir), m_scene(scene), m_newBlock(nullptr), m_ownsNewBlock(false) {
    setText(dir == WithPrevious ? "合并到上一个文本块" : "合并到下一个文本块");
    if (!m_node) return;
    auto blocks = m_node->blocks();
    if (dir == WithPrevious) {
        if (blockIndex > 0 && blockIndex < blocks.size()) {
            if (auto* prev = dynamic_cast<TextBlock*>(blocks[blockIndex - 1])) {
                m_firstHtml = prev->toHtml();
            }
            if (auto* curr = dynamic_cast<TextBlock*>(blocks[blockIndex])) {
                m_secondHtml = curr->toHtml();
                m_cursorPosition = m_node->blocks()[blockIndex - 1]->type() == BlockType::Text
                    ? static_cast<TextBlock*>(m_node->blocks()[blockIndex - 1])->toPlainText().length() + curr->cursorPosition()
                    : curr->cursorPosition();
            }
        }
    } else {
        if (blockIndex >= 0 && blockIndex + 1 < blocks.size()) {
            if (auto* curr = dynamic_cast<TextBlock*>(blocks[blockIndex])) {
                m_firstHtml = curr->toHtml();
                m_cursorPosition = curr->cursorPosition();
            }
            if (auto* next = dynamic_cast<TextBlock*>(blocks[blockIndex + 1])) {
                m_secondHtml = next->toHtml();
            }
        }
    }
}

MergeTextBlockCommand::~MergeTextBlockCommand() {
    if (m_ownsNewBlock && m_newBlock) {
        delete m_newBlock;
    }
}

void MergeTextBlockCommand::undo() {
    if (!m_node) return;
    if (m_direction == WithPrevious) {
        auto blocks = m_node->blocks();
        TextBlock* previous = nullptr;
        if (m_blockIndex - 1 >= 0 && m_blockIndex - 1 < blocks.size()) {
            if ((previous = dynamic_cast<TextBlock*>(blocks[m_blockIndex - 1]))) {
                previous->setHtml(m_firstHtml);
            }
        }
        if (!m_newBlock) {
            m_newBlock = new TextBlock(m_node);
            m_newBlock->setHtml(m_secondHtml);
        }
        m_node->addBlock(m_newBlock, m_blockIndex);
        m_ownsNewBlock = false;
        relayout(m_node->getRoot());
        if (m_scene) m_scene->update();
        triggerSceneExpand(m_node);
        if (previous) {
            m_node->startEditBlock(previous);
            previous->setCursorPosition(m_cursorPosition);
        }
    } else {
        auto blocks = m_node->blocks();
        if (m_blockIndex >= 0 && m_blockIndex < blocks.size()) {
            if (auto* curr = dynamic_cast<TextBlock*>(blocks[m_blockIndex])) {
                curr->setHtml(m_firstHtml);
            }
        }
        if (!m_newBlock) {
            m_newBlock = new TextBlock(m_node);
            m_newBlock->setHtml(m_secondHtml);
        }
        m_node->addBlock(m_newBlock, m_blockIndex + 1);
        m_ownsNewBlock = false;
        relayout(m_node->getRoot());
        if (m_scene) m_scene->update();
        triggerSceneExpand(m_node);
        if (auto* curr = dynamic_cast<TextBlock*>(m_node->blocks()[m_blockIndex])) {
            m_node->startEditBlock(curr);
            curr->setCursorPosition(m_cursorPosition);
        }
    }
}

void MergeTextBlockCommand::redo() {
    if (!m_node) return;
    if (m_direction == WithPrevious) {
        auto blocks = m_node->blocks();
        if (m_blockIndex <= 0 || m_blockIndex >= blocks.size()) return;
        auto* prev = dynamic_cast<TextBlock*>(blocks[m_blockIndex - 1]);
        auto* curr = dynamic_cast<TextBlock*>(blocks[m_blockIndex]);
        if (!prev || !curr) return;
        prev->mergeWith(curr);
        m_node->removeBlockAt(m_blockIndex);
        auto newBlocks = m_node->blocks();
        if (m_blockIndex - 1 >= 0 && m_blockIndex - 1 < newBlocks.size()) {
            if (auto* prev = dynamic_cast<TextBlock*>(newBlocks[m_blockIndex - 1])) {
                m_node->startEditBlock(prev);
                prev->setCursorPosition(m_cursorPosition);
            }
        }
        triggerSceneExpand(m_node);
    } else {
        auto blocks = m_node->blocks();
        if (m_blockIndex < 0 || m_blockIndex + 1 >= blocks.size()) return;
        auto* curr = dynamic_cast<TextBlock*>(blocks[m_blockIndex]);
        auto* next = dynamic_cast<TextBlock*>(blocks[m_blockIndex + 1]);
        if (!curr || !next) return;
        curr->mergeWith(next);
        m_node->removeBlockAt(m_blockIndex + 1);
        auto newBlocks = m_node->blocks();
        if (m_blockIndex >= 0 && m_blockIndex < newBlocks.size()) {
            if (auto* curr = dynamic_cast<TextBlock*>(newBlocks[m_blockIndex])) {
                m_node->startEditBlock(curr);
                curr->setCursorPosition(m_cursorPosition);
            }
        }
        triggerSceneExpand(m_node);
    }
}


// ===== ResizeImageCommand =====
ResizeImageCommand::ResizeImageCommand(MindMapNode* node, int blockIndex, const QSizeF& oldSize, const QSizeF& newSize, QGraphicsScene* scene)
    : m_node(node), m_blockIndex(blockIndex), m_oldSize(oldSize), m_newSize(newSize), m_scene(scene) {
    setText("缩放图片");
}

void ResizeImageCommand::undo() {
    if (!m_node) return;
    auto blocks = m_node->blocks();
    if (m_blockIndex < 0 || m_blockIndex >= blocks.size()) return;
    if (auto* ib = dynamic_cast<ImageBlock*>(blocks[m_blockIndex])) {
        ib->setImageSize(m_oldSize);
        m_node->calcNodeSize();
        relayout(m_node->getRoot());
        // 【新增】撤销缩放后，自动调整文本块宽度与节点一致
        m_node->autoFitTextBlockWidths();
        m_node->calcNodeSize();
        relayout(m_node->getRoot());
        if (m_scene) m_scene->update();
        triggerSceneExpand(m_node);
    }
}

void ResizeImageCommand::redo() {
    if (!m_node) return;
    auto blocks = m_node->blocks();
    if (m_blockIndex < 0 || m_blockIndex >= blocks.size()) return;
    if (auto* ib = dynamic_cast<ImageBlock*>(blocks[m_blockIndex])) {
        ib->setImageSize(m_newSize);
        m_node->calcNodeSize();
        relayout(m_node->getRoot());
        // 【新增】缩放图片后，自动调整文本块宽度与节点一致
        m_node->autoFitTextBlockWidths();
        m_node->calcNodeSize();
        relayout(m_node->getRoot());
        if (m_scene) m_scene->update();
        triggerSceneExpand(m_node);
    }
}

// ===== EditFormulaCommand =====
EditFormulaCommand::EditFormulaCommand(MindMapNode* node, int blockIndex, const QString& oldLatex, const QString& newLatex,
                                        const QPixmap& oldPixmap, const QPixmap& newPixmap, QGraphicsScene* scene)
    : m_node(node), m_blockIndex(blockIndex), m_oldLatex(oldLatex), m_newLatex(newLatex),
      m_oldPixmap(oldPixmap), m_newPixmap(newPixmap), m_scene(scene) {
    setText("编辑公式");
}

void EditFormulaCommand::undo() {
    if (!m_node) return;
    auto blocks = m_node->blocks();
    if (m_blockIndex < 0 || m_blockIndex >= blocks.size()) return;
    if (auto* fb = dynamic_cast<FormulaBlock*>(blocks[m_blockIndex])) {
        fb->setLatexCode(m_oldLatex);
        fb->updatePixmap(m_oldPixmap);
        m_node->calcNodeSize();
        relayout(m_node->getRoot());
        // 【新增】撤销公式编辑后，自动调整文本块宽度与节点一致
        m_node->autoFitTextBlockWidths();
        m_node->calcNodeSize();
        relayout(m_node->getRoot());
        if (m_scene) m_scene->update();
        triggerSceneExpand(m_node);
    }
}

void EditFormulaCommand::redo() {
    if (!m_node) return;
    auto blocks = m_node->blocks();
    if (m_blockIndex < 0 || m_blockIndex >= blocks.size()) return;
    if (auto* fb = dynamic_cast<FormulaBlock*>(blocks[m_blockIndex])) {
        fb->setLatexCode(m_newLatex);
        fb->updatePixmap(m_newPixmap);
        m_node->calcNodeSize();
        relayout(m_node->getRoot());
        // 【新增】编辑公式后，自动调整文本块宽度与节点一致
        m_node->autoFitTextBlockWidths();
        m_node->calcNodeSize();
        relayout(m_node->getRoot());
        if (m_scene) m_scene->update();
        triggerSceneExpand(m_node);
    }
}

// ===== FormatTextCommand =====
FormatTextCommand::FormatTextCommand(MindMapNode* node, int blockIndex,
                                     const QString& oldHtml, const QString& newHtml,
                                     int cursorPos, QGraphicsScene* scene)
    : m_node(node), m_blockIndex(blockIndex), m_oldHtml(oldHtml), m_newHtml(newHtml),
      m_cursorPos(cursorPos), m_scene(scene) {
    setText("修改文字格式");
}

void FormatTextCommand::undo() {
    if (!m_node) return;
    auto blocks = m_node->blocks();
    if (m_blockIndex < 0 || m_blockIndex >= blocks.size()) return;
    if (auto* tb = dynamic_cast<TextBlock*>(blocks[m_blockIndex])) {
        tb->setHtml(m_oldHtml);
        m_node->calcNodeSize();
        MindMapNode* root = m_node->getRoot();
        if (root) {
            relayout(root);
        }
        if (m_scene) m_scene->update();
        triggerSceneExpand(m_node);
        // 恢复编辑状态
        if (!m_node->isEditing()) {
            m_node->startEditBlock(tb);
        }
        QTextCursor cursor = tb->textItem()->textCursor();
        cursor.setPosition(qMin(m_cursorPos, tb->toPlainText().length()));
        tb->textItem()->setTextCursor(cursor);
    }
}

void FormatTextCommand::redo() {
    if (!m_node) return;
    auto blocks = m_node->blocks();
    if (m_blockIndex < 0 || m_blockIndex >= blocks.size()) return;
    if (auto* tb = dynamic_cast<TextBlock*>(blocks[m_blockIndex])) {
        tb->setHtml(m_newHtml);
        m_node->calcNodeSize();
        MindMapNode* root = m_node->getRoot();
        if (root) {
            relayout(root);
        }
        if (m_scene) m_scene->update();
        triggerSceneExpand(m_node);
        // 恢复编辑状态
        if (!m_node->isEditing()) {
            m_node->startEditBlock(tb);
        }
        QTextCursor cursor = tb->textItem()->textCursor();
        cursor.setPosition(qMin(m_cursorPos, tb->toPlainText().length()));
        tb->textItem()->setTextCursor(cursor);
    }
}

// ===== ResizeNodeCommand =====
ResizeNodeCommand::ResizeNodeCommand(MindMapNode* node, qreal oldWidth, qreal newWidth, QGraphicsScene* scene)
    : m_node(node), m_oldWidth(oldWidth), m_newWidth(newWidth), m_scene(scene) {
    setText("调整节点宽度");
}

void ResizeNodeCommand::undo() {
    if (!m_node) return;
    m_node->setNodeContentWidth(m_oldWidth);
    relayout(m_node->getRoot());
    if (m_scene) m_scene->update();
}

void ResizeNodeCommand::redo() {
    if (!m_node) return;
    m_node->setNodeContentWidth(m_newWidth);
    relayout(m_node->getRoot());
    if (m_scene) m_scene->update();
}

// ===== ReplaceDocumentCommand =====
ReplaceDocumentCommand::ReplaceDocumentCommand(const QJsonObject& oldDoc, const QJsonObject& newDoc,
                                               QGraphicsScene* scene, const QString& text)
    : m_oldDoc(oldDoc), m_newDoc(newDoc), m_scene(scene) {
    setText(text);
}

void ReplaceDocumentCommand::install(const QJsonObject& doc) {
    if (!m_scene) return;

    // 空文档直接放弃：宁可什么都不做，也不能把现有文档清空之后装不进新树。
    if (doc.isEmpty()) return;

    // 把场景里的旧文档整体清掉。调用方在 push 之前已经 clear() 过撤销栈，
    // 所以这里 delete 不会让别的命令拿到悬空指针。
    // MindMapNode 析构会递归删除子节点（析构里 child->m_parent = nullptr 再 delete），
    // 因此只需摘掉根节点并删除它。
    QVector<MindMapNode*> roots;
    for (auto* item : m_scene->items()) {
        if (auto* node = dynamic_cast<MindMapNode*>(item)) {
            if (!node->parentNode()) roots.append(node);
        }
    }
    for (auto* node : roots) {
        detachSubtree(node, m_scene);
    }
    for (auto* node : roots) {
        delete node;
    }
    // 连线等残留 item。clear() 会连带销毁挂在场景上的概要作用框图元，
    // 而视图里可能还留着指向它们的交互指针，所以先让视图整体失联。
    if (!m_scene->views().isEmpty()) {
        if (auto* view = dynamic_cast<MindMapView*>(m_scene->views().first())) {
            view->resetForSceneChange();
        }
    }
    m_scene->clear();

    MindMapNode* newRoot = MindMapIO::deserialize(doc, m_scene);
    if (!newRoot) return;

    newRoot->layoutTree(0, 0);
    newRoot->adjustLayout();
    // adjustLayout 可能再移动整棵子树，概要几何必须在最终位置上重算。
    newRoot->updateAllSummaryGeometry();
    newRoot->updateAllEdges();
    newRoot->setNodeSelected(true);
    m_scene->update();

    if (!m_scene->views().isEmpty()) {
        if (auto* view = dynamic_cast<MindMapView*>(m_scene->views().first())) {
            view->ensureSceneRectContains();
            view->centerOn(newRoot);
        }
    }
}

void ReplaceDocumentCommand::redo() {
    // push() 会立刻调一次 redo()，那时场景里还是旧文档，正好由这里替换掉。
    install(m_newDoc);
}

void ReplaceDocumentCommand::undo() {
    install(m_oldDoc);
}

// ===== 概要节点命令 =====

// 把场景里除 except 之外的节点全部取消选中。
// 只留 target 一个节点处于选中态。
// 这里必须把「除 target 之外的全部节点」都取消选中——创建概要时用户可能同时
// 选中了多个兄弟节点（那正是 canCreateSummary() 允许的情况），若保留其中任何一个，
// 建完概要后 selectedNodeCount() 就 > 1，视图 keyPressEvent 会走多选分支把 Space
// 吞掉，新建的概要节点就按 F2/Space 都进不了编辑。
// （实现已上移到文件开头，供各撤销/重做路径共用。）

AddSummaryCommand::AddSummaryCommand(MindMapNode* parent, int firstIndex, int lastIndex,
                                     QGraphicsScene* scene)
    : m_parent(parent), m_scene(scene) {
    setText(QStringLiteral("添加概要"));
    m_firstIndex = qMin(firstIndex, lastIndex);
    m_lastIndex = qMax(firstIndex, lastIndex);
    if (!m_parent) return;

    m_prevSelectedNodes = findSelectedNodes(scene);

    // 概要节点不进父节点的 m_children，只挂在 m_summaries 里，
    // 这样布局、导出、导航都不需要额外过滤。
    m_summary = new MindMapNode(QString(), nullptr);
    m_parent->addSummary(m_summary, m_firstIndex, m_lastIndex);
    attachSubtree(m_summary, m_scene);
    // push() 会紧接着调一次 redo()，构造里已经建好了，跳过那一次。
    m_skipInitialRedo = true;

    relayout(m_parent->getRoot());
    selectOnly(m_scene, m_summary);
    if (m_scene) m_scene->update();
    triggerSceneExpand(m_summary);
    if (m_scene && !m_scene->views().isEmpty()) {
        if (auto* view = dynamic_cast<MindMapView*>(m_scene->views().first()))
            view->ensureNodeInEditSafeZone(m_summary);
    }
}

AddSummaryCommand::~AddSummaryCommand() {
    discardRelationshipPrunes(m_relPrunes);
    if (m_ownsNode && m_summary && !m_summary->parentNode() && !m_summary->scene()) {
        delete m_summary;
    }
}

void AddSummaryCommand::undo() {
    if (!m_summary || !m_parent) return;
    // 概要节点即将离场：端点为它的连线先摘除（此时它还挂在树上）。
    m_relPrunes = pruneRelationshipsTouchingSubtree(m_summary);
    m_parent->removeSummary(m_summary);
    // 括号是挂场景的独立图元，撤销时也要一起摘掉。
    m_summary->detachSummaryItem();
    detachSubtree(m_summary, m_scene);
    m_summary->setNodeSelected(false);
    // 先清空当前选中（用户可能已在撤销前改选了别的节点），
    // 再还原创建概要前的多选状态（当初被概要的那几个兄弟节点）。
    clearSelectionExcept(m_scene, nullptr);
    for (MindMapNode* prev : m_prevSelectedNodes) {
        if (prev && MindMapNode::isLive(prev) && prev->scene()) prev->setNodeSelected(true);
    }
    relayout(m_parent->getRoot());
    m_ownsNode = true;
    triggerSceneExpand(m_parent);
}

void AddSummaryCommand::redo() {
    if (!m_summary || !m_parent) return;
    if (m_skipInitialRedo) {
        // 构造时已经把节点挂好并选好，push() 紧接着的这次 redo 什么都不用做。
        m_skipInitialRedo = false;
        m_ownsNode = false;
        return;
    }
    m_parent->addSummary(m_summary, m_firstIndex, m_lastIndex);
    attachSubtree(m_summary, m_scene);
    // 概要节点已挂回，undo 里摘除的连线跟着挂回。
    restoreRelationshipPrunes(m_relPrunes);
    selectOnly(m_scene, m_summary);
    relayout(m_parent->getRoot());
    m_ownsNode = false;
    triggerSceneExpand(m_summary);
}

// ===== ChangeSummaryRangeCommand =====
ChangeSummaryRangeCommand::ChangeSummaryRangeCommand(MindMapNode* summary,
                                                     int oldFirst, int oldLast,
                                                     int newFirst, int newLast)
    : m_summary(summary),
      m_oldFirst(qMin(oldFirst, oldLast)),
      m_oldLast(qMax(oldFirst, oldLast)),
      m_newFirst(qMin(newFirst, newLast)),
      m_newLast(qMax(newFirst, newLast)) {
    setText(QStringLiteral("调整概要范围"));
}

// 区间两端都换成下标对应的兄弟节点，同时回写指针，避免端点指针悬空。
static void applySummaryRange(MindMapNode* summary, int first, int last) {
    if (!summary || !summary->parentNode()) return;
    const QVector<MindMapNode*> siblings = summary->parentNode()->childNodes();
    if (siblings.isEmpty()) return;
    first = qBound(0, first, siblings.size() - 1);
    last = qBound(0, last, siblings.size() - 1);
    summary->setCoverRange(siblings.at(first), siblings.at(last), first, last);
}

void ChangeSummaryRangeCommand::undo() {
    applySummaryRange(m_summary, m_oldFirst, m_oldLast);
    if (m_summary) relayout(m_summary->getRoot());
}

void ChangeSummaryRangeCommand::redo() {
    applySummaryRange(m_summary, m_newFirst, m_newLast);
    if (m_summary) relayout(m_summary->getRoot());
}

// ===== RemoveSummaryCommand =====
RemoveSummaryCommand::RemoveSummaryCommand(MindMapNode* summary, QGraphicsScene* scene)
    : m_summary(summary), m_scene(scene) {
    setText(QStringLiteral("删除概要"));
    if (!m_summary) return;
    m_parent = m_summary->parentNode();
    if (m_parent) m_index = m_parent->summaryNodes().indexOf(m_summary);
    m_firstIndex = m_summary->coverFirstIndex();
    m_lastIndex = m_summary->coverLastIndex();
    m_prevSelected = m_summary->isNodeSelected() ? m_parent : nullptr;
}

RemoveSummaryCommand::~RemoveSummaryCommand() {
    discardRelationshipPrunes(m_relPrunes);
    if (m_ownsNode && m_summary && !m_summary->parentNode() && !m_summary->scene()) {
        delete m_summary;
    }
}

void RemoveSummaryCommand::undo() {
    if (!m_summary || !m_parent) return;
    m_parent->addSummary(m_summary, m_firstIndex, m_lastIndex);
    attachSubtree(m_summary, m_scene);
    // 概要节点已挂回，redo 里摘除的连线跟着挂回。
    restoreRelationshipPrunes(m_relPrunes);
    selectOnly(m_scene, m_summary);
    relayout(m_parent->getRoot());
    m_ownsNode = false;
    triggerSceneExpand(m_summary);
}

void RemoveSummaryCommand::redo() {
    if (!m_summary || !m_parent) return;
    // 概要节点即将离场：端点为它的连线先摘除（此时它还挂在树上）。
    m_relPrunes = pruneRelationshipsTouchingSubtree(m_summary);
    m_summary->setNodeSelected(false);
    m_parent->removeSummary(m_summary);
    // 括号/横线是挂场景的独立图元，节点留在命令里不析构，必须在这里显式摘掉，
    // 否则删掉概要节点后它的前驱连线还留在画面上。
    m_summary->detachSummaryItem();
    detachSubtree(m_summary, m_scene);
    // 先清空当前选中再恢复父节点：删除概要前用户可能已经改选了别的节点，
    // 若只把父节点设成选中，两者会同时高亮。
    clearSelectionExcept(m_scene, m_prevSelected);
    if (m_prevSelected) m_prevSelected->setNodeSelected(true);
    relayout(m_parent->getRoot());
    m_ownsNode = true;
    triggerSceneExpand(m_parent);
}

// ===== 概要自动清理 =====

// 收集一批节点所在父节点上的全部概要（连同它们当前的区间）。
// 必须在真正删除/移动节点之前调用：此时下标还覆盖着即将消失的那个节点，
// 撤销时按这份区间恢复才能把节点重新纳回范围内。
void collectPrunableSummaries(const QVector<MindMapNode*>& nodes, QVector<SummaryPrune>& out) {
    QVector<MindMapNode*> parents;
    for (auto* node : nodes) {
        MindMapNode* parent = node ? node->parentNode() : nullptr;
        if (parent && !parents.contains(parent)) parents.append(parent);
    }
    for (auto* parent : parents) {
        const auto summaries = parent->summaryNodes();
        for (auto* summary : summaries) {
            if (!summary) continue;
            SummaryPrune prune;
            prune.summary = summary;
            prune.parent = parent;
            prune.index = parent->summaryNodes().indexOf(summary);
            prune.firstIndex = summary->coverFirstIndex();
            prune.lastIndex = summary->coverLastIndex();
            out.append(prune);
        }
    }
}

// 结构变化完成之后调用：区间已经变空的概要就地摘除（不删除节点，所有权交给调用方）。
void applySummaryPrunes(QVector<SummaryPrune>& prunes) {
    for (auto& prune : prunes) {
        if (!prune.summary || !prune.parent) continue;
        if (prune.summary->parentNode() != prune.parent) continue;
        if (!prune.summary->summaryRangeEmpty()) continue;
        prune.summary->setNodeSelected(false);
        QGraphicsScene* scene = prune.parent->scene();
        prune.parent->removeSummary(prune.summary);
        // 连同括号一起离场；概要节点自己的子树也要跟着走，
        // 否则自动清理之后它的子节点会孤零零地留在画面上。
        prune.summary->detachSummaryItem();
        detachSubtree(prune.summary, scene);
    }
}

// 命令析构时调用：摘下来的概要没人再复活，连子树一起回收。
void discardSummaryPrunes(QVector<SummaryPrune>& prunes) {
    for (auto& prune : prunes) {
        MindMapNode* summary = prune.summary;
        if (!summary) continue;
        if (summary->parentNode() || summary->scene()) continue;
        delete summary;
    }
    prunes.clear();
}

// 撤销结构变化之后调用：把之前摘除的概要按原区间挂回去。
void restoreSummaryPrunes(QVector<SummaryPrune>& prunes) {
    for (auto& prune : prunes) {
        if (!prune.summary || !prune.parent) continue;
        if (prune.summary->parentNode()) continue;
        QGraphicsScene* scene = prune.parent->scene();
        prune.parent->addSummary(prune.summary, prune.firstIndex, prune.lastIndex);
        attachSubtree(prune.summary, scene);
    }
}

// ===== 关系连线命令 =====

AddRelationshipCommand::AddRelationshipCommand(MindMapNode* from, MindMapNode* to,
                                               bool arrowAtFrom, bool arrowAtTo,
                                               QGraphicsScene* scene)
    : m_scene(scene) {
    setText(QStringLiteral("添加连线"));
    if (!from || !to) return;
    // 构造时就地建好图元并挂到根上；push() 紧接着的 redo 跳过。
    m_item = new MindMapRelationshipItem(from, to);
    m_item->setArrowAtFrom(arrowAtFrom);
    m_item->setArrowAtTo(arrowAtTo);
    // 新建连线默认样式（钉 from 端 + 对称浅弧）：样式状态存在图元上，
    // undo 删除后 redo 只是重新挂回根，重建即原样，无需在 redo 里重放。
    m_item->applyDefaultStyle();
    from->getRoot()->addRelationship(m_item);
    m_skipInitialRedo = true;
    m_ownsItem = false;
}

AddRelationshipCommand::~AddRelationshipCommand() {
    // 撤销后本命令持有图元；重做态下图元归文档所有。
    if (m_ownsItem && MindMapRelationshipItem::isLive(m_item)) {
        delete m_item;
    }
}

void AddRelationshipCommand::undo() {
    if (!MindMapRelationshipItem::isLive(m_item)) return;
    MindMapNode* from = m_item->fromNode();
    if (MindMapNode::isLive(from)) {
        if (MindMapNode* root = from->getRoot()) root->removeRelationship(m_item);
    }
    m_ownsItem = true;
}

void AddRelationshipCommand::redo() {
    if (m_skipInitialRedo) {
        m_skipInitialRedo = false;
        return;
    }
    if (!MindMapRelationshipItem::isLive(m_item)) return;
    MindMapNode* from = m_item->fromNode();
    if (MindMapNode::isLive(from)) {
        if (MindMapNode* root = from->getRoot()) {
            root->addRelationship(m_item);
            m_ownsItem = false;
        }
    }
}

RemoveRelationshipCommand::RemoveRelationshipCommand(MindMapRelationshipItem* item,
                                                     QGraphicsScene* scene)
    : m_item(item), m_scene(scene) {
    setText(QStringLiteral("删除连线"));
}

RemoveRelationshipCommand::~RemoveRelationshipCommand() {
    if (m_ownsItem && MindMapRelationshipItem::isLive(m_item)) {
        delete m_item;
    }
}

void RemoveRelationshipCommand::undo() {
    if (!MindMapRelationshipItem::isLive(m_item)) return;
    MindMapNode* from = m_item->fromNode();
    if (MindMapNode::isLive(from)) {
        if (MindMapNode* root = from->getRoot()) {
            root->addRelationship(m_item);
            m_ownsItem = false;
        }
    }
}

void RemoveRelationshipCommand::redo() {
    if (!MindMapRelationshipItem::isLive(m_item)) return;
    MindMapNode* from = m_item->fromNode();
    if (MindMapNode::isLive(from)) {
        if (MindMapNode* root = from->getRoot()) root->removeRelationship(m_item);
    }
    m_ownsItem = true;
}

EditRelationshipLabelCommand::EditRelationshipLabelCommand(MindMapRelationshipItem* item,
                                                           const QString& oldLabel,
                                                           const QString& newLabel)
    : m_item(item), m_oldLabel(oldLabel), m_newLabel(newLabel) {
    setText(newLabel.isEmpty() ? QStringLiteral("删除连线标签") : QStringLiteral("编辑连线标签"));
}

void EditRelationshipLabelCommand::undo() {
    if (MindMapRelationshipItem::isLive(m_item)) m_item->setLabel(m_oldLabel);
}

void EditRelationshipLabelCommand::redo() {
    if (m_skipInitialRedo) {
        m_skipInitialRedo = false;
        return;
    }
    if (MindMapRelationshipItem::isLive(m_item)) m_item->setLabel(m_newLabel);
}

MoveRelationshipLabelCommand::MoveRelationshipLabelCommand(MindMapRelationshipItem* item,
                                                            qreal oldT, qreal newT)
    : m_item(item), m_oldT(oldT), m_newT(newT) {
    setText(QStringLiteral("移动连线标签"));
}

void MoveRelationshipLabelCommand::undo() {
    if (MindMapRelationshipItem::isLive(m_item)) m_item->setLabelT(m_oldT);
}

void MoveRelationshipLabelCommand::redo() {
    if (m_skipInitialRedo) {
        m_skipInitialRedo = false;
        return;
    }
    if (MindMapRelationshipItem::isLive(m_item)) m_item->setLabelT(m_newT);
}

ChangeRelationshipArrowsCommand::ChangeRelationshipArrowsCommand(
        MindMapRelationshipItem* item, bool oldFrom, bool oldTo, bool newFrom, bool newTo)
    : m_item(item), m_oldFrom(oldFrom), m_oldTo(oldTo), m_newFrom(newFrom), m_newTo(newTo) {
    setText(QStringLiteral("修改连线箭头"));
}

void ChangeRelationshipArrowsCommand::undo() {
    if (MindMapRelationshipItem::isLive(m_item)) {
        m_item->setArrowAtFrom(m_oldFrom);
        m_item->setArrowAtTo(m_oldTo);
    }
}

void ChangeRelationshipArrowsCommand::redo() {
    if (m_skipInitialRedo) {
        m_skipInitialRedo = false;
        return;
    }
    if (MindMapRelationshipItem::isLive(m_item)) {
        m_item->setArrowAtFrom(m_newFrom);
        m_item->setArrowAtTo(m_newTo);
    }
}

MoveRelationshipBendCommand::MoveRelationshipBendCommand(
        MindMapRelationshipItem* item, int bendIndex, bool wasAuto, bool wasDefaultArc,
        const QPointF& oldPos, const QPointF& newPos)
    : m_item(item), m_bendIndex(bendIndex), m_wasAuto(wasAuto),
      m_wasDefaultArc(wasDefaultArc), m_oldPos(oldPos), m_newPos(newPos) {
    setText(QStringLiteral("调整连线弯度"));
}

void MoveRelationshipBendCommand::undo() {
    if (!MindMapRelationshipItem::isLive(m_item)) return;
    if (m_wasAuto) {
        // 拖前是自动模式：整条回自动（另一手柄的中间状态一并丢弃）。
        m_item->setBendsAutomatic();
    } else if (m_wasDefaultArc) {
        // 拖前是默认弧：回默认弧（两柄按当前几何重导出——弧形
        // 本来就随节点移动自适应，这是「回到弧形」的本意）。
        m_item->resetBends();
    } else {
        m_item->setBendManual(m_bendIndex, m_oldPos);
    }
}

void MoveRelationshipBendCommand::redo() {
    if (m_skipInitialRedo) {
        m_skipInitialRedo = false;
        return;
    }
    if (MindMapRelationshipItem::isLive(m_item)) m_item->setBendManual(m_bendIndex, m_newPos);
}

ResetRelationshipBendsCommand::ResetRelationshipBendsCommand(
        MindMapRelationshipItem* item, bool wasAuto, const QPointF& oldH1, const QPointF& oldH2)
    : m_item(item), m_wasAuto(wasAuto), m_oldH1(oldH1), m_oldH2(oldH2) {
    setText(QStringLiteral("重置连线弯度"));
}

void ResetRelationshipBendsCommand::undo() {
    if (!MindMapRelationshipItem::isLive(m_item)) return;
    if (m_wasAuto) {
        // 重置前是自动模式：undo 回自动（一期浅 S）。
        m_item->setBendsAutomatic();
        return;
    }
    m_item->setBendManual(0, m_oldH1);
    m_item->setBendManual(1, m_oldH2);
}

void ResetRelationshipBendsCommand::redo() {
    if (m_skipInitialRedo) {
        m_skipInitialRedo = false;
        return;
    }
    if (MindMapRelationshipItem::isLive(m_item)) m_item->resetBends();
}

namespace {
// 应用一端的 (节点, 自动/固定, 角度) 状态（命令 undo/redo 共用）。
void applyEndpointState(MindMapRelationshipItem* item, bool fromEnd,
                        MindMapNode* node, bool pinned, qreal angle) {
    if (!MindMapRelationshipItem::isLive(item) || !MindMapNode::isLive(node)) return;
    if (fromEnd) {
        item->setFromNode(node);
        item->setFromPinned(pinned, angle);
    } else {
        item->setToNode(node);
        item->setToPinned(pinned, angle);
    }
}
} // namespace

SetRelationshipEndpointCommand::SetRelationshipEndpointCommand(
        MindMapRelationshipItem* item, bool fromEnd,
        MindMapNode* oldNode, bool oldPinned, qreal oldAngle,
        MindMapNode* newNode, bool newPinned, qreal newAngle)
    : m_item(item), m_fromEnd(fromEnd),
      m_oldNode(oldNode), m_oldPinned(oldPinned), m_oldAngle(oldAngle),
      m_newNode(newNode), m_newPinned(newPinned), m_newAngle(newAngle) {
    setText(QStringLiteral("移动连线端点"));
}

void SetRelationshipEndpointCommand::undo() {
    applyEndpointState(m_item, m_fromEnd, m_oldNode, m_oldPinned, m_oldAngle);
}

void SetRelationshipEndpointCommand::redo() {
    if (m_skipInitialRedo) {
        m_skipInitialRedo = false;
        return;
    }
    applyEndpointState(m_item, m_fromEnd, m_newNode, m_newPinned, m_newAngle);
}

ResetRelationshipEndpointsCommand::ResetRelationshipEndpointsCommand(
        MindMapRelationshipItem* item,
        bool oldFromPinned, qreal oldFromAngle,
        bool oldToPinned, qreal oldToAngle)
    : m_item(item), m_oldFromPinned(oldFromPinned), m_oldFromAngle(oldFromAngle),
      m_oldToPinned(oldToPinned), m_oldToAngle(oldToAngle) {
    setText(QStringLiteral("重置连线端点位置"));
}

void ResetRelationshipEndpointsCommand::undo() {
    if (!MindMapRelationshipItem::isLive(m_item)) return;
    m_item->setFromPinned(m_oldFromPinned, m_oldFromAngle);
    m_item->setToPinned(m_oldToPinned, m_oldToAngle);
}

void ResetRelationshipEndpointsCommand::redo() {
    if (m_skipInitialRedo) {
        m_skipInitialRedo = false;
        return;
    }
    if (MindMapRelationshipItem::isLive(m_item)) m_item->resetEndpointPins();
}

// ===== 关系连线自动清理 =====

// 端点落在 subtreeRoot 自身或其子孙内的连线：从根列表摘除并移出场景。
// 必须在删节点【前】调用（此时 subtreeRoot 还挂在树上，能沿父链找到根）。
QVector<MindMapRelationshipItem*> pruneRelationshipsTouchingSubtree(MindMapNode* subtreeRoot) {
    QVector<MindMapRelationshipItem*> pruned;
    if (!subtreeRoot) return pruned;
    MindMapNode* root = subtreeRoot->getRoot();
    if (!root || root == subtreeRoot) return pruned;
    pruned = root->takeRelationshipsTouchingSubtree(subtreeRoot);
    for (auto* rel : pruned) {
        if (!rel) continue;
        // 连线仍是存活对象（由命令暂存，undo 时挂回），但它已离开场景。
        // 视图此时若还持有它（选中/标签拖动/弯度拖动/端点拖动），必须立刻失联，
        // 否则这期间的鼠标事件会操作一条不在场景里的图元。
        MindMapView::notifyRelationshipItemGoingAway(rel);
        if (rel->scene()) rel->scene()->removeItem(rel);
    }
    return pruned;
}

// 撤销删节点之后调用：端点已挂回树上，连线挂回根列表与场景。
void restoreRelationshipPrunes(QVector<MindMapRelationshipItem*>& prunes) {
    for (auto* rel : prunes) {
        if (!MindMapRelationshipItem::isLive(rel)) continue;
        MindMapNode* anchor = rel->fromNode() ? rel->fromNode() : rel->toNode();
        if (!anchor || !MindMapNode::isLive(anchor)) continue;
        MindMapNode* root = anchor->getRoot();
        if (!root) continue;
        root->addRelationship(rel);
    }
}

// 命令析构时调用：仍处于摘除状态（不在任何场景里）的连线释放；
// 已被 undo 挂回文档的跳过（此时归根节点所有）。
void discardRelationshipPrunes(QVector<MindMapRelationshipItem*>& prunes) {
    for (auto* rel : prunes) {
        if (!MindMapRelationshipItem::isLive(rel)) continue;
        if (rel->scene()) continue;
        delete rel;
    }
    prunes.clear();
}
