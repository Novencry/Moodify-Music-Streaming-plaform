// From Uiverse.io by aryamitra06 - https://uiverse.io/aryamitra06/silent-lion-21
// MIT License, Copyright (c) aryamitra06 (Aryamitra Chaudhuri)
#include "BarsLoader.h"

#include "Theme.h"

#include <QPainter>
#include <QShowEvent>
#include <QHideEvent>
#include <QVariantAnimation>

BarsLoaderWidget::BarsLoaderWidget(QWidget *parent)
    : QWidget(parent)
{
    setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
    setFixedSize(sizeHint());

    m_animation = new QVariantAnimation(this);
    m_animation->setStartValue(0.0);
    m_animation->setEndValue(1.0);
    m_animation->setDuration(1000);
    m_animation->setLoopCount(-1);
    m_animation->setEasingCurve(QEasingCurve::Linear);
    connect(m_animation, &QVariantAnimation::valueChanged, this,
            [this](const QVariant &value) {
                m_phase = value.toReal();
                update();
            });
}

void BarsLoaderWidget::showEvent(QShowEvent *event)
{
    QWidget::showEvent(event);
    m_animation->start();
}

void BarsLoaderWidget::hideEvent(QHideEvent *event)
{
    m_animation->stop();
    QWidget::hideEvent(event);
}

void BarsLoaderWidget::paintEvent(QPaintEvent *)
{
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing);

    const QColor ink = Theme::text();
    const int heights[3] = {20, 35, 20};
    const qreal delays[3] = {0.0, 0.25, 0.5};

    const int centerY = height() / 2;
    int x = (width() - (3 * 3 + 2 * 5)) / 2;
    for (int i = 0; i < 3; ++i) {
        // CSS animation-delay phase offset within the 1s loop.
        qreal phase = m_phase + delays[i];
        phase -= int(phase);

        // scale-up4 keyframes: scaleY 1 -> 1.5 at 20% -> 1 at 40% -> 1.
        qreal scale = 1.0;
        if (phase < 0.2)
            scale = 1.0 + 2.5 * phase;
        else if (phase < 0.4)
            scale = 1.5 - 2.5 * (phase - 0.2);

        // Brightness: rgba(ink, .5) -> full ink at 20% -> back over
        // the remainder of the loop.
        qreal alpha = 0.5;
        if (phase < 0.2)
            alpha = 0.5 + 0.5 * (phase / 0.2);
        else
            alpha = 1.0 - 0.5 * ((phase - 0.2) / 0.8);

        QColor color = ink;
        color.setAlpha(int(qRound(alpha * 255)));
        painter.setPen(Qt::NoPen);
        painter.setBrush(color);

        const int barHeight = int(qRound(heights[i] * scale));
        const QRect bar(x, centerY - barHeight / 2, 3, barHeight);
        painter.drawRoundedRect(bar, 1.5, 1.5);
        x += 3 + 5;
    }
}
