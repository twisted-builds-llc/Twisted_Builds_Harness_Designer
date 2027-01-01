// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

// Bundle diameter (PROJECT_PLAN.md 8.2) and sleeving recommendation (8.3).

#include "model/Harness.h"

namespace tbh::calc {

struct WireDiameter
{
    double odMm = 0.0;
    // True if the library has no OD for this wire type + gauge and odMm is a rough
    // estimate from the gauge alone (see estimatedOuterDiameterMm).
    bool estimated = false;
};

// Rough insulated OD from the gauge: stranded conductor (solid diameter x 1.15) plus a
// 0.5 mm wall. Only a fallback; it is always flagged as an estimate in the UI.
//   AWG n: solid diameter = 0.127 mm * 92^((36 - n) / 39)
//   mm2 A: solid diameter = sqrt(4A / pi)
double estimatedOuterDiameterMm(const Gauge &gauge);

WireDiameter wireOuterDiameter(const Library &library, const Wire &wire);

struct BundleDiameter
{
    double diameterMm = 0.0;
    int wireCount = 0; // wires counted, excluding shields
    std::vector<QString> estimatedWireIds; // wires whose OD was estimated
};

// D = sqrt(sum(d_i^2) / k) with k = settings.packingFactor. A bought cable with a jacket
// diameter whose conductors all run in `wireIds` counts as one item of that diameter (its
// conductors and shield are inside; wireCount still counts the conductors). The shield
// wire of a built cable is a braid over its wires and is not counted.
BundleDiameter bundleDiameter(const Harness &harness, const Library &library,
                              const std::vector<QString> &wireIds);

enum class SleevingFit {
    Fits,
    TooSmall,       // inner diameter < D * (1 + margin)
    ShrinkTooLoose, // heat shrink fits over, but its recovered diameter is larger than D
};

SleevingFit checkSleeving(const Sleeving &sleeving, double bundleMm, double marginPercent);

struct SleevingRecommendation
{
    const Sleeving *sleeving = nullptr; // null: nothing in the family is big enough
    double requiredInnerDiameterMm = 0.0;
    SleevingFit fit = SleevingFit::Fits;
};

// The splice's own size: as typed, else its library part's (SplicePart, #47).
struct SpliceBody
{
    std::optional<double> diameterMm;
    std::optional<double> lengthMm;
};
SpliceBody spliceBody(const Library &library, const Splice &splice);

// Splice covering: the part over `splice` and how it fits the wires there (all wires ending
// on it, bundled as bundleDiameter(), with the harness's sleeving margin) and the splice
// itself (spliceBody(), no margin: the same size is enough). Heat shrink: the
// chosen part, or Auto: the smallest heat shrink allowed by covering.autoPick that Fits
// (none: fit says why). It grips when it shrinks to the larger of wires and splice.
// Tape / Other: the chosen library part, not fitted (Fits). nullptr sleeving: no covering,
// no library part chosen, or Auto found none.
struct SpliceCoveringPick
{
    const Sleeving *sleeving = nullptr;
    bool automatic = false;
    double bundleMm = 0.0;
    int wireCount = 0; // wires at the splice (0: nothing to fit yet)
    SleevingFit fit = SleevingFit::Fits;
    bool tooShort = false; // heat shrink shorter than the splice (spliceBody())
};
// Whether the splice is already in the vehicle: wires land on it, all of them factory wires.
// Its covering is neither bought nor checked.
bool isFactorySplice(const Harness &harness, const QString &spliceId);

SpliceCoveringPick spliceCoveringPart(const Harness &harness, const Library &library, const Splice &splice);

// Smallest entry of `family` whose inner diameter is >= D * (1 + margin).
SleevingRecommendation recommendSleeving(const Library &library, const QString &family, double bundleMm,
                                         double marginPercent);

} // namespace tbh::calc
