#include "update/UpdateChecker.h"

#include "update/ManifestSignature.h"
#include "update/UpdateLog.h"
#include "update/VersionCompare.h"

#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QTimer>
#include <QUrl>

namespace leap::update {
namespace {

// 单个源的最长等待时间。检查更新是"点一下等一下"的交互，超过 10 秒
// 还没回就该换下一个源，而不是让界面一直卡在"检查中"。
constexpr int kRequestTimeoutMs = 10000;

} // namespace

const char* trustLabel(ManifestTrust trust) {
    switch (trust) {
    case ManifestTrust::Verified:
        return "verified";
    case ManifestTrust::Unverified:
        return "unverified";
    case ManifestTrust::BadSignature:
        return "bad-signature";
    case ManifestTrust::NotChecked:
        break;
    }
    return "not-checked";
}

UpdateChecker::UpdateChecker(QObject* parent)
    : QObject(parent) {
    m_manager = new QNetworkAccessManager(this);
    m_timeout = new QTimer(this);
    m_timeout->setSingleShot(true);
    connect(m_timeout, &QTimer::timeout, this, &UpdateChecker::onTimeout);
    // 默认就用内置的源列表。漏掉这一行的话 check() 会看到空列表，
    // 直接以"没有配置任何更新源"失败，界面上永远检查不出新版本。
    m_sources = defaultSources();
}

UpdateChecker::~UpdateChecker() {
    // 对话框可能在请求还没回来时被关掉。先掐掉定时器并中止请求，
    // 否则 QNetworkReply 的回调会打到已经析构的对象上。
    if (m_timeout) {
        m_timeout->stop();
    }
    abortCurrent();
}

QStringList UpdateChecker::defaultSources() {
    // 第一个源是清单本体：GitHub 的「最新发布」会 302 到具体 tag，
    // 而发布附件的正确路径是 /releases/latest/download/<文件名>；
    // 写成 /releases/latest/latest.json 会稳定 404（附件不在那个路径下）。
    // 用 latest 而不是写死 tag，发布新版本后无需改代码。
    // 第二个源是 GitHub API：不带签名，只能拿到「有新版本」的提示，
    // 作为第一源失效时的兜底，不用于自动下载。
    return {
        QStringLiteral("https://github.com/xi2mu2/leap/releases/latest/download/latest.json"),
        QStringLiteral("https://api.github.com/repos/xi2mu2/leap/releases/latest"),
    };
}

void UpdateChecker::setSources(const QStringList& sources) {
    m_sources = sources;
}

UpdateCheckDecision UpdateChecker::decide(const QString& currentVersion,
                                          const UpdateManifest& manifest) {
    if (!manifest.isValid()) {
        return {UpdateStatus::Failed,
                QStringLiteral("更新清单里没有可用的版本号，无法判断是否有新版本。")};
    }

    const QString normalizedCurrent = normalizeVersion(currentVersion);
    if (normalizedCurrent.isEmpty()) {
        // 本地版本读不出来（理论上不会发生，版本号来自编译期常量）时，
        // 不猜"已最新"，而是如实上报拿到了新版本，让用户自己判断。
        return {UpdateStatus::UpdateAvailable,
                QStringLiteral("已获取最新版本 %1，但无法确定当前版本，请手动确认。")
                    .arg(manifest.displayVersion)};
    }

    const int order = compareVersions(manifest.version, normalizedCurrent);
    if (order > 0) {
        return {UpdateStatus::UpdateAvailable,
                QStringLiteral("发现新版本 %1，当前版本 %2。")
                    .arg(manifest.displayVersion, QStringLiteral("v") + normalizedCurrent)};
    }
    if (order < 0) {
        // 远端清单比本地还旧：通常是清单没随最新发布一起更新，
        // 不能因此提示"有更新"，如实说明即可。
        return {UpdateStatus::UpToDate,
                QStringLiteral("远端清单的版本 %1 低于当前版本 v%2，无需更新。")
                    .arg(manifest.displayVersion, normalizedCurrent)};
    }
    return {UpdateStatus::UpToDate,
            QStringLiteral("当前已是最新版本 %1。").arg(manifest.displayVersion)};
}

UpdateNetworkError UpdateChecker::describeNetworkError(QNetworkReply::NetworkError error,
                                                       const QString& errorString) {
    switch (error) {
    case QNetworkReply::ConnectionRefusedError:
        return {UpdateStatus::Offline, QStringLiteral("无法连接到更新服务器（连接被拒绝）。")};
    case QNetworkReply::HostNotFoundError:
        return {UpdateStatus::Offline, QStringLiteral("无法解析更新服务器的域名。")};
    case QNetworkReply::TimeoutError:
        return {UpdateStatus::Offline, QStringLiteral("连接更新服务器超时。")};
    case QNetworkReply::RemoteHostClosedError:
        return {UpdateStatus::Offline, QStringLiteral("与更新服务器的连接被中断。")};
    case QNetworkReply::TemporaryNetworkFailureError:
        return {UpdateStatus::Offline, QStringLiteral("当前网络无法访问更新服务器。")};
    case QNetworkReply::SslHandshakeFailedError:
        return {UpdateStatus::Offline,
                QStringLiteral("与更新服务器的安全连接建立失败（可能是证书或代理问题）。")};
    case QNetworkReply::ContentNotFoundError:
        return {UpdateStatus::Failed, QStringLiteral("更新清单不存在（服务器返回 404）。")};
    case QNetworkReply::OperationCanceledError:
        return {UpdateStatus::Failed, QStringLiteral("本次检查已取消。")};
    case QNetworkReply::NoError:
        break;
    }
    // 未列出的错误（以及 HTTP 层失败）用 Qt 给的原文兜底，至少让用户看到具体原因。
    return {UpdateStatus::Failed,
            errorString.isEmpty() ? QStringLiteral("检查更新失败，请稍后重试。") : errorString};
}

void UpdateChecker::check(const QString& currentVersion) {
    abortCurrent();
    m_currentVersion = currentVersion;
    m_attempt = 0;
    m_sawNetworkError = false;
    m_lastNetworkError = UpdateNetworkError{UpdateStatus::Failed, QString()};
    m_checking = true;
    m_fetchingSignature = false;
    m_pendingManifest = UpdateManifest();
    m_pendingSource.clear();

    logUpdate(QStringLiteral("== 开始检查更新，当前版本 v%1，共 %2 个源")
                  .arg(normalizeVersion(currentVersion))
                  .arg(m_sources.size()));

    if (m_sources.isEmpty()) {
        finishWith(UpdateCheckResult{UpdateStatus::Failed,
                                     QStringLiteral("没有配置任何更新源。"), false,
                                     UpdateManifest(), QString()});
        return;
    }
    startNext(currentVersion);
}

void UpdateChecker::startNext(const QString& currentVersion) {
    if (m_attempt >= m_sources.size()) {
        // 所有源都试过了。区分"连不上"与"连上但数据不可用"，
        // 这两种情况对用户的含义完全不同。
        const UpdateStatus status =
            m_sawNetworkError ? UpdateStatus::Offline : UpdateStatus::Failed;
        const QString message = m_lastNetworkError.message.isEmpty()
                                    ? QStringLiteral("所有更新源都不可用，请稍后重试。")
                                    : m_lastNetworkError.message;
        logUpdate(QStringLiteral("所有源已试完，最终判定：%1（%2）")
                      .arg(status == UpdateStatus::Offline ? QStringLiteral("Offline")
                                                           : QStringLiteral("Failed"),
                           message));
        finishWith(UpdateCheckResult{status, message, false, UpdateManifest(), QString()});
        return;
    }

    const QString url = m_sources.at(m_attempt);
    ++m_attempt;
    logUpdate(QStringLiteral("请求源 #%1：%2").arg(m_attempt).arg(url));

    QNetworkRequest request{QUrl(url)};
    // GitHub 会把 release 地址 302 到带时效签名的下载域，必须跟随重定向；
    // NoLessSafeRedirectPolicy 只放开"降级"这一种情况，不放松证书校验。
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute,
                         QNetworkRequest::NoLessSafeRedirectPolicy);
    // GitHub API 不带 User-Agent 会直接 403。
    request.setHeader(QNetworkRequest::UserAgentHeader, QStringLiteral("leap-updater/1.0"));

    m_reply = m_manager->get(request);
    connect(m_reply, &QNetworkReply::finished, this, &UpdateChecker::onReplyFinished);
    m_timeout->start(kRequestTimeoutMs);
}

void UpdateChecker::abortCurrent() {
    m_timeout->stop();
    m_fetchingSignature = false;
    QNetworkReply* reply = m_reply;
    if (!reply) {
        return;
    }
    // 先断开再中止：abort() 会同步发出 finished()，不切断的话这个信号
    // 会打到已经作废的请求上，把流程推进到不该推进的下一个源。
    disconnect(reply, nullptr, this, nullptr);
    reply->abort();
    reply->deleteLater();
    m_reply = nullptr;
}

void UpdateChecker::onTimeout() {
    QNetworkReply* reply = m_reply;
    if (!reply) {
        return;
    }
    m_timeout->stop();
    disconnect(reply, nullptr, this, nullptr);
    reply->abort();
    reply->deleteLater();
    m_reply = nullptr;

    // 取签名超时不能当成"这个源不行了、去试下一个源" —— 清单本身已经
    // 拿到了，只是签名的回包慢。这时应该降级为"未验签"收尾：仍然告诉
    // 用户有新版本，但不允许自动下载安装。
    if (m_fetchingSignature) {
        m_fetchingSignature = false;
        logUpdate(QStringLiteral("获取签名超时（%1 ms），降级为未验签")
                      .arg(kRequestTimeoutMs));
        const UpdateCheckDecision decision = decide(m_currentVersion, m_pendingManifest);
        UpdateCheckResult result{decision.status, decision.message, true, m_pendingManifest,
                                 m_pendingManifest.version};
        result.trust = ManifestTrust::Unverified;
        result.trustMessage = QStringLiteral(
            "获取清单签名超时，无法确认来源。请点「查看更新说明」到发布页手动下载。");
        finishWith(result);
        return;
    }

    logUpdate(QStringLiteral("请求超时（%1 ms），换下一个源").arg(kRequestTimeoutMs));
    m_lastNetworkError = UpdateNetworkError{UpdateStatus::Offline,
                                           QStringLiteral("连接更新服务器超时。")};
    m_sawNetworkError = true;
    // 超时也当作"这个源不可用"，继续试下一个。
    startNext(m_currentVersion);
}

void UpdateChecker::onReplyFinished() {
    m_timeout->stop();

    QNetworkReply* reply = qobject_cast<QNetworkReply*>(sender());
    if (!reply) {
        return;
    }
    m_reply = nullptr;

    const QNetworkReply::NetworkError networkError = reply->error();
    const int httpStatus = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    const QByteArray body = reply->readAll();
    if (networkError != QNetworkReply::NoError) {
        const UpdateNetworkError described = describeNetworkError(networkError, reply->errorString());
        logUpdate(QStringLiteral("网络错误（源 #%1）：%2 → %3")
                      .arg(m_attempt)
                      .arg(static_cast<int>(networkError))
                      .arg(described.message));
        m_lastNetworkError = described;
        if (described.status == UpdateStatus::Offline) {
            m_sawNetworkError = true;
        }
        reply->deleteLater();
        startNext(m_currentVersion);
        return;
    }

    if (httpStatus != 200) {
        logUpdate(QStringLiteral("HTTP %1（源 #%2），换下一个源").arg(httpStatus).arg(m_attempt));
        m_lastNetworkError = {UpdateStatus::Failed,
                              QStringLiteral("更新服务器返回 HTTP %1。").arg(httpStatus)};
        reply->deleteLater();
        startNext(m_currentVersion);
        return;
    }

    // 先按官方 latest.json 解析；不合法再按 GitHub Releases API 的返回解析，
    // 这样一个源两种格式都能认，减少"清单还没发布就只能失败"的情况。
    QString error;
    UpdateManifest manifest = UpdateManifest::parse(body, &error);
    if (!manifest.isValid()) {
        manifest = UpdateManifest::parseGitHubRelease(body, &error);
    }
    if (!manifest.isValid()) {
        logUpdate(QStringLiteral("清单解析失败：%1").arg(error));
        m_lastNetworkError = {UpdateStatus::Failed,
                              error.isEmpty() ? QStringLiteral("更新清单内容无法识别。") : error};
        reply->deleteLater();
        startNext(m_currentVersion);
        return;
    }

    reply->deleteLater();

    logUpdate(QStringLiteral("清单解析成功：version=%1，assets=%2，字节=%3")
                  .arg(manifest.version)
                  .arg(manifest.assets.size())
                  .arg(manifest.rawBytes.size()));

    m_pendingManifest = manifest;
    // m_attempt 在 startNext 里已经自增过，取回来才是这次真正用的源。
    m_pendingSource = m_sources.value(m_attempt - 1);
    resolveTrustThenFinish(m_pendingSource);
}

// 清单拿到了，现在决定信任级别。
//
// 两条源的差别在这里体现：
//   - 官方 latest.json 旁边应该有 latest.json.sig，取回来验签。
//     验过 → Verified；验不过 → BadSignature（可能是劫持，一律拒绝）。
//     取不到 .sig → Unverified，只提示不自动装。
//   - GitHub Releases API 是 GitHub 生成的 JSON，我们无法给它签名，
//     直接按 Unverified 处理。
void UpdateChecker::resolveTrustThenFinish(const QString& usedSource) {
    const bool isGitHubApi = usedSource.contains(QStringLiteral("api.github.com"));

    if (isGitHubApi) {
        logUpdate(QStringLiteral("清单来自 GitHub API，无法验签 → Unverified"));
        const UpdateCheckDecision decision = decide(m_currentVersion, m_pendingManifest);
        UpdateCheckResult result{decision.status, decision.message, true, m_pendingManifest,
                                 m_pendingManifest.version};
        result.trust = ManifestTrust::Unverified;
        result.trustMessage = QStringLiteral(
            "这份信息来自 GitHub API，不带官方签名，只能提示有新版本；"
            "请点「查看更新说明」到发布页手动下载。");
        finishWith(result);
        return;
    }

    if (m_pendingManifest.rawBytes.isEmpty()) {
        logUpdate(QStringLiteral("清单缺少原始字节，无法验签 → Unverified"));
        const UpdateCheckDecision decision = decide(m_currentVersion, m_pendingManifest);
        UpdateCheckResult result{decision.status, decision.message, true, m_pendingManifest,
                                 m_pendingManifest.version};
        result.trust = ManifestTrust::Unverified;
        result.trustMessage = QStringLiteral("清单缺少原始内容，无法验签。");
        finishWith(result);
        return;
    }

    const QUrl signatureUrl(usedSource + QStringLiteral(".sig"));
    logUpdate(QStringLiteral("取签名：%1").arg(signatureUrl.toString()));
    QNetworkRequest request{signatureUrl};
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute,
                         QNetworkRequest::NoLessSafeRedirectPolicy);
    request.setHeader(QNetworkRequest::UserAgentHeader, QStringLiteral("leap-updater/1.0"));

    m_fetchingSignature = true;
    m_reply = m_manager->get(request);
    connect(m_reply, &QNetworkReply::finished, this, &UpdateChecker::onSignatureFinished);
    m_timeout->start(kRequestTimeoutMs);
}

void UpdateChecker::onSignatureFinished() {
    m_timeout->stop();

    QNetworkReply* reply = qobject_cast<QNetworkReply*>(sender());
    if (!reply) {
        return;
    }
    m_reply = nullptr;
    m_fetchingSignature = false;

    const int httpStatus = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    const QByteArray signature = reply->readAll();
    const bool transportOk = reply->error() == QNetworkReply::NoError && httpStatus == 200;
    reply->deleteLater();

    const UpdateCheckDecision decision = decide(m_currentVersion, m_pendingManifest);
    UpdateCheckResult result{decision.status, decision.message, true, m_pendingManifest,
                             m_pendingManifest.version};

    if (!transportOk) {
        // 拿不到签名不等于清单是假的 —— 可能只是还没发布 .sig。
        // 但不能据此自动更新，降级为"只提示"。
        logUpdate(QStringLiteral("取签名失败（HTTP %1，错误 %2）→ Unverified")
                      .arg(httpStatus)
                      .arg(static_cast<int>(reply->error())));
        result.trust = ManifestTrust::Unverified;
        result.trustMessage = QStringLiteral(
            "没有取到清单签名（服务器未提供或网络失败），无法确认来源。"
            "请点「查看更新说明」到发布页手动下载。");
        finishWith(result);
        return;
    }

    const SignatureVerdict verdict =
        verifyManifestSignature(m_pendingManifest.rawBytes, signature);
    if (verdict.ok) {
        logUpdate(QStringLiteral("验签通过 → Verified"));
        result.trust = ManifestTrust::Verified;
        result.trustMessage = QStringLiteral("更新清单签名有效，来源可信。");
    } else {
        // 签名对不上是最严重的情况：清单在传输中被改过，或者服务器被换了。
        // 即使版本号看起来正常也必须拒绝自动更新。
        logUpdate(QStringLiteral("验签失败 → BadSignature：%1").arg(verdict.message));
        result.status = UpdateStatus::Failed;
        result.message = QStringLiteral("更新清单签名校验失败：%1").arg(verdict.message);
        result.trust = ManifestTrust::BadSignature;
        result.trustMessage = result.message;
    }
    finishWith(result);
}

void UpdateChecker::finishWith(const UpdateCheckResult& result) {
    m_checking = false;
    m_timeout->stop();
    logUpdate(QStringLiteral("检查结束：status=%1，trust=%2，latest=%3，message=%4")
                  .arg(static_cast<int>(result.status))
                  .arg(QLatin1String(trustLabel(result.trust)))
                  .arg(result.latestVersion.isEmpty() ? QStringLiteral("-")
                                                      : result.latestVersion)
                  .arg(result.message));
    emit resultReady(result);
}

} // namespace leap::update
