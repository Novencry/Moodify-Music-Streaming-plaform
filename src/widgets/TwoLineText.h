#pragma once

#include <QPainter>
#include <QString>
#include <QTextLayout>

// `text` wrapped at words into at most `maxLines` lines, the last one elided.
inline QStringList clampedLines(const QString &text, const QFont &font, int width, int maxLines)
{
    const QFontMetrics metrics(font);
    QStringList lines;
    QTextLayout layout(text, font);
    layout.beginLayout();
    for (QTextLine line = layout.createLine(); line.isValid(); line = layout.createLine()) {
        line.setLineWidth(width);
        const bool last = lines.size() + 1 == maxLines;
        const QString part = last ? text.mid(line.textStart()) : text.mid(line.textStart(), line.textLength());
        lines.append(metrics.elidedText(part.trimmed(), Qt::ElideRight, width));
        if (last)
            break;
    }
    layout.endLayout();
    return lines;
}

inline void drawTwoLines(QPainter &painter, const QRect &rect, Qt::Alignment vertical, const QString &text)
{
    painter.drawText(rect, int(Qt::AlignLeft | vertical),
                     clampedLines(text, painter.font(), rect.width(), 2).join(QLatin1Char('\n')));
}
