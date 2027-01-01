// SPDX-License-Identifier: GPL-3.0-or-later
#include "PartWarnings.h"

#include "Preferences.h"
#include "calc/PartFit.h"
#include "model/HarnessModel.h"

#include <QTimer>

namespace tbh::app {

namespace {
QString pinKey(const QString &connectorId, const QString &pinId)
{
    return connectorId + u'/' + pinId;
}
} // namespace

PartWarnings::PartWarnings(HarnessModel *model, QObject *parent)
    : QObject(parent)
    , m_model(model)
{
    connect(model, &HarnessModel::harnessReset, this, &PartWarnings::refresh);
    connect(model, &HarnessModel::entityAdded, this, &PartWarnings::scheduleRefresh);
    connect(model, &HarnessModel::entityChanged, this, &PartWarnings::scheduleRefresh);
    connect(model, &HarnessModel::entityRemoved, this, &PartWarnings::scheduleRefresh);
    connect(model, &HarnessModel::libraryChanged, this, &PartWarnings::scheduleRefresh);
    refresh();
}

void PartWarnings::scheduleRefresh()
{
    if (m_pending)
        return;
    m_pending = true;
    QTimer::singleShot(0, this, [this] {
        if (m_pending)
            refresh();
    });
}

void PartWarnings::refresh()
{
    m_pending = false;
    std::vector<calc::Problem> problems;
    if (preferences::checkParts())
        calc::addPartProblems(m_model->harness(), m_model->library(), problems);
    if (problems.empty() && m_problems.empty())
        return; // nothing to mark before or after: views need no repaint
    m_problems = std::move(problems);
    m_byPlace.clear();
    for (size_t i = 0; i < m_problems.size(); ++i) {
        const calc::Problem &p = m_problems[i];
        m_byPlace[p.pinId.isEmpty() ? p.itemId : pinKey(p.itemId, p.pinId)].push_back(i);
    }
    emit changed();
}

QStringList PartWarnings::pinPartMessages(const QString &connectorId, const QString &pinId, PinPartKind kind) const
{
    QStringList messages;
    for (size_t i : m_byPlace.value(pinKey(connectorId, pinId)))
        if (m_problems[i].partKind == kind)
            messages << m_problems[i].message;
    return messages;
}

QStringList PartWarnings::pinMessages(const QString &connectorId, const QString &pinId) const
{
    QStringList messages;
    for (size_t i : m_byPlace.value(pinKey(connectorId, pinId)))
        messages << m_problems[i].message;
    return messages;
}

QStringList PartWarnings::itemMessages(const QString &itemId) const
{
    QStringList messages;
    for (size_t i : m_byPlace.value(itemId))
        if (m_problems[i].pinId.isEmpty())
            messages << m_problems[i].message;
    return messages;
}

} // namespace tbh::app
