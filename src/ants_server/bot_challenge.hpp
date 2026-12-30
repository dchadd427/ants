#pragma once

#include <string_view>
#include "ants_sim/start_teams.hpp"

namespace ants::server {

inline unsigned count_bits(unsigned mask) {
    unsigned n = 0u;
    while (mask != 0u) {
        mask &= mask - 1u;
        ++n;
    }
    return n;
}

// Both the referee and history rebuilds must see the same two sides at launch.
inline bool challenge_sides(std::string_view map, unsigned roster, unsigned bots,
                            const sim::StartTeamsPlan& plan) {
    if ((map != "TREASURE.LVL" && map != "ISLANDS.LVL") || !plan.why.empty()) return false;
    if ((bots & ~roster) != 0u) return false;
    const unsigned humans = roster & ~bots;
    const unsigned n_humans = count_bits(humans);
    const unsigned n_bots = count_bits(bots);
    if (n_humans == 0u || n_bots == 0u || plan.has_trio()) return false;
    const auto& groups = plan.groups;
    if (n_humans == 1u && n_bots == 1u) return groups.empty();
    if (n_humans == 1u && n_bots == 2u) return groups.size() == 1u && groups.front() == bots;
    if (n_humans == 2u && n_bots == 2u) {
        return groups.size() == 2u && ((groups[0] == bots && groups[1] == humans) ||
                                       (groups[1] == bots && groups[0] == humans));
    }
    // 2v2 with a Hard Bot teammate: 1 human + 1 Hard bot vs 2 Hard bots.
    if (n_humans == 1u && n_bots == 3u) {
        if (groups.size() != 2u) return false;
        const unsigned g0 = groups[0];
        const unsigned g1 = groups[1];
        return count_bits(g0) == 2u && count_bits(g1) == 2u &&
               (g0 & g1) == 0u && (g0 | g1) == roster;
    }
    return false;
}

// Verify the finished match preserved the two starting sides without mid-game un-allying.
inline bool challenge_finish_sides(unsigned roster, unsigned bots,
                                   const sim::StartTeamsPlan& plan, unsigned first_row) {
    if (plan.groups.size() == 2u) {
        return first_row == static_cast<unsigned>(plan.groups[0]) ||
               first_row == static_cast<unsigned>(plan.groups[1]);
    }
    return first_row == bots || first_row == (roster & ~bots);
}

}  // namespace ants::server
