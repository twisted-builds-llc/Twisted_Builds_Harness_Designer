// SPDX-License-Identifier: GPL-3.0-or-later
#include "model/Assembly.h"

#include "model/Contacts.h"
#include "model/Fragment.h"

#include <QCoreApplication>
#include <QSet>

namespace tbh {

AssemblyContents assemblyContents(const Harness &assembly)
{
    AssemblyContents contents;
    contents.connectors = int(assembly.connectors.size());
    for (const Connector &c : assembly.connectors)
        contents.pins += cavityCount(c.pins);
    contents.splices = int(assembly.splices.size());
    contents.wires = int(assembly.wires.size());
    return contents;
}

namespace {

// Translation context for this file (picked up by lupdate).
class Tr
{
    Q_DECLARE_TR_FUNCTIONS(tbh::Assembly)
};

// `label`, or with the next free "-n" if it is taken; the result is marked taken.
QString freeLabel(const QString &label, QSet<QString> &used)
{
    if (label.isEmpty())
        return label;
    QString result = label;
    for (int n = 2; used.contains(result); ++n)
        result = label + u'-' + QString::number(n);
    used.insert(result);
    return result;
}

} // namespace

QString nextFreeLabel(const QString &label, QSet<QString> &used)
{
    if (label.isEmpty() || !used.contains(label)) {
        used.insert(label);
        return label;
    }
    qsizetype digits = label.size();
    while (digits > 0 && label[digits - 1].isDigit())
        --digits;
    bool ok = false;
    qlonglong number = label.mid(digits).toLongLong(&ok);
    if (!ok)
        return freeLabel(label, used); // "ECU" (or a number too long to count on)
    QString result;
    do {
        result = label.left(digits) + QString::number(++number);
    } while (used.contains(result));
    used.insert(result);
    return result;
}

void labelCopies(Harness &fragment, const Harness &target)
{
    QSet<QString> connectors, splices, freeEnds, cables;
    for (const Connector &c : target.connectors)
        connectors.insert(c.label);
    for (const Splice &s : target.splices)
        splices.insert(s.label);
    for (const FreeEnd &f : target.freeEnds)
        freeEnds.insert(f.label);
    for (const Cable &c : target.cables)
        cables.insert(c.label);
    for (Connector &c : fragment.connectors)
        c.label = nextFreeLabel(c.label, connectors);
    for (Splice &s : fragment.splices)
        s.label = nextFreeLabel(s.label, splices);
    for (FreeEnd &f : fragment.freeEnds) {
        if (f.symbol == SchematicSymbol::None && !f.label.isEmpty() && f.label.back().isDigit())
            f.label = nextFreeLabel(f.label, freeEnds);
    }
    for (Cable &c : fragment.cables)
        c.label = nextFreeLabel(c.label, cables);
}

void prepareAssembly(Harness &assembly, const Harness &target)
{
    assignNewIds(assembly);
    if (assembly.info.premade != PremadeKind::None) {
        const PremadeTag tag{assembly.info.partNumber.trimmed(), newId(), {},
                             int(assembly.connectors.size() + assembly.wires.size())};
        for (Connector &c : assembly.connectors) {
            c.premade = tag;
            c.premade.includes = assembly.info.premadeIncludes;
        }
        for (Wire &w : assembly.wires)
            w.premade = tag;
    }
    QSet<QString> connectorLabels;
    for (const Connector &c : target.connectors)
        connectorLabels.insert(c.label);
    for (Connector &c : assembly.connectors)
        c.label = freeLabel(c.label, connectorLabels);
    QSet<QString> spliceLabels;
    for (const Splice &s : target.splices)
        spliceLabels.insert(s.label);
    for (Splice &s : assembly.splices)
        s.label = freeLabel(s.label, spliceLabels);
    QSet<QString> cableLabels;
    for (const Cable &c : target.cables)
        cableLabels.insert(c.label);
    for (Cable &c : assembly.cables)
        c.label = nextFreeLabel(c.label, cableLabels);
}

PremadeKind guessPremadeKind(const Harness &assembly)
{
    return assembly.connectors.empty() ? PremadeKind::PatchCord : PremadeKind::Pigtail;
}

namespace {

// What was typed for the wire. #34: the shield of a coax or shielded wire is as long as the wire
// inside it, whose length is the one typed for the whole cable.
std::optional<double> suppliedLengthMm(const Harness &assembly, const Wire &wire)
{
    if (wire.lengthOverrideMm)
        return wire.lengthOverrideMm;
    for (const Cable &c : assembly.cables)
        if (c.singleConductor() && c.shieldWireId == wire.id)
            for (const Wire &center : assembly.wires)
                if (center.id == c.wireIds.front())
                    return center.lengthOverrideMm;
    return std::nullopt;
}

} // namespace

QString premadeProblem(const Harness &assembly, const QString &partNumber)
{
    if (partNumber.trimmed().isEmpty())
        return Tr::tr("A pre-made part needs the part number it is bought as.");
    if (assembly.wires.empty())
        return Tr::tr("A pre-made part needs at least one wire.");
    for (const Wire &w : assembly.wires)
        if (!suppliedLengthMm(assembly, w))
            return Tr::tr("Every wire of a pre-made part needs its supplied length (Properties > Length override).");
    return {};
}

void makePremade(Harness &assembly, PremadeKind kind, const QString &partNumber,
                 const QHash<QString, QString> &crimpedFreeEnds, const PremadeIncludes &includes)
{
    assembly.info.premade = kind;
    // A patch cord has no housing: nothing but its crimped ends comes with it.
    assembly.info.premadeIncludes = assembly.connectors.empty() ? PremadeIncludes{} : includes;
    assembly.info.partNumber = partNumber.trimmed();
    QSet<QString> connectorIds;
    for (const Connector &c : assembly.connectors)
        connectorIds.insert(c.id);
    auto crimp = [&](const WireEnd &end) -> std::optional<QString> {
        if (const auto *pin = std::get_if<PinRef>(&end); pin && connectorIds.contains(pin->connectorId))
            return QString(); // the pin's terminal part number
        if (const auto *free = std::get_if<FreeEndRef>(&end); free && crimpedFreeEnds.contains(free->freeEndId))
            return crimpedFreeEnds.value(free->freeEndId).trimmed();
        return std::nullopt;
    };
    for (Wire &w : assembly.wires) {
        w.lengthOverrideMm = suppliedLengthMm(assembly, w);
        w.crimpA = crimp(w.endA);
        w.crimpB = crimp(w.endB);
    }
}

int detachPremade(Harness &harness, const QString &partNumber, const QString &instance)
{
    auto ofCopy = [&](const PremadeTag &tag) {
        return tag.isSet() && tag.partNumber == partNumber && tag.instance == instance;
    };
    int changed = 0;
    for (Connector &c : harness.connectors)
        if (ofCopy(c.premade)) {
            c.premade = {};
            ++changed;
        }
    for (Wire &w : harness.wires)
        if (ofCopy(w.premade)) {
            w.premade = {};
            w.crimpA.reset();
            w.crimpB.reset();
            w.trimToMm.reset();
            ++changed;
        }
    return changed;
}

} // namespace tbh
