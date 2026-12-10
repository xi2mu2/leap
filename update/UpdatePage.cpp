#include "update/UpdatePage.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QDesktopServices>
#include <QDir>
#include <QFileInfo>
#include <QFrame>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QMessageBox>
#include <QProgressBar>
#include <QPushButton>
#include <QSettings>
#include <QStandardPaths>
#include <QTextBrowser>
#include <QUrl>
#include <QVBoxLayout>

#include "LeapVersion.h"
#include "update/UpdateLog.h"

namespace leap::update {

namespace {

// 发布页地址。清单里带了 releaseUrl 就优先用清单的，否则落到这个仓库发布页。
const QString kDefaultReleaseUrl = QStringLiteral("https://github.com/xi2mu2/leap/releases");

// QSettings 里记录「上次检查」的键。组织名/应用名由 main.cpp 设置（刘羽林 / leap）。
const char* const kKeyLastCheckedAt = "update/lastCheckedAt";
const char* const kKeyLastLatestVersion = "update/lastLatestVersion";

QLabel* makeValueLabel(QWidget* parent) {
    auto* label = new QLabel(parent);
    label->setObjectName(QStringLiteral("updateValueLabel"));
    label->setTextFormat(Qt::PlainText);
    return label;
}

} // namespace

UpdatePage::UpdatePage(QWidget* parent)
    : QWidget(parent) {
    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(14);

    // ---- 版本与状态卡片 ----
    auto* versionCard = buildVersionCard();
    root->addWidget(versionCard);

    // ---- 下载卡片（只在有可安装的新版本时显示）----
    root->addWidget(buildDownloadCard());

    // ---- 网盘手动下载入口（清单带 netdisk 字段时才显示）----
    root->addWidget(buildNetdiskCard());

    // ---- 更新说明卡片 ----
    root->addWidget(buildNotesCard());

    // ---- 操作按钮 ----
    auto* buttonsRow = new QHBoxLayout;
    buttonsRow->setContentsMargins(0, 0, 0, 0);
    buttonsRow->setSpacing(10);

    m_checkButton = new QPushButton(QStringLiteral("检查更新"), this);
    m_checkButton->setObjectName(QStringLiteral("checkUpdateButton"));
    m_checkButton->setCursor(Qt::PointingHandCursor);
    buttonsRow->addWidget(m_checkButton);

    m_openNotesButton = new QPushButton(QStringLiteral("查看更新说明"), this);
    m_openNotesButton->setObjectName(QStringLiteral("openNotesButton"));
    m_openNotesButton->setCursor(Qt::PointingHandCursor);
    buttonsRow->addWidget(m_openNotesButton);

    // 检查更新失败时界面上只有一句话，排查全靠这份日志。
    // 按钮常驻可点，用户不必先知道日志路径。
    m_openLogButton = new QPushButton(QStringLiteral("打开日志"), this);
    m_openLogButton->setObjectName(QStringLiteral("openLogButton"));
    m_openLogButton->setCursor(Qt::PointingHandCursor);
    m_openLogButton->setToolTip(updateLogFilePath());
    buttonsRow->addWidget(m_openLogButton);

    connect(m_checkButton, &QPushButton::clicked, this, &UpdatePage::onCheckClicked);
    connect(m_openNotesButton, &QPushButton::clicked, this, &UpdatePage::onOpenNotesClicked);
    connect(m_openLogButton, &QPushButton::clicked, this, &UpdatePage::onOpenLogClicked);

    buttonsRow->addStretch(1);
    root->addLayout(buttonsRow);

    root->addStretch(1);

    m_checker = new UpdateChecker(this);
    connect(m_checker, &UpdateChecker::resultReady, this, &UpdatePage::onCheckResult);

    m_downloader = new UpdateDownloader(this);
    connect(m_downloader, &UpdateDownloader::progress, this, &UpdatePage::onDownloadProgress);
    connect(m_downloader, &UpdateDownloader::finished, this, &UpdatePage::onDownloadFinished);

    connect(m_downloadButton, &QPushButton::clicked, this, &UpdatePage::onDownloadClicked);
    connect(m_cancelButton, &QPushButton::clicked, this, &UpdatePage::onCancelDownloadClicked);
    connect(m_openFolderButton, &QPushButton::clicked, this, &UpdatePage::onOpenFolderClicked);
    connect(m_netdiskButton, &QPushButton::clicked, this, &UpdatePage::onOpenNetdiskClicked);

    refreshLocalState();
    setButtonsEnabled(false);
}

QWidget* UpdatePage::buildVersionCard() {
    auto* card = new QFrame(this);
    card->setObjectName(QStringLiteral("groupCard"));
    auto* outer = new QVBoxLayout(card);
    outer->setContentsMargins(18, 16, 18, 18);
    outer->setSpacing(12);

    auto* title = new QLabel(QStringLiteral("软件更新"), card);
    title->setObjectName(QStringLiteral("groupTitle"));
    outer->addWidget(title);

    auto* grid = new QGridLayout;
    grid->setContentsMargins(0, 0, 0, 0);
    grid->setHorizontalSpacing(14);
    grid->setVerticalSpacing(12);
    grid->setColumnStretch(1, 1);
    outer->addLayout(grid);

    int row = 0;

    // 当前版本：直接来自构建时生成的版本宏，不做运行时猜测。
    grid->setColumnMinimumWidth(0, 78);
    auto* currentName = new QLabel(QStringLiteral("当前版本"), card);
    currentName->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    grid->addWidget(currentName, row, 0);
    m_currentVersionLabel = makeValueLabel(card);
    m_currentVersionLabel->setText(QStringLiteral(LEAP_VERSION_DISPLAY));
    grid->addWidget(m_currentVersionLabel, row, 1);
    ++row;

    auto* latestName = new QLabel(QStringLiteral("最新版本"), card);
    latestName->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    grid->addWidget(latestName, row, 0);
    m_latestVersionLabel = makeValueLabel(card);
    m_latestVersionLabel->setText(QStringLiteral("—"));
    grid->addWidget(m_latestVersionLabel, row, 1);
    ++row;

    auto* statusName = new QLabel(QStringLiteral("状态"), card);
    statusName->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    grid->addWidget(statusName, row, 0);
    m_statusLabel = makeValueLabel(card);
    m_statusLabel->setText(statusText(UpdateStatus::Idle, QString()));
    m_statusLabel->setStyleSheet(QStringLiteral("color: #8a8f98;"));
    grid->addWidget(m_statusLabel, row, 1);
    ++row;

    auto* lastName = new QLabel(QStringLiteral("上次检查"), card);
    lastName->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    grid->addWidget(lastName, row, 0);
    m_lastCheckedLabel = new QLabel(card);
    m_lastCheckedLabel->setObjectName(QStringLiteral("hintLabel"));
    m_lastCheckedLabel->setText(lastCheckedText());
    grid->addWidget(m_lastCheckedLabel, row, 1);
    ++row;

    // 来源可信度。只在拿到清单后才有意义，所以默认整行隐藏。
    m_trustNameLabel = new QLabel(QStringLiteral("来源"), card);
    m_trustNameLabel->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    grid->addWidget(m_trustNameLabel, row, 0);
    m_trustLabel = new QLabel(card);
    m_trustLabel->setObjectName(QStringLiteral("hintLabel"));
    m_trustLabel->setWordWrap(true);
    grid->addWidget(m_trustLabel, row, 1);
    m_trustNameLabel->setVisible(false);
    m_trustLabel->setVisible(false);

    card->setMaximumWidth(460);
    return card;
}

// 下载卡片：进度条 + 下载/取消按钮。默认整块隐藏，
// 只有「有更新且清单签名已验证」时才露出来。
QWidget* UpdatePage::buildDownloadCard() {
    m_downloadRow = new QFrame(this);
    m_downloadRow->setObjectName(QStringLiteral("groupCard"));
    auto* outer = new QVBoxLayout(m_downloadRow);
    outer->setContentsMargins(18, 16, 18, 18);
    outer->setSpacing(12);

    auto* title = new QLabel(QStringLiteral("下载更新"), m_downloadRow);
    title->setObjectName(QStringLiteral("groupTitle"));
    outer->addWidget(title);

    m_progressBar = new QProgressBar(m_downloadRow);
    m_progressBar->setObjectName(QStringLiteral("updateProgress"));
    m_progressBar->setRange(0, 100);
    m_progressBar->setValue(0);
    m_progressBar->setTextVisible(false);
    m_progressBar->setVisible(false);
    outer->addWidget(m_progressBar);

    m_progressLabel = new QLabel(m_downloadRow);
    m_progressLabel->setObjectName(QStringLiteral("hintLabel"));
    m_progressLabel->setWordWrap(true);
    m_progressLabel->setVisible(false);
    outer->addWidget(m_progressLabel);

    auto* row = new QHBoxLayout;
    row->setContentsMargins(0, 0, 0, 0);
    row->setSpacing(10);

    m_downloadButton = new QPushButton(QStringLiteral("下载并校验"), m_downloadRow);
    m_downloadButton->setObjectName(QStringLiteral("downloadUpdateButton"));
    m_downloadButton->setCursor(Qt::PointingHandCursor);
    row->addWidget(m_downloadButton);

    m_cancelButton = new QPushButton(QStringLiteral("取消下载"), m_downloadRow);
    m_cancelButton->setObjectName(QStringLiteral("cancelUpdateButton"));
    m_cancelButton->setCursor(Qt::PointingHandCursor);
    m_cancelButton->setVisible(false);
    row->addWidget(m_cancelButton);

    m_openFolderButton = new QPushButton(QStringLiteral("打开所在文件夹"), m_downloadRow);
    m_openFolderButton->setObjectName(QStringLiteral("openFolderButton"));
    m_openFolderButton->setCursor(Qt::PointingHandCursor);
    m_openFolderButton->setVisible(false);
    row->addWidget(m_openFolderButton);

    row->addStretch(1);
    outer->addLayout(row);

    m_downloadRow->setMaximumWidth(460);
    m_downloadRow->setVisible(false);
    return m_downloadRow;
}

// 网盘手动下载入口。只做展示 + 打开浏览器，不参与下载器。
//
// 为什么不塞进 UpdateAsset::mirrors：网盘分享页返回的是 HTML 页面而非文件字节，
// 下载器拿它当镜像会先"下"到一个 HTML，然后 SHA-256 校验必然失败。而且分享链接
// 需要登录态和时效签名，程序自己解析不了，所以这里只负责把链接和提取码摆出来。
QWidget* UpdatePage::buildNetdiskCard() {
    m_netdiskRow = new QFrame(this);
    m_netdiskRow->setObjectName(QStringLiteral("groupCard"));
    auto* outer = new QVBoxLayout(m_netdiskRow);
    outer->setContentsMargins(18, 16, 18, 18);
    outer->setSpacing(12);

    auto* title = new QLabel(QStringLiteral("网盘下载"), m_netdiskRow);
    title->setObjectName(QStringLiteral("groupTitle"));
    outer->addWidget(title);

    auto* grid = new QGridLayout;
    grid->setContentsMargins(0, 0, 0, 0);
    grid->setHorizontalSpacing(12);
    grid->setVerticalSpacing(8);
    grid->setColumnMinimumWidth(0, 78);
    grid->setColumnStretch(1, 1);

    auto* urlName = new QLabel(QStringLiteral("链接"), m_netdiskRow);
    urlName->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    grid->addWidget(urlName, 0, 0);
    m_netdiskUrlLabel = new QLabel(m_netdiskRow);
    m_netdiskUrlLabel->setObjectName(QStringLiteral("hintLabel"));
    m_netdiskUrlLabel->setWordWrap(true);
    m_netdiskUrlLabel->setTextInteractionFlags(Qt::TextSelectableByMouse);
    grid->addWidget(m_netdiskUrlLabel, 0, 1);

    auto* pwdName = new QLabel(QStringLiteral("提取码"), m_netdiskRow);
    pwdName->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    grid->addWidget(pwdName, 1, 0);
    m_netdiskPwdLabel = new QLabel(m_netdiskRow);
    m_netdiskPwdLabel->setObjectName(QStringLiteral("hintLabel"));
    // 提取码要能一键复制，否则用户得手抄一串大小写混合的字符。
    m_netdiskPwdLabel->setTextInteractionFlags(Qt::TextSelectableByMouse);
    grid->addWidget(m_netdiskPwdLabel, 1, 1);

    outer->addLayout(grid);

    auto* row = new QHBoxLayout;
    row->setContentsMargins(0, 0, 0, 0);
    row->setSpacing(10);
    m_netdiskButton = new QPushButton(QStringLiteral("打开网盘链接"), m_netdiskRow);
    m_netdiskButton->setObjectName(QStringLiteral("openNetdiskButton"));
    m_netdiskButton->setCursor(Qt::PointingHandCursor);
    m_netdiskButton->setToolTip(QStringLiteral("用默认浏览器打开分享页，提取码需要手动输入"));
    row->addWidget(m_netdiskButton);
    row->addStretch(1);
    outer->addLayout(row);

    auto* note = new QLabel(
        QStringLiteral("浏览器打开后请手动输入提取码。网盘提供的是安装包本体，"
                       "下载完可用「查看更新说明」旁的发布页核对，程序不会从这里自动安装。"),
        m_netdiskRow);
    note->setObjectName(QStringLiteral("hintLabel"));
    note->setWordWrap(true);
    outer->addWidget(note);

    m_netdiskRow->setMaximumWidth(460);
    m_netdiskRow->setVisible(false);
    return m_netdiskRow;
}

QWidget* UpdatePage::buildNotesCard() {
    auto* card = new QFrame(this);
    card->setObjectName(QStringLiteral("groupCard"));
    auto* outer = new QVBoxLayout(card);
    outer->setContentsMargins(18, 16, 18, 18);
    outer->setSpacing(12);

    auto* title = new QLabel(QStringLiteral("更新说明"), card);
    title->setObjectName(QStringLiteral("groupTitle"));
    outer->addWidget(title);

    m_notesLabel = new QTextBrowser(card);
    m_notesLabel->setObjectName(QStringLiteral("updateNotes"));
    m_notesLabel->setOpenLinks(false);
    m_notesLabel->setOpenExternalLinks(false);
    m_notesLabel->setFrameShape(QFrame::NoFrame);
    m_notesLabel->setMaximumHeight(150);
    m_notesLabel->setPlaceholderText(
        QStringLiteral("点击「检查更新」后，这里会显示新版本的改动说明。"));
    outer->addWidget(m_notesLabel);

    card->setMaximumWidth(460);
    return card;
}

void UpdatePage::refreshLocalState() {
    m_lastCheckedLabel->setText(lastCheckedText());

    // 上次检查时看到的「最新版本」也要恢复，否则重开设置窗口会出现
    //「上次检查 2026-12-01 10:53 检查」+「最新版本 —」这种自相矛盾的组合：
    // 时间说明检查过，版本号却是空的。写入点在 applyResult()，这里是唯一读取点。
    QSettings settings;
    const QString latest =
        settings.value(QLatin1String(kKeyLastLatestVersion)).toString().trimmed();
    if (!latest.isEmpty()) {
        m_latestVersionLabel->setText(latest);
    }
}

void UpdatePage::onCheckClicked() {
    if (m_checker->isChecking()) {
        return;
    }

    // 进入 Checking 态要先落盘检查时间，让用户在等待时就能看到「上次检查」。
    QSettings settings;
    settings.setValue(QLatin1String(kKeyLastCheckedAt),
                      QDateTime::currentDateTimeUtc().toString(Qt::ISODate));

    m_statusLabel->setText(statusText(UpdateStatus::Checking, QString()));
    m_statusLabel->setStyleSheet(QStringLiteral("color: #2f6fd0;"));
    setButtonsEnabled(true);

    logUpdate(QStringLiteral("用户点击了「检查更新」（当前版本 v%1）")
                  .arg(QStringLiteral(LEAP_VERSION_STRING)));
    m_checker->check(QStringLiteral(LEAP_VERSION_STRING));
}

void UpdatePage::onOpenNotesClicked() {
    QString url = m_lastResult.manifest.releaseUrl;
    if (url.isEmpty()) {
        url = kDefaultReleaseUrl;
    }
    QDesktopServices::openUrl(QUrl(url));
}

void UpdatePage::onOpenNetdiskClicked() {
    const QString url = m_lastResult.manifest.netdisk.url.trimmed();
    if (url.isEmpty()) {
        return;
    }
    logUpdate(QStringLiteral("用户在网盘入口打开了链接：%1").arg(url));
    if (!QDesktopServices::openUrl(QUrl(url))) {
        QMessageBox::information(
            this, QStringLiteral("打开链接失败"),
            QStringLiteral("无法用默认浏览器打开这个链接，请手动复制：\n%1").arg(url));
    }
}

// 打开安装包所在目录。
//
// 只打开目录、不直接启动安装包：安装程序无法替换正在运行的 exe（Windows 映像锁），
// 而 leap 目前既没有 AppMutex 也没有单实例保护，用户在 leap 还开着时启动安装，
// 会落进「leap.exe 被跳过、DLL 已更新」的版本不一致状态，或者装完双开。
// 等做了退出序列（保存确认 → 启动安装 → 退出自身）再把「直接安装」摆上来。
void UpdatePage::onOpenFolderClicked() {
    const QString filePath = m_lastDownload.filePath;
    if (filePath.isEmpty()) {
        return;
    }

    const QFileInfo info(filePath);
    // 临时目录会被系统清理策略或用户手动清掉，文件可能已经不在了。
    // 不先检查就直接 openUrl，用户会看到一个静默无反应或者系统的报错弹窗。
    if (!info.exists()) {
        logUpdate(QStringLiteral("安装包已不在临时目录：%1").arg(filePath));
        QMessageBox::information(
            this, QStringLiteral("安装包已不存在"),
            QStringLiteral("下载的安装包已不在临时目录（可能被系统清理了）。\n请点击「下载并校验」重新下载。\n\n原路径：\n%1")
                .arg(filePath));
        // 把下载按钮换回来，用户可以直接重下。
        m_lastDownload = DownloadResult();
        m_progressLabel->setToolTip(QString());
        refreshDownloadAffordance();
        return;
    }

    const QString dir = info.absolutePath();
    logUpdate(QStringLiteral("用户打开了安装包所在目录：%1").arg(dir));
    if (!QDesktopServices::openUrl(QUrl::fromLocalFile(dir))) {
        QMessageBox::information(
            this, QStringLiteral("打开文件夹失败"),
            QStringLiteral("无法自动打开文件夹，请手动定位到：\n%1").arg(dir));
    }
}

void UpdatePage::onOpenLogClicked() {
    const QString path = updateLogFilePath();
    if (path.isEmpty()) {
        QMessageBox::information(this, QStringLiteral("更新日志"),
                                 QStringLiteral("无法确定日志文件的位置。"));
        return;
    }
    // 日志可能还没生成（一次都没检查过）。这时打开目录而不是直接打开文件，
    // 否则系统会弹「找不到文件」。目录也可能还不存在，一并建出来。
    const QFileInfo info(path);
    if (!info.exists()) {
        QDir().mkpath(info.absolutePath());
    }
    const QString target = info.exists() ? path : info.absolutePath();
    if (!QDesktopServices::openUrl(QUrl::fromLocalFile(target))) {
        QMessageBox::information(
            this, QStringLiteral("更新日志"),
            QStringLiteral("无法自动打开，请手动打开这个文件：\n%1").arg(path));
    }
}

void UpdatePage::onCheckResult(const UpdateCheckResult& result) {
    m_lastResult = result;
    applyResult(result);
}

// 只有「确有更新」且「清单签名验证通过」才允许自动下载。
// 未签名清单（GitHub API 兜底源）只提示，引导用户去发布页手动下载 ——
// 否则中间人劫持一条源就能让程序下载并运行任意 exe。
bool UpdatePage::canDownload() const {
    if (m_lastResult.status != UpdateStatus::UpdateAvailable) {
        return false;
    }
    if (m_lastResult.trust != ManifestTrust::Verified) {
        return false;
    }
    if (!m_lastResult.hasManifest || !m_lastResult.manifest.isValid()) {
        return false;
    }
    const UpdateAsset* asset = m_lastResult.manifest.findAsset(QStringLiteral("installer"));
    if (!asset) {
        asset = m_lastResult.manifest.findAsset(QStringLiteral("portable"));
    }
    return asset != nullptr && UpdateDownloader::assetIsDownloadable(*asset, nullptr);
}

void UpdatePage::refreshDownloadAffordance() {
    const bool downloading = m_downloader && m_downloader->isRunning();
    const bool canStart = canDownload();
    const bool downloaded = m_lastDownload.ok && !m_lastDownload.filePath.isEmpty();
    const bool rowVisible = canStart || downloading || downloaded;

    m_downloadRow->setVisible(rowVisible);
    // 用刚算出的 rowVisible 判断，不要用 m_downloadRow->isVisible()：
    // 后者在祖先窗口尚未显示时恒为 false（设置对话框还没弹出来时就会踩到），
    // 会让按钮状态在这段时间里算错。
    if (!rowVisible) {
        m_openFolderButton->setVisible(false);
        return;
    }

    m_downloadButton->setVisible(!downloading && !downloaded);
    m_downloadButton->setEnabled(canStart);
    m_cancelButton->setVisible(downloading);
    // 下载完成后「下载并校验」让位给「打开所在文件夹」：安装包已在临时目录里，
    // 用户此时唯一想做的就是找到它。
    m_openFolderButton->setVisible(downloaded);
}

// 网盘入口只在「确实有更新版本」且清单里写了 netdisk.url 时露出来。
//
// 刻意不要求 trust == Verified：网盘链接的作用就是给"签名的自动下载走不通"
// 的用户兜底（国内网络、公司代理等）。但清单本身仍是验过签的 —— 如果签名无效
// 或没验过，NetdiskTrust 会挡住，见下面 hide 分支。
void UpdatePage::refreshNetdiskAffordance() {
    const UpdateManifest& manifest = m_lastResult.manifest;
    const bool hasUpdate = m_lastResult.status == UpdateStatus::UpdateAvailable;
    const bool signatureOk = m_lastResult.trust == ManifestTrust::Verified;
    const bool show = hasUpdate && signatureOk && manifest.hasNetdisk();

    m_netdiskRow->setVisible(show);
    if (!show) {
        return;
    }

    const QString url = manifest.netdisk.url.trimmed();
    m_netdiskUrlLabel->setText(url);
    m_netdiskButton->setEnabled(true);

    const QString pwd = manifest.netdisk.pwd.trimmed();
    if (pwd.isEmpty()) {
        m_netdiskPwdLabel->setText(QStringLiteral("链接里已包含，无需另外输入"));
    } else {
        m_netdiskPwdLabel->setText(pwd);
    }
}

void UpdatePage::onDownloadClicked() {
    if (!canDownload()) {
        return;
    }

    const UpdateManifest& manifest = m_lastResult.manifest;
    const bool isInstaller = manifest.findAsset(QStringLiteral("installer")) != nullptr;
    const UpdateAsset* asset = manifest.findAsset(isInstaller ? QStringLiteral("installer")
                                                             : QStringLiteral("portable"));
    if (!asset) {
        return;
    }

    // 下载到系统的临时目录，按版本号分子目录，避免不同版本互相覆盖。
    const QString dir = QDir(QStandardPaths::writableLocation(QStandardPaths::TempLocation))
                            .filePath(QStringLiteral("leap-update/") + manifest.version);

    m_lastDownload = DownloadResult();
    m_progressBar->setVisible(true);
    m_progressBar->setValue(0);
    m_progressLabel->setVisible(true);
    m_progressLabel->setText(QStringLiteral("正在准备下载…"));

    if (!m_downloader->start(*asset, isInstaller ? QStringLiteral("installer")
                                                 : QStringLiteral("portable"),
                             dir)) {
        // start() 失败时会同步发 finished()，界面已在那个槽里收尾。
        return;
    }
    refreshDownloadAffordance();
}

void UpdatePage::onCancelDownloadClicked() {
    if (m_downloader) {
        m_downloader->cancel();
    }
}

void UpdatePage::onDownloadProgress(const DownloadProgress& progress) {
    if (progress.total > 0) {
        m_progressBar->setRange(0, 100);
        m_progressBar->setValue(progress.percent);
        m_progressLabel->setText(
            QStringLiteral("已下载 %1 MB / %2 MB（%3%）")
                .arg(progress.received / 1024.0 / 1024.0, 0, 'f', 1)
                .arg(progress.total / 1024.0 / 1024.0, 0, 'f', 1)
                .arg(progress.percent));
    } else {
        // 服务器没给 Content-Length 时无法算百分比，用忙碌态展示已下载量。
        m_progressBar->setRange(0, 0);
        m_progressLabel->setText(
            QStringLiteral("已下载 %1 MB").arg(progress.received / 1024.0 / 1024.0, 0, 'f', 1));
    }
}

void UpdatePage::onDownloadFinished(const DownloadResult& result) {
    m_lastDownload = result;

    m_progressBar->setVisible(false);
    m_progressBar->setRange(0, 100);
    m_progressLabel->setVisible(true);
    m_cancelButton->setVisible(false);

    if (result.ok) {
        // 只显示文件名：完整路径又长又带临时目录名，对用户没有意义，
        // 想找文件就点「打开所在文件夹」。完整路径留在 ToolTip 里备查。
        m_progressLabel->setText(
            QStringLiteral("下载完成，校验通过：%1").arg(QFileInfo(result.filePath).fileName()));
        m_progressLabel->setToolTip(result.filePath);
    } else {
        m_progressLabel->setText(result.message);
        m_progressLabel->setToolTip(QString());
    }

    // 按钮区的显示/隐藏统一交给 refreshDownloadAffordance，避免两处各写一遍。
    refreshDownloadAffordance();
}

void UpdatePage::applyResult(const UpdateCheckResult& result) {
    const UpdateStatus status = result.status;

    if (status == UpdateStatus::Checking) {
        m_statusLabel->setText(statusText(UpdateStatus::Checking, QString()));
        m_statusLabel->setStyleSheet(QStringLiteral("color: #2f6fd0;"));
        // 重新检查时先收起下载区：上一轮的结果马上要作废，
        // 留着「下载并校验」按钮会让人点到旧版本的包。
        m_lastDownload = DownloadResult();
        m_downloadRow->setVisible(false);
        m_netdiskRow->setVisible(false);
        setButtonsEnabled(true);
        return;
    }

    setButtonsEnabled(false);

    if (result.hasManifest && !result.manifest.displayVersion.isEmpty()) {
        m_latestVersionLabel->setText(result.manifest.displayVersion);
    } else if (!result.latestVersion.isEmpty()) {
        m_latestVersionLabel->setText(QStringLiteral("v") + result.latestVersion);
    } else {
        m_latestVersionLabel->setText(QStringLiteral("—"));
    }

    m_statusLabel->setText(statusText(status, result.message));
    m_statusLabel->setStyleSheet(QStringLiteral("color: %1;").arg(statusColor(status)));

    if (status == UpdateStatus::UpToDate || status == UpdateStatus::UpdateAvailable) {
        QSettings settings;
        settings.setValue(QLatin1String(kKeyLastLatestVersion), m_latestVersionLabel->text());
        settings.setValue(QLatin1String(kKeyLastCheckedAt),
                          QDateTime::currentDateTimeUtc().toString(Qt::ISODate));
        m_lastCheckedLabel->setText(lastCheckedText());
    }

    // 清单里的 notes 是 Markdown（发布时直接复用 Release 正文），必须按 Markdown 渲染：
    // 用 setPlainText 会把表格、标题、列表的原始记号原样显示出来。
    // 只有在完全没有 notes、退化到显示提示文字时才用纯文本，因为那些提示不是 Markdown。
    if (!result.manifest.notes.isEmpty()) {
        m_notesLabel->setMarkdown(result.manifest.notes);
    } else {
        m_notesLabel->setPlainText(result.message);
    }

    // 来源可信度：只有拿到清单且有结论时才显示这一行。
    // UpdateAvailable 但未验签时必须明确告诉用户"别在这里装，去发布页"。
    if (result.hasManifest) {
        QString trustText;
        switch (result.trust) {
        case ManifestTrust::Verified:
            trustText = QStringLiteral("清单签名已验证（可信来源）");
            break;
        case ManifestTrust::Unverified:
            trustText = result.trustMessage.isEmpty()
                            ? QStringLiteral("未验证签名，请到发布页手动下载")
                            : result.trustMessage;
            break;
        case ManifestTrust::BadSignature:
            trustText = result.trustMessage.isEmpty()
                            ? QStringLiteral("签名无效，已拒绝")
                            : result.trustMessage;
            break;
        case ManifestTrust::NotChecked:
            trustText = QStringLiteral("未检查签名");
            break;
        }
        m_trustLabel->setText(trustText);
        m_trustLabel->setVisible(true);
        m_trustNameLabel->setVisible(true);
    } else {
        m_trustLabel->setVisible(false);
        m_trustNameLabel->setVisible(false);
    }

    m_lastDownload = DownloadResult();
    refreshDownloadAffordance();
    refreshNetdiskAffordance();
}

QString UpdatePage::statusText(UpdateStatus status, const QString& detail) const {
    QString text;
    switch (status) {
    case UpdateStatus::Idle:
        text = QStringLiteral("尚未检查");
        break;
    case UpdateStatus::Checking:
        text = QStringLiteral("正在检查更新…");
        break;
    case UpdateStatus::UpToDate:
        text = QStringLiteral("已是最新版本");
        break;
    case UpdateStatus::UpdateAvailable:
        text = QStringLiteral("发现新版本");
        break;
    case UpdateStatus::Offline:
        text = QStringLiteral("网络不可用");
        break;
    case UpdateStatus::Failed:
        text = QStringLiteral("检查失败");
        break;
    }

    if (!detail.isEmpty() && status != UpdateStatus::Checking) {
        // 检查器给的 message 常常已经以同样的词开头（例如「发现新版本 leap v2.18.0」
        // 对应状态「发现新版本」），直接拼会变成
        //「发现新版本：发现新版本 leap v2.18.0」。这种情况下只显示 message。
        if (!text.isEmpty() && detail.startsWith(text)) {
            return detail;
        }
        if (!text.isEmpty()) {
            text += QStringLiteral("：");
        }
        text += detail;
    }
    return text;
}

QString UpdatePage::statusColor(UpdateStatus status) const {
    switch (status) {
    case UpdateStatus::Idle:
    case UpdateStatus::Offline:
        return QStringLiteral("#8a8f98");
    case UpdateStatus::Checking:
    case UpdateStatus::UpdateAvailable:
        return QStringLiteral("#2f6fd0");
    case UpdateStatus::UpToDate:
        return QStringLiteral("#2e8b57");
    case UpdateStatus::Failed:
        return QStringLiteral("#c0392b");
    }
    return QStringLiteral("#8a8f98");
}

QString UpdatePage::lastCheckedText() const {
    QSettings settings;
    const QString iso = settings.value(QLatin1String(kKeyLastCheckedAt)).toString();
    if (iso.isEmpty()) {
        return QStringLiteral("尚未检查");
    }

    const QDateTime checkedAt = QDateTime::fromString(iso, Qt::ISODate);
    if (!checkedAt.isValid()) {
        return QStringLiteral("尚未检查");
    }

    const QDateTime local = checkedAt.toLocalTime();
    return QStringLiteral("%1 检查").arg(local.toString(QStringLiteral("yyyy-MM-dd HH:mm")));
}

void UpdatePage::setButtonsEnabled(bool checking) {
    // 「检查更新」在请求期间禁用，避免重复点；「查看更新说明」没有清单时
    // 会回落到仓库发布页，任何时候都该点得动。
    m_checkButton->setEnabled(!checking);
    m_openNotesButton->setEnabled(true);
}

} // namespace leap::update
