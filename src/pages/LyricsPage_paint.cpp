#include "LyricsPage.h"

#include "AppContext.h"
#include "Backend.h"
#include "LyricaClient.h"

#include "Theme.h"

#include <QGraphicsOpacityEffect>
#include <QHideEvent>
#include <QLinearGradient>
#include <QMetaObject>
#include <QMouseEvent>
#include <QPainter>
#include <QRadialGradient>
#include <QScrollArea>
#include <QShowEvent>
#include <QThreadPool>
#include <QTimer>
#include <QVariantAnimation>

void LyricsPage::showEvent(QShowEvent *event)
{
    QWidget::showEvent(event);
    m_translateButton->setChecked(m_context.backend.lyrica()->translate()); // also in Settings
    updateWordTimer();
    updateBlobTimer();
    pokeChrome();
}

void LyricsPage::hideEvent(QHideEvent *event)
{
    if (m_wordTimer)
        m_wordTimer->stop();
    if (m_blobTimer)
        m_blobTimer->stop();
    if (m_chromeTimer)
        m_chromeTimer->stop();
    QWidget::hideEvent(event);
}

void LyricsPage::mouseMoveEvent(QMouseEvent *event)
{
    pokeChrome();
    QWidget::mouseMoveEvent(event);
}

bool LyricsPage::eventFilter(QObject *watched, QEvent *event)
{
    // Mouse movement over the lyric viewport does not reach this
    // widget's mouseMoveEvent (the scroll area sits in between), so
    // watch the viewport directly to keep the header awake.
    if (watched == m_scroll->viewport() && event->type() == QEvent::MouseMove)
        pokeChrome();
    return QWidget::eventFilter(watched, event);
}

void LyricsPage::pokeChrome()
{
    if (m_embedded || !isVisible())
        return;
    if (!m_chromeVisible)
        setChromeOpacity(1.0);
    if (m_chromeTimer)
        m_chromeTimer->start();
}

void LyricsPage::setChromeOpacity(qreal opacity)
{
    if (!m_header)
        return;
    m_chromeVisible = opacity > 0.05;
    m_header->setAttribute(Qt::WA_TransparentForMouseEvents, !m_chromeVisible);
    if (m_chromeAnim) {
        m_chromeAnim->stop();
        delete m_chromeAnim;
        m_chromeAnim = nullptr;
    }
    const qreal from = m_headerEffect ? m_headerEffect->opacity() : opacity;
    if (qAbs(from - opacity) < 0.01) {
        if (m_headerEffect)
            m_headerEffect->setOpacity(opacity);
        return;
    }
    auto *anim = new QVariantAnimation(this);
    anim->setStartValue(from);
    anim->setEndValue(opacity);
    anim->setDuration(320);
    anim->setEasingCurve(Theme::easeOutQuint());
    connect(anim, &QVariantAnimation::valueChanged, this, [this](const QVariant &value) {
        if (m_headerEffect)
            m_headerEffect->setOpacity(value.toReal());
    });
    connect(anim, &QVariantAnimation::finished, this, [this, anim] {
        if (m_chromeAnim == anim)
            m_chromeAnim = nullptr;
        anim->deleteLater();
    });
    m_chromeAnim = anim;
    anim->start();
}

void LyricsPage::updateBlobTimer()
{
    if (!m_blobTimer)
        return;
    // Paused playback freezes the backdrop blobs instead of repainting
    // the whole page at 20 fps for a static backdrop; the blob phase is
    // clock-based, so resuming continues from the right position.
    const bool want = !m_embedded && isVisible() && m_playing;
    if (want && !m_blobTimer->isActive()) {
        if (!m_blobClock.isValid())
            m_blobClock.start();
        m_blobTimer->start();
    } else if (!want && m_blobTimer->isActive()) {
        m_blobTimer->stop();
    }
}

void LyricsPage::refreshBackground()
{
    if (m_embedded)
        return;
    QSize backdropSize = size();
    if (backdropSize.isEmpty())
        backdropSize = QSize(640, 480);
    if (qMax(backdropSize.width(), backdropSize.height()) > 480)
        backdropSize.scale(480, 480, Qt::KeepAspectRatio);
    const quint64 generation = ++m_bgGeneration;
    const QImage art = Theme::coverFor(m_track, 320).toImage();

    // QPixmap::fromImage must stay on the GUI thread (creating pixmaps
    // on pool threads is a known QtCore crash vector): the worker only
    // scales QImages, conversion happens in the queued GUI callback.
    QThreadPool::globalInstance()->start([art, backdropSize, generation, this] {
        const QImage full = Theme::artworkBackdrop(art, backdropSize);
        QMetaObject::invokeMethod(
            this,
            [this, generation, full] {
                const QPixmap pixmap = full.isNull() ? QPixmap() : QPixmap::fromImage(full);
                if (generation != m_bgGeneration)
                    return;
                if (pixmap.isNull()) {
                    m_bgCurrent = QPixmap();
                    m_bgPrevious = QPixmap();
                    m_bgFade = 1.0;
                } else {
                    m_bgPrevious = m_bgCurrent;
                    m_bgCurrent = pixmap;
                    m_bgFade = m_bgPrevious.isNull() ? 1.0 : 0.0;
                    if (!m_bgPrevious.isNull() && m_bgFadeAnim)
                        m_bgFadeAnim->start();
                }
                update();
            },
            Qt::QueuedConnection);
    });
}

void LyricsPage::paintEvent(QPaintEvent *event)
{
    if (m_embedded) {
        QWidget::paintEvent(event);
        return;
    }
    QPainter painter(this);
    painter.setRenderHint(QPainter::SmoothPixmapTransform);

    auto drawBackdrop = [&painter, this](const QPixmap &pixmap, qreal scale, qreal opacity) {
        if (pixmap.isNull() || opacity <= 0.0)
            return;
        const qreal growX = rect().width() * (scale - 1.0) / 2.0;
        const qreal growY = rect().height() * (scale - 1.0) / 2.0;
        const QRectF target = QRectF(rect()).adjusted(-growX, -growY, growX, growY);
        painter.setOpacity(opacity);
        painter.drawPixmap(target, pixmap, QRectF(QPointF(0, 0), pixmap.size()));
        painter.setOpacity(1.0);
    };

    if (!m_bgCurrent.isNull()) {
        if (!m_bgPrevious.isNull() && m_bgFade < 1.0) {
            drawBackdrop(m_bgPrevious, 1.0, 1.0);
            drawBackdrop(m_bgCurrent, 1.06 + 0.04 * m_bgFade, m_bgFade);
        } else {
            drawBackdrop(m_bgCurrent, 1.10, 1.0);
        }
    } else {
        // No artwork yet: deepened palette colour under the same shade,
        // so the page never flashes a light background.
        const QColor base = m_track.color1.isValid() ? m_track.color1.darker(230)
                                                     : QColor("#221E27");
        painter.fillRect(rect(), base);
        QLinearGradient shade(0, 0, 0, height());
        shade.setColorAt(0.0, QColor(0, 0, 0, 105));
        shade.setColorAt(0.55, QColor(0, 0, 0, 80));
        shade.setColorAt(1.0, QColor(0, 0, 0, 165));
        painter.fillRect(rect(), shade);
        QRadialGradient vignette(rect().center(), qMax(width(), height()) * 0.75);
        vignette.setColorAt(0.55, QColor(0, 0, 0, 0));
        vignette.setColorAt(1.0, QColor(0, 0, 0, 140));
        painter.fillRect(rect(), vignette);
    }

    if (!m_blobClock.isValid())
        m_blobClock.start();
    Theme::paintBackdropBlobs(painter, rect(), m_track.color1, m_track.color2,
                              m_blobClock.elapsed() / 1000.0);
}

