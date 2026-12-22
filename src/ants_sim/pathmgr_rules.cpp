// The rules number 14 of the original's game and 15 of 187 (docs/GAME_REVERSE_ENGINEERING.md 5.40, "The gap before the path manager's answer"): when the path manager's answer is given.
// The original's PATHMGR is a scheduler task added with a delay of 0 and a period of 50 ms (`0x100e4ff`), so its runs fall on the boundaries of the 50 ms turns, and a click is taken between two runs, whenever it comes:
// an ant that has just been sent by a GoTo (a can't-go clip's end, a raid clip's end) is idle with no path until the next run, an order in that gap is accepted and a Stop is skipped (`0x1028aef`). Until the rules number 13 the engine gave the
// answer of a run at once, at the end of the tick and before the next turn's commands, so that no command ever met an ant in the gap. From the rules number 14 the answer of a run that ends a tick, for a walk that an event asked
// for, a path that is found as well as "no path", is held and given at the start of the next one, after the turn's commands (pathmgr_answer in movement_system.cpp); an order in between replaces the request and drops the held answer.
// The answer to a walk that a command asked for is given at once as before. Nothing else moves: the searches run at the same instants and give the same paths, and the walk of a path that is given at the start of a tick begins at the same
// instant. The setting is made by SimulationEngine::set_game_mode (back to the rule of a match played now) and by the player of an old recording (replay::begin_match), and is kept by init().
#include "sim_engine_impl.hpp"

namespace ants::sim {

void SimulationEngine::set_path_answers_after_commands(bool on) {
    impl_->path_answers_after_commands_ = on;
    impl_->world_state_dirty_ = true;
}

bool SimulationEngine::path_answers_after_commands() const noexcept {
    return impl_->path_answers_after_commands_;
}

void SimulationEngine::set_fow_raid_hides_unseen_fire(bool on) {
    impl_->fow_raid_hides_unseen_fire_ = on;
    impl_->world_state_dirty_ = true;
}

bool SimulationEngine::fow_raid_hides_unseen_fire() const noexcept {
    return impl_->fow_raid_hides_unseen_fire_;
}

void SimulationEngine::set_rally_rules(bool on) {
    impl_->rally_rules_ = on;
}

bool SimulationEngine::rally_rules() const noexcept {
    return impl_->rally_rules_;
}

TileCoord SimulationEngine::base_queue_tile(uint8_t team) const noexcept {
    return impl_->team_ring_tile(team);
}

void SimulationEngine::set_attack_ignores_mate_claims(bool on) {
    impl_->attack_ignores_mate_claims_ = on;
    impl_->world_state_dirty_ = true;
}

bool SimulationEngine::attack_ignores_mate_claims() const noexcept {
    return impl_->attack_ignores_mate_claims_;
}

}  // namespace ants::sim
