#include "commander_state.hpp"

#include <algorithm>
#include <set>
#include <vector>

namespace ants::ai {

// Phase 24 (#703): contested-midfield-first harvesting.
//
// Food is finite and zero-sum. A unit eaten from a neutral pile counts for us and is denied to the rival, while
// the food beside our own hill waits for us. So once the opening crew is hatched, midfield food comes first and
// the safe home food is left for later. Each part reuses a decision another module already makes:
//  - Midfield and home come from assess_food's zones. Midfield is z.neutral, the 55..145 distance ratio, and it
//    must be z.open, so a conceded zone never counts. Home is a ratio under 55. The strategy's limits still hold:
//    a pile conceded to an army or yielded to the ally (limit 0) is never midfield.
//  - Workers never walk into a guarded pile. A pile is hot when more enemy Combat Ants stand at it than our
//    escorts. Escorts are our or the ally's Combat Ants within combat_contest_radius, plus the Combat Ants that
//    contest_harvest is sending there. Hot piles take no new HarvestTask ant. contest_pile shares this count:
//    a free Combat Ant contests the pile while the guards are at most our Combat Ants plus itself.
//  - The ordering is HarvestTask's own (set_priority_piles), applied in economy() after every owner is stamped.
//    Nothing here reads a stale m.owner, and no click can be suppressed: when a priority pile is full, limited
//    or excluded for an ant, HarvestTask gives that ant the next pile on the same look, so the Phase 23.1
//    zero-idle rule holds without a contest_skip_until of its own.
// Phase 24.1 (#703), from a TREASURE 2v2 replay where a colony ate its Cheerios instead of the contested centre:
//  - the Cheerio reserve (reserve_pile: safe, 30 or more a unit) counts in the yardstick at kCheerioYardstick
//    percent of its points per trip. Its few units lie beside the hill and wait for us, and at its full rate the
//    tiny trip made every midfield pile look poor: at TREASURE's Cheerio hills the centre earned 45% of the
//    Cheerios' points per trip, under the 50% gate, so no pile ever went first. At 60% the near centre goes first
//    (75%) while the far piles (30 to 37%) still wait. Counting the Cheerios out entirely sent the Workers to those
//    far piles, and holding the Cheerios back (HarvestTask's reserve) idled the specialists leashed near home: both
//    lost TREASURE 2v2 games (docs/COMMANDER_BOT.md, Phase 24.1).

CommanderBot::State::PileForces CommanderBot::State::pile_forces(const BotView& v, Tile anchor, int32_t radius,
                                                                 uint32_t skip) const {
    PileForces f;
    for (const auto& e : v.others()) {
        if (!e.hp || e.tile.chebyshev_dist(anchor) > radius) continue;
        if (e.team == v.ally()) {
            if (e.type == Type::Combat) ++f.ours;
        } else if (e.type == Type::Combat) ++f.guards;
        else f.prey += e.holding || e.carried_points ? 2 : 1;
    }
    for (const auto& o : v.mine())
        if (o.id != skip && o.type == Type::Combat && o.tile.chebyshev_dist(anchor) <= radius) ++f.ours;
    return f;
}

namespace {
constexpr int64_t kCheerioYardstick = 60;   // the Cheerio reserve's points per trip count at this percent (Phase 24.1)
}  // namespace

bool CommanderBot::State::midfield_on(const BotView& v) const {
    // 1: 2v2 only. 2: duels too. Arena results for each mode are in docs/COMMANDER_BOT.md, Phase 24.
    const bool team = v.ally() < sim::MAX_PLAYERS;
    const bool seat_ok = params.midfield_first >= 2 || (params.midfield_first == 1 && team);
    if (!seat_ok || v.game_mode() == sim::GameMode::Kills187 || v.piles().empty()) return false;
    // Open land only. On islands, behind bridges and on long hauls, every trip already has its own planner.
    if (sealed || connected || long_haul || crossing.active()) return false;
    // Post-hatch surplus. Until the opening crew is hatched (step_hatch's cap), the quick home trips pay for the
    // next ant, so the TINY and SMALL openings are left exactly as they were.
    const size_t hatched = team ? static_cast<size_t>(params.team_hatch_cap) : 3u;
    return v.mine().size() >= hatched;
}

bool CommanderBot::State::midfield_hot(const BotView& v, const PileView& p) const {
    const auto radius = static_cast<int32_t>(params.combat_contest_radius);
    const auto f = pile_forces(v, p.anchor, radius, ~0u);
    if (!f.guards) return false;
    int64_t escorts = f.ours;
    for (const auto& a : v.mine()) {
        if (a.type != Type::Combat || !a.hp || a.tile.chebyshev_dist(p.anchor) <= radius) continue;   // (counted above)
        const auto it = members.find(a.id);
        if (it == members.end()) continue;
        const auto& mem = it->second.memory;
        if (mem.foraging && mem.forage_pile == p.index && v.tick() < mem.forage_until) ++escorts;
    }
    return f.guards > escorts;
}

void CommanderBot::State::midfield(const BotView& v) {
    std::set<uint32_t> first;
    auto caps = limits;
    bool on = midfield_on(v);
    if (on) {
        const auto& map = *v.map();
        const auto left = static_cast<int64_t>(v.ticks_left());
        int64_t home_rate = 0;   // the best home pile's points per trip (HarvestTask's rank), the Cheerios weighted
        uint64_t safe_units = 0;
        struct Mid { uint32_t pile; int64_t rate; bool hot; };
        std::vector<Mid> mids;
        for (const auto& p : v.piles()) {
            const auto* info = map.pile(p.index);
            if (!info || !p.remaining || !info->approach[v.seat()].reachable()) continue;
            const auto zone = zones.find(info->bite_index);
            if (zone == zones.end()) continue;
            const auto limit = limits.find(p.index);
            if (limit != limits.end() && !limit->second) continue;
            const int64_t trip = MapInfo::trip_ticks_for_cost(info->approach[v.seat()].cost);
            if (trip < 0 || trip + 200 > left) continue;
            const auto& z = zone->second;
            const int64_t rate = static_cast<int64_t>(p.value) * 100000 / std::max<int64_t>(trip, 1);
            if (z.ratio < 55) {
                if (info->bite_index == p.index) safe_units += p.remaining;
                home_rate = std::max(home_rate, reserve_pile(v, *info) ? rate * kCheerioYardstick / 100 : rate);
            } else if (z.open && z.neutral) {
                mids.push_back({p.index, rate, midfield_hot(v, p)});
            }
        }
        // With no home food to save, the plain order already is the right one. Near the end, the home food must
        // be banked before the clock runs out (reserve_released's rate: about three seconds a unit).
        on = safe_units && home_rate > 0 && !mids.empty() &&
            static_cast<uint64_t>(left) >= 600ull + 60ull * safe_units;
        if (on) {
            for (const auto& m : mids) {
                if (m.hot) {
                    caps[m.pile] = 0;   // left to the Combat Ants (contest_pile); the Workers keep the home food
                    ++stats.midfield_hot_skips;
                } else if (m.rate * 100 >= home_rate * static_cast<int64_t>(params.midfield_rate_percent)) {
                    // A unit eaten here also denies it to the rival: worth the trip while it earns this share of the
                    // best home pile's points per trip (50: the two-fold swing).
                    first.insert(m.pile);
                }
            }
            if (!first.empty()) ++stats.midfield_looks;
        }
    }
    if (!on) {
        if (!midfield_applied) return;   // knob 0 (or never on): HarvestTask is exactly as assess_food left it
        first.clear();
        caps = limits;
    }
    harvest.set_priority_piles(first);
    harvest.set_pile_limits(caps);
    midfield_applied = on;
}

}  // namespace ants::ai
