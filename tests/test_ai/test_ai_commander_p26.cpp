// Phase 26 (#724): Tier-1 Hard CommanderBot survival, recovery, smart clicks, chase leash,
// anti-rush peel, 4-tile shoreline safety, ISLANDS survival, and 2v2 colony hygiene.
#include <algorithm>
#include <array>
#include <cstdio>
#include <set>
#include <string>
#include <vector>

#include "ai_test.hpp"
#include "ants_ai/arena.hpp"
#include "b41_helpers.hpp"
#include "bench_aggressor.hpp"
#include "ants_ai/commander_bot.hpp"
#include "ants_ai/island_swarm.hpp"
#include "ants_ai/tactics.hpp"

using namespace ai_test;
using namespace ants;
using namespace ants::ai;
using namespace b41;

namespace {

std::unique_ptr<CommanderBot> p26_commander(std::initializer_list<std::pair<const char*, int64_t>> knobs) {
    auto p = CommanderParams::for_level(Level::Hard);
    std::string err;
    for (const auto& k : knobs) {
        if (!set_commander_param(p, k.first, k.second, err)) std::fprintf(stderr, "bad knob %s\n", err.c_str());
    }
    return std::make_unique<CommanderBot>(Level::Hard, CommanderStyle::Balanced, p);
}

std::unique_ptr<CommanderBot> p25_parity_commander() {
    return p26_commander({
        {"cage_breach", 0}, {"smart_clicks", 0}, {"chase_leash", 0},
        {"peel_defense", 0}, {"shore_safety", 0}, {"island_survival", 0}, {"colony_hygiene", 0},
    });
}

void cage_home_starts(sim::SimulationEngine& sim, uint8_t seat) {
    const MapInfo map(sim);
    const auto& home = map.hill(seat);
    for (const TileCoord s : home.starts) {
        if (sim.grid().in_bounds(s)) sim.set_fire_at(s, 6000u);
    }
}

bool has_ant(const Command& c, uint32_t id) {
    return std::find(c.ants.begin(), c.ants.end(), id) != c.ants.end();
}

}  // namespace

void run_commander_p26_tests() {
    TEST_CASE("Commander P26.1 Phase 26 knobs have defaults, are bounded 0..1, and off keeps Phase 25 parity") {
        const auto p = CommanderParams::for_level(Level::Hard);
        ASSERT_TRUE(p.cage_breach == 1 && p.smart_clicks == 1 && p.chase_leash == 1 && p.peel_defense == 1);
        ASSERT_TRUE(p.shore_safety == 1 && p.island_survival == 1 && p.colony_hygiene == 1);
        size_t count = 0;
        const CommanderKnob* knobs = commander_knobs(count);
        std::set<std::string> names;
        for (size_t i = 0; i < count; ++i) names.insert(knobs[i].name);
        ASSERT_TRUE(names.size() == count);
        for (const char* k : {"cage_breach", "smart_clicks", "chase_leash", "peel_defense",
                              "shore_safety", "island_survival", "colony_hygiene"}) {
            ASSERT_TRUE(names.count(k) == 1);
            auto q = p;
            std::string err;
            ASSERT_TRUE(set_commander_param(q, k, 0, err));
            ASSERT_TRUE(set_commander_param(q, k, 1, err));
            ASSERT_TRUE(!set_commander_param(q, k, 2, err));
            ASSERT_TRUE(!set_commander_param(q, k, -1, err));
        }
        sim::SimulationEngine sim;
        empty_field(sim);
        add_pile(sim, 16, 12, 100, 10);
        sim.spawn_unit(0, sim::AntType::Worker, {10, 10});
        sim.spawn_unit(1, sim::AntType::Worker, {46, 30});
        Rig rig(sim, 0, Level::Hard, p25_parity_commander(), 1, 1);
        rig.run(200);
        const auto& st = rig.as<CommanderBot>().stats();
        ASSERT_TRUE(st.cage_breaches == 0 && st.bomb_detour_emits == 0 && st.chase_leashes == 0);
        ASSERT_TRUE(st.rush_peels == 0 && st.drown_dodges == 0 && st.island_hatches == 0);
    } TEST_END();

    TEST_CASE("Commander P26.2 Dynamic fire-cage breach with a living Fire Ant extinguishes wall and restores banking") {
        for (int scene = 0; scene < 2; ++scene) {
            sim::SimulationEngine sim;
            empty_field(sim);
            add_pile(sim, 16, 10, 120, 25);
            sim.spawn_unit(0, sim::AntType::Fire, {10, 10});
            sim.spawn_unit(0, sim::AntType::Worker, {12, 10});
            sim.spawn_unit(1, sim::AntType::Worker, {50, 40});
            Rig rig(sim, 0, Level::Hard, p26_commander({{"cage_breach", scene == 0 ? 1 : 0},
                                                        {"bomber_meta", 0}, {"torch_lock", 0}}), 1, 1);
            // Open for 10 ticks so the map is known open, then seal every tile around home.starts with fire.
            rig.run(10);
            cage_home_starts(sim, 0);
            rig.run(500);
            const auto& st = rig.as<CommanderBot>().stats();
            if (scene == 0) {
                ASSERT_TRUE(st.cage_breaches > 0);
                ASSERT_TRUE(sim.get_player_score(0) > 0);
            } else {
                ASSERT_TRUE(st.cage_breaches == 0);
            }
        }
    } TEST_END();

    TEST_CASE("Commander P26.3 Fire-cage with dead Fire Ant breaks Worker-only lock for a Fire hat and allows hatching") {
        sim::SimulationEngine sim;
        empty_field(sim);
        sim.set_player_score(0, 300);
        add_pile(sim, 22, 12, 100, 25);
        const uint32_t bomber = sim.spawn_unit(0, sim::AntType::Bomber, {11, 11});
        sim.grid_mut().place_powerup(13, 11, 2);  // Fire hat (AntType::Fire == 2)
        sim.spawn_unit(1, sim::AntType::Worker, {50, 40});
        Rig rig(sim, 0, Level::Hard, p26_commander({{"bomber_meta", 0}, {"torch_lock", 0}}), 1, 1);
        // Let MapInfo initialize on the open start, then drop a tight dynamic fire cage around home.starts.
        rig.run(5);
        cage_home_starts(sim, 0);
        bool hatched = false;
        bool turned_fire = false;
        for (int i = 0; i < 600; ++i) {
            rig.tick();
            if (const auto* u = snapshot_of(sim, bomber)) {
                if (u->type == sim::AntType::Fire) turned_fire = true;
            }
            for (const auto& p : rig.proposed) {
                if (p.second.type == CommandType::Hatch) hatched = true;
            }
        }
        ASSERT_TRUE(turned_fire);
        ASSERT_TRUE(rig.as<CommanderBot>().stats().cage_breaches > 0);
        ASSERT_TRUE(hatched);
    } TEST_END();

    TEST_CASE("Commander P26.4 Cage prevention allows legal GroupAttack onto a fire-wall tile to focus-fire a cager") {
        for (int scene = 0; scene < 2; ++scene) {
            sim::SimulationEngine sim;
            empty_field(sim);
            add_pile(sim, 30, 30, 100, 10);
            const auto c1 = sim.spawn_unit(0, sim::AntType::Combat, {10, 9});
            const auto c2 = sim.spawn_unit(0, sim::AntType::Combat, {11, 9});
            // Enemy Fire Ant standing directly on a fresh fire wall beside our home entrance (6,6), with a second wall beside it.
            sim.set_fire_at({10, 6}, 3550u);
            sim.set_fire_at({10, 7}, 3550u);
            const auto cager = sim.spawn_unit(1, sim::AntType::Fire, {10, 6});
            Rig rig(sim, 0, Level::Hard, p26_commander({{"cage_breach", scene == 0 ? 1 : 0},
                                                        {"smart_clicks", scene == 0 ? 1 : 0},
                                                        {"bomber_meta", 0}, {"torch_lock", 0}}), 1, 1);
            rig.run(120);
            bool attacked_fire_tile = false;
            for (const auto& p : rig.proposed) {
                if (p.second.type == CommandType::GroupAttack &&
                    p.second.tile_x == 10 && p.second.tile_y == 6 &&
                    (has_ant(p.second, c1) || has_ant(p.second, c2))) {
                    attacked_fire_tile = true;
                }
            }
            // Also verify that if the cager steps 1 tile off the fire wall, our surrounding Combat Ants immediately strike it.
            if (scene == 0) {
                ASSERT_TRUE(attacked_fire_tile);
                sim.apply_command(command_of(CommandType::GroupMove, 1, {cager}, 11, 6));
                rig.run(100);
                const auto* foe = snapshot_of(sim, cager);
                ASSERT_TRUE(!foe || foe->hp < 10);
            } else {
                ASSERT_TRUE(!attacked_fire_tile);
            }
        }
    } TEST_END();

    TEST_CASE("Commander P26.5 Bomb-screen detour substitutes a safe waypoint instead of dropping bomb_route") {
        for (int scene = 0; scene < 2; ++scene) {
            sim::SimulationEngine sim;
            empty_field(sim);
            add_pile(sim, 26, 20, 120, 25);
            sim.spawn_unit(0, sim::AntType::Worker, {12, 20});
            sim.spawn_unit(1, sim::AntType::Worker, {50, 45});
            // Short enemy bomb screen across the straight line between (12,20) and (26,20) with clear flanks.
            for (int y = 18; y <= 22; ++y) sim.grid_mut().place_bomb(19u, static_cast<uint32_t>(y), 1u);
            Rig rig(sim, 0, Level::Hard, p26_commander({{"smart_clicks", scene == 0 ? 1 : 0},
                                                        {"bomber_meta", 0}, {"torch_lock", 0}}), 1, 1);
            rig.run(240);
            const auto& st = rig.as<CommanderBot>().stats();
            if (scene == 0) {
                ASSERT_TRUE(st.bomb_detour_emits > 0);
            } else {
                ASSERT_TRUE(st.bomb_detour_emits == 0);
            }
        }
    } TEST_END();

    TEST_CASE("Commander P26.6 Chase leash recalls deep enemy-hill chases and stale chases") {
        // Scene 0: Combat Ant chasing an enemy Worker right beside seat 1's hill (50,4) while outnumbered recalls.
        // Scene 1: Worker chasing an enemy beyond its 8-tile anchor leash recalls.
        for (int scene = 0; scene < 2; ++scene) {
            sim::SimulationEngine sim;
            empty_field(sim);
            add_pile(sim, 12, 18, 100, 10);
            if (scene == 0) {
                sim.spawn_unit(0, sim::AntType::Combat, {42, 7});
                const auto bait = sim.spawn_unit(1, sim::AntType::Worker, {45, 7});
                sim.spawn_unit(1, sim::AntType::Combat, {49, 7});
                sim.spawn_unit(1, sim::AntType::Combat, {49, 8});
                Rig rig(sim, 0, Level::Hard, p26_commander({{"chase_leash", 1}, {"bomber_meta", 0}, {"torch_lock", 0}}), 1, 1);
                // Let seat 0 start pursuing bait, then pull bait beside seat 1's hill (50,4) where 2 enemy Combat Ants wait.
                rig.run(10);
                sim.apply_command(command_of(CommandType::GroupMove, 1, {bait}, 48, 6));
                rig.run(120);
                ASSERT_TRUE(rig.as<CommanderBot>().stats().chase_leashes > 0);
            } else {
                // Combat Ant chases a faster enemy Thief kiting far east past its 14-tile leash without taking hits.
                sim.spawn_unit(0, sim::AntType::Combat, {18, 20});
                const auto kite = sim.spawn_unit(1, sim::AntType::Thief, {21, 20});
                Rig rig(sim, 0, Level::Hard, p26_commander({{"chase_leash", 1}, {"bomber_meta", 0}, {"torch_lock", 0}}), 1, 1);
                rig.run(4);
                for (int step = 0; step < 26; ++step) {
                    if (sim.get_unit(kite).hp > 0 && sim.get_unit(kite).pos.x < 46) {
                        sim.apply_command(command_of(CommandType::GroupMove, 1, {kite}, 46, 20));
                    }
                    rig.run(10);
                }
                ASSERT_TRUE(rig.as<CommanderBot>().stats().chase_leashes > 0);
            }
        }
    } TEST_END();

    TEST_CASE("Commander P26.7 Six-Worker rush peel consolidates defenders and lets close carriers bank first") {
        sim::SimulationEngine sim;
        empty_field(sim);
        add_pile(sim, 16, 16, 200, 10);
        const auto close_carrier = sim.spawn_unit(0, sim::AntType::Worker, {8, 6});
        sim.get_unit(close_carrier).pick_up_food(1, 25);
        const auto far_carrier = sim.spawn_unit(0, sim::AntType::Worker, {15, 11});
        sim.get_unit(far_carrier).pick_up_food(1, 25);
        for (int x : {9, 10, 11, 12, 13, 14}) sim.spawn_unit(0, sim::AntType::Worker, {x, 10});
        for (int i = 0; i < 6; ++i) {
            const auto r = sim.spawn_unit(1, sim::AntType::Worker, {12 + (i % 3), 7 + (i / 3)});
            sim.apply_command(command_of(CommandType::GroupMove, 1, {r}, 8, 7));
        }
        Rig rig(sim, 0, Level::Hard, p26_commander({{"peel_defense", 1}, {"bomber_meta", 0}, {"torch_lock", 0}}), 1, 1);
        rig.run(160);
        ASSERT_TRUE(rig.as<CommanderBot>().stats().rush_peels > 0);
        // The close carrier (<=4 tiles from entrance) was not pulled into a GroupAttack before banking.
        ASSERT_TRUE(sim.get_player_score(0) >= 25);
        bool far_fought = false;
        for (const auto& p : rig.proposed) {
            if (p.second.type == CommandType::GroupAttack && has_ant(p.second, far_carrier)) far_fought = true;
        }
        ASSERT_TRUE(far_fought);
    } TEST_END();

    TEST_CASE("Commander P26.8 Symmetric retaliate() uses 2-tile odds, retreats to home.entrance, and heals wounded carriers") {
        // Part A: outnumbered Worker hit in open field retreats straight to home.entrance (6,6) and locks retreat for 40 ticks.
        {
            sim::SimulationEngine sim;
            empty_field(sim);
            add_pile(sim, 35, 20, 40, 5);
            const auto w = sim.spawn_unit(0, sim::AntType::Worker, {20, 20});
            const MapInfo map(sim);
            CommanderBot bot(Level::Hard);
            bot.start(BotContext{0, profile_for(Level::Hard), 5, &map});
            Orders o0;
            bot.think(BotView::build(sim, 0, &map), o0);
            for (const auto& in : o0.intents()) bot.on_command(in.command, Bot::Fate::Sent, 0);
            sim.tick();
            sim.spawn_unit(1, sim::AntType::Combat, {19, 20});
            sim.spawn_unit(1, sim::AntType::Combat, {18, 20});
            sim.set_unit_hp_for_scenario(w, 6);
            Orders o1;
            bot.think(BotView::build(sim, 0, &map), o1);
            ASSERT_TRUE(!o1.intents().empty());
            const auto& c = o1.intents().front().command;
            const TileCoord ent = map.hill(0).entrance;
            ASSERT_TRUE(c.type == CommandType::GroupMove && c.tile_x == ent.x && c.tile_y == ent.y);
        }
        // Part B: wounded carrying Worker (hp=2) moves straight to home.entrance in step_heal().
        {
            sim::SimulationEngine sim;
            empty_field(sim);
            add_pile(sim, 35, 20, 40, 5);
            const auto wc = sim.spawn_unit(0, sim::AntType::Worker, {20, 20});
            sim.get_unit(wc).pick_up_food(1, 25);
            sim.set_unit_hp_for_scenario(wc, 2);
            Rig rig(sim, 0, Level::Hard, p26_commander({{"peel_defense", 1}}), 1, 1);
            rig.run(20);
            const TileCoord ent = rig.map().hill(0).entrance;
            const bool healed_home = std::any_of(rig.proposed.begin(), rig.proposed.end(), [&](const auto& p) {
                return p.second.type == CommandType::GroupMove && has_ant(p.second, wc) &&
                       p.second.tile_x == ent.x && p.second.tile_y == ent.y;
            });
            ASSERT_TRUE(healed_home);
        }
    } TEST_END();

    TEST_CASE("Commander P26.9 m.recovering fixes: unreachable home clears recovery and winning 1v1 overrides recovery") {
        // Part A: 6-HP Combat Ant chased by a lone adjacent 6-HP Bomber (power 12 > 6) overrides recovery and fights.
        {
            sim::SimulationEngine sim;
            empty_field(sim);
            add_pile(sim, 35, 35, 40, 5);
            const auto combat = sim.spawn_unit(0, sim::AntType::Combat, {20, 20});
            const auto bomber = sim.spawn_unit(1, sim::AntType::Bomber, {21, 20});
            sim.set_unit_hp_for_scenario(combat, 6);
            sim.set_unit_hp_for_scenario(bomber, 6);
            Rig rig(sim, 0, Level::Hard, p26_commander({{"peel_defense", 1}, {"bomber_meta", 0}, {"torch_lock", 0}}), 1, 1);
            rig.run(40);
            const bool fought = std::any_of(rig.proposed.begin(), rig.proposed.end(), [&](const auto& p) {
                return p.second.type == CommandType::GroupAttack && has_ant(p.second, combat);
            });
            ASSERT_TRUE(fought);
        }
        // Part B: 5-HP Combat Ant cut off from home by fire walls does not freeze in m.recovering and still fights an adjacent foe.
        {
            sim::SimulationEngine sim;
            empty_field(sim);
            add_pile(sim, 35, 35, 40, 5);
            cage_home_starts(sim, 0);
            const auto combat = sim.spawn_unit(0, sim::AntType::Combat, {20, 20});
            const auto foe = sim.spawn_unit(1, sim::AntType::Worker, {21, 20});
            sim.set_unit_hp_for_scenario(combat, 5);
            sim.set_unit_hp_for_scenario(foe, 6);
            Rig rig(sim, 0, Level::Hard, p26_commander({{"peel_defense", 1}, {"cage_breach", 1},
                                                        {"bomber_meta", 0}, {"torch_lock", 0}}), 1, 1);
            rig.run(40);
            const bool fought = std::any_of(rig.proposed.begin(), rig.proposed.end(), [&](const auto& p) {
                return p.second.type == CommandType::GroupAttack && has_ant(p.second, combat);
            });
            ASSERT_TRUE(fought);
        }
    } TEST_END();

    TEST_CASE("Commander P26.10 Four-tile self-drowning safety keeps non-Swimmers off shoreline knockback lines") {
        for (int scene = 0; scene < 2; ++scene) {
            sim::SimulationEngine sim;
            empty_field(sim);
            for (int y = 12; y <= 28; ++y) sim.set_terrain(12, y, sim::TERRAIN_WATER);
            add_pile(sim, 30, 30, 80, 10);
            // Worker 3 tiles east of water (x=15,y=20) with an enemy Combat Ant 2 tiles east (x=17,y=20):
            // a single 4-tile Combat punch westward knocks the Worker straight into x=12 water.
            sim.spawn_unit(0, sim::AntType::Worker, {15, 20});
            sim.spawn_unit(1, sim::AntType::Combat, {17, 20});
            Rig rig(sim, 0, Level::Hard, p26_commander({{"shore_safety", scene == 0 ? 1 : 0},
                                                        {"bomber_meta", 0}, {"torch_lock", 0}}), 1, 1);
            rig.run(40);
            if (scene == 0) {
                ASSERT_TRUE(rig.as<CommanderBot>().stats().drown_dodges > 0);
            } else {
                ASSERT_TRUE(rig.as<CommanderBot>().stats().drown_dodges == 0);
            }
        }
    } TEST_END();

    TEST_CASE("Commander P26.11 ISLANDS survival: zero ghost bridges, hatches on connected maps, and SwarmTask caps staging") {
        // Part A: SwarmTask max_stage_ticks caps staging at 400 ticks when enabled and waits indefinitely when 0.
        for (int cap : {0, 400}) {
            sim::SimulationEngine sim;
            start_match(sim, "ISLANDS", 1, 0x03);
            const MapInfo map(sim);
            Tactics tactics;
            tactics.plan = plan_for(Level::Hard);
            const auto& home = map.hill(0);
            const uint32_t w = sim.spawn_unit(0, sim::AntType::Worker, home.starts.front());
            AntLedger ledger;
            SwarmTask::Params sp;
            sp.max_stage_ticks = static_cast<uint32_t>(cap);
            SwarmTask task(77, tactics, sp);
            const auto profile = profile_for(Level::Hard);
            bool ever_claimed = false;
            bool released_after_cap = false;
            for (int t = 0; t < 460; ++t) {
                sim.tick();
                const auto view = BotView::build(sim, 0, &map);
                Orders ord;
                TaskContext ctx{view, ord, ledger, profile, map, 0};
                task.step(ctx);
                if (ledger.owner(w) == task.id()) ever_claimed = true;
                else if (ever_claimed && t >= 400) released_after_cap = true;
            }
            if (ever_claimed) {
                ASSERT_TRUE(released_after_cap == (cap > 0));
            }
        }
        // Part B: On ISLANDS with 0 non-Swimmers (all Swimmers) and 300 score, Commander builds zero ghost bridges and hatches.
        {
            sim::SimulationEngine sim;
            start_match(sim, "ISLANDS", 1, 0x03);
            // Convert all seat 0 ants to Swimmers (leave 2 Swimmers so colony is short-handed and wants to hatch).
            std::vector<uint32_t> mine;
            for (const auto& a : sim.get_world_state().ants) {
                if (a.player_id == 0) mine.push_back(a.id);
            }
            for (size_t i = 0; i < mine.size(); ++i) {
                if (i < 2) {
                    const TileCoord pos = sim.get_unit(mine[i]).pos;
                    sim.reset_unit_for_scenario(mine[i], sim::AntType::Swimmer, pos);
                } else {
                    sim.get_unit(mine[i]).hp = 0;
                }
            }
            sim.set_player_score(0, 300);
            Rig rig(sim, 0, Level::Hard, p26_commander({{"island_survival", 1}}), 1, 1);
            rig.run(300);
            bool ghost_bridge = false;
            bool hatched = false;
            for (const auto& p : rig.proposed) {
                if (p.second.type == CommandType::Hatch) hatched = true;
                if (p.second.type == CommandType::GroupSpecial) {
                    const TileCoord t{p.second.tile_x, p.second.tile_y};
                    if (sim.grid().in_bounds(t) && sim.grid().terrain_class_at(t) == sim::movement::kTerrainWater)
                        ghost_bridge = true;
                }
            }
            ASSERT_TRUE(!ghost_bridge);
            ASSERT_TRUE(hatched);
        }
    } TEST_END();

    TEST_CASE("Commander P26.12 2v2 colony hygiene: individual score, Fire sieger ally_defense, ally home pile yield, and Sole Fire VIP") {
        // Part A: individual_score distinguishes 0-point seat from rich ally while keeping TeamRow::score combined.
        {
            sim::SimulationEngine sim;
            empty_field(sim);
            sim.form_alliance(0, 2);
            sim.form_alliance(1, 3);
            sim.set_player_score(1, 0);
            sim.set_player_score(3, 600);
            const MapInfo map(sim);
            const auto v = BotView::build(sim, 0, &map);
            ASSERT_TRUE(v.rows()[1].score == 600 && v.rows()[3].score == 600);
            ASSERT_TRUE(v.rows()[1].individual_score == 0 && v.rows()[3].individual_score == 600);
        }
        // Part B: ally_defense responds to an enemy Fire Ant sieging the ally's hill.
        for (int scene = 0; scene < 2; ++scene) {
            sim::SimulationEngine sim;
            empty_field(sim);
            sim.form_alliance(0, 2);
            add_pile(sim, 30, 10, 80, 10);
            sim.spawn_unit(1, sim::AntType::Fire, {7, 48});     // Fire Ant beside ally hill (4,50)
            sim.spawn_unit(0, sim::AntType::Combat, {8, 34});   // within team_defend_radius
            sim.spawn_unit(0, sim::AntType::Worker, {6, 10});
            Rig rig(sim, 0, Level::Hard, p26_commander({{"colony_hygiene", scene == 0 ? 1 : 0}}), 1, 1);
            rig.run(40);
            ASSERT_TRUE((rig.as<CommanderBot>().stats().ally_defenses > 0) == (scene == 0));
        }
        // Part C: ally home pile is yielded even before an ally Worker stands on it, while other food exists.
        for (int scene = 0; scene < 2; ++scene) {
            sim::SimulationEngine sim;
            empty_field(sim);
            sim.form_alliance(0, 2);
            add_pile(sim, 8, 42, 80, 60);    // 0: right beside ally hill (4,50), NO ally worker yet
            add_pile(sim, 26, 10, 80, 10);   // 1: nearer to us
            sim.spawn_unit(0, sim::AntType::Worker, {6, 10});
            sim.spawn_unit(0, sim::AntType::Worker, {7, 10});
            sim.spawn_unit(1, sim::AntType::Worker, {50, 10});
            Rig rig(sim, 0, Level::Hard, p26_commander({{"colony_hygiene", scene == 0 ? 1 : 0}}), 1, 1);
            rig.run(40);
            ASSERT_TRUE((rig.as<CommanderBot>().stats().team_yields > 0) == (scene == 0));
        }
        // Part D: Sole living Fire Ant retreats early when deep and unescorted near an enemy Combat Ant.
        {
            sim::SimulationEngine sim;
            empty_field(sim);
            add_pile(sim, 30, 30, 100, 10);
            sim.spawn_unit(0, sim::AntType::Fire, {26, 26});
            sim.spawn_unit(0, sim::AntType::Worker, {6, 10});
            sim.spawn_unit(1, sim::AntType::Combat, {30, 26});
            Rig rig(sim, 0, Level::Hard, p26_commander({{"colony_hygiene", 1}, {"bomber_meta", 0}, {"torch_lock", 0}}), 1, 1);
            rig.run(40);
            ASSERT_TRUE(rig.as<CommanderBot>().stats().fire_retreats > 0);
        }
    } TEST_END();

    TEST_CASE("Commander P26.13 Exploit bench bots (cager, rusher6, shover, bombscreen) register and run cleanly in Arena") {
        for (const char* kind : {"cager", "rusher6", "shover", "bombscreen"}) {
            ASSERT_TRUE(bench::bench_kind_of(kind) == kind);
            ASSERT_TRUE(bench::make_bench_bot(kind, Level::Hard) != nullptr);
            BotSpec plain;
            plain.seat = 1;
            plain.kind = kind;
            plain.level = Level::Hard;
            ASSERT_TRUE(make_bot(plain) == nullptr);

            ArenaSpec spec;
            spec.level = &level_of("TREASURE");
            spec.seed = 1;
            spec.max_ticks = 900;
            BotSpec cmd;
            cmd.seat = 0;
            cmd.kind = "commander";
            cmd.level = Level::Hard;
            spec.bots = {cmd, plain};
            spec.extra_kinds = {"commander", kind};
            spec.factory = [](const BotSpec& b) -> std::unique_ptr<Bot> {
                if (b.kind == "commander") return std::make_unique<CommanderBot>(b.level);
                auto bench_bot = bench::make_bench_bot(b.kind, b.level);
                return bench_bot != nullptr ? std::move(bench_bot) : make_bot(b);
            };
            const ArenaResult r1 = play_match(spec);
            const ArenaResult r2 = play_match(spec);
            ASSERT_TRUE(r1.error.empty());
            ASSERT_TRUE(r1.hash == r2.hash);
            ASSERT_TRUE(r1.seats.size() == 2);
            ASSERT_TRUE(r1.seats[1].orders > 0);
        }
    } TEST_END();

    TEST_CASE("Commander P26.14 Doorstep heal_route bypass breaks 2v2 GateTask door_yield deadlock with distant bombs") {
        sim::SimulationEngine sim;
        empty_field(sim);
        sim.form_alliance(0, 2);
        sim.form_alliance(1, 3);
        const MapInfo map(sim);
        const auto& home = map.hill(0);
        add_pile(sim, 18, 12, 100, 20);
        // Place a distant enemy bomb so !v.bombs().empty() invokes heal_route(), while zero bombs threaten our doorstep.
        sim.grid_mut().place_bomb(45u, 30u, 1u);
        // Fill home.starts with friendly carriers to recreate the exact doorstep congestion that deadlocked heal_route().
        for (size_t i = 0; i < home.starts.size() && i < 4; ++i) {
            const uint32_t c = sim.spawn_unit(0, sim::AntType::Worker, home.starts[i]);
            sim.set_unit_holding_for_scenario(c, 10);
        }
        const TileCoord hurt_pos{home.entrance.x, home.entrance.y - 2};
        const uint32_t hurt = sim.spawn_unit(0, sim::AntType::Worker, hurt_pos);
        sim.get_unit(hurt).hp = 2;
        sim.spawn_unit(1, sim::AntType::Worker, {50, 30});
        Rig rig(sim, 0, Level::Hard, p26_commander({{"bomber_meta", 0}, {"torch_lock", 0}}), 1, 1);
        rig.run(240);
        bool sent_home = false;
        for (const auto& p : rig.proposed) {
            if (p.second.type == CommandType::GroupMove && has_ant(p.second, hurt) &&
                TileCoord{p.second.tile_x, p.second.tile_y} == home.entrance) {
                sent_home = true;
                break;
            }
        }
        ASSERT_TRUE(sent_home);
        ASSERT_TRUE(sim.get_player_score(0) > 0);
    } TEST_END();

    TEST_CASE("Commander P26.15 ISLANDS Phase 26.2: bridge-aware Thief cargo guard and bounded stranded heal") {
        // Part A: step_cargo_guard intercepts a raiding enemy Thief standing on a completed bridge over water.
        {
            sim::SimulationEngine sim;
            start_match(sim, "ISLANDS", 1, 0x03);
            const MapInfo map(sim);
            const auto& home = map.hill(0);
            sim.set_player_score(0, 300);
            // Find a water tile within 5 tiles of home.raid and complete a bridge on it.
            TileCoord bridge_tile{-1, -1};
            for (int32_t dy = -5; dy <= 5 && bridge_tile.x < 0; ++dy) {
                for (int32_t dx = -5; dx <= 5 && bridge_tile.x < 0; ++dx) {
                    const TileCoord t{home.raid.x + dx, home.raid.y + dy};
                    if (sim.grid().in_bounds(t) &&
                        sim.grid().terrain_class_at(t) == sim::movement::kTerrainWater &&
                        t.chebyshev_dist(home.raid) <= 5) {
                        bridge_tile = t;
                    }
                }
            }
            ASSERT_TRUE(bridge_tile.x >= 0);
            sim.set_bridge_at(bridge_tile, 4, 2000u);
            // Replace seat 0's ants with 2 Swimmers near the bridge and spawn an enemy Thief on the bridge.
            std::vector<uint32_t> old_ants;
            for (const auto& a : sim.get_world_state().ants) {
                if (a.player_id == 0) old_ants.push_back(a.id);
            }
            for (const uint32_t id : old_ants) sim.get_unit(id).hp = 0;
            sim.spawn_unit(0, sim::AntType::Swimmer, {home.entrance.x, home.entrance.y - 1});
            sim.spawn_unit(0, sim::AntType::Swimmer, {home.entrance.x + 1, home.entrance.y - 1});
            sim.spawn_unit(1, sim::AntType::Thief, bridge_tile);
            Rig rig(sim, 0, Level::Hard, p26_commander({{"island_survival", 1}}), 1, 1);
            rig.run(120);
            bool attacked_bridge_thief = false;
            for (const auto& p : rig.proposed) {
                if (p.second.type == CommandType::GroupAttack &&
                    TileCoord{p.second.tile_x, p.second.tile_y} == bridge_tile) {
                    attacked_bridge_thief = true;
                    break;
                }
            }
            ASSERT_TRUE(attacked_bridge_thief);
        }
        // Part B: On ISLANDS, a wounded non-Swimmer stranded on a remote island does NOT spam step_heal clicks.
        {
            sim::SimulationEngine sim;
            start_match(sim, "ISLANDS", 1, 0x03);
            const MapInfo map(sim);
            const auto& home = map.hill(0);
            const int32_t hill_comp = map.hill_component(0);
            TileCoord far_land{-1, -1};
            for (int32_t y = 2; y < map.height() - 2 && far_land.x < 0; ++y) {
                for (int32_t x = 2; x < map.width() - 2 && far_land.x < 0; ++x) {
                    const TileCoord t{x, y};
                    const int32_t c = map.ant_component(0, t);
                    if (c >= 0 && c != hill_comp && !sim.grid().is_solid_object(t) &&
                        sim.grid().get_cell(t).is_empty_overlay()) {
                        far_land = t;
                    }
                }
            }
            ASSERT_TRUE(far_land.x >= 0);
            const uint32_t stranded = sim.spawn_unit(0, sim::AntType::Worker, far_land);
            sim.get_unit(stranded).hp = 2;
            Rig rig(sim, 0, Level::Hard, p26_commander({{"island_survival", 1}}), 1, 1);
            rig.run(200);
            int heal_clicks = 0;
            for (const auto& p : rig.proposed) {
                if (p.second.type == CommandType::GroupMove && has_ant(p.second, stranded) &&
                    TileCoord{p.second.tile_x, p.second.tile_y} == home.entrance) {
                    ++heal_clicks;
                }
            }
            ASSERT_TRUE(heal_clicks == 0);
        }
    } TEST_END();
}
