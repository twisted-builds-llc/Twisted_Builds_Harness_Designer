// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

// Wire routing through the layout graph and wire length (PROJECT_PLAN.md 5.5, 8.1).

#include "model/Harness.h"

#include <QHash>
#include <QSet>

#include <optional>

namespace tbh::calc {

enum class RouteStatus {
    Ok,
    EndANotInLayout, // no layout node references end A
    EndBNotInLayout,
    NoPath,          // both ends placed, but not connected
    InvalidOverride, // routeSegmentIds is not a connected path between the ends
    SegmentWithoutLength, // routed, but a segment on the way has no length yet: only from
                          // wireLength(), never from LayoutGraph::route()
};

struct Route
{
    RouteStatus status = RouteStatus::NoPath;
    std::vector<QString> segmentIds; // in order from end A
};

// Layout node key of a wire end: connector, splice or free end id.
// Layout nodes reference ends through LayoutNode::refId with the same key.
QString endKey(const Wire &wire, bool endB);

// Allowance category of a wire end.
EndType endType(const Harness &harness, const WireEnd &end);

// Adjacency view of the layout, built once and queried per wire.
class LayoutGraph
{
public:
    explicit LayoutGraph(const Harness &harness);

    // Node referencing the wire end, or empty.
    QString nodeForEnd(const Wire &wire, bool endB) const;
    // Manual override if set (validated), else the shortest path by entered length.
    // Layouts are normally trees, where the path is unique.
    Route route(const Wire &wire) const;
    double segmentLengthMm(const QString &segmentId) const { return m_lengths.value(segmentId); }
    // The two nodes of a segment (empty if there is no such segment).
    std::pair<QString, QString> segmentNodes(const QString &segmentId) const { return m_segmentNodes.value(segmentId); }
    // Node id -> distance from `from` along the loom by entered length, for every node
    // connected to it (`from` itself at 0).
    QHash<QString, double> distancesFrom(const QString &from) const;

private:
    struct Edge
    {
        QString segmentId;
        QString otherNode;
    };
    Route shortestPath(const QString &from, const QString &to) const;
    // Dijkstra on entered lengths from `from`, stopping once `to` (if given) is reached.
    // `previous` maps a node to the node and segment it is reached from.
    QHash<QString, double> search(const QString &from, const QString &to,
                                  QHash<QString, std::pair<QString, QString>> *previous) const;
    bool isPath(const std::vector<QString> &segmentIds, const QString &from, const QString &to) const;

    QHash<QString, std::vector<Edge>> m_adjacency;
    QHash<QString, std::pair<QString, QString>> m_segmentNodes;
    QHash<QString, double> m_lengths;
    QHash<QString, QString> m_nodeByRef;
};

// Rounds up to a multiple of `increment` (no rounding if increment <= 0). Values within
// 1e-9 increments of a multiple count as that multiple, so 100.0 stays 100.
double roundUpToIncrement(double value, double increment);
// What cut lengths of a new drawing in `units` round up to: 1/16 in for inches, else 1 mm.
double standardRoundingMm(Units units);
// #32: the cut length rounding of a harness converted from one unit to another. The standard
// goes to the standard (1/16 in to 1 mm); one the user chose to the nearest multiple of the
// new standard, at least one (1/8 in to 3 mm). None (0) stays none.
double convertedRoundingMm(double roundingMm, Units from, Units to);
// Every length of the harness in `units`: they are kept in millimeters, so only what they are
// shown in changes, and the step cut lengths are rounded up to.
void convertUnits(Harness &harness, Units units);

// Every step of 8.1, kept so the UI can explain the number:
//   base   = sum of route segment lengths
//   ends   = allowance(end A) + allowance(end B)
//   twist  = base * twistTakeUpPercent / 100 for a conductor of a built twisted cable, else 0
//   loop   = (base + ends + twist) * serviceLoopPercent / 100
//   total  = base + ends + twist + loop
//   cut    = roundUp(total, lengthRoundingIncrement), or the override if set
struct WireLength
{
    RouteStatus status = RouteStatus::NoPath;
    std::vector<QString> segmentIds;
    double baseMm = 0;
    double endAllowanceAMm = 0;
    double endAllowanceBMm = 0;
    double twistTakeUpMm = 0;
    double serviceLoopMm = 0;
    double totalMm = 0;
    double cutMm = 0;
    bool overridden = false;

    // True if cutMm is meaningful (routed, or overridden).
    bool isKnown() const { return overridden || status == RouteStatus::Ok; }
};

WireLength wireLength(const Harness &harness, const LayoutGraph &graph, const Wire &wire);

// True if the wire is a conductor of a built, twisted cable (it gets the twist take-up).
bool isTwistedByBuilder(const Harness &harness, const QString &wireId);

// Length of the run a cable's conductors share in the layout: the summed lengths of the
// segments every conductor is routed through. Empty if a conductor is not routed
// or a shared segment has no length.
std::optional<double> cableRunLengthMm(const LayoutGraph &graph, const Harness &harness, const Cable &cable);

// #34: the length typed for a cable: the longest override of its conductors, when every one has
// an override. It is what the cable is cut to, in place of its run. Empty otherwise, and for the
// leads of a pre-made part, whose override is the length they came with.
std::optional<double> cableTypedLengthMm(const Harness &harness, const Cable &cable);

// #34: the one piece a bought cable (not a coax) is cut to: it has to reach both ends of its
// longest conductor, or of its shield. Factory wires and the leads of a pre-made part are not
// cut, so they do not count.
struct CableCut {
    struct Conductor {
        const Wire *wire = nullptr;
        std::optional<double> cutMm; // what this one needs, nullopt if not known
    };
    std::vector<Conductor> wires; // in the cable's order, its shield last; empty: nothing to cut
    std::optional<double> cutMm;  // nullopt: the length of a conductor is not known
    bool typed = false;           // typed on every conductor: then exactly the longest of these
    bool segmentWithoutLength = false;
};
CableCut boughtCableCut(const Harness &harness, const LayoutGraph &graph, const Cable &cable);

// Why a wire is not routed, e.g. "SENSOR : 2 is not placed in the layout". Empty for Ok.
QString routeStatusReason(const Harness &harness, const Wire &wire, RouteStatus status);

// Segment id -> ids of the routed wires passing through it.
QHash<QString, std::vector<QString>> wiresBySegment(const Harness &harness, const LayoutGraph &graph);

// Length of the run a splice point sits in: the splice node must have exactly two segments;
// the run extends both ways through further two-segment splice nodes and ends at any other
// node (connector, branch, ...). Returns the summed segment lengths, or nullopt if the node is
// not such a splice or a segment in the run has no length.
std::optional<double> spliceRunLengthMm(const Harness &harness, const QString &spliceNodeId);

// Where a splice sits in its run (see spliceRunLengthMm()), measured the way a builder finds
// it: from the connector at an end of the run (the nearer one when both ends are
// connectors), or from the nearer end when neither is. `fromNodeId` is that end's layout
// node, `distanceMm` the summed segment lengths from it to the splice. Nullopt when
// spliceRunLengthMm() is.
struct SplicePosition
{
    QString fromNodeId;
    double distanceMm = 0;
};
std::optional<SplicePosition> splicePositionInRun(const Harness &harness, const QString &spliceNodeId);

// A point along a wire's route, `distanceMm` from one end (see pointAlongRoute()): inside
// `segmentId`, `offsetMm` from its end nearer that wire end (`fromNodeA` says which end of
// the segment that is), or exactly on point `atNodeId` (segmentId then empty).
struct RoutePoint
{
    QString segmentId;
    bool fromNodeA = true;
    double offsetMm = 0;
    QString atNodeId;
};
// Where the point `distanceMm` along the wire's route from end A (or end B) lies. Empty
// when the wire is not routed, a segment on the way has no length, or the distance is not
// strictly between the wire's two ends.
std::optional<RoutePoint> pointAlongRoute(const LayoutGraph &graph, const Wire &wire, bool fromEndB,
                                          double distanceMm);

// Parts of the layout that belong only to the existing (factory) harness: segments whose
// routed wires are all factory wires (at least one), segments with no routed wires that run
// between two factory connectors, and points whose segments are all such
// segments (at least one), or a factory connector's point with no segments.
struct FactoryParts
{
    QSet<QString> segmentIds;
    QSet<QString> nodeIds;
};
FactoryParts factoryOnlyParts(const Harness &harness, const QHash<QString, std::vector<QString>> &wiresBySegment);

// The factory connector (Connector::factory) nearest to layout node `nodeId` along the loom,
// by entered length, and how far it is: where an installer measures from to find a cut.
// Empty if no factory connector is placed and connected to it.
struct FactoryDistance
{
    QString connectorId;
    double distanceMm = 0;
};
std::optional<FactoryDistance> nearestFactoryConnector(const Harness &harness, const LayoutGraph &graph,
                                                       const QString &nodeId);

struct Problem
{
    // PartMismatch: itemId is the connector or free end whose part does not suit its wire
    // or housing (see calc/PartFit.h).
    // CableSplit / CableWithoutDiameter: itemId is the cable.
    enum class Kind {
        UnroutedWire,
        SegmentWithoutLength,
        SleevingTooSmall,
        DuplicateCircuitId,
        PartMismatch,
        CableSplit,
        CableWithoutDiameter,
        ProtectionOutsideSegment, // itemId: the segment
        ConnectorNotInLayout,     // itemId: the connector
        // #16 (D12-6): a supplied (pre-made) wire too short for its route, or its typed Trim to
        // longer than the supplied length or shorter than the route needs. An error.
        SuppliedTooShort, // itemId: the wire
        // #16 (D12-7): a fixed-length supplied wire (both ends crimped) with much more length
        // than its route needs (ProblemOptions). A warning.
        SuppliedSlack, // itemId: the wire
        // Heat shrink over a splice that does not fit it or its wires, or is shorter than the
        // splice (calc::spliceCoveringPart()). A warning.
        SpliceCoveringFit, // itemId: the splice
        // #16: a placed pre-made part with some of its connectors or leads deleted. A warning.
        IncompletePremade, // itemId: a connector or wire that is left
        // Two connectors, or two splices, with the same label: "Wired to" and the build sheets
        // name them by label. A warning, on the later ones.
        DuplicateLabel, // itemId: the connector or splice
        // #29: a wire end with more ident markers than the harness allows
        // (Settings::maxIdents). A warning.
        TooManyIdents, // itemId: the wire
        // #34 (calc/Coax.h): a shield that lands nowhere, a coax that does not suit its connector.
        ShieldNotConnected, // itemId: the cable
        CoaxMismatch        // itemId: the cable
    };
    Kind kind;
    QString itemId; // wire, segment, connector, free end or cable id
    QString message;
    // PartMismatch on a connector: the pin whose part it is and which part (terminal, seal
    // or plug). Empty for a free end and for other kinds.
    QString pinId;
    std::optional<PinPartKind> partKind;
    // An error (it cannot be built as drawn) rather than a warning. Only SuppliedTooShort.
    bool error = false;
};

// User choices for findProblems() (Edit > Preferences). The slack warning: a supplied wire
// with both ends crimped warns when its supplied length is over what its route needs by more
// than slackPercent of that, and at least slackMinMm.
struct ProblemOptions
{
    bool slackWarning = true;
    double slackPercent = 20.0;
    double slackMinMm = 152.4; // 6 in
};

// The length check of supplied (pre-made) wires on its own: SuppliedTooShort and
// SuppliedSlack problems, appended to `problems`. The layout marks their routes.
void addSuppliedLengthProblems(const Harness &harness, const LayoutGraph &graph, const ProblemOptions &options,
                               std::vector<Problem> &problems);

// Issues the user should fix: unrouted wires, segments without a length, assigned
// sleeving too small for its bundle (needs the effective library), and circuit ids used by
// more than one wire (one problem per id, on its second wire), and connector parts that do
// not suit their wires or housing (partProblems()), twisted cables whose routed conductors
// do not all take the same route (the twist would split), and bought cables without a
// jacket diameter; #16 the length check of supplied (pre-made) wires; heat shrink that does
// not fit its splice, and pre-made parts with pieces missing.
std::vector<Problem> findProblems(const Harness &harness, const Library &library, const ProblemOptions &options = {});

} // namespace tbh::calc
