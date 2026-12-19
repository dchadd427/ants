#pragma once

// The Map Maker's elevation sidecar (#416): the JSON file that web/front/mapmaker_elevation.js writes next to a map ("Save elevation") and that the
// engine reads next to the .LVL it loads (docs/MAP_MAKER_ELEVATION.md). The .LVL file itself is never touched: a classic 1998 map has no sidecar and
// stays 100 % flat (#405). The format is {format: "ants-elevation", version: 1, rows, columns, heights: [[row, column, run, height]],
// slate: [[row, column, run]], platforms: [{id, a, b, length, depth, dwellMs, travelMs, food}]}.
//
// The reader is as strict as the Map Maker's own importSidecar(): a sidecar that is wrong in any part is refused whole (nothing is half applied) and the
// map plays flat. It never throws and never allocates without bound (the file, the nesting and the number of platforms are limited).

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace ants::assets {

constexpr int32_t kSidecarCliffStep = 220;          ///< a step of this many millitiles or more between neighbours is a sheer cliff (the game's rule)
constexpr int32_t kSidecarMaxHeight = 2000;         ///< the highest height a sidecar holds (millitiles)
constexpr size_t  kSidecarMaxPlatforms = 16;
constexpr int32_t kSidecarDwellMinMs = 0, kSidecarDwellMaxMs = 20000;
constexpr int32_t kSidecarTravelMinMs = 400, kSidecarTravelMaxMs = 30000;
constexpr size_t  kSidecarMaxBytes = 1024u * 1024u; ///< a bigger file is not read

/// One moving platform of a sidecar. (a_row, a_col) and (b_row, b_col) are the top left cells of the deck at its two docks.
struct SidecarPlatform {
    std::string id;
    int32_t a_row{0}, a_col{0}, b_row{0}, b_col{0};
    int32_t length{0};          ///< cells along the way the deck travels: 2, 3, 4 or 5
    int32_t depth{0};           ///< cells across it: 2, 2, 3 or 3 (one per length)
    int32_t dwell_ms{0};        ///< pause at each dock (clamped to 0 .. 20000)
    int32_t travel_ms{0};       ///< one trip (clamped to 400 .. 30000)
    int32_t food_points{0};     ///< 0 = no food, 50 or 100 = a lunchbox of that value on the deck
};

struct ElevationSidecar {
    uint32_t rows{0};                       ///< the map's height in cells
    uint32_t columns{0};                    ///< the map's width in cells
    std::vector<int16_t> heights;           ///< rows * columns, millitiles (0 .. 2000), row major
    std::vector<uint8_t> slate;             ///< rows * columns, 1 = slate ramp surface
    std::vector<SidecarPlatform> platforms;

    bool empty() const noexcept { return heights.empty() && slate.empty() && platforms.empty(); }
    int16_t height_at(uint32_t row, uint32_t column) const noexcept {
        const size_t i = static_cast<size_t>(row) * columns + column;
        return (row < rows && column < columns && i < heights.size()) ? heights[i] : int16_t{0};
    }
};

/// Parses and validates the text of a sidecar for a map of `rows` x `columns` cells (the same checks as the Map Maker's importSidecar). On failure `out`
/// is left empty and `error` (when given) says why.
bool parse_elevation_sidecar(std::string_view text, uint32_t rows, uint32_t columns, ElevationSidecar& out, std::string* error = nullptr);

/// The sidecar files looked for next to a map file, in order: "<stem>.elev.json", then "<stem>.elevation.json" (the name the Map Maker's Save elevation
/// button gives its download), also with the stem as the download name writes it. Empty when the path does not end in .lvl (any case).
std::vector<std::string> elevation_sidecar_paths(const std::string& lvl_path);

enum class SidecarLoad : uint8_t { None, Loaded, Rejected };

/// Looks for a sidecar next to `lvl_path` and reads it. None: there is no file (the map stays flat, the normal case of every classic map). Loaded: `out` holds
/// the validated sidecar. Rejected: a file is there but unusable (`message` says why; `out` is empty and the map stays flat).
SidecarLoad load_elevation_sidecar(const std::string& lvl_path, uint32_t rows, uint32_t columns, ElevationSidecar& out, std::string* message = nullptr);

} // namespace ants::assets
