// SPDX-License-Identifier: GPL-3.0-or-later
#include "ui/RevisionHistoryDialog.h"

#include <QCheckBox>
#include <QDate>
#include <QDialogButtonBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QPushButton>
#include <QTableWidget>
#include <QVBoxLayout>

#include <algorithm>
#include <functional>

namespace tbh::app {

namespace {
enum Column { Revision, Description, Approved, Date, ColumnCount };
} // namespace

RevisionHistoryDialog::RevisionHistoryDialog(const HarnessInfo &info, QWidget *parent)
    : QDialog(parent)
    , m_info(info)
    , m_table(new QTableWidget(0, ColumnCount, this))
    , m_setRevision(new QCheckBox(this))
    , m_remove(new QPushButton(tr("Re&move"), this))
    , m_up(new QPushButton(tr("Move &Up"), this))
    , m_down(new QPushButton(tr("Move &Down"), this))
{
    setWindowTitle(tr("Revision History"));
    auto *intro = new QLabel(tr("What changed in each revision, oldest first. It prints as the last sheet of the build "
                                "package (a check box in the export options)."),
                             this);
    intro->setWordWrap(true);
    m_table->setAccessibleName(tr("Revision history"));
    m_table->setHorizontalHeaderLabels({tr("Revision"), tr("Description"), tr("Approved"), tr("Date")});
    m_table->horizontalHeader()->setSectionResizeMode(Description, QHeaderView::Stretch);
    m_table->verticalHeader()->hide();
    for (const RevisionEntry &entry : info.revisions)
        insertRow(m_table->rowCount(), entry);

    auto *add = new QPushButton(tr("&Add Revision"), this);
    add->setToolTip(tr("A row for the next revision, with today's date"));
    connect(add, &QPushButton::clicked, this, &RevisionHistoryDialog::addEntry);
    connect(m_remove, &QPushButton::clicked, this, &RevisionHistoryDialog::removeSelected);
    connect(m_up, &QPushButton::clicked, this, [this] { moveCurrent(-1); });
    connect(m_down, &QPushButton::clicked, this, [this] { moveCurrent(1); });
    connect(m_table, &QTableWidget::itemChanged, this, &RevisionHistoryDialog::updateControls);
    connect(m_table, &QTableWidget::itemSelectionChanged, this, &RevisionHistoryDialog::updateControls);
    auto *row = new QHBoxLayout;
    row->addWidget(add);
    row->addWidget(m_remove);
    row->addWidget(m_up);
    row->addWidget(m_down);
    row->addStretch();

    m_setRevision->setChecked(true);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
    // Enter finishes a cell; it must not press a button.
    for (QPushButton *button : findChildren<QPushButton *>())
        button->setAutoDefault(false);
    buttons->button(QDialogButtonBox::Ok)->setAutoDefault(false);
    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);

    auto *layout = new QVBoxLayout(this);
    layout->addWidget(intro);
    layout->addWidget(m_table, 1);
    layout->addLayout(row);
    layout->addWidget(m_setRevision);
    layout->addWidget(buttons);
    resize(720, 380);
    updateControls();
}

void RevisionHistoryDialog::insertRow(int row, const RevisionEntry &entry)
{
    const QSignalBlocker blocker(m_table);
    m_table->insertRow(row);
    m_table->setItem(row, Revision, new QTableWidgetItem(entry.revision));
    m_table->setItem(row, Description, new QTableWidgetItem(entry.description));
    m_table->setItem(row, Approved, new QTableWidgetItem(entry.approved));
    m_table->setItem(row, Date, new QTableWidgetItem(entry.date));
}

void RevisionHistoryDialog::addEntry()
{
    const std::vector<RevisionEntry> now = entries();
    RevisionEntry entry;
    // The first entry is the revision the harness is at; after that, the one after the last.
    entry.revision = !now.empty() ? nextRevision(now.back().revision)
                     : m_info.revision.trimmed().isEmpty() ? nextRevision({})
                                                          : m_info.revision.trimmed();
    if (!now.empty())
        entry.approved = now.back().approved;
    entry.date = QDate::currentDate().toString(Qt::ISODate);
    const int row = m_table->rowCount();
    insertRow(row, entry);
    m_table->setCurrentCell(row, Description);
    m_table->editItem(m_table->item(row, Description));
    updateControls();
}

void RevisionHistoryDialog::accept()
{
    m_table->setCurrentItem(nullptr); // a cell still being typed in is kept (macOS buttons take no focus)
    QDialog::accept();
}

void RevisionHistoryDialog::removeSelected()
{
    QList<int> rows;
    for (const QTableWidgetItem *item : m_table->selectedItems()) {
        if (!rows.contains(item->row()))
            rows << item->row();
    }
    std::sort(rows.begin(), rows.end(), std::greater<>());
    for (int row : rows)
        m_table->removeRow(row);
    updateControls();
}

void RevisionHistoryDialog::moveCurrent(int by)
{
    const int from = m_table->currentRow();
    const int to = from + by;
    if (from < 0 || to < 0 || to >= m_table->rowCount())
        return;
    {
        const QSignalBlocker blocker(m_table);
        for (int column = 0; column < ColumnCount; ++column) {
            QTableWidgetItem *a = m_table->takeItem(from, column);
            m_table->setItem(from, column, m_table->takeItem(to, column));
            m_table->setItem(to, column, a);
        }
    }
    m_table->setCurrentCell(to, std::max(0, m_table->currentColumn()));
    updateControls();
}

std::vector<RevisionEntry> RevisionHistoryDialog::entries() const
{
    std::vector<RevisionEntry> result;
    for (int row = 0; row < m_table->rowCount(); ++row) {
        auto text = [&](Column column) { return m_table->item(row, column)->text().trimmed(); };
        const RevisionEntry entry{text(Revision), text(Description), text(Approved), text(Date)};
        if (!entry.isEmpty())
            result.push_back(entry);
    }
    return result;
}

void RevisionHistoryDialog::updateControls()
{
    const int row = m_table->currentRow();
    m_remove->setEnabled(!m_table->selectedItems().isEmpty());
    m_up->setEnabled(row > 0);
    m_down->setEnabled(row >= 0 && row + 1 < m_table->rowCount());
    // Offered only when it would change something.
    const std::vector<RevisionEntry> now = entries();
    const QString latest = now.empty() ? QString() : now.back().revision;
    m_setRevision->setVisible(!latest.isEmpty() && latest != m_info.revision);
    m_setRevision->setText(m_info.revision.isEmpty()
                               ? tr("&Set the harness revision (title block) to %1").arg(latest)
                               : tr("&Set the harness revision (title block) from %1 to %2").arg(m_info.revision, latest));
}

HarnessInfo RevisionHistoryDialog::result() const
{
    HarnessInfo info = m_info;
    info.revisions = entries();
    if (m_setRevision->isChecked() && !info.revisions.empty() && !info.revisions.back().revision.isEmpty())
        info.revision = info.revisions.back().revision;
    return info;
}

} // namespace tbh::app
