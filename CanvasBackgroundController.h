#pragma once

#include "CanvasBackground.h"

#include <QPair>
#include <QString>
#include <QVector>

class MindMapDocument;
class MindMapView;

// 画布背景的文档/视图同步逻辑，不依赖窗口，方便单测。
namespace CanvasBackgroundController {

struct ViewEntry {
    QString canvasId;
    MindMapView* view = nullptr;
};

// 把所有已加载视图同步为各自画布在文档里的背景。
void applyAll(const MindMapDocument& document, const QVector<ViewEntry>& entries);

// 新建画布应使用的背景：统一开关打开时继承当前画布的背景，关闭时用默认背景。
CanvasBackground backgroundForNewCanvas(const MindMapDocument& document);

// 取消设置时回滚背景与统一开关；脏状态恢复为打开设置前的值。
void rollback(MindMapDocument& document, const QVector<CanvasBackground>& backgrounds,
              bool unified, bool dirty);

} // namespace CanvasBackgroundController
