// SPDX-License-Identifier: GPL-3.0-or-later
#include "ui/properties/HarnessPanel.h"

#include "Document.h"
#include "Preferences.h"
#include "commands/HarnessCommands.h"
#include "calc/WireLength.h"
#include "commands/UndoBatch.h"
#include "ui/Format.h"
#include "ui/LengthFeedback.h"
#include "ui/RevisionHistoryDialog.h"
#include "ui/UnitsCombo.h"
#include "ui/properties/PanelWidgets.h"

#include <QComboBox>
#include <QDoubleSpinBox>
#include <QSpinBox>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QSignalBlocker>
#include <QVBoxLayout>

#include <cmath>
#include <memory>

namespace tbh::app {

// The rounding as shown: "1/16" where it is such a fraction of an inch (0.06 would be off).
static QString roundingText(double mm, Units units)
{
    if (units == Units::Inches) {
        const double inches = mmToUnits(mm, units);
        for (int parts = 2; parts <= 64; parts *= 2) {
            const double count = inches * parts;
            if (count > 0.5 && count < parts && std::abs(count - std::round(count)) < 1e-9)
                return QStringLiteral("%1/%2").arg(std::round(count)).arg(parts);
        }
    }
    return formatLength(mm, units, false);
}

HarnessPanel::HarnessPanel(Document *document, QWidget *parent)
    : QWidget(parent)
    , m_document(document)
    , m_name(new QLineEdit(this))
    , m_partNumber(new QLineEdit(this))
    , m_revision(new QLineEdit(this))
    , m_author(new QLineEdit(this))
    , m_units(new QComboBox(this))
    , m_description(new CommitTextEdit(this))
    , m_serviceLoop(new QDoubleSpinBox(this))
    , m_twistTakeUp(new QDoubleSpinBox(this))
    , m_rounding(new QLineEdit(this))
    , m_wasteWire(new QDoubleSpinBox(this))
    , m_wasteSleeving(new QDoubleSpinBox(this))
    , m_packing(new QDoubleSpinBox(this))
    , m_sleevingMargin(new QDoubleSpinBox(this))
{
    fillUnitsCombo(m_units);
    auto *info = new QFormLayout;
    info->addRow(tr("&Name:"), m_name);
    info->addRow(tr("Part nu&mber:"), m_partNumber);
    m_revisions = new QPushButton(this);
    m_revisions->setToolTip(tr("What changed in each revision, printed as the last sheet of the build package"));
    connect(m_revisions, &QPushButton::clicked, this, &HarnessPanel::editRevisions);
    auto *revisionRow = new QHBoxLayout;
    revisionRow->addWidget(m_revision, 1);
    revisionRow->addWidget(m_revisions);
    info->addRow(tr("&Revision:"), revisionRow);
    qobject_cast<QLabel *>(info->labelForField(revisionRow))->setBuddy(m_revision);
    info->addRow(tr("Au&thor:"), m_author);
    m_copyrightOwner = new QLineEdit(this);
    m_copyrightOwner->setToolTip(tr("The business that designed this harness, for the copyright notice of shared "
                                    "copies (export options: footer). Empty: the company name in Edit > "
                                    "Preferences > Printing. Saved in the file, so it stays with the design."));
    info->addRow(tr("C&opyright owner:"), m_copyrightOwner);
    setTabOrder(m_revision, m_revisions); // Tab goes down the form
    setTabOrder(m_revisions, m_author);
    setTabOrder(m_author, m_copyrightOwner);
    setTabOrder(m_copyrightOwner, m_units);
    info->addRow(tr("&Units:"), m_units);
    info->addRow(tr("&Description:"), m_description);

    for (QDoubleSpinBox *percent : {m_serviceLoop, m_twistTakeUp, m_wasteWire, m_wasteSleeving, m_sleevingMargin}) {
        percent->setRange(0, 100);
        percent->setDecimals(1);
        percent->setSuffix(QStringLiteral(" %"));
        percent->setKeyboardTracking(false);
    }
    m_packing->setRange(0.1, 1.0);
    m_packing->setDecimals(2);
    m_packing->setSingleStep(0.05);
    m_packing->setKeyboardTracking(false);

    auto lengthRow = [this](QLineEdit *edit) {
        auto *unit = new QLabel(this);
        m_unitLabels.push_back(unit);
        auto *row = new QHBoxLayout;
        row->addWidget(edit, 1);
        row->addWidget(unit);
        return row;
    };

    auto *lengths = new QGroupBox(tr("Wire length"), this);
    auto *lengthsForm = new QFormLayout(lengths);
    lengthsForm->addRow(tr("Service loop:"), m_serviceLoop);
    lengthsForm->addRow(tr("Twist take-up:"), m_twistTakeUp);
    m_twistTakeUp->setToolTip(tr("Extra length for the wires of a twisted cable you build, as a percentage of "
                                 "their run. The default is approximate: it depends on the twist rate and wire "
                                 "size, so check it against a test piece."));
    lengthsForm->addRow(tr("Round cut length up to:"), lengthRow(m_rounding));
    m_rounding->setAccessibleName(tr("Round cut length up to"));
    m_rounding->setToolTip(tr("Cut lengths are rounded up to a multiple of this, e.g. 1/16 in. 0 = no rounding."));

    auto *allowances = new QGroupBox(tr("End allowances (strip, terminal, slack)"), this);
    auto *allowanceForm = new QFormLayout(allowances);
    const std::pair<EndType, QString> endTypes[] = {
        {EndType::Pin, tr("Pin / terminal:")}, {EndType::Splice, tr("Splice:")},
        {EndType::FlyingLead, tr("Flying lead:")}, {EndType::Eyelet, tr("Eyelet:")},
        {EndType::RingTerminal, tr("Ring terminal:")}, {EndType::Bare, tr("Bare end:")}};
    for (const auto &[type, label] : endTypes) {
        auto *edit = new QLineEdit(this);
        edit->setAccessibleName(tr("End allowance, %1").arg(QString(label).remove(QLatin1Char(':'))));
        m_allowances[type] = edit;
        allowanceForm->addRow(label, lengthRow(edit));
        connect(edit, &QLineEdit::editingFinished, this, &HarnessPanel::commitSettings);
    }

    auto *bom = new QGroupBox(tr("BOM and bundles"), this);
    auto *bomForm = new QFormLayout(bom);
    bomForm->addRow(tr("Wire waste factor:"), m_wasteWire);
    bomForm->addRow(tr("Sleeving waste factor:"), m_wasteSleeving);
    bomForm->addRow(tr("Bundle packing factor:"), m_packing);
    bomForm->addRow(tr("Sleeving size margin:"), m_sleevingMargin);

    auto *idents = new QGroupBox(tr("Ident markers"), this);
    auto *identsForm = new QFormLayout(idents);
    m_maxIdents = new QSpinBox(this);
    m_maxIdents->setRange(1, kMaxIdentsPerEnd);
    m_maxIdents->setKeyboardTracking(false);
    m_maxIdents->setToolTip(tr("The most ident markers (colored sleeves that spell the circuit number) one end of a "
                               "wire may have in this harness. Lowering it takes no markers off: wire ends over it "
                               "are listed in Problems."));
    identsForm->addRow(tr("Most per wire end:"), m_maxIdents);

    auto *layout = new QVBoxLayout(this);
    layout->addLayout(info);
    layout->addWidget(lengths);
    layout->addWidget(allowances);
    layout->addWidget(bom);
    layout->addWidget(idents);
    layout->addStretch();

    for (QLineEdit *edit : {m_name, m_partNumber, m_revision, m_author, m_copyrightOwner})
        connect(edit, &QLineEdit::editingFinished, this, &HarnessPanel::commitInfo);
    connect(m_units, &QComboBox::activated, this, &HarnessPanel::commitInfo);
    m_description->onCommit = [this] { commitInfo(); };
    connect(m_maxIdents, &QSpinBox::valueChanged, this, &HarnessPanel::commitSettings);
    connect(m_rounding, &QLineEdit::editingFinished, this, &HarnessPanel::commitSettings);
    for (QDoubleSpinBox *spin : {m_serviceLoop, m_twistTakeUp, m_wasteWire, m_wasteSleeving, m_packing, m_sleevingMargin})
        connect(spin, &QDoubleSpinBox::valueChanged, this, &HarnessPanel::commitSettings);

    HarnessModel *model = m_document->model();
    connect(model, &HarnessModel::harnessReset, this, &HarnessPanel::refresh);
    connect(model, &HarnessModel::infoChanged, this, &HarnessPanel::refresh);
    connect(model, &HarnessModel::settingsChanged, this, &HarnessPanel::refresh);
    refresh();
}

void HarnessPanel::refresh()
{
    const Harness &h = m_document->model()->harness();
    const HarnessInfo &info = h.info;
    const Settings &s = h.settings;
    const QSignalBlocker b1(m_name), b2(m_revision), b3(m_author), b4(m_units), b5(m_serviceLoop),
        b6(m_wasteWire), b7(m_wasteSleeving), b8(m_packing), b9(m_sleevingMargin), b10(m_partNumber), b11(m_twistTakeUp);
    m_name->setText(info.name);
    m_partNumber->setText(info.partNumber);
    m_revision->setText(info.revision);
    m_revisions->setText(info.revisions.empty() ? tr("&History...") : tr("&History (%1)...").arg(info.revisions.size()));
    m_author->setText(info.author);
    {
        const QSignalBlocker block(m_copyrightOwner);
        m_copyrightOwner->setText(info.copyrightOwner);
        const QString company = preferences::companyName();
        m_copyrightOwner->setPlaceholderText(company.isEmpty() ? tr("None set") : tr("%1 (from Preferences)").arg(company));
    }
    setComboUnits(m_units, info.units);
    m_description->setTextIfDifferent(info.description);

    m_serviceLoop->setValue(s.serviceLoopPercent);
    m_twistTakeUp->setValue(s.twistTakeUpPercent);
    m_rounding->setText(roundingText(s.lengthRoundingIncrementMm, info.units));
    m_wasteWire->setValue(s.wasteFactorWirePercent);
    m_wasteSleeving->setValue(s.wasteFactorSleevingPercent);
    m_packing->setValue(s.packingFactor);
    m_sleevingMargin->setValue(s.sleevingDiameterMarginPercent);
    {
        const QSignalBlocker block(m_maxIdents);
        m_maxIdents->setValue(s.maxIdents);
    }
    for (const auto &[type, edit] : m_allowances) {
        const auto it = s.stripAllowanceMm.find(type);
        edit->setText(formatLength(it == s.stripAllowanceMm.end() ? 0.0 : it->second, info.units, false));
    }
    for (QLabel *label : m_unitLabels)
        label->setText(unitsSymbol(info.units));
}

void HarnessPanel::commitInfo()
{
    HarnessModel *model = m_document->model();
    HarnessInfo info = model->harness().info;
    info.name = m_name->text();
    info.partNumber = m_partNumber->text();
    info.revision = m_revision->text();
    info.author = m_author->text();
    info.copyrightOwner = m_copyrightOwner->text().trimmed();
    info.units = comboUnits(m_units);
    info.description = m_description->toPlainText();
    pushInfo(std::move(info));
}

void HarnessPanel::editRevisions()
{
    commitInfo(); // a revision just typed and not yet left
    RevisionHistoryDialog dialog(m_document->model()->harness().info, this);
    if (dialog.exec() == QDialog::Accepted)
        pushInfo(dialog.result());
}

void HarnessPanel::pushInfo(HarnessInfo info)
{
    HarnessModel *model = m_document->model();
    if (info == model->harness().info)
        return;
    // The standard rounding follows the units (1/16 in, 1 mm); one the user chose stays.
    const Units before = model->harness().info.units;
    const Units after = info.units;
    UndoBatch batch(m_document->undoStack(), tr("Edit harness info"));
    batch.push(std::make_unique<SetHarnessInfoCommand>(model, std::move(info)));
    Settings settings = model->harness().settings;
    if (calc::standardRoundingMm(before) != calc::standardRoundingMm(after)
        && std::abs(settings.lengthRoundingIncrementMm - calc::standardRoundingMm(before)) < 1e-9) {
        settings.lengthRoundingIncrementMm = calc::standardRoundingMm(after);
        batch.push(std::make_unique<SetHarnessSettingsCommand>(model, std::move(settings)));
    }
}

void HarnessPanel::commitSettings()
{
    HarnessModel *model = m_document->model();
    const Units units = model->harness().info.units;
    const Settings &current = model->harness().settings;
    Settings s = current;
    s.serviceLoopPercent = m_serviceLoop->value();
    s.twistTakeUpPercent = m_twistTakeUp->value();
    s.wasteFactorWirePercent = m_wasteWire->value();
    s.wasteFactorSleevingPercent = m_wasteSleeving->value();
    s.packingFactor = m_packing->value();
    s.sleevingDiameterMarginPercent = m_sleevingMargin->value();
    s.maxIdents = m_maxIdents->value();

    // Keep stored values when the displayed text was not edited (avoids unit round-off).
    auto readLength = [&](QLineEdit *edit, double storedMm) -> std::optional<double> {
        if (edit->text() == formatLength(storedMm, units, false))
            return storedMm;
        return readTypedLength(edit, units);
    };
    const auto rounding = m_rounding->text() == roundingText(current.lengthRoundingIncrementMm, units)
                              ? std::optional(current.lengthRoundingIncrementMm)
                              : readTypedLength(m_rounding, units);
    if (!rounding) {
        refresh();
        return;
    }
    s.lengthRoundingIncrementMm = *rounding;
    for (const auto &[type, edit] : m_allowances) {
        const auto it = current.stripAllowanceMm.find(type);
        const double stored = it == current.stripAllowanceMm.end() ? 0.0 : it->second;
        const auto value = readLength(edit, stored);
        if (!value) {
            refresh();
            return;
        }
        if (*value == 0.0 && it == current.stripAllowanceMm.end())
            continue; // keep "unset" (0) as unset
        s.stripAllowanceMm[type] = *value;
    }
    if (s != current)
        m_document->undoStack()->push(new SetHarnessSettingsCommand(model, std::move(s)));
}

} // namespace tbh::app
