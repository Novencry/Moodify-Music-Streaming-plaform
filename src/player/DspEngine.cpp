#include "DspEngine.h"

#include "Player.h"

#include <QAudioFormat>
#include <QAudioSink>
#include <QDateTime>
#include <QIODevice>
#include <QLocalServer>
#include <QLocalSocket>
#include <QMutexLocker>
#include <QProcess>
#include <QRegularExpression>
#include <QThread>
#include <QTimer>
#include <QUuid>

#include <algorithm>
#include <cmath>

namespace moodify {
namespace {

constexpr double kPi = 3.14159265358979323846;
constexpr qint64 kDecodedAhead = DspEngine::kSampleRate * DspEngine::kBytesPerFrame; // 1 s
constexpr quint64 kFramesMask = (quint64(1) << 48) - 1;

quint64 packProgress(quint16 generation, qint64 frames)
{
    return (quint64(generation) << 48) | (quint64(frames) & kFramesMask);
}

} // namespace

void PeakingBiquad::configurePeaking(double freq, double sampleRate, double q, double gainDb)
{
    if (std::abs(gainDb) < 0.05) {
        b0 = 1.0;
        b1 = b2 = a1 = a2 = 0.0;
        return;
    }
    const double a = std::pow(10.0, gainDb / 40.0);
    const double w0 = 2.0 * kPi * freq / sampleRate;
    const double cosW = std::cos(w0);
    const double alpha = std::sin(w0) / (2.0 * q);
    const double a0 = 1.0 + alpha / a;

    b0 = (1.0 + alpha * a) / a0;
    b1 = (-2.0 * cosW) / a0;
    b2 = (1.0 - alpha * a) / a0;
    a1 = (-2.0 * cosW) / a0;
    a2 = (1.0 - alpha / a) / a0;
}

void PeakingBiquad::copyCoefficients(const PeakingBiquad &other)
{
    b0 = other.b0;
    b1 = other.b1;
    b2 = other.b2;
    a1 = other.a1;
    a2 = other.a2;
}

DspEngine *DspEngine::create()
{
    auto *engine = new DspEngine;
    engine->m_thread = new QThread;
    engine->m_thread->setObjectName(QStringLiteral("MoodifyAudio"));
    engine->moveToThread(engine->m_thread);
    engine->m_thread->start(QThread::TimeCriticalPriority);
    return engine;
}

void DspEngine::shutdown()
{
    QThread *thread = m_thread;
    // Destroy on the audio thread itself, not the caller's: `this` lives
    // there, and deleting it from the GUI thread made ~QObject try to
    // stop the pump timer (and other thread-owned children) from the
    // wrong thread ("QObject::killTimer: Timers cannot be stopped from
    // another thread" on every quit, diagnostics #11/#12).
    const bool stopped = QMetaObject::invokeMethod(
        this, [this] { stopOnThread(); delete this; }, Qt::BlockingQueuedConnection);
    if (!stopped) // thread already gone: affinity no longer matters
        delete this;
    thread->quit();
    thread->wait();
    delete thread;
}

void DspEngine::setMix(const DspMix &mix)
{
    QMutexLocker lock(&m_mixMutex);
    m_pendingMix = mix;
    m_mixDirty.store(true);
}

void DspEngine::start(const Start &start)
{
    QMetaObject::invokeMethod(this, [this, start] { startOnThread(start); }, Qt::QueuedConnection);
}

void DspEngine::stop()
{
    QMetaObject::invokeMethod(this, [this] { stopOnThread(); }, Qt::QueuedConnection);
}

void DspEngine::setPaused(bool paused)
{
    QMetaObject::invokeMethod(this, [this, paused] {
        if (!m_sink)
            return;
        if (paused) {
            m_sink->suspend();
            m_pumpTimer->stop();
        } else {
            m_sink->resume();
            m_pumpTimer->start();
        }
    }, Qt::QueuedConnection);
}

qint64 DspEngine::framesPlayed(quint16 generation) const
{
    const quint64 packed = m_progress.load();
    if (quint16(packed >> 48) != generation)
        return -1;
    return qint64(packed & kFramesMask);
}

void DspEngine::pullMix()
{
    if (!m_mixDirty.exchange(false))
        return;
    QMutexLocker lock(&m_mixMutex);
    m_mix = m_pendingMix;
    for (int b = 0; b < DspMix::kBandCount; ++b)
        m_eq[b].copyCoefficients(m_mix.eq[b]);
}

void DspEngine::startOnThread(const Start &start)
{
    stopOnThread();
    if (!m_pumpTimer) {
        m_pumpTimer = new QTimer(this);
        m_pumpTimer->setTimerType(Qt::PreciseTimer);
        m_pumpTimer->setInterval(12);
        connect(m_pumpTimer, &QTimer::timeout, this, &DspEngine::pump);
    }

    m_generation = start.generation;
    m_baseMs = start.baseMs;
    m_durationMs = start.durationHintMs;
    m_durationProbed = false;
    m_fadeIn = start.fadeIn;
    m_frames = 0;
    m_eof = false;
    m_error.clear();
    m_sourceUnreadable = false;
    m_stderrTail.clear();
    m_remainder.clear();
    m_mixDirty.store(true);
    pullMix();
    for (PeakingBiquad &band : m_eq)
        band.resetState();
    m_gain = m_mix.gain;
    m_progress.store(packProgress(m_generation, 0));

    QAudioFormat format;
    format.setSampleRate(kSampleRate);
    format.setChannelCount(kChannels);
    format.setSampleFormat(QAudioFormat::Float);
    m_sink = start.device.isNull() ? new QAudioSink(format, this)
                                   : new QAudioSink(start.device, format, this);
    // 250 ms of sink buffer: queued samples carry the gain baked in at write
    // time, so buffer depth is the volume/mute response delay.
    m_sink->setBufferSize(kSampleRate / 4 * kBytesPerFrame);
    m_sink->setVolume(1.0f);
    m_sinkIo = m_sink->start();
    const quint16 generation = m_generation;
    connect(m_sink, &QAudioSink::stateChanged, this, [this, generation](QAudio::State state) {
        if (state == QAudio::IdleState && m_sink && m_sink->error() != QAudio::NoError
            && m_sink->error() != QAudio::UnderrunError && !m_eof)
            emit sinkFailed(generation);
    });

    m_ffmpeg = new QProcess(this);
    connect(m_ffmpeg, &QProcess::readyReadStandardError, this, [this, generation] {
        if (!m_ffmpeg)
            return;
        const QString err = QString::fromUtf8(m_ffmpeg->readAllStandardError());
        m_stderrTail = (m_stderrTail + err).right(400);
        if (m_durationProbed)
            return;
        static const QRegularExpression durRe(
            QStringLiteral(R"(Duration:\s*(\d+):(\d+):(\d+(?:\.\d+)?))"));
        const QRegularExpressionMatch m = durRe.match(err);
        if (m.hasMatch()) {
            m_durationMs = (m.captured(1).toLongLong() * 3600 + m.captured(2).toLongLong() * 60)
                               * 1000LL
                           + qRound64(m.captured(3).toDouble() * 1000.0);
            m_durationProbed = true;
            emit durationProbed(generation, m_durationMs);
        }
    });
    m_server = new QLocalServer(this);
    m_server->setSocketOptions(QLocalServer::UserAccessOption);
    connect(m_server, &QLocalServer::newConnection, this, [this] {
        if (m_decoded)
            return;
        m_decoded = m_server->nextPendingConnection();
        m_decoded->setReadBufferSize(kDecodedAhead);
        connect(m_decoded, &QLocalSocket::readyRead, this, &DspEngine::pump);
    });
    if (!m_server->listen(QStringLiteral("moodify-audio-") + QUuid::createUuid().toString(QUuid::WithoutBraces)))
        qWarning() << "Audio pipe failed:" << m_server->errorString();
    connect(m_ffmpeg, &QProcess::finished, this, [this](int code, QProcess::ExitStatus status) {
        // A short clip can be decoded before its connection was announced.
        if (!m_decoded)
            m_server->waitForNewConnection(0);
        m_eof = true;
        if (status == QProcess::NormalExit && code == 0)
            return;
        const QString detail =
            (m_stderrTail + QString::fromUtf8(m_ffmpeg->readAllStandardError())).trimmed().right(300);
        m_error = detail.isEmpty() ? tr("Playback failed: ffmpeg exited with code %1").arg(code)
                                   : tr("Playback failed: %1").arg(detail);
        m_sourceUnreadable = status == QProcess::NormalExit;
    });
    connect(m_ffmpeg, &QProcess::errorOccurred, this, [this](QProcess::ProcessError error) {
        if (error != QProcess::FailedToStart)
            return;
        m_eof = true;
        m_error = tr("Could not start ffmpeg: %1").arg(m_ffmpeg->errorString());
    });
#ifdef Q_OS_WIN
    const QString output = m_server->fullServerName();
#else
    const QString output = QStringLiteral("unix:") + m_server->fullServerName();
#endif
    m_ffmpeg->start(start.program, start.args + QStringList{QStringLiteral("-y"), output});
    // Spawned from a background Moodify the decode child would be
    // EcoQoS-throttled and starve the pump.
    disablePowerThrottlingForProcess(m_ffmpeg->processId());

    if (start.paused)
        m_sink->suspend();
    else
        m_pumpTimer->start();
}

void DspEngine::stopOnThread()
{
    if (m_pumpTimer)
        m_pumpTimer->stop();
    if (m_ffmpeg) {
        // kill() without waitForFinished: a still-running QProcess blocks in
        // its destructor, so it is deleted once it reports finished().
        QProcess *dying = m_ffmpeg;
        m_ffmpeg = nullptr;
        dying->disconnect(this);
        if (dying->state() == QProcess::NotRunning) {
            dying->deleteLater();
        } else {
            connect(dying, &QProcess::finished, dying, &QObject::deleteLater);
            dying->kill();
        }
    }
    if (m_decoded) {
        m_decoded->disconnect(this);
        m_decoded->abort();
        m_decoded->deleteLater();
        m_decoded = nullptr;
    }
    if (m_server) {
        m_server->disconnect(this);
        m_server->close();
        m_server->deleteLater();
        m_server = nullptr;
    }
    if (m_sink) {
        m_sink->disconnect(this);
        m_sink->stop();
        m_sink->deleteLater();
        m_sink = nullptr;
    }
    m_sinkIo = nullptr;
    m_remainder.clear();
}

void DspEngine::publishProgress(qint64 frames)
{
    m_progress.store(packProgress(m_generation, frames));
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    if (now - m_lastProgressMs >= 100) {
        m_lastProgressMs = now;
        emit progressed(m_generation);
    }
}

void DspEngine::pump()
{
    if (!m_sink || !m_sinkIo)
        return;
    pullMix();

    const qsizetype freeBytes = m_sink->bytesFree();
    if (freeBytes >= kBytesPerFrame) {
        const qsizetype alignedFree = (freeBytes / kBytesPerFrame) * kBytesPerFrame;
        QByteArray &chunk = m_chunk;
        chunk.clear();
        if (!m_remainder.isEmpty()) {
            const qsizetype take = qMin<qsizetype>(m_remainder.size(), alignedFree);
            chunk = m_remainder.left(take);
            m_remainder.remove(0, take);
        }
        if (m_decoded && chunk.size() < alignedFree) {
            const QByteArray fresh = m_decoded->read(alignedFree - chunk.size());
            if (!fresh.isEmpty())
                chunk.append(fresh);
        }
        const qsizetype usable = (chunk.size() / kBytesPerFrame) * kBytesPerFrame;
        if (usable < chunk.size()) {
            m_remainder.prepend(chunk.mid(usable));
            chunk.truncate(usable);
        }

        if (!chunk.isEmpty()) {
            const int frames = int(chunk.size() / kBytesPerFrame);
            float *samples = reinterpret_cast<float *>(chunk.data());
            // Volume is baked into the samples (the sink stays at unity) and
            // smoothed over a few chunks so slider drags don't zipper.
            m_gain += (m_mix.gain - m_gain) * 0.5f;
            double gain = m_mix.preampGain * m_gain;
            if (m_mix.crossfade && m_mix.crossfadeMs > 0) {
                double fade = 1.0;
                const qint64 playedMs = (m_frames * 1000LL) / kSampleRate;
                if (m_fadeIn && playedMs < m_mix.crossfadeMs)
                    fade = qMin(fade, double(playedMs) / double(m_mix.crossfadeMs));
                if (m_durationMs > m_mix.crossfadeMs) {
                    const qint64 remainMs = m_durationMs - (m_baseMs + playedMs);
                    if (remainMs >= 0 && remainMs < m_mix.crossfadeMs)
                        fade = qMin(fade, double(remainMs) / double(m_mix.crossfadeMs));
                }
                gain *= fade;
            }
            for (int f = 0; f < frames; ++f) {
                float l = static_cast<float>(samples[f * 2] * gain);
                float r = static_cast<float>(samples[f * 2 + 1] * gain);
                if (m_mix.applyEq) {
                    for (PeakingBiquad &band : m_eq) {
                        l = band.processLeft(l);
                        r = band.processRight(r);
                    }
                }
                samples[f * 2] = std::clamp(l, -1.0f, 1.0f);
                samples[f * 2 + 1] = std::clamp(r, -1.0f, 1.0f);
            }

            if (m_sinkIo->write(chunk) < 0) {
                qWarning() << "Audio sink write failed";
                const quint16 generation = m_generation;
                stopOnThread();
                emit sinkFailed(generation);
                return;
            }
            m_frames += frames;
            publishProgress(m_frames);

            if (m_metricsWanted.load()) {
                const qint64 now = QDateTime::currentMSecsSinceEpoch();
                if (now - m_lastMetricsMs >= 20) {
                    m_lastMetricsMs = now;
                    emit metricsSamples(m_generation,
                                        chunk.left(qMin(frames, 512) * kBytesPerFrame));
                }
            }
        }
    }

    if (m_eof && m_remainder.isEmpty() && (!m_decoded
            || (m_decoded->state() == QLocalSocket::UnconnectedState
                && m_decoded->bytesAvailable() == 0))
        && m_sink->bytesFree() >= m_sink->bufferSize() - kBytesPerFrame * 8) {
        const quint16 generation = m_generation;
        const QString error = m_error;
        const bool sourceUnreadable = m_sourceUnreadable;
        stopOnThread();
        emit finished(generation, error, sourceUnreadable);
    }
}

} // namespace moodify
