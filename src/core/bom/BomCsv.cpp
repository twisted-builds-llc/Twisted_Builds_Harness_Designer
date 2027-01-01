// SPDX-License-Identifier: GPL-3.0-or-later
#include "bom/BomCsv.h"

#include "calc/Idents.h"
#include "model/Queries.h"

#include <QCoreApplication>
#include <QLocale>

#include <algorithm>

namespace tbh::bom {

namespace {
// Translation context for this file (picked up by lupdate).
class Tr
{
    Q_DECLARE_TR_FUNCTIONS(tbh::bom::BomCsv)
};
} // namespace

namespace {

QString field(const QString &value)
{
    if (value.contains(QLatin1Char(',')) || value.contains(QLatin1Char('"')) || value.contains(QLatin1Char('\n'))
        || value.contains(QLatin1Char('\r'))) {
        QString escaped = value;
        escaped.replace(QLatin1Char('"'), QStringLiteral("\"\""));
        return QLatin1Char('"') + escaped + QLatin1Char('"');
    }
    return value;
}

QString row(const QStringList &fields)
{
    QStringList escaped;
    for (const QString &f : fields)
        escaped.append(field(f));
    return escaped.join(QLatin1Char(',')) + QStringLiteral("\r\n");
}

QString number(double value, int decimals)
{
    QString text = QLocale::c().toString(value, 'f', decimals);
    if (text.contains(QLatin1Char('.'))) {
        while (text.endsWith(QLatin1Char('0')))
            text.chop(1);
        if (text.endsWith(QLatin1Char('.')))
            text.chop(1);
    }
    return text;
}

// At the drawing's precision (formatLength(): 2 decimals in inches, 1 in mm and cm), every
// value with the same number of decimals; only an all-zero fraction is dropped ("50", not
// "50.00"). '.' decimal point, as in the rest of the CSV.
QString length(double mm, Units units)
{
    const int decimals = units == Units::Inches ? 2 : 1;
    QString text = QLocale::c().toString(mmToUnits(mm, units), 'f', decimals);
    const QString zero = QLatin1Char('.') + QString(decimals, QLatin1Char('0'));
    if (text.endsWith(zero))
        text.chop(zero.size());
    return text;
}

QString gauge(const Gauge &g)
{
    return number(g.value, 3) + (g.system == GaugeSystem::Awg ? QStringLiteral(" AWG") : QStringLiteral(" mm2"));
}

QString partNumberOrNone(const QString &pn)
{
    return pn.isEmpty() ? Tr::tr("(no part number)") : pn;
}

QString categoryName(PartCategory c)
{
    switch (c) {
    case PartCategory::Premade:
        return Tr::tr("Pre-made");
    case PartCategory::Connector:
        return Tr::tr("Connector");
    case PartCategory::Backshell:
        return Tr::tr("Backshell");
    case PartCategory::Boot:
        return Tr::tr("Boot");
    case PartCategory::Accessory:
        return Tr::tr("Accessory");
    case PartCategory::Terminal:
        return Tr::tr("Terminal");
    case PartCategory::Seal:
        return Tr::tr("Seal");
    case PartCategory::CavityPlug:
        return Tr::tr("Cavity plug");
    case PartCategory::Splice:
        return Tr::tr("Splice");
    case PartCategory::IdentMarker:
        return Tr::tr("Ident marker");
    case PartCategory::Label:
        return Tr::tr("Label");
    case PartCategory::Tie:
        return Tr::tr("Tie / strain relief");
    }
    return {};
}

QString sectionTitle(CsvSection section)
{
    switch (section) {
    case CsvSection::Wires:
        return Tr::tr("Wire");
    case CsvSection::CutList:
        return Tr::tr("Cut list");
    case CsvSection::Supplied:
        return Tr::tr("Supplied (pre-made)");
    case CsvSection::SpliceCoverings:
        return Tr::tr("Splice coverings");
    case CsvSection::Cables:
        return Tr::tr("Cables");
    case CsvSection::Sleeving:
        return Tr::tr("Sleeving");
    case CsvSection::Parts:
        return Tr::tr("Parts");
    case CsvSection::Extras:
        return Tr::tr("Other items");
    }
    return {};
}

} // namespace

QString partCategoryName(PartCategory category)
{
    return categoryName(category);
}

QString csvRow(const QStringList &fields)
{
    return row(fields);
}

QString csvNumber(double value, int decimals)
{
    return number(value, decimals);
}

QString bomSectionTitle(CsvSection section)
{
    return sectionTitle(section);
}

QString cableKindName(CableLine::Kind kind)
{
    return kind == CableLine::Kind::Cable  ? Tr::tr("Cable")
           : kind == CableLine::Kind::Coax ? Tr::tr("Coax")
                                           : Tr::tr("Shield braid");
}

QString cutLineCableText(const CutLine &line)
{
    if (line.shield && !line.cables.isEmpty())
        return Tr::tr("%1 shield").arg(line.cables.front());
    return line.cables.join(QStringLiteral(", "));
}

QStringList cableCutNotes(const CutLine &line, Units units)
{
    QStringList notes;
    for (const CutLine::Conductor &c : line.conductors) {
        // A hundredth of a millimetre: lengths are stored as typed.
        if (line.cutMm && c.cutMm && *c.cutMm < *line.cutMm - 0.01)
            notes << Tr::tr("trim %1 to %2 %3").arg(c.name, length(*c.cutMm, units), unitsSymbol(units));
        if (!c.shield && c.gauge != line.gauge)
            notes << Tr::tr("%1 is %2").arg(c.name, gaugeText(c.gauge));
        if (!c.identsA.isEmpty() || !c.identsB.isEmpty())
            notes << Tr::tr("%1 idents %2").arg(c.name, calc::identText(c.identsA, c.identsB));
    }
    return notes;
}

QString sectionFileName(CsvSection section)
{
    switch (section) {
    case CsvSection::Wires:
        return QStringLiteral("wires");
    case CsvSection::CutList:
        return QStringLiteral("cut-list");
    case CsvSection::Supplied:
        return QStringLiteral("supplied");
    case CsvSection::SpliceCoverings:
        return QStringLiteral("splice-coverings");
    case CsvSection::Cables:
        return QStringLiteral("cables");
    case CsvSection::Sleeving:
        return QStringLiteral("sleeving");
    case CsvSection::Parts:
        return QStringLiteral("parts");
    case CsvSection::Extras:
        return QStringLiteral("other-items");
    }
    return {};
}

ItemNumbers itemNumbers(const Bom &bom)
{
    ItemNumbers numbers;
    int next = 1;
    for (CsvSection section : kPrintedBomSections) {
        auto number = [&](std::vector<int> &out, size_t count) {
            for (size_t i = 0; i < count; ++i)
                out.push_back(next++);
        };
        switch (section) {
        case CsvSection::Parts:
            number(numbers.parts, bom.parts.size());
            break;
        case CsvSection::Wires:
            number(numbers.wires, bom.wires.size());
            break;
        case CsvSection::Cables:
            number(numbers.cables, bom.cables.size());
            break;
        case CsvSection::Sleeving:
            number(numbers.sleeving, bom.sleeving.size());
            break;
        case CsvSection::Extras:
            number(numbers.extras, bom.extras.size());
            break;
        case CsvSection::CutList:
            break; // not on the printed BOM
        }
    }
    return numbers;
}

int itemNumber(const ItemNumbers &numbers, const ItemPlace &place)
{
    const std::vector<int> &list = place.lineKind == ItemPlace::Line::Part    ? numbers.parts
                                   : place.lineKind == ItemPlace::Line::Cable ? numbers.cables
                                                                              : numbers.sleeving;
    return place.line < list.size() ? list[place.line] : 0;
}

std::vector<QStringList> sectionRows(const Bom &bom, CsvSection section, Units units)
{
    const QString u = unitsSymbol(units);
    std::vector<QStringList> csv;
    switch (section) {
    case CsvSection::Wires:
        csv.push_back({Tr::tr("Color"), Tr::tr("Stripe"), Tr::tr("Gauge"), Tr::tr("Wire type"), Tr::tr("Pieces"),
                    Tr::tr("Length (%1)").arg(u), Tr::tr("Length with waste (%1)").arg(u), Tr::tr("Pieces without length")});
        for (const WireLine &w : bom.wires)
            csv.push_back({w.baseColor, w.stripeColor, gauge(w.gauge), w.wireTypeName.isEmpty() ? w.wireTypeId : w.wireTypeName,
                        QString::number(w.pieces), length(w.lengthMm, units), length(w.lengthWithWasteMm, units),
                        QString::number(w.piecesWithoutLength)});
        break;
    case CsvSection::Supplied:
        csv.push_back({Tr::tr("Circuit ID"), Tr::tr("Wire"), Tr::tr("End A"), Tr::tr("End B"), Tr::tr("Color"),
                       Tr::tr("Stripe"), Tr::tr("Gauge"), Tr::tr("Wire type"), Tr::tr("Pre-made part"),
                       Tr::tr("Supplied length (%1)").arg(u), Tr::tr("Trim to (%1)").arg(u)});
        for (const SuppliedLine &s : bom.supplied)
            csv.push_back({s.circuitId, s.name, s.endA, s.endB, s.baseColor, s.stripeColor, gauge(s.gauge), s.wireTypeName,
                           s.partNumber, s.suppliedMm ? length(*s.suppliedMm, units) : QString(),
                           s.trimToMm ? length(*s.trimToMm, units) : QString()});
        break;
    case CsvSection::SpliceCoverings:
        csv.push_back({Tr::tr("Splice"), Tr::tr("Covering"), Tr::tr("Part"), Tr::tr("Cut length (%1)").arg(u)});
        for (const SpliceCoveringLine &c : bom.spliceCoverings)
            csv.push_back({c.spliceLabel, coveringKindName(c.kind), c.part, length(c.lengthMm, units)});
        break;
    case CsvSection::CutList:
        csv.push_back({Tr::tr("Circuit ID"), Tr::tr("Wire"), Tr::tr("End A"), Tr::tr("End B"), Tr::tr("Color"), Tr::tr("Stripe"), Tr::tr("Gauge"), Tr::tr("Wire type"),
                    Tr::tr("Cable"), Tr::tr("Cut length (%1)").arg(u), Tr::tr("Note")});
        for (const CutLine &c : bom.cutList)
            csv.push_back({c.circuitId, c.name, c.endA, c.endB, c.baseColor, c.stripeColor, gauge(c.gauge), c.wireTypeName,
                        cutLineCableText(c), c.cutMm ? length(*c.cutMm, units) : QString(),
                        cutLineNote(c, Tr::tr("not routed"), Tr::tr("a branch has no length"),
                                    Tr::tr("manual length"), cableCutNotes(c, units))});
        // #29: after the columns every file has, and only where there are markers.
        if (std::any_of(bom.cutList.begin(), bom.cutList.end(),
                        [](const CutLine &c) { return !c.identsA.isEmpty() || !c.identsB.isEmpty(); })) {
            csv.front() << Tr::tr("Idents A") << Tr::tr("Idents B");
            for (size_t i = 0; i < bom.cutList.size(); ++i)
                csv[i + 1] << calc::identText(bom.cutList[i].identsA) << calc::identText(bom.cutList[i].identsB);
        }
        break;
    case CsvSection::Cables:
        csv.push_back({Tr::tr("Kind"), Tr::tr("Part number"), Tr::tr("Pieces"), Tr::tr("Length (%1)").arg(u),
                    Tr::tr("Length with waste (%1)").arg(u), Tr::tr("Pieces without length"), Tr::tr("Used at")});
        for (const CableLine &c : bom.cables)
            csv.push_back({cableKindName(c.kind), partNumberOrNone(c.partNumber), QString::number(c.pieces),
                        length(c.lengthMm, units), length(c.lengthWithWasteMm, units),
                        QString::number(c.piecesWithoutLength), c.references.join(QStringLiteral("; "))});
        break;
    case CsvSection::Sleeving:
        csv.push_back({Tr::tr("Type"), Tr::tr("Size"), Tr::tr("Pieces"), Tr::tr("Length (%1)").arg(u),
                    Tr::tr("Length with waste (%1)").arg(u)});
        for (const SleevingLine &s : bom.sleeving)
            csv.push_back({s.family, s.known ? s.sizeLabel : Tr::tr("(not in library)"), QString::number(s.pieces),
                        length(s.lengthMm, units), length(s.lengthWithWasteMm, units)});
        break;
    case CsvSection::Parts:
        csv.push_back({Tr::tr("Category"), Tr::tr("Part number"), Tr::tr("Description"), Tr::tr("Quantity"), Tr::tr("Used at")});
        for (const PartLine &p : bom.parts)
            csv.push_back({categoryName(p.category), partNumberOrNone(p.partNumber), p.description,
                        QString::number(p.quantity), p.references.join(QStringLiteral("; "))});
        break;
    case CsvSection::Extras:
        csv.push_back({Tr::tr("Part number"), Tr::tr("Description"), Tr::tr("Quantity"), Tr::tr("Unit"), Tr::tr("Notes")});
        for (const BomExtra &e : bom.extras)
            csv.push_back({e.partNumber, e.description, number(e.quantity, 3), e.unit, e.notes});
        break;
    }
    return csv;
}

QString sectionToCsv(const Bom &bom, CsvSection section, Units units)
{
    QString csv;
    for (const QStringList &fields : sectionRows(bom, section, units))
        csv += row(fields);
    return csv;
}

bool sectionExported(const Bom &bom, CsvSection section)
{
    if (section == CsvSection::Supplied)
        return !bom.supplied.empty();
    if (section == CsvSection::SpliceCoverings)
        return !bom.spliceCoverings.empty();
    return true;
}

QString bomToCsv(const Bom &bom, Units units)
{
    QString csv;
    for (CsvSection section : kCsvSections) {
        if (!sectionExported(bom, section))
            continue;
        if (!csv.isEmpty())
            csv += QStringLiteral("\r\n");
        csv += row({sectionTitle(section)});
        csv += sectionToCsv(bom, section, units);
    }
    return csv;
}

} // namespace tbh::bom
