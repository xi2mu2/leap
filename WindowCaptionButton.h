#pragma once

#include <QAbstractButton>
#include <QColor>

// 自绘标题栏的最小化 / 最大化(还原) / 关闭按钮。
// 使用标准 46×48 命中区域；关闭按钮悬停时使用系统红色。
class WindowCaptionButton : public QAbstractButton {
public:
    enum class Kind {
        Minimize,
        Maximize,
        Close,
    };

    explicit WindowCaptionButton(Kind kind, QWidget* parent = nullptr);

    void setColors(const QColor& backgroundColor,
                   const QColor& iconColor,
                   const QColor& hoverBackground,
                   const QColor& pressedBackground,
                   const QColor& closeHoverBackground,
                   const QColor& closeHoverIcon,
                   const QColor& focusRing);
    void setMaximized(bool maximized);

    QSize sizeHint() const override;

protected:
    void paintEvent(QPaintEvent* event) override;
    void enterEvent(QEnterEvent* event) override;
    void leaveEvent(QEvent* event) override;

private:
    Kind m_kind;
    bool m_maximized = false;
    bool m_hover = false;
    QColor m_backgroundColor{255, 255, 255};
    QColor m_iconColor{32, 33, 36};
    QColor m_hoverBackground{232, 234, 237};
    QColor m_pressedBackground{218, 220, 224};
    QColor m_closeHoverBackground{232, 17, 35};
    QColor m_closeHoverIcon{255, 255, 255};
    QColor m_focusRing{26, 115, 232};
};
