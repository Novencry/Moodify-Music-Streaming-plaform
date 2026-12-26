#pragma once

#include <QAudioDevice>
#include <QByteArray>
#include <QMutex>
#include <QObject>
#include <QString>
#include <QStringList>

#include <array>
#include <atomic>

class QAudioSink;
class QIODevice;
class QLocalServer;
class QLocalSocket;
class QProcess;
class QThread;
class QTimer;

namespace moodify {

struct PeakingBiquad {
    double b0 = 1.0, b1 = 0.0, b2 = 0.0, a1 = 0.0, a2 = 0.0;
    double z1L = 0.0, z2L = 0.0, z1R = 0.0, z2R = 0.0;
    void resetState() { z1L = z2L = z1R = z2R = 0.0; }
    void configurePeaking(double freq, double sampleRate, double q, double gainDb);
    void copyCoefficients(const PeakingBiquad &other);
    float processLeft(float x)
    {
        const double y = b0 * x + z1L;
        z1L = b1 * x - a1 * y + z2L;
        z2L = b2 * x - a2 * y;
        return static_cast<float>(y);
    }
    float processRight(float x)
    {
        const double y = b0 * x + z1R;
        z1R = b1 * x - a1 * y + z2R;
        z2R = b2 * x - a2 * y;
        return static_cast<float>(y);
    }
};

// Gain, EQ and crossfade settings the decode thread applies per chunk.
struct DspMix {
    static constexpr int kBandCount = 10;
    float gain = 0.4f;
    double preampGain = 1.0;
    bool applyEq = true;
    bool crossfade = false;
    int crossfadeMs = 3000;
    std::array<PeakingBiquad, kBandCount> eq{};
};

// Builds the per-chunk DSP mix from Player state. The EQ power toggle
// and system-EQ bypass both gate applyEq (and neutralize the preamp):
// a mix built for a disabled EQ must leave the signal untouched even
// when the pipeline runs for loudnorm/pitch/spatial reasons.
DspMix makeDspMix(bool eqEnabled, bool systemEq, bool bitPerfect, double preampDb,
                  const std::array<double, DspMix::kBandCount> &gainsDb, float volumePercent,
                  bool crossfade, int crossfadeMs);

// The FFmpeg decode -> EQ -> QAudioSink pump, on its own thread, so a busy
// UI thread (a window resize drag starves its timers) cannot underrun the
// sink. Every pipeline start gets a generation; signals carry it so the
// owner can drop ones from a pipeline it already replaced.
class DspEngine : public QObject {
    Q_OBJECT
public:
    static constexpr int kSampleRate = 48000;
    static constexpr int kChannels = 2;
    static constexpr int kBytesPerFrame = kChannels * int(sizeof(float));

    struct Start {
        quint16 generation = 0;
        QString program;
        QStringList args; // without an output; the engine adds its own
        QAudioDevice device;
        qint64 baseMs = 0;
        qint64 durationHintMs = 0;
        bool fadeIn = false;
        bool paused = false;
    };

    // Creates the engine on a new audio thread. Destroy with shutdown(),
    // which also deletes the thread.
    static DspEngine *create();
    void shutdown();

    // Thread-safe; the next chunk written picks the new mix up.
    void setMix(const DspMix &mix);
    void setMetricsWanted(bool wanted) { m_metricsWanted.store(wanted); }

    // Queued onto the audio thread.
    void start(const Start &start);
    void stop();
    void setPaused(bool paused);

    // Frames handed to the sink by the pipeline with this generation;
    // -1 while that pipeline has not started yet (or was replaced).
    qint64 framesPlayed(quint16 generation) const;

signals:
    void durationProbed(quint16 generation, qint64 ms);
    void progressed(quint16 generation);
    // Up to 512 interleaved float frames for the visualizer, at most every 20 ms.
    void metricsSamples(quint16 generation, const QByteArray &pcm);
    // Pipeline drained (error empty) or ffmpeg failed; the engine is idle.
    // sourceUnreadable: ffmpeg ran but could not decode the input.
    void finished(quint16 generation, const QString &error, bool sourceUnreadable);
    // Sink write or device failure mid-track; the owner restarts.
    void sinkFailed(quint16 generation);

private:
    DspEngine() = default;
    void startOnThread(const Start &start);
    void stopOnThread();
    void pump();
    void pullMix();
    void publishProgress(qint64 frames);

    QThread *m_thread = nullptr;
    QProcess *m_ffmpeg = nullptr;
    // ffmpeg writes here instead of to stdout: QProcess buffers stdout without
    // a limit, which held every song decoded in full (23 MB a minute).
    QLocalServer *m_server = nullptr;
    QLocalSocket *m_decoded = nullptr;
    QAudioSink *m_sink = nullptr;
    QIODevice *m_sinkIo = nullptr;
    QTimer *m_pumpTimer = nullptr;
    QByteArray m_remainder;
    QByteArray m_chunk;
    QString m_stderrTail;
    QString m_error;
    bool m_sourceUnreadable = false;
    bool m_eof = false;
    bool m_durationProbed = false;
    quint16 m_generation = 0;
    qint64 m_baseMs = 0;
    qint64 m_durationMs = 0;
    qint64 m_frames = 0;
    bool m_fadeIn = false;
    float m_gain = 0.4f;
    qint64 m_lastProgressMs = 0;
    qint64 m_lastMetricsMs = 0;

    DspMix m_mix;
    std::array<PeakingBiquad, DspMix::kBandCount> m_eq{};

    mutable QMutex m_mixMutex;
    DspMix m_pendingMix;
    std::atomic<bool> m_mixDirty{false};
    std::atomic<bool> m_metricsWanted{false};
    // generation in the top 16 bits, frames played in the low 48.
    std::atomic<quint64> m_progress{0};
};

} // namespace moodify
