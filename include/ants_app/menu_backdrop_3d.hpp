#pragma once

// Presentation-only live real-time 3D game world backdrop for the 3D Start Menu and Map Selection screens.
//
// Design & isolation invariants:
//   - Owns an isolated LevelData, SimulationEngine, and up to 4 standard ai::BotController bots (Fog OFF,
//     completely silent: NEVER plays audio and NEVER touches real match sim_, hud_, net_, or current_level_).
//   - Drives Renderer::render_world() using our real Renderer3D + real .glb models with an optional
//     perspective FlyoverCamera3D soaring smoothly above the active battlefield (immediately cleared after
//     each backdrop render so gameplay ALWAYS stays locked on 53-degree orthographic Camera3D).
//   - StartMenu mode frames the central 4-colony crossroads prominently in the open right ~65% beside the
//     left-side logo + dark-glass button stack, pre-warmed so live ants are marching and skirmishing from frame 1.
//   - MapSelect mode glides behind the translucent dark-glass 3-column Match Setup cards and switches live
//     when the player selects another map (<= 128x128 runs live bots; > 128x128 Extended maps render cleanly
//     without heavy bot initialization so browsing all 540 maps stays 60 FPS).

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "ants_ai/bot_controller.hpp"
#include "ants_app/render3d/camera_3d.hpp"
#include "ants_app/renderer.hpp"
#include "ants_assets/lvl_parser.hpp"
#include "ants_sim/sim_engine.hpp"

namespace ants::app::ui_3d {

class MenuBackdrop3D {
public:
    enum class Mode : uint8_t {
        StartMenu = 0,
        MapSelect = 1,
        OnlineLobbies = 2
    };

    MenuBackdrop3D();
    ~MenuBackdrop3D();

    MenuBackdrop3D(const MenuBackdrop3D&) = delete;
    MenuBackdrop3D& operator=(const MenuBackdrop3D&) = delete;

    /// Activates the live 3D menu backdrop on `map_path`. If already loaded on the same path, reuses the
    /// live running battle seamlessly without hitching and smoothly eases camera framing to `mode`.
    bool activate(const std::string& map_path, Mode mode, uint32_t seed = kDefaultSeed);

    /// Switches the backdrop to preview `map_path` (e.g. clicking another map in MapSelect3D).
    /// Maps <= 128x128 run live bots; Extended maps > 128x128 render smoothly without heavy bots.
    bool select_map(const std::string& map_path, Mode mode);

    /// Updates camera framing mode (StartMenu vs MapSelect) without restarting the live simulation.
    void set_mode(Mode mode) noexcept { mode_ = mode; }
    Mode mode() const noexcept { return mode_; }

    /// Stops/pauses the menu backdrop (e.g. when launching a real match). If `renderer` had the demo level
    /// bound and `restore_level` is provided, restores `renderer->set_level(*restore_level)` and clears flyover.
    void deactivate(Renderer* renderer = nullptr, const assets::LevelData* restore_level = nullptr);

    /// Advances smooth drone orbit/altitude motion and (when bots are enabled) steps isolated demo_sim_ at 20 Hz.
    void update(float dt_seconds);

    /// Renders the full-bleed real 3D perspective fly-over world via Renderer::render_world().
    /// Returns true if a live 3D frame was rendered; returns false safely in 2D/headless/unit-test runs.
    bool render(Renderer& renderer, int32_t canvas_w, int32_t canvas_h);

    /// Evaluates the current perspective FlyoverCamera3D (pure math; also useful for unit testing).
    render3d::FlyoverCamera3D current_flyover_camera() const noexcept;

    bool is_active() const noexcept { return active_ && level_loaded_; }
    bool is_level_loaded() const noexcept { return level_loaded_; }
    bool bots_running() const noexcept { return bots_ != nullptr; }
    const std::string& loaded_map_path() const noexcept { return loaded_map_path_; }
    uint64_t current_tick() const noexcept { return sim_.current_tick(); }
    const sim::WorldState& world_state() const noexcept { return sim_.get_world_state(); }
    float drift_time_sec() const noexcept { return drift_sec_; }

    /// Sets the cyclic Start Menu diurnal sky/lighting phase in [0, 1) and suppresses launch randomization.
    /// When `lock` is true (default), freezes timelapse progression for deterministic screenshots;
    /// when `lock` is false, starts the continuous timelapse from `phase`.
    void set_diurnal_phase(float phase, bool lock = true) noexcept;
    void clear_diurnal_phase_lock() noexcept {
        diurnal_phase_locked_ = false;
        diurnal_phase_override_ = false;
    }
    float diurnal_phase() const noexcept { return diurnal_phase_; }
    bool diurnal_phase_locked() const noexcept { return diurnal_phase_locked_; }

    static constexpr uint32_t kDefaultSeed = 4242u;
    static constexpr uint32_t kStartMenuPrewarmTicks = 150u;
    static constexpr uint32_t kMapSelectPrewarmTicks = 36u;
    static constexpr uint32_t kMaxBotMapDim = 128u;
    static constexpr uint64_t kAutoResetTicks = 12000u;
    static constexpr float kDiurnalCycleSeconds = 135.0f;

private:
    bool load_level_internal(const std::string& map_path, Mode mode, uint32_t seed);
    void compute_anchor_from_level() noexcept;
    void reset_demo_match(uint32_t prewarm_ticks);
    void stop_bots() noexcept;

    assets::LevelData level_{};
    sim::SimulationEngine sim_{};
    std::unique_ptr<ai::BotController> bots_;
    std::vector<std::unique_ptr<sim::CommandSink>> bot_sinks_;

    std::string loaded_map_path_;
    std::string attempted_map_path_;
    Mode mode_{Mode::StartMenu};
    float mode_blend_{0.0f};      // 0 = StartMenu right-shifted hero framing, 1 = MapSelect centered overview
    uint32_t seed_{kDefaultSeed};
    uint8_t roster_mask_{0x0Fu};
    bool active_{false};
    bool level_loaded_{false};
    bool level_bound_{false};
    bool bots_allowed_{false};
    float tick_accumulator_{0.0f};
    float drift_sec_{0.0f};
    float diurnal_phase_{0.0f};
    bool diurnal_phase_initialized_{false};
    bool diurnal_phase_override_{false};
    bool diurnal_phase_locked_{false};
    float anchor_tx_{30.0f};
    float anchor_tz_{30.0f};
    float colony_spread_{11.0f};
};

}  // namespace ants::app::ui_3d
