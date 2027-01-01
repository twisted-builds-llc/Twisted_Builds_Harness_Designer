// SPDX-License-Identifier: GPL-3.0-or-later
// Coax cables (#34) in the cable panel, parts library and build sheets.
#include "../core/SampleHarness.h"
#include "PrintRecorder.h"

#include "Document.h"
#include "io/HarnessJson.h"
#include "print/PdfExport.h"
#include "ui/LibraryPanel.h"
#include "ui/properties/CablePanel.h"

#include <QCheckBox>
#include <QComboBox>
#include <QLineEdit>
#include <QSettings>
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

void type(QLineEdit *edit, const QString &text)
{
    edit->setFocus();
    edit->selectAll();
    if (text.isEmpty())
        QTest::keyClick(edit, Qt::Key_Delete);
    else
        QTest::keyClicks(edit, text);
    QTest::keyClick(edit, Qt::Key_Return);
}

QLineEdit *named(QWidget &panel, const QString &accessibleName)
{
    for (QLineEdit *edit : panel.findChildren<QLineEdit *>())
        if (edit->accessibleName() == accessibleName)
            return edit;
    return nullptr;
}

QCheckBox *checkBox(QWidget &panel, const QString &text)
{
    for (QCheckBox *box : panel.findChildren<QCheckBox *>())
        if (box->text().remove(u'&') == text)
            return box;
    return nullptr;
}

// sample() with w1 (ECU 1 - SENSOR 1) the center of a shielded wire, shield w4.
Harness shieldedSample()
{
    Harness h = sample();
    Cable c = cable(u"cx"_s, u"CX1"_s, {u"w1"_s});
    c.twisted = false;
    c.shieldWireId = u"w4"_s;
    h.cables = {c};
    return h;
}

CoaxPart rg58()
{
    CoaxPart p;
    p.partNumber = u"RG-58"_s;
    p.impedanceOhm = 50;
    p.outerDiameterMm = 4.95;
    p.approximate = true;
    return p;
}

} // namespace

class TestCoaxUi : public QObject
{
    Q_OBJECT

private slots:
    void initTestCase()
    {
        QStandardPaths::setTestModeEnabled(true);
        QCoreApplication::setOrganizationName(u"tbh-tests"_s);
        QCoreApplication::setApplicationName(u"tst_coaxui"_s);
        QSettings().clear();
    }

    void cablePanel()
    {
        Document doc;
        Library library;
        library.coaxParts = {rg58()};
        doc.model()->setUserLibrary(library);
        doc.model()->reset(shieldedSample());
        CablePanel panel(&doc);
        panel.setCable(u"cx"_s);
        panel.show();
        const auto current = [&] { return *doc.model()->find<Cable>(u"cx"_s); };
        QCheckBox *coax = checkBox(panel, u"Coax"_s);
        QVERIFY(coax && coax->isVisible() && !coax->isChecked());
        QVERIFY(!checkBox(panel, u"Twisted"_s) || !checkBox(panel, u"Twisted"_s)->isVisible());
        coax->click();
        QVERIFY(current().coax);
        QCOMPARE(current().source, CableSource::Bought);
        QCOMPARE(doc.undoStack()->count(), 1);

        // The library's impedance shows as the hint; a typed one wins, and empty takes it back.
        QLineEdit *impedance = named(panel, u"Impedance"_s);
        QCOMPARE(impedance->placeholderText(), u"not set"_s);
        QLineEdit *part = nullptr;
        for (QLineEdit *edit : panel.findChildren<QLineEdit *>())
            if (edit->completer())
                part = edit;
        QVERIFY(part);
        type(part, u"rg-58"_s); // any case
        QCOMPARE(current().partNumber, u"rg-58"_s);
        QCOMPARE(impedance->placeholderText(), u"50"_s);
        type(impedance, u"75"_s);
        QCOMPARE(current().impedanceOhm, std::optional(75.0));
        type(impedance, u"abc"_s);
        QCOMPARE(current().impedanceOhm, std::optional(75.0)); // not a number: as before
        type(impedance, {});
        QVERIFY(!current().impedanceOhm);

        // Not a coax any more: a shielded wire, and saved files still load.
        coax->click();
        QVERIFY(!current().coax);
        while (doc.undoStack()->canUndo())
            doc.undoStack()->undo();
        QVERIFY(doc.model()->harness() == shieldedSample());
        // A coax that lost its shield stays a coax: one bare wire is no cable, and would not load.
        Harness bare = shieldedSample();
        bare.cables[0].coax = true;
        bare.cables[0].source = CableSource::Bought;
        bare.cables[0].shieldWireId.clear();
        doc.model()->reset(bare);
        panel.setCable(u"cx"_s);
        QVERIFY(coax->isChecked() && !coax->isEnabled());
        type(part, u"RG-58"_s);
        QVERIFY(current().coax);
        QString error;
        QVERIFY2(io::deserializeHarness(io::serializeHarness(doc.model()->harness()), &error), qPrintable(error));
        // A cable of two wires is no coax: the box is not offered.
        Harness two = shieldedSample();
        two.cables[0].wireIds = {u"w1"_s, u"w2"_s};
        doc.model()->reset(two);
        panel.setCable(u"cx"_s);
        QVERIFY(!coax->isVisible());
    }

    void libraryPage()
    {
        Library library;
        library.coaxParts = {rg58()};
        LibraryPanel dialog(library);
        auto *table = dialog.findChild<QTableWidget *>(u"coaxParts"_s);
        QVERIFY(table);
        QCOMPARE(table->rowCount(), 1);
        QCOMPARE(table->item(0, 0)->text(), u"RG-58"_s);
        QVERIFY(dialog.save());
        QVERIFY(dialog.library().coaxParts == library.coaxParts); // unchanged: still approximate

        LibraryPanel edited(library);
        table = edited.findChild<QTableWidget *>(u"coaxParts"_s);
        table->item(0, 4)->setText(u"5.0"_s); // from a datasheet
        table->item(0, 5)->setText(u"20 AWG"_s);
        QVERIFY(edited.save());
        const CoaxPart &p = edited.library().coaxParts.at(0);
        QCOMPARE(p.outerDiameterMm, std::optional(5.0));
        QVERIFY(p.centerGauge.has_value());
        QVERIFY(!p.approximate);
        if (const QString out = qEnvironmentVariable("TBH_SCREENSHOT_DIR"); !out.isEmpty()) {
            LibraryPanel shot(library);
            shot.resize(1000, 640);
            auto *page = shot.findChild<QTableWidget *>(u"coaxParts"_s)->parentWidget();
            for (QTabWidget *tabs : shot.findChildren<QTabWidget *>())
                if (tabs->indexOf(page) >= 0)
                    tabs->setCurrentWidget(page);
            shot.show();
            QTest::qWait(30);
            shot.grab().save(out + u"/library-coax.png"_s);
        }
    }

    // #34: a bought pair is one line on the printed cut list, with what to trim. A built one is not.
    void printedBoughtPair()
    {
        Document doc;
        Harness h = sample();
        h.info.units = Units::Millimeters;
        h.wires[0].circuitId = u"CAN-H"_s;
        h.wires[1].circuitId = u"CAN-L"_s;
        h.wires[0].baseColor = u"WHT"_s;
        h.wires[1].baseColor = u"BLU"_s;
        h.cables = {cable(u"cb"_s, u"CAN"_s, {u"w1"_s, u"w2"_s})};
        h.cables[0].source = CableSource::Bought;
        h.cables[0].partNumber = u"CBL-2"_s;
        doc.model()->reset(h);
        // The cut list's texts, the lines of a cell joined by spaces.
        const auto printed = [&] {
            RecordingPrinter printer;
            paintSheets(*doc.model(), printer, PrintContent::CutList, {}, nullptr);
            QStringList texts;
            for (size_t page = 0; page < printer.pages().size(); ++page)
                texts << printer.pageText(page, u" "_s);
            return texts.join(u' ').simplified();
        };
        const QString text = printed();
        QVERIFY2(text.contains(u"CAN-H, CAN-L"_s), qPrintable(text));
        QVERIFY2(text.contains(u"trim CAN-L to 460 mm"_s), qPrintable(text));
        QVERIFY2(text.indexOf(u"810 mm"_s, text.indexOf(u"twisted, bought"_s)) > 0, qPrintable(text)); // and as a cable
        if (const QString out = qEnvironmentVariable("TBH_SCREENSHOT_DIR"); !out.isEmpty()) {
            QPrinter pdf;
            pdf.setOutputFormat(QPrinter::PdfFormat);
            pdf.setOutputFileName(out + u"/cutlist-bought-pair.pdf"_s);
            pdf.setPageOrientation(QPageLayout::Landscape);
            paintSheets(*doc.model(), pdf, PrintContent::CutList, {}, nullptr);
        }
        h.cables[0].source = CableSource::Built;
        doc.model()->reset(h);
        QVERIFY(!printed().contains(u"trim CAN-L"_s));
    }

    // The Cables table says what the coax is and its cut length.
    void printedCables()
    {
        Document doc;
        Library library;
        library.coaxParts = {rg58()};
        doc.model()->setUserLibrary(library);
        Harness h = shieldedSample();
        h.cables[0].coax = true;
        h.cables[0].source = CableSource::Bought;
        h.cables[0].partNumber = u"RG-58"_s;
        h.info.units = Units::Millimeters;
        doc.model()->reset(h);
        RecordingPrinter printer;
        PdfExportOptions options;
        paintSheets(*doc.model(), printer, PrintContent::BuildPackage, options, nullptr);
        QStringList texts;
        for (size_t page = 0; page < printer.pages().size(); ++page)
            texts << printer.pageText(page, u" "_s);
        const QString all = texts.join(u'|').simplified(); // the ohm sign is drawn on its own
        QVERIFY2(all.contains(u"coax, 50 \u03a9, bought"_s), qPrintable(all));
        // w1: 300 + 450 + 2 x 10 = 770, x 1.05 = 808.5, up to the next 5 = 810 mm; the run is 750.
        const qsizetype row = all.indexOf(u"coax, 50"_s);
        QVERIFY2(all.mid(row, 80).contains(u"810"_s), qPrintable(all.mid(row, 120)));
    }
};

QTEST_MAIN(TestCoaxUi)
#include "tst_coaxui.moc"
