#include "commander_state.hpp"

#include <algorithm>

#include "commander_paths.hpp"
#include "commander_util.hpp"

namespace ants::ai {

using Tile = sim::TileCoord;

using commander_paths::Routes;
using commander_util::occupied;

// ---- Phase 23 (#699): offensive enemy-base mines ----
//
// Every enemy trip leaves and comes back through its hill's queue row (HillInfo::starts), and an enemy's walk does
// not route round our bomb. So once our own perimeter is laid and no melee wants a fight bomb, a healthy Bomber
// mines the tiles just outside an enemy hill's queue row that its walks to its piles cross most (the piles it works
// count three times), and second the tiles beside a pile it works. Never at a hill an enemy Combat Ant guards
// (base_bomb_guard), never on our own lanes or beside our or the ally's ants (0 self-bomb hits), never where our
// Thief raids, at most base_bomb_count of our mines at one door. A walking Bomber an enemy Combat Ant closes on
// gives the mine up and comes home (base_abort).

CommanderBot::State::Tile CommanderBot::State::base_site(const BotView& v, const AntView& a, uint8_t& enemy) const {
    enemy = sim::MAX_PLAYERS;
    Tile best{-1, -1};
    int64_t top = 0;
    const auto& map = *v.map();
    const auto& grid = v.grid();
    const auto fighter_near = [&](Tile t) { return base_threat(v, t); };
    const auto friend_near = [&](Tile t) {
        const auto close = [&](const AntView& o) { return o.id != a.id && o.hp && o.tile.chebyshev_dist(t) <= 1; };
        return std::any_of(v.mine().begin(), v.mine().end(), close) ||
            std::any_of(v.others().begin(), v.others().end(), [&](const AntView& o) { return o.team == v.ally() && close(o); });
    };
    for (uint8_t e = 0; e < sim::MAX_PLAYERS; ++e) {
        if (e == v.seat() || e == v.ally() || !v.rows()[e].present || v.rows()[e].dropped) continue;
        const auto& their = map.hill(e);
        if (!their.present || their.starts.empty()) continue;
        // Phase 23.1: under fog a shrouded doorway may hide its guards; the Bomber never walks there blind.
        if (v.fog_of_war() && !v.is_tile_visible(their.entrance)) continue;
        if (params.peel_defense && v.tick() < enemy_base_backoff_until[e]) continue;
        if (a.tile.chebyshev_dist(their.entrance) > static_cast<int32_t>(params.base_bomb_reach) || fighter_near(their.entrance)) continue;
        // Our Thief raids this hill: a mine at its door could throw it back onto our own bomb.
        if (std::any_of(v.mine().begin(), v.mine().end(), [&](const AntView& o) {
            return o.type == Type::Thief && o.tile.chebyshev_dist(their.entrance) <= 12;
        })) continue;
        const auto door = [&](Tile t) {
            int32_t d = 1000;
            for (const Tile s : their.starts) d = std::min(d, s.chebyshev_dist(t));
            return d;
        };
        const auto live = std::count_if(v.bombs().begin(), v.bombs().end(), [&](const BombView& b) {
            return b.owner == v.seat() && door(b.tile) <= 4;
        });
        if (static_cast<uint32_t>(live) >= params.base_bomb_count) continue;
        Routes theirs(v, e);
        const auto field = theirs.search(their.starts, false);
        struct Trip { int64_t cost{}; Tile end{-1, -1}; bool worked{}; };
        std::vector<Trip> trips;
        for (const auto& p : v.piles()) {
            const auto* info = map.pile(p.index);
            if (!info || !p.remaining || !info->approach[e].reachable()) continue;
            Trip trip;
            trip.cost = theirs.beside(field, info->approach[e].click, &trip.end);
            if (trip.cost >= theirs.penalty || trip.end.x < 0) continue;
            // Phase 23.1: a carrier counts for the pile it walks from (within 6 tiles), not for every pile on the map.
            trip.worked = commander_pile_worked(v, e, p.anchor);
            trips.push_back(trip);
        }
        std::stable_sort(trips.begin(), trips.end(), [](const Trip& x, const Trip& y) { return x.cost < y.cost; });
        std::vector<int64_t> traffic(theirs.mask.size(), 0);
        std::vector<uint8_t> choke(theirs.mask.size(), 0);
        for (size_t i = 0; i < trips.size(); ++i) {
            if (i >= 3 && !trips[i].worked) continue;
            const int64_t weight = trips[i].worked ? 3 : 1;
            for (Tile t = trips[i].end; t.x >= 0; t = field.parent[theirs.index(t)]) {
                traffic[theirs.index(t)] += weight;
                if (trips[i].worked && t.chebyshev_dist(trips[i].end) <= 2) choke[theirs.index(t)] = 1;
            }
        }
        for (size_t i = 0; i < traffic.size(); ++i) {
            if (!traffic[i]) continue;
            const Tile t{static_cast<int32_t>(i % theirs.width), static_cast<int32_t>(i / theirs.width)};
            const int32_t d = door(t);
            const bool at_door = d >= 1 && d <= 3;
            if ((!at_door && !choke[i]) || on_mound(grid, t) || !bomb_ground(grid, t) || grid.has_bomb_at(t) || grid.has_fire_at(t) ||
                grid.has_powerup_at(t) || occupied(v, t) || on_lane(t) || t.chebyshev_dist(their.raid) <= 2 || friend_near(t) ||
                fighter_near(t)) continue;
            if (std::any_of(v.bombs().begin(), v.bombs().end(), [&](const BombView& b) { return b.tile.chebyshev_dist(t) <= 1; })) continue;
            // The doorway first (every trip of that hill passes it), a busy pile's choke second.
            const int64_t score = traffic[i] * (at_door ? 100 : 60) - (at_door ? 20 * d : 0) - a.tile.chebyshev_dist(t);
            if (score <= top) continue;
            top = score;
            best = t;
            enemy = e;
        }
    }
    return best;
}

bool commander_pile_worked(const BotView& v, uint8_t team, Tile anchor) {
    return std::any_of(v.others().begin(), v.others().end(), [&](const AntView& o) {
        return o.team == team && o.hp && o.tile.chebyshev_dist(anchor) <= (o.holding || o.carried_points ? 6 : 3);
    });
}

bool commander_base_threat(const BotView& v, Tile t, int32_t guard) {
    int32_t crowd = 0;
    int32_t wide_defenders = 0;
    for (const auto& o : v.others()) {
        if (o.team == v.ally() || !o.hp) continue;
        const int32_t d = o.tile.chebyshev_dist(t);
        if (d <= guard + 3 && o.state != sim::UnitState::EnteringBase) ++wide_defenders;
        if (d > guard) continue;
        if (o.type == sim::AntType::Combat || o.type == sim::AntType::Fire) return true;
        if (o.state != sim::UnitState::EnteringBase && !o.holding && !o.carried_points && ++crowd >= 3) return true;
    }
    return wide_defenders >= 4;
}

// Phase 23.1: a threat to a base-mine walk at `t` (commander_base_threat within base_bomb_guard).
bool CommanderBot::State::base_threat(const BotView& v, Tile t) const {
    return commander_base_threat(v, t, static_cast<int32_t>(params.base_bomb_guard));
}

bool CommanderBot::State::base_abort(const BotView& v, GatedOrders& out) {
    if (base_target.x < 0) return false;
    for (const auto& a : v.mine()) {
        auto& m = members[a.id];
        if (a.type != Type::Bomber || m.action != Action::Plant || m.site != base_target) continue;
        if (!a.takes_orders()) return false;
        // Phase 23.1: only a threat at the Bomber itself sends it home. A far site that became guarded stops it where
        // it stands, and HarvestTask puts it on the nearest food (no empty-handed walk back across the map).
        const bool here = base_threat(v, a.tile);
        if (!here && !base_threat(v, base_target)) return false;
        Orders back;
        if (here) back.move({a.id}, queue_of(v), Priority::Urgent);
        else back.stop({a.id}, Priority::Urgent);
        if (!issue(v, out, back.intents().front())) return false;
        m.action = here ? Action::Return : Action::Harvest;
        m.retry = here ? v.tick() + profile.reaction_delay + 60 : 0;
        base_target = Tile{-1, -1};
        base_hold_until = v.tick() + 600;
        if (here) ++stats.base_bomb_aborts;
        else ++stats.base_bomb_redirects;
        return true;
    }
    base_target = Tile{-1, -1};   // no Bomber walks there any more
    return false;
}

}  // namespace ants::ai
