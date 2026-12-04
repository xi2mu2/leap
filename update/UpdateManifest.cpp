#include "update/UpdateManifest.h"

#include "update/VersionCompare.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonParseError>
#include <QJsonValue>

namespace leap::update {
namespace {

QString readString(const QJsonObject& object, const QString& key) {
    const QJsonValue value = object.value(key);
    return value.isString() ? value.toString() : QString();
}

qint64 readInt64(const QJsonObject& object, const QString& key) {
    const QJsonValue value = object.value(key);
    if (value.isDouble()) {
        return static_cast<qint64>(value.toDouble());
    }
    return 0;
}

bool readBool(const QJsonObject& object, const QString& key) {
    const QJsonValue value = object.value(key);
    return value.isBool() ? value.toBool() : false;
}

// 网盘手动下载入口：可选字段，缺失或类型不对就整块留空（宽容解析）。
UpdateNetdisk readNetdisk(const QJsonObject& object) {
    UpdateNetdisk netdisk;
    const QJsonValue value = object.value(QStringLiteral("netdisk"));
    if (!value.isObject()) {
        return netdisk;
    }
    const QJsonObject sub = value.toObject();
    netdisk.url = readString(sub, QStringLiteral("url"));
    netdisk.pwd = readString(sub, QStringLiteral("pwd"));
    return netdisk;
}

QDateTime readDateTime(const QJsonObject& object, const QString& key) {
    const QString text = readString(object, key);
    if (text.isEmpty()) {
        return QDateTime();
    }
    // 兼容 "2026-11-27T10:11:46Z" 与带时区偏移的写法。
    const QDateTime parsed = QDateTime::fromString(text, Qt::ISODate);
    return parsed.isValid() ? parsed.toUTC() : QDateTime();
}

// 资产既可以是对象形式（按 portable/installer 分类），也可以是数组形式
// （GitHub API 那种），这里统一收成 QVector<UpdateAsset>。
QVector<UpdateAsset> readAssets(const QJsonValue& value) {
    QVector<UpdateAsset> assets;

    if (value.isObject()) {
        // 必须先落到一个具名对象上再取迭代器。直接写
        // for (it = value.toObject().begin(); it != value.toObject().end()) 会得到
        // 两个不同的临时对象，迭代器指向已销毁的临时，解引用就是野指针。
        const QJsonObject objectMap = value.toObject();
        for (auto it = objectMap.begin(); it != objectMap.end(); ++it) {
            if (!it.value().isObject()) {
                continue;
            }
            const QJsonObject object = it.value().toObject();
            UpdateAsset asset;
            asset.url = readString(object, QStringLiteral("url"));
            asset.size = readInt64(object, QStringLiteral("size"));
            asset.sha256 = readString(object, QStringLiteral("sha256"));
            const QJsonArray mirrors = object.value(QStringLiteral("mirrors")).toArray();
            for (const QJsonValue& mirror : mirrors) {
                const QString url = mirror.toString();
                if (!url.isEmpty()) {
                    asset.mirrors.append(url);
                }
            }
            if (!asset.url.isEmpty()) {
                assets.append(asset);
            }
        }
        return assets;
    }

    if (value.isArray()) {
        for (const QJsonValue& item : value.toArray()) {
            if (!item.isObject()) {
                continue;
            }
            const QJsonObject object = item.toObject();
            UpdateAsset asset;
            // GitHub API 用 browser_download_url 作为下载地址，latest.json 用 url。
            asset.url = readString(object, QStringLiteral("url"));
            if (asset.url.isEmpty()) {
                asset.url = readString(object, QStringLiteral("browser_download_url"));
            }
            asset.size = readInt64(object, QStringLiteral("size"));
            asset.sha256 = readString(object, QStringLiteral("sha256"));
            if (!asset.url.isEmpty()) {
                assets.append(asset);
            }
        }
    }
    return assets;
}

} // namespace

UpdateManifest UpdateManifest::parse(const QByteArray& json, QString* error) {
    UpdateManifest manifest;

    QJsonParseError parseError;
    const QJsonDocument document = QJsonDocument::fromJson(json, &parseError);
    if (parseError.error != QJsonParseError::NoError || !document.isObject()) {
        if (error) {
            *error = QStringLiteral("清单不是合法的 JSON 对象：%1").arg(parseError.errorString());
        }
        return manifest;
    }

    const QJsonObject root = document.object();
    manifest.schema = static_cast<int>(readInt64(root, QStringLiteral("schema")));
    manifest.channel = readString(root, QStringLiteral("channel"));
    manifest.version = normalizeVersion(readString(root, QStringLiteral("version")));
    manifest.displayVersion = readString(root, QStringLiteral("displayVersion"));
    manifest.releasedAt = readDateTime(root, QStringLiteral("releasedAt"));
    manifest.minSupportedVersion =
        normalizeVersion(readString(root, QStringLiteral("minSupportedVersion")));
    manifest.notes = readString(root, QStringLiteral("notes"));
    manifest.releaseUrl = readString(root, QStringLiteral("releaseUrl"));
    manifest.netdisk = readNetdisk(root);
    manifest.assets = readAssets(root.value(QStringLiteral("assets")));

    if (manifest.displayVersion.isEmpty() && !manifest.version.isEmpty()) {
        manifest.displayVersion = QStringLiteral("v") + manifest.version;
    }

    if (manifest.version.isEmpty()) {
        if (error) {
            *error = QStringLiteral("清单里缺少 version 字段");
        }
        return manifest;
    }
    if (error) {
        error->clear();
    }
    // 记下原始字节，验签要用它 —— 重新序列化会改变字节，签名必然对不上。
    manifest.rawBytes = json;
    return manifest;
}

UpdateManifest UpdateManifest::parseGitHubRelease(const QByteArray& json, QString* error) {
    UpdateManifest manifest;

    QJsonParseError parseError;
    const QJsonDocument document = QJsonDocument::fromJson(json, &parseError);
    if (parseError.error != QJsonParseError::NoError || !document.isObject()) {
        if (error) {
            *error = QStringLiteral("GitHub 返回的不是合法 JSON：%1").arg(parseError.errorString());
        }
        return manifest;
    }

    const QJsonObject root = document.object();
    manifest.version = normalizeVersion(readString(root, QStringLiteral("tag_name")));
    manifest.displayVersion = readString(root, QStringLiteral("name"));
    manifest.releasedAt = readDateTime(root, QStringLiteral("published_at"));
    manifest.notes = readString(root, QStringLiteral("body"));
    manifest.releaseUrl = readString(root, QStringLiteral("html_url"));
    manifest.channel = readBool(root, QStringLiteral("prerelease"))
                            ? QStringLiteral("prerelease")
                            : QStringLiteral("stable");

    // GitHub API 的产物是数组，按文件名猜类型：带 setup 的是安装版，其余算免安装包。
    const QVector<UpdateAsset> assets = readAssets(root.value(QStringLiteral("assets")));
    for (const UpdateAsset& asset : assets) {
        const QString name = asset.url;
        if (name.contains(QLatin1String("-setup"))) {
            manifest.assets.append(asset);  // 安装版排在免安装包前面
        }
    }
    for (const UpdateAsset& asset : assets) {
        if (!asset.url.contains(QLatin1String("-setup"))) {
            manifest.assets.append(asset);
        }
    }

    if (manifest.displayVersion.isEmpty() && !manifest.version.isEmpty()) {
        manifest.displayVersion = QStringLiteral("v") + manifest.version;
    }

    if (manifest.version.isEmpty()) {
        if (error) {
            *error = QStringLiteral("GitHub 返回里没有 tag_name");
        }
        return manifest;
    }
    if (error) {
        error->clear();
    }
    return manifest;
}

const UpdateAsset* UpdateManifest::findAsset(const QString& kind) const {
    // 按清单里出现的顺序找，安装版通常排在前面。
    for (const UpdateAsset& asset : assets) {
        if (asset.url.contains(QLatin1String("-setup"))) {
            if (kind == QLatin1String("installer")) {
                return &asset;
            }
        } else if (kind == QLatin1String("portable")) {
            return &asset;
        }
    }
    // 兜底：清单只给了一个产物时，两种类型都指向它，避免 P2 找不到下载地址。
    if (!assets.isEmpty()) {
        return &assets.first();
    }
    return nullptr;
}

} // namespace leap::update
