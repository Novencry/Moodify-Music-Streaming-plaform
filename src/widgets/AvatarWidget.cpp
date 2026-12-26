#include "AvatarWidget.h"

#include "Theme.h"

#include <QEnterEvent>
#include <QFileDialog>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>

AvatarWidget::AvatarWidget(QWidget *parent)
    : QWidget(parent)
{
    setCursor(Qt::PointingHandCursor);
    setAttribute(Qt::WA_Hover);
    setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
}

void AvatarWidget::setIdentity(const QString &name, const QColor &color1, const QColor &color2)
{
    m_name = name;
    m_color1 = color1;
    m_color2 = color2;
    update();
}

void AvatarWidget::setAvatar(const QPixmap &avatar)
{
    m_avatar = avatar;
    m_scaledAvatar = QPixmap();
    update();
}

void AvatarWidget::paintEvent(QPaintEvent *)
{
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setRenderHint(QPainter::SmoothPixmapTransform);

    const int side = qMin(width(), height());
    const QRect circle((width() - side) / 2, (height() - side) / 2, side, side);
    QPainterPath clip;
    clip.addEllipse(QRectF(circle));

    painter.save();
    painter.setClipPath(clip);
    if (!m_avatar.isNull()) {
        // Cache the (potentially large-photo) downscale by bucketed
        // size instead of smooth-scaling the full photo every paint.
        const QSize bucket(qMax(16, ((circle.width() + 15) / 16) * 16),
                           qMax(16, ((circle.height() + 15) / 16) * 16));
        if (m_scaledAvatar.isNull() || m_scaledAvatarForSize != bucket) {
            m_scaledAvatar = m_avatar.scaled(bucket, Qt::KeepAspectRatioByExpanding,
                                             Qt::SmoothTransformation);
            m_scaledAvatarForSize = bucket;
        }
        painter.drawPixmap(circle, m_scaledAvatar);
    } else {
        painter.drawPixmap(circle.topLeft(), Theme::avatar(m_name, m_color1, m_color2, side));
    }

    // Frosted-glass gloss over the avatar.
    if (!Theme::minimal()) {
        QRadialGradient gloss(QPointF(circle.center().x() - side * 0.18,
                                      circle.center().y() - side * 0.28),
                              side * 0.55);
        gloss.setColorAt(0.0, QColor(255, 255, 255, 42));
        gloss.setColorAt(1.0, QColor(255, 255, 255, 0));
        painter.fillRect(circle, gloss);
    }

    if (m_hover) {
        painter.fillRect(circle, QColor(0, 0, 0, 150));
        painter.setPen(Qt::white);
        painter.setFont(Theme::font(qMax(10, side / 12), QFont::DemiBold));
        painter.drawText(circle, Qt::AlignCenter, QStringLiteral("Choose photo"));
    }
    painter.restore();
    if (Theme::minimal())
        return;

    painter.setBrush(Qt::NoBrush);
    painter.setPen(QPen(QColor(255, 255, 255, 40), 1));
    painter.drawEllipse(QRectF(circle).adjusted(0.5, 0.5, -0.5, -0.5));
}

void AvatarWidget::enterEvent(QEnterEvent *event)
{
    m_hover = true;
    update();
    QWidget::enterEvent(event);
}

void AvatarWidget::leaveEvent(QEvent *event)
{
    m_hover = false;
    update();
    QWidget::leaveEvent(event);
}

void AvatarWidget::mouseReleaseEvent(QMouseEvent *event)
{
    if (event->button() == Qt::LeftButton) {
        const QString path = QFileDialog::getOpenFileName(
            this, tr("Choose profile photo"), QString(),
            tr("Images (*.png *.jpg *.jpeg *.bmp *.webp)"));
        if (!path.isEmpty()) {
            QPixmap pixmap(path);
            if (!pixmap.isNull()) {
                m_avatar = pixmap;
                m_scaledAvatar = QPixmap();
                update();
                emit avatarChanged(pixmap);
            }
        }
    }
    QWidget::mouseReleaseEvent(event);
}
