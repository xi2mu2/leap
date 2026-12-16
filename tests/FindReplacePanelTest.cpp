#include "../plugins/find_replace/FindReplacePanel.h"

#include <QApplication>
#include <QDebug>
#include <QLabel>
#include <QListWidget>
#include <QScrollBar>
#include <QString>

#define CHECK(condition) do { \
    if (!(condition)) { \
        qCritical() << "Failed at" << __LINE__ << #condition; \
        return 1; \
    } \
} while (false)

namespace {

FindMatch makeMatch(const QString& nodeId, const QString& preview, int start, int length) {
    FindMatch match;
    match.nodeId = nodeId;
    match.nodePath = QStringLiteral("根 › 子节点");
    match.blockIndex = 0;
    match.start = start;
    match.length = length;
    match.preview = preview;
    match.matchedText = preview.mid(start, length);
    return match;
}

QListWidget* listOf(FindReplacePanel& panel) {
    return panel.findChild<QListWidget*>();
}

QString labelText(QListWidget* list, QListWidgetItem* item) {
    auto* label = qobject_cast<QLabel*>(list->itemWidget(item));
    return label ? label->text() : QString();
}

int flatSnippets() {
    FindReplacePanel panel;
    const QString longText = QStringLiteral("前面") + QString(30, QLatin1Char('x'))
        + QStringLiteral("匹配词") + QString(30, QLatin1Char('y')) + QStringLiteral("后面");
    QVector<FindMatch> matches;
    matches.append(makeMatch(QStringLiteral("1"), QStringLiteral("根节点匹配"), 0, 3));
    matches.append(makeMatch(QStringLiteral("1.1"), QStringLiteral("这里有匹配词和匹配词"), 3, 3));
    matches.append(makeMatch(QStringLiteral("1.1"), QStringLiteral("这里有匹配词和匹配词"), 8, 3));
    matches.append(makeMatch(QStringLiteral("1.2"), longText, 32, 3));
    matches.append(makeMatch(QStringLiteral("1.3"), QString(), 0, 0));

    panel.setMatches(matches, 1);
    QListWidget* list = listOf(panel);
    CHECK(list != nullptr);
    CHECK(list->count() == 5);

    const QString hit = labelText(list, list->item(1));
    CHECK(hit.contains(QStringLiteral("匹配词")));
    CHECK(hit.contains(QStringLiteral("font-weight")));

    const QString longSnippet = labelText(list, list->item(3));
    CHECK(longSnippet.contains(QStringLiteral("匹配词")));
    CHECK(longSnippet.contains(QStringLiteral("…")));
    CHECK(list->item(3)->toolTip() == longText);

    const QString emptySnippet = labelText(list, list->item(4));
    CHECK(emptySnippet.contains(QStringLiteral("空文本")));

    CHECK(list->currentRow() == 1);
    return 0;
}

int noGroupRows() {
    FindReplacePanel panel;
    QVector<FindMatch> matches;
    matches.append(makeMatch(QStringLiteral("1.1"), QStringLiteral("aaa"), 0, 1));
    matches.append(makeMatch(QStringLiteral("1.1"), QStringLiteral("aba"), 1, 1));
    panel.setMatches(matches, 0);
    QListWidget* list = listOf(panel);
    CHECK(list != nullptr);
    CHECK(list->count() == 2);
    for (int i = 0; i < list->count(); ++i) {
        const QString text = list->item(i)->text();
        CHECK(!text.contains(QStringLiteral("处")));
        CHECK(!text.contains(QStringLiteral("›")));
    }
    return 0;
}

int capPreservesTotal() {
    FindReplacePanel panel;
    QVector<FindMatch> matches;
    for (int i = 0; i < 600; ++i) {
        matches.append(makeMatch(QStringLiteral("1.%1").arg(i + 1),
                                 QStringLiteral("item %1").arg(i), 0, 1));
    }
    panel.setMatches(matches, 0);
    QListWidget* list = listOf(panel);
    CHECK(list != nullptr);
    CHECK(list->count() == 500);

    bool showsTotal = false;
    for (QLabel* label : panel.findChildren<QLabel*>()) {
        if (label->text().contains(QStringLiteral("600"))
            && label->text().contains(QStringLiteral("500"))) {
            showsTotal = true;
        }
    }
    CHECK(showsTotal);
    return 0;
}

int truncationNoticeSurvivesStatusClear() {
    FindReplacePanel panel;
    QVector<FindMatch> matches;
    for (int i = 0; i < 600; ++i) {
        matches.append(makeMatch(QStringLiteral("1.%1").arg(i + 1),
                                 QStringLiteral("item %1").arg(i), 0, 1));
    }
    panel.setMatches(matches, 0);
    panel.setStatus(QString());
    CHECK(panel.statusText().contains(QStringLiteral("仅显示前 500 条")));
    panel.setStatus(QStringLiteral("没有匹配"), true);
    CHECK(panel.statusText().contains(QStringLiteral("没有匹配")));
    return 0;
}

int staleSelectionClearedPastDisplayCap() {
    FindReplacePanel panel;
    QVector<FindMatch> matches;
    for (int i = 0; i < 600; ++i) {
        matches.append(makeMatch(QStringLiteral("1.%1").arg(i + 1),
                                 QStringLiteral("item %1").arg(i), 0, 1));
    }
    panel.setMatches(matches, 505);
    QListWidget* list = listOf(panel);
    CHECK(list != nullptr);
    CHECK(list->currentRow() == -1);
    return 0;
}

int horizontalScrollbarAvailable() {
    FindReplacePanel panel;
    panel.resize(200, 300);
    const QString longText = QString(200, QLatin1Char('x')) + QStringLiteral("匹配词");
    QVector<FindMatch> matches;
    matches.append(makeMatch(QStringLiteral("1"), longText, 200, 3));
    panel.setMatches(matches, 0);
    panel.show();
    QCoreApplication::processEvents();

    QListWidget* list = listOf(panel);
    CHECK(list != nullptr);
    CHECK(list->horizontalScrollBarPolicy() == Qt::ScrollBarAsNeeded);
    CHECK(list->horizontalScrollBar()->maximum() > 0);
    panel.hide();
    return 0;
}

} // namespace

int main(int argc, char** argv) {
    QApplication app(argc, argv);
    if (flatSnippets() != 0) return 1;
    if (noGroupRows() != 0) return 1;
    if (capPreservesTotal() != 0) return 1;
    if (truncationNoticeSurvivesStatusClear() != 0) return 1;
    if (staleSelectionClearedPastDisplayCap() != 0) return 1;
    if (horizontalScrollbarAvailable() != 0) return 1;
    qInfo() << "FindReplacePanelTest passed";
    return 0;
}
