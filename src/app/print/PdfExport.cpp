// SPDX-License-Identifier: GPL-3.0-or-later
#include "print/PdfExport.h"

#include "SelectionModel.h"
#include "bom/BomCsv.h"
#include "bom/Cost.h"
#include "bom/BuildSheets.h"
#include "calc/Idents.h"
#include "calc/Coax.h"
#include "calc/WireLength.h"
#include "layout/LayoutScene.h"
#include "model/Queries.h"
#include "print/Balloons.h"
#include "schematic/SchematicScene.h"
#include "ui/Format.h"
#include "ui/IdentStrip.h"
#include "ui/NoteItem.h"
#include "ui/PartImage.h"
#include "ui/WireColors.h"
#include "ui/properties/PanelWidgets.h"
#include "ui/theme/Theme.h"

#include <QCoreApplication>
#include <QDate>
#include <QFontMetricsF>
#include <QLocale>
#include <QPageLayout>
#include <QPainter>
#include <QPagedPaintDevice>
#include <QPdfWriter>

#include <algorithm>
#include <cmath>
#include <functional>
#include <limits>

namespace tbh::app {

namespace {

class Tr
{
    Q_DECLARE_TR_FUNCTIONS(PdfExport)
};

// Sheets are laid out in units of 1/1200 inch; sizes below are given in points (1/72 inch)
// through pt(). Devices at another resolution (printers) get a painter scale, which is why
// fonts are sized in these units (pixel sizes) rather than in points: a point size is
// resolved against the device and would be scaled twice.
constexpr int kResolution = 1200;
constexpr qreal pt(qreal points) { return points * kResolution / 72.0; }

const QColor kInk(0x1d, 0x20, 0x24);
const QColor kGrid(0xa0, 0xa4, 0xaa);
const QColor kCaption(0x5f, 0x64, 0x6b);
const QColor kHeaderFill(0xe4, 0xe6, 0xe9);
const QColor kStripeFill(0xf4, 0xf5, 0xf6);

QFont font(qreal points, bool bold = false)
{
    QFont f;
    f.setPixelSize(int(std::lround(pt(points))));
    f.setBold(bold);
    return f;
}

// Scenes drawn on paper: no grid, plain white.
class PrintSchematicScene : public SchematicScene
{
public:
    using SchematicScene::SchematicScene;

protected:
    void drawBackground(QPainter *painter, const QRectF &rect) override { painter->fillRect(rect, Qt::white); }
};

class PrintLayoutScene : public LayoutScene
{
public:
    using LayoutScene::LayoutScene;

protected:
    void drawBackground(QPainter *painter, const QRectF &rect) override { painter->fillRect(rect, Qt::white); }
};

// ---- Tables -------------------------------------------------------------------------

struct Column
{
    QString header;
    qreal weight; // share of the table width
    Qt::Alignment align = Qt::AlignLeft;
    // Notes (Phase 11): text too long for one line wraps in its cell, up to kNoteLines lines;
    // longer still, it prints in full under the table, the cell reading "see note N"
    // (fitNotes()), never cut short.
    bool footnotes = false;
    // Long text wraps (#12, item 5b): the row grows a line for each extra line of the
    // longest cell instead of cutting the text short (fitNotes()).
    bool wrap = false;
};

struct Cell
{
    QString text;
    QString wireColor;   // base color: draws a swatch before the text
    QString wireStripe;
    bool checkbox = false;
    // #29: ident markers, drawn as colored boxes in place of the text; fitNotes() breaks them
    // into lines.
    IdentEnds idents;
    std::vector<IdentLine> identLines;
};

Cell textCell(const QString &text)
{
    Cell cell;
    cell.text = text;
    return cell;
}

Cell checkboxCell()
{
    Cell cell;
    cell.checkbox = true;
    return cell;
}

QString colorText(const QString &base, const QString &stripe)
{
    return stripe.isEmpty() ? base : QStringLiteral("%1/%2").arg(base, stripe);
}

// Color code text with a swatch of the wire color in front.
Cell colorCell(const QString &base, const QString &stripe)
{
    Cell cell;
    cell.text = colorText(base, stripe);
    cell.wireColor = base;
    cell.wireStripe = stripe;
    return cell;
}

Cell identCell(const IdentEnds &ends)
{
    Cell cell;
    cell.text = calc::identText(ends.digitsA, ends.digitsB);
    cell.idents = ends;
    return cell;
}

struct TableBlock
{
    QString heading; // drawn above the table; empty = none
    std::vector<Column> columns;
    std::vector<std::vector<Cell>> rows;
    // Printed in full under the table, before its footnotes (a connector's notes).
    QStringList notes;
    // The lines under the table (notes, then footnotes), wrapped to its width by
    // fitNotes(); each takes a row's height and flows with the rows across sheets.
    QStringList footer;
    // Lines of text in each row (fitNotes(): wrapped cells); empty = one line each.
    std::vector<int> rowLines;
};

// Part of a block on one sheet.
struct BlockSlice
{
    const TableBlock *block;
    size_t firstRow;
    size_t rowCount;
    bool continued; // the block started on an earlier sheet
};

// Title block: a name row, a description row when the harness has a description, and
// three rows of two fields.
constexpr qreal kTitleNameHeight = pt(26);
constexpr qreal kTitleRowHeight = pt(20);

// The harness description on one line, for the title block ("" = no description row).
QString titleDescription(const HarnessInfo &info)
{
    return info.description.simplified();
}

// The company row (logo and boilerplate, D12-1/2/3): its height and the most text lines.
constexpr qreal kTitleCompanyHeight = pt(36);   // 0.5 in
constexpr qreal kLogoMaxWidth = pt(144);        // 2 in
constexpr int kCompanyTextLines = 3;

QStringList companyLines(const PdfExportOptions &options)
{
    QStringList lines;
    for (const QString &line : options.companyText.split(u'\n')) {
        if (!line.trimmed().isEmpty() && lines.size() < kCompanyTextLines)
            lines << line.trimmed();
    }
    return lines;
}

bool hasCompanyRow(const PdfExportOptions &options)
{
    return !options.logo.isNull() || !companyLines(options).isEmpty();
}

// The title block's Description row ("" = none). Phase 11, the description prints exactly
// once by default: with a layout sheet (`notesBox`) in its Notes box, so the row only with
// "also in the title block"; without one (schematic only, the cut list alone, Current Sheet
// of a schematic sheet) on this row of every title block. Nothing with Description off.
QString titleRow(const HarnessInfo &info, const PdfExportOptions &options, bool notesBox)
{
    return options.description && (options.titleDescription || !notesBox) ? titleDescription(info) : QString();
}

qreal titleBlockWidth(const QRectF &frame)
{
    return std::min(pt(320), frame.width() * 0.6);
}

constexpr qreal kRowHeight = pt(14);
constexpr qreal kIdentBox = pt(8.5); // height of an ident marker box
constexpr qreal kLineStep = pt(10); // each further line of a wrapped row (8 pt text)
constexpr qreal kHeadingHeight = pt(20);
constexpr qreal kBlockGap = pt(12);

qreal fixedHeight(const TableBlock &block)
{
    return (block.heading.isEmpty() ? 0 : kHeadingHeight) + kRowHeight;
}

// Height of row `index` of `block` (rows, then footer lines, each one line).
qreal rowHeight(const TableBlock &block, size_t index)
{
    const int lines = index < block.rowLines.size() ? block.rowLines[index] : 1;
    return kRowHeight + qreal(std::max(lines, 1) - 1) * kLineStep;
}

// Flows blocks down sheets of `height`. A block that does not fit in what is left of a
// sheet moves to the next one if it fits there whole; otherwise it is split, and each part
// repeats its heading and column headers.
std::vector<std::vector<BlockSlice>> paginate(const std::vector<TableBlock> &blocks, qreal height)
{
    std::vector<std::vector<BlockSlice>> sheets(1);
    qreal y = 0;
    auto newSheet = [&] {
        sheets.emplace_back();
        y = 0;
    };
    for (const TableBlock &block : blocks) {
        const qreal fixed = fixedHeight(block);
        size_t row = 0;
        bool continued = false;
        const size_t lines = block.rows.size() + size_t(block.footer.size()); // the footer flows like rows
        while (true) {
            const size_t left = lines - row;
            const qreal gap = sheets.back().empty() ? 0 : kBlockGap;
            const qreal room = height - y - gap - fixed;
            // Rows from `row` that fit in `room` (they may be taller than one line).
            size_t fit = 0;
            qreal used = 0;
            while (fit < left && used + rowHeight(block, row + fit) <= room + 1e-6)
                used += rowHeight(block, row + fit++);
            qreal rest = 0; // height of everything left of the block
            for (size_t i = row; i < lines; ++i)
                rest += rowHeight(block, i);
            if (!sheets.back().empty() && fit < left && (fixed + rest <= height || fit == 0)) {
                newSheet();
                continue;
            }
            if (fit == 0 && left > 0) { // a sheet too small for one row still makes progress
                fit = 1;
                used = rowHeight(block, row);
            }
            const size_t take = std::min(fit, left); // none for an empty table: header only
            sheets.back().push_back({&block, row, take, continued});
            y += gap + fixed + used;
            row += take;
            if (row >= lines)
                break;
            newSheet();
            continued = true;
        }
    }
    return sheets;
}

// Room for the "A" / "B" in front of ident markers that differ from end to end.
qreal identLabelWidth(const IdentEnds &ends)
{
    return ends.digitsA == ends.digitsB ? 0 : pt(8);
}

void drawSwatch(QPainter &p, const QRectF &box, const QString &base, const QString &stripe)
{
    paintWireSwatch(p, box, base, stripe, QPen(kInk, pt(0.5)));
}

// Returns the height used.
qreal drawSlice(QPainter &p, const BlockSlice &slice, const QRectF &area)
{
    const TableBlock &block = *slice.block;
    qreal y = area.top();
    if (!block.heading.isEmpty()) {
        p.setFont(font(10, true));
        p.setPen(kInk);
        const QString heading = slice.continued ? Tr::tr("%1 (continued)").arg(block.heading) : block.heading;
        p.drawText(QRectF(area.left(), y, area.width(), kHeadingHeight), Qt::AlignLeft | Qt::AlignVCenter, heading);
        y += kHeadingHeight;
    }

    qreal totalWeight = 0;
    for (const Column &c : block.columns)
        totalWeight += c.weight;
    std::vector<qreal> xs{area.left()};
    for (const Column &c : block.columns)
        xs.push_back(xs.back() + area.width() * c.weight / totalWeight);

    const qreal pad = pt(3);
    auto drawRow = [&](qreal top, const std::vector<Cell> &cells, bool header, bool shaded, qreal height) {
        const QRectF rowRect(area.left(), top, area.width(), height);
        if (header || shaded)
            p.fillRect(rowRect, header ? kHeaderFill : kStripeFill);
        p.setFont(font(8, header));
        const QFontMetricsF metrics(p.font(), p.device());
        for (size_t c = 0; c < block.columns.size(); ++c) {
            QRectF box(xs[c] + pad, top, xs[c + 1] - xs[c] - 2 * pad, height);
            const Cell &cell = cells[c];
            if (cell.checkbox) {
                const qreal side = pt(7);
                p.setPen(QPen(kInk, pt(0.6)));
                p.setBrush(Qt::NoBrush);
                p.drawRect(QRectF(box.center().x() - side / 2, box.center().y() - side / 2, side, side));
                continue;
            }
            if (!cell.identLines.empty()) {
                qreal lineTop = top + (height - qreal(cell.identLines.size() - 1) * kLineStep - kIdentBox) / 2;
                for (const IdentLine &line : cell.identLines) {
                    paintIdentLine(p, line, {box.left(), lineTop}, kIdentBox, identLabelWidth(cell.idents), QPen(kInk, pt(0.4)));
                    lineTop += kLineStep;
                }
                continue;
            }
            if (!cell.wireColor.isEmpty() && wireColor(cell.wireColor).isValid()) {
                const QRectF swatch(box.left(), box.center().y() - pt(3.5), pt(14), pt(7));
                drawSwatch(p, swatch, cell.wireColor, cell.wireStripe);
                box.setLeft(swatch.right() + pt(4));
            }
            p.setPen(kInk);
            const Qt::Alignment align = header ? Qt::AlignLeft : block.columns[c].align;
            if (cell.text.contains(u'\n')) { // wrapped (fitNotes()): a line each, centred as a block
                const QStringList lines = cell.text.split(u'\n');
                qreal lineTop = top + (height - kRowHeight - qreal(lines.size() - 1) * kLineStep) / 2;
                for (const QString &line : lines) {
                    p.drawText(QRectF(box.left(), lineTop, box.width(), kRowHeight), int(align | Qt::AlignVCenter), line);
                    lineTop += kLineStep;
                }
                continue;
            }
            if (metrics.horizontalAdvance(cell.text) > box.width()) {
                // Release build (other fonts: "Circ..." in a bold serif): a header or one-line
                // cell too wide for its column is drawn smaller, down to two thirds, and only
                // then cut short. Text that fits is drawn as always.
                QFont smaller = p.font(); // pixel sized (font())
                const int full = smaller.pixelSize();
                for (int size = full - 1; size * 3 >= full * 2; --size) {
                    smaller.setPixelSize(size);
                    if (QFontMetricsF(smaller, p.device()).horizontalAdvance(cell.text) <= box.width())
                        break;
                }
                p.setFont(smaller);
                p.drawText(box, int(align | Qt::AlignVCenter),
                           QFontMetricsF(smaller, p.device()).elidedText(cell.text, Qt::ElideRight, box.width()));
                p.setFont(font(8, header));
                continue;
            }
            p.drawText(box, int(align | Qt::AlignVCenter), cell.text);
        }
        p.setPen(QPen(kGrid, pt(0.4)));
        p.drawLine(rowRect.bottomLeft(), rowRect.bottomRight());
    };

    // Rows of the table in this slice, then lines of its footer.
    const size_t end = slice.firstRow + slice.rowCount;
    const size_t tableEnd = std::min(end, block.rows.size());
    if (slice.firstRow < tableEnd) {
        std::vector<Cell> header;
        for (const Column &c : block.columns)
            header.push_back(textCell(c.header));
        const qreal tableTop = y;
        drawRow(y, header, true, false, kRowHeight);
        y += kRowHeight;
        for (size_t index = slice.firstRow; index < tableEnd; ++index) {
            drawRow(y, block.rows[index], false, index % 2 == 1, rowHeight(block, index));
            y += rowHeight(block, index);
        }
        p.setPen(QPen(kGrid, pt(0.4)));
        p.setBrush(Qt::NoBrush);
        for (const qreal x : xs)
            p.drawLine(QPointF(x, tableTop), QPointF(x, y));
        p.drawLine(QPointF(area.left(), tableTop), QPointF(area.right(), tableTop));
    }
    p.setFont(font(8));
    p.setPen(kInk);
    for (size_t index = std::max(slice.firstRow, block.rows.size()); index < end; ++index) {
        const QString &line = block.footer[qsizetype(index - block.rows.size())];
        p.drawText(QRectF(area.left() + pad, y, area.width() - 2 * pad, kRowHeight), int(Qt::AlignLeft | Qt::AlignVCenter),
                   line);
        y += kRowHeight;
    }
    return y - area.top();
}

// `text` broken into lines no wider than `width` at spaces (and at its own line breaks); a
// word wider than the line is broken between letters.
QStringList wrapText(const QString &text, const QFontMetricsF &metrics, qreal width)
{
    QStringList lines;
    for (const QString &paragraph : text.split(u'\n')) {
        QStringList words;
        for (QString word : paragraph.split(u' ', Qt::SkipEmptyParts)) {
            while (metrics.horizontalAdvance(word) > width && word.size() > 1) {
                qsizetype n = word.size() - 1;
                while (n > 1 && metrics.horizontalAdvance(word.left(n)) > width)
                    --n;
                words << word.left(n);
                word = word.mid(n);
            }
            words << word;
        }
        QString line;
        for (const QString &word : std::as_const(words)) {
            const QString longer = line.isEmpty() ? word : line + u' ' + word;
            if (!line.isEmpty() && metrics.horizontalAdvance(longer) > width) {
                lines << line;
                line = word;
            } else {
                line = longer;
            }
        }
        lines << line;
    }
    return lines;
}

// Lines a note may take in its own cell.
constexpr qsizetype kNoteLines = 3;

// Phase 11 (#12): in the columns marked `footnotes`, a cell too long for kNoteLines lines becomes
// "see note N" and its text is listed in full under the table, numbered; that list and the
// block's own notes are wrapped into its footer. `width`: the table's width on the sheet.
void fitNotes(std::vector<TableBlock> &blocks, QPainter &p, qreal width)
{
    const QFontMetricsF metrics(font(8), p.device());
    const qreal pad = pt(3); // as drawSlice()
    for (TableBlock &block : blocks) {
        qreal total = 0;
        for (const Column &c : block.columns)
            total += c.weight;
        QStringList footnotes;
        block.rowLines.assign(block.rows.size(), 1);
        for (size_t c = 0; c < block.columns.size(); ++c) {
            if (block.columns[c].wrap && total > 0) {
                const qreal room = width * block.columns[c].weight / total - 2 * pad;
                for (size_t r = 0; r < block.rows.size(); ++r) {
                    Cell &cell = block.rows[r][c];
                    qreal textRoom = room;
                    if (!cell.wireColor.isEmpty() && wireColor(cell.wireColor).isValid())
                        textRoom -= pt(18); // the swatch (drawSlice())
                    if (metrics.horizontalAdvance(cell.text) <= textRoom)
                        continue;
                    const QStringList lines = wrapText(cell.text, metrics, textRoom);
                    cell.text = lines.join(u'\n');
                    block.rowLines[r] = std::max(block.rowLines[r], int(lines.size()));
                }
            }
            for (size_t r = 0; total > 0 && r < block.rows.size(); ++r) {
                Cell &cell = block.rows[r][c];
                if (cell.idents.isEmpty())
                    continue;
                const qreal room = width * block.columns[c].weight / total - 2 * pad - identLabelWidth(cell.idents);
                cell.identLines = identLines(cell.idents, int(room / identBoxWidth(kIdentBox)));
                block.rowLines[r] = std::max(block.rowLines[r], int(cell.identLines.size()));
            }
            if (!block.columns[c].footnotes || total <= 0)
                continue;
            const qreal room = width * block.columns[c].weight / total - 2 * pad;
            for (size_t r = 0; r < block.rows.size(); ++r) {
                Cell &cell = block.rows[r][c];
                if (metrics.horizontalAdvance(cell.text) <= room)
                    continue;
                if (const QStringList lines = wrapText(cell.text, metrics, room); lines.size() <= kNoteLines) {
                    cell.text = lines.join(u'\n');
                    block.rowLines[r] = std::max(block.rowLines[r], int(lines.size()));
                    continue;
                }
                footnotes << QStringLiteral("%1. %2").arg(footnotes.size() + 1).arg(cell.text);
                cell.text = Tr::tr("see note %1").arg(footnotes.size());
            }
        }
        block.footer.clear();
        for (const QString &text : block.notes + footnotes)
            block.footer << wrapText(text, metrics, width - 2 * pad);
    }
}

// ---- Sheet content ------------------------------------------------------------------

// Whether any wire that is built has ident markers.
bool hasIdents(const Harness &harness)
{
    return std::any_of(harness.wires.begin(), harness.wires.end(), [](const Wire &w) {
        return !w.factory && !(calc::wireIdents(w, false).isEmpty() && calc::wireIdents(w, true).isEmpty());
    });
}

// `keys`: the columns to print, in order (cutListColumnKeys()); unknown keys are skipped, and
// so is "idents" where no wire has any.
TableBlock cutListBlock(const Harness &harness, const Library &library, const QStringList &keys)
{
    const Units units = harness.info.units;
    // Every column by key, in cutListColumnKeys() order.
    const std::vector<Column> all = {{Tr::tr("Cut"), 0.5, Qt::AlignCenter},
                                     {Tr::tr("#"), 0.5, Qt::AlignRight},
                                     // "Circuit", not "Circuit ID": that was cut short on Letter.
                                     {Tr::tr("Circuit"), 0.8, Qt::AlignLeft, false, true},
                                     {Tr::tr("Wire"), 1.7, Qt::AlignLeft, false, true},
                                     {Tr::tr("From"), 2.4, Qt::AlignLeft, false, true},
                                     {Tr::tr("To"), 2.4, Qt::AlignLeft, false, true},
                                     {Tr::tr("Color"), 1.7, Qt::AlignLeft, false, true},
                                     {Tr::tr("Gauge"), 1.0},
                                     {Tr::tr("Type"), 1.0, Qt::AlignLeft, false, true},
                                     {Tr::tr("Cable"), 1.2},
                                     {Tr::tr("Idents"), 1.2},
                                     {Tr::tr("Cut length"), 1.2, Qt::AlignRight},
                                     {Tr::tr("Note"), 1.3, Qt::AlignLeft, true}};
    const QStringList allKeys = cutListColumnKeys();
    const bool idents = hasIdents(harness);
    std::vector<int> picked;
    for (const QString &key : keys) {
        if (key == QLatin1String("idents") && !idents)
            continue; // no wire has markers: the room goes to the other columns
        const int index = int(allKeys.indexOf(key));
        if (index >= 0 && std::find(picked.begin(), picked.end(), index) == picked.end())
            picked.push_back(index);
    }
    TableBlock block;
    for (int index : picked)
        block.columns.push_back(all[size_t(index)]);
    const auto lines = bom::cutListInCuttingOrder(bom::buildBom(harness, library).cutList);
    int number = 0;
    for (const bom::CutLine &c : lines) {
        // Status and the pins' notes (Phase 11); fitNotes() wraps them, and moves
        // the longest under the table.
        const QString note = bom::cutLineNote(c, Tr::tr("Not routed"), Tr::tr("A branch has no length"),
                                              Tr::tr("Manual length"), bom::cableCutNotes(c, units));
        const std::vector<Cell> cells = {checkboxCell(),
                                         textCell(QString::number(++number)),
                                         textCell(c.circuitId),
                                         textCell(c.name),
                                         textCell(c.endA),
                                         textCell(c.endB),
                                         colorCell(c.baseColor, c.stripeColor),
                                         textCell(gaugeText(c.gauge)),
                                         textCell(c.wireTypeName),
                                         textCell(bom::cutLineCableText(c)),
                                         identCell({c.identsA, c.identsB, c.identColorsA, c.identColorsB}),
                                         textCell(c.cutMm ? formatLength(*c.cutMm, units) : QStringLiteral("—")),
                                         textCell(note)};
        std::vector<Cell> row;
        for (int index : picked)
            row.push_back(cells[size_t(index)]);
        block.rows.push_back(std::move(row));
    }
    return block;
}

// #16 (D12-5 a): wires that come with a pre-made part, not cut: check them against their
// part, and trim a lead with a bare end to the length shown. Empty without any.
std::vector<TableBlock> suppliedBlocks(const Harness &harness, const Library &library)
{
    const bom::Bom bom = bom::buildBom(harness, library);
    if (bom.supplied.empty())
        return {};
    const Units units = harness.info.units;
    TableBlock block;
    block.heading = Tr::tr("Supplied (pre-made)");
    block.columns = {{Tr::tr("Circuit"), 0.8},
                     {Tr::tr("Wire"), 1.7, Qt::AlignLeft, false, true},
                     {Tr::tr("From"), 2.2, Qt::AlignLeft, false, true},
                     {Tr::tr("To"), 2.2, Qt::AlignLeft, false, true},
                     {Tr::tr("Color"), 1.5},
                     {Tr::tr("Gauge"), 1.0},
                     {Tr::tr("Pre-made part"), 1.6, Qt::AlignLeft, false, true},
                     {Tr::tr("Supplied"), 1.1, Qt::AlignRight},
                     {Tr::tr("Trim to"), 1.1, Qt::AlignRight}};
    for (const bom::SuppliedLine &s : bom.supplied)
        block.rows.push_back({textCell(s.circuitId), textCell(s.name), textCell(s.endA), textCell(s.endB),
                              colorCell(s.baseColor, s.stripeColor), textCell(gaugeText(s.gauge)), textCell(s.partNumber),
                              textCell(s.suppliedMm ? formatLength(*s.suppliedMm, units) : QStringLiteral("—")),
                              textCell(s.trimToMm ? formatLength(*s.trimToMm, units) : QStringLiteral("—"))});
    // #29: markers go on supplied leads too.
    std::vector<IdentEnds> ends;
    for (const bom::SuppliedLine &s : bom.supplied)
        for (const Wire &w : harness.wires)
            if (w.id == s.wireId)
                ends.push_back(identEnds(library, w));
    if (std::any_of(ends.begin(), ends.end(), [](const IdentEnds &e) { return !e.isEmpty(); })) {
        block.columns.push_back({Tr::tr("Idents"), 1.2});
        for (size_t r = 0; r < block.rows.size() && r < ends.size(); ++r)
            block.rows[r].push_back(identCell(ends[r]));
    }
    return {block};
}

// Splice covering (Phase 12): the pieces to cut for splice coverings. Empty without any.
std::vector<TableBlock> spliceCoveringBlocks(const Harness &harness, const Library &library)
{
    const bom::Bom bom = bom::buildBom(harness, library);
    if (bom.spliceCoverings.empty())
        return {};
    TableBlock block;
    block.heading = Tr::tr("Splice coverings");
    block.columns = {{Tr::tr("Splice"), 1.0, Qt::AlignLeft, false, true},
                     {Tr::tr("Covering"), 1.2},
                     {Tr::tr("Part"), 3.0, Qt::AlignLeft, false, true},
                     {Tr::tr("Cut length"), 1.1, Qt::AlignRight}};
    for (const bom::SpliceCoveringLine &c : bom.spliceCoverings)
        block.rows.push_back({textCell(c.spliceLabel), textCell(bom::coveringKindName(c.kind)), textCell(c.part),
                              textCell(formatLength(c.lengthMm, harness.info.units))});
    return {block};
}

// One row per cable: what it is, its wires by circuit id, the twist and the run its wires
// share (where the jacket or braid goes). Empty without cables.
std::vector<TableBlock> cableBlocks(const Harness &harness, const Library &library)
{
    if (harness.cables.empty())
        return {};
    const Units units = harness.info.units;
    const calc::LayoutGraph graph(harness);
    TableBlock block;
    block.heading = Tr::tr("Cables");
    block.columns = {{Tr::tr("Cable"), 0.9},       {Tr::tr("Kind"), 2.0},          {Tr::tr("Part number"), 1.6},
                     {Tr::tr("Wires"), 2.4},       {Tr::tr("Shield"), 0.9},        {Tr::tr("One twist every"), 1.2},
                     {Tr::tr("Length"), 1.2, Qt::AlignRight}};
    auto circuitOf = [&](const QString &wireId) {
        const auto it = std::find_if(harness.wires.begin(), harness.wires.end(),
                                     [&](const Wire &w) { return w.id == wireId; });
        return it == harness.wires.end() ? QString() : (it->circuitId.isEmpty() ? it->name : it->circuitId);
    };
    for (const Cable &c : harness.cables) {
        QStringList kind;
        if (c.coax)
            kind << Tr::tr("coax");
        if (const auto ohm = calc::cableImpedanceOhm(library, c))
            kind << Tr::tr("%1 \u03a9").arg(*ohm);
        if (c.twisted)
            kind << Tr::tr("twisted");
        if (c.shielded() && !c.coax)
            kind << Tr::tr("shielded");
        kind << (c.source == CableSource::Bought ? Tr::tr("bought") : Tr::tr("built"));
        QStringList wires;
        for (const QString &id : c.wireIds)
            wires << circuitOf(id);
        const QString partNumber = c.source == CableSource::Bought ? c.partNumber : c.shieldPartNumber;
        std::optional<double> run = calc::cableTypedLengthMm(harness, c);
        if (!run)
            run = calc::cableRunLengthMm(graph, harness, c);
        // A bought cable is cut in one piece: as long as its line of the cut list (#34).
        if (const calc::CableCut cut = calc::boughtCableCut(harness, graph, c); !cut.wires.empty())
            run = cut.cutMm;
        // One conductor in a bought cable (a coax) is cut to that conductor's length.
        if (c.singleConductor() && c.source == CableSource::Bought) {
            run.reset();
            for (const Wire &w : harness.wires) {
                if (w.id != c.wireIds.front())
                    continue;
                if (const calc::WireLength length = calc::wireLength(harness, graph, w); length.isKnown())
                    run = length.cutMm;
            }
        }
        block.rows.push_back({textCell(c.label), textCell(kind.join(QStringLiteral(", "))), textCell(partNumber),
                              textCell(wires.join(QStringLiteral(", "))),
                              textCell(c.shielded() ? circuitOf(c.shieldWireId) : QStringLiteral("—")),
                              textCell(c.twisted && c.layLengthMm ? formatLength(*c.layLengthMm, units)
                                                                  : QStringLiteral("—")),
                              textCell(run ? formatLength(*run, units) : Tr::tr("No length"))});
    }
    return {block};
}

std::vector<TableBlock> pinoutBlocks(const Harness &harness, const Library &library)
{
    // Long circuit text, wire names and far ends wrap (item 5b).
    const std::vector<Column> columns = {{Tr::tr("Pin"), 0.7},
                                         {Tr::tr("Circuit"), 2.0, Qt::AlignLeft, false, true},
                                         {Tr::tr("Circuit ID"), 0.8},
                                         {Tr::tr("Wire"), 1.7, Qt::AlignLeft, false, true},
                                         {Tr::tr("Color"), 1.7},
                                         {Tr::tr("Gauge"), 1.0},
                                         {Tr::tr("Cable"), 0.9},
                                         {Tr::tr("Goes to"), 2.6, Qt::AlignLeft, false, true}};
    std::vector<TableBlock> blocks;
    for (const bom::PinoutTable &table : bom::printedPinoutTables(harness)) {
        TableBlock block;
        QStringList heading{table.title};
        heading << pinoutPartTexts(table);
        block.heading = heading.join(QStringLiteral(" — "));
        block.columns = columns;
        // Phase 11 (#12): pin notes in a Notes column, in the tables that have any; the
        // connector's notes under its table.
        const bool pinNotes = std::any_of(table.rows.begin(), table.rows.end(),
                                          [](const bom::PinoutRow &r) { return !r.notes.isEmpty(); });
        // #29: the markers on this end of each wire, in the tables that have any.
        const bool idents = std::any_of(table.rows.begin(), table.rows.end(),
                                        [](const bom::PinoutRow &r) { return !r.idents.isEmpty(); });
        // #39: which contact and seal goes in each cavity, in the tables that name any (so not in a
        // copy with part numbers hidden).
        const bool terminals = std::any_of(table.rows.begin(), table.rows.end(),
                                           [](const bom::PinoutRow &r) { return !r.terminalPartNumber.isEmpty(); });
        const bool seals = std::any_of(table.rows.begin(), table.rows.end(),
                                       [](const bom::PinoutRow &r) { return !r.sealPartNumber.isEmpty(); });
        if (terminals || seals) {
            // Room from the columns that wrap, so the narrow ones keep theirs.
            block.columns[1].weight = 1.5; // Circuit
            block.columns[3].weight = 1.3; // Wire
            block.columns[4].weight = 1.4; // Color
            block.columns[6].weight = 1.0; // Cable
            block.columns[7].weight = 2.0; // Goes to
        }
        if (terminals)
            block.columns.push_back({Tr::tr("Terminal"), 1.6, Qt::AlignLeft, false, true});
        if (seals)
            block.columns.push_back({Tr::tr("Seal"), 1.1, Qt::AlignLeft, false, true});
        if (idents)
            block.columns.push_back({Tr::tr("Idents"), 1.2});
        if (pinNotes)
            block.columns.push_back({Tr::tr("Notes"), 2.0, Qt::AlignLeft, true});
        // #45: never leave pins out without saying so.
        if (table.cavitiesShown < table.cavities) {
            const QString shown = Tr::tr("Showing %1 of %2 pins.").arg(table.cavitiesShown).arg(table.cavities);
            const bool chosen = std::any_of(harness.connectors.begin(), harness.connectors.end(), [&](const Connector &c) {
                return c.id == table.itemId && c.printedPins == PrintedPins::Chosen;
            });
            if (!table.wiredLeftOut.isEmpty())
                block.notes << Tr::tr("%1 Not shown, with wires: %2.").arg(shown, table.wiredLeftOut);
            else
                block.notes << (chosen ? shown : Tr::tr("%1 The rest are empty.").arg(shown));
        }
        if (!table.notes.isEmpty())
            block.notes << table.notes;
        for (const bom::PinoutRow &r : table.rows) {
            std::vector<Cell> row;
            if (r.wireId.isEmpty()) {
                row = {textCell(r.pin), textCell(r.circuit), Cell(), textCell(QStringLiteral("—")), Cell(), Cell(),
                       Cell(), textCell(r.cavityPlug ? pinoutPlugText(r) : Tr::tr("Empty"))};
            } else {
                row = {textCell(r.pin), textCell(r.circuit), textCell(r.circuitId), textCell(r.wireName),
                       colorCell(r.baseColor, r.stripeColor),
                       textCell(gaugeText(r.gauge)),
                       textCell(pinoutCableText(r)), textCell(r.otherEnd)};
            }
            if (terminals)
                row.push_back(textCell(pinoutTerminalText(r)));
            if (seals)
                row.push_back(textCell(r.sealPartNumber));
            if (idents) {
                QStringList colors;
                const auto wire = std::find_if(harness.wires.begin(), harness.wires.end(),
                                               [&](const Wire &w) { return w.id == r.wireId; });
                if (wire != harness.wires.end())
                    for (const calc::IdentMarker &m : calc::identMarkers(library, *wire, r.idents))
                        colors << m.color;
                row.push_back(identCell({r.idents, r.idents, colors, colors}));
            }
            if (pinNotes)
                row.push_back(textCell(r.notes));
            block.rows.push_back(std::move(row));
        }
        blocks.push_back(std::move(block));
    }
    return blocks;
}

// The BOM tab's tables (as in the BOM CSV): parts, wire, cables, sleeving, other items; the
// cut list prints on its own sheets. Empty sections are left out. Column widths follow the
// longest text; columns of numbers are right aligned. `itemColumn`: an Item column first, the
// BOM balloons' numbers (bom::itemNumbers()).
std::vector<TableBlock> bomBlocks(const Harness &harness, const Library &library, bool itemColumn)
{
    const bom::Bom built = bom::buildBom(harness, library);
    const bom::ItemNumbers items = bom::itemNumbers(built);
    std::vector<TableBlock> blocks;
    for (bom::CsvSection section : bom::kPrintedBomSections) {
        std::vector<QStringList> rows = bom::sectionRows(built, section, harness.info.units);
        if (rows.size() < 2)
            continue;
        if (itemColumn) {
            const std::vector<int> &numbers = section == bom::CsvSection::Parts      ? items.parts
                                              : section == bom::CsvSection::Wires    ? items.wires
                                              : section == bom::CsvSection::Cables   ? items.cables
                                              : section == bom::CsvSection::Sleeving ? items.sleeving
                                                                                     : items.extras;
            rows.front().prepend(Tr::tr("Item"));
            for (size_t r = 1; r < rows.size(); ++r)
                rows[r].prepend(r - 1 < numbers.size() ? QString::number(numbers[r - 1]) : QString());
        }
        TableBlock block;
        block.heading = bom::bomSectionTitle(section);
        const QStringList &header = rows.front();
        for (qsizetype c = 0; c < header.size(); ++c) {
            qsizetype longest = header[c].size();
            bool numbers = true;
            bool words = false;
            for (size_t r = 1; r < rows.size(); ++r) {
                const QString text = c < rows[r].size() ? rows[r][c] : QString();
                longest = std::max(longest, text.size());
                words = words || text.contains(u' ');
                bool ok = text.isEmpty();
                if (!ok)
                    text.toDouble(&ok);
                numbers = numbers && ok;
            }
            block.columns.push_back({header[c], qreal(std::clamp<qsizetype>(longest, 5, 40)),
                                     numbers ? Qt::AlignRight : Qt::AlignLeft, false, words}); // e.g. a long "Used at"
        }
        for (size_t r = 1; r < rows.size(); ++r) {
            std::vector<Cell> cells;
            for (qsizetype c = 0; c < header.size(); ++c)
                cells.push_back(textCell(c < rows[r].size() ? rows[r][c] : QString()));
            block.rows.push_back(std::move(cells));
        }
        blocks.push_back(std::move(block));
    }
    return blocks;
}

// #7: the cost sheet, with its total as the last row. Empty for an empty BOM.
std::vector<TableBlock> costBlocks(const Harness &harness, const Library &library, const QString &currency)
{
    const bom::CostSheet sheet = bom::costSheet(bom::buildBom(harness, library), library);
    if (sheet.lines.empty())
        return {};
    const std::vector<QStringList> rows = bom::costRows(sheet, harness.info.units, QLocale());
    const auto money = [&](const QString &header) { return currency.isEmpty() ? header : Tr::tr("%1 (%2)").arg(header, currency); };
    const QStringList &h = rows.front();
    TableBlock block;
    block.columns = {{h[0], 0.5, Qt::AlignRight},           {h[1], 1.1, Qt::AlignLeft, false, true},
                     {h[2], 2.2, Qt::AlignLeft, false, true}, {h[3], 2.6, Qt::AlignLeft, false, true},
                     {h[4], 0.9, Qt::AlignRight},           {h[5], 0.5},
                     {money(h[6]), 1.0, Qt::AlignRight},    {money(h[7]), 1.0, Qt::AlignRight},
                     {h[8], 1.0},                           {h[9], 2.0, Qt::AlignLeft, false, true}};
    for (size_t r = 1; r < rows.size(); ++r) {
        std::vector<Cell> cells;
        for (const QString &text : rows[r])
            cells.push_back(textCell(text));
        block.rows.push_back(std::move(cells));
    }
    std::vector<Cell> total(block.columns.size());
    total[2] = textCell(sheet.complete() ? Tr::tr("TOTAL") : Tr::tr("TOTAL (not complete)"));
    total[7] = textCell(bom::moneyText(sheet.total, QLocale()));
    block.rows.push_back(std::move(total));
    if (!sheet.complete())
        block.notes << bom::costMissingText(sheet);
    return {block};
}

// #27: the tools for the terminals used. Empty when none has any.
std::vector<TableBlock> toolingBlocks(const Harness &harness, const Library &library)
{
    TableBlock block;
    block.columns = {{Tr::tr("Terminal"), 1.6, Qt::AlignLeft, false, true},
                     {Tr::tr("Description"), 2.6, Qt::AlignLeft, false, true},
                     {Tr::tr("Crimper"), 1.4, Qt::AlignLeft, false, true},
                     {Tr::tr("Locator"), 1.4, Qt::AlignLeft, false, true},
                     {Tr::tr("Extraction"), 1.5, Qt::AlignLeft, false, true},
                     {Tr::tr("Insertion"), 1.5, Qt::AlignLeft, false, true}};
    for (const bom::ToolingLine &line : bom::toolingLines(harness, library))
        block.rows.push_back({textCell(line.partNumber), textCell(line.description), textCell(line.tools.crimper),
                              textCell(line.tools.locator), textCell(line.tools.extraction), textCell(line.tools.insertion)});
    return block.rows.empty() ? std::vector<TableBlock>{} : std::vector<TableBlock>{block};
}

// #21: the revision history. Empty without one.
std::vector<TableBlock> revisionBlocks(const Harness &harness)
{
    if (harness.info.revisions.empty())
        return {};
    TableBlock block;
    block.columns = {{Tr::tr("Revision"), 1.0, Qt::AlignLeft, false, true},
                     {Tr::tr("Description"), 6.0, Qt::AlignLeft, false, true},
                     {Tr::tr("Approved"), 1.4, Qt::AlignLeft, false, true},
                     {Tr::tr("Date"), 1.2, Qt::AlignLeft, false, true}};
    for (const RevisionEntry &e : harness.info.revisions)
        block.rows.push_back({textCell(e.revision), textCell(e.description), textCell(e.approved), textCell(e.date)});
    return {block};
}

QString unitsName(Units units)
{
    switch (units) {
    case Units::Inches:
        return Tr::tr("Inches");
    case Units::Millimeters:
        return Tr::tr("Millimeters");
    case Units::Centimeters:
        return Tr::tr("Centimeters");
    }
    return {};
}

struct Sheet
{
    QString title;
    QString subtitle;
    std::function<void(QPainter &, const QRectF &)> paint;
    bool notes = false; // prints the harness description as notes, left of the title block
};

// Bounds of the shown items (itemsBoundingRect() counts hidden ones, e.g. other sheets).
QRectF visibleItemsRect(const QGraphicsScene &scene)
{
    QRectF rect;
    for (const QGraphicsItem *item : scene.items()) {
        if (item->isVisible())
            rect |= item->sceneBoundingRect();
    }
    return rect;
}

constexpr qreal kDrawingMargin = 10; // scene units kept free around a drawing on its sheet

// `overlay`: drawn on top, given the scene -> page mapping of the render (BOM balloons).
using SceneOverlay = std::function<void(QPainter &, const QTransform &, const QRectF &)>;
void drawScene(QPainter &p, QGraphicsScene &scene, const QRectF &area, const QString &emptyText,
               const SceneOverlay &overlay = {})
{
    const QRectF items = visibleItemsRect(scene);
    if (items.isEmpty()) {
        p.setFont(font(10));
        p.setPen(kCaption);
        p.drawText(area, Qt::AlignCenter, emptyText);
        return;
    }
    const QRectF source = items.adjusted(-kDrawingMargin, -kDrawingMargin, kDrawingMargin, kDrawingMargin);
    scene.render(&p, area, source, Qt::KeepAspectRatio);
    if (overlay)
        overlay(p, balloons::renderTransform(source, area), area);
}

// Every schematic sheet on one page, at one scale, each under its name and in a thin frame:
// in rows, in sheet order, as many to a row as give the largest drawings (#26).
void drawSheetsTiled(QPainter &p, SchematicScene &scene, const QRectF &area)
{
    struct Part
    {
        QString id;
        QString name;
        QRectF rect; // scene rect of the sheet's items
    };
    const Schematic &schematic = scene.model()->harness().schematic;
    std::vector<Part> parts;
    std::vector<QSizeF> sizes;
    for (int i = 0; i < int(schematic.sheets.size()); ++i) {
        scene.setCurrentSheet(schematic.sheets[size_t(i)].id);
        const QRectF rect = visibleItemsRect(scene);
        if (!rect.isEmpty()) {
            parts.push_back({schematic.sheets[size_t(i)].id, sheetDisplayName(schematic, i), rect.adjusted(-10, -10, 10, 10)});
            sizes.push_back(parts.back().rect.size());
        }
    }
    if (parts.empty()) {
        p.setFont(font(10));
        p.setPen(kCaption);
        p.drawText(area, Qt::AlignCenter, Tr::tr("Nothing is placed on the schematic yet."));
        return;
    }
    const std::vector<QRectF> tiles = tileInRows(sizes, area.size(), pt(12), pt(14));
    for (size_t i = 0; i < parts.size(); ++i) {
        const QRectF target = tiles[i].translated(area.topLeft());
        scene.setCurrentSheet(parts[i].id);
        scene.render(&p, target, parts[i].rect, Qt::KeepAspectRatio);
        p.setBrush(Qt::NoBrush);
        p.setPen(QPen(kCaption, pt(0.5)));
        p.drawRect(target);
        p.setFont(font(8, true));
        p.setPen(kInk);
        // The name may run on over the gap, or to the page edge at the end of a row.
        const bool lastInRow = i + 1 == parts.size() || tiles[i + 1].top() > tiles[i].top() + 1;
        const qreal room = lastInRow ? area.right() - target.left() : target.width() + pt(9);
        p.drawText(QRectF(target.left(), target.top() - pt(14), room, pt(14)), Qt::AlignLeft | Qt::AlignVCenter,
                   QFontMetricsF(p.font(), p.device()).elidedText(parts[i].name, Qt::ElideRight, room));
    }
}

// #28: the pictures of the connectors, all with about the same area whatever their pixels,
// times the scale the library gives each.
constexpr qreal kViewSide = pt(252);      // 3.5 in: a square picture at its largest
constexpr qreal kViewLabelHeight = pt(26); // the connectors' labels over the part number
constexpr qreal kViewGap = pt(18);
constexpr qreal kViewSmallest = 0.4;       // of kViewSide (1.4 in), before another page is used

struct ViewTile
{
    bom::ConnectorView view;
    QRectF rect; // relative to the page's drawing area
};

// The views on as few pages as keep them readable, in order.
std::vector<std::vector<ViewTile>> connectorViewPages(const Harness &harness, const Library &library, const QSizeF &area)
{
    std::vector<bom::ConnectorView> views;
    std::vector<QSizeF> sizes;
    for (bom::ConnectorView &view : bom::connectorViews(harness, library)) {
        const QSizeF size = partImage::size(view.picture);
        if (size.isEmpty())
            continue; // cannot be read
        const qreal side = kViewSide * view.scale / 100.0 / std::sqrt(size.width() * size.height());
        // One too large for the page is made to fit by itself, not by shrinking its neighbors.
        const qreal most = std::min(area.width() / size.width(), (area.height() - kViewLabelHeight) / size.height());
        sizes.push_back(size * std::min(side, most));
        views.push_back(std::move(view));
    }
    std::vector<std::vector<ViewTile>> pages;
    for (size_t first = 0; first < views.size();) {
        std::vector<QRectF> tiles;
        bool enlarged = false; // a picture here is to print larger: do not shrink it again
        for (size_t count = 1; first + count <= views.size(); ++count) {
            enlarged = enlarged || views[first + count - 1].scale > 100;
            const std::vector<QSizeF> some(sizes.begin() + qsizetype(first), sizes.begin() + qsizetype(first + count));
            std::vector<QRectF> next = tileInRows(some, area, kViewGap, kViewLabelHeight, 1.0);
            if (count > 1 && next[0].width() < (enlarged ? 0.999 : kViewSmallest) * some[0].width())
                break;
            tiles = std::move(next);
        }
        std::vector<ViewTile> page;
        for (const QRectF &tile : tiles)
            page.push_back({views[first + page.size()], tile});
        first += page.size();
        pages.push_back(std::move(page));
    }
    return pages;
}

void drawConnectorViews(QPainter &p, const std::vector<ViewTile> &tiles, const QRectF &area)
{
    for (size_t i = 0; i < tiles.size(); ++i) {
        const QRectF target = tiles[i].rect.translated(area.topLeft());
        partImage::paint(p, target, tiles[i].view.picture);
        // The text may run on to the next picture, or to the page edge.
        const bool lastInRow = i + 1 == tiles.size() || tiles[i + 1].rect.left() <= tiles[i].rect.left();
        const qreal room = (lastInRow ? area.right() : area.left() + tiles[i + 1].rect.left() - pt(6)) - target.left();
        auto line = [&](qreal top, const QFont &with, const QColor &color, const QString &text) {
            p.setFont(with);
            p.setPen(color);
            p.drawText(QRectF(target.left(), target.top() - kViewLabelHeight + top, room, pt(11)),
                       Qt::AlignLeft | Qt::AlignVCenter,
                       QFontMetricsF(p.font(), p.device()).elidedText(text, Qt::ElideRight, room));
        };
        line(0, font(9, true), kInk, tiles[i].view.connectors.join(QStringLiteral(", ")));
        line(pt(11), font(8), kCaption, tiles[i].view.partNumber);
    }
}

// Bottom-right title block. Returns its rectangle.
// The company row: the logo at the left, scaled to fit (keeping its shape), and the
// boilerplate lines beside it.
void drawCompanyRow(QPainter &p, const QRectF &row, const PdfExportOptions &options)
{
    p.setPen(QPen(kInk, pt(0.5)));
    p.setBrush(Qt::NoBrush);
    p.drawRect(row);
    const QRectF inner = row.adjusted(pt(3), pt(3), -pt(3), -pt(3));
    qreal textLeft = inner.left();
    if (!options.logo.isNull()) {
        const QSizeF fitted = QSizeF(options.logo.size()).scaled(QSizeF(kLogoMaxWidth, inner.height()), Qt::KeepAspectRatio);
        const QRectF logo(inner.left(), inner.center().y() - fitted.height() / 2, fitted.width(), fitted.height());
        p.drawImage(logo, options.logo);
        textLeft = logo.right() + pt(6);
    }
    const QStringList lines = companyLines(options);
    if (lines.isEmpty())
        return;
    const QRectF text(textLeft, inner.top(), inner.right() - textLeft, inner.height());
    p.setFont(font(7));
    p.setPen(kInk);
    const QFontMetricsF metrics(p.font(), p.device());
    QStringList elided;
    for (const QString &line : lines)
        elided << metrics.elidedText(line, Qt::ElideRight, text.width());
    p.drawText(text, Qt::AlignLeft | Qt::AlignVCenter, elided.join(u'\n'));
}

// The title block's Description row laid out (release build: never cut short). Up to
// kDescriptionLines lines, wrapped at spaces in the cell's width; text left after them prints
// in full as note 1 in a cell joined above the title block, the last line ending "(see note
// 1)". A description that fits one line is that one line, as before.
constexpr int kDescriptionLines = 3;
constexpr qreal kTitleLineStep = pt(10); // each further line of a title-block cell (8 pt)

struct TitleDescription
{
    QStringList lines;     // in the Description row; empty = no row
    QStringList noteLines; // note 1, wrapped; empty = none
};

TitleDescription layoutTitleDescription(QPainter &p, const QString &description, qreal width)
{
    TitleDescription layout;
    if (description.isEmpty())
        return layout;
    const qreal room = width - 2 * pt(3); // as field()'s inner rect
    const QFontMetricsF metrics(font(8), p.device());
    if (metrics.horizontalAdvance(description) <= room) {
        layout.lines << description;
        return layout;
    }
    QStringList lines = wrapText(description, metrics, room);
    if (lines.size() <= kDescriptionLines) {
        layout.lines = lines;
        return layout;
    }
    const QString suffix = u' ' + Tr::tr("(see note 1)");
    layout.lines = lines.mid(0, kDescriptionLines - 1);
    const QStringList last =
        wrapText(lines.mid(kDescriptionLines - 1).join(u' '), metrics, room - metrics.horizontalAdvance(suffix));
    layout.lines << last.front() + suffix;
    layout.noteLines = wrapText(QStringLiteral("1. ") + last.mid(1).join(u' '), metrics, room);
    return layout;
}

qreal cellHeight(int lines)
{
    return kTitleRowHeight + qreal(std::max(lines, 1) - 1) * kTitleLineStep;
}

qreal titleBlockHeight(QPainter &p, const QRectF &frame, const HarnessInfo &info, const PdfExportOptions &options,
                       bool notesBox)
{
    const TitleDescription d = layoutTitleDescription(p, titleRow(info, options, notesBox), titleBlockWidth(frame));
    return (hasCompanyRow(options) ? kTitleCompanyHeight : 0) + kTitleNameHeight + 3 * kTitleRowHeight
           + (d.lines.isEmpty() ? 0 : cellHeight(int(d.lines.size())))
           + (d.noteLines.isEmpty() ? 0 : cellHeight(int(d.noteLines.size())));
}

QRectF drawTitleBlock(QPainter &p, const QRectF &frame, const HarnessInfo &info, const PdfExportOptions &options,
                      bool notesBox, int sheet, int sheets)
{
    const qreal width = titleBlockWidth(frame);
    const qreal nameHeight = kTitleNameHeight;
    const qreal rowHeight = kTitleRowHeight;
    const qreal height = titleBlockHeight(p, frame, info, options, notesBox);
    const TitleDescription description = layoutTitleDescription(p, titleRow(info, options, notesBox), width);
    QRectF box(frame.right() - width, frame.bottom() - height, width, height);
    p.setBrush(Qt::white);
    p.setPen(QPen(kInk, pt(0.8)));
    p.drawRect(box);
    // Lines of a wrapped cell, the last at the bottom as field() draws one.
    auto drawLines = [&](const QRectF &cell, const QString &caption, const QStringList &lines) {
        p.setPen(QPen(kInk, pt(0.5)));
        p.setBrush(Qt::NoBrush);
        p.drawRect(cell);
        const QRectF inner = cell.adjusted(pt(3), pt(1.5), -pt(3), -pt(2));
        p.setFont(font(5.5));
        p.setPen(kCaption);
        p.drawText(inner, Qt::AlignLeft | Qt::AlignTop, caption);
        p.setFont(font(8));
        p.setPen(kInk);
        for (qsizetype i = 0; i < lines.size(); ++i) {
            const qreal up = qreal(lines.size() - 1 - i) * kTitleLineStep;
            p.drawText(inner.adjusted(0, 0, 0, -up), Qt::AlignLeft | Qt::AlignBottom, lines[i]);
        }
    };
    if (!description.noteLines.isEmpty()) { // note 1, joined above the title block
        const qreal noteHeight = cellHeight(int(description.noteLines.size()));
        drawLines(QRectF(box.left(), box.top(), width, noteHeight), Tr::tr("Note"), description.noteLines);
        box.setTop(box.top() + noteHeight);
    }
    if (hasCompanyRow(options)) {
        drawCompanyRow(p, QRectF(box.left(), box.top(), width, kTitleCompanyHeight), options);
        box.setTop(box.top() + kTitleCompanyHeight);
    }

    auto field = [&](const QRectF &cell, const QString &caption, const QString &value, qreal size, bool bold) {
        p.setPen(QPen(kInk, pt(0.5)));
        p.setBrush(Qt::NoBrush);
        p.drawRect(cell);
        const QRectF inner = cell.adjusted(pt(3), pt(1.5), -pt(3), -pt(2));
        p.setFont(font(5.5));
        p.setPen(kCaption);
        p.drawText(inner, Qt::AlignLeft | Qt::AlignTop, caption);
        p.setFont(font(size, bold));
        p.setPen(kInk);
        const QFontMetricsF metrics(p.font(), p.device());
        p.drawText(inner, Qt::AlignLeft | Qt::AlignBottom, metrics.elidedText(value, Qt::ElideRight, inner.width()));
    };
    const qreal half = width / 2;
    field(QRectF(box.left(), box.top(), width, nameHeight), Tr::tr("Harness"), info.name, 11, true);
    qreal top = box.top() + nameHeight;
    if (description.lines.size() == 1) { // exactly as before
        field(QRectF(box.left(), top, width, rowHeight), Tr::tr("Description"), description.lines.front(), 8, false);
        top += rowHeight;
    } else if (!description.lines.isEmpty()) {
        const qreal descriptionHeight = cellHeight(int(description.lines.size()));
        drawLines(QRectF(box.left(), top, width, descriptionHeight), Tr::tr("Description"), description.lines);
        top += descriptionHeight;
    }
    const QString rows[3][4] = {
        {Tr::tr("Part number"), info.partNumber, Tr::tr("Revision"), info.revision},
        {Tr::tr("Drawn by"), info.author, Tr::tr("Date"), QLocale().toString(QDate::currentDate(), QLocale::ShortFormat)},
        {Tr::tr("Units"), unitsName(info.units), Tr::tr("Sheet"), Tr::tr("%1 of %2").arg(sheet).arg(sheets)},
    };
    for (int r = 0; r < 3; ++r) {
        field(QRectF(box.left(), top, half, rowHeight), rows[r][0], rows[r][1], 8, false);
        field(QRectF(box.left() + half, top, half, rowHeight), rows[r][2], rows[r][3], 8, false);
        top += rowHeight;
    }
    return box;
}

// The harness description in full, word wrapped under a "Notes" heading.
constexpr qreal kNotesHeadingHeight = pt(14);
constexpr qreal kNotesPad = pt(4);

// What the Notes box lists: the harness description (as typed, line breaks kept), then the
// flag notes, each after its symbol.
struct NotesContent
{
    QString description;
    std::vector<std::pair<int, QString>> flags;

    bool isEmpty() const { return description.isEmpty() && flags.empty(); }
};

constexpr qreal kFlagSymbolSize = pt(11);
constexpr qreal kParagraphGap = pt(3);

// Lays the content out in `width` (inside the padding): calls `place(rect, kind, index)` for
// the description (kind 0) and each flag note's text (kind 1, symbol left of `rect`). Returns
// the height used below the heading.
template<typename Place>
qreal layoutNotes(QPainter &p, const NotesContent &content, qreal width, Place place)
{
    const QFontMetricsF metrics(font(8), p.device());
    const int wrap = int(Qt::AlignLeft | Qt::AlignTop | Qt::TextWordWrap);
    qreal y = 0;
    if (!content.description.isEmpty()) {
        const QRectF r = metrics.boundingRect(QRectF(0, y, width, 1e9), wrap, content.description);
        place(QRectF(0, y, width, r.height()), 0, size_t(0));
        y += r.height() + kParagraphGap;
    }
    const qreal indent = kFlagSymbolSize + pt(4);
    for (size_t i = 0; i < content.flags.size(); ++i) {
        const QRectF r = metrics.boundingRect(QRectF(indent, y, width - indent, 1e9), wrap, content.flags[i].second);
        const qreal h = std::max(r.height(), kFlagSymbolSize);
        place(QRectF(indent, y, width - indent, h), 1, i);
        y += h + kParagraphGap;
    }
    return std::max(0.0, y - kParagraphGap);
}

// Height of the notes box for `content` at `width`.
qreal notesHeight(QPainter &p, const NotesContent &content, qreal width)
{
    const qreal body = layoutNotes(p, content, width - 2 * kNotesPad, [](const QRectF &, int, size_t) {});
    return kNotesHeadingHeight + body + 2 * kNotesPad;
}

void drawNotes(QPainter &p, const QRectF &box, const NotesContent &content)
{
    p.save();
    p.setBrush(Qt::white);
    p.setPen(QPen(kInk, pt(0.5)));
    p.drawRect(box);
    p.setClipRect(box);
    const QRectF inner = box.adjusted(kNotesPad, kNotesPad, -kNotesPad, -kNotesPad);
    p.setFont(font(9, true));
    p.setPen(kInk);
    p.drawText(QRectF(inner.left(), inner.top(), inner.width(), kNotesHeadingHeight), Qt::AlignLeft | Qt::AlignTop,
               Tr::tr("Notes"));
    const QPointF origin(inner.left(), inner.top() + kNotesHeadingHeight);
    layoutNotes(p, content, inner.width(), [&](const QRectF &r, int kind, size_t index) {
        const QRectF at = r.translated(origin);
        p.setFont(font(8));
        p.setPen(kInk);
        if (kind == 0) {
            p.drawText(at, int(Qt::AlignLeft | Qt::AlignTop | Qt::TextWordWrap), content.description);
            return;
        }
        const auto &[number, text] = content.flags[index];
        NoteItem::paintFlagSymbol(&p, QRectF(origin.x(), at.top(), kFlagSymbolSize, kFlagSymbolSize), number, kInk,
                                  font(7));
        p.setFont(font(8));
        p.setPen(kInk);
        p.drawText(at.adjusted(0, (kFlagSymbolSize - QFontMetricsF(font(8), p.device()).height()) / 2, 0, 0),
                   int(Qt::AlignLeft | Qt::AlignTop | Qt::TextWordWrap), text);
    });
    p.restore();
}

// Where things go on a sheet, in 1/1200 inch from the frame's top-left corner.
constexpr qreal kPageInset = pt(10);
constexpr qreal kSheetHeadingHeight = pt(26);
constexpr qreal kNoticeHeight = pt(14);

struct PageGeometry
{
    QRectF frame;
    QRectF content;  // the drawing or tables: below the heading, above the title block
    QRectF notesBox; // on layout sheets, left of the title block; null without notes
    qreal titleHeight = 0;
    QString notice; // under the heading; empty = none
    NotesContent notes;

    // The layout drawing's part of `content`: less what a tall Notes box takes.
    QRectF layoutArea() const
    {
        QRectF area = content;
        if (!notesBox.isEmpty())
            area.setBottom(std::min(area.bottom(), notesBox.top() - pt(8)));
        return area;
    }
};

PageGeometry pageGeometry(QPainter &painter, const QRectF &frame, const Harness &harness, const PdfExportOptions &options,
                          bool withNotesBox)
{
    PageGeometry page;
    page.frame = frame;
    page.titleHeight = titleBlockHeight(painter, frame, harness.info, options, withNotesBox);
    // The share-safe notice gets a strip under the heading (none by default).
    if (options.notice)
        page.notice = noticeText(options.noticeText,
                                 harness.info.copyrightOwner.trimmed().isEmpty() ? options.companyName
                                                                                 : harness.info.copyrightOwner,
                                 QDate::currentDate().year());
    const qreal noticeHeight = page.notice.isEmpty() ? 0 : kNoticeHeight;
    page.content = QRectF(frame.left() + kPageInset, frame.top() + kPageInset + kSheetHeadingHeight + noticeHeight,
                          frame.width() - 2 * kPageInset,
                          frame.height() - 2 * kPageInset - kSheetHeadingHeight - noticeHeight - page.titleHeight - pt(8));
    // Notes (the description in full) on the layout sheets: in the strip left of the title
    // block, growing up into the drawing (by at most half of it) when the text is longer.
    if (options.description)
        page.notes.description = harness.info.description.trimmed();
    if (options.flagNotes)
        page.notes.flags = flagNotesInOrder(harness);
    if (!page.notes.isEmpty()) {
        // Flush with the frame's bottom-left corner, as the title block is with the right one,
        // and reaching the title block (#12: a gap there left the box looking unclosed).
        const qreal width = frame.width() - titleBlockWidth(frame);
        const qreal height = std::min(notesHeight(painter, page.notes, width), page.titleHeight + page.content.height() / 2);
        page.notesBox = QRectF(frame.left(), frame.bottom() - height, width, height);
    }
    return page;
}

void applyLayoutOptions(LayoutScene &layout, const PdfExportOptions &options)
{
    layout.setShowBundleDiameters(options.showBundleDiameters);
    layout.setSingleLineWires(options.singleLineWires);
    layout.setFlagNoteTextShown(false); // their text goes to the Notes box
    layout.setFlagNotesShown(options.flagNotes);
    layout.setLengthsShown(!options.hideLengths);
    layout.refreshCaptions();
}

QPageLayout pageLayout(const QPageSize &size)
{
    return QPageLayout(size, QPageLayout::Landscape, QMarginsF(10, 10, 10, 10), QPageLayout::Millimeter);
}

} // namespace

std::optional<LayoutPage> layoutPageInScene(const HarnessModel &source, const PdfExportOptions &options,
                                            bool factoryHarness)
{
    HarnessModel model;
    model.setUserLibrary(source.userLibrary());
    model.reset(shareSafeHarness(source.harness(), source.library(), options));
    SelectionModel selection(&model);
    PrintLayoutScene layout(&model, &selection);
    applyLayoutOptions(layout, options);
    layout.setShowFactoryHarness(factoryHarness);
    QRectF items = visibleItemsRect(layout);
    if (items.isEmpty())
        return std::nullopt;
    items.adjust(-kDrawingMargin, -kDrawingMargin, kDrawingMargin, kDrawingMargin);

    QImage device(1, 1, QImage::Format_RGB32); // only measures text: fonts are sized in pixels
    QPainter painter(&device);
    const QPageLayout paper = pageLayout(options.pageSize);
    const QRectF printed = paper.paintRectPixels(kResolution);
    const PageGeometry page = pageGeometry(painter, QRectF(QPointF(0, 0), printed.size()), model.harness(), options, true);
    const QRectF area = page.layoutArea();
    // As drawScene() places it: as large as fits, from the area's top-left corner.
    const qreal scale = std::min(area.width() / items.width(), area.height() / items.height());
    auto toScene = [&](const QRectF &r) {
        return QRectF(items.topLeft() + (r.topLeft() - area.topLeft()) / scale, r.size() / scale);
    };
    LayoutPage result;
    result.paper = toScene(QRectF(paper.fullRectPixels(kResolution)).translated(-printed.topLeft()));
    result.frame = toScene(page.frame);
    const qreal titleWidth = titleBlockWidth(page.frame);
    result.titleBlock = toScene(QRectF(page.frame.right() - titleWidth, page.frame.bottom() - page.titleHeight, titleWidth,
                                       page.titleHeight));
    if (!page.notesBox.isEmpty())
        result.notesBox = toScene(page.notesBox);
    result.drawing = toScene(area);
    return result;
}

std::vector<QRectF> tileInRows(const std::vector<QSizeF> &sizes, const QSizeF &area, qreal gap, qreal labelHeight,
                               qreal maxScale)
{
    if (sizes.empty())
        return {};
    // The tiles at `scale`, each row filled before the next starts; `used` is the space taken.
    auto layOut = [&](qreal scale, QSizeF &used) {
        std::vector<QRectF> tiles;
        qreal x = 0, y = 0, rowHeight = 0, width = 0;
        for (const QSizeF &size : sizes) {
            const QSizeF tile = size * scale;
            if (x > 0 && x + tile.width() > area.width() + 1e-6) {
                x = 0;
                y += rowHeight + gap;
                rowHeight = 0;
            }
            tiles.emplace_back(QPointF(x, y + labelHeight), tile);
            x += tile.width();
            width = std::max(width, x);
            x += gap;
            rowHeight = std::max(rowHeight, labelHeight + tile.height());
        }
        used = QSizeF(width, y + rowHeight);
        return tiles;
    };
    auto fits = [&](qreal scale) {
        QSizeF used;
        layOut(scale, used);
        return used.width() <= area.width() + 1e-6 && used.height() <= area.height() + 1e-6;
    };
    // The largest scale that fits. No tile can be larger than the page.
    qreal low = 0;
    qreal high = maxScale;
    for (const QSizeF &size : sizes)
        high = std::min({high, area.width() / size.width(), area.height() / size.height()});
    for (int i = 0; i < 50; ++i) {
        const qreal middle = (low + high) / 2;
        (fits(middle) ? low : high) = middle;
    }
    QSizeF used;
    std::vector<QRectF> tiles = layOut(low, used);
    const qreal left = std::max(0.0, (area.width() - used.width()) / 2);
    for (QRectF &tile : tiles)
        tile.translate(left, 0);
    return tiles;
}

QStringList cutListColumnKeys()
{
    return {QStringLiteral("cut"),   QStringLiteral("number"), QStringLiteral("circuit"), QStringLiteral("wire"),
            QStringLiteral("endA"),  QStringLiteral("endB"),   QStringLiteral("color"),   QStringLiteral("gauge"),
            QStringLiteral("type"),  QStringLiteral("cable"),  QStringLiteral("idents"),  QStringLiteral("length"),
            QStringLiteral("note")};
}

QStringList cutListPrintColumnKeys()
{
    return {QStringLiteral("cut"),   QStringLiteral("number"), QStringLiteral("circuit"), QStringLiteral("wire"),
            QStringLiteral("gauge"), QStringLiteral("color"),  QStringLiteral("type"),    QStringLiteral("cable"),
            QStringLiteral("idents"), QStringLiteral("length"), QStringLiteral("endA"),  QStringLiteral("endB"),    QStringLiteral("note")};
}

std::vector<QStringList> cutListText(const Harness &harness, const Library &library, const QStringList &keys)
{
    const TableBlock block = cutListBlock(harness, library, keys.isEmpty() ? cutListPrintColumnKeys() : keys);
    std::vector<QStringList> text(1);
    for (const Column &column : block.columns)
        text.front() << column.header;
    for (const std::vector<Cell> &row : block.rows) {
        QStringList cells;
        for (const Cell &cell : row)
            cells << cell.text;
        text.push_back(cells);
    }
    return text;
}

QString defaultNoticeText()
{
    return Tr::tr("CONFIDENTIAL - for review only. \u00a9 {year} {company}");
}

QString noticeText(const QString &text, const QString &company, int year)
{
    QString result = text;
    const QString owner = company.trimmed();
    if (owner.isEmpty()) {
        const qsizetype at = result.indexOf(QStringLiteral("{company}"));
        if (at >= 0) {
            // From the copyright sign (or the sentence start) before it to the sentence end.
            qsizetype from = result.lastIndexOf(u'\u00a9', at);
            if (from < 0) {
                from = std::max(result.lastIndexOf(u'.', at), result.lastIndexOf(u'\n', at));
                from = from < 0 ? 0 : from + 1;
            }
            qsizetype to = result.indexOf(u'.', at);
            to = to < 0 ? result.size() : to + 1;
            result.remove(from, to - from);
        }
    }
    result.replace(QStringLiteral("{company}"), owner);
    result.replace(QStringLiteral("{year}"), QString::number(year));
    return result.simplified();
}

Harness shareSafeHarness(Harness h, const Library &library, const PdfExportOptions &options)
{
    if (options.units)
        calc::convertUnits(h, *options.units);
    if (options.hideHarnessPartNumber)
        h.info.partNumber.clear();
    if (options.hidePartNumbers) {
        for (Connector &c : h.connectors) {
            c.partNumber.clear();
            c.backshellPartNumber.clear();
            c.strainReliefPartNumber.clear();
            c.bootPartNumber.clear();
            for (Pin &p : c.pins) {
                p.terminalPartNumber.clear();
                p.sealPartNumber.clear();
                p.plugPartNumber.clear();
            }
        }
        for (Cable &c : h.cables) {
            if (c.coax) { // without its number the library no longer says
                c.impedanceOhm = calc::cableImpedanceOhm(library, c);
                c.jacketOdMm = calc::cableJacketMm(library, c);
            }
            c.partNumber.clear();
            c.shieldPartNumber.clear();
        }
        for (Splice &s : h.splices)
            s.partNumber.clear();
        for (FreeEnd &f : h.freeEnds)
            f.terminalPartNumber.clear();
        for (LayoutAccessory &a : h.accessories)
            a.partNumber.clear();
        // #16: still pre-made (instance kept, so the BOM still counts each one and the wires
        // stay supplied), but not which part, nor the crimped contacts.
        auto hideTag = [](PremadeTag &tag) {
            if (!tag.isSet())
                return;
            if (tag.instance.isEmpty())
                tag.instance = tag.partNumber;
            tag.partNumber.clear();
        };
        for (Connector &c : h.connectors)
            hideTag(c.premade);
        for (Wire &w : h.wires) {
            hideTag(w.premade);
            for (std::optional<QString> *crimp : {&w.crimpA, &w.crimpB})
                if (*crimp)
                    *crimp = QString();
        }
    }
    if (options.hideManufacturers) {
        for (Connector &c : h.connectors)
            c.manufacturer.clear();
    }
    return h;
}

namespace {

// Share-safe tables: the columns showing what is hidden are left out.
void dropColumns(std::vector<TableBlock> &blocks, const PdfExportOptions &options)
{
    if (!options.hidePartNumbers && !options.hideLengths)
        return;
    const QString partNumber = Tr::tr("Part number");
    const QString length = Tr::tr("length");
    const QString pieces = Tr::tr("Pieces");
    const QString twist = Tr::tr("One twist every");
    // The Supplied (pre-made) table's (suppliedBlocks()).
    const QString premade = Tr::tr("Pre-made part");
    const QString supplied = Tr::tr("Supplied");
    const QString trim = Tr::tr("Trim to");
    for (TableBlock &block : blocks) {
        for (qsizetype c = qsizetype(block.columns.size()) - 1; c >= 0; --c) {
            const QString &header = block.columns[size_t(c)].header;
            const bool isLength = (header.contains(length, Qt::CaseInsensitive) && !header.startsWith(pieces))
                                  || header == twist || header == supplied || header == trim;
            if ((options.hidePartNumbers && (header == partNumber || header == premade)) || (options.hideLengths && isLength)) {
                block.columns.erase(block.columns.begin() + c);
                for (std::vector<Cell> &row : block.rows) {
                    if (c < qsizetype(row.size()))
                        row.erase(row.begin() + c);
                }
            }
        }
    }
}

} // namespace

int paintSheets(const HarnessModel &source, QPagedPaintDevice &device, PrintContent what,
                const PdfExportOptions &options, QString *error)
{
    // Fresh scenes on a copy of the model: nothing selected or dimmed, light colors.
    HarnessModel model;
    model.setUserLibrary(source.userLibrary());
    model.reset(shareSafeHarness(source.harness(), source.library(), options));
    const Harness &harness = model.harness();
    SelectionModel selection(&model);
    PrintLayoutScene layout(&model, &selection);
    PrintSchematicScene schematic(&model, &selection);
    for (QGraphicsScene *scene : {static_cast<QGraphicsScene *>(&layout), static_cast<QGraphicsScene *>(&schematic)})
        scene->setPalette(lightThemePalette());
    schematic.setEditControlsShown(false); // no collapse arrows or pin-count buttons on paper
    schematic.setAllPinsShown(true);       // every pin, also of connectors collapsed on screen
    schematic.setConnectionListsShown(options.connectionLists);
    applyLayoutOptions(layout, options);

    QPainter painter;
    if (!painter.begin(&device)) {
        if (error)
            *error = Tr::tr("Could not start printing.");
        return 0;
    }
    painter.setRenderHint(QPainter::Antialiasing);
    // Everything below is in 1/1200 inch, whatever the device's resolution.
    const qreal scale = device.logicalDpiY() / qreal(kResolution);
    painter.scale(scale, scale);
    const QRectF frame(QPointF(0, 0), QSizeF(device.width() / scale, device.height() / scale));
    // Export / Print Current Sheet: that sheet alone, as in the package (the sheet boxes are
    // not used).
    using Only = PdfExportOptions::Only;
    const bool drawings = what == PrintContent::BuildPackage;
    const bool onlyOne = drawings && options.only != Only::Package;
    const bool printLayout = onlyOne ? options.only == Only::Layout : options.layout;
    // A layout sheet prints, so the description goes in its Notes box (see titleRow()).
    const bool withNotesBox = drawings && printLayout;
    const PageGeometry page = pageGeometry(painter, frame, harness, options, withNotesBox);
    const QString &notice = page.notice;
    const QRectF &content = page.content;
    const QRectF &notesBox = page.notesBox;

    std::vector<Sheet> sheets;
    const bool printSchematic = onlyOne ? options.only == Only::Schematic : options.schematic;
    const QString onlySheet = options.only == Only::Schematic
                                  ? harness.schematic.resolvedSheetId(options.onlySchematicSheet)
                                  : QString();
    // An add-on to an existing (factory) harness prints twice: whole, with the factory part
    // faded so the builder sees where the add-on joins it, then the add-on alone.
    const calc::FactoryParts factory = calc::factoryOnlyParts(harness, calc::wiresBySegment(harness, calc::LayoutGraph(harness)));
    // BOM balloons: only with the BOM they point into, numbered from the same BOM (built
    // from the harness with its part numbers, as bomBlocks() below).
    std::optional<bom::Bom> balloonBom;
    if (drawings && options.bom && options.balloons && !onlyOne) {
        PdfExportOptions makers;
        makers.hideManufacturers = options.hideManufacturers;
        makers.units = options.units;
        balloonBom = bom::buildBom(shareSafeHarness(source.harness(), source.library(), makers), model.library());
    }
    const SceneOverlay layoutBalloons = [&](QPainter &p, const QTransform &toPage, const QRectF &area) {
        if (!balloonBom)
            return;
        const balloons::Layout found = balloons::layoutTargets(layout, *balloonBom, toPage);
        for (const balloons::Balloon &b : balloons::placeBalloons(found.targets, found.obstacles, area, balloons::kRadius, found.lines))
            balloons::paintBalloon(p, b);
    };
    if (!drawings || !printLayout) {
        // Cut list only, or no layout sheets chosen.
    } else if (factory.segmentIds.isEmpty() && factory.nodeIds.isEmpty()) {
        sheets.push_back({Tr::tr("Layout"),
                          options.hideLengths ? Tr::tr("Not to scale.") : Tr::tr("Not to scale: build to the lengths shown."),
                          [&](QPainter &p, const QRectF &area) {
                              drawScene(p, layout, area, Tr::tr("Nothing is placed in the layout yet."), layoutBalloons);
                          },
                          true});
    } else {
        sheets.push_back({Tr::tr("Layout - With Factory Harness"),
                          Tr::tr("Not to scale. The existing (factory) harness is faded; build the rest."),
                          [&](QPainter &p, const QRectF &area) {
                              layout.setShowFactoryHarness(true);
                              drawScene(p, layout, area, Tr::tr("Nothing is placed in the layout yet."), layoutBalloons);
                          },
                          true});
        sheets.push_back({Tr::tr("Layout - Add-on Only"),
                          options.hideLengths ? Tr::tr("Not to scale.")
                                              : Tr::tr("Not to scale: build to the lengths shown. Cuts are measured "
                                                       "from the factory connector named under them."),
                          [&](QPainter &p, const QRectF &area) {
                              layout.setShowFactoryHarness(false);
                              drawScene(p, layout, area, Tr::tr("The layout has only factory parts."), layoutBalloons);
                          },
                          true});
    }
    // One schematic sheet prints as before. Several print together on one page first
    // (`schematicOverview`), then one page each.
    const auto &schematicSheets = harness.schematic.sheets;
    if (!drawings || !printSchematic) {
        // Cut list only, or no schematic sheets chosen.
    } else if (schematicSheets.size() == 1) {
        sheets.push_back({Tr::tr("Schematic"), QString(), [&](QPainter &p, const QRectF &area) {
                              drawScene(p, schematic, area, Tr::tr("Nothing is placed on the schematic yet."));
                          }});
    } else {
        if (!onlyOne && options.schematicOverview)
            sheets.push_back({Tr::tr("Schematic - All Sheets"), QString(),
                              [&](QPainter &p, const QRectF &area) { drawSheetsTiled(p, schematic, area); }});
        for (int i = 0; i < int(schematicSheets.size()); ++i) {
            const QString id = schematicSheets[size_t(i)].id;
            if (onlyOne && id != onlySheet)
                continue;
            sheets.push_back({Tr::tr("Schematic - %1").arg(sheetDisplayName(harness.schematic, i)),
                              Tr::tr("Sheet %1 of %2").arg(i + 1).arg(schematicSheets.size()),
                              [&, id](QPainter &p, const QRectF &area) {
                                  schematic.setCurrentSheet(id);
                                  drawScene(p, schematic, area, Tr::tr("Nothing is placed on this sheet yet."));
                              }});
        }
    }

    const QStringList cutColumns = options.cutListColumns.isEmpty() ? cutListPrintColumnKeys() : options.cutListColumns;
    std::vector<TableBlock> cutList{cutListBlock(harness, model.library(), cutColumns)};
    for (TableBlock &block : options.suppliedWires ? suppliedBlocks(harness, model.library()) : std::vector<TableBlock>{})
        cutList.push_back(std::move(block));
    for (TableBlock &block : spliceCoveringBlocks(harness, model.library()))
        cutList.push_back(std::move(block));
    for (TableBlock &block : cableBlocks(harness, model.library()))
        cutList.push_back(std::move(block));
    dropColumns(cutList, options);
    std::vector<TableBlock> pinouts = pinoutBlocks(harness, model.library());
    fitNotes(cutList, painter, content.width());
    fitNotes(pinouts, painter, content.width());
    auto addTableSheets = [&](const QString &title, const QString &subtitle, const std::vector<TableBlock> &blocks) {
        for (const std::vector<BlockSlice> &slices : paginate(blocks, content.height())) {
            sheets.push_back({title, subtitle, [slices](QPainter &p, const QRectF &area) {
                                  qreal y = area.top();
                                  for (const BlockSlice &slice : slices) {
                                      if (y > area.top())
                                          y += kBlockGap;
                                      y += drawSlice(p, slice, QRectF(area.left(), y, area.width(), area.bottom() - y));
                                  }
                              }});
        }
    };
    if (!drawings || (options.cutList && !onlyOne))
        addTableSheets(Tr::tr("Wire Cut List"),
                       Tr::tr("Sorted for cutting: by gauge, then color. Lengths include end allowances and service loop."),
                       cutList);
    if (drawings && options.pinouts && !onlyOne && !pinouts.empty())
        addTableSheets(Tr::tr("Connector Pinouts"), QString(), pinouts);
    if (drawings && options.connectorViews && !onlyOne) {
        for (const std::vector<ViewTile> &page : connectorViewPages(harness, model.library(), content.size()))
            sheets.push_back({Tr::tr("Connector Views"), QString(),
                              [page](QPainter &p, const QRectF &area) { drawConnectorViews(p, page, area); }});
    }
    std::vector<TableBlock> tooling;
    if (drawings && options.tooling && !onlyOne)
        tooling = toolingBlocks(harness, model.library());
    fitNotes(tooling, painter, content.width());
    if (!tooling.empty())
        addTableSheets(Tr::tr("Suggested Tooling"), QString(), tooling);
    // Kept here: the sheets point into the blocks until they are painted.
    // From the harness with its part numbers (they group the lines), less the hidden columns.
    std::vector<TableBlock> bomTables;
    if (drawings && options.bom && !onlyOne) {
        PdfExportOptions makers;
        makers.hideManufacturers = options.hideManufacturers;
        makers.units = options.units;
        bomTables = bomBlocks(shareSafeHarness(source.harness(), source.library(), makers), model.library(), options.balloons);
        dropColumns(bomTables, options);
        fitNotes(bomTables, painter, content.width());
    }
    if (!bomTables.empty()) {
        addTableSheets(Tr::tr("Bill of Materials"), Tr::tr("Lengths are cut lengths; \"with waste\" adds the harness waste factor."),
                           bomTables);
    }
    std::vector<TableBlock> cost;
    if (drawings && options.printsCostSheet() && !onlyOne) {
        PdfExportOptions makers;
        makers.hideManufacturers = options.hideManufacturers;
        makers.units = options.units;
        cost = costBlocks(shareSafeHarness(source.harness(), source.library(), makers), model.library(), options.currency);
        fitNotes(cost, painter, content.width());
    }
    if (!cost.empty())
        addTableSheets(Tr::tr("Cost to Build"),
                       Tr::tr("For one harness, lengths with waste. Prices as typed or imported on the dates shown: check them "
                              "before you quote."),
                       cost);
    std::vector<TableBlock> revisions;
    if (drawings && options.revisions && !onlyOne)
        revisions = revisionBlocks(harness);
    fitNotes(revisions, painter, content.width());
    if (!revisions.empty())
        addTableSheets(Tr::tr("Revision History"), QString(), revisions);

    const int count = int(sheets.size());
    if (count == 0) {
        painter.end();
        if (error)
            *error = Tr::tr("No sheets are chosen to print.");
        return 0;
    }
    for (int i = 0; i < count; ++i) {
        if (i > 0 && !device.newPage()) {
            painter.end();
            if (error)
                *error = Tr::tr("Could not start a new page.");
            return 0;
        }
        const Sheet &sheet = sheets[size_t(i)];
        // The sheet's frame: drawn again last, over the white backgrounds of the Notes box and
        // the title block that sit in its corners (#12: under the Notes box it disappeared).
        auto drawFrame = [&] {
            painter.setPen(QPen(kInk, pt(1.2)));
            painter.setBrush(Qt::NoBrush);
            painter.drawRect(frame.adjusted(pt(0.6), pt(0.6), -pt(0.6), -pt(0.6)));
        };
        drawFrame();

        const QRectF heading(content.left(), frame.top() + kPageInset, content.width(), kSheetHeadingHeight);
        painter.setFont(font(14, true));
        painter.setPen(kInk);
        painter.drawText(heading, Qt::AlignLeft | Qt::AlignTop, sheet.title);
        if (!sheet.subtitle.isEmpty()) {
            painter.setFont(font(8));
            painter.setPen(kCaption);
            painter.drawText(heading, Qt::AlignRight | Qt::AlignTop, sheet.subtitle);
        }
        if (!notice.isEmpty()) {
            painter.setFont(font(9, true));
            painter.setPen(kInk);
            painter.drawText(QRectF(content.left(), heading.bottom(), content.width(), kNoticeHeight),
                             Qt::AlignHCenter | Qt::AlignVCenter, notice);
        }

        const bool withNotes = sheet.notes && !notesBox.isEmpty();
        const QRectF area = withNotes ? page.layoutArea() : content;
        painter.save();
        painter.setClipRect(area);
        sheet.paint(painter, area);
        painter.restore();
        if (withNotes)
            drawNotes(painter, notesBox, page.notes);
        drawTitleBlock(painter, frame, harness.info, options, withNotesBox, i + 1, count);
        drawFrame();
    }
    painter.end();
    return count;
}

namespace {

int exportPdf(const HarnessModel &model, const QString &path, PrintContent content, const PdfExportOptions &options,
              QString *error)
{
    QPdfWriter writer(path);
    writer.setResolution(kResolution);
    writer.setTitle(model.harness().info.name);
    writer.setCreator(QCoreApplication::applicationName());
    writer.setPageLayout(pageLayout(options.pageSize));
    QString why;
    const int count = paintSheets(model, writer, content, options, &why);
    if (count == 0 && error)
        *error = Tr::tr("Could not write “%1”.").arg(path);
    return count;
}

} // namespace

int exportBuildPackage(const HarnessModel &model, const QString &path, const PdfExportOptions &options,
                       QString *error)
{
    return exportPdf(model, path, PrintContent::BuildPackage, options, error);
}

int exportCutList(const HarnessModel &model, const QString &path, const PdfExportOptions &options, QString *error)
{
    return exportPdf(model, path, PrintContent::CutList, options, error);
}

} // namespace tbh::app
