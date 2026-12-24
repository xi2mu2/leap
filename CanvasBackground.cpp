#include "CanvasBackground.h"

#include <QtMath>

namespace {

QRectF normalizedRect(const QRectF& rect) {
    QRectF result = rect.normalized().intersected(QRectF(0, 0, 1, 1));
    if (result.width() <= 0 || result.height() <= 0) return QRectF(0, 0, 1, 1);
    return result;
}

} // namespace

// s = 刚好让裁剪框铺满原图可见区域的缩放（取较大的那一维）。
QRectF initialBackgroundCrop(const QSizeF& imageSize, const QSizeF& cropBoxSize) {
    if (imageSize.width() <= 0 || imageSize.height() <= 0
        || cropBoxSize.width() <= 0 || cropBoxSize.height() <= 0) {
        return QRectF(0, 0, 1, 1);
    }
    const qreal scale = qMax(cropBoxSize.width() / imageSize.width(),
                            cropBoxSize.height() / imageSize.height());
    const QSizeF visible(cropBoxSize.width() / scale, cropBoxSize.height() / scale);
    const QRectF rect((imageSize.width() - visible.width()) / 2.0 / imageSize.width(),
                      (imageSize.height() - visible.height()) / 2.0 / imageSize.height(),
                      visible.width() / imageSize.width(),
                      visible.height() / imageSize.height());
    return normalizedRect(rect);
}

// crop 的大小 = 初始 crop 大小 / scale；中心按 offset 夹在合法范围内。
QRectF backgroundCropFromView(const QSizeF& imageSize, const QSizeF& cropBoxSize,
                              qreal scale, const QPointF& offset) {
    const QRectF base = initialBackgroundCrop(imageSize, cropBoxSize);
    const qreal clampedScale = qMax(1.0, scale);
    const qreal width = base.width() / clampedScale;
    const qreal height = base.height() / clampedScale;
    const qreal halfW = width / 2.0;
    const qreal halfH = height / 2.0;
    // 中心夹在 [half, 1 - half]，保证可见区域完全在原图内。
    const qreal centerX = qBound(halfW, offset.x(), 1.0 - halfW);
    const qreal centerY = qBound(halfH, offset.y(), 1.0 - halfH);
    return QRectF(centerX - halfW, centerY - halfH, width, height);
}
