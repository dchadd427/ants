#include "ants_sim/canyon_rim.hpp"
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
    // The visual contour can round both sides of a step, but never
    // recategorise a tile centre or open a gap across a dock.
    constexpr int steps = canyon_rim::kSteps;
    for (int side = 0; side < 2; ++side) {
        for (int row = 0; row < 36; ++row) {
            const float edge = static_cast<float>(MovingPlatform::bank(row));
            const float x = canyon_rim::extent(row * steps + steps / 2, side);
            require(x > edge - 0.5f && x < edge + 0.5f, "rim crossed a tile centre");
        }
        for (std::size_t lane = 0; lane < 3u; ++lane) {
            const int start = MovingPlatform::at(lane, 0).row * steps;
            for (int j = 0; j <= MovingPlatform::depth * steps; ++j)
                require(canyon_rim::extent(start + j, side) == 17.0f, "dock not flush");
        }
        const float bend = canyon_rim::extent(3 * steps, side);
        require(bend > 14.5f && bend < 15.5f, "rim still stepped");
        // Rows 11..13 climb one tile per row. A straight diagonal advances
        // 0.5 tile across the middle half of row 12. A square step jumps
        // a full tile across the middle quarter of either transition.
        const auto rim = [side](int sample) { return canyon_rim::extent(sample, side); };
        require(rim(12 * steps + 3 * steps / 4) - rim(12 * steps + steps / 4) < 0.30f,
                "diagonal lost its tile shoulder");
        for (int row : {12, 13}) {
            const float rise = rim(row * steps + steps / 8) - rim(row * steps - steps / 8);
            require(rise > 0.35f && rise < 0.85f, "diagonal fillet too flat or abrupt");
        }
    }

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
    for (auto* sim : {&a, &b}) sim->issue_move_order(rider, {18, 9});
    for (int tick = 1; tick <= 384; ++tick) {
        a.tick();
        b.tick();
        require(a.state_hash() == b.state_hash(), "lockstep state mismatch");
        const auto& p = a.grid().platforms()[0];
        require(a.grid().get_cell(static_cast<uint32_t>(p.col() + 2), 8u).interactive_id == 390u,
                "centerpiece pizza lost");
        if (tick >= 79 && tick <= 192)
            require(location(a, rider) == TileCoord{p.col() + 1, 9}, "boarding or carry failed");
        if (tick == 136) {
            require(!p.docked() && p.x256 == 5120, "midpoint");
            SimulationEngine predicted(a);
            predicted.tick();
            require(predicted.state_hash() != a.state_hash(), "prediction shared simulation state");
            b = a;
        }
        if (tick == 192) {
            require(p.docked() && p.col() == 23, "east dock");
            for (auto* sim : {&a, &b}) sim->issue_move_order(rider, {28, 8});
        }
    }
    require(location(a, rider) == TileCoord{28, 8}, "disembarking");
    require(a.grid().platforms()[0].col() == 17, "return to west");
    a.init(level, 42u);
    const auto late = a.spawn_unit(0, AntType::Worker, {16, 8});
    for (int tick = 0; tick < 79; ++tick) a.tick();
    a.issue_move_order(late, {18, 9});
    for (int tick = 0; tick < 65; ++tick) {
        a.tick();
        const auto at = location(a, late);
        require(at.x <= 16 && a.tile_elevation(at) == 720, "late boarding crossed empty air");
    }
    a.init(level, 42u);
    const auto center = a.grid().platforms()[1];
    const auto forager = a.spawn_unit(0, AntType::Worker, {center.col(), center.row + 2});
    a.issue_move_order(forager, {center.col() + 2, center.row + 1});
    bool harvested = false;
    for (int tick = 0; tick < 80; ++tick) {
        a.tick();
        for (const auto& ant : a.get_ant_snapshots())
            if (ant.id == forager && ant.carried_points == 50) harvested = true;
    }
    require(harvested, "center cargo harvest in transit");
    for (const auto origin : {TileCoord{17, 8}, TileCoord{16, 8}, TileCoord{20, 18}}) {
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
    {
        // #400: a 4x3 deck seats five riders around a 2x2 pizza and never touches either rim.
        static_assert(MovingPlatform::width == 4 && MovingPlatform::depth == 3, "deck size");
        for (size_t lane = 0; lane < 3; ++lane) {
            for (uint64_t tick = 0; tick < 2u * MovingPlatform::half; ++tick) {
                const auto p = MovingPlatform::at(lane, tick);
                for (int y = p.row; y < p.row + MovingPlatform::depth; ++y) {
                    require(p.x256 >= MovingPlatform::bank(y) * 256, "deck clips west rim");
                    require(p.x256 + MovingPlatform::width * 256 <= (44 - MovingPlatform::bank(y)) * 256,
                            "deck clips east rim");
                }
            }
        }
        a.init(level, 42u);
        const auto deck = a.grid().platforms()[0];
        require(deck.docked(), "deck docked at start");
        const TileCoord seats[] = {{deck.col(), deck.row}, {deck.col() + 3, deck.row},
                                   {deck.col(), deck.row + 2}, {deck.col() + 3, deck.row + 2},
                                   {deck.col() + 1, deck.row + 2}};
        uint32_t riders[5];
        for (size_t i = 0; i < 5; ++i)
            riders[i] = a.spawn_unit(static_cast<uint8_t>(i % 4), AntType::Worker, seats[i]);
        for (int tick = 0; tick < 40; ++tick) a.tick();
        for (const auto id : riders) {
            const auto at = location(a, id);
            require(at.x >= deck.col() && at.x < deck.col() + 4 && at.y >= deck.row && at.y < deck.row + 3,
                    "rider left the deck");
            require(a.tile_elevation(at) == 720, "rider off the deck");
        }
        require(a.grid().get_cell(static_cast<uint32_t>(deck.col() + 1), static_cast<uint32_t>(deck.row)).interactive_id == 390u &&
                    a.grid().get_cell(static_cast<uint32_t>(deck.col() + 2), static_cast<uint32_t>(deck.row + 1)).interactive_id == 390u,
                "pizza covers 2x2 centre");
    }
    a.init_test_world(44, 36, 42u, 600000u);
    require(!a.grid().canyon() && !a.has_elevation(), "platforms leaked to flat map");
}
