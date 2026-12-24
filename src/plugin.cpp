// Characters ride monsters on long trips. The game already has a ride for flight paths; this plugin
// enters it for characters on the ground, with a four-legged animal and a seat on its back.
#include "mt2fw/plugin.h"
#include "native_routes.h"
#include "pose.h"
#include <windows.h>
#include <bcrypt.h>
#include <atomic>
#include <cstring>
#include <deque>
#include <filesystem>
#include <mutex>
#include <set>
#include <stdexcept>
#include <unordered_map>
#include <nlohmann/json.hpp>

namespace mounts {
namespace {
using Json = nlohmann::json;
constexpr const char* mod_id = "doodesch.mounts";
constexpr const char* target_name = "character.update.3a4e50";

// Layout of MT2.exe, Steam build 26719430.
namespace game {
constexpr uintptr_t toon_vtable = 0x174b230;
constexpr uintptr_t string_assign = 0x11cb680, remove_mount = 0x3a2270, set_animation = 0x34d30;
constexpr uintptr_t evaluate = 0x3b0c0;  // skeleton instance: local to world matrices
constexpr uintptr_t effect_load = 0x17e620, effect_manager = 0x50e7f0, effect_spawn = 0x189b90, effect_done = 0x188960, effect_remove = 0x189cc0;
struct Pin {
    uintptr_t rva;
    size_t length;
    const char* sha256;
};
constexpr Pin pins[] = {
    {remove_mount, 43, "222ddbc6715074519fcc607264b5a52823a0785e6fdd781d9bfc351b4970cc17"},
    {set_animation, 78, "4fd3cb3a2127c32be6108532b749dce330743023b2bb0425b307aebf59f6e4f7"},
    {evaluate, 4575, "d1d5764a2a200c675c4a7b2d0160a45109dba6969a1c07ff57ccab3126f6a684"},
    {effect_load, 1885, "0867a853c3025567c7add0bf7dadb23bdc4f34faccd523aadab99db10f1ba88c"},
    {effect_manager, 119, "c49a300b456027b802e74a84b62b0ff87ec474488288e5269e09271f07a8c0f2"},
    {effect_spawn, 292, "9a4688ec0d6dfb6a8e391e3373964647d00bc141070002b8e75e6a303aeab2d0"},
    {effect_done, 555, "e9ce24579accf30fd6b0978022533e896952b129830293f125d2ff07dadf5290"},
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
uint64_t tokens[3]{};
bool hooked = false;
uintptr_t image = 0;
Update original = nullptr;
std::atomic<bool> riding_allowed{false};
std::atomic<uint64_t> last_update{0};

struct Ride {
    uint64_t uid = 0, seen = 0;
    bool wants = false, mounted = false;
    const Seat* seat = nullptr;
    Motion motion{};
};
std::mutex gate;  // guards everything down to the messages
std::unordered_map<void*, Ride> rides;
std::vector<const Seat*> stable;
Rules rules;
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
EffectFile puff_file, step_file;
bool effects_ready = false;
uint64_t next_sweep = 0;

// Used on the framework's callback thread only.
std::set<std::string> known_types;
uint64_t next_check = 0, next_scan = 0, next_report = 0;
bool world_open = false;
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
    if (!effects_ready || effects.size() >= 40) return;
    void* const manager = reinterpret_cast<EffectManager>(image + game::effect_manager)(shard);
    if (!manager) return;
    void* const effect = reinterpret_cast<SpawnEffect>(image + game::effect_spawn)(manager, &file, shard);
    if (!effect) return;
    at<V3>(effect, game::effect_position) = position;
    effects.push_back({manager, effect, GetTickCount64()});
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
V3 position_of(void* toon) { return at<V3>(toon, game::position); }
float yaw_of(void* toon) {
    const V3 ahead = from_quaternion(&at<float>(toon, game::rotation)).z;
    return std::atan2(ahead.x, ahead.z);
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
    if (!motion.started) spawn(puff_file, shard, position_of(toon) + V3{0, 0.5f, 0});
    travel(motion, position_of(toon), yaw_of(toon), dt);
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
    place_skeleton(rider, place(from_quaternion(&at<float>(toon, game::rotation)), position_of(toon) + V3{0, motion.drop > 0 ? drop_height(motion) : 0, 0}));
}

// Decides about the ride of one character. A party rides together, because it walks at the pace of its slowest member.
bool decide(void* toon, Ride& ride, const Sample& s) {
    ride.wants = wants_mount(s, rules, ride.mounted);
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
            ride.seat = choose(stable, uid);
            mount_now = ride.seat != nullptr;
        }
        dismount = ride.mounted && !ready;
        ride.mounted = (ride.mounted && ready) || mount_now;
        mounted_total += mount_now;
    }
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
// The dust effects are files of this mod, which the game reads through its own file system.
void load_effects() {
    if (effects_ready) return;
    HMODULE self = nullptr;
    wchar_t path[1024]{};
    if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, reinterpret_cast<LPCWSTR>(&load_effects), &self) ||
        !GetModuleFileNameW(self, path, 1023))
        throw std::runtime_error("Mod folder unknown: " + std::to_string(GetLastError()));
    const auto folder = (std::filesystem::path(path).parent_path() / "data").generic_u8string();
    const auto physfs = GetModuleHandleW(L"libphysfs.dll");
    const auto mount = physfs ? reinterpret_cast<int (*)(const char*, const char*, int)>(GetProcAddress(physfs, "PHYSFS_mount")) : nullptr;
    const auto exists = physfs ? reinterpret_cast<int (*)(const char*)>(GetProcAddress(physfs, "PHYSFS_exists")) : nullptr;
    if (!mount || !exists || !mount(reinterpret_cast<const char*>(folder.c_str()), nullptr, 1)) throw std::runtime_error("The game did not open the effects of this mod");
    for (const auto& [name, file] : {std::pair{"effect/mounts_puff.vrt", &puff_file}, std::pair{"effect/mounts_step.vrt", &step_file}}) {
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
void uninstall() {
    riding_allowed = false;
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
void report() {
    std::string text;
    {
        std::lock_guard lock(gate);
        size_t riders = 0;
        for (const auto& [toon, ride] : rides) riders += ride.mounted;
        text = std::to_string(riders) + " of " + std::to_string(rides.size()) + " characters ride, " + std::to_string(mounted_total) +
               " rides so far with " + std::to_string(actors) + " animals drawn, highest level " + std::to_string(highest_level) + ", longest trip " + std::to_string(longest_trip) +
               ", update threads " + std::to_string(threads.size());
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
        }
        if (!hooked) return;
        if (now >= next_scan) {
            next_scan = now + 30000;
            scan_monsters();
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
    world_open = false;
    uninstall();
    known_types.clear();
    effects.clear();  // the game frees them with the world
    skeletons.clear();
    std::lock_guard lock(gate);
    rides.clear();
    stable.clear();
}
void MT2FW_CALL on_world_ready(void*, const char*, size_t) {
    world_open = true;
    next_check = next_scan = 0;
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
        define("speed", {{"type", "number"}, {"default", 1.8}, {"min", 1.0}, {"max", 4.0}, {"label", "Speed while riding"}});
        define("level", {{"type", "integer"}, {"default", 3}, {"min", 1}, {"max", 100}, {"label", "Level of the first mount"}});
        define("distance", {{"type", "number"}, {"default", 40.0}, {"min", 0.0}, {"max", 1000.0}, {"label", "Shortest trip to ride"}});
        tokens[0] = host->subscribe(host->context, "update", on_update, nullptr);
        tokens[1] = host->subscribe(host->context, "world_ready", on_world_ready, nullptr);
        tokens[2] = host->subscribe(host->context, "world_leave", on_world_leave, nullptr);
        if (!tokens[0] || !tokens[1] || !tokens[2]) throw std::runtime_error("Event subscription failed");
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
