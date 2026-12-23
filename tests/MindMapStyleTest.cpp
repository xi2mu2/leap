#include "../MindMapStyle.h"
#include <QCoreApplication>
#include <QJsonObject>
#include <QDebug>

#define CHECK(condition) do { if (!(condition)) { qCritical() << "Failed:" << #condition; return 1; } } while (false)

int main(int argc, char** argv) {
    QCoreApplication app(argc, argv);
    MindMapStyle style;
    CHECK(style.borderFollowsFill);
    CHECK(style.borderWidth == 4);
    style.fillColor = QColor("#123456");
    style.borderColor = QColor("#abcdef");
    CHECK(style.effectiveBorderColor() == style.fillColor);

    style.borderFollowsFill = false;
    CHECK(style.effectiveBorderColor() == style.borderColor);
    const MindMapStyle restored = MindMapStyle::fromJson(style.toJson());
    CHECK(!restored.borderFollowsFill);
    CHECK(restored.borderWidth == 4);
    CHECK(restored.effectiveBorderColor() == style.borderColor);

    QJsonObject legacy = style.toJson();
    legacy.remove("borderFollowsFill");
    legacy.remove("borderWidth");
    CHECK(MindMapStyle::fromJson(legacy).borderFollowsFill);
    legacy["borderColor"] = legacy["fillColor"];
    CHECK(MindMapStyle::fromJson(legacy).borderFollowsFill);
    CHECK(MindMapStyle::fromJson(legacy).borderWidth == 4);

    legacy["borderWidth"] = 99;
    CHECK(MindMapStyle::fromJson(legacy).borderWidth == 12);

    // 字重往返与旧文件缺字段回退：旧文件没有 fontWeight，必须保持 400。
    style.fontWeight = 700;
    CHECK(MindMapStyle::fromJson(style.toJson()).fontWeight == 700);
    QJsonObject legacyWeight = style.toJson();
    legacyWeight.remove("fontWeight");
    CHECK(MindMapStyle::fromJson(legacyWeight).fontWeight == 400);

    // 新建文档默认：江城圆体，根 / 1 级 700，2 级及以下、概要 400，彩虹开启且为经典彩虹。
    const MindMapLevelStyles defaults;
    CHECK(defaults.root.fontFamily == QStringLiteral("JiangChengYuanTi"));
    CHECK(defaults.root.fontWeight == 700);
    CHECK(defaults.firstChild.fontFamily == QStringLiteral("JiangChengYuanTi"));
    CHECK(defaults.firstChild.fontWeight == 700);
    CHECK(defaults.deeper.fontFamily == QStringLiteral("JiangChengYuanTi"));
    CHECK(defaults.deeper.fontWeight == 400);
    CHECK(defaults.summary.fontFamily == QStringLiteral("JiangChengYuanTi"));
    CHECK(defaults.summary.fontWeight == 400);
    CHECK(defaults.rainbow.enabled);
    CHECK(defaults.rainbow.paletteName == QStringLiteral("经典彩虹"));
    const auto presets = MindMapRainbowStyle::presets();
    bool foundClassic = false;
    for (const auto& preset : presets) {
        if (preset.name != QStringLiteral("经典彩虹")) continue;
        foundClassic = true;
        CHECK(defaults.rainbow.colors == preset.colors);
        CHECK(defaults.rainbow.branchStyles == preset.branchStyles);
    }
    CHECK(foundClassic);
    CHECK(defaults.rainbow.branchStyles.value(MindMapRainbowStyle::branchStyleKey(0, 1)).textColor ==
          QColor(Qt::white));

    // 旧文件缺字段时不能继承新默认：字体、字重、彩虹关闭与宝石色卡都回到旧版。
    QJsonObject legacyLevels = defaults.toJson();
    legacyLevels.remove("root");
    legacyLevels.remove("firstChild");
    legacyLevels.remove("deeper");
    legacyLevels.remove("summary");
    legacyLevels.remove("rainbow");
    const MindMapLevelStyles legacyRestored = MindMapLevelStyles::fromJson(legacyLevels);
    CHECK(legacyRestored.root.fontFamily == QStringLiteral("Microsoft YaHei"));
    CHECK(legacyRestored.root.fontWeight == 400);
    CHECK(legacyRestored.firstChild.fontWeight == 400);
    CHECK(legacyRestored.deeper.fontWeight == 400);
    CHECK(legacyRestored.summary.fontWeight == 400);
    CHECK(!legacyRestored.rainbow.enabled);
    CHECK(legacyRestored.rainbow.paletteName == QStringLiteral("宝石"));

    // 显式保存的新样式读回后保持新值。
    const MindMapLevelStyles roundtrip = MindMapLevelStyles::fromJson(defaults.toJson());
    CHECK(roundtrip.root.fontFamily == QStringLiteral("JiangChengYuanTi"));
    CHECK(roundtrip.root.fontWeight == 700);
    CHECK(roundtrip.firstChild.fontWeight == 700);
    CHECK(roundtrip.deeper.fontWeight == 400);
    CHECK(roundtrip.summary.fontWeight == 400);
    CHECK(roundtrip.rainbow.enabled);
    CHECK(roundtrip.rainbow.paletteName == QStringLiteral("经典彩虹"));
    return 0;
}
