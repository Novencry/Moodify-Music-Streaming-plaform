#include "MediaCardWidget.h"

#include "ArtworkCache.h"
#include "Navigation.h"
#include "Theme.h"
#include "TrackMenu.h"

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
MediaCardWidget::MediaCardWidget(QWidget *parent)
    : QWidget(parent)
{
    setCursor(Qt::PointingHandCursor);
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
    connect(ArtworkCache::instance(), &ArtworkCache::artworkReady, this,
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

void MediaCardWidget::setData(const CardData &data)
{
    m_data = data;
    setToolTip(data.title);
    ArtworkCache::instance()->requestArtwork(data.representative);
    ArtworkCache::instance()->registerInterest(ArtworkCache::keyFor(data.representative), this);
    m_coverCache = QPixmap();
    m_coverCacheSize = -1;
    update();
}

void MediaCardWidget::setFixedCardSize(const QSize &size)
{
    m_cardSize = size;
    setFixedSize(size);
    updateGeometry();
    update();
}

QRect MediaCardWidget::coverRect() const
{
    const int margin = 12;
    const int side = qMin(width() - margin * 2, height() - 82);
    return QRect(margin, margin, side, side);
}

QRect MediaCardWidget::playButtonRect() const
{
    const QRect cover = coverRect();
    const int diameter = 42;
    return QRect(cover.right() - diameter + 2, cover.bottom() - diameter + 2, diameter, diameter);
}

void MediaCardWidget::paintEvent(QPaintEvent *)
{
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setRenderHint(QPainter::SmoothPixmapTransform);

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
    painter.setPen(Qt::NoPen);
    painter.setBrush(glass);
    painter.drawRoundedRect(QRectF(rect()).adjusted(0, 0, -1, -1), 12, 12);
    painter.setPen(QColor(255, 255, 255, 26));
    painter.drawLine(rect().left() + 10, rect().top() + 1, rect().right() - 10,
                     rect().top() + 1);
    painter.setPen(Qt::NoPen);

    const QRect cover = coverRect();
    const int requestedSize = qMax(64, cover.width());
    if (m_coverCache.isNull() || m_coverCacheSize != requestedSize) {
        m_coverCache = Theme::cover(m_data.coverKey, m_data.color1, m_data.color2,
                                    requestedSize);
        m_coverCacheSize = requestedSize;
    }
    const QPixmap &artwork = m_coverCache;
    QPainterPath clip;
    if (m_data.circular)
        clip.addEllipse(QRectF(cover));
    else
        clip.addRoundedRect(QRectF(cover), 10, 10);
    painter.save();
    painter.setClipPath(clip);
    const int zoom = int(6 * hover);
    painter.drawPixmap(cover.adjusted(-zoom, -zoom, zoom, zoom), artwork);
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
        painter.setBrush(Theme::green());
        painter.drawEllipse(button);
        const QPixmap icon = Theme::iconPixmap(QStringLiteral("play"), Qt::black, 18);
        painter.drawPixmap(button.center() - QPoint(icon.width() / 2, icon.height() / 2), icon);
        painter.restore();
    }

    const int textWidth = width() - 24;
    QFont titleFont = Theme::font(14, QFont::DemiBold);
    painter.setFont(titleFont);
    painter.setPen(Theme::text());
    const QString title = painter.fontMetrics().elidedText(m_data.title, Qt::ElideRight, textWidth);
    const int titleY = cover.bottom() + 26;
    painter.drawText(QRect(12, titleY, textWidth, 20),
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
    painter.drawText(QRect(12, titleY + 20, textWidth, 18),
                     m_data.circular ? Qt::AlignHCenter : Qt::AlignLeft, subtitle);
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

void MediaCardWidget::mouseReleaseEvent(QMouseEvent *event)
{
    if (event->button() == Qt::LeftButton) {
        // The activation handlers may synchronously rebuild the parent row
        // (e.g. play history changed -> Recently played rebuild), deleting
        // this card while its release handler is still on the stack.
        const QPointer<MediaCardWidget> self(this);
        if (m_hover && playButtonRect().contains(event->position().toPoint()))
            emit playRequested();
        else
            emit activated();
        if (!self)
            return;
    }
    QWidget::mouseReleaseEvent(event);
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
        QAction *copy = menu.addAction(QStringLiteral("Copy link"));
        QAction *chosen = menu.exec(event->globalPos());
        if (chosen == open) {
            if (m_data.kind == CardData::Artist)
                Navigation::instance()->openArtistRequested(m_data.title);
            else if (m_data.kind == CardData::Playlist)
                Navigation::instance()->openPlaylistRequested(m_data.id);
            else
                Navigation::instance()->openAlbumRequested(m_data.title);
        } else if (chosen == copy) {
            QApplication::clipboard()->setText(QStringLiteral("spotify:%1:%2")
                                                  .arg(m_data.kind == CardData::Artist ? QStringLiteral("artist")
                                                       : m_data.kind == CardData::Playlist ? QStringLiteral("playlist")
                                                                                          : QStringLiteral("album"),
                                                       m_data.title));
        }
        return;
    }
    TrackMenus::show(this, m_data.representative, event->globalPos());
}
