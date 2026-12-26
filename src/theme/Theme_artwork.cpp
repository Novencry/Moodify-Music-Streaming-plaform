#include "Theme.h"
#include "Theme_p.h"

#include "ArtworkCache.h"
#include "Track.h"

#include <QFontMetrics>
#include <QHash>
#include <QLinearGradient>
#include <QPainter>
#include <QRadialGradient>

using namespace moodify;

namespace Theme {
namespace {





int quantizeCoverSize(int size)
{
    static const int buckets[] = {16, 24, 32, 40, 48, 56, 64, 80, 96, 128,
                                  160, 192, 224, 256, 320, 384, 512};
    for (const int bucket : buckets) {
        if (size <= bucket)
            return bucket;
    }
    return 512;
}

// White lyrics sit on the backdrop and the glows are screened over it, so
// both share one brightness limit: the backdrop takes most of it and the
// glows may add up to the rest.
constexpr qreal kBackdropLuma = 0.30;
constexpr qreal kGlowLuma = 0.11;

qreal luma(const QColor &color)
{
    return 0.2126 * color.redF() + 0.7152 * color.greenF() + 0.0722 * color.blueF();
}

}

QPixmap cover(const QString &key, const QColor &color1, const QColor &color2, int requestedSize)
{
    const int size = quantizeCoverSize(qMax(1, requestedSize));

    if (const QPixmap artwork = ArtworkCache::instance()->artworkFor(key, size);
        !artwork.isNull())
        return artwork;

    static QHash<QString, QPixmap> cache;
    const QString cacheKey = key + QLatin1Char('|') + color1.name() + QLatin1Char('|')
        + color2.name() + QLatin1Char('|') + QString::number(size);
    const auto cached = cache.constFind(cacheKey);
    if (cached != cache.constEnd())
        return cached.value();

    QPixmap pixmap(size, size);
    pixmap.fill(Qt::transparent);
    QPainter painter(&pixmap);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setRenderHint(QPainter::SmoothPixmapTransform);

    const QRectF rect(0, 0, size, size);
    QLinearGradient gradient(0, 0, size, size);
    gradient.setColorAt(0.0, color1);
    gradient.setColorAt(1.0, color2);
    painter.fillRect(rect, gradient);

    const uint seed = uint(qHash(key));
    const int variant = int(seed % 5u);
    painter.save();
    if (variant == 0) {
        painter.setBrush(QColor(255, 255, 255, 34));
        painter.setPen(Qt::NoPen);
        painter.drawEllipse(QPointF(size * 0.78, size * 0.22), size * 0.34, size * 0.34);
        painter.setBrush(QColor(0, 0, 0, 46));
        painter.drawEllipse(QPointF(size * 0.18, size * 0.82), size * 0.30, size * 0.30);
    } else if (variant == 1) {
        painter.translate(size * 0.5, size * 0.5);
        painter.rotate(45);
        painter.setPen(Qt::NoPen);
        painter.setBrush(QColor(255, 255, 255, 20));
        for (int i = -4; i <= 4; ++i)
            painter.drawRoundedRect(QRectF(i * size * 0.16 - size * 0.035, -size, size * 0.07, size * 2),
                                   size * 0.03, size * 0.03);
    } else if (variant == 2) {
        painter.setBrush(Qt::NoBrush);
        painter.setPen(QPen(QColor(255, 255, 255, 38), qMax(1.0, size * 0.012)));
        for (int i = 1; i <= 5; ++i)
            painter.drawEllipse(QPointF(size * 0.52, size * 0.46), size * 0.08 * i, size * 0.08 * i);
    } else if (variant == 3) {
        painter.setPen(Qt::NoPen);
        painter.setBrush(QColor(255, 255, 255, 46));
        const int bars = 9;
        const qreal barWidth = size * 0.055;
        const qreal gap = size * 0.035;
        const qreal total = bars * barWidth + (bars - 1) * gap;
        qreal x = (size - total) / 2.0;
        for (int i = 0; i < bars; ++i) {
            const qreal h = size * (0.10 + 0.055 * ((seed >> (i * 3)) & 0x7));
            painter.drawRoundedRect(QRectF(x, size * 0.82 - h, barWidth, h), barWidth / 2, barWidth / 2);
            x += barWidth + gap;
        }
    } else {
        painter.setPen(Qt::NoPen);
        painter.setBrush(QColor(255, 255, 255, 28));
        painter.translate(size * 0.62, size * 0.38);
        painter.rotate(-18);
        painter.drawRoundedRect(QRectF(-size * 0.22, -size * 0.22, size * 0.44, size * 0.44),
                               size * 0.08, size * 0.08);
        painter.setBrush(QColor(0, 0, 0, 40));
        painter.drawRoundedRect(QRectF(-size * 0.10, -size * 0.10, size * 0.44, size * 0.44),
                               size * 0.08, size * 0.08);
    }
    painter.restore();

    QRadialGradient glow(QPointF(size * 0.28, size * 0.2), size * 0.9);
    glow.setColorAt(0.0, QColor(255, 255, 255, 36));
    glow.setColorAt(1.0, QColor(0, 0, 0, 0));
    painter.fillRect(rect, glow);

    const QString text = initials(key);
    if (!text.isEmpty()) {
        QFont f = font(qMax(12, int(size * 0.19)), QFont::Black);
        painter.setFont(f);
        painter.setPen(QColor(255, 255, 255, 220));
        const QFontMetrics metrics(f);
        const int textWidth = metrics.horizontalAdvance(text);
        painter.drawText(QPointF(size - textWidth - size * 0.08, size - size * 0.08), text);
    }

    // Gradual trim (see iconPixmap): clear-all here regenerated
    // every placeholder gradient in the middle of a repaint burst.
    while (cache.size() > 256)
        cache.remove(cache.begin().key());
    cache.insert(cacheKey, pixmap);
    return pixmap;
}

QPixmap coverFor(const Track &track, int size)
{
    return cover(ArtworkCache::keyFor(track),
                 track.color1.isValid() ? track.color1 : QColor(0x28, 0x28, 0x28),
                 track.color2.isValid() ? track.color2 : QColor(0x53, 0x53, 0x53), size);
}

QImage artworkBackdrop(const QImage &art, const QSize &targetSize)
{
    if (art.isNull() || targetSize.isEmpty())
        return QImage();

    // Multi-pass smoothing: repeated halving-ish downscales blur far
    // better than a single scaled() and stays cheap at backdrop sizes.
    QImage small = art.scaledToWidth(96, Qt::SmoothTransformation);
    small = small.scaledToWidth(32, Qt::SmoothTransformation);
    small = small.scaledToWidth(12, Qt::SmoothTransformation);
    QImage full = small.scaled(targetSize, Qt::KeepAspectRatioByExpanding,
                               Qt::SmoothTransformation);

    // Android BLUR_GRADIENT ("player background" in the Android app):
    // the heavily blurred artwork (48dp blur there, the 12px upscale
    // here) carries a vertical gradient built from the artwork's own
    // comfortable colors at alphas .55/.48/.42/.38/.35 (stops
    // 0/.2/.5/.8/1) over a flat black 0.05. The average of the tiny
    // image is the seed color; the lower stops darken toward black.
    QColor seed(0x59, 0x59, 0x59);
    {
        double r = 0, g = 0, b = 0;
        int count = 0;
        for (int y = 0; y < small.height(); ++y) {
            for (int x = 0; x < small.width(); ++x) {
                const QColor c = small.pixelColor(x, y);
                r += c.redF(); g += c.greenF(); b += c.blueF(); ++count;
            }
        }
        if (count > 0)
            seed = QColor::fromRgbF(r / count, g / count, b / count);
        int h, s, v;
        seed.getHsv(&h, &s, &v);
        // ensureComfortableColor (Android): saturation >= 0.32, value
        // clamped to 0.15..0.58 so white text stays readable.
        s = qMax(s, int(0.32 * 255));
        v = qBound(int(0.15 * 255), v, int(0.58 * 255));
        seed = QColor::fromHsv(h, s, v);
    }
    const auto mixTo = [](const QColor &from, const QColor &to, qreal t, int alpha) {
        QColor result(int(from.red() + (to.red() - from.red()) * t),
                      int(from.green() + (to.green() - from.green()) * t),
                      int(from.blue() + (to.blue() - from.blue()) * t));
        result.setAlpha(alpha);
        return result;
    };
    const QColor black(0, 0, 0);
    const QColor c1 = mixTo(seed, black, 0.30, 107); // 0.42 * 255
    const QColor c2 = mixTo(seed, black, 0.60, 89);  // 0.35 * 255

    QPainter painter(&full);
    QLinearGradient shade(0, 0, 0, full.height());
    shade.setColorAt(0.0, mixTo(seed, seed, 0.0, 140));              // c0 @ .55
    shade.setColorAt(0.2, mixTo(seed, c1, 0.3, 122));                // lerp(c0,c1,.3) @ .48
    shade.setColorAt(0.5, c1);                                       // c1 @ .42
    shade.setColorAt(0.8, mixTo(c1, c2, 0.6, 97));                   // lerp(c1,c2,.6) @ .38
    shade.setColorAt(1.0, c2);                                       // c2 @ .35
    painter.fillRect(full.rect(), shade);
    painter.fillRect(full.rect(), QColor(0, 0, 0, 13)); // flat black @ .05
    QRadialGradient vignette(QPointF(full.width() / 2.0, full.height() / 2.0),
                             qMax(full.width(), full.height()) * 0.75);
    vignette.setColorAt(0.55, QColor(0, 0, 0, 0));
    vignette.setColorAt(1.0, QColor(0, 0, 0, 100));
    painter.fillRect(full.rect(), vignette);

    // A white or pastel cover is still light here. Darkening the whole
    // image by one factor keeps its colors and shapes.
    qreal brightest = 0.0;
    const QImage sample = full.scaled(48, 48, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
    for (int y = 0; y < sample.height(); ++y) {
        for (int x = 0; x < sample.width(); ++x)
            brightest = qMax(brightest, luma(sample.pixelColor(x, y)));
    }
    if (brightest > kBackdropLuma)
        painter.fillRect(full.rect(), QColor::fromRgbF(0, 0, 0, 1.0 - kBackdropLuma / brightest));
    painter.end();
    return full;
}

void paintBackdropBlobs(QPainter &painter, const QRectF &rect, const QColor &color1,
                        const QColor &color2, qreal t)
{
    const QColor c1 = color1.isValid() ? color1 : QColor(0x3c, 0x3a, 0x55);
    const QColor c2 = color2.isValid() ? color2 : QColor(0x28, 0x32, 0x46);
    const qreal w = rect.width();
    const qreal h = rect.height();
    if (w <= 0 || h <= 0)
        return;

    // Three palette glows drifting on slow, incommensurate sine paths
    // (ivLyrics colour-gradient background).
    struct Blob {
        QColor color;
        int alpha;
        QPointF center;
        qreal radius;
    };
    const qreal diag = qMax(w, h);
    const QVector<Blob> blobs = {
        {c2, 115,
         QPointF(rect.left() + w * (0.30 + 0.28 * qSin(t * 0.11)),
                 rect.top() + h * (0.32 + 0.22 * qCos(t * 0.09))),
         diag * 0.55},
        {c1, 105,
         QPointF(rect.left() + w * (0.72 + 0.24 * qSin(t * 0.07 + 2.1)),
                 rect.top() + h * (0.68 + 0.20 * qCos(t * 0.13 + 1.3))),
         diag * 0.48},
        {c1.lighter(140), 70,
         QPointF(rect.left() + w * (0.55 + 0.30 * qSin(t * 0.05 + 4.0)),
                 rect.top() + h * (0.18 + 0.20 * qCos(t * 0.08 + 0.7))),
         diag * 0.38},
    };

    qreal glowLuma = 0.0;
    for (const Blob &blob : blobs)
        glowLuma += luma(blob.color) * blob.alpha / 255.0;
    const qreal strength = glowLuma > kGlowLuma ? kGlowLuma / glowLuma : 1.0;

    painter.save();
    painter.setCompositionMode(QPainter::CompositionMode_Screen);
    painter.setPen(Qt::NoPen);
    for (const Blob &blob : blobs) {
        QRadialGradient glow(blob.center, blob.radius);
        QColor solid = blob.color;
        solid.setAlpha(int(blob.alpha * strength));
        QColor transparent = blob.color;
        transparent.setAlpha(0);
        glow.setColorAt(0.0, solid);
        glow.setColorAt(1.0, transparent);
        painter.setBrush(glow);
        painter.drawEllipse(QRectF(blob.center.x() - blob.radius,
                                   blob.center.y() - blob.radius, blob.radius * 2,
                                   blob.radius * 2));
    }
    painter.restore();
}

QPixmap avatar(const QString &name, const QColor &color1, const QColor &color2, int size)
{
    static QHash<QString, QPixmap> cache;
    const QString cacheKey = name + QLatin1Char('|') + color1.name() + QLatin1Char('|')
        + color2.name() + QLatin1Char('|') + QString::number(size)
        + (minimal() ? QStringLiteral("|flat") : QString());
    const auto cached = cache.constFind(cacheKey);
    if (cached != cache.constEnd())
        return cached.value();

    QPixmap pixmap(size, size);
    pixmap.fill(Qt::transparent);
    QPainter painter(&pixmap);
    painter.setRenderHint(QPainter::Antialiasing);
    if (minimal()) {
        painter.setBrush(detail::kMinimalHover);
    } else {
        QRadialGradient gradient(QPointF(size * 0.3, size * 0.25), size * 0.9);
        gradient.setColorAt(0.0, color1.lighter(115));
        gradient.setColorAt(1.0, color2.darker(130));
        painter.setBrush(gradient);
    }
    painter.setPen(Qt::NoPen);
    painter.drawEllipse(QRectF(0, 0, size, size));

    const QString text = initials(name);
    QFont f = font(qMax(10, int(size * 0.34)), minimal() ? QFont::DemiBold : QFont::Black);
    painter.setFont(f);
    painter.setPen(QColor(255, 255, 255, 235));
    painter.drawText(QRectF(0, 0, size, size), Qt::AlignCenter, text);

    while (cache.size() > 256)
        cache.remove(cache.begin().key());
    cache.insert(cacheKey, pixmap);
    return pixmap;
}

}
