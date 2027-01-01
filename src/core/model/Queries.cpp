// SPDX-License-Identifier: GPL-3.0-or-later
#include "model/Queries.h"

#include "model/Contacts.h"
#include "model/PinLabels.h"

#include <QCoreApplication>
#include <QLocale>
#include <QSet>

#include <algorithm>

namespace tbh {

namespace {
// Translation context for this file (picked up by lupdate).
class Tr
{
    Q_DECLARE_TR_FUNCTIONS(tbh::Queries)
};
} // namespace

namespace {

template<typename Pred>
std::vector<QString> wiresWhere(const Harness &harness, Pred touches)
{
    std::vector<QString> ids;
    for (const Wire &w : harness.wires) {
        if (touches(w.endA) || touches(w.endB))
            ids.push_back(w.id);
    }
    return ids;
}

} // namespace

std::vector<const Cable *> cablesOfWire(const Harness &harness, const QString &wireId)
{
    std::vector<const Cable *> result;
    for (const Cable &c : harness.cables) {
        if (c.contains(wireId))
            result.push_back(&c);
    }
    return result;
}

void pruneCables(Harness &harness)
{
    QSet<QString> wires;
    for (const Wire &w : harness.wires)
        wires.insert(w.id);
    for (Cable &c : harness.cables) {
        std::erase_if(c.wireIds, [&](const QString &id) { return !wires.contains(id); });
        if (!c.shieldWireId.isEmpty() && !wires.contains(c.shieldWireId))
            c.shieldWireId.clear();
    }
    std::erase_if(harness.cables, [](const Cable &c) {
        return c.wireIds.empty() || (c.wireIds.size() < 2 && !c.coax && !c.shielded());
    });
    for (Cable &c : harness.cables) {
        if (c.singleConductor())
            c.twisted = false; // nothing left to twist with
    }
}

std::vector<QString> wiresOnConnector(const Harness &harness, const QString &connectorId)
{
    return wiresWhere(harness, [&](const WireEnd &end) {
        const auto *pin = std::get_if<PinRef>(&end);
        return pin && pin->connectorId == connectorId;
    });
}

std::vector<QString> wiresOnPins(const Harness &harness, const QString &connectorId,
                                 const QSet<QString> &pinIds)
{
    return wiresWhere(harness, [&](const WireEnd &end) {
        const auto *pin = std::get_if<PinRef>(&end);
        return pin && pin->connectorId == connectorId && pinIds.contains(pin->pinId);
    });
}

std::vector<QString> wiresOnSplice(const Harness &harness, const QString &spliceId)
{
    return wiresWhere(harness, [&](const WireEnd &end) {
        const auto *splice = std::get_if<SpliceRef>(&end);
        return splice && splice->spliceId == spliceId;
    });
}

std::vector<QString> wiresOnFreeEnd(const Harness &harness, const QString &freeEndId)
{
    return wiresWhere(harness, [&](const WireEnd &end) {
        const auto *free = std::get_if<FreeEndRef>(&end);
        return free && free->freeEndId == freeEndId;
    });
}

const std::vector<ConnectionPoint> *storedConnectionPoints(const Harness &harness, const WireEnd &end)
{
    if (const auto *s = std::get_if<SpliceRef>(&end)) {
        const auto it = std::find_if(harness.splices.begin(), harness.splices.end(),
                                     [&](const Splice &splice) { return splice.id == s->spliceId; });
        return it == harness.splices.end() ? nullptr : &it->points;
    }
    if (const auto *f = std::get_if<FreeEndRef>(&end)) {
        const FreeEnd *free = findFreeEnd(harness, f->freeEndId);
        return free ? &free->points : nullptr;
    }
    return nullptr;
}

std::vector<ConnectionPoint> connectionPoints(const Harness &harness, const WireEnd &end)
{
    const std::vector<ConnectionPoint> *stored = storedConnectionPoints(harness, end);
    if (!stored)
        return {};
    const std::vector<QString> there = wiresWhere(harness, [&](const WireEnd &e) { return e == end; });
    std::vector<ConnectionPoint> points = *stored;
    QSet<QString> placed;
    for (ConnectionPoint &p : points) {
        if (p.wireId.isEmpty())
            continue;
        if (placed.contains(p.wireId) || std::find(there.begin(), there.end(), p.wireId) == there.end()) {
            p.wireId.clear(); // the wire went away (or is named twice): the point is spare again
            continue;
        }
        p.circuitText.clear(); // a wired point's circuit is the wire's name
        placed.insert(p.wireId);
    }
    std::vector<QString> unplaced;
    for (const QString &id : there) {
        if (!placed.contains(id))
            unplaced.push_back(id);
    }
    auto next = unplaced.begin();
    for (ConnectionPoint &p : points) {
        if (next == unplaced.end())
            break;
        if (p.wireId.isEmpty() && p.circuitText.isEmpty())
            p.wireId = *next++;
    }
    for (; next != unplaced.end(); ++next)
        points.push_back(ConnectionPoint{*next, {}});
    return points;
}

QHash<QString, int> flagNoteNumbers(const Harness &harness)
{
    QHash<QString, int> numbers;
    for (const Note &note : harness.notes) {
        if (note.flag && note.canvas == NoteCanvas::Layout)
            numbers.insert(note.id, int(numbers.size()) + 1);
    }
    return numbers;
}

std::vector<std::pair<int, QString>> flagNotesInOrder(const Harness &harness)
{
    std::vector<std::pair<int, QString>> notes;
    for (const Note &note : harness.notes) {
        if (note.flag && note.canvas == NoteCanvas::Layout)
            notes.emplace_back(int(notes.size()) + 1, note.text);
    }
    return notes;
}

std::vector<ConnectionPointRow> connectionPointRows(const Harness &harness, const WireEnd &end)
{
    std::vector<ConnectionPointRow> rows;
    int number = 0;
    for (const ConnectionPoint &p : connectionPoints(harness, end)) {
        ConnectionPointRow row;
        row.number = ++number;
        row.circuit = p.circuitText;
        const auto wire = std::find_if(harness.wires.begin(), harness.wires.end(),
                                       [&](const Wire &w) { return w.id == p.wireId; });
        if (!p.wireId.isEmpty() && wire != harness.wires.end()) {
            row.wireId = wire->id;
            row.circuitId = wire->circuitId;
            row.circuit = wire->name;
            const bool farIsB = wire->endA == end;
            row.wiredTo = describeWireEnd(harness, farIsB ? wire->endB : wire->endA);
            const WireSheets sheets = wireSheets(harness, *wire);
            if (sheets.sheets.empty()) {
                const QString far = farIsB ? sheets.tagSheetB : sheets.tagSheetA;
                if (!far.isEmpty())
                    row.otherSheet = sheetDisplayName(harness.schematic, harness.schematic.sheetIndex(far));
            }
        }
        rows.push_back(row);
    }
    return rows;
}

QStringList connectionPointLines(const Harness &harness, const WireEnd &end)
{
    QStringList lines;
    for (const ConnectionPointRow &row : connectionPointRows(harness, end)) {
        if (row.wireId.isEmpty()) {
            lines << (row.circuit.isEmpty() ? Tr::tr("%1: spare").arg(row.number)
                                            : Tr::tr("%1: spare (%2)").arg(row.number).arg(row.circuit));
            continue;
        }
        QStringList circuit;
        if (!row.circuitId.isEmpty())
            circuit << row.circuitId;
        if (!row.circuit.isEmpty())
            circuit << row.circuit;
        QString line = Tr::tr("%1: %2 \u2192 %3").arg(row.number).arg(circuit.join(u' '), row.wiredTo);
        if (!row.otherSheet.isEmpty())
            line += Tr::tr(" (%1)").arg(row.otherSheet);
        lines << line;
    }
    return lines;
}

const FreeEnd *findFreeEnd(const Harness &harness, const QString &id)
{
    const auto it = std::find_if(harness.freeEnds.begin(), harness.freeEnds.end(),
                                 [&](const FreeEnd &f) { return f.id == id; });
    return it == harness.freeEnds.end() ? nullptr : &*it;
}

QString freeEndKindName(FreeEndKind kind)
{
    switch (kind) {
    case FreeEndKind::FlyingLead:
        return Tr::tr("Flying lead");
    case FreeEndKind::Eyelet:
        return Tr::tr("Eyelet");
    case FreeEndKind::RingTerminal:
        return Tr::tr("Ring terminal");
    case FreeEndKind::Bare:
        return Tr::tr("Bare end");
    case FreeEndKind::Cut:
        return Tr::tr("Cut");
    }
    return {};
}

QString describeFreeEnd(const FreeEnd &end)
{
    const QString kind = freeEndKindName(end.kind);
    return end.label.isEmpty() ? kind : QStringLiteral("%1 %2").arg(kind, end.label);
}

LayoutNodeType layoutNodeTypeFor(FreeEndKind kind)
{
    return kind == FreeEndKind::Eyelet || kind == FreeEndKind::RingTerminal ? LayoutNodeType::Eyelet
                                                                            : LayoutNodeType::FlyingLead;
}

bool isLoomPoint(const Harness &harness, const LayoutNode &node)
{
    if (node.refId.isEmpty())
        return false;
    if (node.type == LayoutNodeType::Splice)
        return true;
    const FreeEnd *free = findFreeEnd(harness, node.refId);
    return free && free->kind == FreeEndKind::Cut;
}

std::vector<QString> wiresAtLayoutNode(const Harness &harness, const LayoutNode &node)
{
    QSet<QString> refs{node.refId};
    for (const QString &id : node.sharedRefIds)
        refs.insert(id);
    refs.remove(QString());
    std::vector<QString> ids;
    for (const Wire &w : harness.wires) {
        if (refs.contains(wireEndItemId(w.endA)) || refs.contains(wireEndItemId(w.endB)))
            ids.push_back(w.id);
    }
    return ids;
}

namespace {

// With `editable`, nullptr too if the pinout is locked (#31): its circuits are not to change.
Pin *findPin(Harness &harness, const WireEnd &end, bool editable = false)
{
    const auto *ref = std::get_if<PinRef>(&end);
    if (!ref)
        return nullptr;
    for (Connector &c : harness.connectors) {
        if (c.id != ref->connectorId || (editable && c.pinoutLocked))
            continue;
        for (Pin &p : c.pins) {
            if (p.id == ref->pinId)
                return &p;
        }
    }
    return nullptr;
}

// The nets of the listed wires: each is the wire plus every wire reachable through splices
// (connector pins end a net). A wire already in an earlier net does not start another.
// Unknown wire ids are skipped.
std::vector<std::vector<Wire *>> circuitNets(Harness &harness, const std::vector<QString> &wireIds)
{
    std::vector<std::vector<Wire *>> nets;
    QSet<QString> done; // wires already handled as part of an earlier net
    for (const QString &id : wireIds) {
        if (done.contains(id))
            continue;
        std::vector<Wire *> net;
        std::vector<QString> pendingSplices;
        QSet<QString> seenSplices;
        auto addWire = [&](Wire &w) {
            if (done.contains(w.id))
                return;
            done.insert(w.id);
            net.push_back(&w);
            for (const WireEnd *end : {&w.endA, &w.endB}) {
                if (const auto *s = std::get_if<SpliceRef>(end)) {
                    if (!seenSplices.contains(s->spliceId)) {
                        seenSplices.insert(s->spliceId);
                        pendingSplices.push_back(s->spliceId);
                    }
                }
            }
        };
        const auto seed = std::find_if(harness.wires.begin(), harness.wires.end(),
                                       [&](const Wire &w) { return w.id == id; });
        if (seed == harness.wires.end())
            continue;
        addWire(*seed);
        while (!pendingSplices.empty()) {
            const QString spliceId = pendingSplices.back();
            pendingSplices.pop_back();
            for (Wire &w : harness.wires) {
                const auto *a = std::get_if<SpliceRef>(&w.endA);
                const auto *b = std::get_if<SpliceRef>(&w.endB);
                if ((a && a->spliceId == spliceId) || (b && b->spliceId == spliceId))
                    addWire(w);
            }
        }
        nets.push_back(std::move(net));
    }
    return nets;
}

} // namespace

bool namesCircuit(const QString &circuitText)
{
    const QString text = circuitText.trimmed();
    return !text.isEmpty() && text.compare(u"N/C", Qt::CaseInsensitive) != 0
           && text.compare(u"Not documented", Qt::CaseInsensitive) != 0;
}

CircuitTextFill fillEmptyCircuitText(Harness &harness, const std::vector<QString> &wireIds)
{
    CircuitTextFill changed;
    for (const std::vector<Wire *> &net : circuitNets(harness, wireIds)) {
        // The net's text: the first non-empty pin text, seed wire's own pins first.
        QString text;
        for (const Wire *w : net) {
            for (const WireEnd *end : {&w->endA, &w->endB}) {
                const Pin *p = findPin(harness, *end);
                if (p && namesCircuit(p->circuitText) && text.isEmpty())
                    text = p->circuitText;
            }
        }
        if (text.isEmpty())
            continue;

        for (Wire *w : net) {
            for (const WireEnd *end : {&w->endA, &w->endB}) {
                Pin *p = findPin(harness, *end, true);
                if (p && !namesCircuit(p->circuitText)) {
                    p->circuitText = text;
                    changed.connectorIds.insert(std::get<PinRef>(*end).connectorId);
                }
            }
            if (w->name.isEmpty()) {
                // Prefer the wire's own pin text (may differ from the net's text when a
                // pin was renamed); fall back to the net's text.
                QString name = text;
                for (const WireEnd *end : {&w->endA, &w->endB}) {
                    const Pin *p = findPin(harness, *end);
                    if (p && namesCircuit(p->circuitText)) { // a locked pin may have none
                        name = p->circuitText;
                        break;
                    }
                }
                w->name = name;
                changed.wireIds.insert(w->id);
            }
        }
    }
    return changed;
}

CircuitTextFill renameCircuitText(Harness &harness, const std::vector<QString> &wireIds,
                                  const QString &oldText, const QString &newText)
{
    CircuitTextFill changed;
    if (oldText.isEmpty() || newText.isEmpty() || oldText == newText)
        return changed;
    for (const std::vector<Wire *> &net : circuitNets(harness, wireIds)) {
        for (Wire *w : net) {
            for (const WireEnd *end : {&w->endA, &w->endB}) {
                Pin *p = findPin(harness, *end, true);
                if (p && p->circuitText == oldText) {
                    p->circuitText = newText;
                    changed.connectorIds.insert(std::get<PinRef>(*end).connectorId);
                }
            }
            if (w->name == oldText) {
                w->name = newText;
                changed.wireIds.insert(w->id);
            }
        }
    }
    return changed;
}

QString describeWireEnd(const Harness &harness, const WireEnd &end)
{
    if (const auto *pinRef = std::get_if<PinRef>(&end)) {
        for (const Connector &c : harness.connectors) {
            if (c.id != pinRef->connectorId)
                continue;
            for (const Pin &p : c.pins) {
                if (p.id == pinRef->pinId)
                    return QStringLiteral("%1 : %2").arg(c.label, pinName(p));
            }
            return QStringLiteral("%1 : ?").arg(c.label);
        }
        return Tr::tr("(missing connector)");
    }
    if (const auto *spliceRef = std::get_if<SpliceRef>(&end)) {
        for (const Splice &s : harness.splices) {
            if (s.id == spliceRef->spliceId)
                return s.label;
        }
        return Tr::tr("(missing splice)");
    }
    const auto &freeRef = std::get<FreeEndRef>(end);
    if (const FreeEnd *free = findFreeEnd(harness, freeRef.freeEndId))
        return describeFreeEnd(*free);
    return Tr::tr("(missing free end)");
}

QString describeWire(const Harness &harness, const Wire &wire)
{
    const QString ends = QStringLiteral("%1 - %2").arg(describeWireEnd(harness, wire.endA),
                                                       describeWireEnd(harness, wire.endB));
    return wire.name.isEmpty() ? ends : QStringLiteral("%1 (%2)").arg(wire.name, ends);
}

QString gaugeText(const Gauge &gauge)
{
    const QString value = QString::number(gauge.value);
    return gauge.system == GaugeSystem::Awg ? QStringLiteral("%1 AWG").arg(value)
                                            : QStringLiteral("%1 mm²").arg(value);
}

std::optional<Gauge> parseGauge(const QString &text)
{
    QString t = text.trimmed().toLower();
    GaugeSystem system = GaugeSystem::Awg;
    for (const QString &suffix : {QStringLiteral("mm²"), QStringLiteral("mm2"), QStringLiteral("mm")}) {
        if (t.endsWith(suffix)) {
            t.chop(suffix.size());
            system = GaugeSystem::Mm2;
            break;
        }
    }
    if (system == GaugeSystem::Awg && t.endsWith(QLatin1StringView("awg")))
        t.chop(3);
    t = t.trimmed();
    bool ok = false;
    double value = QLocale().toDouble(t, &ok);
    if (!ok)
        value = QLocale::c().toDouble(t, &ok);
    if (!ok || (system == GaugeSystem::Mm2 && value <= 0))
        return std::nullopt;
    return Gauge{value, system};
}

QString wireRatingText(const std::optional<Gauge> &gauge, const std::optional<double> &mm2)
{
    const QString metric = mm2 ? gaugeText(Gauge{*mm2, GaugeSystem::Mm2}) : QString();
    if (!gauge)
        return metric;
    if (metric.isEmpty() || gauge->system == GaugeSystem::Mm2)
        return gaugeText(*gauge);
    return gaugeText(*gauge) + QStringLiteral(" / ") + metric;
}

bool parseWireRating(const QString &text, std::optional<Gauge> *gauge, std::optional<double> *mm2)
{
    gauge->reset();
    mm2->reset();
    const QStringList parts = text.split(u'/', Qt::SkipEmptyParts);
    if (text.trimmed().isEmpty())
        return true;
    if (parts.size() == 1) {
        *gauge = parseGauge(parts[0]);
        return gauge->has_value();
    }
    if (parts.size() != 2)
        return false;
    std::optional<Gauge> a = parseGauge(parts[0]);
    std::optional<Gauge> b = parseGauge(parts[1]);
    if (!a || !b || a->system == b->system)
        return false;
    if (a->system == GaugeSystem::Mm2)
        std::swap(a, b);
    *gauge = a;
    *mm2 = b->value;
    return true;
}

QString circuitIdForNumber(int number)
{
    return QStringLiteral("C%1").arg(number, 3, 10, QLatin1Char('0'));
}

QString nextCircuitId(const Harness &harness)
{
    return circuitIdForNumber(nextCircuitNumber(harness));
}

int nextCircuitNumber(const Harness &harness)
{
    int highest = 0;
    for (const Wire &w : harness.wires) {
        if (w.circuitId.size() < 2 || w.circuitId[0] != QLatin1Char('C'))
            continue;
        bool ok = false;
        const int number = QStringView(w.circuitId).mid(1).toInt(&ok);
        if (ok && number > 0 && std::all_of(w.circuitId.begin() + 1, w.circuitId.end(),
                                            [](QChar c) { return c.isDigit(); }))
            highest = std::max(highest, number);
    }
    return highest + 1;
}

std::vector<WireEndChoice> wireEndChoices(const Harness &harness)
{
    std::vector<WireEndChoice> choices;
    for (const Connector &c : harness.connectors) {
        for (const Pin &p : c.pins)
            choices.push_back({describeWireEnd(harness, PinRef{c.id, p.id}), PinRef{c.id, p.id}});
    }
    for (const Splice &s : harness.splices)
        choices.push_back({describeWireEnd(harness, SpliceRef{s.id}), SpliceRef{s.id}});
    for (const FreeEnd &f : harness.freeEnds)
        choices.push_back({describeWireEnd(harness, FreeEndRef{f.id}), FreeEndRef{f.id}});
    return choices;
}

std::optional<WireEnd> findWireEnd(const Harness &harness, const QString &text)
{
    auto key = [](QString s) {
        s.remove(QLatin1Char(' '));
        return s.toCaseFolded();
    };
    const QString wanted = key(text);
    if (wanted.isEmpty())
        return std::nullopt;
    for (const WireEndChoice &choice : wireEndChoices(harness)) {
        if (key(choice.text) == wanted)
            return choice.end;
    }
    // A cavity named without the line, "J1 : 5": the first line of its contact.
    for (const Connector &c : harness.connectors)
        for (const Pin &p : c.pins)
            if (!p.line.isEmpty() && !p.sameContact && key(c.label + u':' + p.label) == wanted)
                return PinRef{c.id, p.id};
    return std::nullopt;
}

namespace {

struct PinWire
{
    QString wireId;
    bool farIsB = false;
    WireEnd farEnd;
};

std::vector<PinWire> wiresOnPin(const Harness &harness, const PinRef &pin)
{
    std::vector<PinWire> result;
    for (const Wire &w : harness.wires) {
        if (w.endA == WireEnd(pin))
            result.push_back({w.id, true, w.endB});
        else if (w.endB == WireEnd(pin))
            result.push_back({w.id, false, w.endA});
    }
    return result;
}

} // namespace

QString pinConnectionsText(const Harness &harness, const PinRef &pin)
{
    QStringList names;
    for (const PinWire &w : wiresOnPin(harness, pin))
        names << describeWireEnd(harness, w.farEnd);
    return names.join(QStringLiteral(", "));
}

PinConnectionPlan planPinConnections(const Harness &harness, const PinRef &pin, const QString &text)
{
    PinConnectionPlan plan;
    std::vector<WireEnd> wanted;
    for (const QString &name : text.split(QLatin1Char(','), Qt::SkipEmptyParts)) {
        if (name.trimmed().isEmpty())
            continue;
        const std::optional<WireEnd> end = findWireEnd(harness, name);
        if (!end || *end == WireEnd(pin))
            plan.unknown << name.trimmed();
        else if (std::find(wanted.begin(), wanted.end(), *end) == wanted.end())
            wanted.push_back(*end);
    }
    if (!plan.unknown.isEmpty())
        return plan;
    std::vector<PinWire> leftOver;
    for (const PinWire &w : wiresOnPin(harness, pin)) {
        const auto kept = std::find(wanted.begin(), wanted.end(), w.farEnd);
        if (kept != wanted.end())
            wanted.erase(kept);
        else
            leftOver.push_back(w);
    }
    size_t i = 0;
    for (; i < leftOver.size() && i < wanted.size(); ++i)
        plan.moves.push_back({leftOver[i].wireId, leftOver[i].farIsB, wanted[i]});
    for (size_t j = i; j < wanted.size(); ++j)
        plan.adds.push_back(wanted[j]);
    for (size_t j = i; j < leftOver.size(); ++j)
        plan.removals.push_back(leftOver[j].wireId);
    return plan;
}

std::vector<LayoutRef> layoutRefs(const Harness &harness)
{
    std::vector<LayoutRef> refs;
    for (const Connector &c : harness.connectors)
        refs.push_back({c.id, LayoutNodeType::Connector, c.label});
    for (const Splice &s : harness.splices)
        refs.push_back({s.id, LayoutNodeType::Splice, s.label});
    for (const FreeEnd &f : harness.freeEnds) {
        // Unlabeled ends are told apart by the first wire on them.
        QString label = describeFreeEnd(f);
        if (f.label.isEmpty()) {
            for (const Wire &w : harness.wires) {
                const auto *a = std::get_if<FreeEndRef>(&w.endA);
                const auto *b = std::get_if<FreeEndRef>(&w.endB);
                if ((a && a->freeEndId == f.id) || (b && b->freeEndId == f.id)) {
                    const QString wireName = w.name.isEmpty() ? describeWireEnd(harness, a ? w.endB : w.endA) : w.name;
                    label = QStringLiteral("%1 (%2)").arg(label, wireName);
                    break;
                }
            }
        }
        refs.push_back({f.id, layoutNodeTypeFor(f.kind), label});
    }
    return refs;
}

QString layoutRefLabel(const Harness &harness, const QString &refId)
{
    if (refId.isEmpty())
        return {};
    for (const LayoutRef &ref : layoutRefs(harness)) {
        if (ref.refId == refId)
            return ref.label;
    }
    return {};
}

QString sheetDisplayName(const Schematic &schematic, int index)
{
    const QString &name = schematic.sheets[size_t(index)].name;
    return name.isEmpty() ? Tr::tr("Sheet %1").arg(index + 1) : name;
}

WireSheets wireSheets(const Harness &harness, const Wire &wire)
{
    const Schematic &schematic = harness.schematic;
    // Whether an end is shown on `sheet`: its item is, and for a pin, the pin is listed there.
    auto shownOn = [&](const WireEnd &end, const QString &sheet) {
        if (const auto *pin = std::get_if<PinRef>(&end))
            return schematic.isPinOnSheet(pin->connectorId, pin->pinId, sheet);
        return schematic.isOnSheet(wireEndItemId(end), sheet);
    };
    std::vector<QString> own = schematic.sheetsOf(Schematic::wireSheetKey(wire.id));
    if (!schematic.placements.contains(Schematic::wireSheetKey(wire.id)))
        own.clear(); // sheetsOf() puts an item without a placement on the first sheet
    WireSheets result;
    for (const QString &sheet : own) {
        if (shownOn(wire.endA, sheet) && shownOn(wire.endB, sheet))
            result.sheets.push_back(sheet);
    }
    if (!result.sheets.empty())
        return result;
    for (const SchematicSheet &sheet : schematic.sheets) {
        if (shownOn(wire.endA, sheet.id) && shownOn(wire.endB, sheet.id)) {
            result.sheets.push_back(sheet.id);
            return result;
        }
    }
    auto tagSheet = [&](const WireEnd &end) {
        for (const QString &sheet : own) {
            if (shownOn(end, sheet))
                return sheet;
        }
        const QString home = schematic.sheetOf(wireEndItemId(end));
        if (shownOn(end, home))
            return home;
        for (const SchematicSheet &sheet : schematic.sheets) {
            if (shownOn(end, sheet.id))
                return sheet.id;
        }
        return home; // a pin shown on no sheet: tagged on the connector's home sheet
    };
    result.tagSheetA = tagSheet(wire.endA);
    result.tagSheetB = tagSheet(wire.endB);
    return result;
}

QString wireEndItemId(const WireEnd &end)
{
    if (const auto *pin = std::get_if<PinRef>(&end))
        return pin->connectorId;
    if (const auto *splice = std::get_if<SpliceRef>(&end))
        return splice->spliceId;
    return std::get<FreeEndRef>(end).freeEndId;
}

QString shownPinsText(const Connector &connector, const QStringList &pinIds)
{
    const QSet<QString> ids(pinIds.begin(), pinIds.end());
    QStringList items;
    const auto &pins = connector.pins;
    // By cavity; of a contact only some lines of which are listed, the lines by name.
    const std::vector<PinSpan> spans = cavities(pins);
    auto listed = [&](const PinSpan &span) {
        size_t count = 0;
        for (size_t k = span.first; k < span.first + span.count; ++k)
            count += ids.contains(pins[k].id) ? 1 : 0;
        return count;
    };
    for (size_t i = 0; i < spans.size();) {
        if (listed(spans[i]) < spans[i].count) {
            for (size_t k = spans[i].first; k < spans[i].first + spans[i].count; ++k)
                if (ids.contains(pins[k].id))
                    items << pinName(pins[k]);
            ++i;
            continue;
        }
        size_t end = i; // last cavity of the run
        while (end + 1 < spans.size() && listed(spans[end + 1]) == spans[end + 1].count)
            ++end;
        if (end - i >= 2) {
            items << pins[spans[i].first].label + u'-' + pins[spans[end].first].label;
        } else {
            for (size_t k = i; k <= end; ++k)
                items << pins[spans[k].first].label;
        }
        i = end + 1;
    }
    return items.join(QStringLiteral(", "));
}

std::optional<QStringList> parseShownPins(const Connector &connector, const QString &text, QString *error)
{
    const auto &pins = connector.pins;
    auto indexOf = [&](const QString &label) -> int {
        for (Qt::CaseSensitivity cs : {Qt::CaseSensitive, Qt::CaseInsensitive}) {
            for (size_t i = 0; i < pins.size(); ++i) {
                if (pins[i].label.compare(label, cs) == 0)
                    return int(i);
            }
        }
        return -1;
    };
    std::vector<bool> shown(pins.size(), false);
    auto show = [&](int index) { // the whole cavity
        const PinSpan span = cavityAt(pins, size_t(index));
        std::fill_n(shown.begin() + std::ptrdiff_t(span.first), span.count, true);
    };
    for (const QString &raw : text.split(u',')) {
        const QString item = raw.trimmed();
        if (item.isEmpty())
            continue;
        if (const int i = indexOf(item); i >= 0) {
            show(i);
            continue;
        }
        const auto line = std::find_if(pins.begin(), pins.end(), [&](const Pin &p) {
            return !p.line.isEmpty() && pinName(p).compare(item, Qt::CaseInsensitive) == 0;
        });
        if (line != pins.end()) {
            shown[size_t(line - pins.begin())] = true;
            continue;
        }
        // "A-B" between two pin labels (labels may hold dashes: try every split).
        bool done = false;
        for (qsizetype dash = item.indexOf(u'-'); dash > 0 && !done; dash = item.indexOf(u'-', dash + 1)) {
            const int a = indexOf(item.left(dash).trimmed());
            const int b = indexOf(item.mid(dash + 1).trimmed());
            if (a < 0 || b < 0)
                continue;
            for (int k = std::min(a, b); k <= std::max(a, b); ++k)
                show(k);
            done = true;
        }
        if (done)
            continue;
        QString patternError;
        const auto labels = expandPinPattern(item, 1, false, &patternError);
        if (labels) {
            for (const QString &label : *labels) {
                const int i = indexOf(label);
                if (i < 0) {
                    *error = Tr::tr("%1 has no pin %2.").arg(connector.label, label);
                    return std::nullopt;
                }
                show(i);
            }
            continue;
        }
        *error = Tr::tr("%1 has no pin %2.").arg(connector.label, item);
        return std::nullopt;
    }
    QStringList ids;
    for (size_t i = 0; i < pins.size(); ++i) {
        if (shown[i])
            ids << pins[i].id;
    }
    return ids;
}

QStringList wiredPinIds(const Harness &harness, const Connector &connector)
{
    QSet<QString> wired;
    for (const Wire &w : harness.wires) {
        for (const WireEnd *end : {&w.endA, &w.endB}) {
            if (const auto *pin = std::get_if<PinRef>(end); pin && pin->connectorId == connector.id)
                wired.insert(pin->pinId);
        }
    }
    QStringList ids;
    for (const Pin &p : connector.pins) {
        if (wired.contains(p.id))
            ids << p.id;
    }
    return ids;
}

QByteArray connectorPicture(const Harness &harness, const Library &library, const Connector &connector)
{
    if (!connector.picture.isEmpty())
        return connector.picture;
    const QString partNumber = connector.partNumber.trimmed();
    if (partNumber.isEmpty())
        return {};
    for (const Connector &c : harness.connectors)
        if (!c.picture.isEmpty() && c.partNumber.trimmed() == partNumber)
            return c.picture;
    const ConnectorPart *part = library.connectorPart(partNumber);
    return part ? part->viewImage : QByteArray();
}

} // namespace tbh
