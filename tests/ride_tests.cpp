#include "../src/hunt.h"
#include "../src/pose.h"
#include <cstdio>
#include <set>

static int failures = 0;
static void check(bool passed, const char* what) {
    if (!passed) {
        ++failures;
        std::printf("FAILED: %s\n", what);
    }
}
int main() {
    using namespace mounts;
    check(find_seat("wolf") && !find_seat("raven"), "only four-legged animals have a seat");
    check(costume_of("costumes/bear/torso.vmb") == "bear", "costume name from a part model");
    check(costume_of("weapons/sword.vmb").empty() && costume_of("costumes/bear").empty(), "other paths have no costume");

    std::vector<const Seat*> stable{find_seat("wolf"), find_seat("bear"), find_seat("lion")};
    std::set<const Seat*> used;
    for (uint64_t uid = 1; uid <= 64; ++uid) {
        used.insert(choose(stable, uid));
        check(choose(stable, uid) == choose(stable, uid), "stable choice");
    }
    check(used.size() == stable.size() && !choose({}, 1), "every animal is used, an empty stable gives none");

    const Rules rules;
    const Sample trip{true, true, Rules{}.level, 60};
    auto with = [&](auto change) { auto s = trip; change(s); return s; };
    check(wants_mount(trip, rules, false), "long trip");
    check(!wants_mount(with([](Sample& s) { s.distance = 10; }), rules, false), "short trip on foot");
    check(wants_mount(with([](Sample& s) { s.distance = 10; }), rules, true), "a rider finishes the trip");
    check(!wants_mount(with([](Sample& s) { s.level = Rules{}.level - 1; }), rules, true), "level");
    check(!wants_mount(with([](Sample& s) { s.moving = false; }), rules, true), "standing still");
    check(!wants_mount(with([](Sample& s) { s.able = false; }), rules, true), "combat, death, dungeon");
    check(!wants_mount(trip, {false}, true), "switched off");

    const auto fast = retime({10, 4}, 40, 8);
    check(std::fabs(fast.duration - 5) < 1e-5f && std::fabs(fast.timer / fast.duration - 0.4f) < 1e-5f, "same position, new pace");
    const auto back = retime(fast, 40, 4);
    check(std::fabs(back.duration - 10) < 1e-5f && std::fabs(back.timer - 4) < 1e-5f, "dismounting restores the pace");
    check(retime({0, 0}, 40, 8).duration == 0 && retime({10, 4}, 0, 8).timer == 4 && retime({10, 4}, 40, 0).duration == 10, "no waypoint");

    const auto near_to = [](V3 a, V3 b) { return dot(a - b, a - b) < 1e-6f; };
    const float half = std::sqrt(0.5f), about_x[4]{half, 0, 0, half};
    check(near_to(from_quaternion(about_x) * V3{0, 1, 0}, turn_x(1.5707964f) * V3{0, 1, 0}), "quaternion and angle turn the same way");
    check(near_to(transposed(turn_y(0.7f)) * (turn_y(0.7f) * V3{1, 2, 3}), {1, 2, 3}), "transposed undoes a turn");

    const Seat& seat = *find_seat("bear");
    // A torso bone that lies level, one unit above the ground.
    const auto torso = [&](const Motion& m, float height) { return place(ground(m) * M3{{1, 0, 0}, {0, 0, 1}, {0, -1, 0}}, m.last + V3{0, height, 0}); };
    Motion uphill;
    V3 at{};
    Pose pose;
    for (int i = 0; i < 120; ++i) {
        at = at + V3{0, 0.03f, 0.1f};
        travel(uphill, at, 0, 0.016f);
        pose = ride_pose(uphill, seat, torso(uphill, 1), 0.016f);
    }
    check(std::fabs(uphill.slope - std::atan2(0.03f, 0.1f)) < 0.01f && (ground(uphill) * V3{0, 0, 1}).y > 0.2f, "the animal looks up the hill");
    check((pose.turn * V3{0, 0, 1}).y > 0 && (pose.turn * V3{0, 1, 0}).y > 0.9f, "the rider tilts less than the animal");
    check(std::fabs(pose.at.y - at.y - uphill.saddle - uphill.bob) < 1e-4f && std::fabs(uphill.bob) < 0.01f, "a calm rider sits on the saddle");
    Motion curve;
    travel(curve, {}, 0, 0.016f);
    for (int i = 1; i < 60; ++i) travel(curve, {}, 0.03f * float(i), 0.016f);
    check((ground(curve) * V3{0, 1, 0}).x * (turn_y(curve.yaw) * V3{1, 0, 0}).x > 0 && curve.lean < -0.05f, "rider and animal lean into a left curve");
    const auto paused = curve;
    travel(curve, {5, 5, 5}, 2, 0);
    check(curve.yaw == paused.yaw && curve.slope == paused.slope, "a paused game moves nothing");
    Motion jump;
    travel(jump, {}, 0, 0.016f);
    float highest = 0;
    for (int i = 0; i < 60; ++i) {
        travel(jump, {}, 0, 0.016f);
        highest = std::max(highest, ride_pose(jump, seat, torso(jump, 1), 0.016f).at.y);
    }
    check(highest > jump.saddle + 0.1f && pop(jump) == 1, "the rider jumps higher than the saddle and lands on it");
    jump.drop = drop_time;
    check(std::fabs(drop_height(jump) - jump.saddle) < 1e-5f, "a drop starts at the saddle");
    jump.drop = 0;
    check(drop_height(jump) == 0, "a drop ends on the ground");

    float widest = 0;
    for (uint64_t uid = 1; uid < 200; ++uid) widest = std::max(widest, std::fabs(lane(uid)));
    check(widest > 0.9f * lane_width && widest <= lane_width && lane(3) != lane(4), "riders keep different lanes");
    float first = 0.1f, second = 0.1f;
    for (int i = 0; i < 300; ++i) {
        const float a = make_way(0.1f, first, {{0, second, false, false}}), b = make_way(0.1f, second, {{0, first, false, true}});
        first = follow(first, a, 0.016f, 0.5f);
        second = follow(second, b, 0.016f, 0.5f);
    }
    check(second - first > rider_gap - 0.05f && second - first < rider_gap + 0.05f, "two riders on the same spot part and stay apart");
    check(make_way(0.4f, 0, {{rider_length + 1, 0.4f, false, true}, {0, -2.1f, false, true}}) == 0.4f, "a rider with room keeps the lane");
    check(make_way(0, 0, {{1, 0, true, false}}) == rider_gap && make_way(0, 0, {{1, 0, true, true}}) == rider_gap, "oncoming riders keep to the same hand");
    check(trip_end(1) == 0 && trip_end(50) == 1 && near_to(beside(1.5707964f, 2), {0, 0, -2}), "a lane lies beside the way and ends before the trip");

    check(hunt_done(1, 5, 5) && !hunt_done(1, 5, 4) && !hunt_done(1, 0, 0) && !hunt_done(3, 1, 9), "a hunt ends with the last monster");
    check(wins({}, 0.9999) && wins({false, 25}, 0.2499) && !wins({false, 25}, 0.25) && wins({true, 0.1}, 0.0009) && !wins({true, 0.1}, 0.001), "the chance decides about the animal");
    check(other_way({}) == Terms{true, 0.1} && other_way({true, 1}) == Terms{} && next_chance({}) == Terms{false, 50} && next_chance({false, 5}) == Terms{} && next_chance({true, 0.05}) == Terms{true, 1}, "a click goes to the next step");
    check(chance_text({}, 344) == "Chance: 100 %, every hunt" && chance_text({false, 25}, 0) == "Chance: 25 %, about 1 in 4 hunts" && chance_text({true, 0.1}, 344) == "Chance: 0.1 %, about 1 every 3 days" &&
          chance_text({true, 1}, 344) == "Chance: 1 %, about 3 a day" && chance_text({true, 0.05}, 0) == "Chance: 0.05 %", "the button tells how many animals to expect");
    const Marked marked{{7, {}}, {9, {true, 0.05}}};
    check(marked_from_json(marked_to_json(marked)) == marked && marked_from_json({7, 9}) == Marked{{7, {}}, {9, {}}}, "hunting grounds survive saving, also those of 0.1");
    Tally tally;
    for (int kill = 1; kill <= 5; ++kill) tally.add(kill, 0);
    tally.add(1, 5);
    check(tally.today == 1 && tally.daily() == 5, "a new day keeps the kills of the last one");
    Tally loaded;
    loaded.add(34, 300);
    check(loaded.today == 34 && loaded.daily() == 300, "a loaded world starts with the counters of the zone");
    Owners owners;
    check(tame(owners, 7, find_seat("bear")) && !tame(owners, 7, find_seat("wolf")) && owners.at(7) == find_seat("bear"), "a character keeps the first animal");
    check(!tame(owners, 8, nullptr) && tame(owners, 9, find_seat("wolf")), "only an animal with a seat can be tamed");
    check(owners_from_json(owners_to_json(owners)) == owners, "tamed animals survive saving");
    check(owners_from_json({{"unicorn", {1, 2}}, {"bear", {3}}}).size() == 1, "an unknown animal is left out");

    Bones bones;
    bones.rest.assign(7, place({}, {}));
    bones.world.assign(7, {});
    bones.torso_parent = 0, bones.torso = 1, bones.head = 2, bones.arm[0] = 3, bones.arm[1] = 4, bones.leg[0] = 5, bones.leg[1] = 6;
    std::vector<M4> locals(7);
    write_pose(bones, {{}, {}, 0.2f, 0.9f, 0, 1.2f}, locals.data());
    const V3 left = turn_x(0.2f) * direction(locals[5], {0, -1, 0}), right = turn_x(0.2f) * direction(locals[6], {0, -1, 0});
    check(left.x < -0.7f && right.x > 0.7f && left.z > 0 && std::fabs(left.y - right.y) < 1e-5f, "the legs spread to both sides and ahead");
    if (!failures) std::printf("ride tests passed\n");
    return failures ? 1 : 0;
}
