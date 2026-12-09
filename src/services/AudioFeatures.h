#pragma once

#include "Track.h"

#include <QHash>
#include <QString>
#include <QVector>

namespace moodify {

class LocalLibrary;

// Lightweight audio-analysis features computed locally from decoded PCM
// (first 30 s): loudness energy, spectral centroid, tempo estimate and
// zero-crossing rate. These are the cold-start signal for recommendations:
// tracks nobody has played yet can still be matched to the listener's
// feature profile (see PersonalMixes). Computed with the bundled ffmpeg;
// stored per track key in LocalLibrary's audio_features table.
struct AudioFeatures {
    double energy = 0; // RMS loudness, 0..1
    double tempoBpm = 0; // 0 when no confident pulse was found
    double centroidHz = 0; // brightness proxy
    double zeroCrossingRate = 0;

    bool isValid() const { return centroidHz > 0; }
};

// Pure feature computation over mono float samples in [-1, 1]. Unit-tested
// with synthetic signals; analyzeAudioFile() feeds it decoded PCM.
AudioFeatures computeAudioFeatures(const QVector<float> &samples, int sampleRate);

QString audioFeaturesFfmpegExecutable();
bool analyzeAudioFile(const QString &path, AudioFeatures *out, QString *error = nullptr);

// Background extraction for local tracks that lack stored features.
// Decodes on the global thread pool; DB writes hop back to the GUI
// thread. At most `maxJobs` new analyses are started per call.
void scheduleAudioFeatureExtraction(LocalLibrary &library, const QVector<Track> &tracks,
                                    int maxJobs = 12);

} // namespace moodify
