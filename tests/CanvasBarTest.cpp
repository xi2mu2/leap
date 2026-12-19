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

} // namespace

int main(int argc, char** argv) {
    QApplication app(argc, argv);
    if (int rc = clickSwitchAndAdd()) return rc;
    if (int rc = inlineRename()) return rc;
    if (int rc = contextMenuAndScroll()) return rc;
    qInfo() << "CanvasBar tests passed";
    return 0;
}
