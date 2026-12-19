#pragma once

#include <cstddef>
#include <cstdint>

namespace ants::sim {

constexpr int kDeckTickMs = 50;   // the length of a simulation tick (TICK_MS in sim_engine.hpp, which asserts that the two agree)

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

// A moving platform of a Map Maker elevation sidecar (#416; docs/MAP_MAKER_ELEVATION.md): a deck of rows x cols cells that rides in a straight line between two
// docks (the top left cell of the deck at dock A and at dock B, in one row or in one column), waits `dwell` ticks at each dock and takes `travel` ticks for a trip.
// Like the Grand Canyon's decks it keeps its place in 1/256 of a tile; the logical footprint moves at half-cell crossings and the signed remainder belongs to the
// whole deck. Its height follows the two docks' heights.
struct LinkDeck {
    int row_a{}, col_a{}, row_b{}, col_b{};     // the deck's top left cell at dock A and at dock B
    int rows{}, cols{};                         // the deck's size in cells
    int dwell{}, travel{};                      // ticks (50 ms) at a dock and for one trip (travel >= 1)
    int16_t elev_a{}, elev_b{};                 // the height of the deck at each dock (millitiles)
    int food_points{};                          // 0 = none, else the value of the lunchbox put on the deck's middle cell
    int phase{};
    int x256{}, y256{};
    int16_t elev{};

    constexpr int half() const noexcept { return dwell + travel; }
    void update(uint64_t tick) noexcept {
        const int h = half();
        if (h <= 0 || travel <= 0) return;
        phase = static_cast<int>(tick % (2u * static_cast<uint64_t>(h)));
        const bool back = phase >= h;
        const int leg = phase % h;
        const int moved = leg < dwell ? 0 : leg - dwell;
        const int fr = back ? row_b : row_a, fc = back ? col_b : col_a, tr = back ? row_a : row_b, tc = back ? col_a : col_b;
        const int fe = back ? elev_b : elev_a, te = back ? elev_a : elev_b;
        y256 = fr * 256 + (tr - fr) * 256 * moved / travel;
        x256 = fc * 256 + (tc - fc) * 256 * moved / travel;
        elev = static_cast<int16_t>(fe + (te - fe) * moved / travel);
    }
    constexpr bool docked() const noexcept { return half() > 0 && phase % half() < dwell; }
    constexpr int col() const noexcept { return (x256 + 128) / 256; }
    constexpr int row() const noexcept { return (y256 + 128) / 256; }
    constexpr bool contains(int x, int y) const noexcept {
        return x >= col() && x < col() + cols && y >= row() && y < row() + rows;
    }
};
} // namespace ants::sim
