// Unit tests for the in-game Tab / top-bar hover scorecard overlay (hud_3d_score_popover.cpp).
// Covers live stat columns (PTS, K, D, ANTS, HATCH, BOMB, FIRE), 187 mode deduplication,
// FFA / 2v2 / 3v1 allied Team subtotals, strict Fog of War non-leakage, Spectator / Replay
// vision POVs, live SimulationEngine integration, and zero-overlap geometry across viewports.

#include "ants_app/hud_3d.hpp"
#include "ants_app/renderer.hpp"
#include "ants_app/screen_layout.hpp"
#include "ants_assets/lvl_parser.hpp"
#include "ants_sim/sim_engine.hpp"
#include "test_assert.hpp"

#include <array>
#include <cstdint>
#include <iostream>
#include <string>
#include <vector>

namespace {

int* g_sc_tests = nullptr;
int* g_sc_asserts = nullptr;
int* g_sc_failures = nullptr;
int g_test_count = 0;
int g_assert_count = 0;
int g_test_failures = 0;

struct ScorecardRecorder final : public ants::app::IRenderer {
    std::vector<std::string> texts;

    void draw_sprite(uint32_t, int32_t, int32_t, bool) override {}
    void draw_named_sprite(const std::string&, int32_t, int32_t, bool) override {}
    void fill_rect(int32_t, int32_t, int32_t, int32_t, ants::assets::ColorRGBA) override {}
    void draw_rect(int32_t, int32_t, int32_t, int32_t, ants::assets::ColorRGBA) override {}
    void draw_text(const std::string& text, int32_t, int32_t, ants::assets::ColorRGBA) override {
        texts.push_back(text);
    }
    void draw_text(const std::string& text, int32_t, int32_t, ants::assets::ColorRGBA, ants::app::FontSize) override {
        texts.push_back(text);
    }
    void draw_text_squeezed(const std::string& text, int32_t, int32_t, ants::assets::ColorRGBA, ants::app::FontSize, int32_t) override {
        texts.push_back(text);
    }
    void set_hud_team(uint8_t) override {}

    bool has_text(const std::string& needle) const {
        for (const auto& t : texts) {
            if (t == needle) return true;
        }
        return false;
    }
    void clear() { texts.clear(); }
};

template <typename Fn>
void run_sc_case(const char* name, Fn&& fn) {
    ++g_test_count;
    std::cout << "  [RUN ] " << name << " ... ";
    const int before = g_test_failures;
    fn();
    if (g_test_failures == before) std::cout << "PASS\n";
    else std::cout << "FAIL\n";
}

}  // namespace

void run_hud_3d_scorecard_tests(const ants::assets::LevelData& treasure,
                                int& out_tests,
                                int& out_asserts,
                                int& out_failures) {
    g_sc_tests = &out_tests;
    g_sc_asserts = &out_asserts;
    g_sc_failures = &out_failures;
    g_test_count = 0;
    g_assert_count = 0;
    g_test_failures = 0;

    run_sc_case("In-game Tab scorecard shows live K/D/Ants/Hatches/Bombs/Fires, respects Fog of War, and fits all viewports without overlap", [&]() {
        using namespace ants::app;
        ScorecardRecorder rec;
        hud_3d::Hud3D hud3d;

        auto make_ant = [](uint32_t id, uint8_t seat, uint16_t hp = 10u,
                           ants::sim::UnitState st = ants::sim::UnitState::Idle,
                           bool drowning = false) {
            ants::sim::AntSnapshot a{};
            a.id = id;
            a.player_id = seat;
            a.hp = hp;
            a.max_hp = 10u;
            a.state = st;
            a.is_drowning = drowning;
            return a;
        };

        // 2v2 Highest Score world with rich live stats + dead/drowning ants excluded from living ANTS count.
        ants::sim::WorldState w{};
        w.width = 60u;
        w.height = 60u;
        w.match_time_remaining_ms = 420000u;
        w.game_mode = ants::sim::GameMode::HighestScore;
        w.player_alliances = {1u, 0u, 3u, 2u};
        w.player_alliance_masks = {0x02u, 0x01u, 0x08u, 0x04u};
        w.player_scores = {1520, 1520, 990, 990};
        w.player_individual_scores = {920, 600, 610, 380};
        w.has_individual_scores = true;
        w.player_stats[0].enemy_killed = 11u; w.player_stats[0].friendly_lost = 3u;
        w.player_stats[0].ants_hatched = 4u;  w.player_stats[0].bombs_planted = 5u; w.player_stats[0].fires_lit = 2u;
        w.player_stats[1].enemy_killed = 7u;  w.player_stats[1].friendly_lost = 5u;
        w.player_stats[1].ants_hatched = 2u;  w.player_stats[1].bombs_planted = 1u; w.player_stats[1].fires_lit = 6u;
        w.player_stats[2].enemy_killed = 8u;  w.player_stats[2].friendly_lost = 9u;
        w.player_stats[2].ants_hatched = 3u;  w.player_stats[2].bombs_planted = 4u; w.player_stats[2].fires_lit = 1u;
        w.player_stats[3].enemy_killed = 4u;  w.player_stats[3].friendly_lost = 12u;
        w.player_stats[3].ants_hatched = 1u;  w.player_stats[3].bombs_planted = 2u; w.player_stats[3].fires_lit = 3u;

        // Living ants: seat 0 = 3 (+1 dead, +1 drowning excluded), seat 1 = 2, seat 2 = 4, seat 3 = 1
        w.ants = {
            make_ant(1u, 0u), make_ant(2u, 0u), make_ant(3u, 0u),
            make_ant(4u, 0u, 0u, ants::sim::UnitState::Dead, false),
            make_ant(5u, 0u, 10u, ants::sim::UnitState::Drowning, true),
            make_ant(6u, 1u), make_ant(7u, 1u),
            make_ant(8u, 2u), make_ant(9u, 2u), make_ant(10u, 2u), make_ant(11u, 2u),
            make_ant(12u, 3u),
        };

        std::array<std::string, 4> names = {"Dave", "Sarah", "Alex", "Bot"};
        hud_3d::RenderParams rp{};
        rp.local_team = 0u;
        rp.roster_mask = 0x0Fu;
        rp.team_names = &names;
        rp.now_ms = 2000u;

        const ScreenLayout hd = ScreenLayout::full_bleed_size(1280, 720);
        hud3d.sync_world(hd, w, 0u, 0u, {}, -1, true, false, 60, 60, 0x0Fu);
        hud3d.set_score_tab_held(true);

        const hud_3d::ScorePopoverLayout tbl = hud_3d::compute_score_popover_layout(
            rec, hud3d.layout(), w, rp, hud3d.custom_team_colors(), hud3d.replay_dock_state());
        ASSERT_EQ(tbl.title, std::string("SCORECARD"));
        ASSERT_FALSE(tbl.fog_masked);
        ASSERT_FALSE(tbl.is_187);
        ASSERT_EQ(tbl.column_count, 7u);
        ASSERT_EQ(std::string(tbl.columns[0].header), std::string("PTS"));
        ASSERT_EQ(std::string(tbl.columns[1].header), std::string("K"));
        ASSERT_EQ(std::string(tbl.columns[2].header), std::string("D"));
        ASSERT_EQ(std::string(tbl.columns[3].header), std::string("ANTS"));
        ASSERT_EQ(std::string(tbl.columns[4].header), std::string("HATCH"));
        ASSERT_EQ(std::string(tbl.columns[5].header), std::string("BOMB"));
        ASSERT_EQ(std::string(tbl.columns[6].header), std::string("FIRE"));
        ASSERT_EQ(tbl.rows.size(), 6u);

        // Seat 0: PTS 920 | K 11 | D 3 | ANTS 3 | HATCH 4 | BOMB 5 | FIRE 2
        ASSERT_EQ(tbl.rows[0].cells[0], std::string("920"));
        ASSERT_EQ(tbl.rows[0].cells[1], std::string("11"));
        ASSERT_EQ(tbl.rows[0].cells[2], std::string("3"));
        ASSERT_EQ(tbl.rows[0].cells[3], std::string("3"));
        ASSERT_EQ(tbl.rows[0].cells[4], std::string("4"));
        ASSERT_EQ(tbl.rows[0].cells[5], std::string("5"));
        ASSERT_EQ(tbl.rows[0].cells[6], std::string("2"));

        // Team 1 subtotal (seats 0 + 1): PTS 1520 | K 18 | D 8 | ANTS 5 | HATCH 6 | BOMB 6 | FIRE 8
        ASSERT_TRUE(tbl.rows[2].is_team_total);
        ASSERT_EQ(tbl.rows[2].cells[0], std::string("1520"));
        ASSERT_EQ(tbl.rows[2].cells[1], std::string("18"));
        ASSERT_EQ(tbl.rows[2].cells[2], std::string("8"));
        ASSERT_EQ(tbl.rows[2].cells[3], std::string("5"));
        ASSERT_EQ(tbl.rows[2].cells[4], std::string("6"));
        ASSERT_EQ(tbl.rows[2].cells[5], std::string("6"));
        ASSERT_EQ(tbl.rows[2].cells[6], std::string("8"));

        // Team 2 subtotal (seats 2 + 3): PTS 990 | K 12 | D 21 | ANTS 5 | HATCH 4 | BOMB 6 | FIRE 4
        ASSERT_TRUE(tbl.rows[5].is_team_total);
        ASSERT_EQ(tbl.rows[5].cells[0], std::string("990"));
        ASSERT_EQ(tbl.rows[5].cells[1], std::string("12"));
        ASSERT_EQ(tbl.rows[5].cells[2], std::string("21"));
        ASSERT_EQ(tbl.rows[5].cells[3], std::string("5"));
        ASSERT_EQ(tbl.rows[5].cells[4], std::string("4"));
        ASSERT_EQ(tbl.rows[5].cells[5], std::string("6"));
        ASSERT_EQ(tbl.rows[5].cells[6], std::string("4"));

        rec.clear();
        hud3d.render(rec, w, rp, {});
        ASSERT_TRUE(rec.has_text("SCORECARD"));
        ASSERT_TRUE(rec.has_text("1520"));
        ASSERT_TRUE(rec.has_text("18"));
        ASSERT_TRUE(rec.has_text("21"));

        // 187 mode deduplicates primary column to K (no PTS header) and sums team kills/deaths/ants cleanly.
        {
            ants::sim::WorldState w187 = w;
            w187.game_mode = ants::sim::GameMode::Kills187;
            w187.player_scores = {18, 18, 12, 12};
            w187.player_individual_scores = {11, 7, 8, 4};
            const hud_3d::ScorePopoverLayout t187 = hud_3d::compute_score_popover_layout(
                rec, hud3d.layout(), w187, rp, hud3d.custom_team_colors(), hud3d.replay_dock_state());
            ASSERT_TRUE(t187.is_187);
            ASSERT_EQ(t187.column_count, 6u);
            ASSERT_EQ(std::string(t187.columns[0].header), std::string("K"));
            ASSERT_EQ(std::string(t187.columns[1].header), std::string("D"));
            ASSERT_EQ(std::string(t187.columns[2].header), std::string("ANTS"));
            ASSERT_EQ(std::string(t187.columns[3].header), std::string("HATCH"));
            ASSERT_EQ(std::string(t187.columns[4].header), std::string("BOMB"));
            ASSERT_EQ(std::string(t187.columns[5].header), std::string("FIRE"));
            ASSERT_EQ(t187.rows[0].cells[0], std::string("11"));
            ASSERT_EQ(t187.rows[2].cells[0], std::string("18"));
            ASSERT_EQ(t187.rows[5].cells[0], std::string("12"));
            rec.clear();
            hud3d.render(rec, w187, rp, {});
            ASSERT_FALSE(rec.has_text("PTS"));
            ASSERT_TRUE(rec.has_text("K"));
            ASSERT_TRUE(rec.has_text("ANTS"));
        }

        // Fog of War fairness: own seat + ally + own Team stay live; enemies + enemy Team mask non-score stats as "-"
        // and mutating hidden enemy stats/ants leaks ZERO information.
        {
            ants::sim::WorldState wfog = w;
            wfog.fog_of_war_enabled = true;
            const hud_3d::ScorePopoverLayout tfog = hud_3d::compute_score_popover_layout(
                rec, hud3d.layout(), wfog, rp, hud3d.custom_team_colors(), hud3d.replay_dock_state());
            ASSERT_TRUE(tfog.fog_masked);
            ASSERT_EQ(tfog.title, std::string("SCORECARD \xC2\xB7 FOG"));
            ASSERT_FALSE(tfog.rows[0].stats_masked);
            ASSERT_FALSE(tfog.rows[1].stats_masked);
            ASSERT_FALSE(tfog.rows[2].stats_masked);
            ASSERT_EQ(tfog.rows[0].cells[1], std::string("11"));
            ASSERT_EQ(tfog.rows[2].cells[1], std::string("18"));
            for (size_t ri : {size_t{3u}, size_t{4u}, size_t{5u}}) {
                ASSERT_TRUE(tfog.rows[ri].stats_masked);
                ASSERT_NE(tfog.rows[ri].cells[0], std::string("-"));
                for (size_t c = 1u; c < static_cast<size_t>(tfog.column_count); ++c) {
                    ASSERT_EQ(tfog.rows[ri].cells[c], std::string("-"));
                    ASSERT_TRUE(tfog.rows[ri].cell_masked[c]);
                }
            }
            ants::sim::WorldState wfog2 = wfog;
            wfog2.player_stats[2].enemy_killed = 77u;
            wfog2.player_stats[2].friendly_lost = 66u;
            wfog2.player_stats[2].ants_hatched = 55u;
            wfog2.player_stats[2].bombs_planted = 44u;
            wfog2.player_stats[2].fires_lit = 33u;
            wfog2.ants.push_back(make_ant(99u, 2u));
            wfog2.ants.push_back(make_ant(100u, 3u));
            const hud_3d::ScorePopoverLayout tfog2 = hud_3d::compute_score_popover_layout(
                rec, hud3d.layout(), wfog2, rp, hud3d.custom_team_colors(), hud3d.replay_dock_state());
            for (size_t ri : {size_t{3u}, size_t{4u}, size_t{5u}}) {
                for (size_t c = 0u; c < static_cast<size_t>(tfog.column_count); ++c) {
                    ASSERT_EQ(tfog2.rows[ri].cells[c], tfog.rows[ri].cells[c]);
                }
            }

            // Spectator in All Vision sees full stats for all colonies even when fog_of_war_enabled is set.
            hud_3d::ReplayDockState spec_all{};
            spec_all.visible = true;
            spec_all.roster_mask = 0x0Fu;
            spec_all.vision_seat = kReplayVisionAll;
            const hud_3d::ScorePopoverLayout tall = hud_3d::compute_score_popover_layout(
                rec, hud3d.layout(), wfog, rp, hud3d.custom_team_colors(), spec_all);
            ASSERT_FALSE(tall.fog_masked);
            ASSERT_EQ(tall.rows[3].cells[1], std::string("8"));
            ASSERT_EQ(tall.rows[5].cells[1], std::string("12"));

            // Spectator locked to seat 2 Fog POV sees team 2 (seats 2 & 3) and masks team 1 (seats 0 & 1).
            hud_3d::ReplayDockState spec_p2 = spec_all;
            spec_p2.vision_seat = 2;
            const hud_3d::ScorePopoverLayout tp2 = hud_3d::compute_score_popover_layout(
                rec, hud3d.layout(), wfog, rp, hud3d.custom_team_colors(), spec_p2);
            ASSERT_TRUE(tp2.fog_masked);
            ASSERT_TRUE(tp2.rows[0].stats_masked);
            ASSERT_TRUE(tp2.rows[1].stats_masked);
            ASSERT_TRUE(tp2.rows[2].stats_masked);
            ASSERT_FALSE(tp2.rows[3].stats_masked);
            ASSERT_FALSE(tp2.rows[4].stats_masked);
            ASSERT_FALSE(tp2.rows[5].stats_masked);
            ASSERT_EQ(tp2.rows[3].cells[1], std::string("8"));
            ASSERT_EQ(tp2.rows[0].cells[1], std::string("-"));

            // 187 with Fog of War keeps public 187 kill score (col 0 = K) visible and masks D/ANTS/HATCH/BOMB/FIRE.
            ants::sim::WorldState wfog187 = wfog;
            wfog187.game_mode = ants::sim::GameMode::Kills187;
            wfog187.player_scores = {18, 18, 12, 12};
            wfog187.player_individual_scores = {11, 7, 8, 4};
            const hud_3d::ScorePopoverLayout tfog187 = hud_3d::compute_score_popover_layout(
                rec, hud3d.layout(), wfog187, rp, hud3d.custom_team_colors(), hud3d.replay_dock_state());
            ASSERT_TRUE(tfog187.fog_masked);
            ASSERT_EQ(tfog187.rows[3].cells[0], std::string("8"));
            ASSERT_EQ(tfog187.rows[5].cells[0], std::string("12"));
            for (size_t c = 1u; c < static_cast<size_t>(tfog187.column_count); ++c) {
                ASSERT_EQ(tfog187.rows[3].cells[c], std::string("-"));
                ASSERT_EQ(tfog187.rows[5].cells[c], std::string("-"));
            }
        }

        // Responsive geometry & strictly zero-overlap verification across real CSS/window viewports:
        //   - Default 4:3 desktop (logical 640x480 inside 1092x819 CSS canvas) AND classic 640x480 show ALL 7 columns!
        //   - 420x844 mobile portrait (logical 960x540 strip inside 420 CSS px) collapses cleanly to 4 columns with readable phone typography!
        struct ViewportCase {
            int32_t logical_w;
            int32_t logical_h;
            int32_t css_w;
            uint8_t expected_cols_std;
            uint8_t expected_cols_187;
            FontSize expected_cell_font;
            FontSize expected_header_font;
        };
        const std::array<ViewportCase, 9> viewports = {{
            {1920, 1080, 1920, 7u, 6u, FontSize::Px12, FontSize::Px10},
            {1280,  720, 1280, 7u, 6u, FontSize::Px12, FontSize::Px10},
            { 960,  540, 1440, 7u, 6u, FontSize::Px12, FontSize::Px10},
            { 640,  480, 1092, 7u, 6u, FontSize::Px12, FontSize::Px10},  // Default 4:3 desktop (1440x900 / 1092x819 canvas)
            { 640,  480,    0, 7u, 6u, FontSize::Px12, FontSize::Px10},  // Classic 640x480 logical desktop (fallback css_w=0)
            { 960,  540,  560, 5u, 4u, FontSize::Px12, FontSize::Px10},  // Narrow split-screen / tablet
            { 960,  540,  420, 4u, 3u, FontSize::Px18, FontSize::Px14},  // 420x844 mobile portrait (16:9 strip, DPR=2)
            { 640,  480,  420, 4u, 3u, FontSize::Px14, FontSize::Px12},  // 420px mobile portrait on 4:3 canvas
            { 320,  480,  320, 4u, 3u, FontSize::Px12, FontSize::Px10},  // Ultra-narrow native logical canvas
        }};
        std::array<std::string, 4> extreme_names = {
            "[CLAN] MaximilianTheGreatConqueror",
            "[PRO] CommanderSarahNorthernRidge",
            "[APEX] TacticalAlex",
            "[BOT] Hyperion"
        };
        ants::sim::WorldState wbig = w;
        wbig.player_scores = {999999, 999999, 888888, 888888};
        wbig.player_individual_scores = {555555, 444444, 444444, 444444};
        wbig.player_stats[0].enemy_killed = 999u;
        wbig.player_stats[0].friendly_lost = 888u;
        rp.team_names = &extreme_names;

        for (const ViewportCase& vp : viewports) {
            hud_3d::Layout lay = hud_3d::Layout::compute(
                ScreenLayout::full_bleed_size(vp.logical_w, vp.logical_h), 60, 60, true, false, false, false, false,
                &wbig.player_alliances, 0x0Fu, 0u, &wbig.player_alliance_masks, false);
            lay.canvas = LayoutRect{0, 0, vp.logical_w, vp.logical_h};
            rp.viewport_css_w = vp.css_w;

            for (bool mode187 : {false, true}) {
                wbig.game_mode = mode187 ? ants::sim::GameMode::Kills187 : ants::sim::GameMode::HighestScore;
                const hud_3d::ScorePopoverLayout pl = hud_3d::compute_score_popover_layout(
                    rec, lay, wbig, rp, hud3d.custom_team_colors(), hud3d.replay_dock_state());
                ASSERT_EQ(pl.column_count, mode187 ? vp.expected_cols_187 : vp.expected_cols_std);
                ASSERT_EQ(static_cast<int>(pl.cell_font), static_cast<int>(vp.expected_cell_font));
                ASSERT_EQ(static_cast<int>(pl.header_font), static_cast<int>(vp.expected_header_font));
                ASSERT_GE(pl.card.x, 6);
                ASSERT_LE(pl.card.right(), vp.logical_w - 6);
                ASSERT_GE(pl.card.y, lay.top_bar.bottom() + 6);
                ASSERT_LT(pl.card.bottom(), lay.minimap_frame.y);
                ASSERT_GT(pl.name_max_w, 35);
                const int32_t col0_left = pl.columns[0].right_x - pl.columns[0].width;
                ASSERT_LT(pl.name_x + pl.name_max_w, col0_left);
                ASSERT_GT(pl.primary_divider_x, pl.columns[0].right_x);
                ASSERT_LT(pl.primary_divider_x, pl.columns[1].right_x - pl.columns[1].width);
                for (size_t c = 0u; c + 1u < static_cast<size_t>(pl.column_count); ++c) {
                    const int32_t next_left = pl.columns[c + 1u].right_x - pl.columns[c + 1u].width;
                    ASSERT_LT(pl.columns[c].right_x, next_left);
                    ASSERT_GT(pl.columns[c].width, 0);
                }
            }
        }

        // Explicit rendered regression checks:
        // (a) Default 4:3 desktop (640x480 logical, 1092px CSS canvas) renders ALL 7 headers including HATCH, BOMB, FIRE.
        {
            hud_3d::Layout lay43 = hud_3d::Layout::compute(
                ScreenLayout::full_bleed_size(640, 480), 60, 60, true, false, false, false, false,
                &w.player_alliances, 0x0Fu, 0u, &w.player_alliance_masks, false);
            rp.team_names = &names;
            rp.viewport_css_w = 1092;
            rec.clear();
            hud_3d::draw_score_popover(rec, lay43, w, rp, hud3d.custom_team_colors(), hud3d.replay_dock_state(), -1);
            ASSERT_TRUE(rec.has_text("SCORECARD"));
            ASSERT_TRUE(rec.has_text("PTS"));
            ASSERT_TRUE(rec.has_text("K"));
            ASSERT_TRUE(rec.has_text("D"));
            ASSERT_TRUE(rec.has_text("ANTS"));
            ASSERT_TRUE(rec.has_text("HATCH"));
            ASSERT_TRUE(rec.has_text("BOMB"));
            ASSERT_TRUE(rec.has_text("FIRE"));
        }
        // (b) 420x844 mobile portrait (960x540 logical strip, 420px CSS) renders ONLY PTS | K | D | ANTS (omits HATCH/H/BOMB/FIRE).
        {
            hud_3d::Layout lay_mob = hud_3d::Layout::compute(
                ScreenLayout::full_bleed_size(960, 540), 60, 60, true, false, false, false, false,
                &w.player_alliances, 0x0Fu, 0u, &w.player_alliance_masks, false);
            rp.team_names = &names;
            rp.viewport_css_w = 420;
            rec.clear();
            hud_3d::draw_score_popover(rec, lay_mob, w, rp, hud3d.custom_team_colors(), hud3d.replay_dock_state(), -1);
            ASSERT_TRUE(rec.has_text("SCORECARD"));
            ASSERT_TRUE(rec.has_text("PTS"));
            ASSERT_TRUE(rec.has_text("K"));
            ASSERT_TRUE(rec.has_text("D"));
            ASSERT_TRUE(rec.has_text("ANTS"));
            ASSERT_FALSE(rec.has_text("HATCH"));
            ASSERT_FALSE(rec.has_text("H"));
            ASSERT_FALSE(rec.has_text("BOMB"));
            ASSERT_FALSE(rec.has_text("FIRE"));
        }
        rp.viewport_css_w = 0;

        // 3v1 allied grouping sums all 3 allied seats on the Team row.
        {
            ants::sim::WorldState w3 = w;
            w3.player_alliances = {1u, 0u, 0u, 4u};
            w3.player_alliance_masks = {0x06u, 0x05u, 0x03u, 0x00u};
            w3.player_scores = {2130, 2130, 2130, 380};
            w3.player_individual_scores = {920, 600, 610, 380};
            hud3d.sync_world(hd, w3, 0u, 0u, {}, -1, true, false, 60, 60, 0x0Fu);
            const hud_3d::ScorePopoverLayout t3 = hud_3d::compute_score_popover_layout(
                rec, hud3d.layout(), w3, rp, hud3d.custom_team_colors(), hud3d.replay_dock_state());
            ASSERT_EQ(t3.rows.size(), 5u);
            ASSERT_TRUE(t3.rows[3].is_team_total);
            ASSERT_EQ(t3.rows[3].cells[0], std::string("2130"));
            ASSERT_EQ(t3.rows[3].cells[1], std::string("26"));
            ASSERT_EQ(t3.rows[3].cells[2], std::string("17"));
            ASSERT_EQ(t3.rows[3].cells[3], std::string("9"));
            ASSERT_EQ(t3.rows[3].cells[4], std::string("9"));
            ASSERT_EQ(t3.rows[3].cells[5], std::string("10"));
            ASSERT_EQ(t3.rows[3].cells[6], std::string("9"));
        }

        // End-to-end live SimulationEngine check: live hatch & initial living ant count flow cleanly to Tab scorecard.
        {
            ants::sim::SimulationEngine live_sim;
            live_sim.init(treasure, 91u);
            live_sim.set_player_score(0u, 400);
            ASSERT_TRUE(live_sim.hatch_ant(0u, ants::sim::AntType::Worker));
            for (int t = 0; t < 4; ++t) live_sim.tick();
            const auto& ws = live_sim.get_world_state();
            hud3d.sync_world(hd, ws, 0u, 0u, {}, -1, true, false,
                             static_cast<int32_t>(ws.width), static_cast<int32_t>(ws.height), 0x0Fu);
            hud3d.set_score_tab_held(true);
            rp.team_names = &names;
            const hud_3d::ScorePopoverLayout live_tbl = hud_3d::compute_score_popover_layout(
                rec, hud3d.layout(), ws, rp, hud3d.custom_team_colors(), hud3d.replay_dock_state());
            ASSERT_EQ(live_tbl.rows.size(), 4u);
            ASSERT_EQ(live_tbl.rows[0].cells[0], std::to_string(ws.player_individual_scores[0]));
            ASSERT_EQ(live_tbl.rows[0].cells[4], std::string("1"));
            ASSERT_GT(live_tbl.rows[0].values[3], 0);
            rec.clear();
            hud3d.render(rec, ws, rp, {});
            ASSERT_TRUE(rec.has_text("SCORECARD"));
            ASSERT_TRUE(rec.has_text("HATCH"));
        }
    });

    *g_sc_tests += g_test_count;
    *g_sc_asserts += g_assert_count;
    *g_sc_failures += g_test_failures;
}
