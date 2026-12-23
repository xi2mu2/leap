#include <QApplication>
#include <QIcon>
#include <QStringList>
#include <QSettings>
#include <QTimer>
#include <functional>
#include "MainWindow.h"
#include "StartupDialog.h"
#include "LeapVersion.h"
#include "CrashLog.h"
#include "AppFonts.h"

int main(int argc, char *argv[]) {
    // 【关键】在 QApplication 构造前保存原始命令行参数，
    // 避免 Qt 消费掉部分参数后导致文件路径丢失
    QStringList rawArgs;
    for (int i = 1; i < argc; ++i) {
        rawArgs.append(QString::fromLocal8Bit(argv[i]));
    }

    // QWindowKit 的无边框模式要求：必须在创建任何 QWidget 之前关闭原生兄弟控件。
    // 该属性必须在 QApplication 构造前设置，因此即使当前选择系统标题栏也统一开启；
    // 是否真正使用无边框窗口由设置项 framelessWindow 在启动时决定。
    QCoreApplication::setAttribute(Qt::AA_DontCreateNativeWidgetSiblings);

    // 统一 QSettings 命名空间，确保新手指引完成标记与应用其他设置
    // 保存在同一位置，并在不同启动路径间保持一致。
    // 必须在 LeapCrashLog::install() 之前设置：日志目录按组织名/应用名定位。
    QCoreApplication::setOrganizationName(QStringLiteral("刘羽林"));
    QCoreApplication::setApplicationName(QStringLiteral("leap"));

    // 崩溃/闪退现场尽早落盘：在 QApplication 构造前就装好异常过滤器与消息处理器，
    // 这样启动阶段（含文档加载）的崩溃也能记录。
    LeapCrashLog::install();

    QApplication app(argc, argv);
    // 新版默认导图字体：江城圆体 400W/700W，仅在本进程内注册，不安装到系统。
    AppFonts::loadBundledFonts();
    // 版本号来自 VERSION -> Version.h，不在这里硬编码
    QCoreApplication::setApplicationVersion(QStringLiteral(LEAP_VERSION_STRING));

    // 从 Qt 资源系统加载图标（leap.png 已编译进 exe）
    app.setWindowIcon(QIcon(":/leap.png"));

    // 从原始参数中查找要打开的文件路径
    QString openFilePath;
    for (const QString& arg : rawArgs) {
        // 过滤掉 Qt 相关的命令行选项（如 -style, -platform 等）
        if (arg.startsWith("-")) continue;
        // 第一个非选项参数即视为文件路径
        openFilePath = arg;
        break;
    }

    MainWindow window;
    bool guideScheduled = false;
    auto scheduleNewUserGuide = [&]() {
        if (guideScheduled) return;
        if (QSettings().value(QStringLiteral("newUserGuideCompleted"), false).toBool()) return;
        guideScheduled = true;
        QTimer::singleShot(0, &window, &MainWindow::startNewUserGuide);
    };

    std::function<void()> showStartupDialog;
    bool launchCancelled = false;
    // 启动时先让主窗口真实显示出来，再在事件循环里打开文件，加载浮层才有机会绘制。
    // 打开失败则回到启动界面（此时主窗口保持显示，和普通“打开”失败的处理一致）。
    auto openAfterWindowShown = [&](const QString& path) {
        window.show();
        QTimer::singleShot(0, &window, [&, path]() {
            if (!window.isVisible()) return;
            if (window.openFile(path)) {
                scheduleNewUserGuide();
                return;
            }
            showStartupDialog();
        });
    };
    showStartupDialog = [&]() {
        while (true) {
            StartupDialog startupDialog(MainWindow::recentFiles());
            if (startupDialog.exec() != QDialog::Accepted) {
                // 启动阶段事件循环还没跑起来，quit() 不会生效，这里用标志让 main 直接退出；
                // 打开失败后再次弹出启动界面时事件循环已在运行，用 quit() 结束程序。
                if (window.isVisible()) QCoreApplication::quit();
                else launchCancelled = true;
                return;
            }

            if (startupDialog.choice() == StartupDialog::Choice::OpenRecent ||
                startupDialog.choice() == StartupDialog::Choice::OpenOther) {
                openAfterWindowShown(startupDialog.selectedFilePath());
                return;
            }
            window.show();
            scheduleNewUserGuide();
            return;
        }
    };
    if (!openFilePath.isEmpty()) {
        openAfterWindowShown(openFilePath);
    } else {
        // 启动阶段主窗口尚未显示；让启动对话框作为独立顶层窗口显示，确保任务栏有应用图标。
        showStartupDialog();
    }
    if (launchCancelled) return 0;
    return app.exec();
}
