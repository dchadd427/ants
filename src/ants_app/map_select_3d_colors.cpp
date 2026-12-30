// Custom Colony Colors popover, interactive HSV color picker, HiDPI palette icon,
// lock glyph, and dynamic team summary helpers for MapSelect3D.
#include "ants_app/map_select_3d.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstring>
#include <string>
#include <vector>

namespace ants::app::ui_3d {

namespace {

using assets::ColorRGBA;

constexpr std::array<const char*, 4> kClassicNames = {{"Green", "Red", "Blue", "Black"}};
constexpr std::array<const char*, 4> kClassicShort = {{"G", "R", "B", "K"}};
constexpr std::array<const char*, 4> kClassicHexUpper = {{"#22C55E", "#EF4444", "#3B82F6", "#3A3F4A"}};
constexpr std::array<ColorRGBA, 4> kClassicColors = {{
    ColorRGBA{0x22, 0xC5, 0x5E, 255},
    ColorRGBA{0xEF, 0x44, 0x44, 255},
    ColorRGBA{0x3B, 0x82, 0xF6, 255},
    ColorRGBA{0x3A, 0x3F, 0x4A, 255},
}};

constexpr uint32_t kSlotPaletteIconBase = 910u;  // 910..913 (4 colony seats)
constexpr uint32_t kSlotColorPickerSv   = 920u;  // 128x128 2D Saturation/Value square
constexpr uint32_t kSlotColorPickerHue  = 921u;  // 128x16 horizontal rainbow Hue bar
constexpr uint32_t kSlotColorPickerRing = 922u;  // 48x48 dual-ring circular SV cursor

constexpr ColorRGBA kGold{240, 188, 86, 255};
constexpr ColorRGBA kEmeraldRim{112, 244, 168, 235};
constexpr ColorRGBA kTextPrimary{244, 247, 250, 255};
constexpr ColorRGBA kTextSecondary{182, 196, 210, 235};
constexpr ColorRGBA kTextMuted{126, 140, 156, 200};

ColorRGBA with_alpha(ColorRGBA c, uint8_t a) noexcept { return ColorRGBA{c.r, c.g, c.b, a}; }

bool same_rgb(ColorRGBA a, ColorRGBA b) noexcept {
    return a.r == b.r && a.g == b.g && a.b == b.b;
}

bool same_rgba(ColorRGBA a, ColorRGBA b) noexcept {
    return a.r == b.r && a.g == b.g && a.b == b.b && a.a == b.a;
}

inline float smoothstep_f(float e0, float e1, float x) noexcept {
    const float denom = e1 - e0;
    const float t = std::clamp((x - e0) / (std::fabs(denom) > 1e-6f ? denom : 1.0f), 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

inline uint8_t float_to_u8(float v) noexcept {
    return static_cast<uint8_t>(std::clamp(std::lround(v * 255.0f), 0L, 255L));
}

ColorRGBA hsv_to_rgb(float h_deg, float s, float v) noexcept {
    float h = std::fmod(h_deg, 360.0f);
    if (h < 0.0f) h += 360.0f;
    const float sat = std::clamp(s, 0.0f, 1.0f);
    const float val = std::clamp(v, 0.0f, 1.0f);
    const float c = val * sat;
    const float hp = h / 60.0f;
    const float x = c * (1.0f - std::fabs(std::fmod(hp, 2.0f) - 1.0f));
    const float m = val - c;
    float r1 = 0.0f;
    float g1 = 0.0f;
    float b1 = 0.0f;
    if (hp < 1.0f) {
        r1 = c; g1 = x;
    } else if (hp < 2.0f) {
        r1 = x; g1 = c;
    } else if (hp < 3.0f) {
        g1 = c; b1 = x;
    } else if (hp < 4.0f) {
        g1 = x; b1 = c;
    } else if (hp < 5.0f) {
        r1 = x; b1 = c;
    } else {
        r1 = c; b1 = x;
    }
    return ColorRGBA{float_to_u8(r1 + m), float_to_u8(g1 + m), float_to_u8(b1 + m), 255u};
}

void rgb_to_hsv(ColorRGBA c, float& h_deg, float& s, float& v, bool keep_hue_if_gray) noexcept {
    constexpr float kInv = 1.0f / 255.0f;
    const float rf = static_cast<float>(c.r) * kInv;
    const float gf = static_cast<float>(c.g) * kInv;
    const float bf = static_cast<float>(c.b) * kInv;
    const float cmax = std::max({rf, gf, bf});
    const float cmin = std::min({rf, gf, bf});
    const float delta = cmax - cmin;

    v = cmax;
    s = (cmax > 1e-6f) ? (delta / cmax) : 0.0f;
    if (delta > 1e-6f) {
        float h = 0.0f;
        if (cmax == rf) {
            h = 60.0f * std::fmod((gf - bf) / delta, 6.0f);
        } else if (cmax == gf) {
            h = 60.0f * (((bf - rf) / delta) + 2.0f);
        } else {
            h = 60.0f * (((rf - gf) / delta) + 4.0f);
        }
        if (h < 0.0f) h += 360.0f;
        h_deg = h;
    } else if (!keep_hue_if_gray) {
        h_deg = 0.0f;
    }
}

struct PaletteIconBitmap {
    bool ready{false};
    ColorRGBA disc{};
    ColorRGBA dab0{};
    uint64_t revision{0u};
    std::array<uint8_t, 64u * 64u * 4u> px{};
};

/// Rasterizes a crisp 64x64 4x4-supersampled artist's curved kidney-shaped painter's palette
/// with ergonomic thumb hole, beveled rim, soft drop shadow, and 4 glossy circular pigment dabs
/// (top-left dab tinted with active seat color when custom, with soft specular glints).
const PaletteIconBitmap& palette_icon_rgba(size_t seat_idx, ColorRGBA disc, ColorRGBA dab0) noexcept {
    static std::array<PaletteIconBitmap, 4> cache{};
    static uint64_t next_revision = 1u;
    PaletteIconBitmap& e = cache[seat_idx & 3u];
    if (e.ready && same_rgba(e.disc, disc) && same_rgba(e.dab0, dab0)) {
        return e;
    }

    constexpr int kSz = 64;
    constexpr float kCx = 32.0f;
    constexpr float kCy = 32.0f;
    constexpr float kInvScale = 1.0f / 27.5f;
    constexpr float kInv255 = 1.0f / 255.0f;

    constexpr float kThumbX = 0.28f;
    constexpr float kThumbY = 0.34f;
    constexpr float kThumbR = 0.165f;
    constexpr float kDabR = 0.175f;

    struct PigmentDab {
        float x;
        float y;
        ColorRGBA col;
    };
    const std::array<PigmentDab, 4> dabs = {{
        {-0.50f, -0.10f, dab0},
        {-0.14f, -0.46f, ColorRGBA{240, 188, 86, 255}},
        { 0.38f, -0.28f, ColorRGBA{236, 72, 153, 255}},
        {-0.32f,  0.38f, ColorRGBA{6, 182, 212, 255}},
    }};

    auto smax = [](float a, float b, float k) noexcept -> float {
        const float h = std::max(k - std::fabs(a - b), 0.0f) / k;
        return std::max(a, b) + h * h * k * 0.25f;
    };

    auto sd_outer = [&](float u, float v) noexcept -> float {
        const float ex = (u + 0.04f) / 0.92f;
        const float ey = (v + 0.02f) / 0.82f;
        const float d_ell = (std::sqrt(ex * ex + ey * ey) - 1.0f) * 0.86f;
        const float sx = u - 0.90f;
        const float sy = v - 0.66f;
        const float d_scallop = std::sqrt(sx * sx + sy * sy) - 0.42f;
        return smax(d_ell, -d_scallop, 0.14f);
    };

    auto sd_thumb = [](float u, float v) noexcept -> float {
        const float tx = u - kThumbX;
        const float ty = v - kThumbY;
        return kThumbR - std::sqrt(tx * tx + ty * ty);
    };

    auto sd_board = [&](float u, float v) noexcept -> float {
        return std::max(sd_outer(u, v), sd_thumb(u, v));
    };

    const float disc_r = static_cast<float>(disc.r) * kInv255;
    const float disc_g = static_cast<float>(disc.g) * kInv255;
    const float disc_b = static_cast<float>(disc.b) * kInv255;
    const float disc_a = static_cast<float>(disc.a) * kInv255;

    for (int py = 0; py < kSz; ++py) {
        for (int px_i = 0; px_i < kSz; ++px_i) {
            float acc_r = 0.0f;
            float acc_g = 0.0f;
            float acc_b = 0.0f;
            float acc_a = 0.0f;
            for (int sy = 0; sy < 4; ++sy) {
                const float v = (static_cast<float>(py) + (static_cast<float>(sy) + 0.5f) * 0.25f - kCy) * kInvScale;
                for (int sx = 0; sx < 4; ++sx) {
                    const float u = (static_cast<float>(px_i) + (static_cast<float>(sx) + 0.5f) * 0.25f - kCx) * kInvScale;
                    float sr = 0.0f;
                    float sg = 0.0f;
                    float sb = 0.0f;
                    float sa = 0.0f;

                    // Soft grounded drop shadow beneath the painter's palette.
                    const float d_sh = sd_board(u - 0.025f, v - 0.095f);
                    const float sh_a = smoothstep_f(0.11f, -0.02f, d_sh) * 0.56f * disc_a;
                    if (sh_a > 1e-4f) {
                        sr = (4.0f * kInv255) * sh_a;
                        sg = (7.0f * kInv255) * sh_a;
                        sb = (11.0f * kInv255) * sh_a;
                        sa = sh_a;
                    }

                    const float d_out = sd_outer(u, v);
                    const float d_th = sd_thumb(u, v);
                    const float d_bd = std::max(d_out, d_th);
                    if (d_bd < 0.0f) {
                        // Top-left studio shading gradient across the sculpted board.
                        float shade = 1.09f - 0.18f * ((v + 0.85f) * 0.58f) - 0.05f * ((u + 0.95f) * 0.52f);

                        // Clean beveled outer rim.
                        const float edge_d = -d_out;
                        if (edge_d < 0.115f) {
                            constexpr float kEps = 0.018f;
                            const float gx = sd_outer(u + kEps, v) - sd_outer(u - kEps, v);
                            const float gy = sd_outer(u, v + kEps) - sd_outer(u, v - kEps);
                            const float glen = std::sqrt(gx * gx + gy * gy);
                            const float nx = (glen > 1e-5f) ? (gx / glen) : u;
                            const float ny = (glen > 1e-5f) ? (gy / glen) : v;
                            const float rim_dot = -nx * 0.42f - ny * 0.907f;
                            const float rim_w = 1.0f - edge_d / 0.115f;
                            shade += rim_w * (rim_dot >= 0.0f ? 0.17f * rim_dot : 0.22f * rim_dot);
                            if (edge_d < 0.026f) {
                                shade *= 0.86f;
                            }
                        }

                        // Ergonomic thumb-hole inner bevel lip.
                        const float thumb_d = -d_th;
                        if (thumb_d < 0.085f) {
                            const float tx = u - kThumbX;
                            const float ty = v - kThumbY;
                            const float tr = std::max(1e-4f, std::sqrt(tx * tx + ty * ty));
                            const float lip_dot = (tx * 0.42f + ty * 0.907f) / tr;
                            const float lip_w = 1.0f - thumb_d / 0.085f;
                            shade += lip_w * (lip_dot >= 0.0f ? 0.20f * lip_dot : 0.18f * lip_dot);
                        }

                        float br = std::clamp(disc_r * shade, 0.0f, 1.0f);
                        float bg = std::clamp(disc_g * shade, 0.0f, 1.0f);
                        float bb = std::clamp(disc_b * shade, 0.0f, 1.0f);

                        // Layer 4 glossy circular pigment dabs with contact shadows and specular glints.
                        for (const PigmentDab& dab : dabs) {
                            const float du = u - dab.x;
                            const float dv = v - dab.y;
                            const float dist = std::sqrt(du * du + dv * dv);
                            if (dist < kDabR + 0.048f) {
                                // Subtle ambient occlusion rim around each paint drop.
                                const float ao = smoothstep_f(kDabR + 0.048f, kDabR - 0.005f, dist) * 0.38f;
                                br *= (1.0f - ao);
                                bg *= (1.0f - ao);
                                bb *= (1.0f - ao);
                            }
                            if (dist < kDabR) {
                                const float rn = dist / kDabR;
                                const float dome = 1.07f - 0.26f * rn * rn - 0.12f * ((du * 0.42f + dv * 0.907f) / kDabR);
                                const float pr_c = std::clamp(static_cast<float>(dab.col.r) * kInv255 * dome, 0.0f, 1.0f);
                                const float pg_c = std::clamp(static_cast<float>(dab.col.g) * kInv255 * dome, 0.0f, 1.0f);
                                const float pb_c = std::clamp(static_cast<float>(dab.col.b) * kInv255 * dome, 0.0f, 1.0f);
                                // Soft circular glossy specular glint on upper-left of each dab.
                                const float gdx = du + 0.32f * kDabR;
                                const float gdy = dv + 0.34f * kDabR;
                                const float gd = std::sqrt(gdx * gdx + gdy * gdy) / (0.38f * kDabR);
                                const float glint = (gd < 1.0f) ? (0.76f * (1.0f - gd * gd) * (1.0f - gd * gd)) : 0.0f;
                                br = pr_c + (1.0f - pr_c) * glint;
                                bg = pg_c + (1.0f - pg_c) * glint;
                                bb = pb_c + (1.0f - pb_c) * glint;
                            }
                        }

                        const float inv = 1.0f - disc_a;
                        sr = br * disc_a + sr * inv;
                        sg = bg * disc_a + sg * inv;
                        sb = bb * disc_a + sb * inv;
                        sa = disc_a + sa * inv;
                    }

                    acc_r += sr;
                    acc_g += sg;
                    acc_b += sb;
                    acc_a += sa;
                }
            }
            constexpr float kInv16 = 1.0f / 16.0f;
            const float pr = acc_r * kInv16;
            const float pg = acc_g * kInv16;
            const float pb = acc_b * kInv16;
            const float pa = acc_a * kInv16;
            const size_t off = static_cast<size_t>((py * kSz + px_i) * 4);
            if (pa > 1e-4f) {
                const float scale = 255.0f / pa;
                e.px[off + 0] = static_cast<uint8_t>(std::clamp(std::lround(pr * scale), 0L, 255L));
                e.px[off + 1] = static_cast<uint8_t>(std::clamp(std::lround(pg * scale), 0L, 255L));
                e.px[off + 2] = static_cast<uint8_t>(std::clamp(std::lround(pb * scale), 0L, 255L));
                e.px[off + 3] = static_cast<uint8_t>(std::clamp(std::lround(pa * 255.0f), 0L, 255L));
            } else {
                e.px[off + 0] = e.px[off + 1] = e.px[off + 2] = e.px[off + 3] = 0u;
            }
        }
    }

    e.disc = disc;
    e.dab0 = dab0;
    e.revision = next_revision++;
    if (e.revision == 0u) e.revision = next_revision++;
    e.ready = true;
    return e;
}

struct SvSquareTexture {
    bool ready{false};
    int32_t hue_tenths{-1};
    uint64_t revision{0u};
    std::array<uint8_t, 128u * 128u * 4u> px{};
};

/// Cached 128x128 2D Saturation (X) / Value (Y) gradient texture for the current Hue.
const SvSquareTexture& sv_square_texture(float hue_deg) noexcept {
    static SvSquareTexture cache{};
    const float h_clamped = std::clamp(hue_deg, 0.0f, 360.0f);
    const int32_t hue_tenths = static_cast<int32_t>(std::lround(h_clamped * 10.0f));
    if (cache.ready && cache.hue_tenths == hue_tenths) {
        return cache;
    }

    const ColorRGBA pure = hsv_to_rgb(static_cast<float>(hue_tenths) * 0.1f, 1.0f, 1.0f);
    constexpr float kInv255 = 1.0f / 255.0f;
    const float hr = static_cast<float>(pure.r) * kInv255;
    const float hg = static_cast<float>(pure.g) * kInv255;
    const float hb = static_cast<float>(pure.b) * kInv255;

    constexpr int kDim = 128;
    constexpr float kInvDim = 1.0f / 127.0f;
    for (int y = 0; y < kDim; ++y) {
        const float val = 1.0f - static_cast<float>(y) * kInvDim;
        for (int x = 0; x < kDim; ++x) {
            const float sat = static_cast<float>(x) * kInvDim;
            const float one_minus_s = 1.0f - sat;
            const size_t off = static_cast<size_t>((y * kDim + x) * 4);
            cache.px[off + 0] = float_to_u8(val * (one_minus_s + sat * hr));
            cache.px[off + 1] = float_to_u8(val * (one_minus_s + sat * hg));
            cache.px[off + 2] = float_to_u8(val * (one_minus_s + sat * hb));
            cache.px[off + 3] = 255u;
        }
    }
    cache.hue_tenths = hue_tenths;
    ++cache.revision;
    if (cache.revision == 0u) cache.revision = 1u;
    cache.ready = true;
    return cache;
}

struct HueBarTexture {
    bool ready{false};
    uint64_t revision{1u};
    std::array<uint8_t, 128u * 16u * 4u> px{};
};

/// Static cached 128x16 horizontal rainbow Hue spectrum texture (0..360 deg).
const HueBarTexture& hue_bar_texture() noexcept {
    static HueBarTexture cache{};
    if (cache.ready) return cache;

    constexpr int kW = 128;
    constexpr int kH = 16;
    for (int x = 0; x < kW; ++x) {
        const float hue = (static_cast<float>(x) / 127.0f) * 360.0f;
        const ColorRGBA c = hsv_to_rgb(hue, 1.0f, 1.0f);
        for (int y = 0; y < kH; ++y) {
            uint8_t r = c.r;
            uint8_t g = c.g;
            uint8_t b = c.b;
            if (y <= 1) {
                r = static_cast<uint8_t>(std::min<int>(255, static_cast<int>(r) + (255 - static_cast<int>(r)) / 9));
                g = static_cast<uint8_t>(std::min<int>(255, static_cast<int>(g) + (255 - static_cast<int>(g)) / 9));
                b = static_cast<uint8_t>(std::min<int>(255, static_cast<int>(b) + (255 - static_cast<int>(b)) / 9));
            } else if (y >= kH - 2) {
                r = static_cast<uint8_t>((static_cast<int>(r) * 224) / 255);
                g = static_cast<uint8_t>((static_cast<int>(g) * 224) / 255);
                b = static_cast<uint8_t>((static_cast<int>(b) * 224) / 255);
            }
            const size_t off = static_cast<size_t>((y * kW + x) * 4);
            cache.px[off + 0] = r;
            cache.px[off + 1] = g;
            cache.px[off + 2] = b;
            cache.px[off + 3] = 255u;
        }
    }
    cache.revision = 1u;
    cache.ready = true;
    return cache;
}

struct SvCursorRingTexture {
    bool ready{false};
    uint64_t revision{1u};
    std::array<uint8_t, 48u * 48u * 4u> px{};
};

/// Crisp 48x48 4x4-supersampled dual-ring circular picker cursor (hollow center, dark-white-dark contrast rings).
const SvCursorRingTexture& sv_cursor_ring_texture() noexcept {
    static SvCursorRingTexture cache{};
    if (cache.ready) return cache;

    constexpr int kSz = 48;
    constexpr float kCenter = 24.0f;
    constexpr float kInv255 = 1.0f / 255.0f;
    for (int py = 0; py < kSz; ++py) {
        for (int px_i = 0; px_i < kSz; ++px_i) {
            float acc_r = 0.0f;
            float acc_g = 0.0f;
            float acc_b = 0.0f;
            float acc_a = 0.0f;
            for (int sy = 0; sy < 4; ++sy) {
                const float dy = static_cast<float>(py) + (static_cast<float>(sy) + 0.5f) * 0.25f - kCenter;
                for (int sx = 0; sx < 4; ++sx) {
                    const float dx = static_cast<float>(px_i) + (static_cast<float>(sx) + 0.5f) * 0.25f - kCenter;
                    const float r = std::sqrt(dx * dx + dy * dy);
                    float sr = 0.0f;
                    float sg = 0.0f;
                    float sb = 0.0f;
                    float sa = 0.0f;
                    if (r >= 10.2f && r <= 23.0f) {
                        if (r >= 12.2f && r <= 17.2f) {
                            // Crisp pure white primary ring.
                            sr = sg = sb = 1.0f;
                            sa = 1.0f;
                        } else if (r >= 10.2f && r < 12.2f) {
                            // Inner dark contrast hairline so ring stays legible over pure white.
                            sa = 0.85f;
                            sr = 10.0f * kInv255 * sa;
                            sg = 14.0f * kInv255 * sa;
                            sb = 20.0f * kInv255 * sa;
                        } else if (r > 17.2f && r <= 20.2f) {
                            // Outer crisp dark ring.
                            sa = 0.94f;
                            sr = 8.0f * kInv255 * sa;
                            sg = 12.0f * kInv255 * sa;
                            sb = 18.0f * kInv255 * sa;
                        } else {
                            // Soft outer shadow halo.
                            sa = smoothstep_f(23.0f, 20.0f, r) * 0.45f;
                            sr = 4.0f * kInv255 * sa;
                            sg = 7.0f * kInv255 * sa;
                            sb = 11.0f * kInv255 * sa;
                        }
                    }
                    acc_r += sr;
                    acc_g += sg;
                    acc_b += sb;
                    acc_a += sa;
                }
            }
            constexpr float kInv16 = 1.0f / 16.0f;
            const float pr = acc_r * kInv16;
            const float pg = acc_g * kInv16;
            const float pb = acc_b * kInv16;
            const float pa = acc_a * kInv16;
            const size_t off = static_cast<size_t>((py * kSz + px_i) * 4);
            if (pa > 1e-4f) {
                const float scale = 255.0f / pa;
                cache.px[off + 0] = static_cast<uint8_t>(std::clamp(std::lround(pr * scale), 0L, 255L));
                cache.px[off + 1] = static_cast<uint8_t>(std::clamp(std::lround(pg * scale), 0L, 255L));
                cache.px[off + 2] = static_cast<uint8_t>(std::clamp(std::lround(pb * scale), 0L, 255L));
                cache.px[off + 3] = static_cast<uint8_t>(std::clamp(std::lround(pa * 255.0f), 0L, 255L));
            } else {
                cache.px[off + 0] = cache.px[off + 1] = cache.px[off + 2] = cache.px[off + 3] = 0u;
            }
        }
    }
    cache.revision = 1u;
    cache.ready = true;
    return cache;
}

bool is_hex_char(char ch) noexcept {
    return (ch >= '0' && ch <= '9') || (ch >= 'a' && ch <= 'f') || (ch >= 'A' && ch <= 'F');
}

char to_upper_hex(char ch) noexcept {
    return (ch >= 'a' && ch <= 'f') ? static_cast<char>(ch - 'a' + 'A') : ch;
}

std::string read_default_clipboard() {
#if !defined(__EMSCRIPTEN__)
    char* text = SDL_GetClipboardText();
    std::string out = text != nullptr ? std::string(text) : std::string();
    if (text != nullptr) SDL_free(text);
    return out;
#else
    return {};
#endif
}

std::string sanitize_pasted_hex(const std::string& raw) {
    std::string out;
    out.reserve(7u);
    for (const char ch : raw) {
        if (ch == '#' && out.empty()) {
            out.push_back('#');
        } else if (is_hex_char(ch)) {
            if (out.empty()) out.push_back('#');
            if (out.size() < 7u) out.push_back(to_upper_hex(ch));
        }
    }
    return out;
}

}  // namespace

std::string MapSelect3D::format_color_hex_upper(ColorRGBA c) {
    static constexpr char kHex[] = "0123456789ABCDEF";
    std::string out(7u, '#');
    out[1] = kHex[(c.r >> 4u) & 0x0Fu];
    out[2] = kHex[c.r & 0x0Fu];
    out[3] = kHex[(c.g >> 4u) & 0x0Fu];
    out[4] = kHex[c.g & 0x0Fu];
    out[5] = kHex[(c.b >> 4u) & 0x0Fu];
    out[6] = kHex[c.b & 0x0Fu];
    return out;
}

std::string MapSelect3D::describe_active_swatch_label(uint8_t seat, const CustomTeamColors& custom) {
    const size_t idx = static_cast<size_t>(seat & 3u);
    if (!custom[idx].has_value()) {
        return std::string("Classic (") + kClassicNames[idx] + ")";
    }
    const ColorRGBA c = *custom[idx];
    for (const CustomColorSwatch& sw : kCustomColorSwatches) {
        if (same_rgb(c, sw.color)) return sw.name;
    }
    return team_colors::color_name(seat, custom);
}

std::string MapSelect3D::seat_short_badge(uint8_t seat, const CustomTeamColors& custom) {
    const size_t idx = static_cast<size_t>(seat & 3u);
    if (!custom[idx].has_value()) return kClassicShort[idx];
    const char* nm = team_colors::color_name(seat, custom);
    if (nm == nullptr || nm[0] == '\0') return kClassicShort[idx];
    if (std::strcmp(nm, "Black") == 0) return "K";
    return std::string(1u, static_cast<char>(std::toupper(static_cast<unsigned char>(nm[0]))));
}

std::string MapSelect3D::format_teams_summary_banner(uint8_t shown_teams, uint8_t active_mask,
                                                     const CustomTeamColors& custom) {
    unsigned active = 0u;
    for (uint8_t s = 0u; s < 4u; ++s) active += (active_mask >> s) & 1u;
    if (active < 3u) return "Need 3+ active seats for teams";
    if (shown_teams == 0u) return {};

    std::vector<uint8_t> t1;
    std::vector<uint8_t> t2;
    for (uint8_t s = 0u; s < 4u; ++s) {
        if (((active_mask >> s) & 1u) == 0u) continue;
        const uint8_t st = sim::seat_team_at(shown_teams, s);
        if (st == sim::kSeatTeam1) t1.push_back(s);
        else if (st == sim::kSeatTeam2) t2.push_back(s);
    }

    auto seat_label = [&](uint8_t s) -> std::string {
        return std::string(team_colors::color_name(s, custom));
    };
    auto pair_str = [&](const std::vector<uint8_t>& v) -> std::string {
        return seat_label(v[0]) + " + " + seat_label(v[1]);
    };

    if (t1.size() == 2u && t2.size() == 2u) {
        return "2v2 active: Team 1 (" + pair_str(t1) + ") vs Team 2 (" + pair_str(t2) + ")";
    }
    if (t1.size() == 2u || t2.size() == 2u) {
        const std::vector<uint8_t>& p = (t1.size() == 2u) ? t1 : t2;
        const std::string tname = (t1.size() == 2u) ? "Team 1" : "Team 2";
        std::vector<uint8_t> solos;
        for (uint8_t s = 0u; s < 4u; ++s) {
            if (((active_mask >> s) & 1u) != 0u && s != p[0] && s != p[1]) solos.push_back(s);
        }
        std::string out = (solos.size() >= 2u ? "2v1v1 active: " : "2v1 active: ") +
                          tname + " (" + pair_str(p) + ")";
        for (const uint8_t s : solos) out += " vs " + seat_label(s);
        return out;
    }
    if (t1.size() == 1u) return "Pick 1 more for Team 1 (or plays FFA)";
    if (t2.size() == 1u) return "Pick 1 more for Team 2 (or plays FFA)";
    return {};
}

void MapSelect3D::draw_lock_icon(IRenderer& renderer, int32_t x, int32_t y, ColorRGBA color) {
    // 7x8 crisp pixel padlock (shackle + body + keyhole).
    renderer.fill_rect(x + 2, y, 3, 1, color);
    renderer.fill_rect(x + 1, y + 1, 1, 2, color);
    renderer.fill_rect(x + 5, y + 1, 1, 2, color);
    renderer.fill_rect(x, y + 3, 7, 5, color);
    renderer.fill_rect(x + 3, y + 5, 1, 2, ColorRGBA{12, 16, 22, 235});
}

void MapSelect3D::draw_palette_button(IRenderer& renderer, const LayoutRect& r, uint8_t seat,
                                      const CustomTeamColors& custom, bool active, bool hovered, bool pressed) {
    if (r.w <= 4 || r.h <= 4) return;
    const size_t idx = static_cast<size_t>(seat & 3u);
    const bool has_custom = custom[idx].has_value();
    const ColorRGBA seat_accent = team_colors::accent(seat, custom);

    ColorRGBA bg = ColorRGBA{18, 25, 34, 226};
    ColorRGBA bd = has_custom ? with_alpha(seat_accent, 210) : ColorRGBA{140, 158, 178, 86};
    if (pressed) {
        bg = ColorRGBA{11, 16, 22, 245};
        bd = kGold;
    } else if (active) {
        bg = ColorRGBA{38, 32, 18, 238};
        bd = kGold;
    } else if (hovered) {
        bg = ColorRGBA{28, 38, 50, 238};
        bd = with_alpha(kGold, 210);
    }
    if (active) {
        renderer.fill_rect(r.x - 1, r.y - 1, r.w + 2, r.h + 2, with_alpha(kGold, 72));
    }
    renderer.fill_rect(r.x, r.y, r.w, r.h, bg);
    renderer.draw_rect(r.x, r.y, r.w, r.h, bd);

    // Crisp 64x64 4x4-supersampled artist's painter's palette icon drawn via linear-filtered HiDPI path.
    const ColorRGBA disc = (active || hovered) ? ColorRGBA{228, 234, 242, 246} : ColorRGBA{190, 200, 214, 232};
    const ColorRGBA dab0 = has_custom ? seat_accent : ColorRGBA{56, 208, 118, 255};
    const PaletteIconBitmap& icon = palette_icon_rgba(idx, disc, dab0);
    const int32_t icon_sz = std::max(8, std::min(16, std::min(r.w - 4, r.h - 4)));
    const int32_t ix = r.x + (r.w - icon_sz) / 2;
    const int32_t iy = r.y + (r.h - icon_sz) / 2 + (pressed ? 1 : 0);
    renderer.draw_rgba_scaled_blended(ix, iy, icon_sz, icon_sz, 64, 64, icon.px.data(),
                                      icon.revision, kSlotPaletteIconBase + static_cast<uint32_t>(idx));
}

void MapSelect3D::sync_picker_hsv_from_color(ColorRGBA color, bool keep_hue_if_gray) noexcept {
    rgb_to_hsv(color, picker_hue_, picker_sat_, picker_val_, keep_hue_if_gray);
}

void MapSelect3D::sync_picker_hsv_from_seat(uint8_t seat, bool keep_hue_if_gray) noexcept {
    const size_t si = static_cast<size_t>(seat & 3u);
    const ColorRGBA base = custom_colors_[si].has_value() ? *custom_colors_[si] : kClassicColors[si];
    sync_picker_hsv_from_color(base, keep_hue_if_gray);
}

void MapSelect3D::apply_picker_sv_at(int32_t x, int32_t y, const ColorPopoverLayout& pop) {
    if (!is_color_popover_open() || pop.sv_box.w <= 1 || pop.sv_box.h <= 1) return;
    const float s = std::clamp(static_cast<float>(x - pop.sv_box.x) / static_cast<float>(pop.sv_box.w - 1), 0.0f, 1.0f);
    const float v = std::clamp(1.0f - static_cast<float>(y - pop.sv_box.y) / static_cast<float>(pop.sv_box.h - 1), 0.0f, 1.0f);
    picker_sat_ = s;
    picker_val_ = v;

    const size_t si = static_cast<size_t>(color_popover_seat_);
    const ColorRGBA rgb = hsv_to_rgb(picker_hue_, picker_sat_, picker_val_);
    const bool changed = !custom_colors_[si].has_value() || !same_rgb(*custom_colors_[si], rgb);
    custom_colors_[si] = rgb;
    color_hex_input_ = format_color_hex_upper(rgb);
    color_hex_select_all_ = false;
    color_hex_invalid_ = false;
    if (changed) {
        custom_colors_dirty_ = true;
        picker_drag_changed_ = true;
    }
}

void MapSelect3D::apply_picker_hue_at(int32_t x, const ColorPopoverLayout& pop) {
    if (!is_color_popover_open() || pop.hue_bar.w <= 1) return;
    const float u = std::clamp(static_cast<float>(x - pop.hue_bar.x) / static_cast<float>(pop.hue_bar.w - 1), 0.0f, 1.0f);
    picker_hue_ = u * 360.0f;

    const size_t si = static_cast<size_t>(color_popover_seat_);
    const ColorRGBA rgb = hsv_to_rgb(picker_hue_, picker_sat_, picker_val_);
    const bool changed = !custom_colors_[si].has_value() || !same_rgb(*custom_colors_[si], rgb);
    custom_colors_[si] = rgb;
    color_hex_input_ = format_color_hex_upper(rgb);
    color_hex_select_all_ = false;
    color_hex_invalid_ = false;
    if (changed) {
        custom_colors_dirty_ = true;
        picker_drag_changed_ = true;
    }
}

void MapSelect3D::set_custom_colors(const CustomTeamColors& colors) noexcept {
    custom_colors_ = colors;
    if (is_color_popover_open() && focus_ != Focus::ColorHex &&
        pressed_.kind != HitKind::PopoverSvBox && pressed_.kind != HitKind::PopoverHueBar) {
        const uint8_t seat = static_cast<uint8_t>(color_popover_seat_);
        color_hex_input_ = custom_colors_[seat].has_value()
            ? format_color_hex_upper(*custom_colors_[seat])
            : std::string(kClassicHexUpper[seat]);
        color_hex_invalid_ = false;
        sync_picker_hsv_from_seat(seat, false);
    }
}

bool MapSelect3D::can_edit_custom_colors() const noexcept {
    return !locked_ && !lobby_meta_.starting && (!room_.networked || room_.is_host || room_.leader);
}

void MapSelect3D::close_color_popover() noexcept {
    color_popover_seat_ = -1;
    color_hex_select_all_ = false;
    color_hex_invalid_ = false;
    picker_drag_changed_ = false;
    if (focus_ == Focus::ColorHex) focus_ = Focus::None;
}

void MapSelect3D::open_color_popover(uint8_t seat) {
    if (seat >= 4u || !can_edit_custom_colors()) return;
    lighting_menu_open_ = false;
    color_popover_seat_ = static_cast<int32_t>(seat);
    color_hex_input_ = custom_colors_[seat].has_value()
        ? format_color_hex_upper(*custom_colors_[seat])
        : std::string(kClassicHexUpper[seat]);
    color_hex_select_all_ = false;
    color_hex_invalid_ = false;
    picker_drag_changed_ = false;
    sync_picker_hsv_from_seat(seat, false);
    if (focus_ != Focus::ColorHex) focus_ = Focus::None;
}

ColorPopoverLayout MapSelect3D::compute_color_popover_layout(const MapSelect3DLayout& lay, uint8_t seat) const noexcept {
    ColorPopoverLayout pop{};
    const size_t si = static_cast<size_t>(seat & 3u);
    const int32_t sw_w = 44;
    const int32_t sw_h = 22;
    const int32_t sw_gap = 6;
    const int32_t grid_w = 4 * sw_w + 3 * sw_gap;  // 194
    const int32_t pop_w = grid_w + 28;             // 222

    const int32_t min_y = lay.header_bar.bottom() + 6;
    const int32_t avail_h = std::max(240, lay.canvas.h - min_y - 12);
    // Fixed non-SV chrome height = 224 px; SV square gets full 116 px on >= 540p (pop_h = 340 px).
    const int32_t sv_h = std::clamp(avail_h - 224, 56, 116);
    const int32_t pop_h = 224 + sv_h;

    int32_t px = lay.right_card.x - pop_w - 8;
    if (px < 12) px = std::max(12, lay.canvas.w - pop_w - 12);
    const int32_t max_y = std::max(min_y, lay.canvas.h - pop_h - 12);
    const int32_t py = std::clamp(lay.seat_rows[si].y - 6, min_y, max_y);

    pop.card = LayoutRect{px, py, pop_w, pop_h};
    pop.btn_close = LayoutRect{pop.card.right() - 26, py + 8, 18, 18};

    const int32_t grid_x = px + (pop_w - grid_w) / 2;
    pop.sv_box = LayoutRect{grid_x, py + 32, grid_w, sv_h};
    pop.hue_bar = LayoutRect{grid_x, pop.sv_box.bottom() + 8, grid_w, 14};

    const int32_t grid_y = pop.hue_bar.bottom() + 22;
    for (int i = 0; i < 8; ++i) {
        const int col = i % 4;
        const int row = i / 4;
        pop.swatches[static_cast<size_t>(i)] = LayoutRect{
            grid_x + col * (sw_w + sw_gap),
            grid_y + row * (sw_h + sw_gap),
            sw_w,
            sw_h,
        };
    }

    const int32_t sw_bottom = grid_y + 2 * sw_h + sw_gap;
    const int32_t hex_y = sw_bottom + 22;
    pop.preview_swatch = LayoutRect{grid_x, hex_y, 24, 24};
    pop.hex_input = LayoutRect{pop.preview_swatch.right() + 6, hex_y, grid_w - 30, 24};
    pop.btn_reset = LayoutRect{grid_x, hex_y + 38, grid_w, 26};
    return pop;
}

MapSelect3D::HitTarget MapSelect3D::hit_test_color_popover(int32_t x, int32_t y,
                                                           const MapSelect3DLayout& lay) const noexcept {
    if (!is_color_popover_open()) return HitTarget{};
    const ColorPopoverLayout pop = compute_color_popover_layout(lay, static_cast<uint8_t>(color_popover_seat_));
    if (pop.btn_close.contains(x, y)) return HitTarget{HitKind::PopoverClose, -1, -1};
    if (pop.sv_box.contains(x, y)) return HitTarget{HitKind::PopoverSvBox, -1, -1};
    // Allow 2px vertical grace around the Hue bar to match its thumb overhang cleanly.
    const LayoutRect hue_hit{pop.hue_bar.x - 2, pop.hue_bar.y - 2, pop.hue_bar.w + 4, pop.hue_bar.h + 4};
    if (hue_hit.contains(x, y)) return HitTarget{HitKind::PopoverHueBar, -1, -1};
    for (int i = 0; i < 8; ++i) {
        if (pop.swatches[static_cast<size_t>(i)].contains(x, y)) {
            return HitTarget{HitKind::PopoverSwatch, -1, i};
        }
    }
    if (pop.hex_input.contains(x, y)) return HitTarget{HitKind::PopoverHexInput, -1, -1};
    if (pop.btn_reset.contains(x, y)) return HitTarget{HitKind::PopoverReset, -1, -1};
    if (pop.card.contains(x, y)) return HitTarget{HitKind::PopoverBody, -1, -1};
    return HitTarget{};
}

bool MapSelect3D::apply_popover_hex_text(bool strict_commit, bool& changed_out) {
    changed_out = false;
    if (!is_color_popover_open()) return false;
    ColorRGBA parsed{};
    if (!team_colors::detail::parse_hex_rgb(color_hex_input_, parsed)) {
        if (strict_commit) color_hex_invalid_ = true;
        return false;
    }
    color_hex_invalid_ = false;
    const size_t si = static_cast<size_t>(color_popover_seat_);
    if (!custom_colors_[si].has_value() || !same_rgb(*custom_colors_[si], parsed)) {
        custom_colors_[si] = parsed;
        changed_out = true;
    }
    sync_picker_hsv_from_color(parsed, true);
    if (strict_commit) {
        color_hex_input_ = format_color_hex_upper(parsed);
    }
    return true;
}

bool MapSelect3D::handle_color_popover_mouse_move(int32_t x, int32_t y, const MapSelect3DLayout& lay) {
    if (!is_color_popover_open()) return false;
    if (pressed_.kind != HitKind::PopoverSvBox && pressed_.kind != HitKind::PopoverHueBar) {
        return false;
    }
    const ColorPopoverLayout pop = compute_color_popover_layout(lay, static_cast<uint8_t>(color_popover_seat_));
    if (pressed_.kind == HitKind::PopoverSvBox) {
        apply_picker_sv_at(x, y, pop);
    } else {
        apply_picker_hue_at(x, pop);
    }
    hovered_ = pressed_;
    return true;
}

bool MapSelect3D::handle_color_popover_mouse_down(int32_t x, int32_t y, const MapSelect3DLayout& lay) {
    if (!is_color_popover_open()) return false;
    const HitTarget pop_hit = hit_test_color_popover(x, y, lay);
    if (pop_hit.kind != HitKind::None) {
        hovered_ = pop_hit;
        pressed_ = pop_hit;
        if (pop_hit.kind == HitKind::PopoverHexInput) {
            const bool already_focused = (focus_ == Focus::ColorHex);
            focus_ = Focus::ColorHex;
            color_hex_select_all_ = !already_focused;
        } else {
            focus_ = Focus::None;
            color_hex_select_all_ = false;
        }
        if (pop_hit.kind == HitKind::PopoverSvBox || pop_hit.kind == HitKind::PopoverHueBar) {
            picker_drag_changed_ = false;
            const ColorPopoverLayout pop = compute_color_popover_layout(lay, static_cast<uint8_t>(color_popover_seat_));
            if (pop_hit.kind == HitKind::PopoverSvBox) {
                apply_picker_sv_at(x, y, pop);
            } else {
                apply_picker_hue_at(x, pop);
            }
        }
        return true;
    }
    // Clicking any seat's palette button lets on_mouse_up toggle closed or switch directly to that seat.
    if (can_edit_custom_colors()) {
        for (int i = 0; i < 4; ++i) {
            if (lay.seat_palette_btns[static_cast<size_t>(i)].contains(x, y)) {
                hovered_ = HitTarget{HitKind::SeatPaletteBtn, i, -1};
                pressed_ = hovered_;
                focus_ = Focus::None;
                color_hex_select_all_ = false;
                return true;
            }
        }
    }
    // Click outside dismisses the popover and swallows that click cleanly.
    close_color_popover();
    pressed_ = HitTarget{};
    hovered_ = hit_test(x, y, lay);
    return true;
}

bool MapSelect3D::handle_color_popover_drag_end(const HitTarget& was, int32_t x, int32_t y,
                                                const MapSelect3DLayout& lay, MapSelect3DAction& out_act) {
    if (!is_color_popover_open()) return false;
    if (was.kind != HitKind::PopoverSvBox && was.kind != HitKind::PopoverHueBar) return false;
    const uint8_t seat = static_cast<uint8_t>(color_popover_seat_);
    const ColorPopoverLayout pop = compute_color_popover_layout(lay, seat);
    if (was.kind == HitKind::PopoverSvBox) {
        apply_picker_sv_at(x, y, pop);
    } else {
        apply_picker_hue_at(x, pop);
    }
    if (picker_drag_changed_ || custom_colors_dirty_) {
        picker_drag_changed_ = false;
        custom_colors_dirty_ = false;
        out_act.kind = MapSelect3DActionKind::CustomColorsChanged;
        out_act.seat = seat;
        if (custom_colors_[seat].has_value()) {
            out_act.text = format_color_hex_upper(*custom_colors_[seat]);
        }
    }
    return true;
}

bool MapSelect3D::handle_color_popover_mouse_up(const HitTarget& now, MapSelect3DAction& out_act) {
    if (now.kind == HitKind::SeatPaletteBtn) {
        if (!can_edit_custom_colors() || now.row_index < 0 || now.row_index >= 4) return true;
        if (color_popover_seat_ == now.row_index) {
            close_color_popover();
        } else {
            open_color_popover(static_cast<uint8_t>(now.row_index));
        }
        return true;
    }
    if (!is_color_popover_open()) return false;
    const uint8_t seat = static_cast<uint8_t>(color_popover_seat_);
    switch (now.kind) {
        case HitKind::PopoverClose:
            close_color_popover();
            return true;
        case HitKind::PopoverSwatch:
            if (now.sub_index >= 0 && now.sub_index < 8) {
                const CustomColorSwatch& sw = kCustomColorSwatches[static_cast<size_t>(now.sub_index)];
                custom_colors_[seat] = sw.color;
                color_hex_input_ = sw.hex;
                color_hex_select_all_ = false;
                color_hex_invalid_ = false;
                custom_colors_dirty_ = false;
                picker_drag_changed_ = false;
                sync_picker_hsv_from_color(sw.color, false);
                out_act.kind = MapSelect3DActionKind::CustomColorsChanged;
                out_act.seat = seat;
                out_act.text = sw.hex;
            }
            return true;
        case HitKind::PopoverReset: {
            const bool had_override = custom_colors_[seat].has_value();
            custom_colors_[seat].reset();
            custom_colors_dirty_ = false;
            picker_drag_changed_ = false;
            sync_picker_hsv_from_seat(seat, false);
            close_color_popover();
            if (had_override) {
                out_act.kind = MapSelect3DActionKind::CustomColorsChanged;
                out_act.seat = seat;
            }
            return true;
        }
        case HitKind::PopoverSvBox:
        case HitKind::PopoverHueBar:
        case HitKind::PopoverHexInput:
        case HitKind::PopoverBody:
            return true;
        default:
            return false;
    }
}

bool MapSelect3D::handle_color_popover_key(SDL_Keycode key, uint16_t modifiers, bool repeat,
                                           MapSelect3DAction& out_act) {
    if (!is_color_popover_open()) return false;
    const bool accel = (modifiers & (SDL_KMOD_CTRL | SDL_KMOD_GUI)) != 0;
    if (!repeat && key == SDLK_ESCAPE) {
        close_color_popover();
        return true;
    }
    if (focus_ != Focus::ColorHex) return false;

    const uint8_t seat = static_cast<uint8_t>(color_popover_seat_);
    if (accel && key == SDLK_A) {
        color_hex_select_all_ = true;
        return true;
    }
    if (accel && key == SDLK_V) {
        const std::string clip = clipboard_get_ ? clipboard_get_() : read_default_clipboard();
        const std::string clean = sanitize_pasted_hex(clip);
        if (!clean.empty()) {
            color_hex_input_ = clean;
            color_hex_select_all_ = false;
            bool changed = false;
            const bool valid = apply_popover_hex_text(true, changed);
            color_hex_invalid_ = !valid;
            if (valid && changed) {
                custom_colors_dirty_ = false;
                out_act.kind = MapSelect3DActionKind::CustomColorsChanged;
                out_act.seat = seat;
                out_act.text = color_hex_input_;
            }
        }
        return true;
    }
    if (key == SDLK_BACKSPACE) {
        if (accel || color_hex_select_all_) {
            color_hex_input_ = "#";
            color_hex_select_all_ = false;
        } else if (!color_hex_input_.empty()) {
            color_hex_input_.pop_back();
        }
        ColorRGBA probe{};
        color_hex_invalid_ = !color_hex_input_.empty() && color_hex_input_ != "#" &&
                             !team_colors::detail::parse_hex_rgb(color_hex_input_, probe);
        return true;
    }
    if (!repeat && (key == SDLK_RETURN || key == SDLK_KP_ENTER)) {
        color_hex_select_all_ = false;
        bool changed = false;
        if (apply_popover_hex_text(true, changed)) {
            focus_ = Focus::None;
            if (changed || custom_colors_dirty_) {
                custom_colors_dirty_ = false;
                out_act.kind = MapSelect3DActionKind::CustomColorsChanged;
                out_act.seat = seat;
                out_act.text = color_hex_input_;
            }
        }
        return true;
    }
    return true;
}

bool MapSelect3D::handle_color_popover_text(const std::string& text) {
    if (!is_color_popover_open() || focus_ != Focus::ColorHex) return false;
    bool mutated = false;
    for (const char ch : text) {
        if (ch == '#') {
            if (color_hex_select_all_ || color_hex_input_.empty()) {
                color_hex_input_ = "#";
                color_hex_select_all_ = false;
                mutated = true;
            }
            continue;
        }
        if (!is_hex_char(ch)) continue;
        if (color_hex_select_all_) {
            color_hex_input_ = "#";
            color_hex_select_all_ = false;
        }
        const size_t max_len = (!color_hex_input_.empty() && color_hex_input_[0] == '#') ? 7u : 6u;
        if (color_hex_input_.size() < max_len) {
            color_hex_input_.push_back(to_upper_hex(ch));
            mutated = true;
        }
    }
    if (mutated) {
        bool changed = false;
        if (apply_popover_hex_text(false, changed)) {
            if (changed) custom_colors_dirty_ = true;
            color_hex_invalid_ = false;
        } else {
            color_hex_invalid_ = false;  // still mid-typing; only flag invalid on Enter or bad length
        }
    }
    return true;
}

void MapSelect3D::render_color_popover(IRenderer& renderer, const MapSelect3DLayout& lay, bool caret_on) const {
    if (!is_color_popover_open() || !can_edit_custom_colors()) return;
    const uint8_t seat = static_cast<uint8_t>(color_popover_seat_);
    const ColorPopoverLayout pop = compute_color_popover_layout(lay, seat);

    // Subtle connector line anchoring the popover to the open seat's row.
    const int32_t link_y = lay.seat_rows[seat].y + lay.seat_rows[seat].h / 2;
    if (link_y >= pop.card.y + 8 && link_y <= pop.card.bottom() - 8 && lay.right_card.x > pop.card.right()) {
        renderer.fill_rect(pop.card.right(), link_y, lay.right_card.x - pop.card.right(), 1, with_alpha(kGold, 165));
    }

    // Drop shadow + dark-glass gold-framed popover card.
    renderer.fill_rect(pop.card.x - 3, pop.card.y - 3, pop.card.w + 6, pop.card.h + 6, ColorRGBA{3, 5, 8, 170});
    renderer.fill_rect(pop.card.x - 1, pop.card.y - 1, pop.card.w + 2, pop.card.h + 2, with_alpha(kGold, 56));
    renderer.fill_rect(pop.card.x, pop.card.y, pop.card.w, pop.card.h, ColorRGBA{12, 17, 23, 246});
    renderer.draw_rect(pop.card.x, pop.card.y, pop.card.w, pop.card.h, with_alpha(kGold, 185));
    renderer.fill_rect(pop.card.x + 1, pop.card.y + 1, pop.card.w - 2, 1, ColorRGBA{255, 255, 255, 36});

    // Title: "<ClassicName> Colony Color" + close button [x].
    const std::string title = std::string(kClassicNames[seat]) + " Colony Color";
    const int32_t title_max_w = std::max(40, pop.btn_close.x - (pop.card.x + 16));
    renderer.draw_text_squeezed(title, pop.card.x + 12, pop.card.y + 10, kTextPrimary, FontSize::Px12, title_max_w);

    const bool close_hov = (hovered_.kind == HitKind::PopoverClose);
    const bool close_prs = (pressed_.kind == HitKind::PopoverClose);
    renderer.fill_rect(pop.btn_close.x, pop.btn_close.y, pop.btn_close.w, pop.btn_close.h,
                       close_prs ? ColorRGBA{12, 17, 22, 245} : (close_hov ? ColorRGBA{46, 28, 32, 238} : ColorRGBA{20, 28, 36, 220}));
    renderer.draw_rect(pop.btn_close.x, pop.btn_close.y, pop.btn_close.w, pop.btn_close.h,
                       close_hov ? ColorRGBA{236, 108, 108, 225} : ColorRGBA{140, 158, 178, 86});
    const int32_t xw = renderer.get_text_width("\xC3\x97", FontSize::Px12);
    renderer.draw_text("\xC3\x97", pop.btn_close.x + (pop.btn_close.w - xw) / 2,
                       pop.btn_close.y + (pop.btn_close.h - font_cell_height(FontSize::Px12)) / 2,
                       close_hov ? ColorRGBA{255, 220, 220, 255} : kTextSecondary, FontSize::Px12);

    // 1. 2D Saturation / Value gradient square (128x128 cached RGBA texture + dual-ring circular cursor).
    {
        const bool sv_active = (pressed_.kind == HitKind::PopoverSvBox || hovered_.kind == HitKind::PopoverSvBox);
        const SvSquareTexture& sv_tex = sv_square_texture(picker_hue_);
        renderer.fill_rect(pop.sv_box.x - 1, pop.sv_box.y - 1, pop.sv_box.w + 2, pop.sv_box.h + 2,
                           ColorRGBA{5, 8, 12, 235});
        renderer.draw_rgba_scaled_blended(pop.sv_box.x, pop.sv_box.y, pop.sv_box.w, pop.sv_box.h,
                                          128, 128, sv_tex.px.data(), sv_tex.revision, kSlotColorPickerSv);
        renderer.draw_rect(pop.sv_box.x - 1, pop.sv_box.y - 1, pop.sv_box.w + 2, pop.sv_box.h + 2,
                           sv_active ? with_alpha(kGold, 210) : ColorRGBA{148, 166, 186, 98});

        const int32_t cx = pop.sv_box.x + static_cast<int32_t>(
            std::lround(std::clamp(picker_sat_, 0.0f, 1.0f) * static_cast<float>(std::max(1, pop.sv_box.w - 1))));
        const int32_t cy = pop.sv_box.y + static_cast<int32_t>(
            std::lround((1.0f - std::clamp(picker_val_, 0.0f, 1.0f)) * static_cast<float>(std::max(1, pop.sv_box.h - 1))));
        const SvCursorRingTexture& ring_tex = sv_cursor_ring_texture();
        renderer.draw_rgba_scaled_blended(cx - 6, cy - 6, 12, 12, 48, 48,
                                          ring_tex.px.data(), ring_tex.revision, kSlotColorPickerRing);
    }

    // 2. Horizontal Rainbow Hue bar (128x16 static RGBA texture + crisp vertical thumb indicator).
    {
        const bool hue_active = (pressed_.kind == HitKind::PopoverHueBar || hovered_.kind == HitKind::PopoverHueBar);
        const HueBarTexture& hue_tex = hue_bar_texture();
        renderer.fill_rect(pop.hue_bar.x - 1, pop.hue_bar.y - 1, pop.hue_bar.w + 2, pop.hue_bar.h + 2,
                           ColorRGBA{5, 8, 12, 235});
        renderer.draw_rgba_scaled_blended(pop.hue_bar.x, pop.hue_bar.y, pop.hue_bar.w, pop.hue_bar.h,
                                          128, 16, hue_tex.px.data(), hue_tex.revision, kSlotColorPickerHue);
        renderer.draw_rect(pop.hue_bar.x - 1, pop.hue_bar.y - 1, pop.hue_bar.w + 2, pop.hue_bar.h + 2,
                           hue_active ? with_alpha(kGold, 210) : ColorRGBA{148, 166, 186, 98});

        const float hu = std::clamp(picker_hue_ / 360.0f, 0.0f, 1.0f);
        const int32_t hx = pop.hue_bar.x + static_cast<int32_t>(
            std::lround(hu * static_cast<float>(std::max(1, pop.hue_bar.w - 1))));
        const ColorRGBA hue_pure = hsv_to_rgb(picker_hue_, 1.0f, 1.0f);
        renderer.fill_rect(hx - 5, pop.hue_bar.y - 3, 10, pop.hue_bar.h + 6, ColorRGBA{4, 7, 10, 200});
        renderer.fill_rect(hx - 4, pop.hue_bar.y - 2, 8, pop.hue_bar.h + 4, ColorRGBA{255, 255, 255, 248});
        renderer.fill_rect(hx - 3, pop.hue_bar.y - 1, 6, pop.hue_bar.h + 2, ColorRGBA{10, 14, 20, 235});
        renderer.fill_rect(hx - 2, pop.hue_bar.y, 4, pop.hue_bar.h, hue_pure);
    }

    // 3. Subtitle "Colony Palette" + 2x4 quick-pick swatches.
    renderer.draw_text("Colony Palette", pop.swatches[0].x, pop.hue_bar.bottom() + 7, kTextMuted, FontSize::Px10);

    const std::optional<ColorRGBA>& cur = custom_colors_[seat];
    for (size_t i = 0u; i < 8u; ++i) {
        const LayoutRect& sr = pop.swatches[i];
        const CustomColorSwatch& sw = kCustomColorSwatches[i];
        const bool is_sel = cur.has_value() && same_rgb(*cur, sw.color);
        const bool is_hov = (hovered_.kind == HitKind::PopoverSwatch && hovered_.sub_index == static_cast<int32_t>(i));
        const bool is_prs = (pressed_.kind == HitKind::PopoverSwatch && pressed_.sub_index == static_cast<int32_t>(i));
        if (is_sel) {
            renderer.fill_rect(sr.x - 2, sr.y - 2, sr.w + 4, sr.h + 4, with_alpha(kGold, 110));
        }
        renderer.fill_rect(sr.x, sr.y, sr.w, sr.h, sw.color);
        renderer.fill_rect(sr.x + 2, sr.y + 2, sr.w - 4, 2, ColorRGBA{255, 255, 255, 58});
        const ColorRGBA bd = is_sel ? kGold
                           : (is_prs ? ColorRGBA{255, 255, 255, 255}
                           : (is_hov ? ColorRGBA{255, 244, 210, 240} : ColorRGBA{255, 255, 255, 52}));
        renderer.draw_rect(sr.x, sr.y, sr.w, sr.h, bd);
        if (is_sel) {
            HubChatPanel3D::draw_checkmark_icon(renderer, sr.x + (sr.w - 9) / 2, sr.y + (sr.h - 8) / 2,
                                                ColorRGBA{255, 255, 255, 255});
        }
    }

    // 4. Active color label ("Active: Royal Purple" or "Active: Classic (Green)").
    const int32_t act_y = pop.swatches[7].bottom() + 6;
    const std::string prefix = "Active: ";
    renderer.draw_text(prefix, pop.swatches[0].x, act_y, kTextMuted, FontSize::Px10);
    const int32_t pre_w = renderer.get_text_width(prefix, FontSize::Px10);
    const std::string active_lbl = describe_active_swatch_label(seat, custom_colors_);
    const ColorRGBA lbl_col = cur.has_value() ? team_colors::accent(seat, custom_colors_) : kTextSecondary;
    renderer.draw_text_squeezed(active_lbl, pop.swatches[0].x + pre_w, act_y, lbl_col, FontSize::Px10,
                                std::max(32, pop.card.right() - 14 - (pop.swatches[0].x + pre_w)));

    // 5. Live preview swatch + editable #RRGGBB hex text field.
    const ColorRGBA preview_col = cur.has_value() ? *cur : team_colors::accent(seat);
    renderer.fill_rect(pop.preview_swatch.x, pop.preview_swatch.y, pop.preview_swatch.w, pop.preview_swatch.h, preview_col);
    renderer.draw_rect(pop.preview_swatch.x, pop.preview_swatch.y, pop.preview_swatch.w, pop.preview_swatch.h,
                       ColorRGBA{255, 255, 255, 140});

    const bool hex_focused = (focus_ == Focus::ColorHex);
    const ColorRGBA hex_bd = color_hex_invalid_ ? ColorRGBA{234, 88, 92, 235}
                           : (hex_focused ? kEmeraldRim : ColorRGBA{140, 158, 178, 90});
    renderer.fill_rect(pop.hex_input.x, pop.hex_input.y, pop.hex_input.w, pop.hex_input.h, ColorRGBA{8, 12, 17, 240});
    renderer.draw_rect(pop.hex_input.x, pop.hex_input.y, pop.hex_input.w, pop.hex_input.h, hex_bd);

    const int32_t hex_tag_w = renderer.get_text_width("HEX", FontSize::Px10);
    const int32_t hex_tag_x = pop.hex_input.right() - hex_tag_w - 6;
    renderer.draw_text("HEX", hex_tag_x, pop.hex_input.y + (pop.hex_input.h - font_cell_height(FontSize::Px10)) / 2,
                       kTextMuted, FontSize::Px10);

    const int32_t hex_max_w = std::max(32, hex_tag_x - (pop.hex_input.x + 12));
    const int32_t hex_ty = pop.hex_input.y + (pop.hex_input.h - font_cell_height(FontSize::Px12)) / 2;
    if (hex_focused && color_hex_select_all_ && !color_hex_input_.empty()) {
        const int32_t sel_w = std::min(hex_max_w, renderer.get_text_width(color_hex_input_, FontSize::Px12) + 4);
        renderer.fill_rect(pop.hex_input.x + 6, pop.hex_input.y + 4, sel_w, pop.hex_input.h - 8, ColorRGBA{36, 128, 80, 130});
    }
    const std::string shown_hex = color_hex_input_ + ((hex_focused && !color_hex_select_all_ && caret_on) ? "|" : "");
    renderer.draw_text_squeezed(shown_hex, pop.hex_input.x + 8, hex_ty, kTextPrimary, FontSize::Px12, hex_max_w);

    // 6. Divider + "Reset to <ClassicName>" button with classic colony dot.
    renderer.fill_rect(pop.btn_reset.x, pop.btn_reset.y - 7, pop.btn_reset.w, 1, ColorRGBA{148, 166, 186, 46});
    const bool rst_hov = (hovered_.kind == HitKind::PopoverReset);
    const bool rst_prs = (pressed_.kind == HitKind::PopoverReset);
    const ColorRGBA rst_bg = rst_prs ? ColorRGBA{11, 16, 22, 245}
                           : (rst_hov ? ColorRGBA{30, 42, 54, 238} : ColorRGBA{20, 28, 36, 224});
    const ColorRGBA rst_bd = rst_hov ? with_alpha(kEmeraldRim, 195) : ColorRGBA{140, 158, 178, 86};
    renderer.fill_rect(pop.btn_reset.x, pop.btn_reset.y, pop.btn_reset.w, pop.btn_reset.h, rst_bg);
    renderer.draw_rect(pop.btn_reset.x, pop.btn_reset.y, pop.btn_reset.w, pop.btn_reset.h, rst_bd);

    const std::string rst_lbl = std::string("Reset to ") + kClassicNames[seat];
    const int32_t rlw = std::min(pop.btn_reset.w - 24, renderer.get_text_width(rst_lbl, FontSize::Px12));
    const int32_t total_w = 12 + rlw;
    const int32_t rx = pop.btn_reset.x + (pop.btn_reset.w - total_w) / 2;
    const int32_t rcy = pop.btn_reset.y + pop.btn_reset.h / 2 + (rst_prs ? 1 : 0);
    const ColorRGBA classic_dot = team_colors::accent(seat);
    renderer.fill_rect(rx, rcy - 3, 6, 6, classic_dot);
    renderer.fill_rect(rx + 1, rcy - 4, 4, 8, classic_dot);
    renderer.draw_text_squeezed(rst_lbl, rx + 12,
                                pop.btn_reset.y + (pop.btn_reset.h - font_cell_height(FontSize::Px12)) / 2 + (rst_prs ? 1 : 0),
                                rst_hov ? ColorRGBA{255, 255, 255, 255} : kTextPrimary, FontSize::Px12, pop.btn_reset.w - 24);
}

}  // namespace ants::app::ui_3d
