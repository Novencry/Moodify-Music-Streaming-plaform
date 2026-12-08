#pragma once

#include "Track.h"

#include <QObject>
#include <QPointer>

#include <memory>

class QWidget;

namespace moodify {

class PlayerController;

// Windows media-transport controls (SMTC): publishes the current track,
// artwork, seek timeline, and play/pause/next/previous/shuffle/repeat
// transport to the Windows 11 system media flyout (volume panel), lock
// screen, and keyboard media keys. Implemented with
// Windows.Media.SystemMediaTransportControls associated with the main
// window via ISystemMediaTransportControlsInterop; a no-op on other
// platforms and if WinRT activation fails (older Windows).
class MediaControls : public QObject
{
    Q_OBJECT
public:
    explicit MediaControls(QObject *parent = nullptr);
    ~MediaControls() override;

private slots:
    void onTrackChanged(const Track &track);
    void onPlaybackStateChanged(bool playing);
    void onPositionMillisecondsChanged(int positionMs, int durationMs);
    void onShuffleChanged(bool enabled);
    void onRepeatChanged(int mode);
    void onArtworkReady(const QString &key);

private:
    struct Impl;
    bool ensureSession();
    void updateDisplay();
    void updateStatus();
    void updateTimeline(bool force);
    void updateShuffleRepeat();
    QString thumbnailFileFor(const Track &track);
    void disableSession();
    // Marshalled from WinRT event handlers (any apartment) onto the GUI
    // thread; action ids are the SMTC button ordinals mapped in the
    // handler, seek is a separate path.
    void handleButton(int button);
    void handleSeekRequested(qint64 positionMs);

    QPointer<QWidget> m_window;
    PlayerController *m_player = nullptr;
    Track m_track;
    bool m_hasTrack = false;
    bool m_playing = false;
    bool m_shuffle = false;
    int m_repeatMode = 0;
    int m_positionMs = 0;
    int m_durationMs = 0;
    int m_lastTimelinePositionMs = -1;
    int m_lastTimelineDurationMs = -1;
    QString m_thumbnailPath;
    qint64 m_thumbnailCacheKey = 0;
    bool m_sessionReady = false;
    bool m_failed = false;
    std::unique_ptr<Impl> m_impl;
};

} // namespace moodify
