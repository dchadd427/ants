#pragma once

#include "ants_ai/tasks.hpp"

namespace ants::ai {

enum class Cast { Ignite = 37, Plant = 28, Extinguish = 26, Defuse = 23, DigLand = 28 };
constexpr int32_t kNoContact = 1000000;
int32_t busy_ticks(sim::UnitState state) noexcept;
int32_t home_distance(const BotView& view, const AntView& ant, const HillInfo& hill);
int32_t earliest_enemy_contact_ticks(const BotView& view, sim::TileCoord tile, int32_t limit);
bool cast_threatened(const BotView& view, const AntView& caster, sim::TileCoord target);
bool abort_walk_in(TaskContext& context, const AntView& caster, sim::TileCoord target);

}  // namespace ants::ai
