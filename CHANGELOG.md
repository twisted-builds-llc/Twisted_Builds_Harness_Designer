# Changelog

## 0.1.4 (in progress)

### Printing and PDF export
- **BOM balloons** ([#12](https://github.com/twisted-builds-llc/Twisted_Builds_Harness_Designer/issues/12)): tick *with item balloons* beside *Bill of materials* in the
  export options and the printed BOM gets an *Item* column, with the same numbers in circles at the
  connectors, splices and their coverings, ring terminals, labels, ties, sleeving, cables and
  pre-made parts on the layout sheet. Balloons place themselves clear of the drawing and of each
  other. Off by default.
- **Revision history** ([#21](https://github.com/twisted-builds-llc/Twisted_Builds_Harness_Designer/issues/21)): *History...* beside Revision in the Harness panel lists each
  revision with its description, approval and date, and can set the title block's revision to the
  latest. It prints as the last sheet of the build package when there is one.
- **Connector views** ([#28](https://github.com/twisted-builds-llc/Twisted_Builds_Harness_Designer/issues/28)): give a housing in the parts library a picture (PNG, JPEG or
  SVG; *Choose...* or *Paste* a datasheet screenshot), and the build package prints the pictures of
  the connectors used, tiled, after the pinouts. Pictures are kept in the library and in the harness
  files that use them, at most 512 KB each.
- **Suggested tooling** ([#27](https://github.com/twisted-builds-llc/Twisted_Builds_Harness_Designer/issues/27)): terminals, seals and plugs in the parts library take a crimper,
  locator, extraction and insertion tool (also as CSV import columns). The build package lists the
  tools for the terminals used. No tools are seeded: fill in the ones your shop uses.
- **All Sheets page fills the page** ([#26](https://github.com/twisted-builds-llc/Twisted_Builds_Harness_Designer/issues/26)): a schematic with many sheets prints them in rows, as
  large as fits, instead of ever smaller in one row. Untick *with an All Sheets overview page* in the
  export options to leave the page out.
- **Save dialogs remember the folder** ([#23](https://github.com/twisted-builds-llc/Twisted_Builds_Harness_Designer/issues/23)): exporting a PDF or CSV starts in the folder this
  harness was last exported to, and opening or saving a harness starts where you last did.
- **Ctrl+E** exports the build package ([#24](https://github.com/twisted-builds-llc/Twisted_Builds_Harness_Designer/issues/24)).

### Schematic
- **Choose a wire's side of the connector** ([#30](https://github.com/twisted-builds-llc/Twisted_Builds_Harness_Designer/issues/30)): click a wire and drag its end to the lead on
  the other side of the pin, or right-click it > *Side at ...* > Left, Right or Automatic. With
  several wires selected, all of those on that connector change together. For connectors stacked in
  line, whose wires always left from the left. New wires on the same side of two stacked connectors
  now get lanes of their own instead of being drawn on top of each other.

### Wires
- **Ident markers** ([#29](https://github.com/twisted-builds-llc/Twisted_Builds_Harness_Designer/issues/29)): the small colored heat shrink sleeves that spell a wire's circuit
  number. A wire's properties take the digits, *From circuit ID* fills them for one wire or many
  (C012 = 0-1-2), and end B can have its own. They show as colored boxes on the cut list and the
  pinout sheets, and the BOM counts the sleeves. *Most per wire end* in the Harness panel is 3 to
  start with and goes up to 99; Problems lists the ends that have more, and nothing is ever cut
  short. The parts library has an *Ident Markers* tab for your own kits: no part numbers are
  seeded, and the colors are the usual ones for each digit until you change them.

### Parts library
- **Import from DigiKey and Mouser** ([#7](https://github.com/twisted-builds-llc/Twisted_Builds_Harness_Designer/issues/7)): download a search result as CSV on their website, then pick the file
  in *Edit > Parts Library > Import Parts CSV...*. A preview shows each part, its type (housing,
  terminal, seal, cavity plug or boot) and how each column is used; change any of it before
  importing. Lists from other suppliers work once you choose their columns, and the choice is
  remembered. Parts already in the library only get their blank fields filled, never replaced, and
  imported parts are marked approximate until you check them. The program still never goes online.

### Layout
- **Flag notes point at connectors** ([#12](https://github.com/twisted-builds-llc/Twisted_Builds_Harness_Designer/issues/12)): right-click a flag note > *Point at Connectors...*,
  or a connector > *Add Flag Note*, and the note's numbered square gets a line to the connector and
  moves with it, on screen and on paper. With several connectors, each gets a square with the same
  number.
- **Page edges** ([#22](https://github.com/twisted-builds-llc/Twisted_Builds_Harness_Designer/issues/22)): *View > Show Page Edges* draws the printed page around the layout,
  with its frame, title block and Notes box, so the harness can be shaped to fill it. It follows the
  page size and options last chosen in Export Build Package. Off by default.
- **Length text on curved segments** ([#25](https://github.com/twisted-builds-llc/Twisted_Builds_Harness_Designer/issues/25)) moves to the other side of the curve where the
  curve would run through it.

## 0.1.3

> **A note from Twisted Builds LLC:** we are releasing v0.1.3 earlier than planned. Our latest
> wiring harness design work needs features that are in this version, so we are putting it to use
> now, and we would rather share it with everyone than keep it to ourselves. If something does not
> work the way you expect, please
> [open an issue](https://github.com/twisted-builds-llc/Twisted_Builds_Harness_Designer/issues).

### Printing and PDF export
- **The harness description prints** ([#9](https://github.com/twisted-builds-llc/Twisted_Builds_Harness_Designer/issues/9)):
  in full in a *Notes* box beside the title block on the layout sheet, and if you tick *also in
  the title block of every sheet*, on one line in every sheet's title block too (off by default,
  so it prints once). Printouts without the layout sheet (schematic only, the cut list alone)
  put it on the title-block line instead, so it is never left out.
- **Choose what goes in the build package** ([#12](https://github.com/twisted-builds-llc/Twisted_Builds_Harness_Designer/issues/12)).
  Before exporting or printing you pick the page size and what to include; the choices are
  remembered. Untouched, the package prints exactly as before.
  - **Description:** the description in the Notes box (and optionally the title blocks), or leave it off.
  - **Flag notes:** right-click a layout note > *Flag Note* to show it as a numbered square
    where it sits; the printed layout lists the text by number in the Notes box.
  - **Connector and pin notes:** a connector's *Notes* print under its pinout table; notes in
    the pin table's Notes column print in a Notes column of that pinout table and in the cut
    list's Note column and CSV, with the pin they belong to. A note too long for its cell
    reads "see note 1" and prints in full under the table.
  - **Nothing cut short:** long wire names, connector and pin names and circuit text in the cut
    list and pinouts wrap onto a second line (or more) instead of ending in "…". On the printed
    schematic, connector names use the whole box header, and a name, part number, pin label or
    circuit text that is still too long prints in a smaller font instead of being cut short.
  - **Bill of materials:** sheets after the pinouts with the parts, wire, cables, sleeving and
    other items, the same as the BOM tab and its CSV, so a supplier gets everything in one file.
  - **Which sheets:** tick *Layout*, *Schematic*, *Cut list*, *Pinouts* and *Bill of materials*
    separately, e.g. the schematic alone for a customer without the layout or BOM. The title
    blocks count only the sheets printed ("Sheet 1 of 1").
  - **Share-safe copies:** *Hide part numbers*, *Hide manufacturer names* and *Hide lengths*
    leave those out of every sheet, so a customer sees how the harness works but not how to
    build it. *Hide the harness part number* (a box of its own, off in every preset) leaves
    the title block's part number empty. *Add a notice* prints a line such as "CONFIDENTIAL - for review only. © 2026
    Your Company" under each sheet's heading. The company is the harness's new *Copyright
    owner* (Harness panel, saved with the design, so it stays with the shop that designed it)
    or else *Edit > Preferences > Printing > Company name*; the program never fills in a name
    of its own.
  - **Just the sheet on screen:** *File > Export Current Sheet (PDF)...* and *Print Current
    Sheet...* (also on the drawing's right-click menu) print only the layout or the schematic
    sheet you are looking at, with the share-safe choices if you want them.
  - **Presets:** *Full build package*, *Customer review* (the schematic alone, share-safe) and
    *Supplier quote* (layout and BOM) set every choice at once; *Save As...* keeps your own,
    which you can rename or delete.
- **The printed schematic shows every pin and no on-screen buttons.** A connector collapsed or
  scrolled on screen prints with all its pin rows (the items below it move down to make room),
  and the collapse arrow and "− N +" pin-count buttons are no longer printed.
- **Your logo and company text on every sheet.** *Edit > Preferences > Printing* takes a logo
  (PNG or JPEG) and up to 3 lines of text (name, address, "Proprietary...") for the top of
  each title block.
- BOM lengths now use the same number of decimals throughout a column (52.50, not 52.5).

### Schematic
- **New wires no longer stack on one line** ([#14](https://github.com/twisted-builds-llc/Twisted_Builds_Harness_Designer/issues/14)):
  a wire you draw whose vertical run would lie on another wire's is drawn beside it, on the
  side where it crosses no wire if it can. The spacing is in *Edit > Preferences > Space new
  schematic wires apart* (1 grid step; Off draws them as before). Wires already drawn, and
  files made before, do not move.
- **Draw several wires at once** ([#15](https://github.com/twisted-builds-llc/Twisted_Builds_Harness_Designer/issues/15)):
  Ctrl+click several pins, then drag from one of them. Dropped on a pin, the wires go to it
  and the pins below it, top to bottom as drawn (Reverse Rows included), so none cross;
  dropped on a splice or flying lead they all end there; dropped on empty space each gets its
  own flying lead. If there are not enough pins below, the preview turns red and nothing is
  drawn. One undo removes the whole group.
- **Find connectors by name** ([#17](https://github.com/twisted-builds-llc/Twisted_Builds_Harness_Designer/issues/17)).
  *Ctrl+F* now finds connector names as well as pin labels and circuit text, and highlights the
  name on the drawing. It looks through every sheet, starting with the one on screen, and opens
  the sheet a match is on.
- **Go to a connector from the Project panel** ([#18](https://github.com/twisted-builds-llc/Twisted_Builds_Harness_Designer/issues/18)).
  Double-click a connector there to select it and center the schematic on it, on whichever sheet
  it is.

### Layout
- **Single-line view** ([#12](https://github.com/twisted-builds-llc/Twisted_Builds_Harness_Designer/issues/12)):
  *View > Layout Wires > Single Line* draws each bundle as one solid line, as thick as the
  bundle, with its number of wires in the label, so busy layouts stay readable. *Every Wire*
  (a colored stripe per wire) stays the default. The printed layout follows the view.

### Splices and eyelets
- **Connection points** ([#11](https://github.com/twisted-builds-llc/Twisted_Builds_Harness_Designer/issues/11)):
  a splice, flying lead or eyelet has numbered points, like connector pins. Properties lists
  each point with its circuit, where its wire goes and, when that is on another sheet, the
  sheet's name. The schematic tooltip shows the circuits landed there; *View > Show Splice
  Circuits* lists them beside each splice and eyelet, where they cover the least of the
  drawing, on screen and printed (off by default).
- **Splice covering.** Each splice has a *Covering* in Properties: none, heat shrink, tape
  or other, with a part from the parts library (or text as typed) and a length. Heat shrink
  set to *Auto* takes the smallest heat shrink that goes over the wires at the splice and
  grips them when shrunk, from adhesive-lined, standard or either. New splices get the
  covering set under *Edit > Preferences > Splices* (heat shrink, Auto, 1 in to start
  with); splices in existing files stay without one. Coverings count in the bill of
  materials' sleeving, the cut list has a *Splice coverings* table of the pieces to cut,
  and the layout draws a band over each covered splice (solid for heat shrink, hatched for
  tape). The parts library marks heat shrink *Adhesive-lined*; the shipped 3:1 sizes are,
  and 1/8 and 3/16 in 3:1 sizes were added (approximate, like the other shipped sizes).
  - Type a splice's own diameter and length (optional) and the *Problems* panel warns when its
    heat shrink is smaller across or shorter than the splice, or when nothing in the library
    fits. *Auto* takes the splice's diameter into account.
  - Coverings on factory splices (all their wires marked factory) are not counted.
  - The covering's library part is saved in the drawing, so it opens the same on a computer
    whose library does not have it.

### Parts library
- **Metric wire no longer flagged on AWG-rated contacts.** 1.5 mm² in a size 16 Deutsch
  contact (rated 20-16 AWG) used to get a "too large" warning. A terminal can now carry both
  ratings as the datasheet gives them (*Wire from* / *Wire to*: `20 AWG / 0.5 mm²`, also in the
  parts CSV), and a metric wire is checked against the mm² rating. A part rated in one unit
  takes the other at its standard size (1.5 mm² = 16 AWG, 0.75 mm² = 18 AWG, 2.5 mm² =
  14 AWG). The built-in Deutsch contacts carry TE's mm² ratings (still approximate), and your
  existing library's copies get them once where you have not entered a metric rating.
- **Parts that fit several contact sizes** ([#5](https://github.com/twisted-builds-llc/Twisted_Builds_Harness_Designer/issues/5)):
  a terminal, seal or plug can list more than one size (e.g. `12, 16`) and is offered for every
  cavity of those sizes.
- **Wedgelocks, TPAs, CPAs and other accessories** ([#8](https://github.com/twisted-builds-llc/Twisted_Builds_Harness_Designer/issues/8)):
  a housing lists the parts every connector of it needs (e.g. `Wedgelock: W2S; TPA: 1234-567 x2`),
  and the BOM counts them for each connector. Deutsch DT, DTM and DTP housings come with their
  wedgelocks. Like all seed data these are **approximate until checked** against Deutsch's
  catalog; existing libraries get them once.
- **Shared parts libraries** ([#7](https://github.com/twisted-builds-llc/Twisted_Builds_Harness_Designer/issues/7)).
  *Edit > Preferences > Parts Libraries* lists folders that each hold a `library.json`: a
  shared or network drive, a USB stick, or a git repository the team pulls. All of them are
  used together; *Save my edits to* picks the one *Edit > Parts Library* changes (yours by
  default). The others are read-only: their parts are on the new *Other Libraries* tab, where
  *Copy to* brings one over to change it; a filter box finds parts by number, type, maker or
  library, and clicking a column heading sorts by it (also on *Terminals, Seals & Plugs*).
  *File > Reload Parts Libraries* reads them again after
  a teammate's change. Harness files keep a copy of the parts they use, so they still open
  without the shared folder. If a teammate saved the shared library while you had it open, your
  edits are added to theirs (where you both changed the same part, yours is kept). If the
  folder is not there (a drive that is not connected), the program says so and leaves it alone.
- *Edit > Preferences* is now in tabs (General, Printing, Splices, Pre-made Parts, Parts Libraries) so it fits small
  laptop screens.

### Assemblies
- **Save a group of connectors and reuse it** ([#13](https://github.com/twisted-builds-llc/Twisted_Builds_Harness_Designer/issues/13)).
  Select an ECU and its plugs on the schematic and use *Edit > Save Selection as Assembly...*
  (or right-click). The connectors, splices and free ends, their pins and circuit text, the
  wires between them and the parts they use are saved beside your library, or beside the shared
  library your edits go to, so a team shares them too. *Place > Insert Assembly...* puts a copy
  on the current sheet (change it freely; the saved one stays as it is), and *Insert from
  File...* there takes any harness file. A label already in the drawing gets a number
  (`ECU-2`), and parts you don't have come along with the assembly.
- **Pre-made parts: pigtails and patch cords** ([#16](https://github.com/twisted-builds-llc/Twisted_Builds_Harness_Designer/issues/16)).
  *Edit > Save Selection as Pre-made Part...* saves a pigtail (a connector with leads) or a
  patch cord (a wire with contacts) under the part number you order it as, with which ends
  come crimped. Its *Comes with* checklist says what else is in the bag: housing, seals,
  cavity plugs, wedgelock/TPA/CPA and other accessories, boot or backshell (housing and
  seals ticked to start with). Each copy you insert is one *Pre-made* line in the bill of
  materials, and everything not ticked is still counted; a copy's connector Properties show
  the same check boxes, to change what that copy comes with. Its wires leave the cut list for
  a *Supplied (pre-made)* table: a lead with a bare end is trimmed to the length its route
  needs, or to a *Trim to* you type in the wire's Properties (to stagger splices or cut down a
  long lead). The printed table can be left out (*with Supplied (pre-made) wires* beside *Cut
  list* in the export options; on by default). Its pinout heading names the part. What a copy's part fixes (housing, contacts,
  its leads' wire and supplied length) is read-only in Properties until you *Detach from
  pre-made part*. The Problems panel checks supplied wires against their route: too short
  (or a *Trim to* longer than the supplied length) is an error, shown with an error icon; a
  cord crimped at both ends that is over its route by more than 20 % and 6 in is a warning
  (Preferences, *Pre-made Parts*). On the layout, the route of such a wire glows red (error) or
  amber (warning). A placed part with some of its leads deleted is a warning too.

### Works offline
- The program needs no internet connection for anything: copy it from a USB stick onto a shop
  computer with no network and every feature works. Shared libraries and assemblies are plain
  folders; nothing is downloaded, and there are no accounts or update checks.
- **Run from a USB stick.** With a `portable.ini` file or a `portable-data` folder beside the
  program, your settings, parts library, assemblies and recovery files live in `portable-data`
  and travel with the stick. The Windows zip comes with it turned on; the installer and the
  macOS app are unchanged, and the AppImage turns portable with a `portable-data` folder beside
  it. On a read-only stick you get one warning and the computer's usual places are used.
  *Help > About* shows the mode and the data folder.

### Bug fixes
Also fixed, described above: the description that never printed (#9), new wires stacked on one
line (#14) and metric wire flagged on AWG-rated contacts.

- **No more short cut lengths:** a wire whose route passes a branch with no length yet has no
  cut length. The cut list, BOM, PDF, CSV and wire Properties say so, instead of adding up only
  the branches that have one. A typed length override still counts.
- **Lengths take fractions:** `12 1/2`, `12-1/2` or `3/4`, as read off a tape measure. Text that
  is not a length is pointed out under the field.
- **Inch drawings round cut lengths up to the next 1/16 in**, not the next 1 mm, so 6 in stays
  6 in instead of 6.02 in. Saved inch drawings that still have the old 1 mm get 1/16 in when
  opened, so their cut lengths can change slightly. Metric drawings and a rounding you typed
  yourself stay. Set it in *Round cut length up to* (harness Properties).
- *Select All* and *Delete* on one schematic sheet leave the twisted pairs of other sheets alone.
  *Delete* with nothing selected, or cancelled, no longer adds an undo step or clears redo.
- Pasted copies get the next free name (`J1` becomes `J2`, `ECU` becomes `ECU-2`), and Problems
  lists connectors or splices that share a name.
- *Ctrl+Z* undoes a Properties change right away, with the cursor still in the field, and
  *Ctrl+Y* redoes on Linux too.
- Dragging from a splice's lead twice draws two wires; the second drag no longer moves the first
  wire. Neighbouring wires to pins a row lower no longer run on one line.
- New connectors, splices, branch points and inserted assemblies go to a clear place in view,
  not on top of each other or off screen.
- The printed BOM wraps a long *Used at* onto more lines. The splice covering and supplied wire
  tables on the Cut List tab fit their text.
- Saving a pre-made part asks for missing wire lengths before the form is filled in, not after.
- Split View side by side gives the layout room: its side panel hides while everything is placed.
- Smaller: "Not wired" goes away with the connector it was about; an unwired splice no longer
  calls every heat shrink too loose; Enter on a *Wired to* suggestion finishes the cell; the
  Project panel follows the selected connector; Tab reaches *Copyright owner*; Alt keys of
  Properties no longer clash with the Place, File, Edit and Arrange menus.
- **Emptying a wire's *Length override* works.** Clearing the field left the old length in
  place; it now goes back to the calculated length.
- **Enter in a *Length override* nobody typed in changes nothing.** With several wires selected
  whose lengths differ, pressing Enter in the empty "(multiple)" field cleared all of them.

### Compatibility
- No schema change: files saved by 0.1.3 open in 0.1.2, which keeps the new information
  (connection points, flag notes, accessories) when it saves. Older files open as before.
- The export choices, logo, title block text and library folders are kept in your settings,
  not in harness files.

## 0.1.2

### At the bench: cut list, colors, text size, a second screen
- **Tick wires off as you cut them.** The BOM *Cut List* opens in cutting order (a `#`
  column) with a **Cut** check box on every row; the summary line counts what is done. Ticks
  are saved with the harness, and a wire whose length changes after it was ticked is
  flagged so it can be cut again. **Clear Cut Marks** starts over.
- **Wire colors in the BOM.** The Wire and Cut List tables show a swatch of each wire's color
  and stripe. *Edit > Preferences > BOM wire colors* can tint whole rows instead (easy to read
  from across the bench) or turn colors off.
- **BOM text size.** A **Text size** drop-down on the BOM tab (8 to 48 pt); Ctrl+wheel over a
  table, Ctrl+= / Ctrl+- and *View > Zoom In / Out* step through it. A BOM in its own window
  has a size of its own, both also set in Preferences.
- **Print the cut list.** *Print...* and *Export PDF...* on the Cut List tab (and in the File
  menu) print just the cut list and cables, with the title block. *File > Print Build
  Package* (**Ctrl+P**) prints the whole package directly to a printer.
- **Pages in their own windows.** *Window > Schematic / Layout / BOM in Its Own Window* moves
  a page into a separate window with the menus (and its toolbar), e.g. the cut list on a TV
  over the bench. *Window > (page) Window* moves it to another screen, full screen (**F11**)
  or back. Windows reopen where you left them while that screen is connected.
- **Arrange table columns.** Drag a column header left or right in any BOM table, the pin
  table or the parts library tables; right-click a header to move, hide or show columns, or
  *Reset Columns*. Each table remembers its layout. The printed cut list follows the Cut List
  tab's columns; CSV export keeps the usual columns. *Edit > Preferences > Remember table
  column widths I drag* keeps widths too (off by default).

### Circuits, splices and sleeving
- **Highlight the whole circuit.** Selecting a wire, pin, splice or connector lights every
  wire of its circuits through the splices, out to the pins, flying leads and eyelets at the
  ends (each eyelet is its own end, ground eyelets included). In a twisted pair the other
  strand is dimmed.
- **Splice positions.** Each splice inside a bundle is labeled with where it goes, e.g.
  *3 inches from J1* (measured from the connector at the end of the bundle), on screen and on
  the printed layout, so staggered splices are easy to place.
- **One sleeve over several segments.** Select the segments of a branch split by splices and
  Properties sets one sleeving on all of them, sized for the largest bundle. Where segments
  with the same sleeving meet at a splice or a bend, the BOM counts one piece.
- **Non-expanding braid.** A sleeving kind *Braided, non-expanding* (fixed-size braid such as
  nylon multifilament) next to *Braided, expanding*, and a seeded *Non-expanding braid* type in
  nominal sizes 1/8 to 1 in. Enter your sleeving's real inside diameter in the parts library.
- **Extra sleeving layers.** A segment's Properties take more sleeving over its own (heat
  shrink over braid, a chafe sleeve at one end), over the whole segment or a length from
  either end, with a fit check and an optional hand-entered cut length. Counted in the BOM.

### Schematic and connectors
- **Large connectors on several sheets** ([#6](https://github.com/twisted-builds-llc/Twisted_Builds_Harness_Designer/issues/6)):
  a connector can show chosen pins on each sheet (right-click > *Schematic Pins*, or "Pins on
  sheet" in its Properties, e.g. `1-25, 61`). Wires are drawn on the sheet where their pin is.
- **Mixed contact sizes** ([#5](https://github.com/twisted-builds-llc/Twisted_Builds_Harness_Designer/issues/5)):
  housings list the contact size of each cavity, and the pin table offers only terminals,
  seals and plugs of that size.
- **Pins on one side** or in reverse order (right-click a connector > *Schematic Pins*).
- **Wires go around connector boxes** in their own lanes; right-click a wire > *Wire Style*
  for rounded square, 45-degree or straight wires.
- **Twisted pairs through splices** (a CAN bus through S1/S2) are drawn as twisted bundles, and
  pairs leaving the same splices are kept apart with their labels staggered.

### Parts library
- **Part fit warnings where you work:** a library terminal or seal that does not suit its wire
  turns its pin table cell red and puts a red ! on the schematic pin. *Edit > Preferences* can
  turn the checks off.
- **Boot library:** straight, angled and breakout heat shrink boots, picked per connector,
  counted in the BOM and checked against the housing and the bundle.
- **More seed parts:** Aptiv Weather Pack, Metri-Pack 150 and 280, TE Superseal 1.5, Molex
  MX150, M22759/16, /18 and /32 wire, Deutsch shrink boot adapter housings and boots. Like all
  seed data these are approximate: check the manufacturer's drawings. Existing libraries get
  new seed entries once; entries you deleted are not added back.

### Everyday editing
- Click empty canvas to deselect everything; right-click empty canvas > *Add Note* there.
- Panels and toolbars open as you left them (Preferences can always show them).
- The Problems panel lists connectors not placed in the layout; a middle double-click fits the
  drawing to the window.

### Compatibility
- Files saved by 0.1.2 use schema 5 and cannot be opened by 0.1.1 or 0.1.0 (they ask you to
  update). Older files open and upgrade automatically.
- Cut marks are stored in the harness file (`progress.json`), column layouts and window places
  in your settings.
