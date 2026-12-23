#include "IconTextButton.h"

#include "UiColors.h"
#include "UiIcon.h"
#include "UiTheme.h"

#include <QEvent>
#include <QSizePolicy>

IconTextButton::IconTextButton(const QString& iconName, const QString& text,
                               QWidget* parent)
    : QToolButton(parent), m_iconName(iconName), m_text(text) {
    setText(text);
    setAccessibleName(text);
    setToolTip(text);
    setCursor(Qt::PointingHandCursor);
    // 鼠标点击按钮不应抢走画布的键盘焦点；键盘用户仍可通过 Tab 到达按钮。
    setFocusPolicy(Qt::TabFocus);
    setAutoRaise(false);
    setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    setIconSize(QSize(18, 18));
    setFixedHeight(36);
    setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);

    connect(this, &QToolButton::toggled, this, [this]() {
        applyStyleSheet();
    });

    applyStyleSheet();
}

void IconTextButton::changeEvent(QEvent* event) {
    if (event->type() == QEvent::EnabledChange) {
        applyStyleSheet();
    }
    QToolButton::changeEvent(event);
}

void IconTextButton::setIconOnly(bool iconOnly) {
    if (m_iconOnly == iconOnly) {
        return;
    }
    m_iconOnly = iconOnly;
    setToolButtonStyle(iconOnly ? Qt::ToolButtonIconOnly : Qt::ToolButtonTextBesideIcon);
    if (iconOnly) {
        setFixedSize(32, 32);
        if (toolTip().isEmpty()) {
            setToolTip(m_text);
        }
        setAccessibleName(m_text);
    } else {
        setMinimumWidth(0);
        setMaximumWidth(QWIDGETSIZE_MAX);
        setFixedHeight(36);
    }
    applyStyleSheet();
    updateGeometry();
}

void IconTextButton::setIconFromFile(const QString& iconFilePath) {
    m_iconPath = iconFilePath;
    applyStyleSheet();
}

void IconTextButton::applyStyleSheet() {
    const UiTheme::Tokens t = UiColors::isDarkMode() ? UiTheme::dark() : UiTheme::light();

    const QColor textNormal = t.textSecondary;
    const QColor textHover = t.textPrimary;
    const QColor textDisabled = t.textDisabled;
    const QColor checkedText = t.accent;
    const QColor bgHover = t.navHover;
    const QColor bgPressed = t.dark ? t.navHover.lighter(114) : t.navHover.darker(108);

    const int horizontalPadding = m_iconOnly ? 0 : 9;
    const QString css = QStringLiteral(
        "QToolButton {"
        "  background-color: transparent;"
        "  border: 2px solid transparent;"
        "  border-radius: 8px;"
        "  padding: 0 %1px;"
        "  color: %2;"
        "  font-size: 13px;"
        "  font-weight: 500;"
        "}"
        "QToolButton:hover {"
        "  background-color: %3;"
        "  color: %4;"
        "}"
        "QToolButton:pressed {"
        "  background-color: %5;"
        "}"
        "QToolButton:checked {"
        "  background-color: %6;"
        "  border-color: %7;"
        "  color: %8;"
        "}"
        "QToolButton:checked:hover {"
        "  border-color: %9;"
        "}"
        "QToolButton:focus {"
        "  border-color: %10;"
        "}"
        "QToolButton:disabled {"
        "  background-color: transparent;"
        "  color: %11;"
        "}")
        .arg(horizontalPadding)
        .arg(UiTheme::css(textNormal))
        .arg(UiTheme::css(bgHover))
        .arg(UiTheme::css(textHover))
        .arg(UiTheme::css(bgPressed))
        .arg(UiTheme::css(t.accentSoft))
        .arg(UiTheme::css(t.accentBorder))
        .arg(UiTheme::css(checkedText))
        .arg(UiTheme::css(t.accent))
        .arg(UiTheme::css(t.focusRing))
        .arg(UiTheme::css(textDisabled));

    setStyleSheet(css);
    updateIcon();
}

void IconTextButton::updateIcon() {
    const UiTheme::Tokens t = UiColors::isDarkMode() ? UiTheme::dark() : UiTheme::light();
    QColor color = t.textSecondary;
    if (!isEnabled()) {
        color = t.textDisabled;
    } else if (isCheckable() && isChecked()) {
        color = t.accent;
    }

    if (!m_iconPath.isEmpty()) {
        setIcon(UiIcon::iconFromFile(m_iconPath, color, 18));
    } else if (!m_iconName.isEmpty()) {
        setIcon(UiIcon::icon(m_iconName, color, 18));
    } else {
        setIcon(QIcon());
    }
}
