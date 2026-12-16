#include "ants_ai/trade_evaluator.hpp"

#include "standard_tasks_shared.hpp"

namespace ants::ai {

Landing knock_landing(const BotView& v, const AntView& attacker, const AntView& victim) {
    const auto pos = victim.tile;
    if (!v.has_grid()) return {pos};
    const auto& grid = v.grid();
    const int32_t range = attacker.type == sim::AntType::Combat ? 4 : 1;
    const int dir = sim::movement::dir_from_delta(pos.y - attacker.tile.y, pos.x - attacker.tile.x);
    for (int offset : {0, 1, -1, 2, -2}) {
        const auto d = static_cast<uint8_t>((dir + offset + 8) % 8);
        const auto delta = sim::movement::dir_delta(d);
        const sim::TileCoord t{pos.x + range * delta.dcol, pos.y + range * delta.drow};
        if (!grid.in_bounds(t) || (!grid.has_fire_at(t) && grid.is_solid_object(t))) continue;
        bool blocked = false;
        for (const auto& h : grid.anthills()) {
            const int32_t x = t.x - static_cast<int32_t>(h.x);
            const int32_t y = t.y - static_cast<int32_t>(h.y);
            if ((x >= 0 && x < 4 && y >= 0 && y < 4) ||
                (x >= 0 && x < 3 && y == -1 && !v.walk_context().dropped(h.team_id))) blocked = true;
        }
        if (blocked) continue;
        if (grid.has_fire_at(t)) {
            if (victim.type == sim::AntType::Fire) return {t, d, Hazard::FireRecovery, 6};
            return {t, d, Hazard::EnemyFire};
        }
        if (grid.terrain_class_at(t) == sim::movement::kTerrainWater && !grid.get_cell(t).has_completed_bridge() &&
            victim.type != sim::AntType::Swimmer) return {t, d, Hazard::Water};
        return {t, d};
    }
    return {pos};
}

sim::TileCoord TradeEvaluator::regroup_tile(const AntView& lead, const AntView& target,
                                             const std::vector<const AntView*>& defenders, uint32_t cap) const {
    if (defenders.size() < 2 || lead.tile.chebyshev_dist(target.tile) > 3 || target.hp <= blow_damage(lead.type))
        return {-1, -1};
    Strength local;
    const AntView* backup = nullptr;
    for (const auto* ally : defenders) {
        const int32_t gap = ally->tile.chebyshev_dist(target.tile);
        if (gap <= 3 || ally->tile.chebyshev_dist(lead.tile) <= 1) local.add(ally->hp, blow_damage(ally->type));
        else if (gap <= 10 && (!backup || gap < backup->tile.chebyshev_dist(target.tile))) backup = ally;
    }
    if (backup) {
        const Strength pack = enemy_strength(view, target.tile, 4, 0u, cap);
        if (pack.n >= 2 && local.value() < pack.value()) {
            return {lead.tile.x + 2 * standard_detail::sign_i32(backup->tile.x - lead.tile.x),
                    lead.tile.y + 2 * standard_detail::sign_i32(backup->tile.y - lead.tile.y)};
        }
    }
    return {-1, -1};
}

int32_t TradeEvaluator::score(const AntView& ours, const AntView& enemy) const {
    const auto hit = knock_landing(view, ours, enemy);
    const auto back = knock_landing(view, enemy, ours);
    if (back.dangerous()) return -1000;
    for (const auto& e : view.others()) {
        if (!e.hp || e.team == view.ally() || e.id == enemy.id) continue;
        if (ours.tile.chebyshev_dist(e.tile) <= (e.type == sim::AntType::Combat ? 3 : 2) &&
            knock_landing(view, e, ours).dangerous()) return -1000;
    }
    if (hit.hazard == Hazard::Water || enemy.hp <= blow_damage(ours.type)) return 1000;
    if (hit.hazard == Hazard::FireRecovery && ours.type == sim::AntType::Fire && ours.hp < enemy.hp) return -500;
    return (hit.hazard == Hazard::EnemyFire ? 120 : 0) + hit.recovery_ticks - back.recovery_ticks +
           (back.hazard == Hazard::FireRecovery ? 42 : 0) - (hit.hazard == Hazard::FireRecovery ? 42 : 0) +
           static_cast<int32_t>(ours.hp) - static_cast<int32_t>(enemy.hp) +
           4 * (static_cast<int32_t>(blow_damage(ours.type)) - static_cast<int32_t>(blow_damage(enemy.type)));
}

sim::TileCoord TradeEvaluator::fire_safe_approach_tile(const AntView& ours, const AntView& enemy) const {
    sim::TileCoord best{-1, -1};
    if (!view.has_grid()) return best;
    int32_t highest = -400;
    for (int32_t dy = -1; dy <= 1; ++dy) {
        for (int32_t dx = -1; dx <= 1; ++dx) {
            const sim::TileCoord t{enemy.tile.x + dx, enemy.tile.y + dy};
            if (t == enemy.tile || !view.grid().in_bounds(t) || view.powerup_at(t) || view.grid().has_bomb_at(t)) continue;
            if (t != ours.tile && (standard_detail::occupied(view, t) ||
                !(MapInfo::walkable(view.grid(), ours.team, t, view.walk_context()) ||
                  (ours.type == sim::AntType::Fire && view.grid().has_fire_at(t))))) continue;
            AntView from = ours;
            from.tile = t;
            const int32_t value = score(from, enemy) - 5 * t.chebyshev_dist(ours.tile);
            if (value > highest) {
                best = t;
                highest = value;
            }
        }
    }
    return best;
}

}  // namespace ants::ai
