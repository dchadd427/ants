#pragma once

#include <string_view>
#include "ants_sim/start_teams.hpp"

namespace ants::server {

// Both the referee and history rebuilds must see the same two sides at launch.
inline bool challenge_sides(std::string_view map, unsigned roster, unsigned bots,
                            const sim::StartTeamsPlan& plan) {
    if ((map != "TREASURE.LVL" && map != "ISLANDS.LVL") || !plan.why.empty()) return false;
    const unsigned humans = roster & ~bots;
    const auto single = [](unsigned mask) { return mask && !(mask & (mask - 1u)); };
    if (single(bots)) return single(humans) && plan.groups.empty();
    if (plan.has_trio()) return false;
    const auto& groups = plan.groups;
    if (single(humans)) return groups.size() == 1 && groups.front() == bots;
    return groups.size() == 2 && ((groups[0] == bots && groups[1] == humans) ||
                                  (groups[1] == bots && groups[0] == humans));
}

}  // namespace ants::server
