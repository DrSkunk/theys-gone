#pragma once

#include <cmath>

namespace coop::regroup {

// cm. No vehicle covers this between two state packets, so a longer step is a fast travel or teleport.
constexpr float kJump = 20000.f;
// cm. A guest this close to the host's arrival already is together with them.
constexpr float kTogether = 6000.f;
// cm. Only a guest this close to where the host left travelled with them; one roaming elsewhere stays.
constexpr float kWith = 40000.f;
// s. The host must stay at its destination this long; travel moves it once more when the ground loads.
constexpr double kSettle = 1.5;
// s. A jump this soon after the host died is its respawn; the guest stays where it fights.
constexpr double kRespawn = 30;
// s. A follow the guest could not start in this time (menu, loading) is dropped.
constexpr double kExpire = 60;

struct Point {
    float x = 0, y = 0, z = 0;
};

inline float Horizontal(const Point& a, const Point& b) {
    return std::hypot(a.x - b.x, a.y - b.y);
}

// Watches the host's absolute positions for a fast travel or teleport the guest should follow.
class Tracker {
public:
    void Reset() { *this = {}; }

    // Each accepted host state, in order.
    void Observe(const Point& at, bool hasPawn, bool alive, double now) {
        if (!hasPawn) {
            known_ = false;
            return;
        }
        if (!alive) {
            diedAt_ = now;
            pending_ = false;
        }
        if (known_ && alive && Horizontal(target_, at) > kJump) {
            if (now - diedAt_ < kRespawn) {
                respawns_++;
            } else {
                if (!pending_) from_ = target_;
                pending_ = true;
                since_ = now;
            }
        }
        target_ = at;
        known_ = true;
    }

    // A follow whose destination has held for kSettle; `guest` is the guest's absolute position.
    enum class Step { none, wait, together, apart, follow, expired };
    Step Poll(const Point& guest, double now) {
        if (!pending_) return Step::none;
        if (now - since_ > kExpire) {
            pending_ = false;
            return Step::expired;
        }
        if (now - since_ < kSettle) return Step::wait;
        pending_ = false;
        if (Horizontal(guest, target_) <= kTogether) return Step::together;
        return Horizontal(guest, from_) <= kWith ? Step::follow : Step::apart;
    }

    bool Pending() const { return pending_; }
    const Point& Target() const { return target_; }
    const Point& From() const { return from_; }
    int Respawns() const { return respawns_; }

private:
    Point target_{}, from_{};
    bool known_ = false, pending_ = false;
    double since_ = 0, diedAt_ = -1e9;
    int respawns_ = 0;
};

} // namespace coop::regroup
