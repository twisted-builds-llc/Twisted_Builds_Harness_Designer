// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "calc/WireLength.h"
#include "model/Harness.h"
#include "schematic/SchematicItems.h"
#include "ui/CanvasView.h"

#include <map>
#include <optional>

class QGraphicsPathItem;
class QMenu;

namespace tbh::app {

class Document;
class SchematicScene;
class SelectionModel;

// Interactive schematic editor: pan/zoom, wire drawing, inline text editing, clipboard,
// align/distribute. Every change goes through an undo command on the document.
//
// Mouse: drag a connector by its header; drag from a pin row or its lead (the short dash
// on either side) to draw a wire (drop on a pin, a splice, or empty space for a flying
// lead); drag a splice's or free end's lead to start a wire from it; drag a wire sideways to move its
// vertical run (keeps parallel wires apart); double-click text to edit it;
// wheel zooms (over a scrolling connector it scrolls rows; Ctrl+wheel always zooms);
// panning is in CanvasView. The Wire tool also starts wires from anywhere on a splice or free end.
class SchematicView : public CanvasView
{
    Q_OBJECT

public:
    enum class Tool { Select, Wire };

    SchematicView(Document *document, SelectionModel *selection, QWidget *parent = nullptr);

    SchematicScene *schematicScene() const { return m_scene; }

    Tool tool() const { return m_tool; }
    void setTool(Tool tool);
    void setSnapToGrid(bool on);

    void addConnector();
    void addSplice();
    // Adds a free end (flying lead, eyelet...) at the view center, ready to be wired.
    // `symbol` and `label` preset it, e.g. an eyelet drawn as a ground ("GND").
    void addFreeEnd(FreeEndKind kind, SchematicSymbol symbol = SchematicSymbol::None, const QString &label = {});
    // Opens a text editor at the view center; typing text and pressing Enter adds a note.
    void addNote();
    // The same at scene point `scenePos` (snapped to the grid), e.g. where the user right-clicked.
    void addNoteAt(const QPointF &scenePos);
    // Adds an outline (a dashed box, e.g. around an assembly's connectors) around the
    // selected items, or at the view center when nothing is selected, and edits its title.
    void addOutline();
    // Edits a note's text (an outline's title) in place; clearing a note's text deletes it.
    void editNote(const QString &noteId);
    void deleteSelection();
    void renameSelection();
    void copySelection();
    void paste();
    void duplicateSelection();
    // #13: the selected connectors, splices and free ends with the wires between them as an
    // assembly called `name` (with the parts they use embedded), or nullopt when nothing
    // that can go in one is selected.
    std::optional<Harness> selectionAssembly(const QString &name, const QString &description) const;
    // Inserts `assembly` as a copy (insertAssembly()) in the middle of the view on this
    // sheet, as one undo step, and selects it.
    void insertAssembly(Harness assembly);
    void selectAll();
    // Qt::AlignLeft/Right/Top/Bottom/HCenter/VCenter.
    void align(Qt::Alignment alignment);
    void distribute(Qt::Orientation orientation);
    void setConnectorDisplay(const QString &connectorId, bool collapsed, int maxVisibleRows);
    // The pins of a connector shown on the current sheet (issue #6: very large connectors);
    // nullopt shows every pin. Wires on pins left out are drawn on a sheet showing them.
    void setShownPins(const QString &connectorId, const std::optional<QStringList> &pinIds);
    // Asks which pins the connector shows on the current sheet ("1-25, 61"; empty = all).
    void askShownPins(const QString &connectorId);
    // Highlights matching connector names, pin labels and circuit text and moves to the next
    // match, on this sheet first, then the others. Returns the number of matches.
    int find(const QString &text);
    // Selects the connector and centers on it, on this sheet if it is here, else on its own.
    void showConnector(const QString &connectorId);
    // Moves the selected connectors, splices, free ends and notes to another sheet.
    void moveSelectionToSheet(const QString &sheetId);
    // Fills `menu` with one action per sheet (moves the selection there) and "New Sheet".
    void addMoveToSheetActions(QMenu *menu);
    // Asks where the pin's wires go (by name, as the pin table's Wired column) and wires it.
    void connectPinByName(const PinRef &pin);
    // "Schematic Pins" menu of a connector: lead side and reversed pin order.
    void addPinLayoutActions(QMenu *menu, const QString &connectorId);
    void setConnectorPinLayout(const QString &connectorId, std::optional<PinSide> side,
                               std::optional<bool> reversed);
    // "Wire Style" menu of a wire; a choice applies to every selected wire.
    void addWireStyleActions(QMenu *menu, const QString &clickedWireId);
    void setWireRouteStyle(const QString &clickedWireId, SchematicRouteStyle style);
    // "Side at <pin>" menus of a wire (#30), for its ends on connectors with leads on both
    // sides; a choice applies to every selected wire with an end on that connector.
    void addPinSideActions(QMenu *menu, const QString &clickedWireId);
    void setPinSide(const QString &clickedWireId, bool endB, WireLead lead);
    // Sets the lead of the given wire ends (wire id, end B) as one undo step. A dragged
    // vertical run was placed for the old side: it is dropped, and the wire gets a free lane.
    void setWireLeads(const std::vector<std::pair<QString, bool>> &ends, WireLead lead);
    // Also shows the selected connectors, splices, free ends and wires on another sheet: the
    // same items (one in the layout and BOM), not copies. Wires need both ends there.
    void showSelectionOnSheet(const QString &sheetId);
    // Like addMoveToSheetActions(), for showSelectionOnSheet().
    void addShowOnSheetActions(QMenu *menu);
    // Shows an existing connector, splice or free end on the current sheet at the view center.
    void showExistingItem(const QString &id);
    // Fills `menu` with the items not on the current sheet (showExistingItem()).
    void addExistingItemActions(QMenu *menu);
    // Shows the sheet holding the far end of an off-sheet wire, with the wire selected.
    void goToOtherSheet(const QString &wireId);

    // Cuts a wire at a schematic point (two cut ends either side) / replaces a cut end with
    // a new splice, so an add-on can be spliced in. One undo step each. With `inLoom`, both
    // cut ends go into the layout at one point, that far along the wire's route; false (and
    // nothing changes) if the route has no such point that a cut can go on (see
    // calc::pointAlongRoute(); a connector, splice or other end is in the way).
    struct CutPosition
    {
        bool fromEndB = false;
        double distanceMm = 0;
    };
    bool cutWireAt(const QString &wireId, const QPointF &scenePos, std::optional<CutPosition> inLoom);
    // Context menu: asks where along its route a routed wire is cut, then cuts it.
    void askAndCutWire(const QString &wireId, const QPointF &scenePos);
    void replaceWithSplice(const QString &freeEndId);

    // Groups the selected wires into a new twisted cable and selects it. False if fewer than
    // two wires (that are not shields) are selected.
    bool makeCableFromSelection();
    // Gives a cable a shield wire with a loose (bare) end beside each end of its first
    // conductor, ready to be dragged onto a splice, eyelet or pin, and selects the wire.
    bool addShieldWire(const QString &cableId);

signals:
    void statusMessage(const QString &message);
    // The schematic's right-click "Save as Assembly..." (the main window asks for a name).
    void saveAsAssemblyRequested();

protected:
    void mousePressEvent(QMouseEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;
    void mouseDoubleClickEvent(QMouseEvent *event) override;
    void contextMenuEvent(QContextMenuEvent *event) override;
    void keyPressEvent(QKeyEvent *event) override;
    bool wheelOverItem(QWheelEvent *event) override;
    bool nudgeSelection(const QPointF &delta) override;
    void clearSharedSelection() override;

private:
    // Puts both cut ends at one new point in the loom (or in place of a bend or fork), on
    // the undo stack's open macro.
    void placeCutInLoom(const QString &cutA, const QString &cutB, const calc::RoutePoint &at);
    struct DropTarget
    {
        std::optional<WireEnd> end;
        ConnectorItem *connector = nullptr;
        int row = -1;
        SpliceItem *splice = nullptr;
        FreeEndItem *freeEnd = nullptr;
        WireLead lead = WireLead::Auto; // splice or free end lead under the point
    };

    DropTarget targetAt(const QPointF &scenePos) const;
    // Of the wires under `viewPos`, the one whose vertical run is nearest (topmost if none).
    WireItem *wireToDragAt(const QPoint &viewPos) const;
    // True over a pin lead or splice lead (drag handles for wires).
    bool isLeadAt(const QPointF &scenePos) const;
    void setHover(const DropTarget &target);
    void beginWire(const WireEnd &start, const QPoint &pressPos, WireLead lead = WireLead::Auto);
    void updateWirePreview(const QPointF &scenePos);
    void finishWire(const QPointF &scenePos);
    void cancelWire();
    // A new wire from `start` in the current default wire style.
    Wire newWire(const WireEnd &start) const;
    Anchor startAnchor(const QPointF &towards) const;
    // #15, several wires at once: the selected pins shown on this sheet, top to bottom as
    // drawn, when `pressed` is one of them and there are two or more; else empty (one wire).
    std::vector<PinRef> groupStarts(const PinRef &pressed) const;
    // Where the group's wires would end if dropped at `scenePos`: one anchor per wire, or
    // empty when refused (`why` then says why). `ends` gets the planned ends (pins, splice,
    // flying lead) where they exist; dropped on empty space they are new flying leads at
    // `freeEndPositions`.
    struct GroupDrop
    {
        std::vector<Anchor> anchors;
        std::vector<std::optional<WireEnd>> ends;
        std::vector<QPointF> freeEndPositions;
        WireLead lead = WireLead::Auto;
        QString why;
    };
    GroupDrop groupDrop(const QPointF &scenePos) const;
    Anchor pinStartAnchor(const PinRef &pin, const QPointF &towards) const;
    void finishGroup(const QPointF &scenePos);

    // Re-attach: end of the single selected wire under `viewPos` (pin or splice end).
    std::optional<bool> selectedWireEndAt(const QPoint &viewPos) const;
    // The lead a dragged end dropped at `scenePos` uses: the splice or free end lead there, or
    // the side of the pin lead there (Auto when the wire would leave from that side anyway).
    WireLead reattachLead(const DropTarget &target, const QPointF &scenePos, const Wire &wire, bool endB) const;
    void finishReattach(const QPointF &scenePos);
    // Pushes a new free end of `kind` at `scenePos` (snapped) and returns a reference to it.
    FreeEndRef addFreeEndAt(FreeEndKind kind, const QPointF &scenePos);

    void finishRouteDrag();
    void cancelRouteDrag();

    void rememberPressPositions();
    void commitMoves();
    // The item's placement with its position on the current sheet set to `position`.
    SchematicPlacement placementAt(const QString &key, const QPointF &position) const;
    void toggleCollapsed(ConnectorItem *item);

    void editPinCell(const QString &connectorId, int row, int column);
    void editConnectorTitle(const QString &connectorId);
    void editPinCount(const QString &connectorId);

    QString uniqueLabel(const QString &prefix, bool splice) const;
    QPointF viewCenterSnapped() const;
    // How far to move something about to take `area` so it covers no item on this sheet.
    QPointF clearOffset(const QRectF &area) const;
    // `position` for a new item covering `itemRect` around it, or the nearest clear place.
    QPointF unoccupiedPosition(const QPointF &position, const QRectF &itemRect) const;
    QByteArray selectionFragment() const;
    // The selection as a fragment (see extractFragment()), positioned as on this sheet.
    Harness selectionHarness() const;
    void pasteFragmentBytes(const QByteArray &bytes, QPointF offset);
    std::vector<PlacedItem *> selectedPlacedItems() const;

    Document *m_document;
    SelectionModel *m_selection;
    SchematicScene *m_scene;
    Tool m_tool = Tool::Select;

    // Wire drawing.
    bool m_wirePending = false;
    bool m_wireDrawing = false;
    QPoint m_pressPos;
    WireEnd m_wireStart;
    WireLead m_wireStartLead = WireLead::Auto;
    std::vector<PinRef> m_groupStarts; // #15: drawing from several pins (see groupStarts())
    QGraphicsPathItem *m_preview = nullptr;
    ConnectorItem *m_hoverConnector = nullptr;
    SpliceItem *m_hoverSplice = nullptr;
    FreeEndItem *m_hoverFreeEnd = nullptr;
    // Re-attaching an existing wire end.
    QString m_drawnWire; // the wire last drawn, until a wire is clicked (selectedWireEndAt())
    QString m_reattachWire;
    bool m_reattachEndB = false;

    // Moving.
    std::map<QString, QPointF> m_pressPositions;     // placement key -> position at press
    std::map<QString, QPointF> m_notePressPositions; // selected notes at press
    // Items inside a selected outline but not selected themselves: they follow the outline
    // (placement keys and note ids, each with its position at press).
    std::map<QString, QPointF> m_followerPositions;
    std::map<QString, QPointF> m_followerNotePositions;
    QString m_followLeader;   // a selected outline: how far it moved is how far they move
    QPointF m_leaderPressPos;
    void moveFollowers();
    // Resizing an outline by its handle.
    QString m_resizeNote;
    QPointF m_resizePressScene;
    QSizeF m_resizeStartSize;
    // Dragging a wire's vertical run.
    QString m_routeWire;
    bool m_routeDragging = false;
    qreal m_routePressX = 0;   // scene x where the drag started
    qreal m_routeStartX = 0;   // run x before the drag

    int m_pasteCount = 0;
    QString m_searchText;
    int m_searchIndex = -1;
};

} // namespace tbh::app
