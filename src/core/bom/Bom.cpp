// SPDX-License-Identifier: GPL-3.0-or-later
#include "bom/Bom.h"

#include "calc/Bundle.h"
#include "calc/Coax.h"
#include "calc/Idents.h"
#include "calc/PartFit.h"
#include "calc/Protection.h"
#include "calc/WireLength.h"
#include "model/Contacts.h"
#include "model/Queries.h"

#include <QCoreApplication>
#include <QHash>
#include <QSet>

#include <algorithm>
#include <map>
#include <tuple>

namespace tbh::bom {

QString cutLineNote(const CutLine &line, const QString &notRouted, const QString &noSegmentLength,
                    const QString &manual, const QStringList &cable)
{
    QStringList parts;
    if (!line.cutMm)
        parts << (line.segmentWithoutLength ? noSegmentLength : notRouted);
    else if (line.overridden)
        parts << manual;
    parts << cable << line.pinNotes;
    return parts.join(QStringLiteral("; "));
}

QString coveringKindName(SpliceCoveringKind kind)
{
    switch (kind) {
    case SpliceCoveringKind::None:
        return {};
    case SpliceCoveringKind::HeatShrink:
        return QCoreApplication::translate("tbh::bom", "Heat shrink");
    case SpliceCoveringKind::Tape:
        return QCoreApplication::translate("tbh::bom", "Tape");
    case SpliceCoveringKind::Other:
        return QCoreApplication::translate("tbh::bom", "Other");
    }
    return {};
}

int Bom::flaggedCount() const
{
    int count = 0;
    for (const WireLine &w : wires)
        count += w.piecesWithoutLength > 0 ? 1 : 0;
    for (const PartLine &p : parts)
        count += p.partNumber.isEmpty() ? 1 : 0;
    for (const SleevingLine &s : sleeving)
        count += s.known ? 0 : 1;
    for (const CableLine &c : cables)
        count += c.partNumber.isEmpty() || c.piecesWithoutLength > 0 ? 1 : 0;
    return count;
}

namespace {

void setIdents(CutLine &cut, const Library &library, const Wire &wire)
{
    for (const bool endB : {false, true}) {
        const QString digits = calc::wireIdents(wire, endB);
        (endB ? cut.identsB : cut.identsA) = digits;
        for (const calc::IdentMarker &marker : calc::identMarkers(library, wire, digits))
            (endB ? cut.identColorsB : cut.identColorsA) << marker.color;
    }
}

// One line for a bought cable from the lines its wires would have (#34), in the cable's order.
CutLine cableCutLine(const Harness &harness, const calc::LayoutGraph &graph, const Cable &cable, std::vector<CutLine> lines)
{
    const calc::CableCut cut = calc::boughtCableCut(harness, graph, cable);
    // Where an end is, without its pin: wires can be drawn from either end.
    auto place = [](const WireEnd &end) {
        if (const auto *pin = std::get_if<PinRef>(&end))
            return pin->connectorId;
        if (const auto *splice = std::get_if<SpliceRef>(&end))
            return splice->spliceId;
        const auto *free = std::get_if<FreeEndRef>(&end);
        return free ? free->freeEndId : QString();
    };
    // "ECU : 1" and "ECU : 2" are "ECU : 1, 2".
    struct Ends
    {
        QStringList texts;
        QString last; // what the last text starts with
        void add(const QString &text)
        {
            const qsizetype colon = text.lastIndexOf(QLatin1String(" : "));
            const QString start = colon < 0 ? QString() : text.left(colon + 3);
            if (!start.isEmpty() && start == last)
                texts.back() += QStringLiteral(", ") + text.mid(colon + 3);
            else if (!texts.contains(text))
                texts << text;
            last = start;
        }
    } endsA, endsB;
    QStringList circuits, names, colors, notes;
    CutLine line;
    const Wire *first = cut.wires.front().wire;
    for (const calc::CableCut::Conductor &c : cut.wires) {
        const auto it = std::find_if(lines.begin(), lines.end(), [&](const CutLine &l) { return l.wireId == c.wire->id; });
        if (it == lines.end())
            continue;
        const bool turned = place(c.wire->endA) != place(first->endA) && place(c.wire->endB) != place(first->endB)
                            && (place(c.wire->endA) == place(first->endB) || place(c.wire->endB) == place(first->endA));
        endsA.add(turned ? it->endB : it->endA);
        endsB.add(turned ? it->endA : it->endB);
        for (const auto &[list, text] : {std::pair{&circuits, it->circuitId}, std::pair{&names, it->name},
                                         std::pair{&colors, it->stripeColor.isEmpty() ? it->baseColor
                                                                                      : it->baseColor + u'/' + it->stripeColor}})
            if (!text.isEmpty())
                *list << text;
        for (const QString &note : std::as_const(it->pinNotes))
            if (!notes.contains(note))
                notes << note;
        line.conductors.push_back({it->circuitId.isEmpty() ? it->name : it->circuitId, it->gauge, c.cutMm, it->shield,
                                   turned ? it->identsB : it->identsA, turned ? it->identsA : it->identsB});
        if (line.wireId.isEmpty()) {
            line.wireId = it->wireId;
            line.gauge = it->gauge;
            line.wireTypeName = it->wireTypeName;
        } else if (!it->shield && calc::gaugeAreaMm2(it->gauge) > calc::gaugeAreaMm2(line.gauge)) {
            line.gauge = it->gauge;
        }
    }
    line.circuitId = circuits.join(QStringLiteral(", "));
    line.name = names.join(QStringLiteral(", "));
    line.baseColor = colors.join(QStringLiteral(", "));
    line.endA = endsA.texts.join(QStringLiteral("; "));
    line.endB = endsB.texts.join(QStringLiteral("; "));
    line.pinNotes = notes;
    line.cables = {cable.label};
    if (!cable.partNumber.trimmed().isEmpty())
        line.wireTypeName = cable.partNumber.trimmed();
    line.cutMm = cut.cutMm;
    line.overridden = cut.typed;
    line.segmentWithoutLength = cut.segmentWithoutLength;
    return line;
}

// #16, #34: every wire of the cable, its shield too, came in one pre-made part, so the cable did
// as well. Braid put over the leads of a pigtail is still bought: its shield is no part of it.
bool cameWithPremade(const Cable &cable, const QHash<QString, const Wire *> &wireById)
{
    std::vector<QString> ids = cable.wireIds;
    if (!cable.shieldWireId.isEmpty())
        ids.push_back(cable.shieldWireId);
    const Wire *first = ids.empty() ? nullptr : wireById.value(ids.front());
    return first && first->premade.isSet() && std::all_of(ids.begin(), ids.end(), [&](const QString &id) {
        const Wire *w = wireById.value(id);
        return w && w->premade.isSet() && w->premade.partNumber == first->premade.partNumber
               && w->premade.instance == first->premade.instance;
    });
}

// Groups part lines by (category, part number), keeping first-seen order.
class PartCounter
{
public:
    // Counts `count` of the part; `reference` is listed once.
    PartLine &add(PartCategory category, const QString &partNumber, const QString &description,
             const QString &reference, int count = 1, const QString &variant = {})
    {
        // `variant`: items of one part number (or of none) that still need lines of their own.
        const auto key = std::make_tuple(int(category), partNumber.trimmed(), variant);
        auto it = m_index.find(key);
        if (it == m_index.end()) {
            it = m_index.emplace(key, m_lines.size()).first;
            m_lines.push_back(PartLine{category, partNumber.trimmed(), description, 0, {}});
        }
        PartLine &line = m_lines[it->second];
        line.quantity += count;
        if (line.description.isEmpty())
            line.description = description;
        if (!reference.isEmpty())
            line.references.append(reference);
        return line;
    }

    // One of the part in this pin's cavity. #40: a line's pins are listed by connector.
    void addAtPin(PartCategory category, const QString &partNumber, const Connector &connector, const Pin &pin)
    {
        PartLine &line = add(category, partNumber, {}, {});
        std::vector<PinsUsed> &used = m_pins[size_t(&line - m_lines.data())];
        auto it = std::find_if(used.begin(), used.end(), [&](const PinsUsed &u) { return u.connector == &connector; });
        if (it == used.end()) {
            used.push_back({&connector, line.references.size(), {}});
            it = used.end() - 1;
            line.references.append(QString()); // filled in by take()
        }
        const auto &pins = connector.pins;
        const PinSpan span = cavityAt(pins, size_t(&pin - pins.data()));
        for (size_t i = span.first; i < span.first + span.count; ++i)
            it->pinIds.append(pins[i].id); // named as the cavity
    }

    std::vector<PartLine> take()
    {
        for (const auto &[index, used] : m_pins)
            for (const PinsUsed &u : used)
                m_lines[index].references[u.reference] =
                    QStringLiteral("%1 : %2").arg(u.connector->label, shownPinsText(*u.connector, u.pinIds));
        m_pins.clear();
        // Category order, then part number, with "(no part number)" last in each category.
        std::stable_sort(m_lines.begin(), m_lines.end(), [](const PartLine &a, const PartLine &b) {
            if (a.category != b.category)
                return a.category < b.category;
            if (a.partNumber.isEmpty() != b.partNumber.isEmpty())
                return b.partNumber.isEmpty();
            if (a.category == PartCategory::IdentMarker && a.partNumber == b.partNumber)
                return a.description < b.description; // by digit
            return a.partNumber < b.partNumber;
        });
        return std::move(m_lines);
    }

private:
    struct PinsUsed
    {
        const Connector *connector;
        qsizetype reference; // its place in the line's references
        QStringList pinIds;
    };
    std::map<size_t, std::vector<PinsUsed>> m_pins; // by line
    std::map<std::tuple<int, QString, QString>, size_t> m_index;
    std::vector<PartLine> m_lines;
};

} // namespace

namespace {

// BOM balloons: what gets a balloon on the layout. Parts inside or on a connector are places of
// Kind::Connector.
bool hasBalloon(ItemPlace::Kind kind)
{
    switch (kind) {
    case ItemPlace::Kind::Connector:
    case ItemPlace::Kind::Splice:
    case ItemPlace::Kind::FreeEnd:
    case ItemPlace::Kind::Accessory:
    case ItemPlace::Kind::Cable:
    case ItemPlace::Kind::Sleeving:
    case ItemPlace::Kind::SpliceCovering:
    case ItemPlace::Kind::PremadeWire:
        return true;
    }
    return false;
}

// A place waiting for its line's index, known once the lines are sorted.
struct PendingPlace
{
    ItemPlace place;
    int category; // PartCategory or CableLine::Kind
    QString partNumber;
};

} // namespace

Bom buildBom(const Harness &harness, const Library &library)
{
    Bom bom;
    std::vector<PendingPlace> partPlaces, cablePlaces;
    auto pending = [](ItemPlace::Kind kind, const QString &id, ItemPlace::Line line, int category,
                      const QString &partNumber) {
        ItemPlace p;
        p.kind = kind;
        p.id = id;
        p.lineKind = line;
        return PendingPlace{p, category, partNumber.trimmed()};
    };
    const Settings &settings = harness.settings;
    const calc::LayoutGraph graph(harness);

    // Wires that are not bought as wire: inside a bought cable, or a cable's shield.
    QSet<QString> notWire;
    QHash<QString, QStringList> cableLabels;
    QSet<QString> shields;
    QHash<QString, const Cable *> coaxOf; // its center and its shield
    QHash<QString, const Cable *> boughtOf; // #34: the wires and shield of any other bought cable
    std::map<const Cable *, std::pair<size_t, std::vector<CutLine>>> boughtLines; // place in the cut list, lines
    for (const Cable &c : harness.cables) {
        if (c.coax) {
            coaxOf.insert(c.wireIds.front(), &c);
            if (c.shielded())
                coaxOf.insert(c.shieldWireId, &c);
        }
        for (const QString &id : c.wireIds) {
            cableLabels[id].append(c.label);
            if (c.source == CableSource::Bought)
                notWire.insert(id);
            if (c.source == CableSource::Bought && !c.coax && !boughtOf.contains(id))
                boughtOf.insert(id, &c);
        }
        if (c.shielded()) {
            cableLabels[c.shieldWireId].append(c.label);
            shields.insert(c.shieldWireId);
            notWire.insert(c.shieldWireId);
            if (c.source == CableSource::Bought && !c.coax && !boughtOf.contains(c.shieldWireId))
                boughtOf.insert(c.shieldWireId, &c);
        }
    }

    // Wires and cut list.
    using WireKey = std::tuple<QString, QString, int, double, QString>;
    std::map<WireKey, size_t> wireIndex;
    for (const Wire &w : harness.wires) {
        if (w.factory)
            continue;
        const calc::WireLength length = calc::wireLength(harness, graph, w);
        const WireType *type = library.wireType(w.wireTypeId);
        const QString typeName = type ? type->name : QString();

        CutLine cut;
        cut.wireId = w.id;
        cut.circuitId = w.circuitId;
        cut.name = w.name;
        cut.endA = describeWireEnd(harness, w.endA);
        cut.endB = describeWireEnd(harness, w.endB);
        cut.baseColor = w.baseColor;
        cut.stripeColor = w.stripeColor;
        cut.gauge = w.gauge;
        cut.wireTypeName = typeName.isEmpty() ? w.wireTypeId : typeName;
        cut.overridden = length.overridden;
        if (length.isKnown())
            cut.cutMm = length.cutMm;
        cut.segmentWithoutLength = length.status == calc::RouteStatus::SegmentWithoutLength;
        cut.cables = cableLabels.value(w.id);
        cut.shield = shields.contains(w.id);
        if (const Cable *coax = coaxOf.value(w.id)) {
            if (cut.shield)
                continue; // cut with its center, as one cable
            cut.coax = true;
            cut.wireTypeName = calc::coaxName(library, *coax);
        }
        setIdents(cut, library, w);
        for (const WireEnd *end : {&w.endA, &w.endB})
            if (const auto *pin = std::get_if<PinRef>(end))
                for (const Connector &c : harness.connectors)
                    if (c.id == pin->connectorId)
                        for (const Pin &p : c.pins)
                            if (p.id == pin->pinId && !p.notes.trimmed().isEmpty())
                                cut.pinNotes << describeWireEnd(harness, *end) + QStringLiteral(": ") + p.notes.trimmed();
        if (w.premade.isSet()) {
            // #16: comes with a pre-made part: not cut, not bought by the metre (D12-5 a).
            SuppliedLine line;
            line.wireId = w.id;
            line.circuitId = w.circuitId;
            line.name = w.name;
            line.endA = cut.endA;
            line.endB = cut.endB;
            line.baseColor = w.baseColor;
            line.stripeColor = w.stripeColor;
            line.gauge = w.gauge;
            line.wireTypeName = cut.wireTypeName;
            line.partNumber = w.premade.partNumber;
            line.suppliedMm = w.lengthOverrideMm;
            if (!w.crimpA || !w.crimpB) { // a bare end: trimmed to what the route needs
                Wire asCut = w;
                asCut.lengthOverrideMm.reset();
                if (const calc::WireLength needed = calc::wireLength(harness, graph, asCut); needed.isKnown())
                    line.trimNeededMm = needed.cutMm;
                // Trim to: as typed on this lead (staggered splices...), else what it needs.
                line.trimSet = w.trimToMm.has_value();
                line.trimToMm = line.trimSet ? w.trimToMm : line.trimNeededMm;
            }
            bom.supplied.push_back(line);
            continue;
        }
        if (const Cable *cable = boughtOf.value(w.id)) {
            auto [it, isNew] = boughtLines.try_emplace(cable, bom.cutList.size(), std::vector<CutLine>{});
            if (isNew)
                bom.cutList.push_back({}); // filled in below
            it->second.second.push_back(cut);
            continue;
        }
        bom.cutList.push_back(cut);
        if (notWire.contains(w.id))
            continue;

        const WireKey key{w.baseColor.toUpper(), w.stripeColor.toUpper(), int(w.gauge.system), w.gauge.value,
                          w.wireTypeId};
        auto it = wireIndex.find(key);
        if (it == wireIndex.end()) {
            it = wireIndex.emplace(key, bom.wires.size()).first;
            WireLine line;
            line.baseColor = w.baseColor;
            line.stripeColor = w.stripeColor;
            line.gauge = w.gauge;
            line.wireTypeId = w.wireTypeId;
            line.wireTypeName = typeName;
            bom.wires.push_back(line);
        }
        WireLine &line = bom.wires[it->second];
        ++line.pieces;
        if (cut.cutMm)
            line.lengthMm += *cut.cutMm;
        else
            ++line.piecesWithoutLength;
    }
    for (auto &[cable, lines] : boughtLines)
        bom.cutList[lines.first] = cableCutLine(harness, graph, *cable, std::move(lines.second));
    for (WireLine &line : bom.wires)
        line.lengthWithWasteMm = line.lengthMm * (1.0 + settings.wasteFactorWirePercent / 100.0);

    // Bought cables and built shield braid.
    using CableKey = std::pair<int, QString>;
    std::map<CableKey, size_t> cableIndex;
    QHash<QString, const Wire *> wireById;
    for (const Wire &w : harness.wires)
        wireById.insert(w.id, &w);
    for (const Cable &c : harness.cables) {
        const bool allFactory = std::all_of(c.wireIds.begin(), c.wireIds.end(), [&](const QString &id) {
            const Wire *w = wireById.value(id);
            return w && w->factory;
        });
        if (allFactory || cameWithPremade(c, wireById))
            continue;
        CableLine::Kind kind;
        QString partNumber;
        if (c.source == CableSource::Bought) {
            kind = c.coax ? CableLine::Kind::Coax : CableLine::Kind::Cable;
            partNumber = c.partNumber.trimmed();
        } else if (c.shielded()) {
            kind = CableLine::Kind::ShieldBraid;
            partNumber = c.shieldPartNumber.trimmed();
        } else {
            continue; // loose wires, counted as wire
        }
        const CableKey key{int(kind), partNumber};
        cablePlaces.push_back(pending(ItemPlace::Kind::Cable, c.id, ItemPlace::Line::Cable, int(kind), partNumber));
        auto it = cableIndex.find(key);
        if (it == cableIndex.end()) {
            it = cableIndex.emplace(key, bom.cables.size()).first;
            CableLine line;
            line.kind = kind;
            line.partNumber = partNumber;
            bom.cables.push_back(line);
        }
        CableLine &line = bom.cables[it->second];
        ++line.pieces;
        if (!c.label.isEmpty())
            line.references.append(c.label);
        // One conductor in a bought cable is cut to that conductor's length, ends and all.
        const Wire *only = c.singleConductor() && c.source == CableSource::Bought ? wireById.value(c.wireIds.front()) : nullptr;
        std::optional<double> lengthMm;
        bool manuallyTyped = false;
        if (const calc::CableCut cut = calc::boughtCableCut(harness, graph, c); !cut.wires.empty()) {
            lengthMm = cut.cutMm;
            manuallyTyped = cut.typed;
        } else if (only) {
            if (const calc::WireLength length = calc::wireLength(harness, graph, *only); length.isKnown()) {
                lengthMm = length.cutMm;
                manuallyTyped = only->lengthOverrideMm.has_value() && !only->premade.isSet();
            }
        } else if (const auto typed = calc::cableTypedLengthMm(harness, c)) {
            lengthMm = *typed;
            manuallyTyped = true;
        } else if (const auto run = calc::cableRunLengthMm(graph, harness, c)) {
            lengthMm = calc::roundUpToIncrement(*run, settings.lengthRoundingIncrementMm);
        }
        if (lengthMm) {
            line.lengthMm += *lengthMm;
            // Only a bought cable is ordered at the length typed; braid is cut from stock, like wire.
            const bool exact = manuallyTyped && c.source == CableSource::Bought;
            const double wasteFactor = exact ? 1.0 : 1.0 + settings.wasteFactorWirePercent / 100.0;
            line.lengthWithWasteMm += *lengthMm * wasteFactor;
        } else {
            ++line.piecesWithoutLength;
        }
    }
    std::stable_sort(bom.cables.begin(), bom.cables.end(), [](const CableLine &a, const CableLine &b) {
        if (a.kind != b.kind)
            return a.kind < b.kind;
        if (a.partNumber.isEmpty() != b.partNumber.isEmpty())
            return b.partNumber.isEmpty();
        return a.partNumber < b.partNumber;
    });
    for (PendingPlace &p : cablePlaces) {
        for (size_t i = 0; i < bom.cables.size(); ++i)
            if (int(bom.cables[i].kind) == p.category && bom.cables[i].partNumber == p.partNumber)
                p.place.line = i;
        bom.places.push_back(p.place);
    }

    // Sleeving: covered segments and label covers.
    std::map<QString, size_t> sleevingIndex;
    auto addSleeving = [&](const QString &sleevingId, double lengthMm) {
        if (sleevingId.isEmpty())
            return;
        auto it = sleevingIndex.find(sleevingId);
        if (it == sleevingIndex.end()) {
            it = sleevingIndex.emplace(sleevingId, bom.sleeving.size()).first;
            SleevingLine line;
            line.sleevingId = sleevingId;
            if (const Sleeving *entry = library.sleeving(sleevingId)) {
                line.family = entry->family;
                line.sizeLabel = entry->sizeLabel;
            } else {
                line.known = false;
                line.family = sleevingId;
            }
            bom.sleeving.push_back(line);
        }
        SleevingLine &line = bom.sleeving[it->second];
        ++line.pieces;
        line.lengthMm += lengthMm;
    };
    // Sleeving on the factory harness (segments with only factory wires) is already there,
    // unless the user marked it as added by this build. Labels and ties are always placed by
    // the user, so they always count.
    const calc::FactoryParts factory = calc::factoryOnlyParts(harness, calc::wiresBySegment(harness, graph));
    auto counted = [&](const LayoutSegment &s) { return !factory.segmentIds.contains(s.id) || s.addOnSleeving; };
    // One sleeve runs on through a splice or a bend: segments with the same sleeving that meet
    // at a point with only those two segments (not a connector) are one piece. Branch points
    // with three or more segments, connectors and wire ends end a piece.
    QHash<QString, std::vector<size_t>> segmentsAtNode;
    for (size_t i = 0; i < harness.layoutSegments.size(); ++i) {
        segmentsAtNode[harness.layoutSegments[i].nodeA].push_back(i);
        segmentsAtNode[harness.layoutSegments[i].nodeB].push_back(i);
    }
    QHash<QString, LayoutNodeType> nodeTypes;
    for (const LayoutNode &n : harness.layoutNodes)
        nodeTypes.insert(n.id, n.type);
    std::vector<size_t> piece(harness.layoutSegments.size()); // union-find: segment -> piece root
    for (size_t i = 0; i < piece.size(); ++i)
        piece[i] = i;
    auto root = [&](size_t i) {
        while (piece[i] != i)
            i = piece[i] = piece[piece[i]];
        return i;
    };
    for (auto it = segmentsAtNode.cbegin(); it != segmentsAtNode.cend(); ++it) {
        if (it.value().size() != 2 || nodeTypes.value(it.key(), LayoutNodeType::Connector) == LayoutNodeType::Connector)
            continue;
        const LayoutSegment &a = harness.layoutSegments[it.value()[0]];
        const LayoutSegment &b = harness.layoutSegments[it.value()[1]];
        if (&a != &b && !a.sleevingId.isEmpty() && a.sleevingId == b.sleevingId && counted(a) && counted(b))
            piece[root(it.value()[0])] = root(it.value()[1]);
    }
    QSet<size_t> piecesSeen;
    QHash<size_t, size_t> runPlace; // piece root -> index in bom.places (one balloon per piece)
    auto sleevePlace = [&](const QString &segmentId, const QString &sleevingId) {
        ItemPlace p;
        p.kind = ItemPlace::Kind::Sleeving;
        p.id = segmentId;
        p.segmentIds = {segmentId};
        p.lineKind = ItemPlace::Line::Sleeving;
        p.line = sleevingIndex.at(sleevingId);
        bom.places.push_back(p);
    };
    for (size_t i = 0; i < harness.layoutSegments.size(); ++i) {
        const LayoutSegment &s = harness.layoutSegments[i];
        if (!counted(s))
            continue;
        addSleeving(s.sleevingId, s.lengthMm);
        if (!s.sleevingId.isEmpty()) {
            if (const auto run = runPlace.constFind(root(i)); run != runPlace.cend()) {
                bom.places[*run].segmentIds.append(s.id);
            } else {
                runPlace.insert(root(i), bom.places.size());
                sleevePlace(s.id, s.sleevingId);
            }
        }
        // Pieces counted once per run of joined segments.
        if (!s.sleevingId.isEmpty() && piecesSeen.contains(root(i)))
            --bom.sleeving[sleevingIndex.at(s.sleevingId)].pieces;
        piecesSeen.insert(root(i));
        for (const ProtectionLayer &layer : s.protectionLayers) {
            addSleeving(layer.sleevingId, calc::protectionCutLengthMm(layer, s.lengthMm));
            if (!layer.sleevingId.isEmpty())
                sleevePlace(s.id, layer.sleevingId); // an extra layer: its own piece on that segment
            if (layer.cutLengthMm && !layer.sleevingId.isEmpty())
                bom.sleeving[sleevingIndex.at(layer.sleevingId)].manualCuts.push_back(
                    {s.label, *layer.cutLengthMm, layer.cutLengthReason.trimmed()});
        }
    }
    for (const LayoutAccessory &a : harness.accessories) {
        if (a.kind == AccessoryKind::Label)
            addSleeving(a.coverSleevingId, a.coverLengthMm);
    }
    // Splice coverings (Phase 12): one piece per splice, on the sleeving line of its part
    // (Auto: the heat shrink it picks). Typed text without a library part gets a line of its
    // own, named as typed; Auto finding nothing gets a flagged line, so it is not missed.
    for (const Splice &splice : harness.splices) {
        const SpliceCovering &covering = splice.covering;
        if (covering.kind == SpliceCoveringKind::None || calc::isFactorySplice(harness, splice.id))
            continue;
        const calc::SpliceCoveringPick pick = calc::spliceCoveringPart(harness, library, splice);
        SpliceCoveringLine cut;
        cut.spliceId = splice.id;
        cut.spliceLabel = splice.label;
        cut.kind = covering.kind;
        cut.automatic = pick.automatic;
        cut.lengthMm = covering.lengthMm;
        QString key;
        if (pick.sleeving) {
            key = pick.sleeving->id;
            cut.sleevingId = key;
            cut.part = (pick.sleeving->family + u' ' + pick.sleeving->sizeLabel).trimmed();
            if (!covering.text.isEmpty())
                cut.part += QStringLiteral(" (%1)").arg(covering.text);
            addSleeving(key, covering.lengthMm);
        } else if (!covering.sleevingId.isEmpty()) { // chosen, not in the library
            key = covering.sleevingId;
            cut.sleevingId = key;
            cut.part = key;
            cut.resolved = false;
            addSleeving(key, covering.lengthMm);
        } else if (pick.automatic) {
            key = QStringLiteral("\x01auto-none");
            cut.part = QCoreApplication::translate("tbh::bom", "Heat shrink (Auto: none fits)");
            cut.resolved = false;
            if (!sleevingIndex.contains(key)) {
                sleevingIndex.emplace(key, bom.sleeving.size());
                SleevingLine line;
                line.family = cut.part;
                line.known = false;
                bom.sleeving.push_back(line);
            }
            SleevingLine &line = bom.sleeving[sleevingIndex.at(key)];
            ++line.pieces;
            line.lengthMm += covering.lengthMm;
        } else { // tape / other as typed
            key = QStringLiteral("\x01text:") + covering.text;
            cut.part = covering.text;
            if (!sleevingIndex.contains(key)) {
                sleevingIndex.emplace(key, bom.sleeving.size());
                SleevingLine line;
                line.family = covering.text;
                bom.sleeving.push_back(line);
            }
            SleevingLine &line = bom.sleeving[sleevingIndex.at(key)];
            ++line.pieces;
            line.lengthMm += covering.lengthMm;
        }
        bom.sleeving[sleevingIndex.at(key)].splices << splice.label;
        bom.places.push_back({ItemPlace::Kind::SpliceCovering, splice.id, {}, ItemPlace::Line::Sleeving, sleevingIndex.at(key)});
        bom.spliceCoverings.push_back(cut);
    }
    for (SleevingLine &line : bom.sleeving)
        line.lengthWithWasteMm = line.lengthMm * (1.0 + settings.wasteFactorSleevingPercent / 100.0);

    // Parts. Only wires to be built (not factory wires) need terminals, seals and splices.
    QSet<QString> wiredPins;
    QSet<QString> endsWithFactoryWires; // splices and free ends
    QSet<QString> endsWithBuiltWires;
    // #16: pins and free ends where every wire end comes crimped in a pre-made part: their
    // terminals and seals come with it.
    QSet<QString> crimpedEnds, bareEnds;
    for (const Wire &w : harness.wires) {
        for (const auto &[end, crimp] : {std::pair{&w.endA, &w.crimpA}, std::pair{&w.endB, &w.crimpB}}) {
            const QString key = std::holds_alternative<PinRef>(*end)
                                    ? std::get<PinRef>(*end).connectorId + QLatin1Char('/') + std::get<PinRef>(*end).pinId
                                    : wireEndItemId(*end);
            if (!w.factory)
                (w.premade.isSet() && crimp->has_value() ? crimpedEnds : bareEnds).insert(key);
            if (std::holds_alternative<PinRef>(*end)) {
                if (!w.factory)
                    wiredPins.insert(key);
            } else {
                (w.factory ? endsWithFactoryWires : endsWithBuiltWires).insert(wireEndItemId(*end));
            }
        }
    }
    auto suppliedCrimped = [&](const QString &key) { return crimpedEnds.contains(key) && !bareEnds.contains(key); };
    // Splices and free ends whose wires are all factory wires already exist.
    auto alreadyExists = [&](const QString &id) {
        return endsWithFactoryWires.contains(id) && !endsWithBuiltWires.contains(id);
    };
    PartCounter parts;
    // #16: one line per pre-made part number, one each per instance placed; references: its
    // connectors' labels, else its wires' names (or ends).
    {
        using Instance = std::pair<QString, QString>; // part number, instance
        std::map<Instance, QStringList> instances;          // -> references
        QSet<Instance> withConnector;
        for (const Connector &c : harness.connectors)
            if (c.premade.isSet() && !c.factory) {
                const Instance key{c.premade.partNumber, c.premade.instance};
                instances[key] << c.label;
                withConnector.insert(key);
            }
        for (const Wire &w : harness.wires)
            if (w.premade.isSet() && !w.factory) {
                const Instance key{w.premade.partNumber, w.premade.instance};
                QStringList &refs = instances[key];
                if (withConnector.contains(key))
                    continue;
                if (refs.isEmpty()) // a patch cord: one balloon, on its first wire
                    partPlaces.push_back(pending(ItemPlace::Kind::PremadeWire, w.id, ItemPlace::Line::Part,
                                                 int(PartCategory::Premade), w.premade.partNumber));
                // named by its wires
                refs << (!w.name.isEmpty() ? w.name
                                           : describeWireEnd(harness, w.endA) + QStringLiteral(" - ")
                                                 + describeWireEnd(harness, w.endB));
            }
        for (const auto &[key, refs] : instances) {
            parts.add(PartCategory::Premade, key.first, {}, QString());
            for (const QString &ref : refs)
                parts.add(PartCategory::Premade, key.first, {}, ref, 0);
        }
    }
    // #34: an RF connector's center contact and body come with it, unless a part is named.
    auto needsTerminal = [](const Connector &c, const PinSpan &cavity) {
        return cavityContact(c.pins, cavity) == PinContact::Separate
               || !c.pins[cavity.first].terminalPartNumber.trimmed().isEmpty();
    };
    // A contact with several lines is one contact, crimped when every wired line of it is.
    struct CavityUse
    {
        bool wired = false;
        bool crimped = true;
    };
    auto useOf = [&](const Connector &c, const PinSpan &cavity) {
        CavityUse use;
        for (size_t i = cavity.first; i < cavity.first + cavity.count; ++i) {
            const QString key = c.id + QLatin1Char('/') + c.pins[i].id;
            if (!wiredPins.contains(key))
                continue;
            use.wired = true;
            use.crimped = use.crimped && suppliedCrimped(key);
        }
        return use;
    };
    // #12: each line a connector needs is a place at it, once.
    auto placeAt = [&](const Connector &c, PartCategory category, const QString &partNumber) {
        PendingPlace p = pending(ItemPlace::Kind::Connector, c.id, ItemPlace::Line::Part, int(category), partNumber);
        const bool known = std::any_of(partPlaces.begin(), partPlaces.end(), [&](const PendingPlace &o) {
            return o.place.kind == p.place.kind && o.place.id == p.place.id && o.category == p.category
                   && o.partNumber == p.partNumber;
        });
        if (!known)
            partPlaces.push_back(std::move(p));
    };
    auto addAtPin = [&](PartCategory category, const QString &partNumber, const Connector &c, const Pin &p) {
        parts.addAtPin(category, partNumber, c, p);
        placeAt(c, category, partNumber);
    };
    auto addOn = [&](PartCategory category, const QString &partNumber, const QString &description, const Connector &c,
                     int count = 1) {
        parts.add(category, partNumber, description, c.label, count);
        placeAt(c, category, partNumber);
    };
    // #37: what the parts library says a part is, where the harness does not say.
    auto libraryDescription = [&](const Connector &c) {
        const ConnectorPart *part = library.connectorPart(c.partNumber);
        return part ? part->description : QString();
    };
    for (const Connector &c : harness.connectors) {
        if (c.factory) {
            // The housing is already there; add-on wires in its cavities still need terminals.
            for (const PinSpan &cavity : cavities(c.pins)) {
                const Pin &p = c.pins[cavity.first];
                const CavityUse use = useOf(c, cavity);
                if (p.isCavityPlug || !use.wired || use.crimped)
                    continue;
                if (needsTerminal(c, cavity))
                    addAtPin(PartCategory::Terminal, p.terminalPartNumber, c, p);
                if (!p.sealPartNumber.trimmed().isEmpty())
                    addAtPin(PartCategory::Seal, p.sealPartNumber, c, p);
            }
            continue;
        }
        // #16 Included parts: what a placed pigtail comes with is not bought again.
        const bool premade = c.premade.isSet();
        const PremadeIncludes &includes = c.premade.includes;
        // Its balloon is the pigtail's; a housing bought apart from it gets its own as well.
        if (premade)
            placeAt(c, PartCategory::Premade, c.premade.partNumber);
        if (!premade || !includes.housing) {
            addOn(PartCategory::Connector, c.partNumber, !c.description.isEmpty()           ? c.description
                      : !libraryDescription(c).isEmpty() ? libraryDescription(c)
                                                         : c.manufacturer,
                  c);
        }
        if (!c.backshellPartNumber.trimmed().isEmpty() && !(premade && includes.bootBackshell))
            addOn(PartCategory::Backshell, c.backshellPartNumber, {}, c);
        if (!c.bootPartNumber.trimmed().isEmpty() && !(premade && includes.bootBackshell))
            addOn(PartCategory::Boot, c.bootPartNumber,
                  [&] {
                      const BootPart *boot = library.bootPart(c.bootPartNumber);
                      return boot ? boot->description : QString();
                  }(),
                  c);
        if (!c.strainReliefPartNumber.trimmed().isEmpty())
            addOn(PartCategory::Tie, c.strainReliefPartNumber, {}, c);
        // The housing's wedgelock, TPA, CPA...: every connector of that housing needs them.
        if (const ConnectorPart *housing = library.connectorPart(c.partNumber); housing && !(premade && includes.accessories)) {
            for (const HousingAccessory &a : housing->accessories)
                addOn(PartCategory::Accessory, a.partNumber, a.name, c, a.quantity);
        }
        for (const PinSpan &cavity : cavities(c.pins)) {
            const Pin &p = c.pins[cavity.first];
            if (p.isCavityPlug) {
                if (premade && includes.cavityPlugs)
                    continue;
                addAtPin(PartCategory::CavityPlug, p.plugPartNumber, c, p);
                if (!p.sealPartNumber.trimmed().isEmpty()) // plugs that need a seal too
                    addAtPin(PartCategory::Seal, p.sealPartNumber, c, p);
                continue;
            }
            const CavityUse use = useOf(c, cavity);
            if (!use.wired)
                continue;
            // A crimped end comes with its contact; its seal comes with the pigtail only when
            // the pigtail includes its seals (an untagged housing: as before, with the contact).
            const bool crimped = use.crimped;
            if (!crimped && needsTerminal(c, cavity))
                addAtPin(PartCategory::Terminal, p.terminalPartNumber, c, p);
            if (!p.sealPartNumber.trimmed().isEmpty() && !(crimped && (!premade || includes.seals)))
                addAtPin(PartCategory::Seal, p.sealPartNumber, c, p);
        }
    }
    for (const FreeEnd &f : harness.freeEnds) {
        if (f.kind == FreeEndKind::Cut || alreadyExists(f.id) || suppliedCrimped(f.id))
            continue;
        const bool needsTerminal = f.kind == FreeEndKind::Eyelet || f.kind == FreeEndKind::RingTerminal;
        if (needsTerminal || !f.terminalPartNumber.trimmed().isEmpty()) {
            parts.add(PartCategory::Terminal, f.terminalPartNumber, {}, describeFreeEnd(f));
            partPlaces.push_back(pending(ItemPlace::Kind::FreeEnd, f.id, ItemPlace::Line::Part,
                                         int(PartCategory::Terminal), f.terminalPartNumber));
        }
    }
    for (const Splice &s : harness.splices) {
        if (alreadyExists(s.id))
            continue;
        parts.add(PartCategory::Splice, s.partNumber, {}, s.label);
        partPlaces.push_back(
            pending(ItemPlace::Kind::Splice, s.id, ItemPlace::Line::Part, int(PartCategory::Splice), s.partNumber));
    }
    for (const LayoutAccessory &a : harness.accessories) {
        const PartCategory category = a.kind == AccessoryKind::Label ? PartCategory::Label : PartCategory::Tie;
        parts.add(category, a.partNumber, {}, a.text);
        partPlaces.push_back(pending(ItemPlace::Kind::Accessory, a.id, ItemPlace::Line::Part, int(category), a.partNumber));
    }
    // #29: one sleeve per marker, on both ends of every wire that is built.
    for (const Wire &w : harness.wires) {
        if (w.factory)
            continue;
        std::map<QString, int> perWire; // each part's reference lists the wire once
        for (const bool endB : {false, true}) {
            for (const calc::IdentMarker &m : calc::identMarkers(library, w, calc::wireIdents(w, endB))) {
                const QString what = QCoreApplication::translate("tbh::bom", "Ident marker %1, %2").arg(m.digit).arg(m.color);
                QString description = m.part && !m.part->description.isEmpty() ? m.part->description : what;
                if (m.part && !m.part->size.isEmpty())
                    description += QStringLiteral(", ") + m.part->size;
                const QString number = m.part ? m.part->partNumber : QString();
                const bool first = perWire[QString::number(m.digit) + QLatin1Char('/') + number]++ == 0;
                parts.add(PartCategory::IdentMarker, number, description,
                          !first ? QString() : !w.circuitId.isEmpty() ? w.circuitId : w.name, 1, QString::number(m.digit));
            }
        }
    }
    bom.parts = parts.take();
    for (PartLine &line : bom.parts) { // #37
        if (line.category == PartCategory::Splice && line.description.isEmpty())
            if (const SplicePart *part = library.splicePart(line.partNumber))
                line.description = part->description;
        const std::optional<PinPartKind> kind = line.category == PartCategory::Terminal ? std::optional(PinPartKind::Terminal)
                                                : line.category == PartCategory::Seal   ? std::optional(PinPartKind::Seal)
                                                : line.category == PartCategory::CavityPlug
                                                    ? std::optional(PinPartKind::Plug)
                                                    : std::nullopt;
        if (!kind || !line.description.isEmpty())
            continue;
        if (const PinPart *part = library.pinPart(*kind, line.partNumber))
            line.description = part->description;
    }
    for (PendingPlace &p : partPlaces) {
        for (size_t i = 0; i < bom.parts.size(); ++i)
            if (int(bom.parts[i].category) == p.category && bom.parts[i].partNumber == p.partNumber)
                p.place.line = i;
        bom.places.push_back(p.place);
    }
    std::erase_if(bom.places, [](const ItemPlace &p) { return !hasBalloon(p.kind); });

    bom.extras = harness.bomExtras;
    return bom;
}

} // namespace tbh::bom
