// SPDX-License-Identifier: GPL-3.0-or-later
#include "calc/PartFit.h"
#include "calc/WireLength.h"
#include "io/HarnessJson.h"
#include "model/Library.h"
#include "model/Queries.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTest>

using namespace tbh;
using namespace tbh::calc;
using namespace Qt::StringLiterals;

namespace {

Gauge awg(double n)
{
    return {n, GaugeSystem::Awg};
}

Gauge mm2(double v)
{
    return {v, GaugeSystem::Mm2};
}

// A size 16 terminal for 16-14 AWG on 1.35-3.0 mm insulation (made-up test values).
PinPart terminal16()
{
    PinPart p;
    p.kind = PinPartKind::Terminal;
    p.partNumber = u"T16"_s;
    p.wireMin = awg(16);
    p.wireMax = awg(14);
    p.insulationMinMm = 1.35;
    p.insulationMaxMm = 3.0;
    return p;
}

Library sampleLibrary()
{
    Library lib;
    ConnectorPart housing;
    housing.partNumber = u"DT04-2P"_s;
    housing.manufacturer = u"Deutsch"_s;
    housing.family = u"DT"_s;
    housing.gender = Gender::Male;
    housing.cavityLabels = {u"1"_s, u"2"_s};
    housing.terminals = {u"T16"_s};
    housing.seals = {};
    housing.plugs = {u"PLUG-16"_s};
    housing.approximate = true;
    lib.connectorParts = {housing};
    PinPart plug;
    plug.kind = PinPartKind::Plug;
    plug.partNumber = u"PLUG-16"_s;
    PinPart seal;
    seal.kind = PinPartKind::Seal;
    seal.partNumber = u"T16"_s; // same number, other kind: a separate entry
    seal.insulationMinMm = 1.7;
    lib.pinParts = {terminal16(), plug, seal};
    return lib;
}

} // namespace

class TestPartFit : public QObject
{
    Q_OBJECT

private slots:
    void gaugeAreas()
    {
        // d = 0.127 * 92^((36 - n) / 39) mm; area = pi d^2 / 4.
        // 18 AWG: 92^(18/39) = 8.06053, d = 1.02369, area = 0.82305 mm2.
        QVERIFY(qAbs(gaugeAreaMm2(awg(18)) - 0.82305) < 1e-4);
        // 16 AWG: 92^(20/39) = 10.16414, d = 1.29085, area = 1.30870 mm2.
        QVERIFY(qAbs(gaugeAreaMm2(awg(16)) - 1.30870) < 1e-4);
        // 14 AWG: 92^(22/39) = 12.81675, d = 1.62773, area = 2.08091 mm2.
        QVERIFY(qAbs(gaugeAreaMm2(awg(14)) - 2.08091) < 1e-4);
        QCOMPARE(gaugeAreaMm2(mm2(1.5)), 1.5);
    }

    void wireSize()
    {
        const PinPart t = terminal16(); // 1.30870 to 2.08091 mm2, 2 % allowance
        QCOMPARE(wireSizeFit(t, awg(18)), Fit::TooSmall); // 0.82305
        QCOMPARE(wireSizeFit(t, awg(16)), Fit::Fits);
        QCOMPARE(wireSizeFit(t, awg(14)), Fit::Fits);
        QCOMPARE(wireSizeFit(t, awg(12)), Fit::TooLarge); // 3.30877 mm2
        // Metric wires on this AWG-only part go by their standard AWG (nearest even AWG by
        // cross-section ratio): 1.5 and 1.25 mm2 = 16 AWG (1.309), 1.0 = 18 (0.823 vs 1.309:
        // ln 0.195 < ln 0.270), 2.2 and 2.5 = 14 (2.081), 4.0 = 12 (3.309).
        QCOMPARE(wireSizeFit(t, mm2(1.5)), Fit::Fits);
        QCOMPARE(wireSizeFit(t, mm2(1.25)), Fit::Fits);
        QCOMPARE(wireSizeFit(t, mm2(1.0)), Fit::TooSmall);
        QCOMPARE(wireSizeFit(t, mm2(2.5)), Fit::Fits);
        QCOMPARE(wireSizeFit(t, mm2(4.0)), Fit::TooLarge);
        QCOMPARE(standardAwg(0.5), 20);
        QCOMPARE(standardAwg(0.75), 18);
        QCOMPARE(standardAwg(1.0), 18);
        QCOMPARE(standardAwg(1.5), 16);
        QCOMPARE(standardAwg(2.5), 14);
        QCOMPARE(standardAwg(4.0), 12);
        QCOMPARE(standardAwg(6.0), 10);
        // The 2 % allowance still applies within one unit: 1.30 mm2 against a 1.30-2.10 mm2
        // rating (1.30 * 0.98 = 1.274; 2.10 * 1.02 = 2.142).
        PinPart metric = t;
        metric.wireMinMm2 = 1.30;
        metric.wireMaxMm2 = 2.10;
        QCOMPARE(wireSizeFit(metric, mm2(1.28)), Fit::Fits);
        QCOMPARE(wireSizeFit(metric, mm2(1.25)), Fit::TooSmall);
        QCOMPARE(wireSizeFit(metric, mm2(2.14)), Fit::Fits);
        QCOMPARE(wireSizeFit(metric, mm2(2.2)), Fit::TooLarge);

        PinPart swapped = t; // "14-16 AWG": largest first gives the same range
        std::swap(swapped.wireMin, swapped.wireMax);
        QCOMPARE(wireSizeFit(swapped, awg(18)), Fit::TooSmall);
        QCOMPARE(wireSizeFit(swapped, awg(16)), Fit::Fits);

        PinPart maxOnly = t;
        maxOnly.wireMin.reset();
        QCOMPARE(wireSizeFit(maxOnly, awg(24)), Fit::Fits);
        PinPart none;
        QCOMPARE(wireSizeFit(none, awg(18)), Fit::Unknown);
    }

    // User report: 1.5 mm2 in a size 16 Deutsch contact rated 20-16 AWG, and 0.75 mm2 in a
    // size 20, were flagged as too large. A part rated in AWG only takes a metric wire by its
    // standard equivalent (the nearest even AWG by cross-section, as in ISO 6722 / SAE J1128
    // tables): 0.5 = 20, 0.75 = 18, 1.0 = 18, 1.5 = 16, 2.5 = 14, 4 = 12 AWG.
    void metricWireOnAwgRatedTerminal()
    {
        PinPart size16; // 0460-202-16141 as rated in AWG: 20-16 AWG (0.519-1.309 mm2)
        size16.wireMin = awg(20);
        size16.wireMax = awg(16);
        QCOMPARE(wireSizeFit(size16, mm2(1.5)), Fit::Fits); // = 16 AWG (was TooLarge: 1.5 > 1.335)
        QCOMPARE(wireSizeFit(size16, mm2(1.0)), Fit::Fits);  // = 18 AWG
        QCOMPARE(wireSizeFit(size16, mm2(0.75)), Fit::Fits); // = 18 AWG
        QCOMPARE(wireSizeFit(size16, mm2(0.5)), Fit::Fits);  // = 20 AWG (0.5 < 0.519 * 0.98)
        QCOMPARE(wireSizeFit(size16, mm2(2.5)), Fit::TooLarge); // = 14 AWG: real mistakes still caught
        QCOMPARE(wireSizeFit(size16, mm2(0.35)), Fit::TooSmall); // = 22 AWG
        QCOMPARE(wireSizeFit(size16, awg(14)), Fit::TooLarge);   // AWG on AWG: unchanged
        QCOMPARE(wireSizeFit(size16, awg(22)), Fit::TooSmall);

        PinPart size20; // 0460-202-20141, TE: 24-20 AWG (0.204-0.518 mm2), now "20 AWG, 0.5 mm2"
        size20.wireMin = awg(24);
        size20.wireMax = awg(20);
        QCOMPARE(wireSizeFit(size20, mm2(0.5)), Fit::Fits);
        QCOMPARE(wireSizeFit(size20, mm2(0.35)), Fit::Fits);
        // 0.75 mm2 = 18 AWG, above TE's rating for this contact: still flagged.
        QCOMPARE(wireSizeFit(size20, mm2(0.75)), Fit::TooLarge);
    }

    // The other way: an AWG wire on a part rated in mm2 only compares with the even AWG
    // equivalents of its bounds. Molex 64323-1029, 0.5-1.0 mm2 = 20-18 AWG.
    void awgWireOnMetricRatedTerminal()
    {
        PinPart molex;
        molex.wireMin = mm2(0.5);
        molex.wireMax = mm2(1.0);
        QCOMPARE(wireSizeFit(molex, awg(18)), Fit::Fits);
        QCOMPARE(wireSizeFit(molex, awg(20)), Fit::Fits);
        QCOMPARE(wireSizeFit(molex, awg(16)), Fit::TooLarge);
        QCOMPARE(wireSizeFit(molex, awg(22)), Fit::TooSmall);
        QCOMPARE(wireSizeFit(molex, mm2(1.0)), Fit::Fits);       // mm2 on mm2: by value
        QCOMPARE(wireSizeFit(molex, mm2(1.5)), Fit::TooLarge);
        // Where it matters: TE 282110-1 style 1.0-1.5 mm2 = 18-16 AWG. 18 AWG (0.823 mm2)
        // is below 1.0 mm2 by area but is its standard equivalent, so it fits.
        PinPart larger;
        larger.wireMin = mm2(1.0);
        larger.wireMax = mm2(1.5);
        QCOMPARE(wireSizeFit(larger, awg(18)), Fit::Fits);
        QCOMPARE(wireSizeFit(larger, awg(20)), Fit::TooSmall);
        QCOMPARE(wireSizeFit(larger, awg(14)), Fit::TooLarge);
    }

    // Dual-rated (TE 0460-202-16141: 20-16 AWG and 0.5-1.5 mm2): each unit against its own
    // rating, and the mm2 rating wins over the equivalence.
    void dualRatedTerminal()
    {
        PinPart dual;
        dual.wireMin = awg(20);
        dual.wireMax = awg(16);
        dual.wireMinMm2 = 0.5;
        dual.wireMaxMm2 = 1.5;
        QCOMPARE(wireSizeFit(dual, mm2(1.5)), Fit::Fits);
        QCOMPARE(wireSizeFit(dual, mm2(1.6)), Fit::TooLarge); // > 1.53; = 16 AWG would have fitted
        QCOMPARE(wireSizeFit(dual, mm2(0.5)), Fit::Fits);
        QCOMPARE(wireSizeFit(dual, mm2(0.35)), Fit::TooSmall);
        QCOMPARE(wireSizeFit(dual, mm2(2.5)), Fit::TooLarge);
        QCOMPARE(wireSizeFit(dual, awg(16)), Fit::Fits);
        QCOMPARE(wireSizeFit(dual, awg(14)), Fit::TooLarge);
        PinPart largestFirst = dual; // "1.5-0.5 mm2"
        std::swap(largestFirst.wireMinMm2, largestFirst.wireMaxMm2);
        QCOMPARE(wireSizeFit(largestFirst, mm2(1.0)), Fit::Fits);

        // Two wires in it: total cross-section against the rating in their unit.
        // 2 x 0.75 mm2 = 1.5 mm2 fits 0.5-1.5 mm2; 2 x 18 AWG = 1.646 mm2 is over 16 AWG
        // (1.309 * 1.02 = 1.335).
        QCOMPARE(wireTotalFit(dual, 1.5, GaugeSystem::Mm2), Fit::Fits);
        QCOMPARE(wireTotalFit(dual, 2 * 0.82305, GaugeSystem::Awg), Fit::TooLarge);
        PinPart awgOnly = dual;
        awgOnly.wireMinMm2.reset();
        awgOnly.wireMaxMm2.reset();
        // No mm2 rating: a metric total goes strictly by cross-section (1.5 > 1.335).
        QCOMPARE(wireTotalFit(awgOnly, 1.5, GaugeSystem::Mm2), Fit::TooLarge);
        QCOMPARE(wireTotalFit(awgOnly, 1.2, GaugeSystem::Mm2), Fit::Fits);
    }

    // The mm2 rating is saved only when given, read back, shown with the AWG one in the
    // parts table / CSV cell form, and named in the problem message.
    void dualRatingStoredAndShown()
    {
        PinPart dual;
        dual.partNumber = u"D16"_s;
        dual.wireMin = awg(20);
        dual.wireMax = awg(16);
        dual.wireMinMm2 = 0.5;
        dual.wireMaxMm2 = 1.5;
        Library lib;
        lib.pinParts = {dual, terminal16()};
        const QJsonArray parts = QJsonDocument::fromJson(io::serializeLibrary(lib)).object()[u"pinParts"].toArray();
        QCOMPARE(parts[0].toObject()[u"wireMinMm2"].toDouble(), 0.5);
        QCOMPARE(parts[0].toObject()[u"wireMaxMm2"].toDouble(), 1.5);
        QVERIFY(!parts[1].toObject().contains(u"wireMinMm2"_s)); // AWG-only: as before
        QVERIFY(!parts[1].toObject().contains(u"wireMaxMm2"_s));
        QString error;
        const auto back = io::deserializeLibrary(io::serializeLibrary(lib), &error);
        QVERIFY2(back, qPrintable(error));
        QVERIFY(*back == lib);

        QCOMPARE(wireRatingText(dual.wireMin, dual.wireMinMm2), u"20 AWG / 0.5 mm²"_s);
        QCOMPARE(wireRatingText(awg(16), std::nullopt), u"16 AWG"_s);
        QCOMPARE(wireRatingText(std::nullopt, 1.5), u"1.5 mm²"_s);
        QCOMPARE(wireRatingText(std::nullopt, std::nullopt), QString());
        std::optional<Gauge> gauge;
        std::optional<double> metric;
        QVERIFY(parseWireRating(u"16 AWG / 1.5 mm2"_s, &gauge, &metric));
        QCOMPARE(gauge, std::optional<Gauge>(awg(16)));
        QCOMPARE(metric, std::optional<double>(1.5));
        QVERIFY(parseWireRating(u"1.5mm²/16"_s, &gauge, &metric)); // either order, no unit = AWG
        QCOMPARE(gauge, std::optional<Gauge>(awg(16)));
        QCOMPARE(metric, std::optional<double>(1.5));
        QVERIFY(parseWireRating(u"0.75 mm2"_s, &gauge, &metric)); // one size: as before
        QCOMPARE(gauge, std::optional<Gauge>(mm2(0.75)));
        QCOMPARE(metric, std::nullopt);
        QVERIFY(parseWireRating(u"  "_s, &gauge, &metric));
        QVERIFY(!gauge && !metric);
        QVERIFY(!parseWireRating(u"16 AWG / 14 AWG"_s, &gauge, &metric)); // two of one unit
        QVERIFY(!parseWireRating(u"16 / 1.5 mm2 / 2"_s, &gauge, &metric));
        QVERIFY(!parseWireRating(u"big"_s, &gauge, &metric));

        Harness h;
        Connector c;
        c.id = u"c1"_s;
        c.label = u"X1"_s;
        c.pins = {Pin{u"p1"_s, u"1"_s, {}, u"D16"_s, {}, false, {}, {}, {}}};
        h.connectors = {c};
        Wire w;
        w.id = u"wa"_s;
        w.circuitId = u"WA"_s;
        w.endA = PinRef{u"c1"_s, u"p1"_s};
        w.endB = SpliceRef{};
        w.gauge = mm2(1.5); // the user's case: fits the mm2 rating
        h.wires = {w};
        std::vector<Problem> found;
        addPartProblems(h, lib, found);
        QVERIFY(found.empty());
        h.wires[0].gauge = mm2(2.5);
        addPartProblems(h, lib, found);
        QCOMPARE(found.size(), size_t(1));
        QCOMPARE(found[0].message,
                 u"X1 : 1: terminal D16 takes 20 AWG to 16 AWG (0.5 mm² to 1.5 mm²); its wire WA is 2.5 mm²."_s);

        // Two 0.75 mm2 wires in one terminal: 1.5 mm2 in total. The dual-rated D16 takes it
        // (0.5-1.5 mm2); an AWG-only 20-16 AWG part does not (by area: 1.5 > 1.309 * 1.02 =
        // 1.335; a total is not a standard wire size, so no equivalence).
        PinPart awgOnly = dual;
        awgOnly.partNumber = u"A16"_s;
        awgOnly.wireMinMm2.reset();
        awgOnly.wireMaxMm2.reset();
        lib.pinParts.push_back(awgOnly);
        h.connectors[0].pins.push_back(Pin{u"p2"_s, u"2"_s, {}, u"D16"_s, {}, false, {}, {}, {}});
        Wire w2 = w;
        w2.gauge = mm2(0.75);
        w2.endA = PinRef{u"c1"_s, u"p2"_s};
        Wire w3 = w2;
        w2.id = u"wb"_s;
        w3.id = u"wc"_s;
        h.wires = {w2, w3};
        found.clear();
        addPartProblems(h, lib, found);
        QVERIFY(found.empty());
        h.connectors[0].pins[1].terminalPartNumber = u"A16"_s;
        addPartProblems(h, lib, found);
        QCOMPARE(found.size(), size_t(1));
        QCOMPARE(found[0].message, u"X1 : 2: terminal A16 takes 20 AWG to 16 AWG; its wires total 1.5 mm²."_s);
    }

    void insulation()
    {
        const PinPart t = terminal16(); // 1.35 to 3.0 mm
        QCOMPARE(insulationFit(t, 2.0), Fit::Fits);
        QCOMPARE(insulationFit(t, 1.0), Fit::TooSmall);
        QCOMPARE(insulationFit(t, 3.05), Fit::Fits);    // <= 3.0 * 1.02 = 3.06
        QCOMPARE(insulationFit(t, 3.2), Fit::TooLarge);
        QCOMPARE(insulationFit(PinPart{}, 2.0), Fit::Unknown);
    }

    void lookups()
    {
        const Library lib = sampleLibrary();
        QCOMPARE(lib.connectorPart(u" DT04-2P "_s)->family, u"DT"_s);
        QVERIFY(!lib.connectorPart(u""_s));
        QCOMPARE(lib.pinPart(PinPartKind::Terminal, u"T16"_s)->wireMin, std::optional<Gauge>(awg(16)));
        QCOMPARE(lib.pinPart(PinPartKind::Seal, u"T16"_s)->insulationMinMm, std::optional<double>(1.7));
        QVERIFY(!lib.pinPart(PinPartKind::Plug, u"T16"_s));
        const ConnectorPart &housing = lib.connectorParts[0];
        QCOMPARE(housing.parts(PinPartKind::Terminal), QStringList{u"T16"_s});
        QCOMPARE(housing.parts(PinPartKind::Plug), QStringList{u"PLUG-16"_s});
        QVERIFY(housing.parts(PinPartKind::Seal).isEmpty());
    }

    void choicesForHousing()
    {
        Library lib = sampleLibrary();
        lib.connectorParts[0].terminals = {u"MISSING"_s, u"T16"_s};
        PinPart other;
        other.partNumber = u"T20"_s;
        lib.pinParts.insert(lib.pinParts.begin(), other); // library order: T20 first
        // Only the parts listed for the housing, in its order (issue #5: no other library parts).
        const auto terminals = pinPartChoices(lib, u"DT04-2P"_s, PinPartKind::Terminal);
        QCOMPARE(terminals.size(), size_t(2));
        QCOMPARE(terminals[0].partNumber, u"MISSING"_s);
        QVERIFY(terminals[0].madeForHousing && !terminals[0].part);
        QCOMPARE(terminals[1].partNumber, u"T16"_s);
        QVERIFY(terminals[1].madeForHousing && terminals[1].part);
        // Unknown housing: the whole library, nothing marked.
        const auto any = pinPartChoices(lib, u"NOPE"_s, PinPartKind::Terminal);
        QCOMPARE(any.size(), size_t(2));
        QVERIFY(!any[0].madeForHousing);
        // Kinds stay apart: the seal T16 only among seals. The housing lists no seals: the
        // library's seals are offered.
        QCOMPARE(pinPartChoices(lib, u"DT04-2P"_s, PinPartKind::Seal).size(), size_t(1));
    }

    void choicesForCavitySize()
    {
        // An HDP-style housing with size 20 cavities 1-3 and size 16 cavity 4, listing
        // terminals T20 (size 20), T16 (size 16), TANY (no size) and MISSING (not in library).
        Library lib;
        ConnectorPart housing;
        housing.partNumber = u"HDP-4"_s;
        housing.cavityLabels = {u"1"_s, u"2"_s, u"3"_s, u"4"_s};
        housing.cavitySizes = {u"20"_s, u"20"_s, u"20"_s, u"16"_s};
        housing.terminals = {u"T20"_s, u"T16"_s, u"TANY"_s, u"MISSING"_s};
        lib.connectorParts = {housing};
        auto terminal = [](const QString &number, const QString &size) {
            PinPart p;
            p.partNumber = number;
            p.contactSize = size;
            return p;
        };
        lib.pinParts = {terminal(u"T20"_s, u"20"_s), terminal(u"T16"_s, u"Size 16"_s), terminal(u"TANY"_s, {}),
                        terminal(u"T12"_s, u"12"_s), terminal(u"OTHER20"_s, u"20"_s)};
        auto numbers = [](const std::vector<PartChoice> &choices) {
            QStringList list;
            for (const PartChoice &c : choices)
                list << c.partNumber;
            return list;
        };
        // Pin labeled 1 (cavity 1, size 20): T20 plus those of no known size.
        QCOMPARE(housing.cavitySizeFor(u"1"_s, 0), u"20"_s);
        QCOMPARE(numbers(pinPartChoices(lib, u"HDP-4"_s, PinPartKind::Terminal, u"20"_s)),
                 (QStringList{u"T20"_s, u"TANY"_s, u"MISSING"_s}));
        // Cavity 4 is size 16; "Size 16" matches "16".
        QCOMPARE(housing.cavitySizeFor(u"4"_s, 0), u"16"_s); // found by label, not position
        QCOMPARE(numbers(pinPartChoices(lib, u"HDP-4"_s, PinPartKind::Terminal, u"16"_s)),
                 (QStringList{u"T16"_s, u"TANY"_s, u"MISSING"_s}));
        // A pin whose label is no cavity: the cavity at its position; past the sizes: none.
        QCOMPARE(housing.cavitySizeFor(u"X"_s, 3), u"16"_s);
        QCOMPARE(housing.cavitySizeFor(u"X"_s, 9), QString());
        // No size given: everything the housing lists.
        QCOMPARE(numbers(pinPartChoices(lib, u"HDP-4"_s, PinPartKind::Terminal)).size(), 4);
        // Size 12: the housing lists no size 12 part, but TANY (no size) and MISSING (not in
        // the library) may fit, so they are offered.
        QCOMPARE(numbers(pinPartChoices(lib, u"HDP-4"_s, PinPartKind::Terminal, u"12"_s)),
                 (QStringList{u"TANY"_s, u"MISSING"_s}));
        // Housing listing only sized parts, none of size 12: the library's size 12 parts.
        lib.connectorParts[0].terminals = {u"T20"_s, u"T16"_s};
        QCOMPARE(numbers(pinPartChoices(lib, u"HDP-4"_s, PinPartKind::Terminal, u"12"_s)), QStringList{u"T12"_s});
        // Unknown housing, size 20 cavity: the library's size 20 parts and unsized ones.
        QCOMPARE(numbers(pinPartChoices(lib, u"NOPE"_s, PinPartKind::Terminal, u"20"_s)),
                 (QStringList{u"T20"_s, u"TANY"_s, u"OTHER20"_s}));
    }

    void cavitySizesText()
    {
        const QStringList cavities{u"1"_s, u"2"_s, u"3"_s, u"4"_s, u"5"_s, u"A"_s};
        QString error;
        const auto sizes = parseCavitySizes(u"20: 1-3, 5; 16: 4\n12: A"_s, cavities, &error);
        QVERIFY2(sizes, qPrintable(error));
        QCOMPARE(*sizes, (QStringList{u"20"_s, u"20"_s, u"20"_s, u"16"_s, u"20"_s, u"12"_s}));
        ConnectorPart housing;
        housing.cavityLabels = cavities;
        housing.cavitySizes = *sizes;
        // Groups in order of first appearance; 1, 2, 3 compress to a range.
        QCOMPARE(tbh::cavitySizesText(housing), u"20: 1-3, 5; 16: 4; 12: A"_s);
        // Partly sized: unlisted cavities get no size.
        const auto partial = parseCavitySizes(u"16: 4"_s, cavities, &error);
        QCOMPARE(*partial, (QStringList{{}, {}, {}, u"16"_s, {}, {}}));
        // Nothing: an empty list (no sizes).
        QCOMPARE(parseCavitySizes(u"  "_s, cavities, &error), std::optional<QStringList>(QStringList{}));
        QCOMPARE(tbh::cavitySizesText(ConnectorPart{}), QString());
        // Errors.
        QVERIFY(!parseCavitySizes(u"1-3"_s, cavities, &error)); // no size
        QVERIFY(error.contains(u"needs a size"_s));
        QVERIFY(!parseCavitySizes(u"20: 7"_s, cavities, &error)); // no cavity 7
        QVERIFY(error.contains(u"no cavity 7"_s));
        QVERIFY(!parseCavitySizes(u"20: 1-2; 16: 2"_s, cavities, &error));
        QVERIFY(error.contains(u"two sizes"_s));
        // Sizes compare loosely.
        QVERIFY(contactSizesMatch(u"Size 16"_s, u"16"_s));
        QVERIFY(contactSizesMatch(u"22d"_s, u"22D"_s));
        QVERIFY(contactSizesMatch(QString(), u"12"_s));
        QVERIFY(!contactSizesMatch(u"16"_s, u"12"_s));
        // #5: a part may list several sizes (a plug that fits 12 and 16 cavities).
        QVERIFY(contactSizesMatch(u"12, 16"_s, u"12"_s));
        QVERIFY(contactSizesMatch(u"12, 16"_s, u"Size 16"_s));
        QVERIFY(contactSizesMatch(u"12/16"_s, u"16"_s));
        QVERIFY(contactSizesMatch(u"12;16"_s, u"12"_s));
        QVERIFY(contactSizesMatch(u"16"_s, u"12, 16"_s)); // either side
        QVERIFY(!contactSizesMatch(u"12, 16"_s, u"20"_s));
        QVERIFY(contactSizesMatch(u" , "_s, u"20"_s)); // only separators: not specified
    }

    // #5: a plug made for two sizes is offered for cavities of either size, and fits both.
    void multiSizePart()
    {
        // Cavity 1 takes 12, cavity 2 takes 16, cavity 3 takes 20. Plug P1216 fits 12 and 16;
        // plug P20 fits 20.
        Library lib;
        ConnectorPart housing;
        housing.partNumber = u"HDP-3"_s;
        housing.cavityLabels = {u"1"_s, u"2"_s, u"3"_s};
        housing.cavitySizes = {u"12"_s, u"16"_s, u"20"_s};
        housing.plugs = {u"P1216"_s, u"P20"_s};
        lib.connectorParts = {housing};
        PinPart both;
        both.kind = PinPartKind::Plug;
        both.partNumber = u"P1216"_s;
        both.contactSize = u"12, 16"_s;
        PinPart p20;
        p20.kind = PinPartKind::Plug;
        p20.partNumber = u"P20"_s;
        p20.contactSize = u"20"_s;
        lib.pinParts = {both, p20};
        auto offered = [&](const QString &size) {
            QStringList numbers;
            for (const PartChoice &c : pinPartChoices(lib, u"HDP-3"_s, PinPartKind::Plug, size))
                numbers << c.partNumber;
            return numbers;
        };
        QCOMPARE(offered(u"12"_s), QStringList{u"P1216"_s});
        QCOMPARE(offered(u"16"_s), QStringList{u"P1216"_s});
        QCOMPARE(offered(u"20"_s), QStringList{u"P20"_s});

        Harness h;
        Connector c;
        c.id = u"c1"_s;
        c.label = u"X1"_s;
        c.partNumber = u"HDP-3"_s;
        c.pins = {Pin{u"p1"_s, u"1"_s, {}, {}, {}, true, u"P1216"_s, {}, {}},  // 12: fits
                  Pin{u"p2"_s, u"2"_s, {}, {}, {}, true, u"P1216"_s, {}, {}},  // 16: fits
                  Pin{u"p3"_s, u"3"_s, {}, {}, {}, true, u"P1216"_s, {}, {}}}; // 20: wrong
        h.connectors = {c};
        std::vector<Problem> found;
        addPartProblems(h, lib, found);
        QCOMPARE(found.size(), size_t(1));
        QCOMPARE(found[0].message, u"X1 : 3: plug P1216 is size 12, 16; cavity 3 of housing HDP-3 takes size 20."_s);
    }

    void contactSizeProblems()
    {
        // Cavity 1 takes size 20, cavity 2 size 16, cavity 3 has no size. T16 is size 16,
        // plug P20 is size 20, TANY has no size.
        Library lib;
        ConnectorPart housing;
        housing.partNumber = u"HDP-3"_s;
        housing.cavityLabels = {u"1"_s, u"2"_s, u"3"_s};
        housing.cavitySizes = {u"20"_s, u"16"_s};
        housing.terminals = {u"T16"_s, u"TANY"_s};
        housing.plugs = {u"P20"_s};
        lib.connectorParts = {housing};
        PinPart t16;
        t16.partNumber = u"T16"_s;
        t16.contactSize = u"16"_s;
        PinPart any;
        any.partNumber = u"TANY"_s;
        PinPart plug;
        plug.kind = PinPartKind::Plug;
        plug.partNumber = u"P20"_s;
        plug.contactSize = u"20"_s;
        lib.pinParts = {t16, any, plug};
        Harness h;
        Connector c;
        c.id = u"c1"_s;
        c.label = u"X1"_s;
        c.partNumber = u"HDP-3"_s;
        c.pins = {Pin{u"p1"_s, u"1"_s, {}, u"T16"_s, {}, false, {}, {}, {}},  // 16 in a 20: wrong
                  Pin{u"p2"_s, u"2"_s, {}, u"TANY"_s, {}, true, u"P20"_s, {}, {}}, // plug 20 in a 16: wrong
                  Pin{u"p3"_s, u"3"_s, {}, u"T16"_s, {}, false, {}, {}, {}}}; // no cavity size: fine
        h.connectors = {c};
        std::vector<Problem> found;
        addPartProblems(h, lib, found);
        QCOMPARE(found.size(), size_t(2));
        QCOMPARE(found[0].message, u"X1 : 1: terminal T16 is size 16; cavity 1 of housing HDP-3 takes size 20."_s);
        QCOMPARE(found[0].pinId, u"p1"_s);
        QCOMPARE(found[1].message, u"X1 : 2: plug P20 is size 20; cavity 2 of housing HDP-3 takes size 16."_s);
        QCOMPARE(found[1].partKind, std::optional(PinPartKind::Plug));
    }

    void problems()
    {
        // Housing DT06-2S lists terminal T16 and plug P1 (no seals). T16: 20-16 AWG,
        // insulation 1.35-3.0 mm. Seal S1: insulation 1.7-2.5 mm. Ring terminal R1: 12-10 AWG.
        // Wire type GXL: 14 AWG 2.4 mm, 12 AWG 2.7 mm.
        Library lib;
        ConnectorPart housing;
        housing.partNumber = u"DT06-2S"_s;
        housing.terminals = {u"T16"_s};
        housing.plugs = {u"P1"_s};
        lib.connectorParts = {housing};
        PinPart seal;
        seal.kind = PinPartKind::Seal;
        seal.partNumber = u"S1"_s;
        seal.insulationMinMm = 1.7;
        seal.insulationMaxMm = 2.5;
        PinPart ring;
        ring.partNumber = u"R1"_s;
        ring.wireMin = awg(12);
        ring.wireMax = awg(10);
        PinPart plug;
        plug.kind = PinPartKind::Plug;
        plug.partNumber = u"P1"_s;
        lib.pinParts = {terminal16(), seal, ring, plug};
        lib.wireTypes = {WireType{u"gxl"_s, u"GXL"_s, {{awg(14), 2.4}, {awg(12), 2.7}}, false, {}}};

        Harness h;
        Connector c;
        c.id = u"c1"_s;
        c.label = u"X1"_s;
        c.partNumber = u"DT06-2S"_s;
        c.pins = {Pin{u"p1"_s, u"1"_s, {}, u"T16"_s, u"S1"_s, false, {}, {}, {}},
                  Pin{u"p2"_s, u"2"_s, {}, u"T99"_s, {}, false, u"P99"_s, {}, {}},
                  Pin{u"p3"_s, u"3"_s, {}, u"T16"_s, {}, false, {}, {}, {}},
                  Pin{u"p4"_s, u"4"_s, {}, {}, {}, true, u"P1"_s, {}, {}}};
        h.connectors = {c};
        h.freeEnds = {FreeEnd{u"f1"_s, FreeEndKind::RingTerminal, u"GND"_s, u"R1"_s, {}}};
        auto wire = [](const QString &id, WireEnd a, WireEnd b, double gauge) {
            Wire w;
            w.id = id;
            w.circuitId = id.toUpper();
            w.endA = std::move(a);
            w.endB = std::move(b);
            w.gauge = awg(gauge);
            w.wireTypeId = u"gxl"_s;
            return w;
        };
        PinRef p1{u"c1"_s, u"p1"_s}, p2{u"c1"_s, u"p2"_s}, p3{u"c1"_s, u"p3"_s};
        // wa: X1.1, 12 AWG (3.30877 mm2, OD 2.7). wb: X1.2 - X1.3, 14 AWG. wc: X1.3 - ring, 14 AWG.
        h.wires = {wire(u"wa"_s, p1, SpliceRef{}, 12), wire(u"wb"_s, p2, p3, 14),
                   wire(u"wc"_s, p3, FreeEndRef{u"f1"_s}, 14)};

        std::vector<Problem> found;
        addPartProblems(h, lib, found);
        QStringList messages;
        for (const Problem &p : found) {
            QCOMPARE(p.kind, Problem::Kind::PartMismatch);
            messages << p.message;
        }
        // T16 takes 16-14 AWG: 1.30870 * 0.98 = 1.28253 to 2.08091 * 1.02 = 2.12253 mm2.
        // 1. X1.1: 12 AWG 3.30877 mm2 > 2.12253: too large.
        // 2. X1.1: seal S1 is not listed (the housing lists no seals).
        // 3. X1.1: OD 2.7 mm > 2.5 * 1.02 = 2.55 mm for S1. (T16 takes it: 2.7 <= 3.0.)
        // 4. X1.2: T99 is not listed (and not in the library: no fit check).
        // 5. X1.3: two 14 AWG wires: 2 * 2.08091 = 4.16182, shown 4.16 mm2 > 2.12253: too large.
        //    (No insulation check with two wires in one cavity.)
        // 6. Ring GND: 14 AWG 2.08091 mm2 < 12 AWG 3.30877 * 0.98 = 3.24259: too small.
        // X1.4's plug P1 is listed: fine. X1.2's leftover plug P99 is not checked: the
        // cavity is open (not marked plugged).
        QCOMPARE(messages.size(), 6);
        QCOMPARE(messages[0], u"X1 : 1: terminal T16 takes 16 AWG to 14 AWG; its wire WA is 12 AWG."_s);
        QCOMPARE(messages[1], u"X1 : 1: seal S1 is not listed for housing DT06-2S."_s);
        QCOMPARE(messages[2], u"X1 : 1: seal S1 takes insulation 1.7 mm to 2.5 mm; wire WA is 2.7 mm."_s);
        QCOMPARE(messages[3], u"X1 : 2: terminal T99 is not listed for housing DT06-2S."_s);
        QCOMPARE(messages[4], u"X1 : 3: terminal T16 takes 16 AWG to 14 AWG; its wires total 4.16 mm²."_s);
        QCOMPARE(messages[5], u"Ring terminal GND: terminal R1 takes 12 AWG to 10 AWG; its wire WC is 14 AWG."_s);
        QCOMPARE(found[5].itemId, u"f1"_s);
        QCOMPARE(found[0].itemId, u"c1"_s);
        // Each finding names its pin and part: 1 terminal, 2-3 seal on p1, 4 terminal on p2,
        // 5 terminal on p3; the ring terminal has no pin.
        const std::pair<QString, PinPartKind> where[] = {
            {u"p1"_s, PinPartKind::Terminal}, {u"p1"_s, PinPartKind::Seal}, {u"p1"_s, PinPartKind::Seal},
            {u"p2"_s, PinPartKind::Terminal}, {u"p3"_s, PinPartKind::Terminal}, {QString(), PinPartKind::Terminal}};
        for (int i = 0; i < 6; ++i) {
            QCOMPARE(found[size_t(i)].pinId, where[i].first);
            QCOMPARE(found[size_t(i)].partKind, std::optional(where[i].second));
        }
    }

    void boots()
    {
        // bootOpeningFit: opening expanded 10 mm, recovered 4 mm, with the 2 % allowance:
        // a bundle fits from 4 * 0.98 = 3.92 to 10 * 1.02 = 10.2 mm.
        const BootOpening opening{u"B"_s, 10.0, 4.0};
        QCOMPARE(bootOpeningFit(opening, 10.2), Fit::Fits);
        QCOMPARE(bootOpeningFit(opening, 10.3), Fit::TooSmall);
        QCOMPARE(bootOpeningFit(opening, 3.92), Fit::Fits);
        QCOMPARE(bootOpeningFit(opening, 3.9), Fit::TooLarge);
        QCOMPARE(bootOpeningFit(BootOpening{u"B"_s, {}, {}}, 3.0), Fit::Unknown);
        QCOMPARE(bootOpeningFit(BootOpening{u"B"_s, 10.0, {}}, 2.0), Fit::Fits);

        // Openings per shape, and what makes a boot invalid.
        BootPart boot;
        boot.partNumber = u"B1"_s;
        boot.openings = {BootOpening{u"A"_s, 25.0, 10.0}, BootOpening{u"B"_s, 12.0, 6.0}};
        QVERIFY(bootPartProblem(boot).isEmpty());
        BootPart wrong = boot;
        wrong.partNumber = u" "_s;
        QVERIFY(!bootPartProblem(wrong).isEmpty());
        wrong = boot;
        wrong.kind = BootKind::YBreakout; // needs 3
        QCOMPARE(bootPartProblem(wrong), u"Boot B1 needs 3 openings."_s);
        wrong.openings.push_back(BootOpening{u"C"_s, {}, {}});
        QVERIFY(bootPartProblem(wrong).isEmpty());
        wrong.kind = BootKind::MultiLeg; // at least 4
        QCOMPARE(bootPartProblem(wrong), u"Boot B1 needs at least 4 openings."_s);
        wrong.openings.push_back(BootOpening{u"D"_s, {}, {}});
        wrong.openings.push_back(BootOpening{u"E"_s, {}, {}});
        QVERIFY(bootPartProblem(wrong).isEmpty()); // 5 is fine
        wrong = boot;
        wrong.openings[1].label = u"a"_s; // same as "A"
        QVERIFY(!bootPartProblem(wrong).isEmpty());
        wrong = boot;
        wrong.openings[1].recoveredMm = 13.0; // above its expanded 12
        QCOMPARE(bootPartProblem(wrong),
                 u"Boot B1, opening B: the recovered diameter is larger than the expanded one."_s);

        // X1 (housing DT06-4S) has four 14 AWG GXL wires, OD 2.4 mm each. Bundle with the
        // default packing factor 0.70: sqrt(4 * 2.4^2 / 0.70) = sqrt(23.04 / 0.70)
        // = sqrt(32.9143) = 5.7371 mm.
        Library lib;
        lib.wireTypes = {WireType{u"gxl"_s, u"GXL"_s, {{awg(14), 2.4}}, false, {}}};
        BootPart loose = boot; // wire opening B shrinks to 6 > 5.7371 / 0.98: does not grip
        loose.connectors = {u"DT04-4P"_s};
        BootPart tight = boot;
        tight.partNumber = u"B2"_s;
        tight.openings[1] = BootOpening{u"B"_s, 5.0, 2.0}; // opens to 5 < 5.7371 / 1.02
        BootPart good = boot;
        good.partNumber = u"B3"_s;
        good.connectors = {u"DT06-4S"_s};
        good.openings[1] = BootOpening{u"B"_s, 8.0, 3.0}; // 3 <= 5.7371 <= 8
        BootPart breakout = tight;
        breakout.partNumber = u"B4"_s;
        breakout.kind = BootKind::TBreakout; // not checked against a connector's wires
        breakout.openings.push_back(BootOpening{u"C"_s, {}, {}});
        lib.bootParts = {loose, tight, good, breakout};

        Harness h;
        Connector c;
        c.id = u"c1"_s;
        c.label = u"X1"_s;
        c.partNumber = u"DT06-4S"_s;
        for (int i = 1; i <= 4; ++i)
            c.pins.push_back(Pin{u"p%1"_s.arg(i), QString::number(i), {}, {}, {}, false, {}, {}, {}});
        h.connectors = {c};
        for (int i = 0; i < 4; ++i) {
            Wire w;
            w.id = u"w%1"_s.arg(i);
            w.endA = PinRef{u"c1"_s, c.pins[size_t(i)].id};
            w.endB = SpliceRef{};
            w.gauge = awg(14);
            w.wireTypeId = u"gxl"_s;
            h.wires.push_back(w);
        }
        auto messagesWith = [&](const QString &bootPartNumber) {
            h.connectors[0].bootPartNumber = bootPartNumber;
            std::vector<Problem> found;
            addPartProblems(h, lib, found);
            QStringList messages;
            for (const Problem &p : found) {
                if (p.itemId != u"c1"_s || !p.pinId.isEmpty() || p.partKind)
                    return QStringList{u"misplaced"_s};
                messages << p.message;
            }
            return messages;
        };
        QCOMPARE(messagesWith(u"B1"_s),
                 (QStringList{u"X1: boot B1 is not listed for housing DT06-4S."_s,
                              u"X1: boot B1 opening B shrinks to 6 mm, so it will not grip its wires (about 5.737 mm across)."_s}));
        QCOMPARE(messagesWith(u"B2"_s),
                 QStringList{u"X1: boot B2 opening B opens to 5 mm; its wires are about 5.737 mm across."_s});
        QVERIFY(messagesWith(u"B3"_s).isEmpty());
        QVERIFY(messagesWith(u"B4"_s).isEmpty());
        QVERIFY(messagesWith(u"NOT-IN-LIBRARY"_s).isEmpty());
        h.connectors[0].factory = true; // already fitted: not checked
        QVERIFY(messagesWith(u"B1"_s).isEmpty());

        // Saved with the library, embedded when used, and the BOM counts it.
        h.connectors[0].factory = false;
        h.connectors[0].bootPartNumber = u"B3"_s;
        const Library used = usedLibraryEntries(h, lib);
        QCOMPARE(used.bootParts.size(), size_t(1));
        QCOMPARE(used.bootParts[0].partNumber, u"B3"_s);
        QString error;
        const auto back = io::deserializeLibrary(io::serializeLibrary(lib), &error);
        QVERIFY2(back, qPrintable(error));
        QVERIFY(*back == lib);
        QVERIFY(mergeLibraries(Library{}, lib).bootPart(u"B4"_s));
        // A library without boots is written as before: no bootParts key.
        QVERIFY(!io::serializeLibrary(Library{}).contains("bootParts"));
        Library twice = lib;
        twice.bootParts.push_back(good);
        QVERIFY(!io::deserializeLibrary(io::serializeLibrary(twice), &error));
        QVERIFY(error.contains(u"B3"_s));
    }

    // #8: a housing's accessories as text, for the library dialog and the CSV column.
    void housingAccessoriesAsText()
    {
        QString error;
        const auto read = parseHousingAccessories(u"Wedgelock: W2S;  TPA : 1234-567 x2\nCover: C 1 X3"_s, &error);
        QVERIFY2(read, qPrintable(error));
        QCOMPARE(read->size(), size_t(3));
        QCOMPARE((*read)[0], (HousingAccessory{u"Wedgelock"_s, u"W2S"_s, 1}));
        QCOMPARE((*read)[1], (HousingAccessory{u"TPA"_s, u"1234-567"_s, 2}));
        QCOMPARE((*read)[2], (HousingAccessory{u"Cover"_s, u"C 1"_s, 3})); // part numbers may hold spaces
        QCOMPARE(housingAccessoriesText(*read), u"Wedgelock: W2S; TPA: 1234-567 x2; Cover: C 1 x3"_s);
        QCOMPARE(parseHousingAccessories(housingAccessoriesText(*read), &error), read); // reads back
        QVERIFY(parseHousingAccessories(u"  ; "_s, &error)->empty());
        QCOMPARE(housingAccessoriesText({}), QString());
        QVERIFY(!parseHousingAccessories(u"W2S"_s, &error)); // no name
        QVERIFY2(error.contains(u"W2S"_s), qPrintable(error));
        QVERIFY(!parseHousingAccessories(u"Wedgelock:"_s, &error)); // no part number
        QVERIFY(!parseHousingAccessories(u"TPA: T1 x0"_s, &error));
        QVERIFY2(error.contains(u"TPA"_s), qPrintable(error));
    }

    void jsonRoundTrip()
    {
        Library lib = sampleLibrary();
        lib.connectorParts[0].accessories = {HousingAccessory{u"Wedgelock"_s, u"W2S"_s, 1},
                                             HousingAccessory{u"TPA"_s, u"T1"_s, 2}};
        lib.connectorParts[0].extra[u"future"_s] = 1;
        lib.connectorParts[0].cavitySizes = {u"16"_s, u""_s};
        lib.pinParts[0].contactSize = u"16"_s;
        QString error;
        const auto back = io::deserializeLibrary(io::serializeLibrary(lib), &error);
        QVERIFY2(back, qPrintable(error));
        QVERIFY(*back == lib);
        // Without sizes the keys are left out, so files of older versions stay as they were.
        const QByteArray plain = io::serializeLibrary(sampleLibrary());
        QVERIFY(!plain.contains("cavitySizes"));
        QVERIFY(!plain.contains("contactSize"));
        QVERIFY(!plain.contains("accessories")); // none: no key (older libraries open as before)
        // A quantity of 1 is not written.
        const QJsonArray accessories = QJsonDocument::fromJson(io::serializeLibrary(lib))
                                           .object()[u"connectorParts"].toArray()[0].toObject()[u"accessories"].toArray();
        QCOMPARE(accessories.size(), 2);
        QCOMPARE(accessories[0].toObject(), (QJsonObject{{u"name"_s, u"Wedgelock"_s}, {u"partNumber"_s, u"W2S"_s}}));
        QCOMPARE(accessories[1].toObject()[u"quantity"].toInt(), 2);
        // Sizes for cavities the housing lacks are dropped on load.
        Library extra = sampleLibrary();
        extra.connectorParts[0].cavitySizes = {u"16"_s, u"16"_s, u"12"_s};
        QCOMPARE(io::deserializeLibrary(io::serializeLibrary(extra), &error)->connectorParts[0].cavitySizes,
                 (QStringList{u"16"_s, u"16"_s}));

        // Duplicate part numbers of one kind are rejected.
        Library twice = lib;
        twice.pinParts.push_back(terminal16());
        QVERIFY(!io::deserializeLibrary(io::serializeLibrary(twice), &error));
        QVERIFY(error.contains(u"T16"_s));
    }

    void mergeAndEmbed()
    {
        Library user = sampleLibrary();
        Library embedded;
        ConnectorPart other = user.connectorParts[0];
        other.description = u"from another machine"_s;
        ConnectorPart extra;
        extra.partNumber = u"DT06-2S"_s;
        embedded.connectorParts = {other, extra};
        PinPart socket;
        socket.partNumber = u"S16"_s;
        embedded.pinParts = {socket};
        const Library merged = mergeLibraries(user, embedded);
        QVERIFY(merged.connectorPart(u"DT04-2P"_s)->description.isEmpty()); // user wins
        QVERIFY(merged.connectorPart(u"DT06-2S"_s));                       // embedded fills gaps
        QVERIFY(merged.pinPart(PinPartKind::Terminal, u"S16"_s));

        // Embedded on save: the housing on a connector, the terminal and plug on its pins.
        Harness h;
        Connector c;
        c.id = u"c1"_s;
        c.partNumber = u"DT04-2P"_s;
        c.pins = {Pin{u"p1"_s, u"1"_s, {}, u"T16"_s, {}, false, {}, {}, {}},
                  Pin{u"p2"_s, u"2"_s, {}, {}, {}, true, u"PLUG-16"_s, {}, {}}};
        h.connectors = {c};
        const Library used = usedLibraryEntries(h, merged);
        QCOMPARE(used.connectorParts.size(), size_t(1));
        QCOMPARE(used.pinParts.size(), size_t(2)); // terminal T16 and the plug; not the seal T16
        QCOMPARE(used.pinParts[0].kind, PinPartKind::Terminal);
        QCOMPARE(used.pinParts[1].kind, PinPartKind::Plug);
    }

    // #47. Areas (mm2): 22 AWG 0.3255, 20 AWG 0.5176, 18 AWG 0.8231, 16 AWG 1.3087, 14 AWG 2.0809;
    // the bounds allow 2 %.
    void spliceParts()
    {
        auto splice = [](const QString &number, SpliceStyle style, double min, double max) {
            SplicePart p;
            p.partNumber = number;
            p.style = style;
            p.wireMin = awg(min);
            p.wireMax = awg(max);
            return p;
        };
        Library lib;
        lib.spliceParts = {splice(u"B22"_s, SpliceStyle::Butt, 22, 18), splice(u"B16"_s, SpliceStyle::Butt, 16, 14),
                           splice(u"P16"_s, SpliceStyle::Parallel, 16, 14)};
        // Wires W1, W2... of these sizes from splice S1 to nowhere in particular.
        auto harness = [](const QString &part, const std::vector<std::pair<double, WireLead>> &wires) {
            Harness h;
            Splice s;
            s.id = u"s"_s;
            s.label = u"S1"_s;
            s.partNumber = part;
            h.splices = {s};
            for (const auto &[size, lead] : wires) {
                Wire w;
                w.id = w.circuitId = u"W%1"_s.arg(h.wires.size() + 1);
                w.gauge = awg(size);
                w.endA = SpliceRef{u"s"_s};
                w.leadA = lead;
                h.wires.push_back(w);
            }
            return h;
        };
        auto messages = [&](const Harness &h) { return splicePartMessages(h, lib, h.splices[0]); };
        using enum WireLead;

        // Butt, one wire in each end.
        QCOMPARE(messages(harness(u"B22"_s, {{20, Auto}, {20, Auto}})), QStringList());
        // 20 alone and 22 + 22 = 0.651 is a split that fits.
        QCOMPARE(messages(harness(u"B22"_s, {{22, Auto}, {20, Auto}, {22, Auto}})), QStringList());
        // Drawn to its leads, 20 + 22 = 0.8431 is over 0.8231 * 1.02 = 0.8396.
        QCOMPARE(messages(harness(u"B22"_s, {{22, Left}, {20, Left}, {22, Right}})),
                 QStringList{u"S1: splice B22 takes 22 AWG to 18 AWG in each end; W1 + W2 is 0.84 mm²."_s});
        // Three 20 AWG: two share an end whatever the split, 1.0352.
        QCOMPARE(messages(harness(u"B22"_s, {{20, Auto}, {20, Auto}, {20, Auto}})).size(), 1);
        // Both in one end.
        QVERIFY(messages(harness(u"B22"_s, {{20, Left}, {20, Left}})).join(u' ').contains(u"all its wires go in one end"_s));

        // Too little wire: 18 AWG in a 16-14 AWG end lacks 1.3087 - 0.8231 = 0.4856, up to 0.49.
        Harness small = harness(u"B16"_s, {{16, Auto}, {18, Auto}});
        QCOMPARE(messages(small), QStringList{u"S1: splice B16 takes 16 AWG to 14 AWG in each end; W2 is 18 AWG. Build it up "
                                              "with at least 0.49 mm² of spare wire, or use a smaller splice."_s});
        small.splices[0].buildUp = true;
        QCOMPARE(messages(small), QStringList());
        // Built up does not make room for wires that are too large.
        Harness large = harness(u"B16"_s, {{12, Auto}, {16, Auto}});
        large.splices[0].buildUp = true;
        QCOMPARE(messages(large).size(), 1);

        // Parallel: all together, whichever lead. 18 + 18 = 1.6462 fits; with another 20 it is 2.1638,
        // over 2.0809 * 1.02 = 2.1225.
        QCOMPARE(messages(harness(u"P16"_s, {{18, Left}, {18, Left}})), QStringList());
        QCOMPARE(messages(harness(u"P16"_s, {{18, Left}, {18, Right}, {20, Auto}})),
                 QStringList{u"S1: splice P16 takes 16 AWG to 14 AWG; W1 + W2 + W3 is 2.16 mm²."_s});

        // Nothing to check: one wire so far, a part that is not listed, or one without sizes.
        QCOMPARE(messages(harness(u"B22"_s, {{8, Auto}})), QStringList());
        QCOMPARE(messages(harness(u"OTHER"_s, {{8, Auto}, {8, Auto}})), QStringList());
        // Many wires: still quick, and still reported.
        QVERIFY(!messages(harness(u"B22"_s, std::vector<std::pair<double, WireLead>>(40, {22, Auto}))).isEmpty());

        // In the Problems panel, on the splice; not for one that is in the vehicle.
        Harness bad = harness(u"B22"_s, {{20, Auto}, {20, Auto}, {20, Auto}});
        std::vector<Problem> problems;
        addPartProblems(bad, lib, problems);
        QCOMPARE(problems.size(), size_t(1));
        QCOMPARE(problems[0].itemId, u"s"_s);
        QVERIFY(problems[0].pinId.isEmpty() && !problems[0].partKind);
        for (Wire &w : bad.wires)
            w.factory = true;
        problems.clear();
        addPartProblems(bad, lib, problems);
        QVERIFY(problems.empty());
    }

    // Saved with the library and, where the harness uses it, in the file.
    void splicePartFile()
    {
        SplicePart p;
        p.partNumber = u"B22"_s;
        p.manufacturer = u"Maker"_s;
        p.style = SpliceStyle::Parallel;
        p.wireMin = awg(22);
        p.wireMax = awg(18);
        p.wireMaxMm2 = 1.0;
        p.outerDiameterMm = 3.2;
        p.lengthMm = 15;
        p.crimper = u"CR-7"_s;
        p.approximate = true;
        Library lib;
        QVERIFY(!io::serializeLibrary(lib).contains("spliceParts")); // older libraries read the same
        lib.spliceParts = {p};
        QString error;
        const auto read = io::deserializeLibrary(io::serializeLibrary(lib), &error);
        QVERIFY2(read, qPrintable(error));
        QVERIFY(read->spliceParts == lib.spliceParts);
        Harness h;
        h.splices = {Splice{u"s"_s, u"S1"_s, u"B22"_s}};
        QCOMPARE(usedLibraryEntries(h, lib).spliceParts.size(), size_t(1));
        h.splices[0].partNumber.clear();
        QCOMPARE(usedLibraryEntries(h, lib).spliceParts.size(), size_t(0));
    }
};

QTEST_GUILESS_MAIN(TestPartFit)
#include "tst_partfit.moc"
