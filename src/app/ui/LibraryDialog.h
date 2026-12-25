// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "io/SupplierCsv.h"
#include "model/Harness.h"

#include <QDialog>

#include <variant>
#include <vector>

class QLineEdit;
class QListWidget;
class QTabWidget;
class QTableWidget;

namespace tbh::app {

class ConnectorPartsPage;
class PinPartsPage;
class BootPartsPage;
class IdentPartsPage;

// Edits the user's parts library: wire types with outer diameter per gauge, the sleeving
// catalog, connector housings, and terminals, seals and plugs. Edited entries lose their
// "approximate" flag.
class LibraryDialog : public QDialog
{
    Q_OBJECT

public:
    LibraryDialog(const Library &library, QWidget *parent = nullptr);

    // Valid after accept().
    const Library &library() const { return m_library; }

    void accept() override;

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

private:
    void importPartsCsvFile();
    void saveCsvTemplate();
    void loadTypes();
    void showType(int index);
    bool storeType(int index, QString *error);
    void loadSleevings();
    bool storeSleevings(QString *error);
    void addOdRow(const WireOuterDiameter &od);
    void addSleevingRow(const Sleeving &sleeving);

    Library m_original;
    Library m_library;
    int m_currentType = -1;
    QListWidget *m_types;
    QLineEdit *m_typeName;
    QTableWidget *m_ods;
    QTableWidget *m_sleevings;
    ConnectorPartsPage *m_connectorParts;
    PinPartsPage *m_pinParts;
    BootPartsPage *m_bootParts;
    IdentPartsPage *m_identParts;
    QTabWidget *m_tabs;

    using OtherEntry = std::variant<WireType, Sleeving, ConnectorPart, PinPart, BootPart, IdentPart>;
    void addOtherRow(const OtherEntry &entry, const QString &library);
    // Takes the edits on every tab into m_library; false (with the reason) if one is invalid.
    bool storeAll(QString *error);
    std::vector<OtherEntry> m_otherEntries; // one per row of m_others
    QTableWidget *m_others = nullptr;
    QLineEdit *m_othersFilter = nullptr;
    void filterOthers();
};

} // namespace tbh::app
