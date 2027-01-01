// SPDX-License-Identifier: GPL-3.0-or-later
#include "../core/SampleHarness.h"
#include "calc/Bundle.h"
#include "calc/PartFit.h"
#include "Document.h"
#include "LibraryStore.h"
#include "Preferences.h"
#include "SelectionModel.h"
#include "Translations.h"
#include "commands/EditOps.h"
#include "commands/EntityCommands.h"
#include "io/HarnessJson.h"
#include "model/Fragment.h"
#include "model/Queries.h"
#include "schematic/SchematicScene.h"
#include "schematic/SchematicView.h"
#include "ui/Format.h"
#include "commands/HarnessCommands.h"
#include "ui/properties/CablePanel.h"
#include "io/TbhFile.h"
#include "ui/properties/HarnessPanel.h"
#include "ui/LibraryPanel.h"
#include "ui/properties/ConnectorPanel.h"
#include "ui/properties/PremadeIncludesEditor.h"
#include "ui/RevisionHistoryDialog.h"
#include "ui/properties/WirePanel.h"

#include <QCheckBox>
#include <QComboBox>
#include <QSpinBox>
#include <QTabWidget>
#include <QLabel>
#include <QApplication>
#include <QMessageBox>
#include <QTimer>
#include <QAbstractItemView>
#include <QClipboard>
#include <QFile>
#include <QCompleter>
#include <QGuiApplication>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QTableView>
#include <QTableWidget>
#include <QDate>
#include <QUndoStack>

#include <QSettings>
#include <QSignalSpy>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTest>
#include <QToolButton>

using namespace tbh;
using namespace tbh::app;
using namespace Qt::StringLiterals;

namespace {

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

class TestCommands : public QObject
{
    Q_OBJECT

private slots:
    void initTestCase()
    {
        // Keep tests away from the user's real settings.
        QStandardPaths::setTestModeEnabled(true);
        QCoreApplication::setOrganizationName(u"tbh-tests"_s);
        QCoreApplication::setApplicationName(u"tst_commands"_s);
    }

    void init() { QSettings().clear(); }
    void cleanupTestCase() { QSettings().clear(); }

    // #16 Included parts on a placed copy (design note, PM option a): a pre-made connector's
    // Properties show its part number and the checklist; a click is one undoable edit of that
    // copy only. An untagged connector shows no such row.
    void premadeIncludesInProperties()
    {
        Document doc;
        Harness h = doc.model()->harness();
        for (const QString &id : {u"c1"_s, u"c2"_s, u"c3"_s}) {
            Connector c;
            c.id = id;
            c.label = id.toUpper();
            c.pins = {Pin{u"p1"_s, u"1"_s, {}, {}, {}, false, {}, {}, {}}};
            h.connectors.push_back(c);
        }
        h.connectors[0].premade = PremadeTag{u"PT-1"_s, u"i1"_s};
        h.connectors[1].premade = PremadeTag{u"PT-1"_s, u"i2"_s}; // another copy of the same part
        doc.model()->reset(h);
        ConnectorPanel panel(&doc);
        panel.show();
        panel.setConnector(u"c1"_s);
        auto *editor = panel.findChild<PremadeIncludesEditor *>();
        QVERIFY(editor);
        QVERIFY(editor->isVisibleTo(&panel));
        QCOMPARE(editor->includes(), PremadeIncludes{});
        bool named = false;
        for (QLabel *label : panel.findChildren<QLabel *>())
            named = named || (label->isVisibleTo(&panel) && label->text().contains(u"PT-1"_s));
        QVERIFY(named);
        if (const QString out = qEnvironmentVariable("TBH_SCREENSHOT_DIR"); !out.isEmpty()) {
            panel.resize(380, 900);
            panel.grab().save(out + u"/connector-premade.png"_s);
        }
        QCheckBox *plugs = nullptr;
        for (QCheckBox *box : editor->findChildren<QCheckBox *>())
            if (box->accessibleName() == u"Cavity plugs"_s)
                plugs = box;
        QVERIFY(plugs);
        const int undoBase = doc.undoStack()->count();
        plugs->click();
        QCOMPARE(doc.undoStack()->count(), undoBase + 1);
        auto includesOf = [&](const QString &id) { return doc.model()->find<Connector>(id)->premade.includes; };
        QCOMPARE(includesOf(u"c1"_s), (PremadeIncludes{true, true, true, false, false}));
        QCOMPARE(includesOf(u"c2"_s), PremadeIncludes{}); // the other copy is not touched
        QCOMPARE(doc.model()->find<Connector>(u"c1"_s)->premade.partNumber, u"PT-1"_s);
        doc.undoStack()->undo();
        QCOMPARE(includesOf(u"c1"_s), PremadeIncludes{});
        QVERIFY(!plugs->isChecked()); // the panel follows undo
        doc.undoStack()->redo();
        QVERIFY(plugs->isChecked());
        // Untagged: no checklist.
        panel.setConnector(u"c3"_s);
        QVERIFY(!editor->isVisibleTo(&panel));
        // The checklist does not make the panel (the dock) wider than an untagged connector's.
        const int untaggedWidth = panel.minimumSizeHint().width();
        panel.setConnector(u"c1"_s);
        QVERIFY2(panel.minimumSizeHint().width() <= untaggedWidth,
                 qPrintable(u"%1 > %2"_s.arg(panel.minimumSizeHint().width()).arg(untaggedWidth)));
    }

    // #16 Trim to per lead: a supplied wire with a bare end gets a "Trim to" field in its
    // Properties, the calculated length as the placeholder; typing is one undo step, empty goes
    // back to the calculated length. Hidden for wires that are cut, or crimped at both ends.
    void trimToInProperties()
    {
        Document doc;
        Harness h = testing::bomSample();
        h.info.units = Units::Millimeters;
        for (Wire &w : h.wires) {
            if (w.id == u"w1"_s) {
                w.premade = PremadeTag{u"PT-1"_s, u"i1"_s};
                w.crimpB = u""_s;
                w.lengthOverrideMm = 1200.0;
            }
            if (w.id == u"w4"_s) {
                w.premade = PremadeTag{u"PC-1"_s, u"i2"_s};
                w.crimpA = u""_s;
                w.crimpB = u""_s;
            }
        }
        doc.model()->reset(h);
        WirePanel panel(&doc);
        panel.show();
        QLineEdit *trim = nullptr;
        for (QLineEdit *edit : panel.findChildren<QLineEdit *>())
            if (edit->accessibleName() == u"Trim to"_s)
                trim = edit;
        QVERIFY(trim);
        panel.setWires({u"w1"_s});
        QVERIFY(trim->isVisibleTo(&panel));
        QVERIFY2(trim->placeholderText().contains(u"810"_s), qPrintable(trim->placeholderText()));
        QVERIFY(trim->text().isEmpty());
        const int undoBase = doc.undoStack()->count();
        QTest::keyClicks(trim, u"950"_s);
        QTest::keyClick(trim, Qt::Key_Return);
        QCOMPARE(doc.undoStack()->count(), undoBase + 1);
        auto trimOf = [&](const QString &id) { return doc.model()->find<Wire>(id)->trimToMm; };
        QCOMPARE(trimOf(u"w1"_s), std::optional<double>(950.0));
        QCOMPARE(trim->text(), QLocale().toString(950.0, 'f', 2));
        trim->selectAll();
        QTest::keyClick(trim, Qt::Key_Delete);
        QTest::keyClick(trim, Qt::Key_Return);
        QCOMPARE(trimOf(u"w1"_s), std::nullopt);
        doc.undoStack()->undo();
        QCOMPARE(trimOf(u"w1"_s), std::optional<double>(950.0));
        for (const QString &id : {u"w4"_s, u"w2"_s}) { // crimped both ends; an ordinary cut wire
            panel.setWires({id});
            QVERIFY2(!trim->isVisibleTo(&panel), qPrintable(id));
        }
    }

    // Typing into and emptying the optional length fields with the keyboard: emptying one
    // clears the value (an empty field used to be refused, so the old length stayed).
    void optionalLengthsClearFromTheKeyboard()
    {
        Document doc;
        Harness h = testing::bomSample();
        h.info.units = Units::Millimeters;
        h.wires[0].premade = PremadeTag{u"PT-1"_s, u"i1"_s}; // w1: a supplied lead, for Trim to
        doc.model()->reset(h);
        WirePanel panel(&doc);
        panel.show();
        auto field = [&](const QString &name) {
            for (QLineEdit *edit : panel.findChildren<QLineEdit *>())
                if (edit->accessibleName() == name)
                    return edit;
            return static_cast<QLineEdit *>(nullptr);
        };
        auto type = [](QLineEdit *edit, const QString &text) {
            edit->selectAll();
            QTest::keyClick(edit, Qt::Key_Delete);
            QTest::keyClicks(edit, text);
            QTest::keyClick(edit, Qt::Key_Return);
        };
        for (auto [name, wire, member] : {std::tuple{u"Length override"_s, u"w2"_s, &Wire::lengthOverrideMm},
                                          std::tuple{u"Trim to"_s, u"w1"_s, &Wire::trimToMm}}) {
            panel.setWires({wire});
            QLineEdit *edit = field(name);
            QVERIFY(edit);
            type(edit, u"950"_s);
            QCOMPARE(doc.model()->find<Wire>(wire)->*member, std::optional<double>(950.0));
            type(edit, {});
            QCOMPARE(doc.model()->find<Wire>(wire)->*member, std::nullopt);
        }
    }

    // Enter (or Tab) in a length field nobody typed in changes nothing: several wires with
    // different lengths show an empty "(multiple)" field, which must not clear them all, and
    // the shown text is rounded (31.89 in for 810 mm), which must not be stored.
    void untouchedLengthsStay()
    {
        Document doc;
        Harness h = testing::bomSample();
        h.info.units = Units::Inches;
        h.wires[0].premade = PremadeTag{u"PT-1"_s, u"i1"_s};
        h.wires[1].premade = PremadeTag{u"PT-1"_s, u"i1"_s};
        h.wires[0].trimToMm = h.wires[0].lengthOverrideMm = 810.0;
        h.wires[1].trimToMm = h.wires[1].lengthOverrideMm = 900.0;
        doc.model()->reset(h);
        WirePanel panel(&doc);
        panel.show();
        const QString w1 = h.wires[0].id, w2 = h.wires[1].id;
        for (const QSet<QString> &wires : {QSet<QString>{w1}, QSet<QString>{w1, w2}}) {
            // From one wire's text to "(multiple)", as when clicking through a harness.
            panel.setWires({w1});
            panel.setWires(wires);
            for (QLineEdit *edit : panel.findChildren<QLineEdit *>())
                if (edit->accessibleName() == u"Trim to"_s || edit->accessibleName() == u"Length override"_s)
                    QTest::keyClick(edit, Qt::Key_Return);
            QCOMPARE(doc.undoStack()->count(), 0);
            QCOMPARE(doc.model()->find<Wire>(w2)->trimToMm, std::optional<double>(900.0));
        }
    }

    // The line under a splice's covering follows wires added to the splice, and says "splice"
    // when it is the splice's own size that is too large (S1 has two wires; hs is 9.5 mm).
    void coveringTextFollowsTheSplice()
    {
        Document doc;
        Harness h = testing::bomSample();
        h.library = testing::bomLibrary();
        h.settings.packingFactor = 0.3;
        const QString id = h.splices[0].id;
        h.splices[0].covering = SpliceCovering{SpliceCoveringKind::HeatShrink, u"hs"_s, {}, 25.4, ShrinkPick::Either};
        doc.model()->reset(h);
        SplicePanel panel(&doc);
        panel.setSplice(id);
        auto text = [&] {
            for (QLabel *label : panel.findChildren<QLabel *>())
                if (label->accessibleName() == u"Covering fit"_s)
                    return label->text();
            return QString();
        };
        const QString two = text();
        QVERIFY2(two.contains(u"fits the wires"_s), qPrintable(two));
        Wire extra = h.wires[1];
        extra.id = u"extra"_s;
        doc.model()->insert<Wire>(extra);
        QVERIFY2(text() != two, qPrintable(text()));
        doc.model()->remove<Wire>(u"extra"_s);
        QCOMPARE(text(), two);
        Splice thick = *doc.model()->find<Splice>(id);
        thick.bodyDiameterMm = 12.0; // shown in the drawing's units: 12 / 25.4 = 0.47 in
        doc.model()->update(thick);
        QVERIFY2(text().contains(u"too small to go over the splice (0.47 in)"_s), qPrintable(text()));
    }

    // With nothing wired there is no size to compare with, so no verdict on the heat shrink.
    void coveringTextOfAnUnwiredSplice()
    {
        Document doc;
        Harness h;
        h.library.sleevings = {Sleeving{}};
        h.library.sleevings[0].id = u"hs"_s;
        h.library.sleevings[0].kind = SleevingKind::HeatShrink;
        h.library.sleevings[0].innerDiameterMm = 3.2;
        h.splices = {Splice{u"s"_s, u"S1"_s, {}, {}}};
        h.splices[0].covering = SpliceCovering{SpliceCoveringKind::HeatShrink, {}, {}, 25.4, ShrinkPick::Either};
        doc.model()->reset(h);
        SplicePanel panel(&doc);
        panel.setSplice(u"s"_s);
        for (QLabel *label : panel.findChildren<QLabel *>()) {
            if (label->accessibleName() == u"Covering fit"_s) {
                QVERIFY2(label->text().contains(u"Wire the splice"_s), qPrintable(label->text()));
                return;
            }
        }
        QFAIL("no covering text");
    }

    void typedLengths()
    {
        // As read off a tape: 12 1/2 in = 12.5 * 25.4 = 317.5; 3/4 in = 19.05; 1/16 in = 1.5875.
        QCOMPARE(parseLength(u"12.5"_s, Units::Inches), std::optional(317.5));
        QCOMPARE(parseLength(u"12 1/2"_s, Units::Inches), std::optional(317.5));
        QCOMPARE(parseLength(u" 12-1/2 "_s, Units::Inches), std::optional(317.5));
        QCOMPARE(parseLength(u"3/4"_s, Units::Inches), std::optional(0.75 * 25.4));
        QCOMPARE(parseLength(u"1 / 16"_s, Units::Inches), std::optional(25.4 / 16));
        for (const QString &bad : {u"1/0"_s, u"-1/2"_s, u"1/2/3"_s, u"twelve"_s, u"12 1 / "_s, u"inf"_s, u""_s})
            QVERIFY2(!parseLength(bad, Units::Inches), qPrintable(bad));
    }

    // A typed override that is no length leaves the stored one, instead of becoming 0 or none.
    void lengthOverrideField()
    {
        Document doc;
        doc.model()->reset(testing::sample()); // w4: 1000 mm typed
        WirePanel panel(&doc);
        panel.setWires({u"w4"_s});
        QLineEdit *field = nullptr;
        for (QLineEdit *edit : panel.findChildren<QLineEdit *>())
            if (edit->accessibleName() == u"Length override"_s)
                field = edit;
        QVERIFY(field);
        auto type = [&](const QString &text) {
            field->selectAll();
            QTest::keyClicks(field, text);
            QTest::keyClick(field, Qt::Key_Return);
        };
        auto stored = [&] { return testing::wireById(doc.model()->harness(), u"w4"_s).lengthOverrideMm; };
        type(u"12 1/2"_s);
        QCOMPARE(stored(), std::optional(317.5)); // inches: 12.5 * 25.4
        type(u"12 1/"_s);
        QCOMPARE(stored(), std::optional(317.5));
        QCOMPARE(field->text(), u"12.50"_s);
        field->selectAll();
        QTest::keyClick(field, Qt::Key_Delete);
        QTest::keyClick(field, Qt::Key_Return);
        QCOMPARE(stored(), std::optional<double>());
    }

    // #34: a typed length is one wire's own. It fills in the layout only where that is still
    // blank and no other wire would get it too.
    void lengthOverrideChangesOnlyItsWire()
    {
        Document doc;
        Harness h;
        h.connectors = {testing::connector(u"a"_s, 2), testing::connector(u"b"_s, 2)};
        h.wires = {testing::wire(u"w1"_s, PinRef{u"a"_s, u"a1"_s}, PinRef{u"b"_s, u"b1"_s}),
                   testing::wire(u"w2"_s, PinRef{u"a"_s, u"a2"_s}, PinRef{u"b"_s, u"b2"_s})};
        h.layoutNodes = {testing::node(u"n1"_s, LayoutNodeType::Connector, u"a"_s),
                         testing::node(u"n2"_s, LayoutNodeType::Connector, u"b"_s)};
        h.layoutSegments = {testing::segment(u"s"_s, u"n1"_s, u"n2"_s, 0)};
        auto cut = [&](const QString &id) {
            const Harness &now = doc.model()->harness();
            return calc::wireLength(now, calc::LayoutGraph(now), testing::wireById(now, id));
        };
        auto segment = [&] { return doc.model()->harness().layoutSegments[0].lengthMm; };
        auto set = [&](const QSet<QString> &ids, std::optional<double> mm) {
            auto command = setLengthOverride(doc.model(), ids, mm);
            const bool any = command->childCount() > 0;
            if (any)
                doc.undoStack()->push(command.release());
            return any;
        };
        doc.model()->reset(h);
        QVERIFY(set({u"w1"_s}, 914.4)); // 36 in
        QCOMPARE(cut(u"w1"_s).cutMm, 914.4);
        QCOMPARE(segment(), 0.0); // w2 runs there too
        QVERIFY(!cut(u"w2"_s).isKnown());
        // Both wires: nobody else is in the segment.
        QVERIFY(set({u"w1"_s, u"w2"_s}, 500));
        QCOMPARE(segment(), 500.0);
        doc.undoStack()->undo(); // one step
        QCOMPARE(segment(), 0.0);
        QCOMPARE(cut(u"w1"_s).cutMm, 914.4);
        // The only wire of the segment, then a length already there: that one stays.
        h.wires.pop_back();
        doc.model()->reset(h);
        QVERIFY(set({u"w1"_s}, 914.4));
        QCOMPARE(segment(), 914.4);
        QVERIFY(set({u"w1"_s}, 1000));
        QCOMPARE(segment(), 914.4);
        QCOMPARE(cut(u"w1"_s).cutMm, 1000.0);
        QVERIFY(!set({u"w1"_s}, 1000)); // nothing changes
        QVERIFY(set({u"w1"_s}, std::nullopt));
        QVERIFY(!cut(u"w1"_s).overridden);
    }

    // #34: a length typed for a twisted pair in the cable's Properties goes to all its wires and to
    // the blank layout segment they alone run through. Pre-made, crimped at both ends, 36 in then
    // reaches along 36 in: no "too short" for the two 0.25 in pin allowances.
    void cableLengthOverride()
    {
        for (const bool premade : {false, true}) {
            Document doc;
            Harness h;
            h.connectors = {testing::connector(u"a"_s, 3), testing::connector(u"b"_s, 3)};
            for (int i = 1; i <= 3; ++i)
                h.wires.push_back(testing::wire(u"w%1"_s.arg(i), PinRef{u"a"_s, u"a%1"_s.arg(i)}, PinRef{u"b"_s, u"b%1"_s.arg(i)}));
            h.layoutNodes = {testing::node(u"n1"_s, LayoutNodeType::Connector, u"a"_s),
                             testing::node(u"n2"_s, LayoutNodeType::Connector, u"b"_s)};
            h.layoutSegments = {testing::segment(u"s"_s, u"n1"_s, u"n2"_s, 0)};
            Cable pair = testing::cable(u"c"_s, u"CAN"_s, {u"w1"_s, u"w2"_s});
            pair.shieldWireId = u"w3"_s;
            h.cables = {pair};
            h.settings.stripAllowanceMm[EndType::Pin] = 6.35; // 0.25 in
            if (premade)
                for (Wire &w : h.wires) {
                    w.premade = PremadeTag{u"PT-1"_s, u"copy"_s};
                    w.crimpA = w.crimpB = QString();
                    w.lengthOverrideMm = 800;
                }
            doc.model()->reset(h);
            CablePanel panel(&doc);
            panel.setCable(u"c"_s);
            QLineEdit *field = nullptr;
            for (QLineEdit *edit : panel.findChildren<QLineEdit *>())
                if (edit->accessibleName() == u"Length override"_s)
                    field = edit;
            QVERIFY(field);
            auto type = [&](const QString &text) {
                field->selectAll();
                QTest::keyClick(field, Qt::Key_Delete);
                QTest::keyClicks(field, text);
                QTest::keyClick(field, Qt::Key_Return);
            };
            type(u"36"_s);
            const Harness &now = doc.model()->harness();
            QCOMPARE(doc.undoStack()->count(), 1);
            for (const Wire &w : now.wires)
                QCOMPARE(calc::wireLength(now, calc::LayoutGraph(now), w).cutMm, 914.4); // 36 * 25.4
            QCOMPARE(now.layoutSegments[0].lengthMm, 914.4);
            for (const calc::Problem &p : calc::findProblems(now, now.library))
                QVERIFY2(p.kind != calc::Problem::Kind::SuppliedTooShort, qPrintable(p.message));
            type(u"abc"_s); // no length: as before
            QCOMPARE(now.wires[0].lengthOverrideMm, std::optional(914.4));
            QCOMPARE(field->text(), QLocale().toString(36.0, 'f', 2));
            // One wire on its own is still its own; the cable then shows no single length.
            doc.undoStack()->push(setLengthOverride(doc.model(), {u"w1"_s}, 1000).release());
            QCOMPARE(now.wires[1].lengthOverrideMm, std::optional(914.4));
            QVERIFY(field->text().isEmpty());
            QCOMPARE(field->placeholderText(), u"(multiple)"_s);
            type({}); // nothing typed in the empty field: nothing cleared
            QCOMPARE(now.wires[0].lengthOverrideMm, std::optional(1000.0));
            type(u"36"_s);
            type({}); // back to calculated, but a pre-made lead always has a length
            QCOMPARE(now.wires[0].lengthOverrideMm.has_value(), premade);
            QCOMPARE(now.wires[2].lengthOverrideMm.has_value(), premade);
        }
    }

    // A pre-made lead takes another length, for that copy alone, but always keeps one. The
    // shield of a pre-made coax goes with its center.
    void premadeLengthCanBeTyped()
    {
        Document doc;
        Harness h;
        h.connectors = {testing::connector(u"a"_s, 4), testing::connector(u"b"_s, 4)};
        h.info.units = Units::Millimeters;
        for (int i = 1; i <= 3; ++i) {
            Wire w = testing::wire(u"w%1"_s.arg(i), PinRef{u"a"_s, u"a%1"_s.arg(i)}, PinRef{u"b"_s, u"b%1"_s.arg(i)});
            w.premade = PremadeTag{u"PT-1"_s, i == 3 ? u"other"_s : u"copy"_s};
            w.crimpA = w.crimpB = QString();
            w.lengthOverrideMm = 914.4;
            h.wires.push_back(w);
        }
        Cable coax = testing::cable(u"c"_s, u"COAX1"_s, {u"w1"_s});
        coax.coax = true;
        coax.twisted = false;
        coax.source = CableSource::Bought;
        coax.shieldWireId = u"w2"_s;
        h.cables = {coax};
        doc.model()->reset(h);
        WirePanel panel(&doc);
        panel.setWires({u"w1"_s});
        QLineEdit *field = nullptr;
        for (QLineEdit *edit : panel.findChildren<QLineEdit *>())
            if (edit->accessibleName() == u"Length override"_s)
                field = edit;
        QVERIFY(field && !field->isReadOnly());
        auto length = [&](const QString &id) { return testing::wireById(doc.model()->harness(), id).lengthOverrideMm; };
        field->selectAll();
        QTest::keyClicks(field, u"950"_s);
        QTest::keyClick(field, Qt::Key_Return);
        QCOMPARE(length(u"w1"_s), std::optional(950.0));
        QCOMPARE(length(u"w2"_s), std::optional(950.0)); // the shield
        QCOMPARE(length(u"w3"_s), std::optional(914.4)); // another copy
        field->selectAll();
        QTest::keyClick(field, Qt::Key_Delete);
        QTest::keyClick(field, Qt::Key_Return);
        QCOMPARE(length(u"w1"_s), std::optional(950.0));
        QVERIFY(field->text().startsWith(u"950"_s));
        QCOMPARE(doc.undoStack()->count(), 1);
    }

    // Pasted on the sheet it was copied from: the copies get the next free labels.
    void pastedCopiesGetFreeLabels()
    {
        Document doc;
        Harness h;
        h.connectors = {testing::connector(u"a"_s, 1), testing::connector(u"b"_s, 1), testing::connector(u"c"_s, 1)};
        h.connectors[0].label = u"J1"_s;
        h.connectors[1].label = u"J2"_s;
        h.connectors[2].label = u"ECU"_s;
        h.splices = {Splice{u"s"_s, u"S1"_s, {}, {}}};
        h.freeEnds = {FreeEnd{u"t"_s, FreeEndKind::FlyingLead, {}, {}, {}}, FreeEnd{u"g"_s, FreeEndKind::Eyelet, {}, {}, {}}};
        h.freeEnds[1].symbol = SchematicSymbol::Ground;
        h.freeEnds[0].label = u"TP1"_s;
        h.freeEnds[1].label = u"GND"_s;
        for (const QString &id : {u"a"_s, u"b"_s, u"c"_s, u"s"_s, u"t"_s, u"g"_s})
            h.schematic.placements[id] = SchematicPlacement{};
        doc.model()->reset(h);
        doc.undoStack()->push(pasteFragment(doc.model(), h, QPointF(40, 40), nullptr).release());
        auto labels = [](const auto &items) {
            QStringList result;
            for (const auto &item : items)
                result << item.label;
            return result;
        };
        const Harness &now = doc.model()->harness();
        // J1's copy counts on past J2, which is taken; J2's past J3; ECU has no number yet.
        QCOMPARE(labels(now.connectors), (QStringList{u"J1"_s, u"J2"_s, u"ECU"_s, u"J3"_s, u"J4"_s, u"ECU-2"_s}));
        QCOMPARE(labels(now.splices), (QStringList{u"S1"_s, u"S2"_s}));
        QCOMPARE(labels(now.freeEnds), (QStringList{u"TP1"_s, u"GND"_s, u"TP2"_s, u"GND"_s})); // several GND are normal
    }

    // Cutting a supplied (pre-made) lead: both pieces still come with the part, each contact
    // stays on its own end (none at the cut), and the typed lengths of the whole lead go.
    void cuttingASuppliedLead()
    {
        Document doc;
        Harness h = testing::bomSample();
        Wire &w1 = h.wires[0]; // ecu1 - sensor1
        w1.premade = PremadeTag{u"PC-1"_s, u"i1"_s, {}, 1};
        w1.crimpA = u"CA"_s;
        w1.crimpB = u"CB"_s;
        w1.lengthOverrideMm = 1200;
        w1.trimToMm = 900;
        doc.model()->reset(h);
        QString piece;
        doc.undoStack()->push(cutWire(doc.model(), u"w1"_s, {}, QPointF(10, 0), {}, &piece).release());
        const Wire first = *doc.model()->find<Wire>(u"w1"_s), second = *doc.model()->find<Wire>(piece);
        QCOMPARE(first.crimpA, std::optional<QString>(u"CA"_s));
        QCOMPARE(first.crimpB, std::nullopt);
        QCOMPARE(second.crimpA, std::nullopt);
        QCOMPARE(second.crimpB, std::optional<QString>(u"CB"_s));
        for (const Wire &w : {first, second}) {
            QCOMPARE(w.premade, w1.premade);
            QVERIFY(!w.lengthOverrideMm && !w.trimToMm);
        }
        doc.undoStack()->undo();
        QVERIFY(doc.model()->harness() == h);
    }

    // #16 D12-3 (a): what a placed pre-made part fixes is read-only in Properties (housing
    // part number, maker, description, gender, pin count and labels, the contacts and seals in
    // the pin table; a lead's color, stripe, gauge, type and supplied length); labels, circuit
    // text and wiring stay editable. "Detach from pre-made part" clears the copy's tags in one
    // undo step, after which everything is editable again.
    void premadeReadOnlyAndDetach()
    {
        Document doc;
        Harness h = testing::bomSample();
        Connector &sensor = h.connectors[1];
        sensor.premade = PremadeTag{u"PT-1"_s, u"i1"_s};
        Connector second = h.connectors[2];
        second.premade = PremadeTag{u"PT-1"_s, u"i2"_s}; // LAMP: another copy
        h.connectors[2] = second;
        for (Wire &w : h.wires)
            if (w.id == u"w1"_s || w.id == u"w4"_s) {
                w.premade = PremadeTag{u"PT-1"_s, u"i1"_s};
                w.crimpB = u""_s;
                w.lengthOverrideMm = 1200.0;
            }
        doc.model()->reset(h);
        const QString sensorId = sensor.id;

        ConnectorPanel panel(&doc);
        panel.show();
        panel.setConnector(sensorId);
        auto edit = [&](QWidget &parent, const QString &name) -> QLineEdit * {
            for (QLineEdit *e : parent.findChildren<QLineEdit *>())
                if (e->accessibleName() == name)
                    return e;
            return nullptr;
        };
        auto button = [&](QWidget &parent) -> QPushButton * {
            for (QPushButton *b : parent.findChildren<QPushButton *>())
                if (b->text().remove(u'&').startsWith(u"Detach from pre-made part"_s))
                    return b;
            return nullptr;
        };
        QLineEdit *partNumber = edit(panel, u"Connector part number"_s);
        QLineEdit *label = edit(panel, u"Connector label"_s);
        QVERIFY(partNumber && label);
        QVERIFY(partNumber->isReadOnly());
        QVERIFY(!label->isReadOnly());
        QSpinBox *pinCount = nullptr;
        for (QSpinBox *box : panel.findChildren<QSpinBox *>())
            if (box->accessibleName() == u"Pin count"_s)
                pinCount = box;
        QVERIFY(pinCount && !pinCount->isEnabled());
        auto *table = panel.findChild<QTableView *>();
        QAbstractItemModel *pins = table->model();
        QVERIFY(!(pins->flags(pins->index(0, PinTableModel::Terminal)) & Qt::ItemIsEditable));
        QVERIFY(!(pins->flags(pins->index(0, PinTableModel::Seal)) & Qt::ItemIsEditable));
        QVERIFY(pins->flags(pins->index(0, PinTableModel::Circuit)) & Qt::ItemIsEditable);
        // A paste into a fixed cell changes nothing.
        auto *pinModel = qobject_cast<PinTableModel *>(pins);
        QVERIFY(pinModel);
        QVERIFY(!pinModel->setCellTexts({{pins->index(0, PinTableModel::Terminal), u"T-9"_s}}));
        QCOMPARE(doc.model()->find<Connector>(sensorId)->pins[0].terminalPartNumber, u"T-2"_s);

        QPushButton *detach = button(panel);
        QVERIFY(detach && detach->isVisibleTo(&panel));
        const int undoBase = doc.undoStack()->count();
        detach->click();
        QCOMPARE(doc.undoStack()->count(), undoBase + 1);
        const Harness &now = doc.model()->harness();
        QVERIFY(!doc.model()->find<Connector>(sensorId)->premade.isSet());
        QVERIFY(doc.model()->find<Connector>(second.id)->premade.isSet()); // other copy kept
        for (const Wire &w : now.wires)
            if (w.id == u"w1"_s || w.id == u"w4"_s) {
                QVERIFY(!w.premade.isSet());
                QCOMPARE(w.crimpB, std::nullopt);
            }
        QVERIFY(!partNumber->isReadOnly());
        QVERIFY(pinCount->isEnabled());
        QVERIFY(pins->flags(pins->index(0, PinTableModel::Terminal)) & Qt::ItemIsEditable);
        QVERIFY(!detach->isVisibleTo(&panel));
        doc.undoStack()->undo();
        QVERIFY(doc.model()->find<Connector>(sensorId)->premade.isSet());
        QVERIFY(partNumber->isReadOnly());

        // A lead: color, gauge, type and supplied length read-only, named as supplied; its
        // own Detach does the same for the whole copy.
        WirePanel wires(&doc);
        wires.show();
        wires.setWires({u"w1"_s});
        QLineEdit *length = edit(wires, u"Length override"_s);
        QVERIFY(length && !length->isReadOnly()); // Dale, 2026-12-27: any lead's length can be typed
        QVERIFY(!edit(wires, u"Trim to"_s)->isReadOnly()); // trimming stays the builder's
        bool named = false;
        for (QLabel *l : wires.findChildren<QLabel *>())
            named = named || (l->isVisibleTo(&wires) && l->text().contains(u"Supplied by PT-1"_s));
        QVERIFY(named);
        for (QComboBox *combo : wires.findChildren<QComboBox *>())
            if (combo->accessibleName() == u"Wire type"_s || combo->accessibleName() == u"Wire color"_s)
                QVERIFY2(!combo->isEnabled(), qPrintable(combo->accessibleName()));
        QPushButton *detachLead = button(wires);
        QVERIFY(detachLead && detachLead->isVisibleTo(&wires));
        detachLead->click();
        QVERIFY(!doc.model()->find<Wire>(u"w4"_s)->premade.isSet()); // the whole copy
        QVERIFY(!doc.model()->find<Connector>(sensorId)->premade.isSet());
        QVERIFY(!length->isReadOnly());
        wires.setWires({u"w2"_s}); // an ordinary wire
        QVERIFY(!length->isReadOnly());
        QVERIFY(!button(wires)->isVisibleTo(&wires));
    }

    // Spreadsheet-style editing of several pin cells at once, each one undo step.
    void pinTableBulkEdit()
    {
        Document doc;
        Harness h = doc.model()->harness();
        Connector c;
        c.id = u"c1"_s;
        c.label = u"X1"_s;
        for (int i = 1; i <= 4; ++i)
            c.pins.push_back(Pin{u"p%1"_s.arg(i), QString::number(i), {}, {}, {}, false, {}, {}, {}});
        h.connectors.push_back(c);
        doc.model()->reset(h);
        ConnectorPanel panel(&doc);
        panel.setConnector(u"c1"_s);
        auto *table = panel.findChild<QTableView *>();
        QAbstractItemModel *model = table->model();
        auto pins = [&] { return doc.model()->find<Connector>(u"c1"_s)->pins; };
        auto select = [&](int top, int left, int bottom, int right) {
            table->setCurrentIndex(model->index(top, left));
            table->selectionModel()->select(QItemSelection(model->index(top, left), model->index(bottom, right)),
                                            QItemSelectionModel::ClearAndSelect);
        };
        const int undoBase = doc.undoStack()->count();

        // Typing with three terminal cells selected fills all three.
        select(0, PinTableModel::Terminal, 2, PinTableModel::Terminal);
        table->edit(model->index(0, PinTableModel::Terminal));
        auto *editor = table->viewport()->findChild<QLineEdit *>();
        QVERIFY(editor);
        editor->setText(u"T-9"_s);
        QTest::keyClick(editor, Qt::Key_Return);
        // Qt commits the editor on Enter through a queued call.
        QTRY_COMPARE(pins()[0].terminalPartNumber, u"T-9"_s);
        QCOMPARE(pins()[2].terminalPartNumber, u"T-9"_s);
        QVERIFY(pins()[3].terminalPartNumber.isEmpty());
        QCOMPARE(doc.undoStack()->count(), undoBase + 1);

        // Ctrl+C copies the selected block, tab separated, one line per row.
        select(0, PinTableModel::Terminal, 1, PinTableModel::Seal);
        QTest::keyClick(table, Qt::Key_C, Qt::ControlModifier);
        QCOMPARE(QGuiApplication::clipboard()->text(), u"T-9\t\nT-9\t"_s);

        // One value pastes into every selected cell.
        QGuiApplication::clipboard()->setText(u"S-5"_s);
        select(0, PinTableModel::Seal, 3, PinTableModel::Seal);
        QTest::keyClick(table, Qt::Key_V, Qt::ControlModifier);
        for (const Pin &pin : pins())
            QCOMPARE(pin.sealPartNumber, u"S-5"_s);
        QCOMPARE(doc.undoStack()->count(), undoBase + 2);

        // A block pastes from the top left selected cell.
        QGuiApplication::clipboard()->setText(u"A\tB\r\nC\tD\r\n"_s);
        select(2, PinTableModel::Terminal, 2, PinTableModel::Terminal);
        QTest::keyClick(table, Qt::Key_V, Qt::ControlModifier);
        QCOMPARE(pins()[2].terminalPartNumber, u"A"_s);
        QCOMPARE(pins()[2].sealPartNumber, u"B"_s);
        QCOMPARE(pins()[3].terminalPartNumber, u"C"_s);
        QCOMPARE(pins()[3].sealPartNumber, u"D"_s);

        // Delete clears the selected cells.
        select(0, PinTableModel::Seal, 1, PinTableModel::Seal);
        QTest::keyClick(table, Qt::Key_Delete);
        QVERIFY(pins()[0].sealPartNumber.isEmpty());
        QVERIFY(pins()[1].sealPartNumber.isEmpty());
        QCOMPARE(pins()[2].sealPartNumber, u"B"_s);

        // Space toggles every selected Plug box; a plug part number marks the cavity plugged.
        select(0, PinTableModel::Plug, 1, PinTableModel::Plug);
        QTest::keyClick(table, Qt::Key_Space);
        QVERIFY(pins()[0].isCavityPlug);
        QVERIFY(pins()[1].isCavityPlug);
        QVERIFY(!pins()[2].isCavityPlug);
        QVERIFY(model->setData(model->index(3, PinTableModel::PlugPart), u"PL-7"_s, Qt::EditRole));
        QVERIFY(pins()[3].isCavityPlug);
        QCOMPARE(pins()[3].plugPartNumber, u"PL-7"_s);
        // Unchecking Plug opens the cavity again and clears its plug part number.
        QVERIFY(model->setData(model->index(3, PinTableModel::Plug), int(Qt::Unchecked), Qt::CheckStateRole));
        QVERIFY(!pins()[3].isCavityPlug);
        QVERIFY(pins()[3].plugPartNumber.isEmpty());

        // Each bulk edit is one undo step: type, paste, block paste, delete, plug toggle,
        // plug P/N, unplug = 7 (copying is not an edit).
        QCOMPARE(doc.undoStack()->count() - undoBase, 7);
        doc.undoStack()->undo(); // unplug
        QCOMPARE(pins()[3].plugPartNumber, u"PL-7"_s);
        doc.undoStack()->undo(); // plug P/N
        doc.undoStack()->undo(); // plug toggle
        doc.undoStack()->undo(); // delete
        QCOMPARE(pins()[0].sealPartNumber, u"S-5"_s);
        QCOMPARE(pins()[1].sealPartNumber, u"S-5"_s);
    }

    // Wiring pins by typing where they go; new wires get circuit ids.
    void pinTableWiredColumn()
    {
        Document doc;
        Harness h = doc.model()->harness();
        for (const auto &[id, label, count] : {std::tuple{u"c1"_s, u"X1"_s, 3}, std::tuple{u"c2"_s, u"X2"_s, 2}}) {
            Connector c;
            c.id = id;
            c.label = label;
            for (int i = 1; i <= count; ++i)
                c.pins.push_back(Pin{id + u"p%1"_s.arg(i), QString::number(i), {}, {}, {}, false, {}, {}, {}});
            h.connectors.push_back(c);
        }
        doc.model()->reset(h);
        ConnectorPanel panel(&doc);
        panel.setConnector(u"c1"_s);
        QAbstractItemModel *table = panel.findChild<QTableView *>()->model();
        auto *pins = static_cast<PinTableModel *>(table);
        const auto wires = [&] { return doc.model()->harness().wires; };
        const int undoBase = doc.undoStack()->count();

        QVERIFY(table->setData(table->index(0, PinTableModel::Wired), u"x2:1"_s, Qt::EditRole));
        QCOMPARE(wires().size(), size_t(1));
        const Wire first = wires()[0];
        QCOMPARE(first.endA, WireEnd(PinRef{u"c1"_s, u"c1p1"_s}));
        QCOMPARE(first.endB, WireEnd(PinRef{u"c2"_s, u"c2p1"_s}));
        QCOMPARE(first.circuitId, u"C001"_s);
        QCOMPARE(first.baseColor, doc.wireStyle().baseColor);
        QCOMPARE(table->data(table->index(0, PinTableModel::Wired), Qt::DisplayRole).toString(), u"X2 : 1"_s);

        // Names that match nothing change nothing and are reported.
        QSignalSpy notFound(pins, &PinTableModel::connectionsNotFound);
        QVERIFY(!table->setData(table->index(1, PinTableModel::Wired), u"X9 : 1"_s, Qt::EditRole));
        QCOMPARE(notFound.size(), 1);
        QCOMPARE(notFound[0][0].toStringList(), QStringList{u"X9 : 1"_s});
        QCOMPARE(wires().size(), size_t(1));

        // Two cells at once: two new wires, numbered on, one undo step.
        QVERIFY(pins->setCellTexts({{table->index(1, PinTableModel::Wired), u"X2 : 2"_s},
                                    {table->index(2, PinTableModel::Wired), u"X2 : 2"_s}}));
        QCOMPARE(wires().size(), size_t(3));
        QCOMPARE(wires()[1].circuitId, u"C002"_s);
        QCOMPARE(wires()[2].circuitId, u"C003"_s);
        QCOMPARE(doc.undoStack()->count(), undoBase + 2);

        // Naming another end moves the existing wire: same wire, same circuit id.
        QVERIFY(table->setData(table->index(0, PinTableModel::Wired), u"X2 : 2"_s, Qt::EditRole));
        QCOMPARE(wires().size(), size_t(3));
        QCOMPARE(wires()[0].id, first.id);
        QCOMPARE(wires()[0].circuitId, u"C001"_s);
        QCOMPARE(wires()[0].endB, WireEnd(PinRef{u"c2"_s, u"c2p2"_s}));

        doc.undoStack()->undo();
        doc.undoStack()->undo();
        QCOMPARE(wires().size(), size_t(1));
        QCOMPARE(wires()[0].endB, WireEnd(PinRef{u"c2"_s, u"c2p1"_s}));

        // Pasting onto another sheet shows the same connectors and wire there: no copy, and
        // the wire keeps circuit id C001.
        Harness fragment;
        fragment.connectors = {h.connectors[0], h.connectors[1]};
        fragment.wires = {wires()[0]};
        fragment.schematic.placements[Schematic::wireSheetKey(wires()[0].id)] = SchematicPlacement{};
        QString sheet2;
        doc.undoStack()->push(addSheet(doc.model(), &sheet2).release());
        QSet<QString> pasted;
        doc.undoStack()->push(pasteFragment(doc.model(), fragment, QPointF(100, 0), &pasted, sheet2).release());
        QCOMPARE(doc.model()->harness().connectors.size(), size_t(2));
        QCOMPARE(wires().size(), size_t(1));
        QCOMPARE(wires()[0].circuitId, u"C001"_s);
        QVERIFY(wireSheets(doc.model()->harness(), wires()[0]).drawnOn(sheet2));

        // Pasting where the connectors already are makes real copies: the copied wire is a
        // new circuit, C002.
        doc.undoStack()->push(pasteFragment(doc.model(), fragment, QPointF(100, 0), &pasted, sheet2).release());
        QCOMPARE(doc.model()->harness().connectors.size(), size_t(4));
        QCOMPARE(wires().size(), size_t(2));
        QCOMPARE(wires()[1].circuitId, u"C002"_s);
    }

    // Deleting, cutting and pasting wires keeps cables valid, and undo restores them.
    void cablesFollowWireEdits()
    {
        Document doc;
        Harness h;
        Connector a, b;
        a.id = u"a"_s;
        a.label = u"A"_s;
        b.id = u"b"_s;
        b.label = u"B"_s;
        for (Connector *c : {&a, &b}) {
            for (int i = 1; i <= 4; ++i)
                c->pins.push_back(Pin{c->id + u"%1"_s.arg(i), QString::number(i), {}, {}, {}, false, {}, {}, {}});
        }
        h.connectors = {a, b};
        for (int i = 1; i <= 4; ++i) {
            Wire w;
            w.id = u"w%1"_s.arg(i);
            w.endA = PinRef{u"a"_s, u"a%1"_s.arg(i)};
            w.endB = PinRef{u"b"_s, u"b%1"_s.arg(i)};
            h.wires.push_back(w);
        }
        // A twisted triple w1-w3 with shield w4.
        Cable cb = cable(u"cb"_s, u"TP"_s, {u"w1"_s, u"w2"_s, u"w3"_s});
        cb.shieldWireId = u"w4"_s;
        h.cables = {cb};
        doc.model()->reset(h);
        QUndoStack *stack = doc.undoStack();
        const auto cables = [&]() -> const std::vector<Cable> & { return doc.model()->harness().cables; };

        // Deleting a conductor and the shield: the cable keeps the other two.
        stack->push(removeItems(doc.model(), {}, {}, {}, {u"w2"_s, u"w4"_s}).release());
        QCOMPARE(cables().size(), size_t(1));
        QCOMPARE(cables()[0].wireIds, (std::vector<QString>{u"w1"_s, u"w3"_s}));
        QVERIFY(!cables()[0].shielded());
        // One more conductor gone: no cable is left.
        stack->push(removeItems(doc.model(), {}, {}, {}, {u"w3"_s}).release());
        QVERIFY(cables().empty());
        stack->undo();
        stack->undo();
        QVERIFY(doc.model()->harness() == h);

        // Cutting a conductor: both pieces stay in the cable, the second right after the first.
        QString piece;
        stack->push(cutWire(doc.model(), u"w2"_s, QPointF(0, 0), QPointF(10, 0), {}, &piece).release());
        QCOMPARE(cables()[0].wireIds, (std::vector<QString>{u"w1"_s, u"w2"_s, piece, u"w3"_s}));
        stack->undo();
        // Cutting the shield: the first piece stays the shield, the second is not in the cb.
        stack->push(cutWire(doc.model(), u"w4"_s, QPointF(0, 0), QPointF(10, 0), {}, &piece).release());
        QCOMPARE(cables()[0], cb);
        stack->undo();
        QVERIFY(doc.model()->harness() == h);

        // Pasting a copy of both connectors copies the cable onto the new wires.
        const Harness fragment = extractFragment(doc.model()->harness(), {u"a"_s, u"b"_s}, {});
        QSet<QString> pasted;
        stack->push(pasteFragment(doc.model(), fragment, QPointF(100, 0), &pasted).release());
        QCOMPARE(cables().size(), size_t(2));
        const Cable &copy = cables()[1];
        QCOMPARE(copy.wireIds.size(), size_t(3));
        QVERIFY(copy.wireIds[0] != u"w1"_s);
        QVERIFY(doc.model()->find<Wire>(copy.wireIds[0]));
        QVERIFY(doc.model()->find<Wire>(copy.shieldWireId));
        QVERIFY(copy.shieldWireId != u"w4"_s);
        stack->undo();
        QVERIFY(doc.model()->harness() == h);
    }

    // Picking a library housing fills the connector; terminal cells offer its parts first.
    // The cable panel keeps its rows at their natural height and shows no stray '&'.
    void cablePanelLayout()
    {
        Document doc;
        Harness h;
        Connector a;
        a.id = u"a"_s;
        a.label = u"A"_s;
        for (int i = 1; i <= 2; ++i)
            a.pins.push_back(Pin{u"a%1"_s.arg(i), QString::number(i), {}, {}, {}, false, {}, {}, {}});
        h.connectors = {a};
        Wire w1, w2;
        w1.id = u"w1"_s;
        w1.endA = PinRef{u"a"_s, u"a1"_s};
        w2.id = u"w2"_s;
        w2.endA = PinRef{u"a"_s, u"a2"_s};
        h.wires = {w1, w2};
        h.cables = {cable(u"cb"_s, u"TP1"_s, {u"w1"_s, u"w2"_s})};
        doc.model()->reset(h);

        CablePanel panel(&doc);
        panel.setCable(u"cb"_s);
        panel.resize(400, 1200); // much taller than the rows need
        panel.show();
        QVERIFY(QTest::qWaitForWindowExposed(&panel));

        for (QLabel *label : panel.findChildren<QLabel *>()) {
            if (label->text().contains(u'&'))
                QVERIFY2(label->buddy(), qPrintable(label->text()));
        }
        QPushButton *addShield = nullptr;
        for (auto *button : panel.findChildren<QPushButton *>()) {
            if (button->text() == u"Add Shield Wire"_s)
                addShield = button;
        }
        QVERIFY(addShield && addShield->isVisible());
        // Rows are not spread over the extra height: the shield button sits in the top half.
        QVERIFY(addShield->mapTo(&panel, QPoint(0, 0)).y() < panel.height() / 2);

        if (const QString out = qEnvironmentVariable("TBH_SCREENSHOT_DIR"); !out.isEmpty())
            panel.grab().save(out + u"/cable-panel.png"_s);
        panel.hide(); // a top-level panel would get a focus-out from its own destructor
    }

    void connectorPanelShownPinsField()
    {
        // Issue #6: "Pins on sheet" in the connector panel edits the current sheet's list.
        Document doc;
        Harness h = doc.model()->harness();
        Connector c;
        c.id = u"c1"_s;
        c.label = u"J1"_s;
        for (int i = 1; i <= 40; ++i)
            c.pins.push_back(Pin{u"p%1"_s.arg(i), QString::number(i), {}, {}, {}, false, {}, {}, {}});
        h.connectors.push_back(c);
        SchematicPlacement placement;
        placement.shownPins[kDefaultSheetId] = {u"p1"_s, u"p2"_s, u"p3"_s, u"p40"_s};
        placement.alsoOn[u"other"_s] = QPointF(0, 0);
        h.schematic.placements[u"c1"_s] = placement;
        h.schematic.sheets.push_back(SchematicSheet{u"other"_s, {}, {}});
        doc.model()->reset(h);
        ConnectorPanel panel(&doc);
        panel.setSchematicSheet(kDefaultSheetId);
        panel.setConnector(u"c1"_s);
        QLineEdit *field = nullptr;
        for (auto *edit : panel.findChildren<QLineEdit *>()) {
            if (edit->accessibleName() == u"Pins shown on this schematic sheet"_s)
                field = edit;
        }
        QVERIFY(field);
        QCOMPARE(field->text(), u"1-3, 40"_s);
        QSignalSpy requested(&panel, &ConnectorPanel::shownPinsRequested);
        field->setText(u"5-7"_s);
        emit field->editingFinished();
        QCOMPARE(requested.size(), 1);
        QCOMPARE(requested[0][1].toStringList(), (QStringList{u"p5"_s, u"p6"_s, u"p7"_s}));
        QVERIFY(!requested[0][2].toBool());
        field->setText(u"5, 99"_s); // no pin 99: nothing sent, the text stays to be fixed
        emit field->editingFinished();
        QCOMPARE(requested.size(), 1);
        QCOMPARE(field->text(), u"5, 99"_s);
        field->clear(); // empty: every pin
        emit field->editingFinished();
        QCOMPARE(requested.size(), 2);
        QVERIFY(requested[1][2].toBool());
        // Another sheet without a list shows all pins (empty field).
        panel.setSchematicSheet(u"other"_s);
        QCOMPARE(field->text(), QString());
    }

    // The button beside "Pins on sheet" goes back and forth, also with nothing wired.
    void wiredPinsButton()
    {
        Document doc;
        Harness h = doc.model()->harness();
        for (const QString &id : {u"c1"_s, u"c2"_s}) {
            Connector c;
            c.id = id;
            c.label = id;
            c.pins = {Pin{id + u"p1"_s, u"1"_s, {}, {}, {}, false, {}, {}, {}},
                      Pin{id + u"p2"_s, u"2"_s, {}, {}, {}, false, {}, {}, {}}};
            h.connectors.push_back(c);
            h.schematic.placements[id] = {};
        }
        doc.model()->reset(h);
        SelectionModel selection(doc.model());
        SchematicView view(&doc, &selection);
        ConnectorPanel panel(&doc);
        connect(&panel, &ConnectorPanel::shownPinsRequested, &view,
                [&](const QString &id, const QStringList &pins, bool all) {
                    view.setShownPins(id, all ? std::nullopt : std::optional(pins));
                });
        panel.setSchematicSheet(view.schematicScene()->currentSheet());
        panel.setConnector(u"c1"_s);
        auto *button = panel.findChild<QToolButton *>(u"shownPinsButton"_s);
        const auto &shown = [&]() -> const auto & { return doc.model()->placement(u"c1"_s)->shownPins; };
        QCOMPARE(button->text(), u"Wired"_s);
        for (int round = 0; round < 2; ++round) {
            button->click();
            QCOMPARE(shown().size(), size_t(1));
            QVERIFY(shown().begin()->second.isEmpty());
            QCOMPARE(button->text(), u"All"_s);
            button->click();
            QVERIFY(shown().empty());
            QCOMPARE(button->text(), u"Wired"_s);
        }
        button->click();
        doc.undoStack()->undo();
        QCOMPARE(button->text(), u"Wired"_s);

        // A wire drawn after that: Wired again, to bring its pin in.
        button->click();
        Wire w;
        w.id = u"w"_s;
        w.endA = PinRef{u"c1"_s, u"c1p2"_s};
        w.endB = PinRef{u"c2"_s, u"c2p1"_s};
        doc.model()->insert(w);
        QCOMPARE(button->text(), u"Wired"_s);
        button->click();
        QCOMPARE(shown().begin()->second, QStringList{u"c1p2"_s});
        QCOMPARE(button->text(), u"All"_s);
    }

    // #45: "Pins in print": used pins unless set; undoable.
    void pinsInPrint()
    {
        Document doc;
        Harness h = doc.model()->harness();
        Connector c;
        c.id = u"c1"_s;
        c.label = u"J1"_s;
        for (int i = 1; i <= 9; ++i)
            c.pins.push_back(Pin{u"p%1"_s.arg(i), QString::number(i), {}, {}, {}, false, {}, {}, {}});
        h.connectors.push_back(c);
        Wire w;
        w.id = u"w"_s;
        w.endA = PinRef{u"c1"_s, u"p2"_s};
        w.endB = PinRef{u"c1"_s, u"p3"_s};
        h.wires.push_back(w);
        doc.model()->reset(h);
        ConnectorPanel panel(&doc);
        panel.setConnector(u"c1"_s);
        QComboBox *which = nullptr;
        for (auto *combo : panel.findChildren<QComboBox *>())
            if (combo->accessibleName() == u"Pins in the printed pinout"_s)
                which = combo;
        QLineEdit *list = nullptr;
        for (auto *edit : panel.findChildren<QLineEdit *>())
            if (edit->accessibleName() == u"Pins to print"_s)
                list = edit;
        QVERIFY(which && list);
        auto connector = [&]() -> const Connector & { return doc.model()->harness().connectors[0]; };
        auto choose = [&](PrintedPins printed) {
            which->setCurrentIndex(which->findData(int(printed)));
            emit which->activated(which->currentIndex());
        };
        QCOMPARE(which->currentData().toInt(), int(PrintedPins::Used));
        QVERIFY(list->isHidden());
        choose(PrintedPins::All);
        QCOMPARE(connector().printedPins, PrintedPins::All);
        choose(PrintedPins::Chosen); // starts from the wired pins
        QVERIFY(!list->isHidden());
        QCOMPARE(list->text(), u"2, 3"_s);
        list->setText(u"1,2,3,9"_s);
        emit list->editingFinished();
        QCOMPARE(connector().printPinIds, (QStringList{u"p1"_s, u"p2"_s, u"p3"_s, u"p9"_s}));
        QCOMPARE(list->text(), u"1-3, 9"_s);
        const int count = doc.undoStack()->count();
        list->setText(u"1, 99"_s); // no such pin: nothing changes, the text stays to be fixed
        emit list->editingFinished();
        QCOMPARE(doc.undoStack()->count(), count);
        QCOMPARE(list->text(), u"1, 99"_s);
        choose(PrintedPins::Used);
        QVERIFY(connector().printPinIds.isEmpty() && list->isHidden());
        doc.undoStack()->undo();
        QCOMPARE(list->text(), u"1-3, 9"_s);
    }

    // #28: Properties shows the housing's picture, and the library page sets how large it prints.
    void housingPicture()
    {
        Document doc;
        ConnectorPart housing;
        housing.partNumber = u"PIC-1"_s;
        housing.cavityLabels = {u"1"_s};
        // Red, 2:1.
        housing.viewImage = "<svg xmlns='http://www.w3.org/2000/svg' viewBox='0 0 40 20'>"
                            "<rect width='40' height='20' fill='#ff0000'/></svg>";
        Library library;
        library.connectorParts = {housing};
        doc.model()->setUserLibrary(library);
        Harness h = doc.model()->harness();
        for (const QString &part : {u"PIC-1"_s, u"OTHER"_s}) {
            Connector c;
            c.id = part;
            c.label = part;
            c.partNumber = part;
            c.pins.push_back(Pin{part + u"-p"_s, u"1"_s, {}, {}, {}, false, {}, {}, {}});
            h.connectors.push_back(c);
        }
        doc.model()->reset(h);
        ConnectorPanel panel(&doc);
        auto *picture = panel.findChild<QWidget *>(u"housingPicture"_s);
        QVERIFY(picture);
        panel.resize(420, 700);
        panel.setConnector(u"PIC-1"_s);
        panel.show();
        QVERIFY(QTest::qWaitForWindowExposed(&panel));
        QVERIFY(picture->isVisible());
        QCOMPARE(picture->height(), 130); // 260 wide at 2:1
        const QImage shown = picture->grab().toImage();
        QCOMPARE(shown.pixelColor(shown.width() / 2, shown.height() / 2), QColor(255, 0, 0));
        if (const QString out = qEnvironmentVariable("TBH_SCREENSHOT_DIR"); !out.isEmpty())
            panel.grab().save(out + u"/connector-picture.png"_s);
        // No row for a connector without one; it follows the library and the part number.
        panel.setConnector(u"OTHER"_s);
        QVERIFY(!picture->isVisible());
        ConnectorPart other = housing;
        other.partNumber = u"OTHER"_s;
        library.connectorParts.push_back(other);
        doc.model()->setUserLibrary(library);
        QVERIFY(picture->isVisible());
        library.connectorParts[1].viewImage = "not a picture";
        doc.model()->setUserLibrary(library);
        QVERIFY(!picture->isVisible());
        panel.hide(); // as the main window is before it goes: takes the focus out of its fields

        LibraryPanel dialog(library);
        auto *scale = dialog.findChild<QSpinBox *>(u"viewImageScale"_s);
        QVERIFY(scale);
        QCOMPARE(scale->value(), 100);
        QVERIFY(scale->isEnabled()); // PIC-1 is selected
        scale->setValue(150);
        if (const QString out = qEnvironmentVariable("TBH_SCREENSHOT_DIR"); !out.isEmpty()) {
            dialog.resize(1000, 950);
            dialog.show();
            dialog.findChild<QTabWidget *>()->setCurrentIndex(2);
            QTest::qWait(50);
            dialog.grab().save(out + u"/library-print-scale.png"_s);
        }
        QVERIFY(dialog.save());
        QCOMPARE(dialog.library().connectorPart(u"PIC-1"_s)->viewImageScale, 150);
        QCOMPARE(dialog.library().connectorPart(u"OTHER"_s)->viewImageScale, 100);
    }

    void pinTableOffersContactsOfCavitySize()
    {
        // Issue #5: an HDP-style housing with size 20 cavities 1-2 and a size 16 cavity 3.
        // The Terminal cell's list shows only the contacts that fit each cavity.
        Document doc;
        Library lib;
        ConnectorPart housing;
        housing.partNumber = u"HDP-3"_s;
        housing.cavityLabels = {u"1"_s, u"2"_s, u"3"_s};
        housing.cavitySizes = {u"20"_s, u"20"_s, u"16"_s};
        housing.terminals = {u"T20"_s, u"T16"_s};
        lib.connectorParts = {housing};
        auto terminal = [](const QString &number, const QString &size) {
            PinPart p;
            p.partNumber = number;
            p.contactSize = size;
            return p;
        };
        lib.pinParts = {terminal(u"T20"_s, u"20"_s), terminal(u"T16"_s, u"16"_s), terminal(u"OTHER"_s, {})};
        doc.model()->setUserLibrary(lib);
        Harness h = doc.model()->harness();
        Connector c;
        c.id = u"c1"_s;
        c.label = u"X1"_s;
        c.partNumber = u"HDP-3"_s;
        for (int i = 1; i <= 3; ++i)
            c.pins.push_back(Pin{u"p%1"_s.arg(i), QString::number(i), {}, {}, {}, false, {}, {}, {}});
        h.connectors.push_back(c);
        doc.model()->reset(h);
        ConnectorPanel panel(&doc);
        panel.setConnector(u"c1"_s);
        panel.resize(600, 500);
        panel.show();
        QVERIFY(QTest::qWaitForWindowExposed(&panel));
        auto *view = panel.findChild<QTableView *>();
        auto *pins = static_cast<PinTableModel *>(view->model());
        // What the cell editor's list holds, as the user sees it.
        auto listed = [&](int row) {
            const QModelIndex index = pins->index(row, PinTableModel::Terminal);
            view->setCurrentIndex(index);
            view->edit(index);
            QStringList numbers;
            for (auto *line : view->viewport()->findChildren<QLineEdit *>()) {
                if (!line->completer())
                    continue;
                QAbstractItemModel *model = line->completer()->model();
                for (int r = 0; r < model->rowCount(); ++r)
                    numbers << model->index(r, 0).data(Qt::UserRole).toString();
                emit view->itemDelegate()->closeEditor(line, QAbstractItemDelegate::RevertModelCache);
            }
            QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete); // editor gone
            return numbers;
        };
        QCOMPARE(listed(0), QStringList{u"T20"_s});
        QCOMPARE(listed(1), QStringList{u"T20"_s});
        QCOMPARE(listed(2), QStringList{u"T16"_s});
        // The cell says which size the cavity takes.
        QCOMPARE(pins->index(2, PinTableModel::Terminal).data(Qt::ToolTipRole).toString(),
                 u"Cavity 3 takes size 16 contacts."_s);
        // A size 16 terminal typed into a size 20 cavity is flagged.
        QVERIFY(pins->setData(pins->index(0, PinTableModel::Terminal), u"T16"_s, Qt::EditRole));
        QTRY_VERIFY(pins->partWarnings(0, PinTableModel::Terminal).join(u' ').contains(u"takes size 20"_s)); // recomputed after the edit
    }

    void connectorFromLibraryHousing()
    {
        Document doc;
        Library lib;
        ConnectorPart housing;
        housing.partNumber = u"DT06-4S"_s;
        housing.manufacturer = u"TE Deutsch"_s;
        housing.family = u"Deutsch DT"_s;
        housing.description = u"4-way plug"_s;
        housing.gender = Gender::Female;
        housing.cavityLabels = {u"A"_s, u"B"_s, u"C"_s, u"D"_s};
        housing.terminals = {u"S16"_s};
        ConnectorPart small = housing;
        small.partNumber = u"DT06-2S"_s;
        small.cavityLabels = {u"1"_s, u"2"_s};
        lib.connectorParts = {housing, small};
        PinPart other;
        other.partNumber = u"OTHER"_s;
        PinPart socket;
        socket.partNumber = u"S16"_s;
        lib.pinParts = {other, socket};
        doc.model()->setUserLibrary(lib);

        Harness h = doc.model()->harness();
        Connector c;
        c.id = u"c1"_s;
        c.label = u"X1"_s;
        c.partNumber = u"OLD"_s;
        for (int i = 1; i <= 2; ++i)
            c.pins.push_back(Pin{u"p%1"_s.arg(i), QString::number(i), {}, {}, {}, false, {}, {}, {}});
        h.connectors.push_back(c);
        doc.model()->reset(h);
        doc.model()->setUserLibrary(lib);
        ConnectorPanel panel(&doc);
        panel.setConnector(u"c1"_s);
        QLineEdit *partNumber = nullptr;
        for (auto *edit : panel.findChildren<QLineEdit *>()) {
            if (edit->accessibleName() == u"Connector part number"_s)
                partNumber = edit;
        }
        QVERIFY(partNumber);
        const auto connector = [&] { return *doc.model()->find<Connector>(u"c1"_s); };
        const int undoBase = doc.undoStack()->count();

        partNumber->setText(u"dt06-4s"_s); // not exact: kept as typed, nothing filled
        emit partNumber->editingFinished();
        QCOMPARE(connector().partNumber, u"dt06-4s"_s);
        QCOMPARE(connector().pins.size(), size_t(2));

        partNumber->setText(u"DT06-4S"_s);
        emit partNumber->editingFinished();
        QCOMPARE(connector().partNumber, u"DT06-4S"_s);
        QCOMPARE(connector().manufacturer, u"TE Deutsch"_s);
        QCOMPARE(connector().description, u"Deutsch DT, 4-way plug"_s);
        QCOMPARE(connector().gender, Gender::Female);
        QCOMPARE(connector().pins.size(), size_t(4));
        QCOMPARE(connector().pins[0].id, u"p1"_s); // existing pins kept
        QCOMPARE(connector().pins[3].label, u"D"_s);
        QCOMPARE(doc.undoStack()->count(), undoBase + 2); // the typed text, then the housing

        // Terminal cells: only the housing's socket, not the rest of the library (issue #5).
        auto *pins = static_cast<PinTableModel *>(panel.findChild<QTableView *>()->model());
        const auto choices = pins->partChoices(PinTableModel::Terminal);
        QCOMPARE(choices.size(), size_t(1));
        QCOMPARE(choices[0].partNumber, u"S16"_s);
        QVERIFY(choices[0].madeForHousing);
        QVERIFY(pins->partChoices(PinTableModel::Notes).empty());

        // A smaller housing would lose the wire on pin D: cancelling changes nothing.
        Wire wire;
        wire.id = u"w1"_s;
        wire.endA = PinRef{u"c1"_s, connector().pins[3].id};
        wire.endB = PinRef{u"c1"_s, u"p1"_s};
        doc.undoStack()->push(addWire(doc.model(), wire, {}, u"wire"_s).release());
        QTimer::singleShot(0, [] {
            for (QWidget *w : QApplication::topLevelWidgets()) {
                if (auto *box = qobject_cast<QMessageBox *>(w))
                    box->reject();
            }
        });
        partNumber->setText(u"DT06-2S"_s);
        emit partNumber->editingFinished();
        QCOMPARE(connector().partNumber, u"DT06-4S"_s);
        QCOMPARE(connector().pins.size(), size_t(4));
        QCOMPARE(partNumber->text(), u"DT06-4S"_s); // the field shows the connector again

        doc.undoStack()->undo(); // the wire
        doc.undoStack()->undo(); // the housing, one step
        QCOMPARE(connector().partNumber, u"dt06-4s"_s);
        QCOMPARE(connector().pins.size(), size_t(2));
        // Optional look at the housing list and a terminal cell's list.
        const QString out = qEnvironmentVariable("TBH_SCREENSHOT_DIR");
        if (!out.isEmpty()) {
            doc.model()->setUserLibrary(libraryStore::defaultLibrary());
            partNumber->setText(u"DT06-4S"_s);
            emit partNumber->editingFinished();
            panel.resize(420, 700);
            panel.show();
            QVERIFY(QTest::qWaitForWindowExposed(&panel));
            for (auto *button : panel.findChildren<QToolButton *>()) {
                if (button->accessibleName() == u"Show library housings"_s)
                    button->click();
            }
            QTest::qWait(100);
            partNumber->completer()->popup()->grab().save(out + u"/housing-list.png"_s);
            partNumber->completer()->popup()->hide();
            auto *table = panel.findChild<QTableView *>();
            table->edit(table->model()->index(0, PinTableModel::Terminal));
            QTest::qWait(100);
            auto *editor = table->viewport()->findChild<QLineEdit *>();
            QVERIFY(editor && editor->completer());
            editor->completer()->popup()->grab().save(out + u"/terminal-list.png"_s);
        }
    }

    void pinTablePartWarnings()
    {
        // Terminal T20 takes 20 to 16 AWG: 0.51890 * 0.98 = 0.50852 to 1.30870 * 1.02 =
        // 1.33487 mm2. A 14 AWG wire (2.08091 mm2) is too large; 18 AWG (0.82280 mm2) fits.
        Document doc;
        Library lib;
        PinPart terminal;
        terminal.partNumber = u"T20"_s;
        terminal.wireMin = Gauge{20, GaugeSystem::Awg};
        terminal.wireMax = Gauge{16, GaugeSystem::Awg};
        lib.pinParts = {terminal};

        Harness h = doc.model()->harness();
        Connector c;
        c.id = u"c1"_s;
        c.label = u"X1"_s;
        c.pins = {Pin{u"p1"_s, u"1"_s, {}, u"T20"_s, {}, false, {}, {}, {}},
                  Pin{u"p2"_s, u"2"_s, {}, u"T20"_s, {}, false, {}, {}, {}}};
        h.connectors = {c};
        Splice sp;
        sp.id = u"s1"_s;
        sp.label = u"S1"_s;
        h.splices = {sp};
        Wire w;
        w.id = u"w1"_s;
        w.endA = PinRef{u"c1"_s, u"p1"_s};
        w.endB = SpliceRef{u"s1"_s};
        w.gauge = Gauge{14, GaugeSystem::Awg};
        h.wires = {w};
        doc.model()->setUserLibrary(lib);
        doc.model()->reset(h);

        PinTableModel model(&doc);
        model.setConnector(u"c1"_s);
        const QModelIndex p1Terminal = model.index(0, PinTableModel::Terminal);
        QVERIFY(!model.data(p1Terminal, Qt::DecorationRole).isNull());
        QVERIFY(model.data(p1Terminal, Qt::ToolTipRole).toString().contains(u"14 AWG"_s));
        QVERIFY(model.data(model.index(0, PinTableModel::Label), Qt::DecorationRole).isNull());
        QVERIFY(model.data(model.index(1, PinTableModel::Terminal), Qt::DecorationRole).isNull()); // no wire

        // A wire edit clears the mark, without touching the connector.
        QSignalSpy changed(&model, &QAbstractItemModel::dataChanged);
        w.gauge = Gauge{18, GaugeSystem::Awg};
        doc.undoStack()->push(new UpdateEntityCommand<Wire>(doc.model(), w, u"gauge"_s));
        QTRY_VERIFY(model.data(p1Terminal, Qt::DecorationRole).isNull());
        QVERIFY(!changed.isEmpty());

        // With checks turned off in Preferences nothing is marked.
        doc.undoStack()->undo();
        QTRY_VERIFY(!model.data(p1Terminal, Qt::DecorationRole).isNull());
        preferences::setCheckParts(false);
        doc.partWarnings()->refresh();
        QVERIFY(model.data(p1Terminal, Qt::DecorationRole).isNull());
        QVERIFY(doc.partWarnings()->isEmpty());
        preferences::setCheckParts(true);
        doc.partWarnings()->refresh();
        QVERIFY(!model.data(p1Terminal, Qt::DecorationRole).isNull());
    }

    // #7 step 1: library folders besides the personal library, one of them writable.
    void libraryFolders()
    {
        QSettings().clear();
        QFile::remove(libraryStore::userLibraryPath());
        QTemporaryDir dir;
        const QString team = dir.filePath(u"team"_s), missing = dir.filePath(u"missing"_s), broken = dir.filePath(u"broken"_s),
                      fresh = dir.filePath(u"fresh"_s);
        auto wireTypes = [](const Library &lib) {
            QStringList names;
            for (const WireType &t : lib.wireTypes)
                names << t.id + u'=' + t.name;
            return names;
        };
        Library personal;
        personal.wireTypes = {WireType{u"gxl"_s, u"GXL mine"_s, {}, false, {}}};
        QVERIFY(libraryStore::saveUserLibrary(personal, nullptr));
        Library shared;
        shared.wireTypes = {WireType{u"gxl"_s, u"GXL team"_s, {}, false, {}}, WireType{u"txl"_s, u"TXL team"_s, {}, false, {}}};
        QVERIFY(QDir().mkpath(team));
        {
            QFile f(team + u"/library.json"_s);
            QVERIFY(f.open(QIODevice::WriteOnly));
            f.write(io::serializeLibrary(shared));
        }
        QVERIFY(QDir().mkpath(broken));
        {
            QFile f(broken + u"/library.json"_s);
            QVERIFY(f.open(QIODevice::WriteOnly));
            f.write("{ not json");
        }
        // Every seed entry already offered: the personal library loads as saved.
        QSettings().setValue(u"library/seedEntriesOffered"_s, libraryStore::seedEntryKeys(libraryStore::defaultLibrary()));
        // The list: cleaned, duplicates and blanks dropped.
        libraryStore::setLibraryFolders({team, missing + u"/"_s, broken, team, u"  "_s});
        QCOMPARE(libraryStore::libraryFolders(), (QStringList{team, missing, broken}));
        QCOMPARE(libraryStore::writableLibraryFolder(), QString()); // personal by default
        // Hand-edited settings are cleaned on read too.
        QSettings().setValue(u"library/folders"_s, QStringList{team, u""_s, team + u"/"_s});
        QCOMPARE(libraryStore::libraryFolders(), QStringList{team});
        libraryStore::setLibraryFolders({team, missing, broken});

        // Personal first: its GXL wins; the team's TXL is added; missing/broken skipped, warned.
        auto loaded = libraryStore::loadLibraries();
        QCOMPARE(wireTypes(loaded.merged), (QStringList{u"gxl=GXL mine"_s, u"txl=TXL team"_s}));
        QCOMPARE(wireTypes(loaded.writable), QStringList{u"gxl=GXL mine"_s});
        QCOMPARE(loaded.writableFolder, QString());
        QCOMPARE(loaded.sources.size(), size_t(2));
        QCOMPARE(loaded.warnings.size(), 2);
        QVERIFY(loaded.warnings[0].contains(QDir::toNativeSeparators(missing)));
        QVERIFY(loaded.warnings[1].contains(QDir::toNativeSeparators(broken)));

        // The team folder writable: it comes first and is what gets saved; personal untouched.
        libraryStore::setWritableLibraryFolder(team);
        loaded = libraryStore::loadLibraries();
        QCOMPARE(loaded.writableFolder, team);
        QCOMPARE(wireTypes(loaded.merged), (QStringList{u"gxl=GXL team"_s, u"txl=TXL team"_s}));
        QCOMPARE(wireTypes(loaded.writable), (QStringList{u"gxl=GXL team"_s, u"txl=TXL team"_s}));
        Library edited = loaded.writable;
        edited.wireTypes.push_back(WireType{u"sxl"_s, u"SXL"_s, {}, false, {}});
        QVERIFY(libraryStore::saveWritableLibrary(loaded.writableFolder, edited, nullptr));
        loaded = libraryStore::loadLibraries();
        QCOMPARE(wireTypes(loaded.writable).size(), 3);
        {
            QFile f(libraryStore::userLibraryPath());
            QVERIFY(f.open(QIODevice::ReadOnly));
            QCOMPARE(wireTypes(*io::deserializeLibrary(f.readAll(), nullptr)), QStringList{u"gxl=GXL mine"_s});
        }

        // A writable folder without a library yet starts empty (no warning); its file is made on save.
        QVERIFY(QDir().mkpath(fresh));
        libraryStore::setLibraryFolders({team, fresh});
        libraryStore::setWritableLibraryFolder(fresh);
        loaded = libraryStore::loadLibraries();
        QCOMPARE(loaded.writableFolder, fresh);
        QVERIFY(loaded.writable.wireTypes.empty());
        QVERIFY(loaded.warnings.isEmpty());
        QVERIFY(libraryStore::saveWritableLibrary(loaded.writableFolder, loaded.writable, nullptr));
        QVERIFY(QFile::exists(fresh + u"/library.json"_s));

        // An unreadable writable folder is never written: edits go to the personal library.
        libraryStore::setLibraryFolders({broken});
        libraryStore::setWritableLibraryFolder(broken);
        loaded = libraryStore::loadLibraries();
        QCOMPARE(loaded.writableFolder, QString());
        QCOMPARE(wireTypes(loaded.writable), QStringList{u"gxl=GXL mine"_s});
        // A writable folder no longer listed means the personal library.
        libraryStore::setLibraryFolders({team});
        QCOMPARE(libraryStore::writableLibraryFolder(), QString());

        QSettings().clear();
        QFile::remove(libraryStore::userLibraryPath());
    }

    // #13 step 2: inserting an assembly copies it in one undo step: clashing labels numbered,
    // fresh ids and circuit ids, centred where asked, the wires between its items, and the
    // parts the user's libraries lack added to the drawing's embedded parts (D13-4) but not
    // the parts the user has. Undo takes all of it back, embedded parts included.
    void insertAssemblyIsOneCopy()
    {
        Document doc;
        Library user;
        ConnectorPart known;
        known.partNumber = u"KNOWN-1"_s;
        known.description = u"mine"_s;
        user.connectorParts = {known};
        doc.model()->setUserLibrary(user);
        Harness h;
        Connector existing;
        existing.id = u"e1"_s;
        existing.label = u"ECU"_s;
        h.connectors = {existing};
        doc.model()->reset(h);

        Harness assembly;
        assembly.info.name = u"MotoHawk"_s;
        auto connector = [](const QString &id, const QString &label, const QString &part) {
            Connector c;
            c.id = id;
            c.label = label;
            c.partNumber = part;
            Pin pin;
            pin.id = id + u"-1"_s;
            pin.label = u"1"_s;
            pin.circuitText = u"CAN H"_s;
            c.pins = {pin};
            return c;
        };
        assembly.connectors = {connector(u"a"_s, u"ECU"_s, u"MX-112"_s), connector(u"b"_s, u"ECU B"_s, u"KNOWN-1"_s)};
        Wire w;
        w.id = u"aw"_s;
        w.circuitId = u"C001"_s;
        w.endA = PinRef{u"a"_s, u"a-1"_s};
        w.endB = PinRef{u"b"_s, u"b-1"_s};
        assembly.wires = {w};
        assembly.schematic.placements[u"a"_s] = SchematicPlacement{QPointF(0, 0), false, 0, {}};
        assembly.schematic.placements[u"b"_s] = SchematicPlacement{QPointF(200, 100), false, 0, {}};
        ConnectorPart mx;
        mx.partNumber = u"MX-112"_s;
        mx.approximate = true;
        ConnectorPart theirs = known;
        theirs.description = u"theirs"_s;
        assembly.library.connectorParts = {mx, theirs};

        QSet<QString> newIds;
        doc.undoStack()->push(insertAssembly(doc.model(), assembly, QPointF(500, 300), &newIds).release());
        const Harness &after = doc.model()->harness();
        QCOMPARE(after.connectors.size(), size_t(3));
        QCOMPARE(newIds.size(), 2);
        QStringList labels;
        for (const Connector &c : after.connectors)
            labels << c.label;
        QCOMPARE(labels, (QStringList{u"ECU"_s, u"ECU-2"_s, u"ECU B"_s}));
        const Connector &a = after.connectors[1];
        const Connector &b = after.connectors[2];
        QVERIFY(newIds.contains(a.id) && newIds.contains(b.id) && a.id != u"a"_s);
        QCOMPARE(a.pins[0].circuitText, u"CAN H"_s);
        QCOMPARE(after.wires.size(), size_t(1));
        QCOMPARE(std::get<PinRef>(after.wires[0].endA).connectorId, a.id);
        QCOMPARE(std::get<PinRef>(after.wires[0].endB).connectorId, b.id);
        // Centred on (500, 300): the items spanned (0,0)-(200,100), centre (100, 50).
        QCOMPARE(doc.model()->placement(a.id)->position, QPointF(400, 250));
        QCOMPARE(doc.model()->placement(b.id)->position, QPointF(600, 350));
        // MX-112 came along (still approximate); the user's KNOWN-1 is used, not theirs.
        QVERIFY(doc.model()->library().connectorPart(u"MX-112"_s));
        QVERIFY(doc.model()->library().connectorPart(u"MX-112"_s)->approximate);
        QCOMPARE(after.library.connectorParts.size(), size_t(1));
        QCOMPARE(doc.model()->library().connectorPart(u"KNOWN-1"_s)->description, u"mine"_s);
        QCOMPARE(doc.undoStack()->count(), 1);
        QCOMPARE(doc.undoStack()->undoText(), u"Insert assembly MotoHawk"_s);

        // Inserted again: the next free label.
        doc.undoStack()->push(insertAssembly(doc.model(), assembly, QPointF(0, 0), nullptr).release());
        QCOMPARE(doc.model()->harness().connectors[3].label, u"ECU-3"_s);
        QCOMPARE(doc.model()->harness().connectors[4].label, u"ECU B-2"_s);
        QVERIFY(doc.model()->harness().wires[0].circuitId != doc.model()->harness().wires[1].circuitId);
        doc.undoStack()->undo();
        doc.undoStack()->undo();
        QCOMPARE(doc.model()->harness().connectors.size(), size_t(1));
        QVERIFY(doc.model()->harness().wires.empty());
        QVERIFY(doc.model()->harness().library.isEmpty());
        QVERIFY(!doc.model()->library().connectorPart(u"MX-112"_s));
        doc.undoStack()->redo();
        QCOMPARE(doc.model()->harness().connectors.size(), size_t(3));
        QVERIFY(doc.model()->library().connectorPart(u"MX-112"_s));
    }

    // Phase 9 D: Harness panel > Copyright owner: one undo step, saved in the harness; its
    // placeholder shows the Preferences company used when it is empty.
    // #21: the dialog's table and what it gives back; one undo step for history and revision.
    void revisionHistoryDialog()
    {
        HarnessInfo info;
        info.revision = u"C"_s;
        auto tableOf = [](RevisionHistoryDialog &dialog) { return dialog.findChild<QTableWidget *>(); };
        {
            // The first entry is the revision the harness is at, dated today.
            RevisionHistoryDialog first(info);
            QCOMPARE(first.result(), info);
            first.addEntry();
            QCOMPARE(tableOf(first)->item(0, 0)->text(), u"C"_s);
            QCOMPARE(tableOf(first)->item(0, 3)->text(), QDate::currentDate().toString(Qt::ISODate));
        }
        info.revisions = {{u"B"_s, u"wiring"_s, u"MEH"_s, u"2026-03-30"_s}, {u"C"_s, u"typo"_s, u"MEH"_s, u"2026-04-22"_s}};
        RevisionHistoryDialog dialog(info);
        QTableWidget *table = tableOf(dialog);
        QCheckBox *setRevision = dialog.findChild<QCheckBox *>();
        QVERIFY(setRevision->isHidden()); // the title block is at C already
        dialog.addEntry();
        QCOMPARE(table->rowCount(), 3);
        QCOMPARE(table->item(2, 0)->text(), u"D"_s);
        QCOMPARE(table->item(2, 2)->text(), u"MEH"_s);
        table->item(2, 1)->setText(u"new part"_s);
        QVERIFY(!setRevision->isHidden());
        QVERIFY(setRevision->text().contains(u"from C to D"_s));
        QCOMPARE(dialog.result().revision, u"D"_s);
        QCOMPARE(dialog.result().revisions.size(), size_t(3));
        setRevision->setChecked(false);
        QCOMPARE(dialog.result().revision, u"C"_s);
        // Reorder, remove, and rows left empty.
        auto button = [&](const QString &text) {
            for (QPushButton *b : dialog.findChildren<QPushButton *>())
                if (b->text() == text)
                    return b;
            return static_cast<QPushButton *>(nullptr);
        };
        table->setCurrentCell(2, 0);
        button(u"Move &Up"_s)->click();
        QCOMPARE(dialog.result().revisions[1].revision, u"D"_s);
        QCOMPARE(table->currentRow(), 1);
        button(u"Re&move"_s)->click();
        QCOMPARE(dialog.result().revisions, info.revisions);
        for (int c = 0; c < 4; ++c)
            table->item(1, c)->setText(u" "_s);
        QCOMPARE(dialog.result().revisions.size(), size_t(1));
    }

    void revisionHistoryFromThePanel()
    {
        Document doc;
        HarnessPanel panel(&doc);
        QPushButton *history = nullptr;
        for (QPushButton *b : panel.findChildren<QPushButton *>())
            if (b->text().startsWith(u"&History"_s))
                history = b;
        QVERIFY(history);
        const int before = doc.undoStack()->count();
        QTimer::singleShot(0, &panel, [] {
            auto *dialog = qobject_cast<RevisionHistoryDialog *>(QApplication::activeModalWidget());
            QVERIFY(dialog);
            dialog->addEntry(); // the description cell is open for typing
            dialog->findChild<QTableWidget *>()->findChild<QLineEdit *>()->setText(u"init"_s);
            dialog->accept();
        });
        history->click();
        const HarnessInfo &info = doc.model()->harness().info;
        QCOMPARE(info.revisions.size(), size_t(1));
        QCOMPARE(info.revisions[0].revision, u"A"_s);
        QCOMPARE(info.revisions[0].description, u"init"_s); // the open cell is kept
        QCOMPARE(info.revision, u"A"_s);
        QCOMPARE(history->text(), u"&History (1)..."_s);
        QCOMPARE(doc.undoStack()->count(), before + 1);
        doc.undoStack()->undo();
        QVERIFY(info.revisions.empty() && info.revision.isEmpty());
        QCOMPARE(history->text(), u"&History..."_s);
    }

    void copyrightOwnerField()
    {
        QSettings().remove(u"preferences/companyName"_s);
        Document doc;
        auto ownerOf = [](HarnessPanel &panel) {
            QLineEdit *owner = nullptr;
            for (QLineEdit *edit : panel.findChildren<QLineEdit *>())
                if (edit->toolTip().startsWith(u"The business that designed"_s))
                    owner = edit;
            return owner;
        };
        {
            HarnessPanel none(&doc);
            QVERIFY(ownerOf(none));
            QCOMPARE(ownerOf(none)->placeholderText(), u"None set"_s);
        }
        preferences::setCompanyName(u"Shop B"_s);
        HarnessPanel panel(&doc);
        QLineEdit *owner = ownerOf(panel);
        QCOMPARE(owner->placeholderText(), u"Shop B (from Preferences)"_s);
        const int before = doc.undoStack()->count();
        owner->setText(u" Shop A "_s);
        emit owner->editingFinished();
        QCOMPARE(doc.model()->harness().info.copyrightOwner, u"Shop A"_s);
        QCOMPARE(doc.undoStack()->count(), before + 1);
        doc.undoStack()->undo();
        QVERIFY(doc.model()->harness().info.copyrightOwner.isEmpty());
        QVERIFY(owner->text().isEmpty()); // the panel follows the undo
        QSettings().remove(u"preferences/companyName"_s);
    }

    // New inch drawings round cut lengths up to 1/16 in, shown as such; switching the units
    // takes the standard along in the same undo step, and a rounding the user typed to the
    // nearest whole millimeter (1/8 in = 3.175 mm: 3 mm).
    void roundingFollowsTheUnits()
    {
        QSettings().clear(); // inches by default
        Document doc;
        doc.newHarness();
        HarnessPanel panel(&doc);
        QLineEdit *field = nullptr;
        for (QLineEdit *edit : panel.findChildren<QLineEdit *>())
            if (edit->accessibleName() == u"Round cut length up to"_s)
                field = edit;
        QComboBox *units = nullptr;
        for (QComboBox *combo : panel.findChildren<QComboBox *>())
            if (combo->findData(int(Units::Millimeters)) >= 0)
                units = combo;
        QVERIFY(field && units);
        auto stored = [&] { return doc.model()->harness().settings.lengthRoundingIncrementMm; };
        auto choose = [&](Units u) {
            units->setCurrentIndex(units->findData(int(u)));
            emit units->activated(units->currentIndex());
        };
        QCOMPARE(stored(), 1.5875);
        QCOMPARE(field->text(), u"1/16"_s);
        emit field->editingFinished(); // untouched: nothing changes
        QCOMPARE(doc.undoStack()->count(), 0);
        choose(Units::Millimeters);
        QCOMPARE(stored(), 1.0);
        QCOMPARE(field->text(), u"1"_s);
        doc.undoStack()->undo();
        QCOMPARE(stored(), 1.5875);
        QCOMPARE(doc.model()->harness().info.units, Units::Inches);
        field->setText(u"1/8"_s);
        emit field->editingFinished();
        QCOMPARE(stored(), 3.175); // 25.4 / 8
        QCOMPARE(field->text(), u"1/8"_s);
        choose(Units::Millimeters);
        QCOMPARE(stored(), 3.0);
        QCOMPARE(field->text(), u"3"_s);
    }

    // #32: Convert Units is one undo step and changes no size.
    void convertUnitsIsOneStep()
    {
        QSettings().clear();
        Document doc;
        doc.newHarness();
        HarnessModel *model = doc.model();
        QVERIFY(!convertUnits(model, Units::Inches)); // it is in inches
        const auto allowances = model->harness().settings.stripAllowanceMm;
        doc.undoStack()->push(convertUnits(model, Units::Millimeters).release());
        QCOMPARE(doc.undoStack()->count(), 1);
        QCOMPARE(model->harness().info.units, Units::Millimeters);
        QCOMPARE(model->harness().settings.lengthRoundingIncrementMm, 1.0);
        QCOMPARE(model->harness().settings.stripAllowanceMm, allowances);
        doc.undoStack()->undo();
        QCOMPARE(model->harness().info.units, Units::Inches);
        QCOMPARE(model->harness().settings.lengthRoundingIncrementMm, 1.5875);
    }

    // Saved drawings carry the old 1 mm default: opened in inches it becomes 1/16 in = 1.5875 mm.
    // Metric drawings and a rounding of the user's own (1/8 in = 3.175 mm) stay.
    void oldRoundingDefaultIsReplacedOnOpen()
    {
        QTemporaryDir dir;
        const QString path = dir.filePath(u"old.tbh"_s);
        auto opened = [&](Units units, double rounding) {
            Harness h;
            h.info.units = units;
            h.settings.lengthRoundingIncrementMm = rounding;
            QString error;
            Document doc;
            if (!io::writeTbhFile(path, h, &error) || !doc.open(path, &error))
                return -1.0;
            return doc.isModified() ? -2.0 : doc.model()->harness().settings.lengthRoundingIncrementMm;
        };
        QCOMPARE(opened(Units::Inches, 1.0), 1.5875);
        QCOMPARE(opened(Units::Inches, 3.175), 3.175);
        QCOMPARE(opened(Units::Inches, 0.0), 0.0);
        QCOMPARE(opened(Units::Millimeters, 1.0), 1.0);
        QCOMPARE(opened(Units::Centimeters, 1.0), 1.0);
    }

    // User report: 1.5 mm2 in a size 16 Deutsch solid contact and 0.75 mm2 in a size 20 were
    // flagged. The shipped contacts carry TE's mm2 ratings (resources/default-library/README.md).
    void seededDeutschContactsTakeMetricWire()
    {
        const Library shipped = libraryStore::defaultLibrary();
        auto fit = [&](const QString &partNumber, Gauge gauge) {
            const PinPart *part = shipped.pinPart(PinPartKind::Terminal, partNumber);
            return part ? calc::wireSizeFit(*part, gauge) : calc::Fit::Unknown;
        };
        const Gauge mm2_150{1.5, GaugeSystem::Mm2}, mm2_250{2.5, GaugeSystem::Mm2}, mm2_075{0.75, GaugeSystem::Mm2};
        for (const QString &pn : {u"0460-202-16141"_s, u"0462-201-16141"_s}) {
            QCOMPARE(fit(pn, mm2_150), calc::Fit::Fits);     // TE: 0.5-1.5 mm2
            QCOMPARE(fit(pn, mm2_075), calc::Fit::Fits);
            QCOMPARE(fit(pn, mm2_250), calc::Fit::TooLarge);
            QCOMPARE(fit(pn, Gauge{14, GaugeSystem::Awg}), calc::Fit::TooLarge);
            QCOMPARE(fit(pn, Gauge{16, GaugeSystem::Awg}), calc::Fit::Fits);
        }
        // Size 20: TE rates it 24-20 AWG / up to 0.5 mm2, so 0.75 mm2 is still flagged.
        QCOMPARE(fit(u"0460-202-20141"_s, Gauge{0.5, GaugeSystem::Mm2}), calc::Fit::Fits);
        QCOMPARE(fit(u"0460-202-20141"_s, mm2_075), calc::Fit::TooLarge);
        QCOMPARE(fit(u"0462-203-12141"_s, mm2_250), calc::Fit::Fits);   // size 12: 2-3 mm2
        QCOMPARE(fit(u"1062-16-0122"_s, mm2_150), calc::Fit::Fits);     // 0.75-2 mm2
        // Every seeded TE Deutsch contact has a mm2 rating, and it stays approximate.
        int deutsch = 0;
        for (const PinPart &p : shipped.pinParts) {
            if (p.kind != PinPartKind::Terminal || !p.manufacturer.contains(u"Deutsch"_s))
                continue;
            ++deutsch;
            QVERIFY2(p.wireMinMm2 && p.wireMaxMm2, qPrintable(p.partNumber));
            QVERIFY(p.approximate);
        }
        QCOMPARE(deutsch, 10);
    }

    // #8: wedgelocks added to seed housings a user already has reach their copy once, unless
    // they gave the housing accessories of their own.
    void seedAccessoriesReachExistingHousings()
    {
        // The shipped seed has them.
        const Library shipped = libraryStore::defaultLibrary();
        QVERIFY(shipped.connectorPart(u"DT06-2S"_s));
        QCOMPARE(shipped.connectorPart(u"DT06-2S"_s)->accessories,
                 (std::vector<HousingAccessory>{HousingAccessory{u"Wedgelock"_s, u"W2S"_s, 1}}));
        QCOMPARE(shipped.connectorPart(u"DTM04-12PA"_s)->accessories.front().partNumber, u"WM-12P"_s);

        ConnectorPart dt;
        dt.partNumber = u"DT06-2S"_s;
        ConnectorPart own = dt;
        own.partNumber = u"DT06-3S"_s;
        Library older; // a library from before v0.1.3: the housings, no accessories
        older.connectorParts = {dt, own};
        Library seed = older;
        seed.connectorParts[0].accessories = {HousingAccessory{u"Wedgelock"_s, u"W2S"_s, 1}};
        seed.connectorParts[1].accessories = {HousingAccessory{u"Wedgelock"_s, u"W3S"_s, 1}};
        Library mine = older;
        mine.connectorParts[1].accessories = {HousingAccessory{u"Wedgelock"_s, u"MY-W3S"_s, 1}};
        QSettings().setValue(u"library/seedEntriesOffered"_s, libraryStore::seedEntryKeys(older));
        const Library got = libraryStore::withNewSeedEntries(mine, seed);
        QCOMPARE(got.connectorPart(u"DT06-2S"_s)->accessories, seed.connectorParts[0].accessories);
        QCOMPARE(got.connectorPart(u"DT06-3S"_s)->accessories.front().partNumber, u"MY-W3S"_s); // theirs kept
        // Once only: removed by the user, they do not come back.
        Library cleared = got;
        cleared.connectorParts[0].accessories.clear();
        QCOMPARE(libraryStore::withNewSeedEntries(cleared, seed), cleared);
        QFile::remove(libraryStore::userLibraryPath());
    }

    // Splice covering (Phase 12): the shipped seed has 2:1 standard and 3:1 adhesive-lined
    // heat shrink, down to the small sizes splices need, all approximate; Auto set to
    // adhesive-lined picks a 3:1 size for a typical splice. The adhesive-lined flag reaches a
    // user's unedited (still approximate) copy of a 3:1 seed entry once.
    void seedHeatShrinkForSplices()
    {
        const Library shipped = libraryStore::defaultLibrary();
        int standard = 0, adhesive = 0;
        for (const Sleeving &s : shipped.sleevings) {
            if (s.kind != SleevingKind::HeatShrink)
                continue;
            QVERIFY(s.approximate);
            (s.adhesiveLined ? adhesive : standard)++;
            QCOMPARE(s.adhesiveLined, s.family.contains(u"3:1"_s));
        }
        QVERIFY2(standard >= 8 && adhesive >= 7, qPrintable(u"%1 %2"_s.arg(standard).arg(adhesive)));
        QVERIFY(shipped.sleeving(u"seed-hs3-1-8"_s) && shipped.sleeving(u"seed-hs3-3-16"_s));
        // Two 18 AWG wires (estimated 2.18 mm), packing 0.7: D = sqrt(2 * 2.18^2 / 0.7) = 3.68,
        // 10 % margin 4.05: 3:1 3/16 in (4.8 / 1.6) goes over and grips.
        Harness h;
        Splice s{u"s"_s, u"S1"_s, {}, {}};
        s.covering = SpliceCovering{SpliceCoveringKind::HeatShrink, {}, {}, 25.4, ShrinkPick::AdhesiveLined};
        h.splices = {s};
        for (int i = 0; i < 2; ++i) {
            Wire w;
            w.id = u"w%1"_s.arg(i);
            w.gauge = Gauge{18, GaugeSystem::Awg};
            w.endA = SpliceRef{u"s"_s};
            w.endB = FreeEndRef{u"f"_s};
            h.wires.push_back(w);
        }
        h.settings.packingFactor = 0.7;
        h.settings.sleevingDiameterMarginPercent = 10;
        const calc::SpliceCoveringPick pick = calc::spliceCoveringPart(h, shipped, h.splices[0]);
        QVERIFY(pick.sleeving);
        QCOMPARE(pick.sleeving->id, u"seed-hs3-3-16"_s);

        // An existing library: its 3:1 copies came without the flag; one was edited.
        Library older;
        Sleeving copy = *shipped.sleeving(u"seed-hs3-1-4"_s);
        copy.adhesiveLined = false;
        Sleeving edited = *shipped.sleeving(u"seed-hs3-3-8"_s);
        edited.adhesiveLined = false;
        edited.approximate = false; // the user's own numbers now
        older.sleevings = {copy, edited};
        QSettings().setValue(u"library/seedEntriesOffered"_s, libraryStore::seedEntryKeys(older));
        const Library got = libraryStore::withNewSeedEntries(older, shipped);
        QVERIFY(got.sleeving(u"seed-hs3-1-4"_s)->adhesiveLined);
        QVERIFY(!got.sleeving(u"seed-hs3-3-8"_s)->adhesiveLined); // theirs, left alone
        QVERIFY(got.sleeving(u"seed-hs3-1-8"_s));                  // new sizes offered
        // Once only: unticked by the user, it does not come back.
        Library cleared = got;
        for (Sleeving &sl : cleared.sleevings)
            sl.adhesiveLined = false;
        QSettings().setValue(u"library/seedEntriesOffered"_s, libraryStore::seedEntryKeys(shipped));
        QCOMPARE(libraryStore::withNewSeedEntries(cleared, shipped), cleared);
        QFile::remove(libraryStore::userLibraryPath());
    }

    // #29: the ProWire markers a tester posted, not checked: approximate, no size or wire range.
    void seedIdentMarkers()
    {
        const Library shipped = libraryStore::defaultLibrary();
        QCOMPARE(shipped.identParts.size(), size_t(10));
        for (int digit = 0; digit <= 9; ++digit) {
            const IdentPart &p = shipped.identParts[size_t(digit)];
            QCOMPARE(p.digit, digit);
            QVERIFY(p.approximate && p.size.isEmpty() && !p.wireMinMm && !p.wireMaxMm);
        }
        QCOMPARE(shipped.identParts[0].partNumber, u"125-BLACK-250"_s);
        QCOMPARE(shipped.identParts[7].partNumber, u"125-VIO-250"_s);
        // An existing library gets them once.
        Library older;
        QSettings().setValue(u"library/seedEntriesOffered"_s, QStringList{});
        QCOMPARE(libraryStore::withNewSeedEntries(older, shipped).identParts, shipped.identParts);
        QVERIFY(libraryStore::withNewSeedEntries(older, shipped).identParts.empty());
        QFile::remove(libraryStore::userLibraryPath());
    }

    // TE's mm2 ratings (Phase 8) reach the user's copy of a seeded contact once, only where it
    // has no metric rating of its own; a drawing's embedded copy is not touched.
    void seedMetricRatingsReachExistingContacts()
    {
        PinPart socket; // the user's copy from before: 20-16 AWG, no mm2
        socket.partNumber = u"0462-201-16141"_s;
        socket.wireMin = Gauge{20, GaugeSystem::Awg};
        socket.wireMax = Gauge{16, GaugeSystem::Awg};
        PinPart pin = socket;
        pin.partNumber = u"0460-202-16141"_s;
        Library older;
        older.pinParts = {socket, pin};
        Library seed = older;
        for (PinPart &p : seed.pinParts) {
            p.wireMinMm2 = 0.5;
            p.wireMaxMm2 = 1.5;
        }
        Library mine = older;
        mine.pinParts[1].wireMaxMm2 = 1.0; // typed in by the user: kept as it is
        QSettings().setValue(u"library/seedEntriesOffered"_s, libraryStore::seedEntryKeys(older));
        const Library got = libraryStore::withNewSeedEntries(mine, seed);
        const PinPart *gotSocket = got.pinPart(PinPartKind::Terminal, u"0462-201-16141"_s);
        QCOMPARE(gotSocket->wireMinMm2, std::optional<double>(0.5));
        QCOMPARE(gotSocket->wireMaxMm2, std::optional<double>(1.5));
        QCOMPARE(gotSocket->wireMin, socket.wireMin); // AWG as it was
        const PinPart *gotPin = got.pinPart(PinPartKind::Terminal, u"0460-202-16141"_s);
        QCOMPARE(gotPin->wireMinMm2, std::nullopt);
        QCOMPARE(gotPin->wireMaxMm2, std::optional<double>(1.0));
        // Saved, and once only: cleared by the user, it does not come back.
        auto saved = libraryStore::loadUserLibrary(nullptr);
        QCOMPARE(saved.pinPart(PinPartKind::Terminal, u"0462-201-16141"_s)->wireMaxMm2, std::optional<double>(1.5));
        Library cleared = got;
        for (PinPart &p : cleared.pinParts)
            if (p.partNumber == u"0462-201-16141"_s)
                p.wireMinMm2 = p.wireMaxMm2 = std::nullopt;
        QCOMPARE(libraryStore::withNewSeedEntries(cleared, seed), cleared);
        QFile::remove(libraryStore::userLibraryPath());
        // The shipped seed offers it for the size 16 contacts.
        const QStringList keys = libraryStore::seedEntryKeys(libraryStore::defaultLibrary());
        QVERIFY(keys.contains(u"metricRating:0462-201-16141"_s));
        QVERIFY(keys.contains(u"metricRating:0460-202-16141"_s));
    }

    void seedEntriesReachOlderLibraries()
    {
        // A seed with two entries from before v0.1.2 (wire type seed-txl since v0.1.0,
        // housing DT04-2P since v0.1.1) and two new ones (seed-new, NEW-1).
        Library seed;
        seed.wireTypes = {WireType{u"seed-txl"_s, u"TXL"_s, {}, true, {}},
                          WireType{u"seed-new"_s, u"New"_s, {}, true, {}}};
        ConnectorPart dt;
        dt.partNumber = u"DT04-2P"_s;
        ConnectorPart fresh;
        fresh.partNumber = u"NEW-1"_s;
        seed.connectorParts = {dt, fresh};
        // The user's library: their own wire type only (they deleted seed-txl and DT04-2P).
        Library mine;
        mine.wireTypes = {WireType{u"mine"_s, u"Mine"_s, {}, false, {}}};
        auto has = [](const Library &lib, const QString &key) {
            return libraryStore::seedEntryKeys(lib).contains(key);
        };

        // v0.1.1 user (connector parts were added then): only the two new entries arrive.
        QSettings().setValue(u"library/connectorPartsSeeded"_s, true);
        Library got = libraryStore::withNewSeedEntries(mine, seed);
        QVERIFY(has(got, u"wireType:mine"_s));
        QVERIFY(has(got, u"wireType:seed-new"_s));
        QVERIFY(has(got, u"connector:NEW-1"_s));
        QVERIFY(!has(got, u"wireType:seed-txl"_s));
        QVERIFY(!has(got, u"connector:DT04-2P"_s));
        // Saved, and nothing comes back once the user deletes the new entries too.
        {
            // Closed before the next save: Windows will not replace a file that is open.
            QFile saved(libraryStore::userLibraryPath());
            QVERIFY(saved.open(QIODevice::ReadOnly));
            QCOMPARE(io::deserializeLibrary(saved.readAll(), nullptr), std::optional(got));
        }
        QCOMPARE(libraryStore::withNewSeedEntries(mine, seed), mine);

        // v0.1.0 user: the v0.1.1 housing arrives as well, but not the v0.1.0 wire type.
        QSettings().clear();
        got = libraryStore::withNewSeedEntries(mine, seed);
        QVERIFY(has(got, u"connector:DT04-2P"_s));
        QVERIFY(has(got, u"connector:NEW-1"_s));
        QVERIFY(!has(got, u"wireType:seed-txl"_s));

        // The user's own entry with a seed part number is kept as theirs.
        QSettings().clear();
        QSettings().setValue(u"library/connectorPartsSeeded"_s, true);
        Library edited = mine;
        ConnectorPart myNew = fresh;
        myNew.description = u"checked against the drawing"_s;
        edited.connectorParts = {myNew};
        got = libraryStore::withNewSeedEntries(edited, seed);
        QCOMPARE(got.connectorPart(u"NEW-1"_s)->description, u"checked against the drawing"_s);
        QFile::remove(libraryStore::userLibraryPath());
    }

    void defaultUnitsPreference()
    {
        QCOMPARE(preferences::defaultUnits(), Units::Inches); // unset -> inches
        QCOMPARE(Document().model()->harness().info.units, Units::Inches);

        preferences::setDefaultUnits(Units::Centimeters);
        QCOMPARE(preferences::defaultUnits(), Units::Centimeters);
        Document doc;
        QCOMPARE(doc.model()->harness().info.units, Units::Centimeters);

        preferences::setDefaultUnits(Units::Millimeters);
        doc.newHarness();
        QCOMPARE(doc.model()->harness().info.units, Units::Millimeters);
    }

    void englishPluralsLoad()
    {
        QLocale::setDefault(QLocale(QLocale::English, QLocale::UnitedStates));
        installTranslators(*QCoreApplication::instance());
        QCOMPARE(QCoreApplication::translate("tbh::app::LayoutScene", "%n wire(s)", nullptr, 1), u"1 wire"_s);
        QCOMPARE(QCoreApplication::translate("tbh::app::LayoutScene", "%n wire(s)", nullptr, 3), u"3 wires"_s);
        QCOMPARE(QCoreApplication::translate("tbh::app::SegmentPanel", "%n wire(s) pass through this segment:",
                                             nullptr, 1),
                 u"1 wire passes through this segment:"_s);
    }

    void setHarnessInfoUndoRedo()
    {
        Document doc;
        const HarnessInfo before = doc.model()->harness().info;
        HarnessInfo after = before;
        after.name = u"Renamed"_s;
        after.units = Units::Centimeters;
        after.description = u"desc"_s;

        doc.undoStack()->push(new SetHarnessInfoCommand(doc.model(), after));
        QVERIFY(doc.model()->harness().info == after);
        QVERIFY(doc.isModified());

        doc.undoStack()->undo();
        QVERIFY(doc.model()->harness().info == before);
        QVERIFY(!doc.isModified());

        doc.undoStack()->redo();
        QVERIFY(doc.model()->harness().info == after);
    }

    void documentSaveOpenClearsHistory()
    {
        QTemporaryDir dir;
        const QString path = dir.filePath(u"doc.tbh"_s);
        Document doc;
        QSignalSpy modified(&doc, &Document::modifiedChanged);
        HarnessInfo info = doc.model()->harness().info;
        info.name = u"Saved"_s;
        doc.undoStack()->push(new SetHarnessInfoCommand(doc.model(), info));
        QCOMPARE(modified.count(), 1);

        QString error;
        QVERIFY2(doc.saveAs(path, &error), qPrintable(error));
        QVERIFY(!doc.isModified());
        QCOMPARE(doc.filePath(), path);

        Document other;
        QVERIFY2(other.open(path, &error), qPrintable(error));
        QCOMPARE(other.model()->harness().info.name, u"Saved"_s);
        QCOMPARE(other.undoStack()->count(), 0);
        QVERIFY(!other.isModified());

        other.newHarness();
        QVERIFY(other.filePath().isEmpty());
        QVERIFY(other.model()->harness().createdAt.isValid());
    }
};

QTEST_MAIN(TestCommands)
#include "tst_commands.moc"
