#pragma once

#include <QUndoStack>
#include <QGraphicsScene>
#include <QJsonObject>
#include <QPointF>
#include <QVector>

class MindMapNode;
class MindMapBlock;
class TextBlock;
class MindMapRelationshipItem;

// 区间被删空后概要必须消失，但撤销时还要能原样回来。
// 结构性命令在 redo 里删节点之前先按 parent 归组收集，再统一执行清理。
struct SummaryPrune {
    MindMapNode* summary = nullptr;
    MindMapNode* parent = nullptr;
    int index = -1;
    int firstIndex = -1;
    int lastIndex = -1;
};

// 结构性重排：整棵树回到规范原点 (0, 0) 重新布局。
// layoutTree() 的 y 参数是「子树顶部」而不是节点自身的 y，所以规范起点只能是
// (0, 0)；传入 root->pos().y() 会让根节点每次重排都向下累积偏移，而别处的重排
// 又把偏移抹平，画面就在两套绝对坐标之间跳。
// 若场景连着 MindMapView，则同时把内容钉回屏幕原位（滚动补偿），
// 这样收尾编辑、撤销/重做、宽度拖拽都不会让视野跳动。
void relayout(MindMapNode* root);

// 编辑节点文本（保存所有文本块的完整状态）
class EditTextCommand : public QUndoCommand {
public:
    EditTextCommand(MindMapNode* node, const QStringList& oldBlocks, const QStringList& newBlocks,
                    bool ensureVisible = true);
    void undo() override;
    void redo() override;
private:
    MindMapNode* m_node;
    QStringList m_oldBlocks;
    QStringList m_newBlocks;
    // The edited node already contains m_newBlocks when this command is pushed.
    // QUndoStack::push() invokes redo() synchronously, so skip only that first call.
    bool m_skipInitialRedo = true;
    bool m_ensureVisible = true;
};

// 添加兄弟节点（Enter）
class AddSiblingCommand : public QUndoCommand {
public:
    AddSiblingCommand(MindMapNode* refNode, QGraphicsScene* scene);
    ~AddSiblingCommand();
    void undo() override;
    void redo() override;
private:
    MindMapNode* m_parent;
    MindMapNode* m_newNode;
    int m_index;
    QGraphicsScene* m_scene;
    MindMapNode* m_prevSelected;
    bool m_ownsNode;
};

// 添加子节点（Tab）
class AddChildCommand : public QUndoCommand {
public:
    AddChildCommand(MindMapNode* parent, QGraphicsScene* scene);
    ~AddChildCommand();
    void undo() override;
    void redo() override;
private:
    MindMapNode* m_parent;
    MindMapNode* m_newNode;
    QGraphicsScene* m_scene;
    MindMapNode* m_prevSelected;
    bool m_ownsNode;
};

// 删除节点（Delete/Backspace）
class RemoveNodeCommand : public QUndoCommand {
public:
    RemoveNodeCommand(MindMapNode* node, QGraphicsScene* scene);
    ~RemoveNodeCommand();
    void undo() override;
    void redo() override;
private:
    MindMapNode* m_node;
    MindMapNode* m_parent;
    int m_index;
    QGraphicsScene* m_scene;
    MindMapNode* m_newSelected;
    // 删掉的节点可能是某条概要的首/末端点，区间因此变空时概要要一起消失。
    QVector<SummaryPrune> m_prunes;
    // 端点落在被删子树内的关系连线，redo 里删节点前摘除，undo 挂回。
    QVector<MindMapRelationshipItem*> m_relPrunes;
    // 被删的本身就是概要节点时，要走 m_summaries 而不是 m_children。
    bool m_isSummaryNode = false;
    int m_summaryFirstIndex = -1;
    int m_summaryLastIndex = -1;
};

// 拖拽移动节点
class DragMoveCommand : public QUndoCommand {
public:
    DragMoveCommand(MindMapNode* node, MindMapNode* oldParent, int oldIndex,
                    MindMapNode* newParent, int newIndex, QGraphicsScene* scene);
    ~DragMoveCommand();
    void undo() override;
    void redo() override;
private:
    MindMapNode* m_node;
    MindMapNode* m_oldParent;
    int m_oldIndex;
    MindMapNode* m_newParent;
    int m_newIndex;
    QGraphicsScene* m_scene;
    // 迁出后旧父节点的概要素可能区间变空，需要跟着一起消失，撤销时再挂回去。
    QVector<SummaryPrune> m_prunes;
};

class MultiReparentCommand : public QUndoCommand {
public:
    MultiReparentCommand(const QVector<MindMapNode*>& nodes,
                         MindMapNode* newParent, int newIndex, QGraphicsScene* scene);
    ~MultiReparentCommand();
    void undo() override;
    void redo() override;

private:
    void detachFromCurrentParents();
    void restoreOldParents();

    QVector<MindMapNode*> m_nodes;
    QVector<MindMapNode*> m_oldParents;
    QVector<int> m_oldIndices;
    MindMapNode* m_newParent = nullptr;
    int m_newIndex = -1;
    QGraphicsScene* m_scene = nullptr;
    // 多个节点被迁走时，每个旧父节点的概要素都可能区间变空。
    QVector<SummaryPrune> m_prunes;
};

// 展开/折叠节点
class MultiMoveCommand : public QUndoCommand {
public:
    MultiMoveCommand(const QVector<MindMapNode*>& nodes,
                     const QVector<QPointF>& oldPositions,
                     const QVector<QPointF>& newPositions,
                     QGraphicsScene* scene);
    void undo() override;
    void redo() override;

private:
    void applyPositions(const QVector<QPointF>& positions);

    QVector<MindMapNode*> m_nodes;
    QVector<QPointF> m_oldPositions;
    QVector<QPointF> m_newPositions;
    QGraphicsScene* m_scene;
};

class ToggleExpandCommand : public QUndoCommand {
public:
    ToggleExpandCommand(MindMapNode* node, bool expanded);
    void undo() override;
    void redo() override;
private:
    MindMapNode* m_node;
    bool m_oldExpanded;
    bool m_newExpanded;
};

// 粘贴子树（Ctrl+V）
class PasteSubtreeCommand : public QUndoCommand {
public:
    PasteSubtreeCommand(MindMapNode* targetParent, MindMapNode* clonedRoot, QGraphicsScene* scene);
    ~PasteSubtreeCommand();
    void undo() override;
    void redo() override;
private:
    MindMapNode* m_targetParent;
    MindMapNode* m_clonedRoot;
    QGraphicsScene* m_scene;
    bool m_ownsNode;
};

// ===== Block 系统命令 =====

// 插入 Block（图片/公式）
class InsertBlockCommand : public QUndoCommand {
public:
    InsertBlockCommand(MindMapNode* node, MindMapBlock* block, int index, QGraphicsScene* scene);
    ~InsertBlockCommand();
    void undo() override;
    void redo() override;
private:
    MindMapNode* m_node;
    MindMapBlock* m_block;
    int m_index;
    QGraphicsScene* m_scene;
    bool m_ownsBlock;
};

// 删除 Block
class RemoveBlockCommand : public QUndoCommand {
public:
    RemoveBlockCommand(MindMapNode* node, int index, QGraphicsScene* scene);
    ~RemoveBlockCommand();
    void undo() override;
    void redo() override;
private:
    MindMapNode* m_node;
    MindMapBlock* m_block;
    int m_index;
    QGraphicsScene* m_scene;
    bool m_ownsBlock;
};

// 移动 Block（重排序）
class MoveBlockCommand : public QUndoCommand {
public:
    MoveBlockCommand(MindMapNode* node, int oldIndex, int newIndex, QGraphicsScene* scene);
    void undo() override;
    void redo() override;
private:
    MindMapNode* m_node;
    int m_oldIndex;
    int m_newIndex;
    QGraphicsScene* m_scene;
};

class MoveMediaBlockCommand : public QUndoCommand {
public:
    MoveMediaBlockCommand(MindMapNode* node, MindMapBlock* mediaBlock,
                          const QVector<MindMapBlock*>& beforeBlocks,
                          const QVector<MindMapBlock*>& afterBlocks,
                          const QVector<MindMapBlock*>& transientBlocks,
                          QGraphicsScene* scene);
    ~MoveMediaBlockCommand();
    void undo() override;
    void redo() override;

private:
    MindMapNode* m_node;
    MindMapBlock* m_mediaBlock;
    QVector<MindMapBlock*> m_beforeBlocks;
    QVector<MindMapBlock*> m_afterBlocks;
    QGraphicsScene* m_scene;
    bool m_skipInitialRedo = true;
    QVector<MindMapBlock*> m_allBlocks;
    void apply(const QVector<MindMapBlock*>& blocks);
};

// 拆分文本块（Shift+Enter）
class SplitTextBlockCommand : public QUndoCommand {
public:
    SplitTextBlockCommand(MindMapNode* node, TextBlock* block, int blockIndex,
                          int cursorPosition, QGraphicsScene* scene);
    ~SplitTextBlockCommand();
    void undo() override;
    void redo() override;
private:
    MindMapNode* m_node;
    TextBlock* m_originalBlock;
    TextBlock* m_newBlock;
    int m_blockIndex;
    int m_cursorPosition;
    QString m_originalHtml;
    QString m_beforeHtml;
    QString m_afterHtml;
    QGraphicsScene* m_scene;
    bool m_ownsNewBlock;
};

// 合并文本块（Backspace/Delete）
class MergeTextBlockCommand : public QUndoCommand {
public:
    enum Direction { WithPrevious, WithNext };
    MergeTextBlockCommand(MindMapNode* node, int blockIndex, Direction dir, QGraphicsScene* scene);
    ~MergeTextBlockCommand();
    void undo() override;
    void redo() override;
private:
    MindMapNode* m_node;
    int m_blockIndex;
    Direction m_direction;
    QString m_firstHtml;
    QString m_secondHtml;
    int m_cursorPosition = 0;
    QGraphicsScene* m_scene;
    TextBlock* m_newBlock = nullptr;
    bool m_ownsNewBlock = false;
};

// 缩放图片块
class ResizeImageCommand : public QUndoCommand {
public:
    ResizeImageCommand(MindMapNode* node, int blockIndex, const QSizeF& oldSize, const QSizeF& newSize, QGraphicsScene* scene);
    void undo() override;
    void redo() override;
private:
    MindMapNode* m_node;
    int m_blockIndex;
    QSizeF m_oldSize;
    QSizeF m_newSize;
    QGraphicsScene* m_scene;
};

// 编辑公式块
class EditFormulaCommand : public QUndoCommand {
public:
    EditFormulaCommand(MindMapNode* node, int blockIndex, const QString& oldLatex, const QString& newLatex,
                        const QPixmap& oldPixmap, const QPixmap& newPixmap, QGraphicsScene* scene);
    void undo() override;
    void redo() override;
private:
    MindMapNode* m_node;
    int m_blockIndex;
    QString m_oldLatex;
    QString m_newLatex;
    QPixmap m_oldPixmap;
    QPixmap m_newPixmap;
    QGraphicsScene* m_scene;
};

// 【新增】文字格式命令（加粗/斜体/颜色）
class FormatTextCommand : public QUndoCommand {
public:
    FormatTextCommand(MindMapNode* node, int blockIndex,
                      const QString& oldHtml, const QString& newHtml,
                      int cursorPos, QGraphicsScene* scene);
    void undo() override;
    void redo() override;
private:
    MindMapNode* m_node;
    int m_blockIndex;
    QString m_oldHtml;
    QString m_newHtml;
    int m_cursorPos;
    QGraphicsScene* m_scene;
};

// 【新增】调整节点宽度命令
class ResizeNodeCommand : public QUndoCommand {
public:
    ResizeNodeCommand(MindMapNode* node, qreal oldWidth, qreal newWidth, QGraphicsScene* scene);
    void undo() override;
    void redo() override;
private:
    MindMapNode* m_node;
    qreal m_oldWidth;
    qreal m_newWidth;
    QGraphicsScene* m_scene;
};

// ===== 概要节点命令 =====

// 从一批被选中的兄弟节点创建一条概要。
// 构造时就地建好概要节点并挂到父节点上（QUndoStack::push 会立刻再调一次 redo，
// 所以和别的命令一样用 m_skipInitialRedo 跳过首次）。
class AddSummaryCommand : public QUndoCommand {
public:
    AddSummaryCommand(MindMapNode* parent, int firstIndex, int lastIndex, QGraphicsScene* scene);
    ~AddSummaryCommand();
    void undo() override;
    void redo() override;

    MindMapNode* summaryNode() const { return m_summary; }

private:
    MindMapNode* m_parent = nullptr;
    MindMapNode* m_summary = nullptr;
    int m_firstIndex = -1;
    int m_lastIndex = -1;
    QGraphicsScene* m_scene = nullptr;
    // 创建概要前被选中的节点（可能多个：概要本来就是多选创建出来的）。
    // undo 时原样恢复，redo 时全部让位给概要节点。
    QVector<MindMapNode*> m_prevSelectedNodes;
    bool m_ownsNode = false;
    bool m_skipInitialRedo = false;
    // undo 摘下概要节点前，先把端点为该概要的关系连线摘除，redo 挂回。
    QVector<MindMapRelationshipItem*> m_relPrunes;
};

// 拖动作用框上下边界改变概要覆盖范围。
// 拖动过程中先用 applyRange() 实时预览，松手才 push 到撤销栈。
class ChangeSummaryRangeCommand : public QUndoCommand {
public:
    ChangeSummaryRangeCommand(MindMapNode* summary, int oldFirst, int oldLast,
                              int newFirst, int newLast);
    void undo() override;
    void redo() override;

    int oldFirst() const { return m_oldFirst; }
    int oldLast() const { return m_oldLast; }
    int newFirst() const { return m_newFirst; }
    int newLast() const { return m_newLast; }

private:
    MindMapNode* m_summary = nullptr;
    int m_oldFirst = -1;
    int m_oldLast = -1;
    int m_newFirst = -1;
    int m_newLast = -1;
};

// 删除一条概要（Delete 键作用在概要节点上，或区间被删空时的自动清理）。
class RemoveSummaryCommand : public QUndoCommand {
public:
    RemoveSummaryCommand(MindMapNode* summary, QGraphicsScene* scene);
    ~RemoveSummaryCommand();
    void undo() override;
    void redo() override;

private:
    MindMapNode* m_summary = nullptr;
    MindMapNode* m_parent = nullptr;
    int m_index = -1;
    int m_firstIndex = -1;
    int m_lastIndex = -1;
    QGraphicsScene* m_scene = nullptr;
    MindMapNode* m_prevSelected = nullptr;
    bool m_ownsNode = false;
    // redo 删概要前摘除端点为该概要的关系连线，undo 挂回。
    QVector<MindMapRelationshipItem*> m_relPrunes;
};

// ===== 概要自动清理 =====

// 收集下面这批节点（含它们所在父节点上的所有概要）里，区间已被删空的概要。
void collectPrunableSummaries(const QVector<MindMapNode*>& nodes, QVector<SummaryPrune>& out);
// 执行清理：摘除区间已空的概要（节点由调用方持有并负责释放）。
void applySummaryPrunes(QVector<SummaryPrune>& prunes);
// 撤销清理：把概要按原顺序挂回去。
void restoreSummaryPrunes(QVector<SummaryPrune>& prunes);
// 命令被销毁时调用：已经摘下来、不属于任何父节点和场景的概要连同子树一起释放。
void discardSummaryPrunes(QVector<SummaryPrune>& prunes);

// ===== 关系连线命令 =====

// 创建一条关系连线。构造时就地建好图元并挂到根节点上（QUndoStack::push
// 会立刻再调一次 redo，所以和别的命令一样用 m_skipInitialRedo 跳过首次）。
class AddRelationshipCommand : public QUndoCommand {
public:
    AddRelationshipCommand(MindMapNode* from, MindMapNode* to,
                            bool arrowAtFrom, bool arrowAtTo, QGraphicsScene* scene);
    ~AddRelationshipCommand();
    void undo() override;
    void redo() override;

    MindMapRelationshipItem* relationship() const { return m_item; }

private:
    MindMapRelationshipItem* m_item = nullptr;
    QGraphicsScene* m_scene = nullptr;
    bool m_ownsItem = false;
    bool m_skipInitialRedo = true;
};

// 删除一条关系连线（Delete 键作用在选中的连线上）。
class RemoveRelationshipCommand : public QUndoCommand {
public:
    RemoveRelationshipCommand(MindMapRelationshipItem* item, QGraphicsScene* scene);
    ~RemoveRelationshipCommand();
    void undo() override;
    void redo() override;

private:
    MindMapRelationshipItem* m_item = nullptr;
    QGraphicsScene* m_scene = nullptr;
    bool m_ownsItem = false;
};

// 编辑连线标签文字（双击添加/编辑提交；清空文字提交 = 删除标签）。
// 图元状态在 push 前已由调用方写好，故跳过首次 redo。
class EditRelationshipLabelCommand : public QUndoCommand {
public:
    EditRelationshipLabelCommand(MindMapRelationshipItem* item,
                                 const QString& oldLabel, const QString& newLabel);
    void undo() override;
    void redo() override;

private:
    MindMapRelationshipItem* m_item = nullptr;
    QString m_oldLabel;
    QString m_newLabel;
    bool m_skipInitialRedo = true;
};

// 拖动连线标签（沿曲线滑动，t 夹在 [0.2, 0.8]）。
// 松手前视图已实时预览到位，故跳过首次 redo。
class MoveRelationshipLabelCommand : public QUndoCommand {
public:
    MoveRelationshipLabelCommand(MindMapRelationshipItem* item, qreal oldT, qreal newT);
    void undo() override;
    void redo() override;

private:
    MindMapRelationshipItem* m_item = nullptr;
    qreal m_oldT = 0.5;
    qreal m_newT = 0.5;
    bool m_skipInitialRedo = true;
};

// 改箭头方向（右键菜单：无箭头/起点→终点/终点→起点/双向）。
// 视图先读旧值、应用新值再 push，故跳过首次 redo。
class ChangeRelationshipArrowsCommand : public QUndoCommand {
public:
    ChangeRelationshipArrowsCommand(MindMapRelationshipItem* item,
                                    bool oldFrom, bool oldTo,
                                    bool newFrom, bool newTo);
    void undo() override;
    void redo() override;

private:
    MindMapRelationshipItem* m_item = nullptr;
    bool m_oldFrom = false;
    bool m_oldTo = true;
    bool m_newFrom = false;
    bool m_newTo = true;
    bool m_skipInitialRedo = true;
};

// 拖动弯度手柄（任意状态拖动即转定制）。undo 回到拖前状态：
// 拖前是自动模式则整条回自动，拖前是默认弧则回默认弧（按当前
// 几何重导出，弧自适应本意），否则只回退该手柄位置。
class MoveRelationshipBendCommand : public QUndoCommand {
public:
    MoveRelationshipBendCommand(MindMapRelationshipItem* item, int bendIndex,
                                bool wasAuto, bool wasDefaultArc,
                                const QPointF& oldPos, const QPointF& newPos);
    void undo() override;
    void redo() override;

private:
    MindMapRelationshipItem* m_item = nullptr;
    int m_bendIndex = 0;
    bool m_wasAuto = true;
    bool m_wasDefaultArc = false;
    QPointF m_oldPos;
    QPointF m_newPos;
    bool m_skipInitialRedo = true;
};

// 重置弯度（右键菜单「重置弯度」）：定制/自动回到默认弧。
// undo 恢复拖前状态：拖前是自动则整条回自动，否则恢复两个手柄位置。
class ResetRelationshipBendsCommand : public QUndoCommand {
public:
    ResetRelationshipBendsCommand(MindMapRelationshipItem* item, bool wasAuto,
                                  const QPointF& oldH1, const QPointF& oldH2);
    void undo() override;
    void redo() override;

private:
    MindMapRelationshipItem* m_item = nullptr;
    bool m_wasAuto = true;
    QPointF m_oldH1;
    QPointF m_oldH2;
    bool m_skipInitialRedo = true;
};

// 端点变化（改挂 + 钉位置共用）：记录 (节点, 自动/固定, 角度) 的前后
// 状态。视图拖动中已实时应用最终状态，push 只入栈（跳过首次 redo）。
class SetRelationshipEndpointCommand : public QUndoCommand {
public:
    // fromEnd=true 改 from 端点，false 改 to 端点。
    SetRelationshipEndpointCommand(MindMapRelationshipItem* item, bool fromEnd,
                                   MindMapNode* oldNode, bool oldPinned, qreal oldAngle,
                                   MindMapNode* newNode, bool newPinned, qreal newAngle);
    void undo() override;
    void redo() override;

private:
    MindMapRelationshipItem* m_item = nullptr;
    bool m_fromEnd = true;
    MindMapNode* m_oldNode = nullptr;
    bool m_oldPinned = false;
    qreal m_oldAngle = 0.0;
    MindMapNode* m_newNode = nullptr;
    bool m_newPinned = false;
    qreal m_newAngle = 0.0;
    bool m_skipInitialRedo = true;
};

// 两端一起回自动（右键菜单「重置端点位置」）。undo 恢复两端的
// 固定状态与角度。视图先应用重置再 push，故跳过首次 redo。
class ResetRelationshipEndpointsCommand : public QUndoCommand {
public:
    ResetRelationshipEndpointsCommand(MindMapRelationshipItem* item,
                                      bool oldFromPinned, qreal oldFromAngle,
                                      bool oldToPinned, qreal oldToAngle);
    void undo() override;
    void redo() override;

private:
    MindMapRelationshipItem* m_item = nullptr;
    bool m_oldFromPinned = false;
    qreal m_oldFromAngle = 0.0;
    bool m_oldToPinned = false;
    qreal m_oldToAngle = 0.0;
    bool m_skipInitialRedo = true;
};

// ===== 关系连线自动清理 =====

// 端点落在 subtreeRoot 自身或其子孙内的连线，在删节点【前】从根列表
// 摘除并移出场景（图元由命令持有，端点节点仍存活）。与 SummaryPrune
// 同一模式：redo 里删节点之前调用，undo 里节点挂回之后恢复。
QVector<MindMapRelationshipItem*> pruneRelationshipsTouchingSubtree(MindMapNode* subtreeRoot);
// 撤销清理：把连线挂回根列表与场景（端点节点须已挂回树上）。
void restoreRelationshipPrunes(QVector<MindMapRelationshipItem*>& prunes);
// 命令被销毁时调用：仍处于摘除状态（不在任何场景里）的连线图元释放；
// 已被 undo 挂回的跳过，不释放。
void discardRelationshipPrunes(QVector<MindMapRelationshipItem*>& prunes);

// 【新增】整份文档替换（供插件批量改写文档用）。
//
// 只保存两份 JSON 快照，不持有节点对象。原因是「持有两棵树」的写法会出人命：
// 撤销栈里排在它前面的命令（EditTextCommand 等）还引用着旧树的节点，
// 一旦本命令析构把旧树删了，那些命令再撤销就是访问已释放内存。
// 保存 JSON 就没有归属权纠缠，代价是撤销/重做时各反序列化一次。
//
// 使用前提（由调用方保证）：push 之前已经 m_undoStack->clear()，
// 这样栈里没有别的命令引用即将被替换掉的节点。
class ReplaceDocumentCommand : public QUndoCommand {
public:
    ReplaceDocumentCommand(const QJsonObject& oldDoc, const QJsonObject& newDoc,
                           QGraphicsScene* scene, const QString& text = QStringLiteral("替换文档"));
    void undo() override;
    void redo() override;

private:
    // 清空场景并把 doc 描述的那棵树装进去。
    void install(const QJsonObject& doc);

    QJsonObject m_oldDoc;
    QJsonObject m_newDoc;
    QGraphicsScene* m_scene = nullptr;
};

