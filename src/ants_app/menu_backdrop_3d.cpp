#include "ants_app/menu_backdrop_3d.hpp"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <random>

#include "ants_ai/bot.hpp"
#include "ants_app/render3d/start_backdrop_mood.hpp"

namespace ants::app::ui_3d {

namespace {

// Direct isolated sink routing demo bot orders strictly into MenuBackdrop3D's private demo sim.
class DemoBotSink final : public sim::CommandSink {
public:
    explicit DemoBotSink(sim::SimulationEngine& sim) : sim_(sim) {}
    sim::CommandResult submit(const sim::Command& command) override {
        return sim_.apply_command(command);
    }

private:
    sim::SimulationEngine& sim_;
};

uint8_t compute_valid_roster(const assets::LevelData& level) noexcept {
    uint8_t mask = 0u;
    for (const auto& sp : level.anthill_spawns) {
        if (sp.team_id < 4u &&
            static_cast<uint32_t>(sp.x) < level.width() &&
            static_cast<uint32_t>(sp.y) < level.height()) {
            mask = static_cast<uint8_t>(mask | (1u << sp.team_id));
        }
    }
    return mask != 0u ? mask : uint8_t{0x0Fu};
}

float pick_random_diurnal_phase() noexcept {
    static std::atomic<uint64_t> s_entropy_seq{1u};
    const uint64_t seq = s_entropy_seq.fetch_add(1u, std::memory_order_relaxed);
    const uint64_t t_steady = static_cast<uint64_t>(
        std::chrono::steady_clock::now().time_since_epoch().count());
    const uint64_t t_sys = static_cast<uint64_t>(
        std::chrono::system_clock::now().time_since_epoch().count());
    uint64_t rd_mix = 0u;
    try {
        std::random_device rd;
        rd_mix = (static_cast<uint64_t>(rd()) << 32) ^ static_cast<uint64_t>(rd());
    } catch (...) {
        rd_mix = 0x9E3779B97F4A7C15ull;
    }
    // SplitMix64 avalanche over hardware entropy + clocks + call sequence -> uniform [0, 1)
    uint64_t z = rd_mix ^ t_steady ^ (t_sys * 0xBF58476D1CE4E5B9ull) ^ (seq * 0x9E3779B97F4A7C15ull);
    z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ull;
    z = (z ^ (z >> 27)) * 0x94D049BB133111EBull;
    z = z ^ (z >> 31);
    constexpr double kInv24 = 1.0 / 16777216.0;
    return render3d::wrap_start_backdrop_phase(static_cast<float>(static_cast<double>(z >> 40) * kInv24));
}

}  // namespace

MenuBackdrop3D::MenuBackdrop3D() = default;

MenuBackdrop3D::~MenuBackdrop3D() {
    stop_bots();
}

void MenuBackdrop3D::stop_bots() noexcept {
    bots_.reset();
    bot_sinks_.clear();
}

void MenuBackdrop3D::compute_anchor_from_level() noexcept {
    const float w = static_cast<float>(std::max<uint32_t>(1u, level_.width()));
    const float h = static_cast<float>(std::max<uint32_t>(1u, level_.height()));
    double sum_x = 0.0;
    double sum_z = 0.0;
    uint32_t count = 0u;
    for (const auto& sp : level_.anthill_spawns) {
        if (sp.team_id < 4u &&
            static_cast<uint32_t>(sp.x) < level_.width() &&
            static_cast<uint32_t>(sp.y) < level_.height()) {
            sum_x += static_cast<double>(sp.x) + 1.5;
            sum_z += static_cast<double>(sp.y) + 1.5;
            ++count;
        }
    }
    if (count > 0u) {
        anchor_tx_ = static_cast<float>(sum_x / static_cast<double>(count));
        anchor_tz_ = static_cast<float>(sum_z / static_cast<double>(count));
        double spread_sum = 0.0;
        for (const auto& sp : level_.anthill_spawns) {
            if (sp.team_id < 4u) {
                const double dx = (static_cast<double>(sp.x) + 1.5) - static_cast<double>(anchor_tx_);
                const double dz = (static_cast<double>(sp.y) + 1.5) - static_cast<double>(anchor_tz_);
                spread_sum += std::sqrt(dx * dx + dz * dz);
            }
        }
        colony_spread_ = static_cast<float>(spread_sum / static_cast<double>(count));
    } else {
        anchor_tx_ = w * 0.5f;
        anchor_tz_ = h * 0.5f;
        colony_spread_ = std::min(w, h) * 0.18f;
    }
    anchor_tx_ = std::clamp(anchor_tx_, w * 0.2f, w * 0.8f);
    anchor_tz_ = std::clamp(anchor_tz_, h * 0.2f, h * 0.8f);
}

void MenuBackdrop3D::reset_demo_match(uint32_t prewarm_ticks) {
    stop_bots();
    if (!level_loaded_) return;

    sim_.set_fog_of_war_enabled(false);
    sim_.set_game_mode(sim::GameMode::HighestScore);
    sim_.set_viewing_player_id(0u);
    sim_.init(level_, seed_, roster_mask_);
    if (mode_ == Mode::StartMenu) sim_.generate_procedural_elevation();
    tick_accumulator_ = 0.0f;

    if (!bots_allowed_) return;

    bots_ = std::make_unique<ai::BotController>(sim_, seed_);
    bots_->set_start_hold(0u);
    for (uint8_t seat = 0u; seat < 4u; ++seat) {
        if (((roster_mask_ >> seat) & 1u) == 0u) continue;
        bot_sinks_.push_back(std::make_unique<DemoBotSink>(sim_));
        ai::BotSpec spec{seat, "standard", ai::Level::Hard};
        std::string ignored_err;
        bots_->add(spec, *bot_sinks_.back(), ignored_err);
    }

    for (uint32_t t = 0u; t < prewarm_ticks; ++t) {
        sim_.tick();
        if (bots_) bots_->on_tick(sim_);
        if (sim_.is_match_over()) break;
    }
}

bool MenuBackdrop3D::load_level_internal(const std::string& map_path, Mode mode, uint32_t seed) {
    if (map_path.empty()) return false;
    attempted_map_path_ = map_path;

    assets::LevelData next_level;
    assets::LevelValidation verdict;
    if (!next_level.load_from_file(map_path, &verdict, assets::LevelLimits::for_play_extended())) {
        return false;
    }
    const uint8_t roster = compute_valid_roster(next_level);
    verdict = next_level.validate(roster, assets::LevelLimits::for_play_extended());
    if (!verdict.playable) {
        return false;
    }

    stop_bots();
    level_ = (roster != 0x0Fu) ? next_level.for_roster(roster) : std::move(next_level);
    roster_mask_ = roster;
    seed_ = seed;
    loaded_map_path_ = map_path;
    level_loaded_ = true;
    level_bound_ = false;
    bots_allowed_ = (level_.width() <= kMaxBotMapDim && level_.height() <= kMaxBotMapDim);
    compute_anchor_from_level();

    const uint32_t prewarm = bots_allowed_
        ? ((mode == Mode::StartMenu) ? kStartMenuPrewarmTicks : kMapSelectPrewarmTicks)
        : 0u;
    reset_demo_match(prewarm);
    return true;
}

bool MenuBackdrop3D::activate(const std::string& map_path, Mode mode, uint32_t seed) {
    const bool was_active = active_;
    const Mode prev_mode = mode_;
    mode_ = mode;
    active_ = true;
    if (!was_active) {
        mode_blend_ = (mode == Mode::MapSelect) ? 1.0f : 0.0f;
        level_bound_ = false;  // Re-bind demo level into Renderer on fresh activation
    }
    if (mode == Mode::StartMenu && !diurnal_phase_override_ &&
        (!was_active || prev_mode != Mode::StartMenu || !diurnal_phase_initialized_)) {
        diurnal_phase_ = pick_random_diurnal_phase();
        diurnal_phase_initialized_ = true;
    }

    if (level_loaded_ && !map_path.empty() && map_path == loaded_map_path_) {
        if ((prev_mode != mode && (prev_mode == Mode::StartMenu || mode == Mode::StartMenu)) ||
            (bots_allowed_ && sim_.current_tick() < 20u)) {
            reset_demo_match((mode == Mode::StartMenu) ? kStartMenuPrewarmTicks : kMapSelectPrewarmTicks);
        }
        return true;
    }
    if (load_level_internal(map_path, mode, seed)) {
        return true;
    }
    return level_loaded_;
}

bool MenuBackdrop3D::select_map(const std::string& map_path, Mode mode) {
    const bool was_start = mode_ == Mode::StartMenu;
    mode_ = mode;
    active_ = true;
    if (level_loaded_ && was_start != (mode == Mode::StartMenu) &&
        (map_path.empty() || map_path == loaded_map_path_)) {
        reset_demo_match(was_start ? kMapSelectPrewarmTicks : kStartMenuPrewarmTicks);
    }
    if (map_path.empty()) return level_loaded_;
    if (level_loaded_ && map_path == loaded_map_path_) {
        return true;
    }
    if (map_path == attempted_map_path_) {
        return level_loaded_;
    }
    return load_level_internal(map_path, mode, seed_);
}

void MenuBackdrop3D::deactivate(Renderer* renderer, const assets::LevelData* restore_level) {
    active_ = false;
    const bool was_bound = level_bound_;
    level_bound_ = false;
    if (renderer != nullptr) {
        renderer->clear_flyover_camera();
        if (was_bound && restore_level != nullptr && restore_level->width() > 0u && restore_level->height() > 0u) {
            renderer->set_level(*restore_level);
        }
    }
}

void MenuBackdrop3D::set_diurnal_phase(float phase, bool lock) noexcept {
    diurnal_phase_ = render3d::wrap_start_backdrop_phase(phase);
    diurnal_phase_initialized_ = true;
    diurnal_phase_override_ = true;
    diurnal_phase_locked_ = lock;
}

void MenuBackdrop3D::update(float dt_seconds) {
    if (!active_ || !level_loaded_) return;
    const float dt = std::clamp(dt_seconds, 0.0f, 0.10f);
    drift_sec_ += dt;
    if (mode_ == Mode::StartMenu && !diurnal_phase_locked_) {
        diurnal_phase_ = render3d::wrap_start_backdrop_phase(diurnal_phase_ + dt / kDiurnalCycleSeconds);
    }

    const float target_blend = (mode_ == Mode::MapSelect) ? 1.0f : 0.0f;
    const float blend_step = dt * 3.2f;
    if (mode_blend_ < target_blend) mode_blend_ = std::min(target_blend, mode_blend_ + blend_step);
    else if (mode_blend_ > target_blend) mode_blend_ = std::max(target_blend, mode_blend_ - blend_step);

    if (!bots_allowed_) return;

    tick_accumulator_ += dt;
    int ticks_this_frame = 0;
    while (tick_accumulator_ >= 0.050f && ticks_this_frame < 2) {
        tick_accumulator_ -= 0.050f;
        sim_.tick();
        if (bots_) bots_->on_tick(sim_);
        ++ticks_this_frame;
        if (sim_.is_match_over() || sim_.current_tick() >= kAutoResetTicks) {
            ++seed_;
            reset_demo_match(kStartMenuPrewarmTicks);
            break;
        }
    }
    if (tick_accumulator_ >= 0.050f) {
        tick_accumulator_ = 0.049f;
    }
}

render3d::FlyoverCamera3D MenuBackdrop3D::current_flyover_camera() const noexcept {
    render3d::FlyoverCamera3D cam{};
    if (!level_loaded_) return cam;

    const float map_w = static_cast<float>(std::max<uint32_t>(1u, level_.width()));
    const float map_h = static_cast<float>(std::max<uint32_t>(1u, level_.height()));
    const float min_dim = std::min(map_w, map_h);
    const float margin_x = std::min(anchor_tx_, map_w - anchor_tx_);
    const float margin_z = std::min(anchor_tz_, map_h - anchor_tz_);
    const float max_safe_r = std::max(4.5f, std::min(margin_x, margin_z) * 0.46f);

    // Scenic low-altitude orbit inside the lush interior of the map:
    // StartMenu uses a heroic low-horizon angle (~10-12 deg pitch) looking northwest toward the golden sun
    // so the physical Rayleigh/Mie sky, sun aureole, drifting clouds, and distant rolling meadow crown the
    // live 4-colony crossroads; MapSelect eases up to a steeper tactical overview behind the lobby cards.
    const float start_menu_weight = 1.0f - mode_blend_;
    const float base_r = std::clamp(std::max(colony_spread_ * 1.15f, 11.4f), 6.5f, std::min(14.6f, max_safe_r));
    const float radius = std::clamp(base_r + 1.15f * std::cos(drift_sec_ * 0.16f), 4.5f, max_safe_r);

    // Start from southeast (~0.72 rad) looking northwest across the central crossroads toward the golden sun!
    const float angle = 0.72f + drift_sec_ * 0.065f;
    const float raw_eye_x = anchor_tx_ + radius * std::cos(angle);
    const float raw_eye_z = anchor_tz_ + radius * std::sin(angle);
    const float edge_pad = std::min(5.0f, min_dim * 0.15f);
    const float eye_x = std::clamp(raw_eye_x, edge_pad, map_w - edge_pad);
    const float eye_z = std::clamp(raw_eye_z, edge_pad, map_h - edge_pad);

    // Gentle altitude breathing (~4.9-5.3 tiles on StartMenu so horizon + sun + clouds frame the top ~28%,
    // easing up to ~8.8 tiles behind MapSelect).
    const float start_alt = std::clamp(radius * 0.39f, 4.75f, 5.35f);
    const float select_alt = std::clamp(radius * 0.68f, 6.6f, 9.2f);
    const float base_alt = start_alt * start_menu_weight + select_alt * mode_blend_;
    const float eye_y = base_alt + 0.35f * std::sin(drift_sec_ * 0.22f);

    // Subtle organic figure-8 drift on the focal look-target around the central crossroads.
    const float drift_amp = std::min(2.2f, min_dim * 0.045f);
    float tgt_x = anchor_tx_ + drift_amp * std::sin(drift_sec_ * 0.13f);
    float tgt_z = anchor_tz_ + (drift_amp * 0.72f) * std::sin(drift_sec_ * 0.26f);

    // Hero Start Menu framing bias: shift look target left in camera-right space so the 4-colony action
    // sits prominently in the open right ~65% beside the left logo + dark-glass menu buttons!
    if (start_menu_weight > 0.001f) {
        const float fx = tgt_x - eye_x;
        const float fz = tgt_z - eye_z;
        const float flen = std::sqrt(fx * fx + fz * fz);
        if (flen > 1e-4f) {
            // Horizontal camera right vector = normalize(cross(fwd, (0,1,0))) = (-fz, 0, fx) / flen
            const float rx = -fz / flen;
            const float rz = fx / flen;
            const float shift = std::clamp(radius * 0.24f, 1.8f, 3.2f) * start_menu_weight;
            tgt_x -= rx * shift;
            tgt_z -= rz * shift;
        }
    }

    cam.active = true;
    cam.eye[0] = eye_x;
    cam.eye[1] = eye_y;
    cam.eye[2] = eye_z;
    cam.target[0] = std::clamp(tgt_x, edge_pad, map_w - edge_pad);
    cam.target[1] = 2.55f * start_menu_weight + 0.25f * mode_blend_;
    cam.target[2] = std::clamp(tgt_z, edge_pad, map_h - edge_pad);
    cam.fov_y_deg = 48.0f * start_menu_weight + 45.0f * mode_blend_;
    cam.near_plane = 0.25f;
    cam.far_plane = 180.0f;

    // Warm sunlit sky + golden-hour aerial mist so distant map borders melt smoothly with zero black void.
    cam.sky_top[0] = 0.40f;
    cam.sky_top[1] = 0.64f;
    cam.sky_top[2] = 0.88f;
    cam.fog_color[0] = 0.78f;
    cam.fog_color[1] = 0.83f;
    cam.fog_color[2] = 0.78f;
    cam.fog_start = std::clamp(min_dim * 0.34f, 12.0f, 22.0f);
    cam.fog_end = std::clamp(min_dim * 0.82f, 26.0f, 52.0f);
    cam.edge_fade_tiles = std::clamp(min_dim * 0.09f, 2.8f, 5.5f);

    // Enhanced diurnal sky, 3-layer clouds, sun, and distant city skyline activate STRICTLY on StartMenu.
    // OnlineLobbies and MapSelect keep start_backdrop.enabled == false (100% unchanged baseline rendering).
    if (mode_ == Mode::StartMenu) {
        cam.start_backdrop.enabled = true;
        cam.start_backdrop.diurnal_phase = diurnal_phase_;
        cam.start_backdrop.cloud_time_sec = drift_sec_;
    }
    return cam;
}

bool MenuBackdrop3D::render(Renderer& renderer, int32_t canvas_w, int32_t canvas_h) {
    if (!active_ || !level_loaded_ || !renderer.is_view_3d_active() || canvas_w <= 0 || canvas_h <= 0) {
        return false;
    }

    const ScreenLayout full = ScreenLayout::full_bleed_size(canvas_w, canvas_h);
    if (renderer.layout().width != full.width ||
        renderer.layout().height != full.height ||
        !renderer.layout().full_bleed) {
        renderer.set_layout(full);
    }

    if (!level_bound_) {
        renderer.set_level(level_);
        level_bound_ = true;
    }

    const health::Setting saved_health = renderer.health_marks();
    renderer.set_health_marks(health::Setting{health::When::Off, health::Style::Bar}, 1.0, false);
    renderer.set_health_changes(nullptr, 0);

    render3d::FlyoverCamera3D fly = current_flyover_camera();
    if (fly.start_backdrop.enabled && renderer.hyperrealism_preview()) {
        // Keep the colony below the horizon and the nearest meadow in clear focus.
        fly.target[1] -= 0.65f;
        fly.fog_start += 4.0f;
        fly.fog_end += 6.0f;
        fly.edge_fade_tiles = 0.55f;
    }
    renderer.set_flyover_camera(fly);
    renderer.render_world(sim_.get_world_state(), sim_.grid(), -1, {}, false, false, -1, -1, -1, tick_accumulator_);
    renderer.clear_flyover_camera();
    renderer.set_health_marks(saved_health, 1.0, false);
    return true;
}

}  // namespace ants::app::ui_3d
