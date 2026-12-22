#pragma once

#include <QToolButton>

class QGraphicsOpacityEffect;
class QPropertyAnimation;

// 专注模式的退出按钮：平时 50% 不透明度，指针靠近时快速提升到 100%，
// 离开后慢速淡回 50%；点击发出 exitRequested()。
class FocusExitButton : public QToolButton {
    Q_OBJECT
public:
    explicit FocusExitButton(QWidget* parent = nullptr);

    // 由主窗口根据指针与按钮的距离统一控制（不依赖 Qt 的 enter/leave 判定范围）。
    void setNearby(bool nearby);
    bool isNearby() const { return m_nearby; }
    qreal opacity() const;

    void applyTheme(bool dark);

signals:
    void exitRequested();

protected:
    void enterEvent(QEnterEvent* event) override;
    void leaveEvent(QEvent* event) override;

private:
    QGraphicsOpacityEffect* m_opacityEffect = nullptr;
    QPropertyAnimation* m_fadeAnimation = nullptr;
    bool m_nearby = false;
    bool m_dark = false;
};
