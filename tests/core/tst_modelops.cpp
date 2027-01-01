// SPDX-License-Identifier: GPL-3.0-or-later
#include "SampleHarness.h"
#include "model/Assembly.h"
#include "model/Fragment.h"
#include "model/HarnessModel.h"
#include "model/Queries.h"

#include <QSignalSpy>
#include <QTest>

using namespace tbh;
using namespace Qt::StringLiterals;

namespace {

Connector connector(const QString &id, const QString &label, int pins)
{
    Connector c;
    c.id = id;
    c.label = label;
    for (int i = 1; i <= pins; ++i)
        c.pins.push_back(Pin{id + u"-p"_s + QString::number(i), QString::number(i), {}, {}, {}, false, {}, {}});
    return c;
}

Wire wire(const QString &id, WireEnd a, WireEnd b)
{
    Wire w;
    w.id = id;
    w.endA = std::move(a);
    w.endB = std::move(b);
    return w;
}

// J1 (2 pins) and J2 (1 pin), splice S1, flying lead F1; w1 J1.1-J2.1, w2 J1.2-S1, w3 S1-F1.
Harness sample()
{
    Harness h;
    h.connectors = {connector(u"j1"_s, u"J1"_s, 2), connector(u"j2"_s, u"J2"_s, 1)};
    h.splices = {Splice{u"s1"_s, u"S1"_s, {}, {}}};
    h.freeEnds = {FreeEnd{u"f1"_s, FreeEndKind::FlyingLead, u"L"_s, {}, {}}};
    h.wires = {wire(u"w1"_s, PinRef{u"j1"_s, u"j1-p1"_s}, PinRef{u"j2"_s, u"j2-p1"_s}),
               wire(u"w2"_s, PinRef{u"j1"_s, u"j1-p2"_s}, SpliceRef{u"s1"_s}),
               wire(u"w3"_s, SpliceRef{u"s1"_s}, FreeEndRef{u"f1"_s})};
    h.wires[0].name = u"5V"_s;
    h.schematic.placements[u"j1"_s] = SchematicPlacement{QPointF(1, 2), false, 0, {}};
    h.schematic.placements[u"s1"_s] = SchematicPlacement{QPointF(3, 4), false, 0, {}};
    h.schematic.placements[u"f1"_s] = SchematicPlacement{QPointF(5, 6), false, 0, {}};
    return h;
}


// A twisted, built cable of `wires` (no shield).
Cable cable(const QString &id, const QString &label, std::vector<QString> wires)
{
    Cable c;
    c.id = id;
    c.label = label;
    c.wireIds = std::move(wires);
    return c;
}

} // namespace

class TestModelOps : public QObject
{
    Q_OBJECT

private slots:
    void wireSheetsFollowShownPins()
    {
        // Issue #6: a large connector shows some pins on one sheet, others on another.
        // Sheets "main" and "page2". ECU on both: pins 1-2 shown on main, 3-4 on page2.
        // Sensor on main only; lamp on both; splice on main (no placement: first sheet).
        Harness h = testing::sample();
        h.schematic.sheets = {SchematicSheet{u"main"_s, {}, {}}, SchematicSheet{u"page2"_s, {}, {}}};
        SchematicPlacement ecu;
        ecu.sheetId = u"main"_s;
        ecu.alsoOn[u"page2"_s] = QPointF(0, 0);
        ecu.shownPins[u"main"_s] = {u"ecu1"_s, u"ecu2"_s};
        ecu.shownPins[u"page2"_s] = {u"ecu3"_s, u"ecu4"_s};
        h.schematic.placements[u"ecu"_s] = ecu;
        SchematicPlacement lamp;
        lamp.sheetId = u"main"_s;
        lamp.alsoOn[u"page2"_s] = QPointF(0, 0);
        h.schematic.placements[u"lamp"_s] = lamp;
        const Schematic &s = h.schematic;
        QVERIFY(s.isPinOnSheet(u"ecu"_s, u"ecu1"_s, u"main"_s));
        QVERIFY(!s.isPinOnSheet(u"ecu"_s, u"ecu4"_s, u"main"_s));
        QVERIFY(s.isPinOnSheet(u"ecu"_s, u"ecu4"_s, u"page2"_s));
        QVERIFY(s.isPinOnSheet(u"sensor"_s, u"sensor1"_s, u"main"_s)); // no list: every pin
        QVERIFY(!s.isPinOnSheet(u"sensor"_s, u"sensor1"_s, u"page2"_s)); // not on that sheet
        auto sheetsOf = [&](const QString &wireId) { return wireSheets(h, testing::wireById(h, wireId)); };
        // w1 ECU:1 - sensor:1 and w2 ECU:2 - splice: on main, as before.
        QCOMPARE(sheetsOf(u"w1"_s).sheets, std::vector<QString>{u"main"_s});
        QCOMPARE(sheetsOf(u"w2"_s).sheets, std::vector<QString>{u"main"_s});
        // w5 ECU:4 - lamp: both items are on main (first in order), but pin 4 is shown only
        // on page2, so the wire is drawn there.
        QCOMPARE(sheetsOf(u"w5"_s).sheets, std::vector<QString>{u"page2"_s});
        // w4 ECU:3 - sensor:2 share no sheet: tagged where each end is shown. ECU:3 is not
        // shown on the ECU's home sheet (main), so its tag goes on page2.
        const WireSheets w4 = sheetsOf(u"w4"_s);
        QVERIFY(w4.sheets.empty());
        QCOMPARE(w4.tagSheetA, u"page2"_s);
        QCOMPARE(w4.tagSheetB, u"main"_s);
        // Without lists, w5 would be on main and w4 drawn there in full.
        h.schematic.placements[u"ecu"_s].shownPins.clear();
        QCOMPARE(sheetsOf(u"w5"_s).sheets, std::vector<QString>{u"main"_s});
        QCOMPARE(sheetsOf(u"w4"_s).sheets, std::vector<QString>{u"main"_s});
        // A pin shown on no sheet: tagged on the connector's home sheet.
        h.schematic.placements[u"ecu"_s].shownPins = {{u"main"_s, {}}, {u"page2"_s, {}}};
        QCOMPARE(sheetsOf(u"w4"_s).tagSheetA, u"main"_s);

        // Leaving a sheet forgets the pins shown there.
        SchematicPlacement moved = ecu;
        moved.setSheetPositions({{u"page2"_s, QPointF(5, 5)}});
        QCOMPARE(moved.shownPins.size(), size_t(1));
        QCOMPARE(*moved.shownPinsOn(u"page2"_s), (QStringList{u"ecu3"_s, u"ecu4"_s}));
        QVERIFY(!moved.shownPinsOn(u"main"_s));
    }

    void shownPinsAsText()
    {
        // A 480-pin connector labeled 1-480, plus a connector with letter labels.
        const Connector j1 = testing::connector(u"j"_s, 480);
        QString error;
        const auto ids = parseShownPins(j1, u"1-25, 61"_s, &error);
        QVERIFY2(ids, qPrintable(error));
        QCOMPARE(ids->size(), 26);
        QCOMPARE(ids->front(), u"j1"_s);
        QCOMPARE(ids->at(24), u"j25"_s);
        QCOMPARE(ids->back(), u"j61"_s);
        QCOMPARE(shownPinsText(j1, *ids), u"1-25, 61"_s);
        // Two in a row stay separate; a reversed range and repeats are fine; order is pin order.
        const auto few = parseShownPins(j1, u"8, 7, 12-10, 11"_s, &error);
        QCOMPARE(shownPinsText(j1, *few), u"7, 8, 10-12"_s);
        // Empty: no pins listed. Unknown pins: an error naming the pin.
        QCOMPARE(parseShownPins(j1, u" "_s, &error), std::optional<QStringList>(QStringList{}));
        QVERIFY(!parseShownPins(j1, u"1-25, 999"_s, &error));
        QVERIFY2(error.contains(u"999"_s), qPrintable(error));
        // Ids the connector lacks are left out of the text.
        QCOMPARE(shownPinsText(j1, {u"gone"_s, u"j3"_s}), u"3"_s);

        // Letter labels, a label holding a dash, and patterns.
        Connector hdp;
        hdp.label = u"X2"_s;
        for (const QString &label : {u"A1"_s, u"A2"_s, u"A3"_s, u"B1"_s, u"CAN-H"_s, u"CAN-L"_s})
            hdp.pins.push_back(Pin{u"id-"_s + label, label, {}, {}, {}, false, {}, {}, {}});
        QCOMPARE(*parseShownPins(hdp, u"can-h"_s, &error), QStringList{u"id-CAN-H"_s}); // any case
        QCOMPARE(parseShownPins(hdp, u"A2-B1"_s, &error)->size(), 3); // by pin order: A2, A3, B1
        QCOMPARE(parseShownPins(hdp, u"CAN-H-CAN-L"_s, &error)->size(), 2);
        QCOMPARE(parseShownPins(hdp, u"A1-3"_s, &error)->size(), 3); // pattern A1, A2, A3
        QCOMPARE(shownPinsText(hdp, *parseShownPins(hdp, u"A1-A3, CAN-L"_s, &error)), u"A1-A3, CAN-L"_s);

        // Wired pins: from the sample harness, ECU pins 1-4 all have wires; the lamp's 1.
        const Harness h = testing::sample();
        QCOMPARE(wiredPinIds(h, h.connectors[0]), (QStringList{u"ecu1"_s, u"ecu2"_s, u"ecu3"_s, u"ecu4"_s}));
        Harness fewer = h;
        fewer.wires.erase(fewer.wires.begin() + 1); // w2 on ECU:2
        QCOMPARE(wiredPinIds(fewer, fewer.connectors[0]), (QStringList{u"ecu1"_s, u"ecu3"_s, u"ecu4"_s}));
    }

    void unitConversions()
    {
        // 1 in = 25.4 mm exactly; 1 cm = 10 mm.
        QCOMPARE(mmToUnits(25.4, Units::Inches), 1.0);
        QCOMPARE(mmToUnits(254.0, Units::Centimeters), 25.4);
        QCOMPARE(mmToUnits(12.5, Units::Millimeters), 12.5);
        QCOMPARE(unitsToMm(2.0, Units::Inches), 50.8);
        QCOMPARE(unitsToMm(3.5, Units::Centimeters), 35.0);
        QCOMPARE(unitsToMm(7.0, Units::Millimeters), 7.0);
    }

    void circuitIds()
    {
        Harness h = sample();
        QCOMPARE(nextCircuitId(h), u"C001"_s); // no ids yet
        h.wires[0].circuitId = u"C007"_s;
        h.wires[1].circuitId = u"C12"_s;   // still a number: 12
        h.wires[2].circuitId = u"PWR-1"_s; // another form: ignored
        QCOMPARE(nextCircuitId(h), u"C013"_s); // highest 12, + 1
        h.wires[1].circuitId = u"C1234"_s;
        QCOMPARE(nextCircuitId(h), u"C1235"_s); // more than three digits stay as they are
    }

    void findWireEndByName()
    {
        const Harness h = sample();
        QCOMPARE(findWireEnd(h, u"J1 : 2"_s), std::optional<WireEnd>(PinRef{u"j1"_s, u"j1-p2"_s}));
        QCOMPARE(findWireEnd(h, u" j1:2 "_s), std::optional<WireEnd>(PinRef{u"j1"_s, u"j1-p2"_s}));
        QCOMPARE(findWireEnd(h, u"s1"_s), std::optional<WireEnd>(SpliceRef{u"s1"_s}));
        QCOMPARE(findWireEnd(h, u"Flying lead L"_s), std::optional<WireEnd>(FreeEndRef{u"f1"_s}));
        QVERIFY(!findWireEnd(h, u"J1 : 9"_s));
        QVERIFY(!findWireEnd(h, u""_s));
    }

    void planPinConnectionsFromText()
    {
        const Harness h = sample();
        const PinRef j1p1{u"j1"_s, u"j1-p1"_s}; // w1 runs J1.1 - J2.1
        QCOMPARE(pinConnectionsText(h, j1p1), u"J2 : 1"_s);

        // Same end named again: nothing to do.
        QVERIFY(planPinConnections(h, j1p1, u"J2:1"_s).isEmpty());

        // Another end: w1 moves there (its far end is B) and keeps its name.
        PinConnectionPlan plan = planPinConnections(h, j1p1, u"S1"_s);
        QCOMPARE(plan.moves.size(), size_t(1));
        QCOMPARE(plan.moves[0].wireId, u"w1"_s);
        QVERIFY(plan.moves[0].endB);
        QCOMPARE(plan.moves[0].end, WireEnd(SpliceRef{u"s1"_s}));
        QVERIFY(plan.adds.empty() && plan.removals.empty());

        // Keep J2.1 and add two more (repeated name counted once): two new wires.
        plan = planPinConnections(h, j1p1, u"J2 : 1, S1, Flying lead L, s1"_s);
        QVERIFY(plan.moves.empty());
        QCOMPARE(plan.adds, (std::vector<WireEnd>{SpliceRef{u"s1"_s}, FreeEndRef{u"f1"_s}}));

        // Empty text: w1 goes.
        plan = planPinConnections(h, j1p1, u""_s);
        QCOMPARE(plan.removals, std::vector<QString>{u"w1"_s});

        // Two wires on a pin, one name left: the first moves, the second is removed.
        Harness two = h;
        two.wires.push_back(two.wires[0]);
        two.wires.back().id = u"w4"_s;
        two.wires.back().endB = SpliceRef{u"s1"_s};
        // J1.1 now has w1 (to J2.1) and w4 (to S1). Naming F1 only: w1 moves to F1, w4 goes.
        plan = planPinConnections(two, j1p1, u"Flying lead L"_s);
        QCOMPARE(plan.moves.size(), size_t(1));
        QCOMPARE(plan.moves[0].wireId, u"w1"_s);
        QCOMPARE(plan.removals, std::vector<QString>{u"w4"_s});

        // Unknown names, or the pin itself, change nothing.
        plan = planPinConnections(h, j1p1, u"S1, nowhere, J1 : 1"_s);
        QCOMPARE(plan.unknown, (QStringList{u"nowhere"_s, u"J1 : 1"_s}));
        QVERIFY(plan.isEmpty());
    }

    void queries()
    {
        const Harness h = sample();
        QCOMPARE(wiresOnConnector(h, u"j1"_s), (std::vector<QString>{u"w1"_s, u"w2"_s}));
        QCOMPARE(wiresOnConnector(h, u"j2"_s), (std::vector<QString>{u"w1"_s}));
        QCOMPARE(wiresOnPins(h, u"j1"_s, {u"j1-p2"_s}), (std::vector<QString>{u"w2"_s}));
        QCOMPARE(wiresOnSplice(h, u"s1"_s), (std::vector<QString>{u"w2"_s, u"w3"_s}));
        QCOMPARE(describeWire(h, h.wires[0]), u"5V (J1 : 1 - J2 : 1)"_s);
        QCOMPARE(describeWire(h, h.wires[2]), u"S1 - Flying lead L"_s);
    }

    void insertUpdateRemoveEmitSignals()
    {
        HarnessModel model;
        model.reset(sample());
        QSignalSpy added(&model, &HarnessModel::entityAdded);
        QSignalSpy changed(&model, &HarnessModel::entityChanged);
        QSignalSpy removed(&model, &HarnessModel::entityRemoved);
        QSignalSpy placement(&model, &HarnessModel::placementChanged);

        model.insert(connector(u"j3"_s, u"J3"_s, 1), 0);
        QCOMPARE(added.count(), 1);
        QCOMPARE(model.indexOf<Connector>(u"j3"_s), 0);

        Connector c = *model.find<Connector>(u"j3"_s);
        model.update(c); // unchanged: no signal
        QCOMPARE(changed.count(), 0);
        c.label = u"J3b"_s;
        model.update(c);
        QCOMPARE(changed.count(), 1);
        QCOMPARE(model.find<Connector>(u"j3"_s)->label, u"J3b"_s);

        // Removing a wire keeps the free end it ended on; removing the free end drops its placement.
        model.remove<Wire>(u"w3"_s);
        QCOMPARE(removed.count(), 1);
        QVERIFY(!model.find<Wire>(u"w3"_s));
        QVERIFY(model.placement(u"f1"_s));
        model.remove<FreeEnd>(u"f1"_s);
        QVERIFY(!model.placement(u"f1"_s));

        model.remove<Splice>(u"s1"_s);
        QVERIFY(!model.placement(u"s1"_s));

        model.setPlacement(u"j1"_s, SchematicPlacement{QPointF(9, 9), true, 0, {}});
        QCOMPARE(placement.count(), 1);
        model.setPlacement(u"j1"_s, SchematicPlacement{QPointF(9, 9), true, 0, {}}); // same
        QCOMPARE(placement.count(), 1);
        model.setPlacement(u"j1"_s, std::nullopt);
        QCOMPARE(placement.count(), 2);
        QVERIFY(!model.placement(u"j1"_s));
    }

    void fragmentIncludesInternalWiresOnly()
    {
        const Harness h = sample();
        // J1 + S1: w2 (J1-S1) and w3 (S1-F1) come along, w1 (to J2) does not. F1 comes along
        // because its wire w3 starts on the copied splice.
        const Harness f = extractFragment(h, {u"j1"_s}, {u"s1"_s});
        QCOMPARE(f.connectors.size(), size_t(1));
        QCOMPARE(f.splices.size(), size_t(1));
        QCOMPARE(f.freeEnds.size(), size_t(1));
        QCOMPARE(f.wires.size(), size_t(2));
        QCOMPARE(f.wires[0].id, u"w2"_s);
        QCOMPARE(f.wires[1].id, u"w3"_s);
        QCOMPARE(f.schematic.placements.size(), size_t(3));
    }

    // #16 D12-3 (a): Detach from pre-made part clears the tags of that copy only (connector and
    // wires), its crimped ends and Trim to; lengths and everything else stay.
    void detachPremadeCopy()
    {
        Harness h;
        for (const QString &id : {u"c1"_s, u"c2"_s}) {
            Connector c;
            c.id = id;
            c.label = id.toUpper();
            c.premade = PremadeTag{u"PT-1"_s, id == u"c1"_s ? u"i1"_s : u"i2"_s,
                                   PremadeIncludes{true, true, true, true, true}};
            h.connectors.push_back(c);
        }
        for (const QString &id : {u"w1"_s, u"w2"_s, u"w3"_s}) {
            Wire w;
            w.id = id;
            w.premade = PremadeTag{u"PT-1"_s, id == u"w3"_s ? u"i2"_s : u"i1"_s};
            w.crimpA = u""_s;
            w.lengthOverrideMm = 300.0;
            w.trimToMm = 250.0;
            w.name = id;
            h.wires.push_back(w);
        }
        Wire plain;
        plain.id = u"w4"_s;
        h.wires.push_back(plain);
        const Harness before = h;
        QCOMPARE(detachPremade(h, u"PT-1"_s, u"i1"_s), 3); // c1, w1, w2
        QVERIFY(!h.connectors[0].premade.isSet());
        QCOMPARE(h.connectors[0].premade, PremadeTag{});
        QCOMPARE(h.connectors[1], before.connectors[1]); // the other copy
        for (size_t i : {size_t(0), size_t(1)}) {
            const Wire &w = h.wires[i];
            QVERIFY(!w.premade.isSet());
            QCOMPARE(w.crimpA, std::nullopt);
            QCOMPARE(w.trimToMm, std::nullopt);
            QCOMPARE(w.lengthOverrideMm, std::optional<double>(300.0)); // still that long
            QCOMPARE(w.name, before.wires[i].name);
        }
        QCOMPARE(h.wires[2], before.wires[2]);
        QCOMPARE(h.wires[3], before.wires[3]);
        QCOMPARE(detachPremade(h, u"PT-1"_s, u"i1"_s), 0); // nothing left to detach
        QCOMPARE(detachPremade(h, u"PT-9"_s, u"i2"_s), 0); // instance ids belong to a part number
    }

    // #16 pre-made parts (Phase 12 step 2, core). Hand-worked on sample(): J1 (2 pins), J2
    // (1 pin), S1, F1; w1 J1:1-J2:1, w2 J1:2-S1, w3 S1-F1.
    void premadeParts()
    {
        // A pigtail: J1 with w1 and w2 (their J1 ends crimped, the pins' terminals); J2 and S1
        // stand for where the leads end.
        Harness pigtail = extractFragment(sample(), {u"j1"_s, u"j2"_s}, {u"s1"_s}, {u"f1"_s});
        QCOMPARE(guessPremadeKind(pigtail), PremadeKind::Pigtail);
        // Why it cannot be saved: no part number, then wires without a supplied length.
        QVERIFY(!premadeProblem(pigtail, QString()).isEmpty());
        QVERIFY(premadeProblem(pigtail, u"PT-1"_s).contains(u"length"_s));
        for (Wire &w : pigtail.wires)
            w.lengthOverrideMm = 300.0;
        QCOMPARE(premadeProblem(pigtail, u"PT-1"_s), QString());
        makePremade(pigtail, PremadeKind::Pigtail, u"PT-1"_s, {{u"f1"_s, u"0460-202-16141"_s}},
                    PremadeIncludes{true, true, false, true, false});
        QVERIFY(pigtail.info.premadeIncludes.accessories);
        QCOMPARE(pigtail.info.premade, PremadeKind::Pigtail);
        QCOMPARE(pigtail.info.partNumber, u"PT-1"_s);
        auto wire = [](const Harness &h, const QString &id) {
            return *std::find_if(h.wires.begin(), h.wires.end(), [&](const Wire &w) { return w.id == id; });
        };
        // w1 J1:1-J2:1: both ends on pins: crimped, the pins' terminals ("").
        QCOMPARE(wire(pigtail, u"w1"_s).crimpA, std::optional<QString>(u""_s));
        QCOMPARE(wire(pigtail, u"w1"_s).crimpB, std::optional<QString>(u""_s));
        // w2 J1:2-S1: the splice end is bare. w3 S1-F1: F1 listed with its contact.
        QCOMPARE(wire(pigtail, u"w2"_s).crimpA, std::optional<QString>(u""_s));
        QCOMPARE(wire(pigtail, u"w2"_s).crimpB, std::nullopt);
        QCOMPARE(wire(pigtail, u"w3"_s).crimpA, std::nullopt);
        QCOMPARE(wire(pigtail, u"w3"_s).crimpB, std::optional<QString>(u"0460-202-16141"_s));
        // Saved parts carry no tags; placing one tags all its connectors and wires with the
        // part number and one new instance id per insert.
        QVERIFY(!pigtail.connectors[0].premade.isSet());
        Harness first = pigtail, second = pigtail;
        prepareAssembly(first, Harness{});
        prepareAssembly(second, first);
        const QString instance = first.connectors[0].premade.instance;
        QVERIFY(!instance.isEmpty());
        // 4b: every tag also records how many pieces a whole copy has (connectors + wires),
        // so a copy with a piece deleted can be reported as incomplete.
        const int pieces = int(pigtail.connectors.size() + pigtail.wires.size());
        QCOMPARE(pieces, 5); // J1, J2 + w1..w3 (splices and free ends carry no tag)
        for (const Connector &c : first.connectors) // D12-4: on its connectors
            QCOMPARE(c.premade, (PremadeTag{u"PT-1"_s, instance, PremadeIncludes{true, true, false, true, false}, pieces}));
        for (const Wire &w : first.wires)
            QCOMPARE(w.premade, (PremadeTag{u"PT-1"_s, instance, {}, pieces}));
        QVERIFY(second.wires[0].premade.instance != instance);
        // An ordinary assembly gets no tags.
        Harness plain = extractFragment(sample(), {u"j1"_s, u"j2"_s}, {});
        prepareAssembly(plain, Harness{});
        QVERIFY(!plain.connectors[0].premade.isSet() && !plain.wires[0].premade.isSet());
        // Copying a placed part (assignNewIds, used by paste) makes another one: a new instance
        // id, the same for all its items; untagged items stay untagged.
        Harness copy = first;
        copy.wires.push_back(plain.wires[0]);
        assignNewIds(copy);
        const QString copied = copy.connectors[0].premade.instance;
        QVERIFY(!copied.isEmpty() && copied != instance);
        QCOMPARE(copy.wires[0].premade.instance, copied);
        QVERIFY(!copy.wires.back().premade.isSet());

        // A patch cord: one wire between two flying leads; no connector.
        Harness cord;
        cord.freeEnds = {FreeEnd{u"a"_s, FreeEndKind::FlyingLead, u"A"_s, {}, {}},
                         FreeEnd{u"b"_s, FreeEndKind::FlyingLead, u"B"_s, {}, {}}};
        Wire w;
        w.id = u"w"_s;
        w.endA = FreeEndRef{u"a"_s};
        w.endB = FreeEndRef{u"b"_s};
        w.lengthOverrideMm = 500.0;
        cord.wires = {w};
        QCOMPARE(guessPremadeKind(cord), PremadeKind::PatchCord);
        QCOMPARE(premadeProblem(cord, u"PC-1"_s), QString());
        makePremade(cord, PremadeKind::PatchCord, u"PC-1"_s, {{u"a"_s, u"0462-201-16141"_s}}, PremadeIncludes{});
        QVERIFY(!cord.info.premadeIncludes.accessories);
        QCOMPARE(cord.wires[0].crimpA, std::optional<QString>(u"0462-201-16141"_s));
        QCOMPARE(cord.wires[0].crimpB, std::nullopt);
        // Nothing to buy: no wires.
        QVERIFY(!premadeProblem(Harness{}, u"X"_s).isEmpty());
    }

    // #46: pasted cables get the next free label, like connectors; one without a label stays so.
    void labelCopiesNumbersCables()
    {
        Harness target, fragment;
        target.cables = {cable(u"a"_s, u"TP-1"_s, {}), cable(u"b"_s, u"TP-2"_s, {})};
        fragment.cables = {cable(u"c"_s, u"TP-1"_s, {}), cable(u"d"_s, u"CAN"_s, {}), cable(u"e"_s, u"TP-2"_s, {}),
                           cable(u"f"_s, QString(), {})};
        labelCopies(fragment, target);
        // TP-1 and TP-2 are taken: TP-3, then TP-4. CAN is free.
        QCOMPARE(fragment.cables[0].label, u"TP-3"_s);
        QCOMPARE(fragment.cables[1].label, u"CAN"_s);
        QCOMPARE(fragment.cables[2].label, u"TP-4"_s);
        QCOMPARE(fragment.cables[3].label, QString());
    }

    // #13: insertion gives every item a fresh id (wires follow). Connector and splice duplicates
    // get "-n" suffixes; numbered cable labels increment. Free end labels stay. Contents count
    // connectors, pins, splices, wires.
    void prepareAssemblyCopiesWithFreeLabels()
    {
        Harness assembly = extractFragment(sample(), {u"j1"_s, u"j2"_s}, {u"s1"_s});
        // J1 has 2 pins, J2 1: 3 pins; w1 (J1-J2), w2 (J1-S1), w3 (S1-F1).
        QCOMPARE(assemblyContents(assembly), (AssemblyContents{2, 3, 1, 3}));
        assembly.connectors.push_back(assembly.connectors[1]); // a second "J2" in the assembly
        assembly.connectors.back().id = u"j2b"_s;
        assembly.cables = {cable(u"ac1"_s, u"TP-1"_s, {u"w1"_s, u"w2"_s}),
                           cable(u"ac2"_s, u"TP-1"_s, {u"w2"_s, u"w3"_s})};
        Harness target;
        target.connectors = {connector(u"x"_s, u"J1"_s, 1), connector(u"y"_s, u"J1-2"_s, 1)};
        target.splices = {Splice{u"t"_s, u"S1"_s, {}, {}}};
        target.cables = {cable(u"tc1"_s, u"TP-1"_s, {u"w1"_s, u"w2"_s}),
                         cable(u"tc2"_s, u"TP-2"_s, {u"w1"_s, u"w2"_s})};
        target.freeEnds = {FreeEnd{u"g"_s, FreeEndKind::FlyingLead, u"L"_s, {}, {}}};
        prepareAssembly(assembly, target);
        QStringList labels;
        for (const Connector &c : assembly.connectors)
            labels << c.label;
        // J1 and J1-2 are taken: J1-3. J2 is free; the second J2 becomes J2-2.
        QCOMPARE(labels, (QStringList{u"J1-3"_s, u"J2"_s, u"J2-2"_s}));
        QCOMPARE(assembly.splices[0].label, u"S1-2"_s);
        // Target TP-1 and TP-2 are taken; the two imported TP-1 cables increment to TP-3 and TP-4.
        QCOMPARE(assembly.cables[0].label, u"TP-3"_s);
        QCOMPARE(assembly.cables[1].label, u"TP-4"_s);
        QCOMPARE(assembly.freeEnds[0].label, u"L"_s);
        const QSet<QString> oldIds{u"j1"_s, u"j2"_s, u"j2b"_s, u"s1"_s, u"f1"_s, u"w1"_s, u"w2"_s, u"w3"_s};
        for (const Connector &c : assembly.connectors)
            QVERIFY(!oldIds.contains(c.id));
        for (const Wire &w : assembly.wires)
            QVERIFY(!oldIds.contains(w.id));
        QCOMPARE(std::get<PinRef>(assembly.wires[0].endA).connectorId, assembly.connectors[0].id);
        QCOMPARE(std::get<SpliceRef>(assembly.wires[1].endB).spliceId, assembly.splices[0].id);
        // Empty labels stay empty, even two of them.
        Harness unnamed;
        unnamed.connectors = {connector(u"a"_s, QString(), 1), connector(u"b"_s, QString(), 1)};
        prepareAssembly(unnamed, Harness{});
        QCOMPARE(unnamed.connectors[0].label, QString());
        QCOMPARE(unnamed.connectors[1].label, QString());
    }

    void assignNewIdsRewritesReferences()
    {
        Harness f = extractFragment(sample(), {u"j1"_s, u"j2"_s}, {u"s1"_s});
        assignNewIds(f);
        QSet<QString> oldIds{u"j1"_s, u"j2"_s, u"s1"_s, u"w1"_s, u"w2"_s, u"w3"_s};
        for (const Connector &c : f.connectors)
            QVERIFY(!oldIds.contains(c.id));
        const auto &w1 = f.wires[0];
        const auto &endA = std::get<PinRef>(w1.endA);
        QCOMPARE(endA.connectorId, f.connectors[0].id);
        QCOMPARE(endA.pinId, f.connectors[0].pins[0].id);
        QCOMPARE(std::get<PinRef>(w1.endB).pinId, f.connectors[1].pins[0].id);
        QCOMPARE(std::get<SpliceRef>(f.wires[1].endB).spliceId, f.splices[0].id);
        QVERIFY(f.schematic.placements.count(f.connectors[0].id));
        QVERIFY(f.schematic.placements.count(f.splices[0].id));
        QCOMPARE(std::get<FreeEndRef>(f.wires[2].endB).freeEndId, f.freeEnds[0].id);
        QVERIFY(f.freeEnds[0].id != u"f1"_s);
        QVERIFY(f.schematic.placements.count(f.freeEnds[0].id));
        QCOMPARE(f.schematic.placements.size(), size_t(3));
    }

    // #11: connectionPoints() matches the stored points to the wires really on the item.
    void connectionPointsFollowTheWires()
    {
        Harness h = sample(); // S1 has w2 (J1.2-S1) and w3 (S1-F1)
        const WireEnd s1 = SpliceRef{u"s1"_s};
        using P = ConnectionPoint;
        // Files from before points: one point per wire, in wire order.
        QVERIFY(connectionPoints(h, s1) == (std::vector<P>{P{u"w2"_s, {}}, P{u"w3"_s, {}}}));
        QVERIFY(connectionPoints(h, FreeEndRef{u"f1"_s}) == (std::vector<P>{P{u"w3"_s, {}}}));
        QVERIFY(connectionPoints(h, PinRef{u"j1"_s, u"j1-p1"_s}).empty());
        QVERIFY(connectionPoints(h, SpliceRef{u"nope"_s}).empty());

        // Stored points keep their numbers; w2 on point 3, a planned spare on point 1, an empty
        // spare on point 2. w3 is named by no point: it takes the first spare without circuit
        // text (point 2), not the planned one.
        h.splices[0].points = {P{{}, u"IGN"_s}, P{}, P{u"w2"_s, {}}};
        QVERIFY(connectionPoints(h, s1) == (std::vector<P>{P{{}, u"IGN"_s}, P{u"w3"_s, {}}, P{u"w2"_s, {}}}));

        // A stale id (wire removed or moved away) and a repeated id leave spare points; a wired
        // point drops circuit text (the wire's name is the circuit). With no spare left
        // without text, w3 gets a new point at the end.
        h.splices[0].points = {P{u"gone"_s, u"OLD"_s}, P{u"w2"_s, u"X"_s}, P{u"w2"_s, {}}, P{{}, u"IGN"_s}};
        QVERIFY(connectionPoints(h, s1)
                == (std::vector<P>{P{{}, u"OLD"_s}, P{u"w2"_s, {}}, P{u"w3"_s, {}}, P{{}, u"IGN"_s}}));
        h.splices[0].points = {P{{}, u"IGN"_s}, P{u"w2"_s, {}}};
        QVERIFY(connectionPoints(h, s1) == (std::vector<P>{P{{}, u"IGN"_s}, P{u"w2"_s, {}}, P{u"w3"_s, {}}}));

        // Rows: numbers, circuit (wire name or planned text), far end.
        h.wires[1].name = u"FUEL"_s;
        h.wires[1].circuitId = u"C002"_s;
        const std::vector<ConnectionPointRow> rows = connectionPointRows(h, s1);
        QCOMPARE(rows.size(), size_t(3));
        QCOMPARE(rows[0].number, 1);
        QVERIFY(rows[0].wireId.isEmpty());
        QCOMPARE(rows[0].circuit, u"IGN"_s);
        QCOMPARE(rows[1].wireId, u"w2"_s);
        QCOMPARE(rows[1].circuitId, u"C002"_s);
        QCOMPARE(rows[1].circuit, u"FUEL"_s);
        QCOMPARE(rows[1].wiredTo, u"J1 : 2"_s);
        QCOMPARE(rows[2].wiredTo, describeWireEnd(h, FreeEndRef{u"f1"_s}));
        QVERIFY(rows[1].otherSheet.isEmpty()); // one sheet: no off-sheet tags
        QCOMPARE(connectionPointLines(h, s1).first(), u"1: spare (IGN)"_s);
        QCOMPARE(connectionPointLines(h, s1)[1], u"2: C002 FUEL \u2192 J1 : 2"_s);

        // J1 on a second sheet: w2 is drawn there with an off-sheet tag, and the row says so.
        h.schematic.sheets.push_back(SchematicSheet{u"two"_s, u"Engine"_s, {}});
        h.schematic.placements[u"j1"_s].sheetId = u"two"_s;
        const std::vector<ConnectionPointRow> tagged = connectionPointRows(h, s1);
        QCOMPARE(tagged[1].otherSheet, u"Engine"_s);
        QCOMPARE(connectionPointLines(h, s1)[1], u"2: C002 FUEL \u2192 J1 : 2 (Engine)"_s);
    }

    // #12: flag notes are numbered from 1 in harness order, layout notes only, no gaps.
    void flagNotesAreNumbered()
    {
        Harness h;
        auto note = [](const QString &id, NoteCanvas canvas, bool flag) {
            Note n;
            n.id = id;
            n.canvas = canvas;
            n.text = id.toUpper();
            n.flag = flag;
            return n;
        };
        h.notes = {note(u"a"_s, NoteCanvas::Layout, true), note(u"b"_s, NoteCanvas::Layout, false),
                   note(u"s"_s, NoteCanvas::Schematic, true), note(u"c"_s, NoteCanvas::Layout, true)};
        const QHash<QString, int> numbers = flagNoteNumbers(h);
        QCOMPARE(numbers.size(), 2);
        QCOMPARE(numbers.value(u"a"_s), 1);
        QCOMPARE(numbers.value(u"c"_s), 2); // b is not a flag note, s is on the schematic
        QCOMPARE(flagNotesInOrder(h), (std::vector<std::pair<int, QString>>{{1, u"A"_s}, {2, u"C"_s}}));
        h.notes[0].flag = false; // renumbered without a gap
        QCOMPARE(flagNoteNumbers(h).value(u"c"_s), 1);
    }

    // Paste: points keep the wires that came along (with their new ids); others go spare.
    void assignNewIdsRemapsConnectionPoints()
    {
        Harness h = sample();
        h.splices[0].points = {ConnectionPoint{u"w2"_s, {}}, ConnectionPoint{u"w3"_s, {}}, ConnectionPoint{{}, u"IGN"_s}};
        Harness f = extractFragment(h, {u"j1"_s}, {u"s1"_s}); // w2 comes along, w3 (to F1) does not
        assignNewIds(f);
        const Wire *w2 = nullptr;
        for (const Wire &w : f.wires) {
            if (std::holds_alternative<SpliceRef>(w.endB) && std::holds_alternative<PinRef>(w.endA))
                w2 = &w;
        }
        QVERIFY(w2);
        QCOMPARE(f.splices[0].points.size(), size_t(3));
        QCOMPARE(f.splices[0].points[0].wireId, w2->id);
        QCOMPARE(f.splices[0].points[2].circuitText, u"IGN"_s);
        const bool w3Along = std::any_of(f.wires.begin(), f.wires.end(), [&](const Wire &w) {
            return w.id == f.splices[0].points[1].wireId;
        });
        QVERIFY(f.splices[0].points[1].wireId.isEmpty() || w3Along);
    }

    // pruneCables drops missing conductors, clears a missing shield and removes a cable left
    // with fewer than two conductors.
    void pruneCablesKeepsCablesValid()
    {
        Harness h = sample();
        h.cables = {cable(u"cb1"_s, u"TP"_s, {u"w1"_s, u"w2"_s, u"w3"_s}),
                    cable(u"cb2"_s, u"PAIR"_s, {u"w1"_s, u"w2"_s})};
        h.cables[0].shieldWireId = u"gone"_s;
        std::erase_if(h.wires, [](const Wire &w) { return w.id == u"w2"_s; });
        pruneCables(h);
        QCOMPARE(h.cables.size(), size_t(1)); // cb2 kept only w1
        QCOMPARE(h.cables[0].id, u"cb1"_s);
        QCOMPARE(h.cables[0].wireIds, (std::vector<QString>{u"w1"_s, u"w3"_s}));
        QVERIFY(!h.cables[0].shielded());
        QCOMPARE(cablesOfWire(h, u"w3"_s).size(), size_t(1));
        QVERIFY(cablesOfWire(h, u"w2"_s).empty());
    }

    // A copied cable keeps the conductors and shield that came along, with the new wire ids.
    void fragmentCopiesCablesOfCopiedWires()
    {
        Harness h = sample();
        // Pair w2 + w3 shielded by w1; a second cable w1 + w2.
        Cable pair = cable(u"cb1"_s, u"TP"_s, {u"w2"_s, u"w3"_s});
        pair.shieldWireId = u"w1"_s;
        h.cables = {pair, cable(u"cb2"_s, u"X"_s, {u"w1"_s, u"w2"_s})};
        // J1 + S1 copies w2 and w3 only (w1 goes to J2): cb1 loses its shield, cb2 is left
        // with one conductor and is not copied.
        Harness f = extractFragment(h, {u"j1"_s}, {u"s1"_s});
        QCOMPARE(f.cables.size(), size_t(1));
        QCOMPARE(f.cables[0].wireIds, (std::vector<QString>{u"w2"_s, u"w3"_s}));
        QVERIFY(!f.cables[0].shielded());
        assignNewIds(f);
        QVERIFY(f.cables[0].id != u"cb1"_s);
        QCOMPARE(f.cables[0].wireIds, (std::vector<QString>{f.wires[0].id, f.wires[1].id}));
        QVERIFY(!f.cables[0].shielded());

        // Copying everything keeps the shield, remapped.
        Harness all = extractFragment(h, {u"j1"_s, u"j2"_s}, {u"s1"_s});
        assignNewIds(all);
        QCOMPARE(all.cables.size(), size_t(2));
        QCOMPARE(all.cables[0].shieldWireId, all.wires[0].id);
    }

    void fillEmptyCircuitTextCopiesIntoEmptyPin()
    {
        // w1 joins J1.1 and J2.1. Text only on J1.1 -> J2.1 gets "IGN"; J1 is untouched.
        // w1 already has the name "5V", so the name stays.
        Harness h = sample();
        h.connectors[0].pins[0].circuitText = u"IGN"_s;
        const CircuitTextFill fill = fillEmptyCircuitText(h, {u"w1"_s});
        QCOMPARE(h.connectors[1].pins[0].circuitText, u"IGN"_s);
        QCOMPARE(h.connectors[0].pins[0].circuitText, u"IGN"_s);
        QCOMPARE(h.wires[0].name, u"5V"_s);
        QCOMPARE(fill.connectorIds, QSet<QString>{u"j2"_s});
        QVERIFY(fill.wireIds.isEmpty());

        // Same from the other side: text only on J2.1 -> J1.1 gets it.
        Harness h2 = sample();
        h2.connectors[1].pins[0].circuitText = u"GND"_s;
        QCOMPARE(fillEmptyCircuitText(h2, {u"w1"_s}).connectorIds, QSet<QString>{u"j1"_s});
        QCOMPARE(h2.connectors[0].pins[0].circuitText, u"GND"_s);
    }

    // "N/C" is no circuit: wired up, the pin takes the other end's text and the wire is not called N/C.
    void fillEmptyCircuitTextPassesOverNoConnect()
    {
        auto make = [](const QString &a, const QString &b) {
            Harness h;
            for (const auto &[id, text] : {std::pair{u"a"_s, a}, {u"b"_s, b}}) {
                Connector c;
                c.id = id;
                c.pins.resize(1);
                c.pins[0].id = id + u"1"_s;
                c.pins[0].circuitText = text;
                h.connectors.push_back(c);
            }
            Wire w;
            w.id = u"w"_s;
            w.endA = PinRef{u"a"_s, u"a1"_s};
            w.endB = PinRef{u"b"_s, u"b1"_s};
            h.wires = {w};
            return h;
        };
        Harness h = make(u"N/C"_s, u"Fan"_s);
        fillEmptyCircuitText(h, {u"w"_s});
        QCOMPARE(h.connectors[0].pins[0].circuitText, u"Fan"_s);
        QCOMPARE(h.wires[0].name, u"Fan"_s);
        h = make(u"N/C"_s, u"Fan"_s);
        h.connectors[0].pinoutLocked = true; // its own text stays
        fillEmptyCircuitText(h, {u"w"_s});
        QCOMPARE(h.connectors[0].pins[0].circuitText, u"N/C"_s);
        QCOMPARE(h.wires[0].name, u"Fan"_s);
        h = make(u"N/C"_s, QString());
        fillEmptyCircuitText(h, {u"w"_s});
        QCOMPARE(h.connectors[1].pins[0].circuitText, QString());
        QCOMPARE(h.wires[0].name, QString());
    }

    void fillEmptyCircuitTextNeverOverwrites()
    {
        // Both pins have text (user renamed one side): nothing changes.
        Harness h = sample();
        h.connectors[0].pins[0].circuitText = u"IGN"_s;
        h.connectors[1].pins[0].circuitText = u"IGN SW"_s;
        const Harness before = h;
        const CircuitTextFill fill = fillEmptyCircuitText(h, {u"w1"_s});
        QVERIFY(fill.connectorIds.isEmpty());
        QVERIFY(fill.wireIds.isEmpty());
        QCOMPARE(h, before);

        // Neither pin has text: nothing to copy, and the name "5V" is not pushed onto pins.
        Harness empty = sample();
        QVERIFY(fillEmptyCircuitText(empty, {u"w1"_s}).connectorIds.isEmpty());
        QCOMPARE(empty, sample());
    }

    void fillEmptyCircuitTextNamesUnnamedWire()
    {
        // w2 joins J1.2 and splice S1 and has no name: it takes "SIG" from J1.2.
        // w3 (S1 to flying lead) is in the same net through S1, so it is named "SIG" too.
        // Unknown wire ids are skipped. No pins are empty, so no connector changes.
        Harness h = sample();
        h.connectors[0].pins[1].circuitText = u"SIG"_s;
        const CircuitTextFill fill = fillEmptyCircuitText(h, {u"w2"_s, u"nope"_s});
        QCOMPARE(h.wires[1].name, u"SIG"_s);
        QCOMPARE(h.wires[2].name, u"SIG"_s);
        QCOMPARE(fill.wireIds, (QSet<QString>{u"w2"_s, u"w3"_s}));
        QVERIFY(fill.connectorIds.isEmpty());

        // No pin text anywhere in the net (w3 + w2): nothing changes.
        Harness empty = sample();
        QVERIFY(fillEmptyCircuitText(empty, {u"w3"_s}).wireIds.isEmpty());
        QCOMPARE(empty, sample());
    }

    void fillEmptyCircuitTextCrossesSplice()
    {
        // J1.2 -w2- S1 -w4- J3.1 and S1 -w5- J4.1. Text "POWER" on J1.2 only.
        // Drawing w4 (S1 to J3.1) must reach J1.2 through S1: J3.1 and J4.1 get
        // "POWER"; unnamed w2, w3, w4, w5 are named "POWER"; J1 itself is unchanged.
        Harness h = sample();
        h.connectors.push_back(connector(u"j3"_s, u"J3"_s, 1));
        h.connectors.push_back(connector(u"j4"_s, u"J4"_s, 1));
        h.wires.push_back(wire(u"w4"_s, SpliceRef{u"s1"_s}, PinRef{u"j3"_s, u"j3-p1"_s}));
        h.wires.push_back(wire(u"w5"_s, PinRef{u"j4"_s, u"j4-p1"_s}, SpliceRef{u"s1"_s}));
        h.connectors[0].pins[1].circuitText = u"POWER"_s;
        const CircuitTextFill fill = fillEmptyCircuitText(h, {u"w4"_s});
        QCOMPARE(h.connectors[2].pins[0].circuitText, u"POWER"_s);
        QCOMPARE(h.connectors[3].pins[0].circuitText, u"POWER"_s);
        QCOMPARE(fill.connectorIds, (QSet<QString>{u"j3"_s, u"j4"_s}));
        QCOMPARE(fill.wireIds, (QSet<QString>{u"w2"_s, u"w3"_s, u"w4"_s, u"w5"_s}));
        QCOMPARE(h.wires[3].name, u"POWER"_s);
        // w1 (J1.1 to J2.1) is not on S1: untouched.
        QVERIFY(h.connectors[1].pins[0].circuitText.isEmpty());

        // A renamed pin in the net is never overwritten: J3.1 "POWER B" stays, and an
        // unnamed wire on it takes its own pin's text rather than the net's.
        Harness r = sample();
        r.connectors.push_back(connector(u"j3"_s, u"J3"_s, 1));
        r.wires.push_back(wire(u"w4"_s, SpliceRef{u"s1"_s}, PinRef{u"j3"_s, u"j3-p1"_s}));
        r.connectors[0].pins[1].circuitText = u"POWER"_s;
        r.connectors[2].pins[0].circuitText = u"POWER B"_s;
        fillEmptyCircuitText(r, {u"w2"_s});
        QCOMPARE(r.connectors[2].pins[0].circuitText, u"POWER B"_s);
        QCOMPARE(r.wires[3].name, u"POWER B"_s);
        QCOMPARE(r.wires[1].name, u"POWER"_s);
    }

    void renameCircuitTextFollowsAcrossTheNet()
    {
        // J1.2 -w2- S1 -w3- flying lead, plus S1 -w4- J3.1 and S1 -w5- J4.1.
        // J1.2, J3.1 have "POWER"; J4.1 was renamed "POWER B"; w2, w4 are named "POWER",
        // w5 "AUX", w3 is unnamed. Renaming "POWER" to "12V+" from w2:
        // J1.2 and J3.1 -> "12V+" (connectors j1, j3); J4.1 keeps "POWER B";
        // w2, w4 -> "12V+"; w5 keeps "AUX"; unnamed w3 stays unnamed.
        Harness h = sample();
        h.connectors.push_back(connector(u"j3"_s, u"J3"_s, 1));
        h.connectors.push_back(connector(u"j4"_s, u"J4"_s, 1));
        h.wires.push_back(wire(u"w4"_s, SpliceRef{u"s1"_s}, PinRef{u"j3"_s, u"j3-p1"_s}));
        h.wires.push_back(wire(u"w5"_s, PinRef{u"j4"_s, u"j4-p1"_s}, SpliceRef{u"s1"_s}));
        h.connectors[0].pins[1].circuitText = u"POWER"_s;
        h.connectors[2].pins[0].circuitText = u"POWER"_s;
        h.connectors[3].pins[0].circuitText = u"POWER B"_s;
        h.wires[1].name = u"POWER"_s;
        h.wires[3].name = u"POWER"_s;
        h.wires[4].name = u"AUX"_s;
        const CircuitTextFill fill = renameCircuitText(h, {u"w2"_s}, u"POWER"_s, u"12V+"_s);
        QCOMPARE(h.connectors[0].pins[1].circuitText, u"12V+"_s);
        QCOMPARE(h.connectors[2].pins[0].circuitText, u"12V+"_s);
        QCOMPARE(h.connectors[3].pins[0].circuitText, u"POWER B"_s);
        QCOMPARE(h.wires[1].name, u"12V+"_s);
        QCOMPARE(h.wires[3].name, u"12V+"_s);
        QCOMPARE(h.wires[4].name, u"AUX"_s);
        QVERIFY(h.wires[2].name.isEmpty());
        QCOMPARE(fill.connectorIds, (QSet<QString>{u"j1"_s, u"j3"_s}));
        QCOMPARE(fill.wireIds, (QSet<QString>{u"w2"_s, u"w4"_s}));
        // w1 (J1.1 to J2.1) is not on S1: untouched.
        QCOMPARE(h.wires[0].name, u"5V"_s);

        // Empty or equal texts rename nothing.
        const Harness before = h;
        QVERIFY(renameCircuitText(h, {u"w2"_s}, u"12V+"_s, {}).wireIds.isEmpty());
        QVERIFY(renameCircuitText(h, {u"w2"_s}, {}, u"X"_s).wireIds.isEmpty());
        QVERIFY(renameCircuitText(h, {u"w2"_s}, u"12V+"_s, u"12V+"_s).wireIds.isEmpty());
        QCOMPARE(h, before);
    }
};

QTEST_GUILESS_MAIN(TestModelOps)
#include "tst_modelops.moc"
