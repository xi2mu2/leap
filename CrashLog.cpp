#include "CrashLog.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QMutex>
#include <QMutexLocker>
#include <QStandardPaths>
#include <QStringConverter>
#include <QStringList>
#include <QTextStream>

#ifdef Q_OS_WIN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <dbghelp.h>
#endif

namespace {

QMutex& logMutex() {
    static QMutex mutex;
    return mutex;
}

QString& cachedLogPath() {
    static QString path;
    return path;
}

// 崩溃处理路径里不能再依赖 QStandardPaths/QDir（可能涉及 Qt 内部锁或分配器）。
// install() 时把日志路径算好并建好目录，这里只做字符串拷贝。
QString crashLogPath() {
    if (cachedLogPath().isEmpty()) {
        const QString base = QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation);
        QDir().mkpath(base + QStringLiteral("/logs"));
        cachedLogPath() = base + QStringLiteral("/logs/crash.log");
    }
    return cachedLogPath();
}

void appendLogBlock(const QString& text, bool nonBlocking = false) {
    // 异常过滤器有可能在主线程正持锁写日志时再次进入；此时宁可丢这一条，
    // 也不能在崩溃处理路径里死等锁。
    if (nonBlocking) {
        if (!logMutex().tryLock()) return;
    } else {
        logMutex().lock();
    }
    QFile file(crashLogPath());
    if (file.open(QIODevice::WriteOnly | QIODevice::Append | QIODevice::Text)) {
        QTextStream stream(&file);
        stream.setEncoding(QStringConverter::Utf8);
        stream << text;
        stream.flush();
    }
    logMutex().unlock();
}

#ifdef Q_OS_WIN
// 把 CONTEXT 里的调用栈用 DbgHelp 符号化。模块名 + 偏移即使没有 pdb 也可用，
// 有符号时还能给出函数名与行号。供未处理异常与主动快照两条路径共用。
QString formatStackFromContext(CONTEXT* ctx) {
    QStringList lines;
    if (!ctx) return QStringLiteral("  (无上下文)\n");

    const HANDLE process = GetCurrentProcess();
    SymInitialize(process, nullptr, TRUE);

    STACKFRAME64 frame = {};
    frame.AddrPC.Offset = ctx->Rip;
    frame.AddrPC.Mode = AddrModeFlat;
    frame.AddrFrame.Offset = ctx->Rbp;
    frame.AddrFrame.Mode = AddrModeFlat;
    frame.AddrStack.Offset = ctx->Rsp;
    frame.AddrStack.Mode = AddrModeFlat;

    constexpr int kMaxFrames = 64;
    for (int i = 0; i < kMaxFrames; ++i) {
        if (!StackWalk64(IMAGE_FILE_MACHINE_AMD64, process, GetCurrentThread(), &frame,
                         ctx, nullptr, SymFunctionTableAccess64, SymGetModuleBase64, nullptr)) {
            break;
        }
        if (frame.AddrPC.Offset == 0) break;

        QString module = QStringLiteral("?");
        QString symbol = QStringLiteral("?");
        const DWORD64 moduleBase = SymGetModuleBase64(process, frame.AddrPC.Offset);
        if (moduleBase) {
            wchar_t moduleName[MAX_PATH] = {};
            if (GetModuleFileNameW(reinterpret_cast<HMODULE>(moduleBase), moduleName, MAX_PATH)) {
                module = QString::fromWCharArray(moduleName);
                const int slash = module.lastIndexOf('\\');
                if (slash >= 0) module = module.mid(slash + 1);
            }
        }

        char buffer[sizeof(SYMBOL_INFO) + MAX_SYM_NAME * sizeof(TCHAR)] = {};
        auto* symbolInfo = reinterpret_cast<SYMBOL_INFO*>(buffer);
        symbolInfo->SizeOfStruct = sizeof(SYMBOL_INFO);
        symbolInfo->MaxNameLen = MAX_SYM_NAME;
        DWORD64 displacement = 0;
        if (SymFromAddr(process, frame.AddrPC.Offset, &displacement, symbolInfo)) {
            symbol = QString::fromUtf8(symbolInfo->Name);
            IMAGEHLP_LINE64 line = {};
            line.SizeOfStruct = sizeof(IMAGEHLP_LINE64);
            DWORD lineDisplacement = 0;
            if (SymGetLineFromAddr64(process, frame.AddrPC.Offset, &lineDisplacement, &line)) {
                symbol += QStringLiteral(" (%1:%2)")
                              .arg(QString::fromLocal8Bit(line.FileName))
                              .arg(line.LineNumber);
            }
        }

        lines << QStringLiteral("  #%1 %2!%3+0x%4  [0x%5]")
                     .arg(i)
                     .arg(module)
                     .arg(symbol)
                     .arg(frame.AddrPC.Offset - moduleBase, 0, 16)
                     .arg(frame.AddrPC.Offset, 0, 16);
    }

    SymCleanup(process);
    if (lines.isEmpty()) return QStringLiteral("  (栈不可用)\n");
    return lines.join('\n') + QStringLiteral("\n");
}

QString formatExceptionContext(EXCEPTION_POINTERS* info) {
    QString out;
    out += QStringLiteral("异常代码: 0x%1\n")
               .arg(static_cast<quint32>(info->ExceptionRecord->ExceptionCode), 8, 16, QChar('0'));
    out += QStringLiteral("异常地址: 0x%1\n")
               .arg(reinterpret_cast<quintptr>(info->ExceptionRecord->ExceptionAddress), 0, 16, QChar('0'));

    // 异常地址所在的模块，方便一眼看出是主程序还是 Qt/运行库。
    if (info->ExceptionRecord->ExceptionAddress) {
        HMODULE module = nullptr;
        if (GetModuleHandleExW(
                GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS |
                    GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                reinterpret_cast<LPCWSTR>(info->ExceptionRecord->ExceptionAddress), &module)) {
            wchar_t path[MAX_PATH] = {};
            if (GetModuleFileNameW(module, path, MAX_PATH)) {
                out += QStringLiteral("异常模块: %1\n").arg(QString::fromWCharArray(path));
            }
        }
    }

    out += QStringLiteral("异常发生时线程及调用栈:\n");
    out += formatStackFromContext(info->ContextRecord);
    return out;
}

LONG WINAPI unhandledExceptionFilter(EXCEPTION_POINTERS* info) {
    const QString body = QStringLiteral("===== 未处理异常 %1 =====\n%2\n")
                             .arg(QDateTime::currentDateTime().toString(Qt::ISODate),
                                  formatExceptionContext(info));
    // 崩溃处理期间不做 Qt 事件循环相关操作，直接落盘。
    appendLogBlock(body, true);
    return EXCEPTION_EXECUTE_HANDLER;
}
#endif

void messageHandler(QtMsgType type, const QMessageLogContext& context, const QString& message) {
    Q_UNUSED(context)
    QString level;
    switch (type) {
    case QtDebugMsg: level = QStringLiteral("DEBUG"); break;
    case QtInfoMsg: level = QStringLiteral("INFO"); break;
    case QtWarningMsg: level = QStringLiteral("WARNING"); break;
    case QtCriticalMsg: level = QStringLiteral("CRITICAL"); break;
    case QtFatalMsg: level = QStringLiteral("FATAL"); break;
    }
    const QString line = QStringLiteral("%1 [%2] %3\n")
                             .arg(QDateTime::currentDateTime().toString(Qt::ISODate),
                                  level, message);
    appendLogBlock(line);
    if (type == QtFatalMsg) {
        LeapCrashLog::writeSnapshot(QStringLiteral("QtFatalMsg: ") + message);
    }
    // 保留控制台输出，便于调试。
    fprintf(stderr, "%s", line.toLocal8Bit().constData());
}

}  // namespace

namespace LeapCrashLog {

QString install() {
    qInstallMessageHandler(messageHandler);
#ifdef Q_OS_WIN
    SetUnhandledExceptionFilter(unhandledExceptionFilter);
#endif
    const QString dir = crashLogPath();
    appendLogBlock(QStringLiteral("===== leap 启动 %1 =====\n日志文件: %2\n")
                       .arg(QDateTime::currentDateTime().toString(Qt::ISODate), dir));
    return dir;
}

void writeSnapshot(const QString& reason) {
    QString body = QStringLiteral("===== 现场快照 %1 =====\n原因: %2\n")
                       .arg(QDateTime::currentDateTime().toString(Qt::ISODate), reason);
#ifdef Q_OS_WIN
    CONTEXT ctx = {};
    RtlCaptureContext(&ctx);
    body += formatStackFromContext(&ctx);
#endif
    body += QStringLiteral("\n");
    appendLogBlock(body);
}

}  // namespace LeapCrashLog
