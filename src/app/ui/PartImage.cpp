// SPDX-License-Identifier: GPL-3.0-or-later
#include "ui/PartImage.h"

#include <QBuffer>
#include <QCoreApplication>
#include <QImageReader>
#include <QPainter>
#include <QSvgRenderer>

namespace tbh::app::partImage {

namespace {

class Tr
{
    Q_DECLARE_TR_FUNCTIONS(tbh::app::PartImage)
};

bool isSvg(const QByteArray &data)
{
    return data.left(4096).contains("<svg");
}

QImage readBitmap(const QByteArray &data)
{
    QBuffer buffer;
    buffer.setData(data);
    QImageReader reader(&buffer);
    reader.setAutoTransform(true); // photos taken sideways
    return reader.read();
}

QByteArray encoded(const QImage &image, const char *format, int quality)
{
    QByteArray bytes;
    QBuffer buffer(&bytes);
    buffer.open(QIODevice::WriteOnly);
    return image.save(&buffer, format, quality) ? bytes : QByteArray();
}

QSizeF svgSize(const QSvgRenderer &renderer)
{
    const QSizeF box = renderer.viewBoxF().size();
    return box.isEmpty() ? QSizeF(renderer.defaultSize()) : box;
}

} // namespace

QByteArray prepared(const QByteArray &data, QString *error)
{
    if (isSvg(data)) {
        if (size(data).isEmpty()) {
            *error = Tr::tr("The SVG file cannot be read.");
            return {};
        }
        if (data.size() > kMaxBytes) {
            *error = Tr::tr("The SVG file is larger than %1 KB. Simplify it, or save it as a PNG.").arg(kMaxBytes / 1024);
            return {};
        }
        return data;
    }
    const QImage image = readBitmap(data);
    if (image.isNull()) {
        *error = Tr::tr("The file is not a picture that can be read (PNG, JPEG or SVG).");
        return {};
    }
    // A picture that is small enough is kept as it is.
    const bool known = data.startsWith("\x89PNG") || data.startsWith("\xff\xd8");
    if (known && data.size() <= kMaxBytes && std::max(image.width(), image.height()) <= kMaxPixels)
        return data;
    return prepared(image, error);
}

QByteArray prepared(const QImage &source, QString *error)
{
    if (source.isNull()) {
        *error = Tr::tr("There is no picture on the clipboard.");
        return {};
    }
    QImage image = source;
    if (std::max(image.width(), image.height()) > kMaxPixels)
        image = image.scaled(kMaxPixels, kMaxPixels, Qt::KeepAspectRatio, Qt::SmoothTransformation);
    const QByteArray png = encoded(image, "PNG", -1);
    if (!png.isEmpty() && png.size() <= kMaxBytes)
        return png;
    // A photo: JPEG, on white where it was see-through.
    QImage flat(image.size(), QImage::Format_RGB32);
    flat.fill(Qt::white);
    {
        QPainter painter(&flat);
        painter.drawImage(0, 0, image);
    }
    for (int quality : {90, 75, 60}) {
        const QByteArray jpeg = encoded(flat, "JPG", quality);
        if (!jpeg.isEmpty() && jpeg.size() <= kMaxBytes)
            return jpeg;
    }
    *error = Tr::tr("The picture is too large to keep in the library.");
    return {};
}

QSizeF size(const QByteArray &data)
{
    if (data.isEmpty())
        return {};
    if (isSvg(data)) {
        const QSvgRenderer renderer(data);
        return renderer.isValid() ? svgSize(renderer) : QSizeF();
    }
    return readBitmap(data).size();
}

bool paint(QPainter &painter, const QRectF &area, const QByteArray &data)
{
    auto fitted = [&](const QSizeF &size) {
        QRectF target(QPointF(), size.scaled(area.size(), Qt::KeepAspectRatio));
        target.moveCenter(area.center());
        return target;
    };
    if (isSvg(data)) {
        QSvgRenderer renderer(data);
        if (!renderer.isValid() || svgSize(renderer).isEmpty())
            return false;
        renderer.render(&painter, fitted(svgSize(renderer)));
        return true;
    }
    const QImage image = readBitmap(data);
    if (image.isNull())
        return false;
    painter.save();
    painter.setRenderHint(QPainter::SmoothPixmapTransform);
    painter.drawImage(fitted(image.size()), image);
    painter.restore();
    return true;
}

} // namespace tbh::app::partImage
