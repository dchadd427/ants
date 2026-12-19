// The keys and the options of the match screen (hud.hpp): the input tick of the view, the key presses, the typed text, the send of the chat line, the options' callbacks and the quick chats.
#include "ants_app/chat_rate_limiter.hpp"
#include "ants_app/hud.hpp"
#include "ants_app/renderer.hpp"

#include <algorithm>
#include <cmath>
#include <string>
#include <unordered_map>
#include <vector>

namespace ants::app {

namespace {

struct HudChatGuard {
    ChatRateLimiter limiter{ChatRateProfile::RoomOrMatch};
    size_t last_entries{0};
    uint32_t last_clock{0};
};

ChatRateLimiter& hud_chat_limiter_for(const HUD* hud, size_t entries_count, uint32_t now_ms) {
    static std::unordered_map<const HUD*, HudChatGuard> guards;
    if (guards.size() > 64u) guards.clear();
    HudChatGuard& guard = guards[hud];
    if (entries_count < guard.last_entries || now_ms < guard.last_clock) {
        guard.limiter.reset();
    }
    guard.last_entries = entries_count;
    guard.last_clock = now_ms;
    return guard.limiter;
}

}  // namespace

// The INPUT task (0x100ae26, every 50 ms) as far as the view is concerned: FUN_01026aa3 for the edge strips, or, while the left button
// is held on the minimap, FUN_01009850. The step is in screen pixels (the same distance on the screen at every zoom): the camera moves by step / zoom world pixels.
bool HUD::input_tick(ViewportCamera& camera, uint32_t map_w, uint32_t map_h, int32_t mouse_x, int32_t mouse_y) {
    if ((is_modal_open() && !countdown_takes_camera()) || map_w == 0 || map_h == 0) return false;      // (the countdown card lets the player look around: the edge strips and the minimap work)
    const int32_t rate = options_.scroll_speed;       // the profile's Scroll Speed 0 .. 99 (FUN_01027329: the half extent is rate + 10)
    EdgeScroll step;
    if (is_radar_dragging_) {
        if (minimap_pan_locked_) {
            is_radar_dragging_ = false;
            return false;
        }
        step = minimap_scroll_step_px(mouse_x, mouse_y, camera.origin_screen_x(), camera.origin_screen_y(), zoom::map_screen(static_cast<int64_t>(map_w) * 32, camera.zoom),
                                      zoom::map_screen(static_cast<int64_t>(map_h) * 32, camera.zoom_y()), layout_,
                                      minimap_rect_for_map(static_cast<int32_t>(map_w), static_cast<int32_t>(map_h)));
    } else if (!edge_scroll_disabled_ && !is_input_captured() && !(modern_3d_hud_ && hud_3d_.shields_point(mouse_x, mouse_y))) {
        step = edge_step(camera, mouse_x, mouse_y, rate, static_cast<int32_t>(map_w), static_cast<int32_t>(map_h));
    }
    if (step.dx == 0 && step.dy == 0) return false;
    camera.scroll_screen(step.dx, step.dy, map_w, map_h);
    return true;
}

bool HUD::input_tick_smooth(ViewportCamera& camera, uint32_t map_w, uint32_t map_h, int32_t mouse_x, int32_t mouse_y, float dt) {
    if ((is_modal_open() && !countdown_takes_camera()) || map_w == 0 || map_h == 0 || dt <= 0.0f) return false;
    if (is_radar_dragging_) {
        if (minimap_pan_locked_) {
            is_radar_dragging_ = false;
            return false;
        }
        const float was_x = camera.x;
        const float was_y = camera.y;
        pan_camera_to_minimap(camera, map_w, map_h, mouse_x, mouse_y);
        return camera.x != was_x || camera.y != was_y;
    }
    if (edge_scroll_disabled_ || is_input_captured() || (modern_3d_hud_ && hud_3d_.shields_edge_scroll(mouse_x, mouse_y))) return false;
    const int32_t rate = options_.scroll_speed;
    const EdgeScroll step = edge_step(camera, mouse_x, mouse_y, rate, static_cast<int32_t>(map_w), static_cast<int32_t>(map_h),
                                      detail::kBandWidth);
    if (step.dx == 0 && step.dy == 0) return false;
    constexpr float kMaxSmoothScrollDt = 0.0333f;
    const float scale = std::clamp(dt, 0.0f, kMaxSmoothScrollDt) / 0.050f;
    camera.scroll_screen_f(static_cast<float>(step.dx) * scale, static_cast<float>(step.dy) * scale, map_w, map_h);
    return true;
}

bool HUD::handle_key_down(int32_t key, sim::SimulationEngine& sim, ViewportCamera& camera, uint16_t mod, bool repeat) {
    // FUN_0102609a. A dialog takes every key first.
    if (show_match_start_modal_ && !match_countdown_) return true;

    if (alliance_dialog_ != AllianceDialog::None) {            // the dialogs' own key handlers (0x1016015, 0x10163d5, 0x1016761): a dialog takes every key
        const bool esc = key == SDLK_ESCAPE;
        switch (alliance_dialog_) {
            case AllianceDialog::Invitation:                   // A = Accept, D and Esc = Decline
                if (key == 'a' || key == 'A') answer_alliance_dialog(sim, true);
                else if (key == 'd' || key == 'D' || esc) answer_alliance_dialog(sim, false);
                break;
            case AllianceDialog::Waiting:                      // W and Esc = Withdraw
                if (key == 'w' || key == 'W' || esc) answer_alliance_dialog(sim, true);
                break;
            case AllianceDialog::BreakConfirm:                 // Y = Yes, N and Esc = No
                if (key == 'y' || key == 'Y') answer_alliance_dialog(sim, true);
                else if (key == 'n' || key == 'N' || esc) answer_alliance_dialog(sim, false);
                break;
            case AllianceDialog::None:
                break;
        }
        return true;
    }

    if (show_quit_dialog_) {                                   // Y = Yes, N and Esc = No, Enter does nothing
        if (key == 'y' || key == 'Y') {
            close_quit_dialog();
            if (on_quit_) on_quit_();
        } else if (key == 'n' || key == 'N' || key == SDLK_ESCAPE) {
            close_quit_dialog();
        }
        return true;
    }

    if (show_quick_help_) {                                    // C, X, Enter and Esc close it
        if (key == 'c' || key == 'C' || key == 'x' || key == 'X' || key == SDLK_RETURN || key == SDLK_KP_ENTER || key == SDLK_ESCAPE) {
            close_quick_help();
        }
        return true;
    }

    if (show_match_start_modal_) return handle_countdown_key(key, mod, repeat);          // (protocol 21: the countdown card takes the keys of the chat)

    const bool ctrl = (mod & SDL_KMOD_CTRL) != 0 || (mod & SDL_KMOD_GUI) != 0;
    const bool alt = (mod & SDL_KMOD_ALT) != 0;
    const bool shift = (mod & SDL_KMOD_SHIFT) != 0;
    const auto& world = world_of(sim);
    const HotkeyMap& hk = active_hotkeys();

    // In 2D Classic the chat edit control is always active while chat is on; in 3D Modern HUD it is toggled via Enter / Shift+Enter.
    const bool chat_accepts_typing = chat_writable() && (!modern_3d_hud_ || hud_3d_.chat_input_open());
    if (chat_accepts_typing && !ctrl && !alt) {
        if (key >= 32 && key <= 126) {
            if (chat_input_.size() < kChatInputMax) chat_input_.push_back(static_cast<char>(key));
            return true;
        }
        if (key == SDLK_BACKSPACE) {
            if (!chat_input_.empty()) chat_input_.pop_back();
            return true;
        }
    }

    // Reserved keys (never rebindable): Enter / KP Enter / Escape
    switch (key) {
        case SDLK_RETURN: case SDLK_KP_ENTER:                  // 2D: FUN_010103eb; 3D: LoL-style open/send/close toggle (Shift+Enter: All)
            if (!repeat || !modern_3d_hud_) send_chat_message(shift);
            return true;
        case SDLK_ESCAPE: {                                    // FUN_01028c44(0): deselect everything, no quit dialog; with nothing to deselect, a first press asks for the settings menu
            if (special_paint_.active()) {
                special_paint_.reset();
                right_capture_ = 0;
                right_press_shift_ = false;
                return true;
            }
            if (modern_3d_hud_ && hud_3d_.chat_input_open()) {
                chat_input_.clear();
                hud_3d_.close_chat_input(clock_ms());
                sync_hud_3d_layout();
                return true;
            }
            const bool nothing_to_cancel = !has_selection() && !slot_latched_[0] && !slot_latched_[1];
            clear_selection();
            unlatch_pedestals();
            if (nothing_to_cancel && !repeat && on_menu_request_) on_menu_request_();
            return true;
        }
        default:
            break;
    }

    // Rebindable hotkeys (active in both 2D and 3D; view_only replays swallow play-only actions without selecting/ordering)
    if (hk.matches(HotkeyAction::HealthMarks, key, mod)) {
        set_ant_health({health_.when == health::When::Off ? health_resume_ : health::When::Off, health_.style});
        return true;
    }
    if (hk.matches(HotkeyAction::OpenSettings, key, mod)) {
        if (on_menu_request_) on_menu_request_();
        return true;
    }
    if (hk.matches(HotkeyAction::QuitDialog, key, mod)) {
        open_quit_dialog();
        return true;
    }
    if (hk.matches(HotkeyAction::SelectAll, key, mod)) {
        if (!view_only_) select_all_friendly(world);
        return true;
    }
    if (hk.matches(HotkeyAction::HomeHill, key, mod)) {
        if (!view_only_) {
            clear_selection();
            unlatch_pedestals();
            select_base(local_player_id_);
        }
        return true;
    }
    if (hk.matches(HotkeyAction::Stop, key, mod)) {
        if (!view_only_) {
            const PanelMode panel = panel_mode(world);
            // (a held key is not a stream of orders: a Stop of a big selection is up to 48 commands, and 20 repeats a second of it would fill the sequencer's carry and cost the player its seat)
            if (!repeat && (panel == PanelMode::OneAnt || panel == PanelMode::Ants)) stop_selected(sim);
        }
        return true;
    }
    if (hk.matches(HotkeyAction::JumpAttackAlert, key, mod)) {
        if (!view_only_ && !repeat) {
            (void)jump_to_attack_alert(camera, world);
        }
        return true;
    }
    // Ctrl+1 .. Ctrl+4: the emotes of the selected ants (Issue #422). Free of every rebindable action and of the replay's digits (those never carry Ctrl); a held key is not a stream of commands
    const SDL_Keycode emote_key = static_cast<SDL_Keycode>(key);
    if (ctrl && !alt && !shift && ((emote_key >= SDLK_1 && emote_key <= SDLK_4) || (emote_key >= SDLK_KP_1 && emote_key <= SDLK_KP_4))) {
        if (!view_only_ && !repeat) {
            const int32_t digit = (emote_key >= SDLK_KP_1 && emote_key <= SDLK_KP_4) ? static_cast<int32_t>(emote_key - SDLK_KP_1) : static_cast<int32_t>(emote_key - SDLK_1);
            (void)emote_selected(sim, static_cast<sim::EmoteKind>(digit + 1));
        }
        return true;
    }
    const bool want_next = hk.matches(HotkeyAction::NextAnt, key, mod);
    const bool want_prev = !want_next && hk.matches(HotkeyAction::PrevAnt, key, mod);
    if (want_next || want_prev) {
        if (view_only_) return true;
        // Next / previous own ant (FUN_0102609a 0x1026330): the search starts at the lowest selected slot (nothing selected: the last one), steps
        // by one in the direction, the selection is replaced (panel 3, no voice) and the view scrolls just far enough to show the +-128 px square
        std::vector<const sim::AntSnapshot*> mine;
        for (const auto& a : world.ants) {
            if (a.player_id == local_player_id_) mine.push_back(&a);
        }
        if (mine.empty()) return true;
        const int64_t count = static_cast<int64_t>(mine.size());
        int64_t start = count - 1;
        for (int64_t i = 0; i < count; ++i) {
            if (is_ant_selected(mine[static_cast<size_t>(i)]->id)) { start = i; break; }
        }
        const int64_t dir = want_next ? 1 : -1;
        const sim::AntSnapshot* ant = mine[static_cast<size_t>((start + count + dir) % count)];
        select_ant(ant->id, false);
        unlatch_pedestals();
        const int32_t map_w = static_cast<int32_t>(world.width) * 32;
        const int32_t map_h = static_cast<int32_t>(world.height) * 32;
        int32_t dx = 0;
        int32_t dy = 0;
        // (at a zoom the view shows view / zoom world pixels, and its origin may lie half a pixel inside a world pixel: the scroll counts from the whole part, so the left / top edge of
        // the square, a margin around the ant, may end up half a world pixel = one screen pixel outside the view)
        const bool plain = camera.zoom == zoom::kNormal;
        const int32_t ox = plain ? camera.world_x : static_cast<int32_t>(std::floor(camera.x));
        const int32_t oy = plain ? camera.world_y : static_cast<int32_t>(std::floor(camera.y));
        detail::scroll_to_show(std::max(ant->px - 128, 0), std::max(ant->py - 128, 0), std::min(ant->px + 128, map_w), std::min(ant->py + 128, map_h),
                               ox, oy, dx, dy, zoom::visible(layout_.view().w, camera.zoom), zoom::visible(layout_.view().h, camera.zoom_y()));
        if (plain) {
            camera.x = static_cast<float>(camera.world_x);          // (both fields describe the same origin)
            camera.y = static_cast<float>(camera.world_y);
        }
        camera.scroll_pixels(dx, dy, world.width, world.height);
        return true;
    }

    // Legacy 2D Classic only: F1 quick help and F9-F12 quick chat (disabled in 3D mode)
    if (!modern_3d_hud_) {
        const SDL_Keycode ukey = static_cast<SDL_Keycode>(key);
        if (ukey == SDLK_F1) {
            open_quick_help();
            return true;
        }
        if (ukey >= SDLK_F9 && ukey <= SDLK_F12) {
            if (!repeat && chat_writable()) trigger_quick_chat(static_cast<size_t>(ukey - SDLK_F9));
            return true;
        }
    }
    return false;
}

bool HUD::jump_to_attack_alert(ViewportCamera& camera, const sim::WorldState& world) noexcept {
    if (world.width == 0u || world.height == 0u) return false;
    AttackAlert target{};
    if (!attack_alerts_.next_jump_target(attack_alert_clock_ms_, target)) return false;
    camera.center_on(target.world_x, target.world_y, world.width, world.height);
    return true;
}

void HUD::handle_text_input(const std::string& text) {
    if (text.empty()) return;
    if (show_quit_dialog_ || show_quick_help_ || (show_match_start_modal_ && !match_countdown_) || !chat_writable()) return;     // a dialog or the chat cover takes the keys (the countdown card does not: protocol 21)
    if (modern_3d_hud_ && !hud_3d_.chat_input_open()) return;                                                                     // 3D mode: only type into chat after Enter / Shift+Enter opens it
    for (char c : text) {
        if (c >= 32 && c <= 126) {
            if (chat_input_.size() < kChatInputMax) {
                chat_input_.push_back(c);
            }
        }
    }
}

void HUD::send_chat(bool to_team) {
    if (chat_input_.empty()) return;
    if (!chat_writable()) {                           // "Participate In Chat" off, or a recording watched: the box is covered and nothing is sent
        chat_input_.clear();
        return;
    }
    if (on_chat_send_) {                              // networked match: mirror server chat flood budget (burst 5, 1/s)
        const uint32_t now_ms = clock_ms();
        ChatRateLimiter& limiter = hud_chat_limiter_for(this, chat_entries_.size(), now_ms);
        const ChatRateVerdict verdict = limiter.try_send(chat_input_, static_cast<uint64_t>(now_ms));
        if (!verdict.allowed) {
            if (!verdict.message.empty()) {
                post_status(verdict.message, true);
                if (modern_3d_hud_) hud_3d_.note_chat_activity(now_ms);
            }
            return;
        }
    }
    add_chat_entry(player_name_.empty() ? "Player" : player_name_, chat_input_, to_team && is_on_team_);
    if (on_chat_send_) on_chat_send_(chat_input_, to_team && is_on_team_);
    chat_input_.clear();
}

// What a change of one of the original's options does (the callbacks of its options window, which the settings menu has taken over: FUN_01015058 / FUN_01015092 / FUN_010150bc, FUN_01014f5a .. FUN_0101501f, FUN_0100bbf2): the profile is written first, then the setting is applied. The Sound Volume sets the volume and plays the test voice (gantrdy, 0x102bd7e), the Music Volume sets the music volume and restarts the
// track (the owner's callback). The Scroll Speed is read by the input tick, the two switches and the quick chats by the chat box and the start of the program.
void HUD::apply_option(OptionSetting setting) {
    const OptionsState& state = options_;
    if (config_store_ != nullptr) state.write(*config_store_, setting);
    switch (setting) {
        case OptionSetting::SoundVolume:
            if (on_sfx_volume_) on_sfx_volume_(state.sound_volume);
            play_sfx(sim::SoundID::GeneralReady);
            break;
        case OptionSetting::MusicVolume:
            if (on_music_volume_) on_music_volume_(state.music_volume);
            break;
        default:
            break;
    }
}

void HUD::set_option(OptionSetting setting, int32_t value) {
    OptionsState& state = options_;
    switch (setting) {
        case OptionSetting::SoundVolume: state.sound_volume = std::clamp<int32_t>(value, 0, 100); break;
        case OptionSetting::MusicVolume: state.music_volume = std::clamp<int32_t>(value, 0, 100); break;
        case OptionSetting::ScrollSpeed: state.scroll_speed = std::clamp<int32_t>(value, 0, 99); break;
        case OptionSetting::Chat:        state.chat = value != 0; break;
        case OptionSetting::QuickHelp:   state.quick_help = value != 0; break;
        default: return;
    }
    apply_option(setting);
}

// A quick chat text from the settings menu (the original's edit field: printable characters, at most 100): kept, and written to the profile as it is
void HUD::set_quick_chat(size_t index, const std::string& text) {
    if (index >= options_.quick_chat.size()) return;
    options_.quick_chat[index] = OptionsState::clean_quick_chat(text);
    apply_option(static_cast<OptionSetting>(static_cast<size_t>(OptionSetting::QuickChat1) + index));
}

void HUD::trigger_quick_chat(size_t index) {
    if (index >= 4 || !chat_writable()) return;
    if (options_.quick_chat[index].empty()) return;
    if (on_chat_send_) {                              // networked match: mirror server chat flood budget (burst 5, 1/s)
        const uint32_t now_ms = clock_ms();
        ChatRateLimiter& limiter = hud_chat_limiter_for(this, chat_entries_.size(), now_ms);
        const ChatRateVerdict verdict = limiter.try_send(options_.quick_chat[index], static_cast<uint64_t>(now_ms));
        if (!verdict.allowed) {
            if (!verdict.message.empty()) post_status(verdict.message, true);
            return;
        }
    }
    add_chat_entry(player_name_.empty() ? "Player" : player_name_, options_.quick_chat[index], false);   // F9 - F12 always go to all
    if (on_chat_send_) on_chat_send_(options_.quick_chat[index], false);
}

} // namespace ants::app
