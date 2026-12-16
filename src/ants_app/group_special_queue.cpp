// Client-side tile-painting preview and cooperative multi-wave special-order queue (Issue #79).
#include "ants_app/group_special_queue.hpp"

#include <algorithm>
#include <cstdlib>
#include <limits>
#include <unordered_map>
#include <unordered_set>

namespace ants::app {

namespace {

bool is_ability_working_snapshot(const sim::AntSnapshot& s, bool pending_path) noexcept {
    if (pending_path) return true;
    if (s.state == sim::UnitState::Walking ||
        s.state == sim::UnitState::PlacingFire ||
        s.state == sim::UnitState::ExtinguishingFire ||
        s.state == sim::UnitState::PlantingBomb ||
        s.state == sim::UnitState::DefusingBomb) {
        return true;
    }
    return s.action == sim::AntUnit::kActionWalk ||
           s.action == sim::AntUnit::kActionIgnite ||
           s.action == sim::AntUnit::kActionExtinguish ||
           s.action == sim::AntUnit::kActionPlant ||
           s.action == sim::AntUnit::kActionDefuse;
}

bool is_ant_idle_for_followup(const sim::AntSnapshot& s, bool pending_path) noexcept {
    if (pending_path || s.hp == 0 || s.is_drowning || s.frozen) return false;
    return s.action == sim::AntUnit::kActionIdle && s.state == sim::UnitState::Idle;
}

bool is_ant_ready_for_interrupt(const sim::AntSnapshot& s) noexcept {
    if (s.hp == 0 || s.is_drowning || s.frozen) return false;
    return s.action == sim::AntUnit::kActionIdle ||
           s.action == sim::AntUnit::kActionWalk ||
           s.action == sim::AntUnit::kActionStun;
}

}  // namespace

// =========================================================================
// GroupSpecialPaintState
// =========================================================================

bool GroupSpecialPaintState::update_motion(int32_t screen_x,
                                           int32_t screen_y,
                                           sim::TileCoord current_tile,
                                           bool shift) {
    if (!armed_) return false;
    const bool moved = std::abs(screen_x - press_x_) > kDragSlopPx ||
                       std::abs(screen_y - press_y_) > kDragSlopPx;
    if (!active_) {
        if (!moved || (current_tile == anchor_tile_ && !shift)) return false;
        active_ = true;
    }

    shape_ = shift ? sim::PaintShape::FilledRect : sim::PaintShape::Path;
    if (current_tile != last_tile_) {
        sim::append_tile_segment(path_tiles_, last_tile_, current_tile, sim::kMaxGroupSpecialTiles);
        last_tile_ = current_tile;
    }
    if (shape_ == sim::PaintShape::FilledRect) {
        preview_tiles_ = sim::rasterize_tile_rect(anchor_tile_, current_tile, sim::kMaxGroupSpecialTiles);
    } else {
        preview_tiles_ = path_tiles_;
    }
    return true;
}

// =========================================================================
// GroupSpecialQueue
// =========================================================================

void GroupSpecialQueue::release_ants(const std::vector<uint32_t>& ant_ids) {
    if (jobs_.empty() || ant_ids.empty()) return;
    std::unordered_set<uint32_t> drop(ant_ids.begin(), ant_ids.end());
    for (SpecialJob& job : jobs_) {
        job.squad.erase(
            std::remove_if(job.squad.begin(), job.squad.end(),
                           [&](const ActiveAntTask& t) { return drop.count(t.ant_id) != 0u; }),
            job.squad.end());
    }
    prune_empty_jobs();
}

bool GroupSpecialQueue::tile_claimed_by_any_job(sim::TileCoord tile, const SpecialJob* ignore_job) const noexcept {
    for (const SpecialJob& job : jobs_) {
        if (&job == ignore_job) continue;
        for (const ActiveAntTask& t : job.squad) {
            if (t.dispatched && t.tile == tile) return true;
        }
        for (const sim::TileCoord& pt : job.pending_tiles) {
            if (pt == tile) return true;
        }
    }
    return false;
}

bool GroupSpecialQueue::squad_matches(const SpecialJob& job,
                                      uint8_t issuer,
                                      sim::GroupSpecialKind kind,
                                      const std::vector<uint32_t>& selected_ant_ids) const noexcept {
    if (job.issuer != issuer || job.kind != kind) return false;
    if (job.squad.empty() || selected_ant_ids.empty()) return false;
    std::unordered_set<uint32_t> job_set;
    job_set.reserve(job.squad.size() * 2u + 1u);
    for (const ActiveAntTask& t : job.squad) job_set.insert(t.ant_id);
    std::unordered_set<uint32_t> sel_set(selected_ant_ids.begin(), selected_ant_ids.end());
    return job_set == sel_set;
}

void GroupSpecialQueue::prune_empty_jobs() noexcept {
    jobs_.erase(
        std::remove_if(jobs_.begin(), jobs_.end(),
                       [](const SpecialJob& job) {
                           if (job.squad.empty()) return true;
                           if (!job.pending_tiles.empty()) return false;
                           for (const ActiveAntTask& t : job.squad) {
                               if (t.dispatched) return false;
                           }
                           return true;
                       }),
        jobs_.end());
}

size_t GroupSpecialQueue::pending_tile_count() const noexcept {
    size_t total = 0u;
    for (const SpecialJob& job : jobs_) {
        total += job.pending_tiles.size();
        for (const ActiveAntTask& t : job.squad) {
            if (t.dispatched) ++total;
        }
    }
    return total;
}

size_t GroupSpecialQueue::dispatch_free_ants(SpecialJob& job,
                                             const sim::SimulationEngine& sim,
                                             const SubmitFn& submit_fn,
                                             bool allow_walking_interrupt,
                                             std::vector<sim::TileCoord>* dispatched_tiles_out,
                                             uint32_t* first_ack_out) {
    if (job.pending_tiles.empty() || !submit_fn) return 0u;

    const std::vector<sim::AntSnapshot>& snaps = sim.get_ant_snapshots();
    std::unordered_map<uint32_t, const sim::AntSnapshot*> snap_by_id;
    snap_by_id.reserve(snaps.size() * 2u + 1u);
    for (const sim::AntSnapshot& s : snaps) {
        if (s.player_id == job.issuer && s.hp > 0 && !s.is_drowning) {
            snap_by_id.emplace(s.id, &s);
        }
    }

    const sim::AntType expected_type = sim::ant_type_for_group_special(job.kind);
    std::vector<uint32_t> free_ants;
    free_ants.reserve(job.squad.size());
    for (const ActiveAntTask& t : job.squad) {
        if (t.dispatched) continue;
        const auto it = snap_by_id.find(t.ant_id);
        if (it == snap_by_id.end() || it->second->type != expected_type) continue;
        const bool ready = allow_walking_interrupt
            ? is_ant_ready_for_interrupt(*it->second)
            : is_ant_idle_for_followup(*it->second, sim.has_pending_path(t.ant_id));
        if (ready) {
            free_ants.push_back(t.ant_id);
        }
    }
    if (free_ants.empty()) return 0u;

    std::vector<sim::TileCoord> assignable;
    assignable.reserve(job.pending_tiles.size());
    for (const sim::TileCoord& tile : job.pending_tiles) {
        if (!sim::is_group_special_tile_valid(sim, job.issuer, job.kind, tile)) continue;
        if (tile_claimed_by_any_job(tile, &job)) continue;
        bool in_flight_here = false;
        for (const ActiveAntTask& t : job.squad) {
            if (t.dispatched && t.tile == tile) {
                in_flight_here = true;
                break;
            }
        }
        if (!in_flight_here) assignable.push_back(tile);
    }
    if (assignable.empty()) return 0u;

    // Match free ants against the current front wave layer (size <= squad.size()) using nearest-first
    // Chebyshev + Euclidean cost, preserving the original farthest-first ordering of pending_tiles
    // without re-sorting relative to a single idle ant (which would cause lane crossings).
    const size_t layer_size = std::min(assignable.size(), std::max(job.squad.size(), free_ants.size()));
    const size_t wave_count = std::min({free_ants.size(), layer_size, sim::kMaxGroupSpecialCommands});
    std::vector<uint8_t> ant_used(free_ants.size(), 0u);
    std::vector<uint8_t> tile_used(layer_size, 0u);

    size_t sent = 0u;
    const uint64_t now_tick = sim.current_tick();
    for (size_t step = 0; step < wave_count; ++step) {
        size_t best_a = free_ants.size();
        size_t best_t = layer_size;
        uint32_t best_cheb = std::numeric_limits<uint32_t>::max();
        int64_t best_d2 = std::numeric_limits<int64_t>::max();

        for (size_t ai = 0; ai < free_ants.size(); ++ai) {
            if (ant_used[ai] != 0u) continue;
            const sim::AntSnapshot& s = *snap_by_id[free_ants[ai]];
            const int32_t ax = s.px / 32;
            const int32_t ay = s.py / 32;
            for (size_t ti = 0; ti < layer_size; ++ti) {
                if (tile_used[ti] != 0u) continue;
                const sim::TileCoord& tile = assignable[ti];
                const int32_t dx = std::abs(ax - tile.x);
                const int32_t dy = std::abs(ay - tile.y);
                const uint32_t cheb = static_cast<uint32_t>(std::max(dx, dy)) << 4;
                const int64_t d2 = static_cast<int64_t>(dx) * static_cast<int64_t>(dx) +
                                   static_cast<int64_t>(dy) * static_cast<int64_t>(dy);
                if (cheb < best_cheb || (cheb == best_cheb && d2 < best_d2)) {
                    best_cheb = cheb;
                    best_d2 = d2;
                    best_a = ai;
                    best_t = ti;
                }
            }
        }
        if (best_a >= free_ants.size() || best_t >= layer_size) break;
        ant_used[best_a] = 1u;
        tile_used[best_t] = 1u;

        const uint32_t ant_id = free_ants[best_a];
        const sim::TileCoord target_tile = assignable[best_t];
        sim::Command cmd;
        cmd.type = sim::CommandType::GroupSpecial;
        cmd.issuer = job.issuer;
        cmd.tile_x = static_cast<int16_t>(target_tile.x);
        cmd.tile_y = static_cast<int16_t>(target_tile.y);
        cmd.ants.push_back(ant_id);

        const sim::CommandResult res = submit_fn(cmd);
        if (!res.accepted() && res.needing_order == 0u) continue;
        ++sent;
        if (dispatched_tiles_out != nullptr) dispatched_tiles_out->push_back(target_tile);
        if (first_ack_out != nullptr && *first_ack_out == 0u && res.ack_ant != 0u) {
            *first_ack_out = res.ack_ant;
        }
        for (ActiveAntTask& task : job.squad) {
            if (task.ant_id == ant_id) {
                task.tile = target_tile;
                task.dispatched = true;
                task.assigned_tick = now_tick;
                task.observed_working = false;
                break;
            }
        }
        job.pending_tiles.erase(
            std::remove(job.pending_tiles.begin(), job.pending_tiles.end(), target_tile),
            job.pending_tiles.end());
        job.last_progress_tick = now_tick;
    }
    return sent;
}

GroupSpecialDispatchResult GroupSpecialQueue::submit_tiles(const sim::SimulationEngine& sim,
                                                           uint8_t issuer,
                                                           const std::vector<uint32_t>& selected_ant_ids,
                                                           const std::vector<sim::TileCoord>& candidate_tiles,
                                                           bool append,
                                                           const SubmitFn& submit_fn,
                                                           sim::GroupSpecialKind forced_kind) {
    GroupSpecialDispatchResult out;
    if (issuer >= sim::MAX_PLAYERS || selected_ant_ids.empty() || candidate_tiles.empty() || !submit_fn) {
        return out;
    }

    sim::AntType common_type = sim::AntType::Worker;
    if (!sim::is_homogeneous_group_special(sim, issuer, selected_ant_ids, common_type) ||
        !sim::supports_group_special_paint(common_type)) {
        return out;
    }

    const sim::GroupSpecialKind kind = (forced_kind != sim::GroupSpecialKind::None)
        ? forced_kind
        : sim::infer_group_special_kind(sim, issuer, common_type, candidate_tiles);
    if (kind == sim::GroupSpecialKind::None || sim::ant_type_for_group_special(kind) != common_type) {
        return out;
    }

    // Deduplicate valid alive issuer-owned selected ants in selection order.
    const std::vector<sim::AntSnapshot>& snaps = sim.get_ant_snapshots();
    std::unordered_map<uint32_t, const sim::AntSnapshot*> snap_by_id;
    snap_by_id.reserve(snaps.size() * 2u + 1u);
    for (const sim::AntSnapshot& s : snaps) {
        if (s.player_id == issuer && s.hp > 0 && !s.is_drowning) {
            snap_by_id.emplace(s.id, &s);
        }
    }

    std::vector<uint32_t> clean_ants;
    clean_ants.reserve(selected_ant_ids.size());
    std::unordered_set<uint32_t> seen_ants;
    seen_ants.reserve(selected_ant_ids.size() * 2u + 1u);
    for (uint32_t id : selected_ant_ids) {
        if (!seen_ants.insert(id).second) continue;
        const auto it = snap_by_id.find(id);
        if (it != snap_by_id.end() && it->second->type == common_type) {
            clean_ants.push_back(id);
        }
    }
    if (clean_ants.empty()) return out;

    // Filter candidate tiles to currently valid or transiently blocked (e.g. a teammate momentarily standing on it).
    std::vector<sim::TileCoord> accepted_tiles;
    accepted_tiles.reserve(std::min(candidate_tiles.size(), sim::kMaxGroupSpecialTiles));
    for (const sim::TileCoord& tile : candidate_tiles) {
        if (accepted_tiles.size() >= sim::kMaxGroupSpecialTiles) break;
        if (!sim::is_group_special_tile_valid(sim, issuer, kind, tile) &&
            !sim::is_group_special_tile_transiently_blocked(sim, kind, tile)) {
            continue;
        }
        bool dup = false;
        for (const sim::TileCoord& existing : accepted_tiles) {
            if (existing == tile) {
                dup = true;
                break;
            }
        }
        if (!dup) accepted_tiles.push_back(tile);
    }
    if (accepted_tiles.empty()) return out;

    out.kind = kind;
    const uint64_t now_tick = sim.current_tick();

    // When appending (Shift+Right-Click multi-click or Shift-drag), extend an existing matching squad+kind job if one exists.
    SpecialJob* target_job = nullptr;
    if (append) {
        for (SpecialJob& job : jobs_) {
            if (squad_matches(job, issuer, kind, clean_ants)) {
                target_job = &job;
                break;
            }
        }
    }

    if (target_job != nullptr) {
        for (const sim::TileCoord& tile : accepted_tiles) {
            if (target_job->pending_tiles.size() >= sim::kMaxGroupSpecialTiles) break;
            bool already = false;
            for (const sim::TileCoord& p : target_job->pending_tiles) {
                if (p == tile) {
                    already = true;
                    break;
                }
            }
            for (const ActiveAntTask& t : target_job->squad) {
                if (t.dispatched && t.tile == tile) {
                    already = true;
                    break;
                }
            }
            if (!already) target_job->pending_tiles.push_back(tile);
        }
        target_job->last_progress_tick = now_tick;
        out.commands_sent = dispatch_free_ants(*target_job, sim, submit_fn, true, &out.dispatched_tiles, &out.ack_ant);
        out.queued_tiles = target_job->pending_tiles.size();
        prune_empty_jobs();
        return out;
    }

    // Fresh job: release these ants from any older job they participated in.
    release_ants(clean_ants);
    if (jobs_.size() >= kMaxJobs) {
        jobs_.erase(jobs_.begin());
    }

    SpecialJob job;
    job.issuer = issuer;
    job.kind = kind;
    job.last_progress_tick = now_tick;
    job.squad.reserve(clean_ants.size());
    for (uint32_t id : clean_ants) {
        job.squad.push_back(ActiveAntTask{id, sim::TileCoord{0, 0}, false, false, 0u, 0u});
    }

    // Immediate first wave via the deterministic cooperative planner (handles walking/idle/stunned ants too).
    std::vector<sim::TileCoord> immediately_valid;
    std::vector<sim::TileCoord> deferred_blocked;
    for (const sim::TileCoord& tile : accepted_tiles) {
        if (sim::is_group_special_tile_valid(sim, issuer, kind, tile) && !tile_claimed_by_any_job(tile)) {
            immediately_valid.push_back(tile);
        } else {
            deferred_blocked.push_back(tile);
        }
    }

    const sim::GroupSpecialPlan plan = sim::plan_group_special_commands(
        sim, issuer, clean_ants, immediately_valid, kind, sim::kMaxGroupSpecialCommands);

    for (size_t i = 0; i < plan.commands.size() && i < plan.assignments.size(); ++i) {
        const sim::CommandResult res = submit_fn(plan.commands[i]);
        if (!res.accepted() && res.needing_order == 0u) continue;
        ++out.commands_sent;
        const sim::SpecialAssignment& asgn = plan.assignments[i];
        out.dispatched_tiles.push_back(asgn.tile);
        if (out.ack_ant == 0u && res.ack_ant != 0u) out.ack_ant = res.ack_ant;
        for (ActiveAntTask& task : job.squad) {
            if (task.ant_id == asgn.ant_id) {
                task.tile = asgn.tile;
                task.dispatched = true;
                task.assigned_tick = now_tick;
                task.observed_working = false;
                break;
            }
        }
    }

    job.pending_tiles = plan.remaining_tiles;
    for (const sim::TileCoord& tile : deferred_blocked) {
        if (job.pending_tiles.size() >= sim::kMaxGroupSpecialTiles) break;
        if (std::find(job.pending_tiles.begin(), job.pending_tiles.end(), tile) == job.pending_tiles.end()) {
            job.pending_tiles.push_back(tile);
        }
    }

    out.queued_tiles = job.pending_tiles.size();
    jobs_.push_back(std::move(job));
    prune_empty_jobs();
    return out;
}

size_t GroupSpecialQueue::tick(const sim::SimulationEngine& sim, const SubmitFn& submit_fn) {
    if (jobs_.empty() || !submit_fn) return 0u;
    if (sim.is_match_over()) {
        jobs_.clear();
        return 0u;
    }

    const std::vector<sim::AntSnapshot>& snaps = sim.get_ant_snapshots();
    std::unordered_map<uint32_t, const sim::AntSnapshot*> snap_by_id;
    snap_by_id.reserve(snaps.size() * 2u + 1u);
    for (const sim::AntSnapshot& s : snaps) {
        if (s.hp > 0 && !s.is_drowning) {
            snap_by_id.emplace(s.id, &s);
        }
    }

    const uint64_t now_tick = sim.current_tick();
    size_t total_sent = 0u;

    for (SpecialJob& job : jobs_) {
        if (sim.is_player_dropped(job.issuer)) {
            job.squad.clear();
            continue;
        }
        const sim::AntType expected_type = sim::ant_type_for_group_special(job.kind);

        // 1. Update each ant in the squad: re-queue unfinished tiles from dead/morphed ants, then prune them.
        for (const ActiveAntTask& t : job.squad) {
            const auto it = snap_by_id.find(t.ant_id);
            const bool dead_or_changed = (it == snap_by_id.end() ||
                                          it->second->player_id != job.issuer ||
                                          it->second->type != expected_type);
            if (dead_or_changed && t.dispatched &&
                !sim::is_group_special_tile_done(sim, job.kind, t.tile) &&
                (sim::is_group_special_tile_valid(sim, job.issuer, job.kind, t.tile) ||
                 sim::is_group_special_tile_transiently_blocked(sim, job.kind, t.tile)) &&
                job.pending_tiles.size() < sim::kMaxGroupSpecialTiles &&
                std::find(job.pending_tiles.begin(), job.pending_tiles.end(), t.tile) == job.pending_tiles.end()) {
                job.pending_tiles.push_back(t.tile);
            }
        }
        job.squad.erase(
            std::remove_if(job.squad.begin(), job.squad.end(),
                           [&](const ActiveAntTask& t) {
                               const auto it = snap_by_id.find(t.ant_id);
                               return it == snap_by_id.end() ||
                                      it->second->player_id != job.issuer ||
                                      it->second->type != expected_type;
                           }),
            job.squad.end());
        if (job.squad.empty()) continue;

        bool any_dispatched = false;
        for (ActiveAntTask& task : job.squad) {
            if (!task.dispatched) continue;
            const sim::AntSnapshot& s = *snap_by_id[task.ant_id];
            const bool pending_path = sim.has_pending_path(task.ant_id);
            if (is_ability_working_snapshot(s, pending_path)) {
                task.observed_working = true;
                job.last_progress_tick = now_tick;
                any_dispatched = true;
                continue;
            }
            if (s.action == sim::AntUnit::kActionCantGo) {
                task.observed_working = true;
                any_dispatched = true;
                continue;
            }
            if (!task.observed_working && now_tick < task.assigned_tick + kLatencyGraceTicks) {
                any_dispatched = true;
                continue;
            }

            // Ant returned to idle (or latency grace expired): check whether its target tile finished.
            const sim::TileCoord finished_tile = task.tile;
            task.dispatched = false;
            task.observed_working = false;
            if (sim::is_group_special_tile_done(sim, job.kind, finished_tile)) {
                job.last_progress_tick = now_tick;
            } else if (sim::is_group_special_tile_valid(sim, job.issuer, job.kind, finished_tile) ||
                       sim::is_group_special_tile_transiently_blocked(sim, job.kind, finished_tile)) {
                uint8_t& retries = job.tile_retries[tile_key(finished_tile)];
                if (retries < kMaxTileRetries) {
                    ++retries;
                    if (job.pending_tiles.size() < sim::kMaxGroupSpecialTiles &&
                        std::find(job.pending_tiles.begin(), job.pending_tiles.end(), finished_tile) == job.pending_tiles.end()) {
                        job.pending_tiles.push_back(finished_tile);
                    }
                }
            }
        }

        // 2. Prune completed or permanently invalid tiles from pending_tiles.
        job.pending_tiles.erase(
            std::remove_if(job.pending_tiles.begin(), job.pending_tiles.end(),
                           [&](const sim::TileCoord& tile) {
                               if (sim::is_group_special_tile_done(sim, job.kind, tile)) return true;
                               return !sim::is_group_special_tile_valid(sim, job.issuer, job.kind, tile) &&
                                      !sim::is_group_special_tile_transiently_blocked(sim, job.kind, tile);
                           }),
            job.pending_tiles.end());

        // 3. Dispatch next wave to any free idle ants in the squad.
        const size_t sent = dispatch_free_ants(job, sim, submit_fn, false, nullptr, nullptr);
        total_sent += sent;
        if (sent > 0u) any_dispatched = true;

        // 3b. Cooperative step-aside: if an idle squad ant is standing directly on a remaining pending
        //     tile (common after planting/igniting an adjacent tile in a tight line or area fill),
        //     nudge it off the pending tile via a standard GroupMove so the next wave can proceed.
        if (!job.pending_tiles.empty() &&
            (job.kind == sim::GroupSpecialKind::FireIgnite || job.kind == sim::GroupSpecialKind::BomberPlant)) {
            std::unordered_set<uint64_t> pending_set;
            pending_set.reserve(job.pending_tiles.size() * 2u + 1u);
            for (const sim::TileCoord& pt : job.pending_tiles) pending_set.insert(tile_key(pt));
            std::unordered_set<uint64_t> reserved_step;

            auto is_safe_step_tile = [&](sim::TileCoord c) -> bool {
                if (!sim.grid().in_bounds(c)) return false;
                if (pending_set.count(tile_key(c)) != 0u || reserved_step.count(tile_key(c)) != 0u) return false;
                const sim::TileCell& cell = sim.grid().get_cell(c);
                if (cell.terrain_type != sim::TERRAIN_WALKABLE || cell.is_obstacle() ||
                    sim.grid().is_solid_object(c) || cell.has_bomb() || cell.has_fire() ||
                    cell.has_reserved() || cell.base_owner_team < sim::MAX_PLAYERS || cell.is_base_hole) {
                    return false;
                }
                return !sim.has_living_ant_at(c);
            };

            for (ActiveAntTask& task : job.squad) {
                if (task.dispatched || now_tick < task.step_aside_cooldown_tick) continue;
                const auto it = snap_by_id.find(task.ant_id);
                if (it == snap_by_id.end()) continue;
                const sim::AntSnapshot& s = *it->second;
                if (!is_ant_idle_for_followup(s, sim.has_pending_path(task.ant_id))) continue;
                const sim::TileCoord cur{s.tile_x, s.tile_y};
                if (pending_set.count(tile_key(cur)) == 0u) continue;

                static constexpr int32_t kStepOffsets[][2] = {
                    {-1, 0}, {1, 0}, {0, -1}, {0, 1},
                    {-1, -1}, {1, -1}, {-1, 1}, {1, 1},
                    {-2, 0}, {2, 0}, {0, -2}, {0, 2},
                    {-2, -1}, {-2, 1}, {2, -1}, {2, 1},
                    {-1, -2}, {1, -2}, {-1, 2}, {1, 2},
                    {-2, -2}, {2, -2}, {-2, 2}, {2, 2}
                };
                bool stepped = false;
                for (const auto& off : kStepOffsets) {
                    const sim::TileCoord nb{cur.x + off[0], cur.y + off[1]};
                    if (!is_safe_step_tile(nb)) continue;
                    sim::Command move_cmd;
                    move_cmd.type = sim::CommandType::GroupMove;
                    move_cmd.issuer = job.issuer;
                    move_cmd.tile_x = static_cast<int16_t>(nb.x);
                    move_cmd.tile_y = static_cast<int16_t>(nb.y);
                    move_cmd.ants.push_back(task.ant_id);
                    const sim::CommandResult mres = submit_fn(move_cmd);
                    if (mres.accepted() || mres.needing_order > 0u) {
                        reserved_step.insert(tile_key(nb));
                        task.step_aside_cooldown_tick = now_tick + kLatencyGraceTicks + 4u;
                        job.last_progress_tick = now_tick;
                        ++total_sent;
                        any_dispatched = true;
                        stepped = true;
                    }
                    break;
                }
                if (!stepped) {
                    task.step_aside_cooldown_tick = now_tick + kLatencyGraceTicks;
                }
            }
        }

        // 4. Expire stalled jobs whose remaining tiles stay permanently blocked.
        if (!any_dispatched && !job.pending_tiles.empty() &&
            now_tick >= job.last_progress_tick + kStallTimeoutTicks) {
            job.pending_tiles.clear();
        }
    }

    prune_empty_jobs();
    return total_sent;
}

}  // namespace ants::app
