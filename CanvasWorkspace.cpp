#include "CanvasWorkspace.h"

#include "MindMapDocument.h"
#include "MindMapIO.h"
#include "MindMapNode.h"
#include "MindMapView.h"

#include <QGraphicsItem>
#include <QGraphicsScene>
#include <QJsonObject>
#include <QStackedWidget>
#include <QUndoStack>
#include <QVBoxLayout>

#include <functional>

namespace {

// 构造/收尾某个画布期间，把节点命令的静态撤销栈临时绑定到该画布自己的栈，
// 避免反序列化、布局或 finishEdit() 把命令推进别的画布。
class ScopedNodeUndoStack {
public:
    explicit ScopedNodeUndoStack(QUndoStack* stack)
        : m_previous(MindMapNode::s_undoStack) {
        MindMapNode::setUndoStack(stack);
    }
    ~ScopedNodeUndoStack() {
        MindMapNode::setUndoStack(m_previous);
    }
    ScopedNodeUndoStack(const ScopedNodeUndoStack&) = delete;
    ScopedNodeUndoStack& operator=(const ScopedNodeUndoStack&) = delete;

private:
    QUndoStack* m_previous = nullptr;
};

MindMapNode* rootNodeOf(QGraphicsScene* scene) {
    if (!scene) return nullptr;
    const auto items = scene->items();
    for (QGraphicsItem* item : items) {
        if (auto* node = dynamic_cast<MindMapNode*>(item)) {
            if (!node->parentNode()) return node;
        }
    }
    return nullptr;
}

// 安全拆除场景中的节点树，避免 delete scene 时 double-free：
// MindMapNode 的子节点是独立加入场景的顶层 item，父节点析构会递归 delete 子节点，
// 而场景析构/clear() 还会遍历 item 列表，于是子节点会被第二次 delete。
// 与 MainWindow::clearScene() 相同：先收集根、从场景摘出、断开父子关系、
// 逐棵 delete 根，最后让场景回收关联线/作用框等剩余图元。
void deleteNodeTreesInScene(QGraphicsScene* scene) {
    if (!scene) return;
    QVector<MindMapNode*> roots;
    for (QGraphicsItem* item : scene->items()) {
        if (auto* node = dynamic_cast<MindMapNode*>(item)) {
            if (!node->parentNode()) roots.append(node);
        }
    }
    for (MindMapNode* root : roots) scene->removeItem(root);

    std::function<void(MindMapNode*)> detach = [&](MindMapNode* node) {
        if (!node) return;
        node->m_parent = nullptr;
        const QVector<MindMapNode*> children = node->m_children;
        for (MindMapNode* child : children) detach(child);
        const QVector<MindMapNode*> summaries = node->m_summaries;
        for (MindMapNode* summary : summaries) detach(summary);
    };
    for (MindMapNode* root : roots) detach(root);
    for (MindMapNode* root : roots) delete root;
    scene->clear();
}

// 与 MainWindow 的载入逻辑一致：内容外扩 200，并保证场景至少 4000×4000
// （不足的部分居中补齐），这样初始滚动范围与旧版单画布一致。
void applyLoadedSceneRect(QGraphicsScene* scene) {
    if (!scene) return;
    QRectF contentRect = scene->itemsBoundingRect();
    if (contentRect.isEmpty()) {
        scene->setSceneRect(-2000, -2000, 4000, 4000);
        return;
    }
    constexpr qreal margin = 200.0;
    constexpr qreal minimumSize = 4000.0;
    contentRect.adjust(-margin, -margin, margin, margin);
    if (contentRect.width() < minimumSize) {
        const qreal extra = (minimumSize - contentRect.width()) / 2.0;
        contentRect.adjust(-extra, 0, extra, 0);
    }
    if (contentRect.height() < minimumSize) {
        const qreal extra = (minimumSize - contentRect.height()) / 2.0;
        contentRect.adjust(0, -extra, 0, extra);
    }
    scene->setSceneRect(contentRect);
}

} // namespace

CanvasWorkspace::CanvasWorkspace(QWidget* parent)
    : QWidget(parent) {
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);
    m_stack = new QStackedWidget(this);
    layout->addWidget(m_stack);
}

CanvasWorkspace::~CanvasWorkspace() {
    releaseAll();
}

CanvasWorkspace::Runtime* CanvasWorkspace::runtime(const QString& id) const {
    for (Runtime* rt : m_runtimes) {
        if (rt && rt->id == id) return rt;
    }
    return nullptr;
}

CanvasWorkspace::Runtime* CanvasWorkspace::currentRuntime() const {
    if (m_currentId.isEmpty()) return nullptr;
    Runtime* rt = runtime(m_currentId);
    if (!rt) return nullptr;
    return rt;
}

bool CanvasWorkspace::isCanvasLoaded(const QString& id) const {
    return runtime(id) != nullptr;
}

void CanvasWorkspace::setDocument(MindMapDocument* doc) {
    releaseCurrentRuntimes();
    m_document = doc;
    if (!m_document) return;

    const QString id = m_document->currentCanvasId();
    const CanvasData* canvas = id.isEmpty() ? nullptr : m_document->canvas(id);
    if (!canvas) {
        discardPreloadedCanvas();
        return;
    }

    // 打开文件时已经在后台建好的当前画布运行时：id 与 root 都一致才接管，
    // 避免把旧内容当成新文档显示。
    if (m_preloaded && m_preloadedId == id && m_preloadedRoot == canvas->root) {
        Runtime* rt = m_preloaded;
        m_preloaded = nullptr;
        m_preloadedId.clear();
        m_preloadedRoot = QJsonObject();
        registerRuntime(rt);
        installCurrentRuntime(rt, true);
        return;
    }
    discardPreloadedCanvas();
    activateCanvas(id);
}

void CanvasWorkspace::registerRuntime(Runtime* rt) {
    if (!rt || m_runtimes.contains(rt)) return;
    m_runtimes.append(rt);
    if (m_stack && rt->view && m_stack->indexOf(rt->view) < 0) {
        m_stack->addWidget(rt->view);
        // 与旧 createRuntime 顺序一致：视图进入 stack 后再居中到根节点。
        if (MindMapNode* root = rootNodeOf(rt->scene)) rt->view->centerOn(root);
    }

    // cleanChanged 只在真实状态变化时由 QUndoStack 发出。构建时没有连接信号，
    // 接管后再连接，加载过程不会触发 canvasModifiedChanged。
    if (rt->stack) {
        const QString id = rt->id;
        connect(rt->stack, &QUndoStack::cleanChanged, this, [this, id](bool clean) {
            emit canvasModifiedChanged(id, !clean);
        });
    }
}

void CanvasWorkspace::installCurrentRuntime(Runtime* rt, bool created) {
    if (!rt) return;
    const bool alreadyCurrent = (m_currentId == rt->id && currentRuntime() == rt);
    if (!alreadyCurrent) {
        if (Runtime* previous = currentRuntime()) finishRuntimeInteractions(previous);
        m_currentId = rt->id;
        if (rt->view) m_stack->setCurrentWidget(rt->view);
        if (m_document) m_document->setCurrentCanvasId(rt->id);
    }
    MindMapNode::setUndoStack(rt->stack);

    // 视图已创建并成为当前画布后再发信号，接收方在槽里查询 currentView()
    // / currentScene() / currentUndoStack() 都能拿到正确对象。
    if (created) emit viewCreated(rt->view);
    emit currentCanvasChanged(rt->id);
}

CanvasWorkspace::Runtime* CanvasWorkspace::buildRuntime(
        const QString& id, const QJsonObject& rootJson,
        const MindMapIO::LoadProgressCallback& progress) {
    if (!MindMapIO::isValidRootJson(rootJson)) return nullptr;

    // 全部对象以 stack widget 为父对象，由本类显式删除；创建过程中任何一步失败
    // 都按「清栈 → 删视图 → 拆节点树 → 删场景 → 删栈」清理，不把半成品加入 m_runtimes。
    auto* stack = new QUndoStack(m_stack);
    auto* scene = new QGraphicsScene(m_stack);
    scene->setSceneRect(-2000, -2000, 4000, 4000);
    auto* view = new MindMapView(scene, m_stack);

    auto cleanup = [&]() {
        // 先清栈（可能持有游离节点的命令），再拆节点树，最后删视图/场景/栈。
        stack->clear();
        delete view;
        deleteNodeTreesInScene(scene);
        delete scene;
        delete stack;
    };

    MindMapNode* root = nullptr;
    {
        ScopedNodeUndoStack binding(stack);
        root = MindMapIO::deserialize(rootJson, scene, progress);
        if (!root) {
            cleanup();
            return nullptr;
        }

        auto reportLayout = [&progress]() {
            if (!progress) return true;
            MindMapIO::LoadProgress layout;
            layout.stage = MindMapIO::LoadProgress::Stage::Layout;
            layout.detail = QStringLiteral("正在计算布局");
            return progress(layout);
        };

        // 与 MainWindow 的加载路径一致：先规范布局，再在最终位置上重算概要与连线。
        // 阶段之间各报一次进度，大画布也能及时重绘浮层。
        if (!reportLayout()) { cleanup(); return nullptr; }
        root->layoutTree(0, 0);
        if (!reportLayout()) { cleanup(); return nullptr; }
        root->adjustLayout();
        if (!reportLayout()) { cleanup(); return nullptr; }
        root->updateAllSummaryGeometry();
        if (!reportLayout()) { cleanup(); return nullptr; }
        root->updateAllEdges();
        applyLoadedSceneRect(scene);
    }

    // 反序列化/布局期间不应产生用户历史；新画布从空撤销栈开始。
    stack->clear();

    auto* rt = new Runtime;
    rt->id = id;
    rt->scene = scene;
    rt->view = view;
    rt->stack = stack;
    return rt;
}

bool CanvasWorkspace::preloadCanvas(const MindMapDocument& document, const QString& canvasId,
                                    const MindMapIO::LoadProgressCallback& progress) {
    discardPreloadedCanvas();
    const CanvasData* canvas = document.canvas(canvasId);
    if (!canvas || !MindMapIO::isValidRootJson(canvas->root)) return false;

    // 先复制 root JSON：deserialize 每 32 个节点会 processEvents，期间调用方文档
    // 可能被外部修改/移除该画布，不能继续持有 CanvasData 的指针或引用。
    const QJsonObject rootJson = canvas->root;
    Runtime* rt = buildRuntime(canvasId, rootJson, progress);
    if (!rt) return false;
    m_preloaded = rt;
    m_preloadedId = canvasId;
    m_preloadedRoot = rootJson;
    return true;
}

void CanvasWorkspace::discardPreloadedCanvas() {
    if (!m_preloaded) return;
    Runtime* rt = m_preloaded;
    m_preloaded = nullptr;
    m_preloadedId.clear();
    m_preloadedRoot = QJsonObject();
    destroyRuntime(rt);
}

void CanvasWorkspace::finishRuntimeInteractions(Runtime* rt) {
    if (!rt || !rt->scene || !rt->view) return;
    ScopedNodeUndoStack binding(rt->stack);
    if (MindMapNode* editing = MindMapNode::findEditingNode(rt->scene)) {
        editing->finishEdit();
    }
    rt->view->endInteractionForCanvasSwitch();
}

bool CanvasWorkspace::activateCanvasWithProgress(
        const QString& id, const MindMapIO::LoadProgressCallback& progress) {
    if (!m_document) return false;
    const CanvasData* canvas = m_document->canvas(id);
    if (!canvas) return false;

    const bool alreadyCurrent = (m_currentId == id);
    Runtime* target = runtime(id);
    if (alreadyCurrent && target) {
        // 重复激活当前画布：不做任何工作，也不重复发 currentCanvasChanged。
        if (m_document->currentCanvasId() != id) m_document->setCurrentCanvasId(id);
        return true;
    }
    const bool created = (target == nullptr);
    if (created) {
        // 先构建新画布；失败时原画布及其编辑态完全不受影响。
        // 复制 root JSON：构建期间文档可能被外部修改。
        const QJsonObject rootJson = canvas->root;
        target = buildRuntime(id, rootJson, progress);
        if (!target) return false;
        registerRuntime(target);
    }

    // 新画布就绪后才收尾旧画布，再切当前。反序列化会 processEvents，
    // 但那过程不会显示新视图，旧画布的编辑/交互在这里统一结束。
    installCurrentRuntime(target, created);
    return true;
}

bool CanvasWorkspace::activateCanvas(const QString& id) {
    return activateCanvasWithProgress(id, {});
}

void CanvasWorkspace::destroyRuntime(Runtime* rt) {
    if (!rt) return;
    QUndoStack* deadStack = rt->stack;
    const bool wasBound = (deadStack && MindMapNode::s_undoStack == deadStack);
    if (wasBound) MindMapNode::setUndoStack(nullptr);

    // 先断信号，再清栈：清栈可能把非 clean 栈变回 clean，不能当成用户修改转发。
    if (deadStack) QObject::disconnect(deadStack, nullptr, this, nullptr);

    m_runtimes.removeAll(rt);
    if (m_stack && rt->view) m_stack->removeWidget(rt->view);

    if (deadStack) deadStack->clear();
    delete rt->view;
    deleteNodeTreesInScene(rt->scene);
    delete rt->scene;
    delete deadStack;
    delete rt;

    if (wasBound) {
        if (Runtime* current = currentRuntime()) {
            MindMapNode::setUndoStack(current->stack);
        } else {
            MindMapNode::setUndoStack(nullptr);
        }
    }
}

void CanvasWorkspace::releaseCanvas(const QString& id,
                                    const MindMapIO::LoadProgressCallback& progress) {
    Runtime* rt = runtime(id);
    if (!rt) return;

    // 从这一刻起这张画布的撤销栈不再对外报告修改：随后收尾编辑、
    // 清空栈与销毁对象都不能触发 canvasModifiedChanged。
    if (rt->stack) QObject::disconnect(rt->stack, nullptr, this, nullptr);

    if (m_currentId == id) {
        // 文档删除当前画布后已把 currentCanvasId 指向相邻画布；先切到它。
        // 若文档当前 id 仍是待释放画布（调用方未先 removeCanvas），退而选择
        // 文档里另一张画布，保证当前 view 不会悬空。
        QString targetId;
        if (m_document) {
            const QString docCurrent = m_document->currentCanvasId();
            if (docCurrent != id && m_document->canvas(docCurrent)) {
                targetId = docCurrent;
            } else {
                const QVector<CanvasData> canvases = m_document->canvases();
                for (const CanvasData& canvas : canvases) {
                    if (canvas.id != id) {
                        targetId = canvas.id;
                        break;
                    }
                }
            }
        }
        if (!targetId.isEmpty()) {
            activateCanvasWithProgress(targetId, progress);
        }
        if (m_currentId == id) {
            // 无可用目标（最后一张）或目标加载失败：当前置空，随后销毁。
            m_currentId.clear();
        }
    }

    // 非当前画布也先结束编辑/交互；与当前画布一样，此调用不会发 modified 信号。
    finishRuntimeInteractions(rt);
    destroyRuntime(rt);
}

void CanvasWorkspace::releaseCurrentRuntimes() {
    const QVector<Runtime*> runtimes = m_runtimes;

    // 如果静态撤销栈正指向本类管理的某个栈，先断开，防止收尾/清除过程中
    // 把命令推进即将删除的栈，也避免析构后留下悬空静态指针。
    QUndoStack* boundBefore = MindMapNode::s_undoStack;
    bool boundToRuntime = false;
    for (Runtime* rt : runtimes) {
        if (rt && rt->stack == boundBefore) {
            boundToRuntime = true;
            break;
        }
    }
    if (boundToRuntime) MindMapNode::setUndoStack(nullptr);
    m_currentId.clear();

    for (Runtime* rt : runtimes) {
        if (!rt) continue;
        if (rt->stack) QObject::disconnect(rt->stack, nullptr, this, nullptr);
        finishRuntimeInteractions(rt);
        destroyRuntime(rt);
    }
    m_runtimes.clear();
    if (boundToRuntime) MindMapNode::setUndoStack(nullptr);
}

void CanvasWorkspace::releaseAll() {
    releaseCurrentRuntimes();
    // 完整释放（析构或显式清空）时，预载运行时也一并丢弃。
    discardPreloadedCanvas();
}

bool CanvasWorkspace::syncLoadedCanvases() {
    if (!m_document) return false;
    bool ok = true;
    for (Runtime* rt : m_runtimes) {
        if (!rt || !rt->scene) {
            ok = false;
            continue;
        }
        MindMapNode* root = rootNodeOf(rt->scene);
        if (!root) {
            ok = false;
            continue;
        }
        const QJsonObject rootJson = MindMapIO::serialize(root);
        if (!m_document->setCanvasRoot(rt->id, rootJson)) ok = false;
    }
    return ok;
}

bool CanvasWorkspace::canvasHasUnsavedChanges(const QString& id) const {
    Runtime* rt = runtime(id);
    return rt && rt->stack && !rt->stack->isClean();
}

bool CanvasWorkspace::hasAnyUnsavedCanvasChanges() const {
    for (Runtime* rt : m_runtimes) {
        if (rt && rt->stack && !rt->stack->isClean()) return true;
    }
    return false;
}

void CanvasWorkspace::markAllLoadedCanvasesClean() {
    for (Runtime* rt : m_runtimes) {
        if (rt && rt->stack) rt->stack->setClean();
    }
}

int CanvasWorkspace::loadedCanvasCount() const {
    return m_runtimes.size();
}

QVector<MindMapView*> CanvasWorkspace::loadedViews() const {
    QVector<MindMapView*> views;
    views.reserve(m_runtimes.size());
    for (Runtime* rt : m_runtimes) {
        if (rt && rt->view) views.append(rt->view);
    }
    return views;
}

QVector<QPair<QString, MindMapView*>> CanvasWorkspace::loadedViewEntries() const {
    QVector<QPair<QString, MindMapView*>> entries;
    entries.reserve(m_runtimes.size());
    for (Runtime* rt : m_runtimes) {
        if (rt && rt->view) entries.append({rt->id, rt->view});
    }
    return entries;
}

bool CanvasWorkspace::applyStylesToLoadedCanvas(const QString& id, const MindMapLevelStyles& styles) {
    Runtime* rt = runtime(id);
    if (!rt || !rt->scene) return false;
    MindMapNode* root = nullptr;
    for (QGraphicsItem* item : rt->scene->items()) {
        if (auto* node = dynamic_cast<MindMapNode*>(item)) {
            if (!node->parentNode()) { root = node; break; }
        }
    }
    if (!root) return false;

    ScopedNodeUndoStack binding(rt->stack);
    root->applyLevelStyles(styles);
    if (rt->view) {
        rt->view->relayoutKeepingViewport(root);
        rt->view->ensureSceneRectContains();
    } else {
        root->clearEdges();
        root->layoutTree(0, 0);
        root->adjustLayout();
        root->updateAllSummaryGeometry();
        root->updateAllEdges();
    }
    rt->scene->update();
    return true;
}

bool CanvasWorkspace::loadedCanvasStyles(const QString& id, MindMapLevelStyles* styles) const {
    Runtime* rt = runtime(id);
    if (!rt || !rt->scene || !styles) return false;
    for (QGraphicsItem* item : rt->scene->items()) {
        if (auto* node = dynamic_cast<MindMapNode*>(item)) {
            if (!node->parentNode()) {
                *styles = node->levelStyles();
                return true;
            }
        }
    }
    return false;
}

QGraphicsScene* CanvasWorkspace::currentScene() const {
    Runtime* rt = currentRuntime();
    return rt ? rt->scene : nullptr;
}

MindMapView* CanvasWorkspace::currentView() const {
    Runtime* rt = currentRuntime();
    return rt ? rt->view : nullptr;
}

QUndoStack* CanvasWorkspace::currentUndoStack() const {
    Runtime* rt = currentRuntime();
    return rt ? rt->stack : nullptr;
}
