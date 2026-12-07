// From Uiverse.io by bilal_9731 - https://uiverse.io/bilal_9731/new-moose-50
// MIT License, Copyright (c) bilal_9731 (Bilal Bostan)
#include "CandleLoader.h"

#include <QHideEvent>
#include <QPainter>
#include <QShowEvent>
#include <QVariantAnimation>

namespace {

// Per-candle geometry from the source CSS custom properties:
// body bottom/height and wick bottom/height, all as % of the candle
// box height (110% of the 80px chart). Delay staggers by 0.065s.
struct CandleSpec {
    qreal bodyBottomPct;
    qreal bodyHeightPct;
    qreal wickBottomPct;
    qreal wickHeightPct;
    qreal delayMs;
};
constexpr CandleSpec kCandles[18] = {
    {7.1, 18.93, 0.0, 31.95, 0.0},
    {26.04, 2.37, 19.41, 14.91, 65.0},
    {28.64, 4.5, 16.92, 21.66, 130.0},
    {31.42, 3.43, 19.76, 27.93, 195.0},
    {31.42, 15.44, 27.43, 28.07, 260.0},
    {46.54, 0.28, 43.43, 24.38, 325.0},
    {35.86, 8.7, 29.7, 24.5, 390.0},
    {11.67, 24.19, 5.33, 31.83, 455.0},
    {11.83, 15.1, 7.93, 24.97, 520.0},
    {27.81, 12.04, 27.69, 28.17, 585.0},
    {39.85, 28.25, 39.53, 28.58, 650.0},
    {70.8, 6.27, 60.96, 24.84, 715.0},
    {75.8, 2.71, 68.38, 31.62, 780.0},
    {67.23, 8.71, 64.8, 24.97, 845.0},
    {67.81, 7.85, 57.54, 27.55, 910.0},
    {70.08, 6.14, 55.68, 21.83, 975.0},
    {66.39, 3.69, 58.11, 26.11, 1040.0},
    {64.8, 9.78, 45.47, 29.61, 1105.0},
};
constexpr qreal kLoopMs = 2600.0;
constexpr qreal kChartHeight = 80.0;
constexpr qreal kCandleBoxHeight = kChartHeight * 1.1;
constexpr qreal kCandleWidth = 6.0;
constexpr qreal kGap = 4.0;

// @keyframes fade (source): 0% {opacity 0, scaleY 0}, 10% {1, 1.5},
// 50% {1, 1.35}, 70% {0, 1.5}, 100% {0, 0} — ease-in-out per segment.
void fadeKeyframes(qreal phase, qreal &opacity, qreal &scaleY)
{
    struct Frame {
        qreal at;
        qreal opacity;
        qreal scaleY;
    };
    static constexpr Frame kFrames[] = {
        {0.0, 0.0, 0.0},
        {0.1, 1.0, 1.5},
        {0.5, 1.0, 1.35},
        {0.7, 0.0, 1.5},
        {1.0, 0.0, 0.0},
    };
    for (int i = 0; i + 1 < 5; ++i) {
        if (phase <= kFrames[i + 1].at) {
            const qreal span = kFrames[i + 1].at - kFrames[i].at;
            qreal t = span > 0 ? (phase - kFrames[i].at) / span : 0.0;
            // CSS ease-in-out ≈ cubic-bezier(0.42, 0, 0.58, 1); the
            // sine easing is visually equivalent at these durations.
            t = QEasingCurve(QEasingCurve::InOutSine).valueForProgress(qBound(0.0, t, 1.0));
            opacity = kFrames[i].opacity
                      + (kFrames[i + 1].opacity - kFrames[i].opacity) * t;
            scaleY = kFrames[i].scaleY
                     + (kFrames[i + 1].scaleY - kFrames[i].scaleY) * t;
            return;
        }
    }
    opacity = 0.0;
    scaleY = 0.0;
}

} // namespace

CandleLoaderWidget::CandleLoaderWidget(QWidget *parent)
    : QWidget(parent)
{
    setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
    setFixedSize(sizeHint());

    m_animation = new QVariantAnimation(this);
    m_animation->setStartValue(0.0);
    m_animation->setEndValue(1.0);
    m_animation->setDuration(int(kLoopMs));
    m_animation->setLoopCount(-1);
    m_animation->setEasingCurve(QEasingCurve::Linear);
    connect(m_animation, &QVariantAnimation::valueChanged, this,
            [this](const QVariant &value) {
                m_elapsedMs = value.toReal() * kLoopMs;
                update();
            });
}

void CandleLoaderWidget::showEvent(QShowEvent *event)
{
    QWidget::showEvent(event);
    m_animation->start();
}

void CandleLoaderWidget::hideEvent(QHideEvent *event)
{
    m_animation->stop();
    QWidget::hideEvent(event);
}

void CandleLoaderWidget::paintEvent(QPaintEvent *)
{
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing);

    // The chart scales with the widget's height (design size 144px),
    // so callers can enlarge it via setFixedSize (the intro splash
    // does) while the default size matches the source CSS proportions.
    const qreal s = height() / 144.0;
    const qreal chartHeight = kChartHeight * s;
    const qreal boxHeight = kCandleBoxHeight * s;
    const qreal candleWidth = kCandleWidth * s;
    const qreal gap = kGap * s;

    const qreal chartWidth = 18 * candleWidth + 17 * gap;
    const qreal chartLeft = (width() - chartWidth) / 2.0;
    const qreal chartBottom = (height() + chartHeight) / 2.0;
    const qreal boxTop = chartBottom - boxHeight;
    const qreal boxBottom = chartBottom;
    const qreal centerY = (boxTop + boxBottom) / 2.0;

    const auto scaledRect = [&](qreal x, qreal w, qreal yBottomPct, qreal hPct,
                                qreal scaleY) {
        const qreal unscaledBottom = boxBottom - (yBottomPct / 100.0) * boxHeight;
        const qreal unscaledTop = unscaledBottom - (hPct / 100.0) * boxHeight;
        const qreal top = centerY - (centerY - unscaledTop) * scaleY;
        const qreal bottomScaled = centerY + (unscaledBottom - centerY) * scaleY;
        return QRectF(x, top, w, qMax(0.0, bottomScaled - top));
    };

    for (int i = 0; i < 18; ++i) {
        const CandleSpec &spec = kCandles[i];
        const qreal x = chartLeft + i * (candleWidth + gap);

        qreal opacity = 1.0;
        qreal scaleY = 1.0;
        const qreal localMs = m_elapsedMs - spec.delayMs;
        if (localMs >= 0) {
            qreal phase = localMs / kLoopMs;
            phase -= int(phase);
            fadeKeyframes(phase, opacity, scaleY);
        }
        // Before the animation-delay elapses the source CSS shows the
        // un-animated state (opacity 1, scaleY 1); handled above.

        const QRectF body = scaledRect(x, candleWidth, spec.bodyBottomPct,
                                       spec.bodyHeightPct, scaleY);
        const QRectF wick = scaledRect(x + candleWidth * 0.63 - 0.5 * s, qMax(1.0, s),
                                       spec.wickBottomPct, spec.wickHeightPct, scaleY);

        QColor glow(255, 255, 255, int(qRound(opacity * 70)));
        QColor core(255, 255, 255, int(qRound(opacity * 255)));

        painter.setPen(Qt::NoPen);
        painter.setBrush(glow);
        painter.drawRect(body.adjusted(-2 * s, -2 * s, 2 * s, 2 * s));
        painter.setBrush(core);
        painter.drawRect(body);
        painter.drawRect(wick);
    }
}
