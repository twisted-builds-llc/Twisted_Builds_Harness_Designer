// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "model/Harness.h"

#include <QGraphicsItem>

#include <functional>
#include <vector>

namespace tbh::app {

inline constexpr int NoteItemType = QGraphicsItem::UserType + 40;

// A note: free text on a canvas (schematic or layout), wrapped to a fixed width. Movable
// and selectable; the owning scene keeps it in sync with the model. A note with a
// frameSize is an outline: a dashed box with the text as its title, grabbed by its edge
// (clicks inside reach the items within) and resized from its bottom-right handle.
class NoteItem : public QGraphicsItem
{
public:
    // `snap` adjusts a proposed position while dragging (grid snapping), or is empty.
    NoteItem(const Note &note, std::function<QPointF(const QPointF &)> snap);

    int type() const override { return NoteItemType; }
    QString id() const { return m_note.id; }
    const Note &note() const { return m_note; }
    void setNote(const Note &note);
    static constexpr qreal kWidth = 180;
    static constexpr qreal kHandleSize = 10;  // outline resize handle
    static constexpr QSizeF kMinFrameSize{60, 40};

    bool isFrame() const { return m_note.frameSize.has_value(); }

    // Flag notes (Note::flag): the number shown in the symbol (set by the scene from
    // flagNoteNumbers()), and whether the text is shown beside it (on screen; the printed
    // layout shows the symbol only, the text goes to the Notes box).
    void setFlagNumber(int number);
    int flagNumber() const { return m_flagNumber; }
    void setFlagTextShown(bool shown);
    bool isFlag() const { return m_note.flag && !isFrame(); }
    static constexpr qreal kFlagSize = 20; // side of the flag symbol (scene units)
    // The flag note symbol: `number` in a square filling `box`, in `color` with `font`. The one
    // place that draws it (canvas, printed layout and Notes box), so the symbol can change here.
    static void paintFlagSymbol(QPainter *painter, const QRectF &box, int number, const QColor &color,
                                const QFont &font);
    // Flag notes that point at connectors (#12): where each line ends (item coordinates). The
    // first starts at the note's own square; every other one at a square of its own.
    struct Pointer
    {
        QRectF square; // null for the note's own square
        QPointF tip;
        bool operator==(const Pointer &) const = default;
    };
    void setPointers(std::vector<Pointer> pointers);
    const std::vector<Pointer> &pointers() const { return m_pointers; }
    // The squares (and the text shown), and the lines, in item coordinates.
    std::vector<QRectF> boxes() const;
    std::vector<QLineF> pointerLines() const;
    // Called when the item was moved, e.g. dragged.
    void setMovedCallback(std::function<void()> moved) { m_moved = std::move(moved); }
    // Moves without snapping to the grid: along with its connector.
    void follow(const QPointF &position);
    // Outline only: its box in scene coordinates.
    QRectF frameSceneRect() const;
    // Outline only: shows a new size while the handle is dragged (the model is not changed).
    void previewFrameSize(const QSizeF &size);
    // Outline only: true if `itemPos` is on the resize handle (shown when selected).
    bool isResizeHandleAt(const QPointF &itemPos) const;

    QRectF boundingRect() const override;
    QPainterPath shape() const override;
    void paint(QPainter *painter, const QStyleOptionGraphicsItem *option, QWidget *widget) override;

protected:
    QVariant itemChange(GraphicsItemChange change, const QVariant &value) override;
    void hoverEnterEvent(QGraphicsSceneHoverEvent *event) override;
    void hoverLeaveEvent(QGraphicsSceneHoverEvent *event) override;

private:
    Note m_note;
    std::function<QPointF(const QPointF &)> m_snap;
    QRectF m_textRect;
    bool m_hovered = false;
    int m_flagNumber = 0;
    bool m_flagTextShown = true;
    std::vector<Pointer> m_pointers;
    std::function<void()> m_moved;
    bool m_following = false;
    QRectF ownRect() const; // the note itself, without pointers
    void layoutText();
};

} // namespace tbh::app
