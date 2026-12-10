#pragma once

#include <QWidget>

#include "update/UpdateChecker.h"
#include "update/UpdateDownloader.h"

// 全局作用域前置声明：写在 namespace 里会变成 leap::update::QLabel，
// 和真正的 ::QLabel 不是同一个类型。
class QLabel;
class QProgressBar;
class QPushButton;
class QTextBrowser;

namespace leap::update {

// 设置对话框里的「软件更新」页。
//
// P1 做检查更新与展示；P2 加下载：清单签名验过才允许下载，下载过程带
// 进度条与取消，落盘后校验 SHA-256。安装（P3）不在这里 —— 这一页只负责
// 把「一个校验通过的安装包路径」交出去。
class UpdatePage : public QWidget {
    Q_OBJECT
public:
    explicit UpdatePage(QWidget* parent = nullptr);

    // 由设置窗口在导航切换时调用，用来刷新本页读 QSettings 得到的本地状态
    //（例如「上次检查」时间）。不做网络请求。
    void refreshLocalState();

private slots:
    void onCheckClicked();
    void onOpenNotesClicked();
    void onOpenLogClicked();
    void onOpenNetdiskClicked();
    void onCheckResult(const UpdateCheckResult& result);

    void onDownloadClicked();
    void onCancelDownloadClicked();
    void onOpenFolderClicked();
    void onDownloadProgress(const leap::update::DownloadProgress& progress);
    void onDownloadFinished(const leap::update::DownloadResult& result);

private:
    QWidget* buildVersionCard();
    QWidget* buildDownloadCard();
    QWidget* buildNetdiskCard();
    QWidget* buildNotesCard();

    void applyResult(const UpdateCheckResult& result);
    QString statusText(UpdateStatus status, const QString& detail) const;
    QString statusColor(UpdateStatus status) const;
    QString lastCheckedText() const;
    void setButtonsEnabled(bool checking);

    // 当前能不能下载：必须是有更新、且清单签名已验证。
    bool canDownload() const;
    // 下载按钮与进度区的可见性/文案，随状态一起刷新。
    void refreshDownloadAffordance();
    // 网盘入口卡片的可见性/文案，随状态一起刷新。
    void refreshNetdiskAffordance();

    leap::update::UpdateChecker* m_checker = nullptr;
    leap::update::UpdateDownloader* m_downloader = nullptr;

    QLabel* m_currentVersionLabel = nullptr;
    QLabel* m_latestVersionLabel = nullptr;
    QLabel* m_statusLabel = nullptr;
    QTextBrowser* m_notesLabel = nullptr;
    QLabel* m_lastCheckedLabel = nullptr;
    QLabel* m_trustNameLabel = nullptr;
    QLabel* m_trustLabel = nullptr;

    QPushButton* m_checkButton = nullptr;
    QPushButton* m_openNotesButton = nullptr;
    QPushButton* m_openLogButton = nullptr;

    QWidget* m_downloadRow = nullptr;
    QPushButton* m_downloadButton = nullptr;
    QPushButton* m_cancelButton = nullptr;
    // 下载完成后的出口：打开安装包所在目录。刻意只给「打开文件夹」而不给
    // 「直接安装」—— 安装程序无法替换正在运行的 exe，且 leap 没有单实例保护，
    // 用户在 leap 还开着时启动安装会走入「文件被跳过」或「双开」的坑。
    QPushButton* m_openFolderButton = nullptr;
    QProgressBar* m_progressBar = nullptr;
    QLabel* m_progressLabel = nullptr;

    // 网盘手动下载入口（清单里的 netdisk 字段）。整块独立于自动下载：
    // 网盘链接不是文件直链，只能交给浏览器打开，不能进下载器。
    QWidget* m_netdiskRow = nullptr;
    QLabel* m_netdiskUrlLabel = nullptr;
    QLabel* m_netdiskPwdLabel = nullptr;
    QPushButton* m_netdiskButton = nullptr;

    UpdateCheckResult m_lastResult;
    DownloadResult m_lastDownload;
};

} // namespace leap::update
