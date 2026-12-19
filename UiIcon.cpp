#include "UiIcon.h"

#include <QFile>
#include <QPainter>
#include <QSvgRenderer>

namespace {

QPixmap newPixmap(int logicalSize) {
    QPixmap pixmap(qMax(1, logicalSize), qMax(1, logicalSize));
    pixmap.fill(Qt::transparent);
    return pixmap;
}

QPixmap renderSvg(const QByteArray& svgData, const QColor& color, int logicalSize) {
    QByteArray tinted = svgData;
    tinted.replace("currentColor", color.name(QColor::HexRgb).toLatin1());

    QSvgRenderer renderer(tinted);
    if (!renderer.isValid()) {
        return QPixmap();
    }

    QPixmap pixmap = newPixmap(logicalSize);
    if (pixmap.isNull()) {
        return QPixmap();
    }
    QPainter painter(&pixmap);
    painter.setRenderHint(QPainter::Antialiasing, true);
    painter.setRenderHint(QPainter::SmoothPixmapTransform, true);
    renderer.render(&painter, QRectF(0, 0, logicalSize, logicalSize));
    return pixmap;
}

QPixmap renderRaster(const QByteArray& imageData, int logicalSize) {
    QPixmap source;
    if (!source.loadFromData(imageData)) {
        return QPixmap();
    }

    QPixmap pixmap = newPixmap(logicalSize);
    if (pixmap.isNull()) {
        return QPixmap();
    }
    QPainter painter(&pixmap);
    painter.setRenderHint(QPainter::Antialiasing, true);
    painter.setRenderHint(QPainter::SmoothPixmapTransform, true);
    const QSizeF scaled = source.size().scaled(logicalSize, logicalSize, Qt::KeepAspectRatio);
    const QPointF offset((logicalSize - scaled.width()) / 2.0,
                         (logicalSize - scaled.height()) / 2.0);
    painter.drawPixmap(QRectF(offset, scaled), source, QRectF(source.rect()));
    return pixmap;
}

QPixmap renderFile(const QString& filePath, const QColor& color, int logicalSize) {
    QFile file(filePath);
    if (!file.open(QIODevice::ReadOnly)) {
        return QPixmap();
    }
    const QByteArray data = file.readAll();
    if (filePath.endsWith(QStringLiteral(".svg"), Qt::CaseInsensitive)) {
        return renderSvg(data, color, logicalSize);
    }
    return renderRaster(data, logicalSize);
}

QPixmap renderResource(const QString& iconName, const QColor& color, int logicalSize) {
    QFile file(QStringLiteral(":/icons/%1.svg").arg(iconName));
    if (!file.open(QIODevice::ReadOnly)) {
        return QPixmap();
    }
    return renderSvg(file.readAll(), color, logicalSize);
}

} // namespace

namespace UiIcon {

QPixmap pixmap(const QString& iconName, const QColor& color, int logicalSize) {
    return renderResource(iconName, color, qMax(1, logicalSize));
}

QPixmap pixmapFromFile(const QString& filePath, const QColor& color, int logicalSize) {
    return renderFile(filePath, color, qMax(1, logicalSize));
}

QIcon icon(const QString& iconName, const QColor& color, int logicalSize) {
    const QPixmap rendered = pixmap(iconName, color, logicalSize);
    if (rendered.isNull()) {
        return QIcon();
    }
    return QIcon(rendered);
}

QIcon iconFromFile(const QString& filePath, const QColor& color, int logicalSize) {
    const QPixmap rendered = pixmapFromFile(filePath, color, logicalSize);
    if (rendered.isNull()) {
        return QIcon();
    }
    return QIcon(rendered);
}

} // namespace UiIcon
