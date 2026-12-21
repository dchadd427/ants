// Issue #74: Fair Fog-of-War Bots — Zero-Peeking FogMemory/BotView, Hard Anti-Cheat CI Guarantee,
// ExploreTask Scouting, Memory Refresh/Expiration, and Lifted Fog+Bot Guards.

#include "ants_ai/bot.hpp"
#include "ants_ai/bot_controller.hpp"
#include "ants_ai/bot_view.hpp"
#include "ants_ai/explore_task.hpp"
#include "ants_ai/fog_memory.hpp"
#include "ants_ai/standard_bot.hpp"
#include "ants_ai/worker_bot.hpp"
#include "ants_assets/lvl_parser.hpp"
#include "ants_net/lobby.hpp"
#include "ants_net/protocol.hpp"
#include "ants_sim/sim_engine.hpp"
#include "ants_test_paths.hpp"
#include "test_assert.hpp"

#include <algorithm>
#include <cstdint>
#include <iostream>
#include <memory>
#include <string>
#include <utility>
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

struct RecordedCommand {
    uint64_t tick{0};
    uint8_t type{0};
    uint8_t issuer{0};
    int16_t tile_x{0};
    int16_t tile_y{0};
    uint8_t other_player{0};
    std::vector<uint32_t> ants;

    bool operator==(const RecordedCommand& o) const noexcept {
        return tick == o.tick && type == o.type && issuer == o.issuer &&
               tile_x == o.tile_x && tile_y == o.tile_y &&
               other_player == o.other_player && ants == o.ants;
    }
};

class RecordingSink final : public ants::sim::CommandSink {
public:
    explicit RecordingSink(ants::sim::SimulationEngine& sim) : sim_(sim) {}
    ants::sim::CommandResult submit(const ants::sim::Command& cmd) override {
        log.push_back(RecordedCommand{
            sim_.current_tick(),
            static_cast<uint8_t>(cmd.type),
            cmd.issuer,
            cmd.tile_x,
            cmd.tile_y,
            cmd.other_player,
            cmd.ants
        });
        return sim_.apply_command(cmd);
    }
    std::vector<RecordedCommand> log;

private:
    ants::sim::SimulationEngine& sim_;
};

bool load_level_sim(ants::sim::SimulationEngine& sim, const std::string& map_name,
                    uint32_t seed, uint8_t roster_mask, bool fog_on,
                    ants::sim::FogMode fog_mode = ants::sim::FogMode::Tactical3State,
                    ants::sim::GameMode game_mode = ants::sim::GameMode::HighestScore) {
    ants::assets::LevelData level;
    const std::string path = std::string(ORIGINAL_ASSETS_DIR) + "/Maps/" + map_name;
    if (!level.load_from_file(path, nullptr, ants::assets::LevelLimits::for_play_extended())) {
        return false;
    }
    sim.set_game_mode(game_mode);
    sim.set_fog_of_war_enabled(fog_on);
    sim.set_fog_mode(fog_mode);
    sim.init(level, seed, roster_mask);
    return true;
}

uint32_t count_revealed(const ants::sim::SimulationEngine& sim, uint8_t team) {
    uint32_t n = 0u;
    const auto& g = sim.team_visibility_grid(team);
    for (uint8_t v : g) {
        if (v >= static_cast<uint8_t>(ants::sim::TileVisibility::Shroud)) ++n;
    }
    return n;
}

ants::sim::TileCoord find_tile_with_vis(const ants::sim::SimulationEngine& sim, uint8_t team,
                                        ants::sim::TileVisibility want, int32_t min_dist_from_own_ants) {
    const auto& grid = sim.grid();
    const auto& ws = sim.get_world_state();
    for (int32_t y = 2; y < static_cast<int32_t>(grid.height()) - 2; ++y) {
        for (int32_t x = 2; x < static_cast<int32_t>(grid.width()) - 2; ++x) {
            const ants::sim::TileCoord t{x, y};
            if (sim.tile_visibility(team, x, y) != static_cast<uint8_t>(want)) continue;
            if (!ants::ai::MapInfo::walkable(grid, team, t)) continue;
            if (grid.has_bomb_at(t) || grid.has_fire_at(t) || grid.has_powerup_at(t) || grid.get_cell(t).is_food) continue;
            bool near_ant = false;
            for (const auto& a : ws.ants) {
                if (a.player_id == team && t.chebyshev_dist({a.tile_x, a.tile_y}) < min_dist_from_own_ants) {
                    near_ant = true;
                    break;
                }
            }
            if (!near_ant) return t;
        }
    }
    return {-1, -1};
}

}  // namespace

int main(int argc, char* argv[]) {
    (void)argc;
    (void)argv;
    std::cout << "=== test_fog_bots ===\n";

    TEST_CASE("Explored start seeds a late bot from the starting map without hidden changes") {
        ants::sim::SimulationEngine sim;
        sim.set_explored_start(true);
        ASSERT_TRUE(load_level_sim(sim, "TREASURE.LVL", 235u, 0x03u, true));
        const auto t = find_tile_with_vis(sim, 0, ants::sim::TileVisibility::Shroud, 12);
        ASSERT_GE(t.x, 0);
        ASSERT_TRUE(sim.initial_layout() != nullptr);
        const auto& original = sim.initial_layout()->food_objects();
        ASSERT_FALSE(original.empty());
        bool depleted = false;
        for (size_t i = 0; i < original.size(); ++i) {
            const auto& food = original[i];
            if (!food.remaining || sim.tile_visibility(0, food.col, food.row) != 1) continue;
            bool changed = false;
            sim.grid_mut().take_food(static_cast<int32_t>(i), food.remaining, changed);
            depleted = true;
            break;
        }
        ASSERT_TRUE(depleted);
        sim.grid_mut().place_powerup(t.x, t.y, 2u);
        sim.tick();
        ASSERT_TRUE(sim.grid().has_powerup_at(t));
        const auto& world = sim.get_world_state();
        ASSERT_TRUE(world.explored_start && world.is_tile_revealed(t.x, t.y) && !world.is_tile_visible(t.x, t.y));
        ASSERT_FALSE(world.cells[static_cast<size_t>(t.y) * world.width + static_cast<size_t>(t.x)].has_powerup());
        ants::ai::FogMemory fog(0);
        fog.sync(sim);
        const auto view = ants::ai::BotView::build(sim, 0, &fog.map(), &fog);
        ASSERT_TRUE(fog.map().hill(1).present);
        ASSERT_TRUE(view.powerup_at(t) == nullptr);
        ASSERT_EQ(view.grid().food_objects().size(), original.size());
        for (size_t i = 0; i < original.size(); ++i) {
            ASSERT_EQ(view.grid().food_objects()[i].remaining, original[i].remaining);
        }
        for (const auto& cell : view.grid().cells()) ASSERT_EQ(cell.occupant_ant_id, -1);
        for (const auto& ant : view.others()) ASSERT_TRUE(view.is_tile_visible(ant.tile));

        // Replace a starting power-up with a hidden enemy trap before either viewer looks.
        ants::assets::LevelData level;
        ASSERT_TRUE(level.load_from_file(std::string(ORIGINAL_ASSETS_DIR) + "/Maps/TREASURE.LVL"));
        const size_t index = static_cast<size_t>(t.y) * level.width + static_cast<size_t>(t.x);
        level.layer2_interactive[index] = ants::assets::MapCell{64u, 1u, 0u};
        sim.init(level, 235u, 0x03u);
        ASSERT_TRUE(sim.grid().has_powerup_at(t));
        sim.grid_mut().clear_powerup(t.x, t.y);
        sim.grid_mut().place_bomb(static_cast<uint32_t>(t.x), static_cast<uint32_t>(t.y), 1u);
        sim.tick();
        ASSERT_TRUE(sim.grid().has_bomb_at(t));
        ASSERT_TRUE(sim.get_world_state().cells[index].has_powerup());
        const auto late = ants::ai::BotView::build(sim, 0);
        ASSERT_TRUE(late.powerup_at(t) != nullptr);
        ASSERT_FALSE(late.grid().has_bomb_at(t));
        sim.spawn_unit(0, ants::sim::AntType::Worker, {t.x + 1, t.y});
        sim.tick();
        ASSERT_TRUE(sim.get_world_state().is_tile_visible(t.x, t.y));
        ASSERT_TRUE(sim.get_world_state().cells[index].has_bomb());
        ASSERT_TRUE(ants::ai::BotView::build(sim, 0).powerup_at(t) == nullptr);
    } TEST_END();

    TEST_CASE("FogMemory & BotView strictly enforce 0=Unexplored, 1=Shroud, 2=Active Vision with zero peeking") {
        ants::sim::SimulationEngine sim;
        sim.init_test_world(48u, 48u, 123u);
        sim.set_fog_of_war_enabled(true);
        sim.set_fog_mode(ants::sim::FogMode::Tactical3State);

        // Team 0 hill at (4, 4); Team 1 hill far away at (36, 36) in Unexplored fog.
        sim.grid_mut().set_anthill(0u, {4, 4});
        sim.grid_mut().set_anthill(1u, {36, 36});

        // Place food pile & power-up & enemy ant & enemy bomb & enemy fire at far Unexplored area (32, 32..35).
        ants::sim::FoodObject hidden_food{};
        hidden_food.col = 32u;
        hidden_food.row = 32u;
        hidden_food.units = 10u;
        hidden_food.remaining = 10u;
        hidden_food.value = 50u;
        hidden_food.thresholds = {10u, 0u};
        hidden_food.stage_tiles = {196u, ants::sim::TILE_EMPTY};
        sim.grid_mut().add_food_object(hidden_food);
        sim.grid_mut().place_powerup(33, 32, static_cast<uint8_t>(ants::sim::AntType::Combat));
        sim.grid_mut().place_bomb(34u, 32u, 1u);
        sim.grid_mut().place_firewall(35u, 32u, 1u);
        sim.spawn_unit(1u, ants::sim::AntType::Combat, {33, 34});

        // Place a mid-distance food pile at (18, 18) that a scout will observe, then leave to Shroud!
        ants::sim::FoodObject mid_food{};
        mid_food.col = 18u;
        mid_food.row = 18u;
        mid_food.units = 8u;
        mid_food.remaining = 8u;
        mid_food.value = 40u;
        mid_food.thresholds = {8u, 0u};
        mid_food.stage_tiles = {196u, ants::sim::TILE_EMPTY};
        const int32_t mid_food_idx = sim.grid_mut().add_food_object(mid_food);
        ASSERT_GE(mid_food_idx, 0);

        const uint32_t scout_id = sim.spawn_unit(0u, ants::sim::AntType::Worker, {6, 8});
        sim.tick();

        ants::ai::FogMemory fog(0u);
        fog.sync(sim);
        ants::ai::BotView v0 = ants::ai::BotView::build(sim, 0u, &fog.map(), &fog);

        // 1. Unexplored tiles hide everything: enemy ant, enemy hill, hidden food, hidden power-up, hidden bomb, hidden fire!
        ASSERT_TRUE(v0.fog_of_war());
        ASSERT_EQ(v0.tile_visibility({32, 32}), static_cast<uint8_t>(ants::sim::TileVisibility::Unexplored));
        ASSERT_EQ(v0.others().size(), size_t{0});
        ASSERT_EQ(v0.piles().size(), size_t{0});
        ASSERT_EQ(v0.powerups().size(), size_t{0});
        ASSERT_EQ(v0.bombs().size(), size_t{0});
        ASSERT_EQ(v0.fire_walls().size(), size_t{0});
        ASSERT_TRUE(fog.map().hill(0u).present);
        ASSERT_FALSE(fog.map().hill(1u).present);
        ASSERT_FALSE(v0.grid().has_bomb_at({34, 32}));
        ASSERT_FALSE(v0.grid().has_fire_at({35, 32}));
        ASSERT_FALSE(v0.grid().has_powerup_at({33, 32}));

        // 2. Move scout to (18, 19) so (18, 18) enters Active Vision (2).
        sim.get_unit(scout_id).pos = {18, 19};
        sim.get_unit(scout_id).pixel_x = 18 * 32 + 16;
        sim.get_unit(scout_id).pixel_y = 19 * 32 + 16;
        sim.grid_mut().place_powerup(19, 18, static_cast<uint8_t>(ants::sim::AntType::Thief));
        sim.grid_mut().place_bomb(20u, 18u, 1u);
        sim.grid_mut().place_firewall(21u, 18u, 1u);
        sim.tick();

        fog.sync(sim);
        ants::ai::BotView v1 = ants::ai::BotView::build(sim, 0u, &fog.map(), &fog);
        ASSERT_EQ(v1.tile_visibility({18, 18}), static_cast<uint8_t>(ants::sim::TileVisibility::Visible));
        ASSERT_EQ(v1.piles().size(), size_t{1});
        ASSERT_EQ(v1.piles()[0].anchor, (ants::sim::TileCoord{18, 18}));
        ASSERT_EQ(v1.piles()[0].remaining, uint16_t{8});
        ASSERT_EQ(v1.powerups().size(), size_t{1});
        ASSERT_EQ(v1.bombs().size(), size_t{1});
        ASSERT_EQ(v1.fire_walls().size(), size_t{1});

        // Record Memory snapshot too.
        ants::ai::Memory mem;
        mem.update(v1, fog.map());
        ASSERT_EQ(mem.observed_piles().size(), size_t{1});
        ASSERT_EQ(mem.observed_piles()[0].remaining, uint16_t{8});

        // 3. Move scout back to (6, 8) so (18, 18) drops to Explored Shroud (1).
        sim.get_unit(scout_id).pos = {6, 8};
        sim.get_unit(scout_id).pixel_x = 6 * 32 + 16;
        sim.get_unit(scout_id).pixel_y = 8 * 32 + 16;
        sim.tick();

        // While (18, 18) is in Shroud (1), mutate it: enemy eats ALL food, enemy ant walks onto (18, 19).
        bool stage_changed = false;
        sim.grid_mut().take_food(mid_food_idx, 8u, stage_changed);
        sim.spawn_unit(1u, ants::sim::AntType::Thief, {18, 19});
        sim.tick();

        fog.sync(sim);
        ants::ai::BotView v2 = ants::ai::BotView::build(sim, 0u, &fog.map(), &fog);
        ASSERT_EQ(v2.tile_visibility({18, 18}), static_cast<uint8_t>(ants::sim::TileVisibility::Shroud));
        // Shroud MUST retain remembered food snapshot (remaining=8) without leaking live depletion,
        // and MUST hide live enemy ant, power-up, enemy bomb, and enemy fire wall!
        ASSERT_EQ(v2.piles().size(), size_t{1});
        ASSERT_EQ(v2.piles()[0].remaining, uint16_t{8});
        ASSERT_EQ(v2.others().size(), size_t{0});
        ASSERT_EQ(v2.powerups().size(), size_t{0});
        ASSERT_EQ(v2.bombs().size(), size_t{0});
        ASSERT_EQ(v2.fire_walls().size(), size_t{0});

        // 4. Scout returns to (18, 17) -> re-observes (18, 18) in Active Vision (2): depleted pile expires!
        sim.get_unit(scout_id).pos = {18, 17};
        sim.get_unit(scout_id).pixel_x = 18 * 32 + 16;
        sim.get_unit(scout_id).pixel_y = 17 * 32 + 16;
        sim.tick();

        fog.sync(sim);
        ants::ai::BotView v3 = ants::ai::BotView::build(sim, 0u, &fog.map(), &fog);
        ASSERT_EQ(v3.tile_visibility({18, 18}), static_cast<uint8_t>(ants::sim::TileVisibility::Visible));
        ASSERT_EQ(v3.piles().size(), size_t{0});
        ASSERT_EQ(v3.others().size(), size_t{1});  // Enemy Thief at (18, 19) is now in Active Vision!
        mem.update(v3, fog.map());
        ASSERT_EQ(mem.observed_piles().size(), size_t{0});  // Expired cleanly on re-observation!
    } TEST_END();

    TEST_CASE("Anti-Cheat CI Guarantee: mutating hidden Unexplored & Shroud enemies, bombs, fires, power-ups, and food yields bit-identical bot commands") {
        struct Variant {
            const char* label;
            const char* kind;
            ants::ai::Level level;
            ants::sim::FogMode mode;
        };
        const std::vector<Variant> variants = {
            {"standard-easy-tactical",   "standard", ants::ai::Level::Easy,   ants::sim::FogMode::Tactical3State},
            {"standard-medium-tactical", "standard", ants::ai::Level::Medium, ants::sim::FogMode::Tactical3State},
            {"standard-hard-tactical",   "standard", ants::ai::Level::Hard,   ants::sim::FogMode::Tactical3State},
            {"worker-hard-tactical",     "worker",   ants::ai::Level::Hard,   ants::sim::FogMode::Tactical3State},
            {"standard-hard-classic",    "standard", ants::ai::Level::Hard,   ants::sim::FogMode::Classic2State},
        };

        for (const Variant& var : variants) {
            ants::sim::SimulationEngine sim_a;
            ants::sim::SimulationEngine sim_b;
            ASSERT_TRUE(load_level_sim(sim_a, "TREASURE.LVL", 2026074u, 0x03u, true, var.mode));
            ASSERT_TRUE(load_level_sim(sim_b, "TREASURE.LVL", 2026074u, 0x03u, true, var.mode));

            // First create a genuine Explored Shroud region in BOTH worlds (for Tactical3State) by walking a
            // temporary scout ant out and teleporting it back before starting the bot controller.
            const auto& ws0 = sim_a.get_world_state();
            uint32_t probe_ant = 0u;
            ants::sim::TileCoord probe_orig{};
            for (const auto& a : ws0.ants) {
                if (a.player_id == 0u) {
                    probe_ant = a.id;
                    probe_orig = {a.tile_x, a.tile_y};
                    break;
                }
            }
            ASSERT_NE(probe_ant, 0u);
            const ants::sim::TileCoord shroud_spot = find_tile_with_vis(sim_a, 0u, ants::sim::TileVisibility::Unexplored, 10);
            ASSERT_GE(shroud_spot.x, 0);
            for (ants::sim::SimulationEngine* s : {&sim_a, &sim_b}) {
                auto& u = s->get_unit(probe_ant);
                u.pos = shroud_spot;
                u.pixel_x = shroud_spot.x * 32 + 16;
                u.pixel_y = shroud_spot.y * 32 + 16;
                s->tick();
                u.pos = probe_orig;
                u.pixel_x = probe_orig.x * 32 + 16;
                u.pixel_y = probe_orig.y * 32 + 16;
                s->tick();
            }

            // Now mutate sim_b ONLY on tiles strictly outside seat 0's Active Vision (both Unexplored AND Shroud!).
            int mutated_unexplored = 0;
            int mutated_shroud = 0;
            // 1. Mutate hidden Unexplored tiles far from seat 0's ants (distance >= 18 so bot never walks into them during the 40-tick window).
            for (int k = 0; k < 4; ++k) {
                const ants::sim::TileCoord t = find_tile_with_vis(sim_b, 0u, ants::sim::TileVisibility::Unexplored, 18 + k * 2);
                if (t.x < 0) continue;
                if (k == 0) sim_b.spawn_unit(1u, ants::sim::AntType::Combat, t);
                else if (k == 1) sim_b.grid_mut().place_bomb(static_cast<uint32_t>(t.x), static_cast<uint32_t>(t.y), 1u);
                else if (k == 2) sim_b.grid_mut().place_firewall(static_cast<uint32_t>(t.x), static_cast<uint32_t>(t.y), 1u);
                else sim_b.grid_mut().place_powerup(t.x, t.y, static_cast<uint8_t>(ants::sim::AntType::Thief));
                ++mutated_unexplored;
            }
            ASSERT_GE(mutated_unexplored, 3);

            // 2. Mutate hidden food piles in sim_b whose anchors are strictly Unexplored (0) or Shroud (1).
            int mutated_food = 0;
            for (size_t fi = 0; fi < sim_b.grid().food_objects().size(); ++fi) {
                const auto& fo = sim_b.grid().food_objects()[fi];
                if (fo.remaining == 0u) continue;
                if (sim_b.is_tile_visible_for(0u, static_cast<int32_t>(fo.col), static_cast<int32_t>(fo.row))) continue;
                // Only mutate piles far enough away that ants won't reveal them during this short window.
                if (probe_orig.chebyshev_dist({static_cast<int32_t>(fo.col), static_cast<int32_t>(fo.row)}) < 18) continue;
                bool sc = false;
                sim_b.grid_mut().take_food(static_cast<int32_t>(fi), fo.remaining, sc);
                ++mutated_food;
            }
            ASSERT_GT(mutated_food, 0);

            // 3. For Tactical3State, also mutate Explored Shroud (1) tiles (spawn enemy ant + enemy bomb + power-up).
            if (var.mode == ants::sim::FogMode::Tactical3State) {
                const ants::sim::TileCoord st = find_tile_with_vis(sim_b, 0u, ants::sim::TileVisibility::Shroud, 9);
                if (st.x >= 0) {
                    sim_b.spawn_unit(1u, ants::sim::AntType::Thief, st);
                    sim_b.grid_mut().place_bomb(static_cast<uint32_t>(st.x), static_cast<uint32_t>(st.y), 1u);
                    ++mutated_shroud;
                }
                ASSERT_GT(mutated_shroud, 0);
            }

            // Run identical BotController on sim_a and sim_b (seat 0 only; seat 1 stays idle so hidden enemies don't walk into vision).
            RecordingSink sink_a(sim_a);
            RecordingSink sink_b(sim_b);
            ants::ai::BotController ctrl_a(sim_a, 99991ull);
            ants::ai::BotController ctrl_b(sim_b, 99991ull);
            ctrl_a.set_start_hold(0u);
            ctrl_b.set_start_hold(0u);

            ants::ai::BotSpec spec{};
            spec.seat = 0u;
            spec.kind = var.kind;
            spec.level = var.level;
            std::string err_a;
            std::string err_b;
            ASSERT_TRUE(ctrl_a.add(spec, sink_a, err_a));
            ASSERT_TRUE(ctrl_b.add(spec, sink_b, err_b));

            // Tick long enough for Easy (100+60 ticks), Medium (20+24), Hard (4+8) to think and release orders,
            // while keeping mutated distant tiles strictly hidden!
            const int ticks = (var.level == ants::ai::Level::Easy) ? 180 : 50;
            for (int t = 0; t < ticks; ++t) {
                sim_a.tick();
                ctrl_a.on_tick(sim_a);
                sim_b.tick();
                ctrl_b.on_tick(sim_b);
            }

            ASSERT_GT(sink_a.log.size(), size_t{0});
            ASSERT_EQ(sink_a.log.size(), sink_b.log.size());
            for (size_t i = 0; i < std::min(sink_a.log.size(), sink_b.log.size()); ++i) {
                ASSERT_TRUE(sink_a.log[i] == sink_b.log[i]);
            }
        }
    } TEST_END();

    TEST_CASE("ExploreTask scouts dark fog, discovers hidden food piles, and scores points across Easy/Medium/Hard & WorkerBot") {
        struct Run {
            const char* map;
            const char* kind;
            ants::ai::Level level;
        };
        const std::vector<Run> runs = {
            {"TINY.LVL",     "standard", ants::ai::Level::Hard},
            {"TINY.LVL",     "standard", ants::ai::Level::Medium},
            {"TINY.LVL",     "standard", ants::ai::Level::Easy},
            {"TREASURE.LVL", "standard", ants::ai::Level::Hard},
            {"TINY.LVL",     "worker",   ants::ai::Level::Hard},
        };
        for (const Run& r : runs) {
            ants::sim::SimulationEngine sim;
            ASSERT_TRUE(load_level_sim(sim, r.map, 74001u, 0x03u, true, ants::sim::FogMode::Tactical3State));
            const uint32_t initial_revealed = count_revealed(sim, 0u);

            RecordingSink sink(sim);
            ants::ai::BotController ctrl(sim, 74001ull);
            ants::ai::BotSpec spec{};
            spec.seat = 0u;
            spec.kind = r.kind;
            spec.level = r.level;
            std::string err;
            ASSERT_TRUE(ctrl.add(spec, sink, err));

            for (int t = 0; t < 1400; ++t) {
                sim.tick();
                ctrl.on_tick(sim);
            }

            const uint32_t final_revealed = count_revealed(sim, 0u);
            const int32_t score = sim.get_world_state().player_scores[0];
            ASSERT_GT(final_revealed, initial_revealed + 60u);
            ASSERT_GT(score, 0);
        }
    } TEST_END();

    TEST_CASE("Kills187 with Fog of War scouts dark fog to locate hidden enemies without stalling") {
        ants::sim::SimulationEngine sim;
        ASSERT_TRUE(load_level_sim(sim, "TINY.LVL", 74187u, 0x03u, true,
                                   ants::sim::FogMode::Tactical3State, ants::sim::GameMode::Kills187));
        const uint32_t initial_revealed = count_revealed(sim, 0u);

        RecordingSink sink(sim);
        ants::ai::BotController ctrl(sim, 74187ull);
        ants::ai::BotSpec spec{};
        spec.seat = 0u;
        spec.kind = "standard";
        spec.level = ants::ai::Level::Hard;
        std::string err;
        ASSERT_TRUE(ctrl.add(spec, sink, err));

        for (int t = 0; t < 600; ++t) {
            sim.tick();
            ctrl.on_tick(sim);
        }

        ASSERT_GT(count_revealed(sim, 0u), initial_revealed + 40u);
        ASSERT_GT(sink.log.size(), size_t{0});
    } TEST_END();

    TEST_CASE("Kills187 Fog of War: wounded (<5 HP) Hard bots still scout dark fog, locate each other, and score kills without stalling") {
        ants::sim::SimulationEngine sim;
        ASSERT_TRUE(load_level_sim(sim, "TINY.LVL", 25287u, 0x03u, true,
                                   ants::sim::FogMode::Tactical3State, ants::sim::GameMode::Kills187));
        for (const auto& a : sim.get_world_state().ants) {
            sim.get_unit(a.id).hp = 3u;  // < 5 HP: previously disqualified 100% of ants from ExploreTask scouting
        }
        const uint32_t init0 = count_revealed(sim, 0u);
        const uint32_t init1 = count_revealed(sim, 1u);

        RecordingSink sink(sim);
        ants::ai::BotController ctrl(sim, 25287ull);
        for (uint8_t seat = 0u; seat < 2u; ++seat) {
            ants::ai::BotSpec spec{};
            spec.seat = seat;
            spec.kind = "standard";
            spec.level = ants::ai::Level::Hard;
            std::string err;
            ASSERT_TRUE(ctrl.add(spec, sink, err));
        }

        for (int t = 0; t < 2000; ++t) {
            sim.tick();
            ctrl.on_tick(sim);
        }

        ASSERT_GT(count_revealed(sim, 0u), init0 + 40u);
        ASSERT_GT(count_revealed(sim, 1u), init1 + 40u);
        const auto& ws = sim.get_world_state();
        ASSERT_GE(ws.player_scores[0] + ws.player_scores[1], 2);
    } TEST_END();

    TEST_CASE("Lifted Fog+Bot guards: check_setup, HostLobby, and RoomMsg wire encode/decode all allow Fog of War with bots") {
        ants::ai::SetupInfo info{};
        info.roster = 0x03u;
        info.human_mask = 0x01u;
        info.fog = true;
        info.bots.push_back(ants::ai::BotSpec{1u, "standard", ants::ai::Level::Hard});
        ASSERT_EQ(ants::ai::check_setup(info), std::string(""));

        ants::net::HostLobby::Config hcfg{};
        hcfg.host_seat = 0u;
        hcfg.max_players = 4u;
        ants::net::HostLobby lobby(hcfg);
        lobby.set_map("TINY.LVL");
        lobby.set_fog(true);
        ASSERT_TRUE(lobby.fog());
        ASSERT_TRUE(lobby.add_bot(1u, "Bot (Hard)"));
        ASSERT_TRUE(lobby.has_bot());
        ASSERT_TRUE(lobby.can_start());
        ASSERT_TRUE(lobby.start(42u, 12345ull, 1000u));
        ASSERT_TRUE(lobby.start_info().fog);

        // RoomMsg with fog=true and a bot seat + bot plan round-trips cleanly over protocol wire format.
        ants::net::RoomMsg rm{};
        rm.map_name = "TINY.LVL";
        rm.fog = true;
        rm.flags = static_cast<uint8_t>(ants::net::kRoomLeaderStarts | ants::net::kRoomLobby);
        rm.leader = 0u;
        rm.slots[0].state = ants::net::SlotState::Client;
        rm.slots[0].name = "Alice";
        rm.slots[1].state = ants::net::SlotState::Bot;
        rm.slots[1].name = "Bot (Hard)";
        rm.plan = {ants::net::PlanKind::Open, ants::net::PlanKind::Hard,
                   ants::net::PlanKind::Medium, ants::net::PlanKind::Nobody};
        ants::net::RoomMsg decoded{};
        ASSERT_TRUE(ants::net::decode(ants::net::encode(rm), decoded));
        ASSERT_TRUE(decoded.fog);
        ASSERT_EQ(decoded.slots[1].state, ants::net::SlotState::Bot);
        ASSERT_EQ(decoded.plan[2], ants::net::PlanKind::Medium);
    } TEST_END();

    TEST_CASE("ExploreTask releases orphaned AntLedger claim after Fate::Filtered even when want_scouts drops to 0") {
        ants::sim::SimulationEngine sim;
        sim.init_test_world(48u, 48u, 74999u);
        sim.set_fog_of_war_enabled(true);
        sim.set_fog_mode(ants::sim::FogMode::Tactical3State);
        sim.grid_mut().set_anthill(0u, {4, 4});
        const uint32_t ant_id = sim.spawn_unit(0u, ants::sim::AntType::Worker, {6, 8});
        sim.tick();

        ants::ai::FogMemory fog(0u);
        fog.sync(sim);
        ants::ai::BotView v0 = ants::ai::BotView::build(sim, 0u, &fog.map(), &fog);
        ants::ai::Orders orders;
        ants::ai::AntLedger ledger;
        constexpr ants::ai::TaskId kExploreId = 9u;
        ledger.set_rank(kExploreId, 2u);
        const ants::ai::Profile profile = ants::ai::profile_for(ants::ai::Level::Hard);
        ants::ai::ExploreTask explore(kExploreId);

        ants::ai::TaskContext ctx0{v0, orders, ledger, profile, fog.map(), 0u};
        explore.step(ctx0);
        ASSERT_EQ(explore.active_scouts(), size_t{1});
        ASSERT_EQ(ledger.owner(ant_id), kExploreId);
        ASSERT_EQ(orders.intents().size(), size_t{1});

        // Simulate controller filtering that scout move command.
        explore.on_command(orders.intents()[0].command, ants::ai::Bot::Fate::Filtered, v0.tick());
        ASSERT_EQ(explore.active_scouts(), size_t{0});

        // Reveal a nearby lunchbox food pile so want_scouts drops to 0 (total_ants == 1 < 4), then step again.
        sim.grid_mut().drop_lunchbox(8u, 8u, 50u);
        sim.tick();
        fog.sync(sim);
        ants::ai::BotView v1 = ants::ai::BotView::build(sim, 0u, &fog.map(), &fog);
        orders.clear();
        ants::ai::TaskContext ctx1{v1, orders, ledger, profile, fog.map(), 0u};
        explore.step(ctx1);
        ASSERT_EQ(explore.active_scouts(), size_t{0});
        ASSERT_EQ(ledger.owner(ant_id), ants::ai::kNoTask);
    } TEST_END();

    TEST_CASE("Issue #228: FoW bot raiding a shrouded enemy base behaves bit-identically with or without hidden fire walls until entering active vision") {
        auto make_world = [&](ants::sim::SimulationEngine& sim) -> std::pair<uint32_t, uint32_t> {
            sim.init_test_world(60u, 60u, 22801u, 720000u);
            sim.set_fog_mode(ants::sim::FogMode::Tactical3State);
            sim.set_fog_of_war_enabled(true);
            sim.set_anthill(0u, {4, 20});
            sim.set_anthill(1u, {36, 20});
            sim.set_player_score(1u, 250);
            const uint32_t thief = sim.spawn_unit(0u, ants::sim::AntType::Thief, {14, 22});
            const uint32_t scout = sim.spawn_unit(0u, ants::sim::AntType::Worker, {39, 22});
            sim.tick();
            return {thief, scout};
        };

        ants::sim::SimulationEngine sim_clear;
        ants::sim::SimulationEngine sim_fire;
        const auto [t_clear, s_clear] = make_world(sim_clear);
        const auto [t_fire, s_fire] = make_world(sim_fire);

        RecordingSink sink_clear(sim_clear);
        RecordingSink sink_fire(sim_fire);
        ants::ai::BotController ctrl_clear(sim_clear, 22802ull);
        ants::ai::BotController ctrl_fire(sim_fire, 22802ull);
        ctrl_clear.set_start_hold(48u);
        ctrl_fire.set_start_hold(48u);

        ants::ai::BotSpec spec{};
        spec.seat = 0u;
        spec.kind = "standard";
        spec.level = ants::ai::Level::Hard;
        std::string err_c, err_f;
        ASSERT_TRUE(ctrl_clear.add(spec, sink_clear, err_c));
        ASSERT_TRUE(ctrl_fire.add(spec, sink_fire, err_f));

        // 1. Both bots sync FogMemory while the scout is alive at Red's base (discovering Red's clear anthill).
        sim_clear.tick();
        ctrl_clear.on_tick(sim_clear);
        sim_fire.tick();
        ctrl_fire.on_tick(sim_fire);

        // 2. Remove the scout in both worlds so Red's anthill decays to Explored Shroud (1), then Red fire-walls its hole in sim_fire ONLY.
        sim_clear.kill_unit(s_clear);
        sim_fire.kill_unit(s_fire);
        for (int t = 0; t < 45; ++t) {
            sim_clear.tick();
            ctrl_clear.on_tick(sim_clear);
            sim_fire.tick();
            ctrl_fire.on_tick(sim_fire);
        }
        ASSERT_EQ(sim_clear.tile_visibility(0u, 40, 22), static_cast<uint8_t>(ants::sim::TileVisibility::Shroud));
        ASSERT_EQ(sim_fire.tile_visibility(0u, 40, 22), static_cast<uint8_t>(ants::sim::TileVisibility::Shroud));
        sim_fire.grid_mut().place_firewall(40u, 21u, 1u);
        sim_fire.grid_mut().place_firewall(40u, 22u, 1u);
        sim_fire.grid_mut().place_firewall(40u, 23u, 1u);

        // 3. Start hold expires at tick 48: bot raids Red's shrouded hill; both worlds must stay bit-identical until Active Vision!
        bool issued_raid = false;
        bool saw_fire = false;
        for (int tick = 0; tick < 240; ++tick) {
            sim_clear.tick();
            ctrl_clear.on_tick(sim_clear);
            sim_fire.tick();
            ctrl_fire.on_tick(sim_fire);

            const bool any_vis =
                sim_fire.tile_visibility(0u, 40, 21) == static_cast<uint8_t>(ants::sim::TileVisibility::Visible) ||
                sim_fire.tile_visibility(0u, 40, 22) == static_cast<uint8_t>(ants::sim::TileVisibility::Visible) ||
                sim_fire.tile_visibility(0u, 40, 23) == static_cast<uint8_t>(ants::sim::TileVisibility::Visible);
            if (!saw_fire && !any_vis) {
                ASSERT_EQ(sink_clear.log.size(), sink_fire.log.size());
                for (size_t i = 0; i < sink_clear.log.size(); ++i) {
                    ASSERT_TRUE(sink_clear.log[i] == sink_fire.log[i]);
                }
                ASSERT_EQ(sim_clear.get_unit(t_clear).pixel_x, sim_fire.get_unit(t_fire).pixel_x);
                ASSERT_EQ(sim_clear.get_unit(t_clear).pixel_y, sim_fire.get_unit(t_fire).pixel_y);
            } else {
                saw_fire = true;
            }
            for (const auto& cmd : sink_fire.log) {
                if (cmd.type == static_cast<uint8_t>(ants::sim::CommandType::GroupSpecial)) issued_raid = true;
            }
        }
        ASSERT_TRUE(issued_raid);
        ASSERT_TRUE(saw_fire);
        ASSERT_EQ(sim_fire.get_unit(t_fire).hp, ants::sim::AntUnit::MAX_HP);
    } TEST_END();

    std::cout << "\nResults: " << g_test_count << " test cases, " << g_assert_count << " assertions, " << g_test_failures << " failures\n";
    return g_test_failures == 0 ? 0 : 1;
}
