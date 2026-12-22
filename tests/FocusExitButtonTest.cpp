// 专注模式退出按钮：静态 50% 不透明度、靠近时快速提到 100%、离开后慢速淡回 50%。
#include "../FocusExitButton.h"

#include <QApplication>
#include <QDebug>
#include <QElapsedTimer>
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

int hoverFade() {
    FocusExitButton button;
    button.show();
    QApplication::processEvents();
    CHECK(button.text() == QStringLiteral("退出"));
    CHECK(button.isVisible());
    CHECK(button.width() == 54);
    CHECK(button.height() == 20);
    CHECK(qAbs(button.opacity() - 0.5) < 0.01);

    // 靠近：快速提亮到满。
    button.setNearby(true);
    waitMs(180);
    CHECK(button.opacity() > 0.95);
    waitMs(80);
    CHECK(button.opacity() > 0.99);

    // 离开：先只有小幅下降（慢速），最终回到 50%。
    button.setNearby(false);
    waitMs(140);
    CHECK(button.opacity() > 0.55);
    waitMs(560);
    CHECK(qAbs(button.opacity() - 0.5) < 0.02);

    // 自带 enter/leave 也能控制提亮。
    QEvent enter(QEvent::Enter);
    QApplication::sendEvent(&button, &enter);
    waitMs(180);
    CHECK(button.opacity() > 0.95);
    QEvent leave(QEvent::Leave);
    QApplication::sendEvent(&button, &leave);
    waitMs(700);
    CHECK(qAbs(button.opacity() - 0.5) < 0.02);

    // 点击发出退出请求；不重复触发。
    int exits = 0;
    QObject::connect(&button, &FocusExitButton::exitRequested, [&]() { ++exits; });
    button.click();
    QApplication::processEvents();
    CHECK(exits == 1);

    // 主题切换不改变不透明度状态；浅色为白底，深色自动适配为深色底。
    button.setNearby(true);
    waitMs(160);
    button.applyTheme(true);
    QApplication::processEvents();
    CHECK(button.opacity() > 0.95);
    CHECK(button.styleSheet().contains(QStringLiteral("#2d333b")));
    button.applyTheme(false);
    QApplication::processEvents();
    CHECK(button.styleSheet().contains(QStringLiteral("#ffffff")));
    CHECK(button.styleSheet().contains(QStringLiteral("#e2e8f0"))); // 悬浮色同顶部工具栏
    return 0;
}

} // namespace

int main(int argc, char** argv) {
    QApplication app(argc, argv);
    CHECK(hoverFade() == 0);
    qInfo() << "FocusExitButtonTest passed";
    return 0;
}
