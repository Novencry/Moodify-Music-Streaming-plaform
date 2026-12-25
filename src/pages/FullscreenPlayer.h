#pragma once

#include "Track.h"

#include <QElapsedTimer>
#include <QPixmap>
#include <QVector>
#include <QWidget>

class CoverWidget;
class LyricsPage;
class QLabel;
class QMouseEvent;
class QSlider;
class QTimer;
class QToolButton;
class QGraphicsDropShadowEffect;
class QGraphicsOpacityEffect;
class QVariantAnimation;
namespace moodify {
struct AppContext;
}






class FullscreenPlayer : public QWidget
{
    Q_OBJECT
public:
    explicit FullscreenPlayer(moodify::AppContext &context, QWidget *parent = nullptr);
    ~FullscreenPlayer() override;

signals:
    void closeRequested();
    void minimizeRequested();
    void expandRequested();

protected:
    bool eventFilter(QObject *watched, QEvent *event) override;
    void paintEvent(QPaintEvent *event) override;
    void resizeEvent(QResizeEvent *event) override;
    void keyPressEvent(QKeyEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void showEvent(QShowEvent *event) override;
    void hideEvent(QHideEvent *event) override;

private:
    QToolButton *makeTopButton(const QString &icon, const QString &tooltip);
    QToolButton *makeControlButton(const QString &icon, const QString &tooltip, int size,
                                   int extent = -1, int radius = -1, int bgAlpha = 0);
    void applyPlayRadius(int radius);
    void updateTrack(const Track &track);
    void updatePlayback(bool playing);
    void updatePosition(int position, int duration);
    void updatePositionMs(int positionMs, int durationMs);
    void seekOrSnapBack();
    void smoothTick();
    void updateVolume(int volume, bool muted);
    void updateShuffle(bool enabled);
    void updateRepeat(int mode);
    void refreshBackground();
    void updateSmoothTimer();
    void updateBlobTimer();
    // Inhibits Windows display sleep while fullscreen is visible.
    void setDisplayAwake(bool awake);
    // ivLyrics-style idle chrome: transport/top bar fade out after a
    // few seconds without mouse movement and return on any movement.
    void pokeChrome();
    void setChromeOpacity(qreal opacity);

    moodify::AppContext &m_context;
    Track m_track;
    QPixmap m_backgroundFull;
    QPixmap m_backgroundPrevious;
    qreal m_bgFade = 1.0;
    QVariantAnimation *m_bgFadeAnim = nullptr;
    QVariantAnimation *m_chromeAnim = nullptr;
    QTimer *m_chromeTimer = nullptr;
    QTimer *m_blobTimer = nullptr;
    // Moves only together with a full repaint: a child repainting on its
    // own would otherwise show the glows elsewhere than the page around it.
    qreal m_blobSeconds = 0.0;
    bool m_chromeVisible = true;
    QVector<QWidget *> m_chromeWidgets;
    QVector<QGraphicsOpacityEffect *> m_chromeEffects;
    quint64 m_bgGeneration = 0;
    QTimer *m_bgDebounce = nullptr;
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
    // Play-button corner morph (Android: 90 ms tween between the
    // playing/paused radii), adapted to the desktop button size.
    int m_playRadius = 40;
    QVariantAnimation *m_playRadiusAnim = nullptr;
    LyricsPage *m_lyrics = nullptr;
    bool m_seeking = false;
    bool m_playing = false;
    bool m_displayAwake = false;



    QTimer *m_smoothTimer = nullptr;
    QGraphicsDropShadowEffect *m_coverShadow = nullptr;
    QElapsedTimer m_positionClock;
    qint64 m_targetPositionMs = 0;
    qint64 m_durationMs = 0;
    QSlider *m_clickScrubSlider = nullptr;
};
