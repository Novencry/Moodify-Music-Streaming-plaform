#include "AudioFeatures.h"

#include "LocalLibrary.h"
#include "Player.h"

#include <QElapsedTimer>
#include <QFileInfo>
#include <QMetaObject>
#include <QMutex>
#include <QPointer>
#include <QProcess>
#include <QThreadPool>

#include <algorithm>
#include <cmath>
#include <complex>
#include <numeric>
#include <vector>

namespace moodify {
namespace {

constexpr double kPi = 3.14159265358979323846;

// Iterative radix-2 FFT (in place). `data` size must be a power of two.
void fft(std::vector<std::complex<double>> &data)
{
    const size_t n = data.size();
    for (size_t i = 1, j = 0; i < n; ++i) {
        size_t bit = n >> 1;
        for (; j & bit; bit >>= 1)
            j ^= bit;
        j ^= bit;
        if (i < j)
            std::swap(data[i], data[j]);
    }
    for (size_t len = 2; len <= n; len <<= 1) {
        const double angle = -2.0 * kPi / static_cast<double>(len);
        const std::complex<double> step(std::cos(angle), std::sin(angle));
        for (size_t i = 0; i < n; i += len) {
            std::complex<double> w(1.0, 0.0);
            for (size_t k = 0; k < len / 2; ++k) {
                const std::complex<double> u = data[i + k];
                const std::complex<double> v = data[i + k + len / 2] * w;
                data[i + k] = u + v;
                data[i + k + len / 2] = u - v;
                w *= step;
            }
        }
    }
}

// Spectral centroid averaged over Hann-windowed frames spread across the
// clip (bright intros and quiet verses both contribute).
double spectralCentroid(const QVector<float> &samples, int sampleRate)
{
    constexpr int kFrame = 2048;
    const int total = samples.size();
    if (total < kFrame || sampleRate <= 0)
        return 0.0;

    const int frames = qMin(24, total / kFrame + 1);
    double weightedSum = 0.0;
    double weightTotal = 0.0;
    std::vector<std::complex<double>> buffer(kFrame);

    for (int f = 0; f < frames; ++f) {
        const int start = frames == 1
            ? 0
            : static_cast<int>(static_cast<double>(total - kFrame)
                               * static_cast<double>(f) / static_cast<double>(frames - 1));
        for (int i = 0; i < kFrame; ++i) {
            const double window = 0.5 - 0.5 * std::cos(2.0 * kPi * i / (kFrame - 1));
            buffer[i] = std::complex<double>(samples.at(start + i) * window, 0.0);
        }
        fft(buffer);
        double freqSum = 0.0;
        double magSum = 0.0;
        for (int bin = 1; bin < kFrame / 2; ++bin) {
            const double mag = std::abs(buffer[bin]);
            freqSum += mag * bin;
            magSum += mag;
        }
        if (magSum > 1e-9) {
            const double centroidBin = freqSum / magSum;
            const double hz = centroidBin * sampleRate / kFrame;
            // Louder frames describe the track better than quiet gaps.
            weightedSum += hz * magSum;
            weightTotal += magSum;
        }
    }
    return weightTotal > 0 ? weightedSum / weightTotal : 0.0;
}

// Tempo from an onset envelope autocorrelation: 50 ms frames, RMS rises
// only (onsets are attacks), then the best lag in the 60-180 BPM band.
// Returns 0 when the envelope has no clear periodicity.
double estimateTempo(const QVector<float> &samples, int sampleRate)
{
    const int hop = qMax(1, sampleRate / 20); // ~50 ms
    const int frames = static_cast<int>(samples.size()) / hop;
    if (frames < 40)
        return 0.0;

    std::vector<double> envelope(static_cast<size_t>(frames), 0.0);
    double previousRms = 0.0;
    for (int f = 0; f < frames; ++f) {
        double sum = 0.0;
        const int base = f * hop;
        const int count = qMin(hop, samples.size() - base);
        for (int i = 0; i < count; ++i) {
            const double s = samples.at(base + i);
            sum += s * s;
        }
        const double rms = count > 0 ? std::sqrt(sum / count) : 0.0;
        envelope[static_cast<size_t>(f)] = qMax(0.0, rms - previousRms);
        previousRms = rms;
    }

    const double mean = std::accumulate(envelope.begin(), envelope.end(), 0.0) / frames;
    std::vector<double> centered(envelope.size());
    double variance = 0.0;
    for (int i = 0; i < frames; ++i) {
        centered[static_cast<size_t>(i)] = envelope[static_cast<size_t>(i)] - mean;
        variance += centered[static_cast<size_t>(i)] * centered[static_cast<size_t>(i)];
    }
    if (variance <= 1e-12)
        return 0.0;

    const double fps = static_cast<double>(sampleRate) / hop;
    const int minLag = static_cast<int>(fps * 60.0 / 180.0);
    const int maxLag = qMin(frames - 1, static_cast<int>(fps * 60.0 / 60.0));
    double bestScore = 0.0;
    int bestLag = 0;
    for (int lag = qMax(1, minLag); lag <= maxLag; ++lag) {
        double score = 0.0;
        for (int i = 0; i + lag < frames; ++i)
            score += centered[static_cast<size_t>(i)] * centered[static_cast<size_t>(i + lag)];
        score /= variance;
        // Slight preference for mid-band tempi keeps octave errors down.
        const double bpm = fps * 60.0 / lag;
        score *= 1.0 - 0.12 * std::abs(std::log2(bpm / 120.0));
        if (score > bestScore) {
            bestScore = score;
            bestLag = lag;
        }
    }
    if (bestLag == 0 || bestScore < 0.06)
        return 0.0;
    return fps * 60.0 / bestLag;
}

QSet<QString> &analysesInFlight()
{
    static QSet<QString> keys;
    return keys;
}

} // namespace

AudioFeatures computeAudioFeatures(const QVector<float> &samples, int sampleRate)
{
    AudioFeatures features;
    if (samples.isEmpty() || sampleRate <= 0)
        return features;

    double sumSquares = 0.0;
    int crossings = 0;
    for (int i = 0; i < samples.size(); ++i) {
        const double s = samples.at(i);
        sumSquares += s * s;
        if (i > 0) {
            const double prev = samples.at(i - 1);
            if ((prev < 0 && s >= 0) || (prev >= 0 && s < 0))
                ++crossings;
        }
    }
    features.energy = qBound(0.0, std::sqrt(sumSquares / samples.size()), 1.0);
    features.zeroCrossingRate = static_cast<double>(crossings) / samples.size();
    if (features.energy <= 1e-9)
        return features; // silence: no meaningful spectrum/tempo

    features.centroidHz = spectralCentroid(samples, sampleRate);
    features.tempoBpm = estimateTempo(samples, sampleRate);
    return features;
}

QString audioFeaturesFfmpegExecutable()
{
    return Player::ffmpegExecutable();
}

bool analyzeAudioFile(const QString &path, AudioFeatures *out, QString *error)
{
    if (out)
        *out = AudioFeatures();
    const QString ffmpeg = audioFeaturesFfmpegExecutable();
    if (ffmpeg.isEmpty()) {
        if (error)
            *error = QStringLiteral("ffmpeg not found");
        return false;
    }
    if (!QFileInfo::exists(path)) {
        if (error)
            *error = QStringLiteral("audio file not found: %1").arg(path);
        return false;
    }

    constexpr int kSampleRate = 22050;
    QProcess process;
    process.setProgram(ffmpeg);
    process.setArguments({QStringLiteral("-v"), QStringLiteral("error"),
                          QStringLiteral("-t"), QStringLiteral("30"),
                          QStringLiteral("-i"), path,
                          QStringLiteral("-ac"), QStringLiteral("1"),
                          QStringLiteral("-ar"), QString::number(kSampleRate),
                          QStringLiteral("-f"), QStringLiteral("f32le"),
                          QStringLiteral("-acodec"), QStringLiteral("pcm_f32le"),
                          QStringLiteral("-")});
    process.setProcessChannelMode(QProcess::SeparateChannels);
    process.start();
    if (!process.waitForStarted(5000)) {
        if (error)
            *error = process.errorString();
        return false;
    }

    QByteArray pcm;
    QElapsedTimer deadline;
    deadline.start();
    while (process.state() == QProcess::Running) {
        if (process.waitForReadyRead(100))
            pcm += process.readAllStandardOutput();
        else
            pcm += process.readAllStandardOutput();
        if (deadline.elapsed() > 30000) { // a hung decode must not pin a pool thread
            process.kill();
            process.waitForFinished(2000);
            break;
        }
    }
    pcm += process.readAllStandardOutput();
    if (process.exitStatus() != QProcess::NormalExit || process.exitCode() != 0) {
        if (error) {
            const QString detail = QString::fromUtf8(process.readAllStandardError()).trimmed();
            *error = detail.isEmpty() ? QStringLiteral("ffmpeg failed for %1").arg(path) : detail;
        }
        return false;
    }
    if (pcm.size() < static_cast<qint64>(sizeof(float)) * 1024) {
        if (error)
            *error = QStringLiteral("too little audio decoded from %1").arg(path);
        return false;
    }

    const int count = static_cast<int>(pcm.size() / sizeof(float));
    QVector<float> samples(count);
    const auto *begin = reinterpret_cast<const float *>(pcm.constData());
    std::copy(begin, begin + count, samples.begin());
    const AudioFeatures features = computeAudioFeatures(samples, kSampleRate);
    if (!features.isValid()) {
        if (error)
            *error = QStringLiteral("no usable audio decoded from %1").arg(path);
        return false;
    }
    if (out)
        *out = features;
    return true;
}

void scheduleAudioFeatureExtraction(LocalLibrary &library, const QVector<Track> &tracks, int maxJobs)
{
    if (maxJobs <= 0)
        return;
    const QPointer<LocalLibrary> guard(&library);
    static QMutex mutex;
    int started = 0;
    QSet<QString> seenInCall;

    for (const Track &track : tracks) {
        if (started >= maxJobs)
            break;
        if (track.localFile.isEmpty() || !QFileInfo::exists(track.localFile))
            continue;
        const QString key = trackKey(track);
        if (seenInCall.contains(key))
            continue;
        seenInCall.insert(key);
        if (library.audioFeatures(key).isValid())
            continue;

        {
            QMutexLocker locker(&mutex);
            if (analysesInFlight().contains(key))
                continue;
            analysesInFlight().insert(key);
        }
        ++started;

        const QString path = track.localFile;
        QThreadPool::globalInstance()->start(
            [guard, key, path] {
                AudioFeatures features;
                const bool ok = analyzeAudioFile(path, &features);
                {
                    QMutexLocker locker(&mutex);
                    analysesInFlight().remove(key);
                }
                if (ok && guard) {
                    QMetaObject::invokeMethod(
                        guard.data(),
                        [guard, key, features] {
                            if (guard)
                                guard->setAudioFeatures(key, features);
                        },
                        Qt::QueuedConnection);
                }
            });
    }
}

} // namespace moodify
