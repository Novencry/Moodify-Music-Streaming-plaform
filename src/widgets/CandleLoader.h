// From Uiverse.io by bilal_9731 - https://uiverse.io/bilal_9731/new-moose-50
// MIT License, Copyright (c) bilal_9731 (Bilal Bostan)
#pragma once

#include <QWidget>

class QVariantAnimation;

// Candlestick-chart loading indicator, adapted from the Uiverse
// HTML/CSS component credited above: 18 white candles (body + wick)
// pulse through a 2.6s ease-in-out loop (scaleY/opacity keyframes,
// 0.065s stagger per candle) with a soft white glow. Painting follows
// this codebase's widget conventions (QPainter + QVariantAnimation,
// animation only while visible).
class CandleLoaderWidget : public QWidget
{
    Q_OBJECT
public:
    explicit CandleLoaderWidget(QWidget *parent = nullptr);

    QSize sizeHint() const override { return QSize(216, 144); }

protected:
    void paintEvent(QPaintEvent *event) override;
    void showEvent(QShowEvent *event) override;
    void hideEvent(QHideEvent *event) override;

private:
    QVariantAnimation *m_animation = nullptr;
    qreal m_elapsedMs = 0.0;
};
