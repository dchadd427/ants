#include "ants_ai/survival_task.hpp"

#include "ants_ai/contact_eta.hpp"
#include "ants_ai/standard_bot.hpp"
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
    return knock_landing(v, e, a).dangerous() || standard_detail::water_push_danger(v, a, e);
}

Tile safe_escape_tile(const BotView& v, const AntView& a, const AntView& threat, const Tactics& tactics, Tile home, bool arc = false) {
    Tile best{-1, -1};
    int high = -100000;
    const auto line = sim::movement::dir_from_delta(a.tile.y - threat.tile.y, a.tile.x - threat.tile.x);
    for (int offset : {2, -2, 3, -3, 1, -1, 4, 0}) {
        int margin = 0;
        const auto delta = sim::movement::dir_delta(static_cast<uint8_t>((line + offset + 8) % 8));
        AntView moved = a;
        for (int step = 1; step <= (arc ? 4 : 1); ++step) {
            moved.tile = {a.tile.x + step * delta.dcol, a.tile.y + step * delta.drow};
            const auto& g = v.grid();
            const auto t = moved.tile;
            if (!g.in_bounds(t) || g.has_bomb_at(t) || v.powerup_at(t) || standard_detail::occupied(v, t)) break;
            const auto idx = standard_detail::tile_index(g, t);
            if (a.type != Type::Swimmer && g.get_cell(t).has_completed_bridge() &&
                idx < tactics.bridge_life.size() && tactics.bridge_life[idx] < 160) break;
            const bool refuge = a.type == Type::Fire && g.has_fire_at(t);
            if (!refuge && !(a.type == Type::Swimmer && g.terrain_class_at(t) == sim::movement::kTerrainWater) &&
                !MapInfo::walkable(g, a.team, t, v.walk_context())) break;
            if (std::any_of(v.others().begin(), v.others().end(), [&](const auto& e) { return at_risk(v, moved, e); })) break;
            for (int y = -2; y <= 2; ++y) for (int x = -2; x <= 2; ++x) {
                const Tile w{t.x + x, t.y + y};
                if (g.in_bounds(w) && g.terrain_class_at(w) == sim::movement::kTerrainWater && !g.get_cell(w).has_completed_bridge())
                    margin += t.chebyshev_dist(w) <= 1 ? 50 : 8;
            }
            if (g.terrain_class_at(t) == sim::movement::kTerrainMud) margin += 18;
            const int progress = std::abs(a.tile.x - home.x) + std::abs(a.tile.y - home.y)
                               - std::abs(t.x - home.x) - std::abs(t.y - home.y);
            const int score = (refuge ? 120 : 0) + step * 16 - margin + (arc ? 14 * progress : 0) - 11 * t.chebyshev_dist(home) +
                5 * t.chebyshev_dist(threat.tile) - (arc && !a.holding ? 32 : 64) * std::abs(std::abs(offset) - 2);
            if (score > high) { high = score; best = t; }
        }
    }
    return best;
}
}  // namespace

void SurvivalTask::step(TaskContext& c, Tactics& tactics) {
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
        // Yield a healing walk before it reaches a failing bridge. Once
        // on the span, the island guard may have too little time to turn.
        if (tactics.plan.r5_tactics && tactics.island_play && job.healing && a.type != Type::Swimmer && v.has_grid()) {
            bool expiring = false;
            for (int y = -3; y <= 3 && !expiring; ++y) for (int x = -3; x <= 3; ++x) {
                const Tile tile{a.tile.x + x, a.tile.y + y};
                if (!v.grid().in_bounds(tile) || !v.grid().get_cell(tile).has_completed_bridge()) continue;
                const auto idx = standard_detail::tile_index(v.grid(), tile);
                if (idx < tactics.bridge_life.size() && tactics.bridge_life[idx] < 160) expiring = true;
            }
            if (expiring) continue;
        }
        const bool airborne = a.state == State::Knockback || a.state == State::Flinch;
        job.landing = job.airborne && !airborne;
        job.airborne = airborne;
        if (a.hp >= sim::AntUnit::MAX_HP) job.healing = false;
        const bool stunned = a.state == State::Stunned;
        const bool ready = standard_detail::orderable_now(a, true);
        if (standard_detail::protected_caster(v, tactics, a)) continue;
        const auto strike_once = [&](const AntView& foe) {
            if (now < job.retry || v.has_pending_path(a.id) || !ready) return;
            c.orders.attack({a.id}, foe.tile, Priority::Urgent);
            job.retry = now + (stunned ? 6u : 10u);
        };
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
        const bool loaded = a.type == Type::Thief && (a.holding || a.carried_points > 0);
        const bool specialist = a.type == Type::Fire || a.type == Type::Bomber;
        const bool wounded = a.hp <= 4 && (specialist || a.type == Type::Combat);
        if (a.hp <= 3 && lethal && !loaded && !job.healing && ready && !standard_detail::push_risk(v, a, lethal->id) &&
            c.ledger.owner(a.id) != StandardBot::kRetreat && c.ledger.take(a.id, survival)) {
            strike_once(*lethal);
            continue;
        }
        const int32_t distance = nearest ? a.tile.chebyshev_dist(nearest->tile) : kNoContact;
        // Check the exit again on the first loaded look. A bomb can have
        // appeared after infiltration started, before the automatic walk home.
        const bool mined = loaded && std::any_of(v.bombs().begin(), v.bombs().end(), [&](const auto& b) {
            return b.owner != a.team && b.owner != v.ally() && a.tile.chebyshev_dist(b.tile) <= 2;
        });
        // Across a channel a visible ant may be unable to pursue. Keep a
        // safe crossing unless it can actually reach the returning Thief.
        const bool pursued = loaded && distance <= 4 && (!tactics.island_play || hazard ||
            earliest_enemy_contact_ticks(v, a.tile, 24) <= 24);
        if (loaded && a.hp > 1 && a.tile.chebyshev_dist(hill.entrance) > 3 &&
            (mined || pursued || (a.hp <= 6 && now < job.hurt_until) || now < job.evade_until)) {
            if (c.ledger.take(a.id, survival) && ready && now >= job.retry &&
                (now >= job.evade_until || job.landing || stunned || a.idle() || hazard)) {
                AntView source;
                source.tile = a.tile;
                if (mined) for (const auto& b : v.bombs()) if (a.tile.chebyshev_dist(b.tile) <= 2) source.tile = b.tile;
                const auto dest = safe_escape_tile(v, a, nearest && distance <= 4 ? *nearest : source, tactics, hill.entrance, true);
                if (dest.x >= 0 && (!tactics.island_play || hazard || mined ||
                    dest.chebyshev_dist(hill.entrance) < a.tile.chebyshev_dist(hill.entrance))) {
                    c.orders.move({a.id}, dest, Priority::Urgent);
                    job.evade_until = now + 40u;
                    job.retry = now + 16u;
                    continue;
                }
            } else continue;
        }
        const bool preventive = wounded && (a.hp <= 3 || distance <= 5 || now < job.hurt_until ||
            a.tile.chebyshev_dist(hill.queue) > 8 || c.ledger.owner(a.id) == StandardBot::kRetreat);
        if (hazard && !loaded && !wounded && a.type != Type::Thief && !knock_landing(v, *hazard, a).dangerous() &&
            v.grid().terrain_class_at(a.tile) == sim::movement::kTerrainMud) {
            tactics.retreat_requests.push_back(a.id);
            tactics.retreat_threats[a.id] = hazard->tile;
            continue;
        }
        const bool top_up = ((a.type == Type::Combat || a.type == Type::Fire) && a.hp <= 6) ||
                            ((a.type == Type::Bomber || a.type == Type::Thief) && a.hp <= 4);
        if (job.healing && a.state == State::EnteringBase) {
            c.ledger.take(a.id, survival);
            continue;
        }
        const bool defending = thief_at_own_hole && a.hp >= 5 && a.tile.chebyshev_dist(hill.raid) <= 5;
        if (v.hill_enterable() && (preventive || job.healing || a.hp <= 3 || (top_up && !defending && a.tile.chebyshev_dist(hill.queue) <= 9))) {
            const int32_t walk = home_distance(v, a, hill);
            if (walk < kNoContact && (preventive || job.healing || a.hp <= 2 || (top_up && walk <= 8) ||
                (a.hp <= 3 && (walk <= 18 || distance <= 5 || now < job.hurt_until))) && c.ledger.take(a.id, survival)) {
                if (ready && (!job.healing || job.landing || now >= job.retry)) {
                    const Tile side = hazard && a.hp > 1 ? safe_escape_tile(v, a, *hazard, tactics, hill.entrance, true) : Tile{-1, -1};
                    if (side.x >= 0) c.orders.move({a.id}, side, Priority::Urgent);
                    else home.push_back(a.id);
                    job.retry = now + (a.idle() ? 16u : 80u);
                }
                job.healing = true;
                continue;
            }
        }
        if (preventive && (nearest || job.healing)) {
            c.ledger.take(a.id, survival);
            if (ready && nearest && distance <= 5 && now >= job.retry) {
                const auto side = safe_escape_tile(v, a, *nearest, tactics, hill.entrance, true);
                if (side.x >= 0) c.orders.move({a.id}, side, Priority::Urgent);
                job.retry = now + 16u;
            }
            continue;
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
                strike_once(*strike);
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

            continue;
        }
        if (counter && (v.mine().size() > tactics.reserve_of(v) || a.type == Type::Fire) && !hazard && attackable(v, *nearest, a.type == Type::Fire) && TradeEvaluator{v}.score(a, *nearest) >= 0) {
            if (c.ledger.take(a.id, survival)) strike_once(*nearest);
        } else {
            const Tile escape = safe_escape_tile(v, a, hazard ? *hazard : *nearest, tactics, hill.entrance);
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
            if (a->hp == 1 && !(hill.present && cmd.type == sim::CommandType::GroupMove && tile == hill.entrance)) {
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
