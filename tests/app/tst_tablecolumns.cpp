// SPDX-License-Identifier: GPL-3.0-or-later
#include "../core/SampleHarness.h"
#include "Document.h"
#include "Preferences.h"
#include "bom/BomView.h"
#include "commands/HarnessCommands.h"
#include "print/PdfExport.h"
#include "ui/LibraryPanel.h"
#include "ui/PreferencesDialog.h"
#include "ui/TableColumns.h"
#include "ui/properties/ConnectorPanel.h"

#include <QAction>
#include <QCheckBox>
#include <QFile>
#include <QClipboard>
#include <QGuiApplication>
#include <QHeaderView>
#include <QMenu>
#include <QSettings>
#include <QSignalSpy>
#include <QStandardPaths>
#include <QTableView>
#include <QTabWidget>
#include <QTableWidget>
#include <QTemporaryDir>
#include <QTest>

using namespace tbh;
using namespace tbh::app;
using namespace tbh::testing;
using namespace Qt::StringLiterals;

namespace {

// A table with columns A..D (keys a..d).
std::unique_ptr<QTableWidget> makeTable()
{
    auto table = std::make_unique<QTableWidget>(3, 4);
    table->setHorizontalHeaderLabels({u"A"_s, u"B"_s, u"C"_s, u"D"_s});
    table->resize(600, 300);
    return table;
}

const QStringList kKeys{u"a"_s, u"b"_s, u"c"_s, u"d"_s};

QAction *menuAction(QMenu *menu, const QString &text)
{
    for (QAction *action : menu->actions()) {
        if (action->text() == text)
            return action;
    }
    return nullptr;
}

QStringList toggleTexts(QMenu *menu)
{
    QStringList texts;
    for (QAction *action : menu->actions()) {
        if (action->property("columnKey").isValid())
            texts << action->text();
    }
    return texts;
}

// A width change made by the user: inside a mouse press on the header, like a drag on a
// section edge.
void userResize(QTableView *table, int logical, int width)
{
    QWidget *viewport = table->horizontalHeader()->viewport();
    const QPoint far(viewport->width() - 2, viewport->height() / 2); // past the sections: no sort
    QTest::mousePress(viewport, Qt::LeftButton, {}, far);
    table->horizontalHeader()->resizeSection(logical, width);
    QTest::mouseRelease(viewport, Qt::LeftButton, {}, far);
}

} // namespace

class TestTableColumns : public QObject
{
    Q_OBJECT

private slots:
    void initTestCase()
    {
        QStandardPaths::setTestModeEnabled(true);
        QCoreApplication::setOrganizationName(u"tbh-tests"_s);
        QCoreApplication::setApplicationName(u"tst_tablecolumns"_s);
    }

    void init() { QSettings().clear(); }
    void cleanupTestCase() { QSettings().clear(); }

    void reorderHideAndReload()
    {
        {
            auto table = makeTable();
            TableColumns *columns = TableColumns::install(table.get(), u"t"_s, kKeys);
            QVERIFY(TableColumns::find(table.get()) == columns);
            QHeaderView *header = table->horizontalHeader();
            QVERIFY(header->sectionsMovable());
            QVERIFY(header->isFirstSectionMovable());
            QCOMPARE(columns->visibleKeys(), kKeys);
            QVERIFY(!columns->isCustomized());

            QSignalSpy changed(columns, &TableColumns::columnsChanged);
            // A drag moves the section like this: A to the third place.
            header->moveSection(0, 2);
            QCOMPARE(columns->visibleKeys(), (QStringList{u"b"_s, u"c"_s, u"a"_s, u"d"_s}));
            QCOMPARE(changed.count(), 1);
            columns->setColumnShown(2, false); // C
            QCOMPARE(columns->visibleKeys(), (QStringList{u"b"_s, u"a"_s, u"d"_s}));
            QCOMPARE(columns->hiddenKeys(), QStringList{u"c"_s});
            QVERIFY(table->isColumnHidden(2));
            QVERIFY(columns->isOrderCustomized());
            QCOMPARE(changed.count(), 2);
            // Cells are still read by model column: only the view's order changed.
            table->setItem(0, 0, new QTableWidgetItem(u"cell A"_s));
            QCOMPARE(table->item(0, 0)->text(), u"cell A"_s);
        }
        QSettings settings;
        QCOMPARE(settings.value(u"tables/t/order"_s).toStringList(), (QStringList{u"b"_s, u"c"_s, u"a"_s, u"d"_s}));
        QCOMPARE(settings.value(u"tables/t/hidden"_s).toStringList(), QStringList{u"c"_s});

        // The next table of that name comes up the same way; another name does not.
        auto again = makeTable();
        TableColumns *columns = TableColumns::install(again.get(), u"t"_s, kKeys);
        QCOMPARE(columns->visibleKeys(), (QStringList{u"b"_s, u"a"_s, u"d"_s}));
        QVERIFY(again->isColumnHidden(2));
        auto other = makeTable();
        QCOMPARE(TableColumns::install(other.get(), u"other"_s, kKeys)->visibleKeys(), kKeys);
    }

    // A real mouse drag on a header moves the column and saves it.
    void dragAHeader()
    {
        auto table = makeTable();
        table->show();
        QVERIFY(QTest::qWaitForWindowExposed(table.get()));
        TableColumns *columns = TableColumns::install(table.get(), u"drag"_s, kKeys);
        QHeaderView *header = table->horizontalHeader();
        QWidget *viewport = header->viewport();
        const int y = viewport->height() / 2;
        const QPoint start(header->sectionViewportPosition(0) + header->sectionSize(0) / 2, y);
        const QPoint end(header->sectionViewportPosition(2) + header->sectionSize(2) * 3 / 4, y);
        QTest::mousePress(viewport, Qt::LeftButton, {}, start);
        for (int step = 1; step <= 10; ++step)
            QTest::mouseMove(viewport, start + (end - start) * step / 10);
        QTest::mouseRelease(viewport, Qt::LeftButton, {}, end);
        QCOMPARE(columns->visibleKeys(), (QStringList{u"b"_s, u"c"_s, u"a"_s, u"d"_s}));
        QCOMPARE(QSettings().value(u"tables/drag/order"_s).toStringList(),
                 (QStringList{u"b"_s, u"c"_s, u"a"_s, u"d"_s}));
    }

    void movingSkipsHiddenColumnsAndOneColumnStays()
    {
        auto table = makeTable();
        TableColumns *columns = TableColumns::install(table.get(), u"t"_s, kKeys);
        columns->setColumnShown(1, false); // B
        // A one place right passes the hidden B: C, A, D shown.
        columns->moveColumn(0, 1);
        QCOMPARE(columns->visibleKeys(), (QStringList{u"c"_s, u"a"_s, u"d"_s}));
        // Past the end stops at the end; a hidden column does not move.
        columns->moveColumn(2, -5); // C
        QCOMPARE(columns->visibleKeys().first(), u"c"_s);
        columns->moveColumn(0, 9); // A
        QCOMPARE(columns->visibleKeys(), (QStringList{u"c"_s, u"d"_s, u"a"_s}));
        columns->moveColumn(1, 1); // B is hidden
        QCOMPARE(columns->visibleKeys(), (QStringList{u"c"_s, u"d"_s, u"a"_s}));

        columns->setColumnShown(2, false);
        columns->setColumnShown(3, false);
        QCOMPARE(columns->visibleKeys(), QStringList{u"a"_s});
        columns->setColumnShown(0, false); // the last one stays
        QCOMPARE(columns->visibleKeys(), QStringList{u"a"_s});
        // Its menu entry cannot be unticked.
        std::unique_ptr<QMenu> menu(columns->createMenu(0, nullptr));
        QVERIFY(!menuAction(menu.get(), u"A"_s)->isEnabled());
        QVERIFY(menuAction(menu.get(), u"B"_s)->isEnabled());
    }

    void defaultLayoutIsNotSaved()
    {
        auto table = makeTable();
        TableColumns *columns = TableColumns::install(table.get(), u"t"_s, kKeys);
        columns->moveColumn(0, 1);
        QVERIFY(QSettings().contains(u"tables/t/order"_s));
        columns->moveColumn(0, -1); // back where it was
        QVERIFY(!columns->isCustomized());
        QVERIFY(!QSettings().contains(u"tables/t/order"_s));
        QVERIFY(!QSettings().contains(u"tables/t/hidden"_s));
    }

    // A column out of use is hidden without touching what the user chose.
    void unusedColumn()
    {
        auto table = makeTable();
        TableColumns *columns = TableColumns::install(table.get(), u"t"_s, kKeys);
        columns->setColumnUnused(1, true); // B
        QCOMPARE(columns->visibleKeys(), (QStringList{u"a"_s, u"c"_s, u"d"_s}));
        QVERIFY(!columns->isCustomized());
        std::unique_ptr<QMenu> menu(columns->createMenu(0, table.get()));
        QCOMPARE(toggleTexts(menu.get()), (QStringList{u"A"_s, u"C"_s, u"D"_s}));
        columns->setColumnShown(2, false); // the user hides C: only C is saved
        QCOMPARE(QSettings().value(u"tables/t/hidden"_s).toStringList(), QStringList{u"c"_s});
        columns->setColumnUnused(1, false);
        QCOMPARE(columns->visibleKeys(), (QStringList{u"a"_s, u"b"_s, u"d"_s}));
        // Hidden by the user, it stays hidden when in use again.
        columns->setColumnUnused(2, true);
        columns->setColumnUnused(2, false);
        QCOMPARE(columns->hiddenKeys(), QStringList{u"c"_s});
        // Reset shows the user's hidden ones, not one out of use.
        columns->setColumnUnused(1, true);
        columns->reset();
        QCOMPARE(columns->visibleKeys(), (QStringList{u"a"_s, u"c"_s, u"d"_s}));
        // The last shown column stays.
        columns->setColumnShown(0, false);
        columns->setColumnShown(2, false);
        columns->setColumnUnused(3, true);
        QCOMPARE(columns->visibleKeys(), QStringList{u"d"_s});
    }

    // "With waste" shows only while there is waste to add.
    void wasteColumnsFollowTheSettings()
    {
        Document document;
        document.model()->setUserLibrary(bomLibrary());
        Harness h = bomSample(); // 5 % for both
        document.model()->reset(h);
        BomView view(&document);
        auto shown = [&](const QString &table) {
            return TableColumns::find(view.findChild<QTableWidget *>(table))->visibleKeys().contains(u"withWaste"_s);
        };
        QVERIFY(shown(u"wireTable"_s) && shown(u"cableTable"_s) && shown(u"sleevingTable"_s));
        Settings settings = h.settings;
        settings.wasteFactorWirePercent = 0;
        document.undoStack()->push(new SetHarnessSettingsCommand(document.model(), settings));
        QTRY_VERIFY(!shown(u"wireTable"_s));
        QVERIFY(!shown(u"cableTable"_s));
        QVERIFY(shown(u"sleevingTable"_s));
        document.undoStack()->undo();
        QTRY_VERIFY(shown(u"wireTable"_s));
        settings = Settings{}; // a new harness: no waste
        document.undoStack()->push(new SetHarnessSettingsCommand(document.model(), settings));
        QTRY_VERIFY(!shown(u"sleevingTable"_s));
    }

    // Saved by an older version (no B or D yet) or naming a column since removed.
    void columnsTheSavedLayoutDoesNotKnowGoAtTheEnd()
    {
        QSettings settings;
        settings.setValue(u"tables/t/order"_s, QStringList{u"c"_s, u"gone"_s, u"a"_s, u"c"_s});
        settings.setValue(u"tables/t/hidden"_s, QStringList{u"gone"_s, u"a"_s});
        auto table = makeTable();
        TableColumns *columns = TableColumns::install(table.get(), u"t"_s, kKeys);
        QCOMPARE(columns->visibleKeys(), (QStringList{u"c"_s, u"b"_s, u"d"_s}));
        QCOMPARE(columns->hiddenKeys(), QStringList{u"a"_s});

        // Every column hidden (a hand-edited file, say): the first shown one comes back.
        settings.setValue(u"tables/u/hidden"_s, kKeys);
        auto other = makeTable();
        QCOMPARE(TableColumns::install(other.get(), u"u"_s, kKeys)->visibleKeys(), QStringList{u"a"_s});
    }

    void headerMenu()
    {
        auto table = makeTable();
        table->setHorizontalHeaderItem(3, new QTableWidgetItem(QString()));
        table->setHorizontalHeaderItem(1, new QTableWidgetItem(u"Size & fit"_s));
        TableColumns *columns = TableColumns::install(table.get(), u"t"_s, kKeys);
        columns->setMenuName(3, u"Approximate"_s);
        QHeaderView *header = table->horizontalHeader();
        QCOMPARE(header->contextMenuPolicy(), Qt::CustomContextMenu);

        std::unique_ptr<QMenu> menu(columns->createMenu(0, nullptr));
        QVERIFY(!menuAction(menu.get(), u"Move Column &Left"_s)->isEnabled());
        QVERIFY(menuAction(menu.get(), u"Move Column &Right"_s)->isEnabled());
        // One entry per column as shown; an empty heading uses its menu name, & stays a &.
        QCOMPARE(toggleTexts(menu.get()), (QStringList{u"A"_s, u"Size && fit"_s, u"C"_s, u"Approximate"_s}));
        QVERIFY(!menuAction(menu.get(), u"Reset &Columns"_s)->isEnabled());
        menuAction(menu.get(), u"Move Column &Right"_s)->trigger();
        QCOMPARE(columns->visibleKeys(), (QStringList{u"b"_s, u"a"_s, u"c"_s, u"d"_s}));
        menuAction(menu.get(), u"C"_s)->trigger(); // untick
        QVERIFY(table->isColumnHidden(2));

        // The menu follows the new order; on no column, nothing moves.
        menu.reset(columns->createMenu(-1, nullptr));
        QCOMPARE(toggleTexts(menu.get()), (QStringList{u"Size && fit"_s, u"A"_s, u"C"_s, u"Approximate"_s}));
        QVERIFY(!menuAction(menu.get(), u"C"_s)->isChecked());
        QVERIFY(!menuAction(menu.get(), u"Move Column &Left"_s)->isEnabled());
        QVERIFY(!menuAction(menu.get(), u"Move Column &Right"_s)->isEnabled());
        // Last shown column: no Move Right.
        menu.reset(columns->createMenu(3, nullptr));
        QVERIFY(menuAction(menu.get(), u"Move Column &Left"_s)->isEnabled());
        QVERIFY(!menuAction(menu.get(), u"Move Column &Right"_s)->isEnabled());

        // Reset: default order, all shown, nothing saved.
        QSignalSpy resetSpy(columns, &TableColumns::resetRequested);
        QAction *reset = menuAction(menu.get(), u"Reset &Columns"_s);
        QVERIFY(reset->isEnabled());
        reset->trigger();
        QCOMPARE(resetSpy.count(), 1);
        QCOMPARE(columns->visibleKeys(), kKeys);
        QVERIFY(!columns->isCustomized());
        QSettings settings;
        settings.beginGroup(u"tables/t"_s);
        QVERIFY(settings.childKeys().isEmpty());
    }

    // Off (the default): widths are not remembered. On: a width the user drags comes back,
    // scaled to the text size.
    void widthsWithThePreference()
    {
        QVERIFY(!preferences::rememberColumnWidths());
        {
            auto table = makeTable();
            TableColumns *columns = TableColumns::install(table.get(), u"w"_s, kKeys);
            userResize(table.get(), 1, 250);
            QVERIFY(!QSettings().contains(u"tables/w/widths"_s));
            QVERIFY(!columns->isCustomized());
        }
        preferences::setRememberColumnWidths(true);
        QFont font = QApplication::font();
        font.setPointSize(10);
        const qreal line10 = QFontMetricsF(font).height();
        {
            auto table = makeTable();
            table->setFont(font);
            TableColumns *columns = TableColumns::install(table.get(), u"w"_s, kKeys);
            // Widths set by code (fitting to contents) are not the user's.
            table->horizontalHeader()->resizeSection(0, 77);
            QVERIFY(!QSettings().contains(u"tables/w/widths"_s));
            userResize(table.get(), 1, 250);
            QVERIFY(columns->isCustomized());
            QCOMPARE(QSettings().value(u"tables/w/widths"_s).toMap().value(u"b"_s).toDouble(), 250 / line10);
        }
        {
            // At the same text size: the same width.
            auto table = makeTable();
            table->setFont(font);
            TableColumns::install(table.get(), u"w"_s, kKeys);
            QCOMPARE(table->columnWidth(1), 250);
            // After the table fits its columns, applyWidths() puts it back.
            table->resizeColumnsToContents();
            QVERIFY(table->columnWidth(1) != 250);
            TableColumns::find(table.get())->applyWidths();
            QCOMPARE(table->columnWidth(1), 250);
        }
        {
            // Twice the text size: about twice as wide.
            QFont big = font;
            big.setPointSize(20);
            auto table = makeTable();
            table->setFont(big);
            TableColumns *columns = TableColumns::install(table.get(), u"w"_s, kKeys);
            QCOMPARE(table->columnWidth(1), qRound(250 / line10 * QFontMetricsF(big).height()));
            QVERIFY(table->columnWidth(1) > 400);
            // Reset forgets the width and fits the columns again.
            columns->reset();
            QVERIFY(!QSettings().contains(u"tables/w/widths"_s));
            QVERIFY(table->columnWidth(1) < 400);
        }
        // Off again: the saved width is not applied.
        QSettings().setValue(u"tables/w/widths"_s, QVariantMap{{u"b"_s, 30.0}});
        preferences::setRememberColumnWidths(false);
        auto table = makeTable();
        TableColumns::install(table.get(), u"w"_s, kKeys);
        QVERIFY(table->columnWidth(1) < 300);
    }

    void preferencesCheckBox()
    {
        PreferencesDialog dialog;
        auto *box = dialog.findChild<QCheckBox *>(u"rememberColumnWidths"_s);
        QVERIFY(box);
        QVERIFY(!box->isChecked());
        box->setChecked(true);
        dialog.accept();
        QVERIFY(preferences::rememberColumnWidths());
        preferences::setRememberColumnWidths(false);
    }

    // The Cut List tab's columns decide the printed cut list's columns.
    void cutListPrintsAsArranged()
    {
        Document document;
        document.model()->setUserLibrary(bomLibrary());
        document.model()->reset(bomSample());
        BomView view(&document);
        auto *cutList = view.findChild<QTableWidget *>(u"cutListTable"_s);
        TableColumns *columns = TableColumns::find(cutList);
        QVERIFY(columns);
        QCOMPARE(columns->keys(), cutListColumnKeys());
        QCOMPARE(view.cutListPrintColumns(), QStringList());
        // Every BOM table can be arranged.
        for (const QString &name : {u"wireTable"_s, u"cableTable"_s, u"sleevingTable"_s, u"partsTable"_s,
                                    u"extrasTable"_s})
            QVERIFY2(TableColumns::find(view.findChild<QTableWidget *>(name)), qPrintable(name));

        const Harness &h = document.model()->harness();
        const Library &lib = document.model()->library();
        // As it comes: the printed default (From and To after the length).
        QCOMPARE(cutListText(h, lib, view.cutListPrintColumns()).front(),
                 (QStringList{u"Cut"_s, u"#"_s, u"Circuit"_s, u"Wire"_s, u"Gauge"_s, u"Color"_s, u"Type"_s,
                              u"Cable"_s, u"Cut length"_s, u"From"_s, u"To"_s, u"Note"_s}));

        // Only hidden columns: the printed order without them.
        const int circuit = int(cutListColumnKeys().indexOf(u"circuit"_s));
        const int cable = int(cutListColumnKeys().indexOf(u"cable"_s));
        columns->setColumnShown(circuit, false);
        columns->setColumnShown(cable, false);
        QCOMPARE(cutListText(h, lib, view.cutListPrintColumns()).front(),
                 (QStringList{u"Cut"_s, u"#"_s, u"Wire"_s, u"Gauge"_s, u"Color"_s, u"Type"_s, u"Cut length"_s,
                              u"From"_s, u"To"_s, u"Note"_s}));

        // Moved columns: printed as shown. Cut length first.
        const int length = int(cutListColumnKeys().indexOf(u"length"_s));
        cutList->horizontalHeader()->moveSection(cutList->horizontalHeader()->visualIndex(length), 0);
        const std::vector<QStringList> text = cutListText(h, lib, view.cutListPrintColumns());
        QCOMPARE(text.front(), (QStringList{u"Cut length"_s, u"Cut"_s, u"#"_s, u"Wire"_s, u"From"_s, u"To"_s,
                                            u"Color"_s, u"Gauge"_s, u"Type"_s, u"Note"_s}));
        // Rows follow their headers: the first wire in cutting order, # 1, and its length first.
        QCOMPARE(text.size(), size_t(1 + cutList->rowCount()));
        QCOMPARE(text[1].size(), text.front().size());
        QCOMPARE(text[1][2], u"1"_s);
        QVERIFY(text[1][0].endsWith(u" in"_s) || text[1][0].endsWith(u" mm"_s) || text[1][0] == u"—"_s);

        // The PDF writes with those columns.
        QTemporaryDir dir;
        PdfExportOptions options;
        options.cutListColumns = view.cutListPrintColumns();
        QCOMPARE(exportCutList(*document.model(), dir.filePath(u"cut.pdf"_s), options, nullptr), 1);
        if (const QString out = qEnvironmentVariable("TBH_SCREENSHOT_DIR"); !out.isEmpty()) {
            QFile::remove(out + u"/columns-cutlist.pdf"_s);
            QFile::copy(dir.filePath(u"cut.pdf"_s), out + u"/columns-cutlist.pdf"_s);
        }

        // A column shown again is fitted to its text, not left squashed.
        columns->setColumnShown(circuit, true);
        QVERIFY(cutList->columnWidth(circuit) >= cutList->horizontalHeader()->sectionSizeHint(circuit));

        // The next BOM (e.g. after a restart) has the same columns.
        BomView next(&document);
        QCOMPARE(next.cutListPrintColumns(), view.cutListPrintColumns());
    }

    // Unknown keys are skipped and an empty list prints the default columns.
    void cutListTextColumns()
    {
        const Harness h = bomSample();
        const Library lib = bomLibrary();
        QCOMPARE(cutListText(h, lib, {}).front().size(), 12);
        QCOMPARE(cutListText(h, lib, {u"wire"_s, u"nope"_s, u"wire"_s, u"note"_s}).front(),
                 (QStringList{u"Wire"_s, u"Note"_s}));
    }

    // Copy and paste in the pin table follow the columns as shown.
    void pinTableCopyPasteFollowsShownColumns()
    {
        Document doc;
        Harness h = doc.model()->harness();
        Connector c;
        c.id = u"c1"_s;
        c.label = u"X1"_s;
        for (int i = 1; i <= 3; ++i)
            c.pins.push_back(Pin{u"p%1"_s.arg(i), QString::number(i), {}, {}, {}, false, {}, {}, {}});
        h.connectors.push_back(c);
        doc.model()->reset(h);
        ConnectorPanel panel(&doc);
        panel.setConnector(u"c1"_s);
        auto *table = panel.findChild<QTableView *>();
        TableColumns *columns = TableColumns::find(table);
        QVERIFY(columns);
        QAbstractItemModel *model = table->model();
        auto pins = [&] { return doc.model()->find<Connector>(u"c1"_s)->pins; };
        QVERIFY(model->setData(model->index(0, PinTableModel::Terminal), u"T-1"_s, Qt::EditRole));
        QVERIFY(model->setData(model->index(0, PinTableModel::Notes), u"note 1"_s, Qt::EditRole));

        // Notes moved next to Terminal, Seal hidden: shown as ... Terminal, Notes, Plug ...
        QHeaderView *header = table->horizontalHeader();
        header->moveSection(header->visualIndex(PinTableModel::Notes), header->visualIndex(PinTableModel::Terminal) + 1);
        columns->setColumnShown(PinTableModel::Seal, false);
        auto selectShown = [&](int row, int firstColumn, int lastColumn) {
            table->setCurrentIndex(model->index(row, firstColumn));
            QItemSelection selection;
            for (int visual = header->visualIndex(firstColumn); visual <= header->visualIndex(lastColumn); ++visual)
                selection.select(model->index(row, header->logicalIndex(visual)),
                                 model->index(row, header->logicalIndex(visual)));
            table->selectionModel()->select(selection, QItemSelectionModel::ClearAndSelect);
        };
        selectShown(0, PinTableModel::Terminal, PinTableModel::Notes);
        QTest::keyClick(table, Qt::Key_C, Qt::ControlModifier);
        QCOMPARE(QGuiApplication::clipboard()->text(), u"T-1\tnote 1"_s);

        // Pasted into row 2 from Terminal: across Terminal, Notes, then Plug P/N (Seal hidden is
        // skipped; Plug is next as shown).
        QGuiApplication::clipboard()->setText(u"T-2\tnote 2"_s);
        table->setCurrentIndex(model->index(1, PinTableModel::Terminal));
        table->selectionModel()->select(model->index(1, PinTableModel::Terminal), QItemSelectionModel::ClearAndSelect);
        QTest::keyClick(table, Qt::Key_V, Qt::ControlModifier);
        QCOMPARE(pins()[1].terminalPartNumber, u"T-2"_s);
        QCOMPARE(pins()[1].notes, u"note 2"_s);
        QVERIFY(pins()[1].sealPartNumber.isEmpty());
    }

    void screenshots()
    {
        const QString out = qEnvironmentVariable("TBH_SCREENSHOT_DIR");
        if (out.isEmpty())
            QSKIP("TBH_SCREENSHOT_DIR not set");
        Document document;
        document.model()->setUserLibrary(bomLibrary());
        document.model()->reset(bomSample());
        BomView view(&document);
        view.setTextPointSize(16);
        view.resize(1400, 600);
        view.show();
        auto *tabs = view.findChild<QTabWidget *>();
        tabs->setCurrentIndex(1);
        auto *cutList = view.findChild<QTableWidget *>(u"cutListTable"_s);
        TableColumns *columns = TableColumns::find(cutList);
        const QStringList keys = cutListColumnKeys();
        QHeaderView *header = cutList->horizontalHeader();
        // Cut, Wire, Color, Cut length, then the rest; Circuit ID and Cable hidden.
        for (const QString &key : {u"length"_s, u"color"_s, u"wire"_s, u"cut"_s})
            header->moveSection(header->visualIndex(int(keys.indexOf(key))), 0);
        columns->setColumnShown(int(keys.indexOf(u"circuit"_s)), false);
        columns->setColumnShown(int(keys.indexOf(u"cable"_s)), false);
        QTest::qWait(50);
        view.grab().save(out + u"/columns-cutlist.png"_s);
        std::unique_ptr<QMenu> menu(columns->createMenu(int(keys.indexOf(u"color"_s)), nullptr));
        menu->adjustSize();
        menu->grab().save(out + u"/columns-menu.png"_s);
        preferences::setBomTextSize(0);
    }

    void libraryTablesCanBeArranged()
    {
        LibraryPanel dialog(bomLibrary());
        int arranged = 0;
        for (QTableView *table : dialog.findChildren<QTableView *>())
            arranged += TableColumns::find(table) != nullptr;
        // Wire ODs, sleeving, terminals/seals/plugs, ident markers, coax, splices, prices (the boot openings table is left alone).
        QCOMPARE(arranged, 7);
    }

    // #42: every column of the library's tables can be dragged wider, descriptions too.
    void libraryColumnsCanBeDragged()
    {
        LibraryPanel dialog(bomLibrary());
        for (QTableView *table : dialog.findChildren<QTableView *>()) {
            if (!TableColumns::find(table))
                continue;
            for (int c = 0; c < table->model()->columnCount(); ++c)
                QVERIFY2(table->horizontalHeader()->sectionResizeMode(c) == QHeaderView::Interactive,
                         qPrintable(u"%1 column %2"_s.arg(table->objectName()).arg(c)));
        }
    }
};

QTEST_MAIN(TestTableColumns)
#include "tst_tablecolumns.moc"
