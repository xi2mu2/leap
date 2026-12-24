#pragma once

#include "CanvasBackground.h"

#include <QDialog>
#include <QColor>
#include <QImage>
#include <QPointF>
#include <QSizeF>

class QSlider;

// 背景图片裁剪窗口：裁剪框按画布区域宽高比固定并居中，图片在框内可拖动、
// 滚轮/滑块等比例缩放（最小为铺满尺寸的 25%，可小于裁剪框，此时框内露主题底色；
// 最大 400%），框外暗化且不进入结果。
// 结果只改归一化 crop，不改图片数据；已有 crop 打开后原样保持。
class CanvasBackgroundCropDialog : public QDialog {
    Q_OBJECT
public:
    CanvasBackgroundCropDialog(const QImage& image, const QRectF& existingCrop,
                               const QSizeF& cropBoxSize,
                               const QColor& canvasColor = QColor(Qt::white),
                               QWidget* parent = nullptr);

    // 当前裁剪区域（原图归一化坐标，始终有效且在 [0,1] 内）。
    QRectF crop() const;

    // 以裁剪框中心为锚点等比缩放（1.0 = 刚好铺满，最小 0.25，最大 4.0）。
    void zoomBy(qreal factor);
    // 以裁剪框像素为单位拖动图片，位移会被夹在原图范围内（不会露出图片外的空白）。
    void panBy(const QPointF& deltaPixels);

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    class Canvas;

    void setScale(qreal scale);
    void setCenter(const QPointF& center);
    void clampCenter();
    void syncSlider();
    void updateCanvas();

    QImage m_image;
    QSizeF m_cropBoxSize;
    QColor m_canvasColor = QColor(Qt::white); // 裁剪框内原图之外露出的画布底色
    QRectF m_baseCrop; // 刚好铺满时的裁剪区域
    qreal m_scale = 1.0;
    QPointF m_center = QPointF(0.5, 0.5);
    Canvas* m_canvas = nullptr;
    QSlider* m_slider = nullptr;
    bool m_syncing = false;
    bool m_dragging = false;
    QPointF m_dragStart;
    QPointF m_dragStartCenter;
};
