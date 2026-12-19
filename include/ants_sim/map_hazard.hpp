#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

namespace ants::sim {

// Telegraphed map hazards (#418). The state of every hazard is a pure function
// of the simulation tick, so peers, replays and predicted copies agree without
// extra state. A grid without hazards (every classic map) never runs a cycle.
enum class HazardPhase : uint8_t { Idle, Warning, Erupting, ActiveLava, Cooling };

struct HazardTile {
    int16_t x{-1};
    int16_t y{-1};
};

// One volcano vent: a solid 2x2 cone whose eruptions splash a 3x3 lava pool onto
// a fixed rotation of target patches on its own terrace.
struct VolcanoVent {
    static constexpr int kTargets = 4;
    HazardTile cone;                              // top-left cell of the 2x2 cone
    std::array<HazardTile, kTargets> targets;     // centres of the 3x3 lava patches
    int32_t offset{0};                            // ticks after kStartDelay of the first warning
};

struct VentState {
    HazardPhase phase{HazardPhase::Idle};
    int32_t phase_tick{0};      // ticks spent in the phase
    int32_t phase_length{0};    // length of the phase in ticks (0 while idle before the first eruption)
    uint32_t eruption{0};       // index of the current (or last) eruption
    HazardTile target{};        // centre of the current (or last) lava patch
    // 0 at the start of the phase, approaching 1 at its end.
    float progress() const noexcept {
        return phase_length > 0 ? static_cast<float>(phase_tick) / static_cast<float>(phase_length) : 0.0f;
    }
};

class MapHazardSystem {
public:
    // 20 ticks a second (TICK_MS = 50).
    static constexpr int32_t kStartDelay = 200;   // 10 s of calm after the match starts
    static constexpr int32_t kWarning = 65;       // 3.25 s telegraph
    static constexpr int32_t kErupting = 14;      // 0.7 s of flying lava
    static constexpr int32_t kActiveLava = 110;   // 5.5 s molten pool
    static constexpr int32_t kCooling = 30;       // 1.5 s crust fade (safe)
    static constexpr int32_t kPeriod = 560;       // 28 s per vent
    // The two vents of a terrace erupt as a volley 3 s apart; the other terrace follows 14 s later.
    static constexpr int32_t kPatchRadius = 1;    // 3x3 patch
    // Burn damage: 1 hp on the first tick on molten lava and every kBurnInterval ticks after.
    static constexpr uint8_t kBurnInterval = 6;
    static constexpr std::size_t kVentCount = 4;

    static const std::array<VolcanoVent, kVentCount>& volcano_vents() noexcept;

    // Pure function of the tick (the whole cycle of one vent).
    static VentState vent_state(std::size_t vent, uint64_t tick) noexcept;

    void reset() noexcept;
    void configure_volcano() noexcept;
    bool active() const noexcept { return active_; }
    void update(uint64_t tick) noexcept;

    std::size_t vent_count() const noexcept { return active_ ? kVentCount : 0u; }
    const VentState& vent(std::size_t i) const noexcept { return states_[i]; }
    const VolcanoVent& vent_layout(std::size_t i) const noexcept { return volcano_vents()[i]; }

    // A cell of a 2x2 vent cone.
    bool vent_cell(int32_t x, int32_t y) const noexcept;
    // Molten lava that burns (ActiveLava phase only).
    bool lava_at(int32_t x, int32_t y) const noexcept;
    // The telegraphed target of a pending eruption (Warning or Erupting phase).
    bool warning_at(int32_t x, int32_t y) const noexcept;

    static bool in_patch(HazardTile centre, int32_t x, int32_t y) noexcept {
        return x >= centre.x - kPatchRadius && x <= centre.x + kPatchRadius &&
               y >= centre.y - kPatchRadius && y <= centre.y + kPatchRadius;
    }

private:
    bool active_{false};
    std::array<VentState, kVentCount> states_{};
};

} // namespace ants::sim
