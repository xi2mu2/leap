#include "../plugins/find_replace/FindReplaceEngine.h"

#include <QApplication>
#include <QDebug>
#include <QJsonArray>
#include <QJsonObject>
#include <QString>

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

} // namespace

int main(int argc, char** argv) {
    QApplication app(argc, argv);
    if (literalSearchAndOptions() != 0) return 1;
    if (regexGuardsAndUnicode() != 0) return 1;
    qInfo() << "FindReplaceEngineTest (search) passed";
    return 0;
}
