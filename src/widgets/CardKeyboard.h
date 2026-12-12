#pragma once

#include "Theme.h"

#include <QKeyEvent>
#include <QPainter>
#include <QWidget>

// Shared keyboard behaviour for the self-painted cards and tiles: they take
// focus from Tab only (so a mouse click never leaves a ring behind), Enter
// or Space activates them, and the focused one draws an accent ring.
namespace CardKeyboard {

inline void enable(QWidget *card)
{
    card->setFocusPolicy(Qt::TabFocus);
}

inline bool isActivationKey(const QKeyEvent *event)
{
    return event->key() == Qt::Key_Return || event->key() == Qt::Key_Enter
           || event->key() == Qt::Key_Space;
}

inline void paintFocusRing(QWidget *card, QPainter &painter, qreal radius)
{
    if (!card->hasFocus())
        return;
    painter.save();
    painter.resetTransform(); // ring on the card's edge, not the press-scaled art
    Theme::paintFocusRing(&painter, card, QRectF(card->rect()), radius);
    painter.restore();
}

} // namespace CardKeyboard
