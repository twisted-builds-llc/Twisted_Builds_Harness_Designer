// SPDX-License-Identifier: GPL-3.0-or-later
#include "SampleHarness.h"
#include "calc/Bundle.h"
#include "calc/Highlight.h"
#include "calc/Protection.h"
#include "io/HarnessJson.h"
#include "model/Library.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTest>

using namespace tbh;
using namespace tbh::calc;
using namespace tbh::testing;

namespace {

Library library()
{
    Library lib;
    lib.wireTypes = {WireType{u"gxl"_s, u"GXL"_s,
                              {{Gauge{18, GaugeSystem::Awg}, 2.0}, {Gauge{20, GaugeSystem::Awg}, 1.5}}, false, {}}};
    auto sleeve = [](const QString &id, const QString &family, SleevingKind kind, double id_,
                     std::optional<double> recovered = std::nullopt) {
        return Sleeving{id, family, kind, id, id_, recovered, false, {}};
    };
    lib.sleevings = {sleeve(u"pet-6"_s, u"PET"_s, SleevingKind::Braided, 6.4),
                     sleeve(u"pet-3"_s, u"PET"_s, SleevingKind::Braided, 3.2),
                     sleeve(u"pet-9"_s, u"PET"_s, SleevingKind::Braided, 9.5),
                     sleeve(u"hs-5"_s, u"Shrink"_s, SleevingKind::HeatShrink, 4.8, 2.4),
                     sleeve(u"hs-6"_s, u"Shrink"_s, SleevingKind::HeatShrink, 6.4, 3.2)};
    return lib;
}

// sample(): w1 ecu1-sensor1, w2 ecu2-splice, w3 splice-flying lead, w4 ecu3-sensor2,
// w5 ecu4-lamp1 (unrouted). Give w1, w2, w4 GXL ODs 2.0, 2.0, 1.5.
Harness sampleWithTypes()
{
    Harness h = sample();
    for (const char *id : {"w1", "w2", "w4"}) {
        for (Wire &w : h.wires) {
            if (w.id == QLatin1StringView(id)) {
                w.wireTypeId = u"gxl"_s;
                w.gauge = Gauge{QLatin1StringView(id) == "w4" ? 20.0 : 18.0, GaugeSystem::Awg};
            }
        }
    }
    return h;
}

// sampleWithTypes() with w3 GXL 18 too and an Auto heat shrink covering on its splice:
// D = sqrt((4 + 4) / 0.5) = 4.0, margin 10 %.
Harness coveredSplice()
{
    Harness h = sampleWithTypes();
    for (Wire &w : h.wires)
        if (w.id == u"w3"_s) {
            w.wireTypeId = u"gxl"_s;
            w.gauge = Gauge{18, GaugeSystem::Awg};
        }
    h.settings.packingFactor = 0.5;
    h.settings.sleevingDiameterMarginPercent = 10;
    h.splices[0].covering.kind = SpliceCoveringKind::HeatShrink;
    return h;
}

} // namespace

class TestBundle : public QObject
{
    Q_OBJECT

private slots:
    void estimatedOuterDiameter()
    {
        // 36 AWG: solid 0.127 mm; 0.127 * 1.15 + 1.0 = 1.14605 mm.
        QCOMPARE(estimatedOuterDiameterMm(Gauge{36, GaugeSystem::Awg}), 1.14605);
        // 18 AWG: 0.127 * 92^(18/39) = 1.02362 mm; * 1.15 + 1.0 = 2.17716 mm.
        QVERIFY(std::abs(estimatedOuterDiameterMm(Gauge{18, GaugeSystem::Awg}) - 2.17716) < 1e-4);
        // 1.0 mm2: sqrt(4 / pi) = 1.12838 mm; * 1.15 + 1.0 = 2.29764 mm.
        QVERIFY(std::abs(estimatedOuterDiameterMm(Gauge{1.0, GaugeSystem::Mm2}) - 2.29764) < 1e-4);
    }

    void wireDiameterFromLibraryOrEstimate()
    {
        const Library lib = library();
        Wire w;
        w.wireTypeId = u"gxl"_s;
        w.gauge = Gauge{18, GaugeSystem::Awg};
        QCOMPARE(wireOuterDiameter(lib, w).odMm, 2.0);
        QVERIFY(!wireOuterDiameter(lib, w).estimated);
        w.gauge = Gauge{14, GaugeSystem::Awg}; // not in the table
        QVERIFY(wireOuterDiameter(lib, w).estimated);
        w.wireTypeId.clear(); // no type
        QVERIFY(wireOuterDiameter(lib, w).estimated);
    }

    void bundleDiameterHandCalculated()
    {
        Harness h = sampleWithTypes();
        const Library lib = library();
        // seg1 carries w1, w2, w4: d = 2.0, 2.0, 1.5.
        // sum d^2 = 4 + 4 + 2.25 = 10.25; / 0.70 = 14.642857; sqrt = 3.826599 mm.
        const auto usage = wiresBySegment(h, LayoutGraph(h));
        BundleDiameter b = bundleDiameter(h, lib, usage.value(u"seg1"_s));
        QCOMPARE(b.wireCount, 3);
        QVERIFY(b.estimatedWireIds.empty());
        QVERIFY(std::abs(b.diameterMm - 3.826599) < 1e-6);

        // Packing factor 1.0: sqrt(10.25) = 3.201562 mm.
        h.settings.packingFactor = 1.0;
        b = bundleDiameter(h, lib, usage.value(u"seg1"_s));
        QVERIFY(std::abs(b.diameterMm - 3.201562) < 1e-6);

        // seg4 carries w3 (no wire type): estimated and flagged.
        b = bundleDiameter(h, lib, usage.value(u"seg4"_s));
        QCOMPARE(b.estimatedWireIds, (std::vector<QString>{u"w3"_s}));

        QCOMPARE(bundleDiameter(h, lib, {}).diameterMm, 0.0);
    }

    // A bought cable with all its conductors on the segment counts as its jacket; a built
    // cable's shield wire is not counted.
    void cablesInTheBundle()
    {
        Harness h = sampleWithTypes();
        const Library lib = library();
        const auto usage = wiresBySegment(h, LayoutGraph(h));
        Cable cb = cable(u"cb"_s, u"CAN"_s, {u"w1"_s, u"w2"_s});
        cb.source = CableSource::Bought;
        cb.jacketOdMm = 4.5;
        h.cables = {cb};
        // seg1: jacket 4.5 + w4 1.5: (20.25 + 2.25) / 0.70 = 32.142857; sqrt = 5.669467 mm.
        BundleDiameter b = bundleDiameter(h, lib, usage.value(u"seg1"_s));
        QCOMPARE(b.wireCount, 3);
        QVERIFY(std::abs(b.diameterMm - 5.669467) < 1e-6);
        // seg3 carries w2 only (w1 is not there): w2 counts as a wire, 2.0 / sqrt(0.7).
        b = bundleDiameter(h, lib, usage.value(u"seg3"_s));
        QVERIFY(std::abs(b.diameterMm - 2.0 / std::sqrt(0.7)) < 1e-9);
        // Without a jacket diameter its wires count one by one (3.826599, as above).
        h.cables[0].jacketOdMm.reset();
        b = bundleDiameter(h, lib, usage.value(u"seg1"_s));
        QVERIFY(std::abs(b.diameterMm - 3.826599) < 1e-6);
        // Built pair w1 + w2 shielded by w4: 4 + 4 = 8; / 0.70 = 11.428571; sqrt = 3.380617 mm.
        h.cables[0].source = CableSource::Built;
        h.cables[0].shieldWireId = u"w4"_s;
        b = bundleDiameter(h, lib, usage.value(u"seg1"_s));
        QCOMPARE(b.wireCount, 2);
        QVERIFY(std::abs(b.diameterMm - 3.380617) < 1e-6);
    }

    void gaugeChangeChangesDiameter()
    {
        // w4 from 20 AWG (1.5) to 18 AWG (2.0): sum 12; / 0.7 = 17.142857; sqrt = 4.140393 mm.
        Harness h = sampleWithTypes();
        h.wires[3].gauge = Gauge{18, GaugeSystem::Awg};
        const auto usage = wiresBySegment(h, LayoutGraph(h));
        QVERIFY(std::abs(bundleDiameter(h, library(), usage.value(u"seg1"_s)).diameterMm - 4.140393) < 1e-6);
    }

    void sleevingRecommendation()
    {
        const Library lib = library();
        // D 3.8266 + 10 % = 4.2093 required: 3.2 too small, 6.4 is the smallest that fits.
        SleevingRecommendation r = recommendSleeving(lib, u"PET"_s, 3.826599, 10);
        QVERIFY(r.sleeving);
        QCOMPARE(r.sleeving->id, u"pet-6"_s);
        QVERIFY(std::abs(r.requiredInnerDiameterMm - 4.2092589) < 1e-6);
        QCOMPARE(r.fit, SleevingFit::Fits);
        // D 2.8 + 10 % = 3.08: 3.2 fits.
        QCOMPARE(recommendSleeving(lib, u"PET"_s, 2.8, 10).sleeving->id, u"pet-3"_s);
        // Exactly the required size counts as fitting: 3.2 / 1.1 = 2.909...
        QCOMPARE(recommendSleeving(lib, u"PET"_s, 3.2 / 1.1, 10).sleeving->id, u"pet-3"_s);
        // Nothing big enough.
        r = recommendSleeving(lib, u"PET"_s, 10.0, 10);
        QVERIFY(!r.sleeving);
        QCOMPARE(r.fit, SleevingFit::TooSmall);
        // Unknown family.
        QVERIFY(!recommendSleeving(lib, u"Nope"_s, 1.0, 10).sleeving);
    }

    void heatShrink()
    {
        const Library lib = library();
        // D 2.0 + 10 % = 2.2: 4.8 supplied fits over, but recovers only to 2.4 > 2.0: warn.
        SleevingRecommendation r = recommendSleeving(lib, u"Shrink"_s, 2.0, 10);
        QCOMPARE(r.sleeving->id, u"hs-5"_s);
        QCOMPARE(r.fit, SleevingFit::ShrinkTooLoose);
        // D 3.0: 4.8 fits over (3.3 needed) and recovers to 2.4 <= 3.0.
        r = recommendSleeving(lib, u"Shrink"_s, 3.0, 10);
        QCOMPARE(r.fit, SleevingFit::Fits);
        QCOMPARE(checkSleeving(*lib.sleeving(u"pet-3"_s), 3.0, 10), SleevingFit::TooSmall);
    }

    // Splice covering (Phase 12, Dale): a splice's heat shrink is a chosen part or Auto, the
    // smallest heat shrink (of the splice's adhesive-lined / standard / either choice) that
    // goes over the wires at the splice and grips them. Hand-worked: sample() splice s1 has
    // w2 and w3, both GXL 18 (OD 2.0); packing factor 0.5: D = sqrt((4 + 4) / 0.5) = 4.0;
    // margin 10 %: 4.4 needed. hs-5 4.8 / 2.4 fits (2.4 <= 4.0); hs-6 and ahs-6 6.4 / 3.2
    // fit too but are larger; ahs-6 is the only adhesive-lined one.
    void spliceCoveringPick()
    {
        Library lib = library();
        Sleeving adhesive{u"ahs-6"_s, u"Shrink, adhesive"_s, SleevingKind::HeatShrink, u"1/4 in"_s, 6.4, 3.2, false, {}};
        adhesive.adhesiveLined = true;
        lib.sleevings.push_back(adhesive);
        Harness h = sampleWithTypes();
        for (Wire &w : h.wires)
            if (w.id == u"w3"_s) {
                w.wireTypeId = u"gxl"_s;
                w.gauge = Gauge{18, GaugeSystem::Awg};
            }
        h.settings.packingFactor = 0.5;
        h.settings.sleevingDiameterMarginPercent = 10;
        Splice &s = h.splices[0];
        QCOMPARE(spliceCoveringPart(h, lib, s).sleeving, nullptr); // no covering

        s.covering.kind = SpliceCoveringKind::HeatShrink; // Auto, either kind
        SpliceCoveringPick pick = spliceCoveringPart(h, lib, s);
        QVERIFY(std::abs(pick.bundleMm - 4.0) < 1e-9);
        QVERIFY(pick.automatic);
        QCOMPARE(pick.sleeving->id, u"hs-5"_s);
        QCOMPARE(pick.fit, SleevingFit::Fits);
        s.covering.autoPick = ShrinkPick::AdhesiveLined;
        QCOMPARE(spliceCoveringPart(h, lib, s).sleeving->id, u"ahs-6"_s);
        s.covering.autoPick = ShrinkPick::Standard;
        QCOMPARE(spliceCoveringPart(h, lib, s).sleeving->id, u"hs-5"_s);
        // Auto never picks one that is too loose when shrunk: D 2.0 (packing 2.0): hs-5
        // recovers to 2.4 > 2.0, every other is looser: none.
        h.settings.packingFactor = 2.0;
        pick = spliceCoveringPart(h, lib, s);
        QCOMPARE(pick.sleeving, nullptr);
        QCOMPARE(pick.fit, SleevingFit::ShrinkTooLoose);
        // Nothing goes over D 8.94 (packing 0.1): none, too small.
        h.settings.packingFactor = 0.1;
        QCOMPARE(spliceCoveringPart(h, lib, s).fit, SleevingFit::TooSmall);
        // A chosen part is used as chosen, and checked.
        s.covering.sleevingId = u"hs-6"_s;
        pick = spliceCoveringPart(h, lib, s);
        QVERIFY(!pick.automatic);
        QCOMPARE(pick.sleeving->id, u"hs-6"_s);
        QCOMPARE(pick.fit, SleevingFit::TooSmall);
        // Tape / Other: the chosen library part, not fitted; none chosen = typed text only.
        s.covering = SpliceCovering{SpliceCoveringKind::Tape, u"pet-6"_s, {}, 25.4, ShrinkPick::Either};
        pick = spliceCoveringPart(h, lib, s);
        QCOMPARE(pick.sleeving->id, u"pet-6"_s);
        QCOMPARE(pick.fit, SleevingFit::Fits);
        s.covering = SpliceCovering{SpliceCoveringKind::Other, {}, u"Liquid tape"_s, 25.4, ShrinkPick::Either};
        QCOMPARE(spliceCoveringPart(h, lib, s).sleeving, nullptr);
    }

    // The covering goes along in the file: a chosen part of any kind, and the heat shrink Auto
    // picked, so the drawing opens the same where the library has neither. Same numbers as
    // spliceCoveringPick(): D 4.0, Auto picks hs-5.
    void spliceCoveringIsEmbedded()
    {
        const Library lib = library();
        Harness h = coveredSplice();
        auto ids = [&] {
            QStringList list;
            for (const Sleeving &s : usedLibraryEntries(h, lib).sleevings)
                list << s.id;
            return list;
        };
        QCOMPARE(ids(), QStringList{u"hs-5"_s}); // Auto
        h.splices[0].covering.sleevingId = u"hs-6"_s;
        QCOMPARE(ids(), QStringList{u"hs-6"_s});
        h.splices[0].covering.kind = SpliceCoveringKind::Tape;
        h.splices[0].covering.sleevingId = u"pet-6"_s;
        QCOMPARE(ids(), QStringList{u"pet-6"_s});
        h.splices[0].covering = {};
        QCOMPARE(ids(), QStringList());
    }

    // Dale: heat shrink is at least as large as the splice, across and along; a warning if
    // less. The splice's own size is typed (optional). D 4.0 (wires), margin 10 %.
    void spliceCoveringAgainstTheSpliceSize()
    {
        const Library lib = library();
        Harness h = coveredSplice();
        Splice &s = h.splices[0];
        auto messages = [&] {
            QStringList list;
            for (const Problem &p : findProblems(h, lib))
                if (p.kind == Problem::Kind::SpliceCoveringFit) {
                    if (p.itemId != u"sp"_s || p.error)
                        list << u"wrong item or an error"_s;
                    list << p.message;
                }
            return list;
        };
        QCOMPARE(messages(), QStringList()); // no size typed: hs-5 (4.8) fits the wires
        s.bodyDiameterMm = 4.8; // the same size as hs-5: allowed, the margin is for the wires
        QCOMPARE(spliceCoveringPart(h, lib, s).sleeving->id, u"hs-5"_s);
        s.bodyDiameterMm = 4.9; // over hs-5: Auto takes hs-6 (6.4 / 3.2)
        QCOMPARE(spliceCoveringPart(h, lib, s).sleeving->id, u"hs-6"_s);
        QCOMPARE(messages(), QStringList());
        s.covering.sleevingId = u"hs-5"_s; // chosen, too small for the splice
        QCOMPARE(spliceCoveringPart(h, lib, s).fit, SleevingFit::TooSmall);
        QCOMPARE(messages().size(), 1);
        QVERIFY2(messages()[0].contains(u"S1"_s) && messages()[0].contains(u"too small"_s), qPrintable(messages()[0]));
        s.covering.sleevingId.clear();
        s.bodyDiameterMm = 50; // nothing goes over it
        QCOMPARE(messages().size(), 1);
        QVERIFY2(messages()[0].contains(u"no heat shrink"_s), qPrintable(messages()[0]));
        // A thick splice on thin wires: gripping the splice is enough. D 2.0 (packing 2.0):
        // hs-5 recovers to 2.4 > 2.0, but <= the splice's 3.0.
        s.bodyDiameterMm = 3.0;
        h.settings.packingFactor = 2.0;
        QCOMPARE(spliceCoveringPart(h, lib, s).sleeving->id, u"hs-5"_s);
        h.settings.packingFactor = 0.5;

        // #47: the library part's size counts where none is typed on the splice; a typed one wins.
        Library withPart = lib;
        SplicePart part;
        part.partNumber = s.partNumber = u"B22"_s;
        part.outerDiameterMm = 4.9; // over hs-5, as above
        part.lengthMm = 30;         // longer than the 25.4 piece
        withPart.spliceParts = {part};
        s.bodyDiameterMm.reset();
        QCOMPARE(spliceCoveringPart(h, withPart, s).sleeving->id, u"hs-6"_s);
        QVERIFY(spliceCoveringPart(h, withPart, s).tooShort);
        s.bodyDiameterMm = 4.8;
        s.bodyLengthMm = 20;
        QCOMPARE(spliceCoveringPart(h, withPart, s).sleeving->id, u"hs-5"_s);
        QVERIFY(!spliceCoveringPart(h, withPart, s).tooShort);
        s.bodyLengthMm.reset();
        s.bodyDiameterMm = 3.0;
        s.partNumber.clear();

        // Length: 25.4 on a 25.4 splice is enough; a longer splice is a warning of its own.
        s.bodyLengthMm = 25.4;
        QCOMPARE(messages(), QStringList());
        s.bodyLengthMm = 30;
        QVERIFY(spliceCoveringPart(h, lib, s).tooShort);
        QCOMPARE(messages().size(), 1);
        QVERIFY2(messages()[0].contains(u"shorter than the splice"_s), qPrintable(messages()[0]));
        s.covering.kind = SpliceCoveringKind::Tape; // tape is wrapped: not checked
        QCOMPARE(messages(), QStringList());
        // A splice nothing is wired to yet, or without a covering, says nothing.
        s.covering.kind = SpliceCoveringKind::None;
        QCOMPARE(messages(), QStringList());
        s.covering.kind = SpliceCoveringKind::HeatShrink;
        s.bodyDiameterMm.reset();
        s.bodyLengthMm.reset();
        h.wires.clear();
        QCOMPARE(messages(), QStringList());
    }

    void sleevingTooSmallIsAProblem()
    {
        Harness h = sampleWithTypes();
        h.layoutSegments[0].sleevingId = u"pet-3"_s; // 3.2 < 4.21 needed
        const auto problems = findProblems(h, library());
        const bool flagged = std::any_of(problems.begin(), problems.end(), [](const Problem &p) {
            return p.kind == Problem::Kind::SleevingTooSmall && p.itemId == u"seg1"_s;
        });
        QVERIFY(flagged);
    }

    void protectionLayers()
    {
        // Where a layer sits on a 1000 mm segment, from nodeA:
        ProtectionLayer layer;
        auto span = [&] { return protectionSpan(layer, 1000); };
        QCOMPARE(span().startMm, 0.0); // whole segment
        QCOMPARE(span().endMm, 1000.0);
        layer.offsetMm = 100;
        layer.lengthMm = 300; // 100 .. 400
        QCOMPARE(span().startMm, 100.0);
        QCOMPARE(span().endMm, 400.0);
        layer.fromNodeB = true; // ends 100 from B at 900, starts 300 before: 600 .. 900
        QCOMPARE(span().startMm, 600.0);
        QCOMPARE(span().endMm, 900.0);
        layer.lengthMm.reset(); // from 900 back to A
        QCOMPARE(span().startMm, 0.0);
        QCOMPARE(span().endMm, 900.0);
        QVERIFY(spanFits(span(), 1000));
        layer.fromNodeB = false;
        layer.offsetMm = 900;
        layer.lengthMm = 200; // 900 .. 1100: past the end (0.5 mm allowed)
        QVERIFY(!spanFits(span(), 1000));
        layer.lengthMm = 100.4; // 900 .. 1000.4
        QVERIFY(spanFits(span(), 1000));
        layer.lengthMm = 0;
        QVERIFY(!spanFits(span(), 1000));
        // Cut length: the covered length, or the one typed in.
        layer.lengthMm = 250;
        QCOMPARE(protectionCutLengthMm(layer, 1000), 250.0);
        layer.cutLengthMm = 270;
        QCOMPARE(protectionCutLengthMm(layer, 1000), 270.0);

        // seg1 (300 mm) carries w1, w2, w4: D = sqrt((4 + 4 + 2.25) / 0.7) = 3.8266 mm, so a
        // sleeve needs 3.8266 * 1.10 = 4.2093 mm inside.
        Harness h = sampleWithTypes();
        LayoutSegment &seg = h.layoutSegments[0];
        QCOMPARE(seg.lengthMm, 300.0);
        auto make = [](const QString &id, const QString &sleeving) {
            ProtectionLayer l;
            l.id = id;
            l.sleevingId = sleeving;
            return l;
        };
        ProtectionLayer fits = make(u"l1"_s, u"pet-6"_s); // 6.4 >= 4.2093
        ProtectionLayer small = make(u"l2"_s, u"pet-3"_s); // 3.2 < 4.2093
        small.fromNodeB = true;
        small.lengthMm = 100;
        ProtectionLayer outside = make(u"l3"_s, u"pet-9"_s); // 250 .. 350 on 300 mm
        outside.offsetMm = 250;
        outside.lengthMm = 100;
        ProtectionLayer measured = make(u"l4"_s, u"pet-6"_s); // over 6.0 measured: needs 6.6 > 6.4
        measured.underMm = 6.0;
        seg.protectionLayers = {fits, small, outside, measured};
        const Library lib = library();
        QCOMPARE(checkProtectionLayer(fits, *lib.sleeving(u"pet-6"_s), 3.8266, 10), SleevingFit::Fits);
        QCOMPARE(checkProtectionLayer(measured, *lib.sleeving(u"pet-6"_s), 3.8266, 10), SleevingFit::TooSmall);
        QStringList messages;
        for (const Problem &p : findProblems(h, lib)) {
            if (p.itemId == u"seg1"_s)
                messages << p.message;
        }
        const QString name = seg.label.isEmpty() ? u"(unlabeled)"_s : seg.label;
        QCOMPARE(messages, (QStringList{
                               u"Layer 2 (PET pet-3) on segment %1 is too small for its bundle."_s.arg(name),
                               u"Layer 3 (PET pet-9) on segment %1 does not fit within the segment's length."_s.arg(name),
                               u"Layer 4 (PET pet-6) on segment %1 is too small for the measured diameter under it."_s.arg(name)}));

        // Their sleeving is embedded on save, and they round-trip.
        const Library used = usedLibraryEntries(h, lib);
        QCOMPARE(used.sleevings.size(), size_t(3)); // pet-6, pet-3, pet-9
        h.layoutSegments[0].protectionLayers[1].cutLengthMm = 110;
        h.layoutSegments[0].protectionLayers[1].cutLengthReason = u"overlap at the splice"_s;
        h.layoutSegments[0].protectionLayers[0].extra[u"future"_s] = true;
        QString error;
        const auto back = io::deserializeHarness(io::serializeHarness(h), &error);
        QVERIFY2(back, qPrintable(error));
        QCOMPARE(back->layoutSegments[0].protectionLayers, h.layoutSegments[0].protectionLayers);
        QVERIFY(back->layoutSegments[1].protectionLayers.empty());
    }

    void highlightFromConnector()
    {
        const Harness h = sample();
        HighlightSeed seed;
        seed.connectors = {u"sensor"_s};
        const HighlightSet s = relatedItems(h, LayoutGraph(h), seed);
        // sensor's wires w1 and w4 run ecu - n1 - seg1 - n2 - seg2 - n3 - sensor.
        QCOMPARE(s.wires, (QSet<QString>{u"w1"_s, u"w4"_s}));
        QCOMPARE(s.connectors, (QSet<QString>{u"sensor"_s, u"ecu"_s}));
        QCOMPARE(s.pins, (QSet<QString>{u"ecu/ecu1"_s, u"ecu/ecu3"_s, u"sensor/sensor1"_s, u"sensor/sensor2"_s}));
        QCOMPARE(s.layoutSegments, (QSet<QString>{u"seg1"_s, u"seg2"_s}));
        QCOMPARE(s.layoutNodes, (QSet<QString>{u"n1"_s, u"n2"_s, u"n3"_s}));
        QVERIFY(s.splices.isEmpty());
    }

    // A selected cable lights its wires; a wire in a cable lights only its own circuit (the
    // cable is listed, its other lanes are dimmed by the scene).
    void highlightFromCable()
    {
        Harness h = sample();
        Cable cb = cable(u"tp"_s, u"TP"_s, {u"w1"_s, u"w2"_s});
        cb.shieldWireId = u"w4"_s;
        h.cables = {cb};
        HighlightSeed seed;
        seed.wires = {u"w1"_s}; // ecu1 - sensor1: no splice, its circuit is itself
        HighlightSet s = relatedItems(h, LayoutGraph(h), seed);
        QCOMPARE(s.wires, QSet<QString>{u"w1"_s});
        QCOMPARE(s.cables, QSet<QString>{u"tp"_s});
        // w2 (ecu2 - sp) brings w3 (sp - fl) through the splice, not its cable partner w1.
        seed.wires = {u"w2"_s};
        s = relatedItems(h, LayoutGraph(h), seed);
        QCOMPARE(s.wires, (QSet<QString>{u"w2"_s, u"w3"_s}));
        seed = {};
        seed.cables = {u"tp"_s};
        // The cable's wires, not followed through splices (w3 stays out).
        s = relatedItems(h, LayoutGraph(h), seed);
        QCOMPARE(s.wires, (QSet<QString>{u"w1"_s, u"w2"_s, u"w4"_s}));
        // A wire outside the cable does not bring it along.
        seed = {};
        seed.wires = {u"w5"_s};
        s = relatedItems(h, LayoutGraph(h), seed);
        QCOMPARE(s.wires, QSet<QString>{u"w5"_s});
        QVERIFY(s.cables.isEmpty());
    }

    void highlightFromPin()
    {
        const Harness h = sample();
        HighlightSeed seed;
        seed.connectors = {u"ecu"_s};
        seed.pins = {pinKey(u"ecu"_s, u"ecu2"_s)}; // only this pin, not all of ECU
        const HighlightSet s = relatedItems(h, LayoutGraph(h), seed);
        // Its circuit: w2 to the splice, w3 on to the flying lead.
        QCOMPARE(s.wires, (QSet<QString>{u"w2"_s, u"w3"_s}));
        QCOMPARE(s.splices, (QSet<QString>{u"sp"_s}));
        QCOMPARE(s.freeEnds, (QSet<QString>{u"fl"_s}));
        // w2: seg1 + seg3; w3: seg4.
        QCOMPARE(s.layoutSegments, (QSet<QString>{u"seg1"_s, u"seg3"_s, u"seg4"_s}));
    }

    void highlightFromSegmentWireSpliceAndBranch()
    {
        const Harness h = sample();
        const LayoutGraph g(h);
        HighlightSeed segment;
        segment.layoutSegments = {u"seg3"_s};
        QCOMPARE(relatedItems(h, g, segment).wires, (QSet<QString>{u"w2"_s}));

        HighlightSeed wireSeed;
        wireSeed.wires = {u"w3"_s};
        const HighlightSet w = relatedItems(h, g, wireSeed);
        // w3's circuit takes in w2 through the splice: w2 runs n1 - seg1 - n2 - seg3 - n4.
        QCOMPARE(w.wires, (QSet<QString>{u"w2"_s, u"w3"_s}));
        QCOMPARE(w.freeEnds, (QSet<QString>{u"fl"_s}));
        QCOMPARE(w.pins, QSet<QString>{u"ecu/ecu2"_s});
        QCOMPARE(w.layoutSegments, (QSet<QString>{u"seg1"_s, u"seg3"_s, u"seg4"_s}));
        QCOMPARE(w.layoutNodes, (QSet<QString>{u"n1"_s, u"n2"_s, u"n4"_s, u"n5"_s}));

        HighlightSeed splice;
        splice.splices = {u"sp"_s};
        QCOMPARE(relatedItems(h, g, splice).wires, (QSet<QString>{u"w2"_s, u"w3"_s}));

        // Branch point n2: wires through seg1/seg2/seg3, not followed through the splice
        // (a bundle is physical): w3 stays out.
        HighlightSeed branch;
        branch.layoutNodes = {u"n2"_s};
        QCOMPARE(relatedItems(h, g, branch).wires, (QSet<QString>{u"w1"_s, u"w2"_s, u"w4"_s}));

        HighlightSeed connectorNode; // node n4 stands for the splice
        connectorNode.layoutNodes = {u"n4"_s};
        QCOMPARE(relatedItems(h, g, connectorNode).wires, (QSet<QString>{u"w2"_s, u"w3"_s}));
    }

    // Circuits follow splices and terminals shared by several wires; they stop at other pins,
    // at eyelets (ground ones are not joined) and at cuts.
    void highlightFollowsCircuits()
    {
        Harness h;
        h.connectors = {connector(u"a"_s, 3), connector(u"b"_s, 3), connector(u"c"_s, 4)};
        h.splices = {Splice{u"s1"_s, u"S1"_s, {}, {}}, Splice{u"s2"_s, u"S2"_s, {}, {}}};
        auto freeEnd = [](const QString &id, FreeEndKind kind) {
            FreeEnd f;
            f.id = id;
            f.kind = kind;
            return f;
        };
        FreeEnd g1 = freeEnd(u"g1"_s, FreeEndKind::Eyelet);
        FreeEnd g2 = freeEnd(u"g2"_s, FreeEndKind::Eyelet);
        g1.symbol = g2.symbol = SchematicSymbol::Ground;
        FreeEnd cutA = freeEnd(u"cutA"_s, FreeEndKind::Cut);
        FreeEnd cutB = freeEnd(u"cutB"_s, FreeEndKind::Cut);
        cutA.pairedCutId = u"cutB"_s;
        cutB.pairedCutId = u"cutA"_s;
        h.freeEnds = {g1, g2, cutA, cutB, freeEnd(u"fl1"_s, FreeEndKind::FlyingLead),
                      freeEnd(u"fl2"_s, FreeEndKind::FlyingLead), freeEnd(u"g3"_s, FreeEndKind::Eyelet)};
        auto pin = [](const QString &c, int n) { return PinRef{c, c + QString::number(n)}; };
        h.wires = {
            // Circuit through two splices: a1 - S1 - S2, then on to b1 and c1.
            wire(u"wa"_s, pin(u"a"_s, 1), SpliceRef{u"s1"_s}),
            wire(u"wb"_s, SpliceRef{u"s1"_s}, SpliceRef{u"s2"_s}),
            wire(u"wc"_s, SpliceRef{u"s2"_s}, pin(u"b"_s, 1)),
            wire(u"wd"_s, SpliceRef{u"s2"_s}, pin(u"c"_s, 1)),
            // Two ground eyelets: not one circuit.
            wire(u"we"_s, pin(u"a"_s, 2), FreeEndRef{u"g1"_s}),
            wire(u"wf"_s, pin(u"b"_s, 2), FreeEndRef{u"g2"_s}),
            // Two wires crimped into pin b3: one circuit.
            wire(u"wx"_s, pin(u"b"_s, 3), FreeEndRef{u"fl1"_s}),
            wire(u"wy"_s, pin(u"b"_s, 3), FreeEndRef{u"fl2"_s}),
            // Two wires on one eyelet g3: one circuit.
            wire(u"wz1"_s, pin(u"c"_s, 2), FreeEndRef{u"g3"_s}),
            wire(u"wz2"_s, pin(u"c"_s, 3), FreeEndRef{u"g3"_s}),
            // A cut wire: the pieces are not connected.
            wire(u"wk1"_s, pin(u"a"_s, 3), FreeEndRef{u"cutA"_s}),
            wire(u"wk2"_s, FreeEndRef{u"cutB"_s}, pin(u"c"_s, 4)),
        };
        const LayoutGraph g(h);
        auto wiresFrom = [&](const QString &wireId) {
            HighlightSeed seed;
            seed.wires = {wireId};
            return relatedItems(h, g, seed).wires;
        };
        const QSet<QString> circuit{u"wa"_s, u"wb"_s, u"wc"_s, u"wd"_s};
        for (const QString &id : circuit)
            QCOMPARE(wiresFrom(id), circuit);
        HighlightSeed seed;
        seed.wires = {u"wc"_s};
        const HighlightSet s = relatedItems(h, g, seed);
        QCOMPARE(s.splices, (QSet<QString>{u"s1"_s, u"s2"_s}));
        QCOMPARE(s.pins, (QSet<QString>{u"a/a1"_s, u"b/b1"_s, u"c/c1"_s}));
        QCOMPARE(s.connectors, (QSet<QString>{u"a"_s, u"b"_s, u"c"_s}));
        QVERIFY(s.freeEnds.isEmpty());

        QCOMPARE(wiresFrom(u"we"_s), QSet<QString>{u"we"_s});
        QCOMPARE(wiresFrom(u"wx"_s), (QSet<QString>{u"wx"_s, u"wy"_s}));
        QCOMPARE(wiresFrom(u"wz2"_s), (QSet<QString>{u"wz1"_s, u"wz2"_s}));
        QCOMPARE(wiresFrom(u"wk1"_s), QSet<QString>{u"wk1"_s});

        // A splice: its whole circuit.
        seed = {};
        seed.splices = {u"s1"_s};
        QCOMPARE(relatedItems(h, g, seed).wires, circuit);
        // A connector: every circuit on its pins. b: b1's circuit, wf (b2 to g2), wx and wy (b3).
        seed = {};
        seed.connectors = {u"b"_s};
        QCOMPARE(relatedItems(h, g, seed).wires,
                 (QSet<QString>{u"wa"_s, u"wb"_s, u"wc"_s, u"wd"_s, u"wf"_s, u"wx"_s, u"wy"_s}));
        // One pin of it: that pin's circuit.
        seed.pins = {pinKey(u"b"_s, u"b3"_s)};
        QCOMPARE(relatedItems(h, g, seed).wires, (QSet<QString>{u"wx"_s, u"wy"_s}));
        // A cut end: its own piece only.
        seed = {};
        seed.freeEnds = {u"cutB"_s};
        QCOMPARE(relatedItems(h, g, seed).wires, QSet<QString>{u"wk2"_s});
    }

    void libraryMergeAndEmbed()
    {
        Library user = library();
        Library embedded;
        embedded.wireTypes = {WireType{u"gxl"_s, u"GXL other machine"_s, {}, false, {}},
                              WireType{u"custom"_s, u"Custom"_s, {}, false, {}}};
        const Library merged = mergeLibraries(user, embedded);
        QCOMPARE(merged.wireType(u"gxl"_s)->name, u"GXL"_s); // user wins
        QVERIFY(merged.wireType(u"custom"_s));                 // embedded fills gaps

        Harness h = sampleWithTypes();
        h.layoutSegments[1].sleevingId = u"pet-9"_s;
        const Library used = usedLibraryEntries(h, merged);
        QCOMPARE(used.wireTypes.size(), size_t(1));
        QCOMPARE(used.sleevings.size(), size_t(1));
        QCOMPARE(used.sleevings[0].id, u"pet-9"_s);
    }

    // Saving over a library someone else changed. Base a b c d; mine: a renamed, b deleted, e
    // added, d renamed; theirs: c renamed, d deleted, f added, a renamed too.
    void libraryEditsOnAChangedLibrary()
    {
        auto lib = [](const QStringList &idEqualsName) {
            Library l;
            for (const QString &s : idEqualsName)
                l.wireTypes.push_back(WireType{s.section(u'=', 0, 0), s.section(u'=', 1), {}, false, {}});
            return l;
        };
        const Library base = lib({u"a=A"_s, u"b=B"_s, u"c=C"_s, u"d=D"_s});
        const Library mine = lib({u"a=A1"_s, u"c=C"_s, u"d=D1"_s, u"e=E"_s});
        const Library theirs = lib({u"a=A2"_s, u"b=B"_s, u"c=C2"_s, u"f=F"_s});
        QVERIFY(applyLibraryEdits(base, mine, theirs)
                == lib({u"a=A1"_s, u"c=C2"_s, u"f=F"_s, u"d=D1"_s, u"e=E"_s}));
        QVERIFY(applyLibraryEdits(base, base, theirs) == theirs); // OK without a change
        QVERIFY(applyLibraryEdits(base, mine, base).wireTypes.size() == mine.wireTypes.size());
        // A terminal and a seal may share a part number: told apart by kind.
        Library pins, both;
        pins.pinParts = {PinPart{PinPartKind::Terminal, u"P1"_s}};
        both.pinParts = {PinPart{PinPartKind::Terminal, u"P1"_s}, PinPart{PinPartKind::Seal, u"P1"_s}};
        QVERIFY(applyLibraryEdits(pins, both, pins) == both);
        QVERIFY(applyLibraryEdits(both, pins, both) == pins);
    }

    void libraryJsonRoundTrip()
    {
        Library lib = library();
        lib.wireTypes[0].extra[u"future"] = 1;
        lib.wireTypes[0].approximate = true;
        QString error;
        const auto back = io::deserializeLibrary(io::serializeLibrary(lib), &error);
        QVERIFY2(back, qPrintable(error));
        QVERIFY(*back == lib);

        Harness h = sampleWithTypes();
        h.library = lib;
        const auto loaded = io::deserializeHarness(io::serializeHarness(h), &error);
        QVERIFY2(loaded, qPrintable(error));
        QVERIFY(loaded->library == lib);

        QVERIFY(!io::deserializeLibrary("{\"wireTypes\":[{\"id\":\"a\"},{\"id\":\"a\"}]}", &error));
        QVERIFY(error.contains(u"a"_s));
        QVERIFY(!io::deserializeLibrary(
            "{\"wireTypes\":[{\"id\":\"a\",\"outerDiameters\":[{\"gauge\":{\"value\":18},\"odMm\":0}]}]}", &error));
    }

    // Non-expanding braid is saved as "braided" with "expands": false, which an older version
    // reads as braid (it keeps unknown keys); expandable braid has no "expands" key.
    void nonExpandingBraidInTheLibrary()
    {
        Library lib;
        lib.sleevings = {Sleeving{u"nylon-6"_s, u"Nylon multifilament"_s, SleevingKind::NonExpandingBraid, u"1/4 in"_s,
                                  6.4, std::nullopt, false, {}},
                         Sleeving{u"pet-6"_s, u"PET"_s, SleevingKind::Braided, u"1/4 in"_s, 6.4, std::nullopt, false, {}}};
        const QByteArray json = io::serializeLibrary(lib);
        const QJsonArray saved = QJsonDocument::fromJson(json).object().value(u"sleevings"_s).toArray();
        QCOMPARE(saved[0].toObject().value(u"kind"_s).toString(), u"braided"_s);
        QCOMPARE(saved[0].toObject().value(u"expands"_s), QJsonValue(false));
        QCOMPARE(saved[1].toObject().value(u"kind"_s).toString(), u"braided"_s);
        QVERIFY(!saved[1].toObject().contains(u"expands"_s));
        QString error;
        const auto back = io::deserializeLibrary(json, &error);
        QVERIFY2(back, qPrintable(error));
        QVERIFY(*back == lib);
        QCOMPARE(back->sleevings[0].kind, SleevingKind::NonExpandingBraid);
        QVERIFY(back->sleevings[0].extra.isEmpty()); // "expands" is read, not left over
        // Turned back into expandable braid: the key goes, even from an entry read with it.
        Library edited = *back;
        edited.sleevings[0].kind = SleevingKind::Braided;
        QVERIFY(!io::serializeLibrary(edited).contains("expands"));
        // Sized like any other: a 6.4 mm tube for a 5 mm bundle with 10 % margin (5.5) fits,
        // for a 6 mm bundle (6.6 needed) it is too small.
        QCOMPARE(calc::checkSleeving(lib.sleevings[0], 5.0, 10), calc::SleevingFit::Fits);
        QCOMPARE(calc::checkSleeving(lib.sleevings[0], 6.0, 10), calc::SleevingFit::TooSmall);
    }
};

QTEST_GUILESS_MAIN(TestBundle)
#include "tst_bundle.moc"
