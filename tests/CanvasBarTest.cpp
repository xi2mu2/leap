#include "../CanvasBar.h"

#include <QAction>
#include <QApplication>
#include <QContextMenuEvent>
#include <QKeyEvent>
#include <QLineEdit>
#include <QMenu>
#include <QMouseEvent>
#include <QScrollArea>
#include <QScrollBar>
#include <QToolButton>

#define CHECK(condition) do { \
    if (!(condition)) { \
        qCritical() << "Failed at" << __LINE__ << #condition; \
        return 1; \
    } \
} while (false)

namespace {

QVector<QToolButton*> tabButtons(CanvasBar& bar) {
    QVector<QToolButton*> result;
    for (QToolButton* button : bar.findChildren<QToolButton*>(QStringLiteral("canvasTab"))) {
        if (button->isVisibleTo(&bar)) result.append(button);
    }
    return result;
}

QToolButton* buttonWithText(CanvasBar& bar, const QString& text) {
    for (QToolButton* button : bar.findChildren<QToolButton*>(QStringLiteral("canvasTab"))) {
        if (button->property("canvasName").toString() == text) return button;
    }
    return nullptr;
}

int clickSwitchAndAdd() {
    CanvasBar bar;
    bar.resize(600, 28);
    bar.show();
    QApplication::processEvents();

    QVector<CanvasBar::Item> items;
    items.append({QStringLiteral("a"), QStringLiteral("画布 A")});
    items.append({QStringLiteral("b"), QStringLiteral("画布 B")});
    items.append({QStringLiteral("c"), QStringLiteral("画布 C")});
    bar.setCanvasItems(items, QStringLiteral("b"));
    QApplication::processEvents();

    const auto buttons = tabButtons(bar);
    CHECK(buttons.size() == 3);
    CHECK(buttonWithText(bar, QStringLiteral("画布 B"))->isChecked());
    CHECK(!buttonWithText(bar, QStringLiteral("画布 A"))->isChecked());

    QStringList activated;
    QObject::connect(&bar, &CanvasBar::canvasActivated, [&](const QString& id) { activated.append(id); });
    QString addCount;
    QObject::connect(&bar, &CanvasBar::addRequested, [&]() { addCount = QStringLiteral("yes"); });

    QToolButton* addButton = nullptr;
    for (QToolButton* button : bar.findChildren<QToolButton*>(QStringLiteral("canvasAdd"))) addButton = button;
    CHECK(addButton != nullptr);
    addButton->click();
    CHECK(addCount == QStringLiteral("yes"));

    buttonWithText(bar, QStringLiteral("画布 C"))->click();
    CHECK(activated == QStringList{QStringLiteral("c")});
    buttonWithText(bar, QStringLiteral("画布 B"))->click();
    CHECK(activated.size() == 1); // 当前画布不重复发出切换
    return 0;
}

int inlineRename() {
    CanvasBar bar;
    bar.resize(600, 28);
    bar.show();
    QVector<CanvasBar::Item> items;
    items.append({QStringLiteral("a"), QStringLiteral("原名")});
    bar.setCanvasItems(items, QStringLiteral("a"));
    QApplication::processEvents();

    bar.beginRename(QStringLiteral("a"));
    QApplication::processEvents();
    QLineEdit* editor = bar.findChild<QLineEdit*>(QStringLiteral("canvasRename"));
    CHECK(editor != nullptr);
    CHECK(editor->text() == QStringLiteral("原名"));

    QStringList renamed;
    QObject::connect(&bar, &CanvasBar::renameRequested, [&](const QString& id, const QString& name) {
        renamed.append(id + QLatin1Char(':') + name);
    });

    editor->setText(QStringLiteral("新名字"));
    QKeyEvent enter(QEvent::KeyPress, Qt::Key_Return, Qt::NoModifier);
    QApplication::sendEvent(editor, &enter);
    QApplication::processEvents();
    CHECK(renamed == QStringList{QStringLiteral("a:新名字")});

    // 空名不提交
    bar.beginRename(QStringLiteral("a"));
    editor = bar.findChild<QLineEdit*>(QStringLiteral("canvasRename"));
    CHECK(editor != nullptr);
    editor->setText(QStringLiteral("   "));
    QApplication::sendEvent(editor, &enter);
    QApplication::processEvents();
    CHECK(renamed.size() == 1);

    // Esc 取消
    bar.beginRename(QStringLiteral("a"));
    editor = bar.findChild<QLineEdit*>(QStringLiteral("canvasRename"));
    CHECK(editor != nullptr);
    editor->setText(QStringLiteral("不提交"));
    QKeyEvent esc(QEvent::KeyPress, Qt::Key_Escape, Qt::NoModifier);
    QApplication::sendEvent(editor, &esc);
    QApplication::processEvents();
    CHECK(renamed.size() == 1);
    CHECK(bar.findChild<QLineEdit*>(QStringLiteral("canvasRename")) == nullptr);
    return 0;
}

int contextMenuAndScroll() {
    CanvasBar bar;
    bar.resize(420, 28);
    bar.show();
    QVector<CanvasBar::Item> items;
    for (int i = 0; i < 12; ++i) {
        items.append({QStringLiteral("id%1").arg(i),
                      QStringLiteral("这是一个比较长的画布名称 %1").arg(i)});
    }
    bar.setCanvasItems(items, QStringLiteral("id0"));
    QApplication::processEvents();

    QToolButton* button = buttonWithText(bar, QStringLiteral("这是一个比较长的画布名称 0"));
    CHECK(button != nullptr);
    QContextMenuEvent menuEvent(QContextMenuEvent::Mouse, QPoint(5, 5), QPoint(5, 5));
    QApplication::sendEvent(button, &menuEvent);
    QApplication::processEvents();
    QMenu* menu = bar.findChild<QMenu*>();
    CHECK(menu != nullptr);
    bool hasRename = false, hasDuplicate = false, hasDelete = false;
    for (QAction* action : menu->actions()) {
        hasRename |= action->text() == QStringLiteral("重命名");
        hasDuplicate |= action->text() == QStringLiteral("复制画布");
        hasDelete |= action->text() == QStringLiteral("删除画布");
    }
    CHECK(hasRename && hasDuplicate && hasDelete);
    menu->close();
    QApplication::processEvents();

    QScrollArea* scroll = bar.findChild<QScrollArea*>(QStringLiteral("canvasScroll"));
    CHECK(scroll != nullptr);
    CHECK(scroll->horizontalScrollBar()->maximum() > 0);
    return 0;
}

// 鼠标拖动：按住画布按钮越过阈值后，按钮随指针越过其他按钮实时换位；
// 松开时只发一次目标序号，不把这次拖动当成点击激活。
int dragReorder() {
    CanvasBar bar;
    bar.resize(600, 28);
    bar.show();
    QVector<CanvasBar::Item> items;
    items.append({QStringLiteral("a"), QStringLiteral("A")});
    items.append({QStringLiteral("b"), QStringLiteral("B")});
    items.append({QStringLiteral("c"), QStringLiteral("C")});
    bar.setCanvasItems(items, QStringLiteral("b"));
    QApplication::processEvents();

    QToolButton* a = buttonWithText(bar, QStringLiteral("A"));
    QToolButton* b = buttonWithText(bar, QStringLiteral("B"));
    QToolButton* c = buttonWithText(bar, QStringLiteral("C"));
    CHECK(a && b && c);

    QStringList moved;
    int movedTo = -1;
    QObject::connect(&bar, &CanvasBar::canvasMoveRequested,
                     [&](const QString& id, int target) { moved.append(id); movedTo = target; });
    QStringList activated;
    QObject::connect(&bar, &CanvasBar::canvasActivated,
                     [&](const QString& id) { activated.append(id); });

    // 事件用全局坐标构造，目标控件的本地坐标由 Qt 事件系统换算。
    auto sendMouse = [](QWidget* target, QEvent::Type type, const QPoint& global,
                        Qt::MouseButton button, Qt::MouseButtons buttons) {
        QMouseEvent event(type, QPointF(target->mapFromGlobal(global)), QPointF(global),
                          button, buttons, Qt::NoModifier);
        QApplication::sendEvent(target, &event);
    };

    // A 拖到 C 的右侧（目标序号 2）。
    const QPoint start = a->mapToGlobal(a->rect().center());
    const QPoint cCenter = c->mapToGlobal(c->rect().center());
    const QPoint target(cCenter.x() + c->width() / 2 + 10, start.y());
    sendMouse(a, QEvent::MouseButtonPress, start, Qt::LeftButton, Qt::LeftButton);
    sendMouse(a, QEvent::MouseMove, start + QPoint(QApplication::startDragDistance() + 2, 0),
              Qt::NoButton, Qt::LeftButton);
    QApplication::processEvents();
    sendMouse(a, QEvent::MouseMove, target, Qt::NoButton, Qt::LeftButton);
    QApplication::processEvents();
    // 实时让位：松开前 B、C 已经在 A 的左边。
    CHECK(b->x() < a->x());
    CHECK(c->x() < a->x());
    CHECK(moved.isEmpty()); // 松开前不提交顺序
    sendMouse(a, QEvent::MouseButtonRelease, target, Qt::LeftButton, Qt::NoButton);
    QApplication::processEvents();
    CHECK(moved == QStringList{QStringLiteral("a")});
    CHECK(movedTo == 2);
    CHECK(activated.isEmpty()); // 拖动结束不能触发切换
    CHECK(b->x() < a->x());
    CHECK(c->x() < a->x());

    // C 从最右拖到最左（目标序号 0），顺序实时变为 C、B、A。
    moved.clear();
    movedTo = -1;
    const QPoint cStart = c->mapToGlobal(c->rect().center());
    const QPoint leftOfA(bar.mapToGlobal(QPoint(0, cStart.y())).x() + 2, cStart.y());
    sendMouse(c, QEvent::MouseButtonPress, cStart, Qt::LeftButton, Qt::LeftButton);
    sendMouse(c, QEvent::MouseMove, cStart + QPoint(-(QApplication::startDragDistance() + 2), 0),
              Qt::NoButton, Qt::LeftButton);
    QApplication::processEvents();
    sendMouse(c, QEvent::MouseMove, leftOfA, Qt::NoButton, Qt::LeftButton);
    QApplication::processEvents();
    CHECK(c->x() < a->x());
    CHECK(c->x() < b->x());
    sendMouse(c, QEvent::MouseButtonRelease, leftOfA, Qt::LeftButton, Qt::NoButton);
    QApplication::processEvents();
    CHECK(moved == QStringList{QStringLiteral("c")});
    CHECK(movedTo == 0);
    CHECK(activated.isEmpty());

    // 没超过拖动阈值就松开：只是普通点击，不重排。
    bar.setCanvasItems(items, QStringLiteral("b"));
    QApplication::processEvents();
    a = buttonWithText(bar, QStringLiteral("A"));
    CHECK(a != nullptr);
    moved.clear();
    movedTo = -1;
    activated.clear();
    const QPoint clickPos = a->mapToGlobal(a->rect().center());
    sendMouse(a, QEvent::MouseButtonPress, clickPos, Qt::LeftButton, Qt::LeftButton);
    sendMouse(a, QEvent::MouseMove, clickPos + QPoint(1, 0), Qt::NoButton, Qt::LeftButton);
    sendMouse(a, QEvent::MouseButtonRelease, clickPos + QPoint(1, 0), Qt::LeftButton, Qt::NoButton);
    QApplication::processEvents();
    CHECK(moved.isEmpty());
    CHECK(activated == QStringList{QStringLiteral("a")});
    return 0;
}

} // namespace

int main(int argc, char** argv) {
    QApplication app(argc, argv);
    if (int rc = clickSwitchAndAdd()) return rc;
    if (int rc = inlineRename()) return rc;
    if (int rc = contextMenuAndScroll()) return rc;
    if (int rc = dragReorder()) return rc;
    qInfo() << "CanvasBar tests passed";
    return 0;
}
