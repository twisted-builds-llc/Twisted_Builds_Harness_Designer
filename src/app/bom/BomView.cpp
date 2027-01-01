// SPDX-License-Identifier: GPL-3.0-or-later
#include "bom/BomView.h"

#include "Document.h"
#include "bom/BomCsv.h"
#include "bom/BuildSheets.h"
#include "bom/CheckBoxDelegate.h"
#include "bom/WireColorDelegate.h"
#include "calc/Idents.h"
#include "calc/WireLength.h"
#include "print/PdfExport.h"
#include "ui/TableColumns.h"
#include "commands/EntityCommands.h"
#include "ui/FileFolders.h"
#include "ui/Format.h"
#include "ui/IdentStrip.h"
#include "ui/PricesPage.h"
#include "ui/TextSizeCombo.h"
#include "ui/UnitsCombo.h"
#include "ui/WireColors.h"
#include "ui/properties/PanelWidgets.h"

#include <QApplication>
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QRadioButton>
#include <QSettings>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QMessageBox>
#include <QPushButton>
#include <QRegularExpression>
#include <QSaveFile>
#include <QSignalBlocker>
#include <QStyle>
#include <QTabWidget>
#include <QTableWidget>
#include <QTimer>
#include <QToolTip>
#include <QVBoxLayout>
#include <QWheelEvent>

#include <algorithm>
#include <cmath>

using namespace Qt::StringLiterals;

namespace tbh::app {

namespace {

enum ExtraColumn { ExPart, ExDescription, ExQuantity, ExUnit, ExNotes };
enum CutColumn {
    CutDone, CutNumber, CutCircuit, CutWire, CutEndA, CutEndB, CutColor, CutGauge, CutType, CutCable, CutIdents,
    CutLength, CutNote
};

// Sort value for columns whose text does not sort right (numbers, check boxes).
constexpr auto kCutListUnitsKey = "bom/cutListUnits";
constexpr int kSortRole = Qt::UserRole + 1;
// Cut length in mm on the length cell (unset: not routed).
constexpr int kCutMmRole = Qt::UserRole;

class SortItem : public QTableWidgetItem
{
public:
    using QTableWidgetItem::QTableWidgetItem;
    bool operator<(const QTableWidgetItem &other) const override
    {
        const QVariant a = data(kSortRole);
        const QVariant b = other.data(kSortRole);
        if (a.isValid() && b.isValid())
            return a.toDouble() < b.toDouble();
        if (a.isValid() != b.isValid())
            return b.isValid(); // no value (not routed) sorts first
        return QTableWidgetItem::operator<(other);
    }
};

QTableWidget *makeTable(const QStringList &headers, QWidget *parent)
{
    auto *table = new QTableWidget(0, int(headers.size()), parent);
    table->setHorizontalHeaderLabels(headers);
    table->horizontalHeader()->setStretchLastSection(true);
    table->verticalHeader()->hide();
    table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    table->setSelectionBehavior(QAbstractItemView::SelectRows);
    table->setAlternatingRowColors(true);
    return table;
}

QTableWidgetItem *cell(const QString &text, bool number = false)
{
    auto *item = new SortItem(text);
    if (number)
        item->setTextAlignment(Qt::AlignRight | Qt::AlignVCenter);
    return item;
}

// Columns sized to their contents plus a third of a line of padding: the style's own fit can
// be a pixel or two short at large sizes, clipping the last character.
// Widths the user dragged win where remembered (TableColumns, a preference). Hidden columns are
// left alone: they are fitted when shown again.
void fitColumns(QTableWidget *table)
{
    table->resizeColumnsToContents();
    const int padding = QFontMetrics(table->font()).height() / 3;
    for (int column = 0; column < table->columnCount(); ++column) {
        if (!table->isColumnHidden(column))
            table->setColumnWidth(column, table->columnWidth(column) + padding);
    }
    if (TableColumns *columns = TableColumns::find(table))
        columns->applyWidths();
}

QString colorText(const QString &base, const QString &stripe)
{
    return stripe.isEmpty() ? base : QStringLiteral("%1/%2").arg(base, stripe);
}

QString categoryName(bom::PartCategory c)
{
    switch (c) {
    case bom::PartCategory::Premade:
        return QCoreApplication::translate("tbh::app::BomView", "Pre-made");
    case bom::PartCategory::Connector:
        return QCoreApplication::translate("tbh::app::BomView", "Connector");
    case bom::PartCategory::Backshell:
        return QCoreApplication::translate("tbh::app::BomView", "Backshell");
    case bom::PartCategory::Boot:
        return QCoreApplication::translate("tbh::app::BomView", "Boot");
    case bom::PartCategory::Accessory:
        return QCoreApplication::translate("tbh::app::BomView", "Accessory");
    case bom::PartCategory::Terminal:
        return QCoreApplication::translate("tbh::app::BomView", "Terminal");
    case bom::PartCategory::Seal:
        return QCoreApplication::translate("tbh::app::BomView", "Seal");
    case bom::PartCategory::CavityPlug:
        return QCoreApplication::translate("tbh::app::BomView", "Cavity plug");
    case bom::PartCategory::Splice:
        return QCoreApplication::translate("tbh::app::BomView", "Splice");
    case bom::PartCategory::IdentMarker:
        return QCoreApplication::translate("tbh::app::BomView", "Ident marker");
    case bom::PartCategory::Label:
        return QCoreApplication::translate("tbh::app::BomView", "Label");
    case bom::PartCategory::Tie:
        return QCoreApplication::translate("tbh::app::BomView", "Tie / strain relief");
    }
    return {};
}

} // namespace

BomView::BomView(Document *document, QWidget *parent)
    : QWidget(parent)
    , m_document(document)
    , m_summary(new QLabel(this))
    , m_cutSummary(new QLabel(this))
    , m_textSize(new QComboBox(this))
    , m_wires(makeTable({tr("Color"), tr("Gauge"), tr("Wire type"), tr("Pieces"), tr("Length"),
                         tr("With waste"), tr("Note")},
                        this))
    , m_cutList(makeTable({tr("Cut"), tr("#"), tr("Circuit ID"), tr("Wire"), tr("End A"), tr("End B"), tr("Color"),
                           tr("Gauge"), tr("Wire type"), tr("Cable"), tr("Idents"), tr("Cut length"), tr("Note")},
                          this))
    , m_cables(makeTable({tr("Kind"), tr("Part number"), tr("Pieces"), tr("Length"), tr("With waste"), tr("Used at"),
                          tr("Note")},
                         this))
    , m_sleeving(makeTable({tr("Type"), tr("Size"), tr("Pieces"), tr("Length"), tr("With waste")}, this))
    , m_parts(makeTable({tr("Category"), tr("Part number"), tr("Description"), tr("Qty"), tr("Used at")}, this))
    , m_extras(makeTable({tr("Part number"), tr("Description"), tr("Qty"), tr("Unit"), tr("Notes")}, this))
    , m_tools(makeTable({tr("Part number"), tr("Description"), tr("Crimper"), tr("Locator"), tr("Extraction"),
                         tr("Insertion")},
                        this))
    , m_cost(makeTable({tr("Item"), tr("Category"), tr("Part"), tr("Description"), tr("Quantity"), tr("Unit"),
                        tr("Unit price"), tr("Cost"), tr("Price from"), tr("Note")},
                       this))
    , m_costSummary(new QLabel(this))
    , m_tabs(new QTabWidget(this))
    , m_colorDelegate(new WireColorDelegate(this))
    , m_identDelegate(new IdentDelegate(this))
    , m_checkDelegate(new CheckBoxDelegate(this))
    , m_colorDisplay(preferences::wireColorDisplay())
{
    m_cutList->setItemDelegateForColumn(CutDone, m_checkDelegate);
    m_colorDelegate->setSwatchesShown(m_colorDisplay != preferences::WireColorDisplay::Off);
    m_wires->setItemDelegateForColumn(0, m_colorDelegate);
    m_cutList->setItemDelegateForColumn(CutColor, m_colorDelegate);
    m_identDelegate->setBoxesShown(m_colorDisplay != preferences::WireColorDisplay::Off);
    m_cutList->setItemDelegateForColumn(CutIdents, m_identDelegate);
    m_cutList->horizontalHeaderItem(CutIdents)->setToolTip(
        tr("Ident markers on each end, the one nearest the connector first"));
    m_wires->setAccessibleName(tr("Wire totals"));
    m_cutList->setAccessibleName(tr("Cut list"));
    m_cables->setAccessibleName(tr("Cable totals"));
    m_sleeving->setAccessibleName(tr("Sleeving totals"));
    m_parts->setAccessibleName(tr("Parts"));
    m_extras->setAccessibleName(tr("Other items"));
    m_wires->setObjectName(QStringLiteral("wireTable"));
    m_cutList->setObjectName(QStringLiteral("cutListTable"));
    m_cables->setObjectName(QStringLiteral("cableTable"));
    m_sleeving->setObjectName(QStringLiteral("sleevingTable"));
    m_parts->setObjectName(QStringLiteral("partsTable"));
    m_extras->setObjectName(QStringLiteral("extrasTable"));
    m_tools->setAccessibleName(tr("Tools"));
    m_tools->setObjectName(QStringLiteral("toolsTable"));
    // Columns the user can reorder, hide and show; saved by these keys (never translated).
    const std::pair<QTableWidget *, std::pair<QString, QStringList>> arrangeable[] = {
        {m_wires,
         {u"bom/wires"_s, {u"color"_s, u"gauge"_s, u"type"_s, u"pieces"_s, u"length"_s, u"withWaste"_s, u"note"_s}}},
        {m_cutList, {u"bom/cutList"_s, cutListColumnKeys()}},
        {m_cables,
         {u"bom/cables"_s,
          {u"kind"_s, u"partNumber"_s, u"pieces"_s, u"length"_s, u"withWaste"_s, u"usedAt"_s, u"note"_s}}},
        {m_sleeving, {u"bom/sleeving"_s, {u"type"_s, u"size"_s, u"pieces"_s, u"length"_s, u"withWaste"_s}}},
        {m_parts, {u"bom/parts"_s, {u"category"_s, u"partNumber"_s, u"description"_s, u"qty"_s, u"usedAt"_s}}},
        {m_extras, {u"bom/extras"_s, {u"partNumber"_s, u"description"_s, u"qty"_s, u"unit"_s, u"notes"_s}}},
        {m_tools,
         {u"bom/tools"_s,
          {u"partNumber"_s, u"description"_s, u"crimper"_s, u"locator"_s, u"extraction"_s, u"insertion"_s}}},
        {m_cost,
         {u"bom/cost"_s,
          {u"item"_s, u"category"_s, u"part"_s, u"description"_s, u"quantity"_s, u"unit"_s, u"unitPrice"_s, u"cost"_s,
           u"priceDate"_s, u"note"_s}}},
    };
    for (const auto &[table, setting] : arrangeable) {
        TableColumns *columns = TableColumns::install(table, setting.first, setting.second);
        // A column shown again, or a reset, is fitted to its text like the rest.
        connect(columns, &TableColumns::columnsChanged, this, [table] { fitColumns(table); });
    }
    m_extras->setEditTriggers(QAbstractItemView::DoubleClicked | QAbstractItemView::EditKeyPressed
                              | QAbstractItemView::AnyKeyPressed);
    m_extras->setSelectionBehavior(QAbstractItemView::SelectItems);
    // Opens in cutting order (the # column), like the printed cut list.
    m_cutList->horizontalHeader()->setSortIndicator(CutNumber, Qt::AscendingOrder);
    m_cutList->setSortingEnabled(true);
    m_cutList->setToolTip(tr("Tick wires as you cut them. Double-click a wire to select it in the schematic."));

    auto *exportButton = new QPushButton(tr("Export CSV..."), this);
    fillTextSizeCombo(m_textSize);
    m_textSize->setObjectName(QStringLiteral("bomTextSize"));
    m_textSize->setToolTip(tr("Text size of the BOM tables. Ctrl+wheel over a table, or Ctrl+= and Ctrl+-, "
                              "steps through the sizes; Ctrl+0 goes back to the default."));
    auto *textSizeLabel = new QLabel(tr("&Text size:"), this);
    textSizeLabel->setBuddy(m_textSize);
    auto *top = new QHBoxLayout;
    top->addWidget(m_summary, 1);
    top->addWidget(textSizeLabel);
    top->addWidget(m_textSize);
    top->addSpacing(12);
    top->addWidget(exportButton);

    auto *extrasPage = new QWidget(this);
    auto *addButton = new QPushButton(tr("Add Item"), extrasPage);
    auto *removeButton = new QPushButton(tr("Remove Item"), extrasPage);
    auto *extrasButtons = new QHBoxLayout;
    extrasButtons->addWidget(addButton);
    extrasButtons->addWidget(removeButton);
    extrasButtons->addStretch();
    auto *extrasLayout = new QVBoxLayout(extrasPage);
    extrasLayout->setContentsMargins(0, 0, 0, 0);
    auto *extrasHint = new QLabel(tr("Items the model cannot count, such as tape, zip ties or labels. "
                                     "Double-click a cell to edit."),
                                  extrasPage);
    extrasHint->setEnabled(false);
    extrasLayout->addWidget(extrasHint);
    extrasLayout->addWidget(m_extras, 1);
    extrasLayout->addLayout(extrasButtons);

    auto *toolsPage = new QWidget(this);
    auto *toolsHint = new QLabel(tr("The tools for the terminals, seals and plugs in this harness. Enter a part's tools in the "
                                    "Parts Library; parts without any are not listed here."),
                                 toolsPage);
    toolsHint->setWordWrap(true);
    auto *toolsLayout = new QVBoxLayout(toolsPage);
    toolsLayout->setContentsMargins(0, 0, 0, 0);
    toolsLayout->addWidget(toolsHint);
    toolsLayout->addWidget(m_tools, 1);

    // #7: what it costs to build, with a blank to type each price.
    m_cost->setObjectName(QStringLiteral("costTable"));
    m_cost->setAccessibleName(tr("Cost"));
    m_cost->setEditTriggers(QAbstractItemView::DoubleClicked | QAbstractItemView::EditKeyPressed
                            | QAbstractItemView::AnyKeyPressed);
    m_cost->setSelectionBehavior(QAbstractItemView::SelectItems);
    m_costSummary->setObjectName(QStringLiteral("costSummary"));
    m_costSummary->setWordWrap(true);
    auto *costPage = new QWidget(this);
    auto *costHint = new QLabel(tr("Double-click a unit price to type it. Prices are kept in your parts library, for every "
                                   "harness, and never in the harness file. For labor, add an item such as \"Assembly\" on "
                                   "the Other Items tab, in hours, and give it your hourly rate here."),
                                costPage);
    costHint->setWordWrap(true);
    auto *exportCostButton = new QPushButton(tr("Export Cost CSV..."), costPage);
    auto *costBar = new QHBoxLayout;
    costBar->addWidget(m_costSummary, 1);
    costBar->addWidget(exportCostButton);
    auto *costLayout = new QVBoxLayout(costPage);
    costLayout->setContentsMargins(0, 0, 0, 0);
    costLayout->addWidget(costHint);
    costLayout->addLayout(costBar);
    costLayout->addWidget(m_cost, 1);
    connect(exportCostButton, &QPushButton::clicked, this, &BomView::exportCostCsv);
    connect(m_cost, &QTableWidget::itemChanged, this, [this](QTableWidgetItem *item) {
        if (m_filling || item->column() != CostPrice || size_t(item->row()) >= m_costSheet.lines.size())
            return;
        const bom::CostLine line = m_costSheet.lines[size_t(item->row())];
        const Units units = m_document->model()->harness().info.units;
        std::optional<double> price;
        if (readPrice(item->text(), &price)) {
            if (price && line.perLength)
                price = bom::pricePerMeter(*price, units);
            emit priceEdited(line.kind, line.key, price);
        }
        scheduleRefresh(); // as understood, or as it was
    });

    QTabWidget *tabs = m_tabs;
    tabs->addTab(m_wires, tr("Wire"));
    auto *cutPage = new QWidget(this);
    auto *clearCutButton = new QPushButton(tr("Clear Cut Marks"), cutPage);
    clearCutButton->setToolTip(tr("Untick every wire, for example to build the harness again."));
    auto *printCutButton = new QPushButton(tr("Print..."), cutPage);
    printCutButton->setToolTip(tr("Print the cut list in cutting order, with a box to tick for each wire."));
    auto *exportCutButton = new QPushButton(tr("Export PDF..."), cutPage);
    exportCutButton->setToolTip(tr("Save the cut list as a PDF."));
    auto *csvCutButton = new QPushButton(tr("Export CSV..."), cutPage);
    csvCutButton->setAccessibleName(tr("Export the cut list as CSV"));
    csvCutButton->setToolTip(tr("Save the cut list as a CSV file in cutting order, e.g. for a wire cutting machine."));
    m_cutUnits = new QComboBox(cutPage);
    m_cutUnits->setObjectName(QStringLiteral("cutListUnits"));
    m_cutUnits->setAccessibleName(tr("Cut list lengths in"));
    m_cutUnits->setToolTip(tr("The units of the lengths here, on the printed cut list and in its PDF and CSV, e.g. millimeters "
                              "for a cutting machine. The harness does not change. Cut lengths are rounded up to whole "
                              "millimeters, or to 1/16 inch."));
    m_cutUnits->addItem(tr("As the harness"), -1);
    fillUnitsCombo(m_cutUnits);
    m_cutUnits->setCurrentIndex(std::max(0, m_cutUnits->findData(QSettings().value(kCutListUnitsKey, -1).toInt())));
    auto *cutUnitsLabel = new QLabel(tr("Lengths in:"), cutPage);
    cutUnitsLabel->setBuddy(m_cutUnits);
    connect(m_cutUnits, &QComboBox::activated, this, [this] {
        const int units = m_cutUnits->currentData().toInt();
        setCutListUnits(units < 0 ? std::nullopt : std::optional(Units(units)));
    });
    connect(csvCutButton, &QPushButton::clicked, this, &BomView::exportCutListCsv);
    auto *cutBar = new QHBoxLayout;
    cutBar->addWidget(m_cutSummary, 1);
    cutBar->addWidget(cutUnitsLabel);
    cutBar->addWidget(m_cutUnits);
    cutBar->addWidget(printCutButton);
    cutBar->addWidget(exportCutButton);
    cutBar->addWidget(csvCutButton);
    cutBar->addSpacing(12);
    cutBar->addWidget(clearCutButton);
    connect(printCutButton, &QPushButton::clicked, this, &BomView::printCutListRequested);
    connect(exportCutButton, &QPushButton::clicked, this, &BomView::exportCutListRequested);
    auto *cutLayout = new QVBoxLayout(cutPage);
    cutLayout->setContentsMargins(0, 0, 0, 0);
    cutLayout->addLayout(cutBar);
    cutLayout->addWidget(m_cutList, 1);
    // #16 (D12-5 a): wires that come with a pre-made part: check, and trim bare-ended leads.
    m_supplied = makeTable({tr("Circuit ID"), tr("Wire"), tr("End A"), tr("End B"), tr("Color"), tr("Gauge"),
                            tr("Pre-made part"), tr("Supplied length"), tr("Trim to")},
                           cutPage);
    m_supplied->setObjectName(QStringLiteral("suppliedTable"));
    m_supplied->setAccessibleName(tr("Supplied (pre-made) wires"));
    m_supplied->setToolTip(tr("Wires that come with a pre-made part (pigtail, patch cord): not cut. Check the length, "
                              "and trim a lead with a bare end to the Trim to length."));
    m_supplied->setMaximumHeight(160);
    m_supplied->hide();
    cutLayout->addWidget(m_supplied);
    // Splice covering (Phase 12): heat shrink / tape pieces to cut, one per splice.
    m_spliceCoverings = makeTable({tr("Splice"), tr("Covering"), tr("Part"), tr("Cut length")}, cutPage);
    m_spliceCoverings->setObjectName(QStringLiteral("spliceCoveringsTable"));
    m_spliceCoverings->setAccessibleName(tr("Splice coverings"));
    m_spliceCoverings->setToolTip(tr("The heat shrink, tape or other covering to cut for each splice."));
    m_spliceCoverings->setMaximumHeight(160);
    m_spliceCoverings->hide();
    cutLayout->addWidget(m_spliceCoverings);
    m_cutSummary->setObjectName(QStringLiteral("cutSummary"));

    tabs->addTab(cutPage, tr("Cut List"));
    tabs->addTab(m_cables, tr("Cables"));
    tabs->addTab(m_sleeving, tr("Sleeving"));
    tabs->addTab(m_parts, tr("Parts"));
    tabs->addTab(extrasPage, tr("Other Items"));
    tabs->addTab(toolsPage, tr("Tools"));
    tabs->addTab(costPage, tr("Cost"));

    auto *layout = new QVBoxLayout(this);
    layout->addLayout(top);
    layout->addWidget(tabs, 1);

    connect(exportButton, &QPushButton::clicked, this, &BomView::exportCsv);
    m_summary->setObjectName(QStringLiteral("bomSummary"));
    m_summary->setTextInteractionFlags(Qt::LinksAccessibleByMouse | Qt::LinksAccessibleByKeyboard);
    connect(m_summary, &QLabel::linkActivated, this, &BomView::showNextFlagged);
    connect(m_textSize, &QComboBox::activated, this, [this] { setTextPointSize(comboTextSize(m_textSize)); });
    connect(addButton, &QPushButton::clicked, this, &BomView::addExtra);
    connect(removeButton, &QPushButton::clicked, this, &BomView::removeExtra);
    connect(m_extras, &QTableWidget::itemChanged, this, [this](QTableWidgetItem *item) {
        if (!m_filling)
            commitExtra(item->row());
    });
    connect(clearCutButton, &QPushButton::clicked, this, [this] { clearCutMarks(true); });
    connect(m_cutList, &QTableWidget::itemChanged, this, [this](QTableWidgetItem *item) {
        if (!m_filling && item->column() == CutDone)
            setWireCut(item->row(), item->checkState() == Qt::Checked);
    });
    connect(m_cutList, &QTableWidget::itemDoubleClicked, this, [this](QTableWidgetItem *item) {
        if (item->column() == CutDone)
            return; // the check box
        const QString wireId = m_cutList->item(item->row(), CutDone)->data(Qt::UserRole).toString();
        if (!wireId.isEmpty())
            emit wireActivated(wireId);
    });

    HarnessModel *model = document->model();
    for (auto signal : {&HarnessModel::entityAdded, &HarnessModel::entityChanged, &HarnessModel::entityRemoved})
        connect(model, signal, this, &BomView::scheduleRefresh);
    connect(model, &HarnessModel::harnessReset, this, &BomView::scheduleRefresh);
    connect(model, &HarnessModel::infoChanged, this, &BomView::scheduleRefresh);
    connect(model, &HarnessModel::settingsChanged, this, &BomView::scheduleRefresh);
    connect(model, &HarnessModel::libraryChanged, this, &BomView::scheduleRefresh);
    connect(model, &HarnessModel::cutMarksChanged, this, &BomView::applyCutMarks);
    for (QTableWidget *table : tables())
        table->viewport()->installEventFilter(this);
    applyTextSize();
    refresh();
}

QStringList BomView::cutListPrintColumns() const
{
    const TableColumns *columns = TableColumns::find(m_cutList);
    // Moved columns: print them as shown. Only hidden ones: the printed order without them.
    if (columns->isOrderCustomized())
        return columns->visibleKeys();
    const QStringList hidden = columns->hiddenKeys();
    if (hidden.isEmpty())
        return {};
    QStringList keys = cutListPrintColumnKeys();
    for (const QString &key : hidden)
        keys.removeAll(key);
    return keys;
}

Units BomView::cutListUnits() const
{
    const int units = m_cutUnits->currentData().toInt();
    return units < 0 ? m_document->model()->harness().info.units : Units(units);
}

void BomView::setCutListUnits(std::optional<Units> units)
{
    m_cutUnits->setCurrentIndex(m_cutUnits->findData(units ? int(*units) : -1));
    if (units)
        QSettings().setValue(kCutListUnitsKey, int(*units));
    else
        QSettings().remove(kCutListUnitsKey);
    refresh();
}

bom::Bom BomView::bomIn(Units units) const
{
    Harness harness = m_document->model()->harness();
    if (harness.info.units == units)
        return m_bom;
    calc::convertUnits(harness, units);
    return bom::buildBom(harness, m_document->model()->library());
}

void BomView::scheduleRefresh()
{
    if (m_pending)
        return;
    m_pending = true;
    QTimer::singleShot(0, this, [this] {
        m_pending = false;
        refresh();
    });
}

void BomView::refresh()
{
    const Harness &h = m_document->model()->harness();
    const Units units = h.info.units;
    m_bom = bom::buildBom(h, m_document->model()->library());
    const QIcon warning = style()->standardIcon(QStyle::SP_MessageBoxWarning);
    auto flag = [&](QTableWidgetItem *item, const QString &why) {
        item->setIcon(warning);
        item->setToolTip(why);
    };
    m_filling = true;

    // Without waste, "With waste" only repeats Length.
    const bool wireWaste = h.settings.wasteFactorWirePercent > 0;
    TableColumns::find(m_wires)->setColumnUnused(5, !wireWaste);
    TableColumns::find(m_cables)->setColumnUnused(4, !wireWaste);
    TableColumns::find(m_sleeving)->setColumnUnused(4, h.settings.wasteFactorSleevingPercent <= 0);

    m_wires->setRowCount(int(m_bom.wires.size()));
    for (int r = 0; r < int(m_bom.wires.size()); ++r) {
        const bom::WireLine &w = m_bom.wires[size_t(r)];
        auto *color = cell(colorText(w.baseColor, w.stripeColor));
        color->setData(kWireBaseColorRole, w.baseColor);
        color->setData(kWireStripeColorRole, w.stripeColor);
        m_wires->setItem(r, 0, color);
        m_wires->setItem(r, 1, cell(gaugeText(w.gauge)));
        m_wires->setItem(r, 2, cell(w.wireTypeName.isEmpty() ? w.wireTypeId : w.wireTypeName));
        m_wires->setItem(r, 3, cell(QString::number(w.pieces), true));
        m_wires->setItem(r, 4, cell(formatLength(w.lengthMm, units), true));
        m_wires->setItem(r, 5, cell(formatLength(w.lengthWithWasteMm, units), true));
        auto *note = cell(w.piecesWithoutLength ? tr("%n piece(s) without a length: not included", nullptr,
                                                     w.piecesWithoutLength)
                                                : QString());
        if (w.piecesWithoutLength)
            flag(color, note->text());
        m_wires->setItem(r, 6, note);
        colorRow(m_wires, r, 0, false);
    }

    // #16: supplied (pre-made) wires.
    // #32: the Cut List tab may be in units of its own.
    const Units cutUnits = cutListUnits();
    const bom::Bom cutBom = bomIn(cutUnits);
    m_supplied->setRowCount(int(cutBom.supplied.size()));
    for (int r = 0; r < int(cutBom.supplied.size()); ++r) {
        const bom::SuppliedLine &s = cutBom.supplied[size_t(r)];
        const QStringList texts{s.circuitId, s.name, s.endA, s.endB,
                                s.stripeColor.isEmpty() ? s.baseColor : s.baseColor + u'/' + s.stripeColor,
                                gaugeText(s.gauge), s.partNumber,
                                s.suppliedMm ? formatLength(*s.suppliedMm, cutUnits) : QString(),
                                s.trimToMm ? formatLength(*s.trimToMm, cutUnits) : QString()};
        for (int c = 0; c < int(texts.size()); ++c)
            m_supplied->setItem(r, c, cell(texts[c], c >= 7));
        if (s.trimSet)
            m_supplied->item(r, 8)->setToolTip(
                s.trimNeededMm ? tr("Typed on the wire (its route needs %1)").arg(formatLength(*s.trimNeededMm, cutUnits))
                               : tr("Typed on the wire"));
        else if (s.trimToMm)
            m_supplied->item(r, 8)->setToolTip(tr("What its route needs (type another in the wire's Properties)"));
    }
    m_supplied->setVisible(!cutBom.supplied.empty());

    // Splice coverings.
    m_spliceCoverings->setRowCount(int(cutBom.spliceCoverings.size()));
    for (int r = 0; r < int(cutBom.spliceCoverings.size()); ++r) {
        const bom::SpliceCoveringLine &c = cutBom.spliceCoverings[size_t(r)];
        m_spliceCoverings->setItem(r, 0, cell(c.spliceLabel));
        m_spliceCoverings->setItem(r, 1, cell(bom::coveringKindName(c.kind)));
        auto *part = cell(c.part);
        if (!c.resolved)
            flag(part, c.sleevingId.isEmpty() ? tr("Auto found no heat shrink in the parts library that fits the wires here.")
                                              : tr("This part is not in the parts library."));
        else if (c.automatic)
            part->setToolTip(tr("Picked by Auto"));
        m_spliceCoverings->setItem(r, 2, part);
        m_spliceCoverings->setItem(r, 3, cell(formatLength(c.lengthMm, cutUnits), true));
    }
    m_spliceCoverings->setVisible(!cutBom.spliceCoverings.empty());

    // In cutting order, so # is the order the printed cut list uses.
    const std::vector<bom::CutLine> cutLines = bom::cutListInCuttingOrder(cutBom.cutList);
    // What a tick is compared with: the harness's own cut length, whatever units it is shown in.
    QHash<QString, std::optional<double>> harnessCut;
    for (const bom::CutLine &c : m_bom.cutList)
        harnessCut.insert(c.wireId, c.cutMm);
    m_cutList->setSortingEnabled(false);
    m_cutList->setRowCount(int(cutLines.size()));
    for (int r = 0; r < int(cutLines.size()); ++r) {
        const bom::CutLine &c = cutLines[size_t(r)];
        auto *done = cell(QString());
        done->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable | Qt::ItemIsUserCheckable);
        done->setData(Qt::UserRole, c.wireId);
        m_cutList->setItem(r, CutDone, done);
        auto *number = cell(QString::number(r + 1), true);
        number->setData(kSortRole, r + 1);
        m_cutList->setItem(r, CutNumber, number);
        auto *circuit = cell(c.circuitId);
        m_cutList->setItem(r, CutCircuit, circuit);
        m_cutList->setItem(r, CutWire, cell(c.name));
        m_cutList->setItem(r, CutEndA, cell(c.endA));
        m_cutList->setItem(r, CutEndB, cell(c.endB));
        auto *color = cell(colorText(c.baseColor, c.stripeColor));
        color->setData(kWireBaseColorRole, c.baseColor);
        color->setData(kWireStripeColorRole, c.stripeColor);
        m_cutList->setItem(r, CutColor, color);
        m_cutList->setItem(r, CutGauge, cell(gaugeText(c.gauge)));
        m_cutList->setItem(r, CutType, cell(c.wireTypeName));
        m_cutList->setItem(r, CutCable, cell(bom::cutLineCableText(c)));
        auto *idents = cell(calc::identText(c.identsA, c.identsB));
        idents->setData(kIdentDigitsARole, c.identsA);
        idents->setData(kIdentColorsARole, c.identColorsA);
        idents->setData(kIdentDigitsBRole, c.identsB);
        idents->setData(kIdentColorsBRole, c.identColorsB);
        idents->setToolTip(idents->text());
        m_cutList->setItem(r, CutIdents, idents);
        auto *length = cell(c.cutMm ? formatLength(*c.cutMm, cutUnits) : QString(), true);
        if (c.cutMm) {
            length->setData(kCutMmRole, harnessCut.value(c.wireId).value_or(*c.cutMm));
            length->setData(kSortRole, *c.cutMm);
        }
        m_cutList->setItem(r, CutLength, length);
        // A cable's wires, what each needs; the pins' notes are on the print.
        bom::CutLine status = c;
        status.pinNotes.clear();
        auto *note = cell(bom::cutLineNote(status, tr("Not routed"), tr("A branch has no length"), tr("Manual length"),
                                           bom::cableCutNotes(c, cutUnits)));
        note->setToolTip(note->text());
        m_cutList->setItem(r, CutNote, note);
        if (!c.cutMm)
            flag(circuit, c.segmentWithoutLength
                              ? tr("No cut length: a branch on its route has no length in the layout. The Problems "
                                   "panel lists it.")
                              : tr("Not routed: place both ends in the layout and connect them."));
    }
    m_cutList->setSortingEnabled(true);

    m_cables->setRowCount(int(m_bom.cables.size()));
    for (int r = 0; r < int(m_bom.cables.size()); ++r) {
        const bom::CableLine &c = m_bom.cables[size_t(r)];
        auto *pn = cell(c.partNumber.isEmpty() ? tr("(no part number)") : c.partNumber);
        if (c.partNumber.isEmpty())
            flag(pn, tr("Enter the part number in the cable's properties."));
        m_cables->setItem(r, 0, cell(bom::cableKindName(c.kind)));
        m_cables->setItem(r, 1, pn);
        m_cables->setItem(r, 2, cell(QString::number(c.pieces), true));
        m_cables->setItem(r, 3, cell(formatLength(c.lengthMm, units), true));
        m_cables->setItem(r, 4, cell(formatLength(c.lengthWithWasteMm, units), true));
        m_cables->setItem(r, 5, cell(c.references.join(QStringLiteral(", "))));
        auto *note = cell(c.piecesWithoutLength ? tr("%n piece(s) without a length: not included", nullptr,
                                                     c.piecesWithoutLength)
                                                : QString());
        if (c.piecesWithoutLength)
            flag(pn, note->text());
        m_cables->setItem(r, 6, note);
    }

    m_sleeving->setRowCount(int(m_bom.sleeving.size()));
    for (int r = 0; r < int(m_bom.sleeving.size()); ++r) {
        const bom::SleevingLine &s = m_bom.sleeving[size_t(r)];
        auto *family = cell(s.family);
        if (!s.known)
            flag(family, s.sleevingId.isEmpty() ? tr("Auto found no heat shrink in the parts library that fits these "
                                                     "splices: %1.").arg(s.splices.join(QStringLiteral(", ")))
                                                : tr("This sleeving is not in the parts library."));
        else if (!s.splices.isEmpty())
            family->setToolTip(tr("Includes the covering over splices %1.").arg(s.splices.join(QStringLiteral(", "))));
        m_sleeving->setItem(r, 0, family);
        m_sleeving->setItem(r, 1, cell(s.known ? s.sizeLabel : tr("(not in library)")));
        m_sleeving->setItem(r, 2, cell(QString::number(s.pieces), true));
        auto *length = cell(formatLength(s.lengthMm, units), true);
        if (!s.manualCuts.empty()) {
            QStringList lines{tr("Includes lengths typed in by hand:")};
            for (const bom::SleevingLine::ManualCut &cut : s.manualCuts) {
                QString line = tr("%1: %2").arg(cut.segmentLabel.isEmpty() ? tr("(unlabeled)") : cut.segmentLabel,
                                                formatLength(cut.lengthMm, units));
                if (!cut.reason.isEmpty())
                    line += tr(" (%1)").arg(cut.reason);
                lines << line;
            }
            length->setToolTip(lines.join(u'\n'));
        }
        m_sleeving->setItem(r, 3, length);
        m_sleeving->setItem(r, 4, cell(formatLength(s.lengthWithWasteMm, units), true));
    }

    m_parts->setRowCount(int(m_bom.parts.size()));
    for (int r = 0; r < int(m_bom.parts.size()); ++r) {
        const bom::PartLine &p = m_bom.parts[size_t(r)];
        auto *pn = cell(p.partNumber.isEmpty() ? tr("(no part number)") : p.partNumber);
        if (p.partNumber.isEmpty())
            flag(pn, tr("Enter part numbers for these items."));
        m_parts->setItem(r, 0, cell(categoryName(p.category)));
        m_parts->setItem(r, 1, pn);
        m_parts->setItem(r, 2, cell(p.description));
        m_parts->setItem(r, 3, cell(QString::number(p.quantity), true));
        m_parts->setItem(r, 4, cell(p.references.join(QStringLiteral("; "))));
    }

    m_extras->setRowCount(int(m_bom.extras.size()));
    for (int r = 0; r < int(m_bom.extras.size()); ++r) {
        const BomExtra &e = m_bom.extras[size_t(r)];
        auto *pn = cell(e.partNumber);
        pn->setData(Qt::UserRole, e.id);
        m_extras->setItem(r, ExPart, pn);
        m_extras->setItem(r, ExDescription, cell(e.description));
        m_extras->setItem(r, ExQuantity, cell(QLocale().toString(e.quantity), true));
        m_extras->setItem(r, ExUnit, cell(e.unit));
        m_extras->setItem(r, ExNotes, cell(e.notes));
    }
    const std::vector<bom::ToolingLine> tooling = bom::toolingLines(m_bom, m_document->model()->library());
    m_tools->setRowCount(int(tooling.size()));
    for (int r = 0; r < int(tooling.size()); ++r) {
        const bom::ToolingLine &t = tooling[size_t(r)];
        const QStringList texts{t.partNumber, t.description, t.tools.crimper, t.tools.locator, t.tools.extraction,
                                t.tools.insertion};
        for (int c = 0; c < int(texts.size()); ++c)
            m_tools->setItem(r, c, cell(texts[c]));
    }
    refreshCost();
    m_filling = false;
    m_flagged.clear();
    m_shownFlagged = -1;
    for (QTableWidget *table : {m_parts, m_wires, m_cables, m_sleeving, m_spliceCoverings, m_cutList})
        for (int row = 0; row < table->rowCount(); ++row)
            for (int column = 0; column < table->columnCount(); ++column)
                if (table->item(row, column) && !table->item(row, column)->icon().isNull())
                    m_flagged.push_back({table, row, column});
    applyCutMarks();

    for (QTableWidget *table : {m_wires, m_supplied, m_spliceCoverings, m_cutList, m_cables, m_sleeving, m_parts, m_tools, m_cost})
        fitColumns(table);

    // #33: which tabs have the lines marked with a warning, and a link that goes to them.
    int flagged = 0;
    for (int tab = 0; tab < m_tabs->count(); ++tab) {
        const int here = int(std::count_if(m_flagged.begin(), m_flagged.end(), [&](const FlaggedRow &f) { return tabOf(f.table) == tab; }));
        m_tabs->setTabIcon(tab, here ? warning : QIcon());
        m_tabs->setTabToolTip(tab, here ? tr("%n line(s) need attention", nullptr, here) : QString());
        if (tab != tabOf(m_cutList)) // its wires are counted on the Wire tab
            flagged += here;
    }
    m_summary->setText(flagged ? tr("%n line(s) need attention (marked with a warning).", nullptr, flagged)
                                     + QStringLiteral(" <a href=\"next\">%1</a>").arg(tr("Show"))
                               : tr("All lines complete."));
}

int BomView::tabOf(const QTableWidget *table) const
{
    for (int tab = 0; tab < m_tabs->count(); ++tab)
        if (m_tabs->widget(tab) == table || m_tabs->widget(tab)->isAncestorOf(table))
            return tab;
    return -1;
}

void BomView::showNextFlagged()
{
    if (m_flagged.empty())
        return;
    m_shownFlagged = (m_shownFlagged + 1) % int(m_flagged.size());
    const FlaggedRow &next = m_flagged[size_t(m_shownFlagged)];
    m_tabs->setCurrentIndex(tabOf(next.table));
    // By item: the cut list may be sorted another way.
    if (QTableWidgetItem *item = next.table->item(next.row, next.column)) {
        next.table->setCurrentItem(item);
        next.table->scrollToItem(item);
        next.table->setFocus();
        // The reason, where the eye is; it is the row's tool tip too.
        const QRect at = next.table->visualItemRect(item);
        QToolTip::showText(next.table->viewport()->mapToGlobal(at.bottomLeft()), item->toolTip(), next.table->viewport());
    }
}

void BomView::refreshCost()
{
    const Units units = m_document->model()->harness().info.units;
    const QString currency = preferences::currency();
    m_costSheet = bom::costSheet(m_bom, m_document->model()->library());
    const std::vector<QStringList> rows = bom::costRows(m_costSheet, units, QLocale());
    for (int column : {CostPrice, CostCost})
        m_cost->horizontalHeaderItem(column)->setText(currency.isEmpty() ? rows.front()[column]
                                                                         : tr("%1 (%2)").arg(rows.front()[column], currency));
    m_cost->setRowCount(int(m_costSheet.lines.size()));
    for (int r = 0; r < int(m_costSheet.lines.size()); ++r) {
        const bom::CostLine &line = m_costSheet.lines[size_t(r)];
        for (int c = 0; c < CostColumnCount; ++c) {
            auto *item = cell(rows[size_t(r) + 1][c], c == CostItem || c == CostQuantity || c == CostPrice || c == CostCost);
            const bool editable = c == CostPrice && !line.key.isEmpty();
            item->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable | (editable ? Qt::ItemIsEditable : Qt::NoItemFlags));
            if (editable)
                item->setToolTip(line.perLength ? tr("Price per %1").arg(bom::priceLengthUnit(units)) : tr("Price for one"));
            else if (c == CostPrice)
                item->setToolTip(tr("Prices are kept by part number: give it one first."));
            m_cost->setItem(r, c, item);
        }
    }
    QString text = tr("<b>Total: %1%2</b>").arg(currency.toHtmlEscaped(), bom::moneyText(m_costSheet.total, QLocale()));
    if (const QString missing = bom::costMissingText(m_costSheet); !missing.isEmpty())
        text += QStringLiteral(" &nbsp; ") + missing.toHtmlEscaped();
    m_costSummary->setText(text);
}

void BomView::applyCutMarks()
{
    const HarnessModel *model = m_document->model();
    const Units units = model->harness().info.units;
    const QIcon warning = style()->standardIcon(QStyle::SP_MessageBoxWarning);
    int cut = 0;
    int changed = 0;
    m_filling = true;
    // Changing check states would re-sort the rows under the loop.
    m_cutList->setSortingEnabled(false);
    for (int r = 0; r < m_cutList->rowCount(); ++r) {
        QTableWidgetItem *done = m_cutList->item(r, CutDone);
        const CutMark *mark = model->cutMark(done->data(Qt::UserRole).toString());
        done->setCheckState(mark ? Qt::Checked : Qt::Unchecked);
        // Cut wires sort after the rest, each group in cutting order.
        done->setData(kSortRole, (mark ? 1e6 : 0.0) + m_cutList->item(r, CutNumber)->data(kSortRole).toDouble());
        const QVariant lengthData = m_cutList->item(r, CutLength)->data(kCutMmRole);
        const std::optional<double> now = lengthData.isValid() ? std::optional(lengthData.toDouble()) : std::nullopt;
        // Lengths are compared to a hundredth of a millimetre: they are stored as typed.
        const bool lengthChanged = mark && (mark->cutMm.has_value() != now.has_value()
                                            || (now && std::abs(*now - *mark->cutMm) > 0.01));
        if (lengthChanged) {
            done->setIcon(warning);
            done->setToolTip(mark->cutMm ? tr("Length changed since it was cut: was %1.").arg(formatLength(*mark->cutMm, units))
                                         : tr("Length changed since it was cut: it had no length then."));
            ++changed;
        } else {
            done->setIcon(QIcon());
            done->setToolTip(mark ? tr("Cut") : tr("Not cut yet"));
        }
        if (mark)
            ++cut;
        // Wires done fade out, so what is left to cut stands out.
        colorRow(m_cutList, r, CutColor, mark && !lengthChanged);
    }
    m_cutList->setSortingEnabled(true);
    m_filling = false;

    const int total = m_cutList->rowCount();
    QString text = tr("%1 of %n wire(s) cut.", nullptr, total).arg(cut);
    if (changed)
        text += u' ' + tr("%n cut wire(s) changed length since they were cut (marked with a warning).", nullptr, changed);
    m_cutSummary->setText(text);
}

void BomView::colorRow(QTableWidget *table, int row, int colorColumn, bool faded)
{
    const QColor wire = wireColor(table->item(row, colorColumn)->data(kWireBaseColorRole).toString());
    const bool tint = !faded && wire.isValid() && m_colorDisplay == preferences::WireColorDisplay::TintedRows;
    const QColor background = tint ? wireRowTint(wire, palette().color(QPalette::Base)) : QColor();
    for (int column = 0; column < table->columnCount(); ++column) {
        QTableWidgetItem *item = table->item(row, column);
        if (!item)
            continue;
        if (tint) {
            item->setBackground(background);
            item->setForeground(readableTextOn(background));
        } else {
            item->setData(Qt::BackgroundRole, QVariant());
            if (faded)
                item->setForeground(palette().color(QPalette::Disabled, QPalette::Text));
            else
                item->setData(Qt::ForegroundRole, QVariant());
        }
    }
}

void BomView::applyPreferences()
{
    m_colorDisplay = preferences::wireColorDisplay();
    m_colorDelegate->setSwatchesShown(m_colorDisplay != preferences::WireColorDisplay::Off);
    m_identDelegate->setBoxesShown(m_colorDisplay != preferences::WireColorDisplay::Off);
    applyTextSize();
    refresh();
}

std::vector<QTableWidget *> BomView::tables() const
{
    return {m_wires, m_cutList, m_supplied, m_spliceCoverings, m_cables, m_sleeving, m_parts, m_extras, m_tools, m_cost};
}

void BomView::setTextSizeSetting(TextSizeSetting setting)
{
    if (m_textSizeSetting == setting)
        return;
    m_textSizeSetting = setting;
    applyTextSize();
}

int BomView::savedTextSize() const
{
    return m_textSizeSetting == TextSizeSetting::OwnWindow ? preferences::bomWindowTextSize()
                                                           : preferences::bomTextSize();
}

int BomView::textPointSize() const
{
    const int saved = savedTextSize();
    return saved > 0 ? saved : defaultTextPointSize();
}

void BomView::setTextPointSize(int points)
{
    if (m_textSizeSetting == TextSizeSetting::OwnWindow)
        preferences::setBomWindowTextSize(points);
    else
        preferences::setBomTextSize(points);
    applyTextSize();
}

void BomView::zoomText(int steps)
{
    setTextPointSize(steppedTextSize(textPointSize(), steps));
}

void BomView::resetTextSize()
{
    setTextPointSize(0);
}

void BomView::applyTextSize()
{
    QFont font = QApplication::font();
    font.setPointSize(textPointSize());
    const int rowHeight = QFontMetrics(font).height() + 8;
    for (QTableWidget *table : tables()) {
        table->setFont(font);
        // Headers keep a font of their own (styles set one), so set theirs too.
        table->horizontalHeader()->setFont(font);
        table->verticalHeader()->setFont(font);
        table->verticalHeader()->setMinimumSectionSize(rowHeight);
        table->verticalHeader()->setDefaultSectionSize(rowHeight);
        fitColumns(table);
    }
    // The summaries, readable from as far away as the tables.
    for (QLabel *label : {m_summary, m_cutSummary, m_costSummary})
        label->setFont(font);
    const QSignalBlocker blocker(m_textSize);
    setComboTextSize(m_textSize, savedTextSize());
}

bool BomView::eventFilter(QObject *watched, QEvent *event)
{
    if (event->type() == QEvent::Wheel) {
        auto *wheel = static_cast<QWheelEvent *>(event);
        if (wheel->modifiers() & Qt::ControlModifier) {
            // One point per wheel notch (120); touchpads send smaller deltas that add up.
            m_wheelRemainder += wheel->angleDelta().y();
            const int steps = m_wheelRemainder / 120;
            m_wheelRemainder -= steps * 120;
            if (steps)
                zoomText(steps);
            return true;
        }
    }
    return QWidget::eventFilter(watched, event);
}

void BomView::setWireCut(int row, bool cut)
{
    const QString wireId = m_cutList->item(row, CutDone)->data(Qt::UserRole).toString();
    if (!cut) {
        m_document->model()->setCutMark(wireId, std::nullopt);
        return;
    }
    const QVariant length = m_cutList->item(row, CutLength)->data(kCutMmRole);
    m_document->model()->setCutMark(
        wireId, CutMark{wireId, length.isValid() ? std::optional(length.toDouble()) : std::nullopt});
}

void BomView::clearCutMarks(bool confirm)
{
    if (m_document->model()->harness().cutMarks.empty())
        return;
    if (confirm
        && QMessageBox::question(this, tr("Clear Cut Marks"), tr("Untick every wire on the cut list?"),
                                 QMessageBox::Yes | QMessageBox::Cancel, QMessageBox::Cancel)
               != QMessageBox::Yes)
        return;
    m_document->model()->clearCutMarks();
}

void BomView::commitExtra(int row)
{
    const QString id = m_extras->item(row, ExPart)->data(Qt::UserRole).toString();
    HarnessModel *model = m_document->model();
    const BomExtra *current = model->find<BomExtra>(id);
    if (!current)
        return;
    auto text = [&](int column) { return m_extras->item(row, column) ? m_extras->item(row, column)->text().trimmed() : QString(); };
    BomExtra updated = *current;
    updated.partNumber = text(ExPart);
    updated.description = text(ExDescription);
    updated.unit = text(ExUnit);
    updated.notes = text(ExNotes);
    bool ok = false;
    double quantity = QLocale().toDouble(text(ExQuantity), &ok);
    if (!ok)
        quantity = QLocale::c().toDouble(text(ExQuantity), &ok);
    if (!ok || quantity < 0) {
        scheduleRefresh(); // restore the stored value
        return;
    }
    updated.quantity = quantity;
    if (updated != *current)
        m_document->undoStack()->push(new UpdateEntityCommand<BomExtra>(model, updated, tr("Edit BOM item")));
}

void BomView::addExtra()
{
    BomExtra extra{newId(), {}, tr("New item"), 1.0, tr("ea"), {}, {}};
    m_document->undoStack()->push(
        new AddEntityCommand<BomExtra>(m_document->model(), std::move(extra), {}, tr("Add BOM item")));
}

void BomView::removeExtra()
{
    const int row = m_extras->currentRow();
    if (row < 0 || !m_extras->item(row, ExPart))
        return;
    const QString id = m_extras->item(row, ExPart)->data(Qt::UserRole).toString();
    m_document->undoStack()->push(
        new RemoveEntityCommand<BomExtra>(m_document->model(), id, tr("Remove BOM item")));
}

bool BomView::writeCsv(const QString &path, bool perSection, const QString &baseName, QString *error,
                       std::optional<Units> chosen) const
{
    const Units units = chosen.value_or(m_document->model()->harness().info.units);
    const bom::Bom bom = bomIn(units);
    // UTF-8 with a byte-order mark so spreadsheet apps read symbols correctly.
    auto write = [&](const QString &file, const QString &csv) {
        QSaveFile out(file);
        const QByteArray data = QByteArrayLiteral("\xEF\xBB\xBF") + csv.toUtf8();
        if (!out.open(QIODevice::WriteOnly) || out.write(data) != data.size() || !out.commit()) {
            if (error)
                *error = tr("Could not write %1: %2").arg(QDir::toNativeSeparators(file), out.errorString());
            return false;
        }
        return true;
    };
    if (!perSection)
        return write(path, bom::bomToCsv(bom, units));
    for (bom::CsvSection section : bom::kCsvSections) {
        if (!bom::sectionExported(bom, section))
            continue;
        const QString file = QDir(path).filePath(
            QStringLiteral("%1-%2.csv").arg(baseName, bom::sectionFileName(section)));
        if (!write(file, bom::sectionToCsv(bom, section, units)))
            return false;
    }
    return true;
}

bool BomView::writeCutListCsv(const QString &path, QString *error) const
{
    const Units units = cutListUnits();
    bom::Bom list = bomIn(units);
    list.cutList = bom::cutListInCuttingOrder(list.cutList);
    QSaveFile out(path);
    const QByteArray data = QByteArrayLiteral("\xEF\xBB\xBF")
                            + bom::sectionToCsv(list, bom::CsvSection::CutList, units).toUtf8();
    if (out.open(QIODevice::WriteOnly) && out.write(data) == data.size() && out.commit())
        return true;
    if (error)
        *error = tr("Could not write %1: %2").arg(QDir::toNativeSeparators(path), out.errorString());
    return false;
}

void BomView::exportCutListCsv()
{
    QString path = QFileDialog::getSaveFileName(
        this, tr("Export Cut List"),
        QDir(fileFolders::exportFolder(m_document->filePath())).filePath(exportBaseName() + QStringLiteral("-cut-list.csv")),
        tr("CSV files (*.csv)"));
    if (path.isEmpty())
        return;
    if (!path.endsWith(QStringLiteral(".csv"), Qt::CaseInsensitive))
        path += QStringLiteral(".csv");
    QString error;
    if (writeCutListCsv(path, &error))
        fileFolders::rememberExport(m_document->filePath(), QFileInfo(path).absolutePath());
    else
        QMessageBox::warning(this, tr("Export Cut List"), error);
}

bool BomView::writeCostCsv(const QString &path, QString *error) const
{
    QSaveFile out(path);
    const QByteArray data = QByteArrayLiteral("\xEF\xBB\xBF")
                            + bom::costToCsv(m_costSheet, m_document->model()->harness().info.units, preferences::currency()).toUtf8();
    if (out.open(QIODevice::WriteOnly) && out.write(data) == data.size() && out.commit())
        return true;
    if (error)
        *error = tr("Could not write %1: %2").arg(QDir::toNativeSeparators(path), out.errorString());
    return false;
}

QString BomView::exportBaseName() const
{
    QString base = m_document->filePath().isEmpty() ? m_document->model()->harness().info.name
                                                    : QFileInfo(m_document->filePath()).completeBaseName();
    base.replace(QRegularExpression(QStringLiteral("[\\\\/:*?\"<>|]")), QStringLiteral("_"));
    return base.trimmed().isEmpty() ? QStringLiteral("harness") : base;
}

void BomView::exportCostCsv()
{
    QString path = QFileDialog::getSaveFileName(
        this, tr("Export Cost Sheet"),
        QDir(fileFolders::exportFolder(m_document->filePath())).filePath(exportBaseName() + QStringLiteral("-cost.csv")),
        tr("CSV files (*.csv)"));
    if (path.isEmpty())
        return;
    if (!path.endsWith(QStringLiteral(".csv"), Qt::CaseInsensitive))
        path += QStringLiteral(".csv");
    QString error;
    if (writeCostCsv(path, &error))
        fileFolders::rememberExport(m_document->filePath(), QFileInfo(path).absolutePath());
    else
        QMessageBox::warning(this, tr("Export Cost Sheet"), error);
}

void BomView::exportCsv()
{
    QDialog choice(this);
    choice.setWindowTitle(tr("Export BOM"));
    auto *one = new QRadioButton(tr("&One file with every section"), &choice);
    auto *separate = new QRadioButton(tr("One file per &section, in a folder"), &choice);
    one->setChecked(true);
    auto *lengths = new QComboBox(&choice);
    fillUnitsCombo(lengths);
    setComboUnits(lengths, m_document->model()->harness().info.units);
    auto *form = new QFormLayout;
    form->addRow(tr("&Lengths in:"), lengths);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &choice);
    connect(buttons, &QDialogButtonBox::accepted, &choice, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, &choice, &QDialog::reject);
    auto *choices = new QVBoxLayout(&choice);
    choices->addWidget(one);
    choices->addWidget(separate);
    choices->addLayout(form);
    choices->addWidget(buttons);
    if (choice.exec() != QDialog::Accepted)
        return;
    const Units units = comboUnits(lengths);

    const QString base = exportBaseName();
    const QString startDir = fileFolders::exportFolder(m_document->filePath());
    QString error;
    bool ok = false;
    QString target;
    if (one->isChecked()) {
        target = QFileDialog::getSaveFileName(this, tr("Export BOM"), QDir(startDir).filePath(base + QStringLiteral("-bom.csv")),
                                              tr("CSV files (*.csv)"));
        if (target.isEmpty())
            return;
        if (!target.endsWith(QStringLiteral(".csv"), Qt::CaseInsensitive))
            target += QStringLiteral(".csv");
        ok = writeCsv(target, false, base, &error, units);
        if (ok)
            fileFolders::rememberExport(m_document->filePath(), QFileInfo(target).absolutePath());
    } else {
        target = QFileDialog::getExistingDirectory(this, tr("Export BOM to Folder"), startDir);
        if (target.isEmpty())
            return;
        ok = writeCsv(target, true, base, &error, units);
        if (ok)
            fileFolders::rememberExport(m_document->filePath(), target);
    }
    if (!ok)
        QMessageBox::warning(this, tr("Export BOM"), error);
}

} // namespace tbh::app
