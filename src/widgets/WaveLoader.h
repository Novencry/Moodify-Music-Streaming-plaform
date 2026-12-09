// From Uiverse.io by JkHuger - https://uiverse.io/JkHuger/light-monkey-24
// MIT License, Copyright (c) JkHuger (JkHuger)
#pragma once

#include <QColor>
#include <QWidget>

class QVariantAnimation;

// Four-block wave loading indicator, adapted from the Uiverse
// HTML/CSS loader credited above: 12x12 rounded blocks (3px radius,
// 10px apart) drop 30px while fading to 20% opacity and back, in a
// 2s loop with a 0.2s stagger per block. Painting follows this
// codebase's widget conventions (QPainter + QVariantAnimation,
// animation only while visible), like BarsLoaderWidget. The ink
// defaults to Theme::text(); callers on always-dark surfaces (the
// lyrics backdrop) pin it with setInkColor().
class WaveLoaderWidget : public QWidget
{
    Q_OBJECT
public:
    explicit WaveLoaderWidget(QWidget *parent = nullptr);

    void setInkColor(const QColor &color) { m_ink = color; }

    QSize sizeHint() const override { return QSize(80, 42); }

protected:
    void paintEvent(QPaintEvent *event) override;
    void showEvent(QShowEvent *event) override;
    void hideEvent(QHideEvent *event) override;

private:
    QVariantAnimation *m_animation = nullptr;
    qreal m_phase = 0.0;
    QColor m_ink; // invalid = Theme::text() at paint time
};
