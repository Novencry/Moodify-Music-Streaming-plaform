#pragma once

#include "Track.h"

#include <QObject>
#include <QPixmap>

class QPainter;
class QTimer;
class QVariantAnimation;

// The blurred cover with drifting glows behind the lyrics page and the
// fullscreen player. The finished picture is kept and only drawn again when
// it changes, so a lyric line repainting on its own costs a copy and always
// matches the page around it.
class LyricsBackdrop : public QObject
{
public:
    LyricsBackdrop(QWidget *page, int fadeMs);

    void setTrack(const Track &track);
    // Remakes the blurred cover, now or once resizing has settled.
    void refresh();
    void refreshSoon();
    void setMoving(bool moving);
    // Drops the kept picture while the page is hidden.
    void release();

    void paint(QPainter &painter);

private:
    void invalidate();
    void applyCover(const QImage &image);
    QImage render(const QSize &size) const;

    QWidget *m_page;
    Track m_track;
    QPixmap m_cover;
    QPixmap m_previousCover;
    qreal m_fade = 1.0;
    qreal m_glowSeconds = 0.0;
    QPixmap m_picture;
    bool m_dirty = true;
    quint64 m_generation = 0;
    QTimer *m_glowTimer;
    QTimer *m_settleTimer;
    QVariantAnimation *m_fadeAnimation;
};
