// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QByteArray>
#include <QStringList>

#include <vector>

namespace tbh::io {

struct CsvRecord
{
    int line = 0; // where the record starts, 1-based
    QStringList cells;
};

// Splits a CSV file (UTF-8, comma or semicolon separated, whichever the first line uses) into
// records. Quoted cells may hold separators, quotes ("") and newlines; blank lines are left out.
std::vector<CsvRecord> readCsvRecords(const QByteArray &data);

} // namespace tbh::io
