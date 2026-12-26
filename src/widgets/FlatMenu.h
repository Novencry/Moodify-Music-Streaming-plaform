#pragma once

#include "Theme.h"

#include <QPainter>
#include <QPixmap>
#include <QString>

// How the Minimal theme draws the title bar and sidebar menus: a solid
// surface, and rows without badges that only show a fill under the pointer.
namespace FlatMenu {

constexpr int kMargin = 4;

struct Row {
    QPixmap icon;
    QString title;
    QString subtitle;
    QString trailing;
    bool unread = false;
    bool hovered = false;
};

inline int rowHeight(bool twoLines)
{
    return Theme::scaled(twoLines ? 52 : 40);
}

inline QPixmap icon(const QString &name)
{
    return name.isEmpty() ? QPixmap() : Theme::iconPixmap(name, Theme::muted(), 20);
}

inline void paintSurface(QPainter &painter, const QRect &rect)
{
    painter.fillRect(rect, Theme::menuSurface());
}

inline void paintRow(QPainter &painter, const QRect &rect, const Row &row)
{
    if (row.hovered) {
        painter.setPen(Qt::NoPen);
        painter.setBrush(Theme::minimalRowFill(true, false));
        painter.drawRoundedRect(rect, 4, 4);
    }

    constexpr int kInset = 12;
    int left = rect.left() + kInset;
    if (!row.icon.isNull()) {
        const QSize size = row.icon.deviceIndependentSize().toSize();
        painter.drawPixmap(QPoint(left, rect.center().y() + 1 - size.height() / 2), row.icon);
        left += size.width() + kInset;
    }
    const int right = rect.right() - kInset;

    int titleRight = right;
    const int lineHeight = Theme::scaled(18);
    const bool twoLines = !row.subtitle.isEmpty();
    const int titleTop = twoLines ? rect.center().y() + 1 - lineHeight
                                  : rect.center().y() + 1 - lineHeight / 2;
    if (!row.trailing.isEmpty()) {
        painter.setFont(Theme::font(12));
        painter.setPen(Theme::muted());
        painter.drawText(QRect(rect.left(), titleTop, right - rect.left(), lineHeight),
                         Qt::AlignRight | Qt::AlignVCenter, row.trailing);
        titleRight -= painter.fontMetrics().horizontalAdvance(row.trailing) + kInset;
    }
    if (row.unread) {
        painter.setPen(Qt::NoPen);
        painter.setBrush(Theme::accent());
        painter.drawEllipse(QPointF(right - 3, titleTop + lineHeight * 1.5), 3, 3);
    }

    const auto line = [&](int top, int end, const QColor &color, const QString &text) {
        painter.setPen(color);
        painter.drawText(QRect(left, top, end - left, lineHeight),
                         Qt::AlignLeft | Qt::AlignVCenter,
                         painter.fontMetrics().elidedText(text, Qt::ElideRight, end - left));
    };
    painter.setFont(Theme::font(13));
    line(titleTop, titleRight, Theme::text(), row.title);
    if (twoLines) {
        painter.setFont(Theme::font(12));
        line(titleTop + lineHeight, row.unread ? right - kInset : right, Theme::muted(),
             row.subtitle);
    }
}

} // namespace FlatMenu
