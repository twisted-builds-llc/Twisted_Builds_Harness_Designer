// SPDX-License-Identifier: GPL-3.0-or-later
#include "model/FileParts.h"

#include "model/Queries.h"

#include <QCoreApplication>
#include <QLocale>
#include <QRegularExpression>

#include <algorithm>
#include <map>

namespace tbh {

namespace {

class Tr
{
    Q_DECLARE_TR_FUNCTIONS(tbh::FileParts)
};

// The list each type of entry is in, and what identifies one there.
template<typename L> auto &listOf(L &library, const WireType &) { return library.wireTypes; }
template<typename L> auto &listOf(L &library, const Sleeving &) { return library.sleevings; }
template<typename L> auto &listOf(L &library, const ConnectorPart &) { return library.connectorParts; }
template<typename L> auto &listOf(L &library, const PinPart &) { return library.pinParts; }
template<typename L> auto &listOf(L &library, const BootPart &) { return library.bootParts; }
template<typename L> auto &listOf(L &library, const IdentPart &) { return library.identParts; }
template<typename L> auto &listOf(L &library, const CoaxPart &) { return library.coaxParts; }
template<typename L> auto &listOf(L &library, const SplicePart &) { return library.spliceParts; }

bool sameId(const WireType &a, const WireType &b) { return a.id == b.id; }
bool sameId(const Sleeving &a, const Sleeving &b) { return a.id == b.id; }
bool sameId(const ConnectorPart &a, const ConnectorPart &b) { return a.partNumber == b.partNumber; }
bool sameId(const PinPart &a, const PinPart &b) { return a.kind == b.kind && a.partNumber == b.partNumber; }
bool sameId(const BootPart &a, const BootPart &b) { return a.partNumber == b.partNumber; }
bool sameId(const IdentPart &a, const IdentPart &b) { return a.digit == b.digit && a.partNumber == b.partNumber; }
bool sameId(const SplicePart &a, const SplicePart &b) { return a.partNumber == b.partNumber; }
// As Library::coaxPart(): any case.
bool sameId(const CoaxPart &a, const CoaxPart &b)
{
    return a.partNumber.compare(b.partNumber, Qt::CaseInsensitive) == 0;
}

// Entries are named by part number, except those the user names.
template<typename T> bool sameName(const T &a, const T &b) { return sameId(a, b); }
template<> bool sameName(const WireType &a, const WireType &b) { return a.name == b.name; }
template<> bool sameName(const Sleeving &a, const Sleeving &b)
{
    return a.family == b.family && a.sizeLabel == b.sizeLabel;
}
template<typename T> QString &nameOf(T &part) { return part.partNumber; }
template<> QString &nameOf(WireType &type) { return type.name; }
template<> QString &nameOf(Sleeving &sleeving) { return sleeving.sizeLabel; } // stays in its family

// What only the user's part has: kept when the file's takes its place.
template<typename T> void fillFrom(T &, const T &) {}
template<> void fillFrom(ConnectorPart &file, const ConnectorPart &mine)
{
    if (file.viewImage.isEmpty()) {
        file.viewImage = mine.viewImage;
        file.viewImageScale = mine.viewImageScale;
    }
    // The layout picture is not filled in: it changes how the drawing looks.
}
template<> void fillFrom(PinPart &file, const PinPart &mine)
{
    if (file.tools.isEmpty())
        file.tools = mine.tools;
}
template<> void fillFrom(SplicePart &file, const SplicePart &mine)
{
    if (file.crimper.isEmpty())
        file.crimper = mine.crimper;
}

struct Field
{
    QString name;
    QString text;
    QByteArray exact = {}; // compared too: pictures
};

struct Fields
{
    Units units;
    std::vector<Field> list = {};

    void add(const QString &name, const QString &text) { list.push_back({name, text.trimmed()}); }
    void add(const QString &name, const QStringList &texts) { add(name, texts.join(QStringLiteral(", "))); }
    // Diameters: closer than the text shows is the same.
    QString size(std::optional<double> mm) const
    {
        if (!mm)
            return {};
        const QLocale c = QLocale::c();
        return units == Units::Inches ? Tr::tr("%1 in").arg(c.toString(*mm / 25.4, 'f', 3))
                                      : Tr::tr("%1 mm").arg(c.toString(*mm, 'f', 2));
    }
    static QString range(const QString &low, const QString &high)
    {
        return low.isEmpty() && high.isEmpty() ? QString() : Tr::tr("%1 to %2").arg(low.isEmpty() ? QStringLiteral("?") : low,
                                                                                  high.isEmpty() ? QStringLiteral("?") : high);
    }
    static QString number(std::optional<double> value) { return value ? QLocale::c().toString(*value, 'g', 6) : QString(); }
    void picture(const QString &name, const QByteArray &bytes)
    {
        list.push_back({name, bytes.isEmpty() ? QString() : Tr::tr("%1 KB").arg((bytes.size() + 1023) / 1024), bytes});
    }

    void operator()(const WireType &t)
    {
        add(Tr::tr("Name"), t.name);
        std::map<std::pair<GaugeSystem, double>, double> diameters;
        for (const WireOuterDiameter &od : t.outerDiameters)
            diameters[{od.gauge.system, od.gauge.value}] = od.odMm;
        for (const auto &[gauge, od] : diameters)
            add(Tr::tr("Diameter, %1").arg(gaugeText({gauge.second, gauge.first})), size(od));
    }
    void operator()(const Sleeving &s)
    {
        const QString kinds[] = {Tr::tr("Braided"), Tr::tr("Split loom"), Tr::tr("Heat shrink"), Tr::tr("Other"),
                                 Tr::tr("Braided, non-expanding")};
        add(Tr::tr("Type"), s.family);
        add(Tr::tr("Size"), s.sizeLabel);
        add(Tr::tr("Kind"), kinds[size_t(s.kind)]);
        add(Tr::tr("Inside diameter"), size(s.innerDiameterMm));
        add(Tr::tr("Shrunk diameter"), size(s.recoveredDiameterMm));
        add(Tr::tr("Adhesive"), s.adhesiveLined ? Tr::tr("Yes") : QString());
    }
    void operator()(const ConnectorPart &p)
    {
        const QString genders[] = {QString(), Tr::tr("Male"), Tr::tr("Female")};
        const QString sides[] = {Tr::tr("bottom"), Tr::tr("left"), Tr::tr("top"), Tr::tr("right")};
        add(Tr::tr("Description"), p.description);
        add(Tr::tr("Manufacturer"), p.manufacturer);
        add(Tr::tr("Family"), p.family);
        add(Tr::tr("Gender"), p.gender == Gender::None ? genders[0] : p.gender == Gender::Male ? genders[1] : genders[2]);
        add(Tr::tr("Cavities"), p.cavityLabels);
        add(Tr::tr("Contact sizes"), p.cavitySizes);
        add(Tr::tr("Terminals"), p.terminals);
        add(Tr::tr("Seals"), p.seals);
        add(Tr::tr("Plugs"), p.plugs);
        add(Tr::tr("Accessories"), housingAccessoriesText(p.accessories));
        add(Tr::tr("Impedance"), p.impedanceOhm ? Tr::tr("%1 ohm").arg(number(p.impedanceOhm)) : QString());
        add(Tr::tr("Coax"), p.coaxCables);
        picture(Tr::tr("Picture"), p.viewImage);
        add(Tr::tr("Picture's print scale"),
            p.viewImage.isEmpty() || p.viewImageScale == 100 ? QString() : QString::number(p.viewImageScale) + u'%');
        picture(Tr::tr("Layout picture"), p.layoutImage);
        if (!p.layoutImage.isEmpty())
            add(Tr::tr("Layout picture's size"),
                Tr::tr("%1, wires at the %2").arg(number(p.layoutImageSize), sides[size_t(p.layoutImageWires)]));
    }
    void operator()(const PinPart &p)
    {
        auto gauge = [](const std::optional<Gauge> &g) { return g ? gaugeText(*g) : QString(); };
        add(Tr::tr("Description"), p.description);
        add(Tr::tr("Manufacturer"), p.manufacturer);
        add(Tr::tr("Wire size"), range(gauge(p.wireMin), gauge(p.wireMax)));
        add(Tr::tr("Wire size, mm2"), range(number(p.wireMinMm2), number(p.wireMaxMm2)));
        add(Tr::tr("Insulation"), range(size(p.insulationMinMm), size(p.insulationMaxMm)));
        add(Tr::tr("Contact size"), p.contactSize);
        add(Tr::tr("Lines"), p.lines);
        add(Tr::tr("Crimper"), p.tools.crimper);
        add(Tr::tr("Locator"), p.tools.locator);
        add(Tr::tr("Extraction tool"), p.tools.extraction);
        add(Tr::tr("Insertion tool"), p.tools.insertion);
    }
    void operator()(const BootPart &p)
    {
        const QString kinds[] = {Tr::tr("Straight"), Tr::tr("45 degrees"), Tr::tr("90 degrees"), Tr::tr("T breakout"),
                                 Tr::tr("Y breakout"), Tr::tr("Multi-leg"), Tr::tr("Inline")};
        add(Tr::tr("Description"), p.description);
        add(Tr::tr("Manufacturer"), p.manufacturer);
        add(Tr::tr("Family"), p.family);
        add(Tr::tr("Shape"), kinds[size_t(p.kind)]);
        add(Tr::tr("Material"), p.material);
        add(Tr::tr("Adhesive"), p.adhesive);
        for (const BootOpening &o : p.openings)
            add(Tr::tr("Opening %1").arg(o.label),
                Tr::tr("%1 shrinks to %2").arg(o.expandedMm ? size(o.expandedMm) : QStringLiteral("?"),
                                               o.recoveredMm ? size(o.recoveredMm) : QStringLiteral("?")));
        add(Tr::tr("Connectors"), p.connectors);
    }
    void operator()(const IdentPart &p)
    {
        add(Tr::tr("Description"), p.description);
        add(Tr::tr("Manufacturer"), p.manufacturer);
        add(Tr::tr("Family"), p.family);
        add(Tr::tr("Color"), p.color);
        add(Tr::tr("Size"), p.size);
        add(Tr::tr("Insulation"), range(size(p.wireMinMm), size(p.wireMaxMm)));
    }
    void operator()(const CoaxPart &p)
    {
        add(Tr::tr("Description"), p.description);
        add(Tr::tr("Manufacturer"), p.manufacturer);
        add(Tr::tr("Impedance"), p.impedanceOhm ? Tr::tr("%1 ohm").arg(number(p.impedanceOhm)) : QString());
        add(Tr::tr("Outside diameter"), size(p.outerDiameterMm));
        add(Tr::tr("Center wire"), p.centerGauge ? gaugeText(*p.centerGauge) : QString());
    }
    void operator()(const SplicePart &p)
    {
        auto gauge = [](const std::optional<Gauge> &g) { return g ? gaugeText(*g) : QString(); };
        add(Tr::tr("Description"), p.description);
        add(Tr::tr("Manufacturer"), p.manufacturer);
        add(Tr::tr("Style"), p.style == SpliceStyle::Butt ? Tr::tr("Butt") : Tr::tr("Parallel"));
        add(Tr::tr("Wire size"), range(gauge(p.wireMin), gauge(p.wireMax)));
        add(Tr::tr("Wire size, mm2"), range(number(p.wireMinMm2), number(p.wireMaxMm2)));
        add(Tr::tr("Outside diameter"), size(p.outerDiameterMm));
        add(Tr::tr("Length"), size(p.lengthMm));
        add(Tr::tr("Crimper"), p.crimper);
    }
};

std::vector<Field> fieldsOf(const LibraryEntry &entry, Units units)
{
    Fields fields{units};
    std::visit(fields, entry);
    return fields.list;
}

LibraryEntry filled(LibraryEntry file, const LibraryEntry &mine)
{
    std::visit([&](auto &part) { fillFrom(part, std::get<std::decay_t<decltype(part)>>(mine)); }, file);
    return file;
}

bool isSame(const LibraryEntry &file, const LibraryEntry &mine)
{
    // In mm: the finer of the two texts.
    return entryDifferences(file, mine, Units::Millimeters).empty();
}

} // namespace

std::vector<LibraryEntry> libraryEntries(const Library &library)
{
    std::vector<LibraryEntry> entries;
    auto take = [&](const auto &list) { entries.insert(entries.end(), list.begin(), list.end()); };
    take(library.wireTypes);
    take(library.sleevings);
    take(library.connectorParts);
    take(library.pinParts);
    take(library.bootParts);
    take(library.identParts);
    take(library.coaxParts);
    take(library.spliceParts);
    return entries;
}

std::optional<LibraryEntry> findEntry(const Library &library, const LibraryEntry &like)
{
    return std::visit(
        [&](const auto &part) -> std::optional<LibraryEntry> {
            for (const auto &p : listOf(library, part))
                if (sameId(p, part))
                    return p;
            return std::nullopt;
        },
        like);
}

void putEntry(Library &library, const LibraryEntry &entry)
{
    std::visit(
        [&](const auto &part) {
            auto &list = listOf(library, part);
            const auto it = std::find_if(list.begin(), list.end(), [&](const auto &p) { return sameId(p, part); });
            if (it != list.end())
                *it = part;
            else
                list.push_back(part);
        },
        entry);
}

void removeEntry(Library &library, const LibraryEntry &like)
{
    std::visit([&](const auto &part) { std::erase_if(listOf(library, part), [&](const auto &p) { return sameId(p, part); }); },
               like);
}

Library harnessLibrary(const Library &user, const Library &embedded)
{
    Library library = user;
    for (const LibraryEntry &entry : libraryEntries(embedded)) {
        const auto mine = findEntry(user, entry);
        putEntry(library, mine ? filled(entry, *mine) : entry);
    }
    for (const PartPrice &price : embedded.prices)
        library.setPrice(price);
    for (const Sleeving &s : embedded.sleevings)
        library.fromFile.sleevings.insert(s.id);
    for (const IdentPart &p : embedded.identParts)
        library.fromFile.idents.insert({p.digit, p.partNumber});
    return library;
}

Library embeddedAfterEdits(const Library &embedded, const Library &before, const Library &after)
{
    Library result = embedded;
    for (const LibraryEntry &entry : libraryEntries(embedded)) {
        const auto now = findEntry(after, entry);
        if (now && now != findEntry(before, entry))
            removeEntry(result, entry);
    }
    for (const IdentPart &p : after.identParts) {
        const IdentPart *was = before.identPart(p.digit, p.partNumber);
        if (!p.approximate && !(was && *was == p))
            std::erase_if(result.identParts, [&](const IdentPart &e) { return e.approximate && e.digit == p.digit; });
    }
    std::erase_if(result.prices, [&](const PartPrice &p) {
        const PartPrice *was = before.price(p.kind, p.key), *now = after.price(p.kind, p.key);
        return bool(was) != bool(now) || (now && !(*now == *was));
    });
    return result;
}

QString entryTypeName(const LibraryEntry &entry)
{
    struct Visitor
    {
        QString operator()(const WireType &) const { return Tr::tr("Wire type"); }
        QString operator()(const Sleeving &) const { return Tr::tr("Sleeving"); }
        QString operator()(const ConnectorPart &) const { return Tr::tr("Connector"); }
        QString operator()(const PinPart &p) const
        {
            return p.kind == PinPartKind::Terminal ? Tr::tr("Terminal")
                   : p.kind == PinPartKind::Seal   ? Tr::tr("Seal")
                                                   : Tr::tr("Cavity plug");
        }
        QString operator()(const BootPart &) const { return Tr::tr("Boot"); }
        QString operator()(const IdentPart &) const { return Tr::tr("Ident marker"); }
        QString operator()(const CoaxPart &) const { return Tr::tr("Coax"); }
        QString operator()(const SplicePart &) const { return Tr::tr("Splice"); }
    };
    return std::visit(Visitor{}, entry);
}

QString entryName(const LibraryEntry &entry)
{
    struct Visitor
    {
        QString operator()(const WireType &t) const { return t.name; }
        QString operator()(const Sleeving &s) const { return (s.family + u' ' + s.sizeLabel).trimmed(); }
        QString operator()(const ConnectorPart &p) const { return p.partNumber; }
        QString operator()(const PinPart &p) const { return p.partNumber; }
        QString operator()(const BootPart &p) const { return p.partNumber; }
        QString operator()(const IdentPart &p) const { return Tr::tr("%1 (digit %2)").arg(p.partNumber).arg(p.digit); }
        QString operator()(const CoaxPart &p) const { return p.partNumber; }
        QString operator()(const SplicePart &p) const { return p.partNumber; }
    };
    return std::visit(Visitor{}, entry);
}

std::vector<EntryDifference> entryDifferences(const LibraryEntry &file, const LibraryEntry &mine, Units units)
{
    std::vector<EntryDifference> differences;
    if (file.index() != mine.index())
        return differences;
    const std::vector<Field> theirs = fieldsOf(filled(file, mine), units);
    const std::vector<Field> ours = fieldsOf(mine, units);
    auto find = [](const std::vector<Field> &list, const QString &name) {
        const auto it = std::find_if(list.begin(), list.end(), [&](const Field &f) { return f.name == name; });
        return it == list.end() ? Field{} : *it;
    };
    for (const Field &f : theirs)
        if (const Field m = find(ours, f.name); m.text != f.text || m.exact != f.exact)
            differences.push_back({f.name, f.text, m.text});
    for (const Field &m : ours) // a gauge or opening only the user's has
        if (find(theirs, m.name).name.isEmpty() && !m.text.isEmpty())
            differences.push_back({m.name, {}, m.text});
    return differences;
}

NumberedCopy numberedCopy(const LibraryEntry &file, const Library &library)
{
    return std::visit(
        [&](auto part) -> NumberedCopy {
            // "X (1)" goes on as "X (2)", not "X (1) (1)".
            static const QRegularExpression numbered(QStringLiteral("^(.+) \\((\\d{1,4})\\)$"));
            const QRegularExpressionMatch match = numbered.match(nameOf(part));
            const QString base = match.hasMatch() ? match.captured(1) : nameOf(part);
            if constexpr (requires { part.id; })
                part.id = newId();
            for (int n = match.hasMatch() ? match.captured(2).toInt() + 1 : 1;; ++n) {
                nameOf(part) = QStringLiteral("%1 (%2)").arg(base).arg(n);
                const auto &list = listOf(library, part);
                const auto it = std::find_if(list.begin(), list.end(), [&](const auto &p) { return sameName(p, part); });
                if (it == list.end())
                    return {part, false};
                if (isSame(part, *it))
                    return {*it, true};
            }
        },
        file);
}

std::vector<FilePart> fileParts(const Harness &harness, const Library &library, const Library &user)
{
    std::vector<FilePart> parts;
    for (const LibraryEntry &entry : libraryEntries(usedLibraryEntries(harness, library))) {
        FilePart part{entry, findEntry(user, entry), {}, false};
        part.same = part.mine && isSame(entry, *part.mine);
        if (part.differs()) {
            if (const NumberedCopy copy = numberedCopy(entry, user); copy.alreadyThere)
                part.savedAs = entryName(copy.entry);
        }
        parts.push_back(std::move(part));
    }
    return parts;
}

void applyFilePartActions(const std::vector<FilePart> &parts, const std::vector<FilePartAction> &actions, Library user,
                          Library *writable, Library *embedded)
{
    auto save = [&](const LibraryEntry &entry) {
        putEntry(*writable, entry);
        putEntry(user, entry);
    };
    for (size_t i = 0; i < parts.size() && i < actions.size(); ++i) {
        const FilePart &part = parts[i];
        switch (actions[i]) {
        case FilePartAction::Leave:
            break;
        case FilePartAction::UseMine:
            if (part.mine)
                removeEntry(*embedded, part.file);
            break;
        case FilePartAction::KeepBoth:
            if (const NumberedCopy copy = numberedCopy(part.file, user); !copy.alreadyThere)
                save(copy.entry);
            break;
        case FilePartAction::Overwrite:
        case FilePartAction::Add:
            save(part.mine ? filled(part.file, *part.mine) : part.file);
            break;
        }
    }
}

} // namespace tbh
