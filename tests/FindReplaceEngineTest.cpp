#include "../plugins/find_replace/FindReplaceEngine.h"

#include <QApplication>
#include <QDebug>
#include <QFont>
#include <QJsonArray>
#include <QJsonObject>
#include <QString>
#include <QTextCursor>
#include <QTextDocument>
#include <QStringList>

#define CHECK(condition) do { \
    if (!(condition)) { \
        qCritical() << "Failed at" << __LINE__ << #condition; \
        return 1; \
    } \
} while (false)

namespace {

QJsonObject textBlock(const QString& text, const QString& html = QString()) {
    QJsonObject block;
    block[QStringLiteral("type")] = QStringLiteral("text");
    block[QStringLiteral("text")] = text;
    if (!html.isEmpty()) block[QStringLiteral("html")] = html;
    return block;
}

QJsonObject makeNode(const QString& id, const QJsonArray& blocks,
                     const QJsonArray& children = QJsonArray(),
                     const QJsonArray& summaries = QJsonArray()) {
    QJsonObject node;
    node[QStringLiteral("id")] = id;
    node[QStringLiteral("blocks")] = blocks;
    node[QStringLiteral("children")] = children;
    node[QStringLiteral("summaries")] = summaries;
    node[QStringLiteral("expanded")] = true;
    return node;
}

QJsonObject sampleDoc() {
    const QJsonObject child = makeNode(
        QStringLiteral("1.1"),
        QJsonArray{textBlock(QStringLiteral("find one")),
                   textBlock(QStringLiteral("FIND two"))});
    const QJsonObject summary = makeNode(
        QStringLiteral("1.s1"),
        QJsonArray{textBlock(QStringLiteral("find summary"))});
    return makeNode(QStringLiteral("1"),
                    QJsonArray{textBlock(QStringLiteral("Find root"))},
                    QJsonArray{child}, QJsonArray{summary});
}

int literalSearchAndOptions() {
    const QJsonObject doc = sampleDoc();

    const FindOptions insensitive;
    const QVector<FindMatch> matches =
        FindReplaceEngine::findMatches(doc, QStringLiteral("find"), insensitive);
    CHECK(matches.size() == 4);
    CHECK(matches[0].nodeId == QStringLiteral("1"));
    CHECK(matches[0].blockIndex == 0);
    CHECK(matches[0].start == 0 && matches[0].length == 4);
    CHECK(matches[0].preview == QStringLiteral("Find root"));
    CHECK(matches[1].nodeId == QStringLiteral("1.1"));
    CHECK(matches[1].blockIndex == 0);
    CHECK(matches[2].nodeId == QStringLiteral("1.1"));
    CHECK(matches[2].blockIndex == 1);
    CHECK(matches[3].nodeId == QStringLiteral("1.s1"));

    FindOptions sensitive;
    sensitive.caseSensitive = true;
    const QVector<FindMatch> cased =
        FindReplaceEngine::findMatches(doc, QStringLiteral("FIND"), sensitive);
    CHECK(cased.size() == 1);
    CHECK(cased[0].blockIndex == 1);

    const QJsonObject wordDoc = makeNode(
        QStringLiteral("1"),
        QJsonArray{textBlock(QStringLiteral("cat cat_x cat2 _cat cat."))});
    FindOptions whole;
    whole.wholeWord = true;
    const QVector<FindMatch> words =
        FindReplaceEngine::findMatches(wordDoc, QStringLiteral("cat"), whole);
    CHECK(words.size() == 2);
    CHECK(words[0].start == 0);
    CHECK(words[1].start == 20);
    return 0;
}

int regexGuardsAndUnicode() {
    const QJsonObject doc = makeNode(
        QStringLiteral("1"), QJsonArray{textBlock(QStringLiteral("a😀a* target"))});

    FindOptions regex;
    regex.useRegex = true;
    QString error;
    CHECK(!FindReplaceEngine::validatePattern(QStringLiteral("("), regex, &error));
    CHECK(!error.isEmpty());
    CHECK(FindReplaceEngine::findMatches(doc, QStringLiteral("("), regex).isEmpty());
    CHECK(FindReplaceEngine::findMatches(doc, QStringLiteral("x*"), regex).isEmpty());

    const QVector<FindMatch> stars =
        FindReplaceEngine::findMatches(doc, QStringLiteral("a*"), regex);
    CHECK(stars.size() == 3);
    CHECK(stars[0].start == 0 && stars[0].length == 1);
    CHECK(stars[1].start == 3 && stars[1].length == 1);
    CHECK(stars[2].start == 7 && stars[2].length == 1);

    const QVector<FindMatch> target =
        FindReplaceEngine::findMatches(doc, QStringLiteral("target"), FindOptions{});
    CHECK(target.size() == 1);
    CHECK(target[0].start == 6);
    CHECK(target[0].length == 6);

    error.clear();
    CHECK(FindReplaceEngine::validatePattern(QStringLiteral("a+"), regex, &error));
    CHECK(error.isEmpty());
    return 0;
}

QJsonObject richDoc() {
    QJsonObject rich = textBlock(QStringLiteral("alpha target omega"),
        QStringLiteral("<p><b>alpha target</b> omega</p>"));
    rich[QStringLiteral("textWidth")] = 240;
    QJsonObject image;
    image[QStringLiteral("type")] = QStringLiteral("image");
    image[QStringLiteral("data")] = QStringLiteral("abc");
    QJsonObject formula;
    formula[QStringLiteral("type")] = QStringLiteral("formula");
    formula[QStringLiteral("latex")] = QStringLiteral("x^2");
    return makeNode(QStringLiteral("1"), QJsonArray{rich, image, formula});
}

int replaceOnePreservesFormatting() {
    QJsonObject doc = richDoc();
    const QJsonObject before = doc;
    const FindMatch match =
        FindReplaceEngine::findMatches(doc, QStringLiteral("target"), FindOptions{}).value(0);
    CHECK(match.nodeId == QStringLiteral("1") && match.start == 6 && match.length == 6);

    QString error;
    CHECK(FindReplaceEngine::replaceOne(doc, match, QStringLiteral("there"), &error));
    const QJsonArray blocks = doc[QStringLiteral("blocks")].toArray();
    const QJsonObject block = blocks.at(0).toObject();
    CHECK(block[QStringLiteral("text")].toString() == QStringLiteral("alpha there omega"));
    CHECK(block.contains(QStringLiteral("html")));
    CHECK(block[QStringLiteral("html")].toString().contains(QStringLiteral("there")));
    CHECK(!block[QStringLiteral("html")].toString().contains(QStringLiteral("target")));
    CHECK(block[QStringLiteral("textWidth")].toInt() == 240);
    CHECK(blocks.at(1) == before[QStringLiteral("blocks")].toArray().at(1));
    CHECK(blocks.at(2) == before[QStringLiteral("blocks")].toArray().at(2));

    QTextDocument parsed;
    parsed.setHtml(block[QStringLiteral("html")].toString());
    CHECK(parsed.toPlainText().trimmed() == QStringLiteral("alpha there omega"));
    QTextCursor bold(&parsed);
    bold.setPosition(0);
    bold.setPosition(1, QTextCursor::KeepAnchor);
    CHECK(bold.charFormat().fontWeight() >= QFont::Bold);
    QTextCursor plain(&parsed);
    plain.setPosition(12);
    plain.setPosition(13, QTextCursor::KeepAnchor);
    CHECK(plain.charFormat().fontWeight() < QFont::Bold);
    return 0;
}

int replaceOneTakesFormatFromFirstMatchedChar() {
    QJsonObject doc = makeNode(
        QStringLiteral("1"),
        QJsonArray{textBlock(QStringLiteral("alpha target omega"),
                             QStringLiteral("<p>alpha <b>target</b> omega</p>"))});
    const FindMatch match =
        FindReplaceEngine::findMatches(doc, QStringLiteral("target"), FindOptions{}).value(0);
    QString error;
    CHECK(FindReplaceEngine::replaceOne(doc, match, QStringLiteral("there"), &error));
    const QJsonObject block = doc[QStringLiteral("blocks")].toArray().at(0).toObject();
    CHECK(block[QStringLiteral("text")].toString() == QStringLiteral("alpha there omega"));

    QTextDocument parsed;
    parsed.setHtml(block[QStringLiteral("html")].toString());
    QTextCursor replacement(&parsed);
    replacement.setPosition(6);
    replacement.setPosition(11, QTextCursor::KeepAnchor);
    CHECK(replacement.selectedText() == QStringLiteral("there"));
    CHECK(replacement.charFormat().fontWeight() >= QFont::Bold);
    return 0;
}

int replaceOnePlainTextDoesNotAddHtml() {
    QJsonObject doc = makeNode(
        QStringLiteral("1"), QJsonArray{textBlock(QStringLiteral("find find"))});
    const QVector<FindMatch> matches =
        FindReplaceEngine::findMatches(doc, QStringLiteral("find"), FindOptions{});
    CHECK(matches.size() == 2);
    QString error;
    CHECK(FindReplaceEngine::replaceOne(doc, matches.at(1), QStringLiteral("there"), &error));
    const QJsonObject block =
        doc[QStringLiteral("blocks")].toArray().at(0).toObject();
    CHECK(block[QStringLiteral("text")].toString() == QStringLiteral("find there"));
    CHECK(!block.contains(QStringLiteral("html")));
    return 0;
}

int replaceAllUsesLiteralAndKeepsOtherBlocks() {
    QJsonObject doc = makeNode(
        QStringLiteral("1"),
        QJsonArray{textBlock(QStringLiteral("a1 b2")),
                   textBlock(QStringLiteral("plain a1"))});
    FindOptions regex;
    regex.useRegex = true;
    QString error;
    int count = FindReplaceEngine::replaceAll(
        doc, QStringLiteral("([a-z])(\\d)"), QStringLiteral("$2\\1"), regex, &error);
    CHECK(error.isEmpty());
    CHECK(count == 3);
    const QJsonArray blocks = doc[QStringLiteral("blocks")].toArray();
    CHECK(blocks.at(0).toObject()[QStringLiteral("text")].toString()
          == QStringLiteral("$2\\1 $2\\1"));
    CHECK(blocks.at(1).toObject()[QStringLiteral("text")].toString()
          == QStringLiteral("plain $2\\1"));
    CHECK(!blocks.at(1).toObject().contains(QStringLiteral("html")));

    QJsonObject rich = richDoc();
    const QJsonObject before = rich;
    count = FindReplaceEngine::replaceAll(
        rich, QStringLiteral("target"), QStringLiteral("there"), FindOptions{}, &error);
    CHECK(count == 1);
    CHECK(rich[QStringLiteral("blocks")].toArray().at(0).toObject()
              [QStringLiteral("html")].toString().contains(QStringLiteral("there")));
    CHECK(rich[QStringLiteral("blocks")].toArray().at(1)
          == before[QStringLiteral("blocks")].toArray().at(1));
    CHECK(rich[QStringLiteral("blocks")].toArray().at(2)
          == before[QStringLiteral("blocks")].toArray().at(2));

    QJsonObject invalid = richDoc();
    const QJsonObject invalidBefore = invalid;
    error.clear();
    count = FindReplaceEngine::replaceAll(invalid, QStringLiteral("("),
                                          QStringLiteral("x"), regex, &error);
    CHECK(count == 0);
    CHECK(!error.isEmpty());
    CHECK(invalid == invalidBefore);
    return 0;
}

int replaceOneRejectsStaleOrNonTextMatches() {
    QJsonObject doc = makeNode(
        QStringLiteral("1"), QJsonArray{textBlock(QStringLiteral("abc target"))});
    const FindMatch base =
        FindReplaceEngine::findMatches(doc, QStringLiteral("target"), FindOptions{}).value(0);
    const QJsonObject before = doc;
    QString error;

    FindMatch stale = base;
    stale.start = 999;
    CHECK(!FindReplaceEngine::replaceOne(doc, stale, QStringLiteral("x"), &error));
    CHECK(!error.isEmpty());
    CHECK(doc == before);

    // 文档在查找后发生变化：同一位置已经不是原来的匹配文字。
    QJsonObject changed = makeNode(
        QStringLiteral("1"), QJsonArray{textBlock(QStringLiteral("abc xxxxxx"))});
    FindMatch inRange = base;
    error.clear();
    CHECK(!FindReplaceEngine::replaceOne(changed, inRange, QStringLiteral("x"), &error));
    CHECK(!error.isEmpty());
    CHECK(changed == makeNode(QStringLiteral("1"),
                              QJsonArray{textBlock(QStringLiteral("abc xxxxxx"))}));

    FindMatch missing = base;
    missing.nodeId = QStringLiteral("9.9");
    error.clear();
    CHECK(!FindReplaceEngine::replaceOne(doc, missing, QStringLiteral("x"), &error));
    CHECK(!error.isEmpty());
    CHECK(doc == before);

    QJsonObject media;
    media[QStringLiteral("type")] = QStringLiteral("formula");
    media[QStringLiteral("latex")] = QStringLiteral("x^2");
    QJsonObject withMedia =
        makeNode(QStringLiteral("1"), QJsonArray{textBlock(QStringLiteral("abc")), media});
    const QJsonObject mediaBefore = withMedia;
    FindMatch nonText;
    nonText.nodeId = QStringLiteral("1");
    nonText.blockIndex = 1;
    nonText.start = 0;
    nonText.length = 1;
    error.clear();
    CHECK(!FindReplaceEngine::replaceOne(withMedia, nonText, QStringLiteral("x"), &error));
    CHECK(!error.isEmpty());
    CHECK(withMedia == mediaBefore);
    return 0;
}

int nodePathPopulatedAndNormalized() {
    QJsonObject child = makeNode(
        QStringLiteral("1.1"), QJsonArray{textBlock(QStringLiteral("子节点一"))});
    QJsonObject multiline = makeNode(
        QStringLiteral("1.2"), QJsonArray{textBlock(QStringLiteral("  第一行\n第二行  "))});
    QJsonObject longNode = makeNode(
        QStringLiteral("1.3"),
        QJsonArray{textBlock(QStringLiteral(
            "这是一个超过二十四个字符的非常非常非常非常非常非常长的节点文字"))});
    QJsonObject summary = makeNode(
        QStringLiteral("1.s1"), QJsonArray{textBlock(QStringLiteral("概要匹配"))});
    QJsonObject root = makeNode(
        QStringLiteral("1"), QJsonArray{textBlock(QStringLiteral("根节点"))},
        QJsonArray{child, multiline, longNode}, QJsonArray{summary});

    QVector<FindMatch> matches =
        FindReplaceEngine::findMatches(root, QStringLiteral("根节点"), FindOptions{});
    CHECK(matches.size() == 1);
    CHECK(matches.at(0).nodePath == QStringLiteral("根节点"));

    matches = FindReplaceEngine::findMatches(root, QStringLiteral("子节点一"), FindOptions{});
    CHECK(matches.size() == 1);
    CHECK(matches.at(0).nodePath == QStringLiteral("根节点 › 子节点一"));

    matches = FindReplaceEngine::findMatches(root, QStringLiteral("第二行"), FindOptions{});
    CHECK(matches.size() == 1);
    CHECK(matches.at(0).nodePath == QStringLiteral("根节点 › 第一行 第二行"));

    matches = FindReplaceEngine::findMatches(root, QStringLiteral("概要匹配"), FindOptions{});
    CHECK(matches.size() == 1);
    CHECK(matches.at(0).nodePath == QStringLiteral("根节点 › 概要匹配"));

    matches = FindReplaceEngine::findMatches(root, QStringLiteral("非常"), FindOptions{});
    CHECK(!matches.isEmpty());
    const QStringList parts = matches.at(0).nodePath.split(QStringLiteral(" › "));
    CHECK(parts.size() == 2);
    CHECK(parts.at(1).size() == 24);
    CHECK(parts.at(1).endsWith(QStringLiteral("…")));

    QJsonObject leaf = makeNode(
        QStringLiteral("1.1.1"), QJsonArray{textBlock(QStringLiteral("叶子匹配"))});
    QJsonObject emptyParent = makeNode(
        QStringLiteral("1.1"), QJsonArray{}, QJsonArray{leaf});
    QJsonObject rootWithEmpty = makeNode(
        QStringLiteral("1"), QJsonArray{textBlock(QStringLiteral("根节点"))},
        QJsonArray{emptyParent});
    matches = FindReplaceEngine::findMatches(rootWithEmpty, QStringLiteral("叶子匹配"),
                                             FindOptions{});
    CHECK(matches.size() == 1);
    CHECK(matches.at(0).nodePath
          == QStringLiteral("根节点 › （空节点） › 叶子匹配"));
    return 0;
}

} // namespace

int main(int argc, char** argv) {
    QApplication app(argc, argv);
    if (literalSearchAndOptions() != 0) return 1;
    if (regexGuardsAndUnicode() != 0) return 1;
    if (replaceOnePreservesFormatting() != 0) return 1;
    if (replaceOnePlainTextDoesNotAddHtml() != 0) return 1;
    if (replaceOneTakesFormatFromFirstMatchedChar() != 0) return 1;
    if (replaceAllUsesLiteralAndKeepsOtherBlocks() != 0) return 1;
    if (replaceOneRejectsStaleOrNonTextMatches() != 0) return 1;
    if (nodePathPopulatedAndNormalized() != 0) return 1;
    qInfo() << "FindReplaceEngineTest passed";
    return 0;
}
