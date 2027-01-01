// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

// Connector parts from a spreadsheet: one CSV file with a row per housing, terminal, seal,
// cavity plug or boot. Columns are found by their header, in any order; unknown columns are
// ignored. Comma or semicolon separated (whichever the header line uses), optional quotes,
// UTF-8 with or without a byte order mark.
//
// Columns (header text, case-insensitive):
//   Type            housing | terminal | seal | plug | boot | ident | splice   (required)
//   Part number                                                (required)
//   Manufacturer, Description
//   Family          housings
//   Contacts        housings: male | female | none (also pins / sockets)
//   Cavities        housings: label pattern, e.g. "1-12" or "A1-A8, B1-B8" (required)
//   Terminals, Seals, Plugs   housings: compatible part numbers, separated by ";" or ","
//   Wire from, Wire to        terminals: e.g. "20 AWG", "0.5 mm2" (no unit = AWG), or both
//                             ratings of a dual-rated part: "20 AWG / 0.5 mm2"
//   Insulation min, Insulation max   terminals and seals: outer diameter in mm
//   Boot kind       boots: straight | 45 | 90 | t | y | multi-leg | inline (default straight)
//   Material, Adhesive   boots
//   Openings        boots: "label expanded/recovered" per opening in mm, separated by ";",
//                   e.g. "A 25.4/11.4; B 12.7/4.3" (connector end first); a size may be blank
//   Fits connectors boots: housing part numbers, separated by ";" or ","
//   Contact size    terminals, seals, plugs: the contact size they are made for, e.g. "16";
//                   housings: sizes of its cavities, "size: cavities" separated by ";",
//                   e.g. "20: 1-26; 16: 27-29" (also read from "Contact sizes")

//   Digit, Color, Size   ident markers: the digit (required), its color code (empty = the
//                   usual one for the digit) and the size on the packet; Insulation min / max
//                   are the wires they take

//   Splice style    splices: butt (each end takes Wire from to Wire to; the default) | parallel (all
//                   the wires together do)
//   Outer diameter, Length   splices: their own size in mm

//   Price           what one costs, e.g. "0.21" (kept with the library's prices)

#include "model/Harness.h"

#include <QByteArray>
#include <QStringList>

namespace tbh::io {

struct PartsCsv
{
    std::vector<ConnectorPart> connectorParts;
    std::vector<PinPart> pinParts;
    std::vector<BootPart> bootParts;
    std::vector<IdentPart> identParts;
    std::vector<SplicePart> spliceParts;
    std::vector<PartPrice> prices; // of the parts above that have one
    // "Line 4: ..." for each row that was skipped, or why the file was not read at all.
    QStringList problems;
};

// Reads the rows. Imported parts are the user's own data: not approximate. A part number
// repeated in the file keeps its last row.
// Whether `data` is this program's own format: it has the Type and Part number columns, and a
// type it knows. Files from suppliers are read by io/SupplierCsv.h.
bool isPartsCsv(const QByteArray &data);

PartsCsv readPartsCsv(const QByteArray &data);

// A template: the header and one example row per type.
QByteArray partsCsvTemplate();

// Adds `imported` to `library`: parts with a part number already there (same kind for pin
// parts; boots among boots) replace that entry, others are appended. Counts go to `added` and `replaced`.
// Prices in the file are noted as of `date` ("2026-12-26").
void mergeImportedParts(Library &library, const PartsCsv &imported, int *added, int *replaced, const QString &date = {});

} // namespace tbh::io
