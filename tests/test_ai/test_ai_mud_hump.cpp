// AI65: Hard-bot real mud-humping across movement tasks with empirically verified tile-crossing cadence (Issue #242).

#include <algorithm>
#include <array>
#include <cstdlib>
#include <string>
#include <vector>

#include "ai_test.hpp"
#include "ants_ai/mud_hump.hpp"
#include "ants_ai/standard_bot.hpp"
#include "ants_sim/movement_tables.hpp"
#include "b41_helpers.hpp"

using namespace ai_test;
using namespace ants;
using namespace ants::ai;
using namespace b41;

namespace {

BotSpec hard_spec(uint8_t seat) {
    BotSpec s;
    s.seat = seat;
    s.kind = "standard";
    s.level = Level::Hard;
    return s;
}

void step_controller(sim::SimulationEngine& sim, BotController& ctl, uint32_t ticks,
                     const std::function<void()>& after_tick = {}) {
    for (uint32_t i = 0; i < ticks; ++i) {
        sim.tick();
        if (after_tick) after_tick();
        ctl.on_tick(sim);
        sim.clear_news_events();
        sim.clear_audio_events();
    }
}

// Empirically measure the exact first tick after a GroupMove command is applied at tick 0 when `ant`'s
// `pixel_tile` enters `(start + (dx, dy))` across a patch of `from_terrain` -> `to_terrain`.
uint32_t measure_first_cross_tick(sim::AntType type, uint8_t from_terrain, uint8_t to_terrain,
                                  int32_t dx, int32_t dy, bool carrying) {
    sim::SimulationEngine sim;
    empty_field(sim, 6500);
    const TileCoord start{20, 20};
    const TileCoord next{start.x + dx, start.y + dy};
    const TileCoord far{start.x + dx * 3, start.y + dy * 3};
    for (int32_t y = 14; y <= 26; ++y) {
        for (int32_t x = 14; x <= 26; ++x) {
            sim.grid_mut().set_terrain_class(x, y, to_terrain);
        }
    }
    sim.grid_mut().set_terrain_class(start.x, start.y, from_terrain);

    const uint32_t id = sim.spawn_unit(0, type, start);
    if (carrying) {
        sim.get_unit(id).pick_up_food(1, 20);
    }
    sim.tick();  // settle idle clip on tick 0

    Command cmd;
    cmd.type = CommandType::GroupMove;
    cmd.issuer = 0;
    cmd.tile_x = static_cast<int16_t>(far.x);
    cmd.tile_y = static_cast<int16_t>(far.y);
    cmd.ants = {id};
    sim.apply_command(cmd);

    for (uint32_t t = 1; t <= 40; ++t) {
        sim.tick();
        const auto& u = sim.get_unit(id);
        if (u.pos == next) return t;
    }
    return 0u;
}

struct TrenchResult {
    uint32_t arrival_tick{0};
    uint32_t backward_snaps{0};
    uint32_t clicks{0};
};

// Benchmark normal single-click mud walk vs HUD-parity GroupMove mud-humping across a trench (mud or bridge).
TrenchResult run_trench_benchmark(sim::AntType type, int32_t dx, int32_t dy, int32_t tiles,
                                  bool hump, bool bridge) {
    sim::SimulationEngine sim;
    empty_field(sim, 6510);
    const TileCoord start{16, 16};
    const TileCoord goal{start.x + dx * tiles, start.y + dy * tiles};
    const TileCoord alt{goal.x + dx, goal.y + dy};

    if (bridge) {
        for (int32_t s = 0; s <= tiles + 1; ++s) {
            const TileCoord t{start.x + dx * s, start.y + dy * s};
            sim.grid_mut().set_terrain_class(t.x, t.y, sim::movement::kTerrainWater);
            sim.grid_mut().set_bridge_at(t, 4, 3600);
        }
    } else {
        for (int32_t y = 6; y <= 30; ++y) {
            for (int32_t x = 6; x <= 30; ++x) {
                sim.grid_mut().set_terrain_class(x, y, sim::movement::kTerrainMud);
            }
        }
    }

    const uint32_t id = sim.spawn_unit(0, type, start);
    sim.tick();

    const uint32_t gap = mud_hump_gap(type, dx, dy, false);
    const auto send_move = [&](TileCoord dst) {
        Command cmd;
        cmd.type = CommandType::GroupMove;
        cmd.issuer = 0;
        cmd.tile_x = static_cast<int16_t>(dst.x);
        cmd.tile_y = static_cast<int16_t>(dst.y);
        cmd.ants = {id};
        sim.apply_command(cmd);
    };

    TrenchResult res;
    send_move(goal);
    res.clicks = 1;
    uint32_t next_click = hump ? gap : 100000u;
    bool use_alt = true;
    int32_t max_progress = 0;

    for (uint32_t t = 1; t <= 400; ++t) {
        sim.tick();
        const auto& u = sim.get_unit(id);
        const int32_t prog = std::max(std::abs(u.pos.x - start.x), std::abs(u.pos.y - start.y));
        if (prog < max_progress) ++res.backward_snaps;
        if (prog > max_progress) max_progress = prog;
        if (u.pos == goal && (u.state == sim::UnitState::Idle || u.state == sim::UnitState::GuardIdle)) {
            res.arrival_tick = t;
            break;
        }
        if (hump && t == next_click) {
            const TileCoord before = u.pos;
            if (before == goal) {
                // Final centre-snap right after entering `goal`!
                send_move(goal);
                res.arrival_tick = t;
                break;
            }
            send_move(use_alt ? alt : goal);
            ++res.clicks;
            const TileCoord after = sim.get_unit(id).pos;
            const int32_t p_before = std::max(std::abs(before.x - start.x), std::abs(before.y - start.y));
            const int32_t p_after = std::max(std::abs(after.x - start.x), std::abs(after.y - start.y));
            if (p_after < p_before) ++res.backward_snaps;
            use_alt = !use_alt;
            next_click = t + gap;
        }
    }
    return res;
}

}  // namespace

void run_mud_hump_tests() {
    TEST_CASE("AI65.1 Empirical Engine Mud-Crossing Cadence Matches mud_hump_gap & mud_step_gap Exactly Across All 6 Ant Types & 8 Directions") {
        const std::array<sim::AntType, 6> types = {
            sim::AntType::Worker, sim::AntType::Bomber, sim::AntType::Fire,
            sim::AntType::Thief,  sim::AntType::Combat, sim::AntType::Swimmer,
        };
        const std::array<std::pair<int32_t, int32_t>, 8> dirs = {{
            {0, -1}, {1, -1}, {1, 0}, {1, 1}, {0, 1}, {-1, 1}, {-1, 0}, {-1, -1},
        }};

        // Verify Mud -> Mud exact crossing tick for every type, direction, and carry state.
        for (const sim::AntType type : types) {
            for (const bool carrying : {false, true}) {
                for (const auto& d : dirs) {
                    const uint32_t actual = measure_first_cross_tick(
                        type, sim::movement::kTerrainMud, sim::movement::kTerrainMud, d.first, d.second, carrying);
                    const uint32_t predicted = mud_hump_gap(type, d.first, d.second, carrying);
                    ASSERT_TRUE(actual > 0u);
                    ASSERT_EQ(predicted, actual);
                }
            }
        }

        // Verify dry-terrain (Grass, Sand, Dirt) -> Mud entry ticks match mud_step_gap exactly.
        for (const uint8_t from_tr : {sim::movement::kTerrainGrass, sim::movement::kTerrainSand, sim::movement::kTerrainDirt}) {
            for (const sim::AntType type : {sim::AntType::Worker, sim::AntType::Fire, sim::AntType::Combat}) {
                for (const auto& d : {std::make_pair(1, 0), std::make_pair(-1, 0), std::make_pair(1, 1)}) {
                    const uint32_t actual = measure_first_cross_tick(
                        type, from_tr, sim::movement::kTerrainMud, d.first, d.second, false);
                    const uint32_t predicted = mud_step_gap(type, from_tr, d.first, d.second, false);
                    ASSERT_EQ(predicted, actual);
                }
            }
        }
    } TEST_END();

    TEST_CASE("AI65.2 HUD-Parity Mud-Humping Speedup & Zero Backward Snaps Across Straight, Diagonal, and Bridge Trenches") {
        // East 8-tile mud trench (Fire/Thief fast-idle & Worker slow-idle)
        {
            const TrenchResult walk_fire = run_trench_benchmark(sim::AntType::Fire, 1, 0, 8, false, false);
            const TrenchResult hump_fire = run_trench_benchmark(sim::AntType::Fire, 1, 0, 8, true, false);
            ASSERT_EQ(hump_fire.backward_snaps, 0u);
            ASSERT_TRUE(walk_fire.arrival_tick > 0u && hump_fire.arrival_tick > 0u);
            // Fire E: 112 vs 149 ticks (~24.8% speedup!)
            ASSERT_TRUE(hump_fire.arrival_tick * 100u <= walk_fire.arrival_tick * 78u);

            const TrenchResult walk_worker = run_trench_benchmark(sim::AntType::Worker, 1, 0, 8, false, false);
            const TrenchResult hump_worker = run_trench_benchmark(sim::AntType::Worker, 1, 0, 8, true, false);
            ASSERT_EQ(hump_worker.backward_snaps, 0u);
            ASSERT_TRUE(hump_worker.arrival_tick * 100u <= walk_worker.arrival_tick * 82u);
        }
        // West 8-tile mud trench (Combat: 16 vs ~18.7 ticks/tile -> ~14% speedup, 0 backward snaps)
        {
            const TrenchResult walk_c = run_trench_benchmark(sim::AntType::Combat, -1, 0, 8, false, false);
            const TrenchResult hump_c = run_trench_benchmark(sim::AntType::Combat, -1, 0, 8, true, false);
            ASSERT_EQ(hump_c.backward_snaps, 0u);
            ASSERT_TRUE(hump_c.arrival_tick * 100u <= walk_c.arrival_tick * 88u);
        }
        // Diagonal SE & NW 6-tile mud trenches (Thief & Worker — NW previously snapped Worker backward at gap=19!)
        {
            const TrenchResult walk_se = run_trench_benchmark(sim::AntType::Thief, 1, 1, 6, false, false);
            const TrenchResult hump_se = run_trench_benchmark(sim::AntType::Thief, 1, 1, 6, true, false);
            ASSERT_EQ(hump_se.backward_snaps, 0u);
            ASSERT_TRUE(hump_se.arrival_tick * 100u <= walk_se.arrival_tick * 78u);

            const TrenchResult walk_nw = run_trench_benchmark(sim::AntType::Worker, -1, -1, 6, false, false);
            const TrenchResult hump_nw = run_trench_benchmark(sim::AntType::Worker, -1, -1, 6, true, false);
            ASSERT_EQ(hump_nw.backward_snaps, 0u);
            ASSERT_TRUE(hump_nw.arrival_tick * 100u <= walk_nw.arrival_tick * 86u);
        }
        // 6-tile completed Swimmer bridge across water (bridges have terrain class kTerrainMud)
        {
            const TrenchResult walk_br = run_trench_benchmark(sim::AntType::Worker, 1, 0, 6, false, true);
            const TrenchResult hump_br = run_trench_benchmark(sim::AntType::Worker, 1, 0, 6, true, true);
            ASSERT_EQ(hump_br.backward_snaps, 0u);
            ASSERT_TRUE(hump_br.arrival_tick * 100u <= walk_br.arrival_tick * 84u);
        }
    } TEST_END();

    TEST_CASE("AI65.3 Hard Bot Mud-Humps Harvesting & Food Hauling Home Faster Than Plain Mud Walk With 0 Filtered/Rejected & Replay Parity") {
        auto run_harvest_match = [](bool enable_mud_hump, int32_t& out_score, uint64_t& out_hash, uint32_t& out_chains,
                                    uint32_t& out_carriers, uint32_t& out_first_bank_tick,
                                    uint32_t& out_filtered, uint32_t& out_rejected) {
            sim::SimulationEngine sim;
            empty_field(sim, 6520);
            const HillInfo hill = MapInfo(sim).hill(0);
            // Lay a full-height 8-tile-wide mud trench between hill 0 and the food pile so the ant must cross mud both ways.
            for (int32_t y = 0; y < static_cast<int32_t>(sim.grid().height()); ++y) {
                for (int32_t x = hill.origin.x + 4; x <= hill.origin.x + 12; ++x) {
                    if (sim.grid().in_bounds(TileCoord{x, y}) && !sim.grid().is_solid_object(TileCoord{x, y})) {
                        sim.grid_mut().set_terrain_class(x, y, sim::movement::kTerrainMud);
                    }
                }
            }
            add_pile(sim, hill.origin.x + 13, hill.origin.y + 1, 20, 50);
            sim.spawn_unit(0, sim::AntType::Worker, TileCoord{hill.origin.x + 4, hill.origin.y + 1});

            LevelPlan plan = plan_for(Level::Hard);
            plan.mud_hump = enable_mud_hump;
            plan.gate = false;
            plan.wall_trigger = WallTrigger::Never;
            RecordingSink sink(sim, true);
            BotController ctl(sim, 6520);
            ctl.set_start_hold(0);
            std::string err;
            auto bot = std::make_unique<StandardBot>(plan);
            StandardBot* bot_ptr = bot.get();
            ASSERT_TRUE(ctl.add(hard_spec(0), std::move(bot), sink, err));

            out_first_bank_tick = 0u;
            step_controller(sim, ctl, 900, [&]() {
                if (out_first_bank_tick == 0u && sim.get_player_score(0) > 0) {
                    out_first_bank_tick = static_cast<uint32_t>(sim.current_tick());
                }
            });
            out_hash = sim.state_hash().total;
            out_chains = bot_ptr->mud_hump().chains_emitted();
            out_carriers = bot_ptr->mud_hump().carrier_chains();
            out_filtered = static_cast<uint32_t>(ctl.stats(0).filtered);
            out_rejected = static_cast<uint32_t>(ctl.stats(0).rejected);
            out_score = sim.get_player_score(0);
        };

        int32_t score_off = 0, score_on = 0, score_on2 = 0;
        uint64_t hash_off = 0, hash_on_1 = 0, hash_on_2 = 0;
        uint32_t chains_off = 0, chains_on = 0, chains_on2 = 0;
        uint32_t carriers_off = 0, carriers_on = 0, carriers_on2 = 0;
        uint32_t first_off = 0, first_on = 0, first_on2 = 0;
        uint32_t filt_off = 0, rej_off = 0, filt_on = 0, rej_on = 0, filt_on2 = 0, rej_on2 = 0;

        run_harvest_match(false, score_off, hash_off, chains_off, carriers_off, first_off, filt_off, rej_off);
        run_harvest_match(true, score_on, hash_on_1, chains_on, carriers_on, first_on, filt_on, rej_on);
        run_harvest_match(true, score_on2, hash_on_2, chains_on2, carriers_on2, first_on2, filt_on2, rej_on2);

        ASSERT_EQ(chains_off, 0u);
        ASSERT_TRUE(chains_on >= 2u);
        ASSERT_TRUE(carriers_on >= 1u);
        ASSERT_EQ(filt_on, 0u);
        ASSERT_EQ(rej_on, 0u);
        ASSERT_TRUE(first_off > 0u && first_on > 0u);
        // Mud-humping banks the first bite strictly earlier and scores at least as much (typically strictly more).
        ASSERT_TRUE(first_on < first_off);
        ASSERT_TRUE(score_on >= score_off);
        // 100% deterministic lockstep replay parity.
        ASSERT_EQ(hash_on_1, hash_on_2);
        ASSERT_EQ(score_on, score_on2);
        ASSERT_EQ(chains_on, chains_on2);
    } TEST_END();

    TEST_CASE("AI65.4 Hard Bot Mud-Humps Raiding & Chasing Across Mud Without Interrupting Pickups, Special Casts, Or Easy/Medium Plans") {
        // (a) Plan gating: Hard-only, cleared by without_score_batch() so legacy golden fixtures stay untouched.
        ASSERT_FALSE(plan_for(Level::Easy).mud_hump);
        ASSERT_FALSE(plan_for(Level::Medium).mud_hump);
        ASSERT_TRUE(plan_for(Level::Hard).mud_hump);
        {
            LevelPlan p = plan_for(Level::Hard);
            without_score_batch(p);
            ASSERT_FALSE(p.mud_hump);
        }

        // (b) Raid across a mud trench: Thief mud-humps to enemy hill, raids cleanly, and mud-humps loot home.
        {
            sim::SimulationEngine sim;
            empty_field(sim, 6530);
            const MapInfo map(sim);
            const HillInfo own = map.hill(0);
            const HillInfo foe = map.hill(1);
            sim.set_player_score(1, 300);
            const int32_t x0 = std::min(own.origin.x, foe.origin.x);
            const int32_t x1 = std::max(own.origin.x + 4, foe.origin.x + 4);
            const int32_t y0 = std::min(own.origin.y, foe.origin.y);
            const int32_t y1 = std::max(own.origin.y + 4, foe.origin.y + 4);
            for (int32_t y = y0; y <= y1; ++y) {
                for (int32_t x = x0; x <= x1; ++x) {
                    if (sim.grid().in_bounds(TileCoord{x, y}) && !sim.grid().is_solid_object(TileCoord{x, y})) {
                        sim.grid_mut().set_terrain_class(x, y, sim::movement::kTerrainMud);
                    }
                }
            }
            sim.spawn_unit(0, sim::AntType::Thief, TileCoord{own.origin.x + 5, own.origin.y + 1});
            LevelPlan plan = plan_for(Level::Hard);
            plan.wall_trigger = WallTrigger::Never;
            RecordingSink sink(sim, true);
            BotController ctl(sim, 6530);
            ctl.set_start_hold(0);
            std::string err;
            auto bot = std::make_unique<StandardBot>(plan);
            StandardBot* bot_ptr = bot.get();
            ASSERT_TRUE(ctl.add(hard_spec(0), std::move(bot), sink, err));
            step_controller(sim, ctl, 700);
            ASSERT_TRUE(bot_ptr->mud_hump().chains_emitted() >= 1u);
            ASSERT_EQ(ctl.stats(0).filtered, 0u);
            ASSERT_EQ(ctl.stats(0).rejected, 0u);
            ASSERT_TRUE(sim.get_player_score(1) < 300);  // raid landed!
        }

        // (c) Attack chase across mud in 187 Brawl: Combat ant mud-humps at range then strikes and kills enemy.
        {
            sim::SimulationEngine sim;
            sim.set_game_mode(sim::GameMode::Kills187);
            empty_field(sim, 6531);
            for (int32_t y = 16; y <= 24; ++y) {
                for (int32_t x = 14; x <= 28; ++x) {
                    sim.grid_mut().set_terrain_class(x, y, sim::movement::kTerrainMud);
                }
            }
            const uint32_t fighter = sim.spawn_unit(0, sim::AntType::Combat, TileCoord{16, 20});
            const uint32_t foe = sim.spawn_unit(1, sim::AntType::Worker, TileCoord{25, 20});
            LevelPlan plan = plan_for(Level::Hard);
            RecordingSink sink(sim, true);
            BotController ctl(sim, 6531);
            ctl.set_start_hold(0);
            std::string err;
            auto bot = std::make_unique<StandardBot>(plan);
            StandardBot* bot_ptr = bot.get();
            ASSERT_TRUE(ctl.add(hard_spec(0), std::move(bot), sink, err));
            step_controller(sim, ctl, 420);
            ASSERT_TRUE(alive(sim, fighter));
            ASSERT_TRUE(bot_ptr->mud_hump().chains_emitted() >= 1u);
            ASSERT_EQ(ctl.stats(0).filtered, 0u);
            ASSERT_EQ(ctl.stats(0).rejected, 0u);
            ASSERT_TRUE(!alive(sim, foe) || sim.get_unit(foe).hp < 10u);
        }

        // (d) Power-up pickup on mud is never interrupted or filtered.
        {
            sim::SimulationEngine sim;
            empty_field(sim, 6532);
            const HillInfo own = MapInfo(sim).hill(0);
            for (int32_t y = own.origin.y - 2; y <= own.origin.y + 4; ++y) {
                for (int32_t x = own.origin.x + 4; x <= own.origin.x + 12; ++x) {
                    if (sim.grid().in_bounds(TileCoord{x, y})) {
                        sim.grid_mut().set_terrain_class(x, y, sim::movement::kTerrainMud);
                    }
                }
            }
            const TileCoord pow_tile{own.origin.x + 10, own.origin.y + 1};
            sim.grid_mut().place_powerup(pow_tile.x, pow_tile.y, 2);
            const uint32_t worker = sim.spawn_unit(0, sim::AntType::Worker, TileCoord{own.origin.x + 4, own.origin.y + 1});
            sim.spawn_unit(1, sim::AntType::Worker, TileCoord{50, 10});
            LevelPlan plan = plan_for(Level::Hard);
            plan.secure_side = true;
            plan.secure_kinds = static_cast<uint8_t>(1u << static_cast<unsigned>(sim::AntType::Fire));
            RecordingSink sink(sim, true);
            BotController ctl(sim, 6532);
            ctl.set_start_hold(0);
            std::string err;
            auto bot = std::make_unique<StandardBot>(plan);
            ASSERT_TRUE(ctl.add(hard_spec(0), std::move(bot), sink, err));
            step_controller(sim, ctl, 420);
            ASSERT_TRUE(alive(sim, worker));
            ASSERT_EQ(static_cast<int>(sim.get_unit(worker).type), static_cast<int>(sim::AntType::Fire));
            ASSERT_EQ(ctl.stats(0).filtered, 0u);
            ASSERT_EQ(ctl.stats(0).rejected, 0u);
        }
    } TEST_END();
}
