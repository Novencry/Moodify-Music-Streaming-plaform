#pragma once

// Internal constants and helpers shared by the Player implementation TUs.
// The DSP pipeline itself lives in DspEngine; these mirror its constants
// so the split TUs keep their original names.

#include "Player.h"

#include <QUrl>

#include <array>

namespace moodify::detail {

inline constexpr int kDspSampleRate = DspEngine::kSampleRate;
inline constexpr int kDspChannels = DspEngine::kChannels;
inline constexpr int kBytesPerFrame = kDspChannels * int(sizeof(float));
inline constexpr double kPi = 3.14159265358979323846;

inline const std::array<int, Player::kBandCount> kBandFreqs{
    31, 62, 125, 250, 500, 1000, 2000, 4000, 8000, 16000};

inline QUrl sourceUrl(const QString &path)
{
    const bool isUrl = path.startsWith(QStringLiteral("http://"), Qt::CaseInsensitive)
        || path.startsWith(QStringLiteral("https://"), Qt::CaseInsensitive)
        || path.startsWith(QStringLiteral("file://"), Qt::CaseInsensitive);
    return isUrl ? QUrl(path) : QUrl::fromLocalFile(path);
}

} // namespace moodify::detail
