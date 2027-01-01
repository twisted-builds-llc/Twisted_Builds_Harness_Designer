// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

// The parts a harness file carries, beside the user's own parts library. The file's are used
// for its harness, so it comes out the same on every computer; here they are compared with the
// user's and taken into their library.

#include "model/Library.h"

namespace tbh {

// One entry of a library, prices aside.
using LibraryEntry = std::variant<WireType, Sleeving, ConnectorPart, PinPart, BootPart, IdentPart, CoaxPart,
                                  SplicePart>;
std::vector<LibraryEntry> libraryEntries(const Library &library);
// The library's entry with the id (part number, and kind or digit, for parts) of `like`.
std::optional<LibraryEntry> findEntry(const Library &library, const LibraryEntry &like);
// Adds it, in place of the one with its id if there is one.
void putEntry(Library &library, const LibraryEntry &entry);
void removeEntry(Library &library, const LibraryEntry &like);

// What a harness is calculated with: the user's library (in its order) with the `embedded`
// entries of the harness file in place of the user's own, and before them for automatic choices
// (Library::fromFile). A picture or tools the file's part lacks are taken from the user's.
Library harnessLibrary(const Library &user, const Library &embedded);

// `embedded` without the entries and prices the user changed in their library (`before` to
// `after`, the merged libraries), so that the open harness uses the edit. An ident marker
// checked now also takes the place of the file's unchecked ones for its digit.
Library embeddedAfterEdits(const Library &embedded, const Library &before, const Library &after);

// "Terminal", "Wire type"...
QString entryTypeName(const LibraryEntry &entry);
// Its part number, or a wire type's or sleeving's name.
QString entryName(const LibraryEntry &entry);

struct EntryDifference
{
    QString field;
    QString file, mine; // as shown; empty = not given
};
// What differs, for showing side by side; lengths in `units`. Whether an entry is marked
// approximate is no difference, nor is a picture or tools that only the user's has.
std::vector<EntryDifference> entryDifferences(const LibraryEntry &file, const LibraryEntry &mine, Units units);

// `file` renamed to stand beside the entry of its name in `library`: "DT04-2P (1)", or the next
// free number. Where one of the numbered entries already is this part, that one.
struct NumberedCopy
{
    LibraryEntry entry;
    bool alreadyThere = false;
};
NumberedCopy numberedCopy(const LibraryEntry &file, const Library &library);

struct FilePart
{
    LibraryEntry file;
    std::optional<LibraryEntry> mine; // the user's of the same id; nullopt = not in their library
    QString savedAs;                  // the numbered copy of it in the user's library, if any
    bool same = false;                // as the user's
    bool differs() const { return mine && !same; }
};
// The parts the harness uses. `library`: harnessLibrary().
std::vector<FilePart> fileParts(const Harness &harness, const Library &library, const Library &user);

enum class FilePartAction {
    Leave,     // the file's part in this harness, the user's library as it is
    UseMine,   // the user's part in this harness
    KeepBoth,  // the file's into the library as a numberedCopy(), beside the user's
    Overwrite, // the file's into the library, in place of the user's
    Add,       // the file's into the library, which has none
};
// Does `actions[i]` for `parts[i]`: changes `writable`, the library edits are saved to, and
// `embedded`, the harness's own parts. `user`: every library merged.
void applyFilePartActions(const std::vector<FilePart> &parts, const std::vector<FilePartAction> &actions, Library user,
                          Library *writable, Library *embedded);

} // namespace tbh
