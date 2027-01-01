// SPDX-License-Identifier: GPL-3.0-or-later
// Splices from the parts library (#47): the Splices tab, the splice panel and the schematic mark.
#include "../core/SampleHarness.h"

#include "Document.h"
#include "schematic/SchematicItems.h"
#include "schematic/SchematicScene.h"
#include "SelectionModel.h"
#include "ui/LibraryPanel.h"
#include "ui/properties/WirePanel.h"

#include <QCheckBox>
#include <QCompleter>
#include <QLabel>
#include <QLineEdit>
#include <QStandardPaths>
#include <QTabWidget>
#include <QTableWidget>
#include <QTest>
#include <QUndoStack>

using namespace tbh;
using namespace tbh::app;
using namespace tbh::testing;
using namespace Qt::StringLiterals;

namespace {

SplicePart butt(const QString &number, double min, double max)
{
    SplicePart p;
    p.partNumber = number;
    p.description = u"Butt splice"_s;
    p.wireMin = Gauge{min, GaugeSystem::Awg};
    p.wireMax = Gauge{max, GaugeSystem::Awg};
    p.outerDiameterMm = 3.2;
    p.lengthMm = 15;
    p.approximate = true;
    return p;
}

// sample() with S1 joining w2 and w3, both 20 AWG.
Harness splicedSample()
{
    Harness h = sample();
    h.info.units = Units::Millimeters;
    for (Wire &w : h.wires)
        w.gauge = Gauge{20, GaugeSystem::Awg};
    h.schematic.placements[u"sp"_s] = SchematicPlacement{QPointF(0, 0), false, 0, {}, {}};
    return h;
}

QCheckBox *buildUpBox(QWidget &panel)
{
    for (QCheckBox *box : panel.findChildren<QCheckBox *>())
        if (box->text().contains(u"spare wire"_s))
            return box;
    return nullptr;
}

} // namespace

class TestSplicesUi : public QObject
{
    Q_OBJECT

private slots:
    void initTestCase()
    {
        QCoreApplication::setOrganizationName(u"tbh-tests"_s);
        QCoreApplication::setApplicationName(u"tst_splicesui"_s);
        QStandardPaths::setTestModeEnabled(true);
    }

    void libraryPage()
    {
        Library library;
        library.spliceParts = {butt(u"B22"_s, 22, 18)};
        LibraryPanel same(library);
        auto *table = same.findChild<QTableWidget *>(u"spliceParts"_s);
        QVERIFY(table);
        QCOMPARE(table->rowCount(), 1);
        table->item(0, 8)->setText(u"CR-7"_s); // a crimper alone does not verify the sizes
        QVERIFY(same.save());
        QVERIFY(same.library().spliceParts.at(0).approximate);
        QCOMPARE(same.library().spliceParts.at(0).crimper, u"CR-7"_s);

        LibraryPanel edited(library);
        table = edited.findChild<QTableWidget *>(u"spliceParts"_s);
        table->item(0, 5)->setText(u"16 AWG / 1.5 mm²"_s);
        QVERIFY(edited.save());
        const SplicePart p = edited.library().spliceParts.at(0);
        QCOMPARE(p.wireMax, std::optional(Gauge{16, GaugeSystem::Awg}));
        QCOMPARE(p.wireMaxMm2, std::optional(1.5));
        QCOMPARE(p.lengthMm, std::optional(15.0));
        QVERIFY(!p.approximate);

        if (const QString out = qEnvironmentVariable("TBH_SCREENSHOT_DIR"); !out.isEmpty()) {
            LibraryPanel shot(library);
            shot.resize(1100, 640);
            auto *page = shot.findChild<QTableWidget *>(u"spliceParts"_s)->parentWidget();
            for (QTabWidget *tabs : shot.findChildren<QTabWidget *>())
                if (tabs->indexOf(page) >= 0)
                    tabs->setCurrentWidget(page);
            shot.show();
            QTest::qWait(30);
            shot.grab().save(out + u"/library-splices.png"_s);
        }
    }

    void splicePanel()
    {
        Document doc;
        Library library;
        library.spliceParts = {butt(u"B22"_s, 22, 18), butt(u"B16"_s, 16, 14)};
        doc.model()->setUserLibrary(library);
        doc.model()->reset(splicedSample());
        SplicePanel panel(&doc);
        panel.setSplice(u"sp"_s);
        panel.resize(380, 700);
        panel.show();
        const auto current = [&] { return *doc.model()->find<Splice>(u"sp"_s); };
        auto *fit = panel.findChild<QLabel *>(u"splicePartFit"_s);
        QCheckBox *buildUp = buildUpBox(panel);
        QVERIFY(fit && buildUp);
        QVERIFY(!fit->isVisible() && !buildUp->isVisible()); // soldered: no part, nothing to say

        QLineEdit *part = nullptr;
        for (QLineEdit *edit : panel.findChildren<QLineEdit *>())
            if (edit->completer())
                part = edit;
        QVERIFY(part);
        QCOMPARE(part->completer()->model()->rowCount(), 2);
        const auto type = [&](const QString &text) {
            part->setFocus();
            part->selectAll();
            QTest::keyClicks(part, text);
            QTest::keyClick(part, Qt::Key_Return);
        };
        type(u"B22"_s);
        QCOMPARE(current().partNumber, u"B22"_s);
        QVERIFY2(fit->text().contains(u"22 AWG to 18 AWG in each end"_s), qPrintable(fit->text()));
        // Its size comes from the library and is not written into the splice.
        QVERIFY(!current().bodyDiameterMm);
        QVERIFY(std::ranges::any_of(panel.findChildren<QLineEdit *>(),
                                    [](QLineEdit *e) { return e->placeholderText().startsWith(u"3.2"_s); }));

        type(u"B16"_s); // 20 AWG is too small for it
        QVERIFY2(fit->text().contains(u"spare wire"_s), qPrintable(fit->text()));
        QCOMPARE(fit->text().count(u"spare wire"_s), 1); // both ends alike, wires unnamed: said once
        // Shown whole: the lines its width needs.
        QTRY_VERIFY(fit->height() >= fit->heightForWidth(fit->width()));
        if (const QString out = qEnvironmentVariable("TBH_SCREENSHOT_DIR"); !out.isEmpty())
            panel.grab().save(out + u"/splice-panel.png"_s);
        QVERIFY(buildUp->isVisible());
        buildUp->click();
        QVERIFY(current().buildUp);
        QVERIFY(fit->text().startsWith(u"Butt splice: takes"_s));
        doc.undoStack()->undo();
        QVERIFY(!current().buildUp && !buildUp->isChecked());

        type(u"ANY-1"_s); // free text is fine
        QCOMPARE(current().partNumber, u"ANY-1"_s);
        QVERIFY(fit->text().contains(u"not checked"_s));
        while (doc.undoStack()->canUndo())
            doc.undoStack()->undo();
        QVERIFY(doc.model()->harness() == splicedSample());
    }

    // A splice whose wires do not fit has the red mark, and tells why.
    void schematicMark()
    {
        Document doc;
        Library library;
        library.spliceParts = {butt(u"B16"_s, 16, 14)};
        doc.model()->setUserLibrary(library);
        Harness h = splicedSample();
        h.splices[0].partNumber = u"B16"_s;
        doc.model()->reset(h);
        SelectionModel selection(doc.model());
        SchematicScene scene(doc.model(), &selection);
        scene.setPartWarnings(doc.partWarnings());
        QTest::qWait(1);
        SpliceItem *item = scene.spliceItem(u"sp"_s);
        QVERIFY(item);
        QVERIFY(item->partWarning().contains(u"B16"_s));
        QCOMPARE(scene.partWarningAt(item->scenePos()), item->partWarning());
        h.splices[0].buildUp = true;
        doc.model()->update(h.splices[0]);
        QTRY_VERIFY(scene.spliceItem(u"sp"_s)->partWarning().isEmpty());
    }
};

QTEST_MAIN(TestSplicesUi)
#include "tst_splicesui.moc"
