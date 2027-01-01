# `.tbh` file format

Current schema version: **5**. The extension and entry names are defined in
`src/core/io/FileFormat.h`.

A `.tbh` file is a zip container of UTF-8 JSON documents. JSON is written indented with object
keys sorted alphabetically, so the extracted documents diff cleanly in version control.

Saving is atomic: the file is written to a temporary file next to the target, then renamed.

## Entries

| Entry             | Content                                                     |
|-------------------|-------------------------------------------------------------|
| `manifest.json`   | Schema version and timestamps. Required.                    |
| `harness.json`    | Harness metadata and settings. Required.                    |
| `connectors.json` | Array of connectors (with pins). Optional, default `[]`.    |
| `wires.json`      | Array of wires. Optional, default `[]`.                     |
| `cables.json`     | Array of cables grouping wires (twisted / shielded). Optional, default `[]`. Schema 4. |
| `splices.json`    | Array of splices. Optional, default `[]`.                   |
| `freeEnds.json`   | Array of free ends (flying leads, eyelets...). Optional, default `[]`. |
| `layout.json`     | Layout: `{ "nodes": [...], "segments": [...], "notes": [...] }`. |
| `schematic.json`  | Schematic sheets and placements (positions, collapse, visible rows, sheet). |
| `library.json`    | Parts library entries this harness uses (embedded on save). |
| `bom.json`        | BOM rows added by hand (the rest of the BOM is generated).  |
| `progress.json`   | Wires ticked off as cut on the bench. Optional; written only while any are ticked. |

Any other entry (for example from a newer version of the app) is kept byte-for-byte when
the file is re-saved.

## Conventions

- **Ids** are stable strings (UUIDs for new items). References always use ids.
- **Lengths** are millimeters, whatever the harness display unit. Keys end in `Mm`.
- **Optional strings** are written as `""` when empty.
- **Unknown keys** inside entity objects, `harness.json` and `settings` are preserved on save.
  Unknown keys inside wire ends, `gauge`, `position` and the top level of `layout.json` are not.
- Absent fields take their default. A field with the wrong JSON type is an error that names
  the location, e.g. `connectors[1].pins[0]: field "label" must be a string.`

## Validation on load

Loading fails with a message if:

- the zip, the manifest, or any JSON entry cannot be read;
- `schemaVersion` is missing, below 1, or newer than this build supports;
- ids are duplicated within a collection (pins: within their connector);
- a connector has fewer than 1 or more than 999 pins;
- a wire end, a wire `routeSegmentIds` entry, a layout node `refId` or a segment node
  reference points to something that does not exist, or a layout node `refId` does not
  match its type, or two layout nodes reference the same item;
- a segment connects a node to itself or has a negative length.

`wireTypeId` and `sleevingId` are library references and are not validated yet.

## `manifest.json`

```json
{
  "appVersion": "0.1.0",
  "createdAt": "2026-01-02T03:04:05.678Z",
  "modifiedAt": "2026-01-02T04:00:00.000Z",
  "schemaVersion": 6
}
```

`createdAt` is kept across saves. `modifiedAt` is set on every save.

## `harness.json`

```json
{
  "author": "",
  "description": "",
  "name": "Untitled harness",
  "partNumber": "",
  "revision": "",
  "settings": {
    "lengthRoundingIncrementMm": 1.5875,
    "packingFactor": 0.7,
    "serviceLoopPercent": 0,
    "sleevingDiameterMarginPercent": 10,
    "stripAllowanceMm": { "pin": 6, "ringTerminal": 8.5 },
    "twistTakeUpPercent": 5,
    "wasteFactorSleevingPercent": 0,
    "wasteFactorWirePercent": 0
  },
  "units": "in"
}
```

- `partNumber`: the harness part number, printed in the PDF title block. Added after schema 2
  without a version bump: it is optional (absent = `""`), and older builds keep it on save
  because unknown `harness.json` keys are preserved.
- `settings.wasteFactorWirePercent`, `settings.wasteFactorSleevingPercent`: extra to order, on top of the cut
  lengths. New harnesses start at 0 (5 before 0.1.4); absent = 5, as it always was.
- `description`: free text. Printed on one line in the PDF title block and in full as Notes on
  the layout sheet (display only; no schema change).
- `units`: `in` | `mm` | `cm` (display unit only; default `in` when absent).
- `copyrightOwner` (v0.1.3, optional): the business that designed the harness, named in the
  copyright part of the share-safe notice on printed copies (export options). Written only
  when set; absent = the Preferences company name at print time. No schema change; older
  versions keep it.
- `revisions` (v0.1.4, optional, #21): the revision history, oldest first:
  `[{ "revision": "B", "description": "...", "approved": "MEH", "date": "2026-03-31" }]`. All four are
  free text. Written only when there are any. `revision` above stays the current revision (title
  block) and is not derived from the list. No schema change; older versions keep it.
- `premade` (v0.1.3, optional, #16): `pigtail` | `patchCord`. The file is an assembly saved
  as a pre-made part, bought as one part number (`partNumber`). Written only when set;
  absent = a drawing or an ordinary assembly. Older versions keep it and list the file as an
  ordinary assembly.
- `premadeIncludes` / `premadeAccessories` (v0.1.3, optional, #16): what a pigtail comes with
  besides its leads, copied to each connector's `premade` tag on insert. Same rule as the tag's
  `includes` / `accessories` below.
- `twistTakeUpPercent` (schema 4, default 5): extra length for the twist of a built twisted
  cable's conductors, as a percentage of each conductor's run (an approximate default).
- `maxIdents` (v0.1.4, optional, default 3, 1 to 99, #29): the most ident markers wanted on a
  wire end. Ends with more are listed in Problems; nothing is removed. It comes from the
  Preferences of whoever made the file; opening it elsewhere uses the higher of this and that
  computer's own preference, so markers are never flagged just because the file was sent.
- `lengthRoundingIncrementMm`: cut lengths round up to a multiple of this; 0 = off. New drawings
  get 1.5875 (1/16 in) in inches, else 1; absent = 1. Up to v0.1.2 every drawing got 1, so v0.1.3
  takes exactly 1 in an inch drawing as 1.5875 when it opens the file. No schema change.
- `stripAllowanceMm` keys: `pin`, `splice`, `flyingLead`, `eyelet`, `ringTerminal`, `bare`.
  A missing key means 0 mm.

## `connectors.json`

```json
[
  {
    "backshellPartNumber": "",
    "description": "",
    "gender": "female",
    "id": "c-ecu",
    "label": "ECU-A",
    "manufacturer": "",
    "notes": "",
    "partNumber": "",
    "pins": [
      {
        "circuitText": "5V REF",
        "id": "ecu-p1",
        "isCavityPlug": false,
        "label": "A1",
        "notes": "",
        "plugPartNumber": "",
        "sealPartNumber": "",
        "terminalPartNumber": ""
      }
    ]
  }
]
```

- `gender`: `none` | `male` | `female`.
- `factory` (schema 3, optional, default `false`, written only when `true`): the connector is
  part of an existing (factory) harness: drawn dashed, not counted in the BOM except the
  terminals and seals of pins with non-factory wires, and left off pinouts unless such pins
  exist.
- `premade` (v0.1.3, optional, #16, written only when set): `{"partNumber": ..., "instance":
  ...}`, the pre-made part (pigtail) the housing came with, and which one placed (an id shared
  by everything one insert brought). What else comes with the part (the *Included parts*
  checklist; contacts are per wire end, `crimpedEnds`):
  - nothing extra written: the housing and the seals at its crimped cavities (the meaning
    before the list);
  - `"accessories": true`: those plus the housing's accessories (wedgelock, TPA...);
  - any other combination: `"includes"`, a list of `"housing"`, `"seals"`, `"cavityPlugs"`,
    `"accessories"`, `"bootBackshell"` in that order (empty = nothing included). An unknown
    entry is an error.
  `"pieces"` (written only when known): how many connectors and wires a whole copy has, noted
  when it was placed; fewer left in the drawing is a warning.
  Older v0.1.3 builds ignore `includes` and read housing and seals. Versions before v0.1.3 keep
  the tag and count the parts one by one.
- `backshellPartNumber`, `strainReliefPartNumber` (schema 3, may be empty): the connector's
  backshell and the strain relief fitted at it (e.g. a zip tie or clamp on the backshell),
  counted in the BOM (strain relief with the layout ties).
- `bootPartNumber` (v0.1.2, optional, written only when not empty): the heat shrink boot over
  the back of the connector, a part number from the library's `bootParts` (or any other
  part number). Counted in the BOM; checked against the boot's library entry.
- `schematicPinSide` (v0.1.2, optional, `both` | `left` | `right`, default `both`, written
  only when not `both`): the side of the connector's schematic box its pin leads are drawn on.
  With `both` a wire attaches on the side facing its other end. Schematic drawing only.
- `schematicReverseRows` (v0.1.2, optional, default `false`, written only when `true`): the
  schematic lists the pins bottom to top (last pin at the top). The array order is unchanged.
  Both keys are additive (no schema bump); older versions keep them unread.
- `printedPins` (v0.1.4, optional, #45, `used` | `all` | `chosen`, default `used`, written only when
  not `used`): the pins the connector's printed pinout lists. `used` = those with a wire, a cavity
  plug or a note. `chosen` = those in `printPinIds`, a list of pin ids (unknown ids are ignored).
  Additive, no schema bump.
- `picture` (v0.1.4, optional, #41; no schema bump): a photo of the connector added in the harness,
  bytes in base64 as the library's `viewImage`, and shown in its place. Written once: other
  connectors with the same picture have `pictureOf`, the id of the one that carries it (one that is
  missing means no picture). Older versions keep both.
- `pinoutLocked` (v0.1.4, optional, #31, default `false`, written only when `true`): the program does not
  change the connector's pin names, circuits or number of pins until the user unlocks it. Connectors
  from the built-in devices start locked. Additive, no schema bump; older versions keep it unread.
- Pin `makerColor` (v0.1.4, optional, #31, written only when not empty): the wire's color in the maker's own
  loom, e.g. `"violet/brown"`. For reference only. Additive, no schema bump.
- Pin order in the array is the display order. Pin `label` is free text.
- Pin `contact` (schema 6, `separate` | `included` | `shell`, default `separate`, written only
  otherwise): the pin takes a terminal of its own, its contact comes with the connector (no
  terminal is asked for or counted, unless one is typed), or it is the shell, where a coax's or
  cable's shield lands (likewise).
- Contacts with several lines (schema 6, #34: a coax contact's center and shield, an 8-line contact).
  Each line is a pin of its own, one after the other, with `line`, its name (`"Center"`, `"Shield"`,
  `"3"`), and the cavity's `label`; every one but the first has `sameContact` `true`. Both keys are
  written only when set. `sameContact` is ignored on a pin that does not follow another line. The first
  one holds the cavity's terminal and seal; the BOM counts them once. The line a shield lands on has
  `contact` `shell`. There is no limit on the lines.
- `isCavityPlug`: the cavity is fitted with a blind plug; `plugPartNumber` is that plug
  (schema 3). The BOM counts plugs from `plugPartNumber` and, if set, a seal from
  `sealPartNumber`.

## `wires.json`

```json
[
  {
    "baseColor": "RED",
    "circuitId": "C001",
    "endA": { "type": "pin", "connectorId": "c-ecu", "pinId": "ecu-p1" },
    "endB": { "type": "free", "freeEndId": "fe1" },
    "gauge": { "system": "awg", "value": 20 },
    "id": "w1",
    "lengthOverrideMm": 1234.5,
    "name": "5V REF",
    "routeSegmentIds": [],
    "stripeColor": "",
    "wireTypeId": ""
  }
]
```

- Wire end `type`: `pin` (`connectorId`, `pinId`), `splice` (`spliceId`) or `free`
  (`freeEndId`, an entry of `freeEnds.json`).
- `gauge.system`: `awg` | `mm2`.
- `stripeColor`: `""` means no stripe.
- `lengthOverrideMm`: omitted when there is no manual override.
- `routeSegmentIds`: manual route override; empty means route automatically.
- `circuitId` (schema 3): the circuit number printed on cut lists and pinouts. New wires
  get `C` + the next number (three digits or more); it is free text and may be edited.
  Duplicates load fine and are reported in the Problems panel.
- `identA` / `identB` (v0.1.4, optional, #29; no schema bump): the ident markers on each end,
  as a string of digits, one marker per digit, the one nearest the connector first: `"012"`.
  `identA` is written only when not empty. `identB` is written only when end B has its own
  markers (`""` = none); without it end B has the same as end A. Older versions ignore both
  and keep them on save.
- `conductorKind`: written as `single` by schemas 1-3; no longer written, ignored on read.
- `factory` (schema 3, optional, default `false`, written only when `true`): the wire is part
  of an existing (factory) harness: drawn dashed, left out of the BOM, cut list and pinouts.
- `premade` (v0.1.3, optional, #16, written only when set): as on a connector; the wire came
  with that pre-made part (pigtail lead or patch cord) at its supplied length
  (`lengthOverrideMm`) and is not cut.
- `crimpedEnds` (v0.1.3, optional, #16, written only when an end is crimped): `{"A":
  contact, "B": contact}`, the ends that come with a contact crimped on, each with the
  contact's part number (`""` = the pin's terminal part number, or not known). An end not
  listed is bare: the builder terminates it.
- `trimToMm` (v0.1.3, optional, #16, written only when typed): the length a placed pre-made
  lead with a bare end is trimmed to (staggered splices, long leads); absent = the length its
  route needs. Ignored on other wires. Older versions keep it and ignore it.
- `leadA` / `leadB` (schema 3, optional, default `auto`, written only when not `auto`):
  `left` | `right`, the lead of the splice or free end at that end the wire leaves from on
  the schematic (the item's own left/right). `auto`: a splice wire meets the dot, a free end
  wire the lead facing the wire's other end. On a pin (v0.1.4, #30; ignored
  by earlier versions): the side of the connector the wire leaves from, `auto` = the side facing
  the wire's other end. Ignored where the connector's `schematicPinSide` is `left` or `right`.
- `schematicRouteStyle` (v0.1.2, optional, `square` | `45` | `direct`, default `square`,
  written only when not `square`): how the wire is drawn on the schematic: horizontal and
  vertical legs with rounded corners, the same with 45-degree corners, or straight between
  its leads. Any style goes around connector boxes in its way. Additive (no schema bump).

## `cables.json`

Schema 4. Each cable groups existing wires that run together: twisted, shielded, both, or a
bought multi-conductor cable. Every conductor stays an ordinary wire in `wires.json`, with
its own ends.

```json
[
  {
    "id": "cb1",
    "label": "CAN",
    "wireIds": ["w1", "w2"],
    "twisted": true,
    "layLengthMm": 25.4,
    "shieldWireId": "w3",
    "source": "built",
    "partNumber": "",
    "jacketOdMm": 4.2,
    "shieldPartNumber": "",
    "notes": ""
  }
]
```

- `wireIds`: the conductors, each once: at least two, or one in a coax or with a `shieldWireId`
  (schema 6). A wire may be a conductor of several
  cables (for example two twisted pairs, each a cable, plus an overall shielded cable holding
  all four wires).
- `twisted`: default `true`. `layLengthMm` (optional): length of one full twist, printed only.
- `shieldWireId`: the shield (braid or foil) as a wire of its own, so each of its ends can go
  to a pin, splice, eyelet or bare end. `""` = not shielded. A shield wire belongs to one
  cable only and is never a conductor of any cable.
- `coax` (schema 6, optional, written only when `true`): a coax, the one wire its center. Always
  `bought` and not `twisted`. `impedanceOhm` (optional): its impedance; else the library's
  `coaxParts` entry for `partNumber` gives it, and the outer diameter when `jacketOdMm` is missing.
- `source`: `built` (loose wires twisted / shielded by the builder) | `bought` (a ready-made
  cable). `partNumber` and `jacketOdMm` (optional, outer diameter) describe a bought cable;
  `shieldPartNumber` the braid or foil of a built one.
- Loading refuses a cable with too few wires, a coax that is not as above, a missing or repeated wire, or a shield
  that breaks the rules above. Deleting a wire removes it from its cables; a cable left with
  fewer than two conductors is deleted, unless it is a coax or has a shield.

## `splices.json`

```json
[ { "id": "sp1", "label": "S1", "partNumber": "" } ]
```

- `symbol` (schema 3, optional, default `none`, written only when set): `ground` |
  `chassisGround` | `power`, drawn on the schematic only so a ground or supply point stands
  out. The splice itself (layout, BOM) does not change. Unknown values are refused.
- `points` (optional, written only when set; v0.1.3, no schema bump): the numbered connection
  points, in order (point 1 first; the array's length is the connection count), e.g.
  `[{"wire": "w2"}, {"circuit": "IGN"}, {}]`. `wire` (optional): the wire landed on that point;
  `circuit` (optional, spare points only): the circuit planned for it. Both keys are written
  only when set. Absent: one point per wire, in wire order. On reading, the list is matched to
  the wires really on the item: a `wire` that no longer ends there (deleted or moved; not an
  error) leaves the point spare, and wires no point names fill spare points without `circuit`
  first, then get points at the end. Older versions keep the key unchanged on save (unknown
  keys are preserved).
- `covering` (v0.1.3, optional, written only when the splice has one; no schema bump): what
  goes over the splice, e.g. `{"kind": "heatShrink", "lengthMm": 25.4, "autoPick":
  "adhesiveLined"}`. `kind`: `heatShrink` | `tape` | `other` (unknown values are refused);
  absent = none. `sleevingId` (written only when set): a library sleeving entry; for heat
  shrink, absent = Auto (the smallest heat shrink that goes over the wires at the splice and
  grips them when shrunk). `text` (written only when set): what to use, as typed, when no
  library part is chosen. `lengthMm`: one piece per splice. `autoPick` (heat shrink Auto
  only, written only when not `either`): `adhesiveLined` | `standard`, which heat shrink Auto
  may pick. Older versions keep the key unchanged on save. The library part it uses (for Auto,
  the one picked when saving) is embedded in `library.json`.
- `bodyDiameterMm`, `bodyLengthMm` (v0.1.3, optional, written only when set; no schema bump):
  the size of the splice itself. Heat shrink smaller than either is a warning. Absent: the
  library's `spliceParts` entry for `partNumber` gives it.
- `buildUp` (v0.1.4, #47, optional, written only when `true`; no schema bump): spare strands are
  crimped in with wires too small for the splice, so they are not reported as too small.

## `freeEnds.json`

A wire end that is not on a connector or splice. Placed on the schematic on its own; one or
more wires end on it.

```json
[ { "id": "fe1", "kind": "ringTerminal", "label": "GND", "terminalPartNumber": "RING-M6" } ]
```

- `kind`: `flyingLead` | `eyelet` | `ringTerminal` | `bare` | `cut` (schema 3: where a wire
  was cut, e.g. a factory wire cut to splice in an add-on; never counted in the BOM).
- `symbol` (schema 3, optional): as on splices. With `power` the `label` names the supply,
  e.g. `"12V+"`.
- `pairedCutId` (schema 3, optional, `cut` ends only, written only when set): id of the other
  cut end of the same cut (both ends share one layout point). Must name an existing free end.
  Absent for cuts made before v0.1.1's pairing; such cut ends are joined by hand.
- `points` (optional): connection points, as on splices.

## `layout.json`

```json
{
  "nodes": [
    { "id": "n1", "position": { "x": 0, "y": 0 }, "refId": "c-ecu", "type": "connector" }
  ],
  "segments": [
    {
      "id": "seg1", "label": "", "lengthMm": 250, "nodeA": "n1", "nodeB": "n2",
      "sleevingCoverage": "full", "sleevingId": "", "bend": { "x": 0.5, "y": 0.25 }
    }
  ],
  "accessories": [
    {
      "coverLengthMm": 38.1, "coverSleevingId": "seed-hs2-3-8", "id": "acc1", "kind": "label",
      "notes": "", "offsetMm": 50.8, "partNumber": "LBL-1", "segmentId": "seg1", "text": "ECU-A"
    }
  ],
  "notes": [
    { "id": "note1", "position": { "x": -40, "y": 120 }, "text": "Signal is blue, not yellow" }
  ]
}
```

- Node `type`: `connector` | `branch` | `splice` | `flyingLead` | `eyelet`. `refId` is the
  connector id (`connector`), splice id (`splice`), or free end id (`flyingLead`, `eyelet`;
  eyelet is also used for ring terminals). `branch`
  nodes have no reference. Any node may have an empty `refId` (unassigned).
- `sharedRefIds` (optional, `splice`, `flyingLead` and `eyelet` nodes only): further splice
  or free end ids at the same point in the loom as the node's own `refId`: splices side by
  side (the same distance from a connector), or the two cut ends of a cut wire. Written only
  when non-empty. The node must have a non-empty `refId`. Files written before v0.1.1 name
  this list `sharedSpliceIds` (splice ids only); it is still read.
- At most one node may reference the same item (through `refId` or `sharedSpliceIds`).
- `labelOffset` (optional, `{ "x", "y" }`, drawing only; from 0.1.4): where the user dragged the
  node's name and the distance under it: the middle of that text, from `position`. Without it the
  text is placed beside the symbol. Older versions keep it and ignore it.
- `position` is for drawing only. `lengthMm` is the entered branch length and is
  authoritative.
- `sleevingCoverage`: only `full` in schema 1.
- `addOnSleeving` (optional, default `false`, written only when `true`): on a segment that
  carries only factory wires, the sleeving is added by this build (e.g. over a cut and splice
  into the factory harness) and counts in the BOM. Without it such a segment's sleeving is
  taken to be the factory harness's own and left out. Older versions keep the key unread.
- `bend` (optional, drawing only): the segment is drawn as a quadratic Bezier curve whose
  control point is `A + x * (B - A) + y * n`, where A and B are the positions of `nodeA`
  and `nodeB` and `n = (-(B - A).y, (B - A).x)` (B - A turned 90 degrees). Being relative
  to the ends, the curve follows when the nodes move. Absent = straight. `{ "x": 0.5,
  "y": 0 }` is also straight. It does not affect `lengthMm`.
- `protectionLayers` (schema 5, optional, written only when not empty): more sleeving over the
  segment's `sleevingId`, inside to outside:
  `{ "id", "sleevingId", "lengthMm"?, "offsetMm"?, "fromNodeB"?, "underMm"?, "cutLengthMm"?,
  "cutLengthReason"? }`. The layer covers `lengthMm` (absent: to the other end) starting
  `offsetMm` (default 0) from `nodeA`, or from `nodeB` when `fromNodeB` is `true`. `underMm`
  is a measured diameter under the layer for its fit check (absent: the bundle diameter).
  `cutLengthMm` (with an optional `cutLengthReason`) is the length to cut before waste when it
  is not the covered length. Ids are unique within the segment; unknown keys are kept.
  Counted in the BOM sleeving totals by the same rule as the segment's sleeving
  (`addOnSleeving`).
- `notes` (optional): free text on the layout canvas: `{ "id", "text", "position" }`.
  `position` is the top left of the text; drawing only. Note ids are unique across
  `layout.json` and `schematic.json`. `flag` (optional, v0.1.3, layout notes only, written
  only when `true`; no schema bump): a numbered flag note, drawn as its number in a square at
  `position` with its text listed in the printed Notes box. Numbers are not stored: flag notes
  are numbered 1, 2, ... in the order of this array. Older versions show it as a plain note.
  `pointsAt` (optional, v0.1.4, flag notes only, written only when not empty; no schema
  bump): ids of what the note points at: connectors, splices, free ends, layout nodes (branch
  points), segments and accessories. The square has a line to the first one placed in the
  layout and moves with it (not with a segment or accessory); each other one gets its own square
  with the same number at the same distance from it (not stored). v0.1.3 shows an ordinary flag
  note and keeps the ids; ids of things that are gone are dropped on load. Test builds of 0.1.4
  wrote `connectorIds` (connectors only); it is still read.
- `bend` and `notes` (here and in `schematic.json`) were added without a `schemaVersion`
  change: files without them load as before.
- `accessories` (schema 3): things fitted along the loom and counted in the BOM. `kind`:
  `label` (an identification label; `text` is what is printed on it, `coverSleevingId` +
  `coverLengthMm` an optional protective cover such as clear heat shrink, counted in the
  sleeving totals) or `tie` (zip tie / strain relief; no cover). Each sits on `segmentId`,
  `offsetMm` from the segment's `nodeA` along its entered length. `partNumber`, `notes` free
  text. The segment must exist.

## `schematic.json`

Presentation only: where items sit on the schematic canvas.

```json
{
  "placements": {
    "c-ecu":   { "collapsed": false, "maxVisibleRows": 40, "x": 0, "y": 0 },
    "sp1":     { "collapsed": false, "maxVisibleRows": 0, "x": 420, "y": 160 },
    "fe1":     { "collapsed": false, "maxVisibleRows": 0, "x": 700, "y": 80 },
    "w4":      { "collapsed": false, "maxVisibleRows": 0, "x": 520, "y": 0 }
  }
}
```

- Keys are connector, splice or free end ids.
- A key that is a wire id holds a dragged wire route: `x` is the scene x of the wire's
  vertical run (`y`, `collapsed` and `maxVisibleRows` are unused). Wires without one route
  their vertical run halfway between the ends. Older versions drop these entries on load,
  so the file stays readable; no `schemaVersion` change.
- `maxVisibleRows`: connector rows shown before the box scrolls; `0` shows all rows.
- `sheets` (optional): the schematic's sheets (pages), in order:
  `[ { "id": "sheet1", "name": "Engine" }, { "id": "k3f9", "name": "" } ]`. An empty
  `name` displays as "Sheet N" by position. Missing or empty means one sheet with id
  `sheet1`. Sheet ids must be unique. Each sheet has its own canvas coordinates.
- `sheet` (optional, on connector, splice and free end placements and on schematic notes):
  the id of the sheet the item is on. Missing, empty or an id that names no sheet means the
  first sheet (unknown ids are cleared on load). Wire route placements have none: a wire is
  drawn on the sheets of its ends, and as a lead to an off-sheet tag where they differ.
- `alsoOn` (optional, on connector, splice and free end placements): further sheets the
  same item is shown on, with its position on each: `{ "k3f9": { "x": 0, "y": 40 } }`. The
  item stays one item (one connector or splice in the layout and BOM); `x`/`y`/`sheet` are
  its home sheet. Entries naming no sheet, or the home sheet, are dropped on load.
- A key `<wire id>#sheet` holds the sheets a wire is shown on: `sheet` (the one it was
  drawn on) plus `alsoOn` keys for further sheets (their `x`/`y` are unused). It stays one
  wire. It is drawn in full on each of those sheets that shows both its ends; without any,
  on the first sheet (in order) showing both; else as a lead to an off-sheet tag at each
  end. Dropped on load when the wire or its `sheet` is gone.
- A dragged wire route (key = wire id) is kept per sheet the same way: `x` on its `sheet`,
  `alsoOn` for the others.
- `sheets`, `sheet`, `alsoOn` and `#sheet` keys were added without a `schemaVersion` change: older files load as one
  sheet, and older versions keep the keys but draw every sheet on one canvas.
- `shownPins` (optional, v0.1.2, connector placements): the pins shown on a sheet, for
  connectors too large to show whole on one page: `{ "sheet1": ["p1", "p2"], "k3f9": ["p61"] }`
  (sheet id -> pin ids). A sheet the connector is on without an entry shows every pin. A
  wire's pin end counts as shown on a sheet only if its pin is listed there, so the wire is
  drawn in full on a sheet showing both its ends and gets off-sheet tags otherwise (a pin
  shown on no sheet is tagged on the connector's home sheet). Pin ids the connector lacks are
  ignored; entries for sheets the connector is not on are dropped on load. Added without a
  `schemaVersion` change: older versions keep the key and show every pin.
- `notes` (optional): free text on the schematic canvas, same shape as the layout notes:
  `[ { "id": "note2", "position": { "x": 500, "y": -80 }, "text": "Check ECU pinout" } ]`.
- `frame` (schema 3, optional, schematic notes only): `{ "width": 320, "height": 200 }`
  makes the note an outline, e.g. around the connectors of one assembly: a dashed box of
  that size from `position`, with `text` as its title (may be empty). Both sizes must be
  greater than zero. Older versions keep the key and draw the title as a plain note.
- Items without a placement are laid out automatically when the file is opened.
- Placements whose item no longer exists are dropped on load.

## `library.json`

The wire types, sleeving and connector parts the harness references, copied from the user's parts library
on every save so the file opens the same on another machine. The same format is used for
the per-user library file (`library.json` in the app data folder) and for shared parts
libraries (v0.1.3): each folder listed in Preferences > Parts libraries holds one
`library.json` in this format (D7-3: one file per folder; other files there are ignored).
The app reads every listed folder and writes only the one chosen under "Save my edits to";
the folder list and that choice are app settings, not stored in `.tbh` files. A folder
can be a git checkout: the app never runs git, so pull and commit outside it, then use
File > Reload Parts Libraries. A save re-reads the file first: if it changed since it was
read, only the entries edited here are written over what it holds now. If the folder is
missing, nothing is written and no folder is created.

**Prices (v0.1.4, #7).** The per-user and shared library files may hold `prices` (optional, no
schema bump), what parts cost the user. **A normal save never writes them to the `library.json` inside a
`.tbh` file**; only *Save Copy for Sharing* does, if asked to, for the parts the harness uses. The
reader's app shows those before the reader's own. Each entry:

| Key | Meaning |
| --- | --- |
| `for` | `part`, `wire`, `cable`, `sleeving` or `item`; entries of any other kind are skipped |
| `key` | `part`: part number. `wire`: wire type id, `\|`, gauge (`txl\|18 AWG`). `sleeving`: sleeving id. `item`: the description of an other item without a part number |
| `price` | For one piece, or for one meter of wire, cable or sleeving, in the user's own currency (the sign is an app setting). Never negative |
| `minQuantity` | The price is for buying at least this many; written only when over 1 |
| `date` | ISO date it was typed or imported, if known |

v0.1.3 ignores the key, and drops the prices if it saves the same library file.

**Devices (v0.1.4, #31).** A device the user saved or imported is a `.json` file in a `devices` folder
beside a parts library (`<app data>/devices/` for the personal library, `<folder>/devices/` for a
shared one), named after its `id`. The format is that of the built-in ones, described in
`resources/device-library/README.md`, except that `source` is optional. `group` (how the
list is sorted) may be left out: files saved before it was added get the usual one of their `kind`. Nothing in a harness file refers
to a device: placing one makes ordinary connectors.

**Assemblies (v0.1.3, #13).** An assembly is an ordinary `.tbh` file in this format, kept in
an `assemblies` folder beside a parts library (`<app data>/assemblies/` for the personal
library, `<folder>/assemblies/` for a shared one), named after the assembly. It holds only the
saved connectors, splices and free ends, the wires between them, their cables and schematic
placements; `harness.json` `info.name` and `info.description` name and describe it, and its
`library.json` embeds the parts it uses. No new keys, no schema change. Inserting copies it
with new ids; embedded parts the user's libraries lack are added to the drawing's own
`library.json`.

```json
{
  "sleevings": [
    {
      "approximate": true, "family": "PET expandable braid", "id": "seed-pet-1-4",
      "innerDiameterMm": 6.4, "kind": "braided", "sizeLabel": "1/4 in"
    },
    {
      "approximate": true, "family": "Heat shrink 2:1", "id": "seed-hs2-1-4",
      "innerDiameterMm": 6.4, "kind": "heatShrink", "recoveredDiameterMm": 3.2, "sizeLabel": "1/4 in"
    }
  ],
  "wireTypes": [
    {
      "approximate": true, "id": "seed-gxl", "name": "GXL",
      "outerDiameters": [ { "gauge": { "system": "awg", "value": 18 }, "odMm": 2.06 } ]
    }
  ]
}
```

- Wires reference a wire type by `wireTypeId`; segments reference sleeving by `sleevingId`.
- `kind`: `braided` | `splitLoom` | `heatShrink` | `other`. `recoveredDiameterMm` is only
  meaningful for heat shrink and is omitted otherwise.
- `adhesiveLined` (v0.1.3, optional, heat shrink, written only when `true`): lined with
  adhesive. A splice covering set to Auto picks from these, from the others, or from either
  (its `autoPick`). Older versions keep the key.
- `expands` (v0.1.2, optional, braided only): `false` = braid of a fixed size that does not
  expand (e.g. nylon multifilament; "Braided, non-expanding" in the app), written only then.
  Missing = expandable. Kept out of `kind` so older versions still read the entry (as braid);
  no schema bump.
- `approximate: true` marks shipped seed values the user has not verified; the app labels
  them as approximate.
- When opening, the embedded entries win for ids present in both (since v0.1.4; before, the user's
  own library did), so a harness comes out the same on every computer. A `viewImage` or `tools` the
  embedded entry lacks is taken from the user's. Automatic choices (heat shrink on splices, ident
  markers) take embedded entries first. Entries changed in the user's library while the harness is
  open replace the embedded ones.

### Connector parts (`connectorParts`, `pinParts`; v0.1.1)

```json
{
  "connectorParts": [
    {
      "approximate": true, "cavityLabels": ["1", "2"], "description": "2-way receptacle",
      "family": "Deutsch DT", "gender": "male", "manufacturer": "Deutsch",
      "partNumber": "DT04-2P", "plugs": ["114017"], "seals": [], "terminals": ["0460-202-16141"]
    }
  ],
  "pinParts": [
    {
      "approximate": true, "description": "Size 16 pin", "insulationMaxMm": 3.0,
      "insulationMinMm": 1.35, "kind": "terminal", "manufacturer": "Deutsch",
      "partNumber": "0460-202-16141",
      "wireMax": { "system": "awg", "value": 14 }, "wireMin": { "system": "awg", "value": 16 }
    }
  ]
}
```

(Example values for the format only, not verified part data.)

- Connector parts are identified by `partNumber`, unique per list; pin parts by `kind`
  (`terminal` | `seal` | `plug`) plus `partNumber`. Connectors and pins refer to them by the
  part numbers they store (`partNumber`, `terminalPartNumber`, `sealPartNumber`,
  `plugPartNumber`, free end `terminalPartNumber`); those are what is embedded on save.
- `cavityLabels`: one per cavity, in order. `terminals` / `seals` / `plugs`: part numbers made
  for this housing.
- `cavitySizes` (optional, v0.1.2): the contact size each cavity takes, in `cavityLabels`
  order, for housings that mix sizes (Deutsch HDP, MIL-DTL-38999): `["20", "20", "16"]`. An
  empty string, a missing entry or a missing key means not specified. Entries beyond the
  cavities are dropped on load. Omitted when no cavity has a size.
- `accessories` (optional, v0.1.3, connector parts; no schema bump): parts every connector of
  the housing needs besides its cavity parts, e.g.
  `[{"name": "Wedgelock", "partNumber": "W2S"}, {"name": "TPA", "partNumber": "T1", "quantity": 2}]`.
  `name` is free text (wedgelock, TPA, CPA, cover...); `quantity` (whole number from 1) is
  written only when it is not 1. The BOM counts each accessory `quantity` times per connector of
  the housing (factory connectors excepted). Omitted when there are none; files and libraries
  without the key have none. Older versions keep the key unchanged on save.
- `viewImage` (optional, v0.1.4, connector parts, #28; no schema bump): the housing's picture, the
  bytes of a PNG, JPEG or SVG file in base64. The app stores at most 512 KB, bitmaps at most 1200
  pixels on the longer side. A picture that cannot be read is left out of the drawing, not an
  error. Omitted when there is none. Older versions keep it. With it, `viewImageScale` (whole
  percent above 0, #28): how large it prints on the Connector Views sheet, 100 = the size pictures
  print at by themselves. Omitted at 100, or without a picture.
- `layoutImage` (optional, v0.1.4, connector parts, #35; no schema bump): the picture the layout
  shows for the housing, stored as `viewImage`. With it, `layoutImageSize`: its longer side in
  scene units (10 = one grid square), and `layoutImageWires` (`bottom` | `left` | `top` | `right`):
  the side of the picture the wires leave from. All omitted when there is no picture.
- `impedanceOhm`, `coaxCables` (optional, schema 6, connector parts, #34): an RF connector's
  impedance, and the part numbers of the coax it is made for. Both only checked against, never
  counted. Omitted when not given.
- `tools` (optional, v0.1.4, pin parts, #27; no schema bump): the shop's tools for the part, e.g.
  `{ "crimper": "AF8", "locator": "TH474", "extraction": "0411-204-1605", "insertion": "..." }`, all
  free text, each written only when given. Omitted when there are none. Older versions keep it.
- `lines` (optional, schema 6, terminals, #34): the names of the lines the contact carries, e.g.
  `["Center", "Shield"]`; a pin it is put on gets a pin for each. Omitted for an ordinary contact.
- `contactSize` (optional, v0.1.2, pin parts): the contact size the part is made for, e.g.
  `"16"` or `"22D"`. Omitted when not specified (fits any cavity). Sizes compare ignoring case,
  spaces and a leading "size" ("Size 16" = "16"). Since v0.1.3 a part that fits several sizes
  lists them separated by commas, semicolons or slashes (`"12, 16"`) and fits a cavity of any
  of them; v0.1.2 reads such text as one unknown size (it offers the part for no sized cavity
  and reports it as the wrong size) but keeps it on save. The pin table offers a cavity only the
  housing's parts of its size (or of no stated size), and a part of another size is reported
  as a part problem. Both keys were added without a `schemaVersion` change; older versions
  keep them.
- `wireMin` / `wireMax`: conductor sizes the terminal takes (AWG or mm2; either order).
  `insulationMinMm` / `insulationMaxMm`: insulation outer diameter range. Each is omitted
  when not specified.
- `wireMinMm2` / `wireMaxMm2` (numbers, v0.1.3, optional): the mm2 rating of a terminal
  rated in both units, when `wireMin` / `wireMax` are AWG (e.g. TE 0460-202-16141:
  20-16 AWG and 0.5-1.5 mm2; the two ranges are not the same cross-section). Written only
  when given. An AWG wire is checked against the AWG range and a mm2 wire against the mm2
  range; a part rated in one unit only takes wires of the other at their standard
  equivalent (nearest even AWG: 0.75 and 1.0 mm2 = 18, 1.5 = 16, 2.5 = 14 AWG). No
  `schemaVersion` change; older versions keep the keys and check by cross-section.
- Older readers ignore these keys; files using them are schema 3.

### Boots (`bootParts`; v0.1.2)

```json
{
  "bootParts": [
    {
      "adhesive": "none", "approximate": false, "connectors": ["DT06-4S"],
      "description": "Straight boot", "family": "Example boots", "kind": "straight",
      "manufacturer": "Example Co", "material": "Polyolefin",
      "openings": [
        { "expandedMm": 25.4, "label": "A", "recoveredMm": 11.4 },
        { "expandedMm": 12.7, "label": "B", "recoveredMm": 4.3 }
      ],
      "partNumber": "EXAMPLE-B1"
    }
  ]
}
```

(Example values for the format only.)

- Optional; written only when the library has boots, so older versions read the file as
  before (they ignore the key, and an older version that saves the user library drops it).
  No schema bump.
- Identified by `partNumber`, unique in the list. Connectors refer to one by
  `bootPartNumber`; boots used by the harness are embedded on save.
- `kind`: `straight` | `45` | `90` (connector boots, and `inline`: 2 openings), `t` | `y`
  (3 openings), `multiLeg` (4 or more).
- `openings`: in drawing order, labels unique (case ignored). `expandedMm` is the inside
  diameter as supplied, `recoveredMm` fully shrunk (not above `expandedMm`); both optional.
  On a connector boot the first opening goes on the connector and the last one grips the
  wires: the app warns when the bundle of the connector's wires (`calc::bundleDiameter`) is
  larger than its expanded diameter or smaller than its recovered one (2 % allowance), and
  when `connectors` is not empty and does not list the connector's housing.

### Ident markers (`identParts`; v0.1.4, #29)

```json
{
  "identParts": [
    {
      "approximate": false, "color": "RED", "description": "Ident marker 2", "digit": 2,
      "family": "Example kit", "manufacturer": "Example Co", "partNumber": "EXAMPLE-I2",
      "size": "1/8 in", "wireMaxMm": 2.1, "wireMinMm": 1.4
    }
  ]
}
```

(Example values for the format only; not a real kit.)

- Optional; written only when the library has some. No schema bump: older versions ignore the
  key, and an older version that saves the user library drops it.
- Identified by `digit` and `partNumber` together, so one kit number may cover several digits.
- `digit`: 0 to 9, required. `color`: a color code or `#rrggbb`; empty = the digit's usual
  color (0 BLK, 1 BRN, 2 RED, 3 ORN, 4 YEL, 5 GRN, 6 BLU, 7 VIO, 8 GRY, 9 WHT).
- `wireMinMm` / `wireMaxMm`: the insulation diameters it goes on, both optional. A wire's marker
  is the first one listed for its digit whose range takes the wire; an `approximate` one is used
  only where no other takes it.
- Markers used by the harness are embedded on save.

### Coax cables (`coaxParts`; v0.1.4, #34)

```json
{
  "coaxParts": [
    {
      "approximate": true, "centerGauge": { "system": "awg", "value": 20 }, "description": "Example",
      "impedanceOhm": 50, "manufacturer": "", "outerDiameterMm": 4.95, "partNumber": "EXAMPLE-COAX"
    }
  ]
}
```

- Optional; written only when the library has some. Identified by `partNumber`, in any case.
- `impedanceOhm`, `outerDiameterMm` (over the jacket) and `centerGauge` are optional.
- The coaxes the harness uses are embedded on save.

### Splices (`spliceParts`; v0.1.4, #47)

```json
{
  "spliceParts": [
    {
      "approximate": true, "crimper": "", "description": "Example", "lengthMm": 15, "manufacturer": "",
      "outerDiameterMm": 3.2, "partNumber": "EXAMPLE-SPLICE", "style": "butt",
      "wireMax": { "system": "awg", "value": 18 }, "wireMin": { "system": "awg", "value": 22 }
    }
  ]
}
```

- Optional; written only when the library has some. Identified by `partNumber`.
- `style`: `butt` (each end takes `wireMin` to `wireMax`) | `parallel` (one barrel: all its wires
  together do).
- `wireMin` / `wireMax`, `wireMinMm2` / `wireMaxMm2` are as for `pinParts`; they and the splice's own
  `outerDiameterMm` and `lengthMm` are optional.
- The splices the harness uses are embedded on save.

## `bom.json`

Only the rows the user adds by hand are stored; wire, sleeving and part lines are generated
from the model every time.

```json
{
  "extras": [
    { "description": "Cloth tape, 19 mm", "id": "x1", "notes": "", "partNumber": "TAPE-19",
      "quantity": 2.5, "unit": "roll" }
  ]
}
```

## `progress.json`

Bench progress, not design data: the wires ticked off on the BOM Cut List tab, in the order
they were ticked. Written only while at least one wire is ticked. Ticking is not undoable
but marks the file changed.

```json
{
  "cutWires": [
    { "wireId": "w3" },
    { "cutMm": 812.8, "wireId": "w1" }
  ]
}
```

- `cutMm`: the wire's cut length when it was ticked; omitted if it had none (not routed).
  When the cut length differs now, the Cut List flags the wire.
- Entries for wires that do not exist, and repeated wires (the first is kept), are dropped
  on load and on save rather than refused. A missing `wireId` is refused.
- Added in v0.1.2 without a schema bump: older versions keep the entry byte-for-byte, and
  marks they leave behind for wires they removed are dropped on the next load.

## Schema changes

Bump `kSchemaVersion` and add a `migrate_vN_to_vN+1` step to `src/core/io/Migrations.cpp`
for every change older readers cannot handle. Files with a newer schema than the build
supports are refused, never silently downgraded.


### History

- **2**: free ends became entities in `freeEnds.json`. In schema 1 a wire end held the free
  end itself (`{ "type": "free", "kind", "label", "terminalPartNumber" }`), and its schematic
  placement and layout node used the key `<wireId>/a` or `<wireId>/b`. The 1 to 2 migration
  gives each such end an id, moves it to `freeEnds.json`, and rewrites the wire end, the
  placement key and the layout `refId`.
- **3** (v0.1.1): pins gained `plugPartNumber`. Schema 2 files kept a cavity plug's part
  number in `sealPartNumber`; the 2 to 3 migration moves it to `plugPartNumber` on pins with
  `isCavityPlug` and clears the seal. Wires gained `circuitId`; the migration numbers
  wires without one C001, C002, ... in file order. Other v0.1.1 schema additions also go in
  schema 3: `factory` on connectors and wires, the `cut` free end kind, wire
  `leadA`/`leadB`, splice and free end `symbol`, cut end `pairedCutId` and schematic note `frame` (no migration;
  absent means not factory, `auto` leads, no symbol and a plain note).
- **4** (v0.1.1): `cables.json` (twisted / shielded cables). Nothing to migrate; the bump
  keeps older versions, which would carry `cables.json` along unread, from editing its wires
  away. Wires no longer write `conductorKind`.
- **5** (v0.1.2): `protectionLayers` on layout segments. Nothing to migrate; the bump keeps
  older versions, which would keep the layers unread, from printing a BOM without their
  sleeving and from dropping the library entries they use on save.
- **6** (v0.1.4): cables of one wire (`coax`, shielded wires), pin `contact`, and contacts with
  several lines (pin `line`, `sameContact`). Nothing to migrate;
  the bump keeps older versions from calling a coax file damaged, and from asking for terminals on
  shells.

## Parts CSV import (Parts Library > Import Parts CSV...)

Not part of `.tbh` files: a spreadsheet format for adding connector parts to the user's
library (`src/core/io/PartsCsv.h`). One row per part; the first line names the columns, in
any order (case and anything in parentheses ignored; unknown columns ignored). Comma or
semicolon separated, quotes allowed, UTF-8. *Save CSV Template...* writes an example.

| Column | Used for | Value |
|---|---|---|
| Type | all (required) | `housing`, `terminal`, `seal`, `plug`, `boot`, `ident` or `splice` |
| Part number | all (required) | replaces a library entry with the same number (and kind) |
| Manufacturer, Description | all | text |
| Family, Contacts | housings | text; `male`/`pins`, `female`/`sockets` or `none` |
| Cavities | housings (required) | label pattern: `1-12`, `A1-A8, B1-B8` |
| Terminals, Seals, Plugs | housings | part numbers separated by `;` or `,` |
| Wire from, Wire to | terminals, splices | `20 AWG`, `0.5 mm2`; no unit = AWG |
| Insulation min, Insulation max | terminals, seals, ident markers | outer diameter in mm |
| Crimper, Locator, Extraction tool, Insertion tool | terminals, seals, plugs; splices: crimper | text (v0.1.4). Left empty, a replaced part keeps the tools it has |
| Lines | terminals | the lines of a contact that carries several: `"Center, Shield"`, `"1-8, Shield"` (quoted; v0.1.4). Left empty, a replaced part keeps those it has |
| Digit, Color, Size | ident markers | the digit, 0 to 9 (required); a color code such as `RED`; text (v0.1.4) |
| Splice style | splices | `butt` (default) or `parallel` (v0.1.4) |
| Outer diameter, Length | splices | the splice's own size in mm (v0.1.4) |
| Boot kind | boots | `straight` (default), `45`, `90`, `t`, `y`, `multi-leg` or `inline` |
| Material, Adhesive | boots | text |
| Openings | boots | `label expanded/recovered` per opening in mm, separated by `;`, connector end first: `A 25.4/11.4; B 12.7/4.3`; sizes may be left out (`A; B`) |
| Fits connectors | boots | housing part numbers separated by `;` or `,` |

Boot rows are `Type` `boot`; Family and Description apply to them too. In a semicolon
separated file, quote the Openings cell.

Rows with a problem are skipped and listed by line number. Imported parts are not marked
approximate.

### Suppliers' files (v0.1.4, #7)

A CSV without the columns above is read as a supplier's table (`src/core/io/SupplierCsv.h`),
such as a search result downloaded from DigiKey or Mouser. Columns are recognized by header, or
chosen by the user and remembered in the settings (`supplierImport/columns`). Cells such as
`="20 AWG"` are unwrapped and `-` counts as empty. New parts are marked approximate; parts in the
library only get blank fields filled. The supplier's own part numbers, prices and stock are not
kept.
