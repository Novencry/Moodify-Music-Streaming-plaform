#include "TrackDelegate.h"
#include "AppContext.h"

#include "ArtworkCache.h"
#include "PlayerController.h"
#include "Theme.h"
#include "TrackTableModel.h"
#include "TrackTableView.h"

#include <QPainter>
#include <QPainterPath>


using namespace moodify;
TrackDelegate::TrackDelegate(moodify::AppContext &context, QObject *parent)
    : QStyledItemDelegate(parent)
    , m_context(context)
{
}

QRect TrackDelegate::heartRect(const QRect &cellRect)
{
    return QRect(cellRect.right() - 58, cellRect.center().y() - 8, 16, 16);
}

QRect TrackDelegate::menuRect(const QRect &cellRect)
{
    return QRect(cellRect.right() - 28, cellRect.center().y() - 8, 16, 16);
}

void TrackDelegate::paint(QPainter *painter, const QStyleOptionViewItem &option,
                          const QModelIndex &index) const
{
    QStyleOptionViewItem opt = option;
    initStyleOption(&opt, index);
    opt.text.clear();

    // Reference into the model instead of copying the whole Track out
    // of a QVariant for every cell of every row on every paint.
    Track fallback;
    const Track *trackPtr = nullptr;
    if (const auto *tableModel = qobject_cast<const TrackTableModel *>(index.model()))
        trackPtr = &tableModel->trackAt(index.row());
    else {
        fallback = index.data(TrackTableModel::TrackRole).value<Track>();
        trackPtr = &fallback;
    }
    const Track &track = *trackPtr;
    auto *view = qobject_cast<const TrackTableView *>(option.widget);
    const bool hovered = view && view->hoveredRow() == index.row();
    const bool selected = option.state & QStyle::State_Selected;
    const bool current = m_context.playerController.hasTrack()
        && m_context.playerController.currentTrack() == track;
    // Track tables live on the content panel: dark text on the light
    // sanded glass, light text on the dark glass (dark mode).
    const bool dark = Theme::darkMode();
    const QColor textColor = Theme::panelText(option.widget);
    const QColor mutedColor = Theme::panelMuted(option.widget);

    painter->save();
    painter->setRenderHint(QPainter::Antialiasing);
    painter->setRenderHint(QPainter::SmoothPixmapTransform);

    // Frosted pill row background, painted once from the first column
    // (cells paint left-to-right, so later columns draw on top of it).
    if (index.column() == TrackTableModel::IndexColumn && option.widget) {
        const auto *scrollArea = qobject_cast<const QAbstractScrollArea *>(option.widget);
        const int rowWidth = scrollArea ? scrollArea->viewport()->width()
                                        : option.rect.width();
        const QRect pill(6, option.rect.y() + 3, qMax(0, rowWidth - 12),
                         option.rect.height() - 6);
        QPainterPath path;
        // Android's active list container is a 20dp pill (24dp inner in
        // the segmented list shape); idle rows read as the same pill,
        // tinted by hover/selection like the Android list rows.
        path.addRoundedRect(QRectF(pill), Theme::corner(20), Theme::corner(20));
        QColor fill;
        if (dark) {
            fill = QColor(255, 255, 255, hovered ? 46 : 28);
            if (selected)
                fill.setAlpha(64);
        } else {
            fill = QColor(255, 255, 255, hovered ? 150 : 115);
            if (selected)
                fill.setAlpha(175);
        }
        if (current) {
            fill = Theme::green();
            fill.setAlpha(dark ? 78 : 55);
        }
        // Minimal: the playing row is marked by its accent title only.
        const bool minimal = Theme::minimal();
        if (minimal)
            fill = Theme::minimalRowFill(hovered, selected);
        painter->fillPath(path, fill);
        painter->setPen(minimal ? QPen(Qt::NoPen) : dark ? QColor(255, 255, 255, 30) : QColor(0, 0, 0, 24));
        painter->drawPath(path);
        painter->setPen(Qt::NoPen);
        if (view && view->keyboardFocused() && view->currentIndex().row() == index.row())
            Theme::paintFocusRing(painter, option.widget, QRectF(pill), Theme::corner(20));
    }

    const QRect r = option.rect.adjusted(6, 0, -6, 0);
    switch (index.column()) {
    case TrackTableModel::IndexColumn: {
        if (hovered || current) {
            const QPixmap play = Theme::iconPixmap(QStringLiteral("play"), Theme::green(), 14);
            painter->drawPixmap(r.center() - QPoint(play.width() / 2, play.height() / 2), play);
        } else {
            painter->setFont(Theme::font(13));
            painter->setPen(mutedColor);
            painter->drawText(r, Qt::AlignCenter, QString::number(index.row() + 1));
        }
        break;
    }
    case TrackTableModel::TitleColumn: {
        // Android list-thumb radius ratio, at the PC row's thumb size.
        const int coverSize = 40;
        const QRect cover(r.left(), r.center().y() - coverSize / 2, coverSize, coverSize);
        QPainterPath clip;
        clip.addRoundedRect(QRectF(cover), Theme::corner(8), Theme::corner(8));
        painter->save();
        painter->setClipPath(clip);
        m_context.artworkCache.registerInterest(
            moodify::ArtworkCache::keyFor(track), option.widget);
        painter->drawPixmap(cover, Theme::coverFor(track, coverSize));
        painter->restore();

        const int textX = cover.right() + 10;
        const int textWidth = r.right() - textX;
        painter->setFont(Theme::font(13, QFont::DemiBold));
        painter->setPen(current ? Theme::green() : textColor);
        const QString variant = trackVariantBadge(track);
        const int variantWidth = variant.isEmpty()
            ? 0
            : QFontMetrics(Theme::font(10, QFont::Bold)).horizontalAdvance(variant) + 16;
        const int badgeWidth = (track.explicitFlag ? Theme::scaled(20) : 0)
            + (variantWidth > 0 ? variantWidth + 6 : 0);
        const QString title = painter->fontMetrics().elidedText(
            track.title, Qt::ElideRight, qMax(20, textWidth - badgeWidth));
        painter->drawText(QRect(textX, r.center().y() - Theme::scaled(19), textWidth, Theme::scaled(19)), Qt::AlignLeft | Qt::AlignVCenter,
                          title);

        if (track.explicitFlag) {
            const int x = textX + painter->fontMetrics().horizontalAdvance(title) + 6;
            const QRect badge(x, r.center().y() - Theme::scaled(16), Theme::scaled(14), Theme::scaled(14));
            painter->setPen(Qt::NoPen);
            painter->setBrush(mutedColor);
            painter->drawRoundedRect(badge, 2, 2);
            painter->setFont(Theme::font(9, QFont::Bold));
            // Badge fill is mutedColor: dark text on the light muted in
            // dark mode, white text on the dark muted in light mode.
            painter->setPen(dark ? QColor(0x14, 0x14, 0x1A) : Qt::white);
            painter->drawText(badge, Qt::AlignCenter, QStringLiteral("E"));
        }

        if (!variant.isEmpty()) {
            const int x = textX
                + QFontMetrics(Theme::font(13, QFont::DemiBold)).horizontalAdvance(title) + 6
                + (track.explicitFlag ? Theme::scaled(20) : 0);
            const QRect badge(x, r.center().y() - Theme::scaled(16), variantWidth, Theme::scaled(14));
            QColor fill = Theme::green();
            fill.setAlpha(45);
            painter->setPen(Qt::NoPen);
            painter->setBrush(fill);
            painter->drawRoundedRect(QRectF(badge), 7, 7);
            painter->setFont(Theme::font(10, QFont::Bold));
            painter->setPen(Theme::green().lighter(115));
            painter->drawText(badge, Qt::AlignCenter, variant);
        }

        painter->setFont(Theme::font(11));
        painter->setPen(mutedColor);
        painter->drawText(QRect(textX, r.center().y() + 1, textWidth, Theme::scaled(17)),
                          Qt::AlignLeft | Qt::AlignVCenter,
                          painter->fontMetrics().elidedText(track.artist, Qt::ElideRight, textWidth));
        break;
    }
    case TrackTableModel::AlbumColumn:
    case TrackTableModel::DateColumn: {
        painter->setFont(Theme::font(12));
        painter->setPen(mutedColor);
        const QString text = index.data(Qt::DisplayRole).toString();
        painter->drawText(r, Qt::AlignLeft | Qt::AlignVCenter,
                          painter->fontMetrics().elidedText(text, Qt::ElideRight, r.width()));
        break;
    }
    case TrackTableModel::DurationColumn: {
        painter->setFont(Theme::font(12));
        painter->setPen(mutedColor);
        painter->drawText(QRect(r.left(), r.top(), r.width() - 64, r.height()),
                          Qt::AlignRight | Qt::AlignVCenter,
                          index.data(Qt::DisplayRole).toString());
        if (hovered) {
            const bool liked = m_context.playerController.isLiked(track);
            const QRect heart = heartRect(option.rect);
            painter->drawPixmap(heart, Theme::iconPixmap(
                liked ? QStringLiteral("heart-filled") : QStringLiteral("heart"),
                liked ? Theme::green() : mutedColor, 16));
            painter->drawPixmap(menuRect(option.rect),
                                Theme::iconPixmap(QStringLiteral("more"), mutedColor, 16));
        }
        break;
    }
    default:
        break;
    }

    painter->restore();
}

QSize TrackDelegate::sizeHint(const QStyleOptionViewItem &option, const QModelIndex &index) const
{
    Q_UNUSED(option)
    Q_UNUSED(index)
    return QSize(0, Theme::scaled(56));
}
