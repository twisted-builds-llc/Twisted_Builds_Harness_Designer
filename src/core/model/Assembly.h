// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "model/Harness.h"

#include <QSet>

namespace tbh {

// #13 assemblies: a saved group of connectors (an ECU with its plugs), splices and free
// ends with their pins, circuit text and the wires between them. An assembly is a fragment
// (model/Fragment.h) kept in a .tbh file; its info.name and info.description name it.

// What an assembly holds, for the Insert Assembly list.
struct AssemblyContents
{
    int connectors = 0;
    int pins = 0;
    int splices = 0;
    int wires = 0;

    bool operator==(const AssemblyContents &) const = default;
};
AssemblyContents assemblyContents(const Harness &assembly);

// Readies an assembly for inserting into `target` (decision 6: a copy, never a link):
// every item gets a fresh id (so inserting into the drawing it was saved from copies too).
// Connector and splice collisions get "-n" suffixes ("ECU" becomes "ECU-2"); cable labels
// increment trailing digits ("TP-1" becomes "TP-2"), or get "-n" suffixes if unnumbered.
// Free end labels (power and ground symbols such as "GND") are kept: several are normal.
// #16: a pre-made part (info.premade set) is also tagged: every connector and wire gets
// PremadeTag{info.partNumber, a new instance id}, so each insert is one more part bought.
void prepareAssembly(Harness &assembly, const Harness &target);

// `label` if it is not in `used`, else the next free one: a number at its end counts on ("J1"
// becomes "J2"), other names get one ("ECU" becomes "ECU-2"). The result is added to `used`.
QString nextFreeLabel(const QString &label, QSet<QString> &used);
// Gives pasted copies labels not used in `target`, so two connectors are never both "J1",
// nor two cables both "TP-1".
// Free ends only when numbered ("TP1") and drawn without a symbol: several "GND" are normal.
void labelCopies(Harness &fragment, const Harness &target);

// #16 pre-made parts (pigtails, patch cords), saved like assemblies (D12-1).
// The kind a selection most likely is: a pigtail if it has a connector, else a patch cord.
PremadeKind guessPremadeKind(const Harness &assembly);
// Why `assembly` cannot be saved as a pre-made part bought as `partNumber`, or "" if it can:
// it needs a part number, at least one wire, and every wire its supplied length.
QString premadeProblem(const Harness &assembly, const QString &partNumber);
// Marks `assembly` as a pre-made part of `kind` bought as `partNumber`. Wire ends on a pin of
// one of its connectors come crimped (the pin's terminal part number); ends on the free ends
// in `crimpedFreeEnds` (id -> the contact's part number) too; all other ends are bare.
// `includes`: what else comes with it (the Included parts checklist; pigtails only).
void makePremade(Harness &assembly, PremadeKind kind, const QString &partNumber,
                 const QHash<QString, QString> &crimpedFreeEnds, const PremadeIncludes &includes);

// #16 D12-3 (a): Detach from pre-made part. Every connector and wire of the placed copy
// `partNumber` / `instance` becomes an ordinary part again: its tag, crimped ends and Trim to
// are cleared (so the BOM counts its housing, contacts and wire again); lengths, routes,
// labels and the rest stay. Other copies are not touched. Returns how many items changed.
int detachPremade(Harness &harness, const QString &partNumber, const QString &instance);

} // namespace tbh
