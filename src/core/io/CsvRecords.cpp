// SPDX-License-Identifier: GPL-3.0-or-later
#include "io/CsvRecords.h"

namespace tbh::io {

namespace {

// Splits CSV text into records: quoted cells may hold separators, quotes ("") and newlines.
std::vector<CsvRecord> parseRecords(const QString &text, QChar separator)
{
    std::vector<CsvRecord> records;
    CsvRecord record{1, {}};
    QString cell;
    bool quoted = false;
    int line = 1;
    auto endRecord = [&] {
        record.cells << cell;
        cell.clear();
        const bool blank = record.cells.size() == 1 && record.cells.first().trimmed().isEmpty();
        if (!blank)
            records.push_back(record);
        record = CsvRecord{line, {}};
    };
    for (qsizetype i = 0; i < text.size(); ++i) {
        const QChar c = text[i];
        if (quoted) {
            if (c == u'"' && i + 1 < text.size() && text[i + 1] == u'"') {
                cell += u'"';
                ++i;
            } else if (c == u'"') {
                quoted = false;
            } else {
                if (c == u'\n')
                    ++line;
                cell += c;
            }
        } else if (c == u'"') {
            quoted = true;
        } else if (c == separator) {
            record.cells << cell;
            cell.clear();
        } else if (c == u'\n') {
            ++line;
            endRecord();
        } else if (c != u'\r') {
            cell += c;
        }
    }
    if (!cell.isEmpty() || !record.cells.isEmpty())
        endRecord();
    return records;
}

// The separator the header line uses most: ',' or ';'.
QChar detectSeparator(const QString &text)
{
    int commas = 0, semicolons = 0;
    bool quoted = false;
    for (const QChar c : text) {
        if (c == u'"')
            quoted = !quoted;
        else if (!quoted && c == u'\n')
            break;
        else if (!quoted && c == u',')
            ++commas;
        else if (!quoted && c == u';')
            ++semicolons;
    }
    return semicolons > commas ? u';' : u',';
}

} // namespace

std::vector<CsvRecord> readCsvRecords(const QByteArray &data)
{
    QString text = QString::fromUtf8(data);
    if (text.startsWith(QChar(0xFEFF)))
        text.remove(0, 1);
    return parseRecords(text, detectSeparator(text));
}

} // namespace tbh::io
