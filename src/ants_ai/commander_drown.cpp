// Phase 16: a land-side blow drowns a non-Swimmer at any HP.
#include "commander_state.hpp"

#include <algorithm>

#include "ants_ai/hazard_safety.hpp"
#include "ants_ai/knock.hpp"

namespace ants::ai {

namespace {

constexpr sim::TileCoord around[]{{0, -1}, {1, 0}, {0, 1}, {-1, 0}, {1, 1}, {-1, 1}, {-1, -1}, {1, -1}};

// An enemy that keeps its tile long enough to be aimed at: a bite, a blow, a stun.
bool planted(const AntView& e) {
    using S = sim::UnitState;
    return e.hp && e.type != sim::AntType::Swimmer && e.state != S::Walking && e.state != S::Knockback &&
        e.state != S::Drowning && e.state != S::Dead && e.state != S::EnteringBase && e.state != S::Infiltrating &&
        e.state != S::Swimming && e.state != S::DivingInWater && e.state != S::ExitingWater;
}

// Phase 26.5: an adjacent enemy (including one Walking along a shoreline) can be shoved into water right now.
bool shoveable_now(const AntView& e) {
    using S = sim::UnitState;
    return e.hp && e.type != sim::AntType::Swimmer && e.state != S::Knockback &&
        e.state != S::Drowning && e.state != S::Dead && e.state != S::EnteringBase && e.state != S::Infiltrating &&
        e.state != S::Swimming && e.state != S::DivingInWater && e.state != S::ExitingWater;
}

bool drowns(const sim::Grid& grid, const AntView& e, sim::TileCoord stand, sim::AntType striker) {
    const auto shot = kill_shot(grid, e.tile, e.hp, e.type, stand, striker);
    return shot.kind == KillKind::Water && !grid.get_cell(shot.land).has_completed_bridge();
}

}  // namespace

CommanderBot::State::Tile CommanderBot::State::drown_stand(const BotView& v, const AntView& a, const AntView& e) const {
    const auto& grid = v.grid();
    Tile best{-1, -1};
    int distance = 1000;
    for (const auto d : around) {
        const Tile s{e.tile.x + d.x, e.tile.y + d.y};
        if (!grid.in_bounds(s) || on_mound(grid, s) || v.powerup_at(s) || is_hazard_tile(grid, s, a.type)) continue;
        if (s != a.tile && (!MapInfo::walkable(grid, v.seat(), s, v.walk_context()) ||
            std::any_of(v.mine().begin(), v.mine().end(), [&](const AntView& o) { return o.tile == s; }) ||
            std::any_of(v.others().begin(), v.others().end(), [&](const AntView& o) { return o.tile == s; }))) continue;
        if (!drowns(grid, e, s, a.type)) continue;
        // Never stand where another enemy's blow would throw this ant into water.
        bool exposed = false;
        if (params.shore_safety) {
            exposed = self_drown_exposed(v, a, s, 4);
        } else {
            for (const AntView* hostile : enemies(v)) {
                const auto& o = *hostile;
                if (a.type == Type::Swimmer || o.id == e.id || o.tile.chebyshev_dist(s) != 1) continue;
                const auto flight = knock_flight(grid, s, o.tile, knock_range(o.type));
                exposed = exposed || (flight.flies && grid.terrain_class_at(flight.land) == sim::movement::kTerrainWater &&
                    !grid.get_cell(flight.land).has_completed_bridge());
            }
        }
        if (exposed) continue;
        const int dist = a.tile.chebyshev_dist(s);
        if (dist < distance) {
            distance = dist;
            best = s;
        }
    }
    return best;
}

bool CommanderBot::State::drown(const BotView& v, GatedOrders& out, const std::vector<const AntView*>& fighters) {
    // A blow from the land side throws a non-Swimmer into water and drowns it at
    // any HP. Strike from such a tile at once, or step onto one first.
    const auto& grid = v.grid();
    const AntView* mover = nullptr;
    const AntView* prey = nullptr;
    Tile stand{-1, -1};
    int best = 1 << 30;
    for (const auto* a : fighters) {
        if (!a->takes_orders() || a->holding || a->carried_points) continue;
        if ((params.peel_defense || params.chase_leash) && v.tick() < members[a->id].memory.retreat_until) continue;
        for (const AntView* hostile : enemies(v)) {
            const auto& e = *hostile;
            if (!threat_ok(v, e, kSkipHats | kSkipMound)) continue;
            if (fire_tile_blocked(v, *a, e.tile)) continue;
            const int d = a->tile.chebyshev_dist(e.tile);
            if (d > 6) continue;
            const bool can_instant_shove = params.shore_safety ? shoveable_now(e) : planted(e);
            if (d == 1 && can_instant_shove && drowns(grid, e, a->tile, a->type)) {
                Orders blow;
                blow.attack({a->id}, e.tile, Priority::Urgent);
                if (!issue(v, out, blow.intents().front())) continue;
                target = e.id;
                aim = Aim{};
                ++stats.drown_strikes;
                return true;
            }
            if (!planted(e)) continue;
            const Tile s = drown_stand(v, *a, e);
            // Combat Ants (4-tile knockback) deliberately step up to 2 tiles onto the land side of a shoreline foe
            // when shore_safety is enabled; non-Combat ants keep the 1-tile aim cap.
            const int aim_limit = (params.shore_safety && a->type == Type::Combat && params.drown_aim_tiles > 0)
                                      ? std::max<int>(static_cast<int>(params.drown_aim_tiles), 2)
                                      : static_cast<int>(params.drown_aim_tiles);
            if (s.x < 0 || a->tile.chebyshev_dist(s) > aim_limit) continue;
            if (params.shore_safety && a->type != Type::Swimmer && self_drown_exposed(v, *a, s, 2)) continue;
            const int cost = 10 * a->tile.chebyshev_dist(s) + e.hp - (e.holding ? 5 : 0);
            if (cost >= best) continue;
            best = cost;
            mover = a;
            prey = &e;
            stand = s;
        }
    }
    if (!mover) return false;
    // Already on its way to the same tile: leave the walk alone.
    if (aim.ant == mover->id && aim.enemy == prey->id && aim.stand == stand && v.tick() < aim.until &&
        mover->state == sim::UnitState::Walking) return false;
    Orders step;
    step.move({mover->id}, stand, Priority::Urgent);
    if (!issue(v, out, step.intents().front())) return false;
    aim = Aim{mover->id, prey->id, stand, v.tick() + 80};
    ++stats.drown_aims;
    return true;
}

}  // namespace ants::ai
