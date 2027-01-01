// SPDX-License-Identifier: GPL-3.0-or-later
#include "commands/EditOps.h"

#include "calc/Idents.h"
#include "calc/WireLength.h"
#include "commands/EntityCommands.h"
#include "commands/HarnessCommands.h"
#include "model/Assembly.h"
#include "model/Contacts.h"
#include "model/Fragment.h"
#include "model/Library.h"
#include "model/PinLabels.h"
#include "model/Queries.h"
#include "ui/CanvasView.h" // kCanvasGrid

#include <QCoreApplication>
#include <QRegularExpression>

#include <algorithm>
#include <cmath>

namespace tbh::app {

namespace {
// Translation context for this file (picked up by lupdate).
class Tr
{
    Q_DECLARE_TR_FUNCTIONS(tbh::app::EditOps)
};
} // namespace

namespace {

// Child commands that update the connectors and wires changed by a fill in `after`.
// `skipConnectorId` / `skipWireId` are updated by the caller already.
void addFillUpdates(HarnessModel *model, const Harness &after, const CircuitTextFill &fill,
                    QUndoCommand *parent, const QString &skipConnectorId = {},
                    const QString &skipWireId = {})
{
    for (const Connector &c : after.connectors) {
        if (fill.connectorIds.contains(c.id) && c.id != skipConnectorId)
            new UpdateEntityCommand<Connector>(model, c, {}, parent);
    }
    for (const Wire &w : after.wires) {
        if (fill.wireIds.contains(w.id) && w.id != skipWireId)
            new UpdateEntityCommand<Wire>(model, w, {}, parent);
    }
}

template<typename T>
const T &byId(const std::vector<T> &items, const QString &id)
{
    return *std::find_if(items.begin(), items.end(), [&](const T &item) { return item.id == id; });
}

// Flag notes that point at one of `from` point at `to` instead; at nothing when that is empty
// (the note stays).
void retargetNotes(HarnessModel *model, const QSet<QString> &from, const QString &to, QUndoCommand *parent)
{
    for (const Note &note : model->harness().notes) {
        std::vector<QString> targets;
        for (const QString &id : note.targetIds) {
            const QString &now = from.contains(id) ? to : id;
            if (!now.isEmpty() && std::find(targets.begin(), targets.end(), now) == targets.end())
                targets.push_back(now);
        }
        if (targets == note.targetIds)
            continue;
        Note updated = note;
        updated.targetIds = std::move(targets);
        new UpdateEntityCommand<Note>(model, updated, {}, parent);
    }
}

// Layout nodes pointing at items that are going away keep their place but lose the reference.
void clearLayoutRefs(HarnessModel *model, const QSet<QString> &refs, QUndoCommand *parent)
{
    if (refs.isEmpty())
        return;
    for (const LayoutNode &n : model->harness().layoutNodes) {
        LayoutNode updated = n;
        std::erase_if(updated.sharedRefIds, [&](const QString &id) { return refs.contains(id); });
        if (!updated.refId.isEmpty() && refs.contains(updated.refId)) {
            updated.refId.clear();
            // A splice or free end sharing the point takes it over.
            if (!updated.sharedRefIds.empty()) {
                updated.refId = updated.sharedRefIds.front();
                updated.sharedRefIds.erase(updated.sharedRefIds.begin());
                const FreeEnd *free = findFreeEnd(model->harness(), updated.refId);
                updated.type = free ? layoutNodeTypeFor(free->kind) : LayoutNodeType::Splice;
            }
        }
        if (updated != n)
            new UpdateEntityCommand<LayoutNode>(model, updated, {}, parent);
    }
    retargetNotes(model, refs, {}, parent);
}

// Cut ends paired with free ends that are going away lose the pairing.
void unpairCuts(HarnessModel *model, const QSet<QString> &removedFreeEndIds, QUndoCommand *parent)
{
    for (const FreeEnd &f : model->harness().freeEnds) {
        if (f.pairedCutId.isEmpty() || !removedFreeEndIds.contains(f.pairedCutId) || removedFreeEndIds.contains(f.id))
            continue;
        FreeEnd updated = f;
        updated.pairedCutId.clear();
        new UpdateEntityCommand<FreeEnd>(model, updated, {}, parent);
    }
}

// Removes wires (ids in model order) and the cables `cableIds`. Other cables lose those
// wires first, and a cable left with fewer than two conductors goes (pruneCables); on undo
// the wires come back before their cables.
void removeWires(HarnessModel *model, const std::vector<QString> &wireIds, QUndoCommand *parent,
                 const QSet<QString> &cableIds = {})
{
    const Harness &h = model->harness();
    Harness after = h;
    const QSet<QString> removed(wireIds.begin(), wireIds.end());
    std::erase_if(after.wires, [&](const Wire &w) { return removed.contains(w.id); });
    std::erase_if(after.cables, [&](const Cable &c) { return cableIds.contains(c.id); });
    pruneCables(after);
    for (auto it = h.cables.rbegin(); it != h.cables.rend(); ++it) {
        const auto kept = std::find_if(after.cables.begin(), after.cables.end(),
                                       [&](const Cable &c) { return c.id == it->id; });
        if (kept == after.cables.end())
            new RemoveEntityCommand<Cable>(model, it->id, {}, parent);
        else if (*kept != *it)
            new UpdateEntityCommand<Cable>(model, *kept, {}, parent);
    }
    std::vector<QString> ordered = wireIds;
    std::sort(ordered.begin(), ordered.end(), [&](const QString &a, const QString &b) {
        return model->indexOf<Wire>(a) > model->indexOf<Wire>(b);
    });
    // Remove from the back so the recorded indices restore the order.
    for (const QString &id : ordered)
        new RemoveEntityCommand<Wire>(model, id, {}, parent);
}

} // namespace

std::vector<QString> wiresRemovedWith(const Harness &harness, const QSet<QString> &connectorIds,
                                      const QSet<QString> &spliceIds, const QSet<QString> &freeEndIds,
                                      const QSet<QString> &wireIds)
{
    QSet<QString> all = wireIds;
    for (const QString &id : connectorIds) {
        for (const QString &w : wiresOnConnector(harness, id))
            all.insert(w);
    }
    for (const QString &id : spliceIds) {
        for (const QString &w : wiresOnSplice(harness, id))
            all.insert(w);
    }
    for (const QString &id : freeEndIds) {
        for (const QString &w : wiresOnFreeEnd(harness, id))
            all.insert(w);
    }
    // Keep model order so undo restores deterministically.
    std::vector<QString> ordered;
    for (const Wire &w : harness.wires) {
        if (all.contains(w.id))
            ordered.push_back(w.id);
    }
    return ordered;
}

namespace {

void removeNotes(HarnessModel *model, const QSet<QString> &noteIds, QUndoCommand *macro)
{
    const std::vector<Note> &notes = model->harness().notes;
    for (auto it = notes.rbegin(); it != notes.rend(); ++it) {
        if (noteIds.contains(it->id))
            new RemoveEntityCommand<Note>(model, it->id, {}, macro);
    }
}

} // namespace

std::unique_ptr<QUndoCommand> setNoteText(HarnessModel *model, const QString &noteId, const QString &text)
{
    const Note *current = model->find<Note>(noteId);
    const QString trimmed = text.trimmed();
    if (!current || trimmed == current->text)
        return nullptr;
    if (trimmed.isEmpty() && !current->frameSize) // an outline may have no title
        return std::make_unique<RemoveEntityCommand<Note>>(model, noteId, Tr::tr("Delete note"));
    Note updated = *current;
    updated.text = trimmed;
    return std::make_unique<UpdateEntityCommand<Note>>(model, updated, Tr::tr("Edit note"));
}

namespace {

// Bare ends of a wire that no other wire uses.
QSet<QString> bareEndsOnlyOn(const HarnessModel *model, const QString &wireId)
{
    QSet<QString> ends;
    if (const Wire *wire = model->find<Wire>(wireId)) {
        for (const WireEnd *end : {&wire->endA, &wire->endB}) {
            const auto *free = std::get_if<FreeEndRef>(end);
            const FreeEnd *item = free ? model->find<FreeEnd>(free->freeEndId) : nullptr;
            if (item && item->kind == FreeEndKind::Bare && wiresOnFreeEnd(model->harness(), item->id).size() == 1)
                ends.insert(item->id);
        }
    }
    return ends;
}

} // namespace

std::unique_ptr<QUndoCommand> removeItems(HarnessModel *model, const QSet<QString> &connectorIds,
                                          const QSet<QString> &spliceIds,
                                          const QSet<QString> &givenFreeEndIds,
                                          const QSet<QString> &givenWireIds,
                                          const QSet<QString> &noteIds,
                                          const QSet<QString> &cableIds)
{
    const Harness &h = model->harness();
    // #34: the center of a coax or shielded wire takes its shield along, and the shield's bare
    // ends no other wire uses. (Ungrouped at the same time: the shield is a wire of its own.)
    QSet<QString> freeEndIds = givenFreeEndIds, wireIds = givenWireIds;
    const std::vector<QString> asked = wiresRemovedWith(h, connectorIds, spliceIds, givenFreeEndIds, givenWireIds);
    for (const Cable &c : h.cables) {
        if (!c.singleConductor() || !c.shielded() || cableIds.contains(c.id)
            || std::find(asked.begin(), asked.end(), c.wireIds.front()) == asked.end())
            continue;
        wireIds.insert(c.shieldWireId);
        freeEndIds += bareEndsOnlyOn(model, c.shieldWireId);
    }
    auto macro = std::make_unique<QUndoCommand>(Tr::tr("Delete"));
    // Children redo in order and undo in reverse: wires go first and come back last.
    // Within each list, remove from the back so the recorded indices restore the order.
    const std::vector<QString> wires = wiresRemovedWith(h, connectorIds, spliceIds, freeEndIds, wireIds);
    clearLayoutRefs(model, connectorIds + spliceIds + freeEndIds, macro.get());
    unpairCuts(model, freeEndIds, macro.get());
    removeWires(model, wires, macro.get(), cableIds);
    for (auto it = h.freeEnds.rbegin(); it != h.freeEnds.rend(); ++it) {
        if (freeEndIds.contains(it->id))
            new RemoveEntityCommand<FreeEnd>(model, it->id, {}, macro.get());
    }
    for (auto it = h.splices.rbegin(); it != h.splices.rend(); ++it) {
        if (spliceIds.contains(it->id))
            new RemoveEntityCommand<Splice>(model, it->id, {}, macro.get());
    }
    for (auto it = h.connectors.rbegin(); it != h.connectors.rend(); ++it) {
        if (connectorIds.contains(it->id))
            new RemoveEntityCommand<Connector>(model, it->id, {}, macro.get());
    }
    removeNotes(model, noteIds, macro.get());
    return macro;
}

std::vector<QString> wiresLostByPinChange(const Harness &harness, const Connector &connector,
                                          const std::vector<Pin> &newPins)
{
    QSet<QString> kept;
    for (const Pin &p : newPins)
        kept.insert(p.id);
    QSet<QString> lost;
    for (const Pin &p : connector.pins) {
        if (!kept.contains(p.id))
            lost.insert(p.id);
    }
    return lost.isEmpty() ? std::vector<QString>{} : wiresOnPins(harness, connector.id, lost);
}

std::unique_ptr<QUndoCommand> setConnectorPins(HarnessModel *model, const QString &connectorId,
                                               std::vector<Pin> newPins, const QString &text)
{
    Connector connector = *model->find<Connector>(connectorId);
    const std::vector<QString> lost = wiresLostByPinChange(model->harness(), connector, newPins);
    connector.pins = std::move(newPins);
    auto macro = std::make_unique<QUndoCommand>(text);
    removeWires(model, lost, macro.get());
    new UpdateEntityCommand<Connector>(model, std::move(connector), {}, macro.get());
    return macro;
}

namespace {

// The placement of a wire's sheet entry with `sheetId` added; a wire without an entry keeps
// the sheet it is drawn on now.
SchematicPlacement wireSheetsWith(const Harness &h, const Wire &wire, const QString &sheetId)
{
    const QString key = Schematic::wireSheetKey(wire.id);
    SchematicPlacement entry;
    if (const auto it = h.schematic.placements.find(key); it != h.schematic.placements.end()) {
        entry = it->second;
    } else {
        const WireSheets now = wireSheets(h, wire);
        entry.sheetId = now.sheets.empty() ? sheetId : now.sheets.front();
    }
    entry.setPositionOn(h.schematic.resolvedSheetId(entry.sheetId), sheetId, {});
    return entry;
}

} // namespace

std::unique_ptr<QUndoCommand> pasteFragment(HarnessModel *model, Harness fragment, QPointF offset,
                                            QSet<QString> *newItemIds, const QString &sheetId)
{
    const Harness &h = model->harness();
    const QString targetSheet = h.schematic.resolvedSheetId(sheetId);
    // Items that still exist under the same name and are not on the target sheet are shown
    // there instead of copied: the same connector or splice on another sheet.
    QSet<QString> reused;
    auto reusable = [&](const QString &id, const QString &label, const QString &existingLabel) {
        return label == existingLabel && !h.schematic.isOnSheet(id, targetSheet);
    };
    for (const Connector &c : fragment.connectors) {
        if (const Connector *existing = model->find<Connector>(c.id); existing && reusable(c.id, c.label, existing->label))
            reused.insert(c.id);
    }
    for (const Splice &sp : fragment.splices) {
        if (const Splice *existing = model->find<Splice>(sp.id); existing && reusable(sp.id, sp.label, existing->label))
            reused.insert(sp.id);
    }
    for (const FreeEnd &f : fragment.freeEnds) {
        if (const FreeEnd *existing = model->find<FreeEnd>(f.id); existing && reusable(f.id, f.label, existing->label))
            reused.insert(f.id);
    }

    auto macro = std::make_unique<QUndoCommand>(Tr::tr("Paste"));
    std::map<QString, std::optional<SchematicPlacement>> shown;
    for (const QString &id : std::as_const(reused)) {
        const auto it = fragment.schematic.placements.find(id);
        const QPointF position = (it != fragment.schematic.placements.end() ? it->second.position : QPointF()) + offset;
        if (const SchematicPlacement *old = model->placement(id)) {
            SchematicPlacement placement = *old;
            placement.setPositionOn(h.schematic.resolvedSheetId(old->sheetId), targetSheet, position);
            shown[id] = placement;
        } else {
            SchematicPlacement placement;
            placement.position = position;
            placement.sheetId = targetSheet;
            shown[id] = placement;
        }
        if (newItemIds)
            newItemIds->insert(id);
    }
    // Wires between reused items that were selected when copied (marked by a wire sheet
    // entry in the fragment) are shown there too.
    Schematic after = h.schematic;
    for (const auto &[key, placement] : shown)
        after.placements[key] = *placement;
    for (const Wire &w : fragment.wires) {
        const Wire *existing = model->find<Wire>(w.id);
        if (!existing || !fragment.schematic.placements.contains(Schematic::wireSheetKey(w.id))
            || !reused.contains(wireEndItemId(w.endA)) || !reused.contains(wireEndItemId(w.endB))
            || !after.isOnSheet(wireEndItemId(existing->endA), targetSheet)
            || !after.isOnSheet(wireEndItemId(existing->endB), targetSheet) || wireSheets(h, *existing).drawnOn(targetSheet))
            continue;
        shown[Schematic::wireSheetKey(w.id)] = wireSheetsWith(h, *existing, targetSheet);
    }
    if (!shown.empty())
        new SetPlacementsCommand(model, shown, {}, macro.get());
    // The rest is a copy. Wires touching a reused item exist already.
    std::erase_if(fragment.connectors, [&](const Connector &c) { return reused.contains(c.id); });
    std::erase_if(fragment.splices, [&](const Splice &sp) { return reused.contains(sp.id); });
    std::erase_if(fragment.freeEnds, [&](const FreeEnd &f) { return reused.contains(f.id); });
    std::erase_if(fragment.wires, [&](const Wire &w) {
        return reused.contains(wireEndItemId(w.endA)) || reused.contains(wireEndItemId(w.endB));
    });
    pruneCables(fragment);

    labelCopies(fragment, h);
    assignNewIds(fragment);
    for (auto &[key, placement] : fragment.schematic.placements) {
        placement.position += offset;
        const bool wireRoute = std::any_of(fragment.wires.begin(), fragment.wires.end(),
                                           [&](const Wire &w) { return w.id == key; });
        placement.sheetId = wireRoute ? QString() : targetSheet;
        placement.alsoOn.clear();
        // The pins a connector showed where it was copied (one list at most) go along.
        if (placement.shownPins.size() == 1)
            placement.shownPins = {{targetSheet, placement.shownPins.begin()->second}};
        else
            placement.shownPins.clear();
    }
    for (const Wire &w : fragment.wires) {
        SchematicPlacement sheet;
        sheet.sheetId = targetSheet;
        fragment.schematic.placements[Schematic::wireSheetKey(w.id)] = sheet;
    }
    auto placementsOf = [&](EntityKind kind, const QString &id) {
        Placements result;
        for (const QString &key : HarnessModel::placementKeys(kind, id)) {
            const auto it = fragment.schematic.placements.find(key);
            if (it != fragment.schematic.placements.end())
                result[key] = it->second;
        }
        return result;
    };

    for (Connector &c : fragment.connectors) {
        if (newItemIds)
            newItemIds->insert(c.id);
        Placements p = placementsOf(EntityKind::Connector, c.id);
        new AddEntityCommand<Connector>(model, std::move(c), std::move(p), {}, macro.get());
    }
    for (Splice &sp : fragment.splices) {
        if (newItemIds)
            newItemIds->insert(sp.id);
        Placements p = placementsOf(EntityKind::Splice, sp.id);
        new AddEntityCommand<Splice>(model, std::move(sp), std::move(p), {}, macro.get());
    }
    for (FreeEnd &f : fragment.freeEnds) {
        if (newItemIds)
            newItemIds->insert(f.id);
        Placements p = placementsOf(EntityKind::FreeEnd, f.id);
        new AddEntityCommand<FreeEnd>(model, std::move(f), std::move(p), {}, macro.get());
    }
    int circuitNumber = nextCircuitNumber(model->harness());
    for (Wire &w : fragment.wires) {
        calc::changeCircuitId(w, circuitIdForNumber(circuitNumber++)); // pasted wires are new circuits
        Placements p = placementsOf(EntityKind::Wire, w.id);
        new AddEntityCommand<Wire>(model, std::move(w), std::move(p), {}, macro.get());
    }
    for (Cable &c : fragment.cables)
        new AddEntityCommand<Cable>(model, std::move(c), {}, {}, macro.get());
    return macro;
}

std::unique_ptr<QUndoCommand> addWire(HarnessModel *model, Wire wire, Placements placements,
                                      const QString &text)
{
    Harness after = model->harness();
    if (wire.circuitId.isEmpty())
        wire.circuitId = nextCircuitId(after);
    after.wires.push_back(std::move(wire));
    const CircuitTextFill fill = fillEmptyCircuitText(after, {after.wires.back().id});
    auto macro = std::make_unique<QUndoCommand>(text);
    new AddEntityCommand<Wire>(model, after.wires.back(), std::move(placements), {}, macro.get());
    addFillUpdates(model, after, fill, macro.get(), {}, after.wires.back().id);
    return macro;
}

std::unique_ptr<QUndoCommand> updateConnector(HarnessModel *model, const Connector &updated,
                                              const QString &text)
{
    const Connector *current = model->find<Connector>(updated.id);
    if (!current || *current == updated)
        return nullptr;
    QSet<QString> retexted;
    std::vector<std::pair<QString, QString>> renames; // pin id, its old text
    for (const Pin &pin : updated.pins) {
        if (!namesCircuit(pin.circuitText))
            continue;
        const auto old = std::find_if(current->pins.begin(), current->pins.end(),
                                      [&](const Pin &p) { return p.id == pin.id; });
        if (old == current->pins.end() || old->circuitText != pin.circuitText)
            retexted.insert(pin.id);
        if (old != current->pins.end() && !old->circuitText.isEmpty() && old->circuitText != pin.circuitText)
            renames.emplace_back(pin.id, old->circuitText);
    }
    Harness after = model->harness();
    auto it = std::find_if(after.connectors.begin(), after.connectors.end(),
                           [&](const Connector &c) { return c.id == updated.id; });
    *it = updated;
    // A renamed pin's old text follows to the pins and wires on its net that still carry it.
    CircuitTextFill fill;
    for (const auto &[pinId, oldText] : renames) {
        const QString newText = std::find_if(updated.pins.begin(), updated.pins.end(),
                                             [&](const Pin &p) { return p.id == pinId; })
                                    ->circuitText;
        const CircuitTextFill renamed =
            renameCircuitText(after, wiresOnPins(after, updated.id, {pinId}), oldText, newText);
        fill.connectorIds.unite(renamed.connectorIds);
        fill.wireIds.unite(renamed.wireIds);
    }
    const CircuitTextFill filled =
        fillEmptyCircuitText(after, wiresOnPins(after, updated.id, retexted));
    fill.connectorIds.unite(filled.connectorIds);
    fill.wireIds.unite(filled.wireIds);
    auto macro = std::make_unique<QUndoCommand>(text);
    new UpdateEntityCommand<Connector>(model, byId(after.connectors, updated.id), {}, macro.get());
    addFillUpdates(model, after, fill, macro.get(), updated.id);
    return macro;
}

std::unique_ptr<QUndoCommand> updateWires(HarnessModel *model, const std::vector<Wire> &wires,
                                          const QString &text)
{
    auto macro = std::make_unique<QUndoCommand>(text);
    for (const Wire &w : wires) {
        if (*model->find<Wire>(w.id) != w)
            new UpdateEntityCommand<Wire>(model, w, {}, macro.get());
    }
    return macro;
}

std::unique_ptr<QUndoCommand> setConnectorPicture(HarnessModel *model, const QString &connectorId,
                                                  const QByteArray &picture)
{
    const Connector *connector = model->find<Connector>(connectorId);
    if (!connector)
        return nullptr;
    const QString partNumber = connector->partNumber.trimmed();
    auto macro = std::make_unique<QUndoCommand>(
        picture.isEmpty() ? QCoreApplication::translate("tbh::app", "Remove connector picture")
                          : QCoreApplication::translate("tbh::app", "Set connector picture"));
    for (const Connector &c : model->harness().connectors) {
        if ((c.id != connectorId && (partNumber.isEmpty() || c.partNumber.trimmed() != partNumber))
            || c.picture == picture)
            continue;
        Connector updated = c;
        updated.picture = picture;
        new UpdateEntityCommand<Connector>(model, updated, {}, macro.get());
    }
    return macro->childCount() > 0 ? std::move(macro) : nullptr;
}

std::unique_ptr<QUndoCommand> setLengthOverride(HarnessModel *model, const QSet<QString> &wireIds,
                                                std::optional<double> mm)
{
    const Harness &h = model->harness();
    std::vector<Wire> wires;
    QSet<QString> changed; // the wires, and the shields that are as long as them
    for (const Wire &w : h.wires) {
        if (!wireIds.contains(w.id) || (!mm && w.premade.isSet()))
            continue;
        wires.push_back(w);
        wires.back().lengthOverrideMm = mm;
        changed.insert(w.id);
    }
    for (const Cable &c : h.cables) {
        if (!c.singleConductor() || !c.shielded() || !changed.contains(c.wireIds.front())
            || changed.contains(c.shieldWireId))
            continue;
        changed.insert(c.shieldWireId);
        // Saved with a pre-made part, the shield has a copy of its center's length.
        if (const Wire *shield = model->find<Wire>(c.shieldWireId); shield && shield->premade.isSet() && mm) {
            wires.push_back(*shield);
            wires.back().lengthOverrideMm = mm;
        }
    }
    auto macro = updateWires(model, wires, QCoreApplication::translate("tbh::app", "Set length override"));
    if (!mm || *mm <= 0)
        return macro;
    // The layout still blank there: the typed length, if no other wire would get it too.
    const calc::LayoutGraph graph(h);
    const auto usage = calc::wiresBySegment(h, graph);
    QSet<QString> filled;
    for (const Wire &w : wires) {
        const calc::Route route = graph.route(w);
        if (route.status != calc::RouteStatus::Ok || route.segmentIds.size() != 1)
            continue;
        const QString id = route.segmentIds.front();
        const LayoutSegment *segment = model->find<LayoutSegment>(id);
        const std::vector<QString> users = usage.value(id);
        if (!segment || segment->lengthMm > 0 || filled.contains(id)
            || !std::all_of(users.begin(), users.end(), [&](const QString &user) { return changed.contains(user); }))
            continue;
        LayoutSegment updated = *segment;
        updated.lengthMm = *mm;
        new UpdateEntityCommand<LayoutSegment>(model, updated, {}, macro.get());
        filled.insert(id);
    }
    return macro;
}

std::unique_ptr<QUndoCommand> detachPremadeCopy(HarnessModel *model, const PremadeTag &tag)
{
    Harness detached = model->harness();
    if (!tag.isSet() || detachPremade(detached, tag.partNumber, tag.instance) == 0)
        return nullptr;
    auto macro = std::make_unique<QUndoCommand>(QCoreApplication::translate("tbh::app", "Detach from pre-made part"));
    for (const Connector &c : detached.connectors)
        if (*model->find<Connector>(c.id) != c)
            new UpdateEntityCommand<Connector>(model, c, {}, macro.get());
    for (const Wire &w : detached.wires)
        if (*model->find<Wire>(w.id) != w)
            new UpdateEntityCommand<Wire>(model, w, {}, macro.get());
    return macro;
}

namespace {

// Removes the accessories in `ids` and those on `segmentIds`, from the back so recorded
// indices restore the original order on undo.
void removeAccessories(HarnessModel *model, const QSet<QString> &ids, const QSet<QString> &segmentIds,
                       QUndoCommand *macro)
{
    const auto &accessories = model->harness().accessories;
    for (auto it = accessories.rbegin(); it != accessories.rend(); ++it) {
        if (ids.contains(it->id) || segmentIds.contains(it->segmentId))
            new RemoveEntityCommand<LayoutAccessory>(model, it->id, {}, macro);
    }
}

} // namespace

std::unique_ptr<QUndoCommand> removeLayoutItems(HarnessModel *model, const QSet<QString> &nodeIds,
                                                const QSet<QString> &segmentIds,
                                                const QSet<QString> &noteIds,
                                                const QSet<QString> &accessoryIds)
{
    const Harness &h = model->harness();
    QSet<QString> segments = segmentIds;
    for (const LayoutSegment &s : h.layoutSegments) {
        if (nodeIds.contains(s.nodeA) || nodeIds.contains(s.nodeB))
            segments.insert(s.id);
    }
    auto macro = std::make_unique<QUndoCommand>(Tr::tr("Delete"));
    for (const Wire &w : h.wires) {
        const bool usesRemoved = std::any_of(w.routeSegmentIds.begin(), w.routeSegmentIds.end(),
                                             [&](const QString &id) { return segments.contains(id); });
        if (usesRemoved) {
            Wire updated = w;
            updated.routeSegmentIds.clear();
            new UpdateEntityCommand<Wire>(model, updated, {}, macro.get());
        }
    }
    // Flag notes stop pointing at what goes. One at a node's connector or splice stays: that is
    // still in the harness and can be placed again.
    QSet<QString> gone = nodeIds + segments + accessoryIds;
    for (const LayoutAccessory &a : h.accessories)
        if (segments.contains(a.segmentId))
            gone.insert(a.id);
    retargetNotes(model, gone, {}, macro.get());
    removeAccessories(model, accessoryIds, segments, macro.get());
    // Remove from the back so recorded indices restore the original order on undo.
    for (auto it = h.layoutSegments.rbegin(); it != h.layoutSegments.rend(); ++it) {
        if (segments.contains(it->id))
            new RemoveEntityCommand<LayoutSegment>(model, it->id, {}, macro.get());
    }
    for (auto it = h.layoutNodes.rbegin(); it != h.layoutNodes.rend(); ++it) {
        if (nodeIds.contains(it->id))
            new RemoveEntityCommand<LayoutNode>(model, it->id, {}, macro.get());
    }
    removeNotes(model, noteIds, macro.get());
    return macro;
}

std::unique_ptr<QUndoCommand> splitSegmentAt(HarnessModel *model, const QString &segmentId,
                                             const QString &nodeId, double fraction,
                                             std::optional<QPointF> bendA,
                                             std::optional<QPointF> bendB, QString *newSegmentId)
{
    const LayoutSegment *segment = model->find<LayoutSegment>(segmentId);
    if (!segment || !model->find<LayoutNode>(nodeId))
        return nullptr;
    const Harness &h = model->harness();
    if (std::any_of(h.layoutSegments.begin(), h.layoutSegments.end(),
                    [&](const LayoutSegment &s) { return s.nodeA == nodeId || s.nodeB == nodeId; }))
        return nullptr;
    fraction = std::clamp(fraction, 0.0, 1.0);
    auto macro = std::make_unique<QUndoCommand>(Tr::tr("Place in segment"));
    for (const Wire &w : h.wires) {
        if (std::find(w.routeSegmentIds.begin(), w.routeSegmentIds.end(), segmentId) != w.routeSegmentIds.end()) {
            Wire updated = w;
            updated.routeSegmentIds.clear();
            new UpdateEntityCommand<Wire>(model, updated, {}, macro.get());
        }
    }
    LayoutSegment first = *segment;
    LayoutSegment second = *segment;
    first.nodeB = nodeId;
    first.lengthMm = segment->lengthMm * fraction;
    first.bend = bendA;
    second.id = newId();
    second.nodeA = nodeId;
    second.lengthMm = segment->lengthMm - first.lengthMm;
    second.bend = bendB;
    second.extra = {};
    if (newSegmentId)
        *newSegmentId = second.id;
    const double splitMm = first.lengthMm;
    const QString secondId = second.id;
    new UpdateEntityCommand<LayoutSegment>(model, std::move(first), {}, macro.get());
    new AddEntityCommand<LayoutSegment>(model, std::move(second), {}, {}, macro.get());
    for (const LayoutAccessory &a : h.accessories) {
        if (a.segmentId != segmentId || a.offsetMm <= splitMm || splitMm <= 0)
            continue;
        LayoutAccessory moved = a;
        moved.segmentId = secondId;
        moved.offsetMm = a.offsetMm - splitMm;
        new UpdateEntityCommand<LayoutAccessory>(model, std::move(moved), {}, macro.get());
    }
    return macro;
}

namespace {

std::vector<const LayoutSegment *> segmentsOn(const Harness &h, const QString &nodeId)
{
    std::vector<const LayoutSegment *> legs;
    for (const LayoutSegment &s : h.layoutSegments) {
        if (s.nodeA == nodeId || s.nodeB == nodeId)
            legs.push_back(&s);
    }
    return legs;
}

// The splice node of a splice stub, or empty.
QString stubSpliceNode(const Harness &h, const LayoutSegment &stub)
{
    for (const QString &id : {stub.nodeA, stub.nodeB}) {
        const auto node = std::find_if(h.layoutNodes.begin(), h.layoutNodes.end(),
                                       [&](const LayoutNode &n) { return n.id == id; });
        if (node != h.layoutNodes.end() && isLoomPoint(h, *node) && segmentsOn(h, id).size() == 1)
            return id;
    }
    return {};
}

} // namespace

QString spliceOfStub(const Harness &harness, const QString &stubId)
{
    const auto stub = std::find_if(harness.layoutSegments.begin(), harness.layoutSegments.end(),
                                   [&](const LayoutSegment &s) { return s.id == stubId; });
    return stub != harness.layoutSegments.end() ? stubSpliceNode(harness, *stub) : QString();
}

QString stubOfSplice(const Harness &harness, const QString &spliceNodeId)
{
    const std::vector<const LayoutSegment *> legs = segmentsOn(harness, spliceNodeId);
    if (legs.size() != 1 || stubSpliceNode(harness, *legs.front()) != spliceNodeId)
        return {};
    const QString far = legs.front()->nodeA == spliceNodeId ? legs.front()->nodeB : legs.front()->nodeA;
    return segmentsOn(harness, far).size() > 1 ? legs.front()->id : QString();
}

std::optional<LoomPosition> loomPositionForStub(const Harness &harness, const QString &stubId,
                                                double distanceMm)
{
    const auto stub = std::find_if(harness.layoutSegments.begin(), harness.layoutSegments.end(),
                                   [&](const LayoutSegment &s) { return s.id == stubId; });
    if (stub == harness.layoutSegments.end() || distanceMm <= 0)
        return std::nullopt;
    const QString splice = stubSpliceNode(harness, *stub);
    if (splice.isEmpty())
        return std::nullopt;
    // The splice's own wires (those of every splice sitting at its point) decide which loom
    // to follow where several leave a point.
    const auto spliceNode = std::find_if(harness.layoutNodes.begin(), harness.layoutNodes.end(),
                                         [&](const LayoutNode &n) { return n.id == splice; });
    QSet<QString> spliceWires;
    for (const QString &wireId : wiresAtLayoutNode(harness, *spliceNode))
        spliceWires.insert(wireId);
    std::optional<QHash<QString, std::vector<QString>>> usage; // built only at a fork
    auto spliceWiresIn = [&](const LayoutSegment *segment) {
        if (!usage)
            usage = calc::wiresBySegment(harness, calc::LayoutGraph(harness));
        const std::vector<QString> through = usage->value(segment->id);
        return std::count_if(through.begin(), through.end(),
                             [&](const QString &wireId) { return spliceWires.contains(wireId); });
    };

    QString at = stub->nodeA == splice ? stub->nodeB : stub->nodeA; // X
    const LayoutSegment *came = &*stub;
    double walked = 0;
    QSet<QString> visited{splice};
    while (!visited.contains(at)) {
        visited.insert(at);
        std::vector<const LayoutSegment *> onward;
        for (const LayoutSegment *leg : segmentsOn(harness, at)) {
            if (leg != came)
                onward.push_back(leg);
        }
        if (onward.empty())
            return std::nullopt; // the loom ends here
        const LayoutSegment *next = onward.front();
        if (onward.size() > 1) {
            // A fork: follow the loom most of the splice's wires run through; a tie (or none)
            // leaves the choice open, so nothing is placed.
            long best = 0;
            next = nullptr;
            bool tie = false;
            for (const LayoutSegment *leg : onward) {
                const long count = spliceWiresIn(leg);
                if (count > best) {
                    best = count;
                    next = leg;
                    tie = false;
                } else if (count == best) {
                    tie = true;
                }
            }
            if (!next || tie)
                return std::nullopt;
        }
        if (next->lengthMm <= 0)
            return std::nullopt;
        if (distanceMm < walked + next->lengthMm) {
            if (distanceMm <= walked)
                return std::nullopt; // on a point that is already there
            return LoomPosition{next->id, next->nodeA == at, distanceMm - walked};
        }
        walked += next->lengthMm;
        const QString far = next->nodeA == at ? next->nodeB : next->nodeA;
        const auto farNode = std::find_if(harness.layoutNodes.begin(), harness.layoutNodes.end(),
                                          [&](const LayoutNode &n) { return n.id == far; });
        if (farNode == harness.layoutNodes.end())
            return std::nullopt;
        // Exactly on a point inside the loom: side by side with the splices there, or in
        // place of a bend or fork.
        if (std::abs(distanceMm - walked) < 1e-6) {
            if (isLoomPoint(harness, *farNode) || farNode->type == LayoutNodeType::Branch)
                return LoomPosition{{}, true, 0, far};
            return std::nullopt;
        }
        // Only bends and splices inside the loom are walked through, not connectors.
        if (farNode->type == LayoutNodeType::Connector)
            return std::nullopt;
        came = next;
        at = far;
    }
    return std::nullopt;
}

std::unique_ptr<QUndoCommand> setDistanceAlongRun(HarnessModel *model, const QString &nodeId,
                                                  const QString &fromSegmentId, double distanceMm)
{
    std::vector<const LayoutSegment *> run;
    for (const LayoutSegment &s : model->harness().layoutSegments) {
        if (s.nodeA == nodeId || s.nodeB == nodeId)
            run.push_back(&s);
    }
    if (run.size() != 2 || distanceMm <= 0)
        return nullptr;
    if (run[1]->id == fromSegmentId)
        std::swap(run[0], run[1]);
    if (run[0]->id != fromSegmentId)
        return nullptr;
    const double total = std::max(0.0, run[0]->lengthMm) + std::max(0.0, run[1]->lengthMm);
    if (total > 0 && distanceMm >= total)
        return nullptr;
    LayoutSegment from = *run[0];
    LayoutSegment other = *run[1];
    from.lengthMm = distanceMm;
    if (total > 0)
        other.lengthMm = total - distanceMm;
    if (from == *run[0] && other == *run[1])
        return nullptr;
    auto macro = std::make_unique<QUndoCommand>(Tr::tr("Set position along bundle"));
    // Labels and ties keep their place along the whole run (measured from the far end of
    // `from`), so moving the point moves them onto the other segment where it passes them.
    if (total > 0) {
        const bool fromStartsAtFar = from.nodeB == nodeId; // offsets on `from` count from the far end
        const bool otherStartsAtNode = other.nodeA == nodeId;
        const double oldFrom = std::max(0.0, run[0]->lengthMm);
        const double oldOther = std::max(0.0, run[1]->lengthMm);
        for (const LayoutAccessory &a : model->harness().accessories) {
            double along; // from the far end of `from`
            if (a.segmentId == from.id)
                along = fromStartsAtFar ? a.offsetMm : oldFrom - a.offsetMm;
            else if (a.segmentId == other.id)
                along = oldFrom + (otherStartsAtNode ? a.offsetMm : oldOther - a.offsetMm);
            else
                continue;
            along = std::clamp(along, 0.0, total);
            LayoutAccessory moved = a;
            if (along <= from.lengthMm) {
                moved.segmentId = from.id;
                moved.offsetMm = fromStartsAtFar ? along : from.lengthMm - along;
            } else {
                const double past = along - from.lengthMm;
                moved.segmentId = other.id;
                moved.offsetMm = otherStartsAtNode ? past : other.lengthMm - past;
            }
            if (moved != a)
                new UpdateEntityCommand<LayoutAccessory>(model, std::move(moved), {}, macro.get());
        }
    }
    new UpdateEntityCommand<LayoutSegment>(model, std::move(from), {}, macro.get());
    if (other != *run[1])
        new UpdateEntityCommand<LayoutSegment>(model, std::move(other), {}, macro.get());
    return macro;
}

std::unique_ptr<QUndoCommand> mergeBranchInto(HarnessModel *model, const QString &branchId,
                                              const QString &intoId)
{
    const LayoutNode *branch = model->find<LayoutNode>(branchId);
    if (!branch || branch->type != LayoutNodeType::Branch || branchId == intoId
        || !model->find<LayoutNode>(intoId))
        return nullptr;
    const Harness &h = model->harness();
    QSet<QString> between;
    std::vector<LayoutSegment> reattached;
    for (const LayoutSegment &s : h.layoutSegments) {
        const bool onBranch = s.nodeA == branchId || s.nodeB == branchId;
        if (!onBranch)
            continue;
        if (s.nodeA == intoId || s.nodeB == intoId) {
            between.insert(s.id);
            continue;
        }
        LayoutSegment updated = s;
        (updated.nodeA == branchId ? updated.nodeA : updated.nodeB) = intoId;
        reattached.push_back(updated);
    }
    auto macro = std::make_unique<QUndoCommand>(Tr::tr("Join points"));
    for (const Wire &w : h.wires) {
        if (std::any_of(w.routeSegmentIds.begin(), w.routeSegmentIds.end(),
                        [&](const QString &id) { return between.contains(id); })) {
            Wire updated = w;
            updated.routeSegmentIds.clear();
            new UpdateEntityCommand<Wire>(model, updated, {}, macro.get());
        }
    }
    // Flag notes on the branch point go to the point it joins, with the segments and what is on
    // them between the two.
    QSet<QString> joined = between + QSet<QString>{branchId};
    for (const LayoutAccessory &a : h.accessories)
        if (between.contains(a.segmentId))
            joined.insert(a.id);
    const LayoutNode *into = model->find<LayoutNode>(intoId);
    retargetNotes(model, joined, into->refId.isEmpty() ? into->id : into->refId, macro.get());
    removeAccessories(model, {}, between, macro.get());
    // Remove from the back so recorded indices restore the original order on undo.
    for (auto it = h.layoutSegments.rbegin(); it != h.layoutSegments.rend(); ++it) {
        if (between.contains(it->id))
            new RemoveEntityCommand<LayoutSegment>(model, it->id, {}, macro.get());
    }
    for (LayoutSegment &s : reattached)
        new UpdateEntityCommand<LayoutSegment>(model, std::move(s), {}, macro.get());
    new RemoveEntityCommand<LayoutNode>(model, branchId, {}, macro.get());
    return macro;
}

std::unique_ptr<QUndoCommand> setWireEnd(HarnessModel *model, const QString &wireId, bool endB,
                                         const WireEnd &newEnd, WireLead lead)
{
    const Wire *current = model->find<Wire>(wireId);
    if (!current)
        return nullptr;
    const WireEnd &oldEnd = endB ? current->endB : current->endA;
    const WireEnd &otherEnd = endB ? current->endA : current->endB;
    if ((newEnd == oldEnd && lead == (endB ? current->leadB : current->leadA)) || newEnd == otherEnd)
        return nullptr;

    auto macro = std::make_unique<QUndoCommand>(Tr::tr("Re-attach wire"));
    Harness after = model->harness();
    Wire &updated = *std::find_if(after.wires.begin(), after.wires.end(),
                                  [&](const Wire &w) { return w.id == wireId; });
    (endB ? updated.endB : updated.endA) = newEnd;
    (endB ? updated.leadB : updated.leadA) = lead;
    updated.routeSegmentIds.clear();
    const CircuitTextFill fill = fillEmptyCircuitText(after, {wireId});
    new UpdateEntityCommand<Wire>(model, updated, {}, macro.get());
    addFillUpdates(model, after, fill, macro.get(), {}, wireId);
    // A cut end only marks where a wire was cut; without wires it means nothing.
    if (const auto *free = std::get_if<FreeEndRef>(&oldEnd)) {
        const FreeEnd *item = model->find<FreeEnd>(free->freeEndId);
        if (item && item->kind == FreeEndKind::Cut && wiresOnFreeEnd(after, item->id).empty()) {
            clearLayoutRefs(model, {item->id}, macro.get());
            unpairCuts(model, {item->id}, macro.get());
            new RemoveEntityCommand<FreeEnd>(model, item->id, {}, macro.get());
        }
    }
    return macro;
}

std::unique_ptr<QUndoCommand> cutWire(HarnessModel *model, const QString &wireId, QPointF cutA,
                                      QPointF cutB, const QString &sheetId, QString *newWireId,
                                      std::pair<QString, QString> *cutEndIds)
{
    const Wire *current = model->find<Wire>(wireId);
    if (!current || !canCutWire(model->harness(), wireId))
        return nullptr;
    const Harness &h = model->harness();
    auto macro = std::make_unique<QUndoCommand>(Tr::tr("Cut wire"));

    FreeEnd endA, endB;
    endA.id = newId();
    endB.id = newId();
    endA.pairedCutId = endB.id;
    endB.pairedCutId = endA.id;
    for (auto [end, position] : {std::pair{&endA, cutA}, std::pair{&endB, cutB}}) {
        end->kind = FreeEndKind::Cut;
        SchematicPlacement placement;
        placement.position = position;
        placement.sheetId = sheetId;
        new AddEntityCommand<FreeEnd>(model, *end, {{end->id, placement}}, {}, macro.get());
    }

    Wire first = *current;
    first.endB = FreeEndRef{endA.id};
    first.routeSegmentIds.clear();
    first.lengthOverrideMm.reset();
    first.trimToMm.reset();
    Wire second = first;
    second.id = newId();
    // #29: the markers of each outer end stay with it; both ends of a piece match.
    second.identA = calc::wireIdents(*current, true);
    first.identB.reset();
    second.identB.reset();
    calc::changeCircuitId(second, nextCircuitId(h));
    second.endA = FreeEndRef{endB.id};
    second.endB = current->endB;
    second.leadB = current->leadB;
    // #16: a cut supplied lead keeps its contact only on its own end, not at the cut.
    first.crimpB.reset();
    second.crimpA.reset();
    // Each piece leaves its cut end on the lead facing away from the other cut end, so an
    // add-on drawn from the open lead stays clear of it.
    first.leadB = cutA.x() <= cutB.x() ? WireLead::Left : WireLead::Right;
    second.leadA = first.leadB == WireLead::Left ? WireLead::Right : WireLead::Left;
    // The second piece is drawn on the sheets the wire was; a dragged route no longer fits.
    Placements secondPlacements;
    if (const SchematicPlacement *sheets = model->placement(Schematic::wireSheetKey(wireId)))
        secondPlacements[Schematic::wireSheetKey(second.id)] = *sheets;
    if (model->placement(wireId))
        new SetPlacementsCommand(model, {{wireId, std::nullopt}}, {}, macro.get());
    new UpdateEntityCommand<Wire>(model, first, {}, macro.get());
    new AddEntityCommand<Wire>(model, second, std::move(secondPlacements), {}, macro.get());
    // Both pieces of a cable conductor stay in the cable. A cut shield keeps its first piece
    // as the shield; the second is an ordinary wire.
    for (const Cable *cable : cablesOfWire(h, wireId)) {
        Cable updated = *cable;
        const auto it = std::find(updated.wireIds.begin(), updated.wireIds.end(), wireId);
        if (it == updated.wireIds.end())
            continue;
        updated.wireIds.insert(it + 1, second.id);
        new UpdateEntityCommand<Cable>(model, updated, {}, macro.get());
    }
    if (newWireId)
        *newWireId = second.id;
    if (cutEndIds)
        *cutEndIds = {endA.id, endB.id};
    return macro;
}

std::unique_ptr<QUndoCommand> replaceFreeEndWithSplice(HarnessModel *model, const QString &freeEndId,
                                                       Splice splice)
{
    if (!model->find<FreeEnd>(freeEndId))
        return nullptr;
    const Harness &h = model->harness();
    auto macro = std::make_unique<QUndoCommand>(Tr::tr("Replace with splice"));
    Placements placements;
    if (const SchematicPlacement *placement = model->placement(freeEndId))
        placements[splice.id] = *placement;
    const SpliceRef ref{splice.id};
    new AddEntityCommand<Splice>(model, splice, std::move(placements), {}, macro.get());
    for (const Wire &w : h.wires) {
        Wire updated = w;
        for (WireEnd *end : {&updated.endA, &updated.endB}) {
            if (const auto *free = std::get_if<FreeEndRef>(end); free && free->freeEndId == freeEndId)
                *end = ref;
        }
        if (updated != w)
            new UpdateEntityCommand<Wire>(model, updated, {}, macro.get());
    }
    for (const LayoutNode &n : h.layoutNodes) {
        LayoutNode node = n;
        if (n.refId == freeEndId) {
            node.type = LayoutNodeType::Splice;
            node.refId = splice.id;
        }
        std::replace(node.sharedRefIds.begin(), node.sharedRefIds.end(), freeEndId, splice.id);
        if (node != n)
            new UpdateEntityCommand<LayoutNode>(model, node, {}, macro.get());
    }
    retargetNotes(model, {freeEndId}, splice.id, macro.get());
    unpairCuts(model, {freeEndId}, macro.get());
    new RemoveEntityCommand<FreeEnd>(model, freeEndId, {}, macro.get());
    return macro;
}

std::unique_ptr<QUndoCommand> updateFreeEnd(HarnessModel *model, const FreeEnd &updated, const QString &text)
{
    const FreeEnd *current = model->find<FreeEnd>(updated.id);
    if (!current || *current == updated)
        return nullptr;
    auto macro = std::make_unique<QUndoCommand>(text);
    new UpdateEntityCommand<FreeEnd>(model, updated, {}, macro.get());
    // Its layout node draws the new kind (an eyelet ring or a flying lead).
    const LayoutNodeType type = layoutNodeTypeFor(updated.kind);
    for (const LayoutNode &n : model->harness().layoutNodes) {
        if (n.refId == updated.id && n.type != type) {
            LayoutNode node = n;
            node.type = type;
            new UpdateEntityCommand<LayoutNode>(model, node, {}, macro.get());
        }
    }
    return macro;
}

std::unique_ptr<QUndoCommand> convertUnits(HarnessModel *model, Units units)
{
    const Harness &h = model->harness();
    if (h.info.units == units)
        return nullptr;
    HarnessInfo info = h.info;
    info.units = units;
    Settings settings = h.settings;
    settings.lengthRoundingIncrementMm =
        calc::convertedRoundingMm(settings.lengthRoundingIncrementMm, h.info.units, units);
    auto macro = std::make_unique<QUndoCommand>(Tr::tr("Convert units"));
    new SetHarnessInfoCommand(model, std::move(info), macro.get());
    if (settings != h.settings)
        new SetHarnessSettingsCommand(model, std::move(settings), macro.get());
    return macro;
}

std::unique_ptr<QUndoCommand> makeCable(HarnessModel *model, const std::vector<QString> &wireIds,
                                        const QString &label, QString *newCableId)
{
    const Harness &h = model->harness();
    Cable cable;
    cable.id = newId();
    cable.label = label;
    // Model order; shields stay shields.
    for (const Wire &w : h.wires) {
        const bool listed = std::find(wireIds.begin(), wireIds.end(), w.id) != wireIds.end();
        const bool shield = std::any_of(h.cables.begin(), h.cables.end(),
                                        [&](const Cable &c) { return c.shieldWireId == w.id; });
        const bool coax = std::any_of(h.cables.begin(), h.cables.end(),
                                      [&](const Cable &c) { return c.coax && c.contains(w.id); });
        if (listed && !shield && !coax)
            cable.wireIds.push_back(w.id);
    }
    if (cable.wireIds.size() < 2)
        return nullptr;
    if (newCableId)
        *newCableId = cable.id;
    return std::make_unique<AddEntityCommand<Cable>>(model, std::move(cable), Placements{}, Tr::tr("Make cable"));
}

QString nextCableLabel(const Harness &harness, const QString &prefix)
{
    int highest = 0;
    const QRegularExpression pattern(u'^' + QRegularExpression::escape(prefix) + QStringLiteral("(\\d+)$"));
    for (const Cable &c : harness.cables) {
        const QRegularExpressionMatch match = pattern.match(c.label);
        if (match.hasMatch())
            highest = std::max(highest, match.captured(1).toInt());
    }
    return prefix + QString::number(highest + 1);
}

namespace {

// #34: whether every conductor of `cable` ends in the one contact, of several lines, that has this pin.
bool inOneContact(const Harness &harness, const Cable &cable, const Connector &connector, const QString &pinId)
{
    const auto &pins = connector.pins;
    const auto at = std::find_if(pins.begin(), pins.end(), [&](const Pin &p) { return p.id == pinId; });
    if (at == pins.end())
        return false;
    const PinSpan contact = cavityAt(pins, size_t(at - pins.begin()));
    QSet<QString> lines;
    for (size_t i = contact.first; i < contact.first + contact.count; ++i)
        lines.insert(pins[i].id);
    const std::vector<QString> wires = wiresOnPins(harness, connector.id, lines);
    return contact.count > 1 && std::all_of(cable.wireIds.begin(), cable.wireIds.end(), [&](const QString &id) {
        return std::find(wires.begin(), wires.end(), id) != wires.end();
    });
}

// Adds a shield wire for `cable` (not changed in the model here) and returns its id. An end lands on
// the shield line of the contact all its conductors end in, or for a coax or shielded wire on the
// connector's shell (shieldPinFor()); any other end is a new bare end at `atA` / `atB`.
QString addShieldFor(HarnessModel *model, const Cable &cable, QPointF atA, QPointF atB, const QString &sheetId,
                     QUndoCommand *macro)
{
    const Wire *first = model->find<Wire>(cable.wireIds.front());
    Wire shield;
    shield.id = newId();
    shield.name = cable.label.isEmpty() ? Tr::tr("Shield") : Tr::tr("%1 shield").arg(cable.label);
    shield.circuitId = nextCircuitId(model->harness());
    if (first) {
        shield.gauge = first->gauge;
        shield.factory = first->factory;
    }
    auto shellAt = [&](const WireEnd &end) -> std::optional<PinRef> {
        const auto *pin = std::get_if<PinRef>(&end);
        const Connector *c = pin ? model->find<Connector>(pin->connectorId) : nullptr;
        if (!c || (!cable.singleConductor() && !inOneContact(model->harness(), cable, *c, pin->pinId)))
            return std::nullopt;
        const QString shell = shieldPinFor(*c, pin->pinId);
        return shell.isEmpty() ? std::nullopt : std::optional(PinRef{c->id, shell});
    };
    for (const bool endB : {false, true}) {
        WireEnd &end = endB ? shield.endB : shield.endA;
        if (const auto shell = first ? shellAt(endB ? first->endB : first->endA) : std::nullopt) {
            end = *shell;
            continue;
        }
        FreeEnd bare;
        bare.id = newId();
        bare.kind = FreeEndKind::Bare;
        SchematicPlacement placement;
        placement.position = endB ? atB : atA;
        placement.sheetId = sheetId;
        end = FreeEndRef{bare.id};
        const QString id = bare.id;
        new AddEntityCommand<FreeEnd>(model, std::move(bare), {{id, placement}}, {}, macro);
    }
    SchematicPlacement sheet;
    sheet.sheetId = sheetId;
    new AddEntityCommand<Wire>(model, shield, {{Schematic::wireSheetKey(shield.id), sheet}}, {}, macro);
    return shield.id;
}

} // namespace

std::unique_ptr<QUndoCommand> addShieldWire(HarnessModel *model, const QString &cableId, QPointF atA,
                                            QPointF atB, const QString &sheetId, QString *shieldWireId)
{
    const Cable *current = model->find<Cable>(cableId);
    if (!current || current->shielded())
        return nullptr;
    auto macro = std::make_unique<QUndoCommand>(Tr::tr("Add shield wire"));
    Cable updated = *current;
    updated.shieldWireId = addShieldFor(model, updated, atA, atB, sheetId, macro.get());
    new UpdateEntityCommand<Cable>(model, updated, {}, macro.get());
    if (shieldWireId)
        *shieldWireId = updated.shieldWireId;
    return macro;
}

std::unique_ptr<QUndoCommand> makeShieldedWire(HarnessModel *model, const QString &wireId, bool coax, QPointF atA,
                                               QPointF atB, const QString &sheetId, QString *newCableId)
{
    const Harness &h = model->harness();
    // Not a shield, nor in a coax or shielded wire already; a wire of a pair may have its own.
    if (!model->find<Wire>(wireId) || std::any_of(h.cables.begin(), h.cables.end(), [&](const Cable &c) {
            return c.shieldWireId == wireId || (c.contains(wireId) && (coax || c.singleConductor()));
        }))
        return nullptr;
    Cable cable;
    cable.id = newId();
    cable.label = nextCableLabel(h, coax ? QStringLiteral("CX") : QStringLiteral("SH"));
    cable.wireIds = {wireId};
    cable.twisted = false;
    cable.coax = coax;
    if (coax)
        cable.source = CableSource::Bought;
    auto macro = std::make_unique<QUndoCommand>(coax ? Tr::tr("Make coax cable") : Tr::tr("Shield wire"));
    cable.shieldWireId = addShieldFor(model, cable, atA, atB, sheetId, macro.get());
    if (newCableId)
        *newCableId = cable.id;
    new AddEntityCommand<Cable>(model, std::move(cable), Placements{}, {}, macro.get());
    return macro;
}

bool canCutWire(const Harness &harness, const QString &wireId)
{
    return std::none_of(harness.cables.begin(), harness.cables.end(),
                        [&](const Cable &c) { return c.singleConductor() && c.contains(wireId); });
}

std::unique_ptr<QUndoCommand> removeShieldWire(HarnessModel *model, const QString &cableId)
{
    const Cable *current = model->find<Cable>(cableId);
    if (!current || !current->shielded())
        return nullptr;
    // Its bare ends go too, unless other wires use them.
    const QSet<QString> ends = bareEndsOnlyOn(model, current->shieldWireId);
    auto command = removeItems(model, {}, {}, ends, {current->shieldWireId});
    command->setText(Tr::tr("Remove shield wire"));
    return command;
}

std::unique_ptr<QUndoCommand> settleNewLines(HarnessModel *model, const Connector &before)
{
    const Connector *current = model->find<Connector>(before.id);
    if (!current)
        return nullptr;
    const Connector &c = *current;
    QSet<QString> old;
    for (const Pin &p : before.pins)
        old.insert(p.id);
    auto macro = std::make_unique<QUndoCommand>(Tr::tr("Set lines in contact"));
    std::vector<PinSpan> grown; // contacts with an old pin and a new one
    for (const PinSpan &span : cavities(c.pins)) {
        size_t kept = 0;
        for (size_t i = span.first; i < span.first + span.count; ++i)
            kept += old.contains(c.pins[i].id) ? 1 : 0;
        if (kept > 0 && kept < span.count)
            grown.push_back(span);
    }
    if (const SchematicPlacement *placement = model->placement(c.id); placement && !placement->shownPins.empty()) {
        SchematicPlacement updated = *placement;
        for (auto &[sheet, shown] : updated.shownPins) {
            for (const PinSpan &span : grown) {
                QStringList added;
                bool any = false;
                for (size_t i = span.first; i < span.first + span.count; ++i) {
                    any = any || shown.contains(c.pins[i].id);
                    if (!old.contains(c.pins[i].id))
                        added << c.pins[i].id;
                }
                if (any)
                    shown << added;
            }
        }
        if (!(updated == *placement))
            new SetPlacementsCommand(model, {{c.id, updated}}, {}, macro.get());
    }
    const Harness &h = model->harness();
    std::map<QString, Wire> landed;
    QSet<QString> bare;
    for (const Cable &cable : h.cables) {
        const Wire *shield = model->find<Wire>(cable.shieldWireId);
        const Wire *first = cable.wireIds.empty() ? nullptr : model->find<Wire>(cable.wireIds.front());
        if (!shield || !first)
            continue;
        const QSet<QString> loose = bareEndsOnlyOn(model, shield->id);
        for (const bool endB : {false, true}) {
            const auto *pin = std::get_if<PinRef>(endB ? &first->endB : &first->endA);
            const auto *end = std::get_if<FreeEndRef>(endB ? &shield->endB : &shield->endA);
            if (!pin || pin->connectorId != c.id || !end || !loose.contains(end->freeEndId)
                || !inOneContact(h, cable, c, pin->pinId))
                continue;
            const QString shell = shieldPinFor(c, pin->pinId);
            if (shell.isEmpty() || old.contains(shell))
                continue;
            Wire &updated = landed.try_emplace(shield->id, *shield).first->second;
            (endB ? updated.endB : updated.endA) = PinRef{c.id, shell};
            (endB ? updated.leadB : updated.leadA) = WireLead::Auto;
            updated.routeSegmentIds.clear();
            bare.insert(end->freeEndId);
        }
    }
    for (const auto &[id, wire] : landed)
        new UpdateEntityCommand<Wire>(model, wire, {}, macro.get());
    clearLayoutRefs(model, bare, macro.get());
    for (auto it = h.freeEnds.rbegin(); it != h.freeEnds.rend(); ++it)
        if (bare.contains(it->id))
            new RemoveEntityCommand<FreeEnd>(model, it->id, {}, macro.get());
    return macro->childCount() > 0 ? std::move(macro) : nullptr;
}

std::vector<Pin> resizedPins(const std::vector<Pin> &pins, int count)
{
    count = std::clamp(count, kMinPins, kMaxPins);
    const std::vector<PinSpan> spans = cavities(pins);
    const size_t kept = size_t(count) < spans.size() ? spans[size_t(count)].first : pins.size();
    std::vector<Pin> result(pins.begin(), pins.begin() + std::ptrdiff_t(kept));
    for (int n = int(spans.size()); n < count && result.size() < size_t(kMaxPins); ++n) {
        Pin pin;
        pin.id = newId();
        pin.label = result.empty() ? QStringLiteral("1") : nextPinLabel(result.back().label);
        result.push_back(std::move(pin));
    }
    return result;
}

// ---- Schematic sheets ----------------------------------------------------------

namespace {

bool isSheetItem(const HarnessModel *model, const QString &key)
{
    return model->find<Connector>(key) || model->find<Splice>(key) || model->find<FreeEnd>(key);
}

bool isWireSheetEntry(const HarnessModel *model, const QString &key)
{
    static const QString suffix = Schematic::wireSheetKey({});
    return key.endsWith(suffix) && model->find<Wire>(key.chopped(suffix.size()));
}

// Pins a connector shows per sheet (SchematicPlacement::shownPins) once each of its sheets
// moves to `sheetFor(sheet)`. A sheet the item was on already keeps its own setting.
template<typename SheetFor>
std::map<QString, QStringList> movedShownPins(const SchematicPlacement &placement, const QString &resolvedHome,
                                             SheetFor sheetFor)
{
    const auto before = placement.sheetPositions(resolvedHome);
    auto wasOn = [&](const QString &sheet) {
        return std::any_of(before.begin(), before.end(), [&](const auto &p) { return p.first == sheet; });
    };
    std::map<QString, QStringList> moved;
    for (const auto &[sheet, pins] : placement.shownPins) {
        const QString target = sheetFor(sheet);
        if (target == sheet || !wasOn(target))
            moved[target] = pins;
    }
    return moved;
}

// Child commands that put every sheet item (and wire's own sheet) on `sheetFor(sheet)` for
// each sheet it is on once the list is `newSheets`, then set the list. Sheet ids are only
// rewritten where the new list would resolve them differently.
template<typename SheetFor>
void addSheetChange(HarnessModel *model, std::vector<SchematicSheet> newSheets, SheetFor sheetFor,
                    QUndoCommand *parent)
{
    const Schematic &old = model->harness().schematic;
    Schematic after;
    after.sheets = newSheets;
    // `current` as stored, `wanted` as resolved: keep `current` when it still means `wanted`.
    auto stored = [&](const QString &current, const QString &wanted) {
        const bool known = current.isEmpty()
                           || std::any_of(newSheets.begin(), newSheets.end(),
                                          [&](const SchematicSheet &s) { return s.id == current; });
        return known && after.resolvedSheetId(current) == wanted ? current : wanted;
    };
    std::map<QString, std::optional<SchematicPlacement>> placements;
    for (const auto &[key, placement] : old.placements) {
        SchematicPlacement moved = placement;
        // Items, wire routes (kept per sheet) and the sheets a wire is drawn on.
        if (isSheetItem(model, key) || isWireSheetEntry(model, key) || model->find<Wire>(key)) {
            std::vector<std::pair<QString, QPointF>> positions;
            for (const auto &[sheet, pos] : placement.sheetPositions(old.resolvedSheetId(placement.sheetId))) {
                const QString target = sheetFor(sheet);
                if (std::none_of(positions.begin(), positions.end(), [&](const auto &p) { return p.first == target; }))
                    positions.emplace_back(target, pos);
            }
            moved.shownPins = movedShownPins(placement, old.resolvedSheetId(placement.sheetId), sheetFor);
            moved.setSheetPositions(positions);
            moved.sheetId = stored(placement.sheetId, moved.sheetId);
        } else {
            continue;
        }
        if (!(moved == placement))
            placements[key] = moved;
    }
    if (!placements.empty())
        new SetPlacementsCommand(model, placements, {}, parent);
    for (const Note &note : model->harness().notes) {
        if (note.canvas != NoteCanvas::Schematic)
            continue;
        const QString id = stored(note.sheetId, sheetFor(old.resolvedSheetId(note.sheetId)));
        if (id != note.sheetId) {
            Note moved = note;
            moved.sheetId = id;
            new UpdateEntityCommand<Note>(model, std::move(moved), {}, parent);
        }
    }
    new SetSheetsCommand(model, std::move(newSheets), {}, parent);
}

QString unchanged(const QString &sheetId)
{
    return sheetId;
}

bool hasSheet(const Schematic &schematic, const QString &sheetId)
{
    return std::any_of(schematic.sheets.begin(), schematic.sheets.end(),
                       [&](const SchematicSheet &s) { return s.id == sheetId; });
}

} // namespace

std::unique_ptr<QUndoCommand> addSheet(HarnessModel *model, QString *newSheetId)
{
    std::vector<SchematicSheet> sheets = model->harness().schematic.sheets;
    sheets.push_back(SchematicSheet{newId(), {}, {}});
    if (newSheetId)
        *newSheetId = sheets.back().id;
    return std::make_unique<SetSheetsCommand>(model, std::move(sheets), Tr::tr("Add sheet"));
}

std::unique_ptr<QUndoCommand> renameSheet(HarnessModel *model, const QString &sheetId, const QString &name)
{
    std::vector<SchematicSheet> sheets = model->harness().schematic.sheets;
    const auto it = std::find_if(sheets.begin(), sheets.end(), [&](const SchematicSheet &s) { return s.id == sheetId; });
    if (it == sheets.end() || it->name == name.trimmed())
        return nullptr;
    it->name = name.trimmed();
    return std::make_unique<SetSheetsCommand>(model, std::move(sheets), Tr::tr("Rename sheet"));
}

std::unique_ptr<QUndoCommand> removeSheet(HarnessModel *model, const QString &sheetId)
{
    std::vector<SchematicSheet> sheets = model->harness().schematic.sheets;
    const auto it = std::find_if(sheets.begin(), sheets.end(), [&](const SchematicSheet &s) { return s.id == sheetId; });
    if (it == sheets.end() || sheets.size() < 2)
        return nullptr;
    const QString target = it == sheets.begin() ? std::next(it)->id : std::prev(it)->id;
    sheets.erase(it);
    auto macro = std::make_unique<QUndoCommand>(Tr::tr("Delete sheet"));
    addSheetChange(model, std::move(sheets),
                   [&](const QString &current) { return current == sheetId ? target : current; }, macro.get());
    return macro;
}

std::unique_ptr<QUndoCommand> moveSheet(HarnessModel *model, const QString &sheetId, int toIndex)
{
    std::vector<SchematicSheet> sheets = model->harness().schematic.sheets;
    const auto it = std::find_if(sheets.begin(), sheets.end(), [&](const SchematicSheet &s) { return s.id == sheetId; });
    if (it == sheets.end())
        return nullptr;
    const int from = int(it - sheets.begin());
    const int to = std::clamp(toIndex, 0, int(sheets.size()) - 1);
    if (from == to)
        return nullptr;
    const SchematicSheet sheet = *it;
    sheets.erase(it);
    sheets.insert(sheets.begin() + to, sheet);
    auto macro = std::make_unique<QUndoCommand>(Tr::tr("Move sheet"));
    addSheetChange(model, std::move(sheets), unchanged, macro.get());
    return macro;
}

std::unique_ptr<QUndoCommand> moveToSheet(HarnessModel *model, const QSet<QString> &placementKeys,
                                          const QSet<QString> &noteIds, const QString &fromSheetId,
                                          const QString &toSheetId)
{
    const Schematic &schematic = model->harness().schematic;
    const QString from = schematic.resolvedSheetId(fromSheetId);
    if (!hasSheet(schematic, toSheetId) || from == toSheetId)
        return nullptr;
    auto macro = std::make_unique<QUndoCommand>(Tr::tr("Move to sheet"));
    Schematic after = schematic;
    std::map<QString, std::optional<SchematicPlacement>> placements;
    for (const QString &key : placementKeys) {
        if (!isSheetItem(model, key) || !schematic.isOnSheet(key, from))
            continue;
        const SchematicPlacement *old = model->placement(key);
        SchematicPlacement moved = old ? *old : SchematicPlacement{};
        std::vector<std::pair<QString, QPointF>> positions;
        const bool alreadyThere = schematic.isOnSheet(key, toSheetId);
        for (const auto &[sheet, pos] : moved.sheetPositions(schematic.resolvedSheetId(moved.sheetId))) {
            if (sheet != from)
                positions.emplace_back(sheet, pos);
            else if (!alreadyThere)
                positions.emplace_back(toSheetId, pos); // keeps its place in the list (home stays home)
        }
        moved.shownPins = movedShownPins(moved, schematic.resolvedSheetId(moved.sheetId),
                                         [&](const QString &sheet) { return sheet == from ? toSheetId : sheet; });
        moved.setSheetPositions(positions);
        placements[key] = moved;
        after.placements[key] = moved;
    }
    // Wires drawn on the old sheet move along when both ends are now on the new one.
    for (const Wire &w : model->harness().wires) {
        const QString key = Schematic::wireSheetKey(w.id);
        const SchematicPlacement *own = model->placement(key);
        if (!own || !schematic.isOnSheet(key, from) || !after.isOnSheet(wireEndItemId(w.endA), toSheetId)
            || !after.isOnSheet(wireEndItemId(w.endB), toSheetId))
            continue;
        std::vector<std::pair<QString, QPointF>> sheets;
        for (const auto &[sheet, pos] : own->sheetPositions(schematic.resolvedSheetId(own->sheetId))) {
            const QString target = sheet == from ? toSheetId : sheet;
            if (std::none_of(sheets.begin(), sheets.end(), [&](const auto &p) { return p.first == target; }))
                sheets.emplace_back(target, pos);
        }
        SchematicPlacement moved = *own;
        moved.setSheetPositions(sheets);
        placements[key] = moved;
    }
    if (!placements.empty())
        new SetPlacementsCommand(model, placements, {}, macro.get());
    for (const QString &id : noteIds) {
        const Note *note = model->find<Note>(id);
        if (!note || note->canvas != NoteCanvas::Schematic || schematic.resolvedSheetId(note->sheetId) != from)
            continue;
        Note moved = *note;
        moved.sheetId = toSheetId;
        new UpdateEntityCommand<Note>(model, std::move(moved), {}, macro.get());
    }
    if (macro->childCount() == 0)
        return nullptr;
    return macro;
}


std::unique_ptr<QUndoCommand> showOnSheet(HarnessModel *model, const std::map<QString, QPointF> &positions,
                                          const QSet<QString> &wireIds, const QString &sheetId)
{
    const Harness &h = model->harness();
    const Schematic &schematic = h.schematic;
    if (!hasSheet(schematic, sheetId))
        return nullptr;
    std::map<QString, std::optional<SchematicPlacement>> placements;
    Schematic after = schematic;
    for (const auto &[key, position] : positions) {
        if (!isSheetItem(model, key) || schematic.isOnSheet(key, sheetId))
            continue;
        SchematicPlacement placement;
        if (const SchematicPlacement *old = model->placement(key)) {
            placement = *old;
            placement.setPositionOn(schematic.resolvedSheetId(old->sheetId), sheetId, position);
        } else {
            placement.position = position;
            placement.sheetId = sheetId;
        }
        placements[key] = placement;
        after.placements[key] = placement;
    }
    // Wires too, where both their ends are shown there (now or by this command).
    for (const Wire &w : h.wires) {
        if (!wireIds.contains(w.id) || wireSheets(h, w).drawnOn(sheetId)
            || !after.isOnSheet(wireEndItemId(w.endA), sheetId) || !after.isOnSheet(wireEndItemId(w.endB), sheetId))
            continue;
        placements[Schematic::wireSheetKey(w.id)] = wireSheetsWith(h, w, sheetId);
    }
    if (placements.empty())
        return nullptr;
    return std::make_unique<SetPlacementsCommand>(model, placements, Tr::tr("Show on sheet"));
}

std::unique_ptr<QUndoCommand> removeFromSheet(HarnessModel *model, const QSet<QString> &placementKeys,
                                              const QSet<QString> &wireIds, const QString &sheetId)
{
    const Harness &h = model->harness();
    const Schematic &schematic = h.schematic;
    const QString sheet = schematic.resolvedSheetId(sheetId);
    std::map<QString, std::optional<SchematicPlacement>> placements;
    for (const QString &key : placementKeys) {
        const SchematicPlacement *old = model->placement(key);
        if (!old || !isSheetItem(model, key) || !schematic.isOnSheet(key, sheet) || schematic.sheetsOf(key).size() < 2)
            continue;
        std::vector<std::pair<QString, QPointF>> positions = old->sheetPositions(schematic.resolvedSheetId(old->sheetId));
        std::erase_if(positions, [&](const auto &p) { return p.first == sheet; });
        SchematicPlacement placement = *old;
        placement.setSheetPositions(positions);
        placements[key] = placement;
    }
    for (const Wire &w : h.wires) {
        const QString key = Schematic::wireSheetKey(w.id);
        const SchematicPlacement *old = model->placement(key);
        if (!wireIds.contains(w.id) || !old || wireSheets(h, w).sheets.size() < 2 || !schematic.isOnSheet(key, sheet))
            continue;
        std::vector<std::pair<QString, QPointF>> sheets = old->sheetPositions(schematic.resolvedSheetId(old->sheetId));
        std::erase_if(sheets, [&](const auto &p) { return p.first == sheet; });
        SchematicPlacement placement = *old;
        placement.setSheetPositions(sheets); // not empty: drawn on two or more of its sheets
        placements[key] = placement;
    }
    if (placements.empty())
        return nullptr;
    return std::make_unique<SetPlacementsCommand>(model, placements, Tr::tr("Remove from sheet"));
}

namespace {

// Runs commands built elsewhere as one undo step: redo in order, undo in reverse.
class ChainCommand : public QUndoCommand
{
public:
    explicit ChainCommand(const QString &text)
        : QUndoCommand(text)
    {
    }
    void add(std::unique_ptr<QUndoCommand> command)
    {
        if (command)
            m_commands.push_back(std::move(command));
    }
    void redo() override
    {
        for (const auto &command : m_commands)
            command->redo();
    }
    void undo() override
    {
        for (auto it = m_commands.rbegin(); it != m_commands.rend(); ++it)
            (*it)->undo();
    }

private:
    std::vector<std::unique_ptr<QUndoCommand>> m_commands;
};

// The entries of `assembly` that `library` lacks.
Library missingParts(const Library &assembly, const Library &library)
{
    Library missing;
    for (const WireType &t : assembly.wireTypes)
        if (!library.wireType(t.id))
            missing.wireTypes.push_back(t);
    for (const Sleeving &s : assembly.sleevings)
        if (!library.sleeving(s.id))
            missing.sleevings.push_back(s);
    for (const ConnectorPart &p : assembly.connectorParts)
        if (!library.connectorPart(p.partNumber))
            missing.connectorParts.push_back(p);
    for (const PinPart &p : assembly.pinParts)
        if (!library.pinPart(p.kind, p.partNumber))
            missing.pinParts.push_back(p);
    for (const BootPart &p : assembly.bootParts)
        if (!library.bootPart(p.partNumber))
            missing.bootParts.push_back(p);
    for (const IdentPart &p : assembly.identParts)
        if (!library.identPart(p.digit, p.partNumber))
            missing.identParts.push_back(p);
    for (const CoaxPart &p : assembly.coaxParts)
        if (!library.coaxPart(p.partNumber))
            missing.coaxParts.push_back(p);
    for (const SplicePart &p : assembly.spliceParts)
        if (!library.splicePart(p.partNumber))
            missing.spliceParts.push_back(p);
    return missing;
}

} // namespace

std::unique_ptr<QUndoCommand> insertAssembly(HarnessModel *model, Harness assembly, QPointF center,
                                             QSet<QString> *newItemIds, const QString &sheetId,
                                             const QString &text)
{
    const QString name = assembly.info.name;
    prepareAssembly(assembly, model->harness());
    // Centre the items (connectors, splices, free ends) on `center`. Min/max by hand:
    // QRectF::united() skips the zero-size rectangles of single points.
    QPointF low, high;
    bool any = false;
    auto include = [&](const QString &id) {
        const auto it = assembly.schematic.placements.find(id);
        if (it == assembly.schematic.placements.end())
            return;
        const QPointF p = it->second.position;
        low = any ? QPointF(std::min(low.x(), p.x()), std::min(low.y(), p.y())) : p;
        high = any ? QPointF(std::max(high.x(), p.x()), std::max(high.y(), p.y())) : p;
        any = true;
    };
    for (const Connector &c : assembly.connectors)
        include(c.id);
    for (const Splice &s : assembly.splices)
        include(s.id);
    for (const FreeEnd &f : assembly.freeEnds)
        include(f.id);
    // Whole grid steps, so the items stay on the grid they were drawn on.
    const QPointF wanted = center - (low + high) / 2;
    const QPointF offset(std::round(wanted.x() / kCanvasGrid) * kCanvasGrid, std::round(wanted.y() / kCanvasGrid) * kCanvasGrid);
    const Library missing = missingParts(assembly.library, model->library());

    auto chain = std::make_unique<ChainCommand>(!text.isEmpty()  ? text
                                                : name.isEmpty() ? Tr::tr("Insert assembly")
                                                                 : Tr::tr("Insert assembly %1").arg(name));
    if (!missing.isEmpty())
        chain->add(std::make_unique<SetEmbeddedLibraryCommand>(model, mergeLibraries(model->harness().library, missing)));
    chain->add(pasteFragment(model, std::move(assembly), offset, newItemIds, sheetId));
    return chain;
}

} // namespace tbh::app
