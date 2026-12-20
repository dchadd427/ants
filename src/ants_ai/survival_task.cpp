#include "ants_ai/survival_task.hpp"

#include "ants_ai/contact_eta.hpp"
#include "ants_ai/standard_bot.hpp"
#include "ants_ai/tactics_guards.hpp"
#include "ants_ai/trade_evaluator.hpp"
#include "standard_tasks_shared.hpp"

namespace ants::ai {
namespace {
using Tile = sim::TileCoord;
using Type = sim::AntType;
using State = sim::UnitState;
constexpr TaskId survival = StandardBot::kSurvival;

bool finish(const BotView& v, const HillInfo& hill, const AntView& a, const AntView& e) {
    return e.team != v.ally() && e.hp > 0 && e.hp <= blow_damage(a.type) && a.tile.chebyshev_dist(e.tile) == 1 &&
           (e.tile == hill.raid || e.tile.chebyshev_dist(hill.entrance) <= 1 ||
            (e.state == State::Infiltrating && e.tile.chebyshev_dist(hill.raid) <= 1)) &&
           attackable(v, e, a.type == Type::Fire);
}

bool at_risk(const BotView& v, const AntView& a, const AntView& e) {
    if (e.team == v.ally() || !e.hp || busy_ticks(e.state) == kNoContact ||
        a.tile.chebyshev_dist(e.tile) > (e.type == Type::Combat ? 4 : 3)) return false;
    if (a.type == Type::Fire && e.type != Type::Fire && v.grid().has_fire_at(a.tile)) return false;
    return knock_landing(v, e, a).dangerous();
}

Tile safe_escape_tile(const BotView& v, const AntView& a, const AntView& threat) {
    const auto line = sim::movement::dir_from_delta(a.tile.y - threat.tile.y, a.tile.x - threat.tile.x);
    for (int offset : {2, -2, 3, -3, 1, -1}) {
        const auto delta = sim::movement::dir_delta(static_cast<uint8_t>((line + offset + 8) % 8));
        AntView moved = a;
        moved.tile = {a.tile.x + delta.dcol, a.tile.y + delta.drow};
        if (!v.grid().in_bounds(moved.tile)) continue;
        const bool special_ground = (a.type == Type::Fire && v.grid().has_fire_at(moved.tile)) ||
                                    (a.type == Type::Swimmer && v.grid().terrain_class_at(moved.tile) == sim::movement::kTerrainWater);
        if ((!special_ground && !MapInfo::walkable(v.grid(), a.team, moved.tile, v.walk_context())) ||
            standard_detail::occupied(v, moved.tile) || v.grid().has_bomb_at(moved.tile)) continue;
        if (std::none_of(v.others().begin(), v.others().end(), [&](const auto& e) { return at_risk(v, moved, e); })) return moved.tile;
    }
    return {-1, -1};
}
}  // namespace

void SurvivalTask::step(TaskContext& c, const Tactics& tactics) {
    const auto& v = c.view;
    const auto& hill = c.map.hill(c.seat);
    const uint64_t now = v.tick();
    c.ledger.release_all(survival);
    for (auto it = jobs_.begin(); it != jobs_.end();) {
        if (!standard_detail::find_ant(v.mine(), it->first)) it = jobs_.erase(it);
        else ++it;
    }
    for (const Hit& h : tactics.memory.hits()) jobs_[h.ant].hurt_until = now + 100u;
    std::vector<uint32_t> home;
    for (const auto& a : v.mine()) {
        Job& job = jobs_[a.id];
        const bool airborne = a.state == State::Knockback || a.state == State::Flinch;
        job.landing = job.airborne && !airborne;
        job.airborne = airborne;
        if (a.hp >= sim::AntUnit::MAX_HP) job.healing = false;
        const bool stunned = a.state == State::Stunned;
        const bool ready = standard_detail::orderable_now(a, true);
        const AntView* lethal = nullptr;
        const AntView* hazard = nullptr;
        const AntView* nearest = nullptr;
        bool thief_at_own_hole = false;
        bool combat_near = false;
        int nearby = 0;
        const AntView* strike = nullptr;
        bool fire_near = false;
        for (const auto& e : v.others()) {
            if (!e.hp || e.team == v.ally()) continue;
            if (e.type == Type::Thief && e.tile.chebyshev_dist(hill.raid) <= 5) thief_at_own_hole = true;
            if (busy_ticks(e.state) == kNoContact) continue;
            const int32_t gap = a.tile.chebyshev_dist(e.tile);
            if (gap <= 3 && e.type == Type::Combat) combat_near = true;
            if (gap <= 2 && e.type != Type::Fire) ++nearby;
            if (a.type == Type::Fire && gap == 1 && attackable(v, e, true) &&
                (e.hp <= blow_damage(a.type) || TradeEvaluator{v}.score(a, e) >= 0)) strike = &e;
            if (gap <= 4 && e.type == Type::Fire) fire_near = true;
            if (!nearest || gap < a.tile.chebyshev_dist(nearest->tile)) nearest = &e;
            if (finish(v, hill, a, e)) lethal = &e;
            if (v.has_grid() && at_risk(v, a, e)) hazard = &e;
        }
        if (a.hp <= 3 && lethal && ready && c.ledger.take(a.id, survival)) {
            c.orders.attack({a.id}, lethal->tile);
            continue;
        }
        const int32_t distance = nearest ? a.tile.chebyshev_dist(nearest->tile) : kNoContact;
        const bool top_up = ((a.type == Type::Combat || a.type == Type::Fire) && a.hp <= 6) ||
                            ((a.type == Type::Bomber || a.type == Type::Thief) && a.hp <= 4);
        if (job.healing && a.state == State::EnteringBase) {
            c.ledger.take(a.id, survival);
            continue;
        }
        const bool defending = thief_at_own_hole && a.hp >= 5 && a.tile.chebyshev_dist(hill.raid) <= 5;
        // On island maps, do not march non-Swimmers across temporary Swimmer bridges (or override a bridge evacuation)
        // to heal; BridgePlanner tracks bridge lifetimes and brings off-island ants home safely.
        const bool on_bridge = v.has_grid() && v.grid().has_bridge_at(a.tile);
        const int32_t hill_comp = c.map.hill_component(c.seat);
        const bool same_island = a.type == Type::Swimmer || tactics.gate_map || tactics.field_map ||
                                 (!on_bridge && (hill_comp < 0 || c.map.ant_component(c.seat, a.tile) == hill_comp));
        if (v.hill_enterable() && same_island && (job.healing || a.hp <= 3 || (top_up && !defending && a.tile.chebyshev_dist(hill.queue) <= 9))) {
            const int32_t walk = home_distance(v, a, hill);
            if (walk < kNoContact && (job.healing || a.hp <= 2 || (top_up && walk <= 8) ||
                (a.hp <= 3 && (walk <= 18 || distance <= 5 || now < job.hurt_until))) && c.ledger.take(a.id, survival)) {
                if (ready && (!job.healing || stunned || job.landing || now >= job.retry)) {
                    home.push_back(a.id);
                    // (#457) a critically hurt ant at the doorstep is clicked in again soon even while it moves: it may be waiting at the ring for a door that is free now
                    const bool at_door = a.hp <= kDoorHp && a.tile.chebyshev_dist(hill.entrance) <= kDoorTiles;
                    job.retry = now + (a.idle() ? 16u : at_door ? 24u : 80u);
                }
                job.healing = true;
                continue;
            }
        }
        if (!ready || !nearest || !v.has_grid()) continue;
        // Reserve the escape while its click is in transit. Repeating it every
        // look can starve the command bucket before the first step completes.
        const auto evade = [&](Tile dest) {
            if (!stunned && !job.landing && !job.healing && now < job.retry) return false;
            c.orders.move({a.id}, dest, Priority::Urgent);
            if (!job.healing) job.retry = now + 16u;
            return true;
        };
        if (a.type == Type::Fire && !fire_near && distance <= 2 && !thief_at_own_hole &&
            (combat_near || nearby >= 2 || a.hp <= 5)) {
            if (!combat_near && strike && !hazard && c.ledger.take(a.id, survival)) {
                c.orders.attack({a.id}, strike->tile);
                continue;
            }
            Tile refuge{-1, -1};
            for (const auto& wall : v.fire_walls()) {
                const int32_t gap = a.tile.chebyshev_dist(wall.tile);
                if (gap > 2 || (gap && standard_detail::occupied(v, wall.tile))) continue;
                if (refuge.x < 0 || gap < a.tile.chebyshev_dist(refuge)) refuge = wall.tile;
            }
            if (refuge.x >= 0 && c.ledger.take(a.id, survival)) {
                if (refuge != a.tile) evade(refuge);
                else if (a.state == State::Walking) c.orders.stop({a.id}, Priority::Urgent);
                continue;
            }
        }
        const bool counter = a.hp >= 4 && (stunned || job.landing) && distance == 1;
        if (!hazard && !counter) {
            if (distance <= 3 && now < job.evade_until && !defending) {
                c.ledger.take(a.id, survival);
                continue;
            }
            job.evade_until = 0;
            if (!job.healing) job.retry = 0;
            continue;
        }
        if (counter && (v.mine().size() > tactics.reserve_of(v) || a.type == Type::Fire) && !hazard && attackable(v, *nearest, a.type == Type::Fire) && TradeEvaluator{v}.score(a, *nearest) >= 0) {
            if (c.ledger.take(a.id, survival)) c.orders.attack({a.id}, nearest->tile);
        } else {
            const Tile escape = safe_escape_tile(v, a, hazard ? *hazard : *nearest);
            if (escape.x >= 0 && c.ledger.take(a.id, survival) && evade(escape) && !job.healing)
                job.evade_until = now + 24u;
        }
    }
    if (!home.empty()) c.orders.move(home, hill.entrance, Priority::Urgent);
}

void SurvivalTask::veto(TaskContext& c) const {
    const auto& hill = c.map.hill(c.seat);
    auto& orders = c.orders.edit();
    std::set<uint32_t> protected_ids;
    for (auto it = orders.begin(); it != orders.end();) {
        auto& cmd = it->command;
        auto& ids = cmd.ants;
        if (ids.empty()) {
            ++it;
            continue;
        }
        const Tile tile{cmd.tile_x, cmd.tile_y};
        ids.erase(std::remove_if(ids.begin(), ids.end(), [&](uint32_t id) {
            const auto* a = standard_detail::find_ant(c.view.mine(), id);
            if (!a) return true;
            if (a->hp <= 3 && cmd.type == sim::CommandType::GroupSpecial) return true;
            if (c.view.hill_enterable() && a->hp == 1 && !(hill.present && cmd.type == sim::CommandType::GroupMove && tile == hill.entrance)) {
                if (!hill.present || cmd.type != sim::CommandType::GroupAttack ||
                    std::none_of(c.view.others().begin(), c.view.others().end(), [&](const auto& e) {
                        return e.tile == tile && finish(c.view, hill, *a, e);
                    })) return true;
            }
            return c.ledger.owner(id) == survival && !protected_ids.insert(id).second;
        }), ids.end());
        if (ids.empty()) it = orders.erase(it);
        else ++it;
    }
}

}  // namespace ants::ai
