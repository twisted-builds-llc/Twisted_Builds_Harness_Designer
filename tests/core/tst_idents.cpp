// SPDX-License-Identifier: GPL-3.0-or-later
// Ident markers (#29): the digits, the parts chosen, the counts and the file.
#include "SampleHarness.h"

#include "bom/Bom.h"
#include "bom/BomCsv.h"
#include "bom/BuildSheets.h"
#include "calc/Idents.h"
#include "calc/WireLength.h"
#include "io/HarnessJson.h"
#include "io/PartsCsv.h"
#include "model/Library.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTest>

using namespace tbh;
using namespace tbh::calc;
using namespace tbh::testing;
using namespace Qt::StringLiterals;

namespace {

IdentPart ident(int digit, const QString &partNumber, std::optional<double> min = {}, std::optional<double> max = {})
{
    IdentPart p;
    p.digit = digit;
    p.partNumber = partNumber;
    p.wireMinMm = min;
    p.wireMaxMm = max;
    return p;
}

// Wire type "t" is 2.0 mm at 18 AWG and 1.0 mm at 20 AWG (made-up test values).
Library identLibrary()
{
    Library lib = bomLibrary();
    lib.wireTypes = {WireType{u"t"_s, u"Test"_s,
                              {WireOuterDiameter{Gauge{18, GaugeSystem::Awg}, 2.0},
                               WireOuterDiameter{Gauge{20, GaugeSystem::Awg}, 1.0}},
                              false,
                              {}}};
    lib.identParts = {ident(0, u"BIG-0"_s, 1.5, 3.0), ident(1, u"BIG-1"_s, 1.5, 3.0), ident(0, u"SMALL-0"_s, 0.5, 1.5)};
    lib.identParts[1].color = u"PNK"_s;
    lib.identParts[1].size = u"1/8 in"_s;
    return lib;
}

const bom::PartLine *line(const bom::Bom &bom, const QString &partNumber, const QString &text = {})
{
    for (const bom::PartLine &p : bom.parts)
        if (p.category == bom::PartCategory::IdentMarker && p.partNumber == partNumber && p.description.contains(text))
            return &p;
    return nullptr;
}

} // namespace

class TestIdents : public QObject
{
    Q_OBJECT

private slots:
    void digitsOfACircuitId_data()
    {
        QTest::addColumn<QString>("id");
        QTest::addColumn<QString>("digits");
        QTest::newRow("usual") << u"C012"_s << u"012"_s;
        QTest::newRow("four") << u"C1234"_s << u"1234"_s;
        QTest::newRow("letters between") << u"P12-A3"_s << u"123"_s;
        QTest::newRow("none") << u"GND"_s << QString();
        QTest::newRow("other scripts' digits") << u"C\u0661"_s << QString();
    }
    void digitsOfACircuitId()
    {
        QFETCH(QString, id);
        QTEST(identDigits(id), "digits");
    }

    void text()
    {
        QCOMPARE(identText(u"012"_s), u"0-1-2"_s);
        QCOMPARE(identText(u"012"_s, u"012"_s), u"0-1-2"_s);
        QCOMPARE(identText(u"012"_s, u"3"_s), u"A 0-1-2; B 3"_s);
        QCOMPARE(identText(u"012"_s, QString()), u"A 0-1-2; B none"_s);
        QCOMPARE(identText(QString(), QString()), QString());
    }

    // Both ends match until end B gets its own; "" there means none.
    void ends()
    {
        Wire w;
        w.circuitId = u"C012"_s;
        fillIdents(w);
        QCOMPARE(wireIdents(w, false), u"012"_s);
        QCOMPARE(wireIdents(w, true), u"012"_s);
        w.identB = QString();
        QCOMPARE(wireIdents(w, true), QString());
        fillIdents(w); // both ends again
        QCOMPARE(wireIdents(w, true), u"012"_s);
    }

    // Markers that spelled the circuit ID follow it; others stay.
    void followTheCircuitId()
    {
        Wire w;
        w.circuitId = u"C012"_s;
        w.identA = u"012"_s;
        w.identB = u"99"_s;
        changeCircuitId(w, u"C013"_s);
        QCOMPARE(w.circuitId, u"C013"_s);
        QCOMPARE(w.identA, u"013"_s);
        QCOMPARE(w.identB, std::optional<QString>(u"99"_s));
        w.identA = u"7"_s;
        w.identB = u"013"_s;
        changeCircuitId(w, u"C14"_s);
        QCOMPARE(w.identA, u"7"_s);
        QCOMPARE(w.identB, std::optional<QString>(u"14"_s));
        // A wire without markers gets none.
        Wire plain;
        plain.circuitId = u"C1"_s;
        changeCircuitId(plain, u"C2"_s);
        QCOMPARE(plain.identA, QString());
        QVERIFY(!plain.identB);
        // Nor does one whose circuit ID had no digits.
        plain.circuitId = u"GND"_s;
        changeCircuitId(plain, u"C2"_s);
        QCOMPARE(plain.identA, QString());
    }

    void partByWireSize()
    {
        const Library lib = identLibrary();
        QCOMPARE(identPartFor(lib, 0, 2.0)->partNumber, u"BIG-0"_s);
        QCOMPARE(identPartFor(lib, 0, 1.0)->partNumber, u"SMALL-0"_s);
        QCOMPARE(identPartFor(lib, 0, 1.5)->partNumber, u"BIG-0"_s); // in both ranges: the first listed
        QVERIFY(!identPartFor(lib, 1, 1.0));                         // only the big one, too large
        QVERIFY(!identPartFor(lib, 0, 3.1));
        QVERIFY(!identPartFor(lib, 5, 2.0));
        Wire w;
        w.wireTypeId = u"t"_s;
        w.gauge = Gauge{18, GaugeSystem::Awg};
        const auto markers = identMarkers(lib, w, u"015"_s);
        QCOMPARE(markers.size(), size_t(3));
        QCOMPARE(markers[0].color, u"BLK"_s); // the part names none: the digit's usual color
        QCOMPARE(markers[1].color, u"PNK"_s); // the part's own
        QCOMPARE(markers[2].color, u"GRN"_s);
        QVERIFY(!markers[2].part);
    }

    // w1 (18 AWG) 0-1 on both ends: 2 x BIG-0, 2 x BIG-1. w2 (18 AWG) 0-0 on end A, none on
    // end B: 2 more BIG-0. w3 (20 AWG) 0-5-6 on both ends: 2 x SMALL-0, and 2 each of digits 5
    // and 6 without a part, on lines of their own. w4 is a factory wire: nothing.
    void countedInTheBom()
    {
        Harness h = bomSample();
        for (Wire &w : h.wires)
            w.wireTypeId = u"t"_s;
        h.wires[0].circuitId = u"C01"_s;
        h.wires[0].identA = u"01"_s;
        h.wires[1].circuitId = u"C02"_s;
        h.wires[1].identA = u"00"_s;
        h.wires[1].identB = QString();
        h.wires[2].circuitId = u"C03"_s;
        h.wires[2].identA = u"056"_s;
        h.wires[3].identA = u"0"_s;
        h.wires[3].factory = true;
        const bom::Bom bom = bom::buildBom(h, identLibrary());
        QCOMPARE(line(bom, u"BIG-0"_s)->quantity, 4);
        QCOMPARE(line(bom, u"BIG-0"_s)->references, (QStringList{u"C01"_s, u"C02"_s})); // each wire once
        QCOMPARE(line(bom, u"BIG-1"_s)->quantity, 2);
        QCOMPARE(line(bom, u"BIG-1"_s)->description, u"Ident marker 1, PNK, 1/8 in"_s);
        QCOMPARE(line(bom, u"SMALL-0"_s)->quantity, 2);
        QCOMPARE(line(bom, {}, u"marker 5"_s)->quantity, 2);
        QCOMPARE(line(bom, {}, u"marker 6"_s)->quantity, 2);
        QCOMPARE(line(bom, {}, u"marker 5"_s)->description, u"Ident marker 5, GRN"_s);
        // The cut list has them by end, with their colors.
        const auto cut = std::find_if(bom.cutList.begin(), bom.cutList.end(),
                                      [](const bom::CutLine &c) { return c.wireId == u"w2"_s; });
        QCOMPARE(cut->identsA, u"00"_s);
        QCOMPARE(cut->identsB, QString());
        QCOMPARE(cut->identColorsA, (QStringList{u"BLK"_s, u"BLK"_s}));
    }

    // The CSV cut list keeps its columns and adds the markers at the end, only with some.
    void csvColumns()
    {
        Harness h = bomSample();
        const Library lib = bomLibrary();
        const qsizetype plain =
            bom::sectionRows(bom::buildBom(h, lib), bom::CsvSection::CutList, Units::Millimeters).front().size();
        h.wires[0].identA = u"01"_s;
        h.wires[0].identB = u"2"_s;
        const auto rows = bom::sectionRows(bom::buildBom(h, lib), bom::CsvSection::CutList, Units::Millimeters);
        for (const QStringList &row : rows)
            QCOMPARE(row.size(), plain + 2);
        QCOMPARE(rows[0].mid(plain), (QStringList{u"Idents A"_s, u"Idents B"_s}));
        QCOMPARE(rows[1].mid(plain), (QStringList{u"0-1"_s, u"2"_s}));
        QCOMPARE(rows[2].mid(plain), (QStringList{QString(), QString()}));
    }

    // A pinout row has the markers of its own end of the wire.
    void pinoutsByEnd()
    {
        Harness h = bomSample(); // w1: ECU 1 to SENSOR 1
        h.wires[0].identA = u"01"_s;
        h.wires[0].identB = u"2"_s;
        const auto tables = bom::pinoutTables(h);
        QCOMPARE(tables[0].rows[0].idents, u"01"_s);
        QCOMPARE(tables[1].rows[0].idents, u"2"_s);
    }

    // The setting is a maximum: ends over it are listed, never changed.
    void tooManyIsAProblem()
    {
        Harness h = bomSample();
        QCOMPARE(h.settings.maxIdents, 3);
        auto count = [&] {
            const auto problems = findProblems(h, bomLibrary());
            return std::count_if(problems.begin(), problems.end(),
                                 [](const Problem &p) { return p.kind == Problem::Kind::TooManyIdents; });
        };
        h.wires[0].identA = u"012"_s;
        QCOMPARE(count(), 0);
        h.wires[0].identA = u"0123"_s; // both ends: one problem for the wire
        QCOMPARE(count(), 1);
        h.settings.maxIdents = 4;
        QCOMPARE(count(), 0);
        h.wires[0].identB = QString(100, u'1'); // over any setting
        h.settings.maxIdents = kMaxIdentsPerEnd;
        QCOMPARE(count(), 1);
        h.wires[0].factory = true;
        QCOMPARE(count(), 0);
    }

    void savedAndRead()
    {
        Harness h = bomSample();
        h.settings.maxIdents = 7;
        h.wires[0].identA = u"0123456789"_s;
        h.wires[1].identB = u"5"_s; // end B only
        h.wires[2].identA = u"1"_s;
        h.wires[2].identB = QString(); // end A only
        h.library = identLibrary();
        QString error;
        const auto entries = io::serializeHarness(h);
        const auto read = io::deserializeHarness(entries, &error);
        QVERIFY2(read, qPrintable(error));
        QCOMPARE(read->settings, h.settings);
        QCOMPARE(read->wires, h.wires);
        QCOMPARE(read->library.identParts, h.library.identParts);
    }

    void libraryRefusesBadMarkers()
    {
        auto read = [](const QByteArray &json) {
            QString error;
            const auto library = io::deserializeLibrary(json, &error);
            return library ? QString() : error;
        };
        QCOMPARE(read(R"({"identParts":[{"partNumber":"A","digit":3}]})"), QString());
        QVERIFY(!read(R"({"identParts":[{"partNumber":"A","digit":10}]})").isEmpty());
        QVERIFY(!read(R"({"identParts":[{"partNumber":"A","digit":1.5}]})").isEmpty());
        QVERIFY(!read(R"({"identParts":[{"partNumber":"A"}]})").isEmpty());
        QVERIFY(!read(R"({"identParts":[{"partNumber":"A","digit":1},{"partNumber":"A","digit":1}]})").isEmpty());
        // One part number may cover several digits.
        QCOMPARE(read(R"({"identParts":[{"partNumber":"A","digit":1},{"partNumber":"A","digit":2}]})"), QString());
    }

    // Only the markers used travel with the harness, and a colleague's library lacks none.
    void embeddedInTheHarness()
    {
        Harness h = bomSample();
        for (Wire &w : h.wires)
            w.wireTypeId = u"t"_s;
        h.wires[0].identA = u"0"_s; // 18 AWG: BIG-0
        const Library used = usedLibraryEntries(h, identLibrary());
        QCOMPARE(used.identParts.size(), size_t(1));
        QCOMPARE(used.identParts[0].partNumber, u"BIG-0"_s);
        QCOMPARE(mergeLibraries(Library{}, used).identParts, used.identParts);
        QCOMPARE(mergeLibraries(used, used).identParts, used.identParts);
    }

    void fromCsv()
    {
        const io::PartsCsv example = io::readPartsCsv(io::partsCsvTemplate());
        QVERIFY2(example.problems.isEmpty(), qPrintable(example.problems.join(u'\n')));
        QCOMPARE(example.identParts.size(), size_t(1));
        const IdentPart &p = example.identParts[0];
        QCOMPARE(p.partNumber, u"EXAMPLE-I2"_s);
        QCOMPARE(p.digit, 2);
        QCOMPARE(p.color, u"RED"_s);
        QCOMPARE(p.size, u"1/8 in"_s);
        QCOMPARE(p.wireMinMm, std::optional(1.4));
        QCOMPARE(p.wireMaxMm, std::optional(2.1));
        QCOMPARE(io::readPartsCsv("Type,Part number,Digit\r\nident,X,12\r\n").problems.size(), 1);
        Library lib;
        int added = 0, replaced = 0;
        io::mergeImportedParts(lib, example, &added, &replaced);
        io::mergeImportedParts(lib, example, &added, &replaced);
        QCOMPARE(lib.identParts.size(), size_t(1));
    }
};

QTEST_APPLESS_MAIN(TestIdents)
#include "tst_idents.moc"
