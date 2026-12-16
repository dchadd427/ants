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
//   AI62.8  Issue #72 boxed-in recovery: trapped laden Thieves with 0 Fire Ants equip reachable Fire Hat and extinguish sealing ring.
//   AI62.9  Issue #72 enemy-base disengage & retreat hysteresis.
//   AI62.10 Issue #81 multi-ant chase leash & base_guard_strength counting carrying home defenders.
//   AI62.11 Issue #81 full-HP gate & pre-sabotage healing for wounded Fire Ant.
//   AI62.12 Issue #81 protect-the-lead score-lead discipline (lead_tier 0/1/2 + sabotage/harass lockdown).
//   AI62.13 Issue #81 vulnerable special-cast threat guard (Fire, Bomber, land-Swimmer blocked; underwater Swimmer NOT blocked).
//   AI62.14 Issue #81 non-Fire ant activity when base is fired in (defensive home mining at low ant count).
//   AI62.15 Issue #81 passive Fire Ant self-defence under reserve, anti-water escape & HUD-parity mud-humping chain.
#include <algorithm>
#include <array>
#include <cstdint>
#include <memory>
#include <set>
#include <string>
#include <vector>

#include "ai_test.hpp"
#include "../../src/ants_ai/standard_tasks_shared.hpp"
#include "ants_ai/arena.hpp"
#include "ants_ai/defence.hpp"
#include "ants_ai/standard_bot.hpp"
#include "ants_sim/movement_tables.hpp"
#include "b41_helpers.hpp"
#include "bench_aggressor.hpp"
#include "flower_lab.hpp"

using namespace ai_test;
using namespace ants;
using namespace ants::ai;
using namespace b41;

namespace {

bool ordered(const Orders& orders, uint32_t ant, CommandType type, TileCoord t) {
    for (const auto& intent : orders.intents()) {
        const auto& cmd = intent.command;
        if (cmd.type == type && cmd.tile_x == t.x && cmd.tile_y == t.y &&
            std::find(cmd.ants.begin(), cmd.ants.end(), ant) != cmd.ants.end()) return true;
    }
    return false;
}

ArenaResult play_human_match(const std::string& map, uint32_t seed, bool swap_seats, uint64_t max_ticks = 0, bool record = false, const std::string& opponent = "human") {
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
    human.kind = opponent;
    human.level = Level::Hard;
    if (swap_seats) spec.bots = {human, hard};
    else spec.bots = {hard, human};
    spec.extra_kinds = {opponent};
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

    TEST_CASE("AI62.10 Issue #81 Multi-Ant Chase Leash & Base Guard Strength: Carrying Home Defenders Count Inside Enemy Base And 3-Ant Pack Aborts Chasing Fleeing Runner Into Enemy Perimeter") {
        sim::SimulationEngine sim;
        empty_field(sim, 6211);
        const TileCoord foe = kFightHills[1];
        const uint32_t a1 = sim.spawn_unit(0, sim::AntType::Fire, TileCoord{38, 10});
        const uint32_t a2 = sim.spawn_unit(0, sim::AntType::Combat, TileCoord{38, 11});
        const uint32_t a3 = sim.spawn_unit(0, sim::AntType::Bomber, TileCoord{38, 12});
        // Spare home ants so we are well above reserve
        sim.spawn_unit(0, sim::AntType::Worker, TileCoord{8, 8});
        sim.spawn_unit(0, sim::AntType::Worker, TileCoord{9, 8});
        // Enemy Fire runner + 2 food-carrying base defenders standing inside foe's base
        const uint32_t runner = sim.spawn_unit(1, sim::AntType::Fire, TileCoord{39, 10});
        const uint32_t gd1 = sim.spawn_unit(1, sim::AntType::Worker, TileCoord{foe.x - 1, foe.y + 6});
        const uint32_t gd2 = sim.spawn_unit(1, sim::AntType::Worker, TileCoord{foe.x, foe.y + 6});
        sim.get_unit(gd1).pick_up_food(1, 25);
        sim.get_unit(gd2).pick_up_food(1, 25);

        // Verify base_guard_strength counts food-carrying defenders inside in_base(foe), whereas plain enemy_strength ignores them
        const MapInfo map(sim);
        const BotView v = BotView::build(sim, 0, &map);
        const Strength plain = enemy_strength(v, TileCoord{foe.x - 1, foe.y + 6}, 3, 0u, 3u);
        const Strength guarded = base_guard_strength(v, map, 1, TileCoord{foe.x - 1, foe.y + 6}, 3, 3u);
        ASSERT_EQ(plain.n, 0u);
        ASSERT_EQ(guarded.n, 2u);

        // Runner hits our Fire Ant, then flees straight back into its own base perimeter where gd1 & gd2 stand guard
        LevelPlan plan = peace_plan(Level::Hard);
        plan.r3_tactics = true;
        plan.score_discipline = true;
        plan.idle_swap = true;
        Rig rig(sim, 0, Level::Hard, std::make_unique<StandardBot>(plan), 4, 4);
        sim.issue_group_attack_order({runner}, TileCoord{38, 10});
        rig.run(16);
        sim.issue_group_move_order({runner}, TileCoord{foe.x - 1, foe.y + 5});
        rig.run(240);

        const HillInfo& fh = map.hill(1);
        for (const uint32_t aid : {a1, a2, a3}) {
            ASSERT_TRUE(alive(sim, aid));
            ASSERT_FALSE(in_base(fh, sim.get_unit(aid).pos));
        }
    } TEST_END();

    TEST_CASE("AI62.11 Issue #81 Full-HP Gate & Pre-Sabotage Healing: Wounded Fire Ant Heals To Full 10 HP At Own Hill Before Launching Offensive Sabotage") {
        sim::SimulationEngine sim;
        empty_field(sim, 6212);
        const TileCoord own = kFightHills[0];
        const TileCoord foe = kFightHills[1];
        sim.set_player_score(1, 300);
        const uint32_t fire = sim.spawn_unit(0, sim::AntType::Fire, TileCoord{own.x + 6, own.y + 6});
        sim.get_unit(fire).hp = 6;
        sim.spawn_unit(0, sim::AntType::Worker, TileCoord{own.x + 5, own.y + 8});
        sim.spawn_unit(0, sim::AntType::Worker, TileCoord{own.x + 6, own.y + 8});
        sim.spawn_unit(1, sim::AntType::Worker, TileCoord{foe.x + 2, foe.y + 8});

        LevelPlan plan = peace_plan(Level::Hard);
        plan.r3_tactics = true;
        plan.sabotage = true;
        plan.sabotage_after = 0;
        plan.sabotage_safe = false;
        plan.sabotage_spare_keeper = false;
        plan.sabotage_escort = 0;
        plan.chore_worth = false;
        plan.score_discipline = true;
        Rig rig(sim, 0, Level::Hard, std::make_unique<StandardBot>(plan), 4, 4);

        bool left_home_wounded = false;
        for (int step = 0; step < 28; ++step) {
            rig.run(10);
            if (alive(sim, fire) && sim.get_unit(fire).hp < sim::AntUnit::MAX_HP && sim.get_unit(fire).pos.x > 25) {
                left_home_wounded = true;
            }
        }
        ASSERT_FALSE(left_home_wounded);
        ASSERT_TRUE(rig.as<StandardBot>().sabotage().heals_started() >= 1u);
        ASSERT_TRUE(alive(sim, fire));
        ASSERT_EQ(sim.get_unit(fire).hp, sim::AntUnit::MAX_HP);
    } TEST_END();

    TEST_CASE("AI62.12 Issue #81 Protect-The-Lead Score-Lead Discipline: Standing Lead Tiers (0/1/2) And Lockdown Of Risky Sabotage/Harass When Comfortably Leading") {
        sim::SimulationEngine sim;
        sim.init_test_world(60, 60, 6213, 14400u * sim::TICK_MS);
        sim.grid_mut().set_anthill(0, kFightHills[0]);
        sim.grid_mut().set_anthill(1, kFightHills[1]);
        add_pile(sim, 30, 30, 100, 25);
        const uint32_t fire = sim.spawn_unit(0, sim::AntType::Fire, TileCoord{10, 10});
        const uint32_t combat = sim.spawn_unit(0, sim::AntType::Combat, TileCoord{11, 10});
        sim.spawn_unit(0, sim::AntType::Worker, TileCoord{12, 10});
        sim.spawn_unit(0, sim::AntType::Worker, TileCoord{13, 10});
        sim.spawn_unit(1, sim::AntType::Worker, TileCoord{50, 12});
        sim.spawn_unit(1, sim::AntType::Worker, TileCoord{51, 12});

        // Advance past opening (tick >= 2400)
        tick_all(sim, 2500);
        const MapInfo map(sim);
        const LevelPlan hard = plan_for(Level::Hard);

        sim.set_player_score(0, 400);
        sim.set_player_score(1, 400);
        tick_all(sim, 1);
        ASSERT_EQ(standing_of(hard, BotView::build(sim, 0, &map), map).lead_tier, 0u);

        sim.set_player_score(0, 200);
        sim.set_player_score(1, 600);
        tick_all(sim, 1);
        ASSERT_EQ(standing_of(hard, BotView::build(sim, 0, &map), map).lead_tier, 0u);

        sim.set_player_score(0, 900);
        sim.set_player_score(1, 400);
        tick_all(sim, 1);
        const Standing st1 = standing_of(hard, BotView::build(sim, 0, &map), map);
        ASSERT_EQ(st1.lead, 500);
        ASSERT_EQ(st1.lead_tier, 1u);

        sim.set_player_score(0, 1800);
        sim.set_player_score(1, 400);
        tick_all(sim, 1);
        const Standing st2 = standing_of(hard, BotView::build(sim, 0, &map), map);
        ASSERT_EQ(st2.lead, 1400);
        ASSERT_EQ(st2.lead_tier, 2u);

        // Under commanding lead (lead_tier == 2), neither SabotageTask nor HarassTask dives across the map
        LevelPlan plan = peace_plan(Level::Hard);
        plan.r3_tactics = true;
        plan.score_discipline = true;
        plan.sabotage = true;
        plan.sabotage_after = 0;
        plan.sabotage_safe = false;
        plan.sabotage_spare_keeper = false;
        plan.sabotage_escort = 0;
        plan.chore_worth = false;
        plan.harass = true;
        plan.harass_station = true;
        plan.harass_range = 0;
        Rig rig(sim, 0, Level::Hard, std::make_unique<StandardBot>(plan), 4, 4);
        rig.run(140);
        ASSERT_TRUE(alive(sim, fire) && sim.get_unit(fire).pos.x < 25);
        ASSERT_TRUE(alive(sim, combat) && sim.get_unit(combat).pos.x < 25);
    } TEST_END();

    TEST_CASE("AI62.13 Issue #81 Vulnerable Special-Cast Threat Guard: Fire, Bomber And Land-Side Swimmer Hold Off Under Melee Threat While Underwater Swimmer Digs Unblocked") {
        // (a) WallTask (Fire Ant): holds off lighting when an enemy Worker is walking 1 tile beside the Fire Ant
        {
            sim::SimulationEngine sim;
            empty_field(sim, 6214);
            const TileCoord own = kFightHills[0];
            sim.spawn_unit(0, sim::AntType::Fire, TileCoord{own.x + 3, own.y + 4});
            sim.spawn_unit(0, sim::AntType::Worker, TileCoord{own.x + 1, own.y + 6});
            const uint32_t foe = sim.spawn_unit(1, sim::AntType::Worker, TileCoord{own.x + 2, own.y + 5});
            sim.spawn_unit(1, sim::AntType::Thief, TileCoord{30, 30});
            sim.issue_group_move_order({foe}, TileCoord{own.x + 4, own.y + 5});
            LevelPlan plan = peace_plan(Level::Hard);
            plan.r3_tactics = true;
            plan.intruder_defence = true;
            plan.defenders = 0;
            Rig rig(sim, 0, Level::Hard, std::make_unique<StandardBot>(plan), 4, 4);
            rig.run(28);
            ASSERT_EQ(rig.as<StandardBot>().walls().walls_ordered(), 0u);
        }
        // (b) MineTask (Bomber): holds off planting a mine when an enemy Worker stands 1 tile beside the Bomber
        {
            sim::SimulationEngine sim;
            empty_field(sim, 6215);
            const TileCoord own = kFightHills[0];
            sim.spawn_unit(0, sim::AntType::Bomber, TileCoord{own.x + 6, own.y + 6});
            sim.spawn_unit(1, sim::AntType::Worker, TileCoord{own.x + 7, own.y + 6});
            LevelPlan plan = peace_plan(Level::Hard);
            plan.r3_tactics = true;
            plan.mine_home = 6;
            plan.mine_home_after = 0;
            plan.war_free_only = false;
            plan.defenders = 0;
            Rig rig(sim, 0, Level::Hard, std::make_unique<StandardBot>(plan), 4, 4);
            rig.run(60);
            ASSERT_EQ(rig.as<StandardBot>().mines().planted(), 0u);
        }
        // (c) Swimmer bridge dig (FlowerLinkTask on ISLANDS): land-side Swimmer blocked by adjacent enemy; underwater Swimmer is invulnerable and NOT blocked
        {
            for (const bool underwater : {false, true}) {
                flower_lab::Lab lab([](LevelPlan& p) {
                    p.r3_tactics = true;
                    p.island_link_cost = true;
                    p.island_return = false;
                    p.island_feeder = false;
                    p.island_power_bridge = false;
                    p.island_ferry = false;
                    p.defenders = 0;
                    p.opportunity = false;
                    p.assault = false;
                    p.hunt = false;
                }, "ISLANDS", 0x03);
                const TileCoord bridge{36, 52};
                TileCoord water_pos{-1, -1};
                TileCoord land_pos{-1, -1};
                TileCoord foe_land{-1, -1};
                const MapInfo imap(lab.sim);
                for (int32_t dy = -1; dy <= 1; ++dy) {
                    for (int32_t dx = -1; dx <= 1; ++dx) {
                        if (dx == 0 && dy == 0) continue;
                        const TileCoord n{bridge.x + dx, bridge.y + dy};
                        if (!lab.sim.grid().in_bounds(n)) continue;
                        if (lab.sim.grid().terrain_class_at(n) == sim::movement::kTerrainWater) {
                            if (water_pos.x < 0) water_pos = n;
                        } else if (lab.sim.grid().get_cell(n).is_empty_overlay()) {
                            if (land_pos.x < 0) {
                                // Find an adjacent empty land tile on the same bank for the enemy worker
                                for (int32_t ey = -1; ey <= 1 && foe_land.x < 0; ++ey) {
                                    for (int32_t ex = -1; ex <= 1 && foe_land.x < 0; ++ex) {
                                        if (ex == 0 && ey == 0) continue;
                                        const TileCoord e{n.x + ex, n.y + ey};
                                        if (e != bridge && lab.sim.grid().in_bounds(e) &&
                                            lab.sim.grid().terrain_class_at(e) != sim::movement::kTerrainWater &&
                                            lab.sim.grid().get_cell(e).is_empty_overlay() &&
                                            imap.ant_component(0, e) == imap.ant_component(0, n)) {
                                            land_pos = n;
                                            foe_land = e;
                                        }
                                    }
                                }
                            }
                        }
                    }
                }
                ASSERT_TRUE(water_pos.x >= 0 && land_pos.x >= 0 && foe_land.x >= 0);
                lab.sim.spawn_unit(0, sim::AntType::Swimmer, underwater ? water_pos : land_pos);
                lab.sim.spawn_unit(0, sim::AntType::Worker, TileCoord{45, 53});
                lab.sim.spawn_unit(1, sim::AntType::Worker, foe_land);
                lab.run(220);
                if (underwater) {
                    ASSERT_TRUE(lab.bot()->flower_link().tiles_ordered() >= 1u);
                    ASSERT_TRUE(lab.bridge_at(bridge));
                } else {
                    ASSERT_EQ(lab.bot()->flower_link().tiles_ordered(), 0u);
                }
            }
        }
    } TEST_END();

    TEST_CASE("AI62.14 Issue #81 Sealed-In Activity: Bomber Lays Defensive Home Mines When Own Hill Is Fire-Sealed Even At Low Ant Count And Before mine_home_after") {
        sim::SimulationEngine sim;
        empty_field(sim, 6216);
        const TileCoord own = kFightHills[0];
        const std::array<TileCoord, 8> ring = SabotageTask::ring_of(MapInfo(sim).hill(0));
        // Only 2 ants alive (Bomber + Worker outside the fire ring) -> zero surplus & <= 2 ants
        sim.spawn_unit(0, sim::AntType::Bomber, TileCoord{own.x + 8, own.y + 8});
        sim.spawn_unit(0, sim::AntType::Worker, TileCoord{own.x + 9, own.y + 8});
        const uint32_t foe_w = sim.spawn_unit(1, sim::AntType::Worker, TileCoord{kFightHills[1].x + 2, kFightHills[1].y + 8});
        // Add a food pile so !tactics_.gone and !tactics_.no_work
        add_pile(sim, 30, 30, 40, 25);

        LevelPlan plan = plan_for(Level::Hard);
        plan.mine_home = 6;
        plan.mine_home_after = 6000;
        // Construct Rig before enemy lights the fire ring (matching a real match where MapInfo is built at match start)
        Rig rig(sim, 0, Level::Hard, std::make_unique<StandardBot>(plan), 4, 4);
        // Move seat 1's ant so Memory::plays(1) registers seat 1 as an active opponent before Bomber picks its first mine
        sim.apply_command(command_of(sim::CommandType::GroupMove, 1, {foe_w}, kFightHills[1].x - 3, kFightHills[1].y + 12));
        rig.run(12);
        for (const TileCoord& t : ring) {
            sim.grid_mut().place_firewall(static_cast<uint32_t>(t.x), static_cast<uint32_t>(t.y), 1);
        }
        rig.run(320);
        ASSERT_TRUE(rig.as<StandardBot>().mines().home_planted() >= 1u);
    } TEST_END();

    TEST_CASE("AI62.15 Issue #81 Passive Fire Ant Self-Defence Under Reserve, Anti-Water Sidestep & HUD-Parity Mud Humping Chain") {
        // (a) Lone Fire Ant (below reserve) struck on dry land fights back instead of standing passively
        {
            sim::SimulationEngine sim;
            empty_field(sim, 6217);
            const uint32_t fire = sim.spawn_unit(0, sim::AntType::Fire, TileCoord{20, 20});
            const uint32_t foe = sim.spawn_unit(1, sim::AntType::Worker, TileCoord{21, 20});
            LevelPlan plan = plan_for(Level::Hard);
            Rig rig(sim, 0, Level::Hard, std::make_unique<StandardBot>(plan), 4, 4);
            sim.issue_group_attack_order({foe}, TileCoord{20, 20});
            rig.run(140);
            ASSERT_TRUE(alive(sim, fire));
            ASSERT_TRUE(rig.as<StandardBot>().fight().fights_started() >= 1u);
            ASSERT_TRUE(!alive(sim, foe) || sim.get_unit(foe).hp < 10u);
        }
        // (b) Fire Ant struck on mud near water escapes via anti-water sidestep + rhythmic Orders::chain mud-humping (0 filtered/rejected)
        {
            sim::SimulationEngine sim;
            empty_field(sim, 6218);
            for (int32_t y = 16; y <= 24; ++y) {
                for (int32_t x = 14; x <= 22; ++x) {
                    sim.grid_mut().set_terrain_class(x, y, sim::movement::kTerrainMud);
                }
                for (int32_t x = 23; x <= 26; ++x) {
                    sim.grid_mut().set_terrain_class(x, y, sim::movement::kTerrainWater);
                }
            }
            const uint32_t fire = sim.spawn_unit(0, sim::AntType::Fire, TileCoord{21, 20});
            const uint32_t foe = sim.spawn_unit(1, sim::AntType::Worker, TileCoord{20, 20});
            LevelPlan plan = plan_for(Level::Hard);
            Rig rig(sim, 0, Level::Hard, std::make_unique<StandardBot>(plan), 4, 4);
            sim.issue_group_attack_order({foe}, TileCoord{21, 20});
            rig.run(180);
            ASSERT_TRUE(alive(sim, fire));
            ASSERT_TRUE(rig.as<StandardBot>().retreat().started() >= 1u);
            ASSERT_TRUE(rig.as<StandardBot>().retreat().mud_humps() >= 1u);
            ASSERT_TRUE(sim.get_unit(fire).pos.x < 21);
        }
    } TEST_END();

    TEST_CASE("AI62.16 Issue #132 Combat Ant Cross-Map Pursuit Leash & Zombie-Chase Cancellation") {
        // An enemy Thief raids/baits our Combat Ant from near our hill and flees across a wide map.
        // Under r4_tactics, ThiefGuardTask::end_meet + PursuitWatch + FightTask home-leash stop the Combat Ant
        // instead of letting the engine's GroupAttack order kite it all the way across the map.
        sim::SimulationEngine sim;
        empty_field(sim, 6219);
        const MapInfo map(sim);
        const HillInfo& own = map.hill(0);
        const HillInfo& foe = map.hill(1);
        sim.set_player_score(0, 300);
        for (int i = 0; i < 4; ++i) sim.spawn_unit(0, sim::AntType::Worker, TileCoord{own.origin.x + i, own.origin.y + 4});
        const uint32_t combat = sim.spawn_unit(0, sim::AntType::Combat, TileCoord{own.origin.x + 5, own.origin.y + 1});
        const uint32_t thief = sim.spawn_unit(1, sim::AntType::Thief, TileCoord{own.origin.x + 8, own.origin.y + 1});
        LevelPlan plan = plan_for(Level::Hard);
        plan.thief_guard = true;
        plan.r4_tactics = true;
        Rig rig(sim, 0, Level::Hard, std::make_unique<StandardBot>(plan), 4, 4);
        // Step 1: Thief approaches and triggers ThiefGuardTask attack from Combat Ant, then kites diagonally toward enemy hill.
        sim.issue_group_move_order({thief}, TileCoord{own.origin.x + 6, own.origin.y + 1});
        rig.run(40);
        int32_t max_dist_from_home = 0;
        sim.issue_group_move_order({thief}, TileCoord{foe.origin.x - 2, foe.origin.y - 2});
        rig.after_sim_tick = [&]() {
            if (alive(sim, combat)) {
                const auto& u = sim.get_unit(combat);
                max_dist_from_home = std::max(max_dist_from_home, u.pos.chebyshev_dist(own.entrance));
            }
        };
        rig.run(360);
        ASSERT_TRUE(alive(sim, combat));
        ASSERT_TRUE(max_dist_from_home <= 24);
        ASSERT_TRUE(sim.get_unit(combat).pos.chebyshev_dist(foe.entrance) > 16);
    } TEST_END();

    TEST_CASE("AI62.17 Issue #132 Adaptive Anti-Thief/Fire Raid Defense: Raid Mines, Dynamic Strikers & Squad Intercept") {
        // After repeated steals by an enemy Thief+Fire raid squad, Hard adapts by:
        //  (a) planting defensive anti-raid mines along approaches to own hill.raid (even with home_first=false & war_free_only=true),
        //  (b) dispatching temporary strikers without blocking ignition, and
        //  (c) proactively intercepting an approaching Fire Ant escorting Thieves before it reaches the hole.
        sim::SimulationEngine sim;
        empty_field(sim, 6220);
        const MapInfo map(sim);
        const HillInfo& own = map.hill(0);
        const HillInfo& foe = map.hill(1);
        sim.set_player_score(0, 500);
        for (int i = 0; i < 4; ++i) sim.spawn_unit(0, sim::AntType::Worker, TileCoord{own.origin.x + i, own.origin.y + 4});
        sim.spawn_unit(0, sim::AntType::Bomber, TileCoord{own.origin.x + 4, own.origin.y + 3});
        const uint32_t combat = sim.spawn_unit(0, sim::AntType::Combat, TileCoord{own.origin.x + 2, own.origin.y + 5});
        // Enemy moving worker so Memory::plays(1) is true, plus 2 Thieves + 1 Fire raid squad.
        const uint32_t e_work = sim.spawn_unit(1, sim::AntType::Worker, TileCoord{foe.origin.x - 2, foe.origin.y - 2});
        const uint32_t t1 = sim.spawn_unit(1, sim::AntType::Thief, TileCoord{own.raid.x + 3, own.raid.y});
        const uint32_t t2 = sim.spawn_unit(1, sim::AntType::Thief, TileCoord{own.raid.x + 4, own.raid.y + 1});
        const uint32_t e_fire = sim.spawn_unit(1, sim::AntType::Fire, TileCoord{own.raid.x + 12, own.raid.y});
        sim.issue_group_move_order({e_work}, TileCoord{foe.origin.x - 4, foe.origin.y - 4});
        sim.apply_command(command_of(CommandType::GroupSpecial, 1, {t1}, own.entrance.x, own.entrance.y));
        sim.apply_command(command_of(CommandType::GroupSpecial, 1, {t2}, own.entrance.x, own.entrance.y));
        LevelPlan plan = plan_for(Level::Hard);
        plan.r4_tactics = true;
        Rig rig(sim, 0, Level::Hard, std::make_unique<StandardBot>(plan), 4, 4);
        rig.run(140);
        // The first wave leaves. Give the Bomber a clear casting window before the escort arrives.
        for (const auto thief : {t1, t2}) if (alive(sim, thief)) sim.remove_unit_silent(thief);
        rig.run(280);
        // Move the Fire Ant + a Thief escort toward own.raid from 12 tiles out to test proactive squad intercept.
        if (alive(sim, e_fire)) sim.issue_group_move_order({e_fire}, TileCoord{own.raid.x + 7, own.raid.y});
        rig.run(240);
        const StandardBot& bot = rig.as<StandardBot>();
        ASSERT_TRUE(alive(sim, combat));
        ASSERT_TRUE(bot.mines().raid_planted() >= 1u);
        ASSERT_TRUE(bot.thief_guard().meets_started() > 0u);
        const auto after = BotView::build(sim, 0, &map);
        for (const auto& a : after.mine()) {
            if (a.idle()) for (const auto& tile : east_tiles(own)) ASSERT_FALSE(a.tile == tile);
        }
        ASSERT_TRUE(bot.fight().fights_started() >= 1u);
    } TEST_END();

    TEST_CASE("AI62.18 Issue #132 Water-Edge Ongoing Fight Flanking Defense, Landward Approach & Water-Hunt Parity") {
        // (a) Combat Ant on mud 2 tiles from water (y=22..26, exact replay geometry) approached from the landward side by an enemy Fire Ant
        //     breaks off sideways instead of letting itself be knocked into y=22 water.
        {
            sim::SimulationEngine sim;
            empty_field(sim, 6221);
            for (int32_t y = 19; y <= 21; ++y) {
                for (int32_t x = 15; x <= 25; ++x) sim.grid_mut().set_terrain_class(x, y, sim::movement::kTerrainMud);
            }
            for (int32_t y = 22; y <= 26; ++y) {
                for (int32_t x = 15; x <= 25; ++x) sim.grid_mut().set_terrain_class(x, y, sim::movement::kTerrainWater);
            }
            const MapInfo map(sim);
            const HillInfo& own = map.hill(0);
            for (int i = 0; i < 4; ++i) sim.spawn_unit(0, sim::AntType::Worker, TileCoord{own.origin.x + i, own.origin.y + 4});
            const uint32_t combat = sim.spawn_unit(0, sim::AntType::Combat, TileCoord{20, 20});
            const uint32_t e_fire = sim.spawn_unit(1, sim::AntType::Fire, TileCoord{20, 18});
            LevelPlan plan = plan_for(Level::Hard);
            plan.r4_tactics = true;
            Rig rig(sim, 0, Level::Hard, std::make_unique<StandardBot>(plan), 4, 4);
            sim.issue_group_attack_order({e_fire}, TileCoord{20, 20});
            rig.after_sim_tick = [&]() {
                if (alive(sim, e_fire) && alive(sim, combat) && sim.current_tick() % 30 == 25) {
                    const auto& c_u = sim.get_unit(combat);
                    if (sim.get_unit(e_fire).state == sim::UnitState::Idle) sim.issue_group_attack_order({e_fire}, c_u.pos);
                }
            };
            rig.run(180);
            ASSERT_TRUE(alive(sim, combat));
            ASSERT_TRUE(sim.get_unit(combat).pos.y < 22);
        }
        // (b) Water-hunt parity: when the ENEMY has water behind it (y=22) and our Combat Ant is on the landward side (y=19),
        //     water_hunt still punches the enemy into water to drown it!
        {
            sim::SimulationEngine sim;
            empty_field(sim, 6222);
            for (int32_t y = 22; y <= 26; ++y) {
                for (int32_t x = 15; x <= 25; ++x) sim.grid_mut().set_terrain_class(x, y, sim::movement::kTerrainWater);
            }
            const MapInfo map(sim);
            const HillInfo& own = map.hill(0);
            for (int i = 0; i < 4; ++i) sim.spawn_unit(0, sim::AntType::Worker, TileCoord{own.origin.x + i, own.origin.y + 4});
            const uint32_t combat = sim.spawn_unit(0, sim::AntType::Combat, TileCoord{20, 19});
            const uint32_t foe = sim.spawn_unit(1, sim::AntType::Worker, TileCoord{20, 21});
            LevelPlan plan = plan_for(Level::Hard);
            plan.r4_tactics = true;
            Rig rig(sim, 0, Level::Hard, std::make_unique<StandardBot>(plan), 4, 4);
            rig.run(180);
            ASSERT_TRUE(alive(sim, combat));
            ASSERT_FALSE(alive(sim, foe));
        }
    } TEST_END();

    TEST_CASE("AI62.19 Stun counter, fire flank, refuge and water evacuation") {
        sim::SimulationEngine sim;
        empty_field(sim, 6219);
        const auto fire = sim.spawn_unit(0, sim::AntType::Fire, {20, 20});
        sim.spawn_unit(1, sim::AntType::Fire, {21, 20});
        sim.get_unit(fire).state = sim::UnitState::Stunned;
        const MapInfo map(sim);
        StandardBot bot(plan_for(Level::Hard));
        bot.start(BotContext{0, Profile{}, 1, &map});
        Orders orders;
        bot.think(BotView::build(sim, 0, &map), orders);
        ASSERT_TRUE(ordered(orders, fire, CommandType::GroupAttack, {21, 20}));
        sim.grid_mut().place_firewall(22, 20, 1);
        const auto view = BotView::build(sim, 0, &map);
        AntView ours = view.mine().front();
        ours.hp = 7;
        const auto& foe = view.others().front();
        const auto landing = knock_landing(view, ours, foe);
        ASSERT_TRUE(landing.hazard == Hazard::FireRecovery);
        ASSERT_EQ(landing.recovery_ticks, 6);
        const TradeEvaluator trade{view};
        ASSERT_TRUE(trade.score(ours, foe) < 0);
        ours.tile = trade.fire_safe_approach_tile(ours, foe);
        ASSERT_TRUE(ours.tile.x >= 0 && knock_landing(view, ours, foe).hazard != Hazard::FireRecovery);

        sim::SimulationEngine field;
        empty_field(field, 6221);
        const auto keeper = field.spawn_unit(0, sim::AntType::Fire, {20, 20});
        field.spawn_unit(1, sim::AntType::Combat, {21, 20});
        field.grid_mut().place_firewall(20, 21, 0);
        const auto worker = field.spawn_unit(0, sim::AntType::Worker, {30, 30});
        field.spawn_unit(1, sim::AntType::Worker, {29, 30});
        field.grid_mut().set_terrain_class(31, 30, sim::movement::kTerrainWater);
        const MapInfo terrain(field);
        StandardBot guard(plan_for(Level::Hard));
        guard.start(BotContext{0, Profile{}, 1, &terrain});
        orders.clear();
        guard.think(BotView::build(field, 0, &terrain), orders);
        ASSERT_TRUE(ordered(orders, keeper, CommandType::GroupMove, {20, 21}));
        ASSERT_EQ(guard.ledger().owner(worker), StandardBot::kSurvival);
        ASSERT_TRUE(ordered(orders, worker, CommandType::GroupMove, {30, 29}) ||
                    ordered(orders, worker, CommandType::GroupMove, {30, 31}));
    } TEST_END();

    TEST_CASE("AI62.20 Egg expenditure is not theft and the three ignition tiles remain clear") {
        sim::SimulationEngine sim;
        empty_field(sim, 6222);
        sim.set_player_score(0, 500);
        sim.set_player_eggs(0, 2);
        sim.spawn_unit(0, sim::AntType::Fire, {10, 9});
        sim.spawn_unit(1, sim::AntType::Thief, {10, 6});
        const MapInfo map(sim);
        Memory memory;
        memory.update(BotView::build(sim, 0, &map), map, true);
        ASSERT_TRUE(sim.hatch_ant(0, sim::AntType::Worker));
        memory.update(BotView::build(sim, 0, &map), map, true);
        ASSERT_EQ(memory.steals_within(3600), 0u);
        sim.set_player_score(0, 250);
        sim.mark_world_state_dirty();
        memory.update(BotView::build(sim, 0, &map), map, true);
        ASSERT_EQ(memory.steals_within(3600), 1u);

        sim::SimulationEngine base;
        empty_field(base, 6223);
        base.spawn_unit(0, sim::AntType::Fire, {10, 9});
        for (int i = 0; i < 4; ++i) base.spawn_unit(0, sim::AntType::Worker, {10 + i, 11});
        base.spawn_unit(1, sim::AntType::Thief, {40, 30});
        base.spawn_unit(1, sim::AntType::Thief, {41, 30});
        Rig rig(base, 0, Level::Hard, std::make_unique<StandardBot>(plan_for(Level::Hard)), 4, 4);
        rig.run(600);
        for (const auto& t : east_tiles(map.hill(0))) ASSERT_TRUE(base.grid().has_fire_at(t));
        ASSERT_EQ(rig.as<StandardBot>().thief_guard().meets(), 0u);
    } TEST_END();

    TEST_CASE("AI62.21 Critical keeper, final mixed-order veto and sticky retreat") {
        sim::SimulationEngine sim;
        empty_field(sim, 6224);
        const auto fire = sim.spawn_unit(0, sim::AntType::Fire, {8, 4});
        const auto hurt = sim.spawn_unit(0, sim::AntType::Worker, {5, 3});
        const auto fit = sim.spawn_unit(0, sim::AntType::Worker, {6, 2});
        sim.get_unit(fire).hp = 2;
        sim.get_unit(hurt).hp = 1;
        sim.get_unit(hurt).state = sim::UnitState::Stunned;
        const MapInfo map(sim);
        Profile profile{};
        StandardBot bot(plan_for(Level::Hard));
        bot.start(BotContext{0, profile, 1, &map});
        Orders orders;
        const auto view = BotView::build(sim, 0, &map);
        bot.think(view, orders);
        for (const auto id : {fire, hurt}) {
            ASSERT_EQ(bot.ledger().owner(id), StandardBot::kSurvival);
            ASSERT_TRUE(ordered(orders, id, CommandType::GroupMove, map.hill(0).entrance));
        }
        orders.clear();
        orders.move({hurt, fit}, {25, 25});
        orders.special(fire, {9, 4});
        AntLedger ledger;
        TaskContext context{view, orders, ledger, profile, map, 0};
        SurvivalTask{}.veto(context);
        ASSERT_EQ(orders.intents().size(), 1u);
        ASSERT_EQ(orders.intents().front().command.ants.size(), 1u);
        ASSERT_TRUE(ordered(orders, fit, CommandType::GroupMove, {25, 25}));
        Tactics tactics;
        tactics.plan = plan_for(Level::Hard);
        tactics.retreat_requests.push_back(hurt);
        RetreatTask retreat(StandardBot::kRetreat, tactics);
        retreat.step(context);
        retreat.step(context);
        ASSERT_EQ(retreat.retreating(), 1u);
        sim.get_unit(hurt).state = sim::UnitState::EnteringBase;
        sim.mark_world_state_dirty();
        const auto entering = BotView::build(sim, 0, &map);
        TaskContext inside{entering, orders, ledger, profile, map, 0};
        retreat.step(inside);
        ASSERT_EQ(retreat.retreating(), 0u);
    } TEST_END();

    TEST_CASE("AI62.22 Walking casts abort before contact on grass and sand but never during the clip") {
        for (const bool sand : {false, true}) {
            sim::SimulationEngine sim;
            empty_field(sim, 6225);
            const auto fire = sim.spawn_unit(0, sim::AntType::Fire, {12, 6});
            if (sand) for (int x = 9; x <= 16; ++x) sim.grid_mut().set_terrain_class(x, 6, sim::movement::kTerrainSand);
            const MapInfo map(sim);
            Tactics tactics;
            tactics.plan = plan_for(Level::Hard);
            tactics.wall_demand = true;
            WallTask walls(StandardBot::kWalls, tactics);
            AntLedger ledger;
            Orders orders;
            Profile profile{};
            const auto look = [&]() {
                orders.clear();
                const auto v = BotView::build(sim, 0, &map);
                TaskContext c{v, orders, ledger, profile, map, 0};
                walls.step(c);
            };
            look();
            ASSERT_EQ(walls.walls_ordered(), 1u);
            sim.get_unit(fire).state = sim::UnitState::Walking;
            sim.spawn_unit(1, sim::AntType::Worker, {sand ? 14 : 13, 6});
            const auto view = BotView::build(sim, 0, &map);
            ASSERT_TRUE(cast_threatened(view, view.mine().front(), {8, 6}));
            ASSERT_EQ(busy_ticks(sim::UnitState::Stunned), 0);
            look();
            ASSERT_FALSE(orders.intents().empty());
            ASSERT_TRUE(orders.intents().front().command.type == CommandType::Stop);
            look();
            ASSERT_TRUE(orders.intents().empty());
            sim.get_unit(fire).state = sim::UnitState::PlacingFire;
            sim.mark_world_state_dirty();
            const auto busy = BotView::build(sim, 0, &map);
            TaskContext c{busy, orders, ledger, profile, map, 0};
            ASSERT_FALSE(abort_walk_in(c, busy.mine().front(), {8, 6}));
        }
    } TEST_END();

    TEST_CASE("AI62.23 Siege chooses the gate caster over a decoy and preserves pursuit history") {
        sim::SimulationEngine sim;
        empty_field(sim, 6226);
        const auto defender = sim.spawn_unit(0, sim::AntType::Fire, {8, 3});
        for (int i = 0; i < 4; ++i) sim.spawn_unit(0, sim::AntType::Combat, {9 + i, 4});
        const auto bait = sim.spawn_unit(1, sim::AntType::Fire, {13, 3});
        sim.get_unit(bait).hp = 3;
        const auto arsonist = sim.spawn_unit(1, sim::AntType::Fire, {7, 2});
        sim.get_unit(arsonist).state = sim::UnitState::PlacingFire;
        sim.grid_mut().place_firewall(6, 2, 1);
        const MapInfo map(sim);
        Profile profile{};
        StandardBot bot(plan_for(Level::Hard));
        bot.start(BotContext{0, profile, 1, &map});
        Orders orders;
        const auto view = BotView::build(sim, 0, &map);
        bot.think(view, orders);
        ASSERT_TRUE(bot.tactics().base_fire_in);
        ASSERT_TRUE(bot.tactics().fire_def_active);
        ASSERT_EQ(enemy_strength(view, {7, 2}, 2, 0u, 3u).value(), 10u);
        ASSERT_EQ(enemy_strength(view, {7, 2}, 2, arsonist, 3u).value(), 0u);
        ASSERT_FALSE(ordered(orders, defender, CommandType::GroupAttack, {13, 3}));

        Tactics tactics;
        tactics.plan = plan_for(Level::Hard);
        PursuitWatch watch(tactics);
        FightTask fight(StandardBot::kFight, tactics);
        AntLedger ledger;
        sim::SimulationEngine chase;
        empty_field(chase, 6230);
        const auto pursuer = chase.spawn_unit(0, sim::AntType::Worker, {15, 15});
        chase.spawn_unit(1, sim::AntType::Fire, {20, 15});
        const MapInfo chase_map(chase);
        const auto attack = command_of(CommandType::GroupAttack, 0, {pursuer}, 20, 15);
        for (int i = 0; i <= 4; ++i) {
            chase.get_unit(pursuer).state = sim::UnitState::Walking;
            chase.mark_world_state_dirty();
            const auto current = BotView::build(chase, 0, &chase_map);
            TaskContext c{current, orders, ledger, profile, chase_map, 0};
            watch.on_command(attack, Bot::Fate::Sent, current.tick());
            watch.step(c, fight);
            tick_all(chase, 16);
        }
        ASSERT_TRUE(watch.orphan_stops() > 0u);
    } TEST_END();

    TEST_CASE("AI62.26 A Combat Ant denies the next ignition only while the caster threatens the ring") {
        sim::SimulationEngine sim;
        empty_field(sim, 6227);
        const auto defender = sim.spawn_unit(0, sim::AntType::Combat, {5, 1});
        const auto caster = sim.spawn_unit(1, sim::AntType::Fire, {6, 2});
        sim.grid_mut().place_firewall(6, 2, 1);
        sim.get_unit(caster).state = sim::UnitState::PlacingFire;
        const MapInfo map(sim);
        Profile profile{};
        StandardBot bot(plan_for(Level::Hard));
        bot.start(BotContext{0, profile, 1, &map});
        Orders orders;
        bot.think(BotView::build(sim, 0, &map), orders);
        ASSERT_TRUE(ordered(orders, defender, CommandType::GroupMove, {5, 2}));
        ASSERT_EQ(bot.ledger().owner(defender), StandardBot::kRingBlock);
        sim.get_unit(defender).set_tile_pos(5, 2);
        sim.mark_world_state_dirty();
        Orders holding;
        bot.think(BotView::build(sim, 0, &map), holding);
        ASSERT_EQ(bot.ledger().owner(defender), StandardBot::kRingBlock);
        ASSERT_TRUE(holding.intents().empty());
        sim.remove_unit_silent(caster);
        Orders after;
        bot.think(BotView::build(sim, 0, &map), after);
        ASSERT_TRUE(bot.tactics().base_fire_in);
        ASSERT_EQ(bot.ledger().count(StandardBot::kRingBlock), 0u);
        ASSERT_FALSE(ordered(after, defender, CommandType::GroupMove, {5, 2}));
    } TEST_END();

    TEST_CASE("AI62.27 The east-hole keeper fights a doser and the Combat Ant intercepts a Thief") {
        for (const bool doser : {false, true}) {
            sim::SimulationEngine sim;
            empty_field(sim, 6230);
            const auto keeper = sim.spawn_unit(0, sim::AntType::Fire, {9, doser ? 5 : 6});
            const auto guard = sim.spawn_unit(0, sim::AntType::Combat, {9, 7});
            sim.grid_mut().place_firewall(8, 5, 0);
            if (doser) {
                const auto fire = sim.spawn_unit(1, sim::AntType::Fire, {8, 5});
                sim.get_unit(fire).state = sim::UnitState::ExtinguishingFire;
                sim.spawn_unit(1, sim::AntType::Thief, {8, 7});
            }
            sim.spawn_unit(1, sim::AntType::Thief, {8, 6});
            const MapInfo map(sim);
            StandardBot bot(plan_for(Level::Hard));
            bot.start(BotContext{0, Profile{}, 1, &map});
            Orders orders;
            bot.think(BotView::build(sim, 0, &map), orders);
            ASSERT_FALSE(bot.tactics().base_fire_in);
            ASSERT_EQ(bot.ledger().count(StandardBot::kRingBlock), 0u);
            ASSERT_TRUE(ordered(orders, keeper, CommandType::GroupAttack, {8, doser ? 5 : 6}));
            ASSERT_TRUE(ordered(orders, guard, CommandType::GroupAttack, {8, 6}) ||
                        ordered(orders, guard, CommandType::GroupAttack, {8, 7}));
            for (const auto& intent : orders.intents()) {
                ASSERT_TRUE(intent.command.type != CommandType::Stop);
                ASSERT_TRUE(intent.command.type != CommandType::GroupMove);
            }
        }
    } TEST_END();

    TEST_CASE("AI62.28 Late untouched piles and the last exit from a Bomber pocket") {
        const auto mine = [](sim::SimulationEngine& sim, bool hard) {
            const MapInfo map(sim);
            Tactics tactics;
            tactics.plan = plan_for(Level::Hard);
            tactics.plan.r5_tactics = hard;
            tactics.plan.war_free_only = false;
            tactics.plan.mine_home = tactics.plan.mine_gate = tactics.plan.behind_mine_gate = 0;
            tactics.plan.mine_per_pile = 40;
            tactics.plan.mine_apart = 1;
            tactics.plan.mine_min_units = 1;
            AntLedger ledger;
            Orders orders;
            Profile profile{};
            const auto v = BotView::build(sim, 0, &map);
            TaskContext c{v, orders, ledger, profile, map, 0};
            MineTask task(StandardBot::kMines, tactics);
            task.step(c);
            return orders;
        };
        for (const auto ticks : {2400u, 5000u, 9000u}) {
            sim::SimulationEngine sim;
            empty_field(sim, 6231, ticks);
            sim.spawn_unit(0, sim::AntType::Bomber, {9, 6});
            sim.spawn_unit(1, sim::AntType::Worker, {52, 7});
            add_pile(sim, 38, 9, 100, 25);
            add_pile(sim, 12, 9, 100, 25);
            ASSERT_FALSE(mine(sim, false).intents().empty());
            ASSERT_TRUE(mine(sim, true).intents().empty());
        }

        sim::SimulationEngine edge;
        empty_field(edge, 6232);
        const auto bomber = edge.spawn_unit(0, sim::AntType::Bomber, {56, 26});
        edge.spawn_unit(1, sim::AntType::Worker, {48, 25});
        place_pile(edge, 57, 28, 40, 25, {{40, 372}, {0, kPileGone}});
        // The west opening is the only available plant site and the only way home.
        for (uint32_t x = 54; x < 60; ++x) {
            for (uint32_t y = 25; y <= 30; ++y) {
                if ((y == 26 && x <= 56) || (x == 56 && y == 27) || (x == 57 && y == 28)) continue;
                edge.grid_mut().place_bomb(x, y, 0);
            }
        }
        ASSERT_TRUE(ordered(mine(edge, false), bomber, CommandType::GroupSpecial, {55, 26}));
        ASSERT_TRUE(mine(edge, true).intents().empty());
        const MapInfo map(edge);
        const auto v = BotView::build(edge, 0, &map);
        ASSERT_TRUE(home_distance(v, v.mine().front(), map.hill(0)) < kNoContact);
    } TEST_END();

    TEST_CASE("AI62.29 A distant cast keeps walking and a sidestep survives the next look") {
        sim::SimulationEngine sim;
        empty_field(sim, 6233);
        const auto fire = sim.spawn_unit(0, sim::AntType::Fire, {31, 6});
        sim.get_unit(fire).state = sim::UnitState::Walking;
        sim.spawn_unit(1, sim::AntType::Thief, {25, 6});
        const auto thief = sim.spawn_unit(0, sim::AntType::Thief, {40, 25});
        sim.spawn_unit(1, sim::AntType::Worker, {39, 25});
        sim.grid_mut().set_terrain_class(41, 25, sim::movement::kTerrainWater);
        const MapInfo map(sim);
        Orders orders;
        AntLedger ledger;
        Profile profile{};
        SurvivalTask survival;
        Tactics tactics;
        tactics.plan = plan_for(Level::Hard);
        const auto look = [&]() {
            const auto v = BotView::build(sim, 0, &map);
            TaskContext c{v, orders, ledger, profile, map, 0};
            ASSERT_FALSE(cast_threatened(v, v.mine().front(), {8, 6}));
            ASSERT_FALSE(abort_walk_in(c, v.mine().front(), {8, 6}));
            survival.step(c, tactics);
        };
        look();
        ASSERT_EQ(ledger.owner(thief), StandardBot::kSurvival);
        sim.get_unit(thief).set_tile_pos(40, 24);
        tick_all(sim, 4);
        orders.clear();
        look();
        ASSERT_EQ(ledger.owner(thief), StandardBot::kSurvival);
        ASSERT_TRUE(orders.intents().empty());
        tick_all(sim, 24);
        look();
        ASSERT_EQ(ledger.owner(thief), kNoTask);
    } TEST_END();

    TEST_CASE("AI62.30 Only outbound distant Fire harvests stop during a threat") {
        for (const bool far : {false, true}) {
            sim::SimulationEngine sim;
            empty_field(sim, 6234);
            const auto fire = sim.spawn_unit(0, sim::AntType::Fire, {10, 6});
            add_pile(sim, far ? 30 : 14, 6, 100, 25);
            const MapInfo map(sim);
            HarvestTask::Params params;
            params.extra_types = static_cast<uint8_t>(1u << static_cast<unsigned>(sim::AntType::Fire));
            HarvestTask harvest(StandardBot::kHarvest, params);
            AntLedger ledger;
            Profile profile = profile_for(Level::Hard);
            Orders orders;
            const auto look = [&](int x, bool threat) {
                orders.clear();
                sim.get_unit(fire).set_tile_pos(x, 6);
                sim.mark_world_state_dirty();
                const auto v = BotView::build(sim, 0, &map);
                TaskContext c{v, orders, ledger, profile, map, 0};
                harvest.step(c, threat);
            };
            look(10, false);
            ASSERT_EQ(orders.intents().size(), 1u);
            harvest.on_command(orders.intents().front().command, Bot::Fate::Sent, 0);
            sim.get_unit(fire).state = sim::UnitState::Walking;
            look(11, true);
            ASSERT_TRUE(orders.intents().empty());
            look(10, true);
            ASSERT_TRUE(orders.intents().empty());
            look(11, true);
            if (far) {
                ASSERT_EQ(orders.intents().size(), 1u);
                ASSERT_TRUE(orders.intents().front().command.type == CommandType::Stop);
                sim.get_unit(fire).state = sim::UnitState::Idle;
                look(11, true);
                ASSERT_TRUE(orders.intents().empty());
            } else {
                ASSERT_TRUE(orders.intents().empty());
                ASSERT_EQ(ledger.owner(fire), StandardBot::kHarvest);
            }
        }
    } TEST_END();

    TEST_CASE("AI62.24 Countered sabotage and unsupported enemy gate mines stay home") {
        sim::SimulationEngine sim;
        empty_field(sim, 6227);
        sim.set_player_score(1, 500);
        sim.spawn_unit(0, sim::AntType::Fire, {40, 8});
        sim.spawn_unit(0, sim::AntType::Fire, {9, 8});
        sim.spawn_unit(0, sim::AntType::Bomber, {43, 8});
        for (int i = 0; i < 3; ++i) sim.spawn_unit(0, sim::AntType::Worker, {10 + i, 9});
        sim.spawn_unit(1, sim::AntType::Fire, {30, 25});
        sim.spawn_unit(1, sim::AntType::Worker, {31, 25});
        const MapInfo map(sim);
        Tactics tactics;
        tactics.plan = plan_for(Level::Hard);
        tactics.plan.sabotage = true;
        tactics.plan.sabotage_after = 0;
        tactics.plan.sabotage_safe = false;
        tactics.plan.chore_worth = false;
        tactics.plan.war_free_only = false;
        tactics.plan.mine_gate = 3;
        tactics.plan.mine_home = 0;
        tactics.plan.mine_per_pile = 0;
        Orders orders;
        AntLedger ledger;
        Profile profile{};
        const auto view = BotView::build(sim, 0, &map);
        TaskContext c{view, orders, ledger, profile, map, 0};
        SabotageTask sabotage(StandardBot::kSabotage, tactics);
        MineTask mine(StandardBot::kMines, tactics);
        sabotage.step(c);
        mine.step(c);
        ASSERT_EQ(mine.jobs(), 0u);
        ASSERT_TRUE(orders.intents().empty());
    } TEST_END();

    TEST_CASE("AI62.25 Synchronized staging, earlier replacement hatch, bounded spending and predator arena outcome") {
        sim::SimulationEngine sim;
        empty_field(sim, 6228);
        {
            sim::SimulationEngine field;
            empty_field(field, 6229);
            const auto lead = field.spawn_unit(0, sim::AntType::Worker, {20, 20});
            const auto backup = field.spawn_unit(0, sim::AntType::Combat, {16, 20});
            field.spawn_unit(1, sim::AntType::Fire, {21, 20});
            field.spawn_unit(1, sim::AntType::Worker, {22, 20});
            const auto snapshot = BotView::build(field, 0);
            const auto& front = snapshot.mine().front();
            const auto& support = snapshot.mine().back();
            ASSERT_EQ(front.id, lead);
            ASSERT_EQ(support.id, backup);
            const TradeEvaluator trade{snapshot};
            const auto regroup = trade.regroup_tile(front, snapshot.others().front(), {&front, &support}, 3);
            ASSERT_EQ(regroup.x, 18);
            ASSERT_EQ(regroup.y, 20);
            AntView far = support;
            far.tile = {5, 20};
            ASSERT_TRUE(trade.regroup_tile(front, snapshot.others().front(), {&front, &far}, 3).x < 0);
        }
        sim.set_player_eggs(0, 4);
        sim.set_player_score(0, 400);
        for (int i = 0; i < 3; ++i) sim.spawn_unit(0, sim::AntType::Worker, {12 + i, 10});
        sim.spawn_unit(1, sim::AntType::Worker, {30, 30});
        const MapInfo map(sim);
        StandardBot bot(plan_for(Level::Hard));
        bot.start(BotContext{0, Profile{}, 1, &map});
        Orders orders;
        const auto view = BotView::build(sim, 0, &map);
        bot.think(view, orders);
        ASSERT_EQ(bot.hatch().hatches_ordered(), 1u);
        bot.think(view, orders);
        ASSERT_EQ(bot.hatch().hatches_ordered(), 1u);
        ASSERT_FALSE(known_bot_kind("predator"));
        ASSERT_EQ(bench::bench_kind_of("PREDATOR"), std::string("predator"));
        const auto result = play_human_match("TREASURE", 7, false, 4800, false, "predator");
        ASSERT_TRUE(result.error.empty());
        ASSERT_EQ(result.seats[1].runs, std::string("predator"));
        ASSERT_TRUE(result.seats[1].banked > 0u);
        ASSERT_TRUE(result.seats[1].fires_lit >= 3u);
    } TEST_END();

    TEST_CASE("AI62.31 First mine covers home and a solo Bomber avoids a defended pile eight tiles from the enemy hill") {
        sim::SimulationEngine sim;
        empty_field(sim, 6231);
        add_pile(sim, 50, 12, 80, 25);
        sim.spawn_unit(0, sim::AntType::Bomber, {11, 8});
        for (int i = 0; i < 3; ++i) sim.spawn_unit(0, sim::AntType::Worker, {9 + i, 12});
        const auto worker = sim.spawn_unit(1, sim::AntType::Worker, {46, 11});
        sim.spawn_unit(1, sim::AntType::Combat, {51, 9});
        sim.issue_group_move_order({worker}, {46, 16});
        auto plan = plan_for(Level::Hard);
        plan.war_free_only = false;
        plan.assault = false;
        Rig rig(sim, 0, Level::Hard, std::make_unique<StandardBot>(plan), 4, 4);
        rig.run(480);
        const auto& bot = rig.as<StandardBot>();
        ASSERT_TRUE(bot.mines().home_planted() > 0u);
        for (const auto& item : rig.proposed) {
            const auto& cmd = item.second;
            if (cmd.type != CommandType::GroupSpecial) continue;
            const TileCoord t{cmd.tile_x, cmd.tile_y};
            ASSERT_TRUE(t.chebyshev_dist(rig.map().hill(1).origin) > 14);
        }
    } TEST_END();

    TEST_CASE("AI62.32 A wounded Fire intruder leaving the base still has a healthy finisher") {
        sim::SimulationEngine sim;
        empty_field(sim, 6232);
        const auto keeper = sim.spawn_unit(0, sim::AntType::Fire, {9, 5});
        const auto guard = sim.spawn_unit(0, sim::AntType::Combat, {10, 6});
        sim.spawn_unit(0, sim::AntType::Worker, {12, 10});
        const auto intruder = sim.spawn_unit(1, sim::AntType::Fire, {8, 5});
        sim.get_unit(intruder).state = sim::UnitState::ExtinguishingFire;
        const MapInfo map(sim);
        StandardBot bot(plan_for(Level::Hard));
        bot.start(BotContext{0, Profile{}, 1, &map});
        Orders first;
        bot.think(BotView::build(sim, 0, &map), first);
        ASSERT_EQ(bot.ledger().owner(keeper), StandardBot::kFight);
        for (const auto& in : first.intents()) bot.on_command(in.command, Bot::Fate::Sent, 0);
        tick_all(sim, 10);
        ASSERT_TRUE(sim.reset_unit_for_scenario(intruder, sim::AntType::Fire, {13, 5}));
        sim.get_unit(intruder).hp = 5;
        sim.get_unit(intruder).state = sim::UnitState::Walking;
        sim.mark_world_state_dirty();
        Orders finish;
        bot.think(BotView::build(sim, 0, &map), finish);
        ASSERT_EQ(bot.ledger().owner(keeper), StandardBot::kFight);
        ASSERT_TRUE(ordered(finish, keeper, CommandType::GroupAttack, {13, 5}) ||
                    ordered(finish, guard, CommandType::GroupAttack, {13, 5}));
    } TEST_END();

    TEST_CASE("AI62.33 An inside-leash zero-hit chase stops while a keeper covers the thief hole") {
        sim::SimulationEngine sim;
        empty_field(sim, 6233);
        const auto keeper = sim.spawn_unit(0, sim::AntType::Fire, {9, 6});
        const auto guard = sim.spawn_unit(0, sim::AntType::Combat, {11, 9});
        const auto runner = sim.spawn_unit(1, sim::AntType::Worker, {14, 9});
        sim.spawn_unit(1, sim::AntType::Thief, {15, 6});  // Eight tiles from the open hole.
        const MapInfo map(sim);
        Tactics tactics;
        tactics.plan = plan_for(Level::Hard);
        tactics.wall_keeper = keeper;
        PursuitWatch watch(tactics);
        FightTask fight(StandardBot::kFight, tactics);
        Profile profile{};
        AntLedger ledger;
        Orders orders;
        // Enemy motion is visible only while the walking clip actually plays.
        sim.issue_group_move_order({guard}, {11, 26});
        sim.issue_group_move_order({runner}, {14, 26});
        tick_all(sim, 4);
        const auto attack = command_of(CommandType::GroupAttack, 0, {guard}, 14, 9);
        for (int i = 0; i <= 6; ++i) {
            if (i) tick_all(sim, 16);
            const auto view = BotView::build(sim, 0, &map);
            TaskContext c{view, orders, ledger, profile, map, 0};
            if (!i) {
                fight.step(c);
                ledger.claim(guard, StandardBot::kFight);
                watch.on_command(attack, Bot::Fate::Sent, view.tick());
            }
            watch.step(c, fight);
            if (i < 6) ASSERT_EQ(watch.leash_aborts(), 0u);
        }
        ASSERT_EQ(tactics.hole_anchor, keeper);
        ASSERT_FALSE(ordered(orders, keeper, CommandType::GroupAttack, {14, 9}));
        ASSERT_EQ(watch.leash_aborts(), 1u);
        ASSERT_TRUE(tactics.is_chase_shunned(runner, 96));
        ASSERT_TRUE(tactics.return_home_until.count(guard) != 0u);
    } TEST_END();

    TEST_CASE("AI62.34 Four minutes left and 700 behind triggers a hatch and a committed wave that retargets") {
        sim::SimulationEngine sim;
        empty_field(sim, 6234, 9600);
        for (int i = 0; i < 4; ++i) sim.spawn_unit(0, sim::AntType::Combat, {40, 7 + i});
        tick_all(sim, 4800);
        const auto victim = sim.spawn_unit(1, sim::AntType::Worker, {43, 8});
        sim.spawn_unit(1, sim::AntType::Fire, {48, 9});
        sim.set_player_eggs(0, 3);
        sim.set_player_score(0, 600);
        sim.set_player_score(1, 1300);
        const MapInfo map(sim);
        Tactics tactics;
        tactics.plan = plan_for(Level::Hard);
        tactics.plan.rush_ticks = 1;
        HatchTask hatch(StandardBot::kHatch, tactics);
        RushTask rush(StandardBot::kRush, tactics);
        AntLedger ledger;
        ledger.set_rank(StandardBot::kRush, 5);
        Profile profile{};
        for (int i = 0; i < 2; ++i) {
            Orders orders;
            const auto view = BotView::build(sim, 0, &map);
            tactics.standing = standing_of(tactics.plan, view, map);
            TaskContext c{view, orders, ledger, profile, map, 0};
            hatch.step(c);
            rush.step(c);
            if (!i) ASSERT_EQ(view.ticks_left(), 4800u);
            ASSERT_EQ(hatch.hatches_ordered(), 1u);
            ASSERT_TRUE(rush.assaulting() && ledger.count(StandardBot::kRush) >= 3u);
            ASSERT_TRUE(ordered(orders, view.mine().front().id, CommandType::GroupAttack, i ? TileCoord{48, 9} : TileCoord{43, 8}));
            for (const auto& in : orders.intents()) rush.on_command(in.command, Bot::Fate::Sent, view.tick());
            if (!i) {
                sim.remove_unit_silent(victim);
                tick_all(sim, 12);
            }
        }
    } TEST_END();

    TEST_CASE("AI62.35 Styled Hard openings are reproducible and cover four orders") {
        std::set<std::array<sim::AntType, 5>> variants;
        for (uint64_t seed = 1; seed <= 64; ++seed) {
            BotRng a(seed), b(seed);
            auto p = plan_for(Level::Hard, Style::Random, a);
            const auto q = plan_for(Level::Hard, Style::Random, b);
            ASSERT_TRUE(p.opening_order == q.opening_order);
            ASSERT_EQ(p.contest_opening_ants, q.contest_opening_ants);
            variants.insert(p.opening_order);
            without_score_batch(p);
            ASSERT_EQ(p.opening_order.front(), sim::AntType::Fire);
            ASSERT_EQ(p.opening_order[1], sim::AntType::Bomber);
        }
        ASSERT_EQ(variants.size(), 4u);
    } TEST_END();

    TEST_CASE("AI62.36 A second intrusion takes over a walking defender without a stale stop") {
        sim::SimulationEngine sim;
        empty_field(sim, 6236);
        sim.grid_mut().set_anthill(0, {20, 40});
        for (int i = 0; i < 6; ++i) sim.spawn_unit(0, sim::AntType::Worker, {5 + i, 5});
        const auto first = sim.spawn_unit(1, sim::AntType::Fire, {24, 41});
        const auto defender = sim.spawn_unit(0, sim::AntType::Fire, {26, 42});
        sim.spawn_unit(0, sim::AntType::Combat, {25, 42});
        const MapInfo map(sim);
        Tactics tactics;
        tactics.plan = plan_for(Level::Hard);
        tactics.plan.defenders = 2;
        AntLedger ledger;
        Profile profile{};
        FightTask fight(StandardBot::kFight, tactics);
        const auto look = [&]() {
            Orders orders;
            const auto view = BotView::build(sim, 0, &map);
            TaskContext c{view, orders, ledger, profile, map, 0};
            fight.step(c);
            return orders;
        };
        look();
        ASSERT_EQ(ledger.owner(defender), StandardBot::kFight);
        sim.remove_unit_silent(first);
        const auto second = sim.spawn_unit(1, sim::AntType::Fire, {24, 42});
        sim.get_unit(defender).state = sim::UnitState::Walking;
        sim.mark_world_state_dirty();
        const auto next = look();
        const auto team = fight.defenders_of(second);
        ASSERT_TRUE(std::find(team.begin(), team.end(), defender) != team.end());
        ASSERT_TRUE(std::any_of(next.intents().begin(), next.intents().end(), [&](const auto& in) {
            return in.command.type == CommandType::GroupMove && in.command.ants.front() == defender;
        }));
        ASSERT_FALSE(ordered(next, defender, CommandType::Stop, {0, 0}));
    } TEST_END();

    TEST_CASE("AI62.37 Deflected and second-attacker drowning override a favorable water push") {
        sim::SimulationEngine sim;
        empty_field(sim, 6237);
        sim.spawn_unit(0, sim::AntType::Fire, {26, 42});
        sim.spawn_unit(1, sim::AntType::Worker, {25, 42});
        sim.grid_mut().set_terrain_class(24, 42, sim::movement::kTerrainWater);
        sim.grid_mut().get_cell_mut(27, 42).static_solid = true;
        for (const int y : {41, 43}) sim.grid_mut().set_terrain_class(27, y, sim::movement::kTerrainWater);
        const auto check = [&]() {
            const auto view = BotView::build(sim, 0);
            const auto& a = view.mine().front();
            const auto& foe = view.others().front();
            ASSERT_TRUE(knock_landing(view, a, foe).hazard == Hazard::Water);
            ASSERT_TRUE(standard_detail::push_risk(view, a));
            ASSERT_EQ(TradeEvaluator{view}.score(a, foe), -1000);
        };
        check();
        sim.grid_mut().get_cell_mut(27, 42).static_solid = false;
        sim.spawn_unit(1, sim::AntType::Thief, {25, 41});
        check();
        const MapInfo map(sim);
        StandardBot bot(plan_for(Level::Hard));
        bot.start(BotContext{0, Profile{}, 1, &map});
        Orders orders;
        bot.think(BotView::build(sim, 0, &map), orders);
        ASSERT_FALSE(ordered(orders, 1, CommandType::GroupAttack, {25, 42}));
    } TEST_END();

    TEST_CASE("AI62.38 TREASURE three-Fire monopoly crosses confirmed walls and replenishes past three hatches") {
        sim::SimulationEngine sim;
        sim.init(level_of("TREASURE"), 6238, 3);
        for (uint8_t team : {uint8_t{0}, uint8_t{1}}) {
            for (auto id : ants_of(sim, team)) sim.remove_unit_silent(id);
        }
        const auto initial = BotView::build(sim, 0);
        for (const auto& p : initial.powerups()) if (p.kind == sim::AntType::Fire) sim.grid_mut().clear_powerup(p.tile.x, p.tile.y);
        const MapInfo map(sim);
        const auto& hill = map.hill(1);
        const auto own = map.hill(0).origin;
        const auto caster = sim.spawn_unit(0, sim::AntType::Fire, {hill.origin.x - 5, hill.origin.y});
        for (int i = 0; i < 2; ++i) sim.spawn_unit(0, sim::AntType::Fire, {own.x - 1, own.y + i});
        for (int i = 0; i < 5; ++i) sim.spawn_unit(1, sim::AntType::Worker, {hill.origin.x + 4, hill.origin.y + i});
        sim.set_player_score(1, 800);
        auto plan = plan_for(Level::Hard);
        plan.sabotage_after = 0;
        plan.wall_trigger = WallTrigger::Never;
        Rig rig(sim, 0, Level::Hard, std::make_unique<StandardBot>(plan), 4, 4);
        bool lit = false;
        size_t walked = 0;
        bool harvest = false;
        for (int i = 0; i < 640; ++i) {
            rig.tick();
            ASSERT_TRUE(alive(sim, caster));
            const auto t = sim.get_unit(caster).pos;
            const auto& bot = rig.as<StandardBot>();
            if (bot.ledger().count(StandardBot::kHarvest) >= 1u) harvest = true;
            if (sim.grid().has_fire_at(t)) { lit = true; ++walked; }
            if (lit) ASSERT_TRUE(sim.grid().has_fire_at(t));
        }
        ASSERT_TRUE(walked > 40u && harvest);
        ASSERT_EQ(ants_of(sim, 0).size(), 3u);
        ASSERT_EQ(rig.as<StandardBot>().sabotage().escorts(), 0u);
        ASSERT_TRUE(rig.as<StandardBot>().sabotage().walls_ordered() >= 3u);
        sim::SimulationEngine roster;
        empty_field(roster, 6238);
        for (int i = 0; i < 3; ++i) roster.spawn_unit(0, sim::AntType::Worker, {10 + i, 10});
        roster.spawn_unit(1, sim::AntType::Worker, {30, 30});
        roster.set_player_eggs(0, 6);
        roster.set_player_score(0, 1000);
        const MapInfo terrain(roster);
        Tactics tactics;
        tactics.plan = plan;
        HatchTask hatch(StandardBot::kHatch, tactics);
        AntLedger ledger;
        Profile profile{};
        for (uint32_t i = 1; i <= 4; ++i) {
            Orders orders;
            const auto v = BotView::build(roster, 0, &terrain);
            TaskContext c{v, orders, ledger, profile, terrain, 0};
            hatch.step(c);
            ASSERT_EQ(hatch.hatches_ordered(), i);
            tick_all(roster, i >= 3u ? 700 : 500);
        }
    } TEST_END();

    TEST_CASE("AI62.39 Sealed east walls and a loaded central Thief leave the Fire keeper free") {
        sim::SimulationEngine sim;
        empty_field(sim, 6239);
        sim.grid_mut().set_anthill(0, {21, 34});
        const auto fire = sim.spawn_unit(0, sim::AntType::Fire, {25, 36});
        const auto thief = sim.spawn_unit(1, sim::AntType::Thief, {29, 29});
        sim.get_unit(thief).pick_up_food(1, 25);
        add_pile(sim, 20, 29, 80, 25);
        for (uint32_t y = 35; y <= 37; ++y) sim.grid_mut().place_firewall(25, y, 0);
        const MapInfo map(sim);
        StandardBot bot(plan_for(Level::Hard));
        bot.start(BotContext{0, Profile{}, 1, &map});
        Orders orders;
        bot.think(BotView::build(sim, 0, &map), orders);
        ASSERT_EQ(bot.tactics().hole_anchor, 0u);
        ASSERT_TRUE(bot.ledger().owner(fire) != StandardBot::kHomePost);
    } TEST_END();

    TEST_CASE("AI62.40 Paired fighters stagger contact and acknowledge a separate flank") {
        sim::SimulationEngine sim;
        empty_field(sim, 6240);
        const auto lead = sim.spawn_unit(0, sim::AntType::Combat, {10, 6});
        const auto partner = sim.spawn_unit(0, sim::AntType::Combat, {12, 7});
        for (int i = 0; i < 3; ++i) sim.spawn_unit(0, sim::AntType::Worker, {25, 25 + i});
        sim.spawn_unit(1, sim::AntType::Fire, {8, 6});
        const MapInfo map(sim);
        Tactics tactics;
        tactics.plan = plan_for(Level::Hard);
        tactics.plan.defenders = 2;
        FightTask fight(StandardBot::kFight, tactics);
        AntLedger ledger;
        Profile profile{};
        for (int i = 0; i < 3; ++i) {
            Orders orders;
            const auto view = BotView::build(sim, 0, &map);
            TaskContext c{view, orders, ledger, profile, map, 0};
            fight.step(c);
            if (!i) {
                ASSERT_TRUE(ordered(orders, lead, CommandType::GroupAttack, {8, 6}));
                ASSERT_FALSE(ordered(orders, partner, CommandType::GroupAttack, {8, 6}));
                ASSERT_TRUE(std::any_of(orders.intents().begin(), orders.intents().end(), [&](const auto& in) {
                    return in.command.type == CommandType::GroupMove && in.command.ants.front() == partner &&
                        tc(in.command.tile_x, in.command.tile_y) != tc(9, 6);
                }));
                for (const auto& in : orders.intents()) fight.on_command(in.command, Bot::Fate::Sent, 3);
            } else ASSERT_TRUE(orders.intents().empty());
            tick_all(sim, 4);
        }
    } TEST_END();

    TEST_CASE("AI62.41 Survival rate limit, preventive healing, aborted mining and loaded escape") {
        sim::SimulationEngine sim;
        empty_field(sim, 6241);
        const auto fire = sim.spawn_unit(0, sim::AntType::Fire, {29, 29});
        sim.spawn_unit(1, sim::AntType::Worker, {29, 28});
        sim.spawn_unit(1, sim::AntType::Worker, {30, 29});
        const auto thief = sim.spawn_unit(0, sim::AntType::Thief, {40, 26});
        sim.get_unit(thief).pick_up_food(1, 50);
        sim.spawn_unit(1, sim::AntType::Worker, {39, 26});
        sim.grid_mut().place_bomb(39, 25, 1);
        sim.grid_mut().set_terrain_class(41, 26, sim::movement::kTerrainWater);
        const auto hurt = sim.spawn_unit(0, sim::AntType::Bomber, {21, 16});
        sim.get_unit(hurt).hp = 4;
        const MapInfo map(sim);
        Tactics tactics;
        tactics.plan = plan_for(Level::Hard);
        AntLedger ledger;
        Profile profile{};
        SurvivalTask survival;
        int attacks = 0;
        int last = -20;
        for (int i = 0; i < 32; i += 4) {
            Orders orders;
            const auto v = BotView::build(sim, 0, &map);
            TaskContext c{v, orders, ledger, profile, map, 0};
            survival.step(c, tactics);
            ASSERT_EQ(ledger.owner(thief), StandardBot::kSurvival);
            if (!i) ASSERT_TRUE(ordered(orders, hurt, CommandType::GroupMove, map.hill(0).entrance));
            bool escaped = false;
            for (const auto& in : orders.intents()) {
                const auto& cmd = in.command;
                if (cmd.type == CommandType::GroupAttack && cmd.ants.front() == fire) {
                    ASSERT_TRUE(i - last >= 8);
                    last = i;
                    ++attacks;
                }
                if (cmd.type == CommandType::GroupMove && cmd.ants.front() == thief) {
                    ASSERT_TRUE(cmd.tile_x <= 40 && cmd.tile_y < 26 && !sim.grid().has_bomb_at({cmd.tile_x, cmd.tile_y}));
                    escaped = true;
                }
            }
            if (!i) ASSERT_TRUE(escaped);
            tick_all(sim, 4);
        }
        ASSERT_TRUE(attacks >= 2);
        sim::SimulationEngine field;
        empty_field(field, 6241);
        const auto bomber = field.spawn_unit(0, sim::AntType::Bomber, {10, 10});
        add_pile(field, 31, 10, 100, 25);
        field.spawn_unit(1, sim::AntType::Worker, {40, 10});
        const MapInfo terrain(field);
        ledger.release_all(StandardBot::kSurvival);
        tactics.plan.mine_percent = 300;
        tactics.plan.mine_home = tactics.plan.mine_gate = tactics.plan.behind_mine_gate = 0;
        tactics.plan.mine_per_pile = 40;
        tactics.plan.mine_apart = tactics.plan.mine_min_units = 1;
        tactics.plan.war_free_only = false;
        MineTask mine(StandardBot::kMines, tactics);
        const auto look = [&]() {
            Orders orders;
            const auto v = BotView::build(field, 0, &terrain);
            TaskContext c{v, orders, ledger, profile, terrain, 0};
            mine.step(c);
            return orders;
        };
        ASSERT_FALSE(look().intents().empty());
        field.get_unit(bomber).state = sim::UnitState::Walking;
        field.spawn_unit(1, sim::AntType::Worker, {31, 13});
        field.spawn_unit(1, sim::AntType::Worker, {32, 13});
        ASSERT_TRUE(ordered(look(), bomber, CommandType::GroupMove, terrain.hill(0).queue));
        ASSERT_TRUE(!tactics.retreat_requests.empty() && look().intents().empty());
    } TEST_END();

    TEST_CASE("AI62.42 Hard chains combat and harvest mud clicks, beats plain walking and reserves the urgent budget") {
        const auto crossing = [](bool fast, uint64_t& ticks) {
            sim::SimulationEngine sim;
            empty_field(sim, 6242);
            for (int y = 2; y < 30; ++y) for (int x = 14; x <= 21; ++x)
                sim.grid_mut().set_terrain_class(x, y, sim::movement::kTerrainMud);
            const auto worker = sim.spawn_unit(0, sim::AntType::Worker, {14, 12});
            add_pile(sim, 25, 12, 100, 25);
            const MapInfo map(sim);
            StandardBot bot(plan_for(Level::Hard));
            bot.start(BotContext{0, Profile{}, 1, &map});
            Orders orders;
            bot.think(BotView::build(sim, 0, &map), orders);
            ASSERT_EQ(bot.ledger().owner(worker), StandardBot::kHarvest);
            ASSERT_EQ(orders.chains(), 1u);
            const auto& last = orders.intents().back().command;
            ASSERT_TRUE(last.tile_x >= 23);
            if (!fast) sim.issue_group_move_order({worker}, {last.tile_x, last.tile_y});
            int due = 0;
            for (const auto& in : orders.intents()) {
                if (!in.chain) continue;
                due += static_cast<int>(in.gap_lo);
                while (static_cast<int>(sim.current_tick()) < due) sim.tick();
                if (fast) sim.issue_group_move_order({worker}, {in.command.tile_x, in.command.tile_y});
            }
            while (sim.current_tick() < 250 && sim.get_unit(worker).pos.x < 22) sim.tick();
            ticks = sim.current_tick();
        };
        uint64_t quick = 0, slow = 0;
        crossing(true, quick);
        crossing(false, slow);
        ASSERT_TRUE(quick < slow);
        // The original pickup was ordered on grass. Only the later walk
        // on mud should be accelerated, preserving the pickup marker.
        {
            sim::SimulationEngine race;
            empty_field(race, 6244);
            for (int y = 2; y <= 24; ++y) for (int x = 12; x <= 17; ++x)
                race.grid_mut().set_terrain_class(x, y, sim::movement::kTerrainMud);
            const auto runner = race.spawn_unit(0, sim::AntType::Worker, {10, 12});
            race.grid_mut().place_powerup(19, 12, 2);
            const MapInfo terrain(race);
            StandardBot hard(plan_for(Level::Hard));
            hard.start(BotContext{0, Profile{}, 1, &terrain});
            Orders start;
            hard.think(BotView::build(race, 0, &terrain), start);
            ASSERT_EQ(start.chains(), 0u);
            ASSERT_TRUE(ordered(start, runner, CommandType::GroupMove, {19, 12}));
            for (const auto& in : start.intents()) hard.on_command(in.command, Bot::Fate::Sent, 0);
            race.issue_group_move_order({runner}, {19, 12});
            while (race.current_tick() < 100 && race.get_unit(runner).pos.x < 12) race.tick();
            ASSERT_TRUE(race.get_unit(runner).state == sim::UnitState::Walking);
            Orders walking;
            hard.think(BotView::build(race, 0, &terrain), walking);
            ASSERT_EQ(walking.chains(), 1u);
            ASSERT_TRUE(walking.intents().back().pickup && ordered(walking, runner, CommandType::GroupMove, {19, 12}));
        }
        sim::SimulationEngine sim;
        empty_field(sim, 6243);
        for (int x = 9; x <= 15; ++x) sim.grid_mut().set_terrain_class(x, 6, sim::movement::kTerrainMud);
        const auto combat = sim.spawn_unit(0, sim::AntType::Combat, {14, 6});
        for (int i = 0; i < 4; ++i) sim.spawn_unit(0, sim::AntType::Worker, {23, 16 + i});
        sim.spawn_unit(1, sim::AntType::Fire, {8, 6});
        const MapInfo map(sim);
        Tactics tactics;
        tactics.plan = plan_for(Level::Hard);
        tactics.plan.defenders = 1;
        AntLedger ledger;
        Orders orders;
        Profile profile{};
        const auto v = BotView::build(sim, 0, &map);
        TaskContext c{v, orders, ledger, profile, map, 0};
        const auto& a = v.mine().front();
        orders.attack({combat}, {8, 6}, Priority::Urgent);
        ASSERT_FALSE(standard_detail::try_mud_hump_chain(c, a, {9, 6}, tactics, false));
        orders.clear();
        tactics.base_fire_in = true;
        ASSERT_FALSE(standard_detail::try_mud_hump_chain(c, a, {9, 6}, tactics, false));
        tactics.base_fire_in = false;
        FightTask fight(StandardBot::kFight, tactics);
        fight.step(c);
        ASSERT_EQ(orders.chains(), 1u);
        ASSERT_TRUE(ordered(orders, combat, CommandType::GroupMove, {9, 6}));
        ASSERT_FALSE(standard_detail::try_mud_hump_chain(c, a, {9, 6}, tactics));
    } TEST_END();

    TEST_CASE("AI62.43 Adjacent partner finishes a wounded intruder before a healthy decoy") {
        sim::SimulationEngine sim;
        empty_field(sim, 6243);
        const auto lead = sim.spawn_unit(0, sim::AntType::Combat, {10, 6});
        const auto partner = sim.spawn_unit(0, sim::AntType::Combat, {12, 7});
        const auto foe = sim.spawn_unit(1, sim::AntType::Fire, {8, 6});
        const MapInfo map(sim);
        Tactics tactics;
        tactics.plan = plan_for(Level::Hard);
        tactics.plan.defenders = 2;
        FightTask fight(StandardBot::kFight, tactics);
        AntLedger ledger;
        Profile profile{};
        const auto look = [&]() {
            Orders orders;
            const auto v = BotView::build(sim, 0, &map);
            TaskContext c{v, orders, ledger, profile, map, 0};
            fight.step(c);
            return orders;
        };
        const auto first = look();
        ASSERT_TRUE(ordered(first, lead, CommandType::GroupAttack, {8, 6}));
        for (const auto& in : first.intents()) fight.on_command(in.command, Bot::Fate::Sent, 0);
        tick_all(sim, 8);
        ASSERT_TRUE(sim.reset_unit_for_scenario(partner, sim::AntType::Combat, {9, 7}));
        sim.get_unit(lead).state = sim::UnitState::Walking;
        sim.get_unit(foe).hp = 2;
        sim.spawn_unit(1, sim::AntType::Fire, {8, 5});
        sim.mark_world_state_dirty();
        const auto finish = look();
        ASSERT_TRUE(ordered(finish, partner, CommandType::GroupAttack, {8, 6}));
        sim.issue_group_attack_order({partner}, {8, 6});
        tick_all(sim, 60);
        ASSERT_FALSE(alive(sim, foe));
    } TEST_END();

    TEST_CASE("AI62.44 TREASURE recalls the keeper and guard on a closing raid at eighteen tiles") {
        sim::SimulationEngine sim;
        sim.init(level_of("TREASURE"), 6244, 3);
        for (uint8_t team = 0; team < 2; ++team)
            for (auto id : ants_of(sim, team)) sim.remove_unit_silent(id);
        const MapInfo map(sim);
        const auto raid = map.hill(1).raid;
        const auto fire = sim.spawn_unit(1, sim::AntType::Fire, {raid.x + 8, raid.y - 2});
        const auto guard = sim.spawn_unit(1, sim::AntType::Combat, {raid.x + 9, raid.y - 2});
        std::vector<uint32_t> squad;
        for (int i = 0; i < 3; ++i)
            squad.push_back(sim.spawn_unit(0, i ? sim::AntType::Thief : sim::AntType::Fire, {raid.x + i, raid.y - 19}));
        StandardBot bot(plan_for(Level::Hard));
        bot.start(BotContext{1, Profile{}, 1, &map});
        Orders first;
        bot.think(BotView::build(sim, 1, &map), first);
        ASSERT_FALSE(bot.tactics().incoming_raid_squad);
        tick_all(sim, 8);
        for (int i = 0; i < 3; ++i)
            ASSERT_TRUE(sim.reset_unit_for_scenario(squad[static_cast<size_t>(i)], i ? sim::AntType::Thief : sim::AntType::Fire,
                                                    {raid.x + i, raid.y - 18}));
        Orders recall;
        bot.think(BotView::build(sim, 1, &map), recall);
        ASSERT_TRUE(bot.tactics().incoming_raid_squad && bot.tactics().wall_demand);
        ASSERT_EQ(bot.tactics().hole_anchor, guard);
        ASSERT_EQ(bot.ledger().owner(guard), StandardBot::kHomePost);
        ASSERT_TRUE(ordered(recall, guard, CommandType::GroupMove, map.hill(1).queue));
        ASSERT_TRUE(bot.ledger().owner(fire) == StandardBot::kWalls || bot.ledger().owner(fire) == StandardBot::kHomePost);
    } TEST_END();

    TEST_CASE("AI62.45 TREASURE duel Bombers plant home mines before neutral soda and avoid exposed retries") {
        for (uint8_t seat = 0; seat < 2; ++seat) {
            const auto match = play_human_match("TREASURE", 1, seat == 1, 0, true);
            ASSERT_TRUE(match.error.empty());
            ASSERT_TRUE(match.seats[seat].bombs_planted >= 2u);
            sim::SimulationEngine sim;
            sim.init(level_of("TREASURE"), 1, 3);
            const MapInfo map(sim);
            const auto& home = map.hill(seat);
            uint64_t step = 0;
            std::set<std::pair<int32_t, int32_t>> sites;
            for (const auto& item : match.log) {
                while (step < item.step) {
                    sim.tick();
                    ++step;
                    sim.clear_news_events();
                    sim.clear_audio_events();
                }
                const auto& cmd = item.command;
                if (cmd.issuer == seat && cmd.type == CommandType::GroupSpecial && !cmd.ants.empty() &&
                    alive(sim, cmd.ants.front()) && sim.get_unit(cmd.ants.front()).type == sim::AntType::Bomber) {
                    const TileCoord tile{cmd.tile_x, cmd.tile_y};
                    if (!sim.grid().has_bomb_at(tile)) {
                        ASSERT_TRUE(tile.chebyshev_dist(tc(15, 13)) > 3);
                        if (sites.size() < 2u) {
                            ASSERT_TRUE(tile.chebyshev_dist(home.raid) <= 8 || tile.chebyshev_dist(home.origin) <= 9);
                            sites.emplace(tile.x, tile.y);
                        }
                    }
                }
                sim.apply_command(cmd);
            }
            ASSERT_EQ(sites.size(), 2u);
        }

        // Start with a legal pile job, then expose it. Even after the
        // attackers leave and the Bomber can work, the whole pile stays cool.
        sim::SimulationEngine field;
        empty_field(field, 6245);
        const auto bomber = field.spawn_unit(0, sim::AntType::Bomber, {10, 10});
        add_pile(field, 31, 10, 100, 25);
        field.spawn_unit(1, sim::AntType::Worker, {40, 10});
        const MapInfo terrain(field);
        Tactics tactics;
        tactics.plan = plan_for(Level::Hard);
        tactics.plan.mine_percent = 300;
        tactics.plan.mine_home = tactics.plan.mine_gate = tactics.plan.behind_mine_gate = 0;
        tactics.plan.mine_per_pile = 40;
        tactics.plan.mine_apart = tactics.plan.mine_min_units = 1;
        tactics.plan.war_free_only = false;
        MineTask mine(StandardBot::kMines, tactics);
        AntLedger ledger;
        Profile profile{};
        const auto look = [&]() {
            Orders orders;
            const auto view = BotView::build(field, 0, &terrain);
            TaskContext c{view, orders, ledger, profile, terrain, 0};
            mine.step(c);
            return orders;
        };
        ASSERT_FALSE(look().intents().empty());
        const auto enemy = field.spawn_unit(1, sim::AntType::Worker, {31, 13});
        const auto mate = field.spawn_unit(1, sim::AntType::Worker, {32, 13});
        ASSERT_TRUE(ordered(look(), bomber, CommandType::GroupMove, terrain.hill(0).queue));
        field.remove_unit_silent(enemy);
        field.remove_unit_silent(mate);
        tick_all(field, 700);
        ASSERT_TRUE(look().intents().empty());
        tick_all(field, 1100);
        ASSERT_FALSE(look().intents().empty());
    } TEST_END();

    TEST_CASE("AI62.46 Walking delivery preserves timed mud clicks and recovery respects the fourth egg reserve") {
        sim::SimulationEngine sim;
        empty_field(sim, 6246);
        for (int y = 8; y <= 20; ++y) for (int x = 8; x <= 20; ++x)
            sim.grid_mut().set_terrain_class(x, y, sim::movement::kTerrainMud);
        const auto worker = sim.spawn_unit(0, sim::AntType::Worker, {16, 16});
        sim.get_unit(worker).pick_up_food(1, 25);
        sim.spawn_unit(0, sim::AntType::Worker, {10, 13});
        sim.spawn_unit(0, sim::AntType::Worker, {11, 13});
        sim.spawn_unit(1, sim::AntType::Worker, {41, 41});
        sim.set_player_eggs(0, 6);
        const MapInfo map(sim);
        Tactics tactics;
        tactics.plan = plan_for(Level::Hard);
        HatchTask hatch(StandardBot::kHatch, tactics);
        AntLedger ledger;
        Profile profile{};
        const auto try_hatch = [&](int score, uint32_t wait) {
            tick_all(sim, wait);
            sim.set_player_score(0, score);
            sim.mark_world_state_dirty();
            Orders orders;
            const auto v = BotView::build(sim, 0, &map);
            TaskContext c{v, orders, ledger, profile, map, 0};
            hatch.step(c);
            return hatch.hatches_ordered();
        };
        sim.get_unit(worker).state = sim::UnitState::Walking;
        sim.mark_world_state_dirty();
        tactics.mud_hump_until[worker] = 40;
        const auto view = BotView::build(sim, 0, &map);
        ASSERT_TRUE(standard_detail::active_mud_walk(view, *standard_detail::find_ant(view.mine(), worker), tactics));
        Orders orders;
        TaskContext c{view, orders, ledger, profile, map, 0};
        CarrierAidTask aid(StandardBot::kAid, tactics);
        aid.step(c);
        GateTask gate(StandardBot::kGate);
        gate.step(c);
        ASSERT_TRUE(ordered(orders, worker, CommandType::GroupMove, map.hill(0).entrance));
        standard_detail::preserve_mud_walks(c, tactics);
        ASSERT_FALSE(ordered(orders, worker, CommandType::GroupMove, map.hill(0).entrance));
        tactics.base_fire_in = true;
        orders.move({worker}, map.hill(0).entrance, Priority::Urgent);
        standard_detail::preserve_mud_walks(c, tactics);
        ASSERT_TRUE(ordered(orders, worker, CommandType::GroupMove, map.hill(0).entrance));
        tactics.base_fire_in = false;
        ASSERT_EQ(try_hatch(399, 0), 0u);
        ASSERT_EQ(try_hatch(1000, 0), 1u);
        ASSERT_EQ(try_hatch(800, 499), 1u);
        ASSERT_EQ(try_hatch(800, 1), 2u);
        ASSERT_EQ(try_hatch(600, 500), 3u);
        ASSERT_EQ(try_hatch(800, 699), 3u);
        ASSERT_EQ(try_hatch(599, 1), 3u);
        ASSERT_EQ(try_hatch(600, 1), 4u);
        ASSERT_EQ(try_hatch(1000, 1000), 4u);
    } TEST_END();
}
