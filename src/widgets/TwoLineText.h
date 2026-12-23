#pragma once

#include <QPainter>
#include <QString>
#include <QTextLayout>

// `text` wrapped at words into at most two lines, the second one elided.
inline QStringList twoLines(const QString &text, const QFont &font, int width)
{
    QTextLayout layout(text, font);
    layout.beginLayout();
    QTextLine first = layout.createLine();
    if (first.isValid())
        first.setLineWidth(width);
    layout.endLayout();
    if (!first.isValid())
        return {};
    const QFontMetrics metrics(font);
    const QString rest = text.mid(first.textLength()).trimmed();
    QStringList lines{metrics.elidedText(text.left(first.textLength()).trimmed(), Qt::ElideRight, width)};
    if (!rest.isEmpty())
        lines.append(metrics.elidedText(rest, Qt::ElideRight, width));
    return lines;
}

inline void drawTwoLines(QPainter &painter, const QRect &rect, Qt::Alignment vertical, const QString &text)
{
    painter.drawText(rect, int(Qt::AlignLeft | vertical),
                     twoLines(text, painter.font(), rect.width()).join(QLatin1Char('\n')));
}
