// SPDX-License-Identifier: GPL-3.0-or-later
#include "ui/IdentStrip.h"

#include "calc/Idents.h"
#include "ui/WireColors.h"

#include <QApplication>
#include <QPainter>
#include <QPen>

#include <algorithm>
#include <cmath>

namespace tbh::app {

namespace {
// The cut list column asks for at most this many boxes' room per end; more show as "...".
constexpr int kColumnBoxes = 12;
// Never wrapped: the cell has one line.
constexpr int kMaxDigits = 1 << 20;
} // namespace

IdentEnds identEnds(const Library &library, const Wire &wire)
{
    IdentEnds ends;
    ends.digitsA = calc::wireIdents(wire, false);
    ends.digitsB = calc::wireIdents(wire, true);
    for (const calc::IdentMarker &m : calc::identMarkers(library, wire, ends.digitsA))
        ends.colorsA << m.color;
    for (const calc::IdentMarker &m : calc::identMarkers(library, wire, ends.digitsB))
        ends.colorsB << m.color;
    return ends;
}

std::vector<IdentLine> identLines(const IdentEnds &ends, int perLine)
{
    std::vector<IdentLine> lines;
    perLine = std::max(perLine, 1);
    const bool same = ends.digitsA == ends.digitsB;
    auto add = [&](const QString &label, const QString &digits, const QStringList &colors) {
        for (qsizetype at = 0; at < digits.size(); at += perLine)
            lines.push_back({at == 0 ? label : QString(), digits.mid(at, perLine), colors.mid(at, perLine)});
    };
    add(same ? QString() : QStringLiteral("A"), ends.digitsA, ends.colorsA);
    if (!same)
        add(QStringLiteral("B"), ends.digitsB, ends.colorsB);
    return lines;
}

qreal identBoxWidth(qreal height)
{
    return height * 0.8;
}

void paintIdentLine(QPainter &painter, const IdentLine &line, QPointF origin, qreal height, qreal labelWidth,
                    const QPen &pen)
{
    painter.save();
    if (labelWidth > 0) {
        painter.setPen(pen);
        painter.drawText(QRectF(origin, QSizeF(labelWidth, height)), int(Qt::AlignLeft | Qt::AlignVCenter), line.label);
        origin.rx() += labelWidth;
    }
    const qreal width = identBoxWidth(height);
    for (qsizetype i = 0; i < line.digits.size(); ++i) {
        const QRectF box(origin + QPointF(qreal(i) * width, 0), QSizeF(width, height));
        const QColor fill = wireColor(line.colors.value(i));
        painter.setPen(pen);
        painter.setBrush(fill.isValid() ? fill : QColor(Qt::white));
        painter.drawRect(box);
        painter.setPen(readableTextOn(fill.isValid() ? fill : QColor(Qt::white)));
        painter.drawText(box, int(Qt::AlignCenter | Qt::TextDontClip), QString(line.digits[i]));
    }
    painter.restore();
}

// ---- IdentStrip ----------------------------------------------------------------------

IdentStrip::IdentStrip(QWidget *parent)
    : QWidget(parent)
{
    QSizePolicy policy(QSizePolicy::Preferred, QSizePolicy::Fixed);
    policy.setHeightForWidth(true);
    setSizePolicy(policy);
}

void IdentStrip::setEnds(const IdentEnds &ends)
{
    m_ends = ends;
    updateGeometry();
    update();
}

qreal IdentStrip::boxHeight() const
{
    return fontMetrics().height() * 1.15;
}

qreal IdentStrip::labelWidth() const
{
    return m_ends.digitsA == m_ends.digitsB ? 0 : fontMetrics().height();
}

std::vector<IdentLine> IdentStrip::linesFor(int width) const
{
    return identLines(m_ends, int((width - 1 - labelWidth()) / identBoxWidth(boxHeight())));
}

int IdentStrip::heightForWidth(int width) const
{
    // 1.2 of a box per line leaves a gap; +1 for the outline.
    return int(std::ceil(qreal(linesFor(width).size()) * boxHeight() * 1.2)) + 1;
}

QSize IdentStrip::sizeHint() const
{
    const int width = int(std::ceil(labelWidth() + 10 * identBoxWidth(boxHeight()))) + 1;
    return {width, heightForWidth(width)};
}

void IdentStrip::paintEvent(QPaintEvent *)
{
    QPainter painter(this);
    qreal y = 0.5;
    for (const IdentLine &line : linesFor(width())) {
        paintIdentLine(painter, line, {0.5, y}, boxHeight(), labelWidth(), QPen(palette().color(QPalette::WindowText), 1));
        y += boxHeight() * 1.2;
    }
}

// ---- IdentDelegate -------------------------------------------------------------------

namespace {

IdentEnds endsOf(const QModelIndex &index)
{
    return {index.data(kIdentDigitsARole).toString(), index.data(kIdentDigitsBRole).toString(),
            index.data(kIdentColorsARole).toStringList(), index.data(kIdentColorsBRole).toStringList()};
}

} // namespace

void IdentDelegate::paint(QPainter *painter, const QStyleOptionViewItem &option, const QModelIndex &index) const
{
    const IdentEnds ends = endsOf(index);
    if (!m_shown || ends.isEmpty()) {
        QStyledItemDelegate::paint(painter, option, index);
        return;
    }
    QStyleOptionViewItem opt(option);
    initStyleOption(&opt, index);
    opt.text.clear();
    const QWidget *widget = opt.widget;
    QStyle *style = widget ? widget->style() : QApplication::style();
    style->drawControl(QStyle::CE_ItemViewItem, &opt, painter, widget);

    painter->save();
    painter->setClipRect(opt.rect);
    painter->setFont(opt.font);
    const bool selected = opt.state & QStyle::State_Selected;
    const QColor ink = opt.palette.color(selected ? QPalette::HighlightedText : QPalette::Text);
    const qreal height = opt.fontMetrics.height();
    const qreal box = identBoxWidth(height);
    const qreal gap = 0.3 * height;
    const qreal more = opt.fontMetrics.horizontalAdvance(QChar(0x2026)); // "..."
    qreal x = opt.rect.left() + gap;
    const qreal y = opt.rect.center().y() + 0.5 - height / 2;
    const std::vector<IdentLine> lines = identLines(ends, kMaxDigits);
    for (size_t i = 0; i < lines.size(); ++i) {
        IdentLine line = lines[i];
        const qreal label = line.label.isEmpty() ? 0 : height * 0.9;
        // Each end left to draw gets an equal share of the room.
        const qreal room = (opt.rect.right() - x) / qreal(lines.size() - i) - label - gap;
        bool cut = false;
        if (qreal(line.digits.size()) * box > room) {
            line.digits.truncate(std::max<qsizetype>(0, qsizetype((room - more) / box)));
            cut = true;
        }
        paintIdentLine(*painter, line, {x, y}, height, label, QPen(ink, 1));
        x += label + qreal(line.digits.size()) * box + gap / 2;
        if (cut) {
            painter->setPen(ink);
            painter->drawText(QRectF(x, y, more, height), Qt::AlignCenter, QString(QChar(0x2026)));
            x += more;
        }
        x += gap;
    }
    painter->restore();
}

QSize IdentDelegate::sizeHint(const QStyleOptionViewItem &option, const QModelIndex &index) const
{
    QSize size = QStyledItemDelegate::sizeHint(option, index);
    const IdentEnds ends = endsOf(index);
    if (!m_shown || ends.isEmpty())
        return size;
    const qreal height = option.fontMetrics.height();
    qreal width = 0;
    for (const IdentLine &line : identLines(ends, kMaxDigits)) {
        const bool cut = line.digits.size() > kColumnBoxes;
        width += (line.label.isEmpty() ? 0 : 0.9 * height) + 1.5 * 0.3 * height
                 + qreal(std::min<qsizetype>(line.digits.size(), kColumnBoxes)) * identBoxWidth(height)
                 + (cut ? option.fontMetrics.horizontalAdvance(QChar(0x2026)) : 0);
    }
    size.setWidth(int(std::ceil(width + 0.6 * height)) + 2);
    size.setHeight(std::max(size.height(), int(height) + 4));
    return size;
}

} // namespace tbh::app
