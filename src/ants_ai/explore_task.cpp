#include "ants_ai/explore_task.hpp"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <limits>

#include "ants_sim/movement_tables.hpp"

namespace ants::ai {

namespace {

constexpr int32_t kSectorSize = 8;
constexpr uint64_t kStuckTicks = 90u;
constexpr uint64_t kReissueTicks = 60u;
constexpr uint64_t kSectorCooldownTicks = 360u;
constexpr uint64_t kMaxJobTicks = 420u;

std::pair<int32_t, int32_t> sector_of(sim::TileCoord t) noexcept {
    return {t.x / kSectorSize, t.y / kSectorSize};
}

bool tile_safe_for_scout(const BotView& view, uint8_t seat, sim::TileCoord t) noexcept {
    if (!view.has_grid()) return false;
    const sim::Grid& g = view.grid();
    if (!g.in_bounds(t)) return false;
    if (view.powerup_at(t) != nullptr) return false;
    if (g.has_powerup_at(t) || g.has_fire_at(t) || g.has_bomb_at(t)) return false;
    return MapInfo::walkable(g, seat, t, view.walk_context());
}

}  // namespace

sim::TileCoord ExploreTask::pick_target(const TaskContext& context, const AntView& ant,
                                        const std::vector<sim::TileCoord>& taken_targets) const {
    const BotView& view = context.view;
    if (!view.has_grid()) return sim::TileCoord{-1, -1};
    const int32_t w = view.fog_width();
    const int32_t h = view.fog_height();
    if (w <= 0 || h <= 0) return sim::TileCoord{-1, -1};

    const uint64_t now = view.tick();
    const int32_t sx_count = (w + kSectorSize - 1) / kSectorSize;
    const int32_t sy_count = (h + kSectorSize - 1) / kSectorSize;

    bool have_any_unexplored = false;
    const std::vector<uint8_t>& vis = view.visibility_grid();
    for (uint8_t v : vis) {
        if (v == static_cast<uint8_t>(sim::TileVisibility::Unexplored)) {
            have_any_unexplored = true;
            break;
        }
    }

    sim::TileCoord best{-1, -1};
    int64_t best_score = std::numeric_limits<int64_t>::min();

    for (int32_t sy = 0; sy < sy_count; ++sy) {
        for (int32_t sx = 0; sx < sx_count; ++sx) {
            const auto cit = cooled_.find({sx, sy});
            if (cit != cooled_.end() && now < cit->second) continue;

            const int32_t x0 = sx * kSectorSize;
            const int32_t y0 = sy * kSectorSize;
            const int32_t x1 = std::min(w, x0 + kSectorSize);
            const int32_t y1 = std::min(h, y0 + kSectorSize);

            int32_t unexplored = 0;
            int32_t shroud = 0;
            int32_t visible = 0;
            sim::TileCoord cand{-1, -1};
            int32_t cand_dist = std::numeric_limits<int32_t>::max();
            const int32_t cx = (x0 + x1) / 2;
            const int32_t cy = (y0 + y1) / 2;

            for (int32_t y = y0; y < y1; ++y) {
                for (int32_t x = x0; x < x1; ++x) {
                    const sim::TileCoord t{x, y};
                    const uint8_t tv = view.tile_visibility(t);
                    if (tv == static_cast<uint8_t>(sim::TileVisibility::Unexplored)) ++unexplored;
                    else if (tv == static_cast<uint8_t>(sim::TileVisibility::Shroud)) ++shroud;
                    else ++visible;

                    if (!tile_safe_for_scout(view, context.seat, t)) continue;
                    // Prefer unexplored or shrouded tiles near sector center as the exact click tile.
                    const int32_t d_center = std::abs(x - cx) + std::abs(y - cy) +
                                             (tv == static_cast<uint8_t>(sim::TileVisibility::Visible) ? 6 : 0);
                    if (d_center < cand_dist) {
                        cand_dist = d_center;
                        cand = t;
                    }
                }
            }
            if (cand.x < 0) continue;
            if (have_any_unexplored && unexplored == 0) continue;
            if (!have_any_unexplored && shroud == 0) continue;

            const int32_t dist = ant.tile.chebyshev_dist(cand);
            if (dist <= 2) continue;

            int32_t min_other = 1000;
            for (const sim::TileCoord& ot : taken_targets) {
                min_other = std::min(min_other, cand.chebyshev_dist(ot));
            }
            // Also prefer sectors away from currently active friendly ants so scouts spread vision.
            int32_t min_ally_ant = 1000;
            for (const AntView& m : view.mine()) {
                if (m.id == ant.id) continue;
                min_ally_ant = std::min(min_ally_ant, cand.chebyshev_dist(m.tile));
            }

            const int64_t frontier_bonus = (unexplored > 0 && (shroud > 0 || visible > 0)) ? 140 : 0;
            const int64_t fog_weight = have_any_unexplored ? static_cast<int64_t>(unexplored) * 12
                                                           : static_cast<int64_t>(shroud) * 8;
            const int64_t spread_penalty = min_other < 12 ? static_cast<int64_t>(12 - min_other) * 35 : 0;
            const int64_t crowd_penalty = min_ally_ant < 7 ? static_cast<int64_t>(7 - min_ally_ant) * 18 : 0;
            const int64_t dist_penalty = static_cast<int64_t>(dist) * 11;
            const int64_t score = fog_weight + frontier_bonus - dist_penalty - spread_penalty - crowd_penalty;

            if (score > best_score) {
                best_score = score;
                best = cand;
            }
        }
    }

    return best;
}

void ExploreTask::step(TaskContext& context) {
    const BotView& view = context.view;
    if (!view.fog_of_war() || !view.has_grid()) {
        if (!scouts_.empty()) {
            context.ledger.release_all(id_);
            scouts_.clear();
        }
        return;
    }

    // Release any orphaned ledger claims left when on_command(Fate::Filtered) dropped a scout job.
    for (const AntView& a : view.mine()) {
        if (context.ledger.owner(a.id) == id_ && scouts_.count(a.id) == 0u) {
            context.ledger.release(a.id, id_);
        }
    }

    const uint64_t now = view.tick();
    // Prune expired sector cooldowns.
    for (auto it = cooled_.begin(); it != cooled_.end();) {
        if (now >= it->second) it = cooled_.erase(it);
        else ++it;
    }

    // Count unexplored tiles & reachable known food piles.
    uint32_t unexplored_tiles = 0u;
    uint32_t total_tiles = static_cast<uint32_t>(view.visibility_grid().size());
    for (uint8_t tv : view.visibility_grid()) {
        if (tv == static_cast<uint8_t>(sim::TileVisibility::Unexplored)) ++unexplored_tiles;
    }

    bool any_reachable_food = false;
    for (const PileView& p : view.piles()) {
        const PileInfo* info = context.map.pile(p.index);
        if (info == nullptr || info->approach[context.seat].reachable()) {
            any_reachable_food = true;
            break;
        }
    }

    bool any_visible_enemy = false;
    for (const AntView& e : view.others()) {
        if (e.team != context.seat && !(view.ally() < sim::MAX_PLAYERS && e.team == view.ally())) {
            any_visible_enemy = true;
            break;
        }
    }

    // Determine desired scout count based on current fog & economy state.
    size_t want_scouts = 0u;
    const size_t total_ants = view.mine().size();
    if (view.game_mode() == sim::GameMode::Kills187) {
        if (!any_visible_enemy && total_ants >= 1u) {
            want_scouts = std::min<size_t>(4u, std::max<size_t>(1u, total_ants / 2u));
        }
    } else if (!any_reachable_food) {
        // No food known yet (or all known food exhausted): prioritize fanning out into dark fog!
        want_scouts = std::min<size_t>(3u, total_ants);
    } else if (total_tiles > 0u && unexplored_tiles * 100u > total_tiles * 15u && total_ants >= 4u) {
        // Keep 1 scout expanding map knowledge while the rest harvest known food.
        want_scouts = 1u;
    }

    // Build quick lookup of own living ants.
    std::map<uint32_t, const AntView*> by_id;
    for (const AntView& a : view.mine()) by_id.emplace(a.id, &a);

    // Update or release existing scout jobs.
    for (auto it = scouts_.begin(); it != scouts_.end();) {
        const uint32_t ant_id = it->first;
        ScoutJob& job = it->second;
        const auto ait = by_id.find(ant_id);
        const bool lost_owner = context.ledger.owner(ant_id) != id_;
        if (ait == by_id.end() || lost_owner) {
            it = scouts_.erase(it);
            continue;
        }
        const AntView& ant = *ait->second;
        if (ant.holding || ant.carried_points > 0 || (view.hill_enterable() && ant.hp < 5u) || !ant.takes_orders()) {
            context.ledger.release(ant_id, id_);
            it = scouts_.erase(it);
            continue;
        }
        if (ant.tile != job.last_tile) {
            job.last_tile = ant.tile;
            job.moved_tick = now;
        }
        const bool arrived = ant.tile.chebyshev_dist(job.target) <= 3 || view.is_tile_visible(job.target);
        const bool stuck = (ant.state == sim::UnitState::CantGo) ||
                           (ant.idle() && now >= job.moved_tick + kStuckTicks) ||
                           (now >= job.assigned_tick + kMaxJobTicks);
        if (arrived || stuck || !tile_safe_for_scout(view, context.seat, job.target)) {
            cooled_[sector_of(job.target)] = now + kSectorCooldownTicks;
            context.ledger.release(ant_id, id_);
            it = scouts_.erase(it);
            continue;
        }
        ++it;
    }

    // Trim excess scouts if desired count shrank (e.g. a food pile was just discovered!).
    while (scouts_.size() > want_scouts) {
        const uint32_t drop_id = scouts_.rbegin()->first;
        context.ledger.release(drop_id, id_);
        scouts_.erase(drop_id);
    }

    // Collect currently targeted tiles so new scouts fan out cleanly.
    std::vector<sim::TileCoord> taken_targets;
    taken_targets.reserve(scouts_.size());
    for (const auto& kv : scouts_) taken_targets.push_back(kv.second.target);

    // Re-issue order if an active scout stopped walking before reaching its target.
    for (auto& kv : scouts_) {
        const AntView& ant = *by_id[kv.first];
        ScoutJob& job = kv.second;
        if (ant.idle() && !view.has_pending_path(ant.id) && now >= job.last_order_tick + kReissueTicks) {
            context.orders.move(std::vector<uint32_t>{ant.id}, job.target, Priority::Background);
            job.last_order_tick = now;
            ++orders_issued_;
        }
    }

    if (scouts_.size() >= want_scouts) return;

    // Candidate scouts: empty-handed, healthy, orderable ants that our ledger rank can take.
    const uint8_t my_rank = context.ledger.rank(id_);
    std::vector<const AntView*> candidates;
    for (const AntView& a : view.mine()) {
        if (scouts_.count(a.id) != 0u) continue;
        if (a.holding || a.carried_points > 0 || (view.hill_enterable() && a.hp < 5u) || !a.takes_orders()) continue;
        if (view.powerup_at(a.tile) != nullptr) continue;
        const TaskId cur_owner = context.ledger.owner(a.id);
        if (cur_owner != kNoTask && cur_owner != id_ && context.ledger.rank(cur_owner) >= my_rank) continue;
        candidates.push_back(&a);
    }
    // Prefer idle default-type workers first so combat/specialist ants keep their jobs.
    std::sort(candidates.begin(), candidates.end(), [&](const AntView* x, const AntView* y) {
        const bool x_def = (x->type == view.default_ant_type());
        const bool y_def = (y->type == view.default_ant_type());
        if (x_def != y_def) return x_def;
        const bool x_idle = x->idle();
        const bool y_idle = y->idle();
        if (x_idle != y_idle) return x_idle;
        return x->id < y->id;
    });

    for (const AntView* ant : candidates) {
        if (scouts_.size() >= want_scouts) break;
        const sim::TileCoord target = pick_target(context, *ant, taken_targets);
        if (target.x < 0) break;
        if (!context.ledger.take(ant->id, id_)) continue;
        ScoutJob job;
        job.target = target;
        job.last_tile = ant->tile;
        job.assigned_tick = now;
        job.moved_tick = now;
        job.last_order_tick = now;
        scouts_.emplace(ant->id, job);
        taken_targets.push_back(target);
        context.orders.move(std::vector<uint32_t>{ant->id}, target, Priority::Background);
        ++orders_issued_;
    }
}

void ExploreTask::on_command(const sim::Command& command, Bot::Fate fate, uint64_t tick) {
    if (fate != Bot::Fate::Filtered) return;
    if (command.type != sim::CommandType::GroupMove) return;
    const sim::TileCoord target{command.tile_x, command.tile_y};
    for (uint32_t id : command.ants) {
        const auto it = scouts_.find(id);
        if (it != scouts_.end() && it->second.target == target) {
            cooled_[sector_of(target)] = tick + kSectorCooldownTicks;
            scouts_.erase(it);
        }
    }
}

}  // namespace ants::ai
