#include "CoverWidget.h"
#include "AppContext.h"

#include "ArtworkCache.h"
#include "Theme.h"

#include <QEnterEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPointer>
#include <QVariantAnimation>

CoverWidget::CoverWidget(moodify::AppContext &context, QWidget *parent)
    : QWidget(parent)
    , m_context(context)
{
    setAttribute(Qt::WA_Hover);
    setCursor(Qt::PointingHandCursor);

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

    m_coverFadeAnimation = new QVariantAnimation(this);
    m_coverFadeAnimation->setDuration(320);
    m_coverFadeAnimation->setEasingCurve(Theme::easeOutQuint());
    m_coverFadeAnimation->setStartValue(0.35);
    m_coverFadeAnimation->setEndValue(1.0);
    connect(m_coverFadeAnimation, &QVariantAnimation::valueChanged, this,
            [this](const QVariant &value) {
                m_coverFade = value.toReal();
                update();
            });
}

void CoverWidget::animateHover(bool hovered)
{
    m_hoverAnimation->stop();
    m_hoverAnimation->setDuration(
        Theme::scaledDuration(190, m_hoverProgress, hovered ? 1.0 : 0.0));
    m_hoverAnimation->setStartValue(m_hoverProgress);
    m_hoverAnimation->setEndValue(hovered ? 1.0 : 0.0);
    m_hoverAnimation->start();
}

void CoverWidget::animatePress(bool pressed)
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

void CoverWidget::setCover(const QPixmap &cover)
{
    m_coverKey.clear();
    m_cover = cover;
    m_scaledCover = QPixmap();
    m_scaledForSize = QSize();
    m_liveScaledCover = QPixmap();
    m_liveScaledForSize = QSize();
    m_liveCacheKey = 0;
    m_coverFade = 0.35;
    if (m_coverFadeAnimation)
        m_coverFadeAnimation->start();
    update();
}

void CoverWidget::setCover(const QString &key, const QColor &color1, const QColor &color2)
{
    m_coverKey = key;
    m_context.artworkCache.registerInterest(key, this);
    m_cover = Theme::cover(key, color1, color2, qMax(64, qMax(width(), height())));
    m_scaledCover = QPixmap();
    m_scaledForSize = QSize();
    m_liveScaledCover = QPixmap();
    m_liveScaledForSize = QSize();
    m_liveCacheKey = 0;
    m_coverFade = 0.35;
    if (m_coverFadeAnimation)
        m_coverFadeAnimation->start();
    update();
}

void CoverWidget::setCircular(bool circular)
{
    m_circular = circular;
    update();
}

void CoverWidget::setCornerRadius(int radius)
{
    m_radius = radius;
    update();
}

void CoverWidget::setHoverPlayEnabled(bool enabled)
{
    m_hoverPlay = enabled;
    update();
}

QRect CoverWidget::playButtonRect() const
{
    const int diameter = qMin(42, qMax(28, qMin(width(), height()) / 3));
    return QRect(width() - diameter - 8, height() - diameter - 8, diameter, diameter);
}

void CoverWidget::paintEvent(QPaintEvent *)
{
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setRenderHint(QPainter::SmoothPixmapTransform);

    // Android press feedback: shrink toward the center while pressed.
    const qreal pressScale = 1.0 - 0.03 * m_pressProgress;
    if (pressScale < 0.999) {
        painter.translate(width() / 2.0, height() / 2.0);
        painter.scale(pressScale, pressScale);
        painter.translate(-width() / 2.0, -height() / 2.0);
    }

    QPainterPath clip;
    if (m_circular)
        clip.addEllipse(QRectF(rect()));
    else
        clip.addRoundedRect(QRectF(rect()), Theme::corner(m_radius), Theme::corner(m_radius));
    painter.setClipPath(clip);

    // Live cache query for key-based covers: artwork that finished loading
    // (or was refetched after eviction) after setCover() must replace the
    // placeholder snapshot taken at set time.
    bool drewLiveArtwork = false;
    if (!m_coverKey.isEmpty()) {
        const QPixmap live = m_context.artworkCache.artworkFor(
            m_coverKey, qMax(width(), height()));
        if (!live.isNull()) {
            // Center-crop like the snapshot path below; drawing straight
            // into rect() would stretch landscape thumbnails into the
            // square widget. Cached per (source cacheKey, bucket):
            // paint runs per hover-animation frame, and re-scaling
            // smoothly every frame was pure GUI-thread waste.
            const auto bucket = [](int value) { return qMax(16, qCeil(value / 16) * 16); };
            const QSize bucketSize(bucket(width()), bucket(height()));
            const qint64 cacheKey = live.cacheKey();
            if (m_liveScaledCover.isNull() || m_liveScaledForSize != bucketSize
                || m_liveCacheKey != cacheKey) {
                m_liveScaledCover = live.scaled(bucketSize, Qt::KeepAspectRatioByExpanding,
                                                Qt::SmoothTransformation);
                m_liveScaledForSize = bucketSize;
                m_liveCacheKey = cacheKey;
            }
            painter.save();
            painter.setOpacity(m_coverFade);
            painter.drawPixmap(rect().center() - QPoint(m_liveScaledCover.width() / 2,
                                                        m_liveScaledCover.height() / 2),
                               m_liveScaledCover);
            painter.restore();
            drewLiveArtwork = true;
            // Promote the live artwork to the snapshot paint: if the
            // cache later evicts this key (least-accessed, after
            // minutes of browsing), the widget must keep showing the
            // real cover instead of reverting to the placeholder
            // gradient captured at setCover() time.
            m_cover = live;
        } else {
            m_context.artworkCache.ensureArtwork(m_coverKey);
        }
    }

    if (drewLiveArtwork) {
        // Real artwork drawn above.
    } else if (!m_cover.isNull()) {


        const auto bucket = [](int value) { return qMax(16, qCeil(value / 16) * 16); };
        const QSize bucketSize(bucket(width()), bucket(height()));
        if (m_scaledCover.isNull() || m_scaledForSize != bucketSize) {
            m_scaledCover = m_cover.scaled(bucketSize, Qt::KeepAspectRatioByExpanding,
                                           Qt::SmoothTransformation);
            m_scaledForSize = bucketSize;
        }
        painter.save();
        painter.setOpacity(m_coverFade);
        painter.drawPixmap(rect().center() - QPoint(m_scaledCover.width() / 2,
                                                    m_scaledCover.height() / 2),
                           m_scaledCover);
        painter.restore();
    } else {
        const QColor hover = Theme::hover();
        QColor gradTop = hover.lighter(112);
        gradTop.setAlpha(qMin(255, hover.alpha() + 16));
        QLinearGradient glass(rect().topLeft(), rect().bottomLeft());
        glass.setColorAt(0.0, gradTop);
        glass.setColorAt(1.0, hover);
        painter.fillRect(rect(), glass);
        painter.drawPixmap(rect().center() - QPoint(16, 16),
                           Theme::iconPixmap(QStringLiteral("music"), Theme::muted(), 32));
    }

    if (m_hoverPlay && m_hoverProgress > 0.01) {
        const qreal hover = m_hoverProgress;
        painter.setClipping(false);
        painter.fillRect(rect(), QColor(0, 0, 0, int(40 * hover)));
        const QRect fullButton = playButtonRect();
        const int diameter = qMax(8, int(fullButton.width() * (0.65 + 0.35 * hover)));
        const QRect button(fullButton.center().x() - diameter / 2,
                           fullButton.center().y() - diameter / 2 + int((1.0 - hover) * 8),
                           diameter, diameter);
        painter.save();
        painter.setOpacity(hover);
        painter.setPen(Qt::NoPen);
        // Android overlay play button: surface circle, contrasting glyph.
        painter.setBrush(QColor(255, 255, 255, 240));
        painter.drawEllipse(button);
        const QPixmap icon = Theme::iconPixmap(QStringLiteral("play"), Qt::black, 20);
        painter.drawPixmap(button.center() - QPoint(icon.width() / 2, icon.height() / 2), icon);
        painter.restore();
    }
}

void CoverWidget::enterEvent(QEnterEvent *event)
{
    m_hover = true;
    animateHover(true);
    QWidget::enterEvent(event);
}

void CoverWidget::leaveEvent(QEvent *event)
{
    m_hover = false;
    animateHover(false);
    QWidget::leaveEvent(event);
}

void CoverWidget::mousePressEvent(QMouseEvent *event)
{
    if (event->button() == Qt::LeftButton)
        animatePress(true);
    QWidget::mousePressEvent(event);
}

void CoverWidget::mouseReleaseEvent(QMouseEvent *event)
{
    if (event->button() == Qt::LeftButton) {
        animatePress(false);
        const QPointer<CoverWidget> self(this);
        if (rect().contains(event->position().toPoint()))
            emit clicked();
        if (!self)
            return;
    }
    QWidget::mouseReleaseEvent(event);
}

// A press can end without a release reaching this widget (hidden,
// window deactivated mid-press): drop the pressed scale then.
void CoverWidget::resetPress()
{
    if (m_pressAnimation)
        m_pressAnimation->stop();
    if (m_pressProgress != 0.0) {
        m_pressProgress = 0.0;
        update();
    }
}

void CoverWidget::hideEvent(QHideEvent *event)
{
    resetPress();
    QWidget::hideEvent(event);
}

void CoverWidget::changeEvent(QEvent *event)
{
    if (event->type() == QEvent::ActivationChange && !isActiveWindow())
        resetPress();
    QWidget::changeEvent(event);
}
