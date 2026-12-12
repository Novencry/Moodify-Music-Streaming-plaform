#pragma once

#include <QString>
#include <functional>

class QObject;

namespace moodify {

// Dead air at the start of songs downloaded from YouTube (often 0.4 to 0.9 s,
// heard as a gap after Next). Only near-digital silence counts, and only a
// short one: a quiet but audible intro, or a long deliberate silence, is
// never skipped.
namespace LeadingSilence {

constexpr int kNoiseFloorDb = -55;   // quieter than this counts as silence
constexpr int kMinSkipMs = 150;      // shorter gaps are not worth a seek
constexpr int kMaxSkipMs = 3000;     // longer silence is part of the song
constexpr int kKeepMs = 50;          // land just before the first sound
constexpr int kAnalyzedSeconds = 4;

// A song Moodify downloaded from YouTube: a file in its cache or offline
// folder named after the 11-character video id. Not the user's own files,
// podcasts or radio.
bool isDownloadedSong(const QString &path);

// Where playback should start, in ms, from ffmpeg silencedetect output for
// the first kAnalyzedSeconds; 0 means start at the beginning.
int skipFromSilenceDetect(const QString &ffmpegOutput);

// Analyzes `path` with ffmpeg in the background (results are cached per
// file) and calls `done` with the skip in ms, on `context`'s thread. Calls
// `done(0)` when ffmpeg is missing or the analysis fails.
void detect(QObject *context, const QString &path, const std::function<void(int skipMs)> &done);

} // namespace LeadingSilence
} // namespace moodify
