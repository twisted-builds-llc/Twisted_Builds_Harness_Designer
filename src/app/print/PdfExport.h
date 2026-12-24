// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

// Printable build package: one PDF with the layout, the schematic, the wire cut list and
// the connector pinouts, each sheet framed with a title block. Always black on white,
// whatever the app theme.

#include "model/HarnessModel.h"

#include <QImage>
#include <QPageSize>

#include <limits>
#include <optional>

class QPagedPaintDevice;

namespace tbh::app {

struct PdfExportOptions
{
    QPageSize pageSize{QPageSize::Letter}; // printed in landscape
    bool showBundleDiameters = true;
    // Columns of the printed wire cut list, by key (cutListColumnKeys()), in order; columns
    // left out are not printed. Empty: cutListPrintColumnKeys().
    QStringList cutListColumns;
    // The harness description: the full text in the layout sheet's Notes box, and with
    // `titleDescription` also the Description row of every title block (Dale's decision 1:
    // one switch for both; Phase 11: the row its own sub-option). Off prints the sheets as
    // for a harness without a description.
    bool description = true;
    // Flag notes: their symbols on the layout sheet and their text in the Notes box.
    bool flagNotes = true;
    // Company logo and boilerplate text (app-wide preferences): printed in a row at the top
    // of every sheet's title block when either is set. Up to 3 lines of text are used.
    QImage logo;
    QString companyText;
    // Bill of materials sheets after the pinouts (the BOM tab's tables except the cut list).
    bool bom = false;
    // BOM balloons (Phase 10 item 2): an Item column first in the printed BOM (numbers as
    // bom::itemNumbers()) and, on the layout sheets, numbered balloons at the parts. Off by
    // default, so the printout is as before.
    bool balloons = false;
    // Which sheets the build package has (Phase 9 A; each on by default, so the package is
    // as before). Left out, a sheet is simply not printed and "Sheet N of M" counts only the
    // sheets printed. The layout sheets carry the Notes box. The cut list alone
    // (PrintContent::CutList) ignores these.
    bool layout = true;
    bool schematic = true;
    // The "All Sheets" page before a schematic of several sheets (#26).
    bool schematicOverview = true;
    bool cutList = true;
    // Dale (#16): the cut list's Supplied (pre-made) table; on by default.
    bool suppliedWires = true;
    bool pinouts = true;
    // After the pinouts, when the parts library has them for the parts used: pictures of the
    // connectors (#28) and the tools for the terminals (#27). Not with hidePartNumbers.
    bool connectorViews = true;
    bool tooling = true;
    // The revision history (#21) as the last sheet, when the harness has one.
    bool revisions = true;
    // Phase 9 D, share-safe copies (all off by default): leave out part numbers (connectors,
    // terminals, seals, plugs, backshells, boots, cables, splices, ring terminals, ties and
    // the BOM's part number column; the harness's own part number in the title block stays),
    // manufacturer names, and lengths (layout dimensions and distances, the cut list's cut
    // length, cable run and lay lengths, the BOM's length columns).
    bool hidePartNumbers = false;
    bool hideManufacturers = false;
    bool hideLengths = false;
    // Dale (#16 round): the harness's own part number in every title block (its label stays).
    // Off by default and in the Customer review preset.
    bool hideHarnessPartNumber = false;
    // A notice under every sheet's heading, e.g. "CONFIDENTIAL - for review only. © {year}
    // {company}" (see noticeText()). `companyName`: Preferences company name, used when the
    // harness names no copyright owner. Nothing is printed when `notice` is off.
    bool notice = false;
    QString noticeText;
    QString companyName;
    // Phase 9 E, File > Export / Print Current Sheet: only the layout, or only one schematic
    // sheet (`onlySchematicSheet`, a sheet id; empty = the first), printed as that sheet is
    // in the full package ("Sheet 1 of 1"). The sheet choices above are then not used.
    enum class Only { Package, Layout, Schematic };
    Only only = Only::Package;
    QString onlySchematicSheet;
    // Phase 11 (#9 / #12): the description's one-line row in every title block, as well as
    // the Notes box. Off by default, so the description prints once (Dale's decision); only
    // with `description`.
    bool titleDescription = false;
    // Phase 11 (#12): the layout sheet drawn as View > Layout Wires > Single Line (one solid
    // line per segment, "N wires" in its caption). Follows the view (viewSettings()).
    bool singleLineWires = false;
    // Circuits listed under splices and eyelets on the schematic (View > Show Splice Circuits).
    bool connectionLists = false;
    // At least one sheet chosen for the build package (one that is sure to print: the
    // connector views, tooling and revision history do only when there are any).
    bool anySheet() const { return layout || schematic || cutList || pinouts || bom; }
};

// The default notice text (translated): "CONFIDENTIAL - for review only. © {year} {company}".
QString defaultNoticeText();
// `text` with {year} and {company} filled in. Without a company the copyright part goes:
// from a "©" before {company} (or {company} alone) to the end of that sentence, so the
// default reads "CONFIDENTIAL - for review only." (REQUIREMENTS.md R2: no built-in name).
QString noticeText(const QString &text, const QString &company, int year);
// The harness as printed with `options`' share-safe choices: part numbers (the harness's own
// too, with hideHarnessPartNumber) and manufacturer names cleared where they are asked to be hidden.
Harness shareSafeHarness(Harness harness, const PdfExportOptions &options);

// The layout sheet's page as it lies over the drawing (#22), in scene coordinates: the sheet
// is always filled by the whole drawing, so the page grows and moves with it.
struct LayoutPage
{
    QRectF paper;      // the sheet of paper, with the exported PDF's margins
    QRectF frame;      // the printed frame
    QRectF titleBlock;
    QRectF notesBox;   // null without notes
    QRectF drawing;    // the part the drawing has: the harness touches it across or down

    bool operator==(const LayoutPage &) const = default;
};
// For an export with `options` (their page size, too). nullopt when nothing is placed.
// `factoryHarness`: the sheet with the factory harness, or the add-on alone.
std::optional<LayoutPage> layoutPageInScene(const HarnessModel &model, const PdfExportOptions &options,
                                            bool factoryHarness = true);

// Lays rectangles of `sizes` out in rows, in order, at the one scale that makes them as large
// as fits in `area` (#26), `gap` apart and each with `labelHeight` free above it. The block is
// centred across and starts at the top; one rectangle per size, relative to the area.
// `maxScale` limits that scale.
std::vector<QRectF> tileInRows(const std::vector<QSizeF> &sizes, const QSizeF &area, qreal gap, qreal labelHeight,
                               qreal maxScale = std::numeric_limits<qreal>::max());

// Keys of the wire cut list's columns, in the order of the BOM's Cut List tab: cut, number,
// circuit, wire, endA, endB, color, gauge, type, cable, length, note.
QStringList cutListColumnKeys();
// The printed cut list's default order: From and To (endA, endB) after the cut length.
QStringList cutListPrintColumnKeys();
// The printed wire cut list's text, for checking: the header row, then one row per wire, with
// the columns `keys` (empty: cutListPrintColumnKeys()). Check boxes are empty cells.
std::vector<QStringList> cutListText(const Harness &harness, const Library &library, const QStringList &keys);

// What to print: the whole package, or only the cut list sheets (wire cut list and cables).
enum class PrintContent { BuildPackage, CutList };

// Writes the package for `model`'s harness to `path`. Returns the number of sheets written,
// or 0 with `*error` set if the file could not be written.
int exportBuildPackage(const HarnessModel &model, const QString &path, const PdfExportOptions &options,
                       QString *error);
// The cut list sheets alone, in cutting order, with the title block.
int exportCutList(const HarnessModel &model, const QString &path, const PdfExportOptions &options, QString *error);

// Paints `content` onto `device` (a PDF writer or a printer) using its page layout and
// resolution; `options.pageSize` is not applied here. Returns the number of sheets, or 0
// with `*error` set.
int paintSheets(const HarnessModel &model, QPagedPaintDevice &device, PrintContent content,
                const PdfExportOptions &options, QString *error);

} // namespace tbh::app
