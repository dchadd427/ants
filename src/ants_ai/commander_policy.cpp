// Issue #794 Stage 1C: one movement-order and interrupt policy for the CommanderBot chase producers.
//
// The playtest replays showed Combat Ants whose walk was cut every 4 to 12 ticks: pursue() (combat), guard_hill(),
// punish_rush() and step_rush_peel() each sent the same ants at a target of their own, and each had its own copy of
// an "already walking at it" check (a shift/32/24 throttle, a 35-tick chasing_other, a 40-tick all-guards check, a
// 60-tick already_on_threat) that only knew its own target. A walk that one producer commits here is kept against
// every producer, for the same or for another target:
//   - kWalkCommitTicks while the ant advances tiles, kWalkRetryTicks while it does not (then it is retried);
//   - the identical click (same victim on the same tile, or the same move goal) is held up to 2 * kWalkRetryTicks
//     while the walk advances, so a producer re-aiming every look never restarts a walk that is getting there;
//   - never against a doorstep raid (a Thief within 3 tiles of our raid tile, or leaving with loot), a lethal
//     close-range finish (2 tiles, or 4 at a foe of 4 HP or less) or a foe in knockback/flinch (landing prep),
//     except an ant still stuck on its first mud tile: re-clicking it there only restarts the mud hump;
//   - survival, heal, retreat, shore, fire-cage and MudHump chain orders do not ask: they are never held.
// Kills187 keeps its whole-squad focus pacing: walk_held and same_victim are Score-mode rules.
// guard_posted() bounds a HillGuard post (kGuardPostTicks, renewed by guard_hill only while the Thief stays on
// the mound); bomber_reserved() keeps a Bomber out of melee peels unless it is struck or it is the last resort.
#include "commander_state.hpp"

#include <algorithm>

#include "ants_sim/movement_tables.hpp"

namespace ants::ai {

namespace {

const AntView* own_ant(const BotView& v, uint32_t id) {
    const auto it = std::find_if(v.mine().begin(), v.mine().end(), [id](const AntView& a) { return a.id == id; });
    return it == v.mine().end() ? nullptr : &*it;
}

}  // namespace

bool CommanderBot::State::doorstep_raid(const BotView& v, const AntView& e) const {
    if (e.type != Type::Thief || !v.map()) return false;
    const auto& home = v.map()->hill(v.seat());
    if (!home.present) return false;
    const int32_t d = e.tile.chebyshev_dist(home.raid);
    const bool loot = e.holding || e.carried_points;
    return d <= 3 || (loot && d <= static_cast<int32_t>(params.thief_guard_radius) + 4);
}

bool CommanderBot::State::walk_held(const BotView& v, const AntView& a, const AntView* foe, Tile goal) const {
    // (Kills187: the brawl's focus_ticks pacing owns the clicks; this policy is Score play only.)
    if (!params.smart_clicks || a.state != sim::UnitState::Walking || v.game_mode() == sim::GameMode::Kills187) return false;
    const auto it = members.find(a.id);
    if (it == members.end()) return false;
    const auto& m = it->second.memory;
    if (m.walk_commit == 0 || v.tick() < m.walk_commit) return false;
    const uint64_t age = v.tick() - m.walk_commit;
    const bool progressed = a.tile != m.walk_from;
    const bool attack = goal.x < 0;
    const bool same = attack ? (foe != nullptr && foe->id == m.walk_victim) : (m.walk_victim == 0 && goal == m.walk_goal);
    // The identical click (same victim still on the clicked tile, or the same move) changes nothing: an advancing walk
    // keeps it up to 2 * kWalkRetryTicks. Any other click waits kWalkCommitTicks (advancing) or kWalkRetryTicks (not).
    const bool identical = same && (!attack || foe->tile == m.walk_goal);
    if (identical && progressed && age < 2 * kWalkRetryTicks && (foe == nullptr || a.tile.chebyshev_dist(foe->tile) > 2)) return true;
    if (age >= kWalkRetryTicks || (progressed && age >= kWalkCommitTicks)) return false;
    if (foe != nullptr) {
        const int32_t d = a.tile.chebyshev_dist(foe->tile);
        if (d <= 2) return false;                                                  // melee continuation / finish
        if (same) return true;
        if (doorstep_raid(v, *foe)) return false;                                  // doorstep raid emergency
        // A walker that has not left its mud tile is only reset by a switch (the mud step restarts): it cannot reach
        // a finish or a landing in time, so those two exemptions wait for the commit there.
        const bool mud_bound = !progressed && v.has_grid() && v.grid().in_bounds(a.tile) &&
                               v.grid().terrain_class_at(a.tile) == sim::movement::kTerrainMud;
        if (mud_bound) return true;
        if (foe->hp <= 4 && d <= 4) return false;                                  // lethal close-range finish
        if (foe->state == sim::UnitState::Knockback || foe->state == sim::UnitState::Flinch) return false;
    }
    return true;
}

void CommanderBot::State::commit_walks(const BotView& v, uint32_t victim) {
    for (const uint32_t id : last_issued_ants) {
        const AntView* a = own_ant(v, id);
        if (a == nullptr) continue;
        auto& m = members[id].memory;
        m.walk_commit = v.tick();
        m.walk_from = a->tile;
        m.walk_goal = last_issued_tile;
        m.walk_victim = victim;
    }
}

bool CommanderBot::State::leash_bars(const BotView& v, const AntView& a, const AntView& e) const {
    if (!params.chase_leash || doorstep_raid(v, e)) return false;
    const auto it = members.find(a.id);
    if (it == members.end()) return false;
    const auto& m = it->second.memory;
    return (m.shun_enemy == e.id && v.tick() < m.shun_until) || v.tick() < m.leash_until;
}

bool CommanderBot::State::same_victim(const BotView& v, const std::vector<uint32_t>& ids, const AntView& victim) const {
    if (v.game_mode() == sim::GameMode::Kills187) return true;   // (the brawl keeps its follow-up lane)
    if (ids.empty()) return false;
    // Every retained attacker's committed chase or live combo is this victim: a target switch is never a follow-up click.
    return std::all_of(ids.begin(), ids.end(), [&](uint32_t id) {
        const auto it = members.find(id);
        if (it == members.end()) return false;
        const auto& m = it->second.memory;
        return m.chase_target == victim.id || (m.combo_target == victim.id && v.tick() < m.combo_until);
    });
}

bool CommanderBot::State::guard_posted(const BotView& v, const AntView& a) const {
    if (a.type != Type::Combat || !v.map()) return false;
    const auto it = members.find(a.id);
    if (it == members.end() || it->second.action != Action::Guard || v.tick() >= it->second.retry) return false;
    const auto& home = v.map()->hill(v.seat());
    return home.present && any_enemy(v, [&](const AntView& e) {
        return e.type == Type::Thief && e.hp > 0 && e.tile.chebyshev_dist(home.raid) <= 2;
    });
}

bool CommanderBot::State::bomber_reserved(const BotView& v, const AntView& a, const AntView& foe) const {
    if (a.type != Type::Bomber) return false;
    const auto it = members.find(a.id);
    if (struck.count(a.id) != 0 || (it != members.end() && it->second.memory.recent_hits >= 2)) return false;   // self-defense
    const auto& home = v.map()->hill(v.seat());
    if (!home.present || foe.tile.chebyshev_dist(home.raid) > 3) return true;
    // Doorstep last resort: no free Combat Ant or Worker can answer.
    return std::any_of(v.mine().begin(), v.mine().end(), [&](const AntView& o) {
        if ((o.type != Type::Combat && o.type != Type::Worker) || !o.takes_orders() || o.hp < 3 || o.holding || o.carried_points) return false;
        const auto mt = members.find(o.id);
        return mt == members.end() || (!mt->second.recovering && mt->second.action != Action::Heal);
    });
}

}  // namespace ants::ai
