// The minimap of the match screen (Ants.exe FUN_01009596 and friends): the terrain, the objects, the ants' dots, the frame of the view and, in a replay, the ring of the busiest place (hud.hpp set_camera_ring).
#include "ants_app/hud.hpp"
#include "ants_app/hat_markers.hpp"
#include "ants_app/minimap_tables.hpp"
#include "ants_sim/movement_tables.hpp"
#include "ants_sim/prng.hpp"
#include "ants_app/renderer.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstring>
#include <limits>
#include <vector>

namespace ants::app {

namespace {

struct Rgb {
    uint8_t r;
    uint8_t g;
    uint8_t b;
};

inline uint8_t clamp_u8(int32_t v) noexcept {
    return static_cast<uint8_t>(std::clamp(v, 0, 255));
}

inline Rgb lerp_rgb(Rgb a, Rgb b, float t) noexcept {
    const float u = std::clamp(t, 0.0f, 1.0f);
    return Rgb{
        clamp_u8(static_cast<int32_t>(std::lround(static_cast<float>(a.r) + (static_cast<float>(b.r) - static_cast<float>(a.r)) * u))),
        clamp_u8(static_cast<int32_t>(std::lround(static_cast<float>(a.g) + (static_cast<float>(b.g) - static_cast<float>(a.g)) * u))),
        clamp_u8(static_cast<int32_t>(std::lround(static_cast<float>(a.b) + (static_cast<float>(b.b) - static_cast<float>(a.b)) * u))),
    };
}

inline Rgb shade_rgb(Rgb c, int32_t delta) noexcept {
    return Rgb{
        clamp_u8(static_cast<int32_t>(c.r) + delta),
        clamp_u8(static_cast<int32_t>(c.g) + delta),
        clamp_u8(static_cast<int32_t>(c.b) + delta),
    };
}

inline float hash2d_01(int32_t x, int32_t y, uint32_t seed) noexcept {
    uint32_t h = static_cast<uint32_t>(x) * 374761393u + static_cast<uint32_t>(y) * 668265263u + seed * 1442695041u;
    h = (h ^ (h >> 13u)) * 1274126177u;
    h ^= (h >> 16u);
    return static_cast<float>(h & 0xFFFFu) / 65535.0f;
}

inline float value_noise_2d(float x, float y, uint32_t seed) noexcept {
    const int32_t x0 = static_cast<int32_t>(std::floor(x));
    const int32_t y0 = static_cast<int32_t>(std::floor(y));
    const float fx = x - static_cast<float>(x0);
    const float fy = y - static_cast<float>(y0);
    const float ux = fx * fx * (3.0f - 2.0f * fx);
    const float uy = fy * fy * (3.0f - 2.0f * fy);
    const float a = hash2d_01(x0, y0, seed);
    const float b = hash2d_01(x0 + 1, y0, seed);
    const float c = hash2d_01(x0, y0 + 1, seed);
    const float d = hash2d_01(x0 + 1, y0 + 1, seed);
    const float top = a + (b - a) * ux;
    const float bot = c + (d - c) * ux;
    return top + (bot - top) * uy;
}

inline float smoothstep_f(float edge0, float edge1, float x) noexcept {
    const float denom = edge1 - edge0;
    if (std::abs(denom) < 1e-6f) return x >= edge1 ? 1.0f : 0.0f;
    const float t = std::clamp((x - edge0) / denom, 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

inline uint8_t modern_terrain_class(const sim::TileCell& cell) noexcept {
    if (cell.terrain_type == sim::TERRAIN_WATER || cell.surface_type == sim::SurfaceType::Water) return 2u;
    if (cell.is_mud || cell.surface_type == sim::SurfaceType::Mud) return 3u;
    if (cell.surface_type == sim::SurfaceType::Slate) return 1u;
    if (cell.surface_type == sim::SurfaceType::Gravel) return 4u;
    return 0u;
}

inline bool is_foliage_tile(uint16_t id) noexcept {
    return (id >= 323u && id <= 326u) ||
           (id >= 404u && id <= 421u) ||
           (id >= 1320u && id <= 1329u);
}

inline bool is_flower_tile(uint16_t id) noexcept {
    return (id >= 410u && id <= 416u) || id == 420u || id == 421u;
}

inline bool is_clover_tile(uint16_t id) noexcept {
    return id >= 404u && id <= 408u;
}

inline bool is_rock_tile(uint16_t id) noexcept {
    return (id >= 287u && id <= 310u) || id == 1334u;
}

inline bool is_start_marker_tile(uint16_t id) noexcept {
    return id >= 152u && id <= 155u;
}

inline bool is_anthill_tile(uint16_t id) noexcept {
    return id >= 245u && id <= 248u;
}

inline void set_rgba_px(std::vector<uint8_t>& rgba, int32_t rw, int32_t rh, int32_t x, int32_t y, Rgb col) noexcept {
    if (x < 0 || y < 0 || x >= rw || y >= rh) return;
    const size_t idx = (static_cast<size_t>(y) * static_cast<size_t>(rw) + static_cast<size_t>(x)) * 4u;
    rgba[idx + 0u] = col.r;
    rgba[idx + 1u] = col.g;
    rgba[idx + 2u] = col.b;
    rgba[idx + 3u] = 255u;
}

inline void blend_rgba_px(std::vector<uint8_t>& rgba, int32_t rw, int32_t rh,
                          int32_t x, int32_t y, Rgb col, uint8_t alpha) noexcept {
    if (x < 0 || y < 0 || x >= rw || y >= rh || alpha == 0u) return;
    const size_t idx = (static_cast<size_t>(y) * static_cast<size_t>(rw) + static_cast<size_t>(x)) * 4u;
    const int32_t a = static_cast<int32_t>(alpha);
    const int32_t inv = 255 - a;
    rgba[idx + 0u] = static_cast<uint8_t>((static_cast<int32_t>(col.r) * a + static_cast<int32_t>(rgba[idx + 0u]) * inv + 127) / 255);
    rgba[idx + 1u] = static_cast<uint8_t>((static_cast<int32_t>(col.g) * a + static_cast<int32_t>(rgba[idx + 1u]) * inv + 127) / 255);
    rgba[idx + 2u] = static_cast<uint8_t>((static_cast<int32_t>(col.b) * a + static_cast<int32_t>(rgba[idx + 2u]) * inv + 127) / 255);
    rgba[idx + 3u] = 255u;
}

inline Rgb apply_fog_shroud(Rgb c, bool frontier) noexcept {
    // Warm earth veil over desaturated terrain.
    const int32_t lum = (static_cast<int32_t>(c.r) * 77 + static_cast<int32_t>(c.g) * 150 + static_cast<int32_t>(c.b) * 29) >> 8;
    const Rgb desat{
        clamp_u8((static_cast<int32_t>(c.r) * 45 + lum * 55) / 100),
        clamp_u8((static_cast<int32_t>(c.g) * 45 + lum * 55) / 100),
        clamp_u8((static_cast<int32_t>(c.b) * 48 + lum * 52) / 100),
    };
    constexpr Rgb kShroud{16, 12, 8};
    return lerp_rgb(kShroud, desat, frontier ? 0.44f : 0.32f);
}

inline Rgb apply_fog_explored_shroud(Rgb c, bool active_frontier) noexcept {
    // Tactical 3-state Explored Shroud (state 1): clearly readable remembered terrain & food,
    // softly dimmed and sepia-tinted relative to sunlit Active Vision (state 2).
    const int32_t lum = (static_cast<int32_t>(c.r) * 77 + static_cast<int32_t>(c.g) * 150 + static_cast<int32_t>(c.b) * 29) >> 8;
    const Rgb desat{
        clamp_u8((static_cast<int32_t>(c.r) * 58 + lum * 42) / 100),
        clamp_u8((static_cast<int32_t>(c.g) * 60 + lum * 40) / 100),
        clamp_u8((static_cast<int32_t>(c.b) * 66 + lum * 34) / 100),
    };
    constexpr Rgb kExploredTint{26, 20, 14};
    return lerp_rgb(kExploredTint, desat, active_frontier ? 0.72f : 0.56f);
}

inline Rgb to_rgb(assets::ColorRGBA c) noexcept {
    return Rgb{c.r, c.g, c.b};
}

void draw_modern_anthill_emblem(std::vector<uint8_t>& rgba, int32_t rw, int32_t rh,
                                int32_t cx, int32_t cy, uint8_t team_id, bool in_fog,
                                const CustomTeamColors& custom) noexcept {
    const size_t t = static_cast<size_t>(team_id & 3u);
    const bool is_black = (t == 3u && !custom[3].has_value());
    const Rgb team_fill = to_rgb(team_colors::minimap_fill(team_id, custom));
    const Rgb team_rim = to_rgb(team_colors::minimap_rim(team_id, custom));
    constexpr Rgb kOutline{9, 11, 15};
    const int32_t inner = std::clamp((std::min(rw, rh) * 7 + 52) / 104, 7, 11) | 1;
    const int32_t half = inner / 2;
    const int32_t radius = half + 1;
    cx = rw < 2 * radius + 1 ? rw / 2 : std::clamp(cx, radius, rw - 1 - radius);
    cy = rh < 2 * radius + 1 ? rh / 2 : std::clamp(cy, radius, rh - 1 - radius);

    const Rgb edge = is_black ? team_rim : team_fill;
    const Rgb light = lerp_rgb(edge, Rgb{255, 255, 255}, 82.0f / 255.0f);
    const Rgb dark = lerp_rgb(edge, Rgb{0, 0, 0}, 77.0f / 255.0f);
    // Only the east and south strips of the offset shadow are exposed.
    for (int32_t i = 1 - radius; i <= radius + 1; ++i) {
        blend_rgba_px(rgba, rw, rh, cx + i, cy + radius + 1, kOutline, 92u);
        if (i <= radius) blend_rgba_px(rgba, rw, rh, cx + radius + 1, cy + i, kOutline, 92u);
    }
    for (int32_t dy = -radius; dy <= radius; ++dy) {
        for (int32_t dx = -radius; dx <= radius; ++dx) {
            Rgb col = team_fill;
            if (std::abs(dx) == radius || std::abs(dy) == radius) col = kOutline;
            else if (dy == -half || dx == -half) col = light;
            else if (dy == half || dx == half) col = dark;
            if (in_fog) col = lerp_rgb(col, kOutline, 0.15f);
            set_rgba_px(rgba, rw, rh, cx + dx, cy + dy, col);
        }
    }
}

void draw_hat_markers(const sim::WorldState& world, std::vector<uint8_t>& rgba, int32_t rw, int32_t rh) {
    for_each_hat_pixel(world, rw, rh, [&](int x, int y, uint8_t vis, bool outline) {
        const Rgb fill = vis == 2 ? Rgb{255, 220, 69} : vis == 1 ? Rgb{169, 147, 87} : Rgb{218, 192, 130};
        set_rgba_px(rgba, rw, rh, x, y, outline ? Rgb{34, 25, 12} : fill);
    });
}

void draw_modern_ant_halo(std::vector<uint8_t>& rgba, int32_t rw, int32_t rh, int32_t cx, int32_t cy) noexcept {
    constexpr Rgb kHalo{7, 9, 11};
    for (int32_t dy = -2; dy <= 2; ++dy) {
        for (int32_t dx = -2; dx <= 2; ++dx) {
            if (std::abs(dx) <= 1 && std::abs(dy) <= 1) continue;
            set_rgba_px(rgba, rw, rh, cx + dx, cy + dy, kHalo);
        }
    }
}

void draw_modern_ant_dot(std::vector<uint8_t>& rgba, int32_t rw, int32_t rh,
                         int32_t cx, int32_t cy, uint8_t team_id,
                         const CustomTeamColors& custom) noexcept {
    const size_t t = static_cast<size_t>(team_id & 3u);
    const bool is_black = (t == 3u && !custom[3].has_value());
    const Rgb team_fill = to_rgb(team_colors::minimap_fill(team_id, custom));
    const Rgb team_rim = to_rgb(team_colors::minimap_rim(team_id, custom));
    const Rgb outer = is_black ? team_rim : team_fill;
    for (int32_t dy = -1; dy <= 1; ++dy) {
        for (int32_t dx = -1; dx <= 1; ++dx) {
            const bool is_center = (dx == 0 && dy == 0);
            const Rgb col = is_center ? team_fill : outer;
            set_rgba_px(rgba, rw, rh, cx + dx, cy + dy, col);
        }
    }
}

struct TacticalLayerCacheEntry {
    uint64_t hash{0u};
    int32_t rw{0};
    int32_t rh{0};
    uint64_t last_use{0u};
    std::vector<uint8_t> rgba;
};

struct TacticalLayerCache {
    static constexpr size_t kSlots = 4u;
    std::array<TacticalLayerCacheEntry, kSlots> slots{};
    uint64_t clock{0u};

    const std::vector<uint8_t>* find(uint64_t hash, int32_t rw, int32_t rh) noexcept {
        for (auto& e : slots) {
            if (e.hash == hash && e.rw == rw && e.rh == rh &&
                e.rgba.size() == static_cast<size_t>(rw) * static_cast<size_t>(rh) * 4u) {
                e.last_use = ++clock;
                return &e.rgba;
            }
        }
        return nullptr;
    }

    void store(uint64_t hash, int32_t rw, int32_t rh, const std::vector<uint8_t>& rgba) {
        size_t victim = 0u;
        for (size_t i = 0u; i < kSlots; ++i) {
            if (slots[i].hash == hash && slots[i].rw == rw && slots[i].rh == rh) {
                victim = i;
                break;
            }
            if (slots[i].last_use < slots[victim].last_use) victim = i;
        }
        slots[victim].hash = hash;
        slots[victim].rw = rw;
        slots[victim].rh = rh;
        slots[victim].last_use = ++clock;
        slots[victim].rgba = rgba;
    }
};

TacticalLayerCache& tactical_layer_cache() noexcept {
    static TacticalLayerCache cache;
    return cache;
}

uint64_t hash_modern_custom_colors(const CustomTeamColors& custom) noexcept {
    uint64_t h = 14695981039346656037ull;
    for (const auto& c : custom) {
        const uint64_t packed = c.has_value()
            ? (1ull | (static_cast<uint64_t>(c->r) << 8u) | (static_cast<uint64_t>(c->g) << 16u) |
               (static_cast<uint64_t>(c->b) << 24u) | (static_cast<uint64_t>(c->a) << 32u))
            : 0ull;
        h = (h ^ packed) * 1099511628211ull;
    }
    return h;
}

uint64_t hash_modern_terrain(const sim::WorldState& world) noexcept {
    uint64_t h = 14695981039346656037ull;
    h = (h ^ world.width) * 1099511628211ull;
    h = (h ^ world.height) * 1099511628211ull;
    for (const auto& cell : world.cells) {
        const uint8_t tag = static_cast<uint8_t>((modern_terrain_class(cell) & 0x0Fu) |
                                                 ((cell.terrain_type == sim::TERRAIN_OBSTACLE ? 1u : 0u) << 4u));
        h = (h ^ tag) * 1099511628211ull;
    }
    return h;
}

uint64_t hash_modern_tactical(const sim::WorldState& world, uint64_t custom_hash, uint8_t local_player_id) noexcept {
    uint64_t h = 14695981039346656037ull;
    h = (h ^ custom_hash) * 1099511628211ull;
    h = (h ^ local_player_id) * 1099511628211ull;
    for (uint8_t team : world.player_alliances) h = (h ^ team) * 1099511628211ull;
    for (uint8_t mask : world.player_alliance_masks) h = (h ^ mask) * 1099511628211ull;
    h = (h ^ world.width) * 1099511628211ull;
    h = (h ^ world.height) * 1099511628211ull;
    h = (h ^ static_cast<uint64_t>(world.fog_of_war_enabled ? 1u : 0u)) * 1099511628211ull;
    h = (h ^ static_cast<uint64_t>(world.fog_tactical ? 2u : 0u)) * 1099511628211ull;
    for (const auto i : world.default_hat_spawns) h = (h ^ i) * 1099511628211ull;
    for (const auto& cell : world.cells) {
        const uint32_t word = static_cast<uint32_t>(minimap_object_id(cell)) |
                              (static_cast<uint32_t>(modern_terrain_class(cell) & 0x0Fu) << 16u) |
                              ((cell.terrain_type == sim::TERRAIN_OBSTACLE ? 1u : 0u) << 20u) |
                              (static_cast<uint32_t>(cell.interactive_owner) << 24u);
        h = (h ^ word) * 1099511628211ull;
    }
    const auto& fog_src = (world.fog_tactical && !world.fog_visibility.empty()) ? world.fog_visibility : world.fog_revealed;
    if (world.fog_of_war_enabled && !fog_src.empty()) {
        const uint8_t* p = fog_src.data();
        const size_t n = fog_src.size();
        size_t i = 0u;
        for (; i + 8u <= n; i += 8u) {
            uint64_t chunk = 0u;
            std::memcpy(&chunk, p + i, 8u);
            h = (h ^ chunk) * 1099511628211ull;
        }
        for (; i < n; ++i) {
            h = (h ^ static_cast<uint64_t>(p[i])) * 1099511628211ull;
        }
    }
    for (const auto& plant : world.plants) {
        const uint64_t packed = static_cast<uint64_t>(static_cast<uint32_t>(plant.x)) |
                                (static_cast<uint64_t>(static_cast<uint32_t>(plant.y)) << 16u) |
                                (static_cast<uint64_t>(plant.tile_id) << 32u);
        h = (h ^ packed) * 1099511628211ull;
    }
    for (const auto& hill : world.anthills) {
        const uint64_t packed = static_cast<uint64_t>(static_cast<uint32_t>(hill.x)) |
                                (static_cast<uint64_t>(static_cast<uint32_t>(hill.y)) << 16u) |
                                (static_cast<uint64_t>(hill.team_id) << 32u);
        h = (h ^ packed) * 1099511628211ull;
    }
    return h;
}

uint64_t next_radar_revision() noexcept {
    static std::atomic<uint64_t> counter{1u};
    uint64_t rev = counter.fetch_add(1u, std::memory_order_relaxed);
    if (rev == 0u) rev = counter.fetch_add(1u, std::memory_order_relaxed);
    return rev;
}

}  // namespace

void HUD::render_radar(IRenderer& renderer, const assets::AssetArchive& archive,
                       const sim::WorldState& world, const ViewportCamera& camera) {
    // The minimap frame (x599y35) is part of the uishell composite. The map slot is 119x91 at (480,35); non-square maps letterbox inside it with an adapted bevel.
    const LayoutRect full = layout_.minimap();
    if (world.width == 0 || world.height == 0 || world.cells.size() != static_cast<size_t>(world.width) * world.height) {
        renderer.fill_rect(full.x, full.y, full.w, full.h, {0, 0, 0, 255});
        return;
    }
    const int32_t map_w = static_cast<int32_t>(world.width);
    const int32_t map_h = static_cast<int32_t>(world.height);
    const LayoutRect mini = layout_.minimap_for_map(map_w, map_h);
    const int32_t rx = mini.x, ry = mini.y;
    const int32_t rw = mini.w, rh = mini.h;

    if (mini != full) {         // (the original's pieces adapt its bevel to a map that is not square)
        const int32_t s_top = archive.find_sprite_id("x458y22.bmp");
        const int32_t s_left = archive.find_sprite_id("x458y35.bmp");
        const int32_t s_right = archive.find_sprite_id("x599y35.bmp");
        const int32_t s_card = archive.find_sprite_id("x480y126.bmp");
        if (s_card >= 0) {
            const uint32_t card = static_cast<uint32_t>(s_card);
            renderer.draw_sprite_region(card, full.x - 8, full.y - 5, 8, 5, 0, 6, 8, 5);
            renderer.draw_sprite_region(card, full.x, full.y - 5, 124, 5, 0, 6, 124, 5);
            renderer.draw_sprite_region(card, full.x - 8, full.y, 8, 97, 0, 6, 8, 97);
            renderer.draw_sprite_region(card, full.x, full.y, 124, 97, 0, 6, 124, 97);
        }
        if (s_top >= 0) {
            const uint32_t top = static_cast<uint32_t>(s_top);
            renderer.draw_sprite_region(top, rx - 8, ry - 5, 8 + rw, 5, 14, 8, 8 + rw, 5);
            renderer.draw_sprite_region(top, mini.right(), ry - 5, 5, 5, 141, 8, 5, 5);
        }
        if (s_left >= 0) {
            const uint32_t left = static_cast<uint32_t>(s_left);
            renderer.draw_sprite_region(left, rx - 8, ry, 8, rh, 14, 0, 8, rh);
            renderer.draw_sprite_region(left, rx - 8, mini.bottom(), 8, 6, 14, 91, 8, 6);
        }
        if (s_right >= 0) {
            renderer.draw_sprite_region(static_cast<uint32_t>(s_right), mini.right(), ry, 5, rh, 0, 0, 5, rh);
        }
        if (s_card >= 0) {
            const uint32_t card = static_cast<uint32_t>(s_card);
            renderer.draw_sprite_region(card, rx, mini.bottom(), rw, 6, 0, 0, rw, 6);
            renderer.draw_sprite_region(card, mini.right(), mini.bottom(), 5, 6, 119, 0, 5, 6);
        }
    }

    render_radar_in_rect(renderer, archive, world, camera, mini);
}

void HUD::render_radar_in_rect(IRenderer& renderer, const assets::AssetArchive& archive,
                               const sim::WorldState& world, const ViewportCamera& camera,
                               const LayoutRect& mini) {
    if (mini.w <= 0 || mini.h <= 0) return;
    if (world.width == 0 || world.height == 0 || world.cells.size() != static_cast<size_t>(world.width) * world.height) {
        renderer.fill_rect(mini.x, mini.y, mini.w, mini.h, {0, 0, 0, 255});
        return;
    }
    const int32_t map_w = static_cast<int32_t>(world.width);
    const int32_t map_h = static_cast<int32_t>(world.height);
    const int32_t rx = mini.x, ry = mini.y;
    const int32_t rw = mini.w, rh = mini.h;

    // Terrain speckle: one random pick per pixel from the class colors, made once per map (the original paints it when
    // cells are first drawn and keeps it until they are repainted)
    if (radar_map_w_ != world.width || radar_map_h_ != world.height || radar_terrain_.size() != static_cast<size_t>(rw * rh)) {
        radar_map_w_ = world.width;
        radar_map_h_ = world.height;
        radar_terrain_.assign(static_cast<size_t>(rw * rh), 0);
        sim::PRNG rng(world.width * 1000u + world.height);
        for (int32_t y = 0; y < rh; ++y) {
            for (int32_t x = 0; x < rw; ++x) {
                const int32_t cx = std::min<int32_t>(map_w - 1, x * map_w / rw);
                const int32_t cy = std::min<int32_t>(map_h - 1, y * map_h / rh);
                const uint8_t cls = minimap_class(world.cells[static_cast<size_t>(cy) * world.width + static_cast<size_t>(cx)]);
                radar_terrain_[static_cast<size_t>(y * rw + x)] = kMinimapClassColors[cls < 6 ? cls : 5][rng.rand() % 5u];
            }
        }
    }

    const auto& palette = archive.get_palette();
    const bool fog = world.fog_of_war_enabled;

    // FUN_01009596: every pixel takes the cell under it. An object shows its color from the table (a tile id without a record: color 0) unless the cell is empty or holds a bomb;
    // then the terrain shows (speckle, or the fog color of an unexplored cell). In fog the objects that are removed or given out (power-ups, food, fire walls) fall back to the
    // terrain while their cell is unexplored; every other object, rocks, toys, bridges and the hills of every colony, keeps its color in the fog
    std::vector<uint8_t> pixels(static_cast<size_t>(rw * rh), 0);   // palette indices
    for (int32_t y = 0; y < rh; ++y) {
        const int32_t cy = std::min<int32_t>(map_h - 1, y * map_h / rh);
        for (int32_t x = 0; x < rw; ++x) {
            const int32_t cx = std::min<int32_t>(map_w - 1, x * map_w / rw);
            const auto& cell = world.cells[static_cast<size_t>(cy) * world.width + static_cast<size_t>(cx)];
            const uint8_t vis = fog ? world.tile_visibility(cx, cy) : uint8_t{2};
            const bool explored = vis >= 1u;
            const bool active_vis = vis >= 2u;
            const uint16_t id = minimap_object_id(cell);
            bool object = id != kMinimapNoObject && !minimap_is_bomb(id);
            if (object && !explored) {
                const uint8_t flags = sim::movement::tile_flags_of(id);
                object = (flags & (sim::movement::kTileFlagFood | sim::movement::kTileFlagPowerUp)) == 0 && id != sim::TILE_FIREWALL;
            } else if (object && !active_vis && !world.visual_fog_memory) {
                const uint8_t flags = sim::movement::tile_flags_of(id);
                const bool allied_fire = id == sim::TILE_FIREWALL && cell.interactive_owner < sim::MAX_PLAYERS &&
                                         world.are_allies(local_player_id_, cell.interactive_owner);
                object = (world.explored_start || (flags & sim::movement::kTileFlagPowerUp) == 0) && (id != sim::TILE_FIREWALL || allied_fire);
            }
            uint8_t color;
            if (object) {
                color = static_cast<uint8_t>(minimap_object_entry(id) & 0xffu);
            } else if (explored) {
                color = radar_terrain_[static_cast<size_t>(y * rw + x)];
            } else {
                const uint8_t cls = minimap_class(cell);
                color = kMinimapFogColors[cls < 8 ? cls : 0];
            }
            pixels[static_cast<size_t>(y * rw + x)] = color;
        }
    }

    std::vector<uint8_t> rgba(static_cast<size_t>(rw * rh) * 4u, 255);
    for (size_t i = 0; i < pixels.size(); ++i) {
        const auto& c = palette[pixels[i]];
        const int32_t cx = static_cast<int32_t>(i % static_cast<size_t>(rw)) * map_w / rw;
        const int32_t cy = static_cast<int32_t>(i / static_cast<size_t>(rw)) * map_h / rh;
        Rgb color{c.r, c.g, c.b};
        if (world.tile_visibility(cx, cy) == 1u) color = apply_fog_explored_shroud(color, false);
        rgba[i * 4 + 0] = color.r;
        rgba[i * 4 + 1] = color.g;
        rgba[i * 4 + 2] = color.b;
    }
    draw_hat_markers(world, rgba, rw, rh);
    renderer.draw_rgba_image(rx, ry, rw, rh, rgba.data());

    // The scale of the image: world pixels per image pixel are (map * 32) / 119 across and / 91 down (FUN_0100925b). A world point or length divided by it is truncated
    const int64_t world_w_px = static_cast<int64_t>(map_w) * 32;
    const int64_t world_h_px = static_cast<int64_t>(map_h) * 32;
    auto to_image_x = [&](int64_t world_px) { return static_cast<int32_t>(world_px * rw / world_w_px); };
    auto to_image_y = [&](int64_t world_px) { return static_cast<int32_t>(world_px * rh / world_h_px); };

    // FUN_01009988 paints the dots of the world's object list over the image, in list order and in screen coordinates (a dot is not clipped to the image): plants first (made with
    // the match screen), then the ants in the order they were made. A dot is a filled rectangle centred on the object's position (FUN_01009899): the size flag of its record
    // (one or two cells, 32 world pixels each) scaled down and truncated, at least `min_size`; the top edge is taken from half the WIDTH, as the original does
    auto dot = [&](int32_t world_x, int32_t world_y, uint8_t color, int32_t size_flag, int32_t min_size) {
        const int32_t w = std::max<int32_t>(static_cast<int32_t>(static_cast<int64_t>(32) * size_flag * rw / world_w_px), min_size);
        const int32_t h = std::max<int32_t>(static_cast<int32_t>(static_cast<int64_t>(32) * size_flag * rh / world_h_px), min_size);
        const int32_t cx = to_image_x(world_x);
        const int32_t cy = to_image_y(world_y);
        int32_t left, top, right, bottom;
        if (w > 1 && h > 1) {
            left = cx - (w >> 1);
            top = cy - (w >> 1);
            right = cx + (w - (w >> 1));
            bottom = cy + (h - (h >> 1));
        } else {
            left = std::min(cx, rw - 1);
            top = std::min(cy, rh - 1);
            right = left + w;
            bottom = top + h;
        }
        if (right > left && bottom > top) {
            const auto& c = palette[color];
            renderer.fill_rect(rx + left, ry + top, right - left, bottom - top, {c.r, c.g, c.b, 255});
        }
    };
    for (const auto& plant : world.plants) {
        const uint16_t entry = minimap_object_entry(plant.tile_id);
        const int32_t size_flag = entry >> 8;
        if (size_flag > 0) dot(plant.x * 32 + 16, plant.y * 32 + 16, static_cast<uint8_t>(entry & 0xffu), size_flag, 0);
    }
    // In fog an ant shows when it is the viewer's own, an ally's, or stands in Active Vision (equals explored in classic 2-state fog)
    for (const auto& ant : world.ants) {
        if (fog && ant.player_id != local_player_id_ && !world.are_allies(local_player_id_, ant.player_id) &&
            !world.is_tile_visible(ant.px / 32, ant.py / 32)) continue;
        dot(ant.px, ant.py, kMinimapAntColors[ant.player_id % 4], 1, 2);
    }

    // The view frame (0x1009ae2 - 0x1009b6f, drawn last with GDI FrameRect in (251, 251, 255)): the size of the view scaled down plus one, at the view's origin scaled down, moved
    // inside the image when it would end beyond its right or bottom edge
    // (A view bigger than the map on an axis shows all of it there: the frame is the image's whole width / height then. The original's view is smaller than its smallest map;
    // the 16:9 view of 762 x 500 is bigger than a 16 x 16 map.)
    // (At a zoom the view shows view / zoom world pixels: the frame is the world that is seen, 442 x 440 or 762 x 500 at the zoom 1, half as much at 2, twice as much at 0.5)
    const int32_t seen_w = zoom::visible(layout_.view().w, camera.zoom);
    const int32_t seen_h = zoom::visible(layout_.view().h, camera.zoom);
    int32_t fl, ft, fr, fb;
    if (world_w_px <= seen_w) {
        fl = rx;
        fr = rx + rw;
    } else {
        const int32_t frame_w = to_image_x(seen_w) + 1;
        fl = rx + to_image_x(static_cast<int32_t>(camera.x));
        fr = fl + frame_w;
        if (fr >= rx + rw) { fr = rx + rw; fl = fr - frame_w; }
    }
    if (world_h_px <= seen_h) {
        ft = ry;
        fb = ry + rh;
    } else {
        const int32_t frame_h = to_image_y(seen_h) + 1;
        ft = ry + to_image_y(static_cast<int32_t>(camera.y));
        fb = ft + frame_h;
        if (fb >= ry + rh) { fb = ry + rh; ft = fb - frame_h; }
    }
    renderer.draw_rect(fl, ft, fr - fl, fb - ft, {251, 251, 255, 255});

    // The ring of the camera's busiest place (a replay, docs/REPLAYS.md "Camera"): white with a dark edge, whole when the camera follows the place and in ten dashes when it is a hint
    if (ring_shown_) {
        const int32_t cx = rx + std::clamp(to_image_x(ring_x_), 0, rw - 1);
        const int32_t cy = ry + std::clamp(to_image_y(ring_y_), 0, rh - 1);
        constexpr double kPi = 3.14159265358979323846;
        for (int32_t dy = -7; dy <= 7; ++dy) {
            for (int32_t dx = -7; dx <= 7; ++dx) {
                const double d = std::hypot(static_cast<double>(dx), static_cast<double>(dy));
                if (d < 3.7 || d > 6.6) continue;
                bool white = d >= 4.5 && d <= 5.6;
                if (white && !ring_solid_) {
                    const double turn = (std::atan2(static_cast<double>(dy), static_cast<double>(dx)) + kPi) / (2.0 * kPi);       // (0 .. 1 round the ring)
                    if ((static_cast<int>(turn * 10.0) & 1) != 0) white = false;                                                   // (a gap shows the dark edge)
                }
                renderer.fill_rect(cx + dx, cy + dy, 1, 1, white ? assets::ColorRGBA{255, 255, 255, 255} : assets::ColorRGBA{18, 14, 20, 255});
            }
        }
    }

    if (!tactical_pings_.empty() || attack_alerts_.has_visible_pulse(attack_alert_clock_ms_)) {
        renderer.set_clip_rect(rx, ry, rw, rh);
        if (attack_alerts_.has_visible_pulse(attack_alert_clock_ms_)) {
            render_radar_attack_alerts(renderer, rx, ry, rw, rh, world_w_px, world_h_px, false);
        }
        if (!tactical_pings_.empty()) {
            render_radar_pings(renderer, rx, ry, rw, rh, world_w_px, world_h_px);
        }
        renderer.clear_clip_rect();
    }
}

void HUD::render_radar_modern_3d(IRenderer& renderer, const sim::WorldState& world,
                                 const ViewportCamera& camera, const LayoutRect& mini) {
    if (mini.w <= 0 || mini.h <= 0) return;
    if (world.width == 0 || world.height == 0 || world.cells.size() != static_cast<size_t>(world.width) * world.height) {
        renderer.fill_rect(mini.x, mini.y, mini.w, mini.h, {9, 13, 19, 255});
        return;
    }

    const int32_t map_w = static_cast<int32_t>(world.width);
    const int32_t map_h = static_cast<int32_t>(world.height);
    const int32_t rx = mini.x, ry = mini.y;
    const int32_t rw = mini.w, rh = mini.h;
    const size_t pixel_count = static_cast<size_t>(rw) * static_cast<size_t>(rh);

    radar_map_w_ = world.width;
    radar_map_h_ = world.height;

    const int64_t world_w_px = static_cast<int64_t>(map_w) * 32;
    const int64_t world_h_px = static_cast<int64_t>(map_h) * 32;
    auto to_image_x = [&](int64_t world_px) -> int32_t { return static_cast<int32_t>(world_px * rw / world_w_px); };
    auto to_image_y = [&](int64_t world_px) -> int32_t { return static_cast<int32_t>(world_px * rh / world_h_px); };

    const uint64_t sim_tick = (sim_query_ != nullptr) ? sim_query_->current_tick()
                                                      : std::numeric_limits<uint64_t>::max();
    const uint64_t custom_hash = hash_modern_custom_colors(custom_team_colors_);
    const bool fog = world.fog_of_war_enabled;
    const bool fog_tactical = world.fog_of_war_enabled && world.fog_tactical;
    const size_t fog_src_size = (fog_tactical && !world.fog_visibility.empty()) ? world.fog_visibility.size() : world.fog_revealed.size();
    const bool meta_match =
        radar_3d_frame_valid_ &&
        radar_3d_frame_rev_ != 0u &&
        radar_3d_map_w_ == world.width &&
        radar_3d_map_h_ == world.height &&
        radar_3d_cache_w_ == static_cast<uint32_t>(rw) &&
        radar_3d_cache_h_ == static_cast<uint32_t>(rh) &&
        radar_3d_frame_rgba_.size() == pixel_count * 4u &&
        radar_3d_frame_fog_ == fog &&
        radar_3d_frame_fog_tactical_ == fog_tactical &&
        radar_3d_frame_fog_size_ == fog_src_size &&
        radar_3d_frame_local_player_ == local_player_id_ &&
        radar_3d_frame_custom_hash_ == custom_hash &&
        radar_3d_frame_plants_count_ == world.plants.size() &&
        radar_3d_frame_hills_count_ == world.anthills.size() &&
        radar_3d_frame_alliances_ == world.player_alliances &&
        radar_3d_frame_alliance_masks_ == world.player_alliance_masks;

    // Fast O(1) hit between 20 Hz simulation ticks; on tick boundaries check tactical layer +
    // quantized minimap ant pixel coordinates so sub-pixel movement skips upload completely, and
    // ant-only pixel movement reuses the cached tactical layer (skipping passes 1..5).
    bool frame_cache_hit = meta_match &&
        sim_tick != std::numeric_limits<uint64_t>::max() &&
        radar_3d_frame_tick_ == sim_tick &&
        radar_3d_frame_time_ms_ == world.match_time_remaining_ms;
    uint64_t tactical_hash = 0u;
    uint64_t combined_hash = 0u;
    if (!frame_cache_hit) {
        radar_3d_visible_ants_.clear();
        if (radar_3d_visible_ants_.capacity() < world.ants.size()) {
            radar_3d_visible_ants_.reserve(world.ants.size());
        }
        uint64_t ants_px_hash = 14695981039346656037ull;
        for (const auto& ant : world.ants) {
            if (fog && ant.player_id != local_player_id_ && !world.are_allies(local_player_id_, ant.player_id) &&
                !world.is_tile_visible(ant.px / 32, ant.py / 32)) {
                continue;
            }
            const int32_t ax = std::clamp(to_image_x(ant.px), 2, std::max(2, rw - 3));
            const int32_t ay = std::clamp(to_image_y(ant.py), 2, std::max(2, rh - 3));
            radar_3d_visible_ants_.push_back(RadarAntDot{ax, ay, ant.player_id});
            const uint64_t dot_pack = static_cast<uint64_t>(static_cast<uint32_t>(ax)) |
                                      (static_cast<uint64_t>(static_cast<uint32_t>(ay)) << 16u) |
                                      (static_cast<uint64_t>(ant.player_id) << 32u);
            ants_px_hash = (ants_px_hash ^ dot_pack) * 1099511628211ull;
        }
        tactical_hash = hash_modern_tactical(world, custom_hash, local_player_id_);
        combined_hash = (tactical_hash ^ ants_px_hash) * 1099511628211ull;
        if (meta_match && radar_3d_frame_ants_hash_ == combined_hash) {
            radar_3d_frame_tick_ = sim_tick;
            radar_3d_frame_time_ms_ = world.match_time_remaining_ms;
            frame_cache_hit = true;
        }
    }

    if (!frame_cache_hit) {
    // Reuse cached terrain+objects+plants+fog+anthills layer when only ant dots moved.
    const std::vector<uint8_t>* cached_tactical = tactical_layer_cache().find(tactical_hash, rw, rh);
    if (cached_tactical != nullptr) {
        radar_3d_map_w_ = world.width;
        radar_3d_map_h_ = world.height;
        radar_3d_cache_w_ = static_cast<uint32_t>(rw);
        radar_3d_cache_h_ = static_cast<uint32_t>(rh);
        radar_3d_frame_rgba_ = *cached_tactical;
    } else {
    // 1. Cached aerial miniature-garden terrain base (sub-tile bilinear biome blending, bathymetric water, relief shading)
    const uint64_t terrain_hash = hash_modern_terrain(world);
    if (radar_3d_map_w_ != world.width || radar_3d_map_h_ != world.height ||
        radar_3d_cache_w_ != static_cast<uint32_t>(rw) || radar_3d_cache_h_ != static_cast<uint32_t>(rh) ||
        radar_3d_terrain_hash_ != terrain_hash || radar_3d_base_rgba_.size() != pixel_count * 4u) {
        radar_3d_frame_valid_ = false;
        radar_3d_map_w_ = world.width;
        radar_3d_map_h_ = world.height;
        radar_3d_cache_w_ = static_cast<uint32_t>(rw);
        radar_3d_cache_h_ = static_cast<uint32_t>(rh);
        radar_3d_terrain_hash_ = terrain_hash;
        radar_3d_base_rgba_.assign(pixel_count * 4u, 255u);

        const size_t total_cells = static_cast<size_t>(map_w) * static_cast<size_t>(map_h);
        std::vector<uint8_t> cls_grid(total_cells, 0u);
        std::vector<uint8_t> obstacle_grid(total_cells, 0u);
        std::vector<uint8_t> water_dist_chamfer(total_cells, 0u);
        std::vector<float> elev(total_cells, 0.18f);
        std::vector<uint8_t> wet_bank(total_cells, 0u);
        std::vector<uint8_t> stone_edge(total_cells, 0u);

        for (int32_t cy = 0; cy < map_h; ++cy) {
            for (int32_t cx = 0; cx < map_w; ++cx) {
                const size_t idx = static_cast<size_t>(cy) * static_cast<size_t>(map_w) + static_cast<size_t>(cx);
                const auto& cell = world.cells[idx];
                const uint8_t c = modern_terrain_class(cell);
                cls_grid[idx] = c;
                obstacle_grid[idx] = (cell.terrain_type == sim::TERRAIN_OBSTACLE) ? uint8_t{1} : uint8_t{0};
                water_dist_chamfer[idx] = (c == 2u) ? uint8_t{24} : uint8_t{0};
            }
        }

        // 2-pass Chamfer 3-4 shore distance transform for smooth, circular bathymetric gradients
        const size_t stride = static_cast<size_t>(map_w);
        for (int32_t cy = 0; cy < map_h; ++cy) {
            for (int32_t cx = 0; cx < map_w; ++cx) {
                const size_t idx = static_cast<size_t>(cy) * stride + static_cast<size_t>(cx);
                if (water_dist_chamfer[idx] == 0u) continue;
                uint8_t d = water_dist_chamfer[idx];
                if (cx > 0) d = std::min<uint8_t>(d, static_cast<uint8_t>(water_dist_chamfer[idx - 1u] + 3u));
                if (cy > 0) d = std::min<uint8_t>(d, static_cast<uint8_t>(water_dist_chamfer[idx - stride] + 3u));
                if (cx > 0 && cy > 0) d = std::min<uint8_t>(d, static_cast<uint8_t>(water_dist_chamfer[idx - stride - 1u] + 4u));
                if (cx + 1 < map_w && cy > 0) d = std::min<uint8_t>(d, static_cast<uint8_t>(water_dist_chamfer[idx - stride + 1u] + 4u));
                water_dist_chamfer[idx] = std::min<uint8_t>(d, uint8_t{24});
            }
        }
        for (int32_t cy = map_h - 1; cy >= 0; --cy) {
            for (int32_t cx = map_w - 1; cx >= 0; --cx) {
                const size_t idx = static_cast<size_t>(cy) * stride + static_cast<size_t>(cx);
                if (water_dist_chamfer[idx] == 0u) continue;
                uint8_t d = water_dist_chamfer[idx];
                if (cx + 1 < map_w) d = std::min<uint8_t>(d, static_cast<uint8_t>(water_dist_chamfer[idx + 1u] + 3u));
                if (cy + 1 < map_h) d = std::min<uint8_t>(d, static_cast<uint8_t>(water_dist_chamfer[idx + stride] + 3u));
                if (cx + 1 < map_w && cy + 1 < map_h) d = std::min<uint8_t>(d, static_cast<uint8_t>(water_dist_chamfer[idx + stride + 1u] + 4u));
                if (cx > 0 && cy + 1 < map_h) d = std::min<uint8_t>(d, static_cast<uint8_t>(water_dist_chamfer[idx + stride - 1u] + 4u));
                water_dist_chamfer[idx] = std::min<uint8_t>(d, uint8_t{24});
            }
        }

        // Compute continuous elevation, wet-bank proximity, and mossy stone-edge mask
        for (int32_t cy = 0; cy < map_h; ++cy) {
            for (int32_t cx = 0; cx < map_w; ++cx) {
                const size_t idx = static_cast<size_t>(cy) * stride + static_cast<size_t>(cx);
                const uint8_t c = cls_grid[idx];
                if (obstacle_grid[idx] != 0u) {
                    elev[idx] = 1.05f;
                } else {
                    switch (c) {
                        case 2u: {
                            const float depth_frac = std::min(static_cast<float>(water_dist_chamfer[idx]) / 12.0f, 1.0f);
                            elev[idx] = -0.95f - 0.25f * depth_frac;
                            break;
                        }
                        case 3u: elev[idx] = -0.22f; break;
                        case 4u: elev[idx] = 0.06f; break;
                        case 1u: elev[idx] = 0.68f; break;
                        default: elev[idx] = 0.18f; break;
                    }
                }

                if (c != 2u) {
                    bool adj_water = false;
                    bool adj_stone = false;
                    for (int32_t dy = -1; dy <= 1; ++dy) {
                        const int32_t ny = cy + dy;
                        if (ny < 0 || ny >= map_h) continue;
                        for (int32_t dx = -1; dx <= 1; ++dx) {
                            if (dx == 0 && dy == 0) continue;
                            const int32_t nx = cx + dx;
                            if (nx < 0 || nx >= map_w) continue;
                            const size_t nidx = static_cast<size_t>(ny) * stride + static_cast<size_t>(nx);
                            if (cls_grid[nidx] == 2u) adj_water = true;
                            if (cls_grid[nidx] == 1u || obstacle_grid[nidx] != 0u) adj_stone = true;
                        }
                    }
                    wet_bank[idx] = adj_water ? uint8_t{1} : uint8_t{0};
                    if (c == 0u || c == 4u) {
                        stone_edge[idx] = adj_stone ? uint8_t{1} : uint8_t{0};
                    }
                }
            }
        }

        auto sample_elev_bilinear = [&](float fx, float fy) -> float {
            const float gx = std::clamp(fx, 0.0f, static_cast<float>(map_w - 1));
            const float gy = std::clamp(fy, 0.0f, static_cast<float>(map_h - 1));
            const int32_t x0 = static_cast<int32_t>(std::floor(gx));
            const int32_t y0 = static_cast<int32_t>(std::floor(gy));
            const int32_t x1 = std::min(x0 + 1, map_w - 1);
            const int32_t y1 = std::min(y0 + 1, map_h - 1);
            const float tx = gx - static_cast<float>(x0);
            const float ty = gy - static_cast<float>(y0);
            const float e00 = elev[static_cast<size_t>(y0) * stride + static_cast<size_t>(x0)];
            const float e10 = elev[static_cast<size_t>(y0) * stride + static_cast<size_t>(x1)];
            const float e01 = elev[static_cast<size_t>(y1) * stride + static_cast<size_t>(x0)];
            const float e11 = elev[static_cast<size_t>(y1) * stride + static_cast<size_t>(x1)];
            const float top = e00 + (e10 - e00) * tx;
            const float bot = e01 + (e11 - e01) * tx;
            return top + (bot - top) * ty;
        };
        auto sample_water_dist = [&](float fx, float fy) -> float {
            const float gx = std::clamp(fx, 0.0f, static_cast<float>(map_w - 1));
            const float gy = std::clamp(fy, 0.0f, static_cast<float>(map_h - 1));
            const int32_t x0 = static_cast<int32_t>(std::floor(gx));
            const int32_t y0 = static_cast<int32_t>(std::floor(gy));
            const int32_t x1 = std::min(x0 + 1, map_w - 1);
            const int32_t y1 = std::min(y0 + 1, map_h - 1);
            const float tx = gx - static_cast<float>(x0);
            const float ty = gy - static_cast<float>(y0);
            const float d00 = static_cast<float>(water_dist_chamfer[static_cast<size_t>(y0) * stride + static_cast<size_t>(x0)]) / 3.0f;
            const float d10 = static_cast<float>(water_dist_chamfer[static_cast<size_t>(y0) * stride + static_cast<size_t>(x1)]) / 3.0f;
            const float d01 = static_cast<float>(water_dist_chamfer[static_cast<size_t>(y1) * stride + static_cast<size_t>(x0)]) / 3.0f;
            const float d11 = static_cast<float>(water_dist_chamfer[static_cast<size_t>(y1) * stride + static_cast<size_t>(x1)]) / 3.0f;
            const float top = d00 + (d10 - d00) * tx;
            const float bot = d01 + (d11 - d01) * tx;
            return top + (bot - top) * ty;
        };

        const uint32_t map_seed = world.width * 73856093u ^ world.height * 19349663u;
        for (int32_t y = 0; y < rh; ++y) {
            const float fy = (static_cast<float>(y) + 0.5f) * static_cast<float>(map_h) / static_cast<float>(rh) - 0.5f;
            const float gy = std::clamp(fy, 0.0f, static_cast<float>(map_h - 1));
            const int32_t y0 = static_cast<int32_t>(std::floor(gy));
            const int32_t y1 = std::min(y0 + 1, map_h - 1);
            const float ty = gy - static_cast<float>(y0);
            for (int32_t x = 0; x < rw; ++x) {
                const float fx = (static_cast<float>(x) + 0.5f) * static_cast<float>(map_w) / static_cast<float>(rw) - 0.5f;
                const float gx = std::clamp(fx, 0.0f, static_cast<float>(map_w - 1));
                const int32_t x0 = static_cast<int32_t>(std::floor(gx));
                const int32_t x1 = std::min(x0 + 1, map_w - 1);
                const float tx = gx - static_cast<float>(x0);

                const float w00 = (1.0f - tx) * (1.0f - ty);
                const float w10 = tx * (1.0f - ty);
                const float w01 = (1.0f - tx) * ty;
                const float w11 = tx * ty;

                const size_t i00 = static_cast<size_t>(y0) * stride + static_cast<size_t>(x0);
                const size_t i10 = static_cast<size_t>(y0) * stride + static_cast<size_t>(x1);
                const size_t i01 = static_cast<size_t>(y1) * stride + static_cast<size_t>(x0);
                const size_t i11 = static_cast<size_t>(y1) * stride + static_cast<size_t>(x1);

                std::array<float, 5> w_cls = {{0.0f, 0.0f, 0.0f, 0.0f, 0.0f}};
                w_cls[static_cast<size_t>(cls_grid[i00])] += w00;
                w_cls[static_cast<size_t>(cls_grid[i10])] += w10;
                w_cls[static_cast<size_t>(cls_grid[i01])] += w01;
                w_cls[static_cast<size_t>(cls_grid[i11])] += w11;

                const float w_earth = w_cls[0];
                const float w_slate = w_cls[1];
                const float w_water = w_cls[2];
                const float w_mud = w_cls[3];
                const float w_gravel = w_cls[4];
                const float w_wet = static_cast<float>(wet_bank[i00]) * w00 + static_cast<float>(wet_bank[i10]) * w10 +
                                    static_cast<float>(wet_bank[i01]) * w01 + static_cast<float>(wet_bank[i11]) * w11;
                const float w_moss = static_cast<float>(stone_edge[i00]) * w00 + static_cast<float>(stone_edge[i10]) * w10 +
                                     static_cast<float>(stone_edge[i01]) * w01 + static_cast<float>(stone_edge[i11]) * w11;

                // 3-octave organic soil/meadow mottling & fine sandy grain
                const float n_macro = value_noise_2d(fx * 0.28f, fy * 0.28f, map_seed);
                const float n_mid = value_noise_2d(fx * 0.85f, fy * 0.85f, map_seed + 17u);
                const float n_fine = value_noise_2d(static_cast<float>(x) * 0.72f, static_cast<float>(y) * 0.72f, map_seed + 53u);
                const float mottle = n_macro * 0.52f + n_mid * 0.32f + n_fine * 0.16f;
                const float coast_warp = (n_mid - 0.5f) * 0.12f + (n_fine - 0.5f) * 0.04f;

                // Painted Cartography: ochre earth, warm mud and cool slate
                Rgb earth_col = lerp_rgb(Rgb{146, 132, 89}, Rgb{156, 130, 91}, mottle);
                if (w_moss > 0.01f) {
                    earth_col = lerp_rgb(earth_col, Rgb{113, 125, 76}, std::clamp(w_moss * 0.34f, 0.0f, 0.34f));
                }
                Rgb gravel_col = lerp_rgb(Rgb{162, 142, 104}, Rgb{181, 159, 121}, mottle);
                gravel_col = shade_rgb(gravel_col, static_cast<int32_t>(std::lround((n_fine - 0.5f) * 10.0f)));
                const Rgb mud_col = lerp_rgb(Rgb{73, 66, 63}, Rgb{90, 81, 78}, mottle);
                const Rgb slate_col = lerp_rgb(Rgb{87, 91, 100}, Rgb{111, 116, 126}, n_mid * 0.55f + n_fine * 0.45f);

                // Smooth sub-tile land biome blending (organic mud borders, paths, and stone ledges)
                const float w_land_raw = w_earth + w_gravel + w_mud + w_slate;
                Rgb land_col = earth_col;
                if (w_land_raw > 0.001f) {
                    const float base_sum = w_earth + w_gravel;
                    if (base_sum > 0.001f) {
                        land_col = lerp_rgb(earth_col, gravel_col, w_gravel / base_sum);
                    } else {
                        land_col = (w_mud >= w_slate) ? mud_col : slate_col;
                    }
                    if (w_mud > 0.001f) {
                        const float mud_t = smoothstep_f(0.10f, 0.90f, (w_mud / w_land_raw) + coast_warp * 0.5f);
                        land_col = lerp_rgb(land_col, mud_col, mud_t);
                    }
                    if (w_slate > 0.001f) {
                        const float slate_t = smoothstep_f(0.18f, 0.82f, (w_slate / w_land_raw) + coast_warp * 0.4f);
                        land_col = lerp_rgb(land_col, slate_col, slate_t);
                    }
                }

                // Crisp wet-bank soil darkening along water shorelines
                const float shore_wet = std::clamp(w_water * 1.45f + w_wet * 0.48f, 0.0f, 1.0f);
                if (shore_wet > 0.02f) {
                    land_col = lerp_rgb(land_col, Rgb{83, 67, 49}, shore_wet * 0.40f);
                }

                // Soft NW -> SE directional terrain relief shading from continuous bilinear elevation
                const float e_nw = sample_elev_bilinear(fx - 0.65f, fy - 0.65f);
                const float e_se = sample_elev_bilinear(fx + 0.65f, fy + 0.65f);
                const float slope = e_se - e_nw;
                const int32_t land_shade = std::clamp(
                    static_cast<int32_t>(std::lround(slope * 18.0f + (n_fine - 0.5f) * 5.0f)), -22, 18);
                land_col = shade_rgb(land_col, land_shade);

                // Smooth bathymetric shallow-turquoise to deep-sapphire water with shoreline foam & ripple sheen
                const float water_alpha = (w_water > 0.001f)
                    ? smoothstep_f(0.38f, 0.60f, w_water + coast_warp)
                    : 0.0f;

                Rgb col = land_col;
                if (water_alpha > 0.001f) {
                    const float d_smooth = sample_water_dist(fx, fy);
                    const float t_mid = std::clamp((d_smooth - 0.45f) / 1.55f, 0.0f, 1.0f);
                    const float t_deep = std::clamp((d_smooth - 1.85f) / 1.95f, 0.0f, 1.0f);
                    Rgb water_col = lerp_rgb(Rgb{61, 157, 193}, Rgb{32, 103, 157}, t_mid);
                    water_col = lerp_rgb(water_col, Rgb{21, 61, 112}, t_deep);

                    if (d_smooth < 1.25f) {
                        const float foam = smoothstep_f(1.22f, 0.40f, d_smooth) * (0.16f + 0.24f * n_mid);
                        water_col = lerp_rgb(water_col, Rgb{138, 210, 234}, std::clamp(foam, 0.0f, 0.34f));
                    }

                    const float ripple = value_noise_2d(fx * 1.45f + fy * 0.35f, fy * 3.1f - fx * 0.25f, map_seed + 91u);
                    const int32_t water_shade = std::clamp(static_cast<int32_t>(std::lround(slope * 9.0f)), -12, 8) +
                                                static_cast<int32_t>(std::lround((ripple - 0.5f) * 12.0f));
                    water_col = shade_rgb(water_col, water_shade);
                    col = lerp_rgb(land_col, water_col, water_alpha);
                }

                set_rgba_px(radar_3d_base_rgba_, rw, rh, x, y, col);
            }
        }
    }

    // 2. Cached tactical layer (rebuilt only when terrain, objects, plants, fog, or anthills change)
    radar_3d_frame_rgba_.resize(radar_3d_base_rgba_.size());
    std::copy(radar_3d_base_rgba_.begin(), radar_3d_base_rgba_.end(), radar_3d_frame_rgba_.begin());
    std::vector<uint8_t>& rgba = radar_3d_frame_rgba_;

    auto cell_has_same_obj = [&](int32_t nx, int32_t ny, uint16_t id) -> bool {
        if (nx < 0 || ny < 0 || nx >= map_w || ny >= map_h) return false;
        const auto& nc = world.cells[static_cast<size_t>(ny) * static_cast<size_t>(map_w) + static_cast<size_t>(nx)];
        return minimap_object_id(nc) == id;
    };

    // Pass 2a: Collect strictly fog- and bomb-fair visible object IDs per minimap pixel
    radar_3d_vis_obj_.assign(pixel_count, kMinimapNoObject);
    std::vector<uint16_t>& vis_obj = radar_3d_vis_obj_;
    for (int32_t y = 0; y < rh; ++y) {
        const int32_t cy = std::min<int32_t>(map_h - 1, y * map_h / rh);
        for (int32_t x = 0; x < rw; ++x) {
            const int32_t cx = std::min<int32_t>(map_w - 1, x * map_w / rw);
            const auto& cell = world.cells[static_cast<size_t>(cy) * static_cast<size_t>(map_w) + static_cast<size_t>(cx)];
            const uint8_t vis = fog ? world.tile_visibility(cx, cy) : uint8_t{2};
            const bool explored = vis >= 1u;
            const bool active_vis = vis >= 2u;
            const uint16_t id = minimap_object_id(cell);

            // Strict fog & bomb fairness: bombs are never shown; food/power-ups/fire walls stay hidden in unexplored;
            // Only projected snapshots can supply remembered pickups and enemy fire.
            bool show_object = id != kMinimapNoObject && !minimap_is_bomb(id) && !is_start_marker_tile(id);
            const uint8_t flags = show_object ? sim::movement::tile_flags_of(id) : uint8_t{0};
            if (show_object && !explored) {
                show_object = (flags & (sim::movement::kTileFlagFood | sim::movement::kTileFlagPowerUp)) == 0u &&
                              id != sim::TILE_FIREWALL && id != sim::TILE_LUNCHBOX;
            } else if (show_object && !active_vis && !world.visual_fog_memory) {
                const bool allied_fire = id == sim::TILE_FIREWALL && cell.interactive_owner < sim::MAX_PLAYERS &&
                                         world.are_allies(local_player_id_, cell.interactive_owner);
                show_object = (world.explored_start || (flags & sim::movement::kTileFlagPowerUp) == 0u) &&
                              (id != sim::TILE_FIREWALL || allied_fire);
            }
            if (!show_object || is_anthill_tile(id)) continue;

            const bool is_bridge = sim::movement::is_bridge_tile(id);
            const bool is_fire = (id == sim::TILE_FIREWALL);
            const bool is_food = ((flags & sim::movement::kTileFlagFood) != 0u) || (id == sim::TILE_LUNCHBOX);
            const bool is_powerup = (flags & sim::movement::kTileFlagPowerUp) != 0u;
            const bool is_foliage = is_foliage_tile(id);
            const bool known_obj = minimap_object_entry(id) != 0u;
            if (!is_bridge && !is_fire && !is_food && !is_powerup && !is_foliage && !known_obj) {
                continue;  // Invisible placeholders (e.g. TILE_RESERVED) stay terrain-colored
            }
            vis_obj[static_cast<size_t>(y) * static_cast<size_t>(rw) + static_cast<size_t>(x)] = id;
        }
    }

    // Pass 2b: Cast soft SE ground drop shadows beneath visible raised objects (rocks, toys, food, bridges, foliage)
    constexpr Rgb kGroundShadow{14, 18, 22};
    for (int32_t y = 0; y < rh; ++y) {
        for (int32_t x = 0; x < rw; ++x) {
            const uint16_t id = vis_obj[static_cast<size_t>(y) * static_cast<size_t>(rw) + static_cast<size_t>(x)];
            if (id == kMinimapNoObject || id == sim::TILE_FIREWALL) continue;
            const uint8_t flags = sim::movement::tile_flags_of(id);
            if ((flags & sim::movement::kTileFlagPowerUp) != 0u) continue;
            const int32_t sx1 = x + 1, sy1 = y + 1;
            if (sx1 < rw && sy1 < rh &&
                vis_obj[static_cast<size_t>(sy1) * static_cast<size_t>(rw) + static_cast<size_t>(sx1)] == kMinimapNoObject) {
                blend_rgba_px(rgba, rw, rh, sx1, sy1, kGroundShadow, 78u);
            }
            const int32_t sx2 = x + 2, sy2 = y + 2;
            if (sx2 < rw && sy2 < rh &&
                vis_obj[static_cast<size_t>(sy2) * static_cast<size_t>(rw) + static_cast<size_t>(sx2)] == kMinimapNoObject) {
                blend_rgba_px(rgba, rw, rh, sx2, sy2, kGroundShadow, 34u);
            }
        }
    }

    // Pass 2c: Draw crisp sunlit/beveled visible objects on top of terrain + drop shadows
    for (int32_t y = 0; y < rh; ++y) {
        const int32_t cy = std::min<int32_t>(map_h - 1, y * map_h / rh);
        for (int32_t x = 0; x < rw; ++x) {
            const uint16_t id = vis_obj[static_cast<size_t>(y) * static_cast<size_t>(rw) + static_cast<size_t>(x)];
            if (id == kMinimapNoObject) continue;
            const int32_t cx = std::min<int32_t>(map_w - 1, x * map_w / rw);
            const uint8_t flags = sim::movement::tile_flags_of(id);

            const bool is_bridge = sim::movement::is_bridge_tile(id);
            const bool is_fire = (id == sim::TILE_FIREWALL);
            const bool is_food = ((flags & sim::movement::kTileFlagFood) != 0u) || (id == sim::TILE_LUNCHBOX);
            const bool is_powerup = (flags & sim::movement::kTileFlagPowerUp) != 0u;
            const bool is_foliage = is_foliage_tile(id);

            const float micro = hash2d_01(x, y, 31u);
            const bool nw_edge = !cell_has_same_obj(cx - 1, cy, id) || !cell_has_same_obj(cx, cy - 1, id);
            const bool se_edge = !cell_has_same_obj(cx + 1, cy, id) || !cell_has_same_obj(cx, cy + 1, id);

            if (is_bridge) {
                const float plank = (((x + y) & 1) == 0) ? 0.65f : 0.35f;
                Rgb col = lerp_rgb(Rgb{165, 109, 55}, Rgb{196, 142, 79}, micro * 0.55f + plank * 0.45f);
                if (nw_edge) col = shade_rgb(col, 14);
                else if (se_edge) col = shade_rgb(col, -20);
                set_rgba_px(rgba, rw, rh, x, y, col);
            } else if (is_fire) {
                const Rgb col = (!nw_edge && !se_edge)
                    ? Rgb{255, 202, 76}
                    : lerp_rgb(Rgb{238, 110, 34}, Rgb{252, 148, 52}, micro);
                set_rgba_px(rgba, rw, rh, x, y, col);
            } else if (is_food) {
                Rgb col = lerp_rgb(Rgb{228, 176, 68}, Rgb{244, 198, 90}, micro);
                if (nw_edge) col = Rgb{252, 218, 120};
                else if (se_edge) col = Rgb{192, 140, 46};
                set_rgba_px(rgba, rw, rh, x, y, col);
            } else if (is_powerup) {
                const Rgb col = nw_edge ? Rgb{156, 246, 252} : Rgb{74, 218, 236};
                set_rgba_px(rgba, rw, rh, x, y, col);
            } else if (is_foliage) {
                Rgb col = lerp_rgb(Rgb{52, 118, 56}, Rgb{76, 152, 72}, micro);
                if (nw_edge) col = shade_rgb(col, 12);
                else if (se_edge) col = shade_rgb(col, -18);
                blend_rgba_px(rgba, rw, rh, x, y, col, 228u);
            } else if (is_rock_tile(id)) {
                Rgb col = lerp_rgb(Rgb{94, 102, 116}, Rgb{114, 122, 138}, micro);
                if (nw_edge) col = shade_rgb(col, 20);
                else if (se_edge) col = shade_rgb(col, -24);
                set_rgba_px(rgba, rw, rh, x, y, col);
            } else {
                // Toys / decorative static obstacles
                Rgb col = lerp_rgb(Rgb{118, 106, 92}, Rgb{138, 124, 108}, micro);
                if (nw_edge) col = shade_rgb(col, 16);
                else if (se_edge) col = shade_rgb(col, -20);
                set_rgba_px(rgba, rw, rh, x, y, col);
            }
        }
    }

    // 3. Lush multi-pixel shaded foliage canopies for map plants (flowers with subtle petal flecks & deep clover clusters)
    constexpr std::array<Rgb, 4> kFlowerPetals = {{
        Rgb{238, 134, 174},  // Soft rose pink
        Rgb{246, 208, 86},   // Sunlit buttercup gold
        Rgb{194, 156, 238},  // Delicate garden lavender
        Rgb{244, 242, 232},  // Crisp daisy white
    }};
    for (const auto& plant : world.plants) {
        const uint16_t entry = minimap_object_entry(plant.tile_id);
        if ((entry >> 8u) == 0u) continue;
        const int32_t px = to_image_x(static_cast<int64_t>(plant.x) * 32 + 16);
        const int32_t py = to_image_y(static_cast<int64_t>(plant.y) * 32 + 16);
        const bool is_flower = is_flower_tile(plant.tile_id);
        const bool is_clover = is_clover_tile(plant.tile_id);

        // Soft SE leaf shadow
        blend_rgba_px(rgba, rw, rh, px + 1, py + 2, Rgb{16, 24, 18}, 64u);
        blend_rgba_px(rgba, rw, rh, px + 2, py + 1, Rgb{16, 24, 18}, 52u);

        if (is_clover) {
            // Darker emerald clover clusters with shaded foliage depth
            blend_rgba_px(rgba, rw, rh, px - 1, py - 1, Rgb{56, 124, 58}, 145u);
            blend_rgba_px(rgba, rw, rh, px,     py - 1, Rgb{58, 130, 60}, 180u);
            blend_rgba_px(rgba, rw, rh, px - 1, py,     Rgb{50, 118, 54}, 175u);
            blend_rgba_px(rgba, rw, rh, px,     py,     Rgb{42, 108, 48}, 215u);
            blend_rgba_px(rgba, rw, rh, px + 1, py,     Rgb{34, 92, 42},  170u);
            blend_rgba_px(rgba, rw, rh, px,     py + 1, Rgb{30, 84, 38},  170u);
            blend_rgba_px(rgba, rw, rh, px + 1, py + 1, Rgb{26, 74, 34},  120u);
        } else {
            // Rich sunlit foliage canopy (flowers & garden shrubs)
            blend_rgba_px(rgba, rw, rh, px - 1, py - 1, Rgb{78, 160, 78}, 140u);
            blend_rgba_px(rgba, rw, rh, px,     py - 1, Rgb{74, 154, 74}, 185u);
            blend_rgba_px(rgba, rw, rh, px - 1, py,     Rgb{66, 144, 68}, 180u);
            blend_rgba_px(rgba, rw, rh, px,     py,     Rgb{56, 134, 62}, 215u);
            blend_rgba_px(rgba, rw, rh, px + 1, py,     Rgb{44, 112, 50}, 170u);
            blend_rgba_px(rgba, rw, rh, px,     py + 1, Rgb{40, 102, 46}, 170u);
            blend_rgba_px(rgba, rw, rh, px + 1, py + 1, Rgb{32, 86, 38},  120u);

            if (is_flower) {
                const uint32_t p_hash = static_cast<uint32_t>(plant.tile_id) * 2654435761u ^
                                        (static_cast<uint32_t>(plant.x) * 31u + static_cast<uint32_t>(plant.y) * 17u);
                const Rgb petal = kFlowerPetals[static_cast<size_t>(p_hash & 3u)];
                blend_rgba_px(rgba, rw, rh, px, py, petal, 210u);
                if ((p_hash & 4u) != 0u) {
                    blend_rgba_px(rgba, rw, rh, px - 1, py, petal, 120u);
                } else {
                    blend_rgba_px(rgba, rw, rh, px, py - 1, petal, 120u);
                }
            }
        }
    }

    // 4. 3-State Fog of War shroud (0 = dark-earth Unexplored, 1 = dimmed Explored Shroud, 2 = Active Vision)
    if (fog) {
        auto pixel_vis = [&](int32_t x, int32_t y) -> uint8_t {
            const int32_t sx = std::clamp(x, 0, rw - 1);
            const int32_t sy = std::clamp(y, 0, rh - 1);
            const int32_t cx = std::min<int32_t>(map_w - 1, sx * map_w / rw);
            const int32_t cy = std::min<int32_t>(map_h - 1, sy * map_h / rh);
            return world.tile_visibility(cx, cy);
        };
        for (int32_t y = 0; y < rh; ++y) {
            const int32_t cy = std::min<int32_t>(map_h - 1, y * map_h / rh);
            for (int32_t x = 0; x < rw; ++x) {
                const int32_t cx = std::min<int32_t>(map_w - 1, x * map_w / rw);
                const uint8_t vis = world.tile_visibility(cx, cy);
                if (vis >= 2u) continue;
                const size_t idx = (static_cast<size_t>(y) * static_cast<size_t>(rw) + static_cast<size_t>(x)) * 4u;
                const Rgb src_px{rgba[idx], rgba[idx + 1u], rgba[idx + 2u]};
                Rgb veiled{};
                if (vis == 1u) {
                    const bool active_frontier = pixel_vis(x - 1, y) >= 2u || pixel_vis(x + 1, y) >= 2u ||
                                                 pixel_vis(x, y - 1) >= 2u || pixel_vis(x, y + 1) >= 2u;
                    veiled = apply_fog_explored_shroud(src_px, active_frontier);
                } else {
                    const bool frontier = pixel_vis(x - 1, y) >= 1u || pixel_vis(x + 1, y) >= 1u ||
                                          pixel_vis(x, y - 1) >= 1u || pixel_vis(x, y + 1) >= 1u;
                    veiled = apply_fog_shroud(src_px, frontier);
                }
                rgba[idx + 0u] = veiled.r;
                rgba[idx + 1u] = veiled.g;
                rgba[idx + 2u] = veiled.b;
            }
        }
    }

    draw_hat_markers(world, rgba, rw, rh);

    // 5. One square per colony, above the shroud.
    for (const auto& hill : world.anthills) {
        const int32_t hx = to_image_x(static_cast<int64_t>(hill.x) * 32 + 64);
        const int32_t hy = to_image_y(static_cast<int64_t>(hill.y) * 32 + 64);
        const bool hill_in_fog = fog && !world.is_tile_visible(static_cast<int32_t>(hill.x) + 1,
                                                               static_cast<int32_t>(hill.y) + 1);
        draw_modern_anthill_emblem(rgba, rw, rh, hx, hy, hill.team_id, hill_in_fog, custom_team_colors_);
    }
    tactical_layer_cache().store(tactical_hash, rw, rh, rgba);
    }

    // 6. Stamp crisp 3x3 haloed tactical Ant dots onto the cached tactical layer (~15 us)
    std::vector<uint8_t>& frame_rgba = radar_3d_frame_rgba_;
    for (const RadarAntDot& d : radar_3d_visible_ants_) {
        draw_modern_ant_halo(frame_rgba, rw, rh, d.x, d.y);
    }
    for (const RadarAntDot& d : radar_3d_visible_ants_) {
        if (d.team != local_player_id_) draw_modern_ant_dot(frame_rgba, rw, rh, d.x, d.y, d.team, custom_team_colors_);
    }
    for (const RadarAntDot& d : radar_3d_visible_ants_) {
        if (d.team == local_player_id_) draw_modern_ant_dot(frame_rgba, rw, rh, d.x, d.y, d.team, custom_team_colors_);
    }

    radar_3d_frame_tick_ = sim_tick;
    radar_3d_frame_time_ms_ = world.match_time_remaining_ms;
    radar_3d_frame_fog_ = fog;
    radar_3d_frame_fog_tactical_ = fog_tactical;
    radar_3d_frame_fog_size_ = fog_src_size;
    radar_3d_frame_local_player_ = local_player_id_;
    radar_3d_frame_custom_hash_ = custom_hash;
    radar_3d_frame_plants_count_ = world.plants.size();
    radar_3d_frame_hills_count_ = world.anthills.size();
    radar_3d_frame_alliances_ = world.player_alliances;
    radar_3d_frame_alliance_masks_ = world.player_alliance_masks;
    radar_3d_frame_ants_hash_ = combined_hash;
    radar_3d_frame_rev_ = next_radar_revision();
    radar_3d_frame_valid_ = true;
    }

    renderer.draw_rgba_image_cached(rx, ry, rw, rh, radar_3d_frame_rgba_.data(), radar_3d_frame_rev_);

    // 7. Crisp double-framed warm-white/gold Camera Viewport Box + optional Replay Ring
    renderer.set_clip_rect(rx, ry, rw, rh);
    const int32_t seen_w = zoom::visible(layout_.view().w, camera.zoom);
    const int32_t seen_h = zoom::visible(layout_.view().h, camera.zoom);
    int32_t fl, ft, fr, fb;
    if (world_w_px <= seen_w) {
        fl = rx;
        fr = rx + rw;
    } else {
        const int32_t frame_w = to_image_x(seen_w) + 1;
        fl = rx + to_image_x(static_cast<int32_t>(camera.x));
        fr = fl + frame_w;
        if (fr >= rx + rw) { fr = rx + rw; fl = fr - frame_w; }
    }
    if (world_h_px <= seen_h) {
        ft = ry;
        fb = ry + rh;
    } else {
        const int32_t frame_h = to_image_y(seen_h) + 1;
        ft = ry + to_image_y(static_cast<int32_t>(camera.y));
        fb = ft + frame_h;
        if (fb >= ry + rh) { fb = ry + rh; ft = fb - frame_h; }
    }
    fl = std::clamp(fl, rx, rx + rw - 1);
    fr = std::clamp(fr, fl + 1, rx + rw);
    ft = std::clamp(ft, ry, ry + rh - 1);
    fb = std::clamp(fb, ft + 1, ry + rh);
    const int32_t fw = fr - fl;
    const int32_t fh = fb - ft;

    if (fw >= 2 && fh >= 2) {
        renderer.draw_rect(fl - 1, ft - 1, fw + 2, fh + 2, assets::ColorRGBA{6, 10, 16, 200});
        if (fw >= 4 && fh >= 4) {
            renderer.draw_rect(fl + 1, ft + 1, fw - 2, fh - 2, assets::ColorRGBA{8, 12, 18, 140});
        }
        renderer.draw_rect(fl, ft, fw, fh, assets::ColorRGBA{255, 246, 214, 225});
        if (fw >= 8 && fh >= 8) {
            constexpr assets::ColorRGBA kTick{255, 228, 148, 255};
            renderer.fill_rect(fl, ft, 3, 1, kTick);
            renderer.fill_rect(fl, ft, 1, 3, kTick);
            renderer.fill_rect(fr - 3, ft, 3, 1, kTick);
            renderer.fill_rect(fr - 1, ft, 1, 3, kTick);
            renderer.fill_rect(fl, fb - 1, 3, 1, kTick);
            renderer.fill_rect(fl, fb - 3, 1, 3, kTick);
            renderer.fill_rect(fr - 3, fb - 1, 3, 1, kTick);
            renderer.fill_rect(fr - 1, fb - 3, 1, 3, kTick);
        }
    }

    if (ring_shown_) {
        const int32_t cx = rx + std::clamp(to_image_x(ring_x_), 0, rw - 1);
        const int32_t cy = ry + std::clamp(to_image_y(ring_y_), 0, rh - 1);
        constexpr double kPi = 3.14159265358979323846;
        for (int32_t dy = -7; dy <= 7; ++dy) {
            for (int32_t dx = -7; dx <= 7; ++dx) {
                const double d = std::hypot(static_cast<double>(dx), static_cast<double>(dy));
                if (d < 3.7 || d > 6.6) continue;
                bool white = d >= 4.5 && d <= 5.6;
                if (white && !ring_solid_) {
                    const double turn = (std::atan2(static_cast<double>(dy), static_cast<double>(dx)) + kPi) / (2.0 * kPi);
                    if ((static_cast<int>(turn * 10.0) & 1) != 0) white = false;
                }
                renderer.fill_rect(cx + dx, cy + dy, 1, 1,
                                   white ? assets::ColorRGBA{255, 246, 214, 240} : assets::ColorRGBA{10, 14, 20, 225});
            }
        }
    }
    if (attack_alerts_.has_visible_pulse(attack_alert_clock_ms_)) {
        render_radar_attack_alerts(renderer, rx, ry, rw, rh, world_w_px, world_h_px, true);
    }
    if (!tactical_pings_.empty()) {
        render_radar_pings(renderer, rx, ry, rw, rh, world_w_px, world_h_px);
    }
    renderer.clear_clip_rect();
}

void HUD::render_radar_pings(IRenderer& renderer, int32_t rx, int32_t ry, int32_t rw, int32_t rh,
                             int64_t world_w_px, int64_t world_h_px) const {
    if (tactical_pings_.empty() || rw <= 0 || rh <= 0 || world_w_px <= 0 || world_h_px <= 0) return;
    constexpr float kTwoPi = 6.28318530718f;
    for (const TacticalPing& p : tactical_pings_) {
        const uint64_t age_ms = (ping_clock_ms_ >= p.created_ms) ? (ping_clock_ms_ - p.created_ms) : 0u;
        if (age_ms > kPingDurationMs) continue;

        const float progress = static_cast<float>(age_ms) / static_cast<float>(kPingDurationMs);
        const float fade = (progress < 0.72f) ? 1.0f : std::clamp((1.0f - progress) / 0.28f, 0.0f, 1.0f);
        const assets::ColorRGBA col = ping_color(p.kind);

        const int32_t px = rx + std::clamp(static_cast<int32_t>((static_cast<int64_t>(std::lround(p.world_x)) * rw) / world_w_px), 0, rw - 1);
        const int32_t py = ry + std::clamp(static_cast<int32_t>((static_cast<int64_t>(std::lround(p.world_y)) * rh) / world_h_px), 0, rh - 1);

        // Two staggered expanding pulse rings on the minimap
        for (int32_t ring_i = 0; ring_i < 2; ++ring_i) {
            const float phase = std::fmod(progress * 2.5f + static_cast<float>(ring_i) * 0.5f, 1.0f);
            const float radius = 2.5f + phase * 13.0f;
            const uint8_t ring_a = static_cast<uint8_t>(std::lround(235.0f * (1.0f - phase) * fade));
            if (ring_a == 0) continue;
            const assets::ColorRGBA rc{col.r, col.g, col.b, ring_a};
            constexpr int32_t kSegs = 24;
            for (int32_t i = 0; i < kSegs; ++i) {
                const float angle = kTwoPi * (static_cast<float>(i) / static_cast<float>(kSegs));
                const int32_t x = px + static_cast<int32_t>(std::lround(std::cos(angle) * radius));
                const int32_t y = py + static_cast<int32_t>(std::lround(std::sin(angle) * radius));
                renderer.fill_rect(x, y, 1, 1, rc);
            }
        }

        // High-contrast center ping dot
        const uint8_t solid_a = static_cast<uint8_t>(std::lround(255.0f * fade));
        renderer.fill_rect(px - 2, py - 2, 5, 5, assets::ColorRGBA{4, 7, 10, static_cast<uint8_t>(std::lround(220.0f * fade))});
        renderer.fill_rect(px - 1, py - 1, 3, 3, assets::ColorRGBA{col.r, col.g, col.b, solid_a});
    }
}

namespace {

// Paint the difference between two centered scanlines. A half-width of -1
// means an empty row, so the caps meet without double-blending the axis.
void draw_alert_band(IRenderer& renderer, int32_t cx, int32_t row, int32_t inner, int32_t outer,
                     assets::ColorRGBA color) {
    if (outer <= inner || color.a == 0) return;
    if (inner < 0) {
        renderer.fill_rect(cx - outer, row, 2 * outer + 1, 1, color);
    } else {
        renderer.fill_rect(cx - outer, row, outer - inner, 1, color);
        renderer.fill_rect(cx + inner + 1, row, outer - inner, 1, color);
    }
}

void draw_alert_wave(IRenderer& renderer, int32_t cx, int32_t cy, double radius, int32_t stroke,
                     assets::ColorRGBA core, assets::ColorRGBA rim) {
    if (core.a == 0u) return;
    const double stroke_d = static_cast<double>(stroke);
    const double edge = radius + 0.5 * stroke_d;
    const double outside = edge + 1.0;
    const int32_t extent = static_cast<int32_t>(outside);
    for (int32_t offset = -extent; offset <= extent; ++offset) {
        const double offset_d = static_cast<double>(offset);
        const double vertical_sq = offset_d * offset_d;
        const auto half_width = [vertical_sq](double boundary) -> int32_t {
            const double horizontal_sq = boundary * boundary - vertical_sq;
            return horizontal_sq < 0.0 ? -1 : static_cast<int32_t>(std::sqrt(horizontal_sq));
        };
        const int32_t split = half_width(edge);
        draw_alert_band(renderer, cx, cy + offset, half_width(edge - stroke_d), split, core);
        draw_alert_band(renderer, cx, cy + offset, split, half_width(outside), rim);
    }
}

}  // namespace

void HUD::render_radar_attack_alerts(IRenderer& renderer, int32_t rx, int32_t ry, int32_t rw, int32_t rh,
                                     int64_t world_w_px, int64_t world_h_px, bool modern_3d) const {
    if (attack_alerts_.empty() || rw <= 0 || rh <= 0 || world_w_px <= 0 || world_h_px <= 0) return;
    constexpr uint64_t kCycleMs = 1240u;
    constexpr Rgb kInk{24, 10, 20};
    const int32_t side = std::min(rw, rh);
    const int32_t stroke = modern_3d ? std::clamp(side / 96, 1, 3) : 1;
    const double reach = std::max(12.0, static_cast<double>(side) * (modern_3d ? 0.16 : 0.14));

    // The tracker stores the newest cluster first. Give it priority at overlaps.
    for (size_t remaining = attack_alerts_.count(); remaining > 0u; --remaining) {
        const AttackAlert& alert = attack_alerts_.at(remaining - 1u);
        if (!AttackAlertTracker::is_pulse_visible(alert, attack_alert_clock_ms_)) continue;

        const int32_t cx = rx + std::clamp(static_cast<int32_t>(
            (static_cast<int64_t>(alert.world_x) * static_cast<int64_t>(rw)) / world_w_px), 0, rw - 1);
        const int32_t cy = ry + std::clamp(static_cast<int32_t>(
            (static_cast<int64_t>(alert.world_y) * static_cast<int64_t>(rh)) / world_h_px), 0, rh - 1);
        const Rgb signal = alert.is_ally ? Rgb{255, 185, 32} : Rgb{255, 57, 68};
        const bool hill = alert.kind == AttackAlertKind::HillRaided || alert.kind == AttackAlertKind::HillFired;

        // Fresh hits renew the envelope without restarting either wave.
        const double age = static_cast<double>(attack_alert_clock_ms_ - alert.last_event_ms) /
                           static_cast<double>(kAttackAlertPulseDurationMs);
        const double tail = std::clamp((1.0 - age) / 0.30, 0.0, 1.0);
        const double fade = tail * tail * (3.0 - 2.0 * tail);
        const auto tint = [fade](Rgb rgb, double opacity) {
            return assets::ColorRGBA{rgb.r, rgb.g, rgb.b,
                                     clamp_u8(static_cast<int32_t>(std::lround(opacity * fade)))};
        };
        const uint64_t since_first_ms = (attack_alert_clock_ms_ >= alert.first_ms)
            ? (attack_alert_clock_ms_ - alert.first_ms)
            : 0u;
        const uint64_t cycle_ms = since_first_ms % kCycleMs;
        const double cycle = static_cast<double>(cycle_ms) / static_cast<double>(kCycleMs);
        const int32_t marker = hill ? stroke + 2 : stroke;
        const double start = static_cast<double>(marker) + 2.0 + 0.5 * static_cast<double>(stroke);
        // Keep enough speed at the outer edge to separate both rims even on the classic map.
        for (const double phase : {cycle, std::fmod(cycle + 0.5, 1.0)}) {
            const double radius = start + (reach - start) * phase * (1.6 - 0.6 * phase);
            const double strength = std::min(1.0, phase * 10.0) * (1.0 - phase * phase);
            draw_alert_wave(renderer, cx, cy, radius, stroke,
                            tint(signal, 255.0 * strength), tint(kInk, 184.0 * strength));
        }

        // A rounded beacon for units, a pointed diamond with a double-time glint for hills.
        constexpr double kTwoPi = 6.283185307179586;
        const double beat = 0.5 + 0.5 * std::cos(2.0 * kTwoPi * cycle);
        const auto halo = tint(kInk, 235.0);
        const auto beacon = tint(signal, hill ? 205.0 + 50.0 * beat : 255.0);
        const auto glint = tint({255, 247, 194}, 170.0 + 85.0 * beat);
        const int32_t border = marker + 1;
        for (int32_t offset = -border; offset <= border; ++offset) {
            const int32_t distance = std::abs(offset);
            const auto profile = [hill, distance](int32_t size) {
                if (hill) return std::max(-1, size - distance);
                if (distance > size) return -1;
                return distance == size ? size - 1 : size;
            };
            const int32_t highlight = hill ? profile(stroke - 1) : -1;
            const int32_t body = profile(marker);
            draw_alert_band(renderer, cx, cy + offset, body, profile(border), halo);
            draw_alert_band(renderer, cx, cy + offset, highlight, body, beacon);
            draw_alert_band(renderer, cx, cy + offset, -1, highlight, glint);
        }
    }
}

}  // namespace ants::app
