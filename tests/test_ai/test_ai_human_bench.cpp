// AI62: Human-Style Defensive / Unpredictable Bench Bot ("human", tools/bench_human.hpp) modeled on real player match history from play.playants.org (Issue #65),
// plus Hard bot regression & benchmark tests against it across TREASURE.LVL and SMALL.LVL.
//
//   AI62.1  Bench registration, determinism, seed diversity & order hygiene: known to bench_kind_of / make_bench_bot, NOT in make_bot; bit-identical for same seed,
//           draws all 3 archetypes & varied timing parameters across seeds; 0 filtered / 0 rejected orders.
//   AI62.2  Defensive-first home-hole walling & grouped keeper counter-attack discipline against base intruders.
//   AI62.3  Disciplined Thief raid abort when an enemy hole closes or a Fire keeper arrives, plus wounded unit retreat & healing at home hill.
//   AI62.4  Fire-harass pressure: FireHarass archetype seals own hole first, then extinguishes enemy hole walls / fire-rings the enemy gate.
//   AI62.5  Hard bot tactical hardening regression checks: (a) 1v1 HarassTask stations midway instead of on the enemy doorstep, (b) SabotageTask retreats when
//           a lone sabotage Fire Ant is wounded near enemy defenders in the enemy base, and (c) PowerUpTask immediately swaps a Bomber onto a Fire power-up when
//           the own gate ring is burning with 0 Fire Ants alive.
//   AI62.6  Multi-seed TREASURE.LVL benchmark regression (Hard vs HumanStyleBot, rotated seats): replayable, zero filtered/rejected orders, Hard competitive.
//   AI62.7  Multi-seed SMALL.LVL benchmark regression (Hard vs HumanStyleBot, rotated seats): replayable, zero filtered/rejected orders, Hard competitive.
#include <algorithm>
#include <array>
#include <cstdint>
#include <memory>
#include <set>
#include <string>
#include <vector>

#include "ai_test.hpp"
#include "ants_ai/arena.hpp"
#include "ants_ai/standard_bot.hpp"
#include "b41_helpers.hpp"
#include "bench_aggressor.hpp"

using namespace ai_test;
using namespace ants;
using namespace ants::ai;
using namespace b41;

namespace {

ArenaResult play_human_match(const std::string& map, uint32_t seed, bool swap_seats, uint64_t max_ticks = 0, bool record = false) {
    ArenaSpec spec;
    spec.level = &level_of(map);
    spec.seed = seed;
    spec.max_ticks = max_ticks;
    spec.record = record;
    BotSpec hard;
    hard.seat = swap_seats ? 1 : 0;
    hard.kind = "standard";
    hard.level = Level::Hard;
    BotSpec human;
    human.seat = swap_seats ? 0 : 1;
    human.kind = "human";
    human.level = Level::Hard;
    if (swap_seats) spec.bots = {human, hard};
    else spec.bots = {hard, human};
    spec.extra_kinds = {"human"};
    spec.factory = [](const BotSpec& b) -> std::unique_ptr<Bot> {
        std::unique_ptr<Bot> bench = bench::make_bench_bot(b.kind, b.level);
        return bench != nullptr ? std::move(bench) : make_bot(b);
    };
    return play_match(spec);
}

}  // namespace

void run_human_bench_tests() {
    TEST_CASE("AI62.1 HumanStyleBot Registration, Determinism, Seed Diversity And Order Hygiene: Bench-Only Kind, Identical Replay For Same Seed, All Archetypes Drawn Across Seeds, Zero Filtered/Rejected Orders") {
        ASSERT_FALSE(known_bot_kind("human"));
        BotSpec spec;
        spec.kind = "human";
        ASSERT_TRUE(make_bot(spec) == nullptr);
        ASSERT_EQ(bench::bench_kind_of("HUMAN"), std::string("human"));
        ASSERT_EQ(bench::bench_kind_of("human"), std::string("human"));
        ASSERT_EQ(bench::bench_kind_of("human2"), std::string());
        for (const Level lvl : {Level::Easy, Level::Medium, Level::Hard}) {
            ASSERT_EQ(std::string(bench::make_bench_bot("human", lvl)->kind()), std::string("human"));
        }

        // Seed diversity: all 3 styles and multiple distinct harass start timings are drawn across seeds
        std::set<int> styles_seen;
        std::set<uint64_t> starts_seen;
        {
            sim::SimulationEngine sim;
            empty_field(sim, 6201);
            const MapInfo map(sim);
            for (uint64_t seed = 1; seed <= 24; ++seed) {
                bench::HumanStyleBot h(Level::Hard);
                h.start(BotContext{0, Profile{}, seed, &map});
                styles_seen.insert(static_cast<int>(h.style()));
                starts_seen.insert(h.params().harass_start);
            }
        }
        ASSERT_EQ(styles_seen.size(), static_cast<size_t>(bench::HumanStyleBot::kStyles));
        ASSERT_TRUE(starts_seen.size() >= 8u);

        // Bit-reproducibility & command hygiene on TREASURE
        const ArenaResult a = play_human_match("TREASURE", 7, false, 4800, true);
        const ArenaResult b = play_human_match("TREASURE", 7, false, 4800, false);
        ASSERT_TRUE(a.error.empty() && b.error.empty());
        ASSERT_EQ(a.hash, b.hash);
        ASSERT_EQ(a.seats[1].runs, std::string("human"));
        ASSERT_EQ(a.seats[1].stats.filtered, 0u);
        ASSERT_EQ(a.seats[1].stats.rejected, 0u);
        ASSERT_TRUE(a.seats[1].banked > 0u);
        ASSERT_TRUE(a.seats[1].fires_lit >= 3u);
    } TEST_END();

    TEST_CASE("AI62.2 HumanStyleBot Defensive Home-Hole Walling And Grouped Counter-Attack Discipline Against Base Intruders") {
        sim::SimulationEngine sim;
        empty_field(sim, 6202);
        const TileCoord own = kFightHills[0];
        const std::array<TileCoord, 3> own_hole = {TileCoord{own.x + 4, own.y + 1}, TileCoord{own.x + 4, own.y + 2}, TileCoord{own.x + 4, own.y + 3}};
        sim.spawn_unit(0, sim::AntType::Fire, TileCoord{own.x + 6, own.y + 5});
        sim.spawn_unit(0, sim::AntType::Combat, TileCoord{own.x + 5, own.y + 6});
        sim.spawn_unit(0, sim::AntType::Worker, TileCoord{own.x + 6, own.y + 6});
        sim.spawn_unit(0, sim::AntType::Worker, TileCoord{own.x + 7, own.y + 6});
        const uint32_t intruder = sim.spawn_unit(1, sim::AntType::Thief, TileCoord{own.x + 7, own.y + 2});

        Rig rig(sim, 0, Level::Hard, std::make_unique<bench::HumanStyleBot>(Level::Hard, bench::HumanStyleBot::Style::WallCounter), 4, 4);
        rig.run(700);

        size_t walls_up = 0;
        for (const TileCoord& t : own_hole) walls_up += sim.grid().has_fire_at(t) ? 1u : 0u;
        ASSERT_EQ(walls_up, 3u);
        ASSERT_TRUE(rig.as<bench::HumanStyleBot>().walls_ordered() >= 3u);
        ASSERT_TRUE(rig.as<bench::HumanStyleBot>().counter_orders() >= 1u);
        ASSERT_TRUE(!alive(sim, intruder) || sim.get_unit(intruder).hp < 10u);
    } TEST_END();

    TEST_CASE("AI62.3 HumanStyleBot Disciplined Thief Raid Abort And Wounded Unit Retreat To Heal") {
        // (a) Raid abort when enemy hole is suddenly walled while Thief is en route
        {
            sim::SimulationEngine sim;
            empty_field(sim, 6203);
            const TileCoord own = kFightHills[0];
            const TileCoord foe = kFightHills[1];
            const std::array<TileCoord, 3> foe_hole = {TileCoord{foe.x + 4, foe.y + 1}, TileCoord{foe.x + 4, foe.y + 2}, TileCoord{foe.x + 4, foe.y + 3}};
            sim.set_player_score(1, 200);
            const uint32_t thief = sim.spawn_unit(0, sim::AntType::Thief, TileCoord{own.x + 12, own.y + 4});
            sim.spawn_unit(0, sim::AntType::Worker, TileCoord{own.x + 6, own.y + 6});
            sim.spawn_unit(1, sim::AntType::Worker, TileCoord{foe.x + 2, foe.y + 8});

            Rig rig(sim, 0, Level::Hard, std::make_unique<bench::HumanStyleBot>(Level::Hard, bench::HumanStyleBot::Style::RaiderPress), 4, 4);
            rig.run(40);
            ASSERT_TRUE(rig.as<bench::HumanStyleBot>().raids_ordered() >= 1u);
            // Enemy seals its hole while our Thief is still far away
            for (const TileCoord& t : foe_hole) sim.grid_mut().place_firewall(static_cast<uint32_t>(t.x), static_cast<uint32_t>(t.y), 1);
            rig.run(80);
            ASSERT_TRUE(rig.as<bench::HumanStyleBot>().raid_aborts() >= 1u);
            ASSERT_TRUE(alive(sim, thief));
        }
        // (b) Wounded unit retreats to own hill and heals
        {
            sim::SimulationEngine sim;
            empty_field(sim, 6204);
            const TileCoord own = kFightHills[0];
            const uint32_t hurt = sim.spawn_unit(0, sim::AntType::Combat, TileCoord{own.x + 8, own.y + 8});
            sim.get_unit(hurt).hp = 3;
            sim.spawn_unit(1, sim::AntType::Worker, TileCoord{own.x + 12, own.y + 8});

            Rig rig(sim, 0, Level::Hard, std::make_unique<bench::HumanStyleBot>(Level::Hard, bench::HumanStyleBot::Style::WallCounter), 4, 4);
            rig.run(350);
            ASSERT_TRUE(rig.as<bench::HumanStyleBot>().heals_ordered() >= 1u);
            ASSERT_TRUE(alive(sim, hurt) && sim.get_unit(hurt).hp >= 8u);
        }
    } TEST_END();

    TEST_CASE("AI62.4 HumanStyleBot FireHarass Seals Own Hole First And Then Applies Fire-Harass Pressure At Enemy Base") {
        sim::SimulationEngine sim;
        empty_field(sim, 6205);
        const TileCoord own = kFightHills[0];
        const TileCoord foe = kFightHills[1];
        const std::array<TileCoord, 3> own_hole = {TileCoord{own.x + 4, own.y + 1}, TileCoord{own.x + 4, own.y + 2}, TileCoord{own.x + 4, own.y + 3}};
        const std::array<TileCoord, 3> foe_hole = {TileCoord{foe.x + 4, foe.y + 1}, TileCoord{foe.x + 4, foe.y + 2}, TileCoord{foe.x + 4, foe.y + 3}};
        for (const TileCoord& t : foe_hole) sim.grid_mut().place_firewall(static_cast<uint32_t>(t.x), static_cast<uint32_t>(t.y), 1);
        sim.set_player_score(1, 200);
        sim.spawn_unit(0, sim::AntType::Fire, TileCoord{own.x + 6, own.y + 5});
        sim.spawn_unit(0, sim::AntType::Fire, TileCoord{own.x + 8, own.y + 5});
        sim.spawn_unit(0, sim::AntType::Worker, TileCoord{own.x + 6, own.y + 7});
        sim.spawn_unit(1, sim::AntType::Worker, TileCoord{foe.x + 2, foe.y + 8});

        Rig rig(sim, 0, Level::Hard, std::make_unique<bench::HumanStyleBot>(Level::Hard, bench::HumanStyleBot::Style::FireHarass), 4, 4);
        rig.run(1800);

        size_t own_walls = 0;
        for (const TileCoord& t : own_hole) own_walls += sim.grid().has_fire_at(t) ? 1u : 0u;
        ASSERT_EQ(own_walls, 3u);
        ASSERT_TRUE(rig.as<bench::HumanStyleBot>().harass_fire_orders() >= 1u);
    } TEST_END();

    TEST_CASE("AI62.5 Hard Bot Tactical Hardening: 1v1 Harass Station Midpoint, Sabotage Self-Preservation Retreat, And Emergency Fire Swap On Burning Ring") {
        // (a) 1v1 HarassTask stationing: Combatant waits near midpoint, NOT on the enemy hill's doorstep
        {
            sim::SimulationEngine sim1v1;
            sim1v1.init_test_world(60, 60, 6206, 720000);
            sim1v1.grid_mut().set_anthill(0, TileCoord{8, 8});
            sim1v1.grid_mut().set_anthill(1, TileCoord{46, 46});
            const uint32_t combat = sim1v1.spawn_unit(0, sim::AntType::Combat, TileCoord{14, 14});
            sim1v1.spawn_unit(0, sim::AntType::Worker, TileCoord{12, 14});
            sim1v1.spawn_unit(1, sim::AntType::Worker, TileCoord{48, 44});
            LevelPlan plan = peace_plan(Level::Hard);
            plan.harass = true;
            plan.harass_station = true;
            plan.harass_range = 0;
            plan.score_discipline = true;
            Rig rig(sim1v1, 0, Level::Hard, std::make_unique<StandardBot>(plan), 4, 4);
            rig.run(220);
            const TileCoord pos = sim1v1.get_unit(combat).pos;
            const TileCoord foe_door{47, 45};
            ASSERT_TRUE(pos.chebyshev_dist(foe_door) >= 12);
        }

        // (b) SabotageTask self-preservation: a lone sabotage Fire Ant that is wounded (<= 4 HP) near enemy defenders in the enemy base breaks off and retreats home
        {
            sim::SimulationEngine sim;
            empty_field(sim, 6207);
            const TileCoord own = kFightHills[0];
            const TileCoord foe = kFightHills[1];
            sim.set_player_score(1, 400);
            const uint32_t fire = sim.spawn_unit(0, sim::AntType::Fire, TileCoord{foe.x + 1, foe.y + 5});
            sim.spawn_unit(0, sim::AntType::Worker, TileCoord{own.x + 5, own.y + 5});
            sim.spawn_unit(0, sim::AntType::Worker, TileCoord{own.x + 6, own.y + 5});
            sim.spawn_unit(1, sim::AntType::Combat, TileCoord{foe.x + 3, foe.y + 5});
            sim.spawn_unit(1, sim::AntType::Worker, TileCoord{foe.x + 2, foe.y + 4});
            LevelPlan plan = peace_plan(Level::Hard);
            plan.sabotage = true;
            plan.sabotage_after = 0;
            plan.sabotage_safe = false;
            plan.sabotage_spare_keeper = false;
            plan.sabotage_escort = 0;
            plan.chore_worth = false;
            plan.score_discipline = true;
            Rig rig(sim, 0, Level::Hard, std::make_unique<StandardBot>(plan), 4, 4);
            // Let SabotageTask pick up the Fire Ant while healthy, then wound it to 4 HP inside enemy base
            rig.run(8);
            sim.get_unit(fire).hp = 4;
            const int32_t start_dist = sim.get_unit(fire).pos.chebyshev_dist(own);
            rig.run(120);
            ASSERT_TRUE(alive(sim, fire));
            ASSERT_TRUE(sim.get_unit(fire).pos.chebyshev_dist(own) < start_dist - 4);
        }

        // (c) PowerUpTask emergency Fire swap: when 0 Fire Ants are alive and the own gate ring is burning, a Bomber swaps onto a Fire power-up immediately without waiting 300 idle ticks
        {
            sim::SimulationEngine sim;
            empty_field(sim, 6208);
            const TileCoord own = kFightHills[0];
            const uint32_t bomber = sim.spawn_unit(0, sim::AntType::Bomber, TileCoord{own.x + 6, own.y + 6});
            sim.spawn_unit(1, sim::AntType::Worker, TileCoord{kFightHills[1].x + 2, kFightHills[1].y + 6});
            // Place a reachable Fire power-up (type 2 = Fire) nearby and light one tile of seat 0's gate ring
            sim.grid_mut().place_powerup(own.x + 10, own.y + 6, 2);
            const std::array<TileCoord, 8> ring = SabotageTask::ring_of(MapInfo(sim).hill(0));
            sim.grid_mut().place_firewall(static_cast<uint32_t>(ring[0].x), static_cast<uint32_t>(ring[0].y), 1);

            LevelPlan plan = peace_plan(Level::Hard);
            plan.idle_swap = true;
            plan.idle_swap_ticks = 300;
            plan.score_discipline = true;
            Rig rig(sim, 0, Level::Hard, std::make_unique<StandardBot>(plan), 4, 4);
            // 180 ticks is well below idle_swap_ticks (300), proving emergency_fire_swap_ bypassed the 300-tick wait
            rig.run(180);
            ASSERT_TRUE(alive(sim, bomber));
            ASSERT_EQ(static_cast<int>(sim.get_unit(bomber).type), static_cast<int>(sim::AntType::Fire));
        }
    } TEST_END();

    TEST_CASE("AI62.6 Multi-Seed TREASURE.LVL Regression Benchmark (Hard vs HumanStyleBot, 4 Rotated Games): Clean Replay, Zero Filtered/Rejected Orders, Hard Competitive") {
        int hard_wins = 0;
        int64_t score_diff = 0;
        for (uint32_t seed = 1; seed <= 2; ++seed) {
            for (const bool swap : {false, true}) {
                const ArenaResult r = play_human_match("TREASURE", seed, swap);
                ASSERT_TRUE(r.error.empty());
                const ArenaSeatResult& hard = r.seats[swap ? 1 : 0];
                const ArenaSeatResult& human = r.seats[swap ? 0 : 1];
                ASSERT_EQ(hard.stats.filtered, 0u);
                ASSERT_EQ(hard.stats.rejected, 0u);
                ASSERT_EQ(human.stats.filtered, 0u);
                ASSERT_EQ(human.stats.rejected, 0u);
                if (hard.score > human.score) ++hard_wins;
                score_diff += static_cast<int64_t>(hard.score) - static_cast<int64_t>(human.score);
            }
        }
        ASSERT_TRUE(hard_wins >= 3);
        ASSERT_TRUE(score_diff > 0);
    } TEST_END();

    TEST_CASE("AI62.7 Multi-Seed SMALL.LVL Regression Benchmark (Hard vs HumanStyleBot, 4 Rotated Games): Clean Replay, Zero Filtered/Rejected Orders, Hard Competitive") {
        int hard_wins = 0;
        int64_t score_diff = 0;
        for (uint32_t seed = 1; seed <= 2; ++seed) {
            for (const bool swap : {false, true}) {
                const ArenaResult r = play_human_match("SMALL", seed, swap);
                ASSERT_TRUE(r.error.empty());
                const ArenaSeatResult& hard = r.seats[swap ? 1 : 0];
                const ArenaSeatResult& human = r.seats[swap ? 0 : 1];
                ASSERT_EQ(hard.stats.filtered, 0u);
                ASSERT_EQ(hard.stats.rejected, 0u);
                ASSERT_EQ(human.stats.filtered, 0u);
                ASSERT_EQ(human.stats.rejected, 0u);
                if (hard.score > human.score) ++hard_wins;
                score_diff += static_cast<int64_t>(hard.score) - static_cast<int64_t>(human.score);
            }
        }
        ASSERT_TRUE(hard_wins >= 2);
        ASSERT_TRUE(score_diff >= -200);
    } TEST_END();

    TEST_CASE("AI62.8 Issue #72 Boxed-In Recovery: Trapped Laden Thieves With 0 Fire Ants Equip Reachable Fire Hat (Even With Enemy Fire/Thief Nearby) And Extinguish Sealing Fire Ring") {
        // Reproduces the exact replay paralysis from turns 9076-14405:
        // Own hill is ringed by fire, 0 Fire Ants alive, only ants are Thieves holding 25 food outside the ring,
        // and a Fire Hat sits on our side with an enemy Fire Ant & Thief nearby.
        sim::SimulationEngine sim;
        empty_field(sim, 6209);
        const TileCoord own = kFightHills[0];
        const TileCoord foe = kFightHills[1];
        const std::array<TileCoord, 8> ring = SabotageTask::ring_of(MapInfo(sim).hill(0));
        for (const TileCoord& t : ring) {
            sim.grid_mut().place_firewall(static_cast<uint32_t>(t.x), static_cast<uint32_t>(t.y), 1);
        }
        // Two Thieves holding 25 food standing outside the sealed ring
        const uint32_t t1 = sim.spawn_unit(0, sim::AntType::Thief, TileCoord{own.x - 2, own.y + 2});
        const uint32_t t2 = sim.spawn_unit(0, sim::AntType::Thief, TileCoord{own.x - 2, own.y + 4});
        sim.get_unit(t1).pick_up_food(1, 25);
        sim.get_unit(t2).pick_up_food(1, 25);
        // Reachable Fire Hat nearby on our side, plus an enemy Fire Ant and Thief loitering closer to it
        const TileCoord hat{own.x + 5, own.y + 4};
        sim.grid_mut().place_powerup(hat.x, hat.y, 2);
        sim.spawn_unit(1, sim::AntType::Fire, TileCoord{hat.x + 2, hat.y});
        sim.spawn_unit(1, sim::AntType::Thief, TileCoord{hat.x + 1, hat.y + 1});
        sim.spawn_unit(1, sim::AntType::Worker, TileCoord{foe.x + 2, foe.y + 6});

        LevelPlan plan = plan_for(Level::Hard);
        plan.score_discipline = true;
        plan.idle_swap = true;
        Rig rig(sim, 0, Level::Hard, std::make_unique<StandardBot>(plan), 4, 4);
        rig.run(450);

        // At least one ant must have swapped into a Fire Ant AND extinguished at least one tile of the sealing fire ring
        const bool got_fire = (alive(sim, t1) && sim.get_unit(t1).type == sim::AntType::Fire) ||
                              (alive(sim, t2) && sim.get_unit(t2).type == sim::AntType::Fire);
        size_t remaining_ring = 0;
        for (const TileCoord& t : ring) remaining_ring += sim.grid().has_fire_at(t) ? 1u : 0u;
        ASSERT_TRUE(got_fire);
        ASSERT_TRUE(remaining_ring < ring.size());
    } TEST_END();

    TEST_CASE("AI62.9 Issue #72 Enemy-Base Disengage & Retreat Hysteresis: Wounded/Outnumbered Combat Ant Inside Enemy Base Retreats Home Without 6-Tick Re-Engage Oscillation") {
        // Reproduces turns 5992-6602: Red's lone Combat Ant ends up inside Green's base facing multiple enemies (including food-carrying attackers)
        // and must disengage via RetreatTask instead of oscillating move -> attack 6 ticks later until death.
        sim::SimulationEngine sim;
        empty_field(sim, 6210);
        const TileCoord own = kFightHills[0];
        const TileCoord foe = kFightHills[1];
        const uint32_t combat = sim.spawn_unit(0, sim::AntType::Combat, TileCoord{foe.x - 2, foe.y + 2});
        sim.get_unit(combat).hp = 5;
        // Spare own ants at home so we aren't reserve-blocked
        sim.spawn_unit(0, sim::AntType::Worker, TileCoord{own.x + 5, own.y + 5});
        sim.spawn_unit(0, sim::AntType::Worker, TileCoord{own.x + 6, own.y + 5});
        sim.spawn_unit(0, sim::AntType::Worker, TileCoord{own.x + 7, own.y + 5});
        // Enemy base defenders (including a food-carrying Thief attacking!)
        const uint32_t foe_t1 = sim.spawn_unit(1, sim::AntType::Thief, TileCoord{foe.x - 1, foe.y + 2});
        const uint32_t foe_t2 = sim.spawn_unit(1, sim::AntType::Thief, TileCoord{foe.x - 1, foe.y + 3});
        sim.get_unit(foe_t1).steal_points(50);
        sim.spawn_unit(1, sim::AntType::Fire, TileCoord{foe.x + 1, foe.y - 1});

        LevelPlan plan = plan_for(Level::Hard);
        plan.score_discipline = true;
        plan.idle_swap = true;
        Rig rig(sim, 0, Level::Hard, std::make_unique<StandardBot>(plan), 4, 4);
        const int32_t start_home_dist = sim.get_unit(combat).pos.chebyshev_dist(own);
        // Enemy Thief strikes our Combat Ant inside enemy base
        sim.issue_group_attack_order({foe_t1, foe_t2}, TileCoord{foe.x - 2, foe.y + 2});
        rig.run(220);

        ASSERT_TRUE(rig.as<StandardBot>().retreat().started() >= 1u);
        ASSERT_TRUE(alive(sim, combat));
        ASSERT_TRUE(sim.get_unit(combat).pos.chebyshev_dist(own) < start_home_dist - 6);
    } TEST_END();
}
