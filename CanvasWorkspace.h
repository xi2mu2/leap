#pragma once

#include "MindMapStyle.h"
#include "MindMapIO.h"

#include <QJsonObject>
#include <QVector>
#include <QWidget>

class MindMapDocument;
class MindMapView;
class QGraphicsScene;
class QStackedWidget;
class QUndoStack;

// CanvasWorkspace 持有每张已加载画布独立的 QGraphicsScene / MindMapView / QUndoStack，
// 并用 QStackedWidget 只显示当前画布。未访问的画布只保留文档里的 root JSON，首次激活时才
// 反序列化并布局（懒加载）。本类不修改文档的 dirty 状态：节点编辑是否未保存由每张画布
// 自己的撤销栈是否 clean 决定，画布列表级变更由 MindMapDocument 负责。
class CanvasWorkspace : public QWidget {
    Q_OBJECT
public:
    explicit CanvasWorkspace(QWidget* parent = nullptr);
    ~CanvasWorkspace() override;

    // 释放旧的运行时，记录文档指针，然后只加载并显示 doc->currentCanvasId()。
    // doc 为空或当前 id 不存在时不创建任何运行时。除当前画布外的画布保持未加载。
    // 若 preloadCanvas() 已为这份文档的当前画布备好运行时，会直接接管而不重建。
    void setDocument(MindMapDocument* doc);

    // 激活画布：未知 id 返回 false 并停留在当前画布；未加载的画布在此时从文档 JSON
    // 反序列化、布局并创建视图与撤销栈。成功时更新 doc 当前画布、显示对应视图并发出
    // currentCanvasChanged（对当前画布重复激活是 no-op，不重建视图也不重复发信号）。
    bool activateCanvas(const QString& id);
    // 与 activateCanvas 相同，但把节点创建与布局进度交给 progress。失败时当前画布
    // 及其运行时保持不变（未加载画布不会留下半成品）。
    bool activateCanvasWithProgress(const QString& id,
                                    const MindMapIO::LoadProgressCallback& progress = {});
    bool isCanvasLoaded(const QString& id) const;

    // 为即将替换进工作区的文档预建一张画布的运行时（不改变当前文档、当前画布，不发
    // 信号）。成功后 setDocument() 会在 id 与 root 都匹配时接管它；不匹配时丢弃。
    // 失败时不留下任何运行时。
    bool preloadCanvas(const MindMapDocument& document, const QString& canvasId,
                       const MindMapIO::LoadProgressCallback& progress = {});
    // 丢弃尚未接管的预载运行时（打开失败时调用）。
    void discardPreloadedCanvas();

    // 销毁指定画布的运行时；若它是当前画布，先切到文档的当前画布（应由调用者在
    // removeCanvas 之后调用，使文档当前 id 已经指向相邻画布）。未知 id 为 no-op。
    // progress 用于相邻画布首次加载时的进度反馈。
    void releaseCanvas(const QString& id,
                       const MindMapIO::LoadProgressCallback& progress = {});

    // 释放所有运行时，不依赖文档当前 id。供打开/新建文档替换时使用。
    void releaseAll();

    // 将每个已加载画布当前的根节点序列化后写回文档。未加载画布保持文档中的原 JSON。
    // 任一回写失败（无根/文档已不包含该画布）时返回 false，但继续尝试其余画布。
    bool syncLoadedCanvases();

    // 已加载且撤销栈不 clean 时为 true；未加载的画布为 false。
    bool canvasHasUnsavedChanges(const QString& id) const;
    // 任一已加载画布有未保存修改时为 true；未加载画布不算（其内容仍以文档 JSON 为准）。
    bool hasAnyUnsavedCanvasChanges() const;
    int loadedCanvasCount() const;
    // 所有已加载视图（含隐藏画布）。供主题切换等文档级刷新遍历，不改变当前画布。
    QVector<MindMapView*> loadedViews() const;
    // 已加载视图与对应画布 id（画布背景等按画布同步时用）。
    QVector<QPair<QString, MindMapView*>> loadedViewEntries() const;

    // 把一套层级样式套到指定画布的已加载运行时上（未加载返回 false），并保持
    // 该画布的视野位置。供「应用到所有画布」按画布逐个套用。
    bool applyStylesToLoadedCanvas(const QString& id, const MindMapLevelStyles& styles);
    // 读取已加载画布根节点当前保存的层级样式；未加载返回 false。
    bool loadedCanvasStyles(const QString& id, MindMapLevelStyles* styles) const;

    // 将所有已加载画布的撤销栈标记为 clean（保存成功后调用）。未加载画布不受影响；
    // 每个真正发生状态变化的栈会如常触发 canvasModifiedChanged。
    void markAllLoadedCanvasesClean();

    QGraphicsScene* currentScene() const;
    MindMapView* currentView() const;
    QUndoStack* currentUndoStack() const;

signals:
    // 每个画布视图首次创建后、激活切换完成时触发一次（此时 currentView() 已是它）。
    void viewCreated(MindMapView* view);
    // 当前画布真正变化时触发；重复激活当前画布不触发；释放当前画布切走时触发。
    void currentCanvasChanged(const QString& id);
    // 某画布撤销栈的 clean 状态真正发生变化时触发；释放画布不触发。
    void canvasModifiedChanged(const QString& id, bool modified);

private:
    struct Runtime {
        QString id;
        QGraphicsScene* scene = nullptr;
        MindMapView* view = nullptr;
        QUndoStack* stack = nullptr;
    };

    Runtime* runtime(const QString& id) const;
    Runtime* currentRuntime() const;

    // 从文档 JSON 构建新运行时（场景、撤销栈、视图），并完成反序列化与布局；
    // 不加入 m_runtimes、不改变当前画布、不发信号。失败时清理临时对象并返回 nullptr。
    Runtime* buildRuntime(const QString& id, const QJsonObject& rootJson,
                          const MindMapIO::LoadProgressCallback& progress);
    // 运行时就绪后把它登记为可用画布并开始转发其撤销栈的 clean 状态。
    void registerRuntime(Runtime* rt);
    // 把已就绪的运行时设为当前画布并发出对应信号（不负责创建）。
    void installCurrentRuntime(Runtime* rt, bool created);
    // 释放所有当前文档的运行时，保留等待新文档接管的预载运行时。
    void releaseCurrentRuntimes();
    // 结束指定运行时可能的节点编辑与视图瞬态交互，不改撤销栈 clean 状态。
    void finishRuntimeInteractions(Runtime* rt);
    // 删除运行时对象：先断开栈信号、清空栈，再删除视图、场景与栈。
    void destroyRuntime(Runtime* rt);

    MindMapDocument* m_document = nullptr;
    QStackedWidget* m_stack = nullptr;
    QVector<Runtime*> m_runtimes;
    // 为即将替换的文档预建的画布运行时；不参与当前画布查找与信号，等待接管或丢弃。
    Runtime* m_preloaded = nullptr;
    QString m_preloadedId;
    QJsonObject m_preloadedRoot;
    QString m_currentId;
};
