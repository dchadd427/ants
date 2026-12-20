#pragma once

#include <cstdint>

namespace ants::app {

// Unzoomed pixels relative to the ant anchor. Both the tactical brackets
// and the pointer use this smaller silhouette while the ant is in water.
struct SwimmerBounds {
    static constexpr int32_t center_y = -3;
    static constexpr int32_t radius = 16;
};

} // namespace ants::app
