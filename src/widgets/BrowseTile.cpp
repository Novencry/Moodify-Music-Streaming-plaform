#include "BrowseTile.h"
#include "CardKeyboard.h"
#include "AppContext.h"

#include "ArtworkCache.h"
#include "Theme.h"

#include <QEnterEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QVariantAnimation>

BrowseTile::BrowseTile(moodify::AppContext &context, QWidget *parent)
    : QWidget(parent)
    , m_context(context)
{
    setCursor(Qt::PointingHandCursor);
    CardKeyboard::enable(this);
    setAttribute(Qt::WA_Hover);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);

    m_hoverAnimation = new QVariantAnimation(this);
    m_hoverAnimation->setDuration(190);
    m_hoverAnimation->setEasingCurve(Theme::easeOutQuint());
    connect(m_hoverAnimation, &QVariantAnimation::valueChanged, this,
            [this](const QVariant &value) {
                m_hoverProgress = value.toReal();
                update();
            });

    m_pressAnimation = new QVariantAnimation(this);
    m_pressAnimation->setDuration(180);
    m_pressAnimation->setEasingCurve(Theme::easeOutQuint());
    connect(m_pressAnimation, &QVariantAnimation::valueChanged, this,
            [this](const QVariant &value) {
                m_pressProgress = value.toReal();
                update();
            });
    connect(&m_context.artworkCache, &moodify::ArtworkCache::artworkReady, this,
            [this](const QString &key) {
                if (key == m_coverKey) {
                    m_coverCache = QPixmap();
                    m_coverCacheSize = -1;
                    update();
                }
            });
}

void BrowseTile::animateHover(bool hovered)
{
    m_hoverAnimation->stop();
    m_hoverAnimation->setDuration(
        Theme::scaledDuration(190, m_hoverProgress, hovered ? 1.0 : 0.0));
    m_hoverAnimation->setStartValue(m_hoverProgress);
    m_hoverAnimation->setEndValue(hovered ? 1.0 : 0.0);
    m_hoverAnimation->start();
}

void BrowseTile::animatePress(bool pressed)
{
    if (!m_pressAnimation)
        return;
    m_pressAnimation->stop();
    m_pressAnimation->setDuration(
        Theme::scaledDuration(180, m_pressProgress, pressed ? 1.0 : 0.0));
    m_pressAnimation->setStartValue(m_pressProgress);
    m_pressAnimation->setEndValue(pressed ? 1.0 : 0.0);
    m_pressAnimation->start();
}

void BrowseTile::setCategory(const QString &title, const QColor &color, const QString &coverKey)
{
    m_title = title;
    setAccessibleName(title);
    m_color = color;
    m_coverKey = coverKey;
    m_context.artworkCache.registerInterest(coverKey, this);
    m_coverCache = QPixmap();
    m_coverCacheSize = -1;
    update();
}

void BrowseTile::paintEvent(QPaintEvent *)
{
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setRenderHint(QPainter::SmoothPixmapTransform);

    const qreal pressScale = 1.0 - 0.04 * m_pressProgress;
    if (pressScale < 0.999) {
        painter.translate(width() / 2.0, height() / 2.0);
        painter.scale(pressScale, pressScale);
        painter.translate(-width() / 2.0, -height() / 2.0);
    }

    const qreal hover = m_hoverProgress;
    const QColor hoverColor = m_color.lighter(112);
    const QColor fillColor(
        int(m_color.red() + (hoverColor.red() - m_color.red()) * hover),
        int(m_color.green() + (hoverColor.green() - m_color.green()) * hover),
        int(m_color.blue() + (hoverColor.blue() - m_color.blue()) * hover));

    QPainterPath tile;
    tile.addRoundedRect(QRectF(rect()).adjusted(0, 0, -1, -1), Theme::corner(16), Theme::corner(16));
    painter.setClipPath(tile);
    // Frosted glass tile: translucent vertical gradient + specular edge.
    QColor gradTop = fillColor.lighter(112);
    gradTop.setAlpha(150);
    QColor gradBottom = fillColor;
    gradBottom.setAlpha(120);
    QLinearGradient glass(QPointF(0, 0), QPointF(0, height()));
    glass.setColorAt(0.0, gradTop);
    glass.setColorAt(1.0, gradBottom);
    if (Theme::minimal()) {
        // The genre colour stays as a hint, quiet enough for a grid of them.
        painter.fillPath(tile, QColor::fromHsv(qMax(0, fillColor.hue()), qMin(70, fillColor.saturation()),
                                               int(58 + 10 * hover)));
    } else {
        painter.fillPath(tile, glass);
        painter.setPen(QColor(255, 255, 255, 46));
        painter.drawLine(rect().left() + 10, rect().top() + 1, rect().right() - 10,
                         rect().top() + 1);
    }
    painter.setPen(Qt::NoPen);



    const int artSize = int(qMin(width(), height()) * 3 / 4 * (1.0 + 0.05 * hover));
    // Bucket the requested size: hover animates artSize continuously,
    // which previously re-resolved (and re-scaled) the cover every frame.
    const int bucketSize = ((qMax(64, artSize) + 15) / 16) * 16;
    if (m_coverCache.isNull() || m_coverCacheSize != bucketSize) {
        m_coverCache = Theme::cover(m_coverKey, m_color.darker(140), m_color.lighter(130),
                                    bucketSize);
        m_coverCacheSize = bucketSize;
    }
    const QPixmap &art = m_coverCache;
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
    CardKeyboard::paintFocusRing(this, painter, Theme::corner(Theme::kMediaRadius));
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

void BrowseTile::mousePressEvent(QMouseEvent *event)
{
    if (event->button() == Qt::LeftButton)
        animatePress(true);
    QWidget::mousePressEvent(event);
}

void BrowseTile::mouseReleaseEvent(QMouseEvent *event)
{
    if (event->button() == Qt::LeftButton) {
        animatePress(false);
        if (rect().contains(event->position().toPoint()))
            emit clicked(m_title);
    }
    QWidget::mouseReleaseEvent(event);
}

void BrowseTile::keyPressEvent(QKeyEvent *event)
{
    if (CardKeyboard::isActivationKey(event))
        emit clicked(m_title);
    else
        QWidget::keyPressEvent(event);
}

// A press can end without a release reaching this widget (hidden,
// window deactivated mid-press): drop the pressed scale then.
void BrowseTile::resetPress()
{
    if (m_pressAnimation)
        m_pressAnimation->stop();
    if (m_pressProgress != 0.0) {
        m_pressProgress = 0.0;
        update();
    }
}

void BrowseTile::hideEvent(QHideEvent *event)
{
    resetPress();
    QWidget::hideEvent(event);
}

void BrowseTile::changeEvent(QEvent *event)
{
    if (event->type() == QEvent::ActivationChange && !isActiveWindow())
        resetPress();
    QWidget::changeEvent(event);
}
