#include "ants_sim/sim_engine.hpp"
#include "ants_ai/bot_controller.hpp"
#include "ants_assets/lvl_parser.hpp"

#include <cstdio>
#include <cstdlib>

using namespace ants::sim;

static void require(bool ok, const char* message) {
    if (!ok) {
        std::fprintf(stderr, "%s\n", message);
        std::exit(1);
    }
}

static TileCoord location(const SimulationEngine& sim, uint32_t id) {
    for (const auto& ant : sim.get_ant_snapshots())
        if (ant.id == id) return {ant.tile_x, ant.tile_y};
    return {-1, -1};
}

int main() {
    ants::assets::LevelData level;
    require(level.load_from_file("assets/maps/GRANDCANYON.LVL"), "load Grand Canyon");
    SimulationEngine a, b;
    a.init(level, 42u);
    b.init(level, 42u);
    require(a.grid().canyon() && a.tile_elevation({16, 7}) == 720 && a.tile_elevation({21, 7}) == 0,
            "rim and floor");
    require(a.grid().platforms()[0].docked() && !a.grid().platforms()[1].docked(), "staggered phases");
    const auto rider = a.spawn_unit(0, AntType::Worker, {16, 8});
    require(b.spawn_unit(0, AntType::Worker, {16, 8}) == rider, "matching rider");
    for (auto* sim : {&a, &b}) sim->issue_move_order(rider, {18, 8});
    for (int tick = 1; tick <= 384; ++tick) {
        a.tick();
        b.tick();
        require(a.state_hash() == b.state_hash(), "lockstep state mismatch");
        const auto& p = a.grid().platforms()[0];
        require(a.has_lunchbox_at({p.col() + 1, 7}), "moving cargo lost");
        if (tick >= 79 && tick <= 192)
            require(location(a, rider) == TileCoord{p.col() + 1, 8}, "boarding or carry failed");
        if (tick == 136) {
            require(!p.docked() && p.x256 == 5248, "midpoint");
            SimulationEngine predicted(a);
            predicted.tick();
            require(predicted.state_hash() != a.state_hash(), "prediction shared simulation state");
            b = a;
        }
        if (tick == 192) {
            require(p.docked() && p.col() == 24, "east dock");
            for (auto* sim : {&a, &b}) sim->issue_move_order(rider, {28, 8});
        }
    }
    require(location(a, rider) == TileCoord{28, 8}, "disembarking");
    require(a.grid().platforms()[0].col() == 17, "return to west");
    a.init(level, 42u);
    const auto late = a.spawn_unit(0, AntType::Worker, {16, 8});
    for (int tick = 0; tick < 79; ++tick) a.tick();
    a.issue_move_order(late, {18, 8});
    for (int tick = 0; tick < 65; ++tick) {
        a.tick();
        const auto at = location(a, late);
        require(at.x <= 16 && a.tile_elevation(at) == 720, "late boarding crossed empty air");
    }
    a.init(level, 42u);
    const auto center = a.grid().platforms()[1];
    const auto forager = a.spawn_unit(0, AntType::Worker, {center.col() + 1, center.row + 1});
    a.issue_move_order(forager, {center.col() + 1, center.row});
    bool harvested = false;
    for (int tick = 0; tick < 80; ++tick) {
        a.tick();
        for (const auto& ant : a.get_ant_snapshots())
            if (ant.id == forager && ant.carried_points == 100) harvested = true;
    }
    require(harvested, "center cargo harvest in transit");
    for (const auto origin : {TileCoord{17, 7}, TileCoord{16, 8}, TileCoord{20, 17}}) {
        a.init(level, 42u);
        const auto attacker = a.spawn_unit(0, AntType::Worker, origin);
        const auto victim = a.spawn_unit(1, AntType::Combat, {origin.x, origin.y + 1});
        a.set_unit_hp_for_scenario(victim, 6);
        a.execute_melee_attack(attacker, victim);
        bool fell = false;
        for (int tick = 0; tick < 120; ++tick) {
            a.tick();
            for (const auto& ant : a.get_ant_snapshots())
                if (ant.id == victim && ant.flight_drop_elev == 720) fell = true;
        }
        require(fell && location(a, victim).x == -1, "deck or cliff knock-off");
    }
    {
        struct Sink final : CommandSink {
            explicit Sink(SimulationEngine& engine) : sim(engine) {}
            SimulationEngine& sim;
            CommandResult submit(const Command& c) override { return sim.apply_command(c); }
        };
        a.init(level, 123u);
        Sink sink(a);
        ants::ai::BotController bots(a, 123u);
        std::string error;
        for (uint8_t seat = 0; seat < 4; ++seat)
            require(bots.add(ants::ai::BotSpec{seat}, sink, error), "seat bot");
        for (int tick = 0; tick < 1200; ++tick) {
            a.tick();
            bots.on_tick(a);
            for (const auto& ant : a.get_ant_snapshots())
                require(a.grid().in_bounds(ant.tile_x, ant.tile_y), "bot outside canyon");
        }
        for (uint8_t seat = 0; seat < 4; ++seat)
            require(bots.stats(seat).released > 0, "bot issued no commands");
    }
    a.init_test_world(44, 36, 42u, 600000u);
    require(!a.grid().canyon() && !a.has_elevation(), "platforms leaked to flat map");
}
