#pragma once

// The picture of a map that the game server keeps for the maps of players: the picture that the setup screen shows in its preview box, which is also what the
// library's pictures (tools/map_previews.py) are cut from, so that a submitted map looks like every other map: the game's own drawing of the map (render_map_preview_world) reduced to the box,
// centred on the box's dark floor. A map that cannot be drawn offscreen (too big for one image, or a renderer without render targets) gets what the setup screen shows for it, the picture in the
// colors of the match screen's minimap (render_map_preview_in_box). Made by a small program that links this library; nothing here needs a window.

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "ants_assets/asset_archive.hpp"
#include "ants_assets/lvl_parser.hpp"

namespace ants::app {

class IRenderer;

/// The default side of the classic 2D setup box picture (SetupLayout::preview_inner of the 960 x 540 screen).
constexpr int32_t kMapThumbnailSide = 300;
/// Maximum side length (pixels) accepted for HD 3D map preview thumbnails (Map Setup & Online Lobbies).
constexpr int32_t kMapThumbnailMaxSide = 640;
/// Maximum encoded PNG file size accepted for cached/downloaded HD map thumbnails (2 MiB).
constexpr size_t kMapThumbnailMaxBytes = 2u * 1024u * 1024u;
/// The floor of that box (the color round a map that is not square), as the library's pictures show it
constexpr uint8_t kMapThumbnailFloor[3] = {7, 11, 15};

struct MapThumbnail {
    int32_t width{0};                // requested side (1..kMapThumbnailMaxSide), or 0 when nothing could be drawn
    int32_t height{0};
    bool engine{false};              // drawn by the game's own renderer; false: the minimap-color picture
    std::string why;                 // what the renderer said when it could not draw the map (empty when it did)
    std::vector<uint8_t> rgb;        // width x height pixels of 3 bytes
    bool valid() const noexcept { return width > 0 && height > 0 && rgb.size() == static_cast<size_t>(width) * static_cast<size_t>(height) * 3u; }
};

/// The picture of `level` rendered into a `side x side` square (1..kMapThumbnailMaxSide, default kMapThumbnailSide = 300).
/// Invalid when the level has no grid that either drawing can read or `side` is out of range.
MapThumbnail make_map_thumbnail(IRenderer& renderer, const assets::LevelData& level,
                                const std::array<assets::ColorRGBA, 256>& palette,
                                int32_t side = kMapThumbnailSide);

/// Validates raw PNG bytes for a map thumbnail: 8-byte PNG signature, valid IHDR chunk,
/// dimensions within [1..kMapThumbnailMaxSide] (640x640), and total size <= kMapThumbnailMaxBytes (2 MiB).
bool validate_map_thumbnail_png(const uint8_t* data, size_t size,
                                int32_t* out_width = nullptr, int32_t* out_height = nullptr,
                                std::string* error = nullptr);

}  // namespace ants::app
