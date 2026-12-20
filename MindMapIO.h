#pragma once

#include <QString>
#include <QJsonObject>
#include <QGraphicsScene>
#include <QHash>
#include <functional>
#include "MindMapStyle.h"

class MindMapNode;

// 思维导图文件 I/O 封装
class MindMapIO {
public:
    struct LoadProgress {
        enum class Stage { Parsing, BuildingNodes, Finalizing, Layout };
        Stage stage = Stage::Parsing;
        int current = 0;
        int total = 0;
        QString detail;
    };
    using LoadProgressCallback = std::function<bool(const LoadProgress&)>;
    static constexpr int CURRENT_VERSION = 12;
    static constexpr const char* FILE_FORMAT = "mindmap";

    static QJsonObject serialize(MindMapNode* root, const QString& idPrefix = "1");
    // 空根画布：只有一个空文本根节点，无 children/summaries。
    static QJsonObject createEmptyRootJson();
    // 单根 JSON 的基本校验（非空对象）；不在此处反序列化节点树。
    static bool isValidRootJson(const QJsonObject& root);
    static MindMapNode* deserialize(const QJsonObject& obj, QGraphicsScene* scene = nullptr,
                                    const LoadProgressCallback& progress = {});
    // errorMessage 非空时，失败原因会写进去（系统错误 + 路径诊断），
    // 便于「保存失败」弹窗把真正的原因告诉用户。
    static bool saveToFile(MindMapNode* root, const QString& filePath,
                           QString* errorMessage = nullptr);
    static MindMapNode* loadFromFile(const QString& filePath, QGraphicsScene* scene = nullptr,
                                     const LoadProgressCallback& progress = {});
    static QString fileFilter();
    static QString ensureExtension(const QString& filePath);

    // 位置式节点 ID（与文件里的 id 一致）：根 "1"、子 "1.2"、概要 "1.s1"。
    // 插件接口和关系连线都用这套 ID 定位节点；它随结构变化而移位，
    // 所以只在一次操作/快照内有效。
    static QString idForNode(const MindMapNode* node);
    // 整棵树（含概要节点）的 ID -> 节点映射。
    static QHash<QString, MindMapNode*> nodeIdMap(MindMapNode* root);

    // 加载（反序列化）期间为 true：applyStyle 此时不清除文件里显式保存的
    // 段落格式（对齐/行距），否则打开文件后用户设过的居中、行距会消失。
    static bool isLoading();

private:
    static int s_loadingDepth;
    struct LoadingScope {
        LoadingScope() { ++s_loadingDepth; }
        ~LoadingScope() { --s_loadingDepth; }
    };
};

