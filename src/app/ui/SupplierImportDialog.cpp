// SPDX-License-Identifier: GPL-3.0-or-later
#include "ui/SupplierImportDialog.h"

#include "bom/Cost.h"
#include "model/Queries.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDate>
#include <QDialogButtonBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLocale>
#include <QPushButton>
#include <QSettings>
#include <QSplitter>
#include <QTableWidget>
#include <QVBoxLayout>

#include <algorithm>

using namespace Qt::StringLiterals;

namespace tbh::app {

using io::SupplierField;
using io::SupplierPartType;
using io::SupplierResult;

namespace {

constexpr QLatin1StringView kColumnsKey("supplierImport/columns");

// The fields as saved in the settings, in SupplierField order.
const char *const kFieldKeys[] = {"ignore",   "partNumber", "manufacturer", "description", "addToDescription",
                                  "family",   "category",   "positions",    "contacts",    "wireMin",
                                  "wireMax",  "wireRange",  "contactSize",  "price",       "minQuantity"};
static_assert(std::size(kFieldKeys) == io::kSupplierFieldCount);

QString fieldName(SupplierField field)
{
    switch (field) {
    case SupplierField::Ignore: return SupplierImportDialog::tr("Not used");
    case SupplierField::PartNumber: return SupplierImportDialog::tr("Part number (the maker's)");
    case SupplierField::Manufacturer: return SupplierImportDialog::tr("Manufacturer");
    case SupplierField::Description: return SupplierImportDialog::tr("Description");
    case SupplierField::AddToDescription: return SupplierImportDialog::tr("Add to description");
    case SupplierField::Family: return SupplierImportDialog::tr("Family (series)");
    case SupplierField::Category: return SupplierImportDialog::tr("Kind of product");
    case SupplierField::Positions: return SupplierImportDialog::tr("Number of positions");
    case SupplierField::Contacts: return SupplierImportDialog::tr("Pins or sockets");
    case SupplierField::WireMin: return SupplierImportDialog::tr("Wire size, smallest");
    case SupplierField::WireMax: return SupplierImportDialog::tr("Wire size, largest");
    case SupplierField::WireRange: return SupplierImportDialog::tr("Wire size range");
    case SupplierField::ContactSize: return SupplierImportDialog::tr("Contact size");
    case SupplierField::Price: return SupplierImportDialog::tr("Price for one");
    case SupplierField::MinQuantity: return SupplierImportDialog::tr("Smallest quantity at that price");
    }
    return {};
}

QString typeName(SupplierPartType type)
{
    switch (type) {
    case SupplierPartType::Skip: return SupplierImportDialog::tr("Skip");
    case SupplierPartType::Housing: return SupplierImportDialog::tr("Housing");
    case SupplierPartType::Terminal: return SupplierImportDialog::tr("Terminal");
    case SupplierPartType::Seal: return SupplierImportDialog::tr("Seal");
    case SupplierPartType::Plug: return SupplierImportDialog::tr("Cavity plug");
    case SupplierPartType::Boot: return SupplierImportDialog::tr("Boot");
    case SupplierPartType::Splice: return SupplierImportDialog::tr("Splice");
    }
    return {};
}

} // namespace

SupplierImportDialog::SupplierImportDialog(const io::SupplierTable &table, const Library &library, QWidget *parent)
    : QDialog(parent)
    , m_table(table)
    , m_library(library)
    , m_result(library)
    , m_columns(io::guessColumns(table.headers))
    , m_columnTable(new QTableWidget(int(table.headers.size()), 3, this))
    , m_preview(new QTableWidget(int(table.rows.size()), ColumnCount, this))
    , m_type(new QComboBox(this))
    , m_updatePrices(new QCheckBox(tr("&Replace prices already in the library"), this))
    , m_status(new QLabel(this))
    , m_import(nullptr)
{
    setWindowTitle(tr("Import Parts From a Supplier's File"));
    resize(1080, 680);

    // The user's choices for these headers, from an earlier file.
    const QVariantMap saved = QSettings().value(kColumnsKey).toMap();
    for (qsizetype c = 0; c < m_table.headers.size(); ++c) {
        const QString key = saved.value(io::supplierHeaderKey(m_table.headers[c])).toString();
        for (int f = 0; f < io::kSupplierFieldCount; ++f)
            if (key == QLatin1StringView(kFieldKeys[f]))
                m_columns[size_t(c)] = SupplierField(f);
    }
    // Two choices from different files can claim one field: the first column keeps it.
    for (size_t c = 0; c < m_columns.size(); ++c)
        if (!io::takesSeveralColumns(m_columns[c])
            && std::find(m_columns.begin(), m_columns.begin() + qsizetype(c), m_columns[c]) != m_columns.begin() + qsizetype(c))
            m_columns[c] = SupplierField::Ignore;

    auto *intro = new QLabel(tr("Check what each column of the file is used as, then the parts below. Parts already in "
                                "the library only get their blank fields filled in. New parts are marked approximate: "
                                "suppliers' tables have mistakes, so check them against the datasheet."),
                             this);
    intro->setWordWrap(true);

    m_columnTable->setObjectName(u"supplierColumns"_s);
    m_columnTable->setAccessibleName(tr("Columns in the file"));
    m_columnTable->setHorizontalHeaderLabels({tr("Column in the file"), tr("First value"), tr("Use as")});
    m_columnTable->verticalHeader()->hide();
    m_columnTable->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_columnTable->setSelectionMode(QAbstractItemView::NoSelection);
    for (int c = 0; c < m_columnTable->rowCount(); ++c) {
        m_columnTable->setItem(c, 0, new QTableWidgetItem(m_table.headers[c]));
        QString sample;
        for (const io::SupplierTable::Row &row : m_table.rows)
            if (sample.isEmpty())
                sample = row.cells[c];
        m_columnTable->setItem(c, 1, new QTableWidgetItem(sample));
        auto *combo = new QComboBox(m_columnTable);
        combo->setAccessibleName(tr("Use %1 as").arg(m_table.headers[c]));
        for (int f = 0; f < io::kSupplierFieldCount; ++f)
            combo->addItem(fieldName(SupplierField(f)));
        combo->setCurrentIndex(int(m_columns[size_t(c)]));
        combo->setFocusPolicy(Qt::StrongFocus); // the wheel scrolls the table, not the choice
        connect(combo, &QComboBox::activated, this, [this, c](int f) { setColumn(c, SupplierField(f)); });
        m_columnTable->setCellWidget(c, 2, combo);
    }
    m_columnTable->resizeColumnsToContents();
    m_columnTable->horizontalHeader()->setSectionResizeMode(1, QHeaderView::Stretch);

    m_preview->setObjectName(u"supplierParts"_s);
    m_preview->setAccessibleName(tr("Parts in the file"));
    m_preview->setHorizontalHeaderLabels({tr("Import"), tr("What happens"), tr("Type"), tr("Part number"), tr("Manufacturer"),
                                          tr("Description"), tr("Family"), tr("Contacts"), tr("Cavities"), tr("Wire sizes"), tr("Price")});
    m_preview->verticalHeader()->hide();
    m_preview->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_preview->horizontalHeaderItem(Cavities)->setToolTip(tr("Housings: the cavity labels, e.g. 1-12 or A1-A8, B1-B8. "
                                                             "Double-click to change them."));

    auto *typeLabel = new QLabel(tr("&Type of the selected rows:"), this);
    typeLabel->setBuddy(m_type);
    m_type->setObjectName(u"supplierType"_s);
    for (int t = 0; t <= int(SupplierPartType::Splice); ++t)
        m_type->addItem(typeName(SupplierPartType(t)));
    m_type->setCurrentIndex(-1);
    m_type->setPlaceholderText(tr("Choose..."));
    connect(m_type, &QComboBox::activated, this, [this](int t) {
        QList<int> rows;
        for (const QModelIndex &index : m_preview->selectionModel()->selectedRows())
            rows << index.row();
        setType(rows, SupplierPartType(t));
    });
    // The drop-down shows the selected rows' type.
    connect(m_preview, &QTableWidget::itemSelectionChanged, this, [this] {
        int type = -2;
        for (const QModelIndex &index : m_preview->selectionModel()->selectedRows()) {
            const int t = int(m_parts[size_t(index.row())].type);
            type = type == -2 || type == t ? t : -1;
        }
        m_type->setCurrentIndex(std::max(type, -1));
        m_type->setEnabled(type != -2);
    });
    m_type->setEnabled(false);
    connect(m_preview, &QTableWidget::itemChanged, this, [this](QTableWidgetItem *item) {
        if (m_filling)
            return;
        if (item->column() == Cavities) {
            m_cavities[item->row()] = item->text().trimmed();
            m_parts[size_t(item->row())].cavities = item->text().trimmed();
        }
        if (item->column() == Cavities || item->column() == Import)
            refreshPreview();
    });

    auto *typeRow = new QHBoxLayout;
    typeRow->addWidget(typeLabel);
    typeRow->addWidget(m_type);
    typeRow->addStretch();
    typeRow->addWidget(m_updatePrices);
    m_updatePrices->setObjectName(u"updatePrices"_s);
    m_updatePrices->setToolTip(tr("For a new download of parts you have: takes this file's prices over the older ones."));
    connect(m_updatePrices, &QCheckBox::toggled, this, &SupplierImportDialog::refreshPreview);
    auto *lower = new QWidget(this);
    auto *lowerLayout = new QVBoxLayout(lower);
    lowerLayout->setContentsMargins(0, 0, 0, 0);
    lowerLayout->addLayout(typeRow);
    lowerLayout->addWidget(m_preview, 1);
    auto *splitter = new QSplitter(Qt::Vertical, this);
    splitter->addWidget(m_columnTable);
    splitter->addWidget(lower);
    splitter->setSizes({220, 380});
    splitter->setChildrenCollapsible(false);

    m_status->setObjectName(u"supplierStatus"_s);
    m_status->setWordWrap(true);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Cancel, this);
    m_import = buttons->addButton(tr("Import"), QDialogButtonBox::AcceptRole);
    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);

    auto *layout = new QVBoxLayout(this);
    layout->addWidget(intro);
    layout->addWidget(splitter, 1);
    layout->addWidget(m_status);
    layout->addWidget(buttons);

    rebuildParts();
    m_preview->resizeColumnsToContents();
    m_preview->setColumnWidth(Result, std::max(m_preview->columnWidth(Result), fontMetrics().averageCharWidth() * 26));
    m_preview->setColumnWidth(Description, std::min(m_preview->columnWidth(Description), fontMetrics().averageCharWidth() * 45));
}

void SupplierImportDialog::setColumn(int column, SupplierField field)
{
    // The choice is remembered for this header; a column that had the field gives it up.
    QVariantMap saved = QSettings().value(kColumnsKey).toMap();
    auto remember = [&](int c) {
        saved[io::supplierHeaderKey(m_table.headers[c])] = QString::fromLatin1(kFieldKeys[int(m_columns[size_t(c)])]);
    };
    if (!io::takesSeveralColumns(field)) {
        for (int c = 0; c < int(m_columns.size()); ++c) {
            if (c == column || m_columns[size_t(c)] != field)
                continue;
            m_columns[size_t(c)] = SupplierField::Ignore;
            qobject_cast<QComboBox *>(m_columnTable->cellWidget(c, 2))->setCurrentIndex(0);
            remember(c);
        }
    }
    m_columns[size_t(column)] = field;
    qobject_cast<QComboBox *>(m_columnTable->cellWidget(column, 2))->setCurrentIndex(int(field));
    remember(column);
    QSettings().setValue(kColumnsKey, saved);
    rebuildParts();
}

void SupplierImportDialog::setType(const QList<int> &rows, SupplierPartType type)
{
    for (int row : rows) {
        m_types[row] = type;
        m_parts[size_t(row)].type = type;
    }
    refreshPreview();
}

void SupplierImportDialog::rebuildParts()
{
    m_parts = io::supplierParts(m_table, m_columns, m_library);
    for (const auto &[row, type] : m_types)
        m_parts[size_t(row)].type = type;
    for (const auto &[row, cavities] : m_cavities)
        m_parts[size_t(row)].cavities = cavities;
    refreshPreview();
}

void SupplierImportDialog::refreshPreview()
{
    m_filling = true;
    m_result = m_library;
    m_outcomes.clear();
    m_imported.clear();
    const QString today = QDate::currentDate().toString(Qt::ISODate);
    int added = 0, filled = 0, problems = 0;
    for (int row = 0; row < int(m_parts.size()); ++row) {
        const io::SupplierPart &part = m_parts[size_t(row)];
        auto *box = m_preview->item(row, Import);
        if (!box) {
            box = new QTableWidgetItem;
            box->setFlags(Qt::ItemIsUserCheckable | Qt::ItemIsEnabled | Qt::ItemIsSelectable);
            box->setCheckState(Qt::Checked);
            m_preview->setItem(row, Import, box);
        }
        const bool ticked = box->checkState() == Qt::Checked;
        const io::SupplierOutcome outcome = ticked ? io::addSupplierPart(m_result, part, today, m_updatePrices->isChecked())
                                                  : io::SupplierOutcome{};
        m_outcomes.push_back(outcome);
        QString result;
        switch (outcome.result) {
        case SupplierResult::Skipped:
            result = !ticked ? tr("Not imported")
                     : part.partNumber.isEmpty() ? tr("Skipped: no part number") : tr("Skipped: choose a type");
            break;
        case SupplierResult::Added: result = tr("New"); ++added; break;
        case SupplierResult::Filled: result = tr("Fills in %1").arg(outcome.message); ++filled; break;
        case SupplierResult::Unchanged: result = tr("In the library already"); break;
        case SupplierResult::Problem: result = outcome.message; ++problems; break;
        }
        if (outcome.result == SupplierResult::Added || outcome.result == SupplierResult::Filled)
            m_imported.push_back(part);

        QStringList wires;
        for (const std::optional<Gauge> &g : {part.wireMin, part.wireMax})
            if (g && !wires.contains(wireRatingText(g, {})))
                wires << wireRatingText(g, {});
        const bool housing = part.type == SupplierPartType::Housing;
        const QString contacts = part.gender == Gender::Male ? tr("pins") : part.gender == Gender::Female ? tr("sockets") : QString();
        QString price = part.price ? bom::unitPriceText(*part.price, QLocale()) : QString();
        if (part.price && part.minQuantity > 1)
            price = tr("%1 for %2 or more").arg(price, QLocale().toString(part.minQuantity));
        const QStringList texts{QString(), result, typeName(part.type), part.partNumber, part.manufacturer, part.description,
                                part.family, housing ? contacts : QString(), housing ? part.cavities : QString(),
                                part.type == SupplierPartType::Terminal || part.type == SupplierPartType::Splice ? wires.join(tr(" to ")) : QString(), price};
        for (int column = Result; column < ColumnCount; ++column) {
            QTableWidgetItem *item = m_preview->item(row, column);
            if (!item) {
                item = new QTableWidgetItem;
                m_preview->setItem(row, column, item);
            }
            item->setText(texts[column]);
            item->setToolTip(texts[column]);
            const bool editable = column == Cavities && housing && !m_library.connectorPart(part.partNumber);
            item->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable | (editable ? Qt::ItemIsEditable : Qt::NoItemFlags));
        }
        m_preview->item(row, Result)->setData(Qt::ForegroundRole, outcome.result == SupplierResult::Problem
                                                                      ? QVariant(QBrush(QColor(0xc0, 0x20, 0x20)))
                                                                      : QVariant());
    }
    m_filling = false;

    const bool numbered = std::find(m_columns.begin(), m_columns.end(), SupplierField::PartNumber) != m_columns.end();
    if (!numbered)
        m_status->setText(tr("No column is used as the part number. If this is a parts list, choose the column that holds "
                             "the maker's part number above; if not, this file cannot be imported."));
    else
        m_status->setText(tr("%1 new, %2 filled in, %3 to fix, of %4 in the file.")
                              .arg(added).arg(filled).arg(problems).arg(m_parts.size()));
    m_import->setEnabled(added + filled > 0);
}

QString SupplierImportDialog::summary() const
{
    int added = 0, filled = 0;
    for (const io::SupplierOutcome &o : m_outcomes) {
        added += o.result == SupplierResult::Added;
        filled += o.result == SupplierResult::Filled;
    }
    return tr("Added %1 new parts and filled in %2 that were in the library.").arg(added).arg(filled) + u'\n'
           + tr("Click OK to keep the imported parts.");
}

} // namespace tbh::app
