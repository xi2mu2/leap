#include "MindMapDocument.h"
#include "MindMapIO.h"
#include "MindMapNode.h"

#include <QFile>
#include <QImage>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonParseError>
#include <QSaveFile>
#include <QUuid>
#include <memory>

namespace {

const QString kDefaultCanvasName = QStringLiteral("未命名");
const QString kCanvasCopySuffix = QStringLiteral("副本");

QJsonObject serializeDefaultTree() {
    // 与 MainWindow::setupDefaultTree() 相同的默认节点树；文档模型不依赖 scene/view。
    std::unique_ptr<MindMapNode> root(new MindMapNode(QStringLiteral("根节点")));
    auto* child1 = new MindMapNode(QStringLiteral("子节点1"));
    auto* child2 = new MindMapNode(QStringLiteral("子节点2"));
    auto* grand1 = new MindMapNode(QStringLiteral("孙节点1"));
    auto* grand2 = new MindMapNode(QStringLiteral("孙节点2"));
    root->addChild(child1);
    root->addChild(child2);
    child1->addChild(grand1);
    child1->addChild(grand2);
    // 新文档的根节点也要完整套用一次层级样式，默认树才与旧“新建”一致。
    root->applyLevelStyles(root->levelStyles());
    return MindMapIO::serialize(root.get());
}

void setError(QString* error, const QString& message) {
    if (error) *error = message;
}

bool sameBackground(const CanvasBackground& a, const CanvasBackground& b) {
    return a.type == b.type && a.imageName == b.imageName && a.imageFormat == b.imageFormat
        && a.imageData == b.imageData && a.crop == b.crop;
}

QJsonObject serializeBackground(const CanvasBackground& background) {
    QJsonObject object;
    if (!background.isImage()) {
        object["type"] = QStringLiteral("default");
        return object;
    }
    object["type"] = QStringLiteral("image");
    object["name"] = background.imageName;
    object["format"] = background.imageFormat;
    object["data"] = QString::fromLatin1(background.imageData.toBase64());
    QJsonArray crop;
    crop.append(background.crop.x());
    crop.append(background.crop.y());
    crop.append(background.crop.width());
    crop.append(background.crop.height());
    object["crop"] = crop;
    return object;
}

// 坏数据（未知 type、空/坏 base64、解不出图、非法 crop）不导致打开失败：
// 只回退到默认或整图。严格 base64 校验：忽略非法字符会让坏数据蒙混过关。
CanvasBackground parseBackground(const QJsonValue& value) {
    CanvasBackground background;
    if (!value.isObject()) return background;
    const QJsonObject object = value.toObject();
    if (object.value("type").toString() != QLatin1String("image")) return background;

    const QByteArray encoded = object.value("data").toString().toLatin1();
    const auto decoded = QByteArray::fromBase64Encoding(
        encoded, QByteArray::AbortOnBase64DecodingErrors);
    if (decoded.decodingStatus != QByteArray::Base64DecodingStatus::Ok) return background;
    const QByteArray data = decoded.decoded;
    if (data.isEmpty()) return background;
    // 只有真正能解码成图片的数据才算图片背景；否则按默认背景打开。
    if (QImage::fromData(data).isNull()) return background;

    CanvasBackground parsed;
    parsed.type = CanvasBackground::Type::Image;
    parsed.imageName = object.value("name").toString();
    parsed.imageFormat = object.value("format").toString();
    if (parsed.imageFormat.isEmpty()) parsed.imageFormat = QStringLiteral("png");
    parsed.imageData = data;

    const QJsonValue cropValue = object.value("crop");
    if (cropValue.isArray()) {
        const QJsonArray crop = cropValue.toArray();
        if (crop.size() == 4) {
            const double x = crop.at(0).toDouble(-1);
            const double y = crop.at(1).toDouble(-1);
            const double w = crop.at(2).toDouble(-1);
            const double h = crop.at(3).toDouble(-1);
            const QRectF rect(x, y, w, h);
            // 裁剪窗口允许缩到铺满的 25%，crop 因此可能超出 [0,1]（框内露底色）。
            // 只拒绝明显坏掉的值：非正尺寸或离谱的越界（上限取 25% 缩放的 4 倍多一点）。
            const bool valid = w > 0 && h > 0 && w <= 4.0 + 1e-9 && h <= 4.0 + 1e-9
                && x >= -3.0 - 1e-9 && y >= -3.0 - 1e-9
                && x + w <= 4.0 + 1e-9 && y + h <= 4.0 + 1e-9;
            if (valid) parsed.crop = rect;
        }
    }
    return parsed;
}

} // namespace

int MindMapDocument::indexOf(const QString& id) const {
    for (int i = 0; i < m_canvases.size(); ++i) {
        if (m_canvases.at(i).id == id) return i;
    }
    return -1;
}

QString MindMapDocument::newCanvasId() const {
    for (;;) {
        const QString id = QUuid::createUuid().toString(QUuid::WithoutBraces);
        if (indexOf(id) < 0) return id;
    }
}

QString MindMapDocument::nextCanvasName(const QString& base) const {
    auto used = [this](const QString& name) {
        for (const CanvasData& canvas : m_canvases) {
            if (canvas.name == name) return true;
        }
        return false;
    };
    if (!used(base)) return base;
    for (int number = 2;; ++number) {
        // 不用 QString::arg 拼接：画布名是用户输入，名字里的 %1/%2 不能被当成占位符。
        const QString candidate = base + QLatin1Char(' ') + QString::number(number);
        if (!used(candidate)) return candidate;
    }
}

MindMapDocument MindMapDocument::createNew() {
    MindMapDocument document;
    CanvasData canvas;
    canvas.id = document.newCanvasId();
    canvas.name = kDefaultCanvasName;
    canvas.root = serializeDefaultTree();
    document.m_canvases.append(canvas);
    document.m_currentCanvasId = canvas.id;
    document.m_dirty = false;
    return document;
}

bool MindMapDocument::loadFromFile(const QString& path, MindMapDocument* out, QString* error,
                                   const LoadProgressCallback& progress) {
    if (error) error->clear();
    if (!out) {
        setError(error, QStringLiteral("没有可接收文档的目标。"));
        return false;
    }
    auto report = [&](LoadProgress::Stage stage) {
        return !progress || progress({stage});
    };
    if (!report(LoadProgress::Stage::Reading)) return false;

    QFile file(path);
    if (!file.open(QIODevice::ReadOnly | QIODevice::Text)) {
        setError(error, QStringLiteral("无法打开文件：%1（%2）")
                            .arg(path, file.errorString()));
        return false;
    }
    const QByteArray data = file.readAll();
    file.close();
    if (!report(LoadProgress::Stage::Parsing)) return false;

    QJsonParseError parseError;
    const QJsonDocument jsonDocument = QJsonDocument::fromJson(data, &parseError);
    if (parseError.error != QJsonParseError::NoError || !jsonDocument.isObject()) {
        setError(error, QStringLiteral("文件不是合法的 JSON 对象。"));
        return false;
    }

    const QJsonObject doc = jsonDocument.object();
    if (doc.value("format").toString() != QLatin1String(MindMapIO::FILE_FORMAT)) {
        setError(error, QStringLiteral("不是 Leap 思维导图文件（format 不匹配）。"));
        return false;
    }

    MindMapDocument parsed;
    QVector<CanvasData> canvases;
    QString currentId;

    if (doc.contains("canvases")) {
        // 新格式：canvases 必须是非空数组，每张画布 id 非空且唯一、root 是非空对象。
        if (!doc.value("canvases").isArray()) {
            setError(error, QStringLiteral("canvases 不是数组。"));
            return false;
        }
        const QJsonArray array = doc.value("canvases").toArray();
        if (array.isEmpty()) {
            setError(error, QStringLiteral("文件中没有画布。"));
            return false;
        }
        for (const QJsonValue& value : array) {
            if (!value.isObject()) {
                setError(error, QStringLiteral("画布条目不是对象。"));
                return false;
            }
            const QJsonObject canvasObject = value.toObject();
            const QJsonValue idValue = canvasObject.value("id");
            if (!idValue.isString() || idValue.toString().isEmpty()) {
                setError(error, QStringLiteral("画布 id 为空或不是字符串。"));
                return false;
            }
            const QString id = idValue.toString();
            for (const CanvasData& existing : canvases) {
                if (existing.id == id) {
                    setError(error, QStringLiteral("画布 id 重复：%1").arg(id));
                    return false;
                }
            }
            const QJsonValue rootValue = canvasObject.value("root");
            if (!rootValue.isObject() || !MindMapIO::isValidRootJson(rootValue.toObject())) {
                setError(error, QStringLiteral("画布 root 为空或不是对象。"));
                return false;
            }
            CanvasData canvas;
            canvas.id = id;
            // name 缺失/非字符串时按默认名兜底；空串不能由合法保存写出，当作未命名。
            const QString name = canvasObject.value("name").toString();
            canvas.name = name.isEmpty() ? kDefaultCanvasName : name;
            canvas.root = rootValue.toObject();
            canvas.background = parseBackground(canvasObject.value("background"));
            canvases.append(canvas);
        }
        const QJsonValue activeValue = doc.value("activeCanvasId");
        if (!activeValue.isString() || activeValue.toString().isEmpty()) {
            setError(error, QStringLiteral("缺少 activeCanvasId。"));
            return false;
        }
        currentId = activeValue.toString();
        parsed.m_backgroundUnified = doc.value("backgroundUnified").toBool(true);
        bool activeFound = false;
        for (const CanvasData& canvas : canvases) {
            if (canvas.id == currentId) {
                activeFound = true;
                break;
            }
        }
        if (!activeFound) {
            setError(error, QStringLiteral("activeCanvasId 不存在：%1").arg(currentId));
            return false;
        }
    } else {
        // 旧格式：只有单根 root，迁移成一张名为“未命名”的画布。
        const QJsonValue rootValue = doc.value("root");
        if (!rootValue.isObject() || !MindMapIO::isValidRootJson(rootValue.toObject())) {
            setError(error, QStringLiteral("文件中没有可用的 root。"));
            return false;
        }
        CanvasData canvas;
        canvas.id = parsed.newCanvasId();
        canvas.name = kDefaultCanvasName;
        canvas.root = rootValue.toObject();
        canvases.append(canvas);
        currentId = canvas.id;
    }

    parsed.m_canvases = canvases;
    parsed.m_currentCanvasId = currentId;
    parsed.m_filePath = path;
    parsed.m_dirty = false;
    // 解析已成功：取消发生在解析结束后就不再中断，交由调用方决定是否采用。
    if (!report(LoadProgress::Stage::Parsing)) return false;
    *out = parsed;
    if (error) error->clear();
    return true;
}

bool MindMapDocument::saveToFile(const QString& path, QString* error) const {
    if (error) error->clear();
    if (m_canvases.isEmpty()) {
        setError(error, QStringLiteral("文档中没有画布，无法保存。"));
        return false;
    }
    if (indexOf(m_currentCanvasId) < 0) {
        setError(error, QStringLiteral("当前画布 id 不存在，无法保存。"));
        return false;
    }

    QJsonArray canvasesArray;
    for (const CanvasData& canvas : m_canvases) {
        if (canvas.id.isEmpty() || !MindMapIO::isValidRootJson(canvas.root)) {
            setError(error, QStringLiteral("画布数据无效，无法保存。"));
            return false;
        }
        QJsonObject canvasObject;
        canvasObject["id"] = canvas.id;
        canvasObject["name"] = canvas.name;
        canvasObject["root"] = canvas.root;
        canvasObject["background"] = serializeBackground(canvas.background);
        canvasesArray.append(canvasObject);
    }

    QJsonObject doc;
    doc["format"] = QString::fromLatin1(MindMapIO::FILE_FORMAT);
    doc["version"] = MindMapIO::CURRENT_VERSION;
    doc["activeCanvasId"] = m_currentCanvasId;
    doc["backgroundUnified"] = m_backgroundUnified;
    doc["canvases"] = canvasesArray;

    const QByteArray data = QJsonDocument(doc).toJson(QJsonDocument::Indented);
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly)) {
        setError(error, QStringLiteral("无法写入文件：%1（%2）").arg(path, file.errorString()));
        return false;
    }
    const qint64 written = file.write(data);
    if (written != data.size()) {
        setError(error, QStringLiteral("写入不完整（%1 / %2 字节）：%3")
                            .arg(written).arg(data.size()).arg(file.errorString()));
        file.cancelWriting();
        return false;
    }
    if (!file.commit()) {
        setError(error, QStringLiteral("提交保存失败：%1（%2）").arg(path, file.errorString()));
        return false;
    }
    return true;
}

QVector<CanvasData> MindMapDocument::canvases() const {
    return m_canvases;
}

const CanvasData* MindMapDocument::canvas(const QString& id) const {
    const int index = indexOf(id);
    return index < 0 ? nullptr : &m_canvases.at(index);
}

QString MindMapDocument::currentCanvasId() const {
    return m_currentCanvasId;
}

bool MindMapDocument::setCurrentCanvasId(const QString& id) {
    if (indexOf(id) < 0) return false;
    m_currentCanvasId = id;
    return true;
}

QString MindMapDocument::appendCanvas(const QString& baseName) {
    QString base = baseName.trimmed();
    if (base.isEmpty()) base = kDefaultCanvasName;

    CanvasData canvas;
    canvas.id = newCanvasId();
    canvas.name = nextCanvasName(base);
    canvas.root = MindMapIO::createEmptyRootJson();

    m_canvases.append(canvas);
    m_currentCanvasId = canvas.id;
    m_dirty = true;
    return canvas.id;
}

QString MindMapDocument::addCanvas(const QString& baseName) {
    QString base = baseName.trimmed();
    if (base.isEmpty()) base = kDefaultCanvasName;

    CanvasData canvas;
    canvas.id = newCanvasId();
    canvas.name = nextCanvasName(base);
    canvas.root = MindMapIO::createEmptyRootJson();

    const int currentIndex = indexOf(m_currentCanvasId);
    const int insertAt = currentIndex >= 0 ? currentIndex + 1 : m_canvases.size();
    m_canvases.insert(insertAt, canvas);
    m_currentCanvasId = canvas.id;
    m_dirty = true;
    return canvas.id;
}

bool MindMapDocument::renameCanvas(const QString& id, const QString& name) {
    const int index = indexOf(id);
    if (index < 0) return false;
    const QString trimmed = name.trimmed();
    if (trimmed.isEmpty()) return false;
    if (m_canvases.at(index).name == trimmed) return true;
    m_canvases[index].name = trimmed;
    m_dirty = true;
    return true;
}

QString MindMapDocument::duplicateCanvas(const QString& id) {
    const int sourceIndex = indexOf(id);
    if (sourceIndex < 0) return QString();

    CanvasData copy;
    copy.id = newCanvasId();
    copy.name = nextCanvasName(m_canvases.at(sourceIndex).name + QLatin1Char(' ') + kCanvasCopySuffix);
    copy.root = m_canvases.at(sourceIndex).root;
    copy.background = m_canvases.at(sourceIndex).background;
    m_canvases.insert(sourceIndex + 1, copy);
    m_currentCanvasId = copy.id;
    m_dirty = true;
    return copy.id;
}

bool MindMapDocument::removeCanvas(const QString& id) {
    const int index = indexOf(id);
    if (index < 0) return false;
    if (m_canvases.size() <= 1) return false;
    const bool wasCurrent = (m_canvases.at(index).id == m_currentCanvasId);
    m_canvases.removeAt(index);
    if (wasCurrent) {
        const int nextIndex = index > 0 ? index - 1 : 0;
        m_currentCanvasId = m_canvases.at(nextIndex).id;
    }
    m_dirty = true;
    return true;
}

bool MindMapDocument::moveCanvas(const QString& id, int targetIndex) {
    const int sourceIndex = indexOf(id);
    if (sourceIndex < 0 || targetIndex < 0 || targetIndex >= m_canvases.size()) return false;
    if (sourceIndex == targetIndex) return true;

    const CanvasData moved = m_canvases.takeAt(sourceIndex);
    m_canvases.insert(targetIndex, moved);
    m_dirty = true;
    return true;
}

bool MindMapDocument::setCanvasRoot(const QString& id, const QJsonObject& root) {
    const int index = indexOf(id);
    if (index < 0) return false;
    if (!MindMapIO::isValidRootJson(root)) return false;
    m_canvases[index].root = root;
    return true;
}

const CanvasBackground& MindMapDocument::canvasBackground(const QString& id) const {
    static const CanvasBackground defaultBackground;
    const int index = indexOf(id);
    return index < 0 ? defaultBackground : m_canvases.at(index).background;
}

bool MindMapDocument::setCanvasBackground(const QString& id, const CanvasBackground& background) {
    const int index = indexOf(id);
    if (index < 0) return false;
    if (sameBackground(m_canvases.at(index).background, background)) return true;
    m_canvases[index].background = background;
    m_dirty = true;
    return true;
}

bool MindMapDocument::setBackgroundUnified(bool unified) {
    if (m_backgroundUnified == unified) return true;
    m_backgroundUnified = unified;
    m_dirty = true;
    return true;
}

bool MindMapDocument::applyBackgroundToAllCanvases(const CanvasBackground& background) {
    bool changed = false;
    for (CanvasData& canvas : m_canvases) {
        if (sameBackground(canvas.background, background)) continue;
        canvas.background = background;
        changed = true;
    }
    if (changed) m_dirty = true;
    return true;
}

QVector<CanvasBackground> MindMapDocument::canvasBackgroundsSnapshot() const {
    QVector<CanvasBackground> backgrounds;
    backgrounds.reserve(m_canvases.size());
    for (const CanvasData& canvas : m_canvases) backgrounds.append(canvas.background);
    return backgrounds;
}

bool MindMapDocument::restoreCanvasBackgrounds(const QVector<CanvasBackground>& backgrounds) {
    if (backgrounds.size() != m_canvases.size()) return false;
    bool changed = false;
    for (int i = 0; i < m_canvases.size(); ++i) {
        if (sameBackground(m_canvases.at(i).background, backgrounds.at(i))) continue;
        m_canvases[i].background = backgrounds.at(i);
        changed = true;
    }
    if (changed) m_dirty = true;
    return true;
}

bool MindMapDocument::isDirty() const {
    return m_dirty;
}

void MindMapDocument::setFileDirty(bool dirty) {
    m_dirty = dirty;
}

void MindMapDocument::markClean() {
    m_dirty = false;
}

QString MindMapDocument::filePath() const {
    return m_filePath;
}

void MindMapDocument::setFilePath(const QString& path) {
    m_filePath = path;
}
