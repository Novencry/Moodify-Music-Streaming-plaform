// From Uiverse.io by JkHuger - https://uiverse.io/JkHuger/light-monkey-24
// MIT License, Copyright (c) JkHuger (JkHuger)
#include "WaveLoader.h"

#include "Theme.h"

#include <QHideEvent>
#include <QPainter>
#include <QShowEvent>
#include <QVariantAnimation>

namespace {

// CSS `ease` timing function: cubic-bezier(0.25, 0.1, 0.25, 1.0).
// Solves bezierX(t) = x by bisection and returns bezierY(t); the
// curve is monotonic in x so this converges fast and exactly (the
// sibling loaders approximate their easings with QEasingCurve —
// here the source's named easing is cheap enough to do properly).
qreal cssEase(qreal x)
{
    if (x <= 0.0)
        return 0.0;
    if (x >= 1.0)
        return 1.0;
    constexpr qreal x1 = 0.25, y1 = 0.1, x2 = 0.25, y2 = 1.0;
    auto bezier = [](qreal p1, qreal p2, qreal t) {
        const qreal u = 1.0 - t;
        return 3.0 * u * u * t * p1 + 3.0 * u * t * t * p2 + t * t * t;
    };
    qreal lo = 0.0, hi = 1.0, t = x;
    for (int i = 0; i < 16; ++i) {
        t = (lo + hi) * 0.5;
        if (bezier(x1, x2, t) < x)
            lo = t;
        else
            hi = t;
    }
    return bezier(y1, y2, t);
}

constexpr int kBlockCount = 4;
constexpr int kBlockSize = 12;
constexpr int kBlockGap = 10; // CSS margin-right between blocks
constexpr int kRadius = 3;
constexpr qreal kDropPx = 30.0; // @keyframes wave_23: top 0 -> 30px

} // namespace

WaveLoaderWidget::WaveLoaderWidget(QWidget *parent)
    : QWidget(parent)
{
    setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
    setFixedSize(sizeHint());

    m_animation = new QVariantAnimation(this);
    m_animation->setStartValue(0.0);
    m_animation->setEndValue(1.0);
    m_animation->setDuration(2000); // wave_23: 2s
    m_animation->setLoopCount(-1);
    m_animation->setEasingCurve(QEasingCurve::Linear);
    connect(m_animation, &QVariantAnimation::valueChanged, this,
            [this](const QVariant &value) {
                m_phase = value.toReal();
                update();
            });
}

void WaveLoaderWidget::showEvent(QShowEvent *event)
{
    QWidget::showEvent(event);
    m_animation->start();
}

void WaveLoaderWidget::hideEvent(QHideEvent *event)
{
    m_animation->stop();
    QWidget::hideEvent(event);
}

void WaveLoaderWidget::paintEvent(QPaintEvent *)
{
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing);

    const QColor ink = m_ink.isValid() ? m_ink : Theme::text();
    const int totalWidth = kBlockCount * kBlockSize + (kBlockCount - 1) * kBlockGap;
    const int firstX = (width() - totalWidth) / 2;

    painter.setPen(Qt::NoPen);
    for (int i = 0; i < kBlockCount; ++i) {
        // CSS animation-delay 0s/.2s/.4s/.6s on a 2s loop, as a phase
        // offset (BarsLoaderWidget's convention): block i runs the
        // wave 0.1*i of a cycle behind block 0.
        qreal phase = m_phase + i * 0.1;
        phase -= int(phase);

        // @keyframes wave_23 with `ease` between keyframes:
        // 0% {top:0, opacity:1} 50% {top:30px, opacity:.2} 100% {top:0, opacity:1}
        qreal top = 0.0;
        qreal opacity = 1.0;
        if (phase < 0.5) {
            const qreal t = cssEase(phase * 2.0);
            top = kDropPx * t;
            opacity = 1.0 - 0.8 * t;
        } else {
            const qreal t = cssEase((phase - 0.5) * 2.0);
            top = kDropPx * (1.0 - t);
            opacity = 0.2 + 0.8 * t;
        }

        QColor color = ink;
        color.setAlpha(int(qRound(opacity * 255)));
        painter.setBrush(color);
        painter.drawRoundedRect(
            QRectF(firstX + i * (kBlockSize + kBlockGap), top, kBlockSize, kBlockSize),
            kRadius, kRadius);
    }
}
