// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QObject>
#include <QSet>
#include <QStringList>

class QMenu;
class QTableView;

namespace tbh::app {

// Lets the user arrange a table's columns, remembered for next time: drag a header left or
// right, or right-click a header to move a column, hide or show columns, or reset them.
// Saved in QSettings under "tables/<name>/" (order, hidden; widths when
// preferences::rememberColumnWidths() is on), by column key rather than position, so a
// column added in a later version still loads; it goes at the end.
//
// Only the view's visual order changes: the model's columns (logical indexes) stay as they
// are, so code that reads cells by column is unaffected.
class TableColumns : public QObject
{
    Q_OBJECT

public:
    // Installs on `table` (it becomes the parent) and applies the saved layout. `keys`: one
    // fixed, untranslated name per model column, in model order.
    static TableColumns *install(QTableView *table, const QString &name, const QStringList &keys);
    // The one installed on `table`, or nullptr.
    static TableColumns *find(const QTableView *table);

    QTableView *table() const { return m_table; }
    const QStringList &keys() const { return m_keys; }
    // Name for the column in the menu where its header is empty (e.g. an "approx." column).
    void setMenuName(int logical, const QString &name);

    // Keys in the order shown, hidden columns left out.
    QStringList visibleKeys() const;
    // Hidden by the user (not those out of use, see setColumnUnused()).
    QStringList hiddenKeys() const;
    // The user moved columns from the default order.
    bool isOrderCustomized() const;
    // Moved, hidden or (with the preference) resized by the user.
    bool isCustomized() const;

    // Moves column `logical` `steps` places right (left if negative) among the shown columns.
    void moveColumn(int logical, int steps);
    // Shows or hides column `logical`; the last shown column cannot be hidden.
    void setColumnShown(int logical, bool shown);
    // Takes column `logical` out of the table and its menu while it has nothing to say, without
    // touching what the user chose to hide or show. The last shown column stays.
    void setColumnUnused(int logical, bool unused);
    // Default order, all shown, widths fitted again; forgets the saved layout.
    void reset();
    // Applies remembered widths (scaled to the table's font) when the preference is on. Call
    // after the table fits its columns to their contents.
    void applyWidths();

    // Fits every column to its contents, `textColumn` (descriptions) to at least 8 and at most
    // 30 lines of text wide, then applies remembered widths. Every column stays draggable (#42),
    // which one with QHeaderView::Stretch is not.
    void fitColumns(int textColumn);

    // The header's right-click menu for column `logical` (-1: not on a column).
    QMenu *createMenu(int logical, QWidget *parent);

signals:
    // Order or shown columns changed (by the user or reset()).
    void columnsChanged();
    // reset() was used: the owner may fit columns to their contents again.
    void resetRequested();

protected:
    bool eventFilter(QObject *watched, QEvent *event) override;

private:
    TableColumns(QTableView *table, const QString &name, const QStringList &keys);
    void restore();
    void save();
    QString settingsKey(const QString &what) const;
    QString menuName(int logical) const;
    qreal fontHeight() const;

    QTableView *m_table;
    QString m_name;
    QStringList m_keys;
    QStringList m_menuNames;
    QSet<int> m_hidden; // by the user
    QSet<int> m_unused;
    bool m_restoring = false;
    bool m_userResizing = false;
};

} // namespace tbh::app
