// SPDX-License-Identifier: GPL-3.0-or-later
#include "io/SupplierCsv.h"

#include "io/CsvRecords.h"
#include "model/Library.h"
#include "model/PinLabels.h"

#include <QCoreApplication>
#include <QHash>
#include <QRegularExpression>

#include <algorithm>

namespace tbh::io {

namespace {
// Translation context for this file (picked up by lupdate).
class Tr
{
    Q_DECLARE_TR_FUNCTIONS(tbh::io::SupplierCsv)
};

// ="20 AWG" (how Mouser keeps spreadsheets from changing a value) -> 20 AWG; "-" -> empty.
QString cleaned(QString cell)
{
    cell = cell.simplified();
    if (cell.size() >= 3 && cell.startsWith(QLatin1String("=\"")) && cell.endsWith(u'"'))
        cell = cell.sliced(2, cell.size() - 3).simplified();
    return cell == u"-" || cell == u"\u2013" ? QString() : cell;
}

// The numbers and unit of a wire size cell, smallest wire first: "16-20 AWG" -> 20, 16 AWG.
// "2/0 AWG" and other sizes over 1 AWG are left out.
std::vector<Gauge> wireSizes(const QString &text)
{
    static const QRegularExpression number(QStringLiteral("\\d+(?:\\.\\d+)?"));
    // Only the part before a bracket: "0.5-1.5 mm2 (20-16 AWG)" gives one unit.
    const QString first = text.section(u'(', 0, 0);
    const bool awg = first.contains(QLatin1String("awg"), Qt::CaseInsensitive);
    const bool mm2 = first.contains(QLatin1String("mm"), Qt::CaseInsensitive);
    if (awg == mm2 || first.contains(u'/'))
        return {};
    QString digits = first;
    static const QRegularExpression unit(QStringLiteral("mm\\s*(2|\u00b2)"), QRegularExpression::CaseInsensitiveOption);
    digits.remove(unit);
    std::vector<Gauge> sizes;
    auto matches = number.globalMatch(digits);
    while (matches.hasNext()) {
        const double value = matches.next().captured().toDouble();
        if (value > 0)
            sizes.push_back(Gauge{value, awg ? GaugeSystem::Awg : GaugeSystem::Mm2});
    }
    if (sizes.size() > 2)
        return {};
    std::sort(sizes.begin(), sizes.end(),
              [awg](const Gauge &a, const Gauge &b) { return awg ? a.value > b.value : a.value < b.value; });
    return sizes;
}

Gender contactGender(const QString &text)
{
    const QString t = text.toLower();
    // "female" first: it contains "male".
    const bool female = t.contains(u"female") || t.contains(u"socket");
    const bool male = QString(t).remove(QLatin1String("female")).contains(u"male") || t.contains(u"pin");
    return female == male ? Gender::None : female ? Gender::Female : Gender::Male;
}

bool hasWord(const QString &text, const char *words)
{
    const QRegularExpression re(QStringLiteral("\\b(?:%1)\\b").arg(QLatin1StringView(words)),
                                QRegularExpression::CaseInsensitiveOption);
    return re.match(text).hasMatch();
}

// `text` tells what the part is called (category and description). A position count is the best
// sign of a housing: "DT PLUG ASM" with 3 positions is one, not a cavity plug.
SupplierPartType guessType(const QString &text, int positions, bool wires)
{
    if (positions > 0)
        return SupplierPartType::Housing;
    if (hasWord(text, "(?:cavity|sealing|seal|blind|blanking|dummy) plugs?"))
        return SupplierPartType::Plug;
    if (hasWord(text, "boots?") && !hasWord(text, "boot adapters?"))
        return SupplierPartType::Boot;
    if (hasWord(text, "seals?|grommets?"))
        return SupplierPartType::Seal;
    if (hasWord(text, "contacts?|terminals?|crimp (?:pins?|sockets?)") || wires)
        return SupplierPartType::Terminal;
    if (hasWord(text, "housings?|receptacles?|connectors?"))
        return SupplierPartType::Housing;
    return SupplierPartType::Skip;
}

// Fills `value` from `from` if it is blank; the field's name goes to `filled`.
template<typename T>
void fill(T &value, const T &from, const QString &name, QStringList &filled)
{
    if (value == T{} && from != T{}) {
        value = from;
        filled << name;
    }
}

SupplierOutcome filledOutcome(const QStringList &filled)
{
    if (filled.isEmpty())
        return {SupplierResult::Unchanged, {}};
    return {SupplierResult::Filled, filled.join(QStringLiteral(", "))};
}

} // namespace

QString supplierHeaderKey(const QString &header)
{
    static const QRegularExpression notAlnum(QStringLiteral("[^a-z0-9]"));
    return header.toLower().remove(notAlnum);
}

bool takesSeveralColumns(SupplierField field)
{
    return field == SupplierField::Ignore || field == SupplierField::AddToDescription || field == SupplierField::Category;
}

SupplierTable readSupplierTable(const QByteArray &data)
{
    SupplierTable table;
    if (data.startsWith("PK\x03\x04") || data.startsWith("\xD0\xCF\x11\xE0")) {
        table.error = Tr::tr("This is a spreadsheet file. Open it in your spreadsheet program, save it as CSV, and "
                             "import that.");
        return table;
    }
    const std::vector<CsvRecord> records = readCsvRecords(data);
    if (records.empty()) {
        table.error = Tr::tr("The file is empty.");
        return table;
    }
    for (const QString &header : records[0].cells)
        table.headers << header.simplified();
    if (table.headers.size() < 2) {
        table.error = Tr::tr("This does not look like a parts file: its first line must name the columns, separated "
                             "by commas.");
        return table;
    }
    for (size_t r = 1; r < records.size(); ++r) {
        SupplierTable::Row row{records[r].line, {}};
        for (qsizetype c = 0; c < table.headers.size(); ++c)
            row.cells << (c < records[r].cells.size() ? cleaned(records[r].cells[c]) : QString());
        if (std::any_of(row.cells.begin(), row.cells.end(), [](const QString &cell) { return !cell.isEmpty(); }))
            table.rows.push_back(std::move(row));
    }
    if (table.rows.empty())
        table.error = Tr::tr("The file has no parts: only the line that names the columns.");
    return table;
}

std::vector<SupplierField> guessColumns(const QStringList &headers)
{
    using F = SupplierField;
    // Seen in the files of DigiKey and Mouser (2026-12), and other usual names.
    static const QHash<QString, F> known{
        {QStringLiteral("mfrpart"), F::PartNumber},
        {QStringLiteral("mfrpartnumber"), F::PartNumber},
        {QStringLiteral("mfrpartno"), F::PartNumber},
        {QStringLiteral("mfgpartnumber"), F::PartNumber},
        {QStringLiteral("mfgpart"), F::PartNumber},
        {QStringLiteral("mpn"), F::PartNumber},
        {QStringLiteral("manufacturerpartnumber"), F::PartNumber},
        {QStringLiteral("manufacturerpart"), F::PartNumber},
        {QStringLiteral("manufacturerpartno"), F::PartNumber},
        {QStringLiteral("mfr"), F::Manufacturer},
        {QStringLiteral("mfg"), F::Manufacturer},
        {QStringLiteral("manufacturer"), F::Manufacturer},
        {QStringLiteral("manufacturername"), F::Manufacturer},
        {QStringLiteral("brand"), F::Manufacturer},
        {QStringLiteral("description"), F::Description},
        {QStringLiteral("productdescription"), F::Description},
        {QStringLiteral("series"), F::Family},
        {QStringLiteral("family"), F::Family},
        {QStringLiteral("product"), F::Category},
        {QStringLiteral("producttype"), F::Category},
        {QStringLiteral("category"), F::Category},
        {QStringLiteral("accessorytype"), F::Category},
        {QStringLiteral("connectortype"), F::AddToDescription},
        {QStringLiteral("color"), F::AddToDescription},
        {QStringLiteral("colour"), F::AddToDescription},
        {QStringLiteral("sealedunsealed"), F::AddToDescription},
        {QStringLiteral("numberofpositions"), F::Positions},
        {QStringLiteral("positions"), F::Positions},
        {QStringLiteral("contacttype"), F::Contacts},
        {QStringLiteral("gender"), F::Contacts},
        {QStringLiteral("contactgender"), F::Contacts},
        {QStringLiteral("pinorsocket"), F::Contacts},
        {QStringLiteral("wiregaugemin"), F::WireMin},
        {QStringLiteral("wiregaugemax"), F::WireMax},
        {QStringLiteral("wiregauge"), F::WireRange},
        {QStringLiteral("wiregaugerange"), F::WireRange},
        {QStringLiteral("contactsize"), F::ContactSize},
    };
    std::vector<F> columns;
    for (const QString &header : headers) {
        F field = known.value(supplierHeaderKey(header), F::Ignore);
        if (!takesSeveralColumns(field) && std::find(columns.begin(), columns.end(), field) != columns.end())
            field = F::Ignore;
        columns.push_back(field);
    }
    return columns;
}

std::vector<SupplierPart> supplierParts(const SupplierTable &table, const std::vector<SupplierField> &columns,
                                        const Library &library)
{
    std::vector<SupplierPart> parts;
    for (const SupplierTable::Row &row : table.rows) {
        auto values = [&](SupplierField field) {
            QStringList list;
            for (size_t c = 0; c < columns.size() && c < size_t(row.cells.size()); ++c)
                if (columns[c] == field && !row.cells[qsizetype(c)].isEmpty())
                    list << row.cells[qsizetype(c)];
            return list;
        };
        auto value = [&](SupplierField field) { return values(field).value(0); };

        SupplierPart part;
        part.line = row.line;
        part.partNumber = value(SupplierField::PartNumber);
        part.manufacturer = value(SupplierField::Manufacturer);
        part.family = value(SupplierField::Family);
        part.description = value(SupplierField::Description);
        const QString named = values(SupplierField::Category).join(u' ') + u' ' + part.description;
        for (const QString &extra : values(SupplierField::AddToDescription))
            if (!part.description.contains(extra, Qt::CaseInsensitive))
                part.description += (part.description.isEmpty() ? QString() : QStringLiteral(", ")) + extra;
        part.gender = contactGender(value(SupplierField::Contacts));
        part.contactSize = value(SupplierField::ContactSize);

        static const QRegularExpression count(QStringLiteral("^(\\d{1,4})\\b(?!\\s*[./-]\\s*\\d)"));
        const int positions = count.match(value(SupplierField::Positions)).captured(1).toInt();
        if (positions > 0)
            part.cavities = positions == 1 ? QStringLiteral("1") : QStringLiteral("1-%1").arg(positions);

        std::vector<Gauge> wires = wireSizes(value(SupplierField::WireRange));
        if (wires.empty()) {
            const std::vector<Gauge> low = wireSizes(value(SupplierField::WireMin));
            const std::vector<Gauge> high = wireSizes(value(SupplierField::WireMax));
            if (low.size() == 1)
                part.wireMin = low.front();
            if (high.size() == 1)
                part.wireMax = high.front();
            // Whichever way round the file calls them: the smaller wire is the minimum.
            if (part.wireMin && part.wireMax && part.wireMin->system == part.wireMax->system) {
                const bool awg = part.wireMin->system == GaugeSystem::Awg;
                if (awg ? part.wireMin->value < part.wireMax->value : part.wireMin->value > part.wireMax->value)
                    std::swap(part.wireMin, part.wireMax);
            }
        } else {
            part.wireMin = wires.front();
            part.wireMax = wires.back();
        }

        if (part.partNumber.isEmpty())
            part.type = SupplierPartType::Skip;
        else if (library.connectorPart(part.partNumber))
            part.type = SupplierPartType::Housing;
        else if (library.pinPart(PinPartKind::Terminal, part.partNumber))
            part.type = SupplierPartType::Terminal;
        else if (library.pinPart(PinPartKind::Seal, part.partNumber))
            part.type = SupplierPartType::Seal;
        else if (library.pinPart(PinPartKind::Plug, part.partNumber))
            part.type = SupplierPartType::Plug;
        else if (library.bootPart(part.partNumber))
            part.type = SupplierPartType::Boot;
        else
            part.type = guessType(named, positions, part.wireMin || part.wireMax);
        parts.push_back(std::move(part));
    }
    return parts;
}

SupplierOutcome addSupplierPart(Library &library, const SupplierPart &part)
{
    if (part.type == SupplierPartType::Skip)
        return {};
    if (part.partNumber.trimmed().isEmpty())
        return {SupplierResult::Problem, Tr::tr("No part number.")};
    QStringList filled;
    const auto byNumber = [&](const auto &entry) { return entry.partNumber == part.partNumber; };
    const QString maker = Tr::tr("manufacturer"), description = Tr::tr("description"), family = Tr::tr("family");

    if (part.type == SupplierPartType::Housing) {
        const auto it = std::find_if(library.connectorParts.begin(), library.connectorParts.end(), byNumber);
        if (it != library.connectorParts.end()) {
            fill(it->manufacturer, part.manufacturer, maker, filled);
            fill(it->description, part.description, description, filled);
            fill(it->family, part.family, family, filled);
            const qsizetype plain = filled.size();
            fill(it->gender, part.gender, Tr::tr("contacts"), filled);
            if (filled.size() > plain)
                it->approximate = true;
            return filledOutcome(filled);
        }
        QString error;
        const auto labels = expandPinPattern(part.cavities, 1, false, &error);
        if (part.cavities.trimmed().isEmpty() || !labels)
            return {SupplierResult::Problem,
                    part.cavities.trimmed().isEmpty() ? Tr::tr("Type its cavities, e.g. 1-12.") : error};
        ConnectorPart housing;
        housing.partNumber = part.partNumber;
        housing.manufacturer = part.manufacturer;
        housing.description = part.description;
        housing.family = part.family;
        housing.gender = part.gender;
        housing.cavityLabels = *labels;
        housing.approximate = true;
        library.connectorParts.push_back(std::move(housing));
        return {SupplierResult::Added, {}};
    }

    if (part.type == SupplierPartType::Boot) {
        const auto it = std::find_if(library.bootParts.begin(), library.bootParts.end(), byNumber);
        if (it != library.bootParts.end()) {
            fill(it->manufacturer, part.manufacturer, maker, filled);
            fill(it->description, part.description, description, filled);
            fill(it->family, part.family, family, filled);
            return filledOutcome(filled);
        }
        BootPart boot; // straight, its sizes to be typed from the datasheet
        boot.partNumber = part.partNumber;
        boot.manufacturer = part.manufacturer;
        boot.description = part.description;
        boot.family = part.family;
        boot.openings = {BootOpening{QStringLiteral("A"), {}, {}}, BootOpening{QStringLiteral("B"), {}, {}}};
        boot.approximate = true;
        library.bootParts.push_back(std::move(boot));
        return {SupplierResult::Added, {}};
    }

    const PinPartKind kind = part.type == SupplierPartType::Terminal ? PinPartKind::Terminal
                             : part.type == SupplierPartType::Seal   ? PinPartKind::Seal
                                                                     : PinPartKind::Plug;
    PinPart values;
    values.kind = kind;
    values.partNumber = part.partNumber;
    values.manufacturer = part.manufacturer;
    values.description = part.description;
    values.contactSize = part.contactSize;
    if (kind == PinPartKind::Terminal) {
        values.wireMin = part.wireMin;
        values.wireMax = part.wireMax;
    }
    const auto it = std::find_if(library.pinParts.begin(), library.pinParts.end(),
                                 [&](const PinPart &p) { return p.kind == kind && byNumber(p); });
    if (it == library.pinParts.end()) {
        values.approximate = true;
        library.pinParts.push_back(std::move(values));
        return {SupplierResult::Added, {}};
    }
    fill(it->manufacturer, values.manufacturer, maker, filled);
    fill(it->description, values.description, description, filled);
    const qsizetype plain = filled.size();
    fill(it->contactSize, values.contactSize, Tr::tr("contact size"), filled);
    // A range goes in whole or not at all: half of it beside a half of the user's could be wrong.
    if (!it->wireMin && !it->wireMax && !it->wireMinMm2 && !it->wireMaxMm2 && (values.wireMin || values.wireMax)) {
        it->wireMin = values.wireMin;
        it->wireMax = values.wireMax;
        filled << Tr::tr("wire sizes");
    }
    if (filled.size() > plain)
        it->approximate = true;
    return filledOutcome(filled);
}

} // namespace tbh::io
