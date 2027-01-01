// SPDX-License-Identifier: GPL-3.0-or-later
#include "ui/HelpDialog.h"

#include <QAction>
#include <QDialogButtonBox>
#include <QHeaderView>
#include <QSet>
#include <QTabWidget>
#include <QTableWidget>
#include <QTextBrowser>
#include <QVBoxLayout>

#include <algorithm>

namespace tbh::app {

namespace {

QTextBrowser *page(const QString &html, QWidget *parent)
{
    auto *browser = new QTextBrowser(parent);
    browser->setOpenExternalLinks(false);
    browser->setHtml(html);
    return browser;
}

} // namespace

std::vector<HelpDialog::ShortcutEntry>
HelpDialog::collectShortcuts(QWidget *window, const std::vector<std::pair<QWidget *, QString>> &editors)
{
    std::vector<ShortcutEntry> entries;
    QSet<QString> seen;
    for (QAction *action : window->findChildren<QAction *>()) {
        if (action->shortcuts().isEmpty() || action->text().isEmpty())
            continue;
        QString where = tr("Anywhere");
        if (action->shortcutContext() == Qt::WidgetWithChildrenShortcut) {
            QStringList places;
            for (const auto &[editor, name] : editors) {
                if (editor->actions().contains(action))
                    places << name;
            }
            if (places.isEmpty())
                continue; // only reachable from a menu
            where = places.join(QStringLiteral(", "));
        }
        QStringList keys;
        for (const QKeySequence &key : action->shortcuts())
            keys << key.toString(QKeySequence::NativeText);
        QString text = action->text();
        text.remove(QLatin1Char('&'));
        text.remove(QStringLiteral("..."));
        const QString id = text + keys.join(QLatin1Char('|')) + where;
        if (seen.contains(id))
            continue;
        seen.insert(id);
        entries.push_back({text, keys.join(QStringLiteral(", ")), where});
    }
    // Keys the editors handle themselves (not actions).
    entries.push_back({tr("Next / previous item"), QStringLiteral("] / ["), tr("Schematic, Layout")});
    entries.push_back({tr("Nudge selection (10x with Shift)"), tr("Arrow keys"), tr("Schematic, Layout")});
    entries.push_back({tr("Cancel / clear selection"), tr("Esc"), tr("Schematic, Layout")});
    entries.push_back({tr("Edit next row / previous row"), tr("Enter / Shift+Enter"), tr("Pin text editor")});
    entries.push_back({tr("Edit next / previous cell"), tr("Tab / Shift+Tab"), tr("Pin text editor")});
    std::stable_sort(entries.begin(), entries.end(), [](const ShortcutEntry &a, const ShortcutEntry &b) {
        return a.where < b.where;
    });
    return entries;
}

HelpDialog::HelpDialog(const std::vector<ShortcutEntry> &shortcuts, Page start, QWidget *parent)
    : QDialog(parent)
    , m_tabs(new QTabWidget(this))
{
    setWindowTitle(tr("Help"));
    resize(760, 600);

    const QString gettingStarted = tr(
        "<h2>Getting started</h2>"
        "<ol>"
        "<li><b>Schematic tab.</b> Add connectors (<b>C</b>). Set the pin count with "
        "<b>&minus;</b>/<b>+</b> in the header or by typing it, and fill labels in bulk with "
        "<i>Pin labels...</i> in Properties. Double-click a pin to type its label or circuit. "
        "Right-click a connector > <i>Schematic Pins</i> to draw its pin leads on one side only "
        "or list its pins in reverse order.</li>"
        "<li><b>Built-in connectors.</b> <i>Place &gt; Connector Library...</i> (<b>D</b>) adds the plugs of an "
        "engine ECU, power box, dash or other device with the maker's pinout. The pinouts are not verified: "
        "check them against the maker's latest before wiring. Their pin names and circuits are locked; "
        "<i>Unlock pinout</i> in Properties, or the right-click menu, lets you change them, e.g. to name an "
        "auxiliary output for what it drives. To add a device of your own, draw its connectors, select them "
        "and use <i>Edit &gt; Add Selection to Connector Library...</i> (again after a change, picking <i>Update</i> under <i>Save as</i>); <i>Import...</i> and <i>Save to File...</i> in the "
        "dialog share devices with others.</li>"
        "<li><b>Draw wires</b> by dragging from a pin, or the short lead next to it, to another pin or a "
        "splice (<b>S</b> adds one), or to empty space for a flying lead. <b>F</b> adds a flying lead and "
        "<b>E</b> an eyelet: drag from the short lead on either side to a pin to wire it, and set the end "
        "type (ring terminal, bare end), label and terminal P/N in Properties. <b>G</b> adds a ground eyelet; "
        "any splice or free end can show a ground, chassis ground or power symbol (Symbol in Properties). "
        "A pin's circuit text is copied to an empty pin at the other end, through any splices, and "
        "renaming it renames the pins and wires there that still had the old text (clear a pin's text "
        "first to give it its own). Preferences can turn on suggestions while typing circuit text. "
        "Set color, stripe, gauge and wire type in Properties; select "
        "several wires to change them together. Drag a selected wire's end to move it (drop it on the lead "
        "at the other side of its pin to change sides, or right-click the wire > <i>Side at ...</i>), or drag the wire "
        "sideways to move its vertical run so parallel wires do not overlap. A new wire whose vertical run "
        "would lie on another wire's is drawn beside it (<i>Edit &gt; Preferences &gt; Space new schematic "
        "wires apart</i>, 1 grid step; wires already drawn do not move). Wires go around connector "
        "boxes in their way; a dashed red line means there is no clear way (move the connectors apart). "
        "Right-click a wire > <i>Wire Style</i> for rounded square corners, 45-degree corners or "
        "straight wires.</li>"
        "<li><b>Wire without dragging.</b> In a connector's pin table, type where a pin goes in "
        "<i>Wired to</i> (e.g. <i>ECU : 12</i>, a splice or a flying lead; commas for several), or "
        "right-click a pin and choose <i>Connect Pin To...</i>. Select several cells to wire many pins "
        "at once. Every wire gets a unique <b>circuit ID</b> (C001, C002, ...), shown in Properties, "
        "the cut list and pinouts; the Problems panel flags an ID used twice.</li>"
        "<li><b>Ident markers.</b> Colored heat shrink sleeves that spell the circuit number: type the "
        "digits in a wire's <i>Ident markers</i>, or press <i>From circuit ID</i> (C012 = 0-1-2) with one or "
        "many wires selected. Tick <i>Different markers on end B</i> when the ends differ. The cut list and "
        "pinouts show them and the BOM counts them. <i>Edit > Preferences</i> sets the most per wire end, "
        "3 to start with, up to 99. Enter the kits you use under Edit > Parts Library > <i>Ident Markers</i>.</li>"
        "<li><b>Splice and eyelet connections.</b> Select a splice or a free end (eyelet, ring terminal, "
        "flying lead...): <i>Connections</i> in Properties numbers its connection points like pins. Set the "
        "<i>Count</i> for spare points, type a circuit to plan it, and type in <i>Wired to</i> (e.g. "
        "<i>ECU : 12</i>) to wire a point to anything, on any sheet; clear it to remove the wire. "
        "<i>Off sheet</i> names the sheet a wire goes to when it is drawn with an off-sheet tag. Point "
        "at a splice or free end on the schematic to see its circuits; <i>View &gt; Show Splice Circuits</i> "
        "lists them beside each splice and eyelet, on screen and in print.</li>"
        "<li><b>Splice parts.</b> A splice's <i>Part number</i> in Properties lists the splices on the parts "
        "library's <i>Splices</i> tab; enter the ones you use there, from their datasheets. A <i>butt</i> splice "
        "takes its wire sizes in each end, a <i>parallel</i> one all its wires together. A splice whose wires do "
        "not fit has a red ! on the schematic and a line in the Problems panel. For wires too small for it, add "
        "spare strands and tick <i>Built up with spare wire</i>. A splice soldered or welded without a part needs "
        "no part number.</li>"
        "<li><b>Splice covering.</b> Each splice has a <i>Covering</i> in Properties: none, heat shrink, "
        "tape or other, with a part from the parts library and a length. Heat shrink set to <i>Auto</i> "
        "takes the smallest heat shrink that goes over the wires at the splice and grips them when shrunk; "
        "type the <i>Splice diameter</i> and <i>Splice length</i> and it goes over the splice itself too. "
        "The Problems panel warns about heat shrink that is smaller or shorter than its splice "
        "(<i>Auto picks</i> limits it to adhesive-lined or standard; tick <i>Adhesive-lined</i> on the "
        "parts library's Sleeving tab). New splices get the covering set under <i>Edit &gt; Preferences "
        "&gt; Splices</i> (heat shrink, Auto, 1 in to start with); splices already drawn keep theirs. "
        "Each covering is one piece in the bill of materials' sleeving (hover a sleeving row to see "
        "its splices), and the cut list has a <i>Splice coverings</i> table of the pieces to cut. On the "
        "layout a covered splice has a band over it: solid for heat shrink, hatched for tape, dashed for "
        "other.</li>"
        "<li><b>Fill many cells.</b> In the pin table, select several cells and type, paste (Ctrl+V) "
        "or press Delete to change them all; Ctrl+C copies them.</li>"
        "<li><b>Labels.</b> On the Layout tab, right-click a segment and choose <i>Add Label Here</i>, "
        "then type what is printed on it (double-click a label to change it later). Drag a label along "
        "its segment, or type its distance in Properties, where you also set its part number and an "
        "optional protective cover such as clear heat shrink with its length. The BOM counts labels "
        "and adds the cover length to the sleeving totals.</li>"
        "<li><b>Backshells, boots and strain relief.</b> A connector's Properties take a backshell part "
        "number, a heat shrink boot (pick one from the <i>Boots</i> tab of the parts library) and a strain "
        "relief part number (e.g. the zip tie or clamp on the backshell). A library boot is checked: its "
        "wire end must shrink down onto the connector's wires and open wide enough to go over them, and "
        "the boot must list the connector's housing if it lists any. On the "
        "Layout tab, right-click a segment and choose <i>Add Zip Tie Here</i>, or right-click a branch "
        "point for <i>Add Zip Tie at Branch</i> (it goes on the trunk at the breakout). Each new label or "
        "tie starts with the last one's part number. All are counted in the BOM.</li>"
        "<li><b>Factory harness and add-ons.</b> To tap into or copy an existing (factory) harness, "
        "draw it, then tick <i>Factory</i> in Properties for its wires and connectors: they are drawn "
        "dashed and left out of the BOM, cut list and pinouts (add-on wires into a factory connector "
        "still count their terminals). Right-click a wire and choose <i>Cut Wire Here</i> to cut it in "
        "two; right-click a cut end and choose <i>Replace Cut with Splice</i>, drag the other piece's "
        "end onto the splice if it continues, and draw the add-on wires from the splice. When the wire "
        "is routed in the layout, <i>Cut Wire Here</i> asks how far along it the cut is; both cut ends "
        "go to that one point in the loom, labeled with its distance from the nearest factory connector "
        "(drag one cut end onto the other to join cut ends placed apart). A cut made before the wire "
        "was routed is placed like a splice: both cut ends go to one point; drag it onto the loom, or "
        "draw its branch from a connector and type the distance. In the layout the factory "
        "harness is faded (<i>View &gt; Show Factory Harness</i> hides it), and the build package "
        "prints the layout both with it and as the add-on only.</li>"
        "<li><b>Twisted and shielded cables.</b> Select two or more wires (any number), right-click "
        "and choose <i>Make Twisted / Shielded Cable</i>. Each wire keeps its own ends, so it still goes "
        "to any pin, splice, flying lead or eyelet. Where the wires leave a connector side by side, the "
        "schematic draws them twisting around each other in their own colors, however many there are, "
        "with a dashed outline for a shield; otherwise a small tag on each wire. In the layout the "
        "cable's wires twist around each other along the bundle. In the cable's Properties: twisted or not, one twist every (printed), built from "
        "loose wires or bought, part numbers and the jacket diameter. <i>Add Shield Wire</i> adds the "
        "shield as a dotted wire with a loose end at each end of the cable: drag each end onto a splice, "
        "an eyelet or a pin, e.g. splice the shield and run a ground wire from the splice to a ground "
        "eyelet; a loose (bare) end means trimmed back. A wire can be in several cables, such as two "
        "twisted pairs under one overall shield. Wires of a cable you twist yourself are longer by the "
        "twist take-up (harness settings, an approximate 5 % by default). A bought cable is one BOM line "
        "by length and one line in the cut list: one piece as long as its longest wire, with the wires to trim "
        "shorter in the Note column. Its jacket sets the bundle size; "
        "a built cable's shield is counted as braid. Delete on a cable only ungroups its wires. The "
        "Problems panel warns when a twisted cable's wires take different routes in the layout.</li>"
        "<li><b>Coax and shielded wires.</b> Right-click a wire and choose <i>Make Coax Cable</i>, or "
        "<i>Shield This Wire</i> for a braid over an ordinary wire. The shield has two ends of its own: each lands on "
        "the shell of the connector there, if it has one, or is a bare end to drag to a pin, eyelet or splice. "
        "<i>Place &gt; Add RF Connector</i> adds a connector with a center contact and a shell; right-click a pin "
        "&gt; <i>Pin ... Contact</i> to change what it is. Type the coax in the cable's Properties; the parts "
        "library's <i>Coax</i> tab gives its size and impedance (check the datasheet of the cable you buy). It "
        "is cut and bought as one cable. Deleting the center wire deletes the shield too.</li>"
        "<li><b>Several lines in one contact.</b> For a coax contact in one cavity, or one that carries e.g. eight "
        "lines and a shield, right-click the pin &gt; <i>Lines in This Contact</i>. Each line gets a row, a circuit and "
        "a wire of its own, all in one color: <i>5 Center</i>, <i>5 Shield</i>. A cable's shield lands on the contact's "
        "Shield line by itself. The cavity still takes one terminal and one seal. Fill in <i>Lines</i> for the "
        "terminal in the parts library, and picking it for a pin does this for you.</li>"
        "<li><b>Units.</b> <i>Edit &gt; Convert Units</i> shows the whole harness in inches, millimeters or "
        "centimeters. <i>Lengths in</i> on the BOM's Cut List tab and in the export dialogs changes only the list, "
        "e.g. millimeters for a wire cutting machine.</li>"
        "<li><b>Connector parts library.</b> <i>Edit &gt; Parts Library</i> holds connector housings, "
        "heat shrink boots and the terminals, seals and cavity plugs made for them (Deutsch DT/DTM/DTP, AMPSEAL, Weather Pack, "
        "Metri-Pack 150/280, Superseal 1.5 and some Molex CMC and MX150 parts are included, marked "
        "<i>approx.</i>: check them against the manufacturer's drawings). Add your "
        "own there or with <i>Import Parts CSV...</i> (<i>Save CSV Template...</i> shows the columns). "
        "<b>From DigiKey or Mouser:</b> search on their website, download the results as a CSV file "
        "(DigiKey: <i>Download Table</i>), and pick that file in <i>Import Parts CSV...</i>. You see every "
        "part, its type and how each column is used before anything is added; other suppliers' lists work "
        "too once you say which column holds what. Parts you have already keep everything you entered. "
        "The program itself never goes online. "
        "The library stays open while you work: it is a tab beside <i>Project</i>, and its title bar's button "
        "(or dragging it out) puts it in a window of its own, also on another screen. <i>Save</i> keeps your "
        "changes and the harness can use them right away; <i>Revert</i> goes back to the library as last saved. "
        "Pick a housing in a connector's <i>Part number</i> to fill its pins; the terminal, seal and plug "
        "cells then list the parts made for it first. A housing that mixes contact sizes (Deutsch HDP, "
        "mil-spec circulars) gives each cavity's size in the library's <i>Contact sizes</i>, e.g. "
        "<i>20: 1-26; 16: 27-29</i>; the cells then offer only parts of that cavity's size. A part that "
        "fits several sizes lists them all in its <i>Contact size</i>, e.g. <i>12, 16</i>. A housing's "
        "<i>Accessories</i> (e.g. <i>Wedgelock: W2S; TPA: 1234-567 x2</i>) are parts every connector of "
        "that housing needs, such as a wedgelock, TPA, CPA or cover; the BOM counts them for each "
        "connector. A housing can have a <i>Picture</i>, such as its mating face with the cavity numbers "
        "(a PNG, JPEG or SVG file, or a screenshot pasted in), and a terminal its <i>Crimper</i>, "
        "<i>Locator</i>, <i>Extraction</i> and <i>Insertion tool</i>: the build package prints them for the "
        "parts used as <i>Connector Views</i> and <i>Suggested Tooling</i>. The picture is also in the connector's Properties, and "
        "<i>Print scale</i> makes it print larger or smaller; the tools are also on the BOM's <i>Tools</i> tab. "
        "<b>Shared libraries:</b> in <i>Edit &gt; Preferences &gt; Parts libraries</i>, <i>Add Folder...</i> "
        "a folder holding a <i>library.json</i> (a shared or network drive, a USB stick, or a git checkout "
        "the team pulls). All listed libraries are used together; <i>Save my edits to</i> picks the one "
        "<i>Edit &gt; Parts Library</i> changes (yours by default), and the others are only read: their "
        "parts are on the <i>Other Libraries</i> tab, where <i>Copy to</i> brings one over to change it. "
        "Type in the filter box above a list to find a part by number, type, maker or library, and click "
        "a column heading to sort by it (again to reverse). "
        "When two have the same part, the edited library wins, then yours, then the folders from the top. "
        "<i>File &gt; Reload Parts Libraries</i> reads them again after a teammate's change; if one saved the shared library while you had it "
        "open, your edits are added to theirs. "
        "<b>Sharing a harness:</b> a harness file carries the parts it uses, and they go before the parts in "
        "your library, so it looks the same on every computer. If some differ from yours, a bar says so when you "
        "open it. <i>Review...</i> there, or <i>Edit &gt; Parts in This Harness</i>, shows both side by side: use "
        "the file's or yours in this harness, save the file's to your library beside yours as <i>DT04-2P (1)</i>, "
        "overwrite yours, or add parts you don't have. A part you change in your library also changes in the "
        "harness that is open. <i>File &gt; Save Copy for Sharing</i> saves a separate file to send, with or "
        "without prices, notes, author and revision history, crimp tools and pictures; a normal save never has "
        "prices. "
        "<b>Assemblies:</b> select connectors (an ECU and its plugs, say) on the schematic and use "
        "<i>Edit &gt; Save Selection as Assembly...</i> (or right-click): the connectors, splices and free "
        "ends, their pins and circuit text, the wires between them and the parts they use are saved in "
        "an <i>assemblies</i> folder beside the library edits go to, so shared folders share them too. "
        "<i>Place &gt; Insert Assembly...</i> puts a copy on the current sheet (change it freely; the "
        "saved one stays as it is); <i>Insert from File...</i> there takes any harness file. A label "
        "already in the drawing gets a number (ECU-2), and parts you don't have come along with it. "
        "<b>Pre-made parts</b> (pigtails, patch cords): <i>Edit &gt; Save Selection as Pre-made Part...</i> "
        "saves the selection under the part number you order it as. Tick which free ends come crimped, "
        "and under <i>Comes with</i> what else you get: housing, seals, cavity plugs, wedgelock/TPA/CPA, "
        "boot or backshell. Each inserted copy is one line in the bill of materials; whatever is not "
        "ticked is counted on its own, its wires are listed as supplied instead of cut (a lead with a "
        "bare end is trimmed to what its route needs, or to the <i>Trim to</i> you type in the wire's "
        "Properties, to stagger splices or cut down a long lead), and its pinout "
        "says which part it is. A copy's connector Properties show the same check boxes, to change what "
        "that copy comes with. What the part fixes (its housing, contacts, and its leads' wire and supplied "
        "length) is read-only there; <i>Detach from pre-made part</i> makes the copy ordinary parts again "
        "(the bill of materials then counts them one by one). Its wires print in their own Supplied "
        "(pre-made) table on the cut list sheet; untick <i>with Supplied (pre-made) wires</i> in the "
        "export options to leave it out. The Problems panel checks each supplied "
        "wire against its route (marked red or amber on the layout when it fails): shorter than the route needs (or a Trim to longer than what was supplied) "
        "is an error; a patch cord crimped at both ends with much more length than needed is a warning, "
        "set in Preferences, Pre-made Parts. "
        "When a terminal or seal does not take its wire's "
        "size or insulation diameter (thin wall TXL or Tefzel in a seal made for thicker wire, say), or "
        "is not listed for the housing, the pin table cell turns red with a warning icon, a red ! marks "
        "the pin on the schematic (hover for the reason) and the Problems panel lists it. Only parts in "
        "the library are checked; <i>Edit &gt; Preferences &gt; Check terminals, seals and plugs against "
        "the parts library</i> turns the checks off. Wire sizes: a terminal can be rated in AWG and in "
        "mm² (type both in its <i>Wire from</i> / <i>Wire to</i> cell, e.g. <i>20 AWG / 0.5 mm²</i>, "
        "as the datasheet gives them); a metric wire is checked against the mm² rating. A part rated "
        "in one unit takes the other at its standard size (1.5 mm² = 16 AWG, 0.75 mm² = 18 AWG, "
        "2.5 mm² = 14 AWG).</li>"
        "<li><b>Sheets.</b> A large schematic can be split into sheets, like pages: the tabs above the "
        "schematic switch sheets, <b>+</b> adds one, double-click renames, and right-click moves or "
        "deletes one (its items move to the sheet before it). Right-click items, or use <i>Arrange &gt; "
        "Move to Sheet</i>, to move them. One connector or splice can be on several sheets, e.g. the ECU "
        "on an injector sheet and a coil sheet: paste it onto another sheet, use <i>Place &gt; Add "
        "Existing Item to Sheet</i>, or <i>Arrange &gt; Also Show on Sheet</i>. It stays one item in "
        "the layout and BOM, each wire stays on the sheet it was drawn on, and Delete on a shared item "
        "only removes it from that sheet. A wire can be shown on several sheets too (copy it with "
        "its ends, or <i>Also Show on Sheet</i>), e.g. a power feed to a splice: still one wire to "
        "cut. A wire to another sheet ends in a tag naming the other end "
        "and its sheet; double-click the tag to go there. The PDF build package prints all sheets "
        "side by side, then one page per sheet.</li>"
        "<li><b>Find things.</b> <b>Ctrl+F</b> finds connectors by name, and pins by label or circuit "
        "text, on every sheet; <b>Enter</b> goes to the next match. Double-click a connector in the "
        "<i>Project</i> panel to go to it on the schematic.</li>"
        "<li><b>Layout tab.</b> Double-click each item under <i>Not in the layout yet</i> to place it (or press "
        "<b>Place All</b> to drop them all in, slightly offset), add "
        "branch points (<b>B</b>), and draw segments by dragging the short lead on the side of a point (or "
        "anywhere on it with the Segment tool, <b>W</b>). Type each branch "
        "length: the drawing does not need to be to scale. A splice lives inside the sleeving: place it, "
        "then drag it onto a bundle. The bundle is split there; double-click the splice to type its "
        "distance from one end, and the bundle keeps its total length. Under each splice in a bundle, "
        "its distance from the connector at the end of the bundle (else from the nearer end) shows "
        "where it goes, e.g. <i>3 inches from J1</i>, on screen and on the printed layout.</li>"
        "<li><b>Both at once.</b> <i>View &gt; Split Schematic and Layout</i> (<b>Ctrl+\\</b>, or the "
        "<i>Split View</i> button by the tabs) shows the two editors together; <i>View &gt; Split "
        "Direction</i> picks side by side or stacked. Menu commands act on the editor you last clicked.</li>"
        "<li><b>Settings.</b> With nothing selected, Properties shows the harness settings: end "
        "allowances, service loop, twist take-up, rounding and waste factors.</li>"
        "<li><b>Check.</b> Select a wire to see its cut length and how it was calculated. Select anything "
        "to highlight what it connects to: a wire, pin, splice or connector lights its whole circuits, "
        "through every splice to the pins, flying leads and eyelets at the ends (each eyelet is its own "
        "end, ground eyelets too); the other wires of a twisted pair are dimmed. The <i>Problems</i> "
        "panel lists unrouted wires. <i>View &gt; Layout Wires &gt; Single Line</i> draws each bundle as "
        "one solid line with its number of wires, for busy layouts (<i>Every Wire</i>, the default, "
        "draws a colored stripe per wire); the printed layout follows the view.</li>"
        "<li><b>Sleeving.</b> Select a segment to see its bundle diameter and pick sleeving; the "
        "recommended size follows your wires. <i>Extra Layers</i> adds more sleeving over it, inside to "
        "outside: over the whole segment or a length measured from either end (with a gap if needed), "
        "checked against the bundle or a diameter you measured under it, and cut to the covered length or "
        "to a length you type with the reason. Each layer is counted in the BOM. To sleeve a branch "
        "split by splices in one piece, select all its segments (Ctrl+click, or drag a box around "
        "them): Properties sets one sleeving on all of them, sized for the largest bundle. Where "
        "segments with the same sleeving meet at a splice or a bend, the BOM counts one piece. In the "
        "Parts Library, a sleeving's kind can be <i>Braided, expanding</i> (e.g. PET) or <i>Braided, "
        "non-expanding</i> (fixed size, e.g. nylon multifilament); either way its inside diameter must "
        "fit the bundle.</li>"
        "<li><b>What it costs to build.</b> The BOM's <i>Cost</i> tab multiplies each line by its unit price and adds "
        "them up. Double-click a <i>Unit price</i> to type it, or fill in prices under Edit > Parts Library > "
        "<i>Prices</i>; importing a supplier's CSV brings theirs. Wire and sleeving are priced per foot or per meter "
        "and include waste. For labor, add an item in hours on <i>Other Items</i>. Lines without a price are counted "
        "beside the total. Prices stay in your parts library, and go into a harness file only with <i>Save Copy for Sharing</i>; <i>Cost sheet (prices)</i> in "
        "the export options prints them.</li>"
        "<li><b>Pinouts tab.</b> Pick a connector or splice on the left to see its picture, part number and every "
        "pin with its circuit, wire, color and where it goes, as the pinout sheets print. It follows the schematic "
        "and is changed there; pins with nothing wired are gray, with N/A. Double-click a row to go to that wire on "
        "the schematic. <i>Add Picture</i> there, or right-click a connector on the schematic &gt; <i>Connector "
        "Picture</i>, adds a photo of it. It is saved in the harness file, for everyone who opens it.</li>"
        "<li><b>Lengths that came out different.</b> Type the length to cut in a wire's <i>Length override</i> "
        "(Properties). It is used as typed, for that wire alone, also for a lead of a pre-made part; empty it to go "
        "back to the calculated length. For a twisted pair or other cable, click the cable and type it there: it goes "
        "to all its wires at once.</li>"
        "<li><b>BOM tab.</b> A warning mark on a tab means lines there lack something; <i>Show</i> at the top goes to "
        "each and says what. Review wire, cut list, cables, sleeving and parts, add other items, and export "
        "CSV. The cut list is in cutting order; tick each wire as you cut it (the ticks are saved with the "
        "harness, and a wire whose length changes after it was cut is flagged). Wire colors show as "
        "swatches, or as tinted rows to read from across the bench (Preferences). Pick the text size "
        "from the Text size list at the top (Ctrl+wheel over a table, or Ctrl+= and Ctrl+-, steps through it). "
        "Print... and Export PDF... on the Cut List tab print the cut list alone (also in the File menu, "
        "with Print Build Package, Ctrl+P; Export Build Package is Ctrl+E). Before the build package is exported or printed you pick "
        "the page size (export) and what it includes: <i>Description</i> (the harness description in "
        "full in the layout sheet's Notes box; tick <i>also in the title block of every sheet</i> for a "
        "one-line Description row in each title block too; untick Description to leave it off the "
        "printout), <i>Flag notes</i>, and <i>Bill of materials</i> sheets "
        "(parts, wire, cables, sleeving and other items, after the pinouts) so suppliers get everything "
        "in one file. A connector's <i>Notes</i> print under its pinout table, and notes in the pin "
        "table's Notes column print in a Notes column of the pinouts and in the cut list's Note column "
        "(a printed pinout leaves out pins without a wire, plug or note, and says how many: <i>Pins in print</i> in the "
        "connector's Properties prints all of them, or a list such as <i>1-25, 61</i>) "
        "(a note wraps in its cell; one of more than three lines prints in full under the table). "
        "Under <i>Sheets</i> you choose which sheets print: <i>Layout</i>, <i>Schematic</i>, "
        "<i>Cut list</i>, <i>Pinouts</i> and <i>Bill of materials</i>, e.g. the schematic alone to share "
        "with a customer; the title blocks then count only the sheets printed (\"1 of 1\"). "
        "<i>with item balloons</i> (beside <i>Bill of materials</i>) numbers the BOM's rows in an "
        "<i>Item</i> column and puts the same numbers in circles at the connectors, splices and their "
        "coverings, ring terminals, labels, ties, sleeving, cables and pre-made parts on the layout sheet. "
        "Where several items are at one place, such as a connector with its terminals, seals, plugs, boot and "
        "wedgelock, one box lists all their numbers. "
        "Under <i>Share-safe copy</i>, for customers: hide part numbers, the harness's own part number in the title block (a box of its own), manufacturer names and "
        "lengths, and add a notice under each sheet's heading (default \"CONFIDENTIAL - for review "
        "only. \u00a9 {year} {company}\"). {company} is the harness's <i>Copyright owner</i> (Harness "
        "panel, saved with the design) or else <i>Company name</i> in Edit &gt; Preferences &gt; "
        "Printing; with neither, no copyright is printed. <i>Preset</i> at the top sets all of these at "
        "once: <i>Full build package</i>, <i>Customer review</i> (the schematic alone with every "
        "share-safe option but the harness part number), <i>Supplier quote</i> (layout and BOM), or your own (<i>Save As...</i>, "
        "<i>Rename...</i>, <i>Delete</i>). <i>File &gt; Export Current Sheet</i> and <i>Print Current "
        "Sheet</i> (also <i>Export / Print This Sheet</i> on the drawing's right-click menu) print only the "
        "layout or the schematic sheet on screen, as it is in the package (\"Sheet 1 of 1\"), with the "
        "same page size and share-safe choices. "
        "The choices are remembered. A company logo and up to 3 lines of text (name, "
        "address, \"Proprietary\") for the top of every sheet's title block are set in "
        "<i>Edit &gt; Preferences</i> (<i>Title block logo</i> and <i>Title block text</i>). "
        "The harness <i>Description</i> (Properties, with nothing "
        "selected) prints in full as <i>Notes</i> beside the title block on the layout sheet, and, "
        "when you ask for it or when no layout sheet is printed (schematic only, the cut list alone), "
        "on one line in every sheet's title block. The layout is scaled to fill its page: <i>View &gt; Show "
        "Page Edges</i> shows that page around it while you draw. <i>History...</i> beside <i>Revision</i> there keeps "
        "a list of revisions (what changed, who approved it, when), printed as the last sheet.</li>"
        "<li><b>Arrange table columns.</b> In the BOM tables, the pin table and the parts library, drag a "
        "column header left or right to move the column. Right-click a header to move a column, hide or "
        "show columns, or <i>Reset Columns</i>. Each table remembers its columns. The printed cut list "
        "uses the Cut List tab's columns; CSV export keeps all columns in the usual order. "
        "<i>Edit &gt; Preferences &gt; Remember table column widths I drag</i> keeps widths you set "
        "(they grow and shrink with the text size).</li>"
        "<li><b>More than one screen.</b> Window &gt; Schematic, Layout, Pinouts or BOM in Its Own Window moves that "
        "page into a window of its own, with the menus and its toolbar, e.g. the schematic on one monitor "
        "and the layout on the other, or the cut list on a TV by the bench. Window &gt; <i>page</i> Window "
        "moves it to another screen or fills the screen (F11 in that window). The BOM and the pinouts "
        "have a text size of their own there. Close the window to put the page back; open windows reopen where you left "
        "them.</li>"
        "</ol>"
        "<p>Every change can be undone, except ticking wires on the cut list. Unsaved work is autosaved for recovery (see Preferences; the "
        "status bar shows when it last ran). After a crash, File &gt; Recover Unsaved Work opens it. Wire "
        "and sleeving sizes shipped with the app are approximate: check them in "
        "<i>Edit &gt; Parts Library</i>.</p>"
        "<p>This application makes no network connections.</p>"
        "<p><b>Run from a USB stick:</b> put a file named <i>portable.ini</i> or a folder named "
        "<i>portable-data</i> beside the program (beside the .AppImage file on Linux; on Windows also "
        "one level above the <i>bin</i> folder: the Windows zip comes with <i>portable.ini</i> at its "
        "top, next to <i>bin</i>), and the settings, your parts library, assemblies and recovery files are "
        "kept in <i>portable-data</i>, so they travel with the stick. On a read-only stick the "
        "program says so once and uses this computer instead. <i>Help &gt; About</i> shows which "
        "folder is in use.</p>");

    const QString mouse = tr(
        "<h2>Mouse</h2>"
        "<table cellpadding='4'>"
        "<tr><td><b>Wheel</b></td><td>Zoom around the pointer (over a scrolling connector: scroll its "
        "rows; Ctrl+wheel always zooms). With <i>Scroll wheel pans</i> in Preferences, the wheel or "
        "two-finger scroll pans and Ctrl+wheel zooms</td></tr>"
        "<tr><td><b>Pinch</b></td><td>Zoom (touchpads that report pinch gestures, and touchscreens)</td></tr>"
        "<tr><td><b>Touchscreen</b></td><td>One finger works like the left button: tap to click, "
        "double tap to double-click, drag to drag. Two fingers pinch to zoom and move together to "
        "pan</td></tr>"
        "<tr><td><b>Middle drag</b></td><td>Pan. Preferences can add right drag (a right-click "
        "without moving still opens the menu) or Space + left drag</td></tr>"
        "<tr><td><b>Middle double-click</b></td><td>Fit the drawing to the window, like Ctrl+0</td></tr>"
        "<tr><td><b>Drag on empty space</b></td><td>Select with a rectangle</td></tr>"
        "<tr><td><b>Click empty space</b></td><td>Deselect everything (Ctrl+drag adds to the "
        "selection instead)</td></tr>"
        "<tr><td><b>Right-click empty space</b></td><td><i>Add Note</i> puts a note right there"
        "</td></tr>"
        "<tr><td><b>Drag a connector header</b></td><td>Move it</td></tr>"
        "<tr><td><b>Drag from a pin row or its lead</b></td><td>Draw a wire (a splice's lead works "
        "too)</td></tr>"
        "<tr><td><b>Ctrl+click pins, then drag from one of them</b></td><td>Draw a wire from each, "
        "top to bottom as drawn: onto a pin, to it and the pins below it; onto a splice or flying "
        "lead, all to it; onto empty space, a flying lead each. Red: not enough pins below, nothing "
        "is drawn</td></tr>"
        "<tr><td><b>Drag a name in the layout</b></td><td>Move the name and the distance under it, not the "
        "part (drag the symbol for that); right-click &gt; Reset Label Position puts it back</td></tr>"
        "<tr><td><b>Drag a layout point's lead</b></td><td>Draw a segment to another point, or to empty "
        "space for a new branch point</td></tr>"
        "<tr><td><b>Drop a branch point onto another point</b></td><td>Join the two points</td></tr>"
        "<tr><td><b>Drag a selected segment's middle handle</b></td><td>Curve the segment (drag back to "
        "straighten, or right-click &gt; Straighten Segment)</td></tr>"
        "<tr><td><b>Double-click a note</b></td><td>Edit its text (clear it to delete the note); "
        "notes work on the schematic and the layout (Place &gt; Add Note, N)</td></tr>"
        "<tr><td><b>Right-click a layout note &gt; Flag Note</b></td><td>Make it a numbered flag note: "
        "its number in a square marks the spot on the drawing, and the printed layout lists its text "
        "by number in the Notes box. Numbers follow the order the notes were made. <i>Point "
        "At...</i> in the same menu draws a line from the square to everything you tick: connectors, "
        "splices, eyelets and other ends, bundles, branch points, labels and ties. The square moves with "
        "the first. Or right-click any of them &gt; <i>Add Flag Note</i></td></tr>"
        "<tr><td><b>Drag a selected wire's end</b></td><td>Move the end (the round handle) to another pin, "
        "splice, flying lead or eyelet, or to empty space for a new flying lead</td></tr>"
        "<tr><td><b>Drag an outline's edge</b></td><td>Move the outline and everything inside it "
        "(Place &gt; Add Outline, O, draws one around the selected items); drag its corner handle "
        "to resize it, double-click its title to rename it</td></tr>"
        "<tr><td><b>Drag a flying lead's or eyelet's lead</b></td><td>Draw a wire from it</td></tr>"
        "<tr><td><b>Click a pin row</b></td><td>Select that pin (highlights its wires)</td></tr>"
        "<tr><td><b>Double-click text</b></td><td>Edit it (pin label, circuit, connector name, wire "
        "name, segment length)</td></tr>"
        "<tr><td><b>Ctrl+click</b></td><td>Add to or remove from the selection</td></tr>"
        "</table>");

    auto *table = new QTableWidget(int(shortcuts.size()), 3, this);
    table->setHorizontalHeaderLabels({tr("Action"), tr("Keys"), tr("Where")});
    table->horizontalHeader()->setSectionResizeMode(0, QHeaderView::Stretch);
    table->verticalHeader()->hide();
    table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    table->setSelectionBehavior(QAbstractItemView::SelectRows);
    table->setAccessibleName(tr("Keyboard shortcuts"));
    for (int r = 0; r < int(shortcuts.size()); ++r) {
        table->setItem(r, 0, new QTableWidgetItem(shortcuts[size_t(r)].action));
        table->setItem(r, 1, new QTableWidgetItem(shortcuts[size_t(r)].keys));
        table->setItem(r, 2, new QTableWidgetItem(shortcuts[size_t(r)].where));
    }
    table->resizeColumnsToContents();
    table->horizontalHeader()->setSectionResizeMode(0, QHeaderView::Stretch);

    m_tabs->addTab(page(gettingStarted, this), tr("Getting Started"));
    m_tabs->addTab(table, tr("Keyboard Shortcuts"));
    m_tabs->addTab(page(mouse, this), tr("Mouse"));
    m_tabs->setCurrentIndex(int(start));

    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Close, this);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    auto *layout = new QVBoxLayout(this);
    layout->addWidget(m_tabs, 1);
    layout->addWidget(buttons);
}

} // namespace tbh::app
