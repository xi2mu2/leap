#include "update/UpdateDownloader.h"

#include "update/UpdateLog.h"

#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QTimer>
#include <QUrl>

namespace leap::update {
namespace {

// 清单里的 sha256 要求小写十六进制。这里统一小写化再比，
// 免得发布脚本写成大写就整条链路失效。
QString normalizeSha256(const QString& value) {
    return value.trimmed().toLower();
}

QString sha256OfFile(const QString& path, QString* error) {
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        if (error) {
            *error = QStringLiteral("无法读取下载的文件：%1").arg(file.errorString());
        }
        return {};
    }
    QCryptographicHash hash(QCryptographicHash::Sha256);
    if (!hash.addData(&file)) {
        if (error) {
            *error = QStringLiteral("读取下载文件时出错：%1").arg(file.errorString());
        }
        return {};
    }
    return QString::fromLatin1(hash.result().toHex());
}

} // namespace

bool UpdateDownloader::assetIsDownloadable(const UpdateAsset& asset, QString* reason) {
    if (asset.url.trimmed().isEmpty()) {
        if (reason) {
            *reason = QStringLiteral("清单里没有这个产物的下载地址。");
        }
        return false;
    }
    if (normalizeSha256(asset.sha256).isEmpty()) {
        // 没有哈希就不下载：下回来一个无法确认完整性的 exe 直接运行，
        // 等于把一个可能被替换过的可执行文件装进用户机器。
        if (reason) {
            *reason = QStringLiteral("清单里没有提供 SHA-256，无法确认下载内容完整，拒绝下载。");
        }
        return false;
    }
    if (normalizeSha256(asset.sha256).size() != 64) {
        if (reason) {
            *reason = QStringLiteral("清单里的 SHA-256 长度不对，可能已损坏。");
        }
        return false;
    }
    return true;
}

UpdateDownloader::UpdateDownloader(QObject* parent)
    : QObject(parent) {
    m_manager = new QNetworkAccessManager(this);
    m_timer = new QTimer(this);
    m_timer->setSingleShot(true);
    connect(m_timer, &QTimer::timeout, this, &UpdateDownloader::onTimeout);
}

UpdateDownloader::~UpdateDownloader() {
    // 析构时如果不掐掉，QNetworkReply 的回调会打到已经销毁的对象上。
    if (m_timer) {
        m_timer->stop();
    }
    abortCurrent();
    cleanupFile();
}

bool UpdateDownloader::start(const UpdateAsset& asset, const QString& kind,
                             const QString& targetDir) {
    QString reason;
    if (!assetIsDownloadable(asset, &reason)) {
        failWith(reason);
        return false;
    }
    if (m_running) {
        failWith(QStringLiteral("上一次下载还没结束。"));
        return false;
    }

    QDir dir(targetDir);
    if (!dir.exists() && !dir.mkpath(QStringLiteral("."))) {
        failWith(QStringLiteral("无法创建下载目录：%1").arg(targetDir));
        return false;
    }

    // 文件名从 URL 末段取，取不到就用版本号兜底。扩展名按产物类型定，
    // 避免 URL 带查询串时把 "?download=1" 也当成文件名的一部分。
    QString fileName = QFileInfo(QUrl(asset.url).path()).fileName();
    if (fileName.isEmpty()) {
        fileName = QStringLiteral("leap-update");
    }
    if (!fileName.contains(QLatin1Char('.'))) {
        fileName += kind == QLatin1String("installer") ? QStringLiteral(".exe")
                                                       : QStringLiteral(".zip");
    }

    m_filePath = dir.filePath(fileName);
    m_expectedSha256 = normalizeSha256(asset.sha256);
    m_urls = QStringList{asset.url};
    for (const QString& mirror : asset.mirrors) {
        if (!mirror.trimmed().isEmpty() && !m_urls.contains(mirror)) {
            m_urls.append(mirror);
        }
    }
    m_urlIndex = 0;
    m_received = 0;
    m_total = asset.size > 0 ? asset.size : 0;
    m_failed = false;
    m_running = true;

    // 先删掉上一次可能残留的同名文件，否则 QFile::WriteOnly 会从文件头
    // 开始覆盖但不清空尾部，结果是一个"前段新、后段旧"的坏文件。
    QFile::remove(m_filePath);
    QFile::remove(m_filePath + QStringLiteral(".part"));

    m_file = new QFile(m_filePath + QStringLiteral(".part"));
    if (!m_file->open(QIODevice::WriteOnly)) {
        const QString error = m_file->errorString();
        delete m_file;
        m_file = nullptr;
        failWith(QStringLiteral("无法写入下载文件：%1").arg(error));
        return false;
    }

    logUpdate(QStringLiteral("== 开始下载 %1（%2 字节，镜像 %3 个）→ %4")
                  .arg(m_urls.first())
                  .arg(m_total)
                  .arg(m_urls.size())
                  .arg(m_filePath));
    startAttempt(m_urlIndex);
    return true;
}

void UpdateDownloader::startAttempt(int index) {
    const QUrl url(m_urls.at(index));
    logUpdate(QStringLiteral("下载尝试 #%1：%2").arg(index + 1).arg(url.toString()));
    QNetworkRequest request{url};
    // 同检查更新：GitHub 会 302 到带时效签名的对象存储。
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute,
                         QNetworkRequest::NoLessSafeRedirectPolicy);
    request.setHeader(QNetworkRequest::UserAgentHeader, QStringLiteral("leap-updater/1.0"));

    m_reply = m_manager->get(request);
    connect(m_reply, &QNetworkReply::readyRead, this, &UpdateDownloader::onReadyRead);
    connect(m_reply, &QNetworkReply::finished, this, &UpdateDownloader::onReplyFinished);
    m_timer->start(kStallTimeoutMs);
}

void UpdateDownloader::onReadyRead() {
    if (!m_reply || !m_file) {
        return;
    }
    // 每收到一块就续一次空闲超时：只要还有数据在流动就不算卡死。
    m_timer->start(kStallTimeoutMs);

    const QByteArray chunk = m_reply->readAll();
    if (chunk.isEmpty()) {
        return;
    }
    if (m_file->write(chunk) != chunk.size()) {
        const QString error = m_file->errorString();
        abortCurrent();
        ++m_urlIndex;
        if (m_urlIndex < m_urls.size()) {
            // 换个镜像重来。已经写进去的半截内容必须清掉再重开。
            m_file->close();
            m_file->open(QIODevice::WriteOnly | QIODevice::Truncate);
            m_received = 0;
            startAttempt(m_urlIndex);
            return;
        }
        failWith(QStringLiteral("写入下载文件失败：%1").arg(error));
        return;
    }

    m_received += chunk.size();

    DownloadProgress progress;
    progress.received = m_received;
    progress.total = m_total;
    if (m_total > 0) {
        progress.percent = static_cast<int>(qMin<qint64>(100, m_received * 100 / m_total));
    }
    emit this->progress(progress);
}

void UpdateDownloader::onReplyFinished() {
    m_timer->stop();

    QNetworkReply* reply = qobject_cast<QNetworkReply*>(sender());
    if (!reply) {
        return;
    }
    m_reply = nullptr;
    const bool transportOk = reply->error() == QNetworkReply::NoError;
    const int httpStatus = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    const QString networkError = reply->errorString();
    reply->deleteLater();

    if (m_failed) {
        return;   // 已经被 cancel() 或 failWith() 收尾
    }

    if (!transportOk || (httpStatus != 0 && httpStatus != 200)) {
        logUpdate(QStringLiteral("下载尝试失败：HTTP %1，%2（已收 %3 字节）")
                      .arg(httpStatus)
                      .arg(networkError)
                      .arg(m_received));
        ++m_urlIndex;
        if (m_urlIndex < m_urls.size() && m_file) {
            // 镜像回退：清空已写内容，从下一个源重新下。
            m_file->close();
            m_file->open(QIODevice::WriteOnly | QIODevice::Truncate);
            m_received = 0;
            startAttempt(m_urlIndex);
            return;
        }
        failWith(httpStatus != 0 && httpStatus != 200
                     ? QStringLiteral("下载失败：服务器返回 HTTP %1。").arg(httpStatus)
                     : QStringLiteral("下载失败：%1").arg(networkError));
        return;
    }

    if (!m_file) {
        failWith(QStringLiteral("下载文件句柄已失效。"));
        return;
    }
    m_file->close();

    // 大小校验：清单给了大小就一定要对上。对不上通常是传输被截断，
    // 或者服务端返回了一个 HTML 错误页。
    if (m_total > 0 && m_received != m_total) {
        failWith(QStringLiteral("下载不完整：应为 %1 字节，实收 %2 字节。")
                     .arg(m_total)
                     .arg(m_received));
        return;
    }

    QString hashError;
    const QString actual = sha256OfFile(m_filePath + QStringLiteral(".part"), &hashError);
    if (actual.isEmpty()) {
        failWith(hashError);
        return;
    }
    if (actual != m_expectedSha256) {
        logUpdate(QStringLiteral("SHA-256 不匹配：期望 %1，实际 %2")
                      .arg(m_expectedSha256, actual));
        failWith(QStringLiteral("下载内容校验失败（SHA-256 不匹配），文件已被删除。"));
        return;
    }

    const QString finalPath = m_filePath;
    const QString partPath = m_filePath + QStringLiteral(".part");
    QFile::remove(finalPath);
    if (!QFile::rename(partPath, finalPath)) {
        failWith(QStringLiteral("下载完成但无法重命名文件：%1").arg(finalPath));
        return;
    }

    delete m_file;
    m_file = nullptr;
    m_running = false;

    DownloadResult result;
    result.ok = true;
    result.filePath = finalPath;
    result.sha256 = actual;
    result.message = QStringLiteral("下载完成，校验通过。");
    logUpdate(QStringLiteral("下载完成并校验通过：%1（%2 字节，sha256=%3）")
                  .arg(finalPath)
                  .arg(m_received)
                  .arg(actual));
    emit finished(result);
}

void UpdateDownloader::onTimeout() {
    if (!m_reply) {
        return;
    }
    // 卡住了 30 秒一个字节没到。当作这个源失败，换镜像；没镜像就失败。
    abortCurrent();
    ++m_urlIndex;
    if (m_urlIndex < m_urls.size() && m_file) {
        m_file->close();
        m_file->open(QIODevice::WriteOnly | QIODevice::Truncate);
        m_received = 0;
        startAttempt(m_urlIndex);
        return;
    }
    m_failed = true;
    cleanupFile();
    m_running = false;
    DownloadResult result;
    result.message = QStringLiteral("下载超时：长时间没有收到数据。");
    logUpdate(QStringLiteral("下载超时（%1 ms 无数据）").arg(kStallTimeoutMs));
    emit finished(result);
}

void UpdateDownloader::cancel() {
    if (!m_running) {
        return;
    }
    m_failed = true;
    abortCurrent();
    cleanupFile();
    m_running = false;

    DownloadResult result;
    result.message = QStringLiteral("下载已取消。");
    logUpdate(QStringLiteral("下载已取消（已收 %1 字节）").arg(m_received));
    emit finished(result);
}

void UpdateDownloader::abortCurrent() {
    m_timer->stop();
    QNetworkReply* reply = m_reply;
    if (!reply) {
        return;
    }
    // 同 UpdateChecker：abort() 会同步发 finished()，先断信号再中止。
    disconnect(reply, nullptr, this, nullptr);
    reply->abort();
    reply->deleteLater();
    m_reply = nullptr;
}

void UpdateDownloader::failWith(const QString& message) {
    m_failed = true;
    m_running = false;
    abortCurrent();
    cleanupFile();

    logUpdate(QStringLiteral("下载失败：%1").arg(message));
    DownloadResult result;
    result.message = message;
    emit finished(result);
}

void UpdateDownloader::cleanupFile() {
    if (m_file) {
        m_file->close();
        delete m_file;
        m_file = nullptr;
    }
    if (!m_filePath.isEmpty()) {
        // 半成品一律删掉。留着它比没有更危险：下次可能被当成完整包。
        QFile::remove(m_filePath + QStringLiteral(".part"));
    }
}

} // namespace leap::update
