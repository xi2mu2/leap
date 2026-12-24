#pragma once

#include "CanvasBackground.h"

#include <QString>

// 背景图片导入：校验大小、解码（含 EXIF 旋转）、缩放最长边、按是否有透明通道编码。
namespace CanvasBackgroundImage {
bool normalize(const QString& path, CanvasBackground* out, QString* error);
}
