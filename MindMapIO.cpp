#include "MindMapIO.h"
#include "MindMapFormulaDialog.h"
#include "LeapVersion.h"
#include "MindMapNode.h"
#include "MindMapImageItem.h"
#include "MindMapBlock.h"
#include "PerformanceMetrics.h"
#include <QJsonDocument>
#include <QJsonArray>
#include <QFile>
#include <QFileInfo>
#include <QDir>
#include <QStringList>
#include <QImage>
#include <QBuffer>
#include <QCryptographicHash>
#include <QDateTime>
#include <QCoreApplication>
#include <QThread>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QTextDocument>
#include <QTextBlock>
#include <QTextFragment>

int MindMapIO::s_loadingDepth = 0;

bool MindMapIO::isLoading() { return s_loadingDepth > 0; }
static int countNodes(const QJsonObject& obj) {
    int count = 1;
    for (const auto& child : obj.value("children").toArray()) {
        count += countNodes(child.toObject());
    }
    for (const auto& summary : obj.value("summaries").toArray()) {
        count += countNodes(summary.toObject());
    }
    return count;
}


static const QString WATERMARK_AUTHOR = QStringLiteral("刘羽林");
static const QString WATERMARK_APP = QStringLiteral("leap");
static const QString WATERMARK_VERSION = QStringLiteral(LEAP_VERSION_DISPLAY);

static QString imageToBase64(const QImage& image) {
    PerformanceMetrics::ScopedTimer timer(PerformanceMetrics::Stage::SaveImageEncode);
    QByteArray ba;
    QBuffer buffer(&ba);
    buffer.open(QIODevice::WriteOnly);
    image.save(&buffer, "PNG");  // 【修改】去掉压缩质量参数，保存完整无损图片
    return QString::fromLatin1(ba.toBase64());
}

static QImage base64ToImage(const QString& base64) {
    QByteArray data = QByteArray::fromBase64(base64.toLatin1());
    QImage image;
    image.loadFromData(data);
    return image;
}

QJsonObject MindMapIO::serialize(MindMapNode* root, const QString& idPrefix) {
    QJsonObject obj;
    if (root->hasSerializationCache()) {
        obj = root->serializationCache();
    } else {
        // 【新增】保存用户拖动过的节点宽度
        if (root->textBlockWidth() > 0) {
            obj["textBlockWidth"] = root->textBlockWidth();
        }

        // 序列化 Block 列表
        QJsonArray blocksArray;
        for (auto* block : root->blocks()) {
            QJsonObject blockObj;

            switch (block->type()) {
            case BlockType::Text: {
                auto* tb = static_cast<TextBlock*>(block);
                blockObj["type"] = "text";
                blockObj["text"] = tb->toPlainText();

                // 检查是否需要保存 HTML（有富文本格式）
                QString html = tb->toHtml();
                bool needsHtml = false;
                QTextDocument* doc = tb->textItem()->document();
                for (QTextBlock paragraph = doc->begin(); paragraph.isValid(); paragraph = paragraph.next()) {
                    if (paragraph.blockFormat() != QTextBlockFormat()) needsHtml = true;
                    for (auto it = paragraph.begin(); !it.atEnd(); ++it) {
                        QTextFragment fragment = it.fragment();
                        if (fragment.isValid() && fragment.charFormat() != QTextCharFormat()) {
                            needsHtml = true;
                            break;
                        }
                    }
                }
                // Keep HTML for any non-plain formatting; string-based style whitelists miss
                // font family/size, vertical alignment, and future QTextDocument formats.
                if (html.contains("<ul", Qt::CaseInsensitive) || html.contains("<ol", Qt::CaseInsensitive) ||
                    html.contains("<table", Qt::CaseInsensitive) || html.contains("<a ", Qt::CaseInsensitive))
                    needsHtml = true;

                if (needsHtml) {
                    blockObj["html"] = html;
                }
                // 【新增】保存文本块的固定宽度
                if (tb->textItem()->hasFixedWidth()) {
                    blockObj["textWidth"] = tb->textItem()->fixedTextWidth();
                }
                break;
            }
            case BlockType::Formula: {
                auto* fb = static_cast<FormulaBlock*>(block);
                blockObj["type"] = "formula";
                blockObj["latex"] = fb->latexCode();
                break;
            }
            case BlockType::Image: {
                auto* ib = static_cast<ImageBlock*>(block);
                blockObj["type"] = "image";
                blockObj["name"] = ib->imageName();
                blockObj["width"] = ib->width();
                blockObj["height"] = ib->height();
                blockObj["data"] = imageToBase64(ib->originalImage());
                break;
            }
            }

            blocksArray.append(blockObj);
        }
        obj["blocks"] = blocksArray;

        // 兼容旧版：同时保存 text 字段
        obj["text"] = root->allText();
        // Cache only local content. Tree structure and metadata are rebuilt below.
        root->setSerializationCache(obj);
    }
    obj["id"] = idPrefix;
    obj["expanded"] = root->isExpanded();
    obj["version"] = CURRENT_VERSION;
    if (!root->parentNode()) {
        obj["styles"] = static_cast<const MindMapNode*>(root)->levelStyles().toJson();
    }

    // 水印
    if (idPrefix == QStringLiteral("1")) {
        QString copyright = QString("Created by %1 with %2 %3")
            .arg(WATERMARK_AUTHOR, WATERMARK_APP, WATERMARK_VERSION);
        QString timestamp = QDateTime::currentDateTimeUtc().toString(Qt::ISODate);
        QByteArray payload = (copyright + timestamp).toUtf8();
        QByteArray signature = QCryptographicHash::hash(payload, QCryptographicHash::Sha256);
        obj["_copyright"] = copyright;
        obj["_timestamp"] = timestamp;
        obj["_signature"] = QString(signature.toHex());
    }

    QJsonArray children;
    auto childNodes = root->childNodes();
    for (int i = 0; i < childNodes.size(); ++i) {
        QString childId = idPrefix + "." + QString::number(i + 1);
        children.append(serialize(childNodes[i], childId));
    }
    obj["children"] = children;

    // 概要节点不参与 children，单独存一份；覆盖区间用兄弟下标表示，
    // 这样结构变化后重新打开文件也能还原到正确的一段。
    if (!root->summaryNodes().isEmpty()) {
        QJsonArray summaries;
        const auto summariesOfNode = root->summaryNodes();
        for (int i = 0; i < summariesOfNode.size(); ++i) {
            MindMapNode* summary = summariesOfNode.at(i);
            if (!summary) continue;
            QJsonObject summaryObj =
                serialize(summary, idPrefix + ".s" + QString::number(i + 1));
            summaryObj["coverFrom"] = summary->coverFirstIndex();
            summaryObj["coverTo"] = summary->coverLastIndex();
            summaries.append(summaryObj);
        }
        obj["summaries"] = summaries;
    }
    return obj;
}


static MindMapNode* deserializeNode(const QJsonObject& obj, QGraphicsScene* scene,
                                   const MindMapIO::LoadProgressCallback& progress,
                                   int totalNodes, int& currentNode, bool& cancelled) {
    if (cancelled) return nullptr;
    ++currentNode;
    if (progress && !progress({MindMapIO::LoadProgress::Stage::BuildingNodes,
                               currentNode, totalNodes, QStringLiteral("正在创建节点与内容")})) {
        cancelled = true;
        return nullptr;
    }
    if (currentNode % 32 == 0) QCoreApplication::processEvents(QEventLoop::ExcludeUserInputEvents);
    bool expanded = obj.value("expanded").toBool(true);

    auto* node = new MindMapNode("", nullptr);
    if (obj.contains("styles")) {
        node->setLevelStyles(MindMapLevelStyles::fromJson(obj.value("styles").toObject()));
    }
    // 【修复】先不设置 expanded，等子树全部挂载完毕后再统一应用
    if (scene) scene->addItem(node);

    // 加载 blocks
    QJsonArray blocksArray = obj["blocks"].toArray();
    if (!blocksArray.isEmpty()) {
        // 清除默认创建的文本块
        node->clearBlocks();

        for (const auto& blockVal : blocksArray) {
            auto blockObj = blockVal.toObject();
            QString type = blockObj["type"].toString();

            if (type == "text") {
                TextBlock* tb = new TextBlock(node);
                if (blockObj.contains("html")) {
                    tb->setHtml(blockObj["html"].toString());
                } else {
                    tb->setPlainText(blockObj["text"].toString());
                }
                // 【新增】恢复文本块的固定宽度
                if (blockObj.contains("textWidth")) {
                    qreal tw = blockObj["textWidth"].toDouble();
                    if (tw > 0) {
                        tb->textItem()->setFixedTextWidth(tw);
                    }
                }
                node->addBlock(tb);
            } else if (type == "formula") {
                QString latex = blockObj["latex"].toString();
                if (!latex.isEmpty()) {
                    QImage image = MindMapFormulaDialog::renderLatexToImage(latex, 16);
                    if (!image.isNull()) {
                        QPixmap pixmap = QPixmap::fromImage(image);
                        pixmap.setDevicePixelRatio(image.devicePixelRatio());
                        FormulaBlock* fb = new FormulaBlock(pixmap, latex, node);
                        node->addBlock(fb);
                        fb->pixmapItem()->setFormulaBlock(fb);
                    }
                }
            } else if (type == "image") {
                QImage image = base64ToImage(blockObj["data"].toString());
                if (!image.isNull()) {
                    ImageBlock* ib = new ImageBlock(image, node);
                    ib->setImageName(blockObj["name"].toString());
                    qreal w = blockObj["width"].toDouble();
                    qreal h = blockObj["height"].toDouble();
                    if (w > 0 && h > 0) {
                        ib->setImageSize(QSizeF(w, h));
                    }
                    node->addBlock(ib);
                    ib->imageItem()->setImageBlock(ib);
                }
            }
        }
    } else {
        // 兼容旧版：没有 blocks 字段时，从 text 字段加载
        QString text = obj["text"].toString();
        if (!text.isEmpty()) {
            node->clearBlocks();
            TextBlock* tb = new TextBlock(node);
            tb->setPlainText(text);
            node->addBlock(tb);
        }
    }

    QJsonArray children = obj["children"].toArray();
    for (const auto& childVal : children) {
        auto childObj = childVal.toObject();
        auto* child = deserializeNode(childObj, scene, progress, totalNodes, currentNode, cancelled);
        if (cancelled) {
            delete node;
            return nullptr;
        }
        if (child) node->addChild(child);
    }

    // 概要节点必须在 children 全部挂载完之后再建，覆盖区间才解析得到。
    QJsonArray summaries = obj["summaries"].toArray();
    for (const auto& summaryVal : summaries) {
        auto summaryObj = summaryVal.toObject();
        auto* summary =
            deserializeNode(summaryObj, scene, progress, totalNodes, currentNode, cancelled);
        if (cancelled) {
            delete node;
            return nullptr;
        }
        if (!summary) continue;
        node->addSummary(summary, summaryObj.value("coverFrom").toInt(-1),
                         summaryObj.value("coverTo").toInt(-1));
    }

    node->applyStyle(node->styleForCurrentLevel());

    // 【新增】恢复用户拖动过的节点宽度
    if (obj.contains("textBlockWidth")) {
        node->setTextBlockWidth(obj["textBlockWidth"].toDouble());
    }
    // 【修复】在所有子节点都挂载到树后，再应用折叠状态
    node->setExpanded(expanded);
    if (progress && currentNode == totalNodes &&
        !progress({MindMapIO::LoadProgress::Stage::Finalizing, 1, 1,
                   QStringLiteral("正在完成内容恢复")})) {
        cancelled = true;
        delete node;
        return nullptr;
    }
    return node;
}

// Install caches after the entire tree is attached and styled: loading can emit
// document changes and reapply styles while attaching descendants.
static void cacheLoadedContent(MindMapNode* node, const QJsonObject& obj) {
    const QJsonArray blocks = obj.value("blocks").toArray();
    bool compatible = obj.value("version").toInt() == MindMapIO::CURRENT_VERSION
        && !blocks.isEmpty() && blocks.size() == node->blocks().size();
    for (const auto& value : blocks) {
        const QString type = value.toObject().value("type").toString();
        compatible = compatible && (type == "text" || type == "image" || type == "formula");
    }
    if (compatible) {
        QJsonObject local = obj;
        for (const char* key : {"id", "version", "children", "summaries", "expanded", "styles",
                                "_copyright", "_timestamp", "_signature"}) {
            local.remove(QLatin1String(key));
        }
        node->setSerializationCache(local);
    }
    const auto children = node->childNodes();
    const QJsonArray sourceChildren = obj.value("children").toArray();
    for (int i = 0; i < children.size(); ++i) {
        cacheLoadedContent(children[i], sourceChildren[i].toObject());
    }
    const auto summaries = node->summaryNodes();
    const QJsonArray sourceSummaries = obj.value("summaries").toArray();
    for (int i = 0; i < summaries.size(); ++i) {
        cacheLoadedContent(summaries[i], sourceSummaries[i].toObject());
    }
    if (node->childNodes().size() != sourceChildren.size() ||
        node->summaryNodes().size() != sourceSummaries.size()) {
        node->invalidateSerializationCache();
    }
}

MindMapNode* MindMapIO::deserialize(const QJsonObject& obj, QGraphicsScene* scene,
                                    const LoadProgressCallback& progress) {
    LoadingScope loadingScope;
    const int totalNodes = countNodes(obj);
    int currentNode = 0;
    bool cancelled = false;
    MindMapNode* node = deserializeNode(obj, scene, progress, totalNodes, currentNode, cancelled);
    if (cancelled) {
        if (scene) scene->clear();
        return nullptr;
    }
    // 反序列化是自底向上建树的：节点在被父节点收养之前就已经刷过一次样式，
    // 那时 styleRoot() 还指向自己，读到的是默认的层级样式（未开彩虹）。
    // 整棵树接好之后统一按真实根样式刷一遍，确保概要、彩虹分支这类
    // 依赖父链的配色和文件里存的 styles 一致。
    // 必须在 cacheLoadedContent() 之前做：applyLevelStyles 会让根节点的
    // 序列化缓存失效，放在后面会把刚装好的缓存清掉。
    if (node) node->applyLevelStyles(node->levelStyles());
    cacheLoadedContent(node, obj);
    return node;
}

bool MindMapIO::saveToFile(MindMapNode* root, const QString& filePath, QString* errorMessage) {
    PerformanceMetrics::ScopedTimer totalTimer(PerformanceMetrics::Stage::SaveTotal);
    if (errorMessage) errorMessage->clear();
    if (!root) {
        if (errorMessage) *errorMessage = QStringLiteral("没有可保存的根节点。");
        return false;
    }

    QJsonObject doc;
    doc["version"] = CURRENT_VERSION;
    doc["format"] = FILE_FORMAT;
    {
        PerformanceMetrics::ScopedTimer timer(PerformanceMetrics::Stage::SaveSerialize);
        doc["root"] = serialize(root);
    }

    QJsonDocument jsonDoc(doc);
    QByteArray jsonData;
    {
        PerformanceMetrics::ScopedTimer timer(PerformanceMetrics::Stage::SaveJsonEncode);
        jsonData = jsonDoc.toJson(QJsonDocument::Indented);
    }
    {
        PerformanceMetrics::ScopedTimer timer(PerformanceMetrics::Stage::SaveFileWrite);
        QFile file(filePath);
        if (!file.open(QIODevice::WriteOnly | QIODevice::Text)) {
            if (errorMessage) {
                const QFileInfo info(filePath);
                QStringList details;
                details << QStringLiteral("路径：%1").arg(QDir::toNativeSeparators(filePath));
                details << QStringLiteral("系统提示：%1").arg(file.errorString());
                details << QStringLiteral("目录存在：%1").arg(info.dir().exists() ? QStringLiteral("是") : QStringLiteral("否"));
                details << QStringLiteral("文件存在：%1").arg(info.exists() ? QStringLiteral("是") : QStringLiteral("否"));
                details << QStringLiteral("文件可写：%1").arg(info.isWritable() ? QStringLiteral("是") : QStringLiteral("否"));
                // 两个探针：区分「这个进程被整体限制」与「只是这个目录/这个文件不能写」。
                const QString siblingProbe = filePath + QStringLiteral(".write-test");
                QFile sibling(siblingProbe);
                const bool siblingOk = sibling.open(QIODevice::WriteOnly | QIODevice::Text);
                const QString siblingError = sibling.errorString();
                if (siblingOk) { sibling.close(); QFile::remove(siblingProbe); }
                details << QStringLiteral("同目录新建文件：%1")
                               .arg(siblingOk ? QStringLiteral("成功") : QStringLiteral("失败（%1）").arg(siblingError));

                const QString tempProbe = QDir(QDir::tempPath()).filePath(QStringLiteral("leap-save-probe.txt"));
                QFile tempFile(tempProbe);
                const bool tempOk = tempFile.open(QIODevice::WriteOnly | QIODevice::Text);
                const QString tempError = tempFile.errorString();
                if (tempOk) { tempFile.write("x"); tempFile.close(); QFile::remove(tempProbe); }
                details << QStringLiteral("临时目录写入：%1")
                               .arg(tempOk ? QStringLiteral("成功") : QStringLiteral("失败（%1）").arg(tempError));
                details << QStringLiteral("临时目录：%1").arg(QDir::toNativeSeparators(QDir::tempPath()));
                *errorMessage = details.join(QLatin1Char('\n'));
            }
            return false;
        }
        const qint64 written = file.write(jsonData);
        if (written != jsonData.size()) {
            if (errorMessage) {
                *errorMessage = QStringLiteral("写入不完整（%1 / %2 字节）：%3")
                                    .arg(written).arg(jsonData.size()).arg(file.errorString());
            }
            file.close();
            return false;
        }
        file.flush();
    }
    return true;
}

MindMapNode* MindMapIO::loadFromFile(const QString& filePath, QGraphicsScene* scene,
                                     const LoadProgressCallback& progress) {
    LoadingScope loadingScope;
    auto report = [&](LoadProgress::Stage stage, int current, int total, const QString& detail) {
        return !progress || progress({stage, current, total, detail});
    };
    if (!report(LoadProgress::Stage::Parsing, 0, 1, QStringLiteral("正在读取思维导图文件"))) return nullptr;
    QElapsedTimer elapsed;
    elapsed.start();
    QFile file(filePath);
    if (!file.open(QIODevice::ReadOnly | QIODevice::Text)) return nullptr;

    QByteArray data = file.readAll();
    QJsonDocument jsonDoc = QJsonDocument::fromJson(data);
    if (jsonDoc.isNull() || !jsonDoc.isObject()) return nullptr;

    QJsonObject doc = jsonDoc.object();
    if (doc["format"].toString() != QString(FILE_FORMAT)) return nullptr;

    QJsonObject rootObj = doc["root"].toObject();
    if (rootObj.isEmpty()) return nullptr;

    if (elapsed.elapsed() >= 400 &&
        !report(LoadProgress::Stage::Parsing, 1, 1, QStringLiteral("文件读取完成"))) return nullptr;
    return deserialize(rootObj, scene, progress);
}

QString MindMapIO::fileFilter() {
    return "leap files (*.leap);;All files (*)";
}

QString MindMapIO::ensureExtension(const QString& filePath) {
    if (filePath.endsWith(".leap", Qt::CaseInsensitive)) return filePath;
    return filePath + ".leap";
}

