// SPDX-License-Identifier: GPL-3.0-or-later
#include "calc/PartFit.h"

#include "calc/Bundle.h"
#include "calc/Coax.h"
#include "calc/WireLength.h"
#include "model/Contacts.h"
#include "model/Library.h"
#include "model/PinLabels.h"
#include "model/Queries.h"

#include <QCoreApplication>
#include <QHash>

#include <algorithm>
#include <cmath>
#include <limits>
#include <numbers>
#include <tuple>

namespace tbh::calc {

namespace {

// Translation context for this file (picked up by lupdate).
class Tr
{
    Q_DECLARE_TR_FUNCTIONS(tbh::calc::PartFit)
};

constexpr double kTolerance = 0.02;

Fit rangeFit(double value, std::optional<double> min, std::optional<double> max)
{
    if (!min && !max)
        return Fit::Unknown;
    if (min && value < *min * (1 - kTolerance))
        return Fit::TooSmall;
    if (max && value > *max * (1 + kTolerance))
        return Fit::TooLarge;
    return Fit::Fits;
}

std::optional<double> area(const std::optional<Gauge> &gauge)
{
    return gauge ? std::optional<double>(gaugeAreaMm2(*gauge)) : std::nullopt;
}

// A part's rating in one unit, as cross-sections (mm2), smallest first.
struct Range {
    std::optional<double> min;
    std::optional<double> max;
    bool given() const { return min || max; }
};

Range ordered(std::optional<double> min, std::optional<double> max)
{
    if (min && max && *min > *max)
        std::swap(min, max); // entered largest first, e.g. "14-16 AWG"
    return {min, max};
}

std::optional<Gauge> inSystem(const std::optional<Gauge> &gauge, GaugeSystem system)
{
    return gauge && gauge->system == system ? gauge : std::nullopt;
}

Range awgRange(const PinPart &part)
{
    return ordered(area(inSystem(part.wireMin, GaugeSystem::Awg)), area(inSystem(part.wireMax, GaugeSystem::Awg)));
}

Range mm2Range(const PinPart &part)
{
    if (part.wireMinMm2 || part.wireMaxMm2)
        return ordered(part.wireMinMm2, part.wireMaxMm2);
    return ordered(area(inSystem(part.wireMin, GaugeSystem::Mm2)), area(inSystem(part.wireMax, GaugeSystem::Mm2)));
}

std::optional<double> standardAwgArea(std::optional<double> mm2)
{
    return mm2 ? std::optional<double>(gaugeAreaMm2(Gauge{double(standardAwg(*mm2)), GaugeSystem::Awg}))
               : std::nullopt;
}

} // namespace

int standardAwg(double mm2)
{
    int best = 0;
    double bestDistance = std::numeric_limits<double>::max();
    for (int n = 40; n >= 0; n -= 2) { // the even sizes, 40 to 0 AWG
        const double d = std::abs(std::log(gaugeAreaMm2(Gauge{double(n), GaugeSystem::Awg}) / mm2));
        if (d < bestDistance) {
            bestDistance = d;
            best = n;
        }
    }
    return best;
}

Fit wireSizeFit(const PinPart &part, const Gauge &gauge)
{
    const Range awg = awgRange(part);
    const Range metric = mm2Range(part);
    const double wireArea = gaugeAreaMm2(gauge);
    if (gauge.system == GaugeSystem::Awg) {
        if (awg.given())
            return rangeFit(wireArea, awg.min, awg.max);
        // mm2 rating only: its bounds at their standard AWG.
        return rangeFit(wireArea, standardAwgArea(metric.min), standardAwgArea(metric.max));
    }
    if (metric.given())
        return rangeFit(wireArea, metric.min, metric.max);
    // AWG rating only: the wire at its standard AWG.
    return rangeFit(*standardAwgArea(wireArea), awg.min, awg.max);
}

Fit wireTotalFit(const PinPart &part, double totalMm2, GaugeSystem wiresSystem)
{
    const Range awg = awgRange(part);
    const Range metric = mm2Range(part);
    const Range &own = wiresSystem == GaugeSystem::Awg ? awg : metric;
    const Range &range = own.given() ? own : (wiresSystem == GaugeSystem::Awg ? metric : awg);
    return rangeFit(totalMm2, range.min, range.max);
}

double gaugeAreaMm2(const Gauge &gauge)
{
    if (gauge.system == GaugeSystem::Mm2)
        return gauge.value;
    const double diameter = 0.127 * std::pow(92.0, (36.0 - gauge.value) / 39.0);
    return std::numbers::pi * diameter * diameter / 4.0;
}

Fit insulationFit(const PinPart &part, double outerDiameterMm)
{
    return rangeFit(outerDiameterMm, part.insulationMinMm, part.insulationMaxMm);
}

Fit bootOpeningFit(const BootOpening &opening, double bundleMm)
{
    if (!opening.expandedMm && !opening.recoveredMm)
        return Fit::Unknown;
    // The bundle must lie between the recovered (smallest) and expanded (largest) diameters.
    if (opening.expandedMm && bundleMm > *opening.expandedMm * (1 + kTolerance))
        return Fit::TooSmall;
    if (opening.recoveredMm && bundleMm < *opening.recoveredMm * (1 - kTolerance))
        return Fit::TooLarge;
    return Fit::Fits;
}

namespace {

QString rangeText(const QString &min, const QString &max)
{
    if (!min.isEmpty() && !max.isEmpty())
        return Tr::tr("%1 to %2").arg(min, max);
    return min.isEmpty() ? Tr::tr("up to %1").arg(max) : Tr::tr("%1 or larger").arg(min);
}

QString sizeRangeText(const PinPart &part)
{
    std::optional<Gauge> min = part.wireMin;
    std::optional<Gauge> max = part.wireMax;
    std::optional<double> minMm2 = part.wireMinMm2;
    std::optional<double> maxMm2 = part.wireMaxMm2;
    if (min && max && gaugeAreaMm2(*min) > gaugeAreaMm2(*max))
        std::swap(min, max);
    if (minMm2 && maxMm2 && *minMm2 > *maxMm2)
        std::swap(minMm2, maxMm2);
    const QString main =
        min || max ? rangeText(min ? gaugeText(*min) : QString(), max ? gaugeText(*max) : QString()) : QString();
    if (!minMm2 && !maxMm2)
        return main;
    // Dual-rated: "20 AWG to 16 AWG (0.5 mm² to 1.5 mm²)".
    const QString metric = rangeText(minMm2 ? gaugeText(Gauge{*minMm2, GaugeSystem::Mm2}) : QString(),
                                     maxMm2 ? gaugeText(Gauge{*maxMm2, GaugeSystem::Mm2}) : QString());
    return main.isEmpty() ? metric : QStringLiteral("%1 (%2)").arg(main, metric);
}

// The wire rating of a splice part, for the checks of a terminal's.
PinPart ratingOf(const SplicePart &splice)
{
    PinPart part;
    part.wireMin = splice.wireMin;
    part.wireMax = splice.wireMax;
    part.wireMinMm2 = splice.wireMinMm2;
    part.wireMaxMm2 = splice.wireMaxMm2;
    return part;
}

// The wires in one end of a butt splice, or in the barrel of a parallel one.
struct SpliceBarrel {
    std::vector<const Wire *> wires;
    double totalMm2 = 0;
    Fit fit = Fit::Unknown;
    double missingMm2 = 0; // TooSmall: what it takes to fill it
};

SpliceBarrel barrelOf(const PinPart &rating, std::vector<const Wire *> wires)
{
    SpliceBarrel barrel{std::move(wires)};
    bool allAwg = true;
    for (const Wire *w : barrel.wires) {
        barrel.totalMm2 += gaugeAreaMm2(w->gauge);
        allAwg = allAwg && w->gauge.system == GaugeSystem::Awg;
    }
    if (barrel.wires.empty())
        return barrel;
    barrel.fit = barrel.wires.size() == 1 ? wireSizeFit(rating, barrel.wires.front()->gauge)
                                          : wireTotalFit(rating, barrel.totalMm2, allAwg ? GaugeSystem::Awg : GaugeSystem::Mm2);
    if (barrel.fit == Fit::TooSmall) {
        const Range awg = awgRange(rating), metric = mm2Range(rating);
        const Range &range = (allAwg ? awg : metric).given() ? (allAwg ? awg : metric) : (allAwg ? metric : awg);
        barrel.missingMm2 = std::max(0.0, range.min.value_or(0.0) - barrel.totalMm2);
    }
    return barrel;
}

// How bad a way to split the wires is, best first: wires that do not go in, an end that is
// empty or not filled, and how unequal the ends are.
auto badness(const SpliceBarrel &a, const SpliceBarrel &b)
{
    auto count = [&](Fit fit) { return int(a.fit == fit) + int(b.fit == fit); };
    return std::tuple(count(Fit::TooLarge), int(a.wires.empty()) + int(b.wires.empty()), count(Fit::TooSmall),
                      std::abs(a.totalMm2 - b.totalMm2));
}

QString millimeters(double value)
{
    return Tr::tr("%1 mm").arg(QString::number(value, 'g', 4));
}

QString diameterRangeText(const PinPart &part)
{
    return rangeText(part.insulationMinMm ? millimeters(*part.insulationMinMm) : QString(),
                     part.insulationMaxMm ? millimeters(*part.insulationMaxMm) : QString());
}

QString kindName(PinPartKind kind)
{
    switch (kind) {
    case PinPartKind::Seal:
        return Tr::tr("seal");
    case PinPartKind::Plug:
        return Tr::tr("plug");
    case PinPartKind::Terminal:
        break;
    }
    return Tr::tr("terminal");
}

QString wireName(const Wire &w)
{
    if (!w.circuitId.isEmpty())
        return w.circuitId;
    return w.name.isEmpty() ? Tr::tr("the wire") : w.name;
}

} // namespace

QString spliceRangeText(const SplicePart &part)
{
    const PinPart rating = ratingOf(part);
    return awgRange(rating).given() || mm2Range(rating).given() ? sizeRangeText(rating) : QString();
}

QStringList splicePartMessages(const Harness &harness, const Library &library, const Splice &splice)
{
    const SplicePart *part = library.splicePart(splice.partNumber);
    if (!part || spliceRangeText(*part).isEmpty())
        return {};
    std::vector<const Wire *> left, right, either;
    for (const Wire &w : harness.wires)
        for (const auto &[end, lead] : {std::pair{&w.endA, w.leadA}, std::pair{&w.endB, w.leadB}})
            if (const auto *s = std::get_if<SpliceRef>(end); s && s->spliceId == splice.id)
                (lead == WireLead::Left ? left : lead == WireLead::Right ? right : either).push_back(&w);
    if (left.size() + right.size() + either.size() < 2)
        return {}; // still being drawn

    const PinPart rating = ratingOf(*part);
    std::vector<SpliceBarrel> barrels;
    if (part->style == SpliceStyle::Parallel) {
        std::vector<const Wire *> all = left;
        all.insert(all.end(), right.begin(), right.end());
        all.insert(all.end(), either.begin(), either.end());
        barrels.push_back(barrelOf(rating, std::move(all)));
    } else {
        // Every way to split the wires that can go in either end. Past kTried of them the largest
        // are put in the emptier end first, so the time it takes stays small.
        constexpr size_t kTried = 10;
        std::stable_sort(either.begin(), either.end(),
                         [](const Wire *a, const Wire *b) { return gaugeAreaMm2(a->gauge) > gaugeAreaMm2(b->gauge); });
        while (either.size() > kTried) {
            auto total = [&](const std::vector<const Wire *> &wires) { return barrelOf(rating, wires).totalMm2; };
            (total(left) <= total(right) ? left : right).push_back(either.front());
            either.erase(either.begin());
        }
        for (size_t split = 0; split < size_t(1) << either.size(); ++split) {
            std::vector<const Wire *> a = left, b = right;
            for (size_t i = 0; i < either.size(); ++i)
                ((split >> i) & 1 ? b : a).push_back(either[i]);
            std::vector<SpliceBarrel> tried{barrelOf(rating, std::move(a)), barrelOf(rating, std::move(b))};
            if (barrels.empty() || badness(tried[0], tried[1]) < badness(barrels[0], barrels[1]))
                barrels = std::move(tried);
        }
    }

    const QString where = splice.label.isEmpty() ? Tr::tr("A splice") : splice.label;
    const QString takes = part->style == SpliceStyle::Butt ? Tr::tr("%1 in each end").arg(spliceRangeText(*part))
                                                           : spliceRangeText(*part);
    QStringList messages;
    for (const SpliceBarrel &barrel : barrels) {
        if (barrel.wires.empty()) {
            messages << Tr::tr("%1: all its wires go in one end of butt splice %2. Draw one to its other lead, or use a "
                               "parallel splice.")
                            .arg(where, part->partNumber);
            continue;
        }
        if (barrel.fit != Fit::TooLarge && (barrel.fit != Fit::TooSmall || splice.buildUp))
            continue;
        QStringList names;
        for (const Wire *w : barrel.wires)
            names << wireName(*w);
        const QString wires = names.join(QStringLiteral(" + "));
        const QString size = barrel.wires.size() == 1
                                 ? gaugeText(barrel.wires.front()->gauge)
                                 : gaugeText(Gauge{std::round(barrel.totalMm2 * 100) / 100, GaugeSystem::Mm2});
        QString message = Tr::tr("%1: splice %2 takes %3; %4 is %5.").arg(where, part->partNumber, takes, wires, size);
        if (barrel.fit == Fit::TooSmall)
            message += u' ' + Tr::tr("Build it up with at least %1 of spare wire, or use a smaller splice.")
                                  .arg(gaugeText(Gauge{std::ceil(barrel.missingMm2 * 100) / 100, GaugeSystem::Mm2}));
        messages << message;
    }
    messages.removeDuplicates(); // both ends the same, their wires without names
    return messages;
}

void addPartProblems(const Harness &harness, const Library &library, std::vector<Problem> &problems)
{
    QHash<QString, std::vector<const Wire *>> wiresAt; // "connectorId/pinId" or free end id
    for (const Wire &w : harness.wires) {
        for (const WireEnd *end : {&w.endA, &w.endB}) {
            if (const auto *pin = std::get_if<PinRef>(end))
                wiresAt[pin->connectorId + u'/' + pin->pinId].push_back(&w);
            else if (const auto *free = std::get_if<FreeEndRef>(end))
                wiresAt[free->freeEndId].push_back(&w);
        }
    }
    // Where the finding is: the connector's pin (empty for a free end) and its part.
    QString pinId;
    std::optional<PinPartKind> partKind;
    auto report = [&](const QString &itemId, const QString &message) {
        problems.push_back({Problem::Kind::PartMismatch, itemId, message, pinId, partKind});
    };
    auto checkSize = [&](const QString &itemId, const QString &where, const PinPart &part,
                         const std::vector<const Wire *> &wires) {
        if (wires.empty())
            return;
        Gauge gauge = wires.front()->gauge;
        Fit fit = Fit::Unknown;
        if (wires.size() > 1) {
            double total = 0;
            bool allAwg = true;
            for (const Wire *w : wires) {
                total += gaugeAreaMm2(w->gauge);
                allAwg = allAwg && w->gauge.system == GaugeSystem::Awg;
            }
            gauge = Gauge{std::round(total * 100) / 100, GaugeSystem::Mm2};
            fit = wireTotalFit(part, total, allAwg ? GaugeSystem::Awg : GaugeSystem::Mm2);
        } else {
            fit = wireSizeFit(part, gauge);
        }
        if (fit != Fit::TooSmall && fit != Fit::TooLarge)
            return;
        report(itemId, wires.size() == 1
                           ? Tr::tr("%1: terminal %2 takes %3; its wire %4 is %5.")
                                 .arg(where, part.partNumber, sizeRangeText(part), wireName(*wires.front()),
                                      gaugeText(gauge))
                           : Tr::tr("%1: terminal %2 takes %3; its wires total %4.")
                                 .arg(where, part.partNumber, sizeRangeText(part), gaugeText(gauge)));
    };
    auto checkInsulation = [&](const QString &itemId, const QString &where, const PinPart &part,
                               const std::vector<const Wire *> &wires) {
        if (wires.size() != 1)
            return;
        const WireType *type = library.wireType(wires.front()->wireTypeId);
        const std::optional<double> od = type ? type->outerDiameterMm(wires.front()->gauge) : std::nullopt;
        if (!od)
            return;
        const Fit fit = insulationFit(part, *od);
        if (fit == Fit::TooSmall || fit == Fit::TooLarge)
            report(itemId, Tr::tr("%1: %2 %3 takes insulation %4; wire %5 is %6.")
                               .arg(where, kindName(part.kind), part.partNumber, diameterRangeText(part),
                                    wireName(*wires.front()), millimeters(*od)));
    };

    // The one cable every wire of a contact with several lines is in, if its jacket is known.
    auto checkJacket = [&](const QString &itemId, const QString &where, const PinPart &part, const Connector &c,
                           const PinSpan &contact) {
        const Cable *cable = nullptr;
        for (size_t i = contact.first; i < contact.first + contact.count; ++i) {
            for (const Wire *w : wiresAt.value(c.id + u'/' + c.pins[i].id)) {
                const auto in = std::find_if(harness.cables.begin(), harness.cables.end(), [&](const Cable &o) {
                    return o.contains(w->id) || o.shieldWireId == w->id;
                });
                if (in == harness.cables.end() || (cable && cable != &*in))
                    return;
                cable = &*in;
            }
        }
        const std::optional<double> od = cable ? cableJacketMm(library, *cable) : std::nullopt;
        if (!od)
            return;
        const Fit fit = insulationFit(part, *od);
        if (fit == Fit::TooSmall || fit == Fit::TooLarge)
            report(itemId, Tr::tr("%1: %2 %3 takes insulation %4; the jacket of cable %5 is %6.")
                               .arg(where, kindName(part.kind), part.partNumber, diameterRangeText(part),
                                    cable->label.isEmpty() ? Tr::tr("(unlabeled)") : cable->label, millimeters(*od)));
    };

    for (const Connector &c : harness.connectors) {
        const ConnectorPart *housing = library.connectorPart(c.partNumber);
        const std::vector<PinSpan> spans = cavities(c.pins);
        for (size_t cavity = 0; cavity < spans.size(); ++cavity) {
            const Pin &pin = c.pins[spans[cavity].first]; // holds the cavity's parts
            const bool lines = spans[cavity].count > 1;
            const QString where = lines ? QStringLiteral("%1 : %2").arg(c.label, pin.label)
                                        : describeWireEnd(harness, PinRef{c.id, pin.id});
            const std::vector<const Wire *> wires = wiresAt.value(c.id + u'/' + pin.id);
            const QString cavitySize = housing ? housing->cavitySizeFor(pin.label, int(cavity)) : QString();
            for (const auto &[kind, number] : {std::pair{PinPartKind::Terminal, &pin.terminalPartNumber},
                                               std::pair{PinPartKind::Seal, &pin.sealPartNumber},
                                               std::pair{PinPartKind::Plug, &pin.plugPartNumber}}) {
                const QString partNumber = number->trimmed();
                // A plug part number left on an open cavity (older files) is not fitted.
                if (partNumber.isEmpty() || (kind == PinPartKind::Plug && !pin.isCavityPlug))
                    continue;
                pinId = pin.id;
                partKind = kind;
                if (housing && !housing->parts(kind).contains(partNumber))
                    report(c.id, Tr::tr("%1: %2 %3 is not listed for housing %4.")
                                     .arg(where, kindName(kind), partNumber, housing->partNumber));
                const PinPart *part = library.pinPart(kind, partNumber);
                if (!part)
                    continue;
                if (!contactSizesMatch(part->contactSize, cavitySize))
                    report(c.id, Tr::tr("%1: %2 %3 is size %4; cavity %5 of housing %6 takes size %7.")
                                     .arg(where, kindName(kind), partNumber, part->contactSize, pin.label,
                                          housing->partNumber, cavitySize));
                if (kind == PinPartKind::Terminal && part->lines.size() > 1
                    && part->lines.size() != qsizetype(spans[cavity].count))
                    report(c.id, Tr::tr("%1: terminal %2 has %3 lines (%4); the pin is set up for %5.")
                                     .arg(where, partNumber)
                                     .arg(part->lines.size())
                                     .arg(compressPinLabels(part->lines))
                                     .arg(spans[cavity].count));
                if (lines) {
                    // Each wire in it is crimped on its own, but for the shield; what goes through
                    // the back of it is the cable's jacket.
                    for (size_t i = spans[cavity].first; i < spans[cavity].first + spans[cavity].count; ++i) {
                        const Pin &line = c.pins[i];
                        if (kind == PinPartKind::Terminal && line.contact != PinContact::Shell)
                            checkSize(c.id, describeWireEnd(harness, PinRef{c.id, line.id}), *part,
                                      wiresAt.value(c.id + u'/' + line.id));
                    }
                    if (kind != PinPartKind::Plug)
                        checkJacket(c.id, where, *part, c, spans[cavity]);
                    continue;
                }
                if (kind == PinPartKind::Terminal)
                    checkSize(c.id, where, *part, wires);
                if (kind != PinPartKind::Plug)
                    checkInsulation(c.id, where, *part, wires);
            }
        }
    }
    pinId.clear();
    partKind.reset();
    for (const Connector &c : harness.connectors) {
        const BootPart *boot = library.bootPart(c.bootPartNumber);
        if (!boot || c.factory)
            continue;
        const QString where = c.label.isEmpty() ? Tr::tr("A connector") : c.label;
        if (!boot->connectors.isEmpty() && !c.partNumber.trimmed().isEmpty()
            && !boot->connectors.contains(c.partNumber.trimmed()))
            report(c.id, Tr::tr("%1: boot %2 is not listed for housing %3.").arg(where, boot->partNumber,
                                                                                    c.partNumber.trimmed()));
        const bool connectorBoot = boot->kind == BootKind::Straight || boot->kind == BootKind::Angle45
                                   || boot->kind == BootKind::Angle90;
        if (!connectorBoot || boot->openings.size() < 2)
            continue;
        std::vector<QString> wireIds;
        for (const Wire &w : harness.wires) {
            const auto *a = std::get_if<PinRef>(&w.endA);
            const auto *b = std::get_if<PinRef>(&w.endB);
            if ((a && a->connectorId == c.id) || (b && b->connectorId == c.id))
                wireIds.push_back(w.id);
        }
        if (wireIds.empty())
            continue;
        const double bundleMm = bundleDiameter(harness, library, wireIds).diameterMm;
        const BootOpening &opening = boot->openings.back();
        switch (bootOpeningFit(opening, bundleMm)) {
        case Fit::TooSmall:
            report(c.id, Tr::tr("%1: boot %2 opening %3 opens to %4; its wires are about %5 across.")
                             .arg(where, boot->partNumber, opening.label, millimeters(*opening.expandedMm),
                                  millimeters(bundleMm)));
            break;
        case Fit::TooLarge:
            report(c.id, Tr::tr("%1: boot %2 opening %3 shrinks to %4, so it will not grip its wires "
                                "(about %5 across).")
                             .arg(where, boot->partNumber, opening.label, millimeters(*opening.recoveredMm),
                                  millimeters(bundleMm)));
            break;
        case Fit::Unknown:
        case Fit::Fits:
            break;
        }
    }
    partKind = PinPartKind::Terminal;
    for (const FreeEnd &f : harness.freeEnds) {
        if (const PinPart *part = library.pinPart(PinPartKind::Terminal, f.terminalPartNumber))
            checkSize(f.id, describeFreeEnd(f), *part, wiresAt.value(f.id));
    }
    partKind.reset();
    for (const Splice &s : harness.splices) {
        if (isFactorySplice(harness, s.id))
            continue;
        for (const QString &message : splicePartMessages(harness, library, s))
            report(s.id, message);
    }
}

} // namespace tbh::calc
