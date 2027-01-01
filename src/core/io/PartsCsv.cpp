// SPDX-License-Identifier: GPL-3.0-or-later
#include "io/PartsCsv.h"

#include "bom/Cost.h"
#include "io/CsvRecords.h"
#include "model/Contacts.h"
#include "model/Library.h"
#include "model/PinLabels.h"
#include "model/Queries.h"

#include <QCoreApplication>
#include <QHash>
#include <QLocale>
#include <QRegularExpression>

namespace tbh::io {

namespace {
// Translation context for this file (picked up by lupdate).
class Tr
{
    Q_DECLARE_TR_FUNCTIONS(tbh::io::PartsCsv)
};

// Header text to a column key: "Insulation min (mm)" -> "insulationmin", "P/N" -> "pn".
QString columnKey(QString header)
{
    static const QRegularExpression parenthesized(QStringLiteral("\\(.*\\)"));
    static const QRegularExpression notAlnum(QStringLiteral("[^a-z0-9]"));
    header = header.toLower().remove(parenthesized).remove(notAlnum);
    if (header == u"pn" || header == u"partno")
        return QStringLiteral("partnumber");
    return header;
}

QStringList splitList(const QString &text)
{
    static const QRegularExpression separators(QStringLiteral("[;,]"));
    QStringList list;
    for (const QString &item : text.split(separators, Qt::SkipEmptyParts)) {
        if (!item.trimmed().isEmpty())
            list << item.trimmed();
    }
    return list;
}

// Empty: nullopt and true. A positive number: it and true. Otherwise false.
bool readDiameter(const QString &text, std::optional<double> *value)
{
    if (text.trimmed().isEmpty()) {
        value->reset();
        return true;
    }
    bool ok = false;
    double v = QLocale::c().toDouble(text.trimmed(), &ok);
    if (!ok)
        v = QLocale().toDouble(text.trimmed(), &ok);
    if (!ok || v <= 0)
        return false;
    *value = v;
    return true;
}

// "A 25.4/11.4; B 12.7/4.3" -> openings; "A; B" has no sizes; "A 25.4/" only expanded.
// nullopt on a malformed entry.
std::optional<std::vector<BootOpening>> readOpenings(const QString &text)
{
    std::vector<BootOpening> openings;
    for (const QString &entry : text.split(u';', Qt::SkipEmptyParts)) {
        const QString trimmed = entry.trimmed();
        if (trimmed.isEmpty())
            continue;
        BootOpening opening;
        const qsizetype space = trimmed.indexOf(u' ');
        opening.label = space < 0 ? trimmed : trimmed.left(space);
        const QString sizes = space < 0 ? QString() : trimmed.mid(space + 1).trimmed();
        if (!sizes.isEmpty()) {
            const QStringList parts = sizes.split(u'/');
            if (parts.size() > 2 || !readDiameter(parts[0], &opening.expandedMm)
                || (parts.size() == 2 && !readDiameter(parts[1], &opening.recoveredMm)))
                return std::nullopt;
        }
        openings.push_back(opening);
    }
    return openings;
}

std::optional<BootKind> readBootKind(const QString &text)
{
    const QString key = columnKey(text);
    if (key.isEmpty() || key == u"straight")
        return BootKind::Straight;
    if (key == u"45" || key == u"45degree")
        return BootKind::Angle45;
    if (key == u"90" || key == u"90degree")
        return BootKind::Angle90;
    if (key == u"t" || key == u"tbreakout")
        return BootKind::TBreakout;
    if (key == u"y" || key == u"ybreakout")
        return BootKind::YBreakout;
    if (key == u"multileg")
        return BootKind::MultiLeg;
    if (key == u"inline" || key == u"inlinetransition")
        return BootKind::Inline;
    return std::nullopt;
}

template<typename T, typename Same>
void putLast(std::vector<T> &list, T item, Same same)
{
    const auto it = std::find_if(list.begin(), list.end(), [&](const T &existing) { return same(existing, item); });
    if (it != list.end())
        *it = std::move(item);
    else
        list.push_back(std::move(item));
}

} // namespace

PartsCsv readPartsCsv(const QByteArray &data)
{
    PartsCsv result;
    const std::vector<CsvRecord> records = readCsvRecords(data);
    if (records.empty()) {
        result.problems << Tr::tr("The file is empty.");
        return result;
    }
    QHash<QString, qsizetype> columns;
    for (qsizetype i = 0; i < records[0].cells.size(); ++i)
        columns.insert(columnKey(records[0].cells[i]), i);
    if (!columns.contains(QStringLiteral("type")) || !columns.contains(QStringLiteral("partnumber"))) {
        result.problems << Tr::tr("The first line must name the columns, including \"Type\" and \"Part number\".");
        return result;
    }

    for (size_t r = 1; r < records.size(); ++r) {
        const CsvRecord &record = records[r];
        auto cell = [&](const char *key) {
            const qsizetype column = columns.value(QLatin1StringView(key), -1);
            return column >= 0 && column < record.cells.size() ? record.cells[column].trimmed() : QString();
        };
        auto problem = [&](const QString &message) {
            result.problems << Tr::tr("Line %1: %2").arg(record.line).arg(message);
        };
        const QString type = cell("type").toLower();
        const QString partNumber = cell("partnumber");
        if (partNumber.isEmpty()) {
            problem(Tr::tr("no part number."));
            continue;
        }
        if (type == u"housing" || type == u"connector") {
            ConnectorPart part;
            part.partNumber = partNumber;
            part.manufacturer = cell("manufacturer");
            part.family = cell("family");
            part.description = cell("description");
            const QString contacts = cell("contacts").toLower();
            if (contacts == u"male" || contacts == u"pins" || contacts == u"pin")
                part.gender = Gender::Male;
            else if (contacts == u"female" || contacts == u"sockets" || contacts == u"socket")
                part.gender = Gender::Female;
            else if (!contacts.isEmpty() && contacts != u"none") {
                problem(Tr::tr("%1: contacts must be male, female or none.").arg(partNumber));
                continue;
            }
            QString error;
            const auto labels = expandPinPattern(cell("cavities"), 1, false, &error);
            if (!labels) {
                problem(Tr::tr("%1: cavities: %2").arg(partNumber, error));
                continue;
            }
            part.cavityLabels = *labels;
            QString sizesText = cell("contactsize");
            for (const char *key : {"contactsizes", "cavitysizes"}) {
                if (sizesText.isEmpty())
                    sizesText = cell(key);
            }
            const auto sizes = parseCavitySizes(sizesText, part.cavityLabels, &error);
            if (!sizes) {
                problem(Tr::tr("%1: contact sizes: %2").arg(partNumber, error));
                continue;
            }
            part.cavitySizes = *sizes;
            part.terminals = splitList(cell("terminals"));
            part.seals = splitList(cell("seals"));
            part.plugs = splitList(cell("plugs"));
            const auto accessories = parseHousingAccessories(cell("accessories"), &error);
            if (!accessories) {
                problem(Tr::tr("%1: accessories: %2").arg(partNumber, error));
                continue;
            }
            part.accessories = *accessories;
            putLast(result.connectorParts, std::move(part),
                    [](const ConnectorPart &a, const ConnectorPart &b) { return a.partNumber == b.partNumber; });
            continue;
        }
        if (type == u"boot") {
            BootPart boot;
            boot.partNumber = partNumber;
            boot.manufacturer = cell("manufacturer");
            boot.family = cell("family");
            boot.description = cell("description");
            boot.material = cell("material");
            boot.adhesive = cell("adhesive");
            const std::optional<BootKind> kind = readBootKind(cell("bootkind"));
            if (!kind) {
                problem(Tr::tr("%1: boot kind must be straight, 45, 90, t, y, multi-leg or inline.").arg(partNumber));
                continue;
            }
            boot.kind = *kind;
            const auto openings = readOpenings(cell("openings"));
            if (!openings) {
                problem(Tr::tr("%1: openings must read like \"A 25.4/11.4; B 12.7/4.3\" (mm).").arg(partNumber));
                continue;
            }
            boot.openings = *openings;
            boot.connectors = splitList(cell("fitsconnectors"));
            if (const QString error = bootPartProblem(boot); !error.isEmpty()) {
                problem(error);
                continue;
            }
            putLast(result.bootParts, std::move(boot),
                    [](const BootPart &a, const BootPart &b) { return a.partNumber == b.partNumber; });
            continue;
        }
        if (type == u"ident" || type == u"ident marker") {
            IdentPart ident;
            ident.partNumber = partNumber;
            ident.manufacturer = cell("manufacturer");
            ident.family = cell("family");
            ident.description = cell("description");
            ident.color = cell("color");
            ident.size = cell("size");
            bool ok = false;
            ident.digit = cell("digit").toInt(&ok);
            if (!ok || ident.digit < 0 || ident.digit > 9) {
                problem(Tr::tr("%1: the digit must be 0 to 9.").arg(partNumber));
                continue;
            }
            if (!readDiameter(cell("insulationmin"), &ident.wireMinMm)
                || !readDiameter(cell("insulationmax"), &ident.wireMaxMm)) {
                problem(Tr::tr("%1: insulation diameters must be positive numbers in millimeters.").arg(partNumber));
                continue;
            }
            if (const QString error = identPartProblem(ident); !error.isEmpty()) {
                problem(error);
                continue;
            }
            putLast(result.identParts, std::move(ident), [](const IdentPart &a, const IdentPart &b) {
                return a.digit == b.digit && a.partNumber == b.partNumber;
            });
            continue;
        }
        if (type == u"splice" || type == u"butt splice" || type == u"parallel splice") {
            SplicePart splice;
            splice.partNumber = partNumber;
            splice.manufacturer = cell("manufacturer");
            splice.description = cell("description");
            splice.crimper = cell("crimper");
            const QString style = type == u"splice" ? cell("splicestyle").toLower() : type.section(u' ', 0, 0);
            if (style == u"parallel") {
                splice.style = SpliceStyle::Parallel;
            } else if (!style.isEmpty() && style != u"butt") {
                problem(Tr::tr("%1: splice style must be butt or parallel.").arg(partNumber));
                continue;
            }
            if (!parseWireRating(cell("wirefrom"), &splice.wireMin, &splice.wireMinMm2)
                || !parseWireRating(cell("wireto"), &splice.wireMax, &splice.wireMaxMm2)) {
                problem(Tr::tr("%1: wire from and wire to must be wire sizes such as 18 AWG, 0.75 mm2 or 16 AWG / 1.5 mm2.")
                            .arg(partNumber));
                continue;
            }
            if (!readDiameter(cell("outerdiameter"), &splice.outerDiameterMm) || !readDiameter(cell("length"), &splice.lengthMm)) {
                problem(Tr::tr("%1: outer diameter and length must be positive numbers in millimeters.").arg(partNumber));
                continue;
            }
            putLast(result.spliceParts, std::move(splice),
                    [](const SplicePart &a, const SplicePart &b) { return a.partNumber == b.partNumber; });
            continue;
        }
        PinPart part;
        if (type == u"terminal" || type == u"contact")
            part.kind = PinPartKind::Terminal;
        else if (type == u"seal")
            part.kind = PinPartKind::Seal;
        else if (type == u"plug" || type == u"cavity plug" || type == u"blind plug")
            part.kind = PinPartKind::Plug;
        else {
            problem(Tr::tr("%1: type \"%2\" is not housing, terminal, seal, plug, boot, ident or splice.").arg(partNumber, cell("type")));
            continue;
        }
        part.partNumber = partNumber;
        part.manufacturer = cell("manufacturer");
        part.description = cell("description");
        part.contactSize = cell("contactsize");
        if (part.kind == PinPartKind::Terminal) {
            QString error;
            const auto lines = parseContactLines(cell("lines"), &error);
            if (!lines) {
                problem(Tr::tr("%1: lines: %2").arg(partNumber, error));
                continue;
            }
            part.lines = *lines;
        }
        auto either = [&](const char *key, const char *other) {
            const QString text = cell(key);
            return text.isEmpty() ? cell(other) : text;
        };
        part.tools = {cell("crimper"), cell("locator"), either("extractiontool", "extraction"),
                      either("insertiontool", "insertion")};
        bool ok = true;
        for (const auto &[key, gauge, mm2] : {std::tuple{"wirefrom", &part.wireMin, &part.wireMinMm2},
                                              std::tuple{"wireto", &part.wireMax, &part.wireMaxMm2}}) {
            if (!parseWireRating(cell(key), gauge, mm2)) {
                problem(Tr::tr("%1: \"%2\" is not a wire size such as 18 AWG, 0.75 mm2 or 16 AWG / 1.5 mm2.")
                            .arg(partNumber, cell(key)));
                ok = false;
                break;
            }
        }
        if (!ok)
            continue;
        if (!readDiameter(cell("insulationmin"), &part.insulationMinMm)
            || !readDiameter(cell("insulationmax"), &part.insulationMaxMm)) {
            problem(Tr::tr("%1: insulation diameters must be positive numbers in millimeters.").arg(partNumber));
            continue;
        }
        putLast(result.pinParts, std::move(part), [](const PinPart &a, const PinPart &b) {
            return a.kind == b.kind && a.partNumber == b.partNumber;
        });
    }

    // Prices of the parts that were read.
    const qsizetype price = columns.value(QStringLiteral("price"), -1);
    const qsizetype number = columns.value(QStringLiteral("partnumber"));
    for (size_t r = 1; price >= 0 && r < records.size(); ++r) {
        const QStringList &cells = records[r].cells;
        if (price >= cells.size() || number >= cells.size() || cells[price].trimmed().isEmpty())
            continue;
        const QString partNumber = cells[number].trimmed();
        const auto same = [&](const auto &part) { return part.partNumber == partNumber; };
        if (std::none_of(result.connectorParts.begin(), result.connectorParts.end(), same)
            && std::none_of(result.pinParts.begin(), result.pinParts.end(), same)
            && std::none_of(result.bootParts.begin(), result.bootParts.end(), same)
            && std::none_of(result.identParts.begin(), result.identParts.end(), same)
            && std::none_of(result.spliceParts.begin(), result.spliceParts.end(), same))
            continue; // the row has a problem listed already
        const std::optional<double> value = bom::parsePrice(cells[price]);
        if (!value) {
            result.problems << Tr::tr("Line %1: %2").arg(records[r].line).arg(
                Tr::tr("%1: \"%2\" is not a price such as 1.25. The part has none.").arg(partNumber, cells[price].trimmed()));
            continue;
        }
        putLast(result.prices, PartPrice{PriceKind::Part, partNumber, *value, 1, {}},
                [](const PartPrice &a, const PartPrice &b) { return a.key == b.key; });
    }
    return result;
}

bool isPartsCsv(const QByteArray &data)
{
    const std::vector<CsvRecord> records = readCsvRecords(data);
    if (records.empty())
        return false;
    QStringList keys;
    for (const QString &header : records[0].cells)
        keys << columnKey(header);
    const qsizetype type = keys.indexOf(QStringLiteral("type"));
    if (type < 0 || !keys.contains(QStringLiteral("partnumber")))
        return false;
    static const QStringList known{QStringLiteral("housing"), QStringLiteral("connector"),   QStringLiteral("terminal"),
                                   QStringLiteral("contact"), QStringLiteral("seal"),        QStringLiteral("plug"),
                                   QStringLiteral("cavity plug"), QStringLiteral("blind plug"), QStringLiteral("boot"),
                                   QStringLiteral("ident"),   QStringLiteral("ident marker"), QStringLiteral("splice"),
                                   QStringLiteral("butt splice"), QStringLiteral("parallel splice")};
    return records.size() == 1 || std::any_of(records.begin() + 1, records.end(), [&](const CsvRecord &r) {
               return type < r.cells.size() && known.contains(r.cells[type].trimmed().toLower());
           });
}

QByteArray partsCsvTemplate()
{
    return QByteArrayLiteral(
        "Type,Part number,Manufacturer,Description,Family,Contacts,Cavities,Terminals,Seals,Plugs,Wire from,Wire to,Insulation min (mm),Insulation max (mm),Boot kind,Material,Adhesive,Openings,Fits connectors,Contact size,Accessories,Crimper,Locator,Extraction tool,Insertion tool,Digit,Color,Size,Price,Lines,Splice style,Outer diameter (mm),Length (mm)\r\n"
        "housing,EXAMPLE-H4,Example Co,4-way plug,Example series,female,1-4,EXAMPLE-T1;EXAMPLE-T2,EXAMPLE-S1,EXAMPLE-P1,,,,,,,,,,16: 1-2; 12: 3-4,Wedgelock: EXAMPLE-W4; TPA: EXAMPLE-TPA x2,,,,,,,,2.40\r\n"
        "terminal,EXAMPLE-T1,Example Co,Socket,,,,,,,20 AWG / 0.5 mm2,16 AWG / 1.5 mm2,1.4,3.0,,,,,,16,,EXAMPLE-CRIMPER,EXAMPLE-LOCATOR,EXAMPLE-EXTRACTOR,,,,,0.21\r\n"
        "terminal,EXAMPLE-T2,Example Co,Socket,,,,,,,0.75 mm2,1.5 mm2,,,,,,,,12\r\n"
        "terminal,EXAMPLE-T3,Example Co,Coax socket,,,,,,,28 AWG,24 AWG,,,,,,,,,,,,,,,,,,\"Center, Shield\"\r\n"
        "seal,EXAMPLE-S1,Example Co,Wire seal,,,,,,,,,1.4,2.1,,,,,,\r\n"
        "plug,EXAMPLE-P1,Example Co,Cavity plug,,,,,,,,,,,,,,,,\r\n"
        "boot,EXAMPLE-B1,Example Co,Straight boot,Example boots,,,,,,,,,,straight,Polyolefin,none,A 25.4/11.4; B 12.7/4.3,EXAMPLE-H4,\r\n"
        "ident,EXAMPLE-I2,Example Co,Ident marker 2,Example kit,,,,,,,,1.4,2.1,,,,,,,,,,,,2,RED,1/8 in\r\n"
        "splice,EXAMPLE-X1,Example Co,Butt splice,,,,,,,22 AWG,18 AWG,,,,,,,,,,EXAMPLE-CRIMPER,,,,,,,0.18,,butt,3.2,15\r\n");
}

void mergeImportedParts(Library &library, const PartsCsv &imported, int *added, int *replaced, const QString &date)
{
    for (PartPrice price : imported.prices) {
        price.date = date;
        library.setPrice(price);
    }
    *added = 0;
    *replaced = 0;
    for (const ConnectorPart &part : imported.connectorParts) {
        const bool exists = library.connectorPart(part.partNumber);
        ++(exists ? *replaced : *added);
        // A CSV file holds no pictures: those the housing has stay.
        ConnectorPart merged = part;
        if (exists) {
            const ConnectorPart &old = *library.connectorPart(part.partNumber);
            if (merged.viewImage.isEmpty()) {
                merged.viewImage = old.viewImage;
                merged.viewImageScale = old.viewImageScale;
            }
            if (!merged.impedanceOhm) // nor these
                merged.impedanceOhm = old.impedanceOhm;
            if (merged.coaxCables.isEmpty())
                merged.coaxCables = old.coaxCables;
            if (merged.layoutImage.isEmpty()) {
                merged.layoutImage = old.layoutImage;
                merged.layoutImageSize = old.layoutImageSize;
                merged.layoutImageWires = old.layoutImageWires;
            }
        }
        putLast(library.connectorParts, std::move(merged),
                [](const ConnectorPart &a, const ConnectorPart &b) { return a.partNumber == b.partNumber; });
    }
    for (const BootPart &part : imported.bootParts) {
        const bool exists = library.bootPart(part.partNumber);
        ++(exists ? *replaced : *added);
        putLast(library.bootParts, part,
                [](const BootPart &a, const BootPart &b) { return a.partNumber == b.partNumber; });
    }
    for (const IdentPart &part : imported.identParts) {
        const bool exists = library.identPart(part.digit, part.partNumber);
        ++(exists ? *replaced : *added);
        putLast(library.identParts, part, [](const IdentPart &a, const IdentPart &b) {
            return a.digit == b.digit && a.partNumber == b.partNumber;
        });
    }
    for (const SplicePart &part : imported.spliceParts) {
        const SplicePart *old = library.splicePart(part.partNumber);
        ++(old ? *replaced : *added);
        SplicePart merged = part;
        if (old && merged.crimper.isEmpty())
            merged.crimper = old->crimper;
        putLast(library.spliceParts, std::move(merged),
                [](const SplicePart &a, const SplicePart &b) { return a.partNumber == b.partNumber; });
    }
    for (const PinPart &part : imported.pinParts) {
        const bool exists = library.pinPart(part.kind, part.partNumber);
        ++(exists ? *replaced : *added);
        // Nor does one without tools (written before there were tool columns) take them away.
        PinPart merged = part;
        if (exists && merged.tools.isEmpty())
            merged.tools = library.pinPart(part.kind, part.partNumber)->tools;
        if (exists && merged.lines.isEmpty()) // nor the lines of its contact
            merged.lines = library.pinPart(part.kind, part.partNumber)->lines;
        putLast(library.pinParts, std::move(merged), [](const PinPart &a, const PinPart &b) {
            return a.kind == b.kind && a.partNumber == b.partNumber;
        });
    }
}

} // namespace tbh::io
