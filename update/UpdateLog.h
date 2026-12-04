#pragma once

#include <QString>

namespace leap::update {

// 联网更新模块的落盘日志。
//
// 为什么不用 qDebug：leap 是 WIN32 GUI 程序，没有控制台窗口，qDebug/qWarning
// 的输出在用户机器上直接消失。检查更新失败时界面上只有一句「检查失败」，
// 用户既没法自查，我们也拿不到现场。所以这里单独写一个文本日志。
//
// 日志不记录任何敏感信息：只有 URL、HTTP 状态码、错误原因、版本号。
// 位置：<AppData>/<组织>/<应用>/logs/update.log（Windows 下通常是
// C:/Users/<用户>/AppData/Roaming/刘羽林/leap/logs/update.log）。
void logUpdate(const QString& message);

// 日志文件的绝对路径。设置页会把这条路径显示给用户，
// 方便用户在界面上「检查失败」时自己把日志发出来。
QString updateLogFilePath();

// 清空日志（供「打开日志所在目录」之外的手动排查使用）。
void clearUpdateLog();

} // namespace leap::update
