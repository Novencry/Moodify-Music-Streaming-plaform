#include "Player.h"
#include "Player_p.h"

#include <QAudioBuffer>
#include <QAudioBufferOutput>
#include <QAudioFormat>
#include <QAudioOutput>
#include <QVideoSink>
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

#ifdef Q_OS_WIN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#endif

namespace moodify {

using namespace detail;

namespace {

#ifdef Q_OS_WIN
// Windows 11 applies EcoQoS power throttling (execution-speed caps) to
// background processes: no visible/foreground window (tray-minimized, or
// simply unfocused behind another app) drops the process to ~1% CPU.
// That starves the audio clock (position freezes, EndOfMedia never
// fires, so Repeat-All wrap and Autoplay never trigger) and the timers
// that would recover from a stall. Opting out via
// ProcessPowerThrottling keeps playback/export work at full speed while
// audio is playing; the opt-out is released on pause/stop.
bool setPowerThrottlingOptOut(HANDLE handle, bool optOut)
{
    PROCESS_POWER_THROTTLING_STATE state{};
    state.Version = PROCESS_POWER_THROTTLING_CURRENT_VERSION;
    state.ControlMask = PROCESS_POWER_THROTTLING_EXECUTION_SPEED;
    state.StateMask =
        optOut ? 0 : PROCESS_POWER_THROTTLING_EXECUTION_SPEED;
    return SetProcessInformation(handle, ProcessPowerThrottling, &state,
                                 sizeof(state)) != FALSE;
}
#endif

} // namespace
void disablePowerThrottlingForProcess(qint64 pid)
{
#ifdef Q_OS_WIN
    if (pid <= 0)
        return;
    if (HANDLE handle = OpenProcess(PROCESS_SET_INFORMATION, FALSE, DWORD(pid))) {
        setPowerThrottlingOptOut(handle, true);
        CloseHandle(handle);
    }
#else
    Q_UNUSED(pid);
#endif
}

const std::array<int, Player::kBandCount> &Player::bandFrequencies() {
    return kBandFreqs;
}

void Player::Biquad::configurePeaking(double freq, double sampleRate, double q, double gainDb) {
    if (std::abs(gainDb) < 0.05) {
        b0 = 1.0;
        b1 = 0.0;
        b2 = 0.0;
        a1 = 0.0;
        a2 = 0.0;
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


Player::Player(QObject *parent) : QObject(parent), m_smoothBands(kBandCount, 0.0) {
    m_player = new QMediaPlayer(this);
    m_videoSink = new QVideoSink(this);
    m_audio = new QAudioOutput(this);
    m_player->setAudioOutput(m_audio);
    m_audio->setVolume(0.4f);





    QSettings().remove(QStringLiteral("audio/outputDevice"));
    applyDefaultAudioOutput();
    // Default-device changes arrive via signal now (was a 2 s poll of
    // QMediaDevices::defaultAudioOutput forever). A 1 s debounce timer
    // absorbs endpoint flapping (jack detection alternating outputs)
    // the same way the old consecutive-tick debounce did.
    m_deviceWatchTimer = new QTimer(this);
    m_deviceWatchTimer->setSingleShot(true);
    m_deviceWatchTimer->setInterval(1000);
    connect(m_deviceWatchTimer, &QTimer::timeout, this,
            [this] { applyDefaultAudioOutput(); });
    m_mediaDevices = new QMediaDevices(this);
    connect(m_mediaDevices, &QMediaDevices::audioOutputsChanged, this,
            [this] { m_deviceWatchTimer->start(); });

    m_bufferOutput = new QAudioBufferOutput(this);
    m_player->setAudioBufferOutput(m_bufferOutput);
    connect(m_bufferOutput, &QAudioBufferOutput::audioBufferReceived, this,
            &Player::onAudioBufferReceived);

    connect(m_player, &QMediaPlayer::playbackStateChanged, this,
            [this](QMediaPlayer::PlaybackState s) {
                if (!m_usingDsp)
                    emit stateChanged(s);
            });
    connect(m_player, &QMediaPlayer::positionChanged, this, [this](qint64 ms) {
        if (!m_usingDsp)
            emit positionChanged(ms);
    });
    connect(m_player, &QMediaPlayer::durationChanged, this, [this](qint64 ms) {
        if (!m_usingDsp)
            emit durationChanged(ms);
    });
    connect(m_player, &QMediaPlayer::mediaStatusChanged, this,
            [this](QMediaPlayer::MediaStatus st) {
                if (!m_usingDsp)
                    emit mediaStatusChanged(st);
            });
    connect(m_player, &QMediaPlayer::errorOccurred, this,
            [this](QMediaPlayer::Error, const QString &err) {
                if (!m_usingDsp && !err.isEmpty())
                    emit errorOccurred(err);
            });

    m_pumpTimer = new QTimer(this);
    m_pumpTimer->setInterval(12);
    connect(m_pumpTimer, &QTimer::timeout, this, &Player::pumpDsp);

    // Stall watchdog: if the position stops advancing while the state
    // is Playing (wedged WMF pipeline, lost audio device), restart
    // playback at the current position instead of hanging silently
    // forever (no EndOfMedia/error is emitted in that state).
    m_watchdogTimer = new QTimer(this);
    m_watchdogTimer->setInterval(1000);
    connect(m_watchdogTimer, &QTimer::timeout, this, &Player::watchdogTick);
    // Started/stopped with the Playing state in the stateChanged
    // handler below (previously it woke every second forever).

    // Exempt the process from Windows power throttling for exactly the
    // Playing state (see setPowerThrottlingOptOut above): every path
    // that emits stateChanged (native backend, DSP pipeline, pause)
    // funnels through here.
    connect(this, &Player::stateChanged, this,
            [this](QMediaPlayer::PlaybackState state) {
                m_powerExemptPlaying = state == QMediaPlayer::PlayingState;
                updatePowerThrottlingExemption();
                if (state == QMediaPlayer::PlayingState)
                    m_watchdogTimer->start();
                else
                    m_watchdogTimer->stop();
            });

    m_fadeTimer = new QTimer(this);
    m_fadeTimer->setInterval(50);
    connect(m_fadeTimer, &QTimer::timeout, this, &Player::onFadeTick);

    // Debounced persistence for EQ/audio settings: slider drags fire
    // setEqualizer/setPitch per step, each previously flushing a dozen
    // QSettings values. Coefficients still apply live; only the
    // registry writes are coalesced (and flushed at quit).
    m_eqSaveTimer = new QTimer(this);
    m_eqSaveTimer->setSingleShot(true);
    m_eqSaveTimer->setInterval(250);
    connect(m_eqSaveTimer, &QTimer::timeout, this, [this] { saveAudioSettings(); });
    connect(QCoreApplication::instance(), &QCoreApplication::aboutToQuit, this,
            [this] { saveAudioSettings(); });

    // Coalesces pipeline restarts from rapid pitch/spatial changes.
    m_dspRestartTimer = new QTimer(this);
    m_dspRestartTimer->setSingleShot(true);
    m_dspRestartTimer->setInterval(200);
    connect(m_dspRestartTimer, &QTimer::timeout, this, [this] {
        if (!m_usingDsp || m_currentPath.isEmpty() || state() == QMediaPlayer::StoppedState)
            return;
        const qint64 posMs = position();
        const bool paused = (state() == QMediaPlayer::PausedState);
        startDspPipeline(m_currentPath, posMs);
        if (paused && m_audioSink) {
            m_audioSink->suspend();
            m_dspState = QMediaPlayer::PausedState;
        }
    });


    QSettings settings;
    m_eqEnabled = settings.value(QStringLiteral("eq/enabled"), false).toBool();
    // Fall back to the Settings normalize default (on) when the
    // player-local key was never written, so the pre-applyAudioSettings
    // state cannot disagree with the toggle.
    m_ebuR128 = settings.value(
        QStringLiteral("audio/ebuR128"),
        settings.value(QStringLiteral("moodify/settings/normalizeVolume"), true))
                    .toBool();
    m_bitPerfect = settings.value(QStringLiteral("audio/bitPerfect"), false).toBool();
    m_systemEq = settings.value(QStringLiteral("audio/systemEq"), false).toBool();
    m_spatialAudio = settings.value(QStringLiteral("audio/spatialAudio"), false).toBool();
    m_pitchSemitones = settings.value(QStringLiteral("audio/pitchSemitones"), 0.0).toDouble();
    m_loudnessTarget = qBound(-40.0, settings.value(QStringLiteral("audio/loudnessTarget"), -23.0).toDouble(), -5.0);
    m_preampDb = settings.value(QStringLiteral("eq/preamp"), 0.0).toDouble();
    for (int i = 0; i < kBandCount; ++i)
        m_eqGainsDb[i] = settings.value(QStringLiteral("eq/band%1").arg(i), 0.0).toDouble();
    updateEqCoefficients();
}

Player::~Player() {
    stopDspPipeline();
}

void Player::setEqualizer(bool enabled, double preampDb,
                          const std::array<double, kBandCount> &gainsDb) {
    const bool wasDsp = m_usingDsp;
    m_eqEnabled = enabled;
    m_preampDb = std::clamp(preampDb, -12.0, 12.0);
    for (int i = 0; i < kBandCount; ++i)
        m_eqGainsDb[i] = std::clamp(gainsDb[i], -12.0, 12.0);
    updateEqCoefficients();

    if (m_eqSaveTimer)
        m_eqSaveTimer->start();

    const bool wantDsp = shouldUseDspPipeline();
    if (!m_currentPath.isEmpty() && state() != QMediaPlayer::StoppedState && wasDsp != wantDsp) {
        const qint64 posMs = position();
        const bool paused = (state() == QMediaPlayer::PausedState);
        if (wantDsp) {
            m_player->stop();
            startDspPipeline(m_currentPath, posMs);
            if (paused && m_audioSink) {
                m_audioSink->suspend();
                m_dspState = QMediaPlayer::PausedState;
                emit stateChanged(m_dspState);
            }
        } else {
            stopDspPipeline();
            m_usingDsp = false;
            m_player->setSource(QUrl::fromLocalFile(m_currentPath));
            m_player->setPosition(posMs);
            if (paused)
                m_player->pause();
            else
                m_player->play();
        }
    }
}

void Player::setCrossfade(bool enabled, int durationMs) {
    m_crossfadeEnabled = enabled;
    m_crossfadeDurationMs = qBound(200, durationMs, 30000);
}

void Player::setLoudnessTarget(double lufs) {
    const double clamped = qBound(-40.0, lufs, -5.0);
    if (qFuzzyCompare(m_loudnessTarget, clamped))
        return;
    m_loudnessTarget = clamped;
    if (m_eqSaveTimer)
        m_eqSaveTimer->start();
    // The loudnorm filter is baked into the FFmpeg graph, so a live
    // DSP pipeline needs a restart to pick the target up.
    if (m_usingDsp && m_ebuR128 && !m_currentPath.isEmpty())
        scheduleDspRestart();
}

void Player::setEbuR128(bool enabled) {
    if (m_ebuR128 == enabled)
        return;
    const bool wasDsp = m_usingDsp;
    m_ebuR128 = enabled;
    if (m_eqSaveTimer)
        m_eqSaveTimer->start();
    const bool wantDsp = shouldUseDspPipeline();
    if (!m_currentPath.isEmpty() && state() != QMediaPlayer::StoppedState && wasDsp != wantDsp) {
        const qint64 posMs = position();
        const bool paused = (state() == QMediaPlayer::PausedState);
        if (wantDsp) {
            m_player->stop();
            startDspPipeline(m_currentPath, posMs);
            if (paused && m_audioSink) {
                m_audioSink->suspend();
                m_dspState = QMediaPlayer::PausedState;
                emit stateChanged(m_dspState);
            }
        } else {
            stopDspPipeline();
            m_usingDsp = false;
            m_player->setSource(QUrl::fromLocalFile(m_currentPath));
            m_player->setPosition(posMs);
            if (paused) m_player->pause(); else m_player->play();
        }
    }
}

void Player::applyDefaultAudioOutput() {
    if (m_applyingOutputChange)
        return;
    const QAudioDevice device = QMediaDevices::defaultAudioOutput();
    if (device.isNull())
        return;
    const QByteArray deviceId = device.id();

    // Flap debouncing happens in the caller: audioOutputsChanged
    // (re)starts a 1 s single-shot timer, so a device that alternates
    // (e.g. Realtek jack detection) never reaches here until stable.
    bool changed = false;
    // Switching the native output device mid-playback can wedge the
    // Windows Media Foundation pipeline (playback silently stops);
    // defer until playback is not in the Playing state (retry via the
    // debounce timer below). The DSP branch handles switches by
    // restarting at the current position, which is safe.
    if (m_audio && m_audio->device().id() != deviceId
        && m_player->playbackState() != QMediaPlayer::PlayingState) {
        m_audio->setDevice(device);
        changed = true;
    } else if (m_audio && m_audio->device().id() != deviceId && m_deviceWatchTimer) {
        m_deviceWatchTimer->start(); // retry shortly (e.g. after pause)
    }
    if (m_fadeAudio && m_fadeAudio->device().id() != deviceId)
        m_fadeAudio->setDevice(device);



    if (m_audioSink && m_sinkDeviceId != deviceId && m_usingDsp
        && !m_currentPath.isEmpty()) {
        m_applyingOutputChange = true;
        const qint64 posMs = position();
        const bool paused = state() == QMediaPlayer::PausedState;
        stopDspPipeline();
        startDspPipeline(m_currentPath, posMs);
        if (paused && m_audioSink) {
            m_audioSink->suspend();
            m_dspState = QMediaPlayer::PausedState;
        }
        m_applyingOutputChange = false;
        changed = true;
    }

    if (changed)
        qInfo() << "Audio output switched to system default device:"
                << (device.description().isEmpty()
                        ? QString::fromUtf8(deviceId)
                        : device.description());
}

void Player::setPowerThrottlingExempt(bool exempt)
{
    m_powerExemptRequested = exempt;
    updatePowerThrottlingExemption();
}

void Player::updatePowerThrottlingExemption(bool force)
{
    const bool want = m_powerExemptPlaying || m_powerExemptRequested;
    if (!force && want == m_powerExemptApplied)
        return;
#ifdef Q_OS_WIN
    if (setPowerThrottlingOptOut(GetCurrentProcess(), want)) {
        if (m_powerExemptApplied != want)
            qInfo() << "Power throttling opt-out" << (want ? "applied" : "released");
        m_powerExemptApplied = want;
    } else if (!m_powerOptOutFailureLogged) {
        m_powerOptOutFailureLogged = true;
#ifdef Q_OS_WIN
        qWarning() << "Power throttling opt-out unavailable (Win32 error"
                   << GetLastError() << ")";
#else
        qWarning() << "Power throttling opt-out unavailable";
#endif
    }
#else
    m_powerExemptApplied = want;
#endif
}


} // namespace moodify
