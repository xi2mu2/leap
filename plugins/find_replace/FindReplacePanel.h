#pragma once

#include "FindReplaceEngine.h"

#include <QColor>
#include <QDialog>
#include <QVector>

class QCheckBox;
class QLabel;
class QLineEdit;
class QListWidget;
class QPushButton;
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
    void updateCount(int shownIndex, int total);
    void refreshStatusColor();

    QLineEdit* m_query = nullptr;
    QLineEdit* m_replacement = nullptr;
    QCheckBox* m_caseSensitive = nullptr;
    QCheckBox* m_wholeWord = nullptr;
    QCheckBox* m_useRegex = nullptr;
    QListWidget* m_results = nullptr;
    QLabel* m_count = nullptr;
    QLabel* m_status = nullptr;
    QPushButton* m_prev = nullptr;
    QPushButton* m_next = nullptr;
    bool m_statusIsError = false;
    QColor m_textColor;
    QColor m_accentColor;
    bool m_hasHostColors = false;
};
