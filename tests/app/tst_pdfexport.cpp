// SPDX-License-Identifier: GPL-3.0-or-later
#include "../core/SampleHarness.h"
#include "PrintRecorder.h"
#include "model/HarnessModel.h"
#include "io/TbhFile.h"
#include "print/PdfExport.h"
#include "print/Balloons.h"
#include "layout/LayoutScene.h"
#include "bom/Bom.h"
#include "bom/BomCsv.h"
#include "Preferences.h"
#include "Autosave.h"
#include "Document.h"
#include "commands/EntityCommands.h"
#include "layout/LayoutView.h"
#include "ui/ExportOptionsDialog.h"
#include "ui/LibraryDialog.h"
#include "ui/PartImage.h"
#include "ui/CanvasView.h"
#include "ui/Format.h"
#include "ui/MainWindow.h"
#include "ui/theme/Theme.h"
#include "SelectionModel.h"
#include "schematic/SchematicItems.h"
#include "schematic/SchematicScene.h"
#include "ui/PreferencesDialog.h"

#include <QDate>
#include <QDir>
#include <QUndoStack>
#include <QFile>
#include <QFontMetricsF>
#include <QPrinter>
#include <QRegularExpression>
#include <QTemporaryDir>
#include <QCheckBox>
#include <QComboBox>
#include <QGroupBox>
#include <QSettings>
#include <QStandardPaths>
#include <QLineEdit>
#include <QPainter>
#include <QPlainTextEdit>
#include <QDialogButtonBox>
#include <QPushButton>
#include <QMap>
#include <QLabel>
#include <QAction>
#include <QTabWidget>
#include <QTest>

#include <algorithm>
#include <ranges>

using namespace tbh;
using namespace tbh::app;
using namespace tbh::testing;

namespace {

QByteArray readFile(const QString &path)
{
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
}

// Page objects in the file ("/Type /Page", not "/Type /Pages").
int pageObjects(const QByteArray &pdf)
{
    static const QRegularExpression page(QStringLiteral("/Type\\s*/Page(?![s\\w])"));
    return int(QString::fromLatin1(pdf).count(page));
}

constexpr qreal pt(qreal points) { return points * 1200 / 72.0; }

} // namespace

class TestPdfExport : public QObject
{
    Q_OBJECT

private slots:
    void initTestCase()
    {
        // With no font found Qt draws every letter as a box as wide as the font size: "i" is
        // then as wide as "W" (seen on the Windows runner: offscreen reads only QT_QPA_FONTDIR).
        const QFontMetricsF metrics{QFont()};
        QVERIFY2(metrics.horizontalAdvance(u"i"_s) < metrics.horizontalAdvance(u"W"_s),
                 "No real font found (every letter is a box): on Windows the offscreen platform "
                 "needs QT_QPA_FONTDIR, set in tests/CMakeLists.txt");
        // Export choices are remembered in QSettings: keep tests away from the real ones.
        QStandardPaths::setTestModeEnabled(true);
        QCoreApplication::setOrganizationName(u"tbh-tests"_s);
        QCoreApplication::setApplicationName(u"tst_pdfexport"_s);
        QSettings().clear();
    }
    void cleanupTestCase() { QSettings().clear(); }

    void writesEverySheet()
    {
        QTemporaryDir dir;
        HarnessModel model;
        Harness h = bomSample();
        h.info.partNumber = u"TH-100"_s;
        model.reset(h);
        const QString path = dir.filePath(u"package.pdf"_s);
        QString error;
        // Layout, schematic, cut list (5 wires: one sheet), pinouts (4 small tables: one sheet).
        const int sheets = exportBuildPackage(model, path, PdfExportOptions{}, &error);
        QCOMPARE(sheets, 4);
        QVERIFY(error.isEmpty());
        const QByteArray pdf = readFile(path);
        QVERIFY(pdf.startsWith("%PDF"));
        QCOMPARE(pageObjects(pdf), 4);
    }

    // Cables add a table under the cut list (same sheet for a small harness).
    void cablesPrintUnderTheCutList()
    {
        QTemporaryDir dir;
        HarnessModel model;
        Harness h = bomSample();
        Cable pair = cable(u"tp"_s, u"CAN"_s, {u"w1"_s, u"w4"_s});
        pair.shieldWireId = u"w2"_s;
        pair.layLengthMm = 25.4;
        h.cables = {pair};
        model.reset(h);
        const QString path = dir.filePath(u"cables.pdf"_s);
        QCOMPARE(exportBuildPackage(model, path, PdfExportOptions{}, nullptr), 4);
        if (const QString out = qEnvironmentVariable("TBH_SCREENSHOT_DIR"); !out.isEmpty()) {
            QFile::remove(out + u"/cables.pdf"_s);
            QFile::copy(path, out + u"/cables.pdf"_s);
        }
    }

    void factoryHarnessPrintsLayoutTwice()
    {
        QTemporaryDir dir;
        HarnessModel model;
        Harness h = bomSample();
        h.wires[2].factory = true; // w3 is the only wire in seg4 (splice - flying lead)
        model.reset(h);
        const QString path = dir.filePath(u"factory.pdf"_s);
        // Layout with the factory harness, layout of the add-on only, schematic, cut list,
        // pinouts: 5.
        QCOMPARE(exportBuildPackage(model, path, PdfExportOptions{}, nullptr), 5);
        QCOMPARE(pageObjects(readFile(path)), 5);
        if (const QString out = qEnvironmentVariable("TBH_SCREENSHOT_DIR"); !out.isEmpty()) {
            QFile::remove(out + u"/factory.pdf"_s); // copy() does not overwrite
            QFile::copy(path, out + u"/factory.pdf"_s);
        }
    }

    void severalSchematicSheets()
    {
        QTemporaryDir dir;
        HarnessModel model;
        Harness h = bomSample();
        h.schematic.sheets = {SchematicSheet{u"engine"_s, u"Engine"_s, {}}, SchematicSheet{u"dash"_s, {}, {}},
                              SchematicSheet{u"empty"_s, {}, {}}};
        h.schematic.placements[u"lamp"_s] = SchematicPlacement{QPointF(0, 0), false, 0, u"dash"_s, {}};
        model.reset(h);
        const QString path = dir.filePath(u"sheets.pdf"_s);
        // Layout, all sheets side by side, one page per sheet (3, the empty one too),
        // cut list, pinouts: 1 + 1 + 3 + 1 + 1 = 7.
        QCOMPARE(exportBuildPackage(model, path, PdfExportOptions{}, nullptr), 7);
        QCOMPARE(pageObjects(readFile(path)), 7);
        if (const QString out = qEnvironmentVariable("TBH_SCREENSHOT_DIR"); !out.isEmpty()) {
            QFile::remove(out + u"/sheets.pdf"_s); // copy() does not overwrite
            QFile::copy(path, out + u"/sheets.pdf"_s);
        }
    }

    // #26, hand-worked: rows in order at the one scale that fills the page.
    void tilesInRows()
    {
        // Four 100 x 100 tiles in 220 x 230, 20 apart, 10 for each name. One row: 4s*100 + 60
        // <= 220 -> s = 0.4. Two rows of two: 200s + 20 <= 220 -> s <= 1 across;
        // 2 (100s + 10) + 20 <= 230 -> s <= 0.95 down. So two rows at 0.95.
        const std::vector<QSizeF> four(4, QSizeF(100, 100));
        const auto tiles = tileInRows(four, QSizeF(220, 230), 20, 10);
        QCOMPARE(tiles.size(), size_t(4));
        const auto near = [](const QRectF &r, const QRectF &want) {
            return std::abs(r.left() - want.left()) < 0.01 && std::abs(r.top() - want.top()) < 0.01
                   && std::abs(r.width() - want.width()) < 0.01 && std::abs(r.height() - want.height()) < 0.01;
        };
        // Rows are 95 + 20 + 95 = 210 wide: centred, they start at 5. Row 2 is at 10 + 95 + 20 + 10.
        QVERIFY(near(tiles[0], QRectF(5, 10, 95, 95)));
        QVERIFY(near(tiles[1], QRectF(120, 10, 95, 95)));
        QVERIFY(near(tiles[2], QRectF(5, 135, 95, 95)));
        QVERIFY(near(tiles[3], QRectF(120, 135, 95, 95)));
        // One tile: as large as fits (100 wide in 220, 100 + name in 230 high -> 2.2).
        QVERIFY(near(tileInRows({QSizeF(100, 100)}, QSizeF(220, 240), 20, 10)[0], QRectF(0, 10, 220, 220)));
        QVERIFY(tileInRows({}, QSizeF(220, 230), 20, 10).empty());
        // Ten sheets, the reporter's case: more than one row, none overlapping or off the page.
        std::vector<QSizeF> ten{{450, 390}, {350, 70}, {330, 190}, {330, 90}};
        ten.resize(10, QSizeF(210, 60));
        const auto many = tileInRows(ten, QSizeF(1000, 600), 10, 14);
        QVERIFY(many.back().top() > many.front().top());
        for (size_t i = 0; i < many.size(); ++i) {
            QVERIFY(QRectF(-0.01, 13.99, 1000.02, 586.03).contains(many[i]));
            for (size_t j = 0; j < i; ++j)
                QVERIFY(!many[i].intersects(many[j]));
        }
        // Side by side in one row they were 1000 / (3 tiles.. = 2720 + 9 gaps) = 0.33 at most.
        QVERIFY(many[0].width() / 450 > 0.5);
    }

    // BOM balloons step 2: the Item column (numbers as bom::itemNumbers(), worked out by hand
    // in tst_bom: ECU-PN 1, ... SPL-1 9, wires 10-11, sleeving 12-14, TAPE 15), the check box
    // on the BOM's row, remembered and carried by presets. Off: the BOM is as before.
    void bomItemColumn()
    {
        QSettings().clear();
        HarnessModel model;
        model.reset(bomSample());
        auto bomPage = [&](bool balloons) {
            PdfExportOptions options;
            options.bom = true;
            options.balloons = balloons;
            RecordingPrinter printer;
            const int count = paintSheets(model, printer, PrintContent::BuildPackage, options, nullptr);
            return printer.pageText(size_t(count - 1)).split(u'\n');
        };
        const QStringList plain = bomPage(false);
        QVERIFY(plain.contains(u"Bill of Materials"_s));
        QVERIFY(!plain.contains(u"Item"_s));
        const QStringList items = bomPage(true);
        QCOMPARE(items.count(u"Item"_s), 4); // the header of Parts, Wires, Sleeving, Other items
        // Each row starts with its number: drawn left to right, the number comes first.
        auto rowStartingWith = [&](const QString &number, const QString &next) {
            for (qsizetype i = 0; i + 1 < items.size(); ++i)
                if (items[i] == number && items[i + 1] == next)
                    return true;
            return false;
        };
        QVERIFY(rowStartingWith(u"1"_s, u"Connector"_s));        // ECU-PN
        QVERIFY(rowStartingWith(u"9"_s, u"Splice"_s));           // SPL-1
        QVERIFY(rowStartingWith(u"10"_s, u"RED"_s));             // first wire line
        QVERIFY(rowStartingWith(u"12"_s, u"pet-6"_s));           // first sleeving line (no library here: its id)
        QVERIFY(rowStartingWith(u"15"_s, u"TAPE"_s));            // the extra item
        QCOMPARE(items.indexOf(u"ECU-PN"_s) - items.indexOf(u"1"_s), 2); // 1, Connector, ECU-PN
        // Everything else on the page is unchanged: the same text less the Item cells.
        QStringList stripped = items;
        stripped.removeAll(u"Item"_s);
        for (int n = 1; n <= 15; ++n)
            stripped.removeOne(QString::number(n)); // first match: the Item cell comes first in its row
        QCOMPARE(stripped, plain);

        // The dialog: on the BOM's row, only with the BOM.
        QSettings().setValue(u"export/bom"_s, false);
        ExportOptionsDialog dialog(u"Export"_s, QPageSize::Letter, true);
        QCheckBox *bom = nullptr, *balloons = nullptr;
        for (QCheckBox *box : dialog.findChildren<QCheckBox *>()) {
            if (box->text().startsWith(u"&Bill"_s))
                bom = box;
            if (box->text().startsWith(u"with item ball"_s))
                balloons = box;
        }
        QVERIFY(bom && balloons);
        QVERIFY(!balloons->isChecked()); // off by default
        QVERIFY(!balloons->isEnabled());
        bom->setChecked(true);
        QVERIFY(balloons->isEnabled());
        balloons->setChecked(true);
        PdfExportOptions chosen;
        dialog.applyTo(chosen);
        QVERIFY(chosen.balloons);
        dialog.accept();
        PdfExportOptions again;
        ExportOptionsDialog::applySaved(again);
        QVERIFY(again.balloons);
        // Presets carry it; the built-in ones leave it off.
        QCOMPARE(ExportOptionsDialog::choicesOf(chosen).value(u"balloons"_s).toBool(), true);
        for (const auto &preset : ExportOptionsDialog::presets())
            if (preset.builtIn)
                QCOMPARE(preset.choices.value(u"balloons"_s).toBool(), false);
        PdfExportOptions fromPreset;
        ExportOptionsDialog::applyChoices({{u"balloons"_s, true}}, fromPreset);
        QVERIFY(fromPreset.balloons);
        QSettings().clear();
    }

    // #12: a crowded layout, the S10 example (about 70 balloons), with the wires as stripes and
    // as single lines: every balloon on the page, clear of the connector boxes, labels, captions
    // and the other balloons.
    void bomBalloonsOnACrowdedLayout()
    {
        QString error;
        const auto s10 = io::readTbhFile(QStringLiteral(TBH_EXAMPLES_DIR "/S10_harness_design.tbh"), &error);
        QVERIFY2(s10, qPrintable(error));
        HarnessModel model;
        model.reset(*s10);
        SelectionModel selection(&model);
        LayoutScene scene(&model, &selection);
        for (bool singleLine : {false, true}) {
            scene.setSingleLineWires(singleLine);
            scene.refreshCaptions();
            const QRectF items = scene.itemsBoundingRect();
            // The drawing area of a Letter sheet, about 10 x 6 in.
            const QRectF area(0, 0, 12000, 7200);
            const QTransform toPage = balloons::renderTransform(items, area);
            const bom::Bom built = bom::buildBom(model.harness(), model.library());
            const balloons::Layout found = balloons::layoutTargets(scene, built, toPage);
            QVERIFY(found.targets.size() > 40);
            // Splices of one part at one point share a balloon.
            for (size_t i = 0; i < found.targets.size(); ++i)
                for (size_t j = i + 1; j < found.targets.size(); ++j)
                    QVERIFY(found.targets[i].number != found.targets[j].number || found.targets[i].box != found.targets[j].box);
            const std::vector<balloons::Balloon> placed =
                balloons::placeBalloons(found.targets, found.obstacles, area, balloons::kRadius, found.lines);
            QCOMPARE(placed.size(), found.targets.size());
            const qreal r = balloons::kRadius;
            for (size_t i = 0; i < placed.size(); ++i) {
                const QPointF c = placed[i].center;
                QVERIFY(area.contains(QRectF(c.x() - r, c.y() - r, 2 * r, 2 * r)));
                for (const QRectF &o : found.obstacles) {
                    const QPointF nearest(std::clamp(c.x(), o.left(), o.right()), std::clamp(c.y(), o.top(), o.bottom()));
                    QVERIFY(QLineF(c, nearest).length() >= r);
                }
                for (size_t j = i + 1; j < placed.size(); ++j)
                    QVERIFY(QLineF(c, placed[j].center).length() >= 2 * r);
            }
        }
    }

    // #22: the printed page as it lies over the layout drawing.
    void pageEdges()
    {
        HarnessModel model;
        PdfExportOptions options;
        QVERIFY(!layoutPageInScene(model, options)); // nothing placed
        Harness h = bomSample();
        model.reset(h);
        const auto page = layoutPageInScene(model, options);
        QVERIFY(page);
        // Letter in landscape: 11 x 8.5 in, the frame 10 mm in from each edge.
        const qreal perInch = page->paper.width() / 11;
        auto near = [&](qreal value, qreal inches) { return std::abs(value - inches * perInch) < 0.01 * perInch; };
        QVERIFY(near(page->paper.height(), 8.5));
        QVERIFY(near(page->frame.left() - page->paper.left(), 10 / 25.4));
        QVERIFY(near(page->frame.top() - page->paper.top(), 10 / 25.4));
        QVERIFY(near(page->frame.width(), 11 - 20 / 25.4));
        // The drawing starts 10 pt in, below the 26 pt heading; the title block sits in the corner.
        QVERIFY(near(page->drawing.left() - page->frame.left(), 10 / 72.0));
        QVERIFY(near(page->drawing.top() - page->frame.top(), 36 / 72.0));
        QVERIFY(near(page->titleBlock.right() - page->frame.left(), 11 - 20 / 25.4));
        QVERIFY(std::abs(page->titleBlock.bottom() - page->frame.bottom()) < 1e-6);
        QVERIFY(page->drawing.bottom() <= page->titleBlock.top());
        QVERIFY(page->notesBox.isNull());
        // Every node is on the drawing's part of the page, which starts at the same place
        // whatever the page size.
        for (const LayoutNode &n : h.layoutNodes)
            QVERIFY(page->drawing.contains(n.position));
        options.pageSize = QPageSize(QPageSize::Tabloid);
        const auto tabloid = layoutPageInScene(model, options);
        QVERIFY(std::abs(tabloid->paper.width() / tabloid->paper.height() - 17.0 / 11) < 0.01);
        QCOMPARE(tabloid->drawing.topLeft(), page->drawing.topLeft());
        // A long description takes room at the bottom for the Notes box.
        h.info.description = u"Route along the frame rail and tie every 6 inches. "_s.repeated(60);
        model.reset(h);
        const auto noted = layoutPageInScene(model, options);
        QVERIFY(!noted->notesBox.isNull());
        QVERIFY(noted->drawing.bottom() <= noted->notesBox.top());
        QVERIFY(noted->drawing.height() / noted->paper.height() < tabloid->drawing.height() / tabloid->paper.height());
    }

    void pageEdgesInTheView()
    {
        QSettings().remove(u"view/pageEdges"_s);
        QDir(Autosave::recoveryDirectory()).removeRecursively();
        Theme theme;
        MainWindow window(&theme);
        auto *action = window.findChild<QAction *>(u"pageEdgesAction"_s);
        auto *view = window.findChild<LayoutView *>();
        auto *doc = window.findChild<Document *>();
        QVERIFY(action && view && doc);
        QVERIFY(!action->isChecked() && !view->page());
        doc->model()->reset(bomSample());
        action->trigger();
        QVERIFY(view->page());
        const QRectF before = view->page()->paper;
        // Moving a node far out makes the page grow, once the edits pause.
        LayoutNode node = doc->model()->harness().layoutNodes.front();
        node.position -= QPointF(2000, 0);
        doc->undoStack()->push(new UpdateEntityCommand<LayoutNode>(doc->model(), node, u"Move"_s));
        QTRY_VERIFY(view->page()->paper.width() > before.width());
        doc->undoStack()->undo();
        QTRY_COMPARE(view->page()->paper, before);
        action->trigger();
        QVERIFY(!view->page());
        QSettings().remove(u"view/pageEdges"_s);
    }

    // #27: a table of the tools for the terminals used; #28: the pictures of the connectors.
    void toolingAndConnectorViews()
    {
        HarnessModel model;
        Harness h = bomSample();
        Library library;
        ConnectorPart housing;
        housing.partNumber = h.connectors[0].partNumber;
        QVERIFY(!housing.partNumber.isEmpty());
        for (int i = 0; i < int(h.connectors[0].pins.size()); ++i)
            housing.cavityLabels << h.connectors[0].pins[size_t(i)].label;
        h.connectors[0].pins[0].terminalPartNumber = u"0462-201-16141"_s;
        h.connectors[0].pins[1].terminalPartNumber = u"NO-TOOLS"_s;
        PinPart terminal;
        terminal.partNumber = u"0462-201-16141"_s;
        terminal.description = u"Deutsch size 16"_s;
        PinPart other;
        other.partNumber = u"NO-TOOLS"_s;
        library.connectorParts = {housing};
        library.pinParts = {terminal, other};
        auto print = [&](const PdfExportOptions &options, RecordingPrinter &printer) {
            model.setUserLibrary(library);
            model.reset(h);
            return paintSheets(model, printer, PrintContent::BuildPackage, options, nullptr);
        };
        // Nothing to show: no sheets.
        RecordingPrinter none;
        QCOMPARE(print({}, none), 4);
        library.pinParts[0].tools = {u"AF8"_s, u"TH474 (BK)"_s, u"0411-204-1605 (BL)"_s, {}};
        QImage face(300, 100, QImage::Format_RGB32);
        face.fill(Qt::white);
        QString error;
        library.connectorParts[0].viewImage = partImage::prepared(face, &error);
        QVERIFY2(!library.connectorParts[0].viewImage.isEmpty(), qPrintable(error));
        RecordingPrinter both;
        QCOMPARE(print({}, both), 6);
        const QString views = both.pageText(4), tools = both.pageText(5);
        QVERIFY(views.contains(u"Connector Views"_s));
        QVERIFY(views.contains(h.connectors[0].label));
        QVERIFY(views.contains(housing.partNumber));
        for (const QString &text : {u"Suggested Tooling"_s, u"0462-201-16141"_s, u"Deutsch size 16"_s, u"AF8"_s, u"TH474 (BK)"_s,
                                    u"0411-204-1605 (BL)"_s, u"Insertion"_s})
            QVERIFY2(tools.contains(text), qPrintable(text));
        QVERIFY(!tools.contains(u"NO-TOOLS"_s));
        // Off, and with the part numbers hidden (a picture can give the part away).
        PdfExportOptions off;
        off.connectorViews = off.tooling = false;
        RecordingPrinter without;
        QCOMPARE(print(off, without), 4);
        PdfExportOptions hidden;
        hidden.hidePartNumbers = true;
        RecordingPrinter shared;
        QCOMPARE(print(hidden, shared), 4);
        // One picture for connectors of one part; a picture that cannot be read is passed over.
        h.connectors[1].partNumber = housing.partNumber;
        RecordingPrinter twice;
        QCOMPARE(print({}, twice), 6);
        QVERIFY(twice.pageText(4).contains(h.connectors[0].label + u", "_s + h.connectors[1].label));
        library.connectorParts[0].viewImage = "not a picture";
        RecordingPrinter broken;
        QCOMPARE(print({}, broken), 5);
        for (const auto &preset : ExportOptionsDialog::presets()) {
            QCOMPARE(preset.choices.value(u"tooling"_s).toBool(), preset.name == u"Full build package"_s);
            QCOMPARE(preset.choices.value(u"connectorViews"_s).toBool(), preset.name == u"Full build package"_s);
        }
    }

    void partImages()
    {
        QString error;
        // Large bitmaps are scaled to 1200 on the longer side; small ones are kept as they are.
        const QByteArray large = partImage::prepared(QImage(2400, 600, QImage::Format_RGB32), &error);
        QCOMPARE(partImage::size(large), QSizeF(1200, 300));
        QCOMPARE(partImage::prepared(large, &error), large);
        const QByteArray svg = "<svg xmlns='http://www.w3.org/2000/svg' viewBox='0 0 40 20'>"
                               "<rect width='40' height='20' fill='#ff0000'/></svg>";
        QCOMPARE(partImage::prepared(svg, &error), svg);
        QCOMPARE(partImage::size(svg), QSizeF(40, 20));
        // 100 x 100: a 2:1 picture fills the middle half.
        QImage target(100, 100, QImage::Format_RGB32);
        target.fill(Qt::white);
        QPainter p(&target);
        QVERIFY(partImage::paint(p, QRectF(0, 0, 100, 100), svg));
        QVERIFY(!partImage::paint(p, QRectF(0, 0, 100, 100), "junk"));
        p.end();
        QCOMPARE(target.pixelColor(50, 50), QColor(255, 0, 0));
        QCOMPARE(target.pixelColor(50, 10), QColor(255, 255, 255));
        QVERIFY(partImage::prepared(QByteArray("junk"), &error).isEmpty());
        QVERIFY(!error.isEmpty());
        QVERIFY(partImage::prepared(QByteArray("<svg broken"), &error).isEmpty());
    }

    // #21: the history is the last sheet, only when there is one and its box is ticked.
    void revisionHistoryPrintsLast()
    {
        HarnessModel model;
        Harness h = bomSample();
        model.reset(h);
        RecordingPrinter none;
        QCOMPARE(paintSheets(model, none, PrintContent::BuildPackage, PdfExportOptions{}, nullptr), 4);
        h.info.revisions = {{u"A"_s, u"init"_s, u"MEH"_s, u"2025-03-31"_s},
                            {u"B"_s, u"Changed a part number to an available part "_s.repeated(6).trimmed(), u"JB"_s, {}}};
        model.reset(h);
        PdfExportOptions options;
        options.bom = true;
        RecordingPrinter printer;
        const int sheets = paintSheets(model, printer, PrintContent::BuildPackage, options, nullptr);
        QCOMPARE(sheets, 6);
        const QString last = printer.pageText(5);
        for (const QString &text : {u"Revision History"_s, u"Approved"_s, u"init"_s, u"2025-03-31"_s, u"JB"_s, u"6 of 6"_s})
            QVERIFY2(last.contains(text), qPrintable(text));
        // A long description wraps; no word of it is lost.
        QCOMPARE(printer.pageText(5, u" "_s).count(u"obsolete"_s), 0);
        QCOMPARE(printer.pageText(5, u" "_s).count(u"available"_s), 6);
        QVERIFY(!last.contains(u"…"_s));
        options.revisions = false;
        RecordingPrinter off;
        QCOMPARE(paintSheets(model, off, PrintContent::BuildPackage, options, nullptr), 5);
        // Not for customers or suppliers, and not in a preset saved before there was a box.
        for (const auto &preset : ExportOptionsDialog::presets())
            QCOMPARE(preset.choices.value(u"revisions"_s).toBool(), preset.name == u"Full build package"_s);
        PdfExportOptions old;
        ExportOptionsDialog::applyChoices({{u"layout"_s, true}}, old);
        QVERIFY(!old.revisions);
    }

    // #26: the All Sheets page can be left out; a preset from before the box still has it.
    void overviewPageIsOptional()
    {
        HarnessModel model;
        Harness h = bomSample();
        h.schematic.sheets = {SchematicSheet{u"engine"_s, u"Engine"_s, {}}, SchematicSheet{u"dash"_s, u"Dash"_s, {}}};
        h.schematic.placements[u"lamp"_s] = SchematicPlacement{QPointF(0, 0), false, 0, u"dash"_s, {}};
        model.reset(h);
        PdfExportOptions options;
        options.layout = options.cutList = options.pinouts = false;
        RecordingPrinter with, without;
        QCOMPARE(paintSheets(model, with, PrintContent::BuildPackage, options, nullptr), 3);
        QVERIFY(with.pageText(0).contains(u"All Sheets"_s));
        QVERIFY(with.pageText(0).contains(u"Engine"_s) && with.pageText(0).contains(u"Dash"_s));
        options.schematicOverview = false;
        QCOMPARE(paintSheets(model, without, PrintContent::BuildPackage, options, nullptr), 2);
        QVERIFY(!without.pageText(0).contains(u"All Sheets"_s));

        QSettings().clear();
        ExportOptionsDialog dialog(u"Export"_s, QPageSize::Letter, true);
        QCheckBox *box = nullptr;
        for (QCheckBox *b : dialog.findChildren<QCheckBox *>())
            if (b->accessibleName() == u"All Sheets overview page"_s)
                box = b;
        QVERIFY(box && box->isChecked());
        box->setChecked(false);
        dialog.accept();
        PdfExportOptions saved;
        ExportOptionsDialog::applySaved(saved);
        QVERIFY(!saved.schematicOverview);
        ExportOptionsDialog::applyChoices({{u"schematic"_s, true}}, saved);
        QVERIFY(saved.schematicOverview);
        QSettings().clear();
    }

    void longCutListContinues()
    {
        // 60 wires between flying leads: no connectors or splices, so no pinout sheet.
        // Letter landscape is 8.5 in = 612 pt tall; minus 10 mm margins (2 x 28.35 pt) = 555.3.
        // Table room: 555.3 - frame inset 2 x 10 - heading 26 - title block (26 + 3 x 20 = 86)
        // - gap 8 = 415.3 pt. Header row 14 pt leaves 401.3 pt = 28 rows of 14 pt per sheet
        // -> 28 + 28 + 4 = 3 sheets.
        // Total: layout + schematic + 3 = 5.
        Harness h;
        for (int i = 0; i < 60; ++i) {
            const QString a = u"a%1"_s.arg(i);
            const QString b = u"b%1"_s.arg(i);
            h.freeEnds.push_back(FreeEnd{a, FreeEndKind::FlyingLead, {}, {}, {}});
            h.freeEnds.push_back(FreeEnd{b, FreeEndKind::FlyingLead, {}, {}, {}});
            h.wires.push_back(wire(u"w%1"_s.arg(i), FreeEndRef{a}, FreeEndRef{b}));
        }
        HarnessModel model;
        model.reset(h);
        QTemporaryDir dir;
        const QString path = dir.filePath(u"long.pdf"_s);
        QCOMPARE(exportBuildPackage(model, path, PdfExportOptions{}, nullptr), 5);
        QCOMPARE(pageObjects(readFile(path)), 5);
    }

    void cutListAlone()
    {
        // The same cut list sheets as the package, without layout, schematic or pinouts.
        QTemporaryDir dir;
        HarnessModel model;
        model.reset(bomSample());
        const QString path = dir.filePath(u"cut.pdf"_s);
        QString error;
        QCOMPARE(exportCutList(model, path, PdfExportOptions{}, &error), 1); // 5 wires: one sheet
        QVERIFY(error.isEmpty());
        QCOMPARE(pageObjects(readFile(path)), 1);

        // 60 wires: 3 cut list sheets (see longCutListContinues), nothing else.
        Harness h;
        for (int i = 0; i < 60; ++i) {
            const QString a = u"a%1"_s.arg(i);
            const QString b = u"b%1"_s.arg(i);
            h.freeEnds.push_back(FreeEnd{a, FreeEndKind::FlyingLead, {}, {}, {}});
            h.freeEnds.push_back(FreeEnd{b, FreeEndKind::FlyingLead, {}, {}, {}});
            h.wires.push_back(wire(u"w%1"_s.arg(i), FreeEndRef{a}, FreeEndRef{b}));
        }
        model.reset(h);
        QCOMPARE(exportCutList(model, path, PdfExportOptions{}, nullptr), 3);
        QCOMPARE(pageObjects(readFile(path)), 3);
        // An empty harness still prints one (empty) cut list sheet.
        model.reset(Harness{});
        QCOMPARE(exportCutList(model, path, PdfExportOptions{}, nullptr), 1);
        QVERIFY(!exportCutList(model, dir.filePath(u"no/such/dir/x.pdf"_s), PdfExportOptions{}, &error));
        QVERIFY(error.contains(u"x.pdf"_s));
    }

    // Printers: a QPrinter (here writing a PDF so no printer is needed) at another resolution
    // than the 1200 dpi the sheets are laid out in gets the same sheets.
    void printerAtAnotherResolution()
    {
        QTemporaryDir dir;
        HarnessModel model;
        model.reset(bomSample());
        for (int dpi : {300, 600}) {
            QPrinter printer(QPrinter::HighResolution);
            printer.setOutputFormat(QPrinter::PdfFormat);
            const QString path = dir.filePath(u"printed-%1.pdf"_s.arg(dpi));
            printer.setOutputFileName(path);
            printer.setResolution(dpi);
            printer.setPageSize(QPageSize(QPageSize::Letter));
            printer.setPageOrientation(QPageLayout::Landscape);
            QCOMPARE(printer.resolution(), dpi);
            QString error;
            QCOMPARE(paintSheets(model, printer, PrintContent::BuildPackage, PdfExportOptions{}, &error), 4);
            QCOMPARE(pageObjects(readFile(path)), 4);
            QCOMPARE(paintSheets(model, printer, PrintContent::CutList, PdfExportOptions{}, &error), 1);
        }
        if (const QString out = qEnvironmentVariable("TBH_SCREENSHOT_DIR"); !out.isEmpty()) {
            for (const QString name : {u"printed-300.pdf"_s}) {
                QFile::remove(out + u'/' + name);
                QFile::copy(dir.filePath(name), out + u'/' + name);
            }
        }
    }

    // #12 (blessedbiped's photo): the Notes box sits in the sheet frame like the title block.
    // Its white background used to cover the frame's inner half along its left and bottom
    // edges, so the frame line seemed to stop at the box (a "stray line" above it), and it
    // ended pt(10) short of the title block, with the frame line bridging the gap. Now the
    // frame is on top along the box, and the box reaches the title block.
    void notesBoxSitsInTheFrame()
    {
        HarnessModel model;
        Harness h = bomSample();
        h.info.description = u"Camaro engine bay."_s;
        model.reset(h);
        RecordingPrinter printer;
        QVERIFY(paintSheets(model, printer, PrintContent::BuildPackage, PdfExportOptions{}, nullptr) > 0);
        // Page in 1/1200 in: 12255 x 9255; frame line pt(1.2) = 20 units wide, inside the
        // edge (0..20); title block from x = 12255 - pt(320) = 6922 (pt(320) < 0.6 * width).
        const qreal width = printer.width(), height = printer.height();
        const qreal titleLeft = width - std::min(320 * 1200 / 72.0, width * 0.6);
        qreal notesY = -1; // the "Notes" heading's baseline: inside the box
        for (const PrintedText &t : printer.pages()[0])
            if (t.text == u"Notes"_s)
                notesY = t.position.y();
        QVERIFY(notesY > height / 2);
        const QColor ink(0x1d, 0x20, 0x24);
        // The frame's left edge, beside the box, and its bottom edge, under the box.
        QCOMPARE(printer.inkAt(0, QPointF(10, notesY)), ink);
        QCOMPARE(printer.inkAt(0, QPointF(titleLeft / 2, height - 10)), ink);
        // Above the box the frame's left edge is the same line.
        QCOMPARE(printer.inkAt(0, QPointF(10, height / 3)), ink);
        // Right of the box: no gap before the title block; the box is white inside up to it.
        QCOMPARE(printer.inkAt(0, QPointF(titleLeft - 40, notesY)), QColor(Qt::white));
        QCOMPARE(printer.inkAt(0, QPointF(titleLeft - 1, notesY)), ink); // the shared edge
    }

    // Phase 11 item 2 (#9 / #12, blessedbiped: "the notes panel and the description box are
    // duplicating"): by default the description prints once, in the layout sheet's Notes
    // box; its title-block row is a sub-option of Description, off by default. A choice
    // saved before (export/notes, which then meant both places) or an older preset keeps
    // printing both.
    void descriptionPrintsOnce()
    {
        QSettings().clear();
        HarnessModel model;
        Harness h = bomSample();
        h.info.description = u"Camaro engine bay."_s;
        model.reset(h);
        auto package = [&](const PdfExportOptions &options) {
            RecordingPrinter printer;
            const int count = paintSheets(model, printer, PrintContent::BuildPackage, options, nullptr);
            QStringList all;
            for (int i = 0; i < count; ++i)
                all << printer.pageText(size_t(i)).split(u'\n');
            return all;
        };
        const QStringList byDefault = package(PdfExportOptions{});
        QCOMPARE(byDefault.count(u"Camaro engine bay."_s), 1); // the Notes box only
        QCOMPARE(byDefault.count(u"Description"_s), 0);        // no title-block row
        QCOMPARE(byDefault.count(u"Notes"_s), 1);
        PdfExportOptions both;
        both.titleDescription = true;
        const QStringList withRow = package(both);
        QCOMPARE(withRow.count(u"Camaro engine bay."_s), 5); // + 4 title blocks
        QCOMPARE(withRow.count(u"Description"_s), 4);
        PdfExportOptions off = both;
        off.description = false; // the row is a sub-option: no description, no row
        QCOMPARE(package(off).count(u"Camaro engine bay."_s), 0);

        // The dialog: on the Description row, off, enabled only with Description.
        ExportOptionsDialog dialog(u"Export"_s, QPageSize::Letter, true);
        QCheckBox *description = nullptr, *row = nullptr;
        for (QCheckBox *box : dialog.findChildren<QCheckBox *>()) {
            if (box->text().startsWith(u"&Description"_s))
                description = box;
            if (box->text().startsWith(u"also in the title bloc"_s))
                row = box;
        }
        QVERIFY(description && row);
        QVERIFY(description->isChecked());
        QVERIFY(!row->isChecked());
        QVERIFY(row->isEnabled());
        description->setChecked(false);
        QVERIFY(!row->isEnabled());
        description->setChecked(true);
        row->setChecked(true);
        PdfExportOptions chosen;
        dialog.applyTo(chosen);
        QVERIFY(chosen.titleDescription);
        dialog.accept();
        PdfExportOptions again;
        ExportOptionsDialog::applySaved(again);
        QVERIFY(again.titleDescription);
        QVERIFY(dialog.sizeHint().height() < 600);

        // Saved before this change (only export/notes): kept as it was, both places.
        QSettings().clear();
        QSettings().setValue(u"export/notes"_s, true);
        PdfExportOptions legacy;
        ExportOptionsDialog::applySaved(legacy);
        QVERIFY(legacy.description && legacy.titleDescription);
        QSettings().setValue(u"export/notes"_s, false);
        ExportOptionsDialog::applySaved(legacy);
        QVERIFY(!legacy.description && !legacy.titleDescription);
        QSettings().clear();
        PdfExportOptions fresh;
        ExportOptionsDialog::applySaved(fresh);
        QVERIFY(fresh.description && !fresh.titleDescription); // new users: once

        // Presets: the built-in ones print it once; an older preset of the user's (no
        // titleDescription key) keeps both; the choice is part of a preset.
        for (const auto &preset : ExportOptionsDialog::presets())
            if (preset.builtIn)
                QCOMPARE(preset.choices.value(u"titleDescription"_s).toBool(), false);
        PdfExportOptions oldPreset;
        ExportOptionsDialog::applyChoices({{u"description"_s, true}}, oldPreset);
        QVERIFY(oldPreset.titleDescription);
        ExportOptionsDialog::applyChoices({{u"description"_s, true}, {u"titleDescription"_s, false}}, oldPreset);
        QVERIFY(!oldPreset.titleDescription);
        QCOMPARE(ExportOptionsDialog::choicesOf(both).value(u"titleDescription"_s).toBool(), true);
        QSettings().clear();
    }

    // Release build (AlmaLinux fonts): S10's description was cut short on the title-block
    // line, the only place it prints without a layout sheet. PM: it wraps onto up to 3 lines,
    // the title block growing upward; what is left after 3 lines prints in full as a numbered
    // note on that sheet, the third line ending "(see note 1)". A one-line description prints
    // as before. The title block is 320 pt wide, 8 pt text: 150 characters are too long for
    // one line in any font (over 450 pt at 3 pt a character) yet under 3 lines in a wide one
    // (825 pt at 5.5); 1200 characters never fit 3 lines.
    void longDescriptionInTitleBlock()
    {
        QStringList words;
        for (int i = 0; words.join(u' ').size() < 150; ++i)
            words << u"word%1"_s.arg(i);
        const QString medium = words.join(u' '); // 2-3 lines
        while (words.join(u' ').size() < 1200)
            words << u"more%1"_s.arg(words.size());
        const QString huge = words.join(u' '); // more than 3 lines
        auto cutListText = [](const QString &description, qreal *titleTop = nullptr) {
            Harness h = bomSample();
            h.info.description = description;
            HarnessModel model;
            model.reset(h);
            RecordingPrinter printer;
            const int count = paintSheets(model, printer, PrintContent::CutList, PdfExportOptions{}, nullptr);
            if (titleTop) // the title block's "Harness" caption, its top row
                for (const PrintedText &t : printer.pages().at(0))
                    if (t.text == u"Harness"_s)
                        *titleTop = t.position.y();
            return count > 0 ? printer.pageText(0) : QString();
        };
        qreal shortTop = 0, mediumTop = 0;
        cutListText(u"Short description."_s, &shortTop);
        const QString mediumText = cutListText(medium, &mediumTop);
        for (const QString &t : mediumText.split(u'\n'))
            QVERIFY2(!t.endsWith(u"\u2026"_s), qPrintable(t));
        // Every word prints, the title block grew upward, no numbered note.
        QVERIFY(mediumText.contains(u"word0"_s));
        QVERIFY(mediumText.split(u'\n').join(u' ').contains(medium.section(u' ', -3)));
        QVERIFY(mediumTop < shortTop);
        QVERIFY(!mediumText.contains(u"(see note 1)"_s)); // (the cut list's own "see note 1" is its manual length)

        const QString hugeText = cutListText(huge);
        const QStringList lines = hugeText.split(u'\n');
        for (const QString &t : lines)
            QVERIFY2(!t.endsWith(u"\u2026"_s), qPrintable(t));
        QVERIFY(lines.join(u' ').contains(u"(see note 1)"_s));
        QVERIFY(std::any_of(lines.begin(), lines.end(), [](const QString &t) { return t.startsWith(u"1. "_s); }));
        // The last words print, in the note.
        QVERIFY(lines.join(u' ').contains(huge.section(u' ', -1)));
        if (const QString out = qEnvironmentVariable("TBH_SCREENSHOT_DIR"); !out.isEmpty()) {
            Harness h = bomSample();
            h.info.description = huge;
            HarnessModel model;
            model.reset(h);
            PdfExportOptions o;
            o.layout = o.schematic = o.pinouts = false;
            QVERIFY(exportBuildPackage(model, out + u"/long-description.pdf"_s, o, nullptr) > 0);
        }
    }

    // Phase 11 item 2, PM's rule (c): the description prints exactly once in every output by
    // default: in the Notes box when a layout sheet prints, else on the title-block line
    // (schematic only, the cut list alone, Current Sheet of a schematic sheet, Customer
    // review). bomSample's outputs here are one sheet each, except the full package.
    void descriptionNeverGoesMissing()
    {
        HarnessModel model;
        Harness h = bomSample();
        h.info.description = u"Camaro engine bay."_s;
        model.reset(h);
        auto printed = [&](PrintContent content, const PdfExportOptions &options) {
            RecordingPrinter printer;
            const int count = paintSheets(model, printer, content, options, nullptr);
            QStringList all;
            for (int i = 0; i < count; ++i)
                all << printer.pageText(size_t(i)).split(u'\n');
            return std::pair{count, all};
        };
        using Only = PdfExportOptions::Only;
        PdfExportOptions full, schematicOnly, currentLayout, currentSchematic;
        schematicOnly.layout = schematicOnly.cutList = schematicOnly.pinouts = false;
        currentLayout.only = Only::Layout;
        currentSchematic.only = Only::Schematic;
        struct Case {
            const char *name;
            PrintContent content;
            PdfExportOptions options;
            bool notesBox;
        };
        for (const Case &c : {Case{"full package", PrintContent::BuildPackage, full, true},
                              Case{"schematic only", PrintContent::BuildPackage, schematicOnly, false},
                              Case{"cut list alone", PrintContent::CutList, PdfExportOptions{}, false},
                              Case{"current layout sheet", PrintContent::BuildPackage, currentLayout, true},
                              Case{"current schematic sheet", PrintContent::BuildPackage, currentSchematic, false}}) {
            const auto [count, text] = printed(c.content, c.options);
            QVERIFY2(count > 0, c.name);
            QVERIFY2(text.count(u"Camaro engine bay."_s) == 1, c.name);
            QVERIFY2(text.contains(u"Notes"_s) == c.notesBox, c.name);
            QVERIFY2(text.contains(u"Description"_s) == !c.notesBox, c.name); // the title-block line
        }
        // The Customer review preset (schematic only, share-safe): once, on the line.
        PdfExportOptions review;
        for (const auto &preset : ExportOptionsDialog::presets())
            if (preset.builtIn && !preset.choices.value(u"layout"_s).toBool())
                ExportOptionsDialog::applyChoices(preset.choices, review);
        QVERIFY(!review.layout);
        QCOMPARE(printed(PrintContent::BuildPackage, review).second.count(u"Camaro engine bay."_s), 1);
        // Description off: none anywhere, also without a layout sheet.
        schematicOnly.description = false;
        QCOMPARE(printed(PrintContent::BuildPackage, schematicOnly).second.count(u"Camaro engine bay."_s), 0);
        // "also in the title block" still adds the line to every sheet with a layout sheet.
        full.titleDescription = true;
        const auto [count, all] = printed(PrintContent::BuildPackage, full);
        QCOMPARE(all.count(u"Camaro engine bay."_s), count + 1);
    }

    // #9: the harness description prints in full (line breaks kept) as Notes beside the
    // title block on the layout sheet only, and with "also in the title block" (off by
    // default since Phase 11, see descriptionPrintsOnce) on one line in every title block.
    void descriptionPrints()
    {
        HarnessModel model;
        Harness h = bomSample();
        h.info.name = u"Engine harness"_s;
        h.info.description = u"Camaro engine bay.\nRoute along the left frame rail."_s;
        model.reset(h);
        RecordingPrinter printer;
        PdfExportOptions withRow;
        withRow.titleDescription = true;
        // Layout, schematic, cut list, pinouts (as writesEverySheet).
        QCOMPARE(paintSheets(model, printer, PrintContent::BuildPackage, withRow, nullptr), 4);
        QCOMPARE(printer.pages().size(), size_t(4));
        auto texts = [&](size_t page) { return printer.pageText(page).split(u'\n'); };
        for (size_t i = 0; i < 4; ++i) {
            const QStringList page = texts(i);
            QVERIFY2(page.contains(u"Description"_s), qPrintable(u"sheet %1"_s.arg(i + 1)));
            QVERIFY2(page.contains(u"Camaro engine bay. Route along the left frame rail."_s),
                     qPrintable(u"sheet %1"_s.arg(i + 1)));
            QCOMPARE(page.contains(u"Notes"_s), i == 0);
        }
        // The notes lines sit left of the title block (its "Harness" caption) and below the
        // drawing, which ends above them.
        const auto &layout = printer.pages().front();
        auto find = [&](const QString &text) {
            const auto it = std::find_if(layout.begin(), layout.end(), [&](const PrintedText &t) { return t.text == text; });
            return it == layout.end() ? QPointF(-1, -1) : it->position;
        };
        const QPointF caption = find(u"Harness"_s);
        const QPointF notes = find(u"Notes"_s);
        const QPointF line1 = find(u"Camaro engine bay."_s);
        const QPointF line2 = find(u"Route along the left frame rail."_s);
        QVERIFY(caption.x() > 0 && notes.x() > 0 && line1.x() > 0 && line2.x() > 0);
        QVERIFY(notes.x() < caption.x() && line1.x() < caption.x());
        QVERIFY(notes.y() < line1.y() && line1.y() < line2.y());

        // The cut list printed alone has the description in its title block, no notes: by
        // default too, as it has no layout sheet (descriptionNeverGoesMissing).
        for (const PdfExportOptions &options : {withRow, PdfExportOptions{}}) {
            QCOMPARE(paintSheets(model, printer, PrintContent::CutList, options, nullptr), 1);
            QVERIFY(texts(0).contains(u"Camaro engine bay. Route along the left frame rail."_s));
            QVERIFY(!texts(0).contains(u"Notes"_s));
        }

        // Without a description: no description row, no notes.
        h.info.description = u"  \n "_s;
        model.reset(h);
        QCOMPARE(paintSheets(model, printer, PrintContent::BuildPackage, withRow, nullptr), 4);
        for (size_t i = 0; i < 4; ++i) {
            QVERIFY(!texts(i).contains(u"Description"_s));
            QVERIFY(!texts(i).contains(u"Notes"_s));
        }
    }

    // A description too long for the strip beside the title block grows the notes up into
    // the layout sheet, and the drawing shrinks to stay above them.
    void longDescriptionShrinksTheLayout()
    {
        HarnessModel model;
        Harness h = bomSample();
        // Stack the layout's points in a column so the drawing is tall: its height, not its
        // width, decides how big it prints, so the space the notes take shows.
        for (size_t i = 0; i < h.layoutNodes.size(); ++i)
            h.layoutNodes[i].position = QPointF(0, 300.0 * qreal(i));
        QStringList lines;
        for (int i = 1; i <= 12; ++i)
            lines << u"Note line %1."_s.arg(i);
        h.info.description = lines.join(u'\n');
        model.reset(h);
        if (const QString out = qEnvironmentVariable("TBH_SCREENSHOT_DIR"); !out.isEmpty()) {
            QVERIFY(exportBuildPackage(model, out + u"/notes-long.pdf"_s, PdfExportOptions{}, nullptr) > 0);
            Harness shortNotes = bomSample();
            shortNotes.info.name = u"Engine harness"_s;
            shortNotes.info.description = u"Camaro engine bay.\nRoute along the left frame rail."_s;
            HarnessModel shortModel;
            shortModel.reset(shortNotes);
            QVERIFY(exportBuildPackage(shortModel, out + u"/notes-short.pdf"_s, PdfExportOptions{}, nullptr) > 0);
        }
        RecordingPrinter printer;
        QCOMPARE(paintSheets(model, printer, PrintContent::BuildPackage, PdfExportOptions{}, nullptr), 4);
        const auto &layout = printer.pages().front();
        qreal notesY = -1, titleY = -1, titleX = -1;
        for (const PrintedText &t : layout) {
            if (t.text == u"Notes"_s)
                notesY = t.position.y();
            if (t.text == u"Harness"_s) {
                titleY = t.position.y();
                titleX = t.position.x();
            }
        }
        QVERIFY(notesY > 0 && titleY > 0);
        // 12 lines of 8 pt text (~9 pt each: ~110 pt, plus a 14 pt heading) do not fit beside
        // the title block (name row 26 pt + 4 rows of 20 pt = 106 pt): the notes start above it.
        QVERIFY2(notesY < titleY, qPrintable(u"notes %1, title %2"_s.arg(notesY).arg(titleY)));
        for (int i = 1; i <= 12; ++i) {
            QVERIFY(std::any_of(layout.begin(), layout.end(),
                                [&](const PrintedText &t) { return t.text == u"Note line %1."_s.arg(i); }));
        }
        // The drawing is fitted in what is left above the notes, so it prints smaller: its
        // lowest label ends higher than with a one-line description (same title block, notes
        // that fit beside it).
        auto lowestLabel = [](const std::vector<PrintedText> &page) {
            qreal y = -1;
            for (const PrintedText &t : page) {
                if (QStringList{u"ECU"_s, u"SENSOR"_s, u"S1"_s, u"Ring terminal (S1)"_s}.contains(t.text))
                    y = std::max(y, t.position.y());
            }
            return y;
        };
        const qreal withNotes = lowestLabel(layout);
        Harness plain = h;
        plain.info.description = u"One line."_s;
        HarnessModel plainModel;
        plainModel.reset(plain);
        RecordingPrinter plainPrinter;
        QCOMPARE(paintSheets(plainModel, plainPrinter, PrintContent::BuildPackage, PdfExportOptions{}, nullptr), 4);
        const qreal withoutNotes = lowestLabel(plainPrinter.pages().front());
        QVERIFY(withNotes > 0 && withoutNotes > 0);
        QVERIFY2(withNotes < withoutNotes, qPrintable(u"label at %1 with long notes, %2 with one line"_s.arg(withNotes).arg(withoutNotes)));
        // Nothing else (the drawing's labels) is drawn in the notes' column below their top.
        for (const PrintedText &t : layout) {
            if (t.position.x() < titleX && t.position.y() > notesY - 200 && t.text != u"Notes"_s
                && !t.text.startsWith(u"Note line"_s))
                QFAIL(qPrintable(u"\"%1\" drawn over the notes at %2,%3"_s.arg(t.text).arg(t.position.x()).arg(t.position.y())));
        }
    }

    void emptyHarnessStillPrints()
    {
        // Layout and schematic sheets with a "nothing placed" note, and an empty cut list.
        HarnessModel model;
        QTemporaryDir dir;
        QCOMPARE(exportBuildPackage(model, dir.filePath(u"empty.pdf"_s), PdfExportOptions{}, nullptr), 3);
    }

    // Visual check, skipped unless TBH_SCREENSHOT_DIR is set. TBH_PDF_INPUT may name a .tbh
    // file to export instead of the sample harness.
    void screenshots()
    {
        const QString out = qEnvironmentVariable("TBH_SCREENSHOT_DIR");
        if (out.isEmpty())
            QSKIP("TBH_SCREENSHOT_DIR not set");
        HarnessModel model;
        Harness h = bomSample();
        if (const QString input = qEnvironmentVariable("TBH_PDF_INPUT"); !input.isEmpty()) {
            QString error;
            const auto read = io::readTbhFile(input, &error);
            QVERIFY2(read, qPrintable(error));
            h = *read;
        }
        model.reset(h);
        QVERIFY(exportBuildPackage(model, out + u"/m7-build-package.pdf"_s, PdfExportOptions{}, nullptr) > 0);
        // #27 / #28: the library dialog and the two sheets, with drawn stand-ins for pictures.
        Library library;
        for (int i = 0; i < int(h.connectors.size()) && i < 9; ++i) {
            const QString number = u"PART-%1"_s.arg(i + 1);
            h.connectors[size_t(i)].partNumber = number;
            h.connectors[size_t(i)].pins[0].terminalPartNumber = u"T-"_s + number;
            ConnectorPart housing;
            housing.partNumber = number;
            housing.cavityLabels = {u"1"_s};
            const int width = 40 + 20 * (i % 4);
            housing.viewImage = QStringLiteral("<svg xmlns='http://www.w3.org/2000/svg' viewBox='0 0 %1 60'><rect x='2' y='2' "
                                               "width='%2' height='56' rx='6' fill='none' stroke='black' stroke-width='2'/>"
                                               "<circle cx='20' cy='30' r='8' fill='none' stroke='black'/></svg>")
                                    .arg(width).arg(width - 4).toUtf8();
            library.connectorParts.push_back(housing);
            PinPart terminal;
            terminal.partNumber = u"T-"_s + number;
            terminal.description = u"Size 16 socket"_s;
            terminal.tools = {u"AF8"_s, u"TH474 (BK)"_s, u"0411-204-1605 (BL)"_s, {}};
            library.pinParts.push_back(terminal);
        }
        HarnessModel withParts;
        withParts.setUserLibrary(library);
        withParts.reset(h);
        PdfExportOptions only;
        only.layout = only.schematic = only.cutList = only.pinouts = false;
        QCOMPARE(exportBuildPackage(withParts, out + u"/connector-views.pdf"_s, only, nullptr), 2);
        LibraryDialog dialog(library);
        dialog.show();
        for (int tab : {2, 3}) {
            dialog.findChild<QTabWidget *>()->setCurrentIndex(tab);
            QTest::qWait(50);
            QVERIFY(dialog.grab().save(out + u"/library-%1.png"_s.arg(tab)));
        }
        // #22: the page edges around the layout.
        QDir(Autosave::recoveryDirectory()).removeRecursively();
        Theme theme;
        MainWindow window(&theme);
        window.findChild<Document *>()->model()->reset(h);
        window.findChild<QAction *>(u"pageEdgesAction"_s)->trigger();
        auto *view = window.findChild<LayoutView *>();
        window.findChild<QAction *>(u"splitViewAction"_s)->trigger();
        window.resize(2400, 1000);
        window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&window));
        QTest::qWait(200);
        view->fitInView(view->page()->paper, Qt::KeepAspectRatio);
        QVERIFY(view->grab().save(out + u"/page-edges.png"_s));
        QSettings().remove(u"view/pageEdges"_s);
        QSettings().remove(u"view/split"_s);
    }

    // #12 step 1: the options asked before exporting or printing. Untouched, they give
    // exactly the sheets of before (same pages, same text in the same places); unticking
    // Notes drops only the Notes box; the choices are remembered.
    void exportOptionsDefaultsKeepTheSheets()
    {
        QSettings().clear();
        HarnessModel model;
        Harness h = bomSample();
        h.info.description = u"Camaro engine bay."_s;
        model.reset(h);
        auto record = [&](const PdfExportOptions &options, PrintContent content) {
            RecordingPrinter printer;
            paintSheets(model, printer, content, options, nullptr);
            QStringList lines;
            for (size_t p = 0; p < printer.pages().size(); ++p)
                for (const PrintedText &t : printer.pages()[p])
                    lines << u"%1 %2,%3 %4"_s.arg(p).arg(qRound(t.position.x())).arg(qRound(t.position.y())).arg(t.text);
            return lines;
        };
        ExportOptionsDialog dialog(u"Export"_s, QPageSize::A3, true);
        PdfExportOptions fromDialog;
        dialog.applyTo(fromDialog);
        PdfExportOptions saved;
        ExportOptionsDialog::applySaved(saved);
        for (PrintContent content : {PrintContent::BuildPackage, PrintContent::CutList}) {
            QCOMPARE(record(fromDialog, content), record(PdfExportOptions{}, content));
            QCOMPARE(record(saved, content), record(PdfExportOptions{}, content));
        }
        QCOMPARE(dialog.pageSize(), QPageSize::A3);

        // Description unticked (Dale's decision 1): the title block row and the Notes box
        // description are both gone, on every sheet: the sheets print exactly as for the
        // same harness with no description (same pages, same text in the same places).
        QCheckBox *notes = nullptr;
        for (QCheckBox *box : dialog.findChildren<QCheckBox *>()) {
            if (box->text().startsWith(u"&Description"_s))
                notes = box;
        }
        QVERIFY(notes && notes->isChecked());
        notes->setChecked(false);
        PdfExportOptions noNotes;
        dialog.applyTo(noNotes);
        QVERIFY(!noNotes.description);
        PdfExportOptions withRow;
        withRow.titleDescription = true; // Phase 11: the title-block row is its own choice
        const QStringList with = record(withRow, PrintContent::BuildPackage);
        QVERIFY(with.filter(u" Camaro engine bay."_s).size() >= 5); // 4 title blocks + the Notes box
        QVERIFY(with.filter(u" Description"_s).size() >= 4);
        for (PrintContent content : {PrintContent::BuildPackage, PrintContent::CutList}) {
            const QStringList without = record(noNotes, content);
            QVERIFY(without.filter(u"Camaro engine bay."_s).isEmpty());
            QVERIFY(without.filter(u" Description"_s).isEmpty());
            QVERIFY(without.filter(u" Notes"_s).isEmpty()); // nothing else for the box: no box
            Harness plain = h;
            plain.info.description.clear();
            model.reset(plain);
            const QStringList noDescription = record(PdfExportOptions{}, content);
            model.reset(h);
            QCOMPARE(without, noDescription);
        }

        // Remembered once accepted, page size too; a dialog without sections keeps them.
        auto *size = dialog.findChild<QComboBox *>();
        size->setCurrentIndex(size->findData(int(QPageSize::Tabloid)));
        dialog.accept();
        PdfExportOptions again;
        ExportOptionsDialog::applySaved(again);
        QVERIFY(!again.description);
        QCOMPARE(QSettings().value(u"export/pdfPageSize"_s).toInt(), int(QPageSize::Tabloid));
        ExportOptionsDialog cutList(u"Cut list"_s, QPageSize::Letter, false);
        QVERIFY(!cutList.findChild<QCheckBox *>());

        cutList.accept();
        ExportOptionsDialog::applySaved(again);
        QVERIFY(!again.description);
        QSettings().clear();
    }

    // Phase 9 A: the build package's sheets can be chosen, e.g. the schematic alone for a
    // customer. A sheet left out is simply not printed (the others are as in the full
    // package), the title blocks count only the sheets printed, and the cut list alone
    // ignores the choice.
    void sheetChoices()
    {
        QSettings().clear();
        HarnessModel model;
        Harness h = bomSample();
        h.info.description = u"Camaro engine bay."_s;
        model.reset(h);
        RecordingPrinter full;
        // bomSample: layout, schematic, cut list, pinouts.
        QCOMPARE(paintSheets(model, full, PrintContent::BuildPackage, PdfExportOptions{}, nullptr), 4);
        auto withSheetCount = [](QString text, int of) { return text.replace(u"of %1"_s.arg(of), u"of N"_s); };

        PdfExportOptions schematicOnly;
        schematicOnly.layout = schematicOnly.cutList = schematicOnly.pinouts = false;
        RecordingPrinter customer;
        QCOMPARE(paintSheets(model, customer, PrintContent::BuildPackage, schematicOnly, nullptr), 1);
        const QString page = customer.pageText(0);
        QVERIFY(page.split(u'\n').contains(u"Schematic"_s));
        QVERIFY(page.contains(u"1 of 1"_s)); // not "2 of 4": no hint that other sheets exist
        QVERIFY(!page.contains(u"of 4"_s));
        for (const QString &other : {u"Layout"_s, u"Wire Cut List"_s, u"Connector Pinouts"_s, u"Notes"_s})
            QVERIFY2(!page.split(u'\n').contains(other), qPrintable(other));
        // The schematic sheet itself is the full package's sheet 2, but for the count, and
        // with no layout sheet the description is on its title-block line (Phase 11): as in a
        // package with "also in the title block".
        PdfExportOptions fullWithRow;
        fullWithRow.titleDescription = true;
        RecordingPrinter fullRow;
        QCOMPARE(paintSheets(model, fullRow, PrintContent::BuildPackage, fullWithRow, nullptr), 4);
        QCOMPARE(withSheetCount(customer.pageText(0), 1).replace(u"1 of N"_s, u"n of N"_s),
                 withSheetCount(fullRow.pageText(1), 4).replace(u"2 of N"_s, u"n of N"_s));

        // Layout and BOM (a supplier quote): 2 sheets, the layout keeps its Notes box.
        PdfExportOptions quote;
        quote.schematic = quote.cutList = quote.pinouts = false;
        quote.bom = true;
        RecordingPrinter supplier;
        QCOMPARE(paintSheets(model, supplier, PrintContent::BuildPackage, quote, nullptr), 2);
        QVERIFY(supplier.pageText(0).split(u'\n').contains(u"Layout"_s));
        QVERIFY(supplier.pageText(0).split(u'\n').contains(u"Notes"_s));
        QVERIFY(supplier.pageText(1).split(u'\n').contains(u"Bill of Materials"_s));
        QVERIFY(supplier.pageText(1).contains(u"2 of 2"_s));

        // Each sheet alone, and the cut list content ignores the choice.
        PdfExportOptions cutOnly = schematicOnly;
        cutOnly.schematic = false;
        cutOnly.cutList = true;
        RecordingPrinter cuts;
        QCOMPARE(paintSheets(model, cuts, PrintContent::BuildPackage, cutOnly, nullptr), 1);
        QVERIFY(cuts.pageText(0).split(u'\n').contains(u"Wire Cut List"_s));
        PdfExportOptions pinsOnly = cutOnly;
        pinsOnly.cutList = false;
        pinsOnly.pinouts = true;
        RecordingPrinter pins;
        QCOMPARE(paintSheets(model, pins, PrintContent::BuildPackage, pinsOnly, nullptr), 1);
        QVERIFY(pins.pageText(0).split(u'\n').contains(u"Connector Pinouts"_s));
        RecordingPrinter cutListAlone;
        QCOMPARE(paintSheets(model, cutListAlone, PrintContent::CutList, schematicOnly, nullptr), 1);
        QVERIFY(cutListAlone.pageText(0).split(u'\n').contains(u"Wire Cut List"_s));
        // Nothing chosen: nothing printed, with the reason.
        PdfExportOptions none = pinsOnly;
        none.pinouts = false;
        QVERIFY(!none.anySheet());
        RecordingPrinter empty;
        QString error;
        QCOMPARE(paintSheets(model, empty, PrintContent::BuildPackage, none, &error), 0);
        QVERIFY(!error.isEmpty());

        // The dialog: every sheet but the BOM ticked; OK only with at least one sheet.
        ExportOptionsDialog dialog(u"Export"_s, QPageSize::Letter, true);
        QMap<QString, QCheckBox *> boxes;
        for (QCheckBox *box : dialog.findChildren<QCheckBox *>())
            boxes[box->text().section(u' ', 0, 0)] = box;
        for (const QString &key : {u"&Layout"_s, u"&Schematic"_s, u"&Cut"_s, u"P&inouts"_s})
            QVERIFY2(boxes.value(key) && boxes.value(key)->isChecked(), qPrintable(key));
        QVERIFY(boxes.value(u"&Bill"_s) && !boxes.value(u"&Bill"_s)->isChecked());
        auto *buttons = dialog.findChild<QDialogButtonBox *>();
        QPushButton *ok = buttons->button(QDialogButtonBox::Ok);
        QVERIFY(ok->isEnabled());
        for (const QString &key : {u"&Layout"_s, u"&Schematic"_s, u"&Cut"_s, u"P&inouts"_s})
            boxes.value(key)->setChecked(false);
        QVERIFY(!ok->isEnabled());
        dialog.accept(); // Enter with nothing chosen: not accepted, nothing saved
        QVERIFY(!QSettings().contains(u"export/layout"_s));
        boxes.value(u"&Schematic"_s)->setChecked(true);
        QVERIFY(ok->isEnabled());
        if (const QString out = qEnvironmentVariable("TBH_SCREENSHOT_DIR"); !out.isEmpty()) {
            dialog.grab().save(out + u"/export-sheets.png"_s);
            QCOMPARE(exportBuildPackage(model, out + u"/schematic-only.pdf"_s, schematicOnly, nullptr), 1);
        }
        dialog.accept();
        PdfExportOptions saved;
        ExportOptionsDialog::applySaved(saved);
        QVERIFY(saved.schematic && !saved.layout && !saved.cutList && !saved.pinouts && !saved.bom);
        // Settings with no sheet at all (edited by hand) give the full package, not nothing.
        QSettings().setValue(u"export/schematic"_s, false);
        PdfExportOptions repaired;
        ExportOptionsDialog::applySaved(repaired);
        QVERIFY(repaired.layout && repaired.schematic && repaired.cutList && repaired.pinouts);
        QSettings().clear();
    }

    // Phase 9 D: share-safe copies. With "Hide part numbers", "Hide manufacturer names" and
    // "Hide lengths" ticked, none of those texts are printed on any sheet (searched in every
    // printed text); the notice names the design's owner, else the Preferences company, and
    // never a built-in one (REQUIREMENTS.md R2).
    void shareSafeCopies()
    {
        QSettings().clear();
        Harness h = bomSample();
        Connector &ecu = h.connectors[0];
        ecu.description.clear(); // the BOM then shows the manufacturer
        ecu.manufacturer = u"Acme Connectors"_s;
        ecu.backshellPartNumber = u"BS-77"_s;
        ecu.bootPartNumber = u"BOOT-9"_s;
        ecu.strainReliefPartNumber = u"TIE-5"_s;
        Cable cable;
        cable.id = u"cab1"_s;
        cable.label = u"CB1"_s;
        cable.source = CableSource::Bought;
        cable.partNumber = u"CBL-3"_s;
        cable.wireIds = {h.wires[0].id, h.wires[1].id};
        cable.twisted = true;
        cable.layLengthMm = 25.4;
        h.cables = {cable};
        HarnessModel model;
        model.reset(h);
        PdfExportOptions all; // every sheet, BOM too
        all.bom = true;
        auto printed = [&](const PdfExportOptions &options) {
            RecordingPrinter printer;
            const int n = paintSheets(model, printer, PrintContent::BuildPackage, options, nullptr);
            QStringList texts;
            for (const auto &page : printer.pages())
                for (const PrintedText &t : page)
                    texts << t.text;
            return std::pair{n, texts};
        };
        auto mentions = [](const QStringList &texts, const QString &what) {
            return std::any_of(texts.begin(), texts.end(), [&](const QString &t) { return t.contains(what); });
        };
        const auto [fullCount, full] = printed(all);
        const QStringList partNumbers = {u"ECU-PN"_s, u"T-1"_s, u"S-1"_s, u"T-2"_s, u"PLUG-1"_s, u"SPL-1"_s,
                                         u"RING-6"_s, u"BS-77"_s, u"BOOT-9"_s, u"TIE-5"_s, u"CBL-3"_s};
        for (const QString &pn : partNumbers)
            QVERIFY2(mentions(full, pn), qPrintable(pn)); // printed normally
        QVERIFY(mentions(full, u"Acme Connectors"_s));
        // Lengths as printed: every layout segment's and every wire's cut length.
        QStringList lengths;
        for (const LayoutSegment &s : h.layoutSegments)
            if (s.lengthMm > 0)
                lengths << formatLength(s.lengthMm, h.info.units);
        for (const QStringList &row : cutListText(h, model.library(), {u"length"_s}) | std::views::drop(1))
            lengths << row.front();
        lengths.removeDuplicates();
        lengths.removeIf([](const QString &l) { return !l.contains(QRegularExpression(u"\\d"_s)); }); // "—": not routed
        QVERIFY(lengths.size() >= 3);
        auto shownExactly = [](const QStringList &texts, const QString &what) {
            return std::any_of(texts.begin(), texts.end(), [&](const QString &t) {
                return t == what || t.startsWith(what + u' ');
            });
        };
        for (const QString &l : lengths)
            QVERIFY2(shownExactly(full, l), qPrintable(l));

        PdfExportOptions hidden = all;
        hidden.hidePartNumbers = true;
        const auto [pnCount, noPn] = printed(hidden);
        QCOMPARE(pnCount, fullCount); // the same sheets
        for (const QString &pn : partNumbers)
            QVERIFY2(!mentions(noPn, pn), qPrintable(pn));
        // No empty BOM / cable column left: "Part number" only labels each title block's harness
        // part number (the design's own number, kept).
        QCOMPARE(noPn.count(u"Part number"_s), pnCount);
        QVERIFY(full.count(u"Part number"_s) > fullCount);
        QVERIFY(mentions(noPn, u"Acme Connectors"_s)); // only what was asked
        QVERIFY(shownExactly(noPn, lengths.front()));

        hidden = all;
        hidden.hideManufacturers = true;
        const auto [mCount, noMakers] = printed(hidden);
        QCOMPARE(mCount, fullCount);
        QVERIFY(!mentions(noMakers, u"Acme Connectors"_s));
        QVERIFY(mentions(noMakers, u"ECU-PN"_s));

        hidden = all;
        hidden.hideLengths = true;
        const auto [lCount, noLengths] = printed(hidden);
        QCOMPARE(lCount, fullCount);
        for (const QString &l : lengths)
            QVERIFY2(!shownExactly(noLengths, l), qPrintable(l));
        QVERIFY(!mentions(noLengths, u"Cut length"_s));
        QVERIFY(!mentions(noLengths, u"Run length"_s));
        QVERIFY(!mentions(noLengths, u"One twist every"_s));
        QVERIFY(!mentions(noLengths, u"Length (in)"_s));
        QVERIFY(!mentions(noLengths, u" from "_s)); // no "12 in from X1" distances
        QVERIFY(mentions(noLengths, u"Pieces without length"_s)); // a count, kept
        QVERIFY(!mentions(noLengths, u"lengths shown"_s)); // the layout says only "Not to scale."
        QVERIFY(noLengths.contains(u"Not to scale."_s));
        QVERIFY(mentions(noLengths, u"ECU-PN"_s));

        // The notice: the harness's copyright owner, else the Preferences company, else no ©.
        const int year = QDate::currentDate().year();
        QCOMPARE(noticeText(defaultNoticeText(), u"Shop A"_s, 2026),
                 u"CONFIDENTIAL - for review only. \u00a9 2026 Shop A"_s);
        QCOMPARE(noticeText(defaultNoticeText(), QString(), 2026), u"CONFIDENTIAL - for review only."_s);
        QCOMPARE(noticeText(u"Copyright {company} {year}. Do not copy."_s, QString(), 2026), u"Do not copy."_s);
        QCOMPARE(noticeText(u"For {company} only"_s, u" Acme "_s, 2026), u"For Acme only"_s);
        QCOMPARE(noticeText(u"Review copy \u00a9 {company}"_s, QString(), 2026), u"Review copy"_s);
        PdfExportOptions noticed;
        noticed.notice = true;
        noticed.noticeText = defaultNoticeText();
        noticed.companyName = u"Shop B"_s;
        QVERIFY(printed(noticed).second.contains(u"CONFIDENTIAL - for review only. \u00a9 %1 Shop B"_s.arg(year)));
        // The notice takes a strip under the heading only when printed: the drawing moves down.
        auto yOf = [&](const PdfExportOptions &options, const QString &text) {
            RecordingPrinter printer;
            paintSheets(model, printer, PrintContent::BuildPackage, options, nullptr);
            for (const PrintedText &t : printer.pages()[1]) // the schematic
                if (t.text == text)
                    return t.position.y();
            return -1.0;
        };
        const qreal plainY = yOf(PdfExportOptions{}, u"ECU"_s);
        QVERIFY(plainY > 0);
        QVERIFY(yOf(noticed, u"ECU"_s) > plainY);
        PdfExportOptions noticeOff = noticed;
        noticeOff.notice = false;
        QCOMPARE(yOf(noticeOff, u"ECU"_s), plainY);
        Harness owned = h;
        owned.info.copyrightOwner = u"Shop A"_s; // the designer, also at Shop B
        model.reset(owned);
        QVERIFY(printed(noticed).second.contains(u"CONFIDENTIAL - for review only. \u00a9 %1 Shop A"_s.arg(year)));
        model.reset(h);
        noticed.companyName.clear();
        const QStringList anonymous = printed(noticed).second;
        QVERIFY(anonymous.contains(u"CONFIDENTIAL - for review only."_s));
        QVERIFY(!mentions(anonymous, u"\u00a9"_s));
        // R2: nothing printed by default names a company the user did not type.
        for (const QString &text : full)
            QVERIFY2(!text.contains(u"Twisted Builds"_s, Qt::CaseInsensitive) && !text.contains(u"CONFIDENTIAL"_s),
                     qPrintable(text));

        // The dialog: all off by default; the choices go into the options and are remembered.
        ExportOptionsDialog dialog(u"Export"_s, QPageSize::Letter, true);
        QMap<QString, QCheckBox *> boxes;
        for (QCheckBox *box : dialog.findChildren<QCheckBox *>())
            boxes[box->text().section(u' ', 0, 1)] = box;
        for (const QString &key : {u"Hide part"_s, u"Hide &manufacturer"_s, u"Hide &lengths"_s, u"Add a"_s})
            QVERIFY2(boxes.value(key) && !boxes.value(key)->isChecked(), qPrintable(key));
        auto *text = dialog.findChild<QLineEdit *>();
        QVERIFY(text && !text->isEnabled());
        QCOMPARE(text->text(), defaultNoticeText());
        for (const QString &key : {u"Hide part"_s, u"Hide &manufacturer"_s, u"Hide &lengths"_s, u"Add a"_s})
            boxes.value(key)->setChecked(true);
        QVERIFY(text->isEnabled());
        text->setText(u"Review copy, {company}"_s);
        PdfExportOptions chosen;
        dialog.applyTo(chosen);
        QVERIFY(chosen.hidePartNumbers && chosen.hideManufacturers && chosen.hideLengths && chosen.notice);
        QCOMPARE(chosen.noticeText, u"Review copy, {company}"_s);
        dialog.accept();
        PdfExportOptions saved;
        ExportOptionsDialog::applySaved(saved);
        QVERIFY(saved.hidePartNumbers && saved.hideManufacturers && saved.hideLengths && saved.notice);
        QCOMPARE(saved.noticeText, u"Review copy, {company}"_s);
        // The company comes from Preferences, empty out of the box.
        PdfExportOptions prefs;
        ExportOptionsDialog::applyTitleBlockPreferences(prefs);
        QVERIFY(prefs.companyName.isEmpty());
        preferences::setCompanyName(u" Shop B "_s);
        ExportOptionsDialog::applyTitleBlockPreferences(prefs);
        QCOMPARE(prefs.companyName, u"Shop B"_s);
        if (const QString out = qEnvironmentVariable("TBH_SCREENSHOT_DIR"); !out.isEmpty()) {
            dialog.grab().save(out + u"/export-share-safe.png"_s);
            PdfExportOptions review = saved;
            review.layout = review.cutList = review.pinouts = review.bom = false;
            review.noticeText = defaultNoticeText();
            review.companyName = u"Shop B"_s;
            QCOMPARE(exportBuildPackage(model, out + u"/customer-review.pdf"_s, review, nullptr), 1);
            all.hidePartNumbers = all.hideLengths = all.hideManufacturers = true;
            exportBuildPackage(model, out + u"/share-safe-all.pdf"_s, all, nullptr);
        }
        QSettings().clear();
    }

    // Dale (#16 round): "Hide the harness part number", a share-safe box of its own, off by
    // default and off in Customer review: the title block's part number on every sheet goes
    // (its "Part number" label stays, empty); everything else prints as before.
    void hideTheHarnessPartNumber()
    {
        QSettings().clear();
        Harness h = bomSample();
        h.info.partNumber = u"HN-4711"_s;
        HarnessModel model;
        model.reset(h);
        PdfExportOptions all;
        all.bom = true;
        auto printed = [&](const PdfExportOptions &options) {
            RecordingPrinter printer;
            const int n = paintSheets(model, printer, PrintContent::BuildPackage, options, nullptr);
            QStringList texts;
            for (const auto &page : printer.pages())
                for (const PrintedText &t : page)
                    texts << t.text;
            return std::pair{n, texts};
        };
        QVERIFY(!PdfExportOptions{}.hideHarnessPartNumber);
        const auto [count, full] = printed(all);
        QVERIFY(count >= 4);
        QCOMPARE(full.count(u"HN-4711"_s), count); // once per sheet, in the title block
        PdfExportOptions others = all;
        others.hidePartNumbers = others.hideManufacturers = others.hideLengths = true;
        QCOMPARE(printed(others).second.count(u"HN-4711"_s), count); // the other boxes keep it
        PdfExportOptions hidden = all;
        hidden.hideHarnessPartNumber = true;
        const auto [hiddenCount, noNumber] = printed(hidden);
        QCOMPARE(hiddenCount, count);
        QVERIFY(std::none_of(noNumber.begin(), noNumber.end(), [](const QString &t) { return t.contains(u"HN-4711"_s); }));
        QCOMPARE(noNumber.count(u"Part number"_s), full.count(u"Part number"_s)); // labels unchanged
        QVERIFY(noNumber.contains(u"ECU-PN"_s)); // connector part numbers still print
        QCOMPARE(noNumber.size(), full.size() - count);

        // The dialog: its own box, off by default and in Customer review; chosen, it goes into
        // the options, is remembered, and a preset keeps it.
        auto harnessBox = [](ExportOptionsDialog &d) -> QCheckBox * {
            for (QCheckBox *box : d.findChildren<QCheckBox *>())
                if (box->text().remove(u'&').startsWith(u"Hide the harness part number"_s))
                    return box;
            return nullptr;
        };
        ExportOptionsDialog dialog(u"Export"_s, QPageSize::Letter, true);
        QVERIFY(dialog.sizeHint().height() < 600);
        QCheckBox *box = harnessBox(dialog);
        QVERIFY(box && !box->isChecked());
        QVERIFY(dialog.selectPreset(u"Customer review"_s));
        QVERIFY(!box->isChecked());
        PdfExportOptions review;
        dialog.applyTo(review);
        QVERIFY(review.hidePartNumbers && !review.hideHarnessPartNumber);
        box->setChecked(true);
        QVERIFY(dialog.currentPreset().isEmpty()); // no longer Customer review
        PdfExportOptions chosen;
        dialog.applyTo(chosen);
        QVERIFY(chosen.hideHarnessPartNumber);
        QVERIFY(ExportOptionsDialog::choicesOf(chosen).value(u"hideHarnessPartNumber"_s).toBool());
        PdfExportOptions fromPreset;
        ExportOptionsDialog::applyChoices(ExportOptionsDialog::choicesOf(chosen), fromPreset);
        QVERIFY(fromPreset.hideHarnessPartNumber);
        PdfExportOptions oldPreset; // saved before this box: off
        ExportOptionsDialog::applyChoices({{u"hidePartNumbers"_s, true}}, oldPreset);
        QVERIFY(!oldPreset.hideHarnessPartNumber);
        dialog.accept();
        PdfExportOptions saved;
        ExportOptionsDialog::applySaved(saved);
        QVERIFY(saved.hideHarnessPartNumber);
        ExportOptionsDialog again(u"Export"_s, QPageSize::Letter, true);
        QVERIFY(harnessBox(again)->isChecked());
        QSettings().clear();
    }

    // Phase 9 C: presets. Built in: Full build package (the defaults), Customer review (the
    // schematic alone, every share-safe option), Supplier quote (layout and BOM); the
    // user's own are saved, renamed and deleted in the app settings. The drop-down names the
    // preset matching the boxes, else Custom.
    void exportPresets()
    {
        QSettings().clear();
        ExportOptionsDialog dialog(u"Export"_s, QPageSize::Letter, true);
        QVERIFY2(dialog.sizeHint().height() < 600, // fits a 768 px laptop screen
                  qPrintable(QString::number(dialog.sizeHint().height())));
        QComboBox *preset = nullptr;
        for (QComboBox *combo : dialog.findChildren<QComboBox *>())
            if (combo->accessibleName() == u"Preset"_s)
                preset = combo;
        QVERIFY(preset);
        QPushButton *rename = nullptr, *remove = nullptr;
        for (QPushButton *b : dialog.findChildren<QPushButton *>()) {
            if (b->text() == u"&Rename..."_s)
                rename = b;
            if (b->text() == u"Dele&te"_s)
                remove = b;
        }
        QVERIFY(rename && remove);
        QCOMPARE(dialog.currentPreset(), u"Full build package"_s);
        QCOMPARE(preset->currentText(), u"Full build package"_s);
        QVERIFY(!rename->isEnabled() && !remove->isEnabled()); // built-in
        // Every choice in a preset changes the name shown, the title block one too.
        for (QCheckBox *box : dialog.findChildren<QCheckBox *>()) {
            if (!box->isEnabled())
                continue;
            box->click();
            QVERIFY2(preset->currentText() == u"Custom"_s, qPrintable(box->text()));
            box->click();
            QCOMPARE(preset->currentText(), u"Full build package"_s);
        }
        const auto builtIn = ExportOptionsDialog::presets();
        QCOMPARE(builtIn.size(), size_t(3));

        QVERIFY(dialog.selectPreset(u"Customer review"_s));
        PdfExportOptions review;
        dialog.applyTo(review);
        QVERIFY(review.schematic && !review.layout && !review.cutList && !review.pinouts && !review.bom);
        QVERIFY(review.hidePartNumbers && review.hideManufacturers && review.hideLengths && review.notice);
        QCOMPARE(review.noticeText, defaultNoticeText());
        QCOMPARE(preset->currentText(), u"Customer review"_s);
        HarnessModel model;
        model.reset(bomSample());
        RecordingPrinter printer;
        QCOMPARE(paintSheets(model, printer, PrintContent::BuildPackage, review, nullptr), 1);
        QVERIFY(!printer.pageText(0).contains(u"ECU-PN"_s));
        QVERIFY(printer.pageText(0).contains(u"CONFIDENTIAL - for review only."_s));

        QVERIFY(dialog.selectPreset(u"Supplier quote"_s));
        PdfExportOptions quote;
        dialog.applyTo(quote);
        QVERIFY(quote.layout && quote.bom && !quote.schematic && !quote.cutList && !quote.pinouts);
        QVERIFY(!quote.hidePartNumbers && !quote.notice);
        QVERIFY(dialog.selectPreset(u"Full build package"_s));
        PdfExportOptions full;
        dialog.applyTo(full);
        QCOMPARE(ExportOptionsDialog::choicesOf(full), ExportOptionsDialog::choicesOf(PdfExportOptions{}));
        QVERIFY(!dialog.selectPreset(u"Nope"_s));

        // A change of a box: Custom. Saved as the user's own: named, then renamed, deleted.
        QCheckBox *pinouts = nullptr, *layout = nullptr;
        for (QCheckBox *box : dialog.findChildren<QCheckBox *>()) {
            if (box->text().startsWith(u"P&inouts"_s))
                pinouts = box;
            if (box->text().startsWith(u"&Layout"_s))
                layout = box;
        }
        layout->setChecked(false);
        QCOMPARE(dialog.currentPreset(), QString());
        QCOMPARE(preset->currentText(), u"Custom"_s);
        QString error;
        QVERIFY(!dialog.savePresetAs(u" customer REVIEW "_s, &error)); // a built-in name
        QVERIFY(error.contains(u"built-in"_s));
        QVERIFY(!dialog.savePresetAs(u"  "_s, &error));
        QVERIFY(dialog.savePresetAs(u" Ford review "_s, &error));
        QCOMPARE(dialog.currentPreset(), u"Ford review"_s);
        QCOMPARE(preset->currentText(), u"Ford review"_s);
        QVERIFY(rename->isEnabled() && remove->isEnabled());
        QVERIFY(preset->findText(u"Custom"_s) < 0);
        // Remembered for the next dialog, with its choices.
        {
            ExportOptionsDialog next(u"Export"_s, QPageSize::Letter, true);
            QVERIFY(next.selectPreset(u"Ford review"_s));
            PdfExportOptions ford;
            next.applyTo(ford);
            QVERIFY(!ford.layout && ford.schematic && ford.cutList && ford.pinouts);
        }
        QVERIFY(!dialog.renamePreset(u"Customer review"_s, u"Mine"_s, &error)); // built-in
        QVERIFY(!dialog.renamePreset(u"Ford review"_s, u"Supplier Quote"_s, &error)); // taken
        QVERIFY(dialog.renamePreset(u"Ford review"_s, u"Ford"_s, &error));
        QCOMPARE(dialog.currentPreset(), u"Ford"_s);
        pinouts->setChecked(false); // Custom again, Ford stays saved
        QCOMPARE(dialog.currentPreset(), QString());
        QVERIFY(dialog.selectPreset(u"Ford"_s));
        QVERIFY(pinouts->isChecked() && !layout->isChecked());
        QVERIFY(!dialog.deletePreset(u"Supplier quote"_s));
        QVERIFY(dialog.deletePreset(u"Ford"_s));
        QCOMPARE(ExportOptionsDialog::presets().size(), size_t(3));
        QCOMPARE(dialog.currentPreset(), QString()); // the boxes stay as they were
        if (const QString out = qEnvironmentVariable("TBH_SCREENSHOT_DIR"); !out.isEmpty()) {
            dialog.selectPreset(u"Customer review"_s);
            dialog.grab().save(out + u"/export-presets.png"_s);
        }
        QSettings().clear();
    }

    // #12 follow-up (PM): nothing on the cut list is cut short with an ellipsis on Letter: a
    // Note too long for its cell ("Manual length" was "Manual leng…") goes under the table
    // as a numbered note, and the circuit ID column's header is "Circuit" ("Circuit ID" was
    // "Circui…"). Column positions stay as they were.
    void cutListNothingCutOff()
    {
        // The cut list pages' texts of `h` (package, then the cut list alone).
        auto cutPages = [](const Harness &h, PrintContent content) {
            HarnessModel model;
            model.reset(h);
            RecordingPrinter printer;
            const int count = paintSheets(model, printer, content, PdfExportOptions{}, nullptr);
            QStringList cut;
            for (int i = 0; i < count; ++i) {
                const QStringList page = printer.pageText(size_t(i)).split(u'\n');
                if (page.contains(u"Wire Cut List"_s))
                    cut << page;
            }
            return cut;
        };
        // Release build (Windows fonts): whether "Manual length" fits its cell depends on the
        // font, so either it prints whole in its cell, or the cell reads "see note N" and
        // "N. Manual length" prints below. Never cut short.
        const Harness sample = bomSample(); // w4 has a manual length
        for (PrintContent content : {PrintContent::BuildPackage, PrintContent::CutList}) {
            const QStringList cut = cutPages(sample, content);
            QVERIFY(!cut.isEmpty());
            for (const QString &t : cut)
                QVERIFY2(!t.endsWith(u"\u2026"_s), qPrintable(t));
            QVERIFY(cut.contains(u"Circuit"_s));
            QVERIFY(cut.contains(u"Manual length"_s) || (cut.contains(u"see note 1"_s) && cut.contains(u"1. Manual length"_s)));
        }
        // The numbered-note path, forced: w4's status plus a 200-character pin note on its end
        // ECU 3 is too long for the Note cell in any font.
        Harness forced = bomSample();
        QString longNote;
        while (longNote.size() < 200)
            longNote += u"check the seal and the lock "_s;
        longNote = longNote.trimmed();
        forced.connectors[0].pins[2].notes = longNote; // ECU 3, end A of w4
        for (PrintContent content : {PrintContent::BuildPackage, PrintContent::CutList}) {
            const QStringList cut = cutPages(forced, content);
            for (const QString &t : cut)
                QVERIFY2(!t.endsWith(u"\u2026"_s), qPrintable(t));
            QVERIFY(cut.contains(u"see note 1"_s));
            QVERIFY(cut.join(u' ').contains(u"1. Manual length; ECU : 3: "_s + longNote)); // whole, wrapped
        }
        // A one-line cell (or header) a little too wide for its column is drawn smaller, not
        // cut short (release build: "Circ..." in a bold serif). A 14-digit cable label in the
        // pinouts' narrow Cable column (about 52 pt): wider than that at 8 pt in common fonts
        // (digits 4.6 to 5.1 pt: 64 to 71 pt), under it at two thirds (43 to 48 pt).
        Harness cabled = bomSample();
        Cable cable;
        cable.id = u"cab"_s;
        cable.label = u"12345678901234"_s;
        cable.wireIds = {u"w1"_s, u"w4"_s};
        cabled.cables.push_back(cable);
        HarnessModel cabledModel;
        cabledModel.reset(cabled);
        RecordingPrinter printer;
        const int count = paintSheets(cabledModel, printer, PrintContent::BuildPackage, PdfExportOptions{}, nullptr);
        bool found = false;
        for (int i = 0; i < count; ++i) {
            const QStringList page = printer.pageText(size_t(i)).split(u'\n');
            if (!page.contains(u"Connector Pinouts"_s))
                continue;
            for (const QString &t : page)
                QVERIFY2(!t.endsWith(u"\u2026"_s), qPrintable(t));
            found = found || page.contains(cable.label);
        }
        QVERIFY(found);
    }

    // #16 (Phase 12 step 3b): the cut list sheet lists supplied (pre-made) wires in their own
    // "Supplied (pre-made)" table after the wires to cut: part number, supplied length, trim
    // to. Without pre-made wires the sheet is as before (the recording checks that).
    void suppliedWiresPrint()
    {
        Harness h = bomSample();
        h.wires[0].premade = PremadeTag{u"PT-1"_s, u"i1"_s}; // w1: bare at ECU, 1200 supplied
        h.wires[0].crimpB = u""_s;
        h.wires[0].lengthOverrideMm = 1200.0;
        HarnessModel model;
        model.reset(h);
        for (PrintContent content : {PrintContent::BuildPackage, PrintContent::CutList}) {
            RecordingPrinter printer;
            const int count = paintSheets(model, printer, content, PdfExportOptions{}, nullptr);
            QStringList cut;
            for (int i = 0; i < count; ++i) {
                const QStringList page = printer.pageText(size_t(i)).split(u'\n');
                if (page.contains(u"Wire Cut List"_s))
                    cut << page;
            }
            const qsizetype heading = cut.indexOf(u"Supplied (pre-made)"_s);
            QVERIFY(heading > 0);
            QVERIFY(cut.indexOf(u"Trim to"_s) > heading);
            QVERIFY(cut.indexOf(u"PT-1"_s) > heading);
            // Lengths in inches: 1200 mm = 47.24 in, trim to 810 mm = 31.89 in.
            const QStringList after = cut.mid(heading);
            QVERIFY2(std::any_of(after.begin(), after.end(), [](const QString &t) { return t.startsWith(u"47.24"_s); }),
                     qPrintable(after.join(u" | "_s)));
            QVERIFY2(std::any_of(after.begin(), after.end(), [](const QString &t) { return t.startsWith(u"31.89"_s); }),
                     qPrintable(after.join(u" | "_s)));
            for (const QString &t : cut)
                QVERIFY2(!t.endsWith(u"\u2026"_s), qPrintable(t));
            // Share-safe: no lengths here either, nor the part number's column.
            PdfExportOptions safe;
            safe.hideLengths = safe.hidePartNumbers = true;
            RecordingPrinter safePrinter;
            const int safeCount = paintSheets(model, safePrinter, content, safe, nullptr);
            QStringList safeText;
            for (int i = 0; i < safeCount; ++i)
                safeText << safePrinter.pageText(size_t(i)).split(u'\n');
            QVERIFY(safeText.contains(u"Supplied (pre-made)"_s));
            for (const QString &t : std::as_const(safeText))
                QVERIFY2(!t.startsWith(u"47.24"_s) && !t.startsWith(u"31.89"_s) && t != u"Trim to"_s && t != u"Supplied"_s
                             && t != u"PT-1"_s && t != u"Pre-made part"_s,
                         qPrintable(t));
            // Dale: an on/off box in the export options. Off: no Supplied table, the wires to
            // cut as before.
            PdfExportOptions off;
            off.suppliedWires = false;
            RecordingPrinter without;
            const int n = paintSheets(model, without, content, off, nullptr);
            QStringList cutOff;
            for (int i = 0; i < n; ++i) {
                const QStringList page = without.pageText(size_t(i)).split(u'\n');
                if (page.contains(u"Wire Cut List"_s))
                    cutOff << page;
            }
            QVERIFY(!cutOff.isEmpty());
            QVERIFY(!cutOff.contains(u"Supplied (pre-made)"_s));
            QVERIFY(!cutOff.contains(u"PT-1"_s));
            QCOMPARE(cutOff.mid(0, cut.indexOf(u"Supplied (pre-made)"_s)), cut.mid(0, heading));
        }
    }

    // Dale (2026-12-22): "Supplied (pre-made) wires" in the export options, beside the cut
    // list (enabled with it), on by default, remembered, part of presets; presets saved
    // before it print the table (it was always printed).
    void suppliedWiresOption()
    {
        QSettings().clear();
        QCOMPARE(PdfExportOptions{}.suppliedWires, true);
        ExportOptionsDialog dialog(u"Export"_s, QPageSize::Letter, true);
        QCheckBox *cut = nullptr, *supplied = nullptr;
        for (QCheckBox *box : dialog.findChildren<QCheckBox *>()) {
            if (box->text().startsWith(u"&Cut list"_s))
                cut = box;
            if (box->accessibleName() == u"Supplied (pre-made) wires"_s)
                supplied = box;
        }
        QVERIFY(cut && supplied);
        QVERIFY(supplied->isChecked());
        cut->setChecked(false);
        QVERIFY(!supplied->isEnabled());
        cut->setChecked(true);
        QVERIFY(supplied->isEnabled());
        supplied->setChecked(false);
        PdfExportOptions chosen;
        dialog.applyTo(chosen);
        QVERIFY(!chosen.suppliedWires);
        QVERIFY(dialog.currentPreset().isEmpty()); // no built-in preset leaves it out
        dialog.accept();
        PdfExportOptions again;
        ExportOptionsDialog::applySaved(again);
        QVERIFY(!again.suppliedWires);
        QVERIFY(dialog.sizeHint().height() < 600);
        QSettings().clear();
        PdfExportOptions fresh;
        ExportOptionsDialog::applySaved(fresh);
        QVERIFY(fresh.suppliedWires);
        for (const auto &preset : ExportOptionsDialog::presets())
            QCOMPARE(preset.choices.value(u"suppliedWires"_s).toBool(), true);
        PdfExportOptions oldPreset;
        oldPreset.suppliedWires = false;
        ExportOptionsDialog::applyChoices({{u"cutList"_s, true}}, oldPreset);
        QVERIFY(oldPreset.suppliedWires); // a preset from before: printed, as it always was
        ExportOptionsDialog::applyChoices({{u"suppliedWires"_s, false}}, oldPreset);
        QVERIFY(!oldPreset.suppliedWires);
        QSettings().clear();
    }

    // Splice covering (Phase 12, step 3): the cut list sheet lists the pieces to cut for
    // splice coverings in a "Splice coverings" table after the wires (and supplied wires):
    // splice, covering, part, cut length. Without coverings the sheet is as before.
    void spliceCoveringsPrint()
    {
        Harness h = bomSample();
        h.splices[0].covering = SpliceCovering{SpliceCoveringKind::Tape, {}, u"Vinyl tape"_s, 40.0, ShrinkPick::Either};
        HarnessModel model;
        model.reset(h);
        for (PrintContent content : {PrintContent::BuildPackage, PrintContent::CutList}) {
            RecordingPrinter printer;
            const int count = paintSheets(model, printer, content, PdfExportOptions{}, nullptr);
            QStringList cut;
            for (int i = 0; i < count; ++i) {
                const QStringList page = printer.pageText(size_t(i)).split(u'\n');
                if (page.contains(u"Wire Cut List"_s))
                    cut << page;
            }
            const qsizetype heading = cut.indexOf(u"Splice coverings"_s);
            QVERIFY(heading > 0);
            const QStringList after = cut.mid(heading);
            for (const QString &text : {u"Splice"_s, u"Covering"_s, u"Cut length"_s, u"S1"_s, u"Tape"_s, u"Vinyl tape"_s,
                                        u"1.57 in"_s}) // 40 mm
                QVERIFY2(after.contains(text), qPrintable(text + u": "_s + after.join(u" | "_s)));
            for (const QString &t : cut)
                QVERIFY2(!t.endsWith(u"\u2026"_s), qPrintable(t));
        }
    }

    // #16 (Phase 12 step 3c): a pigtail's connector heading on the pinouts says which pre-made
    // part it is ("Pre-made: PT-1"). A share-safe copy with part numbers hidden says only
    // "Pre-made", and its wires stay supplied (not cut). Untagged headings are as before.
    void premadePinoutHeading()
    {
        Harness h = bomSample();
        h.connectors[1].premade = PremadeTag{u"PT-1"_s, u"i1"_s}; // SENSOR
        h.wires[0].premade = PremadeTag{u"PT-1"_s, u"i1"_s};       // w1, crimped at SENSOR
        h.wires[0].crimpB = u"T-2"_s;
        h.wires[0].lengthOverrideMm = 1200.0;
        HarnessModel model;
        model.reset(h);
        auto pages = [&](const PdfExportOptions &options) {
            RecordingPrinter printer;
            const int count = paintSheets(model, printer, PrintContent::BuildPackage, options, nullptr);
            QStringList pinout, cut;
            for (int i = 0; i < count; ++i) {
                const QStringList page = printer.pageText(size_t(i)).split(u'\n');
                if (page.contains(u"Connector Pinouts"_s))
                    pinout << page;
                if (page.contains(u"Wire Cut List"_s))
                    cut << page;
            }
            return std::pair{pinout, cut};
        };
        auto heading = [](const QStringList &texts, const QString &start) { // "<label>" or "<label> — ..."
            for (const QString &t : texts)
                if (t == start || t.startsWith(start + u" \u2014 "_s))
                    return t;
            return QString();
        };
        const auto [pinout, cut] = pages(PdfExportOptions{});
        QVERIFY2(heading(pinout, u"SENSOR"_s).endsWith(u"Pre-made: PT-1"_s), qPrintable(heading(pinout, u"SENSOR"_s)));
        QVERIFY(!heading(pinout, u"ECU"_s).contains(u"Pre-made"_s));
        PdfExportOptions hidden;
        hidden.hidePartNumbers = true;
        const auto [safePinout, safeCut] = pages(hidden);
        QVERIFY2(heading(safePinout, u"SENSOR"_s).endsWith(u"Pre-made"_s), qPrintable(heading(safePinout, u"SENSOR"_s)));
        for (const QString &t : safePinout + safeCut)
            QVERIFY2(!t.contains(u"PT-1"_s) && !t.contains(u"T-2"_s), qPrintable(t));
        QVERIFY(safeCut.contains(u"Supplied (pre-made)"_s)); // still supplied, not cut
    }

    // Hide part numbers clears every part number a harness can hold, also ones no sheet
    // prints today, so a new column cannot give one away.
    void shareSafeClearsEveryPartNumber()
    {
        Harness h;
        Connector c;
        c.id = u"c1"_s;
        c.partNumber = c.backshellPartNumber = c.strainReliefPartNumber = c.bootPartNumber = u"SECRET"_s;
        c.manufacturer = u"Acme"_s;
        Pin p;
        p.id = u"p1"_s;
        p.terminalPartNumber = p.sealPartNumber = p.plugPartNumber = u"SECRET"_s;
        c.pins.push_back(p);
        h.connectors.push_back(c);
        Cable cable;
        cable.partNumber = cable.shieldPartNumber = u"SECRET"_s;
        h.cables.push_back(cable);
        Splice s;
        s.partNumber = u"SECRET"_s;
        h.splices.push_back(s);
        FreeEnd f;
        f.terminalPartNumber = u"SECRET"_s;
        h.freeEnds.push_back(f);
        LayoutAccessory a;
        a.partNumber = u"SECRET"_s;
        h.accessories.push_back(a);
        Wire w;
        w.premade = PremadeTag{u"SECRET"_s, u"i1"_s};
        w.crimpA = w.crimpB = u"SECRET"_s;
        h.wires.push_back(w);

        PdfExportOptions options;
        QVERIFY(shareSafeHarness(h, options) == h); // nothing asked, nothing changed
        options.hidePartNumbers = true;
        const Harness safe = shareSafeHarness(h, options);
        const Connector &sc = safe.connectors[0];
        QCOMPARE((QStringList{sc.partNumber, sc.backshellPartNumber, sc.strainReliefPartNumber, sc.bootPartNumber,
                              sc.pins[0].terminalPartNumber, sc.pins[0].sealPartNumber, sc.pins[0].plugPartNumber,
                              safe.cables[0].partNumber, safe.cables[0].shieldPartNumber, safe.splices[0].partNumber,
                              safe.freeEnds[0].terminalPartNumber, safe.accessories[0].partNumber,
                              safe.wires[0].premade.partNumber})
                     .join(QString()),
                 QString());
        QCOMPARE(safe.wires[0].crimpA, std::optional(QString())); // still crimped
        QCOMPARE(safe.wires[0].crimpB, std::optional(QString()));
        QCOMPARE(sc.manufacturer, u"Acme"_s); // its own choice
    }

    // #12 follow-up (PM, item 5b): long names wrap: in the cut list's Wire, From and To
    // columns and the pinouts' text columns a row grows to two lines or more instead of
    // cutting the name short. On S10 (long connector and circuit names): no cut list or
    // pinout text ends in an ellipsis, in the package and in the cut list printed alone.
    void longNamesWrap()
    {
        QString error;
        const auto s10 = io::readTbhFile(QStringLiteral(TBH_EXAMPLES_DIR "/S10_harness_design.tbh"), &error);
        QVERIFY2(s10, qPrintable(error));
        HarnessModel model;
        model.reset(*s10);
        for (PrintContent content : {PrintContent::BuildPackage, PrintContent::CutList}) {
            RecordingPrinter printer;
            const int count = paintSheets(model, printer, content, PdfExportOptions{}, nullptr);
            int tablePages = 0;
            QStringList names; // every text of the cut list and pinout sheets
            for (int i = 0; i < count; ++i) {
                const QStringList page = printer.pageText(size_t(i)).split(u'\n');
                if (!page.contains(u"Wire Cut List"_s) && !page.contains(u"Connector Pinouts"_s))
                    continue;
                ++tablePages;
                for (const QString &t : page)
                    QVERIFY2(!t.endsWith(u"\u2026"_s), qPrintable(u"sheet %1: %2"_s.arg(i + 1).arg(t)));
                names << page;
                // The rows grow with the wrapped names: texts in one column (same left edge) stay
                // at least 100/1200 in (6 pt) apart, so none is printed over the next.
                std::map<int, std::vector<qreal>> columns;
                for (const PrintedText &t : printer.pages()[size_t(i)])
                    columns[qRound(t.position.x())].push_back(t.position.y());
                for (auto &[x, ys] : columns) {
                    std::sort(ys.begin(), ys.end());
                    for (size_t k = 1; k < ys.size(); ++k)
                        QVERIFY2(ys[k] - ys[k - 1] >= 100,
                                 qPrintable(u"sheet %1, x %2: %3 and %4"_s.arg(i + 1).arg(x).arg(ys[k - 1]).arg(ys[k])));
                }
            }
            QVERIFY(tablePages > 0);
            // A name that was cut short before is printed whole, over two lines.
            const QString joined = names.join(u' ');
            QVERIFY(joined.contains(u"Relay Box 1 Black Connector"_s));          // a From / To end
            QVERIFY(joined.contains(u"5V supply for Fuel/Oil press sensors"_s)); // a wire name
        }
    }

    // Item 5c (#12, PM: (a) on all three): nothing on the printed schematic is cut short.
    // Connector titles use the whole header (the -/count/+ controls are not printed); a
    // title, part number, pin label or circuit text too long even then is drawn smaller (to
    // two thirds) rather than ending in an ellipsis. S10's four "Relay Box N ... Connector"
    // titles were cut short on 24 sheets' boxes.
    void schematicTextNotCutOff()
    {
        QString error;
        const auto s10 = io::readTbhFile(QStringLiteral(TBH_EXAMPLES_DIR "/S10_harness_design.tbh"), &error);
        QVERIFY2(s10, qPrintable(error));
        HarnessModel model;
        model.reset(*s10);
        RecordingPrinter printer;
        const int count = paintSheets(model, printer, PrintContent::BuildPackage, PdfExportOptions{}, nullptr);
        int schematicPages = 0;
        QString all;
        for (int i = 0; i < count; ++i) {
            const QStringList page = printer.pageText(size_t(i)).split(u'\n');
            if (!page.first().startsWith(u"Schematic"_s))
                continue;
            ++schematicPages;
            for (const QString &t : page)
                QVERIFY2(!t.endsWith(u"\u2026"_s), qPrintable(u"sheet %1: %2"_s.arg(i + 1).arg(t)));
            all += page.join(u'\n');
        }
        QCOMPARE(schematicPages, 6); // All Sheets, ECU Connector 1-1, 1-2, 2, 3, 4
        QVERIFY(all.contains(u"Relay Box 4 Green Connector"_s));

        // Longer than even the whole header, part number line, label and circuit cells at
        // full size (measured, Noto Sans: title 305 px / room 270, circuit 280 / 224), so each
        // must be drawn smaller to print whole.
        Harness h = bomSample();
        Connector &ecu = h.connectors[0];
        ecu.label = u"Engine control unit main connector, driver side"_s;
        ecu.partNumber = u"1-1234567-8 with TPA, secondary lock and seal, black, 12 way"_s; // 285 px at 10 px, room 270
        ecu.pins[0].label = u"ABCD12345"_s; // wider than the 54 px label cell
        ecu.pins[0].circuitText = u"Throttle position sensor 2 signal return to ECU ground"_s;
        HarnessModel longModel;
        longModel.reset(h);
        RecordingPrinter longPrinter;
        PdfExportOptions options;
        options.layout = false;
        options.cutList = options.pinouts = false;
        QCOMPARE(paintSheets(longModel, longPrinter, PrintContent::BuildPackage, options, nullptr), 1);
        const QStringList page = longPrinter.pageText(0).split(u'\n');
        for (const QString &t : page)
            QVERIFY2(!t.endsWith(u"\u2026"_s), qPrintable(t));
        for (const QString &whole : {ecu.label, ecu.partNumber, ecu.pins[0].label, ecu.pins[0].circuitText})
            QVERIFY2(page.contains(whole), qPrintable(whole));
    }

    // Phase 11 item 5 (#12, blessedbiped: connector notes and pin-table notes "don't have a
    // home yet"): a connector's Notes print under its pinout table; pin notes in a Notes
    // column of that pinout table (only tables with a note get the column) and in the cut
    // list's Note column (and the cut list CSV), with the pin they belong to. A note too
    // long for its cell prints in full below the table ("see note 1"), never cut off.
    void connectorAndPinNotesPrint()
    {
        HarnessModel model;
        Harness h = bomSample();
        h.connectors[0].notes = u"Notes for J1 assembly."_s; // ECU
        h.connectors[0].pins[0].notes = u"don't forget me"_s; // ECU 1, wire w1
        const QString longNote = u"Crimp with the red die, check the pull force against the chart, then fit the "
                                 u"seal before the wedgelock goes in"_s;
        h.connectors[1].pins[1].notes = longNote; // SENSOR 2, wire w4
        model.reset(h);
        RecordingPrinter printer;
        const int count = paintSheets(model, printer, PrintContent::BuildPackage, PdfExportOptions{}, nullptr);
        QStringList pinout, cut;
        std::vector<PrintedText> pinoutTexts;
        for (int i = 0; i < count; ++i) {
            const QStringList page = printer.pageText(size_t(i)).split(u'\n');
            if (page.contains(u"Connector Pinouts"_s) || page.contains(u"Connector Pinouts (continued)"_s)) {
                pinout << page;
                if (pinoutTexts.empty())
                    pinoutTexts = printer.pages()[size_t(i)];
            }
            if (page.contains(u"Wire Cut List"_s))
                cut << page;
        }
        QVERIFY(!pinout.isEmpty() && !cut.isEmpty());
        // Pinouts: the ECU and SENSOR tables have a Notes column, LAMP's has not.
        QCOMPARE(pinout.count(u"Notes"_s), 2);
        QVERIFY(pinout.contains(u"don't forget me"_s));
        QVERIFY(pinout.contains(u"Notes for J1 assembly."_s));
        QVERIFY(!pinout.contains(longNote));           // too long for its cell...
        QVERIFY(pinout.contains(u"see note 1"_s));     // ...so a reference there
        QVERIFY(pinout.join(u' ').contains(u"1. "_s + longNote)); // and in full below (wrapped)
        // The connector's notes sit under its table: below its rows, above the next table.
        auto yOf = [&](const QString &text) {
            for (const PrintedText &t : pinoutTexts)
                if (t.text == text)
                    return t.position.y();
            return -1.0;
        };
        QVERIFY(yOf(u"Notes for J1 assembly."_s) > yOf(u"don't forget me"_s));
        QVERIFY(yOf(u"SENSOR"_s) < 0 || yOf(u"Notes for J1 assembly."_s) < yOf(u"SENSOR"_s));
        // Cut list: the pin's note in the Note column, with its end; in full somewhere.
        const QString cutText = cut.join(u' ');
        QVERIFY(cutText.contains(u"ECU : 1: don't forget me"_s));
        QVERIFY(cutText.contains(u"SENSOR : 2: "_s + longNote));
        // Nothing about the notes is cut short with an ellipsis.
        for (const QString &t : pinout + cut)
            QVERIFY2(!(t.endsWith(u"\u2026"_s) && (t.contains(u"Crimp"_s) || t.contains(u"forget"_s))), qPrintable(t));
        // The cut list CSV's Note column.
        const auto csv = bom::sectionRows(bom::buildBom(h, model.library()), bom::CsvSection::CutList, h.info.units);
        const qsizetype note = csv.front().indexOf(u"Note"_s);
        QVERIFY(note >= 0);
        bool found = false;
        for (const QStringList &row : csv)
            found = found || row.value(note).contains(u"ECU : 1: don't forget me"_s);
        QVERIFY(found);
        if (const QString out = qEnvironmentVariable("TBH_SCREENSHOT_DIR"); !out.isEmpty())
            QVERIFY(exportBuildPackage(model, out + u"/pin-notes.pdf"_s, PdfExportOptions{}, nullptr) > 0);
    }

    // A part used in many places lists all of them on the printed BOM, on more lines, instead of
    // ending in "...".
    void bomSheetWrapsLongUsedAt()
    {
        HarnessModel model;
        Harness h = bomSample();
        QStringList places;
        for (int i = 1; i <= 15; ++i) {
            Connector c = connector(u"x%1"_s.arg(i), 1);
            c.label = u"SENSOR%1"_s.arg(i);
            c.pins[0].terminalPartNumber = u"TERM-MANY"_s;
            Wire w = wire(u"xw%1"_s.arg(i), PinRef{c.id, c.pins[0].id}, SpliceRef{u"sp"_s});
            h.connectors.push_back(c);
            h.wires.push_back(w);
            places << c.label;
        }
        model.reset(h);
        PdfExportOptions options;
        options.bom = true;
        RecordingPrinter printer;
        const int count = paintSheets(model, printer, PrintContent::BuildPackage, options, nullptr);
        QString bom;
        for (int i = 0; i < count; ++i)
            if (const QString page = printer.pageText(size_t(i)); page.contains(u"Bill of Materials"_s))
                bom += page + u'\n';
        QVERIFY(bom.contains(u"TERM-MANY"_s));
        QVERIFY2(!bom.contains(u'\u2026'), qPrintable(bom));
        for (const QString &place : std::as_const(places))
            QVERIFY2(bom.contains(place + u" :"_s), qPrintable(place));
    }

    // BOM balloons step 3: numbered balloons at the parts on the layout sheet, only with the
    // BOM; numbers as the BOM's Item column; placed clear of each other and of the drawing.
    void bomBalloonsOnTheLayout()
    {
        using balloons::Balloon;
        using balloons::Target;
        // Placement (D10-2-5): three targets close together and an obstacle up-right of the
        // first: every circle clear of the others, of the targets and of the obstacle, inside
        // the bounds, its leader ending on its target's edge.
        const qreal r = balloons::kRadius;
        const std::vector<Target> targets{{1, QRectF(1000, 1000, 400, 200)},
                                          {2, QRectF(1450, 1000, 400, 200)},
                                          {3, QRectF(1200, 1250, 0, 0)}}; // a spot on a segment
        const std::vector<QRectF> obstacles{QRectF(1400, 600, 300, 300)};
        const QRectF bounds(0, 0, 4000, 3000);
        const std::vector<Balloon> placed = balloons::placeBalloons(targets, obstacles, bounds);
        QCOMPARE(placed.size(), size_t(3));
        auto circle = [r](const Balloon &b) { return QRectF(b.center - QPointF(r, r), QSizeF(2 * r, 2 * r)); };
        for (size_t i = 0; i < placed.size(); ++i) {
            QCOMPARE(placed[i].number, targets[i].number);
            QVERIFY(bounds.contains(circle(placed[i])));
            QVERIFY(!circle(placed[i]).intersects(obstacles[0]));
            for (const Target &t : targets)
                QVERIFY(!circle(placed[i]).intersects(t.box) || t.box.isEmpty());
            for (size_t j = i + 1; j < placed.size(); ++j)
                QVERIFY(!circle(placed[i]).intersects(circle(placed[j])));
            const QRectF box = targets[i].box.adjusted(-0.01, -0.01, 0.01, 0.01);
            QVERIFY(box.contains(placed[i].anchor)); // on (the edge of) its target
        }
        // Nothing in the way: up-right of the item.
        const auto alone = balloons::placeBalloons({{7, QRectF(1000, 1000, 400, 200)}}, {}, bounds);
        QVERIFY(alone[0].center.x() > 1400 && alone[0].center.y() < 1000);

        // On the printed layout: the balloons' numbers are the only new text, and they are
        // the BOM items of the things placed in bomSample's layout: ECU 1, SENSOR 2 (LAMP is
        // not placed: none), the ring terminal 3, the splice 9, PET 12 on seg1 and 12 on
        // seg2, shrink 13, the unknown sleeving 14 (tst_bom itemNumbersAndPlaces).
        HarnessModel model;
        model.reset(bomSample());
        auto layoutPage = [&](bool bom, bool withBalloons) {
            PdfExportOptions options;
            options.bom = bom;
            options.balloons = withBalloons;
            RecordingPrinter printer;
            paintSheets(model, printer, PrintContent::BuildPackage, options, nullptr);
            return printer.pageText(0).split(u'\n');
        };
        const QStringList plain = layoutPage(true, false);
        QStringList added = layoutPage(true, true);
        for (const QString &t : plain)
            QVERIFY2(added.removeOne(t), qPrintable(t));
        added.sort();
        // All of bomSample's nodes sit at one point, so the two 12s share a balloon.
        QStringList expected{u"1"_s, u"12"_s, u"13"_s, u"14"_s, u"2"_s, u"3"_s, u"9"_s};
        QCOMPARE(added, expected);
        // Only with the BOM: ticked without it, nothing changes.
        QCOMPARE(layoutPage(false, true), layoutPage(false, false));

        // On the real scene: every balloon clear of the drawing's boxes and of each other.
        // bomSample's nodes all sit at one point: placed as in its sketch (SampleHarness.h).
        Harness spread = bomSample();
        const std::map<QString, QPointF> at{{u"n1"_s, {0, 0}},     {u"n2"_s, {300, 0}},  {u"n3"_s, {750, 0}},
                                            {u"n4"_s, {300, 150}}, {u"n5"_s, {300, 300}}};
        for (LayoutNode &n : spread.layoutNodes)
            n.position = at.at(n.id);
        model.reset(spread);
        SelectionModel selection(&model);
        LayoutScene scene(&model, &selection);
        const QRectF items = scene.itemsBoundingRect();
        const QRectF area(0, 0, 12000, 8000);
        const QTransform toPage = balloons::renderTransform(items, area);
        const bom::Bom built = bom::buildBom(model.harness(), model.library());
        const balloons::Layout found = balloons::layoutTargets(scene, built, toPage);
        QCOMPARE(found.targets.size(), size_t(8));
        const std::vector<Balloon> onLayout = balloons::placeBalloons(found.targets, found.obstacles, area);
        for (size_t i = 0; i < onLayout.size(); ++i) {
            for (const QRectF &o : found.obstacles)
                QVERIFY2(!circle(onLayout[i]).intersects(o), qPrintable(QString::number(onLayout[i].number)));
            for (size_t j = i + 1; j < onLayout.size(); ++j)
                QVERIFY(!circle(onLayout[i]).intersects(circle(onLayout[j])));
        }

        if (const QString out = qEnvironmentVariable("TBH_SCREENSHOT_DIR"); !out.isEmpty()) {
            HarnessModel shown;
            Harness h = bomSample();
            if (const QString input = qEnvironmentVariable("TBH_PDF_INPUT"); !input.isEmpty())
                h = *io::readTbhFile(input, nullptr);
            shown.reset(h);
            PdfExportOptions options;
            options.bom = options.balloons = true;
            QVERIFY(exportBuildPackage(shown, out + u"/balloons.pdf"_s, options, nullptr) > 0);
        }
    }

    // #12 step 2: Bill of materials sheets after the pinouts, only when ticked; the other
    // sheets do not change.
    void bomSheetsWhenTicked()
    {
        QSettings().clear();
        HarnessModel model;
        model.reset(bomSample());
        RecordingPrinter off;
        QCOMPARE(paintSheets(model, off, PrintContent::BuildPackage, PdfExportOptions{}, nullptr), 4);
        PdfExportOptions options;
        options.bom = true;
        RecordingPrinter on;
        // Layout, schematic, cut list, pinouts, BOM (bomSample's BOM fits one sheet).
        QCOMPARE(paintSheets(model, on, PrintContent::BuildPackage, options, nullptr), 5);
        // The first four sheets are the same, but for the sheet count in the title block.
        for (size_t p = 0; p < 4; ++p) {
            QString a = off.pageText(p), b = on.pageText(p);
            a.replace(u"of 4"_s, u"of N"_s);
            b.replace(u"of 5"_s, u"of N"_s);
            QCOMPARE(b, a);
        }
        const QStringList bomPage = on.pageText(4).split(u'\n');
        QVERIFY(bomPage.contains(u"Bill of Materials"_s));
        // Every section with lines, each with its header; every part line by part number and
        // quantity (from the same BOM the BOM tab shows).
        const bom::Bom built = bom::buildBom(model.harness(), model.library());
        for (bom::CsvSection section : {bom::CsvSection::Parts, bom::CsvSection::Wires, bom::CsvSection::Cables,
                                        bom::CsvSection::Sleeving, bom::CsvSection::Extras}) {
            const auto rows = bom::sectionRows(built, section, model.harness().info.units);
            QCOMPARE(bomPage.contains(bom::bomSectionTitle(section)), rows.size() > 1);
            if (rows.size() > 1)
                QVERIFY2(bomPage.contains(rows.front().front()), qPrintable(rows.front().front()));
        }
        QVERIFY(!built.parts.empty());
        for (const bom::PartLine &line : built.parts) {
            if (!line.partNumber.isEmpty())
                QVERIFY2(bomPage.contains(line.partNumber), qPrintable(line.partNumber));
        }
        QVERIFY(!bomPage.contains(bom::bomSectionTitle(bom::CsvSection::CutList))); // printed on its own
        // The cut list alone never gets them.
        RecordingPrinter cut;
        QCOMPARE(paintSheets(model, cut, PrintContent::CutList, options, nullptr), 1);

        // The dialog's check box sets it and remembers it.
        ExportOptionsDialog dialog(u"Export"_s, QPageSize::Letter, true);
        QCheckBox *bomBox = nullptr;
        for (QCheckBox *box : dialog.findChildren<QCheckBox *>()) {
            if (box->text().contains(u"Bill of materials"_s))
                bomBox = box;
        }
        QVERIFY(bomBox && !bomBox->isChecked());
        bomBox->setChecked(true);
        PdfExportOptions chosen;
        dialog.applyTo(chosen);
        QVERIFY(chosen.bom);
        dialog.accept();
        PdfExportOptions saved;
        ExportOptionsDialog::applySaved(saved);
        QVERIFY(saved.bom);
        if (const QString out = qEnvironmentVariable("TBH_SCREENSHOT_DIR"); !out.isEmpty()) {
            QVERIFY(exportBuildPackage(model, out + u"/bom-sheet.pdf"_s, options, nullptr) == 5);
        }
        QSettings().clear();
    }

    // #12 step 3: flag notes print as numbered squares on the layout sheet (without their
    // text) and are listed by number in the Notes box after the description; the Flag notes
    // option leaves both out.
    void flagNotesPrint()
    {
        QSettings().clear();
        HarnessModel model;
        Harness h = bomSample();
        h.info.description = u"General notes."_s;
        for (const auto &[id, text, x] : {std::tuple{u"f1"_s, u"Tape here"_s, 0.0}, std::tuple{u"p"_s, u"Plain note"_s, 100.0},
                                          std::tuple{u"f2"_s, u"Heat shrink over splice"_s, 200.0}}) {
            Note n;
            n.id = id;
            n.canvas = NoteCanvas::Layout;
            n.text = text;
            n.position = QPointF(x, -150);
            n.flag = id != u"p"_s;
            h.notes.push_back(n);
        }
        model.reset(h);
        RecordingPrinter printer;
        QCOMPARE(paintSheets(model, printer, PrintContent::BuildPackage, PdfExportOptions{}, nullptr), 4);
        const auto &layout = printer.pages().front();
        auto all = [&](const QString &text) {
            std::vector<QPointF> at;
            for (const PrintedText &t : layout)
                if (t.text == text)
                    at.push_back(t.position);
            return at;
        };
        // The text once each (in the box), the plain note on the drawing as before.
        QCOMPARE(all(u"Tape here"_s).size(), size_t(1));
        QCOMPARE(all(u"Heat shrink over splice"_s).size(), size_t(1));
        QCOMPARE(all(u"Plain note"_s).size(), size_t(1));
        const QPointF notesHeading = all(u"Notes"_s).at(0);
        const QPointF description = all(u"General notes."_s).at(0);
        const QPointF first = all(u"Tape here"_s).at(0);
        const QPointF second = all(u"Heat shrink over splice"_s).at(0);
        QVERIFY(notesHeading.y() < description.y() && description.y() < first.y() && first.y() < second.y());
        QVERIFY(all(u"Plain note"_s).at(0).y() < notesHeading.y()); // on the drawing, above the box
        // Numbers: each twice, once on the drawing (above the box) and once in the box.
        for (const QString number : {u"1"_s, u"2"_s}) {
            const std::vector<QPointF> at = all(number);
            QVERIFY2(std::count_if(at.begin(), at.end(), [&](const QPointF &p) { return p.y() > notesHeading.y(); }) == 1,
                     qPrintable(number));
            QVERIFY2(std::count_if(at.begin(), at.end(), [&](const QPointF &p) { return p.y() < notesHeading.y(); }) >= 1,
                     qPrintable(number));
        }
        // In the box each number sits left of its text, on its line.
        for (const auto &[number, text] : {std::pair{u"1"_s, first}, std::pair{u"2"_s, second}}) {
            const std::vector<QPointF> at = all(number);
            QVERIFY(std::any_of(at.begin(), at.end(), [&](const QPointF &p) {
                return p.x() < text.x() && std::abs(p.y() - text.y()) < pt(6);
            }));
        }

        // Without flag notes: no list, no symbols (the plain note stays); description stays.
        PdfExportOptions noFlags;
        noFlags.flagNotes = false;
        RecordingPrinter without;
        paintSheets(model, without, PrintContent::BuildPackage, noFlags, nullptr);
        const QStringList page = without.pageText(0).split(u'\n');
        QVERIFY(!page.contains(u"Tape here"_s));
        QVERIFY(!page.contains(u"1"_s) && !page.contains(u"2"_s)); // no symbols either
        QVERIFY(page.contains(u"Plain note"_s));
        QVERIFY(page.contains(u"General notes."_s));
        // Flag notes alone (no description ticked) still get the box.
        PdfExportOptions flagsOnly;
        flagsOnly.description = false;
        RecordingPrinter only;
        paintSheets(model, only, PrintContent::BuildPackage, flagsOnly, nullptr);
        const QStringList onlyPage = only.pageText(0).split(u'\n');
        QVERIFY(onlyPage.contains(u"Notes"_s) && onlyPage.contains(u"Tape here"_s));
        QCOMPARE(onlyPage.count(u"General notes."_s), 0); // description off: neither title block nor box
        QCOMPARE(printer.pageText(0).split(u'\n').count(u"General notes."_s), 1); // with it: the box (Phase 11: not the title block)
        // The dialog's check box.
        ExportOptionsDialog dialog(u"Export"_s, QPageSize::Letter, true);
        QCheckBox *flags = nullptr;
        for (QCheckBox *box : dialog.findChildren<QCheckBox *>())
            if (box->text().contains(u"Flag notes"_s))
                flags = box;
        QVERIFY(flags && flags->isChecked());
        flags->setChecked(false);
        dialog.accept();
        PdfExportOptions saved;
        ExportOptionsDialog::applySaved(saved);
        QVERIFY(!saved.flagNotes);
        if (const QString out = qEnvironmentVariable("TBH_SCREENSHOT_DIR"); !out.isEmpty()) {
            QVERIFY(exportBuildPackage(model, out + u"/flag-notes.pdf"_s, PdfExportOptions{}, nullptr) > 0);
            ExportOptionsDialog shown(u"Export Build Package"_s, QPageSize::Letter, true);
            shown.show();
            QTest::qWait(30);
            shown.grab().save(out + u"/export-options.png"_s);
        }
        QSettings().clear();
    }

    // #12 step 4: the company logo and text from Preferences print in a row at the top of
    // every sheet's title block: the logo scaled into it keeping its shape, up to 3 lines of
    // text beside it. Nothing set: no row (the defaults test checks the sheets are unchanged).
    void titleBlockLogoAndText()
    {
        QSettings().clear();
        HarnessModel model;
        model.reset(bomSample());
        PdfExportOptions plain;
        RecordingPrinter before;
        QCOMPARE(paintSheets(model, before, PrintContent::BuildPackage, plain, nullptr), 4);
        QVERIFY(before.images().front().empty());

        QImage logo(200, 100, QImage::Format_RGB32); // 2:1
        logo.fill(Qt::red);
        PdfExportOptions options;
        options.logo = logo;
        options.companyText = u"Twisted Builds LLC\n\n123 Main St\nProprietary\nA fourth line"_s;
        RecordingPrinter printer;
        QCOMPARE(paintSheets(model, printer, PrintContent::BuildPackage, options, nullptr), 4);
        auto captionY = [](const std::vector<PrintedText> &page) {
            for (const PrintedText &t : page)
                if (t.text == u"Harness"_s)
                    return t.position.y();
            return -1.0;
        };
        for (size_t p = 0; p < 4; ++p) {
            const QStringList text = printer.pageText(p).split(u'\n');
            // The first 3 non-empty lines, not the fourth.
            QVERIFY(text.contains(u"Twisted Builds LLC"_s) && text.contains(u"123 Main St"_s)
                    && text.contains(u"Proprietary"_s));
            QVERIFY(!text.contains(u"A fourth line"_s));
            // The block grows up by the row: the fields below it stay where they were.
            QVERIFY(std::abs(captionY(before.pages()[p]) - captionY(printer.pages()[p])) < 1);
            // The logo: one image per sheet, 2:1, fitted to the row (30 pt inside its padding),
            // left of the text, above the "Harness" caption.
            QCOMPARE(printer.images()[p].size(), size_t(1));
            const QRectF image = printer.images()[p].front();
            QVERIFY2(std::abs(image.height() - pt(30)) < 1, qPrintable(QString::number(image.height())));
            QVERIFY(std::abs(image.width() - 2 * image.height()) < 1);
            QVERIFY(image.bottom() < captionY(printer.pages()[p]));
            for (const PrintedText &t : printer.pages()[p])
                if (t.text == u"Twisted Builds LLC"_s)
                    QVERIFY(t.position.x() > image.right());
        }
        // Text only, or a logo only, still gets the row.
        PdfExportOptions textOnly;
        textOnly.companyText = u"Twisted Builds LLC"_s;
        RecordingPrinter t;
        paintSheets(model, t, PrintContent::CutList, textOnly, nullptr);
        QVERIFY(t.pageText(0).contains(u"Twisted Builds LLC"_s));
        QVERIFY(t.images().front().empty());

        // From Preferences: the file is read; a missing file is skipped.
        QTemporaryDir dir;
        const QString file = dir.filePath(u"logo.png"_s);
        QVERIFY(logo.save(file));
        preferences::setTitleBlockLogoPath(file);
        preferences::setTitleBlockText(u"Twisted Builds LLC"_s);
        PdfExportOptions fromPrefs;
        ExportOptionsDialog::applyTitleBlockPreferences(fromPrefs);
        QCOMPARE(fromPrefs.logo.size(), QSize(200, 100));
        QCOMPARE(fromPrefs.companyText, u"Twisted Builds LLC"_s);
        preferences::setTitleBlockLogoPath(dir.filePath(u"gone.png"_s));
        ExportOptionsDialog::applyTitleBlockPreferences(fromPrefs);
        QVERIFY(fromPrefs.logo.isNull());

        // The Preferences dialog edits both.
        PreferencesDialog prefs;
        for (QLineEdit *edit : prefs.findChildren<QLineEdit *>())
            if (edit->accessibleName() == u"Title block logo file"_s)
                edit->setText(file);
        auto *text = prefs.findChild<QPlainTextEdit *>();
        QVERIFY(text);
        QCOMPARE(text->toPlainText(), u"Twisted Builds LLC"_s);
        text->setPlainText(u"Other Co\nLine 2"_s);
        prefs.accept();
        QCOMPARE(preferences::titleBlockLogoPath(), file);
        QCOMPARE(preferences::titleBlockText(), u"Other Co\nLine 2"_s);
        if (const QString out = qEnvironmentVariable("TBH_SCREENSHOT_DIR"); !out.isEmpty()) {
            QImage sample(300, 120, QImage::Format_RGB32);
            sample.fill(QColor(0x20, 0x40, 0x80));
            QPainter painter(&sample);
            painter.setPen(Qt::white);
            painter.setFont(QFont(QString(), 40, QFont::Bold));
            painter.drawText(sample.rect(), Qt::AlignCenter, u"LOGO"_s);
            painter.end();
            PdfExportOptions shown = options;
            shown.logo = sample;
            QVERIFY(exportBuildPackage(model, out + u"/title-logo.pdf"_s, shown, nullptr) > 0);
            prefs.show();
            QTest::qWait(30);
            prefs.grab().save(out + u"/preferences-printing.png"_s);
        }
        QSettings().clear();
    }

    // The schematic's on-screen controls (the pin-count "− N +" box and the collapse arrow on
    // each connector header) are not printed.
    void printedSchematicHasNoEditControls()
    {
        HarnessModel model;
        model.reset(bomSample());
        RecordingPrinter printer;
        QCOMPARE(paintSheets(model, printer, PrintContent::BuildPackage, PdfExportOptions{}, nullptr), 4);
        QStringList schematic;
        for (const PrintedText &t : printer.pages()[1])
            schematic << t.text;
        QVERIFY(schematic.contains(u"Schematic"_s));
        QVERIFY(schematic.contains(u"ECU"_s));
        QVERIFY2(!schematic.contains(u"\u2212"_s), qPrintable(schematic.join(u'|'))); // the "−" button
        QVERIFY2(!schematic.contains(u"+"_s), qPrintable(schematic.join(u'|')));
        // The collapse arrow is a shape, not text: count dark pixels where it is drawn (the
        // header's top-left, ConnectorItem::collapseRect()) with the controls on and off.
        SelectionModel selection(&model);
        SchematicScene scene(&model, &selection);
        scene.setPalette(lightThemePalette());
        ConnectorItem *item = scene.connectorItem(model.harness().connectors[0].id);
        QVERIFY(item);
        auto darkPixels = [&](bool shown) {
            scene.setEditControlsShown(shown);
            QImage image(72, 72, QImage::Format_RGB32);
            image.fill(Qt::white);
            QPainter painter(&image);
            scene.render(&painter, QRectF(image.rect()), item->mapRectToScene(QRectF(4, 6, 18, 18)));
            painter.end();
            int dark = 0;
            for (int y = 0; y < image.height(); ++y)
                for (int x = 0; x < image.width(); ++x)
                    dark += QColor(image.pixel(x, y)).lightness() < 100 ? 1 : 0;
            return dark;
        };
        QVERIFY(scene.editControlsShown()); // on screen: shown
        QVERIFY2(darkPixels(true) > 100, qPrintable(QString::number(darkPixels(true))));
        QCOMPARE(darkPixels(false), 0);
    }

    // A connector collapsed or limited to N rows on screen still prints every pin: a build
    // document must not quietly leave pins out. Items below it move down to make room.
    void printedConnectorsShowEveryPin()
    {
        Harness h = bomSample();
        // ECU (5 pins) collapsed at the top, SENSOR just under it (clear of the collapsed
        // ECU, 52 tall, but not of the full one, 152), limited to 1 row of 2; LAMP to the
        // right; the splice and ring terminal far below.
        const QString ecu = h.connectors[0].id, sensor = h.connectors[1].id;
        h.schematic.placements[ecu] = SchematicPlacement{QPointF(0, 0), false, 0, {}};
        h.schematic.placements[sensor] = SchematicPlacement{QPointF(0, 80), false, 0, {}};
        h.schematic.placements[h.connectors[2].id] = SchematicPlacement{QPointF(400, 0), false, 0, {}};
        h.schematic.placements[h.splices[0].id] = SchematicPlacement{QPointF(400, 600), false, 0, {}};
        // The ring terminal beside SENSOR (below the ECU's saved bottom, above SENSOR's): it
        // moves for the ECU only. A schematic note far below moves for both.
        h.schematic.placements[h.freeEnds[0].id] = SchematicPlacement{QPointF(450, 100), false, 0, {}};
        Note note;
        note.id = u"n-print"_s;
        note.canvas = NoteCanvas::Schematic;
        note.text = u"Route along the frame rail"_s;
        note.position = QPointF(0, 800);
        h.notes.push_back(note);
        h.schematic.placements[ecu].collapsed = true;
        h.schematic.placements[sensor].maxVisibleRows = 1;
        HarnessModel model;
        model.reset(h);
        RecordingPrinter printer;
        paintSheets(model, printer, PrintContent::BuildPackage, PdfExportOptions{}, nullptr);
        const QStringList printed = printer.pageText(1).split(u'\n');
        // Every pin label of the ECU and the SENSOR, and the plug row.
        auto count = [&](const QString &text) { return int(printed.count(text)); };
        QVERIFY2(printed.contains(u"(plug)"_s), qPrintable(printed.join(u'|'))); // ECU pin 5's row
        QVERIFY2(count(u"5"_s) >= 1 && count(u"4"_s) >= 1 && count(u"3"_s) >= 1, qPrintable(printed.join(u'|')));
        QVERIFY2(count(u"2"_s) >= 2, qPrintable(printed.join(u'|'))); // ECU 2 and SENSOR 2

        // The screen and the file are unchanged: still collapsed / limited there.
        SelectionModel selection(&model);
        SchematicScene screen(&model, &selection);
        QVERIFY(screen.connectorItem(ecu)->isCollapsed());
        QVERIFY(model.harness().schematic.placements.at(ecu).collapsed);
        QCOMPARE(model.harness().schematic.placements.at(sensor).maxVisibleRows, 1);

        // Expanded for print, nothing overlaps: no two items' boxes intersect on the sheet.
        screen.setAllPinsShown(true);
        QVERIFY(!screen.connectorItem(ecu)->isCollapsed());
        QList<QGraphicsItem *> boxes;
        for (const Connector &c : model.harness().connectors)
            boxes << screen.connectorItem(c.id);
        for (const Splice &s : model.harness().splices)
            boxes << screen.spliceItem(s.id);
        for (int i = 0; i < boxes.size(); ++i)
            for (int j = i + 1; j < boxes.size(); ++j)
                QVERIFY2(!boxes[i]->sceneBoundingRect().intersects(boxes[j]->sceneBoundingRect()),
                         qPrintable(u"%1 / %2"_s.arg(i).arg(j)));
        // SENSOR moved down by the ECU's growth (100); LAMP, beside it, did not move.
        QCOMPARE(screen.connectorItem(sensor)->pos(), QPointF(0, 180));
        QCOMPARE(screen.connectorItem(h.connectors[2].id)->pos(), QPointF(400, 0));
        QCOMPARE(screen.spliceItem(h.splices[0].id)->pos().y(), 600 + 100 + 20.0); // below both
        QCOMPARE(screen.freeEndItem(h.freeEnds[0].id)->pos(), QPointF(450, 200));
        QCOMPARE(screen.noteItem(u"n-print"_s)->pos(), QPointF(0, 920));
        screen.setAllPinsShown(false); // back as saved, also positions
        QVERIFY(screen.connectorItem(ecu)->isCollapsed());
        QCOMPARE(screen.connectorItem(sensor)->pos(), QPointF(0, 80));
        QCOMPARE(screen.noteItem(u"n-print"_s)->pos(), QPointF(0, 800));
        QCOMPARE(screen.freeEndItem(h.freeEnds[0].id)->pos(), QPointF(450, 100));
        if (const QString out = qEnvironmentVariable("TBH_SCREENSHOT_DIR"); !out.isEmpty()) {
            PdfExportOptions only;
            only.layout = only.cutList = only.pinouts = false;
            exportBuildPackage(model, out + u"/collapsed-prints-all-pins.pdf"_s, only, nullptr);
        }
    }

    // Phase 9 E: the current sheet alone (layout, or one schematic sheet) prints exactly as
    // that sheet does in the full package, but for the sheet count, and nothing else comes
    // out; share-safe options still apply.
    void currentSheetOnly()
    {
        Harness h = bomSample();
        h.connectors[0].manufacturer = u"Acme Connectors"_s;
        h.schematic.sheets.push_back(SchematicSheet{u"sheet-2"_s, u"Dash"_s});
        h.schematic.placements[h.connectors[2].id].sheetId = u"sheet-2"_s; // LAMP on Dash
        HarnessModel model;
        model.reset(h);
        RecordingPrinter full;
        // Layout, Schematic - All Sheets, Schematic - Sheet 1, Schematic - Dash, cut list, pinouts.
        const int fullCount = paintSheets(model, full, PrintContent::BuildPackage, PdfExportOptions{}, nullptr);
        QCOMPARE(fullCount, 6);
        auto pageWith = [&](const QString &title) {
            for (size_t p = 0; p < full.pages().size(); ++p)
                if (full.pageText(p).split(u'\n').contains(title))
                    return full.pageText(p);
            return QString();
        };
        auto sameButCount = [](QString one, QString package, int fullCount) {
            one.replace(QRegularExpression(u"\\d+ of 1\\b"_s), u"n of N"_s);
            package.replace(QRegularExpression(u"\\d+ of %1\\b"_s.arg(fullCount)), u"n of N"_s);
            return std::pair{one, package};
        };

        PdfExportOptions layoutOnly;
        layoutOnly.only = PdfExportOptions::Only::Layout;
        RecordingPrinter layout;
        QCOMPARE(paintSheets(model, layout, PrintContent::BuildPackage, layoutOnly, nullptr), 1);
        QVERIFY(layout.pageText(0).contains(u"1 of 1"_s));
        auto [a, b] = sameButCount(layout.pageText(0), pageWith(u"Layout"_s), fullCount);
        QCOMPARE(a, b);

        PdfExportOptions dash;
        dash.only = PdfExportOptions::Only::Schematic;
        dash.onlySchematicSheet = u"sheet-2"_s;
        dash.layout = false; // the sheet boxes do not matter
        RecordingPrinter one;
        QCOMPARE(paintSheets(model, one, PrintContent::BuildPackage, dash, nullptr), 1);
        auto [c, d] = sameButCount(one.pageText(0), pageWith(u"Schematic - Dash"_s), fullCount);
        QCOMPARE(c, d);
        QVERIFY(c.split(u'\n').contains(u"LAMP"_s));
        QVERIFY(!c.split(u'\n').contains(u"ECU"_s)); // on the other sheet

        // Share-safe options still apply to the one sheet.
        dash.hidePartNumbers = dash.hideLengths = true;
        dash.onlySchematicSheet.clear(); // = the first sheet, where the ECU is
        RecordingPrinter safe;
        QCOMPARE(paintSheets(model, safe, PrintContent::BuildPackage, dash, nullptr), 1);
        QVERIFY(safe.pageText(0).split(u'\n').contains(u"ECU"_s));
        QVERIFY(!safe.pageText(0).contains(u"ECU-PN"_s));
        layoutOnly.hideLengths = true;
        RecordingPrinter safeLayout;
        QCOMPARE(paintSheets(model, safeLayout, PrintContent::BuildPackage, layoutOnly, nullptr), 1);
        for (const LayoutSegment &s : h.layoutSegments)
            if (s.lengthMm > 0)
                QVERIFY(!safeLayout.pageText(0).split(u'\n').contains(formatLength(s.lengthMm, h.info.units)));
        QVERIFY(layout.pageText(0).split(u'\n').contains(formatLength(h.layoutSegments[0].lengthMm, h.info.units)));

        // The dialog for one sheet: no sheet choices or presets, says which sheet prints, and
        // OK works whatever the (hidden) sheet boxes say.
        QSettings().clear();
        QSettings().setValue(u"export/layout"_s, false);
        QSettings().setValue(u"export/schematic"_s, false);
        QSettings().setValue(u"export/cutList"_s, false);
        QSettings().setValue(u"export/pinouts"_s, false);
        QSettings().setValue(u"export/bom"_s, true); // only the BOM chosen for the package
        ExportOptionsDialog dialog(u"Export Current Sheet"_s, QPageSize::Letter, true);
        dialog.setCurrentSheet(u"Schematic - Dash"_s);
        dialog.show();
        QVERIFY(QTest::qWaitForWindowExposed(&dialog));
        QLabel *which = nullptr;
        for (QLabel *label : dialog.findChildren<QLabel *>())
            if (label->isVisible() && label->text().contains(u"Schematic - Dash"_s))
                which = label;
        QVERIFY(which);
        for (QCheckBox *box : dialog.findChildren<QCheckBox *>()) {
            const auto *group = qobject_cast<const QGroupBox *>(box->parentWidget());
            QVERIFY(group);
            const bool sheetBox = group->title() == u"Sheets"_s; // which sheets, and what is on them
            QCOMPARE(box->isVisible(), !sheetBox); // share-safe and On the sheets stay
        }
        for (QComboBox *combo : dialog.findChildren<QComboBox *>())
            QVERIFY(combo->accessibleName() != u"Preset"_s || !combo->isVisible());
        for (QCheckBox *box : dialog.findChildren<QCheckBox *>())
            if (!box->isVisible())
                box->setChecked(false); // no sheet ticked at all: still fine for one sheet
        QVERIFY(dialog.findChild<QDialogButtonBox *>()->button(QDialogButtonBox::Ok)->isEnabled());
        if (const QString out = qEnvironmentVariable("TBH_SCREENSHOT_DIR"); !out.isEmpty())
            dialog.grab().save(out + u"/export-current-sheet.png"_s);
        dialog.close();
        QSettings().clear();

        // File menu and each view's right-click menu offer it.
        Theme theme;
        MainWindow window(&theme);
        QStringList names;
        for (QAction *action : window.findChildren<QAction *>())
            names << action->objectName() + u'|' + action->text();
        QVERIFY(names.filter(u"exportCurrentSheetAction|"_s).size() == 1);
        QVERIFY(names.filter(u"printCurrentSheetAction|"_s).size() == 1);
        QCOMPARE(names.filter(u"|Export This Sheet (PDF)..."_s).size(), 2); // schematic and layout
        QCOMPARE(names.filter(u"|Print This Sheet..."_s).size(), 2);
        int views = 0;
        for (CanvasView *view : window.findChildren<CanvasView *>()) {
            if (view->sheetActions().isEmpty())
                continue;
            ++views;
            QCOMPARE(view->sheetActions().size(), 2);
            QCOMPARE(view->sheetActions().front()->text(), u"Export This Sheet (PDF)..."_s);
        }
        QCOMPARE(views, 2); // the schematic and the layout
    }

    void unwritablePathFails()
    {
        HarnessModel model;
        QTemporaryDir dir;
        QString error;
        QCOMPARE(exportBuildPackage(model, dir.filePath(u"missing/dir/out.pdf"_s), PdfExportOptions{}, &error), 0);
        QVERIFY(!error.isEmpty());
    }
};

QTEST_MAIN(TestPdfExport)
#include "tst_pdfexport.moc"
