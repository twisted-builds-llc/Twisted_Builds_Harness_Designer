// SPDX-License-Identifier: GPL-3.0-or-later
// #31: device files, the connectors made from them, and locked pinouts.
#include "bom/BuildSheets.h"
#include "io/HarnessJson.h"
#include "model/DeviceLibrary.h"
#include "model/Queries.h"

#include <QTest>
#include <QXmlStreamReader>

using namespace tbh;
using namespace Qt::StringLiterals;

namespace {

// Single quotes stand for double ones (moc does not read raw strings with these in them).
const QByteArray kDevice = QByteArray(
    "{"
    "  'id': 'acme-box', 'kind': 'power', 'manufacturer': 'Acme', 'name': 'Box 5 mk2', 'shortName': 'Box 5',"
    "  'notes': 'Mind the gap.',"
    "  'source': { 'title': 'Box manual', 'url': 'https://example.com/box' },"
    "  'connectors': ["
    "    { 'label': 'A', 'description': '5-pin', 'partNumber': 'AC-5', 'gender': 'female',"
    "      'face': { 'rows': ['1 2 3', '4 5'], 'side': 'mating', 'latch': 'left', 'source': 'the manual' },"
    "      'pins': [ { 'pin': '1', 'circuit': 'Out 1', 'color': 'violet/brown' }, { 'pin': '2', 'circuit': '' },"
    "                { 'pin': '3', 'circuit': 'Out 3' }, { 'pin': '4', 'circuit': 'CAN <high>' }, { 'pin': '5', 'circuit': '' } ] },"
    "    { 'label': 'Stud', 'pins': [ { 'pin': 'B+', 'circuit': 'Battery' } ] }"
    "  ],"
    "  'firmware': [ { 'name': 'V2', 'url': 'https://example.com/v2', 'pins': { '2': 'Out 2' } } ]"
    "}").replace('\'', '"');

Device device()
{
    return readDevice(kDevice, nullptr).value_or(Device{});
}

// The device's plug A wired from pins 1 and 2 to J2's two pins.
Harness wired()
{
    Harness h;
    Connector a = deviceConnector(device(), 0);
    Connector b;
    b.id = u"j2"_s;
    b.label = u"J2"_s;
    for (const QString &name : {u"1"_s, u"2"_s}) {
        Pin p;
        p.id = u"j2-"_s + name;
        p.label = name;
        b.pins.push_back(p);
    }
    for (int i = 0; i < 2; ++i) {
        Wire w;
        w.id = u"w%1"_s.arg(i + 1);
        w.endA = PinRef{a.id, a.pins[size_t(i)].id};
        w.endB = PinRef{b.id, b.pins[size_t(i)].id};
        h.wires.push_back(w);
    }
    h.connectors = {a, b};
    return h;
}

} // namespace

class TestDevices : public QObject
{
    Q_OBJECT

private slots:
    void writesWhatItReads()
    {
        const Device d = device();
        QVERIFY(!d.plugs.empty());
        QString error;
        const auto again = readDevice(writeDevice(d), &error);
        QVERIFY2(again, qPrintable(error));
        QVERIFY(*again == d);
    }

    // Files from before there were groups get the usual one of their kind.
    void groups()
    {
        QCOMPARE(device().group, DeviceGroup::AftermarketDevice);
        QCOMPARE(readDevice(QByteArray(kDevice).replace("\"power\"", "\"ecu\""), nullptr)->group, DeviceGroup::AftermarketEcu);
        QCOMPARE(readDevice(QByteArray(kDevice).replace("\"power\"", "\"tcu\""), nullptr)->group, DeviceGroup::AftermarketEcu);
        Device d = device();
        d.kind = DeviceKind::Sensor;
        d.group = DeviceGroup::FactoryDevice;
        QVERIFY(readDevice(writeDevice(d), nullptr) == d);
        QVERIFY(deviceMatches(d, u"factory box"_s));
        QVERIFY(!deviceMatches(device(), u"factory box"_s));
    }

    void idsAreFileNames()
    {
        QCOMPARE(deviceIdFor(u"Acme Box 5 (2024)"_s), u"acme-box-5-2024"_s);
        QCOMPARE(deviceIdFor(u"../../etc/x"_s), u"etc-x"_s);
        QCOMPARE(deviceIdFor(u"motec-m150"_s), u"motec-m150"_s);
        QCOMPARE(deviceIdFor(u"?!"_s), u"device"_s);
    }

    // A connector placed from a device, changed and saved again: pins, colors and picture are kept,
    // and the device's name is not put before the label twice. No source is fine.
    void fromConnector()
    {
        Connector c = deviceConnector(device(), 0); // "Box 5 A"
        c.pins[1].circuitText = u"Boost"_s;
        Device d;
        d.id = u"mine"_s;
        d.manufacturer = u"Me"_s;
        d.name = u"Box 5"_s;
        d.plugs = {plugFromConnector(c, d.name)};
        QString error;
        const auto read = readDevice(writeDevice(d), &error);
        QVERIFY2(read, qPrintable(error));
        QVERIFY(*read == d);
        const Connector again = deviceConnector(*read, 0);
        QCOMPARE(again.label, u"Box 5 A"_s);
        QCOMPARE(again.pins[1].circuitText, u"Boost"_s);
        QCOMPARE(again.pins[0].makerColor, u"violet/brown"_s);
        QCOMPARE(again.picture, c.picture);
        QVERIFY(!again.notes.contains(u"Pinout from"_s));
        QVERIFY(again.pinoutLocked);
    }

    // #31: a device changed in the drawing and saved over the old one.
    void update()
    {
        const Device d = device();
        Connector a = deviceConnector(d, 0);
        a.label = u"Box 5 A-2"_s; // the second one in the drawing
        QVERIFY(isFromDevice({a}, d));
        a.pins[0].circuitText = u"Fan"_s;
        a.pins[4].label = u"5b"_s;
        const DeviceUpdate one = updatedDevice(d, {a});
        QCOMPARE(one.replaced, QStringList{u"A"_s});
        QCOMPARE(one.kept, QStringList{u"Stud"_s});
        QVERIFY(one.added.isEmpty());
        QCOMPARE(one.device.id, d.id);
        QCOMPARE(one.device.plugs.size(), size_t(2));
        QVERIFY(one.device.plugs[1] == d.plugs[1]);
        const DevicePlug &plug = one.device.plugs[0];
        QCOMPARE(plug.label, u"A"_s);
        QCOMPARE(plug.description, u"5-pin"_s); // without the device's name
        QCOMPARE(plug.pins[0].circuit, u"Fan"_s);
        QCOMPARE(plug.face->rows, (QStringList{u"1 2 3"_s, u"4 5b"_s})); // still drawn, with the new name
        QVERIFY(plug.picture.isEmpty());
        QString error;
        QVERIFY2(readDevice(writeDevice(one.device), &error), qPrintable(error));

        // A photo takes the drawing's place. Firmware V2 names pin 2: that stays with the firmware.
        Connector photo = deviceConnector(d, 0, u"V2"_s);
        photo.picture = "photo";
        const DeviceUpdate two = updatedDevice(d, {photo});
        QVERIFY(!two.device.plugs[0].face);
        QCOMPARE(two.device.plugs[0].picture, QByteArray("photo"));
        QCOMPARE(two.device.plugs[0].pins[1].circuit, QString());
        QCOMPARE(two.device.firmware[0].pins.at(u"2"_s), u"Out 2"_s);

        // Nothing changed, nothing changes.
        QVERIFY(updatedDevice(d, {deviceConnector(d, 0), deviceConnector(d, 1)}).device == d);

        // Another connector is added to it, and does not pass for one of its own.
        Connector other;
        other.label = u"J7"_s;
        other.pins.resize(1);
        other.pins[0].label = u"1"_s;
        QVERIFY(!isFromDevice({other}, d));
        const DeviceUpdate three = updatedDevice(d, {other});
        QCOMPARE(three.added, QStringList{u"J7"_s});
        QCOMPARE(three.device.plugs.size(), size_t(3));
    }

    // The connector a device was first saved from, not one added from the library: found by its label
    // or pinout, and a picture that only the saved one has is kept.
    void updateFromTheFirstDrawing()
    {
        Connector c;
        c.label = u"GM P01 Blue"_s;
        for (const QString &name : {u"1"_s, u"2"_s, u"3"_s}) {
            Pin p;
            p.label = name;
            p.circuitText = u"Circuit "_s + name;
            c.pins.push_back(p);
        }
        Device d;
        d.id = u"gm-p01"_s;
        d.manufacturer = u"GM"_s;
        d.name = u"P01 Blue Connector"_s;
        d.shortName = u"GM P01 Blue"_s;
        d.plugs = {plugFromConnector(c, d.shortName)};
        QCOMPARE(deviceConnector(d, 0).label, u"GM P01 Blue"_s); // the name once, not twice
        d.plugs[0].picture = "saved";
        c.pins[2].circuitText = u"Corrected"_s; // 2 of 3 circuits are still the same
        QVERIFY(isFromDevice({c}, d));
        DeviceUpdate update = updatedDevice(d, {c});
        QCOMPARE(update.device.plugs[0].pins[2].circuit, u"Corrected"_s);
        QCOMPARE(update.device.plugs[0].picture, QByteArray("saved"));
        c.label = u"C1"_s;
        QVERIFY(isFromDevice({c}, d));
        QCOMPARE(updatedDevice(d, {c}).replaced, QStringList{u"C1"_s});
        c.picture = "new";
        QCOMPARE(updatedDevice(d, {c}).device.plugs[0].picture, QByteArray("new"));
        // Added from the library, its picture then removed: removed there too.
        Connector placed = deviceConnector(d, 0);
        placed.picture.clear();
        QVERIFY(updatedDevice(d, {placed}).device.plugs[0].picture.isEmpty());
    }

    void reads()
    {
        const Device d = device();
        QCOMPARE(d.fullName(), u"Acme Box 5 mk2"_s);
        QCOMPARE(d.kind, DeviceKind::Power);
        QCOMPARE(d.plugs.size(), size_t(2));
        QCOMPARE(d.plugs[0].pins.size(), size_t(5));
        QCOMPARE(d.plugs[0].pins[0].color, u"violet/brown"_s);
        QVERIFY(d.plugs[0].face && !d.plugs[0].face->wireSide);
        QVERIFY(!d.plugs[1].face);
    }

    void refusesMistakes_data()
    {
        QTest::addColumn<QByteArray>("from");
        QTest::addColumn<QByteArray>("to");
        QTest::newRow("not JSON") << QByteArray("\"id\"") << QByteArray("id");
        QTest::newRow("no name") << QByteArray("\"Box 5 mk2\"") << QByteArray("\"\"");
        QTest::newRow("source is not a web page") << QByteArray("https://example.com/box") << QByteArray("file:///etc/passwd");
        QTest::newRow("kind") << QByteArray("\"power\"") << QByteArray("\"toaster\"");
        QTest::newRow("group") << QByteArray("\"kind\"") << QByteArray("\"group\": \"spaceship\", \"kind\"");
        QTest::newRow("gender") << QByteArray("\"female\"") << QByteArray("\"plug\"");
        QTest::newRow("latch") << QByteArray("\"left\"") << QByteArray("\"under\"");
        QTest::newRow("side") << QByteArray("\"mating\"") << QByteArray("\"front\"");
        QTest::newRow("pin twice") << QByteArray("\"pin\": \"3\"") << QByteArray("\"pin\": \"1\"");
        QTest::newRow("face misses a pin") << QByteArray("\"4 5\"") << QByteArray("\"4 .\"");
        QTest::newRow("face has a pin twice") << QByteArray("\"4 5\"") << QByteArray("\"4 5 5\"");
        QTest::newRow("face has another pin") << QByteArray("\"4 5\"") << QByteArray("\"4 5 6\"");
        QTest::newRow("firmware pin") << QByteArray("\"2\": \"Out 2\"") << QByteArray("\"9\": \"Out 2\"");
    }

    void refusesMistakes()
    {
        QFETCH(QByteArray, from);
        QFETCH(QByteArray, to);
        QCOMPARE(kDevice.count(from), 1);
        QString error;
        QVERIFY(!readDevice(QByteArray(kDevice).replace(from, to), &error));
        QVERIFY(!error.isEmpty());
    }

    void search()
    {
        const Device d = device();
        QVERIFY(deviceMatches(d, {}));
        QVERIFY(deviceMatches(d, u"box acme"_s));
        QVERIFY(deviceMatches(d, u"ac-5"_s)); // a plug's part number
        QVERIFY(!deviceMatches(d, u"acme dash"_s));
    }

    void connector()
    {
        const Connector c = deviceConnector(device(), 0);
        QCOMPARE(c.label, u"Box 5 A"_s);
        QCOMPARE(c.partNumber, u"AC-5"_s);
        QCOMPARE(c.description, u"Acme Box 5 mk2. 5-pin"_s);
        QCOMPARE(c.gender, Gender::Female);
        QVERIFY(c.pinoutLocked);
        QCOMPARE(c.pins.size(), size_t(5));
        QCOMPARE(c.pins[0].circuitText, u"Out 1"_s);
        QCOMPARE(c.pins[0].makerColor, u"violet/brown"_s);
        QVERIFY(c.pins[0].notes.isEmpty()); // a note would print every pin (#45)
        QVERIFY(c.pins[1].circuitText.isEmpty());
        QVERIFY(c.notes.contains(u"https://example.com/box"_s));
        QVERIFY(c.notes.contains(u"Mind the gap."_s));
        QVERIFY(!c.picture.isEmpty());
        QVERIFY(deviceConnector(device(), 1).picture.isEmpty());

        const Connector later = deviceConnector(device(), 0, u"V2"_s);
        QCOMPARE(later.pins[1].circuitText, u"Out 2"_s);
        QCOMPARE(later.pins[0].circuitText, u"Out 1"_s);
        QVERIFY(later.notes.contains(u"V2"_s));
    }

    // Three places across, 40 each: 120 wide. Given from the mating side, so drawn mirrored: pin 1
    // at 120 - 20 = 100; the second row is centered (40 to 120 - 40), pin 4 at 120 - 40 = 80.
    void faceIsDrawnFromTheWireSide()
    {
        QXmlStreamReader xml(plugFaceSvg(*device().plugs[0].face));
        std::map<QString, QPointF> at;
        while (!xml.atEnd()) {
            if (xml.readNext() == QXmlStreamReader::StartElement && xml.name() == u"text") {
                const double x = xml.attributes().value(u"x").toDouble(), y = xml.attributes().value(u"y").toDouble();
                at[xml.readElementText()] = {x, y};
            }
        }
        QVERIFY2(!xml.hasError(), qPrintable(xml.errorString()));
        QCOMPARE(at.size(), size_t(6)); // five pins and the caption
        QCOMPARE(at[u"1"_s].x(), 100.0);
        QCOMPARE(at[u"3"_s].x(), 20.0);
        QCOMPARE(at[u"4"_s].x(), 80.0);
        QCOMPARE(at[u"5"_s].x(), 40.0);
        QVERIFY(at[u"4"_s].y() > at[u"1"_s].y());
        QVERIFY(plugFaceSvg({}).isEmpty());
    }

    void savedInTheFile()
    {
        Harness h = wired();
        QString error;
        const auto read = io::deserializeHarness(io::serializeHarness(h), &error);
        QVERIFY2(read, qPrintable(error));
        QCOMPARE(read->connectors, h.connectors);
        QVERIFY(read->connectors[0].pinoutLocked);

        // Nothing is written for other connectors: files stay as they were.
        h.connectors[0].pinoutLocked = false;
        for (Pin &p : h.connectors[0].pins)
            p.makerColor.clear();
        for (const auto &[name, bytes] : io::serializeHarness(h)) {
            QVERIFY(!bytes.contains("pinoutLocked"));
            QVERIFY(!bytes.contains("makerColor"));
        }
    }

    // Wire 1 names J2 pin 1 after the device's pin. Wire 2 goes from a pin the device does not use
    // to J2 pin 2, whose name must not get into the locked pinout.
    void lockedCircuitsStay()
    {
        Harness h = wired();
        h.connectors[1].pins[1].circuitText = u"Fan"_s;
        fillEmptyCircuitText(h, {u"w1"_s, u"w2"_s});
        QCOMPARE(h.connectors[1].pins[0].circuitText, u"Out 1"_s);
        QCOMPARE(h.wires[0].name, u"Out 1"_s);
        QVERIFY(h.connectors[0].pins[1].circuitText.isEmpty());
        QCOMPARE(h.wires[1].name, u"Fan"_s);

        renameCircuitText(h, {u"w1"_s}, u"Out 1"_s, u"Pump"_s);
        QCOMPARE(h.connectors[0].pins[0].circuitText, u"Out 1"_s);
        QCOMPARE(h.connectors[1].pins[0].circuitText, u"Pump"_s);
        QCOMPARE(h.wires[0].name, u"Pump"_s);

        h.connectors[0].pinoutLocked = false;
        fillEmptyCircuitText(h, {u"w2"_s});
        QCOMPARE(h.connectors[0].pins[1].circuitText, u"Fan"_s);
    }

    // Of five pins, the two with wires print.
    void printsUsedPinsOnly()
    {
        const auto tables = bom::printedPinoutTables(wired());
        QCOMPARE(tables[0].rows.size(), size_t(2));
    }
};

QTEST_GUILESS_MAIN(TestDevices)
#include "tst_devices.moc"
