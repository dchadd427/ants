// Comprehensive HUD & GroupSpecialQueue unit tests for group special commands (Issue #79):
// multi-Thief simultaneous raid (cursor, left/right/minimap click, >32 chunking, guardrails),
// multi-Fire & multi-Bomber right-drag path paint, Shift+right-drag filled rectangle,
// Ctrl+right-click multi-click pattern queue, cancel & manual-override release, ant-death recovery,
// single-tile placement, 3-state tactical fog anti-leak, and overlay rendering.
#include "ants_app/hud.hpp"
#include "ants_app/renderer.hpp"
#include "ants_assets/asset_archive.hpp"
#include "ants_sim/group_special.hpp"
#include "ants_sim/sim_engine.hpp"

#include <algorithm>
#include <cstdint>
#include <functional>
#include <iomanip>
#include <iostream>
#include <string>
#include <vector>

#include "../common/test_assert.hpp"

using namespace ants::app;
using namespace ants::sim;

static int g_test_count = 0;
static int g_test_failures = 0;
static int g_assert_count = 0;

inline void run_test_case(const std::string& name, const std::function<void()>& fn) {
    ++g_test_count;
    std::cout << "  RUNNING: " << std::left << std::setw(88) << name << " ... " << std::flush;
    const int prev = g_test_failures;
    try {
        fn();
    } catch (const std::exception& e) {
        std::cout << "FAILED! Exception: " << e.what() << "\n";
        ++g_test_failures;
        return;
    }
    if (g_test_failures == prev) std::cout << "PASS\n";
}

namespace {

struct RecordingRenderer final : IRenderer {
    struct RectCall {
        bool filled{false};
        int32_t x{0};
        int32_t y{0};
        int32_t w{0};
        int32_t h{0};
        ants::assets::ColorRGBA color{};
    };
    std::vector<RectCall> rects;
    int clip_set_calls{0};
    int clip_clear_calls{0};

    void clear_records() {
        rects.clear();
        clip_set_calls = 0;
        clip_clear_calls = 0;
    }

    void draw_sprite(uint32_t, int32_t, int32_t, bool = false) override {}
    void draw_named_sprite(const std::string&, int32_t, int32_t, bool = false) override {}
    void fill_rect(int32_t x, int32_t y, int32_t w, int32_t h, ants::assets::ColorRGBA color) override {
        rects.push_back(RectCall{true, x, y, w, h, color});
    }
    void draw_rect(int32_t x, int32_t y, int32_t w, int32_t h, ants::assets::ColorRGBA color) override {
        rects.push_back(RectCall{false, x, y, w, h, color});
    }
    void draw_text(const std::string&, int32_t, int32_t, ants::assets::ColorRGBA) override {}
    void set_hud_team(uint8_t) override {}
    int32_t get_text_width(const std::string& text, FontSize = FontSize::Px12) const override {
        return static_cast<int32_t>(text.size()) * 6;
    }
    int32_t get_text_height(FontSize size = FontSize::Px12) const override {
        return font_cell_height(size);
    }
    void set_clip_rect(int32_t, int32_t, int32_t, int32_t) override { ++clip_set_calls; }
    void clear_clip_rect() override { ++clip_clear_calls; }
};

struct RecordingSink final : CommandSink {
    SimulationEngine* engine{nullptr};
    std::vector<Command> commands;

    CommandResult submit(const Command& command) override {
        commands.push_back(command);
        return engine->apply_command(command);
    }
};

struct HudFixture {
    SimulationEngine sim;
    HUD hud;
    ViewportCamera cam;
    RecordingSink sink;
    std::vector<uint32_t> sfx;
    std::vector<std::pair<int32_t, int32_t>> markers;

    explicit HudFixture(GameMode mode = GameMode::HighestScore) {
        sim.set_game_mode(mode);
        sim.init_test_world(60, 60, 123u, 720000);
        sim.set_anthill(0, TileCoord{4, 4});
        sim.set_anthill(1, TileCoord{44, 44});
        sim.set_player_score(0, 200);
        sim.set_player_score(1, 500);

        hud.set_game_mode(mode);
        hud.init(0, false);
        hud.set_sim_query(&sim);
        sink.engine = &sim;
        hud.set_command_sink(&sink);
        hud.set_on_play_sfx([this](uint32_t id) { sfx.push_back(id); });
        hud.set_on_spawn_click_marker([this](int32_t wx, int32_t wy) { markers.emplace_back(wx, wy); });
        cam.set_view(hud.layout().view());
        look_at(20, 20);
    }

    void look_at(int32_t tx, int32_t ty) {
        cam.center_on(tx * TILE_SIZE + TILE_SIZE / 2, ty * TILE_SIZE + TILE_SIZE / 2,
                      sim.grid().width(), sim.grid().height());
    }

    int32_t sx(int32_t wx) const { return hud.layout().view().x + (wx - cam.world_x); }
    int32_t sy(int32_t wy) const { return hud.layout().view().y + (wy - cam.world_y); }
    bool highlighted(const RecordingRenderer& rec, TileCoord tile) const {
        auto outline = [&](int inset, int green, int blue) {
            return std::any_of(rec.rects.begin(), rec.rects.end(), [&](const auto& rect) {
                return !rect.filled && rect.x == tile_sx(tile.x) - TILE_SIZE / 2 + inset &&
                       rect.y == tile_sy(tile.y) - TILE_SIZE / 2 + inset &&
                       rect.color.r == 255 && rect.color.g == green && rect.color.b == blue;
            });
        };
        return outline(1, 255, 255) && outline(5, 215, 0);
    }

    int32_t tile_sx(int32_t tx) const { return sx(tx * TILE_SIZE + TILE_SIZE / 2); }
    int32_t tile_sy(int32_t ty) const { return sy(ty * TILE_SIZE + TILE_SIZE / 2); }

    CursorType cursor_at_tile(int32_t tx, int32_t ty) {
        hud.set_sim_query(&sim);
        return hud.evaluate_cursor(tile_sx(tx), tile_sy(ty), sim.get_world_state(), sim.grid(), cam);
    }

    void click_tile(int32_t tx, int32_t ty, uint8_t button = SDL_BUTTON_LEFT, uint16_t mod = 0) {
        const int32_t x = tile_sx(tx);
        const int32_t y = tile_sy(ty);
        hud.handle_mouse_down(x, y, button, sim, cam, mod);
        hud.handle_mouse_up(x, y, button, sim, cam, mod);
    }

    void right_drag_tiles(const std::vector<TileCoord>& path, uint16_t mod = 0) {
        if (path.empty()) return;
        const int32_t x0 = tile_sx(path.front().x);
        const int32_t y0 = tile_sy(path.front().y);
        hud.handle_mouse_down(x0, y0, SDL_BUTTON_RIGHT, sim, cam, mod);
        for (size_t i = 1; i < path.size(); ++i) {
            hud.handle_mouse_motion(tile_sx(path[i].x), tile_sy(path[i].y), sim, cam);
        }
        hud.handle_mouse_up(tile_sx(path.back().x), tile_sy(path.back().y), SDL_BUTTON_RIGHT, sim, cam, mod);
    }

    void step_ticks(int max_ticks, const std::function<bool()>& stop_pred) {
        for (int t = 0; t < max_ticks; ++t) {
            if (stop_pred()) return;
            sim.tick();
            hud.update(sim.get_world_state(), 1u);
            hud.tick_special_queue(sim);
        }
    }
};

}  // namespace

int main(int argc, char* argv[]) {
    (void)argc;
    (void)argv;
    std::cout << "=======================================================\n"
              << " Group special commands (Issue #79): HUD & queue tests\n"
              << "=======================================================\n";

    TEST_CASE("1.1 Multi-Thief cursor and simultaneous raid via left-click, right-click, and minimap") {
        HudFixture f;
        const uint32_t t1 = f.sim.spawn_unit(0, AntType::Thief, TileCoord{38, 44});
        const uint32_t t2 = f.sim.spawn_unit(0, AntType::Thief, TileCoord{38, 45});
        const uint32_t t3 = f.sim.spawn_unit(0, AntType::Thief, TileCoord{38, 46});
        const uint32_t w1 = f.sim.spawn_unit(0, AntType::Worker, TileCoord{38, 47});
        f.sim.tick();

        // Homogeneous 2+ Thieves over enemy hill show Target cursor.
        f.hud.set_selected_ant_ids({t1, t2, t3});
        f.look_at(45, 45);
        ASSERT_EQ(f.cursor_at_tile(45, 45), CursorType::Target);

        // Over own hill shows Move; mixed Thief+Worker over enemy hill shows Select.
        f.look_at(5, 5);
        ASSERT_EQ(f.cursor_at_tile(5, 5), CursorType::Move);
        f.hud.set_selected_ant_ids({t1, w1});
        f.look_at(45, 45);
        ASSERT_EQ(f.cursor_at_tile(45, 45), CursorType::Select);

        // Allied hill shows Select (never Target).
        f.hud.set_selected_ant_ids({t1, t2, t3});
        f.sim.form_alliance(0, 1);
        ASSERT_EQ(f.cursor_at_tile(45, 45), CursorType::Select);
        f.sim.break_alliance(0, 1);

        // Left-click enemy hill sends all 3 Thieves to steal simultaneously with voice + status.
        f.sink.commands.clear();
        f.sfx.clear();
        f.click_tile(45, 45, SDL_BUTTON_LEFT);
        ASSERT_EQ(f.sink.commands.size(), 1u);
        ASSERT_EQ(f.sink.commands[0].type, CommandType::GroupSpecial);
        ASSERT_EQ(f.sink.commands[0].ants.size(), 3u);
        ASSERT_TRUE(std::find(f.sfx.begin(), f.sfx.end(), SoundID::ThiefDo) != f.sfx.end());
        ASSERT_EQ(f.hud.status_line().text(), "My pleasure...");

        // Right-click on enemy hill also triggers multi-Thief raid.
        f.hud.stop_selected(f.sim);
        f.sim.tick();
        f.sink.commands.clear();
        f.click_tile(45, 45, SDL_BUTTON_RIGHT);
        ASSERT_EQ(f.sink.commands.size(), 1u);
        ASSERT_EQ(f.sink.commands[0].type, CommandType::GroupSpecial);
        ASSERT_EQ(f.sink.commands[0].ants.size(), 3u);

        // End-to-end: all 3 Thieves raid the enemy base and return 150 total food.
        f.step_ticks(2400, [&]() {
            return f.sim.get_player_score(1) <= 350 && f.sim.get_player_score(0) >= 350;
        });
        ASSERT_EQ(f.sim.get_player_score(1), 350);
        ASSERT_EQ(f.sim.get_player_score(0), 350);

        // Minimap right-click on enemy hill dispatches multi-Thief raid.
        f.hud.stop_selected(f.sim);
        f.sim.tick();
        f.sink.commands.clear();
        const LayoutRect mini = f.hud.minimap_rect_for_map(60, 60);
        const int32_t mx = mini.x + (45 * mini.w) / 60;
        const int32_t my = mini.y + (45 * mini.h) / 60;
        f.hud.handle_mouse_down(mx, my, SDL_BUTTON_RIGHT, f.sim, f.cam);
        f.hud.handle_mouse_up(mx, my, SDL_BUTTON_RIGHT, f.sim, f.cam);
        ASSERT_EQ(f.sink.commands.size(), 1u);
        ASSERT_EQ(f.sink.commands[0].type, CommandType::GroupSpecial);
        ASSERT_EQ(f.sink.commands[0].ants.size(), 3u);

        // 187 mode never shows Target cursor on enemy hill for multi-Thieves.
        HudFixture f187(GameMode::Kills187);
        const uint32_t k1 = f187.sim.spawn_unit(0, AntType::Thief, TileCoord{38, 44});
        const uint32_t k2 = f187.sim.spawn_unit(0, AntType::Thief, TileCoord{38, 45});
        f187.sim.tick();
        f187.hud.set_selected_ant_ids({k1, k2});
        f187.look_at(45, 45);
        ASSERT_EQ(f187.cursor_at_tile(45, 45), CursorType::Select);
    } TEST_END();

    TEST_CASE("1.2 Multi-Thief >32 ants chunks cleanly through HUD") {
        HudFixture f;
        std::vector<uint32_t> thieves;
        for (int i = 0; i < 36; ++i) {
            thieves.push_back(f.sim.spawn_unit(0, AntType::Thief, TileCoord{14 + (i % 9), 14 + (i / 9)}));
        }
        f.sim.tick();
        f.hud.set_selected_ant_ids(thieves);
        f.look_at(45, 45);
        f.sink.commands.clear();
        f.click_tile(45, 45, SDL_BUTTON_LEFT);
        ASSERT_EQ(f.sink.commands.size(), 2u);
        ASSERT_EQ(f.sink.commands[0].type, CommandType::GroupSpecial);
        ASSERT_EQ(f.sink.commands[0].ants.size(), kMaxCommandAnts);
        ASSERT_EQ(f.sink.commands[1].type, CommandType::GroupSpecial);
        ASSERT_EQ(f.sink.commands[1].ants.size(), 4u);
    } TEST_END();

    TEST_CASE("2.1 Multi-Fire right-drag path paints and completes multi-wave fire wall + extinguish") {
        HudFixture f;
        const uint32_t f1 = f.sim.spawn_unit(0, AntType::Fire, TileCoord{18, 22});
        const uint32_t f2 = f.sim.spawn_unit(0, AntType::Fire, TileCoord{20, 22});
        const uint32_t f3 = f.sim.spawn_unit(0, AntType::Fire, TileCoord{22, 22});
        f.sim.tick();
        f.hud.set_selected_ant_ids({f1, f2, f3});
        f.look_at(20, 20);

        // Start right-drag across 5 tiles: (18,19) -> (22,19).
        f.sink.commands.clear();
        f.sfx.clear();
        f.hud.handle_mouse_down(f.tile_sx(18), f.tile_sy(19), SDL_BUTTON_RIGHT, f.sim, f.cam);
        ASSERT_FALSE(f.hud.is_special_painting());
        f.hud.handle_mouse_motion(f.tile_sx(22), f.tile_sy(19), f.sim, f.cam);
        ASSERT_TRUE(f.hud.is_special_painting());
        ASSERT_EQ(f.hud.special_paint().shape(), PaintShape::Path);
        ASSERT_EQ(f.hud.special_paint().preview_tiles().size(), 5u);
        ASSERT_EQ(f.cursor_at_tile(22, 19), CursorType::Target);

        f.hud.handle_mouse_up(f.tile_sx(22), f.tile_sy(19), SDL_BUTTON_RIGHT, f.sim, f.cam);
        ASSERT_FALSE(f.hud.is_special_painting());
        ASSERT_EQ(f.sink.commands.size(), 3u);
        ASSERT_TRUE(f.hud.has_active_special_queue());
        ASSERT_TRUE(std::find(f.sfx.begin(), f.sfx.end(), SoundID::FireDo) != f.sfx.end());
        ASSERT_EQ(f.hud.status_line().text(), "Burn...");

        auto all_lit = [&]() {
            for (int32_t x = 18; x <= 22; ++x) {
                if (!f.sim.has_fire_at(TileCoord{x, 19})) return false;
            }
            return true;
        };
        f.step_ticks(800, all_lit);
        ASSERT_TRUE(all_lit());

        // Wait for queue to prune after completion, then right-drag to extinguish all 5 tiles.
        f.step_ticks(120, [&]() { return !f.hud.has_active_special_queue(); });
        ASSERT_FALSE(f.hud.has_active_special_queue());

        f.right_drag_tiles({{18, 19}, {22, 19}});
        auto all_out = [&]() {
            for (int32_t x = 18; x <= 22; ++x) {
                if (f.sim.has_fire_at(TileCoord{x, 19})) return false;
            }
            return true;
        };
        f.step_ticks(800, all_out);
        ASSERT_TRUE(all_out());
    } TEST_END();

    TEST_CASE("2.2 Shift+Right-Drag filled rectangle for Bombers and Fire Ants") {
        HudFixture f;
        const uint32_t b1 = f.sim.spawn_unit(0, AntType::Bomber, TileCoord{16, 20});
        const uint32_t b2 = f.sim.spawn_unit(0, AntType::Bomber, TileCoord{16, 21});
        f.sim.tick();
        f.hud.set_selected_ant_ids({b1, b2});
        f.look_at(20, 20);

        // Shift+Right-Drag 2x2 area (20..21, 20..21).
        f.hud.handle_mouse_down(f.tile_sx(20), f.tile_sy(20), SDL_BUTTON_RIGHT, f.sim, f.cam, SDL_KMOD_LSHIFT);
        f.hud.handle_mouse_motion(f.tile_sx(21), f.tile_sy(21), f.sim, f.cam);
        ASSERT_TRUE(f.hud.is_special_painting());
        ASSERT_EQ(f.hud.special_paint().shape(), PaintShape::FilledRect);
        ASSERT_EQ(f.hud.special_paint().preview_tiles().size(), 4u);
        f.hud.handle_mouse_up(f.tile_sx(21), f.tile_sy(21), SDL_BUTTON_RIGHT, f.sim, f.cam, SDL_KMOD_LSHIFT);

        auto all_planted = [&]() {
            return f.sim.has_bomb_at(TileCoord{20, 20}) &&
                   f.sim.has_bomb_at(TileCoord{21, 20}) &&
                   f.sim.has_bomb_at(TileCoord{20, 21}) &&
                   f.sim.has_bomb_at(TileCoord{21, 21});
        };
        f.step_ticks(900, all_planted);
        ASSERT_TRUE(all_planted());
        // Both Bombers survived.
        ASSERT_GT(f.sim.get_unit(b1).hp, 0u);
        ASSERT_GT(f.sim.get_unit(b2).hp, 0u);
    } TEST_END();

    TEST_CASE("2.3 Ctrl+Right-Click multi-click queued pattern dispatches immediately and queues overflow") {
        HudFixture f;
        const uint32_t f1 = f.sim.spawn_unit(0, AntType::Fire, TileCoord{18, 22});
        const uint32_t f2 = f.sim.spawn_unit(0, AntType::Fire, TileCoord{22, 22});
        f.sim.tick();
        f.hud.set_selected_ant_ids({f1, f2});
        f.look_at(20, 20);
        f.sink.commands.clear();

        // 4 non-adjacent Ctrl+Right-Clicks with 2 Fire Ants.
        f.click_tile(18, 19, SDL_BUTTON_RIGHT, SDL_KMOD_LCTRL);
        ASSERT_EQ(f.sink.commands.size(), 1u);
        f.click_tile(22, 19, SDL_BUTTON_RIGHT, SDL_KMOD_LCTRL);
        ASSERT_EQ(f.sink.commands.size(), 2u);
        f.click_tile(18, 17, SDL_BUTTON_RIGHT, SDL_KMOD_LCTRL);
        f.click_tile(22, 17, SDL_BUTTON_RIGHT, SDL_KMOD_LCTRL);
        ASSERT_EQ(f.hud.special_queue().job_count(), 1u);
        ASSERT_EQ(f.hud.special_queue().pending_tile_count(), 4u);

        auto all_four = [&]() {
            return f.sim.has_fire_at(TileCoord{18, 19}) &&
                   f.sim.has_fire_at(TileCoord{22, 19}) &&
                   f.sim.has_fire_at(TileCoord{18, 17}) &&
                   f.sim.has_fire_at(TileCoord{22, 17});
        };
        f.step_ticks(900, all_four);
        ASSERT_TRUE(all_four());
    } TEST_END();

    TEST_CASE("2.4 Swimmer reverse drag builds from shore and skips finished bridges") {
        HudFixture f;
        for (int x = 20; x <= 25; ++x) {
            for (int y = 18; y <= 22; ++y) f.sim.set_terrain(x, y, TERRAIN_WATER);
        }
        const auto id = f.sim.spawn_unit(0, AntType::Swimmer, {18, 20});
        f.sim.tick();
        f.hud.set_selected_ant_ids({id});
        f.right_drag_tiles({{22, 20}, {19, 20}});
        ASSERT_EQ(f.sink.commands.size(), 1u);
        ASSERT_EQ(f.sink.commands.front().tile_x, 20);
        ASSERT_EQ(f.hud.special_queue().jobs().front().pending_tiles,
                  (std::vector<TileCoord>{{21, 20}, {22, 20}}));
        f.step_ticks(1500, [&] { return !f.hud.has_active_special_queue(); });
        for (int x = 20; x <= 22; ++x) ASSERT_TRUE(f.sim.grid().get_cell({x, 20}).has_completed_bridge());
        f.right_drag_tiles({{20, 20}, {22, 20}});
        ASSERT_EQ(f.sink.commands.size(), 3u);
    } TEST_END();

    TEST_CASE("Boxed-in idle Bomber steps south onto the next planned tile and finishes the sweep") {
        HudFixture f;
        f.sim.set_terrain(20, 19, TERRAIN_OBSTACLE);
        const auto id = f.sim.spawn_unit(0, AntType::Bomber, {20, 20});
        ASSERT_TRUE(f.sim.plant_bomb(id, {19, 20}, true));
        ASSERT_TRUE(f.sim.plant_bomb(id, {21, 20}, true));
        f.sim.tick();
        ASSERT_EQ(f.sim.get_unit(id).state, UnitState::Idle);
        f.hud.set_selected_ant_ids({id});
        f.right_drag_tiles({{20, 20}, {20, 22}});
        ASSERT_TRUE(f.hud.has_active_special_queue());
        ASSERT_EQ(f.hud.special_queue().jobs().front().pending_tiles.front(), (TileCoord{20, 20}));
        ASSERT_EQ(f.sink.commands.size(), 1u);
        ASSERT_EQ(f.sink.commands.front().type, CommandType::GroupMove);
        ASSERT_EQ(f.sink.commands.front().tile_x, 20);
        ASSERT_EQ(f.sink.commands.front().tile_y, 21);
        for (int y = 20; y <= 22; ++y) {
            f.step_ticks(120, [&] { return f.sim.has_bomb_at({20, y}); });
            ASSERT_TRUE(f.sim.has_bomb_at({20, y}));
        }
        f.step_ticks(60, [&] { return !f.hud.has_active_special_queue(); });
        ASSERT_FALSE(f.hud.has_active_special_queue());
        ASSERT_GT(f.sink.commands.size(), 1u);
        ASSERT_EQ(f.sink.commands[1].type, CommandType::GroupSpecial);
        ASSERT_EQ(f.sink.commands[1].tile_y, 20);
    } TEST_END();

    TEST_CASE("2.5 Bomber retreats along a vertical dead end without sealing the middle") {
        HudFixture f;
        for (int y = 19; y <= 21; ++y) {
            f.sim.set_terrain(19, y, TERRAIN_OBSTACLE);
            f.sim.set_terrain(21, y, TERRAIN_OBSTACLE);
        }
        f.sim.set_terrain(20, 18, TERRAIN_OBSTACLE);
        const auto id = f.sim.spawn_unit(0, AntType::Bomber, {20, 23});
        f.sim.tick();
        f.hud.set_selected_ant_ids({id});
        f.right_drag_tiles({{20, 21}, {20, 19}});
        f.step_ticks(1200, [&] { return !f.hud.has_active_special_queue(); });
        std::vector<TileCoord> planted;
        for (const auto& cmd : f.sink.commands) {
            if (cmd.type == CommandType::GroupSpecial) planted.push_back({cmd.tile_x, cmd.tile_y});
        }
        ASSERT_EQ(planted, (std::vector<TileCoord>{{20, 19}, {20, 20}, {20, 21}}));
        for (int y = 19; y <= 21; ++y) {
            ASSERT_TRUE(f.sim.has_bomb_at({20, y}));
        }
        ASSERT_GT(f.sim.get_unit(id).hp, 0u);
    } TEST_END();

    TEST_CASE("Press tile chooses a single edit for the whole stroke in both HUD layouts") {
        for (bool modern : {false, true}) {
            for (auto type : {AntType::Fire, AntType::Bomber, AntType::Swimmer}) {
                HudFixture f;
                f.hud.set_modern_3d_hud(modern);
                f.cam.set_view(f.hud.layout().view());
                f.look_at(20, 20);
                if (type == AntType::Swimmer) {
                    for (int y = 19; y <= 21; ++y)
                        for (int x = 18; x <= 22; ++x) f.sim.set_terrain(x, y, TERRAIN_WATER);
                }
                const auto id = f.sim.spawn_unit(0, type, {20, 23});
                f.sim.tick();
                f.hud.set_selected_ant_ids({id});
                const auto& queue = f.hud.special_queue();
                f.right_drag_tiles({{18, 19}, {22, 19}});
                ASSERT_EQ(queue.pending_tile_count(), 5u);
                f.right_drag_tiles({{19, 19}, {20, 19}});
                ASSERT_EQ(queue.pending_tile_count(), 2u);
                f.click_tile(20, 19, SDL_BUTTON_RIGHT);
                ASSERT_EQ(queue.pending_tile_count(), 1u);
                f.click_tile(21, 19, SDL_BUTTON_RIGHT, SDL_KMOD_LCTRL);
                ASSERT_EQ(queue.pending_tile_count(), 2u);
                f.click_tile(21, 19, SDL_BUTTON_RIGHT, SDL_KMOD_LCTRL);
                ASSERT_EQ(queue.pending_tile_count(), 1u);
                f.right_drag_tiles({{18, 19}, {22, 19}}, SDL_KMOD_LCTRL);
                ASSERT_EQ(queue.pending_tile_count(), 5u);
                f.right_drag_tiles({{18, 19}, {18, 21}}, SDL_KMOD_LCTRL);
                ASSERT_EQ(queue.pending_tile_count(), 4u);
                f.right_drag_tiles({{19, 19}, {20, 20}}, SDL_KMOD_LSHIFT);
                ASSERT_EQ(queue.pending_tile_count(), 4u);
                ASSERT_FALSE(queue.planned(0, {id}, {22, 19}));
                constexpr uint16_t box = SDL_KMOD_LCTRL | SDL_KMOD_LSHIFT;
                f.right_drag_tiles({{21, 21}, {20, 20}}, box);
                ASSERT_EQ(queue.pending_tile_count(), 7u);
                f.right_drag_tiles({{21, 21}, {19, 20}}, box);
                ASSERT_EQ(queue.pending_tile_count(), 2u);
                ASSERT_TRUE(queue.planned(0, {id}, {19, 19}));
                ASSERT_TRUE(queue.planned(0, {id}, {20, 19}));
            }
        }
    } TEST_END();

    TEST_CASE("Replacing a path with one tile cancels the extra walker") {
        HudFixture f;
        const auto a = f.sim.spawn_unit(0, AntType::Fire, {18, 23});
        const auto b = f.sim.spawn_unit(0, AntType::Fire, {22, 23});
        f.sim.tick();
        f.hud.set_selected_ant_ids({a, b});
        f.right_drag_tiles({{18, 19}, {22, 19}});
        ASSERT_EQ(f.sink.commands.size(), 2u);
        f.click_tile(20, 20, SDL_BUTTON_RIGHT);
        ASSERT_EQ(f.hud.special_queue().pending_tile_count(), 1u);
        ASSERT_EQ(f.sink.commands.size(), 4u);
        ASSERT_EQ(f.sink.commands.back().type, CommandType::GroupMove);
        ASSERT_NE(f.sink.commands[2].ants.front(), f.sink.commands.back().ants.front());
    } TEST_END();

    TEST_CASE("2.6 Ctrl-erasing pending tiles preserves unrelated work and the current assignment") {
        HudFixture f;
        const auto id = f.sim.spawn_unit(0, AntType::Fire, {18, 23});
        f.sim.tick();
        f.hud.set_selected_ant_ids({id});
        f.right_drag_tiles({{18, 19}, {22, 19}});
        f.right_drag_tiles({{20, 19}, {21, 19}}, SDL_KMOD_LCTRL);
        ASSERT_EQ(f.hud.special_queue().jobs().front().pending_tiles,
                  (std::vector<TileCoord>{{19, 19}, {22, 19}}));
        f.click_tile(19, 19, SDL_BUTTON_RIGHT, SDL_KMOD_LCTRL);
        ASSERT_EQ(f.hud.special_queue().pending_tile_count(), 2u);
        ASSERT_EQ(f.sink.commands.size(), 1u);
        f.step_ticks(800, [&] { return !f.hud.has_active_special_queue(); });
        ASSERT_EQ(f.sink.commands.size(), 2u);
        ASSERT_EQ(f.sink.commands.back().tile_x, 22);
    } TEST_END();

    TEST_CASE("2.7 Fire and Bomber paint takes over after a live food grab") {
        for (const auto type : {AntType::Fire, AntType::Bomber}) {
            HudFixture f;
            FoodObject food;
            food.col = 21;
            food.row = 22;
            food.units = food.remaining = 4;
            food.value = 25;
            food.thresholds = {4, 3, 2, 1, 0};
            food.stage_tiles = {369, 370, 371, 372, 0x7FFE};
            f.sim.grid_mut().add_food_object(std::move(food));
            const auto id = f.sim.spawn_unit(0, type, {19, 22});
            f.sim.issue_move_order(id, {21, 22});
            f.step_ticks(100, [&] { return f.sim.get_unit(id).loco_action == AntUnit::kActionHarvest; });
            ASSERT_EQ(f.sim.get_unit(id).loco_action, AntUnit::kActionHarvest);
            f.hud.set_selected_ant_ids({id});
            f.right_drag_tiles({{19, 19}, {20, 19}});
            ASSERT_EQ(f.hud.special_queue().pending_tile_count(), 2u);
            f.step_ticks(30, [&] { return !f.sink.commands.empty(); });
            ASSERT_EQ(f.sink.commands.size(), 1u);
            ASSERT_EQ(f.sink.commands.front().type, CommandType::GroupSpecial);
            f.step_ticks(800, [&] { return !f.hud.has_active_special_queue(); });
            for (int x = 19; x <= 20; ++x) {
                ASSERT_TRUE(type == AntType::Fire ? f.sim.has_fire_at({x, 19}) : f.sim.has_bomb_at({x, 19}));
            }
        }
    } TEST_END();

    TEST_CASE("2.8 Shift box zigzags and Ctrl-click chooses the next actual dispatch") {
        HudFixture f;
        const auto id = f.sim.spawn_unit(0, AntType::Fire, {18, 23});
        f.sim.tick();
        f.hud.set_selected_ant_ids({id});
        f.right_drag_tiles({{20, 20}, {18, 18}}, SDL_KMOD_LSHIFT);
        ASSERT_EQ(f.sink.commands.size(), 1u);
        ASSERT_EQ(f.hud.special_queue().jobs().front().pending_tiles,
                  (std::vector<TileCoord>{{19, 18}, {20, 18}, {20, 19}, {19, 19},
                                          {18, 19}, {18, 20}, {19, 20}, {20, 20}}));
        f.step_ticks(30, [&] { return f.sim.get_unit(id).state == UnitState::Walking; });
        ASSERT_EQ(f.sim.get_unit(id).state, UnitState::Walking);
        RecordingRenderer rec;
        ants::assets::AssetArchive empty_assets;
        f.hud.render(rec, empty_assets, f.sim.get_world_state(), f.cam);
        ASSERT_TRUE(f.highlighted(rec, {18, 18}));
        ASSERT_FALSE(f.highlighted(rec, {19, 18}));
        f.click_tile(18, 18, SDL_BUTTON_LEFT, SDL_KMOD_LCTRL);
        ASSERT_EQ(f.sink.commands.size(), 1u);
        ASSERT_TRUE(f.hud.has_active_special_queue());
        f.click_tile(20, 20, SDL_BUTTON_LEFT, SDL_KMOD_LCTRL);
        rec.clear_records();
        f.hud.render(rec, empty_assets, f.sim.get_world_state(), f.cam);
        ASSERT_TRUE(f.highlighted(rec, {20, 20}));
        ASSERT_FALSE(f.highlighted(rec, {18, 18}));
        const auto& job = f.hud.special_queue().jobs().front();
        ASSERT_EQ(job.pending_tiles.front(), (TileCoord{18, 18}));
        ASSERT_EQ(job.squad.front().tile, (TileCoord{20, 20}));
        ASSERT_EQ(f.sink.commands.size(), 2u);
        ASSERT_EQ(f.sink.commands.back().tile_x, 20);
        ASSERT_EQ(f.sink.commands.back().tile_y, 20);
    } TEST_END();

    TEST_CASE("Ctrl-right-click erases one pending tile or redirects a walking Bomber") {
        HudFixture f;
        const auto id = f.sim.spawn_unit(0, AntType::Bomber, {20, 16});
        f.sim.tick();
        f.hud.set_selected_ant_ids({id});
        f.right_drag_tiles({{18, 20}, {20, 20}});
        f.step_ticks(30, [&] { return f.sim.get_unit(id).state == UnitState::Walking; });
        ASSERT_EQ(f.sim.get_unit(id).state, UnitState::Walking);
        f.click_tile(19, 20, SDL_BUTTON_RIGHT, SDL_KMOD_LCTRL);
        ASSERT_EQ(f.sink.commands.size(), 1u);
        ASSERT_EQ(f.hud.special_queue().pending_tile_count(), 2u);
        f.click_tile(18, 20, SDL_BUTTON_RIGHT, SDL_KMOD_LCTRL);
        ASSERT_EQ(f.sink.commands.size(), 2u);
        ASSERT_EQ(f.sink.commands.back().type, CommandType::GroupSpecial);
        ASSERT_EQ(f.sink.commands.back().tile_x, 20);
        f.step_ticks(400, [&] { return !f.hud.has_active_special_queue(); });
        ASSERT_FALSE(f.hud.has_active_special_queue());
        ASSERT_FALSE(f.sim.has_bomb_at({18, 20}));
        ASSERT_FALSE(f.sim.has_bomb_at({19, 20}));
        ASSERT_TRUE(f.sim.has_bomb_at({20, 20}));
    } TEST_END();

    TEST_CASE("Ctrl-right-click cancels the last walking order") {
        HudFixture f;
        const auto id = f.sim.spawn_unit(0, AntType::Bomber, {18, 16});
        f.sim.tick();
        f.hud.set_selected_ant_ids({id});
        f.right_drag_tiles({{18, 20}, {19, 20}});
        f.step_ticks(30, [&] { return f.sim.get_unit(id).state == UnitState::Walking; });
        ASSERT_EQ(f.sim.get_unit(id).state, UnitState::Walking);
        f.click_tile(19, 20, SDL_BUTTON_RIGHT, SDL_KMOD_LCTRL);
        f.click_tile(18, 20, SDL_BUTTON_RIGHT, SDL_KMOD_LCTRL);
        ASSERT_FALSE(f.hud.has_active_special_queue());
        ASSERT_EQ(f.sink.commands.back().type, CommandType::GroupMove);
        f.step_ticks(200, [] { return false; });
        ASSERT_FALSE(f.sim.has_bomb_at({18, 20}));
        ASSERT_FALSE(f.sim.has_bomb_at({19, 20}));
    } TEST_END();

    TEST_CASE("2.9 Bomber retreats toward the nearer end when both corridor ends are exits") {
        HudFixture f;
        for (int y = 19; y <= 21; ++y) {
            f.sim.set_terrain(19, y, TERRAIN_OBSTACLE);
            f.sim.set_terrain(21, y, TERRAIN_OBSTACLE);
        }
        const auto id = f.sim.spawn_unit(0, AntType::Bomber, {20, 23});
        f.sim.tick();
        f.hud.set_selected_ant_ids({id});
        f.right_drag_tiles({{20, 19}, {20, 21}});
        ASSERT_EQ(f.sink.commands.size(), 1u);
        ASSERT_EQ(f.sink.commands.front().tile_y, 19);
        ASSERT_EQ(f.hud.special_queue().jobs().front().pending_tiles,
                  (std::vector<TileCoord>{{20, 20}, {20, 21}}));

        RecordingRenderer rec;
        ants::assets::AssetArchive empty_assets;
        f.step_ticks(30, [&] { return f.sim.get_unit(id).state == UnitState::Walking; });
        ASSERT_EQ(f.sim.get_unit(id).state, UnitState::Walking);
        f.hud.render(rec, empty_assets, f.sim.get_world_state(), f.cam);
        ASSERT_TRUE(f.highlighted(rec, {20, 19}));
        ASSERT_FALSE(f.highlighted(rec, {20, 20}));

        f.step_ticks(200, [&] { return f.sim.get_unit(id).state == UnitState::PlantingBomb; });
        ASSERT_EQ(f.sim.get_unit(id).state, UnitState::PlantingBomb);
        rec.clear_records();
        f.hud.render(rec, empty_assets, f.sim.get_world_state(), f.cam);
        ASSERT_FALSE(f.highlighted(rec, {20, 19}));
        // The casting Bomber occupies the next target, so no other tile is promoted.
        ASSERT_FALSE(f.highlighted(rec, {20, 20}));
        ASSERT_FALSE(f.highlighted(rec, {20, 21}));
    } TEST_END();

    TEST_CASE("2.10 Swimmer completes a water box without losing occupied tiles") {
        HudFixture f;
        for (int x = 19; x <= 21; ++x) {
            for (int y = 19; y <= 21; ++y) f.sim.set_terrain(x, y, TERRAIN_WATER);
        }
        const auto id = f.sim.spawn_unit(0, AntType::Swimmer, {20, 20});
        f.sim.tick();
        f.hud.set_selected_ant_ids({id});
        f.right_drag_tiles({{19, 19}, {21, 21}}, SDL_KMOD_LSHIFT);
        bool exited_water = false;
        f.step_ticks(2400, [&] {
            exited_water |= f.sim.get_unit(id).state == UnitState::ExitingWater;
            return !f.hud.has_active_special_queue();
        });
        ASSERT_TRUE(exited_water);
        ASSERT_FALSE(f.hud.has_active_special_queue());
        for (const auto tile : rasterize_tile_rect({19, 19}, {21, 21})) {
            ASSERT_TRUE(f.sim.grid().get_cell(tile).has_completed_bridge());
        }
    } TEST_END();

    TEST_CASE("2.11 Damage cancels the paint order even after recovery") {
        HudFixture f;
        const auto id = f.sim.spawn_unit(0, AntType::Bomber, {20, 16});
        f.sim.tick();
        f.hud.set_selected_ant_ids({id});
        f.right_drag_tiles({{19, 20}, {21, 20}});
        ASSERT_TRUE(f.hud.has_active_special_queue());
        ASSERT_TRUE(f.sim.set_unit_hp_for_scenario(id, f.sim.get_unit(id).hp - 1));
        f.step_ticks(1, [] { return false; });
        ASSERT_FALSE(f.hud.has_active_special_queue());
        f.step_ticks(300, [] { return false; });
        ASSERT_EQ(f.sink.commands.size(), 1u);
    } TEST_END();

    TEST_CASE("2.11b Engagement removes only the affected squad member before damage") {
        HudFixture f;
        const auto first = f.sim.spawn_unit(0, AntType::Fire, {18, 16});
        const auto second = f.sim.spawn_unit(0, AntType::Fire, {21, 16});
        f.sim.tick();
        f.hud.set_selected_ant_ids({first, second});
        f.right_drag_tiles({{18, 20}, {21, 20}});
        f.sim.get_unit(first).engaged = true;
        f.sim.tick();
        f.hud.tick_special_queue(f.sim);
        ASSERT_TRUE(f.hud.has_active_special_queue());
        const auto& squad = f.hud.special_queue().jobs().front().squad;
        ASSERT_EQ(squad.size(), 1u);
        ASSERT_EQ(squad.front().ant_id, second);
    } TEST_END();

    TEST_CASE("Bomber avoids a walkable pocket when stepping off a painted tile") {
        HudFixture f;
        for (auto t : {TileCoord{19, 19}, TileCoord{21, 19}, TileCoord{19, 20}, TileCoord{21, 20}, TileCoord{19, 21},
                       TileCoord{21, 21}, TileCoord{20, 22}}) {
            f.sim.set_terrain(t.x, t.y, TERRAIN_OBSTACLE);
        }
        const auto id = f.sim.spawn_unit(0, AntType::Bomber, {20, 20});
        f.sim.tick();
        f.hud.set_selected_ant_ids({id});
        f.right_drag_tiles({{20, 20}, {20, 18}});
        ASSERT_EQ(f.sink.commands.size(), 1u);
        ASSERT_EQ(f.sink.commands.front().type, CommandType::GroupMove);
        ASSERT_EQ(f.sink.commands.front().tile_y, 19);
    } TEST_END();

    TEST_CASE("Bomber clears a 5x5 box clipped by a western hill and southern water and escapes") {
        for (bool muddy_center : {false, true}) {
            HudFixture f;
            f.sim.set_anthill(0, {15, 19});
            auto mud = [&](uint32_t x, uint32_t y) {
                auto& cell = f.sim.grid_mut().get_cell_mut(x, y);
                cell.is_mud = true;
                cell.surface_type = SurfaceType::Mud;
            };
            for (int x = 19; x <= 22; ++x) f.sim.set_terrain(x, 22, TERRAIN_WATER);
            f.sim.set_terrain(22, 21, TERRAIN_WATER);
            // Mud is walkable but cannot hold a bomb. All eight neighbors can
            // be planted, leaving a false exit right in the center.
            if (muddy_center) mud(20, 20);
            std::vector<TileCoord> targets;
            for (auto t : rasterize_tile_rect({18, 18}, {22, 22})) {
                if (is_group_special_tile_valid(f.sim, 0, GroupSpecialKind::BomberPlant, t)) targets.push_back(t);
            }
            ASSERT_EQ(targets.size(), muddy_center ? 15u : 16u);
            const auto id = f.sim.spawn_unit(0, AntType::Bomber, {20, 20});
            f.sim.tick();
            f.hud.set_selected_ant_ids({id});
            f.right_drag_tiles({{18, 18}, {22, 22}}, SDL_KMOD_LSHIFT);
            f.step_ticks(3000, [&] { return !f.hud.has_active_special_queue(); });
            ASSERT_FALSE(f.hud.has_active_special_queue());
            for (auto t : targets) ASSERT_TRUE(f.sim.has_bomb_at(t));

            const auto& ant = f.sim.get_unit(id);
            ASSERT_GT(ant.hp, 0u);
            const auto& grid = f.sim.grid();
            std::vector<TileCoord> reachable{{ant.pixel_x / 32, ant.pixel_y / 32}};
            bool escaped = false;
            for (size_t i = 0; i < reachable.size() && !escaped; ++i) {
                const auto t = reachable[i];
                for (auto d : {TileCoord{1, 0}, TileCoord{-1, 0}, TileCoord{0, 1}, TileCoord{0, -1}}) {
                    const TileCoord n{t.x + d.x, t.y + d.y};
                    if (!grid.in_bounds(n) || std::find(reachable.begin(), reachable.end(), n) != reachable.end()) continue;
                    const auto& cell = grid.get_cell(n);
                    if (!cell.is_passable() || grid.is_solid_object(n) || cell.has_bomb() ||
                        cell.has_fire() || cell.has_reserved()) continue;
                    reachable.push_back(n);
                    if (n.x < 18 || n.x > 22 || n.y < 18 || n.y > 22) escaped = true;
                }
            }
            ASSERT_TRUE(escaped);
        }
    } TEST_END();

    TEST_CASE("2.12 Open bomb box backs out one row at a time without perimeter laps") {
        for (const TileCoord start : {TileCoord{20, 16}, TileCoord{20, 23}, TileCoord{16, 19}, TileCoord{23, 20}}) {
            HudFixture f;
            const auto id = f.sim.spawn_unit(0, AntType::Bomber, start);
            f.sim.tick();
            f.hud.set_selected_ant_ids({id});
            f.right_drag_tiles({{18, 18}, {21, 21}}, SDL_KMOD_LSHIFT);
            auto expected = rasterize_tile_rect({18, 18}, {21, 21});
            if (start.y < 20) {
                for (auto& t : expected) t.y = 39 - t.y;
            }
            if (start.x > 21) {
                for (auto& t : expected) t.x = 39 - t.x;
            }
            size_t planted = 0;
            int steps = 0;
            int longest_leg = 0;
            TileCoord prev = start;
            f.step_ticks(2000, [&] {
                const auto& a = f.sim.get_unit(id);
                const TileCoord cur{a.pixel_x / 32, a.pixel_y / 32};
                if (cur != prev) ++steps;
                prev = cur;
                if (planted < expected.size() && f.sim.has_bomb_at(expected[planted])) {
                    if (planted > 0) longest_leg = std::max(longest_leg, steps);
                    ++planted;
                    steps = 0;
                }
                return !f.hud.has_active_special_queue();
            });
            ASSERT_FALSE(f.hud.has_active_special_queue());
            ASSERT_EQ(planted, 16u);
            ASSERT_EQ(longest_leg, 1);
            std::vector<TileCoord> orders;
            for (const auto& cmd : f.sink.commands) {
                if (cmd.type == CommandType::GroupSpecial) orders.push_back({cmd.tile_x, cmd.tile_y});
            }
            ASSERT_EQ(orders, expected);
            for (const auto tile : expected) ASSERT_TRUE(f.sim.has_bomb_at(tile));
            ASSERT_GT(f.sim.get_unit(id).hp, 0u);
        }
    } TEST_END();

    TEST_CASE("3.1 Single-tile group placement, jitter and mixed rejection") {
        HudFixture f;
        const uint32_t b1 = f.sim.spawn_unit(0, AntType::Bomber, TileCoord{16, 20});
        const uint32_t b2 = f.sim.spawn_unit(0, AntType::Bomber, TileCoord{17, 20});
        const uint32_t f1 = f.sim.spawn_unit(0, AntType::Fire, TileCoord{18, 20});
        f.sim.tick();
        f.look_at(20, 20);

        // A fresh click assigns exactly one Bomber.
        f.hud.set_selected_ant_ids({b1, b2});
        f.sink.commands.clear();
        f.click_tile(22, 20, SDL_BUTTON_RIGHT);
        ASSERT_EQ(f.sink.commands.size(), 1u);
        ASSERT_EQ(f.sink.commands[0].type, CommandType::GroupSpecial);

        // Small <= 4px jitter on single Bomber stays a normal single right-click (plant), never enters drag-paint.
        f.hud.select_ant(b1, false);
        f.sink.commands.clear();
        const int32_t bx = f.tile_sx(21);
        const int32_t by = f.tile_sy(20);
        f.hud.handle_mouse_down(bx, by, SDL_BUTTON_RIGHT, f.sim, f.cam);
        f.hud.handle_mouse_motion(bx + 2, by - 2, f.sim, f.cam);
        ASSERT_FALSE(f.hud.is_special_painting());
        f.hud.handle_mouse_up(bx + 2, by - 2, SDL_BUTTON_RIGHT, f.sim, f.cam);
        ASSERT_EQ(f.sink.commands.size(), 1u);
        ASSERT_EQ(f.sink.commands[0].type, CommandType::GroupSpecial);

        // Shift-group of 1 Bomber (panel 4) plain right-click on friendly bomb starts a defuse plan.
        const uint32_t bomb_planter = f.sim.spawn_unit(0, AntType::Bomber, TileCoord{23, 20});
        f.sim.tick();
        ASSERT_TRUE(f.sim.plant_bomb(bomb_planter, TileCoord{24, 20}, true));
        f.hud.select_ant(b1, true);
        f.sink.commands.clear();
        f.click_tile(24, 20, SDL_BUTTON_RIGHT);
        ASSERT_EQ(f.sink.commands.size(), 1u);
        ASSERT_EQ(f.sink.commands[0].type, CommandType::GroupSpecial);

        // Mixed Fire + Bomber drag does NOT arm paint and emits plain GroupMove.
        f.hud.set_selected_ant_ids({b1, f1});
        f.sink.commands.clear();
        f.right_drag_tiles({{20, 22}, {23, 22}});
        // The nearer Bomber kept the first order and was not selected for the move.
        ASSERT_EQ(f.hud.special_queue().pending_tile_count(), 1u);
        ASSERT_TRUE(f.hud.special_queue().planned(0, {b2}, {22, 20}));
        ASSERT_EQ(f.sink.commands.size(), 1u);
        ASSERT_EQ(f.sink.commands[0].type, CommandType::GroupMove);
    } TEST_END();

    TEST_CASE("3.2 Cancel via Esc / Left-Click, manual Stop/Move release, and dead-ant tile recovery") {
        HudFixture f;
        const uint32_t f1 = f.sim.spawn_unit(0, AntType::Fire, TileCoord{18, 22});
        const uint32_t f2 = f.sim.spawn_unit(0, AntType::Fire, TileCoord{20, 22});
        f.sim.tick();
        f.hud.set_selected_ant_ids({f1, f2});
        f.look_at(20, 20);

        // Esc cancels active paint without deselecting ants or issuing commands.
        f.sink.commands.clear();
        f.hud.handle_mouse_down(f.tile_sx(18), f.tile_sy(19), SDL_BUTTON_RIGHT, f.sim, f.cam);
        f.hud.handle_mouse_motion(f.tile_sx(21), f.tile_sy(19), f.sim, f.cam);
        ASSERT_TRUE(f.hud.is_special_painting());
        ASSERT_TRUE(f.hud.handle_key_down(SDLK_ESCAPE, f.sim, f.cam));
        ASSERT_FALSE(f.hud.is_special_painting());
        ASSERT_EQ(f.hud.get_selected_ant_ids().size(), 2u);
        f.hud.handle_mouse_up(f.tile_sx(21), f.tile_sy(19), SDL_BUTTON_RIGHT, f.sim, f.cam);
        ASSERT_TRUE(f.sink.commands.empty());

        // Left-Click cancels active paint cleanly and swallows its own Left-Up without deselecting.
        f.hud.handle_mouse_down(f.tile_sx(18), f.tile_sy(19), SDL_BUTTON_RIGHT, f.sim, f.cam);
        f.hud.handle_mouse_motion(f.tile_sx(21), f.tile_sy(19), f.sim, f.cam);
        ASSERT_TRUE(f.hud.is_special_painting());
        ASSERT_TRUE(f.hud.handle_mouse_down(f.tile_sx(19), f.tile_sy(19), SDL_BUTTON_LEFT, f.sim, f.cam));
        ASSERT_FALSE(f.hud.is_special_painting());
        ASSERT_TRUE(f.hud.handle_mouse_up(f.tile_sx(19), f.tile_sy(19), SDL_BUTTON_LEFT, f.sim, f.cam));
        ASSERT_EQ(f.hud.get_selected_ant_ids().size(), 2u);
        f.hud.handle_mouse_up(f.tile_sx(21), f.tile_sy(19), SDL_BUTTON_RIGHT, f.sim, f.cam);
        ASSERT_TRUE(f.sink.commands.empty());

        // Stop releases ants from queued special job immediately.
        f.right_drag_tiles({{18, 19}, {21, 19}});
        ASSERT_TRUE(f.hud.has_active_special_queue());
        f.hud.stop_selected(f.sim);
        ASSERT_FALSE(f.hud.has_active_special_queue());

        // Ant death mid-job: surviving squadmate covers fallen ant's unfinished tile!
        f.sim.tick();
        f.right_drag_tiles({{18, 18}, {20, 18}});
        ASSERT_TRUE(f.hud.has_active_special_queue());
        f.sim.tick();
        f.sim.kill_unit(f1);
        auto all_three = [&]() {
            return f.sim.has_fire_at(TileCoord{18, 18}) &&
                   f.sim.has_fire_at(TileCoord{19, 18}) &&
                   f.sim.has_fire_at(TileCoord{20, 18});
        };
        f.step_ticks(900, all_three);
        ASSERT_TRUE(all_three());
    } TEST_END();

    TEST_CASE("3.3 3-State Tactical Fog anti-leak and view-only replay refusal") {
        HudFixture f;
        f.sim.set_fog_of_war_enabled(true);
        f.sim.set_tactical_fog(true);

        const uint32_t b1 = f.sim.spawn_unit(0, AntType::Bomber, TileCoord{14, 14});
        const uint32_t b2 = f.sim.spawn_unit(0, AntType::Bomber, TileCoord{15, 14});
        const uint32_t enemy_b = f.sim.spawn_unit(1, AntType::Bomber, TileCoord{31, 30});
        f.sim.tick();

        // Reveal (30,30) by spawning and killing a scout, leaving (30,30) in Shroud (revealed, not visible).
        const uint32_t scout = f.sim.spawn_unit(0, AntType::Worker, TileCoord{30, 30});
        f.sim.tick();
        f.sim.kill_unit(scout);
        f.sim.tick();
        ASSERT_TRUE(f.sim.get_world_state().is_tile_revealed(30, 30));
        ASSERT_FALSE(f.sim.get_world_state().is_tile_visible(30, 30));

        // Enemy plants a hidden bomb on the shrouded tile (30, 30).
        ASSERT_TRUE(f.sim.plant_bomb(enemy_b, TileCoord{30, 30}, true));
        f.sim.tick();

        // Painting over shrouded hidden enemy bomb + unexplored tile (50,50) must NOT infer BomberDefuse or leak it.
        f.hud.set_selected_ant_ids({b1, b2});
        f.sink.commands.clear();
        const GroupSpecialDispatchResult res = f.hud.commit_group_special_tiles(
            f.sim, {TileCoord{30, 30}, TileCoord{50, 50}}, false);
        ASSERT_NE(res.kind, GroupSpecialKind::BomberDefuse);
        ASSERT_EQ(res.commands_sent, 0u);

        // View-only (replay) mode refuses painting and committing.
        f.hud.set_view_only(true);
        f.look_at(16, 16);
        f.right_drag_tiles({{16, 16}, {18, 16}});
        ASSERT_FALSE(f.hud.is_special_painting());
        ASSERT_FALSE(f.hud.has_active_special_queue());
    } TEST_END();

    TEST_CASE("4.0 Idle Swimmer highlights the first available water tile") {
        struct IgnoredSink final : CommandSink {
            CommandResult submit(const Command&) override { return {}; }
        } ignored;
        HudFixture f;
        f.hud.set_command_sink(&ignored);
        f.sim.set_terrain(19, 20, TERRAIN_WATER);
        f.sim.set_terrain(20, 20, TERRAIN_WATER);
        const auto id = f.sim.spawn_unit(0, AntType::Swimmer, {18, 20});
        f.sim.tick();
        f.hud.set_selected_ant_ids({id});
        f.right_drag_tiles({{19, 20}, {20, 20}});
        ASSERT_TRUE(f.hud.has_active_special_queue());
        const auto& job = f.hud.special_queue().jobs().front();
        ASSERT_FALSE(job.squad.front().dispatched);
        ASSERT_EQ(job.pending_tiles.front(), (TileCoord{19, 20}));
        f.sim.set_terrain(19, 20, TERRAIN_WALKABLE);
        RecordingRenderer rec;
        ants::assets::AssetArchive empty_assets;
        f.hud.render(rec, empty_assets, f.sim.get_world_state(), f.cam);
        ASSERT_FALSE(f.highlighted(rec, {19, 20}));
        ASSERT_TRUE(f.highlighted(rec, {20, 20}));
    } TEST_END();

    TEST_CASE("4.1 Overlay rendering: zero extra draw calls when idle, clipped preview/queue rects when active (2D & 3D)") {
        HudFixture f;
        const uint32_t f1 = f.sim.spawn_unit(0, AntType::Fire, TileCoord{18, 22});
        const uint32_t f2 = f.sim.spawn_unit(0, AntType::Fire, TileCoord{20, 22});
        f.sim.tick();
        f.hud.set_selected_ant_ids({f1, f2});
        f.look_at(20, 20);

        ants::assets::AssetArchive empty_assets;
        RecordingRenderer rec;

        // Baseline idle draw count in 2D Classic.
        f.hud.render(rec, empty_assets, f.sim.get_world_state(), f.cam);
        const size_t idle_rects_2d = rec.rects.size();
        const int idle_clips_2d = rec.clip_set_calls;

        // Active 3-tile paint preview adds clipped fill_rect + draw_rect calls (3 * 2 = 6).
        f.hud.handle_mouse_down(f.tile_sx(19), f.tile_sy(19), SDL_BUTTON_RIGHT, f.sim, f.cam);
        f.hud.handle_mouse_motion(f.tile_sx(21), f.tile_sy(19), f.sim, f.cam);
        ASSERT_TRUE(f.hud.is_special_painting());
        rec.clear_records();
        f.hud.render(rec, empty_assets, f.sim.get_world_state(), f.cam);
        ASSERT_EQ(rec.rects.size(), idle_rects_2d + 6u);
        ASSERT_EQ(rec.clip_set_calls, idle_clips_2d + 1);

        // Release to commit -> active queue also renders clipped overlays.
        f.hud.handle_mouse_up(f.tile_sx(21), f.tile_sy(19), SDL_BUTTON_RIGHT, f.sim, f.cam);
        ASSERT_TRUE(f.hud.has_active_special_queue());
        rec.clear_records();
        f.hud.render(rec, empty_assets, f.sim.get_world_state(), f.cam);
        ASSERT_GT(rec.rects.size(), idle_rects_2d);
        const auto& job = f.hud.special_queue().jobs().front();
        ASSERT_EQ(job.squad.size(), 2u);
        for (const auto& task : job.squad) {
            ASSERT_TRUE(task.dispatched);
            ASSERT_TRUE(f.highlighted(rec, task.tile));
        }
        ASSERT_EQ(job.pending_tiles.size(), 1u);
        ASSERT_FALSE(f.highlighted(rec, job.pending_tiles.front()));

        // Modern 3D HUD mode renders overlay as well and emits zero overlay clips when cleared.
        f.hud.set_modern_3d_hud(true);
        f.cam.set_view(f.hud.layout().view());
        rec.clear_records();
        f.hud.render(rec, empty_assets, f.sim.get_world_state(), f.cam);
        const size_t active_rects_3d = rec.rects.size();
        f.hud.stop_selected(f.sim);
        ASSERT_FALSE(f.hud.has_active_special_queue());
        rec.clear_records();
        f.hud.render(rec, empty_assets, f.sim.get_world_state(), f.cam);
        ASSERT_LT(rec.rects.size(), active_rects_3d);
    } TEST_END();

    std::cout << "\nSummary: " << (g_test_count - g_test_failures) << "/" << g_test_count
              << " passed (" << g_assert_count << " assertions)\n";
    return g_test_failures == 0 ? 0 : 1;
}
