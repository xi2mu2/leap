#include "FindReplaceEngine.h"

#include <QChar>
#include <QJsonArray>
#include <QRegularExpression>
#include <QStringList>
#include <QTextDocument>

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

void appendBlockMatches(const QJsonObject& block, const QString& nodeId, int blockIndex,
                        const QRegularExpression& pattern, bool wholeWord,
                        QVector<FindMatch>* out) {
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
        out->append(result);
    }
}

void collectMatches(const QJsonObject& node, const QString& nodeId,
                    const QRegularExpression& pattern, bool wholeWord,
                    QVector<FindMatch>* out) {
    const QJsonArray blocks = node.value(QStringLiteral("blocks")).toArray();
    for (int i = 0; i < blocks.size(); ++i) {
        appendBlockMatches(blocks.at(i).toObject(), nodeId, i, pattern, wholeWord, out);
    }

    const QJsonArray children = node.value(QStringLiteral("children")).toArray();
    for (int i = 0; i < children.size(); ++i) {
        collectMatches(children.at(i).toObject(),
                       nodeId + QLatin1Char('.') + QString::number(i + 1),
                       pattern, wholeWord, out);
    }

    const QJsonArray summaries = node.value(QStringLiteral("summaries")).toArray();
    for (int i = 0; i < summaries.size(); ++i) {
        collectMatches(summaries.at(i).toObject(),
                       nodeId + QStringLiteral(".s") + QString::number(i + 1),
                       pattern, wholeWord, out);
    }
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

    collectMatches(doc, QStringLiteral("1"), pattern, options.wholeWord, &matches);
    return matches;
}
