#include "ToggleSwitch.h"

#include "Theme.h"

#include <QPainter>
#include <QPropertyAnimation>

ToggleSwitch::ToggleSwitch(QWidget *parent)
    : QAbstractButton(parent)
{
    setCheckable(true);
    setCursor(Qt::PointingHandCursor);
    setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
    setFocusPolicy(Qt::NoFocus);

    m_animation = new QPropertyAnimation(this, "knobPosition", this);
    m_animation->setDuration(170);
    m_animation->setEasingCurve(QEasingCurve::OutCubic);
    connect(this, &QAbstractButton::toggled, this, &ToggleSwitch::animateTo);
}

void ToggleSwitch::setKnobPosition(qreal position)
{
    m_knobPosition = qBound(0.0, position, 1.0);
    update();
}

void ToggleSwitch::nextCheckState()
{
    QAbstractButton::nextCheckState();
}

void ToggleSwitch::animateTo(bool checked)
{
    if (!isVisible()) {
        m_animation->stop();
        setKnobPosition(checked ? 1.0 : 0.0);
        return;
    }
    m_animation->stop();
    m_animation->setStartValue(m_knobPosition);
    m_animation->setEndValue(checked ? 1.0 : 0.0);
    m_animation->start();
}

void ToggleSwitch::paintEvent(QPaintEvent *)
{
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing);

    const qreal h = height();
    const qreal w = width();
    const qreal radius = h / 2.0;



    const qreal position = m_animation && m_animation->state() == QAbstractAnimation::Running
        ? m_knobPosition
        : (isChecked() ? 1.0 : 0.0);

    QColor track(0x3E, 0x3E, 0x48);
    const QColor active = Theme::green();
    track = QColor(
        int(track.red() + (active.red() - track.red()) * position),
        int(track.green() + (active.green() - track.green()) * position),
        int(track.blue() + (active.blue() - track.blue()) * position));

    painter.setPen(Qt::NoPen);
    if (isEnabled()) {
        QColor top = track.lighter(112);
        QLinearGradient glass(QPointF(0, 0), QPointF(0, h));
        glass.setColorAt(0.0, top);
        glass.setColorAt(1.0, track);
        painter.setBrush(glass);
    } else {
        painter.setBrush(QColor(0x3A, 0x3A, 0x3A));
    }
    painter.drawRoundedRect(QRectF(0, 0, w, h), radius, radius);

    const qreal knobSize = h - 6.0;
    const qreal travel = w - knobSize - 6.0;
    const QRectF knob(3.0 + travel * position, 3.0, knobSize, knobSize);
    painter.setBrush(isEnabled() ? QColor(0xFF, 0xFF, 0xFF) : QColor(0x8A, 0x8A, 0x8A));
    painter.drawEllipse(knob);
}
