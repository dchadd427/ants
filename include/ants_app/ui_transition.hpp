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

/// Kind of live procedural logo particle shedding off the grungy 3D "ants!" emblem.
enum class LogoParticleKind : uint8_t {
    DirtCrumb = 0,
    DustMote = 1,
};

/// Single live dirt-crumb or sunlit dust-mote particle stored in normalized logo-rect coordinates.
struct LogoParticle {
    LogoParticleKind kind{LogoParticleKind::DirtCrumb};
    float u{0.0f};
    float v{0.0f};
    float vx{0.0f};
    float vy{0.0f};
    float gravity{0.0f};
    float wobble_amp{0.0f};
    float wobble_freq{0.0f};
    float phase{0.0f};
    float age{0.0f};
    float lifetime{1.5f};
    int32_t size_w{2};
    int32_t size_h{2};
    uint8_t r{140};
    uint8_t g{94};
    uint8_t b{54};
    uint8_t peak_alpha{200};
};

/// Single transient screen-space dirt crumb kicked off a sculpted Start Menu button corner.
struct BurstCrumb {
    bool active{false};
    float x{0.0f};
    float y{0.0f};
    float vx{0.0f};
    float vy{0.0f};
    float gravity{160.0f};
    float age{0.0f};
    float lifetime{0.55f};
    int32_t size_w{2};
    int32_t size_h{2};
    uint8_t r{140};
    uint8_t g{94};
    uint8_t b{54};
    uint8_t peak_alpha{215};
};

/// Evaluated screen-space particle quad ready for IRenderer::fill_rect.
struct LogoParticleQuad {
    int32_t x{0};
    int32_t y{0};
    int32_t w{0};
    int32_t h{0};
    uint8_t r{0};
    uint8_t g{0};
    uint8_t b{0};
    uint8_t a{0};
    LogoParticleKind kind{LogoParticleKind::DirtCrumb};
};

/// Deterministic, presentation-only dirt-crumb & sunlit dust-mote emitter anchored to the Start Menu logo rect.
class LogoDirtParticles {
public:
    static constexpr uint32_t kDefaultSeed = 0xA475D127u;
    static constexpr size_t kDirtCrumbCount = 21u;  // ~55%: falling soil specks & dirt clods
    static constexpr size_t kDustMoteCount = 17u;   // ~45%: floating sunlit amber-gold dust motes
    static constexpr size_t kParticleCount = kDirtCrumbCount + kDustMoteCount;
    static constexpr size_t kMaxBurstParticles = 24u;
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
        for (BurstCrumb& c : bursts_) c.active = false;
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

    /// Kicks a subtle burst of earthy dirt crumbs off a button's rough left & bottom corners.
    void emit_burst(const LayoutRect& anchor, size_t count = 5u, bool stronger = false) noexcept {
        if (anchor.w <= 0 || anchor.h <= 0 || count == 0u) return;
        const size_t n = std::min(count, kMaxBurstParticles);
        const float vel_scale = stronger ? 1.25f : 1.0f;
        const float left_span = static_cast<float>(std::min<int32_t>(22, std::max<int32_t>(4, anchor.w / 4)));
        const float right_lo = static_cast<float>(anchor.x) + left_span * 0.8f;
        const float right_hi = static_cast<float>(std::max<int32_t>(anchor.x + 4, anchor.right() - 4));
        for (size_t k = 0; k < n; ++k) {
            // Prefer an inactive slot; otherwise recycle the oldest active crumb.
            size_t slot = 0u;
            bool found_free = false;
            float oldest_ratio = -1.0f;
            for (size_t i = 0; i < kMaxBurstParticles; ++i) {
                if (!bursts_[i].active) {
                    slot = i;
                    found_free = true;
                    break;
                }
                const float ratio = (bursts_[i].lifetime > 0.0f) ? (bursts_[i].age / bursts_[i].lifetime) : 1.0f;
                if (ratio > oldest_ratio) {
                    oldest_ratio = ratio;
                    slot = i;
                }
            }
            (void)found_free;
            BurstCrumb& c = bursts_[slot];
            c.active = true;
            c.age = 0.0f;
            c.lifetime = burst_rand_range(0.42f, 0.72f);
            c.gravity = burst_rand_range(135.0f, 195.0f);
            if ((k & 1u) == 0u) {
                // Kick off rough left & bottom-left corner.
                c.x = static_cast<float>(anchor.x) + burst_rand_range(-1.5f, left_span);
                c.y = static_cast<float>(anchor.y) + burst_rand_range(static_cast<float>(anchor.h) * 0.42f,
                                                                      static_cast<float>(anchor.h) + 1.0f);
                c.vx = burst_rand_range(-36.0f, -6.0f) * vel_scale;
                c.vy = burst_rand_range(-32.0f, -4.0f) * vel_scale;
            } else {
                // Kick off rough bottom edge & bottom-right corner.
                c.x = burst_rand_range(right_lo, std::max(right_lo, right_hi));
                c.y = static_cast<float>(anchor.bottom()) + burst_rand_range(-4.0f, 1.0f);
                c.vx = burst_rand_range(-18.0f, 28.0f) * vel_scale;
                c.vy = burst_rand_range(-12.0f, 16.0f) * vel_scale;
            }
            const uint32_t sz_pick = next_burst_u32() % 20u;
            if (sz_pick < 9u) {
                c.size_w = 2; c.size_h = 2;
            } else if (sz_pick < 13u) {
                c.size_w = 3; c.size_h = 2;
            } else if (sz_pick < 16u) {
                c.size_w = 2; c.size_h = 3;
            } else {
                c.size_w = 3; c.size_h = 3;
            }
            const uint32_t col_pick = next_burst_u32() % 20u;
            if (col_pick < 7u) {
                c.r = 140u; c.g = 94u; c.b = 54u;
            } else if (col_pick < 14u) {
                c.r = 184u; c.g = 142u; c.b = 90u;
            } else if (col_pick < 17u) {
                c.r = 74u; c.g = 49u; c.b = 29u;
            } else {
                c.r = 110u; c.g = 72u; c.b = 41u;
            }
            c.peak_alpha = static_cast<uint8_t>(185u + (next_burst_u32() % 50u));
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
            p.u += p.vx * dt;
            p.vy += p.gravity * dt;
            p.v += p.vy * dt;

            const bool expired = (p.age >= p.lifetime);
            const bool out_of_bounds = (p.kind == LogoParticleKind::DirtCrumb)
                ? (p.v > 1.24f || p.u < -0.10f || p.u > 1.12f)
                : (p.v < -0.26f || p.u < -0.10f || p.u > 1.12f);
            if (expired || out_of_bounds) {
                spawn_particle(i, false);
                ++respawn_count_;
            }
        }
        for (BurstCrumb& c : bursts_) {
            if (!c.active) continue;
            c.age += dt;
            if (c.age >= c.lifetime) {
                c.active = false;
                continue;
            }
            c.x += c.vx * dt;
            c.vy += c.gravity * dt;
            c.y += c.vy * dt;
        }
    }

    size_t count() const noexcept { return kParticleCount; }
    const std::array<LogoParticle, kParticleCount>& particles() const noexcept { return particles_; }
    const std::array<BurstCrumb, kMaxBurstParticles>& burst_crumbs() const noexcept { return bursts_; }
    size_t active_burst_count() const noexcept {
        size_t n = 0u;
        for (const BurstCrumb& c : bursts_) {
            if (c.active) ++n;
        }
        return n;
    }
    uint64_t burst_emit_count() const noexcept { return burst_emit_count_; }
    uint64_t respawn_count() const noexcept { return respawn_count_; }
    float elapsed_seconds() const noexcept { return elapsed_sec_; }

    /// Computes instantaneous lifecycle alpha (0..255 for crumbs, softly capped at 0..135 for sunlit dust motes).
    uint8_t compute_alpha(const LogoParticle& p) const noexcept {
        if (p.lifetime <= 0.0f || p.age < 0.0f || p.age >= p.lifetime) return 0u;
        const float t = std::clamp(p.age / p.lifetime, 0.0f, 1.0f);
        float env = 1.0f;
        if (p.kind == LogoParticleKind::DirtCrumb) {
            if (t < 0.12f) {
                env = t / 0.12f;
            } else if (t > 0.60f) {
                const float rem = (1.0f - t) / 0.40f;
                env = rem * rem;
            }
        } else {
            if (t < 0.25f) {
                const float r = t / 0.25f;
                env = r * (2.0f - r);
            } else if (t > 0.65f) {
                const float rem = (1.0f - t) / 0.35f;
                env = rem * rem;
            }
            const float shimmer = 0.78f + 0.22f * std::sin(p.age * (p.wobble_freq * 0.9f) + p.phase);
            env *= shimmer;
        }
        const int32_t max_a = (p.kind == LogoParticleKind::DustMote) ? 135 : 255;
        const int32_t raw = static_cast<int32_t>(std::lround(static_cast<float>(p.peak_alpha) * env));
        return static_cast<uint8_t>(std::clamp(raw, 0, max_a));
    }

    /// Evaluates screen-space quad anchored to logo_rect, smoothly dissolving crumbs before max_bottom_y.
    bool evaluate_quad(const LogoParticle& p, const LayoutRect& logo_rect,
                       int32_t max_bottom_y, LogoParticleQuad& out) const noexcept {
        if (logo_rect.w <= 0 || logo_rect.h <= 0) return false;
        uint8_t alpha = compute_alpha(p);
        if (alpha == 0u) return false;

        float du = 0.0f;
        float dv = 0.0f;
        if (p.kind == LogoParticleKind::DustMote) {
            du = std::sin(p.age * p.wobble_freq + p.phase) * p.wobble_amp;
            dv = std::cos(p.age * (p.wobble_freq * 0.75f) + p.phase) * (p.wobble_amp * 0.45f);
        }

        const int32_t px = logo_rect.x + static_cast<int32_t>(std::lround((p.u + du) * static_cast<float>(logo_rect.w)));
        const int32_t py = logo_rect.y + static_cast<int32_t>(std::lround((p.v + dv) * static_cast<float>(logo_rect.h)));
        if (py < 2) return false;

        if (max_bottom_y > 0) {
            const int32_t bottom = py + p.size_h;
            if (bottom > max_bottom_y) return false;
            if (p.kind == LogoParticleKind::DirtCrumb) {
                const int32_t clearance = max_bottom_y - bottom;
                if (clearance < 12) {
                    const float fade = static_cast<float>(clearance) / 12.0f;
                    alpha = static_cast<uint8_t>(std::clamp(
                        static_cast<int32_t>(std::lround(static_cast<float>(alpha) * fade)), 0, 255));
                    if (alpha == 0u) return false;
                }
            }
        }

        out = LogoParticleQuad{px, py, p.size_w, p.size_h, p.r, p.g, p.b, alpha, p.kind};
        return true;
    }

    /// Computes instantaneous lifecycle alpha for a transient button-kick dirt crumb (smooth quadratic dissolve).
    uint8_t compute_burst_alpha(const BurstCrumb& c) const noexcept {
        if (!c.active || c.lifetime <= 0.0f || c.age < 0.0f || c.age >= c.lifetime) return 0u;
        const float t = std::clamp(c.age / c.lifetime, 0.0f, 1.0f);
        float env = 1.0f;
        if (t < 0.08f) {
            env = 0.65f + 0.35f * (t / 0.08f);
        } else if (t > 0.32f) {
            const float rem = (1.0f - t) / 0.68f;
            env = rem * rem;
        }
        const int32_t raw = static_cast<int32_t>(std::lround(static_cast<float>(c.peak_alpha) * env));
        return static_cast<uint8_t>(std::clamp(raw, 0, 255));
    }

    /// Evaluates screen-space quad for a transient button-kick dirt crumb.
    bool evaluate_burst_quad(const BurstCrumb& c, LogoParticleQuad& out) const noexcept {
        const uint8_t alpha = compute_burst_alpha(c);
        if (alpha == 0u) return false;
        const int32_t px = static_cast<int32_t>(std::lround(c.x));
        const int32_t py = static_cast<int32_t>(std::lround(c.y));
        out = LogoParticleQuad{px, py, c.size_w, c.size_h, c.r, c.g, c.b, alpha, LogoParticleKind::DirtCrumb};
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

    void spawn_particle(size_t idx, bool stagger_age) noexcept {
        LogoParticle& p = particles_[idx];
        const bool is_crumb = (idx < kDirtCrumbCount);
        p.kind = is_crumb ? LogoParticleKind::DirtCrumb : LogoParticleKind::DustMote;

        if (is_crumb) {
            const bool from_n_cutout = (idx < 9u);
            if (from_n_cutout) {
                // Shed soil crumbs from the lower rim of the carved 'n' burrow into the open gap below.
                p.u = rand_range(0.28f, 0.47f);
                p.v = rand_range(0.76f, 0.93f);
            } else {
                // Flake crumbs off the dusty bottom edges across "a n t s !".
                p.u = rand_range(0.05f, 0.95f);
                p.v = rand_range(0.84f, 0.96f);
            }
            p.vx = rand_range(-0.014f, 0.048f);
            p.vy = rand_range(0.055f, 0.125f);
            p.gravity = rand_range(0.16f, 0.25f);
            p.wobble_amp = 0.0f;
            p.wobble_freq = 0.0f;
            p.phase = 0.0f;
            p.lifetime = rand_range(1.10f, 1.85f);

            const uint32_t sz_pick = next_u32() % 20u;
            if (sz_pick < 8u) {
                p.size_w = 2; p.size_h = 2;
            } else if (sz_pick < 12u) {
                p.size_w = 3; p.size_h = 2;
            } else if (sz_pick < 15u) {
                p.size_w = 2; p.size_h = 3;
            } else {
                p.size_w = 3; p.size_h = 3;
            }

            // Earthy palette: dry clay (#8C5E36), sandy tan (#B88E5A), warm dark umber (#4A311D), toasted loam.
            const uint32_t col_pick = next_u32() % 20u;
            if (col_pick < 7u) {
                p.r = 140u; p.g = 94u; p.b = 54u;
            } else if (col_pick < 14u) {
                p.r = 184u; p.g = 142u; p.b = 90u;
            } else if (col_pick < 17u) {
                p.r = 74u; p.g = 49u; p.b = 29u;
            } else {
                p.r = 110u; p.g = 72u; p.b = 41u;
            }
            p.peak_alpha = static_cast<uint8_t>(188u + (next_u32() % 48u));
        } else {
            const size_t mote_idx = idx - kDirtCrumbCount;
            if (mote_idx < 6u) {
                // Warm sunlit motes rising off the upper letter silhouettes into the golden-hour air.
                p.u = rand_range(0.03f, 0.96f);
                p.v = rand_range(0.06f, 0.34f);
            } else if (mote_idx < 12u) {
                // Drifting off the lower dark-scrim pocket and carved 'n' burrow.
                p.u = rand_range(0.10f, 0.88f);
                p.v = rand_range(0.76f, 1.06f);
            } else {
                // Trailing diagonally off the dusty right edge & tilted '!'.
                p.u = rand_range(0.78f, 1.04f);
                p.v = rand_range(0.16f, 0.86f);
            }
            p.vx = rand_range(0.016f, 0.048f);
            p.vy = rand_range(-0.088f, -0.032f);
            p.gravity = 0.0f;
            p.wobble_amp = rand_range(0.014f, 0.028f);
            p.wobble_freq = rand_range(1.6f, 3.0f);
            p.phase = rand_range(0.0f, 6.2831853f);
            p.lifetime = rand_range(2.40f, 4.10f);

            const bool large_mote = ((next_u32() % 10u) < 7u);
            p.size_w = large_mote ? 2 : 1;
            p.size_h = large_mote ? 2 : 1;

            // Sunlit golden-cream dust palette: warm amber-gold (#F5DC9C), dusty gold (#D8B878), sunlit cream.
            const uint32_t col_pick = next_u32() % 20u;
            if (col_pick < 10u) {
                p.r = 245u; p.g = 220u; p.b = 156u;
            } else if (col_pick < 17u) {
                p.r = 216u; p.g = 184u; p.b = 120u;
            } else {
                p.r = 250u; p.g = 230u; p.b = 178u;
            }
            p.peak_alpha = static_cast<uint8_t>(92u + (next_u32() % 44u));  // 92..135 soft translucent peak
        }

        p.age = stagger_age ? rand_range(0.0f, p.lifetime * 0.85f) : 0.0f;
    }

    std::array<LogoParticle, kParticleCount> particles_{};
    std::array<BurstCrumb, kMaxBurstParticles> bursts_{};
    uint32_t rng_state_{kDefaultSeed};
    uint32_t burst_rng_state_{kDefaultSeed ^ 0x5B31C92Du};
    float elapsed_sec_{0.0f};
    uint64_t respawn_count_{0u};
    uint64_t burst_emit_count_{0u};
};

}  // namespace ants::app::ui_3d
