// 版本号比较的回归测试。
//
// 检查更新的全部判定都建立在 compareVersions / isNewer 这两个函数上：
// 判错一次，要么"永远提示有新版本"（把远端清单判成更新），
// 要么"有新版本却提示已是最新"（把高版本判成等价）。
// 这里把容易写错的边界逐条钉死，避免以后改比较逻辑时悄悄破坏。

#include "update/VersionCompare.h"

#include <QDebug>
#include <QString>

#define CHECK(condition) \
    do { if (!(condition)) { qCritical() << "Failed:" << #condition; return 1; } } while (false)


namespace {

using leap::update::compareVersions;
using leap::update::isNewer;
using leap::update::normalizeVersion;

// 比较结果必须是 -1 / 0 / 1 三者之一，不允许出现别的值。
int expectOrder(const QString& a, const QString& b, int expected) {
    const int actual = compareVersions(a, b);
    if (actual != expected) {
        qCritical() << "Failed: compareVersions(" << a << ", " << b << ") =" << actual
                    << "expected" << expected;
        return 1;
    }
    return 0;
}

} // namespace

static int run() {
    // ---- normalizeVersion ----
    CHECK(normalizeVersion(QStringLiteral("v2.17.4")) == QStringLiteral("2.17.4"));
    CHECK(normalizeVersion(QStringLiteral("V2.17.4")) == QStringLiteral("2.17.4"));
    CHECK(normalizeVersion(QStringLiteral("  v2.17.4  ")) == QStringLiteral("2.17.4"));
    // 构建元数据要剥掉，但保留预发布后缀（预发布参与比较）。
    CHECK(normalizeVersion(QStringLiteral("2.17.4+build7")) == QStringLiteral("2.17.4"));
    CHECK(normalizeVersion(QStringLiteral("2.17.4-rc1")) == QStringLiteral("2.17.4-rc1"));
    CHECK(normalizeVersion(QString()).isEmpty());

    // ---- 基本相等 ----
    CHECK(compareVersions(QStringLiteral("2.17.4"), QStringLiteral("2.17.4")) == 0);
    // 前导 v 不改变版本。
    CHECK(compareVersions(QStringLiteral("2.17.4"), QStringLiteral("v2.17.4")) == 0);
    // 缺段按 0。
    CHECK(compareVersions(QStringLiteral("2.17"), QStringLiteral("2.17.0")) == 0);
    CHECK(compareVersions(QStringLiteral("2.17.4"), QStringLiteral("2.17.4.0")) == 0);
    // 构建元数据不参与比较。
    CHECK(compareVersions(QStringLiteral("2.17.4+abc"), QStringLiteral("2.17.4")) == 0);

    // ---- 逐段比较（数字段，不是字符串段：2.17.10 > 2.17.4）----
    CHECK(compareVersions(QStringLiteral("2.17.10"), QStringLiteral("2.17.4")) > 0);
    CHECK(compareVersions(QStringLiteral("2.17.4"), QStringLiteral("2.17.10")) < 0);
    CHECK(compareVersions(QStringLiteral("3.0.0"), QStringLiteral("2.9.9")) > 0);
    CHECK(compareVersions(QStringLiteral("2.2.0"), QStringLiteral("2.1.99")) > 0);

    // ---- 预发布 ----
    // 同号的预发布低于正式版。
    CHECK(compareVersions(QStringLiteral("2.17.4-rc1"), QStringLiteral("2.17.4")) < 0);
    CHECK(compareVersions(QStringLiteral("2.17.4"), QStringLiteral("2.17.4-rc1")) > 0);
    CHECK(compareVersions(QStringLiteral("2.17.4-rc1"), QStringLiteral("2.17.4-rc1")) == 0);
    // 预发布之间按标识符比较：rc1 < rc2。
    CHECK(compareVersions(QStringLiteral("2.17.4-rc1"), QStringLiteral("2.17.4-rc2")) < 0);

    // ---- 脏输入必须给出确定结果，不能崩 ----
    CHECK(compareVersions(QStringLiteral("2.17.x"), QStringLiteral("2.17.0")) == 0);
    CHECK(compareVersions(QString(), QStringLiteral("2.17.4")) < 0);
    CHECK(compareVersions(QStringLiteral("2.17.4"), QString()) > 0);
    CHECK(compareVersions(QString(), QString()) == 0);

    // ---- 顺序性（自洽性）：只比数字段时 a<b 与 b<a 必须相反 ----
    if (expectOrder(QStringLiteral("2.17.4"), QStringLiteral("2.17.5"), -1) != 0) return 1;
    if (expectOrder(QStringLiteral("2.17.5"), QStringLiteral("2.17.4"), 1) != 0) return 1;
    if (expectOrder(QStringLiteral("2.17.4"), QStringLiteral("2.17.4"), 0) != 0) return 1;

    // ---- isNewer 语义："有新版本"必须严格大于 ----
    CHECK(isNewer(QStringLiteral("2.17.5"), QStringLiteral("2.17.4")));
    CHECK(!isNewer(QStringLiteral("2.17.4"), QStringLiteral("2.17.4")));
    CHECK(!isNewer(QStringLiteral("2.17.4"), QStringLiteral("2.17.5")));
    CHECK(!isNewer(QString(), QStringLiteral("2.17.4")));

    // ---- 与本项目真实版本号走一遍：远端高于当前时判有更新 ----
    CHECK(isNewer(QStringLiteral("2.17.4"), QStringLiteral("2.17.3")));
    CHECK(!isNewer(QStringLiteral("2.17.3"), QStringLiteral("2.17.4")));

    qInfo() << "version compare tests passed";
    return 0;
}

int main() { return run(); }
