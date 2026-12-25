// SPDX-License-Identifier: GPL-3.0-or-later
// Ident markers (#29) in the wire panel, harness settings, parts library, cut list and prints.
#include "../core/SampleHarness.h"
#include "PrintRecorder.h"

#include "Document.h"
#include "Preferences.h"
#include "bom/BomView.h"
#include "calc/Idents.h"
#include "commands/EditOps.h"
#include "model/Fragment.h"
#include "print/PdfExport.h"
#include "ui/IdentStrip.h"
#include "ui/LibraryDialog.h"
#include "ui/PreferencesDialog.h"
#include "ui/properties/HarnessPanel.h"
#include "ui/properties/WirePanel.h"

#include <QCheckBox>
#include <QLineEdit>
#include <QPdfWriter>
#include <QPushButton>
#include <QSettings>
#include <QSpinBox>
#include <QStandardPaths>
#include <QTabWidget>
#include <QTableWidget>
#include <QTest>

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

Harness numbered()
{
    Harness h = bomSample();
    for (size_t i = 0; i < h.wires.size(); ++i)
        h.wires[i].circuitId = u"C%1"_s.arg(int(i) + 1, 3, 10, QChar(u'0')); // C001 to C005
    return h;
}

QSpinBox *maxIdentsBox(QWidget &panel)
{
    for (QSpinBox *box : panel.findChildren<QSpinBox *>())
        if (box->maximum() == kMaxIdentsPerEnd)
            return box;
    return nullptr;
}

} // namespace

class TestIdentsUi : public QObject
{
    Q_OBJECT

private slots:
    void initTestCase()
    {
        QStandardPaths::setTestModeEnabled(true);
        QCoreApplication::setOrganizationName(u"tbh-tests"_s);
        QCoreApplication::setApplicationName(u"tst_identsui"_s);
        QSettings().clear();
    }
    void cleanupTestCase() { QSettings().clear(); }

    void wirePanel()
    {
        Document doc;
        doc.model()->reset(numbered());
        WirePanel panel(&doc);
        panel.show();
        panel.setWires({u"w1"_s});
        auto *a = panel.findChild<QLineEdit *>(u"identA"_s);
        auto *b = panel.findChild<QLineEdit *>(u"identB"_s);
        auto *fill = panel.findChild<QPushButton *>(u"fillIdents"_s);
        auto *differ = panel.findChild<QCheckBox *>(u"identsDiffer"_s);
        auto *strip = panel.findChild<IdentStrip *>();
        auto wire = [&](const char *id) { return *doc.model()->find<Wire>(QString::fromLatin1(id)); };
        QVERIFY(!b->isVisibleTo(&panel) && !strip->isVisibleTo(&panel));

        // From the circuit number, one undo step.
        fill->click();
        QCOMPARE(wire("w1").identA, u"001"_s);
        QVERIFY(!wire("w1").identB);
        QCOMPARE(a->text(), u"001"_s);
        QVERIFY(strip->isVisibleTo(&panel));
        QCOMPARE(doc.undoStack()->count(), 1);

        // End B on its own, then back to matching.
        differ->click();
        QCOMPARE(wire("w1").identB, std::optional<QString>(u"001"_s));
        type(b, u"42"_s);
        QCOMPARE(wire("w1").identA, u"001"_s);
        QCOMPARE(wire("w1").identB, std::optional<QString>(u"42"_s));
        differ->click();
        QVERIFY(!wire("w1").identB);

        // Letters are not taken, and typing stops at the harness's limit (3).
        type(a, u"1a2b34"_s);
        QCOMPARE(wire("w1").identA, u"123"_s);
        Settings settings = doc.model()->harness().settings;
        settings.maxIdents = 5;
        doc.model()->setSettings(settings);
        type(a, u"123456"_s);
        QCOMPARE(wire("w1").identA, u"12345"_s);
        type(a, QString());
        QCOMPARE(wire("w1").identA, QString());

        // Changing the circuit ID takes its markers along.
        fill->click();
        QLineEdit *circuit = nullptr;
        for (QLineEdit *edit : panel.findChildren<QLineEdit *>())
            if (edit->accessibleName().contains(u"ircuit ID"_s) || edit->text() == u"C001"_s)
                circuit = edit;
        QVERIFY(circuit);
        type(circuit, u"C123"_s);
        QCOMPARE(wire("w1").identA, u"123"_s);

        // Several wires: each its own number, as one step; the field says they differ.
        const int steps = doc.undoStack()->count();
        panel.setWires({u"w2"_s, u"w3"_s});
        QVERIFY(a->text().isEmpty());
        fill->click();
        QCOMPARE(wire("w2").identA, u"002"_s);
        QCOMPARE(wire("w3").identA, u"003"_s);
        QCOMPARE(doc.undoStack()->count(), steps + 1);
        QVERIFY(a->text().isEmpty());
        QCOMPARE(a->placeholderText(), u"(multiple)"_s);
        // Leaving the field untouched changes nothing.
        a->setFocus();
        b->setFocus();
        QCOMPARE(wire("w2").identA, u"002"_s);
        doc.undoStack()->undo();
        QCOMPARE(wire("w2").identA, QString());
    }

    // A circuit number longer than the limit is filled in whole, not cut short.
    void longNumbersAreKept()
    {
        Document doc;
        Harness h = numbered();
        h.wires[0].circuitId = u"C12345"_s;
        doc.model()->reset(h);
        WirePanel panel(&doc);
        panel.setWires({u"w1"_s});
        panel.findChild<QPushButton *>(u"fillIdents"_s)->click();
        QCOMPARE(doc.model()->find<Wire>(u"w1"_s)->identA, u"12345"_s);
        QCOMPARE(panel.findChild<QLineEdit *>(u"identA"_s)->text(), u"12345"_s);
    }

    void settingInTheHarness()
    {
        Document doc;
        HarnessPanel panel(&doc);
        QSpinBox *box = maxIdentsBox(panel);
        QVERIFY(box);
        QCOMPARE(box->value(), 3);
        box->setValue(10);
        QCOMPARE(doc.model()->harness().settings.maxIdents, 10);
        QCOMPARE(doc.undoStack()->count(), 1);
        doc.undoStack()->undo();
        QCOMPARE(box->value(), 3);
        box->setValue(500);
        QCOMPARE(box->value(), 99);

        // Preferences: where new harnesses start.
        preferences::setMaxIdents(6);
        Document fresh;
        QCOMPARE(fresh.model()->harness().settings.maxIdents, 6);
        QSettings().setValue(u"preferences/maxIdents"_s, 1000); // not a value it writes
        QCOMPARE(preferences::maxIdents(), 3);
        PreferencesDialog dialog;
        QVERIFY(maxIdentsBox(dialog));
        QCOMPARE(maxIdentsBox(dialog)->value(), 3);
        QSettings().remove(u"preferences/maxIdents"_s);
    }

    // Pasted and cut wires are new circuits: their markers spell the new number.
    void pasteAndCut()
    {
        Document doc;
        Harness h = numbered();
        h.wires[0].identA = u"001"_s;
        h.wires[1].identA = u"77"_s;
        for (const char *id : {"ecu", "sensor", "sp"})
            h.schematic.placements[QString::fromLatin1(id)] = {}; // on the sheet: pasted as copies
        doc.model()->reset(h);
        const Harness fragment = extractFragment(doc.model()->harness(), {u"ecu"_s, u"sensor"_s}, {u"sp"_s});
        QCOMPARE(fragment.wires.size(), size_t(4)); // w1 to w4
        doc.undoStack()->push(pasteFragment(doc.model(), fragment, QPointF(100, 0), nullptr).release());
        const std::vector<Wire> &wires = doc.model()->harness().wires;
        QCOMPARE(wires.size(), size_t(9));
        QCOMPARE(wires[5].circuitId, u"C006"_s);
        QCOMPARE(wires[5].identA, u"006"_s);
        QCOMPARE(wires[6].circuitId, u"C007"_s);
        QCOMPARE(wires[6].identA, u"77"_s); // was not its circuit number: kept

        // Cut: w1 keeps its number, the new piece is C010. End B's own markers stay on it.
        Wire w = *doc.model()->find<Wire>(u"w1"_s);
        w.identB = u"5"_s;
        doc.undoStack()->push(updateWires(doc.model(), {w}, u"x"_s).release());
        QString piece;
        doc.undoStack()->push(cutWire(doc.model(), u"w1"_s, {}, QPointF(10, 0), {}, &piece).release());
        QCOMPARE(calc::wireIdents(*doc.model()->find<Wire>(u"w1"_s), true), u"001"_s);
        QCOMPARE(doc.model()->find<Wire>(piece)->circuitId, u"C010"_s);
        QCOMPARE(doc.model()->find<Wire>(piece)->identA, u"5"_s);
        doc.undoStack()->undo();
        w.identB.reset();
        doc.undoStack()->push(updateWires(doc.model(), {w}, u"x"_s).release());
        doc.undoStack()->push(cutWire(doc.model(), u"w1"_s, {}, QPointF(10, 0), {}, &piece).release());
        QCOMPARE(doc.model()->find<Wire>(piece)->identA, u"010"_s);
    }

    void libraryTab()
    {
        LibraryDialog dialog(bomLibrary());
        auto *table = dialog.findChild<QTableWidget *>(u"identParts"_s);
        QVERIFY(table);
        auto *set = dialog.findChild<QPushButton *>(u"addIdentSet"_s);
        set->click();
        QCOMPARE(table->rowCount(), 10);
        // The first of the set, filled in; the next set copies its maker, size and range.
        table->item(0, 2)->setText(u"Maker"_s);
        table->item(0, 6)->setText(u"1/8 in"_s);
        table->item(0, 7)->setText(u"1.2"_s);
        table->setCurrentCell(0, 1);
        for (int r = 0; r < 10; ++r)
            table->item(r, 1)->setText(u"ID-%1"_s.arg(r));
        set->click();
        QCOMPARE(table->rowCount(), 20);
        QCOMPARE(table->item(13, 2)->text(), u"Maker"_s);
        QCOMPARE(table->item(13, 5)->text(), u"ORN"_s); // digit 3
        QCOMPARE(table->item(13, 7)->text(), u"1.2"_s);
        if (const QString out = qEnvironmentVariable("TBH_SCREENSHOT_DIR"); !out.isEmpty()) {
            auto *tabs = dialog.findChild<QTabWidget *>();
            tabs->setCurrentIndex(5);
            dialog.show();
            QTest::qWait(20);
            dialog.grab().save(out + u"/idents-library.png"_s);
        }
        dialog.accept();
        QCOMPARE(dialog.result(), int(QDialog::Accepted));
        const std::vector<IdentPart> parts = dialog.library().identParts;
        QCOMPARE(parts.size(), size_t(20));
        QCOMPARE(parts[7].partNumber, u"ID-7"_s);
        QCOMPARE(parts[7].digit, 7);
        QCOMPARE(parts[7].color, u"VIO"_s);
        QCOMPARE(parts[0].wireMinMm, std::optional(1.2));
    }

    // The cut list's Idents column, and the prints: a full row of 99 on each end wraps inside
    // its cell, and the sheet's texts do not run into each other.
    void longRowsOnPaper()
    {
        Document doc;
        Harness h = numbered();
        h.wires[0].identA = u"012"_s;
        h.wires[1].identA = QString(99, u'5');
        h.wires[1].identB = QString(98, u'8');
        doc.model()->reset(h);
        const auto shown = cutListText(doc.model()->harness(), bomLibrary(), {});
        const qsizetype column = shown.front().indexOf(u"Idents"_s);
        QVERIFY(column >= 0);
        QStringList cells;
        for (const QStringList &row : shown)
            cells << row[column];
        QVERIFY(cells.contains(u"0-1-2"_s));

        for (PrintContent content : {PrintContent::BuildPackage, PrintContent::CutList}) {
            RecordingPrinter printer;
            const int count = paintSheets(*doc.model(), printer, content, PdfExportOptions{}, nullptr);
            bool cut = false;
            int fives = 0;
            for (int i = 0; i < count; ++i) {
                const QStringList page = printer.pageText(size_t(i)).split(u'\n');
                if (!page.contains(u"Wire Cut List"_s))
                    continue;
                cut = true;
                fives += int(page.count(u"5"_s));
                std::map<int, std::vector<qreal>> columns;
                for (const PrintedText &t : printer.pages()[size_t(i)])
                    columns[qRound(t.position.x())].push_back(t.position.y());
                for (auto &[x, ys] : columns) {
                    std::sort(ys.begin(), ys.end());
                    for (size_t k = 1; k < ys.size(); ++k)
                        QVERIFY2(ys[k] - ys[k - 1] >= 100, qPrintable(u"x %1: %2 and %3"_s.arg(x).arg(ys[k - 1]).arg(ys[k])));
                }
            }
            QVERIFY(cut);
            QVERIFY2(fives >= 99, qPrintable(QString::number(fives))); // every marker printed
        }
        // No markers: no column.
        for (Wire &w : h.wires) {
            w.identA.clear();
            w.identB.reset();
        }
        QVERIFY(!cutListText(h, bomLibrary(), {}).front().contains(u"Idents"_s));
    }

    void screenshots()
    {
        const QString out = qEnvironmentVariable("TBH_SCREENSHOT_DIR");
        if (out.isEmpty())
            QSKIP("TBH_SCREENSHOT_DIR not set");
        Document doc;
        Harness h = numbered();
        for (Wire &w : h.wires)
            calc::fillIdents(w);
        h.wires[2].identA = u"0123456789"_s;
        h.wires[2].identB = u"42"_s;
        h.wires[3].identA = QString(99, u'6');
        doc.model()->reset(h);
        BomView view(&doc);
        view.resize(1300, 400);
        view.findChild<QTabWidget *>()->setCurrentIndex(1);
        view.show();
        QTest::qWait(30);
        view.grab().save(out + u"/idents-cutlist.png"_s);
        WirePanel panel(&doc);
        panel.setWires({u"w3"_s});
        panel.resize(340, 800);
        panel.show();
        QTest::qWait(30);
        panel.grab().save(out + u"/idents-panel.png"_s);
        panel.hide(); // as a closed window: a focused field commits while the panel is still whole
        QVERIFY(exportBuildPackage(*doc.model(), out + u"/idents.pdf"_s, PdfExportOptions{}, nullptr) > 0);
    }
};

QTEST_MAIN(TestIdentsUi)
#include "tst_identsui.moc"
