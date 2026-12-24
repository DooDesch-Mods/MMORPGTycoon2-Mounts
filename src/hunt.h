#pragma once
// Which character has hunted which animal, without game access, so that tests can run it.
#include "ride.h"
#include <map>
#include <unordered_map>
#include <nlohmann/json.hpp>

namespace mounts {
constexpr size_t most_owners = 60000;  // keeps the saved list below the storage limit of the framework

// Quests of this kind count defeated monsters.
inline bool hunt_done(int action, int needed, int defeated) { return (action == 1 || action == 6) && needed > 0 && defeated >= needed; }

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
