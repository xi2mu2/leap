// 画布背景图片：规范化（缩放/编码/校验）、裁剪换算纯函数与裁剪窗口。
#include "../CanvasBackground.h"
#include "../CanvasBackgroundCropDialog.h"
#include "../CanvasBackgroundImage.h"

#include <QApplication>
#include <QBuffer>
#include <QDebug>
#include <QFile>
#include <QImage>
#include <QTemporaryDir>

#define CHECK(condition)                                                       \
    do {                                                                       \
        if (!(condition)) {                                                    \
            qCritical() << "Failed at" << __LINE__ << #condition;              \
            return 1;                                                          \
        }                                                                      \
    } while (false)

namespace {

int backgroundCropMathChecks() {
    // 1600x900 的图铺到 4:3（1600x1200）的裁剪框：高度铺满，宽度取中间的 1200，
    // crop = (0.125, 0, 0.75, 1)。
    const QRectF r = initialBackgroundCrop(QSizeF(1600, 900), QSizeF(1600, 1200));
    CHECK(qAbs(r.x() - 0.125) < 1e-6);
    CHECK(qAbs(r.y()) < 1e-6);
    CHECK(qAbs(r.width() - 0.75) < 1e-6);
    CHECK(qAbs(r.height() - 1.0) < 1e-6);
    CHECK(qAbs(r.center().x() - 0.5) < 1e-6);

    // 同比例：整图。
    const QRectF whole = initialBackgroundCrop(QSizeF(1600, 900), QSizeF(1600, 900));
    CHECK(qAbs(whole.x()) < 1e-6 && qAbs(whole.width() - 1.0) < 1e-6);

    // 无效尺寸：返回整图而不是崩。
    CHECK(initialBackgroundCrop(QSizeF(0, 0), QSizeF(1600, 1200)) == QRectF(0, 0, 1, 1));

    // 放大 2 倍（scale=2）并居中：crop 宽高各减半、居中在原位。
    const QRectF zoomed = backgroundCropFromView(QSizeF(1600, 900), QSizeF(1600, 1200),
                                                 2.0, QPointF(0.5, 0.5));
    CHECK(qAbs(zoomed.width() - 0.375) < 1e-6);
    CHECK(qAbs(zoomed.height() - 0.5) < 1e-6);
    CHECK(qAbs(zoomed.center().x() - 0.5) < 1e-6);
    CHECK(qAbs(zoomed.center().y() - 0.5) < 1e-6);

    // 缩小到 25%（刚好铺满的 25%）：裁剪区域是铺满时的 4 倍，可能超出原图，居中。
    const QRectF minZoom = backgroundCropFromView(QSizeF(1600, 900), QSizeF(1600, 1200),
                                                   0.25, QPointF(0.5, 0.5));
    CHECK(qAbs(minZoom.width() - 3.0) < 1e-6);
    CHECK(qAbs(minZoom.height() - 4.0) < 1e-6);
    CHECK(qAbs(minZoom.center().x() - 0.5) < 1e-6);
    CHECK(qAbs(minZoom.center().y() - 0.5) < 1e-6);

    // 低于 25% 按 25% 处理。
    const QRectF belowMin = backgroundCropFromView(QSizeF(1600, 900), QSizeF(1600, 1200),
                                                    0.01, QPointF(0.5, 0.5));
    CHECK(qAbs(belowMin.width() - minZoom.width()) < 1e-6);
    CHECK(qAbs(belowMin.height() - minZoom.height()) < 1e-6);

    // 裁剪区域比原图大时图片保持居中，拖动不会把它挪走。
    const QRectF minDragged = backgroundCropFromView(QSizeF(1600, 900), QSizeF(1600, 1200),
                                                      0.25, QPointF(9.0, 9.0));
    CHECK(qAbs(minDragged.center().x() - 0.5) < 1e-6);
    CHECK(qAbs(minDragged.center().y() - 0.5) < 1e-6);

    // 拖动到极限也绝不会让裁剪框露出原图之外：结果始终在 [0,1] 内、尺寸有效。
    const QRectF dragged = backgroundCropFromView(QSizeF(1600, 900), QSizeF(1600, 1200),
                                                   1.0, QPointF(100000, 100000));
    CHECK(dragged.left() >= -1e-9 && dragged.top() >= -1e-9);
    CHECK(dragged.right() <= 1.0 + 1e-9 && dragged.bottom() <= 1.0 + 1e-9);
    CHECK(dragged.width() > 0 && dragged.height() > 0);
    return 0;
}

int backgroundImageNormalizeChecks() {
    QTemporaryDir dir;
    CHECK(dir.isValid());
    QString error;

    // JPEG 读取与写入：需要 Qt 的 JPEG 图片插件（构建目录已部署 qjpeg.dll）。
    // 不透明 JPG 存为 JPG，长度合法。
    QImage jpgSource(120, 80, QImage::Format_RGB32);
    jpgSource.fill(QColor(30, 60, 90));
    const QString jpgPath = dir.filePath("photo.jpg");
    CHECK(jpgSource.save(jpgPath, "JPG", 90));
    CanvasBackground jpgOut;
    CHECK(CanvasBackgroundImage::normalize(jpgPath, &jpgOut, &error));
    CHECK(jpgOut.type == CanvasBackground::Type::Image);
    CHECK(jpgOut.imageFormat == QStringLiteral("jpg"));
    CHECK(jpgOut.imageName == QStringLiteral("photo.jpg"));
    QImage jpgDecoded;
    CHECK(jpgDecoded.loadFromData(jpgOut.imageData));
    CHECK(jpgDecoded.size() == QSize(120, 80));

    // 一张 3000x1500 不透明图：最长边缩到 2560，编码为 JPEG，格式与 data 合法。
    QImage big(3000, 1500, QImage::Format_RGB32);
    big.fill(QColor(10, 20, 30));
    const QString ok = dir.filePath("big.png");
    CHECK(big.save(ok));
    CanvasBackground out;
    CHECK(CanvasBackgroundImage::normalize(ok, &out, &error));
    CHECK(out.type == CanvasBackground::Type::Image);
    // 不透明图默认编码为 JPEG；运行环境没有 JPEG 写入插件时退回 PNG。
    CHECK(out.imageFormat == QStringLiteral("jpg") || out.imageFormat == QStringLiteral("png"));
    QImage decoded;
    CHECK(decoded.loadFromData(out.imageData));
    CHECK(qMax(decoded.width(), decoded.height()) == 2560);
    CHECK(out.imageName == QStringLiteral("big.png"));
    CHECK(out.crop == QRectF(0, 0, 1, 1));

    // 带 alpha 的 PNG：编码保持 PNG。
    QImage alpha(100, 80, QImage::Format_ARGB32);
    alpha.fill(QColor(10, 20, 30, 128));
    const QString alphaPath = dir.filePath("alpha.png");
    CHECK(alpha.save(alphaPath));
    CHECK(CanvasBackgroundImage::normalize(alphaPath, &out, &error));
    CHECK(out.imageFormat == QStringLiteral("png"));

    // 小图不放大。
    QImage small(100, 50, QImage::Format_RGB32);
    small.fill(Qt::blue);
    const QString smallPath = dir.filePath("small.png");
    CHECK(small.save(smallPath));
    CHECK(CanvasBackgroundImage::normalize(smallPath, &out, &error));
    QImage smallDecoded;
    CHECK(smallDecoded.loadFromData(out.imageData));
    CHECK(smallDecoded.width() == 100 && smallDecoded.height() == 50);

    // 不存在/非图片：返回 false，error 非空，out 不被改成图片背景。
    CanvasBackground untouched;
    CHECK(!CanvasBackgroundImage::normalize(dir.filePath("missing.png"), &untouched, &error));
    CHECK(!error.isEmpty());
    CHECK(!untouched.isImage());

    const QString text = dir.filePath("not-image.png");
    {
        QFile f(text);
        f.open(QIODevice::WriteOnly);
        f.write("not an image");
    }
    CHECK(!CanvasBackgroundImage::normalize(text, &untouched, &error));
    CHECK(!untouched.isImage());

    // 超过 50 MB 的文件被拒绝。
    const QString huge = dir.filePath("huge.png");
    {
        QFile f(huge);
        CHECK(f.resize(51LL * 1024 * 1024));
    }
    CHECK(!CanvasBackgroundImage::normalize(huge, &untouched, &error));
    CHECK(!untouched.isImage());
    return 0;
}

int cropDialogChecks() {
    QImage image(400, 300, QImage::Format_RGB32);
    image.fill(Qt::red);

    // 初始：已有裁剪为整图时，裁剪框等于 initialBackgroundCrop。
    CanvasBackgroundCropDialog dialog(image, QRectF(0, 0, 1, 1), QSizeF(800, 600));
    const QRectF expected = initialBackgroundCrop(QSizeF(image.size()), QSizeF(800, 600));
    CHECK(qAbs(dialog.crop().x() - expected.x()) < 1e-6);
    CHECK(qAbs(dialog.crop().y() - expected.y()) < 1e-6);
    CHECK(qAbs(dialog.crop().width() - expected.width()) < 1e-6);
    CHECK(qAbs(dialog.crop().height() - expected.height()) < 1e-6);

    // 放大 2 倍：裁剪区域宽高减半，仍在 [0,1] 内。
    dialog.zoomBy(2.0);
    CHECK(qAbs(dialog.crop().width() - expected.width() / 2) < 1e-6);
    CHECK(qAbs(dialog.crop().height() - expected.height() / 2) < 1e-6);
    CHECK(dialog.crop().left() >= -1e-9 && dialog.crop().right() <= 1.0 + 1e-9);
    CHECK(dialog.crop().width() > 0 && dialog.crop().height() > 0);

    // 拖动很远：裁剪区域被夹在原图范围内。
    dialog.panBy(QPointF(100000, 100000));
    CHECK(dialog.crop().left() >= -1e-9 && dialog.crop().top() >= -1e-9);
    CHECK(dialog.crop().right() <= 1.0 + 1e-9 && dialog.crop().bottom() <= 1.0 + 1e-9);
    CHECK(dialog.crop().width() > 0 && dialog.crop().height() > 0);

    // 放大到上限再继续放大：裁剪区域不低于最大缩放（400%）对应的尺寸。
    dialog.zoomBy(100000);
    CHECK(dialog.crop().width() >= expected.width() / 4 - 1e-6);
    CHECK(dialog.crop().height() >= expected.height() / 4 - 1e-6);

    // 缩小到下限：裁剪区域为刚好铺满时的 4 倍（25%），居中并可能超出原图。
    dialog.zoomBy(0.00001);
    CHECK(qAbs(dialog.crop().width() - expected.width() * 4) < 1e-6);
    CHECK(qAbs(dialog.crop().height() - expected.height() * 4) < 1e-6);
    CHECK(qAbs(dialog.crop().center().x() - 0.5) < 1e-6);
    CHECK(qAbs(dialog.crop().center().y() - 0.5) < 1e-6);

    // 25% 时裁剪区域可以超出原图（框内露出主题底色）。
    const QRectF beyond = backgroundCropFromView(QSizeF(image.size()), QSizeF(800, 600),
                                                  0.25, QPointF(0.5, 0.5));
    CHECK(beyond.width() > 1.0 && beyond.height() > 1.0);

    // 已有裁剪框被重新打开：结果保持（裁剪框与图片同比例、crop 也是该比例时不变）。
    const QRectF saved(0.2, 0.1, 0.5, 0.5);
    CanvasBackgroundCropDialog reopened(image, saved, QSizeF(image.size()));
    CHECK(qAbs(reopened.crop().x() - saved.x()) < 1e-6);
    CHECK(qAbs(reopened.crop().y() - saved.y()) < 1e-6);
    CHECK(qAbs(reopened.crop().width() - saved.width()) < 1e-6);
    CHECK(qAbs(reopened.crop().height() - saved.height()) < 1e-6);

    // 取消不改变任何外部数据。
    const QRectF before = dialog.crop();
    dialog.reject();
    CHECK(dialog.crop() == before);
    return 0;
}

} // namespace

int main(int argc, char** argv) {
    QApplication app(argc, argv);
    CHECK(backgroundCropMathChecks() == 0);
    CHECK(backgroundImageNormalizeChecks() == 0);
    CHECK(cropDialogChecks() == 0);
    qInfo() << "CanvasBackgroundCropTest passed";
    return 0;
}
