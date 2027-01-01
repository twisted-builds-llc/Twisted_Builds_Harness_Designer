// SPDX-License-Identifier: GPL-3.0-or-later
#include "ui/properties/ConnectorPanel.h"

#include "ui/properties/PremadeIncludesEditor.h"

#include "Document.h"
#include "Preferences.h"
#include "commands/EditOps.h"
#include "commands/EntityCommands.h"
#include "commands/UndoBatch.h"
#include "model/Contacts.h"
#include "model/Queries.h"
#include "ui/ConnectorEdits.h"
#include "ui/PictureField.h"
#include "ui/PinPatternDialog.h"
#include "ui/TableColumns.h"
#include "ui/properties/PanelWidgets.h"
#include "ui/theme/Theme.h"

#include <QCheckBox>
#include <QClipboard>
#include <QAbstractItemView>
#include <QApplication>
#include <QStyle>
#include <QCompleter>
#include <QRegularExpression>
#include <QScreen>
#include <QStandardItemModel>
#include <QTimer>
#include <QToolButton>
#include <QGuiApplication>
#include <QKeyEvent>
#include <QStyledItemDelegate>
#include <QComboBox>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QTableView>
#include <QUndoStack>
#include <QVBoxLayout>

#include <algorithm>

namespace tbh::app {

using namespace Qt::StringLiterals;

// ---- PinTableModel --------------------------------------------------------------

PinTableModel::PinTableModel(Document *document, QObject *parent)
    : QAbstractTableModel(parent)
    , m_document(document)
{
    connect(document->model(), &HarnessModel::entityChanged, this, [this](EntityKind kind, const QString &id) {
        if (kind == EntityKind::Connector)
            onConnectorChanged(id);
    });
    connect(document->model(), &HarnessModel::harnessReset, this, [this] { setConnector({}); });
    // The Wired column shows wires and the labels of what they go to.
    auto refreshWired = [this] {
        if (m_rows > 0)
            emit dataChanged(index(0, Wired), index(m_rows - 1, Wired));
    };
    connect(document->model(), &HarnessModel::entityAdded, this, refreshWired);
    connect(document->model(), &HarnessModel::entityRemoved, this, refreshWired);
    connect(document->model(), &HarnessModel::entityChanged, this, refreshWired);
    // Warning marks on part cells follow wire and library changes too.
    connect(document->partWarnings(), &PartWarnings::changed, this, [this] {
        if (m_rows > 0)
            emit dataChanged(index(0, Terminal), index(m_rows - 1, PlugPart));
    });
}

QStringList PinTableModel::partWarnings(int row, int column) const
{
    std::optional<PinPartKind> kind;
    if (column == Terminal)
        kind = PinPartKind::Terminal;
    else if (column == Seal)
        kind = PinPartKind::Seal;
    else if (column == PlugPart)
        kind = PinPartKind::Plug;
    const Connector *c = m_document->model()->find<Connector>(m_connectorId);
    if (!kind || !c || row < 0 || row >= int(c->pins.size()))
        return {};
    return m_document->partWarnings()->pinPartMessages(c->id, c->pins[size_t(row)].id, *kind);
}

void PinTableModel::setConnector(const QString &id)
{
    beginResetModel();
    m_connectorId = id;
    const Connector *c = m_document->model()->find<Connector>(id);
    m_rows = c ? int(c->pins.size()) : 0;
    endResetModel();
}

void PinTableModel::onConnectorChanged(const QString &id)
{
    if (id != m_connectorId)
        return;
    const Connector *c = m_document->model()->find<Connector>(id);
    const int rows = c ? int(c->pins.size()) : 0;
    if (rows != m_rows) {
        // Keep the view in place: append/remove rows at the end.
        if (rows > m_rows) {
            beginInsertRows({}, m_rows, rows - 1);
            m_rows = rows;
            endInsertRows();
        } else {
            beginRemoveRows({}, rows, m_rows - 1);
            m_rows = rows;
            endRemoveRows();
        }
    }
    if (m_rows > 0)
        emit dataChanged(index(0, 0), index(m_rows - 1, ColumnCount - 1));
}

int PinTableModel::rowCount(const QModelIndex &parent) const
{
    return parent.isValid() ? 0 : m_rows;
}

int PinTableModel::columnCount(const QModelIndex &parent) const
{
    return parent.isValid() ? 0 : ColumnCount;
}

QVariant PinTableModel::data(const QModelIndex &index, int role) const
{
    const Connector *c = m_document->model()->find<Connector>(m_connectorId);
    if (!c || index.row() >= int(c->pins.size()))
        return {};
    const Pin &pin = c->pins[size_t(index.row())];
    const Pin &first = c->pins[cavityAt(c->pins, size_t(index.row())).first]; // holds the cavity's parts
    if (index.column() == Plug) {
        if (role == Qt::CheckStateRole)
            return pin.isCavityPlug ? Qt::Checked : Qt::Unchecked;
        return {};
    }
    if (role == Qt::ToolTipRole && (index.column() == Label || index.column() == Circuit)) {
        QStringList tips;
        if (!pin.makerColor.isEmpty())
            tips << tr("Maker's loom: %1").arg(pin.makerColor);
        if (c->pinoutLocked)
            tips << tr("The pinout is locked. Press Unlock pinout above to change it.");
        return tips.isEmpty() ? QVariant() : tips.join(u'\n');
    }
    if (role == Qt::DecorationRole || role == Qt::ToolTipRole || role == Qt::ForegroundRole) {
        const QStringList warnings = partWarnings(index.row(), index.column());
        const bool partColumn = index.column() == Terminal || index.column() == Seal || index.column() == PlugPart;
        if (role == Qt::ToolTipRole && partColumn && pin.sameContact)
            return tr("In the same contact as %1; change it there.").arg(pinName(first));
        if (warnings.isEmpty() && role == Qt::ToolTipRole && partColumn) {
            // Mixed-size housings: say which contact size this cavity takes.
            if (const QString size = cavitySize(index.row()); !size.isEmpty())
                return tr("Cavity %1 takes size %2 contacts.").arg(pin.label, size);
        }
        if (role == Qt::ForegroundRole && partColumn && pin.sameContact)
            return QGuiApplication::palette().color(QPalette::Disabled, QPalette::Text);
        if (warnings.isEmpty())
            return {};
        if (role == Qt::ToolTipRole)
            return warnings.join(u'\n');
        if (role == Qt::ForegroundRole)
            return warningColor(QGuiApplication::palette());
        return QApplication::style()->standardIcon(QStyle::SP_MessageBoxWarning);
    }
    if (role != Qt::DisplayRole && role != Qt::EditRole)
        return {};
    switch (index.column()) {
    case Label: // editing it renames the cavity, every line of it
        return role == Qt::EditRole ? pin.label : pinName(pin);
    case Circuit:
        return pin.circuitText;
    case Wired:
        return pinConnectionsText(m_document->model()->harness(), PinRef{c->id, pin.id});
    case Terminal:
        return first.terminalPartNumber;
    case Seal:
        return first.sealPartNumber;
    case PlugPart:
        return pin.plugPartNumber;
    case Notes:
        return pin.notes;
    default:
        return {};
    }
}

const Harness &PinTableModel::harness() const
{
    return m_document->model()->harness();
}

bool PinTableModel::fixedByPremade(int column) const
{
    if (column != Terminal && column != Seal)
        return false;
    const Connector *c = m_document->model()->find<Connector>(m_connectorId);
    return c && c->premade.isSet();
}

bool PinTableModel::fixedByLock(int column) const
{
    const Connector *c = m_document->model()->find<Connector>(m_connectorId);
    return (column == Label || column == Circuit) && c && c->pinoutLocked;
}

bool PinTableModel::fixedByContact(const Connector &connector, int row, int column) const
{
    if (column != Terminal && column != Seal && column != Plug && column != PlugPart)
        return false;
    const auto &pins = connector.pins;
    if (row < 0 || row >= int(pins.size()))
        return false;
    if (column == Plug || column == PlugPart)
        return cavityAt(pins, size_t(row)).count > 1;
    return pins[size_t(row)].sameContact;
}

QString PinTableModel::cellText(const QModelIndex &index) const
{
    if (index.column() == Plug)
        return data(index, Qt::CheckStateRole) == Qt::Checked ? tr("Yes") : QString();
    return data(index, Qt::EditRole).toString();
}

void PinTableModel::applyText(Pin &pin, int column, const QString &text)
{
    switch (column) {
    case Label:
        pin.label = text;
        break;
    case Circuit:
        pin.circuitText = text;
        break;
    case Terminal:
        pin.terminalPartNumber = text;
        break;
    case Seal:
        pin.sealPartNumber = text;
        break;
    case Plug: {
        const QString t = text.trimmed().toLower();
        pin.isCavityPlug = !(t.isEmpty() || t == u"0" || t == u"no" || t == u"false"
                             || t == tr("No").toLower());
        if (!pin.isCavityPlug)
            pin.plugPartNumber.clear(); // an open cavity has no plug
        break;
    }
    case PlugPart:
        pin.plugPartNumber = text;
        if (!text.trimmed().isEmpty())
            pin.isCavityPlug = true; // a plug part number means the cavity is plugged
        break;
    case Notes:
        pin.notes = text;
        break;
    default:
        break;
    }
}

bool PinTableModel::setData(const QModelIndex &index, const QVariant &value, int role)
{
    const Connector *current = m_document->model()->find<Connector>(m_connectorId);
    if (!current || index.row() >= int(current->pins.size()))
        return false;
    if (role != (index.column() == Plug ? Qt::CheckStateRole : Qt::EditRole))
        return false;
    QString text = value.toString();
    if (index.column() == Plug)
        text = Qt::CheckState(value.toInt()) == Qt::Checked ? u"1"_s : QString();
    return setCellTexts({{index, text}});
}

bool PinTableModel::setCellTexts(const std::vector<std::pair<QModelIndex, QString>> &cells)
{
    const Connector *current = m_document->model()->find<Connector>(m_connectorId);
    if (!current)
        return false;
    Connector updated = *current;
    PinConnections connections;
    for (const auto &[index, text] : cells) {
        if (!index.isValid() || index.row() >= int(updated.pins.size()) || fixedByPremade(index.column())
            || fixedByLock(index.column()) || fixedByContact(updated, index.row(), index.column()))
            continue;
        Pin &pin = updated.pins[size_t(index.row())];
        if (index.column() == Wired) {
            if (text != data(index, Qt::EditRole).toString())
                connections.emplace_back(PinRef{updated.id, pin.id}, text);
        } else {
            applyText(pin, index.column(), text);
            if (index.column() == Label)
                setCavityLabel(updated.pins, size_t(index.row()), text);
        }
    }
    if (!connections.empty()) {
        QStringList unknown;
        if (!checkPinConnections(qobject_cast<QWidget *>(QObject::parent()), m_document, connections, &unknown)) {
            if (!unknown.isEmpty())
                emit connectionsNotFound(unknown);
            return false;
        }
    }
    // #34: a contact the library gives several lines, put on an ordinary pin, brings them along.
    // From the last pin up, so the rows before it keep their place.
    const Connector before = *current;
    for (size_t row = before.pinoutLocked ? 0 : before.pins.size(); row-- > 0;) { // #31: no new pins if locked
        const Pin &pin = updated.pins[row];
        const PinPart *part = pin.terminalPartNumber.trimmed() != before.pins[row].terminalPartNumber.trimmed()
                                  ? m_document->model()->library().pinPart(PinPartKind::Terminal, pin.terminalPartNumber)
                                  : nullptr;
        if (part && part->lines.size() > 1 && !pin.isCavityPlug && cavityAt(updated.pins, row).count == 1
            && updated.pins.size() + size_t(part->lines.size()) - 1 <= size_t(kMaxPins))
            updated.pins = withContactLines(updated.pins, row, part->lines);
    }
    UndoBatch batch(m_document->undoStack(), cells.size() == 1 ? tr("Edit pin") : tr("Edit pins"));
    // The connector first: new wires may then fill empty circuit text on its pins.
    batch.push(updateConnector(m_document->model(), updated, tr("Edit pin")));
    applyPinConnections(m_document, connections, batch);
    if (updated.pins.size() > before.pins.size())
        batch.push(settleNewLines(m_document->model(), before));
    return batch.pushedAny();
}

QString PinTableModel::housingPartNumber() const
{
    const Connector *c = m_document->model()->find<Connector>(m_connectorId);
    return c ? c->partNumber : QString();
}

QString PinTableModel::cavitySize(int row) const
{
    const Connector *c = m_document->model()->find<Connector>(m_connectorId);
    const ConnectorPart *housing = c ? m_document->model()->library().connectorPart(c->partNumber) : nullptr;
    if (!housing || row < 0 || row >= int(c->pins.size()))
        return {};
    return housing->cavitySizeFor(c->pins[size_t(row)].label, cavityIndex(c->pins, size_t(row)));
}

std::vector<PartChoice> PinTableModel::partChoices(int column, int row) const
{
    PinPartKind kind;
    switch (column) {
    case Terminal:
        kind = PinPartKind::Terminal;
        break;
    case Seal:
        kind = PinPartKind::Seal;
        break;
    case PlugPart:
        kind = PinPartKind::Plug;
        break;
    default:
        return {};
    }
    return pinPartChoices(m_document->model()->library(), housingPartNumber(), kind, cavitySize(row));
}

QStringList PinTableModel::wiredChoices(int row) const
{
    const Harness &harness = m_document->model()->harness();
    const Connector *c = m_document->model()->find<Connector>(m_connectorId);
    const WireEnd self = c && row >= 0 && row < int(c->pins.size())
                             ? WireEnd(PinRef{c->id, c->pins[size_t(row)].id})
                             : WireEnd(SpliceRef{});
    QStringList choices;
    for (const WireEndChoice &choice : wireEndChoices(harness)) {
        if (choice.end != self)
            choices << choice.text;
    }
    return choices;
}

Qt::ItemFlags PinTableModel::flags(const QModelIndex &index) const
{
    // #16 D12-3: the contacts and seals of a placed pre-made part come with it.
    if (fixedByPremade(index.column()) || fixedByLock(index.column()))
        return Qt::ItemIsEnabled | Qt::ItemIsSelectable;
    if (const Connector *c = m_document->model()->find<Connector>(m_connectorId);
        c && fixedByContact(*c, index.row(), index.column()))
        return Qt::ItemIsEnabled | Qt::ItemIsSelectable;
    if (index.column() == Plug)
        return Qt::ItemIsEnabled | Qt::ItemIsSelectable | Qt::ItemIsUserCheckable;
    return Qt::ItemIsEnabled | Qt::ItemIsSelectable | Qt::ItemIsEditable;
}

QVariant PinTableModel::headerData(int section, Qt::Orientation orientation, int role) const
{
    if (role == Qt::ToolTipRole && orientation == Qt::Horizontal && (section == Terminal || section == Seal)
        && fixedByPremade(section))
        return tr("Comes with the pre-made part (Detach from pre-made part to change it)");
    if (role == Qt::ToolTipRole && orientation == Qt::Horizontal && section == Wired)
        return tr("Where the pin's wires go, e.g. \"ECU : 12\" or a splice. Type a pin, splice or flying "
                  "lead to wire it there; separate several with commas. New wires are numbered and "
                  "use the current wire color and gauge.");
    if (role == Qt::ToolTipRole && orientation == Qt::Horizontal && section == Plug)
        return tr("Unused cavity fitted with a blind plug.");
    if (role == Qt::ToolTipRole && orientation == Qt::Horizontal && section == PlugPart)
        return tr("Cavity plug part number. Entering one marks the cavity as plugged.");
    if (role != Qt::DisplayRole)
        return {};
    if (orientation == Qt::Vertical)
        return section + 1;
    switch (section) {
    case Label:
        return tr("Pin");
    case Circuit:
        return tr("Circuit");
    case Wired:
        return tr("Wired to");
    case Terminal:
        return tr("Terminal P/N");
    case Seal:
        return tr("Seal P/N");
    case Plug:
        return tr("Plug");
    case PlugPart:
        return tr("Plug P/N");
    case Notes:
        return tr("Notes");
    default:
        return {};
    }
}

// ---- PinTableView -----------------------------------------------------------------

namespace {

// Selected cells, top to bottom then left to right.
QModelIndexList sortedSelection(const QItemSelectionModel *selection)
{
    QModelIndexList cells = selection->selectedIndexes();
    std::sort(cells.begin(), cells.end(), [](const QModelIndex &a, const QModelIndex &b) {
        return a.row() != b.row() ? a.row() < b.row() : a.column() < b.column();
    });
    return cells;
}

// An item for a part completer: shown as "PN — description", completing to the part number
// (Qt::UserRole, see partCompleter()).
QStandardItem *partItem(const PartChoice &choice, const QString &housing)
{
    QStringList details;
    if (choice.part && !choice.part->contactSize.isEmpty())
        details << PinTableModel::tr("size %1").arg(choice.part->contactSize);
    if (choice.part && !choice.part->description.isEmpty())
        details << choice.part->description;
    if (choice.madeForHousing)
        details << PinTableModel::tr("made for %1").arg(housing);
    QString text = choice.partNumber;
    if (!details.isEmpty())
        text += u" — "_s + details.join(u", "_s);
    if (choice.part && choice.part->approximate)
        text = PinTableModel::tr("%1 (approx.)").arg(text);
    auto *item = new QStandardItem(text);
    item->setData(choice.partNumber, Qt::UserRole);
    if (choice.madeForHousing) {
        QFont font = item->font();
        font.setBold(true);
        item->setFont(font);
    }
    return item;
}

// Typing in a cell while several cells of its column are selected fills them all.
// Enter in a completion list picks (or, with nothing picked, keeps what was typed) and is then
// done with the cell too: Qt only closes the list, so the edit looked accepted when it was not.
class EnterFinishesCell : public QObject
{
public:
    EnterFinishesCell(QCompleter *completer, QLineEdit *editor)
        : QObject(editor)
        , m_editor(editor)
    {
        completer->popup()->installEventFilter(this);
    }

protected:
    bool eventFilter(QObject *watched, QEvent *event) override
    {
        if (event->type() == QEvent::KeyPress) {
            const int key = static_cast<QKeyEvent *>(event)->key();
            if (key == Qt::Key_Return || key == Qt::Key_Enter) // after the list has closed
                QTimer::singleShot(0, m_editor, [editor = m_editor] {
                    QKeyEvent enter(QEvent::KeyPress, Qt::Key_Return, Qt::NoModifier);
                    QCoreApplication::sendEvent(editor, &enter);
                });
        }
        return QObject::eventFilter(watched, event);
    }

private:
    QLineEdit *m_editor;
};

class PinCellDelegate : public QStyledItemDelegate
{
public:
    PinCellDelegate(QTableView *view, PinTableModel *pins)
        : QStyledItemDelegate(view)
        , m_view(view)
        , m_pins(pins)
    {
    }

    QWidget *createEditor(QWidget *parent, const QStyleOptionViewItem &option,
                          const QModelIndex &index) const override
    {
        QWidget *editor = QStyledItemDelegate::createEditor(parent, option, index);
        auto *line = qobject_cast<QLineEdit *>(editor);
        if (line && index.column() == PinTableModel::Circuit) {
            const QStringList suggestions = preferences::circuitSuggestionsFor(m_pins->harness());
            if (!suggestions.isEmpty()) {
                auto *completer = new QCompleter(suggestions, line);
                completer->setCaseSensitivity(Qt::CaseInsensitive);
                completer->setFilterMode(Qt::MatchContains);
                line->setCompleter(completer);
            }
        }
        if (line && index.column() == PinTableModel::Wired) {
            auto *completer = new QCompleter(m_pins->wiredChoices(index.row()), line);
            completer->setCaseSensitivity(Qt::CaseInsensitive);
            completer->setFilterMode(Qt::MatchContains);
            line->setCompleter(completer);
            new EnterFinishesCell(completer, line);
        }
        const std::vector<PartChoice> parts =
            line ? m_pins->partChoices(index.column(), index.row()) : std::vector<PartChoice>{};
        if (!parts.empty()) {
            // Library parts, those made for the housing first (in bold); the list opens with
            // the editor so they can be picked without typing.
            auto *items = new QStandardItemModel(line);
            const QString housing = m_pins->housingPartNumber();
            for (const PartChoice &choice : parts)
                items->appendRow(partItem(choice, housing));
            QCompleter *completer = partCompleter(items, line);
            line->setCompleter(completer);
            QTimer::singleShot(0, line, [line, completer] { showCompletions(completer, line->text()); });
        }
        return editor;
    }

    void setModelData(QWidget *editor, QAbstractItemModel *model, const QModelIndex &index) const override
    {
        auto *line = qobject_cast<QLineEdit *>(editor);
        if (!line) {
            QStyledItemDelegate::setModelData(editor, model, index);
            return;
        }
        std::vector<std::pair<QModelIndex, QString>> cells{{index, line->text()}};
        for (const QModelIndex &cell : m_view->selectionModel()->selectedIndexes()) {
            if (cell.column() == index.column() && cell != index)
                cells.emplace_back(cell, line->text());
        }
        m_pins->setCellTexts(cells);
    }

private:
    QTableView *m_view;
    PinTableModel *m_pins;
};

// Pin table with spreadsheet-style keys: Ctrl+C copies the selected cells (tab separated),
// Ctrl+V pastes (one value fills every selected cell, a block pastes from the top left
// selected cell), Delete clears the selected cells and Space toggles every selected Plug box.
class PinTableView : public QTableView
{
public:
    explicit PinTableView(QWidget *parent)
        : QTableView(parent)
    {
    }

    PinTableModel *pins() const { return static_cast<PinTableModel *>(model()); }

protected:
    bool event(QEvent *event) override
    {
        // Keep these keys from window shortcuts while the table has focus.
        if (event->type() == QEvent::ShortcutOverride && state() != EditingState) {
            auto *key = static_cast<QKeyEvent *>(event);
            if (key == QKeySequence::Copy || key == QKeySequence::Paste || key == QKeySequence::Delete
                || key->key() == Qt::Key_Backspace) {
                event->accept();
                return true;
            }
        }
        return QTableView::event(event);
    }

    void keyPressEvent(QKeyEvent *event) override
    {
        if (state() != EditingState && selectionModel() && pins()) {
            if (event == QKeySequence::Copy) {
                copy();
                return;
            }
            if (event == QKeySequence::Paste) {
                paste();
                return;
            }
            if (event == QKeySequence::Delete || event->key() == Qt::Key_Backspace) {
                std::vector<std::pair<QModelIndex, QString>> cells;
                for (const QModelIndex &cell : selectionModel()->selectedIndexes())
                    cells.emplace_back(cell, QString());
                pins()->setCellTexts(cells);
                return;
            }
            if (event->key() == Qt::Key_Space && currentIndex().column() == PinTableModel::Plug) {
                const bool plug = pins()->cellText(currentIndex()).isEmpty();
                std::vector<std::pair<QModelIndex, QString>> cells;
                for (const QModelIndex &cell : selectionModel()->selectedIndexes()) {
                    if (cell.column() == PinTableModel::Plug)
                        cells.emplace_back(cell, plug ? u"1"_s : QString());
                }
                if (cells.empty())
                    cells.emplace_back(currentIndex(), plug ? u"1"_s : QString());
                pins()->setCellTexts(cells);
                return;
            }
        }
        QTableView::keyPressEvent(event);
    }

private:
    void copy()
    {
        const QModelIndexList cells = sortedSelection(selectionModel());
        if (cells.isEmpty())
            return;
        // Columns as shown: the user may have moved or hidden some (TableColumns).
        const QHeaderView *header = horizontalHeader();
        int top = cells.first().row(), bottom = cells.last().row();
        int left = header->visualIndex(cells.first().column()), right = left;
        for (const QModelIndex &cell : cells) {
            left = std::min(left, header->visualIndex(cell.column()));
            right = std::max(right, header->visualIndex(cell.column()));
        }
        QStringList rows;
        for (int row = top; row <= bottom; ++row) {
            QStringList values;
            for (int visual = left; visual <= right; ++visual) {
                const int column = header->logicalIndex(visual);
                if (header->isSectionHidden(column))
                    continue;
                const QModelIndex cell = model()->index(row, column);
                values << (selectionModel()->isSelected(cell) ? pins()->cellText(cell) : QString());
            }
            rows << values.join(u'\t');
        }
        QGuiApplication::clipboard()->setText(rows.join(u'\n'));
    }

    void paste()
    {
        QString text = QGuiApplication::clipboard()->text();
        text.remove(u'\r');
        if (text.endsWith(u'\n'))
            text.chop(1);
        QList<QStringList> block;
        for (const QString &row : text.split(u'\n'))
            block << row.split(u'\t');
        std::vector<std::pair<QModelIndex, QString>> cells;
        const QModelIndexList selected = sortedSelection(selectionModel());
        if (block.size() == 1 && block.first().size() == 1) {
            for (const QModelIndex &cell : selected)
                cells.emplace_back(cell, block.first().first());
        } else {
            // From the top left selected cell as shown, across the shown columns to its right.
            const QHeaderView *header = horizontalHeader();
            QModelIndex start = selected.isEmpty() ? currentIndex() : selected.first();
            for (const QModelIndex &cell : selected) {
                if (header->visualIndex(cell.column()) < header->visualIndex(start.column()))
                    start = model()->index(start.row(), cell.column());
            }
            if (!start.isValid())
                return;
            std::vector<int> columns; // logical columns to the right of start, as shown
            for (int visual = header->visualIndex(start.column()); visual < header->count(); ++visual) {
                if (!header->isSectionHidden(header->logicalIndex(visual)))
                    columns.push_back(header->logicalIndex(visual));
            }
            for (qsizetype r = 0; r < block.size(); ++r) {
                for (qsizetype c = 0; c < block[r].size() && size_t(c) < columns.size(); ++c) {
                    const QModelIndex cell = model()->index(start.row() + int(r), columns[size_t(c)]);
                    if (cell.isValid())
                        cells.emplace_back(cell, block[r][c]);
                }
            }
        }
        if (cells.empty())
            return;
        pins()->setCellTexts(cells);
        // Select what was pasted, so it can be pasted again or cleared.
        QItemSelection pasted;
        for (const auto &cell : cells)
            pasted.select(cell.first, cell.first);
        selectionModel()->select(pasted, QItemSelectionModel::ClearAndSelect);
    }
};

} // namespace

// ---- ConnectorPanel ---------------------------------------------------------------

ConnectorPanel::ConnectorPanel(Document *document, QWidget *parent)
    : QWidget(parent)
    , m_document(document)
    , m_label(new QLineEdit(this))
    , m_partNumber(new QLineEdit(this))
    , m_housings(partCompleter(new QStandardItemModel(this), m_partNumber))
    , m_manufacturer(new QLineEdit(this))
    , m_backshell(new QLineEdit(this))
    , m_boot(new QLineEdit(this))
    , m_boots(partCompleter(new QStandardItemModel(this), m_boot))
    , m_strainRelief(new QLineEdit(this))
    , m_factory(new QCheckBox(tr("Factor&y connector (already there, not built)"), this))
    , m_premade(new QWidget(this))
    , m_premadePart(new QLabel(m_premade))
    , m_includes(new PremadeIncludesEditor(1, m_premade))
    , m_picture(new PictureView(this))
    , m_description(new QLineEdit(this))
    , m_gender(new QComboBox(this))
    , m_notes(new CommitTextEdit(this))
    , m_pinCount(new QSpinBox(this))
    , m_collapsed(new QCheckBox(tr("Collapsed"), this))
    , m_visibleRows(new QSpinBox(this))
    , m_shownPins(new QLineEdit(this))
    , m_shownButton(new QToolButton(this))
    , m_printedPins(new QComboBox(this))
    , m_printList(new QLineEdit(this))
    , m_pins(new PinTableModel(document, this))
    , m_table(new PinTableView(this))
    , m_wiredMessage(new QLabel(this))
{
    m_gender->addItem(tr("None"), int(Gender::None));
    m_gender->addItem(tr("Male"), int(Gender::Male));
    m_gender->addItem(tr("Female"), int(Gender::Female));
    m_pinCount->setRange(kMinPins, kMaxPins);
    m_pinCount->setKeyboardTracking(false);
    m_visibleRows->setRange(0, kMaxPins);
    m_visibleRows->setSpecialValueText(tr("All"));
    m_visibleRows->setKeyboardTracking(false);
    m_visibleRows->setToolTip(tr("Rows shown before the connector box scrolls. Useful for large connectors."));

    auto *pattern = new QPushButton(tr("Pin labels..."), this);
    m_pattern = pattern;
    auto *pinsRow = new QHBoxLayout;
    pinsRow->addWidget(m_pinCount, 1);
    pinsRow->addWidget(pattern);
    m_lock = new QPushButton(this);
    m_lock->setObjectName(QStringLiteral("pinoutLock"));
    m_lock->setToolTip(tr("A locked pinout keeps its pin names, circuits and number of pins from being changed by "
                          "mistake. Connectors of the built-in devices come locked."));
    connect(m_lock, &QPushButton::clicked, this, [this] {
        if (const Connector *c = m_document->model()->find<Connector>(m_id))
            setPinoutLocked(m_document, m_id, !c->pinoutLocked);
    });
    auto *displayRow = new QHBoxLayout;
    displayRow->addWidget(m_collapsed);
    displayRow->addWidget(new QLabel(tr("Visible rows:"), this));
    displayRow->addWidget(m_visibleRows, 1);
    m_shownPins->setPlaceholderText(tr("All pins"));
    m_shownPins->setClearButtonEnabled(true);
    m_shownPins->setAccessibleName(tr("Pins shown on this schematic sheet"));
    m_shownPins->setToolTip(tr("Pins of this connector shown on the current schematic sheet, e.g. \"1-25, 61\". "
                               "Leave empty to show all. Show other pins on another sheet (Also Show on "
                               "Sheet); each wire is drawn on a sheet that shows its pin."));
    m_shownButton->setObjectName(QStringLiteral("shownPinsButton"));
    auto *shownRow = new QHBoxLayout;
    shownRow->addWidget(m_shownPins, 1);
    shownRow->addWidget(m_shownButton);
    refreshShownButton();
    connect(m_shownButton, &QToolButton::clicked, this, [this] {
        const Connector *c = m_document->model()->find<Connector>(m_id);
        if (!c)
            return;
        if (m_onlyWired)
            emit shownPinsRequested(m_id, {}, true);
        else
            emit shownPinsRequested(m_id, wiredPinIds(m_document->model()->harness(), *c), false);
    });

    m_partNumber->setCompleter(m_housings);
    m_partNumber->setAccessibleName(tr("Connector part number"));
    m_label->setAccessibleName(tr("Connector label"));
    m_partNumber->setToolTip(tr("Type or pick a housing from the parts library to fill the maker, "
                                "description and pins. Any other part number is kept as typed."));
    auto *browse = new QToolButton(this);
    browse->setArrowType(Qt::DownArrow);
    browse->setToolTip(tr("Show the connector housings in the parts library"));
    browse->setAccessibleName(tr("Show library housings"));
    auto *partNumberRow = new QHBoxLayout;
    partNumberRow->addWidget(m_partNumber, 1);
    partNumberRow->addWidget(browse);
    connect(browse, &QToolButton::clicked, this, [this] {
        m_partNumber->setFocus();
        showCompletions(m_housings, QString());
    });
    connect(m_housings, qOverload<const QString &>(&QCompleter::activated), this, [this] { commitInfo(); });
    connect(document->model(), &HarnessModel::libraryChanged, this, &ConnectorPanel::refreshHousings);
    connect(document->model(), &HarnessModel::libraryChanged, this, &ConnectorPanel::refreshBoots);
    connect(document->model(), &HarnessModel::harnessReset, this, &ConnectorPanel::refreshHousings);
    connect(document->model(), &HarnessModel::libraryChanged, this, &ConnectorPanel::refreshPicture);
    refreshHousings();

    auto *form = new QFormLayout;
    form->addRow(tr("&Label:"), m_label);
    // A row holding a layout gets no buddy, so the label is made here to keep its shortcut
    // (otherwise Qt shows the "&" itself).
    auto *partNumberLabel = new QLabel(tr("Part n&umber:"), this);
    partNumberLabel->setBuddy(m_partNumber);
    form->addRow(partNumberLabel, partNumberRow);
    form->addRow(tr("&Manufacturer:"), m_manufacturer);
    form->addRow(tr("&Description:"), m_description);
    form->addRow(tr("&Gender:"), m_gender);
    m_picture->setObjectName(QStringLiteral("housingPicture"));
    m_picture->setAccessibleName(tr("Picture of the housing"));
    m_picture->setToolTip(tr("The housing's picture in the parts library. Change it, or how large it prints, there."));
    form->addRow(tr("Picture:"), m_picture);
    m_backshell->setAccessibleName(tr("Backshell part number"));
    m_backshell->setPlaceholderText(tr("none"));
    m_strainRelief->setAccessibleName(tr("Strain relief part number"));
    m_strainRelief->setPlaceholderText(tr("none"));
    m_strainRelief->setToolTip(tr("Strain relief at the connector, e.g. the zip tie or clamp on its backshell. "
                                  "Counted in the BOM with the other ties."));
    form->addRow(tr("&Backshell:"), m_backshell);
    m_boot->setAccessibleName(tr("Boot part number"));
    m_boot->setPlaceholderText(tr("none"));
    m_boot->setCompleter(m_boots);
    m_boot->setToolTip(tr("Heat shrink boot over the back of the connector. Pick one from the parts "
                          "library to check that it fits the housing and the wires."));
    auto *browseBoots = new QToolButton(this);
    browseBoots->setArrowType(Qt::DownArrow);
    browseBoots->setToolTip(tr("Show the boots in the parts library"));
    browseBoots->setAccessibleName(tr("Show library boots"));
    auto *bootRow = new QHBoxLayout;
    bootRow->addWidget(m_boot, 1);
    bootRow->addWidget(browseBoots);
    auto *bootLabel = new QLabel(tr("Boo&t:"), this);
    bootLabel->setBuddy(m_boot);
    form->addRow(bootLabel, bootRow);
    connect(browseBoots, &QToolButton::clicked, this, [this] {
        m_boot->setFocus();
        showCompletions(m_boots, QString());
    });
    connect(m_boots, qOverload<const QString &>(&QCompleter::activated), this, [this] { commitInfo(); });
    form->addRow(tr("&Strain relief:"), m_strainRelief);
    m_factory->setToolTip(tr("Part of the existing (factory) harness: drawn dashed, and only the terminals "
                             "of add-on wires in it are counted in the BOM."));
    form->addRow(m_factory);
    {
        auto *premadeLayout = new QVBoxLayout(m_premade);
        premadeLayout->setContentsMargins(0, 0, 0, 0);
        premadeLayout->addWidget(m_premadePart);
        premadeLayout->addWidget(m_includes);
        m_detach = new QPushButton(tr("&Detach from pre-made part"), m_premade);
        m_detach->setToolTip(tr("Make this copy's housing, contacts and leads ordinary parts again, to change "
                                "them; the bill of materials then counts them one by one"));
        premadeLayout->addWidget(m_detach, 0, Qt::AlignLeft);
        connect(m_detach, &QPushButton::clicked, this, [this] {
            if (const Connector *c = m_document->model()->find<Connector>(m_id))
                if (auto command = detachPremadeCopy(m_document->model(), c->premade))
                    m_document->undoStack()->push(command.release());
        });
        m_premade->setToolTip(tr("This copy of a pre-made part: what you tick here comes with it and is not "
                                 "counted again in the bill of materials. Contacts follow the leads' crimped ends."));
        form->addRow(tr("Pre-made:"), m_premade);
        m_premadeRow = form;
    }
    form->addRow(tr("&Notes:"), m_notes);
    form->addRow(tr("Pins:"), pinsRow);
    auto *lockRow = new QHBoxLayout;
    lockRow->addWidget(m_lock);
    lockRow->addStretch();
    form->addRow(tr("Pinout:"), lockRow);
    form->addRow(tr("Display:"), displayRow);
    auto *shownLabel = new QLabel(tr("Pins on s&heet:"), this);
    shownLabel->setBuddy(m_shownPins);
    form->addRow(shownLabel, shownRow);
    m_printedPins->addItem(tr("Used pins"), int(PrintedPins::Used));
    m_printedPins->addItem(tr("All pins"), int(PrintedPins::All));
    m_printedPins->addItem(tr("These pins:"), int(PrintedPins::Chosen));
    m_printedPins->setAccessibleName(tr("Pins in the printed pinout"));
    m_printedPins->setToolTip(tr("Pins listed in this connector's printed pinout. Used pins are those with a wire, a "
                                 "cavity plug or a note. The printout says how many are left out."));
    m_printList->setAccessibleName(tr("Pins to print"));
    m_printList->setToolTip(tr("Pins to print, e.g. \"1-25, 61\""));
    auto *printRow = new QHBoxLayout;
    printRow->addWidget(m_printedPins);
    printRow->addWidget(m_printList, 1);
    printRow->addStretch();
    form->addRow(tr("Pins in print:"), printRow);

    m_table->setModel(m_pins);
    m_table->setItemDelegate(new PinCellDelegate(m_table, m_pins));
    // Keys follow PinTableModel::Column.
    TableColumns::install(m_table, u"connector/pins"_s,
                          {u"label"_s, u"circuit"_s, u"wiredTo"_s, u"terminal"_s, u"seal"_s, u"plug"_s, u"plugPart"_s,
                           u"notes"_s});
    m_table->setToolTip(tr("Select several cells to fill them at once: type a value, paste one with "
                           "Ctrl+V, or press Delete to clear them. Ctrl+C copies the selected cells."));
    m_wiredMessage->setWordWrap(true);
    m_wiredMessage->hide();
    connect(m_pins, &PinTableModel::connectionsNotFound, this, [this](const QStringList &names) {
        m_wiredMessage->setText(tr("Not wired: nothing is called %1. Use a pin as \"Connector : Pin\", "
                                   "a splice or a flying lead name.")
                                    .arg(names.join(tr(", "))));
        m_wiredMessage->show();
    });
    connect(m_document->undoStack(), &QUndoStack::indexChanged, m_wiredMessage, &QWidget::hide);
    m_table->setAccessibleName(tr("Pins"));
    m_pinCount->setAccessibleName(tr("Pin count"));
    pattern->setAccessibleDescription(tr("Fill pin labels from a pattern such as A1-A8, B1-B8"));
    m_collapsed->setAccessibleName(tr("Collapse connector box"));
    m_visibleRows->setAccessibleName(tr("Visible rows before the connector box scrolls"));
    m_table->verticalHeader()->setDefaultSectionSize(22);
    m_table->horizontalHeader()->setStretchLastSection(true);
    m_table->setEditTriggers(QAbstractItemView::DoubleClicked | QAbstractItemView::EditKeyPressed
                             | QAbstractItemView::AnyKeyPressed);

    auto *layout = new QVBoxLayout(this);
    layout->addLayout(form);
    layout->addWidget(m_table, 1);
    layout->addWidget(m_wiredMessage);

    for (QLineEdit *edit : {m_label, m_partNumber, m_manufacturer, m_description, m_backshell, m_boot, m_strainRelief})
        connect(edit, &QLineEdit::editingFinished, this, &ConnectorPanel::commitInfo);
    connect(m_gender, &QComboBox::activated, this, &ConnectorPanel::commitInfo);
    connect(m_factory, &QCheckBox::clicked, this, &ConnectorPanel::commitInfo);
    connect(m_includes, &PremadeIncludesEditor::changed, this, &ConnectorPanel::commitInfo);
    m_notes->onCommit = [this] { commitInfo(); };
    connect(m_pinCount, &QSpinBox::valueChanged, this, [this](int count) {
        if (!changePinCount(this, m_document, m_id, count))
            refresh();
    });
    connect(pattern, &QPushButton::clicked, this, &ConnectorPanel::openPatternDialog);
    connect(m_collapsed, &QCheckBox::clicked, this, [this](bool on) {
        emit displayChangeRequested(m_id, on, m_visibleRows->value());
    });
    connect(m_visibleRows, &QSpinBox::valueChanged, this, [this](int rows) {
        emit displayChangeRequested(m_id, m_collapsed->isChecked(), rows);
    });
    connect(m_shownPins, &QLineEdit::editingFinished, this, &ConnectorPanel::commitShownPins);
    connect(m_printedPins, &QComboBox::activated, this,
            [this] { commitPrintedPins(PrintedPins(m_printedPins->currentData().toInt())); });
    connect(m_printList, &QLineEdit::editingFinished, this, [this] { commitPrintedPins(PrintedPins::Chosen); });

    HarnessModel *model = document->model();
    connect(model, &HarnessModel::entityChanged, this, [this](EntityKind kind, const QString &id) {
        if (kind == EntityKind::Connector && id == m_id)
            refresh();
    });
    const auto wiresChanged = [this](EntityKind kind) {
        if (kind == EntityKind::Wire)
            refreshShownButton();
    };
    connect(model, &HarnessModel::entityAdded, this, wiresChanged);
    connect(model, &HarnessModel::entityRemoved, this, wiresChanged);
    connect(model, &HarnessModel::entityChanged, this, wiresChanged);
    connect(model, &HarnessModel::placementChanged, this, [this](const QString &key) {
        if (key == m_id)
            refresh();
    });
}

void ConnectorPanel::setConnector(const QString &id)
{
    if (id != m_id)
        m_wiredMessage->hide(); // it was about the connector shown before
    m_id = id;
    m_pins->setConnector(id);
    refresh();
}

void ConnectorPanel::refresh()
{
    const Connector *c = m_document->model()->find<Connector>(m_id);
    if (!c)
        return;
    const QSignalBlocker b0(m_backshell), b01(m_boot), b00(m_strainRelief), b1(m_label), b2(m_partNumber), b3(m_manufacturer), b4(m_description), b5(m_gender),
        b6(m_pinCount), b7(m_collapsed), b8(m_visibleRows), b9(m_factory);
    m_factory->setChecked(c->factory);
    m_premadeRow->setRowVisible(m_premade, c->premade.isSet());
    m_premadePart->setText(tr("Part %1 comes with:").arg(c->premade.partNumber));
    m_includes->setIncludes(c->premade.includes);
    // #16 D12-3: what the part fixes is read-only until detached.
    const bool fixed = c->premade.isSet();
    for (QLineEdit *edit : {m_partNumber, m_manufacturer, m_description})
        edit->setReadOnly(fixed);
    m_gender->setEnabled(!fixed);
    for (QWidget *w : std::initializer_list<QWidget *>{m_pinCount, m_pattern})
        w->setEnabled(!fixed && !c->pinoutLocked);
    m_lock->setText(c->pinoutLocked ? tr("Unlock pinout") : tr("Lock pinout"));
    // (The pin table's Terminal / Seal cells follow the tag through PinTableModel::flags.)
    m_label->setText(c->label);
    m_partNumber->setText(c->partNumber);
    refreshPicture();
    m_manufacturer->setText(c->manufacturer);
    m_backshell->setText(c->backshellPartNumber);
    m_boot->setText(c->bootPartNumber);
    refreshBoots();
    m_strainRelief->setText(c->strainReliefPartNumber);
    m_description->setText(c->description);
    m_gender->setCurrentIndex(m_gender->findData(int(c->gender)));
    m_notes->setTextIfDifferent(c->notes);
    m_pinCount->setValue(cavityCount(c->pins));
    const SchematicPlacement *p = m_document->model()->placement(m_id);
    m_collapsed->setChecked(p && p->collapsed);
    m_visibleRows->setValue(p ? p->maxVisibleRows : 0);
    const QStringList *shown = p ? p->shownPinsOn(m_document->model()->harness().schematic.resolvedSheetId(m_sheet))
                                 : nullptr;
    m_shownPins->setText(shown ? shownPinsText(*c, *shown) : QString());
    m_shownPins->setPlaceholderText(shown ? tr("No pins") : tr("All pins"));
    refreshShownButton();
    m_printedPins->setCurrentIndex(m_printedPins->findData(int(c->printedPins)));
    m_printList->setVisible(c->printedPins == PrintedPins::Chosen);
    m_printList->setText(shownPinsText(*c, c->printPinIds));
}

void ConnectorPanel::refreshPicture()
{
    const Connector *c = m_document->model()->find<Connector>(m_id);
    const HarnessModel *model = m_document->model();
    m_premadeRow->setRowVisible(
        m_picture, m_picture->setPicture(c ? connectorPicture(model->harness(), model->library(), *c) : QByteArray()));
}

void ConnectorPanel::refreshShownButton()
{
    const Harness &h = m_document->model()->harness();
    const Connector *c = m_document->model()->find<Connector>(m_id);
    const SchematicPlacement *p = m_document->model()->placement(m_id);
    const QStringList *shown = c && p ? p->shownPinsOn(h.schematic.resolvedSheetId(m_sheet)) : nullptr;
    QStringList wired = shown ? wiredPinIds(h, *c) : QStringList();
    QStringList listed = shown ? *shown : QStringList();
    wired.sort();
    listed.sort();
    m_onlyWired = shown && listed == wired;
    m_shownButton->setText(m_onlyWired ? tr("All") : tr("Wired"));
    m_shownButton->setToolTip(m_onlyWired ? tr("Show every pin on this sheet again")
                                          : tr("Show only the pins that have wires"));
    m_shownButton->setAccessibleName(m_onlyWired ? tr("Show all pins on this sheet")
                                                 : tr("Show only wired pins on this sheet"));
}

void ConnectorPanel::setSchematicSheet(const QString &sheetId)
{
    m_sheet = sheetId;
    refresh();
}

void ConnectorPanel::commitShownPins()
{
    const Connector *c = m_document->model()->find<Connector>(m_id);
    if (!c)
        return;
    const SchematicPlacement *p = m_document->model()->placement(m_id);
    const QStringList *current =
        p ? p->shownPinsOn(m_document->model()->harness().schematic.resolvedSheetId(m_sheet)) : nullptr;
    const QString text = m_shownPins->text();
    if (text.trimmed().isEmpty()) {
        if (current)
            emit shownPinsRequested(m_id, {}, true);
        return;
    }
    QString error;
    const auto ids = parseShownPins(*c, text, &error);
    if (!ids) {
        m_wiredMessage->setText(error);
        m_wiredMessage->show();
        return; // keep the text so it can be fixed
    }
    if (!current || *current != *ids)
        emit shownPinsRequested(m_id, *ids, false);
    else
        refresh(); // tidy the text ("1,2,3" -> "1-3")
}

void ConnectorPanel::commitPrintedPins(PrintedPins printed)
{
    const Connector *current = m_document->model()->find<Connector>(m_id);
    if (!current)
        return;
    Connector updated = *current;
    updated.printedPins = printed;
    if (printed != PrintedPins::Chosen) {
        updated.printPinIds.clear();
    } else if (current->printedPins != PrintedPins::Chosen) {
        updated.printPinIds = wiredPinIds(m_document->model()->harness(), *current); // a list to start from
    } else {
        QString error;
        const auto ids = parseShownPins(*current, m_printList->text(), &error);
        if (!ids) {
            m_wiredMessage->setText(error);
            m_wiredMessage->show();
            return; // keep the text so it can be fixed
        }
        updated.printPinIds = *ids;
    }
    if (updated == *current) {
        refresh(); // tidy the text
        return;
    }
    m_document->undoStack()->push(
        new UpdateEntityCommand<Connector>(m_document->model(), updated, tr("Set pins in print")));
    if (printed == PrintedPins::Chosen && current->printedPins != PrintedPins::Chosen)
        m_printList->setFocus();
}

void ConnectorPanel::commitInfo()
{
    const Connector *current = m_document->model()->find<Connector>(m_id);
    if (!current)
        return;
    Connector updated = *current;
    updated.label = m_label->text();
    updated.partNumber = m_partNumber->text();
    updated.manufacturer = m_manufacturer->text();
    updated.backshellPartNumber = m_backshell->text().trimmed();
    updated.bootPartNumber = m_boot->text().trimmed();
    updated.strainReliefPartNumber = m_strainRelief->text().trimmed();
    updated.description = m_description->text();
    updated.gender = Gender(m_gender->currentData().toInt());
    updated.factory = m_factory->isChecked();
    if (updated.premade.isSet())
        updated.premade.includes = m_includes->includes();
    updated.notes = m_notes->toPlainText();
    if (updated.partNumber.trimmed() != current->partNumber.trimmed()) {
        if (const ConnectorPart *housing = m_document->model()->library().connectorPart(updated.partNumber)) {
            applyHousing(updated, *housing);
            return;
        }
    }
    if (updated != *current)
        m_document->undoStack()->push(
            new UpdateEntityCommand<Connector>(m_document->model(), updated, tr("Edit connector")));
}

void ConnectorPanel::applyHousing(Connector edited, const ConnectorPart &housing)
{
    HarnessModel *model = m_document->model();
    const Connector *current = model->find<Connector>(m_id);
    if (!current)
        return;
    edited.partNumber = housing.partNumber;
    if (!housing.manufacturer.isEmpty())
        edited.manufacturer = housing.manufacturer;
    const QString description = QStringList{housing.family, housing.description}
                                    .filter(QRegularExpression(u"\\S"_s))
                                    .join(u", "_s);
    if (!description.isEmpty())
        edited.description = description;
    if (housing.gender != Gender::None)
        edited.gender = housing.gender;
    edited.pins = current->pins;
    std::vector<Pin> pins = current->pins;
    if (!current->pinoutLocked) { // #31: else the part only, with the pins as they are
        pins = resizedPins(pins, int(housing.cavityLabels.size()));
        setCavityLabels(pins, housing.cavityLabels);
    }
    const auto lost = wiresLostByPinChange(model->harness(), *current, pins);
    if (!confirmWireRemoval(this, model->harness(), lost, tr("Using housing %1").arg(housing.partNumber))) {
        refresh(); // back to the connector as it is
        return;
    }
    UndoBatch batch(m_document->undoStack(), tr("Use housing %1").arg(housing.partNumber));
    if (edited != *current)
        batch.push(std::make_unique<UpdateEntityCommand<Connector>>(model, edited, tr("Edit connector")));
    if (pins != current->pins)
        batch.push(setConnectorPins(model, m_id, std::move(pins), tr("Use housing pins")));
}

void ConnectorPanel::refreshHousings()
{
    auto *items = static_cast<QStandardItemModel *>(m_housings->model());
    items->clear();
    for (const ConnectorPart &housing : m_document->model()->library().connectorParts) {
        QString text = housing.partNumber;
        const QString detail = QStringList{housing.family, housing.description}
                                   .filter(QRegularExpression(u"\\S"_s))
                                   .join(u", "_s);
        if (!detail.isEmpty())
            text += u" — "_s + detail;
        if (housing.approximate)
            text = tr("%1 (approx.)").arg(text);
        auto *item = new QStandardItem(text);
        item->setData(housing.partNumber, Qt::UserRole);
        items->appendRow(item);
    }
}

void ConnectorPanel::refreshBoots()
{
    auto *items = static_cast<QStandardItemModel *>(m_boots->model());
    items->clear();
    const Connector *c = m_document->model()->find<Connector>(m_id);
    const QString housing = c ? c->partNumber.trimmed() : QString();
    std::vector<const BootPart *> boots;
    for (const BootPart &boot : m_document->model()->library().bootParts)
        boots.push_back(&boot);
    auto madeFor = [&](const BootPart *boot) { return !housing.isEmpty() && boot->connectors.contains(housing); };
    std::stable_partition(boots.begin(), boots.end(), madeFor);
    for (const BootPart *boot : boots) {
        QStringList details = QStringList{boot->family, boot->description}.filter(QRegularExpression(u"\\S"_s));
        if (madeFor(boot))
            details << tr("made for %1").arg(housing);
        QString text = boot->partNumber;
        if (!details.isEmpty())
            text += u" — "_s + details.join(u", "_s);
        if (boot->approximate)
            text = tr("%1 (approx.)").arg(text);
        auto *item = new QStandardItem(text);
        item->setData(boot->partNumber, Qt::UserRole);
        if (madeFor(boot)) {
            QFont font = item->font();
            font.setBold(true);
            item->setFont(font);
        }
        items->appendRow(item);
    }
}

void ConnectorPanel::openPatternDialog()
{
    const Connector *c = m_document->model()->find<Connector>(m_id);
    if (!c)
        return;
    PinPatternDialog dialog(cavityCount(c->pins), this);
    if (dialog.exec() != QDialog::Accepted)
        return;
    const QStringList labels = dialog.labels();
    std::vector<Pin> pins = c->pins;
    if (dialog.resizeToFit())
        pins = resizedPins(pins, int(labels.size()));
    setCavityLabels(pins, labels);
    setPins(this, m_document, m_id, std::move(pins), tr("Apply pin labels"));
}

} // namespace tbh::app
