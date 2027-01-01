// SPDX-License-Identifier: GPL-3.0-or-later
#include "io/PartsCsv.h"
#include "model/Library.h"

#include <QTest>

using namespace tbh;
using namespace tbh::io;
using namespace Qt::StringLiterals;

class TestPartsCsv : public QObject
{
    Q_OBJECT

private slots:
    void readsAllTypes()
    {
        // Columns in another order, an extra column, a quoted list with commas, a quoted
        // description with a comma and a doubled quote, CRLF line ends and a byte order mark.
        const QByteArray csv = "\xEF\xBB\xBF"
                               "Part Number,Type,Notes,Cavities,Contacts,Terminals,Plugs,Wire from,Wire to,"
                               "Insulation min (mm),Insulation max (mm),Description\r\n"
                               "DT06-2S,Housing,ignored,1-2,sockets,\"T16, T14\",114017,,,,,\r\n"
                               "T16,terminal,,,,,,20 AWG,16,1.35,3.05,\"Socket, size 16 \"\"solid\"\"\"\r\n"
                               "\r\n"
                               "114017,plug,,,,,,,,,,\r\n";
        const PartsCsv parts = readPartsCsv(csv);
        QVERIFY2(parts.problems.isEmpty(), qPrintable(parts.problems.join(u'\n')));
        QCOMPARE(parts.connectorParts.size(), size_t(1));
        const ConnectorPart &housing = parts.connectorParts[0];
        QCOMPARE(housing.partNumber, u"DT06-2S"_s);
        QCOMPARE(housing.gender, Gender::Female);
        QCOMPARE(housing.cavityLabels, (QStringList{u"1"_s, u"2"_s}));
        QCOMPARE(housing.terminals, (QStringList{u"T16"_s, u"T14"_s}));
        QCOMPARE(housing.plugs, QStringList{u"114017"_s});
        QVERIFY(!housing.approximate);
        QCOMPARE(parts.pinParts.size(), size_t(2));
        const PinPart &terminal = parts.pinParts[0];
        QCOMPARE(terminal.kind, PinPartKind::Terminal);
        QCOMPARE(terminal.description, u"Socket, size 16 \"solid\""_s);
        QCOMPARE(terminal.wireMin, std::optional<Gauge>(Gauge{20, GaugeSystem::Awg}));
        QCOMPARE(terminal.wireMax, std::optional<Gauge>(Gauge{16, GaugeSystem::Awg})); // no unit: AWG
        QCOMPARE(terminal.insulationMinMm, std::optional<double>(1.35));
        QCOMPARE(terminal.insulationMaxMm, std::optional<double>(3.05));
        QCOMPARE(parts.pinParts[1].kind, PinPartKind::Plug);
    }

    void semicolonsAndProblems()
    {
        // Semicolon separated (European Excel); bad rows are reported with their line and
        // skipped; a repeated part number keeps its last row.
        const QByteArray csv = "Type;Part number;Cavities;Wire from;Insulation min\n"
                               "housing;H1;A1-B3;;\n"       // line 2: mixed prefix
                               "terminal;T1;;thick;\n"      // line 3: bad wire size
                               "seal;S1;;;-2\n"             // line 4: bad diameter
                               "relay;R1;;;\n"              // line 5: unknown type
                               ";;1-2;;\n"                  // line 6: no part number
                               "seal;S2;;;1.5\n"
                               "seal;S2;;;1.7\n";
        const PartsCsv parts = readPartsCsv(csv);
        QCOMPARE(parts.problems.size(), 5);
        for (int i = 0; i < 5; ++i)
            QVERIFY2(parts.problems[i].startsWith(u"Line %1:"_s.arg(i + 2)), qPrintable(parts.problems[i]));
        QVERIFY(parts.connectorParts.empty());
        QCOMPARE(parts.pinParts.size(), size_t(1));
        QCOMPARE(parts.pinParts[0].insulationMinMm, std::optional<double>(1.7));
    }

    void missingHeader()
    {
        QCOMPARE(readPartsCsv("").problems.size(), 1);
        const PartsCsv parts = readPartsCsv("Part,Kind\nX,seal\n");
        QCOMPARE(parts.problems.size(), 1);
        QVERIFY(parts.pinParts.empty());
    }

    void contactSizes()
    {
        // One "Contact size" column: cavity sizes on housings, the part's size on terminals and
        // plugs. "Contact sizes" is read for housings too. A bad size list skips the row.
        const QByteArray csv = "Type,Part number,Cavities,Contact size,Contact sizes\n"
                               "housing,HDP-6,1-6,\"20: 1-4; 16: 5, 6\",\n"
                               "housing,HDP-2,1-2,,12: 1-2\n"
                               "housing,BAD,1-2,20: 3,\n" // line 4: no cavity 3
                               "terminal,T20,,20,\n"
                               "plug,P16,,16,\n";
        const PartsCsv parts = readPartsCsv(csv);
        QCOMPARE(parts.problems.size(), 1);
        QVERIFY2(parts.problems[0].startsWith(u"Line 4:"_s), qPrintable(parts.problems[0]));
        QCOMPARE(parts.connectorParts.size(), size_t(2));
        QCOMPARE(parts.connectorParts[0].cavitySizes,
                 (QStringList{u"20"_s, u"20"_s, u"20"_s, u"20"_s, u"16"_s, u"16"_s}));
        QCOMPARE(parts.connectorParts[1].cavitySizes, (QStringList{u"12"_s, u"12"_s}));
        QCOMPARE(parts.pinParts.size(), size_t(2));
        QCOMPARE(parts.pinParts[0].contactSize, u"20"_s);
        QCOMPARE(parts.pinParts[1].contactSize, u"16"_s);
        // The template shows it: a housing with two sizes.
        const PartsCsv example = readPartsCsv(partsCsvTemplate());
        QCOMPARE(example.connectorParts[0].cavitySizes, (QStringList{u"16"_s, u"16"_s, u"12"_s, u"12"_s}));
        QCOMPARE(example.pinParts[0].contactSize, u"16"_s);
    }

    // #27 / #28: tool columns, and what an import without them must not take away.
    void tools()
    {
        const PartsCsv example = readPartsCsv(partsCsvTemplate());
        QCOMPARE(example.pinParts[0].tools,
                 (PinPart::Tools{u"EXAMPLE-CRIMPER"_s, u"EXAMPLE-LOCATOR"_s, u"EXAMPLE-EXTRACTOR"_s, {}}));
        QVERIFY(example.pinParts[1].tools.isEmpty());
        const PartsCsv shortNames =
            readPartsCsv("Type,Part number,Extraction,Insertion\r\nterminal,T9,EX,IN\r\n");
        QCOMPARE(shortNames.pinParts.at(0).tools, (PinPart::Tools{{}, {}, u"EX"_s, u"IN"_s}));
        Library library;
        library.pinParts = example.pinParts;
        library.connectorParts = example.connectorParts;
        library.connectorParts[0].viewImage = "picture";
        library.connectorParts[0].viewImageScale = 150;
        library.connectorParts[0].layoutImage = "outline";
        library.connectorParts[0].layoutImageSize = 90;
        const PartsCsv plain = readPartsCsv("Type,Part number,Description,Cavities\r\nterminal,EXAMPLE-T1,New text,\r\n"
                                            "housing,EXAMPLE-H4,New housing,1-4\r\n");
        int added = 0, replaced = 0;
        mergeImportedParts(library, plain, &added, &replaced);
        QCOMPARE(added, 0);
        QCOMPARE(replaced, 2);
        const PinPart *t1 = library.pinPart(PinPartKind::Terminal, u"EXAMPLE-T1"_s);
        QCOMPARE(t1->description, u"New text"_s);
        QCOMPARE(t1->tools.crimper, u"EXAMPLE-CRIMPER"_s);
        QCOMPARE(library.connectorPart(u"EXAMPLE-H4"_s)->viewImage, QByteArray("picture"));
        QCOMPARE(library.connectorPart(u"EXAMPLE-H4"_s)->viewImageScale, 150);
        QCOMPARE(library.connectorPart(u"EXAMPLE-H4"_s)->layoutImage, QByteArray("outline"));
        QCOMPARE(library.connectorPart(u"EXAMPLE-H4"_s)->layoutImageSize, 90.0);
    }

    void templateReadsBack()
    {
        const PartsCsv parts = readPartsCsv(partsCsvTemplate());
        QVERIFY2(parts.problems.isEmpty(), qPrintable(parts.problems.join(u'\n')));
        QCOMPARE(parts.connectorParts.size(), size_t(1));
        QCOMPARE(parts.connectorParts[0].cavityLabels.size(), 4);
        QCOMPARE(parts.connectorParts[0].terminals, (QStringList{u"EXAMPLE-T1"_s, u"EXAMPLE-T2"_s}));
        QCOMPARE(parts.connectorParts[0].accessories,
                 (std::vector<HousingAccessory>{HousingAccessory{u"Wedgelock"_s, u"EXAMPLE-W4"_s, 1},
                                                HousingAccessory{u"TPA"_s, u"EXAMPLE-TPA"_s, 2}}));
        // A housing whose accessories cannot be read is skipped with the reason.
        const PartsCsv bad = readPartsCsv("Type,Part number,Cavities,Accessories\r\nhousing,H2,1-2,W2S\r\n");
        QVERIFY(bad.connectorParts.empty());
        QCOMPARE(bad.problems.size(), 1);
        QVERIFY2(bad.problems[0].contains(u"H2: accessories"_s), qPrintable(bad.problems[0]));
        QCOMPARE(parts.pinParts.size(), size_t(5));
        QCOMPARE(parts.pinParts[2].lines, (QStringList{u"Center"_s, u"Shield"_s}));
        QCOMPARE(parts.pinParts[1].wireMax, std::optional<Gauge>(Gauge{1.5, GaugeSystem::Mm2}));
        // EXAMPLE-T1 is dual-rated: "20 AWG / 0.5 mm2" to "16 AWG / 1.5 mm2".
        QCOMPARE(parts.pinParts[0].wireMin, std::optional<Gauge>(Gauge{20, GaugeSystem::Awg}));
        QCOMPARE(parts.pinParts[0].wireMinMm2, std::optional<double>(0.5));
        QCOMPARE(parts.pinParts[0].wireMax, std::optional<Gauge>(Gauge{16, GaugeSystem::Awg}));
        QCOMPARE(parts.pinParts[0].wireMaxMm2, std::optional<double>(1.5));
        QCOMPARE(parts.pinParts[1].wireMaxMm2, std::nullopt);
        // Two sizes of one unit are not a dual rating: the row is skipped with the reason.
        const PartsCsv pair = readPartsCsv("Type,Part number,Wire from\r\nterminal,T2,20 AWG / 18 AWG\r\n");
        QVERIFY(pair.pinParts.empty());
        QCOMPARE(pair.problems.size(), 1);
        QVERIFY2(pair.problems[0].contains(u"16 AWG / 1.5 mm2"_s), qPrintable(pair.problems[0]));
        QCOMPARE(parts.bootParts.size(), size_t(1));
        QCOMPARE(parts.bootParts[0].connectors, QStringList{u"EXAMPLE-H4"_s});
    }

    void boots()
    {
        const QByteArray commas = "Type,Part number,Boot kind,Openings,Fits connectors,Material\n"
                                  "boot,B90,90-degree,A 30/12; B 14.5/5,\"DT06-4S, DT06-6S\",Polyolefin\n"
                                  "boot,BY,y,A; B; C,,\n"
                                  "boot,BAD1,sideways,A; B,,\n"
                                  "boot,BAD2,straight,A 10/20; B,,\n"
                                  "boot,BAD3,t,A; B,,\n"
                                  "boot,BAD4,straight,A x/1; B,,\n";
        const PartsCsv read = readPartsCsv(commas);
        QCOMPARE(read.bootParts.size(), size_t(2));
        const BootPart &b90 = read.bootParts[0];
        QCOMPARE(b90.kind, BootKind::Angle90);
        QCOMPARE(b90.material, u"Polyolefin"_s);
        QCOMPARE(b90.connectors, (QStringList{u"DT06-4S"_s, u"DT06-6S"_s}));
        QCOMPARE(b90.openings.size(), size_t(2));
        QCOMPARE(b90.openings[1].label, u"B"_s);
        QCOMPARE(b90.openings[1].expandedMm, std::optional(14.5));
        QCOMPARE(b90.openings[1].recoveredMm, std::optional(5.0));
        QCOMPARE(read.bootParts[1].kind, BootKind::YBreakout);
        QVERIFY(!read.bootParts[1].openings[0].expandedMm);
        // BAD1 unknown kind, BAD2 recovered above expanded, BAD3 a T with two openings,
        // BAD4 a size that is not a number.
        QCOMPARE(read.problems.size(), 4);
        QVERIFY(read.problems[0].startsWith(u"Line 4: BAD1"_s));
        QVERIFY(read.problems[1].contains(u"BAD2"_s));
        QVERIFY(read.problems[2].contains(u"BAD3"_s));
        QVERIFY(read.problems[3].startsWith(u"Line 7: BAD4"_s));

        Library library;
        library.bootParts = {read.bootParts[1]};
        int added = 0, replaced = 0;
        mergeImportedParts(library, read, &added, &replaced);
        QCOMPARE(added, 1);
        QCOMPARE(replaced, 1);
        QCOMPARE(library.bootParts.size(), size_t(2));
    }

    void prices()
    {
        const PartsCsv csv = readPartsCsv("Type,Part number,Cavities,Price\nHousing,H1,1-2,$2.40\nTerminal,T1,,0.21\nTerminal,T2,,\n");
        QCOMPARE(csv.prices.size(), size_t(2)); // T2's is blank
        Library library;
        library.setPrice({PriceKind::Part, u"T1"_s, 0.50, 100, u"2025-01-01"_s});
        library.setPrice({PriceKind::Part, u"T2"_s, 0.30, 1, {}});
        int added = 0, replaced = 0;
        mergeImportedParts(library, csv, &added, &replaced, u"2026-12-26"_s);
        QCOMPARE(library.price(PriceKind::Part, u"H1"_s)->price, 2.40);
        QCOMPARE(library.price(PriceKind::Part, u"T1"_s)->price, 0.21); // the file's, like the part itself
        QCOMPARE(library.price(PriceKind::Part, u"T1"_s)->date, u"2026-12-26"_s);
        QCOMPARE(library.price(PriceKind::Part, u"T2"_s)->price, 0.30); // a blank takes nothing away
    }

    void splices()
    {
        const PartsCsv parts = readPartsCsv(
            "Type,Part number,Wire from,Wire to,Splice style,Outer diameter (mm),Length (mm),Crimper,Price\n"
            "splice,B22,22 AWG,18 AWG,,3.2,15,CR-7,0.18\n"
            "splice,P16,16 AWG / 1.5 mm2,14 AWG,Parallel,,,,\n"
            "parallel splice,P10,12 AWG,10 AWG,,,,,\n"
            "splice,BAD1,,,round,,,,\n"
            "splice,BAD2,thick,,,,,,\n"
            "splice,BAD3,,,,-1,,,\n");
        QCOMPARE(parts.spliceParts.size(), size_t(3));
        QCOMPARE(parts.spliceParts[0].style, SpliceStyle::Butt);
        QCOMPARE(parts.spliceParts[0].wireMin, std::optional(Gauge{22, GaugeSystem::Awg}));
        QCOMPARE(parts.spliceParts[0].outerDiameterMm, std::optional(3.2));
        QCOMPARE(parts.spliceParts[0].lengthMm, std::optional(15.0));
        QCOMPARE(parts.spliceParts[1].style, SpliceStyle::Parallel);
        QCOMPARE(parts.spliceParts[1].wireMinMm2, std::optional(1.5));
        QCOMPARE(parts.spliceParts[2].style, SpliceStyle::Parallel);
        QCOMPARE(parts.problems.size(), 3);
        QCOMPARE(parts.prices.size(), size_t(1));

        // Imported again without the crimper: the one in the library stays.
        Library library;
        int added = 0, replaced = 0;
        mergeImportedParts(library, parts, &added, &replaced);
        QCOMPARE(added, 3);
        PartsCsv again = parts;
        again.spliceParts.resize(1);
        again.spliceParts[0].crimper.clear();
        added = replaced = 0;
        mergeImportedParts(library, again, &added, &replaced);
        QCOMPARE(replaced, 1);
        QCOMPARE(library.splicePart(u"B22"_s)->crimper, u"CR-7"_s);
    }

    void mergeReplacesByPartNumber()
    {
        Library library;
        ConnectorPart old;
        old.partNumber = u"H1"_s;
        old.description = u"old"_s;
        old.approximate = true;
        library.connectorParts = {old};
        PinPart seal;
        seal.kind = PinPartKind::Seal;
        seal.partNumber = u"X1"_s;
        library.pinParts = {seal};

        PartsCsv imported;
        ConnectorPart updated = old;
        updated.description = u"new"_s;
        updated.approximate = false;
        imported.connectorParts = {updated};
        PinPart terminal;
        terminal.partNumber = u"X1"_s; // same number, other kind: added
        imported.pinParts = {terminal};
        int added = 0, replaced = 0;
        mergeImportedParts(library, imported, &added, &replaced);
        QCOMPARE(added, 1);
        QCOMPARE(replaced, 1);
        QCOMPARE(library.connectorParts.size(), size_t(1));
        QCOMPARE(library.connectorPart(u"H1"_s)->description, u"new"_s);
        QVERIFY(!library.connectorPart(u"H1"_s)->approximate);
        QCOMPARE(library.pinParts.size(), size_t(2));
    }
};

QTEST_GUILESS_MAIN(TestPartsCsv)
#include "tst_partscsv.moc"
