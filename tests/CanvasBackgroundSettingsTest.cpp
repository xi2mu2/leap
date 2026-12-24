// 设置页「画布背景」卡片：默认缩略图/选择图片/移除/统一开关存在，
// 统一开关读取文档并在切换时发出信号。
#include "../MindMapDocument.h"
#include "../MindMapSettingsDialog.h"
#include "../MindMapNode.h"
#include "../SettingsWidgets.h"

#include <QApplication>
#include <QDebug>
#include <QToolButton>
#include <memory>

#define CHECK(condition)                                                       \
    do {                                                                       \
        if (!(condition)) {                                                    \
            qCritical() << "Failed at" << __LINE__ << #condition;              \
            return 1;                                                          \
        }                                                                      \
    } while (false)

namespace {

int cardAndUnifiedToggle() {
    MindMapDocument document = MindMapDocument::createNew();
    std::unique_ptr<MindMapNode> root(new MindMapNode(QStringLiteral("根节点")));
    MindMapSettingsDialog dialog(root.get(), {}, {}, &document, QSize(1200, 800));

    CHECK(dialog.findChild<QToolButton*>(QStringLiteral("canvasBackgroundDefault")) != nullptr);
    CHECK(dialog.findChild<QToolButton*>(QStringLiteral("canvasBackgroundChoose")) != nullptr);
    CHECK(dialog.findChild<QToolButton*>(QStringLiteral("canvasBackgroundRemove")) != nullptr);
    auto* toggle = dialog.findChild<ToggleSwitch*>(
        QStringLiteral("canvasBackgroundUnifiedToggle"));
    CHECK(toggle != nullptr);
    CHECK(toggle->isChecked()); // 文档默认统一开启

    bool unified = true;
    int changed = 0;
    QObject::connect(&dialog, &MindMapSettingsDialog::backgroundUnificationChanged,
                     [&unified, &changed](bool value) { unified = value; ++changed; });
    toggle->click();
    QApplication::processEvents();
    CHECK(!unified);
    CHECK(changed == 1);
    CHECK(!document.backgroundUnified());
    return 0;
}

} // namespace

int main(int argc, char** argv) {
    QApplication app(argc, argv);
    CHECK(cardAndUnifiedToggle() == 0);
    qInfo() << "CanvasBackgroundSettingsTest passed";
    return 0;
}
