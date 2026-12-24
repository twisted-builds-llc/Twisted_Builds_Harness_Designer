// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

// Pictures of connector housings (#28, ConnectorPart::viewImage): the bytes of a PNG, JPEG or
// SVG file, kept in the parts library and in the harness files that use the housing.

#include <QByteArray>
#include <QImage>
#include <QRectF>
#include <QSizeF>

class QPainter;

namespace tbh::app::partImage {

// Largest picture kept, in bytes. Every harness file using the housing carries it.
constexpr qsizetype kMaxBytes = 512 * 1024;
// Bitmaps are scaled down to this on the longer side: 300 dots per inch at 4 inches.
constexpr int kMaxPixels = 1200;

// `data` (the bytes of an image file) as it is stored: SVG as it is, a bitmap as PNG or JPEG
// no larger than kMaxPixels. Empty with `*error` set if it is no picture or stays too large.
QByteArray prepared(const QByteArray &data, QString *error);
// The same for a picture on the clipboard.
QByteArray prepared(const QImage &image, QString *error);

// The picture's size, for its shape only (pixels or SVG units); empty if it cannot be read.
QSizeF size(const QByteArray &data);
// Draws it as large as fits in the middle of `area`, keeping its shape. False if it cannot be read.
bool paint(QPainter &painter, const QRectF &area, const QByteArray &data);

} // namespace tbh::app::partImage
