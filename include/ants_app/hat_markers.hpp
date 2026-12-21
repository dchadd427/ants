#pragma once

#include <cstdlib>
#include "ants_sim/sim_engine.hpp"

namespace ants::app {

// Stamp after downsampling and fog so even one-tile pickups on large maps
// survive. Defaults never consult live contents of unexplored tiles.
template<class Pixel>
void for_each_hat_pixel(const sim::WorldState& world, int width, int height, Pixel pixel) {
    if (!world.width || !world.height) return;
    auto stamp = [&](size_t i, bool spawn) {
        const int x = static_cast<int>(i % world.width);
        const int y = static_cast<int>(i / world.width);
        const auto vis = world.tile_visibility(x, y);
        if (spawn != (vis == 0) || (vis == 1 && !world.visual_fog_memory)) return;
        const int cx = (2 * x + 1) * width / (2 * static_cast<int>(world.width));
        const int cy = (2 * y + 1) * height / (2 * static_cast<int>(world.height));
        for (int dy = -2; dy <= 2; ++dy) {
            for (int dx = -2; dx <= 2; ++dx) {
                const int d = std::abs(dx) + std::abs(dy);
                if (d <= 2 && cx + dx >= 0 && cx + dx < width && cy + dy >= 0 && cy + dy < height)
                    pixel(cx + dx, cy + dy, vis, d == 2);
            }
        }
    };
    for (auto i : world.default_hat_spawns) stamp(i, true);
    for (size_t i = 0; i < world.cells.size(); ++i) {
        if (world.cells[i].has_powerup()) stamp(i, false);
    }
}

} // namespace ants::app
