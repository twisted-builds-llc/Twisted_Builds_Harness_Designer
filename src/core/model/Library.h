// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

// Library helpers. The Library types live in Harness.h because a harness embeds one.

#include "model/Harness.h"

namespace tbh {

// The user's entries plus embedded entries whose ids (part numbers for connector parts) the
// user library lacks. The user's
// own (verified) data wins; files from other machines still resolve their parts.
Library mergeLibraries(const Library &user, const Library &embedded);

// `theirs` with the edits made from `base` to `mine` applied: entries added or changed in
// `mine` are added or replaced, those deleted from it are removed (where both changed the same
// entry, `mine` wins). For saving a shared library someone else saved since it was read.
Library applyLibraryEdits(const Library &base, const Library &mine, const Library &theirs);

// Entries of `library` referenced by the harness (wire types of its wires, sleeving of its
// segments, connector parts by the part numbers on its connectors, pins and free ends), for
// embedding on save.
Library usedLibraryEntries(const Harness &harness, const Library &library);

// How many openings a boot of `kind` has: 2 (connector boots, inline), 3 (T, Y) or at
// least 4 (multi-leg; `exact` false).
int bootOpeningCount(BootKind kind, bool *exact = nullptr);
// Why `part` cannot be saved (no part number, wrong number of openings, repeated or empty
// opening labels, a recovered diameter above its expanded one), or empty.
QString bootPartProblem(const BootPart &part);
// Same for an ident marker.
QString identPartProblem(const IdentPart &part);

// Part numbers to offer for a cavity of housing `housingPartNumber`:
// - the parts of `kind` the housing lists (in its order, also ones missing from the
//   library), when it lists any; otherwise the library's parts of that kind;
// - when `cavitySize` is given (ConnectorPart::cavitySizeFor()), only those of that contact
//   size or of no stated size. If that leaves none, library parts of that size, then the
//   unfiltered list, so a cavity whose parts are not in the library still offers something.
// `part` is null for listed numbers the library lacks.
struct PartChoice
{
    QString partNumber;
    const PinPart *part = nullptr;
    bool madeForHousing = false;
};
std::vector<PartChoice> pinPartChoices(const Library &library, const QString &housingPartNumber,
                                       PinPartKind kind, const QString &cavitySize = {});

// True unless both sizes are given and differ (compared ignoring case and spaces, and a
// leading "size": "Size 16" = "16"). Either side may list several sizes, separated by commas,
// semicolons or slashes ("12, 16", a plug that fits both): they match when any size is shared.
bool contactSizesMatch(const QString &a, const QString &b);

// The housing's cavity sizes as text, one group per size in order of first appearance:
// "20: 1-26; 16: 27-29". Cavities without a size are left out; empty when none have one.
QString cavitySizesText(const ConnectorPart &housing);
// Reads such text against `cavityLabels`: groups separated by ";" or new lines, each
// "size: cavity pattern" (expandPinPattern()). Each cavity at most once; unlisted ones get no
// size. Returns one entry per cavity, or an empty list when no cavity has a size; nullopt and
// `error` for unknown cavities, a missing size or a bad pattern.
std::optional<QStringList> parseCavitySizes(const QString &text, const QStringList &cavityLabels,
                                            QString *error);

// A housing's accessories as text: "Wedgelock: W2S; TPA: 1234-567 x2" (a quantity of 1 is
// not written). Empty when there are none.
QString housingAccessoriesText(const std::vector<HousingAccessory> &accessories);
// Reads such text: entries separated by ";" or new lines, each "name: part number" with an
// optional quantity " xN" (N from 1). Empty text: none. nullopt and `error` for an entry
// without a name or part number, or a bad quantity.
std::optional<std::vector<HousingAccessory>> parseHousingAccessories(const QString &text, QString *error);

} // namespace tbh
