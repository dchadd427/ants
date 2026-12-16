#pragma once

#include "ants_ai/bot_view.hpp"

namespace ants::ai {

enum class Hazard { None, Water, EnemyFire, FireRecovery };
struct Landing {
    sim::TileCoord tile;
    uint8_t dir{8};
    Hazard hazard{Hazard::None};
    int32_t recovery_ticks{20};
    bool dangerous() const noexcept { return hazard == Hazard::Water || hazard == Hazard::EnemyFire; }
};

Landing knock_landing(const BotView& view, const AntView& attacker, const AntView& victim);

struct TradeEvaluator {
    const BotView& view;
    sim::TileCoord regroup_tile(const AntView& lead, const AntView& target,
                                const std::vector<const AntView*>& defenders, uint32_t cap) const;
    int32_t score(const AntView& ours, const AntView& enemy) const;
    sim::TileCoord fire_safe_approach_tile(const AntView& ours, const AntView& enemy) const;
};

}  // namespace ants::ai
