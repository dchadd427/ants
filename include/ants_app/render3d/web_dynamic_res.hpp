#pragma once

// WebGL2 dynamic resolution controller (targeting 12-14 ms GPU frame time with hysteresis),
// VRAM-budgeted MSAA sample selection (against the 256 MiB WebGL2 cap), and a single-pass
// AMD FSR 1 spatial upscaler (EASU directional Lanczos2 + RCAS contrast-adaptive sharpening).

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace ants::app::render3d {

inline constexpr uint64_t kWebVramBudgetBytes = 256ull * 1024ull * 1024ull;
inline constexpr int64_t kWebHighFallbackPixelCap = 3700000;  // ~1440p fallback cap when GPU timers are unavailable

/// Selects WebGL2 MSAA sample count (4, 2, or 0) strictly from remaining VRAM budget.
inline constexpr int32_t web_msaa_samples_for_vram_budget(uint8_t quality_u8,
                                                          bool is_mobile,
                                                          int32_t width,
                                                          int32_t height,
                                                          int32_t max_samples,
                                                          uint64_t used_non_msaa_vram_bytes,
                                                          uint64_t vram_budget_bytes = kWebVramBudgetBytes) noexcept {
    // GraphicsQuality::High == 2, GraphicsQuality::Ultra == 3
    if (is_mobile || quality_u8 < 2u || width <= 0 || height <= 0 || max_samples < 2) {
        return 0;
    }
    if (used_non_msaa_vram_bytes >= vram_budget_bytes) {
        return 0;
    }
    const uint64_t remaining = vram_budget_bytes - used_non_msaa_vram_bytes;
    const uint64_t px = static_cast<uint64_t>(width) * static_cast<uint64_t>(height);
    // Multisampled RGBA8 color + DEPTH24 RBOs (samples * 8 B/px) + single-sampled RGBA8 resolve texture (4 B/px)
    const uint64_t bytes_4x = px * (4ull * 8ull + 4ull);
    const uint64_t bytes_2x = px * (2ull * 8ull + 4ull);
    if (quality_u8 >= 3u && max_samples >= 4 && bytes_4x <= remaining) {
        return 4;
    }
    if (max_samples >= 2 && bytes_2x <= remaining) {
        return 2;
    }
    return 0;
}

/// Hysteresis dynamic-resolution controller driven by WebGpuTimings::total_ms.
/// Targets 12.0-14.0 ms GPU time for 60 Hz, moving scene scale in [0.60, 1.00] in 0.05 steps.
class WebDynamicResController {
public:
    static constexpr float kMinScale = 0.60f;
    static constexpr float kMaxScale = 1.00f;
    static constexpr float kStep = 0.05f;
    static constexpr float kDownThresholdMs = 14.0f;
    static constexpr float kUpThresholdMs = 11.0f;
    static constexpr int32_t kDownFrames = 20;
    static constexpr int32_t kUpFrames = 60;
    static constexpr int32_t kCooldownFrames = 15;

    void reset() noexcept {
        scale_ = kMaxScale;
        over_count_ = 0;
        under_count_ = 0;
        cooldown_ = 0;
    }

    /// Feeds one frame's GPU time in ms. Returns the updated scale in [0.60, 1.00].
    float update(float gpu_total_ms, bool valid) noexcept {
        if (!valid || !std::isfinite(gpu_total_ms) || gpu_total_ms <= 0.0f) {
            return scale_;
        }
        if (cooldown_ > 0) {
            --cooldown_;
            over_count_ = 0;
            under_count_ = 0;
            return scale_;
        }
        if (gpu_total_ms > kDownThresholdMs) {
            ++over_count_;
            under_count_ = 0;
            if (over_count_ >= kDownFrames && scale_ > kMinScale + 0.001f) {
                scale_ = std::max(kMinScale, std::round((scale_ - kStep) * 20.0f) * 0.05f);
                over_count_ = 0;
                cooldown_ = kCooldownFrames;
            }
        } else if (gpu_total_ms < kUpThresholdMs) {
            ++under_count_;
            over_count_ = 0;
            if (under_count_ >= kUpFrames && scale_ < kMaxScale - 0.001f) {
                scale_ = std::min(kMaxScale, std::round((scale_ + kStep) * 20.0f) * 0.05f);
                under_count_ = 0;
                cooldown_ = kCooldownFrames;
            }
        } else {
            over_count_ = 0;
            under_count_ = 0;
        }
        return scale_;
    }

    float scale() const noexcept { return scale_; }

private:
    float scale_{kMaxScale};
    int32_t over_count_{0};
    int32_t under_count_{0};
    int32_t cooldown_{0};
};

/// Single-pass WebGL2 / OpenGL 3.3 Core AMD FSR 1 spatial upscaler (EASU + RCAS sharpen).
/// Renders a fullscreen triangle using kSceneFxaaVs (`v_uv` in [0, 1]) from the resolved scene texture.
inline constexpr const char* kWebFsr1Fs = R"GLSL(
in vec2 v_uv;
uniform sampler2D u_sceneTex;
uniform vec2 u_srcSize;
uniform vec2 u_invSrcSize;
uniform float u_sharpness;
out vec4 fragColor;

float fsrLuma(vec3 c) {
    return 0.5 * c.g + 0.25 * (c.r + c.b);
}

void fsrDirTap(inout vec2 dir, inout float len, vec2 pp, bool biS, bool biT, bool biU, bool biV,
               float lA, float lB, float lC, float lD, float lE) {
    float w = 0.0;
    if (biS) w = (1.0 - pp.x) * (1.0 - pp.y);
    if (biT) w = pp.x * (1.0 - pp.y);
    if (biU) w = (1.0 - pp.x) * pp.y;
    if (biV) w = pp.x * pp.y;
    float dc = lD - lC;
    float cb = lC - lB;
    float lenX = max(abs(dc), abs(cb));
    lenX = lenX > 1e-5 ? (1.0 / lenX) : 0.0;
    float dirX = lD - lB;
    dir.x += dirX * w;
    lenX = clamp(abs(dirX) * lenX, 0.0, 1.0);
    lenX *= lenX;
    len += lenX * w;
    float ec = lE - lC;
    float ca = lC - lA;
    float lenY = max(abs(ec), abs(ca));
    lenY = lenY > 1e-5 ? (1.0 / lenY) : 0.0;
    float dirY = lE - lA;
    dir.y += dirY * w;
    lenY = clamp(abs(dirY) * lenY, 0.0, 1.0);
    lenY *= lenY;
    len += lenY * w;
}

void fsrTap(inout vec3 aC, inout float aW, vec2 off, vec2 dir, vec2 len2, float lob, float clp, vec3 c) {
    vec2 v;
    v.x = (off.x * dir.x) + (off.y * dir.y);
    v.y = (off.x * (-dir.y)) + (off.y * dir.x);
    v *= len2;
    float d2 = min(dot(v, v), clp);
    float wB = 0.4 * d2 - 1.0;
    float wA = lob * d2 - 1.0;
    wB *= wB;
    wA *= wA;
    wB = (25.0 / 16.0) * wB - (25.0 / 16.0 - 1.0);
    float w = wB * wA;
    aC += c * w;
    aW += w;
}

vec3 fsrEasu(vec2 uv) {
    vec2 pp = uv * u_srcSize - 0.5;
    vec2 fp = floor(pp);
    pp -= fp;
    vec2 p0 = (fp + 0.5) * u_invSrcSize;

    // 12-tap cross neighborhood around the 2x2 inner quad (f, g, j, k)
    vec3 b = texture(u_sceneTex, p0 + vec2( 0.0, -1.0) * u_invSrcSize).rgb;
    vec3 c = texture(u_sceneTex, p0 + vec2( 1.0, -1.0) * u_invSrcSize).rgb;
    vec3 e = texture(u_sceneTex, p0 + vec2(-1.0,  0.0) * u_invSrcSize).rgb;
    vec3 f = texture(u_sceneTex, p0 + vec2( 0.0,  0.0) * u_invSrcSize).rgb;
    vec3 g = texture(u_sceneTex, p0 + vec2( 1.0,  0.0) * u_invSrcSize).rgb;
    vec3 h = texture(u_sceneTex, p0 + vec2( 2.0,  0.0) * u_invSrcSize).rgb;
    vec3 i = texture(u_sceneTex, p0 + vec2(-1.0,  1.0) * u_invSrcSize).rgb;
    vec3 j = texture(u_sceneTex, p0 + vec2( 0.0,  1.0) * u_invSrcSize).rgb;
    vec3 k = texture(u_sceneTex, p0 + vec2( 1.0,  1.0) * u_invSrcSize).rgb;
    vec3 l = texture(u_sceneTex, p0 + vec2( 2.0,  1.0) * u_invSrcSize).rgb;
    vec3 n = texture(u_sceneTex, p0 + vec2( 0.0,  2.0) * u_invSrcSize).rgb;
    vec3 o = texture(u_sceneTex, p0 + vec2( 1.0,  2.0) * u_invSrcSize).rgb;

    float bL = fsrLuma(b), cL = fsrLuma(c);
    float eL = fsrLuma(e), fL = fsrLuma(f), gL = fsrLuma(g), hL = fsrLuma(h);
    float iL = fsrLuma(i), jL = fsrLuma(j), kL = fsrLuma(k), lL = fsrLuma(l);
    float nL = fsrLuma(n), oL = fsrLuma(o);

    vec2 dir = vec2(0.0);
    float len = 0.0;
    fsrDirTap(dir, len, pp, true,  false, false, false, bL, eL, fL, gL, jL);
    fsrDirTap(dir, len, pp, false, true,  false, false, cL, fL, gL, hL, kL);
    fsrDirTap(dir, len, pp, false, false, true,  false, fL, iL, jL, kL, nL);
    fsrDirTap(dir, len, pp, false, false, false, true,  gL, jL, kL, lL, oL);

    float dirR = dot(dir, dir);
    if (dirR < (1.0 / 32768.0)) {
        dir = vec2(1.0, 0.0);
    } else {
        dir *= inversesqrt(dirR);
    }
    len = len * 0.5;
    len *= len;
    float stretch = (dir.x * dir.x + dir.y * dir.y) / max(abs(dir.x), abs(dir.y));
    vec2 len2 = vec2(1.0 + (stretch - 1.0) * len, 1.0 - 0.5 * len);
    float lob = 0.5 + ((1.0 / 4.0 - 0.04) - 0.5) * len;
    float clp = 1.0 / lob;

    vec3 min4 = min(min(f, g), min(j, k));
    vec3 max4 = max(max(f, g), max(j, k));

    vec3 aC = vec3(0.0);
    float aW = 0.0;
    fsrTap(aC, aW, vec2( 0.0, -1.0) - pp, dir, len2, lob, clp, b);
    fsrTap(aC, aW, vec2( 1.0, -1.0) - pp, dir, len2, lob, clp, c);
    fsrTap(aC, aW, vec2(-1.0,  0.0) - pp, dir, len2, lob, clp, e);
    fsrTap(aC, aW, vec2( 0.0,  0.0) - pp, dir, len2, lob, clp, f);
    fsrTap(aC, aW, vec2( 1.0,  0.0) - pp, dir, len2, lob, clp, g);
    fsrTap(aC, aW, vec2( 2.0,  0.0) - pp, dir, len2, lob, clp, h);
    fsrTap(aC, aW, vec2(-1.0,  1.0) - pp, dir, len2, lob, clp, i);
    fsrTap(aC, aW, vec2( 0.0,  1.0) - pp, dir, len2, lob, clp, j);
    fsrTap(aC, aW, vec2( 1.0,  1.0) - pp, dir, len2, lob, clp, k);
    fsrTap(aC, aW, vec2( 2.0,  1.0) - pp, dir, len2, lob, clp, l);
    fsrTap(aC, aW, vec2( 0.0,  2.0) - pp, dir, len2, lob, clp, n);
    fsrTap(aC, aW, vec2( 1.0,  2.0) - pp, dir, len2, lob, clp, o);

    vec3 easu = clamp(aC / max(aW, 1e-5), min4, max4);

    // Inline RCAS contrast-adaptive sharpening (0.0 = off, ~0.25 = crisp without haloing)
    if (u_sharpness > 0.001) {
        vec3 nU = texture(u_sceneTex, uv + vec2( 0.0, -u_invSrcSize.y)).rgb;
        vec3 nD = texture(u_sceneTex, uv + vec2( 0.0,  u_invSrcSize.y)).rgb;
        vec3 nL = texture(u_sceneTex, uv + vec2(-u_invSrcSize.x,  0.0)).rgb;
        vec3 nR = texture(u_sceneTex, uv + vec2( u_invSrcSize.x,  0.0)).rgb;
        vec3 mn = min(easu, min(min(nU, nD), min(nL, nR)));
        vec3 mx = max(easu, max(max(nU, nD), max(nL, nR)));
        vec3 amp = clamp(min(mn, 1.0 - mx) / max(mx, vec3(1e-4)), 0.0, 1.0);
        float w = -0.18 * clamp(u_sharpness, 0.0, 1.0) * sqrt(min(amp.r, min(amp.g, amp.b)));
        vec3 sharp = (easu + w * (nU + nD + nL + nR)) / (1.0 + 4.0 * w);
        easu = clamp(sharp, mn, mx);
    }
    return easu;
}

void main() {
    fragColor = vec4(fsrEasu(v_uv), 1.0);
}
)GLSL";

}  // namespace ants::app::render3d
