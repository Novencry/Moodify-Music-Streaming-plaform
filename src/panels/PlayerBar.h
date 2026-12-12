#pragma once

#include "Track.h"

#include <QElapsedTimer>
#include <QFrame>

class QLabel;
class QPushButton;
class QSlider;
class QTimer;
class QToolButton;
class BarsLoaderWidget;
class CoverWidget;
class ElideLabel;
class QGraphicsDropShadowEffect;
namespace moodify {
struct AppContext;
class TogetherDialog;
}




class PlayerBar : public QFrame
{
    Q_OBJECT
public:
    explicit PlayerBar(moodify::AppContext &context, QWidget *parent = nullptr);


    void setLyricsActive(bool active);

    void setTogetherActive(bool active);

    void setEqualizerActive(bool active);

    void setMiniPlayerActive(bool active);

    // Narrow windows: drop the secondary buttons and shorten the volume slider.
    void setCompact(bool compact);

signals:
    void nowPlayingToggled();
    void queueToggled();
    void lyricsRequested();
    void equalizerRequested();
    void fullscreenRequested();
    void miniPlayerRequested();

private slots:
    void updateTrack(const Track &track);
    void updatePlayback(bool playing);
    void updatePosition(int position, int duration);
    void updatePositionMs(int positionMs, int durationMs);
    void smoothTick();
    void updateLiked();
    void updateShuffle(bool enabled);
    void updateRepeat(int mode);
    void updateVolume(int volume, bool muted);

protected:
    bool eventFilter(QObject *watched, QEvent *event) override;
    bool event(QEvent *event) override;

private:
    void showStatusLine();
    void updateDiscordRemote();
    QToolButton *makeButton(const QString &icon, const QString &tooltip, int size = 18);
    // Icon ink for the bar surface: dark on the light sanded bar,
    // light on the dark-glass bar (adaptive dark mode).
    QColor barInk() const;
    void refreshBarIcons();
    void updateScrubBubble(int valueMs);
    void hideScrubBubble();
    void updateSmoothTimer();

    moodify::AppContext &m_context;
    CoverWidget *m_cover = nullptr;
    BarsLoaderWidget *m_loader = nullptr;
    ElideLabel *m_title = nullptr;
    ElideLabel *m_artist = nullptr;
    QToolButton *m_like = nullptr;
    QToolButton *m_shuffle = nullptr;
    QToolButton *m_repeat = nullptr;
    QPushButton *m_playPause = nullptr;
    QSlider *m_progress = nullptr;
    QSlider *m_volume = nullptr;
    QLabel *m_elapsed = nullptr;
    QLabel *m_remaining = nullptr;
    QToolButton *m_mute = nullptr;
    QToolButton *m_lyricsButton = nullptr;
    QToolButton *m_eqButton = nullptr;
    QToolButton *m_miniButton = nullptr;
    QToolButton *m_togetherButton = nullptr;
    moodify::TogetherDialog *m_togetherDialog = nullptr;
    QList<QWidget *> m_wideOnly;
    Track m_track;
    bool m_seeking = false;
    bool m_playing = false;



    QTimer *m_smoothTimer = nullptr;
    QTimer *m_noticeTimer = nullptr;
    QToolButton *m_discordButton = nullptr;
    QString m_status;
    QGraphicsDropShadowEffect *m_shadowEffect = nullptr;
    QElapsedTimer m_positionClock;
    qint64 m_targetPositionMs = 0;
    qint64 m_durationMs = 0;
    QLabel *m_scrubBubble = nullptr;


    QSlider *m_clickScrubSlider = nullptr;
};
