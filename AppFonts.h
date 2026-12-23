#pragma once

// 应用内字体：从 qrc 注册随包内置的字体，不写入系统字体目录或注册表。
class AppFonts {
public:
    // 必须在 QApplication 构造完成后调用（QFontDatabase 依赖 GUI 应用）。
    // 重复调用安全；返回是否两个字体文件都注册成功。
    static bool loadBundledFonts();
};
