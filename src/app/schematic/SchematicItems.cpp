// SPDX-License-Identifier: GPL-3.0-or-later
#include "schematic/SchematicItems.h"

#include "model/Queries.h"
#include "schematic/SchematicScene.h"
#include "schematic/WireRouting.h"
#include "ui/CanvasView.h"
#include "ui/Twist.h"
#include "ui/WireColors.h"
#include "ui/theme/Theme.h"

#include <QApplication>
#include <QFontMetricsF>
#include <QCoreApplication>
#include <QPainter>
#include <QPainterPathStroker>
#include <QStyleOptionGraphicsItem>

#include <algorithm>
#include <cmath>
#include <iterator>

namespace tbh::app {

namespace {
// Translation context for this file (picked up by lupdate).
class Tr
{
    Q_DECLARE_TR_FUNCTIONS(tbh::app::SchematicItems)
};
} // namespace


namespace {

// Draws `text` in `rect`. On screen (`printing` false) it is cut short with an ellipsis when
// too long, as always. Printed (item 5c, #12): a text that fits is drawn exactly as on screen;
// one too long is drawn in a smaller font, down to two thirds of the size, and only cut short
// below that, so nothing on a printed schematic ends in "..." (D11-5c-2 a, 5c-3 a).
void drawFittedText(QPainter *painter, const QRectF &rect, Qt::Alignment align, const QString &text, bool printing)
{
    const QString elided = painter->fontMetrics().elidedText(text, Qt::ElideRight, int(rect.width()));
    if (!printing || elided == text) {
        painter->drawText(rect, int(align), elided);
        return;
    }
    const QFont original = painter->font();
    QFont font = original;
    const bool pixels = original.pixelSize() > 0;
    const qreal size = pixels ? original.pixelSize() : original.pointSizeF();
    const qreal smallest = size * 2 / 3;
    for (qreal s = size - 0.5; s >= smallest - 1e-6; s -= 0.5) {
        if (pixels)
            font.setPixelSize(int(std::floor(s))); // whole pixels: some steps repeat a size
        else
            font.setPointSizeF(s);
        if (QFontMetricsF(font, painter->device()).horizontalAdvance(text) <= rect.width())
            break;
    }
    painter->setFont(font);
    painter->drawText(rect, int(align), painter->fontMetrics().elidedText(text, Qt::ElideRight, int(rect.width())));
    painter->setFont(original);
}

// Height of a schematic symbol hanging below a splice or free end (see paintSymbol).
constexpr qreal kSymbolHeight = 24;

// Hit area of the symbol hanging from `top`, so clicking it grabs the item.
QRectF symbolRect(qreal top)
{
    return QRectF(-11, top, 22, kSymbolHeight);
}

// A ground, chassis ground or power symbol hanging below the item from `top`: a short stem,
// then the symbol. Ground: three bars getting shorter. Chassis ground: a bar with three
// slanted ticks. Power: a circled plus, like a battery's positive post.
void paintSymbol(QPainter *painter, SchematicSymbol symbol, qreal top, const QColor &color)
{
    if (symbol == SchematicSymbol::None)
        return;
    painter->save();
    painter->setRenderHint(QPainter::Antialiasing);
    painter->setBrush(Qt::NoBrush);
    painter->setPen(QPen(color, 2, Qt::SolidLine, Qt::FlatCap));
    const qreal stemEnd = top + 9;
    painter->drawLine(QPointF(0, top), QPointF(0, stemEnd));
    switch (symbol) {
    case SchematicSymbol::Ground:
        for (int i = 0; i < 3; ++i) {
            const qreal half = 10 - 3.5 * i;
            const qreal y = stemEnd + 4 * i;
            painter->drawLine(QPointF(-half, y), QPointF(half, y));
        }
        break;
    case SchematicSymbol::ChassisGround:
        painter->drawLine(QPointF(-10, stemEnd), QPointF(10, stemEnd));
        for (qreal x : {-8.0, 0.0, 8.0})
            painter->drawLine(QPointF(x, stemEnd), QPointF(x - 5, stemEnd + 7));
        break;
    case SchematicSymbol::Power: {
        const QPointF center(0, stemEnd + 6.5);
        painter->setPen(QPen(color, 1.8));
        painter->drawEllipse(center, 6.5, 6.5);
        painter->drawLine(center - QPointF(3.5, 0), center + QPointF(3.5, 0));
        painter->drawLine(center - QPointF(0, 3.5), center + QPointF(0, 3.5));
        break;
    }
    case SchematicSymbol::None:
        break;
    }
    painter->restore();
}

QPalette paletteOf(const QGraphicsItem *item)
{
    return item->scene() ? item->scene()->palette() : QApplication::palette();
}

QColor mix(const QColor &a, const QColor &b, qreal t)
{
    return QColor::fromRgbF(a.redF() * (1 - t) + b.redF() * t, a.greenF() * (1 - t) + b.greenF() * t,
                            a.blueF() * (1 - t) + b.blueF() * t);
}

void drawSelectionOutline(QPainter *painter, const QRectF &rect, const QPalette &palette)
{
    painter->setPen(QPen(palette.color(QPalette::Highlight), 2));
    painter->setBrush(Qt::NoBrush);
    painter->drawRoundedRect(rect.adjusted(-2, -2, 2, 2), 5, 5);
}

} // namespace

// ---- PlacedItem -------------------------------------------------------------

PlacedItem::PlacedItem(QString key)
    : m_key(std::move(key))
{
    setFlags(ItemIsMovable | ItemIsSelectable | ItemSendsGeometryChanges);
}

QVariant PlacedItem::itemChange(GraphicsItemChange change, const QVariant &value)
{
    auto *schematic = qobject_cast<SchematicScene *>(scene());
    if (change == ItemPositionChange && schematic && schematic->snapToGrid())
        return SchematicScene::snapped(value.toPointF());
    if (change == ItemPositionHasChanged && schematic)
        schematic->itemMoved(this);
    return QGraphicsItem::itemChange(change, value);
}

// ---- ConnectorItem ------------------------------------------------------------

ConnectorItem::ConnectorItem(const Connector &connector)
    : PlacedItem(connector.id)
    , m_connector(connector)
{
    setFlag(ItemUsesExtendedStyleOption);
    setZValue(1);
    rebuildSlots();
}

void ConnectorItem::rebuildSlots()
{
    m_slots.clear();
    m_slotOfRow.assign(size_t(rowCount()), -1);
    for (int position = 0; position < rowCount(); ++position) {
        const int row = visualIndex(position);
        if (m_shownPins && !m_shownPins->contains(m_connector.pins[size_t(row)].id))
            continue;
        m_slotOfRow[size_t(row)] = int(m_slots.size());
        m_slots.push_back(row);
    }
    m_firstRow = std::clamp(m_firstRow, 0, std::max(0, shownRowCount() - visibleRowCount()));
}

int ConnectorItem::slotOfRow(int row) const
{
    return row >= 0 && row < int(m_slotOfRow.size()) ? m_slotOfRow[size_t(row)] : -1;
}

int ConnectorItem::shownRowAfter(int row, int steps) const
{
    const int slot = slotOfRow(row);
    if (slot < 0 || slot + steps < 0 || slot + steps >= shownRowCount())
        return -1;
    return m_slots[size_t(slot + steps)];
}

void ConnectorItem::setConnector(const Connector &connector)
{
    // Pins added or removed, reversed or filtered differently change the box height.
    prepareGeometryChange();
    m_connector = connector;
    rebuildSlots();
    update();
}

void ConnectorItem::setDisplay(bool collapsed, int maxVisibleRows)
{
    if (collapsed == m_collapsed && maxVisibleRows == m_maxVisibleRows)
        return;
    prepareGeometryChange();
    m_collapsed = collapsed;
    m_maxVisibleRows = std::max(0, maxVisibleRows);
    m_firstRow = std::clamp(m_firstRow, 0, std::max(0, shownRowCount() - visibleRowCount()));
    update();
}

void ConnectorItem::setShownPins(const std::optional<QStringList> &pinIds)
{
    std::optional<QSet<QString>> shown;
    if (pinIds)
        shown = QSet<QString>(pinIds->begin(), pinIds->end());
    if (shown == m_shownPins)
        return;
    prepareGeometryChange();
    m_shownPins = std::move(shown);
    rebuildSlots();
    update();
}

bool ConnectorItem::isScrollMode() const
{
    return !m_collapsed && m_maxVisibleRows > 0 && shownRowCount() > m_maxVisibleRows;
}

int ConnectorItem::visibleRowCount() const
{
    if (m_collapsed)
        return 0;
    return isScrollMode() ? m_maxVisibleRows : shownRowCount();
}

bool ConnectorItem::scrollRows(int rows)
{
    if (!isScrollMode())
        return false;
    const int first = std::clamp(m_firstRow + rows, 0, shownRowCount() - visibleRowCount());
    if (first == m_firstRow)
        return false;
    m_firstRow = first;
    update();
    return true;
}

void ConnectorItem::ensureRowVisible(int row)
{
    const int slot = slotOfRow(row);
    if (!isScrollMode() || slot < 0)
        return;
    if (slot < m_firstRow)
        scrollRows(slot - m_firstRow);
    else if (slot >= m_firstRow + visibleRowCount())
        scrollRows(slot - (m_firstRow + visibleRowCount() - 1));
}

int ConnectorItem::rowOfPin(const QString &pinId) const
{
    for (int i = 0; i < rowCount(); ++i) {
        if (m_connector.pins[size_t(i)].id == pinId)
            return i;
    }
    return -1;
}

int ConnectorItem::visualIndex(int row) const
{
    return m_connector.schematicReverseRows ? rowCount() - 1 - row : row;
}

bool ConnectorItem::hasLeads(bool right) const
{
    return m_connector.schematicPinSide == PinSide::Both
           || m_connector.schematicPinSide == (right ? PinSide::Right : PinSide::Left);
}

QRectF ConnectorItem::rowRect(int row) const
{
    const int slot = slotOfRow(row);
    const int first = isScrollMode() ? m_firstRow : 0;
    if (slot < first || slot >= first + visibleRowCount())
        return {};
    return QRectF(0, kHeaderHeight + (slot - first) * kRowHeight, kWidth, kRowHeight);
}

QRectF ConnectorItem::labelCellRect(int row) const
{
    const QRectF r = rowRect(row);
    return r.isNull() ? r : QRectF(r.left(), r.top(), kLabelColumn, r.height());
}

QRectF ConnectorItem::circuitCellRect(int row) const
{
    const QRectF r = rowRect(row);
    return r.isNull() ? r : QRectF(r.left() + kLabelColumn, r.top(), r.width() - kLabelColumn, r.height());
}

void drawWarningMark(QPainter *painter, const QRectF &rect, const QPalette &palette)
{
    painter->save();
    painter->setRenderHint(QPainter::Antialiasing);
    painter->setPen(Qt::NoPen);
    painter->setBrush(warningColor(palette));
    painter->drawEllipse(rect);
    // The "!" drawn as a bar and a dot so it reads at any zoom and font.
    const qreal w = rect.width();
    painter->setBrush(Qt::white);
    painter->drawRoundedRect(QRectF(rect.center().x() - w * 0.07, rect.top() + w * 0.18, w * 0.14, w * 0.42),
                             w * 0.05, w * 0.05);
    painter->drawEllipse(QPointF(rect.center().x(), rect.top() + w * 0.76), w * 0.08, w * 0.08);
    painter->restore();
}

void ConnectorItem::setPartWarnings(const QHash<QString, QString> &messagesByPin)
{
    if (messagesByPin == m_partWarnings)
        return;
    m_partWarnings = messagesByPin;
    update();
}

QString ConnectorItem::partWarning(int row) const
{
    if (row < 0 || row >= rowCount())
        return {};
    return m_partWarnings.value(m_connector.pins[size_t(row)].id);
}

QRectF ConnectorItem::partWarningRect(int row) const
{
    const QRectF r = rowRect(row);
    if (r.isNull())
        return {};
    // Left of the scroll indicator (kWidth - 6).
    return QRectF(kWidth - 24, r.top() + 3, kRowHeight - 6, kRowHeight - 6);
}

QRectF ConnectorItem::headerWarningRect() const
{
    // Between the title and the [ - ] N [ + ] buttons.
    return QRectF(kWidth - 120, 14, 18, 18);
}

QRectF ConnectorItem::collapseRect() const { return QRectF(4, 6, 18, 18); }
QRectF ConnectorItem::titleRect() const { return QRectF(24, 4, kWidth - 24 - 100, 22); }
QRectF ConnectorItem::minusRect() const { return QRectF(kWidth - 94, 12, 22, 22); }
QRectF ConnectorItem::countRect() const { return QRectF(kWidth - 70, 12, 40, 22); }
QRectF ConnectorItem::plusRect() const { return QRectF(kWidth - 28, 12, 22, 22); }

ConnectorItem::Hit ConnectorItem::hitTest(const QPointF &p) const
{
    if (p.y() < kHeaderHeight) {
        if (collapseRect().contains(p))
            return {Part::Collapse};
        if (minusRect().contains(p))
            return {Part::Minus};
        if (countRect().contains(p))
            return {Part::Count};
        if (plusRect().contains(p))
            return {Part::Plus};
        return {Part::Title};
    }
    const int first = isScrollMode() ? m_firstRow : 0;
    const int slot = first + int((p.y() - kHeaderHeight) / kRowHeight);
    if (slot < 0 || slot >= shownRowCount())
        return {};
    const int row = m_slots[size_t(slot)];
    if (rowRect(row).isNull() || p.x() < -kStubLength || p.x() > kWidth + kStubLength)
        return {};
    if (p.x() < 0 || p.x() > kWidth)
        return hasLeads(p.x() > kWidth) ? Hit{Part::PinStub, row} : Hit{};
    return {p.x() < kLabelColumn ? Part::PinLabel : Part::PinCircuit, row};
}

Anchor ConnectorItem::pinAnchor(int row, const QPointF &towards, WireLead lead) const
{
    bool right = m_connector.schematicPinSide == PinSide::Right;
    if (m_connector.schematicPinSide == PinSide::Both)
        right = lead == WireLead::Auto ? mapFromScene(towards).x() > kWidth / 2 : lead == WireLead::Right;
    qreal y;
    qreal x = right ? kWidth : 0;
    const QRectF r = rowRect(row);
    if (!r.isNull()) {
        y = r.center().y();
        x += right ? kStubLength : -kStubLength; // tip of the pin lead
    } else if (m_collapsed || visibleRowCount() == 0 || !isRowShown(row)) {
        // Collapsed, or a pin not listed on this sheet (no sheet shows it): the header.
        y = kHeaderHeight / 2;
    } else {
        // Scrolled out of view: attach at the top or bottom edge of the row area.
        y = slotOfRow(row) < m_firstRow ? kHeaderHeight + 2 : boundingRect().bottom() - 2;
    }
    return {mapToScene(QPointF(x, y)), right ? 1 : -1};
}

void ConnectorItem::setHoverRow(int row)
{
    if (row == m_hoverRow)
        return;
    m_hoverRow = row;
    update();
}

void ConnectorItem::setRelatedPins(bool active, const QSet<QString> &pinIds)
{
    if (active == m_relatedActive && pinIds == m_relatedPins)
        return;
    m_relatedActive = active;
    m_relatedPins = pinIds;
    update();
}

void ConnectorItem::setSearchText(const QString &text)
{
    if (text == m_search)
        return;
    m_search = text;
    update();
}

QColor ConnectorItem::contactTint(int row) const
{
    const PinSpan contact = cavityAt(m_connector.pins, size_t(row));
    if (contact.count < 2)
        return {};
    // In turn, so contacts next to each other tell apart.
    static const QColor tints[] = {QColor(0x2a, 0x9d, 0x8f), QColor(0xe0, 0x8e, 0x2b), QColor(0x7b, 0x6c, 0xd9),
                                   QColor(0xc9, 0x5d, 0x8a)};
    int before = 0; // contacts with lines above this one
    for (size_t i = 0; i < contact.first; ++i)
        before += !m_connector.pins[i].line.isEmpty() && !m_connector.pins[i].sameContact ? 1 : 0;
    return tints[size_t(before) % std::size(tints)];
}

bool ConnectorItem::rowMatches(int row) const
{
    if (m_search.isEmpty())
        return false;
    const Pin &pin = m_connector.pins[size_t(row)];
    return pinName(pin).contains(m_search, Qt::CaseInsensitive)
           || pin.circuitText.contains(m_search, Qt::CaseInsensitive);
}

bool ConnectorItem::nameMatches() const
{
    return !m_search.isEmpty() && m_connector.label.contains(m_search, Qt::CaseInsensitive);
}

std::vector<int> ConnectorItem::matchingRows() const
{
    std::vector<int> rows;
    for (int i = 0; i < rowCount(); ++i) {
        if (rowMatches(i))
            rows.push_back(i);
    }
    return rows;
}

QRectF ConnectorItem::bodyRect() const
{
    return QRectF(0, 0, kWidth, kHeaderHeight + visibleRowCount() * kRowHeight);
}

QRectF ConnectorItem::boundingRect() const
{
    return bodyRect().adjusted(-kStubLength - 3, -3, kStubLength + 3, 3);
}

QPainterPath ConnectorItem::shape() const
{
    // The body plus the strips of pin leads on both sides (not the header corners).
    QPainterPath path;
    path.addRect(bodyRect().adjusted(-3, -3, 3, 3));
    const qreal rows = visibleRowCount() * kRowHeight;
    if (rows > 0) {
        if (hasLeads(false))
            path.addRect(QRectF(-kStubLength, kHeaderHeight, kStubLength, rows));
        if (hasLeads(true))
            path.addRect(QRectF(kWidth, kHeaderHeight, kStubLength, rows));
    }
    return path;
}

void ConnectorItem::paint(QPainter *painter, const QStyleOptionGraphicsItem *option, QWidget *)
{
    const QPalette pal = paletteOf(this);
    const QColor text = pal.color(QPalette::Text);
    const QColor base = pal.color(QPalette::Base);
    const QColor border = mix(base, text, 0.45);
    const QColor header = mix(pal.color(QPalette::Button), pal.color(QPalette::Highlight), 0.12);
    const QColor match = mix(base, QColor(255, 200, 0), 0.45); // found by a search
    const QRectF body = bodyRect();
    const qreal lod = option->levelOfDetailFromTransform(painter->worldTransform());
    // Printing (no edit controls): texts are fitted, never cut short (drawFittedText()).
    auto *schematicScene = qobject_cast<SchematicScene *>(scene());
    const bool printing = schematicScene && !schematicScene->editControlsShown();

    // A factory connector (already there, not built) has a dashed outline.
    painter->setPen(m_connector.factory ? QPen(text, 1.5, Qt::DashLine) : QPen(border, 1));
    painter->setBrush(base);
    painter->drawRoundedRect(body, 4, 4);

    // Header.
    QPainterPath headerPath;
    headerPath.addRoundedRect(QRectF(0, 0, kWidth, kHeaderHeight), 4, 4);
    painter->fillPath(headerPath, nameMatches() ? match : header);
    painter->setPen(QPen(border, 1));
    painter->drawLine(QPointF(0, kHeaderHeight), QPointF(kWidth, kHeaderHeight));

    if (lod >= 0.25) {
        QFont font = painter->font();
        font.setPixelSize(13);
        font.setBold(true);
        painter->setFont(font);
        painter->setPen(text);
        const QString title = m_connector.label.isEmpty() ? QStringLiteral("?") : m_connector.label;
        const qreal markRoom = hasPartWarnings() ? 22 : 0; // keep text off the header mark
        // Printed, the -/count/+ controls are not drawn: the title and part number may use
        // the whole header (D11-5c-1 a).
        const qreal controlsRoom = printing ? 6 : 100;
        const QRectF titleArea = QRectF(24, 4, kWidth - 24 - controlsRoom, 22).adjusted(0, 0, -markRoom, 0);
        drawFittedText(painter, titleArea, Qt::AlignLeft | Qt::AlignVCenter, title, printing);
        font.setBold(false);
        font.setPixelSize(10);
        painter->setFont(font);
        painter->setPen(mix(text, base, 0.35));
        QString subtitle = m_connector.partNumber;
        if (m_connector.factory)
            subtitle = subtitle.isEmpty() ? Tr::tr("Factory") : Tr::tr("Factory - %1").arg(subtitle);
        if (isFiltered()) {
            // Only some pins on this sheet (Schematic Pins > Pins on This Sheet).
            QSet<int> cavitiesShown;
            for (const int row : m_slots)
                cavitiesShown.insert(cavityIndex(m_connector.pins, size_t(row)));
            const QString shown = Tr::tr("%1 of %2 pins").arg(cavitiesShown.size()).arg(cavityCount());
            subtitle = subtitle.isEmpty() ? shown : subtitle + QStringLiteral("  ·  ") + shown;
        }
        drawFittedText(painter, QRectF(24, 26, kWidth - 24 - controlsRoom - markRoom, 16), Qt::AlignLeft | Qt::AlignVCenter,
                       subtitle, printing);

        // The on-screen controls (not printed).
        auto *schematic = qobject_cast<SchematicScene *>(scene());
        if (!schematic || schematic->editControlsShown()) {
            // Collapse arrow.
            painter->setPen(Qt::NoPen);
            painter->setBrush(text);
            const QRectF c = collapseRect().adjusted(5, 5, -5, -5);
            QPolygonF arrow;
            if (m_collapsed)
                arrow << c.topLeft() << QPointF(c.right(), c.center().y()) << c.bottomLeft();
            else
                arrow << c.topLeft() << c.topRight() << QPointF(c.center().x(), c.bottom());
            painter->drawPolygon(arrow);

            // [ - ]  N  [ + ]
            font.setPixelSize(12);
            painter->setFont(font);
            for (const QRectF &r : {minusRect(), plusRect()}) {
                painter->setPen(QPen(border, 1));
                painter->setBrush(pal.color(QPalette::Button));
                painter->drawRoundedRect(r, 3, 3);
            }
            painter->setPen(text);
            painter->drawText(minusRect(), Qt::AlignCenter, QStringLiteral("−"));
            painter->drawText(plusRect(), Qt::AlignCenter, QStringLiteral("+"));
            painter->setPen(QPen(border, 1));
            painter->setBrush(base);
            painter->drawRect(countRect());
            painter->setPen(text);
            painter->drawText(countRect(), Qt::AlignCenter, QString::number(cavityCount()));
        }
    }
    if (hasPartWarnings())
        drawWarningMark(painter, headerWarningRect(), pal); // at every zoom: easy to spot

    // Rows: only those inside the exposed rect.
    const int visible = visibleRowCount();
    if (visible > 0) {
        const int first = isScrollMode() ? m_firstRow : 0;
        const QRectF exposed = option->exposedRect;
        const int from = std::max(0, int((exposed.top() - kHeaderHeight) / kRowHeight));
        const int to = std::min(visible - 1, int((exposed.bottom() - kHeaderHeight) / kRowHeight));
        const QColor alternate = pal.color(QPalette::AlternateBase);
        const QColor hover = mix(base, pal.color(QPalette::Highlight), 0.3);

        if (lod < 0.2) {
            // Far zoom: rows are too small to read; draw a summary.
            painter->fillRect(QRectF(1, kHeaderHeight + 1, kWidth - 2, visible * kRowHeight - 2),
                              alternate);
        } else {
            QFont font = painter->font();
            font.setBold(false);
            font.setPixelSize(11);
            painter->setFont(font);
            const QFontMetrics metrics = painter->fontMetrics();
            const bool drawText = lod >= 0.35;
            for (int v = from; v <= to; ++v) {
                const int row = m_slots[size_t(first + v)];
                const QRectF r(0, kHeaderHeight + v * kRowHeight, kWidth, kRowHeight);
                QColor fill = ((first + v) % 2) ? alternate : base;
                if (const QColor tint = contactTint(row); tint.isValid()) // #34: one color per contact
                    fill = mix(base, tint, 0.28);
                if (rowMatches(row))
                    fill = match;
                if (row == m_hoverRow)
                    fill = hover;
                painter->fillRect(r.adjusted(1, 0, -1, 0), fill);
                // Pin leads: drag handles for drawing a wire.
                const qreal cy = r.center().y();
                painter->setPen(QPen(row == m_hoverRow ? pal.color(QPalette::Highlight) : border, 2,
                                     Qt::SolidLine, Qt::FlatCap));
                if (hasLeads(false))
                    painter->drawLine(QPointF(-kStubLength, cy), QPointF(-1, cy));
                if (hasLeads(true))
                    painter->drawLine(QPointF(kWidth + 1, cy), QPointF(kWidth + kStubLength, cy));
                if (!drawText)
                    continue;
                const Pin &pin = m_connector.pins[size_t(row)];
                const bool related = m_relatedActive && m_relatedPins.contains(pin.id);
                if (related) {
                    painter->fillRect(r.adjusted(1, 0, -1, 0), mix(fill, pal.color(QPalette::Highlight), 0.25));
                    painter->fillRect(QRectF(1, r.top(), 4, r.height()), pal.color(QPalette::Highlight));
                }
                const QColor rowText = (m_relatedActive && !related) ? mix(text, base, 0.6) : text;
                painter->setPen(rowText);
                drawFittedText(painter, QRectF(6, r.top(), kLabelColumn - 10, kRowHeight), Qt::AlignLeft | Qt::AlignVCenter,
                               pinName(pin), printing);
                const QString circuit = pin.isCavityPlug && pin.circuitText.isEmpty()
                                            ? QApplication::translate("tbh::app::ConnectorItem", "(plug)")
                                        : pin.contact == PinContact::Shell && pin.line.isEmpty() && pin.circuitText.isEmpty()
                                            ? QApplication::translate("tbh::app::ConnectorItem", "(shell)")
                                            : pin.circuitText;
                const bool warned = m_partWarnings.contains(pin.id);
                const qreal circuitWidth = kWidth - kLabelColumn - 12 - (warned ? 22 : 0);
                painter->setPen(pin.isCavityPlug ? mix(rowText, base, 0.5) : rowText);
                drawFittedText(painter, QRectF(kLabelColumn + 6, r.top(), circuitWidth, kRowHeight),
                               Qt::AlignLeft | Qt::AlignVCenter, circuit, printing);
                if (warned)
                    drawWarningMark(painter, partWarningRect(row), pal);
            }
            // #34: the lines of a contact, joined by a bar at their left edge.
            for (int v = from; v <= to; ++v) {
                if (const QColor tint = contactTint(m_slots[size_t(first + v)]); tint.isValid())
                    painter->fillRect(QRectF(1, kHeaderHeight + v * kRowHeight, 3, kRowHeight), tint);
            }
            // Where pins not on this sheet are left out between two rows: a dashed break.
            if (isFiltered()) {
                painter->setPen(QPen(mix(base, text, 0.55), 1, Qt::DashLine));
                for (int v = std::max(from, 1); v <= to; ++v) {
                    const int above = visualIndex(m_slots[size_t(first + v - 1)]);
                    const int below = visualIndex(m_slots[size_t(first + v)]);
                    if (below - above != 1) {
                        const qreal y = kHeaderHeight + v * kRowHeight;
                        painter->drawLine(QPointF(1, y), QPointF(kWidth - 1, y));
                    }
                }
            }
            painter->setPen(QPen(mix(base, text, 0.2), 1));
            painter->drawLine(QPointF(kLabelColumn, kHeaderHeight), QPointF(kLabelColumn, body.bottom()));
        }

        if (isScrollMode()) {
            // Scroll indicator on the right edge.
            const qreal trackTop = kHeaderHeight + 2;
            const qreal trackHeight = visible * kRowHeight - 4;
            const qreal thumbHeight = std::max<qreal>(12, trackHeight * visible / shownRowCount());
            const qreal thumbTop =
                trackTop + (trackHeight - thumbHeight) * first / std::max(1, shownRowCount() - visible);
            painter->setPen(Qt::NoPen);
            painter->setBrush(mix(base, text, 0.35));
            painter->drawRoundedRect(QRectF(kWidth - 6, thumbTop, 4, thumbHeight), 2, 2);
        }
    }

    if (isSelected())
        drawSelectionOutline(painter, body, pal);
}

// ---- SpliceItem ---------------------------------------------------------------

SpliceItem::SpliceItem(const Splice &splice)
    : PlacedItem(splice.id)
    , m_splice(splice)
{
    setZValue(2);
}

void SpliceItem::setSplice(const Splice &splice)
{
    m_splice = splice;
    update();
}

void SpliceItem::setHighlighted(bool on)
{
    if (on == m_highlighted)
        return;
    m_highlighted = on;
    update();
}

void SpliceItem::setPartWarning(const QString &message)
{
    if (message == m_partWarning)
        return;
    m_partWarning = message;
    update();
}

QRectF SpliceItem::boundingRect() const
{
    return QRectF(-60, -30, 120, 30 + kRadius + 4).united(symbolRect(kRadius + 1));
}

QRectF SpliceItem::stubRect(bool right)
{
    // Starts at the dot's edge; 10 px tall so it is easy to grab.
    return right ? QRectF(kRadius + 1, -5, kStubLength, 10) : QRectF(-kRadius - 1 - kStubLength, -5, kStubLength, 10);
}

Anchor SpliceItem::anchor(WireLead lead) const
{
    if (lead == WireLead::Auto)
        return {scenePos(), 0};
    const bool right = lead == WireLead::Right;
    const qreal x = kRadius + 1 + kStubLength;
    return {mapToScene(QPointF(right ? x : -x, 0)), right ? 1 : -1};
}

bool SpliceItem::isStubAt(const QPointF &itemPos) const
{
    return (stubRect(false).contains(itemPos) || stubRect(true).contains(itemPos))
           && std::hypot(itemPos.x(), itemPos.y()) > kRadius + 1;
}

WireLead SpliceItem::leadAt(const QPointF &itemPos) const
{
    if (!isStubAt(itemPos))
        return WireLead::Auto;
    return itemPos.x() > 0 ? WireLead::Right : WireLead::Left;
}

QPainterPath SpliceItem::shape() const
{
    QPainterPath path;
    path.addEllipse(QPointF(0, 0), kRadius + 4, kRadius + 4);
    path.addRect(QRectF(-40, -26, 80, 16));
    path.addRect(stubRect(false));
    path.addRect(stubRect(true));
    if (m_splice.symbol != SchematicSymbol::None)
        path.addRect(symbolRect(kRadius + 1));
    return path;
}

void SpliceItem::paint(QPainter *painter, const QStyleOptionGraphicsItem *, QWidget *)
{
    const QPalette pal = paletteOf(this);
    const QColor text = pal.color(QPalette::Text);
    if (isSelected() || m_highlighted) {
        painter->setPen(Qt::NoPen);
        painter->setBrush(pal.color(QPalette::Highlight));
        painter->drawEllipse(QPointF(0, 0), kRadius + 4, kRadius + 4);
    }
    // Leads on both sides: drag handles for drawing a wire.
    painter->setPen(QPen(m_highlighted ? pal.color(QPalette::Highlight) : text, 2, Qt::SolidLine, Qt::FlatCap));
    for (bool right : {false, true}) {
        const QRectF r = stubRect(right);
        painter->drawLine(QPointF(r.left(), 0), QPointF(r.right(), 0));
    }
    painter->setPen(QPen(pal.color(QPalette::Base), 1.5));
    painter->setBrush(text);
    painter->drawEllipse(QPointF(0, 0), kRadius, kRadius);
    paintSymbol(painter, m_splice.symbol, kRadius, text);
    QFont font = painter->font();
    font.setPixelSize(11);
    font.setBold(true);
    painter->setFont(font);
    painter->setPen(text);
    // As on a free end: the label left of the mark, the mark at its end.
    const QRectF labelRect = m_partWarning.isEmpty() ? QRectF(-60, -28, 120, 18) : QRectF(-60, -28, 102, 18);
    painter->drawText(labelRect, Qt::AlignCenter, m_splice.label);
    if (!m_partWarning.isEmpty()) {
        const qreal labelEnd = labelRect.center().x() + painter->fontMetrics().horizontalAdvance(m_splice.label) / 2.0;
        drawWarningMark(painter, QRectF(std::min<qreal>(labelEnd + 4, 43), -27, 14, 14), pal);
    }
}

// ---- ConnectionListItem -------------------------------------------------------

namespace {
QFont connectionListFont()
{
    QFont font;
    font.setPixelSize(10);
    return font;
}
constexpr qreal kConnectionLineHeight = 13;
} // namespace

ConnectionListItem::ConnectionListItem(PlacedItem *parent)
    : QGraphicsItem(parent)
{
    setAcceptedMouseButtons(Qt::NoButton);
}

QSizeF ConnectionListItem::sizeOf(const QStringList &lines)
{
    qreal width = 0;
    const QFontMetricsF metrics(connectionListFont());
    for (const QString &line : lines)
        width = std::max(width, metrics.horizontalAdvance(line));
    return QSizeF(width + 8, kConnectionLineHeight * qreal(lines.size()) + 4);
}

void ConnectionListItem::setLines(const QStringList &lines, const QPointF &topLeft)
{
    const QRectF rect = lines.isEmpty() ? QRectF() : QRectF(topLeft, sizeOf(lines));
    if (lines == m_lines && rect == m_rect)
        return;
    prepareGeometryChange();
    m_lines = lines;
    m_rect = rect;
    update();
}

void ConnectionListItem::paint(QPainter *painter, const QStyleOptionGraphicsItem *, QWidget *)
{
    if (m_lines.isEmpty())
        return;
    const QPalette pal = paletteOf(this);
    // Over the sheet's color, so a wire passing below does not strike the text out.
    QColor back = pal.color(QPalette::Base);
    back.setAlpha(225);
    painter->fillRect(m_rect, back);
    painter->setFont(connectionListFont());
    painter->setPen(pal.color(QPalette::Text));
    qreal y = m_rect.top() + 2;
    for (const QString &line : m_lines) {
        painter->drawText(QRectF(m_rect.left() + 4, y, m_rect.width(), kConnectionLineHeight),
                          Qt::AlignLeft | Qt::AlignVCenter | Qt::TextSingleLine, line);
        y += kConnectionLineHeight;
    }
}

// ---- FreeEndItem --------------------------------------------------------------

FreeEndItem::FreeEndItem(const FreeEnd &end)
    : PlacedItem(end.id)
    , m_end(end)
{
    setZValue(2);
}

void FreeEndItem::setFreeEnd(const FreeEnd &end)
{
    m_end = end;
    update();
}

void FreeEndItem::setHighlighted(bool on)
{
    if (on == m_highlighted)
        return;
    m_highlighted = on;
    update();
}

Anchor FreeEndItem::anchor(const QPointF &towards, WireLead lead) const
{
    const bool right = lead == WireLead::Auto ? mapFromScene(towards).x() >= 0 : lead == WireLead::Right;
    const qreal x = kHalfWidth + kStubLength;
    return {mapToScene(QPointF(right ? x : -x, 0)), right ? 1 : -1};
}

QRectF FreeEndItem::stubRect(bool right)
{
    return right ? QRectF(kHalfWidth, -5, kStubLength, 10) : QRectF(-kHalfWidth - kStubLength, -5, kStubLength, 10);
}

bool FreeEndItem::isStubAt(const QPointF &itemPos) const
{
    return stubRect(false).contains(itemPos) || stubRect(true).contains(itemPos);
}

WireLead FreeEndItem::leadAt(const QPointF &itemPos) const
{
    if (!isStubAt(itemPos))
        return WireLead::Auto;
    return itemPos.x() > 0 ? WireLead::Right : WireLead::Left;
}

void FreeEndItem::setPartWarning(const QString &message)
{
    if (message == m_partWarning)
        return;
    m_partWarning = message;
    update();
}

QRectF FreeEndItem::boundingRect() const
{
    return QRectF(-60, -30, 120, 30 + kHalfWidth + 4).united(symbolRect(kHalfWidth));
}

QPainterPath FreeEndItem::shape() const
{
    QPainterPath path;
    path.addRect(QRectF(-kHalfWidth - 2, -kHalfWidth - 2, 2 * kHalfWidth + 4, 2 * kHalfWidth + 4));
    path.addRect(QRectF(-40, -28, 80, 16)); // label
    path.addRect(stubRect(false));
    path.addRect(stubRect(true));
    if (m_end.symbol != SchematicSymbol::None)
        path.addRect(symbolRect(kHalfWidth));
    return path;
}

void FreeEndItem::paint(QPainter *painter, const QStyleOptionGraphicsItem *, QWidget *)
{
    const QPalette pal = paletteOf(this);
    const QColor text = pal.color(QPalette::Text);
    const QColor copper(0xc8, 0x75, 0x33);
    painter->setRenderHint(QPainter::Antialiasing);
    if (isSelected() || m_highlighted) {
        painter->setPen(Qt::NoPen);
        painter->setBrush(pal.color(QPalette::Highlight));
        painter->drawRoundedRect(QRectF(-kHalfWidth - 3, -kHalfWidth - 3, 2 * kHalfWidth + 6, 2 * kHalfWidth + 6), 4, 4);
    }
    // Leads on both sides: drag handles for drawing a wire.
    painter->setPen(QPen(m_highlighted ? pal.color(QPalette::Highlight) : text, 2, Qt::SolidLine, Qt::FlatCap));
    for (bool right : {false, true}) {
        const QRectF r = stubRect(right);
        painter->drawLine(QPointF(r.left(), 0), QPointF(r.right(), 0));
    }

    // The symbol, about 2 * kHalfWidth wide: insulation on the left, then what ends the wire.
    const QRectF barrel(-kHalfWidth, -3.5, 9, 7);
    painter->setPen(Qt::NoPen);
    painter->setBrush(text);
    switch (m_end.kind) {
    case FreeEndKind::FlyingLead:
        // Insulated wire with its strands fanned out.
        painter->drawRoundedRect(QRectF(-kHalfWidth, -4, 14, 8), 2, 2);
        painter->setPen(QPen(copper, 1.5, Qt::SolidLine, Qt::RoundCap));
        for (qreal y : {-5.0, 0.0, 5.0})
            painter->drawLine(QPointF(2, y * 0.4), QPointF(kHalfWidth, y));
        break;
    case FreeEndKind::Bare:
        // Insulation stops; one stripped conductor.
        painter->drawRoundedRect(QRectF(-kHalfWidth, -4, 12, 8), 2, 2);
        painter->setPen(QPen(copper, 3, Qt::SolidLine, Qt::FlatCap));
        painter->drawLine(QPointF(0, 0), QPointF(kHalfWidth, 0));
        break;
    case FreeEndKind::RingTerminal:
        // Crimp barrel, then the ring.
        painter->drawRect(barrel);
        painter->setPen(QPen(text, 2.5));
        painter->setBrush(Qt::NoBrush);
        painter->drawEllipse(QPointF(kHalfWidth - 6.5, 0), 5.5, 5.5);
        break;
    case FreeEndKind::Eyelet:
        // A washer-like ring with its hole.
        painter->setPen(QPen(text, 3.5));
        painter->setBrush(Qt::NoBrush);
        painter->drawEllipse(QPointF(0, 0), 7.5, 7.5);
        break;
    case FreeEndKind::Cut:
        // The wire broken by a gap with two slashes: --//--
        painter->setPen(QPen(text, 2, Qt::SolidLine, Qt::FlatCap));
        painter->drawLine(QPointF(-kHalfWidth, 0), QPointF(-5, 0));
        painter->drawLine(QPointF(5, 0), QPointF(kHalfWidth, 0));
        painter->setPen(QPen(text, 2, Qt::SolidLine, Qt::RoundCap));
        for (qreal x : {-3.5, 3.5})
            painter->drawLine(QPointF(x - 3, 7), QPointF(x + 3, -7));
        break;
    }
    // The eyelet ring reaches 9.25 below the center; the stem starts just under the symbol.
    paintSymbol(painter, m_end.symbol, kHalfWidth - 2, text);

    QFont font = painter->font();
    font.setPixelSize(11);
    font.setBold(true);
    painter->setFont(font);
    painter->setPen(text);
    // With a warning mark the label stays left of it; the mark follows the label's end.
    const QString label = m_end.label.isEmpty() ? freeEndKindName(m_end.kind) : m_end.label;
    const QRectF labelRect = m_partWarning.isEmpty() ? QRectF(-60, -30, 120, 16) : QRectF(-60, -30, 102, 16);
    painter->drawText(labelRect, Qt::AlignCenter, label);
    if (!m_partWarning.isEmpty()) {
        const qreal labelEnd = labelRect.center().x() + painter->fontMetrics().horizontalAdvance(label) / 2.0;
        drawWarningMark(painter, QRectF(std::min<qreal>(labelEnd + 4, 43), -29, 14, 14), pal);
    }
}

// ---- WireItem -----------------------------------------------------------------

WireItem::WireItem(const Wire &wire)
    : m_wire(wire)
{
    setFlag(ItemIsSelectable);
    setZValue(0);
}

void WireItem::setWire(const Wire &wire)
{
    m_wire = wire;
    update();
}

namespace {

constexpr qreal kRouteStub = 16; // straight run out of each anchor before the route turns
constexpr qreal kChamfer = 10;   // corner cut of a 45-degree wire, along each leg

QPointF stubEnd(const Anchor &anchor)
{
    return anchor.point + QPointF(anchor.direction * kRouteStub, 0);
}

} // namespace

QPainterPath WireItem::roundedPath(const std::vector<QPointF> &points, qreal radius)
{
    // Drop repeated points: a zero-length leg has no direction to round from.
    std::vector<QPointF> p;
    for (const QPointF &point : points) {
        if (p.empty() || QLineF(p.back(), point).length() > 1e-6)
            p.push_back(point);
    }
    QPainterPath path(p.empty() ? QPointF() : p.front());
    for (size_t i = 1; i + 1 < p.size(); ++i) {
        const QLineF in(p[i - 1], p[i]);
        const QLineF out(p[i], p[i + 1]);
        const QPointF dirIn = (p[i] - p[i - 1]) / in.length();
        const QPointF dirOut = (p[i + 1] - p[i]) / out.length();
        const qreal cross = dirIn.x() * dirOut.y() - dirIn.y() * dirOut.x();
        if (std::abs(cross) < 1e-6) { // straight on: no corner
            path.lineTo(p[i]);
            continue;
        }
        // Never use more than half of either leg, so neighboring corners do not overlap.
        const qreal r = std::min({radius, in.length() / 2, out.length() / 2});
        if (QLineF(path.currentPosition(), p[i] - dirIn * r).length() > 1e-6)
            path.lineTo(p[i] - dirIn * r);
        path.quadTo(p[i], p[i] + dirOut * r);
    }
    if (p.size() > 1)
        path.lineTo(p.back());
    return path;
}

QPainterPath WireItem::routePath(const Anchor &a, const Anchor &b, std::optional<qreal> runX)
{
    const QPointF pa = stubEnd(a);
    const QPointF pb = stubEnd(b);
    const qreal midX = runX.value_or((pa.x() + pb.x()) / 2);
    return roundedPath({a.point, pa, QPointF(midX, pa.y()), QPointF(midX, pb.y()), pb, b.point}, kCornerRadius);
}

void WireItem::setRoute(const Anchor &a, const Anchor &b, std::optional<qreal> runX,
                        const std::vector<QRectF> &obstacles)
{
    m_a = a;
    m_b = b;
    m_runX = runX;
    m_obstacles = obstacles;
    m_tag.clear();
    m_tagRect = {};
    prepareGeometryChange();
    const SchematicRouteStyle style = m_wire.schematicRouteStyle;
    const SchematicRoute route = routeSchematicWire(a.point, stubEnd(a), stubEnd(b), b.point, style, runX, obstacles);
    m_detoured = route.detoured;
    m_blocked = route.blocked;
    m_detourUp = false;
    for (const QPointF &point : route.points) {
        if (std::abs(point.y() - a.point.y()) > 1e-6) {
            m_detourUp = point.y() < a.point.y();
            break;
        }
    }
    if (style == SchematicRouteStyle::Angle45)
        m_path = chamferedPath(route.points, kChamfer);
    else if (style == SchematicRouteStyle::Direct && !route.detoured)
        m_path = chamferedPath(route.points, 0);
    else
        m_path = roundedPath(route.points, kCornerRadius);
    // Rounding can cut a corner into a box the legs only touch; then the corners stay sharp.
    if (!m_blocked && pathCrossesRects(m_path, obstacles))
        m_path = chamferedPath(route.points, 0);
    setToolTip(m_blocked ? QCoreApplication::translate("tbh::app::WireItem",
                                                       "No clear route around the connectors: move them apart "
                                                       "or change which side their pin leads are on.")
                         : QString());
    updateShape();
}

namespace {

constexpr qreal kOffSheetLead = 48; // lead from the anchor to the tag
constexpr qreal kTagHeight = 18;
constexpr qreal kTagPoint = 8;      // depth of the arrow point at the tag's far end

// Pixel size, like the other items' text: scene units, whatever the paint device.
QFont tagFont()
{
    QFont font;
    font.setPixelSize(11);
    return font;
}

} // namespace

void WireItem::setOffSheet(const Anchor &a, const QString &tag)
{
    m_a = a;
    m_b = {};
    m_runX.reset();
    m_detoured = false;
    m_blocked = false;
    setToolTip({});
    m_tag = tag;
    const int direction = a.direction == 0 ? 1 : a.direction;
    const QPointF leadEnd = a.point + QPointF(direction * kOffSheetLead, 0);
    const qreal width = QFontMetricsF(tagFont()).horizontalAdvance(tag) + 12 + kTagPoint;
    m_tagRect = direction > 0 ? QRectF(leadEnd.x(), leadEnd.y() - kTagHeight / 2, width, kTagHeight)
                              : QRectF(leadEnd.x() - width, leadEnd.y() - kTagHeight / 2, width, kTagHeight);
    prepareGeometryChange();
    m_path = QPainterPath(a.point);
    m_path.lineTo(leadEnd);
    updateShape();
}

void WireItem::setShield(bool shield)
{
    if (m_shield == shield)
        return;
    m_shield = shield;
    update();
}

QPainterPath WireItem::leadsClip() const
{
    // Scene rects (this item is never moved) along the lead out of each end.
    constexpr qreal half = 8;
    QPainterPath clip;
    for (const Anchor &end : {m_a, m_b}) {
        if (end.direction == 0)
            continue;
        const qreal x2 = end.point.x() + end.direction * m_leadsOnly;
        clip.addRect(QRectF(QPointF(std::min(end.point.x(), x2), end.point.y() - half),
                            QPointF(std::max(end.point.x(), x2), end.point.y() + half)));
    }
    return clip;
}

void WireItem::setLeadsOnly(qreal length)
{
    if (length == m_leadsOnly)
        return;
    prepareGeometryChange();
    m_leadsOnly = length;
    updateShape();
}

void WireItem::updateShape()
{
    QPainterPathStroker stroker;
    stroker.setWidth(10);
    m_shape = stroker.createStroke(m_path);
    if (m_leadsOnly > 0)
        m_shape = m_shape.intersected(leadsClip());
    if (!m_tagRect.isNull())
        m_shape.addRect(m_tagRect);
}

void WireItem::setRunX(qreal x)
{
    if (!isOffSheet())
        setRoute(m_a, m_b, x, m_obstacles);
}

QRectF WireItem::usualRouteRect() const
{
    if (isOffSheet())
        return {};
    const QPointF outA = stubEnd(m_a);
    const QPointF outB = stubEnd(m_b);
    const qreal run = runX();
    const qreal left = std::min({m_a.point.x(), m_b.point.x(), outA.x(), outB.x(), run});
    const qreal right = std::max({m_a.point.x(), m_b.point.x(), outA.x(), outB.x(), run});
    const qreal top = std::min(m_a.point.y(), m_b.point.y());
    const qreal bottom = std::max(m_a.point.y(), m_b.point.y());
    return QRectF(QPointF(left, top), QPointF(right, bottom)).adjusted(-1, -1, 1, 1);
}

qreal WireItem::runX() const
{
    return m_runX.value_or((stubEnd(m_a).x() + stubEnd(m_b).x()) / 2);
}

std::optional<std::array<QLineF, 3>> WireItem::legsWithRunAt(qreal x) const
{
    if (isOffSheet() || m_detoured || m_wire.schematicRouteStyle == SchematicRouteStyle::Direct
        || std::abs(m_a.point.y() - m_b.point.y()) < 1e-6)
        return std::nullopt;
    const QPointF outA = stubEnd(m_a);
    const QPointF outB = stubEnd(m_b);
    return std::array{QLineF(outA, QPointF(x, outA.y())), QLineF(QPointF(x, outA.y()), QPointF(x, outB.y())),
                      QLineF(QPointF(x, outB.y()), outB)};
}

std::optional<qreal> WireItem::runDistance(const QPointF &scenePos) const
{
    const qreal top = std::min(m_a.point.y(), m_b.point.y());
    const qreal bottom = std::max(m_a.point.y(), m_b.point.y());
    if (isOffSheet() || m_leadsOnly > 0 || m_detoured || m_wire.schematicRouteStyle == SchematicRouteStyle::Direct
        || bottom - top < 1e-6 || scenePos.y() < top || scenePos.y() > bottom)
        return std::nullopt;
    return std::abs(scenePos.x() - runX());
}

QVariant WireItem::itemChange(GraphicsItemChange change, const QVariant &value)
{
    if (change == ItemSelectedHasChanged)
        setZValue(value.toBool() ? kSelectedZ : 0);
    return QGraphicsItem::itemChange(change, value);
}

QRectF WireItem::boundingRect() const
{
    return m_path.boundingRect().united(m_tagRect).adjusted(-6, -6, 6, 6);
}

QPainterPath WireItem::shape() const
{
    return m_shape;
}

void WireItem::paint(QPainter *painter, const QStyleOptionGraphicsItem *, QWidget *)
{
    painter->save();
    if (m_leadsOnly > 0) // a cable draws the rest
        painter->setClipPath(leadsClip(), Qt::IntersectClip);
    const QPalette pal = paletteOf(this);
    painter->setBrush(Qt::NoBrush);
    if (isSelected()) {
        painter->setPen(QPen(pal.color(QPalette::Highlight), kPenWidth + 5, Qt::SolidLine, Qt::RoundCap,
                             Qt::RoundJoin));
        painter->drawPath(m_path);
    }
    QColor base = wireColor(m_wire.baseColor);
    if (!base.isValid())
        base = mix(pal.color(QPalette::Text), pal.color(QPalette::Base), 0.4);
    // A factory wire (already there, not built) is drawn dashed and faded.
    painter->save();
    if (m_wire.factory)
        painter->setOpacity(0.6);
    auto wirePen = [&](const QColor &color, qreal width) {
        QPen pen(color, width, Qt::SolidLine, Qt::FlatCap, Qt::MiterJoin);
        // Same dashes at every width: factory wires dashed, shields dotted.
        if (m_wire.factory)
            pen.setDashPattern({4 * kPenWidth / width, 2 * kPenWidth / width});
        else if (m_shield)
            pen.setDashPattern({1 * kPenWidth / width, 1 * kPenWidth / width});
        return pen;
    };
    // Thin outline keeps white/black wires visible on either theme.
    painter->setPen(wirePen(mix(pal.color(QPalette::Text), pal.color(QPalette::Base), 0.5), kPenWidth + 1.5));
    painter->drawPath(m_path);
    painter->setPen(wirePen(base, kPenWidth));
    painter->drawPath(m_path);
    const QColor stripe = wireColor(m_wire.stripeColor);
    if (stripe.isValid()) {
        // A tracer: one thin continuous stripe along the middle of the wire, as on real wire.
        painter->setPen(wirePen(stripe, kPenWidth * 0.4));
        painter->drawPath(m_path);
    }
    painter->restore();
    if (m_blocked) {
        // No clear route: a dashed warning over the wire (hover for the reason).
        painter->setPen(QPen(warningColor(pal), 1.5, Qt::DashLine, Qt::FlatCap));
        painter->drawPath(m_path);
    }
    if (isSelected()) {
        // Grab handles on the ends: dragging one moves that end to another pin or lead.
        painter->setRenderHint(QPainter::Antialiasing);
        painter->setPen(QPen(pal.color(QPalette::Highlight), 1.5));
        painter->setBrush(pal.color(QPalette::Base));
        painter->drawEllipse(m_a.point, kEndHandleRadius, kEndHandleRadius);
        if (!isOffSheet())
            painter->drawEllipse(m_b.point, kEndHandleRadius, kEndHandleRadius);
    }
    if (isOffSheet()) {
        // A flag pointing away from the wire: the wire continues on another sheet.
        const QRectF r = m_tagRect;
        const bool right = r.left() >= m_a.point.x();
        QPolygonF flag;
        if (right)
            flag << r.topLeft() << QPointF(r.right() - kTagPoint, r.top()) << QPointF(r.right(), r.center().y())
                 << QPointF(r.right() - kTagPoint, r.bottom()) << r.bottomLeft();
        else
            flag << r.topRight() << QPointF(r.left() + kTagPoint, r.top()) << QPointF(r.left(), r.center().y())
                 << QPointF(r.left() + kTagPoint, r.bottom()) << r.bottomRight();
        painter->setPen(QPen(isSelected() ? pal.color(QPalette::Highlight) : pal.color(QPalette::Text), 1.2));
        painter->setBrush(pal.color(QPalette::Base));
        painter->drawPolygon(flag);
        painter->setFont(tagFont());
        painter->setPen(pal.color(QPalette::Text));
        const QRectF text = right ? r.adjusted(6, 0, -kTagPoint, 0) : r.adjusted(kTagPoint, 0, -6, 0);
        painter->drawText(text, Qt::AlignVCenter | Qt::AlignHCenter, m_tag);
    }
    painter->restore();
}

// ---- CableItem ----------------------------------------------------------------

namespace {

constexpr qreal kShieldMargin = 7; // shield outline beyond the outer strands
constexpr qreal kLabelHeight = 14;
constexpr qreal kLabelInset = 36;  // label along the bundle from where the leads gather in
constexpr qreal kTagOffset = 30;   // tag along the lead from its end
// Length of one full twist as drawn: a loose twist, looser the more conductors there are
// so each strand stays easy to follow.
qreal twistPitch(size_t strands)
{
    return 36 + 10 * qreal(strands);
}
constexpr qreal kMinGather = 18;   // leads gather into the bundle over at least this length
constexpr qreal kTwistStep = 1.5;  // sampling along the bundle

QFont cableFont()
{
    QFont font;
    font.setPixelSize(10);
    font.setBold(true);
    return font;
}

// Smooth 0..1 step.
qreal smoothStep(qreal t)
{
    t = std::clamp(t, 0.0, 1.0);
    return t * t * (3 - 2 * t);
}

// Leads spread `spread` apart gather into the bundle over this length: further apart, longer.
qreal gatherLength(qreal spread)
{
    return std::max(kMinGather, 0.5 * spread);
}

} // namespace

CableItem::CableItem(const Cable &cable)
    : m_cable(cable)
{
    setFlag(ItemIsSelectable);
    setZValue(1); // over the wires
}

void CableItem::setCable(const Cable &cable)
{
    m_cable = cable;
    prepareGeometryChange();
    updateShape();
}

QString CableItem::text() const
{
    if (!m_cable.label.isEmpty())
        return m_cable.label;
    // No label: say what it is.
    if (m_cable.coax)
        return QCoreApplication::translate("tbh::app::CableItem", "COAX");
    if (m_cable.twisted && m_cable.shielded())
        return QCoreApplication::translate("tbh::app::CableItem", "TW/SH");
    if (m_cable.twisted)
        return QCoreApplication::translate("tbh::app::CableItem", "TW");
    if (m_cable.shielded())
        return QCoreApplication::translate("tbh::app::CableItem", "SH");
    return QCoreApplication::translate("tbh::app::CableItem", "CBL");
}

void CableItem::follow(const std::vector<const WireItem *> &conductors, const std::vector<const WireItem *> &others,
                       const std::vector<QRectF> &obstacles, const std::vector<const CableItem *> &laidOut)
{
    std::vector<const WireItem *> shown;
    for (const WireItem *w : conductors) {
        if (w && w->isVisible() && !w->isOffSheet())
            shown.push_back(w);
    }
    m_bundle.reset();
    m_tags.clear();
    m_tube = QPainterPath();
    m_shieldLinks.clear();
    // A bundle when every conductor leaves its two ends facing the same two ways: end A is
    // the end nearest the first conductor's end A. The ends need not be on one item: a CAN
    // pair spliced into a bus has each wire on its own splice, wherever those were placed.
    // A wire on a splice dot (no lead, direction 0) leaves it towards its vertical run.
    auto facing = [](const Anchor &end, const Anchor &other, const WireItem *w) {
        if (end.direction != 0)
            return end.direction;
        qreal towards = w->runX() - end.point.x();
        if (std::abs(towards) < 0.5)
            towards = other.point.x() - end.point.x();
        return towards < 0 ? -1 : 1;
    };
    // Where the conductor's own drawn lead stops: kLeadLength out of a pin or splice lead, at
    // the dot itself for a wire on a splice dot (WireItem::leadsClip draws nothing there).
    auto leadEnd = [](const Anchor &end) { return end.point + QPointF(end.direction * kLeadLength, 0); };
    std::vector<std::pair<Anchor, Anchor>> ends; // per shown conductor: end A, end B (facing set)
    std::vector<std::pair<QPointF, QPointF>> leadEnds; // per shown conductor: at end A, at end B
    std::vector<std::pair<bool, bool>> onPins;         // per shown conductor: end A, end B on a pin
    bool together = shown.size() >= 2;
    if (together) {
        const Anchor refA = shown.front()->anchorA();
        const int facingA = facing(refA, shown.front()->anchorB(), shown.front());
        const int facingB = facing(shown.front()->anchorB(), refA, shown.front());
        for (const WireItem *w : shown) {
            const Anchor &a = w->anchorA();
            const Anchor &b = w->anchorB();
            const bool aFirst = QLineF(a.point, refA.point).length() <= QLineF(b.point, refA.point).length();
            Anchor near = aFirst ? a : b;
            Anchor far = aFirst ? b : a;
            const Wire &wire = w->wire();
            onPins.emplace_back(std::holds_alternative<PinRef>(aFirst ? wire.endA : wire.endB),
                                std::holds_alternative<PinRef>(aFirst ? wire.endB : wire.endA));
            leadEnds.emplace_back(leadEnd(near), leadEnd(far));
            near.direction = facing(near, far, w);
            far.direction = facing(far, near, w);
            if (near.direction != facingA || far.direction != facingB) {
                together = false;
                break;
            }
            ends.emplace_back(near, far);
        }
    }
    // Pins at different x are on different connectors (or sides): those conductors part ways,
    // so they are tagged. Only splices and free ends may sit apart and still start the bundle.
    for (const bool endB : {false, true}) {
        if (!together)
            break;
        const qreal x0 = endB ? leadEnds.front().second.x() : leadEnds.front().first.x();
        bool apart = false, pins = false;
        for (size_t i = 0; i < leadEnds.size(); ++i) {
            apart = apart || std::abs((endB ? leadEnds[i].second.x() : leadEnds[i].first.x()) - x0) > 0.5;
            pins = pins || (endB ? onPins[i].second : onPins[i].first);
        }
        together = !(apart && pins);
    }
    // A conductor that had to go around a connector box has no single run to follow.
    together = together && std::none_of(shown.begin(), shown.end(), [](const WireItem *w) {
        return w->isDetoured() || w->isBlocked();
    });
    const auto drawTags = [&] {
        m_bundle.reset();
        for (const WireItem *w : shown) {
            for (const Anchor &end : {w->anchorA(), w->anchorB()}) {
                const int direction = end.direction == 0 ? 1 : end.direction;
                m_tags.push_back(end.point + QPointF(direction * kTagOffset, 0));
            }
        }
        prepareGeometryChange();
        updateShape();
    };
    if (!together) {
        drawTags();
        return;
    }

    Bundle bundle;
    const Anchor &a0 = ends.front().first;
    const Anchor &b0 = ends.front().second;
    qreal minA = a0.point.y(), maxA = minA, minB = b0.point.y(), maxB = minB, runSum = 0;
    for (size_t i = 0; i < shown.size(); ++i) {
        const Wire &wire = shown[i]->wire();
        const qreal yA = ends[i].first.point.y();
        const qreal yB = ends[i].second.point.y();
        bundle.lanes.push_back({wire.id, yA, yB, wire.baseColor, wire.stripeColor, wire.factory});
        minA = std::min(minA, yA);
        maxA = std::max(maxA, yA);
        minB = std::min(minB, yB);
        maxB = std::max(maxB, yB);
        runSum += shown[i]->runX();
    }
    const size_t n = bundle.lanes.size();
    bundle.radius = 2 + 2.2 * qreal(n); // loose: room to see each strand
    bundle.gatherA = gatherLength(maxA - minA);
    bundle.gatherB = gatherLength(maxB - minB);

    // Lines drawn by other wires, which the bundle should not lie on: horizontal legs
    // (y, x range) and vertical runs (x, y range).
    struct Line
    {
        qreal at, from, to;
        qreal pad = 0; // more room needed from it: half another bundle's width
    };
    std::vector<Line> legs, runs;
    for (const WireItem *w : others) {
        if (!w || !w->isVisible() || w->isOffSheet() || w->leadsOnly() > 0)
            continue;
        const QPointF a = w->anchorA().point;
        const QPointF b = w->anchorB().point;
        const qreal x = w->runX();
        legs.push_back({a.y(), std::min(a.x(), x), std::max(a.x(), x)});
        legs.push_back({b.y(), std::min(b.x(), x), std::max(b.x(), x)});
        runs.push_back({x, std::min(a.y(), b.y()), std::max(a.y(), b.y())});
    }
    // Bundles laid out before this one: their level stretches and run, as wide as they are.
    for (const CableItem *other : laidOut) {
        if (!other || other == this || !other->bundle())
            continue;
        const Bundle &o = *other->bundle();
        const qreal pad = o.radius + (other->cable().shielded() ? kShieldMargin : 0);
        legs.push_back({o.startA.y(), std::min(o.startA.x(), o.run), std::max(o.startA.x(), o.run), pad});
        legs.push_back({o.startB.y(), std::min(o.startB.x(), o.run), std::max(o.startB.x(), o.run), pad});
        runs.push_back({o.run, std::min(o.startA.y(), o.startB.y()), std::max(o.startA.y(), o.startB.y()), pad});
    }
    const qreal clearance = bundle.radius + WireItem::kPenWidth + 2;
    auto blocked = [clearance](const std::vector<Line> &lines, qreal at, qreal from, qreal to) {
        if (from > to)
            std::swap(from, to);
        return std::any_of(lines.begin(), lines.end(), [&](const Line &l) {
            return std::abs(l.at - at) < clearance + l.pad && l.from < to && l.to > from;
        });
    };

    // Centerline: out of each end past the leads and the gathering, then along one vertical
    // run where the conductors' runs are on average, kept clear of the gathering if it can be
    // and moved off other wires' runs. Leads that stop short of the furthest one out (on
    // splices placed apart) run straight on, level with their lead, to where the bundle starts.
    qreal run = runSum / qreal(n);
    qreal xA = leadEnds.front().first.x();
    qreal xB = leadEnds.front().second.x();
    bool staggered = false; // the leads do not all stop at one x
    for (const auto &[endA, endB] : leadEnds) {
        staggered = staggered || std::abs(endA.x() - xA) > 0.5 || std::abs(endB.x() - xB) > 0.5;
        xA = a0.direction > 0 ? std::max(xA, endA.x()) : std::min(xA, endA.x());
        xB = b0.direction > 0 ? std::max(xB, endB.x()) : std::min(xB, endB.x());
    }
    // Level with the conductor pin nearest the middle of each end whose way to the run is
    // clear (else the nearest): a wire on a pin between the conductors stays visible.
    // Clear levels nearest the middle first (the nearest if none is clear).
    auto levelsAt = [&](bool endA, qreal mid) {
        std::vector<qreal> ys;
        for (const Lane &lane : bundle.lanes)
            ys.push_back(endA ? lane.yA : lane.yB);
        std::stable_sort(ys.begin(), ys.end(),
                         [mid](qreal l, qreal r) { return std::abs(l - mid) < std::abs(r - mid) - 1e-6; });
        std::vector<qreal> clear;
        for (const qreal y : ys) {
            if (!blocked(legs, y, endA ? xA : xB, run))
                clear.push_back(y);
        }
        return clear.empty() ? std::vector<qreal>{ys.front()} : clear;
    };
    const std::vector<qreal> levelsA = levelsAt(true, (minA + maxA) / 2);
    const std::vector<qreal> levelsB = levelsAt(false, (minB + maxB) / 2);
    const qreal gatheredAx = xA + a0.direction * bundle.gatherA;
    const qreal gatheredBx = xB + b0.direction * bundle.gatherB;
    qreal lo = -1e9, hi = 1e9;
    for (const auto &[at, direction] : {std::pair{gatheredAx, a0.direction}, std::pair{gatheredBx, b0.direction}}) {
        if (direction > 0)
            lo = std::max(lo, at + WireItem::kCornerRadius);
        else
            hi = std::min(hi, at - WireItem::kCornerRadius);
    }
    if (lo <= hi)
        run = std::clamp(run, lo, hi);
    // Bundles laid out before this one, which it should not cross.
    std::vector<const Bundle *> before;
    for (const CableItem *other : laidOut) {
        if (other && other != this && other->bundle())
            before.push_back(&*other->bundle());
    }
    // Each pair of levels with the run nearest the wanted one on either side that is clear
    // of other runs; the fewest crossings of earlier bundles wins, then the levels nearest
    // the middle, then the run nearest the wanted one. With nothing laid out before, that is
    // the nearest clear levels and run.
    struct Choice
    {
        qreal yA, yB, run;
        int crossings;
        qreal off;
        size_t rank;
    };
    std::optional<Choice> best;
    for (size_t i = 0; i < levelsA.size(); ++i) {
        for (size_t j = 0; j < levelsB.size(); ++j) {
            const qreal yA = levelsA[i], yB = levelsB[j];
            std::vector<qreal> candidates{run};
            if (std::abs(yA - yB) > 0.5 && blocked(runs, run, yA, yB)) {
                candidates.clear();
                // Steps either side, nearest first, staying clear of the gathering.
                const qreal step = 2 * clearance;
                for (const int side : {1, -1}) {
                    for (int k = 1; k <= 20; ++k) {
                        const qreal x = run + side * step * k;
                        if ((lo > hi || (x >= lo && x <= hi)) && !blocked(runs, x, yA, yB)) {
                            candidates.push_back(x);
                            break;
                        }
                    }
                }
                if (candidates.empty())
                    candidates.push_back(run);
            }
            for (const qreal x : candidates) {
                Bundle trial;
                trial.startA = QPointF(xA, yA);
                trial.startB = QPointF(xB, yB);
                trial.run = x;
                int crossings = 0;
                for (const Bundle *other : before)
                    crossings += CableItem::crossings(trial, *other);
                const Choice choice{yA, yB, x, crossings, std::abs(x - run), i + j};
                if (!best || std::tie(choice.crossings, choice.rank, choice.off)
                                 < std::tie(best->crossings, best->rank, best->off))
                    best = choice;
            }
        }
    }
    run = best->run;
    const QPointF startA(xA, best->yA);
    const QPointF startB(xB, best->yB);
    const QPointF gatheredA(gatheredAx, startA.y());
    const QPointF gatheredB(gatheredBx, startB.y());
    // Bends no tighter than the bundle is wide, or the strands on the inside of one fold back
    // on themselves (#38). A step too small for two such bends (ends a grid line apart) is one
    // gentle S instead, as long as there is room for it.
    const qreal corner = std::max(WireItem::kCornerRadius, 1.5 * bundle.radius);
    const qreal step = std::abs(startB.y() - startA.y());
    const qreal room = (gatheredB.x() - gatheredA.x()) * a0.direction;
    if (step > 0.01 && step < 2 * corner && a0.direction != b0.direction && room > 0) {
        const qreal half = std::min(3.5 * std::sqrt(step * bundle.radius), room) / 2;
        const qreal left = std::min(gatheredA.x(), gatheredB.x());
        const qreal right = std::max(gatheredA.x(), gatheredB.x());
        run = std::clamp(run, left + half, std::max(left + half, right - half));
        bundle.path.moveTo(startA);
        bundle.path.lineTo(run - half * a0.direction, startA.y());
        bundle.path.cubicTo(QPointF(run, startA.y()), QPointF(run, startB.y()),
                            QPointF(run + half * a0.direction, startB.y()));
        bundle.path.lineTo(startB);
    } else {
        bundle.path = WireItem::roundedPath(
            {startA, gatheredA, QPointF(run, startA.y()), QPointF(run, startB.y()), gatheredB, startB}, corner);
    }
    // The bundle is wider than a wire: where it would run over a connector box, tag the ends.
    std::vector<QRectF> keepOut;
    for (const QRectF &rect : obstacles)
        keepOut.push_back(rect.adjusted(-bundle.radius, -bundle.radius, bundle.radius, bundle.radius));
    // Leads that run on to the bundle's start must not cross a box either, and the bundle
    // must have room between its two starts.
    QPainterPath runOns;
    for (size_t i = 0; i < n; ++i) {
        for (const auto &[from, to] : {std::pair{leadEnds[i].first, QPointF(xA, bundle.lanes[i].yA)},
                                       std::pair{leadEnds[i].second, QPointF(xB, bundle.lanes[i].yB)}}) {
            if (std::abs(from.x() - to.x()) > 0.5) {
                runOns.moveTo(from);
                runOns.lineTo(to);
            }
        }
    }
    const bool cramped = staggered && a0.direction != b0.direction
                         && (gatheredB.x() - gatheredA.x()) * a0.direction < 2 * WireItem::kCornerRadius;
    if (cramped || pathCrossesRects(bundle.path, keepOut) || (staggered && pathCrossesRects(runOns, obstacles))) {
        drawTags();
        return;
    }

    // Strands: each leaves its lead, gathers into the bundle and twists (or, untwisted, runs
    // side by side) along it, a whole number of turns, then spreads out to its lead at end B.
    const qreal length = bundle.path.length();
    const qreal turns = std::max(1.0, std::round(length / twistPitch(n)));
    const int steps = std::max(2, int(std::ceil(length / kTwistStep)));
    std::vector<QPointF> centers;
    centers.reserve(steps + 1);
    for (int k = 0; k <= steps; ++k)
        centers.push_back(bundle.path.pointAtPercent(bundle.path.percentAtLength(length * k / steps)));
    bundle.strands.resize(n);
    for (int k = 0; k <= steps; ++k) {
        const qreal s = length * k / steps;
        const QPointF tangent = centers[std::min(k + 1, steps)] - centers[std::max(k - 1, 0)];
        const qreal tangentLength = std::hypot(tangent.x(), tangent.y());
        const QPointF normal = tangentLength > 1e-9 ? QPointF(-tangent.y(), tangent.x()) / tangentLength : QPointF(0, 1);
        for (size_t i = 0; i < n; ++i) {
            TwistPoint p;
            if (m_cable.twisted)
                p = twistAt(int(i), int(n), turns * s / length);
            else
                p = {n > 1 ? -1 + 2 * qreal(i) / qreal(n - 1) : 0, true};
            QPointF point = centers[k] + normal * bundle.radius * p.offset;
            // Out of and back into the leads, along the straight ends of the centerline.
            const qreal inA = smoothStep(s / bundle.gatherA);
            const qreal inB = smoothStep((length - s) / bundle.gatherB);
            if (inA < 1)
                point.setY(bundle.lanes[i].yA + (point.y() - bundle.lanes[i].yA) * inA);
            else if (inB < 1)
                point.setY(bundle.lanes[i].yB + (point.y() - bundle.lanes[i].yB) * inB);
            bundle.strands[i].points.push_back(point);
            bundle.strands[i].front.push_back(p.front);
        }
    }
    // Run-ons from leads that stop short of the bundle's start.
    for (size_t i = 0; i < n; ++i) {
        TwistStrand &strand = bundle.strands[i];
        if (std::abs(leadEnds[i].first.x() - strand.points.front().x()) > 0.01) {
            strand.points.insert(strand.points.begin(), leadEnds[i].first);
            strand.front.insert(strand.front.begin(), strand.front.front());
        }
        if (std::abs(leadEnds[i].second.x() - strand.points.back().x()) > 0.01) {
            strand.points.push_back(leadEnds[i].second);
            strand.front.push_back(strand.front.back());
        }
    }
    bundle.startA = startA;
    bundle.startB = startB;
    bundle.run = run;
    placeLabels(bundle, laidOut);
    m_bundle = std::move(bundle);
    prepareGeometryChange();
    updateShape();
}

void CableItem::placeLabels(Bundle &b, const std::vector<const CableItem *> &laidOut) const
{
    b.labels.clear();
    const qreal width = QFontMetricsF(cableFont()).horizontalAdvance(text()) + 4;
    const qreal length = b.path.length();
    auto pointAt = [&](qreal s) { return b.path.pointAtPercent(b.path.percentAtLength(std::clamp(s, 0.0, length))); };
    // Where it would go alone: near each end, or the middle of a short bundle.
    std::vector<qreal> wanted;
    const qreal first = b.gatherA + kLabelInset;
    const qreal last = length - b.gatherB - kLabelInset;
    if (last - first > 2 * width)
        wanted = {first, last};
    else
        wanted = {length / 2};
    // What a label must not cover: the labels and bundles laid out before this one.
    std::vector<QRectF> taken;
    QPainterPath bundles;
    for (const CableItem *other : laidOut) {
        if (!other || other == this || !other->bundle())
            continue;
        for (const QRectF &r : other->labelRects())
            taken.push_back(r);
        QPainterPathStroker stroker;
        stroker.setWidth(2 * (other->bundle()->radius + 1));
        bundles.addPath(stroker.createStroke(other->bundle()->path));
    }
    bundles.setFillRule(Qt::WindingFill);
    // A label at `s`: above a level stretch at least its width long, or beside a vertical one.
    auto labelAt = [&](qreal s) -> std::optional<Bundle::Label> {
        const QPointF c = pointAt(s);
        const QPointF h0 = pointAt(s - width / 2), h1 = pointAt(s + width / 2);
        if (std::abs(h0.y() - c.y()) < 0.01 && std::abs(h1.y() - c.y()) < 0.01)
            return Bundle::Label{c, false};
        const QPointF v0 = pointAt(s - kLabelHeight / 2 - 2), v1 = pointAt(s + kLabelHeight / 2 + 2);
        if (std::abs(v0.x() - c.x()) < 0.01 && std::abs(v1.x() - c.x()) < 0.01)
            return Bundle::Label{c, true};
        return std::nullopt;
    };
    auto clear = [&](const QRectF &r) {
        return !bundles.intersects(r)
               && std::none_of(taken.begin(), taken.end(), [&](const QRectF &t) { return t.intersects(r); });
    };
    constexpr qreal kStep = 4;
    for (const qreal s0 : wanted) {
        std::optional<Bundle::Label> chosen;
        const int tries = int(length / kStep);
        for (int k = 0; k <= 2 * tries && !chosen; ++k) {
            // Nearest first, alternately further along and further back.
            const qreal s = s0 + (k % 2 ? 1 : -1) * kStep * ((k + 1) / 2);
            if (s < b.gatherA || s > length - b.gatherB)
                continue;
            if (const auto label = labelAt(s); label && clear(labelRect(b, *label, width)))
                chosen = label;
        }
        if (!chosen) // nowhere clear: where it would go alone
            chosen = labelAt(s0).value_or(Bundle::Label{pointAt(s0), false});
        taken.push_back(labelRect(b, *chosen, width));
        b.labels.push_back(*chosen);
    }
}

QRectF CableItem::labelRect(const Bundle &b, const Bundle::Label &label, qreal width) const
{
    const qreal off = b.radius + (m_cable.shielded() ? kShieldMargin : 3);
    if (label.beside)
        return QRectF(label.at.x() + off, label.at.y() - kLabelHeight / 2, width, kLabelHeight);
    return QRectF(label.at.x() - width / 2, label.at.y() - off - kLabelHeight, width, kLabelHeight);
}

int CableItem::crossings(const Bundle &a, const Bundle &b)
{
    struct Leg
    {
        qreal at, from, to; // y (level) or x (run), and the range it spans
    };
    auto span = [](qreal at, qreal u, qreal v) { return Leg{at, std::min(u, v), std::max(u, v)}; };
    auto levels = [&](const Bundle &x) {
        return std::array{span(x.startA.y(), x.startA.x(), x.run), span(x.startB.y(), x.startB.x(), x.run)};
    };
    auto run = [&](const Bundle &x) { return span(x.run, x.startA.y(), x.startB.y()); };
    // A level leg and a run cross where each passes through the other, not at an end.
    auto cross = [](const Leg &level, const Leg &vertical) {
        constexpr qreal e = 0.5;
        return vertical.at > level.from + e && vertical.at < level.to - e && level.at > vertical.from + e
               && level.at < vertical.to - e;
    };
    int count = 0;
    for (const Leg &level : levels(a))
        count += cross(level, run(b));
    for (const Leg &level : levels(b))
        count += cross(level, run(a));
    return count;
}

std::vector<QRectF> CableItem::labelRects() const
{
    std::vector<QRectF> rects;
    if (!m_bundle)
        return rects;
    const qreal width = QFontMetricsF(cableFont()).horizontalAdvance(text()) + 4;
    for (const Bundle::Label &label : m_bundle->labels)
        rects.push_back(labelRect(*m_bundle, label, width));
    return rects;
}

void CableItem::followOne(const WireItem *conductor, const WireItem *shield)
{
    prepareGeometryChange();
    m_bundle.reset();
    m_tags.clear();
    m_tube = QPainterPath();
    m_shieldLinks.clear();
    const auto drawn = [](const WireItem *w) { return w && w->isVisible() && !w->isOffSheet(); };
    if (!drawn(conductor)) {
        if (conductor && conductor->isVisible()) { // to another sheet: named on its lead
            const Anchor &a = conductor->anchorA();
            m_tags.push_back(a.point + QPointF((a.direction == 0 ? 1 : a.direction) * kTagOffset, 0));
        }
        updateShape();
        return;
    }
    // The tube: the route less a bit at each end, where the center comes out.
    constexpr qreal kStep = 3;
    const QPainterPath &route = conductor->path();
    const qreal length = route.length();
    const qreal inset = std::min(30.0, length / 4);
    const int steps = std::max(1, int((length - 2 * inset) / kStep));
    qreal longest = -1;
    std::optional<QPointF> levelFrom;
    QPointF previous;
    for (int i = 0; i <= steps; ++i) {
        const QPointF p = route.pointAtPercent(route.percentAtLength(inset + (length - 2 * inset) * i / steps));
        if (i == 0) {
            m_tube.moveTo(p);
            m_tubeLabel = p;
        } else {
            m_tube.lineTo(p);
            // Label over the middle of the longest level stretch.
            if (std::abs(p.y() - previous.y()) > 0.01)
                levelFrom.reset();
            else if (!levelFrom)
                levelFrom = previous;
            if (levelFrom && std::abs(p.x() - levelFrom->x()) > longest) {
                longest = std::abs(p.x() - levelFrom->x());
                m_tubeLabel = (p + *levelFrom) / 2;
            }
        }
        previous = p;
    }
    if (drawn(shield)) {
        m_shieldColor = shield->wire().baseColor;
        // Which shield end goes with which end of the tube: the shorter way round.
        const QPointF start = m_tube.elementAt(0), end = m_tube.elementAt(m_tube.elementCount() - 1);
        const QPointF a = shield->anchorA().point, b = shield->anchorB().point;
        const auto far = [](const QPointF &p, const QPointF &q) { return QLineF(p, q).length(); };
        const bool straight = far(a, start) + far(b, end) <= far(a, end) + far(b, start);
        for (const bool atEnd : {false, true}) {
            const Anchor &anchor = atEnd == straight ? shield->anchorB() : shield->anchorA();
            const QPointF from = anchor.point + QPointF(anchor.direction * kShieldLead, 0);
            // Onto the tube's side a little in from its end.
            const QPointF at = m_tube.pointAtPercent(
                m_tube.percentAtLength(atEnd ? std::max(0.0, m_tube.length() - 8) : std::min(8.0, m_tube.length())));
            const qreal side = from.y() < at.y() ? -kTubeRadius : kTubeRadius;
            QPainterPath link(from);
            link.lineTo(at.x(), from.y());
            link.lineTo(at.x(), at.y() + side);
            m_shieldLinks.push_back(link);
        }
    }
    updateShape();
}

QRectF CableItem::tagRect(const QPointF &at) const
{
    const qreal width = QFontMetricsF(cableFont()).horizontalAdvance(text()) + 8;
    return QRectF(at.x() - width / 2, at.y() - 7 - kLabelHeight, width, kLabelHeight);
}

void CableItem::updateShape()
{
    m_shape = QPainterPath();
    if (m_bundle) {
        QPainterPathStroker stroker;
        stroker.setWidth(2 * (m_bundle->radius + kShieldMargin));
        m_shape = stroker.createStroke(m_bundle->path);
        for (const QRectF &r : labelRects())
            m_shape.addRect(r);
    }
    for (const QPointF &tag : m_tags)
        m_shape.addRect(tagRect(tag));
    if (!m_tube.isEmpty()) {
        // The tube's wall and the links; inside it the wire is under the mouse.
        QPainterPathStroker outer, inner, link;
        outer.setWidth(2 * (kTubeRadius + 3));
        outer.setCapStyle(Qt::FlatCap);
        inner.setWidth(2 * (kTubeRadius - 3));
        inner.setCapStyle(Qt::FlatCap);
        link.setWidth(8);
        m_shape = outer.createStroke(m_tube).simplified().subtracted(inner.createStroke(m_tube).simplified());
        for (const QPainterPath &path : m_shieldLinks)
            m_shape.addPath(link.createStroke(path));
        m_shape.addRect(tagRect(m_tubeLabel));
    }
    m_shape.setFillRule(Qt::WindingFill);
    // #43: nothing drawn (its wires are on other sheets): hidden, or an empty box at the origin
    // would count when fitting this sheet, and be selected and deleted from it unseen.
    setVisible(!m_shape.isEmpty());
    if (m_shape.isEmpty()) {
        m_bounds = QRectF();
        return;
    }
    m_bounds = m_shape.boundingRect().adjusted(-4, -4, 4, 4);
    if (m_bundle) {
        // Strands spread out to the leads beyond the stroke.
        for (const TwistStrand &strand : m_bundle->strands) {
            m_bounds = m_bounds.united(QPolygonF(QList<QPointF>(strand.points.begin(), strand.points.end()))
                                           .boundingRect()
                                           .adjusted(-6, -6, 6, 6));
        }
    }
}

QRectF CableItem::boundingRect() const
{
    return m_bounds;
}

QPainterPath CableItem::shape() const
{
    return m_shape;
}

void CableItem::setRelatedWires(bool active, const QSet<QString> &wireIds)
{
    if (m_highlightActive == active && m_relatedWires == wireIds)
        return;
    m_highlightActive = active;
    m_relatedWires = wireIds;
    update();
}

void CableItem::paint(QPainter *painter, const QStyleOptionGraphicsItem *, QWidget *)
{
    const QPalette pal = paletteOf(this);
    const QColor ink = isSelected() ? pal.color(QPalette::Highlight) : pal.color(QPalette::Text);
    const QColor outline = mix(pal.color(QPalette::Text), pal.color(QPalette::Base), 0.5);
    const QColor gap = canvasBackgroundColor(pal);
    painter->setRenderHint(QPainter::Antialiasing);
    painter->setFont(cableFont());
    if (m_bundle) {
        const Bundle &b = *m_bundle;
        if (isSelected()) {
            painter->setPen(QPen(pal.color(QPalette::Highlight), 2 * b.radius + WireItem::kPenWidth + 5,
                                 Qt::SolidLine, Qt::FlatCap, Qt::RoundJoin));
            painter->setBrush(Qt::NoBrush);
            painter->drawPath(b.path);
        }
        drawTwist(b.strands, [&](size_t i, const QPolygonF &run) {
            const Lane &lane = b.lanes[i];
            QColor color = wireColor(lane.baseColor);
            if (!color.isValid())
                color = mix(pal.color(QPalette::Text), pal.color(QPalette::Base), 0.4);
            painter->save();
            if (lane.factory)
                painter->setOpacity(0.6);
            // Highlight mode: a conductor outside the highlighted circuits fades like a wire
            // (SchematicScene::applyHighlight's dimmed opacity).
            if (isWireDimmed(lane.wireId))
                painter->setOpacity(painter->opacity() * 0.18);
            // A gap around each run: where it crosses over another, that one breaks.
            if (m_cable.twisted) {
                painter->setPen(QPen(gap, WireItem::kPenWidth + 3.5, Qt::SolidLine, Qt::FlatCap, Qt::RoundJoin));
                painter->drawPolyline(run);
            }
            painter->setPen(QPen(outline, WireItem::kPenWidth + 1.5, Qt::SolidLine, Qt::FlatCap, Qt::RoundJoin));
            painter->drawPolyline(run);
            painter->setPen(QPen(color, WireItem::kPenWidth, Qt::SolidLine, Qt::FlatCap, Qt::RoundJoin));
            painter->drawPolyline(run);
            const QColor stripe = wireColor(lane.stripeColor);
            if (stripe.isValid()) {
                painter->setPen(QPen(stripe, WireItem::kPenWidth * 0.4, Qt::SolidLine, Qt::FlatCap, Qt::RoundJoin));
                painter->drawPolyline(run);
            }
            painter->restore();
        });
        if (m_cable.shielded()) {
            // The shield wraps the bundle.
            QPainterPathStroker stroker;
            stroker.setWidth(2 * (b.radius + kShieldMargin));
            stroker.setCapStyle(Qt::FlatCap);
            stroker.setJoinStyle(Qt::RoundJoin);
            painter->setPen(QPen(ink, 1.4, Qt::DashLine));
            painter->setBrush(Qt::NoBrush);
            painter->drawPath(stroker.createStroke(b.path).simplified());
        }
        painter->setPen(ink);
        for (const QRectF &r : labelRects())
            painter->drawText(r, Qt::AlignHCenter | Qt::AlignBottom, text());
    }
    if (!m_tube.isEmpty()) {
        QPainterPathStroker stroker;
        stroker.setWidth(2 * kTubeRadius);
        stroker.setCapStyle(Qt::FlatCap);
        stroker.setJoinStyle(Qt::RoundJoin);
        const QPainterPath wall = stroker.createStroke(m_tube).simplified();
        painter->setBrush(Qt::NoBrush);
        if (isSelected()) {
            painter->setPen(QPen(ink, 4));
            painter->drawPath(wall);
        }
        // A coax's jacket is drawn whole, a shield put over a wire dashed.
        painter->setPen(QPen(ink, 1.4, m_cable.coax ? Qt::SolidLine : Qt::DashLine));
        painter->drawPath(wall);
        QColor color = wireColor(m_shieldColor);
        if (!color.isValid())
            color = mix(pal.color(QPalette::Text), pal.color(QPalette::Base), 0.4);
        painter->setPen(QPen(isSelected() ? ink : color, WireItem::kPenWidth, Qt::CustomDashLine, Qt::FlatCap, Qt::MiterJoin));
        QPen dotted = painter->pen();
        dotted.setDashPattern({1, 1});
        painter->setPen(dotted);
        for (const QPainterPath &link : m_shieldLinks)
            painter->drawPath(link);
        painter->setPen(ink);
        painter->drawText(tagRect(m_tubeLabel), Qt::AlignCenter, text());
    }
    for (const QPointF &tag : m_tags) {
        const QRectF r = tagRect(tag);
        painter->setPen(QPen(ink, 1.2, m_cable.shielded() ? Qt::DashLine : Qt::SolidLine));
        painter->setBrush(pal.color(QPalette::Base));
        painter->drawRoundedRect(r, 3, 3);
        painter->setPen(ink);
        painter->drawText(r, Qt::AlignCenter, text());
    }
}

} // namespace tbh::app
