// 设置页「画布背景」卡片：默认 / 图片两张等大卡片二选一，下面是常驻的图片操作按钮；
// 统一开关开启前会确认；对话框取消不回退背景。
#include "../MindMapDocument.h"
#include "../MindMapSettingsDialog.h"
#include "../MindMapNode.h"
#include "../SettingsWidgets.h"

#include <QAbstractButton>
#include <QApplication>
#include <QBuffer>
#include <QDebug>
#include <QImage>
#include <QMessageBox>
#include <QPushButton>
#include <QTimer>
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
    dialog.resize(880, 700);
    dialog.show();
    QApplication::processEvents();
    dialog.setCurrentPageById(QStringLiteral("theme"));
    QApplication::processEvents();

    CHECK(dialog.findChild<QAbstractButton*>(QStringLiteral("canvasBackgroundDefault")) != nullptr);
    CHECK(dialog.findChild<QAbstractButton*>(QStringLiteral("canvasBackgroundChoose")) != nullptr);
    CHECK(dialog.findChild<QAbstractButton*>(QStringLiteral("canvasBackgroundRemove")) != nullptr);
    CHECK(dialog.findChild<QAbstractButton*>(QStringLiteral("canvasBackgroundCrop")) != nullptr);
    // 旧版重复的状态展示（预览块 + 文件名）已删除。
    CHECK(dialog.findChild<QWidget*>(QStringLiteral("canvasBackgroundPreview")) == nullptr);
    CHECK(dialog.findChild<QWidget*>(QStringLiteral("canvasBackgroundName")) == nullptr);

    auto* defaultButton = dialog.findChild<QAbstractButton*>(
        QStringLiteral("canvasBackgroundDefault"));
    auto* imageButton = dialog.findChild<QAbstractButton*>(
        QStringLiteral("canvasBackgroundChoose"));
    auto* cropButton = dialog.findChild<QAbstractButton*>(
        QStringLiteral("canvasBackgroundCrop"));
    auto* removeButton = dialog.findChild<QAbstractButton*>(
        QStringLiteral("canvasBackgroundRemove"));
    // 默认背景：默认卡片选中，图片操作常驻但禁用，不隐藏（避免布局跳动）。
    CHECK(defaultButton->isChecked());
    CHECK(!imageButton->isChecked());
    CHECK(!cropButton->isHidden());
    CHECK(!removeButton->isHidden());
    CHECK(!cropButton->isEnabled());
    CHECK(!removeButton->isEnabled());

    // 两张卡片互斥。
    CHECK(defaultButton->isCheckable() && imageButton->isCheckable());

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

QByteArray redPngBytes() {
    QImage image(8, 8, QImage::Format_ARGB32);
    image.fill(QColor(200, 40, 40));
    QByteArray bytes;
    QBuffer buffer(&bytes);
    buffer.open(QIODevice::WriteOnly);
    image.save(&buffer, "PNG");
    return bytes;
}

CanvasBackground redImageBackground() {
    CanvasBackground background;
    background.type = CanvasBackground::Type::Image;
    background.imageName = QStringLiteral("bg.png");
    background.imageFormat = QStringLiteral("png");
    background.imageData = redPngBytes();
    return background;
}

// 在即将弹出的确认框里点击指定角色的按钮（QMessageBox::Yes 的角色是 YesRole）。
bool clickMessageBoxButton(QMessageBox::ButtonRole role) {
    auto* box = qobject_cast<QMessageBox*>(QApplication::activeModalWidget());
    if (!box) return false;
    for (QAbstractButton* button : box->buttons()) {
        if (box->buttonRole(button) == role) {
            button->click();
            return true;
        }
    }
    return false;
}

// 确认框是模态的：用定时器在它的事件循环里点按钮；框还没出现时重试。
void clickMessageBoxWhenReady(QMessageBox::ButtonRole role) {
    auto* timer = new QTimer;
    QObject::connect(timer, &QTimer::timeout, [timer, role]() {
        if (clickMessageBoxButton(role)) {
            timer->stop();
            timer->deleteLater();
        }
    });
    timer->start(30);
    // 兜底：10 秒后还没点到就关掉确认框，避免测试挂死（此时断言会失败）。
    QTimer::singleShot(10000, timer, [timer]() {
        if (auto* box = qobject_cast<QMessageBox*>(QApplication::activeModalWidget())) box->reject();
        timer->stop();
        timer->deleteLater();
    });
}

// 有图片：图片卡片选中、图片操作可用；统一开关开启时若会覆盖其它画布的不同背景需确认。
int imageCardAndUnifyConfirmation() {
    MindMapDocument document = MindMapDocument::createNew();
    const QString first = document.currentCanvasId();
    const CanvasBackground red = redImageBackground();
    CHECK(document.setCanvasBackground(first, red));
    // 第二张画布是默认背景（与当前画布的图片不同），用来触发「统一会覆盖」确认。
    const QString second = document.addCanvas();
    CHECK(document.setCurrentCanvasId(first));

    std::unique_ptr<MindMapNode> root(new MindMapNode(QStringLiteral("根节点")));
    MindMapSettingsDialog dialog(root.get(), {}, {}, &document, QSize(1200, 800));

    auto* defaultButton = dialog.findChild<QAbstractButton*>(
        QStringLiteral("canvasBackgroundDefault"));
    auto* imageButton = dialog.findChild<QAbstractButton*>(
        QStringLiteral("canvasBackgroundChoose"));
    auto* cropButton = dialog.findChild<QAbstractButton*>(
        QStringLiteral("canvasBackgroundCrop"));
    auto* removeButton = dialog.findChild<QAbstractButton*>(
        QStringLiteral("canvasBackgroundRemove"));
    CHECK(defaultButton && imageButton && cropButton && removeButton);

    // 有图片：图片卡片选中，操作可用。
    CHECK(!defaultButton->isChecked());
    CHECK(imageButton->isChecked());
    CHECK(cropButton->isEnabled());
    CHECK(removeButton->isEnabled());

    // 统一开关：取消确认则不改变文档，开关回到原状态、不发信号。
    auto* toggle = dialog.findChild<ToggleSwitch*>(
        QStringLiteral("canvasBackgroundUnifiedToggle"));
    CHECK(toggle != nullptr);
    CHECK(toggle->isChecked());
    bool unified = true;
    int changed = 0;
    QObject::connect(&dialog, &MindMapSettingsDialog::backgroundUnificationChanged,
                     [&unified, &changed, &document](bool value) {
        unified = value;
        ++changed;
        // 与 MainWindow 的接线一致：开启时把当前画布背景套到所有画布。
        if (value) {
            document.applyBackgroundToAllCanvases(
                document.canvasBackground(document.currentCanvasId()));
        }
    });
    toggle->click();
    QApplication::processEvents();
    CHECK(!unified && changed == 1);
    CHECK(!document.backgroundUnified());

    // 再打开：因为第二张画布背景不同，需要确认；选「否」不生效。
    clickMessageBoxWhenReady(QMessageBox::NoRole);
    toggle->click();
    QApplication::processEvents();
    CHECK(changed == 1);
    CHECK(unified == false);
    CHECK(!document.backgroundUnified());
    CHECK(toggle->isChecked() == false);

    // 再打开并确认：生效。
    clickMessageBoxWhenReady(QMessageBox::YesRole);
    toggle->click();
    QApplication::processEvents();
    CHECK(changed == 2);
    CHECK(unified == true);
    CHECK(document.backgroundUnified());
    CHECK(document.canvasBackground(second).imageData == red.imageData);
    return 0;
}

// 默认背景按钮需要二次确认：取消不改，确认后才改为默认。
int defaultBackgroundNeedsConfirmation() {
    MindMapDocument document = MindMapDocument::createNew();
    const QString id = document.currentCanvasId();
    const CanvasBackground image = redImageBackground();
    CHECK(document.setCanvasBackground(id, image));
    std::unique_ptr<MindMapNode> root(new MindMapNode(QStringLiteral("根节点")));
    MindMapSettingsDialog dialog(root.get(), {}, {}, &document, QSize(1200, 800));

    int changes = 0;
    CanvasBackground last;
    QObject::connect(&dialog, &MindMapSettingsDialog::canvasBackgroundChanged,
                     [&](const CanvasBackground& background, bool) {
        ++changes;
        last = background;
        document.setCanvasBackground(document.currentCanvasId(), background);
    });
    auto* defaultButton = dialog.findChild<QAbstractButton*>(
        QStringLiteral("canvasBackgroundDefault"));
    CHECK(defaultButton != nullptr);

    // 第一次点击：确认框里点取消（QMessageBox::No 是 NoRole），背景保持原样。
    clickMessageBoxWhenReady(QMessageBox::NoRole);
    defaultButton->click();
    QApplication::processEvents();
    CHECK(changes == 0);
    CHECK(document.canvasBackground(id).isImage());
    CHECK(document.canvasBackground(id).imageData == image.imageData);

    // 第二次点击：确认后背景变为默认。
    clickMessageBoxWhenReady(QMessageBox::YesRole);
    defaultButton->click();
    QApplication::processEvents();
    CHECK(changes == 1);
    CHECK(!last.isImage());
    CHECK(!document.canvasBackground(id).isImage());

    // 已经是默认时再点，不再弹确认也不再发信号。
    defaultButton->click();
    QApplication::processEvents();
    CHECK(changes == 1);

    // 关闭设置窗口（取消）不会回滚已经生效的背景改动。
    dialog.reject();
    QApplication::processEvents();
    CHECK(!document.canvasBackground(id).isImage());
    return 0;
}

} // namespace

int main(int argc, char** argv) {
    QApplication app(argc, argv);
    CHECK(cardAndUnifiedToggle() == 0);
    CHECK(imageCardAndUnifyConfirmation() == 0);
    CHECK(defaultBackgroundNeedsConfirmation() == 0);
    qInfo() << "CanvasBackgroundSettingsTest passed";
    return 0;
}
