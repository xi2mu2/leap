#pragma once

#include "MindMapBlock.h"
#include "MindMapStyle.h"
#include "MindMapNodeSizeCache.h"
#include <QJsonObject>
#include <QGraphicsRectItem>
#include <QGraphicsLineItem>
#include <QVector>
#include <QKeyEvent>
#include <QFocusEvent>

class QGraphicsScene;
class QUndoStack;
class MindMapView;
class MindMapHoverTracker;
class MindMapSummaryItem;
class MindMapRelationshipItem;

// 节点角色：普通主题节点 / 概要节点。
// 概要节点不进入父节点的 m_children，而是放在父节点的 m_summaries 里，
// 这样布局、导出、导航、计数都不需要为它加特判。
enum class NodeRole {
    Topic,
    Summary
};

// ============================================================
// MindMapNode - 思维导图节点（Block 系统版本）
// ============================================================

class MindMapNode : public QGraphicsRectItem {
public:
    MindMapNode(const QString& text, MindMapNode* parent = nullptr);
    ~MindMapNode();

    QRectF boundingRect() const override;

    void addChild(MindMapNode* child);
    void insertChild(int index, MindMapNode* child);
    void removeChild(MindMapNode* child);

    MindMapNode* parentNode() const { return m_parent; }
    QVector<MindMapNode*> childNodes() const { return m_children; }

    // ===== 概要节点 =====
    bool isSummary() const { return m_role == NodeRole::Summary; }
    NodeRole role() const { return m_role; }
    void setRole(NodeRole role) { m_role = role; }

    // 挂在父节点上的概要节点（不进 childNodes）。
    const QVector<MindMapNode*>& summaryNodes() const { return m_summaries; }
    void addSummary(MindMapNode* summary, int firstIndex, int lastIndex);
    void removeSummary(MindMapNode* summary);

    // 概要覆盖区间的两端（普通兄弟节点）。索引兜底见 MindMapNode.cpp。
    void setCoverRange(MindMapNode* first, MindMapNode* last,
                       int firstIndex, int lastIndex);
    bool hasCoverRange() const;
    MindMapNode* coverFirst() const;
    MindMapNode* coverLast() const;
    int coverFirstIndex() const;
    int coverLastIndex() const;

    MindMapSummaryItem* summaryItem() const { return m_summaryItem; }
    void setSummaryItem(MindMapSummaryItem* item) { m_summaryItem = item; }

    // 区间是否已经空了（覆盖的兄弟全被删掉），命令层据此清理这条概要。
    bool summaryRangeEmpty() const;
    // 覆盖的首/末节点本身被移动或删除时，用它们原来的下标把区间收紧。
    void adoptCoverIndicesFromEndpoints();

    // 概要区间按兄弟下标记录，端点指针只是缓存。兄弟增删会让缓存失效，
    // 这里按当前下标把端点指针重新对齐；下标越界时置空，避免留下悬空指针。
    void refreshCoverEndpoints();

    // 重新计算这条概要的作用框、括号与自身位置。由 MindMapView 统一驱动，
    // 返回值表示几何是否真的发生了变化。rightExtent < 0 时自行扫描区间子树。
    bool updateSummaryGeometry(qreal rightExtent = -1);
    // 整棵树（含概要节点自己的子树）的概要几何重算，布局末尾调用一次。
    void updateAllSummaryGeometry();
    // 把这条概要的括号/作用框从场景里移除（概要节点析构前调用）。
    void detachSummaryItem();

    // ===== Block 管理 =====
    void addBlock(MindMapBlock* block, int index = -1); // index=-1 表示末尾
    void removeBlock(MindMapBlock* block);
    void removeBlockAt(int index);
    MindMapBlock* takeBlockAt(int index);  // 【新增】只移除不删除，返回block指针
    void clearBlocks();
    void moveBlock(int fromIndex, int toIndex);
    void moveBlock(MindMapBlock* block, int newIndex);
    QVector<MindMapBlock*> blocks() const { return m_blocks; }
    int blockIndex(MindMapBlock* block) const;

    // 当前选中的块（图片或公式）
    MindMapBlock* selectedBlock() const { return m_selectedBlock; }
    void setSelectedBlock(MindMapBlock* block);
    void clearBlockSelection();
    void clearBlockSelectionAndUpdate();

    // 获取当前编辑的文本块
    TextBlock* editingTextBlock() const { return m_editingTextBlock; }
    void setEditingTextBlock(TextBlock* block) { m_editingTextBlock = block; }

    // 在指定块之后插入新块
    void insertBlockAfter(MindMapBlock* refBlock, MindMapBlock* newBlock);
    // 在指定块之前插入新块
    void insertBlockBefore(MindMapBlock* refBlock, MindMapBlock* newBlock);

    // 在光标处拆分文本块（Shift+Enter）
    void splitTextBlockAtCursor(TextBlock* block);

    // 合并文本块
    bool mergeTextBlockWithPrevious(TextBlock* block);
    bool mergeTextBlockWithNext(TextBlock* block);

    // 合并相邻的空文本块
    void mergeEmptyTextBlocks();

    // 获取所有文本内容（用于序列化/编辑备份）
    QString allText() const;
    QString allHtml() const;
    void setAllText(const QString& text);
    void setAllHtml(const QString& html);

    // 兼容旧接口
    QString nodeText() const;
    void setNodeText(const QString& text);
    QString nodeHtml() const;
    void setNodeHtml(const QString& html);
    // ===== 布局 =====
    void layoutTree(qreal x, qreal y);
    qreal calcRequiredHeight() const;
    void adjustLayout();
    void calcNodeSize();
    void invalidateNodeSize();
    void refreshNodeSizeIfNeeded();
    void updateBlockLayout();
    qreal horizontalTextMargin() const;
    qreal verticalTextMargin() const;

    // ===== 选中 / 编辑 =====
    void setNodeSelected(bool selected);
    bool isNodeSelected() const { return m_isSelected; }
    void startEdit();
    void startEditBlock(TextBlock* block);
    void finishEdit(bool ensureVisible = true);
    void focusPrevBlock();
    void focusNextBlock();
    void cancelEdit();
    bool isEditing() const { return m_isEditing; }
    bool isHovered() const { return m_isHovered; }

    // ===== 展开 / 折叠 =====
    void setExpanded(bool expanded);
    bool isExpanded() const { return m_expanded; }
    void setSubtreeVisible(bool visible);

    // ===== 导航 =====
    MindMapNode* getPrevSibling() const;
    MindMapNode* getNextSibling() const;
    MindMapNode* getFirstChild() const;
    MindMapNode* getRoot();

    // ===== 连线 =====
    void updateAllEdges();
    void clearEdges();
    void updateEdges();
    QPointF connectionPointRight() const;
    QPointF connectionPointLeft() const;

    // ===== 关系连线（XMind 式跨分支连线）=====
    // 连线图元统一挂在根节点上（连线可跨任意分支，根是公共祖先，
    // 与 m_levelStyles 挂根同一先例）。图元自身不接收输入，
    // 交互由 MindMapView 驱动。
    void addRelationship(MindMapRelationshipItem* item);
    void removeRelationship(MindMapRelationshipItem* item);
    const QVector<MindMapRelationshipItem*>& relationshipItems() const { return m_relationshipItems; }
    // 重算全部连线几何（锚点/曲线/标签位置）。仅根节点执行；
    // 挂在 updateAllEdges() 末尾，覆盖一切节点位置变化路径。
    void updateAllRelationshipsGeometry();
    // 端点落在 subtreeRoot 自身或其子孙内的连线：从列表摘除并移交
    // 所有权（调用方负责持有/恢复/析构）。命令在删除子树【前】调用。
    QVector<MindMapRelationshipItem*> takeRelationshipsTouchingSubtree(MindMapNode* subtreeRoot);
    // 同上，但直接删除（析构兜底/无撤销场景）。
    void removeRelationshipsTouchingSubtree(MindMapNode* subtreeRoot);

    // ===== 悬停与指示器 =====
    bool updateHoverState(const QPointF& nodePos);
    bool hitIndicator(const QPointF& nodePos) const;

    // ===== 键盘处理 =====
    void handleKeyPress(QKeyEvent* event);
    void handleEditTab(bool shiftPressed);

    // 供子 item 转发事件
    void handleChildPressEvent(QGraphicsSceneMouseEvent* event);
    void handleChildMoveEvent(QGraphicsSceneMouseEvent* event);
    void handleChildReleaseEvent(QGraphicsSceneMouseEvent* event);

    // ===== 焦点控制 =====
    void setBlockFocusOut(bool block) { m_blockFocusOut = block; }
    bool isBlockFocusOut() const { return m_blockFocusOut; }

    // ===== 撤销/恢复 =====
    static QUndoStack* s_undoStack;
    static void setUndoStack(QUndoStack* stack) { s_undoStack = stack; }

    // ===== 存活登记 =====
    // 视图、命令和悬停跟踪器都会跨事件保存节点裸指针（拖动中的节点、悬停目标、
    // 概要作用框的端点缓存等）。节点可能在撤销、删除或清场景时被销毁，而这些
    // 持有方往往只拿到一个指针，无法判断它是否还活着——直接解引用就是闪退。
    // 这里给所有 MindMapNode 做一张全局存活表，让持有方解引用前能先问一句。
    static bool isLive(const MindMapNode* node);

    // ===== 剪贴板 =====
    // 节点剪贴板统一走系统剪贴板的自定义 MIME 格式（见 MindMapView.cpp），
    // 这两个静态成员仅为兼容旧接口保留，不再参与宿主节点复制/粘贴。
    static QJsonObject s_clipboardData;
    static bool s_hasClipboard;

    // 【新增】自动调整所有文本块宽度与节点宽度一致
    void autoFitTextBlockWidths();

    // ===== 深拷贝 =====
    MindMapNode* cloneSubtree() const;

    // ===== 拖动重排序支持 =====
    int calculateBlockInsertIndex(qreal localY) const;
    void showDragIndicator(int index);
    void hideDragIndicator();

    // ===== 公式API（兼容旧接口）=====
    void insertFormula(const QString& latexCode);
    void editFormula(int index); // index 是 block 列表中的索引
    void removeFormula(int index);

    // ===== 图片API（兼容旧接口）=====
    void addImage(const QImage& image);
    void removeImage(MindMapImageItem* imageItem);

    // 获取图片块的序列化数据
    QVector<QPair<QString, QPair<QSizeF, QImage>>> extractImages() const;
    void injectImages(const QVector<QPair<QString, QPair<QSizeF, QImage>>>& images);

    // 获取公式块的序列化数据
    QVector<QString> extractFormulas() const;
    void injectFormulas(const QVector<QString>& formulas);

    // 查找当前正在编辑的节点
    static MindMapNode* findEditingNode(QGraphicsScene* scene);

    // 【新增】编辑时合并相邻文本块，退出编辑时按段落拆分
    TextBlock* mergeTextBlocksForEditing(TextBlock* originalBlock);
    void splitTextBlocksAfterEditing();
    QVector<MindMapBlock*> splitTextBlocksForMediaDrag();
    QVector<MindMapBlock*> takeMediaDragTransientBlocks();
    void restoreBlockSequence(const QVector<MindMapBlock*>& blocks);
    void mergeAdjacentTextBlocksForMediaDrag();
    // 【新增】辅助：将多个HTML合并为一个（处理段落边界）
    static QString mergeHtmlBlocks(const QVector<TextBlock*>& blocks);

    // 【新增】应用主题颜色
    void applyThemeColors();

    // 文档级三层样式由根节点持有；普通节点通过父节点关系读取。
    MindMapNode* styleRoot() const;
    int styleLevel() const;
    MindMapStyle styleForCurrentLevel() const;
    // 当前已经刷到节点上的颜色（含填充 / 边框 / 字色），用于校验「样式是否真的落到了节点上」。
    // styleForCurrentLevel() 是按父链实时算的，刷没刷对它都返回同一份，不能用来测回退。
    QColor appliedFillColor() const { return m_fillColor; }
    QColor appliedBorderColor() const { return m_borderColor; }
    QColor appliedTextColor() const { return m_textColor; }
    void applyStyle(const MindMapStyle& style, bool updateText = true,
                    bool respectExplicitTextFormats = false);
    void applyLevelStyles(const MindMapLevelStyles& styles);
    const MindMapLevelStyles& levelStyles() const;
    MindMapLevelStyles& levelStyles();
    void setLevelStyles(const MindMapLevelStyles& styles);
    // 该节点所属 1 级分支在根节点子列表中的序号，彩虹分支按它取色；根节点返回 -1。
    // 序号只看节点树里的顺序，与画布上的纵向排布无关。
    int styleBranchIndex() const;
    // 递归按当前父链重新套用样式。插入子树、拖拽换父之后必须调用，
    // 否则子树沿用旧父节点的分支色。
    void reapplyStylesToSubtree();
    // Local serialized content only; IDs, children, styles and fold state are live.
    void invalidateSerializationCache();
    bool hasSerializationCache() const { return m_hasSerializationCache; }
    QJsonObject serializationCache() const { return m_serializationCache; }
    void setSerializationCache(const QJsonObject& cache);
    MindMapNodeShape nodeShape() const { return m_shape; }

    // 【修复】主题颜色静态接口：深色模式下节点和连线颜色保持不变（使用浅色模式颜色）
    static void setDarkMode(bool dark);
    static bool isDarkMode();
    static QColor themeEdgeColor();
    static QColor themeNodeFill();
    static QColor themeNodeBorder();
    static QColor themeNodeText();
    static QColor themeHighlight();
    static QColor themeHover();

        // 【新增】节点宽度拖拽调整（类似XMind）
    enum class ResizeEdge { None, Left, Right };
    ResizeEdge hitTestResizeEdge(const QPointF& pos) const;
    void updateResizeCursor(ResizeEdge edge);
    void startNodeResize(ResizeEdge edge, const QPointF& pos);
    void doNodeResize(const QPointF& pos);
    void endNodeResize();
    bool isResizing() const { return m_isResizing; }

    // 【新增】设置节点内容宽度（所有文本块同步）
    void setNodeContentWidth(qreal width);
    void applyTextLineWidthPreferenceToSubtree();
    // 【新增】文本块宽度管理（直接调整文本块宽度，节点宽度由内容决定）
    qreal textBlockWidth() const;
    void setTextBlockWidth(qreal width);
    bool hasDraggedWidth() const { return m_textBlockWidth > 0; }
    // 【新增】获取/设置用户拖动过的节点宽度（-1 表示未拖动过）
    qreal nodeContentWidth() const;

    // 颜色（public 供拖拽代理使用）
 QColor m_fillColor = QColor(211, 234, 253);
    QColor m_borderColor = QColor(211, 234, 253);
    int m_borderWidth = 4;
    QColor m_textColor = QColor(5, 56, 96);
    QColor m_highlightColor = QColor(0, 120, 255);
    // 根节点专用样式（仅根节点使用）
    QColor m_rootFillColor = QColor(25, 55, 109);     // 深蓝色填充
    QColor m_rootBorderColor = QColor(25, 55, 109);     // 深蓝色边框
    QColor m_rootTextColor = QColor(255, 255, 255);     // 白色文字
    QColor m_hoverColor = QColor(180, 210, 240);
    MindMapNodeShape m_shape = MindMapNodeShape::RoundedRect;
    MindMapLevelStyles m_levelStyles;

protected:
    void mousePressEvent(QGraphicsSceneMouseEvent* event) override;
    void mouseMoveEvent(QGraphicsSceneMouseEvent* event) override;
    void mouseReleaseEvent(QGraphicsSceneMouseEvent* event) override;
    void mouseDoubleClickEvent(QGraphicsSceneMouseEvent* event) override;
    void keyPressEvent(QKeyEvent* event) override;
    void paint(QPainter* painter, const QStyleOptionGraphicsItem* option, QWidget* widget) override;
    QPainterPath shape() const override;

public:
    // 内部方法
    void shiftSubtree(qreal dy);
    void onDocumentChanged();

    // 成员变量
    MindMapNode* m_parent;
    QVector<MindMapNode*> m_children;
    // 概要节点单独存放，不参与任何普通子树遍历。
    QVector<MindMapNode*> m_summaries;
    QVector<QGraphicsLineItem*> m_edgeItems;
    // 仅根节点使用：文档内全部关系连线（见 addRelationship）。
    QVector<MindMapRelationshipItem*> m_relationshipItems;

    QVector<MindMapBlock*> m_blocks;
    MindMapBlock* m_selectedBlock = nullptr;
    TextBlock* m_editingTextBlock = nullptr;

    bool m_isSelected = false;
    bool m_isEditing = false;
    bool m_isHovered = false;
    bool m_expanded = true;

    QStringList m_editBackup; // 编辑前备份所有文本块的内容

    QMetaObject::Connection m_textConnection;
    bool m_blockFocusOut = false;
    qreal m_oldZValue = 0;
    QMap<QGraphicsItem*, qreal> m_childOldZValues;
    QVector<MindMapBlock*> m_mediaDragTransientBlocks;

    // 拖动指示器
    QGraphicsLineItem* m_dragIndicator = nullptr;

    // 常量
    static constexpr qreal H_GAP = 40;
    static constexpr qreal V_GAP = 16;
    static constexpr qreal MARGIN_H = 6;
    static constexpr qreal MARGIN_V = 4;
    static constexpr qreal CORNER_RADIUS = 8;
    static constexpr qreal HIGHLIGHT_MARGIN = 6;
    static constexpr qreal BLOCK_SPACING = 0;

    static constexpr qreal INDICATOR_RADIUS = 6;
    static constexpr qreal INDICATOR_HIT_RADIUS = 15;

private:
    friend class MindMapHoverTracker;

    MindMapHoverTracker* m_hoverOwner = nullptr;
    void layoutTreeRecursive(qreal x, qreal y);
    // 计算一组子节点的块高、每个边界附加的纵向留白（概要子树超出覆盖区间时），
    // 以及不含节点自身高度下限的纯内容高度。calcRequiredHeight() 和
    // layoutTreeRecursive() 共用同一份结果，保证“量高度”和“摆位置”一致。
    void computeChildFlow(QVector<qreal>& childHeights, QVector<qreal>& gaps,
                          qreal& contentHeight) const;

    NodeRole m_role = NodeRole::Topic;
    // 覆盖区间两端。优先用指针，失效时回退到建库时记下的兄弟下标。
    MindMapNode* m_coverFirst = nullptr;
    MindMapNode* m_coverLast = nullptr;
    int m_coverFirstIndex = -1;
    int m_coverLastIndex = -1;
    MindMapSummaryItem* m_summaryItem = nullptr;

    MindMapNodeSizeCache m_nodeSizeCache;
    QJsonObject m_serializationCache;
    bool m_hasSerializationCache = false;

    // 【新增】节点宽度拖拽调整状态
    bool m_isResizing = false;
    ResizeEdge m_resizeEdge = ResizeEdge::None;
    QPointF m_resizeStartPos;
    qreal m_resizeStartWidth = 0;
    qreal m_nodeMinWidth = 60;   // 节点最小宽度
    qreal m_nodeMaxWidth = 800;  // 节点最大宽度
    qreal m_textBlockWidth = -1;  // -1 表示未手动设置过文本块宽度



    static bool s_darkMode;

};



