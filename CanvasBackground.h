#pragma once

#include <QByteArray>
#include <QRectF>
#include <QString>
#include <QSizeF>
#include <QPointF>

// 一张画布的背景：内置的默认背景（跟随主题的纯色），或一张内嵌图片。
// 图片保存的是完整的规范化图片（最长边 ≤ 2560，PNG/JPEG），
// crop 是原图坐标系里的归一化可见区域（0..1），裁剪窗口只改 crop，不重编码图片。
struct CanvasBackground {
    enum class Type { Default, Image };
    Type type = Type::Default;
    QString imageName;    // 原文件名，仅用于显示
    QString imageFormat;  // "png" 或 "jpg"
    QByteArray imageData; // 完整图片字节
    QRectF crop = QRectF(0, 0, 1, 1); // 归一化裁剪矩形；非法时按整张图处理
    bool isImage() const { return type == Type::Image && !imageData.isEmpty(); }
};

// 整图按「刚好铺满裁剪框」居中时，可见区域在原图里的归一化矩形（宽或高为 1）。
QRectF initialBackgroundCrop(const QSizeF& imageSize, const QSizeF& cropBoxSize);
// scale=1 表示刚好铺满裁剪框；scale>1 放大（看到更小的原图区域）。
// offset 是可见区域中心在原图中的归一化坐标；结果始终夹在 [0,1] 内、尺寸有效。
QRectF backgroundCropFromView(const QSizeF& imageSize, const QSizeF& cropBoxSize,
                              qreal scale, const QPointF& offset);
