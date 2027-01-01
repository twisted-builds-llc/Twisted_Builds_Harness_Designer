# Changelog

## 0.1.4 (in progress)

### Built-in connectors
- **ECUs, power boxes, dashes and more, with their pinouts** ([#31](https://github.com/twisted-builds-llc/Twisted_Builds_Harness_Designer/issues/31)): *Place > Connector
  Library...* (**D**) has 209 devices with 476 plugs, from AEM, AiM, Ecumaster, Emtron, FuelTech, Haltech,
  Holley, Link, MaxxECU, MoTeC and others. They are sorted into aftermarket ECUs, aftermarket devices, factory
  ECUs, and factory sensors and devices, then by maker; the list can also show one group or kind only. Click a maker's name to
  open or close it. Most
  factory ECUs have only the pins that plug-and-play adapters use. Search or pick one, see its pins, pin layout and a link to the
  maker's document, tick the plugs you need, and they are added side by side with every pin named.
  **The pinouts are not verified**: check them against the maker's latest before wiring. The library
  started from [Loomwerks](https://github.com/th3cavalry/loomwerks) by th3cavalry, and most of the rest comes
  from pinouts by Kęstutis Česnavičius, with thanks. Everyone who helped is in [CONTRIBUTORS.md](CONTRIBUTORS.md).
- **Your own devices** ([#31](https://github.com/twisted-builds-llc/Twisted_Builds_Harness_Designer/issues/31)): select connectors you have drawn and use *Edit > Add Selection to
  Connector Library...* (or right-click). They join the same list, ready for the next harness. *Save to File...* and
  *Import...* in the dialog pass devices on as files, and a shared library folder shares them with a team.
  One of yours with the same maker and name as a built-in device takes its place, e.g. to correct a pinout.
- **Unused pins say N/C** (no connect) in the built-in devices instead of being blank. Ten pins of two devices whose
  maker does not say what they do have *Not documented*: check those. N/C never becomes a wire's name, and an
  unlocked N/C pin takes the circuit of what you wire it to.
- **Correct a device you saved**: add it to a sheet, change its pins, picture or anything else, and use *Add
  Selection to Connector Library...* again. Under *Save as*, pick *Update* and that device: the form is filled in and says
  which plugs are replaced; the others stay. It always starts as *A new device*, so none is replaced by mistake. Its name can be corrected too.
  Pictures go along, also those of a housing in the parts library.
- **Submit a connector**: send in a device you drew, to ship with a later version, with the
  [Submit a connector](https://github.com/twisted-builds-llc/Twisted_Builds_Harness_Designer/issues/new?template=submit-a-connector.yml) form on GitHub. The program itself sends nothing.
- **Locked pinouts** ([#31](https://github.com/twisted-builds-llc/Twisted_Builds_Harness_Designer/issues/31)): these connectors come locked, so their pin names, circuits and pin
  count are not changed by mistake. *Unlock pinout* in Properties, or in the right-click menu, lets you
  rename an auxiliary output for what it drives. Any connector can be locked. Wires, terminals,
  seals and notes can be changed either way.

### Pinouts tab
- **Pinouts on screen** ([#41](https://github.com/twisted-builds-llc/Twisted_Builds_Harness_Designer/issues/41)): a *Pinouts* tab between Layout and BOM. Pick a connector
  or splice to see its picture, part and every pin with its circuit, wire, color, terminal and where it
  goes, as the pinout sheets print them. It follows the schematic as you edit; pins with nothing wired
  are gray, with N/A. Double-click a row to go to that wire on the schematic. Like the other pages it
  can go in a window of its own.
- **Add a photo of a connector** ([#41](https://github.com/twisted-builds-llc/Twisted_Builds_Harness_Designer/issues/41)): *Add Picture* on the Pinouts tab, or right-click the
  connector on the schematic > *Connector Picture*, takes a file or a pasted picture. One is enough:
  it shows on the tab, in Properties and on the printed Connector Views sheet, for every connector with
  that part number. No part number or library entry is needed. It is saved in the harness file, so
  whoever opens the file sees it.

### Sharing harness files
- **The file's parts are used**: a .tbh file carries the library parts its harness uses, and those now
  go before the parts in your own library. Before, a part with the same number in the reader's library was
  used instead, which could change diameters, sleeving, warnings and the BOM. *Auto* heat shrink and
  ident markers also take the file's parts first. If you correct a part in your library, the harness you
  have open gets it.
- **Parts in This Harness** (Edit menu): when parts of an opened file differ from yours, a bar says how
  many, with *Review...*. It shows both side by side. For each part, use the file's here only, use yours
  in this harness, keep both (the file's is saved to your library as `DT04-2P (1)`, then `(2)`...), or
  overwrite yours. Parts you don't have can be added, one by one or all at once.
- **Save Copy for Sharing** (File menu): saves a separate file and leaves your own as it is. Choose
  whether it has prices (off every time), notes, the author and revision history, crimp tools and
  pictures. A normal save never has prices.

### Parts library
- **The library stays open while you work** ([#44](https://github.com/twisted-builds-llc/Twisted_Builds_Harness_Designer/issues/44)): *Edit > Parts Library* is now a panel, a tab
  beside Project, instead of a window you have to close first. Its title bar's button, or dragging it out,
  puts it in a window of its own, also on another screen; the program remembers where it was. *Save* keeps
  your changes and new parts can be used in the harness right away. *Revert* goes back to the library as
  last saved. Closing with changes that are not saved asks first.

- **Splices** ([#47](https://github.com/twisted-builds-llc/Twisted_Builds_Harness_Designer/issues/47)): the parts library has a *Splices* tab for butt and parallel
  splices, with their wire range, size and crimper. Pick one in a splice's Properties, and the program checks
  its wires: a butt splice takes them end by end, a parallel one all together. Wires that do not fit give a red
  ! on the schematic and an entry in Problems; tick *Built up with spare wire* where you add strands to fill
  the barrel. The heat shrink over it uses the splice's size from the library. Splices also come in with the
  parts CSV and supplier CSV imports, and their crimpers are in the tooling list. None are built in: enter the
  ones you use from their datasheets.

### Changed
- **A bought cable is one line in the cut list** ([#34](https://github.com/twisted-builds-llc/Twisted_Builds_Harness_Designer/issues/34)): a twisted pair or other cable bought
  by length is cut in one piece, so it has one line and one check box instead of one for each wire. The piece
  is as long as its longest wire, and the note says which wires to trim shorter. **The BOM now orders that
  length too**; before, it was the part of the route the wires share, which could be too short. A cable you
  twist yourself still has a line for each wire.
- **New harnesses start with no waste allowance**: the wire and sleeving waste factors are 0 % instead of 5 %, so the
  BOM and the cost show what the harness uses. **Order a little extra, or set your own percentage**: with nothing
  selected, Properties > *BOM and bundles*. Harnesses made before keep theirs. At 0 % the BOM tab leaves out the
  *With waste* column. Cut lengths are not affected.

### Fixes from testing
- **Cables of other sheets** ([#43](https://github.com/twisted-builds-llc/Twisted_Builds_Harness_Designer/issues/43)): a twisted or shielded cable left an invisible box on
  every other schematic sheet. It could be selected and deleted there unseen, and made *Zoom to Fit* and
  the printed sheet smaller.
- **Library columns can be dragged** ([#42](https://github.com/twisted-builds-llc/Twisted_Builds_Harness_Designer/issues/42)): the Description column in the parts library
  and the Prices tab, and the Type column of the sleeving, could not be resized.
- **Length override** ([#34](https://github.com/twisted-builds-llc/Twisted_Builds_Harness_Designer/issues/34)): it no longer shows the calculation it replaces beside it
  (hold the mouse over it to see that). Leads of a pre-made part take one too, for that copy alone. Typed
  on the only wire of a layout segment without a length, it fills that in as well.
- **Length override for a whole cable** ([#34](https://github.com/twisted-builds-llc/Twisted_Builds_Harness_Designer/issues/34)): the Properties of a twisted pair or other
  cable take one, for all its wires and its shield at once. A bought cable is then ordered at exactly that length,
  without the automatic waste allowance.
- **Cable names stay unique** ([#46](https://github.com/twisted-builds-llc/Twisted_Builds_Harness_Designer/issues/46)): a cable pasted or inserted with an assembly gets
  the next free name (`TP-1` becomes `TP-2`).
- **Pre-made leads no longer come up short by their end allowances** ([#34](https://github.com/twisted-builds-llc/Twisted_Builds_Harness_Designer/issues/34)): an end that comes with its
  contact crimped on needs no more wire for stripping, so a 36 in lead reaches along 36 in.
- **Notes stay in their cell** ([#12](https://github.com/twisted-builds-llc/Twisted_Builds_Harness_Designer/issues/12)): in the printed cut list and pinouts a note wraps,
  and only one of more than three lines moves below the table.

### Printing and PDF export
- **Shorter pinouts** ([#45](https://github.com/twisted-builds-llc/Twisted_Builds_Harness_Designer/issues/45)): the printed pinout of a connector now leaves out its empty pins and
  says so below the table (*Showing 60 of 480 pins. The rest are empty.*). A pin prints if it has a wire, a
  cavity plug or a note. **Harnesses made before print shorter pinouts too.** *Pins in print* in the
  connector's Properties prints all pins again, or a list of them (`1-25, 61`). The Pinouts tab still shows
  every pin.
- **BOM balloons** ([#12](https://github.com/twisted-builds-llc/Twisted_Builds_Harness_Designer/issues/12)): tick *with item balloons* beside *Bill of materials* in the
  export options and the printed BOM gets an *Item* column, with the same numbers in balloons at the
  connectors, splices and their coverings, ring terminals, labels, ties, sleeving, cables and
  pre-made parts on the layout sheet. One number is a circle; where several items are at one place,
  such as a connector with its terminals, seals, plugs, boot and wedgelock, one box with rounded corners
  lists them all (`2, 3, 5, 6, 8`). Balloons place themselves clear of the drawing and of each
  other. Off by default.
- **Revision history** ([#21](https://github.com/twisted-builds-llc/Twisted_Builds_Harness_Designer/issues/21)): *History...* beside Revision in the Harness panel lists each
  revision with its description, approval and date, and can set the title block's revision to the
  latest. It prints as the last sheet of the build package when there is one.
- **Connector views** ([#28](https://github.com/twisted-builds-llc/Twisted_Builds_Harness_Designer/issues/28)): give a housing in the parts library a picture (PNG, JPEG or
  SVG; *Choose...* or *Paste* a datasheet screenshot), and the build package prints the pictures of
  the connectors used, tiled, after the pinouts. Pictures are kept in the library and in the harness
  files that use them, at most 512 KB each. *Print scale* in the parts library (25% to 400%) makes a
  picture print larger or smaller, and a connector's Properties show its picture.
- **Suggested tooling** ([#27](https://github.com/twisted-builds-llc/Twisted_Builds_Harness_Designer/issues/27)): terminals, seals and plugs in the parts library take a crimper,
  locator, extraction and insertion tool (also as CSV import columns). The build package lists the
  tools for the terminals used, and so does the BOM's *Tools* tab. No tools are seeded: fill in the ones your shop uses.
- **All Sheets page fills the page** ([#26](https://github.com/twisted-builds-llc/Twisted_Builds_Harness_Designer/issues/26)): a schematic with many sheets prints them in rows, as
  large as fits, instead of ever smaller in one row. Untick *with an All Sheets overview page* in the
  export options to leave the page out.
- **Save dialogs remember the folder** ([#23](https://github.com/twisted-builds-llc/Twisted_Builds_Harness_Designer/issues/23)): exporting a PDF or CSV starts in the folder this
  harness was last exported to, and opening or saving a harness starts where you last did.
- **Ctrl+E** exports the build package ([#24](https://github.com/twisted-builds-llc/Twisted_Builds_Harness_Designer/issues/24)).

- **Contacts and seals in the pinouts** ([#39](https://github.com/twisted-builds-llc/Twisted_Builds_Harness_Designer/issues/39)): a connector's pinout table has a *Terminal*
  and a *Seal* column when its pins name any, so mixed contact sizes can be told apart. Contacts that
  come with the connector, or already crimped in a pre-made part, say so. Copies with part numbers
  hidden leave the columns out.
- **"Used at" by connector** ([#40](https://github.com/twisted-builds-llc/Twisted_Builds_Harness_Designer/issues/40)): the BOM lists the cavities a part goes in as
  `Panametrics : 1-12; Lamp : 2, 4` instead of one entry per pin, in the program, in print and in the CSV.
- **Flag note text moves out of the way** ([#12](https://github.com/twisted-builds-llc/Twisted_Builds_Harness_Designer/issues/12)): it goes to the left of the square where the
  line to what the note points at would run through it.

### Schematic
- **Choose a wire's side of the connector** ([#30](https://github.com/twisted-builds-llc/Twisted_Builds_Harness_Designer/issues/30)): click a wire and drag its end to the lead on
  the other side of the pin, or right-click it > *Side at ...* > Left, Right or Automatic. With
  several wires selected, all of those on that connector change together. For connectors stacked in
  line, whose wires always left from the left. New wires on the same side of two stacked connectors
  now get lanes of their own instead of being drawn on top of each other.
- **Coax and shielded single wires** ([#34](https://github.com/twisted-builds-llc/Twisted_Builds_Harness_Designer/issues/34)): right-click a wire > *Make Coax Cable* or
  *Shield This Wire*. The jacket is drawn around the wire, and the shield has two ends of its own:
  they land on the connector's shell by themselves where it has one, and otherwise go to any pin,
  splice or eyelet, or stay bare. *Place > Add RF Connector* adds an SMA, BNC or similar with a center
  contact and a shell; right-click any pin > *Pin ... Contact* to say it is the shell, or that its
  contact comes with the connector and is not ordered on its own. The parts library has a *Coax* tab
  (common RG types with approximate sizes: check your cable's datasheet) and housings take an
  impedance and the coax they are made for. The BOM buys coax by the length cut, the cut list has one
  line for it, and Problems lists a shield that goes nowhere, 75 Ω cable on a 50 Ω connector, or a
  connector made for another coax. **Harness files saved by 0.1.4 do not open in 0.1.3**, which would
  otherwise order the wrong parts for them.
- **Several lines in one contact** ([#34](https://github.com/twisted-builds-llc/Twisted_Builds_Harness_Designer/issues/34)): for a coax contact in one cavity (center and shield), or one that
  carries eight lines and a shield. Right-click a pin > *Lines in This Contact*, or list the lines of
  the terminal in the parts library and pick it for the pin. The cavity then has a row per line, in one
  color: "5 Center", "5 Shield". Each has its own wire and circuit, and a cable's shield lands on its
  contact's shield by itself. The BOM orders one contact and one seal for the cavity. As many lines as
  the contact has.
- **A coax can be saved as a pre-made part**: the length typed on it counts for its shield too. Placing
  a pre-made part with a cable in it no longer orders the cable by length as well.
- **Twisted cables no longer kink** ([#38](https://github.com/twisted-builds-llc/Twisted_Builds_Harness_Designer/issues/38)) where their two ends are almost level.

### Wires
- **Ident markers** ([#29](https://github.com/twisted-builds-llc/Twisted_Builds_Harness_Designer/issues/29)): the small colored heat shrink sleeves that spell a wire's circuit
  number. A wire's properties take the digits, *From circuit ID* fills them for one wire or many
  (C012 = 0-1-2), and end B can have its own. They show as colored boxes on the cut list and the
  pinout sheets, and the BOM counts the sleeves. *Edit > Preferences* sets the most markers per wire
  end, 3 to start with and up to 99; Problems lists the ends that have more, and nothing is ever cut
  short. A file made with a higher number opens and shows every marker on a computer set to fewer. The parts library has an *Ident Markers* tab for your own kits: ten
  ProWire part numbers are in it, marked approximate because they have not been checked, and your own
  markers are used before them. The colors are the usual ones for each digit until you change them.

### Units
- **Convert a harness to other units** ([#32](https://github.com/twisted-builds-llc/Twisted_Builds_Harness_Designer/issues/32)): *Edit > Convert Units* shows every length in
  inches, millimeters or centimeters, and a file that opens in other units than your preference
  offers it. The rounding of cut lengths changes to a matching step (1/8 in to 3 mm). Text you typed
  in notes stays as it is.
- **Cut list in the units you need** ([#32](https://github.com/twisted-builds-llc/Twisted_Builds_Harness_Designer/issues/32)): *Lengths in* on the Cut List tab, and in the
  export and print dialogs, gives a millimeter cut list for a wire cutting machine from a harness
  designed in inches. The harness itself does not change.

### Parts library
- **Import from DigiKey and Mouser** ([#7](https://github.com/twisted-builds-llc/Twisted_Builds_Harness_Designer/issues/7)): download a search result as CSV on their website, then pick the file
  in *Edit > Parts Library > Import Parts CSV...*. A preview shows each part, its type (housing,
  terminal, seal, cavity plug or boot) and how each column is used; change any of it before
  importing. Lists from other suppliers work once you choose their columns, and the choice is
  remembered. Parts already in the library only get their blank fields filled, never replaced, and
  imported parts are marked approximate until you check them. Prices in the file come along; the
  supplier's own order numbers are left out. The program still never goes online.
- **Prices** ([#7](https://github.com/twisted-builds-llc/Twisted_Builds_Harness_Designer/issues/7)): the parts library has a *Prices* tab with a blank for every part, wire
  gauge and sleeving size, filled by hand or by an import. Wire and sleeving are priced per foot (or
  per meter). Prices stay in your parts library and never go into a harness file.

### BOM
- **Cost to build** ([#7](https://github.com/twisted-builds-llc/Twisted_Builds_Harness_Designer/issues/7)): the new *Cost* tab prices every line of the BOM and adds it up. Type a price
  right there, export it as CSV, or tick *Cost sheet (prices)* in the export options to print it.
  Lines without a price or a length are counted and named, never taken as free. For labor, add an
  item in hours on *Other Items*. The cost sheet is off by default, in every preset, and whenever
  part numbers or lengths are hidden.
- **Find what needs attention** ([#33](https://github.com/twisted-builds-llc/Twisted_Builds_Harness_Designer/issues/33)): tabs with incomplete lines carry a warning mark, and *Show*
  beside "lines need attention" goes to each in turn and says what is missing.
- **Descriptions from the parts library** ([#37](https://github.com/twisted-builds-llc/Twisted_Builds_Harness_Designer/issues/37)) show in the BOM for connectors, terminals, seals and
  plugs that have none of their own.

### Layout
- **Drag names out of the way**: drag a connector's, splice's or wire end's name, with the distance
  under it (*3 inches from J1*), to where it reads best. It stays there when its part is moved, prints
  there, and is saved with the harness. Drag the symbol to move the part itself. Right-click >
  *Reset Label Position* puts the name back.
- **Your own connector pictures in the layout** ([#35](https://github.com/twisted-builds-llc/Twisted_Builds_Harness_Designer/issues/35)): give a housing in the parts library a
  *Layout picture* (PNG, JPEG or SVG), its size, and the side its wires leave from. The layout and
  its print show it in place of the plug symbol, turned so the wires come out toward the harness.
- **Flag notes point at things** ([#12](https://github.com/twisted-builds-llc/Twisted_Builds_Harness_Designer/issues/12)): right-click a flag note > *Point At...*,
  or an item on the layout > *Add Flag Note*, and the note's numbered square gets a line to it and
  moves with it, on screen and on paper. It can point at connectors, splices, eyelets and other wire
  ends, branch points, segments, labels and ties. With several, each gets a square with the same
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
