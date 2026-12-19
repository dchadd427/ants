#include "ants_sim/map_hazard.hpp"

namespace ants::sim {

// VOLCANO.LVL (44 x 36): one cone in each corner of the two basalt terraces (north-west, south-west, north-east,
// south-east). Every target patch lies wholly on its own terrace, clear of the anthills, the food piles, the
// power-ups and the cones (test_volcano_hazards checks the layout against the map).
const std::array<VolcanoVent, MapHazardSystem::kVentCount>& MapHazardSystem::volcano_vents() noexcept {
    static const std::array<VolcanoVent, kVentCount> vents{{
        {{1, 1},   {{{4, 15}, {11, 3}, {10, 12}, {4, 3}}}, 0},
        {{1, 33},  {{{4, 20}, {11, 32}, {8, 22}, {4, 32}}}, 60},
        {{41, 1},  {{{39, 15}, {32, 3}, {33, 12}, {39, 3}}}, 280},
        {{41, 33}, {{{39, 20}, {32, 32}, {35, 22}, {39, 32}}}, 340},
    }};
    return vents;
}

VentState MapHazardSystem::vent_state(std::size_t vent, uint64_t tick) noexcept {
    VentState s;
    if (vent >= kVentCount) return s;
    const auto& layout = volcano_vents()[vent];
    const int64_t local = static_cast<int64_t>(tick) - kStartDelay - layout.offset;
    s.target = layout.targets[0];
    if (local < 0) return s;
    const uint64_t eruption = static_cast<uint64_t>(local) / static_cast<uint64_t>(kPeriod);
    int32_t t = static_cast<int32_t>(static_cast<uint64_t>(local) % static_cast<uint64_t>(kPeriod));
    s.eruption = static_cast<uint32_t>(eruption);
    s.target = layout.targets[static_cast<std::size_t>(eruption % VolcanoVent::kTargets)];
    struct Step { HazardPhase phase; int32_t length; };
    constexpr Step steps[] = {{HazardPhase::Warning, kWarning}, {HazardPhase::Erupting, kErupting},
                              {HazardPhase::ActiveLava, kActiveLava}, {HazardPhase::Cooling, kCooling}};
    for (const Step& step : steps) {
        if (t < step.length) {
            s.phase = step.phase;
            s.phase_tick = t;
            s.phase_length = step.length;
            return s;
        }
        t -= step.length;
    }
    s.phase = HazardPhase::Idle;
    s.phase_tick = t;
    s.phase_length = kPeriod - (kWarning + kErupting + kActiveLava + kCooling);
    return s;
}

void MapHazardSystem::reset() noexcept {
    active_ = false;
    states_ = {};
}

void MapHazardSystem::configure_volcano() noexcept {
    active_ = true;
    update(0);
}

void MapHazardSystem::update(uint64_t tick) noexcept {
    if (!active_) return;
    for (std::size_t i = 0; i < kVentCount; ++i) states_[i] = vent_state(i, tick);
}

bool MapHazardSystem::vent_cell(int32_t x, int32_t y) const noexcept {
    if (!active_) return false;
    for (const auto& v : volcano_vents())
        if (x >= v.cone.x && x < v.cone.x + 2 && y >= v.cone.y && y < v.cone.y + 2) return true;
    return false;
}

bool MapHazardSystem::lava_at(int32_t x, int32_t y) const noexcept {
    if (!active_) return false;
    for (const auto& s : states_)
        if (s.phase == HazardPhase::ActiveLava && in_patch(s.target, x, y)) return true;
    return false;
}

bool MapHazardSystem::warning_at(int32_t x, int32_t y) const noexcept {
    if (!active_) return false;
    for (const auto& s : states_)
        if ((s.phase == HazardPhase::Warning || s.phase == HazardPhase::Erupting) && in_patch(s.target, x, y)) return true;
    return false;
}

} // namespace ants::sim
