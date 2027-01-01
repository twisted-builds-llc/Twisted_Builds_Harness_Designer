// SPDX-License-Identifier: GPL-3.0-or-later
#include "ui/TableColumns.h"

#include "Preferences.h"

#include <QAbstractItemModel>
#include <QAction>
#include <QEvent>
#include <QFontMetricsF>
#include <QHeaderView>
#include <QMenu>
#include <QSettings>
#include <QTableView>
#include <QVariantMap>

namespace tbh::app {

namespace {

constexpr auto kObjectName = "tableColumns";

} // namespace

TableColumns *TableColumns::install(QTableView *table, const QString &name, const QStringList &keys)
{
    Q_ASSERT(table->model() && table->model()->columnCount() == keys.size());
    return new TableColumns(table, name, keys);
}

TableColumns *TableColumns::find(const QTableView *table)
{
    return table ? table->findChild<TableColumns *>(QLatin1String(kObjectName), Qt::FindDirectChildrenOnly) : nullptr;
}

TableColumns::TableColumns(QTableView *table, const QString &name, const QStringList &keys)
    : QObject(table)
    , m_table(table)
    , m_name(name)
    , m_keys(keys)
    , m_menuNames(int(keys.size()))
{
    setObjectName(QLatin1String(kObjectName));
    QHeaderView *header = table->horizontalHeader();
    header->setSectionsMovable(true);
    header->setFirstSectionMovable(true);
    header->setContextMenuPolicy(Qt::CustomContextMenu);
    header->viewport()->installEventFilter(this);
    connect(header, &QHeaderView::customContextMenuRequested, this, [this, header](const QPoint &pos) {
        QMenu *menu = createMenu(header->logicalIndexAt(pos), header);
        menu->setAttribute(Qt::WA_DeleteOnClose);
        menu->popup(header->viewport()->mapToGlobal(pos));
    });
    connect(header, &QHeaderView::sectionMoved, this, [this] {
        if (m_restoring)
            return;
        save();
        emit columnsChanged();
    });
    connect(header, &QHeaderView::sectionResized, this, [this](int logical, int, int size) {
        // Only widths the user drags (or double-clicks to fit), and only with the preference on.
        if (m_restoring || !m_userResizing || !preferences::rememberColumnWidths() || size <= 0)
            return;
        QSettings settings;
        QVariantMap widths = settings.value(settingsKey(QStringLiteral("widths"))).toMap();
        widths.insert(m_keys[logical], size / fontHeight());
        settings.setValue(settingsKey(QStringLiteral("widths")), widths);
    });
    restore();
}

void TableColumns::setMenuName(int logical, const QString &name)
{
    if (logical >= 0 && logical < m_menuNames.size())
        m_menuNames[logical] = name;
}

QString TableColumns::settingsKey(const QString &what) const
{
    return QStringLiteral("tables/%1/%2").arg(m_name, what);
}

qreal TableColumns::fontHeight() const
{
    return std::max<qreal>(1, QFontMetricsF(m_table->font()).height());
}

QString TableColumns::menuName(int logical) const
{
    QString text = m_table->model()->headerData(logical, Qt::Horizontal, Qt::DisplayRole).toString();
    if (text.trimmed().isEmpty())
        text = m_menuNames.value(logical);
    if (text.trimmed().isEmpty())
        text = tr("Column %1").arg(logical + 1);
    return text.replace(u'&', QStringLiteral("&&"));
}

void TableColumns::restore()
{
    QHeaderView *header = m_table->horizontalHeader();
    QSettings settings;
    // Saved keys that still exist, then any column the saved order does not know (added in a
    // later version) at the end, in model order.
    QStringList order;
    for (const QString &key : settings.value(settingsKey(QStringLiteral("order"))).toStringList()) {
        if (m_keys.contains(key) && !order.contains(key))
            order << key;
    }
    for (const QString &key : m_keys) {
        if (!order.contains(key))
            order << key;
    }
    m_restoring = true;
    for (int visual = 0; visual < order.size(); ++visual)
        header->moveSection(header->visualIndex(int(m_keys.indexOf(order[visual]))), visual);
    const QStringList hidden = settings.value(settingsKey(QStringLiteral("hidden"))).toStringList();
    m_hidden.clear();
    int shown = 0;
    for (int logical = 0; logical < m_keys.size(); ++logical) {
        const bool hide = hidden.contains(m_keys[logical]);
        header->setSectionHidden(logical, hide);
        if (hide)
            m_hidden.insert(logical);
        shown += !hide;
    }
    if (shown == 0) { // never all hidden
        header->setSectionHidden(header->logicalIndex(0), false);
        m_hidden.remove(header->logicalIndex(0));
    }
    m_restoring = false;
    applyWidths();
}

void TableColumns::save()
{
    QSettings settings;
    const QStringList hidden = hiddenKeys();
    if (!isOrderCustomized() && hidden.isEmpty()) {
        // Defaults are not saved, so a later version's default order applies.
        settings.remove(settingsKey(QStringLiteral("order")));
        settings.remove(settingsKey(QStringLiteral("hidden")));
        return;
    }
    QStringList order;
    const QHeaderView *header = m_table->horizontalHeader();
    for (int visual = 0; visual < m_keys.size(); ++visual)
        order << m_keys[header->logicalIndex(visual)];
    settings.setValue(settingsKey(QStringLiteral("order")), order);
    settings.setValue(settingsKey(QStringLiteral("hidden")), hidden);
}

QStringList TableColumns::visibleKeys() const
{
    QStringList keys;
    const QHeaderView *header = m_table->horizontalHeader();
    for (int visual = 0; visual < m_keys.size(); ++visual) {
        const int logical = header->logicalIndex(visual);
        if (!header->isSectionHidden(logical))
            keys << m_keys[logical];
    }
    return keys;
}

QStringList TableColumns::hiddenKeys() const
{
    QStringList keys;
    for (int logical = 0; logical < m_keys.size(); ++logical) {
        if (m_hidden.contains(logical))
            keys << m_keys[logical];
    }
    return keys;
}

bool TableColumns::isOrderCustomized() const
{
    const QHeaderView *header = m_table->horizontalHeader();
    for (int visual = 0; visual < m_keys.size(); ++visual) {
        if (header->logicalIndex(visual) != visual)
            return true;
    }
    return false;
}

bool TableColumns::isCustomized() const
{
    if (isOrderCustomized() || !hiddenKeys().isEmpty())
        return true;
    return preferences::rememberColumnWidths()
           && !QSettings().value(settingsKey(QStringLiteral("widths"))).toMap().isEmpty();
}

void TableColumns::moveColumn(int logical, int steps)
{
    QHeaderView *header = m_table->horizontalHeader();
    if (logical < 0 || logical >= m_keys.size() || header->isSectionHidden(logical))
        return;
    const int direction = steps > 0 ? 1 : -1;
    int visual = header->visualIndex(logical);
    int target = visual;
    // Steps count shown columns: hidden ones in between are passed over.
    for (int remaining = std::abs(steps); remaining > 0; --remaining) {
        int next = target + direction;
        while (next >= 0 && next < m_keys.size() && header->isSectionHidden(header->logicalIndex(next)))
            next += direction;
        if (next < 0 || next >= m_keys.size())
            break;
        target = next;
    }
    if (target != visual)
        header->moveSection(visual, target); // sectionMoved saves
}

void TableColumns::setColumnShown(int logical, bool shown)
{
    QHeaderView *header = m_table->horizontalHeader();
    if (logical < 0 || logical >= m_keys.size() || m_unused.contains(logical) || header->isSectionHidden(logical) == !shown)
        return;
    if (!shown && visibleKeys().size() <= 1)
        return;
    header->setSectionHidden(logical, !shown);
    if (shown)
        m_hidden.remove(logical);
    else
        m_hidden.insert(logical);
    save();
    emit columnsChanged();
}

void TableColumns::setColumnUnused(int logical, bool unused)
{
    if (logical < 0 || logical >= m_keys.size() || m_unused.contains(logical) == unused)
        return;
    QHeaderView *header = m_table->horizontalHeader();
    if (unused && !header->isSectionHidden(logical) && visibleKeys().size() <= 1)
        return;
    if (unused)
        m_unused.insert(logical);
    else
        m_unused.remove(logical);
    header->setSectionHidden(logical, unused || m_hidden.contains(logical));
}

void TableColumns::reset()
{
    QHeaderView *header = m_table->horizontalHeader();
    QSettings settings;
    const bool hadWidths = !settings.value(settingsKey(QStringLiteral("widths"))).toMap().isEmpty();
    settings.remove(QStringLiteral("tables/%1").arg(m_name));
    m_restoring = true;
    for (int logical = 0; logical < m_keys.size(); ++logical) {
        header->moveSection(header->visualIndex(logical), logical);
        header->setSectionHidden(logical, m_unused.contains(logical));
    }
    m_hidden.clear();
    m_restoring = false;
    if (hadWidths)
        m_table->resizeColumnsToContents();
    emit resetRequested();
    emit columnsChanged();
}

void TableColumns::applyWidths()
{
    if (!preferences::rememberColumnWidths())
        return;
    const QVariantMap widths = QSettings().value(settingsKey(QStringLiteral("widths"))).toMap();
    if (widths.isEmpty())
        return;
    const qreal line = fontHeight();
    m_restoring = true;
    for (auto it = widths.cbegin(); it != widths.cend(); ++it) {
        const int logical = int(m_keys.indexOf(it.key()));
        const double size = it.value().toDouble();
        if (logical >= 0 && size > 0)
            m_table->horizontalHeader()->resizeSection(logical, std::max(8, qRound(size * line)));
    }
    m_restoring = false;
}

void TableColumns::fitColumns(int textColumn)
{
    m_table->resizeColumnsToContents();
    if (!m_table->isColumnHidden(textColumn)) {
        const int line = qRound(fontHeight());
        m_table->setColumnWidth(textColumn, std::clamp(m_table->columnWidth(textColumn), 8 * line, 30 * line));
    }
    applyWidths();
}

QMenu *TableColumns::createMenu(int logical, QWidget *parent)
{
    auto *menu = new QMenu(parent);
    menu->setObjectName(QStringLiteral("tableColumnsMenu"));
    const QHeaderView *header = m_table->horizontalHeader();
    const QStringList shown = visibleKeys();
    const bool onColumn = logical >= 0 && logical < m_keys.size() && !header->isSectionHidden(logical);
    const qsizetype place = onColumn ? shown.indexOf(m_keys[logical]) : -1;

    QAction *left = menu->addAction(tr("Move Column &Left"));
    left->setEnabled(onColumn && place > 0);
    connect(left, &QAction::triggered, this, [this, logical] { moveColumn(logical, -1); });
    QAction *right = menu->addAction(tr("Move Column &Right"));
    right->setEnabled(onColumn && place >= 0 && place < shown.size() - 1);
    connect(right, &QAction::triggered, this, [this, logical] { moveColumn(logical, 1); });

    menu->addSection(tr("Show Columns"));
    for (int visual = 0; visual < m_keys.size(); ++visual) {
        const int column = header->logicalIndex(visual);
        if (m_unused.contains(column))
            continue;
        QAction *toggle = menu->addAction(menuName(column));
        toggle->setCheckable(true);
        toggle->setChecked(!header->isSectionHidden(column));
        // The last shown column stays.
        toggle->setEnabled(!(toggle->isChecked() && shown.size() <= 1));
        toggle->setProperty("columnKey", m_keys[column]);
        connect(toggle, &QAction::toggled, this, [this, column](bool on) { setColumnShown(column, on); });
    }
    menu->addSeparator();
    QAction *resetAction = menu->addAction(tr("Reset &Columns"));
    resetAction->setToolTip(tr("Default order and widths, all columns shown."));
    resetAction->setEnabled(isCustomized());
    connect(resetAction, &QAction::triggered, this, &TableColumns::reset);
    return menu;
}

bool TableColumns::eventFilter(QObject *watched, QEvent *event)
{
    switch (event->type()) {
    case QEvent::MouseButtonPress:
    case QEvent::MouseButtonDblClick:
        m_userResizing = true;
        break;
    case QEvent::MouseButtonRelease:
        // Header resizes happen on mouse moves and double-clicks, before the release.
        m_userResizing = false;
        break;
    default:
        break;
    }
    return QObject::eventFilter(watched, event);
}

} // namespace tbh::app
