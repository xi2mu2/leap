#include "FloatingEditToolbar.h"

#include "UiColors.h"
#include "UiIcon.h"
#include "UiTheme.h"

#include <QHBoxLayout>
#include <QToolButton>

FloatingEditToolbar::FloatingEditToolbar(QWidget* parent)
    : QFrame(parent) {
    setObjectName(QStringLiteral("FloatingEditToolbar"));
    setWindowFlags(Qt::Widget);
    setAttribute(Qt::WA_StyledBackground, true);
    setFocusPolicy(Qt::NoFocus);
    hide();

    auto* layout = new QHBoxLayout(this);
    layout->setContentsMargins(4, 4, 4, 4);
    layout->setSpacing(2);

    connect(addButton(QStringLiteral("bold"), QStringLiteral("加粗")), &QToolButton::clicked,
            this, &FloatingEditToolbar::boldRequested);
    connect(addButton(QStringLiteral("italic"), QStringLiteral("斜体")), &QToolButton::clicked,
            this, &FloatingEditToolbar::italicRequested);
    connect(addButton(QStringLiteral("underline"), QStringLiteral("下划线")), &QToolButton::clicked,
            this, &FloatingEditToolbar::underlineRequested);

    m_highlightButton = addButton(QStringLiteral("highlight"), QStringLiteral("高亮"));
    m_highlightButton->setObjectName(QStringLiteral("highlightMainButton"));
    connect(m_highlightButton, &QToolButton::clicked, this, &FloatingEditToolbar::highlightRequested);

    m_highlightDropButton = new QToolButton(this);
    m_highlightDropButton->setArrowType(Qt::DownArrow);
    m_highlightDropButton->setToolTip(QStringLiteral("选择高亮颜色"));
    m_highlightDropButton->setFixedSize(16, 28);
    m_highlightDropButton->setFocusPolicy(Qt::StrongFocus);
    layout->addWidget(m_highlightDropButton);
    connect(m_highlightDropButton, &QToolButton::clicked, this, &FloatingEditToolbar::highlightColorRequested);

    layout->addSpacing(3);

    m_doneButton = addButton(QStringLiteral("check"), QStringLiteral("完成编辑 (Enter)"));
    m_doneButton->setProperty("primary", true);
    m_doneButton->setObjectName(QStringLiteral("doneButton"));
    connect(m_doneButton, &QToolButton::clicked, this, &FloatingEditToolbar::doneRequested);

    applyTheme(false);
    setHighlightColor(m_highlightColor);
}

QToolButton* FloatingEditToolbar::addButton(const QString& iconName, const QString& tooltip) {
    auto* button = new QToolButton(this);
    button->setProperty("iconName", iconName);
    button->setIconSize(QSize(16, 16));
    button->setText(QString());
    button->setToolTip(tooltip);
    button->setAccessibleName(tooltip);
    button->setFixedSize(30, 30);
    button->setCursor(Qt::PointingHandCursor);
    button->setFocusPolicy(Qt::StrongFocus);
    button->setAutoRaise(false);
    layout()->addWidget(button);
    return button;
}

void FloatingEditToolbar::applyTheme(bool dark) {
    const UiTheme::Tokens t = dark ? UiTheme::dark() : UiTheme::light();
    QColor panelBg = t.card;
    panelBg.setAlpha(dark ? 236 : 242);

    setStyleSheet(QStringLiteral(
        "QFrame#FloatingEditToolbar {"
        "  background-color: %1;"
        "  border: 1px solid %2;"
        "  border-radius: 10px;"
        "}"
        "QToolButton {"
        "  background-color: transparent;"
        "  border: 1px solid transparent;"
        "  border-radius: 7px;"
        "  color: %3;"
        "}"
        "QToolButton:hover {"
        "  background-color: %4;"
        "  border-color: %2;"
        "}"
        "QToolButton:pressed { background-color: %5; }"
        "QToolButton:focus { border-color: %6; }"
        "QToolButton[primary=\"true\"] {"
        "  background-color: %7;"
        "  border-color: %7;"
        "  color: %8;"
        "}"
        "QToolButton[primary=\"true\"]:hover {"
        "  background-color: %9;"
        "  border-color: %9;"
        "}"
        ).arg(UiTheme::css(panelBg),
              UiTheme::css(t.border),
              UiTheme::css(t.textLabel),
              UiTheme::css(t.navHover),
              UiTheme::css(t.dark ? t.navHover.lighter(114) : t.navHover.darker(108)),
              UiTheme::css(t.focusRing),
              UiTheme::css(t.accent),
              UiTheme::css(t.onAccent),
              UiTheme::css(t.accentHover)));

    updateButtonIcons(t.textLabel);
    if (m_doneButton) {
        m_doneButton->setIcon(UiIcon::icon(QStringLiteral("check"), t.onAccent, 16));
    }
}

void FloatingEditToolbar::setHighlightColor(const QColor& color) {
    if (!color.isValid() || !m_highlightButton) return;
    m_highlightColor = color;
    m_highlightButton->setStyleSheet(
        QStringLiteral("QToolButton#highlightMainButton { border-bottom: 3px solid %1; }")
            .arg(color.name()));
}

void FloatingEditToolbar::updateButtonIcons(const QColor& color) {
    const auto buttons = findChildren<QToolButton*>();
    for (auto* button : buttons) {
        const QString iconName = button->property("iconName").toString();
        if (iconName.isEmpty() || button == m_doneButton) {
            continue;
        }
        button->setIcon(UiIcon::icon(iconName, color, 16));
        button->setText(QString());
    }
}
