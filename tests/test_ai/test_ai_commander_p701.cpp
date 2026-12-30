// Issue #701: CommanderBot's behavior-preserving cleanup. The retired switches and the open-ground 2v2 assist they
// used to turn on (Phase 20's Commander 24, 25 and 27 pinned team_assist=1; that play is gone).
#include <set>
#include <string>

#include "ai_test.hpp"
#include "b41_helpers.hpp"
#include "ants_ai/commander_bot.hpp"

using namespace ai_test;
using namespace ants;
using namespace ants::ai;
using namespace b41;

void run_commander_p701_tests() {
    TEST_CASE("Commander P701.1 Retired switches are gone from the knobs and accepted only at their old default") {
        size_t count = 0;
        const CommanderKnob* knobs = commander_knobs(count);
        std::set<std::string> names;
        for (size_t i = 0; i < count; ++i) names.insert(knobs[i].name);
        size_t retired_count = 0;
        const char* const* retired = commander_retired_knobs(retired_count);
        ASSERT_TRUE(retired_count == 4);
        std::set<std::string> gone;
        for (size_t i = 0; i < retired_count; ++i) gone.insert(retired[i]);
        for (const char* name : {"cheerio_reserve", "team_control", "team_assist", "team_rally"}) {
            ASSERT_TRUE(gone.count(name) == 1);
            ASSERT_TRUE(names.count(name) == 0);
            auto p = CommanderParams::for_level(Level::Hard);
            std::string err;
            ASSERT_TRUE(set_commander_param(p, name, 0, err));
            ASSERT_TRUE(!set_commander_param(p, name, 1, err) && err.find("#701") != std::string::npos);
        }
    } TEST_END();

    TEST_CASE("Commander P701.2 Open-ground 2v2 Workers leave an ally's melee to the ally") {
        // Phase 20's Commander 24 scene: our Worker and Combat Ant 7 tiles from an ally Worker beside two enemy Workers.
        sim::SimulationEngine sim;
        empty_field(sim);
        sim.form_alliance(0, 2);
        add_pile(sim, 15, 15, 20, 10);
        sim.spawn_unit(0, sim::AntType::Worker, {12, 10});
        sim.spawn_unit(0, sim::AntType::Combat, {13, 10});
        sim.spawn_unit(0, sim::AntType::Worker, {35, 10});
        sim.spawn_unit(2, sim::AntType::Worker, {18, 10});
        sim.spawn_unit(1, sim::AntType::Worker, {20, 10});
        sim.spawn_unit(3, sim::AntType::Worker, {21, 11});
        Rig rig(sim, 0, Level::Hard, std::make_unique<CommanderBot>(Level::Hard), 1, 1);
        rig.tick();
        for (const auto& sent : rig.proposed) {
            const auto& order = sent.second;
            ASSERT_TRUE(!(order.type == CommandType::GroupAttack && order.ants.size() == 2 && order.tile_x == 20 && order.tile_y == 10));
        }
    } TEST_END();
}
