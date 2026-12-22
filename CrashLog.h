#pragma once

#include <QString>

// 崩溃现场落盘：把未捕获异常/访问冲突时的调用栈与模块信息写入日志，
// 供用户复现闪退后回传。只服务诊断，不改变正常路径的任何行为。
namespace LeapCrashLog {

// 开始前的现场准备：初始化路径、注册顶层消息处理器与（Windows）异常过滤器。
// 可在 main() 构造 QApplication 之前调用。返回日志所在目录。
QString install();

// 立刻写一条带调用栈的现场日志（供排查时手动打点）。
void writeSnapshot(const QString& reason);

}  // namespace LeapCrashLog
