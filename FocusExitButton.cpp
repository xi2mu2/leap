#include "FocusExitButton.h"

#include <QGraphicsOpacityEffect>
#include <QPropertyAnimation>

FocusExitButton::FocusExitButton(QWidget* parent)
    : QToolButton(parent) {
    setObjectName(QStringLiteral("focusExit"));
    setText(QStringLiteral("退出"));
    setFixedSize(72, 30);

    m_opacityEffect = new QGraphicsOpacityEffect(this);
    m_opacityEffect->setOpacity(0.5);
    setGraphicsEffect(m_opacityEffect);

    m_fadeAnimation = new QPropertyAnimation(m_opacityEffect, "opacity", this);
    connect(this, &QToolButton::clicked, this, &FocusExitButton::exitRequested);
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
    Q_UNUSED(dark)
}

void FocusExitButton::enterEvent(QEnterEvent* event) {
    setNearby(true);
    QToolButton::enterEvent(event);
}

void FocusExitButton::leaveEvent(QEvent* event) {
    setNearby(false);
    QToolButton::leaveEvent(event);
}
