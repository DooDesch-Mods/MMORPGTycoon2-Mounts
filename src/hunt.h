#pragma once
// Which character has hunted which animal, without game access, so that tests can run it.
#include "ride.h"
#include <cstdio>
#include <map>
#include <unordered_map>
#include <utility>
#include <nlohmann/json.hpp>

namespace mounts {
constexpr size_t most_owners = 60000;  // keeps the saved list below the storage limit of the framework

// Quests of this kind count defeated monsters.
inline bool hunt_done(int action, int needed, int defeated) { return (action == 1 || action == 6) && needed > 0 && defeated >= needed; }

// How a hunting ground gives its animal: with the last monster of a hunt quest, or with any defeated monster.
struct Terms {
    bool per_kill = false;
    double chance = 100;  // percent
    bool operator==(const Terms&) const = default;
};
inline Terms other_way(const Terms& terms) { return terms.per_kill ? Terms{} : Terms{true, 0.1}; }
inline Terms next_chance(Terms terms) {
    static const std::vector<double> quest{100, 50, 25, 10, 5}, kill{1, 0.5, 0.1, 0.05};
    const auto& steps = terms.per_kill ? kill : quest;
    const auto now = std::find(steps.begin(), steps.end(), terms.chance);
    terms.chance = now == steps.end() || now + 1 == steps.end() ? steps.front() : *(now + 1);
    return terms;
}
// roll lies in [0, 1).
inline bool wins(const Terms& terms, double roll) { return roll * 100 < terms.chance; }
inline std::string percent(double chance) {
    char text[32];
    std::snprintf(text, sizeof text, "%g %%", chance);
    return text;
}
// kills: how often subscribers without an animal defeated a monster there in one game day, 0 while unknown.
inline std::string chance_text(const Terms& terms, double kills) {
    const auto text = "Chance: " + percent(terms.chance);
    if (!terms.per_kill) return text + (terms.chance >= 100 ? ", every hunt" : ", about 1 in " + std::to_string(std::lround(100 / terms.chance)) + " hunts");
    const double daily = kills * terms.chance / 100;
    if (!(daily > 0)) return text;
    if (daily >= 1) return text + ", about " + std::to_string(std::lround(daily)) + " a day";
    const auto days = std::lround(1 / daily);
    return text + (days == 1 ? ", about 1 a day" : ", about 1 every " + std::to_string(days) + " days");
}
using Marked = std::map<uint64_t, Terms>;
inline nlohmann::json marked_to_json(const Marked& marked) {
    auto rows = nlohmann::json::array();
    for (const auto& [uid, terms] : marked) rows.push_back({{"zone", uid}, {"per_kill", terms.per_kill}, {"chance", terms.chance}});
    return rows;
}
// Version 0.1 saved only the zones.
inline Marked marked_from_json(const nlohmann::json& rows) {
    Marked marked;
    for (const auto& row : rows) {
        if (row.is_number_integer()) marked[row.get<uint64_t>()] = {};
        else marked[row.at("zone").get<uint64_t>()] = {row.at("per_kill").get<bool>(), std::clamp(row.at("chance").get<double>(), 0.0, 100.0)};
    }
    return marked;
}
// Kills in a zone by subscribers without an animal. The game's own daily counter tells when a new day starts.
// Before the first kill that the mod sees, the counters of the zone stand in for its own.
struct Tally {
    bool started = false;
    int counter = 0;
    double today = 0, yesterday = 0;
    void add(int zone_counter, int zone_yesterday) {
        if (!std::exchange(started, true)) {
            today = zone_counter - 1;
            yesterday = zone_yesterday;
        } else if (zone_counter < counter) yesterday = std::exchange(today, 0);
        counter = zone_counter;
        ++today;
    }
    double daily() const { return std::max(today, yesterday); }
};

using Owners = std::unordered_map<uint64_t, const Seat*>;
// A character keeps the first animal. Returns true when this one is new.
inline bool tame(Owners& owners, uint64_t uid, const Seat* seat) { return seat && owners.size() < most_owners && owners.try_emplace(uid, seat).second; }

inline nlohmann::json owners_to_json(const Owners& owners) {
    std::map<std::string, std::vector<uint64_t>> lists;
    for (const auto& [uid, seat] : owners) lists[std::string(seat->name)].push_back(uid);
    for (auto& [name, uids] : lists) std::sort(uids.begin(), uids.end());
    return lists;
}
// An animal that this version does not know is left out.
inline Owners owners_from_json(const nlohmann::json& lists) {
    Owners owners;
    for (const auto& [name, uids] : lists.items())
        if (const Seat* const seat = find_seat(name))
            for (const auto& uid : uids) owners.try_emplace(uid.get<uint64_t>(), seat);
    return owners;
}
}
