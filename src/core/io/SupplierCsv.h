// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

// Parts from a supplier's file (#7), such as the table DigiKey and Mouser let you download from
// a search. The file is one the user saved: nothing here uses the network. Each column is given
// a meaning by its header (guessColumns()), which the user can change, so files from other
// suppliers work too. Parts already in the library only get their blank fields filled.
//
// Suppliers' order numbers and stock are left out: the library holds the maker's parts.

#include "model/Harness.h"

#include <QByteArray>
#include <QStringList>

#include <optional>
#include <vector>

namespace tbh::io {

// What a column of the file is used as.
enum class SupplierField {
    Ignore,
    PartNumber,   // the maker's
    Manufacturer,
    Description,
    AddToDescription, // color, sealed or not...: joined to the description
    Family,       // series
    Category,     // helps tell housings from terminals; not stored
    Positions,    // "2", "2 Position"
    Contacts,     // "Male Pin", "Socket (Female)"
    WireMin,      // "20 AWG"
    WireMax,
    WireRange,    // "16-20 AWG"
    ContactSize,
    Price,        // "$1.66"
    MinQuantity,  // the price is for buying at least this many
};
constexpr int kSupplierFieldCount = int(SupplierField::MinQuantity) + 1;

struct SupplierTable
{
    struct Row
    {
        int line = 0;
        QStringList cells; // one per header, cleaned: ="20 AWG" -> 20 AWG, "-" -> empty
    };
    QStringList headers;
    std::vector<Row> rows;
    QString error; // why the file cannot be used; empty = it can
};

SupplierTable readSupplierTable(const QByteArray &data);

// The header as saved with the user's choices: lower case, letters and digits only.
QString supplierHeaderKey(const QString &header);
// One per header. A field that takes one column is given to the first that fits.
std::vector<SupplierField> guessColumns(const QStringList &headers);
// Whether several columns may have the same field.
bool takesSeveralColumns(SupplierField field);

enum class SupplierPartType { Skip, Housing, Terminal, Seal, Plug, Boot, Splice };

// One part of the file, as it would be added.
struct SupplierPart
{
    int line = 0;
    SupplierPartType type = SupplierPartType::Skip;
    QString partNumber;
    QString manufacturer;
    QString description;
    QString family;
    Gender gender = Gender::None;
    QString cavities; // housings: a label pattern (expandPinPattern()), "1-12" from the positions
    std::optional<Gauge> wireMin; // the smaller wire
    std::optional<Gauge> wireMax;
    QString contactSize;
    std::optional<double> price;
    int minQuantity = 1;
};

// The parts of `table`, one per row, with their types guessed: the kind the library has the
// part number as, else from the columns and words of the row. Skip where nothing tells.
std::vector<SupplierPart> supplierParts(const SupplierTable &table, const std::vector<SupplierField> &columns,
                                        const Library &library);

enum class SupplierResult {
    Skipped,   // type Skip
    Added,
    Filled,    // was in the library: blank fields filled
    Unchanged, // was in the library, nothing to fill
    Problem,   // cannot be added, see the message
};

struct SupplierOutcome
{
    SupplierResult result = SupplierResult::Skipped;
    QString message; // what is wrong (Problem) or which fields were filled (Filled)
};

// Adds `part` to `library`, or fills the blank fields of the entry with its part number and
// type; what is there already is never changed. New parts, and parts given a technical value,
// are marked approximate: supplier tables have mistakes, so check the datasheet. Its price is
// noted as of `date` ("2026-12-26"); with `updatePrices` it replaces one that is there.
SupplierOutcome addSupplierPart(Library &library, const SupplierPart &part, const QString &date = {},
                                bool updatePrices = false);

} // namespace tbh::io
