#include "CanvasBackgroundImage.h"

#include <QBuffer>
#include <QFileInfo>
#include <QImage>
#include <QImageReader>

namespace {

constexpr qint64 kMaxSourceBytes = 50LL * 1024 * 1024;
constexpr int kMaxImageEdge = 2560;
constexpr int kJpegQuality = 88;

void setError(QString* error, const QString& message) {
    if (error) *error = message;
}

} // namespace

namespace CanvasBackgroundImage {

bool normalize(const QString& path, CanvasBackground* out, QString* error) {
    if (error) error->clear();
    if (!out) {
        setError(error, QStringLiteral("没有可写入背景的目标。"));
        return false;
    }
    const QFileInfo info(path);
    if (!info.exists() || !info.isFile()) {
        setError(error, QStringLiteral("找不到图片文件。"));
        return false;
    }
    if (info.size() > kMaxSourceBytes) {
        setError(error, QStringLiteral("图片太大（超过 50 MB），请换一张小一些的图片。"));
        return false;
    }

    QImageReader reader(path);
    reader.setAutoTransform(true);
    QImage image = reader.read();
    if (image.isNull()) {
        setError(error, QStringLiteral("无法读取这张图片：%1").arg(reader.errorString()));
        return false;
    }

    if (image.width() > kMaxImageEdge || image.height() > kMaxImageEdge) {
        image = image.scaled(kMaxImageEdge, kMaxImageEdge, Qt::KeepAspectRatio,
                             Qt::SmoothTransformation);
    }
    if (image.isNull()) {
        setError(error, QStringLiteral("图片缩放失败。"));
        return false;
    }

    const bool hasAlpha = image.hasAlphaChannel();
    const char* formatName = hasAlpha ? "PNG" : "jpg";
    QByteArray bytes;
    QBuffer buffer(&bytes);
    buffer.open(QIODevice::WriteOnly);
    bool saved = image.save(&buffer, formatName, hasAlpha ? -1 : kJpegQuality);
    QString imageFormat = hasAlpha ? QStringLiteral("png") : QStringLiteral("jpg");
    // 有些运行环境没有 JPEG 写入插件：退回 PNG，仍然是一张合法的背景图。
    if ((!saved || bytes.isEmpty()) && !hasAlpha) {
        bytes.clear();
        buffer.close();
        buffer.open(QIODevice::WriteOnly);
        saved = image.save(&buffer, "PNG");
        imageFormat = QStringLiteral("png");
    }
    if (!saved || bytes.isEmpty()) {
        setError(error, QStringLiteral("图片编码失败。"));
        return false;
    }

    CanvasBackground background;
    background.type = CanvasBackground::Type::Image;
    background.imageName = info.fileName();
    background.imageFormat = imageFormat;
    background.imageData = bytes;
    background.crop = QRectF(0, 0, 1, 1);
    *out = background;
    return true;
}

} // namespace CanvasBackgroundImage
