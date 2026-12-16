#include "ants_ai/pursuit_watch.hpp"

#include <algorithm>
#include <vector>

#include "ants_ai/defence.hpp"
#include "ants_ai/standard_bot.hpp"
#include "ants_ai/standard_tasks.hpp"
#include "standard_tasks_shared.hpp"

namespace ants::ai {

using standard_detail::find_ant;

namespace {

constexpr uint64_t kOrphanGrace = 16;          // let economy/other tasks re-claim & move a released ant first
constexpr uint64_t kNoProgressTicks = 60;      // 3 seconds without closing gap or dealing damage = being kited
constexpr uint64_t kChaseShunTicks = 300;      // 15 seconds before re-engaging a kiter outside emergency range

bool is_offence_owner(TaskId owner) noexcept {
    return owner == StandardBot::kRush || owner == StandardBot::kStrike || owner == StandardBot::kBrawl ||
           owner == StandardBot::kSabotage || owner == StandardBot::kHarass || owner == StandardBot::kRaids ||
           owner == StandardBot::kField || owner == StandardBot::kGateGoals ||
           owner == StandardBot::kFightPlan || owner == StandardBot::kStrip;
}

}  // namespace

void PursuitWatch::on_command(const sim::Command& command, Bot::Fate fate, uint64_t tick) {
    if (fate != Bot::Fate::Sent) return;
    if (command.type == sim::CommandType::GroupAttack) {
        const sim::TileCoord tile{command.tile_x, command.tile_y};
        for (const uint32_t a : command.ants) {
            const auto prior = binds_.find(a);
            if (tactics_.plan.r5_tactics && prior != binds_.end() && prior->second.target_tile.chebyshev_dist(tile) <= 2) {
                prior->second.target_tile = tile;
                continue;
            }
            Bind b;
            b.target_tile = tile;
            b.tick = tick;
            b.gap_tick = tick;
            binds_[a] = b;
        }
    } else if (command.type == sim::CommandType::GroupMove || command.type == sim::CommandType::Stop ||
               command.type == sim::CommandType::GroupSpecial) {
        for (const uint32_t a : command.ants) binds_.erase(a);
    }
}

void PursuitWatch::step(TaskContext& c, const FightTask& fight) {
    const BotView& v = c.view;
    const uint64_t now = v.tick();
    for (auto it = tactics_.chase_shun.begin(); it != tactics_.chase_shun.end();) {
        if (it->second <= now) it = tactics_.chase_shun.erase(it);
        else ++it;
    }
    if (!tactics_.plan.r4_tactics || binds_.empty()) {
        if (!tactics_.plan.r4_tactics) binds_.clear();
        return;
    }

    const LevelPlan& plan = tactics_.plan;
    const HillInfo& own = c.map.hill(c.seat);
    const int32_t home_leash = standard_detail::home_leash_of(v, c.map, c.seat);
    const int32_t anchor_leash = std::max<int32_t>(plan.leash_tiles, 10);
    const uint8_t ally = v.ally();
    std::vector<uint32_t> to_stop;

    const auto near_foe_hill = [&](sim::TileCoord pos) -> bool {
        for (uint8_t t = 0; t < sim::MAX_PLAYERS; ++t) {
            if (t == c.seat || (ally < sim::MAX_PLAYERS && t == ally) || !c.map.hill(t).present) continue;
            const HillInfo& fh = c.map.hill(t);
            if (in_base(fh, pos) || pos.chebyshev_dist(fh.entrance) <= kBaseTiles + 3) return true;
        }
        return false;
    };

    for (auto it = binds_.begin(); it != binds_.end();) {
        const uint32_t aid = it->first;
        Bind& b = it->second;
        const AntView* a = find_ant(v.mine(), aid);
        if (a == nullptr || a->idle() || a->state == sim::UnitState::EnteringBase ||
            a->state == sim::UnitState::Dead || a->state == sim::UnitState::Drowning) {
            it = binds_.erase(it);
            continue;
        }
        if (!b.resolved) {
            b.resolved = true;
            b.anchor = a->tile;
            const AntView* found = nullptr;
            int32_t best_d = 2;
            for (const AntView& e : v.others()) {
                if ((ally < sim::MAX_PLAYERS && e.team == ally) || e.hp == 0) continue;
                const int32_t d = e.tile.chebyshev_dist(b.target_tile);
                if (d < best_d) {
                    best_d = d;
                    found = &e;
                }
            }
            if (found == nullptr) {
                it = binds_.erase(it);
                continue;
            }
            b.target = found->id;
            b.target_hp0 = found->hp;
            b.best_gap = a->tile.chebyshev_dist(found->tile);
            b.gap_tick = now;
        }

        const AntView* e = find_ant(v.others(), b.target);
        if (e == nullptr || e->hp == 0 || e->state == sim::UnitState::Dead || e->state == sim::UnitState::Drowning ||
            e->state == sim::UnitState::EnteringBase) {
            it = binds_.erase(it);
            continue;
        }

        if (plan.r5_tactics) {
            b.target_tile = e->tile;
            if (e->hp < b.target_hp0) b.tick = b.gap_tick = now;
            b.target_hp0 = e->hp;
        }
        const int32_t gap = a->tile.chebyshev_dist(e->tile);
        if (gap < b.best_gap) {
            b.best_gap = gap;
            b.gap_tick = now;
        }

        // Exemptions: 1-blow kill or 1-blow water push, or deliberate offence/assault tasks.
        const bool one_blow = (gap <= 1 && e->hp <= blow_damage(a->type)) ||
                              (plan.water_hunt && water_push_blows(v, *e, {a}) == 1u);
        const TaskId owner = c.ledger.owner(aid);
        if (owner == StandardBot::kSurvival || one_blow || is_offence_owner(owner) || fight.is_assault(aid)) {
            ++it;
            continue;
        }

        const bool chasing = a->state == sim::UnitState::Walking || a->state == sim::UnitState::Attacking;
        const bool past_leash = a->tile.chebyshev_dist(b.anchor) > anchor_leash ||
                                (own.present && a->tile.chebyshev_dist(own.entrance) > home_leash);
        const bool target_moving = e->state == sim::UnitState::Walking;
        const bool is_orphan = owner == kNoTask && now >= b.tick + kOrphanGrace && chasing &&
                               ((target_moving && (a->tile.chebyshev_dist(b.anchor) > 4 || past_leash)) ||
                                now >= b.gap_tick + kNoProgressTicks);
        const bool circling = plan.r5_tactics && chasing && gap >= 2 && now >= b.tick + 90u &&
            e->hp > 3 && !e->idle() && e->state != sim::UnitState::PlacingFire &&
            e->state != sim::UnitState::ExtinguishingFire && e->state != sim::UnitState::Infiltrating;
        const bool kited = circling || (past_leash && chasing && e->hp >= b.target_hp0 && now >= b.gap_tick + kNoProgressTicks) ||
                           (tactics_.base_fire_in && chasing && a->tile.chebyshev_dist(own.origin) > 6 &&
                            e->tile.chebyshev_dist(own.origin) > 7);

        if (!is_orphan && !kited) {
            ++it;
            continue;
        }

        if (plan.r5_tactics && own.present) tactics_.return_home_until[aid] = now + 160u;
        if (owner != kNoTask) c.ledger.release(aid, owner);
        if (near_foe_hill(a->tile) && a->type != sim::AntType::Thief && !a->holding && a->carried_points == 0) {
            tactics_.retreat_requests.push_back(aid);
            tactics_.retreat_threats[aid] = e->tile;
        } else {
            to_stop.push_back(aid);
        }
        if (kited) {
            tactics_.chase_shun[b.target] = now + (circling ? 160u : kChaseShunTicks);
            ++leash_aborts_;
        } else {
            ++orphan_stops_;
        }
        it = binds_.erase(it);
    }

    if (!to_stop.empty()) {
        std::sort(to_stop.begin(), to_stop.end());
        to_stop.erase(std::unique(to_stop.begin(), to_stop.end()), to_stop.end());
        c.orders.stop(to_stop, Priority::Urgent);
    }
}

}  // namespace ants::ai
