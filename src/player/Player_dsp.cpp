#include "Player.h"
#include "Player_p.h"

#include <QAudioFormat>
#include <QAudioSink>
#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QFileInfo>
#include <QIODevice>
#include <QMediaDevices>
#include <QProcess>
#include <QRegularExpression>
#include <QSettings>
#include <QStandardPaths>
#include <QTimer>
#include <QUrl>

#include <algorithm>
#include <cmath>
#include <vector>

namespace moodify {

using namespace detail;
bool Player::shouldUseDspPipeline() const {
    if (m_videoMode)
        return false;
    if (m_bitPerfect)
        return false;
    if (ffmpegExecutable().isEmpty())
        return false;
    if (m_ebuR128)
        return true;
    if (m_pitchSemitones != 0.0)
        return true;
    if (m_spatialAudio)
        return true;
    if (!m_eqEnabled || m_systemEq)
        return false;
    if (std::abs(m_preampDb) >= 0.05)
        return true;
    for (double g : m_eqGainsDb) {
        if (std::abs(g) >= 0.05)
            return true;
    }
    return false;
}

void Player::updateEqCoefficients() {
    for (int i = 0; i < kBandCount; ++i)
        m_biquads[i].configurePeaking(kBandFreqs[i], kDspSampleRate, 1.41, m_eqGainsDb[i]);
}

void Player::saveAudioSettings()
{
    QSettings settings;
    settings.setValue(QStringLiteral("eq/enabled"), m_eqEnabled);
    settings.setValue(QStringLiteral("eq/preamp"), m_preampDb);
    for (int i = 0; i < kBandCount; ++i)
        settings.setValue(QStringLiteral("eq/band%1").arg(i), m_eqGainsDb[i]);
    settings.setValue(QStringLiteral("audio/ebuR128"), m_ebuR128);
    settings.setValue(QStringLiteral("audio/bitPerfect"), m_bitPerfect);
    settings.setValue(QStringLiteral("audio/systemEq"), m_systemEq);
    settings.setValue(QStringLiteral("audio/spatialAudio"), m_spatialAudio);
    settings.setValue(QStringLiteral("audio/pitchSemitones"), m_pitchSemitones);
    settings.setValue(QStringLiteral("audio/loudnessTarget"), m_loudnessTarget);
}

void Player::scheduleDspRestart()
{
    if (m_dspRestartTimer)
        m_dspRestartTimer->start();
}

void Player::startDspPipeline(const QString &path, qint64 startMs) {
    stopDspPipeline();
    m_usingDsp = true;
    // A fresh track (startMs == 0) fades in over the crossfade window
    // in pumpDsp(); pipeline restarts for seek/EQ changes must not.
    m_dspFadeInActive = m_crossfadeEnabled && startMs <= 0;
    m_dspBaseMs = startMs;
    m_dspSamplesPlayed = 0;
    m_ffmpegEof = false;
    // Reset per track: without this the first track's duration stuck
    // for every later DSP track (progress/bar and remaining time all
    // reported e.g. 173s regardless of the actual song length).
    m_dspDurationMs = 0;
    m_dspDurationProbed = false;
    m_pcmRemainder.clear();
    for (Biquad &b : m_biquads)
        b.resetState();

    if (m_dspDurationMs <= 0 && m_track.durationSec > 0)
        m_dspDurationMs = qint64(m_track.durationSec) * 1000LL;
    if (m_dspDurationMs > 0)
        emit durationChanged(m_dspDurationMs);
    else
        probeDurationAsync(path);

    QAudioFormat fmt;
    fmt.setSampleRate(kDspSampleRate);
    fmt.setChannelCount(kDspChannels);
    fmt.setSampleFormat(QAudioFormat::Float);

    {
        const QAudioDevice device = QMediaDevices::defaultAudioOutput();
        m_audioSink = device.isNull() ? new QAudioSink(fmt, this)
                                      : new QAudioSink(device, fmt, this);
        m_sinkDeviceId = device.isNull() ? QByteArray() : device.id();
    }
    // 250ms of buffer. A deeper buffer tolerates longer UI-thread
    // stalls (the pump runs on the UI thread), but the pump keeps the
    // sink full and queued samples carry the gain baked in at write
    // time (see pumpDsp), so buffer depth == volume/mute response
    // delay. 250ms keeps slider/mute changes feeling immediate while
    // still riding out brief hitches (device enumeration, artwork).
    m_audioSink->setBufferSize(kDspSampleRate / 4 * kBytesPerFrame);
    // Volume is applied per-sample in pumpDsp(); the sink stays at unity.
    m_audioSink->setVolume(1.0f);
    m_dspGain = m_bitPerfect ? 1.0f : m_volumePercent / 100.0f;
    m_sinkIo = m_audioSink->start();
    // Recover from audio-device loss mid-track (e.g. HDMI monitor
    // powering down): restart the pipeline at the current position
    // instead of pumping into a dead sink forever.
    connect(m_audioSink, &QAudioSink::stateChanged, this,
            [this](QAudio::State sinkState) {
                if (m_usingDsp && sinkState == QAudio::IdleState && m_audioSink
                    && m_audioSink->error() != QAudio::NoError
                    && m_dspState == QMediaPlayer::PlayingState
                    && !m_currentPath.isEmpty()) {
                    qWarning() << "Audio sink error, restarting DSP pipeline at"
                               << position() << "ms";
                    startDspPipeline(m_currentPath, position());
                }
            });

    m_ffmpeg = new QProcess(this);
    connect(m_ffmpeg, &QProcess::readyReadStandardError, this, [this]() {
        // The probed file duration is authoritative and overrides the
        // metadata estimate seeded above (which may describe a
        // different release of the song).
        if (!m_ffmpeg || m_dspDurationProbed)
            return;
        const QString err = QString::fromUtf8(m_ffmpeg->readAllStandardError());
        static const QRegularExpression durRe(
            QStringLiteral(R"(Duration:\s*(\d+):(\d+):(\d+(?:\.\d+)?))"));
        const QRegularExpressionMatch m = durRe.match(err);
        if (m.hasMatch()) {
            const qint64 hrs = m.captured(1).toLongLong();
            const qint64 mins = m.captured(2).toLongLong();
            const double secs = m.captured(3).toDouble();
            m_dspDurationMs = (hrs * 3600 + mins * 60) * 1000LL + qRound64(secs * 1000.0);
            m_dspDurationProbed = true;
            emit durationChanged(m_dspDurationMs);
        }
    });
    connect(m_ffmpeg, &QProcess::finished, this, [this](int, QProcess::ExitStatus) {
        m_ffmpegEof = true;
    });

    QStringList args;
    args << QStringLiteral("-hide_banner") << QStringLiteral("-loglevel") << QStringLiteral("info");
    if (startMs > 0)
        args << QStringLiteral("-ss") << QString::number(startMs / 1000.0, 'f', 3);
    args << QStringLiteral("-i") << path << QStringLiteral("-vn");
    QStringList filters;
    if (m_pitchSemitones != 0.0) {
        const double factor = std::pow(2.0, m_pitchSemitones / 12.0);
        filters << QStringLiteral("asetrate=%1,aresample=%2,atempo=%3")
                       .arg(kDspSampleRate * factor, 0, 'f', 6)
                       .arg(kDspSampleRate)
                       .arg(1.0 / factor, 0, 'f', 6);
    }
    if (m_spatialAudio)
        filters << QStringLiteral("extrastereo=m=1.5");
    if (m_ebuR128)
        filters << QStringLiteral("loudnorm=I=%1:TP=-1.5:LRA=11").arg(m_loudnessTarget, 0, 'f', 1);
    if (!filters.isEmpty())
        args << QStringLiteral("-af") << filters.join(QStringLiteral(","));
    args << QStringLiteral("-f")
         << QStringLiteral("f32le") << QStringLiteral("-ac") << QString::number(kDspChannels)
         << QStringLiteral("-ar") << QString::number(kDspSampleRate) << QStringLiteral("pipe:1");

    m_ffmpeg->start(ffmpegExecutable(), args);
    // The decode child must not be EcoQoS-throttled either: spawned from
    // a background (tray/unfocused) Moodify it would crawl, starving
    // pumpDsp() and freezing the track-end transition.
    disablePowerThrottlingForProcess(m_ffmpeg->processId());
    m_dspState = QMediaPlayer::PlayingState;
    emit stateChanged(m_dspState);
    emit positionChanged(m_dspBaseMs);
    m_pumpTimer->start();
}

void Player::stopDspPipeline() {
    if (m_pumpTimer)
        m_pumpTimer->stop();

    if (m_ffmpeg) {
        m_ffmpeg->disconnect(this);
        if (m_ffmpeg->state() != QProcess::NotRunning) {
            // No waitForFinished: this runs on the UI thread on every DSP
            // seek/track change, and blocking here froze scrubbing for up
            // to 400 ms. kill() (TerminateProcess) ends the child
            // promptly; deleteLater reaps the QProcess object off the
            // caller's stack, and startDspPipeline always creates a
            // fresh QProcess, so a still-exiting child is unreachable.
            m_ffmpeg->kill();
        }
        m_ffmpeg->deleteLater();
        m_ffmpeg = nullptr;
    }

    if (m_audioSink) {
        m_audioSink->stop();
        m_audioSink->deleteLater();
        m_audioSink = nullptr;
        m_sinkDeviceId.clear();
    }
    m_sinkIo = nullptr;
    m_pcmRemainder.clear();

    if (m_usingDsp && m_dspState != QMediaPlayer::StoppedState) {
        m_dspState = QMediaPlayer::StoppedState;
        emit stateChanged(m_dspState);
    }
}

void Player::probeDurationAsync(const QString &path) {
    Q_UNUSED(path);

}

void Player::pumpDsp() {
    if (!m_usingDsp || !m_audioSink || !m_sinkIo)
        return;

    const qsizetype freeBytes = m_audioSink->bytesFree();
    if (freeBytes >= kBytesPerFrame) {
        const qsizetype alignedFree = (freeBytes / kBytesPerFrame) * kBytesPerFrame;
        // Reused scratch buffer (member) instead of a fresh QByteArray
        // allocation per 12 ms pump tick.
        QByteArray &chunk = m_pcmChunk;
        chunk.clear();

        if (!m_pcmRemainder.isEmpty()) {
            const qsizetype take = qMin<qsizetype>(m_pcmRemainder.size(), alignedFree);
            chunk = m_pcmRemainder.left(take);
            m_pcmRemainder.remove(0, take);
        }

        if (m_ffmpeg && chunk.size() < alignedFree) {
            const qsizetype need = alignedFree - chunk.size();
            const QByteArray fresh = m_ffmpeg->read(need);
            if (!fresh.isEmpty())
                chunk.append(fresh);
        }

        const qsizetype usable = (chunk.size() / kBytesPerFrame) * kBytesPerFrame;
        if (usable < chunk.size()) {
            m_pcmRemainder.prepend(chunk.mid(usable));
            chunk.truncate(usable);
        }

        if (!chunk.isEmpty()) {
            const int frames = int(chunk.size() / kBytesPerFrame);
            float *samples = reinterpret_cast<float *>(chunk.data());
            // Bake volume into the samples here rather than via
            // QAudioSink::setVolume: already-queued samples would keep
            // the old gain until the sink buffer drains (up to a buffer
            // of delay). Smooth toward the target over a few chunks so
            // fast slider drags don't produce zipper noise.
            const float gainTarget = m_bitPerfect ? 1.0f : m_volumePercent / 100.0f;
            m_dspGain += (gainTarget - m_dspGain) * 0.5f;
            if (!m_preampGainValid || m_cachedPreampGainDb != m_preampDb) {
                m_cachedPreampGain = std::pow(10.0, m_preampDb / 20.0);
                m_cachedPreampGainDb = m_preampDb;
                m_preampGainValid = true;
            }
            double preampGain = (m_systemEq ? 1.0 : m_cachedPreampGain) * m_dspGain;
            if (m_crossfadeEnabled && m_crossfadeDurationMs > 0) {
                // Sequential DSP crossfade: ramp the head of a fresh
                // track in, and the tail of the outgoing track out,
                // over the crossfade window (per chunk — smooth
                // enough at the 12 ms pump cadence).
                double fadeMul = 1.0;
                const qint64 playedMs = (m_dspSamplesPlayed * 1000LL) / kDspSampleRate;
                if (m_dspFadeInActive && playedMs < m_crossfadeDurationMs)
                    fadeMul = qMin(fadeMul, double(playedMs) / double(m_crossfadeDurationMs));
                const qint64 durMs = m_dspDurationMs > 0
                    ? m_dspDurationMs
                    : qint64(m_track.durationSec) * 1000LL;
                if (durMs > m_crossfadeDurationMs) {
                    const qint64 remainMs = durMs - (m_dspBaseMs + playedMs);
                    if (remainMs >= 0 && remainMs < m_crossfadeDurationMs)
                        fadeMul = qMin(fadeMul, double(remainMs) / double(m_crossfadeDurationMs));
                }
                preampGain *= fadeMul;
            }

            for (int f = 0; f < frames; ++f) {
                float l = static_cast<float>(samples[f * 2] * preampGain);
                float r = static_cast<float>(samples[f * 2 + 1] * preampGain);
                if (!m_systemEq) {
                    for (int b = 0; b < kBandCount; ++b) {
                        l = m_biquads[b].processLeft(l);
                        r = m_biquads[b].processRight(r);
                    }
                }
                samples[f * 2] = std::clamp(l, -1.0f, 1.0f);
                samples[f * 2 + 1] = std::clamp(r, -1.0f, 1.0f);
            }

            if (m_sinkIo->write(chunk) < 0) {
                qWarning() << "Audio sink write failed, restarting DSP pipeline";
                startDspPipeline(m_currentPath, position());
                return;
            }
            m_dspSamplesPlayed += frames;
            processFftAndBeat(samples, frames, kDspChannels, kDspSampleRate);
            // Throttle UI-facing position to 10 Hz: the pump runs every
            // 12 ms, and fanning positionChanged out to every listener
            // at ~83 Hz (in DSP mode) was pure churn — the widgets'
            // smoothTick interpolation already fills the gaps.
            const qint64 nowMs = QDateTime::currentMSecsSinceEpoch();
            if (nowMs - m_lastDspPositionEmitMs >= 100) {
                m_lastDspPositionEmitMs = nowMs;
                emit positionChanged(position());
            }
        }
    }

    if (m_ffmpegEof && m_pcmRemainder.isEmpty() && (!m_ffmpeg || m_ffmpeg->bytesAvailable() == 0)) {
        if (m_audioSink->bytesFree() >= m_audioSink->bufferSize() - kBytesPerFrame * 8) {
            stopDspPipeline();
            m_usingDsp = false;
            emit mediaStatusChanged(QMediaPlayer::EndOfMedia);
        }
    }
}

} // namespace moodify