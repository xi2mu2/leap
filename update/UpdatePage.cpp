#include "update/UpdatePage.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QDesktopServices>
#include <QDir>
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

    buttonsRow->addStretch(1);
    root->addLayout(buttonsRow);

    root->addStretch(1);

    m_checker = new UpdateChecker(this);
    connect(m_checker, &UpdateChecker::resultReady, this, &UpdatePage::onCheckResult);

    m_downloader = new UpdateDownloader(this);
    connect(m_downloader, &UpdateDownloader::progress, this, &UpdatePage::onDownloadProgress);
    connect(m_downloader, &UpdateDownloader::finished, this, &UpdatePage::onDownloadFinished);

    connect(m_checkButton, &QPushButton::clicked, this, &UpdatePage::onCheckClicked);
    connect(m_openNotesButton, &QPushButton::clicked, this, &UpdatePage::onOpenNotesClicked);
    connect(m_downloadButton, &QPushButton::clicked, this, &UpdatePage::onDownloadClicked);
    connect(m_cancelButton, &QPushButton::clicked, this, &UpdatePage::onCancelDownloadClicked);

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

    row->addStretch(1);
    outer->addLayout(row);

    m_downloadRow->setMaximumWidth(460);
    m_downloadRow->setVisible(false);
    return m_downloadRow;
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

    m_checker->check(QStringLiteral(LEAP_VERSION_STRING));
}

void UpdatePage::onOpenNotesClicked() {
    QString url = m_lastResult.manifest.releaseUrl;
    if (url.isEmpty()) {
        url = kDefaultReleaseUrl;
    }
    QDesktopServices::openUrl(QUrl(url));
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

    m_downloadRow->setVisible(canStart || downloading || m_lastDownload.ok);
    if (!m_downloadRow->isVisible()) {
        return;
    }

    m_downloadButton->setVisible(!downloading && !m_lastDownload.ok);
    m_downloadButton->setEnabled(canStart);
    m_cancelButton->setVisible(downloading);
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

    if (result.ok) {
        m_progressLabel->setText(QStringLiteral("下载完成，校验通过：%1").arg(result.filePath));
        m_downloadButton->setVisible(false);
    } else {
        m_progressLabel->setText(result.message);
        m_downloadButton->setVisible(true);
    }
    m_cancelButton->setVisible(false);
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

    if (status == UpdateStatus::UpToDate) {
        m_notesLabel->setPlainText(result.manifest.notes);
    } else if (status == UpdateStatus::UpdateAvailable) {
        m_notesLabel->setPlainText(result.manifest.notes);
    } else if (!result.manifest.notes.isEmpty()) {
        m_notesLabel->setPlainText(result.manifest.notes);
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
