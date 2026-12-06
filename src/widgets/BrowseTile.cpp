#include "BrowseTile.h"

#include "Theme.h"

#include <QEnterEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QVariantAnimation>

BrowseTile::BrowseTile(QWidget *parent)
    : QWidget(parent)
{
    setCursor(Qt::PointingHandCursor);
    setAttribute(Qt::WA_Hover);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);

    m_hoverAnimation = new QVariantAnimation(this);
    m_hoverAnimation->setDuration(160);
    m_hoverAnimation->setEasingCurve(QEasingCurve::OutCubic);
    connect(m_hoverAnimation, &QVariantAnimation::valueChanged, this,
            [this](const QVariant &value) {
                m_hoverProgress = value.toReal();
                update();
            });
}

void BrowseTile::animateHover(bool hovered)
{
    m_hoverAnimation->stop();
    m_hoverAnimation->setStartValue(m_hoverProgress);
    m_hoverAnimation->setEndValue(hovered ? 1.0 : 0.0);
    m_hoverAnimation->start();
}

void BrowseTile::setCategory(const QString &title, const QColor &color, const QString &coverKey)
{
    m_title = title;
    m_color = color;
    m_coverKey = coverKey;
    update();
}

void BrowseTile::paintEvent(QPaintEvent *)
{
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setRenderHint(QPainter::SmoothPixmapTransform);

    const qreal hover = m_hoverProgress;
    const QColor hoverColor = m_color.lighter(112);
    const QColor fillColor(
        int(m_color.red() + (hoverColor.red() - m_color.red()) * hover),
        int(m_color.green() + (hoverColor.green() - m_color.green()) * hover),
        int(m_color.blue() + (hoverColor.blue() - m_color.blue()) * hover));

    QPainterPath tile;
    tile.addRoundedRect(QRectF(rect()).adjusted(0, 0, -1, -1), 8, 8);
    painter.setClipPath(tile);
    // Frosted glass tile: translucent vertical gradient + specular edge.
    QColor gradTop = fillColor.lighter(112);
    gradTop.setAlpha(215);
    QColor gradBottom = fillColor;
    gradBottom.setAlpha(185);
    QLinearGradient glass(QPointF(0, 0), QPointF(0, height()));
    glass.setColorAt(0.0, gradTop);
    glass.setColorAt(1.0, gradBottom);
    painter.fillPath(tile, glass);
    painter.setPen(QColor(255, 255, 255, 46));
    painter.drawLine(rect().left() + 10, rect().top() + 1, rect().right() - 10,
                     rect().top() + 1);
    painter.setPen(Qt::NoPen);



    const int artSize = int(qMin(width(), height()) * 3 / 4 * (1.0 + 0.05 * hover));
    const QPixmap art = Theme::cover(m_coverKey, m_color.darker(140), m_color.lighter(130),
                                    qMax(64, artSize));
    painter.save();
    painter.translate(width() - artSize * 0.28, height() - artSize * 0.22);
    painter.rotate(24);
    painter.setOpacity(0.95);
    painter.drawPixmap(QRect(-artSize / 2, -artSize / 2, artSize, artSize), art);
    painter.restore();

    painter.setPen(Qt::NoPen);
    QLinearGradient shade(0, 0, width(), 0);
    shade.setColorAt(0, QColor(0, 0, 0, 70));
    shade.setColorAt(0.7, QColor(0, 0, 0, 0));
    painter.fillRect(rect(), shade);

    painter.setFont(Theme::font(qMax(15, height() / 6), QFont::Bold));
    painter.setPen(QColor(0, 0, 0, 90));
    painter.drawText(QRect(16, 13, width() - 24, 34), Qt::AlignLeft | Qt::AlignVCenter,
                     m_title);
    painter.setPen(Qt::white);
    painter.drawText(QRect(16, 12, width() - 24, 34), Qt::AlignLeft | Qt::AlignVCenter, m_title);
}

void BrowseTile::enterEvent(QEnterEvent *event)
{
    m_hover = true;
    animateHover(true);
    QWidget::enterEvent(event);
}

void BrowseTile::leaveEvent(QEvent *event)
{
    m_hover = false;
    animateHover(false);
    QWidget::leaveEvent(event);
}

void BrowseTile::mouseReleaseEvent(QMouseEvent *event)
{
    if (event->button() == Qt::LeftButton)
        emit clicked(m_title);
    QWidget::mouseReleaseEvent(event);
}
