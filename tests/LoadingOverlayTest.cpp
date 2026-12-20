// 加载浮层：延迟显示、阶段文案与进度形态、画布区内几何、无取消按钮、明暗主题。
// 加载期间不提供取消（用户决定省掉取消功能），所以这里也验证没有可见的取消入口。
#include "../LoadingOverlay.h"

#include <QApplication>
#include <QDebug>
#include <QElapsedTimer>
#include <QFrame>
#include <QLabel>
#include <QGraphicsOpacityEffect>
#include <QPushButton>
#include <QThread>

#define CHECK(condition)                                                       \
    do {                                                                       \
        if (!(condition)) {                                                    \
            qCritical() << "Failed at" << __LINE__ << #condition;              \
            return 1;                                                          \
        }                                                                      \
    } while (false)

namespace {

void waitMs(int ms) {
    QElapsedTimer timer;
    timer.start();
    while (timer.elapsed() < ms) {
        QApplication::processEvents();
        QThread::msleep(5);
    }
}

static int overlayBasics() {
    QWidget host;
    host.resize(900, 560);
    auto* overlay = new LoadingOverlay(&host);
    host.show();
    QApplication::processEvents();

    CHECK(!overlay->isActive());
    CHECK(!overlay->isVisible());

    overlay->begin(QStringLiteral("正在打开思维导图"), QStringLiteral("正在读取文件…"));
    CHECK(overlay->isActive());
    CHECK(overlay->titleText() == QStringLiteral("正在打开思维导图"));
    CHECK(overlay->detailText() == QStringLiteral("正在读取文件…"));
    CHECK(!overlay->isDeterminate());
    // 加载期间不提供取消按钮。
    CHECK(overlay->findChildren<QPushButton*>().isEmpty());

    // 短任务：延迟期间不应显示，finish 后保持隐藏。
    CHECK(!overlay->isVisible());
    overlay->finish();
    CHECK(!overlay->isActive());
    waitMs(260);
    CHECK(!overlay->isVisible());

    // 进度更新：确定进度会换算成分数，不确定形态不报分数。
    overlay->begin(QStringLiteral("正在载入画布"), QStringLiteral("正在创建节点 1 / 4"));
    overlay->setState(QStringLiteral("正在载入画布"),
                      QStringLiteral("正在创建节点 2 / 4"), true, 2, 4);
    CHECK(overlay->isDeterminate());
    CHECK(overlay->progressBar()->isDeterminate());
    CHECK(overlay->progressBar()->current() == 2);
    CHECK(overlay->progressBar()->total() == 4);
    CHECK(qAbs(overlay->progressBar()->fraction() - 0.5) < 0.0001);
    overlay->setProgress(false);
    CHECK(!overlay->isDeterminate());
    CHECK(overlay->progressBar()->fraction() == 0.0);
    // setState 在未激活时无效（不会把浮层叫出来）。
    overlay->finish();
    waitMs(200);
    overlay->setState(QStringLiteral("x"), QStringLiteral("y"), true, 1, 2);
    CHECK(!overlay->isActive());
    CHECK(overlay->titleText() == QStringLiteral("正在载入画布"));

    // 显示后按画布区宽度居中，卡片不超出可视区域。
    overlay->begin(QStringLiteral("正在载入画布"), QStringLiteral("画布 2 · 正在计算布局…"));
    overlay->showNow();
    QApplication::processEvents();
    CHECK(overlay->isVisible());
    CHECK(overlay->geometry() == host.rect());
    QFrame* card = overlay->findChild<QFrame*>(QStringLiteral("loadingCard"));
    CHECK(card != nullptr);
    CHECK(card->width() <= host.width());
    const int centerDiff = (card->geometry().center().x()) - host.rect().center().x();
    CHECK(qAbs(centerDiff) <= 1);
    CHECK(card->y() >= 0 && card->y() < 80);

    // 加载结束会淡出，最后隐藏；淡出期间不再拦截鼠标。
    overlay->finish();
    waitMs(260);
    CHECK(!overlay->isVisible());
    CHECK(!overlay->isActive());

    // 明暗主题切换不改变状态，只更新配色。
    overlay->applyTheme(true);
    overlay->setState(QStringLiteral("t"), QStringLiteral("d"), false);
    CHECK(overlay->findChildren<QPushButton*>().isEmpty());
    return 0;
}

static int overlayNarrowHost() {
    QWidget host;
    host.resize(320, 300);
    auto* overlay = new LoadingOverlay(&host);
    host.show();
    QApplication::processEvents();
    overlay->begin(QStringLiteral("正在打开思维导图"), QStringLiteral("正在读取文件…"));
    overlay->showNow();
    QApplication::processEvents();
    QFrame* card = overlay->findChild<QFrame*>(QStringLiteral("loadingCard"));
    CHECK(card != nullptr);
    CHECK(card->width() >= 200);
    CHECK(card->width() <= host.width());
    CHECK(card->x() >= 0);
    CHECK(card->geometry().right() < host.width());
    overlay->finish();
    waitMs(220);
    return 0;
}

// 回归：浮层整体用了不透明度特效，卡片又有阴影特效。父级 opacity 恰好为 1.0 时
// Qt 的嵌套特效会让卡片完全不被绘制（只剩遮罩），淡入动画结束后必须仍能看到卡片。
static int overlayRendersCardAfterFadeIn() {
    QWidget host;
    host.resize(900, 560);
    host.setStyleSheet(QStringLiteral("background: #808080;"));
    auto* overlay = new LoadingOverlay(&host);
    host.show();
    QApplication::processEvents();

    overlay->begin(QStringLiteral("正在打开思维导图"), QStringLiteral("正在读取文件…"));
    overlay->setState(QStringLiteral("正在打开思维导图"),
                      QStringLiteral("正在创建节点 2 / 4"), true, 2, 4);
    // 等过延迟显示与淡入动画，停在动画终点状态。
    waitMs(500);
    CHECK(overlay->isVisible());
    CHECK(overlay->isActive());

    QFrame* card = overlay->findChild<QFrame*>(QStringLiteral("loadingCard"));
    CHECK(card != nullptr);
    const QImage image = overlay->grab().toImage();
    CHECK(!image.isNull());
    const QRect cardRect = card->geometry();
    // 卡片内应有进度条的蓝色填充（#2563eb：蓝通道远高于红通道）。
    bool hasBlueFill = false;
    for (int y = cardRect.top(); y <= cardRect.bottom() && !hasBlueFill; ++y) {
        for (int x = cardRect.left(); x <= cardRect.right(); ++x) {
            if (!image.rect().contains(x, y)) continue;
            const QColor pixel = image.pixelColor(x, y);
            if (pixel.blue() - pixel.red() > 80) {
                hasBlueFill = true;
                break;
            }
        }
    }
    CHECK(hasBlueFill);

    overlay->finish();
    waitMs(240);
    CHECK(!overlay->isVisible());

    // 显式 showNow() 也必须落在同一个终点状态，不能回到 1.0。
    overlay->begin(QStringLiteral("正在载入画布"), QStringLiteral("正在计算布局…"));
    overlay->showNow();
    waitMs(60);
    QApplication::processEvents();
    const QImage image2 = overlay->grab().toImage();
    CHECK(!image2.isNull());
    if (auto* effect = qobject_cast<QGraphicsOpacityEffect*>(overlay->graphicsEffect())) {
        CHECK(effect->opacity() < 1.0);
    }
    bool hasBlueFill2 = false;
    for (int y = cardRect.top(); y <= cardRect.bottom() && !hasBlueFill2; ++y) {
        for (int x = cardRect.left(); x <= cardRect.right(); ++x) {
            if (!image2.rect().contains(x, y)) continue;
            const QColor pixel = image2.pixelColor(x, y);
            if (pixel.blue() - pixel.red() > 80) {
                hasBlueFill2 = true;
                break;
            }
        }
    }
    CHECK(hasBlueFill2);
    overlay->finish();
    waitMs(240);
    return 0;
}

} // namespace

int main(int argc, char** argv) {
    QApplication app(argc, argv);
    CHECK(overlayBasics() == 0);
    CHECK(overlayNarrowHost() == 0);
    CHECK(overlayRendersCardAfterFadeIn() == 0);
    qDebug() << "LoadingOverlayTest passed";
    return 0;
}
