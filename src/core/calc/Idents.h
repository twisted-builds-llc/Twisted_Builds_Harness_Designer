// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

// Ident markers (#29): small colored heat shrink sleeves on a wire's ends. Each color stands
// for a digit, so a row of them spells the circuit number. The first marker of a list is the
// one nearest the connector.

#include "model/Harness.h"

namespace tbh::calc {

// The digits of a circuit ID, in order: "C012" -> "012"; "" if it has none.
QString identDigits(const QString &circuitId);

// The color code a digit has unless the parts library says otherwise, as numbered in
// MIL-STD-681: 0 BLK, 1 BRN, 2 RED, 3 ORN, 4 YEL, 5 GRN, 6 BLU, 7 VIO, 8 GRY, 9 WHT.
QString defaultIdentColor(int digit);

// The markers on one end of a wire: end B has end A's unless it has its own.
QString wireIdents(const Wire &wire, bool endB);

// "0-1-2"; "" without markers.
QString identText(const QString &digits);
// Both ends in one text: "0-1-2" where they match, else "A 0-1-2; B 0-1-3" ("none" for an
// end without any); "" where neither has markers.
QString identText(const QString &endA, const QString &endB);

// The library's marker for `digit` on a wire of this outer diameter: the first one listed
// for the digit whose wire range takes it. nullptr: none fits.
const IdentPart *identPartFor(const Library &library, int digit, double wireOdMm);

struct IdentMarker
{
    int digit = 0;
    QString color;                   // color code: the part's, else defaultIdentColor()
    const IdentPart *part = nullptr; // points into the library passed in

    bool operator==(const IdentMarker &) const = default;
};
// `digits` as markers on `wire`, nearest the connector first.
std::vector<IdentMarker> identMarkers(const Library &library, const Wire &wire, const QString &digits);

// Gives the wire a new circuit ID. Markers that spelled the old one spell the new one;
// markers set to something else stay.
void changeCircuitId(Wire &wire, const QString &circuitId);

// Puts the markers for its circuit ID on both ends.
void fillIdents(Wire &wire);

} // namespace tbh::calc
