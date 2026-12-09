#include "Player.h"
#include "Player_p.h"

#include <QAudioOutput>
#include <QAudioSink>
#include <QDateTime>
#include <QDir>
#include <QFileInfo>
#include <QMediaDevices>
#include <QProcess>
#include <QSettings>
#include <QTimer>
#include <QUrl>
#include <QVideoSink>

#include <algorithm>
#include <cmath>

namespace moodify {

using namespace detail;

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
    const QUrl url = (path.startsWith(QStringLiteral("http://"), Qt::CaseInsensitive) ||
                      path.startsWith(QStringLiteral("https://"), Qt::CaseInsensitive) ||
                      path.startsWith(QStringLiteral("file://"), Qt::CaseInsensitive))
                         ? QUrl(path)
                         : QUrl::fromLocalFile(path);
    m_player->setSource(url);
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
    m_fadePlayer->setSource(QUrl::fromLocalFile(path));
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
    m_player->setSource(QUrl::fromLocalFile(m_fadePath));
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
            stopDspPipeline(); m_usingDsp=false; m_player->setSource(QUrl::fromLocalFile(m_currentPath)); m_player->setPosition(posMs);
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
        else { stopDspPipeline(); m_usingDsp=false; m_player->setSource(QUrl::fromLocalFile(m_currentPath)); m_player->setPosition(posMs); if(paused)m_player->pause(); else m_player->play(); }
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
        else { stopDspPipeline(); m_usingDsp=false; m_player->setSource(QUrl::fromLocalFile(m_currentPath)); m_player->setPosition(posMs); if(paused)m_player->pause(); else m_player->play(); }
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
        else { stopDspPipeline(); m_usingDsp=false; m_player->setSource(QUrl::fromLocalFile(m_currentPath)); m_player->setPosition(posMs); if(paused)m_player->pause(); else m_player->play(); }
    } else if (m_usingDsp && !m_currentPath.isEmpty()) {
        scheduleDspRestart(); // coalesce rapid toggle/slider steps
    }
}

void Player::setAudioOutputDevice(const QAudioDevice &) {




    QSettings().remove(QStringLiteral("audio/outputDevice"));
    applyDefaultAudioOutput();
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

} // namespace moodify
