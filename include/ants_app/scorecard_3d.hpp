#pragma once

// Modern frosted-glass 3D Scorecard & Match Stats layout, formatting, and renderer declarations.
// Pure C++17 layout geometry (zero GL/SDL headers) testable headlessly across all 6 ScorecardModal variations:
//   1. Solo Victory & Solo Defeat
//   2. Allied / Team Victory & Defeat (dual 3D portraits, two-line names, twin allied anthills & squads)
//   3. 187 Mode (Kills / Lost / Left + Damage, custom last-colony / time-up headlines, Last Stand honor)
//   4. Ties, Quitters, and 250 ms Waiting phase (TIE / LEFT badges, live 3D podium waiting card)
//   5. Multiplayer Room Rematch ("Back to the room" + "Back to Ants & Uncles") vs Local ("Leave Game")
//   6. Match Stats Page (Combat / Economy / Specials table with live 3D mini-portraits & gold column leaders,
//      Honors cards with class-matched live 3D ant portraits, Play of the Game + clickable Watch button).

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "ants_app/match_report.hpp"
#include "ants_app/screen_layout.hpp"

namespace ants::assets {
class AssetArchive;
}

namespace ants::app {
class IRenderer;
class ScorecardModal;
}

namespace ants::app::ui_3d {

struct Scorecard3DLayoutInput {
    int32_t canvas_w{960};
    int32_t canvas_h{540};
    size_t row_count{1};
    bool winner_allied{false};
    std::array<bool, 3> other_allied{false, false, false};
    size_t seat_count{1};
    bool waiting{false};
    bool stats_page{false};
    bool report_ok{false};
    bool play_present{false};
    bool watch_available{false};
    bool is_187{false};
    bool room_choice{false};
    bool show_hub_btn{false};
};

struct RankedRow3D {
    LayoutRect row_box{};
    LayoutRect rank_pill{};
    LayoutRect portrait_a{};
    LayoutRect portrait_b{};  // non-empty when allied
    LayoutRect score_bar{};
    int32_t text_x{0};
    int32_t text_right{0};
};

struct StatsRow3D {
    LayoutRect row_box{};
    LayoutRect portrait{};
    int32_t name_x{0};
    int32_t name_w{0};
    std::array<int32_t, 8> col_right{};
};

struct Scorecard3DLayout {
    int32_t canvas_w{960};
    int32_t canvas_h{540};
    LayoutRect content{};
    LayoutRect header_box{};
    LayoutRect subtitle_box{};

    // Interactive buttons (wired directly into ScorecardModal's ScreenButton hit-testers)
    LayoutRect leave_btn{};   // "Leave Game" or "Back to Lobby"
    LayoutRect hub_btn{};     // optional secondary exit button when show_hub_btn is true (empty on multiplayer rooms)
    LayoutRect link_btn{};    // "All stats" <-> "Back to results" (report_ok only)
    LayoutRect watch_btn{};   // "Watch" (play_present && watch_available only)

    // Waiting phase card
    LayoutRect waiting_card{};

    // Podium (Results) page
    LayoutRect winner_card{};
    LayoutRect winner_portrait_a{};
    LayoutRect winner_portrait_b{};  // non-empty when allied
    int32_t winner_info_x{0};
    int32_t winner_info_w{0};
    std::array<LayoutRect, 4> winner_tiles{};
    size_t winner_tile_count{0};

    LayoutRect others_panel{};
    std::array<RankedRow3D, 3> others{};
    size_t other_count{0};

    LayoutRect stage_window{};  // Unobstructed open viewport window over the live 3D podium diorama
    float podium_focus_x{0.44f};
    float podium_focus_y{0.18f};

    // Honors + Play of the Game (shown on Results when report_ok AND on Stats page)
    std::array<LayoutRect, 3> honor_cards{};
    std::array<LayoutRect, 3> honor_portraits{};
    bool has_honors{false};

    LayoutRect play_card{};
    LayoutRect play_portrait{};
    int32_t play_text_x{0};
    int32_t play_text_w{0};
    bool has_play{false};

    // Match Stats page
    LayoutRect stats_table{};
    size_t stats_col_count{8};
    size_t stats_group_count{3};
    std::array<LayoutRect, 3> stats_group_rects{};
    std::array<int32_t, 8> stats_col_right{};
    int32_t stats_col_w{64};
    int32_t stats_group_y{0};
    int32_t stats_sub_y{0};
    std::array<StatsRow3D, 4> stats_rows{};
    size_t stats_row_count{0};
};

/// Pure deterministic layout calculation for all 3D Scorecard pages & aspect ratios.
Scorecard3DLayout compute_scorecard_3d_layout(const Scorecard3DLayoutInput& in) noexcept;

/// Builds the layout input directly from ScorecardModal's authoritative state.
Scorecard3DLayout compute_scorecard_3d_layout(const ScorecardModal& modal,
                                              int32_t canvas_w,
                                              int32_t canvas_h) noexcept;

/// True when row `index` is tied in score with an adjacent non-quitter row (respecting 187 standing rule).
bool scorecard_row_is_tied(const ScorecardModal& modal, size_t index) noexcept;

/// True when row `index` belongs to the match quitter (`result().quitter`).
bool scorecard_row_is_quitter(const ScorecardModal& modal, size_t index) noexcept;

/// Standard competition rank (1-based) of row `index` in `modal.rows()`.
/// Tied non-quitter rows (same equivalence class as `scorecard_row_is_tied`) share their
/// earliest 1-based rank (e.g. 1495/1430/1055/1055 -> #1, #2, #3, #3;
/// 1500/1500/1200/900 -> #1, #1, #3, #4; 1500/1200/1200/900 -> #1, #2, #2, #4).
/// Quitters never tie with non-quitters or each other, and a Mode 187 last-standing row
/// never ties with non-standing rows.
size_t scorecard_row_rank(const ScorecardModal& modal, size_t index) noexcept;

/// Pure formatting helpers shared by the 3D Scorecard views and Play of the Game banner.
std::string scorecard_grouped_number(int64_t value);
std::string scorecard_format_clock(uint32_t turns);
std::string scorecard_subtitle(const ScorecardModal& modal);
std::string scorecard_kills_label(uint32_t kills);
std::string scorecard_play_headline(const MatchReport::Play& play,
                                    const std::string& player_name,
                                    bool include_duration = true);
std::string scorecard_thief_detail(const ScorecardModal& modal);

/// Renders the complete 3D Scorecard (live 3D podium stage, frosted-glass panels, live 3D .glb ant portraits).
void render_scorecard_3d(IRenderer& renderer,
                         const ScorecardModal& modal,
                         const Scorecard3DLayout& layout,
                         const assets::AssetArchive& assets);

}  // namespace ants::app::ui_3d
