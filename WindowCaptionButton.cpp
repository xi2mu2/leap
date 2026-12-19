#include "WindowCaptionButton.h"

#include <QEnterEvent>
#include <QEvent>
#include <QPainter>
#include <QPen>

WindowCaptionButton::WindowCaptionButton(Kind kind, QWidget* parent)
    : QAbstractButton(parent), m_kind(kind) {
    setFixedSize(46, 48);
    setFocusPolicy(Qt::NoFocus);
    setCursor(Qt::PointingHandCursor);
    setAttribute(Qt::WA_Hover, true);
    setAccessibleName(kind == Kind::Minimize ? tr("最小化")
                       : kind == Kind::Maximize ? tr("最大化")
                                                : tr("关闭窗口"));
    setToolTip(kind == Kind::Minimize ? tr("最小化")
               : kind == Kind::Maximize ? tr("最大化")
                                        : tr("关闭窗口"));
}

void WindowCaptionButton::setColors(const QColor& backgroundColor,
                                    const QColor& iconColor,
                                    const QColor& hoverBackground,
                                    const QColor& pressedBackground,
                                    const QColor& closeHoverBackground,
                                    const QColor& closeHoverIcon,
                                    const QColor& focusRing) {
    m_backgroundColor = backgroundColor;
    m_iconColor = iconColor;
    m_hoverBackground = hoverBackground;
    m_pressedBackground = pressedBackground;
    m_closeHoverBackground = closeHoverBackground;
    m_closeHoverIcon = closeHoverIcon;
    m_focusRing = focusRing;
    update();
}

void WindowCaptionButton::setMaximized(bool maximized) {
    if (m_maximized == maximized) {
        return;
    }
    m_maximized = maximized;
    if (m_kind == Kind::Maximize) {
        const QString label = m_maximized ? tr("还原") : tr("最大化");
        setToolTip(label);
        setAccessibleName(label);
    }
    update();
}

QSize WindowCaptionButton::sizeHint() const {
    return QSize(46, 48);
}

void WindowCaptionButton::enterEvent(QEnterEvent* event) {
    m_hover = true;
    update();
    QAbstractButton::enterEvent(event);
}

void WindowCaptionButton::leaveEvent(QEvent* event) {
    m_hover = false;
    update();
    QAbstractButton::leaveEvent(event);
}

void WindowCaptionButton::paintEvent(QPaintEvent* /*event*/) {
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing, true);

    const bool closeButton = (m_kind == Kind::Close);
    const bool activeHover = m_hover || underMouse();
    // QAbstractButton 在无样式表时可能是“不透明绘制”控件；不填正常背景会
    // 露出未初始化的黑色区域，看起来像三个黑色按钮。
    QColor background = m_backgroundColor;
    if (isDown()) {
        background = closeButton ? m_closeHoverBackground : m_pressedBackground;
    } else if (activeHover) {
        background = closeButton ? m_closeHoverBackground : m_hoverBackground;
    }
    painter.fillRect(rect(), background);

    const QColor foreground =
        (closeButton && (activeHover || isDown())) ? m_closeHoverIcon : m_iconColor;

    painter.translate(rect().center());
    painter.setBrush(Qt::NoBrush);

    const qreal strokeWidth = 1.2;
    QPen pen(foreground, strokeWidth, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin);
    painter.setPen(pen);

    if (m_kind == Kind::Minimize) {
        painter.drawLine(QPointF(-5.0, 0.0), QPointF(5.0, 0.0));
    } else if (m_kind == Kind::Maximize) {
        if (m_maximized) {
            painter.drawRect(QRectF(-4.5, -2.5, 7.0, 7.0));
            painter.drawRect(QRectF(-2.5, -4.5, 7.0, 7.0));
        } else {
            painter.drawRect(QRectF(-4.5, -4.5, 9.0, 9.0));
        }
    } else {
        painter.drawLine(QPointF(-4.5, -4.5), QPointF(4.5, 4.5));
        painter.drawLine(QPointF(4.5, -4.5), QPointF(-4.5, 4.5));
    }

    if (hasFocus()) {
        QPen focusPen(m_focusRing, 1.0);
        painter.setPen(focusPen);
        painter.setBrush(Qt::NoBrush);
        painter.drawRect(QRectF(-rect().width() / 2.0 + 2.0,
                                -rect().height() / 2.0 + 2.0,
                                rect().width() - 4.0,
                                rect().height() - 4.0));
    }
}
