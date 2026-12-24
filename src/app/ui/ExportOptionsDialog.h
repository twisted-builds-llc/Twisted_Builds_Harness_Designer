// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

// Options asked before exporting or printing sheets: the page size (PDF export) and which
// sections the build package includes. The choices are remembered (QSettings "export/...").

#include "print/PdfExport.h"

#include <QDialog>
#include <QPageSize>
#include <QVariantMap>

#include <vector>

class QCheckBox;
class QComboBox;
class QLabel;
class QLineEdit;
class QPushButton;

namespace tbh::app {

class ExportOptionsDialog : public QDialog
{
    Q_OBJECT

public:
    // `pageSize`: show the page size list, starting at that size. `sections`: show the
    // build package's section check boxes (not for the cut list alone).
    ExportOptionsDialog(const QString &title, std::optional<QPageSize::PageSizeId> pageSize, bool sections,
                        QWidget *parent = nullptr);

    QPageSize::PageSizeId pageSize() const;
    // The section choices into `options`.
    void applyTo(PdfExportOptions &options) const;
    // Remembers the choices (page size and sections). Called on accept().
    void save() const;
    void accept() override;

    // The remembered section choices into `options` (defaults: today's sheets).
    static void applySaved(PdfExportOptions &options);
    // The title block logo and text from Preferences into `options` (a logo file that cannot
    // be read is left out).
    static void applyTitleBlockPreferences(PdfExportOptions &options);

    // Phase 9 E, Export / Print Current Sheet: no sheet choices or presets; says which sheet
    // prints (`sheetName`). The page size, On the sheets and Share-safe copy stay.
    void setCurrentSheet(const QString &sheetName);

    // Phase 9 C: presets, named sets of the dialog's choices (sheets, On the sheets,
    // Share-safe copy; not the page size). Built in: Full build package (the defaults),
    // Customer review (the schematic alone, every share-safe option), Supplier quote (layout
    // and BOM). The user's own are kept in the app settings ("export/presets"), never in a
    // harness file.
    struct Preset {
        QString name;
        QVariantMap choices;
        bool builtIn = false;
    };
    static std::vector<Preset> presets(); // built-in first, then the user's by name
    static QVariantMap choicesOf(const PdfExportOptions &options);
    static void applyChoices(const QVariantMap &choices, PdfExportOptions &options);
    // The preset whose choices are the dialog's now ("" = none: Custom).
    QString currentPreset() const;
    // Sets the boxes to preset `name`; false if there is none.
    bool selectPreset(const QString &name);
    // The user's presets. False with `*error` set for an empty name or a built-in one.
    bool savePresetAs(const QString &name, QString *error);
    bool renamePreset(const QString &from, const QString &to, QString *error);
    bool deletePreset(const QString &name);

private:
    QComboBox *m_pageSize = nullptr;
    void updateOk();
    void setChoices(const PdfExportOptions &options);
    void refreshPresets();
    QList<QCheckBox *> choiceBoxes() const;

    QCheckBox *m_notes = nullptr;
    QCheckBox *m_bom = nullptr;
    QCheckBox *m_flagNotes = nullptr;
    QCheckBox *m_titleDescription = nullptr;
    QCheckBox *m_balloons = nullptr;
    // Phase 9 A: which sheets the build package has (with m_bom).
    QCheckBox *m_layout = nullptr;
    QCheckBox *m_schematic = nullptr;
    QCheckBox *m_cutList = nullptr;
    QCheckBox *m_suppliedWires = nullptr; // Dale (#16): the Supplied (pre-made) table
    QCheckBox *m_pinouts = nullptr;
    QCheckBox *m_connectorViews = nullptr;
    QCheckBox *m_tooling = nullptr;
    QCheckBox *m_revisions = nullptr;
    QCheckBox *m_schematicOverview = nullptr;
    QLabel *m_noSheets = nullptr;
    // Phase 9 D: share-safe copies.
    QCheckBox *m_hidePartNumbers = nullptr;
    QCheckBox *m_hideHarnessPartNumber = nullptr;
    QCheckBox *m_hideManufacturers = nullptr;
    QCheckBox *m_hideLengths = nullptr;
    QCheckBox *m_notice = nullptr;
    QLineEdit *m_noticeText = nullptr;
    QComboBox *m_preset = nullptr;
    QPushButton *m_renamePreset = nullptr;
    QPushButton *m_deletePreset = nullptr;
    bool m_settingChoices = false;
    QWidget *m_presetRow = nullptr;
    QWidget *m_sheetsBox = nullptr;
    QLabel *m_currentSheet = nullptr;
    bool m_currentSheetMode = false;
    QPushButton *m_ok = nullptr;
};

} // namespace tbh::app
