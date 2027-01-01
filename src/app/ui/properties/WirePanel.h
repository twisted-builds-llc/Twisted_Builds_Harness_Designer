// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "model/Harness.h"

#include <QSet>
#include <QWidget>

#include <functional>

class QFormLayout;
class QCheckBox;
class QComboBox;
class QCompleter;
class QGroupBox;
class QLabel;
class QLineEdit;
class QPushButton;

namespace tbh::app {

class Document;
class FreeEndEditor;
class GaugeEditor;
class IdentStrip;
class WireColorCombo;

// Properties of one or more wires. With several wires selected, color, stripe, gauge and
// wire type apply to all of them (bulk edit); fields that differ show "(multiple)".
class WirePanel : public QWidget
{
    Q_OBJECT

public:
    explicit WirePanel(Document *document, QWidget *parent = nullptr);

    void setWires(const QSet<QString> &ids);
    void refresh();

private:
    struct EndEditor
    {
        QGroupBox *box = nullptr;
        QLabel *description = nullptr;
        FreeEndEditor *freeEnd = nullptr; // shown when the end is a free end
    };

    EndEditor makeEndEditor(const QString &title);
    void refreshEnd(EndEditor &editor, const Wire &wire, bool endB);
    // Applies `change` to every selected wire as one undo step.
    void apply(const std::function<void(Wire &)> &change, const QString &undoText);
    void rememberStyle();
    std::vector<Wire> selectedWires() const;

    Document *m_document;
    QSet<QString> m_ids;
    QLabel *m_title;
    QLineEdit *m_name;
    QLineEdit *m_circuitId;
    WireColorCombo *m_base;
    WireColorCombo *m_stripe;
    QPushButton *m_baseCustom;
    QPushButton *m_stripeCustom;
    GaugeEditor *m_gauge;
    QComboBox *m_wireType;
    QLabel *m_outerDiameter;
    QLabel *m_length;
    QLabel *m_lengthDetail;
    void refreshLength(const std::vector<Wire> &wires);
    QLineEdit *m_lengthOverride;
    QLabel *m_overrideUnits;
    // #16: Trim to, for supplied wires with a bare end (row hidden otherwise).
    QWidget *m_trimRow = nullptr;
    QLineEdit *m_trimTo = nullptr;
    QLabel *m_trimUnits = nullptr;
    QFormLayout *m_form = nullptr;
    // #16 D12-3: "Supplied by <part number>" and Detach (pre-made leads only).
    QWidget *m_suppliedRow = nullptr;
    QLabel *m_suppliedBy = nullptr;
    QPushButton *m_detach = nullptr;
    // #29 ident markers.
    void commitIdents(QLineEdit *edit, bool endB);
    void refreshIdents(const std::vector<Wire> &wires);
    QLineEdit *m_identA;
    QPushButton *m_fillIdents;
    QCheckBox *m_identsDiffer; // end B has its own
    QLineEdit *m_identB;
    IdentStrip *m_identStrip;
    QCheckBox *m_factory;
    EndEditor m_endA;
    EndEditor m_endB;
};

// Kind, terminal P/N and label of one free end (flying lead, eyelet...). Used on its own
// when a free end is selected, and inside WirePanel for a wire's free ends.
class FreeEndEditor : public QWidget
{
    Q_OBJECT

public:
    explicit FreeEndEditor(Document *document, QWidget *parent = nullptr);
    void setFreeEnd(const QString &id);
    void refresh();

private:
    void commit();

    Document *m_document;
    QString m_id;
    QComboBox *m_kind;
    QLineEdit *m_terminal;
    QLineEdit *m_label;
    QComboBox *m_symbol;
};

class ConnectionPointsBox;
class SpliceCoveringEditor;

class SplicePanel : public QWidget
{
    Q_OBJECT

public:
    explicit SplicePanel(Document *document, QWidget *parent = nullptr);
    void setSplice(const QString &id);
    void refresh();
    ConnectionPointsBox *connections() const { return m_connections; }

private:
    void commit();
    void refreshPart(const Splice &splice);

    Document *m_document;
    QString m_id;
    QLineEdit *m_label;
    QLineEdit *m_partNumber;
    QCompleter *m_parts;    // the library's splices (#47)
    QLabel *m_partFit;      // what the part takes and whether its wires fit
    QCheckBox *m_buildUp;
    QComboBox *m_symbol;
    QLineEdit *m_bodyDiameter; // the splice's own size, optional
    QLineEdit *m_bodyLength;
    QLabel *m_bodyDiameterUnits;
    QLabel *m_bodyLengthUnits;
    SpliceCoveringEditor *m_covering; // splice covering (Phase 12)
    ConnectionPointsBox *m_connections;
};

// A selected free end on its own: its fields (FreeEndEditor) and its connection points.
class FreeEndPanel : public QWidget
{
    Q_OBJECT

public:
    explicit FreeEndPanel(Document *document, QWidget *parent = nullptr);
    void setFreeEnd(const QString &id);
    ConnectionPointsBox *connections() const { return m_connections; }

private:
    FreeEndEditor *m_editor;
    ConnectionPointsBox *m_connections;
};

} // namespace tbh::app
