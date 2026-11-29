#pragma once

#include <cmath>

// A bed or bedroll fast-forwards the sleeper's clock to the next dawn or dusk. A sleeping guest stops
// following the host's clock and sends its own; the host follows it forward, and world sync carries the
// result back once the guest wakes.
namespace coop::sleep {

constexpr float kMaxHours = 14.0f;      // no bed sleeps longer; a bigger lead is not a sleep
constexpr double kFastForward = 0.2;    // game hours per real second; the normal day runs at about 0.01
constexpr double kWakeHold = 2.0;       // seconds the sleeper keeps its own clock after the fast-forward stops

// How far `sleeper` is ahead of `host` on the 24-hour dial; 0 when it is behind, level or implausibly far.
inline float HoursAhead(float host, float sleeper) {
    float ahead = std::fmod(sleeper - host + 48.0f, 24.0f);
    return ahead > 0.0f && ahead <= kMaxHours ? ahead : 0.0f;
}

// The local clock moved from `before` to `after` in `seconds` much faster than the day cycle runs.
inline bool FastForwarding(float before, float after, double seconds) {
    if (!(seconds > 0.0)) return false;
    float ahead = HoursAhead(before, after);
    return ahead > 0.0f && ahead / seconds > kFastForward;
}

// Setting a clock earlier than it reads starts the next day.
inline bool NextDay(float current, float target) { return target < current; }

} // namespace coop::sleep
