#pragma once

#include "ants_app/renderer.hpp"
#include "ants_app/screen_layout.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>

namespace ants::app::backyard {

// Fixed texture slots, independent of widget size, state and animation. The
// underlying fill carries focus/press colors through the translucent grain.
enum class Finish : uint32_t { Slate, Cedar, Rail, Stud };

inline double noise(int x, int y) noexcept {
    uint32_t n = static_cast<uint32_t>(x) * 0x9e3779b9u + static_cast<uint32_t>(y) * 0x85ebca6bu;
    n ^= n >> 16;
    n *= 0x7feb352du;
    n ^= n >> 15;
    return static_cast<double>(n & 65535u) / 65535.0 - 0.5;
}

inline double grain(int x, int y, int sx, int sy) noexcept {
    const int i = x / sx, j = y / sy;
    const double u = static_cast<double>(x % sx) / sx, v = static_cast<double>(y % sy) / sy;
    const double a = noise(i, j) * (1 - u) + noise(i + 1, j) * u;
    const double b = noise(i, j + 1) * (1 - u) + noise(i + 1, j + 1) * u;
    return a * (1 - v) + b * v;
}

inline uint8_t channel(double v) noexcept {
    return static_cast<uint8_t>(std::clamp(v, 0.0, 255.0));
}

inline assets::ColorRGBA texel(Finish finish, int x, int y, int w, int h) noexcept {
    const double grit = noise(x, y);
    if (finish == Finish::Stud) {
        const double u = (x - 15.5) / 16, v = (y - 15.5) / 16;
        const double d = u * u + v * v;
        if (d > 0.60) return {23, 12, 5, channel(900 * (1 - d))};
        const double spot = (u + 0.24) * (u + 0.24) + (v + 0.32) * (v + 0.32);
        const double l = 154 - 65 * u - 98 * v + 120 * std::max(0.0, 1 - spot * 14) + 38 * grit;
        return {channel(l + 34), channel(l - 9), channel(l * 0.68 - 24), 255};
    }

    const int light = std::min(x, y), shade = std::min(w - x - 1, h - y - 1);
    const int edge = std::min(light, shade);
    const double strata = grain(x, y, 31, 19);
    const double chip = grain(x, y, 6, 4);
    const double relief = 54 * grit + 40 * chip + 38 * strata;
    // Lichen gathers in broken patches along the bevel, away from copy.
    if (edge < 13 && strata * 19 + chip * 7 + grit * 4 > edge + 1) {
        return {channel(80 + relief), channel(95 + relief), channel(34 + relief * 0.55), 223};
    }
    if (edge < 3) {
        const double l = (light < shade ? (edge == 1 ? 168 : 104) : 44) + relief;
        return {channel(l + 27), channel(l), channel(l * 0.68), 225};
    }
    const double bevel = std::min(0, edge - 8) * 6.0;
    if (finish == Finish::Slate) {
        const double l = 53 + relief * 0.65 + 28 * grain(x, y, 87, 63) + bevel;
        return {channel(l), channel(l + 2), channel(l - 5), 158};
    }
    const double rings = std::sin(y * 0.78 + 5 * grain(x, y, 94, 26) + 0.6 * chip);
    const double l = 84 + 26 * grit + 46 * grain(x, y, 33, 1) + 23 * strata +
                     rings * 13 + bevel + 15 - 30.0 * y / h;
    return {channel(l + 17), channel(l * 0.76), channel(l * 0.45),
            finish == Finish::Rail ? uint8_t{206} : uint8_t{125}};
}

template<Finish F, int W, int H>
inline void stamp(IRenderer& renderer, LayoutRect r) {
    static std::array<uint8_t, static_cast<size_t>(W) * H * 4u> pixels{};
    static const bool ready = [] {
        size_t i = 0;
        for (int y = 0; y < H; ++y) {
            for (int x = 0; x < W; ++x) {
                const auto c = texel(F, x, y, W, H);
                pixels[i++] = c.r;
                pixels[i++] = c.g;
                pixels[i++] = c.b;
                pixels[i++] = c.a;
            }
        }
        return true;
    }();
    (void)ready;
    renderer.draw_rgba_scaled_blended(r.x, r.y, r.w, r.h, W, H, pixels.data(),
                                      1u, 0x359000u + static_cast<uint32_t>(F));
}

inline void stud(IRenderer& renderer, int x, int y, int diameter) {
    stamp<Finish::Stud, 32, 32>(renderer, {x - diameter / 2, y - diameter / 2, diameter, diameter});
}

inline void surface(IRenderer& renderer, LayoutRect r) {
    if (r.w < 12 || r.h < 10) return;
    if (r.h > 84) {
        stamp<Finish::Slate, 512, 384>(renderer, r);
    } else if (r.w > 420) {
        stamp<Finish::Rail, 1024, 64>(renderer, r);
    } else {
        stamp<Finish::Cedar, 320, 48>(renderer, r);
    }
}

}  // namespace ants::app::backyard
