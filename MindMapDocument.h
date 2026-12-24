#pragma once

#include "CanvasBackground.h"

#include <QJsonObject>
#include <QString>
#include <QVector>
#include <functional>

// 一张画布的持久化数据：稳定 id、显示名、单根导图 JSON 与背景设置。
struct CanvasData {
    QString id;
    QString name;
    QJsonObject root;
    CanvasBackground background;
};

// 一个 .leap 文档包含至少一张画布。画布列表、名称与活动画布都在这里，
// 节点树/场景/撤销栈由上层运行时管理，本类只负责文档级数据和文件读写。
class MindMapDocument {
public:
    // 一张带现有默认节点树的画布，名“未命名”。
    static MindMapDocument createNew();
    // 打开文件期间的分阶段进度。Parser 阶段覆盖 JSON 解析（可能在读完整个
    // 文件之后持续较久），由调用方决定是否更新界面或请求取消。
    struct LoadProgress {
        enum class Stage { Reading, Parsing };
        Stage stage = Stage::Reading;
    };
    using LoadProgressCallback = std::function<bool(const LoadProgress&)>;
    // 读入旧单根或新多画布文件。失败时不修改 out，error 写入非空原因。
    // progress 在读取/解析前后回调；返回 false 表示用户取消，此时返回 false
    // 且 out 保持不变（error 为空）。
    static bool loadFromFile(const QString& path, MindMapDocument* out, QString* error,
                             const LoadProgressCallback& progress = {});

    // 总是写新多画布格式；不修改内存状态（const）。
    bool saveToFile(const QString& path, QString* error) const;

    QVector<CanvasData> canvases() const;              // 顺序即底部画布栏顺序
    const CanvasData* canvas(const QString& id) const;
    QString currentCanvasId() const;
    // 只改活动画布，不置脏；未知 id 不改任何状态并返回 false。
    bool setCurrentCanvasId(const QString& id);

    // 新增一张空根画布，插在当前画布之后并切过去。baseName 省略/空白时为“未命名”。
    QString addCanvas(const QString& baseName = QStringLiteral("未命名"));
    // 底部“+”按钮：空根画布，无条件追加到列表末尾并切过去；命名规则同 addCanvas。
    QString appendCanvas(const QString& baseName = QStringLiteral("未命名"));
    bool renameCanvas(const QString& id, const QString& name);
    // 深拷贝源画布，插在源之后并切过去；源不存在时返回空字符串。
    QString duplicateCanvas(const QString& id);
    // 把画布移动到 targetIndex（0 起，按移动后的顺序）。只改顺序，不切换当前画布；
    // 位置没变时不置脏但仍返回 true；未知 id 或越界返回 false 且不改任何状态。
    bool moveCanvas(const QString& id, int targetIndex);
    // 最后一张拒绝删除；删除当前时切到相邻画布。返回是否删除。
    bool removeCanvas(const QString& id);
    // 回写运行时最新 root JSON；仅节点内容变化，不置文档脏。
    bool setCanvasRoot(const QString& id, const QJsonObject& root);

    // 画布背景：未知 id 返回默认背景；值不变时不置脏。
    const CanvasBackground& canvasBackground(const QString& id) const;
    bool setCanvasBackground(const QString& id, const CanvasBackground& background);
    // 「统一到所有画布」开关：随文档保存，默认开启；值不变时不置脏。
    bool backgroundUnified() const { return m_backgroundUnified; }
    bool setBackgroundUnified(bool unified);
    // 把同一背景应用到所有画布；任一变化就置脏。
    bool applyBackgroundToAllCanvases(const CanvasBackground& background);
    // 打开设置时拍快照，取消时恢复；数量不一致时返回 false。
    QVector<CanvasBackground> canvasBackgroundsSnapshot() const;
    bool restoreCanvasBackgrounds(const QVector<CanvasBackground>& backgrounds);

    // 仅画布列表/名称/顺序发生过未保存变更；节点编辑脏状态由上层撤销栈管理。
    bool isDirty() const;
    void setFileDirty(bool dirty);
    void markClean();

    QString filePath() const;
    void setFilePath(const QString& path);

private:
    int indexOf(const QString& id) const;
    QString nextCanvasName(const QString& base) const;
    QString newCanvasId() const;

    QVector<CanvasData> m_canvases;
    QString m_currentCanvasId;
    QString m_filePath;
    bool m_dirty = false;
    bool m_backgroundUnified = true;
};
