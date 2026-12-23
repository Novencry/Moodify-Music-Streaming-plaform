#include "TrackRowWidget.h"
#include "AppContext.h"

#include "ArtworkCache.h"
#include "Theme.h"
#include "TrackMenu.h"

#include <QContextMenuEvent>
#include <QEnterEvent>
#include <QLocale>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QVariantAnimation>


using namespace moodify;
TrackRowWidget::TrackRowWidget(moodify::AppContext &context, QWidget *parent)
    : QWidget(parent)
    , m_context(context)
{
    setCursor(Qt::PointingHandCursor);
    setAttribute(Qt::WA_Hover);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    setFixedHeight(Theme::scaled(56));

    m_hoverAnimation = new QVariantAnimation(this);
    m_hoverAnimation->setDuration(170);
    m_hoverAnimation->setEasingCurve(Theme::easeOutQuint());
    connect(m_hoverAnimation, &QVariantAnimation::valueChanged, this,
            [this](const QVariant &value) {
                m_hoverProgress = value.toReal();
                update();
            });
    connect(&m_context.artworkCache, &ArtworkCache::artworkReady, this,
            [this](const QString &key) {
                if (key == ArtworkCache::keyFor(m_track)) {
                    m_coverCache = QPixmap();
                    update();
                }
            });
}

void TrackRowWidget::animateHover(bool hovered)
{
    m_hoverAnimation->stop();
    m_hoverAnimation->setDuration(
        Theme::scaledDuration(170, m_hoverProgress, hovered ? 1.0 : 0.0));
    m_hoverAnimation->setStartValue(m_hoverProgress);
    m_hoverAnimation->setEndValue(hovered ? 1.0 : 0.0);
    m_hoverAnimation->start();
}

void TrackRowWidget::setTrack(const Track &track, int number, bool showCover,
                              bool showPlayCount)
{
    m_track = track;
    m_number = number;
    m_showCover = showCover;
    m_showPlayCount = showPlayCount;
    setToolTip(track.title + QStringLiteral(" • ") + track.artist);
    m_context.artworkCache.requestArtwork(track);
    m_context.artworkCache.registerInterest(ArtworkCache::keyFor(track), this);
    m_coverCache = QPixmap();
    update();
}

void TrackRowWidget::paintEvent(QPaintEvent *)
{
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setRenderHint(QPainter::SmoothPixmapTransform);

    const qreal hover = m_hoverProgress;
    // Sanded-glass panels are light slabs: dark text on white pills.
    // Dark surfaces (right panel queue) keep the light-on-dark row.
    const bool sanded = Theme::onSandedGlass(this);
    const QColor textColor = Theme::panelText(this);
    const QColor mutedColor = Theme::panelMuted(this);
    // Frosted pill row: translucent base fill always, brighter on hover,
    // with a specular top edge (reference-style track rows).
    {
        const QRect pill = QRect(rect()).adjusted(2, 2, -2, -2);
        if (Theme::minimal()) {
            painter.setPen(Qt::NoPen);
            painter.setBrush(QColor(255, 255, 255, int(20 * hover)));
            painter.drawRoundedRect(QRectF(pill), Theme::corner(12), Theme::corner(12));
        } else if (sanded) {
            painter.setBrush(QColor(255, 255, 255, int(125 + 45 * hover)));
            painter.setPen(QColor(0, 0, 0, 26));
            painter.drawRoundedRect(QRectF(pill), 20, 20);
        } else {
            painter.setPen(Qt::NoPen);
            painter.setBrush(QColor(0, 0, 0, int(20 + 14 * hover)));
            painter.drawRoundedRect(QRectF(pill), 20, 20);
            painter.setPen(QColor(255, 255, 255, int(18 + 22 * hover)));
            painter.drawLine(pill.left() + 10, pill.top() + 1, pill.right() - 10,
                             pill.top() + 1);
        }
        painter.setPen(Qt::NoPen);
    }

    int x = 8;
    const int centerY = height() / 2;
    if (m_number >= 0) {
        if (hover > 0.01) {
            painter.save();
            painter.setOpacity(1.0 - hover);
            painter.setFont(Theme::font(13));
            painter.setPen(mutedColor);
            painter.drawText(QRect(x, 0, 26, height()), Qt::AlignCenter, QString::number(m_number));
            painter.restore();
        }
        if (hover > 0.5) {
            painter.save();
            painter.setOpacity(hover);
            const QPixmap play = Theme::iconPixmap(QStringLiteral("play"), Theme::green(), 14);
            painter.drawPixmap(QRect(x + 2, centerY - 7, 14, 14), play);
            painter.restore();
        }
        if (hover <= 0.01) {
            painter.setFont(Theme::font(13));
            painter.setPen(mutedColor);
            painter.drawText(QRect(x, 0, 26, height()), Qt::AlignCenter, QString::number(m_number));
        }
        x += 32;
    }

    if (m_showCover) {
        const QRect cover(x, centerY - 20, 40, 40);
        QPainterPath clip;
        clip.addRoundedRect(QRectF(cover), Theme::corner(8), Theme::corner(8));
        painter.save();
        painter.setClipPath(clip);
        if (m_coverCache.isNull())
            m_coverCache = Theme::coverFor(m_track, 40);
        painter.drawPixmap(cover, m_coverCache);
        painter.restore();
        x = cover.right() + 12;
    }

    const bool showDuration = !m_showPlayCount && m_track.durationSec > 0;
    const int rightReserve = (m_showPlayCount ? 110 : (showDuration ? 56 : 16)) + int(44 * hover);
    const int textWidth = qMax(20, width() - x - rightReserve);


    const QString variant = trackVariantLabel(m_track);
    const QFont badgeFont = Theme::font(9, QFont::Bold);
    const int badgeWidth = variant.isEmpty()
                               ? 0
                               : QFontMetrics(badgeFont).horizontalAdvance(variant) + 14;

    painter.setFont(Theme::font(13, QFont::DemiBold));
    painter.setPen(textColor);
    const int titleWidth = qMax(20, textWidth - (badgeWidth > 0 ? badgeWidth + 8 : 0));
    const QString elidedTitle =
        painter.fontMetrics().elidedText(m_track.title, Qt::ElideRight, titleWidth);
    painter.drawText(QRect(x, Theme::scaled(8), titleWidth, Theme::scaled(20)), Qt::AlignLeft | Qt::AlignVCenter, elidedTitle);

    if (!variant.isEmpty()) {
        const int badgeX = x + painter.fontMetrics().horizontalAdvance(elidedTitle) + 8;
        const QRect badge(badgeX, Theme::scaled(10), badgeWidth, Theme::scaled(16));
        QColor badgeFill = Theme::green();
        badgeFill.setAlpha(45);
        painter.setPen(Qt::NoPen);
        painter.setBrush(badgeFill);
        painter.drawRoundedRect(QRectF(badge), 8, 8);
        painter.setFont(badgeFont);
        painter.setPen(Theme::green().lighter(115));
        painter.drawText(badge, Qt::AlignCenter, variant);
    }
    painter.setFont(Theme::font(11));
    painter.setPen(mutedColor);
    painter.drawText(QRect(x, Theme::scaled(28), textWidth, Theme::scaled(18)), Qt::AlignLeft | Qt::AlignVCenter,
                     painter.fontMetrics().elidedText(m_track.artist, Qt::ElideRight, textWidth));

    if (m_showPlayCount) {
        painter.setFont(Theme::font(11));
        painter.setPen(mutedColor);
        painter.drawText(QRect(width() - 100, 0, 88, height()), Qt::AlignRight | Qt::AlignVCenter,
                         QLocale::system().toString(m_track.playCount));
    } else if (showDuration && hover <= 0.01) {
        painter.setFont(Theme::font(11));
        painter.setPen(mutedColor);
        painter.drawText(QRect(width() - 12 - Theme::scaled(40), 0, Theme::scaled(40), height()), Qt::AlignRight | Qt::AlignVCenter,
                         formatDuration(m_track.durationSec));
    }

    if (hover > 0.01) {
        painter.save();
        painter.setOpacity(hover);
        const QPixmap more = Theme::iconPixmap(QStringLiteral("more"), mutedColor, 18);
        painter.drawPixmap(width() - 30, centerY - 9, more);
        painter.restore();
    }
}

void TrackRowWidget::enterEvent(QEnterEvent *event)
{
    m_hover = true;
    animateHover(true);
    QWidget::enterEvent(event);
}

void TrackRowWidget::leaveEvent(QEvent *event)
{
    m_hover = false;
    animateHover(false);
    QWidget::leaveEvent(event);
}

void TrackRowWidget::mouseReleaseEvent(QMouseEvent *event)
{
    if (event->button() == Qt::LeftButton && !m_track.title.isEmpty())
        emit playRequested(m_track);
    QWidget::mouseReleaseEvent(event);
}

void TrackRowWidget::contextMenuEvent(QContextMenuEvent *event)
{
    if (!m_track.title.isEmpty())
        TrackMenus::show(m_context, this, m_track, event->globalPos());
}
