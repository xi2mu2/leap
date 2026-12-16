#include "../plugins/find_replace/FindReplacePanel.h"

#include <QApplication>
#include <QDebug>
#include <QLabel>
#include <QString>
#include <QTreeWidget>
#include <QTreeWidgetItem>

#define CHECK(condition) do { \
    if (!(condition)) { \
        qCritical() << "Failed at" << __LINE__ << #condition; \
        return 1; \
    } \
} while (false)

namespace {

FindMatch makeMatch(const QString& nodeId, const QString& nodePath,
                    const QString& preview, int start, int length) {
    FindMatch match;
    match.nodeId = nodeId;
    match.nodePath = nodePath;
    match.blockIndex = 0;
    match.start = start;
    match.length = length;
    match.preview = preview;
    match.matchedText = preview.mid(start, length);
    return match;
}

QTreeWidget* treeOf(FindReplacePanel& panel) {
    return panel.findChild<QTreeWidget*>();
}

QString labelText(QTreeWidget* tree, QTreeWidgetItem* item) {
    auto* label = qobject_cast<QLabel*>(tree->itemWidget(item, 0));
    return label ? label->text() : QString();
}

int groupingAndSnippets() {
    FindReplacePanel panel;
    const QString longText = QStringLiteral("前面") + QString(30, QLatin1Char('x'))
        + QStringLiteral("匹配词") + QString(30, QLatin1Char('y')) + QStringLiteral("后面");
    QVector<FindMatch> matches;
    matches.append(makeMatch(QStringLiteral("1"), QStringLiteral("根节点"),
                             QStringLiteral("根节点匹配"), 0, 3));
    matches.append(makeMatch(QStringLiteral("1.1"), QStringLiteral("根节点 › 子节点"),
                             QStringLiteral("这里有匹配词和匹配词"), 3, 3));
    matches.append(makeMatch(QStringLiteral("1.1"), QStringLiteral("根节点 › 子节点"),
                             QStringLiteral("这里有匹配词和匹配词"), 8, 3));
    matches.append(makeMatch(QStringLiteral("1.2"), QStringLiteral("根节点 › 长文本"),
                             longText, 32, 3));
    matches.append(makeMatch(QStringLiteral("1.3"), QStringLiteral("根节点 › （空节点）"),
                             QString(), 0, 0));

    panel.setMatches(matches, 1);
    QTreeWidget* tree = treeOf(panel);
    CHECK(tree != nullptr);
    CHECK(tree->topLevelItemCount() == 4);
    CHECK(tree->topLevelItem(0)->text(0).contains(QStringLiteral("根节点")));
    CHECK(tree->topLevelItem(0)->text(0).contains(QStringLiteral("1 处")));
    CHECK(tree->topLevelItem(0)->childCount() == 1);
    CHECK(tree->topLevelItem(1)->text(0).contains(QStringLiteral("根节点 › 子节点")));
    CHECK(tree->topLevelItem(1)->text(0).contains(QStringLiteral("2 处")));
    CHECK(tree->topLevelItem(1)->childCount() == 2);
    CHECK(tree->topLevelItem(2)->childCount() == 1);
    CHECK(tree->topLevelItem(3)->childCount() == 1);

    const QString hit = labelText(tree, tree->topLevelItem(1)->child(0));
    CHECK(hit.contains(QStringLiteral("匹配词")));
    CHECK(hit.contains(QStringLiteral("font-weight")));

    const QString longSnippet = labelText(tree, tree->topLevelItem(2)->child(0));
    CHECK(longSnippet.contains(QStringLiteral("匹配词")));
    CHECK(longSnippet.contains(QStringLiteral("…")));
    CHECK(tree->topLevelItem(2)->child(0)->toolTip(0) == longText);

    const QString emptySnippet = labelText(tree, tree->topLevelItem(3)->child(0));
    CHECK(emptySnippet.contains(QStringLiteral("空文本")));

    CHECK(tree->currentItem() == tree->topLevelItem(1)->child(0));
    return 0;
}

int groupHeaderClickDoesNotActivate() {
    FindReplacePanel panel;
    QVector<FindMatch> matches;
    matches.append(makeMatch(QStringLiteral("1"), QStringLiteral("根"),
                             QStringLiteral("aaa"), 0, 1));
    panel.setMatches(matches, 0);
    QTreeWidget* tree = treeOf(panel);
    CHECK(tree != nullptr);

    int activated = -1;
    QObject::connect(&panel, &FindReplacePanel::matchActivated, &panel,
                     [&activated](int index) { activated = index; });
    QTreeWidgetItem* group = tree->topLevelItem(0);
    CHECK(group != nullptr);
    QTreeWidgetItem* child = group->child(0);
    CHECK(child != nullptr);

    tree->itemClicked(child, 0);
    CHECK(activated == 0);
    activated = -1;
    tree->itemClicked(group, 0);
    CHECK(activated == -1);
    return 0;
}

int collapseStateSurvivesRefreshAndNavigationExpands() {
    FindReplacePanel panel;
    QVector<FindMatch> matches;
    for (int i = 0; i < 3; ++i) {
        matches.append(makeMatch(QStringLiteral("1.%1").arg(i + 1),
                                 QStringLiteral("根 › 节点%1").arg(i + 1),
                                 QStringLiteral("匹配"), 0, 2));
    }
    panel.setMatches(matches, 0);
    QTreeWidget* tree = treeOf(panel);
    CHECK(tree != nullptr);

    tree->topLevelItem(1)->setExpanded(false);
    panel.setMatches(matches, 0);
    CHECK(!tree->topLevelItem(1)->isExpanded());

    panel.setMatches(matches, 1);
    CHECK(tree->topLevelItem(1)->isExpanded());
    CHECK(tree->currentItem() == tree->topLevelItem(1)->child(0));

    panel.setMatches(matches, 0);
    CHECK(tree->topLevelItem(1)->isExpanded());
    return 0;
}

int groupedCapPreservesTotal() {
    FindReplacePanel panel;
    QVector<FindMatch> matches;
    for (int i = 0; i < 600; ++i) {
        matches.append(makeMatch(QStringLiteral("1.%1").arg(i + 1),
                                 QStringLiteral("根 › 节点%1").arg(i + 1),
                                 QStringLiteral("item %1").arg(i), 0, 1));
    }
    panel.setMatches(matches, 0);
    QTreeWidget* tree = treeOf(panel);
    CHECK(tree != nullptr);
    int shown = 0;
    for (int i = 0; i < tree->topLevelItemCount(); ++i) {
        shown += tree->topLevelItem(i)->childCount();
    }
    CHECK(shown == 500);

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

} // namespace

int main(int argc, char** argv) {
    QApplication app(argc, argv);
    if (groupingAndSnippets() != 0) return 1;
    if (groupHeaderClickDoesNotActivate() != 0) return 1;
    if (collapseStateSurvivesRefreshAndNavigationExpands() != 0) return 1;
    if (groupedCapPreservesTotal() != 0) return 1;
    qInfo() << "FindReplacePanelTest passed";
    return 0;
}
