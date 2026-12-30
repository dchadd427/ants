#pragma once

// Client-side tile-painting preview and cooperative multi-wave special-order queue for multi-selected
// Fire Ants, Swimmers and Bombers (Issue #79).
//
// Translates painted paths, Shift-dragged rectangular areas, and Ctrl+Right-Click queued patterns into
// standard per-ant sim::CommandType::GroupSpecial commands submitted through the normal CommandSink,
// preserving 100% network lockstep and replay compatibility without wire or simulation rule changes.

#include <cstddef>
#include <cstdint>
#include <functional>
#include <unordered_map>
#include <vector>

#include "ants_sim/command.hpp"
#include "ants_sim/group_special.hpp"
#include "ants_sim/sim_engine.hpp"

namespace ants::app {

/// Tracks an in-progress Right-Click drag paint stroke or Shift+Right-Click rectangular area fill.
class GroupSpecialPaintState {
public:
    static constexpr int32_t kDragSlopPx = 4;

    void reset() noexcept {
        armed_ = false;
        edit_ = Edit::Replace;
        active_ = false;
        ant_type_ = sim::AntType::Worker;
        shape_ = sim::PaintShape::Path;
        anchor_tile_ = sim::TileCoord{0, 0};
        last_tile_ = sim::TileCoord{0, 0};
        press_x_ = 0;
        press_y_ = 0;
        path_tiles_.clear();
        preview_tiles_.clear();
    }

    enum class Edit { Replace, Add, Erase };
    Edit edit() const noexcept { return edit_; }

    void begin_candidate(sim::AntType ant_type,
                         sim::TileCoord anchor_tile,
                         int32_t press_x,
                         int32_t press_y,
                         bool shift, Edit edit = Edit::Replace) {
        reset();
        if (!sim::supports_group_special_paint(ant_type)) return;
        armed_ = true;
        edit_ = edit;
        ant_type_ = ant_type;
        shape_ = shift ? sim::PaintShape::FilledRect : sim::PaintShape::Path;
        anchor_tile_ = anchor_tile;
        last_tile_ = anchor_tile;
        press_x_ = press_x;
        press_y_ = press_y;
        path_tiles_.push_back(anchor_tile);
        preview_tiles_.push_back(anchor_tile);
    }

    /// Updates paint state on mouse motion. Returns true once drag-paint mode is active.
    bool update_motion(int32_t screen_x,
                       int32_t screen_y,
                       sim::TileCoord current_tile,
                       bool shift);

    bool armed() const noexcept { return armed_; }
    bool active() const noexcept { return active_; }
    sim::AntType ant_type() const noexcept { return ant_type_; }
    sim::PaintShape shape() const noexcept { return shape_; }
    sim::TileCoord anchor_tile() const noexcept { return anchor_tile_; }
    const std::vector<sim::TileCoord>& preview_tiles() const noexcept { return preview_tiles_; }

private:
    Edit edit_{Edit::Replace};
    bool armed_{false};
    bool active_{false};
    sim::AntType ant_type_{sim::AntType::Worker};
    sim::PaintShape shape_{sim::PaintShape::Path};
    sim::TileCoord anchor_tile_{0, 0};
    sim::TileCoord last_tile_{0, 0};
    int32_t press_x_{0};
    int32_t press_y_{0};
    std::vector<sim::TileCoord> path_tiles_;
    std::vector<sim::TileCoord> preview_tiles_;
};

/// Result of submitting a painted path/area or queued multi-click special pattern.
struct GroupSpecialDispatchResult {
    sim::GroupSpecialKind kind{sim::GroupSpecialKind::None};
    size_t commands_sent{0};
    size_t queued_tiles{0};
    uint32_t ack_ant{0};
    std::vector<sim::TileCoord> dispatched_tiles;
};

/// Coordinates multi-wave cooperative Fire Ant, Swimmer and Bomber special tile placement via standard GroupSpecial commands.
class GroupSpecialQueue {
public:
    using SubmitFn = std::function<sim::CommandResult(const sim::Command&)>;

    static constexpr size_t kMaxJobs = 8u;
    static constexpr uint64_t kLatencyGraceTicks = 6u;       // 300 ms grace for network command turn delivery
    static constexpr uint64_t kStallTimeoutTicks = 160u;     // 8 s max wait on transiently blocked tiles
    static constexpr uint8_t kMaxTileRetries = 2u;

    struct ActiveAntTask {
        uint32_t ant_id{0};
        sim::TileCoord tile{0, 0};
        bool dispatched{false};
        bool observed_working{false};
        uint64_t assigned_tick{0};
        uint64_t step_aside_cooldown_tick{0};
        bool resume_after_harvest{false};
        uint16_t last_hp{0};
    };

    struct SpecialJob {
        uint8_t issuer{0};
        sim::GroupSpecialKind kind{sim::GroupSpecialKind::None};
        std::vector<ActiveAntTask> squad;
        std::vector<sim::TileCoord> pending_tiles;
        sim::BombFieldBounds bomb_field;
        std::unordered_map<uint64_t, uint8_t> tile_retries;
        uint64_t last_progress_tick{0};
    };

    void clear() noexcept { jobs_.clear(); }
    bool empty() const noexcept { return jobs_.empty(); }
    size_t job_count() const noexcept { return jobs_.size(); }

    /// Redirect an available ant immediately, or prioritize the tile for the next wave.
    bool promote_pending(uint8_t issuer, sim::TileCoord tile, const sim::SimulationEngine& sim,
                         const SubmitFn& submit_fn);

    bool planned(uint8_t issuer, const std::vector<uint32_t>& squad, sim::TileCoord tile) const;
    void erase_tiles(uint8_t issuer, const std::vector<uint32_t>& squad,
                     const std::vector<sim::TileCoord>& tiles, const sim::SimulationEngine& sim,
                     const SubmitFn& submit_fn);

    /// Removes `ant_ids` from any active cooperative jobs (e.g. when manually re-ordered or stopped).
    void release_ants(const std::vector<uint32_t>& ant_ids);

    /// Replace the plan, or add missing tiles to the matching squad's plan.
    GroupSpecialDispatchResult submit_tiles(const sim::SimulationEngine& sim,
                                            uint8_t issuer,
                                            const std::vector<uint32_t>& selected_ant_ids,
                                            const std::vector<sim::TileCoord>& candidate_tiles,
                                            bool append,
                                            const SubmitFn& submit_fn,
                                            sim::GroupSpecialKind forced_kind = sim::GroupSpecialKind::None);

    /// Advances all active cooperative jobs by one tick, dispatching queued tiles as ants become idle.
    /// Returns the number of follow-up commands submitted.
    size_t tick(const sim::SimulationEngine& sim, const SubmitFn& submit_fn);

    /// Read-only view of active jobs for HUD tile overlay rendering and test inspection.
    const std::vector<SpecialJob>& jobs() const noexcept { return jobs_; }

    static bool is_casting(const sim::AntSnapshot& ant) noexcept;
    bool tile_available(const sim::SimulationEngine& sim, const SpecialJob& job, sim::TileCoord tile) const;

    /// Total number of pending (not yet dispatched) + in-flight tiles across active jobs.
    size_t pending_tile_count() const noexcept;

private:
    static uint64_t tile_key(sim::TileCoord t) noexcept {
        return (static_cast<uint64_t>(static_cast<uint32_t>(t.x)) << 32) |
               static_cast<uint64_t>(static_cast<uint32_t>(t.y));
    }

    bool tile_claimed_by_any_job(sim::TileCoord tile, const SpecialJob* ignore_job = nullptr) const noexcept;
    bool squad_matches(const SpecialJob& job, uint8_t issuer,
                       const std::vector<uint32_t>& selected_ant_ids) const noexcept;
    void prune_empty_jobs() noexcept;
    size_t dispatch_free_ants(SpecialJob& job,
                              const sim::SimulationEngine& sim,
                              const SubmitFn& submit_fn,
                              bool allow_interrupt,
                              std::vector<sim::TileCoord>* dispatched_tiles_out,
                              uint32_t* first_ack_out);

    std::vector<SpecialJob> jobs_;
};

}  // namespace ants::app
