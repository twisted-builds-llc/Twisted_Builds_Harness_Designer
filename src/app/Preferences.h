// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "calc/WireLength.h"
#include "model/Harness.h"

// Per-user application preferences, persisted in QSettings.
namespace tbh::app::preferences {

// Units given to newly created harnesses. Default: inches.
Units defaultUnits();
void setDefaultUnits(Units units);

// Minutes between autosaves of unsaved changes; 0 turns autosave off. Default: 2.
int autosaveMinutes();
void setAutosaveMinutes(int minutes);

// Extra input that pans the schematic and layout canvases. A middle-button drag always pans.
// Default: middle button only.
enum class PanInput { MiddleDrag, RightDrag, SpaceDrag };
PanInput panInput();
void setPanInput(PanInput input);

// True: the scroll wheel (two-finger scroll on a touchpad) pans the canvas and Ctrl+wheel
// zooms. False: the wheel zooms. Default: false.
bool wheelPans();
void setWheelPans(bool pans);

// True: while circuit text is typed (schematic pin cells, pin table), a list suggests
// circuitSuggestionDefaults() plus the circuit texts and wire names already in the harness.
// Default: false.
bool circuitSuggestions();
void setCircuitSuggestions(bool on);
// True: the Project, Properties and Problems panels are shown every time the application
// starts. False: they are shown or hidden as they were when it last closed. Default: false.
bool alwaysShowPanels();
void setAlwaysShowPanels(bool on);

// True: terminals, seals and plugs from the parts library are checked against their wires
// and housing, and misfits are marked in the pin table, on the schematic and in the Problems
// panel. Default: true.
bool checkParts();
void setCheckParts(bool on);

// Phase 11 (#14): a newly drawn schematic wire whose vertical run would lie on another
// wire's run is moved this many grid steps away from it; 0 = off (drawn halfway between
// its ends, on top of the other). Kept within 0..kMaxNewWireSpacing. Default: 1.
inline constexpr int kMaxNewWireSpacing = 10;
int newWireSpacing();
void setNewWireSpacing(int steps);

// #29: the most ident markers per wire end in a new harness (Settings::maxIdents), 1 to
// kMaxIdentsPerEnd. Default: 3.
int maxIdents();
void setMaxIdents(int count);

// How wire colors show in the BOM Wire and Cut List tables: not at all (text only), a
// swatch of the base color with its stripe beside the color text, or the swatch plus each
// row tinted with the base color. Default: swatch.
enum class WireColorDisplay { Off, Swatch, TintedRows };
WireColorDisplay wireColorDisplay();
void setWireColorDisplay(WireColorDisplay display);

// Text size of the BOM tables, in points; 0 = the application's font size. One size for the
// BOM and one for a BOM in a window of its own (a second screen across
// the bench). Kept within kMinBomTextSize..kMaxBomTextSize (the ends of the sizes the
// pickers offer, ui/TextSizeCombo). Default: 0.
inline constexpr int kMinBomTextSize = 8;
inline constexpr int kMaxBomTextSize = 48;
int bomTextSize();
void setBomTextSize(int points);
int bomWindowTextSize();
void setBomWindowTextSize(int points);

// True: a table column width the user drags is remembered (ui/TableColumns), relative to the
// text size, and the table no longer fits that column to its contents. Default: false.
bool rememberColumnWidths();
void setRememberColumnWidths(bool on);

// Printed in a row at the top of every sheet's title block (build package, cut list, print):
// a company logo image file (PNG or JPEG; empty = none; a file that cannot be read is
// skipped) and up to 3 lines of boilerplate text (company name, address, "Proprietary...").
// Default: empty (no row).
QString titleBlockLogoPath();
void setTitleBlockLogoPath(const QString &path);
QString titleBlockText();
void setTitleBlockText(const QString &text);
// The business using the program: the copyright owner printed for designs without one of
// their own (Harness > Copyright owner). Empty by default (REQUIREMENTS.md R2).
QString companyName();
void setCompanyName(const QString &name);

// Splice covering (Phase 12, Dale): the covering every new splice gets (Add Splice, Replace
// with Splice). Each splice keeps its own copy, so changing this changes no splice. Default:
// heat shrink, Auto, 1 in (25.4 mm), either kind.
SpliceCovering newSpliceCovering();
void setNewSpliceCovering(const SpliceCovering &covering);
// #16 length check (Dale: configurable): warn when a supplied wire crimped at both ends is
// longer than its route needs by more than `percent` of that and at least `minMm`. Default on,
// 20 %, 6 in (152.4 mm).
bool slackWarning();
void setSlackWarning(bool on);
double slackPercent();
void setSlackPercent(double percent);
double slackMinMm();
void setSlackMinMm(double mm);
// The three above, for calc::findProblems().
calc::ProblemOptions problemOptions();
// The quick choices offered first. Default: 12V+, 5V+, GND, Sensor GND, Unused.
QStringList circuitSuggestionDefaults();
void setCircuitSuggestionDefaults(const QStringList &texts);
// What to suggest for circuit text in `harness`: empty when suggestions are off, else the
// defaults, then the texts used in the harness, each text once (ignoring case).
QStringList circuitSuggestionsFor(const Harness &harness);

} // namespace tbh::app::preferences
