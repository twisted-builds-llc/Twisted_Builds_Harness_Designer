// SPDX-License-Identifier: GPL-3.0-or-later
#include "io/FileFormat.h"
#include "io/HarnessJson.h"
#include "model/Library.h"
#include "io/TbhFile.h"
#include "io/ZipArchive.h"
#include "model/Harness.h"

#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTemporaryDir>
#include <QTest>

using namespace tbh;
using namespace Qt::StringLiterals;

namespace {

// A small harness touching every model field and every wire-end variant.
Harness sampleHarness()
{
    Harness h;
    h.info = {u"Test harness"_s, u"Line one\nLine two"_s, u"TH-100"_s, u"B"_s, u"Bench"_s, Units::Inches};
    h.settings.packingFactor = 0.75;
    h.settings.serviceLoopPercent = 2.5;
    h.settings.stripAllowanceMm = {{EndType::Pin, 6.0}, {EndType::RingTerminal, 8.5}};
    h.settings.lengthRoundingIncrementMm = 5.0;
    h.createdAt = QDateTime(QDate(2026, 1, 2), QTime(3, 4, 5, 678), QTimeZone::UTC);

    Connector ecu;
    ecu.id = u"c-ecu"_s;
    ecu.label = u"ECU-A"_s;
    ecu.partNumber = u"PN-1"_s;
    ecu.manufacturer = u"Maker"_s;
    ecu.gender = Gender::Female;
    ecu.backshellPartNumber = u"BS-1"_s;
    ecu.strainReliefPartNumber = u"TIE-4"_s;
    for (int i = 1; i <= 3; ++i) {
        Pin p;
        p.id = u"ecu-p%1"_s.arg(i);
        p.label = u"A%1"_s.arg(i);
        p.circuitText = u"Circuit %1"_s.arg(i);
        p.terminalPartNumber = u"T-1"_s;
        ecu.pins.push_back(p);
    }
    ecu.pins[2].isCavityPlug = true;
    ecu.pins[2].plugPartNumber = u"PLUG-1"_s;

    Connector sensor;
    sensor.id = u"c-sensor"_s;
    sensor.label = u"SENSOR"_s;
    sensor.gender = Gender::Male;
    sensor.pins.push_back(Pin{u"s-p1"_s, u"+"_s, u"5V"_s, {}, u"SEAL-1"_s, false, {}, u"note"_s, {}});
    sensor.factory = true;
    h.connectors = {ecu, sensor};

    h.splices.push_back(Splice{u"sp1"_s, u"S1"_s, u"SPL-1"_s, SchematicSymbol::Power, {}});

    Wire pinToPin;
    pinToPin.id = u"w1"_s;
    pinToPin.name = u"5V REF"_s;
    pinToPin.endA = PinRef{u"c-ecu"_s, u"ecu-p1"_s};
    pinToPin.endB = PinRef{u"c-sensor"_s, u"s-p1"_s};
    pinToPin.baseColor = u"RED"_s;
    pinToPin.stripeColor = u"#ffffff"_s;
    pinToPin.gauge = {20, GaugeSystem::Awg};
    pinToPin.lengthOverrideMm = 1234.5;
    pinToPin.routeSegmentIds = {u"seg1"_s};
    pinToPin.circuitId = u"C007"_s;

    Wire toSplice;
    toSplice.id = u"w2"_s;
    toSplice.endA = PinRef{u"c-ecu"_s, u"ecu-p2"_s};
    toSplice.endB = SpliceRef{u"sp1"_s};
    toSplice.baseColor = u"BLK"_s;
    toSplice.gauge = {0.5, GaugeSystem::Mm2};
    toSplice.factory = true;
    toSplice.leadB = WireLead::Left;

    Wire toRing;
    toRing.id = u"w3"_s;
    toRing.endA = SpliceRef{u"sp1"_s};
    toRing.endB = FreeEndRef{u"fe-ring"_s};
    toRing.baseColor = u"BLK"_s;
    toRing.leadA = WireLead::Right;
    h.wires = {pinToPin, toSplice, toRing};
    Cable cable;
    cable.id = u"cb1"_s;
    cable.label = u"CAN"_s;
    cable.wireIds = {u"w1"_s, u"w2"_s};
    cable.layLengthMm = 25.4;
    cable.shieldWireId = u"w3"_s;
    cable.source = CableSource::Bought;
    cable.partNumber = u"CBL-2C"_s;
    cable.jacketOdMm = 4.2;
    cable.notes = u"drain to ECU only"_s;
    h.cables = {cable};
    h.freeEnds = {FreeEnd{u"fe-ring"_s, FreeEndKind::RingTerminal, u"GND"_s, u"RING-M6"_s, SchematicSymbol::Ground},
                  FreeEnd{u"fe-cut"_s, FreeEndKind::Cut, {}, {}, {}}};

    h.layoutNodes = {
        LayoutNode{u"n1"_s, LayoutNodeType::Connector, u"c-ecu"_s, QPointF(0, 0), {}},
        LayoutNode{u"n2"_s, LayoutNodeType::Branch, {}, QPointF(100.25, -50), {}},
        LayoutNode{u"n3"_s, LayoutNodeType::Connector, u"c-sensor"_s, QPointF(300, 0), {}},
        LayoutNode{u"n4"_s, LayoutNodeType::Splice, u"sp1"_s, QPointF(150, 80), {}},
    };
    h.layoutSegments = {
        LayoutSegment{u"seg1"_s, u"n1"_s, u"n2"_s, 250.0, u"Trunk"_s, {}, SleevingCoverage::Full, std::nullopt, {}},
        LayoutSegment{u"seg2"_s, u"n2"_s, u"n3"_s, 0.1, {}, u"sleeve-x"_s, SleevingCoverage::Full, std::nullopt, {}},
        LayoutSegment{u"seg3"_s, u"n2"_s, u"n4"_s, 75.0, {}, {}, SleevingCoverage::Full, QPointF(0.5, -0.25), {}},
    };
    h.layoutSegments[1].addOnSleeving = true;
    LayoutAccessory label;
    label.id = u"acc1"_s;
    label.segmentId = u"seg1"_s;
    label.offsetMm = 50.8;
    label.text = u"ECU-A"_s;
    label.partNumber = u"LBL-1"_s;
    label.coverSleevingId = u"hs-clear"_s;
    label.coverLengthMm = 38.1;
    LayoutAccessory tie;
    tie.id = u"acc2"_s;
    tie.kind = AccessoryKind::Tie;
    tie.segmentId = u"seg3"_s;
    tie.notes = u"at the branch"_s;
    h.accessories = {label, tie};
    // Layout notes first: files list layout.json notes before schematic.json notes.
    h.notes = {Note{u"note1"_s, NoteCanvas::Layout, u"Signal is blue, not yellow"_s, QPointF(-40, 120.5), {}},
               Note{u"note2"_s, NoteCanvas::Schematic, u"Check ECU pinout rev B"_s, QPointF(500, -80), {}}};

    h.otherEntries[u"future.json"_s] = QByteArrayLiteral("{\"future\": true}\n");
    h.bomExtras = {BomExtra{u"x1"_s, u"TAPE-19"_s, u"Cloth tape"_s, 2.5, u"roll"_s, {}, {}}};
    // w3 was ticked before it had a length.
    h.cutMarks = {CutMark{u"w3"_s, std::nullopt}, CutMark{u"w1"_s, 812.8}};
    h.schematic.placements[u"c-ecu"_s] = SchematicPlacement{QPointF(10, 20), false, 40, {}};
    h.schematic.placements[u"sp1"_s] = SchematicPlacement{QPointF(-5.5, 7), true, 0, {}};
    h.schematic.placements[u"fe-ring"_s] = SchematicPlacement{QPointF(400, 0), false, 0, {}};
    return h;
}

io::ZipEntries readRaw(const QString &path)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return {};
    return io::readZip(file.readAll(), nullptr).value_or(io::ZipEntries{});
}

void writeRaw(const QString &path, const io::ZipEntries &entries)
{
    QFile file(path);
    QVERIFY(file.open(QIODevice::WriteOnly | QIODevice::Truncate));
    file.write(io::writeZip(entries, nullptr).value());
}

QByteArray toBytes(const QJsonObject &o)
{
    return QJsonDocument(o).toJson();
}

QByteArray toBytes(const QJsonArray &a)
{
    return QJsonDocument(a).toJson();
}

} // namespace

// #16: no wire's "premade" object carries "accessories" (written only when true).
bool wires_has_accessories(const QJsonArray &wires)
{
    for (const QJsonValue &w : wires)
        if (w.toObject()[u"premade"].toObject().contains(u"accessories"_s))
            return true;
    return false;
}

class TestTbhFile : public QObject
{
    Q_OBJECT

private:
    QTemporaryDir m_dir;
    QString path(const QString &name) const { return m_dir.filePath(name); }

    // Writes the sample, applies `edit` to the raw entries, and returns the read error.
    template<typename Edit>
    QString readErrorAfter(Edit edit)
    {
        const QString file = path(u"edited.tbh"_s);
        if (!io::writeTbhFile(file, sampleHarness(), nullptr))
            return u"<write failed>"_s;
        io::ZipEntries entries = readRaw(file);
        edit(entries);
        writeRaw(file, entries);
        QString error;
        if (io::readTbhFile(file, &error))
            return {};
        return error;
    }

private slots:
    void roundTripPreservesEverything()
    {
        const Harness original = sampleHarness();
        const QString file = path(u"round.tbh"_s);
        QString error;
        QVERIFY2(io::writeTbhFile(file, original, &error), qPrintable(error));

        const auto loaded = io::readTbhFile(file, &error);
        QVERIFY2(loaded, qPrintable(error));
        QVERIFY(loaded->info == original.info);
        QVERIFY(loaded->settings == original.settings);
        QCOMPARE(loaded->createdAt, original.createdAt);
        QVERIFY(loaded->connectors == original.connectors);
        QVERIFY(loaded->wires == original.wires);
        QVERIFY(loaded->cables == original.cables);
        QVERIFY(loaded->splices == original.splices);
        QVERIFY(loaded->layoutNodes == original.layoutNodes);
        QVERIFY(loaded->layoutSegments == original.layoutSegments);
        QVERIFY(loaded->accessories == original.accessories);
        QVERIFY(loaded->notes == original.notes);
        QVERIFY(loaded->otherEntries == original.otherEntries);
        QVERIFY(loaded->schematic == original.schematic);
        QVERIFY(loaded->bomExtras == original.bomExtras);
        QVERIFY(*loaded == original);
    }

    void manifestContents()
    {
        const QString file = path(u"manifest.tbh"_s);
        QVERIFY(io::writeTbhFile(file, sampleHarness(), nullptr));
        const io::ZipEntries entries = readRaw(file);
        const QJsonObject manifest =
            QJsonDocument::fromJson(entries.at(QString(io::kManifestEntry))).object();
        QCOMPARE(manifest.value(u"schemaVersion").toInt(), io::kSchemaVersion);
        QCOMPARE(manifest.value(u"appVersion").toString(), QStringLiteral(TBH_APP_VERSION));
        QCOMPARE(manifest.value(u"createdAt").toString(), u"2026-01-02T03:04:05.678Z"_s);
        QVERIFY(QDateTime::fromString(manifest.value(u"modifiedAt").toString(), Qt::ISODateWithMs)
                    .isValid());
    }

    void missingCreatedAtIsFilledOnSave()
    {
        Harness h = sampleHarness();
        h.createdAt = {};
        const QString file = path(u"created.tbh"_s);
        QVERIFY(io::writeTbhFile(file, h, nullptr));
        const auto loaded = io::readTbhFile(file, nullptr);
        QVERIFY(loaded);
        QVERIFY(loaded->createdAt.isValid());
    }

    void serializationIsStable()
    {
        // Same model -> identical bytes; read + re-serialize -> identical bytes.
        const Harness h = sampleHarness();
        const io::ZipEntries first = io::serializeHarness(h);
        QVERIFY(first == io::serializeHarness(h));
        const auto reread = io::deserializeHarness(first, nullptr);
        QVERIFY(reread);
        QVERIFY(io::serializeHarness(*reread) == first);
    }

    void unknownKeysAndEntriesArePreserved()
    {
        const QString file = path(u"unknown.tbh"_s);
        QVERIFY(io::writeTbhFile(file, sampleHarness(), nullptr));
        io::ZipEntries entries = readRaw(file);

        QJsonObject harness = QJsonDocument::fromJson(entries.at(u"harness.json"_s)).object();
        harness[u"futureHarnessKey"] = 42;
        entries[u"harness.json"_s] = toBytes(harness);

        QJsonArray connectors = QJsonDocument::fromJson(entries.at(u"connectors.json"_s)).array();
        QJsonObject ecu = connectors[0].toObject();
        ecu[u"futureConnectorKey"] = u"x"_s;
        QJsonArray pins = ecu[u"pins"].toArray();
        QJsonObject pin = pins[0].toObject();
        pin[u"futurePinKey"] = true;
        pins[0] = pin;
        ecu[u"pins"] = pins;
        connectors[0] = ecu;
        entries[u"connectors.json"_s] = toBytes(connectors);
        entries[u"future/thing.bin"_s] = QByteArrayLiteral("\x00\x01\x02");
        writeRaw(file, entries);

        QString error;
        const auto loaded = io::readTbhFile(file, &error);
        QVERIFY2(loaded, qPrintable(error));
        QCOMPARE(loaded->extra.value(u"futureHarnessKey").toInt(), 42);
        QCOMPARE(loaded->connectors[0].extra.value(u"futureConnectorKey").toString(), u"x"_s);
        QCOMPARE(loaded->connectors[0].pins[0].extra.value(u"futurePinKey").toBool(), true);

        // Survives a second save.
        QVERIFY(io::writeTbhFile(file, *loaded, nullptr));
        const io::ZipEntries resaved = readRaw(file);
        QVERIFY(resaved.at(u"harness.json"_s).contains("futureHarnessKey"));
        QVERIFY(resaved.at(u"connectors.json"_s).contains("futureConnectorKey"));
        QVERIFY(resaved.at(u"connectors.json"_s).contains("futurePinKey"));
        QCOMPARE(resaved.at(u"future/thing.bin"_s), QByteArrayLiteral("\x00\x01\x02"));
        QCOMPARE(resaved.at(u"future.json"_s), QByteArrayLiteral("{\"future\": true}\n"));
    }

    void newerSchemaIsRejected()
    {
        const QString error = readErrorAfter([](io::ZipEntries &e) {
            e[QString(io::kManifestEntry)] = toBytes(QJsonObject{{u"schemaVersion"_s, 99}});
        });
        QVERIFY(error.contains(u"99"));
    }

    void invalidSchemaVersionIsRejected()
    {
        QVERIFY(!readErrorAfter([](io::ZipEntries &e) {
                     e[QString(io::kManifestEntry)] = toBytes(QJsonObject{{u"schemaVersion"_s, 0}});
                 }).isEmpty());
        QVERIFY(!readErrorAfter([](io::ZipEntries &e) {
                     e[QString(io::kManifestEntry)] = QByteArrayLiteral("{}");
                 }).isEmpty());
    }

    void missingManifestIsRejected()
    {
        QVERIFY(!readErrorAfter([](io::ZipEntries &e) { e.erase(QString(io::kManifestEntry)); })
                     .isEmpty());
    }

    void notAZipIsRejected()
    {
        const QString file = path(u"garbage.tbh"_s);
        QFile f(file);
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write("definitely not a zip file");
        f.close();
        QString error;
        QVERIFY(!io::readTbhFile(file, &error));
        QVERIFY(!error.isEmpty());
    }

    void missingFileIsRejected()
    {
        QString error;
        QVERIFY(!io::readTbhFile(path(u"does-not-exist.tbh"_s), &error));
        QVERIFY(!error.isEmpty());
    }

    void invalidJsonIsRejected()
    {
        const QString error = readErrorAfter(
            [](io::ZipEntries &e) { e[u"wires.json"_s] = QByteArrayLiteral("[{"); });
        QVERIFY(error.contains(u"wires.json"));
    }

    void wrongFieldTypeReportsLocation()
    {
        const QString error = readErrorAfter([](io::ZipEntries &e) {
            QJsonArray connectors = QJsonDocument::fromJson(e.at(u"connectors.json"_s)).array();
            QJsonObject c = connectors[1].toObject();
            QJsonArray pins = c[u"pins"].toArray();
            QJsonObject p = pins[0].toObject();
            p[u"label"] = 7;
            pins[0] = p;
            c[u"pins"] = pins;
            connectors[1] = c;
            e[u"connectors.json"_s] = toBytes(connectors);
        });
        QVERIFY2(error.contains(u"connectors[1].pins[0]") && error.contains(u"label"),
                 qPrintable(error));
    }

    void danglingReferencesAreRejected()
    {
        auto withWire = [this](auto edit) {
            return readErrorAfter([&](io::ZipEntries &e) {
                QJsonArray wires = QJsonDocument::fromJson(e.at(u"wires.json"_s)).array();
                QJsonObject w = wires[0].toObject();
                edit(w);
                wires[0] = w;
                e[u"wires.json"_s] = toBytes(wires);
            });
        };
        QVERIFY(withWire([](QJsonObject &w) {
                    w[u"endA"] = QJsonObject{{u"type"_s, u"pin"_s},
                                             {u"connectorId"_s, u"nope"_s},
                                             {u"pinId"_s, u"ecu-p1"_s}};
                }).contains(u"nope"));
        QVERIFY(withWire([](QJsonObject &w) {
                    w[u"endA"] = QJsonObject{{u"type"_s, u"pin"_s},
                                             {u"connectorId"_s, u"c-ecu"_s},
                                             {u"pinId"_s, u"nope"_s}};
                }).contains(u"nope"));
        QVERIFY(withWire([](QJsonObject &w) {
                    w[u"endB"] = QJsonObject{{u"type"_s, u"splice"_s}, {u"spliceId"_s, u"nope"_s}};
                }).contains(u"nope"));
        QVERIFY(withWire([](QJsonObject &w) {
                    w[u"endB"] = QJsonObject{{u"type"_s, u"free"_s}, {u"freeEndId"_s, u"nope"_s}};
                }).contains(u"nope"));
        QVERIFY(withWire([](QJsonObject &w) {
                    w[u"routeSegmentIds"] = QJsonArray{u"nope"_s};
                }).contains(u"nope"));
        // An accessory on a missing segment.
        QVERIFY(readErrorAfter([](io::ZipEntries &e) {
                    QJsonObject layout = QJsonDocument::fromJson(e.at(u"layout.json"_s)).object();
                    QJsonArray accessories = layout[u"accessories"].toArray();
                    QJsonObject a = accessories[0].toObject();
                    a[u"segmentId"] = u"nope"_s;
                    accessories[0] = a;
                    layout[u"accessories"] = accessories;
                    e[u"layout.json"_s] = toBytes(layout);
                }).contains(u"acc1"));
    }

    // Cables must name at least two existing wires, each once; a shield wire belongs to one
    // cable and is never a conductor.
    void cablesAreCheckedOnLoad()
    {
        auto withCables = [this](auto edit) {
            return readErrorAfter([&](io::ZipEntries &e) {
                QJsonArray cables = QJsonDocument::fromJson(e.at(u"cables.json"_s)).array();
                edit(cables);
                e[u"cables.json"_s] = toBytes(cables);
            });
        };
        auto withFirst = [&](auto edit) {
            return withCables([&](QJsonArray &cables) {
                QJsonObject c = cables[0].toObject();
                edit(c);
                cables[0] = c;
            });
        };
        QVERIFY(withFirst([](QJsonObject &c) { c[u"wireIds"] = QJsonArray{u"w1"_s, u"nope"_s}; }).contains(u"nope"));
        QVERIFY(withFirst([](QJsonObject &c) { c[u"wireIds"] = QJsonArray{u"w1"_s}; }).contains(u"cb1"));
        QVERIFY(withFirst([](QJsonObject &c) { c[u"wireIds"] = QJsonArray{u"w1"_s, u"w1"_s}; }).contains(u"w1"));
        QVERIFY(withFirst([](QJsonObject &c) { c[u"shieldWireId"] = u"nope"_s; }).contains(u"nope"));
        QVERIFY(withFirst([](QJsonObject &c) { c[u"jacketOdMm"] = 0; }).contains(u"cb1"));
        // The shield as a conductor of another cable.
        QVERIFY(withCables([](QJsonArray &cables) {
                    QJsonObject other = cables[0].toObject();
                    other[u"id"] = u"cb2"_s;
                    other[u"wireIds"] = QJsonArray{u"w1"_s, u"w3"_s};
                    other[u"shieldWireId"] = QString();
                    cables.append(other);
                }).contains(u"w3"));
        // The same shield on two cables.
        QVERIFY(withCables([](QJsonArray &cables) {
                    QJsonObject other = cables[0].toObject();
                    other[u"id"] = u"cb2"_s;
                    cables.append(other);
                }).contains(u"w3"));
        // A wire in two cables as a conductor is fine (two pairs under one shield).
        QVERIFY(withCables([](QJsonArray &cables) {
                    QJsonObject other = cables[0].toObject();
                    other[u"id"] = u"cb2"_s;
                    other[u"shieldWireId"] = QString();
                    cables.append(other);
                }).isEmpty());
    }

    // Schema 3 had no cables.json and wrote "conductorKind": "single" on wires. Such a file
    // opens with no cables, and the retired key is not carried along as an unknown field.
    void schemaV3OpensWithoutCables()
    {
        const QString file = path(u"v3.tbh"_s);
        QVERIFY(io::writeTbhFile(file, sampleHarness(), nullptr));
        io::ZipEntries e = readRaw(file);
        QJsonObject manifest = QJsonDocument::fromJson(e.at(u"manifest.json"_s)).object();
        manifest[u"schemaVersion"] = 3;
        e[u"manifest.json"_s] = toBytes(manifest);
        e.erase(u"cables.json"_s);
        QJsonArray wires = QJsonDocument::fromJson(e.at(u"wires.json"_s)).array();
        for (qsizetype i = 0; i < wires.size(); ++i) {
            QJsonObject wire = wires[i].toObject();
            wire[u"conductorKind"] = u"single"_s;
            wires[i] = wire;
        }
        e[u"wires.json"_s] = toBytes(wires);
        writeRaw(file, e);

        QString error;
        const auto loaded = io::readTbhFile(file, &error);
        QVERIFY2(loaded, qPrintable(error));
        QVERIFY(loaded->cables.empty());
        QVERIFY(!loaded->wires[0].extra.contains(u"conductorKind"));
        const io::ZipEntries saved = io::serializeHarness(*loaded);
        QVERIFY(!saved.at(u"wires.json"_s).contains("conductorKind"));
    }

    // Schema 4 had no protection layers: a v4 file opens unchanged and saves as schema 5.
    void schemaV4Opens()
    {
        const QString file = path(u"v4.tbh"_s);
        QVERIFY(io::writeTbhFile(file, sampleHarness(), nullptr));
        io::ZipEntries e = readRaw(file);
        QJsonObject manifest = QJsonDocument::fromJson(e.at(u"manifest.json"_s)).object();
        manifest[u"schemaVersion"] = 4;
        e[u"manifest.json"_s] = toBytes(manifest);
        writeRaw(file, e);
        QString error;
        const auto loaded = io::readTbhFile(file, &error);
        QVERIFY2(loaded, qPrintable(error));
        QCOMPARE(io::kSchemaVersion, 5);
        QVERIFY(std::all_of(loaded->layoutSegments.begin(), loaded->layoutSegments.end(),
                            [](const LayoutSegment &s) { return s.protectionLayers.empty(); }));
        QVERIFY(!io::serializeHarness(*loaded).at(u"layout.json"_s).contains("protectionLayers"));
    }

    // Schema 2 had no plug part number: a cavity plug's part number was typed in the seal
    // column. Opening such a file moves it to plugPartNumber; other pins keep their seals.
    // Schema 2 wires had no circuit id; they are numbered C001 upwards.
    void schemaV2PlugsAndCircuitIdsAreMigrated()
    {
        const QString file = path(u"v2.tbh"_s);
        QVERIFY(io::writeTbhFile(file, sampleHarness(), nullptr));
        io::ZipEntries e = readRaw(file);
        QJsonObject manifest = QJsonDocument::fromJson(e.at(u"manifest.json"_s)).object();
        manifest[u"schemaVersion"] = 2;
        e[u"manifest.json"_s] = toBytes(manifest);
        QJsonArray connectors = QJsonDocument::fromJson(e.at(u"connectors.json"_s)).array();
        QJsonObject ecu = connectors[0].toObject();
        QJsonArray pins = ecu[u"pins"].toArray();
        for (qsizetype i = 0; i < pins.size(); ++i) {
            QJsonObject pin = pins[i].toObject();
            pin.remove(u"plugPartNumber");
            if (i == 2)
                pin[u"sealPartNumber"] = u"PLUG-1"_s; // plug pin (isCavityPlug)
            pins[i] = pin;
        }
        ecu[u"pins"] = pins;
        connectors[0] = ecu;
        e[u"connectors.json"_s] = toBytes(connectors);
        QJsonArray wires = QJsonDocument::fromJson(e.at(u"wires.json"_s)).array();
        for (qsizetype i = 0; i < wires.size(); ++i) {
            QJsonObject wire = wires[i].toObject();
            wire.remove(u"circuitId");
            wires[i] = wire;
        }
        e[u"wires.json"_s] = toBytes(wires);
        writeRaw(file, e);

        QString error;
        const auto loaded = io::readTbhFile(file, &error);
        QVERIFY2(loaded, qPrintable(error));
        const Connector &c = loaded->connectors[0];
        QVERIFY(c.pins[2].isCavityPlug);
        QCOMPARE(c.pins[2].plugPartNumber, u"PLUG-1"_s);
        QVERIFY(c.pins[2].sealPartNumber.isEmpty());
        // Schema 3 also numbers the wires in file order.
        QVERIFY(loaded->wires.size() >= 2);
        QCOMPARE(loaded->wires[0].circuitId, u"C001"_s);
        QCOMPARE(loaded->wires[1].circuitId, u"C002"_s);
        // The sensor's ordinary pin keeps its seal.
        QCOMPARE(loaded->connectors[1].pins[0].sealPartNumber, u"SEAL-1"_s);
        QVERIFY(loaded->connectors[1].pins[0].plugPartNumber.isEmpty());
    }

    // Schema 1 kept free ends inside wires.json; opening such a file moves each into
    // freeEnds.json with its schematic placement and layout node.
    void schemaV1FreeEndsAreMigrated()
    {
        const QString file = path(u"v1.tbh"_s);
        QVERIFY(io::writeTbhFile(file, sampleHarness(), nullptr));
        io::ZipEntries e = readRaw(file);
        QJsonObject manifest = QJsonDocument::fromJson(e.at(u"manifest.json"_s)).object();
        manifest[u"schemaVersion"] = 1;
        e[u"manifest.json"_s] = toBytes(manifest);
        e.erase(u"freeEnds.json"_s);
        QJsonArray wires = QJsonDocument::fromJson(e.at(u"wires.json"_s)).array();
        QJsonObject w3 = wires[2].toObject();
        w3[u"endB"] = QJsonObject{{u"type"_s, u"free"_s},
                                  {u"kind"_s, u"ringTerminal"_s},
                                  {u"terminalPartNumber"_s, u"RING-M6"_s},
                                  {u"label"_s, u"GND"_s}};
        wires[2] = w3;
        e[u"wires.json"_s] = toBytes(wires);
        QJsonObject schematic = QJsonDocument::fromJson(e.at(u"schematic.json"_s)).object();
        QJsonObject placements = schematic[u"placements"].toObject();
        placements[u"w3/b"] = placements.take(u"fe-ring");
        schematic[u"placements"] = placements;
        e[u"schematic.json"_s] = toBytes(schematic);
        QJsonObject layout = QJsonDocument::fromJson(e.at(u"layout.json"_s)).object();
        QJsonArray nodes = layout[u"nodes"].toArray();
        nodes.append(QJsonObject{{u"id"_s, u"n5"_s}, {u"type"_s, u"eyelet"_s}, {u"refId"_s, u"w3/b"_s},
                                 {u"position"_s, QJsonObject{{u"x"_s, 0}, {u"y"_s, 0}}}});
        layout[u"nodes"] = nodes;
        e[u"layout.json"_s] = toBytes(layout);
        writeRaw(file, e);

        QString error;
        const auto loaded = io::readTbhFile(file, &error);
        QVERIFY2(loaded, qPrintable(error));
        QCOMPARE(loaded->freeEnds.size(), size_t(1));
        const FreeEnd &ring = loaded->freeEnds[0];
        QCOMPARE(ring.kind, FreeEndKind::RingTerminal);
        QCOMPARE(ring.label, u"GND"_s);
        QCOMPARE(ring.terminalPartNumber, u"RING-M6"_s);
        QCOMPARE(std::get<FreeEndRef>(loaded->wires[2].endB).freeEndId, ring.id);
        QCOMPARE(loaded->schematic.placements.at(ring.id).position, QPointF(400, 0));
        QCOMPARE(loaded->layoutNodes.back().refId, ring.id);
    }

    void duplicateIdsAreRejected()
    {
        const QString error = readErrorAfter([](io::ZipEntries &e) {
            QJsonArray splices = QJsonDocument::fromJson(e.at(u"splices.json"_s)).array();
            splices.append(splices[0]);
            e[u"splices.json"_s] = toBytes(splices);
        });
        QVERIFY2(error.contains(u"sp1"), qPrintable(error));
    }

    // Files written before curved segments and notes still load: straight, no notes.
    void layoutWithoutBendsOrNotesLoads()
    {
        const QString file = path(u"old-layout.tbh"_s);
        QVERIFY(io::writeTbhFile(file, sampleHarness(), nullptr));
        io::ZipEntries entries = readRaw(file);
        QJsonObject layout = QJsonDocument::fromJson(entries.at(u"layout.json"_s)).object();
        layout.remove(u"notes"_s);
        QJsonArray segments = layout[u"segments"].toArray();
        QJsonObject seg3 = segments[2].toObject();
        QVERIFY(seg3.contains(u"bend"_s));
        seg3.remove(u"bend"_s);
        segments[2] = seg3;
        layout[u"segments"] = segments;
        entries[u"layout.json"_s] = QJsonDocument(layout).toJson();
        QJsonObject schematic = QJsonDocument::fromJson(entries.at(u"schematic.json"_s)).object();
        schematic.remove(u"notes"_s);
        entries[u"schematic.json"_s] = QJsonDocument(schematic).toJson();
        writeRaw(file, entries);
        QString error;
        const auto loaded = io::readTbhFile(file, &error);
        QVERIFY2(loaded, qPrintable(error));
        QVERIFY(loaded->notes.empty());
        QVERIFY(!loaded->layoutSegments[2].bend);
    }

    // Each canvas file holds its own notes; the canvas comes from the file.
    void notesAreSavedWithTheirCanvas()
    {
        const io::ZipEntries entries = io::serializeHarness(sampleHarness());
        const QJsonArray layoutNotes =
            QJsonDocument::fromJson(entries.at(u"layout.json"_s)).object()[u"notes"].toArray();
        const QJsonArray schematicNotes =
            QJsonDocument::fromJson(entries.at(u"schematic.json"_s)).object()[u"notes"].toArray();
        QCOMPARE(layoutNotes.size(), 1);
        QCOMPARE(layoutNotes[0].toObject()[u"id"].toString(), u"note1"_s);
        QCOMPARE(schematicNotes.size(), 1);
        QCOMPARE(schematicNotes[0].toObject()[u"id"].toString(), u"note2"_s);
        QVERIFY(!schematicNotes[0].toObject().contains(u"canvas"_s));
        const auto loaded = io::deserializeHarness(entries, nullptr);
        QVERIFY(loaded);
        QCOMPARE(loaded->notes[1].canvas, NoteCanvas::Schematic);
    }

    // #27 / #28: tools and pictures of library parts, embedded with the parts the harness uses.
    void toolsAndPicturesRoundTrip()
    {
        Library library;
        ConnectorPart housing;
        housing.partNumber = u"H1"_s;
        housing.cavityLabels = {u"1"_s};
        PinPart terminal;
        terminal.partNumber = u"T1"_s;
        library.connectorParts = {housing};
        library.pinParts = {terminal};
        const QByteArray plain = io::serializeLibrary(library);
        QVERIFY(!plain.contains("viewImage"));
        QVERIFY(!plain.contains("tools"));
        library.connectorParts[0].viewImage = QByteArray::fromHex("89504e470d0a1a0a00ff");
        library.pinParts[0].tools = {u"AF8"_s, u"TH474 (BK)"_s, {}, {}};
        QString error;
        const auto read = io::deserializeLibrary(io::serializeLibrary(library), &error);
        QVERIFY2(read, qPrintable(error));
        QCOMPARE(*read, library);
        Harness h = sampleHarness();
        h.connectors[0].partNumber = u"H1"_s;
        QCOMPARE(usedLibraryEntries(h, library).connectorParts.at(0).viewImage, library.connectorParts[0].viewImage);
    }

    // #21: written only when there is a history, read back in order.
    void revisionHistoryRoundTrip()
    {
        Harness h = sampleHarness();
        auto harnessJson = [](const Harness &from) {
            return QJsonDocument::fromJson(io::serializeHarness(from).at(u"harness.json"_s)).object();
        };
        QVERIFY(!harnessJson(h).contains(u"revisions"_s));
        h.info.revisions = {{u"A"_s, u"init"_s, u"MEH"_s, u"2025-03-31"_s},
                            {u"B"_s, u"reversed wiring on connector 2"_s, {}, u"spring"_s}};
        const auto loaded = io::deserializeHarness(io::serializeHarness(h), nullptr);
        QVERIFY(loaded);
        QCOMPARE(loaded->info, h.info);
        QVERIFY(!loaded->extra.contains(u"revisions"_s)); // known, not kept as an unknown key
        Harness cleared = *loaded;
        cleared.info.revisions.clear();
        QVERIFY(!harnessJson(cleared).contains(u"revisions"_s));
        io::ZipEntries broken = io::serializeHarness(h);
        QJsonObject bad = harnessJson(h);
        bad[u"revisions"] = QJsonArray{QJsonObject{{u"revision"_s, 3}}};
        broken[u"harness.json"_s] = QJsonDocument(bad).toJson();
        QString error;
        QVERIFY(!io::deserializeHarness(broken, &error));
        QVERIFY2(error.contains(u"revisions[0]"_s), qPrintable(error));
    }

    void nextRevisions()
    {
        const std::pair<QString, QString> steps[] = {
            {u""_s, u"A"_s},      {u"A"_s, u"B"_s},         {u"Z"_s, u"AA"_s},  {u"AZ"_s, u"BA"_s},
            {u"c"_s, u"d"_s},     {u"9"_s, u"10"_s},        {u"1.09"_s, u"1.10"_s},
            {u"Rev C"_s, u"Rev D"_s}, {u" B "_s, u"C"_s},   {u"A1"_s, u"A2"_s}, {u"draft"_s, u""_s},
            {u"B-"_s, u""_s}};
        for (const auto &[from, to] : steps)
            QCOMPARE(nextRevision(from), to);
    }

    void copyrightOwnerRoundTrip()
    {
        // Phase 9 D: written only when set (files without it are as before), read back.
        Harness h = sampleHarness();
        QVERIFY(!QJsonDocument::fromJson(io::serializeHarness(h).at(u"harness.json"_s)).object()
                     .contains(u"copyrightOwner"_s));
        h.info.copyrightOwner = u"Shop A"_s;
        const io::ZipEntries entries = io::serializeHarness(h);
        QCOMPARE(QJsonDocument::fromJson(entries.at(u"harness.json"_s)).object()[u"copyrightOwner"].toString(),
                 u"Shop A"_s);
        const auto loaded = io::deserializeHarness(entries, nullptr);
        QVERIFY(loaded);
        QCOMPARE(loaded->info.copyrightOwner, u"Shop A"_s);
        QVERIFY(loaded->extra.isEmpty() || !loaded->extra.contains(u"copyrightOwner"_s));
        Harness cleared = *loaded;
        cleared.info.copyrightOwner.clear();
        QVERIFY(!QJsonDocument::fromJson(io::serializeHarness(cleared).at(u"harness.json"_s)).object()
                     .contains(u"copyrightOwner"_s));
    }

    // #12: a layout note can be a flag note: "flag": true, written only when set, and only on
    // layout notes (a schematic note never is one).
    void flagNotesRoundTrip()
    {
        Harness h = sampleHarness();
        QVERIFY(!QJsonDocument::fromJson(io::serializeHarness(h).at(u"layout.json"_s)).object()[u"notes"]
                     .toArray()[0].toObject().contains(u"flag"_s));
        h.notes[0].flag = true; // layout note1
        h.notes[1].flag = true; // schematic note2: not written
        const io::ZipEntries entries = io::serializeHarness(h);
        QCOMPARE(QJsonDocument::fromJson(entries.at(u"layout.json"_s)).object()[u"notes"].toArray()[0].toObject()[u"flag"],
                 QJsonValue(true));
        QVERIFY(!QJsonDocument::fromJson(entries.at(u"schematic.json"_s)).object()[u"notes"].toArray()[0].toObject()
                     .contains(u"flag"_s));
        const auto loaded = io::deserializeHarness(entries, nullptr);
        QVERIFY(loaded);
        QVERIFY(loaded->notes[0].flag);
        QVERIFY(!loaded->notes[1].flag);
        QVERIFY(loaded->notes[0].extra.isEmpty());
    }

    // #12: the connectors a flag note points at. Written only when it points at any; one that
    // is gone (deleted by 0.1.3, which keeps the ids as an unknown key) is dropped on load.
    void flagNotePointersRoundTrip()
    {
        Harness h = sampleHarness();
        auto noteJson = [](const Harness &harness) {
            return QJsonDocument::fromJson(io::serializeHarness(harness).at(u"layout.json"_s)).object()[u"notes"]
                .toArray()[0].toObject();
        };
        h.notes[0].flag = true;
        QVERIFY(!noteJson(h).contains(u"connectorIds"_s));
        const QString id = h.connectors[0].id;
        h.notes[0].connectorIds = {id};
        QCOMPARE(noteJson(h)[u"connectorIds"], QJsonValue(QJsonArray{id}));
        auto loaded = io::deserializeHarness(io::serializeHarness(h), nullptr);
        QVERIFY(loaded);
        QCOMPARE(loaded->notes[0], h.notes[0]);
        h.notes[0].connectorIds = {u"gone"_s, id};
        QString error;
        loaded = io::deserializeHarness(io::serializeHarness(h), &error);
        QVERIFY2(loaded, qPrintable(error));
        QCOMPARE(loaded->notes[0].connectorIds, std::vector<QString>{id});
        h.notes[0].flag = false; // a plain note points at nothing
        QVERIFY(!noteJson(h).contains(u"connectorIds"_s));
    }

    void schematicSymbolsAreWrittenOnlyWhenSet()
    {
        // Sample: ring terminal fe-ring is a ground, cut end fe-cut has no symbol, splice sp1
        // is a power point.
        const io::ZipEntries entries = io::serializeHarness(sampleHarness());
        const QJsonArray freeEnds = QJsonDocument::fromJson(entries.at(u"freeEnds.json"_s)).array();
        QCOMPARE(freeEnds[0].toObject()[u"symbol"].toString(), u"ground"_s);
        QVERIFY(!freeEnds[1].toObject().contains(u"symbol"_s));
        const QJsonArray splices = QJsonDocument::fromJson(entries.at(u"splices.json"_s)).array();
        QCOMPARE(splices[0].toObject()[u"symbol"].toString(), u"power"_s);

        // An unknown symbol is an error, not silently dropped.
        const QString error = readErrorAfter([](io::ZipEntries &e) {
            QJsonArray array = QJsonDocument::fromJson(e[u"freeEnds.json"_s]).array();
            QJsonObject end = array[0].toObject();
            end[u"symbol"] = u"lightning"_s;
            array[0] = end;
            e[u"freeEnds.json"_s] = QJsonDocument(array).toJson();
        });
        QVERIFY2(error.contains(u"lightning"_s), qPrintable(error));
    }

    // #16 pre-made parts (Phase 12 step 1): optional keys, written only when set, so files
    // without pre-made parts are byte-for-byte as before:
    //   harness.json   "premade": "pigtail" | "patchCord"  (an assembly saved as a pre-made part)
    //   connector      "premade": {"partNumber", "instance"}
    //   wire           "premade": {...} and "crimpedEnds": {"A": contact, "B": contact}
    void premadeRoundTrip()
    {
        Harness h = sampleHarness();
        const io::ZipEntries plain = io::serializeHarness(h);
        auto json = [](const io::ZipEntries &e, const QString &entry) { return QJsonDocument::fromJson(e.at(entry)); };
        QVERIFY(!json(plain, u"harness.json"_s).object().contains(u"premade"_s));
        for (const QJsonValue &c : json(plain, u"connectors.json"_s).array())
            QVERIFY(!c.toObject().contains(u"premade"_s));
        for (const QJsonValue &w : json(plain, u"wires.json"_s).array()) {
            QVERIFY(!w.toObject().contains(u"premade"_s));
            QVERIFY(!w.toObject().contains(u"crimpedEnds"_s));
        }

        h.info.premade = PremadeKind::Pigtail;
        h.info.premadeIncludes.accessories = true; // D12-4
        h.connectors[0].premade = PremadeTag{u"PT-DT04-2"_s, u"inst1"_s, PremadeIncludes{true, true, false, true, false}, 3};
        h.wires[0].premade = PremadeTag{u"PT-DT04-2"_s, u"inst1"_s};
        h.wires[0].crimpA = u""_s;          // on the pigtail's pin: its terminal part number
        h.wires[1].premade = PremadeTag{u"PC-12"_s, u"inst2"_s};
        h.wires[1].crimpA = u"0460-202-16141"_s;
        h.wires[1].crimpB = u"0462-201-16141"_s;
        const io::ZipEntries entries = io::serializeHarness(h);
        QCOMPARE(json(entries, u"harness.json"_s).object()[u"premade"].toString(), u"pigtail"_s);
        const QJsonObject c0 = json(entries, u"connectors.json"_s).array()[0].toObject();
        QCOMPARE(c0[u"premade"].toObject(), (QJsonObject{{u"partNumber"_s, u"PT-DT04-2"_s}, {u"instance"_s, u"inst1"_s},
                                                          {u"accessories"_s, true}, {u"pieces"_s, 3}}));
        QVERIFY(!json(entries, u"wires.json"_s).array()[0].toObject()[u"premade"].toObject().contains(u"pieces"_s)); // 0
        QCOMPARE(json(entries, u"harness.json"_s).object()[u"premadeAccessories"], QJsonValue(true));
        QVERIFY(!wires_has_accessories(json(entries, u"wires.json"_s).array()));
        QVERIFY(!json(entries, u"connectors.json"_s).array()[1].toObject().contains(u"premade"_s));
        const QJsonArray wires = json(entries, u"wires.json"_s).array();
        QCOMPARE(wires[0].toObject()[u"crimpedEnds"].toObject(), (QJsonObject{{u"A"_s, u""_s}}));
        QCOMPARE(wires[1].toObject()[u"crimpedEnds"].toObject(),
                 (QJsonObject{{u"A"_s, u"0460-202-16141"_s}, {u"B"_s, u"0462-201-16141"_s}}));
        QCOMPARE(wires[1].toObject()[u"premade"].toObject()[u"partNumber"].toString(), u"PC-12"_s);

        const auto loaded = io::deserializeHarness(entries, nullptr);
        QVERIFY(loaded);
        QCOMPARE(loaded->info.premade, PremadeKind::Pigtail);
        QVERIFY(loaded->info.premadeIncludes.accessories);
        QCOMPARE(loaded->connectors[0].premade, h.connectors[0].premade);
        QVERIFY(!loaded->connectors[1].premade.isSet());
        QCOMPARE(loaded->wires[0].crimpA, std::optional<QString>(u""_s));
        QCOMPARE(loaded->wires[0].crimpB, std::nullopt);
        QCOMPARE(loaded->wires[1].crimpB, std::optional<QString>(u"0462-201-16141"_s));
        QCOMPARE(loaded->wires[1].premade, h.wires[1].premade);
        QVERIFY(!wires[0].toObject().contains(u"trimToMm"_s)); // only when typed
        // Not kept twice (as a field and in `extra`).
        QVERIFY(!loaded->connectors[0].extra.contains(u"premade"_s));
        QVERIFY(!loaded->wires[1].extra.contains(u"crimpedEnds"_s));
        QVERIFY(!loaded->extra.contains(u"premade"_s));
        QCOMPARE(io::serializeHarness(*loaded), entries); // stable
        {   // Trim to (per placed lead): "trimToMm", only when typed, and back.
            Harness trimmed = h;
            trimmed.wires[0].trimToMm = 650.5;
            const io::ZipEntries e = io::serializeHarness(trimmed);
            QCOMPARE(json(e, u"wires.json"_s).array()[0].toObject()[u"trimToMm"].toDouble(), 650.5);
            const auto back = io::deserializeHarness(e, nullptr);
            QVERIFY(back);
            QCOMPARE(back->wires[0].trimToMm, std::optional<double>(650.5));
            QVERIFY(!back->wires[0].extra.contains(u"trimToMm"_s));
        }

        // Cleared again: the keys go away.
        Harness cleared = *loaded;
        cleared.info.premade = PremadeKind::None;
        cleared.info.premadeIncludes.accessories = false;
        cleared.connectors[0].premade = {};
        for (Wire &w : cleared.wires) {
            w.premade = {};
            w.crimpA.reset();
            w.crimpB.reset();
        }
        QCOMPARE(io::serializeHarness(cleared), plain);

        // An unknown kind is an error, not silently dropped (like other enum keys).
        const QString error = readErrorAfter([](io::ZipEntries &e) {
            QJsonObject harness = QJsonDocument::fromJson(e[u"harness.json"_s]).object();
            harness[u"premade"] = u"bundle"_s;
            e[u"harness.json"_s] = QJsonDocument(harness).toJson();
        });
        QVERIFY2(error.contains(u"bundle"_s), qPrintable(error));
    }

    // #16 Included parts (design note 2026-12-22): Housing + Seals (the old meaning) writes
    // nothing new, + Accessories the old "accessories": true, any other combination an
    // "includes" list; on the saved part "premadeIncludes" by the same rule. A file from
    // before reads back as Housing + Seals (+ Accessories).
    void premadeIncludesRoundTrip()
    {
        Harness h = sampleHarness();
        h.info.premade = PremadeKind::Pigtail;
        h.connectors[0].premade = PremadeTag{u"PT-1"_s, u"i1"_s};
        auto saved = [](const Harness &harness) {
            const io::ZipEntries e = io::serializeHarness(harness);
            return std::pair{QJsonDocument::fromJson(e.at(u"connectors.json"_s)).array()[0].toObject()[u"premade"].toObject(),
                             QJsonDocument::fromJson(e.at(u"harness.json"_s)).object()};
        };
        // Old meaning: no new keys.
        auto [tag, info] = saved(h);
        QCOMPARE(tag, (QJsonObject{{u"partNumber"_s, u"PT-1"_s}, {u"instance"_s, u"i1"_s}}));
        QVERIFY(!info.contains(u"premadeIncludes"_s) && !info.contains(u"premadeAccessories"_s));

        // Any other combination: an "includes" list, in a fixed order, and back.
        const PremadeIncludes mixed{false, true, true, false, true};
        h.connectors[0].premade.includes = mixed;
        h.info.premadeIncludes = mixed;
        std::tie(tag, info) = saved(h);
        const QJsonArray list{u"seals"_s, u"cavityPlugs"_s, u"bootBackshell"_s};
        QCOMPARE(tag[u"includes"].toArray(), list);
        QVERIFY(!tag.contains(u"accessories"_s));
        QCOMPARE(info[u"premadeIncludes"].toArray(), list);
        QVERIFY(!info.contains(u"premadeAccessories"_s));
        const io::ZipEntries entries = io::serializeHarness(h);
        auto loaded = io::deserializeHarness(entries, nullptr);
        QVERIFY(loaded);
        QCOMPARE(loaded->connectors[0].premade.includes, mixed);
        QCOMPARE(loaded->info.premadeIncludes, mixed);
        QCOMPARE(io::serializeHarness(*loaded), entries);
        // Nothing ticked is a combination too (an empty list, not "absent").
        h.connectors[0].premade.includes = PremadeIncludes{false, false, false, false, false};
        std::tie(tag, info) = saved(h);
        QVERIFY(tag.contains(u"includes"_s));
        QCOMPARE(tag[u"includes"].toArray(), QJsonArray{});

        // A file from before: "accessories": true reads as Housing + Seals + Accessories.
        io::ZipEntries old = io::serializeHarness(sampleHarness());
        QJsonArray connectors = QJsonDocument::fromJson(old[u"connectors.json"_s]).array();
        QJsonObject c0 = connectors[0].toObject();
        c0[u"premade"] = QJsonObject{{u"partNumber"_s, u"PT-1"_s}, {u"instance"_s, u"i1"_s}, {u"accessories"_s, true}};
        connectors[0] = c0;
        old[u"connectors.json"_s] = QJsonDocument(connectors).toJson(QJsonDocument::Indented);
        QJsonObject harness = QJsonDocument::fromJson(old[u"harness.json"_s]).object();
        harness[u"premade"] = u"pigtail"_s;
        harness[u"premadeAccessories"] = true;
        old[u"harness.json"_s] = QJsonDocument(harness).toJson(QJsonDocument::Indented);
        loaded = io::deserializeHarness(old, nullptr);
        QVERIFY(loaded);
        QCOMPARE(loaded->connectors[0].premade.includes, (PremadeIncludes{true, true, false, true, false}));
        QCOMPARE(loaded->info.premadeIncludes, (PremadeIncludes{true, true, false, true, false}));
        QCOMPARE(io::serializeHarness(*loaded), old); // byte-identical re-save
        // An unknown entry in the list is an error, like other enum values.
        const QString error = readErrorAfter([](io::ZipEntries &e) {
            QJsonArray cs = QJsonDocument::fromJson(e[u"connectors.json"_s]).array();
            QJsonObject c = cs[0].toObject();
            c[u"premade"] = QJsonObject{{u"partNumber"_s, u"PT-1"_s}, {u"instance"_s, u"i1"_s},
                                        {u"includes"_s, QJsonArray{u"gaskets"_s}}};
            cs[0] = c;
            e[u"connectors.json"_s] = QJsonDocument(cs).toJson();
        });
        QVERIFY2(error.contains(u"gaskets"_s), qPrintable(error));
    }

    // Splice covering (Phase 12, Dale): optional "covering" on a splice and "adhesiveLined" on
    // a library sleeving, written only when set; old files and libraries unchanged.
    void spliceCoveringRoundTrip()
    {
        Harness h = sampleHarness();
        const io::ZipEntries plain = io::serializeHarness(h);
        auto json = [](const io::ZipEntries &e, const QString &entry) { return QJsonDocument::fromJson(e.at(entry)); };
        for (const QJsonValue &s : json(plain, u"splices.json"_s).array())
            QVERIFY(!s.toObject().contains(u"covering"_s));

        for (const QJsonValue &s : json(plain, u"splices.json"_s).array())
            QVERIFY(!s.toObject().contains(u"bodyDiameterMm"_s) && !s.toObject().contains(u"bodyLengthMm"_s));
        h.splices[0].bodyDiameterMm = 4.5; // the splice's own size, written only when set
        h.splices[0].bodyLengthMm = 20.0;
        h.splices[0].covering = SpliceCovering{SpliceCoveringKind::HeatShrink, {}, {}, 25.4, ShrinkPick::AdhesiveLined};
        io::ZipEntries entries = io::serializeHarness(h);
        QCOMPARE(json(entries, u"splices.json"_s).array()[0].toObject()[u"covering"].toObject(),
                 (QJsonObject{{u"kind"_s, u"heatShrink"_s}, {u"lengthMm"_s, 25.4}, {u"autoPick"_s, u"adhesiveLined"_s}}));
        auto loaded = io::deserializeHarness(entries, nullptr);
        QVERIFY(loaded);
        QCOMPARE(loaded->splices[0].covering, h.splices[0].covering);
        QCOMPARE(loaded->splices[0].bodyDiameterMm, 4.5);
        QCOMPARE(loaded->splices[0].bodyLengthMm, 20.0);
        QVERIFY(!loaded->splices[0].extra.contains(u"covering"_s));
        QCOMPARE(io::serializeHarness(*loaded), entries);

        h.splices[0].covering = SpliceCovering{SpliceCoveringKind::Tape, u"tape-19"_s, u"3/4 in vinyl"_s, 40.0, ShrinkPick::Either};
        entries = io::serializeHarness(h);
        QCOMPARE(json(entries, u"splices.json"_s).array()[0].toObject()[u"covering"].toObject(),
                 (QJsonObject{{u"kind"_s, u"tape"_s}, {u"sleevingId"_s, u"tape-19"_s}, {u"text"_s, u"3/4 in vinyl"_s},
                              {u"lengthMm"_s, 40.0}}));
        loaded = io::deserializeHarness(entries, nullptr);
        QCOMPARE(loaded->splices[0].covering, h.splices[0].covering);

        Harness cleared = *loaded;
        cleared.splices[0].covering = {};
        cleared.splices[0].bodyDiameterMm.reset();
        cleared.splices[0].bodyLengthMm.reset();
        QCOMPARE(io::serializeHarness(cleared), plain);

        // An unknown kind is an error, by name.
        const QString error = readErrorAfter([](io::ZipEntries &e) {
            QJsonArray array = QJsonDocument::fromJson(e[u"splices.json"_s]).array();
            QJsonObject s = array[0].toObject();
            s[u"covering"] = QJsonObject{{u"kind"_s, u"glue"_s}};
            array[0] = s;
            e[u"splices.json"_s] = QJsonDocument(array).toJson();
        });
        QVERIFY2(error.contains(u"glue"_s), qPrintable(error));

        // Library: "adhesiveLined": true only when set.
        Library lib;
        lib.sleevings = {Sleeving{u"a"_s, u"Shrink"_s, SleevingKind::HeatShrink, u"1/4"_s, 6.4, 3.2, false, {}},
                         Sleeving{u"b"_s, u"Shrink AL"_s, SleevingKind::HeatShrink, u"1/4"_s, 6.4, 3.2, false, {}}};
        lib.sleevings[1].adhesiveLined = true;
        const QByteArray written = io::serializeLibrary(lib);
        const QJsonArray sleevings = QJsonDocument::fromJson(written).object()[u"sleevings"].toArray();
        QVERIFY(!sleevings[0].toObject().contains(u"adhesiveLined"_s));
        QCOMPARE(sleevings[1].toObject()[u"adhesiveLined"], QJsonValue(true));
        const std::optional<Library> reread = io::deserializeLibrary(written, nullptr);
        QVERIFY(reread);
        QCOMPARE(*reread, lib);
        QVERIFY(reread->sleevings[1].extra.isEmpty());
    }

    void connectorBootRoundTrips()
    {
        Harness h = sampleHarness();
        h.connectors[0].bootPartNumber = u"202K153-25-0"_s;
        const io::ZipEntries entries = io::serializeHarness(h);
        const QJsonArray connectors = QJsonDocument::fromJson(entries.at(u"connectors.json"_s)).array();
        QCOMPARE(connectors[0].toObject()[u"bootPartNumber"].toString(), u"202K153-25-0"_s);
        QVERIFY(!connectors[1].toObject().contains(u"bootPartNumber"_s)); // none: not written
        const auto reread = io::deserializeHarness(entries, nullptr);
        QVERIFY(reread);
        QCOMPARE(reread->connectors[0].bootPartNumber, u"202K153-25-0"_s);
        QVERIFY(reread->connectors[1].bootPartNumber.isEmpty());
    }

    void schematicPinLayoutRoundTrips()
    {
        Harness h = sampleHarness();
        h.connectors[0].schematicPinSide = PinSide::Left;
        h.connectors[0].schematicReverseRows = true;
        const io::ZipEntries entries = io::serializeHarness(h);
        const QJsonArray connectors = QJsonDocument::fromJson(entries.at(u"connectors.json"_s)).array();
        QCOMPARE(connectors[0].toObject()[u"schematicPinSide"].toString(), u"left"_s);
        QCOMPARE(connectors[0].toObject()[u"schematicReverseRows"].toBool(), true);
        // Defaults are not written, so older files stay byte for byte the same.
        QVERIFY(!connectors[1].toObject().contains(u"schematicPinSide"_s));
        QVERIFY(!connectors[1].toObject().contains(u"schematicReverseRows"_s));
        const auto reread = io::deserializeHarness(entries, nullptr);
        QVERIFY(reread);
        QCOMPARE(reread->connectors[0].schematicPinSide, PinSide::Left);
        QVERIFY(reread->connectors[0].schematicReverseRows);
        QCOMPARE(reread->connectors[1].schematicPinSide, PinSide::Both);

        const QString error = readErrorAfter([](io::ZipEntries &e) {
            QJsonArray array = QJsonDocument::fromJson(e[u"connectors.json"_s]).array();
            QJsonObject c = array[0].toObject();
            c[u"schematicPinSide"] = u"top"_s;
            array[0] = c;
            e[u"connectors.json"_s] = QJsonDocument(array).toJson();
        });
        QVERIFY2(error.contains(u"top"_s), qPrintable(error));
    }

    void outlinesRoundTrip()
    {
        // A schematic note with a frame (an assembly outline) keeps its size; a plain note
        // writes no "frame".
        Harness h = sampleHarness();
        h.notes.push_back(Note{u"outline"_s, NoteCanvas::Schematic, u"Steering wheel"_s, QPointF(20, 40), {},
                               QSizeF(320.5, 180), {}});
        const io::ZipEntries entries = io::serializeHarness(h);
        const QJsonArray notes =
            QJsonDocument::fromJson(entries.at(u"schematic.json"_s)).object()[u"notes"].toArray();
        QCOMPARE(notes.size(), 2);
        QVERIFY(!notes[0].toObject().contains(u"frame"_s));
        const QJsonObject frame = notes[1].toObject()[u"frame"].toObject();
        QCOMPARE(frame[u"width"].toDouble(), 320.5);
        QCOMPARE(frame[u"height"].toDouble(), 180.0);
        const auto loaded = io::deserializeHarness(entries, nullptr);
        QVERIFY(loaded);
        QVERIFY(loaded->notes == h.notes);

        // A zero-size outline is rejected.
        io::ZipEntries broken = entries;
        QJsonObject schematic = QJsonDocument::fromJson(broken.at(u"schematic.json"_s)).object();
        QJsonArray edited = schematic[u"notes"].toArray();
        QJsonObject outline = edited[1].toObject();
        outline[u"frame"] = QJsonObject{{u"width"_s, 0}, {u"height"_s, 10}};
        edited[1] = outline;
        schematic[u"notes"] = edited;
        broken[u"schematic.json"_s] = QJsonDocument(schematic).toJson();
        QString error;
        QVERIFY(!io::deserializeHarness(broken, &error));
        QVERIFY2(error.contains(u"outline"_s), qPrintable(error));
    }

    void malformedBendAndDuplicateNotesAreRejected()
    {
        QString error = readErrorAfter([](io::ZipEntries &e) {
            QJsonObject layout = QJsonDocument::fromJson(e.at(u"layout.json"_s)).object();
            QJsonArray segments = layout[u"segments"].toArray();
            QJsonObject seg3 = segments[2].toObject();
            seg3[u"bend"] = QJsonObject{{u"x"_s, 0.5}}; // "y" missing
            segments[2] = seg3;
            layout[u"segments"] = segments;
            e[u"layout.json"_s] = QJsonDocument(layout).toJson();
        });
        QVERIFY2(error.contains(u"bend") && error.contains(u"\"y\""), qPrintable(error));
        error = readErrorAfter([](io::ZipEntries &e) {
            QJsonObject layout = QJsonDocument::fromJson(e.at(u"layout.json"_s)).object();
            QJsonArray notes = layout[u"notes"].toArray();
            notes.append(notes[0]);
            layout[u"notes"] = notes;
            e[u"layout.json"_s] = QJsonDocument(layout).toJson();
        });
        QVERIFY2(error.contains(u"note1"), qPrintable(error));
    }

    void pinCountLimits()
    {
        Harness h = sampleHarness();
        h.wires.clear();
        h.cables.clear();
        h.connectors[0].pins.clear();
        const QString file = path(u"pins.tbh"_s);
        QVERIFY(io::writeTbhFile(file, h, nullptr));
        QString error;
        QVERIFY(!io::readTbhFile(file, &error)); // 0 pins

        for (int i = 0; i < kMaxPins; ++i)
            h.connectors[0].pins.push_back(Pin{newId(), QString::number(i + 1), {}, {}, {}, false, {}, {}});
        QVERIFY(io::writeTbhFile(file, h, nullptr));
        const auto loaded = io::readTbhFile(file, &error);
        QVERIFY2(loaded, qPrintable(error)); // 999 pins
        QCOMPARE(loaded->connectors[0].pins.size(), size_t(kMaxPins));

        h.connectors[0].pins.push_back(Pin{newId(), u"1000"_s, {}, {}, {}, false, {}, {}});
        QVERIFY(io::writeTbhFile(file, h, nullptr));
        QVERIFY(!io::readTbhFile(file, &error)); // 1000 pins
    }

    void everyUnitRoundTrips()
    {
        const QString file = path(u"units.tbh"_s);
        for (Units units : {Units::Inches, Units::Millimeters, Units::Centimeters}) {
            Harness h = sampleHarness();
            h.info.units = units;
            QVERIFY(io::writeTbhFile(file, h, nullptr));
            QCOMPARE(io::readTbhFile(file, nullptr)->info.units, units);
        }
        QVERIFY(readErrorAfter([](io::ZipEntries &e) {
                    QJsonObject harness = QJsonDocument::fromJson(e.at(u"harness.json"_s)).object();
                    harness[u"units"] = u"ft"_s;
                    e[u"harness.json"_s] = toBytes(harness);
                }).contains(u"ft"));
    }

    void layoutNodeReferences()
    {
        // An eyelet node references a free end by id.
        Harness h = sampleHarness();
        h.layoutNodes.push_back(LayoutNode{u"n5"_s, LayoutNodeType::Eyelet, u"fe-ring"_s, QPointF(), {}});
        QString error;
        QVERIFY2(io::deserializeHarness(io::serializeHarness(h), &error), qPrintable(error));

        Harness notFreeEnd = h; // a splice id on an eyelet node
        notFreeEnd.layoutNodes.back().refId = u"sp1"_s;
        QVERIFY(!io::deserializeHarness(io::serializeHarness(notFreeEnd), &error));

        Harness duplicate = h; // two nodes for one connector
        duplicate.layoutNodes.push_back(LayoutNode{u"n6"_s, LayoutNodeType::Connector, u"c-ecu"_s, QPointF(), {}});
        QVERIFY(!io::deserializeHarness(io::serializeHarness(duplicate), &error));
        QVERIFY(error.contains(u"c-ecu"));

        Harness wrongType = h; // a connector id on a splice node
        wrongType.layoutNodes.back() = LayoutNode{u"n5"_s, LayoutNodeType::Splice, u"c-sensor"_s, QPointF(), {}};
        QVERIFY(!io::deserializeHarness(io::serializeHarness(wrongType), &error));
    }

    void sharedSplicesAtOnePoint()
    {
        // Splice node n4 (sp1) also holds sp2, side by side in the loom.
        Harness h = sampleHarness();
        h.splices.push_back(Splice{u"sp2"_s, u"S2"_s, {}, {}});
        h.layoutNodes[3].sharedRefIds = {u"sp2"_s};
        QString error;
        const auto loaded = io::deserializeHarness(io::serializeHarness(h), &error);
        QVERIFY2(loaded, qPrintable(error));
        QVERIFY(loaded->layoutNodes == h.layoutNodes);
        // Written only when present, so files without it are unchanged.
        QVERIFY(!io::serializeHarness(sampleHarness()).at(u"layout.json"_s).contains("sharedRefIds"));

        Harness missing = h; // no such splice
        missing.layoutNodes[3].sharedRefIds = {u"gone"_s};
        QVERIFY(!io::deserializeHarness(io::serializeHarness(missing), &error));
        QVERIFY(error.contains(u"gone"));

        Harness twice = h; // sp1 is already the node's own splice
        twice.layoutNodes[3].sharedRefIds = {u"sp1"_s};
        QVERIFY(!io::deserializeHarness(io::serializeHarness(twice), &error));

        Harness notSplice = h; // only splice nodes share
        notSplice.layoutNodes[1].sharedRefIds = {u"sp2"_s};
        notSplice.layoutNodes[3].sharedRefIds.clear();
        QVERIFY(!io::deserializeHarness(io::serializeHarness(notSplice), &error));

        // Files from before v0.1.1 name the list sharedSpliceIds.
        auto legacy = io::serializeHarness(h);
        legacy[u"layout.json"_s].replace("sharedRefIds", "sharedSpliceIds");
        const auto old = io::deserializeHarness(legacy, &error);
        QVERIFY2(old, qPrintable(error));
        QVERIFY(old->layoutNodes == h.layoutNodes);
    }

    void cutEndsShareOnePoint()
    {
        // Both cut ends of a cut sit at one point: a free end node holding the other too.
        Harness h = sampleHarness();
        h.freeEnds.push_back(FreeEnd{u"fe-cut2"_s, FreeEndKind::Cut, {}, {}, {}});
        h.freeEnds[1].pairedCutId = u"fe-cut2"_s; // the two ends of one cut know each other
        h.freeEnds[2].pairedCutId = u"fe-cut"_s;
        LayoutNode cut{u"n9"_s, LayoutNodeType::FlyingLead, u"fe-cut"_s, QPointF(10, 10), {}};
        cut.sharedRefIds = {u"fe-cut2"_s};
        h.layoutNodes.push_back(cut);
        QString error;
        const io::ZipEntries entries = io::serializeHarness(h);
        const QJsonArray freeEnds = QJsonDocument::fromJson(entries.at(u"freeEnds.json"_s)).array();
        QVERIFY(!freeEnds[0].toObject().contains(u"pairedCutId"_s)); // written only when set
        QCOMPARE(freeEnds[1].toObject()[u"pairedCutId"].toString(), u"fe-cut2"_s);
        const auto loaded = io::deserializeHarness(entries, &error);
        QVERIFY2(loaded, qPrintable(error));
        QVERIFY(loaded->layoutNodes == h.layoutNodes);
        QVERIFY(loaded->freeEnds == h.freeEnds);

        Harness dangling = h; // paired with a free end that is not there
        dangling.freeEnds[2].pairedCutId = u"nope"_s;
        QVERIFY(!io::deserializeHarness(io::serializeHarness(dangling), &error));
        QVERIFY2(error.contains(u"nope"_s), qPrintable(error));

        Harness unassigned = h; // the node must hold an item of its own
        unassigned.layoutNodes.back().refId.clear();
        QVERIFY(!io::deserializeHarness(io::serializeHarness(unassigned), &error));
    }

    // #11: connection points of splices and free ends are an optional "points" array, written
    // only when set; each point's keys only when set. No schema bump.
    void connectionPointsRoundTrip()
    {
        Harness h = sampleHarness();
        const io::ZipEntries plain = io::serializeHarness(h);
        QVERIFY(!QJsonDocument::fromJson(plain.at(u"splices.json"_s)).array()[0].toObject().contains(u"points"_s));
        QVERIFY(!QJsonDocument::fromJson(plain.at(u"freeEnds.json"_s)).array()[0].toObject().contains(u"points"_s));

        h.splices[0].points = {ConnectionPoint{u"w2"_s, {}}, ConnectionPoint{{}, u"IGN"_s}, ConnectionPoint{}};
        h.freeEnds[0].points = {ConnectionPoint{}, ConnectionPoint{u"gone"_s, {}}}; // a stale id loads too
        const io::ZipEntries entries = io::serializeHarness(h);
        const QJsonArray points =
            QJsonDocument::fromJson(entries.at(u"splices.json"_s)).array()[0].toObject()[u"points"].toArray();
        QCOMPARE(points.size(), 3);
        QCOMPARE(points[0].toObject(), (QJsonObject{{u"wire"_s, u"w2"_s}}));
        QCOMPARE(points[1].toObject(), (QJsonObject{{u"circuit"_s, u"IGN"_s}}));
        QCOMPARE(points[2].toObject(), QJsonObject{});
        QString error;
        const auto loaded = io::deserializeHarness(entries, &error);
        QVERIFY2(loaded, qPrintable(error));
        QVERIFY(loaded->splices == h.splices);
        QVERIFY(loaded->freeEnds == h.freeEnds);
        QVERIFY(loaded->splices[0].extra.isEmpty()); // read as points, not kept as an unknown key
    }

    void orphanPlacementsAreDropped()
    {
        Harness h = sampleHarness();
        h.schematic.placements[u"gone"_s] = SchematicPlacement{};
        h.schematic.placements[u"w1/a"_s] = SchematicPlacement{}; // old-style free-end key
        h.schematic.placements[u"gone-wire"_s] = SchematicPlacement{QPointF(100, 0), false, 0, {}};
        // A dragged wire route (keyed by an existing wire id) is kept.
        h.schematic.placements[u"w1"_s] = SchematicPlacement{QPointF(250, 0), false, 0, {}};
        const QString file = path(u"orphans.tbh"_s);
        QVERIFY(io::writeTbhFile(file, h, nullptr));
        const auto loaded = io::readTbhFile(file, nullptr);
        QVERIFY(loaded);
        Schematic expected = sampleHarness().schematic;
        expected.placements[u"w1"_s] = SchematicPlacement{QPointF(250, 0), false, 0, {}};
        QVERIFY(loaded->schematic == expected);
    }

    void sheetsRoundTrip()
    {
        Harness h = sampleHarness();
        h.schematic.sheets = {SchematicSheet{u"engine"_s, u"Engine"_s, {}}, SchematicSheet{u"dash"_s, {}, {}}};
        h.schematic.placements[u"c-ecu"_s].sheetId = u"dash"_s;
        h.schematic.placements[u"c-ecu"_s].alsoOn[u"engine"_s] = QPointF(-20, 30.5); // shared ECU
        h.schematic.placements[Schematic::wireSheetKey(u"w1"_s)] = SchematicPlacement{{}, false, 0, u"engine"_s, {}, {}};
        h.notes[1].sheetId = u"dash"_s;
        const QString file = path(u"sheets.tbh"_s);
        QVERIFY(io::writeTbhFile(file, h, nullptr));
        const io::ZipEntries entries = readRaw(file);
        const QJsonObject schematic = QJsonDocument::fromJson(entries.at(u"schematic.json"_s)).object();
        QCOMPARE(schematic[u"sheets"].toArray().size(), 2);
        QCOMPARE(schematic[u"placements"][u"c-ecu"][u"sheet"].toString(), u"dash"_s);
        QVERIFY(!schematic[u"placements"][u"sp1"].toObject().contains(u"sheet")); // empty: not written
        QCOMPARE(schematic[u"notes"][0][u"sheet"].toString(), u"dash"_s);
        QCOMPARE(schematic[u"placements"][u"c-ecu"][u"alsoOn"][u"engine"][u"y"].toDouble(), 30.5);

        const auto loaded = io::readTbhFile(file, nullptr);
        QVERIFY(loaded);
        QVERIFY(*loaded == h);
        QCOMPARE(loaded->schematic.sheetOf(u"c-ecu"_s), u"dash"_s);
        QCOMPARE(loaded->schematic.sheetOf(u"sp1"_s), u"engine"_s);    // empty id: first sheet
        QCOMPARE(loaded->schematic.sheetOf(u"missing"_s), u"engine"_s); // no placement: first sheet
        QCOMPARE(loaded->schematic.sheetIndex(u"dash"_s), 1);
        QCOMPARE(loaded->schematic.sheetsOf(u"c-ecu"_s), (std::vector<QString>{u"engine"_s, u"dash"_s}));
        QCOMPARE(loaded->schematic.positionOn(u"c-ecu"_s, u"engine"_s), std::optional(QPointF(-20, 30.5)));
        QVERIFY(loaded->schematic.isOnSheet(u"sp1"_s, u"engine"_s));
        QVERIFY(!loaded->schematic.isOnSheet(u"sp1"_s, u"dash"_s));
    }

    void shownPinsRoundTrip()
    {
        // Issue #6: pins shown per sheet are saved by sheet id; lists for sheets the item is
        // not on (or that are gone) are dropped on load.
        Harness h = sampleHarness();
        h.schematic.sheets = {SchematicSheet{u"engine"_s, {}, {}}, SchematicSheet{u"dash"_s, {}, {}}};
        SchematicPlacement &ecu = h.schematic.placements[u"c-ecu"_s];
        ecu.sheetId = u"engine"_s;
        ecu.alsoOn[u"dash"_s] = QPointF(10, 10);
        ecu.shownPins[u"engine"_s] = {u"p1"_s, u"p2"_s};
        ecu.shownPins[u"dash"_s] = {};
        const QString file = path(u"shownpins.tbh"_s);
        QVERIFY(io::writeTbhFile(file, h, nullptr));
        const QJsonObject schematic =
            QJsonDocument::fromJson(readRaw(file).at(u"schematic.json"_s)).object();
        QCOMPARE(schematic[u"placements"][u"c-ecu"][u"shownPins"][u"engine"].toArray().size(), 2);
        QVERIFY(!schematic[u"placements"][u"sp1"].toObject().contains(u"shownPins")); // none: not written
        const auto loaded = io::readTbhFile(file, nullptr);
        QVERIFY(loaded);
        QVERIFY(*loaded == h);

        Harness stale = h;
        stale.schematic.placements[u"c-ecu"_s].shownPins[u"gone"_s] = {u"p1"_s};
        stale.schematic.placements[u"c-ecu"_s].alsoOn.erase(u"dash"_s); // not on dash any more
        QVERIFY(io::writeTbhFile(file, stale, nullptr));
        const auto cleaned = io::readTbhFile(file, nullptr);
        QVERIFY(cleaned);
        const auto &shown = cleaned->schematic.placements.at(u"c-ecu"_s).shownPins;
        QCOMPARE(shown.size(), size_t(1));
        QVERIFY(shown.contains(u"engine"_s));
    }

    void fileWithoutSheetsHasOneSheet()
    {
        // Files from before sheets: schematic.json has no "sheets" and placements no "sheet".
        const QString file = path(u"nosheets.tbh"_s);
        QVERIFY(io::writeTbhFile(file, sampleHarness(), nullptr));
        io::ZipEntries entries = readRaw(file);
        QJsonObject schematic = QJsonDocument::fromJson(entries.at(u"schematic.json"_s)).object();
        schematic.remove(u"sheets");
        entries[u"schematic.json"_s] = toBytes(schematic);
        writeRaw(file, entries);
        const auto loaded = io::readTbhFile(file, nullptr);
        QVERIFY(loaded);
        QCOMPARE(loaded->schematic.sheets.size(), size_t(1));
        QCOMPARE(loaded->schematic.sheets[0].id, kDefaultSheetId);
        QCOMPARE(loaded->schematic.sheetOf(u"c-ecu"_s), kDefaultSheetId);
        QVERIFY(*loaded == sampleHarness());
    }

    void unknownSheetIdsMeanFirstSheet()
    {
        Harness h = sampleHarness();
        h.schematic.placements[u"c-ecu"_s].sheetId = u"gone"_s;
        h.schematic.placements[u"c-ecu"_s].alsoOn[u"gone2"_s] = QPointF(1, 1);
        h.schematic.placements[u"c-ecu"_s].alsoOn[kDefaultSheetId] = QPointF(2, 2); // is its home
        h.schematic.placements[Schematic::wireSheetKey(u"w1"_s)] = SchematicPlacement{{}, false, 0, u"gone"_s, {}, {}};
        h.notes[1].sheetId = u"gone"_s;
        const QString file = path(u"unknownsheet.tbh"_s);
        QVERIFY(io::writeTbhFile(file, h, nullptr));
        const auto loaded = io::readTbhFile(file, nullptr);
        QVERIFY(loaded);
        QVERIFY(loaded->schematic.placements.at(u"c-ecu"_s).sheetId.isEmpty());
        QVERIFY(loaded->schematic.placements.at(u"c-ecu"_s).alsoOn.empty());
        QVERIFY(!loaded->schematic.placements.contains(Schematic::wireSheetKey(u"w1"_s)));
        QVERIFY(loaded->notes[1].sheetId.isEmpty());
    }

    void duplicateSheetIdsAreRejected()
    {
        const QString error = readErrorAfter([](io::ZipEntries &entries) {
            QJsonObject schematic = QJsonDocument::fromJson(entries.at(u"schematic.json"_s)).object();
            const QJsonObject sheet{{u"id"_s, u"s"_s}, {u"name"_s, u""_s}};
            schematic[u"sheets"] = QJsonArray{sheet, sheet};
            entries[u"schematic.json"_s] = toBytes(schematic);
        });
        QVERIFY2(error.contains(u"sheet"_s), qPrintable(error));
    }

    void cutMarksAreSavedInProgressJson()
    {
        const QString file = path(u"progress.tbh"_s);
        QVERIFY(io::writeTbhFile(file, sampleHarness(), nullptr));
        const QJsonObject progress =
            QJsonDocument::fromJson(readRaw(file).at(QString(io::kProgressEntry))).object();
        const QJsonArray cutWires = progress.value(u"cutWires").toArray();
        QCOMPARE(cutWires.size(), 2);
        // Kept in the order ticked; no cutMm for a wire ticked without a length.
        QCOMPARE(cutWires[0].toObject(), (QJsonObject{{u"wireId"_s, u"w3"_s}}));
        QCOMPARE(cutWires[1].toObject(), (QJsonObject{{u"wireId"_s, u"w1"_s}, {u"cutMm"_s, 812.8}}));

        // No marks: no entry at all, and the file still opens.
        Harness none = sampleHarness();
        none.cutMarks.clear();
        QVERIFY(io::writeTbhFile(file, none, nullptr));
        QVERIFY(!readRaw(file).contains(QString(io::kProgressEntry)));
        const auto loaded = io::readTbhFile(file, nullptr);
        QVERIFY(loaded);
        QVERIFY(loaded->cutMarks.empty());
    }

    void staleCutMarksAreDropped()
    {
        // Marks of removed wires (kept in the model for undo) are not written...
        Harness h = sampleHarness();
        h.cutMarks.push_back(CutMark{u"gone"_s, 100.0});
        const QString file = path(u"stale.tbh"_s);
        QVERIFY(io::writeTbhFile(file, h, nullptr));
        auto loaded = io::readTbhFile(file, nullptr);
        QVERIFY(loaded);
        QCOMPARE(loaded->cutMarks, sampleHarness().cutMarks);

        // ...and a file naming missing or repeated wires still opens, without them.
        io::ZipEntries entries = readRaw(file);
        entries[QString(io::kProgressEntry)] = toBytes(QJsonObject{
            {u"cutWires"_s, QJsonArray{QJsonObject{{u"wireId"_s, u"w2"_s}}, QJsonObject{{u"wireId"_s, u"nope"_s}},
                                       QJsonObject{{u"wireId"_s, u"w2"_s}, {u"cutMm"_s, 5.0}}}}});
        writeRaw(file, entries);
        loaded = io::readTbhFile(file, nullptr);
        QVERIFY(loaded);
        QCOMPARE(loaded->cutMarks, (std::vector<CutMark>{CutMark{u"w2"_s, std::nullopt}}));

        // A malformed entry is refused like any other.
        QVERIFY(readErrorAfter([](io::ZipEntries &e) {
                    e[QString(io::kProgressEntry)] =
                        toBytes(QJsonObject{{u"cutWires"_s, QJsonArray{QJsonObject{{u"cutMm"_s, 5.0}}}}});
                }).contains(u"wireId"));
    }

    void saveOverwritesExistingFile()
    {
        const QString file = path(u"overwrite.tbh"_s);
        Harness h = sampleHarness();
        QVERIFY(io::writeTbhFile(file, h, nullptr));
        h.info.name = u"Second save"_s;
        QVERIFY(io::writeTbhFile(file, h, nullptr));
        QCOMPARE(io::readTbhFile(file, nullptr)->info.name, u"Second save"_s);
    }

    void saveToMissingDirectoryFails()
    {
        QString error;
        QVERIFY(!io::writeTbhFile(path(u"no/such/dir/x.tbh"_s), sampleHarness(), &error));
        QVERIFY(!error.isEmpty());
    }
};

QTEST_GUILESS_MAIN(TestTbhFile)
#include "tst_tbhfile.moc"
