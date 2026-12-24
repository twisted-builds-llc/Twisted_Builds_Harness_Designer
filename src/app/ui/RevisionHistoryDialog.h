// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

// The harness's revision history (#21): a table of revision, description, approved and date,
// oldest first, printed as the last sheet of the build package.

#include "model/Harness.h"

#include <QDialog>

class QCheckBox;
class QPushButton;
class QTableWidget;

namespace tbh::app {

class RevisionHistoryDialog : public QDialog
{
    Q_OBJECT

public:
    explicit RevisionHistoryDialog(const HarnessInfo &info, QWidget *parent = nullptr);

    // `info` with the edited history (rows left empty dropped) and, if that is ticked, the
    // last entry's revision as the harness revision.
    HarnessInfo result() const;

    // Adds a row for the next revision, dated today, ready to describe.
    void addEntry();
    void accept() override;

private:
    std::vector<RevisionEntry> entries() const;
    void insertRow(int row, const RevisionEntry &entry);
    void moveCurrent(int by);
    void removeSelected();
    void updateControls();

    HarnessInfo m_info;
    QTableWidget *m_table;
    QCheckBox *m_setRevision;
    QPushButton *m_remove;
    QPushButton *m_up;
    QPushButton *m_down;
};

} // namespace tbh::app
