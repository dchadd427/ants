#pragma once

// Smooth animated UI transitions and presentation-only 3D camera fly-in (pure C++17, zero SDL/GL headers).
//
// Presentation-only invariants:
//   - Zero impact on ants_sim, NetGame, lockstep hashes, or command streams.
//   - ScreenTransition: ~280 ms cubic ease-out cross-fade + subtle panel slide for Start Menu <-> Map Selection
//     and sub-panel switches.
//   - OpeningFlyIn: ~1.1 s smooth zoom-in camera fly-in from wide overview (~0.52x) down onto the player's
//     home anthill (target zoom, e.g. 1.0x) at interactive 3D match start while floating 3D HUD panels slide
//     gently into screen edges. Immediately interruptible (snaps cleanly to live control) on any click, wheel,
//     drag, or key press; completely bypassed in --headless and 2D/parity tests.
//   - ScorecardVignette: subtle gentle zoom-out + dark vignette fade behind the post-match scorecard in 3D.

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>

#include "ants_app/screen_layout.hpp"
#include "ants_app/view_zoom.hpp"

namespace ants::app::ui_3d {

inline constexpr float kPanelTransitionMs = 280.0f;
inline constexpr float kPanelSlidePx = 18.0f;
inline constexpr float kOpeningFlyInMs = 1100.0f;
inline constexpr float kOpeningFlyInStartZoom = 0.65f;
inline constexpr float kScorecardVignetteMs = 450.0f;
inline constexpr float kScorecardZoomOutFactor = 0.88f;

/// Cubic ease-out curve in [0, 1].
inline float ease_out_cubic(float t) noexcept {
    const float u = std::clamp(t, 0.0f, 1.0f);
    const float inv = 1.0f - u;
    return 1.0f - inv * inv * inv;
}

/// Cubic ease-in-out curve in [0, 1].
inline float ease_in_out_cubic(float t) noexcept {
    const float u = std::clamp(t, 0.0f, 1.0f);
    if (u < 0.5f) return 4.0f * u * u * u;
    const float inv = -2.0f * u + 2.0f;
    return 1.0f - (inv * inv * inv) * 0.5f;
}

/// Aspect-fill (cover crop) source rectangle matching destination aspect ratio with zero stretching.
inline void compute_cover_crop(int32_t img_w, int32_t img_h,
                               int32_t dst_w, int32_t dst_h,
                               int32_t& out_sx, int32_t& out_sy,
                               int32_t& out_sw, int32_t& out_sh) noexcept {
    if (img_w <= 0 || img_h <= 0 || dst_w <= 0 || dst_h <= 0) {
        out_sx = out_sy = out_sw = out_sh = 0;
        return;
    }
    const double img_aspect = static_cast<double>(img_w) / static_cast<double>(img_h);
    const double dst_aspect = static_cast<double>(dst_w) / static_cast<double>(dst_h);
    if (img_aspect > dst_aspect) {
        // Source is wider than destination: crop horizontally around center.
        out_sh = img_h;
        out_sw = std::clamp(static_cast<int32_t>(std::lround(static_cast<double>(img_h) * dst_aspect)), 1, img_w);
        out_sx = (img_w - out_sw) / 2;
        out_sy = 0;
    } else {
        // Source is taller than destination: crop vertically around center.
        out_sw = img_w;
        out_sh = std::clamp(static_cast<int32_t>(std::lround(static_cast<double>(img_w) / dst_aspect)), 1, img_h);
        out_sx = 0;
        out_sy = (img_h - out_sh) / 2;
    }
}

/// Smooth ~280 ms cubic ease-out cross-fade + panel slide between screens and sub-panels.
class ScreenTransition {
public:
    void trigger(float slide_direction = 1.0f,
                 float duration_ms = kPanelTransitionMs,
                 float slide_px = kPanelSlidePx) noexcept {
        direction_ = slide_direction;
        duration_ms_ = std::max(1.0f, duration_ms);
        slide_px_ = slide_px;
        elapsed_ms_ = 0.0f;
        active_ = true;
    }

    void snap_complete() noexcept {
        elapsed_ms_ = duration_ms_;
        active_ = false;
    }

    void update(float dt_seconds) noexcept {
        if (!active_) return;
        const float dt_ms = std::clamp(dt_seconds, 0.0f, 0.25f) * 1000.0f;
        elapsed_ms_ += dt_ms;
        if (elapsed_ms_ >= duration_ms_) {
            elapsed_ms_ = duration_ms_;
            active_ = false;
        }
    }

    bool active() const noexcept { return active_; }
    float raw_progress() const noexcept {
        if (!active_ || duration_ms_ <= 0.0f) return 1.0f;
        return std::clamp(elapsed_ms_ / duration_ms_, 0.0f, 1.0f);
    }
    float eased() const noexcept { return ease_out_cubic(raw_progress()); }

    int32_t alpha_u8() const noexcept {
        if (!active_) return 255;
        return std::clamp(static_cast<int32_t>(std::lround(255.0f * eased())), 0, 255);
    }

    int32_t slide_offset_px() const noexcept {
        if (!active_) return 0;
        return static_cast<int32_t>(std::lround(direction_ * slide_px_ * (1.0f - eased())));
    }

private:
    float duration_ms_{kPanelTransitionMs};
    float elapsed_ms_{kPanelTransitionMs};
    float direction_{1.0f};
    float slide_px_{kPanelSlidePx};
    bool active_{false};
};

/// Presentation-only ~1.1 s smooth zoom-in fly-in onto the player's home anthill at interactive 3D match start.
class OpeningFlyIn {
public:
    void reset() noexcept {
        active_ = false;
        interrupted_ = false;
        elapsed_ms_ = duration_ms_;
    }

    /// Starts the opening fly-in (or snaps directly when `bypass` is true, e.g. --headless / 2D / parity).
    void begin(float target_zoom,
               double target_origin_x,
               double target_origin_y,
               double focus_world_x,
               double focus_world_y,
               const LayoutRect& view,
               uint32_t map_w_tiles,
               uint32_t map_h_tiles,
               int32_t max_world_extent,
               bool centre_small_maps,
               bool bypass = false,
               float duration_ms = kOpeningFlyInMs) noexcept {
        interrupted_ = false;
        duration_ms_ = std::max(1.0f, duration_ms);
        target_zoom_ = target_zoom;
        target_origin_x_ = target_origin_x;
        target_origin_y_ = target_origin_y;
        focus_world_x_ = focus_world_x;
        focus_world_y_ = focus_world_y;
        view_ = view;
        map_w_px_ = static_cast<int64_t>(map_w_tiles) * 32;
        map_h_px_ = static_cast<int64_t>(map_h_tiles) * 32;
        centre_small_ = centre_small_maps;

        zoom::Fit fit{};
        fit.view_w = view.w;
        fit.view_h = view.h;
        fit.map_w = map_w_px_;
        fit.map_h = map_h_px_;
        fit.max_world = max_world_extent;
        fit.whole_map_3d = true;

        const float min_allowed = std::max(zoom::kSmallest, zoom::floor_zoom(fit));
        start_zoom_ = std::clamp(target_zoom_ * kOpeningFlyInStartZoom, min_allowed, target_zoom_);

        if (bypass || view.w <= 0 || view.h <= 0 || map_w_px_ <= 0 || map_h_px_ <= 0 ||
            target_zoom_ <= start_zoom_ + 0.01f) {
            active_ = false;
            elapsed_ms_ = duration_ms_;
            return;
        }

        elapsed_ms_ = 0.0f;
        active_ = true;
    }

    bool active() const noexcept { return active_; }
    bool was_interrupted() const noexcept { return interrupted_; }
    float target_zoom() const noexcept { return target_zoom_; }
    float start_zoom() const noexcept { return start_zoom_; }
    double target_origin_x() const noexcept { return target_origin_x_; }
    double target_origin_y() const noexcept { return target_origin_y_; }

    float raw_progress() const noexcept {
        if (!active_ || duration_ms_ <= 0.0f) return 1.0f;
        return std::clamp(elapsed_ms_ / duration_ms_, 0.0f, 1.0f);
    }

    float camera_eased() const noexcept { return ease_out_cubic(raw_progress()); }

    /// Floating 3D HUD panel slide-in progress (0 = tucked off edges, 1 = fully landed at final corner anchors).
    float hud_slide_progress() const noexcept {
        if (!active_) return 1.0f;
        const float raw = raw_progress();
        const float delayed = std::clamp((raw - 0.12f) / 0.88f, 0.0f, 1.0f);
        return ease_out_cubic(delayed);
    }

    /// Evaluates current camera origin and zoom without advancing time.
    void evaluate(double& out_origin_x, double& out_origin_y, float& out_zoom) const noexcept {
        if (!active_) {
            out_origin_x = target_origin_x_;
            out_origin_y = target_origin_y_;
            out_zoom = target_zoom_;
            return;
        }
        const float e = camera_eased();
        // Perceptually uniform log-space zoom interpolation.
        const double ratio = static_cast<double>(target_zoom_) / static_cast<double>(start_zoom_);
        const float z = static_cast<float>(static_cast<double>(start_zoom_) * std::pow(ratio, static_cast<double>(e)));
        out_zoom = std::clamp(z, start_zoom_, target_zoom_);

        // Center smoothly around the home anthill at the wide start and converge onto exact target_origin_.
        const double vis_w = zoom::visible_exact(view_.w, out_zoom);
        const double vis_h = zoom::visible_exact(view_.h, out_zoom);
        double wide_ox = focus_world_x_ - vis_w * 0.5;
        double wide_oy = focus_world_y_ - vis_h * 0.5;
        wide_ox = zoom::clamp_origin(wide_ox, out_zoom, view_.w, map_w_px_, centre_small_);
        wide_oy = zoom::clamp_origin(wide_oy, out_zoom, view_.h, map_h_px_, centre_small_);

        const double ox = wide_ox + (target_origin_x_ - wide_ox) * static_cast<double>(e);
        const double oy = wide_oy + (target_origin_y_ - wide_oy) * static_cast<double>(e);
        out_origin_x = zoom::clamp_origin(ox, out_zoom, view_.w, map_w_px_, centre_small_);
        out_origin_y = zoom::clamp_origin(oy, out_zoom, view_.h, map_h_px_, centre_small_);
    }

    /// Advances the fly-in clock by dt_seconds and outputs the interpolated camera state.
    bool update(float dt_seconds, double& out_origin_x, double& out_origin_y, float& out_zoom) noexcept {
        if (!active_) return false;
        elapsed_ms_ += std::clamp(dt_seconds, 0.0f, 0.25f) * 1000.0f;
        if (elapsed_ms_ >= duration_ms_) {
            elapsed_ms_ = duration_ms_;
            active_ = false;
            out_origin_x = target_origin_x_;
            out_origin_y = target_origin_y_;
            out_zoom = target_zoom_;
            return true;
        }
        evaluate(out_origin_x, out_origin_y, out_zoom);
        return true;
    }

    /// Immediately cancels the fly-in on any user input and snaps cleanly to live target camera.
    bool interrupt(double& out_origin_x, double& out_origin_y, float& out_zoom) noexcept {
        if (!active_) return false;
        active_ = false;
        interrupted_ = true;
        elapsed_ms_ = duration_ms_;
        out_origin_x = target_origin_x_;
        out_origin_y = target_origin_y_;
        out_zoom = target_zoom_;
        return true;
    }

private:
    float duration_ms_{kOpeningFlyInMs};
    float elapsed_ms_{kOpeningFlyInMs};
    float start_zoom_{kOpeningFlyInStartZoom};
    float target_zoom_{zoom::kNormal};
    double target_origin_x_{0.0};
    double target_origin_y_{0.0};
    double focus_world_x_{0.0};
    double focus_world_y_{0.0};
    LayoutRect view_{};
    int64_t map_w_px_{0};
    int64_t map_h_px_{0};
    bool centre_small_{true};
    bool active_{false};
    bool interrupted_{false};
};

/// Gentle post-match 3D backdrop zoom-out + dark vignette behind the scorecard.
class ScorecardVignette {
public:
    void reset() noexcept {
        active_ = false;
        elapsed_ms_ = 0.0f;
    }

    void begin(float base_zoom, float floor_zoom, bool bypass = false) noexcept {
        base_zoom_ = base_zoom;
        target_zoom_ = std::max(floor_zoom, base_zoom * kScorecardZoomOutFactor);
        elapsed_ms_ = bypass ? kScorecardVignetteMs : 0.0f;
        active_ = true;
    }

    void update(float dt_seconds) noexcept {
        if (!active_) return;
        elapsed_ms_ = std::min(kScorecardVignetteMs, elapsed_ms_ + std::clamp(dt_seconds, 0.0f, 0.25f) * 1000.0f);
    }

    bool active() const noexcept { return active_; }
    float eased() const noexcept { return active_ ? ease_out_cubic(elapsed_ms_ / kScorecardVignetteMs) : 0.0f; }

    float current_zoom() const noexcept {
        const float e = eased();
        return base_zoom_ + (target_zoom_ - base_zoom_) * e;
    }

    uint8_t vignette_alpha() const noexcept {
        return static_cast<uint8_t>(std::clamp(static_cast<int32_t>(std::lround(176.0f * eased())), 0, 255));
    }

private:
    float base_zoom_{zoom::kNormal};
    float target_zoom_{zoom::kNormal};
    float elapsed_ms_{0.0f};
    bool active_{false};
};

/// Kind of live procedural Start Menu logo or button-burst particle.
enum class LogoParticleKind : uint8_t {
    SoftPebble = 0,   // Alpha-blended rounded organic loam pebble
    GlowOrb = 1,      // Additive sunlit firefly / pollen orb
    SparkleStar = 2,  // Additive 4-point diamond star glint
    EmberHalo = 3,    // Additive concentrated burst spark / ember
};

/// Color theme for Start Menu button hover & click particle bursts.
enum class BurstTheme : uint8_t {
    Emerald = 0,      // Single Player / Online Lobbies (#70F4A8 emerald-mint + #FFE28A sunlit gold)
    Gold = 1,         // Rejoin / Host Online / Join with Code / Options (#F5C45E amber-gold + #FFF0B8 cream)
    Terracotta = 2,   // Quit (#F27D5C warm terracotta + #FFB278 apricot ember)
};

/// Single live ambient particle anchored in normalized Start Menu logo-rect coordinates.
struct LogoParticle {
    LogoParticleKind kind{LogoParticleKind::SoftPebble};
    float u{0.0f};
    float v{0.0f};
    float vx{0.0f};
    float vy{0.0f};
    float gravity{0.0f};
    float drag{0.0f};
    float wobble_amp{0.0f};
    float wobble_freq{0.0f};
    float twinkle_freq{0.0f};
    float phase{0.0f};
    float age{0.0f};
    float lifetime{1.5f};
    float radius{2.2f};
    float aspect{1.0f};
    uint8_t r{158};
    uint8_t g{110};
    uint8_t b{66};
    uint8_t peak_alpha{200};
};

/// Single transient screen-space spark, orb, glint, or rounded pebble emitted from a sculpted Start Menu button.
struct BurstParticle {
    bool active{false};
    LogoParticleKind kind{LogoParticleKind::SoftPebble};
    BurstTheme theme{BurstTheme::Gold};
    float x{0.0f};
    float y{0.0f};
    float vx{0.0f};
    float vy{0.0f};
    float gravity{155.0f};
    float drag{1.2f};
    float wobble_amp{0.0f};
    float wobble_freq{0.0f};
    float phase{0.0f};
    float age{0.0f};
    float lifetime{0.58f};
    float radius{2.2f};
    float aspect{1.0f};
    uint8_t r{158};
    uint8_t g{110};
    uint8_t b{66};
    uint8_t peak_alpha{215};
};

using BurstCrumb = BurstParticle;

/// Evaluated sub-pixel screen-space soft particle ready for IRenderer::draw_soft_particle.
struct LogoParticleDraw {
    float cx{0.0f};
    float cy{0.0f};
    float rx{0.0f};
    float ry{0.0f};
    uint8_t r{0};
    uint8_t g{0};
    uint8_t b{0};
    uint8_t a{0};
    LogoParticleKind kind{LogoParticleKind::SoftPebble};
    bool additive{false};
};

/// Deterministic, presentation-only Start Menu logo & button particle emitter (firefly orbs, 4-pt sparkles, organic pebbles).
class LogoDirtParticles {
public:
    static constexpr uint32_t kDefaultSeed = 0xA475D127u;
    static constexpr size_t kSoftPebbleCount = 14u;   // Rounded organic earthy loam pebbles flaking off bottom rim & 'n' burrow
    static constexpr size_t kGlowOrbCount = 22u;      // Additive warm gold / cream / emerald firefly & pollen orbs
    static constexpr size_t kSparkleStarCount = 12u;  // Additive 4-point diamond star glints with sharp sin^4 twinkle
    static constexpr size_t kParticleCount = kSoftPebbleCount + kGlowOrbCount + kSparkleStarCount;
    static constexpr size_t kMaxBurstParticles = 48u;
    static constexpr float kPrewarmSeconds = 3.5f;

    LogoDirtParticles() noexcept { reset(true); }

    /// Resets the deterministic emitter and optionally pre-warms by ~3.5 s so particles are mid-flight on frame 1.
    void reset(bool prewarm = true, uint32_t seed = kDefaultSeed) noexcept {
        rng_state_ = (seed != 0u) ? seed : kDefaultSeed;
        burst_rng_state_ = rng_state_ ^ 0x5B31C92Du;
        if (burst_rng_state_ == 0u) burst_rng_state_ = 0x5B31C92Du;
        elapsed_sec_ = 0.0f;
        respawn_count_ = 0u;
        burst_emit_count_ = 0u;
        for (BurstParticle& c : bursts_) c.active = false;
        for (size_t i = 0; i < kParticleCount; ++i) {
            spawn_particle(i, prewarm);
        }
        if (prewarm) {
            constexpr int32_t kSteps = 105;
            constexpr float kStepDt = kPrewarmSeconds / static_cast<float>(kSteps);
            for (int32_t s = 0; s < kSteps; ++s) {
                update(kStepDt);
            }
        }
    }

    /// Emits a themed burst of additive sparks/orbs/sparkles and rounded loam pebbles around a Start Menu button plaque.
    void emit_burst(const LayoutRect& anchor, size_t count = 8u, bool stronger = false,
                    BurstTheme theme = BurstTheme::Gold) noexcept {
        if (anchor.w <= 0 || anchor.h <= 0 || count == 0u) return;
        const size_t n = std::min(count, kMaxBurstParticles);
        const float vel_scale = stronger ? 1.28f : 1.0f;
        const float ax = static_cast<float>(anchor.x);
        const float ay = static_cast<float>(anchor.y);
        const float aw = static_cast<float>(anchor.w);
        const float ah = static_cast<float>(anchor.h);
        const float corner_span = std::min(28.0f, std::max(8.0f, aw * 0.22f));

        for (size_t k = 0; k < n; ++k) {
            // Prefer an inactive slot; otherwise recycle the oldest active burst particle.
            size_t slot = 0u;
            float oldest_ratio = -1.0f;
            for (size_t i = 0; i < kMaxBurstParticles; ++i) {
                if (!bursts_[i].active) {
                    slot = i;
                    break;
                }
                const float ratio = (bursts_[i].lifetime > 0.0f) ? (bursts_[i].age / bursts_[i].lifetime) : 1.0f;
                if (ratio > oldest_ratio) {
                    oldest_ratio = ratio;
                    slot = i;
                }
            }

            BurstParticle& c = bursts_[slot];
            c.active = true;
            c.theme = theme;
            c.age = 0.0f;

            // Deterministic balanced composition: ~35% EmberHalo, ~30% SoftPebble, ~20% GlowOrb, ~15% SparkleStar.
            const size_t pat = k % 10u;
            if (pat == 1u || pat == 5u || pat == 8u) {
                c.kind = LogoParticleKind::SoftPebble;
            } else if (pat == 3u || pat == 9u) {
                c.kind = LogoParticleKind::SparkleStar;
            } else if (pat == 2u || pat == 6u) {
                c.kind = LogoParticleKind::GlowOrb;
            } else {
                c.kind = LogoParticleKind::EmberHalo;
            }

            if (c.kind == LogoParticleKind::SoftPebble) {
                c.lifetime = burst_rand_range(0.42f, 0.70f);
                c.gravity = burst_rand_range(130.0f, 185.0f);
                c.drag = burst_rand_range(0.85f, 1.45f);
                c.wobble_amp = 0.0f;
                c.wobble_freq = 0.0f;
                c.phase = 0.0f;
                if ((k & 1u) == 0u) {
                    c.x = ax + burst_rand_range(-2.0f, corner_span);
                    c.y = ay + burst_rand_range(ah * 0.48f, ah + 1.5f);
                    c.vx = burst_rand_range(-38.0f, -6.0f) * vel_scale;
                    c.vy = burst_rand_range(-28.0f, -2.0f) * vel_scale;
                } else {
                    c.x = ax + burst_rand_range(corner_span * 0.7f, std::max(corner_span, aw - 4.0f));
                    c.y = ay + ah + burst_rand_range(-4.0f, 1.5f);
                    c.vx = burst_rand_range(-18.0f, 28.0f) * vel_scale;
                    c.vy = burst_rand_range(-10.0f, 14.0f) * vel_scale;
                }
                c.radius = burst_rand_range(1.6f, 2.7f);
                c.aspect = burst_rand_range(0.84f, 1.16f);
                pick_pebble_color(next_burst_u32(), c.r, c.g, c.b);
                c.peak_alpha = static_cast<uint8_t>(178u + (next_burst_u32() % 48u));
            } else {
                // Spawn additive sparks, orbs, and 4-pt diamond glints around the plaque corners & rims.
                const uint32_t edge_pick = static_cast<uint32_t>((k + (next_burst_u32() & 3u)) & 3u);
                if (edge_pick == 0u) {
                    // Left & top-left corner bloom.
                    c.x = ax + burst_rand_range(-5.0f, corner_span * 0.85f);
                    c.y = ay + burst_rand_range(-4.0f, ah * 0.52f);
                    c.vx = burst_rand_range(-36.0f, 8.0f) * vel_scale;
                    c.vy = burst_rand_range(-34.0f, -8.0f) * vel_scale;
                } else if (edge_pick == 1u) {
                    // Bottom-left corner bloom.
                    c.x = ax + burst_rand_range(-4.0f, corner_span);
                    c.y = ay + burst_rand_range(ah * 0.55f, ah + 4.0f);
                    c.vx = burst_rand_range(-34.0f, 10.0f) * vel_scale;
                    c.vy = burst_rand_range(-16.0f, 14.0f) * vel_scale;
                } else if (edge_pick == 2u) {
                    // Right & top-right corner bloom.
                    c.x = ax + aw + burst_rand_range(-corner_span * 0.85f, 5.0f);
                    c.y = ay + burst_rand_range(-4.0f, ah * 0.55f);
                    c.vx = burst_rand_range(-8.0f, 38.0f) * vel_scale;
                    c.vy = burst_rand_range(-32.0f, -6.0f) * vel_scale;
                } else {
                    // Bottom-right & top edge shimmer.
                    c.x = ax + burst_rand_range(aw * 0.25f, aw + 4.0f);
                    c.y = ay + ((k & 1u) == 0u ? burst_rand_range(-3.0f, 5.0f)
                                               : burst_rand_range(ah - 5.0f, ah + 4.0f));
                    c.vx = burst_rand_range(-14.0f, 34.0f) * vel_scale;
                    c.vy = burst_rand_range(-28.0f, 10.0f) * vel_scale;
                }

                c.phase = burst_rand_range(0.0f, 6.2831853f);
                c.aspect = 1.0f;
                if (c.kind == LogoParticleKind::EmberHalo) {
                    c.lifetime = burst_rand_range(0.42f, 0.72f);
                    c.gravity = burst_rand_range(-38.0f, -14.0f);
                    c.drag = burst_rand_range(2.2f, 3.5f);
                    c.wobble_amp = burst_rand_range(0.6f, 1.5f);
                    c.wobble_freq = burst_rand_range(4.0f, 6.5f);
                    c.radius = burst_rand_range(2.8f, 5.2f) * (stronger ? 1.12f : 1.0f);
                    c.peak_alpha = static_cast<uint8_t>(192u + (next_burst_u32() % 54u));
                } else if (c.kind == LogoParticleKind::GlowOrb) {
                    c.lifetime = burst_rand_range(0.52f, 0.82f);
                    c.gravity = burst_rand_range(-46.0f, -22.0f);
                    c.drag = burst_rand_range(1.6f, 2.7f);
                    c.wobble_amp = burst_rand_range(1.0f, 2.2f);
                    c.wobble_freq = burst_rand_range(3.0f, 5.2f);
                    c.radius = burst_rand_range(3.6f, 6.6f) * (stronger ? 1.10f : 1.0f);
                    c.peak_alpha = static_cast<uint8_t>(155u + (next_burst_u32() % 58u));
                } else {
                    c.lifetime = burst_rand_range(0.46f, 0.78f);
                    c.gravity = burst_rand_range(-30.0f, -10.0f);
                    c.drag = burst_rand_range(2.0f, 3.2f);
                    c.wobble_amp = burst_rand_range(0.5f, 1.2f);
                    c.wobble_freq = burst_rand_range(3.5f, 5.5f);
                    c.radius = burst_rand_range(4.6f, 8.2f) * (stronger ? 1.14f : 1.0f);
                    c.peak_alpha = static_cast<uint8_t>(205u + (next_burst_u32() % 46u));
                }
                pick_burst_theme_color(theme, next_burst_u32(), c.r, c.g, c.b);
            }
            ++burst_emit_count_;
        }
    }

    /// Advances all particles deterministically by dt_seconds and respawns expired or out-of-bounds particles.
    void update(float dt_seconds) noexcept {
        const float dt = std::clamp(dt_seconds, 0.0f, 0.25f);
        if (dt <= 0.0f) return;
        elapsed_sec_ += dt;
        for (size_t i = 0; i < kParticleCount; ++i) {
            LogoParticle& p = particles_[i];
            p.age += dt;
            if (p.drag > 0.0f) {
                const float damp_x = std::max(0.0f, 1.0f - p.drag * dt);
                const float damp_y = std::max(0.0f, 1.0f - p.drag * 0.35f * dt);
                p.vx *= damp_x;
                p.vy *= damp_y;
            }
            p.u += p.vx * dt;
            p.vy += p.gravity * dt;
            p.v += p.vy * dt;

            const bool expired = (p.age >= p.lifetime);
            const bool out_of_bounds = (p.kind == LogoParticleKind::SoftPebble)
                ? (p.v > 1.26f || p.u < -0.10f || p.u > 1.12f)
                : (p.v < -0.34f || p.v > 1.26f || p.u < -0.14f || p.u > 1.16f);
            if (expired || out_of_bounds) {
                spawn_particle(i, false);
                ++respawn_count_;
            }
        }
        for (BurstParticle& c : bursts_) {
            if (!c.active) continue;
            c.age += dt;
            if (c.age >= c.lifetime) {
                c.active = false;
                continue;
            }
            if (c.drag > 0.0f) {
                const float damp = std::max(0.0f, 1.0f - c.drag * dt);
                c.vx *= damp;
                if (c.kind != LogoParticleKind::SoftPebble) {
                    c.vy *= damp;
                }
            }
            c.x += c.vx * dt;
            c.vy += c.gravity * dt;
            c.y += c.vy * dt;
        }
    }

    size_t count() const noexcept { return kParticleCount; }
    const std::array<LogoParticle, kParticleCount>& particles() const noexcept { return particles_; }
    const std::array<BurstParticle, kMaxBurstParticles>& burst_crumbs() const noexcept { return bursts_; }
    size_t active_burst_count() const noexcept {
        size_t n = 0u;
        for (const BurstParticle& c : bursts_) {
            if (c.active) ++n;
        }
        return n;
    }
    uint64_t burst_emit_count() const noexcept { return burst_emit_count_; }
    uint64_t respawn_count() const noexcept { return respawn_count_; }
    float elapsed_seconds() const noexcept { return elapsed_sec_; }

    /// Computes instantaneous lifecycle alpha (smooth fade envelopes + breathing luminance / sharp sin^4 sparkle twinkle).
    uint8_t compute_alpha(const LogoParticle& p) const noexcept {
        if (p.lifetime <= 0.0f || p.age <= 0.0f || p.age >= p.lifetime) return 0u;
        const float t = std::clamp(p.age / p.lifetime, 0.0f, 1.0f);
        float env = 1.0f;
        if (p.kind == LogoParticleKind::SoftPebble) {
            if (t < 0.12f) {
                env = t / 0.12f;
            } else if (t > 0.62f) {
                const float rem = (1.0f - t) / 0.38f;
                env = rem * rem;
            }
        } else if (p.kind == LogoParticleKind::SparkleStar) {
            if (t < 0.18f) {
                const float r = t / 0.18f;
                env = r * (2.0f - r);
            } else if (t > 0.70f) {
                const float rem = (1.0f - t) / 0.30f;
                env = rem * rem;
            }
            const float s = std::sin(p.age * p.twinkle_freq + p.phase);
            const float s2 = s * s;
            const float twinkle = 0.22f + 0.78f * (s2 * s2);
            env *= twinkle;
        } else {
            if (t < 0.22f) {
                const float r = t / 0.22f;
                env = r * (2.0f - r);
            } else if (t > 0.66f) {
                const float rem = (1.0f - t) / 0.34f;
                env = rem * rem;
            }
            const float shimmer = 0.72f + 0.28f * std::sin(p.age * p.twinkle_freq + p.phase);
            env *= shimmer;
        }
        const int32_t raw = static_cast<int32_t>(std::lround(static_cast<float>(p.peak_alpha) * env));
        return static_cast<uint8_t>(std::clamp(raw, 0, 255));
    }

    /// Evaluates sub-pixel screen-space soft particle anchored to logo_rect, smoothly dissolving before max_bottom_y.
    bool evaluate_particle(const LogoParticle& p, const LayoutRect& logo_rect,
                           int32_t max_bottom_y, LogoParticleDraw& out) const noexcept {
        if (logo_rect.w <= 0 || logo_rect.h <= 0) return false;
        uint8_t alpha = compute_alpha(p);
        if (alpha == 0u) return false;

        float du = 0.0f;
        float dv = 0.0f;
        if (p.kind == LogoParticleKind::SoftPebble) {
            if (p.wobble_amp > 0.0f) {
                du = std::sin(p.age * p.wobble_freq + p.phase) * p.wobble_amp;
            }
        } else {
            // Dual-harmonic curl drift for smooth, organic firefly and sparkle flight.
            const float w1 = p.age * p.wobble_freq + p.phase;
            const float w2 = p.age * (p.wobble_freq * 0.57f) + p.phase * 1.73f;
            du = std::sin(w1) * p.wobble_amp + std::cos(w2) * (p.wobble_amp * 0.45f);
            dv = std::cos(w1 * 0.82f) * (p.wobble_amp * 0.52f) + std::sin(w2 * 0.65f) * (p.wobble_amp * 0.28f);
        }

        const float cx = static_cast<float>(logo_rect.x) + (p.u + du) * static_cast<float>(logo_rect.w);
        const float cy = static_cast<float>(logo_rect.y) + (p.v + dv) * static_cast<float>(logo_rect.h);

        float rx = p.radius;
        float ry = p.radius;
        if (p.kind == LogoParticleKind::GlowOrb) {
            const float breathe = 0.86f + 0.16f * std::sin(p.age * p.twinkle_freq + p.phase);
            rx = p.radius * breathe;
            ry = p.radius * breathe;
        } else if (p.kind == LogoParticleKind::SparkleStar) {
            const float s = std::sin(p.age * p.twinkle_freq + p.phase);
            const float breathe = 0.68f + 0.36f * (s * s);
            rx = p.radius * breathe;
            ry = p.radius * breathe;
        } else {
            const float t = (p.lifetime > 0.0f) ? std::clamp(p.age / p.lifetime, 0.0f, 1.0f) : 1.0f;
            const float shrink = (t > 0.84f) ? (1.0f - 0.30f * ((t - 0.84f) / 0.16f)) : 1.0f;
            rx = p.radius * p.aspect * shrink;
            ry = (p.radius / p.aspect) * shrink;
        }

        if (cy - ry < 1.0f) return false;

        if (max_bottom_y > 0) {
            const float limit = static_cast<float>(max_bottom_y);
            const float bottom = cy + ry;
            if (bottom > limit) return false;
            const float fade_zone = (p.kind == LogoParticleKind::SoftPebble) ? 14.0f : 10.0f;
            const float clearance = limit - bottom;
            if (clearance < fade_zone) {
                const float fade = std::clamp(clearance / fade_zone, 0.0f, 1.0f);
                alpha = static_cast<uint8_t>(std::clamp(
                    static_cast<int32_t>(std::lround(static_cast<float>(alpha) * fade)), 0, 255));
                if (alpha == 0u) return false;
            }
        }

        const bool additive = (p.kind != LogoParticleKind::SoftPebble);
        out = LogoParticleDraw{cx, cy, rx, ry, p.r, p.g, p.b, alpha, p.kind, additive};
        return true;
    }

    /// Computes instantaneous lifecycle alpha for a transient button burst particle.
    uint8_t compute_burst_alpha(const BurstParticle& c) const noexcept {
        if (!c.active || c.lifetime <= 0.0f || c.age < 0.0f || c.age >= c.lifetime) return 0u;
        const float t = std::clamp(c.age / c.lifetime, 0.0f, 1.0f);
        float env = 1.0f;
        if (t < 0.08f) {
            env = 0.62f + 0.38f * (t / 0.08f);
        } else if (t > 0.28f) {
            const float rem = (1.0f - t) / 0.72f;
            env = rem * rem;
        }
        if (c.kind == LogoParticleKind::SparkleStar) {
            const float s = std::sin(c.age * 7.5f + c.phase);
            env *= (0.40f + 0.60f * s * s);
        }
        const int32_t raw = static_cast<int32_t>(std::lround(static_cast<float>(c.peak_alpha) * env));
        return static_cast<uint8_t>(std::clamp(raw, 0, 255));
    }

    /// Evaluates sub-pixel screen-space draw parameters for a transient button burst particle.
    bool evaluate_burst_particle(const BurstParticle& c, LogoParticleDraw& out) const noexcept {
        const uint8_t alpha = compute_burst_alpha(c);
        if (alpha == 0u) return false;

        float dx = 0.0f;
        float dy = 0.0f;
        if (c.wobble_amp > 0.0f) {
            dx = std::sin(c.age * c.wobble_freq + c.phase) * c.wobble_amp;
            dy = std::cos(c.age * (c.wobble_freq * 0.78f) + c.phase) * (c.wobble_amp * 0.55f);
        }

        const float t = (c.lifetime > 0.0f) ? std::clamp(c.age / c.lifetime, 0.0f, 1.0f) : 1.0f;
        float scale = 1.0f;
        if (c.kind == LogoParticleKind::SparkleStar) {
            const float s = std::sin(c.age * 7.5f + c.phase);
            scale = (0.72f + 0.34f * (s * s)) * (1.0f - 0.30f * t);
        } else if (c.kind == LogoParticleKind::SoftPebble) {
            scale = 1.0f - 0.22f * t;
        } else {
            scale = (0.85f + 0.28f * std::sin(t * 3.1415926f)) * (1.0f - 0.24f * t);
        }

        const float rx = c.radius * c.aspect * scale;
        const float ry = (c.radius / c.aspect) * scale;
        const bool additive = (c.kind != LogoParticleKind::SoftPebble);
        out = LogoParticleDraw{c.x + dx, c.y + dy, rx, ry, c.r, c.g, c.b, alpha, c.kind, additive};
        return true;
    }

private:
    uint32_t next_u32() noexcept {
        uint32_t x = rng_state_;
        x ^= x << 13u;
        x ^= x >> 17u;
        x ^= x << 5u;
        rng_state_ = x;
        return x;
    }

    uint32_t next_burst_u32() noexcept {
        uint32_t x = burst_rng_state_;
        x ^= x << 13u;
        x ^= x >> 17u;
        x ^= x << 5u;
        burst_rng_state_ = x;
        return x;
    }

    float rand_unit() noexcept {
        return static_cast<float>(next_u32() >> 8u) * (1.0f / 16777216.0f);
    }

    float rand_range(float lo, float hi) noexcept {
        return lo + (hi - lo) * rand_unit();
    }

    float burst_rand_range(float lo, float hi) noexcept {
        const float u = static_cast<float>(next_burst_u32() >> 8u) * (1.0f / 16777216.0f);
        return lo + (hi - lo) * u;
    }

    static void pick_pebble_color(uint32_t roll, uint8_t& r, uint8_t& g, uint8_t& b) noexcept {
        // Warm sculpted loam/clay/tan palette matching the rounded pebbles in assets/ui_3d/ants_logo.png.
        const uint32_t p = roll % 20u;
        if (p < 7u) {
            r = 158u; g = 110u; b = 66u;   // Warm dry clay (#9E6E42)
        } else if (p < 14u) {
            r = 198u; g = 157u; b = 104u;  // Sandy sunlit tan (#C69D68)
        } else if (p < 17u) {
            r = 110u; g = 75u; b = 45u;    // Rich burrow umber (#6E4B2D)
        } else {
            r = 132u; g = 88u; b = 52u;    // Toasted loam (#845834)
        }
    }

    static void pick_burst_theme_color(BurstTheme theme, uint32_t roll,
                                       uint8_t& r, uint8_t& g, uint8_t& b) noexcept {
        const uint32_t p = roll % 20u;
        if (theme == BurstTheme::Emerald) {
            if (p < 10u) {
                r = 112u; g = 244u; b = 168u;  // Emerald-mint (#70F4A8)
            } else if (p < 16u) {
                r = 255u; g = 226u; b = 138u;  // Sunlit gold (#FFE28A)
            } else {
                r = 184u; g = 255u; b = 212u;  // Pale mint highlight (#B8FFD4)
            }
        } else if (theme == BurstTheme::Terracotta) {
            if (p < 10u) {
                r = 242u; g = 125u; b = 92u;   // Warm terracotta ember (#F27D5C)
            } else if (p < 16u) {
                r = 255u; g = 178u; b = 120u;  // Apricot spark (#FFB278)
            } else {
                r = 255u; g = 218u; b = 176u;  // Hot ember core (#FFDAB0)
            }
        } else {
            if (p < 10u) {
                r = 245u; g = 196u; b = 94u;   // Warm amber-gold (#F5C45E)
            } else if (p < 16u) {
                r = 255u; g = 240u; b = 184u;  // Sunlit cream (#FFF0B8)
            } else {
                r = 255u; g = 216u; b = 120u;  // Bright honey gold (#FFD878)
            }
        }
    }

    void spawn_particle(size_t idx, bool stagger_age) noexcept {
        LogoParticle& p = particles_[idx];

        if (idx < kSoftPebbleCount) {
            p.kind = LogoParticleKind::SoftPebble;
            const bool from_n_cutout = (idx < 6u);
            if (from_n_cutout) {
                // Shed rounded soil pebbles from the lower rim of the carved 'n' burrow.
                p.u = rand_range(0.26f, 0.48f);
                p.v = rand_range(0.74f, 0.94f);
            } else {
                // Flake organic loam specks off the dusty bottom edges across "a n t s !".
                p.u = rand_range(0.04f, 0.96f);
                p.v = rand_range(0.82f, 0.97f);
            }
            p.vx = rand_range(-0.016f, 0.042f);
            p.vy = rand_range(0.048f, 0.115f);
            p.gravity = rand_range(0.14f, 0.22f);
            p.drag = rand_range(0.45f, 0.85f);
            p.wobble_amp = rand_range(0.002f, 0.006f);
            p.wobble_freq = rand_range(2.2f, 4.0f);
            p.twinkle_freq = 0.0f;
            p.phase = rand_range(0.0f, 6.2831853f);
            p.lifetime = rand_range(1.15f, 1.90f);
            p.radius = rand_range(1.6f, 3.0f);
            p.aspect = rand_range(0.84f, 1.16f);
            pick_pebble_color(next_u32(), p.r, p.g, p.b);
            p.peak_alpha = static_cast<uint8_t>(178u + (next_u32() % 50u));
        } else if (idx < kSoftPebbleCount + kGlowOrbCount) {
            p.kind = LogoParticleKind::GlowOrb;
            const size_t orb_idx = idx - kSoftPebbleCount;
            if (orb_idx < 8u) {
                // Sunlit firefly / pollen orbs drifting along & above the upper letter bevels.
                p.u = rand_range(0.02f, 0.98f);
                p.v = rand_range(-0.14f, 0.28f);
            } else if (orb_idx < 16u) {
                // Rising softly out of the carved 'n' burrow & lower dark scrim pocket.
                p.u = rand_range(0.04f, 0.96f);
                p.v = rand_range(0.62f, 1.05f);
            } else {
                // Drifting around the left 'a' shoulder, mid-letters, and tilted '!'.
                p.u = rand_range(-0.04f, 1.06f);
                p.v = rand_range(0.15f, 0.85f);
            }
            p.vx = rand_range(-0.012f, 0.036f);
            p.vy = rand_range(-0.068f, -0.022f);
            p.gravity = 0.0f;
            p.drag = 0.0f;
            p.wobble_amp = rand_range(0.016f, 0.034f);
            p.wobble_freq = rand_range(1.2f, 2.4f);
            p.twinkle_freq = rand_range(1.5f, 2.8f);
            p.phase = rand_range(0.0f, 6.2831853f);
            p.lifetime = rand_range(2.80f, 4.80f);
            p.radius = rand_range(4.0f, 7.2f);
            p.aspect = 1.0f;

            // Warm sunlight gold (#FFE28A), honey amber (#F5B84E), sunlit cream (#FFF4CC), emerald firefly (#6EF2A4).
            const uint32_t col_pick = next_u32() % 20u;
            if (col_pick < 8u) {
                p.r = 255u; p.g = 226u; p.b = 138u;  // #FFE28A
            } else if (col_pick < 12u) {
                p.r = 245u; p.g = 184u; p.b = 78u;   // #F5B84E
            } else if (col_pick < 15u) {
                p.r = 255u; p.g = 244u; p.b = 204u;  // #FFF4CC
            } else {
                p.r = 110u; p.g = 242u; p.b = 164u;  // #6EF2A4
            }
            p.peak_alpha = static_cast<uint8_t>(168u + (next_u32() % 72u));  // 168..239 lush velvety bloom
        } else {
            p.kind = LogoParticleKind::SparkleStar;
            const size_t star_idx = idx - (kSoftPebbleCount + kGlowOrbCount);
            if (star_idx < 5u) {
                // Shimmering near the sun-kissed upper letter bevels and crown of '!'.
                p.u = rand_range(0.04f, 0.96f);
                p.v = rand_range(-0.12f, 0.24f);
            } else if (star_idx < 9u) {
                // Twinkling along the lower rim, carved 'n' ant cutout, and gap above Single Player.
                p.u = rand_range(0.08f, 0.98f);
                p.v = rand_range(0.68f, 1.04f);
            } else {
                // Catching light off the tilted '!' right flank and left 'a' edge.
                p.u = rand_range(-0.04f, 1.06f);
                p.v = rand_range(0.18f, 0.82f);
            }
            p.vx = rand_range(-0.008f, 0.024f);
            p.vy = rand_range(-0.042f, -0.010f);
            p.gravity = 0.0f;
            p.drag = 0.0f;
            p.wobble_amp = rand_range(0.010f, 0.022f);
            p.wobble_freq = rand_range(1.0f, 2.0f);
            p.twinkle_freq = rand_range(1.9f, 3.4f);
            p.phase = rand_range(0.0f, 6.2831853f);
            p.lifetime = rand_range(2.40f, 4.20f);
            p.radius = rand_range(5.8f, 8.8f);
            p.aspect = 1.0f;

            // Champagne-white (#FFF9E0), warm gold (#FFD878), pale mint (#B8FFD4).
            const uint32_t col_pick = next_u32() % 20u;
            if (col_pick < 9u) {
                p.r = 255u; p.g = 249u; p.b = 224u;  // #FFF9E0
            } else if (col_pick < 15u) {
                p.r = 255u; p.g = 216u; p.b = 120u;  // #FFD878
            } else {
                p.r = 184u; p.g = 255u; p.b = 212u;  // #B8FFD4
            }
            p.peak_alpha = static_cast<uint8_t>(205u + (next_u32() % 48u));  // 205..252 crisp star glint
        }

        p.age = stagger_age ? rand_range(0.0f, p.lifetime * 0.85f) : 0.0f;
    }

    std::array<LogoParticle, kParticleCount> particles_{};
    std::array<BurstParticle, kMaxBurstParticles> bursts_{};
    uint32_t rng_state_{kDefaultSeed};
    uint32_t burst_rng_state_{kDefaultSeed ^ 0x5B31C92Du};
    float elapsed_sec_{0.0f};
    uint64_t respawn_count_{0u};
    uint64_t burst_emit_count_{0u};
};

}  // namespace ants::app::ui_3d
