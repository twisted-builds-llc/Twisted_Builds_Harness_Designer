// SPDX-License-Identifier: GPL-3.0-or-later
#include "model/DeviceLibrary.h"

#include "model/Queries.h"

#include <QCoreApplication>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QSet>

#include <algorithm>
#include <iterator>

using namespace Qt::StringLiterals;

namespace tbh {

namespace {

class Tr
{
    Q_DECLARE_TR_FUNCTIONS(tbh::DeviceLibrary)
};

constexpr std::pair<const char *, DeviceKind> kKinds[] = {
    {"ecu", DeviceKind::EngineEcu}, {"tcu", DeviceKind::TransmissionController}, {"power", DeviceKind::Power},
    {"can", DeviceKind::Can},       {"dash", DeviceKind::Dash},                  {"sensor", DeviceKind::Sensor},
    {"other", DeviceKind::Other}};
constexpr std::pair<const char *, DeviceGroup> kGroups[] = {{"aftermarket-ecu", DeviceGroup::AftermarketEcu},
                                                            {"aftermarket-device", DeviceGroup::AftermarketDevice},
                                                            {"factory-ecu", DeviceGroup::FactoryEcu},
                                                            {"factory-device", DeviceGroup::FactoryDevice}};
constexpr std::pair<const char *, PlugFace::Latch> kLatches[] = {
    {"", PlugFace::Latch::None},     {"top", PlugFace::Latch::Top},     {"bottom", PlugFace::Latch::Bottom},
    {"left", PlugFace::Latch::Left}, {"right", PlugFace::Latch::Right}, {"ends", PlugFace::Latch::Ends}};
constexpr std::pair<const char *, Gender> kGenders[] = {
    {"none", Gender::None}, {"male", Gender::Male}, {"female", Gender::Female}};

template <typename T, size_t N>
std::optional<T> valueOf(const std::pair<const char *, T> (&names)[N], const QString &text)
{
    for (const auto &[name, value] : names)
        if (text == QLatin1StringView(name))
            return value;
    return std::nullopt;
}

template <typename T, size_t N>
QString nameOf(const std::pair<const char *, T> (&names)[N], T wanted)
{
    for (const auto &[name, value] : names)
        if (value == wanted)
            return QString::fromLatin1(name);
    return {};
}

void setText(QJsonObject &o, const QString &key, const QString &text)
{
    if (!text.isEmpty())
        o[key] = text;
}

// The source is a link to click: never anything but a web page, also in a file from someone else.
bool isWebAddress(const QString &url)
{
    return url.startsWith(u"https://", Qt::CaseInsensitive) || url.startsWith(u"http://", Qt::CaseInsensitive);
}

QStringList places(const QString &row)
{
    return row.split(u' ', Qt::SkipEmptyParts);
}

// What is wrong with the face for these pins, or "".
QString faceProblem(const PlugFace &face, const QSet<QString> &pins)
{
    QSet<QString> placed;
    for (const QString &row : face.rows) {
        for (const QString &label : places(row)) {
            if (label == u".")
                continue;
            if (!pins.contains(label))
                return Tr::tr("the face has a pin \"%1\" that the plug does not").arg(label);
            if (placed.contains(label))
                return Tr::tr("the face has pin \"%1\" twice").arg(label);
            placed.insert(label);
        }
    }
    return placed.size() == pins.size() ? QString() : Tr::tr("the face leaves out some pins");
}

QString deviceLabel(const Device &device)
{
    return device.shortName.isEmpty() ? device.name : device.shortName;
}

// What a connector made from the plug is called: "M150 A". A plug that already has the device's name
// in front ("GM P01 Blue" of the GM P01 Blue) does not get it twice.
QString connectorLabel(const Device &device, const DevicePlug &plug)
{
    const QString front = deviceLabel(device);
    return plug.label == front || plug.label.startsWith(front + u' ') ? plug.label : front + u' ' + plug.label;
}

QString connectorDescription(const Device &device, const DevicePlug &plug)
{
    return plug.description.isEmpty() ? device.fullName() : device.fullName() + u". "_s + plug.description;
}

// The same pin names, and most of the circuits.
bool isSamePinout(const Connector &connector, const DevicePlug &plug)
{
    if (connector.pins.size() != plug.pins.size())
        return false;
    size_t same = 0;
    bool named = false;
    for (size_t i = 0; i < plug.pins.size(); ++i) {
        if (connector.pins[i].label != plug.pins[i].label)
            return false;
        if (connector.pins[i].circuitText == plug.pins[i].circuit) {
            ++same;
            named = named || namesCircuit(plug.pins[i].circuit);
        }
    }
    return named && same * 2 > plug.pins.size();
}

constexpr int kSureScore = 3;
// How sure it is that `connector` is this plug; 0 = it is not.
int plugScore(const Connector &connector, const Device &device, const DevicePlug &plug)
{
    // A second one in the drawing was numbered: "M150 A-2".
    static const QRegularExpression number(u"-\\d+$"_s);
    const QString label = connector.label.trimmed();
    const QString first = QString(label).remove(number);
    auto isCalled = [&](const QString &name) { return label == name || first == name; };
    int score = isCalled(connectorLabel(device, plug)) ? kSureScore + 1 : isCalled(plug.label) ? 1 : 0;
    if (isSamePinout(connector, plug))
        score += kSureScore;
    return score;
}

// The plug's drawing with its pins renamed as on the connector; nullopt if they no longer fit it.
std::optional<PlugFace> renamedFace(const DevicePlug &plug, const Connector &connector)
{
    if (!plug.face || plug.pins.size() != connector.pins.size())
        return std::nullopt;
    std::map<QString, QString> names;
    for (size_t i = 0; i < plug.pins.size(); ++i) {
        const QString &name = connector.pins[i].label;
        if (name.contains(u' ') || name == u".")
            return std::nullopt;
        names[plug.pins[i].label] = name;
    }
    PlugFace face = *plug.face;
    for (QString &row : face.rows) {
        QStringList labels = places(row);
        for (QString &label : labels)
            if (const auto it = names.find(label); it != names.end())
                label = it->second;
        row = labels.join(u' ');
    }
    return face;
}

} // namespace

QString deviceKindName(DeviceKind kind)
{
    switch (kind) {
    case DeviceKind::EngineEcu:
        return Tr::tr("Engine ECUs");
    case DeviceKind::TransmissionController:
        return Tr::tr("Transmission controllers");
    case DeviceKind::Power:
        return Tr::tr("Power distribution");
    case DeviceKind::Can:
        return Tr::tr("CAN gateways");
    case DeviceKind::Dash:
        return Tr::tr("Dashes and displays");
    case DeviceKind::Sensor:
        return Tr::tr("Sensors");
    case DeviceKind::Other:
        break;
    }
    return Tr::tr("Other devices");
}

QString deviceGroupName(DeviceGroup group)
{
    switch (group) {
    case DeviceGroup::AftermarketEcu:
        return Tr::tr("Aftermarket ECUs");
    case DeviceGroup::AftermarketDevice:
        return Tr::tr("Aftermarket devices");
    case DeviceGroup::FactoryEcu:
        return Tr::tr("Factory ECUs");
    case DeviceGroup::FactoryDevice:
        return Tr::tr("Factory sensors and devices");
    }
    return {};
}

DeviceGroup defaultDeviceGroup(DeviceKind kind)
{
    return kind == DeviceKind::EngineEcu || kind == DeviceKind::TransmissionController ? DeviceGroup::AftermarketEcu
                                                                                       : DeviceGroup::AftermarketDevice;
}

std::optional<Device> readDevice(const QByteArray &json, QString *error)
{
    auto fail = [&](const QString &text) {
        if (error)
            *error = text;
        return std::nullopt;
    };
    QJsonParseError parse;
    const QJsonObject o = QJsonDocument::fromJson(json, &parse).object();
    if (parse.error != QJsonParseError::NoError)
        return fail(parse.errorString());
    Device d;
    d.id = o[u"id"].toString();
    d.manufacturer = o[u"manufacturer"].toString();
    d.name = o[u"name"].toString();
    d.shortName = o[u"shortName"].toString();
    d.notes = o[u"notes"].toString();
    d.sourceTitle = o[u"source"][u"title"].toString();
    d.sourceUrl = o[u"source"][u"url"].toString();
    if (d.id.isEmpty() || d.manufacturer.isEmpty() || d.name.isEmpty())
        return fail(Tr::tr("id, manufacturer and name are needed"));
    if (!d.sourceUrl.isEmpty() && !isWebAddress(d.sourceUrl))
        return fail(Tr::tr("the source's link must start with https:// or http://"));
    if (!d.sourceUrl.isEmpty() && d.sourceTitle.isEmpty())
        d.sourceTitle = d.sourceUrl;
    const auto kind = valueOf(kKinds, o[u"kind"].toString());
    if (!kind)
        return fail(Tr::tr("unknown kind \"%1\"").arg(o[u"kind"].toString()));
    d.kind = *kind;
    const QString groupText = o[u"group"].toString();
    const auto group = o.contains(u"group") ? valueOf(kGroups, groupText) : defaultDeviceGroup(d.kind);
    if (!group)
        return fail(Tr::tr("unknown group \"%1\"").arg(groupText));
    d.group = *group;

    QSet<QString> everyPin;
    for (const QJsonValue &value : o[u"connectors"].toArray()) {
        const QJsonObject c = value.toObject();
        DevicePlug plug;
        plug.label = c[u"label"].toString();
        plug.partNumber = c[u"partNumber"].toString();
        plug.manufacturer = c[u"manufacturer"].toString();
        plug.description = c[u"description"].toString();
        const QString where = Tr::tr("connector \"%1\": %2").arg(plug.label);
        if (plug.label.isEmpty())
            return fail(where.arg(Tr::tr("it needs a label")));
        const auto gender = valueOf(kGenders, c[u"gender"].toString(u"none"_s));
        if (!gender)
            return fail(where.arg(Tr::tr("unknown gender \"%1\"").arg(c[u"gender"].toString())));
        plug.gender = *gender;
        QSet<QString> pins;
        for (const QJsonValue &v : c[u"pins"].toArray()) {
            DevicePin pin{v[u"pin"].toString(), v[u"circuit"].toString(), v[u"color"].toString()};
            if (pin.label.isEmpty() || pins.contains(pin.label))
                return fail(where.arg(Tr::tr("pin \"%1\" has no name or is there twice").arg(pin.label)));
            pins.insert(pin.label);
            plug.pins.push_back(std::move(pin));
        }
        if (plug.pins.size() < size_t(kMinPins) || plug.pins.size() > size_t(kMaxPins))
            return fail(where.arg(Tr::tr("it needs %1 to %2 pins").arg(kMinPins).arg(kMaxPins)));
        if (c.contains(u"face")) {
            const QJsonObject f = c[u"face"].toObject();
            PlugFace face;
            for (const QJsonValue &row : f[u"rows"].toArray())
                face.rows << row.toString();
            const QString side = f[u"side"].toString();
            const auto latch = valueOf(kLatches, f[u"latch"].toString());
            if (!latch || (side != u"wire" && side != u"mating"))
                return fail(where.arg(Tr::tr("unknown side or latch in the face")));
            face.wireSide = side == u"wire";
            face.latch = *latch;
            face.source = f[u"source"].toString();
            if (const QString problem = faceProblem(face, pins); !problem.isEmpty())
                return fail(where.arg(problem));
            plug.face = std::move(face);
        }
        plug.picture = QByteArray::fromBase64(c[u"picture"].toString().toLatin1());
        everyPin.unite(pins);
        d.plugs.push_back(std::move(plug));
    }
    if (d.plugs.empty())
        return fail(Tr::tr("it has no connectors"));
    for (const QJsonValue &v : o[u"firmware"].toArray()) {
        DeviceFirmware firmware{v[u"name"].toString(), v[u"url"].toString(), {}};
        const QJsonObject pins = v[u"pins"].toObject();
        for (auto it = pins.begin(); it != pins.end(); ++it) {
            if (!everyPin.contains(it.key()))
                return fail(Tr::tr("firmware \"%1\" has a pin \"%2\" that no connector does").arg(firmware.name, it.key()));
            firmware.pins[it.key()] = it.value().toString();
        }
        if (firmware.name.isEmpty())
            return fail(Tr::tr("a firmware needs a name"));
        d.firmware.push_back(std::move(firmware));
    }
    return d;
}

QByteArray writeDevice(const Device &device)
{
    QJsonObject o{{u"id"_s, device.id},
                  {u"kind"_s, nameOf(kKinds, device.kind)},
                  {u"group"_s, nameOf(kGroups, device.group)},
                  {u"manufacturer"_s, device.manufacturer},
                  {u"name"_s, device.name}};
    setText(o, u"shortName"_s, device.shortName);
    setText(o, u"notes"_s, device.notes);
    QJsonObject source;
    setText(source, u"title"_s, device.sourceTitle);
    setText(source, u"url"_s, device.sourceUrl);
    if (!source.isEmpty())
        o[u"source"_s] = source;
    QJsonArray connectors;
    for (const DevicePlug &plug : device.plugs) {
        QJsonObject c{{u"label"_s, plug.label}};
        setText(c, u"description"_s, plug.description);
        setText(c, u"partNumber"_s, plug.partNumber);
        setText(c, u"manufacturer"_s, plug.manufacturer);
        if (plug.gender != Gender::None)
            c[u"gender"_s] = nameOf(kGenders, plug.gender);
        QJsonArray pins;
        for (const DevicePin &pin : plug.pins) {
            QJsonObject p{{u"pin"_s, pin.label}, {u"circuit"_s, pin.circuit}};
            setText(p, u"color"_s, pin.color);
            pins.append(p);
        }
        c[u"pins"_s] = pins;
        if (plug.face) {
            QJsonObject f{{u"rows"_s, QJsonArray::fromStringList(plug.face->rows)},
                          {u"side"_s, plug.face->wireSide ? u"wire"_s : u"mating"_s}};
            setText(f, u"latch"_s, nameOf(kLatches, plug.face->latch));
            setText(f, u"source"_s, plug.face->source);
            c[u"face"_s] = f;
        }
        setText(c, u"picture"_s, QString::fromLatin1(plug.picture.toBase64()));
        connectors.append(c);
    }
    o[u"connectors"_s] = connectors;
    QJsonArray firmware;
    for (const DeviceFirmware &f : device.firmware) {
        QJsonObject pins;
        for (const auto &[pin, circuit] : f.pins)
            pins[pin] = circuit;
        QJsonObject entry{{u"name"_s, f.name}, {u"pins"_s, pins}};
        setText(entry, u"url"_s, f.url);
        firmware.append(entry);
    }
    if (!firmware.isEmpty())
        o[u"firmware"_s] = firmware;
    return QJsonDocument(o).toJson();
}

QString deviceIdFor(const QString &text)
{
    constexpr qsizetype kLongest = 80;
    QString id;
    for (const QChar c : text.toLower()) {
        if (c.isLetterOrNumber())
            id += c;
        else if (!id.isEmpty() && !id.endsWith(u'-'))
            id += u'-';
    }
    id.truncate(kLongest);
    while (id.endsWith(u'-'))
        id.chop(1);
    return id.isEmpty() ? u"device"_s : id;
}

DevicePlug plugFromConnector(const Connector &connector, const QString &deviceLabel)
{
    DevicePlug plug;
    plug.label = connector.label.trimmed();
    if (const QString front = deviceLabel + u' '; plug.label.startsWith(front) && plug.label.size() > front.size())
        plug.label = plug.label.mid(front.size());
    plug.partNumber = connector.partNumber;
    plug.manufacturer = connector.manufacturer;
    plug.description = connector.description;
    plug.gender = connector.gender;
    plug.picture = connector.picture;
    for (const Pin &pin : connector.pins)
        plug.pins.push_back({pin.label, pin.circuitText, pin.makerColor});
    return plug;
}

bool isFromDevice(const std::vector<Connector> &connectors, const Device &device)
{
    return !connectors.empty() && std::all_of(connectors.begin(), connectors.end(), [&](const Connector &c) {
        return std::any_of(device.plugs.begin(), device.plugs.end(), [&](const DevicePlug &plug) {
            return plugScore(c, device, plug) >= kSureScore || c.description == connectorDescription(device, plug);
        });
    });
}

DeviceUpdate updatedDevice(const Device &device, const std::vector<Connector> &connectors)
{
    DeviceUpdate update{device, {}, {}, {}};
    std::vector<bool> taken(device.plugs.size());
    for (const Connector &c : connectors) {
        size_t best = device.plugs.size();
        int bestScore = 0;
        for (size_t i = 0; i < device.plugs.size(); ++i) {
            const int score = taken[i] ? 0 : plugScore(c, device, device.plugs[i]);
            if (score > bestScore) {
                best = i;
                bestScore = score;
            }
        }
        DevicePlug plug = plugFromConnector(c, deviceLabel(device));
        const bool placed = c.description.startsWith(device.fullName()); // from the library, not drawn
        if (placed) { // deviceConnector() puts the name there again
            plug.description = c.description.mid(device.fullName().size());
            if (plug.description.startsWith(u". "))
                plug.description.remove(0, 2);
        }
        if (best == device.plugs.size()) {
            update.added << plug.label;
            update.device.plugs.push_back(std::move(plug));
            continue;
        }
        const DevicePlug &old = device.plugs[best];
        taken[best] = true;
        if (bestScore != kSureScore) // found by its label: without the number or name put there
            plug.label = old.label;
        if (old.face && (plug.picture.isEmpty() ? !placed : plug.picture == plugFaceSvg(*old.face))) {
            plug.face = renamedFace(old, c); // a drawing, made from the pins
            plug.picture.clear();
        } else if (plug.picture.isEmpty() && !placed) {
            plug.picture = old.picture; // never had it, so it was not removed either
        }
        // What later firmware adds stays there, not in the pinout as first published.
        for (DevicePin &pin : plug.pins) {
            const auto before = std::find_if(old.pins.begin(), old.pins.end(),
                                             [&](const DevicePin &p) { return p.label == pin.label; });
            if (before != old.pins.end()
                && std::any_of(device.firmware.begin(), device.firmware.end(), [&](const DeviceFirmware &f) {
                       const auto it = f.pins.find(pin.label);
                       return it != f.pins.end() && it->second == pin.circuit;
                   }))
                pin.circuit = before->circuit;
        }
        update.replaced << plug.label;
        update.device.plugs[best] = std::move(plug);
    }
    for (size_t i = 0; i < device.plugs.size(); ++i)
        if (!taken[i])
            update.kept << device.plugs[i].label;
    QSet<QString> pins;
    for (const DevicePlug &plug : update.device.plugs)
        for (const DevicePin &pin : plug.pins)
            pins.insert(pin.label);
    for (DeviceFirmware &f : update.device.firmware)
        std::erase_if(f.pins, [&](const auto &pin) { return !pins.contains(pin.first); });
    return update;
}

bool deviceMatches(const Device &device, const QString &query)
{
    QStringList text{device.manufacturer, device.name, deviceGroupName(device.group), deviceKindName(device.kind)};
    for (const DevicePlug &plug : device.plugs)
        text << plug.partNumber << plug.description;
    const QString all = text.join(u' ');
    const QStringList words = query.split(u' ', Qt::SkipEmptyParts);
    return std::all_of(words.begin(), words.end(),
                       [&](const QString &word) { return all.contains(word, Qt::CaseInsensitive); });
}

std::vector<DevicePin> devicePins(const Device &device, size_t plug, const QString &firmware)
{
    std::vector<DevicePin> pins = device.plugs[plug].pins;
    const auto it = std::find_if(device.firmware.begin(), device.firmware.end(),
                                 [&](const DeviceFirmware &f) { return f.name == firmware; });
    if (firmware.isEmpty() || it == device.firmware.end())
        return pins;
    for (DevicePin &pin : pins)
        if (const auto added = it->pins.find(pin.label); added != it->pins.end())
            pin.circuit = added->second;
    return pins;
}

Connector deviceConnector(const Device &device, size_t plug, const QString &firmware)
{
    const DevicePlug &from = device.plugs[plug];
    Connector c;
    c.id = newId();
    c.label = connectorLabel(device, from);
    c.partNumber = from.partNumber;
    c.manufacturer = from.manufacturer;
    c.description = connectorDescription(device, from);
    c.gender = from.gender;
    QStringList notes;
    if (!device.sourceTitle.isEmpty())
        notes << Tr::tr("Pinout from %1").arg(device.sourceTitle)
                     + (device.sourceUrl.isEmpty() || device.sourceUrl == device.sourceTitle ? QString()
                                                                                             : u": "_s + device.sourceUrl);
    if (!firmware.isEmpty())
        notes << Tr::tr("With firmware %1 or later.").arg(firmware);
    if (!device.notes.isEmpty())
        notes << device.notes;
    notes << Tr::tr("Not verified: check it against the maker's latest pinout before wiring.");
    c.notes = notes.join(u'\n');
    for (const DevicePin &pin : devicePins(device, plug, firmware)) {
        Pin p;
        p.id = newId();
        p.label = pin.label;
        p.circuitText = pin.circuit;
        p.makerColor = pin.color;
        c.pins.push_back(std::move(p));
    }
    c.pinoutLocked = true;
    c.picture = from.face ? plugFaceSvg(*from.face) : from.picture;
    return c;
}

QByteArray plugFaceSvg(const PlugFace &face)
{
    qsizetype across = 0;
    for (const QString &row : face.rows)
        across = std::max(across, places(row).size());
    if (across == 0)
        return {};
    // A cavity is 40 units; the housing goes 20 around them, the latch 16 more, and the caption
    // needs its own width under a small plug.
    constexpr double kCell = 40, kEdge = 20, kTab = 16, kCaption = 26, kMargin = kEdge + kTab + 2;
    const double w = kCell * double(across), h = kCell * double(face.rows.size());
    const double left = -std::max(kMargin, (110 - w) / 2);
    const double width = w - 2 * left, height = h + 2 * kMargin + kCaption;
    QString svg = u"<svg xmlns=\"http://www.w3.org/2000/svg\" viewBox=\"%1 %2 %3 %4\" width=\"%3\" height=\"%4\" "
                  "font-family=\"sans-serif\" text-anchor=\"middle\">"_s
                      .arg(left).arg(-kMargin).arg(width).arg(height);
    svg += u"<rect x=\"%1\" y=\"%2\" width=\"%3\" height=\"%4\" fill=\"#ffffff\"/>"_s
               .arg(left).arg(-kMargin).arg(width).arg(height);
    auto box = [&](double x, double y, double bw, double bh, double round) {
        svg += u"<rect x=\"%1\" y=\"%2\" width=\"%3\" height=\"%4\" rx=\"%5\" fill=\"#e4e7ea\" stroke=\"#3c444c\" "
               "stroke-width=\"2\"/>"_s
                   .arg(x).arg(y).arg(bw).arg(bh).arg(round);
    };
    using Latch = PlugFace::Latch;
    Latch latch = face.latch;
    if (!face.wireSide && (latch == Latch::Left || latch == Latch::Right)) // seen from the other side
        latch = latch == Latch::Left ? Latch::Right : Latch::Left;
    const double wide = std::min(64.0, w / 2 + 16), tall = std::min(64.0, h / 2 + 16);
    if (latch == Latch::Top)
        box(w / 2 - wide / 2, -kEdge - kTab, wide, kTab + 8, 4);
    if (latch == Latch::Bottom)
        box(w / 2 - wide / 2, h + kEdge - 8, wide, kTab + 8, 4);
    if (latch == Latch::Left || latch == Latch::Ends)
        box(-kEdge - kTab, h / 2 - tall / 2, kTab + 8, tall, 4);
    if (latch == Latch::Right || latch == Latch::Ends)
        box(w + kEdge - 8, h / 2 - tall / 2, kTab + 8, tall, 4);
    box(-kEdge, -kEdge, w + 2 * kEdge, h + 2 * kEdge, 14);
    for (qsizetype r = 0; r < face.rows.size(); ++r) {
        const QStringList row = places(face.rows[r]);
        for (qsizetype i = 0; i < row.size(); ++i) {
            if (row[i] == u".")
                continue;
            double x = (w - kCell * double(row.size())) / 2 + kCell * (double(i) + 0.5);
            if (!face.wireSide)
                x = w - x;
            const double y = kCell * (double(r) + 0.5);
            const int size = row[i].size() > 4 ? 9 : row[i].size() > 3 ? 11 : row[i].size() > 2 ? 14 : 17;
            svg += u"<circle cx=\"%1\" cy=\"%2\" r=\"17\" fill=\"#ffffff\" stroke=\"#3c444c\" stroke-width=\"1.5\"/>"
                   "<text x=\"%1\" y=\"%3\" font-size=\"%4\" fill=\"#16191c\">%5</text>"_s
                       .arg(x).arg(y).arg(y + size * 0.36).arg(size).arg(row[i].toHtmlEscaped());
        }
    }
    svg += u"<text x=\"%1\" y=\"%2\" font-size=\"15\" fill=\"#3c444c\">%3</text></svg>"_s
               .arg(w / 2).arg(h + kMargin + 15).arg(Tr::tr("Wire side").toHtmlEscaped());
    return svg.toUtf8();
}

} // namespace tbh
