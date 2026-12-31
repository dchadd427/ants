// Unit & live SDL2 OpenGL 3.3 Core verification for the 3D Scorecard & Match Stats redesign (REAL live .glb models only):
//   - Zero 1998 sprite reuse in 3D Scorecard mode
//   - Exhaustive layout containment & non-overlap checks across 4:3, 16:9, 21:9 & all 6 variations
//   - Full interaction & callback coverage (on_quit, on_back_to_room, on_back_to_hub, on_watch, All stats <-> Back)
//   - Ties, quitters, 250 ms waiting phase, allied teams, 187 mode, and live OpenGL .glb screenshot capture.

#include "ants_app/application.hpp"
#include "ants_app/gl_api.hpp"
#include "ants_app/match_report.hpp"
#include "ants_app/render3d/renderer_3d.hpp"
#include "ants_app/renderer.hpp"
#include "ants_app/scorecard.hpp"
#include "ants_app/scorecard_3d.hpp"
#include "ants_app/potg_overlay_3d.hpp"
#include "ants_assets/asset_archive.hpp"
#include "ants_assets/lvl_parser.hpp"
#include "ants_sim/sim_engine.hpp"
#include "ants_test_paths.hpp"
#include "test_assert.hpp"

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <iostream>
#include <string>
#include <vector>

namespace {

int g_test_count = 0;
int g_test_failures = 0;
int g_assert_count = 0;

template <typename Fn>
void run_test_case(const char* name, Fn&& fn) {
    ++g_test_count;
    const int before = g_test_failures;
    std::cout << "  [RUN ] " << name << " ... " << std::flush;
    fn();
    if (g_test_failures == before) {
        std::cout << "PASS\n";
    }
}

using ants::app::IRenderer;
using ants::app::LayoutRect;
using ants::app::MatchReport;
using ants::app::ScorecardModal;
namespace ui3d = ants::app::ui_3d;
namespace r3d = ants::app::render3d;

bool is_dummy_driver_env() {
    const char* drv = std::getenv("SDL_VIDEODRIVER");
    return drv != nullptr && std::strcmp(drv, "dummy") == 0;
}

bool inside(const LayoutRect& r, int32_t w, int32_t h) noexcept {
    return r.w > 0 && r.h > 0 && r.x >= 0 && r.y >= 0 && r.right() <= w && r.bottom() <= h;
}

bool contains(const LayoutRect& outer, const LayoutRect& inner) noexcept {
    return inner.w > 0 && inner.h > 0 &&
           inner.x >= outer.x && inner.y >= outer.y &&
           inner.right() <= outer.right() && inner.bottom() <= outer.bottom();
}

bool overlaps(const LayoutRect& a, const LayoutRect& b) noexcept {
    if (a.w <= 0 || a.h <= 0 || b.w <= 0 || b.h <= 0) return false;
    return a.x < b.right() && b.x < a.right() && a.y < b.bottom() && b.y < a.bottom();
}

/// Recording IRenderer verifying zero 1998 sprite draws and capturing every 3D podium & portrait request.
class RecordingScorecardRenderer final : public IRenderer {
public:
    int sprite_draws{0};
    int png_draws{0};
    int rect_fills{0};
    std::vector<std::string> texts;
    std::vector<std::string> fg_texts;
    std::vector<r3d::PodiumStageParams> stages;
    std::vector<r3d::AntPortraitRequest> portraits;

    void draw_sprite(uint32_t, int32_t, int32_t, bool) override { ++sprite_draws; }
    void draw_named_sprite(const std::string&, int32_t, int32_t, bool) override { ++sprite_draws; }
    void draw_sprite_region(uint32_t, int32_t, int32_t, int32_t, int32_t, int32_t, int32_t, int32_t, int32_t) override { ++sprite_draws; }
    bool draw_png_file(const std::string&, int32_t, int32_t, int32_t, int32_t, int32_t, int32_t, int32_t, int32_t) override {
        ++png_draws;
        return true;
    }
    void fill_rect(int32_t, int32_t, int32_t, int32_t, ants::assets::ColorRGBA) override { ++rect_fills; }
    void draw_rect(int32_t, int32_t, int32_t, int32_t, ants::assets::ColorRGBA) override {}
    static bool is_shadow(ants::assets::ColorRGBA col) noexcept {
        return col.r == 4 && col.g == 8 && col.b == 12 && col.a == 195;
    }
    void draw_text(const std::string& text, int32_t, int32_t, ants::assets::ColorRGBA col) override {
        texts.push_back(text);
        if (!is_shadow(col)) fg_texts.push_back(text);
    }
    void draw_text(const std::string& text, int32_t, int32_t, ants::assets::ColorRGBA col, ants::app::FontSize) override {
        texts.push_back(text);
        if (!is_shadow(col)) fg_texts.push_back(text);
    }
    void draw_text_squeezed(const std::string& text, int32_t, int32_t, ants::assets::ColorRGBA col, ants::app::FontSize, int32_t) override {
        texts.push_back(text);
        if (!is_shadow(col)) fg_texts.push_back(text);
    }
    void set_hud_team(uint8_t) override {}

    bool render_3d_podium_stage(const r3d::PodiumStageParams& params) override {
        stages.push_back(params);
        return true;
    }
    bool render_3d_ant_portraits(const std::vector<r3d::AntPortraitRequest>& requests) override {
        portraits.insert(portraits.end(), requests.begin(), requests.end());
        return true;
    }

    bool has_substr(const std::string& needle) const {
        for (const auto& t : texts) {
            if (t.find(needle) != std::string::npos) return true;
        }
        return false;
    }
    size_t count_exact(const std::string& needle) const {
        size_t n = 0u;
        for (const auto& t : fg_texts) {
            if (t == needle) ++n;
        }
        return n;
    }
    void clear() {
        sprite_draws = png_draws = rect_fills = 0;
        texts.clear();
        fg_texts.clear();
        stages.clear();
        portraits.clear();
    }
};

ants::sim::MatchResult make_solo_result() {
    ants::sim::MatchResult mr{};
    mr.is_over = true;
    mr.present_mask = 0x0Fu;
    mr.stats[0] = {1840, 11, 27, 9, 9, 0, 0, 0, 0, 0, 0, 0};
    mr.stats[1] = {1420, 16, 19, 7, 7, 0, 0, 0, 0, 0, 0, 0};
    mr.stats[2] = {1090, 19, 14, 6, 6, 0, 0, 0, 0, 0, 0, 0};
    mr.stats[3] = {640,  22,  9, 4, 4, 0, 0, 0, 0, 0, 0, 0};
    for (size_t i = 0; i < 4; ++i) mr.final_scores[i] = mr.stats[i].score;
    mr.decide_winners();
    return mr;
}

ants::sim::MatchResult make_allied_result() {
    ants::sim::MatchResult mr = make_solo_result();
    mr.ally = {2, 3, 0, 1};  // Green & Blue vs Red & Black
    mr.stats[0] = {1260, 8,  18, 6, 6, 0, 0, 0, 0, 0, 0, 0};
    mr.stats[2] = {1140, 7,  16, 5, 5, 0, 0, 0, 0, 0, 0, 0};
    mr.stats[1] = {960,  15, 11, 5, 5, 0, 0, 0, 0, 0, 0, 0};
    mr.stats[3] = {810,  14, 10, 4, 4, 0, 0, 0, 0, 0, 0, 0};
    mr.decide_winners();
    return mr;
}

ants::sim::MatchResult make_187_result() {
    ants::sim::MatchResult mr{};
    mr.is_over = true;
    mr.present_mask = 0x0Fu;
    mr.standing = 2;  // Blue is last colony standing
    mr.ants_left = {0, 0, 7, 0};
    mr.stats[0] = {18, 22, 18, 0, 0, 0, 0, 0, 0, 0, 0, 0};
    mr.stats[1] = {15, 20, 15, 0, 0, 0, 0, 0, 0, 0, 0, 0};
    mr.stats[2] = {24, 11, 24, 0, 0, 0, 0, 0, 0, 0, 0, 0};
    mr.stats[3] = {9,  19,  9, 0, 0, 0, 0, 0, 0, 0, 0, 0};
    mr.decide_winners();
    return mr;
}

MatchReport make_full_report(bool is_187, uint8_t winner_seat = 0) {
    MatchReport rep{};
    rep.ok = true;
    rep.turns = 15200u;  // 12:40
    rep.roster = 0x0Fu;
    rep.winners = static_cast<uint8_t>(1u << (winner_seat & 3u));
    rep.damage_done = {685, 520, 610, 310};
    rep.damage_taken = {410, 595, 480, 640};
    rep.food_trips = {24, 19, 16, 11};
    rep.food_points = {1480, 1120, 940, 590};
    rep.bombs_set = {6, 9, 4, 2};
    rep.fires_lit = {4, 3, 7, 5};
    rep.raids = {5, 2, 4, 1};
    rep.loot = {250, 80, 190, 40};
    rep.raids_home = {4, 1, 3, 1};
    rep.loot_home = {200, 50, 150, 40};

    rep.mvp = {true, winner_seat, 620, 0};
    rep.first_blood = {true, 1, 1, 1680u};  // at 1:24
    if (is_187) {
        rep.last_stand = {true, 0, 0, 11400u};  // at 9:30
    } else {
        rep.top_thief = {true, 2, 3, 0};
    }
    rep.play.present = true;
    rep.play.seat = winner_seat;
    rep.play.kills = 4;
    rep.play.points = 122;
    rep.play.seconds = 2;
    rep.play.bonuses = MatchReport::kMultiBurst | MatchReport::kWipedGroup | MatchReport::kClutchSwing;
    rep.play.turn = 8400u;  // 7:00
    rep.play.tile_x = 32;
    rep.play.tile_y = 28;
    return rep;
}

MatchReport make_heist_report(uint8_t winner_seat = 0) {
    MatchReport rep = make_full_report(false, winner_seat);
    rep.play = MatchReport::Play{};
    rep.play.present = true;
    rep.play.seat = 2;  // Azure
    rep.play.kills = 0;
    rep.play.loot_stolen = 1250;
    rep.play.raids = 3;
    rep.play.points = 126;
    rep.play.seconds = 4;
    rep.play.bonuses = MatchReport::kBigHeist | MatchReport::kClutchSwing;
    rep.play.turn = 11200u;  // 9:20
    rep.play.tile_x = 24;
    rep.play.tile_y = 18;
    return rep;
}

void click_center(ScorecardModal& modal, const LayoutRect& r) {
    const int32_t cx = r.x + r.w / 2;
    const int32_t cy = r.y + r.h / 2;
    modal.handle_mouse_motion(cx, cy);
    modal.handle_mouse_down(cx, cy);
    modal.handle_mouse_up(cx, cy);
}

void verify_non_blank_frame(const char* label) {
    int32_t vp[4]{0, 0, 0, 0};
    ants::gl::get_integerv(0x0BA2u /* GL_VIEWPORT */, vp);
    const int32_t w = std::max(1, vp[2]);
    const int32_t h = std::max(1, vp[3]);
    std::vector<uint8_t> rgba(static_cast<size_t>(w) * static_cast<size_t>(h) * 4u, 0u);
    ants::gl::read_pixels(vp[0], vp[1], w, h, ants::gl::kRgba, ants::gl::kUnsignedByte, rgba.data());

    uint64_t sum = 0u;
    int32_t min_luma = 255;
    int32_t max_luma = 0;
    for (size_t i = 0; i + 3 < rgba.size(); i += 16u) {
        const int32_t luma = (static_cast<int32_t>(rgba[i]) + static_cast<int32_t>(rgba[i + 1]) + static_cast<int32_t>(rgba[i + 2])) / 3;
        sum += static_cast<uint64_t>(luma);
        min_luma = std::min(min_luma, luma);
        max_luma = std::max(max_luma, luma);
    }
    if (sum == 0u || (max_luma - min_luma) < 30) {
        std::cerr << "[FAIL] " << label << " produced blank/flat frame (min=" << min_luma << ", max=" << max_luma << ")\n";
        ++g_test_failures;
    }
}

}  // namespace

int main(int argc, char* argv[]) {
    bool require_gl = false;
    std::string dump_dir;
    for (int i = 1; i < argc; ++i) {
        if (std::strcmp(argv[i], "--require-gl") == 0) {
            require_gl = true;
        } else if ((std::strcmp(argv[i], "--dump-dir") == 0 || std::strcmp(argv[i], "--capture-dir") == 0) && i + 1 < argc) {
            dump_dir = argv[++i];
        }
    }

    std::cout << "=== test_scorecard_3d ===\n";

    // 1. Exhaustive layout containment & non-overlap sweep across aspect ratios and all variations
    TEST_CASE("3D Scorecard layout has zero overlap and full containment across 4:3, 16:9, 21:9, and all 6 variations") {
        const std::array<std::pair<int32_t, int32_t>, 4> sizes = {{
            {640, 480}, {960, 540}, {1280, 720}, {1260, 540}
        }};
        for (const auto& [cw, ch] : sizes) {
            for (const bool waiting : {false, true}) {
                for (const bool stats_page : {false, true}) {
                    if (waiting && stats_page) continue;
                    for (const bool room_choice : {false, true}) {
                        for (const bool allied : {false, true}) {
                            for (const bool is_187 : {false, true}) {
                                ui3d::Scorecard3DLayoutInput in{};
                                in.canvas_w = cw;
                                in.canvas_h = ch;
                                in.row_count = allied ? 2u : 4u;
                                in.winner_allied = allied;
                                in.other_allied = {allied, false, false};
                                in.seat_count = 4u;
                                in.waiting = waiting;
                                in.stats_page = stats_page;
                                in.report_ok = !waiting;
                                in.play_present = !waiting;
                                in.watch_available = !waiting;
                                in.is_187 = is_187;
                                in.room_choice = room_choice;

                                const ui3d::Scorecard3DLayout l = ui3d::compute_scorecard_3d_layout(in);
                                ASSERT_TRUE(inside(l.leave_btn, cw, ch));
                                ASSERT_EQ(l.hub_btn.w, 0);
                                ASSERT_EQ(l.hub_btn.h, 0);
                                if (!waiting && in.report_ok) {
                                    ASSERT_TRUE(inside(l.link_btn, cw, ch));
                                    ASSERT_FALSE(overlaps(l.link_btn, l.leave_btn));
                                    ASSERT_FALSE(overlaps(l.header_box, l.link_btn));
                                }
                                ASSERT_FALSE(overlaps(l.header_box, l.leave_btn));

                                if (waiting) {
                                    ASSERT_TRUE(inside(l.waiting_card, cw, ch));
                                    ASSERT_FALSE(overlaps(l.waiting_card, l.leave_btn));
                                } else if (stats_page) {
                                    ASSERT_TRUE(inside(l.stats_table, cw, ch));
                                    ASSERT_TRUE(l.has_honors);
                                    ASSERT_TRUE(l.has_play);
                                    ASSERT_TRUE(inside(l.play_card, cw, ch));
                                    ASSERT_FALSE(overlaps(l.stats_table, l.play_card));
                                    ASSERT_TRUE(contains(l.play_card, l.play_portrait));
                                    ASSERT_TRUE(contains(l.play_card, l.watch_btn));
                                    ASSERT_FALSE(overlaps(l.play_portrait, l.watch_btn));
                                    for (size_t i = 0; i < 3; ++i) {
                                        ASSERT_TRUE(inside(l.honor_cards[i], cw, ch));
                                        ASSERT_TRUE(contains(l.honor_cards[i], l.honor_portraits[i]));
                                        ASSERT_FALSE(overlaps(l.honor_cards[i], l.stats_table));
                                        ASSERT_FALSE(overlaps(l.honor_cards[i], l.play_card));
                                        if (i > 0) ASSERT_FALSE(overlaps(l.honor_cards[i - 1], l.honor_cards[i]));
                                    }
                                    for (size_t q = 0; q < l.stats_row_count; ++q) {
                                        ASSERT_TRUE(contains(l.stats_table, l.stats_rows[q].row_box));
                                        ASSERT_TRUE(contains(l.stats_rows[q].row_box, l.stats_rows[q].portrait));
                                    }
                                } else {
                                    ASSERT_TRUE(inside(l.winner_card, cw, ch));
                                    ASSERT_TRUE(contains(l.winner_card, l.winner_portrait_a));
                                    if (allied) {
                                        ASSERT_TRUE(contains(l.winner_card, l.winner_portrait_b));
                                        ASSERT_FALSE(overlaps(l.winner_portrait_a, l.winner_portrait_b));
                                    }
                                    ASSERT_TRUE(inside(l.others_panel, cw, ch));
                                    ASSERT_FALSE(overlaps(l.winner_card, l.others_panel));
                                    ASSERT_TRUE(inside(l.stage_window, cw, ch));
                                    ASSERT_FALSE(overlaps(l.stage_window, l.winner_card));
                                    ASSERT_FALSE(overlaps(l.stage_window, l.others_panel));
                                    ASSERT_FALSE(overlaps(l.stage_window, l.honor_cards[0]));
                                    for (size_t i = 0; i < l.other_count; ++i) {
                                        ASSERT_TRUE(contains(l.others_panel, l.others[i].row_box));
                                        ASSERT_TRUE(contains(l.others[i].row_box, l.others[i].portrait_a));
                                        if (allied && i == 0) {
                                            ASSERT_TRUE(contains(l.others[i].row_box, l.others[i].portrait_b));
                                            ASSERT_FALSE(overlaps(l.others[i].portrait_a, l.others[i].portrait_b));
                                        }
                                    }
                                    ASSERT_TRUE(l.has_honors);
                                    ASSERT_TRUE(l.has_play);
                                    ASSERT_TRUE(contains(l.play_card, l.watch_btn));
                                    ASSERT_FALSE(overlaps(l.play_card, l.honor_cards[0]));
                                }
                            }
                        }
                    }
                }
            }
        }
    } TEST_END();

    // 2. All 6 Variations + Zero 1998 sprite reuse + Callbacks (Headless RecordingRenderer)
    TEST_CASE("All 6 variations render zero 1998 sprites, emit live 3D stage/portraits, and trigger all callbacks") {
        ants::assets::AssetArchive dummy_archive;
        RecordingScorecardRenderer rec;

        // 2a. Waiting phase (250 ms) + local Leave callback
        ScorecardModal sc;
        sc.set_mode_3d(true);
        sc.set_screen(960, 540, 1.0);
        sc.set_player_names({"Commander", "Red Fang", "Azure", "Obsidian"});
        sc.set_report(make_full_report(false, 0));
        sc.set_watch_available(true);

        int quit_hits = 0, room_hits = 0, hub_hits = 0, watch_hits = 0;
        uint32_t watch_turn_got = 0;
        int32_t watch_tx_got = 0, watch_ty_got = 0;
        sc.set_on_quit([&]() { ++quit_hits; });
        sc.set_on_back_to_room([&]() { ++room_hits; });
        sc.set_on_back_to_hub([&]() { ++hub_hits; });
        sc.set_on_watch([&](uint32_t t, int32_t x, int32_t y) {
            ++watch_hits;
            watch_turn_got = t;
            watch_tx_got = x;
            watch_ty_got = y;
        });

        sc.show(make_solo_result(), 0, ants::sim::GameMode::HighestScore);
        ASSERT_TRUE(sc.is_waiting());
        sc.update(0.10f);
        sc.render(rec, dummy_archive);
        ASSERT_EQ(rec.sprite_draws, 0);
        ASSERT_EQ(rec.png_draws, 0);
        ASSERT_EQ(rec.stages.size(), 1u);
        ASSERT_TRUE(rec.stages[0].waiting);
        ASSERT_TRUE(rec.has_substr("Tallying colony scores"));
        ASSERT_GT(sc.leave_rect().w, 0);
        click_center(sc, sc.leave_rect());
        ASSERT_EQ(quit_hits, 1);

        // 2b. Solo Victory (after 250 ms) -> portraits for #1, #2..#4, 3 Honors, Play of the Game
        rec.clear();
        sc.update(0.30f);
        ASSERT_FALSE(sc.is_waiting());
        sc.render(rec, dummy_archive);
        ASSERT_EQ(rec.sprite_draws, 0);
        ASSERT_EQ(rec.stages.size(), 1u);
        ASSERT_TRUE(rec.stages[0].victory);
        ASSERT_EQ(rec.stages[0].winner_team_a, uint8_t{0});
        ASSERT_EQ(rec.stages[0].winner_team_b, ants::sim::PLAYER_NEUTRAL);
        ASSERT_EQ(rec.portraits.size(), 8u);  // 1 winner + 3 others + 3 honors + 1 play
        ASSERT_TRUE(rec.has_substr("VICTORY!"));
        ASSERT_TRUE(rec.has_substr("quad kill in 2 secs"));
        ASSERT_TRUE(rec.has_substr("rapid multi-kill"));
        ASSERT_TRUE(rec.has_substr("wiped a group"));
        ASSERT_FALSE(rec.has_substr("0 kills"));
        ASSERT_EQ(rec.portraits.back().ant_type, ants::sim::AntType::Bomber);

        // Click Watch on Podium -> fires on_watch with exact coordinates
        ASSERT_GT(sc.watch_rect().w, 0);
        click_center(sc, sc.watch_rect());
        ASSERT_EQ(watch_hits, 1);
        ASSERT_EQ(watch_turn_got, make_full_report(false, 0).play.watch_turn());
        ASSERT_EQ(watch_tx_got, 32);
        ASSERT_EQ(watch_ty_got, 28);

        // Click "All stats" -> switches cleanly to Page::Stats, renders grouped table + Honors + Play + Watch
        ASSERT_GT(sc.link_rect().w, 0);
        click_center(sc, sc.link_rect());
        ASSERT_EQ(sc.page(), ScorecardModal::Page::Stats);
        rec.clear();
        sc.render(rec, dummy_archive);
        ASSERT_EQ(rec.sprite_draws, 0);
        ASSERT_TRUE(rec.has_substr("MATCH STATS"));
        ASSERT_TRUE(rec.has_substr("COMBAT"));
        ASSERT_TRUE(rec.has_substr("ECONOMY"));
        ASSERT_TRUE(rec.has_substr("SPECIALS"));
        ASSERT_EQ(rec.portraits.size(), 8u);  // 4 stats rows + 3 honors + 1 play

        // Click Watch on Stats page as well!
        click_center(sc, sc.watch_rect());
        ASSERT_EQ(watch_hits, 2);

        // Click "< Back to results" -> back to Podium
        click_center(sc, sc.link_rect());
        ASSERT_EQ(sc.page(), ScorecardModal::Page::Results);

        // 2c. Solo Defeat (viewer is seat 1, rank > 0)
        rec.clear();
        sc.show(make_solo_result(), 1, ants::sim::GameMode::HighestScore);
        sc.update(0.35f);
        sc.render(rec, dummy_archive);
        ASSERT_EQ(rec.stages.size(), 1u);
        ASSERT_FALSE(rec.stages[0].victory);
        ASSERT_TRUE(rec.has_substr("DEFEAT"));

        // 2d. Allied / Team Victory -> twin allied hills & squads on podium + dual portraits on rows
        rec.clear();
        sc.set_report(make_full_report(false, 0));
        sc.show(make_allied_result(), 0, ants::sim::GameMode::HighestScore);
        sc.update(0.35f);
        sc.render(rec, dummy_archive);
        ASSERT_EQ(rec.stages.size(), 1u);
        ASSERT_EQ(rec.stages[0].winner_team_a, uint8_t{0});
        ASSERT_EQ(rec.stages[0].winner_team_b, uint8_t{2});
        ASSERT_EQ(rec.portraits.size(), 8u);  // 2 winner + 2 other allied + 3 honors + 1 play

        // 2e. 187 Mode -> Kills/Lost/Left, last colony headline, Last Stand honor, 6-col Stats (no Economy)
        rec.clear();
        sc.set_report(make_full_report(true, 2));
        sc.show(make_187_result(), 2, ants::sim::GameMode::Kills187);
        sc.update(0.35f);
        sc.render(rec, dummy_archive);
        ASSERT_TRUE(rec.has_substr("last colony standing"));
        ASSERT_TRUE(rec.has_substr("LAST STAND"));
        ASSERT_FALSE(rec.has_substr("TOP THIEF"));
        sc.show_page_3d(ScorecardModal::Page::Stats);
        rec.clear();
        sc.render(rec, dummy_archive);
        ASSERT_TRUE(rec.has_substr("COMBAT"));
        ASSERT_TRUE(rec.has_substr("SPECIALS"));
        ASSERT_FALSE(rec.has_substr("ECONOMY"));

        // 2f. Ties + Quitters badges & Room Rematch callbacks
        ants::sim::MatchResult tie_quit = make_solo_result();
        tie_quit.stats[0].score = 1500;
        tie_quit.stats[1].score = 1500;
        tie_quit.quitter = 3;
        tie_quit.decide_winners();

        sc.set_room_choice(true);
        ASSERT_TRUE(sc.room_choice());
        sc.show(tie_quit, 0, ants::sim::GameMode::HighestScore);
        sc.update(0.35f);
        ASSERT_TRUE(ui3d::scorecard_row_is_tied(sc, 0));
        ASSERT_TRUE(ui3d::scorecard_row_is_tied(sc, 1));
        ASSERT_TRUE(ui3d::scorecard_row_is_quitter(sc, 3));

        rec.clear();
        sc.render(rec, dummy_archive);
        ASSERT_TRUE(rec.has_substr("TIE"));
        ASSERT_TRUE(rec.has_substr("LEFT"));
        ASSERT_TRUE(rec.has_substr("Back to Lobby"));
        ASSERT_FALSE(rec.has_substr("Back to Ants & Uncles"));
        ASSERT_EQ(sc.hub_rect().w, 0);

        click_center(sc, sc.leave_rect());
        ASSERT_EQ(room_hits, 1);
        ASSERT_EQ(hub_hits, 0);
        sc.leave();  // Hotkey Enter/C/Q/X goes back to room when room_choice is active
        ASSERT_EQ(room_hits, 2);

        // 2g. Custom post-match Back to Lobby labels on 3D Scorecard (optional secondary button for standalone local menu; omitted when hub_label is empty)
        sc.set_room_choice_labels("Back to Lobby", "Leave Game");
        ASSERT_EQ(sc.room_label(), "Back to Lobby");
        ASSERT_EQ(sc.hub_label(), "Leave Game");
        ASSERT_GT(sc.hub_rect().w, 0);
        rec.clear();
        sc.render(rec, dummy_archive);
        ASSERT_TRUE(rec.has_substr("Back to Lobby"));
        ASSERT_TRUE(rec.has_substr("Leave Game"));
        click_center(sc, sc.hub_rect());
        ASSERT_EQ(hub_hits, 1);
        sc.set_room_choice_labels("Back to Lobby", "");
        ASSERT_EQ(sc.hub_rect().w, 0);

        // 2h. Pure Thief Heist POTG & Combined Kill+Heist POTG render clean non-zero loot copy (never "0 kills") + Thief portrait
        sc.set_room_choice(false);
        sc.set_report(make_heist_report(0));
        sc.show(make_solo_result(), 0, ants::sim::GameMode::HighestScore);
        sc.update(0.35f);
        rec.clear();
        sc.render(rec, dummy_archive);
        ASSERT_EQ(rec.sprite_draws, 0);
        ASSERT_TRUE(rec.has_substr("stole 1,250 pts in 4 secs"));
        ASSERT_TRUE(rec.has_substr("3-Thief heist"));
        ASSERT_TRUE(rec.has_substr("clutch play"));
        ASSERT_FALSE(rec.has_substr("0 kills"));
        ASSERT_FALSE(rec.portraits.empty());
        ASSERT_EQ(rec.portraits.back().ant_type, ants::sim::AntType::Thief);

        MatchReport combo = make_heist_report(0);
        combo.play.kills = 2;
        combo.play.loot_stolen = 450;
        combo.play.raids = 2;
        combo.play.seconds = 5;
        combo.play.bonuses = MatchReport::kBigHeist;
        sc.set_report(combo);
        rec.clear();
        sc.render(rec, dummy_archive);
        ASSERT_TRUE(rec.has_substr("2 kills & stole 450 pts"));
        ASSERT_TRUE(rec.has_substr("2-Thief heist"));
        ASSERT_FALSE(rec.has_substr("0 kills"));
        ASSERT_FALSE(rec.has_substr("450..."));
        ASSERT_EQ(rec.portraits.back().ant_type, ants::sim::AntType::Thief);
    } TEST_END();

    // 2i. Standard competition ranking for tied rows on the 3D Scorecard (Issue #222)
    TEST_CASE("Tied colonies share competition rank (#3/#3, #1/#1/#3/#4, #1/#2/#2/#4, #1/#1/#1/#1) while quitters & 187 last-standing stay distinct") {
        ants::assets::AssetArchive dummy_archive;
        RecordingScorecardRenderer rec;

        auto show_scores = [&](ScorecardModal& sc,
                               std::array<int32_t, 4> scores,
                               uint8_t local_seat = 0u,
                               uint16_t quitter = ants::sim::NO_QUITTER,
                               ants::sim::GameMode mode = ants::sim::GameMode::HighestScore,
                               uint8_t standing = ants::sim::PLAYER_NEUTRAL) {
            ants::sim::MatchResult mr{};
            mr.is_over = true;
            mr.present_mask = 0x0Fu;
            mr.quitter = quitter;
            mr.standing = standing;
            for (size_t i = 0; i < 4; ++i) {
                mr.stats[i].score = scores[i];
                mr.stats[i].enemy_killed = static_cast<uint32_t>(std::max(0, scores[i]));
                mr.final_scores[i] = scores[i];
                if (standing == static_cast<uint8_t>(i)) mr.ants_left[i] = 5u;
            }
            mr.decide_winners();
            sc.set_mode_3d(true);
            sc.set_screen(960, 540, 1.0);
            sc.set_player_names({"Green", "Red", "Blue", "Black"});
            sc.set_report(make_full_report(mode == ants::sim::GameMode::Kills187, 0u));
            sc.show(mr, local_seat, mode);
            sc.update(0.35f);
        };

        // Case 1: 1495 / 1430 / 1055 / 1055 -> #1, #2, #3, #3 (exact Issue #222 repro)
        {
            ScorecardModal sc;
            show_scores(sc, {1495, 1430, 1055, 1055}, 0u);
            ASSERT_EQ(ui3d::scorecard_row_rank(sc, 0u), 1u);
            ASSERT_EQ(ui3d::scorecard_row_rank(sc, 1u), 2u);
            ASSERT_EQ(ui3d::scorecard_row_rank(sc, 2u), 3u);
            ASSERT_EQ(ui3d::scorecard_row_rank(sc, 3u), 3u);
            ASSERT_FALSE(ui3d::scorecard_row_is_tied(sc, 0u));
            ASSERT_FALSE(ui3d::scorecard_row_is_tied(sc, 1u));
            ASSERT_TRUE(ui3d::scorecard_row_is_tied(sc, 2u));
            ASSERT_TRUE(ui3d::scorecard_row_is_tied(sc, 3u));

            rec.clear();
            sc.render(rec, dummy_archive);
            ASSERT_EQ(rec.count_exact("#2"), 1u);
            ASSERT_EQ(rec.count_exact("#3"), 2u);
            ASSERT_EQ(rec.count_exact("#4"), 0u);

            // Viewer tied for 3rd sees "You tied for 3rd." (not "You came 4th.") — even when placed at row index 3
            show_scores(sc, {1495, 1430, 1055, 1055}, 3u);
            const std::string sub_tied = ui3d::scorecard_subtitle(sc);
            ASSERT_TRUE(sub_tied.find("You tied for 3rd.") != std::string::npos);
            ASSERT_TRUE(sub_tied.find("4th") == std::string::npos);

            // Untied 3rd-place viewer still sees "You came 3rd."
            show_scores(sc, {1495, 1430, 1055, 900}, 2u);
            const std::string sub_solo = ui3d::scorecard_subtitle(sc);
            ASSERT_TRUE(sub_solo.find("You came 3rd.") != std::string::npos);
        }

        // Case 2: 1500 / 1500 / 1200 / 900 -> #1, #1, #3, #4 (2-way tie for 1st)
        {
            ScorecardModal sc;
            show_scores(sc, {1500, 1500, 1200, 900}, 0u);
            ASSERT_EQ(ui3d::scorecard_row_rank(sc, 0u), 1u);
            ASSERT_EQ(ui3d::scorecard_row_rank(sc, 1u), 1u);
            ASSERT_EQ(ui3d::scorecard_row_rank(sc, 2u), 3u);
            ASSERT_EQ(ui3d::scorecard_row_rank(sc, 3u), 4u);

            rec.clear();
            sc.render(rec, dummy_archive);
            ASSERT_EQ(rec.count_exact("#1"), 1u);  // row 1 in standings panel (#1 spotlight card uses "#1  MATCH WINNER")
            ASSERT_EQ(rec.count_exact("#2"), 0u);
            ASSERT_EQ(rec.count_exact("#3"), 1u);
            ASSERT_EQ(rec.count_exact("#4"), 1u);
        }

        // Case 3: 1500 / 1200 / 1200 / 900 -> #1, #2, #2, #4 (2-way tie for 2nd)
        {
            ScorecardModal sc;
            show_scores(sc, {1500, 1200, 1200, 900}, 0u);
            ASSERT_EQ(ui3d::scorecard_row_rank(sc, 0u), 1u);
            ASSERT_EQ(ui3d::scorecard_row_rank(sc, 1u), 2u);
            ASSERT_EQ(ui3d::scorecard_row_rank(sc, 2u), 2u);
            ASSERT_EQ(ui3d::scorecard_row_rank(sc, 3u), 4u);

            rec.clear();
            sc.render(rec, dummy_archive);
            ASSERT_EQ(rec.count_exact("#2"), 2u);
            ASSERT_EQ(rec.count_exact("#3"), 0u);
            ASSERT_EQ(rec.count_exact("#4"), 1u);
        }

        // Case 4: 1500 / 1500 / 1500 / 1500 -> #1, #1, #1, #1 (4-way tie)
        {
            ScorecardModal sc;
            show_scores(sc, {1500, 1500, 1500, 1500}, 0u);
            ASSERT_EQ(ui3d::scorecard_row_rank(sc, 0u), 1u);
            ASSERT_EQ(ui3d::scorecard_row_rank(sc, 1u), 1u);
            ASSERT_EQ(ui3d::scorecard_row_rank(sc, 2u), 1u);
            ASSERT_EQ(ui3d::scorecard_row_rank(sc, 3u), 1u);

            rec.clear();
            sc.render(rec, dummy_archive);
            ASSERT_EQ(rec.count_exact("#1"), 3u);
            ASSERT_EQ(rec.count_exact("#2"), 0u);
            ASSERT_EQ(rec.count_exact("#3"), 0u);
            ASSERT_EQ(rec.count_exact("#4"), 0u);
        }

        // Case 5: Quitter row with equal score does NOT tie with non-quitter -> #1, #2, #3, #4
        {
            ScorecardModal sc;
            show_scores(sc, {1495, 1430, 1055, 1055}, 0u, 3u);
            ASSERT_EQ(ui3d::scorecard_row_rank(sc, 0u), 1u);
            ASSERT_EQ(ui3d::scorecard_row_rank(sc, 1u), 2u);
            ASSERT_EQ(ui3d::scorecard_row_rank(sc, 2u), 3u);
            ASSERT_EQ(ui3d::scorecard_row_rank(sc, 3u), 4u);
            ASSERT_FALSE(ui3d::scorecard_row_is_tied(sc, 2u));
            ASSERT_FALSE(ui3d::scorecard_row_is_tied(sc, 3u));
            ASSERT_TRUE(ui3d::scorecard_row_is_quitter(sc, 3u));

            rec.clear();
            sc.render(rec, dummy_archive);
            ASSERT_EQ(rec.count_exact("#2"), 1u);
            ASSERT_EQ(rec.count_exact("#3"), 1u);
            ASSERT_EQ(rec.count_exact("#4"), 1u);
        }

        // Case 6: Mode 187 last-standing row never ties with non-standing rows of equal kills -> #1, #2, #2, #4
        {
            ScorecardModal sc;
            show_scores(sc, {18, 18, 18, 9}, 2u, ants::sim::NO_QUITTER, ants::sim::GameMode::Kills187, 2u);
            ASSERT_EQ(ui3d::scorecard_row_rank(sc, 0u), 1u);
            ASSERT_EQ(ui3d::scorecard_row_rank(sc, 1u), 2u);
            ASSERT_EQ(ui3d::scorecard_row_rank(sc, 2u), 2u);
            ASSERT_EQ(ui3d::scorecard_row_rank(sc, 3u), 4u);
            ASSERT_FALSE(ui3d::scorecard_row_is_tied(sc, 0u));
            ASSERT_TRUE(ui3d::scorecard_row_is_tied(sc, 1u));
            ASSERT_TRUE(ui3d::scorecard_row_is_tied(sc, 2u));
            ASSERT_FALSE(ui3d::scorecard_row_is_tied(sc, 3u));
        }
    } TEST_END();

    // 3. Live OpenGL 3.3 Core Visual Verification & 6 Screenshot Captures using REAL .glb models
    TEST_CASE("Live OpenGL 3D Scorecard renders REAL .glb anthills & ant portraits with zero GL errors") {
        if (!require_gl && is_dummy_driver_env()) {
            std::cout << "(skipped GL under SDL_VIDEODRIVER=dummy) ";
            return;
        }
        if (SDL_Init(SDL_INIT_VIDEO) != 0) {
            if (require_gl) {
                ASSERT_TRUE(false);
            }
            std::cout << "(SDL_Init failed: " << SDL_GetError() << ") ";
            return;
        }

        ants::app::Gl2dBackend::configure_gl_attributes();
        SDL_Window* win = SDL_CreateWindow("test_scorecard_3d",
                                           SDL_WINDOWPOS_UNDEFINED, SDL_WINDOWPOS_UNDEFINED,
                                           1280, 720,
                                           SDL_WINDOW_OPENGL | SDL_WINDOW_HIDDEN);
        if (!win) {
            SDL_Quit();
            if (require_gl) ASSERT_TRUE(false);
            return;
        }

        ants::assets::AssetArchive archive;
        ASSERT_TRUE(archive.load_metadata_file(std::string(ANTS_SOURCE_DIR) + "/assets/metadata/anim_meta.bin"));

        ants::app::Renderer renderer;
        ASSERT_TRUE(renderer.init(win, archive, ants::app::BackendKind::Gl2d));
        renderer.set_canvas_size(960, 540);
        std::string err3d;
        ASSERT_TRUE(renderer.enable_view_3d("", &err3d));

        if (!dump_dir.empty()) {
            std::error_code ec;
            std::filesystem::create_directories(dump_dir, ec);
        }

        auto render_shot = [&](ScorecardModal& modal, const char* tag, const char* filename) {
            renderer.begin_frame();
            modal.render(renderer, archive);
            verify_non_blank_frame(tag);
            if (!dump_dir.empty()) {
                renderer.request_screenshot(dump_dir + "/" + filename);
            }
            renderer.end_frame();
            ASSERT_EQ(ants::gl::get_error(), ants::gl::kNoError);
        };

        // Shot 1: Solo Victory (Golden-hour sunlit podium + Green hill & 6-ant celebrating squad)
        {
            ScorecardModal sc;
            sc.set_mode_3d(true);
            sc.set_screen(960, 540, 1.0);
            sc.set_player_names({"Commander", "Red Fang", "Azure", "Obsidian"});
            sc.set_report(make_full_report(false, 0));
            sc.set_watch_available(true);
            sc.show(make_solo_result(), 0, ants::sim::GameMode::HighestScore);
            sc.update(0.85f);
            render_shot(sc, "SoloVictory", "p11_scorecard_solo_victory.png");
        }

        // Shot 2: Solo Defeat (Moody twilight-amber dusk atmosphere + Red victory stage, local player came 2nd)
        {
            ScorecardModal sc;
            sc.set_mode_3d(true);
            sc.set_screen(960, 540, 1.0);
            sc.set_player_names({"Commander", "Crimson", "Azure", "Obsidian"});
            ants::sim::MatchResult defeat_mr = make_solo_result();
            defeat_mr.stats[1].score = 2120;
            defeat_mr.stats[0].score = 1640;
            defeat_mr.decide_winners();
            sc.set_report(make_full_report(false, 1));
            sc.set_watch_available(true);
            sc.show(defeat_mr, 0, ants::sim::GameMode::HighestScore);
            sc.update(0.95f);
            render_shot(sc, "SoloDefeat", "p11_scorecard_solo_defeat.png");
        }

        // Shot 3: Allied / Team Victory (BOTH Green & Blue real .glb anthills + both allied ant squads + dual portraits)
        {
            ScorecardModal sc;
            sc.set_mode_3d(true);
            sc.set_screen(960, 540, 1.0);
            sc.set_player_names({"Verdant", "Scarlet", "Cobalt", "Onyx"});
            sc.set_report(make_full_report(false, 0));
            sc.set_watch_available(true);
            sc.show(make_allied_result(), 0, ants::sim::GameMode::HighestScore);
            sc.update(0.90f);
            render_shot(sc, "AlliedTeam", "p11_scorecard_allied_team.png");
        }

        // Shot 4: 187 Mode (Blue last colony standing, KILLS / LOST / LEFT + Last Stand honor)
        {
            ScorecardModal sc;
            sc.set_mode_3d(true);
            sc.set_screen(960, 540, 1.0);
            sc.set_player_names({"Verdant", "Scarlet", "Cobalt", "Onyx"});
            sc.set_report(make_full_report(true, 2));
            sc.set_watch_available(true);
            sc.show(make_187_result(), 2, ants::sim::GameMode::Kills187);
            sc.update(0.92f);
            render_shot(sc, "Kills187", "p11_scorecard_187_mode.png");
        }

        // Shot 5: Match Stats Page (Grouped Combat/Economy/Specials table + live 3D mini-portraits + gold leaders + Honors + Watch)
        {
            ScorecardModal sc;
            sc.set_mode_3d(true);
            sc.set_screen(960, 540, 1.0);
            sc.set_player_names({"Commander", "Red Fang", "Azure", "Obsidian"});
            sc.set_report(make_full_report(false, 0));
            sc.set_watch_available(true);
            sc.show(make_solo_result(), 0, ants::sim::GameMode::HighestScore);
            sc.update(0.88f);
            sc.show_page_3d(ScorecardModal::Page::Stats);
            render_shot(sc, "MatchStats", "p11_scorecard_match_stats.png");
        }

        // Shot 6: Multiplayer Room Rematch (Back to the room + Back to Ants & Uncles + Tie & Left badges)
        {
            ScorecardModal sc;
            sc.set_mode_3d(true);
            sc.set_screen(960, 540, 1.0);
            sc.set_player_names({"Commander", "Red Fang", "Azure", "Obsidian"});
            sc.set_report(make_full_report(false, 0));
            sc.set_watch_available(true);
            sc.set_room_choice(true);
            ants::sim::MatchResult mr = make_solo_result();
            mr.stats[1].score = 1420;
            mr.stats[2].score = 1420;
            mr.quitter = 3;
            mr.decide_winners();
            sc.show(mr, 0, ants::sim::GameMode::HighestScore);
            sc.update(0.95f);
            render_shot(sc, "RoomRematch", "p11_scorecard_room_rematch.png");
        }

        // Shot 7: Thief Heist Play of the Game (Thief 3D portrait + "stole 1,250 pts" + "3-Thief heist, clutch play")
        {
            ScorecardModal sc;
            sc.set_mode_3d(true);
            sc.set_screen(960, 540, 1.0);
            sc.set_player_names({"Commander", "Red Fang", "Azure", "Obsidian"});
            sc.set_report(make_heist_report(0));
            sc.set_watch_available(true);
            sc.show(make_solo_result(), 0, ants::sim::GameMode::HighestScore);
            sc.update(0.85f);
            render_shot(sc, "HeistPotg", "p11_scorecard_heist_potg.png");
        }

        // Shot 8: Opaque "Loading Play of the Game..." veil during pre-clip seek (zero visible world rewind)
        {
            ui3d::PotgOverlayState veil{};
            veil.active = true;
            veil.loading = true;
            veil.auto_triggered = true;
            veil.team_id = 2u;
            veil.player_name = "Azure";
            veil.summary_line = "triple kill in 22 secs  \xC2\xB7  wiped a group";
            veil.load_progress = 0.58f;
            veil.anim_time_sec = 0.45f;
            const ui3d::PotgOverlayLayout lay = ui3d::compute_potg_overlay_layout(960, 540, true);
            renderer.begin_frame();
            ui3d::render_potg_overlay_3d(renderer, veil, lay);
            verify_non_blank_frame("PotgLoadingVeil");
            if (!dump_dir.empty()) {
                renderer.request_screenshot(dump_dir + "/potg_loading_veil_757.png");
            }
            renderer.end_frame();
            ASSERT_EQ(ants::gl::get_error(), ants::gl::kNoError);
        }

        // Shots 9 & 10: Real 3D zoomed POTG playback demonstrating smooth live camera panning across moving/fighting ants
        {
            ants::assets::LevelData lvl;
            const std::string map_path = std::string(ORIGINAL_ASSETS_DIR) + "/Maps/TREASURE.LVL";
            if (lvl.load_from_file(map_path)) {
                ants::sim::SimulationEngine sim;
                sim.init(lvl, 42u, uint8_t{0x0Fu});
                // Spawn a vivid 2-stage hero assault across the map so early buildup vs peak clash pan unmistakably
                const uint32_t h1 = sim.spawn_unit(2, ants::sim::AntType::Combat, {18, 20});
                const uint32_t h2 = sim.spawn_unit(2, ants::sim::AntType::Bomber, {19, 21});
                const uint32_t h3 = sim.spawn_unit(2, ants::sim::AntType::Combat, {20, 20});
                const uint32_t e1 = sim.spawn_unit(1, ants::sim::AntType::Worker, {26, 20});
                const uint32_t e2 = sim.spawn_unit(1, ants::sim::AntType::Combat, {27, 21});
                const uint32_t e3 = sim.spawn_unit(1, ants::sim::AntType::Worker, {28, 20});
                (void)e1; (void)e2; (void)e3;

                ants::sim::Command march{};
                march.type = ants::sim::CommandType::GroupAttack;
                march.issuer = 2u;
                march.tile_x = 27;
                march.tile_y = 20;
                march.ants = {h1, h2, h3};
                (void)sim.apply_command(march);

                renderer.set_level(lvl);
                const auto fb = ants::app::ScreenLayout::full_bleed_size(960, 540);
                renderer.set_layout(fb);

                MatchReport::Play play{};
                play.present = true;
                play.seat = 2u;
                play.kills = 3u;
                play.seconds = 22u;
                play.turn = 40u;
                play.peak_turn = 140u;
                play.end_turn = 140u;
                play.tile_x = 23;
                play.tile_y = 20;
                play.focus = {{40u, 19, 20, 10}, {140u, 27, 20, 16}};

                const ui3d::PotgOverlayLayout banner_lay = ui3d::compute_potg_overlay_layout(960, 540, false);
                ants::app::ViewportCamera base_cam;
                base_cam.set_view(fb.view());

                // Early buildup frame (fast-forward approach toward the clash)
                for (int t = 0; t < 12; ++t) sim.tick();
                const auto early_focus = ants::app::Application::potg_live_focus(play, sim.get_world_state(), 12.0);
                renderer.camera() = ants::app::Application::potg_camera(
                    base_cam, early_focus, banner_lay.banner.bottom(), lvl.width(), lvl.height(), true);
                ui3d::PotgOverlayState ov{};
                ov.active = true;
                ov.loading = false;
                ov.team_id = 2u;
                ov.player_name = "Azure";
                ov.summary_line = "triple kill in 22 secs";
                ov.progress = 0.22f;
                ov.fast_forward = true;
                ov.playback_speed = 3.5f;
                ov.anim_time_sec = 0.6f;

                renderer.begin_frame();
                renderer.render_world(sim.get_world_state(), sim.grid(), -1, {}, false, false, -1, -1, -1, 0.0f);
                ui3d::render_potg_overlay_3d(renderer, ov, banner_lay);
                verify_non_blank_frame("PotgPanEarly");
                if (!dump_dir.empty()) {
                    renderer.request_screenshot(dump_dir + "/potg_pan_early_757.png");
                }
                renderer.end_frame();
                ASSERT_EQ(ants::gl::get_error(), ants::gl::kNoError);

                // Advance combat and smoothly pan camera following the moving/attacking ants into peak clash
                auto smooth_focus = early_focus;
                for (int t = 12; t < 125; ++t) {
                    sim.tick();
                    const auto desired = ants::app::Application::potg_live_focus(play, sim.get_world_state(), static_cast<double>(t));
                    smooth_focus = ants::app::Application::potg_smooth_focus(smooth_focus, desired, 0.05f, 3.0f);
                }
                ASSERT_GT(smooth_focus.x, early_focus.x + 120.0);
                renderer.camera() = ants::app::Application::potg_camera(
                    base_cam, smooth_focus, banner_lay.banner.bottom(), lvl.width(), lvl.height(), true);
                ov.progress = 0.78f;
                ov.fast_forward = false;
                ov.slow_motion = true;
                ov.playback_speed = 0.50f;
                ov.anim_time_sec = 2.4f;

                renderer.begin_frame();
                renderer.render_world(sim.get_world_state(), sim.grid(), -1, {}, false, false, -1, -1, -1, 0.0f);
                ui3d::render_potg_overlay_3d(renderer, ov, banner_lay);
                verify_non_blank_frame("PotgPanPeak");
                if (!dump_dir.empty()) {
                    renderer.request_screenshot(dump_dir + "/potg_pan_peak_757.png");
                }
                renderer.end_frame();
                ASSERT_EQ(ants::gl::get_error(), ants::gl::kNoError);
            }
        }

        renderer.shutdown();
        SDL_DestroyWindow(win);
        SDL_Quit();
    } TEST_END();

    // 4. End-to-end Standalone Local & External-Lobby Post-Match "Back to Lobby" Flow (dummy driver after GL pass)
    TEST_CASE("Post-match Back to Lobby returns standalone local 3D match to MapSelect preserving settings, and honors ANTS_EXTERNAL_LOBBY") {
        SDL_setenv("SDL_VIDEODRIVER", "dummy", 1);
        SDL_setenv("SDL_AUDIODRIVER", "dummy", 1);
        SDL_Init(SDL_INIT_VIDEO);

        // (a) Standalone local 3D match launched from menus: room_choice_applies() is true;
        // back_to_room() returns cleanly to AppState::MapSelect preserving custom colors & ambience preset.
        {
            ants::app::ApplicationConfig cfg;
            cfg.headless = true;
            cfg.skip_intro = true;
            cfg.start_menu = true;
            cfg.start_in_map_select = true;
            cfg.anim_meta_path = std::string(ANTS_SOURCE_DIR) + "/assets/metadata/anim_meta.bin";
            cfg.maps_dir = std::string(ORIGINAL_ASSETS_DIR) + "/Maps";
            cfg.default_map_path = std::string(ORIGINAL_ASSETS_DIR) + "/Maps/TREASURE.LVL";
            cfg.lighting_preset = "snow";
            cfg.custom_team_colors[0] = ants::assets::ColorRGBA{0x9B, 0x59, 0xB6, 255};
            cfg.screenshot_path = "never_written.png";
            cfg.screenshot_frames = 1 << 30;
            ants::app::Application app;
            ASSERT_TRUE(app.init(cfg));
            ASSERT_TRUE(app.room_choice_applies());
            app.back_to_room();
            ASSERT_EQ(app.state(), ants::app::AppState::MapSelect);
            ASSERT_TRUE(app.is_running());
            ASSERT_EQ(app.renderer().lighting_preset_3d(), r3d::LightingPreset::Snow);
            ASSERT_TRUE(app.renderer().custom_team_colors()[0].has_value());
            ASSERT_EQ(app.renderer().custom_team_colors()[0]->r, uint8_t{0x9B});
            app.back_to_hub();
            ASSERT_EQ(app.state(), ants::app::AppState::StartMenu);
            ASSERT_TRUE(app.is_running());
        }

        // (b) Launched from Electron client (ANTS_EXTERNAL_LOBBY=1): room_choice_applies() is true,
        // and back_to_room() exits cleanly (is_running() == false) instead of trapping inside native MapSelect.
        {
            SDL_setenv("ANTS_EXTERNAL_LOBBY", "1", 1);
#if defined(_WIN32)
            _putenv_s("ANTS_EXTERNAL_LOBBY", "1");
#endif
            ants::app::ApplicationConfig cfg;
            cfg.headless = true;
            cfg.skip_intro = true;
            cfg.anim_meta_path = std::string(ANTS_SOURCE_DIR) + "/assets/metadata/anim_meta.bin";
            cfg.maps_dir = std::string(ORIGINAL_ASSETS_DIR) + "/Maps";
            cfg.default_map_path = std::string(ORIGINAL_ASSETS_DIR) + "/Maps/TREASURE.LVL";
            cfg.screenshot_path = "never_written.png";
            cfg.screenshot_frames = 1 << 30;
            ants::app::Application app;
            ASSERT_TRUE(app.init(cfg));
            ASSERT_TRUE(app.room_choice_applies());
            app.back_to_room();
            ASSERT_FALSE(app.is_running());
            SDL_setenv("ANTS_EXTERNAL_LOBBY", "0", 1);
#if defined(_WIN32)
            _putenv_s("ANTS_EXTERNAL_LOBBY", "0");
#endif
        }
        SDL_Quit();
    } TEST_END();

    // 5. Play of the Game broadcast overlay banner layout, formatting, Skip hit-test, and zero-sprite rendering (Issue #225)
    TEST_CASE("POTG broadcast overlay layout has zero overlap across 4:3/16:9/21:9, clean summaries, and responsive Skip hit-testing") {
        const std::array<std::pair<int32_t, int32_t>, 4> sizes = {{
            {640, 480}, {960, 540}, {1280, 720}, {1260, 540}
        }};
        for (const auto& [cw, ch] : sizes) {
            const ui3d::PotgOverlayLayout l = ui3d::compute_potg_overlay_layout(cw, ch);
            ASSERT_TRUE(inside(l.banner, cw, ch));
            ASSERT_LE(l.banner.bottom(), 48);
            ASSERT_EQ(l.banner.x * 2 + l.banner.w, cw);
            const std::array<LayoutRect, 6> parts = {{
                l.accent_bar, l.eyebrow_box, l.summary_box, l.name_box, l.skip_btn, l.progress_track
            }};
            for (size_t i = 0; i < parts.size(); ++i) {
                ASSERT_TRUE(contains(l.banner, parts[i]));
                for (size_t j = i + 1; j < parts.size(); ++j) {
                    ASSERT_FALSE(overlaps(parts[i], parts[j]));
                }
            }
            ASSERT_TRUE(ui3d::potg_overlay_hit_skip(l, l.skip_btn.x, l.skip_btn.y));
            ASSERT_TRUE(ui3d::potg_overlay_hit_skip(l, l.skip_btn.right() - 1, l.skip_btn.bottom() - 1));
            ASSERT_FALSE(ui3d::potg_overlay_hit_skip(l, l.skip_btn.x - 1, l.skip_btn.y));
            ASSERT_FALSE(ui3d::potg_overlay_hit_skip(l, l.skip_btn.right(), l.skip_btn.y));

            // Loading veil centered card layout has full containment, zero overlaps, and accurate Skip hit-test
            const ui3d::PotgOverlayLayout vl = ui3d::compute_potg_overlay_layout(cw, ch, true);
            ASSERT_TRUE(vl.loading);
            ASSERT_TRUE(inside(vl.banner, cw, ch));
            ASSERT_EQ(vl.banner.x * 2 + vl.banner.w, cw);
            const std::array<LayoutRect, 7> vparts = {{
                vl.accent_bar, vl.eyebrow_box, vl.name_box, vl.summary_box, vl.status_box, vl.progress_track, vl.skip_btn
            }};
            for (size_t i = 0; i < vparts.size(); ++i) {
                ASSERT_TRUE(contains(vl.banner, vparts[i]));
                for (size_t j = i + 1; j < vparts.size(); ++j) {
                    ASSERT_FALSE(overlaps(vparts[i], vparts[j]));
                }
            }
            ASSERT_TRUE(ui3d::potg_overlay_hit_skip(vl, vl.skip_btn.x + 2, vl.skip_btn.y + 2));
            ASSERT_FALSE(ui3d::potg_overlay_hit_skip(vl, vl.skip_btn.x - 2, vl.skip_btn.y + 2));
        }

        // Pure heist summary never shows "0 kills"
        MatchReport::Play heist{};
        heist.present = true;
        heist.kills = 0u;
        heist.loot_stolen = 1250;
        heist.raids = 3u;
        heist.seconds = 4u;
        heist.bonuses = MatchReport::kBigHeist | MatchReport::kClutchSwing;
        const std::string heist_sum = ui3d::format_potg_summary(heist, "");
        ASSERT_TRUE(heist_sum.find("1,250 pts") != std::string::npos);
        ASSERT_TRUE(heist_sum.find("3-Thief heist") != std::string::npos);
        ASSERT_TRUE(heist_sum.find("0 kills") == std::string::npos);

        // Multi-kill + knockout summary
        MatchReport::Play quad{};
        quad.present = true;
        quad.kills = 4u;
        quad.seconds = 2u;
        quad.bonuses = MatchReport::kMultiBurst | MatchReport::kKnockedOut;
        const std::string quad_sum = ui3d::format_potg_summary(quad, "Obsidian");
        ASSERT_TRUE(quad_sum.find("quad kill in 2 secs") != std::string::npos);
        ASSERT_TRUE(quad_sum.find("knocked out Obsidian") != std::string::npos);

        // Verbatim parity between the scoreboard Play of the Game headline formatter and the top playback banner,
        // strictly reflecting featured-sequence totals (never whole-match totals)!
        MatchReport parity_rep{};
        parity_rep.ok = true;
        parity_rep.turns = 6000u;
        parity_rep.roster = 0x03u;
        parity_rep.winners = 0x01u;
        parity_rep.raids = {4u, 0u, 0u, 0u};
        parity_rep.raids_home = {4u, 0u, 0u, 0u};
        parity_rep.loot_home = {400, 0, 0, 0};
        parity_rep.play.present = true;
        parity_rep.play.seat = 0u;
        parity_rep.play.kills = 1u;
        parity_rep.play.loot_stolen = 150;
        parity_rep.play.raids = 3u;
        parity_rep.play.seconds = 28u;
        parity_rep.play.turn = 2000u;
        parity_rep.play.peak_turn = 2560u;
        parity_rep.play.end_turn = 2560u;
        const std::string expected_headline = ui3d::scorecard_play_headline(parity_rep.play, "dAwGy");
        ASSERT_EQ(expected_headline, std::string("dAwGy: 1 kill & stole 150 pts in 28 secs"));

        ants::sim::MatchResult parity_res{};
        parity_res.is_over = true;
        parity_res.present_mask = 0x03u;
        parity_res.stats[0].score = 1500;
        parity_res.stats[0].enemy_killed = 10u;  // whole-match total (10 kills) MUST NOT replace featured sequence (1 kill)!
        parity_res.stats[1].score = 400;
        parity_res.decide_winners();
        ants::app::ScorecardModal parity_modal;
        parity_modal.set_mode_3d(true);
        parity_modal.set_screen(1280, 720, 1.0);
        parity_modal.set_player_names({"dAwGy", "Crimson", "Azure", "Obsidian"});
        parity_modal.set_report(parity_rep);
        parity_modal.show(parity_res, 0u, ants::sim::GameMode::HighestScore);
        parity_modal.update(0.30f);

        ants::assets::AssetArchive dummy_assets;
        RecordingScorecardRenderer board_rec;
        const ui3d::Scorecard3DLayout board_lay = ui3d::compute_scorecard_3d_layout(parity_modal, 1280, 720);
        ui3d::render_scorecard_3d(board_rec, parity_modal, board_lay, dummy_assets);
        ASSERT_GT(board_rec.count_exact(expected_headline), 0u);

        // Headless render verification (zero 1998 sprites, verbatim scoreboard headline + PLAY OF THE GAME + live speed + Skip)
        RecordingScorecardRenderer rec;
        ui3d::PotgOverlayState st{};
        st.active = true;
        st.auto_triggered = true;
        st.team_id = 0u;
        st.player_name = "dAwGy";
        st.summary_line = ui3d::format_potg_summary(parity_rep.play, "");
        st.banner_summary = expected_headline;
        st.clock_label = "7:00";
        st.progress = 0.45f;
        st.playback_speed = 1.0f;
        st.anim_time_sec = 0.5f;
        st.skip_hovered = true;
        const ui3d::PotgOverlayLayout lay = ui3d::compute_potg_overlay_layout(960, 540);
        ui3d::render_potg_overlay_3d(rec, st, lay);
        ASSERT_EQ(rec.sprite_draws, 0);
        ASSERT_EQ(rec.png_draws, 0);
        ASSERT_TRUE(rec.has_substr("PLAY OF THE GAME"));
        ASSERT_GT(rec.count_exact(expected_headline), 0u);
        ASSERT_FALSE(rec.has_substr("10 kills"));
        ASSERT_GT(rec.count_exact("1x"), 0u);
        ASSERT_FALSE(rec.has_substr("7:00"));
        ASSERT_FALSE(rec.has_substr("SLOW-MO"));
        st.slow_motion = true;
        st.playback_speed = 0.75f;
        ui3d::render_potg_overlay_3d(rec, st, lay);
        ASSERT_TRUE(rec.has_substr("SLOW-MO 0.75x"));
        ASSERT_GT(rec.count_exact(expected_headline), 0u);
        rec.clear();
        st.playback_speed = 0.50f;
        ui3d::render_potg_overlay_3d(rec, st, lay);
        ASSERT_TRUE(rec.has_substr("SLOW-MO 0.5x"));
        ASSERT_GT(rec.count_exact(expected_headline), 0u);
        ASSERT_TRUE(rec.has_substr("Skip"));

        // Fast-forward speed-ramp indicator renders cleanly alongside the verbatim scoreboard headline
        rec.clear();
        st.slow_motion = false;
        st.fast_forward = true;
        st.playback_speed = 12.0f;
        ui3d::render_potg_overlay_3d(rec, st, lay);
        ASSERT_EQ(rec.sprite_draws, 0);
        ASSERT_TRUE(rec.has_substr(">> 12.0x"));
        ASSERT_GT(rec.count_exact(expected_headline), 0u);
        ASSERT_TRUE(rec.has_substr("PLAY OF THE GAME"));

        // Opaque "Loading Play of the Game..." veil renders zero sprites, full backdrop, progress, and Skip
        rec.clear();
        st.player_name = "Azure";
        st.summary_line = quad_sum;
        st.loading = true;
        st.load_progress = 0.64f;
        const ui3d::PotgOverlayLayout vlay = ui3d::compute_potg_overlay_layout(960, 540, true);
        ui3d::render_potg_overlay_3d(rec, st, vlay);
        ASSERT_EQ(rec.sprite_draws, 0);
        ASSERT_EQ(rec.png_draws, 0);
        ASSERT_GT(rec.rect_fills, 8);
        ASSERT_TRUE(rec.has_substr("LOADING PLAY OF THE GAME..."));
        ASSERT_TRUE(rec.has_substr("Seeking highlight... 64%"));
        ASSERT_TRUE(rec.has_substr("Azure"));
        ASSERT_TRUE(rec.has_substr("Skip"));
    } TEST_END();

    std::cout << "test_scorecard_3d: " << g_test_count << " tests, " << g_assert_count
              << " assertions, " << g_test_failures << " failures\n";
    return g_test_failures == 0 ? 0 : 1;
}
