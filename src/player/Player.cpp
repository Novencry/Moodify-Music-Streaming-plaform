#include "Player.h"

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
namespace {

constexpr int kDspSampleRate = 48000;
constexpr int kDspChannels = 2;
constexpr int kBytesPerFrame = kDspChannels * sizeof(float);
constexpr double kPi = 3.14159265358979323846;

const std::array<int, Player::kBandCount> kBandFreqs{
    31, 62, 125, 250, 500, 1000, 2000, 4000, 8000, 16000};

QUrl sourceUrl(const QString &path)
{
    const bool isUrl = path.startsWith(QStringLiteral("http://"), Qt::CaseInsensitive)
        || path.startsWith(QStringLiteral("https://"), Qt::CaseInsensitive)
        || path.startsWith(QStringLiteral("file://"), Qt::CaseInsensitive);
    return isUrl ? QUrl(path) : QUrl::fromLocalFile(path);
}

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

}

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

inline float Player::Biquad::processLeft(float x) {
    const double y = b0 * x + z1L;
    z1L = b1 * x - a1 * y + z2L;
    z2L = b2 * x - a2 * y;
    return static_cast<float>(y);
}

inline float Player::Biquad::processRight(float x) {
    const double y = b0 * x + z1R;
    z1R = b1 * x - a1 * y + z2R;
    z2R = b2 * x - a2 * y;
    return static_cast<float>(y);
}

QString Player::ffmpegExecutable() {
    static QString cached;
    if (!cached.isEmpty())
        return cached;

    const QString fromEnv = qEnvironmentVariable("FFMPEG_PATH");
    if (!fromEnv.isEmpty() && QFileInfo::exists(fromEnv))
        return cached = fromEnv;

    const QString onPath = QStandardPaths::findExecutable(QStringLiteral("ffmpeg"));
    if (!onPath.isEmpty())
        return cached = onPath;

    const QStringList candidates = {
        qEnvironmentVariable("LOCALAPPDATA") + "/Microsoft/WinGet/Links/ffmpeg.exe",
        qEnvironmentVariable("USERPROFILE") + "/scoop/shims/ffmpeg.exe",
        QStringLiteral("C:/ProgramData/chocolatey/bin/ffmpeg.exe"),
        QCoreApplication::applicationDirPath() + "/ffmpeg.exe",
    };
    for (const QString &c : candidates) {
        if (QFileInfo::exists(c))
            return cached = c;
    }

    QDir pkgDir(qEnvironmentVariable("LOCALAPPDATA") + "/Microsoft/WinGet/Packages");
    const QStringList dirs = pkgDir.entryList({QStringLiteral("Gyan.FFmpeg*")}, QDir::Dirs);
    for (const QString &d : dirs) {
        const QDir sub(pkgDir.absoluteFilePath(d));
        const QStringList subs = sub.entryList({QStringLiteral("ffmpeg-*")}, QDir::Dirs);
        for (const QString &s : subs) {
            const QString exe = sub.absoluteFilePath(s + QStringLiteral("/bin/ffmpeg.exe"));
            if (QFileInfo::exists(exe))
                return cached = exe;
        }
    }
    return {};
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
            m_player->setSource(sourceUrl(m_currentPath));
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
            m_player->setSource(sourceUrl(m_currentPath));
            m_player->setPosition(posMs);
            if (paused) m_player->pause(); else m_player->play();
        }
    }
}

void Player::playFileVideo(const QString &path) {
    m_nextPlayIsVideo = true;
    if (m_player && m_videoSink)
        m_player->setVideoOutput(m_videoSink);
    playFile(path);
}

void Player::playFile(const QString &path) {
    const bool video = m_nextPlayIsVideo;
    m_nextPlayIsVideo = false;
    m_videoMode = video;
    if (!video && m_player)
        m_player->setVideoOutput(static_cast<QVideoSink *>(nullptr));
    if (m_crossfadeActive) {
        // An explicit play request (track change, manual Next, or a
        // Repeat-One restart) supersedes an in-progress crossfade. Dropping
        // it silently would leave the player stopped or on the wrong track.
        m_crossfadeActive = false;
        if (m_fadeTimer)
            m_fadeTimer->stop();
        if (m_fadePlayer) {
            m_fadePlayer->stop();
            m_fadePlayer->setSource(QUrl());
        }
        if (m_audio)
            m_audio->setVolume(m_volumePercent / 100.0f);
    }
    if (!video && m_crossfadeEnabled && !m_usingDsp && !m_crossfadeActive &&
        m_player->playbackState() == QMediaPlayer::PlayingState &&
        !m_currentPath.isEmpty() && path != m_currentPath && !shouldUseDspPipeline()) {
        crossfadeTo(path);
        return;
    }
    m_currentPath = path;
    stopDspPipeline();
    m_player->stop();

    if (shouldUseDspPipeline()) {
        startDspPipeline(path, 0);
        return;
    }

    m_usingDsp = false;
    m_player->setSource(sourceUrl(path));
    m_player->play();
}

void Player::crossfadeTo(const QString &path) {
    m_crossfadeActive = true;
    m_fadePath = path;
    m_fadeElapsed = 0;

    if (!m_fadeAudio) {
        m_fadeAudio = new QAudioOutput(this);
        const QAudioDevice device = QMediaDevices::defaultAudioOutput();
        if (!device.isNull())
            m_fadeAudio->setDevice(device);
    }
    if (!m_fadePlayer) {
        m_fadePlayer = new QMediaPlayer(this);
    }
    m_fadePlayer->setAudioOutput(m_fadeAudio);
    m_fadeAudio->setVolume(0.0f);
    m_fadePlayer->setSource(sourceUrl(path));
    m_fadePlayer->setPosition(0);
    m_fadePlayer->setPlaybackRate(m_player->playbackRate());
    m_fadePlayer->play();

    m_fadeTimer->start();
}

void Player::onFadeTick() {
    m_fadeElapsed += m_fadeTimer->interval();
    const double p = qBound(0.0, double(m_fadeElapsed) / double(m_crossfadeDurationMs), 1.0);
    const float base = m_volumePercent / 100.0f;
    if (m_audio) m_audio->setVolume(base * float(1.0 - p));
    if (m_fadeAudio) m_fadeAudio->setVolume(base * float(p));
    if (p >= 1.0)
        finishCrossfade();
}

void Player::finishCrossfade() {
    m_fadeTimer->stop();
    const float base = m_volumePercent / 100.0f;

    m_player->stop();
    m_player->setSource(sourceUrl(m_fadePath));
    m_player->setPosition(0);
    if (m_audio) m_audio->setVolume(base);
    m_player->play();
    m_currentPath = m_fadePath;

    if (m_fadePlayer) {
        m_fadePlayer->stop();
        m_fadePlayer->setSource(QUrl());
    }
    if (m_fadeAudio) m_fadeAudio->setVolume(0.0f);
    m_crossfadeActive = false;
}

void Player::togglePause() {
    if (m_usingDsp) {
        if (!m_audioSink)
            return;
        if (m_dspState == QMediaPlayer::PlayingState) {
            m_audioSink->suspend();
            m_pumpTimer->stop();
            m_dspState = QMediaPlayer::PausedState;
        } else if (m_dspState == QMediaPlayer::PausedState) {
            m_audioSink->resume();
            m_pumpTimer->start();
            m_dspState = QMediaPlayer::PlayingState;
        }
        emit stateChanged(m_dspState);
        return;
    }

    if (m_player->playbackState() == QMediaPlayer::PlayingState)
        m_player->pause();
    else
        m_player->play();
}

void Player::stop() {
    if (m_fadeTimer) m_fadeTimer->stop();
    m_crossfadeActive = false;
    if (m_fadePlayer) m_fadePlayer->stop();
    if (m_audio) m_audio->setVolume(m_volumePercent / 100.0f);
    stopDspPipeline();
    m_usingDsp = false;
    m_player->stop();
}

void Player::seek(int ms) {
    if (m_usingDsp) {
        if (m_currentPath.isEmpty())
            return;
        const bool paused = (m_dspState == QMediaPlayer::PausedState);
        startDspPipeline(m_currentPath, qMax(0, ms));
        if (paused && m_audioSink) {
            m_audioSink->suspend();
            m_pumpTimer->stop();
            m_dspState = QMediaPlayer::PausedState;
            emit stateChanged(m_dspState);
        }
        return;
    }
    m_player->setPosition(ms);
}

void Player::setBitPerfect(bool enabled) {
    if (m_bitPerfect == enabled) return;
    const bool wasDsp = m_usingDsp;
    m_bitPerfect = enabled;
    if (m_eqSaveTimer)
        m_eqSaveTimer->start();
    const bool wantDsp = shouldUseDspPipeline();
    if (!m_currentPath.isEmpty() && state() != QMediaPlayer::StoppedState && wasDsp != wantDsp) {
        const qint64 posMs = position();
        const bool paused = (state() == QMediaPlayer::PausedState);
        if (wantDsp) {
            m_player->stop(); startDspPipeline(m_currentPath, posMs);
            if (paused && m_audioSink) { m_audioSink->suspend(); m_dspState=QMediaPlayer::PausedState; emit stateChanged(m_dspState); }
        } else {
            stopDspPipeline(); m_usingDsp=false; m_player->setSource(sourceUrl(m_currentPath)); m_player->setPosition(posMs);
            if (paused) m_player->pause(); else m_player->play();
        }
    }
    setVolume(m_volumePercent);
}

void Player::setPitch(double semitones) {
    const double clamped = qBound(-12.0, semitones, 12.0);
    if (qFuzzyCompare(m_pitchSemitones, clamped)) return;
    if (m_bitPerfect) return;
    const bool wasDsp = m_usingDsp;
    m_pitchSemitones = clamped;
    if (m_eqSaveTimer)
        m_eqSaveTimer->start();
    const bool wantDsp = shouldUseDspPipeline();
    if (!m_currentPath.isEmpty() && state() != QMediaPlayer::StoppedState && wasDsp != wantDsp) {
        const qint64 posMs = position(); const bool paused = (state()==QMediaPlayer::PausedState);
        if (wantDsp) { m_player->stop(); startDspPipeline(m_currentPath, posMs); if (paused && m_audioSink) { m_audioSink->suspend(); m_dspState=QMediaPlayer::PausedState; emit stateChanged(m_dspState);} }
        else { stopDspPipeline(); m_usingDsp=false; m_player->setSource(sourceUrl(m_currentPath)); m_player->setPosition(posMs); if(paused)m_player->pause(); else m_player->play(); }
    } else if (m_usingDsp && !m_currentPath.isEmpty()) {
        scheduleDspRestart(); // coalesce rapid slider steps
    }
}

void Player::setSystemEq(bool enabled) {
    if (m_systemEq == enabled) return;
    const bool wasDsp = m_usingDsp;
    m_systemEq = enabled;
    if (m_eqSaveTimer)
        m_eqSaveTimer->start();
    const bool wantDsp = shouldUseDspPipeline();
    if (!m_currentPath.isEmpty() && state()!=QMediaPlayer::StoppedState && wasDsp!=wantDsp) {
        const qint64 posMs=position(); const bool paused=(state()==QMediaPlayer::PausedState);
        if (wantDsp) { m_player->stop(); startDspPipeline(m_currentPath,posMs); if(paused&&m_audioSink){m_audioSink->suspend();m_dspState=QMediaPlayer::PausedState;} }
        else { stopDspPipeline(); m_usingDsp=false; m_player->setSource(sourceUrl(m_currentPath)); m_player->setPosition(posMs); if(paused)m_player->pause(); else m_player->play(); }
    }
}

void Player::setSpatialAudio(bool enabled) {
    if (m_spatialAudio == enabled) return;
    if (m_bitPerfect) return;
    const bool wasDsp = m_usingDsp;
    m_spatialAudio = enabled;
    if (m_eqSaveTimer)
        m_eqSaveTimer->start();
    const bool wantDsp = shouldUseDspPipeline();
    if (!m_currentPath.isEmpty() && state()!=QMediaPlayer::StoppedState && wasDsp!=wantDsp) {
        const qint64 posMs=position(); const bool paused=(state()==QMediaPlayer::PausedState);
        if (wantDsp) { m_player->stop(); startDspPipeline(m_currentPath,posMs); if(paused&&m_audioSink){m_audioSink->suspend();m_dspState=QMediaPlayer::PausedState;} }
        else { stopDspPipeline(); m_usingDsp=false; m_player->setSource(sourceUrl(m_currentPath)); m_player->setPosition(posMs); if(paused)m_player->pause(); else m_player->play(); }
    } else if (m_usingDsp && !m_currentPath.isEmpty()) {
        scheduleDspRestart(); // coalesce rapid toggle/slider steps
    }
}

void Player::setAudioOutputDevice(const QAudioDevice &) {




    QSettings().remove(QStringLiteral("audio/outputDevice"));
    applyDefaultAudioOutput();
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

void Player::setVolume(int percent) {
    m_volumePercent = qBound(0, percent, 100);
    const float f = m_bitPerfect ? 1.0f : (m_volumePercent / 100.0f);
    m_audio->setVolume(f);
    // The DSP sink stays at unity: pumpDsp() now applies the (smoothed)
    // gain from m_volumePercent per sample, so changes take effect on
    // the next chunk written instead of after the buffered audio drains.
    if (m_audioSink)
        m_audioSink->setVolume(1.0f);
}

void Player::setPlaybackRate(double rate) {
    m_player->setPlaybackRate(rate);
}

QMediaPlayer::PlaybackState Player::state() const {
    if (m_usingDsp)
        return m_dspState;
    return m_player->playbackState();
}

qint64 Player::position() const {
    if (m_usingDsp)
        return m_dspBaseMs + (m_dspSamplesPlayed * 1000LL) / kDspSampleRate;
    return m_player->position();
}

qint64 Player::duration() const {
    if (m_usingDsp)
        return m_dspDurationMs;
    return m_player->duration();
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
    m_ffmpegError.clear();
    m_ffmpegStderr.clear();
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
        if (!m_ffmpeg)
            return;
        const QString err = QString::fromUtf8(m_ffmpeg->readAllStandardError());
        m_ffmpegStderr = (m_ffmpegStderr + err).right(400);
        if (m_dspDurationProbed)
            return;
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
    connect(m_ffmpeg, &QProcess::readyReadStandardOutput, this, &Player::pumpDsp);
    connect(m_ffmpeg, &QProcess::finished, this, [this](int code, QProcess::ExitStatus status) {
        m_ffmpegEof = true;
        if (status == QProcess::NormalExit && code == 0)
            return;
        const QString detail =
            (m_ffmpegStderr + QString::fromUtf8(m_ffmpeg->readAllStandardError())).trimmed().right(300);
        m_ffmpegError = tr("Playback failed: %1")
                            .arg(detail.isEmpty() ? tr("ffmpeg exited with code %1").arg(code)
                                                  : detail);
    });
    connect(m_ffmpeg, &QProcess::errorOccurred, this, [this](QProcess::ProcessError error) {
        if (error != QProcess::FailedToStart)
            return;
        m_ffmpegEof = true;
        m_ffmpegError = tr("Could not start ffmpeg: %1").arg(m_ffmpeg->errorString());
    });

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
        // No waitForFinished: this runs on the UI thread on every DSP
        // seek/track change, and blocking here froze scrubbing for up
        // to 400 ms. kill() (TerminateProcess) ends the child
        // promptly. A still-exiting QProcess must not be deleted while
        // Running (its destructor would block in waitForFinished), so
        // deletion waits for finished(); startDspPipeline always
        // creates a fresh QProcess, so the dying one is unreachable.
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
            const QString error = m_ffmpegError;
            stopDspPipeline();
            m_usingDsp = false;
            if (error.isEmpty())
                emit mediaStatusChanged(QMediaPlayer::EndOfMedia);
            else
                emit errorOccurred(error);
        }
    }
}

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

    m_player->setSource(sourceUrl(path));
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

