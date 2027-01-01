// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

// Value types for the harness data model (PROJECT_PLAN.md section 5).
// Entities reference each other by stable string ids, never by pointer or index.
// All lengths are stored in millimeters regardless of the display unit.
// Each entity keeps `extra`: JSON keys this version does not understand, preserved on save.

#include <QByteArray>
#include <QDateTime>
#include <QJsonObject>
#include <QPointF>
#include <QSizeF>
#include <QString>

#include <map>
#include <optional>
#include <set>
#include <variant>
#include <vector>

namespace tbh {

inline constexpr int kMinPins = 1;
inline constexpr int kMaxPins = 999;

// New random UUID without braces.
QString newId();

// Display unit for lengths. Lengths are always stored in millimeters.
enum class Units { Inches, Millimeters, Centimeters };
// "in" | "mm" | "cm"; used in files and settings, and as the display symbol.
QString unitsSymbol(Units units);
std::optional<Units> unitsFromSymbol(const QString &symbol);
// Length conversion between millimeters (storage) and a display unit.
double mmToUnits(double mm, Units units);
double unitsToMm(double value, Units units);
enum class Gender { None, Male, Female };
enum class GaugeSystem { Awg, Mm2 };
// Cut: where an existing (factory) wire was cut, e.g. to splice an add-on harness into it.
enum class FreeEndKind { FlyingLead, Eyelet, RingTerminal, Bare, Cut };
// End types used to look up strip/terminal allowances.
enum class EndType { Pin, Splice, FlyingLead, Eyelet, RingTerminal, Bare };
// Built: loose wires twisted / shielded by the builder. Bought: a ready-made cable.
enum class CableSource { Built, Bought };
// Which lead of a splice or free end a wire end uses on the schematic (in the item's own
// left/right). Auto: a splice wire meets the dot, a free end wire the lead facing it.
enum class WireLead { Auto, Left, Right };
// Which side of a connector's box the pin leads are drawn on in the schematic. Both: a wire
// attaches on the side facing its other end.
enum class PinSide { Both, Left, Right };
// How a wire is drawn on the schematic: Square (horizontal and vertical legs with rounded
// corners), Angle45 (the same legs with 45-degree corners) or Direct (straight between its
// leads). Every style goes around connector boxes in its way.
enum class SchematicRouteStyle { Square, Angle45, Direct };
// Drawn on a splice or free end on the schematic only, so a ground or supply point stands out
// at a glance. The part itself (layout, BOM) does not change.
enum class SchematicSymbol { None, Ground, ChassisGround, Power };
enum class LayoutNodeType { Connector, Branch, Splice, FlyingLead, Eyelet };
// Only Full in v1 (sleeving covers the whole segment).
enum class SleevingCoverage { Full };

// #29: the hard limit on ident markers on one end of a wire.
inline constexpr int kMaxIdentsPerEnd = 99;

struct Settings {
    double packingFactor = 0.70;
    double serviceLoopPercent = 0.0;
    // Missing entries mean 0 mm.
    std::map<EndType, double> stripAllowanceMm;
    // Extra to order, on top of the cut lengths: none unless the user asks for it.
    double wasteFactorWirePercent = 0.0;
    double wasteFactorSleevingPercent = 0.0;
    double lengthRoundingIncrementMm = 1.0;
    double sleevingDiameterMarginPercent = 10.0;
    // Extra length a conductor of a built twisted cable needs for its twist, as a percentage
    // of its run. Approximate default; depends on the twist rate and wire size.
    double twistTakeUpPercent = 5.0;
    // #29: the most ident markers a wire end may have, 1 to kMaxIdentsPerEnd. Ends over it are
    // listed in Problems; their markers stay.
    int maxIdents = 3;
    QJsonObject extra;

    bool operator==(const Settings &) const = default;
};

// #16 pre-made parts: a pigtail (a connector with its contacts and wires already crimped)
// or a patch cord (a wire with a contact crimped on one or both ends), bought as one part
// number and placed with Insert Assembly.
enum class PremadeKind { None, Pigtail, PatchCord };

// Which pre-made part a placed connector or wire came with. Empty = none. A share-safe
// print copy clears the part number and keeps the instance: still pre-made.
// #16: what comes with a pigtail besides its leads (the Included parts checklist; contacts
// are per end, Wire::crimpA / crimpB). The defaults are what v0.1.3 left off at first:
// the housing and the seals at crimped cavities.
struct PremadeIncludes {
    bool housing = true;
    bool seals = true;
    bool cavityPlugs = false;
    bool accessories = false; // wedgelock, TPA, CPA... (the housing's accessories)
    bool bootBackshell = false;

    bool operator==(const PremadeIncludes &) const = default;
};

struct PremadeTag {
    QString partNumber;
    QString instance; // one id per part placed, so the BOM counts how many
    // On its connector: what comes with it besides the leads.
    PremadeIncludes includes;
    // Connectors and wires a whole copy has, noted when it was placed; 0 = not noted.
    // With fewer left the copy is incomplete (Problem::Kind::IncompletePremade).
    int pieces = 0;

    bool isSet() const { return !partNumber.isEmpty() || !instance.isEmpty(); }
    bool operator==(const PremadeTag &) const = default;
};

// One line of the revision history (#21), e.g. "B, reversed wiring on connector 2, MEH,
// 2026-03-31". All free text: shops write revisions, approvals and dates their own way.
struct RevisionEntry {
    QString revision;
    QString description;
    QString approved;
    QString date;

    bool isEmpty() const
    {
        return revision.isEmpty() && description.isEmpty() && approved.isEmpty() && date.isEmpty();
    }
    bool operator==(const RevisionEntry &) const = default;
};
// The revision after `revision`: "A" -> "B", "Z" -> "AA", "9" -> "10", "Rev C" -> "Rev D",
// "" -> "A". The letters or digits it ends with are counted up; "" if it ends with neither.
QString nextRevision(const QString &revision);

struct HarnessInfo {
    QString name;
    QString description;
    QString partNumber;
    QString revision;
    QString author;
    Units units = Units::Inches;
    // Who owns the design, for the printed copyright notice (the business that designed it,
    // also when the file is opened at another shop). Empty = Preferences company name.
    QString copyrightOwner;
    // #16: this harness file is an assembly saved as a pre-made part (bought as one part
    // number: info.partNumber). None for drawings and ordinary assemblies.
    PremadeKind premade = PremadeKind::None;
    // #16: its housing's accessories (wedgelock, TPA...) come with it (D12-4).
    PremadeIncludes premadeIncludes; // pigtails: what comes with it (see PremadeIncludes)
    std::vector<RevisionEntry> revisions; // oldest first; `revision` is what the title block prints

    bool operator==(const HarnessInfo &) const = default;
};

// #34: how a pin takes its wire. Separate: with a terminal of its own, counted in the BOM.
// Included: the contact comes with the connector (the center of an RF connector). Shell: the
// connector's body, where shields land; any number of them.
enum class PinContact { Separate, Included, Shell };

struct Pin {
    QString id;
    QString label; // free-form: "1", "A1", "+", "GND", ...
    QString circuitText;
    QString terminalPartNumber;
    QString sealPartNumber;
    bool isCavityPlug = false;  // unused cavity fitted with a blind plug
    QString plugPartNumber;     // that plug's part number
    QString notes;
    QJsonObject extra;
    PinContact contact = PinContact::Separate;
    // #34: a line of a contact that carries several ("Center", "Shield", "3"); empty = an ordinary
    // pin. `sameContact`: in the same contact as the pin before it. See model/Contacts.h.
    QString line;
    bool sameContact = false;
    // #31: the wire color in the maker's own loom, for a pin from the built-in devices, e.g.
    // "violet/brown". For reference: it sets no wire's color. Empty = not known.
    QString makerColor;

    bool operator==(const Pin &) const = default;
};

// #45: the pins a connector's printed pinout lists: those with a wire, a cavity plug or a note;
// every one; or those in Connector::printPinIds.
enum class PrintedPins { Used, All, Chosen };

struct Connector {
    QString id;
    QString label;
    QString partNumber;
    QString manufacturer;
    QString description;
    Gender gender = Gender::None;
    QString notes;
    std::vector<Pin> pins; // ordered, kMinPins..kMaxPins
    QString backshellPartNumber;     // empty = none
    QString strainReliefPartNumber;  // e.g. the zip tie or clamp on the backshell; empty = none
    QString bootPartNumber;          // heat shrink boot over the back of it; empty = none
    bool factory = false; // already exists (factory harness): drawn dimmed, not built or counted
    PinSide schematicPinSide = PinSide::Both; // schematic drawing only
    bool schematicReverseRows = false;        // schematic shows the last pin at the top
    QJsonObject extra;
    PremadeTag premade; // #16: its housing came with this pre-made part (not counted again)
    // #41: a photo added in the harness, bytes as ConnectorPart::viewImage; empty = none. What to
    // show is connectorPicture().
    QByteArray picture;
    PrintedPins printedPins = PrintedPins::Used;
    QStringList printPinIds; // for Chosen; ids of pins that are gone are ignored
    // #31: the pin names, circuits and number of pins are not to be changed until unlocked.
    bool pinoutLocked = false;

    bool operator==(const Connector &) const = default;
};

struct PinRef {
    QString connectorId;
    QString pinId;
    bool operator==(const PinRef &) const = default;
};

struct SpliceRef {
    QString spliceId;
    bool operator==(const SpliceRef &) const = default;
};

struct FreeEndRef {
    QString freeEndId;
    bool operator==(const FreeEndRef &) const = default;
};

using WireEnd = std::variant<PinRef, SpliceRef, FreeEndRef>;

struct Gauge {
    double value = 0.0;
    GaugeSystem system = GaugeSystem::Awg;
    bool operator==(const Gauge &) const = default;
};

struct Wire {
    QString id;
    QString name; // circuit name / text
    WireEnd endA;
    WireEnd endB;
    QString baseColor;   // standard color name or #rrggbb
    QString stripeColor; // empty = no stripe
    Gauge gauge;
    QString wireTypeId; // library reference, empty = unassigned
    std::optional<double> lengthOverrideMm;
    std::vector<QString> routeSegmentIds; // manual route override, empty = automatic
    QString circuitId; // unique circuit number for build prints, e.g. "C001" (nextCircuitId)
    bool factory = false; // already exists (factory harness): drawn dimmed, not cut or counted
    // The splice, free end or pin lead each end uses on the schematic. On a pin (#30): the side
    // of the connector it leaves from; Auto = the side facing the wire's other end. A connector
    // drawn with leads on one side only (schematicPinSide) overrides it.
    WireLead leadA = WireLead::Auto;
    WireLead leadB = WireLead::Auto;
    SchematicRouteStyle schematicRouteStyle = SchematicRouteStyle::Square; // schematic drawing only
    QJsonObject extra;
    // #16: the wire came with this pre-made part, at its supplied length (lengthOverrideMm):
    // not cut. crimpA / crimpB: that end comes with a contact crimped on, its part number
    // ("" = as the pin's terminal part number, or unknown); nullopt = a bare end the builder
    // terminates.
    PremadeTag premade;
    std::optional<QString> crimpA;
    std::optional<QString> crimpB;
    // #16: this placed lead's Trim to, typed (a lead with a bare end; nullopt = the length its
    // route needs). Staggered splices, long OEM leads.
    std::optional<double> trimToMm;
    // #29 ident markers: the digits the sleeves on each end stand for, the one nearest the
    // connector first, e.g. "012"; "" = none. End B: nullopt = the same as end A. Read end B
    // through calc::wireIdents().
    QString identA;
    std::optional<QString> identB;

    bool operator==(const Wire &) const = default;
};

// Wires that run together as one cable: twisted (pair, triple, quad...), shielded, both, or
// a bought multi-conductor cable. Each conductor is an ordinary wire with its own two ends.
// A wire may be a conductor of several cables, e.g. two twisted pairs under one overall shield.
struct Cable {
    QString id;
    QString label; // e.g. "TP1", "CAN"
    // Conductors, each once: 2 or more, or 1 in a coax or a shielded wire (#34).
    std::vector<QString> wireIds;
    bool twisted = true;
    std::optional<double> layLengthMm; // length of one full twist; printed only
    // The shield (braid or foil) as a wire of its own, so each of its ends can go to a pin,
    // splice, eyelet or a bare end (trimmed back). Empty = not shielded. Never a conductor
    // of this or any cable, nor the shield of another.
    QString shieldWireId;
    CableSource source = CableSource::Built;
    QString partNumber;               // bought: the cable
    std::optional<double> jacketOdMm; // bought: the jacket's outer diameter
    QString shieldPartNumber;         // built: the braid or foil
    // #34: a coax: one conductor (the center) and the shield, bought by its part number
    // (Library::coaxParts), never twisted.
    bool coax = false;
    std::optional<double> impedanceOhm; // coax: typed here; nullopt = the library coax's
    QString notes;
    QJsonObject extra;

    bool shielded() const { return !shieldWireId.isEmpty(); }
    // Drawn as one wire in a tube rather than a bundle.
    bool singleConductor() const { return wireIds.size() == 1; }
    // A conductor or the shield.
    bool contains(const QString &wireId) const;
    bool operator==(const Cable &) const = default;
};

// One numbered connection point of a splice or free end (its number is its position, from 1).
// The list's length is the connection count. Read it through connectionPoints() (Queries.h),
// which matches it to the wires actually there.
struct ConnectionPoint {
    QString wireId;      // the wire landed on this point; empty = spare
    QString circuitText; // spare points only: the circuit planned for it (a wire carries its own name)

    bool operator==(const ConnectionPoint &) const = default;
};

// Splice covering (Phase 12, Dale): what goes over a splice. Heat shrink: a library part or
// Auto (the smallest heat shrink that goes over the wires there and grips them); Tape and
// Other: a library part or text as typed.
enum class SpliceCoveringKind { None, HeatShrink, Tape, Other };
// Which heat shrink Auto may pick (lined with adhesive, or not).
enum class ShrinkPick { Either, AdhesiveLined, Standard };

struct SpliceCovering {
    SpliceCoveringKind kind = SpliceCoveringKind::None;
    QString sleevingId; // library part; heat shrink: empty = Auto
    QString text;       // what to use when no library part is chosen (or extra detail)
    double lengthMm = 25.4; // one piece per splice
    ShrinkPick autoPick = ShrinkPick::Either;

    bool operator==(const SpliceCovering &) const = default;
};

struct Splice {
    QString id;
    QString label;
    QString partNumber;
    SchematicSymbol symbol = SchematicSymbol::None;
    std::vector<ConnectionPoint> points; // empty = one point per wire, in wire order
    QJsonObject extra;
    SpliceCovering covering; // none in files without it
    // The splice itself (butt splice, solder sleeve...), as typed; nullopt = not known. Heat
    // shrink over it must be at least this large (calc::spliceCoveringPart()).
    std::optional<double> bodyDiameterMm;
    std::optional<double> bodyLengthMm;
    // #47: wires too small for the splice part are made up with spare wire (CMA build-up), so they
    // are not reported as too small.
    bool buildUp = false;

    bool operator==(const Splice &) const = default;
};

// A wire end that is not on a connector or splice: flying lead, eyelet, ring terminal or
// bare end. Placed on the schematic like a splice; one or more wires end on it.
struct FreeEnd {
    QString id;
    FreeEndKind kind = FreeEndKind::FlyingLead;
    QString label;              // empty = none
    QString terminalPartNumber; // empty = none
    SchematicSymbol symbol = SchematicSymbol::None; // Power: the label names the supply, e.g. "12V+"
    // Cut ends only: the other cut end of the same cut, which shares its point in the layout.
    // Empty = not known (cuts made before this was recorded).
    QString pairedCutId;
    std::vector<ConnectionPoint> points; // empty = one point per wire, in wire order
    QJsonObject extra;

    bool operator==(const FreeEnd &) const = default;
};

struct LayoutNode {
    QString id;
    LayoutNodeType type = LayoutNodeType::Branch;
    QString refId; // connector/splice/free end id for those node types, else empty
    QPointF position;
    QJsonObject extra;
    // Splice and free end nodes only: further splices or free ends at the same point in the
    // loom as `refId`: splices side by side (the same distance from a connector), or the two
    // cut ends of a cut wire.
    std::vector<QString> sharedRefIds;
    // Drawing only: the middle of the name (with the distance under it) from `position`, where the
    // user dragged it. nullopt = placed automatically beside the symbol.
    std::optional<QPointF> labelOffset;

    bool operator==(const LayoutNode &) const = default;
};

// More sleeving over a segment's own sleeving (`sleevingId`), e.g. a heat shrink or braid
// over part of a branch. Schema 5.
struct ProtectionLayer {
    QString id;
    QString sleevingId; // library reference, empty = not chosen yet
    // Covered length, measured from the segment's nodeA (nodeB with fromNodeB) after
    // `offsetMm`. nullopt = to the other end.
    std::optional<double> lengthMm;
    double offsetMm = 0.0;
    bool fromNodeB = false;
    // Measured diameter of what it goes over (the bundle and the layers under it). nullopt =
    // the bundle diameter is used for its fit check.
    std::optional<double> underMm;
    // Length to cut, before waste, when it differs from the covered length (e.g. heat shrink
    // that shortens, or overlap at a breakout), with why. nullopt = the covered length.
    std::optional<double> cutLengthMm;
    QString cutLengthReason;
    QJsonObject extra;

    bool operator==(const ProtectionLayer &) const = default;
};

struct LayoutSegment {
    QString id;
    QString nodeA;
    QString nodeB;
    double lengthMm = 0.0; // entered value, not derived from drawing
    QString label;
    QString sleevingId; // library reference, empty = none
    SleevingCoverage sleevingCoverage = SleevingCoverage::Full;
    // Drawing only: the control point of a curved segment (quadratic Bezier) in the frame of
    // its ends, so the curve follows when they move: control = A + x * (B - A) + y * n, with
    // n = (B - A) turned 90 degrees, (-dy, dx). nullopt = straight.
    std::optional<QPointF> bend;
    QJsonObject extra;
    // Segments carrying only factory wires: the sleeving is added by this build (e.g. over
    // a cut and splice into the factory harness), so the BOM counts it. Without this, such a
    // segment's sleeving is taken to be the factory harness's own and is left out.
    bool addOnSleeving = false;
    // Extra sleeving over `sleevingId`, inside to outside. Counted in the BOM by the same
    // rule as the segment's sleeving (see addOnSleeving).
    std::vector<ProtectionLayer> protectionLayers;

    bool operator==(const LayoutSegment &) const = default;
};

// Which canvas a note is drawn on.
enum class NoteCanvas { Schematic, Layout };

// Free text on a canvas. Drawing only.
// Something fitted along the loom, counted in the BOM: an identification label (with an
// optional protective cover such as clear heat shrink) or a tie / strain relief. It sits on
// a layout segment, `offsetMm` from the segment's nodeA along its entered length.
enum class AccessoryKind { Label, Tie };

struct LayoutAccessory {
    QString id;
    AccessoryKind kind = AccessoryKind::Label;
    QString segmentId;
    double offsetMm = 0.0;
    QString text;            // labels: what is printed on it
    QString partNumber;      // label stock, tie part
    QString coverSleevingId; // labels: protective cover (library sleeving id), empty = none
    double coverLengthMm = 0.0;
    QString notes;
    QJsonObject extra;

    bool operator==(const LayoutAccessory &) const = default;
};

struct Note {
    QString id;
    NoteCanvas canvas = NoteCanvas::Layout;
    QString text;
    QPointF position; // top left of the text
    QString sheetId;  // schematic notes: the sheet it is on; empty = first sheet
    // Schematic notes only: set = an outline (e.g. an assembly such as a steering wheel),
    // drawn as a dashed box of this size from `position` with the text as its title.
    // Moving the outline moves what lies inside it. Drawing only, like any note.
    std::optional<QSizeF> frameSize;
    // Layout notes only: a numbered flag note, drawn as its number in a symbol at `position`
    // (where it refers to) with its text listed in the printed Notes box. Numbers come from
    // flagNoteNumbers() (Queries.h).
    bool flag = false;
    // Flag notes only (#12): what the note is about, by id: connectors, splices and free ends
    // (as in LayoutNode::refId), layout nodes (branch points), segments and accessories (labels,
    // ties). The square has a line to the first one placed in the layout and moves with it (not
    // with a segment or accessory: there its line stretches); each of the others gets a square
    // of its own with the same number, placed from it as the first one is.
    std::vector<QString> targetIds;
    QJsonObject extra;

    bool operator==(const Note &) const = default;
};

// Where an item sits on the schematic canvas. Presentation only.
struct SchematicPlacement {
    QPointF position;       // on the home sheet `sheetId`
    bool collapsed = false;
    int maxVisibleRows = 0; // connectors: rows shown before scrolling; 0 = show all
    // Connectors, splices, free ends: their home sheet; empty = first sheet.
    // Wire sheet entries (see Schematic::wireSheetKey): the sheet the wire is drawn on.
    QString sheetId;
    // Connectors, splices, free ends shown on further sheets: sheet id -> position there.
    // The item is the same on every sheet (one connector, one splice in the layout and BOM).
    std::map<QString, QPointF> alsoOn;
    // Connectors: the pins shown on a sheet (resolved sheet id -> pin ids), for connectors
    // too large to show whole on one page. A sheet without an entry shows every pin. Wires
    // on pins not shown on a sheet are drawn on a sheet that shows them (see wireSheets()).
    std::map<QString, QStringList> shownPins;
    QJsonObject extra;

    // Every sheet the item is shown on with its position there, home sheet first.
    // `resolvedHome` is Schematic::resolvedSheetId(sheetId).
    std::vector<std::pair<QString, QPointF>> sheetPositions(const QString &resolvedHome) const;
    // Replaces the sheets the item is shown on; the first entry becomes the home sheet.
    // Must not be empty. Pins shown on sheets no longer listed are forgotten.
    void setSheetPositions(const std::vector<std::pair<QString, QPointF>> &positions);
    // Pin ids shown on `sheet` (a resolved id), or null when every pin is shown there.
    const QStringList *shownPinsOn(const QString &sheet) const;
    // Position on `sheet`, or nullopt when not shown there.
    std::optional<QPointF> positionOn(const QString &resolvedHome, const QString &sheet) const;
    // Sets the position on `sheet`, adding the sheet if the item is not shown there yet.
    void setPositionOn(const QString &resolvedHome, const QString &sheet, const QPointF &position);

    bool operator==(const SchematicPlacement &) const = default;
};

// One page of the schematic. Each sheet has its own canvas coordinates; a wire whose ends
// are on different sheets is drawn on each as a lead to an off-sheet tag.
struct SchematicSheet {
    QString id;
    QString name; // empty = "Sheet N" by position
    QJsonObject extra;

    bool operator==(const SchematicSheet &) const = default;
};

inline const QString kDefaultSheetId = QStringLiteral("sheet1");

struct Schematic {
    // Key: connector, splice or free end id, or a wire id
    // for a wire whose route was dragged (position.x is the x of its vertical run).
    std::map<QString, SchematicPlacement> placements;
    // Never empty. Items whose sheetId is empty or unknown are on the first sheet.
    std::vector<SchematicSheet> sheets{SchematicSheet{kDefaultSheetId, {}, {}}};
    QJsonObject extra;

    // Index of the sheet `sheetId` resolves to (0 for empty or unknown ids).
    int sheetIndex(const QString &sheetId) const;
    // Resolved sheet id of an item placement or a note's sheetId.
    QString resolvedSheetId(const QString &sheetId) const { return sheets[size_t(sheetIndex(sheetId))].id; }
    // Home sheet of the item with this placement key (first sheet without a placement).
    QString sheetOf(const QString &placementKey) const;
    // True if the item is shown on `sheetId` (an item without a placement is on the first sheet).
    bool isOnSheet(const QString &placementKey, const QString &sheetId) const;
    // Sheets the item is shown on, in sheet order.
    std::vector<QString> sheetsOf(const QString &placementKey) const;
    // Position of the item on `sheetId`; nullopt without a placement or when not shown there.
    std::optional<QPointF> positionOn(const QString &placementKey, const QString &sheetId) const;
    // True if connector `connectorId` is on `sheetId` and shows pin `pinId` there.
    bool isPinOnSheet(const QString &connectorId, const QString &pinId, const QString &sheetId) const;
    // Key of the placement entry holding the sheet a wire was drawn on (its sheetId only).
    static QString wireSheetKey(const QString &wireId) { return wireId + QStringLiteral("#sheet"); }

    bool operator==(const Schematic &) const = default;
};

// A BOM line the user adds by hand (tape, zip ties...), saved in bom.json.
struct BomExtra {
    QString id;
    QString partNumber;
    QString description;
    double quantity = 1.0;
    QString unit; // free text, e.g. "ea", "roll", "ft"
    QString notes;
    QJsonObject extra;

    bool operator==(const BomExtra &) const = default;
};

// ---- Parts libraries (5.7) ----------------------------------------------------------
// Wire types with outer diameters, and sleeving. Each user keeps a library; a harness file
// embeds the entries it uses so it opens the same way on another machine. Shipped seed
// values are approximate.

struct WireOuterDiameter {
    Gauge gauge;
    double odMm = 0.0; // insulated outer diameter
    bool operator==(const WireOuterDiameter &) const = default;
};

struct WireType {
    QString id;
    QString name; // e.g. "GXL"
    std::vector<WireOuterDiameter> outerDiameters;
    // Shipped seed data not verified by the user; the UI must label it approximate.
    bool approximate = false;
    QJsonObject extra;

    // OD for an exact gauge match, or nullopt.
    std::optional<double> outerDiameterMm(const Gauge &gauge) const;
    bool operator==(const WireType &) const = default;
};

// Braided: expandable braid (e.g. PET). NonExpandingBraid: braid of a fixed size (e.g. nylon
// multifilament), which cannot be stretched over a connector. Sizes are checked the same way
// for both (calc::checkSleeving).
enum class SleevingKind { Braided, SplitLoom, HeatShrink, Other, NonExpandingBraid };

struct Sleeving {
    QString id;
    QString family;    // the "type" the user picks, e.g. "PET braided"
    SleevingKind kind = SleevingKind::Other;
    QString sizeLabel; // e.g. "1/4 in"
    double innerDiameterMm = 0.0; // nominal / as-supplied inner diameter
    std::optional<double> recoveredDiameterMm; // heat shrink: fully recovered diameter
    bool approximate = false; // see WireType::approximate
    QJsonObject extra;
    bool adhesiveLined = false; // heat shrink lined with adhesive (splice covering Auto pick)

    bool operator==(const Sleeving &) const = default;
};

// Connector parts are identified by part number (what pins and connectors store), unique
// per kind.

// A terminal, seal or cavity plug that goes in a connector cavity.
enum class PinPartKind { Terminal, Seal, Plug };

struct PinPart {
    PinPartKind kind = PinPartKind::Terminal;
    QString partNumber;
    QString manufacturer;
    QString description;
    // Terminals: accepted conductor size, smallest and largest (each may be AWG or mm2).
    // Empty = not specified.
    std::optional<Gauge> wireMin;
    std::optional<Gauge> wireMax;
    // Terminals rated in both units (datasheets often give "16-20 AWG (0.5-1.5 mm2)", and
    // the two ranges are not the same area): the mm2 rating, when wireMin / wireMax are AWG.
    // A metric wire is checked against these. Empty = not given (see calc::wireSizeFit).
    std::optional<double> wireMinMm2;
    std::optional<double> wireMaxMm2;
    // Terminals and seals: accepted insulation outer diameter.
    std::optional<double> insulationMinMm;
    std::optional<double> insulationMaxMm;
    // Contact (cavity) size it is made for, as the maker names it: "20", "16", "12", "22D".
    // Housings such as the Deutsch HDP or MIL-DTL-38999 mix sizes; see
    // ConnectorPart::cavitySizes. Empty = not specified (fits any cavity).
    QString contactSize;
    // Terminals: the lines a contact with several has ("Center", "Shield"), so a pin it is put on
    // gets them (#34). Empty = one, like most.
    QStringList lines;
    // Tools to fit and remove it, as the shop names them (#27); each may be empty.
    struct Tools {
        QString crimper;
        QString locator; // or die / positioner
        QString extraction;
        QString insertion;
        bool isEmpty() const
        {
            return crimper.isEmpty() && locator.isEmpty() && extraction.isEmpty() && insertion.isEmpty();
        }
        bool operator==(const Tools &) const = default;
    };
    Tools tools;
    bool approximate = false; // see WireType::approximate
    QJsonObject extra;

    bool operator==(const PinPart &) const = default;
};

// A part every connector of a housing needs besides its cavity parts: a wedgelock, TPA, CPA,
// cover... (`name` is free text). Counted in the BOM once per connector, `quantity` times.
struct HousingAccessory {
    QString name;       // e.g. "Wedgelock"
    QString partNumber; // e.g. "W2S"
    int quantity = 1;

    bool operator==(const HousingAccessory &) const = default;
};

enum class PictureSide { Bottom, Left, Top, Right };

// A connector housing and the cavity parts made for it.
struct ConnectorPart {
    QString partNumber;
    QString manufacturer;
    QString family; // e.g. "Deutsch DT"
    QString description;
    Gender gender = Gender::None;
    QStringList cavityLabels; // one per cavity, in order
    // Contact size each cavity takes, in cavityLabels order (PinPart::contactSize). Empty
    // list, or an empty entry = not specified. Shorter than cavityLabels: the rest unspecified.
    QStringList cavitySizes;
    QStringList terminals;    // compatible part numbers
    QStringList seals;
    QStringList plugs;
    std::vector<HousingAccessory> accessories; // wedgelock, TPA, CPA...; empty = none
    // A picture of it, e.g. the mating face with its cavity numbers (#28): the bytes of a PNG,
    // JPEG or SVG file, given by the user. Empty = none.
    QByteArray viewImage;
    // How large it prints, in percent of the size pictures print at by themselves.
    int viewImageScale = 100;
    // #35: drawn in the layout in place of the plug symbol; bytes as viewImage. Empty = the
    // symbol. Its longer side is `layoutImageSize` drawing units (the grid is 10; the plug
    // symbol about 24), and the wires leave its `layoutImageWires` side: the picture is turned
    // so that side faces them.
    QByteArray layoutImage;
    double layoutImageSize = 60.0;
    PictureSide layoutImageWires = PictureSide::Bottom;
    // #34, RF connectors: the impedance, and the part numbers of the coax it is made for
    // (empty = not specified).
    std::optional<double> impedanceOhm;
    QStringList coaxCables;
    bool approximate = false; // see WireType::approximate
    QJsonObject extra;

    // Compatible part numbers of `kind`.
    const QStringList &parts(PinPartKind kind) const;
    // Contact size of the cavity a connector pin sits in: the cavity labeled like the pin,
    // else the cavity at the pin's position `pinIndex`. Empty = not specified.
    QString cavitySizeFor(const QString &pinLabel, int cavityIndex) const;
    bool operator==(const ConnectorPart &) const = default;
};

// Molded heat shrink boots (and breakout boots) from the parts library.
enum class BootKind { Straight, Angle45, Angle90, TBreakout, YBreakout, MultiLeg, Inline };

// One end of a boot. The first opening of a connector boot goes on the connector, the last
// one grips the wires.
struct BootOpening {
    QString label; // as on the drawing, e.g. "A"
    std::optional<double> expandedMm;  // inside diameter as supplied
    std::optional<double> recoveredMm; // inside diameter fully shrunk
    bool operator==(const BootOpening &) const = default;
};

struct BootPart {
    QString partNumber;
    QString manufacturer;
    QString family;
    QString description;
    BootKind kind = BootKind::Straight;
    QString material;
    QString adhesive; // e.g. "none", "pre-coated"
    std::vector<BootOpening> openings;
    QStringList connectors; // housing part numbers it is made for; empty = not listed
    bool approximate = false; // see WireType::approximate
    QJsonObject extra;
    bool operator==(const BootPart &) const = default;
};

// #29: an ident marker, a colored heat shrink sleeve that stands for one digit. Listed by
// digit and part number, as one part number may cover several colors.
struct IdentPart {
    QString partNumber;
    QString manufacturer;
    QString family; // e.g. the kit it comes from
    QString description;
    int digit = 0;  // 0 to 9
    QString color;  // standard color name or #rrggbb; empty = calc::defaultIdentColor()
    QString size;   // as printed on the packet, e.g. "1/8 in"
    std::optional<double> wireMinMm; // insulation outer diameters it takes
    std::optional<double> wireMaxMm;
    bool approximate = false; // see WireType::approximate
    QJsonObject extra;
    bool operator==(const IdentPart &) const = default;
};

// #34: a coax cable, bought by length.
struct CoaxPart {
    QString partNumber; // or its type, e.g. "RG-58C/U"
    QString manufacturer;
    QString description;
    std::optional<double> impedanceOhm;
    std::optional<double> outerDiameterMm; // over the jacket
    std::optional<Gauge> centerGauge;
    bool approximate = false; // see WireType::approximate
    QJsonObject extra;
    bool operator==(const CoaxPart &) const = default;
};

// How wires go into a splice part.
enum class SpliceStyle {
    Butt,     // two ends, each crimped on its own wires: the rating is for each end
    Parallel, // one barrel without a stop, wires from either end: the rating is for all of them
};

// #47: a splice that is bought: a butt or parallel crimp, a solder sleeve. A splice soldered or
// welded without a part needs none.
struct SplicePart {
    QString partNumber;
    QString manufacturer;
    QString description;
    SpliceStyle style = SpliceStyle::Butt;
    // The total wire one end (Butt) or the barrel (Parallel) takes; as PinPart::wireMin etc.
    std::optional<Gauge> wireMin;
    std::optional<Gauge> wireMax;
    std::optional<double> wireMinMm2;
    std::optional<double> wireMaxMm2;
    std::optional<double> outerDiameterMm; // the splice's own size: the heat shrink goes over it
    std::optional<double> lengthMm;
    QString crimper;
    bool approximate = false; // see WireType::approximate
    QJsonObject extra;
    bool operator==(const SplicePart &) const = default;
};

// What a unit price is for, and what `PartPrice::key` holds.
enum class PriceKind {
    Part,     // one of a part: its part number
    Wire,     // a meter of wire: wirePriceKey()
    Cable,    // a meter of cable or shield braid: its part number
    Sleeving, // a meter of sleeving: the library entry's id
    Item,     // one unit of a BOM "Other items" row without a part number: its description
};

// A price the user typed or imported. Kept in the parts library: a harness file has none, so it
// can be sent to anyone, unless it is a copy saved to share them (bom::sharedCopy()).
struct PartPrice {
    PriceKind kind = PriceKind::Part;
    QString key;
    double price = 0;    // per piece, or per meter; in the user's currency (a preference, not stored)
    int minQuantity = 1; // the supplier's price is for buying at least this many
    QString date;        // "2026-12-26": when it was typed or imported

    bool operator==(const PartPrice &) const = default;
};

struct Library {
    std::vector<WireType> wireTypes;
    std::vector<Sleeving> sleevings;
    std::vector<ConnectorPart> connectorParts;
    std::vector<PinPart> pinParts;
    std::vector<BootPart> bootParts;
    std::vector<IdentPart> identParts;
    std::vector<CoaxPart> coaxParts;
    std::vector<SplicePart> spliceParts;
    std::vector<PartPrice> prices; // one per kind and key; no entry = no price known
    // Set by harnessLibrary() only, never saved: the entries that came with the harness file.
    // Automatic choices (heat shrink on splices, ident markers) take these first, so a file
    // comes out the same whatever else the reader's library has.
    struct FromFile {
        std::set<QString> sleevings;                // ids
        std::set<std::pair<int, QString>> idents;   // digit, part number
        bool operator==(const FromFile &) const = default;
    };
    FromFile fromFile;

    // nullptr: none. Empty keys have none.
    const PartPrice *price(PriceKind kind, const QString &key) const;
    // Replaces the price of `price.kind` and `price.key` (kept in order of adding).
    void setPrice(const PartPrice &price);
    void clearPrice(PriceKind kind, const QString &key);
    const WireType *wireType(const QString &id) const;
    const Sleeving *sleeving(const QString &id) const;
    // By part number; empty part numbers match nothing.
    const ConnectorPart *connectorPart(const QString &partNumber) const;
    const PinPart *pinPart(PinPartKind kind, const QString &partNumber) const;
    const BootPart *bootPart(const QString &partNumber) const;
    const IdentPart *identPart(int digit, const QString &partNumber) const;
    const CoaxPart *coaxPart(const QString &partNumber) const; // any case
    const SplicePart *splicePart(const QString &partNumber) const;
    // Distinct sleeving families in catalog order.
    QStringList sleevingFamilies() const;
    bool isEmpty() const
    {
        return wireTypes.empty() && sleevings.empty() && connectorParts.empty() && pinParts.empty()
               && bootParts.empty() && identParts.empty() && coaxParts.empty() && spliceParts.empty()
               && prices.empty();
    }
    bool operator==(const Library &) const = default;
};

// A wire ticked off as cut on the bench (progress.json). Build progress, not design: kept
// apart from Wire so undoing a wire edit never changes it, and not on the undo stack.
struct CutMark {
    QString wireId;
    std::optional<double> cutMm; // the wire's cut length when it was ticked; nullopt: it had none

    bool operator==(const CutMark &) const = default;
};

struct Harness {
    HarnessInfo info;
    Settings settings;
    QDateTime createdAt; // UTC; invalid = set on first save
    std::vector<Connector> connectors;
    std::vector<Wire> wires;
    std::vector<Cable> cables; // cables.json
    std::vector<Splice> splices;
    std::vector<FreeEnd> freeEnds;
    std::vector<LayoutNode> layoutNodes;
    std::vector<LayoutSegment> layoutSegments;
    std::vector<LayoutAccessory> accessories; // layout.json "accessories"
    std::vector<Note> notes; // both canvases; layout.json and schematic.json hold their own
    Schematic schematic;
    Library library; // embedded library entries (library.json)
    std::vector<BomExtra> bomExtras; // bom.json
    std::vector<CutMark> cutMarks; // progress.json; one per wire, in the order ticked
    QJsonObject extra; // unknown keys of harness.json
    // Container entries this version does not parse (from newer versions), kept
    // byte-for-byte.
    std::map<QString, QByteArray> otherEntries;

    bool operator==(const Harness &) const = default;
};

} // namespace tbh
