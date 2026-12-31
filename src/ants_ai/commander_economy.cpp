// The harvest step of a look: one owner per ant (Issue #701), then HarvestTask; the Phase 16 Cheerio reserve.
#include "commander_state.hpp"

#include <algorithm>

namespace ants::ai {

HarvestTask::Params CommanderBot::State::harvesting() {
    HarvestTask::Params p;
    p.extra_types = 0x3f;
    p.cantgo_aware = true;
    p.denial_order = true;
    p.fire_aware = true;
    p.bank_quiet = true;
    p.gate_gap_ticks = 47;
    p.max_ants_per_look = 8;
    return p;
}

// Issue #701: the one owner of an empty ant whose ledger role is its own at the harvest step. Every owner but
// Harvest reserves the ant from HarvestTask. The reasons are pure tests of this look's state; their order only names
// the owner (the old flag expression reserved the ant when any of them held).
CommanderBot::State::Owner CommanderBot::State::harvest_owner(const BotView& v, const AntView& a, const Member& m) const {
    if (repairing && m.role == Role::Fire) return Owner::Repair;
    if (m.recovering || ((params.peel_defense || params.chase_leash) && !a.idle() && v.tick() < m.memory.retreat_until)) return Owner::Recovery;
    // Phase 24.1: the Fire Ant of a lock that already burns stays at the ring to re-light it.
    if (locking && lock_burning && m.role == Role::Fire) return Owner::Standby;
    // Phase 25: the Fire Ant keeping a hole ring alive.
    if (ring_side != RingSide::None && m.role == Role::Fire) return Owner::Ring;
    // An idle one bound for a contested pile waits for contest_harvest's click. Phase 23.1: not one that
    // contest_harvest could not click this look (HarvestTask takes it at once instead of leaving it idle).
    if (a.idle() && !contest_held(v, a.id) && contest_pile(v, a) >= 0) return Owner::Contest;
    if (minefield && a.hp <= GateInfo::kBombHp) return Owner::MineSafe;
    if (lockout && (a.type == Type::Combat || a.type == Type::Fire || a.type == Type::Swimmer)) return Owner::Lockout;
    if (pursuit && a.type == Type::Swimmer) return Owner::Pursuit;
    // Phase 26.3: trapped non-Fire ants inside a dynamic fire cage must not spam unreachable harvest clicks (CantGo loop).
    if (params.cage_breach && fire_caged && a.type != Type::Fire && trapped_in_fire_cage(v, a)) return Owner::Order;
    // Phase 26.4/26.5: hold Combat Ants actively surrounding a fire-wall cager at d == 1 for up to 60 ticks so they
    // strike the instant it steps off, without parking indefinitely if the cager sits still or another enemy closes in.
    if (params.cage_breach && cage_alert && cage_caster != 0 && a.type == Type::Combat &&
        !a.holding && !a.carried_points && a.hp > 2 &&
        (m.memory.cage_hold_since == 0 || v.tick() < m.memory.cage_hold_since + 60u)) {
        const bool other_foe_close = any_enemy(v, [&](const AntView& o) {
            return o.id != cage_caster && !v.grid().has_fire_at(o.tile) && a.tile.chebyshev_dist(o.tile) <= 6;
        });
        if (!other_foe_close) {
            for (const AntView* e : enemies(v)) {
                if (e->id == cage_caster && v.grid().has_fire_at(e->tile) && a.tile.chebyshev_dist(e->tile) <= 1) {
                    return Owner::Order;
                }
            }
        }
    }
    // Phase 26.3/26.4/26.5: hold an active combo/rescue attacker off food while its target is still in range or recovering
    // from knockback/flinch/stun so HarvestTask never yanks fighters away mid-combo or mid-rescue.
    // Non-Combat 1-HP fighters also keep a brief 1.0s post-hit hold at d <= 3 so Hit 2/Hit 3 follow-throughs fire.
    if (params.peel_defense && m.memory.combo_target != 0 && v.tick() < m.memory.combo_until &&
        !a.holding && !a.carried_points) {
        const bool walking_on = a.state == sim::UnitState::Walking && m.memory.chase_target == m.memory.combo_target;
        const bool fresh_1hp_follow = a.type != Type::Combat &&
            (a.type == Type::Worker || a.type == Type::Fire || a.type == Type::Bomber || a.type == Type::Thief) &&
            v.tick() + 40u >= m.memory.combo_until && a.hp > m.retreat_hp && !sole_fire_vip(v, a);
        if (a.type == Type::Combat || walking_on || fresh_1hp_follow) {
            const int32_t hold_r = a.type == Type::Combat ? 6 : (walking_on ? 8 : 3);
            for (const AntView* e : enemies(v)) {
                if (e->id == m.memory.combo_target && e->tile.chebyshev_dist(a.tile) <= hold_r &&
                    threat_ok(v, *e, kTargetable) &&
                    !(fresh_1hp_follow && !walking_on && (e->hp >= 10 || (params.chase_leash && near_enemy_hill_danger(v, a, e)))) &&
                    (a.type != Type::Combat || e->state == sim::UnitState::Knockback ||
                     e->state == sim::UnitState::Flinch || e->state == sim::UnitState::Stunned || e->hp <= 6)) {
                    return Owner::Order;
                }
            }
        }
    }
    // Phase 26.3: while repelling an active home rush, keep healthy nearby home defenders off food so economy()
    // cannot yank them back onto Cheerios between focus-fire swings.
    if (params.peel_defense && v.tick() < home_invasion_until && a.hp >= 3 && !a.holding && !a.carried_points &&
        v.map()->hill(v.seat()).present && a.tile.chebyshev_dist(v.map()->hill(v.seat()).entrance) <= 14 &&
        (a.type == Type::Worker || a.type == Type::Combat)) {
        return Owner::Squad;
    }
    // Phase 23/26.5 (combat_harvest): a squad Combat Ant with no enemy on its leash goes to food instead of waiting
    // (and even during a lingering defend_until window, keep eating when our hill is quiet and no foe is on our leash).
    const bool home_quiet = params.colony_hygiene && v.map() && v.map()->hill(v.seat()).present &&
        !enemy_near(v, v.map()->hill(v.seat()).entrance, 12, kTargetable);
    const bool squad_hold = m.role == Role::Assault && (contested || (defend_until > v.tick() && !home_quiet));
    if (squad_hold && !(m.action == Action::Harvest && (squad_free(v, a) || (home_quiet && leash_on(v) && !leashed(v, a))))) return Owner::Squad;
    if (m.role == Role::Escort) return Owner::Escort;
    if (m.action != Action::Harvest) return Owner::Order;
    if ((long_haul || crossing.active()) && v.tick() < m.retry) return Owner::Fetch;
    return Owner::Harvest;
}

void CommanderBot::State::economy(const BotView& v, GatedOrders& out) {
    // One owner per ant: a carrier is the doorway's and the harvest's, an ant a ledger task holds is that task's,
    // and every other ant is the harvest's unless harvest_owner names another owner, which reserves it.
    for (const auto& a : v.mine()) {
        auto& m = members[a.id];
        if (a.holding || a.carried_points) m.owner = Owner::Carrier;
        else if (assignment(a.id) != m.role) m.owner = Owner::Task;
        else {
            m.owner = harvest_owner(v, a, m);
            if (m.owner != Owner::Harvest) ledger.take(a.id, reserved);
        }
    }
    auto p = harvesting();
    if (race_reserves) {
        // Rank by points left / round-trip ticks. A contested bite also
        // denies its value to the rival. HarvestTask fades that bonus over time.
        p.rank_by_remaining = true;
        p.deny_one_percent = 200;
    }
    // Small allied crews need short trips more than distant contested food.
    if (opening_crew <= 3 && v.ally() < sim::MAX_PLAYERS) p.denial_order = false;
    // Refresh blocked routes sooner while temporary bridges change.
    if (connected) p.reask_ticks = 180;
    p.rescue = !guide || !doorway.usable();
    // Phase 16: drain equal contested food before the food only we reach, and
    // keep the Cheerios beside the hill for heals, a hatch or the final bank.
    p.contested_trip_percent = params.contested_trip_percent;
    // Phase 18: cheerio_situational holds the reserve case by case (hold_cheerios).
    const bool reserve = hold_cheerios(v) && !reserve_released(v);
    if (reserve) ++stats.cheerio_holds;
    p.reserve_value = reserve ? kReserveValue : uint16_t{0};
    harvest.set_params(p);
    // Phase 24: after the owners above, so the priority only orders the ants that are the harvest's this look.
    midfield(v);
    // Phase 26: keep our sole living Fire Ant (AssetValue VIP) off deep/contested piles unless escorted.
    if (params.colony_hygiene && !sealed && !connected && v.map()->hill(v.seat()).present) {
        for (const auto& a : v.mine()) {
            if (!sole_fire_vip(v, a) || a.holding || a.carried_points || members[a.id].owner != Owner::Harvest) continue;
            if (escorts_near(v, a) > 0) continue;
            // Reserve from general HarvestTask if any safe home pile exists and send directly to the safest home pile.
            const auto& map = *v.map();
            const PileInfo* safe_home = nullptr;
            int32_t best_cost = 1 << 28;
            for (const auto& pv : v.piles()) {
                const auto* info = map.pile(pv.index);
                if (!info || !pv.remaining || !info->approach[v.seat()].reachable()) continue;
                const auto lit = limits.find(pv.index);
                if (lit != limits.end() && lit->second == 0) continue;
                if (reserve && reserve_pile(v, *info)) continue;
                const auto z = zones.find(info->bite_index);
                if (z != zones.end() && z->second.ratio >= 55) continue;
                if (enemy_near(v, pv.anchor, 6)) continue;
                const int32_t c = info->approach[v.seat()].cost;
                if (c < best_cost) {
                    best_cost = c;
                    safe_home = info;
                }
            }
            const bool threatened_mid = std::any_of(v.piles().begin(), v.piles().end(), [&](const PileView& pv) {
                const auto* info = map.pile(pv.index);
                if (!info) return false;
                const auto z = zones.find(info->bite_index);
                return (z != zones.end() && z->second.ratio >= 55) || enemy_near(v, pv.anchor, 6);
            });
            // Only reserve the sole Fire Ant from general HarvestTask when an uncontested safe home pile exists
            // (never freeze it idle after home piles are exhausted!).
            if (threatened_mid && safe_home) {
                ledger.take(a.id, reserved);
                if (a.idle() && !v.has_pending_path(a.id) && a.takes_orders()) {
                    Orders safe_work;
                    safe_work.move({a.id}, safe_home->approach[v.seat()].click);
                    if (issue(v, out, safe_work.intents().front())) return;
                }
            }
        }
    }
    if (reserve && keep_reserve(v, out)) return;
    if (v.fog_of_war() && dispatch_explore(v, out)) return;
    dispatch_task(harvest, v, out);
}

bool CommanderBot::State::reserve_pile(const BotView& v, const PileInfo& info) const {
    // HarvestTask's Safe class: no other team reaches the pile within 130% of our walk.
    const int32_t own = info.approach[v.seat()].cost;
    if (own < 0 || info.value < kReserveValue) return false;
    for (uint8_t t = 0; t < sim::MAX_PLAYERS; ++t) {
        const auto& row = v.rows()[t];
        if (t == v.seat() || !row.present || row.dropped) continue;
        const int32_t cost = info.approach[t].cost;
        if (cost >= 0 && static_cast<int64_t>(cost) * 100 <= static_cast<int64_t>(own) * 130) return false;
    }
    return true;
}

bool CommanderBot::State::reserve_released(const BotView& v) const {
    uint32_t units = 0;
    for (const auto& p : v.piles()) {
        const auto* info = v.map()->pile(p.index);
        if (info && reserve_pile(v, *info)) units += p.remaining;
    }
    if (!units) return true;
    // Bank the reserve before the clock runs out: about three seconds a unit through one gate.
    if (static_cast<uint64_t>(v.ticks_left()) < 600ull + 60ull * units) return true;
    // A colony that cannot afford its next hatch takes the quick points.
    return v.eggs() && !v.hatching() && v.mine().size() <= 2 && v.score() < 200;
}

bool CommanderBot::State::keep_reserve(const BotView& v, GatedOrders& out) {
    // An ant that ate a Cheerio walks back to it after banking. Stop it once,
    // so HarvestTask can send it to ordinary food.
    for (const auto& a : v.mine()) {
        auto& snack = members[a.id].memory.snack;
        const bool bite = snack.x >= 0;
        uint32_t pile = 0;
        Tile site{-1, -1};
        if (bite) site = snack;
        else if (harvest.assigned_pile(a.id, pile)) {
            const auto* info = v.map()->pile(pile);
            if (info) site = info->anchor;
        }
        if (site.x < 0) continue;
        if (a.idle() && bite) {
            snack = Tile{-1, -1};
            continue;
        }
        if (a.holding || a.carried_points || a.state != sim::UnitState::Walking || members[a.id].action == Action::Heal) continue;
        const auto food = v.grid().in_bounds(site) ? v.grid().food_object_at_cell(site) : -1;
        const PileInfo* info = nullptr;
        for (const auto& p : v.map()->piles()) {
            if (static_cast<int32_t>(p.index) == food || p.anchor == site) {
                info = &p;
                break;
            }
        }
        if (!info || !reserve_pile(v, *info)) {
            if (bite) snack = Tile{-1, -1};
            continue;
        }
        Orders hold;
        hold.stop({a.id});
        if (issue(v, out, hold.intents().front())) {
            snack = Tile{-1, -1};
            return true;
        }
    }
    return false;
}

}  // namespace ants::ai
