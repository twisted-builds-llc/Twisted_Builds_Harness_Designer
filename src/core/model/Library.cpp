// SPDX-License-Identifier: GPL-3.0-or-later
#include "model/Library.h"

#include "calc/Bundle.h"
#include "calc/Idents.h"

#include "model/PinLabels.h"

#include <algorithm>
#include <QCoreApplication>
#include <QRegularExpression>
#include <QSet>

namespace tbh {

namespace {
// Translation context for this file (picked up by lupdate).
class Tr
{
    Q_DECLARE_TR_FUNCTIONS(tbh::Library)
};
} // namespace

std::optional<double> WireType::outerDiameterMm(const Gauge &gauge) const
{
    for (const WireOuterDiameter &od : outerDiameters) {
        if (od.gauge == gauge)
            return od.odMm;
    }
    return std::nullopt;
}

const WireType *Library::wireType(const QString &id) const
{
    for (const WireType &t : wireTypes) {
        if (t.id == id)
            return &t;
    }
    return nullptr;
}

const Sleeving *Library::sleeving(const QString &id) const
{
    for (const Sleeving &s : sleevings) {
        if (s.id == id)
            return &s;
    }
    return nullptr;
}

const QStringList &ConnectorPart::parts(PinPartKind kind) const
{
    switch (kind) {
    case PinPartKind::Seal:
        return seals;
    case PinPartKind::Plug:
        return plugs;
    case PinPartKind::Terminal:
        break;
    }
    return terminals;
}

QString ConnectorPart::cavitySizeFor(const QString &pinLabel, int cavityIndex) const
{
    qsizetype cavity = cavityLabels.indexOf(pinLabel);
    if (cavity < 0)
        cavity = cavityIndex;
    return cavity >= 0 && cavity < cavitySizes.size() ? cavitySizes[cavity].trimmed() : QString();
}

const ConnectorPart *Library::connectorPart(const QString &partNumber) const
{
    if (partNumber.trimmed().isEmpty())
        return nullptr;
    for (const ConnectorPart &p : connectorParts) {
        if (p.partNumber == partNumber.trimmed())
            return &p;
    }
    return nullptr;
}

const PinPart *Library::pinPart(PinPartKind kind, const QString &partNumber) const
{
    if (partNumber.trimmed().isEmpty())
        return nullptr;
    for (const PinPart &p : pinParts) {
        if (p.kind == kind && p.partNumber == partNumber.trimmed())
            return &p;
    }
    return nullptr;
}

const BootPart *Library::bootPart(const QString &partNumber) const
{
    if (partNumber.trimmed().isEmpty())
        return nullptr;
    for (const BootPart &p : bootParts) {
        if (p.partNumber == partNumber.trimmed())
            return &p;
    }
    return nullptr;
}

const IdentPart *Library::identPart(int digit, const QString &partNumber) const
{
    if (partNumber.trimmed().isEmpty())
        return nullptr;
    for (const IdentPart &p : identParts) {
        if (p.digit == digit && p.partNumber == partNumber.trimmed())
            return &p;
    }
    return nullptr;
}

const CoaxPart *Library::coaxPart(const QString &partNumber) const
{
    const QString number = partNumber.trimmed();
    for (const CoaxPart &p : coaxParts) {
        if (!number.isEmpty() && p.partNumber.compare(number, Qt::CaseInsensitive) == 0)
            return &p;
    }
    return nullptr;
}

const SplicePart *Library::splicePart(const QString &partNumber) const
{
    if (partNumber.trimmed().isEmpty())
        return nullptr;
    for (const SplicePart &p : spliceParts) {
        if (p.partNumber == partNumber.trimmed())
            return &p;
    }
    return nullptr;
}

QString identPartProblem(const IdentPart &part)
{
    if (part.partNumber.trimmed().isEmpty())
        return Tr::tr("An ident marker needs a part number.");
    if (part.digit < 0 || part.digit > 9)
        return Tr::tr("Ident marker %1: the digit must be 0 to 9.").arg(part.partNumber);
    if ((part.wireMinMm && *part.wireMinMm <= 0) || (part.wireMaxMm && *part.wireMaxMm <= 0))
        return Tr::tr("Ident marker %1: diameters must be positive.").arg(part.partNumber);
    if (part.wireMinMm && part.wireMaxMm && *part.wireMinMm > *part.wireMaxMm)
        return Tr::tr("Ident marker %1: the smallest wire is larger than the largest one.").arg(part.partNumber);
    return {};
}

int bootOpeningCount(BootKind kind, bool *exact)
{
    if (exact)
        *exact = kind != BootKind::MultiLeg;
    switch (kind) {
    case BootKind::TBreakout:
    case BootKind::YBreakout:
        return 3;
    case BootKind::MultiLeg:
        return 4;
    case BootKind::Straight:
    case BootKind::Angle45:
    case BootKind::Angle90:
    case BootKind::Inline:
        break;
    }
    return 2;
}

QString bootPartProblem(const BootPart &part)
{
    if (part.partNumber.trimmed().isEmpty())
        return Tr::tr("A boot needs a part number.");
    bool exact = true;
    const int count = bootOpeningCount(part.kind, &exact);
    const int openings = int(part.openings.size());
    if (exact ? openings != count : openings < count)
        // count is 2 to 4: always plural.
        return exact ? Tr::tr("Boot %1 needs %2 openings.").arg(part.partNumber).arg(count)
                     : Tr::tr("Boot %1 needs at least %2 openings.").arg(part.partNumber).arg(count);
    QSet<QString> labels;
    for (const BootOpening &o : part.openings) {
        const QString label = o.label.trimmed().toCaseFolded();
        if (label.isEmpty() || labels.contains(label))
            return Tr::tr("Boot %1: give each opening its own label.").arg(part.partNumber);
        labels.insert(label);
        if ((o.expandedMm && *o.expandedMm <= 0) || (o.recoveredMm && *o.recoveredMm <= 0))
            return Tr::tr("Boot %1: diameters must be positive.").arg(part.partNumber);
        if (o.expandedMm && o.recoveredMm && *o.recoveredMm > *o.expandedMm)
            return Tr::tr("Boot %1, opening %2: the recovered diameter is larger than the expanded one.")
                .arg(part.partNumber, o.label);
    }
    return {};
}

QStringList Library::sleevingFamilies() const
{
    QStringList families;
    for (const Sleeving &s : sleevings) {
        if (!families.contains(s.family))
            families.append(s.family);
    }
    return families;
}

Library mergeLibraries(const Library &user, const Library &embedded)
{
    Library merged = user;
    for (const WireType &t : embedded.wireTypes) {
        if (!user.wireType(t.id))
            merged.wireTypes.push_back(t);
    }
    for (const Sleeving &s : embedded.sleevings) {
        if (!user.sleeving(s.id))
            merged.sleevings.push_back(s);
    }
    for (const ConnectorPart &p : embedded.connectorParts) {
        const auto known = std::find_if(merged.connectorParts.begin(), merged.connectorParts.end(),
                                        [&](const ConnectorPart &m) { return m.partNumber == p.partNumber; });
        if (known == merged.connectorParts.end()) {
            merged.connectorParts.push_back(p);
        } else if (known->viewImage.isEmpty()) {
            // The picture in the file shows, and stays in it, where the user's part has none.
            known->viewImage = p.viewImage;
            known->viewImageScale = p.viewImageScale;
        }
    }
    for (const PinPart &p : embedded.pinParts) {
        if (!user.pinPart(p.kind, p.partNumber))
            merged.pinParts.push_back(p);
    }
    for (const BootPart &p : embedded.bootParts) {
        if (!user.bootPart(p.partNumber))
            merged.bootParts.push_back(p);
    }
    for (const IdentPart &p : embedded.identParts) {
        if (!user.identPart(p.digit, p.partNumber))
            merged.identParts.push_back(p);
    }
    for (const CoaxPart &p : embedded.coaxParts) {
        if (!user.coaxPart(p.partNumber))
            merged.coaxParts.push_back(p);
    }
    for (const SplicePart &p : embedded.spliceParts) {
        if (!user.splicePart(p.partNumber))
            merged.spliceParts.push_back(p);
    }
    for (const PartPrice &p : embedded.prices) {
        if (!user.price(p.kind, p.key))
            merged.prices.push_back(p);
    }
    return merged;
}

const PartPrice *Library::price(PriceKind kind, const QString &key) const
{
    if (key.isEmpty())
        return nullptr;
    for (const PartPrice &p : prices)
        if (p.kind == kind && p.key == key)
            return &p;
    return nullptr;
}

void Library::setPrice(const PartPrice &price)
{
    for (PartPrice &p : prices) {
        if (p.kind == price.kind && p.key == price.key) {
            p = price;
            return;
        }
    }
    prices.push_back(price);
}

void Library::clearPrice(PriceKind kind, const QString &key)
{
    std::erase_if(prices, [&](const PartPrice &p) { return p.kind == kind && p.key == key; });
}

QString wirePriceKey(const QString &wireTypeId, const Gauge &gauge)
{
    return wireTypeId + QLatin1Char('|') + QString::number(gauge.value)
           + (gauge.system == GaugeSystem::Awg ? QStringLiteral(" AWG") : QStringLiteral(" mm2"));
}

namespace {

template<typename T, typename Key>
std::vector<T> applyEdits(const std::vector<T> &base, const std::vector<T> &mine, const std::vector<T> &theirs, Key key)
{
    auto find = [&](const std::vector<T> &list, const T &entry) -> const T * {
        for (const T &t : list)
            if (key(t) == key(entry))
                return &t;
        return nullptr;
    };
    std::vector<T> result;
    for (const T &t : theirs) {
        const T *was = find(base, t);
        const T *now = find(mine, t);
        if (was && !now)
            continue; // deleted here
        result.push_back(now && (!was || !(*now == *was)) ? *now : t);
    }
    for (const T &t : mine) {
        if (find(theirs, t))
            continue;
        const T *was = find(base, t);
        if (!was || !(*was == t)) // added here, or changed here and deleted there: kept
            result.push_back(t);
    }
    return result;
}

} // namespace

Library applyLibraryEdits(const Library &base, const Library &mine, const Library &theirs)
{
    const auto id = [](const auto &entry) { return entry.id; };
    const auto partNumber = [](const auto &part) { return part.partNumber; };
    Library result;
    result.wireTypes = applyEdits(base.wireTypes, mine.wireTypes, theirs.wireTypes, id);
    result.sleevings = applyEdits(base.sleevings, mine.sleevings, theirs.sleevings, id);
    result.connectorParts = applyEdits(base.connectorParts, mine.connectorParts, theirs.connectorParts, partNumber);
    result.pinParts = applyEdits(base.pinParts, mine.pinParts, theirs.pinParts,
                                 [](const PinPart &p) { return std::pair(p.kind, p.partNumber); });
    result.bootParts = applyEdits(base.bootParts, mine.bootParts, theirs.bootParts, partNumber);
    result.identParts = applyEdits(base.identParts, mine.identParts, theirs.identParts,
                                   [](const IdentPart &p) { return std::pair(p.digit, p.partNumber); });
    result.coaxParts = applyEdits(base.coaxParts, mine.coaxParts, theirs.coaxParts, partNumber);
    result.spliceParts = applyEdits(base.spliceParts, mine.spliceParts, theirs.spliceParts, partNumber);
    result.prices = applyEdits(base.prices, mine.prices, theirs.prices,
                               [](const PartPrice &p) { return std::pair(p.kind, p.key); });
    return result;
}

std::vector<PartChoice> pinPartChoices(const Library &library, const QString &housingPartNumber,
                                       PinPartKind kind, const QString &cavitySize)
{
    std::vector<PartChoice> listed;
    QSet<QString> seen;
    if (const ConnectorPart *housing = library.connectorPart(housingPartNumber)) {
        for (const QString &number : housing->parts(kind)) {
            if (seen.contains(number))
                continue;
            seen.insert(number);
            listed.push_back({number, library.pinPart(kind, number), true});
        }
    }
    std::vector<PartChoice> all;
    for (const PinPart &p : library.pinParts) {
        if (p.kind == kind)
            all.push_back({p.partNumber, &p, false});
    }
    // `strict`: only parts that state the size, not those without one.
    auto ofSize = [&](const std::vector<PartChoice> &choices, bool strict) {
        std::vector<PartChoice> result;
        for (const PartChoice &c : choices) {
            const bool stated = c.part && !c.part->contactSize.trimmed().isEmpty();
            if (stated ? contactSizesMatch(c.part->contactSize, cavitySize) : !strict)
                result.push_back(c);
        }
        return result;
    };
    const std::vector<PartChoice> &candidates = listed.empty() ? all : listed;
    if (cavitySize.trimmed().isEmpty())
        return candidates;
    if (std::vector<PartChoice> fitting = ofSize(candidates, false); !fitting.empty())
        return fitting;
    // The housing lists none of this size (incomplete data): the library's of that size.
    if (std::vector<PartChoice> fitting = ofSize(all, true); !fitting.empty())
        return fitting;
    return candidates;
}

namespace {

QString sizeKey(QString size)
{
    size = size.trimmed().toLower();
    if (size.startsWith(u"size"))
        size = size.mid(4);
    return size.remove(u' ');
}

} // namespace

namespace {

// The sizes listed in `text` ("12, 16", "12/16", "12; 16"), as keys; empty ones dropped.
QStringList sizeKeys(const QString &text)
{
    static const QRegularExpression separators(QStringLiteral("[,;/]"));
    QStringList keys;
    for (const QString &size : text.split(separators)) {
        if (const QString key = sizeKey(size); !key.isEmpty())
            keys << key;
    }
    return keys;
}

} // namespace

bool contactSizesMatch(const QString &a, const QString &b)
{
    const QStringList ka = sizeKeys(a);
    const QStringList kb = sizeKeys(b);
    if (ka.isEmpty() || kb.isEmpty())
        return true;
    return std::any_of(ka.begin(), ka.end(), [&](const QString &k) { return kb.contains(k); });
}

QString cavitySizesText(const ConnectorPart &housing)
{
    QStringList sizes; // in order of first appearance
    for (qsizetype i = 0; i < housing.cavityLabels.size() && i < housing.cavitySizes.size(); ++i) {
        const QString size = housing.cavitySizes[i].trimmed();
        if (!size.isEmpty() && !sizes.contains(size))
            sizes << size;
    }
    QStringList groups;
    for (const QString &size : sizes) {
        QStringList labels;
        for (qsizetype i = 0; i < housing.cavityLabels.size() && i < housing.cavitySizes.size(); ++i) {
            if (housing.cavitySizes[i].trimmed() == size)
                labels << housing.cavityLabels[i];
        }
        groups << size + QStringLiteral(": ") + compressPinLabels(labels);
    }
    return groups.join(QStringLiteral("; "));
}

std::optional<QStringList> parseCavitySizes(const QString &text, const QStringList &cavityLabels,
                                            QString *error)
{
    QStringList sizes(cavityLabels.size());
    bool any = false;
    static const QRegularExpression groupSeparator(QStringLiteral("[;\\n]"));
    for (const QString &group : text.split(groupSeparator, Qt::SkipEmptyParts)) {
        if (group.trimmed().isEmpty())
            continue;
        const qsizetype colon = group.indexOf(u':');
        const QString size = colon < 0 ? QString() : group.left(colon).trimmed();
        if (size.isEmpty()) {
            *error = Tr::tr("\"%1\" needs a size first, e.g. \"16: 1-4\".").arg(group.trimmed());
            return std::nullopt;
        }
        QString patternError;
        const auto labels = expandPinPattern(group.mid(colon + 1), 1, false, &patternError);
        if (!labels) {
            *error = Tr::tr("Size %1: %2").arg(size, patternError);
            return std::nullopt;
        }
        for (const QString &label : *labels) {
            const qsizetype cavity = cavityLabels.indexOf(label);
            if (cavity < 0) {
                *error = Tr::tr("Size %1: there is no cavity %2.").arg(size, label);
                return std::nullopt;
            }
            if (!sizes[cavity].isEmpty() && sizes[cavity] != size) {
                *error = Tr::tr("Cavity %1 is given two sizes.").arg(label);
                return std::nullopt;
            }
            sizes[cavity] = size;
            any = true;
        }
    }
    return any ? sizes : QStringList{};
}

QString housingAccessoriesText(const std::vector<HousingAccessory> &accessories)
{
    QStringList entries;
    for (const HousingAccessory &a : accessories) {
        QString entry = a.name + QStringLiteral(": ") + a.partNumber;
        if (a.quantity != 1)
            entry += QStringLiteral(" x%1").arg(a.quantity);
        entries << entry;
    }
    return entries.join(QStringLiteral("; "));
}

std::optional<std::vector<HousingAccessory>> parseHousingAccessories(const QString &text, QString *error)
{
    std::vector<HousingAccessory> accessories;
    static const QRegularExpression separator(QStringLiteral("[;\\n]"));
    // "part number x2" / "part number X 2" / "part number ×2": the quantity at the end.
    static const QRegularExpression quantity(QStringLiteral("^(.*\\S)\\s+[xX\u00d7]\\s*(\\d+)$"));
    for (const QString &entry : text.split(separator, Qt::SkipEmptyParts)) {
        if (entry.trimmed().isEmpty())
            continue;
        const qsizetype colon = entry.indexOf(u':');
        HousingAccessory a;
        a.name = colon < 0 ? QString() : entry.left(colon).trimmed();
        QString rest = colon < 0 ? entry.trimmed() : entry.mid(colon + 1).trimmed();
        if (const QRegularExpressionMatch m = quantity.match(rest); m.hasMatch()) {
            rest = m.captured(1).trimmed();
            a.quantity = m.captured(2).toInt();
        }
        if (a.name.isEmpty() || rest.isEmpty()) {
            *error = Tr::tr("\"%1\" needs a name and a part number, e.g. \"Wedgelock: W2S\".").arg(entry.trimmed());
            return std::nullopt;
        }
        if (a.quantity < 1 || a.quantity > 999) {
            *error = Tr::tr("%1: the quantity must be 1 to 999.").arg(a.name);
            return std::nullopt;
        }
        a.partNumber = rest;
        accessories.push_back(a);
    }
    return accessories;
}

Library usedLibraryEntries(const Harness &harness, const Library &library)
{
    QSet<QString> wireTypes;
    for (const Wire &w : harness.wires)
        wireTypes.insert(w.wireTypeId);
    QSet<QString> sleevings;
    for (const LayoutSegment &s : harness.layoutSegments) {
        sleevings.insert(s.sleevingId);
        for (const ProtectionLayer &layer : s.protectionLayers)
            sleevings.insert(layer.sleevingId);
    }
    for (const LayoutAccessory &a : harness.accessories)
        sleevings.insert(a.coverSleevingId);
    for (const Splice &s : harness.splices) {
        // The covering's part; for Auto the heat shrink it picks from this library, so the
        // drawing still has one where the reader's library does not.
        if (const Sleeving *part = calc::spliceCoveringPart(harness, library, s).sleeving)
            sleevings.insert(part->id);
    }
    QSet<QString> connectors;
    QSet<QString> terminals, seals, plugs, boots;
    for (const Connector &c : harness.connectors) {
        connectors.insert(c.partNumber.trimmed());
        boots.insert(c.bootPartNumber.trimmed());
        for (const Pin &p : c.pins) {
            terminals.insert(p.terminalPartNumber.trimmed());
            seals.insert(p.sealPartNumber.trimmed());
            plugs.insert(p.plugPartNumber.trimmed());
        }
    }
    for (const FreeEnd &f : harness.freeEnds)
        terminals.insert(f.terminalPartNumber.trimmed());
    Library used;
    for (const ConnectorPart &p : library.connectorParts) {
        if (connectors.contains(p.partNumber))
            used.connectorParts.push_back(p);
    }
    for (const PinPart &p : library.pinParts) {
        const QSet<QString> &numbers = p.kind == PinPartKind::Terminal ? terminals
                                       : p.kind == PinPartKind::Seal   ? seals
                                                                       : plugs;
        if (numbers.contains(p.partNumber))
            used.pinParts.push_back(p);
    }
    for (const BootPart &p : library.bootParts) {
        if (boots.contains(p.partNumber))
            used.bootParts.push_back(p);
    }
    QSet<const IdentPart *> idents;
    for (const Wire &w : harness.wires)
        for (const bool endB : {false, true})
            for (const calc::IdentMarker &marker : calc::identMarkers(library, w, calc::wireIdents(w, endB)))
                if (marker.part)
                    idents.insert(marker.part);
    for (const IdentPart &p : library.identParts) {
        if (idents.contains(&p))
            used.identParts.push_back(p);
    }
    QSet<const CoaxPart *> coax;
    for (const Cable &c : harness.cables)
        if (c.coax)
            coax.insert(library.coaxPart(c.partNumber));
    for (const CoaxPart &p : library.coaxParts) {
        if (coax.contains(&p))
            used.coaxParts.push_back(p);
    }
    QSet<QString> splices;
    for (const Splice &s : harness.splices)
        splices.insert(s.partNumber.trimmed());
    for (const SplicePart &p : library.spliceParts) {
        if (splices.contains(p.partNumber))
            used.spliceParts.push_back(p);
    }
    for (const WireType &t : library.wireTypes) {
        if (wireTypes.contains(t.id))
            used.wireTypes.push_back(t);
    }
    for (const Sleeving &s : library.sleevings) {
        if (sleevings.contains(s.id))
            used.sleevings.push_back(s);
    }
    return used;
}

} // namespace tbh
