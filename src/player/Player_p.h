#pragma once

// Internal constants shared by the Player implementation TUs.

#include "Player.h"

#include <array>

namespace moodify::detail {

inline constexpr int kDspSampleRate = 48000;
inline constexpr int kDspChannels = 2;
inline constexpr int kBytesPerFrame = kDspChannels * int(sizeof(float));
inline constexpr double kPi = 3.14159265358979323846;

inline const std::array<int, Player::kBandCount> kBandFreqs{
    31, 62, 125, 250, 500, 1000, 2000, 4000, 8000, 16000};

} // namespace moodify::detail

namespace moodify {

// Defined here (not in Player.cpp) so the DSP TU can use them: the class
// declares these inline, which requires a definition in every TU that
// calls them.
inline float Player::Biquad::processLeft(float x)
{
    const double y = b0 * x + z1L;
    z1L = b1 * x - a1 * y + z2L;
    z2L = b2 * x - a2 * y;
    return static_cast<float>(y);
}

inline float Player::Biquad::processRight(float x)
{
    const double y = b0 * x + z1R;
    z1R = b1 * x - a1 * y + z2R;
    z2R = b2 * x - a2 * y;
    return static_cast<float>(y);
}

} // namespace moodify