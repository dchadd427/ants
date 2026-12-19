#include "sim_engine_impl.hpp"

#include <algorithm>

namespace ants::sim {

namespace {

void clear_melee_links(SimulationEngineImpl& impl, AntUnit& ant) {
    if (ant.pending_victim != 0) {
        if (AntUnit* victim = impl.find_unit(ant.pending_victim); victim && !victim->removed) {
            victim->engaged = false;
        }
        ant.pending_victim = 0;
    }
    for (auto& other : impl.ants_) {
        if (other && other->pending_victim == ant.id) {
            other->pending_victim = 0;
        }
    }
}

void release_reserved_tile_if_any(SimulationEngineImpl& impl, const AntUnit& ant) {
    if ((ant.loco_action == AntUnit::kActionPlant || ant.loco_action == AntUnit::kActionIgnite) &&
        impl.grid_.in_bounds(ant.orig_special_tile)) {
        auto& cell = impl.grid_.get_cell_mut(static_cast<uint32_t>(ant.orig_special_tile.x),
                                             static_cast<uint32_t>(ant.orig_special_tile.y));
        if (cell.has_reserved()) {
            cell.interactive_id = TILE_EMPTY;
            cell.interactive_owner = 255;
            cell.timer_ticks = 0;
            if (ant.orig_special_tile.y > 0) cell.static_solid = false;
        }
    }
}

} // namespace

bool SimulationEngine::remove_unit_silent(uint32_t ant_id) {
    AntUnit* a = impl_->find_unit(ant_id);
    if (!a || a->removed) return false;

    clear_melee_links(*impl_, *a);
    release_reserved_tile_if_any(*impl_, *a);

    if (a->audio_tracked) {
        impl_->stop_audio_owner(a->id);
        a->audio_tracked = false;
    }

    impl_->cancel_pause(*a);
    impl_->cancel_combat_timer(*a);
    a->burn_end_ms = 0;
    a->frozen = false;
    a->engaged = false;
    a->auto_engage = false;
    a->ae_order = 0;
    a->ae_target = TileCoord{-1, -1};
    a->ae_home_state = 0;

    a->home_state = 0;
    a->home_priority = 0;
    a->home_time_ms = 0;
    a->clear_inventory();

    impl_->clear_path_of(*a);
    impl_->pathmgr_forget_answer(a->id);
    impl_->path_request_serial_.erase(a->id);

    impl_->occ_move(*a, TileCoord{-1, -1});

    a->removed = true;
    a->hp = 0;
    a->state = UnitState::Dead;
    a->death_status = DeathStatus::Alive;
    a->loco_action = AntUnit::kActionNone;
    a->loco = AntUnit::LocoPlayer{};

    impl_->claim_note(*a);
    impl_->occ_note(*a);
    impl_->event_refresh(*a);
    impl_->world_state_dirty_ = true;
    return true;
}

bool SimulationEngine::reset_unit_for_scenario(uint32_t ant_id, AntType type, TileCoord pos) {
    AntUnit* a = impl_->find_unit(ant_id);
    if (!a || a->removed || !impl_->grid_.in_bounds(pos)) return false;

    clear_melee_links(*impl_, *a);
    release_reserved_tile_if_any(*impl_, *a);

    if (a->audio_tracked) {
        impl_->stop_audio_owner(a->id);
        a->audio_tracked = false;
    }

    impl_->cancel_pause(*a);
    impl_->cancel_combat_timer(*a);
    a->burn_end_ms = 0;
    a->frozen = false;
    a->engaged = false;
    a->auto_engage = false;
    a->ae_order = 0;
    a->ae_target = TileCoord{-1, -1};
    a->ae_home_state = 0;

    a->home_state = 0;
    a->home_priority = 0;
    a->home_time_ms = 0;
    a->raid_amount = 0;
    a->is_thief_steal = false;
    a->orig_target_team = 255;
    a->orig_target_ant = 0;
    a->orig_special_tile = TileCoord{-1, -1};
    a->orig_b4 = 0;
    a->orig_food_id = -1;
    a->orig_food_tile = TileCoord{-1, -1};
    a->harvest_amount = 0;
    a->harvest_origin = TileCoord{-1, -1};
    a->ability_target = TileCoord{-1, -1};
    a->knock_flag = false;
    a->flight_tile = TileCoord{-1, -1};
    a->flight_drop_elev = 0;
    a->dive_flag = false;
    a->killer_team = 7;
    a->arrived_this_tick = false;
    a->clear_inventory();

    impl_->clear_path_of(*a);
    impl_->pathmgr_forget_answer(a->id);
    impl_->path_request_serial_.erase(a->id);

    a->type = type;
    a->hp = a->max_hp;
    a->death_status = DeathStatus::Alive;
    // Clear loco_action before set_action so action_cleanup does not finish an interrupted ability.
    a->loco_action = AntUnit::kActionNone;
    a->loco = AntUnit::LocoPlayer{};

    impl_->now_ms_ = impl_->anim_clock_ms_;
    impl_->set_position(*a, pos.x * TILE_PIXELS + TILE_PIXELS / 2, pos.y * TILE_PIXELS + TILE_PIXELS / 2);
    a->was_in_water = a->in_water;

    impl_->set_action(*a, AntUnit::kActionIdle, static_cast<uint8_t>(a->facing), -1, -1, false);
    impl_->set_idle_label(*a);
    impl_->occ_note(*a);
    impl_->claim_note(*a);
    impl_->event_refresh(*a);
    impl_->world_state_dirty_ = true;
    return true;
}

bool SimulationEngine::set_unit_hp_for_scenario(uint32_t ant_id, int32_t hp) {
    AntUnit* a = impl_->find_unit(ant_id);
    if (!a || !a->is_alive()) return false;
    const int32_t max_hp = static_cast<int32_t>(std::max<uint16_t>(a->max_hp, uint16_t{1}));
    const int32_t clamped = std::clamp(hp, int32_t{1}, max_hp);
    a->hp = static_cast<uint16_t>(clamped);
    impl_->world_state_dirty_ = true;
    return true;
}

bool SimulationEngine::set_unit_holding_for_scenario(uint32_t ant_id, int32_t carried_points) {
    AntUnit* a = impl_->find_unit(ant_id);
    if (!a || !a->is_alive()) return false;
    if (carried_points > 0) {
        const uint16_t clamped = static_cast<uint16_t>(std::min<int32_t>(carried_points, 0xFFFF));
        impl_->set_holding(*a, clamped, TileCoord{-1, -1});
    } else {
        impl_->set_holding(*a, 0, TileCoord{-1, -1});
        a->clear_inventory();
    }
    if (a->loco_action == AntUnit::kActionIdle || a->loco_action == AntUnit::kActionNone) {
        a->loco_action = AntUnit::kActionNone;
        a->loco = AntUnit::LocoPlayer{};
        impl_->now_ms_ = impl_->anim_clock_ms_;
        impl_->set_action(*a, AntUnit::kActionIdle, static_cast<uint8_t>(a->facing), -1, -1, false);
        impl_->set_idle_label(*a);
        impl_->occ_note(*a);
        impl_->event_refresh(*a);
    }
    impl_->world_state_dirty_ = true;
    return true;
}

bool SimulationEngine::drop_lunchbox_for_scenario(TileCoord pos, int32_t points) {
    if (!impl_->grid_.in_bounds(pos) || pos.y == 0 || points <= 0) return false;
    const auto& ro = impl_->grid_.get_cell(pos);
    if (ro.base_owner_team != 255 && (ro.is_base_hole || ro.is_thief_only || ro.is_obstacle_overlay)) {
        return false;
    }
    if (ro.terrain_type == TERRAIN_WATER && !ro.has_completed_bridge()) {
        return false;
    }
    clear_cell_interactive_silent(pos);
    impl_->grid_.drop_lunchbox(static_cast<uint32_t>(pos.x),
                               static_cast<uint32_t>(pos.y),
                               static_cast<uint32_t>(points));
    impl_->world_state_dirty_ = true;
    return true;
}

bool SimulationEngine::issue_scenario_move(uint32_t ant_id, TileCoord target) {
    AntUnit* a = impl_->find_unit(ant_id);
    if (!a || !a->is_alive() || !impl_->grid_.in_bounds(target)) return false;
    if (!impl_->can_take_user_order(*a)) return false;
    impl_->now_ms_ = impl_->anim_clock_ms_;
    const bool accepted = impl_->go_to(*a, target, true, false);
    impl_->occ_note(*a);
    impl_->claim_note(*a);
    impl_->event_refresh(*a);
    impl_->world_state_dirty_ = true;
    return accepted;
}

void SimulationEngine::clear_cell_interactive_silent(TileCoord pos) {
    if (!impl_->grid_.in_bounds(pos)) return;
    const auto& ro = impl_->grid_.get_cell(pos);
    // Never strip active anthill mound cells.
    if (ro.base_owner_team != 255 && (ro.is_base_hole || ro.is_thief_only || ro.is_obstacle_overlay)) {
        return;
    }
    if (ro.has_lunchbox()) {
        const int32_t obj = impl_->grid_.food_object_at_cell(pos);
        if (obj >= 0) {
            bool stage_changed = false;
            impl_->grid_.take_food(obj, 0xFFFFu, stage_changed);
        }
    }
    auto& cell = impl_->grid_.get_cell_mut(static_cast<uint32_t>(pos.x), static_cast<uint32_t>(pos.y));
    cell.interactive_id = TILE_EMPTY;
    cell.interactive_owner = 255;
    cell.timer_ticks = 0;
    cell.is_powerup = false;
    cell.powerup_type = 0;
    cell.is_food = false;
    cell.is_obstacle_overlay = false;
    cell.anchor_x = -1;
    cell.anchor_y = -1;
    if (pos.y > 0) cell.static_solid = false;
    impl_->world_state_dirty_ = true;
}

void SimulationEngine::mark_world_state_dirty() {
    impl_->world_state_dirty_ = true;
}

} // namespace ants::sim
