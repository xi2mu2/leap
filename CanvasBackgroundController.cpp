#include "CanvasBackgroundController.h"

#include "MindMapDocument.h"
#include "MindMapView.h"

namespace CanvasBackgroundController {

void applyAll(const MindMapDocument& document, const QVector<ViewEntry>& entries) {
    for (const ViewEntry& entry : entries) {
        if (!entry.view) continue;
        entry.view->setCanvasBackground(document.canvasBackground(entry.canvasId));
    }
}

CanvasBackground backgroundForNewCanvas(const MindMapDocument& document) {
    if (!document.backgroundUnified()) return CanvasBackground{};
    return document.canvasBackground(document.currentCanvasId());
}

void rollback(MindMapDocument& document, const QVector<CanvasBackground>& backgrounds,
              bool unified, bool dirty) {
    document.restoreCanvasBackgrounds(backgrounds);
    document.setBackgroundUnified(unified);
    // 必须在恢复之后设置，否则恢复动作自己会把文档置脏。
    document.setFileDirty(dirty);
}

} // namespace CanvasBackgroundController
