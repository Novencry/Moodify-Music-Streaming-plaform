#include "Player.h"
#include "Player_p.h"

#include <QAudioBuffer>
#include <QDateTime>
#include <QUrl>
#include <QVideoSink>

#include <algorithm>
#include <cmath>
#include <vector>

namespace moodify {

using namespace detail;
void Player::watchdogTick()
{
    // Re-assert the power-throttling opt-out while playing. A one-time
    // opt-out is not always sticky in real sessions: Windows can
    // re-apply EcoQoS when the process transitions to the background
    // mid-track (minimize/restore/focus churn), which freezes the
    // audio position and starves this very timer. Re-asserting every
    // second keeps playback threads and timers at full speed.
    if (m_powerExemptPlaying || m_powerExemptRequested)
        updatePowerThrottlingExemption(true);

    if (m_currentPath.isEmpty() || state() != QMediaPlayer::PlayingState) {
        m_stallTicks = 0;
        m_stallRestarts = 0;
        m_endTicks = 0;
        m_endTickPosMs = -1;
        m_lastWatchPosMs = -1;
        m_watchRestartPosMs = -1;
        return;
    }

    const qint64 pos = position();
    const qint64 dur = duration();

    // Near the natural end the position legitimately stops advancing
    // while EndOfMedia is imminent — but only briefly. The hidden-window
    // FFmpeg backend can wedge exactly there (position pinned at the
    // duration, EndOfMedia never emitted), which previously waited
    // forever: music stopped at every loop/autoplay transition. Give
    // EndOfMedia a bounded grace (4 ticks; it normally arrives within
    // one), then synthesize the track end — the controller's handler
    // advances, wraps Repeat-All, or replays for Repeat-One.
    if (dur > 0 && pos >= dur - 3000) {
        if (pos == m_endTickPosMs)
            ++m_endTicks;
        else {
            m_endTicks = 0;
            m_endTickPosMs = pos;
        }
        if (m_endTicks >= 4) {
            qWarning() << "No EndOfMedia at" << pos << "ms (duration" << dur
                       << ") - synthesizing track end";
            m_endTicks = 0;
            m_endTickPosMs = -1;
            m_stallTicks = 0;
            m_lastWatchPosMs = pos;
            emit mediaStatusChanged(QMediaPlayer::EndOfMedia);
            return;
        }
        m_stallTicks = 0;
        m_lastWatchPosMs = pos;
        return;
    }

    // Progressed meaningfully past a restart point: clear the counters.
    if (m_watchRestartPosMs >= 0 && pos > m_watchRestartPosMs + 1000) {
        m_stallRestarts = 0;
        m_watchRestartPosMs = -1;
    }

    if (pos == m_lastWatchPosMs) {
        // Longer grace at position 0 (initial buffering of a source).
        const int threshold = pos > 0 ? 6 : 15;
        ++m_stallTicks;
        if (m_stallTicks == 3)
            qWarning() << "Playback position frozen at" << pos
                       << "ms while Playing (stall tick 3/" << threshold << ")";
        if (m_stallTicks >= threshold) {
            m_stallTicks = 0;
            const bool sameSpot = m_watchRestartPosMs >= 0
                                  && qAbs(pos - m_watchRestartPosMs) <= 1000;
            if (sameSpot && ++m_stallRestarts >= 3) {
                qWarning() << "Playback wedged at" << pos
                           << "ms after repeated restarts - skipping track";
                m_stallRestarts = 0;
                m_watchRestartPosMs = -1;
                m_lastWatchPosMs = -1;
                emit mediaStatusChanged(QMediaPlayer::EndOfMedia);
                return;
            }
            qWarning() << "Playback stalled at" << pos << "ms - restarting";
            m_watchRestartPosMs = pos;
            m_lastWatchPosMs = -1;
            restartPlaybackAt(pos);
        }
    } else {
        m_stallTicks = 0;
        m_endTicks = 0;
        m_endTickPosMs = -1;
        m_lastWatchPosMs = pos;
    }
}

void Player::restartPlaybackAt(qint64 posMs)
{
    if (m_currentPath.isEmpty())
        return;
    if (m_usingDsp) {
        startDspPipeline(m_currentPath, posMs);
        return;
    }

    const QString path = m_currentPath;
    stopDspPipeline();
    m_usingDsp = false;
    m_player->stop();
    if (m_videoMode && m_videoSink)
        m_player->setVideoOutput(m_videoSink);
    else if (!m_videoMode)
        m_player->setVideoOutput(static_cast<QVideoSink *>(nullptr));

    const QUrl url = (path.startsWith(QStringLiteral("http://"), Qt::CaseInsensitive) ||
                      path.startsWith(QStringLiteral("https://"), Qt::CaseInsensitive) ||
                      path.startsWith(QStringLiteral("file://"), Qt::CaseInsensitive))
                         ? QUrl(path)
                         : QUrl::fromLocalFile(path);
    m_player->setSource(url);
    m_player->setPosition(qMax<qint64>(0, posMs));
    m_player->play();
}

void Player::onAudioBufferReceived(const QAudioBuffer &buffer) {
    if (m_usingDsp || !m_spectrumVisible || !buffer.isValid() || buffer.frameCount() <= 0)
        return;

    const QAudioFormat fmt = buffer.format();
    const int ch = qMax(1, fmt.channelCount());
    const int frames = buffer.frameCount();
    const int sr = fmt.sampleRate() > 0 ? fmt.sampleRate() : 48000;

    const int takeFrames = qMin(frames, 1024);
    std::vector<float> monoOrStereo(size_t(takeFrames) * size_t(ch), 0.0f);

    switch (fmt.sampleFormat()) {
    case QAudioFormat::Float: {
        const float *src = buffer.constData<float>();
        std::copy(src, src + takeFrames * ch, monoOrStereo.begin());
        break;
    }
    case QAudioFormat::Int16: {
        const qint16 *src = buffer.constData<qint16>();
        for (int i = 0; i < takeFrames * ch; ++i)
            monoOrStereo[i] = src[i] / 32768.0f;
        break;
    }
    case QAudioFormat::Int32: {
        const qint32 *src = buffer.constData<qint32>();
        for (int i = 0; i < takeFrames * ch; ++i)
            monoOrStereo[i] = static_cast<float>(src[i] / 2147483648.0);
        break;
    }
    case QAudioFormat::UInt8: {
        const quint8 *src = buffer.constData<quint8>();
        for (int i = 0; i < takeFrames * ch; ++i)
            monoOrStereo[i] = (int(src[i]) - 128) / 128.0f;
        break;
    }
    default:
        return;
    }

    processFftAndBeat(monoOrStereo.data(), takeFrames, ch, sr);
}

void Player::processFftAndBeat(const float *interleaved, int frameCount, int channels,
                               int sampleRate) {
    if (!m_spectrumVisible || !interleaved || frameCount <= 0 || channels <= 0)
        return;

    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    if (now - m_lastMetricsEmitMs < 20)
        return;
    m_lastMetricsEmitMs = now;

    const int n = qMin(frameCount, 512);
    double sumSq = 0.0;
    double bassSq = 0.0;


    const double rc = 1.0 / (2.0 * kPi * 150.0);
    const double dt = 1.0 / qMax(8000, sampleRate);
    const double alpha = dt / (rc + dt);

    double mono[512];
    for (int i = 0; i < n; ++i) {
        double s = 0.0;
        for (int c = 0; c < channels; ++c)
            s += interleaved[i * channels + c];
        s /= channels;
        mono[i] = s;
        sumSq += s * s;

        m_bassLp1 += alpha * (s - m_bassLp1);
        m_bassLp2 += alpha * (m_bassLp1 - m_bassLp2);
        bassSq += m_bassLp2 * m_bassLp2;
    }

    const double rms = std::sqrt(sumSq / n);
    const double bassRms = std::sqrt(bassSq / n);

    m_bassAvg = m_bassAvg * 0.94 + bassRms * 0.06;
    const double ratio = m_bassAvg > 1e-4 ? (bassRms / m_bassAvg) : 1.0;
    const double rawBeat = std::clamp((ratio - 1.04) * 1.9 + bassRms * 2.2, 0.0, 1.0);
    const double rawEnergy = std::clamp(rms * 3.1, 0.0, 1.0);

    m_smoothEnergy = m_smoothEnergy * 0.65 + rawEnergy * 0.35;
    if (rawBeat > m_smoothBeat)
        m_smoothBeat = m_smoothBeat * 0.35 + rawBeat * 0.65;
    else
        m_smoothBeat = m_smoothBeat * 0.86 + rawBeat * 0.14;


    // Goertzel coefficients depend only on (sampleRate, n): cache them
    // instead of 10 cos() calls per metrics tick.
    if (m_goertzelSampleRate != sampleRate || m_goertzelN != n) {
        for (int b = 0; b < kBandCount; ++b) {
            const double targetFreq = qMin<double>(kBandFreqs[b], sampleRate * 0.45);
            const double k = (n * targetFreq) / sampleRate;
            const double w = 2.0 * kPi * k / n;
            m_goertzelCoeffs[b] = 2.0 * std::cos(w);
        }
        m_goertzelSampleRate = sampleRate;
        m_goertzelN = n;
    }

    for (int b = 0; b < kBandCount; ++b) {
        const double coeff = m_goertzelCoeffs[b];
        double q1 = 0.0;
        double q2 = 0.0;
        for (int i = 0; i < n; ++i) {
            const double q0 = coeff * q1 - q2 + mono[i];
            q2 = q1;
            q1 = q0;
        }
        const double mag = std::sqrt(q1 * q1 + q2 * q2 - q1 * q2 * coeff) / (n * 0.5);
        const double scaled = std::clamp(std::sqrt(mag * 4.5), 0.0, 1.0);
        m_smoothBands[b] = m_smoothBands[b] * 0.55 + scaled * 0.45;
    }

    emit audioMetrics(m_smoothEnergy, m_smoothBeat, m_smoothBands);
}

} // namespace moodify