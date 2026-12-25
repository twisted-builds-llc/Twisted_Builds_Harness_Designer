// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

// Ident markers (#29) as they look on the wire: a row of colored boxes, each with its digit,
// so it also reads on a black and white print. Shared by the wire panel, the BOM's cut list
// and the printed sheets.

#include "model/Harness.h"

#include <QStringList>
#include <QStyledItemDelegate>
#include <QWidget>

#include <vector>

class QPainter;
class QPen;

namespace tbh::app {

// The markers of a wire: digits and their color codes, nearest the connector first.
struct IdentEnds
{
    QString digitsA, digitsB;
    QStringList colorsA, colorsB;

    bool isEmpty() const { return digitsA.isEmpty() && digitsB.isEmpty(); }
};

IdentEnds identEnds(const Library &library, const Wire &wire);

// One line of boxes. `label`: "A" or "B" in front, where the ends differ.
struct IdentLine
{
    QString label;
    QString digits;
    QStringList colors;
};
// The lines for `ends`, at most `perLine` boxes each: one group where both ends match, else
// one for each end that has markers.
std::vector<IdentLine> identLines(const IdentEnds &ends, int perLine);

// The width of one box, for boxes `height` tall.
qreal identBoxWidth(qreal height);
// Draws `line` from `origin` (its top left) with boxes `height` tall, in the painter's font.
// `labelWidth`: room kept for the label in front (0: none drawn).
void paintIdentLine(QPainter &painter, const IdentLine &line, QPointF origin, qreal height, qreal labelWidth,
                    const QPen &pen);

// The boxes on their own, wrapping to the widget's width.
class IdentStrip : public QWidget
{
    Q_OBJECT

public:
    explicit IdentStrip(QWidget *parent = nullptr);
    void setEnds(const IdentEnds &ends);

    QSize sizeHint() const override;
    bool hasHeightForWidth() const override { return true; }
    int heightForWidth(int width) const override;

protected:
    void paintEvent(QPaintEvent *event) override;

private:
    std::vector<IdentLine> linesFor(int width) const;
    qreal boxHeight() const;
    qreal labelWidth() const;

    IdentEnds m_ends;
};

// Item data roles IdentDelegate reads: digits (QString) and color codes (QStringList).
inline constexpr int kIdentDigitsARole = Qt::UserRole + 20;
inline constexpr int kIdentColorsARole = Qt::UserRole + 21;
inline constexpr int kIdentDigitsBRole = Qt::UserRole + 22;
inline constexpr int kIdentColorsBRole = Qt::UserRole + 23;

// The cut list's Idents column: the boxes on one line, cut short with "..." where they do not
// fit (the cell's tool tip has them all). Text only while the boxes are off.
class IdentDelegate : public QStyledItemDelegate
{
    Q_OBJECT

public:
    using QStyledItemDelegate::QStyledItemDelegate;
    void setBoxesShown(bool shown) { m_shown = shown; }

    void paint(QPainter *painter, const QStyleOptionViewItem &option, const QModelIndex &index) const override;
    QSize sizeHint(const QStyleOptionViewItem &option, const QModelIndex &index) const override;

private:
    bool m_shown = true;
};

} // namespace tbh::app
