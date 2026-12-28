// Phase 21 (#689): where the Bomber meta plants (commander_bomber.cpp): our harvest lanes, the perimeter sites on the
// enemy's shortest walks to our raid tile, and the free tile beside a melee.
#include "commander_state.hpp"

#include <algorithm>

#include "ants_ai/bomb_detour.hpp"
#include "commander_paths.hpp"
#include "commander_util.hpp"

namespace ants::ai {

using commander_paths::Routes;
using commander_util::occupied;

bool CommanderBot::State::on_lane(Tile t) const {
    if (lane_width == 0 || t.x < 0 || t.y < 0) return false;
    const size_t i = static_cast<size_t>(t.y) * lane_width + static_cast<size_t>(t.x);
    return i < lane_mask.size() && lane_mask[i];
}

// Our lanes (the walks to the three cheapest piles and every pile our ants work) and the perimeter sites.
void CommanderBot::State::plan_perimeter(const BotView& v) {
    perimeter.clear();
    lane_mask.clear();
    lane_width = 0;
    const auto& map = *v.map();
    const auto& home = map.hill(v.seat());
    if (!home.present || home.starts.empty()) return;
    Routes ours(v);
    const auto own = ours.search(home.starts, false);
    // The lanes are the walks we mean to take, so a hostile mine on one does not move the lane (it is defused).
    Routes lanes(v);
    lanes.ignore_bombs = true;
    const auto intended = lanes.search(home.starts, false);
    struct Trip { Tile click{}, end{}; int64_t cost{}, safe{}; bool worked{}; };
    std::vector<Trip> trips;
    for (const auto& p : v.piles()) {
        const auto* info = map.pile(p.index);
        if (!info || !p.remaining || !info->approach[v.seat()].reachable()) continue;
        Trip trip;
        trip.click = info->approach[v.seat()].click;
        trip.cost = lanes.beside(intended, trip.click, &trip.end);
        if (trip.cost >= lanes.penalty || trip.end.x < 0) continue;
        trip.safe = ours.beside(own, trip.click);
        trip.worked = std::any_of(v.mine().begin(), v.mine().end(), [&](const AntView& a) {
            uint32_t pile{};
            return harvest.assigned_pile(a.id, pile) && pile == p.index;
        });
        trips.push_back(trip);
    }
    std::stable_sort(trips.begin(), trips.end(), [](const Trip& a, const Trip& b) { return a.cost < b.cost; });
    std::vector<Trip> kept;
    for (size_t i = 0; i < trips.size(); ++i)
        if (i < 3 || trips[i].worked) kept.push_back(trips[i]);
    lane_width = ours.width;
    lane_mask.assign(ours.mask.size(), 0);
    const auto gap = static_cast<int32_t>(params.bomb_lane_gap);
    const auto& grid = v.grid();
    for (const auto& trip : kept) {
        for (Tile t = trip.end; t.x >= 0; t = intended.parent[lanes.index(t)]) {
            for (int32_t dy = -gap; dy <= gap; ++dy)
                for (int32_t dx = -gap; dx <= gap; ++dx) {
                    const Tile n{t.x + dx, t.y + dy};
                    if (grid.in_bounds(n)) lane_mask[ours.index(n)] = 1;
                }
        }
    }
    if (!params.bomb_perimeter) return;
    // The enemy's walks to our raid tile: slack is how far a tile lies off its shortest one.
    std::vector<Tile> door;
    for (int32_t dy = -1; dy <= 1; ++dy)
        for (int32_t dx = -1; dx <= 1; ++dx) door.push_back({home.raid.x + dx, home.raid.y + dy});
    std::vector<int64_t> slack(ours.mask.size(), Routes::infinity);
    for (uint8_t e = 0; e < sim::MAX_PLAYERS; ++e) {
        if (e == v.seat() || e == v.ally() || !v.rows()[e].present || v.rows()[e].dropped) continue;
        const auto& their = map.hill(e);
        if (!their.present || their.starts.empty()) continue;
        Routes theirs(v, e);
        const auto out_field = theirs.search(their.starts, false);
        const auto in_field = theirs.search(door, false);
        int64_t best = Routes::infinity;
        for (const Tile t : door)
            if (grid.in_bounds(t)) best = std::min(best, out_field.cost[theirs.index(t)]);
        if (best >= theirs.penalty) continue;
        for (size_t i = 0; i < slack.size(); ++i) {
            if (out_field.cost[i] >= theirs.penalty || in_field.cost[i] >= theirs.penalty) continue;
            slack[i] = std::min(slack[i], out_field.cost[i] + in_field.cost[i] - best);
        }
    }
    const auto ring = static_cast<int32_t>(params.bomb_ring);
    // Our perimeter mines still in the ground fill their slots: a replan only replaces the ones that went
    // off (the first version picked bomb_perimeter new sites every 600 ticks and kept the Bomber off food).
    for (const auto& b : v.bombs()) {
        const int32_t d = b.tile.chebyshev_dist(home.entrance);
        if (b.owner == v.seat() && d >= ring && d <= ring + 1) perimeter.push_back(b.tile);
    }
    std::vector<std::pair<int64_t, Tile>> band;
    for (int32_t dy = -ring - 1; dy <= ring + 1; ++dy) {
        for (int32_t dx = -ring - 1; dx <= ring + 1; ++dx) {
            const Tile t{home.entrance.x + dx, home.entrance.y + dy};
            const int32_t d = t.chebyshev_dist(home.entrance);
            if (d < ring || d > ring + 1 || !grid.in_bounds(t) || !bomb_ground(grid, t) || grid.has_fire_at(t) ||
                grid.has_powerup_at(t) || lane_mask[ours.index(t)] || !ours.mask[ours.index(t)]) continue;
            const int64_t s = slack[ours.index(t)];
            if (s <= 60) band.emplace_back(s, t);
        }
    }
    std::stable_sort(band.begin(), band.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
    // Greedy picks two tiles apart; each must leave our kept trips within 105%. A trip a hostile mine already
    // blocks is left to the defusal.
    const auto base = ours.mask;
    for (const auto& [s, t] : band) {
        if (perimeter.size() >= params.bomb_perimeter) break;
        // A named copy: capturing a structured binding is a C++20 extension (Clang -Wc++20-extensions).
        const Tile tile = t;
        if (std::any_of(perimeter.begin(), perimeter.end(), [tile](Tile p) { return p.chebyshev_dist(tile) < 2; })) continue;
        ours.mask[ours.index(t)] = 0;
        for (const Tile p : perimeter) ours.mask[ours.index(p)] = 0;
        const auto blocked = ours.search(home.starts, false);
        bool safe = true;
        for (const auto& trip : kept) {
            if (trip.safe >= ours.penalty) continue;
            const auto c = ours.beside(blocked, trip.click);
            if (c >= ours.penalty || c * 100 > trip.safe * 105) safe = false;
        }
        ours.mask = base;
        if (safe) perimeter.push_back(t);
    }
}

// A free tile beside enemy fighters in a melee our ants are in, nearest the Bomber.
CommanderBot::State::Tile CommanderBot::State::fight_site(const BotView& v, const AntView& a) const {
    const auto reach = static_cast<int32_t>(params.bomb_fight_reach);
    const auto& grid = v.grid();
    const auto& home = v.map()->hill(v.seat());
    Tile best{-1, -1};
    int32_t top = 0;
    for (const AntView* hostile : enemies(v)) {
        const auto& e = *hostile;
        if (a.tile.chebyshev_dist(e.tile) > reach) continue;
        const bool melee = std::any_of(v.mine().begin(), v.mine().end(), [&](const AntView& o) {
            return o.id != a.id && o.hp && o.type != Type::Bomber && o.tile.chebyshev_dist(e.tile) <= (o.type == Type::Combat ? 2 : 1);
        });
        if (!melee) continue;
        // The enemy falls back toward its own hill (a 1 HP engine retreat walks straight, past BombDetour).
        const auto& their = v.map()->hill(e.team);
        const int32_t back = their.present ? e.tile.chebyshev_dist(their.entrance) : 0;
        for (int32_t dy = -1; dy <= 1; ++dy) {
            for (int32_t dx = -1; dx <= 1; ++dx) {
                const Tile t{e.tile.x + dx, e.tile.y + dy};
                if ((!dx && !dy) || !bomb_ground(grid, t) || grid.has_bomb_at(t) || grid.has_fire_at(t) || grid.has_powerup_at(t) ||
                    on_lane(t) || occupied(v, t) || (home.present && t.chebyshev_dist(home.entrance) < 3)) continue;
                int32_t score = 0;
                for (const auto& o : v.others()) {
                    if (!o.hp || o.tile.chebyshev_dist(t) > 1) continue;
                    score += o.team == v.ally() ? -8 : 10;      // an ally's fighter is as dear as our own
                }
                for (const auto& o : v.mine())
                    if (o.id != a.id && o.tile.chebyshev_dist(t) <= 1) score -= 8;
                score = score * 4 - a.tile.chebyshev_dist(t);
                if (score <= 0) continue;
                // Ties go to the retreat side.
                const int32_t key = score * 2 + (their.present && t.chebyshev_dist(their.entrance) < back ? 1 : 0);
                if (key > top) {
                    top = key;
                    best = t;
                }
            }
        }
    }
    return best;
}

}  // namespace ants::ai
