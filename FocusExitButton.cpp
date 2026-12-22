#include "FocusExitButton.h"

#include <QGraphicsOpacityEffect>
#include <QPropertyAnimation>

FocusExitButton::FocusExitButton(QWidget* parent)
    : QToolButton(parent) {
    setObjectName(QStringLiteral("focusExit"));
    setText(QStringLiteral("退出"));
    setFixedSize(54, 20);

    m_opacityEffect = new QGraphicsOpacityEffect(this);
    m_opacityEffect->setOpacity(0.5);
    setGraphicsEffect(m_opacityEffect);

    m_fadeAnimation = new QPropertyAnimation(m_opacityEffect, "opacity", this);
    connect(this, &QToolButton::clicked, this, &FocusExitButton::exitRequested);
    applyTheme(false);
}

void FocusExitButton::setNearby(bool nearby) {
    m_nearby = nearby;
    m_fadeAnimation->stop();
    m_fadeAnimation->setStartValue(m_opacityEffect->opacity());
    m_fadeAnimation->setEndValue(nearby ? 1.0 : 0.5);
    m_fadeAnimation->setDuration(nearby ? 100 : 500);
    m_fadeAnimation->start();
}

qreal FocusExitButton::opacity() const {
    return m_opacityEffect ? m_opacityEffect->opacity() : 1.0;
}

void FocusExitButton::applyTheme(bool dark) {
    m_dark = dark;
    if (dark) {
        // 深色主题自动适配：深灰底、浅色字、深灰边框；悬浮沿用工具栏的 navHover。
        setStyleSheet(QStringLiteral(
            "QToolButton#focusExit { background-color: #2d333b; color: #e8eaed; border: 1px solid #4a525d;"
            " border-radius: 6px; font-size: 12px; font-weight: 400; padding: 0 4px; }"
            "QToolButton#focusExit:hover { background-color: #333333; border-color: #5a626d; color: #ffffff; }"
            "QToolButton#focusExit:pressed { background-color: #3d3d3d; }"));
    } else {
        // 浅色主题：白底黑字、1px 浅灰边框；悬浮背景取顶部工具栏的 navHover。
        setStyleSheet(QStringLiteral(
            "QToolButton#focusExit { background-color: #ffffff; color: #202124; border: 1px solid #d0d7de;"
            " border-radius: 6px; font-size: 12px; font-weight: 400; padding: 0 4px; }"
            "QToolButton#focusExit:hover { background-color: #e2e8f0; border-color: #c4ccd4; color: #202124; }"
            "QToolButton#focusExit:pressed { background-color: #d7dee7; }"));
    }
}

void FocusExitButton::enterEvent(QEnterEvent* event) {
    setNearby(true);
    QToolButton::enterEvent(event);
}

void FocusExitButton::leaveEvent(QEvent* event) {
    setNearby(false);
    QToolButton::leaveEvent(event);
}
