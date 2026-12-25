// Characters ride monsters on long trips. The game already has a ride for flight paths; this plugin
// enters it for characters on the ground, with a four-legged animal and a seat on its back.
#include "mt2fw/plugin.h"
#include "native_routes.h"
#include "hunt.h"
#include "pose.h"
#include <windows.h>
#include <bcrypt.h>
#include <atomic>
#include <cstring>
#include <deque>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <random>
#include <set>
#include <stdexcept>
#include <unordered_map>
#include <nlohmann/json.hpp>

namespace mounts {
namespace {
using Json = nlohmann::json;
constexpr const char* mod_id = "doodesch.mounts";
constexpr const char* zone_window = "zone.general";
constexpr const char* checkbox = "hunting_ground";
constexpr const char *way_button = "tamed_by", *chance_button = "chance";
constexpr const char *quest_tab = "npc.quests", *reward_row = "mount";
constexpr const char* target_name = "character.update.3a4e50";

// Layout of MT2.exe, Steam build 26719430.
namespace game {
constexpr uintptr_t toon_vtable = 0x174b230;
// The game tells every character that took part in a kill: (character, monster).
constexpr uintptr_t defeated_monster = 0x3f0d60, defeated_slot = toon_vtable + 0x418;
constexpr size_t monster_zone = 0x8d0, monster_zone_link = 0x8d8, zone_kills_today = 0x574, zone_days = 0x5d0, zone_day_count = 0x5d8;
constexpr uintptr_t string_assign = 0x11cb680, remove_mount = 0x3a2270, set_animation = 0x34d30;
constexpr uintptr_t evaluate = 0x3b0c0;  // skeleton instance: local to world matrices
constexpr uintptr_t effect_load = 0x17e620, effect_manager = 0x50e7f0, effect_spawn = 0x189b90, effect_done = 0x188960, effect_remove = 0x189cc0;
constexpr uintptr_t current_map = 0xb40190, terrain_height = 0x32ec10;
struct Pin {
    uintptr_t rva;
    size_t length;
    const char* sha256;
};
constexpr Pin pins[] = {
    {defeated_monster, 704, "f339c6e1f06a1f31adcfa841910fbf86916f530529e0b93d27a7279c28b1ac36"},
    {remove_mount, 43, "222ddbc6715074519fcc607264b5a52823a0785e6fdd781d9bfc351b4970cc17"},
    {set_animation, 78, "4fd3cb3a2127c32be6108532b749dce330743023b2bb0425b307aebf59f6e4f7"},
    {evaluate, 4575, "d1d5764a2a200c675c4a7b2d0160a45109dba6969a1c07ff57ccab3126f6a684"},
    {effect_load, 1885, "0867a853c3025567c7add0bf7dadb23bdc4f34faccd523aadab99db10f1ba88c"},
    {effect_manager, 119, "c49a300b456027b802e74a84b62b0ff87ec474488288e5269e09271f07a8c0f2"},
    {effect_spawn, 292, "9a4688ec0d6dfb6a8e391e3373964647d00bc141070002b8e75e6a303aeab2d0"},
    {effect_done, 555, "e9ce24579accf30fd6b0978022533e896952b129830293f125d2ff07dadf5290"},
    {current_map, 277, "c64215a56c45f31af832823d94e82be13f9c77b286c6d7953f0283130ddc52cf"},
    {terrain_height, 47, "9951307543ab6383ba615cd02bffcdf2b1413a66091378db2a5a5a1d474d7a1f"},
    {effect_remove, 110, "a6284cc9525282e228b2048026983913e121d908ef6de43ac9c83d51847377c9"},
};
enum Field : size_t {
    uid = 0x18, rotation = 0x100, position = 0x110, shard = 0x170, destination = 0x230, waypoint_start = 0x244, waypoint_end = 0x250,
    waypoint_duration = 0x260, waypoint_timer = 0x264, detailed = 0x1c0, has_destination = 0x269, allow_movement = 0x26a,
    move_factor = 0x270, building = 0x338, speed = 0x364, pace = 0x470, travel_flags = 0x478, on_flight = 0x47d,
    waiting = 0x47f, type = 0x498, dead = 0x4ac, mount_name = 0x608, mount = 0x628, saddle = 0x630,
    player_controlled = 0x6c1, player_controlled_2 = 0x6c2, actor = 0x6f0, level = 0x6f8, action = 0x7fc, combat = 0x804, visible = 0x808,
    logged_in = 0x825, alive_state = 0x848, party = 0x950,
};
constexpr size_t type_speed = 0x120, type_destroyed = 0x490, shard_type = 0x48;
constexpr size_t party_members = 0x530, party_count = 0x540, member_toon = 0x18;
constexpr int no_action = 0xd;
// Quests of a character, one row for each quest giver.
constexpr size_t quest_rows = 0xaf8, quest_count = 0xb00, row_quest = 0x98, row_quest_link = 0xa0, row_defeated = 0xa8;
constexpr size_t quest_action = 0x78, quest_needed = 0x7c, quest_target = 0xf0, quest_target_link = 0xf8;
// actor -> model -> skeleton instance -> skeleton -> bones
constexpr size_t type_model = 0x498, model_skeleton = 0x40;
constexpr size_t locals = 0x08, worlds = 0x18, root = 0x20, bone_count = 0xb0, dirty = 0xe5;
constexpr size_t skeleton_bones = 0x68, bone_rest = 0x20, bone_index = 0x8c, bone_parent = 0x90;
constexpr size_t effect_position = 0x18, effect_stop = 0x60;
// Rotation, position, scale and the flag that rebuilds the cached matrix.
struct Transform {
    float rotation[4], position[3], scale[3];
    uint8_t changed;
};
// The part of a libstdc++ std::string that a function reads from a const reference.
struct String {
    const char* data;
    size_t size;
    char local[16]{};
    explicit String(std::string_view text) : data(text.data()), size(text.size()) {}
};
}
template <class T> T& at(void* object, size_t offset) { return *reinterpret_cast<T*>(static_cast<char*>(object) + offset); }

using Update = void (*)(void*, float);
using Defeated = void (*)(void*, void*);
using Assign = void* (*)(void*, const game::String*);
using RemoveMount = void (*)(void*);
using SetAnimation = bool (*)(void*, const game::String*);
using Evaluate = void (*)(void*);
// A counted reference to an effect file.
struct EffectFile {
    void* vtable = nullptr;
    void* prototype = nullptr;
};
using LoadEffect = void* (*)(EffectFile*, const game::String*);
using EffectManager = void* (*)(void*);
using SpawnEffect = void* (*)(void*, EffectFile*, void*);
using EffectDone = bool (*)(void*);
using RemoveEffect = void (*)(void*, void*);

const MT2FW_Host* host = nullptr;
MT2FW_MT2_RoutesV1 routes{};
uint64_t tokens[4]{};
bool hooked = false;
uintptr_t image = 0;
Update original = nullptr;
std::atomic<bool> riding_allowed{false};
std::atomic<uint64_t> last_update{0}, effects_spawned{0};
std::atomic<float> camera_x{0}, camera_y{0}, camera_z{0};
constexpr float dust_range = 60;

struct Ride {
    uint64_t uid = 0, seen = 0;
    bool wants = false, mounted = false;
    const Seat* seat = nullptr;
    const Seat* prize = nullptr;  // the animal this character has hunted
    bool tamed = false;      // has just won the animal and rides it home, however short the way
    Motion motion{};
};
std::mutex gate;  // guards everything down to the messages
std::unordered_map<void*, Ride> rides;
std::vector<const Seat*> stable;
Rules rules;
struct Ground {
    const Seat* seat = nullptr;
    Terms terms;
};
std::unordered_map<uint64_t, Ground> grounds;  // hunting grounds by zone
std::unordered_map<uint64_t, Tally> tallies;   // kills by zone
std::mt19937_64 dice{std::random_device{}()};
Owners owners;
bool owners_changed = false;
#ifdef MOUNTS_LAB
bool stage_on = false;  // a staged picture is being taken
std::atomic<void*> lab_zone{nullptr};  // some zone, to open its dialog in a test
#endif
size_t marked_count = 0;  // without a hunting ground every experienced character rides
uint64_t mounted_total = 0, actors = 0, longest_trip = 0;
int highest_level = 0;
std::set<DWORD> threads;
std::deque<std::pair<const char*, std::string>> messages;

// Used by the character update only.
struct Effect {
    void* manager = nullptr;
    void* instance = nullptr;
    uint64_t born = 0;
};
std::vector<Effect> effects;
std::unordered_map<void*, Bones> skeletons;
EffectFile puff_file, step_file, tame_file;
bool effects_ready = false;
uint64_t next_sweep = 0;

// Used on the framework's callback thread only.
std::set<std::string> known_types;
uint64_t next_check = 0, next_scan = 0, next_report = 0;
bool world_open = false, saved_read = false, zones_wanted = false, checkbox_added = false, reward_added = false, kills_watched = false;
Json world_epoch;  // part of every handle
struct Zone {
    uint64_t uid = 0;
    std::string name, monster;
    const Seat* seat = nullptr;
    int level = 0;
};
std::vector<Zone> zones;
Marked marked;  // zones the player has chosen
std::map<std::pair<int, int>, std::pair<std::string, const Seat*>> monsters;  // by kind and index
uint64_t next_zones = 0, next_save = 0, next_reward = 0;
std::string shown_giver, reward_failure;     // the quest giver whose Quests tab is open
std::pair<std::string, std::string> reward;  // quest giver and text
std::string last_failure;

Json request(const char* operation, const Json& arguments) {
    static std::vector<char> output(4 * 1024 * 1024);
    const auto encoded = arguments.dump();
    const auto length = host->request(host->context, operation, encoded.c_str(), output.data(), output.size());
    if (!length || length > output.size()) throw std::runtime_error(std::string("No framework response for ") + operation);
    const auto response = Json::parse(output.data(), output.data() + length - 1);
    if (!response.value("ok", false)) throw std::runtime_error(std::string(operation) + ": " + response.value("error", std::string("failed")));
    return response.at("result");
}
void log(const char* level, const std::string& message) {
    try {
        request("log", {{"level", level}, {"message", message}});
    } catch (const std::exception& error) {
        OutputDebugStringA(("error: Mounts: " + message + "; log failed: " + error.what() + "\n").c_str());
    }
}
// A cause that repeats every update is written once.
void failure(const std::string& cause) {
    if (cause == last_failure) return;
    last_failure = cause;
    log("error", cause);
}
void later(const char* level, std::string message) {
    if (messages.size() < 64) messages.emplace_back(level, std::move(message));
}

float flat_distance(const float* a, const float* b) { return std::hypot(a[0] - b[0], a[2] - b[2]); }

Sample sample(void* toon) {
    Sample s;
    void* const type = at<void*>(toon, game::type);
    void* const shard = at<void*>(toon, game::shard);
    bool traveling = false;  // flight path, vehicle, teleporter, depot path, door
    for (size_t i = 0; i < 7; ++i) traveling |= at<uint8_t>(toon, game::travel_flags + i) != 0;
    s.able = type && shard && !at<uint8_t>(type, game::type_destroyed) && at<int32_t>(shard, game::shard_type) == 0 && !traveling &&
             at<uint8_t>(toon, game::logged_in) && !at<void*>(toon, game::building) && !at<uint8_t>(toon, game::dead) &&
             at<int32_t>(toon, game::alive_state) == 0 && !(at<float>(toon, game::combat) > 0) &&
             at<int32_t>(toon, game::action) == game::no_action && !at<uint8_t>(toon, game::player_controlled) &&
             !at<uint8_t>(toon, game::player_controlled_2);
    s.moving = at<uint8_t>(toon, game::has_destination) && at<uint8_t>(toon, game::allow_movement) &&
               at<float>(toon, game::move_factor) > 0 && !at<uint8_t>(toon, game::waiting);
    s.level = at<int32_t>(toon, game::level);
    s.distance = flat_distance(&at<float>(toon, game::position), &at<float>(toon, game::destination));
    return s;
}
void set_speed(void* toon, float speed) {
    at<float>(toon, game::speed) = speed;
    const Waypoint now{at<float>(toon, game::waypoint_duration), at<float>(toon, game::waypoint_timer)};
    const auto next = retime(now, flat_distance(&at<float>(toon, game::waypoint_start), &at<float>(toon, game::waypoint_end)),
                             speed * at<float>(toon, game::pace));
    at<float>(toon, game::waypoint_duration) = next.duration;
    at<float>(toon, game::waypoint_timer) = next.timer;
}
void animate(void* mount, const char* name) {
    const game::String text(name);
    if (!reinterpret_cast<SetAnimation>(image + game::set_animation)(mount, &text))
        later("warn", std::string("The mount has no animation ") + name);
}

// Dust under the animals. The game keeps an effect until its owner removes it.
void spawn(EffectFile& file, void* shard, V3 position) {
    const V3 away = position - V3{camera_x, camera_y, camera_z};
    if (!effects_ready || effects.size() >= 80 || dot(away, away) > dust_range * dust_range) return;
    void* const manager = reinterpret_cast<EffectManager>(image + game::effect_manager)(shard);
    if (!manager) return;
    void* const effect = reinterpret_cast<SpawnEffect>(image + game::effect_spawn)(manager, &file, shard);
    if (!effect) return;
    at<V3>(effect, game::effect_position) = position;
    effects.push_back({manager, effect, GetTickCount64()});
    ++effects_spawned;
}
void sweep_effects() {
    const auto now = GetTickCount64();
    std::erase_if(effects, [&](const Effect& effect) {
        const auto age = now - effect.born;
        if (age < 300) return false;
        at<uint8_t>(effect.instance, game::effect_stop) = 1;
        if (age < 5000 && !reinterpret_cast<EffectDone>(image + game::effect_done)(effect.instance)) return false;
        reinterpret_cast<RemoveEffect>(image + game::effect_remove)(effect.manager, effect.instance);
        return true;
    });
}

void* skeleton_of(void* model) { return model ? at<void*>(model, game::model_skeleton) : nullptr; }
void place_skeleton(void* skeleton, const M4& root) {
    at<M4>(skeleton, game::root) = root;
    at<uint8_t>(skeleton, game::dirty) = 1;
    reinterpret_cast<Evaluate>(image + game::evaluate)(skeleton);
}
std::string_view bone_name(void* bone) { return {at<const char*>(bone, 0), at<size_t>(bone, 8)}; }
const Bones& bones_of(void* skeleton) {
    void* const definition = at<void*>(skeleton, 0);
    const auto [entry, added] = skeletons.try_emplace(definition);
    Bones& bones = entry->second;
    if (!added) return bones;
    void** const list = at<void**>(definition, game::skeleton_bones);
    const auto count = at<int32_t>(skeleton, game::bone_count);
    for (int32_t i = 0; i < count; ++i) {
        const auto& rest = at<game::Transform>(list[i], game::bone_rest);
        const M3 turn = from_quaternion(rest.rotation);
        void* const parent = at<void*>(list[i], game::bone_parent);
        const int32_t above = parent ? at<int32_t>(parent, game::bone_index) : -1;
        bones.rest.push_back(place(turn, {rest.position[0], rest.position[1], rest.position[2]}));
        bones.world.push_back(above >= 0 && above < i ? bones.world[size_t(above)] * turn : turn);
        const auto name = bone_name(list[i]);
        if (name == "torso") bones.torso = i, bones.torso_parent = above;
        else if (name == "head") bones.head = i;
        else if (name == "armleft") bones.arm[0] = i;
        else if (name == "armright") bones.arm[1] = i;
        else if (name == "legleft") bones.leg[0] = i;
        else if (name == "legright") bones.leg[1] = i;
    }
    if (!bones.complete()) later("info", "A character without arms and legs keeps the pose of the game");
    return bones;
}
float terrain_height(V3 p) {
    void* const map = reinterpret_cast<void* (*)()>(image + game::current_map)();
    return map ? reinterpret_cast<float (*)(void*, const V3*)>(image + game::terrain_height)(map, &p) : p.y;
}
V3 position_of(void* toon) { return at<V3>(toon, game::position); }
float yaw_of(void* toon) {
    const V3 ahead = from_quaternion(&at<float>(toon, game::rotation)).z;
    return std::atan2(ahead.x, ahead.z);
}

// Riders in view and where they were drawn last. Only the character update uses them.
struct Spot {
    uint64_t uid, seen;
    V3 at;
    float yaw;
};
std::vector<Spot> spots;
// Way from the walking line to the place beside it where this rider has room.
float find_room(uint64_t uid, V3 line, float yaw, float now) {
    static std::vector<Neighbor> others;
    others.clear();
    const auto time = GetTickCount64();
    std::erase_if(spots, [&](const Spot& spot) { return time - spot.seen > 300; });
    const V3 side = beside(yaw, 1), ahead{std::sin(yaw), 0, std::cos(yaw)};
    for (const auto& spot : spots) {
        const V3 way = spot.at - line;
        if (spot.uid != uid && std::fabs(way.y) < 3) others.push_back({dot(way, ahead), dot(way, side), std::cos(spot.yaw - yaw) < 0, uid > spot.uid});
    }
    return make_way(lane(uid), now, others);
}
void take_room(uint64_t uid, V3 at, float yaw) {
    const Spot spot{uid, GetTickCount64(), at, yaw};
    const auto own = std::find_if(spots.begin(), spots.end(), [&](const Spot& other) { return other.uid == uid; });
    if (own == spots.end()) spots.push_back(spot);
    else *own = spot;
}

// Replaces the pose that the game has just given to the rider and the animal.
void pose_ride(void* toon, Ride& ride, float dt) {
    void* const mount = at<void*>(toon, game::mount);
    void* const actor = at<void*>(toon, game::actor);
    void* const animal = mount ? skeleton_of(at<void*>(mount, game::type_model)) : nullptr;
    void* const rider = actor ? skeleton_of(at<void*>(actor, 0)) : nullptr;
    if (!animal || !rider) return;
    auto& motion = ride.motion;
    void* const shard = at<void*>(toon, game::shard);
    if (!motion.started) {
        spawn(ride.tamed ? tame_file : puff_file, shard, position_of(toon) + V3{0, 0.5f, 0});
        ride.tamed = false;
    }
    const V3 line = position_of(toon);
    const float yaw = yaw_of(toon);
#ifdef MOUNTS_LAB
    const bool posed = stage_on;
#else
    const bool posed = false;
#endif
    if (!motion.started) motion.aside = {};
    const float distance = flat_distance(&at<float>(toon, game::position), &at<float>(toon, game::destination));
    const V3 wanted = posed ? V3{} : beside(yaw, find_room(ride.uid, line, yaw, dot(motion.aside, beside(yaw, 1))) * trip_end(distance));
    motion.aside.x = follow(motion.aside.x, wanted.x, dt, 0.5f);
    motion.aside.z = follow(motion.aside.z, wanted.z, dt, 0.5f);
    // A bridge is higher than the terrain, so only the difference between the lane and the line counts.
    motion.aside.y = std::clamp(terrain_height(line + V3{motion.aside.x, 0, motion.aside.z}) - terrain_height(line), -1.f, 1.f);
    travel(motion, line + motion.aside, yaw, dt);
    take_room(ride.uid, motion.last, yaw);
    place_skeleton(animal, place(ground(motion), motion.last, pop(motion)));

    const auto& frame = bones_of(animal);
    if (frame.torso < 0) return;
    const auto pose = ride_pose(motion, *ride.seat, at<M4*>(animal, game::worlds)[frame.torso], dt);
    const auto& bones = bones_of(rider);
    if (bones.complete()) write_pose(bones, pose, at<M4*>(rider, game::locals));
    place_skeleton(rider, place(pose.turn, pose.at));
    if (motion.age > mount_time && motion.stride > 0.31f) {
        motion.stride = 0;
        spawn(step_file, shard, motion.last + V3{0, 0.15f, 0});
    }
}
// The jump off the animal after a ride.
void pose_drop(void* toon, Motion& motion, float dt) {
    void* const actor = at<void*>(toon, game::actor);
    void* const rider = actor ? skeleton_of(at<void*>(actor, 0)) : nullptr;
    motion.drop = rider && at<uint8_t>(toon, game::detailed) && at<uint8_t>(toon, game::visible) && !at<void*>(toon, game::mount)
                      ? std::max(0.f, motion.drop - std::clamp(dt, 0.f, 0.1f))
                      : 0;
    if (!rider) return;
    place_skeleton(rider, place(from_quaternion(&at<float>(toon, game::rotation)), position_of(toon) + motion.aside * (motion.drop / drop_time) + V3{0, motion.drop > 0 ? drop_height(motion) : 0, 0}));
}

// The game clears the first word of a link when the object behind it is gone.
void* linked(void* object, size_t field, size_t link) {
    void* const proxy = at<void*>(object, link);
    return proxy && at<void*>(proxy, 0) ? at<void*>(object, field) : nullptr;
}
// Counts the kill, and gives the animal of a hunting ground to a lucky character. After a hunt quest the character
// still has to report to the quest giver, and rides there.
void on_defeated(void* toon, void* monster) {
    const auto forward = reinterpret_cast<Defeated>(image + game::defeated_monster);
    void* const zone = linked(monster, game::monster_zone, game::monster_zone_link);
    if (!zone || !riding_allowed) return forward(toon, monster);
    // The count of a finished hunt stays until the character reports, so only the kill that completes it may win.
    // This looks before the call, because a kill can end in a new level, and that removes the quests.
    bool finished = false;
    void** const rows = at<void**>(toon, game::quest_rows);
    const auto count = at<int32_t>(toon, game::quest_count);
    for (int32_t i = 0; rows && i < count; ++i) {
        void* const quest = rows[i] ? linked(rows[i], game::row_quest, game::row_quest_link) : nullptr;
        if (!quest || linked(quest, game::quest_target, game::quest_target_link) != zone) continue;
        const auto action = at<int32_t>(quest, game::quest_action), needed = at<int32_t>(quest, game::quest_needed), defeated = at<int32_t>(rows[i], game::row_defeated);
        finished |= !hunt_done(action, needed, defeated) && hunt_done(action, needed, defeated + 1);
    }
    forward(toon, monster);

    const auto uid = at<uint64_t>(toon, game::uid);
    std::lock_guard lock(gate);
    if (owners.contains(uid)) return;
    const auto zone_uid = at<uint64_t>(zone, game::uid);
    const auto* const days = at<const int32_t*>(zone, game::zone_days);
    const auto day_count = at<int32_t>(zone, game::zone_day_count);
    tallies[zone_uid].add(at<int32_t>(zone, game::zone_kills_today), days && day_count > 0 ? days[day_count - 1] : 0);
    const auto ground = grounds.find(zone_uid);
    if (ground == grounds.end()) return;
#ifdef MOUNTS_LAB
    lab_zone = zone;
#endif
    const auto& [seat, terms] = ground->second;
    if (!terms.per_kill && !finished) return;
    if (!wins(terms, std::uniform_real_distribution<double>(0, 1)(dice)) || !tame(owners, uid, seat)) return;
    owners_changed = true;
    if (const auto ride = rides.find(toon); ride != rides.end() && ride->second.uid == uid) ride->second.tamed = true;
    if (owners.size() <= 3) later("info", "Character " + std::to_string(uid) + " tamed " + std::string(seat->name) + (terms.per_kill ? " with a kill" : " with a hunt quest"));
}

// Decides about the ride of one character. A party rides together, because it walks at the pace of its slowest member.
bool decide(void* toon, Ride& ride, const Sample& s) {
    Rules mine = rules;
    if (const auto own = owners.find(ride.uid); own != owners.end()) {
        ride.prize = own->second;
        mine.level = 0;
        if (ride.tamed) mine.distance = 0;
    } else {
        ride.prize = nullptr;
        mine.enabled = mine.enabled && marked_count == 0;
    }
    ride.wants = wants_mount(s, mine, ride.mounted);
    if (!ride.wants) return false;
    void* const party = at<void*>(toon, game::party);
    if (!party) return true;
    void** const members = at<void**>(party, game::party_members);
    const auto count = at<int32_t>(party, game::party_count);
    for (int32_t i = 0; members && i < count; ++i) {
        void* const other = members[i] ? at<void*>(members[i], game::member_toon) : nullptr;
        if (!other || other == toon) continue;
        const auto found = rides.find(other);
        if (found == rides.end() || found->second.uid != at<uint64_t>(other, game::uid) || !found->second.wants) return false;
    }
    return true;
}

// The flight flag and the mount name count only for the original call: elsewhere the game reads them as a
// real flight, and it saves the name with the character.
void update_in_saddle(void* toon, float dt, const Seat& seat) {
    auto& flag = at<uint8_t>(toon, game::on_flight);
    const auto old_flag = flag;
    void* const before = at<void*>(toon, game::mount);
    const auto assign = reinterpret_cast<Assign>(image + game::string_assign);
    void* const name = static_cast<char*>(toon) + game::mount_name;
    std::string old_name;
    if (!before) {
        old_name.assign(at<const char*>(name, 0), at<size_t>(name, 8));
        const game::String wanted(seat.name);
        assign(name, &wanted);
    }
    flag = 1;
    original(toon, dt);
    flag = old_flag;
    if (before) return;
    const game::String restored(old_name);
    assign(name, &restored);
    void* const mount = at<void*>(toon, game::mount);
    if (!mount) return;
    at<game::Transform>(toon, game::saddle) = {{0, 0, 0, 1}, {seat.at[0], seat.at[1], seat.at[2]}, {1, 1, 1}, 1};
    std::lock_guard lock(gate);
    animate(mount, "run");
    if (++actors <= 3)
        later("info", "Character " + std::to_string(at<uint64_t>(toon, game::uid)) + " rides " + std::string(seat.name) + ", level " +
                          std::to_string(at<int32_t>(toon, game::level)));
}

#ifdef MOUNTS_LAB
#include "lab_stage.h"
#endif

void ride_update(void* toon, float dt) {
    const auto now = GetTickCount64();
    const bool allowed = riding_allowed.load() && now - last_update.load() < 5000;
    bool mount_now = false, dismount = false;
    Ride* current = nullptr;  // stays valid: only the character update adds and changes rides
    {
        std::lock_guard lock(gate);
        threads.insert(GetCurrentThreadId());
        const auto s = sample(toon);
        const auto uid = at<uint64_t>(toon, game::uid);
        auto& ride = rides[toon];
        if (ride.uid != uid) ride = {uid};
        ride.seen = now;
        current = &ride;
        highest_level = std::max(highest_level, s.level);
        if (s.able && s.moving) longest_trip = std::max(longest_trip, uint64_t(s.distance));
        const bool ready = allowed && decide(toon, ride, s);
        if (!ride.mounted && ready) {
            ride.seat = ride.prize ? ride.prize : choose(stable, uid);
            mount_now = ride.seat != nullptr;
        }
        dismount = ride.mounted && !ready;
        ride.mounted = (ride.mounted && ready) || mount_now;
        mounted_total += mount_now;
    }
#ifdef MOUNTS_LAB
    if (stage_on) {
        if (stage_update(toon, *current, sample(toon), dt)) return;
        if (stage_mark(toon)) return original(toon, dt);
    }
    struct Hider {
        void* toon;
        ~Hider() {
            if (stage_on && !stage_mark(toon)) stage_hide(toon);
        }
    } const hider{toon};
#endif
    auto& motion = current->motion;
    if (!current->mounted) {
        if (dismount) {
            if (at<void*>(toon, game::mount) && motion.started) {
                motion.drop = drop_time;
                spawn(puff_file, at<void*>(toon, game::shard), position_of(toon) + V3{0, 0.5f, 0});
            }
            motion.started = false;
            // The flight path code owns the actor from here if the character has just boarded one.
            if (!at<uint8_t>(toon, game::travel_flags)) reinterpret_cast<RemoveMount>(image + game::remove_mount)(toon);
            if (void* const type = at<void*>(toon, game::type)) set_speed(toon, at<float>(type, game::type_speed));
        }
        original(toon, dt);
        if (motion.drop > 0) pose_drop(toon, motion, dt);
        return;
    }
    // A rider out of view travels at the same speed without an animal; the game removes the actor itself.
    if (at<uint8_t>(toon, game::detailed) && at<uint8_t>(toon, game::visible)) {
        update_in_saddle(toon, dt, *current->seat);
        pose_ride(toon, *current, dt);
    } else {
        motion.started = false;
        original(toon, dt);
    }
    if (void* const type = at<void*>(toon, game::type)) {
        float multiplier;
        {
            std::lock_guard lock(gate);
            multiplier = rules.multiplier;
        }
        set_speed(toon, at<float>(type, game::type_speed) * multiplier);
    }
}
void detour(void* character, float dt) {
    if (at<uintptr_t>(character, 0) != image + game::toon_vtable) return original(character, dt);
    if (const auto now = GetTickCount64(); now >= next_sweep) {
        next_sweep = now + 50;
        sweep_effects();
    }
    ride_update(character, dt);
}

std::string sha256(const void* data, size_t length) {
    unsigned char hash[32]{};
    const auto status = BCryptHash(BCRYPT_SHA256_ALG_HANDLE, nullptr, 0, static_cast<PUCHAR>(const_cast<void*>(data)), ULONG(length), hash, sizeof hash);
    if (status < 0) throw std::runtime_error("SHA-256 failed: " + std::to_string(status));
    std::string text;
    for (const auto byte : hash) {
        text += "0123456789abcdef"[byte >> 4];
        text += "0123456789abcdef"[byte & 15];
    }
    return text;
}
// The framework names the target only in the supported game build, so the hooked function needs no pin here.
void prepare() {
    image = reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
    for (const auto& pin : game::pins)
        if (sha256(reinterpret_cast<const void*>(image + pin.rva), pin.length) != pin.sha256)
            throw std::runtime_error("This MT2.exe build is not supported, or another mod changed the mount functions. Riding stays off");
    const auto framework = GetModuleHandleW(L"MT2Framework.dll");
    const auto query = framework ? reinterpret_cast<MT2FW_MT2_QueryRoutesFn>(GetProcAddress(framework, "MT2FW_MT2_QueryRoutes")) : nullptr;
    if (!query) throw std::runtime_error("MT2 Mod Framework has no native routes");
    if (const auto result = query(host, MT2FW_MT2_ROUTES_VERSION, &routes, sizeof routes); result != MT2FW_MT2_OK)
        throw std::runtime_error("Native routes refused: " + std::to_string(result));
}
template <class F> F game_files(const char* name) {
    const auto physfs = GetModuleHandleW(L"libphysfs.dll");
    const auto found = physfs ? reinterpret_cast<F>(GetProcAddress(physfs, name)) : nullptr;
    if (!found) throw std::runtime_error(std::string("The game has no ") + name);
    return found;
}
using MountFolder = int (*)(const char*, const char*, int);
std::filesystem::path mod_folder() {
    HMODULE self = nullptr;
    wchar_t path[1024]{};
    if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, reinterpret_cast<LPCWSTR>(&mod_folder), &self) ||
        !GetModuleFileNameW(self, path, 1023))
        throw std::runtime_error("Mod folder unknown: " + std::to_string(GetLastError()));
    return std::filesystem::path(path).parent_path();
}
// The dust effects are files of this mod, which the game reads through its own file system.
void load_effects() {
    if (effects_ready) return;
    const auto folder = (mod_folder() / "data").generic_u8string();
    const auto exists = game_files<int (*)(const char*)>("PHYSFS_exists");
    if (!game_files<MountFolder>("PHYSFS_mount")(reinterpret_cast<const char*>(folder.c_str()), nullptr, 1)) throw std::runtime_error("The game did not open the effects of this mod");
    for (const auto& [name, file] : {std::pair{"effect/mounts_puff.vrt", &puff_file}, std::pair{"effect/mounts_step.vrt", &step_file}, std::pair{"effect/mounts_tame.vrt", &tame_file}}) {
        if (!exists(name)) throw std::runtime_error(std::string("Missing file ") + name);
        const game::String text(name);
        reinterpret_cast<LoadEffect>(image + game::effect_load)(file, &text);
        if (!file->prototype) throw std::runtime_error(std::string("The game did not load ") + name);
    }
    effects_ready = true;
}
void route_step(const char* step, MT2FW_MT2_Result result, const MT2FW_MT2_RouteReceipt& receipt) {
    if (result == MT2FW_MT2_OK) return;
    throw std::runtime_error(std::string("Hook ") + target_name + " " + step + " failed: " + std::to_string(result) +
                             (result == MT2FW_MT2_UNAVAILABLE ? ", update MT2 Mod Framework" : "") + " " + receipt.cause);
}
// Puts a function into the character's table of virtual functions if the expected one is there.
void swap_defeated(void* expected, void* wanted) {
    auto* const slot = reinterpret_cast<void**>(image + game::defeated_slot);
    if (*slot != expected) throw std::runtime_error("Another mod changed the kill function of the characters");
    DWORD old = 0;
    if (!VirtualProtect(slot, sizeof *slot, PAGE_READWRITE, &old)) throw std::runtime_error("Kill function is write protected: " + std::to_string(GetLastError()));
    InterlockedExchangePointer(slot, wanted);
    if (!VirtualProtect(slot, sizeof *slot, old, &old)) log("warn", "Write protection of the kill function stays off: " + std::to_string(GetLastError()));
}
void watch_kills(bool on) {
    if (kills_watched == on) return;
    void* const own = reinterpret_cast<void*>(&on_defeated);
    void* const games = reinterpret_cast<void*>(image + game::defeated_monster);
    swap_defeated(on ? games : own, on ? own : games);
    kills_watched = on;
}
void uninstall() {
    riding_allowed = false;
    try {
        watch_kills(false);
    } catch (const std::exception& error) {
        failure(error.what());
    }
    if (!hooked) return;
    MT2FW_MT2_RouteReceipt receipt{};
    receipt.size = sizeof receipt;
    if (const auto result = routes.hook_remove(routes.context, target_name, &receipt); result != MT2FW_MT2_OK) {
        failure("Hook removal failed: " + std::to_string(result) + " " + receipt.cause);
        return;
    }
    hooked = false;
    log("info", "Riding is off");
}
// Multiplayer checks the character update byte by byte when a session starts, so the hook exists only
// while a singleplayer world is open.
void install() {
    if (!routes.context) prepare();
    try {
        load_effects();
    } catch (const std::exception& error) {
        log("warn", std::string("Riding without dust: ") + error.what());
    }
    MT2FW_MT2_RouteReceipt receipt{};
    receipt.size = sizeof receipt;
    route_step("preparation", routes.hook_prepare(routes.context, target_name, reinterpret_cast<void*>(&detour), &receipt), receipt);
    original = reinterpret_cast<Update>(receipt.trampoline);
    hooked = true;
    if (const auto result = routes.hook_enable(routes.context, target_name, &receipt); result != MT2FW_MT2_OK) {
        const auto failed = receipt;
        uninstall();
        route_step("activation", result, failed);
    }
    try {
        watch_kills(true);
    } catch (const std::exception& error) {
        log("error", std::string("Hunting grounds give no animals: ") + error.what());
    }
    log("info", "Riding is on");
}
bool singleplayer() {
    return request("patches.status", Json::object()).at("authority").at("api.time.set").at("allowed").get<bool>();
}
void read_settings() {
    Rules next;
    next.enabled = request("config.get", {{"key", "enabled"}}).get<bool>();
    next.multiplier = request("config.get", {{"key", "speed"}}).get<float>();
    next.level = request("config.get", {{"key", "level"}}).get<int>();
    next.distance = request("config.get", {{"key", "distance"}}).get<float>();
    std::lock_guard lock(gate);
    rules = next;
}
// Dust is worth drawing only where the player looks. Without a camera the last place counts.
void read_camera() {
    static bool reported = false;
    try {
        const auto camera = request("camera.get", Json::object());
        camera_x = camera.at("x").get<float>();
        camera_y = camera.at("y").get<float>();
        camera_z = camera.at("z").get<float>();
        reported = false;
    } catch (const std::exception& error) {
        if (!std::exchange(reported, true)) log("warn", std::string("Dust stays at the last camera position: ") + error.what());
    }
}
// Collects the four-legged monsters of this world. A world without one gets the wolf.
void scan_monsters() {
    for (const auto& row : request("gameplay.query", {{"operation", "characters.list"}, {"arguments", Json::object()}})) {
        const auto& handle = row.at("handle");
        if (!known_types.insert(handle.at("uid").get<std::string>()).second) continue;
        const auto look = request("gameplay.query", {{"operation", "characters.appearance"}, {"arguments", {{"handle", handle}}}});
        const auto& record = look.at("record");
        if (record.at("skeleton") != "quadruped") continue;
        for (const auto& part : record.at("parts")) {
            if (part.at("bone") != "torso") continue;
            const auto name = costume_of(part.at("model").get<std::string>());
            const auto* const seat = find_seat(name);
            log("info", "Monster " + row.at("name").get<std::string>() + " (" + name + (seat ? ") can carry riders" : ") cannot carry riders"));
            monsters[{handle.at("kind").get<int>(), handle.at("index").get<int>()}] = {row.at("name").get<std::string>(), seat};
            std::lock_guard lock(gate);
            if (seat && std::find(stable.begin(), stable.end(), seat) == stable.end()) stable.push_back(seat);
        }
    }
    std::lock_guard lock(gate);
#ifdef MOUNTS_LAB
    stable.clear();
    for (const auto& seat : seats) stable.push_back(&seat);
#endif
    if (stable.empty()) stable.push_back(find_seat("wolf"));
}
// The hunting grounds and the tamed animals belong to the saved world.
Json saved(const char* key, Json fallback) { return request("storage.get", {{"key", key}, {"default", std::move(fallback)}, {"scope", "world"}}); }
void save(const char* key, Json value) { request("storage.set", {{"key", key}, {"value", std::move(value)}, {"scope", "world"}}); }
void read_saved() {
    marked = marked_from_json(saved("hunting_grounds", Json::array()));
    auto known = owners_from_json(saved("animals", Json::object()));
    log("info", std::to_string(marked.size()) + " hunting grounds and " + std::to_string(known.size()) + " tamed animals in this world");
    std::lock_guard lock(gate);
    owners = std::move(known);
    saved_read = true;
}
void write_owners() {
    Json lists;
    {
        std::lock_guard lock(gate);
        if (!owners_changed) return;
        lists = owners_to_json(owners);
        owners_changed = false;
    }
    save("animals", std::move(lists));
}
#ifdef MOUNTS_LAB
// A test script creates the file that the variable names.
bool lab_signal(const wchar_t* variable) {
    wchar_t path[512]{};
    return GetEnvironmentVariableW(variable, path, 511) && GetFileAttributesW(path) != INVALID_FILE_ATTRIBUTES;
}
#endif
void save_marked() { save("hunting_grounds", marked_to_json(marked)); }
void scan_zones() {
    zones.clear();
    for (const auto& row : request("gameplay.query", {{"operation", "monsters.zones"}, {"arguments", Json::object()}})) {
        Zone zone{std::stoull(row.at("handle").at("uid").get<std::string>()), row.at("name").get<std::string>()};
        zone.level = row.at("level").get<int>();
        world_epoch = row.at("handle").at("epoch");
        const auto found = monsters.find({1, row.at("character_index").get<int>()});
        if (found != monsters.end()) std::tie(zone.monster, zone.seat) = found->second;
        zones.push_back(std::move(zone));
    }
    // A zone that the player has removed is no hunting ground any more.
    if (std::erase_if(marked, [](const auto& row) { return std::none_of(zones.begin(), zones.end(), [&](const Zone& z) { return z.uid == row.first; }); }))
        save_marked();
#ifdef MOUNTS_LAB
    if (lab_signal(L"MOUNTS_LAB_GROUNDS")) {
        for (const auto& zone : zones)
            if (zone.seat) marked.try_emplace(zone.uid, Terms{lab_signal(L"MOUNTS_LAB_KILLS"), 5});
        save_marked();
    }
#endif
    std::unordered_map<uint64_t, Ground> next;
    for (const auto& zone : zones)
        if (const auto row = marked.find(zone.uid); zone.seat && row != marked.end()) next.emplace(zone.uid, Ground{zone.seat, row->second});
    std::lock_guard lock(gate);
    grounds = std::move(next);
    marked_count = grounds.size();
}
bool clicked(const Json& window, const char* row) {
    const auto& rows = window.at("clicked");
    return std::find(rows.begin(), rows.end(), row) != rows.end();
}
// Keeps the rows in the zone window of the game and the marked zones the same.
void draw_zone_window() {
    static uint64_t shown = 0;  // the zone in the window
    const auto draw = [] {
        const bool usable = world_open && hooked && saved_read && std::any_of(zones.begin(), zones.end(), [](const Zone& z) { return z.uid == shown && z.seat; });
        const auto row = marked.find(shown);
        const bool on = usable && row != marked.end();
        Json way{{"visible", on}}, chance{{"visible", on}};
        if (on) {
            double kills = 0;
            {
                std::lock_guard lock(gate);
                if (const auto tally = tallies.find(shown); tally != tallies.end()) kills = tally->second.daily();
            }
            way["text"] = row->second.per_kill ? "Tamed by: Every kill" : "Tamed by: Hunt quest";
            chance["text"] = chance_text(row->second, kills);
        }
        return request("ui.rows", {{"place", zone_window}, {"rows", {{checkbox, {{"visible", usable}, {"checked", on}}}, {way_button, std::move(way)}, {chance_button, std::move(chance)}}}});
    };
    const auto window = draw();
    if (!window.at("visible").get<bool>()) {
        shown = 0;
        return;
    }
    const auto uid = std::stoull(window.at("uid").get<std::string>());
    if (uid != shown) {
        shown = uid;
        draw();
        return;
    }
    const auto row = marked.find(uid);
    if (clicked(window, checkbox)) {
        if (window.at("checked").at(checkbox).get<bool>()) marked.try_emplace(uid);
        else marked.erase(uid);
    } else if (row != marked.end() && clicked(window, way_button)) {
        row->second = other_way(row->second);
    } else if (row != marked.end() && clicked(window, chance_button)) {
        row->second = next_chance(row->second);
    } else {
        return;
    }
    save_marked();
    zones_wanted = true;
    const auto now = marked.find(uid);
    log("info", "Zone " + std::to_string(uid) + (now == marked.end() ? " is no hunting ground any more" : " is a hunting ground, " + percent(now->second.chance) + (now->second.per_kill ? " per kill" : " per hunt quest")));
}
// The animals that the hunts of a quest giver can bring, for example "Mount: Bear, 25 %".
std::string reward_text(const std::string& giver) {
    if (!world_open || !hooked || !saved_read || marked.empty() || world_epoch.is_null()) return {};
    std::set<std::string> rewards;
    for (const auto& quest : request("gameplay.query", {{"operation", "quests.list"}, {"arguments", {{"handle", {{"epoch", world_epoch}, {"uid", giver}}}}}})) {
        const auto& target = quest.at("destination");
        if (!target.is_object() || !hunt_done(quest.at("action").get<int>(), 1, 1)) continue;
        const auto uid = std::stoull(target.at("uid").get<std::string>());
        const auto row = marked.find(uid);
        const auto zone = std::find_if(zones.begin(), zones.end(), [&](const Zone& z) { return z.uid == uid; });
        if (row != marked.end() && zone != zones.end() && zone->seat) rewards.insert(zone->monster + ", " + percent(row->second.chance) + (row->second.per_kill ? " per kill" : ""));
    }
    if (rewards.empty()) return {};
    return "Mount: " + *rewards.begin() + (rewards.size() > 1 ? " and " + std::to_string(rewards.size() - 1) + " more" : "");
}
// The framework answers quest queries only in the update, so the text of a new quest giver appears one update later.
void read_reward() {
    if (shown_giver.empty()) return;
    try {
        reward = {shown_giver, reward_text(shown_giver)};
        reward_failure.clear();
    } catch (const std::exception& error) {
        reward = {};
        if (reward_failure != error.what()) log("error", "Mount reward: " + (reward_failure = error.what()));
    }
}
void draw_quest_tab() {
    const bool known = !shown_giver.empty() && reward.first == shown_giver && !reward.second.empty();
    const auto window = request("ui.rows", {{"place", quest_tab}, {"rows", {{reward_row, {{"visible", known}, {"text", known ? reward.second : std::string()}}}}}});
    const auto uid = window.at("visible").get<bool>() ? window.at("uid").get<std::string>() : std::string();
    if (uid == shown_giver) return;
    shown_giver = uid;
    next_reward = 0;
}
void MT2FW_CALL on_render(void*, const char*, size_t) {
    static std::string zone_reported, quest_reported;
#ifdef MOUNTS_LAB
    try {
        stage_frame();
    } catch (const std::exception& error) {
        failure(std::string("Stage: ") + error.what());
    }
#endif
    if (checkbox_added) try {
#ifdef MOUNTS_LAB
        static bool opened = false;
        if (void* const zone = lab_zone; zone && !opened && lab_signal(L"MOUNTS_LAB_WINDOW")) {
            opened = true;
            void* const selection = *reinterpret_cast<void**>(image + 0x13eb630);
            reinterpret_cast<void (*)(void*, void*)>(image + 0x2d9350)(selection, zone);
            reinterpret_cast<void (*)(void*)>(image + 0x2d6010)(selection);
        }
#endif
        draw_zone_window();
        zone_reported.clear();
    } catch (const std::exception& error) {
        if (zone_reported != error.what()) log("error", "Zone window: " + (zone_reported = error.what()));
    }
    if (reward_added) try {
        draw_quest_tab();
        quest_reported.clear();
    } catch (const std::exception& error) {
        if (quest_reported != error.what()) log("error", "Quest tab: " + (quest_reported = error.what()));
    }
}
void report() {
    std::string text;
    {
        std::lock_guard lock(gate);
        size_t riders = 0;
        for (const auto& [toon, ride] : rides) riders += ride.mounted;
        text = std::to_string(riders) + " of " + std::to_string(rides.size()) + " characters ride, " + std::to_string(mounted_total) +
               " rides so far with " + std::to_string(actors) + " animals drawn, highest level " + std::to_string(highest_level) + ", longest trip " + std::to_string(longest_trip) +
               ", update threads " + std::to_string(threads.size()) + ", " + std::to_string(grounds.size()) + " hunting grounds, " + std::to_string(owners.size()) + " tamed animals, " + std::to_string(effects_spawned.load()) + " dust clouds";
    }
    log("debug", text);
}
void MT2FW_CALL on_update(void*, const char*, size_t) {
    const auto now = GetTickCount64();
    try {
        if (!world_open) return;
        if (now >= next_check) {
            next_check = now + 250;
            if (!singleplayer()) return uninstall();
            if (!hooked) install();
            read_settings();
            read_camera();
        }
        if (!hooked) return;
        if (now >= next_scan) {
            next_scan = now + 30000;
            scan_monsters();
        }
        if (!saved_read) read_saved();
        if (now >= next_zones || std::exchange(zones_wanted, false)) {
            next_zones = now + 5000;
            scan_zones();
        }
        if (now >= next_reward) {
            next_reward = now + 1000;
            read_reward();
        }
        if (now >= next_save) {
            next_save = now + 2000;
            write_owners();
        }
        std::deque<std::pair<const char*, std::string>> pending;
        {
            std::lock_guard lock(gate);
            pending.swap(messages);
            std::erase_if(rides, [&](const auto& row) { return now - row.second.seen > 30000; });
        }
        for (const auto& [level, text] : pending) log(level, text);
        if (now >= next_report) {
            next_report = now + 60000;
            report();
        }
        last_update = now;
        riding_allowed = true;
        last_failure.clear();
    } catch (const std::exception& error) {
        riding_allowed = false;
        next_check = next_scan = now + 5000;
        failure(error.what());
    }
}
void MT2FW_CALL on_world_leave(void*, const char*, size_t) {
#ifdef MOUNTS_LAB
    stage_end();
#endif
    world_open = saved_read = false;
    uninstall();
    known_types.clear();
    monsters.clear();
    zones.clear();
    marked.clear();
    world_epoch = nullptr;
    shown_giver.clear();
    reward = {};
    effects.clear();  // the game frees them with the world
    skeletons.clear();
    std::lock_guard lock(gate);
    rides.clear();
    stable.clear();
    grounds.clear();
    tallies.clear();
    owners.clear();
    owners_changed = false;
    marked_count = 0;
}
void MT2FW_CALL on_world_ready(void*, const char*, size_t) {
    world_open = true;
    next_check = next_scan = next_zones = next_save = 0;
}
void define(const char* key, Json schema) { request("config.define", {{"key", key}, {"schema", std::move(schema)}}); }
}
}

extern "C" MT2FW_EXPORT int MT2FW_CALL MT2FW_PluginQuery(MT2FW_PluginInfo* info) {
    if (!info || info->size < sizeof *info || info->abi_version != MT2FW_ABI_VERSION) return 0;
    info->id = mounts::mod_id;
    info->version = MOUNTS_VERSION;
    return 1;
}
extern "C" MT2FW_EXPORT int MT2FW_CALL MT2FW_PluginLoad(const MT2FW_Host* api) {
    using namespace mounts;
    if (!api || api->size < sizeof *api || api->abi_version != MT2FW_ABI_VERSION) return 0;
    host = api;
    try {
        define("enabled", {{"type", "boolean"}, {"default", true}, {"label", "Characters ride monsters"}});
        define("speed", {{"type", "number"}, {"default", 1.8}, {"min", 1.0}, {"max", 4.0}, {"step", 0.1}, {"label", "Speed while riding"}, {"description", "Multiple of the walking speed."}});
        define("level", {{"type", "integer"}, {"default", 3}, {"min", 1}, {"max", 100}, {"label", "Level of the first mount"}, {"description", "Characters below this level walk. A tamed animal has no level limit."}});
        define("distance", {{"type", "number"}, {"default", 40.0}, {"min", 0.0}, {"max", 1000.0}, {"label", "Shortest trip to ride"}, {"description", "Shorter trips are walked."}});
        checkbox_added = request("ui.add_rows", {{"place", zone_window}, {"rows", {{{"id", checkbox}, {"type", "checkbox"}, {"text", "Hunting ground for mounts"}}, {{"id", way_button}, {"type", "button"}}, {{"id", chance_button}, {"type", "button"}}}}}).get<bool>();
        if (!checkbox_added) log("warn", "No room for the hunting ground rows in the zone window");
        reward_added = request("ui.add_rows", {{"place", quest_tab}, {"rows", Json::array({{{"id", reward_row}, {"type", "text"}}})}}).get<bool>();
        if (!reward_added) log("warn", "No room for the mount reward in the Quests tab");
        tokens[0] = host->subscribe(host->context, "update", on_update, nullptr);
        tokens[1] = host->subscribe(host->context, "world_ready", on_world_ready, nullptr);
        tokens[2] = host->subscribe(host->context, "world_leave", on_world_leave, nullptr);
        tokens[3] = host->subscribe(host->context, "render", on_render, nullptr);
        if (!tokens[0] || !tokens[1] || !tokens[2] || !tokens[3]) throw std::runtime_error("Event subscription failed");
        return 1;
    } catch (const std::exception& error) {
        failure(std::string("Load: ") + error.what());
        for (auto& token : tokens)
            if (token) host->unsubscribe(host->context, std::exchange(token, 0));
        host = nullptr;
        return 0;
    }
}
extern "C" MT2FW_EXPORT void MT2FW_CALL MT2FW_PluginShutdown() {
    using namespace mounts;
    if (!host) return;
    for (auto& token : tokens)
        if (token) host->unsubscribe(host->context, std::exchange(token, 0));
    uninstall();
    host = nullptr;
}
