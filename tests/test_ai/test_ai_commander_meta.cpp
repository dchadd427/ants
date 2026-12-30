// Phase 21 (#689): the Bomber and Fire Ant meta of CommanderBot (src/ants_ai/commander_bomber.cpp, commander_bomb_sites.cpp, commander_torch.cpp).
#include <algorithm>
#include <cstdio>
#include <set>

#include "ai_test.hpp"
#include "b41_helpers.hpp"
#include "ants_ai/commander_bot.hpp"

using namespace ai_test;
using namespace ants;
using namespace ants::ai;
using namespace b41;

namespace {

std::unique_ptr<CommanderBot> meta_commander(std::initializer_list<std::pair<const char*, int64_t>> knobs) {
    auto p = CommanderParams::for_level(Level::Hard);
    std::string err;
    for (const auto& k : knobs) {
        if (!set_commander_param(p, k.first, k.second, err)) std::fprintf(stderr, "bad knob %s\n", err.c_str());
    }
    return std::make_unique<CommanderBot>(Level::Hard, CommanderStyle::Balanced, p);
}

// Every special order the rig proposed for `ant`.
std::vector<TileCoord> specials_of(const Rig& rig, uint32_t ant) {
    std::vector<TileCoord> out;
    for (const auto& e : rig.proposed) {
        const auto& c = e.second;
        if (c.type == CommandType::GroupSpecial && c.ants == std::vector<uint32_t>{ant}) out.push_back({c.tile_x, c.tile_y});
    }
    return out;
}

}  // namespace

void run_commander_meta_tests() {
    TEST_CASE("Commander P21.1 Bomber and Fire Ant meta knobs have defaults and are set by name") {
        const auto p = CommanderParams::for_level(Level::Hard);
        ASSERT_TRUE(p.bomber_meta == 1 && p.bomb_hat_reach == 24 && p.bomb_duel_hat_reach == 10 && p.bomb_perimeter == 3 && p.bomb_ring == 6);
        ASSERT_TRUE(p.bomb_lane_gap == 2 && p.bomb_fight_reach == 6 && p.bomb_defuse_radius == 10);
        ASSERT_TRUE(p.torch_lock == 1 && p.torch_far == 20 && p.torch_window_ticks == 4200 && p.torch_hunt_reach == 6);
        size_t count = 0;
        const CommanderKnob* knobs = commander_knobs(count);
        std::set<std::string> names;
        for (size_t i = 0; i < count; ++i) names.insert(knobs[i].name);
        ASSERT_TRUE(names.size() == count);
        for (const char* name : {"bomber_meta", "bomb_hat_reach", "bomb_duel_hat_reach", "bomb_perimeter", "bomb_ring", "bomb_lane_gap", "bomb_fight_reach",
                                 "bomb_defuse_radius", "torch_lock", "torch_far", "torch_window_ticks", "torch_hunt_reach"})
            ASSERT_TRUE(names.count(name) == 1);
        auto q = p;
        std::string err;
        ASSERT_TRUE(set_commander_param(q, "bomber_meta", 0, err) && q.bomber_meta == 0);
        ASSERT_TRUE(!set_commander_param(q, "torch_lock", 2, err));
        ASSERT_TRUE(!set_commander_param(q, "bomb_perimeter", 9, err));
    } TEST_END();

    TEST_CASE("Commander P21.2 A near Bomber hat is taken on open ground while we have no Bomber") {
        struct Scene { int64_t meta; int32_t x; bool team; bool taken; };
        // 7 tiles out: a duel takes it. Off: Phase 20 left it. 14 tiles out: beyond the duel reach, within the team reach.
        for (const Scene s : {Scene{1, 12, false, true}, Scene{0, 12, false, false}, Scene{1, 19, false, false}, Scene{1, 19, true, true}}) {
            sim::SimulationEngine sim;
            empty_field(sim);
            if (s.team) sim.form_alliance(0, 2);
            add_pile(sim, 30, 30, 200, 10);
            sim.grid_mut().place_powerup(s.x, 9, 1);     // a Bomber hat east of our hill (4,4)
            for (int x : {6, 7, 8}) sim.spawn_unit(0, sim::AntType::Worker, {x, 10});
            sim.spawn_unit(1, sim::AntType::Worker, {50, 10});
            Rig rig(sim, 0, Level::Hard, meta_commander({{"bomber_meta", s.meta}, {"torch_lock", 0}}), 1, 1);
            bool sent = false;
            for (int i = 0; i < 80 && !sent; ++i) {
                rig.tick();
                for (const auto& e : rig.proposed)
                    sent = sent || (e.second.type == CommandType::GroupMove && e.second.tile_x == s.x && e.second.tile_y == 9);
            }
            ASSERT_TRUE(sent == s.taken);
            ASSERT_TRUE((rig.as<CommanderBot>().stats().bomber_hats > 0) == s.taken);
        }
    } TEST_END();

    TEST_CASE("Commander P21.3 The base perimeter faces the enemy and never mines our own harvest lane") {
        for (const int64_t ring : {int64_t{3}, int64_t{0}}) {
            sim::SimulationEngine sim;
            empty_field(sim, 1, 6000);
            // The pile lies east, toward the enemy hill (50,4): its lane and the enemy's walk share a direction.
            add_pile(sim, 22, 6, 400, 10);
            const auto bomber = sim.spawn_unit(0, sim::AntType::Bomber, {8, 9});
            std::vector<uint32_t> workers;
            for (int x : {6, 7}) workers.push_back(sim.spawn_unit(0, sim::AntType::Worker, {x, 10}));
            sim.spawn_unit(1, sim::AntType::Worker, {50, 10});
            const MapInfo before(sim);
            const int32_t trip = before.pile(0)->approach[0].cost;
            Rig rig(sim, 0, Level::Hard, meta_commander({{"bomb_perimeter", ring}, {"bomb_fight_reach", 0}, {"torch_lock", 0}}), 1, 1);
            rig.run(1500);
            std::vector<TileCoord> own;
            for (int y = 0; y < 60; ++y)
                for (int x = 0; x < 60; ++x)
                    if (sim.grid().has_bomb_at({x, y})) own.push_back({x, y});
            const auto& stats = rig.as<CommanderBot>().stats();
            if (!ring) {
                ASSERT_TRUE(own.empty() && stats.perimeter_bombs == 0);
                continue;
            }
            ASSERT_TRUE(!own.empty() && stats.perimeter_bombs >= own.size());
            const auto& home = rig.map().hill(0);
            for (const TileCoord t : own) {
                const int32_t d = t.chebyshev_dist(home.entrance);
                ASSERT_TRUE(d >= 6 && d <= 7);
                // Enemy-facing: nearer the enemy hill than our entrance is.
                ASSERT_TRUE(t.chebyshev_dist(rig.map().hill(1).entrance) < home.entrance.chebyshev_dist(rig.map().hill(1).entrance));
            }
            // The lane stays clear: the walk to the pile is no longer, and no Worker of ours set a bomb off.
            const MapInfo after(sim);
            ASSERT_TRUE(int64_t{after.pile(0)->approach[0].cost} * 100 <= int64_t{trip} * 105);
            for (const auto w : workers) {
                const auto* s = snapshot_of(sim, w);
                ASSERT_TRUE(s != nullptr && s->hp == 10);
            }
            ASSERT_TRUE(sim.get_player_score(0) > 0);
            (void)bomber;
        }
    } TEST_END();

    TEST_CASE("Commander P21.4 A Bomber near a melee plants beside the enemy fighter, never beside our own") {
        for (const int64_t reach : {int64_t{6}, int64_t{0}}) {
            sim::SimulationEngine sim;
            empty_field(sim);
            add_pile(sim, 10, 40, 200, 10);
            const auto ours = sim.spawn_unit(0, sim::AntType::Combat, {24, 24});
            const auto theirs = sim.spawn_unit(1, sim::AntType::Combat, {26, 24});
            const auto bomber = sim.spawn_unit(0, sim::AntType::Bomber, {24, 28});
            sim.spawn_unit(0, sim::AntType::Worker, {6, 10});
            Rig rig(sim, 0, Level::Hard, meta_commander({{"bomb_fight_reach", reach}, {"bomb_perimeter", 0}, {"torch_lock", 0}}), 1, 1);
            bool planted = false;
            for (int i = 0; i < 60 && !planted; ++i) {
                rig.tick();
                const auto* e = snapshot_of(sim, theirs);
                const auto* o = snapshot_of(sim, ours);
                if (!e || !o) break;
                for (const TileCoord t : specials_of(rig, bomber)) {
                    const TileCoord enemy{e->tile_x, e->tile_y};
                    if (t.chebyshev_dist(enemy) > 2) continue;
                    planted = true;
                    ASSERT_TRUE(!(t == TileCoord{o->tile_x, o->tile_y}));
                }
            }
            ASSERT_TRUE(planted == (reach != 0));
            ASSERT_TRUE((rig.as<CommanderBot>().stats().fight_bombs > 0) == (reach != 0));
        }
    } TEST_END();

    TEST_CASE("Commander P21.5 Our Bomber defuses an enemy bomb at our hill") {
        for (const int64_t radius : {int64_t{10}, int64_t{0}}) {
            sim::SimulationEngine sim;
            empty_field(sim);
            add_pile(sim, 6, 30, 200, 10);               // south: the bomb below lies off the lane
            sim.grid_mut().place_bomb(12, 4, 1);         // an enemy bomb 7 tiles east of our hill (4,4)
            const auto bomber = sim.spawn_unit(0, sim::AntType::Bomber, {15, 9});
            for (int x : {6, 7}) sim.spawn_unit(0, sim::AntType::Worker, {x, 10});
            sim.spawn_unit(1, sim::AntType::Worker, {50, 10});
            Rig rig(sim, 0, Level::Hard, meta_commander({{"bomb_defuse_radius", radius}, {"bomb_perimeter", 0}, {"torch_lock", 0}}), 1, 1);
            bool defused = false;
            for (int i = 0; i < 60 && !defused; ++i) {
                rig.tick();
                for (const TileCoord t : specials_of(rig, bomber)) defused = defused || t == TileCoord{12, 4};
            }
            ASSERT_TRUE(defused == (radius != 0));
            ASSERT_TRUE((rig.as<CommanderBot>().stats().defusals > 0) == (radius != 0));
        }
    } TEST_END();

    TEST_CASE("Commander P21.6 A Fire Ant locks an enemy hill only while it has no Fire Ant near it") {
        // 0: lock on, no enemy Fire Ant. 1: lock on, an enemy Fire Ant guards its hill. 2: lock off.
        // 3: lock on, but 12 minutes remain: a lock that early only delays the enemy's banking.
        for (int scene = 0; scene < 4; ++scene) {
            sim::SimulationEngine sim;
            empty_field(sim);
            add_pile(sim, 10, 30, 200, 10);
            const auto torch = sim.spawn_unit(0, sim::AntType::Fire, {40, 12});
            sim.spawn_unit(0, sim::AntType::Worker, {6, 10});
            sim.spawn_unit(1, sim::AntType::Worker, {50, 30});
            if (scene == 1) sim.spawn_unit(1, sim::AntType::Fire, {46, 14});
            Rig rig(sim, 0, Level::Hard, meta_commander({{"torch_lock", scene == 2 ? 0 : 1}, {"torch_window_ticks", scene == 3 ? 4200 : 0}, {"bomber_meta", 0}}), 1, 1);
            const auto& their = rig.map().hill(1);
            const auto at_exit = [&](TileCoord t) {
                return std::any_of(their.starts.begin(), their.starts.end(), [t](TileCoord s) { return s.chebyshev_dist(t) <= 1; });
            };
            bool locked = false;
            for (int i = 0; i < 120 && !locked; ++i) {
                rig.tick();
                for (const TileCoord t : specials_of(rig, torch)) locked = locked || at_exit(t);
            }
            ASSERT_TRUE(locked == (scene == 0));
            ASSERT_TRUE((rig.as<CommanderBot>().stats().torch_locks > 0) == (scene == 0));
        }
    } TEST_END();

    TEST_CASE("Commander P21.7 Free Combat Ants strike an enemy Fire Ant they outmatch; a duel spares one at its own hill") {
        // 0: on our half (hunt on). 1: the same with the hunt off. 2: beside its own hill (50,4) keeping its wall: no clean
        // shot in a duel. 3: the same in a team, where the deep hunt pays.
        for (int scene = 0; scene < 4; ++scene) {
            sim::SimulationEngine sim;
            empty_field(sim);
            if (scene == 3) sim.form_alliance(0, 2);
            add_pile(sim, 10, 30, 200, 10);
            const int32_t x = scene >= 2 ? 40 : 15;
            const auto a = sim.spawn_unit(0, sim::AntType::Combat, {x, 15});
            const auto b = sim.spawn_unit(0, sim::AntType::Combat, {x + 1, 15});
            const auto torch = sim.spawn_unit(1, sim::AntType::Fire, {x + 4, scene >= 2 ? 10 : 16});
            sim.spawn_unit(0, sim::AntType::Worker, {6, 10});
            Rig rig(sim, 0, Level::Hard, meta_commander({{"torch_hunt_reach", scene == 1 ? 0 : 6}, {"bomber_meta", 0}}), 1, 1);
            bool struck = false;
            for (int i = 0; i < 30 && !struck; ++i) {
                rig.tick();
                const auto* e = snapshot_of(sim, torch);
                for (const auto& sent : rig.proposed) {
                    const auto& c = sent.second;
                    struck = struck || (e && c.type == CommandType::GroupAttack && c.tile_x == e->tile_x && c.tile_y == e->tile_y &&
                                        (std::find(c.ants.begin(), c.ants.end(), a) != c.ants.end() ||
                                         std::find(c.ants.begin(), c.ants.end(), b) != c.ants.end()));
                }
            }
            const bool hunts = scene == 0 || scene == 3;
            ASSERT_TRUE((rig.as<CommanderBot>().stats().torch_hunts > 0) == hunts);
            if (hunts) ASSERT_TRUE(struck);
        }
    } TEST_END();

    TEST_CASE("Commander P21.8 Surviving perimeter mines count against the cap: replans only refill missing slots") {
        // One of our mines already lies in the ring; over five 600-tick replans the perimeter never exceeds bomb_perimeter.
        sim::SimulationEngine sim;
        empty_field(sim, 1, 6000);
        add_pile(sim, 22, 6, 400, 10);
        sim.spawn_unit(0, sim::AntType::Bomber, {8, 9});
        for (int x : {6, 7}) sim.spawn_unit(0, sim::AntType::Worker, {x, 10});
        sim.spawn_unit(1, sim::AntType::Worker, {50, 10});
        const MapInfo before(sim);
        const TileCoord entrance = before.hill(0).entrance;
        const TileCoord seeded{entrance.x + 6, entrance.y + 6};
        sim.grid_mut().place_bomb(static_cast<uint32_t>(seeded.x), static_cast<uint32_t>(seeded.y), 0);
        Rig rig(sim, 0, Level::Hard, meta_commander({{"bomb_perimeter", 3}, {"bomb_fight_reach", 0}, {"torch_lock", 0}}), 1, 1);
        size_t most = 0;
        for (int i = 0; i < 3000; ++i) {
            rig.tick();
            if (i % 50) continue;
            size_t own = 0;
            const BotView view = BotView::build(sim, 0, &rig.map());
            for (const auto& b : view.bombs()) {
                const int32_t d = b.tile.chebyshev_dist(entrance);
                if (b.owner == 0 && d >= 6 && d <= 7) ++own;
            }
            most = std::max(most, own);
        }
        ASSERT_TRUE(sim.grid().has_bomb_at(seeded));
        ASSERT_TRUE(most <= 3);
        ASSERT_TRUE(rig.as<CommanderBot>().stats().perimeter_bombs <= 2);
    } TEST_END();

    TEST_CASE("Commander P21.9 A mined harvest lane stays a lane: the Bomber defuses its mine far from the hill") {
        // An enemy trench (x = 20, y 0..20) crosses the walk to the pile at (34,6), 15 tiles from our hill: a lane that
        // routed round the mines went south of the trench and left the bombs on the straight walk off the lane.
        for (const int64_t radius : {int64_t{10}, int64_t{0}}) {
            sim::SimulationEngine sim;
            empty_field(sim);
            add_pile(sim, 34, 6, 400, 10);
            for (uint32_t y = 0; y <= 20; ++y) sim.grid_mut().place_bomb(20, y, 1);
            const auto bomber = sim.spawn_unit(0, sim::AntType::Bomber, {17, 6});
            for (int x : {6, 7}) sim.spawn_unit(0, sim::AntType::Worker, {x, 10});
            sim.spawn_unit(1, sim::AntType::Worker, {50, 30});
            Rig rig(sim, 0, Level::Hard, meta_commander({{"bomb_defuse_radius", radius}, {"bomb_perimeter", 0}, {"bomb_fight_reach", 0}, {"torch_lock", 0}}), 1, 1);
            bool lane = false;
            for (int i = 0; i < 60 && !lane; ++i) {
                rig.tick();
                for (const TileCoord t : specials_of(rig, bomber)) lane = lane || (t.x == 20 && t.y >= 4 && t.y <= 8);
            }
            ASSERT_TRUE(lane == (radius != 0));
        }
    } TEST_END();

    TEST_CASE("Commander P21.10 A finished r=1 fire ring shuts the hill: the Fire Ant does not burn a second ring") {
        sim::SimulationEngine sim;
        empty_field(sim);
        add_pile(sim, 10, 30, 200, 10);
        const auto torch = sim.spawn_unit(0, sim::AntType::Fire, {40, 12});
        sim.spawn_unit(0, sim::AntType::Worker, {6, 10});
        sim.spawn_unit(1, sim::AntType::Worker, {50, 30});
        const MapInfo before(sim);
        const auto& starts = before.hill(1).starts;
        const auto gap = [&](TileCoord t) {
            int32_t d = 1 << 20;
            for (const TileCoord s : starts) d = std::min(d, s.chebyshev_dist(t));
            return d;
        };
        const auto open = MapInfo::walkable_mask(sim.grid(), 1);
        size_t lit = 0;
        for (int y = 0; y < 60; ++y)
            for (int x = 0; x < 60; ++x) {
                const TileCoord t{x, y};
                if (gap(t) == 1 && open[static_cast<size_t>(y) * 60 + static_cast<size_t>(x)]) {
                    sim.set_fire_at(t, 6000);
                    ++lit;
                }
            }
        ASSERT_TRUE(lit > 0);
        // The ring holds: the hill's ants reach nothing beyond it, so its carriers outside cannot bank either.
        const auto field = MapInfo::cost_field(sim.grid(), MapInfo::walkable_mask(sim.grid(), 1), starts);
        for (int y = 0; y < 60; ++y)
            for (int x = 0; x < 60; ++x)
                if (gap({x, y}) > 2) ASSERT_TRUE(field[static_cast<size_t>(y) * 60 + static_cast<size_t>(x)] < 0);
        Rig rig(sim, 0, Level::Hard, meta_commander({{"torch_window_ticks", 0}, {"bomber_meta", 0}}), 1, 1);
        rig.run(120);
        for (const TileCoord t : specials_of(rig, torch)) ASSERT_TRUE(gap(t) != 2);
        ASSERT_TRUE(rig.as<CommanderBot>().stats().torch_locks == 0);
    } TEST_END();

    TEST_CASE("Commander P21.11 The meta Bomber walks to a plant once and goes back to food afterwards") {
        // The Bomber starts far from the ring: its walk outlasts the retry, which used to re-click the same site.
        sim::SimulationEngine sim;
        empty_field(sim, 1, 6000);
        add_pile(sim, 22, 6, 400, 10);
        const auto bomber = sim.spawn_unit(0, sim::AntType::Bomber, {6, 34});
        for (int x : {6, 7}) sim.spawn_unit(0, sim::AntType::Worker, {x, 10});
        sim.spawn_unit(1, sim::AntType::Worker, {50, 10});
        Rig rig(sim, 0, Level::Hard, meta_commander({{"bomb_perimeter", 1}, {"bomb_fight_reach", 0}, {"bomb_defuse_radius", 0}, {"torch_lock", 0}}), 1, 1);
        bool planted = false, fed = false;
        for (int i = 0; i < 3000 && !fed; ++i) {
            rig.tick();
            for (int y = 0; y < 60 && !planted; ++y)
                for (int x = 0; x < 60 && !planted; ++x) planted = sim.grid().has_bomb_at({x, y});
            const auto* s = snapshot_of(sim, bomber);
            fed = planted && s && (s->is_holding || s->carried_points > 0);
        }
        ASSERT_TRUE(planted);
        ASSERT_TRUE(fed);
        // One order per site: no fresh click while the Bomber is still on its way.
        const auto sent = specials_of(rig, bomber);
        ASSERT_TRUE(!sent.empty());
        for (const TileCoord t : sent) ASSERT_TRUE(std::count(sent.begin(), sent.end(), t) <= 1);
    } TEST_END();

    TEST_CASE("Commander P21.12 In 2v2 our Bomber defuses an enemy bomb at our ally's hill unless the ally has a Bomber") {
        // 0: allied, the ally has no Bomber: ours clears it. 1: the ally has its own Bomber. 2: no alliance (seat 2 is an enemy).
        for (int scene = 0; scene < 3; ++scene) {
            sim::SimulationEngine sim;
            empty_field(sim);
            if (scene != 2) sim.form_alliance(0, 2);
            add_pile(sim, 30, 10, 200, 10);
            sim.grid_mut().place_bomb(12, 50, 1);        // an enemy bomb 8 tiles east of seat 2's hill (4,50)
            const auto bomber = sim.spawn_unit(0, sim::AntType::Bomber, {15, 45});
            for (int x : {6, 7}) sim.spawn_unit(0, sim::AntType::Worker, {x, 10});
            sim.spawn_unit(2, sim::AntType::Worker, {6, 46});
            if (scene == 1) sim.spawn_unit(2, sim::AntType::Bomber, {8, 44});
            sim.spawn_unit(1, sim::AntType::Worker, {50, 10});
            Rig rig(sim, 0, Level::Hard, meta_commander({{"bomb_perimeter", 0}, {"bomb_fight_reach", 0}, {"torch_lock", 0}}), 1, 1);
            bool defused = false;
            for (int i = 0; i < 60 && !defused; ++i) {
                rig.tick();
                for (const TileCoord t : specials_of(rig, bomber)) defused = defused || t == TileCoord{12, 50};
            }
            ASSERT_TRUE(defused == (scene == 0));
        }
    } TEST_END();
}
