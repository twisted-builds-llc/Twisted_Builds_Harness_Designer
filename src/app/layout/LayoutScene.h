// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "calc/Highlight.h"
#include "calc/WireLength.h"
#include "layout/LayoutItems.h"
#include "ui/NoteItem.h"
#include "model/HarnessModel.h"

#include <QGraphicsScene>
#include <QHash>

namespace tbh::app {

class SelectionModel;

// Renders the layout graph (nodes and segments) and keeps it in sync with the model.
// Segments draw their routed wires as colored stripes and caption the entered length.
class LayoutScene : public QGraphicsScene
{
    Q_OBJECT

public:
    LayoutScene(HarnessModel *model, SelectionModel *selection, QObject *parent = nullptr);
    ~LayoutScene() override;

    HarnessModel *model() const { return m_model; }
    bool snapToGrid() const { return m_snap; }
    void setSnapToGrid(bool on) { m_snap = on; }

    LayoutNodeItem *nodeItem(const QString &id) const { return m_nodes.value(id); }
    LayoutSegmentItem *segmentItem(const QString &id) const { return m_segments.value(id); }
    NoteItem *noteItem(const QString &id) const { return m_notes.value(id); }
    LayoutAccessoryItem *accessoryItem(const QString &id) const { return m_accessories.value(id); }
    // Draws accessory `id` at curve parameter `u` of its segment (while it is dragged)
    // without changing the model.
    void previewAccessory(const QString &id, qreal u);
    // Curve parameter where `accessory` is drawn on its segment: offset over the entered
    // length, halfway when the segment has no length.
    static qreal accessoryParameter(const LayoutAccessory &accessory, const LayoutSegment &segment);
    // Draws `segment` (e.g. while its bend is dragged) without changing the model.
    void previewSegment(const LayoutSegment &segment);

    void setHighlight(const std::optional<calc::HighlightSet> &set);
    void setShowBundleDiameters(bool on);
    // Phase 11 (#12): each segment as one solid line, as wide as its bundle, with "N wires"
    // in its caption, rather than a colored stripe per wire.
    void setSingleLineWires(bool on);
    // Segment lengths and the "x from y" distances under cuts and splices (default shown;
    // printing a share-safe copy turns them off).
    void setLengthsShown(bool on);
    // Flag notes show their text beside the symbol (on screen); off for the printed layout,
    // where the text is listed in the Notes box.
    void setFlagNoteTextShown(bool on);
    // #16: marks the route of a supplied (pre-made) wire that fails its length check. Off by
    // default (printed drawings); the view on screen turns it on.
    void setLengthChecksShown(bool on);
    // Hides flag notes (printing without them).
    void setFlagNotesShown(bool on);
    // The existing (factory) harness (calc::factoryOnlyParts()) is drawn faded; off hides it,
    // leaving the add-on.
    void setShowFactoryHarness(bool on);

    // Called by LayoutNodeItem when it moves.
    void nodeMoved(LayoutNodeItem *item);
    // The node a flag note moves with: that of the first connector it points at that is placed
    // in the layout (#12). nullptr when it points at none.
    LayoutNodeItem *nodeNoteFollows(const Note &note) const;

    // Recomputes labels and wire counts now; model changes normally do it on the next
    // event loop pass. Used before rendering a scene that is not shown (PDF export).
    void refreshCaptions();

protected:
    void drawBackground(QPainter *painter, const QRectF &rect) override;

private:
    void rebuild();
    void onAdded(EntityKind kind, const QString &id);
    void onChanged(EntityKind kind, const QString &id);
    void onRemoved(EntityKind kind, const QString &id);
    void addNode(const LayoutNode &node);
    void addSegment(const LayoutSegment &segment);
    void addNote(const Note &note);
    LayoutNodeItem *nodeOfConnector(const QString &connectorId) const;
    void updatePointers(NoteItem *item);
    void addAccessory(const LayoutAccessory &accessory);
    void placeAccessory(LayoutAccessoryItem *item, std::optional<qreal> u = std::nullopt);
    void placeAccessoriesOn(const QString &segmentId);
    void updateSegmentEnds(LayoutSegmentItem *item);
    // Tells a node which way its segments leave (branch point drawing).
    void updateLegs(LayoutNodeItem *node);
    // Labels and wire counts depend on the whole model; recompute once per event loop pass.
    void scheduleRefresh();
    void syncSelectionToModel();
    void syncSelectionFromModel();

    HarnessModel *m_model;
    SelectionModel *m_selection;
    bool m_snap = true;
    bool m_syncingSelection = false;
    bool m_refreshPending = false;
    bool m_showDiameters = false;
    bool m_singleLine = false;
    bool m_showLengthChecks = false;
    bool m_showLengths = true;
    bool m_showFactory = true;
    calc::FactoryParts m_factory;
    std::optional<calc::HighlightSet> m_highlight;
    void applyHighlight();
    QHash<QString, LayoutNodeItem *> m_nodes;
    QHash<QString, LayoutSegmentItem *> m_segments;
    void refreshFlagNumbers();
    bool m_flagNoteText = true;
    bool m_flagNotesShown = true;
    QHash<QString, NoteItem *> m_notes;
    QHash<QString, LayoutAccessoryItem *> m_accessories;
};

} // namespace tbh::app
