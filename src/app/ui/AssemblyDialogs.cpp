// SPDX-License-Identifier: GPL-3.0-or-later
#include "ui/AssemblyDialogs.h"

#include "ui/FileFolders.h"
#include "ui/properties/PremadeIncludesEditor.h"

#include "model/Assembly.h"
#include "model/Queries.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QDir>
#include <QFileDialog>
#include <QFormLayout>
#include <QHash>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QTableWidget>
#include <QVBoxLayout>

namespace tbh::app {

SaveAssemblyDialog::SaveAssemblyDialog(const QString &libraryName, QWidget *parent, const Harness *premade)
    : QDialog(parent)
    , m_name(new QLineEdit(this))
    , m_description(new QPlainTextEdit(this))
{
    setWindowTitle(premade ? tr("Save as Pre-made Part") : tr("Save as Assembly"));
    auto *intro = new QLabel(premade ? tr("Saves the selection as a part you buy ready-made under one part number: a pigtail "
                                          "(a connector with its contacts and wires crimped) or a patch cord (a wire with a "
                                          "contact on one or both ends). Placed with Place > Insert Assembly..., it counts as "
                                          "one part in the bill of materials and its wires are not cut. It is saved in %1.")
                                           .arg(libraryName)
                                     : tr("Saves the selected connectors, splices and free ends, their pins and circuit text, "
                                          "and the wires between them, to use again in other drawings (Place > Insert "
                                          "Assembly...). It is saved in %1.")
                                           .arg(libraryName),
                             this);
    m_name->setAccessibleName(tr("Name"));
    intro->setWordWrap(true);
    m_name->setPlaceholderText(tr("e.g. MotoHawk 112 ECU"));
    m_description->setPlaceholderText(tr("Optional, e.g. the three Molex plugs of the 112-pin module"));
    m_description->setTabChangesFocus(true);
    m_description->setFixedHeight(QFontMetrics(m_description->font()).lineSpacing() * 3 + 12);
    auto *form = new QFormLayout;
    form->addRow(tr("&Name:"), m_name);
    form->addRow(tr("&Description:"), m_description);
    if (premade) {
        // #16: what it is bought as, and which free ends come with a contact crimped on (a
        // wire end on one of its connectors' pins always does).
        m_partNumber = new QLineEdit(this);
        m_partNumber->setAccessibleName(tr("Part number"));
        m_partNumber->setPlaceholderText(tr("What you order it as"));
        form->addRow(tr("&Part number:"), m_partNumber);
        m_kind = new QComboBox(this);
        m_kind->addItem(tr("Pigtail (connector, contacts and wires)"), int(PremadeKind::Pigtail));
        m_kind->addItem(tr("Patch cord (wire with contacts)"), int(PremadeKind::PatchCord));
        m_kind->setCurrentIndex(m_kind->findData(int(guessPremadeKind(*premade))));
        form->addRow(tr("&Kind:"), m_kind);
        // Included parts: what comes with it besides the leads (a patch cord has no housing:
        // only its crimped ends, below). Anything not ticked is counted in the BOM.
        m_includes = new PremadeIncludesEditor(3, this);
        m_includes->setVisible(!premade->connectors.empty());
        if (!premade->connectors.empty())
            form->addRow(tr("Comes with:"), m_includes);
        QHash<QString, QString> wiredFreeEnds; // free end id -> what is wired to it, to tell unlabeled ones apart
        for (const Wire &w : premade->wires)
            for (const WireEnd *end : {&w.endA, &w.endB})
                if (const auto *free = std::get_if<FreeEndRef>(end))
                    wiredFreeEnds.insert(free->freeEndId, describeWireEnd(*premade, end == &w.endA ? w.endB : w.endA));
        m_freeEnds = new QTableWidget(0, 2, this);
        m_freeEnds->setAccessibleName(tr("Crimped free ends"));
        m_freeEnds->setHorizontalHeaderLabels({tr("Crimped end"), tr("Contact part number")});
        m_freeEnds->setToolTip(tr("Tick the free ends that come with a contact crimped on; the others are bare "
                                  "ends you terminate when building"));
        m_freeEnds->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        m_freeEnds->verticalHeader()->hide();
        m_freeEnds->horizontalHeader()->setStretchLastSection(true);
        for (const FreeEnd &f : premade->freeEnds) {
            if (!wiredFreeEnds.contains(f.id))
                continue;
            const int row = m_freeEnds->rowCount();
            m_freeEnds->insertRow(row);
            auto *end = new QTableWidgetItem(f.label.isEmpty() ? tr("Wired to %1").arg(wiredFreeEnds.value(f.id)) : f.label);
            end->setFlags(Qt::ItemIsEnabled | Qt::ItemIsUserCheckable);
            end->setCheckState(Qt::Unchecked); // bare: the builder terminates it
            end->setData(Qt::UserRole, f.id);
            m_freeEnds->setItem(row, 0, end);
            m_freeEnds->setItem(row, 1, new QTableWidgetItem);
        }
        m_freeEnds->resizeColumnToContents(0);
        m_freeEnds->setFixedHeight(m_freeEnds->horizontalHeader()->sizeHint().height()
                                   + std::min(m_freeEnds->rowCount(), 4) * m_freeEnds->verticalHeader()->defaultSectionSize()
                                   + 2 * m_freeEnds->frameWidth());
        m_freeEnds->setVisible(m_freeEnds->rowCount() > 0);
        if (m_freeEnds->rowCount() > 0)
            form->addRow(tr("Free ends:"), m_freeEnds);
    }
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Save | QDialogButtonBox::Cancel, this);
    QPushButton *save = buttons->button(QDialogButtonBox::Save);
    save->setEnabled(false);
    auto update = [this, save] {
        save->setEnabled(!m_name->text().trimmed().isEmpty() && (!m_partNumber || !m_partNumber->text().trimmed().isEmpty()));
    };
    connect(m_name, &QLineEdit::textChanged, save, update);
    if (m_partNumber)
        connect(m_partNumber, &QLineEdit::textChanged, save, update);
    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    auto *layout = new QVBoxLayout(this);
    layout->addWidget(intro);
    layout->addLayout(form);
    layout->addWidget(buttons);
    // The wrapped intro is taller at this width than sizeHint() assumes.
    resize(460, layout->hasHeightForWidth() ? layout->totalHeightForWidth(460) : sizeHint().height());
}

QString SaveAssemblyDialog::name() const
{
    return m_name->text().trimmed();
}

QString SaveAssemblyDialog::description() const
{
    return m_description->toPlainText().trimmed();
}

QString SaveAssemblyDialog::partNumber() const
{
    return m_partNumber ? m_partNumber->text().trimmed() : QString();
}

PremadeIncludes SaveAssemblyDialog::includes() const
{
    return m_includes ? m_includes->includes() : PremadeIncludes{};
}

PremadeKind SaveAssemblyDialog::kind() const
{
    return m_kind ? PremadeKind(m_kind->currentData().toInt()) : PremadeKind::None;
}

QHash<QString, QString> SaveAssemblyDialog::crimpedFreeEnds() const
{
    QHash<QString, QString> crimped;
    for (int row = 0; m_freeEnds && row < m_freeEnds->rowCount(); ++row)
        if (m_freeEnds->item(row, 0)->checkState() == Qt::Checked)
            crimped.insert(m_freeEnds->item(row, 0)->data(Qt::UserRole).toString(), m_freeEnds->item(row, 1)->text().trimmed());
    return crimped;
}

namespace {

QString contentsText(const AssemblyContents &c)
{
    using D = InsertAssemblyDialog;
    QStringList parts;
    parts << (c.connectors == 1 ? D::tr("1 connector") : D::tr("%1 connectors").arg(c.connectors));
    parts << (c.pins == 1 ? D::tr("1 pin") : D::tr("%1 pins").arg(c.pins));
    if (c.splices > 0)
        parts << (c.splices == 1 ? D::tr("1 splice") : D::tr("%1 splices").arg(c.splices));
    if (c.wires > 0)
        parts << (c.wires == 1 ? D::tr("1 wire") : D::tr("%1 wires").arg(c.wires));
    return parts.join(QStringLiteral(", "));
}

} // namespace

InsertAssemblyDialog::InsertAssemblyDialog(std::vector<libraryStore::AssemblyFile> assemblies, QWidget *parent)
    : QDialog(parent)
    , m_assemblies(std::move(assemblies))
    , m_table(new QTableWidget(0, 5, this))
    , m_insert(new QPushButton(tr("&Insert"), this))
{
    setWindowTitle(tr("Insert Assembly"));
    auto *intro = new QLabel(tr("Inserted as a copy on this sheet: change it freely, the saved assembly stays as it is. "
                                "Save one with Edit > Save Selection as Assembly..."),
                             this);
    intro->setWordWrap(true);
    m_table->setHorizontalHeaderLabels({tr("Name"), tr("Description"), tr("Contents"), tr("Library"), tr("Pre-made part")});
    m_table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_table->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_table->setSelectionMode(QAbstractItemView::SingleSelection);
    m_table->verticalHeader()->hide();
    m_table->horizontalHeader()->setStretchLastSection(true);
    m_table->setAccessibleName(tr("Assemblies"));
    for (const libraryStore::AssemblyFile &a : m_assemblies) {
        const int row = m_table->rowCount();
        m_table->insertRow(row);
        m_table->setItem(row, 0, new QTableWidgetItem(a.name));
        m_table->setItem(row, 1, new QTableWidgetItem(a.description));
        m_table->setItem(row, 2, new QTableWidgetItem(contentsText(a.contents)));
        m_table->setItem(row, 3, new QTableWidgetItem(a.libraryFolder.isEmpty() ? tr("My library")
                                                                                : QDir::toNativeSeparators(a.libraryFolder)));
        m_table->setItem(row, 4, new QTableWidgetItem(a.premadePartNumber)); // #16
        m_table->item(row, 0)->setToolTip(QDir::toNativeSeparators(a.path));
    }
    m_table->resizeColumnsToContents();
    auto *empty = new QLabel(tr("No assemblies yet. Select connectors on the schematic and use Edit > Save Selection "
                                "as Assembly..., or insert any harness file with Insert from File..."),
                             this);
    empty->setWordWrap(true);
    empty->setVisible(m_assemblies.empty());

    m_insert->setDefault(true);
    m_insert->setEnabled(false);
    auto *fromFile = new QPushButton(tr("Insert from &File..."), this);
    fromFile->setToolTip(tr("Insert the connectors, splices, free ends and wires of any harness file"));
    auto *cancel = new QPushButton(tr("Cancel"), this);
    connect(m_table, &QTableWidget::itemSelectionChanged, m_insert,
            [this] { m_insert->setEnabled(!m_table->selectedItems().isEmpty()); });
    connect(m_table, &QTableWidget::cellDoubleClicked, this, [this](int row) { chooseRow(row); });
    connect(m_insert, &QPushButton::clicked, this, [this] { chooseRow(m_table->currentRow()); });
    connect(fromFile, &QPushButton::clicked, this, [this] {
        const QString path = QFileDialog::getOpenFileName(this, tr("Insert from File"), fileFolders::harnessFolder(),
                                                          tr("Harness files (*.tbh)"));
        if (!path.isEmpty())
            chooseFile(path);
    });
    connect(cancel, &QPushButton::clicked, this, &QDialog::reject);
    auto *buttons = new QHBoxLayout;
    buttons->addWidget(fromFile);
    buttons->addStretch();
    buttons->addWidget(m_insert);
    buttons->addWidget(cancel);
    auto *layout = new QVBoxLayout(this);
    layout->addWidget(intro);
    layout->addWidget(m_table, 1);
    layout->addWidget(empty);
    layout->addLayout(buttons);
    resize(640, 360);
}

void InsertAssemblyDialog::chooseRow(int row)
{
    if (row < 0 || row >= int(m_assemblies.size()))
        return;
    chooseFile(m_assemblies[size_t(row)].path);
}

void InsertAssemblyDialog::chooseFile(const QString &path)
{
    m_path = path;
    accept();
}

} // namespace tbh::app
