#pragma once

#include <QString>

namespace leap::update {

// 版本号比较：返回 -1 / 0 / 1，语义与 strcmp 一致（a < b 返回 -1）。
//
// 规则（与 VERSION.txt 的约定保持一致）：
//   1. 允许前导 'v' / 'V'，比较前会剥掉；
//   2. '+' 之后的构建元数据不参与比较（2.17.4+abc 与 2.17.4 相等）；
//   3. '主.次.修订' 逐段按整数比较，缺段按 0（2.17 == 2.17.0）；
//   4. 带预发布后缀（'-rc1'）的版本低于同号正式版（2.17.4-rc1 < 2.17.4）；
//      两个预发布之间按 SemVer 的标识符规则比较（数字标识符 < 字母标识符）。
//
// 输入非法（空串、全是非数字段）时按 0 处理，不抛异常、不崩溃——
// 检查更新面对的是远端数据，任何输入都必须给出确定结果。
int compareVersions(const QString& a, const QString& b);

// candidate 是否严格高于 current（即"有新版本"）。相等或更低都返回 false。
bool isNewer(const QString& candidate, const QString& current);

// 把任意写法收敛成干净的比较用串：去前导 v/V、去构建元数据，保留预发布后缀。
// 比较、展示、落盘都走这个函数，避免各处剥前缀的写法不一致。
QString normalizeVersion(const QString& raw);

} // namespace leap::update
