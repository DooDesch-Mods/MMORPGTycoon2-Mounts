#include "../src/ride.h"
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
    if (!failures) std::printf("ride tests passed\n");
    return failures ? 1 : 0;
}
