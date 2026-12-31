#include "ants_ai/arena_observer.hpp"

#include <algorithm>
#include <cstring>
#include <limits>
#include <stdexcept>

#include "ants_ai/bot_trace.hpp"
#include "ants_sim/ant_unit.hpp"
#include "ants_sim/movement_tables.hpp"

namespace ants::ai {

namespace {

constexpr uint32_t kMaxAntId = 1u << 20;     // (the engine counts the ants from 1: a number above this names no ant)

bool aimed(sim::CommandType t) noexcept { return t == sim::CommandType::GroupMove || t == sim::CommandType::GroupAttack; }

bool aimed_ext(sim::CommandType t) noexcept {
    return t == sim::CommandType::GroupMove || t == sim::CommandType::GroupAttack ||
           t == sim::CommandType::GroupSpecial || t == sim::CommandType::Stop;
}

bool alive(const sim::AntSnapshot& a) noexcept { return a.hp > 0 && a.state != sim::UnitState::Dead && a.state != sim::UnitState::Drowning; }

bool special_working(sim::UnitState s) noexcept {
    switch (s) {
        case sim::UnitState::PlantingBomb:
        case sim::UnitState::DefusingBomb:
        case sim::UnitState::PlacingFire:
        case sim::UnitState::ExtinguishingFire:
        case sim::UnitState::BuildingBridge:
        case sim::UnitState::DemolishingBridge:
        case sim::UnitState::Infiltrating: return true;
        default: return false;
    }
}

bool is_static_reject_reason(const char* r) noexcept {
    if (r == nullptr) return false;
    return std::strcmp(r, "fire_cage") == 0 || std::strcmp(r, "no_walk") == 0 ||
           std::strcmp(r, "unreachable") == 0 || std::strcmp(r, "bomb_route") == 0;
}

bool is_special_commit_reject_reason(const char* r) noexcept {
    if (r == nullptr) return false;
    return std::strcmp(r, "commit_special") == 0 || std::strcmp(r, "special_held") == 0 ||
           std::strcmp(r, "special_repeat") == 0;
}

/// Work that is progress (an attack, a bite, a deposit, a plant, a fire, a bridge, a pick-up, a raid)
bool working(sim::UnitState s) noexcept {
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

bool knocked(sim::UnitState s) noexcept { return s == sim::UnitState::Flinch || s == sim::UnitState::Knockback || s == sim::UnitState::Stunned; }

/// Tiles (Chebyshev) from `t` to the 4 x 4 hill of `team` (0 on it); a large number when the team has no hill
int32_t hill_distance(const sim::Grid& grid, uint8_t team, sim::TileCoord t) noexcept {
    const assets::AnthillSpawn* h = grid.find_anthill(team);
    if (h == nullptr) return std::numeric_limits<int32_t>::max() / 2;
    const int32_t x0 = h->x;
    const int32_t y0 = h->y;
    const int32_t dx = t.x < x0 ? x0 - t.x : (t.x > x0 + 3 ? t.x - (x0 + 3) : 0);
    const int32_t dy = t.y < y0 ? y0 - t.y : (t.y > y0 + 3 ? t.y - (y0 + 3) : 0);
    return std::max(dx, dy);
}

}  // namespace

MovementObserver::Track& MovementObserver::track(uint32_t id) {
    if (id >= tracks_.size()) tracks_.resize(static_cast<size_t>(id) + 1);
    return tracks_[id];
}

void MovementObserver::before_command(sim::SimulationEngine& sim, const sim::Command& c) {
    before_.clear();
    before_ext_.clear();
    const bool is_aimed = aimed(c.type);
    const bool is_ext = aimed_ext(c.type);
    if (!is_aimed && !is_ext) return;
    uint32_t target_victim = 0;
    sim::UnitState target_state = sim::UnitState::Idle;
    uint8_t world_mask = 0;
    const sim::TileCoord target{c.tile_x, c.tile_y};
    if (c.type == sim::CommandType::GroupAttack) {
        for (const sim::AntSnapshot& snap : sim.get_ant_snapshots()) {
            if (snap.player_id == c.issuer || !alive(snap)) continue;
            if (snap.tile_x == target.x && snap.tile_y == target.y) {
                target_victim = snap.id;
                target_state = snap.state;
                break;
            }
        }
    } else if (c.type == sim::CommandType::GroupSpecial && sim.grid().in_bounds(target)) {
        if (sim.has_fire_at(target)) world_mask = static_cast<uint8_t>(world_mask | 1u);
        if (sim.grid().has_bomb_at(target)) world_mask = static_cast<uint8_t>(world_mask | 2u);
        if (sim.grid().get_cell(target).has_any_bridge()) world_mask = static_cast<uint8_t>(world_mask | 4u);
    }
    for (const uint32_t id : c.ants) {
        if (id == 0 || id > kMaxAntId) continue;
        try {
            const sim::AntUnit& u = sim.get_unit(id);
            const bool walking = u.hp > 0 && u.loco_action == sim::AntUnit::kActionWalk && !sim.has_pending_path(id);
            if (is_aimed) {
                before_.push_back(Before{id, walking, u.pos});
                Track& t = track(id);                                                   // (the tile it entered since the last look: the arena applies orders before it looks)
                if (!t.seen || t.tile != u.pos) {
                    t.tile = u.pos;
                    t.tile_since = sim.current_tick();
                    t.seen = true;
                }
            }
            if (is_ext && u.hp > 0) {
                before_ext_.push_back(BeforeExt{id, walking, u.pos, target_victim, target_state, world_mask});
            }
        } catch (const std::runtime_error&) {
        }
    }
}

MovementObserver::Exempt MovementObserver::exemption(sim::SimulationEngine& sim, const sim::AntUnit& u, sim::TileCoord at, const Track& t, const sim::Command& c, uint64_t now) const {
    const sim::Grid& grid = sim.grid();
    const sim::TileCoord target{c.tile_x, c.tile_y};
    const int32_t reach = at.chebyshev_dist(target);
    // 1. a timed mud/bridge chain click: the ant has just entered its mud tile (the click of a person who clicks again the moment the ant stands on a tile)
    if (c.type == sim::CommandType::GroupMove && t.seen && grid.in_bounds(at) && grid.terrain_class_at(at) == sim::movement::kTerrainMud && now - t.tile_since <= kChainEntryTicks)
        return Exempt::Chain;
    // 5. a survival escape: a hurt ant sent closer to its hill, or one in water or beside a fire
    const int32_t home_now = hill_distance(grid, u.player_id, at);
    if (u.hp <= kSurvivalHp && grid.in_bounds(target) && hill_distance(grid, u.player_id, target) < home_now) return Exempt::Survival;
    if (u.in_water || (grid.in_bounds(at) && grid.terrain_class_at(at) == sim::movement::kTerrainWater)) return Exempt::Survival;
    for (int32_t dy = -1; dy <= 1; ++dy) {
        for (int32_t dx = -1; dx <= 1; ++dx) {
            const sim::TileCoord n{at.x + dx, at.y + dy};
            if (grid.in_bounds(n) && sim.has_fire_at(n)) return Exempt::Survival;
        }
    }
    // 4. a carrier at its doorway
    if (u.is_holding() && (hill_distance(grid, u.player_id, target) <= 3 || sim.is_ant_in_base_queue(u.id))) return Exempt::Doorway;
    // 3. the landing of a knockback, and 2. a melee continuation
    if (t.knocked && now - t.last_knock <= kKnockRecentTicks && reach <= 1) return Exempt::Knockback;
    if (c.type == sim::CommandType::GroupAttack && reach <= 2) {
        const bool struck = t.attacked && now - t.last_attack <= kMeleeRecentTicks;
        const bool hit = t.knocked && now - t.last_knock <= kMeleeRecentTicks;
        if (struck || hit) return Exempt::Melee;
    }
    return Exempt::None;
}

void MovementObserver::after_command(sim::SimulationEngine& sim, const sim::Command& c) {
    const uint64_t now = sim.current_tick();
    if (aimed(c.type) && !before_.empty()) {
        for (const Before& b : before_) {
            const sim::AntUnit* unit = nullptr;
            try {
                unit = &sim.get_unit(b.id);
            } catch (const std::runtime_error&) {
                continue;
            }
            const sim::AntUnit& u = *unit;
            Track& t = track(b.id);
            const bool had = t.has_order;
            const uint64_t previous = t.last_order;
            const sim::TileCoord previous_tile = t.order_tile;
            t.has_order = true;
            t.last_order = now;
            t.order_tile = b.tile;
            const bool reset = b.walking && u.loco_action != sim::AntUnit::kActionWalk && sim.has_pending_path(b.id);
            if (!reset || u.player_id >= sim::MAX_PLAYERS) continue;
            Seat& seat = seats_[u.player_id];
            const Exempt why = exemption(sim, u, b.tile, t, c, now);
            if (why != Exempt::None) {
                ++seat.walk_reset_exempt;
                ++seat.exempt_by[static_cast<size_t>(why)];
                continue;
            }
            ++seat.walk_reset_events;
            if (had && now - previous <= kRapidTicks && b.tile == previous_tile) ++seat.walk_resets;
            if (!t.streak.empty() && (t.work || b.tile != t.streak_tile)) t.streak.clear();            // progress since the streak began: a new one
            while (!t.streak.empty() && now - t.streak.front() > kWindowTicks) t.streak.erase(t.streak.begin());
            if (t.streak.empty()) {
                t.warned = false;
                t.bursted = false;
                t.episode = 0;
                t.work = false;
            }
            t.streak.push_back(now);
            t.streak_tile = b.tile;
            if (t.episode != 0) {
                Episode& e = episodes_[t.episode - 1];
                e.last = now;
                ++e.resets;
            }
            if (t.streak.size() >= kWarnResets && !t.warned) {
                t.warned = true;
                ++seat.walk_reset_warnings;
                if (episodes_.size() < kMaxEpisodes) {
                    episodes_.push_back(Episode{u.player_id, b.id, b.tile.x, b.tile.y, t.streak.front(), now, static_cast<uint32_t>(t.streak.size()), false});
                    t.episode = episodes_.size();
                }
            }
            if (t.streak.size() >= kBurstResets && !t.bursted) {
                t.bursted = true;
                ++seat.walk_reset_bursts;
                if (t.episode != 0) episodes_[t.episode - 1].burst = true;
            }
        }
    }
    before_.clear();

    if (!aimed_ext(c.type) || before_ext_.empty()) {
        before_ext_.clear();
        return;
    }
    const sim::TileCoord target{c.tile_x, c.tile_y};
    for (const BeforeExt& b : before_ext_) {
        const sim::AntUnit* unit = nullptr;
        try {
            unit = &sim.get_unit(b.id);
        } catch (const std::runtime_error&) {
            continue;
        }
        const sim::AntUnit& u = *unit;
        if (u.player_id >= sim::MAX_PLAYERS) continue;
        Track& t = track(b.id);
        Seat& seat = seats_[u.player_id];
        const Exempt why_ext = aimed(c.type) ? exemption(sim, u, b.tile, t, c, now) : Exempt::None;

        // 1. reaim_same_victim: same-victim walking GroupAttack reset within 24t without valid continuation.
        if (c.type == sim::CommandType::GroupAttack && b.victim_id != 0) {
            const int32_t reach = b.tile.chebyshev_dist(target);
            const bool valid_continuation =
                reach <= 1 ||
                b.victim_state == sim::UnitState::Knockback ||
                b.victim_state == sim::UnitState::Flinch ||
                why_ext == Exempt::Knockback ||
                why_ext == Exempt::Survival;
            if (b.walking && !valid_continuation && t.has_last_attack_cmd && t.last_attack_victim == b.victim_id &&
                now >= t.last_attack_cmd && now - t.last_attack_cmd <= kReaimTicks &&
                t.attack_work_seq == t.last_attack_work_seq) {
                ++seat.reaim_same_victim;
            }
            t.has_last_attack_cmd = true;
            t.last_attack_cmd = now;
            t.last_attack_victim = b.victim_id;
            t.last_attack_work_seq = t.attack_work_seq;
        } else {
            t.has_last_attack_cmd = false;
        }

        // 2. special_repeats and special_pingpong: unfinished GroupSpecial casts.
        if (c.type == sim::CommandType::GroupSpecial) {
            t.specials.erase(std::remove_if(t.specials.begin(), t.specials.end(), [&](const SpecialRec& rec) {
                return rec.special_work_seq != t.special_work_seq || now < rec.tick || now - rec.tick > kSpecialWindowTicks;
            }), t.specials.end());
            const bool repeated = std::any_of(t.specials.begin(), t.specials.end(), [&](const SpecialRec& rec) {
                return rec.tile == target && rec.world_mask == b.world_mask && now >= rec.tick && now - rec.tick <= kSpecialRepeatTicks;
            });
            if (repeated) ++seat.special_repeats;
            t.specials.push_back(SpecialRec{now, target, b.world_mask, t.special_work_seq});
            if (t.specials.size() >= 3u) {
                bool multi_tile = false;
                for (size_t i = 1; i < t.specials.size(); ++i) {
                    if (t.specials[i].tile != t.specials[0].tile) {
                        multi_tile = true;
                        break;
                    }
                }
                if (multi_tile) ++seat.special_pingpong;
            }
        }

        // 3. order_flips: A->B->A within 120t without meaningful progress.
        const bool skip_flip = why_ext == Exempt::Chain || why_ext == Exempt::Doorway ||
                               why_ext == Exempt::Survival || why_ext == Exempt::Knockback;
        if (!skip_flip) {
            t.order_hist.erase(std::remove_if(t.order_hist.begin(), t.order_hist.end(), [&](const OrderRec& rec) {
                return rec.work_seq != t.work_seq || now < rec.tick || now - rec.tick > kFlipWindowTicks;
            }), t.order_hist.end());
            OrderKey cur;
            cur.type = c.type;
            if (c.type == sim::CommandType::GroupAttack && b.victim_id != 0) {
                cur.victim = b.victim_id;
            } else if (c.type != sim::CommandType::Stop) {
                cur.x = target.x;
                cur.y = target.y;
            }
            if (t.order_hist.empty() || t.order_hist.back().key != cur) {
                if (t.order_hist.size() >= 2u) {
                    for (size_t i = 0; i + 1u < t.order_hist.size(); ++i) {
                        if (t.order_hist[i].key == cur && t.order_hist[i].work_seq == t.work_seq &&
                            b.tile.chebyshev_dist(t.order_hist[i].ant_tile) <= 4) {
                            ++seat.order_flips;
                            break;
                        }
                    }
                }
                t.order_hist.push_back(OrderRec{now, cur, b.tile, t.work_seq});
            } else {
                t.order_hist.back().tick = now;
            }
        }
    }
    before_ext_.clear();
}

void MovementObserver::observe_decision(const BotTraceDecision& d) {
    if (d.seat >= sim::MAX_PLAYERS) return;
    Seat& seat = seats_[d.seat];
    if (d.outcome != nullptr && std::strcmp(d.outcome, "rejected") == 0) {
        if (is_special_commit_reject_reason(d.reason)) {
            ++seat.special_commit_rejects;
            return;
        }
        if (is_static_reject_reason(d.reason)) {
            for (const uint32_t id : d.proposed) {
                if (id == 0 || id > kMaxAntId) continue;
                Track& t = track(id);
                const StaticRejectRec& prev = t.last_static_reject;
                if (prev.valid && prev.type == d.type && prev.x == d.x && prev.y == d.y &&
                    prev.reason != nullptr && std::strcmp(prev.reason, d.reason) == 0 &&
                    d.tick >= prev.tick && d.tick - prev.tick < kBackoffWindowTicks) {
                    ++seat.blocked_retry;
                }
                t.last_static_reject = StaticRejectRec{true, d.tick, d.type, d.x, d.y, d.reason};
            }
        }
    } else if (d.outcome != nullptr && std::strcmp(d.outcome, "admitted") == 0) {
        if (d.interrupt_reason != nullptr && std::strcmp(d.interrupt_reason, "unreasoned") == 0) {
            ++seat.unreasoned_interrupts;
        }
    }
}

void MovementObserver::after_tick(const sim::SimulationEngine& sim) {
    const uint64_t now = sim.current_tick();
    for (const sim::AntSnapshot& a : sim.get_ant_snapshots()) {                     // (never the cached world state: reading it here would refresh what the bots read)
        if (a.id == 0 || a.id > kMaxAntId || a.player_id >= sim::MAX_PLAYERS) continue;
        Track& t = track(a.id);
        const sim::TileCoord pos{a.tile_x, a.tile_y};
        if (!t.seen || pos != t.tile) {
            t.tile = pos;
            t.tile_since = now;
            t.seen = true;
        }
        if (!alive(a)) {
            t.stalling = false;
            t.streak.clear();
            continue;
        }
        const bool work = working(a.state);
        if (work) {
            t.work = true;
            ++t.work_seq;
        }
        if (special_working(a.state)) ++t.special_work_seq;
        if (a.state == sim::UnitState::Attacking) {
            t.attacked = true;
            t.last_attack = now;
            ++t.attack_work_seq;
        }
        if (knocked(a.state)) {
            t.knocked = true;
            t.last_knock = now;
        }
        const bool trying = (a.state == sim::UnitState::Walking || a.state == sim::UnitState::CantGo || sim.has_pending_path(a.id)) && !sim.is_ant_in_base_queue(a.id);
        if (!trying || work || !t.stalling || pos != t.stall_tile) {
            t.stalling = trying && !work;
            t.stall_tile = pos;
            t.stall_since = now;
            t.stall_counted = false;
            continue;
        }
        if (now - t.stall_since < kStallTicks) continue;
        Seat& seat = seats_[a.player_id];
        if (!t.stall_counted) {
            t.stall_counted = true;
            ++seat.stalls_40t;
            seat.stalls_40t_ticks += now - t.stall_since;
        } else {
            ++seat.stalls_40t_ticks;
        }
    }
}

void BankSplit::start(const sim::SimulationEngine& sim) {
    for (uint8_t t = 0; t < sim::MAX_PLAYERS; ++t) {
        last_score_[t] = sim.get_player_score(t);
        last_hatched_[t] = sim.get_player_hatched(t);
    }
}

void BankSplit::sample(sim::SimulationEngine& sim) {
    std::array<uint32_t, sim::MAX_PLAYERS> deposited{};
    for (const sim::AntSnapshot& a : sim.get_ant_snapshots()) {
        if (a.id == 0 || a.id > kMaxAntId) continue;
        if (a.id >= held_.size()) held_.resize(static_cast<size_t>(a.id) + 1);
        Held& h = held_[a.id];
        if (!alive(a)) {                                                             // (what a dying ant held is dropped, not banked)
            h.held = false;
            continue;
        }
        if (a.is_holding) {
            try {
                const sim::AntUnit& u = sim.get_unit(a.id);
                int32_t amount = u.carried_signed();                                 // what the engine's deposit adds (SimulationEngineImpl::cleanup_enter)
                if (amount == 0 && u.carried_food > 0) amount = static_cast<int32_t>(u.carried_food) * 25;
                h = Held{a.player_id, true, u.is_thief_steal, amount};
            } catch (const std::runtime_error&) {
                h.held = false;
            }
            continue;
        }
        if (h.held && h.team == a.player_id && h.team < sim::MAX_PLAYERS) {           // empty hands again, alive: the deposit at the hill
            if (h.amount > 0) {
                (h.steal ? steal_ : food_)[h.team] += static_cast<uint32_t>(h.amount);
                deposited[h.team] += static_cast<uint32_t>(h.amount);
            } else if (h.amount < 0) {
                debt_[h.team] += static_cast<uint32_t>(-h.amount);
            }
        }
        h.held = false;
    }
    for (uint8_t t = 0; t < sim::MAX_PLAYERS; ++t) {                                // what ScoreLedger books as banked this sample (the same arithmetic), and what it missed
        const int32_t now = sim.get_player_score(t);
        const uint32_t hatched = sim.get_player_hatched(t);
        int32_t before = last_score_[t];
        for (uint32_t egg = last_hatched_[t]; egg != hatched; ++egg) before -= std::min<int32_t>(static_cast<int32_t>(sim::HATCH_COST_POINTS), std::max<int32_t>(0, before));
        last_hatched_[t] = hatched;
        last_score_[t] = now;
        const uint32_t rise = now > before ? static_cast<uint32_t>(now - before) : 0u;
        if (deposited[t] > rise) netted_[t] += deposited[t] - rise;
    }
}

uint64_t observe_commands(sim::SimulationEngine& sim, const std::vector<TimedCommand>& commands, uint64_t ticks, MovementObserver& observer, BankSplit& bank,
                          const std::function<bool(const sim::SimulationEngine&)>& after_tick) {
    bank.start(sim);
    size_t next = 0;
    const auto apply_due = [&](uint64_t tick) {
        for (; next < commands.size() && commands[next].tick <= tick; ++next) {
            observer.before_command(sim, commands[next].command);
            sim.apply_command(commands[next].command);
            observer.after_command(sim, commands[next].command);
        }
    };
    for (uint64_t t = 0; t < ticks; ++t) {
        apply_due(t);
        sim.tick();
        bank.sample(sim);
        observer.after_tick(sim);
        sim.clear_news_events();
        sim.clear_audio_events();
        if (after_tick && !after_tick(sim)) return t + 1;
    }
    apply_due(ticks);                                                               // (a replay's last turn: its commands come after the last tick)
    return ticks;
}

}  // namespace ants::ai
