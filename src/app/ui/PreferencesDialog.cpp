// SPDX-License-Identifier: GPL-3.0-or-later
#include "ui/PreferencesDialog.h"
#include "ui/properties/SpliceCoveringEditor.h"

#include "ui/LibraryFoldersBox.h"

#include "Preferences.h"
#include "ui/TextSizeCombo.h"
#include "ui/UnitsCombo.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QFileDialog>
#include <QHBoxLayout>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QFormLayout>
#include <QLabel>
#include <QLineEdit>
#include <QDoubleSpinBox>
#include <QSpinBox>
#include <QTabWidget>
#include <QVBoxLayout>

namespace tbh::app {

PreferencesDialog::PreferencesDialog(QWidget *parent, const Library *library)
    : QDialog(parent)
    , m_defaultUnits(new QComboBox(this))
    , m_autosave(new QSpinBox(this))
    , m_panInput(new QComboBox(this))
    , m_wheelPans(new QCheckBox(tr("Scroll &wheel pans (Ctrl+wheel or pinch zooms)"), this))
    , m_circuitSuggestions(new QCheckBox(tr("&Suggest circuit text while typing"), this))
    , m_suggestionDefaults(new QLineEdit(this))
    , m_alwaysShowPanels(new QCheckBox(tr("Always show the Project, Properties and Problems &panels at startup"), this))
    , m_checkParts(new QCheckBox(tr("&Check terminals, seals and plugs against the parts library"), this))
    , m_wireColorDisplay(new QComboBox(this))
    , m_bomTextSize(new QComboBox(this))
    , m_bomWindowTextSize(new QComboBox(this))
    , m_rememberColumnWidths(new QCheckBox(tr("Remember table column &widths I drag"), this))
    , m_logo(new QLineEdit(this))
    , m_titleBlockText(new QPlainTextEdit(this))
{
    setWindowTitle(tr("Preferences"));
    fillUnitsCombo(m_defaultUnits);
    setComboUnits(m_defaultUnits, preferences::defaultUnits());

    auto *form = new QFormLayout;
    form->addRow(tr("Default &units for new harnesses:"), m_defaultUnits);
    m_autosave->setRange(0, 60);
    m_autosave->setSuffix(tr(" min"));
    m_autosave->setSpecialValueText(tr("Off"));
    m_autosave->setValue(preferences::autosaveMinutes());
    m_autosave->setToolTip(tr("How often unsaved changes are saved to a recovery file, so they can be "
                              "recovered if the application closes unexpectedly."));
    form->addRow(tr("&Autosave for recovery every:"), m_autosave);
    m_panInput->addItem(tr("Middle-button drag"), int(preferences::PanInput::MiddleDrag));
    m_panInput->addItem(tr("Right-button drag (right-click still opens the menu)"),
                        int(preferences::PanInput::RightDrag));
    m_panInput->addItem(tr("Hold Space + left drag"), int(preferences::PanInput::SpaceDrag));
    m_panInput->setCurrentIndex(m_panInput->findData(int(preferences::panInput())));
    m_panInput->setToolTip(tr("How to pan the schematic and layout. A middle-button drag always pans."));
    form->addRow(tr("&Pan the canvas with:"), m_panInput);
    m_wheelPans->setChecked(preferences::wheelPans());
    m_wheelPans->setToolTip(tr("For touchpads: two-finger scrolling moves the view instead of "
                               "zooming."));
    form->addRow(m_wheelPans);
    m_circuitSuggestions->setChecked(preferences::circuitSuggestions());
    m_circuitSuggestions->setToolTip(tr("While you type a pin's circuit text, a list offers the quick "
                                        "choices below and the texts already used in the harness."));
    form->addRow(m_circuitSuggestions);
    m_suggestionDefaults->setText(preferences::circuitSuggestionDefaults().join(QStringLiteral(", ")));
    m_suggestionDefaults->setToolTip(tr("Comma separated, offered first."));
    m_suggestionDefaults->setEnabled(m_circuitSuggestions->isChecked());
    connect(m_circuitSuggestions, &QCheckBox::toggled, m_suggestionDefaults, &QWidget::setEnabled);
    form->addRow(tr("&Quick choices:"), m_suggestionDefaults);
    m_alwaysShowPanels->setChecked(preferences::alwaysShowPanels());
    m_alwaysShowPanels->setToolTip(tr("When unchecked, the panels open as you left them when the "
                                      "application last closed."));
    form->addRow(m_alwaysShowPanels);
    m_checkParts->setChecked(preferences::checkParts());
    m_checkParts->setToolTip(tr("Warns when a library terminal or seal does not suit its wire's size or "
                                "insulation, or a part is not listed for its housing. Parts that are not "
                                "in the library are never checked."));
    form->addRow(m_checkParts);
    // #14: new schematic wires beside, not on, another wire's vertical run.
    m_newWireSpacing = new QSpinBox(this);
    m_newWireSpacing->setRange(0, preferences::kMaxNewWireSpacing);
    m_newWireSpacing->setSpecialValueText(tr("Off"));
    m_newWireSpacing->setValue(preferences::newWireSpacing());
    m_newWireSpacing->setAccessibleName(tr("New wire spacing"));
    m_newWireSpacing->setToolTip(tr("A wire you draw on the schematic whose vertical part would lie on another "
                                    "wire's is moved over by this much. Wires already drawn do not move."));
    form->addRow(tr("Space &new schematic wires apart (grid steps):"), m_newWireSpacing);
    m_maxIdents = new QSpinBox(this); // #29
    m_maxIdents->setRange(1, kMaxIdentsPerEnd);
    m_maxIdents->setValue(preferences::maxIdents());
    m_maxIdents->setAccessibleName(tr("Ident markers per wire end in new harnesses"));
    m_maxIdents->setToolTip(tr("The most ident markers (colored sleeves that spell the circuit number) one end of a "
                               "wire may have, in harnesses you start from now on. Change it for the open harness "
                               "in its Properties, with nothing selected."));
    form->addRow(tr("&Ident markers per wire end (new harnesses):"), m_maxIdents);

    // The Printing tab: BOM tables, table columns and the printed title block.
    QFormLayout *general = form;
    form = new QFormLayout;
    m_wireColorDisplay->addItem(tr("Color swatch"), int(preferences::WireColorDisplay::Swatch));
    m_wireColorDisplay->addItem(tr("Color swatch and tinted rows"), int(preferences::WireColorDisplay::TintedRows));
    m_wireColorDisplay->addItem(tr("Text only"), int(preferences::WireColorDisplay::Off));
    m_wireColorDisplay->setCurrentIndex(m_wireColorDisplay->findData(int(preferences::wireColorDisplay())));
    m_wireColorDisplay->setToolTip(tr("How wire colors show in the BOM wire and cut list tables. Tinted rows "
                                      "are easy to tell apart from across the bench."));
    m_wireColorDisplay->setObjectName(QStringLiteral("wireColorDisplay"));
    form->addRow(tr("BOM wire &colors:"), m_wireColorDisplay);
    fillTextSizeCombo(m_bomTextSize);
    fillTextSizeCombo(m_bomWindowTextSize);
    setComboTextSize(m_bomTextSize, preferences::bomTextSize());
    setComboTextSize(m_bomWindowTextSize, preferences::bomWindowTextSize());
    m_bomTextSize->setObjectName(QStringLiteral("bomTextSize"));
    m_bomWindowTextSize->setObjectName(QStringLiteral("bomWindowTextSize"));
    m_bomTextSize->setToolTip(tr("Text size of the BOM tables. The Text size list on the BOM tab changes it "
                                 "too."));
    m_bomWindowTextSize->setToolTip(tr("Text size of the BOM when it is in a window of its own, for example on "
                                       "a second screen across the bench."));
    form->addRow(tr("BOM &text size:"), m_bomTextSize);
    form->addRow(tr("BOM text size in its own &window:"), m_bomWindowTextSize);
    m_rememberColumnWidths->setChecked(preferences::rememberColumnWidths());
    m_rememberColumnWidths->setObjectName(QStringLiteral("rememberColumnWidths"));
    m_rememberColumnWidths->setToolTip(tr("When unchecked, table columns fit their text. Drag a column "
                                          "header to reorder columns; right-click it to hide, show or "
                                          "reset them."));
    form->addRow(m_rememberColumnWidths);

    // Printing: company logo and boilerplate in the title block of every printed sheet.
    m_logo->setText(preferences::titleBlockLogoPath());
    m_logo->setPlaceholderText(tr("No logo"));
    m_logo->setAccessibleName(tr("Title block logo file"));
    m_logo->setToolTip(tr("A PNG or JPEG image printed at the left of a row at the top of every sheet's title "
                          "block, scaled to fit 0.5 in tall."));
    auto *browse = new QPushButton(tr("&Browse..."), this);
    connect(browse, &QPushButton::clicked, this, [this] {
        const QString path = QFileDialog::getOpenFileName(this, tr("Title Block Logo"), m_logo->text(),
                                                          tr("Images (*.png *.jpg *.jpeg)"));
        if (!path.isEmpty())
            m_logo->setText(path);
    });
    auto *clear = new QPushButton(tr("Clea&r"), this);
    connect(clear, &QPushButton::clicked, m_logo, &QLineEdit::clear);
    auto *logoRow = new QHBoxLayout;
    logoRow->addWidget(m_logo, 1);
    logoRow->addWidget(browse);
    logoRow->addWidget(clear);
    auto *logoLabel = new QLabel(tr("Title block l&ogo:"), this);
    logoLabel->setBuddy(m_logo); // a row holding a layout gets no buddy of its own
    form->addRow(logoLabel, logoRow);
    m_titleBlockText->setPlainText(preferences::titleBlockText());
    m_titleBlockText->setAccessibleName(tr("Title block text"));
    m_titleBlockText->setPlaceholderText(tr("e.g. company name, address, \"Proprietary\" (up to 3 lines)"));
    m_titleBlockText->setToolTip(tr("Printed beside the logo at the top of every sheet's title block. The first 3 "
                                    "lines are used."));
    m_titleBlockText->setTabChangesFocus(true);
    m_titleBlockText->setFixedHeight(QFontMetrics(m_titleBlockText->font()).lineSpacing() * 3 + 12);
    form->addRow(tr("Title block te&xt:"), m_titleBlockText);
    m_companyName = new QLineEdit(preferences::companyName(), this);
    m_companyName->setPlaceholderText(tr("e.g. your business name"));
    m_companyName->setToolTip(tr("The copyright owner in the footer of shared copies (export options), for "
                                 "designs that do not name their own in Harness > Copyright owner. Leave empty "
                                 "for no copyright line."));
    form->addRow(tr("Compan&y name (copyright):"), m_companyName);
    auto *hint = new QLabel(tr("Each harness file keeps its own units; change them in the "
                               "harness properties."),
                            this);
    hint->setWordWrap(true);
    hint->setEnabled(false);

    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);

    auto *layout = new QVBoxLayout(this);
    auto *tabs = new QTabWidget(this);
    auto page = [&](QLayout *content, QWidget *extra, const QString &title) {
        auto *widget = new QWidget(tabs);
        auto *pageLayout = new QVBoxLayout(widget);
        pageLayout->addLayout(content);
        if (extra)
            pageLayout->addWidget(extra);
        pageLayout->addStretch();
        tabs->addTab(widget, title);
    };
    page(general, hint, tr("General"));
    page(form, nullptr, tr("Printing"));
    // Splice covering (Phase 12, Dale): what new splices get; each splice can be changed.
    m_spliceCovering = new SpliceCoveringEditor(tr("New splice "), this);
    m_spliceCovering->setUnits(preferences::defaultUnits());
    m_spliceCovering->setLibrary(library);
    m_spliceCovering->setCovering(preferences::newSpliceCovering());
    auto *splicesHint = new QLabel(tr("New splices get this covering. Change it on any splice in its properties; "
                                      "splices already drawn keep theirs."),
                                   this);
    splicesHint->setWordWrap(true);
    splicesHint->setEnabled(false);
    auto *splicesLayout = new QVBoxLayout;
    splicesLayout->addWidget(m_spliceCovering);
    page(splicesLayout, splicesHint, tr("Splices"));
    // #16 (Dale): the slack warning of fixed-length supplied wires, configurable.
    {
        m_slackUnits = preferences::defaultUnits();
        m_slackWarning = new QCheckBox(tr("&Warn when a patch cord is much longer than its route"), this);
        m_slackWarning->setAccessibleName(tr("Warn about extra slack"));
        m_slackWarning->setToolTip(tr("For supplied wires with contacts crimped on both ends (their length is fixed): "
                                      "a warning in the Problems panel about the extra wire to coil up"));
        m_slackWarning->setChecked(preferences::slackWarning());
        m_slackPercent = new QSpinBox(this);
        m_slackPercent->setAccessibleName(tr("Slack percent"));
        m_slackPercent->setRange(0, 500);
        m_slackPercent->setSuffix(tr(" %"));
        m_slackPercent->setValue(qRound(preferences::slackPercent()));
        m_slackMin = new QDoubleSpinBox(this);
        m_slackMin->setAccessibleName(tr("Slack minimum length"));
        m_slackMin->setDecimals(m_slackUnits == Units::Inches ? 2 : 1);
        m_slackMin->setRange(0, mmToUnits(10000, m_slackUnits));
        m_slackMin->setSuffix(u' ' + unitsSymbol(m_slackUnits));
        m_slackMin->setValue(mmToUnits(preferences::slackMinMm(), m_slackUnits));
        for (QWidget *w : std::initializer_list<QWidget *>{m_slackPercent, m_slackMin}) {
            w->setEnabled(m_slackWarning->isChecked());
            connect(m_slackWarning, &QCheckBox::toggled, w, &QWidget::setEnabled);
        }
        auto *slackForm = new QFormLayout;
        slackForm->addRow(m_slackWarning);
        slackForm->addRow(tr("&Extra more than:"), m_slackPercent);
        slackForm->addRow(tr("&and at least:"), m_slackMin);
        auto *slackHint = new QLabel(tr("Too-short pre-made wires are always an error. A lead with a bare end is "
                                        "trimmed, so a long one is fine."),
                                     this);
        slackHint->setWordWrap(true);
        slackHint->setEnabled(false);
        page(slackForm, slackHint, tr("Pre-made Parts"));
    }
    m_libraries = new LibraryFoldersBox(this);
    m_libraries->setFlat(true);
    m_libraries->setTitle(QString()); // the tab says it
    auto *librariesLayout = new QVBoxLayout;
    librariesLayout->addWidget(m_libraries);
    page(librariesLayout, nullptr, tr("Parts Libraries"));
    layout->addWidget(tabs, 1);
    layout->addWidget(buttons);
}

void PreferencesDialog::accept()
{
    preferences::setDefaultUnits(comboUnits(m_defaultUnits));
    preferences::setAutosaveMinutes(m_autosave->value());
    preferences::setPanInput(preferences::PanInput(m_panInput->currentData().toInt()));
    preferences::setWheelPans(m_wheelPans->isChecked());
    preferences::setCircuitSuggestions(m_circuitSuggestions->isChecked());
    preferences::setAlwaysShowPanels(m_alwaysShowPanels->isChecked());
    preferences::setCheckParts(m_checkParts->isChecked());
    preferences::setNewWireSpacing(m_newWireSpacing->value());
    preferences::setMaxIdents(m_maxIdents->value());
    preferences::setNewSpliceCovering(m_spliceCovering->covering());
    preferences::setSlackWarning(m_slackWarning->isChecked());
    preferences::setSlackPercent(m_slackPercent->value());
    preferences::setSlackMinMm(unitsToMm(m_slackMin->value(), m_slackUnits));
    preferences::setWireColorDisplay(preferences::WireColorDisplay(m_wireColorDisplay->currentData().toInt()));
    preferences::setBomTextSize(comboTextSize(m_bomTextSize));
    preferences::setBomWindowTextSize(comboTextSize(m_bomWindowTextSize));
    preferences::setRememberColumnWidths(m_rememberColumnWidths->isChecked());
    preferences::setTitleBlockLogoPath(m_logo->text());
    preferences::setTitleBlockText(m_titleBlockText->toPlainText());
    preferences::setCompanyName(m_companyName->text());
    QStringList defaults;
    for (const QString &text : m_suggestionDefaults->text().split(u','))
        if (!text.trimmed().isEmpty())
            defaults << text.trimmed();
    preferences::setCircuitSuggestionDefaults(defaults);
    m_librariesChanged = m_libraries->save();
    QDialog::accept();
}

} // namespace tbh::app
