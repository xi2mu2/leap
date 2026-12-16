#include "FindReplacePanel.h"
#include "LeapPluginApi.h"

#include <QCheckBox>
#include <QCloseEvent>
#include <QColor>
#include <QFont>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPushButton>
#include <QSignalBlocker>
#include <QVBoxLayout>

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

    m_results = new QListWidget(this);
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
    connect(m_results, &QListWidget::itemClicked, this, [this](QListWidgetItem* item) {
        const int row = m_results->row(item);
        if (row >= 0) emit matchActivated(row);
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
    static constexpr int kMaxDisplayedRows = 500;
    const int displayed = qMin(matches.size(), kMaxDisplayedRows);
    {
        const QSignalBlocker blocker(m_results);
        m_results->clear();
        for (int i = 0; i < displayed; ++i) {
            const FindMatch& match = matches.at(i);
            const QString text = match.preview.isEmpty() ? QStringLiteral("（空文本）")
                                                         : match.preview;
            auto* item = new QListWidgetItem(text, m_results);
            item->setToolTip(match.nodeId);
        }
        if (currentIndex >= 0 && currentIndex < displayed) {
            m_results->setCurrentRow(currentIndex);
        }
    }
    const int total = matches.size();
    if (total <= 0 || currentIndex < 0) {
        m_count->setText(QStringLiteral("0 / %1").arg(total));
    } else {
        m_count->setText(QStringLiteral("%1 / %2").arg(currentIndex + 1).arg(total));
    }
    if (total > kMaxDisplayedRows) {
        m_status->setText(QStringLiteral("仅显示前 %1 条，共 %2 条")
                              .arg(displayed).arg(total));
    }
}

void FindReplacePanel::setStatus(const QString& text, bool error) {
    m_statusIsError = error;
    if (m_status) m_status->setText(text);
    refreshStatusColor();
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
        "QLineEdit, QListWidget { color: %2; background: %3; border: 1px solid %4;"
        " border-radius: 4px; padding: 4px; }"
        "QCheckBox, QLabel { color: %2; }"
        "QPushButton { color: %2; background: %3; border: 1px solid %4;"
        " border-radius: 4px; padding: 4px 10px; }")
                      .arg(window.name(), text.name(), card.name(), border.name()));

    refreshStatusColor();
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
