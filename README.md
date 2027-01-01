# Twisted Builds Harness Designer

<img width="2559" height="1397" alt="Schematic" src="https://github.com/user-attachments/assets/f354d544-e4c4-4515-aaaf-3e0b3e7c9ec8" />

<img width="2560" height="1397" alt="Layout" src="https://github.com/user-attachments/assets/648d03e0-40a8-490d-9cf6-9f4af6faed8a" />

Free, open-source (GPLv3-or-later) wiring harness design software for Linux, Windows and macOS.
Design connectors and circuits in a schematic, route them in a physical layout, and get wire
lengths, bundle diameters and a bill of materials.

**Privacy:** this application makes no network connections. No cloud, no accounts, no telemetry,
no update checks. Your designs never leave your computer.

Status: v0.1.3 released. See [docs/PROJECT_PLAN.md](docs/PROJECT_PLAN.md) for scope and
roadmap, and [CHANGELOG.md](CHANGELOG.md) for what changed in each version.

## What's new in 0.1.4 (in progress)

- **Built-in connectors**: ECUs, power boxes and dashes with the maker's pinout filled in (check it before wiring), and your own.
- **Pinouts tab**: every connector's pins, wires and picture on screen, following the schematic.
- **BOM balloons** on the printed layout, numbered as the BOM's *Item* column.
- **Flag notes point at connectors** with a line, and move with them.
- **Revision history**, **connector views** and **suggested tooling** sheets in the build package.
- **Page edges** around the layout, so the harness can be shaped to fill the printed page.
- Exports remember their folder per harness, and **Ctrl+E** exports the build package.

Details are in the [changelog](CHANGELOG.md).

## What's new in 0.1.3

> **A note from Twisted Builds LLC:** we are releasing v0.1.3 earlier than planned. Our latest
> wiring harness design work needs features that are in this version, so we are putting it to use
> now, and we would rather share it with everyone than keep it to ourselves. If something does not
> work the way you expect, please
> [open an issue](https://github.com/twisted-builds-llc/Twisted_Builds_Harness_Designer/issues).

### New features

**Printing and PDF**
- **Choose what prints** ([#12](https://github.com/twisted-builds-llc/Twisted_Builds_Harness_Designer/issues/12)): layout, schematic, cut list, pinouts and bill of materials
  sheets, each with its own check box, plus the page size. Choices are remembered.
- **Presets:** *Full build package*, *Customer review*, *Supplier quote*, or save your own.
- **Share-safe copies:** hide part numbers, manufacturer names, lengths or the harness part
  number, and add a confidentiality notice with the design's copyright owner.
- **Export or print just the sheet on screen.**
- **Flag notes:** numbered squares on the layout, with their text listed in a printed Notes box.
- **Connector and pin notes** print with the pinouts and cut list.
- **Your logo and company text** in every title block (*Edit > Preferences > Printing*).

**Schematic**
- **Draw several wires at once** ([#15](https://github.com/twisted-builds-llc/Twisted_Builds_Harness_Designer/issues/15)): Ctrl+click pins, then drag them together.
- **Find connectors by name** ([#17](https://github.com/twisted-builds-llc/Twisted_Builds_Harness_Designer/issues/17)): *Ctrl+F* searches names, pins and circuits on every sheet.
- **Jump to a connector** ([#18](https://github.com/twisted-builds-llc/Twisted_Builds_Harness_Designer/issues/18)): double-click it in the *Project* panel.

**Layout**
- **Single-line view** ([#12](https://github.com/twisted-builds-llc/Twisted_Builds_Harness_Designer/issues/12)): each bundle as one line with its wire count, on screen and printed.

**Splices and eyelets**
- **Connection points** ([#11](https://github.com/twisted-builds-llc/Twisted_Builds_Harness_Designer/issues/11)): numbered points on splices, flying leads and eyelets, with the
  circuit on each and where it goes, including to other sheets. *View > Show Splice Circuits*
  lists them on the drawing.
- **Splice coverings:** heat shrink (sized automatically if you like), tape or other, counted in
  the BOM and cut list and drawn on the layout, with a warning when heat shrink is too small.

**Assemblies and pre-made parts**
- **Assemblies** ([#13](https://github.com/twisted-builds-llc/Twisted_Builds_Harness_Designer/issues/13)): save a group of connectors, such as an ECU and its plugs, and insert
  copies of it in any drawing.
- **Pigtails and patch cords** ([#16](https://github.com/twisted-builds-llc/Twisted_Builds_Harness_Designer/issues/16)): save them under the part number you order. Each one is a
  single BOM line, its wires are listed as supplied instead of cut, and leads that are too short
  for their route are flagged.

**Parts library**
- **Shared libraries** ([#7](https://github.com/twisted-builds-llc/Twisted_Builds_Harness_Designer/issues/7)): use folders on a shared drive, USB stick or git checkout together
  with your own library.
- **Accessories** ([#8](https://github.com/twisted-builds-llc/Twisted_Builds_Harness_Designer/issues/8)): wedgelocks, TPAs, CPAs and the like, counted in the BOM for each connector.
  Deutsch DT, DTM and DTP wedgelocks are included (approximate until you check them).
- **Parts that fit several contact sizes** ([#5](https://github.com/twisted-builds-llc/Twisted_Builds_Harness_Designer/issues/5)).
- **More heat shrink:** adhesive-lined is marked, and small 3:1 sizes were added.

**Offline and portable**
- **Run from a USB stick:** the Windows zip keeps your settings, parts library and assemblies
  beside the program. The Linux AppImage does too with a `portable-data` folder next to it.
- Everything works with no internet connection.

### Changes

- **Inch drawings round cut lengths up to the next 1/16 in** instead of the next 1 mm, so 6 in
  stays 6 in. Existing inch drawings that still use the old default switch when opened, so **some
  cut lengths can change slightly**. Metric drawings and rounding you set yourself do not change.
- **Lengths take fractions**, such as `12 1/2` or `3/4`.
- BOM lengths use the same number of decimals throughout a column.
- New and pasted items go to a clear spot and get the next free name, and *Problems* lists
  connectors or splices that share a name.
- Split View gives the layout more room, and *Preferences* is arranged in tabs.

### Bug fixes

- **Cut lengths that came out too short:** a wire routed through a branch with no length yet now
  shows no cut length, instead of the total of the other branches.
- The harness description never printed ([#9](https://github.com/twisted-builds-llc/Twisted_Builds_Harness_Designer/issues/9)).
- New schematic wires were drawn on top of each other ([#14](https://github.com/twisted-builds-llc/Twisted_Builds_Harness_Designer/issues/14)).
- Metric wire was flagged as too large for AWG-rated contacts, such as 1.5 mm² in a size 16
  Deutsch contact.
- Long names and circuit text were cut short on printed sheets, and collapsed connectors printed
  without all their pins.
- *Select All* and *Delete* on one sheet removed twisted pairs on other sheets.
- *Delete* with nothing selected added an undo step and cleared redo.
- Clearing a wire's *Length override* did not go back to the calculated length, and pressing Enter
  in the field with several wires selected cleared all of theirs.
- *Ctrl+Z* did not undo a Properties change while the cursor was still in the field, and *Ctrl+Y*
  did not redo on Linux.
- Dragging from a splice's lead a second time moved the first wire instead of drawing another.
- Smaller fixes to keyboard shortcuts, table sizing, the *Problems* list and pre-made part saving.

Full details: [CHANGELOG.md](CHANGELOG.md). Files saved by 0.1.3 still open in 0.1.2, and older
files open as before.

## What's new in 0.1.2

- **At the bench:** tick wires off on the cut list as you cut them, wire color swatches (or
  tinted rows) in the BOM, a BOM text size drop-down, and the cut list on its own as a PDF or
  straight to a printer.
- **A second screen:** *Window > Schematic / Layout / BOM in Its Own Window* puts a page in a
  window of its own, e.g. the cut list full screen on a TV over the bench.
- **Arrange table columns:** drag column headers to reorder them, right-click to hide, show
  or reset; every table remembers its layout, and the printed cut list follows yours.
- **Whole circuits highlighted:** selecting a wire, pin, splice or connector lights the
  whole circuit through every splice.
- **Splice positions** in the layout (*3 inches from J1*), **one sleeve over several
  segments** (one BOM piece through splices and bends), **non-expanding braid** and **extra
  sleeving layers**.
- **Large connectors on several sheets** (chosen pins per sheet), **mixed contact sizes**,
  pins on one side, wires routed around connector boxes, twisted pairs through splices.
- **Parts library:** fit warnings in the pin table and on the schematic, a boot library, and
  more seed parts (Weather Pack, Metri-Pack, Superseal, MX150, Tefzel wire, Deutsch boots).

Full list: [CHANGELOG.md](CHANGELOG.md). Files saved by 0.1.2 cannot be opened by 0.1.1 or
0.1.0; older files open and upgrade automatically.

## What's new in 0.1.1

- **Twisted and shielded cables:** group wires into a twisted pair (or any number of
  conductors), add a shield wire, and mark the cable as built or bought. The schematic draws
  the conductors twisting around each other; cut lengths include twist take-up, and bought
  cables get their own BOM line.
- **Connector, terminal, seal and plug library** with seed parts (Deutsch DT/DTM/DTP,
  TE AMPSEAL, Molex CMC), CSV import, part pickers in the connector panel and fit warnings.
- **Add-on harnesses:** mark factory wires and connectors (left out of the BOM), cut a
  factory wire where you splice in, and see the factory harness faded in the layout.
- **Layout labels, zip ties, strain relief and backshells**, counted in the BOM.
- **Circuit IDs**, wiring a pin by typing where it goes, pin table bulk edit and a
  cavity plug column.
- **Schematic outlines** around assemblies, **ground / chassis / power symbols**, easier
  wire end grabbing.
- **Pan and touch options:** right drag or Space + drag to pan, wheel panning, pinch zoom,
  touchscreens.

Full list and bug fixes: [v0.1.1 release notes](https://github.com/twisted-builds-llc/Twisted_Builds_Harness_Designer/releases/tag/v0.1.1).
Files saved by 0.1.1 cannot be opened by 0.1.0; older files open and upgrade automatically.

## Download and install

Get the latest version from the
[Releases page](https://github.com/twisted-builds-llc/Twisted_Builds_Harness_Designer/releases).
The installers are **not code-signed** yet, so Windows and macOS warn the first time you open
them. That is expected; the steps below get past it.

- **Windows 10/11 (64-bit):** run `TwistedHarnessDesigner-<version>-setup.exe`. If Windows
  shows "Windows protected your PC", click **More info**, then **Run anyway**. The installer
  asks whether to install for you only (no admin rights needed) or for all users, and can
  make `.tbh` files open in the app. The `-windows-x64.zip` is a portable copy: unzip it
  and run `bin\twisted-harness-designer.exe`; its settings and parts library stay in the
  unzipped folder.
- **macOS 12 or newer (Apple Silicon and Intel):** open the `.dmg` and drag
  **Twisted Harness Designer** to **Applications**. The first time, macOS says it cannot
  check the app for malicious software. On macOS 15 and newer, open **System Settings >
  Privacy & Security**, scroll down and click **Open Anyway**. On macOS 12-14, right-click
  the app, choose **Open**, then **Open** again.
- **Linux (64-bit, glibc 2.28 or newer: Ubuntu 20.04+, Debian 10+, Fedora 29+,
  RHEL/Rocky/Alma 8+, Mint 20+):** download the `.AppImage`, make it executable
  (`chmod +x TwistedHarnessDesigner-*.AppImage`, or Properties > Permissions in your file
  manager) and run it. If it complains about FUSE, run it with `--appimage-extract-and-run`,
  or install FUSE 2 (`sudo apt install libfuse2`, called `libfuse2t64` on Ubuntu 24.04).

## Using the schematic editor

| Action | How |
|---|---|
| Add a connector / splice | **C** / **S** (or the toolbar) |
| Add an ECU, power box or dash with its pinout | **D** (or the toolbar) |
| Change pin count | `−` / `+` in the connector header, or click the number and type (1-999) |
| Fill pin labels in bulk | Properties > **Pin labels...** (e.g. `A1-A8, B1-B8, C1-C12`) |
| Edit a pin label or circuit | Double-click it; **Enter** moves down, **Tab** moves across |
| Add a flying lead / eyelet | **F** / **E** (or the toolbar), then drag from its lead to a pin; set ring terminal, bare end, label and terminal P/N in Properties |
| Add a ground | **G** (**Place > Add Ground**) adds a GND eyelet; splices and free ends can show a ground, chassis ground or power symbol (Properties) |
| Outline an assembly | Select items, press **O** (**Place > Add Outline**) and type a title; drag its edge to move it with everything inside, drag the corner handle to resize |
| Draw a wire | Drag from a pin row to another pin or a splice; drop on empty space for a flying lead |
| Move a wire end | Select the wire, then drag its end to another pin, splice, flying lead or eyelet (or empty space for a new flying lead) |
| Wire from a splice | Wire tool (**W**), then drag from the splice |
| Move items | Drag a connector by its header |
| Wire a pin by name | Connector Properties > pin table **Wired to** column, or right-click a pin > **Connect Pin To...** (e.g. `ECU : 12`, a splice or flying lead; commas for several) |
| Edit many pins at once | Select several cells in the pin table, then type, **Delete**, or **Ctrl+C** / **Ctrl+V** |
| Circuit IDs | Every wire gets one (C001, C002, ...); edit it in Properties. Duplicates show in **Problems** |
| Color, stripe, gauge | Properties panel; select several wires to change them together |
| Twisted / shielded cable | Select 2+ wires, right-click > **Make Twisted / Shielded Cable**; set twist, **Add Shield Wire**, built or bought in Properties |
| Factory wiring (add-on harness) | Tick **Factory wire** / **Factory connector** in Properties: drawn dashed, left out of the BOM and build sheets |
| Cut a wire to splice in | Right-click the wire > **Cut Wire Here** (asks where along the route); right-click a cut end > **Replace Cut with Splice** |
| Large connectors | Collapse with the header arrow, or set **Visible rows** to make the box scroll |
| Rename | **F2** or double-click a title |
| Find a connector, pin or circuit | **Ctrl+F**, type, **Enter** for the next match (other sheets included) |
| Go to a connector | Double-click it under **Connectors** in the **Project** panel |
| Pan / zoom | Middle-drag (or right-drag / **Space**+drag, set in Preferences) / mouse wheel or pinch (**Ctrl+wheel** over a scrolling connector; Preferences can make the wheel pan and **Ctrl+wheel** zoom), **Ctrl+0** or a middle double-click fits |
| Copy, paste, duplicate, delete | **Ctrl+C**, **Ctrl+V**, **Ctrl+D**, **Delete** |
| Align / distribute | **Arrange** menu |

## Using the layout editor and wire lengths

| Action | How |
|---|---|
| Put an item in the layout | **Layout** tab > double-click it in "Not in the layout yet" |
| Add a branch point | **B** |
| Draw a branch (segment) | Segment tool (**W**), drag from one point to another, or to empty space for a new branch point, then type its length |
| Change a branch length | Double-click the segment, or edit it in Properties |
| Allowances, service loop, rounding | Select nothing; edit the harness settings in Properties |
| See a wire's cut length | Select the wire: Properties and the status bar show the length and how it was calculated |
| Fix unrouted wires | **Problems** panel lists them; click one to select it |
| Place a splice or cut in the loom | Drag it onto a segment or branch point, or type its stub length; **Position Along Bundle...** moves it along the run |
| Labels and zip ties | Right-click a segment > **Add Label Here** / **Add Zip Tie Here** (or **Add Zip Tie at Branch** on a branch point); drag along the segment; set text, part number and a cover sleeve in Properties |
| Factory harness | Factory-only parts are faded; **View > Show Factory Harness** hides them. Cut points show their distance from the nearest factory connector |

Branch lengths are what you type, not what you draw: the drawing does not need to be to scale.

## Highlighting, bundle diameters and sleeving

| Action | How |
|---|---|
| See everything connected to something | Select a connector, pin, wire, splice, branch point or segment: related items in both editors stay bright and the rest dims. **Esc** or clicking empty space clears it. Toggle with **View > Highlight Related Items** |
| Highlight a single pin | Click its row in the connector box |
| See how the layout fills the page | **View > Show Page Edges** draws the printed page around the layout (the page size last chosen in **Export Build Package**) |
| Bundle diameter | In each layout segment's tooltip and properties; **View > Show Bundle Diameters** also shows it on the segment (`~` means some wire sizes are estimated) |
| Pick sleeving | Select a segment: choose a sleeving type and size, or use the recommended size |
| Wire types and sleeving sizes | **Edit > Parts Library** |

## Connector parts library

**Edit > Parts Library** opens beside the Project panel (or in a window of its own) and stays open
while you work; **Save** keeps your changes. It has **Connectors**, **Terminals, Seals & Plugs** and **Splices** tabs, among others. Add, edit,
duplicate or remove parts, or **Import Parts CSV...** (**Save CSV Template...** gives the
columns; files are read locally). The same button reads a search result you downloaded as CSV
from DigiKey or Mouser, or another supplier's list: check the columns and part types in the
preview, then import. Those parts are marked approximate until you check and edit them. In a connector's Properties, the part number field lists
library housings: picking one fills in the maker, description, pin count and cavity labels.
The Terminal, Seal and Plug P/N cells list the parts made for that housing first. The
**Problems** panel warns when a terminal or seal does not fit the wire's gauge or insulation
diameter, or a part is not listed for the housing.

**Sharing a library with a team (0.1.3).** In **Edit > Preferences > Parts libraries**, add
folders that each hold a `library.json`: a shared or network drive, a USB stick, or a git
repository the team clones. All listed libraries are used together. **Save my edits to**
picks the one **Edit > Parts Library** changes (your own library by default); the others
are read-only, listed on the **Other Libraries** tab with **Copy to** to bring a part over
and change it. **File > Reload Parts Libraries** reads them again after a teammate's
change or a `git pull`. The app never runs git or goes online: commit and pull with your
usual tools. Harness files keep a copy of the parts they use, so they still open on a
machine without the shared folder.

**Assemblies (0.1.3).** Select a group of connectors on the schematic (an ECU with its
plugs) and use **Edit > Save Selection as Assembly...** (or right-click). The connectors,
splices and free ends, their pins and circuit text, the wires between them and the parts they
use are saved as a `.tbh` file in an `assemblies` folder beside your library (or beside the
shared library your edits go to, so a team shares them the same way). **Place > Insert
Assembly...** puts a copy on the current sheet: change it freely, the saved assembly stays as
it is. **Insert from File...** there inserts the items of any harness file. A label already
in the drawing gets a number (`ECU-2`), and parts you don't have in your libraries come along
with the assembly.

**Your own devices (0.1.4).** Draw the connectors of a device once (an ECU's plugs, with their pin
names and circuits), select them and use **Edit > Add Selection to Connector Library...** (or right-click). They
are then in **Place > Connector Library...** with the built-in ones, and come with a locked
pinout like those. A device keeps pin names, circuits, part numbers and pictures; wires, terminals
and seals are left out (an assembly keeps those). Each is a `.json` file in a `devices` folder beside your
library, or beside the shared library your edits go to. **Save to File...** and **Import...** in that
dialog pass devices on to someone else. To correct one, add it to a sheet, change it there and use **Add Selection
to Connector Library...** again: it offers to update the saved device. A device of yours with the same maker and name as a built-in
one is used in its place; delete it to get the built-in one back.

**Want yours to ship with the program?** Attach its file to the [Submit a connector](https://github.com/twisted-builds-llc/Twisted_Builds_Harness_Designer/issues/new?template=submit-a-connector.yml) form on GitHub.

## Bill of materials

The **BOM** tab is generated live from the design:

- **Wire**: grouped by color, stripe, gauge and wire type, with total length, and with waste if
  the harness settings ask for some. **Cut List**: one row per wire in cutting order with its
  circuit ID, color, cable and cut length (double-click to find the wire); tick **Cut** as you
  cut each wire. *Print...* / *Export PDF...* print the cut list alone.
- **Cables**: bought cables by part number and length, and shield braid for built shielded
  cables.
- **Sleeving**: total length and pieces per type and size (label cover sleeves
  included; segments with the same sleeving joined at a splice or bend are one piece).
- **Parts**: connectors, backshells, terminals (one per wired pin, plus eyelets and ring
  terminals), seals, cavity plugs (the pin table's Plug P/N column), splices, labels and
  zip ties / strain relief, counted from the part numbers you enter.
- **Other Items**: anything else (tape, etc.), added by hand and saved in the file.

Factory wires and connectors are left out, and so is sleeving on segments that carry only
factory wires unless you tick **Added in this build (count in BOM)** on the segment.

Lines missing a part number, unrouted wires and sleeving not in the library are marked with
a warning. **Export CSV** (or **File > Export BOM**) writes one combined file or one file per
section, in the harness units.

**The parts library shipped with the app is approximate.** Wire outer diameters, sleeving
sizes and the seed connector, terminal, seal and plug parts are typical values, marked "approx." in the app until you edit them. Check them
against your manufacturer's datasheets before trusting bundle diameters or sleeving sizes.

## Building from source

Requirements: Qt 6.8 or newer, CMake 3.21+, Ninja, and a C++20 compiler
(GCC 11+, Clang 14+, or MSVC 2022). Nothing is downloaded: the
[miniz](https://github.com/richgel999/miniz) zip library is in `third_party/miniz` (MIT license). Where the
built-in connectors come from is in `resources/device-library/README.md`.

```sh
cmake --preset release -DCMAKE_PREFIX_PATH=/path/to/Qt/6.8.3/<compiler>
cmake --build --preset release
ctest --preset release
./build/release/src/app/twisted-harness-designer
```

- **Linux:** install Qt with the Qt online installer or your distribution
  (Ubuntu 24.04 ships Qt 6.4 in `qt6-base-dev`, which is too old; use the installer there).
- **Windows:** run from a "x64 Native Tools Command Prompt for VS 2022" so Ninja finds MSVC.
- **macOS:** install Xcode command line tools and Ninja (`brew install ninja`).

Qt Creator can open `CMakeLists.txt` directly and picks up the presets.

How the installers are built is described in [packaging/README.md](packaging/README.md).

## Help, autosave and keyboard use

- **Help > Getting Started** (**F1**) walks through a first harness; **Help > Keyboard
  Shortcuts** lists every shortcut, generated from the app itself.
- **Autosave for recovery:** unsaved changes are written to a recovery file every 2 minutes
  (change it, or turn it off, in **Edit > Preferences**). If the app closes unexpectedly, the
  next start offers to recover the work; **File > Recover Unsaved Work** shows it again later.
  Recovery files are removed when you save, and when the app closes normally. The status bar
  shows the last autosave time, and says so if an autosave fails.
- **Keyboard:** in either editor, **]** / **[** move between items, arrow keys move the
  selection (**Shift** for bigger steps), **F2** renames, **Delete** deletes, **Esc** clears.
  Drawing wires and segments still needs a mouse.
- **Languages:** the app is ready for translation; see [translations/README.md](translations/README.md).

## File format

Harness files use the `.tbh` extension: a zip of human-readable JSON documents.
See [docs/file-format.md](docs/file-format.md).

## License

GNU General Public License v3.0 or later. See [LICENSE](LICENSE).

## Contributors

Twisted Builds Harness Designer is made by Dale Follett (Twisted Builds), with help from the people
below. Thank you! <!-- The same list is in CONTRIBUTORS.md: change both. -->

### Code and connector data

| Who | What |
|---|---|
| [th3cavalry](https://github.com/th3cavalry) | The first 50 devices in the Connector Library, from [Loomwerks](https://github.com/th3cavalry/loomwerks) |
| Kęstutis Česnavičius | Pinouts for 154 more devices in the Connector Library: Ecumaster, Haltech, Link and AiM, and the factory ECUs and sensors |
| [intuitivetuningllc-cmd](https://github.com/intuitivetuningllc-cmd) | Wire routing, connector, boot and protection layer features, and parts data, from their version of the program |
| [blessedbiped](https://github.com/blessedbiped) | Code fixes for bought cable lengths and cable labels in inserted assemblies, the ProWire ident marker part numbers, and hands-on testing and ideas behind much of v0.1.2 to v0.1.4 |

### Bug reports and ideas

People who opened issues on GitHub, by username:
[4ttl](https://github.com/4ttl), [850874](https://github.com/850874),
[blessedbiped](https://github.com/blessedbiped), [bravo685](https://github.com/bravo685),
[gio-start](https://github.com/gio-start), [risingsunrevival](https://github.com/risingsunrevival),
[socorob](https://github.com/socorob), [urima](https://github.com/urima).

To help too, or to have your name added, changed or left out, see [CONTRIBUTING.md](CONTRIBUTING.md) and
[CONTRIBUTORS.md](CONTRIBUTORS.md).
