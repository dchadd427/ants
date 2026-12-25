#pragma once

#include <cstdint>

namespace ants::app {

// Choice indices shared by the settings model and the per-frame renderer snapshot.
struct VideoControls {
    int32_t visual_style;
    int32_t shadows;
    int32_t terrain_detail;
    int32_t lighting;
    int32_t particles;
    int32_t ant_sheen;
    int32_t resolution_scale;

    static constexpr VideoControls preset(int32_t tier) noexcept {
        if (tier <= 0) return {0, 0, 0, 0, 0, 0, 0};
        if (tier == 1) return {1, 1, 1, 1, 1, 1, 1};
        return {2, 2, 2, 2, 2, 1, 2};
    }

    constexpr int32_t scaled(int32_t pixels) const noexcept {
        const auto size = (static_cast<int64_t>(pixels) * (2 + resolution_scale) + 2) / 4;
        return size > 0 ? static_cast<int32_t>(size) : 1;
    }
};

}  // namespace ants::app
