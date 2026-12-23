#include "ToggleSwitch.h"

#include "Theme.h"

#include <QFocusEvent>
#include <QKeyEvent>
#include <QPainter>
#include <QPropertyAnimation>

ToggleSwitch::ToggleSwitch(QWidget *parent)
    : QAbstractButton(parent)
{
    setCheckable(true);
    setCursor(Qt::PointingHandCursor);
    setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
    setFocusPolicy(Qt::StrongFocus);

    m_animation = new QPropertyAnimation(this, "knobPosition", this);
    m_animation->setDuration(210);
    // Small spring overshoot: the knob clicks into place and settles
    // back a hair — the "snap" in the switch's feel.
    m_animation->setEasingCurve(Theme::easeSnap());
    connect(this, &QAbstractButton::toggled, this, &ToggleSwitch::animateTo);
}

void ToggleSwitch::setKnobPosition(qreal position)
{
    // Room for the easeSnap overshoot past either end (the paint
    // extrapolates the track color/knob by the same fraction).
    m_knobPosition = qBound(-0.06, position, 1.06);
    update();
}

void ToggleSwitch::nextCheckState()
{
    QAbstractButton::nextCheckState();
}

void ToggleSwitch::keyPressEvent(QKeyEvent *event)
{
    // Space is handled by QAbstractButton; a switch also flips on Enter.
    if (event->key() == Qt::Key_Return || event->key() == Qt::Key_Enter) {
        click();
        return;
    }
    QAbstractButton::keyPressEvent(event);
}

void ToggleSwitch::focusInEvent(QFocusEvent *event)
{
    m_keyboardFocus = Theme::isKeyboardFocusReason(event->reason());
    QAbstractButton::focusInEvent(event);
    update();
}

void ToggleSwitch::focusOutEvent(QFocusEvent *event)
{
    m_keyboardFocus = false;
    QAbstractButton::focusOutEvent(event);
    update();
}

void ToggleSwitch::animateTo(bool checked)
{
    if (!isVisible()) {
        m_animation->stop();
        setKnobPosition(checked ? 1.0 : 0.0);
        return;
    }
    m_animation->stop();
    m_animation->setDuration(
        Theme::scaledDuration(210, m_knobPosition, checked ? 1.0 : 0.0));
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
        QColor top = Theme::minimal() ? track : track.lighter(112);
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

    if (hasFocus() && m_keyboardFocus)
        Theme::paintFocusRing(&painter, this, QRectF(0, 0, w, h), radius);
}
