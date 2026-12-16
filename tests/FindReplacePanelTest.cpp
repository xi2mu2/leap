#include "../plugins/find_replace/FindReplacePanel.h"

#include <QApplication>
#include <QDebug>
#include <QLabel>
#include <QListWidget>
#include <QString>

#define CHECK(condition) do { \
    if (!(condition)) { \
        qCritical() << "Failed at" << __LINE__ << #condition; \
        return 1; \
    } \
} while (false)

int main(int argc, char** argv) {
    QApplication app(argc, argv);
    FindReplacePanel panel;
    QVector<FindMatch> matches;
    for (int i = 0; i < 600; ++i) {
        FindMatch match;
        match.nodeId = QStringLiteral("1.%1").arg(i + 1);
        match.blockIndex = 0;
        match.start = 0;
        match.length = 1;
        match.preview = QStringLiteral("item %1").arg(i);
        matches.append(match);
    }

    panel.setMatches(matches, 0);
    QListWidget* list = panel.findChild<QListWidget*>();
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
    qInfo() << "FindReplacePanelTest passed";
    return 0;
}
