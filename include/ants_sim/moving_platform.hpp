#pragma once

#include <cstddef>
#include <cstdint>

namespace ants::sim {

// Spacious 4x3 deck (#400): room for 4-5 riders around a 2x2 centerpiece. The
// east berth is column 23 so the deck ends flush with the east rim (x >= 27).
// The logical footprint moves at half-cell crossings. The signed remainder
// belongs to the entire deck (riders, cargo and pointer projection alike).
struct MovingPlatform {
    static constexpr int16_t rim = 720;
    static constexpr int west = 17, east = 23, width = 4, depth = 3;
    static constexpr int dwell = 80, travel = 112, half = dwell + travel;
    int row{};
    int phase{};
    int x256{};

    static constexpr MovingPlatform at(std::size_t lane, uint64_t tick) noexcept {
        const int index = static_cast<int>(lane);
        const int phase = (static_cast<int>(tick % (2u * half)) + index * 128) % (2 * half);
        const int leg = phase % half;
        const int distance = leg < dwell ? 0 : (leg - dwell) * (east - west) * 256 / travel;
        return {7 + 10 * index, phase, phase < half ? west * 256 + distance : east * 256 - distance};
    }
    constexpr bool docked() const noexcept { return phase % half < dwell; }
    constexpr int col() const noexcept { return (x256 + 128) / 256; }
    constexpr int offset256() const noexcept { return x256 - col() * 256; }
    constexpr bool contains(int x, int y) const noexcept {
        return x >= col() && x < col() + width && y >= row && y < row + depth;
    }

    // Recessed sandstone bays leave straight berths at the three crossings.
    static constexpr int bank(int row) noexcept {
        constexpr int profile[] = {15,14,14,16,16,17,17,17,17,17,14,14,15,16,16,17,17,17,
                                   17,17,15,13,13,15,16,17,17,17,17,17,14,14,15,16,16,15};
        return row >= 0 && row < 36 ? profile[row] : west;
    }
};
} // namespace ants::sim
