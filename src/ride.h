#pragma once
// Rules of a ride without game access, so that tests can run them.
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace mounts {
// Measured on the animal by tools/generate_seats.py, in the space of its torso bone.
struct Seat {
    std::string_view name;
    float at[3];  // where the rider touches the back
    float pitch;  // tilt of the rider, positive leans ahead
    float legs;   // angle between the legs and the vertical
};
inline constexpr Seat seats[] = {
#include "seats.inc"
};
inline const Seat* find_seat(std::string_view name) {
    const auto found = std::find_if(std::begin(seats), std::end(seats), [&](const Seat& s) { return s.name == name; });
    return found == std::end(seats) ? nullptr : found;
}
// "costumes/bear/torso.vmb" belongs to the costume "bear".
inline std::string costume_of(std::string_view model) {
    constexpr std::string_view folder = "costumes/";
    if (!model.starts_with(folder)) return {};
    model.remove_prefix(folder.size());
    const auto end = model.find('/');
    return end == std::string_view::npos ? std::string() : std::string(model.substr(0, end));
}
// The same character keeps the same animal while the list of animals stays the same.
inline const Seat* choose(const std::vector<const Seat*>& stable, uint64_t uid) {
    if (stable.empty()) return nullptr;
    uid ^= uid >> 33;
    uid *= 0xff51afd7ed558ccdull;
    uid ^= uid >> 33;
    return stable[size_t(uid % stable.size())];
}
struct Rules {
    bool enabled = true;
    float multiplier = 1.8f;
    int level = 3;
    float distance = 40;
};
struct Sample {
    bool able = false;  // alive, on the open map, out of combat and not on a flight path or vehicle
    bool moving = false;
    int level = 0;
    float distance = 0;  // to the end of the trip
};
// A rider stays in the saddle to the end of a trip; the distance only decides when to mount.
inline bool wants_mount(const Sample& s, const Rules& r, bool mounted) {
    return r.enabled && s.able && s.moving && s.level >= r.level && (mounted || s.distance >= r.distance);
}
struct Waypoint {
    float duration = 0, timer = 0;
};
// The game places a character at lerp(start, end, timer / duration). Scaling both keeps the position.
inline Waypoint retime(Waypoint now, float length, float speed) {
    if (!(now.duration > 0) || !(length > 0) || !(speed > 0)) return now;
    const float wanted = length / speed;
    if (!std::isfinite(wanted) || std::fabs(wanted - now.duration) <= now.duration * 1e-3f) return now;
    return {wanted, now.timer * (wanted / now.duration)};
}
}
