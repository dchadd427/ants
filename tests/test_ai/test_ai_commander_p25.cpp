// Phase 25 (#711): CommanderBot keeps hole rings alive (src/ants_ai/commander_ring.cpp): our own hole ring and a shut
// enemy-hill lock are put out and lit again fresh before a wall burns out, and in 2v2 our Fire Ant keeps the ally's
// hole ring while the ally has no Fire Ant near it.
#include <algorithm>
#include <array>
#include <cstdio>
#include <cstdlib>
#include <set>
#include <string>
#include <vector>

#include "ai_test.hpp"
#include "b41_helpers.hpp"
#include "ants_ai/commander_bot.hpp"
#include "ants_ai/tactics.hpp"

using namespace ai_test;
using namespace ants;
using namespace ants::ai;
using namespace b41;

namespace {

std::unique_ptr<CommanderBot> p25_commander(std::initializer_list<std::pair<const char*, int64_t>> knobs) {
    auto p = CommanderParams::for_level(Level::Hard);
    std::string err;
    for (const auto& k : knobs) {
        if (!set_commander_param(p, k.first, k.second, err)) std::fprintf(stderr, "bad knob %s\n", err.c_str());
    }
    return std::make_unique<CommanderBot>(Level::Hard, CommanderStyle::Balanced, p);
}

// The specialist plays that could also take the Fire Ant stay off: only the ring plays act. No theft happens in
// these scenes, so ring_thefts is 0 (the rings are kept from the start) unless a test says otherwise.
std::unique_ptr<CommanderBot> ringer(int64_t keep, int64_t ally, int64_t thefts = 0) {
    return p25_commander({{"ring_keep", keep}, {"ally_ring", ally}, {"ring_thefts", thefts}, {"bomber_meta", 0}, {"torch_lock", 0},
                          {"thief_guard", 0}});
}

// What one wall did over a run: the first tick it was out (a put-out before its timer ran down, or the burn-out),
// the longest stretch it stood out, and the life of the wall standing at the end.
struct WallLog {
    uint64_t first_out{}, longest_out{}, out_since{};
    uint32_t life{};
    void sample(const sim::SimulationEngine& sim, TileCoord t) {
        const uint64_t now = sim.current_tick();
        life = sim.grid().get_fire_timer(t);
        if (!sim.grid().has_fire_at(t)) {
            if (!out_since) out_since = now;
            if (!first_out) first_out = now;
            longest_out = std::max(longest_out, now - out_since + 1);
        } else {
            out_since = 0;
        }
    }
};

// Our own hole ring (seat 0's hill at (4, 4)) burns, one wall with `dying` ticks left, two with 6000. A Fire Ant
// harvests near the hill; a Worker banks from a pile beside it.
struct HomeScene {
    sim::SimulationEngine sim;
    uint32_t torch{}, worker{};
    std::array<TileCoord, 3> ring{};
    HomeScene(bool team, uint32_t dying, bool intruder = false) {
        empty_field(sim);
        if (team) sim.form_alliance(0, 2);
        add_pile(sim, 14, 12, 200, 10);
        torch = sim.spawn_unit(0, sim::AntType::Fire, {13, 9});
        worker = sim.spawn_unit(0, sim::AntType::Worker, {12, 10});
        sim.spawn_unit(1, sim::AntType::Worker, {48, 30});
        if (team) sim.spawn_unit(2, sim::AntType::Worker, {10, 46});
        // An enemy ant waits right by the dying wall: a put-out would open the hole to it.
        if (intruder) sim.spawn_unit(1, sim::AntType::Worker, {11, 5});
        const MapInfo map(sim);
        ring = east_tiles(map.hill(0));
        for (size_t i = 0; i < ring.size(); ++i) sim.set_fire_at(ring[i], i == 0 ? dying : 6000u);
    }
};

}  // namespace

void run_commander_p25_tests() {
    TEST_CASE("Commander P25.1 Hole-ring knobs have defaults, are set by name and are bounded") {
        const auto p = CommanderParams::for_level(Level::Hard);
        ASSERT_TRUE(p.ring_keep == 1 && p.ring_refresh_ticks == 600 && p.ring_clear == 4 && p.ally_ring == 1 && p.ally_ring_far == 12);
        size_t count = 0;
        const CommanderKnob* knobs = commander_knobs(count);
        std::set<std::string> names;
        for (size_t i = 0; i < count; ++i) names.insert(knobs[i].name);
        ASSERT_TRUE(names.size() == count);
        ASSERT_TRUE(p.ring_lock == 1 && p.ring_thefts == 4);
        for (const char* k : {"ring_keep", "ring_refresh_ticks", "ring_clear", "ring_lock", "ring_thefts", "ally_ring", "ally_ring_far"})
            ASSERT_TRUE(names.count(k) == 1);
        auto q = p;
        std::string err;
        ASSERT_TRUE(set_commander_param(q, "ring_keep", 0, err) && q.ring_keep == 0);
        ASSERT_TRUE(set_commander_param(q, "ring_keep", 2, err) && !set_commander_param(q, "ring_keep", 3, err));
        ASSERT_TRUE(set_commander_param(q, "ring_refresh_ticks", 3000, err) && !set_commander_param(q, "ring_refresh_ticks", 3001, err));
        ASSERT_TRUE(set_commander_param(q, "ring_clear", 20, err) && !set_commander_param(q, "ring_clear", 21, err));
        ASSERT_TRUE(set_commander_param(q, "ally_ring", 0, err) && !set_commander_param(q, "ally_ring", 2, err));
        ASSERT_TRUE(set_commander_param(q, "ally_ring_far", 60, err) && !set_commander_param(q, "ally_ring_far", 61, err));
        ASSERT_TRUE(set_commander_param(q, "ring_lock", 2, err) && !set_commander_param(q, "ring_lock", 3, err));
        ASSERT_TRUE(set_commander_param(q, "ring_thefts", 20, err) && !set_commander_param(q, "ring_thefts", 21, err));
    } TEST_END();

    TEST_CASE("Commander P25.2 A dying wall of our own hole ring is put out and lit again before it burns out") {
        // 0: ring_keep 1 in 2v2: the Fire Ant walks over, puts the 900-tick wall out once it has 600 left and lights it
        // again at once: the wall is never out for more than a moment and a fresh one replaces it long before tick 900.
        // The Worker banks all along: the ring never shuts our own doorway. 1: ring_keep 0 (Phase 24.1): the wall burns
        // out at tick 900 and stays out until repair() walks the Fire Ant back to it.
        for (int scene = 0; scene < 2; ++scene) {
            HomeScene s(true, 900);
            Rig rig(s.sim, 0, Level::Hard, ringer(scene == 0 ? 1 : 0, 0), 1, 1);
            WallLog log;
            for (int i = 0; i < 1400; ++i) {
                rig.tick();
                log.sample(s.sim, s.ring[0]);
            }
            const auto& stats = rig.as<CommanderBot>().stats();
            ASSERT_TRUE(s.sim.get_player_score(0) > 0);
            if (scene == 0) {
                ASSERT_TRUE(stats.ring_refreshes > 0 && stats.ring_lights > 0);
                ASSERT_TRUE(log.first_out > 0 && log.first_out < 899);
                ASSERT_TRUE(log.longest_out <= 60 && log.life > 2000);
                for (const TileCoord t : s.ring) ASSERT_TRUE(s.sim.grid().has_fire_at(t));
            } else {
                ASSERT_TRUE(stats.ring_refreshes == 0 && stats.ring_lights == 0);
                ASSERT_TRUE(log.first_out >= 899);
            }
        }
    } TEST_END();

    TEST_CASE("Commander P25.3 No put-out with an enemy ant beside the wall, and none in a duel at ring_keep 1") {
        // 0: an enemy Worker stands two tiles off the dying wall: the Fire Ant does not open the hole to it.
        // 1: a duel: ring_keep 1 is 2v2 only, and it proposes exactly what ring_keep 0 does. 2: ring_keep 2 in a duel acts.
        {
            HomeScene s(true, 900, true);
            Rig rig(s.sim, 0, Level::Hard, ringer(1, 0), 1, 1);
            rig.run(800);
            ASSERT_TRUE(rig.as<CommanderBot>().stats().ring_refreshes == 0);
        }
        std::vector<std::vector<std::pair<uint64_t, Command>>> runs;
        for (const int64_t keep : {0, 1}) {
            HomeScene s(false, 900);
            Rig rig(s.sim, 0, Level::Hard, ringer(keep, 0), 1, 1);
            rig.run(1200);
            ASSERT_TRUE(rig.as<CommanderBot>().stats().ring_refreshes == 0);
            runs.push_back(rig.proposed);
        }
        ASSERT_TRUE(!runs[0].empty() && runs[0] == runs[1]);
        HomeScene s(false, 900);
        Rig rig(s.sim, 0, Level::Hard, ringer(2, 0), 1, 1);
        rig.run(1200);
        ASSERT_TRUE(rig.as<CommanderBot>().stats().ring_refreshes > 0);
    } TEST_END();

    TEST_CASE("Commander P25.7 Hole rings wait for ring_thefts thefts: an unrobbed hole keeps its burn-out bait") {
        // The P25.2 own-ring scene and the P25.5 ally-ring scene with ring_thefts 2 (the default is 4) and no theft: no wall
        // is put out early, the ally's ring is not planned. A gap in a hole nobody robs lures enemy Thieves into
        // thief_guard, and their Thief hats feed our raids.
        {
            HomeScene s(true, 900);
            Rig rig(s.sim, 0, Level::Hard, ringer(1, 1, 2), 1, 1);
            rig.run(1400);
            ASSERT_TRUE(rig.as<CommanderBot>().stats().ring_refreshes == 0);
        }
        sim::SimulationEngine sim;
        empty_field(sim);
        sim.form_alliance(0, 2);
        add_pile(sim, 14, 16, 200, 10);
        sim.spawn_unit(0, sim::AntType::Fire, {12, 20});
        sim.spawn_unit(0, sim::AntType::Worker, {12, 14});
        sim.spawn_unit(1, sim::AntType::Worker, {48, 30});
        sim.spawn_unit(2, sim::AntType::Worker, {14, 44});
        const MapInfo map(sim);
        sim.set_fire_at(east_tiles(map.hill(2))[0], 6000);
        Rig rig(sim, 0, Level::Hard, ringer(1, 1, 2), 1, 1);
        rig.run(1500);
        ASSERT_TRUE(rig.as<CommanderBot>().stats().ally_ring_plans == 0);
    } TEST_END();

    TEST_CASE("Commander P25.4 A shut enemy-hill lock is refreshed before its first wall goes out") {
        // Phase 24.1's lock scene (P24.8): the enemy hill's r=1 ring burns, its shortest wall with 900 ticks left. With
        // ring_lock 2 (a duel) the Fire Ant standing by puts that wall out once it has 600 left and lights it again: a
        // fresh wall stands before tick 900 and the hole is never open for more than a moment. ring_lock 0 waits for
        // the burn-out (Phase 24.1).
        for (int scene = 0; scene < 2; ++scene) {
            sim::SimulationEngine sim;
            empty_field(sim);
            add_pile(sim, 10, 30, 200, 10);
            sim.spawn_unit(0, sim::AntType::Fire, {8, 12});
            sim.spawn_unit(0, sim::AntType::Worker, {6, 10});
            sim.spawn_unit(1, sim::AntType::Worker, {50, 30});
            const MapInfo before(sim);
            const auto& starts = before.hill(1).starts;
            const auto gap = [&](TileCoord t) {
                int32_t d = 1 << 20;
                for (const TileCoord st : starts) d = std::min(d, st.chebyshev_dist(t));
                return d;
            };
            const auto open = MapInfo::walkable_mask(sim.grid(), 1);
            TileCoord shortest{-1, -1};
            for (int y = 0; y < 60; ++y)
                for (int x = 0; x < 60; ++x) {
                    const TileCoord t{x, y};
                    if (gap(t) != 1 || !open[static_cast<size_t>(y) * 60 + static_cast<size_t>(x)]) continue;
                    if (shortest.x < 0) shortest = t;
                    sim.set_fire_at(t, t == shortest ? 900u : 6000u);
                }
            Rig rig(sim, 0, Level::Hard,
                    p25_commander({{"ring_lock", scene == 0 ? 2 : 0}, {"torch_window_ticks", 0}, {"bomber_meta", 0}, {"thief_guard", 0}}), 1, 1);
            WallLog log;
            for (int i = 0; i < 1300; ++i) {
                rig.tick();
                log.sample(sim, shortest);
            }
            const auto& stats = rig.as<CommanderBot>().stats();
            if (scene == 0) {
                ASSERT_TRUE(stats.ring_refreshes > 0);
                ASSERT_TRUE(log.first_out > 0 && log.first_out < 899);
                ASSERT_TRUE(log.longest_out <= 60 && log.life > 2000);
            } else {
                ASSERT_TRUE(stats.ring_refreshes == 0);
                ASSERT_TRUE(log.first_out >= 899);
            }
        }
    } TEST_END();

    TEST_CASE("Commander P25.5 In 2v2 our Fire Ant fires in the ally's hole when the ally has no Fire Ant near it") {
        // The ally's hill (seat 2, at (4, 50)): one wall of its hole ring burns, two are open, and seat 2 plays no
        // Fire Ant. 0: ally_ring 1: our Fire Ant walks over and lights the two open walls. 1: an ally Fire Ant stands
        // beside that hill: it is the ally's job, ours stays home. 2: ally_ring 0 (Phase 24.1): nobody goes.
        for (int scene = 0; scene < 3; ++scene) {
            sim::SimulationEngine sim;
            empty_field(sim);
            sim.form_alliance(0, 2);
            add_pile(sim, 14, 16, 200, 10);
            sim.spawn_unit(0, sim::AntType::Fire, {12, 20});
            sim.spawn_unit(0, sim::AntType::Worker, {12, 14});
            sim.spawn_unit(1, sim::AntType::Worker, {48, 30});
            sim.spawn_unit(2, sim::AntType::Worker, {14, 44});
            if (scene == 1) sim.spawn_unit(2, sim::AntType::Fire, {12, 50});
            const MapInfo map(sim);
            const auto ring = east_tiles(map.hill(2));
            sim.set_fire_at(ring[0], 6000);
            Rig rig(sim, 0, Level::Hard, ringer(1, scene == 2 ? 0 : 1), 1, 1);
            bool all_lit = false;
            for (int i = 0; i < 1500 && !all_lit; ++i) {
                rig.tick();
                all_lit = std::all_of(ring.begin(), ring.end(), [&](TileCoord t) { return sim.grid().has_fire_at(t); });
            }
            const auto& stats = rig.as<CommanderBot>().stats();
            if (scene == 0) {
                ASSERT_TRUE(all_lit);
                ASSERT_TRUE(stats.ally_ring_plans > 0 && stats.ring_lights >= 2);
            } else {
                ASSERT_TRUE(!all_lit);
                ASSERT_TRUE(stats.ally_ring_plans == 0 && stats.ring_lights == 0);
            }
        }
    } TEST_END();

    TEST_CASE("Commander P25.6 ring_keep 0 and ally_ring 0 play Phase 24.1 bit for bit") {
        // The 2v2 own-ring scene and the ally-ring scene: all seven Phase 25 knobs at 0 never puts a wall out, never lights a
        // ring wall of its own accord and never plans the ally's ring. (The arena checks the hashes of whole matches.)
        HomeScene s(true, 900);
        Rig rig(s.sim, 0, Level::Hard, p25_commander({{"ring_keep", 0}, {"ring_refresh_ticks", 0}, {"ring_clear", 0}, {"ring_lock", 0}, {"ring_thefts", 0},
                                                      {"ally_ring", 0}, {"ally_ring_far", 0}}), 1, 1);
        rig.run(1400);
        const auto& stats = rig.as<CommanderBot>().stats();
        ASSERT_TRUE(stats.ring_refreshes == 0 && stats.ring_lights == 0 && stats.ally_ring_plans == 0);
        for (const auto& sent : rig.proposed) {
            const auto& c = sent.second;
            // No order ever named a ring wall while it burned (a put-out).
            if (c.type != CommandType::GroupSpecial) continue;
            ASSERT_TRUE(!(TileCoord{c.tile_x, c.tile_y} == s.ring[0] && sent.first < 899));
        }
    } TEST_END();

    TEST_CASE("Commander P25.8 A Fire Ant standing on an open wall of the ally's ring steps aside and lights all three") {
        // Seat 2 (south) keeps seat 0's hill (north). Its Fire Ant stands on ring[1], which is open with ring[0] and
        // ring[2] (both burned once, so the ally's ring is wanted, then out): no order may name the tile it stands on,
        // so it must step off to the outer side instead of waiting on it for ever. All three walls end up lit.
        sim::SimulationEngine sim;
        empty_field(sim);
        sim.form_alliance(0, 2);
        add_pile(sim, 12, 46, 200, 10);
        const MapInfo map(sim);
        const auto ring = east_tiles(map.hill(0));
        sim.spawn_unit(2, sim::AntType::Fire, {ring[1].x, ring[1].y});
        sim.spawn_unit(2, sim::AntType::Worker, {10, 48});
        sim.spawn_unit(1, sim::AntType::Worker, {48, 30});
        sim.spawn_unit(0, sim::AntType::Worker, {14, 12});
        sim.set_fire_at(ring[0], 6000);
        sim.set_fire_at(ring[2], 6000);
        Rig rig(sim, 2, Level::Hard, ringer(1, 1), 1, 1);
        rig.run(40);
        sim.grid_mut().clear_firewall(static_cast<uint32_t>(ring[0].x), static_cast<uint32_t>(ring[0].y));
        sim.grid_mut().clear_firewall(static_cast<uint32_t>(ring[2].x), static_cast<uint32_t>(ring[2].y));
        bool all_lit = false;
        for (int i = 0; i < 1500 && !all_lit; ++i) {
            rig.tick();
            all_lit = std::all_of(ring.begin(), ring.end(), [&](TileCoord t) { return sim.grid().has_fire_at(t); });
        }
        ASSERT_TRUE(all_lit);
        ASSERT_TRUE(rig.as<CommanderBot>().stats().ring_lights >= 3);
    } TEST_END();

    TEST_CASE("Commander P25.9 A put-out is only ordered from a cardinal neighbour of the wall") {
        // Our own ring, ring[0] dying. 0: the Fire Ant starts diagonal to it (outer side); 1: it starts on the wall tile
        // itself. Either way the put-out order leaves only once it stands cardinally beside the wall: it walks to an
        // outer tile first, instead of casting at once (diagonal) or never leaving the burning tile (on it).
        for (int scene = 0; scene < 2; ++scene) {
            sim::SimulationEngine sim;
            empty_field(sim);
            sim.form_alliance(0, 2);
            add_pile(sim, 14, 12, 200, 10);
            const MapInfo map(sim);
            const auto ring = east_tiles(map.hill(0));
            const uint32_t torch = sim.spawn_unit(0, sim::AntType::Fire, scene == 0 ? TileCoord{ring[0].x + 1, ring[0].y - 1} : ring[0]);
            sim.spawn_unit(0, sim::AntType::Worker, {12, 10});
            sim.spawn_unit(1, sim::AntType::Worker, {48, 30});
            sim.spawn_unit(2, sim::AntType::Worker, {10, 46});
            for (size_t i = 0; i < ring.size(); ++i) sim.set_fire_at(ring[i], i == 0 ? 500u : 6000u);
            Rig rig(sim, 0, Level::Hard, ringer(1, 0), 1, 1);
            size_t seen = 0;
            int puts = 0;
            for (int i = 0; i < 400; ++i) {
                rig.tick();
                for (; seen < rig.sent.size(); ++seen) {
                    const Command& c = rig.sent[seen].second;
                    if (c.type != CommandType::GroupSpecial || TileCoord{c.tile_x, c.tile_y} != ring[0] || !sim.grid().has_fire_at(ring[0])) continue;
                    const TileCoord at = sim.get_unit(torch).pos;
                    ASSERT_TRUE(std::abs(at.x - ring[0].x) + std::abs(at.y - ring[0].y) == 1);
                    ++puts;
                }
            }
            ASSERT_TRUE(puts > 0 && rig.as<CommanderBot>().stats().ring_refreshes > 0);
        }
    } TEST_END();

    TEST_CASE("Commander P25.10 A freshly lit wall is never put out again, even at the longest ring_refresh_ticks") {
        // ring_refresh_ticks is bounded at 3000, but the guard holds on its own: forced to 3600 here, walls of 3590 ticks
        // (just lit) are left alone, while walls of 3000 (a fifth of their life gone) are refreshed.
        for (int scene = 0; scene < 2; ++scene) {
            HomeScene s(true, 900);
            for (const TileCoord t : s.ring) s.sim.set_fire_at(t, scene == 0 ? 3590u : 3000u);
            auto p = CommanderParams::for_level(Level::Hard);
            for (const auto& k : std::initializer_list<std::pair<const char*, int64_t>>{{"ring_keep", 1}, {"ally_ring", 0}, {"ring_thefts", 0},
                                                                                         {"bomber_meta", 0}, {"torch_lock", 0}, {"thief_guard", 0}}) {
                std::string err;
                ASSERT_TRUE(set_commander_param(p, k.first, k.second, err));
            }
            p.ring_refresh_ticks = 3600;
            s.sim.get_unit(s.torch).set_tile_pos(s.ring[0].x + 1, s.ring[0].y);   // beside the first wall: nothing but the guard holds it back
            Rig rig(s.sim, 0, Level::Hard, std::make_unique<CommanderBot>(Level::Hard, CommanderStyle::Balanced, p), 1, 1);
            rig.run(scene == 0 ? 100u : 300u);   // the first 120 ticks of a wall's life are the guarded ones
            const uint64_t refreshes = rig.as<CommanderBot>().stats().ring_refreshes;
            ASSERT_TRUE(scene == 0 ? refreshes == 0 : refreshes > 0);
        }
    } TEST_END();
}
