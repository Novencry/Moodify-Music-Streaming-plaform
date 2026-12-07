// From Uiverse.io by aryamitra06 - https://uiverse.io/aryamitra06/silent-lion-21
// MIT License, Copyright (c) aryamitra06 (Aryamitra Chaudhuri)
#pragma once

#include <QWidget>

class QVariantAnimation;

// Three-bar equalizer-style loading indicator, adapted from the
// Uiverse HTML/CSS loader above: bars of 20/35/20px height pulse
// (scaleY 1.5 + brighten at 20% of a 1s linear loop, phase-offset by
// 0.25s per bar). Painting follows this codebase's widget conventions
// (QPainter + QVariantAnimation, animation only while visible); the
// bar ink follows Theme::text() so it stays visible on both the light
// sanded and dark glass surfaces.
class BarsLoaderWidget : public QWidget
{
    Q_OBJECT
public:
    explicit BarsLoaderWidget(QWidget *parent = nullptr);

    QSize sizeHint() const override { return QSize(19, 53); }

protected:
    void paintEvent(QPaintEvent *event) override;
    void showEvent(QShowEvent *event) override;
    void hideEvent(QHideEvent *event) override;

private:
    QVariantAnimation *m_animation = nullptr;
    qreal m_phase = 0.0;
};
