// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "calc/WireLength.h"

#include <QHash>
#include <QObject>

namespace tbh {
class HarnessModel;
}

namespace tbh::app {

// Library part problems (calc::addPartProblems) of the open harness, by connector pin and
// free end or splice, for marking them where they are edited: the pin table and the schematic.
// Recomputed after every change to the harness or library; empty while
// preferences::checkParts() is off.
class PartWarnings : public QObject
{
    Q_OBJECT

public:
    explicit PartWarnings(HarnessModel *model, QObject *parent = nullptr);

    // Messages about one part of a pin (terminal, seal or plug); empty if it fits.
    QStringList pinPartMessages(const QString &connectorId, const QString &pinId, PinPartKind kind) const;
    // Messages about any part of a pin.
    QStringList pinMessages(const QString &connectorId, const QString &pinId) const;
    // Messages about a free end's terminal or a splice's part.
    QStringList itemMessages(const QString &itemId) const;
    bool isEmpty() const { return m_problems.empty(); }

    // Recomputes now (for example after the preference changed) and emits changed().
    void refresh();

signals:
    void changed();

private:
    void scheduleRefresh();

    HarnessModel *m_model;
    std::vector<calc::Problem> m_problems;
    // "connectorId/pinId", free end or splice id -> indexes into m_problems.
    QHash<QString, std::vector<size_t>> m_byPlace;
    bool m_pending = false;
};

} // namespace tbh::app
