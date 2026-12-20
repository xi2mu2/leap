#include "LoadingOverlay.h"

#include "UiIcon.h"
#include "UiTheme.h"

#include <QAbstractAnimation>
#include <QContextMenuEvent>
#include <QFrame>
#include <QGraphicsDropShadowEffect>
#include <QGraphicsOpacityEffect>
#include <QKeyEvent>
#include <QLabel>
#include <QMouseEvent>
#include <QPainter>
#include <QPropertyAnimation>
#include <QResizeEvent>
#include <QTimer>
#include <QWheelEvent>
#include <QApplication>

namespace {

constexpr int kCardWidth = 620;
constexpr int kCardHeight = 92;
constexpr int kCardTop = 31;
constexpr int kShowDelayMs = 180;
constexpr int kFadeDurationMs = 140;
// 淡入终点不能用精确的 1.0：本浮层整体用 QGraphicsOpacityEffect，卡片自身又用
// QGraphicsDropShadowEffect，嵌套特效在父级 opacity 恰好为 1.0 时 Qt 不会再绘制
// 卡片，只有 <1.0（或去掉其中一个特效）才正常。0.999 视觉上无差别。
constexpr qreal kFadeInEndOpacity = 0.999;

} // namespace

// ============================================================
// LoadingProgressBar
// ============================================================

LoadingProgressBar::LoadingProgressBar(QWidget* parent)
    : QWidget(parent) {
    setObjectName(QStringLiteral("loadingProgress"));
    setFixedHeight(6);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    setAttribute(Qt::WA_TransparentForMouseEvents, true);

    m_timer = new QTimer(this);
    m_timer->setInterval(16);
    connect(m_timer, &QTimer::timeout, this, [this]() {
        if (m_determinate || !isVisible()) return;
        m_phase += 0.0144; // 约 0.9 / 秒
        if (m_phase >= 1.0) m_phase -= 1.0;
        update();
    });
}

qreal LoadingProgressBar::fraction() const {
    if (!m_determinate || m_total <= 0) return 0.0;
    return qBound<qreal>(0.0, static_cast<qreal>(m_current) / static_cast<qreal>(m_total), 1.0);
}

QSize LoadingProgressBar::sizeHint() const {
    return QSize(300, 6);
}

void LoadingProgressBar::setDeterminate(int current, int total) {
    m_determinate = true;
    m_current = current;
    m_total = total;
    m_timer->stop();
    update();
}

void LoadingProgressBar::setIndeterminate() {
    // 已是不确定形态时保留相位，避免每次进度刷新都让滑动块从头开始。
    if (m_determinate) m_phase = 0.0;
    m_determinate = false;
    if (isVisible()) m_timer->start();
    else m_timer->stop();
    update();
}

void LoadingProgressBar::applyTheme(bool dark) {
    m_dark = dark;
    update();
}

void LoadingProgressBar::showEvent(QShowEvent* event) {
    QWidget::showEvent(event);
    syncTimer();
}

void LoadingProgressBar::hideEvent(QHideEvent* event) {
    QWidget::hideEvent(event);
    syncTimer();
}

void LoadingProgressBar::syncTimer() {
    if (!m_determinate && isVisible()) m_timer->start();
    else m_timer->stop();
}

void LoadingProgressBar::paintEvent(QPaintEvent*) {
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing, true);

    const QRectF trackRect(rect());
    const qreal radius = trackRect.height() / 2.0;
    const QColor trackColor = m_dark ? QColor(QStringLiteral("#323233"))
                                     : QColor(QStringLiteral("#e2e8f0"));
    const QColor fillColor = m_dark ? QColor(QStringLiteral("#3b82f6"))
                                    : QColor(QStringLiteral("#2563eb"));

    painter.setPen(Qt::NoPen);
    painter.setBrush(trackColor);
    painter.drawRoundedRect(trackRect, radius, radius);

    if (m_determinate) {
        const qreal width = trackRect.width() * fraction();
        if (width <= 0.0) return;
        painter.setBrush(fillColor);
        const qreal fillWidth = qMax(width, trackRect.height());
        painter.drawRoundedRect(QRectF(trackRect.left(), trackRect.top(), fillWidth,
                                       trackRect.height()),
                                radius, radius);
    } else {
        if (trackRect.width() <= 0.0) return;
        const qreal segment = qMax<qreal>(trackRect.height(), trackRect.width() * 0.34);
        // 从完全进入左侧到完全离开右侧：起点 -segment，终点 width。
        const qreal x = -segment + m_phase * (trackRect.width() + segment);
        painter.setBrush(fillColor);
        painter.drawRoundedRect(QRectF(trackRect.left() + x, trackRect.top(), segment,
                                       trackRect.height()),
                                radius, radius);
    }
}

// ============================================================
// LoadingOverlay
// ============================================================

LoadingOverlay::LoadingOverlay(QWidget* parent)
    : QWidget(parent) {
    setObjectName(QStringLiteral("LoadingOverlay"));
    setFocusPolicy(Qt::NoFocus);
    setAttribute(Qt::WA_NoSystemBackground, true);
    hide();
    if (parent) {
        parent->installEventFilter(this);
        setGeometry(parent->rect());
    }

    m_card = new QFrame(this);
    m_card->setObjectName(QStringLiteral("loadingCard"));
    m_card->setAttribute(Qt::WA_StyledBackground, true);

    m_iconLabel = new QLabel(m_card);
    m_iconLabel->setObjectName(QStringLiteral("loadingBadge"));
    m_iconLabel->setAttribute(Qt::WA_StyledBackground, true);
    m_iconLabel->setAlignment(Qt::AlignCenter);
    m_iconLabel->setFixedSize(36, 36);
    m_iconLabel->setAttribute(Qt::WA_TransparentForMouseEvents, true);

    m_titleLabel = new QLabel(m_card);
    m_titleLabel->setObjectName(QStringLiteral("loadingTitle"));
    m_detailLabel = new QLabel(m_card);
    m_detailLabel->setObjectName(QStringLiteral("loadingDetail"));

    QFont titleFont = m_titleLabel->font();
    titleFont.setPixelSize(15);
    titleFont.setBold(true);
    m_titleLabel->setFont(titleFont);
    QFont detailFont = m_detailLabel->font();
    detailFont.setPixelSize(12);
    m_detailLabel->setFont(detailFont);

    m_titleLabel->setAttribute(Qt::WA_TransparentForMouseEvents, true);
    m_detailLabel->setAttribute(Qt::WA_TransparentForMouseEvents, true);

    m_progress = new LoadingProgressBar(m_card);

    m_opacity = new QGraphicsOpacityEffect(this);
    m_opacity->setOpacity(0.0);
    setGraphicsEffect(m_opacity);

    m_shadow = new QGraphicsDropShadowEffect(m_card);
    m_shadow->setBlurRadius(24);
    m_shadow->setOffset(0, 6);
    m_shadow->setColor(QColor(0, 0, 0, 45));
    m_card->setGraphicsEffect(m_shadow);

    m_showDelayTimer = new QTimer(this);
    m_showDelayTimer->setSingleShot(true);
    m_showDelayTimer->setInterval(kShowDelayMs);
    connect(m_showDelayTimer, &QTimer::timeout, this, [this]() {
        if (!m_active) return;
        layoutCard();
        show();
        raise();
        m_opacity->setOpacity(0.0);
        m_fadeAnimation->stop();
        m_fadeAnimation->setDuration(kFadeDurationMs);
        m_fadeAnimation->setStartValue(0.0);
        m_fadeAnimation->setEndValue(kFadeInEndOpacity);
        m_fadeAnimation->start();
    });

    m_fadeAnimation = new QPropertyAnimation(m_opacity, "opacity", this);
    m_fadeAnimation->setDuration(kFadeDurationMs);
    connect(m_fadeAnimation, &QAbstractAnimation::finished, this, &LoadingOverlay::onFadeFinished);

    applyTheme(false);
}

void LoadingOverlay::applyTheme(bool dark) {
    m_dark = dark;
    const UiTheme::Tokens t = dark ? UiTheme::dark() : UiTheme::light();
    const QColor badgeBg = dark ? QColor(QStringLiteral("#2f5f9e")) : QColor(QStringLiteral("#eff6ff"));
    const QColor iconColor = dark ? QColor(QStringLiteral("#cbd5e1")) : t.textSecondary;

    m_iconLabel->setPixmap(UiIcon::pixmap(QStringLiteral("document"), iconColor, 20));
    m_shadow->setColor(dark ? QColor(0, 0, 0, 150) : QColor(0, 0, 0, 45));

    m_card->setStyleSheet(QStringLiteral(
        "QFrame#loadingCard {"
        "  background-color: %1;"
        "  border: 1px solid %2;"
        "  border-radius: 16px;"
        "}"
        "QLabel#loadingTitle { color: %3; }"
        "QLabel#loadingDetail { color: %4; }"
        "QLabel#loadingBadge { background-color: %5; border-radius: 10px; }")
        .arg(UiTheme::css(t.card),
             UiTheme::css(t.border),
             UiTheme::css(t.textPrimary),
             UiTheme::css(t.textSecondary),
             UiTheme::css(badgeBg)));

    if (m_progress) m_progress->applyTheme(dark);
    update();
}

void LoadingOverlay::begin(const QString& title, const QString& detail) {
    m_active = true;
    m_title = title;
    m_detail = detail;
    if (QWidget* parent = parentWidget()) setGeometry(parent->rect());
    setAttribute(Qt::WA_TransparentForMouseEvents, false);
    m_progress->setIndeterminate();
    updateLabels();

    if (isVisible()) {
        m_fadeAnimation->stop();
        m_showDelayTimer->stop();
        m_opacity->setOpacity(kFadeInEndOpacity);
        layoutCard();
        raise();
    } else if (!m_showDelayTimer->isActive()) {
        m_opacity->setOpacity(0.0);
        m_showDelayTimer->start();
    }
}

void LoadingOverlay::setState(const QString& title, const QString& detail, bool determinate,
                              int current, int total) {
    if (!m_active) return;
    m_title = title;
    m_detail = detail;
    updateLabels();
    setProgress(determinate, current, total);
}

void LoadingOverlay::setProgress(bool determinate, int current, int total) {
    if (determinate) m_progress->setDeterminate(current, total);
    else m_progress->setIndeterminate();
}

void LoadingOverlay::finish() {
    m_active = false;
    m_showDelayTimer->stop();

    if (!isVisible()) {
        m_fadeAnimation->stop();
        m_opacity->setOpacity(0.0);
        hide();
        return;
    }

    // 淡出期间不再遮挡新画布。
    setAttribute(Qt::WA_TransparentForMouseEvents, true);
    m_fadeAnimation->stop();
    m_fadeAnimation->setDuration(kFadeDurationMs);
    m_fadeAnimation->setStartValue(m_opacity->opacity());
    m_fadeAnimation->setEndValue(0.0);
    m_fadeAnimation->start();
}

void LoadingOverlay::showNow() {
    if (!m_active) return;
    m_showDelayTimer->stop();
    m_fadeAnimation->stop();
    m_opacity->setOpacity(kFadeInEndOpacity);
    layoutCard();
    if (!isVisible()) show();
    raise();
}

void LoadingOverlay::onFadeFinished() {
    if (m_active) return;
    hide();
    m_opacity->setOpacity(0.0);
    setAttribute(Qt::WA_TransparentForMouseEvents, false);
}

QString LoadingOverlay::titleText() const { return m_title; }
QString LoadingOverlay::detailText() const { return m_detail; }
bool LoadingOverlay::isDeterminate() const { return m_progress && m_progress->isDeterminate(); }
LoadingProgressBar* LoadingOverlay::progressBar() const { return m_progress; }

void LoadingOverlay::updateLabels() {
    if (!m_titleLabel || !m_detailLabel) return;
    const int width = m_titleLabel->width() > 0 ? m_titleLabel->width() : 400;
    m_titleLabel->setText(m_titleLabel->fontMetrics().elidedText(m_title, Qt::ElideRight, width));
    m_detailLabel->setText(m_detailLabel->fontMetrics().elidedText(m_detail, Qt::ElideRight, width));
}

void LoadingOverlay::layoutCard() {
    if (!m_card) return;
    const int cardWidth = qMax(0, qMin(kCardWidth, width() - 48));
    const int x = (width() - cardWidth) / 2;
    const int y = qMin(kCardTop, qMax(0, height() - kCardHeight));
    m_card->setGeometry(x, y, cardWidth, kCardHeight);

    const int margin = 18;
    const int iconSize = 36;
    const int textX = margin + iconSize + 14;
    const int rightMargin = margin + 22;
    const int textWidth = qMax(40, cardWidth - rightMargin - textX);

    m_iconLabel->setGeometry(margin, 20, iconSize, iconSize);
    m_titleLabel->setGeometry(textX, 15, textWidth, 22);
    m_detailLabel->setGeometry(textX, 40, textWidth, 18);

    const int progressY = kCardHeight - 22;
    const int progressWidth = qMax(40, cardWidth - rightMargin - margin);
    m_progress->setGeometry(margin, progressY, progressWidth, 6);
    updateLabels();
}

bool LoadingOverlay::eventFilter(QObject* watched, QEvent* event) {
    if (watched == parentWidget() &&
        (event->type() == QEvent::Resize || event->type() == QEvent::Show)) {
        if (QWidget* parent = parentWidget()) setGeometry(parent->rect());
        if (m_active) raise();
    }
    return QWidget::eventFilter(watched, event);
}

void LoadingOverlay::paintEvent(QPaintEvent*) {
    QPainter painter(this);
    painter.fillRect(rect(), m_dark ? QColor(0, 0, 0, 42) : QColor(255, 255, 255, 105));
}

void LoadingOverlay::resizeEvent(QResizeEvent* event) {
    QWidget::resizeEvent(event);
    layoutCard();
}

void LoadingOverlay::mousePressEvent(QMouseEvent* event) {
    event->accept();
}

void LoadingOverlay::mouseReleaseEvent(QMouseEvent* event) {
    event->accept();
}

void LoadingOverlay::mouseDoubleClickEvent(QMouseEvent* event) {
    event->accept();
}

void LoadingOverlay::wheelEvent(QWheelEvent* event) {
    event->accept();
}

void LoadingOverlay::contextMenuEvent(QContextMenuEvent* event) {
    event->accept();
}

void LoadingOverlay::keyPressEvent(QKeyEvent* event) {
    event->accept();
}
