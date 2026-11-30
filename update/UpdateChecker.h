#pragma once

#include "update/UpdateManifest.h"

#include <QMetaType>
#include <QObject>
#include <QNetworkReply>
#include <QString>
#include <QStringList>

class QNetworkAccessManager;
class QTimer;
namespace leap::update {

// 清单的信任级别。决定用户能不能真的下载并安装。
//
// 为什么需要这个区分：GitHub Releases API 那条兜底源没有 detached 签名
// （它是 GitHub 自己生成的 JSON，我们签不到），所以「有更新」有两种情况：
// 官方签名清单说的，和只有 GitHub API 说的。前者可以自动下载安装，
// 后者只提示、引导去发布页手动处理 —— 否则等于给中间人留了后门。
enum class ManifestTrust {
    NotChecked,   // 还没验签（或这条源本来就不带签名）
    Verified,     // detached 签名校验通过
    Unverified,   // 拿到了清单，但没有可用签名
    BadSignature  // 有签名但校验失败：内容被篡改，必须拒绝
};

const char* trustLabel(ManifestTrust trust);

// 检查更新的状态。UI 只按这个枚举画状态灯与文案，不自己判断网络细节。
enum class UpdateStatus {
    Idle,              // 还没检查过
    Checking,          // 正在请求
    UpToDate,          // 已连接，当前就是最新
    UpdateAvailable,   // 已连接，远端有更高版本
    Offline,           // 连不上网络（DNS / 超时 / 证书 / 连接被拒）
    Failed             // 连上了，但返回的内容不可用（清单缺失、解析失败等）
};

struct UpdateCheckResult {
    UpdateStatus status = UpdateStatus::Idle;
    QString message;         // Offline / Failed 时的具体原因；成功时是给人看的说明
    bool hasManifest = false;
    UpdateManifest manifest; // 成功时填充，供 P2 下载使用
    QString latestVersion;   // 便捷字段，等于 manifest.version
    ManifestTrust trust = ManifestTrust::NotChecked;
    QString trustMessage;    // 验签失败的具体原因
};

// 纯判断逻辑：不碰网络，方便离线测试，也保证 UI 与网络路径用的是同一套规则。
struct UpdateCheckDecision {
    UpdateStatus status;
    QString message;
};

// 把 QNetworkReply 的网络错误翻译成人类可读的中文原因。
// 放在静态函数里，测试可以直接覆盖，不用真的发一次失败请求。
struct UpdateNetworkError {
    UpdateStatus status;
    QString message;
};

// 检查更新的执行者。P1 只做「只读检查 + 状态上报」，不下载、不安装；
// 网络细节（多源顺序尝试、超时、重定向、User-Agent）都收敛在这里，
// 设置页只负责按状态刷新界面。
class UpdateChecker : public QObject {
    Q_OBJECT
public:
    explicit UpdateChecker(QObject* parent = nullptr);
    ~UpdateChecker() override;

    // 内置的清单地址，按顺序尝试，第一个能解析出有效版本号的源胜出。
    // 顺序刻意把官方 latest.json 放前面：它字段完整、体积小、不限流；
    // GitHub API 放最后兜底，避免官方清单还没发布时检查直接失败。
    static QStringList defaultSources();

    void setSources(const QStringList& sources);
    QStringList sources() const { return m_sources; }

    // 是否正在请求。界面用它决定按钮该不该禁用。
    bool isChecking() const { return m_checking; }

    // 异步发起一次检查。重复调用会先终止上一次请求。
    void check(const QString& currentVersion);

    // 纯函数：根据当前版本与清单决定状态。
    static UpdateCheckDecision decide(const QString& currentVersion,
                                      const UpdateManifest& manifest);
    // 纯函数：网络错误 → 状态与文案。
    static UpdateNetworkError describeNetworkError(QNetworkReply::NetworkError error,
                                                   const QString& errorString);

signals:
    void resultReady(const leap::update::UpdateCheckResult& result);

private slots:
    void onReplyFinished();
    void onTimeout();
    void onSignatureFinished();

private:
    void startNext(const QString& currentVersion);
    void finishWith(const UpdateCheckResult& result);
    void abortCurrent();

    // 清单解析成功后调用：能签名就继续取 .sig 再收尾，不能签名就直接收尾。
    void resolveTrustThenFinish(const QString& usedSource);

    QNetworkAccessManager* m_manager = nullptr;
    QNetworkReply* m_reply = nullptr;
    QTimer* m_timeout = nullptr;
    QStringList m_sources;
    QString m_currentVersion;
    int m_attempt = 0;
    UpdateNetworkError m_lastNetworkError;
    bool m_sawNetworkError = false;
    bool m_checking = false;

    // 清单已解析、正在等 .sig 回包时的暂存。
    UpdateManifest m_pendingManifest;
    QString m_pendingSource;
    bool m_fetchingSignature = false;
};

} // namespace leap::update

// 允许把检查结果放进信号参数队列（跨线程排队连接）或 QVariant，
// 也让 QMetaObject::invokeMethod 的 Q_ARG 能构造这个类型。
Q_DECLARE_METATYPE(leap::update::UpdateCheckResult)
Q_DECLARE_METATYPE(leap::update::UpdateStatus)
Q_DECLARE_METATYPE(leap::update::ManifestTrust)
