// 仅供 settings_preview 开发者工具使用的 MindMapNode 桩实现。
//
// 设置对话框只用到节点的少数几个接口。视觉预览工具不参与真实文档编辑，
// 因此这里用一份静态样式存储替代节点树，避免为了截图链接整个节点/公式渲染依赖。
// 该文件不会进入 leap 主程序。

#include "MindMapNode.h"
#include "MindMapDocument.h"

namespace {
MindMapLevelStyles& previewStyles() {
    static MindMapLevelStyles styles;
    return styles;
}
} // namespace

MindMapLevelStyles& MindMapNode::levelStyles() {
    return previewStyles();
}

const MindMapLevelStyles& MindMapNode::levelStyles() const {
    return previewStyles();
}

void MindMapNode::applyLevelStyles(const MindMapLevelStyles& styles) {
    previewStyles() = styles;
}

void MindMapNode::applyTextLineWidthPreferenceToSubtree() {
    // 预览工具没有真实布局，无需处理。
}

int MindMapNode::styleBranchIndex() const {
    // 预览工具没有真实节点树，始终按第一个分支取色。
    return 0;
}

void MindMapNode::reapplyStylesToSubtree() {
    // 预览工具没有真实节点树，无需处理。
}

// 设置窗口引用了文档背景接口；预览工具不传文档（nullptr），这里给出空实现即可。
QString MindMapDocument::currentCanvasId() const {
    return QString();
}

const CanvasBackground& MindMapDocument::canvasBackground(const QString&) const {
    static const CanvasBackground background;
    return background;
}

bool MindMapDocument::setBackgroundUnified(bool) {
    return true;
}
