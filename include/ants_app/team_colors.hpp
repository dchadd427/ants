#pragma once

// Custom Colony Colors (4 seats: Green=0, Red=1, Blue=2, Black=3):
// Single source of truth for CLI `--team-colors` parsing, 3D PBR chitin UBO linear color derivation,
// and 3D HUD / Tactical Minimap / Pre-Match Countdown / 3D Replay Dock accent & core palettes.
// Classic 2D fallback (`--view 2d`) never uses custom team colors and remains 100% untouched.

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <optional>
#include <string>

#include "ants_assets/asset_archive.hpp"

namespace ants::app {

using CustomTeamColors = std::array<std::optional<assets::ColorRGBA>, 4>;

namespace team_colors {

namespace detail {

inline int hex_nibble(char ch) noexcept {
    if (ch >= '0' && ch <= '9') return ch - '0';
    if (ch >= 'a' && ch <= 'f') return 10 + (ch - 'a');
    if (ch >= 'A' && ch <= 'F') return 10 + (ch - 'A');
    return -1;
}

inline uint8_t clamp_u8(int32_t v) noexcept {
    return static_cast<uint8_t>(std::clamp(v, 0, 255));
}

inline assets::ColorRGBA scale_rgb(assets::ColorRGBA c, float factor) noexcept {
    return assets::ColorRGBA{
        clamp_u8(static_cast<int32_t>(std::lround(static_cast<float>(c.r) * factor))),
        clamp_u8(static_cast<int32_t>(std::lround(static_cast<float>(c.g) * factor))),
        clamp_u8(static_cast<int32_t>(std::lround(static_cast<float>(c.b) * factor))),
        255u,
    };
}

inline assets::ColorRGBA mix_white(assets::ColorRGBA c, float t) noexcept {
    const float u = std::clamp(t, 0.0f, 1.0f);
    return assets::ColorRGBA{
        clamp_u8(static_cast<int32_t>(std::lround(static_cast<float>(c.r) + (255.0f - static_cast<float>(c.r)) * u))),
        clamp_u8(static_cast<int32_t>(std::lround(static_cast<float>(c.g) + (255.0f - static_cast<float>(c.g)) * u))),
        clamp_u8(static_cast<int32_t>(std::lround(static_cast<float>(c.b) + (255.0f - static_cast<float>(c.b)) * u))),
        255u,
    };
}

inline bool parse_hex_rgb(const std::string& token, assets::ColorRGBA& out) noexcept {
    size_t pos = 0u;
    if (!token.empty() && token[0] == '#') pos = 1u;
    if (token.size() - pos != 6u) return false;
    int nib[6] = {};
    for (size_t i = 0; i < 6u; ++i) {
        nib[i] = hex_nibble(token[pos + i]);
        if (nib[i] < 0) return false;
    }
    out = assets::ColorRGBA{
        static_cast<uint8_t>((nib[0] << 4) | nib[1]),
        static_cast<uint8_t>((nib[2] << 4) | nib[3]),
        static_cast<uint8_t>((nib[4] << 4) | nib[5]),
        255u,
    };
    return true;
}

}  // namespace detail

inline float srgb_to_linear(float c) noexcept {
    const float u = std::clamp(c, 0.0f, 1.0f);
    return (u <= 0.04045f) ? (u / 12.92f) : std::pow((u + 0.055f) / 1.055f, 2.4f);
}

/// Returns true when at least one colony seat has a custom color override.
inline bool has_overrides(const CustomTeamColors& overrides) noexcept {
    for (const auto& entry : overrides) {
        if (entry.has_value()) return true;
    }
    return false;
}

/// Packs CustomTeamColors into wire/replay format (0 = default, 0x01RRGGBB = custom RGB).
inline std::array<uint32_t, 4> pack_wire_colors(const CustomTeamColors& overrides) noexcept {
    std::array<uint32_t, 4> out{};
    for (size_t s = 0; s < 4u; ++s) {
        if (!overrides[s].has_value()) continue;
        const assets::ColorRGBA& c = *overrides[s];
        out[s] = 0x01000000u | (static_cast<uint32_t>(c.r) << 16) | (static_cast<uint32_t>(c.g) << 8) | static_cast<uint32_t>(c.b);
    }
    return out;
}

/// Unpacks wire/replay format (0 = default, 0x01RRGGBB = custom RGB) into CustomTeamColors.
inline CustomTeamColors unpack_wire_colors(const std::array<uint32_t, 4>& packed) noexcept {
    CustomTeamColors out{};
    for (size_t s = 0; s < 4u; ++s) {
        if ((packed[s] >> 24) != 1u) continue;
        out[s] = assets::ColorRGBA{
            static_cast<uint8_t>((packed[s] >> 16) & 0xFFu),
            static_cast<uint8_t>((packed[s] >> 8) & 0xFFu),
            static_cast<uint8_t>(packed[s] & 0xFFu),
            255u,
        };
    }
    return out;
}

/// Parses `--team-colors <spec>`: 1 to 4 comma-separated 6-digit RGB hex codes (optional leading `#`;
/// empty entries keep that seat's classic preset, e.g. `,,9b59b6,f5b82e` or `#22c55e,#e83a30,#9b59b6,#f5b82e`).
/// Rejects empty overall specs, more than 4 entries, or any malformed hex code cleanly.
inline bool parse_spec(const std::string& spec,
                       CustomTeamColors& out,
                       std::string* error_out = nullptr) {
    out = CustomTeamColors{};
    if (spec.empty()) {
        if (error_out != nullptr) *error_out = "needs 1 to 4 comma-separated 6-digit RGB hex colors (e.g. 9b59b6,f59e0b,,ec4899)";
        return false;
    }
    size_t seat = 0u;
    size_t start = 0u;
    while (true) {
        const size_t comma = spec.find(',', start);
        const std::string token = (comma == std::string::npos) ? spec.substr(start) : spec.substr(start, comma - start);
        if (seat >= 4u) {
            if (error_out != nullptr) *error_out = "accepts at most 4 comma-separated colony colors";
            out = CustomTeamColors{};
            return false;
        }
        if (!token.empty()) {
            assets::ColorRGBA parsed{};
            if (!detail::parse_hex_rgb(token, parsed)) {
                if (error_out != nullptr) {
                    *error_out = "invalid RGB hex color \"" + token + "\" (expected 6 hex digits like 9b59b6 or #9b59b6)";
                }
                out = CustomTeamColors{};
                return false;
            }
            out[seat] = parsed;
        }
        ++seat;
        if (comma == std::string::npos) break;
        start = comma + 1u;
    }
    return true;
}

/// Default 3D HUD bright accent color for seat 0..3 (or the seat's custom RGB color when overridden).
inline assets::ColorRGBA accent(uint8_t team, const CustomTeamColors& overrides = {}) noexcept {
    constexpr std::array<assets::ColorRGBA, 4> kDefaultAccent = {{
        assets::ColorRGBA{56, 208, 118, 255},   // 0: Green
        assets::ColorRGBA{234, 78, 86, 255},    // 1: Red
        assets::ColorRGBA{82, 152, 252, 255},   // 2: Blue
        assets::ColorRGBA{176, 184, 198, 255},  // 3: Black (obsidian-silver rim)
    }};
    const size_t idx = static_cast<size_t>(team & 3u);
    if (overrides[idx].has_value()) {
        const assets::ColorRGBA c = *overrides[idx];
        return assets::ColorRGBA{c.r, c.g, c.b, 255u};
    }
    return kDefaultAccent[idx];
}

/// Default 3D HUD inset core color for seat 0..3 (or slightly shaded custom RGB core when overridden).
inline assets::ColorRGBA core(uint8_t team, const CustomTeamColors& overrides = {}) noexcept {
    constexpr std::array<assets::ColorRGBA, 4> kDefaultCore = {{
        assets::ColorRGBA{44, 188, 102, 255},   // 0: Green
        assets::ColorRGBA{222, 62, 72, 255},    // 1: Red
        assets::ColorRGBA{66, 136, 244, 255},   // 2: Blue
        assets::ColorRGBA{54, 60, 72, 255},     // 3: Black
    }};
    const size_t idx = static_cast<size_t>(team & 3u);
    if (overrides[idx].has_value()) {
        return detail::scale_rgb(*overrides[idx], 0.88f);
    }
    return kDefaultCore[idx];
}

/// Primary Tactical Minimap fill color for seat 0..3 (exact classic modern palette when unoverridden).
inline assets::ColorRGBA minimap_fill(uint8_t team, const CustomTeamColors& overrides = {}) noexcept {
    constexpr std::array<assets::ColorRGBA, 4> kDefaultFill = {{
        assets::ColorRGBA{56, 216, 120, 255},   // 0: Green (#38D878)
        assets::ColorRGBA{242, 76, 84, 255},    // 1: Red   (#F24C54)
        assets::ColorRGBA{76, 152, 255, 255},   // 2: Blue  (#4C98FF)
        assets::ColorRGBA{30, 34, 42, 255},     // 3: Black core (#1E222A, framed with silver-slate rim)
    }};
    const size_t idx = static_cast<size_t>(team & 3u);
    if (overrides[idx].has_value()) {
        const assets::ColorRGBA c = *overrides[idx];
        return assets::ColorRGBA{c.r, c.g, c.b, 255u};
    }
    return kDefaultFill[idx];
}

/// Bright specular highlight rim color for Tactical Minimap ant centers & anthill highlights.
inline assets::ColorRGBA minimap_rim(uint8_t team, const CustomTeamColors& overrides = {}) noexcept {
    constexpr std::array<assets::ColorRGBA, 4> kDefaultRim = {{
        assets::ColorRGBA{140, 246, 182, 255},  // 0: Green
        assets::ColorRGBA{255, 158, 164, 255},  // 1: Red
        assets::ColorRGBA{160, 204, 255, 255},  // 2: Blue
        assets::ColorRGBA{226, 232, 242, 255},  // 3: Black
    }};
    const size_t idx = static_cast<size_t>(team & 3u);
    if (overrides[idx].has_value()) {
        return detail::mix_white(*overrides[idx], 0.45f);
    }
    return kDefaultRim[idx];
}

/// Deep shaded crest color for Tactical Minimap anthill mounds.
inline assets::ColorRGBA minimap_deep(uint8_t team, const CustomTeamColors& overrides = {}) noexcept {
    constexpr std::array<assets::ColorRGBA, 4> kDefaultDeep = {{
        assets::ColorRGBA{28, 134, 72, 255},    // 0: Green
        assets::ColorRGBA{164, 34, 44, 255},    // 1: Red
        assets::ColorRGBA{34, 92, 186, 255},    // 2: Blue
        assets::ColorRGBA{18, 22, 28, 255},     // 3: Black
    }};
    const size_t idx = static_cast<size_t>(team & 3u);
    if (overrides[idx].has_value()) {
        return detail::scale_rgb(*overrides[idx], 0.58f);
    }
    return kDefaultDeep[idx];
}

/// Returns a crisp human-readable color name for seat `0..3`:
/// classic preset names (`Green`, `Red`, `Blue`, `Black`) when unoverridden, or an HSL-classified
/// color name (`Purple`, `Gold`, `Cyan`, `Pink`, `Teal`, `Orange`, `Lime`, `Silver`, etc.) when custom.
inline const char* color_name(uint8_t team, const CustomTeamColors& overrides = {}) noexcept {
    static constexpr std::array<const char*, 4> kClassicNames = {{"Green", "Red", "Blue", "Black"}};
    const size_t idx = static_cast<size_t>(team & 3u);
    if (!overrides[idx].has_value()) {
        return kClassicNames[idx];
    }
    const assets::ColorRGBA c = *overrides[idx];
    const float r = static_cast<float>(c.r) / 255.0f;
    const float g = static_cast<float>(c.g) / 255.0f;
    const float b = static_cast<float>(c.b) / 255.0f;
    const float cmax = std::max({r, g, b});
    const float cmin = std::min({r, g, b});
    const float d = cmax - cmin;
    const float l = 0.5f * (cmax + cmin);
    const float s = (d < 1e-5f) ? 0.0f : (d / (1.0f - std::fabs(2.0f * l - 1.0f)));

    if (s < 0.12f) {
        if (l < 0.14f) return "Black";
        if (l < 0.30f) return "Charcoal";
        if (l < 0.62f) return "Gray";
        if (l < 0.86f) return "Silver";
        return "White";
    }
    float h = 0.0f;
    if (d > 1e-5f) {
        if (cmax == r) h = 60.0f * std::fmod((g - b) / d + 6.0f, 6.0f);
        else if (cmax == g) h = 60.0f * ((b - r) / d + 2.0f);
        else h = 60.0f * ((r - g) / d + 4.0f);
    }
    if (h >= 12.0f && h < 48.0f && l < 0.38f && s < 0.65f) return "Brown";
    if (h < 12.0f || h >= 346.0f) return (l > 0.66f) ? "Pink" : ((l < 0.36f) ? "Crimson" : "Red");
    if (h < 22.0f) return (l > 0.60f) ? "Coral" : "Orange";
    if (h < 38.0f) return "Orange";
    if (h < 50.0f) return "Gold";
    if (h < 68.0f) return "Yellow";
    if (h < 95.0f) return "Lime";
    if (h < 152.0f) return (l > 0.68f) ? "Mint" : "Green";
    if (h < 178.0f) return "Teal";
    if (h < 200.0f) return "Cyan";
    if (h < 222.0f) return "Sky";
    if (h < 248.0f) return "Blue";
    if (h < 268.0f) return "Indigo";
    if (h < 296.0f) return (l > 0.62f) ? "Violet" : "Purple";
    if (h < 326.0f) return "Magenta";
    return "Pink";
}

/// Linear luminance ratio for custom colony `chitin_dark` (`TEAM_SLOT_DARK = 2`) relative to `chitin_team`.
/// Tuned to 52% linear luminance (~74% perceptual sRGB) so team-tinted antennae, mandibles, forearms, and legs
/// read as a lush, clearly recognizable darker shade of the colony color instead of near-black charcoal.
inline constexpr float kDarkLuminanceFactor = 0.52f;

/// Computes the 8-vec4 linear `TeamColorBlock` UBO payload (`0..3` = `chitin_team`, `4..7` = `chitin_dark`).
/// The `.w` lane encodes `1.0` when seat `i` has an active custom RGB override and `0.0` when classic,
/// allowing custom-only structure recoloring (such as anthill flags and mound clay) with zero classic drift.
inline std::array<std::array<float, 4>, 8> build_ubo_linear(const CustomTeamColors& overrides = {}) noexcept {
    // Classic `chitin_dark` (4..7) calibrated to ~51–53% linear luminance with boosted hue saturation so
    // team-tinted antennae, mandibles, forearms, hands, and legs stay unmistakably colony-colored (never flat black),
    // while Black colony uses crisp dark obsidian-slate that cleanly catches studio clearcoat & Fresnel rim light.
    static constexpr float kDefaultTeamSrgb[8][3] = {
        {0.26f, 0.50f, 0.34f},  // 0: Green chitin_team
        {0.58f, 0.19f, 0.19f},  // 1: Red chitin_team
        {0.20f, 0.38f, 0.66f},  // 2: Blue chitin_team
        {0.25f, 0.25f, 0.26f},  // 3: Black chitin_team
        {0.16f, 0.37f, 0.23f},  // 4: Green chitin_dark (51.6% linear luma, rich emerald)
        {0.44f, 0.12f, 0.12f},  // 5: Red chitin_dark   (52.2% linear luma, rich crimson)
        {0.13f, 0.27f, 0.50f},  // 6: Blue chitin_dark  (50.6% linear luma, rich cobalt)
        {0.17f, 0.18f, 0.20f}   // 7: Black chitin_dark (52.9% linear luma, crisp obsidian-slate)
    };

    std::array<std::array<float, 4>, 8> out{};
    for (size_t i = 0; i < 4u; ++i) {
        if (overrides[i].has_value()) {
            const assets::ColorRGBA c = *overrides[i];
            const float lr = srgb_to_linear(static_cast<float>(c.r) / 255.0f);
            const float lg = srgb_to_linear(static_cast<float>(c.g) / 255.0f);
            const float lb = srgb_to_linear(static_cast<float>(c.b) / 255.0f);
            out[i] = {{lr, lg, lb, 1.0f}};
            out[i + 4u] = {{lr * kDarkLuminanceFactor, lg * kDarkLuminanceFactor, lb * kDarkLuminanceFactor, 1.0f}};
        } else {
            out[i] = {{
                srgb_to_linear(kDefaultTeamSrgb[i][0]),
                srgb_to_linear(kDefaultTeamSrgb[i][1]),
                srgb_to_linear(kDefaultTeamSrgb[i][2]),
                0.0f,
            }};
            out[i + 4u] = {{
                srgb_to_linear(kDefaultTeamSrgb[i + 4u][0]),
                srgb_to_linear(kDefaultTeamSrgb[i + 4u][1]),
                srgb_to_linear(kDefaultTeamSrgb[i + 4u][2]),
                0.0f,
            }};
        }
    }
    return out;
}

}  // namespace team_colors

}  // namespace ants::app
