// SPDX-License-Identifier: GPL-3.0-or-later
#include "calc/WireLength.h"

#include "calc/Coax.h"

#include "calc/Idents.h"
#include "calc/Protection.h"

#include "calc/Bundle.h"
#include "calc/PartFit.h"
#include "model/Queries.h"

#include <QCoreApplication>
#include <QLocale>
#include <QSet>

#include <algorithm>
#include <cmath>
#include <limits>
#include <queue>

namespace tbh::calc {

namespace {
// Translation context for this file (picked up by lupdate).
class Tr
{
    Q_DECLARE_TR_FUNCTIONS(tbh::calc::WireLength)
};
} // namespace

namespace {

} // namespace

QString endKey(const Wire &wire, bool endB)
{
    const WireEnd &end = endB ? wire.endB : wire.endA;
    if (const auto *pin = std::get_if<PinRef>(&end))
        return pin->connectorId;
    if (const auto *splice = std::get_if<SpliceRef>(&end))
        return splice->spliceId;
    return std::get<FreeEndRef>(end).freeEndId;
}

EndType endType(const Harness &harness, const WireEnd &end)
{
    if (std::holds_alternative<PinRef>(end))
        return EndType::Pin;
    if (std::holds_alternative<SpliceRef>(end))
        return EndType::Splice;
    const FreeEnd *free = findFreeEnd(harness, std::get<FreeEndRef>(end).freeEndId);
    if (!free)
        return EndType::FlyingLead;
    switch (free->kind) {
    case FreeEndKind::FlyingLead:
        return EndType::FlyingLead;
    case FreeEndKind::Eyelet:
        return EndType::Eyelet;
    case FreeEndKind::RingTerminal:
        return EndType::RingTerminal;
    case FreeEndKind::Bare:
    case FreeEndKind::Cut: // a cut wire end is stripped like a bare end
        return EndType::Bare;
    }
    Q_UNREACHABLE_RETURN(EndType::Bare);
}

LayoutGraph::LayoutGraph(const Harness &harness)
{
    for (const LayoutNode &n : harness.layoutNodes) {
        m_adjacency[n.id];
        if (!n.refId.isEmpty())
            m_nodeByRef.insert(n.refId, n.id);
        for (const QString &id : n.sharedRefIds)
            m_nodeByRef.insert(id, n.id);
    }
    for (const LayoutSegment &s : harness.layoutSegments) {
        m_adjacency[s.nodeA].push_back({s.id, s.nodeB});
        m_adjacency[s.nodeB].push_back({s.id, s.nodeA});
        m_segmentNodes.insert(s.id, {s.nodeA, s.nodeB});
        m_lengths.insert(s.id, s.lengthMm);
    }
}

QString LayoutGraph::nodeForEnd(const Wire &wire, bool endB) const
{
    return m_nodeByRef.value(endKey(wire, endB));
}

Route LayoutGraph::route(const Wire &wire) const
{
    const QString from = nodeForEnd(wire, false);
    const QString to = nodeForEnd(wire, true);
    if (from.isEmpty())
        return {RouteStatus::EndANotInLayout, {}};
    if (to.isEmpty())
        return {RouteStatus::EndBNotInLayout, {}};
    if (!wire.routeSegmentIds.empty()) {
        if (!isPath(wire.routeSegmentIds, from, to))
            return {RouteStatus::InvalidOverride, {}};
        return {RouteStatus::Ok, wire.routeSegmentIds};
    }
    return shortestPath(from, to);
}

bool LayoutGraph::isPath(const std::vector<QString> &segmentIds, const QString &from, const QString &to) const
{
    QString current = from;
    for (const QString &id : segmentIds) {
        const auto it = m_segmentNodes.constFind(id);
        if (it == m_segmentNodes.cend())
            return false;
        if (it->first == current)
            current = it->second;
        else if (it->second == current)
            current = it->first;
        else
            return false;
    }
    return current == to;
}

QHash<QString, double> LayoutGraph::search(const QString &from, const QString &to,
                                          QHash<QString, std::pair<QString, QString>> *previous) const
{
    QHash<QString, double> distance;
    using Item = std::pair<double, QString>;
    std::priority_queue<Item, std::vector<Item>, std::greater<>> queue;
    distance.insert(from, 0);
    queue.push({0, from});
    while (!queue.empty()) {
        const auto [d, node] = queue.top();
        queue.pop();
        if (d > distance.value(node, std::numeric_limits<double>::infinity()))
            continue;
        if (!to.isEmpty() && node == to)
            break;
        for (const Edge &edge : m_adjacency.value(node)) {
            const double next = d + std::max(0.0, m_lengths.value(edge.segmentId));
            if (next < distance.value(edge.otherNode, std::numeric_limits<double>::infinity())) {
                distance.insert(edge.otherNode, next);
                if (previous)
                    previous->insert(edge.otherNode, {node, edge.segmentId});
                queue.push({next, edge.otherNode});
            }
        }
    }
    return distance;
}

QHash<QString, double> LayoutGraph::distancesFrom(const QString &from) const
{
    return search(from, {}, nullptr);
}

Route LayoutGraph::shortestPath(const QString &from, const QString &to) const
{
    if (from == to)
        return {RouteStatus::Ok, {}};
    QHash<QString, std::pair<QString, QString>> previous; // node -> (prev node, segment)
    search(from, to, &previous);
    if (!previous.contains(to))
        return {RouteStatus::NoPath, {}};
    std::vector<QString> segments;
    for (QString node = to; node != from;) {
        const auto &[prev, segment] = previous[node];
        segments.insert(segments.begin(), segment);
        node = prev;
    }
    return {RouteStatus::Ok, segments};
}

std::optional<RoutePoint> pointAlongRoute(const LayoutGraph &graph, const Wire &wire, bool fromEndB,
                                          double distanceMm)
{
    Route route = graph.route(wire);
    if (route.status != RouteStatus::Ok || distanceMm <= 0)
        return std::nullopt;
    if (fromEndB)
        std::reverse(route.segmentIds.begin(), route.segmentIds.end());
    constexpr double kSame = 1e-6; // mm
    QString at = graph.nodeForEnd(wire, fromEndB);
    double rest = distanceMm;
    for (size_t i = 0; i < route.segmentIds.size(); ++i) {
        const QString &id = route.segmentIds[i];
        const double length = graph.segmentLengthMm(id);
        if (length <= 0)
            return std::nullopt;
        const auto [nodeA, nodeB] = graph.segmentNodes(id);
        const QString next = nodeA == at ? nodeB : nodeA;
        if (rest < length - kSame)
            return RoutePoint{id, nodeA == at, rest, {}};
        if (rest <= length + kSame) // on the point at the end of this segment
            return i + 1 < route.segmentIds.size() ? std::optional(RoutePoint{{}, true, 0, next}) : std::nullopt;
        rest -= length;
        at = next;
    }
    return std::nullopt;
}

FactoryParts factoryOnlyParts(const Harness &harness, const QHash<QString, std::vector<QString>> &wiresBySegment)
{
    QSet<QString> factoryWires;
    for (const Wire &w : harness.wires) {
        if (w.factory)
            factoryWires.insert(w.id);
    }
    QSet<QString> factoryConnectorNodes;
    for (const LayoutNode &n : harness.layoutNodes) {
        if (n.type != LayoutNodeType::Connector)
            continue;
        const auto c = std::find_if(harness.connectors.begin(), harness.connectors.end(),
                                    [&](const Connector &c) { return c.id == n.refId; });
        if (c != harness.connectors.end() && c->factory)
            factoryConnectorNodes.insert(n.id);
    }
    FactoryParts parts;
    for (const LayoutSegment &s : harness.layoutSegments) {
        const std::vector<QString> wires = wiresBySegment.value(s.id);
        // No wires routed yet: factory when it runs between two factory connectors.
        const bool factory = wires.empty()
                                 ? factoryConnectorNodes.contains(s.nodeA) && factoryConnectorNodes.contains(s.nodeB)
                                 : std::all_of(wires.begin(), wires.end(),
                                               [&](const QString &id) { return factoryWires.contains(id); });
        if (factory)
            parts.segmentIds.insert(s.id);
    }
    QHash<QString, bool> allFactory; // node -> all its segments are factory-only so far
    for (const LayoutSegment &s : harness.layoutSegments) {
        const bool factory = parts.segmentIds.contains(s.id);
        for (const QString &node : {s.nodeA, s.nodeB})
            allFactory[node] = allFactory.value(node, true) && factory;
    }
    for (const LayoutNode &n : harness.layoutNodes) {
        if (allFactory.contains(n.id)) {
            if (allFactory.value(n.id))
                parts.nodeIds.insert(n.id);
        } else if (factoryConnectorNodes.contains(n.id)) {
            parts.nodeIds.insert(n.id);
        }
    }
    return parts;
}

std::optional<FactoryDistance> nearestFactoryConnector(const Harness &harness, const LayoutGraph &graph,
                                                       const QString &nodeId)
{
    const QHash<QString, double> distances = graph.distancesFrom(nodeId);
    std::optional<FactoryDistance> nearest;
    for (const LayoutNode &n : harness.layoutNodes) {
        if (n.type != LayoutNodeType::Connector || n.id == nodeId || !distances.contains(n.id))
            continue;
        const auto c = std::find_if(harness.connectors.begin(), harness.connectors.end(),
                                    [&](const Connector &c) { return c.id == n.refId; });
        if (c == harness.connectors.end() || !c->factory)
            continue;
        const double d = distances.value(n.id);
        if (!nearest || d < nearest->distanceMm)
            nearest = FactoryDistance{c->id, d};
    }
    return nearest;
}

double roundUpToIncrement(double value, double increment)
{
    if (increment <= 0)
        return value;
    return std::ceil(value / increment - 1e-9) * increment;
}

double standardRoundingMm(Units units)
{
    return units == Units::Inches ? 25.4 / 16 : 1.0;
}

double convertedRoundingMm(double roundingMm, Units from, Units to)
{
    // Millimeters and centimeters are the same steps.
    if (roundingMm <= 0 || (from == Units::Inches) == (to == Units::Inches))
        return roundingMm;
    const double step = standardRoundingMm(to);
    if (std::abs(roundingMm - standardRoundingMm(from)) < 1e-9)
        return step;
    return std::max(1.0, std::round(roundingMm / step)) * step;
}

void convertUnits(Harness &harness, Units units)
{
    harness.settings.lengthRoundingIncrementMm =
        convertedRoundingMm(harness.settings.lengthRoundingIncrementMm, harness.info.units, units);
    harness.info.units = units;
}

WireLength wireLength(const Harness &harness, const LayoutGraph &graph, const Wire &wire)
{
    WireLength result;
    const Route route = graph.route(wire);
    result.status = route.status;
    result.segmentIds = route.segmentIds;
    // Adding up only the entered lengths would give a wire that is cut too short.
    if (route.status == RouteStatus::Ok
        && std::any_of(route.segmentIds.begin(), route.segmentIds.end(),
                       [&](const QString &id) { return graph.segmentLengthMm(id) <= 0; }))
        result.status = RouteStatus::SegmentWithoutLength;
    if (result.status == RouteStatus::Ok) {
        const Settings &s = harness.settings;
        auto allowance = [&](const WireEnd &end) {
            const auto it = s.stripAllowanceMm.find(endType(harness, end));
            return it == s.stripAllowanceMm.end() ? 0.0 : it->second;
        };
        for (const QString &id : route.segmentIds)
            result.baseMm += graph.segmentLengthMm(id);
        result.endAllowanceAMm = allowance(wire.endA);
        result.endAllowanceBMm = allowance(wire.endB);
        if (isTwistedByBuilder(harness, wire.id))
            result.twistTakeUpMm = result.baseMm * s.twistTakeUpPercent / 100.0;
        const double beforeLoop =
            result.baseMm + result.endAllowanceAMm + result.endAllowanceBMm + result.twistTakeUpMm;
        result.serviceLoopMm = beforeLoop * s.serviceLoopPercent / 100.0;
        result.totalMm = beforeLoop + result.serviceLoopMm;
        result.cutMm = roundUpToIncrement(result.totalMm, s.lengthRoundingIncrementMm);
    }
    if (wire.lengthOverrideMm) {
        result.overridden = true;
        result.cutMm = *wire.lengthOverrideMm;
    }
    return result;
}

bool isTwistedByBuilder(const Harness &harness, const QString &wireId)
{
    return std::any_of(harness.cables.begin(), harness.cables.end(), [&](const Cable &c) {
        return c.twisted && c.source == CableSource::Built
               && std::find(c.wireIds.begin(), c.wireIds.end(), wireId) != c.wireIds.end();
    });
}

namespace {

// Routes of a cable's conductors, or empty if one is missing or not routed.
std::vector<Route> conductorRoutes(const LayoutGraph &graph, const Harness &harness, const Cable &cable)
{
    std::vector<Route> routes;
    for (const QString &id : cable.wireIds) {
        const auto it = std::find_if(harness.wires.begin(), harness.wires.end(), [&](const Wire &w) { return w.id == id; });
        if (it == harness.wires.end())
            return {};
        Route route = graph.route(*it);
        if (route.status != RouteStatus::Ok)
            return {};
        routes.push_back(std::move(route));
    }
    return routes;
}

} // namespace

std::optional<double> cableRunLengthMm(const LayoutGraph &graph, const Harness &harness, const Cable &cable)
{
    const std::vector<Route> routes = conductorRoutes(graph, harness, cable);
    if (routes.empty())
        return std::nullopt;
    double length = 0;
    for (const QString &segment : routes.front().segmentIds) {
        const bool shared = std::all_of(routes.begin() + 1, routes.end(), [&](const Route &r) {
            return std::find(r.segmentIds.begin(), r.segmentIds.end(), segment) != r.segmentIds.end();
        });
        if (!shared)
            continue;
        if (graph.segmentLengthMm(segment) <= 0)
            return std::nullopt; // no length entered: the run would come out short
        length += graph.segmentLengthMm(segment);
    }
    return length;
}

std::optional<double> cableTypedLengthMm(const Harness &harness, const Cable &cable)
{
    std::optional<double> longest;
    for (const QString &id : cable.wireIds) {
        const auto it = std::find_if(harness.wires.begin(), harness.wires.end(), [&](const Wire &w) { return w.id == id; });
        if (it == harness.wires.end() || !it->lengthOverrideMm || it->premade.isSet())
            return std::nullopt;
        longest = std::max(longest.value_or(0.0), *it->lengthOverrideMm);
    }
    return longest;
}

CableCut boughtCableCut(const Harness &harness, const LayoutGraph &graph, const Cable &cable)
{
    CableCut cut;
    if (cable.source != CableSource::Bought || cable.coax)
        return cut;
    std::vector<QString> ids = cable.wireIds;
    if (cable.shielded())
        ids.push_back(cable.shieldWireId);
    double longest = 0, longestShield = 0;
    bool known = true, conductors = false;
    cut.typed = true;
    for (const QString &id : ids) {
        const auto it = std::find_if(harness.wires.begin(), harness.wires.end(), [&](const Wire &w) { return w.id == id; });
        if (it == harness.wires.end() || it->factory || it->premade.isSet())
            continue;
        const bool shield = id == cable.shieldWireId;
        const WireLength length = wireLength(harness, graph, *it);
        cut.wires.push_back({&*it, length.isKnown() ? std::optional(length.cutMm) : std::nullopt});
        if (shield) {
            longestShield = length.isKnown() ? length.cutMm : 0;
            continue;
        }
        conductors = true;
        cut.typed = cut.typed && length.overridden;
        cut.segmentWithoutLength = cut.segmentWithoutLength || length.status == RouteStatus::SegmentWithoutLength;
        known = known && length.isKnown();
        if (length.isKnown())
            longest = std::max(longest, length.cutMm);
    }
    cut.typed = cut.typed && conductors;
    if (known && conductors)
        cut.cutMm = cut.typed ? longest : std::max(longest, longestShield);
    return cut;
}

QHash<QString, std::vector<QString>> wiresBySegment(const Harness &harness, const LayoutGraph &graph)
{
    QHash<QString, std::vector<QString>> result;
    for (const Wire &w : harness.wires) {
        const Route route = graph.route(w);
        if (route.status != RouteStatus::Ok)
            continue;
        for (const QString &segment : route.segmentIds)
            result[segment].push_back(w.id);
    }
    return result;
}

std::optional<double> spliceRunLengthMm(const Harness &harness, const QString &spliceNodeId)
{
    QHash<QString, std::vector<const LayoutSegment *>> segmentsAt;
    for (const LayoutSegment &s : harness.layoutSegments) {
        segmentsAt[s.nodeA].push_back(&s);
        segmentsAt[s.nodeB].push_back(&s);
    }
    QHash<QString, const LayoutNode *> nodes;
    for (const LayoutNode &n : harness.layoutNodes)
        nodes.insert(n.id, &n);
    const auto isPassThroughSplice = [&](const QString &id) {
        const LayoutNode *n = nodes.value(id);
        return n && n->type == LayoutNodeType::Splice && segmentsAt.value(id).size() == 2;
    };
    if (!isPassThroughSplice(spliceNodeId))
        return std::nullopt;

    double total = 0;
    QSet<const LayoutSegment *> visited; // a loop of splices would otherwise never end
    for (const LayoutSegment *start : segmentsAt.value(spliceNodeId)) {
        const LayoutSegment *s = start;
        QString from = spliceNodeId;
        while (s && !visited.contains(s)) {
            visited.insert(s);
            if (s->lengthMm <= 0)
                return std::nullopt;
            total += s->lengthMm;
            const QString next = s->nodeA == from ? s->nodeB : s->nodeA;
            if (!isPassThroughSplice(next))
                break;
            const auto &pair = segmentsAt.value(next);
            s = pair[0] == s ? pair[1] : pair[0];
            from = next;
        }
    }
    return total;
}

std::optional<SplicePosition> splicePositionInRun(const Harness &harness, const QString &spliceNodeId)
{
    QHash<QString, std::vector<const LayoutSegment *>> segmentsAt;
    for (const LayoutSegment &s : harness.layoutSegments) {
        segmentsAt[s.nodeA].push_back(&s);
        segmentsAt[s.nodeB].push_back(&s);
    }
    QHash<QString, const LayoutNode *> nodes;
    for (const LayoutNode &n : harness.layoutNodes)
        nodes.insert(n.id, &n);
    const auto isPassThroughSplice = [&](const QString &id) {
        const LayoutNode *n = nodes.value(id);
        return n && n->type == LayoutNodeType::Splice && segmentsAt.value(id).size() == 2;
    };
    if (!isPassThroughSplice(spliceNodeId))
        return std::nullopt;

    // Walk out both ways to the ends of the run.
    std::vector<SplicePosition> ends;
    QSet<const LayoutSegment *> visited;
    for (const LayoutSegment *start : segmentsAt.value(spliceNodeId)) {
        const LayoutSegment *s = start;
        QString from = spliceNodeId;
        double distance = 0;
        while (true) {
            if (visited.contains(s))
                return std::nullopt; // a loop of splices: no ends
            visited.insert(s);
            if (s->lengthMm <= 0)
                return std::nullopt;
            distance += s->lengthMm;
            const QString next = s->nodeA == from ? s->nodeB : s->nodeA;
            if (!isPassThroughSplice(next)) {
                ends.push_back({next, distance});
                break;
            }
            const auto &pair = segmentsAt.value(next);
            s = pair[0] == s ? pair[1] : pair[0];
            from = next;
        }
    }
    if (ends.size() != 2)
        return std::nullopt;
    const auto isConnector = [&](const SplicePosition &end) {
        const LayoutNode *n = nodes.value(end.fromNodeId);
        return n && n->type == LayoutNodeType::Connector;
    };
    // A connector end wins; otherwise (both or neither) the nearer end, the first on a tie.
    if (isConnector(ends[0]) != isConnector(ends[1]))
        return isConnector(ends[0]) ? ends[0] : ends[1];
    return ends[1].distanceMm < ends[0].distanceMm ? ends[1] : ends[0];
}

QString routeStatusReason(const Harness &harness, const Wire &wire, RouteStatus status)
{
    switch (status) {
    case RouteStatus::Ok:
        return {};
    case RouteStatus::EndANotInLayout:
        return Tr::tr("%1 is not placed in the layout").arg(describeWireEnd(harness, wire.endA));
    case RouteStatus::EndBNotInLayout:
        return Tr::tr("%1 is not placed in the layout").arg(describeWireEnd(harness, wire.endB));
    case RouteStatus::NoPath:
        return Tr::tr("no layout path connects its ends");
    case RouteStatus::InvalidOverride:
        return Tr::tr("its manual route is not a connected path between its ends");
    case RouteStatus::SegmentWithoutLength:
        return Tr::tr("a layout segment on its route has no length");
    }
    return {};
}

namespace {

// "12 in", "12.25 in", "304.8 mm": whole numbers without decimals.
QString lengthText(const Harness &harness, double mm)
{
    const int decimals = harness.info.units == Units::Inches ? 2 : 1;
    QString text = QLocale().toString(mmToUnits(mm, harness.info.units), 'f', decimals);
    const QString zero = QLocale().decimalPoint() + QString(decimals, QLatin1Char('0'));
    if (text.endsWith(zero))
        text.chop(zero.size());
    return text + QLatin1Char(' ') + unitsSymbol(harness.info.units);
}

// #16: one warning per placed copy that has fewer connectors and wires than it came with, on
// a piece that is left (a connector if there is one).
void addIncompletePremade(const Harness &harness, std::vector<Problem> &problems)
{
    struct Copy
    {
        QString partNumber, instance, itemId;
        int expected = 0;
        int left = 0;
    };
    std::vector<Copy> copies;
    auto count = [&](const PremadeTag &tag, const QString &itemId) {
        if (tag.pieces <= 0)
            return;
        auto it = std::find_if(copies.begin(), copies.end(), [&](const Copy &c) {
            return c.partNumber == tag.partNumber && c.instance == tag.instance;
        });
        if (it == copies.end())
            it = copies.insert(copies.end(), Copy{tag.partNumber, tag.instance, itemId, tag.pieces, 0});
        ++it->left;
    };
    for (const Connector &c : harness.connectors)
        count(c.premade, c.id);
    for (const Wire &w : harness.wires)
        count(w.premade, w.id);
    for (const Copy &c : copies)
        if (c.left < c.expected)
            problems.push_back({Problem::Kind::IncompletePremade, c.itemId,
                                Tr::tr("Pre-made part %1 is incomplete: %2 of its %3 connectors and wires are left. "
                                       "It still counts as a whole one in the bill of materials.")
                                    .arg(c.partNumber)
                                    .arg(c.left)
                                    .arg(c.expected),
                                {}, {}});
}

} // namespace

void addSuppliedLengthProblems(const Harness &harness, const LayoutGraph &graph, const ProblemOptions &options,
                               std::vector<Problem> &problems)
{
    auto length = [&](double mm) { return lengthText(harness, mm); };
    auto add = [&](Problem::Kind kind, const QString &itemId, const QString &message) {
        problems.push_back({kind, itemId, message, {}, {}});
    };
    // #16 length check: supplied (pre-made) wires against what their route needs (routed
    // base + the allowance of each bare end; no service loop or rounding, which are build
    // allowances). A crimped end is already stripped: its length is the one supplied (#34).
    constexpr double kTolerance = 0.05; // mm: lengths equal at the printed precision
    for (const Wire &w : harness.wires) {
        if (!w.premade.isSet() || w.factory || !w.lengthOverrideMm)
            continue;
        Wire asRouted = w;
        asRouted.lengthOverrideMm.reset();
        const WireLength routed = wireLength(harness, graph, asRouted);
        if (routed.status != RouteStatus::Ok)
            continue; // reported as not routed, or its segment as without length
        const double needed =
            routed.baseMm + (w.crimpA ? 0.0 : routed.endAllowanceAMm) + (w.crimpB ? 0.0 : routed.endAllowanceBMm);
        const double supplied = *w.lengthOverrideMm;
        const QString name = describeWire(harness, w);
        auto error = [&](const QString &message) {
            add(Problem::Kind::SuppliedTooShort, w.id, message);
            problems.back().error = true;
        };
        const bool fixed = w.crimpA && w.crimpB;
        if (supplied + kTolerance < needed) {
            error(Tr::tr("Wire %1 from %2 is too short: supplied %3, its route needs %4.")
                      .arg(name, w.premade.partNumber, length(supplied), length(needed)));
        } else if (!fixed && w.trimToMm && *w.trimToMm > supplied + kTolerance) {
            error(Tr::tr("Wire %1 from %2: Trim to %3 is longer than the supplied %4.")
                      .arg(name, w.premade.partNumber, length(*w.trimToMm), length(supplied)));
        } else if (!fixed && w.trimToMm && *w.trimToMm + kTolerance < needed) {
            error(Tr::tr("Wire %1 from %2: Trim to %3 is shorter than its route needs (%4).")
                      .arg(name, w.premade.partNumber, length(*w.trimToMm), length(needed)));
        } else if (fixed && options.slackWarning
                   && supplied > needed + std::max(needed * options.slackPercent / 100.0, options.slackMinMm)
                                     + kTolerance) {
            add(Problem::Kind::SuppliedSlack, w.id,
                Tr::tr("Wire %1 from %2 is %3 longer than its route needs (supplied %4, needs %5): extra "
                       "wire to coil up.")
                    .arg(name, w.premade.partNumber, length(supplied - needed), length(supplied), length(needed)));
        }
    }
}

std::vector<Problem> findProblems(const Harness &harness, const Library &library, const ProblemOptions &options)
{
    std::vector<Problem> problems;
    auto add = [&](Problem::Kind kind, const QString &itemId, const QString &message) {
        problems.push_back({kind, itemId, message, {}, {}});
    };
    const LayoutGraph graph(harness);
    // The braid of a coax or shielded wire runs with its conductor; an end trimmed back (a bare
    // end) needs no place in the layout.
    QSet<QString> trimmedShields;
    for (const Cable &c : harness.cables) {
        if (!c.singleConductor() || !c.shielded())
            continue;
        const auto shield = std::find_if(harness.wires.begin(), harness.wires.end(),
                                         [&](const Wire &w) { return w.id == c.shieldWireId; });
        if (shield == harness.wires.end())
            continue;
        for (const WireEnd *end : {&shield->endA, &shield->endB})
            if (const auto *free = std::get_if<FreeEndRef>(end))
                for (const FreeEnd &f : harness.freeEnds)
                    if (f.id == free->freeEndId && f.kind == FreeEndKind::Bare)
                        trimmedShields.insert(shield->id);
    }
    for (const Wire &w : harness.wires) {
        const Route route = graph.route(w);
        if (route.status == RouteStatus::Ok || trimmedShields.contains(w.id))
            continue;
        const QString reason = routeStatusReason(harness, w, route.status);
        add(Problem::Kind::UnroutedWire, w.id,
                            Tr::tr("Wire %1 is not routed: %2.").arg(describeWire(harness, w), reason));
    }
    addSuppliedLengthProblems(harness, graph, options, problems);
    addIncompletePremade(harness, problems);
    QSet<QString> inLayout;
    for (const LayoutNode &n : harness.layoutNodes) {
        if (n.type == LayoutNodeType::Connector)
            inLayout.insert(n.refId);
    }
    for (const Connector &c : harness.connectors) {
        if (inLayout.contains(c.id))
            continue;
        const bool wired = std::any_of(harness.wires.begin(), harness.wires.end(), [&](const Wire &w) {
            for (const WireEnd *end : {&w.endA, &w.endB}) {
                if (const auto *pin = std::get_if<PinRef>(end); pin && pin->connectorId == c.id)
                    return true;
            }
            return false;
        });
        const QString name = c.label.isEmpty() ? Tr::tr("(unlabeled)") : c.label;
        add(Problem::Kind::ConnectorNotInLayout, c.id,
            wired ? Tr::tr("Connector %1 is not placed in the layout, so its wires have no length.").arg(name)
                  : Tr::tr("Connector %1 is not placed in the layout.").arg(name));
    }
    addPartProblems(harness, library, problems);
    QHash<QString, int> circuitUses;
    for (const Wire &w : harness.wires) {
        const QString id = w.circuitId.trimmed();
        if (!id.isEmpty() && ++circuitUses[id.toCaseFolded()] == 2) {
            // Reported once per id, on the second wire that uses it.
            add(Problem::Kind::DuplicateCircuitId, w.id,
                                Tr::tr("Circuit ID %1 is used by more than one wire.").arg(id));
        }
    }
    for (const Wire &w : harness.wires) {
        const qsizetype markers = std::max(wireIdents(w, false).size(), wireIdents(w, true).size());
        if (!w.factory && markers > harness.settings.maxIdents)
            add(Problem::Kind::TooManyIdents, w.id,
                Tr::tr("%1 has %2 ident markers on one end; the harness allows %3 (Harness > Ident markers).")
                    .arg(!w.circuitId.trimmed().isEmpty() ? w.circuitId.trimmed()
                         : w.name.isEmpty()               ? Tr::tr("(unlabeled)")
                                                          : w.name)
                    .arg(markers)
                    .arg(harness.settings.maxIdents));
    }
    auto addDuplicateLabels = [&](const auto &items, const char *message) {
        QSet<QString> used;
        QSet<QString> reported;
        for (const auto &item : items) {
            const QString label = item.label.trimmed();
            const QString key = label.toCaseFolded();
            if (label.isEmpty())
                continue;
            if (used.contains(key) && !reported.contains(key)) {
                add(Problem::Kind::DuplicateLabel, item.id, Tr::tr(message).arg(label));
                reported.insert(key);
            }
            used.insert(key);
        }
    };
    addDuplicateLabels(harness.connectors, QT_TRANSLATE_NOOP("tbh::calc", "More than one connector is labeled %1."));
    addDuplicateLabels(harness.splices, QT_TRANSLATE_NOOP("tbh::calc", "More than one splice is labeled %1."));
    for (const LayoutSegment &s : harness.layoutSegments) {
        if (s.lengthMm <= 0) {
            const QString name = s.label.isEmpty() ? Tr::tr("(unlabeled)") : s.label;
            add(Problem::Kind::SegmentWithoutLength, s.id,
                                Tr::tr("Layout segment %1 has no length.").arg(name));
        }
    }
    for (const Cable &c : harness.cables) {
        const QString name = c.label.isEmpty() ? Tr::tr("(unlabeled)") : c.label;
        const std::vector<Route> routes = conductorRoutes(graph, harness, c);
        auto sameSegments = [](std::vector<QString> a, std::vector<QString> b) {
            std::sort(a.begin(), a.end());
            std::sort(b.begin(), b.end());
            return a == b;
        };
        if (c.twisted && !routes.empty()
            && !std::all_of(routes.begin() + 1, routes.end(),
                            [&](const Route &r) { return sameSegments(r.segmentIds, routes.front().segmentIds); })) {
            add(Problem::Kind::CableSplit, c.id,
                                Tr::tr("The wires of twisted cable %1 take different routes in the layout, "
                                       "so the twist would split.")
                                    .arg(name));
        }
        if (c.source == CableSource::Bought && !cableJacketMm(library, c)) {
            add(Problem::Kind::CableWithoutDiameter, c.id,
                                Tr::tr("Bought cable %1 has no jacket diameter; bundle sizes count its "
                                       "wires one by one.")
                                    .arg(name));
        }
    }
    addCoaxProblems(harness, library, problems);
    const auto usage = wiresBySegment(harness, graph);
    const double margin = harness.settings.sleevingDiameterMarginPercent;
    for (const LayoutSegment &s : harness.layoutSegments) {
        const QString name = s.label.isEmpty() ? Tr::tr("(unlabeled)") : s.label;
        const Sleeving *sleeving = library.sleeving(s.sleevingId);
        if (!sleeving && s.protectionLayers.empty())
            continue;
        const BundleDiameter bundle = bundleDiameter(harness, library, usage.value(s.id));
        if (sleeving && checkSleeving(*sleeving, bundle.diameterMm, margin) == SleevingFit::TooSmall) {
            add(Problem::Kind::SleevingTooSmall, s.id,
                                Tr::tr("Sleeving %1 %2 on segment %3 is too small for its bundle.")
                                    .arg(sleeving->family, sleeving->sizeLabel, name));
        }
        for (size_t i = 0; i < s.protectionLayers.size(); ++i) {
            const ProtectionLayer &layer = s.protectionLayers[i];
            const Sleeving *over = library.sleeving(layer.sleevingId);
            const QString what = over ? Tr::tr("Layer %1 (%2 %3)").arg(i + 1).arg(over->family, over->sizeLabel)
                                      : Tr::tr("Layer %1").arg(i + 1);
            if (s.lengthMm > 0 && !spanFits(protectionSpan(layer, s.lengthMm), s.lengthMm))
                add(Problem::Kind::ProtectionOutsideSegment, s.id,
                    Tr::tr("%1 on segment %2 does not fit within the segment's length.").arg(what, name));
            if (over && checkProtectionLayer(layer, *over, bundle.diameterMm, margin) == SleevingFit::TooSmall)
                add(Problem::Kind::SleevingTooSmall, s.id,
                    layer.underMm ? Tr::tr("%1 on segment %2 is too small for the measured diameter under it.")
                                        .arg(what, name)
                                  : Tr::tr("%1 on segment %2 is too small for its bundle.").arg(what, name));
        }
    }
    for (const Splice &s : harness.splices) {
        if (s.covering.kind != SpliceCoveringKind::HeatShrink || isFactorySplice(harness, s.id))
            continue;
        const SpliceCoveringPick pick = spliceCoveringPart(harness, library, s);
        const QString name = s.label.isEmpty() ? Tr::tr("(unlabeled)") : s.label;
        const QString part = pick.sleeving ? (pick.sleeving->family + u' ' + pick.sleeving->sizeLabel).trimmed() : QString();
        // Nothing wired there yet: there is no size to compare with, unless one is typed.
        const SpliceBody body = spliceBody(library, s);
        const bool sized = pick.wireCount > 0 || body.diameterMm;
        if (sized && pick.automatic && !pick.sleeving)
            add(Problem::Kind::SpliceCoveringFit, s.id,
                Tr::tr("Splice %1: no heat shrink in the parts library fits it.").arg(name));
        else if (sized && pick.sleeving && pick.fit == SleevingFit::TooSmall)
            add(Problem::Kind::SpliceCoveringFit, s.id,
                Tr::tr("Heat shrink %1 is too small to go over splice %2.").arg(part, name));
        else if (sized && pick.sleeving && pick.fit == SleevingFit::ShrinkTooLoose)
            add(Problem::Kind::SpliceCoveringFit, s.id,
                Tr::tr("Heat shrink %1 is too loose on splice %2 when shrunk.").arg(part, name));
        if (pick.tooShort)
            add(Problem::Kind::SpliceCoveringFit, s.id,
                Tr::tr("The heat shrink on splice %1 (%2) is shorter than the splice (%3).")
                    .arg(name, lengthText(harness, s.covering.lengthMm), lengthText(harness, *body.lengthMm)));
    }
    return problems;
}

} // namespace tbh::calc
