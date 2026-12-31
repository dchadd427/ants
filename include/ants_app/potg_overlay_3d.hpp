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
    bool loading{false};         // True while seeking from turn 0 to clip.start (masks world behind opaque veil).
    bool auto_triggered{false};  // Automatic post-match playback vs. a manual Watch replay.
    uint8_t team_id{0u};
    std::string player_name;
    std::string summary_line;    // Detailed highlight summary shown on the loading veil.
    std::string banner_summary;  // Verbatim scoreboard POTG headline shown in the top playback banner.
    std::string clock_label;
    float progress{0.0f};        // Fraction of the highlight clip played (0..1).
    float load_progress{0.0f};   // Fraction of the pre-clip seek completed (0..1).
    float playback_speed{1.0f};  // Current speed-ramping playback multiplier (1.0x beat, 2.5x-4.2x fast-forward).
    float anim_time_sec{0.0f};   // Real time since opening, independent of replay speed.
    bool slow_motion{false};
    bool fast_forward{false};
    bool skip_hovered{false};
    bool skip_pressed{false};
};

struct PotgOverlayLayout {
    int32_t canvas_w{960};
    int32_t canvas_h{540};
    bool loading{false};
    LayoutRect banner{};
    LayoutRect accent_bar{};
    LayoutRect eyebrow_box{};
    LayoutRect name_box{};
    LayoutRect summary_box{};
    LayoutRect status_box{};
    LayoutRect skip_btn{};
    LayoutRect progress_track{};
};

PotgOverlayLayout compute_potg_overlay_layout(int32_t canvas_w, int32_t canvas_h, bool loading = false) noexcept;
bool potg_overlay_hit_skip(const PotgOverlayLayout& layout, int32_t x, int32_t y) noexcept;
std::string format_potg_summary(const MatchReport::Play& play, const std::string& knocked_out_name);
void render_potg_overlay_3d(IRenderer& renderer, const PotgOverlayState& state,
                            const PotgOverlayLayout& layout);

}  // namespace ants::app::ui_3d
