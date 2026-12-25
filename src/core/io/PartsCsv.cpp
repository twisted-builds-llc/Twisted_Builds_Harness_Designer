// SPDX-License-Identifier: GPL-3.0-or-later
#include "io/PartsCsv.h"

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

struct Record
{
    int line = 0; // where the record starts, 1-based
    QStringList cells;
};

// Splits CSV text into records: quoted cells may hold separators, quotes ("") and newlines.
std::vector<Record> parseRecords(const QString &text, QChar separator)
{
    std::vector<Record> records;
    Record record{1, {}};
    QString cell;
    bool quoted = false;
    int line = 1;
    auto endRecord = [&] {
        record.cells << cell;
        cell.clear();
        const bool blank = record.cells.size() == 1 && record.cells.first().trimmed().isEmpty();
        if (!blank)
            records.push_back(record);
        record = Record{line, {}};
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
    QString text = QString::fromUtf8(data);
    if (text.startsWith(QChar(0xFEFF)))
        text.remove(0, 1);
    const std::vector<Record> records = parseRecords(text, detectSeparator(text));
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
        const Record &record = records[r];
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
        PinPart part;
        if (type == u"terminal" || type == u"contact")
            part.kind = PinPartKind::Terminal;
        else if (type == u"seal")
            part.kind = PinPartKind::Seal;
        else if (type == u"plug" || type == u"cavity plug" || type == u"blind plug")
            part.kind = PinPartKind::Plug;
        else {
            problem(Tr::tr("%1: type \"%2\" is not housing, terminal, seal, plug, boot or ident.").arg(partNumber, cell("type")));
            continue;
        }
        part.partNumber = partNumber;
        part.manufacturer = cell("manufacturer");
        part.description = cell("description");
        part.contactSize = cell("contactsize");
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
    return result;
}

QByteArray partsCsvTemplate()
{
    return QByteArrayLiteral(
        "Type,Part number,Manufacturer,Description,Family,Contacts,Cavities,Terminals,Seals,Plugs,"
        "Wire from,Wire to,Insulation min (mm),Insulation max (mm),Boot kind,Material,Adhesive,Openings,"
        "Fits connectors,Contact size,Accessories,Crimper,Locator,Extraction tool,Insertion tool,Digit,Color,Size\r\n"
        "housing,EXAMPLE-H4,Example Co,4-way plug,Example series,female,1-4,EXAMPLE-T1;EXAMPLE-T2,"
        "EXAMPLE-S1,EXAMPLE-P1,,,,,,,,,,16: 1-2; 12: 3-4,Wedgelock: EXAMPLE-W4; TPA: EXAMPLE-TPA x2\r\n"
        "terminal,EXAMPLE-T1,Example Co,Socket,,,,,,,20 AWG / 0.5 mm2,16 AWG / 1.5 mm2,1.4,3.0,,,,,,16,,EXAMPLE-CRIMPER,EXAMPLE-LOCATOR,EXAMPLE-EXTRACTOR,\r\n"
        "terminal,EXAMPLE-T2,Example Co,Socket,,,,,,,0.75 mm2,1.5 mm2,,,,,,,,12\r\n"
        "seal,EXAMPLE-S1,Example Co,Wire seal,,,,,,,,,1.4,2.1,,,,,,\r\n"
        "plug,EXAMPLE-P1,Example Co,Cavity plug,,,,,,,,,,,,,,,,\r\n"
        "boot,EXAMPLE-B1,Example Co,Straight boot,Example boots,,,,,,,,,,straight,Polyolefin,none,"
        "A 25.4/11.4; B 12.7/4.3,EXAMPLE-H4,\r\n"
        "ident,EXAMPLE-I2,Example Co,Ident marker 2,Example kit,,,,,,,,1.4,2.1,,,,,,,,,,,,2,RED,1/8 in\r\n");
}

void mergeImportedParts(Library &library, const PartsCsv &imported, int *added, int *replaced)
{
    *added = 0;
    *replaced = 0;
    for (const ConnectorPart &part : imported.connectorParts) {
        const bool exists = library.connectorPart(part.partNumber);
        ++(exists ? *replaced : *added);
        // A CSV file holds no pictures: the one the housing has stays.
        ConnectorPart merged = part;
        if (exists && merged.viewImage.isEmpty())
            merged.viewImage = library.connectorPart(part.partNumber)->viewImage;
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
    for (const PinPart &part : imported.pinParts) {
        const bool exists = library.pinPart(part.kind, part.partNumber);
        ++(exists ? *replaced : *added);
        // Nor does one without tools (written before there were tool columns) take them away.
        PinPart merged = part;
        if (exists && merged.tools.isEmpty())
            merged.tools = library.pinPart(part.kind, part.partNumber)->tools;
        putLast(library.pinParts, std::move(merged), [](const PinPart &a, const PinPart &b) {
            return a.kind == b.kind && a.partNumber == b.partNumber;
        });
    }
}

} // namespace tbh::io
