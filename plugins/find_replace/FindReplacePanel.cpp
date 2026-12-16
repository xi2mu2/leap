#include "FindReplacePanel.h"
#include "LeapPluginApi.h"

#include <QCheckBox>
#include <QCloseEvent>
#include <QColor>
#include <QFont>
#include <QHash>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QRegularExpression>
#include <QStringList>
#include <QTreeWidget>
#include <QTreeWidgetItem>
#include <QPushButton>
#include <QSignalBlocker>
#include <QVBoxLayout>

namespace {

constexpr int kMatchIndexRole = Qt::UserRole;
constexpr int kNodeIdRole = Qt::UserRole + 1;
constexpr int kSnippetContext = 20;

}

FindReplacePanel::FindReplacePanel(QWidget* parent)
    : QDialog(parent) {
    setWindowTitle(QStringLiteral("查找和替换"));
    setModal(false);
    resize(520, 460);

    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(16, 14, 16, 14);
    layout->setSpacing(8);

    m_query = new QLineEdit(this);
    m_query->setPlaceholderText(QStringLiteral("查找文本或正则表达式"));
    layout->addWidget(m_query);

    m_replacement = new QLineEdit(this);
    m_replacement->setPlaceholderText(QStringLiteral("替换为"));
    layout->addWidget(m_replacement);

    auto* optionsRow = new QHBoxLayout();
    m_caseSensitive = new QCheckBox(QStringLiteral("区分大小写"), this);
    m_wholeWord = new QCheckBox(QStringLiteral("全字匹配"), this);
    m_useRegex = new QCheckBox(QStringLiteral("正则表达式"), this);
    optionsRow->addWidget(m_caseSensitive);
    optionsRow->addWidget(m_wholeWord);
    optionsRow->addWidget(m_useRegex);
    optionsRow->addStretch(1);
    layout->addLayout(optionsRow);

    auto* countRow = new QHBoxLayout();
    m_count = new QLabel(this);
    countRow->addWidget(m_count);
    countRow->addStretch(1);
    m_prev = new QPushButton(QStringLiteral("上一处"), this);
    m_next = new QPushButton(QStringLiteral("下一处"), this);
    countRow->addWidget(m_prev);
    countRow->addWidget(m_next);
    layout->addLayout(countRow);

    auto* replaceRow = new QHBoxLayout();
    replaceRow->addStretch(1);
    auto* replaceButton = new QPushButton(QStringLiteral("替换"), this);
    auto* replaceAllButton = new QPushButton(QStringLiteral("全部替换"), this);
    replaceRow->addWidget(replaceButton);
    replaceRow->addWidget(replaceAllButton);
    layout->addLayout(replaceRow);

    m_results = new QTreeWidget(this);
    m_results->setHeaderHidden(true);
    m_results->setRootIsDecorated(true);
    m_results->setSelectionMode(QAbstractItemView::SingleSelection);
    layout->addWidget(m_results, 1);

    m_status = new QLabel(this);
    m_status->setWordWrap(true);
    layout->addWidget(m_status);

    connect(m_query, &QLineEdit::textChanged, this, [this](const QString&) {
        emit searchChanged();
    });
    connect(m_caseSensitive, &QCheckBox::toggled, this, [this](bool) {
        emit searchChanged();
    });
    connect(m_wholeWord, &QCheckBox::toggled, this, [this](bool) {
        emit searchChanged();
    });
    connect(m_useRegex, &QCheckBox::toggled, this, [this](bool) {
        emit searchChanged();
    });
    connect(m_prev, &QPushButton::clicked, this, &FindReplacePanel::previousRequested);
    connect(m_next, &QPushButton::clicked, this, &FindReplacePanel::nextRequested);
    connect(replaceButton, &QPushButton::clicked, this, &FindReplacePanel::replaceRequested);
    connect(replaceAllButton, &QPushButton::clicked, this, &FindReplacePanel::replaceAllRequested);
    connect(m_results, &QTreeWidget::itemClicked, this, [this](QTreeWidgetItem* item, int) {
        if (!item) return;
        const QVariant index = item->data(0, kMatchIndexRole);
        if (index.isValid()) emit matchActivated(index.toInt());
    });
    connect(m_results, &QTreeWidget::itemExpanded, this, [this](QTreeWidgetItem* item) {
        if (!item || m_rebuilding) return;
        const QVariant nodeId = item->data(0, kNodeIdRole);
        if (nodeId.isValid()) m_collapsedNodeIds.remove(nodeId.toString());
    });
    connect(m_results, &QTreeWidget::itemCollapsed, this, [this](QTreeWidgetItem* item) {
        if (!item || m_rebuilding) return;
        const QVariant nodeId = item->data(0, kNodeIdRole);
        if (nodeId.isValid()) m_collapsedNodeIds.insert(nodeId.toString());
    });

    m_count->setText(QStringLiteral("0 / 0"));
}

QString FindReplacePanel::query() const {
    return m_query ? m_query->text() : QString();
}

QString FindReplacePanel::replacement() const {
    return m_replacement ? m_replacement->text() : QString();
}

FindOptions FindReplacePanel::options() const {
    FindOptions result;
    result.caseSensitive = m_caseSensitive && m_caseSensitive->isChecked();
    result.wholeWord = m_wholeWord && m_wholeWord->isChecked();
    result.useRegex = m_useRegex && m_useRegex->isChecked();
    return result;
}

void FindReplacePanel::setOptions(const FindOptions& options) {
    const QSignalBlocker b1(m_caseSensitive);
    const QSignalBlocker b2(m_wholeWord);
    const QSignalBlocker b3(m_useRegex);
    m_caseSensitive->setChecked(options.caseSensitive);
    m_wholeWord->setChecked(options.wholeWord);
    m_useRegex->setChecked(options.useRegex);
}

void FindReplacePanel::setMatches(const QVector<FindMatch>& matches, int currentIndex) {
    m_lastMatches = matches;
    m_lastIndex = currentIndex;
    renderMatches();
}

QString FindReplacePanel::snippetHtml(const FindMatch& match) const {
    if (match.preview.isEmpty()) return QStringLiteral("（空文本）");

    const int previewSize = match.preview.size();
    const int start = qBound(0, match.start, previewSize);
    const int end = qBound(start, match.start + qMax(0, match.length), previewSize);
    const int leftStart = qMax(0, start - kSnippetContext);
    const int rightEnd = qMin(previewSize, end + kSnippetContext);

    auto normalize = [](QString text) {
        text.replace(QRegularExpression(QStringLiteral("\\s+")), QStringLiteral(" "));
        return text;
    };

    QString before = normalize(match.preview.mid(leftStart, start - leftStart));
    QString matched = normalize(match.preview.mid(start, end - start));
    QString after = normalize(match.preview.mid(end, rightEnd - end));
    if (leftStart > 0) before.prepend(QStringLiteral("…"));
    if (rightEnd < previewSize) after.append(QStringLiteral("…"));

    const QString color = (m_hasHostColors ? m_accentColor : palette().text().color()).name();
    const QString escapedMatch = matched.toHtmlEscaped();
    const QString highlighted = matched.isEmpty()
        ? QString()
        : QStringLiteral("<span style=\"color: %1; font-weight: 600;\">%2</span>")
              .arg(color, escapedMatch);
    return before.toHtmlEscaped() + highlighted + after.toHtmlEscaped();
}

void FindReplacePanel::renderMatches() {
    static constexpr int kMaxDisplayedRows = 500;
    const QVector<FindMatch>& matches = m_lastMatches;
    const int currentIndex = m_lastIndex;
    const int displayed = qMin(matches.size(), kMaxDisplayedRows);

    QStringList groupOrder;
    QHash<QString, QTreeWidgetItem*> groups;
    QHash<QString, QString> groupPaths;
    QVector<QTreeWidgetItem*> childItems(displayed, nullptr);
    QString currentGroupNodeId;

    {
        const QSignalBlocker blocker(m_results);
        m_rebuilding = true;
        m_results->clear();

        for (int i = 0; i < displayed; ++i) {
            const FindMatch& match = matches.at(i);
            QTreeWidgetItem* group = groups.value(match.nodeId, nullptr);
            if (!group) {
                group = new QTreeWidgetItem(m_results);
                group->setData(0, kNodeIdRole, match.nodeId);
                groups.insert(match.nodeId, group);
                groupPaths.insert(match.nodeId,
                                  match.nodePath.isEmpty() ? match.nodeId : match.nodePath);
                groupOrder.append(match.nodeId);
            }
            auto* child = new QTreeWidgetItem(group);
            child->setData(0, kMatchIndexRole, i);
            child->setToolTip(0, match.preview);
            auto* label = new QLabel(m_results);
            label->setTextFormat(Qt::RichText);
            label->setText(snippetHtml(match));
            label->setWordWrap(false);
            label->setTextInteractionFlags(Qt::NoTextInteraction);
            label->setAttribute(Qt::WA_TransparentForMouseEvents);
            m_results->setItemWidget(child, 0, label);
            childItems[i] = child;
        }

        if (currentIndex >= 0 && currentIndex < displayed) {
            currentGroupNodeId = matches.at(currentIndex).nodeId;
            m_collapsedNodeIds.remove(currentGroupNodeId);
        }

        for (const QString& nodeId : groupOrder) {
            QTreeWidgetItem* group = groups.value(nodeId, nullptr);
            if (!group) continue;
            group->setText(0, QStringLiteral("%1（%2 处）")
                                  .arg(groupPaths.value(nodeId), QString::number(group->childCount())));
            const bool collapsed = (nodeId != currentGroupNodeId)
                && m_collapsedNodeIds.contains(nodeId);
            group->setExpanded(!collapsed);
        }

        m_rebuilding = false;
    }

    if (currentIndex >= 0 && currentIndex < displayed) {
        QTreeWidgetItem* current = childItems.at(currentIndex);
        m_results->setCurrentItem(current);
        m_results->scrollToItem(current);
    } else {
        m_results->setCurrentItem(nullptr);
    }

    const int total = matches.size();
    if (total <= 0 || currentIndex < 0) {
        m_count->setText(QStringLiteral("0 / %1").arg(total));
    } else {
        m_count->setText(QStringLiteral("%1 / %2").arg(currentIndex + 1).arg(total));
    }
    if (total > kMaxDisplayedRows) {
        m_truncationNotice = QStringLiteral("仅显示前 %1 条，共 %2 条")
                                 .arg(displayed).arg(total);
        m_status->setText(m_truncationNotice);
    } else {
        m_truncationNotice.clear();
    }}

void FindReplacePanel::setStatus(const QString& text, bool error) {
    m_statusIsError = error;
    if (!m_status) return;
    if (text.isEmpty() && !m_truncationNotice.isEmpty()) {
        m_status->setText(m_truncationNotice);
    } else {
        m_status->setText(text);
    }
    refreshStatusColor();
}

QString FindReplacePanel::statusText() const {
    return m_status ? m_status->text() : QString();
}

void FindReplacePanel::refreshStatusColor() {
    if (!m_status || !m_hasHostColors) return;
    const QColor color = m_statusIsError ? m_accentColor : m_textColor;
    m_status->setStyleSheet(QStringLiteral("color: %1;").arg(color.name()));
}

void FindReplacePanel::applyHostColors(LeapHost* host) {
    if (!host) return;
    m_textColor = host->secondaryTextColor();
    m_accentColor = host->accentColor();
    m_hasHostColors = true;

    const QColor text = host->textColor();
    const QColor border = host->borderColor();
    const QColor window = host->windowColor();
    const QColor card = host->cardColor();

    setStyleSheet(QStringLiteral(
        "FindReplacePanel { background: %1; }"
        "QLineEdit, QTreeWidget { color: %2; background: %3; border: 1px solid %4;"
        " border-radius: 4px; padding: 4px; }"
        "QCheckBox, QLabel { color: %2; }"
        "QPushButton { color: %2; background: %3; border: 1px solid %4;"
        " border-radius: 4px; padding: 4px 10px; }")
                      .arg(window.name(), text.name(), card.name(), border.name()));

    refreshStatusColor();
    if (!m_lastMatches.isEmpty()) renderMatches();
}

void FindReplacePanel::focusQuery() {
    if (!m_query) return;
    m_query->setFocus();
    m_query->selectAll();
}

void FindReplacePanel::closeEvent(QCloseEvent* event) {
    emit closed(size());
    QDialog::closeEvent(event);
}
