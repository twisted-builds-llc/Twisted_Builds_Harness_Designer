// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QStringList>
#include "model/Harness.h"

#include <QHash>
#include <QSet>

#include <algorithm>

namespace tbh {

// Ids of wires with at least one end on the connector.
std::vector<QString> wiresOnConnector(const Harness &harness, const QString &connectorId);
// Ids of wires with at least one end on one of the given pins of the connector.
std::vector<QString> wiresOnPins(const Harness &harness, const QString &connectorId,
                                 const QSet<QString> &pinIds);
// Ids of wires with at least one end on the splice.
std::vector<QString> wiresOnSplice(const Harness &harness, const QString &spliceId);
// Ids of wires with at least one end on the free end.
std::vector<QString> wiresOnFreeEnd(const Harness &harness, const QString &freeEndId);
// The free end with this id, or null.
const FreeEnd *findFreeEnd(const Harness &harness, const QString &id);

// The numbered connection points of a splice or free end (`end` is a SpliceRef or
// FreeEndRef; empty for a pin or an unknown item), matched to the wires really there:
// - a point keeps its wire while that wire still ends on the item (each wire once);
// - other points are spare (a stale wire id is dropped, planned circuit text kept);
// - wires on the item that no point names (all of them in files from before points
//   existed, or one drawn on the schematic) take the spare points without circuit text
//   first, in wire order, then new points at the end.
// So the count is at least the number of wires there.
std::vector<ConnectionPoint> connectionPoints(const Harness &harness, const WireEnd &end);
// The stored points of a splice or free end (as saved; not matched), or null.
const std::vector<ConnectionPoint> *storedConnectionPoints(const Harness &harness, const WireEnd &end);
// Numbers of the layout flag notes (Note::flag), from 1, in the order the notes are in the
// harness (the order they were made), with no gaps. Other notes are not listed.
QHash<QString, int> flagNoteNumbers(const Harness &harness);
// The flag notes in number order: (number, text).
std::vector<std::pair<int, QString>> flagNotesInOrder(const Harness &harness);

// One connection point as shown in Properties and the schematic tooltip.
struct ConnectionPointRow
{
    int number = 0;     // from 1
    QString wireId;     // empty = spare
    QString circuitId;  // the wire's, e.g. "C001"
    QString circuit;    // the wire's name, or a spare point's planned circuit
    QString wiredTo;    // describeWireEnd() of the wire's other end
    QString otherSheet; // that end's sheet name when the wire is drawn as an off-sheet tag
};
std::vector<ConnectionPointRow> connectionPointRows(const Harness &harness, const WireEnd &end);
// The rows as lines for a tooltip, e.g. "1: C001 IGN -> ECU : 3 (Sheet 2)", "2: spare".
QStringList connectionPointLines(const Harness &harness, const WireEnd &end);
// "Flying lead", "Eyelet", "Ring terminal", "Bare end".
QString freeEndKindName(FreeEndKind kind);
// Kind name plus label, e.g. "Eyelet GND".
QString describeFreeEnd(const FreeEnd &end);
// Layout node type that stands for a free end of this kind (ring terminals draw as eyelets).
LayoutNodeType layoutNodeTypeFor(FreeEndKind kind);
// A point that sits inside a loom rather than ending one: a splice, or a cut (Cut free end).
// Such points can be placed along a bundle and have a stub moved into it.
bool isLoomPoint(const Harness &harness, const LayoutNode &node);
// Ids of wires with an end on any splice or free end the layout node holds (refId and
// sharedRefIds), in model order.
std::vector<QString> wiresAtLayoutNode(const Harness &harness, const LayoutNode &node);

// False for an empty circuit text and for what a pin with no circuit says instead: "N/C" (no connect),
// or "Not documented" in a built-in device. These never name a wire or spread to other pins.
bool namesCircuit(const QString &circuitText);

// Circuit text copied across wires, only into empty fields. Each listed wire is taken
// with its net: every wire reachable through splices (connector pins end the net).
// The net's text is the first non-empty pin text, the listed wire's own pins first.
// - every empty pin in the net gets that text;
// - every unnamed wire in the net takes its own pin's text, else the net's text.
// Existing text is never overwritten, so the copy happens once and later edits on either
// end stay independent. Unknown wire ids are skipped.
struct CircuitTextFill
{
    QSet<QString> connectorIds; // connectors whose pins changed
    QSet<QString> wireIds;      // wires whose name changed
};
// A pin that only has a placeholder (namesCircuit()) counts as empty.
CircuitTextFill fillEmptyCircuitText(Harness &harness, const std::vector<QString> &wireIds);
// A renamed circuit text follows across the nets of the listed wires (same nets as
// fillEmptyCircuitText): every pin whose text is exactly `oldText` and every wire named
// exactly `oldText` gets `newText`. Pins and wires named something else are left alone.
// Does nothing if either text is empty or they are equal.
CircuitTextFill renameCircuitText(Harness &harness, const std::vector<QString> &wireIds,
                                  const QString &oldText, const QString &newText);

// Cables a wire is in, as a conductor or as the shield, in model order.
std::vector<const Cable *> cablesOfWire(const Harness &harness, const QString &wireId);
// Keeps cables valid after wires went away: missing conductors are dropped, a missing shield
// is cleared, and cables left with no conductor, or with one that has no shield, are removed
// (a coax stays a coax without one).
void pruneCables(Harness &harness);

// Human-readable end description, e.g. "ECU-A : A1", "S1", "Ring terminal".
QString describeWireEnd(const Harness &harness, const WireEnd &end);
// e.g. "5V REF (ECU-A : A1 - SENSOR : +)".
QString describeWire(const Harness &harness, const Wire &wire);

// The sheet's name, or "Sheet N" (N = position, from 1) when it has none.
QString sheetDisplayName(const Schematic &schematic, int index);
// Placement key of the item a wire end is on: connector, splice or free end id.
QString wireEndItemId(const WireEnd &end);

// Where a wire appears on the schematic. A wire can be shown on several sheets (like a
// connector shared by sheets); it stays one wire. It is drawn in full (`sheets`) on each of
// its own sheets that shows both its ends; without any, on the first sheet in order showing
// both. When the ends share no sheet, each end gets a lead to an off-sheet tag on
// `tagSheetA` / `tagSheetB`: the wire's first own sheet if that end is shown there, else the
// end's home sheet, else the first sheet showing it.
// An end on a connector pin counts as shown on a sheet only if the connector shows that pin
// there (SchematicPlacement::shownPins).
struct WireSheets
{
    std::vector<QString> sheets; // in sheet order; empty when the ends share no sheet
    QString tagSheetA;
    QString tagSheetB;

    bool drawnOn(const QString &sheetId) const
    {
        return std::find(sheets.begin(), sheets.end(), sheetId) != sheets.end();
    }
};
WireSheets wireSheets(const Harness &harness, const Wire &wire);

// Something a layout node can stand for: a connector, a splice or a free end.
struct LayoutRef
{
    QString refId; // LayoutNode::refId value
    LayoutNodeType nodeType;
    QString label;
};

// "18 AWG", "0.5 mm²".
QString gaugeText(const Gauge &gauge);
// Reads a wire size as gaugeText() shows it: "18 AWG", "18", "0.5 mm²", "0.5 mm2", "0.5mm"
// (locale or C decimal point). No unit means AWG. Empty or unreadable text gives nullopt.
std::optional<Gauge> parseGauge(const QString &text);
// One end of a terminal's wire rating as the parts table and parts CSV show it: one size
// ("20 AWG", "0.5 mm²"), or an AWG and a mm2 size for a dual-rated part, separated by "/"
// ("20 AWG / 0.5 mm²", either order). Parsed: `gauge` gets the AWG (or the only size),
// `mm2` the mm2 of a pair. Empty text clears both and is valid; false = unreadable.
QString wireRatingText(const std::optional<Gauge> &gauge, const std::optional<double> &mm2);
bool parseWireRating(const QString &text, std::optional<Gauge> *gauge, std::optional<double> *mm2);

// Circuit ids: "C" + a number of at least three digits. The next one is one more than the
// highest such id in use (ids typed in another form are ignored), e.g. C001 for none.
QString circuitIdForNumber(int number);
int nextCircuitNumber(const Harness &harness);
QString nextCircuitId(const Harness &harness);

// Wire ends a wire can be connected to, by their describeWireEnd() text: every connector
// pin ("X1 : 3"), splice and free end, in model order.
struct WireEndChoice
{
    QString text;
    WireEnd end;
};
std::vector<WireEndChoice> wireEndChoices(const Harness &harness);
// The choice whose text matches `text`, ignoring case and spaces ("x1:3" finds "X1 : 3").
// The first match wins when labels repeat.
std::optional<WireEnd> findWireEnd(const Harness &harness, const QString &text);

// Connecting a pin by naming the ends it is wired to: names are describeWireEnd() texts,
// comma separated (e.g. "ECU : 3, S1"; findWireEnd() matching).
// The current text for a pin: the far ends of its wires, in wire order.
QString pinConnectionsText(const Harness &harness, const PinRef &pin);
// What it takes to make `pin` wired to exactly the ends `text` names. Wires to ends no
// longer named are moved to newly named ends, pairing them in order, so they keep their
// color, gauge and name; named ends left over get new wires, wires left over are removed.
// Names that match nothing, or name the pin itself, go to `unknown` (the plan is otherwise
// empty then). Repeated names count once.
struct PinConnectionPlan
{
    struct Move
    {
        QString wireId;
        bool endB = false; // which end of the wire moves
        WireEnd end;
    };
    QStringList unknown;
    std::vector<Move> moves;
    std::vector<WireEnd> adds;
    std::vector<QString> removals;

    bool isEmpty() const { return moves.empty() && adds.empty() && removals.empty(); }
};
PinConnectionPlan planPinConnections(const Harness &harness, const PinRef &pin, const QString &text);

// All connectors, splices and free ends, in model order.
std::vector<LayoutRef> layoutRefs(const Harness &harness);
// Label for whatever a layout node references ("" for none or branch points).
QString layoutRefLabel(const Harness &harness, const QString &refId);

// Pins of a connector shown on a schematic sheet (SchematicPlacement::shownPins), as text:
// comma separated pin labels, where three or more pins in a row (in pin order) become a
// range "first-last", e.g. "1-25, 61". Ids the connector lacks are left out.
QString shownPinsText(const Connector &connector, const QStringList &pinIds);
// Reads such text: each item is a pin label, a range "A-B" of the pins from A to B in pin
// order (either way round), or a pattern such as "A1-8" (expandPinPattern()). Returns the
// pin ids in pin order; an empty list for empty text; nullopt and `error` for an unknown pin.
std::optional<QStringList> parseShownPins(const Connector &connector, const QString &text, QString *error);
// Ids of the pins with at least one wire on them, in pin order.
QStringList wiredPinIds(const Harness &harness, const Connector &connector);

// The connector's picture: its own, else that of another connector with its part number, else
// the library's for the housing. Empty = none.
QByteArray connectorPicture(const Harness &harness, const Library &library, const Connector &connector);

} // namespace tbh
