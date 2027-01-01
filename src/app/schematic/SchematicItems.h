// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

// Graphics items of the schematic editor. Items hold a copy of the model data they draw;
// SchematicScene keeps them in sync. Items never modify the model.

#include "model/Contacts.h"
#include "model/Harness.h"
#include "ui/Twist.h"

#include <QGraphicsItem>
#include <QHash>
#include <QPainterPath>
#include <QSet>
#include <QStringList>

#include <array>
#include <optional>

namespace tbh::app {

enum ItemType {
    ConnectorItemType = QGraphicsItem::UserType + 1,
    SpliceItemType,
    FreeEndItemType,
    WireItemType,
    CableItemType,
    ConnectionListItemType,
};

// Anchor where a wire meets an item: scene point plus the direction the wire leaves in
// (+1 right, -1 left, 0 any).
struct Anchor
{
    QPointF point;
    int direction = 0;
};

// A round red mark with a "!" in `rect`, for a part that does not fit.
void drawWarningMark(QPainter *painter, const QRectF &rect, const QPalette &palette);

// Base for items with a schematic placement (movable, snap to grid, notify the scene).
class PlacedItem : public QGraphicsItem
{
public:
    explicit PlacedItem(QString key);

    const QString &placementKey() const { return m_key; }

protected:
    QVariant itemChange(GraphicsItemChange change, const QVariant &value) override;

private:
    QString m_key;
};

// A connector box. Pin rows are painted directly (no child item per pin) and only the
// rows inside the exposed rect are drawn, so 999-pin connectors stay cheap.
class ConnectorItem : public PlacedItem
{
public:
    static constexpr qreal kWidth = 300;
    static constexpr qreal kHeaderHeight = 46;
    static constexpr qreal kRowHeight = 20;
    static constexpr qreal kLabelColumn = 64;
    // Length of the lead drawn on both sides of each pin row. Dragging it draws a wire;
    // wires attach at its outer tip.
    static constexpr qreal kStubLength = 14;

    enum class Part { None, Title, Collapse, Minus, Count, Plus, PinLabel, PinCircuit, PinStub };
    struct Hit
    {
        Part part = Part::None;
        int row = -1;
    };

    explicit ConnectorItem(const Connector &connector);

    int type() const override { return ConnectorItemType; }
    const Connector &connector() const { return m_connector; }
    QString id() const { return m_connector.id; }

    void setConnector(const Connector &connector);
    void setDisplay(bool collapsed, int maxVisibleRows);
    bool isCollapsed() const { return m_collapsed; }
    int maxVisibleRows() const { return m_maxVisibleRows; }
    // The pins listed on the current sheet (SchematicPlacement::shownPins); nullopt = all.
    void setShownPins(const std::optional<QStringList> &pinIds);
    bool isFiltered() const { return m_shownPins.has_value(); }

    int rowCount() const { return int(m_connector.pins.size()); } // every line of a contact is a row
    int cavityCount() const { return tbh::cavityCount(m_connector.pins); }
    // Rows on this sheet (all rows unless filtered), whether scrolled into view or not.
    int shownRowCount() const { return int(m_slots.size()); }
    // True if the row is listed on this sheet (it may still be scrolled out of view).
    bool isRowShown(int row) const { return slotOfRow(row) >= 0; }
    // The shown row `steps` rows below (negative: above) `row` as drawn, or -1.
    int shownRowAfter(int row, int steps) const;
    bool isScrollMode() const;
    int visibleRowCount() const;
    int firstVisibleRow() const { return m_firstRow; }
    // Scrolls by `rows` (scroll mode only). Returns true if the view changed.
    bool scrollRows(int rows);
    // Scrolls so the row is visible (scroll mode only).
    void ensureRowVisible(int row);
    int rowOfPin(const QString &pinId) const;

    // Item coordinates.
    QRectF bodyRect() const; // the box, without pin leads
    QRectF rowRect(int row) const; // null if hidden
    QRectF labelCellRect(int row) const;
    QRectF circuitCellRect(int row) const;
    QRectF titleRect() const;
    QRectF countRect() const;
    Hit hitTest(const QPointF &itemPos) const;

    // Where a wire on `row` attaches: on the connector's pin side, or with leads on both sides
    // on the wire's own side `lead`, or facing `towards` (scene coords) when that is Auto.
    Anchor pinAnchor(int row, const QPointF &towards, WireLead lead = WireLead::Auto) const;
    // Position of pin `row` from the top of the list (the connector may list pins in reverse);
    // the mapping is its own inverse, so it also turns a position back into a row.
    int visualIndex(int row) const;
    // Whether pin leads are drawn on the right (or left) side of the box.
    bool hasLeads(bool right) const;

    void setHoverRow(int row);
    // Highlight mode: rows of these pin ids are emphasized, other rows faded.
    // `active` false clears it.
    void setRelatedPins(bool active, const QSet<QString> &pinIds);
    void setSearchText(const QString &text);
    // Whether the connector's name contains the search text, and the pin rows that do (all
    // rows, also those not listed on this sheet).
    bool nameMatches() const;
    std::vector<int> matchingRows() const;
    // Library part misfits by pin id (PartWarnings): a red mark on the pin's row, and one in
    // the header while any pin has one.
    void setPartWarnings(const QHash<QString, QString> &messagesByPin);
    QString partWarning(int row) const;
    bool hasPartWarnings() const { return !m_partWarnings.isEmpty(); }
    // Item coordinates of the marks.
    QRectF partWarningRect(int row) const; // null if the row is hidden
    QRectF headerWarningRect() const;

    QRectF boundingRect() const override;
    QPainterPath shape() const override;
    void paint(QPainter *painter, const QStyleOptionGraphicsItem *option, QWidget *widget) override;

private:
    QRectF minusRect() const;
    QRectF plusRect() const;
    QRectF collapseRect() const;
    bool rowMatches(int row) const;
    // The color the lines of one contact share; invalid for an ordinary pin.
    QColor contactTint(int row) const;
    // Position of a row among the shown rows as drawn, or -1 if not listed on this sheet.
    int slotOfRow(int row) const;
    void rebuildSlots();

    Connector m_connector;
    bool m_collapsed = false;
    int m_maxVisibleRows = 0;
    std::optional<QSet<QString>> m_shownPins;
    std::vector<int> m_slots;     // shown rows, top to bottom
    std::vector<int> m_slotOfRow; // row -> index in m_slots, -1 if not shown
    int m_firstRow = 0;           // first visible slot in scroll mode
    int m_hoverRow = -1;
    bool m_relatedActive = false;
    QSet<QString> m_relatedPins;
    QString m_search;
    QHash<QString, QString> m_partWarnings;
};

class SpliceItem : public PlacedItem
{
public:
    static constexpr qreal kRadius = 6;
    static constexpr qreal kStubLength = 14; // drag handle on each side, see isStubAt()

    explicit SpliceItem(const Splice &splice);

    int type() const override { return SpliceItemType; }
    QString id() const { return m_splice.id; }
    void setSplice(const Splice &splice);
    void setHighlighted(bool on);
    // As FreeEndItem::setPartWarning().
    void setPartWarning(const QString &message);
    QString partWarning() const { return m_partWarning; }
    // The dot (Auto), or the tip of the left or right lead.
    Anchor anchor(WireLead lead = WireLead::Auto) const;
    // True if `itemPos` is on one of the short leads left and right of the dot, which
    // start a wire when dragged (the dot itself moves the splice).
    bool isStubAt(const QPointF &itemPos) const;
    // The lead at `itemPos`, Auto if none.
    WireLead leadAt(const QPointF &itemPos) const;

    QRectF boundingRect() const override;
    QPainterPath shape() const override;
    void paint(QPainter *painter, const QStyleOptionGraphicsItem *option, QWidget *widget) override;

private:
    static QRectF stubRect(bool right);

    Splice m_splice;
    bool m_highlighted = false;
    QString m_partWarning;
};

// The connection points of a splice or free end written beside its symbol (View > Show Splice
// Circuits), where SchematicScene::clearListSpot() finds room. A child of that item, so it moves, hides and dims with it; the mouse passes
// through it.
class ConnectionListItem : public QGraphicsItem
{
public:
    explicit ConnectionListItem(PlacedItem *parent);

    int type() const override { return ConnectionListItemType; }
    QStringList lines() const { return m_lines; }
    // `topLeft`: the list's corner in the parent item's coordinates. No lines: nothing drawn.
    void setLines(const QStringList &lines, const QPointF &topLeft = {});
    static QSizeF sizeOf(const QStringList &lines);

    QRectF boundingRect() const override { return m_rect; }
    QPainterPath shape() const override { return {}; }
    void paint(QPainter *painter, const QStyleOptionGraphicsItem *option, QWidget *widget) override;

private:
    QStringList m_lines;
    QRectF m_rect;
};

// A free end (flying lead, eyelet, ring terminal, bare end): a small symbol of its kind
// with a lead on each side. Wires attach at the tip of the lead facing them; dragging a
// lead draws a wire, dragging the symbol moves it.
class FreeEndItem : public PlacedItem
{
public:
    static constexpr qreal kHalfWidth = 12;  // symbol
    static constexpr qreal kStubLength = 14; // lead on each side, see isStubAt()

    explicit FreeEndItem(const FreeEnd &end);

    int type() const override { return FreeEndItemType; }
    QString id() const { return m_end.id; }
    const FreeEnd &freeEnd() const { return m_end; }
    void setFreeEnd(const FreeEnd &end);
    void setHighlighted(bool on);
    // Tip of `lead`, or for Auto of the lead on the side facing `towards` (scene coords).
    Anchor anchor(const QPointF &towards, WireLead lead = WireLead::Auto) const;
    bool isStubAt(const QPointF &itemPos) const;
    // The lead at `itemPos`, Auto if none.
    WireLead leadAt(const QPointF &itemPos) const;
    // Why its terminal does not suit its wire (PartWarnings); shown as a red mark.
    void setPartWarning(const QString &message);
    QString partWarning() const { return m_partWarning; }

    QRectF boundingRect() const override;
    QPainterPath shape() const override;
    void paint(QPainter *painter, const QStyleOptionGraphicsItem *option, QWidget *widget) override;

private:
    static QRectF stubRect(bool right);

    FreeEnd m_end;
    bool m_highlighted = false;
    QString m_partWarning;
};

// A wire drawn as an orthogonal route between two anchors: out of each end, then along one
// vertical run. The run sits halfway between the ends unless the user dragged it
// (the wire's schematic placement). Corners are rounded or cut at 45 degrees, or the wire
// goes straight between its leads (the wire's schematicRouteStyle). A route that would
// cross a connector box goes around it instead; with no way around, the usual route is
// drawn with a dashed warning over it. Striped wires get a dashed stripe-color pen over the
// base-color pen.
class WireItem : public QGraphicsItem
{
public:
    static constexpr qreal kPenWidth = 3;
    static constexpr qreal kCornerRadius = 12; // wire bends are rounded, not sharp

    explicit WireItem(const Wire &wire);

    int type() const override { return WireItemType; }
    const Wire &wire() const { return m_wire; }
    QString id() const { return m_wire.id; }
    void setWire(const Wire &wire);
    // `runX`: scene x of the vertical run; empty = halfway between the ends. `obstacles`:
    // scene rects (connector boxes) the route keeps out of.
    void setRoute(const Anchor &a, const Anchor &b, std::optional<qreal> runX = {},
                  const std::vector<QRectF> &obstacles = {});
    // The route went around a connector box (no single vertical run to drag).
    bool isDetoured() const { return m_detoured; }
    // No route clear of the connector boxes was found.
    bool isBlocked() const { return m_blocked; }
    // A detoured route first turns upward (over what is in its way) rather than down.
    bool detourGoesUp() const { return m_detourUp; }
    // Scene rect the wire's usual route (out of both ends and along its run) lies in: a box
    // there makes it go around; a box that leaves a detoured wire's rect may let it go
    // straight again.
    QRectF usualRouteRect() const;
    // Moves the vertical run, keeping the anchors (live preview while dragging).
    void setRunX(qreal x);
    // Scene x of the vertical run as drawn.
    qreal runX() const;
    // The legs of the usual route with its vertical run at `x`: out of end A, the run, into
    // end B (scene coordinates). None when there is no run to place: off-sheet, detoured,
    // Direct style, or both ends level.
    std::optional<std::array<QLineF, 3>> legsWithRunAt(qreal x) const;
    // Horizontal distance from `scenePos` to the vertical run, if `scenePos` is level with it
    // (none for a straight or off-sheet wire). Picks which of several wires under the
    // mouse a drag moves.
    std::optional<qreal> runDistance(const QPointF &scenePos) const;
    // Selected wires are drawn above the others.
    static constexpr qreal kSelectedZ = 0.5;
    // Radius of the grab handles drawn on a selected wire's ends (scene units).
    static constexpr qreal kEndHandleRadius = 4.5;

    // Off-sheet: the other end is on another sheet. The wire is drawn as a lead out of `a`
    // to a tag reading `tag` (e.g. "J3 : 2 (Dash)"); setRoute() turns it back to normal.
    void setOffSheet(const Anchor &a, const QString &tag);
    bool isOffSheet() const { return !m_tag.isEmpty(); }
    // Scene rect of the off-sheet tag (null when not off-sheet).
    QRectF tagRect() const { return m_tagRect; }
    // Where the wire meets its end items as drawn (end B is empty when off-sheet).
    const Anchor &anchorA() const { return m_a; }
    const Anchor &anchorB() const { return m_b; }
    // A cable's shield: drawn dotted.
    void setShield(bool shield);
    bool isShield() const { return m_shield; }
    // The wire as drawn, end A to end B (scene coordinates).
    const QPainterPath &path() const { return m_path; }
    // Draws (and hit-tests) only `length` of the wire straight out of each end; 0 = all of
    // it. A cable draws the rest of its conductors as a bundle.
    void setLeadsOnly(qreal length);
    qreal leadsOnly() const { return m_leadsOnly; }

    // Orthogonal route between anchors with rounded bends; also used for the rubber-band
    // wire while drawing.
    static QPainterPath routePath(const Anchor &a, const Anchor &b, std::optional<qreal> runX = {});
    // Polyline through `points` with each bend rounded off by up to `radius` (less where a
    // leg is shorter than twice the radius).
    static QPainterPath roundedPath(const std::vector<QPointF> &points, qreal radius);

    QRectF boundingRect() const override;
    QPainterPath shape() const override;
    void paint(QPainter *painter, const QStyleOptionGraphicsItem *option, QWidget *widget) override;

protected:
    QVariant itemChange(GraphicsItemChange change, const QVariant &value) override;

private:
    Wire m_wire;
    Anchor m_a;
    Anchor m_b;
    std::optional<qreal> m_runX;
    std::vector<QRectF> m_obstacles;
    bool m_detoured = false;
    bool m_blocked = false;
    bool m_detourUp = false;
    QPainterPath m_path;
    QPainterPath m_shape;
    QString m_tag;
    QRectF m_tagRect;
    bool m_shield = false;
    qreal m_leadsOnly = 0;
    QPainterPath leadsClip() const;
    void updateShape();
};

// A twisted and/or shielded cable, drawn over its conductors' wires. Where every conductor
// runs between the same two items (each end leaving one side of one item), each conductor
// keeps a straight lead of kLeadLength out of its pin, drawn by its own wire, and the leads
// then gather into one bundle that follows a wire-like route to the other end: twisted
// strands for a twisted cable, a dashed outline for a shield, and the cable's label near
// each end. The bundle runs level with one of its own conductors' pins, so a wire on a pin
// between them is not hidden under it. Ends on splices or free ends need not line up (a CAN
// pair through two splices): leads that stop short run straight on to where the bundle
// starts. Otherwise a small tag with the label on each end of each conductor. Clicking the
// bundle or a tag selects the cable.
class CableItem : public QGraphicsItem
{
public:
    static constexpr qreal kLeadLength = 40;

    explicit CableItem(const Cable &cable);

    int type() const override { return CableItemType; }
    const Cable &cable() const { return m_cable; }
    QString id() const { return m_cable.id; }
    void setCable(const Cable &cable);

    // One conductor in the bundle.
    struct Lane
    {
        QString wireId;
        qreal yA = 0; // lead y at end A and end B
        qreal yB = 0;
        QString baseColor; // the wire's color codes
        QString stripeColor;
        bool factory = false;
    };
    struct Bundle
    {
        std::vector<Lane> lanes; // conductor order
        // Bundle centerline from the end of the leads at end A to those at end B. Its first
        // `gatherA` and last `gatherB` run straight while the leads gather in.
        QPainterPath path;
        qreal gatherA = 0;
        qreal gatherB = 0;
        qreal radius = 0; // half the bundle's width
        std::vector<TwistStrand> strands; // one per lane, from lead end A to lead end B
        // Centerline corners: level at startA, over to the vertical `run`, level at startB.
        QPointF startA, startB;
        qreal run = 0;
        // Where the labels go: a point on the centerline, the label above it on a level
        // stretch or beside it (right) on a vertical one.
        struct Label
        {
            QPointF at;
            bool beside = false;
        };
        std::vector<Label> labels;
    };
    // Lays the cable out over the conductors' wire items as drawn. Hidden and off-sheet
    // wires are left out; with none left the item is hidden. The bundle keeps off
    // the lines of `others` (wires drawn whole, not in this cable) where it can.
    // Where a conductor went around a connector box, or the bundle would run over one of
    // `obstacles` (scene rects), the ends are tagged instead. The bundle and its labels also
    // keep clear of the bundles and labels of `laidOut` (cables laid out before it), e.g.
    // two pairs leaving the same two splices.
    void follow(const std::vector<const WireItem *> &conductors, const std::vector<const WireItem *> &others = {},
                const std::vector<QRectF> &obstacles = {}, const std::vector<const CableItem *> &laidOut = {});
    // How many times two bundles' centerlines cross (a level stretch of one through the
    // vertical run of the other).
    static int crossings(const Bundle &a, const Bundle &b);
    // Scene rects of the bundle's labels (none without a bundle).
    std::vector<QRectF> labelRects() const;
    const std::optional<Bundle> &bundle() const { return m_bundle; }
    // #34, a cable of one conductor (coax, shielded wire): the shield as a tube around the
    // conductor's own drawn route, and links from the shield's ends to it. The shield's wire then
    // draws only a lead of kShieldLead out of each end. `shield` may be null or not shown.
    void followOne(const WireItem *conductor, const WireItem *shield);
    static constexpr qreal kShieldLead = 10;
    static constexpr qreal kTubeRadius = 6;
    const QPainterPath &tube() const { return m_tube; }
    const std::vector<QPainterPath> &shieldLinks() const { return m_shieldLinks; }
    const std::vector<QPointF> &tags() const { return m_tags; }
    // Highlight mode: while `active`, conductors whose wire is not in `wireIds` are drawn
    // dimmed, so a highlighted circuit stands out from the other wires twisted with it.
    void setRelatedWires(bool active, const QSet<QString> &wireIds);
    bool isWireDimmed(const QString &wireId) const { return m_highlightActive && !m_relatedWires.contains(wireId); }

    QRectF boundingRect() const override;
    QPainterPath shape() const override;
    void paint(QPainter *painter, const QStyleOptionGraphicsItem *option, QWidget *widget) override;

private:
    QString text() const;
    QRectF tagRect(const QPointF &at) const;
    QRectF labelRect(const Bundle &b, const Bundle::Label &label, qreal width) const;
    void placeLabels(Bundle &b, const std::vector<const CableItem *> &laidOut) const;
    void updateShape();

    Cable m_cable;
    std::optional<Bundle> m_bundle;
    std::vector<QPointF> m_tags; // scene points on conductors' leads
    QPainterPath m_tube;         // its centerline
    QPointF m_tubeLabel;
    std::vector<QPainterPath> m_shieldLinks;
    QString m_shieldColor;
    QPainterPath m_shape;
    QRectF m_bounds;
    bool m_highlightActive = false;
    QSet<QString> m_relatedWires;
};

} // namespace tbh::app
