// SPDX-License-Identifier: GPL-3.0-or-later
#include "ui/ExportOptionsDialog.h"

#include "Preferences.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QGroupBox>
#include <QPushButton>
#include <QLabel>
#include <QSignalBlocker>
#include <QMessageBox>
#include <QInputDialog>
#include <QHBoxLayout>
#include <QLineEdit>
#include <QSettings>
#include <QVBoxLayout>

#include <algorithm>

namespace tbh::app {

using namespace Qt::StringLiterals;

namespace {

constexpr auto kPageSizeKey = "export/pdfPageSize";
constexpr auto kNotesKey = "export/notes";
constexpr auto kTitleDescriptionKey = "export/titleDescription";
constexpr auto kBomKey = "export/bom";
constexpr auto kBalloonsKey = "export/balloons";
constexpr auto kFlagNotesKey = "export/flagNotes";
constexpr auto kLayoutKey = "export/layout";
constexpr auto kSchematicKey = "export/schematic";
constexpr auto kCutListKey = "export/cutList";
constexpr auto kSuppliedWiresKey = "export/suppliedWires";
constexpr auto kPinoutsKey = "export/pinouts";
constexpr auto kSchematicOverviewKey = "export/schematicOverview";
constexpr auto kRevisionsKey = "export/revisions";
constexpr auto kToolingKey = "export/tooling";
constexpr auto kConnectorViewsKey = "export/connectorViews";
constexpr auto kHidePartNumbersKey = "export/hidePartNumbers";
constexpr auto kHideHarnessPartNumberKey = "export/hideHarnessPartNumber";
constexpr auto kHideManufacturersKey = "export/hideManufacturers";
constexpr auto kHideLengthsKey = "export/hideLengths";
constexpr auto kNoticeKey = "export/notice";
constexpr auto kNoticeTextKey = "export/noticeText";
constexpr auto kPresetsKey = "export/presets";

// The choice keys a preset holds (PdfExportOptions fields).
const QStringList &choiceKeys()
{
    static const QStringList keys = {u"layout"_s, u"schematic"_s, u"cutList"_s, u"suppliedWires"_s, u"pinouts"_s, u"bom"_s,
                                     u"connectorViews"_s,
                                     u"tooling"_s,
                                     u"revisions"_s,
                                     u"schematicOverview"_s,
                                     u"description"_s, u"titleDescription"_s, u"flagNotes"_s, u"balloons"_s, u"hidePartNumbers"_s,
                                     u"hideManufacturers"_s, u"hideLengths"_s, u"hideHarnessPartNumber"_s,
                                     u"notice"_s, u"noticeText"_s};
    return keys;
}

const QList<QPageSize::PageSizeId> &pageSizes()
{
    static const QList<QPageSize::PageSizeId> sizes = {QPageSize::Letter, QPageSize::Tabloid, QPageSize::A4,
                                                       QPageSize::A3};
    return sizes;
}

} // namespace

ExportOptionsDialog::ExportOptionsDialog(const QString &title, std::optional<QPageSize::PageSizeId> pageSize,
                                         bool sections, QWidget *parent)
    : QDialog(parent)
{
    setWindowTitle(title);
    auto *layout = new QVBoxLayout(this);
    if (pageSize) {
        m_pageSize = new QComboBox(this);
        const QStringList names = {tr("Letter (8.5 \u00d7 11 in)"), tr("Tabloid (11 \u00d7 17 in)"), tr("A4"), tr("A3")};
        for (qsizetype i = 0; i < pageSizes().size(); ++i)
            m_pageSize->addItem(names[i], int(pageSizes()[i]));
        m_pageSize->setCurrentIndex(std::max(0, m_pageSize->findData(int(*pageSize))));
        m_pageSize->setAccessibleName(tr("Page size"));
        auto *form = new QFormLayout;
        form->addRow(tr("&Page size (printed in landscape):"), m_pageSize);
        layout->addLayout(form);
    }
    if (sections) {
        PdfExportOptions saved;
        applySaved(saved);
        // Phase 9 C: presets.
        m_preset = new QComboBox(this);
        m_preset->setAccessibleName(tr("Preset"));
        auto *savePreset = new QPushButton(tr("Save &As..."), this);
        savePreset->setToolTip(tr("Save these choices as a preset of your own"));
        m_renamePreset = new QPushButton(tr("&Rename..."), this);
        m_deletePreset = new QPushButton(tr("Dele&te"), this);
        m_presetRow = new QWidget(this);
        auto *presetRow = new QHBoxLayout(m_presetRow);
        presetRow->setContentsMargins(0, 0, 0, 0);
        auto *presetLabel = new QLabel(tr("Pr&eset:"), this);
        presetLabel->setBuddy(m_preset);
        presetRow->addWidget(presetLabel);
        presetRow->addWidget(m_preset, 1);
        presetRow->addWidget(savePreset);
        presetRow->addWidget(m_renamePreset);
        presetRow->addWidget(m_deletePreset);
        layout->addWidget(m_presetRow);
        m_currentSheet = new QLabel(this);
        m_currentSheet->setVisible(false);
        layout->addWidget(m_currentSheet);
        connect(m_preset, &QComboBox::activated, this, [this] {
            const QString name = m_preset->currentData().toString();
            if (!name.isEmpty())
                selectPreset(name);
        });
        connect(savePreset, &QPushButton::clicked, this, [this] {
            bool ok = false;
            const QString name = QInputDialog::getText(this, tr("Save Preset"), tr("Preset name:"), QLineEdit::Normal,
                                                       currentPreset(), &ok);
            if (!ok)
                return;
            const auto all = presets();
            const bool exists = std::any_of(all.begin(), all.end(), [&](const Preset &p) {
                return !p.builtIn && p.name == name.trimmed();
            });
            if (exists && QMessageBox::question(this, tr("Save Preset"), tr("Replace the preset \"%1\"?").arg(name.trimmed()))
                              != QMessageBox::Yes)
                return;
            QString error;
            if (!savePresetAs(name, &error))
                QMessageBox::warning(this, tr("Save Preset"), error);
        });
        connect(m_renamePreset, &QPushButton::clicked, this, [this] {
            const QString from = currentPreset();
            bool ok = false;
            const QString to = QInputDialog::getText(this, tr("Rename Preset"), tr("New name:"), QLineEdit::Normal, from, &ok);
            QString error;
            if (ok && !renamePreset(from, to, &error))
                QMessageBox::warning(this, tr("Rename Preset"), error);
        });
        connect(m_deletePreset, &QPushButton::clicked, this, [this] {
            const QString name = currentPreset();
            if (QMessageBox::question(this, tr("Delete Preset"), tr("Delete the preset \"%1\"?").arg(name))
                == QMessageBox::Yes)
                deletePreset(name);
        });
        // Phase 9 A: the sheets, e.g. the schematic alone for a customer.
        auto *sheetsBox = new QGroupBox(tr("Sheets"), this);
        m_sheetsBox = sheetsBox;
        auto *sheetsLayout = new QVBoxLayout(sheetsBox);
        auto addSheet = [&](const QString &text, bool checked, const QString &tip) {
            auto *box = new QCheckBox(text, sheetsBox);
            box->setChecked(checked);
            box->setToolTip(tip);
            sheetsLayout->addWidget(box);
            connect(box, &QCheckBox::toggled, this, &ExportOptionsDialog::updateOk);
            return box;
        };
        // Puts `others` on the row of `first` (the dialog stays under 600 px tall).
        auto shareRow = [&](QCheckBox *first, const QList<QCheckBox *> &others) {
            const int at = sheetsLayout->indexOf(first);
            sheetsLayout->removeWidget(first);
            auto *row = new QHBoxLayout;
            row->addWidget(first);
            for (QCheckBox *box : others) {
                sheetsLayout->removeWidget(box);
                row->addWidget(box);
            }
            row->addStretch();
            sheetsLayout->insertLayout(at, row);
        };
        m_layout = addSheet(tr("&Layout (with the Notes box)"), saved.layout,
                            tr("The harness layout drawing with lengths"));
        m_schematic = addSheet(tr("&Schematic"), saved.schematic, tr("Every schematic sheet"));
        m_cutList = addSheet(tr("&Cut list (wires and cables)"), saved.cutList,
                             tr("The wire cut list and the cable list"));
        // Dale (#16): the cut list's Supplied (pre-made) table, on the cut list's row;
        // only with the cut list.
        m_suppliedWires = new QCheckBox(tr("with S&upplied (pre-made) wires"), sheetsBox);
        m_suppliedWires->setAccessibleName(tr("Supplied (pre-made) wires"));
        m_suppliedWires->setToolTip(tr("The table of wires that come with pre-made parts (not cut), with their "
                                       "part numbers, supplied lengths and Trim to"));
        m_suppliedWires->setChecked(saved.suppliedWires);
        m_suppliedWires->setEnabled(saved.cutList);
        connect(m_cutList, &QCheckBox::toggled, m_suppliedWires, &QWidget::setEnabled);
        shareRow(m_cutList, {m_suppliedWires});
        m_pinouts = addSheet(tr("P&inouts"), saved.pinouts, tr("A pin table for each connector"));
        m_bom = addSheet(tr("&Bill of materials (parts, wire, cables, sleeving, other items)"), saved.bom,
                         tr("BOM sheets after the pinouts, as on the BOM tab"));
        // #26: the page with every schematic sheet, on the schematic's row; only with it.
        m_schematicOverview = new QCheckBox(tr("with an All Sheets o&verview page"), sheetsBox);
        m_schematicOverview->setAccessibleName(tr("All Sheets overview page"));
        m_schematicOverview->setToolTip(tr("A page with every schematic sheet, small, before the sheets themselves "
                                           "(only when there are several)"));
        m_schematicOverview->setChecked(saved.schematicOverview);
        m_schematicOverview->setEnabled(saved.schematic);
        connect(m_schematic, &QCheckBox::toggled, m_schematicOverview, &QWidget::setEnabled);
        shareRow(m_schematic, {m_schematicOverview});
        // #21: prints only when the harness has a history.
        m_revisions = addSheet(tr("Revision histor&y"), saved.revisions,
                               tr("The table from the Harness panel's Revision History, as the last sheet "
                                  "(only when the harness has one)"));
        shareRow(m_layout, {m_revisions});
        m_tooling = addSheet(tr("Suggested toolin&g"), saved.tooling,
                             tr("Crimper, locator, extraction and insertion tools of the terminals used (only those "
                                "with tools in the parts library)"));
        m_connectorViews = addSheet(tr("Connector vie&ws"), saved.connectorViews,
                                    tr("The pictures of the connectors used (only those with a picture in the parts "
                                       "library; left out with the part numbers hidden)"));
        shareRow(m_pinouts, {m_connectorViews, m_tooling});
        // BOM balloons (#12), on the BOM's row: the numbers point into the BOM, so they are only
        // offered with it.
        m_balloons = new QCheckBox(tr("with item ball&oons"), sheetsBox);
        m_balloons->setAccessibleName(tr("Item balloons"));
        m_balloons->setToolTip(tr("Numbered circles at the parts on the layout sheet; the same numbers in an Item "
                                  "column of the bill of materials"));
        m_balloons->setChecked(saved.balloons);
        m_balloons->setEnabled(saved.bom);
        connect(m_bom, &QCheckBox::toggled, m_balloons, &QWidget::setEnabled);
        shareRow(m_bom, {m_balloons});
        m_noSheets = new QLabel(tr("Choose at least one sheet."), sheetsBox);
        sheetsLayout->addWidget(m_noSheets);
        layout->addWidget(sheetsBox);

        auto *box = new QGroupBox(tr("On the sheets"), this);
        auto *boxLayout = new QVBoxLayout(box);
        m_notes = new QCheckBox(tr("&Description (in the layout sheet's Notes box)"), box);
        m_notes->setToolTip(tr("Print the harness description from the Harness panel"));
        m_notes->setChecked(saved.description);
        // Phase 11 (#9 / #12): the title block's one-line Description row, on the
        // Description row: a sub-option, off by default so the text prints once.
        m_titleDescription = new QCheckBox(tr("also in the title bloc&k of every sheet"), box);
        m_titleDescription->setToolTip(tr("A one-line Description row in each title block, as well as the Notes box"));
        m_titleDescription->setChecked(saved.titleDescription);
        m_titleDescription->setEnabled(saved.description);
        connect(m_notes, &QCheckBox::toggled, m_titleDescription, &QWidget::setEnabled);
        auto *descriptionRow = new QHBoxLayout;
        descriptionRow->addWidget(m_notes);
        descriptionRow->addWidget(m_titleDescription);
        descriptionRow->addStretch();
        boxLayout->addLayout(descriptionRow);
        m_flagNotes = new QCheckBox(tr("&Flag notes (numbered symbols on the layout, their text in the Notes box)"), box);
        m_flagNotes->setChecked(saved.flagNotes);
        boxLayout->addWidget(m_flagNotes);
        layout->addWidget(box);

        // Phase 9 D: copies for customers, without what it takes to build the harness.
        auto *share = new QGroupBox(tr("Share-safe copy"), this);
        auto *shareLayout = new QVBoxLayout(share);
        m_hidePartNumbers = new QCheckBox(tr("Hide part &numbers (connectors, terminals, seals, cables, BOM)"), share);
        m_hidePartNumbers->setChecked(saved.hidePartNumbers);
        m_hidePartNumbers->setToolTip(tr("The harness's own part number in the title block has its own box"));
        shareLayout->addWidget(m_hidePartNumbers);
        m_hideHarnessPartNumber = new QCheckBox(tr("Hide the &harness part number (title block)"), share);
        m_hideHarnessPartNumber->setChecked(saved.hideHarnessPartNumber);
        m_hideHarnessPartNumber->setToolTip(tr("Leaves the Part number field of every sheet's title block empty"));
        m_hideManufacturers = new QCheckBox(tr("Hide &manufacturer names"), share);
        m_hideManufacturers->setChecked(saved.hideManufacturers);
        // One row for both (the dialog stays under 600 px tall).
        auto *namesRow = new QHBoxLayout;
        namesRow->addWidget(m_hideManufacturers);
        namesRow->addWidget(m_hideHarnessPartNumber);
        namesRow->addStretch();
        shareLayout->addLayout(namesRow);
        m_hideLengths = new QCheckBox(tr("Hide &lengths (layout dimensions, cut lengths, BOM lengths)"), share);
        m_hideLengths->setChecked(saved.hideLengths);
        shareLayout->addWidget(m_hideLengths);
        m_notice = new QCheckBox(tr("Add a n&otice under each sheet's heading:"), share);
        m_notice->setChecked(saved.notice);
        shareLayout->addWidget(m_notice);
        m_noticeText = new QLineEdit(saved.noticeText, share);
        m_noticeText->setAccessibleName(tr("Notice text"));
        m_noticeText->setToolTip(tr("{year} is this year; {company} is the harness's copyright owner (Harness panel), "
                                    "else the company name in Edit > Preferences > Printing. With neither, the "
                                    "copyright part is left out."));
        m_noticeText->setEnabled(saved.notice);
        connect(m_notice, &QCheckBox::toggled, m_noticeText, &QWidget::setEnabled);
        shareLayout->addWidget(m_noticeText);
        layout->addWidget(share);
        for (QCheckBox *box : choiceBoxes())
            connect(box, &QCheckBox::toggled, this, &ExportOptionsDialog::refreshPresets);
        connect(m_noticeText, &QLineEdit::textChanged, this, &ExportOptionsDialog::refreshPresets);
        refreshPresets();
    }
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
    m_ok = buttons->button(QDialogButtonBox::Ok);
    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    layout->addWidget(buttons);
    updateOk();
}

QList<QCheckBox *> ExportOptionsDialog::choiceBoxes() const
{
    return {m_layout, m_schematic, m_cutList, m_suppliedWires, m_pinouts, m_bom, m_schematicOverview, m_revisions, m_tooling, m_connectorViews, m_notes, m_titleDescription, m_flagNotes, m_balloons,
            m_hidePartNumbers, m_hideHarnessPartNumber, m_hideManufacturers, m_hideLengths, m_notice};
}

std::vector<ExportOptionsDialog::Preset> ExportOptionsDialog::presets()
{
    std::vector<Preset> result;
    const PdfExportOptions full;
    result.push_back({tr("Full build package"), choicesOf(full), true});
    PdfExportOptions review;
    review.layout = review.cutList = review.pinouts = review.bom = review.revisions = false;
    review.connectorViews = review.tooling = false;
    review.hidePartNumbers = review.hideManufacturers = review.hideLengths = review.notice = true;
    result.push_back({tr("Customer review"), choicesOf(review), true});
    PdfExportOptions quote;
    quote.schematic = quote.cutList = quote.pinouts = quote.revisions = false;
    quote.connectorViews = quote.tooling = false;
    quote.bom = true;
    result.push_back({tr("Supplier quote"), choicesOf(quote), true});
    const QVariantMap mine = QSettings().value(QLatin1StringView(kPresetsKey)).toMap();
    for (auto it = mine.begin(); it != mine.end(); ++it) // QVariantMap: sorted by name
        result.push_back({it.key(), it.value().toMap(), false});
    return result;
}

QVariantMap ExportOptionsDialog::choicesOf(const PdfExportOptions &o)
{
    return {{u"layout"_s, o.layout},
            {u"schematic"_s, o.schematic},
            {u"cutList"_s, o.cutList},
            {u"suppliedWires"_s, o.suppliedWires},
            {u"pinouts"_s, o.pinouts},
            {u"bom"_s, o.bom},
            {u"schematicOverview"_s, o.schematicOverview},
            {u"revisions"_s, o.revisions},
            {u"tooling"_s, o.tooling},
            {u"connectorViews"_s, o.connectorViews},
            {u"description"_s, o.description},
            {u"titleDescription"_s, o.titleDescription},
            {u"flagNotes"_s, o.flagNotes},
            {u"balloons"_s, o.balloons},
            {u"hidePartNumbers"_s, o.hidePartNumbers},
            {u"hideManufacturers"_s, o.hideManufacturers},
            {u"hideLengths"_s, o.hideLengths},
            {u"hideHarnessPartNumber"_s, o.hideHarnessPartNumber},
            {u"notice"_s, o.notice},
            {u"noticeText"_s, o.noticeText.trimmed().isEmpty() ? defaultNoticeText() : o.noticeText}};
}

void ExportOptionsDialog::applyChoices(const QVariantMap &c, PdfExportOptions &o)
{
    auto flag = [&](const QString &key, bool &field) {
        if (c.contains(key))
            field = c.value(key).toBool();
    };
    flag(u"layout"_s, o.layout);
    flag(u"schematic"_s, o.schematic);
    flag(u"cutList"_s, o.cutList);
    // A preset saved before the box: the Supplied table was always printed.
    o.suppliedWires = c.value(u"suppliedWires"_s, true).toBool();
    flag(u"pinouts"_s, o.pinouts);
    flag(u"bom"_s, o.bom);
    // A preset saved before the box prints as it did then.
    o.schematicOverview = c.value(u"schematicOverview"_s, true).toBool();
    // A preset saved before the box prints as it did then.
    o.revisions = c.value(u"revisions"_s, false).toBool();
    // A preset saved before the box prints as it did then.
    o.tooling = c.value(u"tooling"_s, false).toBool();
    // A preset saved before the box prints as it did then.
    o.connectorViews = c.value(u"connectorViews"_s, false).toBool();
    flag(u"description"_s, o.description);
    // A preset saved before Phase 11 has no titleDescription: Description then meant both
    // places, so it keeps printing both.
    if (c.contains(u"description"_s) && !c.contains(u"titleDescription"_s))
        o.titleDescription = o.description;
    flag(u"titleDescription"_s, o.titleDescription);
    flag(u"flagNotes"_s, o.flagNotes);
    flag(u"balloons"_s, o.balloons);
    flag(u"hidePartNumbers"_s, o.hidePartNumbers);
    flag(u"hideManufacturers"_s, o.hideManufacturers);
    flag(u"hideLengths"_s, o.hideLengths);
    flag(u"hideHarnessPartNumber"_s, o.hideHarnessPartNumber); // older presets: off
    flag(u"notice"_s, o.notice);
    if (c.contains(u"noticeText"_s))
        o.noticeText = c.value(u"noticeText"_s).toString();
}

void ExportOptionsDialog::setChoices(const PdfExportOptions &o)
{
    m_settingChoices = true;
    m_layout->setChecked(o.layout);
    m_schematic->setChecked(o.schematic);
    m_cutList->setChecked(o.cutList);
    m_suppliedWires->setChecked(o.suppliedWires);
    m_pinouts->setChecked(o.pinouts);
    m_bom->setChecked(o.bom);
    m_schematicOverview->setChecked(o.schematicOverview);
    m_revisions->setChecked(o.revisions);
    m_tooling->setChecked(o.tooling);
    m_connectorViews->setChecked(o.connectorViews);
    m_notes->setChecked(o.description);
    m_titleDescription->setChecked(o.titleDescription);
    m_flagNotes->setChecked(o.flagNotes);
    m_balloons->setChecked(o.balloons);
    m_hidePartNumbers->setChecked(o.hidePartNumbers);
    m_hideManufacturers->setChecked(o.hideManufacturers);
    m_hideLengths->setChecked(o.hideLengths);
    m_hideHarnessPartNumber->setChecked(o.hideHarnessPartNumber);
    m_notice->setChecked(o.notice);
    m_noticeText->setText(o.noticeText.trimmed().isEmpty() ? defaultNoticeText() : o.noticeText);
    m_settingChoices = false;
    refreshPresets();
    updateOk();
}

QString ExportOptionsDialog::currentPreset() const
{
    if (!m_layout)
        return {};
    PdfExportOptions now;
    applyTo(now);
    const QVariantMap mine = choicesOf(now);
    for (const Preset &p : presets()) {
        PdfExportOptions theirs;
        applyChoices(p.choices, theirs);
        if (choicesOf(theirs) == mine)
            return p.name;
    }
    return {};
}

bool ExportOptionsDialog::selectPreset(const QString &name)
{
    for (const Preset &p : presets()) {
        if (p.name == name) {
            PdfExportOptions o;
            applyChoices(p.choices, o);
            setChoices(o);
            return true;
        }
    }
    return false;
}

bool ExportOptionsDialog::savePresetAs(const QString &rawName, QString *error)
{
    const QString name = rawName.trimmed();
    for (const Preset &p : presets()) {
        if (p.builtIn && p.name.compare(name, Qt::CaseInsensitive) == 0) {
            *error = tr("\"%1\" is a built-in preset. Choose another name.").arg(name);
            return false;
        }
    }
    if (name.isEmpty()) {
        *error = tr("Enter a name for the preset.");
        return false;
    }
    PdfExportOptions now;
    applyTo(now);
    QSettings settings;
    QVariantMap mine = settings.value(QLatin1StringView(kPresetsKey)).toMap();
    mine.insert(name, choicesOf(now));
    settings.setValue(QLatin1StringView(kPresetsKey), mine);
    refreshPresets();
    return true;
}

bool ExportOptionsDialog::renamePreset(const QString &from, const QString &rawTo, QString *error)
{
    QSettings settings;
    QVariantMap mine = settings.value(QLatin1StringView(kPresetsKey)).toMap();
    if (!mine.contains(from)) {
        *error = tr("Only your own presets can be renamed.");
        return false;
    }
    const QString to = rawTo.trimmed();
    if (to == from)
        return true;
    for (const Preset &p : presets()) {
        if (p.name.compare(to, Qt::CaseInsensitive) == 0 && p.name != from) {
            *error = tr("There is already a preset called \"%1\".").arg(to);
            return false;
        }
    }
    if (to.isEmpty()) {
        *error = tr("Enter a name for the preset.");
        return false;
    }
    mine.insert(to, mine.take(from));
    settings.setValue(QLatin1StringView(kPresetsKey), mine);
    refreshPresets();
    return true;
}

bool ExportOptionsDialog::deletePreset(const QString &name)
{
    QSettings settings;
    QVariantMap mine = settings.value(QLatin1StringView(kPresetsKey)).toMap();
    if (!mine.remove(name))
        return false; // built-in or unknown
    settings.setValue(QLatin1StringView(kPresetsKey), mine);
    refreshPresets();
    return true;
}

void ExportOptionsDialog::refreshPresets()
{
    if (!m_preset || m_settingChoices)
        return;
    const QString current = currentPreset();
    const QSignalBlocker block(m_preset);
    m_preset->clear();
    if (current.isEmpty())
        m_preset->addItem(tr("Custom"), QString());
    bool own = false;
    for (const Preset &p : presets()) {
        m_preset->addItem(p.name, p.name);
        if (p.name == current)
            own = !p.builtIn;
    }
    m_preset->setCurrentIndex(std::max(0, m_preset->findData(current)));
    m_renamePreset->setEnabled(own);
    m_deletePreset->setEnabled(own);
}

void ExportOptionsDialog::setCurrentSheet(const QString &sheetName)
{
    if (!m_sheetsBox)
        return;
    m_currentSheetMode = true;
    m_presetRow->setVisible(false);
    m_sheetsBox->setVisible(false);
    m_currentSheet->setText(tr("Prints the sheet on screen: <b>%1</b>").arg(sheetName.toHtmlEscaped()));
    m_currentSheet->setVisible(true);
    adjustSize();
    updateOk();
}

void ExportOptionsDialog::updateOk()
{
    if (!m_layout)
        return;
    if (m_currentSheetMode) {
        m_ok->setEnabled(true);
        return;
    }
    PdfExportOptions chosen;
    applyTo(chosen);
    m_ok->setEnabled(chosen.anySheet());
    m_noSheets->setVisible(!chosen.anySheet());
}

QPageSize::PageSizeId ExportOptionsDialog::pageSize() const
{
    return m_pageSize ? QPageSize::PageSizeId(m_pageSize->currentData().toInt()) : QPageSize::Letter;
}

void ExportOptionsDialog::applyTo(PdfExportOptions &options) const
{
    if (m_notes) {
        options.description = m_notes->isChecked();
        options.titleDescription = m_titleDescription->isChecked();
    }
    if (m_bom)
        options.bom = m_bom->isChecked();
    if (m_flagNotes)
        options.flagNotes = m_flagNotes->isChecked();
    if (m_balloons)
        options.balloons = m_balloons->isChecked();
    if (m_hidePartNumbers) {
        options.hidePartNumbers = m_hidePartNumbers->isChecked();
        options.hideManufacturers = m_hideManufacturers->isChecked();
        options.hideLengths = m_hideLengths->isChecked();
        options.hideHarnessPartNumber = m_hideHarnessPartNumber->isChecked();
        options.notice = m_notice->isChecked();
        options.noticeText = m_noticeText->text().trimmed().isEmpty() ? defaultNoticeText() : m_noticeText->text();
    }
    if (m_layout) {
        options.layout = m_layout->isChecked();
        options.schematic = m_schematic->isChecked();
        options.cutList = m_cutList->isChecked();
        options.suppliedWires = m_suppliedWires->isChecked();
        options.pinouts = m_pinouts->isChecked();
        options.connectorViews = m_connectorViews->isChecked();
        options.tooling = m_tooling->isChecked();
        options.revisions = m_revisions->isChecked();
        options.schematicOverview = m_schematicOverview->isChecked();
    }
}

void ExportOptionsDialog::save() const
{
    QSettings settings;
    if (m_pageSize)
        settings.setValue(QLatin1StringView(kPageSizeKey), int(pageSize()));
    if (m_notes) {
        settings.setValue(QLatin1StringView(kNotesKey), m_notes->isChecked());
        settings.setValue(QLatin1StringView(kTitleDescriptionKey), m_titleDescription->isChecked());
    }
    if (m_bom)
        settings.setValue(QLatin1StringView(kBomKey), m_bom->isChecked());
    if (m_flagNotes)
        settings.setValue(QLatin1StringView(kFlagNotesKey), m_flagNotes->isChecked());
    if (m_balloons)
        settings.setValue(QLatin1StringView(kBalloonsKey), m_balloons->isChecked());
    if (m_hidePartNumbers) {
        settings.setValue(QLatin1StringView(kHidePartNumbersKey), m_hidePartNumbers->isChecked());
        settings.setValue(QLatin1StringView(kHideManufacturersKey), m_hideManufacturers->isChecked());
        settings.setValue(QLatin1StringView(kHideLengthsKey), m_hideLengths->isChecked());
        settings.setValue(QLatin1StringView(kHideHarnessPartNumberKey), m_hideHarnessPartNumber->isChecked());
        settings.setValue(QLatin1StringView(kNoticeKey), m_notice->isChecked());
        settings.setValue(QLatin1StringView(kNoticeTextKey), m_noticeText->text());
    }
    if (m_layout) {
        settings.setValue(QLatin1StringView(kLayoutKey), m_layout->isChecked());
        settings.setValue(QLatin1StringView(kSchematicKey), m_schematic->isChecked());
        settings.setValue(QLatin1StringView(kCutListKey), m_cutList->isChecked());
        settings.setValue(QLatin1StringView(kSuppliedWiresKey), m_suppliedWires->isChecked());
        settings.setValue(QLatin1StringView(kPinoutsKey), m_pinouts->isChecked());
        settings.setValue(QLatin1StringView(kConnectorViewsKey), m_connectorViews->isChecked());
        settings.setValue(QLatin1StringView(kToolingKey), m_tooling->isChecked());
        settings.setValue(QLatin1StringView(kRevisionsKey), m_revisions->isChecked());
        settings.setValue(QLatin1StringView(kSchematicOverviewKey), m_schematicOverview->isChecked());
    }
}

void ExportOptionsDialog::accept()
{
    if (m_ok && !m_ok->isEnabled())
        return; // no sheet chosen (Enter with OK disabled)
    save();
    QDialog::accept();
}

void ExportOptionsDialog::applyTitleBlockPreferences(PdfExportOptions &options)
{
    const QString path = preferences::titleBlockLogoPath();
    options.logo = path.isEmpty() ? QImage() : QImage(path);
    options.companyText = preferences::titleBlockText();
    options.companyName = preferences::companyName();
}

void ExportOptionsDialog::applySaved(PdfExportOptions &options)
{
    const QSettings settings;
    // The key of 0.1.3's first "Notes box" check box: a choice made then carries over.
    options.description = settings.value(QLatin1StringView(kNotesKey), PdfExportOptions{}.description).toBool();
    // Phase 11: the title-block row became its own choice, off by default. Someone who saved
    // the Description choice before (it then meant both places) keeps what they had.
    options.titleDescription =
        settings.value(QLatin1StringView(kTitleDescriptionKey),
                       settings.contains(QLatin1StringView(kNotesKey)) ? options.description
                                                                        : PdfExportOptions{}.titleDescription)
            .toBool();
    options.bom = settings.value(QLatin1StringView(kBomKey), PdfExportOptions{}.bom).toBool();
    options.flagNotes = settings.value(QLatin1StringView(kFlagNotesKey), PdfExportOptions{}.flagNotes).toBool();
    options.balloons = settings.value(QLatin1StringView(kBalloonsKey), PdfExportOptions{}.balloons).toBool();
    options.layout = settings.value(QLatin1StringView(kLayoutKey), PdfExportOptions{}.layout).toBool();
    options.schematic = settings.value(QLatin1StringView(kSchematicKey), PdfExportOptions{}.schematic).toBool();
    options.cutList = settings.value(QLatin1StringView(kCutListKey), PdfExportOptions{}.cutList).toBool();
    options.suppliedWires = settings.value(QLatin1StringView(kSuppliedWiresKey), true).toBool();
    options.pinouts = settings.value(QLatin1StringView(kPinoutsKey), PdfExportOptions{}.pinouts).toBool();
    options.schematicOverview = settings.value(QLatin1StringView(kSchematicOverviewKey), PdfExportOptions{}.schematicOverview).toBool();
    options.revisions = settings.value(QLatin1StringView(kRevisionsKey), PdfExportOptions{}.revisions).toBool();
    options.tooling = settings.value(QLatin1StringView(kToolingKey), PdfExportOptions{}.tooling).toBool();
    options.connectorViews = settings.value(QLatin1StringView(kConnectorViewsKey), PdfExportOptions{}.connectorViews).toBool();
    options.hidePartNumbers = settings.value(QLatin1StringView(kHidePartNumbersKey), false).toBool();
    options.hideManufacturers = settings.value(QLatin1StringView(kHideManufacturersKey), false).toBool();
    options.hideLengths = settings.value(QLatin1StringView(kHideLengthsKey), false).toBool();
    options.hideHarnessPartNumber = settings.value(QLatin1StringView(kHideHarnessPartNumberKey), false).toBool();
    options.notice = settings.value(QLatin1StringView(kNoticeKey), false).toBool();
    options.noticeText = settings.value(QLatin1StringView(kNoticeTextKey)).toString();
    if (options.noticeText.trimmed().isEmpty())
        options.noticeText = defaultNoticeText();
    // Settings left with no sheet at all (edited by hand): the full package rather than nothing.
    if (!options.anySheet()) {
        const PdfExportOptions defaults;
        options.layout = defaults.layout;
        options.schematic = defaults.schematic;
        options.cutList = defaults.cutList;
        options.pinouts = defaults.pinouts;
    }
}

} // namespace tbh::app
