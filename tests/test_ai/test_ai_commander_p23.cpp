// Phase 23 (#699): CommanderBot's zero-idle Combat Ants and offensive enemy-base mines (src/ants_ai/commander_meta.cpp).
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

std::unique_ptr<CommanderBot> p23_commander(std::initializer_list<std::pair<const char*, int64_t>> knobs) {
    auto p = CommanderParams::for_level(Level::Hard);
    std::string err;
    for (const auto& k : knobs) {
        if (!set_commander_param(p, k.first, k.second, err)) std::fprintf(stderr, "bad knob %s\n", err.c_str());
    }
    return std::make_unique<CommanderBot>(Level::Hard, CommanderStyle::Balanced, p);
}

bool holds_food(const sim::SimulationEngine& sim, uint32_t id) {
    const auto* s = snapshot_of(sim, id);
    return s && (s->is_holding || s->carried_points > 0);
}

// Our own bombs within `reach` tiles of a hill's queue row (the doorway every trip of that hill passes).
size_t door_bombs(const sim::SimulationEngine& sim, const HillInfo& hill, uint8_t owner, int32_t reach) {
    size_t n = 0;
    for (int32_t y = 0; y < 60; ++y)
        for (int32_t x = 0; x < 60; ++x) {
            const TileCoord t{x, y};
            if (!sim.grid().has_bomb_at(t) || sim.grid().get_cell(t).interactive_owner != owner) continue;
            if (std::any_of(hill.starts.begin(), hill.starts.end(), [&](TileCoord s) { return s.chebyshev_dist(t) <= reach; })) ++n;
        }
    return n;
}

}  // namespace

void run_commander_p23_tests() {
    TEST_CASE("Commander P23.1 Zero-idle and base-mine knobs have defaults, are set by name, and 0 plays Phase 22.1") {
        const auto p = CommanderParams::for_level(Level::Hard);
        ASSERT_TRUE(p.combat_harvest == 1 && p.combat_leash == 5 && p.combat_contest_radius == 6);
        ASSERT_TRUE(p.base_bomb == 1 && p.base_bomb_count == 2 && p.base_bomb_guard == 6 && p.base_bomb_reach == 40);
        size_t count = 0;
        const CommanderKnob* knobs = commander_knobs(count);
        std::set<std::string> names;
        for (size_t i = 0; i < count; ++i) names.insert(knobs[i].name);
        ASSERT_TRUE(names.size() == count);
        for (const char* name : {"combat_harvest", "combat_leash", "combat_contest_radius", "base_bomb", "base_bomb_count", "base_bomb_guard",
                                 "base_bomb_reach"})
            ASSERT_TRUE(names.count(name) == 1);
        auto q = p;
        std::string err;
        ASSERT_TRUE(set_commander_param(q, "combat_harvest", 2, err) && q.combat_harvest == 2);
        ASSERT_TRUE(!set_commander_param(q, "combat_harvest", 3, err));
        ASSERT_TRUE(set_commander_param(q, "base_bomb", 0, err) && q.base_bomb == 0);
        ASSERT_TRUE(!set_commander_param(q, "base_bomb", 3, err));
    } TEST_END();

    TEST_CASE("Commander P23.2 2v2: squad Combat Ants with no enemy on their leash carry food instead of waiting") {
        // A contested midfield pile (an enemy Worker works it 20 tiles from our Combat Ants), food beside our hill.
        // 0: combat_harvest 1 (default) in a 2v2. 1: combat_harvest 0 (Phase 22.1: the squad never harvests).
        // 2: a duel at the default 1 (duels keep Phase 22.1). 3: a duel at combat_harvest 2.
        for (int scene = 0; scene < 4; ++scene) {
            sim::SimulationEngine sim;
            empty_field(sim);
            const bool team = scene < 2;
            if (team) sim.form_alliance(0, 3);
            add_pile(sim, 12, 14, 400, 10);
            add_pile(sim, 28, 10, 400, 10);
            std::vector<uint32_t> fighters;
            for (int x : {9, 10}) fighters.push_back(sim.spawn_unit(0, sim::AntType::Combat, {x, 12}));
            sim.spawn_unit(0, sim::AntType::Worker, {7, 10});
            sim.spawn_unit(1, sim::AntType::Worker, {30, 12});
            const int64_t harvest = scene == 1 ? 0 : scene == 3 ? 2 : 1;
            Rig rig(sim, 0, Level::Hard, p23_commander({{"combat_harvest", harvest}, {"bomber_meta", 0}, {"torch_lock", 0}, {"thief_guard", 0}}), 1, 1);
            bool carried = false;
            for (int i = 0; i < 900 && !carried; ++i) {
                rig.tick();
                for (const auto f : fighters) carried = carried || holds_food(sim, f);
            }
            const auto& stats = rig.as<CommanderBot>().stats();
            const bool frees = scene == 0 || scene == 3;
            ASSERT_TRUE(carried == frees);
            ASSERT_TRUE(stats.combat_samples > 0);
            ASSERT_TRUE((stats.combat_carrying > 0) == frees);
        }
    } TEST_END();

    TEST_CASE("Commander P23.3 A harvesting Combat Ant peels off for an enemy carrier on its leash, not for one beyond it") {
        // Our Combat Ant walks to a contested pile. 0: an enemy Thief turns up 4 tiles from it (on the leash 5): it is struck.
        // 1: the same Thief 9 tiles away: the Combat Ant keeps harvesting.
        for (int scene = 0; scene < 2; ++scene) {
            sim::SimulationEngine sim;
            empty_field(sim);
            sim.form_alliance(0, 3);
            add_pile(sim, 28, 10, 400, 10);
            std::vector<uint32_t> fighters;
            for (int x : {9, 10}) fighters.push_back(sim.spawn_unit(0, sim::AntType::Combat, {x, 12}));
            sim.spawn_unit(0, sim::AntType::Worker, {7, 10});
            sim.spawn_unit(1, sim::AntType::Worker, {30, 12});
            Rig rig(sim, 0, Level::Hard, p23_commander({{"bomber_meta", 0}, {"torch_lock", 0}, {"thief_guard", 0}}), 1, 1);
            // Wait for the first Combat Ant to walk to the pile.
            uint32_t walker = 0;
            for (int i = 0; i < 400 && !walker; ++i) {
                rig.tick();
                for (const auto f : fighters) {
                    const auto* s = snapshot_of(sim, f);
                    if (s && s->state == sim::UnitState::Walking && s->tile_x > 12) walker = f;
                }
            }
            ASSERT_TRUE(walker != 0);
            const auto* w = snapshot_of(sim, walker);
            const int32_t off = scene == 0 ? 4 : 9;
            const auto thief = sim.spawn_unit(1, sim::AntType::Thief, {w->tile_x, std::min(w->tile_y + off, 59)});
            const size_t before = rig.proposed.size();
            bool struck = false;
            for (int i = 0; i < 30 && !struck; ++i) {
                rig.tick();
                const auto* t = snapshot_of(sim, thief);
                for (size_t k = before; k < rig.proposed.size(); ++k) {
                    const auto& c = rig.proposed[k].second;
                    struck = struck || (t && c.type == CommandType::GroupAttack && std::find(c.ants.begin(), c.ants.end(), walker) != c.ants.end());
                }
            }
            ASSERT_TRUE(struck == (scene == 0));
        }
    } TEST_END();

    TEST_CASE("Commander P23.4 2v2: a healthy Bomber mines an undefended enemy doorway once our perimeter is laid") {
        // The enemy (seat 1, hill (50,4)) works a pile south of its hill, so every trip passes the queue row. Our Bomber
        // stands 11 tiles from its hill. 0: default (2v2): mined. 1: base_bomb 0: never. 2: an enemy Combat Ant guards
        // the hill: never. 3: a duel at the default 1: never. 4: a duel at base_bomb 2: mined.
        for (int scene = 0; scene < 5; ++scene) {
            sim::SimulationEngine sim;
            empty_field(sim);
            const bool team = scene < 3;
            if (team) sim.form_alliance(0, 3);
            add_pile(sim, 12, 14, 400, 10);
            add_pile(sim, 50, 24, 400, 10);
            const auto bomber = sim.spawn_unit(0, sim::AntType::Bomber, {40, 10});
            std::vector<uint32_t> ours{bomber};
            for (int x : {6, 7}) ours.push_back(sim.spawn_unit(0, sim::AntType::Worker, {x, 10}));
            sim.spawn_unit(1, sim::AntType::Worker, {50, 18});
            sim.spawn_unit(1, sim::AntType::Worker, {51, 20});
            if (scene == 2) sim.spawn_unit(1, sim::AntType::Combat, {48, 8});
            const int64_t base = scene == 1 ? 0 : scene == 4 ? 2 : 1;
            Rig rig(sim, 0, Level::Hard, p23_commander({{"base_bomb", base}, {"bomb_perimeter", 0}, {"torch_lock", 0}, {"thief_guard", 0},
                                                        {"combat_harvest", 0}}), 1, 1);
            const auto& their = rig.map().hill(1);
            rig.run(700);
            const auto& stats = rig.as<CommanderBot>().stats();
            const bool mined = scene == 0 || scene == 4;
            const size_t laid = door_bombs(sim, their, 0, 3);
            ASSERT_TRUE((laid > 0) == mined);
            ASSERT_TRUE((stats.base_bombs > 0) == mined);
            ASSERT_TRUE(laid <= 2);
            // No mine of ours on their mound or on our own side, and no ant of ours set one off.
            for (const auto id : ours) {
                const auto* s = snapshot_of(sim, id);
                ASSERT_TRUE(s != nullptr && s->hp == 10);
            }
        }
    } TEST_END();

    TEST_CASE("Commander P23.5 A Bomber on its way to an enemy doorway turns home when an enemy Combat Ant closes in") {
        sim::SimulationEngine sim;
        empty_field(sim);
        sim.form_alliance(0, 3);
        add_pile(sim, 12, 14, 400, 10);
        add_pile(sim, 50, 24, 400, 10);
        const auto bomber = sim.spawn_unit(0, sim::AntType::Bomber, {30, 10});
        for (int x : {6, 7}) sim.spawn_unit(0, sim::AntType::Worker, {x, 10});
        sim.spawn_unit(1, sim::AntType::Worker, {50, 18});
        Rig rig(sim, 0, Level::Hard, p23_commander({{"bomb_perimeter", 0}, {"torch_lock", 0}, {"thief_guard", 0}, {"combat_harvest", 0}}), 1, 1);
        const auto& their = rig.map().hill(1);
        // Wait until the Bomber is sent to their door.
        bool sent = false;
        for (int i = 0; i < 200 && !sent; ++i) {
            rig.tick();
            for (const auto& e : rig.proposed) {
                const auto& c = e.second;
                sent = sent || (c.type == CommandType::GroupSpecial && c.ants == std::vector<uint32_t>{bomber} &&
                    std::any_of(their.starts.begin(), their.starts.end(), [&](TileCoord s) { return s.chebyshev_dist({c.tile_x, c.tile_y}) <= 3; }));
            }
        }
        ASSERT_TRUE(sent);
        rig.run(10);
        const auto* b = snapshot_of(sim, bomber);
        ASSERT_TRUE(b != nullptr);
        // An enemy Combat Ant turns up 3 tiles from the walking Bomber.
        sim.spawn_unit(1, sim::AntType::Combat, {std::min(b->tile_x + 3, 59), b->tile_y});
        const size_t before = rig.proposed.size();
        bool home = false;
        for (int i = 0; i < 30 && !home; ++i) {
            rig.tick();
            for (size_t k = before; k < rig.proposed.size(); ++k) {
                const auto& c = rig.proposed[k].second;
                home = home || (c.type == CommandType::GroupMove && c.ants == std::vector<uint32_t>{bomber} &&
                    TileCoord{c.tile_x, c.tile_y}.chebyshev_dist(rig.map().hill(0).entrance) <= 4);
            }
        }
        ASSERT_TRUE(home);
        ASSERT_TRUE(rig.as<CommanderBot>().stats().base_bomb_aborts == 1);
    } TEST_END();
}
