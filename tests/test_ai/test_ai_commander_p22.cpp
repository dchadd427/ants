// Phase 22 (#691): CommanderBot's human-playtest fixes (src/ants_ai/commander_meta.cpp, commander_bot.cpp).
// Phase 22.1: the approach radar, the sealed gate, the specialist bait, the mound pin, fog and camped hats (P22.6+).
#include <algorithm>
#include <cstdio>
#include <set>

#include "ai_test.hpp"
#include "b41_helpers.hpp"
#include "ants_ai/commander_bot.hpp"
#include "ants_ai/tactics.hpp"

using namespace ai_test;
using namespace ants;
using namespace ants::ai;
using namespace b41;

namespace {

std::unique_ptr<CommanderBot> p22_commander(std::initializer_list<std::pair<const char*, int64_t>> knobs) {
    auto p = CommanderParams::for_level(Level::Hard);
    std::string err;
    for (const auto& k : knobs) {
        if (!set_commander_param(p, k.first, k.second, err)) std::fprintf(stderr, "bad knob %s\n", err.c_str());
    }
    return std::make_unique<CommanderBot>(Level::Hard, CommanderStyle::Balanced, p);
}

bool has(const std::vector<uint32_t>& ids, uint32_t id) { return std::find(ids.begin(), ids.end(), id) != ids.end(); }

// A seat-0 scene for the Thief guard: our bank holds 300, food lies far south-east, our hill is at (4,4) (raid tile (7,6)).
void guard_scene(sim::SimulationEngine& sim) {
    empty_field(sim);
    sim.set_player_score(0, 300);
    add_pile(sim, 24, 30, 200, 10);
}

// Whether any GroupAttack the rig proposed this tick names `id`.
bool attacked_with(const Rig& rig, uint32_t id) {
    return std::any_of(rig.proposed.begin(), rig.proposed.end(), [id](const auto& sent) {
        return sent.second.type == CommandType::GroupAttack && has(sent.second.ants, id);
    });
}

}  // namespace

void run_commander_p22_tests() {
    TEST_CASE("Commander P22.1 Human-playtest knobs have defaults, are set by name, and each has an off value") {
        const auto p = CommanderParams::for_level(Level::Hard);
        ASSERT_TRUE(p.thief_guard == 1 && p.thief_guard_radius == 8 && p.thief_guard_reach == 9 && p.thief_guard_workers == 2);
        ASSERT_TRUE(p.torch_opportunist == 1 && p.torch_open_tick == 3600 && p.torch_hat_radius == 8);
        ASSERT_TRUE(p.bomb_duel_near == 8 && p.bomb_duel_far == 24 && p.bomb_duel_after == 600);
        ASSERT_TRUE(p.team_supply_flow == 1 && p.team_hatch_cap == 4);
        ASSERT_TRUE(p.team_control == 0 && p.team_assist == 0 && p.team_rally == 0);
        size_t count = 0;
        const CommanderKnob* knobs = commander_knobs(count);
        std::set<std::string> names;
        for (size_t i = 0; i < count; ++i) names.insert(knobs[i].name);
        ASSERT_TRUE(names.size() == count);
        for (const char* name : {"thief_guard", "thief_guard_radius", "thief_guard_reach", "thief_guard_workers", "torch_opportunist",
                                 "torch_open_tick", "torch_hat_radius", "bomb_duel_near", "bomb_duel_far", "bomb_duel_after",
                                 "team_supply_flow", "team_hatch_cap", "team_control", "team_assist", "team_rally"})
            ASSERT_TRUE(names.count(name) == 1);
        auto q = p;
        std::string err;
        ASSERT_TRUE(set_commander_param(q, "thief_guard", 0, err) && q.thief_guard == 0);
        ASSERT_TRUE(set_commander_param(q, "team_hatch_cap", 3, err) && q.team_hatch_cap == 3);
        ASSERT_TRUE(set_commander_param(q, "torch_opportunist", 2, err) && !set_commander_param(q, "torch_opportunist", 3, err));
        ASSERT_TRUE(!set_commander_param(q, "thief_guard_workers", 6, err));
    } TEST_END();

    TEST_CASE("Commander P22.2 On open ground an approaching enemy Thief is swarmed before it steals: Combat first, else Workers") {
        // 0: guard on, Workers only. 1: guard off (Phase 21 waited for a theft). 2: guard on with a Combat Ant beside the
        // Thief: it answers alone. 3: guard on but our bank is empty: nothing to steal.
        for (int scene = 0; scene < 4; ++scene) {
            sim::SimulationEngine sim;
            empty_field(sim);
            sim.set_player_score(0, scene == 3 ? 0 : 300);
            add_pile(sim, 24, 30, 200, 10);
            std::vector<uint32_t> workers;
            for (int x : {10, 11, 12}) workers.push_back(sim.spawn_unit(0, sim::AntType::Worker, {x, 10}));
            const auto combat = scene == 2 ? sim.spawn_unit(0, sim::AntType::Combat, {13, 8}) : 0u;
            const auto thief = sim.spawn_unit(1, sim::AntType::Thief, {17, 6});
            sim.apply_command(command_of(CommandType::GroupMove, 1, {thief}, 9, 6));
            Rig rig(sim, 0, Level::Hard, p22_commander({{"thief_guard", scene == 1 ? 0 : 1}, {"bomber_meta", 0}, {"torch_lock", 0}}), 1, 1);
            bool struck = false, pulled = false;
            for (int i = 0; i < 80 && !struck; ++i) {
                rig.tick();
                const auto* e = snapshot_of(sim, thief);
                for (const auto& sent : rig.proposed) {
                    const auto& c = sent.second;
                    if (!e || c.type != CommandType::GroupAttack || c.tile_x != e->tile_x || c.tile_y != e->tile_y) continue;
                    struck = true;
                    for (const auto w : workers) pulled = pulled || has(c.ants, w);
                    if (scene == 2) ASSERT_TRUE(has(c.ants, combat));
                }
            }
            const auto& stats = rig.as<CommanderBot>().stats();
            // The swarm came before any theft: the bank is untouched.
            ASSERT_TRUE(sim.get_player_score(0) == (scene == 3 ? 0 : 300));
            // The guard itself only pulls Workers when no Combat Ant is near: in scene 2 the Combat Ant strikes (the older hunt may
            // be first) and no Worker leaves its food.
            ASSERT_TRUE((stats.thief_guards > 0) == (scene == 0));
            if (scene == 0) ASSERT_TRUE(struck && pulled && stats.thief_guard_workers >= 1 && stats.thief_guard_workers <= 2);
            if (scene == 1 || scene == 3) ASSERT_TRUE(!pulled);
            if (scene == 2) ASSERT_TRUE(struck && !pulled && stats.thief_guard_workers == 0);
        }
    } TEST_END();

    TEST_CASE("Commander P22.3 Once the enemy loses its Fire Ant, our Fire Ant locks its hill mid-game") {
        // 12 minutes remain: Phase 21 locked only in the last 3.5. 0: their Fire Ant dies, the lock goes in. 1: the same
        // with torch_opportunist off. 2: their Fire Ant dies but a Fire hat lies beside their hill. 3: it never dies.
        // 4: scene 0 in a 2v2 at torch_opportunist 1 (duels only: it cost MEDIUM's Thief raids). 5: the same at 2.
        for (int scene = 0; scene < 6; ++scene) {
            sim::SimulationEngine sim;
            empty_field(sim);
            if (scene >= 4) sim.form_alliance(0, 2);
            add_pile(sim, 10, 30, 200, 10);
            const auto torch = sim.spawn_unit(0, sim::AntType::Fire, {40, 12});
            sim.spawn_unit(0, sim::AntType::Worker, {6, 10});
            sim.spawn_unit(1, sim::AntType::Worker, {50, 30});
            const auto theirs = sim.spawn_unit(1, sim::AntType::Fire, {30, 40});
            if (scene == 2) sim.grid_mut().place_powerup(46, 12, 2);     // a Fire hat beside their hill (50,4)
            Rig rig(sim, 0, Level::Hard, p22_commander({{"torch_opportunist", scene == 1 ? 0 : scene == 5 ? 2 : 1}, {"bomber_meta", 0},
                                                        {"torch_hunt_reach", 0}}), 1, 1);
            const auto& their = rig.map().hill(1);
            const auto at_exit = [&](TileCoord t) {
                return std::any_of(their.starts.begin(), their.starts.end(), [t](TileCoord s) { return s.chebyshev_dist(t) <= 1; });
            };
            rig.run(20);
            if (scene != 3) sim.kill_unit(theirs);
            bool locked = false;
            for (int i = 0; i < 200 && !locked; ++i) {
                rig.tick();
                for (const auto& sent : rig.proposed) {
                    const auto& c = sent.second;
                    locked = locked || (c.type == CommandType::GroupSpecial && c.ants == std::vector<uint32_t>{torch} && at_exit({c.tile_x, c.tile_y}));
                }
            }
            const auto& stats = rig.as<CommanderBot>().stats();
            const bool locks = scene == 0 || scene == 5;
            ASSERT_TRUE(locked == locks);
            ASSERT_TRUE((stats.torch_opportunist_plans > 0) == locks);
            if (scene != 1) ASSERT_TRUE((stats.torch_kills_seen > 0) == (scene != 3));
        }
    } TEST_END();

    TEST_CASE("Commander P22.4 A duel Worker near a Bomber hat beyond Phase 21's 10 tiles takes it") {
        // The hat lies 16 tiles from our hill (the TREASURE blind spot). 0: a Worker works 6 tiles from it. 1: bomb_duel_near
        // off (Phase 21). 2: every Worker is 12 tiles away. 3: the same 12 tiles under an enemy Thief's pressure.
        for (int scene = 0; scene < 4; ++scene) {
            sim::SimulationEngine sim;
            empty_field(sim);
            add_pile(sim, 30, 30, 200, 10);
            sim.grid_mut().place_powerup(24, 9, 1);       // a Bomber hat east of our hill (4,4)
            const int32_t x = scene >= 2 ? 12 : 18;
            for (int dx : {0, 1, 2}) sim.spawn_unit(0, sim::AntType::Worker, {x - dx, 10 + dx});
            sim.spawn_unit(1, scene == 3 ? sim::AntType::Thief : sim::AntType::Worker, {50, 10});
            Rig rig(sim, 0, Level::Hard, p22_commander({{"bomb_duel_near", scene == 1 ? 0 : 8}, {"bomb_duel_after", 0}, {"torch_lock", 0},
                                                        {"thief_guard", 0}}), 1, 1);
            const MapInfo map(sim);
            const TileCoord hat{24, 9};
            ASSERT_TRUE(hat.chebyshev_dist(map.hill(0).entrance) > 10);
            bool sent = false;
            for (int i = 0; i < 40 && !sent; ++i) {
                rig.tick();
                for (const auto& e : rig.proposed)
                    sent = sent || (e.second.type == CommandType::GroupMove && e.second.tile_x == 24 && e.second.tile_y == 9);
            }
            const bool taken = scene == 0 || scene == 3;
            ASSERT_TRUE(sent == taken);
            ASSERT_TRUE((rig.as<CommanderBot>().stats().duel_bomber_grabs > 0) == taken);
        }
    } TEST_END();

    TEST_CASE("Commander P22.5 SMALL 2v2: the Fire Ant hunt goes before the water-lane supplies' harvest click") {
        // An enemy Fire Ant on our half beside two of our Combat Ants. With team_supply_flow 0 the opening's harvest clicks
        // ended the look in team_supplies, before hunt_torch; with 1 the hunt strikes at the first look.
        uint64_t hunts[2]{};
        for (const int64_t flow : {int64_t{0}, int64_t{1}}) {
            sim::SimulationEngine sim;
            start_match(sim, "SMALL", 1, 0x0F);
            sim.form_alliance(0, 3);
            sim.form_alliance(1, 2);
            const MapInfo map(sim);
            const TileCoord home = map.hill(0).entrance;
            const TileCoord near{home.x + 3, home.y + 4};
            sim.spawn_unit(0, sim::AntType::Combat, near);
            sim.spawn_unit(0, sim::AntType::Combat, {near.x + 1, near.y});
            sim.spawn_unit(1, sim::AntType::Fire, {near.x + 3, near.y + 1});
            Rig rig(sim, 0, Level::Hard, p22_commander({{"team_supply_flow", flow}, {"bomber_meta", 0}}), 1, 1);
            for (int i = 0; i < 60 && !hunts[flow]; ++i) {
                rig.tick();
                if (rig.as<CommanderBot>().stats().torch_hunts) hunts[flow] = sim.current_tick();
            }
        }
        ASSERT_TRUE(hunts[1] > 0);
        ASSERT_TRUE(hunts[0] == 0 || hunts[0] > hunts[1]);
    } TEST_END();

    TEST_CASE("Commander P22.6 Approach radar: a Thief closing from 14 tiles is met early; one hovering or kiting at 8 pulls no Worker") {
        // 0: the Thief walks in from 14 tiles (Phase 22 waited for 8); a Combat Ant answers it while it is still far out.
        // 1: an unlooted Thief stands 8 tiles out. 2: it kites sideways along the 8-tile ring. Neither pulls a Worker.
        for (int scene = 0; scene < 3; ++scene) {
            sim::SimulationEngine sim;
            guard_scene(sim);
            std::vector<uint32_t> workers;
            for (int x : {12, 13, 14}) workers.push_back(sim.spawn_unit(0, sim::AntType::Worker, {x, 10}));
            const auto combat = scene == 0 ? sim.spawn_unit(0, sim::AntType::Combat, {15, 9}) : 0u;
            const TileCoord start = scene == 0 ? TileCoord{21, 6} : scene == 1 ? TileCoord{15, 6} : TileCoord{15, 2};
            const auto thief = sim.spawn_unit(1, sim::AntType::Thief, start);
            if (scene == 0) sim.apply_command(command_of(CommandType::GroupMove, 1, {thief}, 9, 6));
            if (scene == 2) sim.apply_command(command_of(CommandType::GroupMove, 1, {thief}, 15, 13));
            Rig rig(sim, 0, Level::Hard, p22_commander({{"bomber_meta", 0}, {"torch_lock", 0}}), 1, 1);
            const TileCoord raid = rig.map().hill(0).raid;
            ASSERT_TRUE(start.chebyshev_dist(raid) == (scene == 0 ? 14 : 8));
            int32_t met_at = -1;
            bool pulled = false;
            for (int i = 0; i < 100; ++i) {
                rig.tick();
                for (const auto w : workers) pulled = pulled || attacked_with(rig, w);
                const auto* e = snapshot_of(sim, thief);
                if (scene == 0 && met_at < 0 && rig.as<CommanderBot>().stats().thief_guards > 0 && e)
                    met_at = TileCoord{e->tile_x, e->tile_y}.chebyshev_dist(raid);
            }
            const auto& stats = rig.as<CommanderBot>().stats();
            if (scene == 0) {
                // Met beyond the old 8-tile ring (Phase 22 waited until it was 8 tiles out).
                ASSERT_TRUE(combat != 0 && stats.thief_guards > 0);
                ASSERT_TRUE(met_at > static_cast<int32_t>(CommanderParams::for_level(Level::Hard).thief_guard_radius));
            } else {
                ASSERT_TRUE(!pulled && stats.thief_guard_workers == 0 && stats.thief_guards == 0);
            }
            ASSERT_TRUE(sim.get_player_score(0) == 300);
        }
    } TEST_END();

    TEST_CASE("Commander P22.7 Approach radar: two enemy raiders closing from 16 tiles are intercepted before the front door") {
        // 0: guard on. 1: guard off: nothing stages early. 2: a 2v2, two enemy Workers walk the same way (to food beside
        // our hill, TINY 2v2): in teams Workers make no pack.
        for (int scene = 0; scene < 3; ++scene) {
            sim::SimulationEngine sim;
            guard_scene(sim);
            if (scene == 2) sim.form_alliance(0, 2);
            sim.spawn_unit(0, sim::AntType::Combat, {14, 8});
            sim.spawn_unit(0, sim::AntType::Combat, {14, 9});
            sim.spawn_unit(0, sim::AntType::Worker, {6, 12});
            const auto kind = scene == 2 ? sim::AntType::Worker : sim::AntType::Combat;
            const auto r1 = sim.spawn_unit(1, kind, {23, 6});
            const auto r2 = sim.spawn_unit(1, kind, {23, 9});
            sim.apply_command(command_of(CommandType::GroupMove, 1, {r1}, 10, 6));
            sim.apply_command(command_of(CommandType::GroupMove, 1, {r2}, 10, 9));
            Rig rig(sim, 0, Level::Hard, p22_commander({{"thief_guard", scene == 0 ? 1 : 0}, {"bomber_meta", 0}, {"torch_lock", 0}}), 1, 1);
            const TileCoord raid = rig.map().hill(0).raid;
            ASSERT_TRUE((TileCoord{23, 6}.chebyshev_dist(raid) == 16));
            int32_t met_at = -1;
            for (int i = 0; i < 80 && met_at < 0; ++i) {
                rig.tick();
                if (rig.as<CommanderBot>().stats().raid_pack_guards == 0) continue;
                const auto* e = snapshot_of(sim, r1);
                met_at = e ? TileCoord{e->tile_x, e->tile_y}.chebyshev_dist(raid) : 0;
            }
            if (scene == 0) {
                ASSERT_TRUE(met_at > static_cast<int32_t>(CommanderParams::for_level(Level::Hard).thief_guard_radius));
            } else {
                ASSERT_TRUE(met_at < 0);
            }
        }
    } TEST_END();

    TEST_CASE("Commander P22.8 Only plain Workers back up the Thief guard: a kited Bomber or Fire Ant keeps its job") {
        sim::SimulationEngine sim;
        guard_scene(sim);
        const auto bomber = sim.spawn_unit(0, sim::AntType::Bomber, {11, 9});
        const auto fire = sim.spawn_unit(0, sim::AntType::Fire, {12, 9});
        const auto worker = sim.spawn_unit(0, sim::AntType::Worker, {13, 10});
        const auto thief = sim.spawn_unit(1, sim::AntType::Thief, {17, 6});
        sim.apply_command(command_of(CommandType::GroupMove, 1, {thief}, 9, 6));
        Rig rig(sim, 0, Level::Hard, p22_commander({{"bomber_meta", 0}, {"torch_lock", 0}}), 1, 1);
        bool worker_in = false, specialist_in = false;
        for (int i = 0; i < 80; ++i) {
            rig.tick();
            worker_in = worker_in || attacked_with(rig, worker);
            specialist_in = specialist_in || attacked_with(rig, bomber) || attacked_with(rig, fire);
        }
        ASSERT_TRUE(worker_in && !specialist_in);
        ASSERT_TRUE(rig.as<CommanderBot>().stats().thief_guard_workers >= 1);
    } TEST_END();

    TEST_CASE("Commander P22.9 A gate shut by fire walls pulls no Worker for an empty-handed Thief outside it") {
        // 0: fire walls on all three east tiles of our hill. 1: the gate is open (control).
        for (int scene = 0; scene < 2; ++scene) {
            sim::SimulationEngine sim;
            guard_scene(sim);
            std::vector<uint32_t> workers;
            for (int x : {10, 11, 12}) workers.push_back(sim.spawn_unit(0, sim::AntType::Worker, {x, 10}));
            const auto thief = sim.spawn_unit(1, sim::AntType::Thief, {17, 6});
            sim.apply_command(command_of(CommandType::GroupMove, 1, {thief}, 10, 6));
            Rig rig(sim, 0, Level::Hard, p22_commander({{"bomber_meta", 0}, {"torch_lock", 0}}), 1, 1);
            if (scene == 0)
                for (const auto t : east_tiles(rig.map().hill(0))) sim.set_fire_at(t, 6000);
            bool pulled = false;
            for (int i = 0; i < 80; ++i) {
                rig.tick();
                for (const auto w : workers) pulled = pulled || attacked_with(rig, w);
            }
            ASSERT_TRUE(pulled == (scene == 1));
            ASSERT_TRUE((rig.as<CommanderBot>().stats().thief_guard_workers > 0) == (scene == 1));
        }
    } TEST_END();

    TEST_CASE("Commander P22.10 A Thief on our raid tile is awaited one tile east of the open exit, never pinned on the mound") {
        sim::SimulationEngine sim;
        guard_scene(sim);
        const auto combat = sim.spawn_unit(0, sim::AntType::Combat, {14, 6});
        sim.spawn_unit(0, sim::AntType::Worker, {6, 12});
        Rig rig(sim, 0, Level::Hard, p22_commander({{"bomber_meta", 0}, {"torch_lock", 0}}), 1, 1);
        const auto& home = rig.map().hill(0);
        sim.spawn_unit(1, sim::AntType::Thief, home.raid);
        const auto exits = east_tiles(home);
        bool posted = false, on_exit = false;
        for (int i = 0; i < 60 && !posted; ++i) {
            rig.tick();
            for (const auto& sent : rig.proposed) {
                const auto& c = sent.second;
                if (c.type != CommandType::GroupMove || !has(c.ants, combat)) continue;
                for (const auto t : exits) {
                    posted = posted || (c.tile_x == t.x + 1 && c.tile_y == t.y);
                    on_exit = on_exit || (c.tile_x == t.x && c.tile_y == t.y);
                }
            }
        }
        ASSERT_TRUE(posted && !on_exit);
        ASSERT_TRUE(rig.as<CommanderBot>().stats().thief_guards > 0);
    } TEST_END();

    TEST_CASE("Commander P22.11 Under Fog of War an enemy Fire Ant that leaves our sight is not counted as lost") {
        // Their Fire Ant stands in our Fire Ant's sight, then vanishes. 0: fog off: a loss, the mid-game lock goes in.
        // 1: fog on: it may only have walked into the fog, so nothing latches and no lock is planned.
        for (int scene = 0; scene < 2; ++scene) {
            sim::SimulationEngine sim;
            empty_field(sim);
            sim.set_fog_of_war_enabled(scene == 1);
            add_pile(sim, 10, 30, 200, 10);
            sim.spawn_unit(0, sim::AntType::Fire, {40, 12});
            sim.spawn_unit(0, sim::AntType::Worker, {6, 10});
            sim.spawn_unit(1, sim::AntType::Worker, {50, 30});
            const auto theirs = sim.spawn_unit(1, sim::AntType::Fire, {38, 13});
            Rig rig(sim, 0, Level::Hard, p22_commander({{"bomber_meta", 0}, {"torch_hunt_reach", 0}}), 1, 1);
            rig.run(20);
            sim.kill_unit(theirs);
            rig.run(200);
            const auto& stats = rig.as<CommanderBot>().stats();
            ASSERT_TRUE((stats.torch_kills_seen > 0) == (scene == 0));
            ASSERT_TRUE((stats.torch_opportunist_plans > 0) == (scene == 0));
        }
    } TEST_END();

    TEST_CASE("Commander P22.12 A duel Worker skips a Bomber hat camped by an enemy Combat Ant") {
        // The P22.4 hat 16 tiles out with a Worker 6 tiles from it. 0: an enemy Combat Ant camps beside the hat.
        // 1: the same, but our own Combat Ant stands guard over the hat too. 2: nobody camps (control).
        for (int scene = 0; scene < 3; ++scene) {
            sim::SimulationEngine sim;
            empty_field(sim);
            add_pile(sim, 30, 30, 200, 10);
            sim.grid_mut().place_powerup(24, 9, 1);
            for (int dx : {0, 1, 2}) sim.spawn_unit(0, sim::AntType::Worker, {18 - dx, 10 + dx});
            if (scene == 1) sim.spawn_unit(0, sim::AntType::Combat, {23, 8});
            sim.spawn_unit(1, sim::AntType::Worker, {50, 10});
            if (scene <= 1) sim.spawn_unit(1, sim::AntType::Combat, {25, 10});
            Rig rig(sim, 0, Level::Hard, p22_commander({{"bomb_duel_after", 0}, {"torch_lock", 0}, {"thief_guard", 0}}), 1, 1);
            bool sent = false;
            for (int i = 0; i < 40 && !sent; ++i) {
                rig.tick();
                for (const auto& e : rig.proposed)
                    sent = sent || (e.second.type == CommandType::GroupMove && e.second.tile_x == 24 && e.second.tile_y == 9);
            }
            const auto& stats = rig.as<CommanderBot>().stats();
            ASSERT_TRUE(sent == (scene != 0));
            ASSERT_TRUE((stats.duel_bomber_grabs > 0) == (scene != 0));
            ASSERT_TRUE((stats.camped_hats_skipped > 0) == (scene == 0));
        }
    } TEST_END();
}
