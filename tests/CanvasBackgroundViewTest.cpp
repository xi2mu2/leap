// 画布背景渲染：图片固定在视口上，不随视野滚动/缩放移动，导出场景不含背景；
// 视口比例变化时裁剪内容保持完整、不够时从原图向外扩展、再不够露主题底色。
#include "../MindMapView.h"
#include "../MindMapNode.h"

#include <QApplication>
#include <QBuffer>
#include <QDebug>
#include <QGraphicsScene>
#include <QImage>
#include <QPainter>
#include <QScrollBar>
#include <QTemporaryDir>
#include <QToolButton>

#define CHECK(condition)                                                       \
    do {                                                                       \
        if (!(condition)) {                                                    \
            qCritical() << "Failed at" << __LINE__ << #condition;              \
            return 1;                                                          \
        }                                                                      \
    } while (false)

namespace {

QByteArray pngBytes(const QImage& image) {
    QByteArray bytes;
    QBuffer buffer(&bytes);
    buffer.open(QIODevice::WriteOnly);
    image.save(&buffer, "PNG");
    return bytes;
}

CanvasBackground imageBackground(const QImage& image, const QRectF& crop = QRectF(0, 0, 1, 1)) {
    CanvasBackground background;
    background.type = CanvasBackground::Type::Image;
    background.imageName = QStringLiteral("test.png");
    background.imageFormat = QStringLiteral("png");
    background.imageData = pngBytes(image);
    background.crop = crop;
    return background;
}

QColor pixelAt(MindMapView& view, const QPoint& point) {
    // 取视口截图（物理像素）；把逻辑坐标按截图 DPR 换算到设备像素再取样。
    const QImage image = view.viewport()->grab().toImage();
    const qreal dpr = image.devicePixelRatio();
    const QPoint devicePoint(qRound(point.x() * dpr), qRound(point.y() * dpr));
    return image.pixelColor(qMin(devicePoint.x(), image.width() - 1),
                            qMin(devicePoint.y(), image.height() - 1));
}

bool closeTo(const QColor& color, int r, int g, int b, int tolerance = 30) {
    return qAbs(color.red() - r) <= tolerance
        && qAbs(color.green() - g) <= tolerance
        && qAbs(color.blue() - b) <= tolerance;
}

// 纯色图片背景：视口角落取色 = 图片颜色，滚动/缩放后仍相同；scene->render() 导出不含背景。
int backgroundIsFixedAndNotExported() {
    QGraphicsScene scene;
    MindMapView view(&scene);
    // 16:9 视口配 16:9 图片：裁剪内容铺满，不露底色。
    view.resize(496, 279);
    auto* root = new MindMapNode(QStringLiteral("root"));
    scene.addItem(root);
    root->layoutTree(0, 0);
    root->adjustLayout();
    view.show();
    QApplication::processEvents();

    // 图片与视口同比例（略大的两倍尺寸）：裁剪内容铺满，不露底色。
    const QSize viewportSize = view.viewport()->size();
    QImage solid(viewportSize.width() * 2, viewportSize.height() * 2, QImage::Format_ARGB32);
    solid.fill(QColor(200, 40, 40));
    view.setCanvasBackground(imageBackground(solid));
    QApplication::processEvents();

    const QPoint corner(2, 2);
    const QColor before = pixelAt(view, corner);
    CHECK(before.red() > 150 && before.green() < 100);

    // 滚动后背景仍在原位。
    view.horizontalScrollBar()->setValue(view.horizontalScrollBar()->value() + 120);
    view.verticalScrollBar()->setValue(view.verticalScrollBar()->value() + 80);
    QApplication::processEvents();
    CHECK(pixelAt(view, corner).red() > 150);

    // 缩放后背景仍在原位。
    view.setZoomPercent(150);
    QApplication::processEvents();
    CHECK(pixelAt(view, corner).red() > 150);

    // 视口尺寸变化后背景仍然存在（比例不同可能露底色，避开中央节点取远处像素）。
    view.resize(640, 360);
    QApplication::processEvents();
    const QPoint offNode(view.viewport()->width() / 4, view.viewport()->height() / 4);
    CHECK(pixelAt(view, offNode).red() > 150);

    // 视口改成 4:3（图片仍同宽视口比例）：裁剪内容完整，上下以主题底色（白）补齐。
    view.resize(480, 360);
    QApplication::processEvents();
    CHECK(closeTo(pixelAt(view, QPoint(60, 180)), 200, 40, 40));
    CHECK(closeTo(pixelAt(view, QPoint(240, 2)), 255, 255, 255));

    // 导出（场景渲染）里没有背景：左上角是白色底面。
    QImage exported(600, 400, QImage::Format_ARGB32);
    exported.fill(Qt::white);
    QPainter painter(&exported);
    scene.render(&painter, QRectF(0, 0, 600, 400), scene.itemsBoundingRect());
    painter.end();
    CHECK(exported.pixelColor(1, 1).red() > 240 && exported.pixelColor(1, 1).green() > 240);

    // 清除背景后回到主题底色。
    view.setCanvasBackground(CanvasBackground{});
    view.resize(480, 360);
    QApplication::processEvents();
    CHECK(closeTo(pixelAt(view, corner), 255, 255, 255));
    return 0;
}

// 左右两半的图：裁剪只取左半边（红）。不同视口比例下裁剪内容始终完整，
// 需要补满时从原图向外扩展（右半蓝），原图用尽后露主题底色。
int cropCompletesAndFillsFromImage() {
    QImage halves(200, 200, QImage::Format_ARGB32);
    halves.fill(QColor(40, 60, 220)); // 右半蓝
    QPainter halvesPainter(&halves);
    halvesPainter.fillRect(QRect(0, 0, 100, 200), QColor(220, 40, 40)); // 左半红
    halvesPainter.end();

    QGraphicsScene scene;
    MindMapView view(&scene);
    view.resize(300, 300);
    view.show();
    QApplication::processEvents();

    const QRectF leftHalf(0.0, 0.0, 0.5, 1.0);
    view.setCanvasBackground(imageBackground(halves, leftHalf));
    QApplication::processEvents();

    // 300x300 窗口：裁剪框（左半原图）完整并居中，右侧露出原图蓝，左侧超出原图处露主题底色。
    view.resize(300, 300);
    QApplication::processEvents();
    {
        const QSize vp = view.viewport()->size();
        CHECK(closeTo(pixelAt(view, QPoint(vp.width() / 2, vp.height() / 2)), 220, 40, 40));
        CHECK(closeTo(pixelAt(view, QPoint(vp.width() - 6, vp.height() / 2)), 40, 60, 220));
        CHECK(closeTo(pixelAt(view, QPoint(3, vp.height() / 2)), 255, 255, 255));
    }

    // 宽视口：裁剪内容完整（红在中间），右侧露出原图蓝，左侧露主题底色。
    view.resize(500, 300);
    QApplication::processEvents();
    {
        const QSize vp = view.viewport()->size();
        CHECK(closeTo(pixelAt(view, QPoint(vp.width() / 2, vp.height() / 2)), 220, 40, 40));
        CHECK(closeTo(pixelAt(view, QPoint(vp.width() * 3 / 4, vp.height() / 2)), 40, 60, 220));
    }

    // 极端宽视口：原图右侧也用尽，两侧露主题底色（深灰），裁剪内容仍居中完整。
    view.setBackgroundBrush(QColor(30, 30, 30));
    view.resize(4000, 300);
    QApplication::processEvents();
    {
        const QSize vp = view.viewport()->size();
        CHECK(closeTo(pixelAt(view, QPoint(2, vp.height() / 2)), 30, 30, 30));
        CHECK(closeTo(pixelAt(view, QPoint(vp.width() / 2, vp.height() / 2)), 220, 40, 40));
    }

    // 窄高视口：裁剪内容仍完整（红）；裁剪框在竖直方向居中，上下露主题底色。
    view.resize(200, 600);
    QApplication::processEvents();
    {
        const QSize vp = view.viewport()->size();
        CHECK(closeTo(pixelAt(view, QPoint(vp.width() / 2, vp.height() / 2)), 220, 40, 40));
    }
    return 0;
}

// 裁剪区域比原图大（缩到铺满的 25%）：图片居中，原图之外显示主题底色，不拉伸。
int cropLargerThanImageCentersAndShowsBackground() {
    QImage red(100, 100, QImage::Format_ARGB32);
    red.fill(QColor(200, 40, 40));

    QGraphicsScene scene;
    MindMapView view(&scene);
    view.resize(400, 300);
    view.show();
    QApplication::processEvents();

    // crop = (-0.5, -0.5, 2, 2)：四边各超出半张图。
    view.setCanvasBackground(imageBackground(red, QRectF(-0.5, -0.5, 2.0, 2.0)));
    QApplication::processEvents();
    const QSize vp = view.viewport()->size();
    CHECK(closeTo(pixelAt(view, QPoint(vp.width() / 2, vp.height() / 2)), 200, 40, 40));
    CHECK(closeTo(pixelAt(view, QPoint(3, 3)), 255, 255, 255));
    CHECK(closeTo(pixelAt(view, QPoint(vp.width() - 3, vp.height() - 3)), 255, 255, 255));

    // 深色主题底色时，超出的边角跟着变深灰。
    view.setBackgroundBrush(QColor(30, 30, 30));
    QApplication::processEvents();
    CHECK(closeTo(pixelAt(view, QPoint(3, 3)), 30, 30, 30));
    CHECK(closeTo(pixelAt(view, QPoint(vp.width() / 2, vp.height() / 2)), 200, 40, 40));
    return 0;
}

} // namespace

int main(int argc, char** argv) {
    QApplication app(argc, argv);
    CHECK(backgroundIsFixedAndNotExported() == 0);
    CHECK(cropCompletesAndFillsFromImage() == 0);
    CHECK(cropLargerThanImageCentersAndShowsBackground() == 0);
    qInfo() << "CanvasBackgroundViewTest passed";
    return 0;
}
