// The guards of the Hard bot against four playtest blunders (include/ants_ai/tactics_guards.hpp, docs/BOT_GUARDS.md):
//   AI66.1  pockets (#455): a mine in the doorway of a dead-end alcove of 35 tiles shuts the side inside (the rule before #455 saw only holes of fewer than four tiles); the side
//           outside, a mine on open ground and a mine inside a room that is closed anyway shut nothing
//   AI66.2  the way out (#455): a Bomber boxed in by an own mine in the doorway finds that mine (untrap_bomb); not an enemy's, not with the doorway open, not when it stands outside
//   AI66.3  the way out, played (#455): a Hard bot whose Bomber stands in the alcove behind its own mine defuses it and walks out
//   AI66.4  solo charges (#456): one ant sent at an enemy that stands with a second one is a solo charge; with a friend beside the target, beside the target already, at a kill of one
//           blow, near the own hill, or sent together with a second ant it is not; the veto drops only the solo charge from a look's orders and leaves the survival task's attack
//   AI66.5  the door (#457): a critically hurt own ant that waits near the hill wants the door (not a healthy one, not a carrier, not one on the entrance or far away); Hard's gate yields it, Medium's not
//   AI66.6  hatches (#460): the return of a newborn (time and food left), a leader with three ants never hatches, a leader with two only when it keeps the lead, a trailer only when it pays;
//           the case read from a view (own and best rival score, the food left in the piles the seat walks to)

#include <algorithm>
#include <cstdint>
#include <memory>
#include <vector>

#include "ai_test.hpp"
#include "ants_ai/standard_bot.hpp"
#include "ants_ai/tactics_guards.hpp"
#include "ants_sim/movement_tables.hpp"
#include "b41_helpers.hpp"

namespace {

using namespace ai_test;
using namespace ants;
using namespace ants::ai;
using namespace b41;

// A dead-end alcove of rocks: the inside is x 28..32, y 15..21 (35 tiles), the one doorway is (30, 22) in the bottom wall
constexpr TileCoord kDoor{30, 22};
constexpr TileCoord kInside{30, 21};
constexpr TileCoord kOutside{30, 23};

void alcove(sim::SimulationEngine& sim, bool doorway = true) {
    for (int32_t x = 27; x <= 33; ++x) {
        for (int32_t y = 14; y <= 22; ++y) {
            const bool wall = x == 27 || x == 33 || y == 14 || y == 22;
            if (wall && !(doorway && x == kDoor.x && y == kDoor.y)) sim.set_terrain(x, y, sim::TERRAIN_OBSTACLE);
        }
    }
}

TileCoord entrance_of(uint8_t seat) { return TileCoord{kFightHills[seat].x + 1, kFightHills[seat].y + 1}; }

bool attacks(const Orders& orders, uint32_t ant) {
    for (const Intent& in : orders.intents()) {
        if (in.command.type == CommandType::GroupAttack && std::find(in.command.ants.begin(), in.command.ants.end(), ant) != in.command.ants.end()) return true;
    }
    return false;
}

}  // namespace

void run_guard_tests() {
    TEST_CASE("AI66.1 Pockets (#455): A Mine In The Doorway Of A Dead-End Alcove Of 35 Tiles Shuts The Side Inside (The 4-Tile Rule Before #455 Missed It); The Side Outside, Open Ground And A Room Closed Anyway Are Not Shut")
    {
        sim::SimulationEngine sim;
        empty_field(sim, 11);
        alcove(sim);
        MapInfo map(sim);
        const BotView v = BotView::build(sim, 0, &map);
        const TileCoord home = entrance_of(0);
        const PocketRegion inside = pocket_region(v, 0, home, kDoor, kInside, kDoor);
        ASSERT_TRUE(!inside.open);
        ASSERT_EQ(inside.size, size_t{35});                                                     // (far more than the four tiles the old rule looked at)
        ASSERT_TRUE(seals_pocket(v, 0, home, kDoor, kInside));
        ASSERT_TRUE(!seals_pocket(v, 0, home, kDoor, kOutside));
        ASSERT_TRUE(!seals_pocket(v, 0, home, TileCoord{40, 40}, TileCoord{40, 41}));
        ASSERT_TRUE(!seals_pocket(v, 0, home, kDoor, kDoor));                                   // (nobody stands on the mine itself)
        // the eight sides at once (the Bomber's candidate filter): the walks share what they found and give the same answer as eight separate ones
        PocketGround ground;                                                                     // (the regions of the whole map: a mine that splits nothing in a big region is not walked)
        ASSERT_TRUE(seals_any_side(v, 0, home, kDoor));
        ASSERT_TRUE(seals_any_side(v, 0, home, kDoor, &ground));
        ASSERT_TRUE(!seals_any_side(v, 0, home, TileCoord{40, 40}));
        ASSERT_TRUE(!seals_any_side(v, 0, home, TileCoord{40, 40}, &ground));
        for (int32_t y = kDoor.y - 8; y <= kDoor.y + 8; ++y) {
            for (int32_t x = kDoor.x - 8; x <= kDoor.x + 8; ++x) {
                const TileCoord bomb{x, y};
                bool any = false;
                for (uint8_t d = 0; d < 8; ++d) {
                    const auto delta = sim::movement::dir_delta(d);
                    any = any || seals_pocket(v, 0, home, bomb, TileCoord{x + delta.dcol, y + delta.drow});
                }
                ASSERT_EQ(seals_any_side(v, 0, home, bomb), any);
                ASSERT_EQ(seals_any_side(v, 0, home, bomb, &ground), any);
            }
        }
        // a room with no doorway: closed with the mine and without it, the mine cuts nothing off
        sim::SimulationEngine room;
        empty_field(room, 12);
        alcove(room, false);
        MapInfo room_map(room);
        const BotView rv = BotView::build(room, 0, &room_map);
        ASSERT_TRUE(!seals_pocket(rv, 0, home, TileCoord{28, 15}, TileCoord{29, 15}));
        // a hole of fewer than four tiles is shut as before
        sim::SimulationEngine hole;
        empty_field(hole, 13);
        for (int32_t x = 9; x <= 12; ++x) {
            for (int32_t y = 29; y <= 31; ++y) {
                const bool wall = x == 9 || x == 12 || y == 29 || y == 31;
                if (wall && !(x == 11 && y == 31)) hole.set_terrain(x, y, sim::TERRAIN_OBSTACLE);
            }
        }
        for (int32_t x = 20; x <= 23; ++x) {                                                    // a closed cell of 2 x 2 tiles: a mine in a corner leaves three (its sides touch round it)
            for (int32_t y = 29; y <= 32; ++y) {
                if (x == 20 || x == 23 || y == 29 || y == 32) hole.set_terrain(x, y, sim::TERRAIN_OBSTACLE);
            }
        }
        MapInfo hole_map(hole);
        const BotView hv = BotView::build(hole, 0, &hole_map);
        ASSERT_TRUE(seals_pocket(hv, 0, home, TileCoord{11, 31}, TileCoord{10, 30}));
        ASSERT_TRUE(seals_any_side(hv, 0, home, TileCoord{11, 31}));
        PocketGround hole_ground;
        ASSERT_TRUE(seals_any_side(hv, 0, home, TileCoord{11, 31}, &hole_ground));
        ASSERT_TRUE(seals_pocket(hv, 0, home, TileCoord{21, 30}, TileCoord{22, 31}));
        ASSERT_TRUE(seals_any_side(hv, 0, home, TileCoord{21, 30}));
        ASSERT_TRUE(seals_any_side(hv, 0, home, TileCoord{21, 30}, &hole_ground));
    } TEST_END();

    TEST_CASE("AI66.2 The Way Out (#455): A Bomber Boxed In By An Own Mine In The Doorway Finds That Mine; Not An Enemy's Mine, Not With The Doorway Open, Not From Outside")
    {
        for (int variant = 0; variant < 4; ++variant) {
            sim::SimulationEngine sim;
            empty_field(sim, 21);
            alcove(sim);
            if (variant != 2) sim.grid_mut().place_bomb(static_cast<uint32_t>(kDoor.x), static_cast<uint32_t>(kDoor.y), variant == 1 ? 1 : 0);
            MapInfo map(sim);
            const BotView v = BotView::build(sim, 0, &map);
            const TileCoord at = variant == 3 ? kOutside : TileCoord{30, 17};
            const TileCoord bomb = untrap_bomb(v, 0, entrance_of(0), at);
            if (variant == 0) {
                ASSERT_TRUE(bomb == kDoor);
            } else {
                ASSERT_TRUE(bomb.x < 0);
            }
        }
    } TEST_END();

    TEST_CASE("AI66.3 The Way Out, Played (#455): A Hard Bot Whose Bomber Stands In The Alcove Behind Its Own Mine Defuses It And Walks Out Within 30 Seconds")
    {
        sim::SimulationEngine sim;
        empty_field(sim, 31);
        alcove(sim);
        sim.grid_mut().place_bomb(static_cast<uint32_t>(kDoor.x), static_cast<uint32_t>(kDoor.y), 0);
        const uint32_t bomber = sim.spawn_unit(0, sim::AntType::Bomber, TileCoord{30, 18});
        sim.spawn_unit(0, sim::AntType::Worker, TileCoord{8, 10});
        Rig rig(sim, 0, Level::Hard, std::make_unique<StandardBot>(plan_for(Level::Hard)), 4, 4);
        rig.run(900);
        ASSERT_TRUE(!sim.grid().has_bomb_at(kDoor));
        ASSERT_TRUE(rig.as<StandardBot>().mines().untraps() >= 1u);
        const sim::AntSnapshot* s = snapshot_of(sim, bomber);
        ASSERT_TRUE(s != nullptr);
    } TEST_END();

    TEST_CASE("AI66.4 Solo Charges (#456): One Ant Sent At An Enemy That Stands With A Second Is A Solo Charge; Not With A Friend There, Not Beside The Target, Not At A Kill Of One Blow, Not Near The Own Hill, Not Sent With A Second Ant; The Veto Drops Only The Solo Charge")
    {
        const auto scene = [](int variant, uint32_t& ant, uint32_t& mate, TileCoord& target, sim::SimulationEngine& sim) {
            empty_field(sim, 41);
            ant = sim.spawn_unit(0, sim::AntType::Worker, variant == 2 ? TileCoord{33, 30} : TileCoord{28, 30});
            mate = 0;
            target = variant == 4 ? TileCoord{10, 8} : TileCoord{34, 30};
            const uint32_t victim = sim.spawn_unit(1, sim::AntType::Worker, target);
            if (variant == 3) sim.get_unit(victim).hp = 1;
            sim.spawn_unit(1, sim::AntType::Worker, TileCoord{target.x + 1, target.y + 1});
            if (variant == 1) sim.spawn_unit(0, sim::AntType::Worker, TileCoord{33, 31});
            if (variant == 5) mate = sim.spawn_unit(0, sim::AntType::Worker, TileCoord{27, 31});
        };
        for (int variant = 0; variant < 6; ++variant) {
            sim::SimulationEngine sim;
            uint32_t ant = 0;
            uint32_t mate = 0;
            TileCoord target{};
            scene(variant, ant, mate, target, sim);
            MapInfo map(sim);
            const BotView v = BotView::build(sim, 0, &map);
            const AntView* a = nullptr;
            for (const AntView& m : v.mine()) a = m.id == ant ? &m : a;
            ASSERT_TRUE(a != nullptr);
            std::vector<uint32_t> group{ant};
            if (mate != 0) group.push_back(mate);
            ASSERT_EQ(solo_charge(v, map.hill(0), *a, target, group), variant == 0);
        }
        // the veto: the solo charge goes, the survival task's attack stays
        sim::SimulationEngine sim;
        uint32_t ant = 0;
        uint32_t mate = 0;
        TileCoord target{};
        scene(0, ant, mate, target, sim);
        const uint32_t finisher = sim.spawn_unit(0, sim::AntType::Worker, TileCoord{28, 34});
        MapInfo map(sim);
        StandardBot probe(plan_for(Level::Hard));
        probe.start(BotContext{0, profile_for(Level::Hard), 1, &map});
        AntLedger& ledger = probe.ledger_for_labs();
        const BotView v = BotView::build(sim, 0, &map);
        ledger.forget_missing(v.mine());
        ASSERT_TRUE(ledger.take(finisher, StandardBot::kSurvival));
        Orders orders;
        const Profile profile = profile_for(Level::Hard);
        TaskContext context{v, orders, ledger, profile, map, 0};
        orders.attack({ant}, target);
        orders.attack({finisher}, target);
        ASSERT_EQ(solo_charge_veto(context, {StandardBot::kSurvival}), size_t{1});
        ASSERT_TRUE(!attacks(orders, ant));
        ASSERT_TRUE(attacks(orders, finisher));
    } TEST_END();

    TEST_CASE("AI66.5 The Door (#457): A Critically Hurt Own Ant Waiting Near The Hill Wants The Door (Not A Healthy One, A Carrier, One On The Entrance Or Far Away); Hard's Gate Yields It, Medium's Does Not")
    {
        for (int variant = 0; variant < 6; ++variant) {
            sim::SimulationEngine sim;
            empty_field(sim, 51);
            const TileCoord ent = entrance_of(0);
            const TileCoord at = variant == 3 ? ent : variant == 4 ? TileCoord{ent.x + 8, ent.y - 2} : TileCoord{ent.x, ent.y - 2};      // (ent.y - 2: the queue row in front of the ramp)
            const uint32_t id = sim.spawn_unit(0, sim::AntType::Worker, at);
            sim.get_unit(id).hp = variant == 1 ? 6 : variant == 5 ? 3 : 1;
            if (variant == 2) sim.set_unit_holding_for_scenario(id, 50);
            MapInfo map(sim);
            const BotView v = BotView::build(sim, 0, &map);
            ASSERT_EQ(door_wanted(v, map.hill(0)), variant == 0 || variant == 5);
        }
        ASSERT_TRUE(StandardBot(plan_for(Level::Hard)).gate().params().door_yield);
        ASSERT_TRUE(!StandardBot(plan_for(Level::Medium)).gate().params().door_yield);
    } TEST_END();

    TEST_CASE("AI66.6 Hatches (#460): The Return Of A Newborn; A Leader With Three Ants Never Hatches, With Two Only When It Keeps The Lead; A Trailer Only When It Pays; The Case From A View")
    {
        HatchCase h;
        h.own_score = 1500;
        h.best_rival = 900;
        h.ants = 3;
        h.rival_ants = 6;
        h.ticks_left = 9000;
        h.food_left = 6000;
        ASSERT_EQ(hatch_return(h), int64_t{(9000 - 600) / 40});                                 // (210 by the time left; 600 by the food: 6000 / 10)
        ASSERT_TRUE(!hatch_pays(h));                                                            // the leader with three ants (#460: the reflex hatch after one lost ant)
        h.ants = 2;
        ASSERT_TRUE(hatch_pays(h));                                                             // two ants, 600 ahead: 400 ahead after the hatch
        h.best_rival = 1400;
        ASSERT_TRUE(!hatch_pays(h));                                                            // ... 100 ahead: the hatch would cost the lead
        h.own_score = 800;
        h.ants = 3;
        ASSERT_TRUE(hatch_pays(h));                                                             // behind: it pays
        h.ticks_left = 8000;
        ASSERT_TRUE(!hatch_pays(h));                                                            // (185 by the time left: no)
        h.ticks_left = 14000;
        h.food_left = 1500;
        ASSERT_TRUE(!hatch_pays(h));                                                            // (150 by the food left: no)
        h.food_left = 0;
        ASSERT_EQ(hatch_return(h), int64_t{0});
        h.ticks_left = 500;
        h.food_left = 100000;
        ASSERT_EQ(hatch_return(h), int64_t{0});
        // the case from a view
        sim::SimulationEngine sim;
        empty_field(sim, 61);
        add_pile(sim, 30, 30, 40, 30);
        sim.spawn_unit(0, sim::AntType::Worker, TileCoord{10, 10});
        sim.spawn_unit(1, sim::AntType::Worker, TileCoord{45, 10});
        sim.spawn_unit(1, sim::AntType::Worker, TileCoord{46, 10});
        MapInfo map(sim);
        const BotView v = BotView::build(sim, 0, &map);
        const HatchCase c = hatch_case(v, map, 0);
        ASSERT_EQ(c.ants, size_t{1});
        ASSERT_EQ(c.rival_ants, size_t{2});
        ASSERT_EQ(c.food_left, int64_t{40 * 30});
        ASSERT_EQ(c.ticks_left, v.ticks_left());
    } TEST_END();
}
