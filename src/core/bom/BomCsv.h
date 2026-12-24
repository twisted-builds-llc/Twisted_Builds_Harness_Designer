// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "bom/Bom.h"

namespace tbh::bom {

// Supplied (#16): pre-made wires; written only when there are any (bomToCsv(), per-section
// export), so a CSV without pre-made parts is unchanged.
// SpliceCoverings (Phase 12): written only when a splice has a covering.
enum class CsvSection { Wires, CutList, Supplied, SpliceCoverings, Cables, Sleeving, Parts, Extras };
// Every section, in the order bomToCsv() writes them.
inline constexpr CsvSection kCsvSections[] = {CsvSection::Wires,    CsvSection::CutList,
                                              CsvSection::Supplied, CsvSection::SpliceCoverings,
                                              CsvSection::Cables,   CsvSection::Sleeving,
                                              CsvSection::Parts,    CsvSection::Extras};
// False for the Supplied / Splice coverings section of a BOM without any: left out of exports.
bool sectionExported(const Bom &bom, CsvSection section);

// The sections of the printed BOM, in print order (PdfExport bomBlocks()).
inline constexpr CsvSection kPrintedBomSections[] = {CsvSection::Parts, CsvSection::Wires, CsvSection::Cables,
                                                     CsvSection::Sleeving, CsvSection::Extras};

// BOM item numbers (balloons, D10-2-2): the printed BOM's rows in print order, numbered 1..N
// straight through kPrintedBomSections. Each vector parallels the Bom vector of that name.
struct ItemNumbers
{
    std::vector<int> parts, wires, cables, sleeving, extras;
};
ItemNumbers itemNumbers(const Bom &bom);
// The item number of a place on the layout.
int itemNumber(const ItemNumbers &numbers, const ItemPlace &place);

// RFC 4180 CSV (comma separated, CRLF line ends, fields quoted when needed). Numbers use
// '.' as the decimal point so spreadsheets import them the same everywhere; lengths are in
// `units` with the unit in the column header.
QString sectionToCsv(const Bom &bom, CsvSection section, Units units);
// The same section as rows of text: the header row, then one row per line (lengths in
// `units`, numbers as in the CSV). Used for the printed BOM sheets.
std::vector<QStringList> sectionRows(const Bom &bom, CsvSection section, Units units);
// The section's title, e.g. "Parts".
QString bomSectionTitle(CsvSection section);
// All sections in one file, each preceded by a title row and separated by a blank row.
QString bomToCsv(const Bom &bom, Units units);
// "Cable" or "Shield braid".
QString cableKindName(CableLine::Kind kind);
// The cut list's Cable column: the cables the wire is in, e.g. "TP1, CAN", or "CAN shield".
QString cutLineCableText(const CutLine &line);
// File-name friendly section name ("wires", "cut-list"...), for one file per section.
QString sectionFileName(CsvSection section);

} // namespace tbh::bom
