// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "calc/Highlight.h"
#include "model/HarnessModel.h"
#include "schematic/SchematicItems.h"
#include "ui/NoteItem.h"

#include <QGraphicsScene>
#include <QHash>
#include <QSet>

namespace tbh::app {

class PartWarnings;
class SelectionModel;
struct Selection;

// Renders the harness model as schematic items and keeps them in sync with model
// signals. Holds no data of its own; editing happens in SchematicView via commands.
class SchematicScene : public QGraphicsScene
{
    Q_OBJECT

public:
    SchematicScene(HarnessModel *model, SelectionModel *selection, QObject *parent = nullptr);
    ~SchematicScene() override;

    HarnessModel *model() const { return m_model; }

    // Shows `warnings` (may be null: none, as on printed sheets) as red marks on connector
    // pin rows and free ends, with the reason as a tooltip.
    void setPartWarnings(PartWarnings *warnings);
    // The part warning shown at a scene point (a marked pin row, connector header or free
    // end); empty if none. The header gives every marked pin's reason.
    QString partWarningAt(const QPointF &scenePos) const;
    // The connection points of the splice or free end at `scenePos` (connectionPointLines()),
    // under its name; empty when there is none or it has no points.
    QString connectionsToolTipAt(const QPointF &scenePos) const;

    bool snapToGrid() const { return m_snap; }
    void setSnapToGrid(bool on) { m_snap = on; }
    // On-screen controls drawn on items (a connector's collapse arrow and pin-count
    // "− N +" box). Shown by default; the printed / exported schematic turns them off.
    // Every connector drawn with all its pin rows, whatever its saved collapsed / limited
    // state, with items below moved down to make room (the printed schematic). The saved
    // placements are unchanged.
    void setAllPinsShown(bool on);
    bool editControlsShown() const { return m_editControls; }
    void setEditControlsShown(bool on)
    {
        m_editControls = on;
        update();
    }
    // The connection points of splices, and of free ends that hold several, listed under them
    // (off by default).
    void setConnectionListsShown(bool on);
    bool connectionListsShown() const { return m_connectionLists; }
    static QPointF snapped(const QPointF &point);

    ConnectorItem *connectorItem(const QString &id) const { return m_connectors.value(id); }
    SpliceItem *spliceItem(const QString &id) const { return m_splices.value(id); }
    WireItem *wireItem(const QString &id) const { return m_wires.value(id); }
    // Phase 11 (#14): for a wire just drawn, the x for its vertical run when the usual one
    // (halfway) lies within `spacing` of another wire's run beside it: an x in steps of
    // `spacing`, between its ends and clear of the other runs, crossing the fewest wires,
    // then the nearest. None when the usual run is clear (or there is no run to place).
    // Wires in `ignore` (laid out after it, see newWireLanes()) are not looked at.
    std::optional<qreal> freeRunX(const QString &wireId, qreal spacing, const QSet<QString> &ignore = {}) const;
    FreeEndItem *freeEndItem(const QString &id) const { return m_freeEnds.value(id); }
    NoteItem *noteItem(const QString &id) const { return m_notes.value(id); }
    CableItem *cableItem(const QString &id) const { return m_cables.value(id); }
    PlacedItem *placedItem(const QString &key) const;

    // The sheet shown. Items on other sheets are hidden; a wire with one end here and the
    // other on another sheet ends in an off-sheet tag. Selecting items that are all on
    // another sheet (e.g. from the layout) switches to their sheet.
    QString currentSheet() const { return m_sheet; }
    void setCurrentSheet(const QString &sheetId);
    // Home sheet of the item with this placement key (connector, splice, free end).
    QString sheetOf(const QString &key) const;
    // True if the item is shown on the current sheet (items can be on several).
    bool isOnCurrentSheet(const QString &key) const;
    // True if this end of the wire is drawn on the current sheet (wire or off-sheet tag).
    bool isEndOnCurrentSheet(const Wire &wire, bool endB) const;

    // Anchor of a wire end (scene coords), facing the wire's other end (or facing right
    // when the other end is on another sheet).
    Anchor endAnchor(const Wire &wire, bool endB) const;
    // Reference point of a wire end used to pick anchor sides.
    QPointF endReference(const WireEnd &end) const;

    // Highlights connector names, and pin rows whose label or circuit text, that contain `text`.
    void setSearchText(const QString &text);
    // A connector whose name matches (`row` -1) or one of its pin rows, on a sheet showing it.
    struct SearchMatch
    {
        QString connectorId;
        int row = -1;
        QString sheetId;
    };
    // Every match on every sheet: in sheet order, then model order, a name before its pins.
    std::vector<SearchMatch> searchMatches() const;

    // Dims everything outside `set`; nullopt turns highlighting off.
    void setHighlight(const std::optional<calc::HighlightSet> &set);

    // Free spot to the right of everything placed so far on `sheetId` (scene coords).
    QPointF nextFreePosition(const QString &sheetId) const;

    // Called by PlacedItem when it moves.
    void itemMoved(PlacedItem *item);
    // Re-routes a wire from the model (anchors and stored route).
    void updateWire(const QString &wireId);

signals:
    void currentSheetChanged(const QString &sheetId);

protected:
    void drawBackground(QPainter *painter, const QRectF &rect) override;
    void helpEvent(QGraphicsSceneHelpEvent *event) override;

private:
    void rebuild();
    void onAdded(EntityKind kind, const QString &id);
    void onChanged(EntityKind kind, const QString &id);
    void onRemoved(EntityKind kind, const QString &id);
    void onPlacementChanged(const QString &key);
    void onSheetsChanged();
    // Shows the items of the current sheet and re-routes every wire.
    void applySheet();
    void applyNoteSheet(NoteItem *item);
    void makeRoomForAllPins();
    void syncSelectionToModel();
    void syncSelectionFromModel();
    void followSelectionSheet(const Selection &selection);

    void addConnector(const Connector &connector);
    void addSplice(const Splice &splice);
    void addFreeEnd(const FreeEnd &end);
    void addWire(const Wire &wire);
    void addNote(const Note &note); // schematic notes only
    void addCable(const Cable &cable);
    void removeCable(const QString &id);
    // Lays a cable's marks out over its conductors as drawn now (and every cable after it,
    // which keeps clear of it: see updateCables()).
    void updateCable(const QString &cableId);
    // Lays one cable out, keeping its bundle and labels clear of those in `laidOut`.
    void layoutCable(const QString &cableId, const std::vector<const CableItem *> &laidOut);
    // Whether a cable draws the wire as part of its bundle.
    bool isBundled(const QString &wireId) const;
    // After a wire moves: every cable, since a bundle keeps off the other wires' lines. In
    // harness order, each keeping clear of the bundles and labels of those before it (two
    // pairs leaving the same splices take different levels and runs), so the result does not
    // depend on which cable changed.
    void updateCables();
    // Marks every cable's shield wire (drawn dotted).
    void applyShieldWires();
    void applyPlacement(PlacedItem *item);
    void indexWire(const Wire &wire);
    void unindexWire(const QString &wireId);
    void updateWiresOf(const QString &key);
    void routeWire(const QString &wireId); // updateWire() without its cables
    // Connector boxes on this sheet that wires keep out of (scene rects, with a margin; boxes
    // other than `ownConnectors` with `extraMargin` more).
    std::vector<QRectF> wireObstacles(const QStringList &ownConnectors = {}, qreal extraMargin = 0) const;
    void recordObstacles(); // remembers every connector's box as wires are routed around it
    // After connector `id` moved, changed size, appeared or went away: re-routes its wires and
    // the other wires that may now cross its box or have a shorter way past where it was.
    void rerouteAround(const QString &connectorId);
    static QStringList endKeys(const Wire &wire);

    // Rewrites the connection lists on the next event loop pass, when shown.
    void scheduleConnectionLists();
    void refreshConnectionLists();
    // Where a circuit list of `size` goes beside `item` (item coordinates): the spot around it
    // that covers the least, connector boxes, other symbols and the lists in `placed` (scene
    // rects) counting most, then wires. Directly below when that is clear.
    QPointF clearListSpot(const PlacedItem *item, const QSizeF &size, const std::vector<QRectF> &placed) const;
    void applyPartWarnings();
    void applyPartWarnings(ConnectorItem *item);
    void applyPartWarnings(FreeEndItem *item);
    void applyPartWarnings(SpliceItem *item);

    HarnessModel *m_model;
    SelectionModel *m_selection;
    PartWarnings *m_partWarnings = nullptr;
    bool m_snap = true;
    bool m_editControls = true;
    bool m_allPins = false;
    bool m_connectionLists = false;
    bool m_listsPending = false;
    bool m_building = false;
    bool m_syncingSelection = false;
    QString m_search;
    QString m_sheet;
    std::optional<calc::HighlightSet> m_highlight;
    void applyHighlight();

    QHash<QString, ConnectorItem *> m_connectors;
    QHash<QString, QRectF> m_obstacleRects; // per connector: its box as wires were last routed around it
    QHash<QString, SpliceItem *> m_splices;
    QHash<QString, WireItem *> m_wires;
    QHash<QString, FreeEndItem *> m_freeEnds;
    QHash<QString, NoteItem *> m_notes;
    QHash<QString, CableItem *> m_cables;
    QMultiHash<QString, QString> m_cablesByWire; // conductor id -> cable id
    QSet<QString> m_autoPlaced; // items without a placement, laid out by nextFreePosition()
    QMultiHash<QString, QString> m_wiresByItem;   // connector/splice/free end id -> wire id
};

} // namespace tbh::app
