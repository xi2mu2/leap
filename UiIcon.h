#pragma once

#include <QColor>
#include <QIcon>
#include <QPixmap>
#include <QString>

// 统一的 SVG/位图图标渲染入口。图标按逻辑尺寸生成，避免 QIcon 在
// 高 DPI 下把物理像素尺寸误当成控件图标尺寸；由 Qt 绘制时负责设备缩放。
namespace UiIcon {

QPixmap pixmap(const QString& iconName, const QColor& color, int logicalSize);
QPixmap pixmapFromFile(const QString& filePath, const QColor& color, int logicalSize);

QIcon icon(const QString& iconName, const QColor& color, int logicalSize);
QIcon iconFromFile(const QString& filePath, const QColor& color, int logicalSize);

} // namespace UiIcon
