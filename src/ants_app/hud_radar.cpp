// The minimap of the match screen (Ants.exe FUN_01009596 and friends): the terrain, the objects, the ants' dots, the frame of the view and, in a replay, the ring of the busiest place (hud.hpp set_camera_ring).
#include "ants_app/hud.hpp"
#include "ants_app/minimap_tables.hpp"
#include "ants_sim/movement_tables.hpp"
#include "ants_sim/prng.hpp"
#include "ants_app/renderer.hpp"

#include <algorithm>
#include <array>
#include <cmath>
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
    // Sleek deep-midnight desaturated shroud (#0D1218) preserving faint terrain/structure memory.
    const int32_t lum = (static_cast<int32_t>(c.r) * 77 + static_cast<int32_t>(c.g) * 150 + static_cast<int32_t>(c.b) * 29) >> 8;
    const Rgb desat{
        clamp_u8((static_cast<int32_t>(c.r) * 45 + lum * 55) / 100),
        clamp_u8((static_cast<int32_t>(c.g) * 45 + lum * 55) / 100),
        clamp_u8((static_cast<int32_t>(c.b) * 48 + lum * 52) / 100),
    };
    constexpr Rgb kShroud{13, 18, 24};
    return lerp_rgb(kShroud, desat, frontier ? 0.44f : 0.22f);
}

constexpr std::array<Rgb, 4> kModernTeamFill = {{
    Rgb{56, 216, 120},   // 0: Green (#38D878)
    Rgb{242, 76, 84},    // 1: Red   (#F24C54)
    Rgb{76, 152, 255},   // 2: Blue  (#4C98FF)
    Rgb{30, 34, 42},     // 3: Black core (#1E222A, framed with silver-slate rim #E2E8F2)
}};

constexpr std::array<Rgb, 4> kModernTeamRim = {{
    Rgb{140, 246, 182},  // 0: Green bright highlight
    Rgb{255, 158, 164},  // 1: Red bright highlight
    Rgb{160, 204, 255},  // 2: Blue bright highlight
    Rgb{226, 232, 242},  // 3: Black high-contrast silver-slate rim (#E2E8F2)
}};

constexpr std::array<Rgb, 4> kModernTeamDeep = {{
    Rgb{28, 134, 72},    // 0: Green deep crest
    Rgb{164, 34, 44},    // 1: Red deep crest
    Rgb{34, 92, 186},    // 2: Blue deep crest
    Rgb{18, 22, 28},     // 3: Black deep core
}};

void draw_modern_anthill_emblem(std::vector<uint8_t>& rgba, int32_t rw, int32_t rh,
                                int32_t cx, int32_t cy, uint8_t team_id, bool in_fog) noexcept {
    const size_t t = static_cast<size_t>(team_id & 3u);
    const bool is_black = (t == 3u);
    constexpr Rgb kOutline{7, 11, 16};
    const uint8_t outline_a = in_fog ? uint8_t{205} : uint8_t{235};

    // 1px dark octagonal outline halo around 5x5 fort emblem
    for (int32_t dy = -3; dy <= 3; ++dy) {
        for (int32_t dx = -3; dx <= 3; ++dx) {
            const int32_t adx = std::abs(dx);
            const int32_t ady = std::abs(dy);
            if (adx + ady > 4) continue;
            if (adx <= 2 && ady <= 2 && adx + ady <= 3) continue;
            blend_rgba_px(rgba, rw, rh, cx + dx, cy + dy, kOutline, outline_a);
        }
    }

    // Crisp 5x5 octagonal fort/mound body
    const Rgb fill = is_black ? kModernTeamRim[t] : kModernTeamFill[t];
    const Rgb inner = is_black ? kModernTeamFill[t] : kModernTeamDeep[t];
    const Rgb hi = is_black ? Rgb{255, 255, 255} : kModernTeamRim[t];
    const uint8_t body_a = in_fog ? uint8_t{218} : uint8_t{255};

    for (int32_t dy = -2; dy <= 2; ++dy) {
        for (int32_t dx = -2; dx <= 2; ++dx) {
            const int32_t adx = std::abs(dx);
            const int32_t ady = std::abs(dy);
            if (adx + ady > 3) continue;
            Rgb col = fill;
            if (is_black) {
                if (adx <= 1 && ady <= 1) {
                    col = (dx == 0 && dy == 0) ? hi : inner;
                }
            } else {
                if (dx == 0 && dy == 0) {
                    col = inner;
                } else if (dx <= 0 && dy <= 0 && (adx + ady) <= 2) {
                    col = hi;
                } else if (dx == 2 || dy == 2) {
                    col = shade_rgb(fill, -26);
                }
            }
            if (body_a == 255u) {
                set_rgba_px(rgba, rw, rh, cx + dx, cy + dy, col);
            } else {
                blend_rgba_px(rgba, rw, rh, cx + dx, cy + dy, col, body_a);
            }
        }
    }
}

void draw_modern_ant_halo(std::vector<uint8_t>& rgba, int32_t rw, int32_t rh, int32_t cx, int32_t cy) noexcept {
    constexpr Rgb kHalo{6, 10, 14};
    for (int32_t dy = -2; dy <= 2; ++dy) {
        for (int32_t dx = -2; dx <= 2; ++dx) {
            if (std::abs(dx) == 2 && std::abs(dy) == 2) continue;
            if (std::abs(dx) <= 1 && std::abs(dy) <= 1) continue;
            blend_rgba_px(rgba, rw, rh, cx + dx, cy + dy, kHalo, 198u);
        }
    }
}

void draw_modern_ant_dot(std::vector<uint8_t>& rgba, int32_t rw, int32_t rh,
                         int32_t cx, int32_t cy, uint8_t team_id) noexcept {
    const size_t t = static_cast<size_t>(team_id & 3u);
    const bool is_black = (t == 3u);
    const Rgb outer = is_black ? kModernTeamRim[t] : kModernTeamFill[t];
    const Rgb center = is_black ? kModernTeamFill[t] : kModernTeamRim[t];
    for (int32_t dy = -1; dy <= 1; ++dy) {
        for (int32_t dx = -1; dx <= 1; ++dx) {
            const bool is_center = (dx == 0 && dy == 0);
            const Rgb col = is_center ? center : ((dx == 1 || dy == 1) && !is_black ? shade_rgb(outer, -18) : outer);
            set_rgba_px(rgba, rw, rh, cx + dx, cy + dy, col);
        }
    }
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

    if (mini != full && art() == nullptr) {         // (the original's pieces adapt its bevel to a map that is not square; the art's well is black all round, so the picture simply lies in it)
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
            const bool explored = !fog || world.is_tile_revealed(cx, cy);
            const uint16_t id = minimap_object_id(cell);
            bool object = id != kMinimapNoObject && !minimap_is_bomb(id);
            if (object && !explored) {
                const uint8_t flags = sim::movement::tile_flags_of(id);
                object = (flags & (sim::movement::kTileFlagFood | sim::movement::kTileFlagPowerUp)) == 0 && id != sim::TILE_FIREWALL;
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
        rgba[i * 4 + 0] = c.r;
        rgba[i * 4 + 1] = c.g;
        rgba[i * 4 + 2] = c.b;
    }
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
    // In fog an ant shows when it is the viewer's own, an ally's, or stands on an explored cell (FUN_0101aa0d); all ants have size flag 1 and a minimum size of 2
    const uint8_t ally = local_player_id_ < world.player_alliances.size() ? world.player_alliances[local_player_id_] : uint8_t{255};
    for (const auto& ant : world.ants) {
        if (fog && ant.player_id != local_player_id_ && ant.player_id != ally && !world.is_tile_revealed(ant.px / 32, ant.py / 32)) continue;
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

    // 1. Cached shaded sRGB terrain base (gravel, silty gray mud, deep-to-shallow sapphire water, slate bevels)
    const uint64_t terrain_hash = hash_modern_terrain(world);
    if (radar_3d_map_w_ != world.width || radar_3d_map_h_ != world.height ||
        radar_3d_cache_w_ != static_cast<uint32_t>(rw) || radar_3d_cache_h_ != static_cast<uint32_t>(rh) ||
        radar_3d_terrain_hash_ != terrain_hash || radar_3d_base_rgba_.size() != pixel_count * 4u) {
        radar_3d_map_w_ = world.width;
        radar_3d_map_h_ = world.height;
        radar_3d_cache_w_ = static_cast<uint32_t>(rw);
        radar_3d_cache_h_ = static_cast<uint32_t>(rh);
        radar_3d_terrain_hash_ = terrain_hash;
        radar_3d_base_rgba_.assign(pixel_count * 4u, 255u);

        const size_t total_cells = static_cast<size_t>(map_w) * static_cast<size_t>(map_h);
        std::vector<uint8_t> cls_grid(total_cells, 0u);
        std::vector<uint8_t> water_dist(total_cells, 0u);
        std::vector<float> elev(total_cells, 0.15f);
        std::vector<uint8_t> wet_bank(total_cells, 0u);

        for (int32_t cy = 0; cy < map_h; ++cy) {
            for (int32_t cx = 0; cx < map_w; ++cx) {
                const size_t idx = static_cast<size_t>(cy) * static_cast<size_t>(map_w) + static_cast<size_t>(cx);
                const auto& cell = world.cells[idx];
                const uint8_t c = modern_terrain_class(cell);
                cls_grid[idx] = c;
                water_dist[idx] = (c == 2u) ? uint8_t{6} : uint8_t{0};
                if (cell.terrain_type == sim::TERRAIN_OBSTACLE) {
                    elev[idx] = 1.0f;
                } else {
                    switch (c) {
                        case 2u: elev[idx] = -1.0f; break;
                        case 3u: elev[idx] = -0.25f; break;
                        case 4u: elev[idx] = 0.05f; break;
                        case 1u: elev[idx] = 0.65f; break;
                        default: elev[idx] = 0.15f; break;
                    }
                }
            }
        }

        // Exact 2-pass Manhattan shore distance field for smooth deep-to-shallow water gradients
        for (int32_t cy = 0; cy < map_h; ++cy) {
            for (int32_t cx = 0; cx < map_w; ++cx) {
                const size_t idx = static_cast<size_t>(cy) * static_cast<size_t>(map_w) + static_cast<size_t>(cx);
                if (water_dist[idx] == 0u) continue;
                uint8_t d = water_dist[idx];
                if (cx > 0) d = std::min<uint8_t>(d, static_cast<uint8_t>(water_dist[idx - 1u] + 1u));
                if (cy > 0) d = std::min<uint8_t>(d, static_cast<uint8_t>(water_dist[idx - static_cast<size_t>(map_w)] + 1u));
                water_dist[idx] = std::min<uint8_t>(d, 6u);
            }
        }
        for (int32_t cy = map_h - 1; cy >= 0; --cy) {
            for (int32_t cx = map_w - 1; cx >= 0; --cx) {
                const size_t idx = static_cast<size_t>(cy) * static_cast<size_t>(map_w) + static_cast<size_t>(cx);
                if (water_dist[idx] == 0u) {
                    const bool adj_w = (cx > 0 && cls_grid[idx - 1u] == 2u) ||
                                       (cx + 1 < map_w && cls_grid[idx + 1u] == 2u) ||
                                       (cy > 0 && cls_grid[idx - static_cast<size_t>(map_w)] == 2u) ||
                                       (cy + 1 < map_h && cls_grid[idx + static_cast<size_t>(map_w)] == 2u);
                    wet_bank[idx] = adj_w ? uint8_t{1} : uint8_t{0};
                    continue;
                }
                uint8_t d = water_dist[idx];
                if (cx + 1 < map_w) d = std::min<uint8_t>(d, static_cast<uint8_t>(water_dist[idx + 1u] + 1u));
                if (cy + 1 < map_h) d = std::min<uint8_t>(d, static_cast<uint8_t>(water_dist[idx + static_cast<size_t>(map_w)] + 1u));
                water_dist[idx] = std::min<uint8_t>(d, 6u);
            }
        }

        auto sample_elev = [&](int32_t cx, int32_t cy) -> float {
            const int32_t sx = std::clamp(cx, 0, map_w - 1);
            const int32_t sy = std::clamp(cy, 0, map_h - 1);
            return elev[static_cast<size_t>(sy) * static_cast<size_t>(map_w) + static_cast<size_t>(sx)];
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
            const float d00 = static_cast<float>(water_dist[static_cast<size_t>(y0) * static_cast<size_t>(map_w) + static_cast<size_t>(x0)]);
            const float d10 = static_cast<float>(water_dist[static_cast<size_t>(y0) * static_cast<size_t>(map_w) + static_cast<size_t>(x1)]);
            const float d01 = static_cast<float>(water_dist[static_cast<size_t>(y1) * static_cast<size_t>(map_w) + static_cast<size_t>(x0)]);
            const float d11 = static_cast<float>(water_dist[static_cast<size_t>(y1) * static_cast<size_t>(map_w) + static_cast<size_t>(x1)]);
            const float top = d00 + (d10 - d00) * tx;
            const float bot = d01 + (d11 - d01) * tx;
            return top + (bot - top) * ty;
        };

        const uint32_t map_seed = world.width * 73856093u ^ world.height * 19349663u;
        for (int32_t y = 0; y < rh; ++y) {
            const float fy = (static_cast<float>(y) + 0.5f) * static_cast<float>(map_h) / static_cast<float>(rh) - 0.5f;
            const int32_t cy = std::min<int32_t>(map_h - 1, y * map_h / rh);
            for (int32_t x = 0; x < rw; ++x) {
                const float fx = (static_cast<float>(x) + 0.5f) * static_cast<float>(map_w) / static_cast<float>(rw) - 0.5f;
                const int32_t cx = std::min<int32_t>(map_w - 1, x * map_w / rw);
                const size_t cidx = static_cast<size_t>(cy) * static_cast<size_t>(map_w) + static_cast<size_t>(cx);
                const uint8_t cls = cls_grid[cidx];

                const float n_coarse = value_noise_2d(static_cast<float>(x) * 0.22f, static_cast<float>(y) * 0.22f, map_seed);
                const float n_fine = value_noise_2d(static_cast<float>(x) * 0.65f, static_cast<float>(y) * 0.65f, map_seed + 17u);
                const float grain = n_coarse * 0.65f + n_fine * 0.35f;

                Rgb col{148, 133, 111};
                if (cls == 2u) {
                    // Royal-sapphire deep water (#183B78) brightening to shallow shore blue (#2A5EA8)
                    const float d_smooth = sample_water_dist(fx, fy);
                    const float depth_t = std::clamp((d_smooth - 0.55f) / 3.1f, 0.0f, 1.0f);
                    col = lerp_rgb(Rgb{42, 94, 168}, Rgb{24, 59, 120}, depth_t);
                    if (d_smooth < 1.15f) {
                        const float shore_glint = (1.15f - d_smooth) / 0.60f;
                        col = lerp_rgb(col, Rgb{56, 118, 192}, std::clamp(shore_glint * 0.42f, 0.0f, 0.42f));
                    }
                    col = shade_rgb(col, static_cast<int32_t>(std::lround((grain - 0.5f) * 8.0f)));
                } else if (cls == 3u) {
                    // Cool dark silty gray mud (#484B50 - #54585E)
                    col = lerp_rgb(Rgb{72, 75, 80}, Rgb{84, 88, 94}, grain);
                } else if (cls == 1u) {
                    // Slate / stone ledge (#606878)
                    col = lerp_rgb(Rgb{90, 98, 114}, Rgb{104, 112, 130}, grain);
                } else if (cls == 4u) {
                    // Subtle warm earthy dirt/gravel variation
                    col = lerp_rgb(Rgb{148, 132, 108}, Rgb{162, 146, 121}, grain);
                } else {
                    // Varied gravelly earth (#8E7F69 - #9B8C75)
                    col = lerp_rgb(Rgb{142, 127, 105}, Rgb{155, 140, 117}, grain);
                }

                // Directional NW hill-shading & coastline bank contour
                const float hc = elev[cidx];
                const float nw_slope = (hc - sample_elev(cx - 1, cy)) + (hc - sample_elev(cx, cy - 1));
                const float se_slope = (hc - sample_elev(cx + 1, cy)) + (hc - sample_elev(cx, cy + 1));
                int32_t shade = static_cast<int32_t>(std::lround(nw_slope * 13.0f - se_slope * 5.0f));
                if (cls == 2u) {
                    // Subtle bank shadow cast into water on NW shoreline
                    shade = std::clamp(shade, -18, 8);
                } else {
                    shade = std::clamp(shade, -20, 18);
                    if (wet_bank[cidx] != 0u) {
                        shade -= 12;
                    }
                }
                col = shade_rgb(col, shade);
                set_rgba_px(radar_3d_base_rgba_, rw, rh, x, y, col);
            }
        }
    }

    // 2. Per-frame dynamic tactical layer: objects, foliage/plants, fog shroud, anthills, ants
    std::vector<uint8_t> rgba = radar_3d_base_rgba_;
    const bool fog = world.fog_of_war_enabled;

    auto cell_has_same_obj = [&](int32_t nx, int32_t ny, uint16_t id) -> bool {
        if (nx < 0 || ny < 0 || nx >= map_w || ny >= map_h) return false;
        const auto& nc = world.cells[static_cast<size_t>(ny) * static_cast<size_t>(map_w) + static_cast<size_t>(nx)];
        return minimap_object_id(nc) == id;
    };

    for (int32_t y = 0; y < rh; ++y) {
        const int32_t cy = std::min<int32_t>(map_h - 1, y * map_h / rh);
        for (int32_t x = 0; x < rw; ++x) {
            const int32_t cx = std::min<int32_t>(map_w - 1, x * map_w / rw);
            const auto& cell = world.cells[static_cast<size_t>(cy) * static_cast<size_t>(map_w) + static_cast<size_t>(cx)];
            const bool explored = !fog || world.is_tile_revealed(cx, cy);
            const uint16_t id = minimap_object_id(cell);

            // Strict 1998 fog & bomb fairness: bombs are never shown; food/power-ups/fire walls stay hidden in fog.
            bool show_object = id != kMinimapNoObject && !minimap_is_bomb(id) && !is_start_marker_tile(id);
            const uint8_t flags = show_object ? sim::movement::tile_flags_of(id) : uint8_t{0};
            if (show_object && !explored) {
                show_object = (flags & (sim::movement::kTileFlagFood | sim::movement::kTileFlagPowerUp)) == 0u &&
                              id != sim::TILE_FIREWALL && id != sim::TILE_LUNCHBOX;
            }
            if (!show_object) continue;

            const bool is_bridge = sim::movement::is_bridge_tile(id);
            const bool is_fire = (id == sim::TILE_FIREWALL);
            const bool is_food = ((flags & sim::movement::kTileFlagFood) != 0u) || (id == sim::TILE_LUNCHBOX);
            const bool is_powerup = (flags & sim::movement::kTileFlagPowerUp) != 0u;
            const bool is_hill = is_anthill_tile(id);
            const bool is_foliage = is_foliage_tile(id);
            const bool known_obj = minimap_object_entry(id) != 0u;
            if (!is_bridge && !is_fire && !is_food && !is_powerup && !is_hill && !is_foliage && !known_obj) {
                continue;  // Invisible placeholders (e.g. TILE_RESERVED) stay terrain-colored
            }

            const float micro = hash2d_01(x, y, 31u);
            const bool nw_edge = !cell_has_same_obj(cx - 1, cy, id) || !cell_has_same_obj(cx, cy - 1, id);
            const bool se_edge = !cell_has_same_obj(cx + 1, cy, id) || !cell_has_same_obj(cx, cy + 1, id);

            if (is_bridge) {
                Rgb col = lerp_rgb(Rgb{150, 112, 66}, Rgb{174, 134, 84}, micro);
                if (nw_edge) col = shade_rgb(col, 14);
                else if (se_edge) col = shade_rgb(col, -20);
                set_rgba_px(rgba, rw, rh, x, y, col);
            } else if (is_fire) {
                const Rgb col = (!nw_edge && !se_edge)
                    ? Rgb{255, 198, 76}
                    : lerp_rgb(Rgb{238, 108, 34}, Rgb{250, 144, 52}, micro);
                set_rgba_px(rgba, rw, rh, x, y, col);
            } else if (is_food) {
                Rgb col = lerp_rgb(Rgb{226, 174, 68}, Rgb{242, 194, 88}, micro);
                if (nw_edge) col = Rgb{250, 214, 118};
                else if (se_edge) col = Rgb{188, 136, 44};
                set_rgba_px(rgba, rw, rh, x, y, col);
            } else if (is_powerup) {
                const Rgb col = nw_edge ? Rgb{148, 244, 250} : Rgb{74, 216, 232};
                set_rgba_px(rgba, rw, rh, x, y, col);
            } else if (is_hill) {
                const uint8_t hill_team = static_cast<uint8_t>(248u - id);  // 248=Green(0),247=Red(1),246=Blue(2),245=Black(3)
                const Rgb base = lerp_rgb(Rgb{106, 86, 62}, kModernTeamFill[static_cast<size_t>(hill_team & 3u)], 0.28f);
                set_rgba_px(rgba, rw, rh, x, y, base);
            } else if (is_foliage) {
                Rgb col = lerp_rgb(Rgb{58, 124, 62}, Rgb{77, 152, 76}, micro);
                if (nw_edge) col = shade_rgb(col, 10);
                else if (se_edge) col = shade_rgb(col, -16);
                blend_rgba_px(rgba, rw, rh, x, y, col, 224u);
            } else if (is_rock_tile(id)) {
                Rgb col = lerp_rgb(Rgb{92, 100, 114}, Rgb{108, 116, 132}, micro);
                if (nw_edge) col = shade_rgb(col, 18);
                else if (se_edge) col = shade_rgb(col, -22);
                set_rgba_px(rgba, rw, rh, x, y, col);
            } else {
                // Toys / decorative static obstacles
                Rgb col = lerp_rgb(Rgb{114, 104, 92}, Rgb{132, 120, 106}, micro);
                if (nw_edge) col = shade_rgb(col, 14);
                else if (se_edge) col = shade_rgb(col, -18);
                set_rgba_px(rgba, rw, rh, x, y, col);
            }
        }
    }

    const int64_t world_w_px = static_cast<int64_t>(map_w) * 32;
    const int64_t world_h_px = static_cast<int64_t>(map_h) * 32;
    auto to_image_x = [&](int64_t world_px) -> int32_t { return static_cast<int32_t>(world_px * rw / world_w_px); };
    auto to_image_y = [&](int64_t world_px) -> int32_t { return static_cast<int32_t>(world_px * rh / world_h_px); };

    // 3. Lush blended map plants (flowers & clovers) integrated softly before fog shroud
    for (const auto& plant : world.plants) {
        const uint16_t entry = minimap_object_entry(plant.tile_id);
        if ((entry >> 8u) == 0u) continue;
        const int32_t px = to_image_x(static_cast<int64_t>(plant.x) * 32 + 16);
        const int32_t py = to_image_y(static_cast<int64_t>(plant.y) * 32 + 16);
        blend_rgba_px(rgba, rw, rh, px, py, Rgb{82, 158, 80}, 195u);
        blend_rgba_px(rgba, rw, rh, px - 1, py, Rgb{60, 126, 62}, 135u);
        blend_rgba_px(rgba, rw, rh, px + 1, py, Rgb{52, 114, 56}, 135u);
        blend_rgba_px(rgba, rw, rh, px, py - 1, Rgb{64, 134, 66}, 135u);
        blend_rgba_px(rgba, rw, rh, px, py + 1, Rgb{46, 102, 50}, 135u);
    }

    // 4. Deep-midnight Fog of War shroud with 1px soft frontier transition
    if (fog) {
        auto pixel_revealed = [&](int32_t x, int32_t y) -> bool {
            const int32_t sx = std::clamp(x, 0, rw - 1);
            const int32_t sy = std::clamp(y, 0, rh - 1);
            const int32_t cx = std::min<int32_t>(map_w - 1, sx * map_w / rw);
            const int32_t cy = std::min<int32_t>(map_h - 1, sy * map_h / rh);
            return world.is_tile_revealed(cx, cy);
        };
        for (int32_t y = 0; y < rh; ++y) {
            const int32_t cy = std::min<int32_t>(map_h - 1, y * map_h / rh);
            for (int32_t x = 0; x < rw; ++x) {
                const int32_t cx = std::min<int32_t>(map_w - 1, x * map_w / rw);
                if (world.is_tile_revealed(cx, cy)) continue;
                const bool frontier = pixel_revealed(x - 1, y) || pixel_revealed(x + 1, y) ||
                                      pixel_revealed(x, y - 1) || pixel_revealed(x, y + 1);
                const size_t idx = (static_cast<size_t>(y) * static_cast<size_t>(rw) + static_cast<size_t>(x)) * 4u;
                const Rgb veiled = apply_fog_shroud(Rgb{rgba[idx], rgba[idx + 1u], rgba[idx + 2u]}, frontier);
                rgba[idx + 0u] = veiled.r;
                rgba[idx + 1u] = veiled.g;
                rgba[idx + 2u] = veiled.b;
            }
        }
    }

    // 5. High-contrast 5x5 octagonal Anthill fort/mound emblems (all colonies stay readable)
    for (const auto& hill : world.anthills) {
        const int32_t hx = std::clamp(to_image_x(static_cast<int64_t>(hill.x) * 32 + 64), 3, std::max(3, rw - 4));
        const int32_t hy = std::clamp(to_image_y(static_cast<int64_t>(hill.y) * 32 + 64), 3, std::max(3, rh - 4));
        const bool hill_in_fog = fog && !world.is_tile_revealed(static_cast<int32_t>(hill.x) + 1,
                                                                 static_cast<int32_t>(hill.y) + 1);
        draw_modern_anthill_emblem(rgba, rw, rh, hx, hy, hill.team_id, hill_in_fog);
    }

    // 6. Crisp 3x3 haloed tactical Ant dots (strictly respecting fog; halos pass first, local ants on top)
    struct TacticalDot {
        int32_t x;
        int32_t y;
        uint8_t team;
    };
    std::vector<TacticalDot> visible_ants;
    visible_ants.reserve(world.ants.size());
    const uint8_t ally = local_player_id_ < world.player_alliances.size() ? world.player_alliances[local_player_id_] : uint8_t{255};
    for (const auto& ant : world.ants) {
        if (fog && ant.player_id != local_player_id_ && ant.player_id != ally &&
            !world.is_tile_revealed(ant.px / 32, ant.py / 32)) {
            continue;
        }
        const int32_t ax = std::clamp(to_image_x(ant.px), 1, std::max(1, rw - 2));
        const int32_t ay = std::clamp(to_image_y(ant.py), 1, std::max(1, rh - 2));
        visible_ants.push_back(TacticalDot{ax, ay, ant.player_id});
    }
    for (const TacticalDot& d : visible_ants) {
        draw_modern_ant_halo(rgba, rw, rh, d.x, d.y);
    }
    for (const TacticalDot& d : visible_ants) {
        if (d.team != local_player_id_) draw_modern_ant_dot(rgba, rw, rh, d.x, d.y, d.team);
    }
    for (const TacticalDot& d : visible_ants) {
        if (d.team == local_player_id_) draw_modern_ant_dot(rgba, rw, rh, d.x, d.y, d.team);
    }

    renderer.draw_rgba_image(rx, ry, rw, rh, rgba.data());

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
    renderer.clear_clip_rect();
}

}  // namespace ants::app
