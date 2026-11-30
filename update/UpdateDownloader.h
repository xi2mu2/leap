#pragma once

#include "update/UpdateManifest.h"

#include <QByteArray>
#include <QMetaType>
#include <QObject>
#include <QString>
#include <QStringList>

class QFile;
class QNetworkAccessManager;
class QNetworkReply;
class QTimer;

namespace leap::update {

// 下载进度。UI 按这个结构刷新进度条，不自己算百分比 ——
// 总大小可能来自清单、也可能来自响应头、还可能未知，三种情况要统一处理。
struct DownloadProgress {
    qint64 received = 0;
    qint64 total = 0;      // 0 表示未知（此时 received 只能当"已下载"展示）
    int percent = -1;      // -1 表示无法计算百分比
};

// 下载结果。成功时文件已落盘并通过校验，可以直接交给安装器。
struct DownloadResult {
    bool ok = false;
    QString filePath;
    QString message;
    QString sha256;        // 实际算出来的
};

// 更新包的下载器：流式写盘 + SHA-256 校验 + 可取消 + 多镜像回退。
//
// 为什么边下边写而不是全部收到内存里：安装包约 20~25 MB，全放内存不是不行，
// 但一旦用户网络很差、下载拖到几百 MB（将来加资源包）就会爆；而且流式写
// 可以顺便算哈希，不必事后再读一遍文件。
//
// 校验失败一律删文件。半成品文件留在临时目录里比删掉更危险 ——
// 下次可能被误当成完整的包拿去安装。
class UpdateDownloader : public QObject {
    Q_OBJECT
public:
    explicit UpdateDownloader(QObject* parent = nullptr);
    ~UpdateDownloader() override;

    // 开始下载。kind 为 "installer" / "portable"，决定文件扩展名。
    // 目标目录不存在会自动创建。返回 false 表示连启动条件都不满足
    //（缺 url、缺 sha256 等），此时会同步发出 failed()。
    bool start(const UpdateAsset& asset, const QString& kind, const QString& targetDir);

    // 取消下载并删除半成品文件。已经完成的不受影响。
    void cancel();

    bool isRunning() const { return m_running; }
    QString filePath() const { return m_filePath; }

    // 校验性质：清单里没有 sha256 就拒绝下载，因为无法确认完整性。
    // 这是纯判断，测试可以直接覆盖。
    static bool assetIsDownloadable(const UpdateAsset& asset, QString* reason = nullptr);

signals:
    void progress(const leap::update::DownloadProgress& progress);
    void finished(const leap::update::DownloadResult& result);

private slots:
    void onReadyRead();
    void onReplyFinished();
    void onTimeout();

private:
    void startAttempt(int index);
    void abortCurrent();
    void failWith(const QString& message);
    void cleanupFile();

    QNetworkAccessManager* m_manager = nullptr;
    QNetworkReply* m_reply = nullptr;
    QTimer* m_timer = nullptr;
    QFile* m_file = nullptr;

    QStringList m_urls;      // 主地址 + 镜像，按顺序试
    int m_urlIndex = 0;
    QString m_filePath;
    QString m_expectedSha256;
    qint64 m_received = 0;
    qint64 m_total = 0;
    bool m_running = false;
    bool m_failed = false;

    // 空闲超时：不是整个下载的总时限（包大、网慢都不该被杀），
    // 而是"多久一个字节都没收到"才算卡死。
    static constexpr int kStallTimeoutMs = 30000;
};

} // namespace leap::update

// 下载进度/结果会走信号传递；声明成元类型后，排队连接和
// QMetaObject::invokeMethod 也能用。
Q_DECLARE_METATYPE(leap::update::DownloadProgress)
Q_DECLARE_METATYPE(leap::update::DownloadResult)
