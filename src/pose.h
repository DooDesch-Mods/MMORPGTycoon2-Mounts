#pragma once
// Pose and motion of a rider without game access, so that tests can run them.
// Axes of a character: +x to its left, +y up, +z ahead. Matrices are column major, as in the game.
#include "ride.h"

#include <vector>

namespace mounts {
struct V3 {
    float x = 0, y = 0, z = 0;
};
inline V3 operator+(V3 a, V3 b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
inline V3 operator-(V3 a, V3 b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
inline V3 operator*(V3 a, float f) { return {a.x * f, a.y * f, a.z * f}; }
inline float dot(V3 a, V3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
inline V3 unit(V3 a) {
    const float length = std::sqrt(dot(a, a));
    return length > 1e-6f ? a * (1 / length) : V3{0, 1, 0};
}
struct M3 {
    V3 x{1, 0, 0}, y{0, 1, 0}, z{0, 0, 1};  // columns
};
inline V3 operator*(const M3& m, V3 v) { return m.x * v.x + m.y * v.y + m.z * v.z; }
inline M3 operator*(const M3& a, const M3& b) { return {a * b.x, a * b.y, a * b.z}; }
inline M3 transposed(const M3& m) { return {{m.x.x, m.y.x, m.z.x}, {m.x.y, m.y.y, m.z.y}, {m.x.z, m.y.z, m.z.z}}; }
inline M3 turn_x(float a) { return {{1, 0, 0}, {0, std::cos(a), std::sin(a)}, {0, -std::sin(a), std::cos(a)}}; }
inline M3 turn_y(float a) { return {{std::cos(a), 0, -std::sin(a)}, {0, 1, 0}, {std::sin(a), 0, std::cos(a)}}; }
inline M3 turn_z(float a) { return {{std::cos(a), std::sin(a), 0}, {-std::sin(a), std::cos(a), 0}, {0, 0, 1}}; }
inline M3 from_quaternion(const float* q) {
    const float x = q[0], y = q[1], z = q[2], w = q[3];
    return {{1 - 2 * (y * y + z * z), 2 * (x * y + z * w), 2 * (x * z - y * w)},
            {2 * (x * y - z * w), 1 - 2 * (x * x + z * z), 2 * (y * z + x * w)},
            {2 * (x * z + y * w), 2 * (y * z - x * w), 1 - 2 * (x * x + y * y)}};
}
struct M4 {
    float m[16];
};
inline M4 place(const M3& r, V3 p, float scale = 1) {
    return {{r.x.x * scale, r.x.y * scale, r.x.z * scale, 0, r.y.x * scale, r.y.y * scale, r.y.z * scale, 0,
             r.z.x * scale, r.z.y * scale, r.z.z * scale, 0, p.x, p.y, p.z, 1}};
}
inline V3 direction(const M4& t, V3 v) {
    return {t.m[0] * v.x + t.m[4] * v.y + t.m[8] * v.z, t.m[1] * v.x + t.m[5] * v.y + t.m[9] * v.z, t.m[2] * v.x + t.m[6] * v.y + t.m[10] * v.z};
}
inline V3 point(const M4& t, V3 v) { return direction(t, v) + V3{t.m[12], t.m[13], t.m[14]}; }

// Follows a target with the given time constant, at any frame rate.
inline float follow(float now, float target, float dt, float time) { return now + (target - now) * (1 - std::exp(-dt / time)); }
inline float wrap(float angle) { return std::remainder(angle, 6.2831853f); }
inline float smooth(float t) { return t * t * (3 - 2 * t); }

constexpr float mount_time = 0.42f, drop_time = 0.3f;

// What a rider and the animal remember from one update to the next.
struct Motion {
    bool started = false;
    V3 last{};
    float yaw = 0, slope = 0, lean = 0, nod = 0;
    float bob = 0, bob_speed = 0;  // height of the rider above the saddle
    float saddle = 0;              // height of the saddle above the ground
    float age = 0;                 // time since mounting
    float drop = 0;                // time left of the jump to the ground
    float stride = 0;              // time since the last hoof dust
    V3 aside{};                    // way from the walking line to the lane of the rider
};
inline void travel(Motion& m, V3 position, float yaw, float dt) {
    if (!m.started) {
        m = {};
        m.started = true;
        m.last = position;
        m.yaw = yaw;
    }
    if (!(dt > 0)) return;
    dt = std::min(dt, 0.1f);
    const V3 step = position - m.last;
    m.last = position;
    const float flat = std::hypot(step.x, step.z);
    if (flat > 1e-3f && flat < 20) m.slope = follow(m.slope, std::clamp(std::atan2(step.y, flat), -0.6f, 0.6f), dt, 0.22f);
    const float turned = wrap(yaw - m.yaw) * (1 - std::exp(-dt / 0.13f));
    m.yaw = wrap(m.yaw + turned);
    m.lean = follow(m.lean, std::clamp(-0.09f * turned / dt, -0.26f, 0.26f), dt, 0.14f);
    m.age += dt;
    m.stride += dt;
}
// Characters on the same way walk on the same line. Each rider keeps a lane of their own beside it, and returns to the
// line before the trip ends.
constexpr float lane_width = 1.5f, widest_lane = 2.5f, rider_gap = 2.4f, rider_length = 3.4f;
inline float lane(uint64_t uid) { return (float((uid * 0x9e3779b97f4a7c15ull) >> 40) / float(1 << 24) * 2 - 1) * lane_width; }
inline float trip_end(float distance) { return std::clamp((distance - 2) / 8, 0.f, 1.f); }
// Another rider, seen from the walking line of this one.
struct Neighbor {
    float ahead, aside;
    bool oncoming, after;  // rides the other way; comes after this rider in a fixed order
};
// Leaves the lane as far as a rider next to this one needs. Two riders on the same spot part by the fixed order, and
// oncoming ones both keep to the same hand.
inline float make_way(float lane, float now, const std::vector<Neighbor>& others) {
    float way = lane;
    for (const auto& other : others) {
        if (std::fabs(other.ahead) > rider_length || std::fabs(way - other.aside) >= rider_gap) continue;
        const float apart = now - other.aside;
        const bool up = std::fabs(apart) > 0.2f ? apart > 0 : other.oncoming || other.after;
        way = other.aside + (up ? rider_gap : -rider_gap);
    }
    return std::clamp(way, -widest_lane, widest_lane);
}
inline V3 beside(float yaw, float way) { return {std::cos(yaw) * way, 0, -std::sin(yaw) * way}; }
inline M3 ground(const Motion& m) { return turn_y(m.yaw) * turn_x(-m.slope) * turn_z(m.lean); }
// The animal pops up a little too large and settles.
inline float pop(const Motion& m) {
    const float t = std::clamp(m.age / 0.32f, 0.f, 1.f) - 1;
    return std::max(0.15f, 1 + 2.7f * t * t * t + 1.7f * t * t);
}

// Directions of the torso bone while the animal is level, in the middle of its run.
constexpr V3 bone_ahead{-0.086f, 0.996f, -0.005f}, bone_up{0.015f, -0.004f, -1};

struct Pose {
    M3 turn;
    V3 at;
    float lean = 0, arms = 0, head = 0, legs = 0;  // radians
};
// `torso` is the matrix of the animal's torso bone in the current step of its gait.
inline Pose ride_pose(Motion& m, const Seat& seat, const M4& torso, float dt) {
    dt = std::clamp(dt, 0.f, 0.1f);
    const M3 body = transposed(ground(m));
    const V3 ahead = unit(body * direction(torso, bone_ahead));
    const V3 up = unit(body * direction(torso, bone_up));
    const float gait = std::atan2(-ahead.y, ahead.z), roll = std::atan2(-up.x, up.y);
    const V3 saddle = point(torso, {seat.at[0], seat.at[1], seat.at[2]});
    const float height = saddle.y - m.last.y;

    // The rider hangs on the saddle by a spring, so that a bound lifts them a little and the landing presses them down.
    if (m.age <= mount_time) m.bob = m.bob_speed = 0;
    else if (dt > 0) {
        m.bob -= height - m.saddle;
        const int steps = std::max(1, int(std::ceil(dt / 0.01f)));
        for (int i = 0; i < steps; ++i) {
            m.bob_speed -= (900 * m.bob + 34 * m.bob_speed) * dt / float(steps);
            m.bob += m.bob_speed * dt / float(steps);
        }
        m.bob = std::clamp(m.bob, -0.03f, 0.09f);
    }
    m.saddle = height;
    m.nod = follow(m.nod, gait, dt, 0.1f);

    const float tilt = seat.pitch + 0.55f * gait - 0.6f * m.slope;
    Pose pose;
    pose.turn = turn_y(m.yaw) * turn_z(1.2f * m.lean + 0.5f * roll) * turn_x(tilt);
    pose.lean = 0.23f + 0.7f * (m.nod - gait) + 0.3f * m.slope;
    pose.arms = 0.9f - 0.9f * gait;
    pose.head = -0.6f * tilt;
    pose.legs = seat.legs;
    pose.at = saddle + V3{0, m.bob, 0};
    if (m.age < mount_time) {
        const float t = m.age / mount_time, arc = std::sin(3.1415927f * t);
        const float rise = 1 - (1 - t) * (1 - t);
        pose.at = m.last + V3{0, 0.36f, 0} + (saddle - m.last - V3{0, 0.36f, 0}) * rise + V3{0, 0.5f * arc, 0};
        pose.legs = 0.1f + (seat.legs - 0.1f) * smooth(t);
        pose.arms += 1.5f * arc;
        pose.lean -= 0.25f * arc;
    }
    return pose;
}
// Height of a character that jumps off, above the ground.
inline float drop_height(const Motion& m) {
    const float t = 1 - std::clamp(m.drop / drop_time, 0.f, 1.f);
    return m.saddle * (1 - t * t);
}

// Rest pose of the humanoid skeleton, read from the game.
struct Bones {
    std::vector<M4> rest;   // local matrices
    std::vector<M3> world;  // rotation of each bone in the rest pose
    int torso = -1, torso_parent = -1, head = -1, arm[2]{-1, -1}, leg[2]{-1, -1};
    bool complete() const { return torso >= 0 && torso_parent >= 0 && head >= 0 && arm[0] >= 0 && arm[1] >= 0 && leg[0] >= 0 && leg[1] >= 0; }
};
constexpr float hip_length = 0.306f, hip_height = 0.07f;
inline M3 leg_turn(float side, float angle) { return turn_z(side * angle) * turn_x(-(0.35f + 0.22f * angle)); }
// Writes the local matrices. The origin of the pose is the point where the rider touches the saddle.
inline void write_pose(const Bones& bones, const Pose& pose, M4* locals) {
    std::copy(bones.rest.begin(), bones.rest.end(), locals);
    const auto set = [&](int bone, const M3& parent, const M3& wanted) {
        const M4& rest = bones.rest[size_t(bone)];
        locals[bone] = place(transposed(parent) * wanted * bones.world[size_t(bone)], {rest.m[12], rest.m[13], rest.m[14]});
    };
    const M3 trunk = turn_x(pose.lean), &base = bones.world[size_t(bones.torso_parent)];
    set(bones.torso, base, trunk);
    const V3 at = transposed(base) * (V3{0, hip_height, 0} + trunk * V3{0, hip_length, 0});
    locals[bones.torso].m[12] = at.x;
    locals[bones.torso].m[13] = at.y;
    locals[bones.torso].m[14] = at.z;
    const M3 parent = trunk * bones.world[size_t(bones.torso)];
    set(bones.head, parent, turn_x(pose.head));
    for (int i = 0; i < 2; ++i) {
        const float side = i ? 1.f : -1.f;
        set(bones.leg[i], parent, leg_turn(side, pose.legs));
        set(bones.arm[i], parent, turn_y(0.25f * side) * turn_x(-pose.arms));
    }
}
}
