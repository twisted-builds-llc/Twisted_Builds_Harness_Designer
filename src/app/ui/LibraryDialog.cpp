// SPDX-License-Identifier: GPL-3.0-or-later
#include "ui/LibraryDialog.h"

#include "LibraryStore.h"
#include "io/PartsCsv.h"
#include "ui/LibraryPartsPages.h"
#include "ui/SupplierImportDialog.h"
#include "ui/TableColumns.h"

#include <QComboBox>
#include <QCoreApplication>
#include <QDialogButtonBox>
#include <QDir>
#include <QFile>
#include <QFileDialog>
#include <QSaveFile>
#include <QStandardPaths>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QLocale>
#include <QMessageBox>
#include <QPushButton>
#include <QSplitter>
#include <QTabWidget>
#include <QTableWidget>
#include <QVBoxLayout>

#include <algorithm>
#include <memory>

namespace tbh::app {

namespace {

enum OdColumn { OdGauge, OdSystem, OdValue };
enum SleevingColumn { SlFamily, SlKind, SlSize, SlInside, SlRecovered, SlAdhesive, SlApprox };

QString number(double value)
{
    return QLocale().toString(value, 'g', 6);
}

std::optional<double> parseNumber(const QString &text)
{
    bool ok = false;
    double value = QLocale().toDouble(text.trimmed(), &ok);
    if (!ok)
        value = QLocale::c().toDouble(text.trimmed(), &ok);
    return ok ? std::optional(value) : std::nullopt;
}

QComboBox *systemCombo(GaugeSystem system)
{
    auto *combo = new QComboBox;
    combo->addItem(QStringLiteral("AWG"), int(GaugeSystem::Awg));
    combo->addItem(QStringLiteral("mm²"), int(GaugeSystem::Mm2));
    combo->setCurrentIndex(combo->findData(int(system)));
    return combo;
}

QComboBox *kindCombo(SleevingKind kind)
{
    auto *combo = new QComboBox;
    combo->addItem(QCoreApplication::translate("tbh::app::LibraryDialog", "Braided, expanding"), int(SleevingKind::Braided));
    combo->addItem(QCoreApplication::translate("tbh::app::LibraryDialog", "Braided, non-expanding"),
                   int(SleevingKind::NonExpandingBraid));
    combo->addItem(QCoreApplication::translate("tbh::app::LibraryDialog", "Split loom"), int(SleevingKind::SplitLoom));
    combo->addItem(QCoreApplication::translate("tbh::app::LibraryDialog", "Heat shrink"), int(SleevingKind::HeatShrink));
    combo->addItem(QCoreApplication::translate("tbh::app::LibraryDialog", "Other"), int(SleevingKind::Other));
    combo->setCurrentIndex(combo->findData(int(kind)));
    return combo;
}

QPushButton *button(const QString &text, QWidget *parent)
{
    return new QPushButton(text, parent);
}

} // namespace

LibraryDialog::LibraryDialog(const Library &library, QWidget *parent)
    : QDialog(parent)
    , m_original(library)
    , m_library(library)
    , m_types(new QListWidget(this))
    , m_typeName(new QLineEdit(this))
    , m_ods(new QTableWidget(0, 3, this))
    , m_sleevings(new QTableWidget(0, 7, this))
    , m_connectorParts(new ConnectorPartsPage(this))
    , m_pinParts(new PinPartsPage(this))
    , m_bootParts(new BootPartsPage(this))
    , m_identParts(new IdentPartsPage(this))
{
    setWindowTitle(tr("Parts Library"));
    resize(1000, 600);

    auto *notice = new QLabel(tr("<b>Values shipped with the app are approximate</b> (marked \"approx.\"). "
                                 "Check them against your manufacturer's datasheets and correct them here; "
                                 "edited entries are no longer marked approximate. Diameters are in "
                                 "millimeters."),
                              this);
    notice->setWordWrap(true);

    // Wire types.
    auto *typesPage = new QWidget(this);
    auto *addType = button(tr("Add Type"), typesPage);
    auto *removeType = button(tr("Remove Type"), typesPage);
    auto *left = new QWidget(typesPage);
    auto *leftLayout = new QVBoxLayout(left);
    leftLayout->setContentsMargins(0, 0, 0, 0);
    leftLayout->addWidget(m_types, 1);
    auto *typeButtons = new QHBoxLayout;
    typeButtons->addWidget(addType);
    typeButtons->addWidget(removeType);
    leftLayout->addLayout(typeButtons);

    m_types->setAccessibleName(tr("Wire types"));
    m_typeName->setAccessibleName(tr("Wire type name"));
    m_ods->setAccessibleName(tr("Outer diameters by gauge"));
    m_sleevings->setAccessibleName(tr("Sleeving catalog"));
    m_ods->setHorizontalHeaderLabels({tr("Gauge"), tr("System"), tr("Outer Ø (mm)")});
    m_ods->horizontalHeader()->setStretchLastSection(true);
    m_ods->verticalHeader()->hide();
    TableColumns::install(m_ods, QStringLiteral("library/wireOds"),
                          {QStringLiteral("gauge"), QStringLiteral("system"), QStringLiteral("od")});
    auto *addOd = button(tr("Add Gauge"), typesPage);
    auto *removeOd = button(tr("Remove Gauge"), typesPage);
    auto *right = new QWidget(typesPage);
    auto *rightLayout = new QVBoxLayout(right);
    rightLayout->setContentsMargins(0, 0, 0, 0);
    auto *nameForm = new QFormLayout;
    nameForm->addRow(tr("Name:"), m_typeName);
    rightLayout->addLayout(nameForm);
    rightLayout->addWidget(m_ods, 1);
    auto *odButtons = new QHBoxLayout;
    odButtons->addWidget(addOd);
    odButtons->addWidget(removeOd);
    odButtons->addStretch();
    rightLayout->addLayout(odButtons);

    auto *splitter = new QSplitter(typesPage);
    splitter->addWidget(left);
    splitter->addWidget(right);
    splitter->setSizes({220, 560});
    auto *typesLayout = new QVBoxLayout(typesPage);
    typesLayout->addWidget(splitter);

    // Sleeving.
    auto *sleevingPage = new QWidget(this);
    m_sleevings->setHorizontalHeaderLabels(
        {tr("Type"), tr("Kind"), tr("Size label"), tr("Inside Ø (mm)"), tr("Recovered Ø (mm)"), tr("Adhesive-lined"),
         QString()});
    m_sleevings->horizontalHeader()->setSectionResizeMode(SlFamily, QHeaderView::Stretch);
    m_sleevings->verticalHeader()->hide();
    TableColumns::install(m_sleevings, QStringLiteral("library/sleeving"),
                          {QStringLiteral("type"), QStringLiteral("kind"), QStringLiteral("size"),
                           QStringLiteral("inside"), QStringLiteral("recovered"), QStringLiteral("adhesive"),
                           QStringLiteral("approximate")})
        ->setMenuName(SlApprox, tr("Approximate"));
    m_sleevings->setToolTip(tr("Recovered Ø is the fully shrunk diameter of heat shrink; leave it empty "
                               "for other sleeving."));
    auto *addSleeving = button(tr("Add Sleeving"), sleevingPage);
    auto *removeSleeving = button(tr("Remove Sleeving"), sleevingPage);
    auto *sleevingLayout = new QVBoxLayout(sleevingPage);
    sleevingLayout->addWidget(m_sleevings, 1);
    auto *sleevingButtons = new QHBoxLayout;
    sleevingButtons->addWidget(addSleeving);
    sleevingButtons->addWidget(removeSleeving);
    sleevingButtons->addStretch();
    sleevingLayout->addLayout(sleevingButtons);

    auto *tabs = m_tabs = new QTabWidget(this);
    tabs->addTab(typesPage, tr("Wire Types"));
    tabs->addTab(sleevingPage, tr("Sleeving"));
    tabs->addTab(m_connectorParts, tr("Connectors"));
    tabs->addTab(m_pinParts, tr("Terminals, Seals && Plugs"));
    tabs->addTab(m_bootParts, tr("Boots"));
    tabs->addTab(m_identParts, tr("Ident Markers"));

    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel
                                             | QDialogButtonBox::RestoreDefaults,
                                         this);
    auto *importCsv = new QPushButton(tr("Import Parts CSV..."), this);
    auto *csvTemplate = new QPushButton(tr("Save CSV Template..."), this);
    importCsv->setToolTip(tr("Add connector housings, terminals, seals, plugs, boots and ident markers from a CSV file.\n"
                             "With the columns of Save CSV Template, parts already in the library are replaced.\n"
                             "A table downloaded from DigiKey, Mouser or another supplier is shown first, and "
                             "only fills in what parts in the library lack."));
    csvTemplate->setToolTip(tr("Save an example CSV file with every column, to fill in a spreadsheet."));
    connect(importCsv, &QPushButton::clicked, this, &LibraryDialog::importPartsCsvFile);
    connect(csvTemplate, &QPushButton::clicked, this, &LibraryDialog::saveCsvTemplate);

    auto *layout = new QVBoxLayout(this);
    layout->addWidget(notice);
    layout->addWidget(tabs, 1);
    auto *bottom = new QHBoxLayout;
    bottom->addWidget(importCsv);
    bottom->addWidget(csvTemplate);
    bottom->addWidget(buttons, 1);
    layout->addLayout(bottom);

    connect(buttons, &QDialogButtonBox::accepted, this, &LibraryDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    connect(buttons->button(QDialogButtonBox::RestoreDefaults), &QPushButton::clicked, this, [this] {
        if (QMessageBox::question(this, tr("Restore Defaults"),
                                  tr("Replace the whole library with the approximate defaults shipped "
                                     "with the app?"))
            != QMessageBox::Yes)
            return;
        m_library = libraryStore::defaultLibrary();
        m_original = m_library; // restored entries stay marked approximate
        m_currentType = -1;
        loadTypes();
        loadSleevings();
        m_connectorParts->load(m_library.connectorParts);
        m_pinParts->load(m_library.pinParts);
        m_bootParts->load(m_library.bootParts);
        m_identParts->load(m_library.identParts);
    });
    connect(m_types, &QListWidget::currentRowChanged, this, [this](int row) {
        QString error;
        if (m_currentType >= 0 && !storeType(m_currentType, &error))
            QMessageBox::warning(this, tr("Parts Library"), error);
        showType(row);
    });
    connect(addType, &QPushButton::clicked, this, [this] {
        QString error;
        if (m_currentType >= 0 && !storeType(m_currentType, &error)) {
            QMessageBox::warning(this, tr("Parts Library"), error);
            return;
        }
        m_library.wireTypes.push_back(WireType{newId(), tr("New wire type"), {}, false, {}});
        m_currentType = -1;
        loadTypes();
        m_types->setCurrentRow(m_types->count() - 1);
        m_typeName->setFocus();
        m_typeName->selectAll();
    });
    connect(removeType, &QPushButton::clicked, this, [this] {
        const int row = m_types->currentRow();
        if (row < 0)
            return;
        m_library.wireTypes.erase(m_library.wireTypes.begin() + row);
        m_currentType = -1;
        loadTypes();
    });
    connect(addOd, &QPushButton::clicked, this, [this] {
        if (m_currentType >= 0)
            addOdRow(WireOuterDiameter{Gauge{18, GaugeSystem::Awg}, 0.0});
    });
    connect(removeOd, &QPushButton::clicked, this, [this] {
        if (m_ods->currentRow() >= 0)
            m_ods->removeRow(m_ods->currentRow());
    });
    connect(addSleeving, &QPushButton::clicked, this, [this] {
        addSleevingRow(Sleeving{newId(), tr("New sleeving"), SleevingKind::Braided, {}, 0.0, std::nullopt, false, {}});
        m_sleevings->scrollToBottom();
    });
    connect(removeSleeving, &QPushButton::clicked, this, [this] {
        if (m_sleevings->currentRow() >= 0)
            m_sleevings->removeRow(m_sleevings->currentRow());
    });

    loadTypes();
    loadSleevings();
    m_connectorParts->load(m_library.connectorParts);
    m_pinParts->load(m_library.pinParts);
    m_bootParts->load(m_library.bootParts);
    m_identParts->load(m_library.identParts);
}

bool LibraryDialog::importPartsCsv(const QByteArray &data, QString *summary)
{
    const io::PartsCsv parts = io::readPartsCsv(data);
    if (parts.connectorParts.empty() && parts.pinParts.empty() && parts.bootParts.empty()
        && parts.identParts.empty()) {
        *summary = tr("No parts were imported.");
        if (!parts.problems.isEmpty())
            *summary += u'\n' + parts.problems.join(u'\n');
        return false;
    }
    // Take the pages' current edits first, so the import adds to them.
    QString error;
    if (!m_connectorParts->store(&m_library.connectorParts, &error)
        || !m_pinParts->store(&m_library.pinParts, &error) || !m_bootParts->store(&m_library.bootParts, &error)
        || !m_identParts->store(&m_library.identParts, &error)) {
        *summary = tr("Fix this before importing: %1").arg(error);
        return false;
    }
    int added = 0;
    int replaced = 0;
    io::mergeImportedParts(m_library, parts, &added, &replaced);
    m_connectorParts->load(m_library.connectorParts);
    m_pinParts->load(m_library.pinParts);
    m_bootParts->load(m_library.bootParts);
    m_identParts->load(m_library.identParts);
    QStringList lines{tr("Imported %1 new parts and replaced %2 with the same part number.").arg(added).arg(replaced)};
    if (!parts.problems.isEmpty()) {
        constexpr qsizetype kShown = 20;
        lines << tr("Skipped lines:");
        lines << parts.problems.mid(0, kShown);
        if (parts.problems.size() > kShown)
            lines << tr("...and %1 more.").arg(parts.problems.size() - kShown);
    }
    lines << tr("Click OK to keep the imported parts.");
    *summary = lines.join(u'\n');
    return true;
}

void LibraryDialog::importPartsCsvFile()
{
    const QString path = QFileDialog::getOpenFileName(
        this, tr("Import Parts CSV"), QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation),
        tr("CSV files (*.csv);;All files (*)"));
    if (path.isEmpty())
        return;
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        QMessageBox::warning(this, tr("Import Parts CSV"),
                             tr("Could not open %1: %2").arg(QDir::toNativeSeparators(path), file.errorString()));
        return;
    }
    const QByteArray data = file.readAll();
    // Not this program's own columns: a file from DigiKey, Mouser or another supplier (#7).
    if (!io::isPartsCsv(data)) {
        const io::SupplierTable table = io::readSupplierTable(data);
        QString error = table.error;
        if (!error.isEmpty() || !storeAll(&error)) {
            QMessageBox::warning(this, tr("Import Parts CSV"), error);
            return;
        }
        SupplierImportDialog dialog(table, m_library, this);
        if (dialog.exec() == QDialog::Accepted) {
            takeSupplierParts(dialog.library(), dialog.imported());
            QMessageBox::information(this, tr("Import Parts CSV"), dialog.summary());
        }
        return;
    }
    QString summary;
    if (importPartsCsv(data, &summary))
        QMessageBox::information(this, tr("Import Parts CSV"), summary);
    else
        QMessageBox::warning(this, tr("Import Parts CSV"), summary);
}

void LibraryDialog::takeSupplierParts(const Library &library, const std::vector<io::SupplierPart> &parts)
{
    m_library = library;
    m_connectorParts->load(m_library.connectorParts);
    m_pinParts->load(m_library.pinParts);
    m_bootParts->load(m_library.bootParts);
    // They stay marked approximate until the user edits them: accept() compares with m_original.
    auto keep = [](auto &list, const auto &entry, auto same) {
        const auto it = std::find_if(list.begin(), list.end(), same);
        if (it != list.end())
            *it = entry;
        else
            list.push_back(entry);
    };
    for (const io::SupplierPart &part : parts) {
        const auto byNumber = [&](const auto &p) { return p.partNumber == part.partNumber; };
        if (part.type == io::SupplierPartType::Housing) {
            keep(m_original.connectorParts, *m_library.connectorPart(part.partNumber), byNumber);
        } else if (part.type == io::SupplierPartType::Boot) {
            keep(m_original.bootParts, *m_library.bootPart(part.partNumber), byNumber);
        } else {
            const PinPartKind kind = part.type == io::SupplierPartType::Terminal ? PinPartKind::Terminal
                                     : part.type == io::SupplierPartType::Seal   ? PinPartKind::Seal
                                                                                 : PinPartKind::Plug;
            keep(m_original.pinParts, *m_library.pinPart(kind, part.partNumber),
                 [&](const PinPart &p) { return p.kind == kind && byNumber(p); });
        }
    }
}

void LibraryDialog::saveCsvTemplate()
{
    const QString path = QFileDialog::getSaveFileName(
        this, tr("Save CSV Template"),
        QDir(QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation)).filePath(tr("parts-template.csv")),
        tr("CSV files (*.csv)"));
    if (path.isEmpty())
        return;
    QSaveFile file(path);
    const QByteArray data = io::partsCsvTemplate();
    if (!file.open(QIODevice::WriteOnly) || file.write(data) != data.size() || !file.commit())
        QMessageBox::warning(this, tr("Save CSV Template"),
                             tr("Could not save %1: %2").arg(QDir::toNativeSeparators(path), file.errorString()));
}

void LibraryDialog::loadTypes()
{
    const QSignalBlocker blocker(m_types);
    m_types->clear();
    for (const WireType &t : m_library.wireTypes)
        m_types->addItem(t.approximate ? tr("%1 (approx.)").arg(t.name) : t.name);
    m_currentType = -1;
    if (!m_library.wireTypes.empty()) {
        m_types->setCurrentRow(0);
        showType(0);
    } else {
        showType(-1);
    }
}

void LibraryDialog::showType(int index)
{
    m_currentType = index;
    m_ods->setRowCount(0);
    const bool valid = index >= 0 && index < int(m_library.wireTypes.size());
    m_typeName->setEnabled(valid);
    m_ods->setEnabled(valid);
    if (!valid) {
        m_typeName->clear();
        return;
    }
    const WireType &t = m_library.wireTypes[size_t(index)];
    m_typeName->setText(t.name);
    for (const WireOuterDiameter &od : t.outerDiameters)
        addOdRow(od);
}

void LibraryDialog::addOdRow(const WireOuterDiameter &od)
{
    const int row = m_ods->rowCount();
    m_ods->insertRow(row);
    m_ods->setItem(row, OdGauge, new QTableWidgetItem(number(od.gauge.value)));
    m_ods->setCellWidget(row, OdSystem, systemCombo(od.gauge.system));
    m_ods->setItem(row, OdValue, new QTableWidgetItem(od.odMm > 0 ? number(od.odMm) : QString()));
}

bool LibraryDialog::storeType(int index, QString *error)
{
    if (index < 0 || index >= int(m_library.wireTypes.size()))
        return true;
    WireType &t = m_library.wireTypes[size_t(index)];
    WireType updated = t;
    updated.name = m_typeName->text().trimmed();
    if (updated.name.isEmpty()) {
        *error = tr("A wire type needs a name.");
        return false;
    }
    updated.outerDiameters.clear();
    for (int row = 0; row < m_ods->rowCount(); ++row) {
        const auto gauge = parseNumber(m_ods->item(row, OdGauge) ? m_ods->item(row, OdGauge)->text() : QString());
        const auto od = parseNumber(m_ods->item(row, OdValue) ? m_ods->item(row, OdValue)->text() : QString());
        if (!gauge || !od || *od <= 0 || *gauge < 0) {
            *error = tr("%1, row %2: enter a gauge and a positive outer diameter.").arg(updated.name).arg(row + 1);
            return false;
        }
        const auto *system = static_cast<QComboBox *>(m_ods->cellWidget(row, OdSystem));
        updated.outerDiameters.push_back(
            WireOuterDiameter{Gauge{*gauge, GaugeSystem(system->currentData().toInt())}, *od});
    }
    t = updated;
    return true;
}

void LibraryDialog::loadSleevings()
{
    m_sleevings->setRowCount(0);
    for (const Sleeving &s : m_library.sleevings)
        addSleevingRow(s);
    // Wide enough for the longest kind ("Braided, non-expanding") and the headers.
    m_sleevings->resizeColumnsToContents();
    const std::unique_ptr<QComboBox> widest(kindCombo(SleevingKind::NonExpandingBraid));
    m_sleevings->setColumnWidth(SlKind, std::max(m_sleevings->columnWidth(SlKind), widest->sizeHint().width()));
    if (TableColumns *columns = TableColumns::find(m_sleevings))
        columns->applyWidths();
}

void LibraryDialog::addSleevingRow(const Sleeving &s)
{
    const int row = m_sleevings->rowCount();
    m_sleevings->insertRow(row);
    auto *family = new QTableWidgetItem(s.family);
    family->setData(Qt::UserRole, s.id);
    m_sleevings->setItem(row, SlFamily, family);
    m_sleevings->setCellWidget(row, SlKind, kindCombo(s.kind));
    m_sleevings->setItem(row, SlSize, new QTableWidgetItem(s.sizeLabel));
    m_sleevings->setItem(row, SlInside, new QTableWidgetItem(s.innerDiameterMm > 0 ? number(s.innerDiameterMm) : QString()));
    m_sleevings->setItem(row, SlRecovered,
                         new QTableWidgetItem(s.recoveredDiameterMm ? number(*s.recoveredDiameterMm) : QString()));
    // Splice covering: Auto can be limited to (or away from) adhesive-lined heat shrink.
    auto *adhesive = new QTableWidgetItem;
    adhesive->setFlags(Qt::ItemIsEnabled | Qt::ItemIsUserCheckable);
    adhesive->setCheckState(s.adhesiveLined ? Qt::Checked : Qt::Unchecked);
    adhesive->setToolTip(tr("Heat shrink lined with adhesive"));
    m_sleevings->setItem(row, SlAdhesive, adhesive);
    auto *approx = new QTableWidgetItem(s.approximate ? tr("approx.") : QString());
    approx->setFlags(Qt::ItemIsEnabled);
    m_sleevings->setItem(row, SlApprox, approx);
}

bool LibraryDialog::storeSleevings(QString *error)
{
    std::vector<Sleeving> sleevings;
    for (int row = 0; row < m_sleevings->rowCount(); ++row) {
        auto text = [&](int column) { return m_sleevings->item(row, column) ? m_sleevings->item(row, column)->text().trimmed() : QString(); };
        Sleeving s;
        s.id = m_sleevings->item(row, SlFamily)->data(Qt::UserRole).toString();
        if (const Sleeving *old = m_library.sleeving(s.id)) {
            s.extra = old->extra;
            s.approximate = old->approximate;
        }
        s.family = text(SlFamily);
        s.kind = SleevingKind(static_cast<QComboBox *>(m_sleevings->cellWidget(row, SlKind))->currentData().toInt());
        s.sizeLabel = text(SlSize);
        s.adhesiveLined = m_sleevings->item(row, SlAdhesive) && m_sleevings->item(row, SlAdhesive)->checkState() == Qt::Checked;
        const auto inside = parseNumber(text(SlInside));
        if (s.family.isEmpty() || !inside || *inside <= 0) {
            *error = tr("Sleeving row %1: enter a type and a positive inside diameter.").arg(row + 1);
            return false;
        }
        s.innerDiameterMm = *inside;
        if (!text(SlRecovered).isEmpty()) {
            const auto recovered = parseNumber(text(SlRecovered));
            if (!recovered || *recovered <= 0) {
                *error = tr("Sleeving row %1: the recovered diameter must be a positive number.").arg(row + 1);
                return false;
            }
            s.recoveredDiameterMm = *recovered;
        }
        sleevings.push_back(s);
    }
    m_library.sleevings = std::move(sleevings);
    return true;
}

void LibraryDialog::accept()
{
    QString error;
    if (!storeType(m_currentType, &error) || !storeSleevings(&error)
        || !m_connectorParts->store(&m_library.connectorParts, &error)
        || !m_pinParts->store(&m_library.pinParts, &error)
        || !m_bootParts->store(&m_library.bootParts, &error)
        || !m_identParts->store(&m_library.identParts, &error)) {
        QMessageBox::warning(this, tr("Parts Library"), error);
        return;
    }
    // Entries the user changed are theirs now: no longer approximate.
    for (WireType &t : m_library.wireTypes) {
        const WireType *old = m_original.wireType(t.id);
        if (old && (old->name != t.name || old->outerDiameters != t.outerDiameters))
            t.approximate = false;
    }
    for (Sleeving &s : m_library.sleevings) {
        const Sleeving *old = m_original.sleeving(s.id);
        if (!old)
            continue;
        Sleeving compare = *old;
        compare.approximate = s.approximate;
        if (compare != s)
            s.approximate = false;
    }
    // Connector parts are matched by part number: a renamed one counts as edited.
    for (ConnectorPart &p : m_library.connectorParts) {
        const ConnectorPart *old = m_original.connectorPart(p.partNumber);
        if (!old) {
            p.approximate = false;
            continue;
        }
        ConnectorPart compare = *old;
        compare.approximate = p.approximate;
        compare.extra = p.extra;
        compare.viewImage = p.viewImage; // adding a picture checks none of its values
        if (compare != p)
            p.approximate = false;
    }
    for (PinPart &p : m_library.pinParts) {
        const PinPart *old = m_original.pinPart(p.kind, p.partNumber);
        if (!old) {
            p.approximate = false;
            continue;
        }
        PinPart compare = *old;
        compare.approximate = p.approximate;
        compare.extra = p.extra;
        compare.tools = p.tools; // naming its tools checks none of its values
        if (compare != p)
            p.approximate = false;
    }
    for (BootPart &p : m_library.bootParts) {
        const BootPart *old = m_original.bootPart(p.partNumber);
        if (!old) {
            p.approximate = false;
            continue;
        }
        BootPart compare = *old;
        compare.approximate = p.approximate;
        compare.extra = p.extra;
        if (compare != p)
            p.approximate = false;
    }
    for (IdentPart &p : m_library.identParts) {
        const IdentPart *old = m_original.identPart(p.digit, p.partNumber);
        IdentPart compare = old ? *old : IdentPart{};
        compare.approximate = p.approximate;
        compare.extra = p.extra;
        if (!old || compare != p)
            p.approximate = false;
    }
    QDialog::accept();
}

bool LibraryDialog::storeAll(QString *error)
{
    return storeType(m_currentType, error) && storeSleevings(error)
           && m_connectorParts->store(&m_library.connectorParts, error)
           && m_pinParts->store(&m_library.pinParts, error) && m_bootParts->store(&m_library.bootParts, error)
           && m_identParts->store(&m_library.identParts, error);
}

namespace {

QString pinKindName(PinPartKind kind)
{
    switch (kind) {
    case PinPartKind::Terminal:
        return LibraryDialog::tr("Terminal");
    case PinPartKind::Seal:
        return LibraryDialog::tr("Seal");
    case PinPartKind::Plug:
        return LibraryDialog::tr("Plug");
    }
    return {};
}

// Whether `library` already has the entry (by id, or part number for parts).
bool hasEntry(const Library &library, const std::variant<WireType, Sleeving, ConnectorPart, PinPart, BootPart, IdentPart> &entry)
{
    struct Visitor
    {
        const Library &library;
        bool operator()(const WireType &t) const { return library.wireType(t.id); }
        bool operator()(const Sleeving &s) const { return library.sleeving(s.id); }
        bool operator()(const ConnectorPart &p) const { return library.connectorPart(p.partNumber); }
        bool operator()(const PinPart &p) const { return library.pinPart(p.kind, p.partNumber); }
        bool operator()(const BootPart &p) const { return library.bootPart(p.partNumber); }
        bool operator()(const IdentPart &p) const { return library.identPart(p.digit, p.partNumber); }
    };
    return std::visit(Visitor{library}, entry);
}

void addEntry(Library &library, const std::variant<WireType, Sleeving, ConnectorPart, PinPart, BootPart, IdentPart> &entry)
{
    struct Visitor
    {
        Library &library;
        void operator()(const WireType &t) const { library.wireTypes.push_back(t); }
        void operator()(const Sleeving &s) const { library.sleevings.push_back(s); }
        void operator()(const ConnectorPart &p) const { library.connectorParts.push_back(p); }
        void operator()(const PinPart &p) const { library.pinParts.push_back(p); }
        void operator()(const BootPart &p) const { library.bootParts.push_back(p); }
        void operator()(const IdentPart &p) const { library.identParts.push_back(p); }
    };
    std::visit(Visitor{library}, entry);
}

} // namespace

namespace {
// On column 0 of each Other Libraries row: the index of its entry, and the text the filter
// also searches (maker, family).
constexpr int kOtherEntryRole = Qt::UserRole;
constexpr int kOtherFilterRole = Qt::UserRole + 1;
} // namespace

void LibraryDialog::setOtherLibraries(const std::vector<OtherLibrary> &others, const QString &editableName)
{
    if (!m_others) {
        auto *page = new QWidget(this);
        auto *notice = new QLabel(
            tr("These parts come from your other parts libraries (Edit > Preferences > Parts libraries) and are "
               "read-only here: their files are never changed. Copy one to %1 to change it; the copy is used "
               "from then on.")
                .arg(editableName),
            page);
        notice->setWordWrap(true);
        m_others = new QTableWidget(0, 4, page);
        m_others->setHorizontalHeaderLabels({tr("Type"), tr("Part"), tr("Description"), tr("Library")});
        m_others->setEditTriggers(QAbstractItemView::NoEditTriggers);
        m_others->setSelectionBehavior(QAbstractItemView::SelectRows);
        m_others->setSelectionMode(QAbstractItemView::ExtendedSelection);
        m_others->verticalHeader()->hide();
        m_others->horizontalHeader()->setStretchLastSection(true);
        m_others->setAccessibleName(tr("Parts in other libraries"));
        sortOnHeaderClick(m_others);
        // Phase 11 (#7): filter as on the My Library tabs.
        m_othersFilter = new QLineEdit(page);
        m_othersFilter->setPlaceholderText(tr("Filter by part number, type, maker, library..."));
        m_othersFilter->setClearButtonEnabled(true);
        m_othersFilter->setAccessibleName(tr("Filter parts in other libraries"));
        connect(m_othersFilter, &QLineEdit::textChanged, this, &LibraryDialog::filterOthers);
        auto *copy = new QPushButton(tr("Copy to %1").arg(editableName), page);
        copy->setObjectName(QStringLiteral("copyOtherEntries"));
        copy->setEnabled(false);
        copy->setToolTip(tr("Copy the selected parts into %1, where they can be changed").arg(editableName));
        connect(m_others->selectionModel(), &QItemSelectionModel::selectionChanged, copy,
                [this, copy] { copy->setEnabled(m_others->selectionModel()->hasSelection()); });
        connect(copy, &QPushButton::clicked, this, [this] {
            QList<int> rows;
            for (const QModelIndex &index : m_others->selectionModel()->selectedRows())
                if (!m_others->isRowHidden(index.row())) // not the rows the filter hides
                    rows << index.row();
            copyOtherEntries(rows);
        });
        auto *layout = new QVBoxLayout(page);
        layout->addWidget(notice);
        layout->addWidget(m_othersFilter);
        layout->addWidget(m_others, 1);
        auto *buttons = new QHBoxLayout;
        buttons->addWidget(copy);
        buttons->addStretch();
        layout->addLayout(buttons);
        m_tabs->addTab(page, tr("Other Libraries"));
    }
    m_others->setRowCount(0);
    m_otherEntries.clear();
    Library listed; // what is already on the tab, so an entry in two libraries shows once
    auto offer = [&](const OtherEntry &entry, const QString &library) {
        if (hasEntry(m_library, entry) || hasEntry(listed, entry))
            return;
        addEntry(listed, entry);
        addOtherRow(entry, library);
    };
    for (const OtherLibrary &other : others) {
        for (const WireType &t : other.library.wireTypes)
            offer(t, other.name);
        for (const Sleeving &s : other.library.sleevings)
            offer(s, other.name);
        for (const ConnectorPart &p : other.library.connectorParts)
            offer(p, other.name);
        for (const PinPart &p : other.library.pinParts)
            offer(p, other.name);
        for (const BootPart &p : other.library.bootParts)
            offer(p, other.name);
        for (const IdentPart &p : other.library.identParts)
            offer(p, other.name);
    }
    m_others->resizeColumnsToContents();
    filterOthers();
}

void LibraryDialog::filterOthers()
{
    if (!m_others)
        return;
    for (int row = 0; row < m_others->rowCount(); ++row) {
        QStringList fields;
        for (int column = 0; column < m_others->columnCount(); ++column)
            fields << m_others->item(row, column)->text();
        fields << m_others->item(row, 0)->data(kOtherFilterRole).toStringList(); // maker, family
        m_others->setRowHidden(row, !matchesFilter(m_othersFilter->text(), fields));
    }
}

void LibraryDialog::addOtherRow(const OtherEntry &entry, const QString &library)
{
    struct Text
    {
        QString type, part, description;
        bool approximate = false;
        QStringList more = {}; // not shown, but found by the filter: maker, family
    };
    struct Visitor
    {
        Text operator()(const WireType &t) const { return {LibraryDialog::tr("Wire type"), t.name, {}, t.approximate}; }
        Text operator()(const Sleeving &s) const
        {
            return {LibraryDialog::tr("Sleeving"), s.family + u' ' + s.sizeLabel, {}, s.approximate};
        }
        Text operator()(const ConnectorPart &p) const
        {
            return {LibraryDialog::tr("Connector"), p.partNumber, p.description, p.approximate, {p.manufacturer, p.family}};
        }
        Text operator()(const PinPart &p) const
        {
            return {pinKindName(p.kind), p.partNumber, p.description, p.approximate, {p.manufacturer}};
        }
        Text operator()(const BootPart &p) const
        {
            return {LibraryDialog::tr("Boot"), p.partNumber, p.description, p.approximate, {p.manufacturer, p.family}};
        }
        Text operator()(const IdentPart &p) const
        {
            return {LibraryDialog::tr("Ident marker"), LibraryDialog::tr("%1 (digit %2)").arg(p.partNumber).arg(p.digit),
                    p.description, p.approximate, {p.manufacturer, p.family}};
        }
    };
    const Text text = std::visit(Visitor{}, entry);
    const int row = m_others->rowCount();
    m_others->insertRow(row);
    // The entry's index in m_otherEntries rides on the row: sorting moves rows.
    auto *type = new QTableWidgetItem(text.type);
    type->setData(kOtherEntryRole, int(m_otherEntries.size()));
    type->setData(kOtherFilterRole, text.more);
    m_others->setItem(row, 0, type);
    m_others->setItem(row, 1, new QTableWidgetItem(text.approximate ? tr("%1 (approx.)").arg(text.part) : text.part));
    m_others->setItem(row, 2, new QTableWidgetItem(text.description));
    m_others->setItem(row, 3, new QTableWidgetItem(library));
    m_otherEntries.push_back(entry);
}

bool LibraryDialog::copyOtherEntries(QList<int> rows)
{
    if (!m_others || rows.isEmpty())
        return false;
    QString error;
    if (!storeAll(&error)) { // keep the edits on the other tabs
        QMessageBox::warning(this, tr("Parts Library"), tr("Fix this before copying: %1").arg(error));
        return false;
    }
    std::sort(rows.begin(), rows.end(), std::greater<>());
    rows.erase(std::unique(rows.begin(), rows.end()), rows.end());
    for (int row : std::as_const(rows)) {
        if (row < 0 || row >= m_others->rowCount())
            continue;
        // The row's entry (rows may be sorted); m_otherEntries keeps its order, so the
        // indices on the other rows stay right.
        const int index = m_others->item(row, 0)->data(kOtherEntryRole).toInt();
        if (index < 0 || index >= int(m_otherEntries.size()))
            continue;
        const OtherEntry entry = m_otherEntries[size_t(index)];
        addEntry(m_library, entry);
        // As if it had always been here: copied unchanged it keeps its "approximate" flag
        // (accept() only clears that for entries changed against m_original).
        addEntry(m_original, entry);
        m_others->removeRow(row);
    }
    loadTypes();
    loadSleevings();
    m_connectorParts->load(m_library.connectorParts);
    m_pinParts->load(m_library.pinParts);
    m_bootParts->load(m_library.bootParts);
    m_identParts->load(m_library.identParts);
    return true;
}

} // namespace tbh::app
