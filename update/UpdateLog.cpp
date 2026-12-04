#include "update/UpdateLog.h"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QMutex>
#include <QMutexLocker>
#include <QStandardPaths>
#include <QStringConverter>
#include <QTextStream>

namespace leap::update {

namespace {

// 多线程同时写日志时用一把锁串行化，避免两行内容交错。
// 更新模块本身是单线程的（都在 GUI 线程），但下载回调也在同一线程，
// 这里加锁是为了防止将来把下载挪到工作线程时忘了这件事。
QMutex g_logMutex;

// 单条日志的最大字节数，超过就滚动一次。
constexpr qint64 kMaxLogBytes = 512 * 1024;

QString logDirectoryPath() {
    // AppDataLocation 会带上 Organization/Application，正好是
    // main.cpp 里 setOrganizationName("刘羽林") / setApplicationName("leap") 的组合。
    const QString base =
        QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    if (base.isEmpty()) {
        return QString();
    }
    return base + QStringLiteral("/logs");
}

void rollOverIfNeeded(const QString& path) {
    QFile file(path);
    if (!file.exists() || file.size() < kMaxLogBytes) {
        return;
    }
    // 只保留一代旧日志：update.log → update.log.1。
    // 更新模块的日志本来量就小，没必要做多代轮转。
    const QString backup = path + QStringLiteral(".1");
    QFile::remove(backup);
    QFile::rename(path, backup);
}

} // namespace

QString updateLogFilePath() {
    const QString dir = logDirectoryPath();
    if (dir.isEmpty()) {
        return QString();
    }
    return dir + QStringLiteral("/update.log");
}

void logUpdate(const QString& message) {
    const QString path = updateLogFilePath();
    if (path.isEmpty()) {
        return;
    }

    QMutexLocker locker(&g_logMutex);

    QDir dir;
    if (!dir.mkpath(logDirectoryPath())) {
        return;
    }
    rollOverIfNeeded(path);

    QFile file(path);
    // 用 Text 模式打开，Windows 下会写成 CRLF —— 记事本能直接看。
    if (!file.open(QIODevice::WriteOnly | QIODevice::Append | QIODevice::Text)) {
        return;
    }
    QTextStream stream(&file);
    // Qt6 没有 setCodec()（那是 Qt5 的 API），QTextStream 默认就是 UTF-8，
    // 这里显式设一遍是为了让意图明确、也不受将来默认值变化影响。
    stream.setEncoding(QStringConverter::Utf8);
    stream << QDateTime::currentDateTime().toString(Qt::ISODate) << ' ';
    stream << message << '\n';
    // 日志没有人监控，但用户可能随时打开查看；每条都 flush，
    // 免得程序崩溃时最后几条关键信息还在缓冲区里。
    stream.flush();
    file.close();
}

void clearUpdateLog() {
    const QString path = updateLogFilePath();
    if (path.isEmpty()) {
        return;
    }
    QMutexLocker locker(&g_logMutex);
    QFile::remove(path);
    QFile::remove(path + QStringLiteral(".1"));
}

} // namespace leap::update
