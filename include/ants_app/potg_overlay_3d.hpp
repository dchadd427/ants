#pragma once

#include "ants_app/match_report.hpp"
#include "ants_app/screen_layout.hpp"

#include <cstdint>
#include <string>

namespace ants::app {
class IRenderer;
}

namespace ants::app::ui_3d {

struct PotgOverlayState {
    bool active{false};
    bool auto_triggered{false};  // Automatic post-match playback vs. a manual Watch replay.
    uint8_t team_id{0u};
    std::string player_name;
    std::string summary_line;
    std::string clock_label;
    float progress{0.0f};       // Fraction of the clip played.
    float anim_time_sec{0.0f};  // Real time since opening, independent of replay speed.
    bool slow_motion{false};
    bool skip_hovered{false};
    bool skip_pressed{false};
};

struct PotgOverlayLayout {
    int32_t canvas_w{960};
    int32_t canvas_h{540};
    LayoutRect banner{};
    LayoutRect accent_bar{};
    LayoutRect eyebrow_box{};
    LayoutRect name_box{};
    LayoutRect summary_box{};
    LayoutRect skip_btn{};
    LayoutRect progress_track{};
};

PotgOverlayLayout compute_potg_overlay_layout(int32_t canvas_w, int32_t canvas_h) noexcept;
bool potg_overlay_hit_skip(const PotgOverlayLayout& layout, int32_t x, int32_t y) noexcept;
std::string format_potg_summary(const MatchReport::Play& play, const std::string& knocked_out_name);
void render_potg_overlay_3d(IRenderer& renderer, const PotgOverlayState& state,
                            const PotgOverlayLayout& layout);

}  // namespace ants::app::ui_3d
