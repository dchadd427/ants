// Issue #794 Stage 1C: one movement-order and interrupt policy for the CommanderBot chase producers.
//
// The playtest replays showed Combat Ants whose walk was cut every 4 to 12 ticks: pursue() (combat), guard_hill(),
// punish_rush() and step_rush_peel() each sent the same ants at a target of their own, and each had its own copy of
// an "already walking at it" check (a shift/32/24 throttle, a 35-tick chasing_other, a 40-tick all-guards check, a
// 60-tick already_on_threat) that only knew its own target. A walk that one producer commits here is kept against
// every producer, for the same or for another target (Stage 1C-R2 order):
//   1. released at once when its committed victim is dead or gone (as chasing_other was);
//   2. never kept against a mandatory interrupt: melee continuation (its own victim, or any foe for a move, within
//      2 tiles), a doorstep raid (a Thief within 3 tiles of our raid tile, or leaving with loot; never the walk's own
//      victim, nor while that victim still raids the doorstep: no raider ping-pong), a lethal finish (4 tiles at a
//      foe of 4 HP or less), a foe in knockback/flinch within the 5-tile prequeue reach (landing prep) or the enemy
//      striking this ant (survival). The identical click (the same order kind, below) changes nothing, so it is never
//      an interrupt;
//   3. then every click is held kWalkCommitTicks from the commit. Past that only the identical click (the same
//      victim still on the committed tile, or the same move goal) is held, and only while the walk advances: once
//      the ant has gone kWalkRetryTicks without a tile advance (progress is tracked each look) it is retried.
// Survival, heal, retreat, shore, fire-cage and MudHump chain orders do not ask: they are never held.
// chase() is the one attack click of these producers: resolve_click() decides each admitted ant's follow-up lane
// (and an Attacking ant's knockback/flinch prequeue) from its own committed victim, so a filtered switcher can never
// cost a continuing mate its lane, and a target switch is never a follow-up click (Item 6).
// Kills187 keeps its whole-squad focus pacing: walk_held and the follow-up discipline are Score-mode rules.
// guard_posted() bounds a HillGuard post (kGuardPostTicks, renewed by guard_hill only while the Thief stays on
// the mound); bomber_reserved() keeps a Bomber out of melee peels unless its own attacker is on it or it is the
// last local answer at the doorstep.
#include "commander_state.hpp"

#include <algorithm>

namespace ants::ai {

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
    const AntView* victim = nullptr;
    for (const AntView* e : enemies(v)) if (e->id == m.walk_victim && e->hp > 0) victim = e;
    if (m.walk_victim != 0 && victim == nullptr) return false;
    // The identical click: the same order kind and the same victim still on the committed tile, or the same move goal.
    const bool identical = goal.x >= 0 ? !m.walk_attack && goal == m.walk_goal
                                       : foe != nullptr && m.walk_attack && foe->id == m.walk_victim && foe->tile == m.walk_goal;
    if (foe != nullptr && !identical) {
        const int32_t d = a.tile.chebyshev_dist(foe->tile);
        const auto hit = struck.find(a.id);
        // Stage 1C-R3: a doorstep raider other than the walk's own victim, unless that victim is still one itself.
        const bool door = doorstep_raid(v, *foe) && foe != victim && !(victim != nullptr && doorstep_raid(v, *victim));
        const bool landing = d <= 5 && (foe->state == sim::UnitState::Knockback || foe->state == sim::UnitState::Flinch);
        if ((d <= 2 && (victim == nullptr || foe == victim)) || door || (foe->hp <= 4 && d <= 4) || landing ||
            (hit != struck.end() && hit->second.enemy == foe->id)) return false;
    }
    return v.tick() - m.walk_commit < kWalkCommitTicks || (identical && v.tick() - m.walk_moved < kWalkRetryTicks);
}

void CommanderBot::State::commit_walks(const BotView& v, uint32_t victim) {
    for (const uint32_t id : last_issued_ants) {
        auto& m = members[id].memory;
        m.walk_commit = m.walk_moved = v.tick();
        m.walk_goal = last_issued_tile;
        m.walk_victim = victim;
        m.walk_attack = last_issued_attack;
    }
}

bool CommanderBot::State::chase(const BotView& v, GatedOrders& out, const std::vector<uint32_t>& ids, const AntView& victim, bool commit,
                                int32_t need) {
    Orders order;
    order.attack(ids, victim.tile, Priority::Urgent, true);
    chase_victim = victim.id;
    chase_need = need;
    const bool ok = issue(v, out, order.intents().front());
    chase_victim = 0;
    chase_need = 0;
    if (ok && commit) commit_walks(v, victim.id);
    return ok;
}

bool CommanderBot::State::chases(const BotView& v, uint32_t id) const {
    if (chase_victim == 0 || v.game_mode() == sim::GameMode::Kills187) return true;
    const auto it = members.find(id);
    if (it == members.end()) return false;
    const auto& m = it->second.memory;
    return m.chase_target == chase_victim || (m.combo_target == chase_victim && v.tick() < m.combo_until);
}

bool CommanderBot::State::leash_bars(const BotView& v, const AntView& a, const AntView& e) const {
    if (!params.chase_leash || doorstep_raid(v, e)) return false;
    const auto it = members.find(a.id);
    if (it == members.end()) return false;
    const auto& m = it->second.memory;
    return (m.shun_enemy == e.id && v.tick() < m.shun_until) || v.tick() < m.leash_until;
}

bool CommanderBot::State::guard_posted(const BotView& v, const AntView& a) const {
    if (a.type != Type::Combat || !v.map()) return false;
    const auto it = members.find(a.id);   // (Stage 1C-R3: the lease lives in Memory, so a role change keeps it)
    if (it == members.end() || v.tick() >= it->second.memory.guard_until) return false;
    const auto& home = v.map()->hill(v.seat());
    return home.present && any_enemy(v, [&](const AntView& e) {
        return e.type == Type::Thief && e.hp > 0 && e.tile.chebyshev_dist(home.raid) <= 2;
    });
}

bool CommanderBot::State::bomber_reserved(const BotView& v, const AntView& a, const AntView& foe) const {
    if (a.type != Type::Bomber) return false;
    // Self-defense: only against the enemy striking it now, beside it (not an old hit and a different enemy).
    const auto hit = struck.find(a.id);
    if (hit != struck.end() && hit->second.enemy == foe.id && a.tile.chebyshev_dist(foe.tile) <= 1) return false;
    const auto& home = v.map()->hill(v.seat());
    if (!home.present || foe.tile.chebyshev_dist(home.raid) > 3) return true;
    // Doorstep last resort: no Combat Ant or Worker in reach of this foe, on its ground and free, can answer it.
    // (Stage 1C-R3: as the peels recruit: a HillGuard post is no answer, and a Worker only within the 7-tile rescue reach.)
    const auto& map = *v.map();
    const int32_t side = map.ant_component(v.seat(), foe.tile);
    const auto reach = static_cast<int32_t>(params.thief_guard_reach);
    return std::any_of(v.mine().begin(), v.mine().end(), [&](const AntView& o) {
        if ((o.type != Type::Combat && o.type != Type::Worker) || !o.takes_orders() || o.hp < 3 || o.holding ||
            o.carried_points || o.tile.chebyshev_dist(foe.tile) > (o.type == Type::Worker ? std::min(reach, 7) : reach) ||
            v.has_pending_path(o.id) || pilot(o.id) || (side >= 0 && map.ant_component(v.seat(), o.tile) != side) ||
            fire_tile_blocked(v, o, foe.tile) || guard_posted(v, o) || walk_held(v, o, &foe)) return false;
        const auto mt = members.find(o.id);
        return mt == members.end() || (!mt->second.recovering && mt->second.action != Action::Heal);
    });
}

}  // namespace ants::ai
