# CLAUDE.md

Rules for working in this repository (copied from section 13 of `docs/PROJECT_PLAN.md`).

- Read `docs/PROJECT_PLAN.md` first. Do not expand scope beyond the current milestone.
- Plan before coding on each milestone: list the files you will add/change and ask if anything
  is ambiguous. Prefer small, reviewable PRs.
- C++20, Qt 6, CMake. Follow Qt naming conventions. No raw `new`/`delete` outside Qt's parent-child
  ownership; prefer value types and smart pointers in `tbh_core`.
- `tbh_core` may link `Qt6::Core` only. Never include Widgets/Gui headers there.
- No network code, no telemetry, no analytics, no auto-update checks - ever. Build-time downloads
  (CMake FetchContent) are fine; runtime network access is not.
- Every user-visible edit is a `QUndoCommand`. Every calculation has unit tests with
  hand-computed expected values written in comments.
- Never present seeded library data (wire ODs, sleeving sizes) as authoritative.
- Every source file carries `// SPDX-License-Identifier: GPL-3.0-or-later`.
- All user-visible strings use `tr()`.
- Keep `docs/file-format.md` updated whenever the schema changes, and bump `schemaVersion` with a
  migration whenever a change is not backward compatible.
- Run the full test suite before declaring a milestone done. Report what was and was not verified.

## Build and test

```sh
cmake --preset debug -DCMAKE_PREFIX_PATH=/path/to/Qt/6.x/gcc_64
cmake --build --preset debug
ctest --preset debug
```

Release build: same commands with the `release` preset. Tests need `QT_QPA_PLATFORM=offscreen`
(the test presets set it). Optional screenshots for visual checks: set `TBH_SCREENSHOT_DIR` and
run the `screenshots`/`screenshot` test functions in `tests/app`.

## Status (keep this current)

- **v0.1.4 in progress on `V0.1.4_work`** (plan and open choices: `docs/V0.1.4_PLAN.md`; changes: `CHANGELOG.md`).
  Built: #21 revision history (`HarnessInfo::revisions`, `ui/RevisionHistoryDialog`), #22 page edges
  (`layoutPageInScene()`, `LayoutView::setPageSource`), #23 folder memory (`ui/FileFolders`), #24, #25, #26
  (`tileInRows`), #27 tools (`PinPart::tools`), #28 connector pictures (`ConnectorPart::viewImage`, `ui/PartImage`,
  uses Qt SVG), #12 BOM balloons (`print/Balloons`, `Bom::places`) and flag notes that point
  (`Note::targetIds`, `LayoutScene::updatePointers`). #30 wire side per pin end (`Wire::leadA/leadB` on
  pins), #29 ident markers (`Wire::identA/identB`, `Settings::maxIdents`, `calc/Idents`, `ui/IdentStrip`, `Library::identParts`;
  ten ProWire ones seeded, unchecked), #7 supplier CSV import (`io/SupplierCsv`, `ui/SupplierImportDialog`, samples in `tests/data`),
  #32 units (Edit > Convert Units, Cut List `Lengths in`), #35 layout pictures (`ConnectorPart::layoutImage*`, `ui/PictureField`,
  `LayoutNodeItem::setPicture`), #34 coax and shielded wires (**schema 6**: `Cable::coax` with one conductor, `Cable::singleConductor()`,
  `Pin::contact`, `CoaxPart`, `calc/Coax`, `makeShieldedWire`/`canCutWire` in `EditOps`, `CableItem::followOne` tube, plan section 6).
  Dale's answers (2026-12-26): flag notes point at anything on the layout (`Note::targetIds`, JSON `pointsAt`), the ident
  maximum is a preference (`Document::open` raises it for files that have more), prices and cost to build (`Library::prices`,
  `bom/Cost`, `ui/PricesPage`, BOM Cost tab -> `MainWindow::savePrice`, `PdfExportOptions::costSheet`; prices are library
  only, never in a harness file but a copy saved for sharing with them). Bugs: #33 (`BomView::showNextFlagged`), #37, #38 (S-curve in `CableItem::follow`).
  Wanted: ProWire micro ident numbers, and a check of the seeded ones. #36 declined by Dale. Dale adds more devices to #31 himself.
  **Next: tester feedback in stages, plan section 7**. Built: #39 (`PinoutRow::terminalPartNumber/sealPartNumber`), #40 (`PartCounter::addAtPin`), #34
  pre-made coax, #12 note text side, #29 ProWire seeds (approximate parts used last, `identPartFor`). #12 one balloon
  per spot listing every BOM item there (`Target::numbers`, `balloonText`, `placeAt` in `buildBom`). Layout names
  can be dragged (`LayoutNode::labelOffset`, `LayoutView::labelAt`). #27 Tools tab (`BomView::m_tools`), #28 print scale (`ConnectorPart::viewImageScale`)
  and the picture in connector Properties (`PictureView`).
  Second round, plan section 8: #41 Pinouts tab (`bom/PinoutView`, read-only, `MainWindow::Page::Pinouts`,
  `SchematicView::showPin`) and connector photos in the file (`Connector::picture`, `connectorPicture()`), #42 (`TableColumns::fitColumns`), #43 (undrawn `CableItem` is hidden), #34 override
  (`setLengthOverride`, pre-made leads too), #12 notes wrap (`kNoteLines`).
  Sharing (plan section 9): the parts embedded in the file go before the user's library
  (`harnessLibrary()` in `model/FileParts`, `Library::fromFile` for automatic picks, `embeddedAfterEdits`
  when the user edits the library), Edit > Parts in This Harness (`ui/FilePartsDialog`, `applyFilePartActions`,
  `numberedCopy` for "X (1)"), File > Save Copy for Sharing (`bom/SharedCopy`, `ui/ShareCopyDialog`; the only
  way prices get into a file).
  #34 several lines in one contact (plan section 10): each line is a `Pin` with `line`/`sameContact`
  (`model/Contacts`; the first holds the terminal and seal). Anything per cavity uses `cavities()`, never
  `pins.size()`; a pin's name is `pinName()`, not `label`. `PinPart::lines`, `setContactLines`, `settleNewLines`.
  Third round (plan section 11): #34 length override for a whole cable (`CablePanel::commitLength`), #44 the
  Parts Library is a dock with Save/Revert (`ui/LibraryPanel`, `MainWindow::refreshLibraryPanel/settleLibraryEdits`;
  anything else that changes `m_libraries` goes through `useLibraries`), #45 printed pinouts list used pins only
  (`Connector::printedPins`, `printedPinoutTables`; the Pinouts tab uses `pinoutTables`, every pin).
  #31 built-in connectors (plan section 12): `resources/device-library/*.json` (209 devices, one file each, globbed into the
  binary; format and where they come from in its README; unverified; sorted by `Device::group`, four groups, then maker), `model/DeviceLibrary`, `ui/DeviceDialog`
  (Place > Connector Library, D), `SchematicView::addDevice`. The user's own devices are files in `devices` beside each library
  (`libraryStore::listDevices`, `SaveDeviceDialog`, which also updates a saved one: `updatedDevice`, `updatableDevices`; they go before built-in ones of the same id). Locked pinouts: `Connector::pinoutLocked`; anything that
  changes pin names, circuits or the pin count asks `unlockPinoutToEdit` first. `Pin::makerColor` is for reference.
  Unused pins in a device file are `N/C`, never blank (Dale; `Not documented` if the maker does not say); `namesCircuit()` keeps those off wires.
  Dale's connectors to ship: Dale saves device files (*Save to File...*) in `custom_connectors_to_include/` (git-ignored, a
  holding spot). To ship one, copy it to `resources/device-library/<id>.json` (the same id replaces the built-in one; it needs a
  `source` title and https link), run `tst_devicesui`, and update the device and plug counts here and in `CHANGELOG.md` and the
  library README if it says otherwise. Others submit theirs with the GitHub form `.github/ISSUE_TEMPLATE/submit-a-connector.yml`
  (label `connector`; live only once it is on `main`); those go into the next version (v0.1.5). Holley Terminator X and X Max are two devices (split 2027-01-01), J1A and J1B only so far:
  Dale is adding the power plugs of both and the X Max's throttle and transmission plugs.
  Splices and bought cables (plan section 13): #47 `Library::spliceParts` (`SplicePart`, Splices tab `SplicePartsPage`,
  `calc::splicePartMessages`, `calc::spliceBody`, `Splice::buildUp`, `SpliceItem::setPartWarning`; none seeded), #34 a bought
  cable is one cut list line (`CutLine::conductors`, `calc::boughtCableCut`, `cableCutNotes`) and the BOM orders that length.
  Not verified: pointing squares on a real printer (balloons printed fine for Dale), CI, Windows/macOS packages with Qt SVG.
- **v0.1.3 merged to `main` and tagged** (built on branch `v.0.1.3_work`; release notes in `CHANGELOG.md`). Released early by
  Dale's choice (2026-12-23). Plan and decisions are in `docs/V0.1.3_PLAN.md`; standing rules in `docs/REQUIREMENTS.md`
  (R1 works fully offline, R2 no built-in company identity). It has #5 #7 #8 #9 #11 #12 #13 #14 #15 #16 #17 #18, metric
  wire ratings, sheet selection/presets/share-safe copies, portable USB mode and splice coverings. miniz is vendored in
  `third_party/miniz` (configuring needs no network).
  CI/releases build with Qt 6.8.3; build against it before committing. Not verified: a real printer, a USB stick on
  another computer.

- M1-M5 done and on `main`. M6 polish done (autosave/recovery, help, accessibility,
  translations scaffolding). Hands-on testing fixes on `main`: splices inside the loom
  (type a splice stub's length to place it that far from the connector, or drag it onto the
  loom), several splices side by side at one loom point (`LayoutNode::sharedRefIds`),
  Show Bundle Diameters on by default. Split view (View > Split Schematic and Layout, Ctrl+\,
  side by side or stacked; off by default), Place All for unplaced items, a splice partway
  along a run labeled with the run's total length on two lines ("N inches total" /
  "branch length", `calc::spliceRunLengthMm`), and splice stubs placed by distance that walk
  through forks along the path most of their wires take, all merged to `main`. Splices go anywhere in the loom: a typed distance can end on a bend/fork (the splice takes its place), and a splice dragged, or its lead drawn, onto any segment, branch point or other splice goes there (`LayoutView::placeSpliceOnPoint`/`placeSpliceInSegment`, `stubOfSplice`); a lead drawn onto a segment's middle branches off inside it. Views fit themselves to the drawing when a harness opens, when first shown, and on a sheet switch (`CanvasView::fitWhenShown`; resizes refit until the user zooms, pans or clicks). **M6 packaging merged to `main`** (Release workflow run by hand
  builds all four files; macOS bundle is `twisted-harness-designer.app` because Qt 6.8's
  deploy step breaks on spaces, renamed in the dmg): `ci.yml` (PRs/manual only; never add workflows that run on every push) and
  `release.yml` (on `v*` tag: AppImage built in AlmaLinux 8 for glibc 2.28, Inno Setup
  installer with per-user/all-users choice + `.tbh` association + portable zip, universal
  macOS 12+ dmg, ad-hoc signed; draft GitHub Release). Details in `packaging/README.md`.
  Unsigned by the user's choice. v0.1.0 released; v0.1.1 draft (canvas pan preferences) tagged
  from branch `canvas-pan-preferences` for testing before merge.
- M7 printable build package merged to `main`: File > Export Build Package (PDF) writes layout,
  schematic, cut list (sorted for cutting) and pinout sheets with a title block
  (`src/app/print/PdfExport.*`, rows from `src/core/bom/BuildSheets.*`); harness `partNumber`.
- Schematic sheets (KiCad-style pages) merged to `main`: sheet tabs
  above the schematic (`schematic/SheetTabBar.*`), `Schematic::sheets` plus a `sheetId` on
  placements and schematic notes (empty = first sheet; no schema bump), off-sheet wire tags
  (`WireItem::setOffSheet`), sheet edits in `EditOps` (`addSheet`/`removeSheet`/`moveSheet`/
  `moveToSheet`), PDF prints all sheets side by side then one page per sheet. Items can be
  shared across sheets (`SchematicPlacement::alsoOn`, paste onto another sheet reuses items by
  id + label, Place > Add Existing Item to Sheet); wires remember their sheet
  (`Schematic::wireSheetKey`, rules in `wireSheets()`). Tested by the user.
- Flying leads, eyelets, ring terminals and bare ends are `FreeEnd` entities (schema 2,
  `freeEnds.json`; v1 files migrate on open), placed on the schematic like splices
  (Place > Add Flying Lead F / Add Eyelet E) and wired from their leads. Merged to `main`.
- Canvas pan preferences (branch `canvas-pan-preferences`, merged to `main` with the v0.1.1
  features): Edit > Preferences picks
  an extra pan input (right drag, where a right-click without movement still opens the menu, or
  Space + left drag; middle drag always pans) and "Scroll wheel pans" (Ctrl+wheel zooms); pinch
  zooms; touchscreens: one finger = left button, two fingers pinch zoom + pan
  (`CanvasView::handleTouch`). Panning is intercepted in `CanvasView::viewportEvent` before subclasses see the mouse.
- **v0.1.1 feature set merged to `main`** (2026-11-18; built on branch `v0.1.1-features`, on `canvas-pan-preferences`;
  touch pinch/pan, pin table bulk edit + Plug P/N column, circuit IDs, Wired to column /
  Connect Pin To, connector/terminal/seal/plug library with seed data, CSV import and fit
  warnings, layout labels with covers, zip ties, backshells/strain relief, cutting a wire
  (Cut Wire Here / Replace Cut with Splice) and factory wires/connectors left out of the
  BOM for add-on harnesses; wires remember the splice/free end lead they use, `Wire::leadA/leadB`;
  schema 3). Since the draft: both cut ends of a cut share one layout point
  (`LayoutNode::sharedRefIds`, was `sharedSpliceIds`), Cut Wire Here asks the cut's distance
  along the route, cut points are labeled with the distance from the nearest factory connector,
  factory-only layout parts are faded (View > Show Factory Harness hides them) and the PDF
  prints the layout with and without them (plan section 5c). Tester requests (plan section
  5d): schematic outlines (notes with `frameSize`, Place > Add Outline, O; dragging the edge
  moves what is inside), ground/chassis/power `symbol` on splices and free ends (Add Ground,
  G), autosave status in the status bar, wire end handles, renamed circuit text follows its
  net (`renameCircuitText`), optional circuit text suggestions (off by default). Cuts placed like splices (plan section
  5e): the two cut ends know each other (`FreeEnd::pairedCutId`) and go to one layout point,
  which drags/types into a loom like a splice (`isLoomPoint`). Bug review fixes (plan 5f: factory sleeving left out of the
  BOM unless `addOnSleeving`, unplug clears the plug P/N, labels/ties follow a moved splice) and
  `main`'s example harness are included. v0.1.1 tagged from `main` for a draft release.
  Details and decisions: `docs/V0.1.1_PLAN.md`. Twisted / shielded cables (plan 5g): `Cable` entity in `cables.json` (**schema 4**), any number of conductor wires
  plus an optional shield wire, built or bought, twist take-up setting, Cables BOM tab,
  `CablePanel`; the conductors are drawn twisting around each other on the schematic
  as one loose twisted bundle along the whole route past straight leads, kept off other wires'
  lines (`CableItem`, `WireItem::setLeadsOnly`, plan 5g item f) and along layout bundles (`WireStripe::twist`),
  helix math in `ui/Twist.*`. Last feature for v0.1.1.
- **v0.1.2 merged to `main` and tagged** (built on branch `v0.1.2-features`; release notes in `CHANGELOG.md`): a left-click in blank canvas clears the
  whole shared selection (`CanvasView::isBlankAt`/`clearSharedSelection`), right-click in blank
  canvas > Add Note at that point (`addNoteAt`, opened after the menu closes so the editor keeps
  focus), panels/toolbars saved with `QMainWindow::saveState` on close (`view/windowState`) and
  restored at startup unless Preferences > always show panels (`preferences::alwaysShowPanels`).
  Part fit warnings where they are edited: `Problem::pinId/partKind`, `app/PartWarnings`
  (owned by `Document`, recomputed after edits) drives red pin table cells and red ! marks on
  schematic pin rows, connector headers and free ends (`SchematicScene::setPartWarnings`;
  printed scenes get none); Preferences > check parts (`preferences::checkParts`, on by
  default). Seed library: Weather Pack, Metri-Pack 150/280, Superseal 1.5, MX150 (female
  side), M22759/16 and /32; existing libraries get new seed entries once
  (`libraryStore::withNewSeedEntries`, QSettings `library/seedEntriesOffered`,
  `seeded-before-0.1.2.json`).
  Ported from the intuitivetuningllc fork (rewritten): pin leads on one side / reversed pin
  order (`Connector::schematicPinSide/schematicReverseRows`), schematic wires routed around
  connector boxes with lanes and Wire Style square/45/straight (`schematic/WireRouting.*`,
  `Wire::schematicRouteStyle`), boot library (`BootPart`, Boots tab, `Connector::bootPartNumber`,
  fit checks in `calc/PartFit`), protection layers on segments (`LayoutSegment::protectionLayers`,
  `calc/Protection.*`, **schema 5**), Problems entry for connectors not in the layout
  (`Problem::Kind::ConnectorNotInLayout`), middle double-click fits, and seed data from its
  catalog (M22759/18, Deutsch shrink boot adapter housings, TE/ProWire boots; see
  `resources/default-library/README.md`).
  Fix: a twisted cable whose conductors end on different splices or free ends (a CAN pair
  through S1/S2) is drawn as a twisted bundle, not tags; leads that stop short run straight on
  to the bundle start, and a wire on a splice dot faces its run (`CableItem::follow`). Pins on
  different connectors still get tags.
  Cables are laid out in harness order, each keeping its bundle (levels, run) and labels
  clear of those before it; labels slide along the bundle (beside a vertical run if need
  be). Where two bundles still cross, the later is tried first (`SchematicScene::updateCables`,
  `CableItem::crossings`), so two pairs out of the same splices nest instead of overlapping.
  GitHub issue #6 (huge connectors): a connector shows chosen pins per sheet
  (`SchematicPlacement::shownPins`, sheet id -> pin ids, no schema bump). Set from the
  connector's right-click Schematic Pins > Pins on This Sheet... / Only Wired Pins / All Pins,
  or the connector panel's "Pins on sheet" field ("1-25, 61"; `parseShownPins`/`shownPinsText`
  in `Queries`). `wireSheets()` counts a pin end as on a sheet only where its pin is shown, so
  each wire is drawn where its pin is (off-sheet tags otherwise). `ConnectorItem` draws a list
  of shown rows (`m_slots`; visible rows / scrolling work within it), a dashed break where pins
  are skipped, "N of M pins" in the header. Lists follow sheet delete/move (`movedShownPins`
  in `EditOps`) and copy/paste (pin ids remapped in `assignNewIds`).
  GitHub issue #5 (mixed contact sizes): `PinPart::contactSize`, `ConnectorPart::cavitySizes`
  (per cavity; library dialog "Contact sizes: 20: 1-26; 16: 27-29", CSV "Contact size"
  column). The pin table's Terminal/Seal/Plug list offers only the housing's parts of the
  cavity's size (`pinPartChoices(..., cavitySize)`; the whole library only when the housing
  lists none), and a part of another size is a part problem (`calc::addPartProblems`).
  Seed library parts carry no contact sizes yet (add only from verified datasheets).
  Bench features (tester request, plan `docs/V0.1.2_PLAN.md`), all 5 steps done: cut marks on
  the BOM Cut List (check box column, opens in cutting order with a `#` column,
  `Harness::cutMarks` in `progress.json` with no schema bump, set via
  `HarnessModel::setCutMark/clearCutMarks`, not undoable, `Document::m_cutMarksChanged` feeds
  `isModified()`; a ticked wire whose cut length changed is flagged); wire color swatches /
  tinted rows (`bom/WireColorDelegate`, `ui/WireColors` `paintWireSwatch/wireRowTint/
  readableTextOn`, Preferences > BOM wire colors); BOM text size drop-down (`ui/TextSizeCombo`,
  prefs `bomTextSize` / `bomWindowTextSize`, Ctrl+wheel and View zoom step through the list,
  `bom/CheckBoxDelegate` scales the Cut box and ticks on a click anywhere in the cell); cut
  list PDF/print and Print Build Package, Ctrl+P (`paintSheets` on any `QPagedPaintDevice`,
  sheets in 1/1200 in with pixel-sized fonts, Qt PrintSupport, `cups-libs` in the AppImage
  build); Schematic/Layout/BOM in their own windows on any screen (`ui/PageWindow`,
  `MainWindow::setPageInOwnWindow/returnPage`, Window menu with screens, Full Screen and Back,
  F11 per window, editor toolbars move along, split view off while an editor is out, restored
  from QSettings `pageWindows/*` when the screen is still connected). Not verified on real
  multiple monitors, a real printer, or macOS.
  Arrange table columns (plan section 6): drag headers to reorder, right-click a header to
  move/hide/show columns or Reset Columns, in the BOM tables, pin table and library tables
  (`ui/TableColumns`, QSettings `tables/<name>/{order,hidden,widths}` by column key; widths
  only with Preferences > remember column widths, off by default, stored in font heights).
  The printed cut list follows the Cut List tab's columns (`BomView::cutListPrintColumns`,
  `PdfExportOptions::cutListColumns`); CSV stays fixed. Pin table copy/paste use the shown
  column order.
  Highlight follows circuits (hands-on request): selecting a wire, pin, splice, connector or
  the layout node of one lights the whole circuits through splices and terminals shared by
  several wires (a pin, one eyelet); circuits stop at other pins, eyelets (ground eyelets are
  not joined) and cuts (`calc::relatedItems`). Selected segments, branch points and cables
  light their wires without following circuits. A wire in a cable no longer lights the
  cable's other wires; `CableItem::setRelatedWires` dims the other strands in a pair.
  Splice labels in the layout (hands-on request, staggered splices): a splice in a run shows
  its distance from the connector at an end of the run (the nearer if both are connectors,
  else the nearer end), e.g. "3 inches from J1" (`calc::splicePositionInRun`); replaces the
  run total label. Cut lengths already followed splice positions; only the label changed.
  Sleeving over several segments (hands-on request): several selected segments (plus any
  layout nodes a rubber band picks up) show `SegmentsSleevingPanel`: one family/size for all
  as one undo step, recommended for the largest bundle, fit counted per segment. The BOM
  counts one sleeving piece where segments with the same sleeving meet at a non-connector
  node with exactly two segments (splice, bend, cut point; `buildBom` union-find).
  Non-expanding braid (hands-on request): `SleevingKind::NonExpandingBraid`, "Braided,
  non-expanding" in the library's Kind list (braid shows as "Braided, expanding"). Saved as
  `"kind": "braided"` plus `"expands": false` so v0.1.1 still reads it; no schema bump. Sized
  like any sleeving (inside diameter vs bundle + margin). Seeded "Non-expanding braid" type,
  nominal 1/8-1 in (`seed-nonexp-*`, approximate), reaches existing libraries once via
  `withNewSeedEntries`.
- Still open (not in any finished milestone): UI for manual wire route overrides (`routeSegmentIds`), keyboard-only wire/segment drawing,
  translations for languages other than English.
- User preferences: inches by default (mm/cm optional, set in Edit > Preferences); work on a
  branch per milestone and merge/push to `main` only when the user says so.

## Conventions in the code

- Model entities (Connector, Wire, Splice, LayoutNode, LayoutSegment, BomExtra) are edited only
  through `HarnessModel::insert/update/remove<T>` from undo commands
  (`app/commands/EntityCommands.h`). Compound edits that must keep references valid live in
  `app/commands/EditOps.*` (e.g. removing a connector clears layout node refs and deletes its
  wires). `io::deserializeHarness` rejects dangling references, so every edit must leave a
  loadable harness.
- Lengths are stored in mm; display/parse through `ui/Format.h` (`formatLength`, `parseLength`).
- Calculations live in `tbh_core/calc` and `tbh_core/bom` with hand-calculated tests; the shared
  fixture is `tests/core/SampleHarness.h`.
- Translations: QObject classes use `tr()`. Non-QObject files declare a local
  `class Tr { Q_DECLARE_TR_FUNCTIONS(<context>) };` and call `Tr::tr()` so `lupdate` sees the
  context. After adding plural (`%n`) strings run the `update_translations` target and fill the
  English forms in `translations/twisted-harness-designer_en.ts`.
- Tests that touch QSettings or app data call `QStandardPaths::setTestModeEnabled(true)` and use a
  `tbh-tests` organization name. Tests that create a `MainWindow` must clear
  `Autosave::recoveryDirectory()` first, or a leftover recovery file opens a modal dialog.
- Selection is shared across views via `SelectionModel`; highlight/dim is driven by
  `Highlighter` from it. Scenes never own data.
