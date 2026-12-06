#pragma once

#include <QAudio>
#include <QAudioDevice>
#include <QByteArray>
#include <QMediaPlayer>
#include <QObject>
#include <QVector>

#include <array>

#include "Track.h"



class QAudioBuffer;
class QAudioBufferOutput;
class QAudioOutput;
class QAudioSink;
class QIODevice;
class QProcess;
class QVideoSink;
class QTimer;
namespace moodify {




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
    void setPlaybackRate(double rate);
    void setCrossfade(bool enabled, int durationMs);
    void setEbuR128(bool enabled);
    bool ebuR128Enabled() const { return m_ebuR128; }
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

signals:
    void stateChanged(QMediaPlayer::PlaybackState state);
    void positionChanged(qint64 ms);
    void durationChanged(qint64 ms);
    void mediaStatusChanged(QMediaPlayer::MediaStatus status);
    void errorOccurred(const QString &error);
    void audioMetrics(qreal energy, qreal bassPulse, const QVector<qreal> &bands);

private:
    struct Biquad {
        double b0 = 1.0, b1 = 0.0, b2 = 0.0, a1 = 0.0, a2 = 0.0;
        double z1L = 0.0, z2L = 0.0, z1R = 0.0, z2R = 0.0;
        void resetState() { z1L = z2L = z1R = z2R = 0.0; }
        void configurePeaking(double freq, double sampleRate, double q, double gainDb);
        inline float processLeft(float x);
        inline float processRight(float x);
    };

    bool shouldUseDspPipeline() const;





    void applyDefaultAudioOutput();
    void startDspPipeline(const QString &path, qint64 startMs);
    void stopDspPipeline();
    void pumpDsp();
    void updateEqCoefficients();
    void processFftAndBeat(const float *interleaved, int frameCount, int channels, int sampleRate);
    void onAudioBufferReceived(const QAudioBuffer &buffer);
    void probeDurationAsync(const QString &path);
    void crossfadeTo(const QString &path);
    void onFadeTick();
    void finishCrossfade();

    QMediaPlayer *m_player = nullptr;
    QAudioOutput *m_audio = nullptr;
    QVideoSink *m_videoSink = nullptr;
    bool m_videoMode = false;
    bool m_nextPlayIsVideo = false;
    QTimer *m_deviceWatchTimer = nullptr;
    bool m_applyingOutputChange = false;
    QAudioBufferOutput *m_bufferOutput = nullptr;
    Track m_track;
    QString m_currentPath;
    int m_volumePercent = 40;


    QProcess *m_ffmpeg = nullptr;
    QAudioSink *m_audioSink = nullptr;
    QByteArray m_sinkDeviceId;
    QIODevice *m_sinkIo = nullptr;
    QTimer *m_pumpTimer = nullptr;
    QByteArray m_pcmRemainder;
    QMediaPlayer::PlaybackState m_dspState = QMediaPlayer::StoppedState;
    bool m_usingDsp = false;
    bool m_ffmpegEof = false;
    qint64 m_dspBaseMs = 0;
    qint64 m_dspSamplesPlayed = 0;
    qint64 m_dspDurationMs = 0;


    bool m_crossfadeEnabled = false;
    bool m_ebuR128 = false;
    bool m_bitPerfect = false;
    bool m_systemEq = false;
    bool m_spatialAudio = false;
    double m_pitchSemitones = 0.0;
    int m_crossfadeDurationMs = 3000;
    bool m_crossfadeActive = false;
    QTimer *m_fadeTimer = nullptr;
    QMediaPlayer *m_fadePlayer = nullptr;
    QAudioOutput *m_fadeAudio = nullptr;
    QString m_fadePath;
    int m_fadeElapsed = 0;

    bool m_eqEnabled = false;
    double m_preampDb = 0.0;
    std::array<double, kBandCount> m_eqGainsDb{};
    std::array<Biquad, kBandCount> m_biquads;


    double m_bassLp1 = 0.0;
    double m_bassLp2 = 0.0;
    double m_bassAvg = 0.015;
    double m_smoothEnergy = 0.0;
    double m_smoothBeat = 0.0;
    QVector<qreal> m_smoothBands;
    qint64 m_lastMetricsEmitMs = 0;
};

} // namespace moodify

