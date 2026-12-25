// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "io/SupplierCsv.h"
#include "model/Harness.h"

#include <QDialog>

#include <map>

class QComboBox;
class QLabel;
class QPushButton;
class QTableWidget;

namespace tbh::app {

// #7: shows the parts of a supplier's file (DigiKey, Mouser or another) before any is added:
// what each column is used as, and a row per part with a check box, its type and what will
// happen to it. The column choices are remembered by header for the next file.
class SupplierImportDialog : public QDialog
{
    Q_OBJECT

public:
    enum Column { Import, Result, Type, PartNumber, Manufacturer, Description, Family, Contacts, Cavities, Wires, ColumnCount };

    // `table` has no error (io::readSupplierTable()).
    SupplierImportDialog(const io::SupplierTable &table, const Library &library, QWidget *parent = nullptr);

    // After accept(): the library with the ticked parts, and those that were added or filled in.
    const Library &library() const { return m_result; }
    const std::vector<io::SupplierPart> &imported() const { return m_imported; }
    QString summary() const;

    void setColumn(int column, io::SupplierField field);
    void setType(const QList<int> &rows, io::SupplierPartType type);

private:
    void rebuildParts();   // from the columns, keeping the types and cavities the user set
    void refreshPreview(); // what would happen to each part

    io::SupplierTable m_table;
    Library m_library;
    Library m_result;
    std::vector<io::SupplierField> m_columns;
    std::vector<io::SupplierPart> m_parts;
    std::vector<io::SupplierOutcome> m_outcomes;
    std::vector<io::SupplierPart> m_imported;
    std::map<int, io::SupplierPartType> m_types; // by row
    std::map<int, QString> m_cavities;
    bool m_filling = false;

    QTableWidget *m_columnTable;
    QTableWidget *m_preview;
    QComboBox *m_type;
    QLabel *m_status;
    QPushButton *m_import;
};

} // namespace tbh::app
