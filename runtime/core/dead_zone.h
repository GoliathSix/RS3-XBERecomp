// The overlay's stick dead zones over a game's own (GameInfo::pad_dead_zone, Settings::pad_left_zone / pad_right_zone)
#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>

namespace input {

// an axis as the game must get it to act as if its own dead zone were percent. The game takes an axis under its zone
// as 0 and stretches the rest over the full range, so the rest past percent is laid over the game's own rest: nothing
// under percent, just past the game's zone from there, full at full. 0 or the game's own percent: the axis as it is
inline int16_t DeadZone(int16_t axis, uint32_t percent, float game) {
    float want = float(percent) / 100.0f;
    if (!percent || std::fabs(want - game) < 0.001f) return axis;
    float push = std::min(1.0f, std::fabs(float(axis)) / 32767.0f);
    if (push <= want) return 0;
    float out = game + (1.0f - game) * (push - want) / (1.0f - want);
    int v = std::min(32767, int(std::ceil(out * 32767.0f)) + 1);
    return int16_t(axis < 0 ? -v : v);
}

}  // namespace input
