// 画布背景在 MainWindow 中的接线：文档背景同步到视图、统一开关下新画布继承、
// 快照回滚（含脏状态），以及打开带背景的 .leap 后当前视图确实显示图片背景。
#include "../CanvasBackgroundController.h"
#include "../CanvasWorkspace.h"
#include "../MainWindow.h"
#include "../MindMapDocument.h"
#include "../MindMapView.h"

#include <QApplication>
#include <QBuffer>
#include <QDebug>
#include <QGraphicsScene>
#include <QImage>
#include <QSettings>
#include <QTemporaryDir>
#include <QGraphicsView>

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
        QCoreApplication::setOrganizationName(QStringLiteral("leap-bg-test"));
        QCoreApplication::setApplicationName(QStringLiteral("bg-test"));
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

QByteArray pngBytes(const QColor& color) {
    QImage image(8, 8, QImage::Format_ARGB32);
    image.fill(color);
    QByteArray bytes;
    QBuffer buffer(&bytes);
    buffer.open(QIODevice::WriteOnly);
    image.save(&buffer, "PNG");
    return bytes;
}

CanvasBackground imageBackground(const QColor& color) {
    CanvasBackground background;
    background.type = CanvasBackground::Type::Image;
    background.imageName = QStringLiteral("bg.png");
    background.imageFormat = QStringLiteral("png");
    background.imageData = pngBytes(color);
    return background;
}

int controllerApplyAndUnify() {
    MindMapDocument doc = MindMapDocument::createNew();
    const QString a = doc.currentCanvasId();
    const CanvasBackground red = imageBackground(QColor(200, 40, 40));
    CHECK(doc.setCanvasBackground(a, red));
    CHECK(CanvasBackgroundController::backgroundForNewCanvas(doc).imageData == red.imageData);
    doc.setBackgroundUnified(false);
    CHECK(!CanvasBackgroundController::backgroundForNewCanvas(doc).isImage());

    QGraphicsScene scene1, scene2;
    MindMapView v1(&scene1), v2(&scene2);
    CanvasBackground blue = imageBackground(QColor(40, 40, 200));
    CHECK(doc.setCanvasBackground(a, blue));
    const QVector<CanvasBackgroundController::ViewEntry> entries{{a, &v1}, {a, &v2}};
    CanvasBackgroundController::applyAll(doc, entries);
    CHECK(v1.canvasBackground().imageData == blue.imageData);
    CHECK(v2.canvasBackground().imageData == blue.imageData);
    return 0;
}

int controllerRollback() {
    MindMapDocument doc = MindMapDocument::createNew();
    const QString a = doc.currentCanvasId();
    const CanvasBackground red = imageBackground(QColor(200, 40, 40));
    CHECK(doc.setCanvasBackground(a, red));
    const QVector<CanvasBackground> snapshot = doc.canvasBackgroundsSnapshot();
    const bool unified = doc.backgroundUnified();
    const bool dirty = doc.isDirty();

    CanvasBackground blue = imageBackground(QColor(40, 40, 200));
    CHECK(doc.applyBackgroundToAllCanvases(blue));
    CHECK(doc.setBackgroundUnified(false));
    CHECK(doc.isDirty());

    CanvasBackgroundController::rollback(doc, snapshot, unified, dirty);
    CHECK(doc.canvasBackground(a).imageData == red.imageData);
    CHECK(doc.backgroundUnified() == unified);
    CHECK(doc.isDirty() == dirty);
    return 0;
}

int openDocumentShowsBackground() {
    QTemporaryDir dir;
    CHECK(dir.isValid());
    MindMapDocument doc = MindMapDocument::createNew();
    const CanvasBackground image = imageBackground(QColor(200, 40, 40));
    CHECK(doc.setCanvasBackground(doc.currentCanvasId(), image));
    const QString path = dir.filePath("bg.leap");
    QString error;
    CHECK(doc.saveToFile(path, &error));

    MainWindow window;
    CHECK(window.openFile(path));
    QApplication::processEvents();
    MindMapView* view = window.findChild<MindMapView*>();
    CHECK(view != nullptr);
    CHECK(view->canvasBackground().isImage());
    CHECK(view->canvasBackground().imageData == image.imageData);
    return 0;
}

} // namespace

int main(int argc, char** argv) {
    QApplication app(argc, argv);
    ScopedSettings scope;
    CHECK(controllerApplyAndUnify() == 0);
    CHECK(controllerRollback() == 0);
    CHECK(openDocumentShowsBackground() == 0);
    qInfo() << "CanvasBackgroundMainWindowTest passed";
    return 0;
}
