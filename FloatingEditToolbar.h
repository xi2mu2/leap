#pragma once

#include <QFrame>
#include <QColor>

class QToolButton;

class FloatingEditToolbar : public QFrame {
    Q_OBJECT

public:
    explicit FloatingEditToolbar(QWidget* parent = nullptr);

    void applyTheme(bool dark);
    void setHighlightColor(const QColor& color);

signals:
    void boldRequested();
    void italicRequested();
    void underlineRequested();
    void highlightRequested();
    void highlightColorRequested();
    void alignLeftRequested();
    void alignRightRequested();
    void doneRequested();

private:
    QToolButton* addButton(const QString& iconName, const QString& tooltip);
    void updateButtonIcons(const QColor& color);
    QToolButton* m_highlightButton = nullptr;
    QToolButton* m_highlightDropButton = nullptr;
    QToolButton* m_doneButton = nullptr;
    QColor m_highlightColor{255, 255, 0};
};
