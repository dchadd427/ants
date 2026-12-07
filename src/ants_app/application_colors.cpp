// Custom colony color application, seat-swap color tracking, and Hub /hub/ws room_colors sync.
#include "ants_app/application.hpp"

#include <utility>

namespace ants::app {

void Application::apply_custom_team_colors(const CustomTeamColors& colors, bool broadcast_hub) {
    config_.custom_team_colors = colors;
    map_select_3d_.set_custom_colors(colors);
    if (renderer_) renderer_->set_custom_team_colors(colors);
    hud_.set_custom_team_colors(colors);
#if !defined(__EMSCRIPTEN__)
    if (online_hub_started_) {
        if (broadcast_hub && network_active() && !current_room_code_.empty() &&
            (net_->is_host() || net_->is_leader())) {
            hub_client_.send_room_colors(current_room_code_, colors);
        } else if (!broadcast_hub && !network_active() && !last_hub_color_room_.empty()) {
            last_hub_color_room_.clear();
            hub_client_.send_room_colors_sync(std::string());
        }
    }
#else
    (void)broadcast_hub;
#endif
}

void Application::swap_custom_team_colors(uint8_t from, uint8_t to, bool broadcast_hub) {
    if (from >= 4u || to >= 4u || from == to) return;
    if (!config_.custom_team_colors[from].has_value() && !config_.custom_team_colors[to].has_value()) return;
    std::swap(config_.custom_team_colors[from], config_.custom_team_colors[to]);
    apply_custom_team_colors(config_.custom_team_colors, broadcast_hub);
}

void Application::sync_hub_room_colors(const HubSnapshot& hub) {
#if !defined(__EMSCRIPTEN__)
    const bool in_online_room = network_active() &&
                                (state_ == AppState::MapSelect || state_ == AppState::Playing);
    const std::string want_room = in_online_room ? current_room_code_ : std::string();
    if (want_room != last_hub_color_room_) {
        last_hub_color_room_ = want_room;
        hub_client_.send_room_colors_sync(want_room);
    }
    if (hub.room_colors_generation != last_hub_room_colors_gen_) {
        last_hub_room_colors_gen_ = hub.room_colors_generation;
        if (!want_room.empty() && hub.room_colors_room == want_room) {
            const bool is_owner = net_ && (net_->is_host() || net_->is_leader());
            if (!is_owner || !team_colors::has_overrides(config_.custom_team_colors)) {
                apply_custom_team_colors(hub.room_colors, false);
            }
        }
    }
#else
    (void)hub;
#endif
}

}  // namespace ants::app
