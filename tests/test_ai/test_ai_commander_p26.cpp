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
#include "ants_ai/bot_controller.hpp"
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

    TEST_CASE("Commander P26.16 Live make_bot routes Easy/Medium/Hard to CommanderBot and answers alliance invites") {
        for (const Level lv : {Level::Easy, Level::Medium, Level::Hard}) {
            BotSpec spec;
            spec.seat = 1;
            spec.kind = "standard";
            spec.level = lv;
            const auto bot = make_bot(spec);
            ASSERT_TRUE(bot != nullptr);
            ASSERT_EQ(std::string(bot->kind()), std::string("commander"));
            ASSERT_TRUE(dynamic_cast<const CommanderBot*>(bot.get()) != nullptr);
        }
        // Alliance invite handling: live CommanderBot responds with AllianceAccept or AllianceDeny.
        sim::SimulationEngine sim;
        empty_field(sim);
        sim.spawn_unit(0, sim::AntType::Worker, {10, 10});
        sim.spawn_unit(1, sim::AntType::Worker, {45, 10});
        sim.spawn_unit(2, sim::AntType::Worker, {10, 45});
        sim.propose_alliance(1, 0);
        Rig rig(sim, 0, Level::Hard, make_bot(BotSpec{0, "standard", Level::Hard}), 1, 1);
        rig.run(40);
        bool answered = false;
        for (const auto& p : rig.proposed) {
            if (p.second.type == CommandType::AllianceAccept || p.second.type == CommandType::AllianceDeny) {
                answered = true;
                break;
            }
        }
        ASSERT_TRUE(answered);
    } TEST_END();

    TEST_CASE("Commander P26.17 Late-game fire-cage hatch guard prevents throwing a lead and trapped ants do not bounce CantGo") {
        // Part A: with <2400 ticks left (or while leading tightly with 0 living Fire Ants), fire_caged does NOT hatch!
        {
            sim::SimulationEngine sim;
            sim.init_test_world(60, 60, 7791, 1200 * sim::TICK_MS);  // 60 seconds left (< 2400 ticks)
            sim.grid_mut().set_anthill(0, {4, 4});
            sim.grid_mut().set_anthill(1, {50, 4});
            add_pile(sim, 22, 12, 100, 25);
            sim.set_player_score(0, 500);
            sim.set_player_score(1, 220);
            const uint32_t w = sim.spawn_unit(0, sim::AntType::Worker, {6, 8});
            sim.spawn_unit(1, sim::AntType::Worker, {50, 30});
            Rig rig(sim, 0, Level::Hard, p26_commander({{"bomber_meta", 0}, {"torch_lock", 0}}), 1, 1);
            rig.run(10);
            cage_home_starts(sim, 0);
            rig.run(240);
            bool hatched = false;
            int trapped_moves = 0;
            for (const auto& p : rig.proposed) {
                if (p.second.type == CommandType::Hatch) hatched = true;
                if (p.first > 30 && p.second.type == CommandType::GroupMove && has_ant(p.second, w) &&
                    TileCoord{p.second.tile_x, p.second.tile_y}.chebyshev_dist({6, 6}) > 4) {
                    ++trapped_moves;
                }
            }
            ASSERT_FALSE(hatched);
            ASSERT_EQ(trapped_moves, 0);
        }
        // Part B: mid-game leading by +100 with 0 living Fire Ants and no reachable Fire hat does not throw away lead.
        {
            sim::SimulationEngine sim;
            sim.init_test_world(60, 60, 7792, 4800 * sim::TICK_MS);
            sim.grid_mut().set_anthill(0, {4, 4});
            sim.grid_mut().set_anthill(1, {50, 4});
            add_pile(sim, 22, 12, 100, 25);
            sim.set_player_score(0, 500);
            sim.set_player_score(1, 400);
            sim.spawn_unit(0, sim::AntType::Worker, {6, 8});
            sim.spawn_unit(1, sim::AntType::Worker, {50, 30});
            Rig rig(sim, 0, Level::Hard, p26_commander({{"bomber_meta", 0}, {"torch_lock", 0}}), 1, 1);
            rig.run(10);
            cage_home_starts(sim, 0);
            rig.run(240);
            bool hatched = false;
            for (const auto& p : rig.proposed) {
                if (p.second.type == CommandType::Hatch) hatched = true;
            }
            ASSERT_FALSE(hatched);
        }
    } TEST_END();

    TEST_CASE("Commander P26.18 Permanent fire walls (timer == 0) never trigger relight_due statue freeze") {
        sim::SimulationEngine sim;
        sim.init_test_world(60, 60, 7793, 3000 * sim::TICK_MS);  // last 150s: walls are permanent (timer == 0)
        sim.grid_mut().set_anthill(0, {4, 4});
        sim.grid_mut().set_anthill(1, {50, 4});
        add_pile(sim, 12, 12, 100, 25);
        const uint32_t torch = sim.spawn_unit(0, sim::AntType::Fire, {42, 10});
        sim.spawn_unit(0, sim::AntType::Worker, {8, 10});
        sim.spawn_unit(1, sim::AntType::Worker, {50, 30});
        const MapInfo before(sim);
        const auto& starts = before.hill(1).starts;
        const auto open = MapInfo::walkable_mask(sim.grid(), 1);
        for (int y = 0; y < 60; ++y) {
            for (int x = 0; x < 60; ++x) {
                const TileCoord t{x, y};
                int32_t d = 1 << 20;
                for (const TileCoord s : starts) d = std::min(d, s.chebyshev_dist(t));
                if (d == 1 && open[static_cast<size_t>(y) * 60 + static_cast<size_t>(x)]) {
                    sim.set_fire_at(t, 0u);  // permanent wall!
                }
            }
        }
        Rig rig(sim, 0, Level::Hard, p26_commander({{"bomber_meta", 0}, {"thief_guard", 0}, {"ring_lock", 2}}), 1, 1);
        rig.run(400);
        // Zero torch standbys on permanent walls and Fire Ant actually harvests/moves instead of freezing!
        ASSERT_EQ(rig.as<CommanderBot>().stats().torch_standbys, 0u);
        bool torch_moved_home = false;
        for (const auto& p : rig.proposed) {
            if (p.second.type == CommandType::GroupMove && has_ant(p.second, torch) && p.second.tile_x < 25) {
                torch_moved_home = true;
                break;
            }
        }
        ASSERT_TRUE(torch_moved_home);
    } TEST_END();

    TEST_CASE("Commander P26.19 Team opportunistic mid-game fire-lock fires when holding >=2 team Fire Ants after enemy Fire kill") {
        sim::SimulationEngine sim;
        empty_field(sim);
        sim.form_alliance(0, 2);
        add_pile(sim, 10, 30, 200, 10);
        const uint32_t torch = sim.spawn_unit(0, sim::AntType::Fire, {40, 12});
        sim.spawn_unit(0, sim::AntType::Worker, {6, 10});
        sim.spawn_unit(2, sim::AntType::Fire, {10, 44});  // 2nd team Fire Ant!
        sim.spawn_unit(1, sim::AntType::Worker, {50, 30});
        const uint32_t theirs = sim.spawn_unit(1, sim::AntType::Fire, {30, 40});
        Rig rig(sim, 0, Level::Hard, p26_commander({{"torch_opportunist", 1}, {"bomber_meta", 0}, {"torch_hunt_reach", 0}}), 1, 1);
        const auto& their = rig.map().hill(1);
        rig.run(20);
        sim.kill_unit(theirs);
        bool locked = false;
        for (int i = 0; i < 200 && !locked; ++i) {
            rig.tick();
            for (const auto& p : rig.proposed) {
                if (p.second.type == CommandType::GroupSpecial && has_ant(p.second, torch)) {
                    for (const TileCoord s : their.starts) {
                        if (s.chebyshev_dist({p.second.tile_x, p.second.tile_y}) <= 1) locked = true;
                    }
                }
            }
        }
        ASSERT_TRUE(locked);
        ASSERT_TRUE(rig.as<CommanderBot>().stats().torch_opportunist_plans > 0);
    } TEST_END();

    TEST_CASE("Commander P26.20 Anti-feeding, camped-hat skip, and repairing Fire Ant self-defense") {
        // Part A: A lone Combat Ant does NOT contest a pile beside an enemy hill crowded by 5 enemy Workers.
        {
            sim::SimulationEngine sim;
            empty_field(sim);
            sim.form_alliance(0, 2);
            add_pile(sim, 12, 12, 100, 10);   // safe home pile
            add_pile(sim, 46, 10, 100, 25);   // enemy-hill pile (within 8 tiles of (50,4))
            const uint32_t combat = sim.spawn_unit(0, sim::AntType::Combat, {28, 10});
            sim.spawn_unit(0, sim::AntType::Worker, {10, 10});
            for (int i = 0; i < 5; ++i) sim.spawn_unit(1, sim::AntType::Worker, {45 + i % 3, 9 + i / 3});
            Rig rig(sim, 0, Level::Hard, p26_commander({{"combat_harvest", 2}, {"bomber_meta", 0}, {"torch_lock", 0}}), 1, 1);
            rig.run(120);
            bool dove_enemy_pile = false;
            for (const auto& p : rig.proposed) {
                if (p.second.type == CommandType::GroupMove && has_ant(p.second, combat) &&
                    TileCoord{p.second.tile_x, p.second.tile_y}.chebyshev_dist({46, 10}) <= 3) {
                    dove_enemy_pile = true;
                }
            }
            ASSERT_FALSE(dove_enemy_pile);
        }
        // Part B: A Fire Ant repairing our east wall can still self-defend with an adjacent urgent GroupAttack.
        {
            sim::SimulationEngine sim;
            empty_field(sim);
            sim.set_player_score(0, 400);
            add_pile(sim, 20, 20, 100, 10);
            const MapInfo map(sim);
            const auto ring = east_tiles(map.hill(0));
            sim.set_fire_at(ring[0], 6000u);  // latches maintain_wall & repairing (ring[1..2] open)
            const uint32_t fire = sim.spawn_unit(0, sim::AntType::Fire, {ring[1].x + 1, ring[1].y});
            const uint32_t raider = sim.spawn_unit(1, sim::AntType::Thief, ring[1]);
            (void)raider;
            Rig rig(sim, 0, Level::Hard, p26_commander({{"bomber_meta", 0}, {"torch_lock", 0}, {"thief_guard", 0}}), 1, 1);
            rig.run(80);
            bool fought_back = false;
            for (const auto& p : rig.proposed) {
                if (p.second.type == CommandType::GroupAttack && has_ant(p.second, fire) &&
                    TileCoord{p.second.tile_x, p.second.tile_y} == ring[1]) {
                    fought_back = true;
                    break;
                }
            }
            ASSERT_TRUE(fought_back);
        }
    } TEST_END();

    TEST_CASE("Commander P26.21 Thief guard mobilizes specialists when 0 Combat/Workers are free and ally_ring triggers at 1 theft with 0 ally Fire") {
        // Part A: 0 Combat and 0 Workers, only a Bomber beside our open 300-pt hill when an enemy Thief closes in -> Bomber peels!
        {
            sim::SimulationEngine sim;
            empty_field(sim);
            sim.set_player_score(0, 300);
            add_pile(sim, 30, 30, 200, 10);
            const uint32_t bomber = sim.spawn_unit(0, sim::AntType::Bomber, {11, 7});
            const uint32_t thief = sim.spawn_unit(1, sim::AntType::Thief, {15, 6});
            sim.apply_command(command_of(CommandType::GroupMove, 1, {thief}, 8, 6));
            Rig rig(sim, 0, Level::Hard, p26_commander({{"bomber_meta", 0}, {"torch_lock", 0}}), 1, 1);
            bool bomber_attacked = false;
            for (int i = 0; i < 80 && !bomber_attacked; ++i) {
                rig.tick();
                for (const auto& p : rig.proposed) {
                    if (p.second.type == CommandType::GroupAttack && has_ant(p.second, bomber)) bomber_attacked = true;
                }
            }
            ASSERT_TRUE(bomber_attacked);
            ASSERT_TRUE(rig.as<CommanderBot>().stats().thief_guards > 0);
        }
        // Part B: 1 theft on a 200-pt ally with 0 Fire Ants triggers ally_ring even when ring_thefts == 4.
        {
            sim::SimulationEngine sim;
            empty_field(sim);
            sim.form_alliance(0, 2);
            sim.set_player_score(2, 200);
            add_pile(sim, 14, 16, 200, 10);
            sim.spawn_unit(0, sim::AntType::Fire, {12, 20});
            sim.spawn_unit(0, sim::AntType::Worker, {12, 14});
            sim.spawn_unit(2, sim::AntType::Worker, {14, 44});
            const MapInfo map(sim);
            const auto& ally_hill = map.hill(2);
            sim.spawn_unit(1, sim::AntType::Thief, {ally_hill.raid.x + 1, ally_hill.raid.y});
            Rig rig(sim, 0, Level::Hard, p26_commander({{"ring_keep", 1}, {"ally_ring", 1}, {"ring_thefts", 4},
                                                        {"bomber_meta", 0}, {"torch_lock", 0}, {"thief_guard", 0}}), 1, 1);
            rig.run(10);
            sim.set_player_score(2, 150);  // 1 theft observed!
            rig.run(120);
            ASSERT_TRUE(rig.as<CommanderBot>().stats().ally_ring_plans > 0);
        }
    } TEST_END();

    TEST_CASE("Commander P26.22 Outnumbered 4v6 home rush counter-focus-fires the lowest-HP invader instead of paralyzing") {
        sim::SimulationEngine sim;
        empty_field(sim);
        add_pile(sim, 18, 18, 200, 25);
        // 4 full-HP defending Workers near home entrance (6,6) vs 6 invading Workers (one wounded at 4 HP).
        for (int i = 0; i < 4; ++i) sim.spawn_unit(0, sim::AntType::Worker, {8 + i, 9});
        const uint32_t weak = sim.spawn_unit(1, sim::AntType::Worker, {11, 7});
        sim.get_unit(weak).hp = 4;
        for (int i = 0; i < 5; ++i) sim.spawn_unit(1, sim::AntType::Worker, {12 + i % 3, 6 + i / 3});
        Rig rig(sim, 0, Level::Hard, p26_commander({{"bomber_meta", 0}, {"torch_lock", 0}, {"thief_guard", 0}}), 1, 1);
        rig.run(120);
        bool focused_weak = false;
        for (const auto& p : rig.proposed) {
            if (p.second.type == CommandType::GroupAttack && p.second.ants.size() >= 3u &&
                TileCoord{p.second.tile_x, p.second.tile_y}.chebyshev_dist({11, 7}) <= 1) {
                focused_weak = true;
                break;
            }
        }
        ASSERT_TRUE(focused_weak);
        ASSERT_TRUE(rig.as<CommanderBot>().stats().rush_peels > 0);
    } TEST_END();

    TEST_CASE("Commander P26.23 #395 fixes: Knockback continuation avoids Withdraw, knockback-onto-bomb triggers step-off, and fire-caged rally stays inside") {
        // Part A: An ant with an enemy bomb directly behind it and an adjacent enemy steps off instead of getting knocked onto the mine.
        {
            sim::SimulationEngine sim;
            empty_field(sim);
            add_pile(sim, 40, 40, 100, 10);
            const uint32_t w = sim.spawn_unit(0, sim::AntType::Worker, {20, 20});
            sim.spawn_unit(1, sim::AntType::Worker, {19, 20});
            sim.grid_mut().place_bomb(21u, 20u, 1u);  // enemy bomb 1 tile behind w along knockback vector!
            // Part A: #395 knockback-onto-enemy-bomb awareness triggers step-off for vulnerable ant (<=6 HP).
            sim.get_unit(w).hp = 6;
            Rig rig(sim, 0, Level::Hard, p26_commander({{"bomber_meta", 0}, {"torch_lock", 0}, {"thief_guard", 0}}), 1, 1);
            rig.run(40);
            ASSERT_TRUE(rig.as<CommanderBot>().stats().drown_dodges > 0);
            const auto* u = snapshot_of(sim, w);
            ASSERT_TRUE(u != nullptr && !(u->tile_x == 21 && u->tile_y == 20));
        }
        // Part B: While fire_caged, hill_points() never sets SetRallyPoint outside the fire ring.
        {
            sim::SimulationEngine sim;
            empty_field(sim);
            add_pile(sim, 24, 18, 100, 25);
            sim.spawn_unit(0, sim::AntType::Worker, {6, 8});
            sim.spawn_unit(1, sim::AntType::Worker, {50, 30});
            Rig rig(sim, 0, Level::Hard, p26_commander({{"bomber_meta", 0}, {"torch_lock", 0}}), 1, 1);
            rig.run(10);
            cage_home_starts(sim, 0);
            rig.run(260);
            const TileCoord rally = BotView::build(sim, 0, &rig.map()).hill_orders().rally;
            ASSERT_TRUE(rally.x < 0 || rally.chebyshev_dist(rig.map().hill(0).entrance) <= 2);
        }
    } TEST_END();

    TEST_CASE("Commander P26.24 Phase 26.3 (#779): Live make_bot routes Easy/Medium/Hard to CommanderBot, and 187 brawls enforce human-fair focus_ticks pacing") {
        // Part A: Live registry make_bot("standard") routes Easy, Medium, and Hard to CommanderBot.
        for (const Level lvl : {Level::Easy, Level::Medium, Level::Hard}) {
            BotSpec spec;
            spec.kind = "standard";
            spec.level = lvl;
            const auto bot = make_bot(spec);
            ASSERT_TRUE(bot != nullptr);
            ASSERT_EQ(std::string(bot->kind()), std::string("commander"));
        }
        // Part B: In Kills187 with walking enemies (battle_started=true), every selection switch between distinct
        // ant groups respects params.focus_ticks (no 4-5 separate ant micro-switches per second).
        {
            sim::SimulationEngine sim;
            empty_field(sim);
            sim.set_game_mode(sim::GameMode::Kills187);
            const std::array<TileCoord, 6> ours{{{16, 16}, {17, 16}, {18, 16}, {16, 22}, {17, 22}, {18, 22}}};
            for (const TileCoord t : ours) sim.spawn_unit(0, sim::AntType::Combat, t);
            const std::array<TileCoord, 6> foes{{{24, 16}, {25, 16}, {26, 16}, {24, 22}, {25, 22}, {26, 22}}};
            std::vector<uint32_t> enemy_ids;
            for (const TileCoord t : foes) enemy_ids.push_back(sim.spawn_unit(1, sim::AntType::Combat, t));
            // Order enemy ants to walk so battle_started triggers immediately on tick 1.
            ASSERT_TRUE(sim.apply_command(command_of(CommandType::GroupMove, 1, enemy_ids, 20, 19)).status ==
                        sim::CommandResult::Status::Applied);

            const auto params = CommanderParams::for_level(Level::Hard);
            Rig rig(sim, 0, Level::Hard, std::make_unique<CommanderBot>(Level::Hard), 1, 1);
            rig.run(260);

            std::vector<std::pair<uint64_t, std::vector<uint32_t>>> sent;
            for (const auto& entry : rig.sent) {
                if (entry.second.issuer != 0 || entry.second.ants.empty()) continue;
                sent.emplace_back(entry.first, entry.second.ants);
            }
            ASSERT_TRUE(sent.size() >= 2u);
            // Track parent focus selection the same way CommanderBot does (subsets of the active squad do not shrink
            // focus), and verify every disjoint selection switch waits >= focus_ticks / 2 (400 ms on Hard).
            const uint64_t min_switch = std::max<uint64_t>(1u, params.focus_ticks / 2u);
            std::vector<uint32_t> active_focus = sent[0].second;
            uint64_t last_switch_tick = sent[0].first;
            for (size_t i = 1; i < sent.size(); ++i) {
                size_t overlap = 0;
                for (const uint32_t id : sent[i].second) {
                    if (std::find(active_focus.begin(), active_focus.end(), id) != active_focus.end()) ++overlap;
                }
                const bool same_group = sent[i].second == active_focus ||
                                        overlap == sent[i].second.size() || overlap >= 2u;
                if (!same_group) {
                    ASSERT_TRUE(sent[i].first >= last_switch_tick + min_switch);
                    active_focus = sent[i].second;
                }
                last_switch_tick = sent[i].first;
            }
        }
    } TEST_END();

    TEST_CASE("Commander P26.25 Dual Combat Ant non-oscillation: no 8-tick re-click spam in 1v1 and locked hill-danger retreat") {
        // Part A: 2 Assault Combat Ants chasing an enemy 10 tiles away in 1v1 Score walk smoothly without re-click stutter
        // or target flip-flopping between two nearby foes.
        {
            sim::SimulationEngine sim;
            empty_field(sim);
            add_pile(sim, 36, 36, 120, 10);
            sim.spawn_unit(0, sim::AntType::Worker, {10, 10});
            sim.spawn_unit(0, sim::AntType::Worker, {11, 10});
            const uint32_t c1 = sim.spawn_unit(0, sim::AntType::Combat, {18, 20});
            const uint32_t c2 = sim.spawn_unit(0, sim::AntType::Combat, {19, 20});
            const uint32_t foe = sim.spawn_unit(1, sim::AntType::Fire, {28, 20});
            sim.set_unit_holding_for_scenario(foe, 10);
            sim.spawn_unit(1, sim::AntType::Worker, {29, 23});
            Rig rig(sim, 0, Level::Hard, p26_commander({{"bomber_meta", 0}, {"torch_lock", 0}, {"thief_guard", 0}}), 4, 4);
            rig.run(140);
            int approach_attacks = 0;
            for (const auto& p : rig.sent) {
                if (p.first <= 60 && p.second.type == CommandType::GroupAttack &&
                    (has_ant(p.second, c1) || has_ant(p.second, c2))) {
                    ++approach_attacks;
                }
            }
            ASSERT_TRUE(approach_attacks >= 1 && approach_attacks <= 2);
            const auto* f = snapshot_of(sim, foe);
            ASSERT_TRUE(f == nullptr || f->hp < 10);
        }
        // Part B: 2 full-HP (hp=10) Combat Ants recalled from outnumbered enemy-hill danger stay locked out (no ping-pong).
        {
            sim::SimulationEngine sim;
            empty_field(sim);
            add_pile(sim, 12, 18, 100, 10);
            const uint32_t c1 = sim.spawn_unit(0, sim::AntType::Combat, {44, 7});
            const uint32_t c2 = sim.spawn_unit(0, sim::AntType::Combat, {44, 8});
            const uint32_t bait = sim.spawn_unit(1, sim::AntType::Worker, {46, 7});
            for (int i = 0; i < 4; ++i) sim.spawn_unit(1, sim::AntType::Combat, {49, 6 + i});
            Rig rig(sim, 0, Level::Hard, p26_commander({{"chase_leash", 1}, {"peel_defense", 1},
                                                        {"bomber_meta", 0}, {"torch_lock", 0}, {"thief_guard", 0}}), 1, 1);
            rig.run(10);
            sim.apply_command(command_of(CommandType::GroupMove, 1, {bait}, 48, 7));
            rig.run(110);
            ASSERT_TRUE(rig.as<CommanderBot>().stats().chase_leashes > 0);
            // After a recall move (westward toward home), neither Combat Ant is immediately ordered back into attack within 35 ticks.
            uint64_t first_recall = 0;
            bool ping_pong = false;
            for (const auto& p : rig.sent) {
                if (p.second.type == CommandType::GroupMove &&
                    (has_ant(p.second, c1) || has_ant(p.second, c2)) && p.second.tile_x < 40) {
                    if (!first_recall) first_recall = p.first;
                } else if (first_recall && p.first > first_recall && p.first < first_recall + 35u &&
                           p.second.type == CommandType::GroupAttack &&
                           (has_ant(p.second, c1) || has_ant(p.second, c2))) {
                    ping_pong = true;
                }
            }
            ASSERT_TRUE(first_recall > 0);
            ASSERT_FALSE(ping_pong);
        }
    } TEST_END();

    TEST_CASE("Commander P26.26 Active friendly-ant rescue collapses 2v1 on attackers and 4-HP Combat Ant holds vs lone Fire Ant") {
        // Part A: Friendly Worker struck in midfield -> nearby friendly Combat Ant immediately rescues 2v1.
        {
            sim::SimulationEngine sim;
            empty_field(sim);
            add_pile(sim, 12, 16, 120, 10);
            const uint32_t victim = sim.spawn_unit(0, sim::AntType::Worker, {24, 24});
            const uint32_t helper = sim.spawn_unit(0, sim::AntType::Combat, {16, 24});
            const uint32_t attacker = sim.spawn_unit(1, sim::AntType::Worker, {25, 24});
            Rig rig(sim, 0, Level::Hard, p26_commander({{"peel_defense", 1}, {"bomber_meta", 0},
                                                        {"torch_lock", 0}, {"thief_guard", 0}}), 1, 1);
            rig.run(12);
            sim.set_unit_hp_for_scenario(victim, 8);
            rig.run(60);
            bool rescued = false;
            for (const auto& p : rig.proposed) {
                if (p.second.type == CommandType::GroupAttack && has_ant(p.second, helper) &&
                    TileCoord{p.second.tile_x, p.second.tile_y}.chebyshev_dist({25, 24}) <= 2) {
                    rescued = true;
                    break;
                }
            }
            (void)attacker;
            ASSERT_TRUE(rescued);
            ASSERT_TRUE(rig.as<CommanderBot>().stats().rush_peels > 0);
        }
        // Part B: 4-HP Combat Ant (power 8) adjacent to lone 8-HP Fire Ant (power 8) fights instead of retreating.
        {
            sim::SimulationEngine sim;
            empty_field(sim);
            add_pile(sim, 36, 36, 80, 10);
            const uint32_t combat = sim.spawn_unit(0, sim::AntType::Combat, {22, 22});
            const uint32_t fire = sim.spawn_unit(1, sim::AntType::Fire, {23, 22});
            sim.set_unit_hp_for_scenario(combat, 4);
            sim.set_unit_hp_for_scenario(fire, 8);
            Rig rig(sim, 0, Level::Hard, p26_commander({{"peel_defense", 1}, {"bomber_meta", 0},
                                                        {"torch_lock", 0}, {"thief_guard", 0}}), 1, 1);
            rig.run(40);
            const bool fought = std::any_of(rig.proposed.begin(), rig.proposed.end(), [&](const auto& p) {
                return p.second.type == CommandType::GroupAttack && has_ant(p.second, combat);
            });
            ASSERT_TRUE(fought);
        }
    } TEST_END();

    TEST_CASE("Commander P26.27 Score-mode Knockback continuation chases the landing tile mid-flight instead of idling or switching targets") {
        sim::SimulationEngine sim;
        empty_field(sim);
        add_pile(sim, 40, 40, 100, 10);
        const uint32_t c1 = sim.spawn_unit(0, sim::AntType::Combat, {20, 22});
        const uint32_t c2 = sim.spawn_unit(0, sim::AntType::Combat, {20, 23});
        const uint32_t victim = sim.spawn_unit(1, sim::AntType::Fire, {22, 22});
        const uint32_t bystander = sim.spawn_unit(1, sim::AntType::Worker, {25, 17});
        Rig rig(sim, 0, Level::Hard, p26_commander({{"peel_defense", 1}, {"bomber_meta", 0},
                                                    {"torch_lock", 0}, {"thief_guard", 0}}), 1, 1);
        bool attacked_during_knockback = false;
        bool switched_to_bystander = false;
        for (int t = 0; t < 240; ++t) {
            const size_t before = rig.proposed.size();
            rig.tick();
            const auto* v = snapshot_of(sim, victim);
            const auto* b = snapshot_of(sim, bystander);
            for (size_t i = before; i < rig.proposed.size(); ++i) {
                const auto& cmd = rig.proposed[i].second;
                if (cmd.type != CommandType::GroupAttack) continue;
                const TileCoord target_t{cmd.tile_x, cmd.tile_y};
                if (v && v->state == sim::UnitState::Knockback && target_t == TileCoord{v->tile_x, v->tile_y}) {
                    attacked_during_knockback = true;
                }
                if (v && v->hp > 0 && v->hp < 10 && b && target_t == TileCoord{b->tile_x, b->tile_y}) {
                    switched_to_bystander = true;
                }
            }
            if (!v || v->hp == 0) break;
        }
        (void)c1;
        (void)c2;
        ASSERT_TRUE(attacked_during_knockback);
        ASSERT_FALSE(switched_to_bystander);
        const auto* v_end = snapshot_of(sim, victim);
        ASSERT_TRUE(v_end == nullptr || v_end->hp <= 4);
    } TEST_END();

    TEST_CASE("Commander P26.28 187 pre-queued follow-up eliminates 8-9 tick idle stalls under real BotController timing") {
        struct ImmediateSink final : sim::CommandSink {
            sim::SimulationEngine* sim{};
            uint64_t applied_at(uint64_t t) const override { return t + 1; }
            sim::CommandResult submit(const Command& c) override { return sim->apply_command(c); }
        };
        auto run_dist = [](int dist, bool prequeue_on) -> uint64_t {
            sim::SimulationEngine sim;
            sim.set_game_mode(sim::GameMode::Kills187);
            empty_field(sim, static_cast<uint32_t>(1 + dist));
            const uint32_t ours = sim.spawn_unit(0, sim::AntType::Worker, {20, 20});
            const uint32_t foe = sim.spawn_unit(1, sim::AntType::Worker, {20 + dist, 20});
            // Walk foe 1 tile so live 187 battle_started pacing is active from Hit #1 (as in a real match).
            sim.apply_command(command_of(CommandType::GroupMove, 1, {foe}, 20 + dist, 21));
            ImmediateSink sink;
            sink.sim = &sim;
            BotController ctrl(sim, static_cast<uint64_t>(1 + dist));
            ctrl.set_start_hold(1);
            std::string err;
            if (!ctrl.add(BotSpec{0, "commander", Level::Hard},
                          p26_commander({{"peel_defense", prequeue_on ? 1 : 0}}), sink, err)) return 999u;
            uint64_t max_idle_gap = 0;
            uint64_t idle_streak = 0;
            uint16_t prev_hp = 10;
            int hits = 0;
            for (int t = 0; t < 180; ++t) {
                sim.tick();
                ctrl.on_tick(sim);
                const auto* m = snapshot_of(sim, ours);
                const auto* e = snapshot_of(sim, foe);
                if (!m || !e || e->hp == 0) break;
                if (e->hp < prev_hp) {
                    ++hits;
                    prev_hp = e->hp;
                    if (hits >= 5) break;  // measure 4 full in-view follow-up cycles before cross-map camera pan
                }
                if (hits >= 1) {
                    if (m->state == sim::UnitState::Idle) {
                        ++idle_streak;
                        if (idle_streak > max_idle_gap) max_idle_gap = idle_streak;
                    } else {
                        idle_streak = 0;
                    }
                }
            }
            return hits >= 3 ? max_idle_gap : 999u;
        };
        uint64_t worst_with_fix = 0;
        uint64_t worst_without_fix = 0;
        for (int dist : {2, 3, 4}) {
            worst_with_fix = std::max(worst_with_fix, run_dist(dist, true));
            worst_without_fix = std::max(worst_without_fix, run_dist(dist, false));
        }
        // Without pre-queue, mod-4 decision phases stall 6-8 ticks idle after Attacking; with pre-queue, every phase <= 5 ticks.
        ASSERT_TRUE(worst_with_fix <= 5u);
        ASSERT_TRUE(worst_with_fix < worst_without_fix);
    } TEST_END();

    TEST_CASE("Commander P26.29 Fire-tile adjacent anti-bounce (6:12 fix) and shore-dodge vs cage-alert anti-ping-pong (7:50 fix)") {
        // Part A: Non-Fire Worker standing adjacent (d == 1) to an enemy Fire Ant standing on a fire wall issues ZERO
        // bouncing GroupAttack clicks onto that fire tile (it cannot enter fire tiles to land melee blows).
        {
            sim::SimulationEngine sim;
            empty_field(sim);
            add_pile(sim, 36, 36, 100, 10);
            sim.set_fire_at({9, 6}, 3550u);
            sim.set_fire_at({9, 7}, 3550u);
            const uint32_t worker = sim.spawn_unit(0, sim::AntType::Worker, {9, 8});  // d == 1 from (9,7)!
            sim.spawn_unit(1, sim::AntType::Fire, {9, 7});
            Rig rig(sim, 0, Level::Hard, p26_commander({{"bomber_meta", 0}, {"torch_lock", 0}, {"thief_guard", 0}}), 4, 4);
            rig.run(120);
            int fire_bounce_clicks = 0;
            for (const auto& p : rig.sent) {
                if (p.second.type == CommandType::GroupAttack && has_ant(p.second, worker) &&
                    p.second.tile_x == 9 && p.second.tile_y == 7) {
                    ++fire_bounce_clicks;
                }
            }
            ASSERT_EQ(fire_bounce_clicks, 0);
        }
        // Part B: Worker near water dodging a shoreline knockback while cage_alert is active is NOT pulled back into
        // the shoreline attack by step_cage_breach during its retreat lock.
        {
            sim::SimulationEngine sim;
            empty_field(sim);
            for (int x = 6; x <= 15; ++x) sim.set_terrain(x, 10, sim::TERRAIN_WATER);
            add_pile(sim, 36, 36, 100, 10);
            sim.set_fire_at({9, 6}, 3550u);
            sim.set_fire_at({9, 7}, 3550u);
            // Worker at (10,9) with enemy Fire cager at (10,8): a 1-tile knockback southward lands in (10,10) water.
            const uint32_t worker = sim.spawn_unit(0, sim::AntType::Worker, {10, 9});
            sim.spawn_unit(1, sim::AntType::Fire, {10, 8});
            sim.spawn_unit(1, sim::AntType::Combat, {11, 8});
            Rig rig(sim, 0, Level::Hard, p26_commander({{"bomber_meta", 0}, {"torch_lock", 0}, {"thief_guard", 0}}), 4, 4);
            rig.run(80);
            ASSERT_TRUE(rig.as<CommanderBot>().stats().drown_dodges > 0);
            uint64_t first_dodge = 0;
            bool ping_pong = false;
            for (const auto& p : rig.sent) {
                if (p.second.type == CommandType::GroupMove && has_ant(p.second, worker)) {
                    if (!first_dodge) first_dodge = p.first;
                } else if (first_dodge && p.first > first_dodge && p.first < first_dodge + 20u &&
                           p.second.type == CommandType::GroupAttack && has_ant(p.second, worker)) {
                    ping_pong = true;
                }
            }
            ASSERT_TRUE(first_dodge > 0);
            ASSERT_FALSE(ping_pong);
        }
    } TEST_END();
}
