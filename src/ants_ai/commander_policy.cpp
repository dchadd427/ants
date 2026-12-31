// Commander R5: single central per-ant order-arbitration and commitment policy.
//
// Every spatial/special/stop/chain order from State::run() and MudHump passes through admit_ant() inside
// resolve_click() / issue() / admit_mud_hump():
//   - Unified Member::Memory::Commit (None, Move, Attack, Special, Chain, Stop) with pending-vs-sent lifecycle:
//     issue() records pending_commit while preserving the live commit; only matching Fate::Sent promotes it.
//   - Closed 9-value InterruptReason enum validated live against BotView (Urgent, producer identity, and follow_up
//     grant zero independent override). Kills187 keeps one explicit documented bypass.
//   - Moving victims at d <= 2 match Attack commitments by victim_id (engine tracks victim at movement_system.cpp:841-855);
//     ready melee d <= 1, Attacking prequeue, knockback landing prep, >2-tile drift past 24t, and 40t stalls remain allowed.
//   - GroupSpecial commits by (ant, special_subtype, tile, fire/bomb/bridge world state) and releases immediately on world
//     state flip (ring extinguish->relight, Bomber defuse->plant), invalidation, verified emergency, or 40t stall.
//   - Bounded 24-tick per-ant backoff for static rejections (fire_cage, no_walk, unreachable, bomb_route), invalidated
//     immediately on ant tile, target, or route world-signature change.
//   - Central pending-path, already-at-destination, and same-goal heal duplicate suppression.
//   - Read-only queries (is_committed, is_committed_to, can_admit) let guard_hill, step_rush_peel, and bomber_reserved
//     preserve R4 defender-strength accounting (AI68.8, AI68.11) without duplicating gate rules.
#include "commander_state.hpp"

#include <algorithm>
#include <cstdlib>
#include <cstring>

#include "ants_ai/hazard_safety.hpp"
#include "ants_ai/knock.hpp"
#include "ants_sim/movement_tables.hpp"
#include "commander_util.hpp"

namespace ants::ai {

namespace {

bool is_working_state(sim::UnitState s) noexcept {
    switch (s) {
        case sim::UnitState::Attacking:
        case sim::UnitState::HarvestingFood:
        case sim::UnitState::EnteringBase:
        case sim::UnitState::PlantingBomb:
        case sim::UnitState::DefusingBomb:
        case sim::UnitState::PlacingFire:
        case sim::UnitState::ExtinguishingFire:
        case sim::UnitState::BuildingBridge:
        case sim::UnitState::DemolishingBridge:
        case sim::UnitState::PoweringUp:
        case sim::UnitState::Infiltrating: return true;
        default: return false;
    }
}

}  // namespace

const char* CommanderBot::State::interrupt_reason_name(InterruptReason r) noexcept {
    switch (r) {
        case InterruptReason::None: return "none";
        case InterruptReason::Survival: return "survival";
        case InterruptReason::SelfDefense: return "self_defense";
        case InterruptReason::DoorstepRaid: return "doorstep_raid";
        case InterruptReason::LethalFinish: return "lethal_finish";
        case InterruptReason::TargetInvalid: return "target_invalid";
        case InterruptReason::LeashRecall: return "leash_recall";
        case InterruptReason::TimedStep: return "timed_step";
        case InterruptReason::Stalled: return "stalled";
    }
    return "none";
}

uint8_t CommanderBot::State::special_world_mask(const BotView& v, Tile t) {
    if (!v.has_grid() || !v.grid().in_bounds(t)) return 0u;
    uint8_t mask = 0u;
    if (v.grid().has_fire_at(t)) mask = static_cast<uint8_t>(mask | 1u);
    if (v.grid().has_bomb_at(t)) mask = static_cast<uint8_t>(mask | 2u);
    if (v.grid().get_cell(t).has_any_bridge()) mask = static_cast<uint8_t>(mask | 4u);
    return mask;
}

uint64_t CommanderBot::State::compute_world_sig(const BotView& v) {
    uint64_t h = 1469598103934665603ull;
    const auto mix = [&](uint64_t x) {
        h ^= x;
        h *= 1099511628211ull;
    };
    mix(static_cast<uint64_t>(v.fire_walls().size()));
    for (const auto& f : v.fire_walls()) {
        mix((static_cast<uint64_t>(static_cast<uint32_t>(f.tile.x)) << 16) ^ static_cast<uint64_t>(static_cast<uint32_t>(f.tile.y)));
    }
    mix(static_cast<uint64_t>(v.bombs().size()));
    for (const auto& b : v.bombs()) {
        mix((static_cast<uint64_t>(static_cast<uint32_t>(b.tile.x)) << 16) ^ static_cast<uint64_t>(static_cast<uint32_t>(b.tile.y)) ^
            (static_cast<uint64_t>(b.owner) << 32));
    }
    mix(static_cast<uint64_t>(v.powerups().size()));
    return h;
}

CommanderBot::State::SpecialKind CommanderBot::State::classify_special(const BotView& v, const AntView& a, Tile t) const {
    if (!v.has_grid() || !v.grid().in_bounds(t)) return SpecialKind::None;
    switch (a.type) {
        case Type::Fire:
            return v.grid().has_fire_at(t) ? SpecialKind::Extinguish : SpecialKind::Ignite;
        case Type::Bomber:
            return v.grid().has_bomb_at(t) ? SpecialKind::Defuse : SpecialKind::Plant;
        case Type::Swimmer:
            return SpecialKind::Bridge;
        case Type::Thief:
            return SpecialKind::Raid;
        default:
            return SpecialKind::None;
    }
}

CommanderBot::State::Commit CommanderBot::State::build_commit(const BotView& v, const AntView& a, const Intent& intent,
                                                              const AntView* foe) const {
    Commit c;
    const auto& cmd = intent.command;
    const Tile goal{cmd.tile_x, cmd.tile_y};
    c.goal = goal;
    c.last_tile = a.tile;
    c.issued_tick = v.tick();
    c.last_progress = v.tick();
    c.holding = a.holding || a.carried_points > 0;
    if (intent.chain != 0u) {
        c.kind = CommitKind::Chain;
        c.chain_id = intent.chain;
        c.pickup = intent.pickup;
        return c;
    }
    switch (cmd.type) {
        case sim::CommandType::GroupMove:
            c.kind = CommitKind::Move;
            c.pickup = intent.pickup;
            c.heal = pending_heal_move;
            if (pending_landing_victim != 0u) {
                c.landing_stage = true;
                c.victim_id = pending_landing_victim;
            }
            break;
        case sim::CommandType::GroupAttack:
            c.kind = CommitKind::Attack;
            c.victim_id = foe != nullptr ? foe->id : 0u;
            break;
        case sim::CommandType::GroupSpecial:
            c.kind = CommitKind::Special;
            c.special = classify_special(v, a, goal);
            c.world_mask = special_world_mask(v, goal);
            break;
        case sim::CommandType::Stop:
            c.kind = CommitKind::Stop;
            break;
        default:
            c.kind = CommitKind::None;
            break;
    }
    return c;
}

void CommanderBot::State::reconcile_commits(const BotView& v) {
    cur_world_sig = compute_world_sig(v);
    for (const auto& a : v.mine()) {
        auto& m = members[a.id];
        auto& c = m.memory.commit;
        if (c.kind == CommitKind::None) {
            c.last_tile = a.tile;
            continue;
        }
        if (a.tile != c.last_tile) {
            c.last_tile = a.tile;
            c.last_progress = v.tick();
        }
        if (is_working_state(a.state)) {
            c.last_progress = v.tick();
        }
        const bool settled_idle = v.tick() >= c.issued_tick + 8u && a.idle() && !v.has_pending_path(a.id);
        if (c.kind == CommitKind::Attack) {
            const AntView* victim = nullptr;
            if (c.victim_id != 0u) {
                for (const AntView* e : enemies(v)) {
                    if (e->id == c.victim_id && e->hp > 0) {
                        victim = e;
                        break;
                    }
                }
            }
            const bool victim_invalid = c.victim_id != 0u &&
                (victim == nullptr || ant_submerged(v, *victim) ||
                 victim->state == sim::UnitState::EnteringBase ||
                 (v.has_grid() && (on_mound(v.grid(), victim->tile) || v.powerup_at(victim->tile) != nullptr)));
            if (victim_invalid || settled_idle || a.state == sim::UnitState::CantGo) {
                c = Commit{};
                c.last_tile = a.tile;
            }
        } else if (c.kind == CommitKind::Special) {
            const uint8_t cur_mask = special_world_mask(v, c.goal);
            bool completed = false;
            switch (c.special) {
                case SpecialKind::Ignite: completed = (cur_mask & 1u) != 0u; break;
                case SpecialKind::Extinguish: completed = (cur_mask & 1u) == 0u; break;
                case SpecialKind::Plant: completed = (cur_mask & 2u) != 0u; break;
                case SpecialKind::Defuse: completed = (cur_mask & 2u) == 0u; break;
                case SpecialKind::Bridge: completed = cur_mask != c.world_mask; break;
                case SpecialKind::Raid: completed = a.holding || a.carried_points > 0 || (v.tick() >= c.issued_tick + 12u && a.idle() && !v.has_pending_path(a.id)); break;
                default: completed = settled_idle; break;
            }
            const bool idle_done = v.tick() >= c.issued_tick + 12u && a.idle() && !v.has_pending_path(a.id);
            if (completed || idle_done || a.state == sim::UnitState::CantGo || a.state == sim::UnitState::Knockback) {
                c = Commit{};
                c.last_tile = a.tile;
            }
        } else if (c.kind == CommitKind::Move) {
            const bool now_holding = a.holding || a.carried_points > 0;
            bool done = settled_idle || a.state == sim::UnitState::CantGo || (now_holding != c.holding);
            if (c.pickup && !v.powerup_at(c.goal)) done = true;
            if (c.heal && a.hp >= 10 && !m.recovering) done = true;
            if (!c.heal && a.tile == c.goal) done = true;
            if (c.landing_stage && c.victim_id != 0u) {
                const AntView* victim = nullptr;
                for (const AntView* e : enemies(v)) {
                    if (e->id == c.victim_id && e->hp > 0) { victim = e; break; }
                }
                if (victim == nullptr || (victim->state != sim::UnitState::Knockback && a.tile.chebyshev_dist(c.goal) <= 1)) {
                    done = true;
                }
            }
            if (done) {
                c = Commit{};
                c.last_tile = a.tile;
            }
        } else if (c.kind == CommitKind::Chain) {
            const bool now_holding = a.holding || a.carried_points > 0;
            if (chain_left == 0u) {
                if (a.tile == c.goal || now_holding != c.holding || a.state == sim::UnitState::HarvestingFood ||
                    settled_idle || a.state == sim::UnitState::CantGo) {
                    c = Commit{};
                    c.last_tile = a.tile;
                } else {
                    // Chain clicks finished releasing; keep remaining transit as a standard Move commit to final goal.
                    c.kind = CommitKind::Move;
                }
            }
        } else if (c.kind == CommitKind::Stop) {
            if (a.idle() || v.tick() >= c.issued_tick + 4u) {
                c = Commit{};
                c.last_tile = a.tile;
            }
        }
    }
}

bool CommanderBot::State::doorstep_raid(const BotView& v, const AntView& e) const {
    if (e.type != Type::Thief || !v.map()) return false;
    const auto& home = v.map()->hill(v.seat());
    if (!home.present) return false;
    const int32_t d = e.tile.chebyshev_dist(home.raid);
    const bool loot = e.holding || e.carried_points;
    return d <= 3 || (loot && d <= static_cast<int32_t>(params.thief_guard_radius) + 4);
}

CommanderBot::State::AdmitResult CommanderBot::State::admit_ant(const BotView& v, const AntView& a, const Intent& intent,
                                                                const AntView* foe, bool from_mud_hump) const {
    // Single explicit documented Kills187 bypass (squad focus_ticks pacing owns 187 clicks).
    if (v.game_mode() == sim::GameMode::Kills187) {
        return AdmitResult{true, nullptr, InterruptReason::None, false, false};
    }

    const auto& c = intent.command;
    const Tile goal{c.tile_x, c.tile_y};
    const auto mit = members.find(a.id);
    const Member* member = mit != members.end() ? &mit->second : nullptr;

    // 1. Bounded 24-tick per-ant backoff for unchanged static rejections (invalidated on tile/goal/route change).
    if (member != nullptr) {
        for (const auto& bo : member->memory.backoffs) {
            if (!bo.active || v.tick() >= bo.until || bo.type != c.type || bo.goal != goal ||
                bo.world_sig != cur_world_sig) continue;
            const bool cage_reason = bo.reason != nullptr && std::strcmp(bo.reason, "fire_cage") == 0;
            if (cage_reason || bo.ant_tile == a.tile) {
                return AdmitResult{false, "blocked_backoff", InterruptReason::None, false, false};
            }
        }
    }

    // Live-validated emergency / continuation predicates against BotView (Urgent/producer/follow_up grant zero override).
    const HillInfo* home = (v.map() && v.map()->hill(v.seat()).present) ? &v.map()->hill(v.seat()) : nullptr;
    const bool is_self_defense = [&]() -> bool {
        if (c.type != sim::CommandType::GroupAttack || foe == nullptr) return false;
        const int32_t d = a.tile.chebyshev_dist(foe->tile);
        const auto hit = struck.find(a.id);
        if (hit != struck.end() && hit->second.enemy == foe->id && d <= 6) return true;
        return member != nullptr && member->memory.recent_hits >= 2 && d <= 1;
    }();
    const bool is_survival = [&]() -> bool {
        if (c.type != sim::CommandType::GroupMove && c.type != sim::CommandType::Stop) return false;
        const int32_t hp_thresh = member != nullptr && member->retreat_hp > 0 ? std::max(member->retreat_hp, 3) : 3;
        const bool critical_hp = a.hp <= hp_thresh || (member != nullptr && member->recovering) ||
            (sole_fire_vip(v, a) && a.hp <= 6 && enemy_near(v, a.tile, 4));
        if (c.type == sim::CommandType::GroupMove) {
            // Critical heal / retreat move toward home or safe tile (excluding redundant same-tile clicks)
            if (critical_hp && home != nullptr &&
                (goal == home->entrance || goal == queue_of(v) || goal.chebyshev_dist(home->entrance) < a.tile.chebyshev_dist(home->entrance) ||
                 (member != nullptr && pending_heal_move))) {
                return true;
            }
            // Drowning / shore-knockback escape
            if (a.type != Type::Swimmer && v.has_grid()) {
                if (v.grid().terrain_class_at(a.tile) == sim::movement::kTerrainWater || self_drown_exposed(v, a, a.tile, 2)) {
                    return true;
                }
                // Adjacent enemy knockback onto enemy bomb
                if (!v.bombs().empty() && a.hp <= 6) {
                    for (const AntView* e : enemies(v)) {
                        if (e->tile.chebyshev_dist(a.tile) > 1) continue;
                        const KnockFlight fl = knock_flight(v.grid(), a.tile, e->tile, knock_range(e->type));
                        if (fl.flies && v.grid().in_bounds(fl.land) && v.grid().has_bomb_at(fl.land)) return true;
                    }
                }
                // Stepping off fire or hazard edge inland
                if ((a.type != Type::Fire && v.grid().has_fire_at(a.tile)) ||
                    (on_hazard_edge(v.grid(), a.tile, a.type) && !on_hazard_edge(v.grid(), goal, a.type))) {
                    return true;
                }
            }
            // Retaliate retreat while struck & damaged
            if (struck.count(a.id) != 0 && a.hp <= 6 && home != nullptr &&
                (goal == home->entrance || goal == queue_of(v) || goal.chebyshev_dist(home->entrance) < a.tile.chebyshev_dist(home->entrance))) {
                return true;
            }
        }
        // Bomber base-abort under immediate threat
        if (a.type == Type::Bomber && base_target.x >= 0 && member != nullptr &&
            member->action == Action::Plant && member->site == base_target &&
            (base_threat(v, a.tile) || base_threat(v, base_target))) {
            return true;
        }
        return false;
    }();
    const bool is_prequeue = c.type == sim::CommandType::GroupAttack && foe != nullptr &&
        a.state == sim::UnitState::Attacking && continues_victim(v, a.id, foe->id) &&
        a.tile.chebyshev_dist(goal) >= 2 && a.tile.chebyshev_dist(goal) <= 5 &&
        (foe->state == sim::UnitState::Flinch || (foe->state == sim::UnitState::Knockback && a.tile.chebyshev_dist(goal) >= 3));
    const bool is_doorway = (a.holding || a.carried_points > 0) && home != nullptr &&
        c.type == sim::CommandType::GroupMove && !intent.pickup &&
        goal == home->entrance && a.tile.chebyshev_dist(home->entrance) <= 6;
    const bool is_timed = from_mud_hump || intent.chain != 0u || a.id == active_pilot || is_doorway;

    // 2. Central pending-path, already-at-destination, and duplicate heal/same-goal move suppression (Item 1b, no producer timer).
    if (c.type == sim::CommandType::GroupMove && !intent.pickup && !intent.chain &&
        a.tile == goal && !(v.has_grid() && v.grid().has_bomb_at(goal))) {
        return AdmitResult{false, "at_destination", InterruptReason::None, false, false};
    }
    if (member != nullptr && member->memory.commit.kind == CommitKind::Move &&
        c.type == sim::CommandType::GroupMove && !intent.pickup && !intent.chain &&
        member->memory.commit.goal == goal &&
        (a.state == sim::UnitState::Walking || v.has_pending_path(a.id)) &&
        v.tick() < member->memory.commit.last_progress + kWalkRetryTicks) {
        return AdmitResult{false, member->memory.commit.heal ? "duplicate_heal" : "commit_move", InterruptReason::None, false, false};
    }
    if (v.has_pending_path(a.id) && !is_survival && !is_self_defense && !is_prequeue && !is_timed) {
        return AdmitResult{false, "pending_path", InterruptReason::None, false, false};
    }

    // 3. Posted HillGuard lease check (AI68.2, AI68.8).
    const bool posted_guard = guard_posted(v, a);
    if (posted_guard) {
        if (is_survival) return AdmitResult{true, nullptr, InterruptReason::Survival, false, false};
        if (is_self_defense) return AdmitResult{true, nullptr, InterruptReason::SelfDefense, false, false};
        if (c.type == sim::CommandType::GroupAttack && foe != nullptr && doorstep_raid(v, *foe) &&
            !(v.has_grid() && on_mound(v.grid(), foe->tile))) {
            return AdmitResult{true, nullptr, InterruptReason::DoorstepRaid, false, false};
        }
        if (c.type == sim::CommandType::GroupAttack && foe != nullptr && foe->hp <= 4 && a.tile.chebyshev_dist(foe->tile) <= 1) {
            return AdmitResult{true, nullptr, InterruptReason::LethalFinish, false, false};
        }
        return AdmitResult{false, "commit_guard", InterruptReason::None, false, false};
    }

    // 4. Free ant (no active commitment): admit directly.
    if (member == nullptr || member->memory.commit.kind == CommitKind::None) {
        return AdmitResult{true, nullptr, InterruptReason::None, false, false};
    }

    const Commit& cur = member->memory.commit;
    const bool stalled = v.tick() >= cur.last_progress + kWalkRetryTicks;

    // 5. Active GroupSpecial commitment: hold until world state flips, target invalidates, emergency triggers, or stall.
    if (cur.kind == CommitKind::Special) {
        const uint8_t cur_mask = special_world_mask(v, cur.goal);
        const bool state_flipped = cur_mask != cur.world_mask;
        const bool goal_occupied = v.has_grid() &&
            (std::any_of(v.mine().begin(), v.mine().end(), [&](const AntView& u) { return u.tile == cur.goal; }) ||
             std::any_of(v.others().begin(), v.others().end(), [&](const AntView& u) { return u.tile == cur.goal; }));
        if (state_flipped || goal_occupied) {
            return AdmitResult{true, nullptr, InterruptReason::TargetInvalid, false, false};
        }
        if (is_survival) return AdmitResult{true, nullptr, InterruptReason::Survival, false, false};
        if (is_self_defense) return AdmitResult{true, nullptr, InterruptReason::SelfDefense, false, false};
        if (stalled) return AdmitResult{true, nullptr, InterruptReason::Stalled, false, false};
        const bool same_special = c.type == sim::CommandType::GroupSpecial && goal == cur.goal;
        return AdmitResult{false, same_special ? "special_repeat" : "commit_special", InterruptReason::None, false, false};
    }

    // 6. Same-order continuations (NOT interrupts; preserves HUD 1:15 follow-through, AI68.5, AI69.7).
    if (cur.kind == CommitKind::Attack && c.type == sim::CommandType::GroupAttack &&
        foe != nullptr && cur.victim_id != 0u && foe->id == cur.victim_id) {
        const int32_t d = a.tile.chebyshev_dist(foe->tile);
        // Ready melee (d <= 1) or Attacking prequeue are valid continuations.
        if (d <= 1 || is_prequeue) {
            return AdmitResult{true, nullptr, InterruptReason::None, true, false};
        }
        // Moving victim at d >= 2 while Walking: hold by victim_id (engine tracks victim at movement_system.cpp:841-855).
        // Allow immediate refresh only while the victim is freshly in Knockback flight at d >= 3 (so 3t-latency delivery
        // lands during Knockback -> zero reaim_same_victim, while preserving >=3-hit follow-through),
        // or after 24t if victim drifted > 2 tiles from commit.goal, or at 40t Stalled.
        if (a.state == sim::UnitState::Walking) {
            if (stalled) return AdmitResult{true, nullptr, InterruptReason::Stalled, false, false};
            const auto fl_it = enemy_flights.find(foe->id);
            const bool fresh_knock = foe->state == sim::UnitState::Knockback && d >= 3 &&
                (fl_it == enemy_flights.end() || v.tick() < fl_it->second.seen + 8u);
            if (fresh_knock) {
                return AdmitResult{true, nullptr, InterruptReason::None, true, false};
            }
            if (v.tick() >= cur.issued_tick + kWalkCommitTicks && foe->tile.chebyshev_dist(cur.goal) > 2) {
                return AdmitResult{true, nullptr, InterruptReason::None, true, false};
            }
            return AdmitResult{false, "commit_same_victim", InterruptReason::None, false, false};
        }
        return AdmitResult{true, nullptr, InterruptReason::None, true, false};
    }
    if (cur.kind == CommitKind::Attack && c.type == sim::CommandType::GroupMove &&
        pending_landing_victim != 0u && pending_landing_victim == cur.victim_id) {
        return AdmitResult{true, nullptr, InterruptReason::None, true, false};
    }
    if (cur.kind == CommitKind::Move && cur.landing_stage && cur.victim_id != 0u &&
        c.type == sim::CommandType::GroupAttack && foe != nullptr && foe->id == cur.victim_id) {
        return AdmitResult{true, nullptr, InterruptReason::None, true, false};
    }

    // 7. Live-validated InterruptReason checks for replacing a live Move / Attack / Chain / Stop commitment.
    if (is_survival) return AdmitResult{true, nullptr, InterruptReason::Survival, false, false};  // commit survival escape
    if (is_self_defense) return AdmitResult{true, nullptr, InterruptReason::SelfDefense, false, false};

    // Hostile mine defusal: a Bomber on a routine walk (not heal/pickup/landing/special/attack) clears a live enemy bomb.
    if (cur.kind == CommitKind::Move && !cur.heal && !cur.pickup && !cur.landing_stage &&
        c.type == sim::CommandType::GroupSpecial && a.type == Type::Bomber) {
        const bool hostile_bomb = std::any_of(v.bombs().begin(), v.bombs().end(), [&](const BombView& b) {
            return b.tile == goal && b.owner != v.seat() && b.owner != v.ally();
        });
        if (hostile_bomb) {
            return AdmitResult{true, nullptr, InterruptReason::Survival, false, false};
        }
    }

    // TargetInvalid: current victim dead/gone/submerged or pickup gone.
    const AntView* cur_victim = nullptr;
    if (cur.victim_id != 0u) {
        for (const AntView* e : enemies(v)) {
            if (e->id == cur.victim_id && e->hp > 0) {
                cur_victim = e;
                break;
            }
        }
    }
    if ((cur.kind == CommitKind::Attack && cur.victim_id != 0u && (cur_victim == nullptr || ant_submerged(v, *cur_victim))) ||
        (cur.kind == CommitKind::Move && cur.pickup && !v.powerup_at(cur.goal))) {
        return AdmitResult{true, nullptr, InterruptReason::TargetInvalid, false, false};
    }

    // DoorstepRaid: a qualifying doorstep Thief (when current victim is NOT also a doorstep Thief; no raider ping-pong).
    if (c.type == sim::CommandType::GroupAttack && foe != nullptr && doorstep_raid(v, *foe) &&
        foe->id != cur.victim_id && !(cur_victim != nullptr && doorstep_raid(v, *cur_victim))) {
        return AdmitResult{true, nullptr, InterruptReason::DoorstepRaid, false, false};
    }
    if (c.type == sim::CommandType::GroupMove && home != nullptr && !cur.heal &&
        goal.chebyshev_dist(home->raid) <= 2 &&
        any_enemy(v, [&](const AntView& e) { return e.type == Type::Thief && e.tile == home->raid && on_mound(v.grid(), e.tile); }) &&
        !(cur.kind == CommitKind::Move && cur.goal == goal)) {
        return AdmitResult{true, nullptr, InterruptReason::DoorstepRaid, false, false};
    }

    // LethalFinish: existing R4 finish predicate (HP <= 4 and d <= 4).
    if (c.type == sim::CommandType::GroupAttack && foe != nullptr && foe->id != cur.victim_id &&
        foe->hp <= 4 && a.tile.chebyshev_dist(foe->tile) <= 4) {
        return AdmitResult{true, nullptr, InterruptReason::LethalFinish, false, false};
    }

    // LeashRecall: recall Move or Stop validated against live unsafe/stale/submerged chase predicates.
    if ((c.type == sim::CommandType::GroupMove || c.type == sim::CommandType::Stop) &&
        (cur.kind == CommitKind::Attack || member->memory.chase_target != 0u)) {
        const AntView* chased = cur_victim;
        if (chased == nullptr && member->memory.chase_target != 0u) {
            for (const AntView* e : enemies(v)) {
                if (e->id == member->memory.chase_target) { chased = e; break; }
            }
        }
        const bool recall_valid =
            (chased == nullptr) ||
            ant_submerged(v, *chased) ||
            near_enemy_hill_danger(v, a, chased) ||
            (chased->state == sim::UnitState::EnteringBase || on_mound(v.grid(), chased->tile) || v.powerup_at(chased->tile) != nullptr) ||
            (member->memory.chase_last_hit > 0 && v.tick() >= member->memory.chase_last_hit + 160u) ||
            (member->memory.chase_anchor.x >= 0 && v.tick() >= member->memory.chase_started + 60u &&
             a.tile.chebyshev_dist(member->memory.chase_anchor) > (member->memory.chase_leash > 0 ? member->memory.chase_leash : 8));
        if (recall_valid) {
            return AdmitResult{true, nullptr, InterruptReason::LeashRecall, false, false};
        }
    }

    // TimedStep: MudHump continuation or token/expedition chain on eligible ant.
    if (is_timed) {
        if (from_mud_hump) {
            const bool close_attack = cur.kind == CommitKind::Attack && cur_victim != nullptr &&
                a.tile.chebyshev_dist(cur_victim->tile) <= 3;
            const bool dribbled = member->memory.recent_hits >= 2;
            if (!close_attack && !dribbled) {
                return AdmitResult{true, nullptr, InterruptReason::TimedStep, false, false};
            }
            return AdmitResult{false, "mud_hump_held", InterruptReason::None, false, false};
        }
        return AdmitResult{true, nullptr, InterruptReason::TimedStep, false, false};
    }

    // Stalled: 40 ticks without physical tile advance or useful work.
    if (stalled) {
        return AdmitResult{true, nullptr, InterruptReason::Stalled, false, false};
    }

    // 8. Default commitment hold (no validated InterruptReason):
    //    - Identical Move / Chain goal is held until Stalled (40t).
    //    - Any live Attack / Heal / Pickup / Landing / Chain commit holds while making progress (stops cross-producer flips).
    //    - A routine Move holds for kWalkCommitTicks (24t) against tactical switches, and holds against competing Moves until Stalled.
    const bool identical_move = (cur.kind == CommitKind::Move || cur.kind == CommitKind::Chain) &&
        c.type == sim::CommandType::GroupMove && goal == cur.goal;
    if (identical_move) {
        return AdmitResult{false, "commit_move", InterruptReason::None, false, false};
    }
    const bool inside_min_hold = v.tick() < cur.issued_tick + kWalkCommitTicks;
    if (inside_min_hold) {
        return AdmitResult{false, "commit_walk", InterruptReason::None, false, false};
    }
    if (cur.kind == CommitKind::Attack || cur.kind == CommitKind::Chain || cur.heal || cur.pickup || cur.landing_stage) {
        return AdmitResult{false, "commit_walk", InterruptReason::None, false, false};
    }
    // Routine Move (e.g. harvest walk) past 24t: still hold against competing Moves, allow tactical Attack/Special/Pickup.
    if (c.type == sim::CommandType::GroupMove && !intent.pickup) {
        return AdmitResult{false, "commit_move", InterruptReason::None, false, false};
    }
    return AdmitResult{true, nullptr, InterruptReason::None, false, false};
}

bool CommanderBot::State::is_committed(const BotView& v, uint32_t id) const {
    const auto ait = std::find_if(v.mine().begin(), v.mine().end(), [id](const AntView& a) { return a.id == id; });
    if (ait != v.mine().end() && guard_posted(v, *ait)) return true;
    const auto it = members.find(id);
    return it != members.end() && it->second.memory.commit.kind != CommitKind::None;
}

bool CommanderBot::State::is_committed_to(const BotView& v, uint32_t id, CommitKind kind, uint32_t victim_id, Tile goal) const {
    const auto it = members.find(id);
    if (it == members.end()) return false;
    const Commit& c = it->second.memory.commit;
    if (c.kind != kind) return false;
    if (victim_id != 0u && c.victim_id != victim_id) return false;
    if (goal.x >= 0 && c.goal != goal) return false;
    (void)v;
    return true;
}

bool CommanderBot::State::can_admit(const BotView& v, const AntView& a, const Intent& intent, const AntView* foe) const {
    return admit_ant(v, a, intent, foe, false).allowed;
}

bool CommanderBot::State::continues_victim(const BotView& v, uint32_t id, uint32_t victim_id) const {
    if (victim_id == 0u || v.game_mode() == sim::GameMode::Kills187) return true;
    const auto it = members.find(id);
    if (it == members.end()) return false;
    const auto& m = it->second.memory;
    if (m.chase_target == victim_id) return true;
    if (m.combo_target == victim_id && v.tick() < m.combo_until) return true;
    if (m.commit.kind == CommitKind::Attack && m.commit.victim_id == victim_id) return true;
    if (m.commit.kind == CommitKind::Move && m.commit.landing_stage && m.commit.victim_id == victim_id) return true;
    return false;
}

bool CommanderBot::State::chase(const BotView& v, GatedOrders& out, const std::vector<uint32_t>& ids, const AntView& victim,
                                int32_t need) {
    Orders order;
    order.attack(ids, victim.tile, Priority::Urgent, true);
    chase_need = need;
    const bool ok = issue(v, out, order.intents().front());
    chase_need = 0;
    return ok;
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
    const auto& map = *v.map();
    const int32_t side = map.ant_component(v.seat(), foe.tile);
    const auto reach = static_cast<int32_t>(params.thief_guard_reach);
    return std::any_of(v.mine().begin(), v.mine().end(), [&](const AntView& o) {
        if ((o.type != Type::Combat && o.type != Type::Worker) || !o.takes_orders() || o.hp < 3 || o.holding ||
            o.carried_points || o.tile.chebyshev_dist(foe.tile) > (o.type == Type::Worker ? std::min(reach, 7) : reach) ||
            v.has_pending_path(o.id) || pilot(o.id) || (side >= 0 && map.ant_component(v.seat(), o.tile) != side) ||
            fire_tile_blocked(v, o, foe.tile) || guard_posted(v, o)) return false;
        Orders prop;
        prop.attack({o.id}, foe.tile, Priority::Urgent, true);
        if (!can_admit(v, o, prop.intents().front(), &foe)) return false;
        const auto mt = members.find(o.id);
        return mt == members.end() || (!mt->second.recovering && mt->second.action != Action::Heal);
    });
}

}  // namespace ants::ai
