#pragma once

#include <QByteArray>
#include <QDateTime>
#include <QString>
#include <QStringList>
#include <QVector>

namespace leap::update {

// 清单里的单个可下载产物。P1 只解析不下载，P2 起会用这里的 url / size / sha256。
struct UpdateAsset {
    QString url;           // 稳定下载地址（GitHub 上用 release 页面地址，别用带时效签名的临时地址）
    QStringList mirrors;   // 备用镜像，按顺序尝试
    qint64 size = 0;       // 字节数，0 表示清单未提供
    QString sha256;        // 小写十六进制；空表示清单未提供（P2 会拒绝无校验的下载）
};

// 网盘分享入口。只用于展示和手动打开浏览器，**不能**放进 UpdateAsset::mirrors ——
// 网盘分享页返回的是 HTML，不是文件字节，下载器拿它当镜像会 SHA-256 校验失败，
// 反而把正常下载链路带坏。
struct UpdateNetdisk {
    QString url;  // 分享页地址，例如 https://pan.baidu.com/s/1xxxx
    QString pwd;  // 提取码；网盘链接若自带 ?pwd= 参数，这里可以留空
};

// 一份「检查更新」的结果清单，对应发布流程里生成的 latest.json。
//
// schema 固定为 1，字段：
//   {
//     "schema": 1,
//     "channel": "stable",
//     "version": "2.17.4",              // 不带 v
//     "displayVersion": "v2.17.4",      // 带 v，仅用于展示
//     "releasedAt": "2026-11-27T10:11:46Z",
//     "minSupportedVersion": "2.14.0",
//     "notes": "## ...",
//     "releaseUrl": "https://.../releases/tag/v2.17.4",
//     "netdisk": {
//       "url": "https://pan.baidu.com/s/1xxxx",  // 可选，手动下载入口
//       "pwd": "abcd"                            // 可选，提取码
//     },
//     "assets": {
//       "portable": { "url": "...", "mirrors": [], "size": 24216873, "sha256": "..." },
//       "installer": { "url": "...", "mirrors": [], "size": 19474819, "sha256": "..." }
//     }
//   }
//
// 解析刻意保持宽容：字段缺失时用空值而不是报错，只有 version 缺失或非法才算
// 清单不可用——因为检查更新面对的是远端数据，任何一条源返回的异常结构
// 都不应该让整个检查流程崩掉。
struct UpdateManifest {
    int schema = 0;
    QString channel;
    QString version;             // 已 normalizeVersion，保证不带前导 v
    QString displayVersion;      // 带 v 的展示串；清单没写就按 "v" + version 补
    QDateTime releasedAt;        // UTC；解析失败则为无效时间
    QString minSupportedVersion;
    QString notes;
    QString releaseUrl;
    UpdateNetdisk netdisk;          // 可选的网盘手动下载入口；清单没写则 url 为空
    QVector<UpdateAsset> assets;

    // 清单里是否带可用的网盘入口。
    bool hasNetdisk() const { return !netdisk.url.trimmed().isEmpty(); }

    // 清单的原始字节。验签必须针对"服务器发来的那串字节"，
    // 而不是重新序列化一份 —— 任何字段顺序、空格、编码差异都会让签名对不上。
    // 空表示这份清单不是从网络解析来的（比如单元测试手工构造）。
    QByteArray rawBytes;

    bool isValid() const { return !version.isEmpty(); }

    // 解析 latest.json。解析失败返回的清单 isValid() == false，error 里写原因。
    static UpdateManifest parse(const QByteArray& json, QString* error = nullptr);

    // 把 GitHub Releases API 的 JSON（api.github.com/.../releases/latest）
    // 转成同一份清单结构，作为官方 latest.json 还没发布时的兜底源。
    // 只取版本、发布时间、说明与两个产物地址，其余字段留空。
    static UpdateManifest parseGitHubRelease(const QByteArray& json, QString* error = nullptr);

    // 找某个类型的资产（"portable" / "installer"）。找不到返回 nullptr。
    const UpdateAsset* findAsset(const QString& kind) const;
};

} // namespace leap::update
