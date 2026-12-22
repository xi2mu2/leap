// 专注模式：入口按钮进入全屏并隐藏工具栏/状态栏/侧边栏，右下角退出按钮和 ESC 退出；
// 节点编辑中 ESC 不结束编辑；专注模式下连线模式的 ESC 先取消连线。
#include "../MainWindow.h"
#include "../FocusExitButton.h"
#include "../MindMapNode.h"
#include "../MindMapView.h"

#include <QApplication>
#include <QDebug>
#include <QFrame>
#include <QGraphicsItem>
#include <QGraphicsScene>
#include <QKeyEvent>
#include <QSettings>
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

struct ScopedSettings {
    QString oldOrg = QCoreApplication::organizationName();
    QString oldApp = QCoreApplication::applicationName();
    QSettings::Format oldFormat = QSettings::defaultFormat();
    QTemporaryDir dir;

    ScopedSettings() {
        QSettings::setDefaultFormat(QSettings::IniFormat);
        QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, dir.path());
        QCoreApplication::setOrganizationName(QStringLiteral("leap-focus-test"));
        QCoreApplication::setApplicationName(QStringLiteral("focus-test"));
        // MainWindow::checkEULA 用固定的组织/应用名读取；测试里直接放行。
        QSettings eula(QStringLiteral("刘羽林"), QStringLiteral("leap"));
        eula.setValue(QStringLiteral("eulaAccepted"), true);
        eula.sync();
        QSettings settings;
        settings.setValue(QStringLiteral("themeMode"), QStringLiteral("light"));
        settings.setValue(QStringLiteral("pluginSidebarVisible"), false);
        settings.sync();
    }

    ~ScopedSettings() {
        QCoreApplication::setOrganizationName(oldOrg);
        QCoreApplication::setApplicationName(oldApp);
        QSettings::setDefaultFormat(oldFormat);
    }
};

MindMapNode* rootOf(QGraphicsScene* scene) {
    if (!scene) return nullptr;
    for (QGraphicsItem* item : scene->items()) {
        if (auto* node = dynamic_cast<MindMapNode*>(item)) {
            if (!node->parentNode()) return node;
        }
    }
    return nullptr;
}

QToolButton* focusEntryButton(MainWindow& window) {
    return window.findChild<QToolButton*>(QStringLiteral("statusFocus"));
}

FocusExitButton* focusExitButton(MainWindow& window) {
    return window.findChild<FocusExitButton*>(QStringLiteral("focusExit"));
}

void sendEscape(QWidget* target) {
    QKeyEvent esc(QEvent::KeyPress, Qt::Key_Escape, Qt::NoModifier);
    QApplication::sendEvent(target, &esc);
    QApplication::processEvents();
}

int enterAndExitViaButton() {
    MainWindow window;
    window.resize(900, 640);
    window.show();
    QApplication::processEvents();

    QToolButton* entry = focusEntryButton(window);
    CHECK(entry != nullptr);
    CHECK(entry->text() == QStringLiteral("专注模式"));
    CHECK(entry->isVisible());
    FocusExitButton* exitButton = focusExitButton(window);
    CHECK(exitButton != nullptr);
    CHECK(!exitButton->isVisible());

    QFrame* toolbar = window.findChild<QFrame*>(QStringLiteral("commandBar"));
    QFrame* statusBar = window.findChild<QFrame*>(QStringLiteral("statusBar"));
    CHECK(toolbar != nullptr);
    CHECK(statusBar != nullptr);
    CHECK(toolbar->isVisible());
    CHECK(statusBar->isVisible());

    entry->click();
    QApplication::processEvents();
    CHECK(window.isFullScreen());
    CHECK(!toolbar->isVisible());
    CHECK(!statusBar->isVisible());
    CHECK(exitButton->isVisible());
    // 退出按钮位于窗口右下角附近。
    const QRect buttonRect(exitButton->mapTo(&window, QPoint(0, 0)), exitButton->size());
    CHECK(buttonRect.right() <= window.width());
    CHECK(buttonRect.bottom() <= window.height());
    CHECK(buttonRect.right() > window.width() - 160);
    CHECK(buttonRect.bottom() > window.height() - 140);

    exitButton->click();
    QApplication::processEvents();
    CHECK(!window.isFullScreen());
    CHECK(toolbar->isVisible());
    CHECK(statusBar->isVisible());
    CHECK(!exitButton->isVisible());
    return 0;
}

int enterAndExitViaEscape() {
    MainWindow window;
    window.resize(900, 640);
    window.show();
    QApplication::processEvents();

    QToolButton* entry = focusEntryButton(window);
    CHECK(entry != nullptr);
    entry->click();
    QApplication::processEvents();
    CHECK(window.isFullScreen());

    MindMapView* view = window.findChild<MindMapView*>();
    CHECK(view != nullptr);

    // 节点编辑中按 ESC：退出专注模式，但节点仍留在编辑态；Enter 结束编辑。
    MindMapNode* root = rootOf(view->scene());
    CHECK(root != nullptr);
    root->setNodeSelected(true);
    root->startEdit();
    QApplication::processEvents();
    CHECK(root->isEditing());
    sendEscape(view);
    CHECK(!window.isFullScreen());
    CHECK(root->isEditing());
    QKeyEvent enter(QEvent::KeyPress, Qt::Key_Return, Qt::NoModifier);
    QApplication::sendEvent(view, &enter);
    QApplication::processEvents();
    CHECK(!root->isEditing());

    // 再次进入；连线模式中的 ESC 只取消连线，第二次 ESC 才退出专注模式。
    entry->click();
    QApplication::processEvents();
    CHECK(window.isFullScreen());
    view->startLinkMode(root);
    QApplication::processEvents();
    CHECK(view->isInLinkMode());
    sendEscape(view);
    CHECK(!view->isInLinkMode());
    CHECK(window.isFullScreen());
    sendEscape(view);
    CHECK(!window.isFullScreen());
    return 0;
}

} // namespace

int main(int argc, char** argv) {
    QApplication app(argc, argv);
    ScopedSettings scope;
    CHECK(enterAndExitViaButton() == 0);
    CHECK(enterAndExitViaEscape() == 0);
    qInfo() << "FocusModeTest passed";
    return 0;
}
