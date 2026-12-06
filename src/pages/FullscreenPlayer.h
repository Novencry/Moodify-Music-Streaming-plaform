#pragma once

#include "Track.h"

#include <QElapsedTimer>
#include <QPixmap>
#include <QWidget>

class CoverWidget;
class LyricsPage;
class QLabel;
class QSlider;
class QTimer;
class QToolButton;






class FullscreenPlayer : public QWidget
{
    Q_OBJECT
public:
    explicit FullscreenPlayer(QWidget *parent = nullptr);

signals:
    void closeRequested();
    void minimizeRequested();
    void expandRequested();

protected:
    bool eventFilter(QObject *watched, QEvent *event) override;
    void paintEvent(QPaintEvent *event) override;
    void resizeEvent(QResizeEvent *event) override;
    void keyPressEvent(QKeyEvent *event) override;

private:
    QToolButton *makeTopButton(const QString &icon, const QString &tooltip);
    QToolButton *makeControlButton(const QString &icon, const QString &tooltip, int size);
    void updateTrack(const Track &track);
    void updatePlayback(bool playing);
    void updatePosition(int position, int duration);
    void updatePositionMs(int positionMs, int durationMs);
    void smoothTick();
    void updateVolume(int volume, bool muted);
    void updateShuffle(bool enabled);
    void updateRepeat(int mode);
    void refreshBackground();

    Track m_track;
    QPixmap m_backgroundSmall;
    QPixmap m_backgroundFull;
    CoverWidget *m_cover = nullptr;
    QLabel *m_title = nullptr;
    QLabel *m_artist = nullptr;
    QSlider *m_progress = nullptr;
    QLabel *m_elapsed = nullptr;
    QLabel *m_total = nullptr;
    QToolButton *m_playPause = nullptr;
    QToolButton *m_shuffle = nullptr;
    QToolButton *m_repeat = nullptr;
    QToolButton *m_mute = nullptr;
    QSlider *m_volume = nullptr;
    LyricsPage *m_lyrics = nullptr;
    bool m_seeking = false;
    bool m_playing = false;



    QTimer *m_smoothTimer = nullptr;
    QElapsedTimer m_positionClock;
    qint64 m_targetPositionMs = 0;
    qint64 m_durationMs = 0;
    QSlider *m_clickScrubSlider = nullptr;
};
