// The selection and the mouse of the match screen (hud.hpp): selecting ants and bases, the rubber band, the mouse buttons, the pointer's motion and the step of the edge scroll.
#include "ants_app/hud.hpp"
#include "ants_app/renderer.hpp"

#include <algorithm>
#include <cmath>
#include <utility>
#include <vector>

namespace ants::app {

// =========================================================================
// Selection Controls
// =========================================================================

void HUD::select_ant(uint32_t ant_id, bool is_multi) {
    selected_ant_id_ = ant_id;
    selected_ant_ids_.clear();
    placement_ = HillPlacement::None;
    selected_base_team_id_ = -1;
    is_multi_select_mode_ = is_multi;
    if (ant_id != 0) {
        selected_ant_ids_.push_back(ant_id);
    }
    selection_status_pending_ = true;
    sync_hud_3d_layout();
}

void HUD::select_base(int32_t team_id) noexcept {
    placement_ = HillPlacement::None;
    selected_base_team_id_ = team_id;
    selected_ant_id_ = 0;
    selected_ant_ids_.clear();
    is_multi_select_mode_ = false;
    selection_status_pending_ = true;
    sync_hud_3d_layout();
}

void HUD::clear_selection() noexcept {
    selected_ant_id_ = 0;
    selected_ant_ids_.clear();
    placement_ = HillPlacement::None;
    selected_base_team_id_ = -1;
    is_multi_select_mode_ = false;
    selection_status_pending_ = true;      // every deselect clears the status text (FUN_01028c44)
    sync_hud_3d_layout();
}

bool HUD::is_ant_selected(uint32_t id) const noexcept {
    if (id == 0) return false;
    return std::find(selected_ant_ids_.begin(), selected_ant_ids_.end(), id) != selected_ant_ids_.end();
}

bool HUD::is_shift_held() const noexcept {
    return shift_held_ || ((static_cast<uint16_t>(SDL_GetModState()) & KMOD_SHIFT) != 0);
}


void HUD::select_all_friendly(const sim::WorldState& world) {
    // Ctrl+A (0x1026237): FUN_01028c44(0), then every ant of the player's own table is added (no state filter); panel 3 for one, 4 for several,
    // and the ready voice of the first one
    placement_ = HillPlacement::None;
    selected_base_team_id_ = -1;
    selected_ant_ids_.clear();
    for (const auto& ant : world.ants) {
        if (ant.player_id == local_player_id_) selected_ant_ids_.push_back(ant.id);
    }
    unlatch_pedestals();
    is_multi_select_mode_ = (selected_ant_ids_.size() > 1);
    if (!selected_ant_ids_.empty()) {
        selected_ant_id_ = selected_ant_ids_.front();
        for (const auto& ant : world.ants) {
            if (ant.id == selected_ant_id_) {
                voice_ready(ant.type);
                break;
            }
        }
    } else {
        selected_ant_id_ = 0;
    }
    selection_status_pending_ = true;
    sync_hud_3d_world(world);
}

void HUD::select_ants_in_rect(int32_t x1, int32_t y1, int32_t x2, int32_t y2, const sim::WorldState& world, bool additive) {
    // FUN_01027530 (drag select): the local team's ants, no state filter, whose hit box (FUN_01026a39) overlaps the rectangle with a positive
    // area (IntersectRect + non-empty test). The rectangle is [left, right) x [top, bottom) in map pixels.
    const int32_t rl = std::min(x1, x2);
    const int32_t rr = std::max(x1, x2);
    const int32_t rt = std::min(y1, y2);
    const int32_t rb = std::max(y1, y2);
    std::vector<uint32_t> picked;
    for (const auto& ant : world.ants) {
        if (ant.player_id != local_player_id_) continue;
        const bool combat = (ant.raw_type == sim::AntType::Combat);       // the own type field, as the hit box reads it (0x1026a3d)
        const int32_t al = ant.px - (combat ? 24 : 20);
        const int32_t ar = ant.px + (combat ? 24 : 20);
        const int32_t at = ant.py - (combat ? 38 : 32);
        const int32_t ab = ant.py + 16;
        if (std::max(rl, al) < std::min(rr, ar) && std::max(rt, at) < std::min(rb, ab)) picked.push_back(ant.id);
    }

    // Shift adds only to a selection of own ants (panels 3 and 4): nothing is cleared, nothing is said, an empty pick changes nothing
    const PanelMode panel = panel_mode(world);
    if (additive && (panel == PanelMode::OneAnt || panel == PanelMode::Ants)) {
        if (picked.empty()) return;
        for (uint32_t id : picked) {
            if (std::find(selected_ant_ids_.begin(), selected_ant_ids_.end(), id) == selected_ant_ids_.end()) selected_ant_ids_.push_back(id);
        }
        placement_ = HillPlacement::None;
        selected_base_team_id_ = -1;
        selected_ant_id_ = selected_ant_ids_.front();
        is_multi_select_mode_ = true;                      // panel 4 whatever the count: 0x1027731 calls FUN_01027f07 with mode 4 for any non-empty pick, and the
                                                           // group is then a group even when it holds the one bomber that was selected already
        selection_status_pending_ = true;                  // a shift-add rebuilds the panel and posts its text (FUN_01027f07 with its last argument 0, 0x1027950)
        unlatch_pedestals();
        sync_hud_3d_world(world);
        return;
    }

    // Otherwise the old selection is cleared first, even when nothing is picked (dragging over empty ground deselects)
    selected_ant_ids_ = std::move(picked);
    placement_ = HillPlacement::None;
    selected_base_team_id_ = -1;
    selected_ant_id_ = selected_ant_ids_.empty() ? 0 : selected_ant_ids_.front();
    is_multi_select_mode_ = selected_ant_ids_.size() > 1;
    selection_status_pending_ = true;
    unlatch_pedestals();
    sync_hud_3d_world(world);
    if (selected_ant_id_ != 0) {
        for (const auto& ant : world.ants) {
            if (ant.id == selected_ant_id_) {
                voice_ready(ant.type);                     // the first ant answers (FUN_0101b5f9)
                break;
            }
        }
    }
}

// =========================================================================
// Input Dispatcher
// =========================================================================

bool HUD::handle_mouse_down(int32_t x, int32_t y, uint8_t button,
                            sim::SimulationEngine& sim, ViewportCamera& camera, uint16_t mod) {
    if (button != SDL_BUTTON_LEFT && button != SDL_BUTTON_RIGHT) return false;
    mouse_x_ = x;                                       // the event carries the pointer: the polled position of the original
    mouse_y_ = y;

    if (button == SDL_BUTTON_LEFT && special_paint_.active()) {
        special_paint_.reset();
        right_capture_ = 0;
        right_press_shift_ = false;
        swallow_release_ = true;
        return true;
    }

    auto edit_at_pointer = [&]() {
        if (!(mod & KMOD_CTRL) || special_queue_.empty() || !over_ground(x, y, camera, sim.grid())) return false;
        const auto view = layout_.view();
        const sim::TileCoord tile{camera.world_x_at(x - view.x) / TILE_SIZE,
                                  camera.world_y_at(y - view.y) / TILE_SIZE};
        auto submit = [this, &sim](const sim::Command& cmd) { return submit_command(sim, cmd); };
        if (button == SDL_BUTTON_RIGHT) {
            if (!special_queue_.erase_tile(local_player_id_, tile, sim, submit)) return false;
            right_capture_ = 0;
            right_press_shift_ = false;
            return true;
        }
        if (!special_queue_.promote_pending(local_player_id_, tile, sim, submit)) return false;
        swallow_release_ = true;
        return true;
    };

    // 0. Overlays and Modals intercept clicks first
    // (the windows and the dialogs have the original's own numbers, drawn moved by the layout's window / modal offset: the pointer is taken back to them)
    const LayoutPoint page = open_window_offset();
    const LayoutPoint modal = layout_.modal_offset();
    if (show_quick_help_) {
        if (button == SDL_BUTTON_LEFT) quick_help_return_.on_press(x - page.x, y - page.y);     // the Return button captures (qh_return3 carries no sound); nothing else reacts
        return true;
    }
    if (show_match_start_modal_ && !match_countdown_) {
        return true; // Consume all clicks while match start modal is open
    }
    if (alliance_dialog_ != AllianceDialog::None) {
        if (button == SDL_BUTTON_LEFT) {
            for (UIButton* b : {&alliance_button_a_, &alliance_button_b_}) {
                if (b->w > 0 && b->contains(x - modal.x, y - modal.y)) {
                    b->is_pressed = true;
                    play_sfx(sim::SoundID::ButtonClick);
                    return true;
                }
            }
        }
        return true;                                           // a dialog gets every click
    }
    if (show_quit_dialog_) {
        if (button == SDL_BUTTON_LEFT) {
            if (yes_button_.contains(x - modal.x, y - modal.y)) {
                yes_button_.is_pressed = true;
                play_sfx(sim::SoundID::ButtonClick);   // yes3 / no3 carry sound 0
                return true;
            }
            if (no_button_.contains(x - modal.x, y - modal.y)) {
                no_button_.is_pressed = true;
                play_sfx(sim::SoundID::ButtonClick);
                return true;
            }
        }
        return true; // Consume all clicks while dialog is open
    }
    if (show_match_start_modal_) return handle_countdown_mouse_down(x, y, button, sim, camera);          // (protocol 21: the countdown card, hud_match_start.cpp)

    // ProcessInput (0x102737e) ignores mouse events while the input is locked (after Stop, FUN_01028bdd) and while the cursor is a scroll
    // arrow (mode 6); the strip test does not run while a button is captured
    if (input_lock_ticks_ > 0) return true;

    if (radar_map_w_ == 0 && radar_map_h_ == 0 && sim.grid().width() > 0 && sim.grid().height() > 0) {
        radar_map_w_ = sim.grid().width();
        radar_map_h_ = sim.grid().height();
    }

    if (modern_3d_hud_) {
        const auto& world = world_of(sim);
        sync_hud_3d_world(world);
    }
    if (!view_only_ && selected_base_team_id_ == local_player_id_) {
        if (button == SDL_BUTTON_RIGHT && placement_ != HillPlacement::None) {
            placement_ = HillPlacement::None;
            right_capture_ = 0;
            return true;
        }
        if (button == SDL_BUTTON_LEFT) {
            for (auto mode : {HillPlacement::Rally, HillPlacement::Queue}) {
                if (!placement_button(mode).contains(x, y)) continue;
                placement_ = placement_ == mode ? HillPlacement::None : mode;
                play_sfx(sim::SoundID::ButtonClick);
                swallow_release_ = true;
                return true;
            }
            if (placement_ != HillPlacement::None && (over_minimap(x, y) || over_ground(x, y, camera, sim.grid()))) {
                pointer_right_click(sim, camera, over_minimap(x, y) ? 2 : 1, x, y, x, y, placement_ == HillPlacement::Queue);
                placement_ = HillPlacement::None;
                swallow_release_ = true;
                return true;
            }
        }
    }

    if (modern_3d_hud_) {
        const auto& world = world_of(sim);
        hud_3d::ReplayDockCommand dock_cmd{};
        if (hud_3d_.handle_replay_mouse_down(x, y, button, dock_cmd)) {
            hud_3d_pointer_captured_ = true;
            if (dock_cmd.kind == hud_3d::ReplayDockCommandKind::None && button == SDL_BUTTON_LEFT &&
                hud_3d_.replay_dock().is_captured() && !hud_3d_.replay_dock().is_scrubbing()) {
                play_sfx(sim::SoundID::ButtonClick);
            }
            if (dock_cmd.kind != hud_3d::ReplayDockCommandKind::None && on_replay_dock_command_) {
                on_replay_dock_command_(dock_cmd);
            }
            return true;
        }
        const uint32_t eggs = (local_player_id_ < world.player_eggs.size()) ? world.player_eggs[local_player_id_] : 0u;
        const auto act = hud_3d_.handle_mouse_down(x, y, button, chat_writable(), is_on_team_, eggs, clock_ms(), pointer_is_touch_);
        if (act == hud_3d::Action::OpenChatInput) {
            chat_focus_ms_ = clock_ms();
            sync_hud_3d_layout();
            hud_3d_pointer_captured_ = true;
            return true;
        }
        if (act == hud_3d::Action::StartRadarDrag) {
            hud_3d_pointer_captured_ = true;
            if (!minimap_pan_locked_) {
                is_radar_dragging_ = true;
                pan_camera_to_minimap(camera, sim.grid().width(), sim.grid().height(), x, y);
            }
            return true;
        }
        if (act == hud_3d::Action::RightClickRadar) {
            right_press_x_ = x;
            right_press_y_ = y;
            right_capture_ = 2;
            right_press_shift_ = is_shift_held() || (mod & KMOD_SHIFT) != 0;
            return true;
        }
        if (act == hud_3d::Action::StartChatDrag) {
            start_chat_drag(x, y);
            hud_3d_pointer_captured_ = true;
            return true;
        }
        if (act != hud_3d::Action::None) {
            hud_3d_pointer_captured_ = true;
            if (hud_3d_.is_any_button_pressed()) play_sfx(sim::SoundID::ButtonClick);
            return true;
        }
        if (!edge_scroll_disabled_ && !is_input_captured() &&
            edge_step(camera, x, y, 0, static_cast<int32_t>(sim.grid().width()), static_cast<int32_t>(sim.grid().height())).dir >= 0) {
            return true;
        }
        if (button == SDL_BUTTON_RIGHT) {
            right_press_x_ = x;
            right_press_y_ = y;
            right_capture_ = over_map(x, y) ? 1 : 0;
            right_press_shift_ = is_shift_held() || (mod & KMOD_SHIFT) != 0;
            special_paint_.reset();
            if (right_capture_ == 1 && !view_only_ && edit_at_pointer()) return true;
            if (right_capture_ == 1 && !view_only_ && over_ground(x, y, camera, sim.grid())) {
                sim::AntType common = sim::AntType::Worker;
                if (homogeneous_type(world, common, false) && sim::supports_group_special_paint(common)) {
                    const LayoutRect view = layout_.view();
                    const sim::TileCoord anchor{
                        camera.world_x_at(x - view.x) / TILE_SIZE,
                        camera.world_y_at(y - view.y) / TILE_SIZE
                    };
                    special_paint_.begin_candidate(common, anchor, x, y, right_press_shift_);
                    sim_query_ = &sim;
                }
            }
            return right_capture_ != 0;
        }
        if (over_map(x, y)) {
            if (view_only_) {
                view_only_pressed_ = true;
                view_only_press_x_ = x;
                view_only_press_y_ = y;
                return false;
            }
            if (edit_at_pointer()) return true;
            is_dragging_ = true;
            drag_start_x_ = x;
            drag_start_y_ = y;
            drag_curr_x_ = x;
            drag_curr_y_ = y;
            return true;
        }
        return false;
    }

    if (!edge_scroll_disabled_ && !is_input_captured() &&
        edge_step(camera, x, y, 0, static_cast<int32_t>(sim.grid().width()), static_cast<int32_t>(sim.grid().height())).dir >= 0) {
        return true;
    }

    // The chat log window's own mouse handler (FUN_01012015, the left button): a press inside its view starts the drag
    if (button == SDL_BUTTON_LEFT && in_chat_view(x, y)) {
        start_chat_drag(x, y);
        return true;
    }

    if (button == SDL_BUTTON_RIGHT) {
        // The press saves its point and captures the view under it (FUN_01028751); the order is given at the release (FUN_01027b51)
        right_press_x_ = x;
        right_press_y_ = y;
        right_capture_ = over_minimap(x, y) ? 2 : (over_map(x, y) ? 1 : 0);
        right_press_shift_ = is_shift_held() || (mod & KMOD_SHIFT) != 0;
        special_paint_.reset();
        if (right_capture_ == 1 && !view_only_ && edit_at_pointer()) return true;
        if (right_capture_ == 1 && !view_only_ && over_ground(x, y, camera, sim.grid())) {
            sim::AntType common = sim::AntType::Worker;
            if (homogeneous_type(world_of(sim), common, false) && sim::supports_group_special_paint(common)) {
                const LayoutRect view = layout_.view();
                const sim::TileCoord anchor{
                    camera.world_x_at(x - view.x) / TILE_SIZE,
                    camera.world_y_at(y - view.y) / TILE_SIZE
                };
                special_paint_.begin_candidate(common, anchor, x, y, right_press_shift_);
                sim_query_ = &sim;
            }
        }
        return right_capture_ != 0;
    }

    // The buttons of the top bar and the chat (the button class FUN_01011206): a press inside captures the button (pressed art, the click sound of its
    // animation); the callback runs at the release while the pointer is still on it (handle_mouse_up)
    if (help_button_.contains(x, y)) {
        help_button_.is_pressed = true;
        play_sfx(sim::SoundID::ButtonClick);   // the pressed top-bar animations carry sound 0
        return true;
    }
    if (options_button_.contains(x, y)) {
        options_button_.is_pressed = true;
        play_sfx(sim::SoundID::ButtonClick);
        return true;
    }
    if (quit_button_.contains(x, y)) {
        quit_button_.is_pressed = true;
        play_sfx(sim::SoundID::ButtonClick);
        return true;
    }
    if (fullscreen_button_.contains(x, y)) {                // (the button right of Quit: the same class of button, the same sound)
        fullscreen_button_.is_pressed = true;
        play_sfx(sim::SoundID::ButtonClick);
        return true;
    }

    // The command pedestals fire on the press outside the map rectangle (FUN_010274be)
    if (pedestal_press(sim, x, y)) return true;

    // [All] button (532, 443, 44x24): hidden while chat is off
    if (chat_writable() && send_to_button_.contains(x, y)) {
        send_to_button_.is_pressed = true;
        play_sfx(sim::SoundID::ButtonClick);
        return true;
    }

    // [Team] button (579, 443, 46x24): exists while the local player has an ally
    if (chat_writable() && is_on_team_ && team_button_.contains(x, y)) {
        team_button_.is_pressed = true;
        play_sfx(sim::SoundID::ButtonClick);
        return true;
    }

    // The press captures the view under it (FUN_01028751): the minimap (the view follows in the input ticks while the button is held),
    // then the map (a rubber band that is decided at the release)
    if (over_minimap(x, y)) {
        if (!minimap_pan_locked_) is_radar_dragging_ = true;
        return true;
    }
    if (over_map(x, y)) {
        if (view_only_) {
            view_only_pressed_ = true;
            view_only_press_x_ = x;
            view_only_press_y_ = y;
            return false;                                   // (a replay: no rubber band, preserves touch pan)
        }
        if (edit_at_pointer()) return true;
        is_dragging_ = true;
        drag_start_x_ = x;
        drag_start_y_ = y;
        drag_curr_x_ = x;
        drag_curr_y_ = y;
        return true;
    }
    return false;
}

bool HUD::handle_mouse_up(int32_t x, int32_t y, uint8_t button,
                          sim::SimulationEngine& sim, ViewportCamera& camera, uint16_t mod) {
    mouse_x_ = x;
    mouse_y_ = y;
    const bool captured_before = is_input_captured();      // [5534] != 0 while the event is processed
    if (button == SDL_BUTTON_LEFT) end_chat_drag();        // FUN_01012015: the release of the left button ends a drag of the chat log
    // The button class (FUN_01011206 / FUN_01011281): the callback runs at the release when the button is still captured, that is when the
    // pointer has not left it (leaving cancels the capture for good)
    const bool left_release = (button == SDL_BUTTON_LEFT);
    const bool fire_help = left_release && help_button_.is_pressed && help_button_.contains(x, y);
    const bool fire_options = left_release && options_button_.is_pressed && options_button_.contains(x, y);
    const bool fire_quit = left_release && quit_button_.is_pressed && quit_button_.contains(x, y);
    const bool fire_fullscreen = left_release && fullscreen_button_.is_pressed && fullscreen_button_.contains(x, y);
    const bool fire_all = left_release && chat_writable() && send_to_button_.is_pressed && send_to_button_.contains(x, y);
    const bool fire_team = left_release && chat_writable() && is_on_team_ && team_button_.is_pressed && team_button_.contains(x, y);
    help_button_.is_pressed = false;
    options_button_.is_pressed = false;
    quit_button_.is_pressed = false;
    fullscreen_button_.is_pressed = false;
    move_pedestal_button_.is_pressed = false;
    ability_pedestal_button_.is_pressed = false;
    stop_button_.is_pressed = false;
    send_to_button_.is_pressed = false;
    team_button_.is_pressed = false;
    hatch_button_.is_pressed = false;
    team_up_button_.is_pressed = false;
    is_radar_dragging_ = false;
    look_dragging_ = false;
    const LayoutPoint page = open_window_offset();                        // (the windows and the dialogs: see handle_mouse_down)
    const LayoutPoint modal = layout_.modal_offset();
    if (show_quick_help_) {
        if (button == SDL_BUTTON_LEFT && quick_help_return_.on_release(x - page.x, y - page.y)) close_quick_help();        // the callback runs at the release, on the button
        return true;
    }

    if (show_match_start_modal_ && !match_countdown_) {
        return true;
    }

    if (alliance_dialog_ != AllianceDialog::None) {
        for (UIButton* b : {&alliance_button_a_, &alliance_button_b_}) {
            if (!b->is_pressed) continue;
            b->is_pressed = false;
            if (b->contains(x - modal.x, y - modal.y)) answer_alliance_dialog(sim, b == &alliance_button_a_);      // the action runs at the release, on the button
            return true;
        }
        return true;
    }

    if (show_quit_dialog_) {
        if (yes_button_.is_pressed) {
            yes_button_.is_pressed = false;
            if (yes_button_.contains(x - modal.x, y - modal.y)) {
                close_quit_dialog();
                if (on_quit_) on_quit_();
            }
            return true;
        }
        if (no_button_.is_pressed) {
            no_button_.is_pressed = false;
            if (no_button_.contains(x - modal.x, y - modal.y)) {
                close_quit_dialog();
            }
            return true;
        }
        return true;
    }

    if (show_match_start_modal_) return handle_countdown_mouse_up(x, y, left_release, fire_options, fire_quit, fire_all, fire_team);          // (protocol 21: the countdown card)
    if (swallow_release_ && left_release) {                               // the card closed while this button was held on the map: it was no click of the match
        swallow_release_ = false;
        return true;
    }

    // ProcessInput ignores the button events of an input lock and of a scroll arrow (the strip test is off while a button is captured)
    const bool right = (button == SDL_BUTTON_RIGHT);
    if (input_lock_ticks_ > 0) {
        is_dragging_ = false;
        right_capture_ = 0;
        right_press_shift_ = false;
        special_paint_.reset();
        hud_3d_pointer_captured_ = false;
        hud_3d_.cancel_press();
        return true;
    }

    if (modern_3d_hud_) {
        const bool was_3d = hud_3d_pointer_captured_ || hud_3d_.is_any_button_pressed();
        hud_3d_pointer_captured_ = false;
        if (left_release && was_3d) {
            const auto& world = world_of(sim);
            sync_hud_3d_world(world);
            hud_3d::ReplayDockCommand dock_cmd{};
            if (hud_3d_.handle_replay_mouse_up(x, y, button, dock_cmd)) {
                if (dock_cmd.kind != hud_3d::ReplayDockCommandKind::None && on_replay_dock_command_) {
                    on_replay_dock_command_(dock_cmd);
                }
                is_dragging_ = false;
                return true;
            }
            const uint32_t eggs = (local_player_id_ < world.player_eggs.size()) ? world.player_eggs[local_player_id_] : 0u;
            const auto act = hud_3d_.handle_mouse_up(x, y, button, chat_writable(), is_on_team_, eggs, pointer_is_touch_);
            switch (act) {
                case hud_3d::Action::OpenOptions:
                    if (on_menu_request_) on_menu_request_();
                    break;
                case hud_3d::Action::SendChatAll:
                    if (!chat_input_.empty()) {
                        send_chat(false);
                        hud_3d_.close_chat_input(clock_ms());
                        sync_hud_3d_layout();
                    }
                    break;
                case hud_3d::Action::SendChatTeam:
                    if (!chat_input_.empty()) {
                        send_chat(true);
                        hud_3d_.close_chat_input(clock_ms());
                        sync_hud_3d_layout();
                    }
                    break;
                case hud_3d::Action::Hatch: {
                    play_sfx(sim::SoundID::NavButtonClick);
                    sim::Command hatch;
                    hatch.type = sim::CommandType::Hatch;
                    hatch.issuer = local_player_id_;
                    submit_command(sim, hatch);
                    break;
                }
                default:
                    break;
            }
            is_dragging_ = false;
            return true;
        }
        if (right && was_3d && right_capture_ == 0) {
            return true;
        }
        if (!is_dragging_ && right_capture_ == 0 && hud_3d_.shields_point(x, y)) {
            hud_3d_.cancel_press();
            return true;
        }
    }
    const bool no_edge = edge_scroll_disabled_ || captured_before || (right && right_capture_ != 0);
    const bool in_strip = !no_edge &&
        edge_step(camera, x, y, 0, static_cast<int32_t>(sim.grid().width()), static_cast<int32_t>(sim.grid().height())).dir >= 0;

    if (button == SDL_BUTTON_LEFT) {
        if (!in_strip) {
            if (fire_help) open_quick_help();
            else if (fire_options) { if (on_menu_request_) on_menu_request_(); }          // (the settings menu: the original's options window is gone)
            else if (fire_quit) open_quit_dialog();
            else if (fire_fullscreen) {
                ++fullscreen_clicks_;
                if (on_fullscreen_) on_fullscreen_();
            }
            else if (fire_all) send_chat(false);
            else if (fire_team) send_chat(true);
        }
        const bool was_dragging = is_dragging_;
        if (was_dragging) {                       // the band's last update is the release position (the original polls it every 50 ms)
            drag_curr_x_ = x;
            drag_curr_y_ = y;
        }
        if (view_only_) {
            const bool was_view_click = view_only_pressed_ &&
                                        std::abs(x - view_only_press_x_) <= 4 &&
                                        std::abs(y - view_only_press_y_) <= 4;
            view_only_pressed_ = false;
            if (!in_strip && was_view_click) pointer_release(sim, camera, x, y, false);
            is_dragging_ = false;
            return was_view_click || over_map(x, y);
        }
        view_only_pressed_ = false;
        if (!in_strip) pointer_release(sim, camera, x, y, is_shift_held() || (mod & KMOD_SHIFT) != 0);
        is_dragging_ = false;
        return was_dragging || over_map(x, y);
    }
    if (right) {
        const int capture = right_capture_;
        const bool paint_shift = right_press_shift_ || is_shift_held() || (mod & KMOD_SHIFT) != 0;
        if (capture == 1 && special_paint_.armed() && !view_only_ && over_ground(x, y, camera, sim.grid())) {
            const LayoutRect view = layout_.view();
            const sim::TileCoord release_tile{
                camera.world_x_at(x - view.x) / TILE_SIZE,
                camera.world_y_at(y - view.y) / TILE_SIZE
            };
            special_paint_.update_motion(x, y, release_tile, paint_shift);
        }
        const bool was_painting = special_paint_.active();
        const std::vector<sim::TileCoord> painted_tiles = was_painting ? special_paint_.preview_tiles() : std::vector<sim::TileCoord>{};
        special_paint_.reset();
        right_press_shift_ = false;
        if (!in_strip) {
            if (capture == 1 && was_painting && !view_only_) {
                commit_group_special_tiles(sim, painted_tiles, paint_shift);
            } else if (capture == 1 && paint_shift && !view_only_ &&
                       over_ground(right_press_x_, right_press_y_, camera, sim.grid())) {
                sim::AntType common = sim::AntType::Worker;
                if (homogeneous_type(world_of(sim), common, false) && sim::supports_group_special_paint(common)) {
                    const LayoutRect view = layout_.view();
                    const sim::TileCoord press_tile{
                        camera.world_x_at(right_press_x_ - view.x) / TILE_SIZE,
                        camera.world_y_at(right_press_y_ - view.y) / TILE_SIZE
                    };
                    commit_group_special_tiles(sim, {press_tile}, true);
                } else {
                    pointer_right_click(sim, camera, capture, right_press_x_, right_press_y_, x, y, paint_shift);
                }
            } else {
                pointer_right_click(sim, camera, capture, right_press_x_, right_press_y_, x, y, paint_shift);
            }
        }
        right_capture_ = 0;
        return capture != 0;
    }
    return false;
}

bool HUD::handle_mouse_motion(int32_t x, int32_t y, sim::SimulationEngine& sim, ViewportCamera& camera) {
    mouse_x_ = x;
    mouse_y_ = y;
    for (UIButton* b : {&help_button_, &options_button_, &quit_button_, &fullscreen_button_, &send_to_button_, &team_button_}) {
        if (b->is_pressed && !b->contains(x, y)) b->is_pressed = false;      // FUN_01011281: leaving cancels the capture for good
    }
    send_to_button_.is_hovered = send_to_button_.contains(x, y);
    team_button_.is_hovered = is_on_team_ && team_button_.contains(x, y);
    help_button_.is_hovered = help_button_.contains(x, y);
    options_button_.is_hovered = options_button_.contains(x, y);
    quit_button_.is_hovered = quit_button_.contains(x, y);
    fullscreen_button_.is_hovered = fullscreen_button_.contains(x, y);

    const LayoutPoint page = open_window_offset();                        // (the windows and the dialogs: see handle_mouse_down)
    const LayoutPoint modal = layout_.modal_offset();
    if (show_quick_help_) {
        if (modern_3d_hud_) hud_3d_.clear_hover();
        quick_help_return_.on_move(x - page.x, y - page.y);
        return true;
    }

    // The dialogs' buttons are the button class too (FUN_01011281): leaving a pressed button cancels its capture for good, coming back only hovers
    if (alliance_dialog_ != AllianceDialog::None) {
        if (modern_3d_hud_) hud_3d_.clear_hover();
        const int32_t mx = x - modal.x;
        const int32_t my = y - modal.y;
        for (UIButton* b : {&alliance_button_a_, &alliance_button_b_}) {
            if (b->is_pressed && !b->contains(mx, my)) b->is_pressed = false;
        }
        alliance_button_a_.is_active = alliance_button_a_.w > 0 && alliance_button_a_.contains(mx, my);
        alliance_button_b_.is_active = alliance_button_b_.w > 0 && alliance_button_b_.contains(mx, my);
        return true;
    }

    if (show_quit_dialog_) {
        if (modern_3d_hud_) hud_3d_.clear_hover();
        const int32_t mx = x - modal.x;
        const int32_t my = y - modal.y;
        for (UIButton* b : {&yes_button_, &no_button_}) {
            if (b->is_pressed && !b->contains(mx, my)) b->is_pressed = false;
        }
        yes_button_.is_active = yes_button_.contains(mx, my);
        no_button_.is_active = no_button_.contains(mx, my);
        return true;
    }

    if (chat_dragging_) {                          // FUN_01012096
        if (modern_3d_hud_) hud_3d_.clear_hover();
        move_chat_drag(x, y);
        return true;
    }

    if (is_dragging_) {
        if (modern_3d_hud_) hud_3d_.clear_hover();
        drag_curr_x_ = x;
        drag_curr_y_ = y;
        return true;
    }

    if (right_capture_ == 1 && special_paint_.armed() && !view_only_) {
        if (over_ground(x, y, camera, sim.grid())) {
            const LayoutRect view = layout_.view();
            const sim::TileCoord tile{
                camera.world_x_at(x - view.x) / TILE_SIZE,
                camera.world_y_at(y - view.y) / TILE_SIZE
            };
            if (special_paint_.update_motion(x, y, tile, right_press_shift_ || is_shift_held())) {
                if (modern_3d_hud_) hud_3d_.clear_hover();
                return true;
            }
        }
    }

    if (look_dragging_) {                          // the countdown: the ground follows the pointer (a finger's drag on a phone is this too)
        if (modern_3d_hud_) hud_3d_.clear_hover();
        const int32_t dx = x - look_x_;
        const int32_t dy = y - look_y_;
        look_x_ = x;
        look_y_ = y;
        if ((dx != 0 || dy != 0) && sim.grid().width() > 0 && sim.grid().height() > 0) camera.scroll_screen(-dx, -dy, sim.grid().width(), sim.grid().height());
        return true;
    }

    if (is_radar_dragging_) {
        if (modern_3d_hud_) {
            hud_3d_.handle_mouse_motion(x, y);
            hud_3d_.clear_score_hover();
            pan_camera_to_minimap(camera, sim.grid().width(), sim.grid().height(), x, y);
        }
        return true;
    }

    if (modern_3d_hud_) {
        hud_3d::ReplayDockCommand dock_cmd{};
        const bool over_dock = hud_3d_.handle_replay_mouse_motion(x, y, dock_cmd);
        if (dock_cmd.kind != hud_3d::ReplayDockCommandKind::None && on_replay_dock_command_) {
            on_replay_dock_command_(dock_cmd);
        }
        const bool over_panel = hud_3d_.handle_mouse_motion(x, y);
        if (show_match_start_modal_ || menu_latched_) {
            hud_3d_.clear_score_hover();
        }
        if (hud_3d_pointer_captured_ || over_dock || over_panel) return true;
    }

    return false;
}

void HUD::cancel_press() noexcept {
    release_capture();
    view_only_pressed_ = false;
    for (UIButton* b : {&help_button_, &options_button_, &quit_button_, &fullscreen_button_, &send_to_button_, &team_button_, &move_pedestal_button_, &ability_pedestal_button_, &stop_button_, &hatch_button_, &team_up_button_}) {
        b->is_pressed = false;
    }
}

bool HUD::is_input_captured() const noexcept {
    // [5534] != 0: the map, the minimap (left or right button) or a button holds the mouse; the pedestals do not capture
    return is_dragging_ || is_radar_dragging_ || look_dragging_ || right_capture_ != 0 || help_button_.is_pressed || options_button_.is_pressed ||
           quit_button_.is_pressed || fullscreen_button_.is_pressed || send_to_button_.is_pressed || team_button_.is_pressed ||
           (modern_3d_hud_ && (hud_3d_pointer_captured_ || hud_3d_.is_any_button_pressed()));
}

void HUD::sync_hud_3d_layout() noexcept {
    if (!modern_3d_hud_) return;
    hud_3d_.sync_layout_only(layout_, static_cast<int32_t>(radar_map_w_), static_cast<int32_t>(radar_map_h_),
                             local_player_id_, chat_writable(), has_visible_chat_entries(),
                             selected_ant_id_ != 0 || !selected_ant_ids_.empty(), selected_base_team_id_,
                             roster_mask_, view_only_);
    const auto& l = hud_3d_.layout();
    auto copy_rect = [](UIButton& b, const LayoutRect& r) { b.x = r.x; b.y = r.y; b.w = r.w; b.h = r.h; };
    copy_rect(help_button_, LayoutRect{});
    copy_rect(options_button_, l.btn_options);
    copy_rect(quit_button_, LayoutRect{});
    copy_rect(send_to_button_, l.btn_chat_all);
    copy_rect(team_button_, l.btn_chat_team);
    copy_rect(hatch_button_, hud_3d_.hatch_visible() ? l.btn_hatch : LayoutRect{});
    copy_rect(fullscreen_button_, LayoutRect{});
    copy_rect(move_pedestal_button_, LayoutRect{});
    copy_rect(ability_pedestal_button_, LayoutRect{});
    copy_rect(stop_button_, LayoutRect{});
    copy_rect(team_up_button_, LayoutRect{});
}

void HUD::sync_hud_3d_world(const sim::WorldState& world) noexcept {
    if (!modern_3d_hud_) return;
    if (radar_map_w_ == 0 && radar_map_h_ == 0 && world.width > 0 && world.height > 0) {
        radar_map_w_ = world.width;
        radar_map_h_ = world.height;
    }
    hud_3d_.sync_world(layout_, world, local_player_id_,
                       selected_ant_id_, selected_ant_ids_, selected_base_team_id_,
                       chat_writable(), has_visible_chat_entries(),
                       static_cast<int32_t>(radar_map_w_), static_cast<int32_t>(radar_map_h_),
                       roster_mask_, view_only_);
    const auto& l = hud_3d_.layout();
    auto copy_rect = [](UIButton& b, const LayoutRect& r) { b.x = r.x; b.y = r.y; b.w = r.w; b.h = r.h; };
    copy_rect(help_button_, LayoutRect{});
    copy_rect(options_button_, l.btn_options);
    copy_rect(quit_button_, LayoutRect{});
    copy_rect(send_to_button_, l.btn_chat_all);
    copy_rect(team_button_, l.btn_chat_team);
    copy_rect(hatch_button_, hud_3d_.hatch_visible() ? l.btn_hatch : LayoutRect{});
    copy_rect(fullscreen_button_, LayoutRect{});
    copy_rect(move_pedestal_button_, LayoutRect{});
    copy_rect(ability_pedestal_button_, LayoutRect{});
    copy_rect(stop_button_, LayoutRect{});
    copy_rect(team_up_button_, LayoutRect{});
}

void HUD::pan_camera_to_minimap(ViewportCamera& camera, uint32_t map_w, uint32_t map_h, int32_t x, int32_t y) noexcept {
    if (map_w == 0 || map_h == 0) return;
    const LayoutRect mini = minimap_rect_for_map(static_cast<int32_t>(map_w), static_cast<int32_t>(map_h));
    if (camera.overscroll_px > 0 && mini.w > 0 && mini.h > 0) {
        const double u = std::clamp(static_cast<double>(x - mini.x) / static_cast<double>(mini.w), 0.0, 1.0);
        const double v = std::clamp(static_cast<double>(y - mini.y) / static_cast<double>(mini.h), 0.0, 1.0);
        const double target_wx = u * static_cast<double>(map_w * TILE_SIZE);
        const double target_wy = v * static_cast<double>(map_h * TILE_SIZE);
        const double ox = target_wx - zoom::visible_exact(camera.viewport_w, camera.zoom) * 0.5;
        const double oy = target_wy - zoom::visible_exact(camera.viewport_h, camera.zoom) * 0.5;
        camera.set_origin(ox, oy, map_w, map_h);
        return;
    }
    const EdgeScroll step = minimap_scroll_step_px(
        x, y, camera.origin_screen_x(), camera.origin_screen_y(),
        zoom::map_screen(static_cast<int64_t>(map_w) * 32, camera.zoom),
        zoom::map_screen(static_cast<int64_t>(map_h) * 32, camera.zoom),
        layout_, mini);
    if (step.dx != 0 || step.dy != 0) {
        camera.scroll_screen(step.dx, step.dy, map_w, map_h);
    }
}

// The step of the edge scroll for the camera's zoom (edge_scroll.hpp): the origin and the map in SCREEN pixels at the zoom, the step in screen pixels. At the zoom 1 these are the
// camera's world origin and the map's own size: the function that was always called.
EdgeScroll HUD::edge_step(const ViewportCamera& camera, int32_t x, int32_t y, int32_t rate, int32_t map_tiles_w, int32_t map_tiles_h,
                          int32_t inner_width) const noexcept {
    const int32_t margin_px = (camera.overscroll_px > 0)
        ? static_cast<int32_t>(std::lround(static_cast<double>(camera.overscroll_px) * static_cast<double>(camera.zoom)))
        : 0;
    if (camera.zoom == zoom::kNormal && camera.overscroll_px == 0) {
        return edge_scroll_step(x, y, rate, camera.world_x, camera.world_y, map_tiles_w, map_tiles_h, layout_, margin_px, inner_width);
    }
    return edge_scroll_step_px(x, y, rate, camera.origin_screen_x(), camera.origin_screen_y(),
                               zoom::map_screen(static_cast<int64_t>(map_tiles_w) * 32, camera.zoom),
                               zoom::map_screen(static_cast<int64_t>(map_tiles_h) * 32, camera.zoom), layout_, margin_px, inner_width);
}

} // namespace ants::app
