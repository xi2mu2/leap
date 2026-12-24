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

} // namespace CanvasBackgroundController
