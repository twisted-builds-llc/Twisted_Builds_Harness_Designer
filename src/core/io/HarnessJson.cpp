// SPDX-License-Identifier: GPL-3.0-or-later
#include "io/HarnessJson.h"

#include "io/FileFormat.h"

#include <QCoreApplication>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonParseError>
#include <QSet>

#include <utility>
#include <algorithm>
#include <cmath>

namespace tbh::io {

namespace {
// Translation context for this file (picked up by lupdate).
class Tr
{
    Q_DECLARE_TR_FUNCTIONS(tbh::io::HarnessJson)
};
} // namespace

using namespace Qt::StringLiterals;

namespace {

// Thrown inside this file only; converted to an error string at the API boundary.
struct FormatError
{
    QString message;
};

[[noreturn]] void fail(const QString &message)
{
    throw FormatError{message};
}

// ---- enum <-> string ------------------------------------------------------

template<typename E>
struct EnumName
{
    E value;
    const char *name;
};

constexpr EnumName<AccessoryKind> kAccessoryKinds[] = {{AccessoryKind::Label, "label"},
                                                       {AccessoryKind::Tie, "tie"}};
constexpr EnumName<PinContact> kPinContacts[] = {{PinContact::Separate, "separate"}, {PinContact::Included, "included"},
                                                 {PinContact::Shell, "shell"}};
constexpr EnumName<PictureSide> kPictureSides[] = {{PictureSide::Bottom, "bottom"}, {PictureSide::Left, "left"},
                                                   {PictureSide::Top, "top"}, {PictureSide::Right, "right"}};
constexpr EnumName<BootKind> kBootKinds[] = {{BootKind::Straight, "straight"}, {BootKind::Angle45, "45"},
                                             {BootKind::Angle90, "90"},       {BootKind::TBreakout, "t"},
                                             {BootKind::YBreakout, "y"},      {BootKind::MultiLeg, "multiLeg"},
                                             {BootKind::Inline, "inline"}};
constexpr EnumName<PinPartKind> kPinPartKinds[] = {{PinPartKind::Terminal, "terminal"},
                                                   {PinPartKind::Seal, "seal"},
                                                   {PinPartKind::Plug, "plug"}};
constexpr EnumName<SpliceStyle> kSpliceStyles[] = {{SpliceStyle::Butt, "butt"}, {SpliceStyle::Parallel, "parallel"}};
constexpr EnumName<PremadeKind> kPremadeKinds[] = {{PremadeKind::Pigtail, "pigtail"},
                                                   {PremadeKind::PatchCord, "patchCord"}};
constexpr EnumName<SpliceCoveringKind> kCoveringKinds[] = {{SpliceCoveringKind::HeatShrink, "heatShrink"},
                                                           {SpliceCoveringKind::Tape, "tape"},
                                                           {SpliceCoveringKind::Other, "other"}};
constexpr EnumName<ShrinkPick> kShrinkPicks[] = {{ShrinkPick::AdhesiveLined, "adhesiveLined"},
                                                 {ShrinkPick::Standard, "standard"}};
constexpr EnumName<Gender> kGenders[] = {
    {Gender::None, "none"}, {Gender::Male, "male"}, {Gender::Female, "female"}};
constexpr EnumName<GaugeSystem> kGaugeSystems[] = {
    {GaugeSystem::Awg, "awg"}, {GaugeSystem::Mm2, "mm2"}};
constexpr EnumName<FreeEndKind> kFreeEndKinds[] = {{FreeEndKind::FlyingLead, "flyingLead"},
                                                   {FreeEndKind::Eyelet, "eyelet"},
                                                   {FreeEndKind::RingTerminal, "ringTerminal"},
                                                   {FreeEndKind::Bare, "bare"},
                                                   {FreeEndKind::Cut, "cut"}};
constexpr EnumName<EndType> kEndTypes[] = {{EndType::Pin, "pin"},
                                           {EndType::Splice, "splice"},
                                           {EndType::FlyingLead, "flyingLead"},
                                           {EndType::Eyelet, "eyelet"},
                                           {EndType::RingTerminal, "ringTerminal"},
                                           {EndType::Bare, "bare"}};
constexpr EnumName<SchematicSymbol> kSchematicSymbols[] = {{SchematicSymbol::None, "none"},
                                                           {SchematicSymbol::Ground, "ground"},
                                                           {SchematicSymbol::ChassisGround, "chassisGround"},
                                                           {SchematicSymbol::Power, "power"}};
constexpr EnumName<CableSource> kCableSources[] = {{CableSource::Built, "built"}, {CableSource::Bought, "bought"}};
constexpr EnumName<WireLead> kWireLeads[] = {
    {WireLead::Auto, "auto"}, {WireLead::Left, "left"}, {WireLead::Right, "right"}};
constexpr EnumName<SchematicRouteStyle> kRouteStyles[] = {{SchematicRouteStyle::Square, "square"},
                                                           {SchematicRouteStyle::Angle45, "45"},
                                                           {SchematicRouteStyle::Direct, "direct"}};
constexpr EnumName<PrintedPins> kPrintedPins[] = {
    {PrintedPins::Used, "used"},
    {PrintedPins::All, "all"},
    {PrintedPins::Chosen, "chosen"},
};
constexpr EnumName<PinSide> kPinSides[] = {
    {PinSide::Both, "both"}, {PinSide::Left, "left"}, {PinSide::Right, "right"}};
constexpr EnumName<LayoutNodeType> kLayoutNodeTypes[] = {{LayoutNodeType::Connector, "connector"},
                                                         {LayoutNodeType::Branch, "branch"},
                                                         {LayoutNodeType::Splice, "splice"},
                                                         {LayoutNodeType::FlyingLead, "flyingLead"},
                                                         {LayoutNodeType::Eyelet, "eyelet"}};
constexpr EnumName<SleevingCoverage> kSleevingCoverages[] = {{SleevingCoverage::Full, "full"}};
constexpr EnumName<SleevingKind> kSleevingKinds[] = {{SleevingKind::Braided, "braided"},
                                                     {SleevingKind::SplitLoom, "splitLoom"},
                                                     {SleevingKind::HeatShrink, "heatShrink"},
                                                     {SleevingKind::Other, "other"}};

template<typename E, size_t N>
QString enumToString(const EnumName<E> (&table)[N], E value)
{
    for (const auto &entry : table) {
        if (entry.value == value)
            return QString::fromLatin1(entry.name);
    }
    Q_UNREACHABLE_RETURN(QString());
}

template<typename E, size_t N>
std::optional<E> enumFromString(const EnumName<E> (&table)[N], const QString &text)
{
    for (const auto &entry : table) {
        if (text == QLatin1StringView(entry.name))
            return entry.value;
    }
    return std::nullopt;
}

// ---- reading --------------------------------------------------------------

// Reads typed fields from one JSON object, tracking which keys were consumed so the
// rest can be preserved in `extra`. Absent keys yield defaults; wrong types fail.
class ObjectReader
{
public:
    ObjectReader(QJsonObject object, QString context)
        : m_object(std::move(object))
        , m_context(std::move(context))
    {
    }

    const QString &context() const { return m_context; }

    QString string(const char *key, bool required = false)
    {
        const QJsonValue value = take(key, required);
        if (value.isUndefined())
            return {};
        if (!value.isString())
            failType(key, "string");
        return value.toString();
    }

    QString id(const char *key = "id")
    {
        const QString value = string(key, true);
        if (value.isEmpty())
            fail(Tr::tr("%1: \"%2\" must not be empty.").arg(m_context, QLatin1StringView(key)));
        return value;
    }

    double number(const char *key, double defaultValue, bool required = false)
    {
        const QJsonValue value = take(key, required);
        if (value.isUndefined())
            return defaultValue;
        if (!value.isDouble())
            failType(key, "number");
        return value.toDouble();
    }

    std::optional<double> optionalNumber(const char *key)
    {
        const QJsonValue value = take(key, false);
        if (value.isUndefined() || value.isNull())
            return std::nullopt;
        if (!value.isDouble())
            failType(key, "number");
        return value.toDouble();
    }

    bool has(const char *key) const { return m_object.contains(QString::fromLatin1(key)); }

    bool boolean(const char *key, bool defaultValue)
    {
        const QJsonValue value = take(key, false);
        if (value.isUndefined())
            return defaultValue;
        if (!value.isBool())
            failType(key, "boolean");
        return value.toBool();
    }

    QJsonArray array(const char *key)
    {
        const QJsonValue value = take(key, false);
        if (value.isUndefined())
            return {};
        if (!value.isArray())
            failType(key, "array");
        return value.toArray();
    }

    QJsonObject object(const char *key, bool required = false)
    {
        const QJsonValue value = take(key, required);
        if (value.isUndefined())
            return {};
        if (!value.isObject())
            failType(key, "object");
        return value.toObject();
    }

    template<typename E, size_t N>
    E enumValue(const char *key, const EnumName<E> (&table)[N], E defaultValue)
    {
        const QJsonValue value = take(key, false);
        if (value.isUndefined())
            return defaultValue;
        if (!value.isString())
            failType(key, "string");
        const auto parsed = enumFromString(table, value.toString());
        if (!parsed)
            fail(Tr::tr("%1: unknown value \"%2\" for \"%3\".")
                     .arg(m_context, value.toString(), QLatin1StringView(key)));
        return *parsed;
    }

    QJsonObject extra() const
    {
        QJsonObject rest = m_object;
        for (const QString &key : m_used)
            rest.remove(key);
        return rest;
    }

private:
    QJsonValue take(const char *key, bool required)
    {
        const QString name = QString::fromLatin1(key);
        m_used.insert(name);
        const QJsonValue value = m_object.value(name);
        if (required && value.isUndefined())
            fail(Tr::tr("%1: missing required field \"%2\".").arg(m_context, name));
        return value;
    }

    [[noreturn]] void failType(const char *key, const char *type) const
    {
        fail(Tr::tr("%1: field \"%2\" must be a %3.")
                 .arg(m_context, QLatin1StringView(key), QLatin1StringView(type)));
    }

    QJsonObject m_object;
    QString m_context;
    QSet<QString> m_used;
};

QJsonObject requireObject(const QJsonValue &value, const QString &context)
{
    if (!value.isObject())
        fail(Tr::tr("%1 must be an object.").arg(context));
    return value.toObject();
}

QString indexed(const QString &base, qsizetype index)
{
    return QStringLiteral("%1[%2]").arg(base).arg(index);
}

QJsonDocument parseEntry(const ZipEntries &entries, QLatin1StringView name, bool required)
{
    const auto it = entries.find(QString(name));
    if (it == entries.end()) {
        if (required)
            fail(Tr::tr("The container is missing \"%1\".").arg(name));
        return {};
    }
    QJsonParseError parseError;
    QJsonDocument doc = QJsonDocument::fromJson(it->second, &parseError);
    if (parseError.error != QJsonParseError::NoError)
        fail(Tr::tr("\"%1\" is not valid JSON: %2 (offset %3).")
                 .arg(name, parseError.errorString())
                 .arg(parseError.offset));
    return doc;
}

QJsonArray entryArray(const ZipEntries &entries, QLatin1StringView name)
{
    const QJsonDocument doc = parseEntry(entries, name, false);
    if (doc.isNull())
        return {};
    if (!doc.isArray())
        fail(Tr::tr("\"%1\" must contain a JSON array.").arg(name));
    return doc.array();
}

Pin readPin(ObjectReader r)
{
    Pin pin;
    pin.id = r.id();
    pin.label = r.string("label");
    pin.circuitText = r.string("circuitText");
    pin.terminalPartNumber = r.string("terminalPartNumber");
    pin.sealPartNumber = r.string("sealPartNumber");
    pin.isCavityPlug = r.boolean("isCavityPlug", false);
    pin.plugPartNumber = r.string("plugPartNumber");
    pin.contact = r.enumValue("contact", kPinContacts, PinContact::Separate);
    pin.line = r.string("line").trimmed();
    pin.sameContact = r.boolean("sameContact", false);
    pin.notes = r.string("notes");
    pin.makerColor = r.string("makerColor");
    pin.extra = r.extra();
    return pin;
}

// #16 Included parts, in file order.
constexpr std::pair<bool PremadeIncludes::*, const char *> kPremadeIncludes[] = {
    {&PremadeIncludes::housing, "housing"},
    {&PremadeIncludes::seals, "seals"},
    {&PremadeIncludes::cavityPlugs, "cavityPlugs"},
    {&PremadeIncludes::accessories, "accessories"},
    {&PremadeIncludes::bootBackshell, "bootBackshell"}};

// `listKey` (["housing", "seals", ...]) if present; else the meaning before the list: housing
// and seals, plus the accessories if `legacyKey` is true.
PremadeIncludes premadeIncludesFrom(ObjectReader &r, const char *listKey, const char *legacyKey)
{
    const bool legacyAccessories = r.boolean(legacyKey, false);
    if (!r.has(listKey))
        return PremadeIncludes{true, true, false, legacyAccessories, false};
    PremadeIncludes includes{false, false, false, false, false};
    for (const QJsonValue &v : r.array(listKey)) {
        bool known = false;
        for (const auto &[member, name] : kPremadeIncludes)
            if (v.toString() == QLatin1StringView(name)) {
                includes.*member = true;
                known = true;
            }
        if (!known)
            fail(Tr::tr("%1: unknown value \"%2\" for \"%3\".")
                     .arg(r.context(), v.toString(), QLatin1StringView(listKey)));
    }
    return includes;
}

// Housing + seals: nothing; + accessories: the older `legacyKey`: true; else `listKey`.
void writePremadeIncludes(QJsonObject &o, const PremadeIncludes &includes, const QString &listKey,
                          const QString &legacyKey)
{
    o.remove(listKey);
    o.remove(legacyKey);
    if (includes == PremadeIncludes{})
        return;
    if (includes == PremadeIncludes{true, true, false, true, false}) {
        o[legacyKey] = true;
        return;
    }
    QJsonArray list;
    for (const auto &[member, name] : kPremadeIncludes)
        if (includes.*member)
            list.append(QString::fromLatin1(name));
    o[listKey] = list;
}

// #16: {"partNumber", "instance"}; absent = not pre-made.
PremadeTag readPremadeTag(ObjectReader &r)
{
    const QJsonObject o = r.object("premade");
    if (o.isEmpty())
        return {};
    ObjectReader tag(o, r.context() + QStringLiteral(".premade"));
    PremadeTag result{tag.string("partNumber", true), tag.string("instance"), {}};
    result.includes = premadeIncludesFrom(tag, "includes", "accessories");
    result.pieces = std::max(0, int(tag.number("pieces", 0)));
    return result;
}

void writePremadeTag(QJsonObject &o, const PremadeTag &tag)
{
    if (!tag.partNumber.isEmpty()) { // a file tag always has its part number
        QJsonObject t{{u"partNumber"_s, tag.partNumber}, {u"instance"_s, tag.instance}};
        writePremadeIncludes(t, tag.includes, u"includes"_s, u"accessories"_s);
        if (tag.pieces > 0)
            t[u"pieces"] = tag.pieces;
        o[u"premade"] = t;
    } else
        o.remove(u"premade");
}

// `pictureOf`: connectors that have the picture of another, by id.
Connector readConnector(ObjectReader r, QHash<QString, QString> &pictureOf)
{
    Connector c;
    c.id = r.id();
    c.label = r.string("label");
    c.partNumber = r.string("partNumber");
    c.manufacturer = r.string("manufacturer");
    c.description = r.string("description");
    c.gender = r.enumValue("gender", kGenders, Gender::None);
    c.notes = r.string("notes");
    c.backshellPartNumber = r.string("backshellPartNumber");
    c.strainReliefPartNumber = r.string("strainReliefPartNumber");
    c.bootPartNumber = r.string("bootPartNumber");
    c.factory = r.boolean("factory", false);
    c.schematicPinSide = r.enumValue("schematicPinSide", kPinSides, PinSide::Both);
    c.schematicReverseRows = r.boolean("schematicReverseRows", false);
    c.printedPins = r.enumValue("printedPins", kPrintedPins, PrintedPins::Used);
    for (const QJsonValue &pin : r.array("printPinIds")) {
        if (!pin.isString())
            fail(Tr::tr("%1 must be a list of pin ids.").arg(r.context() + QStringLiteral(".printPinIds")));
        c.printPinIds << pin.toString();
    }
    c.pinoutLocked = r.boolean("pinoutLocked", false);
    c.premade = readPremadeTag(r);
    c.picture = QByteArray::fromBase64(r.string("picture").toLatin1());
    if (const QString of = r.string("pictureOf"); !of.isEmpty())
        pictureOf.insert(c.id, of);
    const QJsonArray pins = r.array("pins");
    const QString pinsContext = r.context() + QStringLiteral(".pins");
    for (qsizetype i = 0; i < pins.size(); ++i) {
        const QString context = indexed(pinsContext, i);
        c.pins.push_back(readPin(ObjectReader(requireObject(pins[i], context), context)));
        if (c.pins.size() < 2 || c.pins[c.pins.size() - 2].line.isEmpty() || c.pins.back().line.isEmpty())
            c.pins.back().sameContact = false; // no contact to be a line of
    }
    c.extra = r.extra();
    return c;
}

WireEnd readWireEnd(ObjectReader r)
{
    const QString type = r.string("type", true);
    if (type == QLatin1StringView("pin"))
        return PinRef{r.id("connectorId"), r.id("pinId")};
    if (type == QLatin1StringView("splice"))
        return SpliceRef{r.id("spliceId")};
    if (type == QLatin1StringView("free"))
        return FreeEndRef{r.id("freeEndId")};
    fail(Tr::tr("%1: unknown wire end type \"%2\".").arg(r.context(), type));
}

// #29: ident markers, as the digits they stand for.
QString readIdents(const QString &text, const QString &context)
{
    if (!std::all_of(text.begin(), text.end(), [](QChar c) { return c >= u'0' && c <= u'9'; }))
        fail(Tr::tr("%1 must be digits only.").arg(context));
    return text;
}

Wire readWire(ObjectReader r)
{
    Wire w;
    w.id = r.id();
    w.name = r.string("name");
    w.circuitId = r.string("circuitId");
    const QString base = r.context();
    w.endA = readWireEnd(ObjectReader(r.object("endA", true), base + QStringLiteral(".endA")));
    w.endB = readWireEnd(ObjectReader(r.object("endB", true), base + QStringLiteral(".endB")));
    w.baseColor = r.string("baseColor");
    w.stripeColor = r.string("stripeColor");
    ObjectReader gauge(r.object("gauge"), base + QStringLiteral(".gauge"));
    w.gauge.value = gauge.number("value", 0.0);
    w.gauge.system = gauge.enumValue("system", kGaugeSystems, GaugeSystem::Awg);
    w.wireTypeId = r.string("wireTypeId");
    r.string("conductorKind"); // schema 1-3 wrote "single"; no longer used
    w.lengthOverrideMm = r.optionalNumber("lengthOverrideMm");
    w.trimToMm = r.optionalNumber("trimToMm"); // #16, per placed lead
    w.identA = readIdents(r.string("identA"), base + QStringLiteral(".identA"));
    if (r.has("identB"))
        w.identB = readIdents(r.string("identB"), base + QStringLiteral(".identB"));
    w.factory = r.boolean("factory", false);
    w.leadA = r.enumValue("leadA", kWireLeads, WireLead::Auto);
    w.leadB = r.enumValue("leadB", kWireLeads, WireLead::Auto);
    w.schematicRouteStyle = r.enumValue("schematicRouteStyle", kRouteStyles, SchematicRouteStyle::Square);
    w.premade = readPremadeTag(r);
    if (const QJsonObject crimped = r.object("crimpedEnds"); !crimped.isEmpty()) {
        ObjectReader ends(crimped, base + QStringLiteral(".crimpedEnds"));
        for (auto [key, end] : {std::pair{"A", &w.crimpA}, std::pair{"B", &w.crimpB}})
            if (crimped.contains(QLatin1StringView(key)))
                *end = ends.string(key);
    }
    const QJsonArray route = r.array("routeSegmentIds");
    for (qsizetype i = 0; i < route.size(); ++i) {
        if (!route[i].isString())
            fail(Tr::tr("%1 must be a string.").arg(indexed(base + QStringLiteral(".routeSegmentIds"), i)));
        w.routeSegmentIds.push_back(route[i].toString());
    }
    w.extra = r.extra();
    return w;
}

Cable readCable(ObjectReader r)
{
    Cable c;
    c.id = r.id();
    c.label = r.string("label");
    const QString base = r.context();
    const QJsonArray wires = r.array("wireIds");
    for (qsizetype i = 0; i < wires.size(); ++i) {
        if (!wires[i].isString())
            fail(Tr::tr("%1 must be a string.").arg(indexed(base + QStringLiteral(".wireIds"), i)));
        c.wireIds.push_back(wires[i].toString());
    }
    c.twisted = r.boolean("twisted", true);
    c.layLengthMm = r.optionalNumber("layLengthMm");
    c.shieldWireId = r.string("shieldWireId");
    c.source = r.enumValue("source", kCableSources, CableSource::Built);
    c.partNumber = r.string("partNumber");
    c.jacketOdMm = r.optionalNumber("jacketOdMm");
    c.shieldPartNumber = r.string("shieldPartNumber");
    c.coax = r.boolean("coax", false);
    c.impedanceOhm = r.optionalNumber("impedanceOhm");
    c.notes = r.string("notes");
    c.extra = r.extra();
    return c;
}

// Optional "points" of a splice or free end: [{"wire": id, "circuit": text}, ...], both keys
// optional (absent = spare point without planned circuit).
std::vector<ConnectionPoint> readConnectionPoints(ObjectReader &r)
{
    std::vector<ConnectionPoint> points;
    const QJsonArray array = r.array("points");
    const QString context = r.context() + QStringLiteral(".points");
    for (qsizetype i = 0; i < array.size(); ++i) {
        const QString pointContext = indexed(context, i);
        ObjectReader p(requireObject(array[i], pointContext), pointContext);
        points.push_back(ConnectionPoint{p.string("wire"), p.string("circuit")});
    }
    return points;
}

void writeConnectionPoints(QJsonObject &o, const std::vector<ConnectionPoint> &points)
{
    o.remove(u"points"_s);
    if (points.empty())
        return;
    QJsonArray array;
    for (const ConnectionPoint &p : points) {
        QJsonObject point;
        if (!p.wireId.isEmpty())
            point[u"wire"_s] = p.wireId;
        if (!p.circuitText.isEmpty())
            point[u"circuit"_s] = p.circuitText;
        array.append(point);
    }
    o[u"points"_s] = array;
}

Splice readSplice(ObjectReader r)
{
    Splice s;
    s.id = r.id();
    s.label = r.string("label");
    s.partNumber = r.string("partNumber");
    s.symbol = r.enumValue("symbol", kSchematicSymbols, SchematicSymbol::None);
    s.points = readConnectionPoints(r);
    s.bodyDiameterMm = r.optionalNumber("bodyDiameterMm");
    s.bodyLengthMm = r.optionalNumber("bodyLengthMm");
    s.buildUp = r.boolean("buildUp", false);
    // Splice covering: absent = none.
    if (const QJsonObject o = r.object("covering"); !o.isEmpty()) {
        ObjectReader c(o, r.context() + QStringLiteral(".covering"));
        const QJsonValue kind = o.value(u"kind");
        if (!kind.isString() || !enumFromString(kCoveringKinds, kind.toString()))
            fail(Tr::tr("%1: unknown value \"%2\" for \"kind\".").arg(c.context(), kind.toVariant().toString()));
        s.covering.kind = c.enumValue("kind", kCoveringKinds, SpliceCoveringKind::Other);
        s.covering.sleevingId = c.string("sleevingId");
        s.covering.text = c.string("text");
        s.covering.lengthMm = c.number("lengthMm", 25.4);
        s.covering.autoPick = c.enumValue("autoPick", kShrinkPicks, ShrinkPick::Either);
    }
    s.extra = r.extra();
    return s;
}

FreeEnd readFreeEnd(ObjectReader r)
{
    FreeEnd f;
    f.id = r.id();
    f.kind = r.enumValue("kind", kFreeEndKinds, FreeEndKind::FlyingLead);
    f.label = r.string("label");
    f.terminalPartNumber = r.string("terminalPartNumber");
    f.symbol = r.enumValue("symbol", kSchematicSymbols, SchematicSymbol::None);
    f.pairedCutId = r.string("pairedCutId");
    f.points = readConnectionPoints(r);
    f.extra = r.extra();
    return f;
}

LayoutNode readLayoutNode(ObjectReader r)
{
    LayoutNode n;
    n.id = r.id();
    n.type = r.enumValue("type", kLayoutNodeTypes, LayoutNodeType::Branch);
    n.refId = r.string("refId");
    // Files from before v0.1.1 name the list sharedSpliceIds.
    for (const char *key : {"sharedRefIds", "sharedSpliceIds"}) {
        const QJsonArray shared = r.array(key);
        for (qsizetype i = 0; i < shared.size(); ++i) {
            if (!shared[i].isString())
                fail(Tr::tr("%1 must be a string.")
                         .arg(indexed(r.context() + QLatin1Char('.') + QLatin1StringView(key), i)));
            n.sharedRefIds.push_back(shared[i].toString());
        }
    }
    ObjectReader pos(r.object("position"), r.context() + QStringLiteral(".position"));
    n.position = QPointF(pos.number("x", 0.0), pos.number("y", 0.0));
    if (const QJsonObject offset = r.object("labelOffset"); !offset.isEmpty()) {
        ObjectReader o(offset, r.context() + QStringLiteral(".labelOffset"));
        n.labelOffset = QPointF(o.number("x", 0.0, true), o.number("y", 0.0, true));
    }
    n.extra = r.extra();
    return n;
}

LayoutSegment readLayoutSegment(ObjectReader r)
{
    LayoutSegment s;
    s.id = r.id();
    s.nodeA = r.id("nodeA");
    s.nodeB = r.id("nodeB");
    s.lengthMm = r.number("lengthMm", 0.0);
    s.label = r.string("label");
    s.sleevingId = r.string("sleevingId");
    s.sleevingCoverage = r.enumValue("sleevingCoverage", kSleevingCoverages, SleevingCoverage::Full);
    s.addOnSleeving = r.boolean("addOnSleeving", false);
    const QJsonArray layers = r.array("protectionLayers");
    for (qsizetype i = 0; i < layers.size(); ++i) {
        const QString context = indexed(r.context() + QStringLiteral(".protectionLayers"), i);
        ObjectReader lr(requireObject(layers[i], context), context);
        ProtectionLayer layer;
        layer.id = lr.id();
        layer.sleevingId = lr.string("sleevingId");
        layer.lengthMm = lr.optionalNumber("lengthMm");
        layer.offsetMm = lr.number("offsetMm", 0.0);
        layer.fromNodeB = lr.boolean("fromNodeB", false);
        layer.underMm = lr.optionalNumber("underMm");
        layer.cutLengthMm = lr.optionalNumber("cutLengthMm");
        layer.cutLengthReason = lr.string("cutLengthReason");
        layer.extra = lr.extra();
        for (const ProtectionLayer &other : s.protectionLayers) {
            if (other.id == layer.id)
                fail(Tr::tr("%1: duplicate protection layer id \"%2\".").arg(r.context(), layer.id));
        }
        s.protectionLayers.push_back(layer);
    }
    if (const QJsonObject bend = r.object("bend"); !bend.isEmpty()) {
        ObjectReader b(bend, r.context() + QStringLiteral(".bend"));
        s.bend = QPointF(b.number("x", 0.0, true), b.number("y", 0.0, true));
    }
    s.extra = r.extra();
    return s;
}

LayoutAccessory readAccessory(ObjectReader r)
{
    LayoutAccessory a;
    a.id = r.id();
    a.kind = r.enumValue("kind", kAccessoryKinds, AccessoryKind::Label);
    a.segmentId = r.id("segmentId");
    a.offsetMm = r.number("offsetMm", 0.0);
    a.text = r.string("text");
    a.partNumber = r.string("partNumber");
    a.coverSleevingId = r.string("coverSleevingId");
    a.coverLengthMm = r.number("coverLengthMm", 0.0);
    a.notes = r.string("notes");
    a.extra = r.extra();
    return a;
}

Note readNote(ObjectReader r, NoteCanvas canvas)
{
    Note n;
    n.id = r.id();
    n.canvas = canvas;
    n.text = r.string("text");
    ObjectReader pos(r.object("position"), r.context() + QStringLiteral(".position"));
    n.position = QPointF(pos.number("x", 0.0), pos.number("y", 0.0));
    if (canvas == NoteCanvas::Schematic) {
        n.sheetId = r.string("sheet");
        if (const QJsonObject frame = r.object("frame"); !frame.isEmpty()) {
            ObjectReader f(frame, r.context() + QStringLiteral(".frame"));
            const QSizeF size(f.number("width", 0.0, true), f.number("height", 0.0, true));
            if (!(size.width() > 0 && size.height() > 0))
                fail(Tr::tr("%1: an outline must be wider and taller than zero.").arg(f.context()));
            n.frameSize = size;
        }
    } else {
        n.flag = r.boolean("flag", false);
        // "connectorIds": the key of 0.1.4's test builds, when notes pointed at connectors only.
        for (const char *key : {"pointsAt", "connectorIds"}) {
            const QJsonArray targets = r.array(key);
            for (qsizetype i = 0; i < targets.size(); ++i) {
                if (!targets[i].isString())
                    fail(Tr::tr("%1 must be a string.").arg(indexed(r.context() + u'.' + QLatin1StringView(key), i)));
                n.targetIds.push_back(targets[i].toString());
            }
        }
    }
    n.extra = r.extra();
    return n;
}

Settings readSettings(ObjectReader r)
{
    Settings s;
    s.packingFactor = r.number("packingFactor", s.packingFactor);
    s.serviceLoopPercent = r.number("serviceLoopPercent", s.serviceLoopPercent);
    const QJsonObject strip = r.object("stripAllowanceMm");
    for (auto it = strip.begin(); it != strip.end(); ++it) {
        const auto type = enumFromString(kEndTypes, it.key());
        if (!type)
            fail(Tr::tr("settings.stripAllowanceMm: unknown end type \"%1\".").arg(it.key()));
        if (!it.value().isDouble())
            fail(Tr::tr("settings.stripAllowanceMm.%1 must be a number.").arg(it.key()));
        s.stripAllowanceMm[*type] = it.value().toDouble();
    }
    // Always written; a file without them means what it did when 5 % was the default (before 0.1.4).
    s.wasteFactorWirePercent = r.number("wasteFactorWirePercent", 5.0);
    s.wasteFactorSleevingPercent = r.number("wasteFactorSleevingPercent", 5.0);
    s.lengthRoundingIncrementMm = r.number("lengthRoundingIncrementMm", s.lengthRoundingIncrementMm);
    s.sleevingDiameterMarginPercent =
        r.number("sleevingDiameterMarginPercent", s.sleevingDiameterMarginPercent);
    s.twistTakeUpPercent = r.number("twistTakeUpPercent", s.twistTakeUpPercent);
    s.maxIdents = int(std::clamp(r.number("maxIdents", s.maxIdents), 1.0, double(kMaxIdentsPerEnd)));
    s.extra = r.extra();
    return s;
}

template<typename T, typename ReadFn>
std::vector<T> readArray(const QJsonArray &array, const QString &base, ReadFn read)
{
    std::vector<T> items;
    items.reserve(size_t(array.size()));
    for (qsizetype i = 0; i < array.size(); ++i) {
        const QString context = indexed(base, i);
        items.push_back(read(ObjectReader(requireObject(array[i], context), context)));
    }
    return items;
}

// ---- integrity ------------------------------------------------------------

template<typename T>
QSet<QString> uniqueIds(const std::vector<T> &items, const QString &what)
{
    QSet<QString> ids;
    for (const T &item : items) {
        if (ids.contains(item.id))
            fail(Tr::tr("Duplicate %1 id \"%2\".").arg(what, item.id));
        ids.insert(item.id);
    }
    return ids;
}

void checkIntegrity(const Harness &h)
{
    std::map<QString, QSet<QString>> pinsByConnector;
    for (const Connector &c : h.connectors) {
        const qsizetype count = qsizetype(c.pins.size());
        if (count < kMinPins || count > kMaxPins)
            fail(Tr::tr("Connector \"%1\" has %2 pins; allowed range is %3-%4.")
                     .arg(c.label)
                     .arg(count)
                     .arg(kMinPins)
                     .arg(kMaxPins));
        if (pinsByConnector.count(c.id))
            fail(Tr::tr("Duplicate connector id \"%1\".").arg(c.id));
        pinsByConnector[c.id] = uniqueIds(c.pins, Tr::tr("pin"));
    }
    const QSet<QString> splices = uniqueIds(h.splices, Tr::tr("splice"));
    const QSet<QString> freeEnds = uniqueIds(h.freeEnds, Tr::tr("free end"));
    for (const FreeEnd &f : h.freeEnds) {
        if (!f.pairedCutId.isEmpty() && (f.pairedCutId == f.id || !freeEnds.contains(f.pairedCutId)))
            fail(Tr::tr("Cut end \"%1\" is paired with missing free end \"%2\".").arg(f.id, f.pairedCutId));
    }
    const QSet<QString> nodes = uniqueIds(h.layoutNodes, Tr::tr("layout node"));
    const QSet<QString> segments = uniqueIds(h.layoutSegments, Tr::tr("layout segment"));
    uniqueIds(h.notes, Tr::tr("note"));
    uniqueIds(h.bomExtras, Tr::tr("BOM row"));
    uniqueIds(h.accessories, Tr::tr("layout accessory"));

    auto checkEnd = [&](const Wire &w, const WireEnd &end) {
        if (const auto *pin = std::get_if<PinRef>(&end)) {
            const auto it = pinsByConnector.find(pin->connectorId);
            if (it == pinsByConnector.end())
                fail(Tr::tr("Wire \"%1\" references missing connector \"%2\".").arg(w.id, pin->connectorId));
            if (!it->second.contains(pin->pinId))
                fail(Tr::tr("Wire \"%1\" references missing pin \"%2\".").arg(w.id, pin->pinId));
        } else if (const auto *splice = std::get_if<SpliceRef>(&end)) {
            if (!splices.contains(splice->spliceId))
                fail(Tr::tr("Wire \"%1\" references missing splice \"%2\".").arg(w.id, splice->spliceId));
        } else if (const auto *free = std::get_if<FreeEndRef>(&end)) {
            if (!freeEnds.contains(free->freeEndId))
                fail(Tr::tr("Wire \"%1\" references missing free end \"%2\".").arg(w.id, free->freeEndId));
        }
    };
    for (const Wire &w : h.wires) {
        checkEnd(w, w.endA);
        checkEnd(w, w.endB);
        for (const QString &segmentId : w.routeSegmentIds) {
            if (!segments.contains(segmentId))
                fail(Tr::tr("Wire \"%1\" routes through missing segment \"%2\".").arg(w.id, segmentId));
        }
    }
    QSet<QString> referenced;
    for (const LayoutNode &n : h.layoutNodes) {
        if (!n.sharedRefIds.empty()
            && (n.type == LayoutNodeType::Connector || n.type == LayoutNodeType::Branch || n.refId.isEmpty()))
            fail(Tr::tr("Layout node \"%1\" shares its point but holds no splice or free end itself.").arg(n.id));
        for (const QString &id : n.sharedRefIds) {
            if (!splices.contains(id) && !freeEnds.contains(id))
                fail(Tr::tr("Layout node \"%1\" references missing item \"%2\".").arg(n.id, id));
            if (referenced.contains(id))
                fail(Tr::tr("More than one layout node references \"%1\".").arg(id));
            referenced.insert(id);
        }
        if (n.refId.isEmpty())
            continue;
        bool ok = false;
        switch (n.type) {
        case LayoutNodeType::Connector:
            ok = pinsByConnector.count(n.refId) > 0;
            break;
        case LayoutNodeType::Splice:
            ok = splices.contains(n.refId);
            break;
        case LayoutNodeType::FlyingLead:
        case LayoutNodeType::Eyelet:
            ok = freeEnds.contains(n.refId);
            break;
        case LayoutNodeType::Branch:
            break;
        }
        if (!ok)
            fail(Tr::tr("Layout node \"%1\" references missing item \"%2\".").arg(n.id, n.refId));
        if (referenced.contains(n.refId))
            fail(Tr::tr("More than one layout node references \"%1\".").arg(n.refId));
        referenced.insert(n.refId);
    }
    for (const LayoutSegment &s : h.layoutSegments) {
        if (!nodes.contains(s.nodeA) || !nodes.contains(s.nodeB))
            fail(Tr::tr("Layout segment \"%1\" references a missing node.").arg(s.id));
        if (s.nodeA == s.nodeB)
            fail(Tr::tr("Layout segment \"%1\" starts and ends at the same node.").arg(s.id));
        if (s.lengthMm < 0)
            fail(Tr::tr("Layout segment \"%1\" has a negative length.").arg(s.id));
    }
    const QSet<QString> wires = uniqueIds(h.wires, Tr::tr("wire"));
    uniqueIds(h.cables, Tr::tr("cable"));
    QSet<QString> shields; // a shield wire belongs to one cable only, and is no conductor
    QSet<QString> conductors;
    for (const Cable &c : h.cables) {
        if (c.wireIds.empty() || (c.wireIds.size() < 2 && !c.coax && !c.shielded()))
            fail(Tr::tr("Cable \"%1\" has fewer than two wires.").arg(c.id));
        if (c.coax && (c.wireIds.size() != 1 || c.source != CableSource::Bought || c.twisted))
            fail(Tr::tr("Coax \"%1\" must be a bought cable with one wire, not twisted.").arg(c.id));
        QSet<QString> seen;
        for (const QString &id : c.wireIds) {
            if (!wires.contains(id))
                fail(Tr::tr("Cable \"%1\" references missing wire \"%2\".").arg(c.id, id));
            if (seen.contains(id))
                fail(Tr::tr("Cable \"%1\" lists wire \"%2\" more than once.").arg(c.id, id));
            seen.insert(id);
            conductors.insert(id);
        }
        if (c.shielded()) {
            if (!wires.contains(c.shieldWireId))
                fail(Tr::tr("Cable \"%1\" references missing shield wire \"%2\".").arg(c.id, c.shieldWireId));
            if (shields.contains(c.shieldWireId))
                fail(Tr::tr("Wire \"%1\" is the shield of more than one cable.").arg(c.shieldWireId));
            shields.insert(c.shieldWireId);
        }
        if ((c.layLengthMm && *c.layLengthMm <= 0) || (c.jacketOdMm && *c.jacketOdMm <= 0)
            || (c.impedanceOhm && *c.impedanceOhm <= 0))
            fail(Tr::tr("Cable \"%1\" has a length, diameter or impedance that is not positive.").arg(c.id));
    }
    for (const QString &id : std::as_const(shields)) {
        if (conductors.contains(id))
            fail(Tr::tr("Wire \"%1\" is both a shield and a cable conductor.").arg(id));
    }
    for (const LayoutAccessory &a : h.accessories) {
        if (!segments.contains(a.segmentId))
            fail(Tr::tr("Layout accessory \"%1\" is on a missing segment.").arg(a.id));
        if (a.offsetMm < 0 || a.coverLengthMm < 0)
            fail(Tr::tr("Layout accessory \"%1\" has a negative length.").arg(a.id));
    }
}

// ---- writing --------------------------------------------------------------

QJsonObject writePin(const Pin &p)
{
    QJsonObject o = p.extra;
    o[u"id"] = p.id;
    o[u"label"] = p.label;
    o[u"circuitText"] = p.circuitText;
    o[u"terminalPartNumber"] = p.terminalPartNumber;
    o[u"sealPartNumber"] = p.sealPartNumber;
    o[u"isCavityPlug"] = p.isCavityPlug;
    o[u"plugPartNumber"] = p.plugPartNumber;
    if (p.contact == PinContact::Separate)
        o.remove(u"contact");
    else
        o[u"contact"] = enumToString(kPinContacts, p.contact);
    o.remove(u"line");
    if (!p.line.isEmpty())
        o[u"line"] = p.line;
    o.remove(u"sameContact");
    if (p.sameContact)
        o[u"sameContact"] = true;
    o[u"notes"] = p.notes;
    o.remove(u"makerColor");
    if (!p.makerColor.isEmpty())
        o[u"makerColor"] = p.makerColor;
    return o;
}

QJsonObject writeConnector(const Connector &c, const std::vector<Connector> &all)
{
    QJsonObject o = c.extra;
    o[u"id"] = c.id;
    o[u"label"] = c.label;
    o[u"partNumber"] = c.partNumber;
    o[u"manufacturer"] = c.manufacturer;
    o[u"description"] = c.description;
    o[u"gender"] = enumToString(kGenders, c.gender);
    o[u"notes"] = c.notes;
    o[u"backshellPartNumber"] = c.backshellPartNumber;
    o[u"strainReliefPartNumber"] = c.strainReliefPartNumber;
    if (!c.bootPartNumber.isEmpty())
        o[u"bootPartNumber"] = c.bootPartNumber;
    else
        o.remove(u"bootPartNumber");
    if (c.factory)
        o[u"factory"] = true;
    else
        o.remove(u"factory");
    if (c.schematicPinSide != PinSide::Both)
        o[u"schematicPinSide"] = enumToString(kPinSides, c.schematicPinSide);
    else
        o.remove(u"schematicPinSide");
    if (c.schematicReverseRows)
        o[u"schematicReverseRows"] = true;
    else
        o.remove(u"schematicReverseRows");
    o.remove(u"printedPins");
    if (c.printedPins != PrintedPins::Used)
        o[u"printedPins"] = enumToString(kPrintedPins, c.printedPins);
    o.remove(u"printPinIds");
    if (!c.printPinIds.isEmpty())
        o[u"printPinIds"] = QJsonArray::fromStringList(c.printPinIds);
    o.remove(u"pinoutLocked");
    if (c.pinoutLocked)
        o[u"pinoutLocked"] = true;
    writePremadeTag(o, c.premade);
    // The bytes once, however many connectors have the picture.
    o.remove(u"picture");
    o.remove(u"pictureOf");
    if (!c.picture.isEmpty()) {
        const auto first = std::find_if(all.begin(), all.end(), [&](const Connector &x) { return x.picture == c.picture; });
        if (first == all.end() || first->id == c.id)
            o[u"picture"] = QString::fromLatin1(c.picture.toBase64());
        else
            o[u"pictureOf"] = first->id;
    }
    QJsonArray pins;
    for (const Pin &p : c.pins)
        pins.append(writePin(p));
    o[u"pins"] = pins;
    return o;
}

QJsonObject writeWireEnd(const WireEnd &end)
{
    QJsonObject o;
    if (const auto *pin = std::get_if<PinRef>(&end)) {
        o[u"type"] = QStringLiteral("pin");
        o[u"connectorId"] = pin->connectorId;
        o[u"pinId"] = pin->pinId;
    } else if (const auto *splice = std::get_if<SpliceRef>(&end)) {
        o[u"type"] = QStringLiteral("splice");
        o[u"spliceId"] = splice->spliceId;
    } else {
        o[u"type"] = QStringLiteral("free");
        o[u"freeEndId"] = std::get<FreeEndRef>(end).freeEndId;
    }
    return o;
}

QJsonObject writeWire(const Wire &w)
{
    QJsonObject o = w.extra;
    o[u"id"] = w.id;
    o[u"name"] = w.name;
    o[u"circuitId"] = w.circuitId;
    o[u"endA"] = writeWireEnd(w.endA);
    o[u"endB"] = writeWireEnd(w.endB);
    o[u"baseColor"] = w.baseColor;
    o[u"stripeColor"] = w.stripeColor;
    o[u"gauge"] = QJsonObject{{u"value"_s, w.gauge.value},
                              {u"system"_s, enumToString(kGaugeSystems, w.gauge.system)}};
    o[u"wireTypeId"] = w.wireTypeId;
    o.remove(u"conductorKind");
    if (w.trimToMm)
        o[u"trimToMm"] = *w.trimToMm;
    else
        o.remove(u"trimToMm");
    if (w.lengthOverrideMm)
        o[u"lengthOverrideMm"] = *w.lengthOverrideMm;
    else
        o.remove(u"lengthOverrideMm");
    if (w.factory)
        o[u"factory"] = true;
    else
        o.remove(u"factory");
    if (w.schematicRouteStyle != SchematicRouteStyle::Square)
        o[u"schematicRouteStyle"] = enumToString(kRouteStyles, w.schematicRouteStyle);
    else
        o.remove(u"schematicRouteStyle");
    for (auto [key, lead] : {std::pair{u"leadA"_s, w.leadA}, std::pair{u"leadB"_s, w.leadB}}) {
        if (lead == WireLead::Auto)
            o.remove(key);
        else
            o[key] = enumToString(kWireLeads, lead);
    }
    if (w.identA.isEmpty())
        o.remove(u"identA");
    else
        o[u"identA"] = w.identA;
    if (w.identB)
        o[u"identB"] = *w.identB;
    else
        o.remove(u"identB");
    writePremadeTag(o, w.premade);
    QJsonObject crimped;
    if (w.crimpA)
        crimped[u"A"] = *w.crimpA;
    if (w.crimpB)
        crimped[u"B"] = *w.crimpB;
    if (crimped.isEmpty())
        o.remove(u"crimpedEnds");
    else
        o[u"crimpedEnds"] = crimped;
    QJsonArray route;
    for (const QString &id : w.routeSegmentIds)
        route.append(id);
    o[u"routeSegmentIds"] = route;
    return o;
}

// Written only when there is one.
void writeSymbol(QJsonObject &o, SchematicSymbol symbol)
{
    if (symbol == SchematicSymbol::None)
        o.remove(u"symbol");
    else
        o[u"symbol"] = enumToString(kSchematicSymbols, symbol);
}

QJsonObject writeCable(const Cable &c)
{
    QJsonObject o = c.extra;
    o[u"id"] = c.id;
    o[u"label"] = c.label;
    QJsonArray wires;
    for (const QString &id : c.wireIds)
        wires.append(id);
    o[u"wireIds"] = wires;
    o[u"twisted"] = c.twisted;
    for (auto [key, value] : {std::pair{u"layLengthMm"_s, c.layLengthMm}, std::pair{u"jacketOdMm"_s, c.jacketOdMm}}) {
        if (value)
            o[key] = *value;
        else
            o.remove(key);
    }
    o[u"shieldWireId"] = c.shieldWireId;
    o[u"source"] = enumToString(kCableSources, c.source);
    o[u"partNumber"] = c.partNumber;
    o[u"shieldPartNumber"] = c.shieldPartNumber;
    o.remove(u"coax");
    if (c.coax)
        o[u"coax"] = true;
    o.remove(u"impedanceOhm");
    if (c.impedanceOhm)
        o[u"impedanceOhm"] = *c.impedanceOhm;
    o[u"notes"] = c.notes;
    return o;
}

QJsonObject writeSplice(const Splice &s)
{
    QJsonObject o = s.extra;
    o[u"id"] = s.id;
    o[u"label"] = s.label;
    o[u"partNumber"] = s.partNumber;
    writeSymbol(o, s.symbol);
    writeConnectionPoints(o, s.points);
    for (const auto &[key, value] : {std::pair{u"bodyDiameterMm"_s, s.bodyDiameterMm},
                                     std::pair{u"bodyLengthMm"_s, s.bodyLengthMm}}) {
        if (value)
            o[key] = *value;
        else
            o.remove(key);
    }
    o.remove(u"buildUp");
    if (s.buildUp)
        o[u"buildUp"] = true;
    if (s.covering.kind == SpliceCoveringKind::None) {
        o.remove(u"covering");
    } else {
        QJsonObject c{{u"kind"_s, enumToString(kCoveringKinds, s.covering.kind)}, {u"lengthMm"_s, s.covering.lengthMm}};
        if (!s.covering.sleevingId.isEmpty())
            c[u"sleevingId"] = s.covering.sleevingId;
        if (!s.covering.text.isEmpty())
            c[u"text"] = s.covering.text;
        if (s.covering.autoPick != ShrinkPick::Either)
            c[u"autoPick"] = enumToString(kShrinkPicks, s.covering.autoPick);
        o[u"covering"] = c;
    }
    return o;
}

QJsonObject writeFreeEnd(const FreeEnd &f)
{
    QJsonObject o = f.extra;
    o[u"id"] = f.id;
    o[u"kind"] = enumToString(kFreeEndKinds, f.kind);
    o[u"label"] = f.label;
    o[u"terminalPartNumber"] = f.terminalPartNumber;
    writeSymbol(o, f.symbol);
    if (!f.pairedCutId.isEmpty())
        o[u"pairedCutId"] = f.pairedCutId;
    writeConnectionPoints(o, f.points);
    return o;
}

QJsonObject writeLayoutNode(const LayoutNode &n)
{
    QJsonObject o = n.extra;
    o[u"id"] = n.id;
    o[u"type"] = enumToString(kLayoutNodeTypes, n.type);
    o[u"refId"] = n.refId;
    if (!n.sharedRefIds.empty()) {
        QJsonArray shared;
        for (const QString &id : n.sharedRefIds)
            shared.append(id);
        o[u"sharedRefIds"] = shared;
    }
    o[u"position"] = QJsonObject{{u"x"_s, n.position.x()}, {u"y"_s, n.position.y()}};
    if (n.labelOffset)
        o[u"labelOffset"] = QJsonObject{{u"x"_s, n.labelOffset->x()}, {u"y"_s, n.labelOffset->y()}};
    return o;
}

QJsonObject writeAccessory(const LayoutAccessory &a)
{
    QJsonObject o = a.extra;
    o[u"id"] = a.id;
    o[u"kind"] = enumToString(kAccessoryKinds, a.kind);
    o[u"segmentId"] = a.segmentId;
    o[u"offsetMm"] = a.offsetMm;
    o[u"text"] = a.text;
    o[u"partNumber"] = a.partNumber;
    o[u"coverSleevingId"] = a.coverSleevingId;
    o[u"coverLengthMm"] = a.coverLengthMm;
    o[u"notes"] = a.notes;
    return o;
}

QJsonObject writeLayoutSegment(const LayoutSegment &s)
{
    QJsonObject o = s.extra;
    o[u"id"] = s.id;
    o[u"nodeA"] = s.nodeA;
    o[u"nodeB"] = s.nodeB;
    o[u"lengthMm"] = s.lengthMm;
    o[u"label"] = s.label;
    o[u"sleevingId"] = s.sleevingId;
    o[u"sleevingCoverage"] = enumToString(kSleevingCoverages, s.sleevingCoverage);
    if (s.addOnSleeving)
        o[u"addOnSleeving"] = true;
    if (s.bend)
        o[u"bend"] = QJsonObject{{u"x"_s, s.bend->x()}, {u"y"_s, s.bend->y()}};
    if (!s.protectionLayers.empty()) {
        QJsonArray layers;
        for (const ProtectionLayer &layer : s.protectionLayers) {
            QJsonObject l = layer.extra;
            l[u"id"] = layer.id;
            l[u"sleevingId"] = layer.sleevingId;
            if (layer.lengthMm)
                l[u"lengthMm"] = *layer.lengthMm;
            if (layer.offsetMm != 0)
                l[u"offsetMm"] = layer.offsetMm;
            if (layer.fromNodeB)
                l[u"fromNodeB"] = true;
            if (layer.underMm)
                l[u"underMm"] = *layer.underMm;
            if (layer.cutLengthMm)
                l[u"cutLengthMm"] = *layer.cutLengthMm;
            if (!layer.cutLengthReason.isEmpty())
                l[u"cutLengthReason"] = layer.cutLengthReason;
            layers.append(l);
        }
        o[u"protectionLayers"] = layers;
    } else {
        o.remove(u"protectionLayers");
    }
    return o;
}

QJsonObject writeNote(const Note &n)
{
    QJsonObject o = n.extra;
    o[u"id"] = n.id;
    o[u"text"] = n.text;
    o[u"position"] = QJsonObject{{u"x"_s, n.position.x()}, {u"y"_s, n.position.y()}};
    if (!n.sheetId.isEmpty())
        o[u"sheet"] = n.sheetId;
    if (n.frameSize)
        o[u"frame"] = QJsonObject{{u"width"_s, n.frameSize->width()}, {u"height"_s, n.frameSize->height()}};
    else
        o.remove(u"frame");
    if (n.flag && n.canvas == NoteCanvas::Layout)
        o[u"flag"] = true;
    else
        o.remove(u"flag");
    if (n.flag && n.canvas == NoteCanvas::Layout && !n.targetIds.empty())
        o[u"pointsAt"] = QJsonArray::fromStringList(QStringList(n.targetIds.begin(), n.targetIds.end()));
    else
        o.remove(u"pointsAt");
    return o;
}

QJsonObject writeSettings(const Settings &s)
{
    QJsonObject o = s.extra;
    o[u"packingFactor"] = s.packingFactor;
    o[u"serviceLoopPercent"] = s.serviceLoopPercent;
    QJsonObject strip;
    for (const auto &[type, mm] : s.stripAllowanceMm)
        strip[enumToString(kEndTypes, type)] = mm;
    o[u"stripAllowanceMm"] = strip;
    o[u"wasteFactorWirePercent"] = s.wasteFactorWirePercent;
    o[u"wasteFactorSleevingPercent"] = s.wasteFactorSleevingPercent;
    o[u"lengthRoundingIncrementMm"] = s.lengthRoundingIncrementMm;
    o[u"sleevingDiameterMarginPercent"] = s.sleevingDiameterMarginPercent;
    o[u"twistTakeUpPercent"] = s.twistTakeUpPercent;
    o[u"maxIdents"] = s.maxIdents;
    return o;
}

QJsonObject writeSchematic(const Schematic &schematic, const QJsonArray &notes)
{
    QJsonObject o = schematic.extra;
    QJsonObject placements;
    for (const auto &[key, p] : schematic.placements) {
        QJsonObject po = p.extra;
        po[u"x"] = p.position.x();
        po[u"y"] = p.position.y();
        po[u"collapsed"] = p.collapsed;
        po[u"maxVisibleRows"] = p.maxVisibleRows;
        if (!p.sheetId.isEmpty())
            po[u"sheet"] = p.sheetId;
        if (!p.alsoOn.empty()) {
            QJsonObject also;
            for (const auto &[sheet, pos] : p.alsoOn)
                also[sheet] = QJsonObject{{u"x"_s, pos.x()}, {u"y"_s, pos.y()}};
            po[u"alsoOn"] = also;
        }
        if (!p.shownPins.empty()) {
            QJsonObject shown;
            for (const auto &[sheet, pins] : p.shownPins)
                shown[sheet] = QJsonArray::fromStringList(pins);
            po[u"shownPins"] = shown;
        }
        placements[key] = po;
    }
    o[u"placements"] = placements;
    QJsonArray sheets;
    for (const SchematicSheet &sheet : schematic.sheets) {
        QJsonObject so = sheet.extra;
        so[u"id"] = sheet.id;
        so[u"name"] = sheet.name;
        sheets.append(so);
    }
    o[u"sheets"] = sheets;
    o[u"notes"] = notes;
    return o;
}

Schematic readSchematic(ObjectReader r)
{
    Schematic schematic;
    const QJsonObject placements = r.object("placements");
    for (auto it = placements.begin(); it != placements.end(); ++it) {
        const QString context = QStringLiteral("schematic.placements.%1").arg(it.key());
        ObjectReader pr(requireObject(it.value(), context), context);
        SchematicPlacement p;
        p.position = QPointF(pr.number("x", 0.0), pr.number("y", 0.0));
        p.collapsed = pr.boolean("collapsed", false);
        p.maxVisibleRows = int(pr.number("maxVisibleRows", 0));
        if (p.maxVisibleRows < 0)
            fail(Tr::tr("%1: \"maxVisibleRows\" must not be negative.").arg(context));
        p.sheetId = pr.string("sheet");
        const QJsonObject also = pr.object("alsoOn");
        for (auto a = also.begin(); a != also.end(); ++a) {
            const QString alsoContext = context + QStringLiteral(".alsoOn.") + a.key();
            ObjectReader ar(requireObject(a.value(), alsoContext), alsoContext);
            p.alsoOn[a.key()] = QPointF(ar.number("x", 0.0), ar.number("y", 0.0));
        }
        const QJsonObject shown = pr.object("shownPins");
        for (auto s = shown.begin(); s != shown.end(); ++s) {
            const QString shownContext = context + QStringLiteral(".shownPins.") + s.key();
            if (!s.value().isArray())
                fail(Tr::tr("%1 must be a list of pin ids.").arg(shownContext));
            QStringList pins;
            for (const QJsonValue &pin : s.value().toArray()) {
                if (!pin.isString())
                    fail(Tr::tr("%1 must be a list of pin ids.").arg(shownContext));
                pins << pin.toString();
            }
            p.shownPins[s.key()] = pins;
        }
        p.extra = pr.extra();
        schematic.placements[it.key()] = p;
    }
    std::vector<SchematicSheet> sheets =
        readArray<SchematicSheet>(r.array("sheets"), QStringLiteral("schematic.sheets"), [](ObjectReader sr) {
            SchematicSheet sheet;
            sheet.id = sr.id();
            sheet.name = sr.string("name");
            sheet.extra = sr.extra();
            return sheet;
        });
    if (!sheets.empty()) {
        uniqueIds(sheets, Tr::tr("sheet"));
        schematic.sheets = std::move(sheets);
    }
    schematic.extra = r.extra();
    return schematic;
}

Gauge readGauge(ObjectReader r)
{
    Gauge g;
    g.value = r.number("value", 0.0);
    g.system = r.enumValue("system", kGaugeSystems, GaugeSystem::Awg);
    return g;
}

QJsonObject writeGauge(const Gauge &g)
{
    return QJsonObject{{u"value"_s, g.value}, {u"system"_s, enumToString(kGaugeSystems, g.system)}};
}

constexpr std::pair<PriceKind, const char *> kPriceKinds[] = {{PriceKind::Part, "part"},
                                                             {PriceKind::Wire, "wire"},
                                                             {PriceKind::Cable, "cable"},
                                                             {PriceKind::Sleeving, "sleeving"},
                                                             {PriceKind::Item, "item"}};

Library readLibrary(ObjectReader r)
{
    Library library;
    const QJsonArray types = r.array("wireTypes");
    for (qsizetype i = 0; i < types.size(); ++i) {
        const QString context = indexed(QStringLiteral("library.wireTypes"), i);
        ObjectReader typeReader(requireObject(types[i], context), context);
        WireType t;
        t.id = typeReader.id();
        t.name = typeReader.string("name");
        t.approximate = typeReader.boolean("approximate", false);
        const QJsonArray ods = typeReader.array("outerDiameters");
        for (qsizetype j = 0; j < ods.size(); ++j) {
            const QString odContext = indexed(context + QStringLiteral(".outerDiameters"), j);
            ObjectReader odr(requireObject(ods[j], odContext), odContext);
            WireOuterDiameter od;
            od.gauge = readGauge(ObjectReader(odr.object("gauge", true), odContext + QStringLiteral(".gauge")));
            od.odMm = odr.number("odMm", 0.0, true);
            if (od.odMm <= 0)
                fail(Tr::tr("%1: \"odMm\" must be positive.")
                         .arg(odContext));
            t.outerDiameters.push_back(od);
        }
        t.extra = typeReader.extra();
        if (library.wireType(t.id))
            fail(Tr::tr("Duplicate wire type id \"%1\".").arg(t.id));
        library.wireTypes.push_back(t);
    }
    auto strings = [](ObjectReader &reader, const char *key) {
        QStringList list;
        const QJsonArray values = reader.array(key);
        for (qsizetype i = 0; i < values.size(); ++i) {
            if (!values[i].isString())
                fail(Tr::tr("%1 must be a string.")
                         .arg(indexed(reader.context() + u'.' + QLatin1StringView(key), i)));
            list << values[i].toString();
        }
        return list;
    };
    auto optionalGauge = [](ObjectReader &reader, const char *key) -> std::optional<Gauge> {
        const QJsonObject o = reader.object(key);
        if (o.isEmpty())
            return std::nullopt;
        return readGauge(ObjectReader(o, reader.context() + u'.' + QLatin1StringView(key)));
    };
    const QJsonArray connectorParts = r.array("connectorParts");
    for (qsizetype i = 0; i < connectorParts.size(); ++i) {
        const QString context = indexed(QStringLiteral("library.connectorParts"), i);
        ObjectReader pr(requireObject(connectorParts[i], context), context);
        ConnectorPart p;
        p.partNumber = pr.id("partNumber").trimmed();
        p.manufacturer = pr.string("manufacturer");
        p.family = pr.string("family");
        p.description = pr.string("description");
        p.gender = pr.enumValue("gender", kGenders, Gender::None);
        p.cavityLabels = strings(pr, "cavityLabels");
        p.cavitySizes = strings(pr, "cavitySizes");
        if (p.cavitySizes.size() > p.cavityLabels.size())
            p.cavitySizes.resize(p.cavityLabels.size()); // sizes for cavities it lacks mean nothing
        p.terminals = strings(pr, "terminals");
        p.seals = strings(pr, "seals");
        p.plugs = strings(pr, "plugs");
        p.impedanceOhm = pr.optionalNumber("impedanceOhm");
        p.coaxCables = strings(pr, "coaxCables");
        const QJsonArray accessories = pr.array("accessories");
        for (qsizetype a = 0; a < accessories.size(); ++a) {
            const QString accessoryContext = indexed(context + QStringLiteral(".accessories"), a);
            ObjectReader ar(requireObject(accessories[a], accessoryContext), accessoryContext);
            HousingAccessory accessory;
            accessory.name = ar.string("name");
            accessory.partNumber = ar.string("partNumber").trimmed();
            accessory.quantity = std::max(1, int(ar.number("quantity", 1)));
            p.accessories.push_back(accessory);
        }
        p.viewImage = QByteArray::fromBase64(pr.string("viewImage").toLatin1());
        const double viewScale = pr.number("viewImageScale", p.viewImageScale);
        if (!(viewScale > 0))
            fail(Tr::tr("Connector part \"%1\" has a picture scale that is not positive.").arg(p.partNumber));
        p.viewImageScale = int(std::clamp(viewScale, 1.0, 10000.0));
        p.layoutImage = QByteArray::fromBase64(pr.string("layoutImage").toLatin1());
        p.layoutImageSize = pr.number("layoutImageSize", p.layoutImageSize);
        if (!(p.layoutImageSize > 0))
            fail(Tr::tr("Connector part \"%1\" has a layout picture size that is not positive.").arg(p.partNumber));
        p.layoutImageWires = pr.enumValue("layoutImageWires", kPictureSides, PictureSide::Bottom);
        p.approximate = pr.boolean("approximate", false);
        p.extra = pr.extra();
        if (library.connectorPart(p.partNumber))
            fail(Tr::tr("Duplicate connector part number \"%1\".").arg(p.partNumber));
        library.connectorParts.push_back(p);
    }
    const QJsonArray pinParts = r.array("pinParts");
    for (qsizetype i = 0; i < pinParts.size(); ++i) {
        const QString context = indexed(QStringLiteral("library.pinParts"), i);
        ObjectReader pr(requireObject(pinParts[i], context), context);
        PinPart p;
        p.kind = pr.enumValue("kind", kPinPartKinds, PinPartKind::Terminal);
        p.partNumber = pr.id("partNumber").trimmed();
        p.manufacturer = pr.string("manufacturer");
        p.description = pr.string("description");
        p.wireMin = optionalGauge(pr, "wireMin");
        p.wireMax = optionalGauge(pr, "wireMax");
        p.wireMinMm2 = pr.optionalNumber("wireMinMm2");
        p.wireMaxMm2 = pr.optionalNumber("wireMaxMm2");
        p.insulationMinMm = pr.optionalNumber("insulationMinMm");
        p.insulationMaxMm = pr.optionalNumber("insulationMaxMm");
        p.contactSize = pr.string("contactSize").trimmed();
        p.lines = strings(pr, "lines");
        if (pr.has("tools")) {
            ObjectReader tools(pr.object("tools"), context + QStringLiteral(".tools"));
            p.tools = {tools.string("crimper"), tools.string("locator"), tools.string("extraction"),
                       tools.string("insertion")};
        }
        p.approximate = pr.boolean("approximate", false);
        p.extra = pr.extra();
        if (library.pinPart(p.kind, p.partNumber))
            fail(Tr::tr("Duplicate %1 part number \"%2\".")
                     .arg(enumToString(kPinPartKinds, p.kind), p.partNumber));
        library.pinParts.push_back(p);
    }
    const QJsonArray bootParts = r.array("bootParts");
    for (qsizetype i = 0; i < bootParts.size(); ++i) {
        const QString context = indexed(QStringLiteral("library.bootParts"), i);
        ObjectReader br(requireObject(bootParts[i], context), context);
        BootPart p;
        p.partNumber = br.id("partNumber").trimmed();
        p.manufacturer = br.string("manufacturer");
        p.family = br.string("family");
        p.description = br.string("description");
        p.kind = br.enumValue("kind", kBootKinds, BootKind::Straight);
        p.material = br.string("material");
        p.adhesive = br.string("adhesive");
        const QJsonArray openings = br.array("openings");
        for (qsizetype j = 0; j < openings.size(); ++j) {
            const QString openingContext = indexed(context + QStringLiteral(".openings"), j);
            ObjectReader orr(requireObject(openings[j], openingContext), openingContext);
            p.openings.push_back(BootOpening{orr.string("label"), orr.optionalNumber("expandedMm"),
                                             orr.optionalNumber("recoveredMm")});
        }
        p.connectors = strings(br, "connectors");
        p.approximate = br.boolean("approximate", false);
        p.extra = br.extra();
        if (library.bootPart(p.partNumber))
            fail(Tr::tr("Duplicate boot part number \"%1\".").arg(p.partNumber));
        library.bootParts.push_back(p);
    }
    const QJsonArray identParts = r.array("identParts");
    for (qsizetype i = 0; i < identParts.size(); ++i) {
        const QString context = indexed(QStringLiteral("library.identParts"), i);
        ObjectReader ir(requireObject(identParts[i], context), context);
        IdentPart p;
        p.partNumber = ir.id("partNumber").trimmed();
        p.manufacturer = ir.string("manufacturer");
        p.family = ir.string("family");
        p.description = ir.string("description");
        const double digit = ir.number("digit", 0, true);
        if (digit < 0 || digit > 9 || digit != std::floor(digit))
            fail(Tr::tr("%1.digit must be 0 to 9.").arg(context));
        p.digit = int(digit);
        p.color = ir.string("color");
        p.size = ir.string("size");
        p.wireMinMm = ir.optionalNumber("wireMinMm");
        p.wireMaxMm = ir.optionalNumber("wireMaxMm");
        p.approximate = ir.boolean("approximate", false);
        p.extra = ir.extra();
        if (library.identPart(p.digit, p.partNumber))
            fail(Tr::tr("Duplicate ident marker part number \"%1\" for digit %2.").arg(p.partNumber).arg(p.digit));
        library.identParts.push_back(p);
    }
    const QJsonArray coaxParts = r.array("coaxParts");
    for (qsizetype i = 0; i < coaxParts.size(); ++i) {
        const QString context = indexed(QStringLiteral("library.coaxParts"), i);
        ObjectReader cr(requireObject(coaxParts[i], context), context);
        CoaxPart p;
        p.partNumber = cr.id("partNumber").trimmed();
        p.manufacturer = cr.string("manufacturer");
        p.description = cr.string("description");
        p.impedanceOhm = cr.optionalNumber("impedanceOhm");
        p.outerDiameterMm = cr.optionalNumber("outerDiameterMm");
        p.centerGauge = optionalGauge(cr, "centerGauge");
        p.approximate = cr.boolean("approximate", false);
        p.extra = cr.extra();
        if (library.coaxPart(p.partNumber))
            fail(Tr::tr("Duplicate coax part number \"%1\".").arg(p.partNumber));
        library.coaxParts.push_back(p);
    }
    const QJsonArray spliceParts = r.array("spliceParts");
    for (qsizetype i = 0; i < spliceParts.size(); ++i) {
        const QString context = indexed(QStringLiteral("library.spliceParts"), i);
        ObjectReader sr(requireObject(spliceParts[i], context), context);
        SplicePart p;
        p.partNumber = sr.id("partNumber").trimmed();
        p.manufacturer = sr.string("manufacturer");
        p.description = sr.string("description");
        p.style = sr.enumValue("style", kSpliceStyles, SpliceStyle::Butt);
        p.wireMin = optionalGauge(sr, "wireMin");
        p.wireMax = optionalGauge(sr, "wireMax");
        p.wireMinMm2 = sr.optionalNumber("wireMinMm2");
        p.wireMaxMm2 = sr.optionalNumber("wireMaxMm2");
        p.outerDiameterMm = sr.optionalNumber("outerDiameterMm");
        p.lengthMm = sr.optionalNumber("lengthMm");
        p.crimper = sr.string("crimper");
        p.approximate = sr.boolean("approximate", false);
        p.extra = sr.extra();
        if (library.splicePart(p.partNumber))
            fail(Tr::tr("Duplicate splice part number \"%1\".").arg(p.partNumber));
        library.spliceParts.push_back(p);
    }
    const QJsonArray sleevings = r.array("sleevings");
    for (qsizetype i = 0; i < sleevings.size(); ++i) {
        const QString context = indexed(QStringLiteral("library.sleevings"), i);
        ObjectReader sr(requireObject(sleevings[i], context), context);
        Sleeving s;
        s.id = sr.id();
        s.family = sr.string("family");
        s.kind = sr.enumValue("kind", kSleevingKinds, SleevingKind::Other);
        // Non-expanding braid is "braided" with "expands": false, so older versions (which
        // do not know the kind) still read it, as braid.
        if (!sr.boolean("expands", true) && s.kind == SleevingKind::Braided)
            s.kind = SleevingKind::NonExpandingBraid;
        s.sizeLabel = sr.string("sizeLabel");
        s.innerDiameterMm = sr.number("innerDiameterMm", 0.0, true);
        s.recoveredDiameterMm = sr.optionalNumber("recoveredDiameterMm");
        s.approximate = sr.boolean("approximate", false);
        s.adhesiveLined = sr.boolean("adhesiveLined", false);
        s.extra = sr.extra();
        if (library.sleeving(s.id))
            fail(Tr::tr("Duplicate sleeving id \"%1\".").arg(s.id));
        library.sleevings.push_back(s);
    }
    const QJsonArray prices = r.array("prices");
    for (qsizetype i = 0; i < prices.size(); ++i) {
        const QString context = indexed(QStringLiteral("library.prices"), i);
        ObjectReader pr(requireObject(prices[i], context), context);
        PartPrice p;
        const QString kind = pr.string("for");
        const auto known = std::find_if(std::begin(kPriceKinds), std::end(kPriceKinds),
                                        [&](const auto &entry) { return kind == QLatin1StringView(entry.second); });
        p.key = pr.string("key");
        p.price = pr.number("price", 0.0, true);
        p.minQuantity = std::max(1, int(pr.number("minQuantity", 1)));
        p.date = pr.string("date");
        if (known == std::end(kPriceKinds) || p.key.isEmpty() || p.price < 0)
            continue; // a kind from a newer version, or nothing to look it up by
        p.kind = known->first;
        library.setPrice(p);
    }
    return library;
}

QJsonObject writeLibrary(const Library &library)
{
    QJsonArray types;
    for (const WireType &t : library.wireTypes) {
        QJsonObject o = t.extra;
        o[u"id"] = t.id;
        o[u"name"] = t.name;
        o[u"approximate"] = t.approximate;
        QJsonArray ods;
        for (const WireOuterDiameter &od : t.outerDiameters)
            ods.append(QJsonObject{{u"gauge"_s, writeGauge(od.gauge)}, {u"odMm"_s, od.odMm}});
        o[u"outerDiameters"] = ods;
        types.append(o);
    }
    QJsonArray sleevings;
    for (const Sleeving &s : library.sleevings) {
        QJsonObject o = s.extra;
        o[u"id"] = s.id;
        o[u"family"] = s.family;
        if (s.kind == SleevingKind::NonExpandingBraid) {
            o[u"kind"] = enumToString(kSleevingKinds, SleevingKind::Braided);
            o[u"expands"] = false;
        } else {
            o[u"kind"] = enumToString(kSleevingKinds, s.kind);
            o.remove(u"expands");
        }
        o[u"sizeLabel"] = s.sizeLabel;
        o[u"innerDiameterMm"] = s.innerDiameterMm;
        o[u"approximate"] = s.approximate;
        if (s.recoveredDiameterMm)
            o[u"recoveredDiameterMm"] = *s.recoveredDiameterMm;
        else
            o.remove(u"recoveredDiameterMm");
        if (s.adhesiveLined)
            o[u"adhesiveLined"] = true;
        else
            o.remove(u"adhesiveLined");
        sleevings.append(o);
    }
    QJsonArray connectorParts;
    for (const ConnectorPart &p : library.connectorParts) {
        QJsonObject o = p.extra;
        o[u"partNumber"] = p.partNumber;
        o[u"manufacturer"] = p.manufacturer;
        o[u"family"] = p.family;
        o[u"description"] = p.description;
        o[u"gender"] = enumToString(kGenders, p.gender);
        o[u"cavityLabels"] = QJsonArray::fromStringList(p.cavityLabels);
        if (std::any_of(p.cavitySizes.begin(), p.cavitySizes.end(), [](const QString &s) { return !s.isEmpty(); }))
            o[u"cavitySizes"] = QJsonArray::fromStringList(p.cavitySizes);
        else
            o.remove(u"cavitySizes");
        o[u"terminals"] = QJsonArray::fromStringList(p.terminals);
        o[u"seals"] = QJsonArray::fromStringList(p.seals);
        o[u"plugs"] = QJsonArray::fromStringList(p.plugs);
        o.remove(u"impedanceOhm");
        if (p.impedanceOhm)
            o[u"impedanceOhm"] = *p.impedanceOhm;
        o.remove(u"coaxCables");
        if (!p.coaxCables.isEmpty())
            o[u"coaxCables"] = QJsonArray::fromStringList(p.coaxCables);
        o.remove(u"accessories");
        if (!p.accessories.empty()) {
            QJsonArray accessories;
            for (const HousingAccessory &a : p.accessories) {
                QJsonObject ao{{u"name"_s, a.name}, {u"partNumber"_s, a.partNumber}};
                if (a.quantity != 1)
                    ao[u"quantity"_s] = a.quantity;
                accessories.append(ao);
            }
            o[u"accessories"] = accessories;
        }
        if (p.viewImage.isEmpty())
            o.remove(u"viewImage");
        else
            o[u"viewImage"] = QString::fromLatin1(p.viewImage.toBase64());
        if (p.viewImage.isEmpty() || p.viewImageScale == 100)
            o.remove(u"viewImageScale");
        else
            o[u"viewImageScale"] = p.viewImageScale;
        for (const char16_t *key : {u"layoutImage", u"layoutImageSize", u"layoutImageWires"})
            o.remove(QStringView(key));
        if (!p.layoutImage.isEmpty()) {
            o[u"layoutImage"] = QString::fromLatin1(p.layoutImage.toBase64());
            o[u"layoutImageSize"] = p.layoutImageSize;
            o[u"layoutImageWires"] = enumToString(kPictureSides, p.layoutImageWires);
        }
        o[u"approximate"] = p.approximate;
        connectorParts.append(o);
    }
    QJsonArray pinParts;
    for (const PinPart &p : library.pinParts) {
        QJsonObject o = p.extra;
        o[u"kind"] = enumToString(kPinPartKinds, p.kind);
        o[u"partNumber"] = p.partNumber;
        o[u"manufacturer"] = p.manufacturer;
        o[u"description"] = p.description;
        auto setOptional = [&o](const char16_t *key, const auto &value, auto write) {
            if (value)
                o[QStringView(key)] = write(*value);
            else
                o.remove(QStringView(key));
        };
        setOptional(u"wireMin", p.wireMin, writeGauge);
        setOptional(u"wireMax", p.wireMax, writeGauge);
        setOptional(u"wireMinMm2", p.wireMinMm2, [](double v) { return QJsonValue(v); });
        setOptional(u"wireMaxMm2", p.wireMaxMm2, [](double v) { return QJsonValue(v); });
        setOptional(u"insulationMinMm", p.insulationMinMm, [](double v) { return QJsonValue(v); });
        setOptional(u"insulationMaxMm", p.insulationMaxMm, [](double v) { return QJsonValue(v); });
        if (p.contactSize.isEmpty())
            o.remove(u"contactSize");
        else
            o[u"contactSize"] = p.contactSize;
        if (p.lines.isEmpty())
            o.remove(u"lines");
        else
            o[u"lines"] = QJsonArray::fromStringList(p.lines);
        o.remove(u"tools");
        if (!p.tools.isEmpty()) {
            QJsonObject tools;
            for (const auto &[key, value] : {std::pair{u"crimper"_s, p.tools.crimper}, std::pair{u"locator"_s, p.tools.locator},
                                             std::pair{u"extraction"_s, p.tools.extraction},
                                             std::pair{u"insertion"_s, p.tools.insertion}}) {
                if (!value.isEmpty())
                    tools[key] = value;
            }
            o[u"tools"] = tools;
        }
        o[u"approximate"] = p.approximate;
        pinParts.append(o);
    }
    QJsonObject result{{u"wireTypes"_s, types},
                       {u"sleevings"_s, sleevings},
                       {u"connectorParts"_s, connectorParts},
                       {u"pinParts"_s, pinParts}};
    // Since v0.1.2; left out when there are none, so libraries without boots read the same.
    if (!library.bootParts.empty()) {
        QJsonArray bootParts;
        for (const BootPart &p : library.bootParts) {
            QJsonObject o = p.extra;
            o[u"partNumber"] = p.partNumber;
            o[u"manufacturer"] = p.manufacturer;
            o[u"family"] = p.family;
            o[u"description"] = p.description;
            o[u"kind"] = enumToString(kBootKinds, p.kind);
            o[u"material"] = p.material;
            o[u"adhesive"] = p.adhesive;
            QJsonArray openings;
            for (const BootOpening &opening : p.openings) {
                QJsonObject oo{{u"label"_s, opening.label}};
                if (opening.expandedMm)
                    oo[u"expandedMm"] = *opening.expandedMm;
                if (opening.recoveredMm)
                    oo[u"recoveredMm"] = *opening.recoveredMm;
                openings.append(oo);
            }
            o[u"openings"] = openings;
            o[u"connectors"] = QJsonArray::fromStringList(p.connectors);
            o[u"approximate"] = p.approximate;
            bootParts.append(o);
        }
        result[u"bootParts"] = bootParts;
    }
    // Since v0.1.4, likewise.
    if (!library.identParts.empty()) {
        QJsonArray identParts;
        for (const IdentPart &p : library.identParts) {
            QJsonObject o = p.extra;
            o[u"partNumber"] = p.partNumber;
            o[u"manufacturer"] = p.manufacturer;
            o[u"family"] = p.family;
            o[u"description"] = p.description;
            o[u"digit"] = p.digit;
            o[u"color"] = p.color;
            o[u"size"] = p.size;
            if (p.wireMinMm)
                o[u"wireMinMm"] = *p.wireMinMm;
            if (p.wireMaxMm)
                o[u"wireMaxMm"] = *p.wireMaxMm;
            o[u"approximate"] = p.approximate;
            identParts.append(o);
        }
        result[u"identParts"] = identParts;
    }
    if (!library.coaxParts.empty()) {
        QJsonArray coaxParts;
        for (const CoaxPart &p : library.coaxParts) {
            QJsonObject o = p.extra;
            o[u"partNumber"] = p.partNumber;
            o[u"manufacturer"] = p.manufacturer;
            o[u"description"] = p.description;
            if (p.impedanceOhm)
                o[u"impedanceOhm"] = *p.impedanceOhm;
            if (p.outerDiameterMm)
                o[u"outerDiameterMm"] = *p.outerDiameterMm;
            if (p.centerGauge)
                o[u"centerGauge"] = writeGauge(*p.centerGauge);
            o[u"approximate"] = p.approximate;
            coaxParts.append(o);
        }
        result[u"coaxParts"] = coaxParts;
    }
    if (!library.spliceParts.empty()) {
        QJsonArray spliceParts;
        for (const SplicePart &p : library.spliceParts) {
            QJsonObject o = p.extra;
            o[u"partNumber"] = p.partNumber;
            o[u"manufacturer"] = p.manufacturer;
            o[u"description"] = p.description;
            o[u"style"] = enumToString(kSpliceStyles, p.style);
            if (p.wireMin)
                o[u"wireMin"] = writeGauge(*p.wireMin);
            if (p.wireMax)
                o[u"wireMax"] = writeGauge(*p.wireMax);
            for (const auto &[key, value] : {std::pair{u"wireMinMm2"_s, p.wireMinMm2},
                                             std::pair{u"wireMaxMm2"_s, p.wireMaxMm2},
                                             std::pair{u"outerDiameterMm"_s, p.outerDiameterMm},
                                             std::pair{u"lengthMm"_s, p.lengthMm}}) {
                if (value)
                    o[key] = *value;
            }
            if (!p.crimper.isEmpty())
                o[u"crimper"] = p.crimper;
            o[u"approximate"] = p.approximate;
            spliceParts.append(o);
        }
        result[u"spliceParts"] = spliceParts;
    }
    if (!library.prices.empty()) {
        QJsonArray prices;
        for (const PartPrice &p : library.prices) {
            QJsonObject o;
            o[u"for"] = QLatin1StringView(kPriceKinds[size_t(p.kind)].second);
            o[u"key"] = p.key;
            o[u"price"] = p.price;
            if (p.minQuantity > 1)
                o[u"minQuantity"] = p.minQuantity;
            if (!p.date.isEmpty())
                o[u"date"] = p.date;
            prices.append(o);
        }
        result[u"prices"] = prices;
    }
    return result;
}

// Placements whose item no longer exists carry no information; drop them.
void dropOrphanPlacements(Harness &h)
{
    QSet<QString> keys;
    for (const Connector &c : h.connectors)
        keys.insert(c.id);
    for (const Splice &s : h.splices)
        keys.insert(s.id);
    for (const FreeEnd &f : h.freeEnds)
        keys.insert(f.id);
    for (const Wire &w : h.wires) {
        keys.insert(w.id); // the wire's route (x of its vertical run)
        keys.insert(Schematic::wireSheetKey(w.id));
    }
    std::erase_if(h.schematic.placements, [&](const auto &entry) { return !keys.contains(entry.first); });
}

// Sheet ids that name no sheet (e.g. from a pasted fragment) mean the first sheet; store
// them as empty so later sheet edits treat them the same way.
void clearUnknownSheetIds(Harness &h)
{
    QSet<QString> ids;
    for (const SchematicSheet &sheet : h.schematic.sheets)
        ids.insert(sheet.id);
    // A wire's own sheet that no longer exists: the wire has none (see wireSheets()).
    std::erase_if(h.schematic.placements, [&](const auto &entry) {
        return entry.first.endsWith(QLatin1StringView("#sheet")) && !ids.contains(entry.second.sheetId);
    });
    for (auto &[key, p] : h.schematic.placements) {
        if (!ids.contains(p.sheetId))
            p.sheetId.clear();
        const QString home = h.schematic.resolvedSheetId(p.sheetId);
        std::erase_if(p.alsoOn, [&](const auto &entry) { return !ids.contains(entry.first) || entry.first == home; });
        // Pins shown on a sheet the item is not on (or that is gone) mean nothing.
        std::erase_if(p.shownPins, [&](const auto &entry) {
            return entry.first != home && !p.alsoOn.contains(entry.first);
        });
    }
    for (Note &n : h.notes) {
        if (!ids.contains(n.sheetId))
            n.sheetId.clear();
    }
}

template<typename T, typename WriteFn>
QByteArray toJsonArrayBytes(const std::vector<T> &items, WriteFn write)
{
    QJsonArray array;
    for (const T &item : items)
        array.append(write(item));
    return QJsonDocument(array).toJson(QJsonDocument::Indented);
}

bool isKnownEntry(const QString &name)
{
    return name == kManifestEntry || name == kHarnessEntry || name == kConnectorsEntry
           || name == kWiresEntry || name == kCablesEntry || name == kSplicesEntry || name == kFreeEndsEntry || name == kLayoutEntry
           || name == kSchematicEntry || name == kLibraryEntry || name == kBomEntry || name == kProgressEntry;
}

// Cut marks of wires that exist, one per wire (the first wins).
void dropStaleCutMarks(Harness &h)
{
    QSet<QString> wires;
    for (const Wire &w : h.wires)
        wires.insert(w.id);
    QSet<QString> seen;
    std::erase_if(h.cutMarks, [&](const CutMark &m) {
        if (!wires.contains(m.wireId) || seen.contains(m.wireId))
            return true;
        seen.insert(m.wireId);
        return false;
    });
}

} // namespace

ZipEntries serializeHarness(const Harness &h)
{
    ZipEntries entries;
    for (const auto &[name, data] : h.otherEntries) {
        if (!isKnownEntry(name))
            entries[name] = data;
    }

    QJsonObject harness = h.extra;
    harness[u"name"] = h.info.name;
    harness[u"description"] = h.info.description;
    harness[u"partNumber"] = h.info.partNumber;
    harness[u"revision"] = h.info.revision;
    harness[u"author"] = h.info.author;
    if (h.info.copyrightOwner.isEmpty())
        harness.remove(u"copyrightOwner");
    else
        harness[u"copyrightOwner"] = h.info.copyrightOwner;
    harness.remove(u"revisions");
    if (!h.info.revisions.empty()) {
        QJsonArray revisions;
        for (const RevisionEntry &e : h.info.revisions)
            revisions.append(QJsonObject{{u"revision"_s, e.revision},
                                         {u"description"_s, e.description},
                                         {u"approved"_s, e.approved},
                                         {u"date"_s, e.date}});
        harness[u"revisions"] = revisions;
    }
    if (h.info.premade == PremadeKind::None)
        harness.remove(u"premade");
    else
        harness[u"premade"] = enumToString(kPremadeKinds, h.info.premade);
    writePremadeIncludes(harness, h.info.premade == PremadeKind::None ? PremadeIncludes{} : h.info.premadeIncludes,
                         u"premadeIncludes"_s, u"premadeAccessories"_s);
    harness[u"units"] = unitsSymbol(h.info.units);
    harness[u"settings"] = writeSettings(h.settings);
    entries[QString(kHarnessEntry)] = QJsonDocument(harness).toJson(QJsonDocument::Indented);

    entries[QString(kConnectorsEntry)] = toJsonArrayBytes(
        h.connectors, [&h](const Connector &c) { return writeConnector(c, h.connectors); });
    entries[QString(kWiresEntry)] = toJsonArrayBytes(h.wires, writeWire);
    entries[QString(kCablesEntry)] = toJsonArrayBytes(h.cables, writeCable);
    entries[QString(kSplicesEntry)] = toJsonArrayBytes(h.splices, writeSplice);
    entries[QString(kFreeEndsEntry)] = toJsonArrayBytes(h.freeEnds, writeFreeEnd);

    QJsonArray nodes;
    for (const LayoutNode &n : h.layoutNodes)
        nodes.append(writeLayoutNode(n));
    QJsonArray segments;
    for (const LayoutSegment &s : h.layoutSegments)
        segments.append(writeLayoutSegment(s));
    QJsonArray accessories;
    for (const LayoutAccessory &a : h.accessories)
        accessories.append(writeAccessory(a));
    // Each canvas file holds its own notes.
    QJsonArray layoutNotes;
    QJsonArray schematicNotes;
    for (const Note &n : h.notes)
        (n.canvas == NoteCanvas::Layout ? layoutNotes : schematicNotes).append(writeNote(n));
    entries[QString(kLayoutEntry)] =
        QJsonDocument(QJsonObject{{u"nodes"_s, nodes},
                                  {u"segments"_s, segments},
                                  {u"accessories"_s, accessories},
                                  {u"notes"_s, layoutNotes}})
            .toJson(QJsonDocument::Indented);
    entries[QString(kSchematicEntry)] =
        QJsonDocument(writeSchematic(h.schematic, schematicNotes)).toJson(QJsonDocument::Indented);
    entries[QString(kLibraryEntry)] = serializeLibrary(h.library);
    QJsonArray extras;
    for (const BomExtra &e : h.bomExtras) {
        QJsonObject o = e.extra;
        o[u"id"] = e.id;
        o[u"partNumber"] = e.partNumber;
        o[u"description"] = e.description;
        o[u"quantity"] = e.quantity;
        o[u"unit"] = e.unit;
        o[u"notes"] = e.notes;
        extras.append(o);
    }
    entries[QString(kBomEntry)] =
        QJsonDocument(QJsonObject{{u"extras"_s, extras}}).toJson(QJsonDocument::Indented);

    // Bench progress: written only while wires are ticked off.
    Harness marked;
    marked.wires = h.wires;
    marked.cutMarks = h.cutMarks;
    dropStaleCutMarks(marked);
    if (!marked.cutMarks.empty()) {
        QJsonArray cutWires;
        for (const CutMark &m : marked.cutMarks) {
            QJsonObject o{{u"wireId"_s, m.wireId}};
            if (m.cutMm)
                o[u"cutMm"] = *m.cutMm;
            cutWires.append(o);
        }
        entries[QString(kProgressEntry)] =
            QJsonDocument(QJsonObject{{u"cutWires"_s, cutWires}}).toJson(QJsonDocument::Indented);
    }
    return entries;
}

std::optional<Harness> deserializeHarness(const ZipEntries &entries, QString *error)
{
    try {
        Harness h;

        const QJsonDocument harnessDoc = parseEntry(entries, kHarnessEntry, true);
        if (!harnessDoc.isObject())
            fail(Tr::tr("\"%1\" must contain a JSON object.").arg(kHarnessEntry));
        ObjectReader r(harnessDoc.object(), QStringLiteral("harness"));
        h.info.name = r.string("name");
        h.info.description = r.string("description");
        h.info.partNumber = r.string("partNumber");
        h.info.revision = r.string("revision");
        h.info.author = r.string("author");
        h.info.copyrightOwner = r.string("copyrightOwner");
        const QJsonArray revisions = r.array("revisions");
        for (qsizetype i = 0; i < revisions.size(); ++i) {
            const QString context = indexed(QStringLiteral("harness.revisions"), i);
            ObjectReader entry(requireObject(revisions[i], context), context);
            h.info.revisions.push_back({entry.string("revision"), entry.string("description"),
                                        entry.string("approved"), entry.string("date")});
        }
        h.info.premade = r.enumValue("premade", kPremadeKinds, PremadeKind::None);
        h.info.premadeIncludes = premadeIncludesFrom(r, "premadeIncludes", "premadeAccessories");
        const QString units = r.string("units");
        if (!units.isEmpty()) {
            const auto parsed = unitsFromSymbol(units);
            if (!parsed)
                fail(Tr::tr("harness: unknown value \"%1\" for \"units\".").arg(units));
            h.info.units = *parsed;
        }
        h.settings = readSettings(ObjectReader(r.object("settings"), QStringLiteral("settings")));
        h.extra = r.extra();

        QHash<QString, QString> pictureOf;
        h.connectors = readArray<Connector>(entryArray(entries, kConnectorsEntry),
                                            QStringLiteral("connectors"),
                                            [&pictureOf](ObjectReader r) { return readConnector(r, pictureOf); });
        // One whose connector is gone (deleted in an older version) is no error: no picture.
        for (Connector &c : h.connectors) {
            const auto of = std::find_if(h.connectors.begin(), h.connectors.end(),
                                         [&](const Connector &x) { return x.id == pictureOf.value(c.id); });
            if (c.picture.isEmpty() && of != h.connectors.end())
                c.picture = of->picture;
        }
        h.wires = readArray<Wire>(entryArray(entries, kWiresEntry), QStringLiteral("wires"), readWire);
        h.cables = readArray<Cable>(entryArray(entries, kCablesEntry), QStringLiteral("cables"), readCable);
        h.splices = readArray<Splice>(entryArray(entries, kSplicesEntry), QStringLiteral("splices"),
                                      readSplice);
        h.freeEnds = readArray<FreeEnd>(entryArray(entries, kFreeEndsEntry), QStringLiteral("freeEnds"),
                                        readFreeEnd);

        const QJsonDocument layoutDoc = parseEntry(entries, kLayoutEntry, false);
        if (!layoutDoc.isNull()) {
            if (!layoutDoc.isObject())
                fail(Tr::tr("\"%1\" must contain a JSON object.").arg(kLayoutEntry));
            ObjectReader layout(layoutDoc.object(), QStringLiteral("layout"));
            h.layoutNodes = readArray<LayoutNode>(layout.array("nodes"), QStringLiteral("layout.nodes"),
                                                  readLayoutNode);
            h.layoutSegments = readArray<LayoutSegment>(layout.array("segments"),
                                                        QStringLiteral("layout.segments"),
                                                        readLayoutSegment);
            h.accessories = readArray<LayoutAccessory>(layout.array("accessories"),
                                                       QStringLiteral("layout.accessories"), readAccessory);
            h.notes = readArray<Note>(layout.array("notes"), QStringLiteral("layout.notes"),
                                      [](ObjectReader r) { return readNote(std::move(r), NoteCanvas::Layout); });
            // Unknown top-level keys in layout.json are not preserved in v1.
        }

        const QJsonDocument schematicDoc = parseEntry(entries, kSchematicEntry, false);
        if (!schematicDoc.isNull()) {
            if (!schematicDoc.isObject())
                fail(Tr::tr("\"%1\" must contain a JSON object.").arg(kSchematicEntry));
            ObjectReader schematic(schematicDoc.object(), QStringLiteral("schematic"));
            const std::vector<Note> notes =
                readArray<Note>(schematic.array("notes"), QStringLiteral("schematic.notes"),
                                [](ObjectReader r) { return readNote(std::move(r), NoteCanvas::Schematic); });
            h.notes.insert(h.notes.end(), notes.begin(), notes.end());
            h.schematic = readSchematic(std::move(schematic));
        }

        const QJsonDocument libraryDoc = parseEntry(entries, kLibraryEntry, false);
        if (!libraryDoc.isNull()) {
            if (!libraryDoc.isObject())
                fail(Tr::tr("\"%1\" must contain a JSON object.").arg(kLibraryEntry));
            h.library = readLibrary(ObjectReader(libraryDoc.object(), QStringLiteral("library")));
        }

        const QJsonDocument bomDoc = parseEntry(entries, kBomEntry, false);
        if (!bomDoc.isNull()) {
            if (!bomDoc.isObject())
                fail(Tr::tr("\"%1\" must contain a JSON object.").arg(kBomEntry));
            ObjectReader bom(bomDoc.object(), QStringLiteral("bom"));
            h.bomExtras = readArray<BomExtra>(bom.array("extras"), QStringLiteral("bom.extras"), [](ObjectReader r) {
                BomExtra e;
                e.id = r.id();
                e.partNumber = r.string("partNumber");
                e.description = r.string("description");
                e.quantity = r.number("quantity", 1.0);
                e.unit = r.string("unit");
                e.notes = r.string("notes");
                e.extra = r.extra();
                return e;
            });
        }

        const QJsonDocument progressDoc = parseEntry(entries, kProgressEntry, false);
        if (!progressDoc.isNull()) {
            if (!progressDoc.isObject())
                fail(Tr::tr("\"%1\" must contain a JSON object.").arg(kProgressEntry));
            ObjectReader progress(progressDoc.object(), QStringLiteral("progress"));
            h.cutMarks = readArray<CutMark>(progress.array("cutWires"), QStringLiteral("progress.cutWires"),
                                            [](ObjectReader r) {
                                                CutMark m;
                                                m.wireId = r.id("wireId");
                                                m.cutMm = r.optionalNumber("cutMm");
                                                return m;
                                            });
        }

        for (const auto &[name, data] : entries) {
            if (!isKnownEntry(name))
                h.otherEntries[name] = data;
        }

        // What a flag note points at that is gone: an older version keeps the ids but does not
        // know to drop them with their item.
        QSet<QString> targetIds;
        auto addIds = [&](const auto &items) {
            for (const auto &item : items)
                targetIds.insert(item.id);
        };
        addIds(h.connectors);
        addIds(h.splices);
        addIds(h.freeEnds);
        addIds(h.layoutNodes);
        addIds(h.layoutSegments);
        addIds(h.accessories);
        for (Note &n : h.notes)
            std::erase_if(n.targetIds, [&](const QString &id) { return !targetIds.contains(id); });
        checkIntegrity(h);
        // Progress is not design data: marks of missing wires are dropped, not refused.
        dropStaleCutMarks(h);
        dropOrphanPlacements(h);
        clearUnknownSheetIds(h);
        return h;
    } catch (const FormatError &e) {
        if (error)
            *error = e.message;
        return std::nullopt;
    }
}

QByteArray serializeLibrary(const Library &library)
{
    return QJsonDocument(writeLibrary(library)).toJson(QJsonDocument::Indented);
}

std::optional<Library> deserializeLibrary(const QByteArray &json, QString *error)
{
    try {
        QJsonParseError parseError;
        const QJsonDocument doc = QJsonDocument::fromJson(json, &parseError);
        if (parseError.error != QJsonParseError::NoError || !doc.isObject())
            fail(Tr::tr("The library is not valid JSON: %1").arg(parseError.errorString()));
        return readLibrary(ObjectReader(doc.object(), QStringLiteral("library")));
    } catch (const FormatError &e) {
        if (error)
            *error = e.message;
        return std::nullopt;
    }
}

} // namespace tbh::io
