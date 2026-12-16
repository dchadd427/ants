// The loader's rules numbers of the engine:
//   * fire_wall_as_original (docs/reverse_engineering/map_loader_fidelity.md, section 8; replay::kSimRulesFireWallFirst = 9): whether the next init() reads a fire wall of the map file as the original does.
//   * ignore_orphan_water_block4 (docs/ORIGINAL_PROGRAM.md, docs/GAME_REVERSE_ENGINEERING.md 4.5 / 5.37; replay::kSimRulesOrphanWaterFirst = 16): whether the next init() skips setting static_solid on orphaned Block-4 water records.
//   * file_bombs_neutral (docs/reverse_engineering/map_file_bombs.md, docs/GAME_REVERSE_ENGINEERING.md; replay::kSimRulesFileBombsNeutralFirst = 18): whether the next init() loads pre-placed map-file bombs as neutral (interactive_owner = 255).
//   * ignore_orphan_block4_all (docs/ORIGINAL_PROGRAM.md, docs/GAME_REVERSE_ENGINEERING.md 4.5 / 5.37; replay::kSimRulesOrphanBlock4AllFirst = 20): whether the next init() skips setting static_solid on ALL orphaned Block-4 records regardless of terrain.
//   * clear_absent_hill_solid (docs/ORIGINAL_PROGRAM.md, docs/reverse_engineering/map_loader_fidelity.md; replay::kSimRulesClearAbsentHillSolidFirst = 22): whether the next init() clears baked Layer-1 solid bits under erased absent-team anthill footprints (row 0 stays solid).
// All five settings are reset by SimulationEngine::set_game_mode (back to the rules of a match played now), configured by the player of an old recording (replay::begin_match), and kept by init().
#include "sim_engine_impl.hpp"

namespace ants::sim {

void SimulationEngine::set_fire_wall_as_original(bool on) {
    impl_->fire_wall_as_original_ = on;
    impl_->world_state_dirty_ = true;
}

bool SimulationEngine::fire_wall_as_original() const noexcept {
    return impl_->fire_wall_as_original_;
}

void SimulationEngine::set_ignore_orphan_water_block4(bool on) {
    impl_->ignore_orphan_water_block4_ = on;
    impl_->world_state_dirty_ = true;
}

bool SimulationEngine::ignore_orphan_water_block4() const noexcept {
    return impl_->ignore_orphan_water_block4_;
}

void SimulationEngine::set_file_bombs_neutral(bool on) {
    impl_->file_bombs_neutral_ = on;
    impl_->world_state_dirty_ = true;
}

bool SimulationEngine::file_bombs_neutral() const noexcept {
    return impl_->file_bombs_neutral_;
}

void SimulationEngine::set_ignore_orphan_block4_all(bool on) {
    impl_->ignore_orphan_block4_all_ = on;
    impl_->world_state_dirty_ = true;
}

bool SimulationEngine::ignore_orphan_block4_all() const noexcept {
    return impl_->ignore_orphan_block4_all_;
}

void SimulationEngine::set_clear_absent_hill_solid(bool on) {
    impl_->clear_absent_hill_solid_ = on;
    impl_->world_state_dirty_ = true;
}

bool SimulationEngine::clear_absent_hill_solid() const noexcept {
    return impl_->clear_absent_hill_solid_;
}

}  // namespace ants::sim
