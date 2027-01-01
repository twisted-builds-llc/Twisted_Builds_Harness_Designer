# Built-in connectors (unverified)

ECUs, transmission controllers, power boxes, CAN gateways, dashes and sensors, with the plugs a harness
needs for them and the maker's pinout filled in (*Place > Connector Library...*). One JSON file per
device. Every `*.json` file in this folder is built into the program.

**These pinouts are not verified.** They were read from the makers' documents, but a maker changes pins
between hardware revisions and firmware, and reading a drawing can go wrong. The program says so in the
dialog and in the connector's notes. Check against the maker's latest pinout before wiring.

## Where they come from

The first 50 devices come from [Loomwerks](https://github.com/th3cavalry/loomwerks) by th3cavalry, a
wiring harness program built on this one (GPL-3.0-or-later, like this program), with its author's
permission: `web/modules.js` and `web/faces.js` at commit `0c1bb70` (2026-12-31). Each file names the
maker's document the pinout was read from.

Compared pin by pin with the maker's document while adding them (2026-12-31, 431 of 2710 pins):
MoTeC M150, MaxxECU GEN2 RACE, Holley Terminator X, AEM Infinity 506/508 and AiM PDM08 (35-pin plug).
No differences found. The other devices, and the pin layout drawings, were not checked again.

Loomwerks lists the Holley Terminator X and X Max as one device. They are two ECUs, so they are two files here
(split 2027-01-01). Both have J1A and J1B only; their power connectors, and the X Max's throttle and
transmission plugs, are still to be added.

The other 154 devices, and some part numbers and plugs of the first 50, come from pinout spreadsheets
by Kęstutis Česnavičius (Ecumaster, Haltech, Link and AiM; added 2027-01-01). They were converted by a
script and compared with the spreadsheets, **not** with the makers' documents, which each file links.

- Where the spreadsheets and the first 50 describe the same device they agree, except for the Haltech
  Nexus R5: the spreadsheet follows a newer drawing (revision 2.3, January 2026), and so does the file now.
- The factory engine ECUs list only the pins that Ecumaster's plug-and-play adapters use. They are not full
  factory pinouts; their notes say so. A transmission with its controller inside (GM 6L80/6L90) is a factory ECU.
- Haltech and Link give the key shape of their Superseal plugs, or a kit number, but not TE's part number. It
  follows from the key shape. Part numbers known only from a retailer are in the notes, not in `partNumber`.

The GM P01 blue and red and P59 blue and green plugs were entered by Dale Follett from the service manual pages their files link
(added 2027-01-01).

## Adding a device

To use a device of your own, no build is needed: see "Your own devices" in the main README. To ship one
with the program, save it there with *Save to File...*, give it a `source` with a link, and put the
file here under its `id`. Or write one by hand:

1. Copy a file here, for example `motec-m150.json`. Name it after the device's `id`:
   lowercase letters, digits and hyphens.
2. Fill it in (below). Take the pinout from the maker's own document, and link it in `source`.
   Copying text out of a PDF drawing often pairs pins with the wrong function: read the page by eye.
3. Build, and run the `tst_devicesui` test. It names any file with a mistake in it: a missing name, a pin
   listed twice, a pin layout that leaves a pin out.

```json
{
  "id": "acme-box-5",
  "kind": "power",
  "group": "aftermarket-device",
  "manufacturer": "Acme",
  "name": "Box 5 (2024)",
  "shortName": "Box 5",
  "notes": "Anything to know before wiring.",
  "source": { "title": "Box 5 manual, page 12", "url": "https://..." },
  "connectors": [
    {
      "label": "A",
      "description": "Superseal 6-pin",
      "partNumber": "ABC-6",
      "face": {
        "rows": [ "1 2 3", "4 5 6" ],
        "side": "wire", "latch": "top", "source": "the manual's drawing"
      },
      "pins": [
        { "pin": "1", "circuit": "Output 1 (20 A)", "color": "violet/brown" },
        { "pin": "2", "circuit": "N/C" }
      ]
    }
  ],
  "firmware": [ { "name": "V2", "url": "https://...", "pins": { "2": "Output 2" } } ]
}
```

| Key | |
|---|---|
| `id`, `manufacturer`, `name` | Needed. |
| `kind` | `ecu`, `tcu`, `power`, `can`, `dash`, `sensor` or `other`. |
| `group` | Where the list shows it: `aftermarket-ecu`, `aftermarket-device`, `factory-ecu` or `factory-device` (factory sensors and devices). Left out: `aftermarket-ecu` for an `ecu` or `tcu`, else `aftermarket-device`. |
| `shortName` | For connector labels ("Box 5 A"). Left out: `name`. |
| `notes` | Shown in the dialog and put in each connector's notes. Optional. |
| `source` | The document the pinout was read from. `title` and an `https://` `url` are needed. |
| `connectors` | The plugs **on the harness**, not the sockets on the device. |
| `partNumber`, `manufacturer` of a connector | The mating plug's. Leave out what the maker does not give; do not guess. |
| `gender` | `male` or `female`; optional. |
| `pins` | In order. `circuit` is never empty: `N/C` (no connect) for a pin that is not used, and `Not documented` where the maker does not say what it does, since something may be on it. `color` is the wire in the maker's own loom; optional. |
| `face` | Where each pin sits, optional. `rows` top to bottom, `.` for an empty place; shorter rows are centered. `side`: seen from the `wire` side or the `mating` side (the program draws the wire side). `latch`: `top`, `bottom`, `left`, `right`, `ends`, or left out. `source`: whose drawing it is. |
| `picture` | A photo or drawing of the connector, base64, shown when there is no `face`. Optional. |
| `firmware` | Pins that get a function with later firmware. Optional. |
