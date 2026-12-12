#pragma once

// Internal lyric-line widget for LyricsPage. Not part of the app-facing
// API: the page owns every instance through its private m_lines vector.

#include <QColor>
#include <QFont>
#include <QFontMetrics>
#include <QMouseEvent>
#include <QPainter>
#include <QString>
#include <QVector>
#include <QWidget>

#include <functional>

inline QColor withAlpha(const QColor &color, int alpha)
{
    QColor result = color;
    result.setAlpha(alpha);
    return result;
}
class LyricLine : public QWidget
{
public:
    LyricLine(const QString &text, std::function<void()> onClick, QWidget *parent)
        : QWidget(parent)
        , m_text(text)
        , m_onClick(std::move(onClick))
    {
        if (m_onClick)
            setCursor(Qt::PointingHandCursor);
        setAttribute(Qt::WA_Hover);
        QSizePolicy policy(QSizePolicy::Preferred, QSizePolicy::Minimum);
        policy.setHeightForWidth(true);
        setSizePolicy(policy);
        setColor(QColor(0, 0, 0, 150));
    }

    void setAlignment(Qt::Alignment alignment) { m_alignment = alignment; }
    void setColor(const QColor &color)
    {
        m_color = color;
        update();
    }
    void setHoverColor(const QColor &color) { m_hoverColor = color; }
    void setEmphasis(qreal emphasis)
    {
        m_emphasis = emphasis;
        update();
    }
    void setEntrance(qreal entrance)
    {
        m_entrance = entrance;
        update();
    }
    void setKaraoke(bool karaoke)
    {
        m_karaoke = karaoke;
        update();
    }
    int textSize() const { return m_text.simplified().size(); }

    void setWordProgress(qreal progress)
    {
        const qreal bounded = qBound(0.0, progress, 1.0);
        // Skip repaint only when the fill has moved by a negligible
        // fraction of a character (the word timer fires at 60 Hz).
        // The previous half-character threshold visibly delayed the
        // fill on short lines: a 4-char line over 4 s showed no
        // progress at all for its first half second.
        if (qAbs(bounded - m_wordProgress) * qMax(1, m_text.size()) < 0.08)
            return;
        m_wordProgress = bounded;
        update();
    }
    void setXOffset(int offset)
    {
        m_xOffset = offset;
        update();
    }



    void setBaseFontSize(int pixelSize)
    {
        m_pixelSize = pixelSize;
        updateGeometry();
        update();
    }
    // No blur effect: dynamically installing/removing a
    // QGraphicsBlurEffect on scroll-area line widgets crashed
    // (access violation in QtCore) during playback, and a permanently
    // installed effect forces an offscreen render of every line on
    // every repaint. Distance is conveyed by alpha dimming instead
    // (see LyricsPage::applyLineStyle). Kept as a no-op for call-site
    // compatibility.
    void setBlurRadius(qreal radius)
    {
        m_blurRadius = radius;
    }

    bool hasHeightForWidth() const override { return true; }
    int heightForWidth(int width) const override
    {
        if (m_hfwWidth == width && m_hfwPixelSize == m_pixelSize)
            return m_hfwResult;

        QFont metricsFont = font();
        metricsFont.setPixelSize(m_pixelSize);
        const QFontMetrics metrics(metricsFont);
        const int textHeight = metrics.boundingRect(QRect(0, 0, qMax(60, width), 10000),
                                                    Qt::TextWordWrap, m_text).height();
        m_hfwWidth = width;
        m_hfwPixelSize = m_pixelSize;
        // Generous vertical padding: the active line renders up to 5%
        // larger than this base size, and ascenders/descenders of
        // wrapped lines need headroom or they clip into the line above.
        m_hfwResult = textHeight + qMax(18, int(m_pixelSize * 0.42));
        return m_hfwResult;
    }
    QSize sizeHint() const override { return QSize(820, heightForWidth(820)); }

protected:
    void paintEvent(QPaintEvent *) override
    {
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing);
        QFont lineFont = font();
        lineFont.setPixelSize(qMax(8, int(m_pixelSize * (1.0 + 0.05 * m_emphasis))));
        painter.setFont(lineFont);
        painter.setOpacity(0.10 + 0.90 * m_entrance);
        painter.translate(0, (1.0 - m_entrance) * 14.0);
        const int insetY = int(m_pixelSize * 0.21);
        const QRect textRect = rect().adjusted(2 + m_xOffset, insetY, -2 + m_xOffset, -insetY);
        if (!m_karaoke) {
            const QColor lineColor = m_hover ? m_hoverColor : m_color;
            if (m_blurRadius > 0.5) {
                // Soft focus for distant lines (Android blurs them):
                // a real QGraphicsBlurEffect crashed during playback
                // (see setBlurRadius), so overdraw the glyphs at small
                // offsets with a quarter-alpha pen instead.
                QColor soft = lineColor;
                soft.setAlpha(qMax(1, lineColor.alpha() / 4));
                painter.setPen(soft);
                const int step = qBound(1, int(m_blurRadius + 0.5), 3);
                for (const QPoint offset :
                     {QPoint(-step, 0), QPoint(step, 0), QPoint(0, -step), QPoint(0, step)}) {
                    painter.drawText(textRect.translated(offset),
                                     Qt::TextWordWrap | m_alignment, m_text);
                }
            }
            painter.setPen(lineColor);
            painter.drawText(textRect, Qt::TextWordWrap | m_alignment, m_text);
            return;
        }




        const QFontMetrics metrics(lineFont);
        if (!ensureAtoms(metrics, lineFont.pixelSize(), textRect.width()))
            return;
        const QVector<Atom> &atoms = m_atoms;
        const int spaceWidth = m_atomsSpaceWidth;

        const QColor litColor = m_hover ? m_hoverColor : m_color;
        // Android accompanist karaoke: the word is drawn dim, then the
        // lit colour is clipped in as a left-to-right sweep within the
        // word itself (not a per-word alpha blend), so the fill edge
        // travels through glyphs exactly like KaraokeLyricsView.
        QColor unlitColor = litColor;
        unlitColor.setAlpha(int(litColor.alpha() * 0.45));
        const qreal globalChar = m_wordProgress * m_atomsSimplifiedSize;

        int atomIndex = 0;
        int y = textRect.top() + metrics.ascent();
        while (atomIndex < atoms.size()) {
            int lineEnd = atomIndex;
            int lineWidth = 0;
            while (lineEnd < atoms.size()) {
                const int add = atoms.at(lineEnd).width
                                + (lineEnd > atomIndex && atoms.at(lineEnd).spaceBefore
                                       ? spaceWidth
                                       : 0);
                if (lineEnd > atomIndex && lineWidth + add > textRect.width())
                    break;
                lineWidth += add;
                ++lineEnd;
            }

            int x = textRect.left();
            if (m_alignment & Qt::AlignHCenter)
                x += (textRect.width() - lineWidth) / 2;
            else if (m_alignment & Qt::AlignRight)
                x += textRect.width() - lineWidth;

            for (int i = atomIndex; i < lineEnd; ++i) {
                if (i > atomIndex && atoms.at(i).spaceBefore)
                    x += spaceWidth;
                const Atom &atom = atoms.at(i);
                const qreal frac = atom.text.isEmpty()
                                       ? 1.0
                                       : qBound(0.0, (globalChar - atom.startChar)
                                                         / atom.text.size(),
                                                1.0);
                const QPoint atomPos(x, y);
                painter.setPen(unlitColor);
                painter.drawText(atomPos, atom.text);
                if (frac > 0.0 && atom.width > 0) {
                    painter.save();
                    painter.setClipRect(QRectF(x, y - metrics.ascent(),
                                               atom.width * frac, metrics.lineSpacing()));
                    painter.setPen(litColor);
                    painter.drawText(atomPos, atom.text);
                    painter.restore();
                }
                x += atom.width;
            }
            atomIndex = lineEnd;
            y += metrics.lineSpacing();
        }
    }

    void enterEvent(QEnterEvent *event) override
    {
        m_hover = true;
        update();
        QWidget::enterEvent(event);
    }
    void leaveEvent(QEvent *event) override
    {
        m_hover = false;
        update();
        QWidget::leaveEvent(event);
    }
    void mouseReleaseEvent(QMouseEvent *event) override
    {
        if (event->button() == Qt::LeftButton && m_onClick)
            m_onClick();
        QWidget::mouseReleaseEvent(event);
    }

private:
    struct Atom {
        QString text;
        int startChar = 0;
        bool spaceBefore = false;
        int width = 0;
    };

    // Karaoke layout cache: word atoms + measured widths depend only on
    // (text, font pixel size, available width), but emphasis animates
    // the pixel size, so the cache key includes it. Previously every
    // paint re-split and re-measured the whole line (O(n^2) on long
    // words) at word-timer rate.
    bool ensureAtoms(const QFontMetrics &metrics, int pixelSize, int textWidth)
    {
        if (m_atomsText == m_text && m_atomsPixelSize == pixelSize
            && m_atomsWidth == textWidth)
            return m_atomsSimplifiedSize > 0;

        m_atoms.clear();
        m_atomsText = m_text;
        m_atomsPixelSize = pixelSize;
        m_atomsWidth = textWidth;
        m_atomsSpaceWidth = metrics.horizontalAdvance(QLatin1Char(' '));

        const QString simplified = m_text.simplified();
        m_atomsSimplifiedSize = simplified.size();
        const QStringList words = simplified.split(QLatin1Char(' '), Qt::SkipEmptyParts);

        int charPos = 0;
        for (int wordIndex = 0; wordIndex < words.size(); ++wordIndex) {
            QString remaining = words.at(wordIndex);
            bool firstPiece = true;
            while (!remaining.isEmpty()) {
                int take = remaining.size();
                if (metrics.horizontalAdvance(remaining) > textWidth) {
                    take = 1;
                    while (take < remaining.size()
                           && metrics.horizontalAdvance(remaining.left(take + 1))
                                  <= textWidth)
                        ++take;
                }
                const QString piece = remaining.left(take);
                m_atoms.append({piece, charPos, firstPiece && wordIndex > 0,
                                metrics.horizontalAdvance(piece)});
                charPos += take;
                remaining = remaining.mid(take);
                firstPiece = false;
            }
            ++charPos;
        }
        return m_atomsSimplifiedSize > 0;
    }

    QString m_text;
    std::function<void()> m_onClick;
    QVector<Atom> m_atoms;
    QString m_atomsText;
    int m_atomsPixelSize = -1;
    int m_atomsWidth = -1;
    int m_atomsSpaceWidth = 0;
    int m_atomsSimplifiedSize = 0;
    mutable int m_hfwWidth = -1;
    mutable int m_hfwPixelSize = -1;
    mutable int m_hfwResult = 0;
    QColor m_color = QColor(0, 0, 0, 150);
    QColor m_hoverColor = QColor(0, 0, 0);
    qreal m_emphasis = 0.0;
    qreal m_entrance = 1.0;
    qreal m_wordProgress = 0.0;
    bool m_karaoke = false;
    int m_xOffset = 0;
    int m_pixelSize = 44;
    qreal m_blurRadius = 0.0;
    bool m_hover = false;
    Qt::Alignment m_alignment = Qt::AlignLeft;
};
