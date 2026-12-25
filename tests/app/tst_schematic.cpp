// SPDX-License-Identifier: GPL-3.0-or-later
#include "../core/SampleHarness.h"
#include "CanvasTestHelpers.h"
#include "Autosave.h"
#include "calc/Highlight.h"
#include "Document.h"
#include "Highlighter.h"
#include "SelectionModel.h"
#include "Preferences.h"
#include "commands/EditOps.h"
#include "commands/EntityCommands.h"
#include "io/HarnessJson.h"
#include "io/TbhFile.h"
#include "model/Queries.h"
#include "model/Fragment.h"
#include "schematic/MultiWire.h"
#include "schematic/SchematicScene.h"
#include "schematic/SchematicView.h"
#include "schematic/WireLanes.h"
#include "schematic/WireRouting.h"
#include "ui/ConnectorEdits.h"
#include "ui/MainWindow.h"
#include "ui/properties/ConnectorPanel.h"
#include "ui/properties/ConnectionPointsBox.h"
#include "ui/Twist.h"
#include "ui/theme/Theme.h"

#include <QAbstractItemView>
#include <QCompleter>
#include <QElapsedTimer>
#include <QImage>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPainter>
#include <QSettings>
#include <QSignalSpy>
#include <QSpinBox>
#include <QStandardPaths>
#include <QTableView>
#include <QTabWidget>
#include <QTimer>
#include <QTemporaryDir>
#include <QDir>
#include <QDockWidget>
#include <QToolBar>
#include <QTreeWidget>
#include <QTreeWidgetItemIterator>
#include <QTest>

using namespace tbh;
using namespace tbh::app;
using namespace Qt::StringLiterals;

namespace {

Connector makeConnector(const QString &label, int pins)
{
    Connector c;
    c.id = newId();
    c.label = label;
    c.pins = resizedPins({}, pins);
    for (Pin &p : c.pins)
        p.circuitText = label + u" circuit "_s + p.label;
    return c;
}

// A 300-pin ECU wired to small connectors with striped wires (the M2 acceptance shape).
Harness ecuHarness(int ecuPins, int smallConnectors, int pinsEach)
{
    Harness h;
    h.connectors.push_back(makeConnector(u"ECU"_s, ecuPins));
    h.schematic.placements[h.connectors[0].id] = SchematicPlacement{QPointF(0, 0), false, 0, {}};
    int ecuPin = 0;
    for (int i = 0; i < smallConnectors; ++i) {
        Connector c = makeConnector(u"J%1"_s.arg(i + 1), pinsEach);
        h.schematic.placements[c.id] =
            SchematicPlacement{QPointF(600, i * (ConnectorItem::kHeaderHeight + pinsEach * 20 + 40)), false, 0, {}};
        for (const Pin &p : c.pins) {
            if (ecuPin >= ecuPins)
                break;
            Wire w;
            w.id = newId();
            w.name = p.circuitText;
            w.endA = PinRef{h.connectors[0].id, h.connectors[0].pins[size_t(ecuPin++)].id};
            w.endB = PinRef{c.id, p.id};
            w.baseColor = (ecuPin % 2) ? u"RED"_s : u"BLU"_s;
            w.stripeColor = (ecuPin % 3) ? u"WHT"_s : QString();
            w.gauge = {20, GaugeSystem::Awg};
            h.wires.push_back(w);
        }
        h.connectors.push_back(c);
    }
    return h;
}

struct Fixture
{
    Document document;
    SelectionModel selection{document.model()};
    SchematicView view{&document, &selection};

    Fixture()
    {
        view.resize(1200, 800);
        view.show();
        QTest::qWait(1); // let deferred zoomToFit run
    }
    SchematicScene *scene() { return view.schematicScene(); }
    HarnessModel *model() { return document.model(); }
    QPoint toView(const QPointF &scenePos) { return view.mapFromScene(scenePos); }
    void reset(Harness h)
    {
        model()->reset(std::move(h));
        QTest::qWait(1);
        view.resetTransform();
        view.centerOn(QPointF(450, 300));
    }
};

// J1 - TP1 - splices S1 (CAN high) / S2 (CAN low) - TP2 to J2 and TP3 to J3; wires
// hi1..3 orange, lo1..3 yellow (the hands-on CAN bus). `spliceLead`: how the wires meet the
// splices.
Harness canBusHarness(WireLead spliceLead)
{
    Harness h;
    h.connectors.push_back(makeConnector(u"J1"_s, 2));
    h.connectors.push_back(makeConnector(u"J2"_s, 2));
    h.connectors.push_back(makeConnector(u"J3"_s, 2)); // the bus goes on to J2 and J3
    h.schematic.placements[h.connectors[2].id] = SchematicPlacement{QPointF(1000, -350), false, 0, {}};
    h.schematic.placements[h.connectors[0].id] = SchematicPlacement{QPointF(0, 0), false, 0, {}};
    h.schematic.placements[h.connectors[1].id] = SchematicPlacement{QPointF(1000, -150), false, 0, {}};
    // S2 sits 40 right of and 30 below S1, as in the screenshot.
    h.splices = {Splice{u"s1"_s, u"S1"_s, {}, {}, {}}, Splice{u"s2"_s, u"S2"_s, {}, {}, {}}};
    h.schematic.placements[u"s1"_s] = SchematicPlacement{QPointF(600, -60), false, 0, {}};
    h.schematic.placements[u"s2"_s] = SchematicPlacement{QPointF(640, -30), false, 0, {}};
    const WireLead out = spliceLead == WireLead::Left ? WireLead::Right : WireLead::Auto;
    auto wire = [&](const QString &id, WireEnd a, WireLead leadA, WireEnd b, WireLead leadB, const QString &color) {
        Wire w;
        w.id = id;
        w.endA = std::move(a);
        w.leadA = leadA;
        w.endB = std::move(b);
        w.leadB = leadB;
        w.baseColor = color;
        w.gauge = {20, GaugeSystem::Awg};
        h.wires.push_back(w);
    };
    const Connector &j1 = h.connectors[0];
    const Connector &j2 = h.connectors[1];
    wire(u"hi1"_s, PinRef{j1.id, j1.pins[0].id}, WireLead::Auto, SpliceRef{u"s1"_s}, spliceLead, u"ORN"_s);
    wire(u"lo1"_s, PinRef{j1.id, j1.pins[1].id}, WireLead::Auto, SpliceRef{u"s2"_s}, spliceLead, u"YEL"_s);
    wire(u"hi2"_s, SpliceRef{u"s1"_s}, out, PinRef{j2.id, j2.pins[0].id}, WireLead::Auto, u"ORN"_s);
    wire(u"lo2"_s, SpliceRef{u"s2"_s}, out, PinRef{j2.id, j2.pins[1].id}, WireLead::Auto, u"YEL"_s);
    const Connector &j3 = h.connectors[2];
    wire(u"hi3"_s, SpliceRef{u"s1"_s}, out, PinRef{j3.id, j3.pins[0].id}, WireLead::Auto, u"ORN"_s);
    wire(u"lo3"_s, SpliceRef{u"s2"_s}, out, PinRef{j3.id, j3.pins[1].id}, WireLead::Auto, u"YEL"_s);
    Cable in{u"in"_s, u"TP1"_s, {u"hi1"_s, u"lo1"_s}};
    Cable onward{u"onward"_s, u"TP2"_s, {u"hi2"_s, u"lo2"_s}};
    Cable up{u"up"_s, u"TP3"_s, {u"hi3"_s, u"lo3"_s}};
    h.cables = {in, onward, up};
    return h;
}

// sample() with every item placed and one schematic note.
Harness placedSample()
{
    Harness h = testing::sample();
    h.schematic.placements[u"ecu"_s] = SchematicPlacement{QPointF(0, 0), false, 0, {}, {}};
    h.schematic.placements[u"sensor"_s] = SchematicPlacement{QPointF(600, 0), false, 0, {}, {}};
    h.schematic.placements[u"lamp"_s] = SchematicPlacement{QPointF(600, 300), false, 0, {}, {}};
    h.schematic.placements[u"sp"_s] = SchematicPlacement{QPointF(400, 200), false, 0, {}, {}};
    h.schematic.placements[u"fl"_s] = SchematicPlacement{QPointF(500, 260), false, 0, {}, {}};
    h.notes.push_back(Note{u"note"_s, NoteCanvas::Schematic, u"Dash side"_s, QPointF(600, -60), {}, {}});
    return h;
}

QString imageDir()
{
    return qEnvironmentVariable("TBH_SCREENSHOT_DIR");
}

} // namespace

class TestSchematic : public QObject
{
    Q_OBJECT

private slots:
    void initTestCase()
    {
        QStandardPaths::setTestModeEnabled(true);
        QCoreApplication::setOrganizationName(u"tbh-tests"_s);
        QCoreApplication::setApplicationName(u"tst_schematic"_s);
        QSettings().clear();
        QDir(Autosave::recoveryDirectory()).removeRecursively(); // no recovery prompt
    }

    // A left-click in blank canvas clears the whole shared selection, including items this
    // view does not draw (here a layout node); Ctrl+click keeps it for a rubber band.
    void blankClickClearsSelection()
    {
        Fixture f;
        f.reset(ecuHarness(4, 1, 4));
        const auto blank = canvastest::blankViewPoint(f.view);
        QVERIFY(blank);
        Selection selection;
        selection.connectors.insert(f.model()->harness().connectors[0].id);
        selection.layoutNodes.insert(u"layout-only"_s);
        f.selection.setSelection(selection);

        QTest::mouseClick(f.view.viewport(), Qt::LeftButton, Qt::ControlModifier, *blank);
        QCOMPARE(f.selection.selection(), selection);

        QTest::mouseClick(f.view.viewport(), Qt::LeftButton, {}, *blank);
        QVERIFY(f.selection.selection().isEmpty());
        QVERIFY(f.scene()->selectedItems().isEmpty());

        // Only the layout's items selected (nothing drawn here is selected): still cleared.
        Selection layoutOnly;
        layoutOnly.layoutNodes.insert(u"layout-only"_s);
        f.selection.setSelection(layoutOnly);
        QTest::mouseClick(f.view.viewport(), Qt::LeftButton, {}, *blank);
        QVERIFY(f.selection.selection().isEmpty());

        // A click on an item still selects it.
        const QString connectorId = f.model()->harness().connectors[0].id;
        ConnectorItem *connector = f.scene()->connectorItem(connectorId);
        QVERIFY(connector);
        QTest::mouseClick(f.view.viewport(), Qt::LeftButton, {},
                          f.toView(connector->sceneBoundingRect().topLeft() + QPointF(20, 8)));
        QVERIFY(f.selection.selection().connectors.contains(connectorId));
    }

    // Right-clicking blank canvas offers Add Note, which adds the note where it was clicked
    // (snapped to the grid) on the current sheet; over an item the menu has no Add Note.
    void rightClickBlankAddsNote()
    {
        Fixture f;
        f.reset(ecuHarness(4, 1, 4));
        const auto blank = canvastest::blankViewPoint(f.view);
        QVERIFY(blank);
        const QPointF clicked = f.view.mapToScene(*blank);
        const QStringList texts = canvastest::contextMenuAt(f.view, *blank, u"Add Note"_s);
        QVERIFY2(texts.contains(u"Add Note"_s), qPrintable(texts.join(u", ")));
        QLineEdit *editor = nullptr;
        QTRY_VERIFY([&] {
            for (auto *e : f.view.viewport()->findChildren<QLineEdit *>()) {
                if (e->isVisible())
                    editor = e;
            }
            return editor != nullptr;
        }());
        QTest::keyClicks(editor, u"Here"_s);
        QTest::keyClick(editor, Qt::Key_Return);
        QCOMPARE(f.model()->harness().notes.size(), size_t(1));
        const Note &note = f.model()->harness().notes.front();
        QCOMPARE(note.text, u"Here"_s);
        QCOMPARE(note.canvas, NoteCanvas::Schematic);
        QCOMPARE(note.position, SchematicScene::snapped(clicked));
        QVERIFY(f.selection.selection().notes.contains(note.id));

        // Over the connector: no Add Note.
        ConnectorItem *connector = f.scene()->connectorItem(f.model()->harness().connectors[0].id);
        const QStringList onItem =
            canvastest::contextMenuAt(f.view, f.toView(connector->sceneBoundingRect().topLeft() + QPointF(20, 8)));
        QVERIFY2(!onItem.contains(u"Add Note"_s), qPrintable(onItem.join(u", ")));
    }

    // The panels open as they were when the application last closed, unless Preferences say
    // to always show them.
    void panelsRememberedAcrossRestarts()
    {
        QSettings().clear();
        QDir(Autosave::recoveryDirectory()).removeRecursively();
        Theme theme;
        auto dock = [](MainWindow &window, const char *name) {
            return window.findChild<QDockWidget *>(QLatin1StringView(name));
        };
        const char *names[] = {"projectDock", "propertiesDock", "problemsDock"};
        {
            MainWindow window(&theme);
            window.show();
            for (const char *name : names)
                QVERIFY2(dock(window, name)->isVisible(), name); // first run: all shown
            dock(window, "projectDock")->close();
            dock(window, "problemsDock")->close();
            QVERIFY(window.close());
        }
        {
            MainWindow window(&theme);
            window.show();
            QVERIFY(!dock(window, "projectDock")->isVisible());
            QVERIFY(dock(window, "propertiesDock")->isVisible());
            QVERIFY(!dock(window, "problemsDock")->isVisible());
            QVERIFY(!dock(window, "projectDock")->toggleViewAction()->isChecked());
            // The schematic tab is current: its toolbar shows, not the layout's.
            QVERIFY(window.findChild<QToolBar *>(u"schematicToolbar"_s)->isVisible());
            QVERIFY(!window.findChild<QToolBar *>(u"layoutToolbar"_s)->isVisible());
            QVERIFY(window.close());
        }
        preferences::setAlwaysShowPanels(true);
        {
            MainWindow window(&theme);
            window.show();
            for (const char *name : names)
                QVERIFY2(dock(window, name)->isVisible(), name);
        }
        preferences::setAlwaysShowPanels(false);
        QSettings().clear();
    }

    // A harness opened while the view is hidden is fitted once the view shows; switching
    // sheets fits that sheet's items only; after the user zooms, a resize leaves the view.
    void opensFittedToSheet()
    {
        Document document;
        SelectionModel selection(document.model());
        SchematicView view(&document, &selection);
        view.resize(800, 600);
        // ecu (0, 0), sensor (600, 0), sp, fl, note on the first sheet; lamp far off at
        // (3000, 3000) on sheet "far".
        Harness h = placedSample();
        h.schematic.sheets = {SchematicSheet{kDefaultSheetId, u"Engine"_s, {}},
                              SchematicSheet{u"far"_s, u"Far"_s, {}}};
        h.schematic.placements[u"lamp"_s].position = QPointF(3000, 3000);
        h.schematic.placements[u"lamp"_s].sheetId = u"far"_s;
        document.model()->reset(h);
        QTest::qWait(1);
        view.show();
        QTest::qWait(20);
        const auto shown = [&] { return view.mapToScene(view.viewport()->rect()).boundingRect(); };
        QVERIFY(shown().contains(QPointF(0, 0)));
        QVERIFY(shown().contains(QPointF(600, 0)));
        // Fitted to the first sheet (about 700 wide in 800 px), not out to the lamp at 3000:
        // that would take a scale near 800 / 3100 = 0.26.
        QVERIFY(view.transform().m11() > 0.5);
        QVERIFY(!shown().contains(QPointF(3000, 3000)));

        view.schematicScene()->setCurrentSheet(u"far"_s);
        QTest::qWait(20);
        QVERIFY(shown().contains(QPointF(3000, 3000)));
        QVERIFY(!shown().contains(QPointF(0, 0)));

        // A resize refits until the user zooms; after that it is left alone.
        view.resize(900, 700);
        QTest::qWait(20);
        QVERIFY(shown().contains(QPointF(3000, 3000)));
        view.zoomIn();
        const QTransform zoomed = view.transform();
        view.resize(700, 500);
        QTest::qWait(20);
        QCOMPARE(view.transform(), zoomed);
    }

    // #17: find() matches connector names, pin labels and circuit text on every sheet, from
    // the sheet on screen onward, and leaves the match centered (not refitted) after a switch.
    void findsConnectorNamesOnEverySheet()
    {
        Document document;
        SelectionModel selection(document.model());
        SchematicView view(&document, &selection);
        view.resize(800, 600);
        view.show();
        Harness h;
        h.connectors = {makeConnector(u"ECU"_s, 3), makeConnector(u"Dash plug"_s, 2), makeConnector(u"Lamp"_s, 2)};
        for (Connector &c : h.connectors) {
            for (Pin &p : c.pins)
                p.circuitText.clear();
        }
        const QString ecu = h.connectors[0].id, dash = h.connectors[1].id, lamp = h.connectors[2].id;
        h.connectors[0].pins[1].circuitText = u"dash feed"_s;
        h.connectors[2].pins[1].circuitText = u"DASH LAMP"_s;
        h.schematic.sheets = {SchematicSheet{kDefaultSheetId, u"Engine"_s, {}},
                              SchematicSheet{u"far"_s, u"Far"_s, {}}};
        h.schematic.placements[ecu].position = QPointF(0, 0);
        h.schematic.placements[dash].position = QPointF(3000, 3000);
        h.schematic.placements[dash].sheetId = u"far"_s;
        h.schematic.placements[lamp].position = QPointF(0, 0);
        h.schematic.placements[lamp].sheetId = u"far"_s;
        document.model()->reset(h);
        QTest::qWait(20);
        QSignalSpy status(&view, &SchematicView::statusMessage);
        const auto message = [&] { return status.takeLast().at(0).toString(); };
        const auto selected = [&] { return selection.selection().connectors; };
        const auto sheet = [&] { return view.schematicScene()->currentSheet(); };

        // By sheet, then connector, a name before its pins: ECU pin 2 on Engine; on Far the
        // "Dash plug" name, then Lamp pin 2.
        QCOMPARE(view.find(u"dash"_s), 3);
        QCOMPARE(message(), u"Match 1 of 3: ECU : 2 (Engine)"_s);
        QCOMPARE(sheet(), QString(kDefaultSheetId));
        QCOMPARE(view.find(u"dash"_s), 3);
        QCOMPARE(message(), u"Match 2 of 3: Dash plug (Far)"_s);
        QCOMPARE(sheet(), u"far"_s);
        QCOMPARE(selected(), QSet<QString>{dash});
        QTest::qWait(20); // the fit after a sheet switch would come now
        const ConnectorItem *item = view.schematicScene()->connectorItem(dash);
        const QPoint at = view.mapFromScene(item->mapRectToScene(item->bodyRect()).center());
        QVERIFY((at - view.viewport()->rect().center()).manhattanLength() < 6);
        if (!imageDir().isEmpty())
            view.grab().save(imageDir() + u"/find-name.png"_s);
        view.find(u"dash"_s);
        QCOMPARE(message(), u"Match 3 of 3: Lamp : 2 (Far)"_s);
        view.find(u"dash"_s); // around to the first
        QCOMPARE(message(), u"Match 1 of 3: ECU : 2 (Engine)"_s);
        QCOMPARE(sheet(), QString(kDefaultSheetId));

        // Another sheet opened by hand: go on from there, not from the last match.
        view.schematicScene()->setCurrentSheet(u"far"_s);
        view.find(u"dash"_s);
        QCOMPARE(message(), u"Match 2 of 3: Dash plug (Far)"_s);
        // A new search starts on the sheet on screen; nothing after it: from the first sheet.
        QCOMPARE(view.find(u"ecu"_s), 1);
        QCOMPARE(message(), u"Match 1 of 1: ECU (Engine)"_s);
        QCOMPARE(sheet(), QString(kDefaultSheetId));

        QCOMPARE(view.find(u"nothing"_s), 0);
        QCOMPARE(message(), u"No connectors or pins match \"nothing\"."_s);
        QCOMPARE(view.find({}), 0);
        QVERIFY(!view.schematicScene()->connectorItem(ecu)->nameMatches());
        QVERIFY(!document.undoStack()->canUndo()); // finding is not an edit
    }

    // #17: a pin left out of a sheet (Pins on This Sheet) is not a match there; the name is a
    // match on each sheet showing the connector.
    void findSkipsPinsNotOnTheSheet()
    {
        Fixture f;
        Harness h;
        h.connectors = {makeConnector(u"ECU"_s, 3)};
        const Connector &c = h.connectors[0];
        h.schematic.sheets = {SchematicSheet{kDefaultSheetId, {}, {}}, SchematicSheet{u"two"_s, {}, {}}};
        SchematicPlacement &p = h.schematic.placements[c.id];
        p.alsoOn[u"two"_s] = QPointF(0, 0);
        p.shownPins[QString(kDefaultSheetId)] = {c.pins[0].id};
        p.shownPins[u"two"_s] = {c.pins[1].id, c.pins[2].id};
        f.reset(h);
        QCOMPARE(f.view.find(u"circuit 3"_s), 1); // "ECU circuit 3", on sheet two only
        QCOMPARE(f.scene()->currentSheet(), u"two"_s);
        QCOMPARE(f.view.find(u"ecu"_s), 5); // 2 names + 1 pin + 2 pins
    }

    // #18: double-clicking a connector in the Project panel opens the schematic on it: its
    // sheet, selected, centered, with the keyboard focus; also from another tab.
    void projectPanelGoesToConnector()
    {
        QDir(Autosave::recoveryDirectory()).removeRecursively();
        QTemporaryDir dir;
        const QString file = dir.filePath(u"goto.tbh"_s);
        Harness h = placedSample();
        h.schematic.sheets = {SchematicSheet{kDefaultSheetId, u"Engine"_s, {}},
                              SchematicSheet{u"far"_s, u"Far"_s, {}}};
        h.schematic.placements[u"lamp"_s].position = QPointF(3000, 3000);
        h.schematic.placements[u"lamp"_s].sheetId = u"far"_s;
        QVERIFY(io::writeTbhFile(file, h, nullptr));
        Theme theme;
        MainWindow window(&theme);
        window.resize(1500, 900);
        auto *tabs = window.findChild<QTabWidget *>();
        tabs->setCurrentIndex(2); // BOM: the schematic has not been shown yet
        window.show();
        QVERIFY(window.openFile(file));
        tabs->setCurrentIndex(2);
        QTest::qWait(20);
        auto *view = window.findChild<SchematicView *>();
        auto *selection = window.findChild<SelectionModel *>();
        auto *tree = window.findChild<QTreeWidget *>();
        QVERIFY(!view->isVisible());

        const auto doubleClick = [&](const QString &id) {
            for (QTreeWidgetItemIterator it(tree); *it; ++it) {
                if ((*it)->data(0, Qt::UserRole).toString() != id)
                    continue;
                tree->scrollToItem(*it);
                const QPoint pos = tree->visualItemRect(*it).center();
                QTest::mouseClick(tree->viewport(), Qt::LeftButton, {}, pos);
                QTest::mouseDClick(tree->viewport(), Qt::LeftButton, {}, pos);
            }
            QTest::qWait(30);
        };
        const auto offCenter = [&](const QString &id) {
            const ConnectorItem *item = view->schematicScene()->connectorItem(id);
            const QPoint at = view->mapFromScene(item->mapRectToScene(item->bodyRect()).center());
            return (at - view->viewport()->rect().center()).manhattanLength();
        };
        doubleClick(u"lamp"_s);
        QVERIFY(view->isVisible());
        QCOMPARE(view->schematicScene()->currentSheet(), u"far"_s);
        QCOMPARE(selection->selection().connectors, QSet<QString>{u"lamp"_s});
        QVERIFY2(offCenter(u"lamp"_s) < 6, qPrintable(QString::number(offCenter(u"lamp"_s))));
        QCOMPARE(window.focusWidget(), view);

        doubleClick(u"ecu"_s);
        QCOMPARE(view->schematicScene()->currentSheet(), QString(kDefaultSheetId));
        QCOMPARE(selection->selection().connectors, QSet<QString>{u"ecu"_s});
        QVERIFY2(offCenter(u"ecu"_s) < 6, qPrintable(QString::number(offCenter(u"ecu"_s))));

        // The other rows (wires, splices...) do nothing.
        tree->itemActivated(tree->topLevelItem(0)->child(1), 0);
        QCOMPARE(selection->selection().connectors, QSet<QString>{u"ecu"_s});
        if (!imageDir().isEmpty())
            window.grab().save(imageDir() + u"/project-goto.png"_s);
    }

    // Adding connectors/splices repeatedly without moving the view must not stack them, nor put
    // one across another: each goes to the nearest clear place, on the grid.
    void addedItemsAreOffset()
    {
        Fixture f;
        f.reset(Harness{});
        f.view.addConnector();
        f.view.addConnector();
        f.view.addConnector();
        const Harness &h = f.model()->harness();
        QCOMPARE(h.connectors.size(), size_t(3));
        f.view.addSplice();
        f.view.addSplice();
        std::vector<QRectF> areas;
        for (const Connector &c : h.connectors)
            areas.push_back(f.scene()->connectorItem(c.id)->sceneBoundingRect());
        for (const Splice &sp : h.splices)
            areas.push_back(f.scene()->spliceItem(sp.id)->sceneBoundingRect());
        const QRectF visible = f.view.mapToScene(f.view.viewport()->rect()).boundingRect();
        for (size_t i = 0; i < areas.size(); ++i) {
            QVERIFY2(visible.contains(areas[i]), qPrintable(QString::number(i)));
            for (size_t j = i + 1; j < areas.size(); ++j)
                QVERIFY2(!areas[i].intersects(areas[j]), qPrintable(u"%1 and %2"_s.arg(i).arg(j)));
        }
        for (const Connector &c : h.connectors) {
            const QPointF p = f.model()->placement(c.id)->position;
            QCOMPARE(SchematicScene::snapped(p), p);
        }
        f.document.undoStack()->undo(); // one undo removes one splice
        QCOMPARE(h.splices.size(), size_t(1));
    }

    // Splice covering (Phase 12, Dale): every new splice gets the Preferences covering
    // (default heat shrink, Auto, 1 in), by Add Splice and by Replace with Splice.
    void newSplicesGetTheCoveringDefault()
    {
        QSettings().clear();
        Fixture f;
        f.reset(placedSample());
        f.view.addSplice();
        const Harness &h = f.model()->harness();
        QCOMPARE(h.splices.back().covering, (SpliceCovering{SpliceCoveringKind::HeatShrink, {}, {}, 25.4, ShrinkPick::Either}));
        const SpliceCovering tape{SpliceCoveringKind::Tape, u"tape"_s, u"vinyl"_s, 40.0, ShrinkPick::Either};
        preferences::setNewSpliceCovering(tape);
        f.view.addSplice();
        QCOMPARE(h.splices.back().covering, tape);
        const size_t before = h.splices.size();
        f.view.replaceWithSplice(std::get<FreeEndRef>(f.model()->find<Wire>(u"w3"_s)->endB).freeEndId);
        QCOMPARE(h.splices.size(), before + 1);
        QCOMPARE(h.splices.back().covering, tape);
        // The splices already in the file keep theirs (none).
        QCOMPARE(h.splices.front().covering, SpliceCovering{});
        QSettings().clear();
    }

    // Add Flying Lead / Add Eyelet place a free end with no wire, selected. Dragging from
    // its lead to a pin draws a wire; dragging from a pin onto it draws another one.
    void addedFreeEndIsWiredByDraggingItsLead()
    {
        Fixture f;
        Harness h;
        h.connectors = {makeConnector(u"A"_s, 3)};
        h.schematic.placements[h.connectors[0].id] = SchematicPlacement{QPointF(0, 0), false, 0, {}};
        f.reset(h);

        f.view.addFreeEnd(FreeEndKind::Eyelet);
        f.view.addFreeEnd(FreeEndKind::FlyingLead);
        const Harness &model = f.model()->harness();
        QCOMPARE(model.freeEnds.size(), size_t(2));
        QVERIFY(model.wires.empty());
        QCOMPARE(model.freeEnds[0].kind, FreeEndKind::Eyelet);
        QCOMPARE(model.freeEnds[1].kind, FreeEndKind::FlyingLead);
        const QString eyeletId = model.freeEnds[0].id;
        QCOMPARE(f.selection.selection().freeEnds, QSet<QString>{model.freeEnds[1].id});
        // Added at the same view center: the second goes beside the first, not on it.
        QVERIFY(!f.scene()->freeEndItem(model.freeEnds[1].id)->sceneBoundingRect().intersects(
            f.scene()->freeEndItem(eyeletId)->sceneBoundingRect()));

        // Move the eyelet to (500, 100), then drag from its left lead onto pin 2's circuit cell.
        f.document.undoStack()->push(new SetPlacementsCommand(
            f.model(), {{eyeletId, SchematicPlacement{QPointF(500, 100), false, 0, {}}}}, u"Move"_s));
        FreeEndItem *eyelet = f.scene()->freeEndItem(eyeletId);
        QCOMPARE(eyelet->pos(), QPointF(500, 100));
        // Middle of the left lead: x = -(kHalfWidth + kStubLength / 2) = -(12 + 7) = -19.
        const QPoint lead = f.toView(eyelet->mapToScene(QPointF(-19, 0)));
        ConnectorItem *a = f.scene()->connectorItem(h.connectors[0].id);
        const QPoint pin = f.toView(a->mapToScene(a->circuitCellRect(1).center()));
        QTest::mousePress(f.view.viewport(), Qt::LeftButton, {}, lead);
        QTest::mouseMove(f.view.viewport(), lead - QPoint(20, 0));
        QTest::mouseMove(f.view.viewport(), pin);
        QTest::mouseRelease(f.view.viewport(), Qt::LeftButton, {}, pin);
        QCOMPARE(model.wires.size(), size_t(1));
        QCOMPARE(std::get<FreeEndRef>(model.wires[0].endA).freeEndId, eyeletId);
        QCOMPARE(std::get<PinRef>(model.wires[0].endB).pinId, h.connectors[0].pins[1].id);
        QCOMPARE(model.freeEnds.size(), size_t(2)); // the eyelet stays where it was
        QCOMPARE(eyelet->pos(), QPointF(500, 100));
        // The wire attaches at the tip of the eyelet's lead facing the connector (the left one):
        // x = 500 - (12 + 14) = 474.
        QCOMPARE(f.scene()->endAnchor(model.wires[0], false).point, QPointF(474, 100));

        // Pin 3 dragged onto the eyelet: a second wire on it.
        const QPoint pin3 = f.toView(a->mapToScene(a->circuitCellRect(2).center()));
        const QPoint onEyelet = f.toView(eyelet->scenePos());
        QTest::mousePress(f.view.viewport(), Qt::LeftButton, {}, pin3);
        QTest::mouseMove(f.view.viewport(), pin3 + QPoint(20, 0));
        QTest::mouseMove(f.view.viewport(), onEyelet);
        QTest::mouseRelease(f.view.viewport(), Qt::LeftButton, {}, onEyelet);
        QCOMPARE(model.wires.size(), size_t(2));
        QCOMPARE(std::get<FreeEndRef>(model.wires[1].endB).freeEndId, eyeletId);

        f.document.undoStack()->undo();
        f.document.undoStack()->undo();
        QVERIFY(model.wires.empty());
    }

    void wireBendsAreRounded()
    {
        /* Route (0,0) -> (40,0) -> (40,100) -> (100,100), radius 12.
           Corner (40,0): legs 40 and 100 -> r = min(12, 20, 50) = 12: line to (28,0),
           curve via (40,0) to (40,12). Corner (40,100): legs 100 and 60 -> r = 12: line to
           (40,88), curve via (40,100) to (52,100). Then line to (100,100). */
        const QPainterPath path = WireItem::roundedPath(
            {QPointF(0, 0), QPointF(40, 0), QPointF(40, 100), QPointF(100, 100)}, 12);
        // Qt stores each quadratic curve as a cubic: 3 elements (2 controls, then the end).
        // move, line, curve (3), line, curve (3), line = 10 elements.
        QCOMPARE(path.elementCount(), 10);
        QCOMPARE(QPointF(path.elementAt(1)), QPointF(28, 0));
        QCOMPARE(QPointF(path.elementAt(4)), QPointF(40, 12));
        QCOMPARE(QPointF(path.elementAt(5)), QPointF(40, 88));
        QCOMPARE(QPointF(path.elementAt(8)), QPointF(52, 100));
        QCOMPARE(QPointF(path.elementAt(9)), QPointF(100, 100));

        /* A short leg limits the radius: (0,0) -> (10,0) -> (10,6) -> (30,6).
           Corner (10,0): legs 10 and 6 -> r = min(12, 5, 3) = 3: line to (7,0), to (10,3).
           Corner (10,6): legs 6 and 20 -> r = min(12, 3, 10) = 3: already at (10,3), so no
           line, curve to (13,6). Elements: move, line, curve (3), curve (3), line = 9. */
        const QPainterPath tight =
            WireItem::roundedPath({QPointF(0, 0), QPointF(10, 0), QPointF(10, 6), QPointF(30, 6)}, 12);
        QCOMPARE(tight.elementCount(), 9);
        QCOMPARE(QPointF(tight.elementAt(1)), QPointF(7, 0));
        QCOMPARE(QPointF(tight.elementAt(4)), QPointF(10, 3));
        QCOMPARE(QPointF(tight.elementAt(7)), QPointF(13, 6));
        QCOMPARE(QPointF(tight.elementAt(8)), QPointF(30, 6));

        // Repeated and collinear points add no corner: a straight wire stays a line.
        const QPainterPath straight =
            WireItem::roundedPath({QPointF(0, 0), QPointF(0, 0), QPointF(50, 0), QPointF(100, 0)}, 12);
        QCOMPARE(straight.elementCount(), 3); // move, line to (50,0), line to (100,0)
        QCOMPARE(QPointF(straight.elementAt(2)), QPointF(100, 0));
    }

    void schematicNotes()
    {
        Fixture f;
        f.reset(ecuHarness(4, 1, 4));
        HarnessModel *model = f.model();
        auto editor = [&f]() -> QLineEdit * {
            for (auto *e : f.view.viewport()->findChildren<QLineEdit *>()) {
                if (e->isVisible())
                    return e;
            }
            return nullptr;
        };

        f.view.addNote();
        QTest::keyClicks(editor(), u"Check pinout"_s);
        QTest::keyClick(editor(), Qt::Key_Return);
        QCOMPARE(model->harness().notes.size(), size_t(1));
        const Note note = model->harness().notes.front();
        QCOMPARE(note.canvas, NoteCanvas::Schematic);
        QVERIFY(f.scene()->noteItem(note.id));
        QVERIFY(f.selection.selection().notes.contains(note.id));

        // Double-click edits it.
        f.view.centerOn(note.position);
        const QPoint at = f.toView(note.position + QPointF(10, 6));
        QTest::mouseDClick(f.view.viewport(), Qt::LeftButton, {}, at);
        QVERIFY(editor());
        editor()->setText(u"Check pinout rev B"_s);
        QTest::keyClick(editor(), Qt::Key_Return);
        QCOMPARE(model->find<Note>(note.id)->text, u"Check pinout rev B"_s);

        // Dragging moves it by whole grid steps, as one undo step.
        QTest::mousePress(f.view.viewport(), Qt::LeftButton, {}, at);
        QTest::mouseMove(f.view.viewport(), at + QPoint(10, 0));
        QTest::mouseMove(f.view.viewport(), at + QPoint(30, 20));
        QTest::mouseRelease(f.view.viewport(), Qt::LeftButton, {}, at + QPoint(30, 20));
        QCOMPARE(model->find<Note>(note.id)->position, note.position + QPointF(30, 20));
        f.document.undoStack()->undo();
        QCOMPARE(model->find<Note>(note.id)->position, note.position);

        // Delete removes it with the selection; undo restores it. The layout scene of the
        // same document ignores schematic notes.
        Selection s;
        s.notes.insert(note.id);
        f.selection.setSelection(s);
        f.view.deleteSelection();
        QVERIFY(model->harness().notes.empty());
        f.document.undoStack()->undo();
        QCOMPARE(model->harness().notes.size(), size_t(1));
        QString error;
        QVERIFY2(io::deserializeHarness(io::serializeHarness(model->harness()), &error), qPrintable(error));
    }

    void sceneMirrorsModel()
    {
        Fixture f;
        f.reset(ecuHarness(12, 2, 6));
        const Harness &h = f.model()->harness();
        for (const Connector &c : h.connectors)
            QVERIFY(f.scene()->connectorItem(c.id));
        for (const Wire &w : h.wires)
            QVERIFY(f.scene()->wireItem(w.id));
        // Removing a wire through a command removes its item; undo restores it.
        const QString wireId = h.wires[0].id;
        f.document.undoStack()->push(removeItems(f.model(), {}, {}, {}, {wireId}).release());
        QVERIFY(!f.scene()->wireItem(wireId));
        f.document.undoStack()->undo();
        QVERIFY(f.scene()->wireItem(wireId));
    }

    void plusMinusButtonsChangePinCount()
    {
        Fixture f;
        Harness h;
        h.connectors.push_back(makeConnector(u"J1"_s, 1));
        h.connectors[0].pins[0].label = u"A8"_s;
        h.schematic.placements[h.connectors[0].id] = SchematicPlacement{};
        f.reset(h);
        const QString id = h.connectors[0].id;
        ConnectorItem *item = f.scene()->connectorItem(id);
        const QPointF plus = item->mapToScene(QPointF(ConnectorItem::kWidth - 17, 23));
        const QPointF minus = item->mapToScene(QPointF(ConnectorItem::kWidth - 83, 23));

        QTest::mouseClick(f.view.viewport(), Qt::LeftButton, {}, f.toView(plus));
        QTest::mouseClick(f.view.viewport(), Qt::LeftButton, {}, f.toView(plus));
        const Connector *c = f.model()->find<Connector>(id);
        QCOMPARE(c->pins.size(), size_t(3));
        QCOMPARE(c->pins[1].label, u"A9"_s); // auto-increment
        QCOMPARE(c->pins[2].label, u"A10"_s);

        QTest::mouseClick(f.view.viewport(), Qt::LeftButton, {}, f.toView(minus));
        QCOMPARE(f.model()->find<Connector>(id)->pins.size(), size_t(2));
        f.document.undoStack()->undo();
        QCOMPARE(f.model()->find<Connector>(id)->pins.size(), size_t(3));
    }

    void dragFromPinToPinCreatesWire()
    {
        Fixture f;
        Harness h;
        h.connectors = {makeConnector(u"A"_s, 3), makeConnector(u"B"_s, 3)};
        h.schematic.placements[h.connectors[0].id] = SchematicPlacement{QPointF(0, 0), false, 0, {}};
        h.schematic.placements[h.connectors[1].id] = SchematicPlacement{QPointF(500, 0), false, 0, {}};
        f.reset(h);
        ConnectorItem *a = f.scene()->connectorItem(h.connectors[0].id);
        ConnectorItem *b = f.scene()->connectorItem(h.connectors[1].id);
        const QPoint from = f.toView(a->mapToScene(a->circuitCellRect(1).center()));
        const QPoint to = f.toView(b->mapToScene(b->circuitCellRect(2).center()));

        QTest::mousePress(f.view.viewport(), Qt::LeftButton, {}, from);
        QTest::mouseMove(f.view.viewport(), from + QPoint(20, 0));
        QTest::mouseMove(f.view.viewport(), to);
        QTest::mouseRelease(f.view.viewport(), Qt::LeftButton, {}, to);

        const auto &wires = f.model()->harness().wires;
        QCOMPARE(wires.size(), size_t(1));
        QCOMPARE(std::get<PinRef>(wires[0].endA).pinId, h.connectors[0].pins[1].id);
        QCOMPARE(std::get<PinRef>(wires[0].endB).pinId, h.connectors[1].pins[2].id);
        QCOMPARE(wires[0].name, h.connectors[0].pins[1].circuitText); // named after the pin
        QCOMPARE(wires[0].baseColor, u"BLK"_s);                        // default style
        QVERIFY(f.selection.selection().wires.contains(wires[0].id));

        // Drag to empty space: flying lead with a placement where it was dropped.
        const QPoint empty = f.toView(QPointF(300, 400));
        QTest::mousePress(f.view.viewport(), Qt::LeftButton, {}, from);
        QTest::mouseMove(f.view.viewport(), from + QPoint(20, 0));
        QTest::mouseMove(f.view.viewport(), empty);
        QTest::mouseRelease(f.view.viewport(), Qt::LeftButton, {}, empty);
        QCOMPARE(f.model()->harness().wires.size(), size_t(2));
        const Wire &lead = f.model()->harness().wires[1];
        const QString leadId = std::get<FreeEndRef>(lead.endB).freeEndId;
        QCOMPARE(f.model()->find<FreeEnd>(leadId)->kind, FreeEndKind::FlyingLead);
        QCOMPARE(f.model()->placement(leadId)->position, QPointF(300, 400));
        // One undo removes the wire and its new flying lead.
        f.document.undoStack()->undo();
        QCOMPARE(f.model()->harness().wires.size(), size_t(1));
        QVERIFY(f.model()->harness().freeEnds.empty());
        f.document.undoStack()->redo();

        // A click without dragging only selects.
        QTest::mouseClick(f.view.viewport(), Qt::LeftButton, {}, from);
        QCOMPARE(f.model()->harness().wires.size(), size_t(2));
    }

    // Phase 11 item 7 step 1 (#15, draw several wires at once): the plan for a group, to the
    // design note's (a) answers. Hand-worked: pins at y 100 / 60 / 80 (x 0) and one at y 60 on
    // a connector to the right (x 400) come out 60@0, 60@400, 80, 100 (D11-7-1 a).
    void multiWirePlan()
    {
        const PinRef a{u"J1"_s, u"1"_s}, b{u"J1"_s, u"2"_s}, c{u"J1"_s, u"3"_s}, d{u"J3"_s, u"1"_s};
        const std::vector<PinRef> order =
            sourcesInDrawnOrder({{a, QPointF(0, 100)}, {b, QPointF(0, 60)}, {c, QPointF(0, 80)}, {d, QPointF(400, 60)}});
        QCOMPARE(order, (std::vector<PinRef>{b, d, c, a}));
        // Reverse Rows: the drawn positions are flipped, so is the order.
        QCOMPARE(sourcesInDrawnOrder({{a, QPointF(0, 100)}, {b, QPointF(0, 80)}, {c, QPointF(0, 60)}}),
                 (std::vector<PinRef>{c, b, a}));

        // Dropped on J2 pin 5 with pins 5, 6, 7 shown below it: wire k -> k-th pin.
        const std::vector<PinRef> three{a, b, c};
        MultiWirePlan plan = planToConnector(three, u"J2"_s, {u"5"_s, u"6"_s, u"7"_s, u"8"_s});
        QVERIFY(plan.fits());
        QCOMPARE(plan.available, 4);
        QCOMPARE(plan.ends, (std::vector<WireEnd>{PinRef{u"J2"_s, u"5"_s}, PinRef{u"J2"_s, u"6"_s},
                                                   PinRef{u"J2"_s, u"7"_s}}));
        // Exactly enough pins fits.
        QVERIFY(planToConnector(three, u"J2"_s, {u"5"_s, u"6"_s, u"7"_s}).fits());
        // D11-7-2 (a): one pin short refuses the whole group, and says how many there are.
        plan = planToConnector(three, u"J2"_s, {u"7"_s, u"8"_s});
        QVERIFY(!plan.fits());
        QVERIFY(plan.ends.empty());
        QCOMPARE(plan.available, 2);
        // A wire may not end on its own pin: dropped on the group's own first pin, wire 1
        // would; two rows further down every wire has a different pin.
        QVERIFY(!planToConnector(three, u"J1"_s, {u"1"_s, u"2"_s, u"3"_s}).fits());
        QVERIFY(planToConnector({a, b}, u"J1"_s, {u"3"_s, u"4"_s}).fits());

        // D11-7-3 (a): flying leads stacked one row pitch apart from the drop point down.
        QCOMPARE(flyingLeadPositions(QPointF(500, 200), 3, 20),
                 (std::vector<QPointF>{QPointF(500, 200), QPointF(500, 220), QPointF(500, 240)}));
        QVERIFY(flyingLeadPositions(QPointF(500, 200), 0, 20).empty());
    }

    // Phase 11 item 4 (#14, "new wires overlap vertically"): a newly drawn wire whose vertical
    // run would lie on another wire's run gets its own lane, the spacing from Preferences
    // (default 1 grid step, 10), on the side where it does not cross that wire. Only new
    // wires: what is drawn already never moves; spacing Off draws them as before.
    void newWiresTakeTheirOwnLane()
    {
        QSettings().remove(u"preferences/newWireSpacing"_s);
        QCOMPARE(preferences::newWireSpacing(), 1);
        Fixture f;
        Harness h;
        // A lower left, B upper right (blessedbiped's screenshot): A's wires go up to B.
        h.connectors = {makeConnector(u"A"_s, 4), makeConnector(u"B"_s, 4)};
        h.schematic.placements[h.connectors[0].id] = SchematicPlacement{QPointF(0, 300), false, 0, {}};
        h.schematic.placements[h.connectors[1].id] = SchematicPlacement{QPointF(500, 0), false, 0, {}};
        f.reset(h);
        ConnectorItem *a = f.scene()->connectorItem(h.connectors[0].id);
        ConnectorItem *b = f.scene()->connectorItem(h.connectors[1].id);
        const qreal half = ConnectorItem::kStubLength / 2;
        auto draw = [&](int rowA, int rowB) {
            const QPoint from = f.toView(a->mapToScene(QPointF(ConnectorItem::kWidth + half, a->rowRect(rowA).center().y())));
            const QPoint to = f.toView(b->mapToScene(QPointF(-half, b->rowRect(rowB).center().y())));
            QTest::mousePress(f.view.viewport(), Qt::LeftButton, {}, from);
            QTest::mouseMove(f.view.viewport(), from + QPoint(20, 0));
            QTest::mouseMove(f.view.viewport(), to);
            QTest::mouseRelease(f.view.viewport(), Qt::LeftButton, {}, to);
            return f.model()->harness().wires.back().id;
        };
        auto run = [&](const QString &id) { return f.scene()->wireItem(id)->runX(); };
        const QString w1 = draw(0, 0);
        const qreal middle = run(w1);
        QVERIFY(!f.model()->placement(w1)); // nothing in its way: halfway, as before
        // Row 1 to row 1: the same run would cover w1's; one step right, where its legs pass
        // below and above w1's (to the left it would cross w1 twice).
        const QString w2 = draw(1, 1);
        QCOMPARE(run(w2), middle + 10);
        QCOMPARE(run(w1), middle); // w1 stays
        QVERIFY(f.model()->placement(w2)); // kept with the drawing
        const QString w3 = draw(2, 2);
        QCOMPARE(run(w3), middle + 20);
        // One undo takes the wire and its lane.
        f.document.undoStack()->undo();
        QCOMPARE(f.model()->harness().wires.size(), size_t(2));
        QVERIFY(!f.model()->placement(w3));
        f.document.undoStack()->redo();
        QCOMPARE(run(w3), middle + 20);
        if (const QString out = qEnvironmentVariable("TBH_SCREENSHOT_DIR"); !out.isEmpty()) {
            f.selection.setSelection({});
            f.view.fitInView(f.scene()->itemsBoundingRect().adjusted(-40, -40, 40, 40), Qt::KeepAspectRatio);
            QTest::qWait(30);
            f.view.grab().save(out + u"/new-wire-lanes.png"_s);
        }

        // Drawn the other way round (the lower pin first), the next goes left: on the right
        // its legs would cross.
        Fixture g;
        g.reset(h);
        a = g.scene()->connectorItem(h.connectors[0].id);
        b = g.scene()->connectorItem(h.connectors[1].id);
        auto drawG = [&](int rowA, int rowB) {
            const QPoint from = g.toView(a->mapToScene(QPointF(ConnectorItem::kWidth + half, a->rowRect(rowA).center().y())));
            const QPoint to = g.toView(b->mapToScene(QPointF(-half, b->rowRect(rowB).center().y())));
            QTest::mousePress(g.view.viewport(), Qt::LeftButton, {}, from);
            QTest::mouseMove(g.view.viewport(), from + QPoint(20, 0));
            QTest::mouseMove(g.view.viewport(), to);
            QTest::mouseRelease(g.view.viewport(), Qt::LeftButton, {}, to);
            return g.model()->harness().wires.back().id;
        };
        const QString lower = drawG(3, 3);
        const QString upper = drawG(2, 2);
        QCOMPARE(g.scene()->wireItem(upper)->runX(), g.scene()->wireItem(lower)->runX() - 10);

        // A drawing opened with wires on one line keeps them there.
        Harness saved = f.model()->harness();
        saved.schematic.placements.erase(w2);
        saved.schematic.placements.erase(w3);
        f.reset(saved);
        QCOMPARE(run(w2), run(w1));
        QCOMPARE(run(w3), run(w1));

        // Spacing Off: new wires as before, halfway.
        preferences::setNewWireSpacing(0);
        a = f.scene()->connectorItem(h.connectors[0].id);
        b = f.scene()->connectorItem(h.connectors[1].id);
        const QString w4 = draw(3, 3);
        QCOMPARE(run(w4), run(w1));
        QVERIFY(!f.model()->placement(w4));
        // Two steps: 20 apart.
        preferences::setNewWireSpacing(2);
        f.document.undoStack()->undo();
        const QString w5 = draw(3, 3);
        QCOMPARE(run(w5), run(w1) + 20);
        QSettings().remove(u"preferences/newWireSpacing"_s);
    }

    // #14 follow-up (PM): wires made from the pin table's Wired to (and the Connections
    // table, paste) get lanes too, by the same function as drawn ones, in the same undo step;
    // on a sheet that is not open, by the wires on that sheet.
    void tableWiresTakeTheirOwnLane()
    {
        QSettings().remove(u"preferences/newWireSpacing"_s);
        Fixture f;
        Harness h;
        h.connectors = {makeConnector(u"A"_s, 4), makeConnector(u"B"_s, 4), makeConnector(u"C"_s, 4),
                        makeConnector(u"D"_s, 4)};
        h.schematic.sheets.push_back(SchematicSheet{u"page2"_s, {}, {}});
        h.schematic.placements[h.connectors[0].id] = SchematicPlacement{QPointF(0, 300), false, 0, {}};
        h.schematic.placements[h.connectors[1].id] = SchematicPlacement{QPointF(500, 0), false, 0, {}};
        // C and D on page 2, which is not open.
        h.schematic.placements[h.connectors[2].id] = SchematicPlacement{QPointF(0, 300), false, 0, u"page2"_s};
        h.schematic.placements[h.connectors[3].id] = SchematicPlacement{QPointF(500, 0), false, 0, u"page2"_s};
        f.reset(h);
        QCOMPARE(f.scene()->currentSheet(), QString(kDefaultSheetId));
        auto type = [&](int connector, int row, const QString &text) {
            PinTableModel pins(&f.document);
            pins.setConnector(h.connectors[size_t(connector)].id);
            QVERIFY(pins.setData(pins.index(row, PinTableModel::Wired), text, Qt::EditRole));
        };
        auto wireTo = [&](const QString &connectorId, int row) {
            for (const Wire &w : f.model()->harness().wires)
                if (const auto *b = std::get_if<PinRef>(&w.endB); b && b->connectorId == connectorId
                    && b->pinId == f.model()->find<Connector>(connectorId)->pins[size_t(row)].id)
                    return w.id;
            return QString();
        };
        type(0, 0, u"B : 1"_s);
        type(0, 1, u"B : 2"_s);
        const QString w1 = wireTo(h.connectors[1].id, 0);
        const QString w2 = wireTo(h.connectors[1].id, 1);
        QVERIFY(!w1.isEmpty() && !w2.isEmpty());
        const qreal run1 = f.scene()->wireItem(w1)->runX();
        QCOMPARE(f.scene()->wireItem(w2)->runX(), run1 + 10); // not on w1's line
        QVERIFY(!f.model()->placement(w1));
        // One undo: the wire and its lane together.
        f.document.undoStack()->undo();
        QVERIFY(wireTo(h.connectors[1].id, 1).isEmpty());
        QVERIFY(!f.model()->placement(w2));
        f.document.undoStack()->redo();
        QCOMPARE(f.scene()->wireItem(w2)->runX(), run1 + 10);

        // Page 2, not open: the lanes come from the wires on page 2.
        type(2, 0, u"D : 1"_s);
        type(2, 1, u"D : 2"_s);
        const QString v1 = wireTo(h.connectors[3].id, 0);
        const QString v2 = wireTo(h.connectors[3].id, 1);
        QVERIFY(!f.model()->placement(v1));
        const auto lane = f.model()->harness().schematic.positionOn(v2, u"page2"_s);
        QVERIFY(lane);
        f.scene()->setCurrentSheet(u"page2"_s);
        QCOMPARE(f.scene()->wireItem(v2)->runX(), f.scene()->wireItem(v1)->runX() + 10);
        QCOMPARE(lane->x(), f.scene()->wireItem(v2)->runX());

        // The Connections table of a splice: two wires from S1 to B get two lanes.
        Harness withSplice = h;
        Splice s;
        s.id = u"s1"_s;
        s.label = u"S1"_s;
        s.points = {ConnectionPoint{}, ConnectionPoint{}}; // two spare points
        withSplice.splices.push_back(s);
        withSplice.schematic.placements[u"s1"_s] = SchematicPlacement{QPointF(100, 400), false, 0, {}};
        f.reset(withSplice);
        f.scene()->setCurrentSheet(QString(kDefaultSheetId));
        ConnectionPointsModel points(&f.document);
        points.setItem(SpliceRef{u"s1"_s});
        QVERIFY(points.setData(points.index(0, ConnectionPointsModel::Wired), u"B : 3"_s, Qt::EditRole));
        points.setItem(SpliceRef{u"s1"_s});
        QVERIFY(points.setData(points.index(1, ConnectionPointsModel::Wired), u"B : 4"_s, Qt::EditRole));
        const QString s1 = wireTo(h.connectors[1].id, 2);
        const QString s2 = wireTo(h.connectors[1].id, 3);
        QVERIFY(!s1.isEmpty() && !s2.isEmpty());
        QVERIFY(std::abs(f.scene()->wireItem(s1)->runX() - f.scene()->wireItem(s2)->runX()) >= 10 - 1e-6);

        // Paste: A, B and their wire copied and pasted beside the originals; the pasted wire,
        // with no stored route, gets a lane if it lands on another wire's run (here it does
        // not: the copies are 40 to the right and below), and the paste stays one undo step.
        Harness pair = h;
        pair.schematic.placements.erase(h.connectors[2].id);
        pair.schematic.placements.erase(h.connectors[3].id);
        pair.connectors.resize(2);
        f.reset(pair);
        type(0, 0, u"B : 1"_s);
        Selection all;
        all.connectors = {h.connectors[0].id, h.connectors[1].id};
        all.wires = {f.model()->harness().wires.front().id};
        f.selection.setSelection(all);
        f.view.copySelection();
        const int steps = f.document.undoStack()->index();
        f.view.paste();
        QCOMPARE(f.document.undoStack()->index(), steps + 1);
        QCOMPARE(f.model()->harness().wires.size(), size_t(2));
        const QString original = f.model()->harness().wires.front().id;
        const QString pasted = f.model()->harness().wires.back().id;
        QVERIFY(f.scene()->wireItem(pasted)->runX() != f.scene()->wireItem(original)->runX());
    }

    // Phase 11 item 7 step 2 (#15): with several pins selected, a drag from one of their
    // leads draws a wire from every selected pin, paired top to bottom as drawn, in one undo
    // step, each in its own lane. Hand-worked from the setup: A (4 pins) at (0,0), B (4 pins,
    // no circuit text) at (500,0), splice S1 at (400,400); rows are 20 apart.
    void multiWireDrag()
    {
        Fixture f;
        const qreal half = ConnectorItem::kStubLength / 2;
        Harness h;
        h.connectors = {makeConnector(u"A"_s, 4), makeConnector(u"B"_s, 4)};
        for (Pin &p : h.connectors[1].pins)
            p.circuitText.clear();
        const Splice splice{newId(), u"S1"_s, {}, {}};
        h.splices.push_back(splice);
        h.schematic.placements[h.connectors[0].id] = SchematicPlacement{QPointF(0, 0), false, 0, {}};
        h.schematic.placements[h.connectors[1].id] = SchematicPlacement{QPointF(500, 0), false, 0, {}};
        h.schematic.placements[splice.id] = SchematicPlacement{QPointF(400, 400), false, 0, {}};
        const QString aId = h.connectors[0].id, bId = h.connectors[1].id;
        auto pinA = [&](int i) { return h.connectors[0].pins[size_t(i)].id; };
        auto pinB = [&](int i) { return h.connectors[1].pins[size_t(i)].id; };
        // A's right lead on `row`, B's left lead on `row` (view coordinates).
        auto leadA = [&](int row) {
            ConnectorItem *a = f.scene()->connectorItem(aId);
            return f.toView(a->mapToScene(QPointF(ConnectorItem::kWidth + half, a->rowRect(row).center().y())));
        };
        auto leadB = [&](int row) {
            ConnectorItem *b = f.scene()->connectorItem(bId);
            return f.toView(b->mapToScene(QPointF(-half, b->rowRect(row).center().y())));
        };
        auto selectPins = [&](std::initializer_list<int> rows) {
            Selection selection;
            selection.connectors.insert(aId);
            for (int row : rows)
                selection.pins.insert(calc::pinKey(aId, pinA(row)));
            f.selection.setSelection(selection);
        };
        auto drag = [&](QPoint from, QPoint to) {
            QTest::mousePress(f.view.viewport(), Qt::LeftButton, {}, from);
            QTest::mouseMove(f.view.viewport(), from + QPoint(20, 0));
            QTest::mouseMove(f.view.viewport(), to);
            QTest::mouseRelease(f.view.viewport(), Qt::LeftButton, {}, to);
        };
        const auto &wires = f.model()->harness().wires;
        auto pinEnds = [&](size_t k) {
            return std::pair{std::get<PinRef>(wires[k].endA).pinId, std::get<PinRef>(wires[k].endB).pinId};
        };

        // A:1-3 dragged from A:1 to B:2: wires A1-B2, A2-B3, A3-B4.
        f.reset(h);
        selectPins({0, 1, 2});
        const int stackBefore = f.document.undoStack()->count();
        drag(leadA(0), leadB(1));
        QCOMPARE(wires.size(), size_t(3));
        QCOMPARE(pinEnds(0), (std::pair{pinA(0), pinB(1)}));
        QCOMPARE(pinEnds(1), (std::pair{pinA(1), pinB(2)}));
        QCOMPARE(pinEnds(2), (std::pair{pinA(2), pinB(3)}));
        // Circuit text copied to the empty pins, wires named after it, as for one wire.
        QCOMPARE(f.model()->find<Connector>(bId)->pins[1].circuitText, h.connectors[0].pins[0].circuitText);
        QCOMPARE(wires[2].name, h.connectors[0].pins[2].circuitText);
        // Lanes (#14 code, laid out as one group): the runs of A1-B2 (rows 0-1) and A2-B3
        // (rows 1-2) would meet end to end on one x and read as one line; neighbours never
        // share a run line (A1-B2 and A3-B4 do not meet, so they may).
        auto runOf = [&](size_t k) { return f.scene()->wireItem(wires[k].id)->runX(); };
        QVERIFY(runOf(0) != runOf(1));
        QVERIFY(runOf(1) != runOf(2));
        QCOMPARE(f.selection.selection().wires.size(), 3); // the new wires selected
        if (!imageDir().isEmpty())
            f.view.grab().save(imageDir() + u"/multi-wire.png"_s);
        // One undo step.
        QCOMPARE(f.document.undoStack()->count(), stackBefore + 1);
        f.document.undoStack()->undo();
        QVERIFY(wires.empty());
        QVERIFY(f.model()->find<Connector>(bId)->pins[1].circuitText.isEmpty());

        // Not enough pins (D11-7-2 a): to B:3 leaves 2 pins for 3 wires: nothing is added,
        // nothing goes on the undo stack, and the status bar says why.
        f.reset(h);
        selectPins({0, 1, 2});
        QSignalSpy status(&f.view, &SchematicView::statusMessage);
        const int stackRefused = f.document.undoStack()->count();
        // While over B:3 the preview is red.
        QTest::mousePress(f.view.viewport(), Qt::LeftButton, {}, leadA(0));
        QTest::mouseMove(f.view.viewport(), leadA(0) + QPoint(20, 0));
        QTest::mouseMove(f.view.viewport(), leadB(2));
        const auto *preview = [&]() -> const QGraphicsPathItem * {
            for (QGraphicsItem *item : f.scene()->items())
                if (item->type() == QGraphicsPathItem::Type && item->zValue() == 10)
                    return static_cast<QGraphicsPathItem *>(item);
            return nullptr;
        }();
        QVERIFY(preview);
        QCOMPARE(preview->pen().color(), QColor(Qt::red));
        QTest::mouseRelease(f.view.viewport(), Qt::LeftButton, {}, leadB(2));
        QVERIFY(wires.empty());
        QCOMPARE(f.document.undoStack()->count(), stackRefused);
        QVERIFY(!status.isEmpty());
        QVERIFY(status.last().first().toString().contains(u"Nothing was drawn"_s));

        // To a splice: every wire ends there.
        f.reset(h);
        selectPins({0, 1, 2});
        drag(leadA(1), f.toView(f.scene()->spliceItem(splice.id)->scenePos()));
        QCOMPARE(wires.size(), size_t(3));
        for (const Wire &w : wires)
            QCOMPARE(std::get<SpliceRef>(w.endB).spliceId, splice.id);

        // To empty space (D11-7-3 a): a flying lead per wire, a row (20) apart, top to bottom.
        f.reset(h);
        selectPins({0, 1, 2});
        drag(leadA(0), f.toView(QPointF(300, 500)));
        QCOMPARE(wires.size(), size_t(3));
        QCOMPARE(f.model()->harness().freeEnds.size(), size_t(3));
        for (size_t k = 0; k < 3; ++k) {
            const QString end = std::get<FreeEndRef>(wires[k].endB).freeEndId;
            QCOMPARE(f.model()->harness().schematic.placements.at(end).position, QPointF(300, 500 + 20 * qreal(k)));
            QCOMPARE(std::get<PinRef>(wires[k].endA).pinId, pinA(int(k)));
        }
        f.document.undoStack()->undo(); // one step, flying leads too
        QVERIFY(wires.empty());
        QVERIFY(f.model()->harness().freeEnds.empty());

        // Reverse Rows on A: A:4 is drawn at the top, so A:1-3 are drawn A3, A2, A1 and go to
        // B:1, B:2, B:3: no wire crosses another.
        h.connectors[0].schematicReverseRows = true;
        f.reset(h);
        selectPins({0, 1, 2});
        drag(leadA(0), leadB(0));
        QCOMPARE(wires.size(), size_t(3));
        QHash<QString, QString> pairs; // A pin -> B pin
        for (size_t k = 0; k < 3; ++k)
            pairs.insert(pinEnds(k).first, pinEnds(k).second);
        QCOMPARE(pairs.value(pinA(2)), pinB(0));
        QCOMPARE(pairs.value(pinA(1)), pinB(1));
        QCOMPARE(pairs.value(pinA(0)), pinB(2));
        if (!imageDir().isEmpty())
            f.view.grab().save(imageDir() + u"/multi-wire-reversed.png"_s);

        // A drag from a pin that is not selected still draws one wire.
        h.connectors[0].schematicReverseRows = false;
        f.reset(h);
        selectPins({0, 1});
        drag(leadA(3), leadB(3));
        QCOMPARE(wires.size(), size_t(1));
        QCOMPARE(pinEnds(0), (std::pair{pinA(3), pinB(3)}));
    }

    // B sits one row lower than A, so where one wire turns down its last leg is level with the
    // next wire's first: beside it on the wrong side they were drawn on one line.
    void neighbouringWiresDoNotOverlap()
    {
        QSettings().remove(u"preferences/newWireSpacing"_s);
        for (bool upperFirst : {true, false}) {
            Harness h;
            h.connectors = {makeConnector(u"A"_s, 3), makeConnector(u"B"_s, 3)};
            h.schematic.placements[h.connectors[0].id] = SchematicPlacement{QPointF(0, 0), false, 0, {}};
            h.schematic.placements[h.connectors[1].id] = SchematicPlacement{QPointF(500, ConnectorItem::kRowHeight), false, 0, {}};
            Fixture f;
            f.reset(h);
            for (int k = 0; k < 3; ++k) {
                const size_t row = size_t(upperFirst ? k : 2 - k);
                Wire w;
                w.id = u"w%1"_s.arg(row);
                w.endA = PinRef{h.connectors[0].id, h.connectors[0].pins[row].id};
                w.endB = PinRef{h.connectors[1].id, h.connectors[1].pins[row].id};
                f.document.undoStack()->push(addWire(f.model(), w, {}, u"Add"_s).release());
                if (auto lanes = newWireLanes(f.model(), {w.id}, u"Add"_s))
                    f.document.undoStack()->push(lanes.release());
            }
            // Each leg going down ends level with the next wire's start, so the upper wire has
            // to turn later than the one below it.
            auto run = [&](int row) { return f.scene()->wireItem(u"w%1"_s.arg(row))->runX(); };
            QVERIFY2(run(0) > run(1) && run(1) > run(2),
                     qPrintable(u"%1 %2 %3"_s.arg(run(0)).arg(run(1)).arg(run(2))));
        }
    }

    // The wire just drawn is still selected, with its handles on the splice's lead: dragging
    // from there again is a second wire. After a click on the wire it moves that wire's end.
    void nextWireFromTheSameLead()
    {
        Fixture f;
        Harness h;
        h.connectors = {makeConnector(u"A"_s, 3)};
        h.splices = {Splice{u"s"_s, u"S1"_s, {}, {}}};
        h.schematic.placements[h.connectors[0].id] = SchematicPlacement{QPointF(0, 0), false, 0, {}};
        h.schematic.placements[u"s"_s] = SchematicPlacement{QPointF(600, 100), false, 0, {}};
        f.reset(h);
        const ConnectorItem *a = f.scene()->connectorItem(h.connectors[0].id);
        auto drag = [&](const QPoint &from, const QPoint &to) {
            QTest::mousePress(f.view.viewport(), Qt::LeftButton, {}, from);
            QTest::mouseMove(f.view.viewport(), from + QPoint(-20, 0));
            QTest::mouseMove(f.view.viewport(), to);
            QTest::mouseRelease(f.view.viewport(), Qt::LeftButton, {}, to);
        };
        auto pin = [&](int row) {
            return f.toView(a->mapToScene(QPointF(ConnectorItem::kWidth + ConnectorItem::kStubLength / 2,
                                                  a->rowRect(row).center().y())));
        };
        const Anchor lead = f.scene()->spliceItem(u"s"_s)->anchor(WireLead::Left);
        const QPoint onLead = f.toView(lead.point + QPointF(3, 0));
        const auto &wires = f.model()->harness().wires;
        drag(onLead, pin(0));
        QCOMPARE(wires.size(), size_t(1));
        const Wire first = wires[0];
        drag(onLead, pin(1));
        QCOMPARE(wires.size(), size_t(2));
        QVERIFY(wires[0] == first);
        // Clicked, the wire shows its handles and that drag re-attaches it.
        const QPoint middle = f.toView(QPointF(f.scene()->wireItem(wires[1].id)->runX(),
                                               (lead.point.y() + a->mapToScene(a->rowRect(1).center()).y()) / 2));
        QTest::mouseClick(f.view.viewport(), Qt::LeftButton, {}, middle);
        QCOMPARE(f.selection.selection().wires.size(), 1);
        drag(onLead, pin(2));
        QCOMPARE(wires.size(), size_t(2));
    }

    // Delete with nothing to delete, or with Cancel in its question, changes nothing: no undo
    // step, no unsaved change, and redo still there.
    void deleteThatDeletesNothing()
    {
        Fixture f;
        f.reset(placedSample());
        f.document.undoStack()->push(removeItems(f.model(), {}, {}, {}, {u"w4"_s}).release());
        f.document.undoStack()->undo();
        f.document.undoStack()->setClean();
        f.selection.setSelection({});
        f.view.deleteSelection();
        QCOMPARE(f.document.undoStack()->count(), 1);
        QVERIFY(f.document.undoStack()->canRedo());
        QVERIFY(f.document.undoStack()->isClean());

        const Harness before = f.model()->harness();
        Selection s;
        s.connectors.insert(u"ecu"_s); // wired: it asks
        f.selection.setSelection(s);
        QTimer::singleShot(0, [] {
            auto *box = qobject_cast<QMessageBox *>(QApplication::activeModalWidget());
            QVERIFY(box);
            box->reject();
        });
        f.view.deleteSelection();
        QVERIFY(f.model()->harness() == before);
        QVERIFY(f.document.undoStack()->canRedo());
        QVERIFY(f.document.undoStack()->isClean());
    }

    // Select All on one sheet leaves the cables of the others alone.
    void selectAllLeavesOtherSheetsCables()
    {
        Fixture f;
        Harness h = placedSample();
        h.cables = {testing::cable(u"pair"_s, u"TP1"_s, {u"w1"_s, u"w4"_s})};
        f.reset(h);
        QString second;
        f.document.undoStack()->push(addSheet(f.model(), &second).release());
        f.scene()->setCurrentSheet(second);
        f.view.addSplice();
        f.view.selectAll();
        QVERIFY(f.selection.selection().cables.isEmpty());
        f.view.deleteSelection();
        QCOMPARE(f.model()->harness().cables.size(), size_t(1));
        QCOMPARE(f.model()->harness().splices.size(), h.splices.size());
        // On its own sheet it is selected with the rest.
        f.scene()->setCurrentSheet(kDefaultSheetId);
        f.view.selectAll();
        QCOMPARE(f.selection.selection().cables, QSet<QString>{u"pair"_s});
    }

    // Inserted twice without moving the view: side by side, on the grid.
    void insertedAssembliesDoNotStack()
    {
        Fixture f;
        f.reset(Harness{});
        Harness part;
        part.connectors = {makeConnector(u"P"_s, 2)};
        part.schematic.placements[part.connectors[0].id] = SchematicPlacement{QPointF(30, 70), false, 0, {}};
        f.view.insertAssembly(part);
        f.view.insertAssembly(part);
        const Harness &h = f.model()->harness();
        QCOMPARE(h.connectors.size(), size_t(2));
        QVERIFY(!f.scene()->connectorItem(h.connectors[0].id)->sceneBoundingRect().intersects(
            f.scene()->connectorItem(h.connectors[1].id)->sceneBoundingRect()));
        for (const Connector &c : h.connectors) {
            const QPointF p = f.model()->placement(c.id)->position;
            QCOMPARE(SchematicScene::snapped(p), p);
        }
    }

    // "Not wired: nothing is called ..." is about the connector it was typed on. Enter on a name
    // the list completes wires the pin at once.
    void wiredToMessageAndEnter()
    {
        Document document;
        document.model()->reset(placedSample());
        ConnectorPanel panel(&document);
        panel.resize(700, 700);
        panel.show();
        panel.setConnector(u"lamp"_s);
        auto *table = panel.findChild<QTableView *>();
        auto message = [&]() -> QLabel * {
            for (QLabel *label : panel.findChildren<QLabel *>())
                if (label->text().startsWith(u"Not wired"_s))
                    return label;
            return nullptr;
        };
        const QModelIndex cell = table->model()->index(0, PinTableModel::Wired);
        table->model()->setData(cell, u"NOWHERE : 9"_s);
        QVERIFY(message());
        QVERIFY(!message()->isHidden());
        panel.setConnector(u"ecu"_s);
        QVERIFY(message()->isHidden());

        document.model()->reset(placedSample());
        panel.setConnector(u"sensor"_s);
        const QModelIndex wired = table->model()->index(0, PinTableModel::Wired);
        table->setCurrentIndex(wired);
        table->edit(wired);
        auto *editor = table->findChild<QLineEdit *>();
        QVERIFY(editor && editor->completer());
        editor->selectAll();
        QTest::keyClicks(editor, u"S1"_s);
        QAbstractItemView *popup = editor->completer()->popup();
        QTRY_VERIFY(popup->isVisible());
        QTest::keyClick(popup, Qt::Key_Return);
        const auto onS1 = [&] {
            const auto &wires = document.model()->harness().wires;
            return std::any_of(wires.begin(), wires.end(), [](const Wire &w) {
                const auto *pin = std::get_if<PinRef>(&w.endA);
                const auto *other = std::get_if<PinRef>(&w.endB);
                const bool sensor = (pin && pin->pinId == u"sensor1"_s) || (other && other->pinId == u"sensor1"_s);
                return sensor && (std::holds_alternative<SpliceRef>(w.endA) || std::holds_alternative<SpliceRef>(w.endB));
            });
        };
        QTRY_VERIFY(onS1());
    }

    // Ctrl+Z with the cursor still in the field just used undoes that change; with typing not
    // entered yet it is the field's own.
    void undoFromAPropertiesField()
    {
        QSettings().clear();
        QDir(Autosave::recoveryDirectory()).removeRecursively();
        Theme theme;
        MainWindow window(&theme);
        auto *document = window.findChild<Document *>();
        auto *selection = window.findChild<SelectionModel *>();
        window.show();
        document->model()->reset(placedSample());
        Selection s;
        s.connectors.insert(u"ecu"_s);
        selection->setSelection(s);
        QVERIFY(QTest::qWaitForWindowActive(&window));
        auto *panel = window.findChild<ConnectorPanel *>();
        QLineEdit *label = nullptr;
        for (QLineEdit *edit : panel->findChildren<QLineEdit *>())
            if (edit->text() == u"ECU"_s)
                label = edit;
        QVERIFY(label);
        auto stored = [&] { return document->model()->find<Connector>(u"ecu"_s)->label; };
        label->setFocus();
        label->selectAll();
        QTest::keyClicks(label, u"DASH"_s);
        QTest::keyClick(label, Qt::Key_Z, Qt::ControlModifier); // typing: the field's own
        QCOMPARE(stored(), u"ECU"_s);
        QVERIFY(label->text() != u"DASH"_s);
        label->selectAll();
        QTest::keyClicks(label, u"DASH"_s);
        QTest::keyClick(label, Qt::Key_Return);
        QCOMPARE(stored(), u"DASH"_s);
        QVERIFY(label->hasFocus());
        // The Project panel shows which connector is selected.
        auto *tree = window.findChild<QTreeWidget *>();
        QVERIFY(tree->currentItem());
        QCOMPARE(tree->currentItem()->data(0, Qt::UserRole).toString(), u"ecu"_s);
        QTest::keyClick(label, Qt::Key_Z, Qt::ControlModifier);
        QCOMPARE(stored(), u"ECU"_s);
        QTest::keyClick(label, Qt::Key_Y, Qt::ControlModifier);
        QCOMPARE(stored(), u"DASH"_s);

        auto *count = panel->findChild<QSpinBox *>();
        for (QSpinBox *box : panel->findChildren<QSpinBox *>())
            if (box->accessibleName() == u"Pin count"_s)
                count = box;
        count->setFocus();
        const int pins = count->value();
        QTest::keyClick(count, Qt::Key_Up);
        QCOMPARE(int(document->model()->find<Connector>(u"ecu"_s)->pins.size()), pins + 1);
        QTest::keyClick(count, Qt::Key_Z, Qt::ControlModifier);
        QCOMPARE(int(document->model()->find<Connector>(u"ecu"_s)->pins.size()), pins);
        document->undoStack()->setClean();
    }

    void dragFromLeadCreatesWireAndCopiesCircuit()
    {
        Fixture f;
        Harness h;
        h.connectors = {makeConnector(u"A"_s, 3), makeConnector(u"B"_s, 3)};
        for (Pin &p : h.connectors[1].pins)
            p.circuitText.clear();
        Splice splice{newId(), u"S1"_s, {}, {}};
        h.splices.push_back(splice);
        h.schematic.placements[h.connectors[0].id] = SchematicPlacement{QPointF(0, 0), false, 0, {}};
        h.schematic.placements[h.connectors[1].id] = SchematicPlacement{QPointF(500, 0), false, 0, {}};
        h.schematic.placements[splice.id] = SchematicPlacement{QPointF(400, 300), false, 0, {}};
        f.reset(h);
        ConnectorItem *a = f.scene()->connectorItem(h.connectors[0].id);
        ConnectorItem *b = f.scene()->connectorItem(h.connectors[1].id);
        // Middle of A's right lead on row 1, middle of B's left lead on row 2.
        const qreal half = ConnectorItem::kStubLength / 2;
        const QPoint from = f.toView(a->mapToScene(QPointF(ConnectorItem::kWidth + half, a->rowRect(1).center().y())));
        const QPoint to = f.toView(b->mapToScene(QPointF(-half, b->rowRect(2).center().y())));
        QCOMPARE(a->hitTest(a->mapFromScene(f.view.mapToScene(from))).part, ConnectorItem::Part::PinStub);

        QTest::mousePress(f.view.viewport(), Qt::LeftButton, {}, from);
        QTest::mouseMove(f.view.viewport(), from + QPoint(20, 0));
        QTest::mouseMove(f.view.viewport(), to);
        QTest::mouseRelease(f.view.viewport(), Qt::LeftButton, {}, to);

        const auto &wires = f.model()->harness().wires;
        QCOMPARE(wires.size(), size_t(1));
        QCOMPARE(std::get<PinRef>(wires[0].endA).pinId, h.connectors[0].pins[1].id);
        QCOMPARE(std::get<PinRef>(wires[0].endB).pinId, h.connectors[1].pins[2].id);
        // "A circuit 2" copied to the empty pin B:3, and the wire is named after it.
        const QString circuit = h.connectors[0].pins[1].circuitText;
        QCOMPARE(f.model()->find<Connector>(h.connectors[1].id)->pins[2].circuitText, circuit);
        QCOMPARE(wires[0].name, circuit);
        // The wire attaches at the tips of the leads.
        const Anchor tip = f.scene()->endAnchor(wires[0], false);
        QCOMPARE(tip.point, a->mapToScene(QPointF(ConnectorItem::kWidth + ConnectorItem::kStubLength,
                                                  a->rowRect(1).center().y())));

        // One undo step removes the wire and the copied text.
        f.document.undoStack()->undo();
        QVERIFY(f.model()->harness().wires.empty());
        QVERIFY(f.model()->find<Connector>(h.connectors[1].id)->pins[2].circuitText.isEmpty());

        // A splice's lead starts a wire in the Select tool; its dot still moves it.
        SpliceItem *s = f.scene()->spliceItem(splice.id);
        const QPoint lead = f.toView(s->mapToScene(QPointF(SpliceItem::kRadius + 1 + half, 0)));
        QTest::mousePress(f.view.viewport(), Qt::LeftButton, {}, lead);
        QTest::mouseMove(f.view.viewport(), lead + QPoint(20, 0));
        QTest::mouseMove(f.view.viewport(), to);
        QTest::mouseRelease(f.view.viewport(), Qt::LeftButton, {}, to);
        QCOMPARE(f.model()->harness().wires.size(), size_t(1));
        QCOMPARE(std::get<SpliceRef>(f.model()->harness().wires[0].endA).spliceId, splice.id);

        f.selection.setSelection({}); // else the dot grabs the selected wire's end
        const QPoint dot = f.toView(s->scenePos());
        QTest::mousePress(f.view.viewport(), Qt::LeftButton, {}, dot);
        QTest::mouseMove(f.view.viewport(), dot + QPoint(20, 0));
        QTest::mouseMove(f.view.viewport(), dot + QPoint(100, 0));
        QTest::mouseRelease(f.view.viewport(), Qt::LeftButton, {}, dot + QPoint(100, 0));
        QCOMPARE(f.model()->harness().wires.size(), size_t(1));
        QVERIFY(f.model()->placement(splice.id)->position.x() > 400);
    }

    void circuitTextCopiesAndRenamesFollow()
    {
        Fixture f;
        Harness h;
        h.connectors = {makeConnector(u"A"_s, 1), makeConnector(u"B"_s, 1)};
        h.connectors[0].pins[0].circuitText.clear();
        h.connectors[1].pins[0].circuitText.clear();
        Wire w;
        w.id = newId();
        w.endA = PinRef{h.connectors[0].id, h.connectors[0].pins[0].id};
        w.endB = PinRef{h.connectors[1].id, h.connectors[1].pins[0].id};
        h.wires.push_back(w);
        f.reset(h);
        QUndoStack *stack = f.document.undoStack();
        auto circuitOf = [&](int c) { return f.model()->harness().connectors[size_t(c)].pins[0].circuitText; };

        // First text on A:1 -> the empty B:1 and the unnamed wire take it.
        Connector a = h.connectors[0];
        a.pins[0].circuitText = u"IGN"_s;
        stack->push(updateConnector(f.model(), a, u"Edit"_s).release());
        QCOMPARE(circuitOf(1), u"IGN"_s);
        QCOMPARE(f.model()->harness().wires[0].name, u"IGN"_s);

        // Renaming A afterwards follows: B:1 and the wire still had "IGN", so both take
        // "IGN SW", in the same undo step.
        a.pins[0].circuitText = u"IGN SW"_s;
        stack->push(updateConnector(f.model(), a, u"Edit"_s).release());
        QCOMPARE(circuitOf(0), u"IGN SW"_s);
        QCOMPARE(circuitOf(1), u"IGN SW"_s);
        QCOMPARE(f.model()->harness().wires[0].name, u"IGN SW"_s);

        // Clearing B:1 and typing new text there gives it its own text: clearing renames
        // nothing, and A:1 is not empty, so nothing is filled.
        Connector b = *f.model()->find<Connector>(h.connectors[1].id);
        b.pins[0].circuitText.clear();
        stack->push(updateConnector(f.model(), b, u"Edit"_s).release());
        b.pins[0].circuitText = u"IGN B"_s;
        stack->push(updateConnector(f.model(), b, u"Edit"_s).release());
        QCOMPARE(circuitOf(0), u"IGN SW"_s);
        QCOMPARE(circuitOf(1), u"IGN B"_s);
        QCOMPARE(f.model()->harness().wires[0].name, u"IGN SW"_s);

        // No change -> no command.
        QVERIFY(!updateConnector(f.model(), b, u"Edit"_s));

        for (int i = 0; i < 4; ++i)
            stack->undo();
        QVERIFY(f.model()->harness() == h);
    }

    void inlineEditingMovesDown()
    {
        Fixture f;
        Harness h;
        h.connectors = {makeConnector(u"A"_s, 3)};
        h.schematic.placements[h.connectors[0].id] = SchematicPlacement{};
        f.reset(h);
        ConnectorItem *item = f.scene()->connectorItem(h.connectors[0].id);
        QTest::mouseDClick(f.view.viewport(), Qt::LeftButton, {},
                           f.toView(item->mapToScene(item->labelCellRect(0).center())));
        auto *editor = f.view.viewport()->findChild<QLineEdit *>();
        QVERIFY(editor);
        editor->setText(u"X1"_s);
        QTest::keyClick(editor, Qt::Key_Return);
        QTest::qWait(1);
        QCOMPARE(f.model()->find<Connector>(h.connectors[0].id)->pins[0].label, u"X1"_s);
        // Editor moved to row 2 of the same column.
        QLineEdit *next = nullptr;
        for (auto *e : f.view.viewport()->findChildren<QLineEdit *>()) {
            if (e->isVisible())
                next = e;
        }
        QVERIFY(next);
        QCOMPARE(next->text(), h.connectors[0].pins[1].label);
        QTest::keyClick(next, Qt::Key_Escape);
    }

    void outlineMovesWhatIsInsideIt()
    {
        Fixture f;
        Harness h;
        h.connectors = {makeConnector(u"Wheel"_s, 2), makeConnector(u"ECU"_s, 2)};
        h.schematic.placements[h.connectors[0].id] = SchematicPlacement{QPointF(0, 0), false, 0, {}, {}};
        h.schematic.placements[h.connectors[1].id] = SchematicPlacement{QPointF(600, 0), false, 0, {}, {}};
        f.reset(h);
        const QString wheel = h.connectors[0].id;
        const QString ecu = h.connectors[1].id;

        // Outline around the selected Wheel connector, then its title.
        Selection s;
        s.connectors.insert(wheel);
        f.selection.setSelection(s);
        f.view.addOutline();
        QCOMPARE(f.model()->harness().notes.size(), size_t(1));
        const Note outline = f.model()->harness().notes[0];
        QVERIFY(outline.frameSize);
        const QRectF wheelRect = f.scene()->connectorItem(wheel)->sceneBoundingRect();
        QVERIFY(QRectF(outline.position, *outline.frameSize).contains(wheelRect));
        QVERIFY(!QRectF(outline.position, *outline.frameSize)
                     .intersects(f.scene()->connectorItem(ecu)->sceneBoundingRect()));
        QLineEdit *editor = nullptr;
        for (auto *e : f.view.viewport()->findChildren<QLineEdit *>()) {
            if (e->isVisible())
                editor = e;
        }
        QVERIFY(editor);
        editor->setText(u"Steering wheel"_s);
        QTest::keyClick(editor, Qt::Key_Return);
        QTest::qWait(1);
        QCOMPARE(f.model()->harness().notes[0].text, u"Steering wheel"_s);
        // Clearing an outline's title keeps the outline.
        auto clear = setNoteText(f.model(), outline.id, {});
        QVERIFY(clear);
        f.document.undoStack()->push(clear.release());
        QCOMPARE(f.model()->harness().notes.size(), size_t(1));
        QVERIFY(f.model()->harness().notes[0].text.isEmpty());
        f.document.undoStack()->undo();

        // Drag the outline by its left edge 100 right: the Wheel connector inside follows,
        // the ECU outside stays; one undo step puts both back.
        const QPointF edge = outline.position + QPointF(0, outline.frameSize->height() / 2);
        const QPointF wheelBefore = f.model()->placement(wheel)->position;
        const QPointF ecuBefore = f.model()->placement(ecu)->position;
        QTest::mousePress(f.view.viewport(), Qt::LeftButton, {}, f.toView(edge));
        QTest::mouseMove(f.view.viewport(), f.toView(edge + QPointF(30, 0)));
        QTest::mouseMove(f.view.viewport(), f.toView(edge + QPointF(100, 0)));
        QTest::mouseRelease(f.view.viewport(), Qt::LeftButton, {}, f.toView(edge + QPointF(100, 0)));
        QCOMPARE(f.model()->harness().notes[0].position, outline.position + QPointF(100, 0));
        QCOMPARE(f.model()->placement(wheel)->position, wheelBefore + QPointF(100, 0));
        QCOMPARE(f.model()->placement(ecu)->position, ecuBefore);
        f.document.undoStack()->undo();
        QCOMPARE(f.model()->harness().notes[0].position, outline.position);
        QCOMPARE(f.model()->placement(wheel)->position, wheelBefore);

        // Resize from the bottom-right handle (the outline is selected): 60 wider, 40 taller.
        Selection only;
        only.notes.insert(outline.id);
        f.selection.setSelection(only);
        const QSizeF size = *f.model()->harness().notes[0].frameSize;
        const QPointF corner = outline.position + QPointF(size.width(), size.height());
        QTest::mousePress(f.view.viewport(), Qt::LeftButton, {}, f.toView(corner));
        QTest::mouseMove(f.view.viewport(), f.toView(corner + QPointF(30, 20)));
        QTest::mouseMove(f.view.viewport(), f.toView(corner + QPointF(60, 40)));
        QTest::mouseRelease(f.view.viewport(), Qt::LeftButton, {}, f.toView(corner + QPointF(60, 40)));
        QCOMPARE(*f.model()->harness().notes[0].frameSize, size + QSizeF(60, 40));
        QCOMPARE(f.model()->harness().notes[0].position, outline.position); // only the size changed
    }

    void addGroundPlacesAGroundEyelet()
    {
        Fixture f;
        f.reset(Harness{});
        f.view.addFreeEnd(FreeEndKind::Eyelet, SchematicSymbol::Ground, u"GND"_s);
        QCOMPARE(f.model()->harness().freeEnds.size(), size_t(1));
        const FreeEnd end = f.model()->harness().freeEnds[0];
        QCOMPARE(end.kind, FreeEndKind::Eyelet);
        QCOMPARE(end.symbol, SchematicSymbol::Ground);
        QCOMPARE(end.label, u"GND"_s);
        // The symbol hangs below the eyelet and can be grabbed there.
        FreeEndItem *item = f.scene()->freeEndItem(end.id);
        QVERIFY(item->shape().contains(QPointF(0, FreeEndItem::kHalfWidth + 12)));
        FreeEnd plain = end;
        plain.symbol = SchematicSymbol::None;
        f.document.undoStack()->push(new UpdateEntityCommand<FreeEnd>(f.model(), plain, u"Edit"_s));
        QVERIFY(!item->shape().contains(QPointF(0, FreeEndItem::kHalfWidth + 12)));
    }

    void circuitTextSuggestionsAreOptional()
    {
        Fixture f;
        Harness h;
        h.connectors = {makeConnector(u"A"_s, 2)};
        h.connectors[0].pins[0].circuitText = u"IGN"_s;
        h.connectors[0].pins[1].circuitText.clear();
        h.schematic.placements[h.connectors[0].id] = SchematicPlacement{};
        f.reset(h);
        ConnectorItem *item = f.scene()->connectorItem(h.connectors[0].id);
        auto openCircuitCell = [&] {
            QTest::mouseDClick(f.view.viewport(), Qt::LeftButton, {},
                               f.toView(item->mapToScene(item->circuitCellRect(1).center())));
            QLineEdit *editor = nullptr;
            for (auto *e : f.view.viewport()->findChildren<QLineEdit *>()) {
                if (e->isVisible())
                    editor = e;
            }
            return editor;
        };

        // Off by default: no list.
        QVERIFY(!preferences::circuitSuggestions());
        QLineEdit *editor = openCircuitCell();
        QVERIFY(editor);
        QVERIFY(!editor->completer());
        QTest::keyClick(editor, Qt::Key_Escape);
        QTest::qWait(1);

        // On: the quick choices first, then the texts in the harness ("IGN"); "gnd" in the
        // defaults list is the same as "GND" and is offered once.
        preferences::setCircuitSuggestions(true);
        preferences::setCircuitSuggestionDefaults({u"12V+"_s, u"GND"_s, u"gnd"_s});
        QCOMPARE(preferences::circuitSuggestionsFor(f.model()->harness()),
                 (QStringList{u"12V+"_s, u"GND"_s, u"IGN"_s}));
        editor = openCircuitCell();
        QVERIFY(editor);
        QVERIFY(editor->completer());
        editor->setText(u"GND"_s);
        QTest::keyClick(editor, Qt::Key_Return);
        QTest::qWait(1);
        QCOMPARE(f.model()->find<Connector>(h.connectors[0].id)->pins[1].circuitText, u"GND"_s);
        for (auto *e : f.view.viewport()->findChildren<QLineEdit *>())
            e->hide();
        preferences::setCircuitSuggestions(false);
        QSettings().remove(u"preferences/circuitSuggestionDefaults"_s);
    }

    void deleteConnectorRemovesWiresAndUndoRestoresOrder()
    {
        Fixture f;
        f.reset(ecuHarness(8, 2, 4));
        const Harness before = f.model()->harness();
        const QString j1 = before.connectors[1].id;
        f.document.undoStack()->push(removeItems(f.model(), {j1}, {}, {}, {}).release());
        QCOMPARE(f.model()->harness().connectors.size(), size_t(2));
        QCOMPARE(f.model()->harness().wires.size(), size_t(4));
        f.document.undoStack()->undo();
        QVERIFY(f.model()->harness() == before);
        f.document.undoStack()->redo();
        f.document.undoStack()->undo();
        QVERIFY(f.model()->harness() == before);
    }

    // Cutting a factory wire and splicing an add-on into it (ECU at x 0, SENSOR at x 600).
    void cutWireThenSpliceTheCutEnds()
    {
        Fixture f;
        Harness start = placedSample();
        start.wires[0].factory = true; // w1: ECU 1 to SENSOR 1
        start.wires[0].routeSegmentIds = {u"seg1"_s, u"seg2"_s};
        f.reset(start);
        const Harness before = f.model()->harness();
        auto loadable = [&] {
            QString error;
            QVERIFY2(io::deserializeHarness(io::serializeHarness(f.model()->harness()), &error), qPrintable(error));
        };

        f.view.cutWireAt(u"w1"_s, QPointF(300, 40), std::nullopt);
        const Harness &h = f.model()->harness();
        QCOMPARE(h.wires.size(), before.wires.size() + 1);
        const Wire &first = *f.model()->find<Wire>(u"w1"_s);
        const Wire &second = h.wires.back();
        QCOMPARE(first.endA, before.wires[0].endA);
        QCOMPARE(second.endB, before.wires[0].endB);
        QVERIFY(first.routeSegmentIds.empty()); // each piece routes on its own
        QVERIFY(second.factory);                // both pieces stay factory wires
        QVERIFY(!second.circuitId.isEmpty());
        QVERIFY(second.circuitId != first.circuitId);
        const QString cutA = std::get<FreeEndRef>(first.endB).freeEndId;
        const QString cutB = std::get<FreeEndRef>(second.endA).freeEndId;
        QCOMPARE(f.model()->find<FreeEnd>(cutA)->kind, FreeEndKind::Cut);
        QCOMPARE(f.model()->find<FreeEnd>(cutB)->kind, FreeEndKind::Cut);
        QCOMPARE(f.model()->find<FreeEnd>(cutA)->pairedCutId, cutB); // the two ends know each other
        QCOMPARE(f.model()->find<FreeEnd>(cutB)->pairedCutId, cutA);
        // End A's cut end is on end A's (ECU's) side of the cut.
        QVERIFY(f.model()->placement(cutA)->position.x() < 300);
        QVERIFY(f.model()->placement(cutB)->position.x() > 300);
        QCOMPARE(f.selection.selection().wires, (QSet<QString>{u"w1"_s, second.id}));
        loadable();

        // One cut end becomes a splice where it was; the other piece is re-attached to it,
        // which removes its now unused cut end.
        const QPointF cutAPosition = f.model()->placement(cutA)->position;
        f.view.replaceWithSplice(cutA);
        QVERIFY(!f.model()->find<FreeEnd>(cutA));
        QCOMPARE(h.splices.size(), before.splices.size() + 1);
        const QString spliceId = h.splices.back().id;
        QCOMPARE(h.splices.back().label, u"S2"_s);
        QCOMPARE(f.model()->find<Wire>(u"w1"_s)->endB, WireEnd(SpliceRef{spliceId}));
        QCOMPARE(f.model()->placement(spliceId)->position, cutAPosition);
        f.document.undoStack()->push(setWireEnd(f.model(), second.id, false, SpliceRef{spliceId}).release());
        QVERIFY(!f.model()->find<FreeEnd>(cutB));
        QCOMPARE(h.freeEnds.size(), before.freeEnds.size());
        loadable();

        for (int i = 0; i < 3; ++i)
            f.document.undoStack()->undo();
        QVERIFY(f.model()->harness() == before);
        for (int i = 0; i < 3; ++i)
            f.document.undoStack()->redo();
        QVERIFY(!f.model()->find<FreeEnd>(cutB));
    }

    // Selected wires become a twisted cable, drawn as one bundle along the route past their
    // leads when they all run between the same two items; a shield wire gets loose ends to attach; deleting the
    // cable only ungroups.
    // A wire on a pin between a cable's conductors, not in the cable, is not hidden under the
    // bundle (hands-on test: J3/J4 LIN looked twisted in with the CAN pair).
    void cableKeepsOffOtherWires()
    {
        Fixture f;
        Harness h = ecuHarness(3, 1, 3); // ECU 1..3 to J1 1..3
        h.schematic.placements[h.connectors[1].id].position = QPointF(600, 30);
        Cable can;
        can.id = u"can"_s;
        can.wireIds = {h.wires[0].id, h.wires[2].id}; // pins 1 and 3; pin 2 is LIN
        h.cables = {can};
        f.reset(h);
        const CableItem *item = f.scene()->cableItem(u"can"_s);
        QVERIFY(item && item->bundle());
        const WireItem *lin = f.scene()->wireItem(h.wires[1].id);
        QCOMPARE(lin->leadsOnly(), 0.0);
        const QPainterPath &path = item->bundle()->path;
        // Level with pin 1 at both ends (the nearest conductor pin to the middle, first in
        // the cable), 20 above LIN's legs at pin 2.
        QCOMPARE(path.pointAtPercent(0).y(), f.scene()->wireItem(h.wires[0].id)->anchorA().point.y());
        QCOMPARE(path.pointAtPercent(1).y(), f.scene()->wireItem(h.wires[0].id)->anchorB().point.y());
        QCOMPARE(lin->anchorA().point.y() - path.pointAtPercent(0).y(), qreal(ConnectorItem::kRowHeight));
        // J1 sits 30 lower: the bundle's and LIN's vertical runs overlap in height, so not
        // at one x.
        qreal bundleRun = 0; // x where the path is halfway down
        const qreal midY = (path.pointAtPercent(0).y() + path.pointAtPercent(1).y()) / 2;
        for (int k = 0; k <= 1000; ++k) {
            const QPointF p = path.pointAtPercent(path.percentAtLength(path.length() * k / 1000));
            if (std::abs(p.y() - midY) < 1)
                bundleRun = p.x();
        }
        QVERIFY2(std::abs(bundleRun - lin->runX()) > item->bundle()->radius + WireItem::kPenWidth,
                 qPrintable(u"bundle run %1, LIN run %2"_s.arg(bundleRun).arg(lin->runX())));
    }

    // A CAN bus with splices: each wire of a pair goes to its own splice, and the splices sit
    // at different places, so the pair's ends are not on one item side at one x (hands-on
    // test: TP1/TP2/TP3 drawn as tags, no twist). Each pair is still one twisted bundle;
    // each strand runs from its own lead, straight out to where the bundle starts.
    void cableBetweenSplicesIsTwisted_data()
    {
        QTest::addColumn<WireLead>("spliceLead"); // how the wires meet the splices
        QTest::newRow("on the splice leads") << WireLead::Left;
        QTest::newRow("on the splice dots") << WireLead::Auto;
    }
    void cableBetweenSplicesIsTwisted()
    {
        QFETCH(WireLead, spliceLead);
        Fixture f;
        f.reset(canBusHarness(spliceLead));
        if (!imageDir().isEmpty()) {
            f.view.resetTransform();
            f.view.centerOn(QPointF(650, -120));
            f.view.grab().save(imageDir() + u"/schematic-cable-splices-%1.png"_s.arg(int(spliceLead)));
        }

        for (const QString &cableId : {u"in"_s, u"onward"_s, u"up"_s}) {
            const CableItem *item = f.scene()->cableItem(cableId);
            QVERIFY(item);
            QVERIFY2(item->bundle(), qPrintable(cableId + u" has no twisted bundle"_s));
            QVERIFY(item->tags().empty());
            const CableItem::Bundle &bundle = *item->bundle();
            QCOMPARE(bundle.lanes.size(), size_t(2));
            for (size_t i = 0; i < bundle.lanes.size(); ++i) {
                const WireItem *w = f.scene()->wireItem(bundle.lanes[i].wireId);
                QCOMPARE(w->leadsOnly(), CableItem::kLeadLength);
                // Where the wire's own drawn lead stops at each end: kLeadLength out of a pin
                // or splice lead; on a splice dot, the dot itself (the wire draws nothing there).
                auto leadEnd = [](const Anchor &end) {
                    return end.point + QPointF(end.direction * CableItem::kLeadLength, 0);
                };
                const QPointF first = bundle.strands[i].points.front();
                const QPointF last = bundle.strands[i].points.back();
                // End A of the bundle is end A of its first conductor; both pairs run in wire order.
                QVERIFY2(QLineF(first, leadEnd(w->anchorA())).length() < 0.01,
                         qPrintable(u"%1 strand starts at %2,%3"_s.arg(w->wire().id).arg(first.x()).arg(first.y())));
                QVERIFY2(QLineF(last, leadEnd(w->anchorB())).length() < 0.01,
                         qPrintable(u"%1 strand ends at %2,%3"_s.arg(w->wire().id).arg(last.x()).arg(last.y())));
            }
        }

        // TP2 and TP3 both leave S1/S2 for the same side: they take different levels out of
        // the splices and different runs, so neither bundle lies on the other, and no label
        // is printed over another label or over another bundle.
        const CableItem::Bundle &tp2 = *f.scene()->cableItem(u"onward"_s)->bundle();
        const CableItem::Bundle &tp3 = *f.scene()->cableItem(u"up"_s)->bundle();
        const qreal apart = tp2.radius + tp3.radius;
        QVERIFY2(std::abs(tp2.startA.y() - tp3.startA.y()) >= apart,
                 qPrintable(u"levels %1 and %2"_s.arg(tp2.startA.y()).arg(tp3.startA.y())));
        QVERIFY2(std::abs(tp2.run - tp3.run) >= apart, qPrintable(u"runs %1 and %2"_s.arg(tp2.run).arg(tp3.run)));
        // Nor do they cross: TP3, going up further, keeps inside TP2.
        QCOMPARE(CableItem::crossings(tp2, tp3), 0);
        std::vector<std::pair<QString, QRectF>> labels;
        for (const QString &cableId : {u"in"_s, u"onward"_s, u"up"_s}) {
            for (const QRectF &r : f.scene()->cableItem(cableId)->labelRects())
                labels.emplace_back(cableId, r);
        }
        QCOMPARE(labels.size(), size_t(6));
        for (size_t i = 0; i < labels.size(); ++i) {
            for (size_t j = i + 1; j < labels.size(); ++j)
                QVERIFY2(!labels[i].second.intersects(labels[j].second),
                         qPrintable(labels[i].first + u" label over "_s + labels[j].first));
        }
        // Nor over the other pair's bundle.
        for (const auto &[label, bundle] : {std::pair{u"up"_s, &tp2}, std::pair{u"onward"_s, &tp3}}) {
            QPainterPathStroker stroker;
            stroker.setWidth(2 * bundle->radius);
            const QPainterPath area = stroker.createStroke(bundle->path);
            for (const QRectF &r : f.scene()->cableItem(label)->labelRects())
                QVERIFY2(!area.intersects(r), qPrintable(label + u" label over the other bundle"_s));
        }
    }

    // Strands of a twist: angle 2*pi*(turns + i/n), offset -cos, in front where sin > 0.
    void twistStrands()
    {
        auto near = [](qreal a, qreal b) { return std::abs(a - b) < 1e-9; };
        // Pair at the start: strand 0 at 0 (cos 1, top), strand 1 at pi (cos -1, bottom).
        QVERIFY(near(twistAt(0, 2, 0).offset, -1));
        QVERIFY(near(twistAt(1, 2, 0).offset, 1));
        // A quarter turn on: strand 0 at pi/2 (middle, in front), strand 1 at 3pi/2 (middle,
        // behind): they cross with one over the other.
        QVERIFY(near(twistAt(0, 2, 0.25).offset, 0));
        QVERIFY(twistAt(0, 2, 0.25).front);
        QVERIFY(near(twistAt(1, 2, 0.25).offset, 0));
        QVERIFY(!twistAt(1, 2, 0.25).front);
        // Half a turn: the pair has swapped sides.
        QVERIFY(near(twistAt(0, 2, 0.5).offset, 1));
        // Five strands: strand 1 at 2pi/5 (72 degrees), offset -cos 72 = -0.309017, in front.
        QVERIFY(std::abs(twistAt(1, 5, 0).offset + 0.309017) < 1e-6);
        QVERIFY(twistAt(1, 5, 0).front);
        // Strand 3 at 6pi/5 (216 degrees), offset -cos 216 = 0.809017, behind.
        QVERIFY(std::abs(twistAt(3, 5, 0).offset - 0.809017) < 1e-6);
        QVERIFY(!twistAt(3, 5, 0).front);
    }

    void cablesOnTheSchematic()
    {
        Fixture f;
        f.reset(placedSample()); // w1 ECU 1 - SENSOR 1, w4 ECU 3 - SENSOR 2, w5 ECU 4 - LAMP 1
        const Harness before = f.model()->harness();
        QUndoStack *stack = f.document.undoStack();
        auto loadable = [&] {
            QString error;
            QVERIFY2(io::deserializeHarness(io::serializeHarness(f.model()->harness()), &error), qPrintable(error));
        };

        Selection one;
        one.wires = {u"w1"_s};
        f.selection.setSelection(one);
        QVERIFY(!f.view.makeCableFromSelection()); // one wire is not a cable

        Selection pair;
        pair.wires = {u"w4"_s, u"w1"_s};
        f.selection.setSelection(pair);
        {
            // A right-click on one selected wire keeps both selected for the context menu.
            const WireItem *w1 = f.scene()->wireItem(u"w1"_s);
            const QPoint onW1 = f.toView({w1->runX(), w1->sceneBoundingRect().center().y()});
            QTest::mousePress(f.view.viewport(), Qt::RightButton, {}, onW1);
            QTest::mouseRelease(f.view.viewport(), Qt::RightButton, {}, onW1);
            QCOMPARE(f.selection.selection().wires, pair.wires);
        }
        QVERIFY(f.view.makeCableFromSelection());
        QCOMPARE(f.model()->harness().cables.size(), size_t(1));
        const Cable cable = f.model()->harness().cables[0];
        QCOMPARE(cable.label, u"TP1"_s);
        QVERIFY(cable.twisted);
        QCOMPARE(cable.wireIds, (std::vector<QString>{u"w1"_s, u"w4"_s})); // model order
        QCOMPARE(f.selection.selection().cables, QSet<QString>{cable.id});
        CableItem *item = f.scene()->cableItem(cable.id);
        QVERIFY(item && item->isSelected());
        // ECU 1 and 3 (not side by side: 40 apart) leave ECU's right side, and SENSOR 1 and 2
        // its left side: one twisted bundle from the end of the leads at ECU to those at
        // SENSOR.
        QVERIFY(item->bundle());
        QVERIFY(item->tags().empty());
        const WireItem *w1 = f.scene()->wireItem(u"w1"_s);
        const WireItem *w4 = f.scene()->wireItem(u"w4"_s);
        auto bundleEnds = [&] {
            const QPainterPath &path = item->bundle()->path;
            return std::pair{path.pointAtPercent(0), path.pointAtPercent(1)};
        };
        {
            const CableItem::Bundle &bundle = *item->bundle();
            QCOMPARE(bundle.lanes.size(), size_t(2));
            QCOMPARE(bundle.lanes[0].wireId, u"w1"_s);
            QCOMPARE(bundle.lanes[1].yA - bundle.lanes[0].yA, 2 * ConnectorItem::kRowHeight);
            QCOMPARE(bundle.lanes[0].baseColor, w1->wire().baseColor);
            // Starts kLeadLength out of ECU, level with w1's pin (ECU 1 and 3 are equally
            // near the middle, w1 first), not with pin 2 between them, which has a wire of
            // its own.
            const auto [start, end] = bundleEnds();
            QCOMPARE(start.x(), w1->anchorA().point.x() + CableItem::kLeadLength);
            QCOMPARE(start.y(), w1->anchorA().point.y());
            QCOMPARE(end.x(), w1->anchorB().point.x() - CableItem::kLeadLength);
            // Each strand leaves its lead at the lead's height and ends on its other lead.
            QCOMPARE(bundle.strands[1].points.front().y(), w4->anchorA().point.y());
            QCOMPARE(bundle.strands[1].points.back().y(), w4->anchorB().point.y());
        }
        // The conductors draw only their leads; other wires draw all of themselves.
        QCOMPARE(w1->leadsOnly(), CableItem::kLeadLength);
        QCOMPARE(w4->leadsOnly(), CableItem::kLeadLength);
        QCOMPARE(f.scene()->wireItem(u"w5"_s)->leadsOnly(), 0.0);
        QVERIFY(!w1->contains(QPointF(w1->runX(), w1->sceneBoundingRect().center().y())));
        loadable();

        // Moving SENSOR keeps the marks on the leads.
        SchematicPlacement moved = *f.model()->placement(u"sensor"_s);
        moved.position += QPointF(100, 40);
        stack->push(new SetPlacementsCommand(f.model(), {{u"sensor"_s, moved}}, {}));
        QCOMPARE(bundleEnds().second.x(), w1->anchorB().point.x() - CableItem::kLeadLength);

        // A shield wire between two bare ends, drawn dotted.
        QVERIFY(f.view.addShieldWire(cable.id));
        const Cable &shielded = *f.model()->find<Cable>(cable.id);
        QVERIFY(shielded.shielded());
        const Wire &shield = *f.model()->find<Wire>(shielded.shieldWireId);
        QCOMPARE(shield.name, u"TP1 shield"_s);
        QCOMPARE(f.model()->find<FreeEnd>(std::get<FreeEndRef>(shield.endA).freeEndId)->kind, FreeEndKind::Bare);
        QVERIFY(f.scene()->wireItem(shield.id)->isShield());
        QVERIFY(!f.scene()->wireItem(u"w1"_s)->isShield());
        QCOMPARE(f.selection.selection().wires, QSet<QString>{shield.id});
        QVERIFY(!f.view.addShieldWire(cable.id)); // one shield only
        loadable();
        // Removing the shield takes its unused bare ends along.
        stack->push(removeShieldWire(f.model(), cable.id).release());
        QVERIFY(!f.model()->find<Cable>(cable.id)->shielded());
        QCOMPARE(f.model()->harness().freeEnds.size(), before.freeEnds.size());
        stack->undo();
        QVERIFY(f.scene()->wireItem(f.model()->find<Cable>(cable.id)->shieldWireId)->isShield());

        // Conductors that do not run between the same two items get a tag on each end.
        Selection apart;
        apart.wires = {u"w1"_s, u"w5"_s};
        f.selection.setSelection(apart);
        QVERIFY(f.view.makeCableFromSelection());
        const QString apartId = *f.selection.selection().cables.begin();
        QVERIFY(!f.scene()->cableItem(apartId)->bundle());
        QCOMPARE(f.scene()->cableItem(apartId)->tags().size(), size_t(4));
        QCOMPARE(f.model()->find<Cable>(apartId)->label, u"TP2"_s);

        // Deleting a cable ungroups it: the wires stay.
        f.view.deleteSelection();
        QVERIFY(!f.model()->find<Cable>(apartId));
        QVERIFY(!f.scene()->cableItem(apartId));
        QCOMPARE(f.scene()->wireItem(u"w5"_s)->leadsOnly(), 0.0);
        QCOMPARE(f.model()->harness().wires.size(), before.wires.size() + 1); // + the shield
        loadable();

        while (stack->canUndo())
            stack->undo();
        QVERIFY(f.model()->harness() == before);
        QVERIFY(!f.scene()->cableItem(cable.id));
    }

    // A cut on a routed wire puts both cut ends at one point in the loom, so an add-on drawn
    // from either cut end routes through the cut (hands-on test: two points, "not routed").
    void cutWireIntoTheLoom()
    {
        Fixture f;
        f.reset(placedSample()); // w1: ecu(n1) --seg1 300-- n2 --seg2 450-- sensor(n3)
        const Harness before = f.model()->harness();
        const Harness &h = f.model()->harness();
        auto loadable = [&] {
            QString error;
            QVERIFY2(io::deserializeHarness(io::serializeHarness(h), &error), qPrintable(error));
        };
        auto cutNode = [&]() -> const LayoutNode * {
            for (const LayoutNode &n : h.layoutNodes) {
                if (!n.sharedRefIds.empty())
                    return &n;
            }
            return nullptr;
        };

        // Not strictly inside the route (its full 750 mm), or on a connector: nothing changes.
        QVERIFY(!f.view.cutWireAt(u"w1"_s, QPointF(300, 40), SchematicView::CutPosition{false, 750}));
        QVERIFY(!f.view.cutWireAt(u"w1"_s, QPointF(300, 40), SchematicView::CutPosition{false, 0}));
        QVERIFY(h == before);

        // 500 mm from ECU: 300 along seg1, then 200 into seg2 (450 = 200 + 250).
        QVERIFY(f.view.cutWireAt(u"w1"_s, QPointF(300, 40), SchematicView::CutPosition{false, 500}));
        const Wire &first = *f.model()->find<Wire>(u"w1"_s);
        const Wire &second = h.wires.back();
        const QString cutA = std::get<FreeEndRef>(first.endB).freeEndId;
        const QString cutB = std::get<FreeEndRef>(second.endA).freeEndId;
        const LayoutNode *cut = cutNode();
        QVERIFY(cut);
        QCOMPARE(cut->type, LayoutNodeType::FlyingLead);
        QCOMPARE(cut->refId, cutA);
        QCOMPARE(cut->sharedRefIds, std::vector<QString>{cutB});
        QCOMPARE(h.layoutSegments.size(), before.layoutSegments.size() + 1);
        QCOMPARE(f.model()->find<LayoutSegment>(u"seg2"_s)->lengthMm, 200.0);
        QCOMPARE(h.layoutSegments.back().lengthMm, 250.0);
        // Each piece routes to the cut: 300 + 200 = 500 and 250.
        const calc::LayoutGraph graph(h);
        QCOMPARE(calc::wireLength(h, graph, first).baseMm, 500.0);
        QCOMPARE(calc::wireLength(h, graph, second).baseMm, 250.0);
        loadable();
        f.document.undoStack()->undo(); // one undo step
        QVERIFY(h == before);

        // 100 mm from SENSOR (end B): seg2 keeps 350 from n2, 100 from the cut to SENSOR.
        QVERIFY(f.view.cutWireAt(u"w1"_s, QPointF(300, 40), SchematicView::CutPosition{true, 100}));
        QCOMPARE(f.model()->find<LayoutSegment>(u"seg2"_s)->lengthMm, 350.0);
        QCOMPARE(h.layoutSegments.back().lengthMm, 100.0);
        loadable();
        f.document.undoStack()->undo();

        // 300 mm from ECU is the fork n2: the cut takes its place, no new segment.
        QVERIFY(f.view.cutWireAt(u"w1"_s, QPointF(300, 40), SchematicView::CutPosition{false, 300}));
        cut = cutNode();
        QVERIFY(cut);
        QCOMPARE(cut->id, u"n2"_s);
        QCOMPARE(h.layoutSegments.size(), before.layoutSegments.size());
        loadable();

        // An add-on wire from cut end A to the lamp, placed off the cut point, routes through it.
        const QString cutPoint = cut->id;
        const QString newCutA = cut->refId; // ids are new for each cut
        f.document.undoStack()->push(
            addWire(f.model(), testing::wire(u"addon"_s, FreeEndRef{newCutA}, PinRef{u"lamp"_s, u"lamp1"_s}), {}, {})
                .release());
        LayoutNode lamp = testing::node(u"n9"_s, LayoutNodeType::Connector, u"lamp"_s);
        f.document.undoStack()->push(new AddEntityCommand<LayoutNode>(f.model(), lamp, {}, {}));
        f.document.undoStack()->push(new AddEntityCommand<LayoutSegment>(
            f.model(), testing::segment(u"seg9"_s, cutPoint, u"n9"_s, 500), {}, {}));
        const calc::WireLength addon = calc::wireLength(h, calc::LayoutGraph(h), *f.model()->find<Wire>(u"addon"_s));
        QCOMPARE(addon.status, calc::RouteStatus::Ok);
        QCOMPARE(addon.baseMm, 500.0);
    }

    // A wire keeps the splice lead it was drawn from or dropped on, even when it heads off to
    // the other side (several wires on one side of a splice, connectors on both sides).
    // Hands-on request: clicking a wire lights its whole circuit through the splices, and only
    // that: in the CAN bus, CAN low (lo1, S2, lo2, lo3, J1/J2/J3 pin 2) stays bright, CAN high
    // and the CAN high strands twisted in each pair are dimmed.
    void selectedWireLightsItsCircuit()
    {
        Fixture f;
        f.reset(canBusHarness(WireLead::Left));
        Highlighter highlighter(f.model(), &f.selection);
        highlighter.setEnabled(true);
        Selection selected;
        selected.wires = {u"lo1"_s};
        f.selection.setSelection(selected);
        QTRY_VERIFY(highlighter.current());
        f.scene()->setHighlight(highlighter.current());
        SchematicScene *scene = f.scene();
        for (const QString &id : {u"lo1"_s, u"lo2"_s, u"lo3"_s})
            QCOMPARE(scene->wireItem(id)->opacity(), 1.0);
        for (const QString &id : {u"hi1"_s, u"hi2"_s, u"hi3"_s})
            QVERIFY(scene->wireItem(id)->opacity() < 0.5);
        QCOMPARE(highlighter.current()->splices, QSet<QString>{u"s2"_s});
        const Harness &h = f.model()->harness();
        QCOMPARE(highlighter.current()->pins,
                 (QSet<QString>{calc::pinKey(h.connectors[0].id, h.connectors[0].pins[1].id),
                                calc::pinKey(h.connectors[1].id, h.connectors[1].pins[1].id),
                                calc::pinKey(h.connectors[2].id, h.connectors[2].pins[1].id)}));
        // Every pair carries some of the circuit, so each stays bright, with its CAN high strand
        // dimmed.
        for (const auto &[cableId, hi, lo] : {std::tuple{u"in"_s, u"hi1"_s, u"lo1"_s},
                                              std::tuple{u"onward"_s, u"hi2"_s, u"lo2"_s},
                                              std::tuple{u"up"_s, u"hi3"_s, u"lo3"_s}}) {
            const CableItem *cable = scene->cableItem(cableId);
            QCOMPARE(cable->opacity(), 1.0);
            QVERIFY(cable->isWireDimmed(hi));
            QVERIFY(!cable->isWireDimmed(lo));
        }
        // And drawn so: TP1's bundle has far fewer strong orange pixels than without the
        // highlight, its yellow about as many.
        auto colorCounts = [&] {
            const QRectF area = scene->cableItem(u"in"_s)->sceneBoundingRect();
            QImage image(area.size().toSize() * 2, QImage::Format_ARGB32);
            image.fill(Qt::white);
            QPainter painter(&image);
            scene->render(&painter, QRectF(image.rect()), area);
            painter.end();
            int orange = 0, yellow = 0;
            for (int y = 0; y < image.height(); ++y) {
                for (int x = 0; x < image.width(); ++x) {
                    const QColor c = image.pixelColor(x, y);
                    if (c.red() > 200 && c.blue() < 90) {
                        if (c.green() > 90 && c.green() < 170)
                            ++orange;
                        else if (c.green() > 185)
                            ++yellow;
                    }
                }
            }
            return std::pair{orange, yellow};
        };
        const auto [orangeLit, yellowLit] = colorCounts();
        f.scene()->setHighlight(std::nullopt);
        const auto [orangeAll, yellowAll] = colorCounts();
        f.scene()->setHighlight(highlighter.current());
        QVERIFY2(orangeAll > 100 && orangeLit * 4 < orangeAll,
                 qPrintable(u"orange %1 lit vs %2 plain"_s.arg(orangeLit).arg(orangeAll)));
        QVERIFY2(yellowLit * 10 > yellowAll * 8, qPrintable(u"yellow %1 lit vs %2 plain"_s.arg(yellowLit).arg(yellowAll)));
        if (!imageDir().isEmpty()) {
            f.view.resetTransform();
            f.view.centerOn(QPointF(650, -120));
            f.view.grab().save(imageDir() + u"/schematic-circuit-highlight.png"_s);
        }
        // Highlight off: nothing dimmed.
        f.scene()->setHighlight(std::nullopt);
        QVERIFY(!scene->cableItem(u"in"_s)->isWireDimmed(u"hi1"_s));
        QCOMPARE(scene->wireItem(u"hi1"_s)->opacity(), 1.0);
    }

    void wireKeepsTheSpliceLeadItUses()
    {
        Fixture f;
        f.reset(placedSample()); // splice sp at (400, 200), SENSOR at x 600, LAMP at (600, 300)
        f.view.show();
        QTest::qWait(20);
        f.view.resetTransform();
        f.view.centerOn(QPointF(450, 200));
        const Harness &h = f.model()->harness();
        SpliceItem *splice = f.scene()->spliceItem(u"sp"_s);
        // Middle of the left lead: x = -(kRadius + 1 + kStubLength / 2) = -(6 + 1 + 7) = -14.
        const QPoint leftLead = f.toView(splice->mapToScene(QPointF(-14, 0)));
        // Left lead tip: x = 400 - (6 + 1 + 14) = 379.
        const QPointF leftTip(379, 200);
        auto drag = [&](QPoint from, QPoint to) {
            QTest::mousePress(f.view.viewport(), Qt::LeftButton, {}, from);
            QTest::mouseMove(f.view.viewport(), from - QPoint(20, 0));
            QTest::mouseMove(f.view.viewport(), to);
            QTest::mouseRelease(f.view.viewport(), Qt::LeftButton, {}, to);
        };

        // From the splice's left lead to SENSOR pin 2, which is to the right.
        ConnectorItem *sensor = f.scene()->connectorItem(u"sensor"_s);
        const size_t wires = h.wires.size();
        drag(leftLead, f.toView(sensor->mapToScene(sensor->circuitCellRect(1).center())));
        QCOMPARE(h.wires.size(), wires + 1);
        QCOMPARE(h.wires.back().endA, WireEnd(SpliceRef{u"sp"_s}));
        QCOMPARE(h.wires.back().leadA, WireLead::Left);
        QCOMPARE(f.scene()->endAnchor(h.wires.back(), false).point, leftTip);

        // From LAMP pin 1 (to the right) dropped on the splice's left lead.
        ConnectorItem *lamp = f.scene()->connectorItem(u"lamp"_s);
        drag(f.toView(lamp->mapToScene(lamp->circuitCellRect(0).center())), leftLead);
        QCOMPARE(h.wires.size(), wires + 2);
        QCOMPARE(h.wires.back().endB, WireEnd(SpliceRef{u"sp"_s}));
        QCOMPARE(h.wires.back().leadB, WireLead::Left);
        QCOMPARE(f.scene()->endAnchor(h.wires.back(), true).point, leftTip);

        // Dropped on the dot instead: Auto, the wire meets the dot as before.
        drag(f.toView(lamp->mapToScene(lamp->circuitCellRect(0).center())), f.toView(splice->scenePos()));
        QCOMPARE(h.wires.back().leadB, WireLead::Auto);
        QCOMPARE(f.scene()->endAnchor(h.wires.back(), true).point, QPointF(400, 200));

        // Re-attaching an end to the other lead of the same splice moves it there (one undo step).
        const QString wireId = h.wires.back().id;
        f.document.undoStack()->push(
            setWireEnd(f.model(), wireId, true, SpliceRef{u"sp"_s}, WireLead::Right).release());
        QCOMPARE(f.model()->find<Wire>(wireId)->leadB, WireLead::Right);
        QVERIFY(!setWireEnd(f.model(), wireId, true, SpliceRef{u"sp"_s}, WireLead::Right)); // no change
        f.document.undoStack()->undo();
        QCOMPARE(f.model()->find<Wire>(wireId)->leadB, WireLead::Auto);
    }

    // #30: a wire between connectors stacked in line leaves from the left by itself; its end
    // dragged to the lead across the pin, or Side at ..., moves it to the right.
    void wireSideOfStackedConnectors()
    {
        Fixture f;
        Harness start;
        start.connectors.push_back(makeConnector(u"TOP"_s, 4));
        start.connectors.push_back(makeConnector(u"LOW"_s, 4));
        const Connector top = start.connectors[0], low = start.connectors[1];
        start.schematic.placements[top.id] = SchematicPlacement{QPointF(200, 0), false, 0, {}, {}};
        start.schematic.placements[low.id] = SchematicPlacement{QPointF(200, 300), false, 0, {}, {}};
        for (int i : {0, 1}) {
            Wire w;
            w.id = u"w%1"_s.arg(i);
            w.endA = PinRef{top.id, top.pins[size_t(i)].id};
            w.endB = PinRef{low.id, low.pins[size_t(i)].id};
            w.baseColor = i ? u"BLU"_s : u"WHT"_s;
            w.gauge = {20, GaugeSystem::Awg};
            start.wires.push_back(w);
        }
        f.reset(start);
        auto wire = [&](const QString &id) { return *f.model()->find<Wire>(id); };
        auto direction = [&](const QString &id, bool endB) { return f.scene()->endAnchor(wire(id), endB).direction; };
        QCOMPARE(direction(u"w0"_s, false), -1);
        QCOMPARE(direction(u"w0"_s, true), -1);

        // Drag w0's end A from the left lead of TOP 1 to its right lead.
        Selection only;
        only.wires.insert(u"w0"_s);
        f.selection.setSelection(only);
        ConnectorItem *topItem = f.scene()->connectorItem(top.id);
        const qreal middle = topItem->sceneBoundingRect().center().x();
        auto dragEnd = [&](const QString &id, bool endB, bool toRight) {
            const QPointF tip = f.scene()->endAnchor(wire(id), endB).point;
            // The tip of the other lead mirrors this one; 4 inside it is on the lead.
            const QPointF across(2 * middle - tip.x() + (toRight ? -4 : 4), tip.y());
            QTest::mousePress(f.view.viewport(), Qt::LeftButton, {}, f.toView(tip));
            QTest::mouseMove(f.view.viewport(), f.toView(tip) + QPoint(30, 0));
            QTest::mouseMove(f.view.viewport(), f.toView(across));
            QTest::mouseRelease(f.view.viewport(), Qt::LeftButton, {}, f.toView(across));
        };
        dragEnd(u"w0"_s, false, true);
        QCOMPARE(wire(u"w0"_s).leadA, WireLead::Right);
        QCOMPARE(wire(u"w0"_s).endA, start.wires[0].endA);
        QCOMPARE(direction(u"w0"_s, false), 1);
        QCOMPARE(direction(u"w0"_s, true), -1); // the other end is its own choice
        QCOMPARE(f.document.undoStack()->count(), 1); // one undo step

        // Dragged back to the side it takes by itself: automatic again.
        dragEnd(u"w0"_s, false, false);
        QCOMPARE(wire(u"w0"_s).leadA, WireLead::Auto);
        f.document.undoStack()->undo();
        f.document.undoStack()->undo();
        QVERIFY(f.model()->harness() == start);

        // Both wires at once, each end: they run right of the boxes, in lanes of their own.
        Selection both;
        both.wires = {u"w0"_s, u"w1"_s};
        f.selection.setSelection(both);
        f.view.setPinSide(u"w0"_s, false, WireLead::Right);
        f.view.setPinSide(u"w0"_s, true, WireLead::Right);
        for (const QString &id : {u"w0"_s, u"w1"_s}) {
            QCOMPARE(direction(id, false), 1);
            QCOMPARE(direction(id, true), 1);
            QVERIFY(f.scene()->wireItem(id)->runX() > topItem->sceneBoundingRect().right());
        }
        QVERIFY(std::abs(f.scene()->wireItem(u"w0"_s)->runX() - f.scene()->wireItem(u"w1"_s)->runX()) >= kCanvasGrid - 0.01);
        if (!imageDir().isEmpty())
            f.view.grab().save(imageDir() + u"/schematic-wire-sides.png"_s);

        // Saved and read back; a connector with leads on one side only has the last word.
        QString error;
        const auto loaded = io::deserializeHarness(io::serializeHarness(f.model()->harness()), &error);
        QVERIFY2(loaded, qPrintable(error));
        QVERIFY(*loaded == f.model()->harness());
        f.view.setConnectorPinLayout(top.id, PinSide::Left, std::nullopt);
        QCOMPARE(direction(u"w0"_s, false), -1);
        QCOMPARE(wire(u"w0"_s).leadA, WireLead::Right);
    }

    // An add-on drawn from a cut end's open lead stays on that lead, even when it heads off
    // past the factory piece's side (it used to jump to the lead the factory piece uses).
    void wireFromCutEndKeepsTheOpenLead()
    {
        Fixture f;
        Harness start = placedSample();
        start.wires[0].factory = true; // w1: ECU 1 (x 0) to SENSOR 1 (x 600)
        f.reset(start);
        f.view.cutWireAt(u"w1"_s, QPointF(300, 40), std::nullopt);
        const Harness &h = f.model()->harness();
        const QString secondId = h.wires.back().id;
        const QString cutB = std::get<FreeEndRef>(h.wires.back().endA).freeEndId; // SENSOR side
        FreeEndItem *cut = f.scene()->freeEndItem(cutB);
        const QPointF at = cut->scenePos();
        // Each piece uses the lead facing away from the other cut end; SENSOR's piece the right.
        // Lead tips: x = at.x -/+ (kHalfWidth + kStubLength) = at.x -/+ (12 + 14) = at.x -/+ 26.
        QCOMPARE(h.wires.back().leadA, WireLead::Right);
        QCOMPARE(f.model()->find<Wire>(u"w1"_s)->leadB, WireLead::Left);
        QCOMPARE(f.scene()->endAnchor(h.wires.back(), false).point, at + QPointF(26, 0));

        // Drag from the open (left) lead, x = -19, onto LAMP (x 600, right of the cut).
        f.view.show();
        QTest::qWait(20);
        f.view.resetTransform();
        f.view.centerOn(at);
        const QPoint lead = f.toView(cut->mapToScene(QPointF(-19, 0)));
        ConnectorItem *lamp = f.scene()->connectorItem(u"lamp"_s);
        const QPoint pin = f.toView(lamp->mapToScene(lamp->circuitCellRect(0).center()));
        const size_t wires = h.wires.size();
        QTest::mousePress(f.view.viewport(), Qt::LeftButton, {}, lead);
        QTest::mouseMove(f.view.viewport(), lead - QPoint(20, 0));
        QTest::mouseMove(f.view.viewport(), pin);
        QTest::mouseRelease(f.view.viewport(), Qt::LeftButton, {}, pin);
        QCOMPARE(h.wires.size(), wires + 1);
        const Wire &addOn = h.wires.back();
        QCOMPARE(addOn.endA, WireEnd(FreeEndRef{cutB}));
        QCOMPARE(f.scene()->endAnchor(addOn, false).point, at - QPointF(26, 0));
        // The factory piece keeps its lead.
        QCOMPARE(f.scene()->endAnchor(*f.model()->find<Wire>(secondId), false).point, at + QPointF(26, 0));
    }

    void shrinkingPinsRemovesTheirWires()
    {
        Fixture f;
        f.reset(ecuHarness(8, 2, 4));
        const Harness before = f.model()->harness();
        const Connector &ecu = before.connectors[0];
        f.document.undoStack()->push(setConnectorPins(f.model(), ecu.id, resizedPins(ecu.pins, 5), u"x"_s).release());
        QCOMPARE(f.model()->find<Connector>(ecu.id)->pins.size(), size_t(5));
        QCOMPARE(f.model()->harness().wires.size(), size_t(5));
        f.document.undoStack()->undo();
        QVERIFY(f.model()->harness() == before);
    }

    void pasteCreatesIndependentCopy()
    {
        Fixture f;
        f.reset(ecuHarness(4, 1, 4));
        const Harness before = f.model()->harness();
        Harness fragment = extractFragment(before, {before.connectors[0].id, before.connectors[1].id}, {});
        QSet<QString> newIds;
        f.document.undoStack()->push(pasteFragment(f.model(), fragment, QPointF(40, 40), &newIds).release());
        QCOMPARE(f.model()->harness().connectors.size(), size_t(4));
        QCOMPARE(f.model()->harness().wires.size(), size_t(8));
        QCOMPARE(newIds.size(), 2);
        const SchematicPlacement *p = f.model()->placement(*newIds.begin());
        QVERIFY(p);
        f.document.undoStack()->undo();
        QVERIFY(f.model()->harness() == before);
    }

    // Sheet edits keep every item on the sheet it was on, including items with an empty
    // sheet id (first sheet) when another sheet becomes first, and undo restores the file.
    void sheetCommandsKeepItemsOnTheirSheets()
    {
        HarnessModel model;
        model.reset(placedSample());
        const Harness original = model.harness();
        QUndoStack stack;
        const Schematic &sch = model.harness().schematic;

        QString dash;
        stack.push(addSheet(&model, &dash).release());
        QCOMPARE(sch.sheets.size(), size_t(2));
        QCOMPARE(sheetDisplayName(sch, 1), u"Sheet 2"_s);
        QVERIFY(!renameSheet(&model, dash, u"  "_s)); // still unnamed: no change
        stack.push(renameSheet(&model, dash, u"  Dash "_s).release());
        QCOMPARE(sheetDisplayName(sch, 1), u"Dash"_s);

        stack.push(moveToSheet(&model, {u"sensor"_s, u"lamp"_s}, {u"note"_s}, kDefaultSheetId, dash).release());
        QCOMPARE(sch.sheetOf(u"sensor"_s), dash);
        QCOMPARE(sch.sheetOf(u"lamp"_s), dash);
        QCOMPARE(model.find<Note>(u"note"_s)->sheetId, dash);
        QCOMPARE(sch.sheetOf(u"ecu"_s), kDefaultSheetId);
        QCOMPARE(model.placement(u"sensor"_s)->position, QPointF(600, 0)); // position kept
        QVERIFY(!moveToSheet(&model, {u"sensor"_s}, {}, kDefaultSheetId, dash)); // not on sheet1 any more
        QVERIFY(!moveToSheet(&model, {u"ecu"_s}, {}, kDefaultSheetId, u"nope"_s)); // no such sheet

        // Dash becomes first: ecu, sp and fl (empty ids) must stay on sheet1.
        stack.push(moveSheet(&model, dash, 0).release());
        QCOMPARE(sch.sheets[0].id, dash);
        QCOMPARE(sch.sheetOf(u"ecu"_s), kDefaultSheetId);
        QCOMPARE(model.placement(u"ecu"_s)->sheetId, kDefaultSheetId);
        QCOMPARE(sch.sheetOf(u"sensor"_s), dash);
        QVERIFY(!moveSheet(&model, dash, -5)); // clamped to 0: no change

        // Deleting the first sheet moves its items to the next one.
        stack.push(removeSheet(&model, dash).release());
        QCOMPARE(sch.sheets.size(), size_t(1));
        QCOMPARE(sch.sheetOf(u"sensor"_s), kDefaultSheetId);
        QCOMPARE(model.find<Note>(u"note"_s)->sheetId, kDefaultSheetId);
        QVERIFY(!removeSheet(&model, kDefaultSheetId)); // the last sheet stays

        // The result still loads, and undo returns to the original harness.
        QString error;
        QVERIFY2(io::deserializeHarness(io::serializeHarness(model.harness()), &error), qPrintable(error));
        while (stack.canUndo())
            stack.undo();
        QVERIFY(model.harness() == original);
    }

    void sceneShowsCurrentSheetWithOffSheetTags()
    {
        Fixture f;
        f.reset(placedSample());
        QString dash;
        f.document.undoStack()->push(addSheet(f.model(), &dash).release());
        f.document.undoStack()->push(moveToSheet(f.model(), {u"sensor"_s, u"lamp"_s}, {u"note"_s}, kDefaultSheetId, dash).release());
        SchematicScene *scene = f.scene();
        QCOMPARE(scene->currentSheet(), kDefaultSheetId);
        QVERIFY(scene->connectorItem(u"ecu"_s)->isVisible());
        QVERIFY(!scene->connectorItem(u"sensor"_s)->isVisible());
        QVERIFY(!scene->noteItem(u"note"_s)->isVisible());
        // w1 ecu-sensor crosses sheets; w2 ecu-splice and w3 splice-flying lead stay here.
        WireItem *w1 = scene->wireItem(u"w1"_s);
        QVERIFY(w1->isVisible() && w1->isOffSheet());
        QVERIFY(!w1->tagRect().isNull());
        QVERIFY(!scene->wireItem(u"w2"_s)->isOffSheet());
        QVERIFY(scene->wireItem(u"w3"_s)->isVisible());
        // The tag leads right from ecu's right-hand pin lead.
        QVERIFY(w1->tagRect().left() > scene->connectorItem(u"ecu"_s)->sceneBoundingRect().right());
        if (!imageDir().isEmpty()) {
            f.view.resetTransform();
            f.view.scale(1.5, 1.5);
            f.view.centerOn(QPointF(300, 100));
            f.view.grab().save(imageDir() + u"/schematic-off-sheet.png"_s);
        }

        scene->setCurrentSheet(dash);
        QVERIFY(!scene->connectorItem(u"ecu"_s)->isVisible());
        QVERIFY(scene->connectorItem(u"sensor"_s)->isVisible());
        QVERIFY(scene->noteItem(u"note"_s)->isVisible());
        QVERIFY(w1->isVisible() && w1->isOffSheet());
        QVERIFY(!scene->wireItem(u"w3"_s)->isVisible()); // both ends on sheet 1

        // Double-click target: the far end's sheet, wire selected.
        f.view.goToOtherSheet(u"w1"_s);
        QCOMPARE(scene->currentSheet(), kDefaultSheetId);
        QVERIFY(f.selection.selection().wires.contains(u"w1"_s));

        // Selecting something on another sheet (e.g. from the layout) shows that sheet.
        Selection s;
        s.connectors.insert(u"lamp"_s);
        f.selection.setSelection(s);
        QCOMPARE(scene->currentSheet(), dash);
        QVERIFY(scene->connectorItem(u"lamp"_s)->isSelected());

        // New items go on the sheet shown.
        f.view.addSplice();
        const QString added = f.model()->harness().splices.back().id;
        QCOMPARE(f.model()->harness().schematic.sheetOf(added), dash);

        // Renaming a sheet updates tags; removing it shows the remaining one.
        f.document.undoStack()->push(renameSheet(f.model(), kDefaultSheetId, u"Engine"_s).release());
        f.document.undoStack()->push(removeSheet(f.model(), dash).release());
        QCOMPARE(scene->currentSheet(), kDefaultSheetId);
        QVERIFY(scene->connectorItem(u"sensor"_s)->isVisible());
        QVERIFY(!w1->isOffSheet());
    }

    void moveSelectionToSheetFollowsTheItems()
    {
        Fixture f;
        f.reset(placedSample());
        QString dash;
        f.document.undoStack()->push(addSheet(f.model(), &dash).release());
        Selection s;
        s.connectors.insert(u"sensor"_s);
        f.selection.setSelection(s);
        f.view.moveSelectionToSheet(dash);
        QCOMPARE(f.scene()->currentSheet(), dash);
        QVERIFY(f.selection.selection().connectors.contains(u"sensor"_s));
        QVERIFY(f.scene()->connectorItem(u"sensor"_s)->isSelected());
        f.document.undoStack()->undo();
        QCOMPARE(f.model()->harness().schematic.sheetOf(u"sensor"_s), kDefaultSheetId);
    }

    // Pasting onto a sheet the copied items are not on shows the same items there (one ECU,
    // one splice in the layout and BOM). Pasting where they are already shown copies them.
    void pasteOnAnotherSheetReusesItems()
    {
        HarnessModel model;
        Harness h = placedSample();
        h.schematic.sheets.push_back(SchematicSheet{u"coils"_s, {}, {}});
        model.reset(h);
        QUndoStack stack;
        const Harness fragment = extractFragment(model.harness(), {u"ecu"_s}, {u"sp"_s});
        QSet<QString> ids;
        stack.push(pasteFragment(&model, fragment, QPointF(40, 40), &ids, u"coils"_s).release());
        const Harness &after = model.harness();
        // fl comes along: copying a splice copies the flying leads wired to it.
        QCOMPARE(ids, (QSet<QString>{u"ecu"_s, u"sp"_s, u"fl"_s}));
        QCOMPARE(after.connectors.size(), size_t(3));
        QCOMPARE(after.splices.size(), size_t(1));
        QCOMPARE(after.freeEnds.size(), size_t(1));
        QCOMPARE(after.wires.size(), size_t(5)); // w2 ecu-sp exists already: not copied
        QCOMPARE(after.schematic.sheetsOf(u"ecu"_s), (std::vector<QString>{kDefaultSheetId, u"coils"_s}));
        QCOMPARE(after.schematic.positionOn(u"ecu"_s, u"coils"_s), std::optional(QPointF(40, 40)));
        QCOMPARE(after.schematic.positionOn(u"ecu"_s, kDefaultSheetId), std::optional(QPointF(0, 0)));
        // w2 keeps being drawn on sheet1, the first sheet both ends share.
        QCOMPARE(wireSheets(after, testing::wireById(after, u"w2"_s)).sheets, std::vector<QString>{kDefaultSheetId});

        // Same paste again: now on coils already, so a copy.
        ids.clear();
        stack.push(pasteFragment(&model, fragment, QPointF(80, 80), &ids, u"coils"_s).release());
        QCOMPARE(model.harness().connectors.size(), size_t(4));
        QCOMPARE(model.harness().wires.size(), size_t(7)); // copies of w2 and w3 between the copies
        const QString copiedWire = model.harness().wires.back().id;
        QCOMPARE(wireSheets(model.harness(), model.harness().wires.back()).sheets, std::vector<QString>{u"coils"_s});
        QVERIFY(model.placement(Schematic::wireSheetKey(copiedWire)));

        stack.undo();
        stack.undo();
        QVERIFY(model.harness() == h);
    }

    // Issue #6: a 480-pin connector J1 shows pins 1-25 on sheet 1 (with J2) and only pin 61
    // on sheet 2 (with J4). Each wire is drawn on the sheet that shows its pin.
    void largeConnectorShowsChosenPinsPerSheet()
    {
        Fixture f;
        Harness h;
        h.schematic.sheets.push_back(SchematicSheet{u"page2"_s, {}, {}});
        Connector j1 = makeConnector(u"J1"_s, 480);
        Connector j2 = makeConnector(u"J2"_s, 9);
        Connector j4 = makeConnector(u"J4"_s, 2);
        h.connectors = {j1, j2, j4};
        SchematicPlacement j1Place{QPointF(0, 0), false, 0, {}};
        j1Place.alsoOn[u"page2"_s] = QPointF(0, 0);
        h.schematic.placements[j1.id] = j1Place;
        h.schematic.placements[j2.id] = SchematicPlacement{QPointF(700, 0), false, 0, {}};
        h.schematic.placements[j4.id] = SchematicPlacement{QPointF(700, 200), false, 0, u"page2"_s};
        auto wire = [&](const QString &id, const Connector &a, int pinA, const Connector &b, int pinB) {
            Wire w;
            w.id = id;
            w.endA = PinRef{a.id, a.pins[size_t(pinA - 1)].id};
            w.endB = PinRef{b.id, b.pins[size_t(pinB - 1)].id};
            w.gauge = {20, GaugeSystem::Awg};
            return w;
        };
        // wa J1:1-J2:1, wb J1:25-J2:9 (sheet 1); wc J1:61-J4:1 (sheet 2); we J1:61-J2:3:
        // pin 61 is not on sheet 1 and J2 not on sheet 2, so off-sheet tags on both.
        h.wires = {wire(u"wa"_s, j1, 1, j2, 1), wire(u"wb"_s, j1, 25, j2, 9), wire(u"wc"_s, j1, 61, j4, 1),
                   wire(u"we"_s, j1, 61, j2, 3)};
        f.reset(h);
        SchematicScene *scene = f.scene();
        ConnectorItem *box = scene->connectorItem(j1.id);
        const QString sheet1 = kDefaultSheetId;
        // Before: every pin shown, both sheets; we is drawn in full on sheet 1.
        QCOMPARE(box->shownRowCount(), 480);
        QVERIFY(wireSheets(f.model()->harness(), testing::wireById(f.model()->harness(), u"we"_s)).drawnOn(sheet1));

        // Choose the pins as the user does: on each sheet, in the view.
        QString error;
        scene->setCurrentSheet(sheet1);
        f.view.setShownPins(j1.id, *parseShownPins(j1, u"1-25"_s, &error));
        scene->setCurrentSheet(u"page2"_s);
        f.view.setShownPins(j1.id, *parseShownPins(j1, u"61"_s, &error));
        const SchematicPlacement &stored = *f.model()->placement(j1.id);
        QCOMPARE(stored.shownPins.at(sheet1).size(), 25);
        QCOMPARE(stored.shownPins.at(u"page2"_s), QStringList{j1.pins[60].id});

        // Sheet 2: J1 is one row tall, pin 61 at the top, wired straight to J4.
        QVERIFY(box->isFiltered());
        QCOMPARE(box->shownRowCount(), 1);
        QCOMPARE(box->bodyRect().height(), ConnectorItem::kHeaderHeight + ConnectorItem::kRowHeight);
        QCOMPARE(box->rowRect(60).top(), ConnectorItem::kHeaderHeight);
        QVERIFY(box->rowRect(0).isNull());
        WireItem *wc = scene->wireItem(u"wc"_s);
        QVERIFY(wc->isVisible() && !wc->isOffSheet());
        QCOMPARE(wc->anchorA().point.y(), box->mapToScene(box->rowRect(60).center()).y());
        QVERIFY(scene->wireItem(u"we"_s)->isVisible() && scene->wireItem(u"we"_s)->isOffSheet());
        QVERIFY(!scene->wireItem(u"wa"_s)->isVisible());
        if (!imageDir().isEmpty()) {
            f.view.resetTransform();
            f.view.centerOn(QPointF(450, 150));
            f.view.grab().save(imageDir() + u"/schematic-shown-pins-page2.png"_s);
        }

        // Sheet 1: pins 1-25; pin 61's wire to J2 becomes a tag at J2, not a line to nowhere.
        scene->setCurrentSheet(sheet1);
        QCOMPARE(box->shownRowCount(), 25);
        QCOMPARE(box->bodyRect().height(), ConnectorItem::kHeaderHeight + 25 * ConnectorItem::kRowHeight);
        QVERIFY(box->rowRect(60).isNull());
        QVERIFY(!box->rowRect(24).isNull());
        WireItem *wb = scene->wireItem(u"wb"_s);
        QVERIFY(wb->isVisible() && !wb->isOffSheet());
        QCOMPARE(wb->anchorA().point.y(), box->mapToScene(box->rowRect(24).center()).y());
        WireItem *we = scene->wireItem(u"we"_s);
        QVERIFY(we->isVisible() && we->isOffSheet());
        QVERIFY(we->anchorA().point.x() > 600); // the tag hangs off J2 pin 3
        QVERIFY(!scene->wireItem(u"wc"_s)->isVisible());
        // Rows navigate over the shown pins only.
        QCOMPARE(box->shownRowAfter(24, 1), -1);
        QCOMPARE(box->shownRowAfter(23, 1), 24);
        if (!imageDir().isEmpty()) {
            f.view.resetTransform();
            f.view.centerOn(QPointF(450, 280));
            f.view.grab().save(imageDir() + u"/schematic-shown-pins-sheet1.png"_s);
        }
        // Gaps in the list (pins 4-6 and 8 left out): rows close up, a dashed break marks each gap.
        f.view.setShownPins(j1.id, *parseShownPins(j1, u"1-3, 7, 9, 25"_s, &error));
        QCOMPARE(box->shownRowCount(), 6);
        QCOMPARE(box->rowRect(6).top(), ConnectorItem::kHeaderHeight + 3 * ConnectorItem::kRowHeight); // pin 7
        QCOMPARE(scene->wireItem(u"wb"_s)->anchorA().point.y(), box->mapToScene(box->rowRect(24).center()).y());
        if (!imageDir().isEmpty())
            f.view.grab().save(imageDir() + u"/schematic-shown-pins-gaps.png"_s);
        f.document.undoStack()->undo();
        QCOMPARE(box->shownRowCount(), 25);

        // Undo: sheet 2 shows all pins again, and we goes back to sheet 1 in full.
        f.document.undoStack()->undo();
        scene->setCurrentSheet(u"page2"_s);
        QCOMPARE(box->shownRowCount(), 480);
        scene->setCurrentSheet(sheet1);
        QCOMPARE(box->shownRowCount(), 25);
        // we still shares no sheet: J2 is only on sheet 1, which does not show pin 61.
        QVERIFY(scene->wireItem(u"we"_s)->isOffSheet());
        f.document.undoStack()->undo();
        QCOMPARE(box->shownRowCount(), 480);
        QVERIFY(!scene->wireItem(u"we"_s)->isOffSheet());
    }

    // Issue #6: the pins a connector shows on a sheet follow sheet edits and copy/paste.
    void shownPinsFollowSheetEditsAndPaste()
    {
        Fixture f;
        Harness h = placedSample();
        h.schematic.sheets.push_back(SchematicSheet{u"s2"_s, {}, {}});
        h.schematic.sheets.push_back(SchematicSheet{u"s3"_s, {}, {}});
        h.schematic.placements[u"ecu"_s].alsoOn[u"s2"_s] = QPointF(0, 0);
        h.schematic.placements[u"ecu"_s].shownPins = {{kDefaultSheetId, {u"ecu1"_s}}, {u"s2"_s, {u"ecu2"_s, u"ecu3"_s}}};
        f.reset(h);
        QUndoStack *stack = f.document.undoStack();
        const auto shown = [&] { return f.model()->placement(u"ecu"_s)->shownPins; };
        const std::map<QString, QStringList> before = shown();

        // Deleting s2 puts its items on sheet1, where the ECU is already: sheet1 keeps its list.
        stack->push(removeSheet(f.model(), u"s2"_s).release());
        QCOMPARE(shown(), (std::map<QString, QStringList>{{kDefaultSheetId, {u"ecu1"_s}}}));
        stack->undo();
        QCOMPARE(shown(), before);

        // Moving the ECU from s2 to s3 takes s2's list along.
        stack->push(moveToSheet(f.model(), {u"ecu"_s}, {}, u"s2"_s, u"s3"_s).release());
        QCOMPARE(shown(), (std::map<QString, QStringList>{{kDefaultSheetId, {u"ecu1"_s}},
                                                          {u"s3"_s, {u"ecu2"_s, u"ecu3"_s}}}));
        stack->undo();
        // Moving it from s2 to sheet1, where it is already: sheet1 keeps its own list.
        stack->push(moveToSheet(f.model(), {u"ecu"_s}, {}, u"s2"_s, kDefaultSheetId).release());
        QCOMPARE(shown(), (std::map<QString, QStringList>{{kDefaultSheetId, {u"ecu1"_s}}}));
        stack->undo();
        QCOMPARE(shown(), before);

        // Copy the ECU on s2 and paste it there (a copy): the copy shows its own pins 2 and 3.
        f.scene()->setCurrentSheet(u"s2"_s);
        Selection s;
        s.connectors.insert(u"ecu"_s);
        f.selection.setSelection(s);
        f.view.copySelection();
        f.scene()->setCurrentSheet(u"s2"_s); // pasted where it is shown: a new connector
        f.view.paste();
        const Harness &after = f.model()->harness();
        QCOMPARE(after.connectors.size(), size_t(4));
        const Connector &copy = after.connectors.back();
        QVERIFY(copy.id != u"ecu"_s);
        const auto &copyShown = f.model()->placement(copy.id)->shownPins;
        QCOMPARE(copyShown.size(), size_t(1));
        QCOMPARE(copyShown.at(u"s2"_s), (QStringList{copy.pins[1].id, copy.pins[2].id}));
        QCOMPARE(f.scene()->connectorItem(copy.id)->shownRowCount(), 2);
    }

    // The ECU and a ground splice on two sheets: each wire stays on the sheet it was drawn on,
    // and deleting a shared item on one sheet only removes it from that sheet.
    void sharedItemsKeepWiresOnTheirSheets()
    {
        Fixture f;
        Harness h = placedSample();
        h.schematic.sheets.push_back(SchematicSheet{u"coils"_s, u"Coils"_s, {}});
        // ecu and sp on both sheets; lamp only on coils.
        h.schematic.placements[u"ecu"_s].alsoOn[u"coils"_s] = QPointF(0, 0);
        h.schematic.placements[u"sp"_s].alsoOn[u"coils"_s] = QPointF(400, 200);
        h.schematic.placements[u"lamp"_s].sheetId = u"coils"_s;
        f.reset(h);
        SchematicScene *scene = f.scene();
        // Draw a new wire ecu pin 4 -> splice on coils by hand: it records coils.
        scene->setCurrentSheet(u"coils"_s);
        Wire w;
        w.id = u"wnew"_s;
        w.endA = PinRef{u"ecu"_s, u"ecu4"_s};
        w.endB = SpliceRef{u"sp"_s};
        SchematicPlacement drawn;
        drawn.sheetId = u"coils"_s;
        f.document.undoStack()->push(
            addWire(f.model(), w, {{Schematic::wireSheetKey(u"wnew"_s), drawn}}, u"Add wire"_s).release());
        QVERIFY(scene->wireItem(u"wnew"_s)->isVisible());
        QVERIFY(!scene->wireItem(u"w2"_s)->isVisible()); // ecu-sp drawn on sheet1
        QVERIFY(scene->wireItem(u"w5"_s)->isVisible());  // ecu-lamp: lamp only here
        QVERIFY(!scene->wireItem(u"w5"_s)->isOffSheet());
        QVERIFY(!scene->wireItem(u"w1"_s)->isVisible()); // sensor not on coils
        scene->setCurrentSheet(kDefaultSheetId);
        QVERIFY(!scene->wireItem(u"wnew"_s)->isVisible());
        QVERIFY(scene->wireItem(u"w2"_s)->isVisible());
        QVERIFY(!scene->wireItem(u"w5"_s)->isVisible()); // drawn in full on coils
        QVERIFY(scene->connectorItem(u"ecu"_s)->isVisible());

        // Delete the ECU on coils: it leaves coils, the connector and its wires stay.
        scene->setCurrentSheet(u"coils"_s);
        Selection s;
        s.connectors.insert(u"ecu"_s);
        f.selection.setSelection(s);
        f.view.deleteSelection();
        const Harness &after = f.model()->harness();
        QVERIFY(f.model()->find<Connector>(u"ecu"_s));
        QCOMPARE(after.wires.size(), size_t(6));
        QCOMPARE(after.schematic.sheetsOf(u"ecu"_s), (std::vector<QString>{kDefaultSheetId}));
        // wnew's ends now only share sheet1, so it is drawn there instead of on coils.
        QVERIFY(!scene->wireItem(u"wnew"_s)->isVisible());
        QCOMPARE(wireSheets(after, testing::wireById(after, u"wnew"_s)).sheets, std::vector<QString>{kDefaultSheetId});
        f.document.undoStack()->undo();
        QCOMPARE(f.model()->harness().schematic.sheetsOf(u"ecu"_s).size(), size_t(2));

        // Moving an item on one sheet keeps its position on the other.
        scene->setCurrentSheet(u"coils"_s);
        SchematicPlacement moved = *f.model()->placement(u"ecu"_s);
        moved.setPositionOn(kDefaultSheetId, u"coils"_s, QPointF(-300, 0));
        f.document.undoStack()->push(new SetPlacementsCommand(f.model(), {{u"ecu"_s, moved}}, u"Move"_s));
        QCOMPARE(scene->connectorItem(u"ecu"_s)->pos(), QPointF(-300, 0));
        scene->setCurrentSheet(kDefaultSheetId);
        QCOMPARE(scene->connectorItem(u"ecu"_s)->pos(), QPointF(0, 0));

        // Add Existing Item: the sensor joins coils.
        scene->setCurrentSheet(u"coils"_s);
        f.view.showExistingItem(u"sensor"_s);
        QVERIFY(scene->connectorItem(u"sensor"_s)->isVisible());
        QCOMPARE(f.model()->harness().schematic.sheetsOf(u"sensor"_s).size(), size_t(2));
    }

    // Copy the ECU, S1 and the wire between them, paste onto an Ignition sheet: the same
    // three show there, the wire is still one wire, and Delete on Ignition only hides it there.
    void copiedWireShowsOnAnotherSheet()
    {
        Fixture f;
        f.reset(placedSample());
        QString ignition;
        f.document.undoStack()->push(addSheet(f.model(), &ignition).release());
        Selection s;
        s.connectors.insert(u"ecu"_s);
        s.splices.insert(u"sp"_s);
        s.wires.insert(u"w2"_s); // ecu pin 2 - S1
        f.selection.setSelection(s);
        f.view.copySelection();
        f.scene()->setCurrentSheet(ignition);
        f.view.paste();
        const Harness &h = f.model()->harness();
        QCOMPARE(h.connectors.size(), size_t(3));
        QCOMPARE(h.wires.size(), size_t(5));
        const WireSheets w2 = wireSheets(h, testing::wireById(h, u"w2"_s));
        QCOMPARE(w2.sheets, (std::vector<QString>{kDefaultSheetId, ignition}));
        QVERIFY(f.scene()->wireItem(u"w2"_s)->isVisible());
        QVERIFY(!f.scene()->wireItem(u"w2"_s)->isOffSheet());
        // w3 (S1 - flying lead) was not selected: the flying lead came along, its wire did not.
        QVERIFY(!wireSheets(h, testing::wireById(h, u"w3"_s)).drawnOn(ignition));
        QVERIFY(!f.scene()->wireItem(u"w3"_s)->isVisible());

        // A dragged route on Ignition does not move the wire on sheet1.
        SchematicPlacement route;
        route.sheetId = ignition;
        route.position = QPointF(250, 0);
        f.document.undoStack()->push(new SetPlacementsCommand(f.model(), {{u"w2"_s, route}}, u"Move wire"_s));
        QCOMPARE(f.scene()->wireItem(u"w2"_s)->runX(), 250.0);
        f.scene()->setCurrentSheet(kDefaultSheetId);
        QVERIFY(f.scene()->wireItem(u"w2"_s)->runX() != 250.0);

        // Delete the wire on Ignition: it stays, on sheet1 only.
        f.scene()->setCurrentSheet(ignition);
        Selection wire;
        wire.wires.insert(u"w2"_s);
        f.selection.setSelection(wire);
        f.view.deleteSelection();
        QVERIFY(f.model()->find<Wire>(u"w2"_s));
        QCOMPARE(wireSheets(f.model()->harness(), *f.model()->find<Wire>(u"w2"_s)).sheets,
                 std::vector<QString>{kDefaultSheetId});
        QVERIFY(!f.scene()->wireItem(u"w2"_s)->isVisible());
        // ...and Also Show on Sheet brings it back.
        f.scene()->setCurrentSheet(kDefaultSheetId);
        f.selection.setSelection(wire);
        f.view.showSelectionOnSheet(ignition);
        QVERIFY(wireSheets(f.model()->harness(), *f.model()->find<Wire>(u"w2"_s)).drawnOn(ignition));
        // Deleting it on its last sheet deletes the wire.
        f.scene()->setCurrentSheet(ignition);
        f.document.undoStack()->push(
            removeFromSheet(f.model(), {}, {u"w2"_s}, ignition).release());
        f.selection.setSelection(wire);
        f.scene()->setCurrentSheet(kDefaultSheetId);
        f.selection.setSelection(wire);
        f.view.deleteSelection();
        QVERIFY(!f.model()->find<Wire>(u"w2"_s));
    }

    void placementCommandsMoveItems()
    {
        Fixture f;
        f.reset(ecuHarness(4, 1, 4));
        const QString id = f.model()->harness().connectors[1].id;
        SchematicPlacement p = *f.model()->placement(id);
        p.position = QPointF(1000, 500);
        f.document.undoStack()->push(new SetPlacementsCommand(f.model(), {{id, p}}, u"Move"_s));
        QCOMPARE(f.scene()->connectorItem(id)->pos(), QPointF(1000, 500));
        f.document.undoStack()->undo();
        QCOMPARE(f.scene()->connectorItem(id)->pos(), QPointF(600, 0));
    }

    // Where wires lie on top of each other, a drag grabs the wire whose vertical run is under
    // the mouse, not the topmost one whose horizontal leg passes there, and a stack of runs
    // comes apart one wire per drag.
    void draggingOverlappingWiresGrabsTheRunUnderTheMouse()
    {
        Fixture f;
        Harness h;
        h.connectors = {makeConnector(u"A"_s, 3), makeConnector(u"B"_s, 3)};
        h.schematic.placements[h.connectors[0].id] = SchematicPlacement{QPointF(0, 0), false, 0, {}};
        h.schematic.placements[h.connectors[1].id] = SchematicPlacement{QPointF(600, 0), false, 0, {}};
        auto add = [&](const QString &id, int pinA, int pinB) {
            Wire w;
            w.id = id;
            w.endA = PinRef{h.connectors[0].id, h.connectors[0].pins[size_t(pinA)].id};
            w.endB = PinRef{h.connectors[1].id, h.connectors[1].pins[size_t(pinB)].id};
            h.wires.push_back(w);
        };
        // All runs default to x 450 (see draggingWireMovesItsVerticalRun). Rows are at
        // y 56, 76 and 96: w1 runs 56..96, w2 96..56, w3 is straight along 76, w4 runs
        // 56..76 and is the topmost wire.
        add(u"w1"_s, 0, 2);
        add(u"w2"_s, 2, 0);
        add(u"w3"_s, 1, 1);
        add(u"w4"_s, 0, 1);
        f.reset(h);
        auto runs = [&] {
            QList<qreal> x;
            for (const QString &id : {u"w1"_s, u"w2"_s, u"w3"_s, u"w4"_s})
                x << f.scene()->wireItem(id)->runX();
            return x;
        };
        QCOMPARE(runs(), (QList<qreal>{450, 450, 450, 450}));

        // Drag 40 px right from (450, 61), 5 px below row 1, three times.
        auto drag = [&] {
            const QPoint grab = f.toView(QPointF(450, 61));
            const QPoint drop = f.toView(QPointF(490, 61));
            QTest::mousePress(f.view.viewport(), Qt::LeftButton, {}, grab);
            QTest::mouseMove(f.view.viewport(), grab + QPoint(10, 0));
            QTest::mouseMove(f.view.viewport(), drop);
            QTest::mouseRelease(f.view.viewport(), Qt::LeftButton, {}, drop);
        };
        // The topmost run there (w4) moves first, to 450 + 40 = 490.
        drag();
        QCOMPARE(runs(), (QList<qreal>{450, 450, 450, 490}));
        QCOMPARE(f.selection.selection().wires, QSet<QString>{u"w4"_s});
        // w4's horizontal leg still crosses (450, 61); w2's run under it is grabbed instead.
        drag();
        QCOMPARE(runs(), (QList<qreal>{450, 490, 450, 490}));
        QCOMPARE(f.selection.selection().wires, QSet<QString>{u"w2"_s});
        QCOMPARE(f.scene()->wireItem(u"w2"_s)->zValue(), WireItem::kSelectedZ); // drawn on top
        QCOMPARE(f.scene()->wireItem(u"w4"_s)->zValue(), 0.0);
        drag();
        QCOMPARE(runs(), (QList<qreal>{490, 490, 450, 490}));
    }

    void draggingWireMovesItsVerticalRun()
    {
        Fixture f;
        Harness h;
        h.connectors = {makeConnector(u"A"_s, 3), makeConnector(u"B"_s, 3)};
        h.schematic.placements[h.connectors[0].id] = SchematicPlacement{QPointF(0, 0), false, 0, {}};
        h.schematic.placements[h.connectors[1].id] = SchematicPlacement{QPointF(600, 0), false, 0, {}};
        Wire w;
        w.id = newId();
        w.endA = PinRef{h.connectors[0].id, h.connectors[0].pins[0].id};
        w.endB = PinRef{h.connectors[1].id, h.connectors[1].pins[2].id};
        h.wires.push_back(w);
        f.reset(h);
        WireItem *item = f.scene()->wireItem(w.id);
        QVERIFY(item);
        /* A's right lead tip: x = 300 + 14 = 314, route stub to 330.
           B's left lead tip: x = 600 - 14 = 586, route stub to 570.
           Default run: (330 + 570) / 2 = 450. */
        QCOMPARE(item->runX(), 450.0);

        // Grab the vertical run halfway between the pin rows and drag it 80 px right.
        const ConnectorItem *a = f.scene()->connectorItem(h.connectors[0].id);
        const ConnectorItem *b = f.scene()->connectorItem(h.connectors[1].id);
        const qreal midY = (a->mapToScene(a->rowRect(0).center()).y() + b->mapToScene(b->rowRect(2).center()).y()) / 2;
        const QPoint grab = f.toView(QPointF(450, midY));
        const QPoint drop = f.toView(QPointF(530, midY));
        QTest::mousePress(f.view.viewport(), Qt::LeftButton, {}, grab);
        QTest::mouseMove(f.view.viewport(), grab + QPoint(10, 0));
        QTest::mouseMove(f.view.viewport(), drop);
        QTest::mouseRelease(f.view.viewport(), Qt::LeftButton, {}, drop);

        // 450 + 80 = 530; snapped to the 10 px grid it stays 530.
        const SchematicPlacement *route = f.model()->placement(w.id);
        QVERIFY(route);
        QCOMPARE(route->position.x(), 530.0);
        QCOMPARE(item->runX(), 530.0);
        QVERIFY(f.selection.selection().wires.contains(w.id));

        // The run stays where it was put when a connector moves.
        SchematicPlacement moved = *f.model()->placement(h.connectors[1].id);
        moved.position = QPointF(700, 0);
        f.document.undoStack()->push(new SetPlacementsCommand(f.model(), {{h.connectors[1].id, moved}}, u"Move"_s));
        QCOMPARE(item->runX(), 530.0);
        f.document.undoStack()->undo();

        // Undo goes back to the automatic run.
        f.document.undoStack()->undo();
        QVERIFY(!f.model()->placement(w.id));
        QCOMPARE(item->runX(), 450.0);
        f.document.undoStack()->redo();
        QCOMPARE(item->runX(), 530.0);

        // Deleting the wire drops its route; undo brings both back. The file still loads.
        f.document.undoStack()->push(removeItems(f.model(), {}, {}, {}, {w.id}).release());
        QVERIFY(!f.model()->placement(w.id));
        f.document.undoStack()->undo();
        QCOMPARE(f.model()->placement(w.id)->position.x(), 530.0);
        QCOMPARE(f.scene()->wireItem(w.id)->runX(), 530.0);
        QString error;
        const auto loaded = io::deserializeHarness(io::serializeHarness(f.model()->harness()), &error);
        QVERIFY2(loaded, qPrintable(error));
        QCOMPARE(loaded->schematic.placements.at(w.id).position.x(), 530.0);

        // Copy/paste carries the route to the new wire id.
        Harness fragment = extractFragment(f.model()->harness(), {h.connectors[0].id, h.connectors[1].id}, {});
        QCOMPARE(fragment.schematic.placements.at(w.id).position.x(), 530.0);
        assignNewIds(fragment);
        QVERIFY(!fragment.schematic.placements.contains(w.id));
        QCOMPARE(fragment.schematic.placements.at(fragment.wires[0].id).position.x(), 530.0);
    }

    // M2 acceptance: a 300-pin ECU wired to smaller connectors with striped wires
    // saves, reopens identically, and stays editable.
    void ecuHarnessSavesAndReopens()
    {
        QTemporaryDir dir;
        const QString path = dir.filePath(u"ecu.tbh"_s);
        Fixture f;
        Harness h = ecuHarness(300, 30, 10);
        h.schematic.placements[h.connectors[0].id].maxVisibleRows = 40;
        h.settings.lengthRoundingIncrementMm = 1.5875; // 1/16 in; the old 1 mm default changes on open
        f.reset(h);
        QString error;
        QVERIFY2(f.document.saveAs(path, &error), qPrintable(error));

        Document reopened;
        QVERIFY2(reopened.open(path, &error), qPrintable(error));
        Harness loaded = reopened.model()->harness();
        loaded.createdAt = h.createdAt; // stamped on first save
        QVERIFY(loaded == h);

        SelectionModel selection(reopened.model());
        SchematicView view(&reopened, &selection);
        QCOMPARE(view.schematicScene()->connectorItem(h.connectors[0].id)->visibleRowCount(), 40);
        QVERIFY(changePinCount(nullptr, &reopened, h.connectors[1].id, 12));
        QCOMPARE(reopened.model()->find<Connector>(h.connectors[1].id)->pins.size(), size_t(12));
        QVERIFY(reopened.isModified());
    }

    void scrollModeAnchorsHiddenRows()
    {
        Connector c = makeConnector(u"BIG"_s, 100);
        ConnectorItem item(c);
        item.setDisplay(false, 10);
        QVERIFY(item.isScrollMode());
        QCOMPARE(item.visibleRowCount(), 10);
        QVERIFY(item.rowRect(50).isNull());
        item.ensureRowVisible(50);
        QVERIFY(!item.rowRect(50).isNull());
        QCOMPARE(item.firstVisibleRow(), 41);
        // Hidden rows anchor on the box edge, inside its height.
        const Anchor anchor = item.pinAnchor(0, QPointF(1000, 0));
        QCOMPARE(anchor.direction, 1);
        QVERIFY(anchor.point.y() <= item.boundingRect().bottom());
    }

    void pinSideAndReversedOrder()
    {
        // Box 300 wide, header 46, rows 20 high, leads 14 long.
        Connector c = makeConnector(u"J"_s, 3);
        ConnectorItem item(c);
        // Both sides (default): pin 0 attaches on the side facing the other end, at the tip
        // of the lead: x = 300 + 14 = 314 to the right, -14 to the left; y = 46 + 10 = 56.
        QCOMPARE(item.pinAnchor(0, QPointF(1000, 0)).point, QPointF(314, 56));
        QCOMPARE(item.pinAnchor(0, QPointF(-1000, 0)).point, QPointF(-14, 56));
        QCOMPARE(item.hitTest(QPointF(-7, 56)).part, ConnectorItem::Part::PinStub);

        // Left side only: always attaches on the left, and the right lead is gone.
        c.schematicPinSide = PinSide::Left;
        item.setConnector(c);
        const Anchor left = item.pinAnchor(0, QPointF(1000, 0));
        QCOMPARE(left.point, QPointF(-14, 56));
        QCOMPARE(left.direction, -1);
        QCOMPARE(item.hitTest(QPointF(307, 56)).part, ConnectorItem::Part::None);
        QCOMPARE(item.hitTest(QPointF(-7, 56)).part, ConnectorItem::Part::PinStub);

        // Reversed: the last pin (row 2) is drawn first. Pin 0 is now third from the top:
        // y = 46 + 2 * 20 + 10 = 96; a click in the top row (y 56) hits row 2.
        c.schematicPinSide = PinSide::Right;
        c.schematicReverseRows = true;
        item.setConnector(c);
        QCOMPARE(item.pinAnchor(0, QPointF(-1000, 0)).point, QPointF(314, 96));
        QCOMPARE(item.rowRect(2).top(), 46.0);
        QCOMPARE(item.hitTest(QPointF(100, 56)).row, 2);
        QCOMPARE(item.hitTest(QPointF(100, 96)).row, 0);

        // Scroll mode counts rows from the top as drawn: with 10 of 30 rows shown, making
        // pin 0 (drawn last, position 29) visible scrolls to position 20.
        Connector big = makeConnector(u"BIG"_s, 30);
        big.schematicReverseRows = true;
        ConnectorItem scrolled(big);
        scrolled.setDisplay(false, 10);
        scrolled.ensureRowVisible(0);
        QCOMPARE(scrolled.firstVisibleRow(), 20);
        QCOMPARE(scrolled.rowRect(0).top(), 46.0 + 9 * 20);
        QVERIFY(scrolled.rowRect(29).isNull());
    }

    void pinLayoutMenuIsUndoable()
    {
        Document doc;
        SelectionModel selection(doc.model());
        SchematicView view(&doc, &selection);
        doc.model()->reset(placedSample());
        const QString id = doc.model()->harness().connectors[0].id;
        view.setConnectorPinLayout(id, PinSide::Right, std::nullopt);
        view.setConnectorPinLayout(id, std::nullopt, true);
        QCOMPARE(doc.model()->find<Connector>(id)->schematicPinSide, PinSide::Right);
        QVERIFY(doc.model()->find<Connector>(id)->schematicReverseRows);
        doc.undoStack()->undo();
        QVERIFY(!doc.model()->find<Connector>(id)->schematicReverseRows);
        doc.undoStack()->undo();
        QCOMPARE(doc.model()->find<Connector>(id)->schematicPinSide, PinSide::Both);
    }

    void routesGoAroundObstacles()
    {
        // From end a (0, 0) out to (16, 0), to end b (200, 100) via (184, 100). The usual
        // route turns down a run at x = 100, through the box (80, 20)-(120, 80).
        const QRectF box(QPointF(80, 20), QPointF(120, 80));
        const QPointF a(0, 0), outA(16, 0), outB(184, 100), b(200, 100);
        const SchematicRoute free = routeSchematicWire(a, outA, outB, b, SchematicRouteStyle::Square, {}, {});
        QCOMPARE(free.points, (std::vector<QPointF>{a, outA, {100, 0}, {100, 100}, outB, b}));
        QVERIFY(!free.detoured && !free.blocked);

        // Around the box: any shortest way is 168 across and 100 down from (16, 0) to
        // (184, 100), and with turns costing extra it turns once, above or below the box.
        // With the straight ends merged into the legs that is 4 points, and
        // 16 + 168 + 100 + 16 = 300 long.
        const SchematicRoute around = routeSchematicWire(a, outA, outB, b, SchematicRouteStyle::Square, {}, {box});
        QVERIFY(around.detoured && !around.blocked);
        QCOMPARE(around.points.size(), size_t(4));
        qreal length = 0;
        for (size_t i = 1; i < around.points.size(); ++i) {
            length += QLineF(around.points[i - 1], around.points[i]).length();
            QVERIFY(!segmentCrossesRect(around.points[i - 1], around.points[i], box));
        }
        QCOMPARE(length, 300.0);
        // Above: (0,0) (184,0) (184,100) (200,100); below: (0,0) (16,0) (16,100) (200,100).
        QVERIFY(around.points[1] == QPointF(184, 0) || around.points[2] == QPointF(16, 100));

        // A dragged run clear of the box is kept: run at x = 150 misses it.
        const SchematicRoute dragged = routeSchematicWire(a, outA, outB, b, SchematicRouteStyle::Square, 150, {box});
        QVERIFY(!dragged.detoured);
        QCOMPARE(dragged.points[2], QPointF(150, 0));

        // Straight: from (16, 0) to (184, 100) the line passes x = 100 at y = 50, inside the
        // box, so it goes around too; with the box elsewhere it is 4 points.
        QVERIFY(routeSchematicWire(a, outA, outB, b, SchematicRouteStyle::Direct, {}, {box}).detoured);
        QCOMPARE(routeSchematicWire(a, outA, outB, b, SchematicRouteStyle::Direct, {}, {}).points,
                 (std::vector<QPointF>{a, outA, outB, b}));

        // An end inside a box: no way out, the usual route is drawn and flagged.
        const SchematicRoute blocked = routeSchematicWire(a, outA, outB, b, SchematicRouteStyle::Square, {},
                                                          {QRectF(QPointF(10, -10), QPointF(30, 10))});
        QVERIFY(blocked.blocked);
        QCOMPARE(blocked.points.size(), size_t(6));

        // Along an edge is not through: the top edge y = 20 of the box.
        QVERIFY(!segmentCrossesRect({0, 20}, {200, 20}, box));
        QVERIFY(segmentCrossesRect({0, 50}, {200, 50}, box));

        // 45-degree corners: (0,0) -> (100,0) -> (100,100) cut by 10 on each leg is
        // 90 + sqrt(10^2 + 10^2) + 90 = 194.142 long.
        const QPainterPath cut = chamferedPath({{0, 0}, {100, 0}, {100, 100}}, 10);
        QCOMPARE(cut.elementCount(), 4);
        QCOMPARE(QPointF(cut.elementAt(1)), QPointF(90, 0));
        QCOMPARE(QPointF(cut.elementAt(2)), QPointF(100, 10));
        QVERIFY(std::abs(cut.length() - 194.142) < 0.001);
    }

    void wiresDetourAroundConnectorsInTheirWay()
    {
        // J1 at (0, 0) and J3 at (800, 0), one pin each: pin 1's leads meet at y = 46 + 10 =
        // 56, from x = 314 (J1's right lead tip) to 786 (J3's left lead tip). J2 sits between
        // at (400, 0): box x 400-700, y 0-66, kept out with a margin of 6.
        Fixture f;
        Harness h;
        for (const auto &[label, x] : {std::pair{u"J1"_s, 0.0}, {u"J2"_s, 400.0}, {u"J3"_s, 800.0}}) {
            Connector c = makeConnector(label, 1);
            c.id = label;
            h.schematic.placements[c.id] = SchematicPlacement{QPointF(x, 0), false, 0, {}, {}};
            h.connectors.push_back(c);
        }
        Wire w;
        w.id = u"w"_s;
        w.endA = PinRef{u"J1"_s, h.connectors[0].pins[0].id};
        w.endB = PinRef{u"J3"_s, h.connectors[2].pins[0].id};
        h.wires.push_back(w);
        f.reset(h);
        WireItem *wire = f.scene()->wireItem(u"w"_s);
        QVERIFY(wire->isDetoured());
        QVERIFY(!wire->isBlocked());
        // Drawn above J2 (y = -6) or below it (y = 72): even its 10 wide hit area stays off
        // the box itself (x 400-700, y 0-66).
        QVERIFY(!wire->shape().intersects(QRectF(QPointF(400, 0), QPointF(700, 66))));
        QVERIFY(!wire->runDistance(QPointF(550, 56))); // no single run to drag

        // Moving J2 out of the way gives the plain straight route back.
        SchematicPlacement moved = h.schematic.placements[u"J2"_s];
        moved.position = QPointF(400, 400);
        f.document.undoStack()->push(new SetPlacementsCommand(f.model(), {{u"J2"_s, moved}}, {}));
        QVERIFY(!wire->isDetoured());
        // And moving it back makes the wire go around again (it is not one of J2's wires).
        f.document.undoStack()->undo();
        QVERIFY(wire->isDetoured());

        // Wire styles are undoable and saved.
        f.view.setWireRouteStyle(u"w"_s, SchematicRouteStyle::Angle45);
        QCOMPARE(f.model()->find<Wire>(u"w"_s)->schematicRouteStyle, SchematicRouteStyle::Angle45);
        f.document.undoStack()->undo();
        QCOMPARE(f.model()->find<Wire>(u"w"_s)->schematicRouteStyle, SchematicRouteStyle::Square);
    }

    // Section 10 performance sanity budget (documented in docs/PROJECT_PLAN.md and
    // README): with a 999-pin connector and 500 striped wires, building the scene must
    // take < 1500 ms and one full-view render < 1000 ms, even in a debug build.
    void largeConnectorPerformance()
    {
        Harness h = ecuHarness(999, 50, 10);
        QCOMPARE(h.wires.size(), size_t(500));
        Document document;
        SelectionModel selection(document.model());
        QElapsedTimer timer;
        timer.start();
        document.model()->reset(h);
        SchematicView view(&document, &selection);
        const qint64 buildMs = timer.elapsed();
        view.resize(1600, 1000);
        view.resetTransform();
        view.centerOn(QPointF(450, 900));

        QImage image(view.viewport()->size(), QImage::Format_ARGB32_Premultiplied);
        timer.restart();
        {
            QPainter painter(&image);
            view.render(&painter);
        }
        const qint64 renderMs = timer.elapsed();
        view.scale(0.1, 0.1); // zoomed out: everything visible
        timer.restart();
        {
            QPainter painter(&image);
            view.render(&painter);
        }
        const qint64 zoomedOutMs = timer.elapsed();
        qInfo("build %lld ms, render %lld ms, zoomed-out render %lld ms", buildMs, renderMs, zoomedOutMs);
        QVERIFY2(buildMs < 1500, qPrintable(QString::number(buildMs)));
        QVERIFY2(renderMs < 1000, qPrintable(QString::number(renderMs)));
        QVERIFY2(zoomedOutMs < 1000, qPrintable(QString::number(zoomedOutMs)));
    }

    // Wires that must go around connectors: a 7 x 7 grid of 8-pin connectors, each pin wired
    // to the connector three columns and three rows on, so most routes cross other boxes.
    // Building the scene and dragging a connector across the middle stay within budget, even
    // in a debug build (about 100 ms a step there; about 13 ms in a release build).
    void detourPerformance()
    {
        Harness h;
        constexpr int kSide = 7;
        for (int row = 0; row < kSide; ++row) {
            for (int column = 0; column < kSide; ++column) {
                Connector c = makeConnector(u"J%1"_s.arg(row * kSide + column), 8);
                h.schematic.placements[c.id] =
                    SchematicPlacement{QPointF(column * 450, row * 260), false, 0, {}, {}};
                h.connectors.push_back(c);
            }
        }
        for (int i = 0; i < kSide * kSide; ++i) {
            const Connector &from = h.connectors[size_t(i)];
            const Connector &to = h.connectors[size_t(((i / kSide + 3) % kSide) * kSide + (i % kSide + 3) % kSide)];
            for (int pin = 0; pin < 4; ++pin) {
                Wire w;
                w.id = newId();
                w.endA = PinRef{from.id, from.pins[size_t(pin)].id};
                w.endB = PinRef{to.id, to.pins[size_t(pin + 4)].id};
                h.wires.push_back(w);
            }
        }
        Document document;
        SelectionModel selection(document.model());
        QElapsedTimer timer;
        timer.start();
        document.model()->reset(h);
        SchematicView view(&document, &selection);
        const qint64 buildMs = timer.elapsed();
        int detoured = 0;
        for (const Wire &w : h.wires)
            detoured += view.schematicScene()->wireItem(w.id)->isDetoured() ? 1 : 0;
        // Drag the middle connector across five positions, as a mouse drag would.
        ConnectorItem *middle = view.schematicScene()->connectorItem(h.connectors[24].id);
        timer.restart();
        for (int step = 1; step <= 5; ++step)
            middle->setPos(middle->pos() + QPointF(37, 23));
        const qint64 dragMs = timer.elapsed();
        qInfo("%d of %d wires detoured; build %lld ms, 5 drag steps %lld ms", detoured, int(h.wires.size()),
              buildMs, dragMs);
        QVERIFY(detoured > 0);
        QVERIFY2(buildMs < 1500, qPrintable(QString::number(buildMs)));
        QVERIFY2(dragMs < 1500, qPrintable(QString::number(dragMs)));
    }

    void partWarningMarks()
    {
        // Terminal T20 takes 20 to 16 AWG (0.50852 to 1.33487 mm2 with the 2 % allowance).
        // J1.1 has T20 on a 14 AWG wire (2.08091 mm2): too large. J1.2 has T20 on 18 AWG
        // (0.82280 mm2): fits. The ring terminal R10 takes 12 to 10 AWG (from 3.24259 mm2),
        // so its 14 AWG wire is too small.
        Fixture f;
        Library lib;
        PinPart t20;
        t20.partNumber = u"T20"_s;
        t20.wireMin = Gauge{20, GaugeSystem::Awg};
        t20.wireMax = Gauge{16, GaugeSystem::Awg};
        PinPart ring;
        ring.partNumber = u"R10"_s;
        ring.wireMin = Gauge{12, GaugeSystem::Awg};
        ring.wireMax = Gauge{10, GaugeSystem::Awg};
        lib.pinParts = {t20, ring};
        f.model()->setUserLibrary(lib);

        Harness h;
        Connector j1 = makeConnector(u"J1"_s, 3);
        j1.pins[0].terminalPartNumber = u"T20"_s;
        j1.pins[1].terminalPartNumber = u"T20"_s;
        h.connectors = {j1};
        h.schematic.placements[j1.id] = SchematicPlacement{QPointF(0, 0), false, 0, {}, {}};
        FreeEnd ringEnd{newId(), FreeEndKind::RingTerminal, u"GND"_s, u"R10"_s, {}};
        h.freeEnds = {ringEnd};
        h.schematic.placements[ringEnd.id] = SchematicPlacement{QPointF(450, 40), false, 0, {}, {}};
        auto wire = [&](int pin, double gauge) {
            Wire w;
            w.id = newId();
            w.endA = PinRef{j1.id, j1.pins[size_t(pin)].id};
            w.endB = FreeEndRef{ringEnd.id};
            w.gauge = {gauge, GaugeSystem::Awg};
            return w;
        };
        h.wires = {wire(0, 14), wire(1, 18)};
        f.reset(h);
        QTest::qWait(1);

        ConnectorItem *item = f.scene()->connectorItem(j1.id);
        QVERIFY(item->hasPartWarnings());
        QVERIFY(item->partWarning(0).contains(u"14 AWG"_s));
        QVERIFY(item->partWarning(1).isEmpty());
        QVERIFY(item->partWarning(2).isEmpty());
        const QPointF row0 = item->mapToScene(item->partWarningRect(0).center());
        QCOMPARE(f.scene()->partWarningAt(row0), item->partWarning(0));
        QVERIFY(f.scene()->partWarningAt(item->mapToScene(item->partWarningRect(1).center())).isEmpty());
        // The header mark lists every marked pin.
        QCOMPARE(f.scene()->partWarningAt(item->mapToScene(item->headerWarningRect().center())),
                 item->partWarning(0));
        // Ring terminal: two wires, 14 + 18 AWG = 2.90 mm2 < 3.24259: too small.
        FreeEndItem *ringItem = f.scene()->freeEndItem(ringEnd.id);
        QVERIFY(ringItem->partWarning().contains(u"R10"_s));
        QCOMPARE(f.scene()->partWarningAt(ringItem->mapToScene(QPointF(0, 0))), ringItem->partWarning());

        if (!imageDir().isEmpty()) {
            f.view.centerOn(QPointF(300, 60));
            f.view.scale(2, 2);
            f.view.grab().save(imageDir() + u"/schematic-part-warnings.png"_s);
        }

        // Preference off: no marks.
        preferences::setCheckParts(false);
        f.document.partWarnings()->refresh();
        QVERIFY(!item->hasPartWarnings());
        QVERIFY(ringItem->partWarning().isEmpty());
        preferences::setCheckParts(true);
        f.document.partWarnings()->refresh();
        QVERIFY(item->hasPartWarnings());

        // A scene without warnings attached (as printed) shows none.
        SelectionModel otherSelection(f.model());
        SchematicScene printScene(f.model(), &otherSelection);
        QVERIFY(!printScene.connectorItem(j1.id)->hasPartWarnings());
    }

    // Writes screenshots for manual review when TBH_SCREENSHOT_DIR is set.
    void screenshots()
    {
        if (imageDir().isEmpty())
            QSKIP("TBH_SCREENSHOT_DIR not set");
        Fixture f;
        Harness h = ecuHarness(300, 6, 8);
        h.schematic.placements[h.connectors[0].id].maxVisibleRows = 40;
        f.reset(h);
        f.view.resize(1400, 900);
        f.view.zoomToFit();
        f.view.grab().save(imageDir() + u"/schematic-fit.png"_s);
        f.view.resetTransform();
        f.view.centerOn(QPointF(450, 300));
        f.view.grab().save(imageDir() + u"/schematic-100.png"_s);

        // One free end of each kind, wired to a connector, plus an unwired eyelet.
        Harness ends;
        ends.connectors = {makeConnector(u"J1"_s, 4)};
        ends.schematic.placements[ends.connectors[0].id] = SchematicPlacement{QPointF(0, 0), false, 0, {}};
        const FreeEndKind kinds[] = {FreeEndKind::FlyingLead, FreeEndKind::Eyelet, FreeEndKind::RingTerminal,
                                     FreeEndKind::Bare};
        for (int i = 0; i < 4; ++i) {
            FreeEnd end{newId(), kinds[i], i == 1 ? u"GND"_s : QString(), {}, {}};
            ends.schematic.placements[end.id] = SchematicPlacement{QPointF(450, 40 + i * 60), false, 0, {}};
            Wire w;
            w.id = newId();
            w.endA = PinRef{ends.connectors[0].id, ends.connectors[0].pins[size_t(i)].id};
            w.endB = FreeEndRef{end.id};
            w.baseColor = u"RED"_s;
            w.gauge = {20, GaugeSystem::Awg};
            ends.wires.push_back(w);
            ends.freeEnds.push_back(end);
        }
        FreeEnd loose{newId(), FreeEndKind::Eyelet, {}, {}, {}};
        ends.schematic.placements[loose.id] = SchematicPlacement{QPointF(600, 100), false, 0, {}};
        ends.freeEnds.push_back(loose);
        f.reset(ends);
        f.view.centerOn(QPointF(350, 120));
        f.view.scale(2, 2);
        f.view.grab().save(imageDir() + u"/schematic-free-ends.png"_s);

        // Routing: J1 (leads on the right) wired past J2 to J3 (leads on the left, pins
        // reversed): square, 45-degree and straight wires going around J2.
        Harness routes;
        for (const auto &[label, at] : {std::pair{u"J1"_s, QPointF(0, 0)}, {u"J2"_s, QPointF(420, 30)},
                                        {u"J3"_s, QPointF(840, 0)}}) {
            Connector c = makeConnector(label, 4);
            c.id = label;
            routes.schematic.placements[c.id] = SchematicPlacement{at, false, 0, {}, {}};
            routes.connectors.push_back(c);
        }
        routes.connectors[0].schematicPinSide = PinSide::Right;
        routes.connectors[2].schematicPinSide = PinSide::Left;
        routes.connectors[2].schematicReverseRows = true;
        const SchematicRouteStyle styles[] = {SchematicRouteStyle::Square, SchematicRouteStyle::Angle45,
                                              SchematicRouteStyle::Direct, SchematicRouteStyle::Square};
        const char *colors[] = {"RED", "BLU", "GRN", "YEL"};
        for (int i = 0; i < 4; ++i) {
            Wire w;
            w.id = newId();
            w.endA = PinRef{u"J1"_s, routes.connectors[0].pins[size_t(i)].id};
            w.endB = PinRef{u"J3"_s, routes.connectors[2].pins[size_t(i)].id};
            w.baseColor = QString::fromLatin1(colors[i]);
            w.gauge = {20, GaugeSystem::Awg};
            w.schematicRouteStyle = styles[i];
            routes.wires.push_back(w);
        }
        f.reset(routes);
        f.view.resize(1400, 600);
        f.view.zoomToFit();
        f.view.grab().save(imageDir() + u"/schematic-routes.png"_s);

        // Ground, chassis ground and power symbols, an outline around J1, and a selected
        // wire with its end handles.
        Harness symbols = ends;
        symbols.freeEnds[0].symbol = SchematicSymbol::Power;
        symbols.freeEnds[0].label = u"12V+"_s;
        symbols.freeEnds[1].symbol = SchematicSymbol::Ground;
        symbols.freeEnds[2].symbol = SchematicSymbol::ChassisGround;
        symbols.notes.push_back(Note{newId(), NoteCanvas::Schematic, u"Steering wheel"_s, QPointF(-40, -60), {},
                                     QSizeF(400, 200), {}});
        f.reset(symbols);
        Selection selectedWire;
        selectedWire.wires.insert(symbols.wires[3].id);
        f.selection.setSelection(selectedWire);
        f.view.resize(1400, 900);
        f.view.zoomToFit();
        f.view.grab().save(imageDir() + u"/schematic-symbols-outline.png"_s);
        f.view.resetTransform();

        // A factory harness (dashed) cut and spliced into an add-on.
        Harness addOn = placedSample();
        addOn.connectors[1].factory = true;
        addOn.wires[0].factory = true;
        addOn.wires[0].baseColor = u"GRN"_s;
        addOn.wires[0].gauge = {18, GaugeSystem::Awg};
        f.reset(addOn);
        f.view.cutWireAt(u"w1"_s, QPointF(510, 56), std::nullopt); // between ECU and SENSOR
        f.view.replaceWithSplice(std::get<FreeEndRef>(f.model()->find<Wire>(u"w1"_s)->endB).freeEndId);
        f.view.resize(1400, 900);
        f.view.zoomToFit();
        f.view.grab().save(imageDir() + u"/schematic-cut-factory.png"_s);
        f.view.resetTransform();

        // A shielded twisted pair and a bought triple with tags.
        Harness cables = placedSample();
        Cable tp;
        tp.id = u"tp"_s;
        tp.label = u"CAN"_s;
        tp.wireIds = {u"w1"_s, u"w4"_s};
        tp.shieldWireId = u"w2"_s;
        cables.cables = {tp};
        f.reset(cables);
        f.view.resize(1400, 900);
        f.view.zoomToFit();
        f.view.grab().save(imageDir() + u"/schematic-cables.png"_s);
        f.view.resetTransform();
        f.view.centerOn(QPointF(450, 100));
        f.view.scale(2, 2);
        f.view.grab().save(imageDir() + u"/schematic-cables-zoom.png"_s);
        f.view.resetTransform();

        // Five twisted conductors between two connectors at different heights.
        Harness five = ecuHarness(5, 1, 5);
        five.schematic.placements[five.connectors[1].id].position = QPointF(700, -260);
        Cable bundle;
        bundle.id = u"five"_s;
        bundle.label = u"TP1"_s;
        for (const Wire &w : five.wires)
            bundle.wireIds.push_back(w.id);
        five.cables = {bundle};
        f.reset(five);
        f.view.resize(1400, 900);
        f.view.zoomToFit();
        f.view.grab().save(imageDir() + u"/schematic-cable-five.png"_s);
        f.view.resetTransform();

        // A pair on pins 1 and 3 with LIN on pin 2 between, and a pair whose CanLow swaps
        // places with LIN at the far end: LIN stays outside the bundle.
        for (const bool swapped : {false, true}) {
            Harness three = ecuHarness(3, 1, 3);
            three.schematic.placements[three.connectors[1].id].position = QPointF(600, 30);
            Cable pair;
            pair.id = u"pair"_s;
            pair.label = u"TP1"_s;
            if (swapped) {
                std::swap(three.wires[1].endB, three.wires[2].endB); // CanLow to 3, LIN to 2
                pair.wireIds = {three.wires[0].id, three.wires[1].id};
            } else {
                pair.wireIds = {three.wires[0].id, three.wires[2].id};
            }
            three.wires[1 + int(swapped)].baseColor = u"GRN"_s;
            three.wires[1 + int(swapped)].stripeColor.clear();
            three.cables = {pair};
            f.reset(three);
            f.view.resize(1400, 500);
            f.view.zoomToFit();
            f.view.grab().save(imageDir() + (swapped ? u"/schematic-cable-swapped.png"_s : u"/schematic-cable-between.png"_s));
            f.view.resetTransform();
        }

        // Whole window, dark theme, with a wire and then a connector selected.
        const QString file = imageDir() + u"/sample.tbh"_s;
        QVERIFY(io::writeTbhFile(file, h, nullptr));
        Theme theme;
        theme.setMode(Theme::Mode::Dark);
        MainWindow window(&theme);
        window.resize(1600, 950);
        window.show();
        QVERIFY(window.openFile(file));
        QTest::qWait(20);
        auto *view = window.findChild<SchematicView *>();
        auto *selection = window.findChild<SelectionModel *>();
        Selection wire;
        wire.wires.insert(h.wires[3].id);
        selection->setSelection(wire);
        QTest::qWait(20);
        window.grab().save(imageDir() + u"/window-wire.png"_s);
        Selection connector;
        connector.connectors.insert(h.connectors[0].id);
        selection->setSelection(connector);
        view->resetTransform();
        view->centerOn(QPointF(450, 300));
        QTest::qWait(20);
        window.grab().save(imageDir() + u"/window-connector.png"_s);

        // Sheet tabs: two sheets, light theme, a wire crossing between them.
        Harness sheets = placedSample();
        sheets.schematic.sheets = {SchematicSheet{kDefaultSheetId, u"Engine"_s, {}}, SchematicSheet{u"dash"_s, u"Dash"_s, {}}};
        sheets.schematic.placements[u"sensor"_s].sheetId = u"dash"_s;
        sheets.schematic.placements[u"lamp"_s].sheetId = u"dash"_s;
        QVERIFY(io::writeTbhFile(file, sheets, nullptr));
        theme.setMode(Theme::Mode::Light);
        QVERIFY(window.openFile(file));
        selection->setSelection({});
        view->resetTransform();
        view->scale(1.5, 1.5);
        view->centerOn(QPointF(300, 150));
        QTest::qWait(20);
        window.grab().save(imageDir() + u"/window-sheets.png"_s);
        theme.setMode(Theme::Mode::System);
    }
};

QTEST_MAIN(TestSchematic)
#include "tst_schematic.moc"
