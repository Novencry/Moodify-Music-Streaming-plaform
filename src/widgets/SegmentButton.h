#pragma once

#include <QEnterEvent>
#include <QPushButton>

// Segmented-control button (List/Compact, Now playing/Queue) sitting on
// the dark glass track. Painted manually because Qt's stylesheet style
// does not clip this button's :checked background to border-radius (the
// selected highlight rendered as a square-cornered rectangle), while
// fully rounded pill ends are the whole point of the control. The
// stylesheet still supplies the font via QPushButton#Segment.
//
// The selected pill itself is painted (and animated) by the parent
// SegmentedTrack; this button only paints its label, blending the ink
// by how much of the sliding pill currently covers it, plus a hover/
// pressed wash while the pill is elsewhere.
class SegmentButton : public QPushButton
{
public:
    explicit SegmentButton(const QString &text, QWidget *parent = nullptr);

protected:
    void paintEvent(QPaintEvent *event) override;
    void enterEvent(QEnterEvent *event) override;
    void leaveEvent(QEvent *event) override;
};
