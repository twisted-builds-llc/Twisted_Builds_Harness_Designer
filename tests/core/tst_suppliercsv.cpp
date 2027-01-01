// SPDX-License-Identifier: GPL-3.0-or-later
// Supplier files (#7). tests/data holds two real downloads (a DigiKey and a Mouser search for
// Deutsch DT housings, 12 rows each) and four more of contacts and wire seals, without their prices, stock, links and order numbers.
#include "io/PartsCsv.h"
#include "io/SupplierCsv.h"
#include "model/Library.h"

#include <QFile>
#include <QTest>

using namespace tbh;
using namespace tbh::io;
using namespace Qt::StringLiterals;

namespace {

QByteArray sampleFile(const char *name)
{
    QFile file(QStringLiteral(TBH_TEST_DATA_DIR "/") + QString::fromLatin1(name));
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
}

std::vector<SupplierPart> partsOf(const QByteArray &data, const Library &library = {})
{
    const SupplierTable table = readSupplierTable(data);
    return supplierParts(table, guessColumns(table.headers), library);
}

Gauge awg(double n)
{
    return {n, GaugeSystem::Awg};
}

} // namespace

class TestSupplierCsv : public QObject
{
    Q_OBJECT

private slots:
    void digikey()
    {
        const QByteArray data = sampleFile("digikey-search.csv");
        QVERIFY(!data.isEmpty());
        QVERIFY(!isPartsCsv(data));
        const auto parts = partsOf(data);
        QCOMPARE(parts.size(), size_t(12));
        for (const SupplierPart &p : parts) {
            QCOMPARE(p.type, SupplierPartType::Housing);
            QCOMPARE(p.manufacturer, u"TE Connectivity"_s);
            QCOMPARE(p.family, u"DT"_s);
        }
        QCOMPARE(parts[0].partNumber, u"DT04-3P-CE03"_s);
        QCOMPARE(parts[0].description, u"REC 3P BLK E CAP, Receptacle, Black"_s);
        QCOMPARE(parts[0].gender, Gender::Male);
        QCOMPARE(parts[0].cavities, u"1-3"_s);
        QCOMPARE(parts[2].partNumber, u"DT06-08SD-CE05"_s);
        QCOMPARE(parts[2].gender, Gender::Female);
        QCOMPARE(parts[2].cavities, u"1-8"_s);
        QCOMPARE(parts[7].partNumber, u"DT04-2P-RL05"_s); // its color is "-"
        QCOMPARE(parts[7].description, u"DT04-2P-RL05, Receptacle"_s);
        QCOMPARE(parts[11].cavities, u"1-18"_s);
    }

    void mouser()
    {
        const QByteArray data = sampleFile("mouser-search.csv");
        QVERIFY(!isPartsCsv(data));
        const auto parts = partsOf(data);
        QCOMPARE(parts.size(), size_t(12));
        for (const SupplierPart &p : parts)
            QCOMPARE(p.type, SupplierPartType::Housing);
        QCOMPARE(parts[0].partNumber, u"3-2448100-3"_s);
        QCOMPARE(parts[0].manufacturer, u"TE Connectivity"_s);
        QCOMPARE(parts[0].description, u"Blue, Sealed"_s); // Mouser's file has no description
        QCOMPARE(parts[0].cavities, u"1-2"_s);             // ="2 Position"
        QCOMPARE(parts[0].gender, Gender::None);
        QCOMPARE(parts[0].wireMin, std::optional(awg(20))); // ="20 AWG"
        QCOMPARE(parts[0].wireMax, std::optional(awg(14)));
        QCOMPARE(parts[10].partNumber, u"1-2448108-2"_s);
        QCOMPARE(parts[10].gender, Gender::Male); // Pin (Male)
    }

    // The same file twice: everything new, then nothing to do.
    void twiceChangesNothing()
    {
        for (const char *name : {"digikey-search.csv", "mouser-search.csv"}) {
            Library library;
            for (const SupplierPart &p : partsOf(sampleFile(name)))
                QCOMPARE(addSupplierPart(library, p).result, SupplierResult::Added);
            QCOMPARE(library.connectorParts.size(), size_t(12));
            QVERIFY(library.connectorParts[0].approximate);
            const Library before = library;
            for (const SupplierPart &p : partsOf(sampleFile(name), library))
                QCOMPARE(addSupplierPart(library, p).result, SupplierResult::Unchanged);
            QCOMPARE(library.connectorParts, before.connectorParts);
        }
    }

    // What the user entered stays; blanks are filled.
    void fillsBlanksOnly()
    {
        ConnectorPart mine;
        mine.partNumber = u"DT04-3P-CE03"_s;
        mine.description = u"My words"_s;
        mine.cavityLabels = {u"A"_s, u"B"_s, u"C"_s};
        mine.gender = Gender::Female;
        mine.terminals = {u"T1"_s};
        mine.cavitySizes = {u"16"_s, u"16"_s, u"16"_s};
        Library library;
        library.connectorParts = {mine};
        const SupplierPart part = partsOf(sampleFile("digikey-search.csv"), library)[0];
        const SupplierOutcome outcome = addSupplierPart(library, part);
        QCOMPARE(outcome.result, SupplierResult::Filled);
        QCOMPARE(outcome.message, u"manufacturer, family"_s);
        ConnectorPart expected = mine;
        expected.manufacturer = u"TE Connectivity"_s;
        expected.family = u"DT"_s;
        QCOMPARE(library.connectorParts[0], expected); // still not approximate: only text was filled

        // A terminal's wire range goes in whole or not at all.
        PinPart half;
        half.kind = PinPartKind::Terminal;
        half.partNumber = u"T"_s;
        half.wireMin = awg(18);
        PinPart blank = half;
        blank.partNumber = u"U"_s;
        blank.wireMin.reset();
        library.pinParts = {half, blank};
        SupplierPart t;
        t.type = SupplierPartType::Terminal;
        t.wireMin = awg(20);
        t.wireMax = awg(16);
        t.partNumber = u"T"_s;
        QCOMPARE(addSupplierPart(library, t).result, SupplierResult::Unchanged);
        QCOMPARE(library.pinParts[0], half);
        t.partNumber = u"U"_s;
        QCOMPARE(addSupplierPart(library, t).result, SupplierResult::Filled);
        QCOMPARE(library.pinParts[1].wireMax, std::optional(awg(16)));
        QVERIFY(library.pinParts[1].approximate); // now holds a value to check
    }

    void types_data()
    {
        QTest::addColumn<QByteArray>("row"); // Category, Description, Positions, Wire Gauge
        QTest::addColumn<int>("type");
        auto row = [](const char *name, const char *cells, SupplierPartType type) {
            QTest::newRow(name) << QByteArray(cells) << int(type);
        };
        row("plug connector", ",DT PLUG ASM,3,", SupplierPartType::Housing);
        row("cavity plug", ",SEALING PLUG SIZE 16,,", SupplierPartType::Plug);
        row("wire seal", "Seals,GREEN,,", SupplierPartType::Seal);
        row("sealed is no seal", ",SEALED CONNECTOR,,", SupplierPartType::Housing);
        row("contact", "Contacts,SOCKET SIZE 16,,16-20 AWG", SupplierPartType::Terminal);
        row("wire size only", ",SOLID NICKEL,-,20 AWG", SupplierPartType::Terminal);
        row("boot", ",HEAT SHRINK BOOT 90 DEG,,", SupplierPartType::Boot);
        row("splice category", "Terminals - Wire Splice Connectors,22-18 AWG RED,2,18-22 AWG", SupplierPartType::Splice);
        row("butt splice", ",CONN BUTT SPLICE 16-14 AWG,,", SupplierPartType::Splice);
        row("unknown", ",RELAY 12V,,", SupplierPartType::Skip);
    }
    void types()
    {
        QFETCH(QByteArray, row);
        QFETCH(int, type);
        const auto parts = partsOf("Category,Description,Positions,Wire Gauge,MPN\n" + row + ",X1\n");
        QCOMPARE(int(parts.at(0).type), type);
        // The kind the library already has it as wins.
        Library library;
        PinPart seal;
        seal.kind = PinPartKind::Seal;
        seal.partNumber = u"X1"_s;
        library.pinParts = {seal};
        QCOMPARE(partsOf("Category,Description,Positions,Wire Gauge,MPN\n" + row + ",X1\n", library).at(0).type,
                 SupplierPartType::Seal);
    }

    void wireSizes_data()
    {
        QTest::addColumn<QString>("text");
        QTest::addColumn<QString>("expected"); // smallest wire / largest
        QTest::newRow("awg") << u"16-20 AWG"_s << u"20/16"_s;
        QTest::newRow("one") << u"18 AWG"_s << u"18/18"_s;
        QTest::newRow("mm2") << u"0.5-1.5 mm2"_s << u"0.5/1.5"_s;
        QTest::newRow("both units: the first") << u"14-18 AWG (0.75-2 mm\u00b2)"_s << u"18/14"_s;
        QTest::newRow("no unit") << u"16-20"_s << u"/"_s;
        QTest::newRow("aught") << u"2/0 AWG"_s << u"/"_s;
        QTest::newRow("words") << u"Various AWG"_s << u"/"_s;
    }
    void wireSizes()
    {
        QFETCH(QString, text);
        const auto part = partsOf("MPN,Wire Gauge\nX,\"" + text.toUtf8() + "\"\n").at(0);
        const QString got = (part.wireMin ? QString::number(part.wireMin->value) : QString()) + u'/'
                            + (part.wireMax ? QString::number(part.wireMax->value) : QString());
        QTEST(got, "expected");
    }

    // Contacts and wire seals as users downloaded them (#7).
    void contacts()
    {
        const auto digikey = partsOf(sampleFile("digikey-contacts.csv"));
        QCOMPARE(digikey.size(), size_t(8));
        for (const SupplierPart &p : digikey)
            QCOMPARE(p.type, SupplierPartType::Terminal);
        QCOMPARE(digikey[0].partNumber, u"1060-20-0122"_s);
        QCOMPARE(digikey[0].wireMin, awg(22));
        QCOMPARE(digikey[0].wireMax, awg(16));
        QCOMPARE(digikey[1].wireMin, awg(10)); // one size
        QCOMPARE(digikey[1].wireMax, awg(10));
        QVERIFY(!digikey[4].wireMin); // "-"
        const auto mouser = partsOf(sampleFile("mouser-terminals.csv"));
        QCOMPARE(mouser.size(), size_t(9));
        for (const SupplierPart &p : mouser)
            QCOMPARE(p.type, SupplierPartType::Terminal);
        QCOMPARE(mouser[0].partNumber, u"1062-16-0622"_s);
        QCOMPARE(mouser[0].wireMin, awg(20));
        QCOMPARE(mouser[0].wireMax, awg(16));
        QVERIFY(mouser[0].description.contains(u"socket"_s, Qt::CaseInsensitive)); // it has no description
    }

    void seals()
    {
        const auto digikey = partsOf(sampleFile("digikey-seals.csv"));
        QCOMPARE(digikey.size(), size_t(9));
        for (const SupplierPart &p : digikey)
            QVERIFY2(p.type != SupplierPartType::Housing, qPrintable(p.partNumber));
        QCOMPARE(digikey[0].type, SupplierPartType::Seal); // "WIRE SEAL", though its type is "Plug"
        QCOMPARE(digikey[3].type, SupplierPartType::Plug); // "Plug, Sealing"
        const auto mouser = partsOf(sampleFile("mouser-seals.csv"));
        QCOMPARE(mouser.size(), size_t(5));
        for (const SupplierPart &p : mouser)
            QCOMPARE(p.type, p.partNumber == u"282081-1"_s ? SupplierPartType::Plug : SupplierPartType::Seal);
    }

    // Invented prices, in the two suppliers' ways of writing them.
    void prices()
    {
        const auto digikey = partsOf("DK Part #,Mfr Part #,Description,Price,@ qty,Min Qty\n1-ND,X1,PIN CONTACT,0.25,0,500\n2-ND,X2,PIN CONTACT,Quote,0,1\n");
        QCOMPARE(*digikey[0].price, 0.25);
        QCOMPARE(digikey[0].minQuantity, 500);
        QVERIFY(!digikey[1].price);
        const auto mouser = partsOf("Mouser Part Number,Mfr Part Number,Product,Pricing\n1,X1,Terminals,\"=\"\"$1.50\"\"\"\n");
        QCOMPARE(*mouser[0].price, 1.5);
        QCOMPARE(mouser[0].minQuantity, 1);

        Library library;
        QCOMPARE(addSupplierPart(library, digikey[0], u"2026-12-26"_s).result, SupplierResult::Added);
        const PartPrice *price = library.price(PriceKind::Part, u"X1"_s);
        QVERIFY(price);
        QCOMPARE(price->price, 0.25);
        QCOMPARE(price->minQuantity, 500);
        QCOMPARE(price->date, u"2026-12-26"_s);
        // The user's price stays, unless they ask for the file's.
        addSupplierPart(library, mouser[0], u"2027-01-01"_s);
        QCOMPARE(library.price(PriceKind::Part, u"X1"_s)->price, 0.25);
        addSupplierPart(library, mouser[0], u"2027-01-01"_s, true);
        QCOMPARE(library.price(PriceKind::Part, u"X1"_s)->price, 1.5);
        QCOMPARE(library.price(PriceKind::Part, u"X1"_s)->minQuantity, 1);
    }

    void needsItsCavities()
    {
        Library library;
        SupplierPart part = partsOf("MPN,Description\nX,HOUSING\n").at(0);
        QCOMPARE(addSupplierPart(library, part).result, SupplierResult::Problem);
        part.cavities = u"A1-B9"_s; // mixed prefixes
        QCOMPARE(addSupplierPart(library, part).result, SupplierResult::Problem);
        part.cavities = u"A1-A4"_s;
        QCOMPARE(addSupplierPart(library, part).result, SupplierResult::Added);
        QCOMPARE(library.connectorParts.at(0).cavityLabels.size(), 4);
        // Rows without a part number are left out.
        QCOMPARE(partsOf("MPN,Description\n,HOUSING\n").at(0).type, SupplierPartType::Skip);
    }

    void filesItCannotUse()
    {
        QVERIFY(!readSupplierTable({}).error.isEmpty());
        QVERIFY(!readSupplierTable("just some words\nand more\n").error.isEmpty());
        QVERIFY(!readSupplierTable("Mfr Part #,Mfr\n").error.isEmpty()); // no parts
        QVERIFY(readSupplierTable(QByteArray("PK\x03\x04zip", 7)).error.contains(u"CSV"_s));
        // Not a parts list: no part number column is found.
        const auto columns = guessColumns({u"Date"_s, u"Amount"_s});
        QCOMPARE(columns, (std::vector<SupplierField>{SupplierField::Ignore, SupplierField::Ignore}));
        // The supplier's own numbers are not the part number.
        QCOMPARE(guessColumns({u"DK Part #"_s, u"Mouser Part Number"_s, u"Mfr Part #"_s}).at(2), SupplierField::PartNumber);
        QCOMPARE(guessColumns({u"DK Part #"_s, u"Mouser Part Number"_s, u"Mfr Part #"_s}).at(0), SupplierField::Ignore);
    }

    void ownFormatIsStillRecognized()
    {
        QVERIFY(isPartsCsv(partsCsvTemplate()));
        QVERIFY(isPartsCsv("Type,Part number\n"));
        QVERIFY(!isPartsCsv("Type,Part number\nMachined,1060-16-0122\n")); // another supplier's columns
        QVERIFY(!isPartsCsv("nothing here"));
    }
};

QTEST_APPLESS_MAIN(TestSupplierCsv)
#include "tst_suppliercsv.moc"
