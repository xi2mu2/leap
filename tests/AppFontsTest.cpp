#include "../AppFonts.h"
#include <QApplication>
#include <QDebug>
#include <QFile>
#include <QFontDatabase>

#define CHECK(condition) do { if (!(condition)) { qCritical() << "Failed:" << #condition; return 1; } } while (false)

int main(int argc, char** argv) {
    QApplication app(argc, argv);
    CHECK(AppFonts::loadBundledFonts());

    const QStringList families = QFontDatabase::families();
    CHECK(families.contains(QStringLiteral("JiangChengYuanTi")));
    const QStringList styles = QFontDatabase::styles(QStringLiteral("JiangChengYuanTi"));
    CHECK(styles.contains(QStringLiteral("400W")));
    CHECK(styles.contains(QStringLiteral("700W")));

    // 两个字体和许可都在 qrc 里，不依赖系统安装目录。
    CHECK(QFile(QStringLiteral(":/fonts/JiangChengYuanTi-400.ttf")).size() > 5 * 1024 * 1024);
    CHECK(QFile(QStringLiteral(":/fonts/JiangChengYuanTi-700.ttf")).size() > 5 * 1024 * 1024);
    QFile license(QStringLiteral(":/fonts/OFL.txt"));
    CHECK(license.open(QIODevice::ReadOnly));
    CHECK(license.readAll().contains("SIL OPEN FONT LICENSE"));

    // 加载失败时不应该崩溃；不存在的资源返回 -1，字体族回退到系统字体由 Qt 处理。
    CHECK(QFontDatabase::addApplicationFont(QStringLiteral(":/fonts/does-not-exist.ttf")) == -1);
    qInfo() << "App font checks passed";
    return 0;
}
