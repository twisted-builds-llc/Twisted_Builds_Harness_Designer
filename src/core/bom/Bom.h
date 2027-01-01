// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

// Bill of materials generated from the model (PROJECT_PLAN.md 7.3). Never stored: only
// the manual extra rows (Harness::bomExtras) are saved.

#include "model/Harness.h"

namespace tbh::bom {

// Wire grouped by base color + stripe + gauge + wire type.
struct WireLine
{
    QString baseColor;
    QString stripeColor;
    Gauge gauge;
    QString wireTypeId;
    QString wireTypeName;      // from the library; empty if none/unknown
    int pieces = 0;            // cut pieces in the group
    int piecesWithoutLength = 0; // no cut length (see CutLine::cutMm): not in lengthMm
    double lengthMm = 0;       // sum of cut lengths
    double lengthWithWasteMm = 0; // lengthMm * (1 + wasteFactorWirePercent / 100)
};

// One row per wire, and one per bought cable (#34).
struct CutLine
{
    QString wireId; // a cable's first wire: what its cut mark is kept by
    QString circuitId;
    QString name;
    QString endA; // describeWireEnd()
    QString endB;
    QString baseColor;
    QString stripeColor;
    Gauge gauge;
    QString wireTypeName;
    std::optional<double> cutMm; // nullopt: not routed (or a segment without length) and no override
    bool segmentWithoutLength = false; // routed, but a layout segment on the way has no length
    bool overridden = false;
    QStringList cables; // labels of the cables it is in
    bool shield = false; // it is a cable's shield
    bool coax = false;   // #34: the center of a coax; wireTypeName is the coax (calc::coaxName())
    // Notes of the pins it ends on (pin table Notes), each as "<end>: <note>", end A first
    // (Phase 11, #12): printed and exported in the cut list's Note column.
    QStringList pinNotes;
    // #29: the ident markers on each end (calc::identMarkers()), as digits and as their color
    // codes, nearest the connector first.
    QString identsA, identsB;
    QStringList identColorsA, identColorsB;
    // A bought cable, cut in one piece (calc::boughtCableCut()): each of its wires, its shield
    // last; empty for a wire. `name`, `circuitId` and `baseColor` then list those of all of them
    // ("WHT, BLU/WHT"), the ends are where the cable goes, `wireTypeName` is its part number,
    // `gauge` its largest wire, and the ident markers stay here: each wire has its own.
    struct Conductor
    {
        QString name; // circuit id, else name
        Gauge gauge;
        std::optional<double> cutMm; // what this wire needs of the piece
        bool shield = false;
        QString identsA, identsB;
    };
    std::vector<Conductor> conductors;
};

// #16 (D12-5 a): a wire that comes with a pre-made part, not cut: what to check, and for
// a lead with a bare end what to trim it to.
struct SuppliedLine
{
    QString wireId;
    QString circuitId;
    QString name;
    QString endA; // describeWireEnd()
    QString endB;
    QString baseColor;
    QString stripeColor;
    Gauge gauge;
    QString wireTypeName;
    QString partNumber;               // the pre-made part
    std::optional<double> suppliedMm; // its supplied length (lengthOverrideMm)
    // A bare end (the builder terminates it): the cut length the route needs, as if it were
    // cut (calc::wireLength without the supplied length). nullopt: both ends crimped (fixed
    // length), or not routed.
    std::optional<double> trimToMm;
    bool trimSet = false;                // trimToMm was typed on the wire (Wire::trimToMm)
    std::optional<double> trimNeededMm;  // what the route needs (for the length check)
};

// The cut list's Note text: why it has no cut length (`notRouted`, or `noSegmentLength` where
// a layout segment on its route has none) or `manual` for a typed one, and the pin notes,
// joined with "; ". `cable`: cableCutNotes(), before the pin notes.
QString cutLineNote(const CutLine &line, const QString &notRouted, const QString &noSegmentLength,
                    const QString &manual, const QStringList &cable = {});
// What differs between the wires of a bought cable on one line: those to trim shorter than the
// piece, those of another gauge, and their ident markers. Empty for a wire.
QStringList cableCutNotes(const CutLine &line, Units units);

// A bought cable, or the braid / foil of a built shielded cable, by part number. Each cable is one
// piece, ordered at the length the cut list cuts it to (calc::boughtCableCut()). Braid is as long as
// the run its conductors share (calc::cableRunLengthMm), rounded up like wires, or as typed for
// it (calc::cableTypedLengthMm). A typed bought-cable length is exact;
// calculated lengths, and shield braid always, include the harness waste factor.
struct CableLine
{
    enum class Kind { Cable, Coax, ShieldBraid };
    Kind kind = Kind::Cable;
    QString partNumber; // empty = "(no part number)"
    QStringList references; // cable labels
    int pieces = 0;
    int piecesWithoutLength = 0; // their length is not known: not in lengthMm
    double lengthMm = 0;
    double lengthWithWasteMm = 0; // with waste, but for typed bought-cable lengths
};

struct SleevingLine
{
    QString sleevingId;
    QString family;
    QString sizeLabel;
    bool known = true;   // false: id not in the library
    // Pieces to cut: runs of covered segments (joined through splices and bends, see
    // buildBom), extra layers and label covers.
    int pieces = 0;
    double lengthMm = 0;
    double lengthWithWasteMm = 0; // lengthMm * (1 + wasteFactorSleevingPercent / 100)
    // Protection layers cut to a length typed in by hand, in segment order.
    struct ManualCut
    {
        QString segmentLabel;
        double lengthMm = 0;
        QString reason;
        bool operator==(const ManualCut &) const = default;
    };
    std::vector<ManualCut> manualCuts;
    QStringList splices; // splice coverings cut from it: the splices' labels, in splice order
};

// "Heat shrink", "Tape", "Other" (empty for none), as printed and exported.
QString coveringKindName(SpliceCoveringKind kind);

// Splice covering (Phase 12): one piece over one splice, for the cut list.
struct SpliceCoveringLine
{
    QString spliceId;
    QString spliceLabel;
    SpliceCoveringKind kind = SpliceCoveringKind::None;
    QString sleevingId; // the library part used (Auto: the one it picked); empty = none
    QString part;       // what to cut: "<family> <size>", the typed text, or both
    bool automatic = false; // heat shrink picked by Auto
    bool resolved = true;   // false: Auto found none, or the chosen part is not in the library
    double lengthMm = 0;
};

// Accessory: a housing's wedgelock, TPA, CPA... (ConnectorPart::accessories).
// Premade (#16): a pigtail or patch cord bought as one part, listed first.
enum class PartCategory { Premade, Connector, Backshell, Boot, Accessory, Terminal, Seal, CavityPlug, Splice, IdentMarker, Label, Tie };

// Parts counted from connectors, pins and wire ends. An empty part number groups the
// items that lack one; those lines are flagged in the UI.
struct PartLine
{
    PartCategory category;
    QString partNumber; // empty = "(no part number)"
    QString description;
    int quantity = 0;
    // e.g. "ECU-A", "S1", "Ring terminal GND"; parts in cavities by connector (#40): "ECU-A : 1-12, 14"
    QStringList references;
};

// Something with its own place on the layout drawing, tied to its BOM line: where a BOM
// balloon goes (Phase 10 item 2). Parts inside or on a connector (terminals, seals, plugs,
// wedgelocks, backshells, boots) are places at that connector, one per BOM line however many
// cavities use it (#12; Dale, 2026-12-26).
struct ItemPlace
{
    enum class Kind { Connector, Splice, FreeEnd, Accessory, Cable, Sleeving, SpliceCovering, PremadeWire };
    enum class Line { Part, Cable, Sleeving }; // which Bom vector `line` indexes
    Kind kind = Kind::Connector;
    // Connector / splice / free end / accessory / cable id; Sleeving: the run's first segment;
    // SpliceCovering: the splice; PremadeWire: a patch cord's first wire (a pigtail's balloon is
    // its connector's).
    QString id;
    QStringList segmentIds; // Sleeving: every segment of the run (one piece of sleeve)
    Line lineKind = Line::Part;
    size_t line = 0;
};

struct Bom
{
    std::vector<WireLine> wires;
    std::vector<CutLine> cutList;
    std::vector<SuppliedLine> supplied; // #16: pre-made wires, in harness order
    std::vector<CableLine> cables;
    std::vector<SleevingLine> sleeving;
    std::vector<SpliceCoveringLine> spliceCoverings; // splices with a covering, in splice order
    std::vector<PartLine> parts;
    std::vector<BomExtra> extras;
    // Each counted connector, splice, free-end terminal, layout accessory, cable and sleeve
    // run (one per place: two connectors with one part number are two places of one line; a
    // connector has a place for each line it needs).
    std::vector<ItemPlace> places;

    // Lines whose part number is missing (parts, cables) or whose length is unknown (wires,
    // cables).
    int flaggedCount() const;
};

// Counting rules:
// - Wire: every wire is one cut piece; its cut length is calc::wireLength() (override wins).
// - Cables: the conductors and shield of a bought cable stay in the cut list (each breakout
//   is cut to length) but not in the wire lines; the cable is one CableLine piece. A built
//   cable's conductors are wires as usual (twisted ones are longer by the twist take-up);
//   its shield wire is in the cut list but counted as a ShieldBraid piece, not as wire.
//   Cables whose conductors are all factory wires are not counted, nor those whose wires (and
//   shield) all came in one pre-made part.
// - Sleeving: each segment with sleeving adds its full length (v1 coverage is full).
// - Connectors: one per connector, grouped by part number.
// - Terminals: one per pin that has at least one (non-factory) wire (pin terminal P/N), plus one per
//   eyelet or ring-terminal free end, however many wires it takes (its terminal P/N; flying
//   leads and bare ends with a terminal P/N count too).
// - Seals: one per wired pin with a seal P/N.
// - Cavity plugs: one per pin marked as a cavity plug; its part number is taken from the
//   pin's seal P/N field.
// - Splices: one per splice, grouped by part number.
// - Factory items (Wire::factory, Connector::factory) already exist and are not counted:
//   factory wires are left out of the wire lines and cut list; a factory connector counts
//   only the terminals and seals of pins that have a non-factory wire. Splices and free
//   ends whose wires are all factory wires are not counted either; cut ends never are.
Bom buildBom(const Harness &harness, const Library &library);

} // namespace tbh::bom
