#pragma once

#include <QAudio>
#include <QAudioDevice>
#include <QByteArray>
#include <QMediaPlayer>
#include <QObject>
#include <QVector>

#include <array>

#include "DspEngine.h"
#include "Track.h"



class QAudioBuffer;
class QAudioBufferOutput;
class QAudioOutput;
class QVideoSink;
class QTimer;
class QMediaDevices;
namespace moodify {

// Opt an already-started child process (FFmpeg decode, yt-dlp resolve /
// download) out of Windows power throttling. Children spawned while
// Moodify is a background process are throttled to near-zero CPU, which
// starves the pump/resolve work and freezes playback transitions; the
// explicit opt-out keeps them running at full speed. No-op off Windows
// or for pid <= 0.
void disablePowerThrottlingForProcess(qint64 pid);

class Player : public QObject {
    Q_OBJECT
public:
    static constexpr int kBandCount = 10;
    static const std::array<int, kBandCount> &bandFrequencies();

    explicit Player(QObject *parent = nullptr);
    ~Player() override;

    void playFile(const QString &path);
    void playFileVideo(const QString &path);
    // The source actually loaded in the player (file path or URL), in both
    // native and DSP modes. Used to restart the current source reliably.
    QString currentPath() const { return m_currentPath; }
    bool videoMode() const { return m_videoMode; }
    QVideoSink *videoSink() const { return m_videoSink; }
    void togglePause();
    void stop();
    void seek(int ms);
    void setVolume(int percent);
    // Keep this process exempt from Windows power throttling (EcoQoS)
    // while set. Player also applies the exemption automatically while
    // real audio is in the Playing state; this flag covers the
    // controller's simulated-clock fallback, which has no Player state.
    void setPowerThrottlingExempt(bool exempt);
    void setPlaybackRate(double rate);
    void setCrossfade(bool enabled, int durationMs);
    void setEbuR128(bool enabled);
    bool ebuR128Enabled() const { return m_ebuR128; }
    // Integrated-loudness target (LUFS) for the loudnorm filter used
    // when EBU R128 normalization is on. Settings maps its
    // Quiet/Normal/Loud levels onto targets here.
    void setLoudnessTarget(double lufs);
    double loudnessTarget() const { return m_loudnessTarget; }
    bool crossfadeEnabled() const { return m_crossfadeEnabled; }
    int crossfadeDurationMs() const { return m_crossfadeDurationMs; }
    void setBitPerfect(bool enabled);
    bool bitPerfectEnabled() const { return m_bitPerfect; }
    void setPitch(double semitones);
    double pitchSemitones() const { return m_pitchSemitones; }
    void setSystemEq(bool enabled);
    bool systemEqEnabled() const { return m_systemEq; }
    void setSpatialAudio(bool enabled);
    bool spatialAudioEnabled() const { return m_spatialAudio; }
    void setAudioOutputDevice(const QAudioDevice &device);

    QMediaPlayer::PlaybackState state() const;
    qint64 position() const;
    qint64 duration() const;
    QMediaPlayer *mediaPlayer() const { return m_player; }

    void setCurrentTrack(const Track &track) { m_track = track; }
    Track currentTrack() const { return m_track; }


    void setEqualizer(bool enabled, double preampDb, const std::array<double, kBandCount> &gainsDb);
    bool eqEnabled() const { return m_eqEnabled; }
    double preampDb() const { return m_preampDb; }
    const std::array<double, kBandCount> &eqGains() const { return m_eqGainsDb; }
    static QString ffmpegExecutable();
    bool usingDsp() const { return m_usingDsp; }
    // Spectrum FFT work (audioMetrics) only runs while the EQ page is
    // visible; it has no other consumer.
    void setSpectrumVisible(bool visible);
    bool spectrumVisible() const { return m_spectrumVisible; }

signals:
    void stateChanged(QMediaPlayer::PlaybackState state);
    void positionChanged(qint64 ms);
    void durationChanged(qint64 ms);
    void mediaStatusChanged(QMediaPlayer::MediaStatus status);
    // sourceUnreadable: the file or stream itself could not be decoded,
    // as opposed to a device, network or missing-tool failure.
    void errorOccurred(const QString &error, bool sourceUnreadable);
    void audioMetrics(qreal energy, qreal bassPulse, const QVector<qreal> &bands);

private:
    bool shouldUseDspPipeline() const;
    // Moves the current source between the native player and the DSP
    // pipeline when a setting changed which one it needs. False when no
    // move was needed.
    bool reroutePipeline(bool wasDsp);
    bool isCurrentDsp(quint16 generation) const;





    void applyDefaultAudioOutput();
    void updatePowerThrottlingExemption(bool force = false);
    void watchdogTick();
    void restartPlaybackAt(qint64 posMs);
    void startDspPipeline(const QString &path, qint64 startMs, bool paused = false);
    void stopDspPipeline();
    void pushDspMix();
    void saveAudioSettings();
    void scheduleDspRestart();
    void processFftAndBeat(const float *interleaved, int frameCount, int channels, int sampleRate);
    void onAudioBufferReceived(const QAudioBuffer &buffer);
    void crossfadeTo(const QString &path);
    void onFadeTick();
    void finishCrossfade();

    QMediaPlayer *m_player = nullptr;
    QAudioOutput *m_audio = nullptr;
    QVideoSink *m_videoSink = nullptr;
    bool m_videoMode = false;
    bool m_nextPlayIsVideo = false;
    QTimer *m_deviceWatchTimer = nullptr;
    QMediaDevices *m_mediaDevices = nullptr;
    bool m_applyingOutputChange = false;

    QAudioBufferOutput *m_bufferOutput = nullptr;
    Track m_track;
    QString m_currentPath;
    int m_volumePercent = 40;


    DspEngine *m_engine = nullptr;
    quint16 m_dspGeneration = 0;
    bool m_dspRunning = false;
    QByteArray m_sinkDeviceId;
    QMediaPlayer::PlaybackState m_dspState = QMediaPlayer::StoppedState;
    bool m_usingDsp = false;
    QTimer *m_watchdogTimer = nullptr;
    bool m_powerExemptPlaying = false;
    bool m_powerExemptRequested = false;
    bool m_powerExemptApplied = false;
    bool m_powerOptOutFailureLogged = false;
    qint64 m_lastWatchPosMs = -1;
    qint64 m_watchRestartPosMs = -1;
    int m_stallTicks = 0;
    int m_stallRestarts = 0;
    int m_endTicks = 0;
    qint64 m_endTickPosMs = -1;
    qint64 m_dspBaseMs = 0;
    qint64 m_dspDurationMs = 0;


    bool m_crossfadeEnabled = false;
    double m_loudnessTarget = -23.0;
    bool m_ebuR128 = false;
    bool m_bitPerfect = false;
    bool m_systemEq = false;
    bool m_spatialAudio = false;
    double m_pitchSemitones = 0.0;
    int m_crossfadeDurationMs = 3000;
    bool m_crossfadeActive = false;
    QTimer *m_fadeTimer = nullptr;
    QTimer *m_eqSaveTimer = nullptr;
    QTimer *m_dspRestartTimer = nullptr;
    QMediaPlayer *m_fadePlayer = nullptr;
    QAudioOutput *m_fadeAudio = nullptr;
    QString m_fadePath;
    int m_fadeElapsed = 0;

    bool m_eqEnabled = false;
    double m_preampDb = 0.0;
    std::array<double, kBandCount> m_eqGainsDb{};


    double m_bassLp1 = 0.0;
    double m_bassLp2 = 0.0;
    double m_bassAvg = 0.015;
    double m_smoothEnergy = 0.0;
    double m_smoothBeat = 0.0;
    QVector<qreal> m_smoothBands;
    qint64 m_lastMetricsEmitMs = 0;
    bool m_spectrumVisible = false;
    int m_goertzelSampleRate = -1;
    int m_goertzelN = -1;
    std::array<double, kBandCount> m_goertzelCoeffs{};
};

} // namespace moodify

