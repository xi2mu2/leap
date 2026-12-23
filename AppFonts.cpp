#include "AppFonts.h"

#include <QFontDatabase>
#include <QStringList>
#include <QDebug>

bool AppFonts::loadBundledFonts() {
    // 函数内静态：第一次调用时（QApplication 已存在）才注册字体，不能放进
    // 文件级静态初始化，否则会在 QApplication 构造之前触碰 QFontDatabase。
    static const bool loaded = []() {
        const QStringList resources = {
            QStringLiteral(":/fonts/JiangChengYuanTi-400.ttf"),
            QStringLiteral(":/fonts/JiangChengYuanTi-700.ttf"),
        };
        bool allLoaded = true;
        for (const QString& path : resources) {
            const int id = QFontDatabase::addApplicationFont(path);
            if (id < 0) {
                qWarning() << "无法加载内置字体" << path;
                allLoaded = false;
            } else if (!QFontDatabase::applicationFontFamilies(id).contains(
                           QStringLiteral("JiangChengYuanTi"))) {
                qWarning() << "内置字体字体族不符合预期" << path;
                allLoaded = false;
            }
        }
        return allLoaded;
    }();
    return loaded;
}
