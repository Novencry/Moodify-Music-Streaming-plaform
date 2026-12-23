#include "MediaCardWidget.h"
#include "CardKeyboard.h"
#include "AppContext.h"

#include "ArtworkCache.h"
#include "Navigation.h"
#include "Theme.h"
#include "TrackMenu.h"
#include "TwoLineText.h"

#include <QApplication>
#include <QClipboard>
#include <QContextMenuEvent>
#include <QEnterEvent>
#include <QMenu>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPointer>
#include <QVariantAnimation>


using namespace moodify;
MediaCardWidget::MediaCardWidget(moodify::AppContext &context, QWidget *parent)
    : QWidget(parent)
    , m_context(context)
{
    setCursor(Qt::PointingHandCursor);
    CardKeyboard::enable(this);
    setAttribute(Qt::WA_Hover);
    setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);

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
    connect(&m_context.artworkCache, &ArtworkCache::artworkReady, this,
            [this](const QString &key) {
                if (key == m_data.coverKey
                    || key == ArtworkCache::keyFor(m_data.representative)) {
                    m_coverCache = QPixmap();
                    m_coverCacheSize = -1;
                    update();
                }
            });
}

void MediaCardWidget::animateHover(bool hovered)
{
    m_hoverAnimation->stop();
    // Scale by remaining distance so leaving mid-hover reverses at the
    // same velocity instead of restarting a full-length animation.
    m_hoverAnimation->setDuration(
        Theme::scaledDuration(190, m_hoverProgress, hovered ? 1.0 : 0.0));
    m_hoverAnimation->setStartValue(m_hoverProgress);
    m_hoverAnimation->setEndValue(hovered ? 1.0 : 0.0);
    m_hoverAnimation->start();
}

void MediaCardWidget::animatePress(bool pressed)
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

void MediaCardWidget::setData(const CardData &data)
{
    m_data = data;
    setToolTip(data.title);
    setAccessibleName(data.title);
    m_context.artworkCache.requestArtwork(data.representative);
    m_context.artworkCache.registerInterest(ArtworkCache::keyFor(data.representative), this);
    m_coverCache = QPixmap();
    m_coverCacheSize = -1;
    update();
}

void MediaCardWidget::setFixedCardSize(const QSize &size)
{
    m_cardSize = size.grownBy({0, 0, 0, Theme::scaled(38) - 38});
    setFixedSize(m_cardSize);
    updateGeometry();
    update();
}

QRect MediaCardWidget::coverRect() const
{
    const int margin = 12;
    const int side = qMin(width() - margin * 2, height() - 44 - Theme::scaled(38));
    return QRect(margin, margin, side, side);
}

QRect MediaCardWidget::playButtonRect() const
{
    const QRect cover = coverRect();
    const int diameter = 38;
    return QRect(cover.right() - diameter + 2, cover.bottom() - diameter + 2, diameter, diameter);
}

void MediaCardWidget::paintEvent(QPaintEvent *)
{
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setRenderHint(QPainter::SmoothPixmapTransform);

    // Android press feedback: scale the whole card toward its center.
    const qreal pressScale = 1.0 - 0.04 * m_pressProgress;
    if (pressScale < 0.999) {
        painter.translate(width() / 2.0, height() / 2.0);
        painter.scale(pressScale, pressScale);
        painter.translate(-width() / 2.0, -height() / 2.0);
    }

    const qreal hover = m_hoverProgress;
    const QColor cardColor = Theme::card();
    const QColor hoverColor(0x20, 0x20, 0x20);
    const QColor baseColor(
        int(cardColor.red() + (hoverColor.red() - cardColor.red()) * hover),
        int(cardColor.green() + (hoverColor.green() - cardColor.green()) * hover),
        int(cardColor.blue() + (hoverColor.blue() - cardColor.blue()) * hover),
        int(cardColor.alpha() + (hoverColor.alpha() - cardColor.alpha()) * hover));
    // Liquid-glass card: vertical gradient with a specular top edge.
    QColor topColor = baseColor.lighter(112);
    topColor.setAlpha(qMin(255, baseColor.alpha() + 16));
    QLinearGradient glass(rect().topLeft(), rect().bottomLeft());
    glass.setColorAt(0.0, topColor);
    glass.setColorAt(1.0, baseColor);
    const bool minimal = Theme::minimal();
    painter.setPen(Qt::NoPen);
    if (minimal)
        painter.setBrush(QColor(255, 255, 255, int(20 * hover)));
    else
        painter.setBrush(glass);
    painter.drawRoundedRect(QRectF(rect()).adjusted(0, 0, -1, -1), Theme::corner(16), Theme::corner(16));
    if (!minimal) {
        painter.setPen(QColor(255, 255, 255, 26));
        painter.drawLine(rect().left() + 10, rect().top() + 1, rect().right() - 10,
                         rect().top() + 1);
    }
    painter.setPen(Qt::NoPen);

    const QRect cover = coverRect();
    const int requestedSize = qMax(64, cover.width());
    if (m_coverCache.isNull() || m_coverCacheSize != requestedSize) {
        m_coverCache = Theme::cover(m_data.coverKey, m_data.color1, m_data.color2,
                                    requestedSize);
        m_coverCacheSize = requestedSize;
    }
    const QPixmap &artwork = m_coverCache;
    // Android grid artwork carries a tinted elevation shadow (ambient
    // primary @0.28, spot @0.38): a soft halo of the artwork's own
    // blurred colors peeking out from behind the cover does the same
    // job here (the 32px bucket upscaled smoothly is the blur).
    if (!minimal) {
        const QPixmap glow = Theme::cover(m_data.coverKey, m_data.color1, m_data.color2, 32);
        const QRect glowRect = cover.adjusted(-7, -7, 7, 7);
        QPainterPath glowClip;
        if (m_data.circular)
            glowClip.addEllipse(QRectF(glowRect));
        else
            glowClip.addRoundedRect(QRectF(glowRect), 22, 22);
        painter.save();
        painter.setOpacity(0.5);
        painter.setClipPath(glowClip);
        painter.drawPixmap(glowRect, glow);
        painter.restore();
    }
    QPainterPath clip;
    if (m_data.circular)
        clip.addEllipse(QRectF(cover));
    else
        clip.addRoundedRect(QRectF(cover), Theme::corner(16), Theme::corner(16));
    painter.save();
    painter.setClipPath(clip);
    const int zoom = int(6 * hover);
    painter.drawPixmap(cover.adjusted(-zoom, -zoom, zoom, zoom), artwork);
    if (m_data.band.isValid())
        paintBand(painter, cover);
    painter.restore();

    if (hover > 0.01) {
        const QRect fullButton = playButtonRect();
        const int diameter = qMax(8, int(fullButton.width() * (0.65 + 0.35 * hover)));
        const QRect button(fullButton.center().x() - diameter / 2,
                           fullButton.center().y() - diameter / 2 + int((1.0 - hover) * 10),
                           diameter, diameter);
        painter.save();
        painter.setOpacity(hover);
        painter.setPen(Qt::NoPen);
        // Android's overlay play button: surface-colored circle with a
        // contrasting glyph (not the accent fill used for hero buttons).
        painter.setBrush(QColor(255, 255, 255, 240));
        painter.drawEllipse(button);
        const QPixmap icon = Theme::iconPixmap(QStringLiteral("play"), Qt::black, 20);
        painter.drawPixmap(button.center() - QPoint(icon.width() / 2, icon.height() / 2), icon);
        painter.restore();
    }

    const int textWidth = width() - 24;
    if (m_data.band.isValid()) {
        painter.setFont(Theme::font(12));
        painter.setPen(Theme::muted());
        drawTwoLines(painter, QRect(12, cover.bottom() + 12, textWidth, 2 * painter.fontMetrics().lineSpacing()),
                     Qt::AlignTop, m_data.subtitle);
        CardKeyboard::paintFocusRing(this, painter, Theme::corner(Theme::kMediaRadius));
        return;
    }
    QFont titleFont = Theme::font(14, QFont::DemiBold);
    painter.setFont(titleFont);
    painter.setPen(Theme::text());
    const QString title = painter.fontMetrics().elidedText(m_data.title, Qt::ElideRight, textWidth);
    const int titleY = cover.bottom() + (minimal ? 10 : 26);
    painter.drawText(QRect(12, titleY, textWidth, Theme::scaled(20)),
                     m_data.circular ? Qt::AlignHCenter : Qt::AlignLeft, title);

    painter.setFont(Theme::font(12));
    painter.setPen(Theme::muted());
    QString subtitleText = m_data.subtitle;
    if (m_data.kind == CardData::Song) {
        const QString badge = trackVariantBadge(m_data.representative);
        if (!badge.isEmpty())
            subtitleText += QStringLiteral(" • ") + badge;
    }
    const QString subtitle = painter.fontMetrics().elidedText(subtitleText, Qt::ElideRight,
                                                             textWidth);
    painter.drawText(QRect(12, titleY + Theme::scaled(20), textWidth, Theme::scaled(18)),
                     m_data.circular ? Qt::AlignHCenter : Qt::AlignLeft, subtitle);
    CardKeyboard::paintFocusRing(this, painter, Theme::corner(Theme::kMediaRadius));
}

void MediaCardWidget::paintBand(QPainter &painter, const QRect &cover) const
{
    const int kHeight = Theme::scaled(24);
    constexpr int kTab = 6;
    const QRect strip(cover.left(), cover.bottom() - 14 - kHeight, cover.width(), kHeight);
    painter.fillRect(QRect(strip.topLeft(), QSize(kTab, kHeight)), m_data.band);
    const QRect bar = strip.adjusted(2 * kTab, 0, 0, 0);
    painter.fillRect(bar, m_data.band);
    painter.setFont(Theme::font(13, QFont::Bold));
    painter.setPen(Qt::black);
    const QRect text = bar.adjusted(6, 0, -4, 0);
    painter.drawText(text, Qt::AlignLeft | Qt::AlignVCenter,
                     painter.fontMetrics().elidedText(m_data.title, Qt::ElideRight, text.width()));
}

void MediaCardWidget::enterEvent(QEnterEvent *event)
{
    m_hover = true;
    animateHover(true);
    QWidget::enterEvent(event);
}

void MediaCardWidget::leaveEvent(QEvent *event)
{
    m_hover = false;
    animateHover(false);
    QWidget::leaveEvent(event);
}

void MediaCardWidget::mousePressEvent(QMouseEvent *event)
{
    if (event->button() == Qt::LeftButton)
        animatePress(true);
    QWidget::mousePressEvent(event);
}

void MediaCardWidget::mouseReleaseEvent(QMouseEvent *event)
{
    if (event->button() == Qt::LeftButton) {
        animatePress(false);
        // The activation handlers may synchronously rebuild the parent row
        // (e.g. play history changed -> Recently played rebuild), deleting
        // this card while its release handler is still on the stack.
        const QPointer<MediaCardWidget> self(this);
        const QPoint pos = event->position().toPoint();
        if (!rect().contains(pos)) {
            // Dragged off the card before releasing: no click.
        } else if (m_hover && playButtonRect().contains(pos)) {
            emit playRequested();
        } else {
            emit activated();
        }
        if (!self)
            return;
    }
    QWidget::mouseReleaseEvent(event);
}

void MediaCardWidget::keyPressEvent(QKeyEvent *event)
{
    if (CardKeyboard::isActivationKey(event))
        emit activated();
    else
        QWidget::keyPressEvent(event);
}

// A press can end without a release reaching this widget (hidden,
// window deactivated mid-press): drop the pressed scale then.
void MediaCardWidget::resetPress()
{
    if (m_pressAnimation)
        m_pressAnimation->stop();
    if (m_pressProgress != 0.0) {
        m_pressProgress = 0.0;
        update();
    }
}

void MediaCardWidget::hideEvent(QHideEvent *event)
{
    resetPress();
    QWidget::hideEvent(event);
}

void MediaCardWidget::changeEvent(QEvent *event)
{
    if (event->type() == QEvent::ActivationChange && !isActiveWindow())
        resetPress();
    QWidget::changeEvent(event);
}

void MediaCardWidget::contextMenuEvent(QContextMenuEvent *event)
{
    if (m_data.representative.title.isEmpty()) {
        QMenu menu(this);
        QAction *open = menu.addAction(m_data.kind == CardData::Artist
                                          ? QStringLiteral("Go to artist")
                                          : m_data.kind == CardData::Playlist
                                              ? QStringLiteral("Go to playlist")
                                              : QStringLiteral("Go to album"));
        QAction *copy = menu.addAction(tr("Copy link"));
        const QString link = m_data.kind == CardData::Playlist
                && m_data.externalKind == QLatin1String("spotify")
            ? TrackMenus::spotifyUrl(QStringLiteral("playlist"), m_data.externalId)
            : QString();
        copy->setEnabled(!link.isEmpty());
        QAction *chosen = menu.exec(event->globalPos());
        if (chosen == open) {
            if (m_data.kind == CardData::Artist)
                m_context.navigation.openArtistRequested(m_data.title);
            else if (m_data.kind == CardData::Playlist)
                m_context.navigation.openPlaylistRequested(m_data.id);
            else
                m_context.navigation.openAlbumRequested(m_data.title);
        } else if (chosen == copy) {
            QApplication::clipboard()->setText(link);
        }
        return;
    }
    TrackMenus::show(m_context, this, m_data.representative, event->globalPos());
}
