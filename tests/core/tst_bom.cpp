// SPDX-License-Identifier: GPL-3.0-or-later
#include "SampleHarness.h"
#include "io/HarnessJson.h"
#include "bom/Bom.h"
#include "bom/BuildSheets.h"
#include "bom/BomCsv.h"
#include "calc/WireLength.h"

#include <QJsonObject>
#include <QJsonDocument>
#include <QTest>

using namespace tbh;
using namespace tbh::bom;
using namespace tbh::testing;

namespace {

const PartLine *findPart(const Bom &bom, PartCategory category, const QString &pn)
{
    for (const PartLine &p : bom.parts) {
        if (p.category == category && p.partNumber == pn)
            return &p;
    }
    return nullptr;
}

} // namespace

class TestBom : public QObject
{
    Q_OBJECT

private slots:
    void wireTotals()
    {
        const Bom bom = buildBom(bomSample(), bomLibrary());
        QCOMPARE(bom.wires.size(), size_t(2));
        const WireLine &red = bom.wires[0];
        QCOMPARE(red.baseColor, u"RED"_s);
        QCOMPARE(red.pieces, 2);
        QCOMPARE(red.lengthMm, 1270.0);          // 810 + 460
        QCOMPARE(red.lengthWithWasteMm, 1333.5); // 1270 * 1.05
        QCOMPARE(red.piecesWithoutLength, 0);
        const WireLine &black = bom.wires[1];
        QCOMPARE(black.pieces, 3);
        QCOMPARE(black.lengthMm, 1105.0);           // 105 + 1000; w5 unrouted
        QCOMPARE(black.lengthWithWasteMm, 1160.25); // 1105 * 1.05
        QCOMPARE(black.piecesWithoutLength, 1);
    }

    // #8: every connector of a housing gets its accessories (wedgelock, TPA...), quantity
    // times; factory connectors (already built) and housings not in the library get none.
    void housingAccessories()
    {
        Harness h = bomSample();
        QVERIFY(h.connectors.size() >= 3);
        h.connectors[0].partNumber = u"DT06-2S"_s;
        h.connectors[1].partNumber = u"DT06-2S"_s;
        h.connectors[2].partNumber = u"NOT-IN-LIBRARY"_s;
        Library library = bomLibrary();
        ConnectorPart housing;
        housing.partNumber = u"DT06-2S"_s;
        housing.cavityLabels = {u"1"_s, u"2"_s};
        housing.accessories = {HousingAccessory{u"Wedgelock"_s, u"W2S"_s, 1}, HousingAccessory{u"TPA"_s, u"T1"_s, 2}};
        library.connectorParts.push_back(housing);
        Bom bom = buildBom(h, library);
        const PartLine *wedgelock = findPart(bom, PartCategory::Accessory, u"W2S"_s);
        QVERIFY(wedgelock);
        QCOMPARE(wedgelock->quantity, 2); // 1 x 2 connectors
        QCOMPARE(wedgelock->description, u"Wedgelock"_s);
        QCOMPARE(wedgelock->references, (QStringList{h.connectors[0].label, h.connectors[1].label}));
        const PartLine *tpa = findPart(bom, PartCategory::Accessory, u"T1"_s);
        QVERIFY(tpa);
        QCOMPARE(tpa->quantity, 4); // 2 x 2 connectors
        QCOMPARE(tpa->references, (QStringList{h.connectors[0].label, h.connectors[1].label}));
        const auto accessoryLines = std::count_if(bom.parts.begin(), bom.parts.end(),
                                                  [](const PartLine &p) { return p.category == PartCategory::Accessory; });
        QCOMPARE(accessoryLines, 2);
        // Listed right after boots, before terminals.
        QVERIFY(PartCategory::Boot < PartCategory::Accessory && PartCategory::Accessory < PartCategory::Terminal);

        h.connectors[1].factory = true;
        bom = buildBom(h, library);
        QCOMPARE(findPart(bom, PartCategory::Accessory, u"W2S"_s)->quantity, 1);
        QCOMPARE(findPart(bom, PartCategory::Accessory, u"T1"_s)->quantity, 2);
    }

    void boots()
    {
        // Two connectors with boot B1 (described in the library), one factory connector with
        // a boot (already fitted: not counted).
        Harness h = bomSample();
        QVERIFY(h.connectors.size() >= 2);
        h.connectors[0].bootPartNumber = u"B1"_s;
        h.connectors[1].bootPartNumber = u" B1 "_s;
        Library library = bomLibrary();
        BootPart boot;
        boot.partNumber = u"B1"_s;
        boot.description = u"Straight boot"_s;
        library.bootParts = {boot};
        Bom bom = buildBom(h, library);
        const PartLine *line = findPart(bom, PartCategory::Boot, u"B1"_s);
        QVERIFY(line);
        QCOMPARE(line->quantity, 2);
        QCOMPARE(line->description, u"Straight boot"_s);
        QCOMPARE(line->references, (QStringList{h.connectors[0].label, h.connectors[1].label}));
        h.connectors[1].factory = true;
        bom = buildBom(h, library);
        QCOMPARE(findPart(bom, PartCategory::Boot, u"B1"_s)->quantity, 1);
    }

    // New harnesses add no waste; a file that does not say keeps the 5 % it was made with.
    void wasteDefaults()
    {
        QCOMPARE(Settings{}.wasteFactorWirePercent, 0.0);
        QCOMPARE(Settings{}.wasteFactorSleevingPercent, 0.0);
        Harness h = bomSample();
        h.settings.wasteFactorWirePercent = 0;
        h.settings.wasteFactorSleevingPercent = 0;
        QCOMPARE(buildBom(h, bomLibrary()).wires[0].lengthWithWasteMm, 1270.0); // 810 + 460, nothing added
        QString error;
        io::ZipEntries entries = io::serializeHarness(h);
        auto read = io::deserializeHarness(entries, &error);
        QVERIFY2(read, qPrintable(error));
        QCOMPARE(read->settings.wasteFactorWirePercent, 0.0);
        QCOMPARE(read->settings.wasteFactorSleevingPercent, 0.0);
        QJsonObject root = QJsonDocument::fromJson(entries[u"harness.json"_s]).object();
        QJsonObject settings = root[u"settings"_s].toObject();
        settings.remove(u"wasteFactorWirePercent"_s);
        settings.remove(u"wasteFactorSleevingPercent"_s);
        root[u"settings"_s] = settings;
        entries[u"harness.json"_s] = QJsonDocument(root).toJson();
        read = io::deserializeHarness(entries, &error);
        QVERIFY2(read, qPrintable(error));
        QCOMPARE(read->settings.wasteFactorWirePercent, 5.0);
        QCOMPARE(read->settings.wasteFactorSleevingPercent, 5.0);
    }

    void wasteFactorFromSettings()
    {
        Harness h = bomSample();
        h.settings.wasteFactorWirePercent = 10;
        h.settings.wasteFactorSleevingPercent = 0;
        const Bom bom = buildBom(h, bomLibrary());
        QCOMPARE(bom.wires[0].lengthWithWasteMm, 1397.0); // 1270 * 1.10
        QCOMPARE(bom.sleeving[0].lengthWithWasteMm, 750.0);
    }

    void cutList()
    {
        const Bom bom = buildBom(bomSample(), bomLibrary());
        QCOMPARE(bom.cutList.size(), size_t(5));
        QCOMPARE(bom.cutList[0].cutMm, std::optional<double>(810.0));
        QCOMPARE(bom.cutList[0].endA, u"ECU : 1"_s);
        QCOMPARE(bom.cutList[0].endB, u"SENSOR : 1"_s);
        QVERIFY(bom.cutList[3].overridden);
        QCOMPARE(bom.cutList[3].cutMm, std::optional<double>(1000.0));
        QVERIFY(!bom.cutList[4].cutMm); // w5 not routed
    }

    // A branch without a length leaves its wires out of the totals, flagged, not short.
    void cutListWithoutSegmentLength()
    {
        Harness h = bomSample();
        h.layoutSegments[1].lengthMm = 0; // seg2: on w1 (red) and w4 (typed 1000)
        const Bom bom = buildBom(h, bomLibrary());
        QVERIFY(!bom.cutList[0].cutMm);
        QVERIFY(bom.cutList[0].segmentWithoutLength);
        QCOMPARE(bom.cutList[3].cutMm, std::optional<double>(1000.0));
        QVERIFY(!bom.cutList[4].segmentWithoutLength); // w5: not routed at all
        QCOMPARE(cutLineNote(bom.cutList[0], u"route"_s, u"length"_s, u"manual"_s), u"length"_s);
        QCOMPARE(cutLineNote(bom.cutList[4], u"route"_s, u"length"_s, u"manual"_s), u"route"_s);
        // Red is w1 + w2: only w2's 460 is known (1270 with w1's 810).
        QCOMPARE(bom.wires[0].lengthMm, 460.0);
        QCOMPARE(bom.wires[0].piecesWithoutLength, 1);
        QVERIFY(sectionToCsv(bom, CsvSection::CutList, Units::Millimeters).contains(u",,a branch has no length\r\n"_s));
    }

    void sleevingTotals()
    {
        const Bom bom = buildBom(bomSample(), bomLibrary());
        QCOMPARE(bom.sleeving.size(), size_t(3));
        QCOMPARE(bom.sleeving[0].sizeLabel, u"1/4 in"_s);
        QCOMPARE(bom.sleeving[0].pieces, 2);
        QCOMPARE(bom.sleeving[0].lengthMm, 750.0);          // 300 + 450
        QCOMPARE(bom.sleeving[0].lengthWithWasteMm, 787.5); // 750 * 1.05
        QCOMPARE(bom.sleeving[1].lengthWithWasteMm, 126.0); // 120 * 1.05
        QVERIFY(!bom.sleeving[2].known);                    // id not in the library
        QCOMPARE(bom.sleeving[2].lengthMm, 80.0);
    }

    // Splice covering (Phase 12, step 3): each splice covering is one piece of its part,
    // counted with the sleeving (same lines, pieces, length and waste), and listed per splice
    // for the cut list. Hand-worked on bomSample (S1 has w2 18 AWG and w3 20 AWG, estimated
    // ODs 2.18 and 1.93 mm): packing 0.3: D = sqrt((2.18^2 + 1.93^2) / 0.3) = 5.32 mm, 10 %
    // margin 5.85: hs (9.5 / 4.8) goes over and grips: Auto picks hs. seg3 already has 120 of
    // hs: hs = 3 pieces, 120 + 25.4 + 30 = 175.4 mm, with 5 % waste 184.17.
    void spliceCoverings()
    {
        Harness h = bomSample();
        h.settings.packingFactor = 0.3;
        h.splices[0].covering = SpliceCovering{SpliceCoveringKind::HeatShrink, {}, {}, 25.4, ShrinkPick::Either};
        Splice s2{u"sp2"_s, u"S2"_s, u"SPL-1"_s, {}};
        s2.covering = SpliceCovering{SpliceCoveringKind::HeatShrink, u"hs"_s, {}, 30.0, ShrinkPick::Either};
        Splice s3{u"sp3"_s, u"S3"_s, u"SPL-1"_s, {}};
        s3.covering = SpliceCovering{SpliceCoveringKind::Tape, {}, u"Vinyl tape"_s, 40.0, ShrinkPick::Either};
        Splice s4{u"sp4"_s, u"S4"_s, u"SPL-1"_s, {}}; // no wires: Auto finds nothing that grips
        s4.covering = SpliceCovering{SpliceCoveringKind::HeatShrink, {}, {}, 25.4, ShrinkPick::Either};
        Splice s5{u"sp5"_s, u"S5"_s, u"SPL-1"_s, {}}; // none: not listed
        h.splices.insert(h.splices.end(), {s2, s3, s4, s5});
        const Bom bom = buildBom(h, bomLibrary());

        auto line = [&](const QString &family) -> const SleevingLine * {
            for (const SleevingLine &s : bom.sleeving)
                if (s.family == family)
                    return &s;
            return nullptr;
        };
        const SleevingLine *shrink = line(u"Shrink"_s);
        QVERIFY(shrink);
        QCOMPARE(shrink->pieces, 3);
        QCOMPARE(shrink->lengthMm, 175.4);
        QVERIFY(std::abs(shrink->lengthWithWasteMm - 184.17) < 1e-9);
        QCOMPARE(shrink->splices, (QStringList{u"S1"_s, u"S2"_s}));
        // Text only: its own line, named as typed, not flagged.
        const SleevingLine *tape = line(u"Vinyl tape"_s);
        QVERIFY(tape && tape->known);
        QCOMPARE(tape->pieces, 1);
        QCOMPARE(tape->lengthMm, 40.0);
        QCOMPARE(tape->splices, QStringList{u"S3"_s});
        // Auto with nothing that fits: a flagged line, so it is not missed.
        const SleevingLine *none = line(u"Heat shrink (Auto: none fits)"_s);
        QVERIFY(none && !none->known);
        QCOMPARE(none->splices, QStringList{u"S4"_s});
        QCOMPARE(bom.flaggedCount(), buildBom(bomSample(), bomLibrary()).flaggedCount() + 1);

        // The cut list's Splice coverings, in splice order; S5 (none) left out.
        QCOMPARE(bom.spliceCoverings.size(), size_t(4));
        const SpliceCoveringLine &c1 = bom.spliceCoverings[0];
        QCOMPARE(c1.spliceLabel, u"S1"_s);
        QCOMPARE(c1.kind, SpliceCoveringKind::HeatShrink);
        QCOMPARE(c1.part, u"Shrink 3/8 in"_s);
        QVERIFY(c1.automatic && c1.resolved);
        QCOMPARE(c1.lengthMm, 25.4);
        QVERIFY(!bom.spliceCoverings[1].automatic);
        QCOMPARE(bom.spliceCoverings[2].part, u"Vinyl tape"_s);
        QVERIFY(!bom.spliceCoverings[3].resolved);

        // CSV: a Splice coverings section only when a splice has one (default CSV unchanged).
        const QString csv = bomToCsv(bom, Units::Millimeters);
        QVERIFY(csv.contains(u"Splice coverings"_s));
        QVERIFY(csv.contains(u"S3"_s) && csv.contains(u"Vinyl tape"_s));
        QVERIFY(!bomToCsv(buildBom(bomSample(), bomLibrary()), Units::Millimeters).contains(u"Splice coverings"_s));
    }

    // A splice with only factory wires is already in the vehicle: its covering is not cut or
    // bought, nor checked. With one wire to build landing on it, it is (S1: w2 and w3).
    void factorySpliceCoverings()
    {
        Harness h = bomSample();
        h.settings.packingFactor = 0.3; // hs grips, as in spliceCoverings()
        h.splices[0].covering = SpliceCovering{SpliceCoveringKind::HeatShrink, u"hs"_s, {}, 25.4, ShrinkPick::Either};
        h.splices[0].bodyLengthMm = 30.0; // longer than the 25.4 mm covering: a warning when built
        auto coveringProblems = [&] {
            int count = 0;
            for (const calc::Problem &p : calc::findProblems(h, bomLibrary()))
                count += p.kind == calc::Problem::Kind::SpliceCoveringFit;
            return count;
        };
        for (Wire &w : h.wires)
            w.factory = w.id == u"w2"_s;
        QCOMPARE(buildBom(h, bomLibrary()).spliceCoverings.size(), size_t(1));
        QCOMPARE(coveringProblems(), 1);
        for (Wire &w : h.wires)
            w.factory = w.id == u"w2"_s || w.id == u"w3"_s;
        const Bom bom = buildBom(h, bomLibrary());
        QCOMPARE(bom.spliceCoverings.size(), size_t(0));
        for (const SleevingLine &s : bom.sleeving)
            QCOMPARE(s.splices, QStringList());
        QCOMPARE(coveringProblems(), 0);
    }

    // One sleeve runs on through a splice or a bend (a point with only those two segments):
    // one piece. Branch points with three or more segments and connectors end a piece.
    void sleevingRunsThroughSplicesAndBends()
    {
        Harness h = bomSample();
        auto sleevingOf = [](const Bom &bom, const QString &id) {
            for (const SleevingLine &line : bom.sleeving)
                if (line.sleevingId == id)
                    return line;
            return SleevingLine{};
        };
        // seg3 (n2 - splice n4, 120) and seg4 (n4 - flying lead n5, 80), both PET 1/4: the
        // splice has only those two segments, one piece of 200. seg1 and seg2 (PET 1/4 too)
        // meet at branch n2 with seg3, three segments: pieces of their own. 4 segments, 3 pieces.
        h.layoutSegments[2].sleevingId = u"pet-6"_s;
        h.layoutSegments[3].sleevingId = u"pet-6"_s;
        Bom bom = buildBom(h, bomLibrary());
        QCOMPARE(bom.sleeving.size(), size_t(1));
        QCOMPARE(sleevingOf(bom, u"pet-6"_s).pieces, 3);
        QCOMPARE(sleevingOf(bom, u"pet-6"_s).lengthMm, 950.0); // 300 + 450 + 120 + 80

        // seg4 in other sleeving: two pieces of 1/4 at the splice.
        h.layoutSegments[3].sleevingId = u"hs"_s;
        bom = buildBom(h, bomLibrary());
        QCOMPARE(sleevingOf(bom, u"pet-6"_s).pieces, 3);
        QCOMPARE(sleevingOf(bom, u"hs"_s).pieces, 1);

        // A bend: branch n6 with two segments splits seg2 (n2 --200-- n6 --250-- n3), same
        // sleeving: still one piece from n2 to the sensor.
        h.layoutSegments[3].sleevingId = u"pet-6"_s;
        h.layoutNodes.push_back(node(u"n6"_s, LayoutNodeType::Branch, {}));
        h.layoutSegments[1] = segment(u"seg2"_s, u"n2"_s, u"n6"_s, 200);
        h.layoutSegments[1].sleevingId = u"pet-6"_s;
        h.layoutSegments.push_back(segment(u"seg5"_s, u"n6"_s, u"n3"_s, 250));
        h.layoutSegments.back().sleevingId = u"pet-6"_s;
        bom = buildBom(h, bomLibrary());
        QCOMPARE(sleevingOf(bom, u"pet-6"_s).pieces, 3); // seg1; seg2 + seg5; seg3 + seg4
        QCOMPARE(sleevingOf(bom, u"pet-6"_s).lengthMm, 950.0);

        // An inline connector (two segments at a connector node) ends a piece: the sensor
        // gets a segment on to the lamp, same sleeving.
        h.layoutNodes.push_back(node(u"n7"_s, LayoutNodeType::Connector, u"lamp"_s));
        h.layoutSegments.push_back(segment(u"seg6"_s, u"n3"_s, u"n7"_s, 50));
        h.layoutSegments.back().sleevingId = u"pet-6"_s;
        bom = buildBom(h, bomLibrary());
        QCOMPARE(sleevingOf(bom, u"pet-6"_s).pieces, 4);
        QCOMPARE(sleevingOf(bom, u"pet-6"_s).lengthMm, 1000.0);

        // A segment without sleeving between two with it: separate pieces.
        h.layoutSegments[1].sleevingId.clear(); // seg2
        bom = buildBom(h, bomLibrary());
        QCOMPARE(sleevingOf(bom, u"pet-6"_s).pieces, 4); // seg1; seg5; seg3 + seg4; seg6
        QCOMPARE(sleevingOf(bom, u"pet-6"_s).lengthMm, 800.0);
    }

    void protectionLayers()
    {
        // seg1 (300 mm, PET 1/4) gets two layers: shrink over the last 100 mm from its B end,
        // and PET 1/4 cut to 320 mm by hand. A layer without sleeving adds nothing.
        Harness h = bomSample();
        LayoutSegment &seg = h.layoutSegments[0];
        ProtectionLayer shrink;
        shrink.id = u"l1"_s;
        shrink.sleevingId = u"hs"_s;
        shrink.fromNodeB = true;
        shrink.lengthMm = 100;
        ProtectionLayer braid;
        braid.id = u"l2"_s;
        braid.sleevingId = u"pet-6"_s;
        braid.cutLengthMm = 320;
        braid.cutLengthReason = u"overlap"_s;
        ProtectionLayer unchosen;
        unchosen.id = u"l3"_s;
        seg.protectionLayers = {shrink, braid, unchosen};
        const Bom bom = buildBom(h, bomLibrary());
        QCOMPARE(bom.sleeving.size(), size_t(3));
        QCOMPARE(bom.sleeving[0].pieces, 3);
        QCOMPARE(bom.sleeving[0].lengthMm, 1070.0); // 300 + 450 + 320
        QCOMPARE(bom.sleeving[0].manualCuts.size(), size_t(1));
        QCOMPARE(bom.sleeving[0].manualCuts[0].lengthMm, 320.0);
        QCOMPARE(bom.sleeving[0].manualCuts[0].reason, u"overlap"_s);
        QCOMPARE(bom.sleeving[0].manualCuts[0].segmentLabel, seg.label);
        QCOMPARE(bom.sleeving[1].pieces, 2);
        QCOMPARE(bom.sleeving[1].lengthMm, 220.0); // 120 + 100
        QVERIFY(bom.sleeving[1].manualCuts.empty());
    }

    void parts()
    {
        const Bom bom = buildBom(bomSample(), bomLibrary());
        QCOMPARE(findPart(bom, PartCategory::Connector, u"ECU-PN"_s)->quantity, 1);
        QCOMPARE(findPart(bom, PartCategory::Connector, u"ECU-PN"_s)->description, u"ECU header"_s);
        const PartLine *noPn = findPart(bom, PartCategory::Connector, {});
        QCOMPARE(noPn->quantity, 2);
        QCOMPARE(noPn->references, (QStringList{u"SENSOR"_s, u"LAMP"_s}));
        // Terminals: T-1 on ecu1-3, T-2 on sensor1-2, ring RING-6 on w3; missing on ecu4, lamp1.
        QCOMPARE(findPart(bom, PartCategory::Terminal, u"T-1"_s)->quantity, 3);
        QCOMPARE(findPart(bom, PartCategory::Terminal, u"T-2"_s)->quantity, 2);
        QCOMPARE(findPart(bom, PartCategory::Terminal, u"RING-6"_s)->quantity, 1);
        QCOMPARE(findPart(bom, PartCategory::Terminal, {})->quantity, 2);
        QCOMPARE(findPart(bom, PartCategory::Terminal, {})->references, (QStringList{u"ECU : 4"_s, u"LAMP : 1"_s}));
        QCOMPARE(findPart(bom, PartCategory::Seal, u"S-1"_s)->quantity, 2);
        // ecu5 is a cavity plug (no seal): counted from its plug part number.
        QCOMPARE(findPart(bom, PartCategory::CavityPlug, u"PLUG-1"_s)->quantity, 1);
        QCOMPARE(findPart(bom, PartCategory::Splice, u"SPL-1"_s)->quantity, 1);
        // Order: category, then part number, "(no part number)" last.
        QCOMPARE(bom.parts.front().category, PartCategory::Connector);
        QCOMPARE(bom.parts.front().partNumber, u"ECU-PN"_s);
        QVERIFY(bom.parts[1].partNumber.isEmpty());
    }

    // #40: a part in many cavities is listed by connector, three or more pins in a row as a range.
    void usedAtByConnector()
    {
        Harness h;
        for (const auto &[label, count] : {std::pair{u"Panametrics"_s, 12}, std::pair{u"Marzel-Vane"_s, 29}}) {
            Connector c;
            c.id = c.label = label;
            for (int i = 1; i <= count; ++i) {
                Pin p;
                p.id = p.label = QString::number(i);
                p.terminalPartNumber = u"T-1"_s;
                c.pins.push_back(p);
            }
            h.connectors.push_back(c);
        }
        h.connectors[1].pins[6].terminalPartNumber = u"T-2"_s; // pin 7 breaks the row 5-8
        auto wireTo = [&](const QString &connector, int pin) {
            Wire w;
            w.id = connector + QString::number(pin);
            w.endA = PinRef{connector, QString::number(pin)};
            w.endB = FreeEndRef{u"f"_s};
            h.wires.push_back(w);
        };
        FreeEnd f;
        f.id = u"f"_s;
        h.freeEnds = {f};
        for (int i = 1; i <= 12; ++i)
            wireTo(u"Panametrics"_s, i);
        for (int i : {28, 5, 6, 7, 8, 9, 10, 21, 22}) // in any order
            wireTo(u"Marzel-Vane"_s, i);
        const Bom bom = buildBom(h, Library{});
        const PartLine *t1 = findPart(bom, PartCategory::Terminal, u"T-1"_s);
        QCOMPARE(t1->quantity, 20); // 12 + 8
        QCOMPARE(t1->references, (QStringList{u"Panametrics : 1-12"_s, u"Marzel-Vane : 5, 6, 8-10, 21, 22, 28"_s}));
        QCOMPARE(findPart(bom, PartCategory::Terminal, u"T-2"_s)->references, QStringList{u"Marzel-Vane : 7"_s});
        QVERIFY(bomToCsv(bom, Units::Inches).contains(u"Panametrics : 1-12; Marzel-Vane : 5, 6, 8-10, 21, 22, 28"_s));
    }

    // #16 (Phase 12 step 3a): a pre-made part is one BOM line (category Pre-made, listed
    // first), quantity = parts placed (instances); what it contains is not counted again: its
    // housing, the terminals and seals at its crimped ends, its wires. Hand-worked on
    // bomSample(): SENSOR is pigtail PT-1 (leads w1 ECU1-SENSOR1, w4 ECU3-SENSOR2, crimped at
    // SENSOR, bare at ECU); w5 (ECU4-LAMP1) and w2 (ECU2-S1) are patch cords PC-1, w5 crimped
    // both ends, w2 at ECU 2 only.
    void premadeParts()
    {
        Harness h = bomSample();
        Library library = bomLibrary();
        ConnectorPart housing;
        housing.partNumber = u"DT06-2S"_s;
        housing.cavityLabels = {u"1"_s, u"2"_s};
        housing.accessories = {HousingAccessory{u"Wedgelock"_s, u"W2S"_s, 1}};
        library.connectorParts.push_back(housing);
        Connector &sensor = h.connectors[1];
        sensor.partNumber = u"DT06-2S"_s;
        sensor.premade = PremadeTag{u"PT-1"_s, u"i1"_s};
        auto tag = [&](const QString &id, const QString &pn, const QString &instance, std::optional<QString> a,
                       std::optional<QString> b) {
            for (Wire &w : h.wires)
                if (w.id == id) {
                    w.premade = PremadeTag{pn, instance};
                    w.crimpA = a;
                    w.crimpB = b;
                }
        };
        tag(u"w1"_s, u"PT-1"_s, u"i1"_s, std::nullopt, u""_s);
        tag(u"w4"_s, u"PT-1"_s, u"i1"_s, std::nullopt, u""_s);
        tag(u"w5"_s, u"PC-1"_s, u"i2"_s, u"T-9"_s, u""_s);
        tag(u"w2"_s, u"PC-1"_s, u"i3"_s, u""_s, std::nullopt);
        Bom bom = buildBom(h, library);

        const PartLine *pigtail = findPart(bom, PartCategory::Premade, u"PT-1"_s);
        QVERIFY(pigtail);
        QCOMPARE(pigtail->quantity, 1);
        QCOMPARE(pigtail->references, QStringList{u"SENSOR"_s});
        QCOMPARE(findPart(bom, PartCategory::Premade, u"PC-1"_s)->quantity, 2); // two instances
        QCOMPARE(bom.parts.front().category, PartCategory::Premade);
        // SENSOR's housing is in PT-1; ECU and LAMP still count.
        QVERIFY(!findPart(bom, PartCategory::Connector, u"DT06-2S"_s));
        QCOMPARE(findPart(bom, PartCategory::Connector, {})->references, QStringList{u"LAMP"_s});
        // Terminals: SENSOR 1, 2 crimped (T-2 none); ECU 2 crimped (PC-1); ECU 4 and LAMP 1
        // crimped (PC-1): no "(no part number)" terminals left. ECU 1, 3 bare: T-1 x2.
        QVERIFY(!findPart(bom, PartCategory::Terminal, u"T-2"_s));
        QVERIFY(!findPart(bom, PartCategory::Terminal, {}));
        QCOMPARE(findPart(bom, PartCategory::Terminal, u"T-1"_s)->quantity, 2);
        QCOMPARE(findPart(bom, PartCategory::Seal, u"S-1"_s)->references, QStringList{u"ECU : 1"_s}); // ECU 2 crimped
        // Not in the part: the plug, the splice (w2's bare end), the ring on w3.
        QCOMPARE(findPart(bom, PartCategory::CavityPlug, u"PLUG-1"_s)->quantity, 1);
        QCOMPARE(findPart(bom, PartCategory::Splice, u"SPL-1"_s)->quantity, 1);
        QCOMPARE(findPart(bom, PartCategory::Terminal, u"RING-6"_s)->quantity, 1);
        // D12-4: the housing's wedgelock counts, unless the part includes it.
        QCOMPARE(findPart(bom, PartCategory::Accessory, u"W2S"_s)->references, QStringList{u"SENSOR"_s});
        // Wires: only w3 is bought by the metre (red w2 and black w1, w4, w5 come pre-made).
        QCOMPARE(bom.wires.size(), size_t(1));
        QCOMPARE(bom.wires[0].pieces, 1);
        // The CSV names the category.
        QVERIFY(bomToCsv(bom, h.info.units).contains(u"Pre-made"_s));

        sensor.premade.includes.accessories = true;
        bom = buildBom(h, library);
        QVERIFY(!findPart(bom, PartCategory::Accessory, u"W2S"_s));
        // Untagged, everything counts as before.
        QCOMPARE(buildBom(bomSample(), library).parts.front().category, PartCategory::Connector);
    }

    // #16: a pre-made part on the car already (factory), and pins where not every wire end
    // comes crimped. SENSOR is pigtail PT-1 with leads w1 and w4; w3's eyelet RING-6 is on a
    // patch cord PC-1 (S1 bare, eyelet crimped).
    void premadeEndsAndFactory()
    {
        Harness h = bomSample();
        Connector &sensor = h.connectors[1];
        sensor.premade = PremadeTag{u"PT-1"_s, u"i1"_s};
        for (Wire &w : h.wires) {
            if (w.id == u"w1"_s || w.id == u"w4"_s) {
                w.premade = PremadeTag{u"PT-1"_s, u"i1"_s};
                w.crimpB = u""_s;
            } else if (w.id == u"w3"_s) {
                w.premade = PremadeTag{u"PC-1"_s, u"i2"_s};
                w.crimpB = u"RING-6"_s;
            }
        }
        Bom bom = buildBom(h, bomLibrary());
        QCOMPARE(findPart(bom, PartCategory::Premade, u"PT-1"_s)->quantity, 1);
        QCOMPARE(findPart(bom, PartCategory::Premade, u"PC-1"_s)->quantity, 1);
        QVERIFY(!findPart(bom, PartCategory::Terminal, u"RING-6"_s)); // on the cord already
        QVERIFY(!findPart(bom, PartCategory::Terminal, u"T-2"_s));    // SENSOR 1, 2 (T-2) crimped

        // A shop-built wire doubled into SENSOR 1 needs its own terminal there (one: T-2 or
        // no number, whatever SENSOR 1 has).
        const QString pn1 = sensor.pins[0].terminalPartNumber;
        const auto count = [&](const Bom &b) {
            const PartLine *line = findPart(b, PartCategory::Terminal, pn1);
            return line ? line->quantity : 0;
        };
        const int before = count(bom);
        Harness doubled = h;
        doubled.wires.push_back(wire(u"w9"_s, PinRef{u"sensor"_s, u"sensor1"_s}, SpliceRef{u"sp"_s}));
        QCOMPARE(count(buildBom(doubled, bomLibrary())), before + 1);

        // Crimped ends without a pre-made tag mean nothing: the terminal is bought.
        Harness untagged = h;
        for (Wire &w : untagged.wires)
            if (w.id == u"w3"_s)
                w.premade = {};
        QCOMPARE(findPart(buildBom(untagged, bomLibrary()), PartCategory::Terminal, u"RING-6"_s)->quantity, 1);

        // On the car already: neither the pigtail nor the cord is bought.
        for (Wire &w : h.wires)
            w.factory = w.premade.isSet();
        sensor.factory = true;
        bom = buildBom(h, bomLibrary());
        QVERIFY(!findPart(bom, PartCategory::Premade, u"PT-1"_s));
        QVERIFY(!findPart(bom, PartCategory::Premade, u"PC-1"_s));
    }

    // #16 Included parts checklist (design note 2026-12-22, PM (a)): each group ticked on a
    // placed pigtail is left off the BOM for that copy; everything unticked counts as for any
    // connector. SENSOR (pigtail PT-1, leads w1 and w4 crimped at SENSOR 1 and 2) gets seals
    // S-2 on both cavities, a third cavity with plug PLUG-2 (+ seal S-3), boot BOOT-1,
    // backshell BS-1, strain relief TIE-1 and the housing's wedgelock W2S.
    void premadeIncludedParts()
    {
        Harness h = bomSample();
        Library library = bomLibrary();
        ConnectorPart housing;
        housing.partNumber = u"DT06-3S"_s;
        housing.cavityLabels = {u"1"_s, u"2"_s, u"3"_s};
        housing.accessories = {HousingAccessory{u"Wedgelock"_s, u"W3S"_s, 1}};
        library.connectorParts.push_back(housing);
        Connector &sensor = h.connectors[1];
        sensor.partNumber = u"DT06-3S"_s;
        sensor.premade = PremadeTag{u"PT-1"_s, u"i1"_s};
        for (Pin &p : sensor.pins)
            p.sealPartNumber = u"S-2"_s;
        sensor.pins.push_back(Pin{u"sen3"_s, u"3"_s, {}, {}, {}, true, u"PLUG-2"_s, {}, {}});
        sensor.pins.back().sealPartNumber = u"S-3"_s;
        sensor.bootPartNumber = u"BOOT-1"_s;
        sensor.backshellPartNumber = u"BS-1"_s;
        sensor.strainReliefPartNumber = u"TIE-1"_s;
        for (Wire &w : h.wires)
            if (w.id == u"w1"_s || w.id == u"w4"_s) {
                w.premade = PremadeTag{u"PT-1"_s, u"i1"_s};
                w.crimpB = u""_s; // crimped at SENSOR, bare at ECU
            }
        auto has = [&](const Bom &bom, PartCategory category, const QString &pn) {
            const PartLine *line = findPart(bom, category, pn);
            return line ? line->quantity : 0;
        };
        // Defaults (Housing + Seals): as v0.1.3 counted until now.
        QCOMPARE(sensor.premade.includes, PremadeIncludes{});
        Bom bom = buildBom(h, library);
        QCOMPARE(has(bom, PartCategory::Connector, u"DT06-3S"_s), 0);
        QCOMPARE(has(bom, PartCategory::Seal, u"S-2"_s), 0);
        QCOMPARE(has(bom, PartCategory::CavityPlug, u"PLUG-2"_s), 1);
        QCOMPARE(has(bom, PartCategory::Seal, u"S-3"_s), 1);
        QCOMPARE(has(bom, PartCategory::Accessory, u"W3S"_s), 1);
        QCOMPARE(has(bom, PartCategory::Boot, u"BOOT-1"_s), 1);
        QCOMPARE(has(bom, PartCategory::Backshell, u"BS-1"_s), 1);
        QCOMPARE(has(bom, PartCategory::Tie, u"TIE-1"_s), 1);

        // Everything ticked: only the strain relief is left (not part of the housing).
        sensor.premade.includes = PremadeIncludes{true, true, true, true, true};
        bom = buildBom(h, library);
        for (auto [category, pn] : {std::pair{PartCategory::Connector, u"DT06-3S"_s},
                                    std::pair{PartCategory::Seal, u"S-2"_s},
                                    std::pair{PartCategory::CavityPlug, u"PLUG-2"_s},
                                    std::pair{PartCategory::Seal, u"S-3"_s},
                                    std::pair{PartCategory::Accessory, u"W3S"_s},
                                    std::pair{PartCategory::Boot, u"BOOT-1"_s},
                                    std::pair{PartCategory::Backshell, u"BS-1"_s}})
            QVERIFY2(has(bom, category, pn) == 0, qPrintable(pn));
        QCOMPARE(has(bom, PartCategory::Tie, u"TIE-1"_s), 1);

        // Nothing ticked: the housing and the seals at the crimped cavities count too.
        sensor.premade.includes = PremadeIncludes{false, false, false, false, false};
        bom = buildBom(h, library);
        QCOMPARE(findPart(bom, PartCategory::Connector, u"DT06-3S"_s)->references, QStringList{u"SENSOR"_s});
        QCOMPARE(findPart(bom, PartCategory::Seal, u"S-2"_s)->references,
                 QStringList{u"SENSOR : 1, 2"_s});
        // The contacts still come crimped (they are per end, not on the checklist).
        QVERIFY(!findPart(bom, PartCategory::Terminal, u"T-2"_s));
        QCOMPARE(has(bom, PartCategory::Premade, u"PT-1"_s), 1);
    }

    // #16 (Phase 12 step 3b, D12-5 a): supplied (pre-made) wires leave the cut list for a
    // Supplied list: part number, supplied length, and "trim to" (the cut length the route
    // needs, without the supplied length) for a wire with a bare end. Hand-worked on
    // bomSample: w1 ECU1-SENSOR1 routed seg1+seg2 = 750, ends 10+10, loop 5% -> 808.5,
    // rounded up to 5 -> 810. w4 has a manual 1000 (it is crimped both ends: no trim).
    void suppliedWires()
    {
        Harness h = bomSample();
        for (Wire &w : h.wires) {
            if (w.id == u"w1"_s) { // pigtail lead: crimped at SENSOR, bare at ECU
                w.premade = PremadeTag{u"PT-1"_s, u"i1"_s};
                w.crimpB = u""_s;
                w.lengthOverrideMm = 1200.0;
            }
            if (w.id == u"w4"_s) { // patch cord, both ends crimped
                w.premade = PremadeTag{u"PC-1"_s, u"i2"_s};
                w.crimpA = u""_s;
                w.crimpB = u""_s;
            }
        }
        const Bom bom = buildBom(h, bomLibrary());
        QCOMPARE(bom.cutList.size(), size_t(3)); // w2, w3, w5 are cut
        for (const CutLine &c : bom.cutList)
            QVERIFY(c.wireId != u"w1"_s && c.wireId != u"w4"_s);
        QCOMPARE(bom.supplied.size(), size_t(2));
        const SuppliedLine &lead = bom.supplied[0];
        QCOMPARE(lead.wireId, u"w1"_s);
        QCOMPARE(lead.partNumber, u"PT-1"_s);
        QCOMPARE(lead.suppliedMm, std::optional<double>(1200.0));
        QCOMPARE(lead.trimToMm, std::optional<double>(810.0));
        QCOMPARE(lead.endA, u"ECU : 1"_s);
        const SuppliedLine &cord = bom.supplied[1];
        QCOMPARE(cord.partNumber, u"PC-1"_s);
        QCOMPARE(cord.suppliedMm, std::optional<double>(1000.0));
        QCOMPARE(cord.trimToMm, std::nullopt); // fixed length: nothing to trim
        // CSV: a Supplied section, only when there are supplied wires (default CSV unchanged).
        const QString csv = bomToCsv(bom, Units::Millimeters);
        QVERIFY(csv.contains(u"Supplied (pre-made)"_s));
        QVERIFY(csv.contains(u"PT-1"_s));
        QVERIFY(csv.contains(u"1200"_s) && csv.contains(u"810"_s));
        QVERIFY(!bomToCsv(buildBom(bomSample(), bomLibrary()), Units::Millimeters).contains(u"Supplied"_s));
        QVERIFY(!lead.trimSet);
        QCOMPARE(lead.trimNeededMm, std::optional<double>(810.0));
    }

    // #16 Trim to per lead (Dale, 2026-12-22): a typed Trim to on a placed lead with a bare
    // end replaces the calculated one (staggered splices, long OEM leads); the calculated
    // length is kept for the length check. A cord crimped at both ends has nothing to trim.
    void suppliedTrimTo()
    {
        Harness h = bomSample();
        for (Wire &w : h.wires) {
            if (w.id == u"w1"_s) { // bare at ECU, calculated 810
                w.premade = PremadeTag{u"PT-1"_s, u"i1"_s};
                w.crimpB = u""_s;
                w.lengthOverrideMm = 1200.0;
                w.trimToMm = 950.0;
            }
            if (w.id == u"w4"_s) { // crimped both ends: a typed Trim to is ignored
                w.premade = PremadeTag{u"PC-1"_s, u"i2"_s};
                w.crimpA = u""_s;
                w.crimpB = u""_s;
                w.trimToMm = 500.0;
            }
        }
        const Bom bom = buildBom(h, bomLibrary());
        QCOMPARE(bom.supplied.size(), size_t(2));
        QCOMPARE(bom.supplied[0].trimToMm, std::optional<double>(950.0));
        QVERIFY(bom.supplied[0].trimSet);
        QCOMPARE(bom.supplied[0].trimNeededMm, std::optional<double>(810.0));
        QCOMPARE(bom.supplied[1].trimToMm, std::nullopt);
        QVERIFY(!bom.supplied[1].trimSet);
        QVERIFY(bomToCsv(bom, Units::Millimeters).contains(u"950"_s));
        // An untagged wire's trimTo means nothing: it is cut to its own length.
        Harness plain = bomSample();
        plain.wires[0].trimToMm = 500.0;
        QCOMPARE(buildBom(plain, bomLibrary()).cutList.front().cutMm,
                 buildBom(bomSample(), bomLibrary()).cutList.front().cutMm);
    }

    void factoryItemsAreNotCounted()
    {
        // An add-on to a factory harness: SENSOR is a factory connector; w1, w2 and w3 are
        // factory wires, so splice S1 and the ring terminal (only factory wires) exist too.
        // w4 (ECU 3 to SENSOR 2, override 1000 mm) and w5 (ECU 4 to LAMP, unrouted) are built.
        Harness h = bomSample();
        h.connectors[1].factory = true;
        for (Wire &w : h.wires)
            w.factory = w.id == u"w1"_s || w.id == u"w2"_s || w.id == u"w3"_s;
        h.freeEnds.push_back(FreeEnd{u"cut"_s, FreeEndKind::Cut, {}, u"X-1"_s, {}});
        const Bom bom = buildBom(h, bomLibrary());

        QCOMPARE(bom.cutList.size(), size_t(2));
        QCOMPARE(bom.cutList[0].wireId, u"w4"_s);
        QCOMPARE(bom.cutList[1].wireId, u"w5"_s);
        QCOMPARE(bom.wires.size(), size_t(1)); // the red group (w1, w2) is all factory
        QCOMPARE(bom.wires[0].pieces, 2);
        QCOMPARE(bom.wires[0].lengthMm, 1000.0); // w4's override; w5 unrouted
        QCOMPARE(bom.wires[0].piecesWithoutLength, 1);

        QCOMPARE(findPart(bom, PartCategory::Connector, u"ECU-PN"_s)->quantity, 1);
        QCOMPARE(findPart(bom, PartCategory::Connector, {})->references, (QStringList{u"LAMP"_s}));
        // Terminals only where a built wire lands: ecu3 (T-1), SENSOR pin 2 (T-2, in the
        // factory housing), and ecu4, lamp1 without a part number.
        QCOMPARE(findPart(bom, PartCategory::Terminal, u"T-1"_s)->quantity, 1);
        QCOMPARE(findPart(bom, PartCategory::Terminal, u"T-2"_s)->references, (QStringList{u"SENSOR : 2"_s}));
        QCOMPARE(findPart(bom, PartCategory::Terminal, {})->quantity, 2);
        QVERIFY(!findPart(bom, PartCategory::Terminal, u"RING-6"_s)); // only w3, a factory wire
        QVERIFY(!findPart(bom, PartCategory::Terminal, u"X-1"_s));    // cut ends never count
        QVERIFY(!findPart(bom, PartCategory::Seal, u"S-1"_s));        // ecu1, ecu2: factory wires
        QCOMPARE(findPart(bom, PartCategory::CavityPlug, u"PLUG-1"_s)->quantity, 1);
        QVERIFY(!findPart(bom, PartCategory::Splice, u"SPL-1"_s));
    }

    void factorySleevingOnlyWhenAddedByTheBuild()
    {
        // Factory wires w1, w2, w3 as in factoryItemsAreNotCounted. w4 (built) runs seg1 and
        // seg2, so those count. seg3 carries only w2 and w3, seg4 only w3: factory-only, so
        // their sleeving (seg3 "hs" 120, seg4 "missing" 80) is the factory harness's own.
        Harness h = bomSample();
        h.connectors[1].factory = true;
        for (Wire &w : h.wires)
            w.factory = w.id == u"w1"_s || w.id == u"w2"_s || w.id == u"w3"_s;
        LayoutAccessory tie;
        tie.id = u"t1"_s;
        tie.kind = AccessoryKind::Tie;
        tie.segmentId = u"seg3"_s;
        tie.partNumber = u"TIE-1"_s;
        h.accessories.push_back(tie);
        Bom bom = buildBom(h, bomLibrary());
        QCOMPARE(bom.sleeving.size(), size_t(1));
        QCOMPARE(bom.sleeving[0].sleevingId, u"pet-6"_s);
        QCOMPARE(bom.sleeving[0].lengthMm, 750.0); // seg1 300 + seg2 450
        // A tie the user placed on the factory loom always counts.
        QCOMPARE(findPart(bom, PartCategory::Tie, u"TIE-1"_s)->quantity, 1);

        // Sleeving added over the factory loom by this build: seg3's 120 mm shrink counts,
        // 120 * 1.05 = 126 with waste.
        h.layoutSegments[2].addOnSleeving = true;
        bom = buildBom(h, bomLibrary());
        QCOMPARE(bom.sleeving.size(), size_t(2));
        QCOMPARE(bom.sleeving[1].sleevingId, u"hs"_s);
        QCOMPARE(bom.sleeving[1].lengthMm, 120.0);
        QCOMPARE(bom.sleeving[1].lengthWithWasteMm, 126.0);
    }

    void labelsAndTies()
    {
        Harness h = bomSample();
        auto add = [&](const QString &id, AccessoryKind kind, const QString &segment, const QString &text,
                       const QString &partNumber, const QString &cover, double coverMm) {
            LayoutAccessory a;
            a.id = id;
            a.kind = kind;
            a.segmentId = segment;
            a.text = text;
            a.partNumber = partNumber;
            a.coverSleevingId = cover;
            a.coverLengthMm = coverMm;
            h.accessories.push_back(a);
        };
        add(u"a1"_s, AccessoryKind::Label, u"seg1"_s, u"ECU"_s, u"LBL-1"_s, u"hs"_s, 40);
        add(u"a2"_s, AccessoryKind::Label, u"seg2"_s, u"SENSOR"_s, u"LBL-1"_s, u"hs"_s, 40);
        add(u"a3"_s, AccessoryKind::Label, u"seg2"_s, u"LOGO"_s, u"LBL-2"_s, {}, 0); // no cover
        add(u"a4"_s, AccessoryKind::Tie, u"seg3"_s, {}, u"TIE-1"_s, u"pet-6"_s, 99); // ties have no cover
        const Bom bom = buildBom(h, bomLibrary());
        // Shrink "hs": seg3 120 + two covers 40 + 40 = 200 mm in 3 pieces; with waste 210.
        QCOMPARE(bom.sleeving[1].sleevingId, u"hs"_s);
        QCOMPARE(bom.sleeving[1].pieces, 3);
        QCOMPARE(bom.sleeving[1].lengthMm, 200.0);
        QCOMPARE(bom.sleeving[1].lengthWithWasteMm, 210.0);
        // PET is unchanged by the tie: 2 pieces, 750 mm.
        QCOMPARE(bom.sleeving[0].pieces, 2);
        QCOMPARE(bom.sleeving[0].lengthMm, 750.0);
        QCOMPARE(findPart(bom, PartCategory::Label, u"LBL-1"_s)->quantity, 2);
        QCOMPARE(findPart(bom, PartCategory::Label, u"LBL-1"_s)->references, (QStringList{u"ECU"_s, u"SENSOR"_s}));
        QCOMPARE(findPart(bom, PartCategory::Label, u"LBL-2"_s)->quantity, 1);
        QCOMPARE(findPart(bom, PartCategory::Tie, u"TIE-1"_s)->quantity, 1);
        // Labels and ties come after the other parts.
        QCOMPARE(bom.parts.back().category, PartCategory::Tie);

        // A backshell and its strain relief tie on the ECU; the tie joins the layout ties.
        h.connectors[0].backshellPartNumber = u"BS-1"_s;
        h.connectors[0].strainReliefPartNumber = u"TIE-1"_s;
        const Bom withBackshell = buildBom(h, bomLibrary());
        QCOMPARE(findPart(withBackshell, PartCategory::Backshell, u"BS-1"_s)->quantity, 1);
        QCOMPARE(findPart(withBackshell, PartCategory::Backshell, u"BS-1"_s)->references, QStringList{u"ECU"_s});
        QCOMPARE(findPart(withBackshell, PartCategory::Tie, u"TIE-1"_s)->quantity, 2);
        // Backshells right after the connectors.
        QCOMPARE(withBackshell.parts[2].category, PartCategory::Backshell);
    }

    // A bought cable (#34): its conductors leave the wire lines, and the cut list and the cable
    // lines both have one piece that reaches the ends of the longest conductor.
    void boughtCable()
    {
        Harness h = bomSample();
        Cable cb = cable(u"cb"_s, u"CAN"_s, {u"w1"_s, u"w2"_s});
        cb.source = CableSource::Bought;
        cb.partNumber = u"CBL-2"_s;
        h.cables = {cb};
        const Bom bom = buildBom(h, bomLibrary());
        // RED/WHT was w1 + w2 only: gone. BLK keeps w3 + w4 + w5.
        QCOMPARE(bom.wires.size(), size_t(1));
        QCOMPARE(bom.wires[0].baseColor, u"BLK"_s);
        QCOMPARE(bom.cutList.size(), size_t(4)); // w1 + w2, w3, w4, w5
        const CutLine &cut = bom.cutList[0];
        QCOMPARE(cut.cables, QStringList{u"CAN"_s});
        QVERIFY(!cut.shield);
        QCOMPARE(cut.wireId, u"w1"_s);
        QCOMPARE(cut.wireTypeName, u"CBL-2"_s);
        QCOMPARE(cut.endA, u"ECU : 1, 2"_s);
        QCOMPARE(cut.endB, u"SENSOR : 1; S1"_s);
        QCOMPARE(cut.baseColor, u"RED/WHT, red/WHT"_s);
        QCOMPARE(cut.cutMm, std::optional(810.0)); // w1; w2 needs 460
        QCOMPARE(cut.conductors.size(), size_t(2));
        h.wires[1].circuitId = u"C002"_s;
        QCOMPARE(cableCutNotes(buildBom(h, bomLibrary()).cutList[0], Units::Millimeters), QStringList{u"trim C002 to 460 mm"_s});
        // The piece is ordered as it is cut: 810 mm, with 5 % waste 850.5.
        QCOMPARE(bom.cables.size(), size_t(1));
        const CableLine &line = bom.cables[0];
        QCOMPARE(line.kind, CableLine::Kind::Cable);
        QCOMPARE(line.partNumber, u"CBL-2"_s);
        QCOMPARE(line.references, QStringList{u"CAN"_s});
        QCOMPARE(line.pieces, 1);
        QCOMPARE(line.lengthMm, 810.0);
        QCOMPARE(line.lengthWithWasteMm, 850.5);
        QCOMPARE(line.piecesWithoutLength, 0);

        // #34: lengths typed on both conductors: the longer, 901 mm, as typed. On one of them only
        // it is still the longer one, with waste: 901 * 1.05 = 946.05. The supplied length of a
        // pre-made lead does not count.
        Harness typed = h;
        typed.wires[0].lengthOverrideMm = 901.0;
        QCOMPARE(buildBom(typed, bomLibrary()).cables[0].lengthMm, 901.0);
        QCOMPARE(buildBom(typed, bomLibrary()).cables[0].lengthWithWasteMm, 946.05);
        QVERIFY(!buildBom(typed, bomLibrary()).cutList[0].overridden);
        typed.wires[1].lengthOverrideMm = 900.0;
        QCOMPARE(buildBom(typed, bomLibrary()).cables[0].lengthMm, 901.0);
        QCOMPARE(buildBom(typed, bomLibrary()).cables[0].lengthWithWasteMm, 901.0); // all conductors typed: exact
        QVERIFY(buildBom(typed, bomLibrary()).cutList[0].overridden);
        typed.wires[1].premade = PremadeTag{u"PT-1"_s, u"i1"_s};
        typed.wires[1].lengthOverrideMm = 2000.0;
        QCOMPARE(buildBom(typed, bomLibrary()).cables[0].lengthMm, 901.0);

        // A conductor that is not routed (w5): no length, rather than one that is too short.
        Harness unrouted = h;
        unrouted.cables[0].wireIds = {u"w1"_s, u"w5"_s};
        const Bom unknown = buildBom(unrouted, bomLibrary());
        QVERIFY(!unknown.cutList[0].cutMm);
        QCOMPARE(unknown.cables[0].piecesWithoutLength, 1);

        // Already in the factory harness: not counted.
        for (Wire &w : h.wires)
            w.factory = w.id == u"w1"_s || w.id == u"w2"_s;
        QVERIFY(buildBom(h, bomLibrary()).cables.empty());
    }

    // #34: the shield is in the same piece, a wire drawn from the other end is turned round, and what
    // differs between the wires is in the notes. A pair that is built keeps a line for each wire.
    void boughtShieldedPairIsOneCut()
    {
        Harness h = bomSample();
        h.wires[3].lengthOverrideMm.reset(); // w4, ECU 3 - SENSOR 2: 810 like w1
        std::swap(h.wires[3].endA, h.wires[3].endB);
        h.wires[3].identA = u"12"_s; // at the SENSOR
        Cable cb = cable(u"cb"_s, u"CAN"_s, {u"w4"_s, u"w1"_s});
        cb.source = CableSource::Bought;
        cb.shieldWireId = u"w2"_s;
        h.cables = {cb};
        for (int i : {0, 1, 3})
            h.wires[size_t(i)].circuitId = u"C%1"_s.arg(i + 1);
        h.connectors[0].pins[0].notes = u"solder"_s;
        const Bom bom = buildBom(h, bomLibrary());
        QCOMPARE(bom.cutList.size(), size_t(3)); // the cable, w3, w5
        const CutLine &cut = bom.cutList[0];
        QCOMPARE(cut.circuitId, u"C4, C1, C2"_s); // the cable's order, its shield last
        QCOMPARE(cut.endA, u"SENSOR : 2, 1; S1"_s);
        QCOMPARE(cut.endB, u"ECU : 3, 1, 2"_s);
        QCOMPARE(cut.cutMm, std::optional(810.0));
        QCOMPARE(cut.gauge, (Gauge{18, GaugeSystem::Awg})); // w1's; w4 is 20 AWG
        QVERIFY(cut.conductors[2].shield);
        QCOMPARE(cut.pinNotes, QStringList{u"ECU : 1: solder"_s});
        const QStringList notes = cableCutNotes(cut, Units::Millimeters);
        QVERIFY2(notes.contains(u"C4 is 20 AWG"_s), qPrintable(notes.join(u'|')));
        QVERIFY(notes.contains(u"trim C2 to 460 mm"_s));
        QCOMPARE(notes.filter(u"idents"_s).size(), 1);

        h.cables[0].source = CableSource::Built;
        QCOMPARE(buildBom(h, bomLibrary()).cutList.size(), size_t(5));
    }

    // #47: a splice from the library: its description in the parts, its crimper in the tooling list.
    void spliceFromLibrary()
    {
        Library library = bomLibrary();
        SplicePart splice;
        splice.partNumber = u"SPL-1"_s;
        splice.description = u"Butt splice"_s;
        splice.crimper = u"CR-7"_s;
        library.spliceParts = {splice};
        const Bom bom = buildBom(bomSample(), library);
        QCOMPARE(findPart(bom, PartCategory::Splice, u"SPL-1"_s)->description, u"Butt splice"_s);
        const std::vector<ToolingLine> tools = toolingLines(bom, library);
        QVERIFY(std::any_of(tools.begin(), tools.end(), [](const ToolingLine &t) {
            return t.partNumber == u"SPL-1"_s && t.tools.crimper == u"CR-7"_s;
        }));
    }

    // A bought coax's manual 36 in length: 36 * 25.4 = 914.4 mm, without 5 % waste.
    void boughtCoaxManualLengthHasNoWaste()
    {
        Harness h = bomSample();
        Cable coax = cable(u"cx"_s, u"CX1"_s, {u"w1"_s});
        coax.source = CableSource::Bought;
        coax.coax = true;
        coax.twisted = false;
        coax.partNumber = u"RG174"_s;
        coax.shieldWireId = u"w2"_s;
        h.wires[0].lengthOverrideMm = 36.0 * 25.4;
        h.cables = {coax};

        const Bom bom = buildBom(h, bomLibrary());
        QCOMPARE(bom.cables.size(), size_t(1));
        QCOMPARE(bom.cables[0].lengthMm, 914.4);
        QCOMPARE(bom.cables[0].lengthWithWasteMm, 914.4); // exact typed length, not 914.4 * 1.05
    }

    // A built twisted pair with a shield: conductors are wire (with the twist take-up), the
    // shield wire is braid, measured along the pair's run.
    void builtShieldedPair()
    {
        Harness h = bomSample();
        Cable cb = cable(u"cb"_s, u"TP"_s, {u"w1"_s, u"w4"_s});
        cb.shieldWireId = u"w2"_s;
        h.cables = {cb};
        const Bom bom = buildBom(h, bomLibrary());
        // RED/WHT: w1 only (w2 is the shield). w1 cut 850 with the take-up (tst_wirelength).
        QCOMPARE(bom.wires[0].pieces, 1);
        QCOMPARE(bom.wires[0].lengthMm, 850.0);
        // BLK unchanged: w3 105 + w4 1000 (override, no take-up); w5 unrouted.
        QCOMPARE(bom.wires[1].lengthMm, 1105.0);
        // Braid: run of w1 and w4, 750 mm; with 5 % waste 787.5. No part number: flagged.
        QCOMPARE(bom.cables.size(), size_t(1));
        QCOMPARE(bom.cables[0].kind, CableLine::Kind::ShieldBraid);
        QCOMPARE(bom.cables[0].lengthMm, 750.0);
        QCOMPARE(bom.cables[0].lengthWithWasteMm, 787.5);
        // Typed for the whole cable, 1000 mm: braid is cut from stock, so 1000 * 1.05 = 1050.
        Harness typed = h;
        typed.wires[0].lengthOverrideMm = 1000.0;
        typed.wires[3].lengthOverrideMm = 1000.0;
        const Bom typedBom = buildBom(typed, bomLibrary());
        QCOMPARE(typedBom.cables[0].lengthMm, 1000.0);
        QCOMPARE(typedBom.cables[0].lengthWithWasteMm, 1050.0);
        QCOMPARE(bom.flaggedCount(), buildBom(bomSample(), bomLibrary()).flaggedCount() + 1);
        const auto shield = std::find_if(bom.cutList.begin(), bom.cutList.end(),
                                         [](const CutLine &c) { return c.wireId == u"w2"_s; });
        QVERIFY(shield->shield);
        // Without a shield a built cable is only wire.
        h.cables[0].shieldWireId.clear();
        QVERIFY(buildBom(h, bomLibrary()).cables.empty());
    }

    // BOM balloons (Phase 10 item 2): item numbers follow the printed BOM's rows straight
    // through Parts, Wires, Cables, Sleeving, Extras (D10-2-2); places on the layout are the
    // connectors, splices, free-end terminals, accessories, cables and sleeve runs (D10-2-1),
    // one per place (D10-2-4).
    void itemNumbersAndPlaces()
    {
        Bom bom = buildBom(bomSample(), bomLibrary());
        // Parts (category, then part number, "(no part number)" last):
        //  1 ECU-PN  2 connector without part number (SENSOR, LAMP)  3 RING-6  4 T-1  5 T-2
        //  6 terminal without part number  7 S-1  8 PLUG-1  9 SPL-1
        // Wires: 10 RED, 11 BLK. Cables: none. Sleeving: 12 PET, 13 shrink, 14 unknown.
        // Extras: 15 TAPE.
        QCOMPARE(bom.parts.size(), size_t(9));
        ItemNumbers numbers = itemNumbers(bom);
        QCOMPARE(numbers.parts, (std::vector<int>{1, 2, 3, 4, 5, 6, 7, 8, 9}));
        QCOMPARE(numbers.wires, (std::vector<int>{10, 11}));
        QCOMPARE(numbers.cables, std::vector<int>{});
        QCOMPARE(numbers.sleeving, (std::vector<int>{12, 13, 14}));
        QCOMPARE(numbers.extras, std::vector<int>{15});

        auto placesText = [](const Bom &b, const ItemNumbers &n) {
            QStringList out;
            for (const ItemPlace &p : b.places)
                out << u"%1 %2=%3"_s.arg(int(p.kind)).arg(p.kind == ItemPlace::Kind::Sleeving ? p.segmentIds.join(u'+') : p.id)
                           .arg(itemNumber(n, p));
            out.sort();
            return out;
        };
        using K = ItemPlace::Kind;
        auto place = [](K kind, const QString &what, int item) { return u"%1 %2=%3"_s.arg(int(kind)).arg(what).arg(item); };
        // ECU 1; SENSOR and LAMP share line 2 (one balloon each); the ring terminal 3; the
        // splice 9; PET in two pieces (seg1, seg2 meet at a 3-way branch), shrink, unknown.
        // #12: what goes in a connector is at it, once per line. Parts: 4 T-1, 5 T-2, 6 terminal
        // without number, 7 S-1, 8 PLUG-1. ECU: T-1 in 1-3, no number in 4, S-1 in 1-2, the plug
        // in 5. SENSOR: T-2. LAMP: a terminal without number.
        QStringList expected{place(K::Connector, u"ecu"_s, 4),    place(K::Connector, u"ecu"_s, 6),
                             place(K::Connector, u"ecu"_s, 7),    place(K::Connector, u"ecu"_s, 8),
                             place(K::Connector, u"sensor"_s, 5), place(K::Connector, u"lamp"_s, 6),
                             place(K::Connector, u"ecu"_s, 1),   place(K::Connector, u"sensor"_s, 2),
                             place(K::Connector, u"lamp"_s, 2),  place(K::FreeEnd, u"fl"_s, 3),
                             place(K::Splice, u"sp"_s, 9),       place(K::Sleeving, u"seg1"_s, 12),
                             place(K::Sleeving, u"seg2"_s, 12),  place(K::Sleeving, u"seg3"_s, 13),
                             place(K::Sleeving, u"seg4"_s, 14)};
        expected.sort();
        QCOMPARE(placesText(bom, numbers), expected);
        // A sleeving place's id is its run's first segment.
        for (const ItemPlace &p : bom.places)
            if (p.kind == K::Sleeving)
                QCOMPARE(p.id, p.segmentIds.front());

        // Shrink on seg3 and seg4 (through the splice, only two segments meet: one piece),
        // two labels of one part, a tie and a bought cable.
        Harness h = bomSample();
        h.layoutSegments[3].sleevingId = u"hs"_s;
        for (const auto &[id, kind, pn] : {std::tuple{u"a1"_s, AccessoryKind::Label, u"LBL-1"_s},
                                           std::tuple{u"a2"_s, AccessoryKind::Label, u"LBL-1"_s},
                                           std::tuple{u"a3"_s, AccessoryKind::Tie, u"TIE-1"_s}}) {
            LayoutAccessory a;
            a.id = id;
            a.kind = kind;
            a.segmentId = u"seg2"_s;
            a.partNumber = pn;
            h.accessories.push_back(a);
        }
        Cable cb = cable(u"cb"_s, u"CAN"_s, {u"w1"_s, u"w2"_s});
        cb.source = CableSource::Bought;
        cb.partNumber = u"CBL-2"_s;
        h.cables = {cb};
        ProtectionLayer layer; // a second layer of shrink on seg1: its own piece and balloon
        layer.sleevingId = u"hs"_s;
        h.layoutSegments[0].protectionLayers = {layer};
        bom = buildBom(h, bomLibrary());
        numbers = itemNumbers(bom);
        // Parts 1-9 as before, 10 LBL-1, 11 TIE-1; wires: 12 BLK (RED is in the cable);
        // cables: 13 CBL-2; sleeving: 14 PET, 15 shrink (one line, now 2 pieces: seg3+seg4 and
        // no other); extras 16.
        QCOMPARE(numbers.parts.back(), 11);
        QCOMPARE(numbers.wires, std::vector<int>{12});
        QCOMPARE(numbers.cables, std::vector<int>{13});
        QCOMPARE(numbers.sleeving, (std::vector<int>{14, 15}));
        QCOMPARE(numbers.extras, std::vector<int>{16});
        const QStringList places = placesText(bom, numbers);
        QVERIFY2(places.contains(place(K::Accessory, u"a1"_s, 10)), qPrintable(places.join(u", "_s)));
        QVERIFY(places.contains(place(K::Accessory, u"a2"_s, 10)));
        QVERIFY(places.contains(place(K::Accessory, u"a3"_s, 11)));
        QVERIFY(places.contains(place(K::Cable, u"cb"_s, 13)));
        QVERIFY(places.contains(place(K::Sleeving, u"seg3+seg4"_s, 15))); // one run, one balloon
        QVERIFY(!places.contains(place(K::Sleeving, u"seg4"_s, 15)));
        QVERIFY(places.contains(place(K::Sleeving, u"seg1"_s, 14))); // the PET
        QVERIFY(places.contains(place(K::Sleeving, u"seg1"_s, 15))); // the extra shrink layer

        // Not counted, no balloon: with every wire a factory wire, the splice, the ring
        // terminal and the cable already exist (connectors still count).
        for (Wire &w : h.wires)
            w.factory = true;
        const Bom factory = buildBom(h, bomLibrary());
        QVERIFY(findPart(factory, PartCategory::Splice, u"SPL-1"_s) == nullptr);
        for (const ItemPlace &p : factory.places)
            QVERIFY2(p.kind != K::Splice && p.kind != K::FreeEnd && p.kind != K::Cable, qPrintable(p.id));
        QVERIFY(std::any_of(factory.places.begin(), factory.places.end(),
                            [](const ItemPlace &p) { return p.kind == ItemPlace::Kind::Connector; }));
    }

    // #12: what 0.1.3 added gets balloons too: pre-made parts (a pigtail at its connector, a
    // patch cord on its wire) and splice coverings.
    void placesOfPremadePartsAndCoverings()
    {
        using K = ItemPlace::Kind;
        Harness h = bomSample();
        auto items = [&](K kind, const QString &id) {
            const Bom bom = buildBom(h, bomLibrary());
            const ItemNumbers numbers = itemNumbers(bom);
            QList<int> out;
            for (const ItemPlace &p : bom.places)
                if (p.kind == kind && p.id == id)
                    out << itemNumber(numbers, p);
            std::sort(out.begin(), out.end());
            return out;
        };
        // SENSOR is a pigtail that comes with its housing. Parts: 1 PT-1, 2 ECU-PN, 3 the
        // connector without part number (LAMP); 4 RING-6, 5 T-1, 6 T-2, 7 terminal without
        // number, 8 S-1, 9 PLUG-1. SENSOR: the pigtail and T-2 (its wires are not the pigtail's),
        // no housing.
        Connector &sensor = *std::ranges::find(h.connectors, u"sensor"_s, &Connector::id);
        sensor.premade = PremadeTag{u"PT-1"_s, u"i1"_s};
        QCOMPARE(items(K::Connector, u"sensor"_s), (QList<int>{1, 6}));
        QCOMPARE(items(K::Connector, u"ecu"_s), (QList<int>{2, 5, 7, 8, 9}));
        QCOMPARE(items(K::Connector, u"lamp"_s), (QList<int>{3, 7}));
        // Without the housing: that is bought too, so both.
        sensor.premade.includes.housing = false;
        QCOMPARE(items(K::Connector, u"sensor"_s), (QList<int>{1, 3, 6}));
        // A patch cord of two wires: one balloon, on the first. PC-1 sorts before PT-1.
        for (const QString &id : {u"w1"_s, u"w2"_s})
            std::ranges::find(h.wires, id, &Wire::id)->premade = PremadeTag{u"PC-1"_s, u"i2"_s};
        QCOMPARE(items(K::PremadeWire, u"w1"_s), (QList<int>{1}));
        QCOMPARE(items(K::PremadeWire, u"w2"_s), QList<int>{});
        QCOMPARE(items(K::Connector, u"sensor"_s), (QList<int>{2, 4, 7})); // all one further
        // The splice's covering has its own balloon, on the sleeving line of its part.
        QCOMPARE(items(K::SpliceCovering, u"sp"_s), QList<int>{});
        h.splices[0].covering = SpliceCovering{SpliceCoveringKind::HeatShrink, u"hs"_s, {}, 25.4, ShrinkPick::Either};
        const Bom bom = buildBom(h, bomLibrary());
        const auto line = std::ranges::find(bom.sleeving, u"hs"_s, &SleevingLine::sleevingId);
        QVERIFY(line != bom.sleeving.end());
        QCOMPARE(items(K::SpliceCovering, u"sp"_s),
                 (QList<int>{itemNumbers(bom).sleeving[size_t(line - bom.sleeving.begin())]}));
        // Only factory wires on it: covered already, no balloon.
        for (Wire &w : h.wires)
            w.factory = true;
        QCOMPARE(items(K::SpliceCovering, u"sp"_s), QList<int>{});
    }

    // #37: a part picked from the library shows the library's description.
    void descriptionsFromTheLibrary()
    {
        Harness h = bomSample();
        h.connectors[0].description.clear();
        Library library = bomLibrary();
        ConnectorPart housing;
        housing.partNumber = u"ECU-PN"_s;
        housing.description = u"4 way receptacle"_s;
        library.connectorParts = {housing};
        PinPart terminal;
        terminal.partNumber = u"T-1"_s;
        terminal.description = u"Pin, 16-20 AWG"_s;
        library.pinParts = {terminal};
        const auto described = [&](const QString &number) {
            for (const PartLine &p : buildBom(h, library).parts)
                if (p.partNumber == number)
                    return p.description;
            return u"not found"_s;
        };
        QCOMPARE(described(u"ECU-PN"_s), u"4 way receptacle"_s);
        QCOMPARE(described(u"T-1"_s), u"Pin, 16-20 AWG"_s);
        QCOMPARE(described(u"T-2"_s), QString()); // not in the library
        h.connectors[0].description = u"Main ECU"_s; // what the user typed wins
        QCOMPARE(described(u"ECU-PN"_s), u"Main ECU"_s);
    }

    void flagged()
    {
        // BLK group without length, connector and terminal lines without P/N, unknown sleeving.
        QCOMPARE(buildBom(bomSample(), bomLibrary()).flaggedCount(), 4);
    }

    void csvWires()
    {
        const Bom bom = buildBom(bomSample(), bomLibrary());
        QCOMPARE(sectionToCsv(bom, CsvSection::Wires, Units::Millimeters),
                 u"Color,Stripe,Gauge,Wire type,Pieces,Length (mm),Length with waste (mm),Pieces without length\r\n"
                 "RED,WHT,18 AWG,,2,1270,1333.5,0\r\n"
                 "BLK,,20 AWG,,3,1105,1160.3,1\r\n"_s); // mm to 0.1
        // 1270 mm = 50 in; 1333.5 mm = 52.5 in, written to the drawing's 2 decimals (52.50);
        // a whole number drops its zero fraction (50).
        QVERIFY(sectionToCsv(bom, CsvSection::Wires, Units::Inches).contains(u"RED,WHT,18 AWG,,2,50,52.50,0"_s));
    }

    void csvQuotingAndSections()
    {
        const Bom bom = buildBom(bomSample(), bomLibrary());
        const QString cut = sectionToCsv(bom, CsvSection::CutList, Units::Millimeters);
        QVERIFY(cut.contains(u"\"5V, \"\"REF\"\"\",ECU : 1,SENSOR : 1,RED,WHT,18 AWG,,,810,\r\n"_s));
        QVERIFY(cut.contains(u",,not routed\r\n"_s));
        QVERIFY(sectionToCsv(bom, CsvSection::Extras, Units::Millimeters)
                    .contains(u"TAPE,\"Cloth tape, 19 mm\",2,roll,\r\n"_s));
        QVERIFY(sectionToCsv(bom, CsvSection::Parts, Units::Millimeters)
                    .contains(u"Terminal,(no part number),,2,ECU : 4; LAMP : 1\r\n"_s));
        const QString all = bomToCsv(bom, Units::Millimeters);
        QVERIFY(all.startsWith(u"Wire\r\n"_s));
        QVERIFY(all.contains(u"\r\n\r\nCut list\r\n"_s));
        QVERIFY(all.contains(u"\r\n\r\nOther items\r\n"_s));
        QVERIFY(all.contains(u"\r\n\r\nCables\r\n"_s));
    }

    void csvCables()
    {
        Harness h = bomSample();
        Cable cb = cable(u"cb"_s, u"TP"_s, {u"w1"_s, u"w4"_s});
        cb.shieldWireId = u"w2"_s;
        h.cables = {cb};
        const Bom bom = buildBom(h, bomLibrary());
        // Braid 750 mm, 787.5 with waste (builtShieldedPair).
        QCOMPARE(sectionToCsv(bom, CsvSection::Cables, Units::Millimeters),
                 u"Kind,Part number,Pieces,Length (mm),Length with waste (mm),Pieces without length,Used at\r\n"
                 "Shield braid,(no part number),1,750,787.5,0,TP\r\n"_s);
        const QString cut = sectionToCsv(bom, CsvSection::CutList, Units::Millimeters);
        QVERIFY(cut.contains(u",TP,850,"_s));        // w1, with the twist take-up
        QVERIFY(cut.contains(u",TP shield,460,"_s)); // w2
    }

    void emptyHarness()
    {
        const Bom bom = buildBom(Harness{}, Library{});
        QVERIFY(bom.wires.empty() && bom.parts.empty() && bom.sleeving.empty());
        QCOMPARE(bom.flaggedCount(), 0);
    }
};

QTEST_GUILESS_MAIN(TestBom)
#include "tst_bom.moc"

#include <algorithm>
#include <ranges>
