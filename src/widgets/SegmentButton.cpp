#include "SegmentButton.h"

#include "SegmentedTrack.h"
#include "Theme.h"

#include <QPainter>
#include <QPainterPath>
#include <QtMath>

SegmentButton::SegmentButton(const QString &text, QWidget *parent)
    : QPushButton(text, parent)
{
    setCheckable(true);
    setCursor(Qt::PointingHandCursor);
    setFocusPolicy(Qt::NoFocus);
    setAttribute(Qt::WA_Hover, true);
    if (auto *track = dynamic_cast<SegmentedTrack *>(parentWidget()))
        track->registerButton(this);
}

void SegmentButton::paintEvent(QPaintEvent *event)
{
    Q_UNUSED(event);
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing);

    const QRectF rect = QRectF(this->rect()).adjusted(0.5, 0.5, -0.5, -0.5);
    const bool light = Theme::onSandedGlass(this);

    // 0 = pill nowhere under this button, 1 = fully covered. The
    // pill rect is in track coordinates, so compare against this
    // button's geometry in the track, not its local rect.
    qreal coverage = 0.0;
    if (auto *track = dynamic_cast<SegmentedTrack *>(parentWidget())) {
        const QRectF pill = track->pillRect();
        const QRectF mine(geometry());
        if (!pill.isNull() && mine.width() > 0) {
            const qreal overlap = qMax<qreal>(
                0.0, qMin(mine.right(), pill.right())
                         - qMax(mine.left(), pill.left()));
            coverage = qBound<qreal>(0.0, overlap / mine.width(), 1.0);
        }
    } else if (isChecked()) {
        coverage = 1.0;
    }

    if (coverage < 0.98 && (isDown() || underMouse())) {
        QPainterPath pill;
        pill.addRoundedRect(rect, rect.height() / 2.0, rect.height() / 2.0);
        QColor wash = light ? QColor(255, 255, 255, isDown() ? 150 : 95)
                            : QColor(255, 255, 255, isDown() ? 45 : 28);
        wash.setAlpha(int(wash.alpha() * (1.0 - coverage)));
        painter.fillPath(pill, wash);
    }

    const QColor checkedInk = Theme::minimal() ? Theme::text() : QColor(0x14, 0x14, 0x1A);
    QColor plainInk;
    if (light) {
        plainInk = (underMouse() || isDown()) ? QColor(0x14, 0x14, 0x1A)
                                              : QColor(30, 30, 36, 165);
    } else {
        plainInk = (underMouse() || isDown()) ? QColor(255, 255, 255, 235)
                                              : QColor(255, 255, 255, 175);
    }
    const QColor ink = coverage >= 0.99
        ? checkedInk
        : QColor(int(plainInk.red() + (checkedInk.red() - plainInk.red()) * coverage),
                 int(plainInk.green()
                     + (checkedInk.green() - plainInk.green()) * coverage),
                 int(plainInk.blue() + (checkedInk.blue() - plainInk.blue()) * coverage),
                 int(plainInk.alpha()
                     + (checkedInk.alpha() - plainInk.alpha()) * coverage));
    painter.setPen(ink);
    painter.setFont(font());
    painter.drawText(rect.toRect(), Qt::AlignCenter, text());
}

void SegmentButton::enterEvent(QEnterEvent *event)
{
    QPushButton::enterEvent(event);
    update();
}

void SegmentButton::leaveEvent(QEvent *event)
{
    QPushButton::leaveEvent(event);
    update();
}
