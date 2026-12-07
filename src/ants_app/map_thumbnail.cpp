#include "ants_app/map_thumbnail.hpp"

#include <cstring>

#include "ants_app/map_preview.hpp"

namespace ants::app {

namespace {

uint32_t read_be32(const uint8_t* p) noexcept {
    return (static_cast<uint32_t>(p[0]) << 24u) |
           (static_cast<uint32_t>(p[1]) << 16u) |
           (static_cast<uint32_t>(p[2]) << 8u) |
           static_cast<uint32_t>(p[3]);
}

}  // namespace

MapThumbnail make_map_thumbnail(IRenderer& renderer, const assets::LevelData& level,
                                const std::array<assets::ColorRGBA, 256>& palette,
                                int32_t side) {
    MapThumbnail out;
    if (side <= 0 || side > kMapThumbnailMaxSide) {
        out.why = "thumbnail side out of bounds";
        return out;
    }
    MapPreview preview = render_map_preview_world(renderer, level, side, &out.why);
    out.engine = preview.valid();
    if (!preview.valid()) preview = render_map_preview_in_box(level, palette, side);          // (what the setup screen shows when the renderer cannot draw the map)
    if (!preview.valid() || preview.width > side || preview.height > side) {
        out.engine = false;
        return out;
    }
    out.width = side;
    out.height = side;
    out.rgb.resize(static_cast<size_t>(out.width) * static_cast<size_t>(out.height) * 3u);
    for (size_t i = 0; i < out.rgb.size(); i += 3) {
        out.rgb[i] = kMapThumbnailFloor[0];
        out.rgb[i + 1] = kMapThumbnailFloor[1];
        out.rgb[i + 2] = kMapThumbnailFloor[2];
    }
    const int32_t x0 = (side - preview.width) / 2;                // (SetupLayout::preview_picture: centered, rounding down)
    const int32_t y0 = (side - preview.height) / 2;
    for (int32_t y = 0; y < preview.height; ++y) {
        for (int32_t x = 0; x < preview.width; ++x) {
            const uint8_t* src = &preview.rgba[(static_cast<size_t>(y) * static_cast<size_t>(preview.width) + static_cast<size_t>(x)) * 4u];
            uint8_t* dst = &out.rgb[(static_cast<size_t>(y0 + y) * static_cast<size_t>(out.width) + static_cast<size_t>(x0 + x)) * 3u];
            dst[0] = src[0];
            dst[1] = src[1];
            dst[2] = src[2];
        }
    }
    if (out.engine) out.why.clear();
    return out;
}

bool validate_map_thumbnail_png(const uint8_t* data, size_t size,
                                int32_t* out_width, int32_t* out_height,
                                std::string* error) {
    if (out_width != nullptr) *out_width = 0;
    if (out_height != nullptr) *out_height = 0;
    if (data == nullptr || size < 33u) {
        if (error != nullptr) *error = "thumbnail PNG is too small";
        return false;
    }
    if (size > kMapThumbnailMaxBytes) {
        if (error != nullptr) *error = "thumbnail PNG exceeds 2 MiB cap";
        return false;
    }
    static constexpr uint8_t kPngSig[8] = {0x89u, 0x50u, 0x4Eu, 0x47u, 0x0Du, 0x0Au, 0x1Au, 0x0Au};
    if (std::memcmp(data, kPngSig, sizeof(kPngSig)) != 0) {
        if (error != nullptr) *error = "invalid PNG signature";
        return false;
    }
    const uint32_t ihdr_len = read_be32(data + 8u);
    if (ihdr_len != 13u || std::memcmp(data + 12u, "IHDR", 4u) != 0) {
        if (error != nullptr) *error = "missing or malformed PNG IHDR chunk";
        return false;
    }
    const uint32_t width = read_be32(data + 16u);
    const uint32_t height = read_be32(data + 20u);
    const uint8_t bit_depth = data[24u];
    const uint8_t color_type = data[25u];
    const uint8_t compression = data[26u];
    const uint8_t filter = data[27u];
    const uint8_t interlace = data[28u];

    if (width == 0u || height == 0u ||
        width > static_cast<uint32_t>(kMapThumbnailMaxSide) ||
        height > static_cast<uint32_t>(kMapThumbnailMaxSide)) {
        if (error != nullptr) *error = "thumbnail PNG dimensions exceed 640x640 cap";
        return false;
    }
    // Match png_decode.hpp support: 8-bit non-interlaced grayscale (0), RGB (2), GA (4), RGBA (6).
    const bool valid_color = (color_type == 0u || color_type == 2u || color_type == 4u || color_type == 6u);
    if (bit_depth != 8u || !valid_color || compression != 0u || filter != 0u || interlace != 0u) {
        if (error != nullptr) *error = "unsupported PNG color format (requires 8-bit non-interlaced)";
        return false;
    }
    if (out_width != nullptr) *out_width = static_cast<int32_t>(width);
    if (out_height != nullptr) *out_height = static_cast<int32_t>(height);
    return true;
}

}  // namespace ants::app
