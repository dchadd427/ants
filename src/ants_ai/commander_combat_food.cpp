#include "commander_state.hpp"

#include <algorithm>

#include "commander_util.hpp"

namespace ants::ai {

using commander_util::power;

// Phase 23 (#699): zero-idle Combat Ants.
//
// A Combat Ant carries food as fast as a Worker, and the engine's own reflex (auto-engage, combat_system.cpp) makes a
// walking Combat Ant strike any enemy within 2 tiles and then resume its harvest order. Phase 22.1's squad kept every
// Combat Ant off food while the map was contested (that is: while any enemy carried food), so they spent about 55% of
// a match empty-handed with no enemy within 3 tiles. With combat_harvest a squad Combat Ant harvests (contested food
// first, HarvestTask's own order) whenever no enemy is within combat_leash of it; the leash pulls it off for an enemy
// that close and lets it go back to food as soon as the fight moves off.

bool CommanderBot::State::leash_on(const BotView& v) const {
    // 1: 2v2 only (team runs: even; TREASURE duels against Standard lost the Combat Ants' kills, see docs). 2: duels too.
    const bool seat_ok = params.combat_harvest >= 2 || (params.combat_harvest == 1 && v.ally() < sim::MAX_PLAYERS);
    return seat_ok && v.game_mode() != sim::GameMode::Kills187 && !sealed && !connected && !long_haul &&
        !v.piles().empty();
}

bool CommanderBot::State::leashed(const BotView& v, const AntView& a) const {
    // Phase 23.1: an enemy on a power-up hat cannot be hurt; it never holds a Combat Ant off food.
    return enemy_near(v, a.tile, static_cast<int32_t>(params.combat_leash), kTargetable);
}

bool CommanderBot::State::squad_free(const BotView& v, const AntView& a) const {
    // The hill's own defense keeps its squad: a short Defend window (an enemy about to reach our raid tile).
    if (a.type != Type::Combat || !leash_on(v) || v.tick() < defend_until) return false;
    const auto it = members.find(a.id);
    if (it != members.end() && (it->second.recovering || it->second.action == Action::Heal)) return false;
    return !leashed(v, a);
}

bool CommanderBot::State::food_fighter(const BotView& v, const AntView& a) const {
    if (a.type != Type::Combat || !leash_on(v) || a.holding || a.carried_points || !a.hp) return false;
    const auto it = members.find(a.id);
    if (it == members.end() || it->second.action != Action::Harvest || it->second.recovering) return false;
    if (it->second.role == Role::Assault) return squad_free(v, a);
    return it->second.role == Role::Economy && assignment(a.id) == Role::Economy && !leashed(v, a);
}

// The pile where enemy ants harvest now (within 5 tiles of its anchor), so a Combat Ant on it scores and brawls at
// once: the most enemy ants (a carrier counts twice) per trip, never into more enemy Combat Ants than ours there.
int32_t CommanderBot::State::contest_pile(const BotView& v, const AntView& a) const {
    if (!food_fighter(v, a)) return -1;
    const auto& map = *v.map();
    const auto radius = static_cast<int32_t>(params.combat_contest_radius);
    int32_t best = -1;
    int64_t top = 0;
    for (const auto& p : v.piles()) {
        const auto* info = map.pile(p.index);
        if (!info || !p.remaining || !info->approach[v.seat()].reachable()) continue;
        const auto limit = limits.find(p.index);
        if (limit != limits.end() && !limit->second) continue;   // conceded to an army, or left to the ally
        const int64_t trip = MapInfo::trip_ticks_for_cost(info->approach[v.seat()].cost);
        if (trip < 0 || trip + 200 > static_cast<int64_t>(v.ticks_left())) continue;
        // Phase 26.5: avoid marching a Combat Ant across the entire map (>22t) just to contest a distant pile
        // while closer open food is available for harvesting.
        if (params.colony_hygiene && a.tile.chebyshev_dist(p.anchor) > 22) {
            const bool closer_food = std::any_of(v.piles().begin(), v.piles().end(), [&](const PileView& op) {
                const auto* oi = map.pile(op.index);
                if (!oi || !op.remaining || !oi->approach[v.seat()].reachable()) return false;
                const auto ol = limits.find(op.index);
                if (ol != limits.end() && !ol->second) return false;
                return a.tile.chebyshev_dist(op.anchor) <= 16;
            });
            if (closer_food) continue;
        }
        // Phase 24: the same count as midfield_hot, so a pile Workers leave to the Combat Ants is one they contest.
        const auto forces = pile_forces(v, p.anchor, radius, a.id);
        if (!forces.prey || forces.guards > forces.ours + 1) continue;   // (+1: this Combat Ant)
        // Phase 26.3: count ALL non-carrying hostile ants (not only Combat) so lone Combat Ants never dive 1v5 into
        // human Worker/specialist clusters or piles <= 8 tiles from an enemy hill.
        if (params.chase_leash) {
            int32_t foe_str = 0;
            for (const AntView* e : enemies(v)) {
                if (e->holding || e->carried_points) continue;
                if (e->tile.chebyshev_dist(p.anchor) <= radius) foe_str += power(*e);
            }
            int32_t our_str = power(a) + ally_strength(v, p.anchor, radius);
            for (const auto& o : v.mine()) {
                if (o.id != a.id && !o.holding && !o.carried_points && o.tile.chebyshev_dist(p.anchor) <= radius)
                    our_str += power(o);
            }
            if (foe_str > our_str + 20) continue;
            bool near_enemy_base = false;
            for (uint8_t t = 0; t < sim::MAX_PLAYERS; ++t) {
                if (t == v.seat() || t == v.ally() || !v.rows()[t].present || v.rows()[t].dropped) continue;
                const auto& eh = map.hill(t);
                if (eh.present && p.anchor.chebyshev_dist(eh.entrance) <= 8) {
                    near_enemy_base = true;
                    break;
                }
            }
            if (near_enemy_base && foe_str >= our_str && forces.ours == 0 && ally_strength(v, p.anchor, radius) == 0) continue;
        }
        const int64_t score = 1000 * forces.prey - trip - 10 * a.tile.chebyshev_dist(p.anchor);
        if (best >= 0 && score <= top) continue;
        best = static_cast<int32_t>(p.index);
        top = score;
    }
    return best;
}

bool CommanderBot::State::contest_held(const BotView& v, uint32_t ant) const {
    const auto it = members.find(ant);
    return it != members.end() && v.tick() < it->second.memory.contest_skip_until;
}

// Phase 23: a free Combat Ant is sent to the contested pile; with none, HarvestTask takes it like a Worker. One already
// looping on a quiet pile is sent over too (at most every 200 ticks): the engine's harvest loop never makes it idle.
bool CommanderBot::State::contest_harvest(const BotView& v, GatedOrders& out) {
    if (!leash_on(v)) return false;
    for (const auto& a : v.mine()) {
        if (v.has_pending_path(a.id) || !a.takes_orders()) continue;
        const bool idle = a.idle();
        if (!idle && a.state != sim::UnitState::Walking) continue;
        auto& m = members[a.id];
        if (v.tick() < m.retry || contest_held(v, a.id)) continue;
        const auto pile = contest_pile(v, a);
        if (pile < 0) continue;
        const auto index = static_cast<uint32_t>(pile);
        const auto* info = v.map()->pile(index);
        if (!info) continue;
        if (!idle) {
            if (v.tick() < m.memory.peel_until) continue;      // walking at its prey
            uint32_t assigned{};
            if (m.memory.foraging && (m.memory.forage_pile == index || v.tick() < m.memory.forage_until)) continue;
            if (harvest.assigned_pile(a.id, assigned) && assigned == index) continue;
        }
        // Phase 23.1: a shrunk pile, a fire wall or a bomb may have moved the tick-0 click (a footprint cell no longer
        // food, or a cell behind a blocker): ask the map as it is now.
        Tile click = info->approach[v.seat()].click;
        const auto live = std::find_if(v.piles().begin(), v.piles().end(), [&](const PileView& p) { return p.index == index; });
        if (live != v.piles().end() && (live->remaining < info->units || !v.fire_walls().empty() || !v.bombs().empty())) {
            const auto now = v.map()->approach_now(v.grid(), v.seat(), index, v.walk_context());
            click = now.reachable() ? now.click : Tile{-1, -1};
        }
        Orders work;
        if (click.x >= 0 && !v.grid().has_powerup_at(click)) work.move({a.id}, click);
        if (work.intents().empty() || !issue(v, out, work.intents().front())) {
            // No click this look: HarvestTask takes the ant at once (economy() stops holding it for us).
            m.memory.contest_skip_until = v.tick() + 40;
            continue;
        }
        m.memory.contest_skip_until = 0;
        m.retry = v.tick() + 40;
        m.memory.foraging = true;
        m.memory.forage_pile = index;
        m.memory.forage_until = v.tick() + 200;
        ++stats.combat_harvests;
        return true;
    }
    return false;
}

}  // namespace ants::ai
