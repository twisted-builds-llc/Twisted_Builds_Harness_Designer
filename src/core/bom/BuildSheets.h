// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

// Rows for the printed build package: the cut list in the order wires are cut, and one
// pinout table per connector and splice.

#include "bom/Bom.h"

namespace tbh::bom {

// The cut list sorted for cutting, so wire from one spool is cut in one go:
//   1. gauge: AWG before mm2, thickest first (AWG low to high, mm2 high to low);
//   2. base color, then stripe (no stripe first), ignoring case;
//   3. wire name in natural order ("W2" before "W10"); unnamed wires last.
// Ties keep their original order.
std::vector<CutLine> cutListInCuttingOrder(std::vector<CutLine> lines);

// One wire end at a connector pin or splice. A pin without wires has one row with an
// empty wireId.
struct PinoutRow
{
    QString pin;     // pin label; empty for splices
    QString circuit; // pin circuit text
    bool cavityPlug = false;
    QString plugPartNumber;
    QString wireId;  // empty: nothing on this pin
    QString circuitId;
    QString wireName;
    QString baseColor;
    QString stripeColor;
    Gauge gauge;
    QString otherEnd; // describeWireEnd() of the wire's other end
    QStringList cables; // labels of the cables the wire is in
    bool shield = false; // the wire is a cable's shield
    QString idents;      // #29: the markers on this end of the wire, as digits
    QString notes;       // the pin's notes (pin table Notes), trimmed
};

struct PinoutTable
{
    QString title;       // connector or splice label
    QString partNumber;
    QString description; // connector description, or "Splice"
    std::vector<PinoutRow> rows;
    QString backshellPartNumber; // connectors
    QString strainReliefPartNumber;
    QString bootPartNumber;
    QString notes; // the connector's notes (Properties > Notes), trimmed
    // #16: the housing came with a pre-made part: its part number ("" on a share-safe copy
    // with part numbers hidden; then premade is still true).
    bool premade = false;
    QString premadePartNumber;
};

// Connectors (every pin, in pin order; each pin's wires in model order), then splices that
// have wires. A wire with both ends on the same item has a row for each end. Factory wires
// are left out; a factory connector lists only its pins with other wires, and none at all
// without them.
std::vector<PinoutTable> pinoutTables(const Harness &harness);

// Suggested tooling (#27): one line per terminal, seal or cavity plug to buy (as the BOM
// counts them: not what comes with a pre-made part, nor factory parts) whose library entry
// names a tool, in BOM order.
struct ToolingLine
{
    QString partNumber;
    QString description; // from the library
    PinPart::Tools tools;
};
std::vector<ToolingLine> toolingLines(const Harness &harness, const Library &library);

// The housings whose picture (#28, ConnectorPart::viewImage) belongs with the pinouts: one per
// part number, in connector order, with the connectors that use it. Connectors without a
// picture, and factory ones no add-on wire goes to, are left out.
struct ConnectorView
{
    const ConnectorPart *part = nullptr; // in `library`
    QStringList connectors;              // labels
};
std::vector<ConnectorView> connectorViews(const Harness &harness, const Library &library);

} // namespace tbh::bom
