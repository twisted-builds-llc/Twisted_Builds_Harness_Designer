// SPDX-License-Identifier: GPL-3.0-or-later
#include "schematic/SchematicScene.h"

#include "PartWarnings.h"
#include "SelectionModel.h"
#include "model/Queries.h"
#include "ui/CanvasView.h"

#include <QGraphicsSceneHelpEvent>
#include <QTimer>
#include <QToolTip>
#include <QPainter>
#include <QPalette>

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>

namespace tbh::app {

SchematicScene::SchematicScene(HarnessModel *model, SelectionModel *selection, QObject *parent)
    : QGraphicsScene(parent)
    , m_model(model)
    , m_selection(selection)
{
    // Unbounded-feeling canvas; grows with items.
    setSceneRect(-5000, -5000, 10000, 10000);
    setItemIndexMethod(QGraphicsScene::BspTreeIndex);

    connect(model, &HarnessModel::harnessReset, this, &SchematicScene::rebuild);
    connect(model, &HarnessModel::entityAdded, this, &SchematicScene::onAdded);
    connect(model, &HarnessModel::entityChanged, this, &SchematicScene::onChanged);
    connect(model, &HarnessModel::entityRemoved, this, &SchematicScene::onRemoved);
    connect(model, &HarnessModel::placementChanged, this, &SchematicScene::onPlacementChanged);
    connect(model, &HarnessModel::sheetsChanged, this, &SchematicScene::onSheetsChanged);
    connect(model, &HarnessModel::harnessReset, this, &SchematicScene::scheduleConnectionLists);
    connect(model, &HarnessModel::entityAdded, this, &SchematicScene::scheduleConnectionLists);
    connect(model, &HarnessModel::entityChanged, this, &SchematicScene::scheduleConnectionLists);
    connect(model, &HarnessModel::entityRemoved, this, &SchematicScene::scheduleConnectionLists);
    connect(model, &HarnessModel::placementChanged, this, &SchematicScene::scheduleConnectionLists);
    connect(model, &HarnessModel::sheetsChanged, this, &SchematicScene::scheduleConnectionLists);
    connect(this, &QGraphicsScene::selectionChanged, this, &SchematicScene::syncSelectionToModel);
    connect(selection, &SelectionModel::selectionChanged, this, &SchematicScene::syncSelectionFromModel);
    rebuild();
}

SchematicScene::~SchematicScene()
{
    // Deleting selected items emits selectionChanged; this object must not receive it
    // once its own destructor has run.
    const QSignalBlocker blocker(this);
    clear();
}

QPointF SchematicScene::snapped(const QPointF &point)
{
    return snapToCanvasGrid(point);
}

PlacedItem *SchematicScene::placedItem(const QString &key) const
{
    if (auto *c = m_connectors.value(key))
        return c;
    if (auto *s = m_splices.value(key))
        return s;
    return m_freeEnds.value(key);
}

namespace {

// Room kept between a wire and a connector box: less than the pin leads (14), whose tips
// the wires start from.
constexpr qreal kObstacleMargin = 6;

// Detoured wires keep a little further from boxes other than their own ends, one lane per
// pin (kLaneCount lanes kLaneStep apart), so wires going around a box side by side do not
// lie on one line.
constexpr qreal kLaneStep = 4;
constexpr int kLaneCount = 6;

QRectF obstacleRect(const ConnectorItem *item, qreal margin = kObstacleMargin)
{
    if (!item || !item->isVisible())
        return {};
    return item->mapRectToScene(item->bodyRect()).adjusted(-margin, -margin, margin, margin);
}

} // namespace

void SchematicScene::rebuild()
{
    m_building = true;
    {
        const QSignalBlocker blocker(this);
        clear();
    }
    m_connectors.clear();
    m_splices.clear();
    m_wires.clear();
    m_freeEnds.clear();
    m_notes.clear();
    m_cables.clear();
    m_cablesByWire.clear();
    m_wiresByItem.clear();
    m_autoPlaced.clear();

    const Harness &h = m_model->harness();
    const QString previousSheet = m_sheet;
    m_sheet = h.schematic.resolvedSheetId(m_sheet);
    for (const Connector &c : h.connectors)
        addConnector(c);
    for (const Splice &s : h.splices)
        addSplice(s);
    for (const FreeEnd &f : h.freeEnds)
        addFreeEnd(f);
    for (const Wire &w : h.wires)
        addWire(w);
    for (const Note &n : h.notes)
        addNote(n);
    for (const Cable &c : h.cables)
        addCable(c);
    m_building = false;
    recordObstacles();
    for (const Wire &w : h.wires)
        routeWire(w.id);
    updateCables();
    applyShieldWires();
    syncSelectionFromModel();
    if (m_sheet != previousSheet)
        emit currentSheetChanged(m_sheet);
}

QString SchematicScene::sheetOf(const QString &key) const
{
    return m_model->harness().schematic.sheetOf(key);
}

bool SchematicScene::isEndOnCurrentSheet(const Wire &wire, bool endB) const
{
    const WireSheets sheets = wireSheets(m_model->harness(), wire);
    return sheets.drawnOn(m_sheet) || (endB ? sheets.tagSheetB : sheets.tagSheetA) == m_sheet;
}

bool SchematicScene::isOnCurrentSheet(const QString &key) const
{
    return m_model->harness().schematic.isOnSheet(key, m_sheet);
}

void SchematicScene::setCurrentSheet(const QString &sheetId)
{
    const QString resolved = m_model->harness().schematic.resolvedSheetId(sheetId);
    if (resolved == m_sheet)
        return;
    m_sheet = resolved;
    applySheet();
    emit currentSheetChanged(m_sheet);
}

void SchematicScene::onSheetsChanged()
{
    const QString resolved = m_model->harness().schematic.resolvedSheetId(m_sheet);
    const bool changed = resolved != m_sheet;
    m_sheet = resolved;
    applySheet(); // also refreshes the sheet names in off-sheet tags
    if (changed)
        emit currentSheetChanged(m_sheet);
}

void SchematicScene::setAllPinsShown(bool on)
{
    if (on == m_allPins)
        return;
    m_allPins = on;
    applySheet();
}

void SchematicScene::makeRoomForAllPins()
{
    // Notes are placed once (not per sheet): back where they are saved first.
    for (NoteItem *note : std::as_const(m_notes))
        note->setPos(note->note().position);
    if (!m_allPins)
        return;
    // How much each connector on this sheet grew from its saved (collapsed / limited) size,
    // and where its saved bottom edge was.
    struct Growth {
        qreal bottom;
        qreal delta;
        const ConnectorItem *item;
    };
    std::vector<Growth> growths;
    for (ConnectorItem *item : std::as_const(m_connectors)) {
        const SchematicPlacement *p = m_model->placement(item->placementKey());
        if (!item->isVisible() || !p || (!p->collapsed && p->maxVisibleRows <= 0))
            continue;
        const qreal full = item->sceneBoundingRect().height();
        item->setDisplay(p->collapsed, p->maxVisibleRows);
        const QRectF saved = item->sceneBoundingRect();
        item->setDisplay(false, 0);
        if (full > saved.height())
            growths.push_back({saved.bottom(), full - saved.height(), item});
    }
    // Like inserting space below each one: everything that starts below its saved bottom
    // moves down by its growth, lowest first, so the layout keeps its order and nothing that
    // was clear of it comes to overlap it.
    std::sort(growths.begin(), growths.end(), [](const Growth &a, const Growth &b) { return a.bottom > b.bottom; });
    QList<QGraphicsItem *> movable;
    for (ConnectorItem *item : std::as_const(m_connectors))
        movable << item;
    for (SpliceItem *item : std::as_const(m_splices))
        movable << item;
    for (FreeEndItem *item : std::as_const(m_freeEnds))
        movable << item;
    for (NoteItem *item : std::as_const(m_notes))
        movable << item;
    for (const Growth &g : growths) {
        for (QGraphicsItem *item : std::as_const(movable)) {
            if (item != g.item && item->isVisible() && item->sceneBoundingRect().top() >= g.bottom - 0.5)
                item->moveBy(0, g.delta);
        }
    }
}

void SchematicScene::applySheet()
{
    // Items shown on several sheets sit at their position on this one.
    auto apply = [this](PlacedItem *item) { applyPlacement(item); };
    std::for_each(m_connectors.cbegin(), m_connectors.cend(), apply);
    std::for_each(m_splices.cbegin(), m_splices.cend(), apply);
    std::for_each(m_freeEnds.cbegin(), m_freeEnds.cend(), apply);
    for (NoteItem *note : std::as_const(m_notes))
        applyNoteSheet(note);
    {
        const bool wasBuilding = m_building;
        m_building = true; // the wires are routed below, once
        makeRoomForAllPins();
        m_building = wasBuilding;
    }
    recordObstacles();
    for (const Wire &w : m_model->harness().wires)
        updateWire(w.id);
    if (m_connectionLists)
        refreshConnectionLists(); // now, not scheduled: printing draws each sheet right after
}

void SchematicScene::applyNoteSheet(NoteItem *item)
{
    item->setVisible(m_model->harness().schematic.resolvedSheetId(item->note().sheetId) == m_sheet);
}

void SchematicScene::setPartWarnings(PartWarnings *warnings)
{
    if (m_partWarnings)
        disconnect(m_partWarnings, nullptr, this, nullptr);
    m_partWarnings = warnings;
    if (warnings)
        connect(warnings, &PartWarnings::changed, this, qOverload<>(&SchematicScene::applyPartWarnings));
    applyPartWarnings();
}

void SchematicScene::applyPartWarnings()
{
    for (ConnectorItem *item : std::as_const(m_connectors))
        applyPartWarnings(item);
    for (FreeEndItem *item : std::as_const(m_freeEnds))
        applyPartWarnings(item);
    for (SpliceItem *item : std::as_const(m_splices))
        applyPartWarnings(item);
}

void SchematicScene::applyPartWarnings(ConnectorItem *item)
{
    QHash<QString, QString> byPin;
    if (m_partWarnings) {
        for (const Pin &pin : item->connector().pins) {
            const QStringList messages = m_partWarnings->pinMessages(item->id(), pin.id);
            if (!messages.isEmpty())
                byPin.insert(pin.id, messages.join(u'\n'));
        }
    }
    item->setPartWarnings(byPin);
}

void SchematicScene::applyPartWarnings(FreeEndItem *item)
{
    item->setPartWarning(m_partWarnings ? m_partWarnings->itemMessages(item->id()).join(u'\n') : QString());
}

void SchematicScene::applyPartWarnings(SpliceItem *item)
{
    item->setPartWarning(m_partWarnings ? m_partWarnings->itemMessages(item->id()).join(u'\n') : QString());
}

QString SchematicScene::partWarningAt(const QPointF &scenePos) const
{
    for (QGraphicsItem *g : items(scenePos)) {
        if (!g->isVisible())
            continue;
        if (g->type() == ConnectorItemType) {
            auto *c = static_cast<ConnectorItem *>(g);
            const QPointF p = c->mapFromScene(scenePos);
            if (c->hasPartWarnings() && c->headerWarningRect().contains(p)) {
                QStringList all;
                for (int row = 0; row < c->rowCount(); ++row)
                    if (const QString m = c->partWarning(row); !m.isEmpty())
                        all << m;
                return all.join(u'\n');
            }
            const ConnectorItem::Hit hit = c->hitTest(p);
            // Anywhere on a marked row: the mark is small.
            return hit.row >= 0 ? c->partWarning(hit.row) : QString();
        }
        if (g->type() == FreeEndItemType)
            return static_cast<FreeEndItem *>(g)->partWarning();
        if (g->type() == SpliceItemType)
            return static_cast<SpliceItem *>(g)->partWarning();
    }
    return {};
}

void SchematicScene::setConnectionListsShown(bool on)
{
    if (on == m_connectionLists)
        return;
    m_connectionLists = on;
    refreshConnectionLists();
}

void SchematicScene::scheduleConnectionLists()
{
    if (!m_connectionLists || m_listsPending)
        return;
    m_listsPending = true;
    QTimer::singleShot(0, this, [this] {
        m_listsPending = false;
        refreshConnectionLists();
    });
}

void SchematicScene::refreshConnectionLists()
{
    const Harness &h = model()->harness();
    std::vector<QRectF> placed; // the lists so far, on this sheet
    auto apply = [&](PlacedItem *item, const WireEnd &end, bool always) {
        ConnectionListItem *list = nullptr;
        for (QGraphicsItem *child : item->childItems()) {
            if (child->type() == ConnectionListItemType)
                list = static_cast<ConnectionListItem *>(child);
        }
        QStringList lines;
        if (m_connectionLists)
            lines = connectionPointLines(h, end);
        if (!always && lines.size() < 2)
            lines.clear(); // the wire drawn there says it all
        if (!list && !lines.isEmpty())
            list = new ConnectionListItem(item);
        if (!list)
            return;
        const QSizeF size = ConnectionListItem::sizeOf(lines);
        const QPointF spot = lines.isEmpty() ? QPointF() : clearListSpot(item, size, placed);
        list->setLines(lines, spot);
        if (!lines.isEmpty() && item->isVisible())
            placed.push_back(QRectF(item->pos() + spot, size));
    };
    // In harness order, so the same drawing always gets the same spots.
    for (const Splice &s : h.splices) {
        if (SpliceItem *item = m_splices.value(s.id))
            apply(item, SpliceRef{s.id}, true);
    }
    for (const FreeEnd &f : h.freeEnds) {
        if (FreeEndItem *item = m_freeEnds.value(f.id))
            apply(item, FreeEndRef{f.id}, false);
    }
}

QPointF SchematicScene::clearListSpot(const PlacedItem *item, const QSizeF &size,
                                      const std::vector<QRectF> &placed) const
{
    const QRectF own = item->boundingRect();
    const qreal w = size.width(), h = size.height();
    const qreal side = 30; // clear of the short lead on each side of the symbol
    const QPointF below(-w / 2, own.bottom());
    if (!item->isVisible())
        return below;
    // Best first; each keeps next to its symbol, so it is plain whose list it is.
    const qreal past = 62; // clear of a wide label above the symbol
    const std::array<QPointF, 12> spots{below,
                                        QPointF(-side, own.bottom()),
                                        QPointF(side - w, own.bottom()),
                                        QPointF(-w / 2, own.top() - h),
                                        QPointF(-side, own.top() - h),
                                        QPointF(side - w, own.top() - h),
                                        QPointF(side, 4),
                                        QPointF(-side - w, 4),
                                        QPointF(side, -4 - h),
                                        QPointF(-side - w, -4 - h),
                                        QPointF(past, -4 - h),
                                        QPointF(-past - w, -4 - h)};
    // What a spot covers, in square units of box, symbol or list; a wire counts as a strip.
    constexpr qreal kWireCost = 250, kSpotCost = 20, kTouchCost = 300;
    const QRectF label(-60, -30, 120, 16); // of a splice or free end, above its symbol
    std::vector<QRectF> solid = placed;
    solid.push_back(label.translated(item->pos()));
    std::vector<QPainterPath> lines;
    const QRectF reach = QRectF(-w - past, own.top() - h, 2 * (w + past), own.height() + 2 * h).translated(item->pos());
    for (const QGraphicsItem *g : items(reach, Qt::IntersectsItemBoundingRect)) {
        if (g == item || !g->isVisible())
            continue;
        switch (g->type()) {
        case ConnectorItemType:
            solid.push_back(g->sceneBoundingRect());
            break;
        case SpliceItemType:
        case FreeEndItemType:
            solid.push_back(g->mapToScene(g->shape()).boundingRect().united(label.translated(g->scenePos())));
            break;
        case WireItemType:
        case CableItemType:
            lines.push_back(g->mapToScene(g->shape()));
            break;
        default:
            break;
        }
    }
    QPointF best = below;
    qreal bestCost = std::numeric_limits<qreal>::max();
    for (size_t i = 0; i < spots.size(); ++i) {
        const QRectF rect = QRectF(spots[i], size).translated(item->pos());
        qreal cost = kSpotCost * qreal(i);
        for (const QRectF &r : solid) {
            const QRectF over = r.intersected(rect);
            cost += over.isEmpty() ? 0 : kTouchCost + over.width() * over.height();
        }
        for (const QPainterPath &path : lines)
            cost += path.intersects(rect) ? kWireCost : 0;
        if (cost < bestCost) {
            bestCost = cost;
            best = spots[i];
        }
    }
    return best;
}

QString SchematicScene::connectionsToolTipAt(const QPointF &scenePos) const
{
    for (QGraphicsItem *g : items(scenePos)) {
        if (!g->isVisible())
            continue;
        std::optional<WireEnd> end;
        if (g->type() == SpliceItemType)
            end = SpliceRef{static_cast<SpliceItem *>(g)->id()};
        else if (g->type() == FreeEndItemType)
            end = FreeEndRef{static_cast<FreeEndItem *>(g)->id()};
        if (!end)
            continue;
        const Harness &h = model()->harness();
        const QStringList lines = connectionPointLines(h, *end);
        return lines.isEmpty() ? QString() : describeWireEnd(h, *end) + u'\n' + lines.join(u'\n');
    }
    return {};
}

void SchematicScene::helpEvent(QGraphicsSceneHelpEvent *event)
{
    QStringList parts;
    for (const QString &part : {partWarningAt(event->scenePos()), connectionsToolTipAt(event->scenePos())}) {
        if (!part.isEmpty())
            parts << part;
    }
    const QString text = parts.join(QStringLiteral("\n\n"));
    if (text.isEmpty()) {
        QGraphicsScene::helpEvent(event);
        return;
    }
    QToolTip::showText(event->screenPos(), text, event->widget());
    event->accept();
}

void SchematicScene::addConnector(const Connector &connector)
{
    auto *item = new ConnectorItem(connector);
    item->setSearchText(m_search);
    applyPartWarnings(item);
    addItem(item);
    m_connectors.insert(connector.id, item);
    applyPlacement(item);
}

void SchematicScene::addNote(const Note &note)
{
    if (note.canvas != NoteCanvas::Schematic)
        return;
    auto *item = new NoteItem(note, [this](const QPointF &p) { return m_snap ? snapped(p) : p; });
    addItem(item);
    m_notes.insert(note.id, item);
    applyNoteSheet(item);
}

void SchematicScene::addSplice(const Splice &splice)
{
    auto *item = new SpliceItem(splice);
    applyPartWarnings(item);
    addItem(item);
    m_splices.insert(splice.id, item);
    applyPlacement(item);
}

void SchematicScene::addFreeEnd(const FreeEnd &end)
{
    auto *item = new FreeEndItem(end);
    applyPartWarnings(item);
    addItem(item);
    m_freeEnds.insert(end.id, item);
    applyPlacement(item);
}

void SchematicScene::addWire(const Wire &wire)
{
    auto *item = new WireItem(wire);
    addItem(item);
    m_wires.insert(wire.id, item);
    indexWire(wire);
    if (!m_building)
        updateWire(wire.id);
}

void SchematicScene::addCable(const Cable &cable)
{
    auto *item = new CableItem(cable);
    addItem(item);
    m_cables.insert(cable.id, item);
    for (const QString &id : cable.wireIds)
        m_cablesByWire.insert(id, cable.id);
    if (!m_building)
        updateCable(cable.id);
}

void SchematicScene::removeCable(const QString &id)
{
    const std::vector<QString> wireIds = m_cables.contains(id) ? m_cables.value(id)->cable().wireIds
                                                               : std::vector<QString>{};
    delete m_cables.take(id);
    for (auto it = m_cablesByWire.begin(); it != m_cablesByWire.end();) {
        if (it.value() == id)
            it = m_cablesByWire.erase(it);
        else
            ++it;
    }
    // Drawn whole again unless another cable bundles them.
    for (const QString &wireId : wireIds) {
        if (WireItem *wire = m_wires.value(wireId))
            wire->setLeadsOnly(isBundled(wireId) ? CableItem::kLeadLength : 0);
    }
    updateCables(); // the cables after it may move back
}

void SchematicScene::updateCable(const QString &cableId)
{
    if (m_cables.contains(cableId))
        updateCables();
}

void SchematicScene::layoutCable(const QString &cableId, const std::vector<const CableItem *> &laidOut)
{
    CableItem *item = m_cables.value(cableId);
    if (!item)
        return;
    if (item->cable().singleConductor()) {
        const QString wireId = item->cable().wireIds.front();
        WireItem *shield = m_wires.value(item->cable().shieldWireId);
        item->followOne(m_wires.value(wireId), shield);
        if (WireItem *wire = m_wires.value(wireId)) // drawn whole, unless in a bundle too
            wire->setLeadsOnly(isBundled(wireId) ? CableItem::kLeadLength : 0);
        if (shield)
            shield->setLeadsOnly(item->shieldLinks().empty() ? 0 : CableItem::kShieldLead);
        return;
    }
    std::vector<const WireItem *> conductors;
    for (const QString &id : item->cable().wireIds)
        conductors.push_back(m_wires.value(id));
    std::vector<const WireItem *> others;
    for (auto it = m_wires.cbegin(); it != m_wires.cend(); ++it) {
        if (!m_cablesByWire.contains(it.key(), cableId))
            others.push_back(it.value());
    }
    item->follow(conductors, others, wireObstacles(), laidOut);
    // A cable draws its bundled conductors itself past their leads.
    for (const QString &id : item->cable().wireIds) {
        if (WireItem *wire = m_wires.value(id))
            wire->setLeadsOnly(isBundled(id) ? CableItem::kLeadLength : 0);
    }
}

bool SchematicScene::isBundled(const QString &wireId) const
{
    for (const QString &cableId : m_cablesByWire.values(wireId)) {
        const CableItem *cable = m_cables.value(cableId);
        if (!cable || !cable->bundle())
            continue;
        for (const CableItem::Lane &lane : cable->bundle()->lanes) {
            if (lane.wireId == wireId)
                return true;
        }
    }
    return false;
}

void SchematicScene::updateCables()
{
    if (m_building)
        return;
    std::vector<QString> order;
    for (const Cable &c : m_model->harness().cables) {
        if (m_cables.contains(c.id))
            order.push_back(c.id);
    }
    auto layOut = [this](const std::vector<QString> &ids) {
        std::vector<const CableItem *> laidOut;
        for (const QString &id : ids) {
            layoutCable(id, laidOut);
            laidOut.push_back(m_cables.value(id));
        }
    };
    // Crossings between bundles, and the first pair (in order) that cross.
    auto crossings = [this](const std::vector<QString> &ids, std::pair<size_t, size_t> *first) {
        int total = 0;
        for (size_t i = 0; i < ids.size(); ++i) {
            const CableItem *a = m_cables.value(ids[i]);
            for (size_t j = i + 1; a->bundle() && j < ids.size(); ++j) {
                const CableItem *b = m_cables.value(ids[j]);
                const int n = b->bundle() ? CableItem::crossings(*a->bundle(), *b->bundle()) : 0;
                if (n > 0 && first && total == 0)
                    *first = {i, j};
                total += n;
            }
        }
        return total;
    };
    layOut(order);
    // A cable laid out first takes the levels and run it likes best, which can leave a later
    // one no way round it (two pairs out of the same splices to places at different heights).
    // Where two cross, try the later one first; keep the order with fewer crossings.
    std::pair<size_t, size_t> pair;
    int total = crossings(order, &pair);
    for (int tries = 0; total > 0 && tries < 8; ++tries) {
        std::vector<QString> swapped = order;
        const QString later = swapped[pair.second];
        swapped.erase(swapped.begin() + qsizetype(pair.second));
        swapped.insert(swapped.begin() + qsizetype(pair.first), later);
        layOut(swapped);
        std::pair<size_t, size_t> next;
        const int swappedTotal = crossings(swapped, &next);
        if (swappedTotal >= total) {
            layOut(order);
            break;
        }
        order = swapped;
        total = swappedTotal;
        pair = next;
    }
}

void SchematicScene::applyShieldWires()
{
    QSet<QString> shields, tubes;
    for (const Cable &c : m_model->harness().cables) {
        if (c.shielded())
            shields.insert(c.shieldWireId);
        if (c.shielded() && c.singleConductor())
            tubes.insert(c.shieldWireId);
    }
    for (auto it = m_wires.cbegin(); it != m_wires.cend(); ++it) {
        it.value()->setShield(shields.contains(it.key()));
        // No longer the shield of a coax or shielded wire: drawn whole again.
        if (it.value()->leadsOnly() == CableItem::kShieldLead && !tubes.contains(it.key()))
            it.value()->setLeadsOnly(0);
    }
}

void SchematicScene::applyPlacement(PlacedItem *item)
{
    const bool wasBuilding = m_building;
    m_building = true; // wires are updated by the caller
    const Schematic &schematic = m_model->harness().schematic;
    if (const SchematicPlacement *p = m_model->placement(item->placementKey())) {
        item->setPos(schematic.positionOn(item->placementKey(), m_sheet).value_or(p->position));
        if (auto *connector = dynamic_cast<ConnectorItem *>(item)) {
            // Printed: every pin row, whatever the screen shows (setAllPinsShown()).
            connector->setDisplay(!m_allPins && p->collapsed, m_allPins ? 0 : p->maxVisibleRows);
            const QStringList *shown = p->shownPinsOn(m_sheet);
            connector->setShownPins(shown ? std::optional(*shown) : std::nullopt);
        }
    } else if (!m_autoPlaced.contains(item->placementKey())) {
        // Laid out once; switching sheets must not move it again.
        item->setPos(nextFreePosition(sheetOf(item->placementKey())));
        m_autoPlaced.insert(item->placementKey());
    }
    if (auto *connector = dynamic_cast<ConnectorItem *>(item); connector && !m_model->placement(item->placementKey()))
        connector->setShownPins(std::nullopt);
    item->setVisible(isOnCurrentSheet(item->placementKey()));
    m_building = wasBuilding;
}

QPointF SchematicScene::nextFreePosition(const QString &sheetId) const
{
    qreal right = 0;
    qreal top = 0;
    bool any = false;
    const Schematic &schematic = m_model->harness().schematic;
    // Scene rect the item has on `sheetId` (its item position is the one on the current sheet).
    auto rectOn = [&](const PlacedItem *item) -> std::optional<QRectF> {
        if (!schematic.isOnSheet(item->placementKey(), sheetId))
            return std::nullopt;
        const QPointF pos = schematic.positionOn(item->placementKey(), sheetId).value_or(item->pos());
        return item->boundingRect().translated(pos);
    };
    for (auto *c : m_connectors) {
        const auto rect = rectOn(c);
        if (!rect)
            continue;
        const QRectF r = *rect;
        right = any ? std::max(right, r.right()) : r.right();
        top = any ? std::min(top, r.top()) : r.top();
        any = true;
    }
    for (const auto &items : {QList<PlacedItem *>(m_splices.cbegin(), m_splices.cend()),
                              QList<PlacedItem *>(m_freeEnds.cbegin(), m_freeEnds.cend())}) {
        for (PlacedItem *item : items) {
            const auto rect = rectOn(item);
            if (!rect)
                continue;
            const QRectF r = *rect;
            right = any ? std::max(right, r.right()) : r.right();
            any = true;
        }
    }
    return any ? snapped(QPointF(right + 80, top)) : QPointF(0, 0);
}

QStringList SchematicScene::endKeys(const Wire &wire)
{
    QStringList keys;
    for (const WireEnd *end : {&wire.endA, &wire.endB}) {
        if (const auto *pin = std::get_if<PinRef>(end))
            keys << pin->connectorId;
        else if (const auto *splice = std::get_if<SpliceRef>(end))
            keys << splice->spliceId;
        else
            keys << std::get<FreeEndRef>(*end).freeEndId;
    }
    return keys;
}

void SchematicScene::indexWire(const Wire &wire)
{
    for (const QString &key : endKeys(wire)) {
        if (!m_wiresByItem.contains(key, wire.id))
            m_wiresByItem.insert(key, wire.id);
    }
}

void SchematicScene::unindexWire(const QString &wireId)
{
    for (auto it = m_wiresByItem.begin(); it != m_wiresByItem.end();) {
        if (it.value() == wireId)
            it = m_wiresByItem.erase(it);
        else
            ++it;
    }
}

QPointF SchematicScene::endReference(const WireEnd &end) const
{
    if (const auto *pin = std::get_if<PinRef>(&end)) {
        if (auto *item = m_connectors.value(pin->connectorId))
            return item->sceneBoundingRect().center();
    } else if (const auto *splice = std::get_if<SpliceRef>(&end)) {
        if (auto *item = m_splices.value(splice->spliceId))
            return item->scenePos();
    } else if (auto *item = m_freeEnds.value(std::get<FreeEndRef>(end).freeEndId)) {
        return item->scenePos();
    }
    return {};
}

Anchor SchematicScene::endAnchor(const Wire &wire, bool endB) const
{
    const WireEnd &end = endB ? wire.endB : wire.endA;
    const WireEnd &other = endB ? wire.endA : wire.endB;
    const WireLead lead = endB ? wire.leadB : wire.leadA;
    // The other end's position means nothing on another sheet: face right, towards the tag.
    const bool sameSheet = wireSheets(m_model->harness(), wire).drawnOn(m_sheet);
    const QPointF towards = sameSheet ? endReference(other) : endReference(end) + QPointF(1e5, 0);
    if (const auto *pin = std::get_if<PinRef>(&end)) {
        if (auto *item = m_connectors.value(pin->connectorId))
            return item->pinAnchor(item->rowOfPin(pin->pinId), towards, lead);
    } else if (const auto *splice = std::get_if<SpliceRef>(&end)) {
        if (auto *item = m_splices.value(splice->spliceId))
            return item->anchor(lead);
    } else if (auto *item = m_freeEnds.value(std::get<FreeEndRef>(end).freeEndId)) {
        return item->anchor(towards, lead);
    }
    return {};
}

std::optional<qreal> SchematicScene::freeRunX(const QString &wireId, qreal spacing, const QSet<QString> &ignore) const
{
    const WireItem *item = m_wires.value(wireId);
    if (!item || !item->isVisible() || spacing <= 0)
        return std::nullopt;
    const qreal start = item->runX();
    const auto mine = item->legsWithRunAt(start);
    if (!mine)
        return std::nullopt;
    qreal left = std::min((*mine)[0].p1().x(), (*mine)[2].p2().x());
    qreal right = std::max((*mine)[0].p1().x(), (*mine)[2].p2().x());
    // Both ends leave on the same side (connectors in line, #30): the run lies outside them, so
    // there is room further out.
    constexpr int kOuterLanes = 40;
    const Wire &wire = item->wire();
    const int directionA = endAnchor(wire, false).direction;
    if (directionA != 0 && directionA == endAnchor(wire, true).direction)
        (directionA > 0 ? right : left) = start + directionA * kOuterLanes * spacing;
    const qreal top = std::min((*mine)[1].p1().y(), (*mine)[1].p2().y());
    const qreal bottom = std::max((*mine)[1].p1().y(), (*mine)[1].p2().y());
    std::vector<std::array<QLineF, 3>> others;
    for (const WireItem *other : m_wires)
        if (other != item && other->isVisible() && !ignore.contains(other->id()))
            if (const auto legs = other->legsWithRunAt(other->runX()))
                others.push_back(*legs);
    // By value: std::minmax of temporaries would return dangling references.
    auto span = [](const QLineF &l, bool vertical) -> std::pair<qreal, qreal> {
        const qreal a = vertical ? l.p1().y() : l.p1().x();
        const qreal b = vertical ? l.p2().y() : l.p2().x();
        return {std::min(a, b), std::max(a, b)};
    };
    // A run at x lies on another's run: closer than `spacing` beside it, level with it. Runs
    // that only meet end to end count too (#15: A1-B2 then A2-B3 on one x read as one line).
    auto blocked = [&](qreal x) {
        return std::any_of(others.begin(), others.end(), [&](const std::array<QLineF, 3> &o) {
            const auto [t, b] = span(o[1], true);
            return std::abs(o[1].p1().x() - x) < spacing - 1e-6 && b >= top - 1e-6 && t <= bottom + 1e-6;
        });
    };
    // Crossings of a horizontal leg with a vertical one, strictly inside both.
    auto crosses = [&](const QLineF &h, const QLineF &v) {
        const auto [x1, x2] = span(h, false);
        const auto [y1, y2] = span(v, true);
        const qreal x = v.p1().x(), y = h.p1().y();
        return x > x1 + 1e-6 && x < x2 - 1e-6 && y > y1 + 1e-6 && y < y2 - 1e-6;
    };
    // A horizontal leg drawn along another wire's (worse than a crossing: they read as one
    // line). Not where both leave the same pin or lead, which no lane can change.
    auto overlaps = [&](const QLineF &a, const QLineF &b, const QPointF &endA, const QPointF &endB) {
        const auto [a1, a2] = span(a, false);
        const auto [b1, b2] = span(b, false);
        return std::abs(a.p1().y() - b.p1().y()) < 1e-6 && std::min(a2, b2) - std::max(a1, b1) > 1e-6
               && QLineF(endA, endB).length() > 1e-6;
    };
    constexpr int kOverlapCost = 100;
    auto crossings = [&](qreal x) {
        const auto legs = *item->legsWithRunAt(x);
        int count = 0;
        for (const auto &o : others) {
            count += int(crosses(legs[0], o[1])) + int(crosses(legs[2], o[1])) + int(crosses(o[0], legs[1]))
                     + int(crosses(o[2], legs[1]));
            for (int mine : {0, 2})
                for (int theirs : {0, 2})
                    if (overlaps(legs[mine], o[theirs], mine ? legs[2].p2() : legs[0].p1(),
                                 theirs ? o[2].p2() : o[0].p1()))
                        count += kOverlapCost;
        }
        return count;
    };
    const bool startBlocked = blocked(start);
    const int startCrossings = startBlocked ? 0 : crossings(start);
    if (!startBlocked && startCrossings < kOverlapCost)
        return std::nullopt;
    // Of the clear lanes between its ends: the fewest crossings, then the nearest (right
    // first on a tie).
    std::optional<qreal> best;
    int bestCrossings = 0;
    for (int step = 1; start - step * spacing >= left || start + step * spacing <= right; ++step) {
        for (qreal x : {start + step * spacing, start - step * spacing}) {
            if (x < left || x > right || blocked(x))
                continue;
            const int count = crossings(x);
            if (!best || count < bestCrossings) {
                best = x;
                bestCrossings = count;
            }
        }
        if (best && bestCrossings == 0)
            break;
    }
    if (best && !startBlocked && bestCrossings >= startCrossings)
        return std::nullopt; // no lane is better than where it is
    return best; // none: no room between its ends, as drawn
}

void SchematicScene::updateWire(const QString &wireId)
{
    routeWire(wireId);
    updateCables();
}

void SchematicScene::routeWire(const QString &wireId)
{
    WireItem *item = m_wires.value(wireId);
    const Wire *wire = m_model->find<Wire>(wireId);
    if (!item || !wire)
        return;
    const Harness &h = m_model->harness();
    const WireSheets sheets = wireSheets(h, *wire);
    if (sheets.drawnOn(m_sheet)) {
        item->setVisible(true);
        // A dragged route is kept per sheet, like item positions.
        const std::optional<QPointF> route = h.schematic.positionOn(wireId, m_sheet);
        const Anchor a = endAnchor(*wire, false);
        const Anchor b = endAnchor(*wire, true);
        const std::optional<qreal> runX = route ? std::optional(route->x()) : std::nullopt;
        item->setRoute(a, b, runX, wireObstacles());
        const auto *pinA = std::get_if<PinRef>(&wire->endA);
        const ConnectorItem *connectorA = pinA ? m_connectors.value(pinA->connectorId) : nullptr;
        if (!item->isDetoured() || !connectorA)
            return;
        // Its lane: going over a box the top pin takes the outer lane, going under it the
        // bottom pin, so neighbouring wires do not cross on the way round.
        const int row = connectorA->visualIndex(connectorA->rowOfPin(pinA->pinId));
        const int lane = (item->detourGoesUp() ? connectorA->rowCount() - 1 - row : row) % kLaneCount;
        if (row < 0 || lane == 0)
            return;
        QStringList own{pinA->connectorId};
        if (const auto *pinB = std::get_if<PinRef>(&wire->endB))
            own << pinB->connectorId;
        item->setRoute(a, b, runX, wireObstacles(own, lane * kLaneStep));
        if (item->isBlocked()) // no room for the lane: back on the closest line
            item->setRoute(a, b, runX, wireObstacles());
        return;
    }
    const bool aHere = sheets.sheets.empty() && sheets.tagSheetA == m_sheet;
    const bool bHere = sheets.sheets.empty() && sheets.tagSheetB == m_sheet && !aHere;
    item->setVisible(aHere || bHere);
    if (aHere || bHere) {
        const WireEnd &far = aHere ? wire->endB : wire->endA;
        const int farSheet = h.schematic.sheetIndex(aHere ? sheets.tagSheetB : sheets.tagSheetA);
        item->setOffSheet(endAnchor(*wire, !aHere), QStringLiteral("%1 (%2)").arg(
                                                         describeWireEnd(h, far), sheetDisplayName(h.schematic, farSheet)));
    }
}


void SchematicScene::recordObstacles()
{
    m_obstacleRects.clear();
    for (auto it = m_connectors.cbegin(); it != m_connectors.cend(); ++it) {
        if (const QRectF rect = obstacleRect(it.value()); !rect.isNull())
            m_obstacleRects.insert(it.key(), rect);
    }
}

std::vector<QRectF> SchematicScene::wireObstacles(const QStringList &ownConnectors, qreal extraMargin) const
{
    std::vector<QRectF> rects;
    rects.reserve(size_t(m_connectors.size()));
    for (auto it = m_connectors.cbegin(); it != m_connectors.cend(); ++it) {
        const bool own = ownConnectors.contains(it.key());
        const QRectF rect = obstacleRect(it.value(), kObstacleMargin + (own ? 0 : extraMargin));
        if (!rect.isNull())
            rects.push_back(rect);
    }
    return rects;
}

void SchematicScene::rerouteAround(const QString &connectorId)
{
    if (m_building)
        return;
    const QRectF before = m_obstacleRects.value(connectorId);
    const QRectF now = obstacleRect(m_connectors.value(connectorId));
    if (now.isNull())
        m_obstacleRects.remove(connectorId);
    else
        m_obstacleRects.insert(connectorId, now);
    const QStringList own = m_wiresByItem.values(connectorId);
    bool any = false;
    for (auto it = m_wires.cbegin(); it != m_wires.cend(); ++it) {
        WireItem *wire = it.value();
        if (own.contains(it.key()) || !wire->isVisible() || wire->isOffSheet())
            continue;
        // Only wires the box was or is now near: their drawn route or their usual one.
        const QRectF near = wire->sceneBoundingRect().united(wire->usualRouteRect());
        if ((!now.isNull() && near.intersects(now)) || (!before.isNull() && near.intersects(before))) {
            routeWire(it.key());
            any = true;
        }
    }
    for (const QString &wireId : own)
        routeWire(wireId);
    if (any || !own.isEmpty())
        updateCables();
}

void SchematicScene::updateWiresOf(const QString &key)
{
    const QList<QString> wires = m_wiresByItem.values(key);
    for (const QString &wireId : wires)
        updateWire(wireId);
}

void SchematicScene::itemMoved(PlacedItem *item)
{
    if (m_building)
        return;
    if (dynamic_cast<ConnectorItem *>(item))
        rerouteAround(item->placementKey());
    else
        updateWiresOf(item->placementKey());
}

void SchematicScene::onAdded(EntityKind kind, const QString &id)
{
    switch (kind) {
    case EntityKind::LayoutNode:
    case EntityKind::LayoutSegment:
    case EntityKind::BomExtra:
    case EntityKind::LayoutAccessory:
        break;
    case EntityKind::Note:
        addNote(*m_model->find<Note>(id));
        break;
    case EntityKind::Connector:
        addConnector(*m_model->find<Connector>(id));
        rerouteAround(id);
        break;
    case EntityKind::Splice:
        addSplice(*m_model->find<Splice>(id));
        updateWiresOf(id);
        break;
    case EntityKind::FreeEnd:
        addFreeEnd(*m_model->find<FreeEnd>(id));
        updateWiresOf(id);
        break;
    case EntityKind::Wire:
        addWire(*m_model->find<Wire>(id));
        applyShieldWires(); // undoing a delete may bring back a shield
        break;
    case EntityKind::Cable:
        addCable(*m_model->find<Cable>(id));
        applyShieldWires();
        break;
    }
}

void SchematicScene::onChanged(EntityKind kind, const QString &id)
{
    switch (kind) {
    case EntityKind::LayoutNode:
    case EntityKind::LayoutSegment:
    case EntityKind::BomExtra:
    case EntityKind::LayoutAccessory:
        break;
    case EntityKind::Note:
        if (NoteItem *item = m_notes.value(id)) {
            item->setNote(*m_model->find<Note>(id));
            applyNoteSheet(item);
        }
        break;
    case EntityKind::Connector:
        if (auto *item = m_connectors.value(id)) {
            item->setConnector(*m_model->find<Connector>(id));
            rerouteAround(id);
        }
        break;
    case EntityKind::Splice:
        if (auto *item = m_splices.value(id)) {
            item->setSplice(*m_model->find<Splice>(id));
            updateWiresOf(id); // off-sheet tags name it
        }
        break;
    case EntityKind::FreeEnd:
        if (auto *item = m_freeEnds.value(id)) {
            item->setFreeEnd(*m_model->find<FreeEnd>(id));
            updateWiresOf(id);
        }
        break;
    case EntityKind::Wire:
        if (auto *item = m_wires.value(id)) {
            const Wire &wire = *m_model->find<Wire>(id);
            item->setWire(wire);
            unindexWire(id);
            indexWire(wire);
            updateWire(id);
        }
        break;
    case EntityKind::Cable:
        if (CableItem *item = m_cables.value(id)) {
            const Cable &cable = *m_model->find<Cable>(id);
            const std::vector<QString> oldWireIds = item->cable().wireIds;
            item->setCable(cable);
            // Conductors may have changed: index them again.
            for (auto it = m_cablesByWire.begin(); it != m_cablesByWire.end();)
                it = it.value() == id ? m_cablesByWire.erase(it) : std::next(it);
            for (const QString &wireId : cable.wireIds)
                m_cablesByWire.insert(wireId, id);
            updateCable(id);
            for (const QString &wireId : oldWireIds) { // conductors no longer in the cable
                if (WireItem *wire = m_wires.value(wireId))
                    wire->setLeadsOnly(isBundled(wireId) ? CableItem::kLeadLength : 0);
            }
            applyShieldWires();
        }
        break;
    }
}

void SchematicScene::onRemoved(EntityKind kind, const QString &id)
{
    switch (kind) {
    case EntityKind::LayoutNode:
    case EntityKind::LayoutSegment:
    case EntityKind::BomExtra:
    case EntityKind::LayoutAccessory:
        break;
    case EntityKind::Note:
        delete m_notes.take(id);
        break;
    case EntityKind::Connector:
        delete m_connectors.take(id);
        rerouteAround(id);
        break;
    case EntityKind::Splice:
        delete m_splices.take(id);
        break;
    case EntityKind::FreeEnd:
        delete m_freeEnds.take(id);
        break;
    case EntityKind::Wire:
        delete m_wires.take(id);
        unindexWire(id);
        break;
    case EntityKind::Cable:
        removeCable(id);
        applyShieldWires();
        break;
    }
}

void SchematicScene::onPlacementChanged(const QString &key)
{
    if (PlacedItem *item = placedItem(key)) {
        applyPlacement(item);
        if (dynamic_cast<ConnectorItem *>(item))
            rerouteAround(key); // moved, collapsed or resized: its box changed
        else
            updateWiresOf(key);
    } else if (m_wires.contains(key)) {
        updateWire(key); // a dragged wire route
    } else if (const QString suffix = Schematic::wireSheetKey({}); key.endsWith(suffix)) {
        updateWire(key.chopped(suffix.size())); // the sheet the wire is drawn on
    }
}

void SchematicScene::syncSelectionToModel()
{
    if (m_syncingSelection)
        return;
    Selection selection;
    for (QGraphicsItem *item : selectedItems()) {
        switch (item->type()) {
        case ConnectorItemType:
            selection.connectors.insert(static_cast<ConnectorItem *>(item)->id());
            break;
        case SpliceItemType:
            selection.splices.insert(static_cast<SpliceItem *>(item)->id());
            break;
        case WireItemType:
            selection.wires.insert(static_cast<WireItem *>(item)->id());
            break;
        case FreeEndItemType:
            selection.freeEnds.insert(static_cast<FreeEndItem *>(item)->id());
            break;
        case NoteItemType:
            selection.notes.insert(static_cast<NoteItem *>(item)->id());
            break;
        case CableItemType:
            selection.cables.insert(static_cast<CableItem *>(item)->id());
            break;
        default:
            break;
        }
    }
    m_syncingSelection = true;
    m_selection->setSelection(selection);
    m_syncingSelection = false;
}

void SchematicScene::syncSelectionFromModel()
{
    if (m_syncingSelection)
        return;
    m_syncingSelection = true;
    const Selection &s = m_selection->selection();
    followSelectionSheet(s);
    for (auto it = m_connectors.cbegin(); it != m_connectors.cend(); ++it)
        it.value()->setSelected(s.connectors.contains(it.key()));
    for (auto it = m_splices.cbegin(); it != m_splices.cend(); ++it)
        it.value()->setSelected(s.splices.contains(it.key()));
    for (auto it = m_wires.cbegin(); it != m_wires.cend(); ++it)
        it.value()->setSelected(s.wires.contains(it.key()));
    for (auto it = m_freeEnds.cbegin(); it != m_freeEnds.cend(); ++it)
        it.value()->setSelected(s.freeEnds.contains(it.key()));
    for (auto it = m_notes.cbegin(); it != m_notes.cend(); ++it)
        it.value()->setSelected(s.notes.contains(it.key()));
    for (auto it = m_cables.cbegin(); it != m_cables.cend(); ++it)
        it.value()->setSelected(s.cables.contains(it.key()));
    m_syncingSelection = false;
}

void SchematicScene::followSelectionSheet(const Selection &s)
{
    // Sheets of the selected items, in model order; stay if any of them is shown here.
    const Harness &h = m_model->harness();
    std::vector<QString> sheets;
    auto addItem = [&](const QString &key) {
        const std::vector<QString> on = h.schematic.sheetsOf(key);
        sheets.insert(sheets.end(), on.begin(), on.end());
    };
    for (const Connector &c : h.connectors) {
        if (s.connectors.contains(c.id))
            addItem(c.id);
    }
    for (const Splice &sp : h.splices) {
        if (s.splices.contains(sp.id))
            addItem(sp.id);
    }
    for (const FreeEnd &f : h.freeEnds) {
        if (s.freeEnds.contains(f.id))
            addItem(f.id);
    }
    for (const Wire &w : h.wires) {
        if (s.wires.contains(w.id)) {
            const WireSheets on = wireSheets(h, w);
            sheets.insert(sheets.end(), on.sheets.begin(), on.sheets.end());
            for (const QString &sheet : {on.tagSheetA, on.tagSheetB}) {
                if (!sheet.isEmpty())
                    sheets.push_back(sheet);
            }
        }
    }
    for (const Note &n : h.notes) {
        if (n.canvas == NoteCanvas::Schematic && s.notes.contains(n.id))
            sheets.push_back(h.schematic.resolvedSheetId(n.sheetId));
    }
    if (sheets.empty() || std::find(sheets.begin(), sheets.end(), m_sheet) != sheets.end())
        return;
    setCurrentSheet(sheets.front());
}

void SchematicScene::setHighlight(const std::optional<calc::HighlightSet> &set)
{
    m_highlight = set;
    applyHighlight();
}

void SchematicScene::applyHighlight()
{
    constexpr qreal kDimmed = 0.18;
    const calc::HighlightSet *set = m_highlight ? &*m_highlight : nullptr;
    auto opacity = [set](const QSet<QString> &ids, const QString &id) {
        return !set || ids.contains(id) ? 1.0 : kDimmed;
    };
    for (auto it = m_connectors.cbegin(); it != m_connectors.cend(); ++it) {
        it.value()->setOpacity(set ? opacity(set->connectors, it.key()) : 1.0);
        QSet<QString> pins;
        if (set) {
            const QString prefix = it.key() + QLatin1Char('/');
            for (const QString &key : set->pins) {
                if (key.startsWith(prefix))
                    pins.insert(key.mid(prefix.size()));
            }
        }
        it.value()->setRelatedPins(set != nullptr, pins);
    }
    for (auto it = m_splices.cbegin(); it != m_splices.cend(); ++it)
        it.value()->setOpacity(set ? opacity(set->splices, it.key()) : 1.0);
    for (auto it = m_wires.cbegin(); it != m_wires.cend(); ++it)
        it.value()->setOpacity(set ? opacity(set->wires, it.key()) : 1.0);
    for (auto it = m_freeEnds.cbegin(); it != m_freeEnds.cend(); ++it)
        it.value()->setOpacity(set ? opacity(set->freeEnds, it.key()) : 1.0);
    for (auto it = m_cables.cbegin(); it != m_cables.cend(); ++it) {
        it.value()->setOpacity(set ? opacity(set->cables, it.key()) : 1.0);
        it.value()->setRelatedWires(set != nullptr, set ? set->wires : QSet<QString>());
    }
}

void SchematicScene::setSearchText(const QString &text)
{
    m_search = text;
    for (auto *item : std::as_const(m_connectors))
        item->setSearchText(text);
}

std::vector<SchematicScene::SearchMatch> SchematicScene::searchMatches() const
{
    std::vector<SearchMatch> matches;
    const Harness &h = m_model->harness();
    for (const SchematicSheet &sheet : h.schematic.sheets) {
        for (const Connector &c : h.connectors) {
            const auto *item = m_connectors.value(c.id);
            if (!item || !h.schematic.isOnSheet(c.id, sheet.id))
                continue;
            if (item->nameMatches())
                matches.push_back({c.id, -1, sheet.id});
            for (int row : item->matchingRows()) {
                if (h.schematic.isPinOnSheet(c.id, c.pins[size_t(row)].id, sheet.id))
                    matches.push_back({c.id, row, sheet.id});
            }
        }
    }
    return matches;
}

void SchematicScene::drawBackground(QPainter *painter, const QRectF &rect)
{
    drawCanvasBackground(painter, rect, palette());
}

} // namespace tbh::app
