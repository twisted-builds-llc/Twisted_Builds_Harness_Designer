// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "model/Library.h"

#include <QAbstractTableModel>
#include <QWidget>

#include <utility>
#include <vector>

class QCheckBox;
class QComboBox;
class QCompleter;
class QFormLayout;
class QLabel;
class QPushButton;
class QLineEdit;
class QSpinBox;
class QTableView;
class QToolButton;

namespace tbh {
struct Connector;
struct Pin;
} // namespace tbh

namespace tbh::app {

class PictureView;
class PremadeIncludesEditor;

class CommitTextEdit;
class Document;

// Pins of one connector as a table; edits push undo commands.
class PinTableModel : public QAbstractTableModel
{
    Q_OBJECT

public:
    // Wired: the far ends of the pin's wires; typing names there wires the pin (see
    // planPinConnections()). Plug is the cavity plug check box, PlugPart that plug's part number.
    enum Column { Label, Circuit, Wired, Terminal, Seal, Plug, PlugPart, Notes, ColumnCount };

    explicit PinTableModel(Document *document, QObject *parent = nullptr);

    void setConnector(const QString &id);

    int rowCount(const QModelIndex &parent = {}) const override;
    int columnCount(const QModelIndex &parent = {}) const override;
    QVariant data(const QModelIndex &index, int role) const override;
    bool setData(const QModelIndex &index, const QVariant &value, int role) override;
    Qt::ItemFlags flags(const QModelIndex &index) const override;
    QVariant headerData(int section, Qt::Orientation orientation, int role) const override;

    // A cell as text, for copying. The Plug check box is "Yes" or empty.
    QString cellText(const QModelIndex &index) const;
    // Sets several cells as one undo step. Plug check box cells are checked by any text
    // except empty, "0", "no" or "false". Returns false if nothing changed.
    bool setCellTexts(const std::vector<std::pair<QModelIndex, QString>> &cells);

    // Names a Wired cell can take: every wire end except that row's own pin.
    QStringList wiredChoices(int row) const;
    // Parts a Terminal, Seal or PlugPart cell of pin `row` can take: those made for the
    // connector's housing, of the contact size of the pin's cavity (pinPartChoices()); the
    // library's when the housing lists none; empty for other columns.
    std::vector<PartChoice> partChoices(int column, int row = -1) const;
    QString housingPartNumber() const;
    // Contact size of the cavity of pin `row` in the library housing; empty if not given.
    QString cavitySize(int row) const;
    // Why the part in a Terminal, Seal or PlugPart cell does not fit (PartWarnings);
    // empty when it fits, is not checked, or for other columns.
    QStringList partWarnings(int row, int column) const;
    // The harness the table edits.
    const Harness &harness() const;
    // #16 D12-3: Terminal and Seal cells of a placed pre-made connector (not editable).
    bool fixedByPremade(int column) const;
    // #31: Pin and Circuit cells of a locked pinout (not editable).
    bool fixedByLock(int column) const;
    // #34: a contact, seal or plug cell that cannot be edited here: the cavity's are on its
    // contact's first line, and a contact with lines is no plugged cavity.
    bool fixedByContact(const Connector &connector, int row, int column) const;

signals:
    // Typed Wired names that match no pin, splice or free end (nothing was changed).
    void connectionsNotFound(const QStringList &names);

private:
    // Applies `text` to `column` of `pin`.
    static void applyText(Pin &pin, int column, const QString &text);

    void onConnectorChanged(const QString &id);

    Document *m_document;
    QString m_connectorId;
    int m_rows = 0;
};

// Properties of one connector: fields, pin count, pin label pattern, display, pin table.
class ConnectorPanel : public QWidget
{
    Q_OBJECT

public:
    explicit ConnectorPanel(Document *document, QWidget *parent = nullptr);

    void setConnector(const QString &id);
    void refresh();
    // The schematic sheet shown: "Pins on sheet" edits the pins shown there.
    void setSchematicSheet(const QString &sheetId);

signals:
    // Collapse / scroll settings live in the schematic placement, owned by the view.
    void displayChangeRequested(const QString &connectorId, bool collapsed, int maxVisibleRows);
    // Pins shown on the current schematic sheet (`allPins`: every pin, `pinIds` unused).
    void shownPinsRequested(const QString &connectorId, const QStringList &pinIds, bool allPins);

private:
    void commitInfo();
    // Uses library housing `housing` for this connector: part number, maker, description,
    // contacts, and pins from its cavities (asks before wires would be lost). One undo step.
    // `edited` carries the other fields as typed.
    void applyHousing(Connector edited, const ConnectorPart &housing);
    void refreshHousings();
    // Library boots for m_boot: those made for the connector's housing first.
    void refreshBoots();
    void openPatternDialog();
    void commitShownPins();
    // The button beside them: Wired, or All while only the wired pins are shown.
    void refreshShownButton();
    // #45: the pins its printed pinout lists.
    void commitPrintedPins(PrintedPins printed);
    void refreshPicture();

    Document *m_document;
    QString m_id;
    QLineEdit *m_label;
    QLineEdit *m_partNumber;
    QCompleter *m_housings; // library housings for m_partNumber
    QLineEdit *m_manufacturer;
    QLineEdit *m_backshell;
    QLineEdit *m_boot;
    QCompleter *m_boots;
    QLineEdit *m_strainRelief;
    QCheckBox *m_factory;
    // #16: a placed pre-made part: its part number and what it comes with (this copy).
    QWidget *m_premade;
    QLabel *m_premadePart;
    PremadeIncludesEditor *m_includes;
    QPushButton *m_lock = nullptr; // #31: lock or unlock the pinout
    QPushButton *m_detach = nullptr;  // #16 D12-3: Detach from pre-made part
    QPushButton *m_pattern = nullptr; // Pin labels... (off while the part fixes them)
    QFormLayout *m_premadeRow = nullptr; // the form holding m_premade and m_picture (rows shown when used)
    PictureView *m_picture; // #28: the housing's picture in the library (row shown when it has one)
    QLineEdit *m_description;
    QComboBox *m_gender;
    CommitTextEdit *m_notes;
    QSpinBox *m_pinCount;
    QCheckBox *m_collapsed;
    QSpinBox *m_visibleRows;
    QLineEdit *m_shownPins; // pins shown on the current sheet, e.g. "1-25, 61"
    QToolButton *m_shownButton;
    bool m_onlyWired = false; // what m_shownButton goes by: the sheet shows just the wired pins
    QComboBox *m_printedPins; // #45
    QLineEdit *m_printList;
    QString m_sheet;
    PinTableModel *m_pins;
    QTableView *m_table;
    QLabel *m_wiredMessage; // names typed in the Wired column that matched nothing
};

} // namespace tbh::app
