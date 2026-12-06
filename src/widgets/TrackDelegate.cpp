#include "TrackDelegate.h"

#include "PlayerController.h"
#include "Theme.h"
#include "TrackTableModel.h"
#include "TrackTableView.h"

#include <QPainter>
#include <QPainterPath>


using namespace moodify;
TrackDelegate::TrackDelegate(QObject *parent)
    : QStyledItemDelegate(parent)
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

    const Track track = index.data(TrackTableModel::TrackRole).value<Track>();
    auto *view = qobject_cast<const TrackTableView *>(option.widget);
    const bool hovered = view && view->hoveredRow() == index.row();
    const bool selected = option.state & QStyle::State_Selected;
    const bool current = PlayerController::instance()->hasTrack()
        && PlayerController::instance()->currentTrack() == track;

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
        path.addRoundedRect(QRectF(pill), 10, 10);
        painter->fillPath(path, QColor(0, 0, 0, selected ? 38 : 20));
        painter->setPen(QColor(255, 255, 255, selected ? 36 : 20));
        painter->drawLine(pill.left() + 10, pill.top() + 1, pill.right() - 10,
                          pill.top() + 1);
        painter->setPen(Qt::NoPen);
    }

    const QRect r = option.rect.adjusted(6, 0, -6, 0);
    switch (index.column()) {
    case TrackTableModel::IndexColumn: {
        if (hovered || current) {
            const QPixmap play = Theme::iconPixmap(QStringLiteral("play"), Theme::green(), 14);
            painter->drawPixmap(r.center() - QPoint(play.width() / 2, play.height() / 2), play);
        } else {
            painter->setFont(Theme::font(13));
            painter->setPen(Theme::muted());
            painter->drawText(r, Qt::AlignCenter, QString::number(index.row() + 1));
        }
        break;
    }
    case TrackTableModel::TitleColumn: {
        const QRect cover(r.left(), r.center().y() - 20, 40, 40);
        QPainterPath clip;
        clip.addRoundedRect(QRectF(cover), 4, 4);
        painter->save();
        painter->setClipPath(clip);
        painter->drawPixmap(cover, Theme::coverFor(track, 40));
        painter->restore();

        const int textX = cover.right() + 10;
        const int textWidth = r.right() - textX;
        painter->setFont(Theme::font(13, QFont::DemiBold));
        painter->setPen(current ? Theme::green() : Theme::text());
        const QString variant = trackVariantBadge(track);
        const int variantWidth = variant.isEmpty()
            ? 0
            : QFontMetrics(Theme::font(10, QFont::Bold)).horizontalAdvance(variant) + 16;
        const int badgeWidth = (track.explicitFlag ? 20 : 0)
            + (variantWidth > 0 ? variantWidth + 6 : 0);
        const QString title = painter->fontMetrics().elidedText(
            track.title, Qt::ElideRight, qMax(20, textWidth - badgeWidth));
        painter->drawText(QRect(textX, r.top() + 8, textWidth, 19), Qt::AlignLeft | Qt::AlignVCenter,
                          title);

        if (track.explicitFlag) {
            const int x = textX + painter->fontMetrics().horizontalAdvance(title) + 6;
            const QRect badge(x, r.top() + 11, 14, 14);
            painter->setPen(Qt::NoPen);
            painter->setBrush(Theme::muted());
            painter->drawRoundedRect(badge, 2, 2);
            painter->setFont(Theme::font(9, QFont::Bold));
            painter->setPen(Qt::white);
            painter->drawText(badge, Qt::AlignCenter, QStringLiteral("E"));
        }

        if (!variant.isEmpty()) {
            const int x = textX
                + QFontMetrics(Theme::font(13, QFont::DemiBold)).horizontalAdvance(title) + 6
                + (track.explicitFlag ? 20 : 0);
            const QRect badge(x, r.top() + 11, variantWidth, 14);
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
        painter->setPen(Theme::muted());
        painter->drawText(QRect(textX, r.top() + 28, textWidth, 17),
                          Qt::AlignLeft | Qt::AlignVCenter,
                          painter->fontMetrics().elidedText(track.artist, Qt::ElideRight, textWidth));
        break;
    }
    case TrackTableModel::AlbumColumn:
    case TrackTableModel::DateColumn: {
        painter->setFont(Theme::font(12));
        painter->setPen(Theme::muted());
        const QString text = index.data(Qt::DisplayRole).toString();
        painter->drawText(r, Qt::AlignLeft | Qt::AlignVCenter,
                          painter->fontMetrics().elidedText(text, Qt::ElideRight, r.width()));
        break;
    }
    case TrackTableModel::DurationColumn: {
        painter->setFont(Theme::font(12));
        painter->setPen(Theme::muted());
        painter->drawText(QRect(r.left(), r.top(), r.width() - 64, r.height()),
                          Qt::AlignRight | Qt::AlignVCenter,
                          index.data(Qt::DisplayRole).toString());
        if (hovered) {
            const bool liked = PlayerController::instance()->isLiked(track);
            const QRect heart = heartRect(option.rect);
            painter->drawPixmap(heart, Theme::iconPixmap(
                liked ? QStringLiteral("heart-filled") : QStringLiteral("heart"),
                liked ? Theme::green() : Theme::muted(), 16));
            painter->drawPixmap(menuRect(option.rect),
                                Theme::iconPixmap(QStringLiteral("more"), Theme::muted(), 16));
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
    return QSize(0, 56);
}
