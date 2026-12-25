// SPDX-License-Identifier: GPL-3.0-or-later
#include "Document.h"

#include "Preferences.h"
#include "calc/WireLength.h"
#include "io/TbhFile.h"
#include "model/Library.h"

namespace tbh::app {

Document::Document(QObject *parent)
    : QObject(parent)
{
    connect(&m_undoStack, &QUndoStack::cleanChanged, this,
            [this](bool) { emit modifiedChanged(isModified()); });
    connect(&m_model, &HarnessModel::cutMarksChanged, this, [this] { setCutMarksChanged(true); });
    newHarness();
}

Document::~Document()
{
    // The undo stack clears itself when destroyed, which would emit cleanChanged (and so
    // modifiedChanged) to receivers, such as the main window, that may already be gone.
    m_undoStack.blockSignals(true);
}

void Document::newHarness()
{
    setRecovered(false);
    setCutMarksChanged(false);
    Harness harness;
    harness.info.name = tr("Untitled harness");
    harness.info.units = preferences::defaultUnits();
    harness.settings.lengthRoundingIncrementMm = calc::standardRoundingMm(harness.info.units);
    harness.settings.maxIdents = preferences::maxIdents();
    harness.createdAt = QDateTime::currentDateTimeUtc();
    m_undoStack.clear();
    m_model.reset(std::move(harness));
    setFilePath({});
}

bool Document::open(const QString &path, QString *error)
{
    auto harness = io::readTbhFile(path, error);
    if (!harness)
        return false;
    // Every drawing used to get 1 mm, which listed 6 in as 6.02 in. On an inch drawing that value
    // is the old default, so it becomes today's standard; any other rounding was chosen and stays.
    if (harness->info.units == Units::Inches && harness->settings.lengthRoundingIncrementMm == 1.0)
        harness->settings.lengthRoundingIncrementMm = calc::standardRoundingMm(Units::Inches);
    m_undoStack.clear();
    m_model.reset(std::move(*harness));
    setFilePath(path);
    setRecovered(false);
    setCutMarksChanged(false);
    return true;
}

bool Document::openRecovered(const QString &recoveryPath, const QString &originalPath, QString *error)
{
    if (!open(recoveryPath, error))
        return false;
    setFilePath(originalPath);
    setRecovered(true);
    return true;
}

bool Document::writeCopy(const QString &path, QString *error) const
{
    // Embed the library entries this harness uses so it opens the same elsewhere.
    Harness harness = m_model.harness();
    harness.library = usedLibraryEntries(harness, m_model.library());
    return io::writeTbhFile(path, harness, error);
}

bool Document::saveAs(const QString &path, QString *error)
{
    if (!writeCopy(path, error))
        return false;
    m_undoStack.setClean();
    setFilePath(path);
    setRecovered(false);
    setCutMarksChanged(false);
    return true;
}

void Document::setRecovered(bool recovered)
{
    setFlag(m_recovered, recovered);
}

void Document::setCutMarksChanged(bool changed)
{
    setFlag(m_cutMarksChanged, changed);
}

void Document::setFlag(bool &flag, bool value)
{
    if (flag == value)
        return;
    const bool wasModified = isModified();
    flag = value;
    if (isModified() != wasModified)
        emit modifiedChanged(isModified());
}

void Document::setFilePath(const QString &path)
{
    if (m_filePath == path)
        return;
    m_filePath = path;
    emit filePathChanged();
}

} // namespace tbh::app
