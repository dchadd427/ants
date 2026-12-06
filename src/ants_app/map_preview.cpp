#include "ants_app/map_preview.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdlib>
#include <memory>

#include "ants_app/minimap_tables.hpp"
#include "ants_app/renderer.hpp"
#include "ants_app/team_colors.hpp"
#include "ants_sim/grid.hpp"
#include "ants_sim/movement_tables.hpp"
#include "ants_sim/sim_engine.hpp"

namespace ants::app {

namespace {

// sRGB -> linear light, 16 bit: round(65535 * s2l(v / 255)) with s2l(c) = c / 12.92 for c <= 0.04045, ((c + 0.055) / 1.055)^2.4 above (IEC 61966-2-1). The tables are made once, from doubles, and
// written out, so that the filter has no floating point in it: the same bytes on every compiler and machine.
constexpr uint16_t kSrgbToLinear[256] = {
    0, 20, 40, 60, 80, 99, 119, 139, 159, 179, 199, 219, 241, 264, 288, 313,
    340, 367, 396, 427, 458, 491, 526, 562, 599, 637, 677, 718, 761, 805, 851, 898,
    947, 997, 1048, 1101, 1156, 1212, 1270, 1330, 1391, 1453, 1517, 1583, 1651, 1720, 1790, 1863,
    1937, 2013, 2090, 2170, 2250, 2333, 2418, 2504, 2592, 2681, 2773, 2866, 2961, 3058, 3157, 3258,
    3360, 3464, 3570, 3678, 3788, 3900, 4014, 4129, 4247, 4366, 4488, 4611, 4736, 4864, 4993, 5124,
    5257, 5392, 5530, 5669, 5810, 5953, 6099, 6246, 6395, 6547, 6700, 6856, 7014, 7174, 7335, 7500,
    7666, 7834, 8004, 8177, 8352, 8528, 8708, 8889, 9072, 9258, 9445, 9635, 9828, 10022, 10219, 10417,
    10619, 10822, 11028, 11235, 11446, 11658, 11873, 12090, 12309, 12530, 12754, 12980, 13209, 13440, 13673, 13909,
    14146, 14387, 14629, 14874, 15122, 15371, 15623, 15878, 16135, 16394, 16656, 16920, 17187, 17456, 17727, 18001,
    18277, 18556, 18837, 19121, 19407, 19696, 19987, 20281, 20577, 20876, 21177, 21481, 21787, 22096, 22407, 22721,
    23038, 23357, 23678, 24002, 24329, 24658, 24990, 25325, 25662, 26001, 26344, 26688, 27036, 27386, 27739, 28094,
    28452, 28813, 29176, 29542, 29911, 30282, 30656, 31033, 31412, 31794, 32179, 32567, 32957, 33350, 33745, 34143,
    34544, 34948, 35355, 35764, 36176, 36591, 37008, 37429, 37852, 38278, 38706, 39138, 39572, 40009, 40449, 40891,
    41337, 41785, 42236, 42690, 43147, 43606, 44069, 44534, 45002, 45473, 45947, 46423, 46903, 47385, 47871, 48359,
    48850, 49344, 49841, 50341, 50844, 51349, 51858, 52369, 52884, 53401, 53921, 54445, 54971, 55500, 56032, 56567,
    57105, 57646, 58190, 58737, 59287, 59840, 60396, 60955, 61517, 62082, 62650, 63221, 63795, 64372, 64952, 65535,
};

// the linear values (16 bit) at which the sRGB byte k becomes k + 1: round(65535 * s2l((k + 0.5) / 255)), k = 0 .. 254. A linear value v is the sRGB byte that counts the thresholds <= v:
// the byte whose sRGB value is nearest (rounding in the encoded values, as every converter does), and kSrgbToLinear[b] maps back to b for every b (a flat color stays exact)
constexpr uint16_t kLinearThreshold[255] = {
    10, 30, 50, 70, 90, 109, 129, 149, 169, 189, 209, 230, 252, 276, 300, 326,
    353, 382, 411, 442, 475, 508, 543, 580, 618, 657, 697, 739, 783, 828, 874, 922,
    971, 1022, 1075, 1129, 1184, 1241, 1300, 1360, 1422, 1485, 1550, 1617, 1685, 1755, 1826, 1900,
    1975, 2051, 2130, 2210, 2292, 2375, 2460, 2547, 2636, 2727, 2819, 2914, 3010, 3107, 3207, 3309,
    3412, 3517, 3624, 3733, 3844, 3957, 4071, 4188, 4306, 4427, 4549, 4673, 4800, 4928, 5058, 5190,
    5325, 5461, 5599, 5739, 5881, 6026, 6172, 6320, 6471, 6623, 6778, 6935, 7093, 7254, 7417, 7582,
    7750, 7919, 8090, 8264, 8440, 8618, 8798, 8980, 9165, 9351, 9540, 9731, 9925, 10120, 10318, 10518,
    10720, 10924, 11131, 11340, 11551, 11765, 11981, 12199, 12419, 12642, 12867, 13094, 13324, 13556, 13790, 14027,
    14266, 14508, 14751, 14998, 15246, 15497, 15750, 16006, 16264, 16525, 16788, 17053, 17321, 17591, 17864, 18139,
    18416, 18696, 18979, 19264, 19551, 19841, 20134, 20429, 20726, 21026, 21329, 21634, 21941, 22251, 22564, 22879,
    23197, 23517, 23840, 24165, 24493, 24824, 25157, 25493, 25831, 26172, 26516, 26862, 27211, 27562, 27916, 28273,
    28632, 28994, 29359, 29726, 30096, 30469, 30844, 31222, 31603, 31986, 32372, 32761, 33153, 33547, 33944, 34344,
    34746, 35151, 35559, 35970, 36383, 36799, 37218, 37640, 38064, 38492, 38922, 39354, 39790, 40228, 40670, 41114,
    41560, 42010, 42463, 42918, 43376, 43837, 44301, 44768, 45237, 45709, 46185, 46663, 47144, 47628, 48114, 48604,
    49097, 49592, 50091, 50592, 51096, 51603, 52113, 52626, 53142, 53661, 54183, 54707, 55235, 55766, 56299, 56836,
    57375, 57918, 58463, 59012, 59563, 60118, 60675, 61235, 61799, 62365, 62935, 63507, 64083, 64661, 65243,
};

/// linear (16 bit) -> sRGB byte, a table of 65536 made from the thresholds
const std::array<uint8_t, 65536>& linear_to_srgb_table() {
    static const std::array<uint8_t, 65536> table = [] {
        std::array<uint8_t, 65536> t{};
        size_t k = 0;
        for (size_t v = 0; v < t.size(); ++v) {
            while (k < 255 && v >= kLinearThreshold[k]) ++k;
            t[v] = static_cast<uint8_t>(k);
        }
        return t;
    }();
    return table;
}

/// The source pixels that one output pixel of an axis covers, and the area of each in units of 1 / dst of a source pixel (so the weights of an output pixel add up to `src` exactly)
struct AxisSpan {
    int32_t first{0};
    int32_t count{0};
    size_t offset{0};            // into the shared weights
};

void build_axis(int32_t src, int32_t dst, std::vector<AxisSpan>& spans, std::vector<uint32_t>& weights) {
    spans.resize(static_cast<size_t>(dst));
    weights.clear();
    for (int64_t i = 0; i < dst; ++i) {
        const int64_t lo = i * src;                        // the output pixel covers [lo, hi) in units of 1 / dst source pixel
        const int64_t hi = lo + src;
        const int64_t j0 = lo / dst;
        const int64_t j1 = (hi - 1) / dst;
        AxisSpan& span = spans[static_cast<size_t>(i)];
        span.first = static_cast<int32_t>(j0);
        span.count = static_cast<int32_t>(j1 - j0 + 1);
        span.offset = weights.size();
        for (int64_t j = j0; j <= j1; ++j) weights.push_back(static_cast<uint32_t>(std::min((j + 1) * dst, hi) - std::max(j * dst, lo)));
    }
}

}  // namespace

std::vector<uint8_t> box_downscale(const uint8_t* src, int32_t src_w, int32_t src_h, int32_t dst_w, int32_t dst_h) {
    if (src == nullptr || src_w <= 0 || src_h <= 0 || dst_w <= 0 || dst_h <= 0 || src_w > 65535 || src_h > 65535 || dst_w > 65535 || dst_h > 65535) return {};
    std::vector<AxisSpan> xs;
    std::vector<AxisSpan> ys;
    std::vector<uint32_t> xw;
    std::vector<uint32_t> yw;
    build_axis(src_w, dst_w, xs, xw);
    build_axis(src_h, dst_h, ys, yw);
    const size_t row_len = static_cast<size_t>(dst_w) * 3u;

    // pass 1, along x: for every source row the weighted sum of the linear values under each output column (at most src_w * 65535 < 2^32)
    std::vector<uint32_t> across(static_cast<size_t>(src_h) * row_len);
    for (int32_t y = 0; y < src_h; ++y) {
        const uint8_t* row = src + static_cast<size_t>(y) * static_cast<size_t>(src_w) * 4u;
        uint32_t* out_row = &across[static_cast<size_t>(y) * row_len];
        for (int32_t i = 0; i < dst_w; ++i) {
            const AxisSpan& span = xs[static_cast<size_t>(i)];
            const uint32_t* w = &xw[span.offset];
            uint32_t r = 0, g = 0, b = 0;
            const uint8_t* px = row + static_cast<size_t>(span.first) * 4u;
            for (int32_t j = 0; j < span.count; ++j, px += 4) {
                r += w[j] * kSrgbToLinear[px[0]];
                g += w[j] * kSrgbToLinear[px[1]];
                b += w[j] * kSrgbToLinear[px[2]];
            }
            out_row[static_cast<size_t>(i) * 3u] = r;
            out_row[static_cast<size_t>(i) * 3u + 1u] = g;
            out_row[static_cast<size_t>(i) * 3u + 2u] = b;
        }
    }

    // pass 2, along y: the weighted sum of those over the rows under each output row, divided by the whole area (src_w * src_h, rounded to nearest), back to sRGB
    const std::array<uint8_t, 65536>& to_srgb = linear_to_srgb_table();
    const uint64_t area = static_cast<uint64_t>(src_w) * static_cast<uint64_t>(src_h);
    std::vector<uint8_t> out(static_cast<size_t>(dst_w) * static_cast<size_t>(dst_h) * 4u, 255);
    std::vector<uint64_t> sum(row_len);
    for (int32_t j = 0; j < dst_h; ++j) {
        const AxisSpan& span = ys[static_cast<size_t>(j)];
        std::fill(sum.begin(), sum.end(), uint64_t{0});
        for (int32_t k = 0; k < span.count; ++k) {
            const uint64_t w = yw[span.offset + static_cast<size_t>(k)];
            const uint32_t* in_row = &across[static_cast<size_t>(span.first + k) * row_len];
            for (size_t n = 0; n < row_len; ++n) sum[n] += w * in_row[n];
        }
        uint8_t* dst = &out[static_cast<size_t>(j) * static_cast<size_t>(dst_w) * 4u];
        for (int32_t i = 0; i < dst_w; ++i, dst += 4) {
            for (size_t c = 0; c < 3; ++c) {
                const uint64_t lin = (sum[static_cast<size_t>(i) * 3u + c] + area / 2) / area;
                dst[c] = to_srgb[static_cast<size_t>(std::min<uint64_t>(lin, 65535))];
            }
        }
    }
    return out;
}

MapPreviewSize map_preview_fit(uint32_t cols, uint32_t rows, int32_t inner) noexcept {
    MapPreviewSize size;
    if (cols == 0 || rows == 0 || inner <= 0) return size;
    const int64_t longest = std::max<int64_t>(cols, rows);
    size.width = static_cast<int32_t>(std::max<int64_t>(1, static_cast<int64_t>(cols) * inner / longest));
    size.height = static_cast<int32_t>(std::max<int64_t>(1, static_cast<int64_t>(rows) * inner / longest));
    return size;
}

MapPreview downscale_world_image(const WorldImage& image, uint32_t cols, uint32_t rows, uint32_t players, int32_t inner) {
    MapPreview out;
    const MapPreviewSize fit = map_preview_fit(cols, rows, inner);
    if (!image.valid() || fit.width <= 0 || fit.height <= 0) return out;
    out.rgba = box_downscale(image.rgba.data(), image.width, image.height, fit.width, fit.height);
    if (out.rgba.empty()) return out;
    out.width = fit.width;
    out.height = fit.height;
    out.cols = cols;
    out.rows = rows;
    out.players = players;
    out.rendered = true;
    return out;
}

namespace {

constexpr uint32_t kPreviewSeed = 1;

/// The teams that a preview of the level can show: all four when the level is playable by four (a match with every start position), else the teams it can be played by one at a time (a start
/// marker outside the grid is a crash in the original: the remake refuses such a map for a roster that has the team); 0 when none
uint8_t preview_roster(const assets::LevelData& level) {
    if (level.validate(0x0F, assets::LevelLimits::for_play_extended()).playable) return 0x0F;
    uint8_t roster = 0;
    for (uint8_t t = 0; t < 4; ++t) {
        if (level.validate(static_cast<uint8_t>(1u << t), assets::LevelLimits::for_play_extended()).playable) roster = static_cast<uint8_t>(roster | (1u << t));
    }
    return roster;
}

}  // namespace

MapPreview render_map_preview_world(IRenderer& renderer, const assets::LevelData& level, int32_t inner, std::string* why, int32_t max_target_side) {
    auto fail = [&](const std::string& reason) {
        if (why != nullptr) *why = reason;
        return MapPreview{};
    };
    if (level.width() == 0 || level.height() == 0) return fail("the level is empty");
    const uint8_t roster = preview_roster(level);
    if (roster == 0) return fail("no team can play the level");
    // the level as load_match sets a match up: the teams that play, the engine started with them, the renderer given the same level (no hill art for a team without a player)
    const assets::LevelData shown = roster == 0x0F ? level : level.for_roster(roster);
    sim::SimulationEngine engine;
    engine.init(shown, kPreviewSeed, roster);
    sim::WorldState world = engine.get_world_state();
    world.ants.clear();                                                      // the picture is of the map (see the header)
    WorldImage image;
    if (!renderer.render_world_image(shown, world, engine.grid(), image, why, max_target_side)) return MapPreview{};
    return downscale_world_image(image, level.width(), level.height(), static_cast<uint32_t>(engine.grid().anthills().size()), inner);
}

MapPreviewSize map_preview_size(uint32_t cols, uint32_t rows, int32_t inner) noexcept {
    MapPreviewSize size;
    if (cols == 0 || rows == 0 || inner <= 0) return size;
    const int64_t longest = std::max<int64_t>(cols, rows);
    const int64_t scale = inner / longest;
    if (scale >= 2) {
        size.width = static_cast<int32_t>(static_cast<int64_t>(cols) * scale);
        size.height = static_cast<int32_t>(static_cast<int64_t>(rows) * scale);
        size.scale = static_cast<int32_t>(scale);
        size.sampled = false;
        return size;
    }
    size.width = static_cast<int32_t>(std::max<int64_t>(1, static_cast<int64_t>(cols) * inner / longest));
    size.height = static_cast<int32_t>(std::max<int64_t>(1, static_cast<int64_t>(rows) * inner / longest));
    size.scale = 0;
    size.sampled = true;
    return size;
}

MapPreview render_map_preview(const assets::LevelData& level, const std::array<assets::ColorRGBA, 256>& palette, const MapPreviewSize& size) {
    MapPreview out;
    sim::Grid grid;
    if (size.width <= 0 || size.height <= 0 || !grid.init_from_level(level)) return out;
    const int64_t cols = level.width();
    const int64_t rows = level.height();
    if (cols <= 0 || rows <= 0) return out;
    out.width = size.width;
    out.height = size.height;
    out.scale = size.scale;
    out.sampled = size.sampled;
    out.cols = static_cast<uint32_t>(cols);
    out.rows = static_cast<uint32_t>(rows);
    out.players = static_cast<uint32_t>(grid.anthills().size());

    // the color of every cell: an object of the minimap's table shows its color (a tile id without a record: color 0), every other cell the flat color of its terrain class
    std::vector<assets::ColorRGBA> cell_color(static_cast<size_t>(cols * rows));
    for (int64_t y = 0; y < rows; ++y) {
        for (int64_t x = 0; x < cols; ++x) {
            const sim::TileCell& cell = grid.get_cell(static_cast<uint32_t>(x), static_cast<uint32_t>(y));
            const uint16_t id = minimap_object_id(cell);          // (a bomb of the grid, planted or from the file, is the original's 129: terrain color, as in the minimap)
            uint8_t index;
            if (id != kMinimapNoObject && !minimap_is_bomb(id)) {
                index = static_cast<uint8_t>(minimap_object_entry(id) & 0xffu);
            } else {
                const uint8_t cls = minimap_class(cell);
                index = kMinimapClassColors[cls < 6 ? cls : 5][0];
            }
            cell_color[static_cast<size_t>(y * cols + x)] = palette[index];
        }
    }

    const int64_t w = size.width;
    const int64_t h = size.height;
    out.rgba.assign(static_cast<size_t>(w * h) * 4u, 255);
    for (int64_t py = 0; py < h; ++py) {
        const int64_t cy = py * rows / h;
        for (int64_t px = 0; px < w; ++px) {
            const int64_t cx = px * cols / w;
            const assets::ColorRGBA& c = cell_color[static_cast<size_t>(cy * cols + cx)];
            uint8_t* dst = &out.rgba[static_cast<size_t>(py * w + px) * 4u];
            dst[0] = c.r;
            dst[1] = c.g;
            dst[2] = c.b;
        }
    }

    // the dots of the plants (flowers, clover): a square of `size flag` cells centred on the plant's cell, in the color of the minimap's table (a size flag of 0 draws nothing)
    for (const auto& plant : grid.plants()) {
        const uint16_t entry = minimap_object_entry(plant.tile_id);
        const int64_t flag = entry >> 8;
        if (flag <= 0) continue;
        const assets::ColorRGBA& c = palette[entry & 0xffu];
        const int64_t dot_w = std::max<int64_t>(1, flag * w / cols);
        const int64_t dot_h = std::max<int64_t>(1, flag * h / rows);
        const int64_t x0 = static_cast<int64_t>(plant.x) * w / cols - ((flag - 1) * w / cols) / 2;
        const int64_t y0 = static_cast<int64_t>(plant.y) * h / rows - ((flag - 1) * h / rows) / 2;
        for (int64_t dy = 0; dy < dot_h; ++dy) {
            for (int64_t dx = 0; dx < dot_w; ++dx) {
                const int64_t X = x0 + dx;
                const int64_t Y = y0 + dy;
                if (X < 0 || Y < 0 || X >= w || Y >= h) continue;
                uint8_t* dst = &out.rgba[static_cast<size_t>(Y * w + X) * 4u];
                dst[0] = c.r;
                dst[1] = c.g;
                dst[2] = c.b;
            }
        }
    }
    return out;
}

MapPreview render_map_preview(const assets::LevelData& level, const std::array<assets::ColorRGBA, 256>& palette, int32_t scale) {
    if (scale < 1) return MapPreview{};
    MapPreviewSize size;
    size.width = static_cast<int32_t>(static_cast<int64_t>(level.width()) * scale);
    size.height = static_cast<int32_t>(static_cast<int64_t>(level.height()) * scale);
    size.scale = scale;
    size.sampled = false;
    return render_map_preview(level, palette, size);
}

MapPreview render_map_preview_in_box(const assets::LevelData& level, const std::array<assets::ColorRGBA, 256>& palette, int32_t inner) {
    return render_map_preview(level, palette, map_preview_size(level.width(), level.height(), inner));
}

namespace {

struct PreviewRgb {
    uint8_t r;
    uint8_t g;
    uint8_t b;
};

inline uint8_t preview_clamp_u8(int32_t v) noexcept {
    return static_cast<uint8_t>(std::clamp<int32_t>(v, 0, 255));
}

inline PreviewRgb preview_lerp_rgb(PreviewRgb a, PreviewRgb b, float t) noexcept {
    const float u = std::clamp(t, 0.0f, 1.0f);
    return PreviewRgb{
        preview_clamp_u8(static_cast<int32_t>(std::lround(static_cast<float>(a.r) + (static_cast<float>(b.r) - static_cast<float>(a.r)) * u))),
        preview_clamp_u8(static_cast<int32_t>(std::lround(static_cast<float>(a.g) + (static_cast<float>(b.g) - static_cast<float>(a.g)) * u))),
        preview_clamp_u8(static_cast<int32_t>(std::lround(static_cast<float>(a.b) + (static_cast<float>(b.b) - static_cast<float>(a.b)) * u))),
    };
}

inline PreviewRgb preview_shade_rgb(PreviewRgb c, int32_t delta) noexcept {
    return PreviewRgb{
        preview_clamp_u8(static_cast<int32_t>(c.r) + delta),
        preview_clamp_u8(static_cast<int32_t>(c.g) + delta),
        preview_clamp_u8(static_cast<int32_t>(c.b) + delta),
    };
}

inline PreviewRgb preview_to_rgb(assets::ColorRGBA c) noexcept {
    return PreviewRgb{c.r, c.g, c.b};
}

inline float preview_hash2d_01(int32_t x, int32_t y, uint32_t seed) noexcept {
    uint32_t h = static_cast<uint32_t>(x) * 374761393u + static_cast<uint32_t>(y) * 668265263u + seed * 1442695041u;
    h = (h ^ (h >> 13u)) * 1274126177u;
    h ^= (h >> 16u);
    return static_cast<float>(h & 0xFFFFu) / 65535.0f;
}

inline float preview_value_noise_2d(float x, float y, uint32_t seed) noexcept {
    const int32_t x0 = static_cast<int32_t>(std::floor(x));
    const int32_t y0 = static_cast<int32_t>(std::floor(y));
    const float fx = x - static_cast<float>(x0);
    const float fy = y - static_cast<float>(y0);
    const float ux = fx * fx * (3.0f - 2.0f * fx);
    const float uy = fy * fy * (3.0f - 2.0f * fy);
    const float a = preview_hash2d_01(x0, y0, seed);
    const float b = preview_hash2d_01(x0 + 1, y0, seed);
    const float c = preview_hash2d_01(x0, y0 + 1, seed);
    const float d = preview_hash2d_01(x0 + 1, y0 + 1, seed);
    const float top = a + (b - a) * ux;
    const float bot = c + (d - c) * ux;
    return top + (bot - top) * uy;
}

inline float preview_smoothstep(float edge0, float edge1, float x) noexcept {
    const float denom = edge1 - edge0;
    if (std::abs(denom) < 1e-6f) return x >= edge1 ? 1.0f : 0.0f;
    const float t = std::clamp((x - edge0) / denom, 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

inline uint8_t preview_terrain_class_3d(const sim::TileCell& cell) noexcept {
    if (cell.terrain_type == sim::TERRAIN_WATER || cell.surface_type == sim::SurfaceType::Water) return 2u;
    if (cell.is_mud || cell.surface_type == sim::SurfaceType::Mud) return 3u;
    if (cell.surface_type == sim::SurfaceType::Slate) return 1u;
    if (cell.surface_type == sim::SurfaceType::Gravel) return 4u;
    return 0u;
}

inline bool preview_is_foliage_tile(uint16_t id) noexcept {
    return (id >= 323u && id <= 326u) || (id >= 404u && id <= 421u) || (id >= 1320u && id <= 1329u);
}

inline bool preview_is_flower_tile(uint16_t id) noexcept {
    return (id >= 410u && id <= 416u) || id == 420u || id == 421u;
}

inline bool preview_is_clover_tile(uint16_t id) noexcept {
    return id >= 404u && id <= 408u;
}

inline bool preview_is_rock_tile(uint16_t id) noexcept {
    return (id >= 287u && id <= 310u) || id == 1334u;
}

inline bool preview_is_start_marker_tile(uint16_t id) noexcept {
    return id >= 152u && id <= 155u;
}

inline bool preview_is_anthill_tile(uint16_t id) noexcept {
    return id >= 245u && id <= 248u;
}

inline void preview_set_px(std::vector<uint8_t>& rgba, int32_t rw, int32_t rh, int32_t x, int32_t y, PreviewRgb col) noexcept {
    if (x < 0 || y < 0 || x >= rw || y >= rh) return;
    const size_t idx = (static_cast<size_t>(y) * static_cast<size_t>(rw) + static_cast<size_t>(x)) * 4u;
    rgba[idx + 0u] = col.r;
    rgba[idx + 1u] = col.g;
    rgba[idx + 2u] = col.b;
    rgba[idx + 3u] = 255u;
}

inline void preview_blend_px(std::vector<uint8_t>& rgba, int32_t rw, int32_t rh,
                             int32_t x, int32_t y, PreviewRgb col, uint8_t alpha) noexcept {
    if (x < 0 || y < 0 || x >= rw || y >= rh || alpha == 0u) return;
    const size_t idx = (static_cast<size_t>(y) * static_cast<size_t>(rw) + static_cast<size_t>(x)) * 4u;
    const int32_t a = static_cast<int32_t>(alpha);
    const int32_t inv = 255 - a;
    rgba[idx + 0u] = static_cast<uint8_t>((static_cast<int32_t>(col.r) * a + static_cast<int32_t>(rgba[idx + 0u]) * inv + 127) / 255);
    rgba[idx + 1u] = static_cast<uint8_t>((static_cast<int32_t>(col.g) * a + static_cast<int32_t>(rgba[idx + 1u]) * inv + 127) / 255);
    rgba[idx + 2u] = static_cast<uint8_t>((static_cast<int32_t>(col.b) * a + static_cast<int32_t>(rgba[idx + 2u]) * inv + 127) / 255);
    rgba[idx + 3u] = 255u;
}

void draw_preview_3d_anthill(std::vector<uint8_t>& rgba, int32_t rw, int32_t rh,
                             int32_t cx, int32_t cy, uint8_t team_id, int32_t radius) noexcept {
    const size_t t = static_cast<size_t>(team_id & 3u);
    const bool is_black = (t == 3u);
    const PreviewRgb team_fill = preview_to_rgb(team_colors::minimap_fill(team_id));
    const PreviewRgb team_rim = preview_to_rgb(team_colors::minimap_rim(team_id));
    const PreviewRgb team_deep = preview_to_rgb(team_colors::minimap_deep(team_id));
    constexpr PreviewRgb kOutline{7, 11, 16};

    const int32_t body_manh = radius + 1;
    const int32_t halo_r = radius + 1;
    const int32_t halo_manh = radius + 2;

    // Soft SE ground drop shadow beneath the raised anthill mound
    for (int32_t dy = -radius; dy <= radius; ++dy) {
        for (int32_t dx = -radius; dx <= radius; ++dx) {
            if (std::abs(dx) + std::abs(dy) > body_manh) continue;
            preview_blend_px(rgba, rw, rh, cx + dx + 2, cy + dy + 2, kOutline, 46u);
            preview_blend_px(rgba, rw, rh, cx + dx + 1, cy + dy + 1, kOutline, 96u);
        }
    }

    // 1px dark octagonal outline halo
    for (int32_t dy = -halo_r; dy <= halo_r; ++dy) {
        for (int32_t dx = -halo_r; dx <= halo_r; ++dx) {
            const int32_t adx = std::abs(dx);
            const int32_t ady = std::abs(dy);
            if (adx + ady > halo_manh) continue;
            if (adx <= radius && ady <= radius && adx + ady <= body_manh) continue;
            preview_blend_px(rgba, rw, rh, cx + dx, cy + dy, kOutline, 235u);
        }
    }

    // Crisp octagonal fort/mound body
    const PreviewRgb fill = is_black ? team_rim : team_fill;
    const PreviewRgb inner_col = is_black ? team_fill : team_deep;
    const PreviewRgb hi = is_black ? PreviewRgb{255, 255, 255} : team_rim;

    for (int32_t dy = -radius; dy <= radius; ++dy) {
        for (int32_t dx = -radius; dx <= radius; ++dx) {
            const int32_t adx = std::abs(dx);
            const int32_t ady = std::abs(dy);
            if (adx + ady > body_manh) continue;
            PreviewRgb col = fill;
            if (is_black) {
                if (adx <= 1 && ady <= 1) {
                    col = (dx == 0 && dy == 0) ? hi : inner_col;
                }
            } else {
                if (dx == 0 && dy == 0) {
                    col = inner_col;
                } else if (dx <= 0 && dy <= 0 && (adx + ady) <= radius) {
                    col = hi;
                } else if (dx == radius || dy == radius) {
                    col = preview_shade_rgb(fill, -26);
                }
            }
            preview_set_px(rgba, rw, rh, cx + dx, cy + dy, col);
        }
    }
}

}  // namespace

MapPreview render_map_preview_3d_in_box(const assets::LevelData& level, int32_t inner) {
    MapPreview out;
    sim::Grid grid;
    if (inner <= 0 || !grid.init_from_level(level)) return out;
    const int32_t map_w = static_cast<int32_t>(grid.width());
    const int32_t map_h = static_cast<int32_t>(grid.height());
    if (map_w <= 0 || map_h <= 0) return out;

    const MapPreviewSize fit = map_preview_fit(grid.width(), grid.height(), inner);
    if (fit.width <= 0 || fit.height <= 0) return out;

    const int32_t rw = fit.width;
    const int32_t rh = fit.height;
    const size_t pixel_count = static_cast<size_t>(rw) * static_cast<size_t>(rh);

    out.width = rw;
    out.height = rh;
    out.scale = 0;
    out.sampled = false;
    out.cols = grid.width();
    out.rows = grid.height();
    out.players = static_cast<uint32_t>(grid.anthills().size());
    out.rendered = false;
    out.rgba.assign(pixel_count * 4u, 255u);

    const size_t stride = static_cast<size_t>(map_w);
    const size_t total_cells = stride * static_cast<size_t>(map_h);
    std::vector<uint8_t> cls_grid(total_cells, 0u);
    std::vector<uint8_t> obstacle_grid(total_cells, 0u);
    std::vector<uint8_t> water_dist_chamfer(total_cells, 0u);
    std::vector<float> elev(total_cells, 0.18f);
    std::vector<uint8_t> wet_bank(total_cells, 0u);
    std::vector<uint8_t> stone_edge(total_cells, 0u);

    for (int32_t cy = 0; cy < map_h; ++cy) {
        for (int32_t cx = 0; cx < map_w; ++cx) {
            const size_t idx = static_cast<size_t>(cy) * stride + static_cast<size_t>(cx);
            const sim::TileCell& cell = grid.get_cell(static_cast<uint32_t>(cx), static_cast<uint32_t>(cy));
            const uint8_t c = preview_terrain_class_3d(cell);
            cls_grid[idx] = c;
            obstacle_grid[idx] = (cell.terrain_type == sim::TERRAIN_OBSTACLE || cell.is_obstacle_overlay) ? uint8_t{1} : uint8_t{0};
            water_dist_chamfer[idx] = (c == 2u) ? uint8_t{24} : uint8_t{0};
        }
    }

    // 2-pass Chamfer 3-4 shore distance transform for smooth circular bathymetric water depth
    for (int32_t cy = 0; cy < map_h; ++cy) {
        for (int32_t cx = 0; cx < map_w; ++cx) {
            const size_t idx = static_cast<size_t>(cy) * stride + static_cast<size_t>(cx);
            if (water_dist_chamfer[idx] == 0u) continue;
            int32_t d = static_cast<int32_t>(water_dist_chamfer[idx]);
            if (cx > 0) d = std::min(d, static_cast<int32_t>(water_dist_chamfer[idx - 1u]) + 3);
            if (cy > 0) d = std::min(d, static_cast<int32_t>(water_dist_chamfer[idx - stride]) + 3);
            if (cx > 0 && cy > 0) d = std::min(d, static_cast<int32_t>(water_dist_chamfer[idx - stride - 1u]) + 4);
            if (cx + 1 < map_w && cy > 0) d = std::min(d, static_cast<int32_t>(water_dist_chamfer[idx - stride + 1u]) + 4);
            water_dist_chamfer[idx] = static_cast<uint8_t>(std::min(d, 24));
        }
    }
    for (int32_t cy = map_h - 1; cy >= 0; --cy) {
        for (int32_t cx = map_w - 1; cx >= 0; --cx) {
            const size_t idx = static_cast<size_t>(cy) * stride + static_cast<size_t>(cx);
            if (water_dist_chamfer[idx] == 0u) continue;
            int32_t d = static_cast<int32_t>(water_dist_chamfer[idx]);
            if (cx + 1 < map_w) d = std::min(d, static_cast<int32_t>(water_dist_chamfer[idx + 1u]) + 3);
            if (cy + 1 < map_h) d = std::min(d, static_cast<int32_t>(water_dist_chamfer[idx + stride]) + 3);
            if (cx + 1 < map_w && cy + 1 < map_h) d = std::min(d, static_cast<int32_t>(water_dist_chamfer[idx + stride + 1u]) + 4);
            if (cx > 0 && cy + 1 < map_h) d = std::min(d, static_cast<int32_t>(water_dist_chamfer[idx + stride - 1u]) + 4);
            water_dist_chamfer[idx] = static_cast<uint8_t>(std::min(d, 24));
        }
    }

    // Continuous elevation, wet shoreline proximity, and mossy stone-edge mask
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

    auto sample_elev = [&](float fx, float fy) -> float {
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

    // Pass 1: Aerial 3D terrain biome base with organic mottling, relief shading, and bathymetric water
    const uint32_t map_seed = grid.width() * 73856093u ^ grid.height() * 19349663u;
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

            const float n_macro = preview_value_noise_2d(fx * 0.28f, fy * 0.28f, map_seed);
            const float n_mid = preview_value_noise_2d(fx * 0.85f, fy * 0.85f, map_seed + 17u);
            const float n_fine = preview_value_noise_2d(static_cast<float>(x) * 0.72f, static_cast<float>(y) * 0.72f, map_seed + 53u);
            const float mottle = n_macro * 0.52f + n_mid * 0.32f + n_fine * 0.16f;
            const float coast_warp = (n_mid - 0.5f) * 0.12f + (n_fine - 0.5f) * 0.04f;

            // Rich sunlit garden 3D biome palette (zero CHD palette dependency)
            PreviewRgb earth_col = preview_lerp_rgb(PreviewRgb{132, 138, 100}, PreviewRgb{148, 134, 104}, mottle);
            if (w_moss > 0.01f) {
                earth_col = preview_lerp_rgb(earth_col, PreviewRgb{98, 124, 82}, std::clamp(w_moss * 0.34f, 0.0f, 0.34f));
            }
            PreviewRgb gravel_col = preview_lerp_rgb(PreviewRgb{156, 142, 114}, PreviewRgb{174, 158, 128}, mottle);
            gravel_col = preview_shade_rgb(gravel_col, static_cast<int32_t>(std::lround((n_fine - 0.5f) * 10.0f)));
            const PreviewRgb mud_col = preview_lerp_rgb(PreviewRgb{68, 72, 77}, PreviewRgb{86, 90, 96}, mottle);
            const PreviewRgb slate_col = preview_lerp_rgb(PreviewRgb{88, 98, 116}, PreviewRgb{110, 120, 138}, n_mid * 0.55f + n_fine * 0.45f);

            const float w_land_raw = w_earth + w_gravel + w_mud + w_slate;
            PreviewRgb land_col = earth_col;
            if (w_land_raw > 0.001f) {
                const float base_sum = w_earth + w_gravel;
                if (base_sum > 0.001f) {
                    land_col = preview_lerp_rgb(earth_col, gravel_col, w_gravel / base_sum);
                } else {
                    land_col = (w_mud >= w_slate) ? mud_col : slate_col;
                }
                if (w_mud > 0.001f) {
                    const float mud_t = preview_smoothstep(0.10f, 0.90f, (w_mud / w_land_raw) + coast_warp * 0.5f);
                    land_col = preview_lerp_rgb(land_col, mud_col, mud_t);
                }
                if (w_slate > 0.001f) {
                    const float slate_t = preview_smoothstep(0.18f, 0.82f, (w_slate / w_land_raw) + coast_warp * 0.4f);
                    land_col = preview_lerp_rgb(land_col, slate_col, slate_t);
                }
            }

            const float shore_wet = std::clamp(w_water * 1.45f + w_wet * 0.48f, 0.0f, 1.0f);
            if (shore_wet > 0.02f) {
                land_col = preview_lerp_rgb(land_col, PreviewRgb{74, 72, 58}, shore_wet * 0.40f);
            }

            const float e_nw = sample_elev(fx - 0.65f, fy - 0.65f);
            const float e_se = sample_elev(fx + 0.65f, fy + 0.65f);
            const float slope = e_se - e_nw;
            const int32_t land_shade = std::clamp(
                static_cast<int32_t>(std::lround(slope * 18.0f + (n_fine - 0.5f) * 5.0f)), -22, 18);
            land_col = preview_shade_rgb(land_col, land_shade);

            const float water_alpha = (w_water > 0.001f)
                ? preview_smoothstep(0.38f, 0.60f, w_water + coast_warp)
                : 0.0f;

            PreviewRgb col = land_col;
            if (water_alpha > 0.001f) {
                const float d_smooth = sample_water_dist(fx, fy);
                const float t_mid = std::clamp((d_smooth - 0.45f) / 1.55f, 0.0f, 1.0f);
                const float t_deep = std::clamp((d_smooth - 1.85f) / 1.95f, 0.0f, 1.0f);
                PreviewRgb water_col = preview_lerp_rgb(PreviewRgb{52, 146, 200}, PreviewRgb{30, 94, 162}, t_mid);
                water_col = preview_lerp_rgb(water_col, PreviewRgb{18, 52, 116}, t_deep);

                if (d_smooth < 1.25f) {
                    const float foam = preview_smoothstep(1.22f, 0.40f, d_smooth) * (0.16f + 0.24f * n_mid);
                    water_col = preview_lerp_rgb(water_col, PreviewRgb{140, 212, 236}, std::clamp(foam, 0.0f, 0.34f));
                }

                const float ripple = preview_value_noise_2d(fx * 1.45f + fy * 0.35f, fy * 3.1f - fx * 0.25f, map_seed + 91u);
                const int32_t water_shade = std::clamp(static_cast<int32_t>(std::lround(slope * 9.0f)), -12, 8) +
                                            static_cast<int32_t>(std::lround((ripple - 0.5f) * 12.0f));
                water_col = preview_shade_rgb(water_col, water_shade);
                col = preview_lerp_rgb(land_col, water_col, water_alpha);
            }

            preview_set_px(out.rgba, rw, rh, x, y, col);
        }
    }

    // Pass 2: Visible map objects (rocks, obstacles, bridges, food, power-ups, foliage) with soft SE drop shadows
    constexpr uint16_t kPreviewTerrainObstacle = 0x7FFDu;
    std::vector<uint16_t> vis_obj(pixel_count, kMinimapNoObject);
    for (int32_t y = 0; y < rh; ++y) {
        const int32_t cy = std::min<int32_t>(map_h - 1, static_cast<int32_t>(static_cast<int64_t>(y) * map_h / rh));
        for (int32_t x = 0; x < rw; ++x) {
            const int32_t cx = std::min<int32_t>(map_w - 1, static_cast<int32_t>(static_cast<int64_t>(x) * map_w / rw));
            const sim::TileCell& cell = grid.get_cell(static_cast<uint32_t>(cx), static_cast<uint32_t>(cy));
            const uint16_t id = minimap_object_id(cell);
            const size_t pidx = static_cast<size_t>(y) * static_cast<size_t>(rw) + static_cast<size_t>(x);

            if (id != kMinimapNoObject && !minimap_is_bomb(id) && !preview_is_start_marker_tile(id)) {
                const uint8_t flags = sim::movement::tile_flags_of(id);
                const bool is_bridge = sim::movement::is_bridge_tile(id);
                const bool is_fire = (id == sim::TILE_FIREWALL);
                const bool is_food = ((flags & sim::movement::kTileFlagFood) != 0u) || (id == sim::TILE_LUNCHBOX) || cell.has_food();
                const bool is_powerup = ((flags & sim::movement::kTileFlagPowerUp) != 0u) || cell.has_powerup();
                const bool is_hill = preview_is_anthill_tile(id);
                const bool is_foliage = preview_is_foliage_tile(id);
                const bool known_obj = minimap_object_entry(id) != 0u || cell.is_obstacle_overlay;
                if (is_bridge || is_fire || is_food || is_powerup || is_hill || is_foliage || known_obj) {
                    vis_obj[pidx] = id;
                    continue;
                }
            }
            if (cell.terrain_type == sim::TERRAIN_OBSTACLE) {
                vis_obj[pidx] = kPreviewTerrainObstacle;
            }
        }
    }

    constexpr PreviewRgb kGroundShadow{14, 18, 22};
    for (int32_t y = 0; y < rh; ++y) {
        for (int32_t x = 0; x < rw; ++x) {
            const uint16_t id = vis_obj[static_cast<size_t>(y) * static_cast<size_t>(rw) + static_cast<size_t>(x)];
            if (id == kMinimapNoObject || id == sim::TILE_FIREWALL) continue;
            if (id != kPreviewTerrainObstacle && (sim::movement::tile_flags_of(id) & sim::movement::kTileFlagPowerUp) != 0u) continue;
            const int32_t sx1 = x + 1, sy1 = y + 1;
            if (sx1 < rw && sy1 < rh && vis_obj[static_cast<size_t>(sy1) * static_cast<size_t>(rw) + static_cast<size_t>(sx1)] == kMinimapNoObject) {
                preview_blend_px(out.rgba, rw, rh, sx1, sy1, kGroundShadow, 78u);
            }
            const int32_t sx2 = x + 2, sy2 = y + 2;
            if (sx2 < rw && sy2 < rh && vis_obj[static_cast<size_t>(sy2) * static_cast<size_t>(rw) + static_cast<size_t>(sx2)] == kMinimapNoObject) {
                preview_blend_px(out.rgba, rw, rh, sx2, sy2, kGroundShadow, 34u);
            }
        }
    }

    auto cell_has_same_obj = [&](int32_t nx, int32_t ny, uint16_t id) -> bool {
        if (nx < 0 || ny < 0 || nx >= map_w || ny >= map_h) return false;
        const sim::TileCell& nc = grid.get_cell(static_cast<uint32_t>(nx), static_cast<uint32_t>(ny));
        if (id == kPreviewTerrainObstacle) return nc.terrain_type == sim::TERRAIN_OBSTACLE;
        return minimap_object_id(nc) == id;
    };

    for (int32_t y = 0; y < rh; ++y) {
        const int32_t cy = std::min<int32_t>(map_h - 1, static_cast<int32_t>(static_cast<int64_t>(y) * map_h / rh));
        for (int32_t x = 0; x < rw; ++x) {
            const uint16_t id = vis_obj[static_cast<size_t>(y) * static_cast<size_t>(rw) + static_cast<size_t>(x)];
            if (id == kMinimapNoObject) continue;
            const int32_t cx = std::min<int32_t>(map_w - 1, static_cast<int32_t>(static_cast<int64_t>(x) * map_w / rw));
            const float micro = preview_hash2d_01(x, y, 31u);
            const bool nw_edge = !cell_has_same_obj(cx - 1, cy, id) || !cell_has_same_obj(cx, cy - 1, id);
            const bool se_edge = !cell_has_same_obj(cx + 1, cy, id) || !cell_has_same_obj(cx, cy + 1, id);

            if (id == kPreviewTerrainObstacle) {
                PreviewRgb col = preview_lerp_rgb(PreviewRgb{74, 80, 92}, PreviewRgb{96, 104, 118}, micro);
                if (nw_edge) col = preview_shade_rgb(col, 18);
                else if (se_edge) col = preview_shade_rgb(col, -22);
                preview_set_px(out.rgba, rw, rh, x, y, col);
                continue;
            }

            const sim::TileCell& cell = grid.get_cell(static_cast<uint32_t>(cx), static_cast<uint32_t>(cy));
            const uint8_t flags = sim::movement::tile_flags_of(id);
            const bool is_bridge = sim::movement::is_bridge_tile(id);
            const bool is_fire = (id == sim::TILE_FIREWALL);
            const bool is_food = ((flags & sim::movement::kTileFlagFood) != 0u) || (id == sim::TILE_LUNCHBOX) || cell.has_food();
            const bool is_powerup = ((flags & sim::movement::kTileFlagPowerUp) != 0u) || cell.has_powerup();
            const bool is_hill = preview_is_anthill_tile(id);
            const bool is_foliage = preview_is_foliage_tile(id);

            if (is_bridge) {
                const float plank = (((x + y) & 1) == 0) ? 0.65f : 0.35f;
                PreviewRgb col = preview_lerp_rgb(PreviewRgb{152, 112, 66}, PreviewRgb{178, 136, 86}, micro * 0.55f + plank * 0.45f);
                if (nw_edge) col = preview_shade_rgb(col, 14);
                else if (se_edge) col = preview_shade_rgb(col, -20);
                preview_set_px(out.rgba, rw, rh, x, y, col);
            } else if (is_fire) {
                const PreviewRgb col = (!nw_edge && !se_edge)
                    ? PreviewRgb{255, 202, 76}
                    : preview_lerp_rgb(PreviewRgb{238, 110, 34}, PreviewRgb{252, 148, 52}, micro);
                preview_set_px(out.rgba, rw, rh, x, y, col);
            } else if (is_food) {
                PreviewRgb col = preview_lerp_rgb(PreviewRgb{230, 178, 68}, PreviewRgb{246, 202, 92}, micro);
                if (nw_edge) col = PreviewRgb{252, 220, 122};
                else if (se_edge) col = PreviewRgb{194, 142, 46};
                preview_set_px(out.rgba, rw, rh, x, y, col);
            } else if (is_powerup) {
                const PreviewRgb col = nw_edge ? PreviewRgb{156, 246, 252} : PreviewRgb{74, 218, 236};
                preview_set_px(out.rgba, rw, rh, x, y, col);
            } else if (is_hill) {
                const uint8_t hill_team = static_cast<uint8_t>(248u - id);
                const PreviewRgb base = preview_lerp_rgb(PreviewRgb{106, 86, 62}, preview_to_rgb(team_colors::minimap_fill(hill_team)), 0.30f);
                preview_set_px(out.rgba, rw, rh, x, y, base);
            } else if (is_foliage) {
                PreviewRgb col = preview_lerp_rgb(PreviewRgb{52, 118, 56}, PreviewRgb{76, 152, 72}, micro);
                if (nw_edge) col = preview_shade_rgb(col, 12);
                else if (se_edge) col = preview_shade_rgb(col, -18);
                preview_blend_px(out.rgba, rw, rh, x, y, col, 228u);
            } else if (preview_is_rock_tile(id)) {
                PreviewRgb col = preview_lerp_rgb(PreviewRgb{86, 94, 108}, PreviewRgb{108, 116, 132}, micro);
                if (nw_edge) col = preview_shade_rgb(col, 20);
                else if (se_edge) col = preview_shade_rgb(col, -24);
                preview_set_px(out.rgba, rw, rh, x, y, col);
            } else {
                PreviewRgb col = preview_lerp_rgb(PreviewRgb{112, 100, 86}, PreviewRgb{134, 120, 104}, micro);
                if (nw_edge) col = preview_shade_rgb(col, 16);
                else if (se_edge) col = preview_shade_rgb(col, -20);
                preview_set_px(out.rgba, rw, rh, x, y, col);
            }
        }
    }

    // Pass 3: Lush shaded foliage canopies for map plants (flowers & clovers)
    const int64_t world_w_px = static_cast<int64_t>(map_w) * 32;
    const int64_t world_h_px = static_cast<int64_t>(map_h) * 32;
    auto to_img_x = [&](int64_t wx) -> int32_t { return static_cast<int32_t>(wx * rw / world_w_px); };
    auto to_img_y = [&](int64_t wy) -> int32_t { return static_cast<int32_t>(wy * rh / world_h_px); };

    constexpr std::array<PreviewRgb, 4> kFlowerPetals = {{
        PreviewRgb{238, 134, 174},
        PreviewRgb{246, 208, 86},
        PreviewRgb{194, 156, 238},
        PreviewRgb{244, 242, 232},
    }};
    for (const auto& plant : grid.plants()) {
        const uint16_t entry = minimap_object_entry(plant.tile_id);
        if ((entry >> 8u) == 0u) continue;
        const int32_t px = to_img_x(static_cast<int64_t>(plant.x) * 32 + 16);
        const int32_t py = to_img_y(static_cast<int64_t>(plant.y) * 32 + 16);
        const bool is_flower = preview_is_flower_tile(plant.tile_id);
        const bool is_clover = preview_is_clover_tile(plant.tile_id);

        preview_blend_px(out.rgba, rw, rh, px + 1, py + 2, PreviewRgb{16, 24, 18}, 64u);
        preview_blend_px(out.rgba, rw, rh, px + 2, py + 1, PreviewRgb{16, 24, 18}, 52u);

        if (is_clover) {
            preview_blend_px(out.rgba, rw, rh, px - 1, py - 1, PreviewRgb{56, 124, 58}, 145u);
            preview_blend_px(out.rgba, rw, rh, px,     py - 1, PreviewRgb{58, 130, 60}, 180u);
            preview_blend_px(out.rgba, rw, rh, px - 1, py,     PreviewRgb{50, 118, 54}, 175u);
            preview_blend_px(out.rgba, rw, rh, px,     py,     PreviewRgb{42, 108, 48}, 215u);
            preview_blend_px(out.rgba, rw, rh, px + 1, py,     PreviewRgb{34, 92, 42},  170u);
            preview_blend_px(out.rgba, rw, rh, px,     py + 1, PreviewRgb{30, 84, 38},  170u);
            preview_blend_px(out.rgba, rw, rh, px + 1, py + 1, PreviewRgb{26, 74, 34},  120u);
        } else {
            preview_blend_px(out.rgba, rw, rh, px - 1, py - 1, PreviewRgb{78, 160, 78}, 140u);
            preview_blend_px(out.rgba, rw, rh, px,     py - 1, PreviewRgb{74, 154, 74}, 185u);
            preview_blend_px(out.rgba, rw, rh, px - 1, py,     PreviewRgb{66, 144, 68}, 180u);
            preview_blend_px(out.rgba, rw, rh, px,     py,     PreviewRgb{56, 134, 62}, 215u);
            preview_blend_px(out.rgba, rw, rh, px + 1, py,     PreviewRgb{44, 112, 50}, 170u);
            preview_blend_px(out.rgba, rw, rh, px,     py + 1, PreviewRgb{40, 102, 46}, 170u);
            preview_blend_px(out.rgba, rw, rh, px + 1, py + 1, PreviewRgb{32, 86, 38},  120u);

            if (is_flower) {
                const uint32_t p_hash = static_cast<uint32_t>(plant.tile_id) * 2654435761u ^
                                        (static_cast<uint32_t>(plant.x) * 31u + static_cast<uint32_t>(plant.y) * 17u);
                const PreviewRgb petal = kFlowerPetals[static_cast<size_t>(p_hash & 3u)];
                preview_blend_px(out.rgba, rw, rh, px, py, petal, 210u);
                if ((p_hash & 4u) != 0u) {
                    preview_blend_px(out.rgba, rw, rh, px - 1, py, petal, 120u);
                } else {
                    preview_blend_px(out.rgba, rw, rh, px, py - 1, petal, 120u);
                }
            }
        }
    }

    // Pass 4: High-contrast octagonal team anthill markers
    const int32_t hill_radius = (std::min(rw, rh) >= 140) ? 3 : 2;
    for (const auto& hill : grid.anthills()) {
        const int32_t hx = std::clamp(to_img_x(static_cast<int64_t>(hill.x) * 32 + 64), 0, rw - 1);
        const int32_t hy = std::clamp(to_img_y(static_cast<int64_t>(hill.y) * 32 + 64), 0, rh - 1);
        draw_preview_3d_anthill(out.rgba, rw, rh, hx, hy, hill.team_id, hill_radius);
    }

    return out;
}

std::string map_preview_caption(const MapPreview& preview) {
    std::string text = std::to_string(preview.cols) + " x " + std::to_string(preview.rows) + " cells";
    if (preview.players > 0) text += " \xC2\xB7 " + std::to_string(preview.players) + (preview.players == 1 ? " player" : " players");
    return text;
}

}  // namespace ants::app
