// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "model/Harness.h"

#include <QDialog>

class QCheckBox;
class QComboBox;
class QDoubleSpinBox;
class QLineEdit;
class QPlainTextEdit;
class QSpinBox;

namespace tbh {
struct Library;
}

namespace tbh::app {

class LibraryFoldersBox;
class SpliceCoveringEditor;

// Edit > Preferences. Settings here persist across sessions.
class PreferencesDialog : public QDialog
{
    Q_OBJECT

public:
    // `library`: the sleeving entries offered for the new-splice covering (nullptr = none).
    explicit PreferencesDialog(QWidget *parent = nullptr, const Library *library = nullptr);

    void accept() override;

private:
    QComboBox *m_defaultUnits;
    QSpinBox *m_autosave;
    QComboBox *m_panInput;
    QCheckBox *m_wheelPans;
    QCheckBox *m_circuitSuggestions;
    QLineEdit *m_suggestionDefaults;
    QCheckBox *m_alwaysShowPanels;
    QCheckBox *m_checkParts;
    QSpinBox *m_newWireSpacing = nullptr;
    QSpinBox *m_maxIdents = nullptr;
    QComboBox *m_wireColorDisplay;
    QComboBox *m_bomTextSize;
    QComboBox *m_bomWindowTextSize;
    QCheckBox *m_rememberColumnWidths;
    QLineEdit *m_logo;
    QPlainTextEdit *m_titleBlockText;
    QLineEdit *m_companyName = nullptr;
    LibraryFoldersBox *m_libraries;
    SpliceCoveringEditor *m_spliceCovering = nullptr;
    // #16: the slack warning of supplied wires crimped at both ends (Pre-made Parts tab).
    QCheckBox *m_slackWarning = nullptr;
    QSpinBox *m_slackPercent = nullptr;
    QDoubleSpinBox *m_slackMin = nullptr;
    Units m_slackUnits = Units::Inches;
    bool m_librariesChanged = false;

public:
    // After OK: whether the parts library list or the writable choice changed (the libraries
    // need reading again).
    bool librariesChanged() const { return m_librariesChanged; }
};

} // namespace tbh::app
