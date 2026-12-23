// 工具栏焦点回归：点击顶部工具栏按钮后焦点必须交回当前画布，
// 按钮本身保留 Tab 可达但不因鼠标点击获得焦点；插件侧栏按钮同理。
#include "../IconTextButton.h"
#include "../LeapHostBridge.h"
#include "../MainWindow.h"
#include "../MindMapNode.h"
#include "../MindMapView.h"

#include <QAction>
#include <QApplication>
#include <QDebug>
#include <QGraphicsScene>
#include <QLineEdit>
#include <QSettings>
#include <QTemporaryDir>
#include <QToolButton>
#include <QVBoxLayout>
#include <QUndoStack>
#include <QtTest/QTest>

#include <memory>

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
        QCoreApplication::setApplicationName(QStringLiteral("toolbar-focus-test"));
        // MainWindow::checkEULA 用固定的组织/应用名读取；测试里直接放行。
        QSettings eula(QStringLiteral("刘羽林"), QStringLiteral("leap"));
        eula.setValue(QStringLiteral("eulaAccepted"), true);
        eula.sync();
        QSettings settings;
        settings.setValue(QStringLiteral("themeMode"), QStringLiteral("light"));
        settings.setValue(QStringLiteral("pluginSidebarVisible"), false);
        settings.setValue(QStringLiteral("autoEditOnSelect"), false);
        settings.sync();
    }

    ~ScopedSettings() {
        QCoreApplication::setOrganizationName(oldOrg);
        QCoreApplication::setApplicationName(oldApp);
        QSettings::setDefaultFormat(oldFormat);
    }
};

MindMapNode* rootOf(QGraphicsScene* scene) {
    for (QGraphicsItem* item : scene->items()) {
        if (auto* node = dynamic_cast<MindMapNode*>(item)) {
            if (!node->parentNode()) return node;
        }
    }
    return nullptr;
}

int nodeCount(QGraphicsScene* scene) {
    int count = 0;
    for (QGraphicsItem* item : scene->items()) {
        if (dynamic_cast<MindMapNode*>(item)) ++count;
    }
    return count;
}

IconTextButton* buttonWithText(MainWindow& window, const QString& text) {
    for (IconTextButton* button : window.findChildren<IconTextButton*>()) {
        if (button->text() == text) return button;
    }
    return nullptr;
}

bool focusIsCanvas(QWidget* view) {
    QWidget* focused = QApplication::focusWidget();
    return focused && (focused == view || view->isAncestorOf(focused));
}

// 点击“子节点”后：新节点已创建，焦点回到画布，空格进入新节点编辑。
int toolbarClickReturnsFocusToCanvas() {
    MainWindow window;
    window.resize(900, 640);
    window.show();
    window.activateWindow();
    QApplication::processEvents();

    MindMapView* view = window.findChild<MindMapView*>();
    CHECK(view != nullptr);
    CHECK(view->scene() != nullptr);
    MindMapNode* root = rootOf(view->scene());
    CHECK(root != nullptr);

    view->clearNodeSelection();
    root->setNodeSelected(true);
    view->setFocus();
    QApplication::processEvents();
    CHECK(QApplication::focusWidget() == view);

    IconTextButton* childBtn = buttonWithText(window, QStringLiteral("子节点"));
    CHECK(childBtn != nullptr);
    CHECK(childBtn->focusPolicy() == Qt::TabFocus);

    const int before = nodeCount(view->scene());
    QTest::mouseClick(childBtn, Qt::LeftButton);
    QApplication::processEvents();
    CHECK(nodeCount(view->scene()) == before + 1);
    CHECK(QApplication::focusWidget() != childBtn);
    CHECK(!childBtn->hasFocus());
    CHECK(focusIsCanvas(view));

    // 选中态下按空格应进入节点编辑，而不是再次触发工具栏按钮。
    const int afterChild = nodeCount(view->scene());
    QTest::keyClick(view, Qt::Key_Space);
    QApplication::processEvents();
    CHECK(nodeCount(view->scene()) == afterChild);  // 空格不新建节点
    MindMapNode* editing = MindMapNode::findEditingNode(view->scene());
    CHECK(editing != nullptr && editing->isEditing());

    editing->cancelEdit();
    view->clearNodeSelection();
    root->setNodeSelected(true);
    view->setFocus();
    QApplication::processEvents();

    // Enter 在画布上新增同级节点；按钮此时无焦点，键没有被按钮吞掉。
    MindMapNode* firstChild = root->childNodes().isEmpty() ? nullptr : root->childNodes().at(0);
    CHECK(firstChild != nullptr);
    view->clearNodeSelection();
    firstChild->setNodeSelected(true);
    view->setFocus();
    QApplication::processEvents();
    const int beforeEnter = nodeCount(view->scene());
    QTest::keyClick(view, Qt::Key_Return);
    QApplication::processEvents();
    CHECK(nodeCount(view->scene()) == beforeEnter + 1);
    CHECK(focusIsCanvas(view));
    return 0;
}

// 节点编辑中点击工具栏按钮不应把编辑输入焦点永久留在按钮上；
// 如果操作保留了编辑态，焦点应回到编辑文本。
int editFocusKeptOnText() {
    MainWindow window;
    window.resize(900, 640);
    window.show();
    window.activateWindow();
    QApplication::processEvents();

    MindMapView* view = window.findChild<MindMapView*>();
    CHECK(view != nullptr && view->scene() != nullptr);
    MindMapNode* root = rootOf(view->scene());
    CHECK(root != nullptr);
    view->clearNodeSelection();
    root->setNodeSelected(true);
    view->setFocus();
    QApplication::processEvents();
    root->startEdit();
    QApplication::processEvents();
    CHECK(root->isEditing());
    CHECK(MindMapNode::findEditingNode(view->scene()) == root);

    // TabFocus 按钮用鼠标点击不会把焦点从文本编辑框拿走。
    IconTextButton* childBtn = buttonWithText(window, QStringLiteral("子节点"));
    CHECK(childBtn != nullptr);
    QTest::mouseClick(childBtn, Qt::LeftButton);
    QApplication::processEvents();
    CHECK(QApplication::focusWidget() != childBtn);
    CHECK(!childBtn->hasFocus());
    // 该操作会结束当前编辑并新建节点；焦点回到画布即可继续操作。
    CHECK(focusIsCanvas(view));

    MindMapNode* editing = MindMapNode::findEditingNode(view->scene());
    if (editing) editing->cancelEdit();
    return 0;
}

// 插件侧栏按钮：动作完成后焦点回到桥当前画布；
// 桥的 restoreCanvasFocus 不抢对话框/菜单等顶层窗口的焦点。
int pluginButtonReturnsFocus() {
    QWidget window;
    auto* windowLayout = new QVBoxLayout(&window);
    QLineEdit* editor = new QLineEdit(&window);
    QWidget container;
    auto* containerLayout = new QVBoxLayout(&container);
    containerLayout->setContentsMargins(0, 0, 0, 0);
    QGraphicsScene scene;
    scene.setSceneRect(-1000, -1000, 2000, 2000);
    std::unique_ptr<MindMapNode> root(new MindMapNode(QStringLiteral("root")));
    scene.addItem(root.get());
    MindMapView view(&scene);
    QUndoStack undoStack;

    windowLayout->addWidget(editor);
    windowLayout->addWidget(&container);
    windowLayout->addWidget(&view);
    window.resize(700, 500);
    window.show();
    window.activateWindow();
    QApplication::processEvents();

    LeapHostBridge bridge(&window, &container, nullptr, &scene, &undoStack, &view);
    bridge.setCurrentPlugin(QStringLiteral("dir"), QStringLiteral("test"), QStringLiteral("测试"));
    LeapToolbarButtonSpec spec;
    spec.text = QStringLiteral("测试按钮");
    QAction* action = bridge.addToolbarButton(spec);
    CHECK(action != nullptr);

    int triggered = 0;
    QObject::connect(action, &QAction::triggered, [&triggered]() { ++triggered; });

    editor->setFocus();
    QApplication::processEvents();
    CHECK(QApplication::focusWidget() == editor);

    auto* button = container.findChild<IconTextButton*>();
    CHECK(button != nullptr);
    CHECK(button->focusPolicy() == Qt::TabFocus);
    QTest::mouseClick(button, Qt::LeftButton);
    QApplication::processEvents();
    QApplication::processEvents();
    CHECK(triggered == 1);
    CHECK(QApplication::focusWidget() == &view);
    CHECK(!button->hasFocus());
    return 0;
}

} // namespace

int main(int argc, char** argv) {
    QApplication app(argc, argv);
    ScopedSettings scope;
    CHECK(toolbarClickReturnsFocusToCanvas() == 0);
    CHECK(editFocusKeptOnText() == 0);
    CHECK(pluginButtonReturnsFocus() == 0);
    qInfo() << "ToolbarFocusTest passed";
    return 0;
}
