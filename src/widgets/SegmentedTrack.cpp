#include "SegmentedTrack.h"

#include "Theme.h"

#include <QAbstractButton>
#include <QLinearGradient>
#include <QPainter>
#include <QPainterPath>
#include <QPushButton>
#include <QResizeEvent>
#include <QVariantAnimation>
#include <QtMath>

SegmentedTrack::SegmentedTrack(QWidget *parent)
    : QFrame(parent)
{
    // Deliberately no WA_StyledBackground: it makes the style paint
    // the square QSS frame border under this custom rounded paint.
    m_pillAnimation = new QVariantAnimation(this);
    m_pillAnimation->setStartValue(0.0);
    m_pillAnimation->setEndValue(1.0);
    m_pillAnimation->setEasingCurve(Theme::easeSnap());
    connect(m_pillAnimation, &QVariantAnimation::valueChanged, this,
            [this](const QVariant &value) {
                const qreal t = value.toReal();
                m_pillRect = QRectF(
                    m_pillFrom.x() + (m_pillTo.x() - m_pillFrom.x()) * t,
                    m_pillFrom.y(),
                    m_pillFrom.width()
                        + (m_pillTo.width() - m_pillFrom.width()) * t,
                    m_pillFrom.height());
                update();
                for (QPushButton *button : m_buttons)
                    button->update();
            });
    connect(m_pillAnimation, &QVariantAnimation::finished, this,
            [this] { m_pillRect = m_pillTo; });
}

void SegmentedTrack::registerButton(QPushButton *button)
{
    if (!button || m_buttons.contains(button))
        return;
    m_buttons.append(button);
    connect(button, &QAbstractButton::toggled, this,
            [this, button](bool checked) {
                if (checked)
                    animatePillTo(button);
            });
}

QRectF SegmentedTrack::pillRect() const
{
    if (!m_pillRect.isNull())
        return m_pillRect;
    if (QPushButton *checked = checkedButton())
        return QRectF(checked->geometry());
    return {};
}

void SegmentedTrack::resizeEvent(QResizeEvent *event)
{
    QFrame::resizeEvent(event);
    // Layout pass moved the buttons: settle the pill on the
    // checked button instead of animating from stale geometry.
    m_pillAnimation->stop();
    m_pillRect = QRectF();
    update();
}

void SegmentedTrack::paintEvent(QPaintEvent *event)
{
    Q_UNUSED(event);
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing);

    const QRectF rect = QRectF(this->rect()).adjusted(0.5, 0.5, -0.5, -0.5);
    QPainterPath track;
    track.addRoundedRect(rect, rect.height() / 2.0, rect.height() / 2.0);

    if (Theme::minimal()) {
        painter.fillPath(track, Theme::card());
        painter.setPen(Qt::NoPen);
    } else if (Theme::onSandedGlass(this)) {
        QLinearGradient fill(rect.topLeft(), rect.bottomLeft());
        fill.setColorAt(0.0, QColor(255, 255, 255, 120));
        fill.setColorAt(1.0, QColor(255, 255, 255, 60));
        painter.fillPath(track, fill);
        painter.setPen(QColor(255, 255, 255, 150));
    } else {
        painter.fillPath(track, QColor(255, 255, 255, 16));
        painter.setPen(QColor(255, 255, 255, 40));
    }
    painter.drawPath(track);

    // Sliding selection pill (under the buttons).
    const QRectF pill = pillRect();
    if (!pill.isNull() && pill.width() > 0) {
        QPainterPath pillPath;
        pillPath.addRoundedRect(pill, pill.height() / 2.0, pill.height() / 2.0);
        QLinearGradient fill(pill.topLeft(), pill.bottomLeft());
        fill.setColorAt(0.0, QColor(255, 255, 255, 212));
        fill.setColorAt(0.5, QColor(244, 246, 249, 196));
        fill.setColorAt(1.0, QColor(222, 227, 234, 182));
        painter.setPen(Qt::NoPen);
        if (Theme::minimal())
            painter.fillPath(pillPath, Theme::text());
        else
            painter.fillPath(pillPath, fill);
    }
}

QPushButton *SegmentedTrack::checkedButton() const
{
    for (QPushButton *button : m_buttons) {
        if (button->isChecked())
            return button;
    }
    return nullptr;
}

void SegmentedTrack::animatePillTo(QPushButton *button)
{
    const QRectF target(button->geometry());
    if (target.width() <= 0 || !isVisible()) {
        // Pre-layout geometry is bogus (e.g. the default 100x30);
        // clear instead of storing it so pillRect() falls back to
        // the checked button's real geometry once laid out.
        m_pillAnimation->stop();
        m_pillRect = QRectF();
        update();
        return;
    }
    const QRectF start = pillRect();
    if (start.isNull() || start == target) {
        m_pillRect = target;
        update();
        return;
    }
    m_pillFrom = start;
    m_pillTo = target;
    const qreal distance = qAbs(target.center().x() - start.center().x());
    m_pillAnimation->setDuration(qBound(170, int(170 + distance * 0.4), 280));
    m_pillAnimation->stop();
    m_pillAnimation->start();
}
