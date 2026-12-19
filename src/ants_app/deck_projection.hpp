#pragma once

#include "ants_app/renderer.hpp"

namespace ants::app {

// Sprite hit boxes use raw screen-aligned world pixels. Apply the same
// sub-cell displacement as the mesh before measuring distance or height.
inline int32_t deck_pixel_x(const ViewportCamera& camera, int32_t x, int32_t y) noexcept {
    for (const auto& p : camera.decks) {
        if (p.x256 && p.contains(x / TILE_SIZE, y / TILE_SIZE)) return x + p.offset256() / 8;
    }
    return x;
}

} // namespace ants::app
