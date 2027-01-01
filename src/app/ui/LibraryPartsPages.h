// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

// Library dialog tabs for connector parts: housings, the terminals, seals and cavity
// plugs that go in them, and heat shrink boots. Each page edits a copy; store() validates and hands it back.

#include "model/Harness.h"

#include <QWidget>

class QComboBox;
class QDoubleSpinBox;
class QLabel;
class QLineEdit;
class QListWidget;
class QPushButton;
class QSpinBox;
class QTableWidget;

namespace tbh::app {

class PictureField;

// True if `filter` (trimmed, any case) is in one of `fields`, or is empty: the filter boxes
// of the Parts Library tabs.
bool matchesFilter(const QString &filter, const QStringList &fields);
// Phase 11 (#7): click a column header to sort the table's rows by it, again to reverse.
// Only on a click: rows never move by themselves while being edited (sorting stays off).
void sortOnHeaderClick(QTableWidget *table);

// Housings: a filterable list on the left, the selected housing's fields on the right.
class ConnectorPartsPage : public QWidget
{
    Q_OBJECT

public:
    explicit ConnectorPartsPage(QWidget *parent = nullptr);

    void load(const std::vector<ConnectorPart> &parts);
    // The edited housings. False, with `error`, if a field is invalid.
    bool store(std::vector<ConnectorPart> *parts, QString *error);

private:
    void reloadList(int select);
    void applyFilter();
    void show(int index);
    bool storeCurrent(QString *error);
    void addPart(ConnectorPart part);

    std::vector<ConnectorPart> m_parts;
    int m_current = -1;
    QLineEdit *m_filter;
    QListWidget *m_list;
    QWidget *m_form;
    QLineEdit *m_partNumber;
    QLineEdit *m_manufacturer;
    QLineEdit *m_family;
    QLineEdit *m_description;
    QComboBox *m_gender;
    QLineEdit *m_cavities;
    QLabel *m_cavityCount;
    QLineEdit *m_cavitySizes; // "20: 1-26; 16: 27-29"
    QLineEdit *m_terminals;
    QLineEdit *m_seals;
    QLineEdit *m_plugs;
    QLineEdit *m_impedance;  // #34
    QLineEdit *m_coaxCables; // #34
    PictureField *m_viewImage;   // #28
    QSpinBox *m_viewImageScale;
    PictureField *m_layoutImage; // #35, with its size and side below it
    QDoubleSpinBox *m_layoutImageSize;
    QComboBox *m_layoutImageWires;
    QLineEdit *m_accessories; // "Wedgelock: W2S; TPA: 1234-567 x2"
};

// Terminals, seals and plugs in one table, filterable.
class PinPartsPage : public QWidget
{
    Q_OBJECT

public:
    enum Column { Kind, PartNumber, Manufacturer, Description, ContactSize, Lines, WireMin, WireMax, InsulationMin,
                  InsulationMax, Crimper, Locator, Extraction, Insertion, Approximate, ColumnCount };

    explicit PinPartsPage(QWidget *parent = nullptr);

    void load(const std::vector<PinPart> &parts);
    bool store(std::vector<PinPart> *parts, QString *error);

private:
    // `loaded`: index in m_loaded the row starts from, -1 for a new part.
    void addRow(const PinPart &part, int loaded);
    void applyFilter();

    std::vector<PinPart> m_loaded; // as loaded: each row's extra data and approximate flag
    QLineEdit *m_filter;
    QTableWidget *m_table;
};

// Boots: a filterable list on the left, the selected boot's fields and openings on the right.
class BootPartsPage : public QWidget
{
    Q_OBJECT

public:
    explicit BootPartsPage(QWidget *parent = nullptr);

    void load(const std::vector<BootPart> &parts);
    bool store(std::vector<BootPart> *parts, QString *error);

private:
    void reloadList(int select);
    void applyFilter();
    void show(int index);
    bool storeCurrent(QString *error);
    void addPart(BootPart part);
    // Adds or removes opening rows to the number the selected kind has.
    void fitOpeningRows();
    void addOpeningRow(const BootOpening &opening);

    std::vector<BootPart> m_parts;
    int m_current = -1;
    QLineEdit *m_filter;
    QListWidget *m_list;
    QWidget *m_form;
    QLineEdit *m_partNumber;
    QLineEdit *m_manufacturer;
    QLineEdit *m_family;
    QLineEdit *m_description;
    QComboBox *m_kind;
    QLineEdit *m_material;
    QLineEdit *m_adhesive;
    QTableWidget *m_openings;
    QLineEdit *m_connectors;
    QLabel *m_message;
};

// Ident markers (#29): one table, a row for each digit's marker.
class IdentPartsPage : public QWidget
{
    Q_OBJECT

public:
    enum Column { Digit, PartNumber, Manufacturer, Family, Description, Color, Size, WireMin, WireMax, Approximate,
                  ColumnCount };

    explicit IdentPartsPage(QWidget *parent = nullptr);

    void load(const std::vector<IdentPart> &parts);
    bool store(std::vector<IdentPart> *parts, QString *error);

private:
    // `loaded`: index in m_loaded the row starts from, -1 for a new part.
    void addRow(const IdentPart &part, int loaded);
    // Ten new rows, 0 to 9, with the current row's maker, family, size and wire range.
    void addSet();
    void applyFilter();

    std::vector<IdentPart> m_loaded;
    QLineEdit *m_filter;
    QTableWidget *m_table;
};

// #34: coax cables, bought by length.
class CoaxPartsPage : public QWidget
{
    Q_OBJECT

public:
    enum Column { PartNumber, Manufacturer, Description, Impedance, OuterDiameter, CenterGauge, Approximate, ColumnCount };

    explicit CoaxPartsPage(QWidget *parent = nullptr);

    void load(const std::vector<CoaxPart> &parts);
    bool store(std::vector<CoaxPart> *parts, QString *error);

private:
    void addRow(const CoaxPart &part, int loaded); // as IdentPartsPage::addRow
    void applyFilter();

    std::vector<CoaxPart> m_loaded;
    QLineEdit *m_filter;
    QTableWidget *m_table;
};

// #47: butt and parallel splices.
class SplicePartsPage : public QWidget
{
    Q_OBJECT

public:
    enum Column {
        PartNumber, Style, Manufacturer, Description, WireMin, WireMax, OuterDiameter, Length, Crimper, Approximate, ColumnCount
    };

    explicit SplicePartsPage(QWidget *parent = nullptr);

    void load(const std::vector<SplicePart> &parts);
    bool store(std::vector<SplicePart> *parts, QString *error);

private:
    void addRow(const SplicePart &part, int loaded); // as IdentPartsPage::addRow
    void applyFilter();

    std::vector<SplicePart> m_loaded;
    QLineEdit *m_filter;
    QTableWidget *m_table;
};

} // namespace tbh::app
