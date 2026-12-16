#pragma once

#include "FindReplaceEngine.h"

#include <QColor>
#include <QDialog>
#include <QSet>
#include <QVector>

class QCheckBox;
class QLabel;
class QLineEdit;
class QPushButton;
class QTreeWidget;
class LeapHost;

class FindReplacePanel : public QDialog {
    Q_OBJECT
public:
    explicit FindReplacePanel(QWidget* parent = nullptr);
    QString query() const;
    QString replacement() const;
    FindOptions options() const;
    void setOptions(const FindOptions& options);
    void setMatches(const QVector<FindMatch>& matches, int currentIndex);
    void setStatus(const QString& text, bool error = false);
    QString statusText() const;
    void applyHostColors(LeapHost* host);
    void focusQuery();

signals:
    void searchChanged();
    void previousRequested();
    void nextRequested();
    void matchActivated(int index);
    void replaceRequested();
    void replaceAllRequested();
    void closed(const QSize& size);

protected:
    void closeEvent(QCloseEvent* event) override;

private:
    void renderMatches();
    QString snippetHtml(const FindMatch& match) const;
    void refreshStatusColor();

    QLineEdit* m_query = nullptr;
    QLineEdit* m_replacement = nullptr;
    QCheckBox* m_caseSensitive = nullptr;
    QCheckBox* m_wholeWord = nullptr;
    QCheckBox* m_useRegex = nullptr;
    QTreeWidget* m_results = nullptr;
    QLabel* m_count = nullptr;
    QLabel* m_status = nullptr;
    QPushButton* m_prev = nullptr;
    QPushButton* m_next = nullptr;
    QVector<FindMatch> m_lastMatches;
    int m_lastIndex = -1;
    QSet<QString> m_collapsedNodeIds;
    bool m_rebuilding = false;
    QString m_truncationNotice;
    bool m_statusIsError = false;
    QColor m_textColor;
    QColor m_accentColor;
    bool m_hasHostColors = false;
};
