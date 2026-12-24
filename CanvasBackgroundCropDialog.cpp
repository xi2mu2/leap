#include "CanvasBackgroundCropDialog.h"

#include <QHBoxLayout>
#include <QLabel>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPushButton>
#include <QSlider>
#include <QVBoxLayout>
#include <QWheelEvent>
#include <cmath>

namespace {
constexpr qreal kMinScale = kMinBackgroundCropScale;
constexpr qreal kMaxScale = kMaxBackgroundCropScale;
constexpr int kFrameMargin = 16;
} // namespace

// 自绘区域：固定比例的裁剪框居中，框内绘制图片，框外暗化。
class CanvasBackgroundCropDialog::Canvas : public QWidget {
public:
    explicit Canvas(QWidget* parent = nullptr) : QWidget(parent) {
        setMouseTracking(false);
        setMinimumSize(480, 320);
    }

    void setCropBoxSize(const QSizeF& size) { m_cropBoxSize = size; }

    QRectF frameRect() const {
        if (!m_image || m_image->isNull() || m_cropBoxSize.isEmpty()) return QRectF();
        const QSizeF available(width() - 2 * kFrameMargin, height() - 2 * kFrameMargin);
        if (available.width() <= 0 || available.height() <= 0) return QRectF();
        const qreal aspect = m_cropBoxSize.width() / m_cropBoxSize.height();
        qreal w = available.width();
        qreal h = w / aspect;
        if (h > available.height()) {
            h = available.height();
            w = h * aspect;
        }
        return QRectF((width() - w) / 2.0, (height() - h) / 2.0, w, h);
    }

    // 由对话框状态驱动：crop 归一化区域映射到裁剪框。
    void setState(const QImage* image, const QRectF& crop, bool dragging, const QColor& canvasColor) {
        m_image = image;
        m_crop = crop;
        m_dragging = dragging;
        m_canvasColor = canvasColor;
        update();
    }

    QSize sizeHint() const override { return QSize(720, 480); }

protected:
    void paintEvent(QPaintEvent*) override {
        QPainter painter(this);
        painter.fillRect(rect(), QColor(28, 28, 28));
        const QRectF frame = frameRect();
        if (frame.isEmpty() || !m_image || m_image->isNull()) return;

        const QRectF source(m_crop.x() * m_image->width(), m_crop.y() * m_image->height(),
                            m_crop.width() * m_image->width(), m_crop.height() * m_image->height());
        if (source.width() <= 0 || source.height() <= 0) return;

        // 把整张图按「source 映射到 frame」的同一比例画出来，框外部分只暗化不进入结果。
        const qreal scale = frame.width() / source.width();
        const QPointF origin(frame.left() - source.left() * scale,
                             frame.top() - source.top() * scale);
        const QRectF imageRect(origin, QSizeF(m_image->width() * scale, m_image->height() * scale));

        // 裁剪框内先铺一层画布底色（与画布上的主题底色一致）：
        // 裁剪区域比原图大时，原图之外的部分显示底色。
        painter.fillRect(frame, m_canvasColor);
        painter.save();
        painter.setClipRect(rect());
        painter.setRenderHint(QPainter::SmoothPixmapTransform);
        painter.drawImage(imageRect, *m_image);
        painter.restore();

        // 裁剪框外暗化。
        QPainterPath outside;
        outside.addRect(rect());
        QPainterPath inside;
        inside.addRect(frame);
        painter.fillPath(outside.subtracted(inside), QColor(0, 0, 0, 140));

        // 裁剪框边线；拖动时高亮。
        painter.setPen(QPen(m_dragging ? QColor(59, 130, 246) : QColor(255, 255, 255), 2));
        painter.setBrush(Qt::NoBrush);
        painter.drawRect(frame);
    }

private:
    const QImage* m_image = nullptr;
    QSizeF m_cropBoxSize;
    QRectF m_crop;
    QColor m_canvasColor = QColor(Qt::white);
    bool m_dragging = false;
};

CanvasBackgroundCropDialog::CanvasBackgroundCropDialog(const QImage& image,
                                                       const QRectF& existingCrop,
                                                       const QSizeF& cropBoxSize,
                                                       const QColor& canvasColor, QWidget* parent)
    : QDialog(parent), m_image(image), m_cropBoxSize(cropBoxSize), m_canvasColor(canvasColor) {
    setWindowTitle(QStringLiteral("裁剪背景图片"));
    setModal(true);
    if (m_cropBoxSize.width() <= 0 || m_cropBoxSize.height() <= 0) {
        m_cropBoxSize = QSizeF(16, 9);
    }

    m_baseCrop = initialBackgroundCrop(QSizeF(m_image.size()), m_cropBoxSize);

    // 用已有 crop 反推缩放与中心；宽高比与裁剪框一致时结果原样保持。
    QRectF existing = existingCrop.normalized().intersected(QRectF(0, 0, 1, 1));
    if (existing.width() > 0 && existing.height() > 0) {
        const qreal scaleW = m_baseCrop.width() / existing.width();
        const qreal scaleH = m_baseCrop.height() / existing.height();
        m_scale = qBound(kMinScale, qMax(scaleW, scaleH), kMaxScale);
        m_center = existing.center();
    } else {
        m_scale = 1.0;
        m_center = QPointF(0.5, 0.5);
    }
    clampCenter();

    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(16, 16, 16, 12);
    layout->setSpacing(10);

    m_canvas = new Canvas(this);
    m_canvas->setCropBoxSize(m_cropBoxSize);
    m_canvas->setState(&m_image, crop(), false, m_canvasColor);
    layout->addWidget(m_canvas, 1);

    auto* controls = new QHBoxLayout;
    controls->setSpacing(10);
    auto* hint = new QLabel(QStringLiteral("拖动图片调整位置，滚轮或滑块缩放；框外部分不会进入背景。"), this);
    hint->setObjectName(QStringLiteral("hintLabel"));
    hint->setWordWrap(true);
    controls->addWidget(hint, 1);

    m_slider = new QSlider(Qt::Horizontal, this);
    m_slider->setObjectName(QStringLiteral("cropZoomSlider"));
    m_slider->setRange(0, 1000);
    m_slider->setFixedWidth(160);
    controls->addWidget(m_slider);

    auto* reset = new QPushButton(QStringLiteral("重置"), this);
    controls->addWidget(reset);
    layout->addLayout(controls);

    auto* buttons = new QHBoxLayout;
    buttons->addStretch(1);
    auto* cancel = new QPushButton(QStringLiteral("取消"), this);
    auto* ok = new QPushButton(QStringLiteral("确定"), this);
    ok->setObjectName(QStringLiteral("primaryButton"));
    ok->setDefault(true);
    buttons->addWidget(cancel);
    buttons->addWidget(ok);
    layout->addLayout(buttons);

    connect(cancel, &QPushButton::clicked, this, &QDialog::reject);
    connect(ok, &QPushButton::clicked, this, &QDialog::accept);
    connect(reset, &QPushButton::clicked, this, [this]() {
        m_scale = 1.0;
        m_center = QPointF(0.5, 0.5);
        syncSlider();
        updateCanvas();
    });
    // 滑块按对数刻度映射 0.25..4.0（1.0 = 刚好铺满）。
    connect(m_slider, &QSlider::valueChanged, this, [this](int value) {
        if (m_syncing) return;
        const qreal t = value / 1000.0;
        setScale(kMinScale * std::pow(kMaxScale / kMinScale, t));
    });

    m_canvas->installEventFilter(this);
    m_canvas->setMouseTracking(false);
    syncSlider();
    updateCanvas();
    resize(760, 560);
}

QRectF CanvasBackgroundCropDialog::crop() const {
    return backgroundCropFromView(QSizeF(m_image.size()), m_cropBoxSize, m_scale, m_center);
}

void CanvasBackgroundCropDialog::zoomBy(qreal factor) {
    if (factor <= 0) return;
    setScale(m_scale * factor);
}

void CanvasBackgroundCropDialog::panBy(const QPointF& deltaPixels) {
    if (!m_canvas) return;
    const QRectF frame = m_canvas->frameRect();
    if (frame.width() <= 0 || frame.height() <= 0) return;
    const QRectF current = crop();
    // 裁剪区域在裁剪框里占满整框；图片向右拖，可见区域在原图里向左移。
    const qreal dx = -deltaPixels.x() / frame.width() * current.width();
    const qreal dy = -deltaPixels.y() / frame.height() * current.height();
    setCenter(QPointF(m_center.x() + dx, m_center.y() + dy));
}

void CanvasBackgroundCropDialog::setScale(qreal scale) {
    const qreal clamped = qBound(kMinScale, scale, kMaxScale);
    if (qFuzzyCompare(clamped, m_scale)) return;
    m_scale = clamped;
    clampCenter();
    syncSlider();
    updateCanvas();
}

void CanvasBackgroundCropDialog::setCenter(const QPointF& center) {
    m_center = center;
    clampCenter();
    updateCanvas();
}

void CanvasBackgroundCropDialog::clampCenter() {
    const QRectF current = crop();
    const qreal halfW = current.width() / 2.0;
    const qreal halfH = current.height() / 2.0;
    // 裁剪区域比原图大时图片居中，不能拖动。
    m_center.setX(current.width() >= 1.0 ? 0.5 : qBound(halfW, m_center.x(), 1.0 - halfW));
    m_center.setY(current.height() >= 1.0 ? 0.5 : qBound(halfH, m_center.y(), 1.0 - halfH));
}

void CanvasBackgroundCropDialog::syncSlider() {
    if (!m_slider) return;
    m_syncing = true;
    // 对数刻度：0.25..4.0（1.0 刚好铺满）。
    const qreal t = std::log(m_scale / kMinScale) / std::log(kMaxScale / kMinScale);
    m_slider->setValue(qRound(qBound(0.0, t, 1.0) * 1000.0));
    m_syncing = false;
}

void CanvasBackgroundCropDialog::updateCanvas() {
    if (m_canvas) m_canvas->setState(&m_image, crop(), false, m_canvasColor);
}

bool CanvasBackgroundCropDialog::eventFilter(QObject* watched, QEvent* event) {
    if (watched == m_canvas) {
        if (event->type() == QEvent::MouseButtonPress) {
            auto* mouse = static_cast<QMouseEvent*>(event);
            if (mouse->button() == Qt::LeftButton) {
                m_dragStart = mouse->pos();
                m_dragStartCenter = m_center;
                m_dragging = true;
                return true;
            }
        } else if (event->type() == QEvent::MouseMove && m_dragging) {
            auto* mouse = static_cast<QMouseEvent*>(event);
            const QRectF frame = m_canvas->frameRect();
            if (frame.width() > 0 && frame.height() > 0) {
                const QRectF current = crop();
                const QPointF delta = mouse->pos() - m_dragStart;
                const qreal dx = -delta.x() / frame.width() * current.width();
                const qreal dy = -delta.y() / frame.height() * current.height();
                m_center = QPointF(m_dragStartCenter.x() + dx, m_dragStartCenter.y() + dy);
                clampCenter();
                updateCanvas();
            }
            return true;
        } else if (event->type() == QEvent::MouseButtonRelease && m_dragging) {
            m_dragging = false;
            updateCanvas();
            return true;
        } else if (event->type() == QEvent::Wheel) {
            auto* wheel = static_cast<QWheelEvent*>(event);
            const qreal steps = wheel->angleDelta().y() / 120.0;
            zoomBy(std::pow(1.1, steps));
            return true;
        }
    }
    return QDialog::eventFilter(watched, event);
}
