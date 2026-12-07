#pragma once

#include <QFrame>
#include <QRectF>
#include <QVector>

class QPushButton;
class QVariantAnimation;

// Track behind a segmented control (List/Compact, Now playing/Queue).
// Painted manually with a fully rounded path because the stylesheet
// style does not clip this frame's gradient background to
// border-radius (the track rendered with square corners on the light
// card). Colors follow the surface: faint frosted white on the sanded
// card, faint glass on the dark right panel.
//
// The selection pill is painted here (under the buttons) and *slides*
// to the newly checked button with a springy easeSnap instead of
// snapping instantly — SegmentButton reads pillRect() to blend its
// ink as the pill passes under it.
class SegmentedTrack : public QFrame
{
public:
    explicit SegmentedTrack(QWidget *parent = nullptr);

    // Called by SegmentButton's constructor (its parent is this track).
    void registerButton(QPushButton *button);

    // Current pill geometry in track coordinates (the animated rect
    // while sliding; the checked button's geometry when settled).
    QRectF pillRect() const;

protected:
    void resizeEvent(QResizeEvent *event) override;
    void paintEvent(QPaintEvent *event) override;

private:
    QPushButton *checkedButton() const;
    void animatePillTo(QPushButton *button);

    QVector<QPushButton *> m_buttons;
    QVariantAnimation *m_pillAnimation = nullptr;
    QRectF m_pillRect;
    QRectF m_pillFrom;
    QRectF m_pillTo;
};
