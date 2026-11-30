#include "update/VersionCompare.h"

#include <QStringList>

namespace leap::update {
namespace {

struct ParsedVersion {
    QList<int> core;          // 主.次.修订，缺段不补（比较时按 0 处理）
    QStringList prerelease;   // '-' 之后的标识符，无预发布时为空
    bool hasPrerelease = false;
};

bool isAllDigits(const QString& text) {
    if (text.isEmpty()) return false;
    for (const QChar& ch : text) {
        if (!ch.isDigit()) return false;
    }
    return true;
}

ParsedVersion parseVersion(const QString& raw) {
    ParsedVersion version;

    QString text = raw.trimmed();
    // 剥掉前导 v/V（'v2.17.4' 与 '2.17.4' 是同一个版本）。
    while (!text.isEmpty() && (text.at(0) == QLatin1Char('v') || text.at(0) == QLatin1Char('V'))) {
        text.remove(0, 1);
    }
    // '+' 之后的构建元数据不参与比较。
    const int plus = text.indexOf(QLatin1Char('+'));
    if (plus >= 0) {
        text = text.left(plus);
    }
    // 预发布后缀单独收走，正式版永远高于同号的预发布。
    const int dash = text.indexOf(QLatin1Char('-'));
    if (dash >= 0) {
        version.hasPrerelease = true;
        version.prerelease = text.mid(dash + 1).split(QLatin1Char('.'), Qt::SkipEmptyParts);
        text = text.left(dash);
    }

    const QStringList parts = text.split(QLatin1Char('.'), Qt::SkipEmptyParts);
    for (const QString& part : parts) {
        bool ok = false;
        const int value = part.toInt(&ok);
        // 非数字段按 0 处理：远端数据可能写 '2.17.x' 这类脏值，
        // 比较结果仍然是确定的，不会让检查流程崩掉。
        version.core.append(ok ? value : 0);
    }
    return version;
}

} // namespace

QString normalizeVersion(const QString& raw) {
    QString text = raw.trimmed();
    while (!text.isEmpty() && (text.at(0) == QLatin1Char('v') || text.at(0) == QLatin1Char('V'))) {
        text.remove(0, 1);
    }
    const int plus = text.indexOf(QLatin1Char('+'));
    if (plus >= 0) {
        text = text.left(plus);
    }
    return text;
}

int compareVersions(const QString& a, const QString& b) {
    const ParsedVersion left = parseVersion(a);
    const ParsedVersion right = parseVersion(b);

    // 1. 主.次.修订 逐段比较，缺段按 0。
    const int segmentCount = qMax(left.core.size(), right.core.size());
    for (int i = 0; i < segmentCount; ++i) {
        const int x = i < left.core.size() ? left.core.at(i) : 0;
        const int y = i < right.core.size() ? right.core.at(i) : 0;
        if (x != y) {
            return x < y ? -1 : 1;
        }
    }

    // 2. 正式版高于预发布。
    if (left.hasPrerelease != right.hasPrerelease) {
        return left.hasPrerelease ? -1 : 1;
    }
    if (!left.hasPrerelease) {
        return 0;
    }

    // 3. 两个预发布：逐标识符比较，数字标识符优先级低于字母标识符。
    const int count = qMax(left.prerelease.size(), right.prerelease.size());
    for (int i = 0; i < count; ++i) {
        const QString x = i < left.prerelease.size() ? left.prerelease.at(i) : QString();
        const QString y = i < right.prerelease.size() ? right.prerelease.at(i) : QString();

        if (x.isEmpty() || y.isEmpty()) {
            // 前置标识符都相等时，标识符更少的预发布更小。
            if (x.isEmpty() && y.isEmpty()) continue;
            return x.isEmpty() ? -1 : 1;
        }

        const bool xNumeric = isAllDigits(x);
        const bool yNumeric = isAllDigits(y);
        if (xNumeric && yNumeric) {
            const int diff = x.toInt() - y.toInt();
            if (diff != 0) return diff < 0 ? -1 : 1;
        } else if (xNumeric != yNumeric) {
            return xNumeric ? -1 : 1;
        } else {
            const int cmp = x.compare(y);
            if (cmp != 0) return cmp < 0 ? -1 : 1;
        }
    }
    return 0;
}

bool isNewer(const QString& candidate, const QString& current) {
    return compareVersions(candidate, current) > 0;
}

} // namespace leap::update
