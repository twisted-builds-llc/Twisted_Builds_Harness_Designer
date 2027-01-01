// SPDX-License-Identifier: GPL-3.0-or-later
#include "bom/BuildSheets.h"

#include "calc/Idents.h"
#include "model/Contacts.h"
#include "model/Queries.h"

#include <QCoreApplication>
#include <QHash>
#include <QSet>

#include <algorithm>

namespace tbh::bom {

namespace {

class Tr
{
    Q_DECLARE_TR_FUNCTIONS(BuildSheets)
};

// Negative: a before b.
int compareGauge(const Gauge &a, const Gauge &b)
{
    if (a.system != b.system)
        return a.system == GaugeSystem::Awg ? -1 : 1;
    if (a.value == b.value)
        return 0;
    // Thickest first: a lower AWG number, or a larger mm2 area.
    const bool aFirst = a.system == GaugeSystem::Awg ? a.value < b.value : a.value > b.value;
    return aFirst ? -1 : 1;
}

PinoutRow wireRow(const Harness &harness, const Wire &wire, bool atEndA)
{
    PinoutRow row;
    row.wireId = wire.id;
    row.circuitId = wire.circuitId;
    row.wireName = wire.name;
    row.baseColor = wire.baseColor;
    row.stripeColor = wire.stripeColor;
    row.gauge = wire.gauge;
    row.crimped = wire.premade.isSet() && (atEndA ? wire.crimpA : wire.crimpB).has_value();
    row.idents = calc::wireIdents(wire, !atEndA);
    row.otherEnd = describeWireEnd(harness, atEndA ? wire.endB : wire.endA);
    for (const Cable *cable : cablesOfWire(harness, wire.id)) {
        row.cables.append(cable->label);
        row.shield = row.shield || cable->shieldWireId == wire.id;
    }
    return row;
}

// Natural order ("W2" before "W10"), case-insensitive. Done by hand instead of with
// QCollator, whose numeric mode is ignored under the C locale (LANG=C), so the printed
// cut list comes out the same on every system.
int compareNatural(const QString &a, const QString &b)
{
    qsizetype i = 0, j = 0;
    while (i < a.size() && j < b.size()) {
        if (a[i].isDigit() && b[j].isDigit()) {
            // Compare the whole digit runs as numbers: skip leading zeros, then the
            // longer run is bigger, then compare digit by digit.
            while (i < a.size() && a[i] == u'0')
                ++i;
            while (j < b.size() && b[j] == u'0')
                ++j;
            const qsizetype startA = i, startB = j;
            while (i < a.size() && a[i].isDigit())
                ++i;
            while (j < b.size() && b[j].isDigit())
                ++j;
            const qsizetype lenA = i - startA, lenB = j - startB;
            if (lenA != lenB)
                return lenA < lenB ? -1 : 1;
            if (const int c = QStringView(a).sliced(startA, lenA).compare(QStringView(b).sliced(startB, lenB)))
                return c;
            continue;
        }
        const QChar ca = a[i].toCaseFolded(), cb = b[j].toCaseFolded();
        if (ca != cb)
            return ca < cb ? -1 : 1;
        ++i;
        ++j;
    }
    // One name is a prefix of the other: the shorter one comes first.
    const bool aDone = i >= a.size(), bDone = j >= b.size();
    return aDone == bDone ? 0 : (aDone ? -1 : 1);
}

} // namespace

std::vector<CutLine> cutListInCuttingOrder(std::vector<CutLine> lines)
{
    std::stable_sort(lines.begin(), lines.end(), [](const CutLine &a, const CutLine &b) {
        if (const int g = compareGauge(a.gauge, b.gauge))
            return g < 0;
        if (const int c = a.baseColor.compare(b.baseColor, Qt::CaseInsensitive))
            return c < 0;
        if (const int s = a.stripeColor.compare(b.stripeColor, Qt::CaseInsensitive))
            return s < 0;
        if (a.name.isEmpty() != b.name.isEmpty())
            return b.name.isEmpty();
        return compareNatural(a.name, b.name) < 0;
    });
    return lines;
}

std::vector<PinoutTable> pinoutTables(const Harness &harness)
{
    std::vector<PinoutTable> tables;
    for (const Connector &c : harness.connectors) {
        PinoutTable table{c.label, c.partNumber, c.description, {}, c.backshellPartNumber,
                          c.strainReliefPartNumber, c.bootPartNumber.trimmed()};
        table.itemId = c.id;
        table.notes = c.notes.trimmed();
        table.premade = c.premade.isSet();
        table.premadePartNumber = c.premade.partNumber;
        if (c.factory) { // already fitted
            table.backshellPartNumber.clear();
            table.strainReliefPartNumber.clear();
            table.bootPartNumber.clear();
        }
        for (const PinSpan &cavity : cavities(c.pins)) {
            const Pin &parts = c.pins[cavity.first]; // holds the cavity's terminal and seal
            const size_t contactFrom = table.rows.size();
            for (size_t pinIndex = cavity.first; pinIndex < cavity.first + cavity.count; ++pinIndex) {
                const Pin &p = c.pins[pinIndex];
                const PinRef ref{c.id, p.id};
                const size_t before = table.rows.size();
                for (const Wire &w : harness.wires) {
                    if (w.factory)
                        continue;
                    for (const bool atEndA : {true, false}) {
                        const auto *end = std::get_if<PinRef>(atEndA ? &w.endA : &w.endB);
                        if (end && *end == ref)
                            table.rows.push_back(wireRow(harness, w, atEndA));
                    }
                }
                if (table.rows.size() == before) {
                    if (c.factory)
                        continue; // only the add-on wires of a factory connector are built
                    table.rows.emplace_back();
                }
                for (size_t i = before; i < table.rows.size(); ++i) {
                    table.rows[i].pin = pinName(p);
                    table.rows[i].pinId = p.id;
                    table.rows[i].circuit = p.circuitText;
                    table.rows[i].cavityPlug = p.isCavityPlug;
                    table.rows[i].plugPartNumber = p.plugPartNumber;
                    table.rows[i].notes = p.notes.trimmed();
                    table.rows[i].makerColor = p.makerColor;
                    const bool wired = !table.rows[i].wireId.isEmpty();
                    if (wired) {
                        table.rows[i].terminalPartNumber = p.terminalPartNumber.trimmed();
                        table.rows[i].contact = p.contact;
                    }
                    if (wired || p.isCavityPlug)
                        table.rows[i].sealPartNumber = p.sealPartNumber.trimmed();
                }
            }
            const auto from = table.rows.begin() + std::ptrdiff_t(contactFrom);
            if (cavity.count > 1 && std::any_of(from, table.rows.end(), [](const PinoutRow &r) { return !r.wireId.isEmpty(); })) {
                // One contact: named once, on its first row, wired or not.
                for (auto row = from; row != table.rows.end(); ++row) {
                    row->sameContact = row != from;
                    row->contact = cavityContact(c.pins, cavity);
                    row->terminalPartNumber = row == from ? parts.terminalPartNumber.trimmed() : QString();
                    row->sealPartNumber = row == from ? parts.sealPartNumber.trimmed() : QString();
                }
            }
        }
        if (!c.factory || !table.rows.empty())
            tables.push_back(std::move(table));
    }
    for (const Splice &s : harness.splices) {
        PinoutTable table{s.label, s.partNumber, Tr::tr("Splice"), {}};
        table.itemId = s.id;
        table.splice = true;
        for (const Wire &w : harness.wires) {
            if (w.factory)
                continue;
            for (const bool atEndA : {true, false}) {
                const auto *end = std::get_if<SpliceRef>(atEndA ? &w.endA : &w.endB);
                if (end && end->spliceId == s.id)
                    table.rows.push_back(wireRow(harness, w, atEndA));
            }
        }
        if (!table.rows.empty())
            tables.push_back(std::move(table));
    }
    return tables;
}

std::vector<PinoutTable> printedPinoutTables(const Harness &harness)
{
    std::vector<PinoutTable> tables = pinoutTables(harness);
    for (PinoutTable &table : tables) {
        const auto connector = std::find_if(harness.connectors.begin(), harness.connectors.end(),
                                            [&](const Connector &c) { return c.id == table.itemId; });
        if (connector == harness.connectors.end())
            continue; // a splice
        const Connector &c = *connector;
        QHash<QString, size_t> cavityOf; // pin id -> cavity
        const std::vector<PinSpan> spans = tbh::cavities(c.pins);
        for (size_t s = 0; s < spans.size(); ++s)
            for (size_t i = spans[s].first; i < spans[s].first + spans[s].count; ++i)
                cavityOf.insert(c.pins[i].id, s);
        QSet<size_t> listed, printed, wired;
        for (const PinoutRow &r : table.rows) {
            const size_t cavity = cavityOf.value(r.pinId);
            listed.insert(cavity);
            const bool used = !r.wireId.isEmpty() || r.cavityPlug || !r.notes.isEmpty();
            if (c.printedPins == PrintedPins::All || (c.printedPins == PrintedPins::Used && used)
                || (c.printedPins == PrintedPins::Chosen && c.printPinIds.contains(r.pinId)))
                printed.insert(cavity);
            if (!r.wireId.isEmpty())
                wired.insert(cavity);
        }
        std::erase_if(table.rows, [&](const PinoutRow &r) { return !printed.contains(cavityOf.value(r.pinId)); });
        table.cavities = int(listed.size());
        table.cavitiesShown = int(printed.size());
        QStringList leftOut;
        for (const Pin &p : c.pins)
            if (const size_t cavity = cavityOf.value(p.id); wired.contains(cavity) && !printed.contains(cavity))
                leftOut << p.id;
        table.wiredLeftOut = shownPinsText(c, leftOut);
    }
    return tables;
}

std::vector<ToolingLine> toolingLines(const Harness &harness, const Library &library)
{
    return toolingLines(buildBom(harness, library), library);
}

std::vector<ToolingLine> toolingLines(const Bom &bom, const Library &library)
{
    std::vector<ToolingLine> lines;
    for (const PartLine &line : bom.parts) {
        PinPartKind kind;
        if (line.category == PartCategory::Terminal)
            kind = PinPartKind::Terminal;
        else if (line.category == PartCategory::Seal)
            kind = PinPartKind::Seal;
        else if (line.category == PartCategory::CavityPlug)
            kind = PinPartKind::Plug;
        else {
            const SplicePart *splice = line.category == PartCategory::Splice ? library.splicePart(line.partNumber) : nullptr;
            if (splice && !splice->crimper.isEmpty())
                lines.push_back({splice->partNumber, splice->description, PinPart::Tools{splice->crimper, {}, {}, {}}});
            continue;
        }
        const PinPart *part = library.pinPart(kind, line.partNumber);
        if (part && !part->tools.isEmpty())
            lines.push_back({part->partNumber, part->description, part->tools});
    }
    return lines;
}

std::vector<ConnectorView> connectorViews(const Harness &harness, const Library &library)
{
    auto hasAddOnWire = [&](const Connector &c) {
        return std::any_of(harness.wires.begin(), harness.wires.end(), [&](const Wire &w) {
            const auto *a = std::get_if<PinRef>(&w.endA);
            const auto *b = std::get_if<PinRef>(&w.endB);
            return !w.factory && ((a && a->connectorId == c.id) || (b && b->connectorId == c.id));
        });
    };
    std::vector<ConnectorView> views;
    for (const Connector &c : harness.connectors) {
        const QString partNumber = c.partNumber.trimmed();
        const QByteArray picture = connectorPicture(harness, library, c);
        if (picture.isEmpty() || (c.factory && !hasAddOnWire(c)))
            continue;
        const auto it = std::find_if(views.begin(), views.end(), [&](const ConnectorView &v) {
            return v.partNumber == partNumber && v.picture == picture;
        });
        if (it != views.end()) {
            it->connectors << c.label;
            continue;
        }
        const ConnectorPart *part = library.connectorPart(partNumber);
        views.push_back({partNumber, picture, part ? part->viewImageScale : 100, {c.label}});
    }
    return views;
}

} // namespace tbh::bom
