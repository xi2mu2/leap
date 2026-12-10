// 更新清单解析的回归测试。
//
// 检查更新会依次尝试两个源：官方 latest.json 与 GitHub Releases API。
// 两者的字段名、结构都不同（assets 是对象 vs 数组、版本在 version vs tag_name），
// 解析层一旦认错字段，界面就会在明明有新版本时显示"检查失败"。
// 这里用真实的响应形状各覆盖一遍，另外把"解析失败必须给出原因"钉死。

#include "update/UpdateManifest.h"

#include <QDebug>
#include <QString>

#define CHECK(condition) \
    do { if (!(condition)) { qCritical() << "Failed:" << #condition; return 1; } } while (false)


using leap::update::UpdateManifest;

namespace {

// 官方 latest.json 的典型形状（发布流程生成，字段完整、体积小、不限流）。
const char* const kLatestJson = R"({
    "schema": 1,
    "channel": "stable",
    "version": "2.17.4",
    "displayVersion": "v2.17.4",
    "releasedAt": "2026-11-27T10:11:46Z",
    "minSupportedVersion": "2.14.0",
    "notes": "## 2.17.4\n\n- 插件系统",
    "releaseUrl": "https://github.com/xi2mu2/leap/releases/tag/v2.17.4",
    "assets": {
        "portable": {
            "url": "https://github.com/xi2mu2/leap/releases/download/v2.17.4/leap-v2.17.4-win64.zip",
            "mirrors": ["https://mirror.example.com/leap-v2.17.4-win64.zip"],
            "size": 24216873,
            "sha256": "aa11bb22cc33dd44ee55ff6600112233445566778899aabbccddeeff0011"
        },
        "installer": {
            "url": "https://github.com/xi2mu2/leap/releases/download/v2.17.4/leap-2.17.4-setup.exe",
            "mirrors": [],
            "size": 19474819,
            "sha256": "00112233445566778899aabbccddeeff00112233445566778899aabbccddeeff"
        }
    }
})";

// GitHub Releases API 的典型响应（assets 是数组，用 browser_download_url）。
const char* const kGitHubJson = R"({
    "tag_name": "v2.17.4",
    "name": "leap v2.17.4",
    "published_at": "2026-11-27T10:11:46Z",
    "prerelease": false,
    "draft": false,
    "html_url": "https://github.com/xi2mu2/leap/releases/tag/v2.17.4",
    "body": "## 2.17.4\n\n- 插件系统",
    "assets": [
        {
            "name": "leap-2.17.4-setup.exe",
            "browser_download_url": "https://github.com/xi2mu2/leap/releases/download/v2.17.4/leap-2.17.4-setup.exe",
            "size": 19474819
        },
        {
            "name": "leap-v2.17.4-win64.zip",
            "browser_download_url": "https://github.com/xi2mu2/leap/releases/download/v2.17.4/leap-v2.17.4-win64.zip",
            "size": 24216873
        }
    ]
})";

} // namespace

static int run() {
    // ---- 1. 官方 latest.json ----
    QString error;
    UpdateManifest manifest = UpdateManifest::parse(QByteArray(kLatestJson), &error);
    CHECK(error.isEmpty());
    CHECK(manifest.isValid());
    CHECK(manifest.schema == 1);
    CHECK(manifest.channel == QLatin1String("stable"));
    // version 必须被归一化：不带前导 v，否则和本地版本比较会永远不相等。
    CHECK(manifest.version == QStringLiteral("2.17.4"));
    CHECK(!manifest.version.startsWith(QLatin1Char('v')));
    CHECK(manifest.displayVersion == QStringLiteral("v2.17.4"));
    CHECK(manifest.releasedAt.isValid());
    // 发布时间必须按 UTC 解析正确，否则界面上显示的日期会差一天。
    CHECK(manifest.releasedAt.toUTC().date() == QDate(2026, 11, 27));
    CHECK(manifest.releasedAt.toUTC().time().hour() == 10);
    CHECK(manifest.minSupportedVersion == QStringLiteral("2.14.0"));
    CHECK(!manifest.notes.isEmpty());
    CHECK(manifest.releaseUrl.contains(QLatin1String("releases/tag/v2.17.4")));
    CHECK(manifest.assets.size() == 2);

    // 资产字段完整：url / size / sha256 都要拿到，P2 下载校验就靠这几个。
    const auto* installer = manifest.findAsset(QStringLiteral("installer"));
    CHECK(installer != nullptr);
    CHECK(installer->url.contains(QLatin1String("-setup.exe")));
    CHECK(installer->size == 19474819);
    CHECK(installer->sha256.length() == 64);

    const auto* portable = manifest.findAsset(QStringLiteral("portable"));
    CHECK(portable != nullptr);
    CHECK(portable->url.contains(QLatin1String("-win64.zip")));
    CHECK(portable->size == 24216873);
    CHECK(portable->mirrors.size() == 1);
    CHECK(!portable->mirrors.first().isEmpty());

    // ---- 2. displayVersion 缺失时按 v + version 补 ----
    const char* const kNoDisplay = R"({ "version": "2.17.4" })";
    UpdateManifest noDisplay = UpdateManifest::parse(QByteArray(kNoDisplay), &error);
    CHECK(noDisplay.isValid());
    CHECK(noDisplay.displayVersion == QStringLiteral("v2.17.4"));
    CHECK(noDisplay.releasedAt.isValid() == false);

    // ---- 3. 缺 version 的清单不可用，且必须给出原因 ----
    const char* const kNoVersion = R"({ "schema": 1, "channel": "stable" })";
    UpdateManifest noVersion = UpdateManifest::parse(QByteArray(kNoVersion), &error);
    CHECK(!noVersion.isValid());
    CHECK(!error.isEmpty());

    // ---- 4. 非法 JSON 不可用 ----
    UpdateManifest bad = UpdateManifest::parse(QByteArray("{ not json"), &error);
    CHECK(!bad.isValid());
    CHECK(!error.isEmpty());

    // ---- 5. GitHub Releases API ----
    error.clear();
    UpdateManifest github = UpdateManifest::parseGitHubRelease(QByteArray(kGitHubJson), &error);
    CHECK(error.isEmpty());
    CHECK(github.isValid());
    CHECK(github.version == QStringLiteral("2.17.4"));
    CHECK(github.displayVersion == QStringLiteral("leap v2.17.4"));
    CHECK(github.releasedAt.isValid());
    CHECK(github.notes.contains(QStringLiteral("插件系统")));
    CHECK(github.releaseUrl.contains(QLatin1String("releases/tag/v2.17.4")));
    CHECK(github.channel == QLatin1String("stable"));

    // assets 数组解析：浏览器下载地址要落到 url 上，安装版排在前面。
    CHECK(github.assets.size() == 2);
    CHECK(github.assets.first().url.contains(QLatin1String("-setup.exe")));
    CHECK(github.assets.last().url.contains(QLatin1String("-win64.zip")));

    const auto* ghInstaller = github.findAsset(QStringLiteral("installer"));
    const auto* ghPortable = github.findAsset(QStringLiteral("portable"));
    CHECK(ghInstaller != nullptr);
    CHECK(ghPortable != nullptr);
    CHECK(ghInstaller != ghPortable);
    CHECK(ghInstaller->size == 19474819);
    CHECK(ghPortable->size == 24216873);

    // ---- 6. GitHub 预发布要能识别，避免把预发布当稳定版推给用户 ----
    const char* const kPrerelease = R"({
        "tag_name": "v2.18.0-rc1", "name": "leap v2.18.0-rc1",
        "published_at": "2026-11-27T10:11:46Z", "prerelease": true,
        "html_url": "https://github.com/xi2mu2/leap/releases/tag/v2.18.0-rc1", "body": "",
        "assets": []
    })";
    UpdateManifest pre = UpdateManifest::parseGitHubRelease(QByteArray(kPrerelease), &error);
    CHECK(pre.isValid());
    CHECK(pre.channel == QLatin1String("prerelease"));

    // ---- 7. 空清单 / 空资产不崩，findAsset 返回 nullptr ----
    UpdateManifest empty = UpdateManifest::parse(QByteArray("{}"), &error);
    CHECK(!empty.isValid());
    CHECK(empty.findAsset(QStringLiteral("installer")) == nullptr);
    CHECK(empty.findAsset(QStringLiteral("portable")) == nullptr);

    // ---- 7b. GitHub API 路径要保留原始字节（日志靠它报真实字节数） ----
    //
    // 走 API 兜底时 trust 固定为 Unverified，不会拿这些字节去验签 ——
    // 签名只对 latest.json 成立。但如果这里不赋值，日志里"字节=0"就会
    // 让人误以为响应是空的，排查时平白多绕一圈。
    CHECK(pre.rawBytes.isEmpty() == false);
    CHECK(pre.rawBytes == QByteArray(kPrerelease));

    // ---- 8. 网盘入口：可选字段，有则解析，无则整块留空 ----
    //
    // 这是国内用户的开加速器替代路径，属于清单里的「展示用」字段：只用来
    // 拼界面上的链接和提取码，绝不进 UpdateAsset::mirrors（分享页返回 HTML，
    // 下载器当镜像会 SHA-256 校验失败）。
    CHECK(!empty.hasNetdisk());
    CHECK(empty.netdisk.url.isEmpty());
    CHECK(empty.netdisk.pwd.isEmpty());

    const char* const kWithNetdisk = R"({
        "schema": 1, "version": "2.18.0", "channel": "stable",
        "netdisk": { "url": "https://pan.baidu.com/s/1AbCdEf", "pwd": "x7k2" },
        "assets": { "installer": { "url": "https://example.com/leap-setup.exe",
                                   "size": 10, "sha256": "aa" } }
    })";
    UpdateManifest withNetdisk = UpdateManifest::parse(QByteArray(kWithNetdisk), &error);
    CHECK(withNetdisk.isValid());
    CHECK(withNetdisk.hasNetdisk());
    CHECK(withNetdisk.netdisk.url == QLatin1String("https://pan.baidu.com/s/1AbCdEf"));
    CHECK(withNetdisk.netdisk.pwd == QLatin1String("x7k2"));
    // 网盘地址不能混进资产列表：否则下载器会把它当镜像去下 HTML。
    CHECK(withNetdisk.assets.size() == 1);
    CHECK(!withNetdisk.assets.first().url.contains(QLatin1String("pan.baidu.com")));
    for (const auto& asset : withNetdisk.assets) {
        for (const QString& mirror : asset.mirrors) {
            CHECK(!mirror.contains(QLatin1String("pan.baidu.com")));
        }
    }

    // 只有链接没有提取码也要能用（有些网盘把 pwd 写在链接里）。
    const char* const kNetdiskNoPwd = R"({
        "version": "2.18.0",
        "netdisk": { "url": "https://pan.baidu.com/s/1NoPwd?pwd=auto" }
    })";
    UpdateManifest noPwd = UpdateManifest::parse(QByteArray(kNetdiskNoPwd), &error);
    CHECK(noPwd.isValid());
    CHECK(noPwd.hasNetdisk());
    CHECK(noPwd.netdisk.pwd.isEmpty());

    // netdisk 是半个错误类型（字符串 / 数组）时不能崩，也不能把 url 猜出来。
    const char* const kBadNetdisk = R"({ "version": "2.18.0", "netdisk": "https://x" })";
    UpdateManifest badNetdisk = UpdateManifest::parse(QByteArray(kBadNetdisk), &error);
    CHECK(badNetdisk.isValid());
    CHECK(!badNetdisk.hasNetdisk());

    // GitHub API 的响应里没有 netdisk 字段（网盘入口在 latest.json 附件里），
    // 所以 API 路径拿到 Netdisk 为空是正常的；但如果某个镜像把两者合并返回，
    // 这里也不该崩、该正常解析出来。
    const char* const kApiMergedNetdisk = R"({
        "tag_name": "v2.18.6", "name": "leap v2.18.6",
        "published_at": "2026-12-04T07:37:41Z", "prerelease": false,
        "html_url": "https://github.com/xi2mu2/leap/releases/tag/v2.18.6",
        "body": "notes",
        "netdisk": { "url": "https://wwbjb.lanzout.com/iQyQ64ifcuej", "pwd": "4zby" },
        "assets": []
    })";
    UpdateManifest apiMerged =
        UpdateManifest::parseGitHubRelease(QByteArray(kApiMergedNetdisk), &error);
    CHECK(apiMerged.isValid());
    CHECK(apiMerged.hasNetdisk());
    CHECK(apiMerged.netdisk.pwd == QLatin1String("4zby"));
    CHECK(pre.hasNetdisk() == false);

    qInfo() << "update manifest tests passed";
    return 0;
}

int main() { return run(); }
