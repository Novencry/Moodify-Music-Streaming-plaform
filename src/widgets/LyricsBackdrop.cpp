#include "LyricsBackdrop.h"

#include "Theme.h"

#include <QCoreApplication>
#include <QImage>
#include <QLinearGradient>
#include <QMetaObject>
#include <QPainter>
#include <QPointer>
#include <QRadialGradient>
#include <QThreadPool>
#include <QTimer>
#include <QVariantAnimation>
#include <QWidget>

namespace {
constexpr int kGlowIntervalMs = 100;
// Everything in the picture is soft, so it is drawn small and enlarged.
constexpr int kReduction = 4;
constexpr int kCoverSide = 480;
}

LyricsBackdrop::LyricsBackdrop(QWidget *page, int fadeMs)
    : QObject(page)
    , m_page(page)
    , m_glowTimer(new QTimer(this))
    , m_settleTimer(new QTimer(this))
    , m_fadeAnimation(new QVariantAnimation(this))
{
    m_glowTimer->setInterval(kGlowIntervalMs);
    connect(m_glowTimer, &QTimer::timeout, this, [this] {
        m_glowSeconds += kGlowIntervalMs / 1000.0;
        invalidate();
    });
    m_settleTimer->setSingleShot(true);
    m_settleTimer->setInterval(120);
    connect(m_settleTimer, &QTimer::timeout, this, &LyricsBackdrop::refresh);
    m_fadeAnimation->setStartValue(0.0);
    m_fadeAnimation->setEndValue(1.0);
    m_fadeAnimation->setDuration(fadeMs);
    m_fadeAnimation->setEasingCurve(Theme::easeOutQuint());
    connect(m_fadeAnimation, &QVariantAnimation::valueChanged, this, [this](const QVariant &value) {
        m_fade = value.toReal();
        if (m_fade >= 1.0)
            m_previousCover = QPixmap();
        invalidate();
    });
}

void LyricsBackdrop::setTrack(const Track &track)
{
    m_track = track;
    invalidate();
}

void LyricsBackdrop::setMoving(bool moving)
{
    if (moving && !m_glowTimer->isActive())
        m_glowTimer->start();
    else if (!moving)
        m_glowTimer->stop();
}

void LyricsBackdrop::release()
{
    setMoving(false);
    m_picture = QPixmap();
    m_dirty = true;
}

void LyricsBackdrop::refreshSoon()
{
    m_settleTimer->start();
}

void LyricsBackdrop::refresh()
{
    QSize size = m_page->size();
    if (size.isEmpty())
        size = QSize(640, 480);
    if (qMax(size.width(), size.height()) > kCoverSide)
        size.scale(kCoverSide, kCoverSide, Qt::KeepAspectRatio);
    const quint64 generation = ++m_generation;
    const QImage art = Theme::coverFor(m_track, 320).toImage();

    // The worker only touches QImages; pixmaps belong to the GUI thread.
    const QPointer<LyricsBackdrop> self(this);
    QThreadPool::globalInstance()->start([art, size, generation, self] {
        const QImage image = Theme::artworkBackdrop(art, size);
        QMetaObject::invokeMethod(
            qApp,
            [image, generation, self] {
                if (self && generation == self->m_generation)
                    self->applyCover(image);
            },
            Qt::QueuedConnection);
    });
}

void LyricsBackdrop::applyCover(const QImage &image)
{
    m_fadeAnimation->stop();
    m_previousCover = image.isNull() ? QPixmap() : m_cover;
    m_cover = QPixmap::fromImage(image);
    m_fade = m_previousCover.isNull() ? 1.0 : 0.0;
    if (!m_previousCover.isNull())
        m_fadeAnimation->start();
    invalidate();
}

// The page repaints whole whenever the picture changes: a part of it would
// otherwise show the new picture inside the old one.
void LyricsBackdrop::invalidate()
{
    m_dirty = true;
    m_page->update();
}

QImage LyricsBackdrop::render(const QSize &size) const
{
    QImage image(size, QImage::Format_RGB32);
    const QRect rect = image.rect();
    QPainter painter(&image);
    painter.setRenderHint(QPainter::SmoothPixmapTransform);

    const auto drawCover = [&painter, &rect](const QPixmap &cover, qreal scale, qreal opacity) {
        const qreal growX = rect.width() * (scale - 1.0) / 2.0;
        const qreal growY = rect.height() * (scale - 1.0) / 2.0;
        painter.setOpacity(opacity);
        painter.drawPixmap(QRectF(rect).adjusted(-growX, -growY, growX, growY), cover,
                           QRectF(cover.rect()));
        painter.setOpacity(1.0);
    };

    if (!m_cover.isNull()) {
        if (!m_previousCover.isNull())
            drawCover(m_previousCover, 1.0, 1.0);
        drawCover(m_cover, 1.06 + 0.04 * m_fade, m_fade);
    } else {
        // No artwork yet: the song's color, darkened, so the page never
        // flashes a light background.
        painter.fillRect(rect, m_track.color1.isValid() ? m_track.color1.darker(230)
                                                        : QColor("#221E27"));
        QLinearGradient shade(0, 0, 0, rect.height());
        shade.setColorAt(0.0, QColor(0, 0, 0, 105));
        shade.setColorAt(0.55, QColor(0, 0, 0, 80));
        shade.setColorAt(1.0, QColor(0, 0, 0, 165));
        painter.fillRect(rect, shade);
        QRadialGradient vignette(QRectF(rect).center(), qMax(rect.width(), rect.height()) * 0.75);
        vignette.setColorAt(0.55, QColor(0, 0, 0, 0));
        vignette.setColorAt(1.0, QColor(0, 0, 0, 140));
        painter.fillRect(rect, vignette);
    }
    Theme::paintBackdropBlobs(painter, rect, m_track.color1, m_track.color2, m_glowSeconds);
    return image;
}

void LyricsBackdrop::paint(QPainter &painter)
{
    const qreal ratio = m_page->devicePixelRatioF();
    const QSize pixels = (QSizeF(m_page->size()) * ratio).toSize();
    if (pixels.isEmpty())
        return;
    if (m_dirty || m_picture.size() != pixels) {
        const QSize small(qMax(1, pixels.width() / kReduction), qMax(1, pixels.height() / kReduction));
        const QImage image = render(small);
        if (m_picture.size() != pixels)
            m_picture = QPixmap(pixels);
        m_picture.setDevicePixelRatio(1.0);
        QPainter enlarge(&m_picture);
        enlarge.setRenderHint(QPainter::SmoothPixmapTransform);
        enlarge.setCompositionMode(QPainter::CompositionMode_Source);
        enlarge.drawImage(QRect(QPoint(), pixels), image);
        enlarge.end();
        m_picture.setDevicePixelRatio(ratio);
        m_dirty = false;
    }
    painter.drawPixmap(0, 0, m_picture);
}
