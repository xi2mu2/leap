#include "FindReplaceEngine.h"

#include <QChar>
#include <QJsonArray>
#include <QJsonObject>
#include <QRegularExpression>
#include <QStringList>
#include <QTextCursor>
#include <QTextDocument>

#include <algorithm>
#include <functional>

namespace {

QString blockPlainText(const QJsonObject& block) {
    const QString html = block.value(QStringLiteral("html")).toString();
    if (!html.isEmpty()) {
        QTextDocument doc;
        doc.setHtml(html);
        return doc.toPlainText();
    }
    return block.value(QStringLiteral("text")).toString();
}

bool isWordCharacter(QChar ch) {
    return ch.isLetterOrNumber() || ch == QLatin1Char('_');
}

bool hasWordBoundary(const QString& text, int start, int end) {
    if (start > 0 && isWordCharacter(text.at(start - 1))) return false;
    if (end < text.size() && isWordCharacter(text.at(end))) return false;
    return true;
}

QString nodePathSegment(const QJsonObject& node) {
    QString text = node.value(QStringLiteral("text")).toString();
    if (text.trimmed().isEmpty()) {
        QStringList parts;
        const QJsonArray blocks = node.value(QStringLiteral("blocks")).toArray();
        for (int i = 0; i < blocks.size(); ++i) {
            const QJsonObject block = blocks.at(i).toObject();
            if (block.value(QStringLiteral("type")).toString() != QStringLiteral("text")) {
                continue;
            }
            const QString part = blockPlainText(block).simplified();
            if (!part.isEmpty()) parts.append(part);
        }
        text = parts.join(QLatin1Char(' '));
    }
    text = text.simplified();
    if (text.isEmpty()) return QStringLiteral("（空节点）");
    if (text.size() > 24) return text.left(23) + QStringLiteral("…");
    return text;
}

void appendBlockMatches(const QJsonObject& block, const QString& nodeId, int blockIndex,
                        const QString& nodePath, const QRegularExpression& pattern,
                        bool wholeWord, QVector<FindMatch>* out) {
    if (block.value(QStringLiteral("type")).toString() != QStringLiteral("text")) return;
    const QString plain = blockPlainText(block);
    if (!pattern.isValid()) return;

    QRegularExpressionMatchIterator it = pattern.globalMatch(plain);
    while (it.hasNext()) {
        const QRegularExpressionMatch match = it.next();
        const int start = match.capturedStart();
        const int end = match.capturedEnd();
        if (start < 0 || end <= start) continue;
        if (wholeWord && !hasWordBoundary(plain, start, end)) continue;

        FindMatch result;
        result.nodeId = nodeId;
        result.blockIndex = blockIndex;
        result.start = start;
        result.length = end - start;
        result.preview = plain;
        result.matchedText = plain.mid(start, end - start);
        result.nodePath = nodePath;
        out->append(result);
    }
}

void collectMatches(const QJsonObject& node, const QString& nodeId, QStringList path,
                    const QRegularExpression& pattern, bool wholeWord,
                    QVector<FindMatch>* out) {
    path.append(nodePathSegment(node));
    const QString nodePath = path.join(QStringLiteral(" › "));
    const QJsonArray blocks = node.value(QStringLiteral("blocks")).toArray();
    for (int i = 0; i < blocks.size(); ++i) {
        appendBlockMatches(blocks.at(i).toObject(), nodeId, i, nodePath, pattern, wholeWord, out);
    }

    const QJsonArray children = node.value(QStringLiteral("children")).toArray();
    for (int i = 0; i < children.size(); ++i) {
        collectMatches(children.at(i).toObject(),
                       nodeId + QLatin1Char('.') + QString::number(i + 1),
                       path, pattern, wholeWord, out);
    }

    const QJsonArray summaries = node.value(QStringLiteral("summaries")).toArray();
    for (int i = 0; i < summaries.size(); ++i) {
        collectMatches(summaries.at(i).toObject(),
                       nodeId + QStringLiteral(".s") + QString::number(i + 1),
                       path, pattern, wholeWord, out);
    }
}

bool updateNodeInDocument(QJsonObject& node, const QString& prefix, const QString& target,
                          const std::function<bool(QJsonObject&)>& fn) {
    if (prefix == target) return fn(node);
    if (!target.startsWith(prefix + QLatin1Char('.'))) return false;

    const QString rest = target.mid(prefix.size() + 1);
    const int dot = rest.indexOf(QLatin1Char('.'));
    const QString segment = dot < 0 ? rest : rest.left(dot);
    const QString childPrefix = prefix + QLatin1Char('.') + segment;

    if (segment.startsWith(QLatin1Char('s'))) {
        bool ok = false;
        const int index = segment.mid(1).toInt(&ok) - 1;
        QJsonArray summaries = node.value(QStringLiteral("summaries")).toArray();
        if (!ok || index < 0 || index >= summaries.size()) return false;
        QJsonObject child = summaries.at(index).toObject();
        if (!updateNodeInDocument(child, childPrefix, target, fn)) return false;
        summaries[index] = child;
        node[QStringLiteral("summaries")] = summaries;
        return true;
    }

    bool ok = false;
    const int index = segment.toInt(&ok) - 1;
    QJsonArray children = node.value(QStringLiteral("children")).toArray();
    if (!ok || index < 0 || index >= children.size()) return false;
    QJsonObject child = children.at(index).toObject();
    if (!updateNodeInDocument(child, childPrefix, target, fn)) return false;
    children[index] = child;
    node[QStringLiteral("children")] = children;
    return true;
}

bool applyBlockReplacement(QJsonObject& block, const QJsonObject& original,
                           const QVector<FindMatch>& matches, const QString& replacement,
                           QString* error) {
    if (block.value(QStringLiteral("type")).toString() != QStringLiteral("text")) {
        if (error) *error = QStringLiteral("目标块不是文本块");
        return false;
    }
    if (matches.isEmpty()) return true;

    const QString html = block.value(QStringLiteral("html")).toString();
    QTextDocument textDoc;
    if (!html.isEmpty()) {
        textDoc.setHtml(html);
    } else {
        textDoc.setPlainText(original.value(QStringLiteral("text")).toString());
    }

    QVector<FindMatch> ordered = matches;
    std::sort(ordered.begin(), ordered.end(), [](const FindMatch& a, const FindMatch& b) {
        return a.start > b.start;
    });
    for (const FindMatch& match : ordered) {
        if (match.length <= 0 || match.start < 0
            || match.start + match.length > textDoc.toPlainText().size()) {
            if (error) *error = QStringLiteral("匹配位置超出文本范围");
            return false;
        }
        QTextCursor formatCursor(&textDoc);
        formatCursor.setPosition(match.start);
        formatCursor.setPosition(match.start + 1, QTextCursor::KeepAnchor);
        const QTextCharFormat format = formatCursor.charFormat();
        QTextCursor replaceCursor(&textDoc);
        replaceCursor.setPosition(match.start);
        replaceCursor.setPosition(match.start + match.length, QTextCursor::KeepAnchor);
        replaceCursor.insertText(replacement, format);
    }

    block[QStringLiteral("text")] = textDoc.toPlainText();
    if (original.contains(QStringLiteral("html"))) {
        block[QStringLiteral("html")] = textDoc.toHtml();
    }
    return true;
}

} // namespace

bool FindReplaceEngine::validatePattern(const QString& query, const FindOptions& options,
                                        QString* error) {
    if (query.isEmpty() || !options.useRegex) return true;
    QRegularExpression::PatternOptions flags = QRegularExpression::NoPatternOption;
    if (!options.caseSensitive) flags |= QRegularExpression::CaseInsensitiveOption;
    const QRegularExpression pattern(query, flags);
    if (!pattern.isValid()) {
        if (error) *error = pattern.errorString();
        return false;
    }
    return true;
}

QVector<FindMatch> FindReplaceEngine::findMatches(const QJsonObject& doc, const QString& query,
                                                  const FindOptions& options) {
    QVector<FindMatch> matches;
    if (query.isEmpty()) return matches;
    if (!validatePattern(query, options)) return matches;
    if (doc.isEmpty()) return matches;

    QRegularExpression::PatternOptions flags = QRegularExpression::NoPatternOption;
    if (!options.caseSensitive) flags |= QRegularExpression::CaseInsensitiveOption;
    const QString patternText =
        options.useRegex ? query : QRegularExpression::escape(query);
    const QRegularExpression pattern(patternText, flags);

    collectMatches(doc, QStringLiteral("1"), QStringList(), pattern, options.wholeWord, &matches);
    return matches;
}

bool FindReplaceEngine::replaceOne(QJsonObject& doc, const FindMatch& match,
                                   const QString& replacement, QString* error) {
    if (doc.isEmpty()) {
        if (error) *error = QStringLiteral("文档为空");
        return false;
    }
    if (match.nodeId.isEmpty() || match.blockIndex < 0 || match.start < 0 || match.length <= 0) {
        if (error) *error = QStringLiteral("匹配无效");
        return false;
    }

    QJsonObject working = doc;
    bool foundNode = false;
    bool foundBlock = false;
    bool success = false;
    const QString message = QStringLiteral("无法定位匹配");

    const bool found = updateNodeInDocument(
        working, QStringLiteral("1"), match.nodeId,
        [&](QJsonObject& node) -> bool {
            foundNode = true;
            QJsonArray blocks = node.value(QStringLiteral("blocks")).toArray();
            if (match.blockIndex >= blocks.size()) {
                if (error) *error = message;
                return true;
            }
            QJsonObject block = blocks.at(match.blockIndex).toObject();
            if (block.value(QStringLiteral("type")).toString() != QStringLiteral("text")) {
                if (error) *error = QStringLiteral("目标块不是文本块");
                return true;
            }
            const QString plain = blockPlainText(block);
            if (match.start + match.length > plain.size()) {
                if (error) *error = QStringLiteral("匹配位置超出文本范围");
                return true;
            }
            if (!match.matchedText.isEmpty()
                && plain.mid(match.start, match.length) != match.matchedText) {
                if (error) *error = QStringLiteral("匹配已过期，请重新查找");
                return true;
            }
            QTextDocument textDoc;
            const QString html = block.value(QStringLiteral("html")).toString();
            if (!html.isEmpty()) {
                textDoc.setHtml(html);
            } else {
                textDoc.setPlainText(plain);
            }
            QTextCursor formatCursor(&textDoc);
            formatCursor.setPosition(match.start);
            formatCursor.setPosition(match.start + 1, QTextCursor::KeepAnchor);
            const QTextCharFormat format = formatCursor.charFormat();
            QTextCursor replaceCursor(&textDoc);
            replaceCursor.setPosition(match.start);
            replaceCursor.setPosition(match.start + match.length, QTextCursor::KeepAnchor);
            replaceCursor.insertText(replacement, format);
            block[QStringLiteral("text")] = textDoc.toPlainText();
            if (html.size() > 0 || block.contains(QStringLiteral("html"))) {
                block[QStringLiteral("html")] = textDoc.toHtml();
            }
            blocks[match.blockIndex] = block;
            node[QStringLiteral("blocks")] = blocks;
            foundBlock = true;
            success = true;
            return true;
        });

    if (!found) {
        if (error) *error = message;
        return false;
    }
    if (!success) {
        if (error && error->isEmpty()) *error = message;
        return false;
    }
    Q_UNUSED(foundBlock);
    Q_UNUSED(foundNode);
    doc = working;
    return true;
}

int FindReplaceEngine::replaceAll(QJsonObject& doc, const QString& query,
                                  const QString& replacement, const FindOptions& options,
                                  QString* error) {
    if (query.isEmpty()) {
        if (error) error->clear();
        return 0;
    }
    if (!validatePattern(query, options, error)) return 0;
    if (doc.isEmpty()) {
        if (error) error->clear();
        return 0;
    }

    const QVector<FindMatch> matches = findMatches(doc, query, options);
    if (matches.isEmpty()) {
        if (error) error->clear();
        return 0;
    }

    QJsonObject working = doc;
    QVector<FindMatch> group;
    QString nodeId;
    int blockIndex = -1;
    QString failure;
    int total = 0;

    auto flushGroup = [&]() -> bool {
        if (group.isEmpty()) return true;
        bool applied = false;
        updateNodeInDocument(working, QStringLiteral("1"), nodeId,
                             [&](QJsonObject& node) -> bool {
                                 QJsonArray blocks = node.value(QStringLiteral("blocks")).toArray();
                                 if (blockIndex < 0 || blockIndex >= blocks.size()) {
                                     failure = QStringLiteral("无法定位匹配");
                                     return true;
                                 }
                                 const QJsonObject original = blocks.at(blockIndex).toObject();
                                 QJsonObject block = original;
                                 if (!applyBlockReplacement(block, original, group, replacement,
                                                            &failure)) {
                                     return true;
                                 }
                                 blocks[blockIndex] = block;
                                 node[QStringLiteral("blocks")] = blocks;
                                 applied = true;
                                 return true;
                             });
        if (!applied) {
            if (failure.isEmpty()) failure = QStringLiteral("无法定位匹配");
            return false;
        }
        total += group.size();
        group.clear();
        return true;
    };

    for (const FindMatch& match : matches) {
        if (match.nodeId == nodeId && match.blockIndex == blockIndex) {
            group.append(match);
            continue;
        }
        if (!flushGroup()) {
            if (error) *error = failure;
            return 0;
        }
        nodeId = match.nodeId;
        blockIndex = match.blockIndex;
        group.append(match);
    }
    if (!flushGroup()) {
        if (error) *error = failure;
        return 0;
    }

    doc = working;
    if (error) error->clear();
    return total;
}
