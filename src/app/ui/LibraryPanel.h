// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "io/SupplierCsv.h"
#include "model/FileParts.h"

#include <QTimer>
#include <QWidget>

#include <optional>
#include <vector>

class QLineEdit;
class QListWidget;
class QPushButton;
class QTabWidget;
class QTableWidget;

namespace tbh::app {

class ConnectorPartsPage;
class PinPartsPage;
class BootPartsPage;
class IdentPartsPage;
class CoaxPartsPage;
class SplicePartsPage;
class PricesPage;

// Edits the user's parts library: wire types with outer diameter per gauge, the sleeving
// catalog, connector housings, and terminals, seals and plugs. Edited entries lose their
// "approximate" flag. #44: stays open while the harness is worked on (a dock of the main window);
// nothing is kept until Save.
class LibraryPanel : public QWidget
{
    Q_OBJECT

public:
    LibraryPanel(const Library &library, QWidget *parent = nullptr);

    // As of the last save().
    const Library &library() const { return m_library; }

    // Checks the edits and emits saveRequested(). False, with the reason shown, if one is invalid.
    bool save();
    // Whether something would be lost by closing.
    bool isModified();
    // Shows `library`, dropping the edits. `unsaved`: it could not be written yet, so Save stays on.
    void load(const Library &library, bool unsaved = false);
    // The library changed elsewhere (a price typed on the BOM, a teammate's change read again):
    // shows `library` with the edits made here on top.
    void refresh(const Library &library, bool unsaved = false);

    // Adds the connector parts in CSV `data` (io::readPartsCsv) to the dialog's library and
    // shows them. Returns a summary for the user (what was added, replaced and skipped), or
    // false with the reason in `summary` when nothing could be imported.
    bool importPartsCsv(const QByteArray &data, QString *summary);
    // #7: takes `library`, this one with the parts of a supplier's file (SupplierImportDialog),
    // and keeps those `parts` marked approximate until they are edited.
    void takeSupplierParts(const Library &library, const std::vector<io::SupplierPart> &parts);

    // #7: entries of the other parts libraries (shared folders, or the personal library when
    // a folder is the one edited), shown read-only on an "Other Libraries" tab with the
    // library each comes from. "Copy to <editableName>" copies the selected ones into this
    // dialog's library, where they can be changed. Entries this library already has (same id
    // or part number) are not listed; an entry in several is listed from the first, as merged.
    struct OtherLibrary
    {
        QString name; // shown in the Library column
        Library library;
    };
    void setOtherLibraries(const std::vector<OtherLibrary> &others, const QString &editableName);
    // Copies the entries on these rows of the Other Libraries table (what the button does
    // with the selected rows). Returns false, with the reason shown, if an edit on another
    // tab has to be fixed first.
    bool copyOtherEntries(QList<int> rows);

signals:
    // library() is to be written.
    void saveRequested();
    // The user gave up the edits: call load() with the library as last saved.
    void revertRequested();
    void modifiedChanged(bool modified);

protected:
    bool eventFilter(QObject *watched, QEvent *event) override;
    void showEvent(QShowEvent *event) override;

private:
    // Fills every tab from m_library, keeping the place in each.
    void loadPages();
    // Takes in a refresh() that waited for the panel to be shown, or for an invalid field.
    void takeIncoming();
    void updateButtons();
    void listOthers();
    void importPartsCsvFile();
    void saveCsvTemplate();
    void loadTypes();
    void showType(int index);
    bool storeType(int index, QString *error);
    void loadSleevings();
    bool storeSleevings(QString *error);
    void addOdRow(const WireOuterDiameter &od);
    void addSleevingRow(const Sleeving &sleeving);

    Library m_original; // what an entry is compared with to tell that the user edited it
    Library m_library;
    Library m_loaded;   // as given to load()
    Library m_baseline; // m_library before any edit: what the fields held when loaded
    bool m_unsaved = false; // see load()
    bool m_touched = false; // a key or mouse button was used in the panel since load()
    bool m_shownModified = false;
    struct Incoming
    {
        Library library;
        bool unsaved = false;
    };
    std::optional<Incoming> m_incoming;
    QTimer m_check; // after input: is something modified now?
    QPushButton *m_save = nullptr;
    QPushButton *m_revert = nullptr;
    int m_currentType = -1;
    QListWidget *m_types;
    QLineEdit *m_typeName;
    QTableWidget *m_ods;
    QTableWidget *m_sleevings;
    ConnectorPartsPage *m_connectorParts;
    PinPartsPage *m_pinParts;
    BootPartsPage *m_bootParts;
    IdentPartsPage *m_identParts;
    CoaxPartsPage *m_coaxParts;
    SplicePartsPage *m_spliceParts;
    PricesPage *m_prices; // filled when its tab is shown
    QTabWidget *m_tabs;

    using OtherEntry = LibraryEntry;
    void addOtherRow(const OtherEntry &entry, const QString &library);
    // Takes the edits on every tab into m_library; false (with the reason) if one is invalid.
    bool storeAll(QString *error);
    std::vector<OtherEntry> m_otherEntries; // one per row of m_others
    std::vector<OtherLibrary> m_otherLibraries;
    QString m_editableName;
    QWidget *m_othersPage = nullptr;
    QTableWidget *m_others = nullptr;
    QLineEdit *m_othersFilter = nullptr;
    void filterOthers();
};

} // namespace tbh::app
