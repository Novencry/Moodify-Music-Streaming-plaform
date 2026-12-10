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

DspMix makeDspMix(bool eqEnabled, bool systemEq, bool bitPerfect, double preampDb,
                  const std::array<double, DspMix::kBandCount> &gainsDb, float volumePercent,
                  bool crossfade, int crossfadeMs)
{
    DspMix mix;
    mix.gain = bitPerfect ? 1.0f : volumePercent / 100.0f;
    // The mix must honor the EQ power toggle even when the DSP pipeline
    // is running for other reasons (loudnorm, pitch, spatial): without
    // the eqEnabled check, turning EQ off changed nothing audible.
    mix.applyEq = !systemEq && eqEnabled;
    mix.preampGain = (systemEq || !eqEnabled) ? 1.0 : std::pow(10.0, preampDb / 20.0);
    mix.crossfade = crossfade;
    mix.crossfadeMs = crossfadeMs;
    for (int i = 0; i < DspMix::kBandCount; ++i)
        mix.eq[i].configurePeaking(kBandFreqs[i], kDspSampleRate, 1.41, gainsDb[i]);
    return mix;
}

void Player::pushDspMix() {
    m_engine->setMix(makeDspMix(m_eqEnabled, m_systemEq, m_bitPerfect, m_preampDb, m_eqGainsDb,
                                m_volumePercent, m_crossfadeEnabled, m_crossfadeDurationMs));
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

void Player::startDspPipeline(const QString &path, qint64 startMs, bool paused) {
    stopDspPipeline();
    m_usingDsp = true;
    m_dspRunning = true;
    m_dspBaseMs = startMs;
    // Seeded per track from metadata; ffmpeg's probed duration overrides it.
    m_dspDurationMs = m_track.durationSec > 0 ? qint64(m_track.durationSec) * 1000LL : 0;
    if (m_dspDurationMs > 0)
        emit durationChanged(m_dspDurationMs);
    m_dspGeneration = m_dspGeneration == 0xFFFF ? 1 : quint16(m_dspGeneration + 1);

    QStringList args;
    args << QStringLiteral("-nostdin") << QStringLiteral("-hide_banner") << QStringLiteral("-loglevel") << QStringLiteral("info");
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

    DspEngine::Start start;
    start.generation = m_dspGeneration;
    start.program = ffmpegExecutable();
    start.args = args;
    start.device = QMediaDevices::defaultAudioOutput();
    start.baseMs = startMs;
    start.durationHintMs = m_dspDurationMs;
    // DSP crossfade is sequential: a fresh track fades in; restarts for
    // seek/EQ changes must not.
    start.fadeIn = m_crossfadeEnabled && startMs <= 0;
    start.paused = paused;
    m_sinkDeviceId = start.device.isNull() ? QByteArray() : start.device.id();
    m_engine->start(start);

    m_dspState = paused ? QMediaPlayer::PausedState : QMediaPlayer::PlayingState;
    emit stateChanged(m_dspState);
    emit positionChanged(m_dspBaseMs);
}

void Player::stopDspPipeline() {
    if (m_dspRunning) {
        m_engine->stop();
        m_dspRunning = false;
        m_sinkDeviceId.clear();
    }
    if (m_usingDsp && m_dspState != QMediaPlayer::StoppedState) {
        m_dspState = QMediaPlayer::StoppedState;
        emit stateChanged(m_dspState);
    }
}



} // namespace moodify