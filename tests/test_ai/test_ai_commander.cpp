#include <algorithm>
#include <cstdio>
#include <set>

#include "ai_test.hpp"
#include "b41_helpers.hpp"
#include "ants_ai/commander_bot.hpp"
#include "ants_ai/brawl_task.hpp"
#include "ants_ai/bot_trace.hpp"
#include "ants_ai/arena.hpp"
#include "ants_ai/rng.hpp"
#include "ants_ai/knock.hpp"
#include "ants_ai/standard_tasks.hpp"
#include "ants_ai/tasks.hpp"

using namespace ai_test;
using namespace ants;
using namespace ants::ai;
using namespace b41;

namespace {
// Phase 20's ally assist (Commander 24, 25 and 27). Phase 22 turned it off by default (team_assist).
std::unique_ptr<CommanderBot> assisting_commander() {
    auto p = CommanderParams::for_level(Level::Hard);
    p.team_assist = 1;
    return std::make_unique<CommanderBot>(Level::Hard, CommanderStyle::Auto, p);
}

struct CounterFight {
    sim::SimulationEngine world;
    AntLedger ledger;
    uint32_t ant{}, victim{};
    BrawlTask task{3, {}};
    CounterFight(bool respond = true) {
        world.set_game_mode(sim::GameMode::Kills187);
        empty_field(world);
        ant = world.spawn_unit(0, sim::AntType::Worker, {20, 20});
        victim = world.spawn_unit(1, sim::AntType::Worker, {21, 20});
        if (respond) {
            BrawlParams p;
            p.retaliate_ticks = 40;
            p.chase_timeout_ticks = 160;
            task.set_params(p);
        }
        look();
    }
    Orders look() {
        const MapInfo map(world);
        const auto view = BotView::build(world, 0, &map);
        const auto profile = profile_for(Level::Hard);
        Orders orders;
        TaskContext context{view, orders, ledger, profile, map, 0};
        task.step(context);
        for (const auto& in : orders.intents()) task.on_command(in.command, Bot::Fate::Sent, view.tick());
        return orders;
    }
    uint32_t hit() {
        const auto attacker = world.spawn_unit(1, sim::AntType::Combat, {19, 20});
        task.set_attackers({{ant, attacker}});
        return attacker;
    }
};

bool hits_tile(const Orders& orders, int x) {
    for (const auto& in : orders.intents())
        if (in.command.type == CommandType::GroupAttack && in.command.tile_x == x) return true;
    return false;
}

// Record a harvest click, then inject the loss. Score play runs at controller
// speed, so the answer may leave at the next look or after the stun. Both count.
Orders worker_hit(bool carrier, bool punch, bool hazard, bool fire = false) {
    sim::SimulationEngine world;
    empty_field(world);
    const auto id = world.spawn_unit(0, sim::AntType::Worker, {20, 20});
    add_pile(world, 35, 20, 40, 5);
    const MapInfo map(world);
    CommanderBot bot(Level::Hard);
    bot.start(BotContext{0, profile_for(Level::Hard), 5, &map});
    Orders first;
    bot.think(BotView::build(world, 0, &map), first);
    for (const auto& in : first.intents()) bot.on_command(in.command, Bot::Fate::Sent, 0);
    world.tick();
    if (punch) world.reset_unit_for_scenario(id, sim::AntType::Worker, {24, 20});
    if (!hazard) {
        const auto enemy = world.spawn_unit(1, sim::AntType::Worker, {19, 20});
        world.set_unit_hp_for_scenario(enemy, 4);
    } else if (fire) world.grid_mut().place_firewall(19, 20, 1);
    else world.grid_mut().place_bomb(19, 20, 1);
    world.set_unit_hp_for_scenario(id, 8);
    if (carrier) world.set_unit_holding_for_scenario(id, 50);
    Orders during;
    const auto seen = BotView::build(world, 0, &map);
    bot.think(seen, during);
    for (const auto& in : during.intents()) bot.on_command(in.command, Bot::Fate::Sent, seen.tick());
    for (int i = 0; i < 18; ++i) world.tick();
    world.get_unit(id).state = sim::UnitState::Walking;
    Orders reply;
    bot.think(BotView::build(world, 0, &map), reply);
    for (const auto& in : during.intents()) reply.edit().push_back(in);
    return reply;
}
}  // namespace

// Phase 18 fixtures: a Hard Commander with named knobs over the defaults (Balanced: no style bonus).
namespace {
std::unique_ptr<CommanderBot> tuned_commander(std::initializer_list<std::pair<const char*, int64_t>> knobs) {
    auto p = CommanderParams::for_level(Level::Hard);
    std::string err;
    for (const auto& k : knobs) {
        if (!set_commander_param(p, k.first, k.second, err)) std::fprintf(stderr, "bad knob %s\n", err.c_str());
    }
    return std::make_unique<CommanderBot>(Level::Hard, CommanderStyle::Balanced, p);
}

// Water rows 20..22 across the field except a two-tile gap at x = 50..51 below the enemy hill (50,4).
void gap_wall(sim::SimulationEngine& sim) {
    for (int y = 20; y <= 22; ++y)
        for (int x = 0; x < 60; ++x)
            if (x != 50 && x != 51) sim.set_terrain(x, y, sim::TERRAIN_WATER);
}

bool in_gap(TileCoord t) { return t.x >= 50 && t.x <= 51 && t.y >= 20 && t.y <= 22; }
}  // namespace

// Phase 16 fixtures.
struct QueueScene {
    sim::SimulationEngine sim;
    TileCoord hill{26, 26};
    uint32_t queued{}, nearer{};
    explicit QueueScene(bool blocked_entrance = false) {
        sim.init_test_world(60, 60, 5, 14400 * sim::TICK_MS);
        sim.grid_mut().set_anthill(0, hill);
        sim.grid_mut().set_anthill(1, {4, 4});
        // The engine's waiting ring when no queue point is set (team_ring_tile).
        queued = sim.spawn_unit(0, sim::AntType::Worker, {hill.x - 1, hill.y + 3});
        sim.get_unit(queued).pick_up_food(1, 25);
        // A carrier straight in front of the ramp: the cheapest by distance alone.
        nearer = sim.spawn_unit(0, sim::AntType::Worker, {hill.x + 1, hill.y - 1});
        sim.get_unit(nearer).pick_up_food(1, 25);
        if (blocked_entrance) sim.spawn_unit(0, sim::AntType::Worker, {hill.x + 1, hill.y + 1});
    }
};

struct GateLook {
    uint32_t entrance{};
    std::set<uint32_t> moved;
};

GateLook gate_look(sim::SimulationEngine& sim, GateTask& gate, AntLedger& ledger, const MapInfo& map) {
    tick_all(sim, 1);
    const auto view = BotView::build(sim, 0, &map);
    const auto profile = profile_for(Level::Hard);
    Orders orders;
    TaskContext context{view, orders, ledger, profile, map, 0};
    gate.step(context);
    GateLook look;
    for (const auto& in : orders.intents()) {
        const auto& c = in.command;
        gate.on_command(c, Bot::Fate::Sent, view.tick());
        if (c.type != CommandType::GroupMove) continue;
        if (TileCoord{c.tile_x, c.tile_y} == map.hill(0).entrance) look.entrance = c.ants.front();
        else look.moved.insert(c.ants.begin(), c.ants.end());
    }
    return look;
}

// The pile that one idle worker is sent to by HarvestTask at its first look.
int harvest_pick(sim::SimulationEngine& sim, const HarvestTask::Params& params, size_t piles) {
    const MapInfo map(sim);
    HarvestTask task(1, params);
    AntLedger ledger;
    auto profile = profile_for(Level::Hard);
    profile.value_aware_piles = true;
    tick_all(sim, 1);
    const auto view = BotView::build(sim, 0, &map);
    Orders orders;
    TaskContext context{view, orders, ledger, profile, map, 0};
    task.step(context);
    for (const auto& in : orders.intents()) {
        const auto& c = in.command;
        if (c.type == CommandType::GroupMove) return pile_of_tile(map, piles, {c.tile_x, c.tile_y});
    }
    return -1;
}

void run_commander_tests() {
    TEST_CASE("Commander P14.1 Only opted-in packs switch and the switch locks") {
        for (bool enabled : {false, true}) {
            CounterFight f(enabled);
            f.hit();
            ASSERT_TRUE(hits_tile(f.look(), 19) == enabled);
            f.task.set_attackers({{f.ant, f.victim}});
            ASSERT_TRUE(!hits_tile(f.look(), 21));
        }
    } TEST_END();

    TEST_CASE("Commander P14.2 Finish a two hp adjacent victim") {
        CounterFight f;
        f.world.set_unit_hp_for_scenario(f.victim, 2);
        f.hit();
        ASSERT_TRUE(!hits_tile(f.look(), 19));
        ASSERT_TRUE(f.task.tunnel_breaks() == 0);
    } TEST_END();

    TEST_CASE("Commander P14.3 Retreat from three to one at four hp") {
        CounterFight f;
        f.hit();
        f.world.spawn_unit(1, sim::AntType::Worker, {20, 21});
        f.world.spawn_unit(0, sim::AntType::Worker, {20, 26});
        f.world.set_unit_hp_for_scenario(f.ant, 4);
        auto reply = f.look();
        ASSERT_TRUE(!reply.intents().empty());
        const auto& cmd = reply.intents().front().command;
        ASSERT_TRUE(cmd.type == CommandType::GroupMove && cmd.tile_y == 26);
    } TEST_END();

    TEST_CASE("Commander P14.4 Environmental damage has no attacker") {
        for (bool fire : {false, true}) {
            const auto reply = worker_hit(false, false, true, fire);
            for (const auto& in : reply.intents()) ASSERT_TRUE(in.command.type != CommandType::GroupAttack);
            ASSERT_TRUE(!hits_tile(reply, 19));
        }
    } TEST_END();

    TEST_CASE("Commander P14.5 A punch is attributed from the pre-knockback tile") {
        ASSERT_TRUE(hits_tile(worker_hit(false, true, false), 19));
    } TEST_END();

    TEST_CASE("Commander P14.6 Stalled chases expire after 160 ticks") {
        CounterFight f;
        f.look();
        for (int i = 0; i < 160; ++i) f.world.tick();
        f.world.spawn_unit(1, sim::AntType::Worker, {24, 20});
        ASSERT_TRUE(hits_tile(f.look(), 24));
        ASSERT_TRUE(f.task.tunnel_breaks() == 1);
    } TEST_END();

    TEST_CASE("Commander P14.7 Walking workers respond and carriers keep banking") {
        ASSERT_TRUE(hits_tile(worker_hit(false, false, false), 19));
        ASSERT_TRUE(!hits_tile(worker_hit(true, false, false), 19));
    } TEST_END();

    TEST_CASE("Commander P14.8 Queue and rally clicks replay on a peer") {
        sim::SimulationEngine world;
        empty_field(world);
        world.spawn_unit(0, sim::AntType::Worker, {12, 12});
        add_pile(world, 17, 17, 100, 5);
        const auto old = world.base_queue_tile(0);
        world.grid_mut().place_bomb(static_cast<uint32_t>(old.x), static_cast<uint32_t>(old.y), 1);
        sim::SimulationEngine peer(world);
        Rig rig(world, 0, Level::Hard, std::make_unique<CommanderBot>(Level::Hard), 1, 1);
        size_t sent = 0;
        for (int i = 0; i < 400; ++i) {
            rig.tick();
            peer.tick();
            while (sent < rig.sent.size()) peer.apply_command(rig.sent[sent++].second);
            ASSERT_TRUE(peer.state_hash().total == world.state_hash().total);
        }
        ASSERT_TRUE(rig.proposed_count(CommandType::SetQueuePoint) == 1);
        ASSERT_TRUE(rig.proposed_count(CommandType::SetRallyPoint) >= 1);
        ASSERT_TRUE(world.base_queue_tile(0) != old);
    } TEST_END();

    TEST_CASE("Commander P14.9 Briefly losing sight of contested cargo preserves the pair") {
        sim::SimulationEngine world;
        empty_field(world);
        for (int y : {20, 21}) world.spawn_unit(0, sim::AntType::Combat, {20, y});
        add_pile(world, 25, 20, 40, 5);
        const auto rival = world.spawn_unit(1, sim::AntType::Worker, {32, 20});
        world.set_unit_holding_for_scenario(rival, 50);
        Rig rig(world, 0, Level::Hard, std::make_unique<CommanderBot>(Level::Hard), 1, 1);
        rig.tick();
        ASSERT_TRUE(rig.as<CommanderBot>().contested());
        world.kill_unit(rival);
        rig.run(180);
        ASSERT_TRUE(rig.as<CommanderBot>().contested());
        ASSERT_TRUE(rig.as<CommanderBot>().stats().owner_flips == 0);
        rig.run(100);
        ASSERT_TRUE(!rig.as<CommanderBot>().contested());
    } TEST_END();

    TEST_CASE("Commander P14.10 Hard rolling minute, reflex share and simultaneous releases") {
        sim::SimulationEngine world;
        world.set_game_mode(sim::GameMode::Kills187);
        empty_field(world);
        for (int i = 0; i < 8; ++i) {
            world.spawn_unit(0, sim::AntType::Worker, {20, 20 + i});
            world.spawn_unit(1, sim::AntType::Worker, {30, 20 + i});
        }
        Rig rig(world, 0, Level::Hard, std::make_unique<CommanderBot>(Level::Hard), 1, 1);
        rig.run(2400);
        const auto& stats = rig.as<CommanderBot>().stats();
        ASSERT_TRUE(stats.peak_releases_1200 > 0 && stats.peak_releases_1200 <= 100);
        ASSERT_TRUE(stats.reflex_releases * 2 <= rig.sent.size() && !stats.simultaneous_violations);
    } TEST_END();

    TEST_CASE("Commander 1. The shared registry excludes Commander") {
        BotSpec spec;
        spec.kind = "commander";
        ASSERT_TRUE(!known_bot_kind(spec.kind));
        ASSERT_TRUE(!make_bot(spec));
    } TEST_END();

    TEST_CASE("Commander seeded openings replay every command and vary across matches") {
        const auto play = [](uint64_t seed, uint8_t seat) {
            sim::SimulationEngine sim;
            empty_field(sim);
            sim.spawn_unit(seat, sim::AntType::Worker, {11, 10});
            sim.grid_mut().place_powerup(14, 10, static_cast<uint8_t>(sim::AntType::Combat));
            sim.grid_mut().place_powerup(11, 13, static_cast<uint8_t>(sim::AntType::Bomber));
            add_pile(sim, 16, 10, 20, 10);
            auto bot = std::make_unique<CommanderBot>(Level::Hard);
            const auto* observer = bot.get();
            BotRng stream(seat_seed(seed, seat, bot->kind()));
            Rig rig(sim, seat, Level::Hard, std::move(bot), 1, 1, stream.next());
            rig.run(300);
            return std::make_pair(observer->style(), rig.sent);
        };
        std::set<CommanderStyle> styles;
        std::set<int> openings;
        bool distinct_seats = false;
        for (uint64_t seed = 1; seed <= 32; ++seed) {
            const auto result = play(seed, 0);
            ASSERT_TRUE(result == play(seed, 0));
            ASSERT_TRUE(!result.second.empty());
            styles.insert(result.first);
            openings.insert(result.second.front().second.tile_x);
            distinct_seats |= result.first != play(seed, 1).first;
        }
        ASSERT_TRUE(distinct_seats && styles.size() == 6 && openings.size() >= 2);
    } TEST_END();

    TEST_CASE("Commander races for a rich center before a short reserve even with an empty bank") {
        sim::SimulationEngine sim;
        empty_field(sim);
        sim.set_player_score(0, 0);
        add_pile(sim, 12, 14, 10, 30);
        add_pile(sim, 28, 10, 30, 25);
        for (int i = 0; i < 5; ++i) sim.spawn_unit(0, sim::AntType::Worker, {10 + i, 12});
        Rig rig(sim, 0, Level::Hard, std::make_unique<CommanderBot>(Level::Hard), 1, 1);
        rig.run(3);
        ASSERT_TRUE(!rig.sent.empty());
        const auto& order = rig.sent.front().second;
        ASSERT_TRUE(pile_of_tile(rig.map(), 2, {order.tile_x, order.tile_y}) == 1);
    } TEST_END();

    TEST_CASE("Commander 2. A minimum term and a quarter lead are both required") {
        CommanderPlan plan;
        ASSERT_TRUE(!plan.select({100, 0, 0, 0, 0, 0}, 0, 120));
        for (uint64_t tick = 1; tick < 120; ++tick)
            ASSERT_TRUE(!plan.select({100, 200, 0, 0, 0, 0}, tick, 120));
        for (uint64_t tick = 120; tick < 300; ++tick)
            ASSERT_TRUE(!plan.select({100, tick % 2 ? 124u : 95u, 0, 0, 0, 0}, tick, 120));
        ASSERT_TRUE(plan.select({100, 125, 0, 0, 0, 0}, 300, 120));
        ASSERT_TRUE(plan.goal == ColonyGoal::Defend);
        ASSERT_TRUE(!plan.select({200, 100, 0, 0, 0, 0}, 301, 120));
    } TEST_END();

    TEST_CASE("Commander 3. Four 187 ants facing four directions share one click and one release budget") {
        for (const auto level : {Level::Easy, Level::Medium, Level::Hard}) {
            sim::SimulationEngine sim;
            sim.set_game_mode(sim::GameMode::Kills187);
            empty_field(sim);
            for (int i = 0; i < 4; ++i) sim.spawn_unit(0, sim::AntType::Worker, {25 + i % 2, 25 + i / 2});
            for (auto t : {TileCoord{22, 25}, TileCoord{29, 25}, TileCoord{25, 22}, TileCoord{25, 29}})
                sim.spawn_unit(1, sim::AntType::Worker, t);
            auto bot = std::make_unique<CommanderBot>(level);
            const auto* observer = bot.get();
            Rig rig(sim, 0, level, std::move(bot), 1, 8);
            rig.run(500);
            ASSERT_TRUE(rig.sent.size() >= 2);
            ASSERT_TRUE(rig.sent.front().second.ants.size() == 4);
            const auto p = CommanderParams::for_level(level);
            for (size_t i = 1; i < rig.sent.size(); ++i) {
                const auto& prev = rig.sent[i - 1];
                const auto& now = rig.sent[i];
                ASSERT_TRUE((now.first - prev.first) * p.apm >= 1200);
                if (now.second.ants != prev.second.ants) ASSERT_TRUE(now.first - prev.first >= p.focus_ticks);
            }
            ASSERT_TRUE(observer->stats().simultaneous_violations == 0);
        }
    } TEST_END();

    TEST_CASE("Commander 3b. Competing heal clicks in open-hill 187 must change focus one ant at a time") {
        sim::SimulationEngine sim;
        sim.set_game_mode(sim::GameMode::Kills187);
        empty_field(sim);
        sim.set_hill_open_187(true);
        for (int i = 0; i < 4; ++i) {
            const auto id = sim.spawn_unit(0, sim::AntType::Worker, {25 + i, 25});
            sim.get_unit(id).hp = 2;
        }
        Rig rig(sim, 0, Level::Hard, std::make_unique<CommanderBot>(Level::Hard), 1, 1);
        rig.run(100);
        std::set<uint32_t> seen;
        uint64_t previous = 0;
        for (const auto& e : rig.sent) {
            ASSERT_TRUE(e.second.ants.size() == 1);
            if (previous) ASSERT_TRUE(e.first >= previous + CommanderParams::for_level(Level::Hard).focus_ticks);
            previous = e.first;
            seen.insert(e.second.ants.front());
        }
        ASSERT_TRUE(seen.size() == 4);
    } TEST_END();

    TEST_CASE("Commander 3c. A hazardous target is refused before engagement without spending the click") {
        sim::SimulationEngine sim;
        sim.set_game_mode(sim::GameMode::Kills187);
        empty_field(sim);
        sim.spawn_unit(0, sim::AntType::Worker, {16, 20});
        sim.spawn_unit(0, sim::AntType::Worker, {16, 21});
        sim.spawn_unit(1, sim::AntType::Worker, {20, 20});
        sim.grid_mut().place_bomb(20, 20, 1);
        const MapInfo map(sim);
        MemoryBotTraceSink sink;
        CommanderBot bot(Level::Hard);
        bot.start(BotContext{0, profile_for(Level::Hard), 7, &map, &sink});
        Orders orders;
        bot.think(BotView::build(sim, 0, &map), orders);
        ASSERT_TRUE(orders.intents().empty());
        ASSERT_TRUE(bot.phase() == SquadPhase::Move);
        ASSERT_TRUE(!sink.lines().empty());
        ASSERT_TRUE(sink.lines().back().find("hazard") != std::string::npos);
        sim.grid_mut().clear_bomb(20, 20);
        bot.think(BotView::build(sim, 0, &map), orders);
        ASSERT_TRUE(orders.intents().size() == 1);
        ASSERT_TRUE(bot.phase() == SquadPhase::Engage);
    } TEST_END();

    TEST_CASE("Commander 3d. An unreachable pickup leaves the same look free for harvesting") {
        sim::SimulationEngine sim;
        empty_field(sim);
        for (int y = 0; y < 60; ++y) sim.set_terrain(20, y, sim::TERRAIN_OBSTACLE);
        sim.spawn_unit(0, sim::AntType::Worker, {15, 12});
        sim.grid_mut().place_powerup(25, 12, 1);
        add_pile(sim, 12, 15, 20, 5);
        Rig rig(sim, 0, Level::Hard, std::make_unique<CommanderBot>(Level::Hard));
        rig.tick();
        ASSERT_TRUE(rig.proposed.size() == 1);
        ASSERT_TRUE(!harvest_targets(rig, sim, 0, 1).empty());
    } TEST_END();

    TEST_CASE("Commander 4. A straggler forces assembly before the first group attack") {
        sim::SimulationEngine sim;
        sim.set_game_mode(sim::GameMode::Kills187);
        empty_field(sim);
        sim.spawn_unit(0, sim::AntType::Worker, {15, 15});
        sim.spawn_unit(0, sim::AntType::Worker, {29, 15});
        sim.spawn_unit(1, sim::AntType::Worker, {15, 19});
        Rig rig(sim, 0, Level::Hard, std::make_unique<CommanderBot>(Level::Hard));
        rig.run(60);
        ASSERT_TRUE(!rig.sent.empty());
        ASSERT_TRUE(rig.proposed_count(CommandType::GroupAttack) == 0);
        ASSERT_TRUE(rig.sent.front().second.type == CommandType::GroupMove);
        rig.run(500);
        ASSERT_TRUE(rig.proposed_count(CommandType::GroupAttack) > 0);
        for (const auto& e : rig.sent) if (e.second.type == CommandType::GroupAttack) ASSERT_TRUE(e.second.ants.size() == 2);
    } TEST_END();

    TEST_CASE("Commander 4b. Mine detail protects an actual approach and otherwise works food") {
        for (bool threat : {false, true}) {
            sim::SimulationEngine sim;
            empty_field(sim);
            sim.spawn_unit(0, sim::AntType::Bomber, {15, 12});
            sim.set_player_score(1, 300);
            if (threat) sim.spawn_unit(1, sim::AntType::Thief, {15, 6});
            add_pile(sim, 18, 12, 20, 5);
            Rig rig(sim, 0, Level::Hard, std::make_unique<CommanderBot>(Level::Hard));
            rig.run(800);
            if (!threat) {
                ASSERT_TRUE(rig.proposed_count(CommandType::GroupSpecial) == 0);
                ASSERT_TRUE(sim.get_player_score(0) > 0);
            } else {
                ASSERT_TRUE(rig.proposed_count(CommandType::GroupSpecial) > 0);
                for (const auto& sent : rig.sent) {
                    const auto& c = sent.second;
                    if (c.type != CommandType::GroupSpecial) continue;
                    const TileCoord site{c.tile_x, c.tile_y};
                    ASSERT_TRUE(site.chebyshev_dist(rig.map().hill(0).raid) == 1);
                    ASSERT_TRUE(site != rig.map().hill(0).queue);
                    break;
                }
            }
        }
    } TEST_END();

    TEST_CASE("Commander 4c. Two Combat Ants engage together while a worker stays on food") {
        sim::SimulationEngine sim;
        empty_field(sim);
        const auto worker = sim.spawn_unit(0, sim::AntType::Worker, {12, 12});
        sim.spawn_unit(0, sim::AntType::Combat, {15, 15});
        sim.spawn_unit(0, sim::AntType::Combat, {16, 15});
        sim.spawn_unit(1, sim::AntType::Worker, {18, 15});
        add_pile(sim, 12, 18, 20, 5);
        Rig rig(sim, 0, Level::Hard, std::make_unique<CommanderBot>(Level::Hard));
        rig.run(100);
        ASSERT_TRUE(!rig.sent.empty());
        const auto& first = rig.sent.front().second;
        ASSERT_TRUE(first.type == CommandType::GroupAttack);
        ASSERT_TRUE(first.ants.size() == 2);
        ASSERT_TRUE(first.ants.front() != worker && first.ants.back() != worker);
    } TEST_END();

    TEST_CASE("Commander repairs all three fire tiles after an interrupted approach and a later gap") {
        sim::SimulationEngine sim;
        empty_field(sim);
        sim.set_player_score(0, 300);
        const auto keeper = sim.spawn_unit(0, sim::AntType::Fire, {9, 7});
        const auto thief = sim.spawn_unit(1, sim::AntType::Thief, {15, 6});
        add_pile(sim, 24, 18, 20, 5);
        Rig rig(sim, 0, Level::Hard, std::make_unique<CommanderBot>(Level::Hard), 1, 1);
        rig.tick();
        sim.kill_unit(thief);
        rig.run(4);
        ASSERT_TRUE(rig.proposed_count(CommandType::GroupSpecial) >= 1);
        sim.issue_move_order(keeper, {15, 10});
        rig.run(500);
        for (int y = 5; y <= 7; ++y) ASSERT_TRUE(sim.grid().has_fire_at({8, y}));
        ASSERT_TRUE(rig.proposed_count(CommandType::GroupSpecial) >= 4);
        sim.grid_mut().clear_firewall(8, 6);
        rig.run(300);
        for (int y = 5; y <= 7; ++y) ASSERT_TRUE(sim.grid().has_fire_at({8, y}));
    } TEST_END();

    TEST_CASE("Commander steps off the last gap before igniting it") {
        sim::SimulationEngine sim;
        empty_field(sim);
        sim.grid_mut().place_firewall(8, 5, 0);
        sim.grid_mut().place_firewall(8, 7, 0);
        sim.spawn_unit(0, sim::AntType::Fire, {8, 6});
        sim.spawn_unit(1, sim::AntType::Worker, {44, 44});
        add_pile(sim, 24, 18, 20, 5);
        Rig rig(sim, 0, Level::Hard, std::make_unique<CommanderBot>(Level::Hard), 1, 1);
        rig.run(180);
        for (int y = 5; y <= 7; ++y) ASSERT_TRUE(sim.grid().has_fire_at({8, y}));
    } TEST_END();

    TEST_CASE("Commander breaks a losing trade at six HP and leaves a knockback edge earlier") {
        for (bool water : {false, true}) {
            sim::SimulationEngine sim;
            empty_field(sim);
            if (water) sim.set_terrain(14, 15, sim::TERRAIN_WATER);
            const auto hurt = sim.spawn_unit(0, sim::AntType::Combat, {15, 15});
            sim.spawn_unit(0, sim::AntType::Combat, {15, 16});
            sim.spawn_unit(1, sim::AntType::Combat, {18, 15});
            add_pile(sim, 12, 18, 20, 5);
            Rig rig(sim, 0, Level::Hard, std::make_unique<CommanderBot>(Level::Hard), 1, 1);
            rig.tick();
            ASSERT_TRUE(rig.proposed_count(CommandType::GroupAttack) == 1);
            sim.get_unit(hurt).hp = water ? 8 : 6;
            rig.run(30);
            bool retreat = false, regroup = false;
            for (size_t i = 1; i < rig.proposed.size(); ++i) {
                const auto& c = rig.proposed[i].second;
                ASSERT_TRUE(c.type != CommandType::GroupAttack);
                if (c.type == CommandType::GroupMove && (c.ants.front() != hurt || c.ants.size() == 2)) regroup = true;
                if (c.type == CommandType::GroupMove && c.tile_x == 5 && c.tile_y == 5 &&
                    std::find(c.ants.begin(), c.ants.end(), hurt) != c.ants.end()) retreat = true;
            }
            ASSERT_TRUE(retreat && regroup);
        }
    } TEST_END();

    TEST_CASE("Commander keeps a singleton on defense after losing half the escort") {
        sim::SimulationEngine sim;
        empty_field(sim);
        const auto lost = sim.spawn_unit(0, sim::AntType::Combat, {10, 8});
        const auto guard = sim.spawn_unit(0, sim::AntType::Combat, {10, 7});
        sim.spawn_unit(1, sim::AntType::Thief, {14, 6});
        add_pile(sim, 12, 18, 20, 5);
        Rig rig(sim, 0, Level::Hard, std::make_unique<CommanderBot>(Level::Hard), 1, 1);
        rig.tick();
        ASSERT_TRUE(rig.as<CommanderBot>().goal() == ColonyGoal::Defend);
        sim.kill_unit(lost);
        rig.run(90);
        bool intercept = false;
        for (const auto& entry : rig.proposed) {
            const auto& c = entry.second;
            if (c.type == CommandType::GroupAttack && c.ants.size() == 1 && c.ants.front() == guard) intercept = true;
        }
        ASSERT_TRUE(intercept);
    } TEST_END();

    TEST_CASE("Commander diverts a healthy worker after repeated raids without a Combat hat") {
        sim::SimulationEngine sim;
        empty_field(sim);
        sim.set_player_score(0, 500);
        sim.set_player_score(1, 0);
        const auto worker = sim.spawn_unit(0, sim::AntType::Worker, {12, 9});
        sim.spawn_unit(1, sim::AntType::Thief, {9, 6});
        add_pile(sim, 24, 18, 20, 5);
        Rig rig(sim, 0, Level::Hard, std::make_unique<CommanderBot>(Level::Hard), 1, 1);
        rig.tick();
        sim.set_player_score(0, 450);
        rig.tick();
        sim.set_player_score(0, 400);
        rig.run(90);
        ASSERT_TRUE(rig.as<CommanderBot>().goal() == ColonyGoal::Defend);
        bool intercepted = false;
        for (const auto& entry : rig.proposed) {
            const auto& c = entry.second;
            if (entry.first > 2 && c.type == CommandType::GroupAttack && c.ants.front() == worker) intercepted = true;
        }
        ASSERT_TRUE(intercepted);
    } TEST_END();

    TEST_CASE("Commander Arena. Two different selections on one tick count once, a group click is legal") {
        CantGoTally tally;
        Orders orders;
        orders.move({1, 2}, {12, 12});
        orders.move({3}, {14, 12});
        tally.command(orders.intents()[0].command, 13);
        ASSERT_TRUE(tally.seat(0).simultaneous == 0);
        tally.command(orders.intents()[1].command, 13);
        tally.command(orders.intents()[0].command, 14);
        ASSERT_TRUE(tally.seat(0).simultaneous == 1);
    } TEST_END();

    TEST_CASE("Commander Arena. Count a lethal own bomb once, excluding enemy bombs") {
        sim::SimulationEngine sim;
        empty_field(sim);
        IdleTally tally;
        for (int x : {16, 26}) {
            const auto id = sim.spawn_unit(0, sim::AntType::Worker, {x, 20});
            sim.get_unit(id).hp = 2;
            sim.grid_mut().place_bomb(static_cast<uint32_t>(x), 20, x == 16 ? 0u : 1u);
            sim.trigger_bomb_detonation(id, {x, 20});
        }
        tally.scan(sim);
        tally.scan(sim);
        ASSERT_TRUE(tally.seat(0).comparison.own_bomb_deaths == 1);
    } TEST_END();

    TEST_CASE("Commander 5. A Bomber without a site works a real pile and banks food") {
        sim::SimulationEngine sim;
        empty_field(sim);
        const auto id = sim.spawn_unit(0, sim::AntType::Bomber, {12, 12});
        add_pile(sim, 16, 12, 20, 5);
        Rig rig(sim, 0, Level::Hard, std::make_unique<CommanderBot>(Level::Hard));
        rig.run(800);
        ASSERT_TRUE(!rig.sent.empty());
        ASSERT_TRUE(rig.sent.front().second.ants.front() == id);
        ASSERT_TRUE(!harvest_targets(rig, sim, 0, 1).empty());
        ASSERT_TRUE(sim.get_player_score(0) > 0);
        ASSERT_TRUE(rig.proposed_count(CommandType::GroupSpecial) == 0);
    } TEST_END();

    TEST_CASE("Commander 6. A lone Bomber harvests beyond a wall or water and flies home with cargo") {
        for (auto barrier : {sim::TERRAIN_OBSTACLE, sim::TERRAIN_WATER}) {
            sim::SimulationEngine sim;
            empty_field(sim);
            for (int y = 0; y < 60; ++y) sim.set_terrain(20, y, barrier);
            sim.spawn_unit(0, sim::AntType::Bomber, {17, 12});
            add_pile(sim, 24, 12, 20, 5);
            Rig rig(sim, 0, Level::Hard, std::make_unique<CommanderBot>(Level::Hard));
            rig.run(2000);
            ASSERT_TRUE(rig.proposed_count(CommandType::GroupSpecial) >= 2);
            ASSERT_TRUE(sim.get_player_score(0) > 0);
        }
    } TEST_END();

    TEST_CASE("Commander 7. No launch when one blast would be lethal") {
        sim::SimulationEngine sim;
        empty_field(sim);
        for (int y = 0; y < 60; ++y) sim.set_terrain(20, y, sim::TERRAIN_OBSTACLE);
        const auto id = sim.spawn_unit(0, sim::AntType::Bomber, {24, 12});
        sim.get_unit(id).hp = 2;
        add_pile(sim, 28, 12, 20, 5);
        Rig rig(sim, 0, Level::Hard, std::make_unique<CommanderBot>(Level::Hard));
        rig.run(400);
        ASSERT_TRUE(rig.proposed_count(CommandType::GroupSpecial) == 0);
        ASSERT_TRUE(sim.get_unit(id).hp == 2);
    } TEST_END();

    TEST_CASE("Commander 8. The Bomber plants for a loaded teammate stranded beyond a wall") {
        sim::SimulationEngine sim;
        empty_field(sim);
        for (int y = 0; y < 60; ++y) sim.set_terrain(20, y, sim::TERRAIN_OBSTACLE);
        const auto carrier = sim.spawn_unit(0, sim::AntType::Worker, {23, 12});
        sim.set_unit_holding_for_scenario(carrier, 50);
        sim.spawn_unit(0, sim::AntType::Bomber, {24, 10});
        add_pile(sim, 26, 12, 20, 5);
        Rig rig(sim, 0, Level::Hard, std::make_unique<CommanderBot>(Level::Hard));
        rig.run(2200);
        ASSERT_TRUE(rig.proposed_count(CommandType::GroupSpecial) > 0);
        ASSERT_TRUE(sim.get_player_score(0) >= 50);
    } TEST_END();

    TEST_CASE("Commander 9. A flooded landing cancels a planted launch") {
        sim::SimulationEngine sim;
        empty_field(sim);
        for (int y = 0; y < 60; ++y) sim.set_terrain(20, y, sim::TERRAIN_OBSTACLE);
        const auto id = sim.spawn_unit(0, sim::AntType::Bomber, {17, 12});
        add_pile(sim, 24, 12, 20, 5);
        Rig rig(sim, 0, Level::Hard, std::make_unique<CommanderBot>(Level::Hard));
        bool flooded = false;
        rig.after_sim_tick = [&]() {
            if (flooded || rig.sent.empty() || rig.sent.back().second.type != CommandType::GroupSpecial) return;
            for (int y = 0; y < 60; ++y) {
                for (int x = 21; x <= 23; ++x) sim.set_terrain(x, y, sim::TERRAIN_WATER);
            }
            flooded = true;
        };
        rig.run(400);
        ASSERT_TRUE(flooded);
        ASSERT_TRUE(sim.get_unit(id).hp == 10);
        for (const auto& entry : rig.sent) {
            const auto& c = entry.second;
            if (c.type == CommandType::GroupMove) ASSERT_TRUE(!sim.grid().has_bomb_at({c.tile_x, c.tile_y}));
        }
    } TEST_END();

    TEST_CASE("Commander 10. Harvest first, defuse only a mandatory crossing") {
        for (bool blocked : {false, true}) {
            sim::SimulationEngine sim;
            empty_field(sim);
            sim.spawn_unit(0, sim::AntType::Bomber, {12, 12});
            add_pile(sim, 18, 12, 20, 5);
            sim.grid_mut().place_bomb(12, 15, 1);
            if (blocked) {
                for (int y = 0; y < 60; ++y) if (y != 12) sim.set_terrain(15, y, sim::TERRAIN_OBSTACLE);
                sim.grid_mut().place_bomb(15, 12, 1);
            }
            Rig rig(sim, 0, Level::Hard, std::make_unique<CommanderBot>(Level::Hard));
            rig.run(900);
            ASSERT_TRUE(!rig.sent.empty());
            ASSERT_TRUE(sim.get_player_score(0) > 0);
            ASSERT_TRUE(sim.grid().has_bomb_at({12, 15}));
            ASSERT_TRUE(rig.proposed_count(CommandType::GroupSpecial) == (blocked ? 1u : 0u));
            if (!blocked) {
                const auto& c = rig.sent.front().second;
                ASSERT_TRUE(pile_of_tile(rig.map(), 1, {c.tile_x, c.tile_y}) == 0);
            }
        }
    } TEST_END();

    TEST_CASE("Commander 11. Only a trapped, funded score ant resets and hatches at full health") {
        enum class Case { Trapped, Kills, Poor, NoEgg, Food, Home, Healthy };
        for (Case scenario : {Case::Trapped, Case::Kills, Case::Poor, Case::NoEgg, Case::Food, Case::Home, Case::Healthy}) {
            sim::SimulationEngine sim;
            if (scenario == Case::Kills) sim.set_game_mode(sim::GameMode::Kills187);
            empty_field(sim);
            sim.set_player_score(0, scenario == Case::Poor ? 199 : 200);
            sim.set_player_eggs(0, scenario == Case::NoEgg ? 0u : 1u);
            const auto id = sim.spawn_unit(0, sim::AntType::Worker, {21, 12});
            sim.get_unit(id).hp = scenario == Case::Healthy ? 3 : 2;
            sim.spawn_unit(0, sim::AntType::Worker, {9, 8});

            if (scenario != Case::Home) {
                for (int y = 0; y < 60; ++y) if (y != 12) sim.set_terrain(20, y, sim::TERRAIN_OBSTACLE);
            }
            sim.grid_mut().place_bomb(20, 12, 1);
            if (scenario == Case::Food) add_pile(sim, 24, 12, 20, 5);
            Rig rig(sim, 0, Level::Hard, std::make_unique<CommanderBot>(Level::Hard));
            IdleTally tally;
            tally.commanders[0] = &rig.as<CommanderBot>();
            rig.after_sim_tick = [&]() { tally.scan(sim); };
            rig.run(600);
            const bool reset = scenario == Case::Trapped;
            ASSERT_TRUE(tally.seat(0).comparison.tactical_resets == (reset ? 1u : 0u));
            ASSERT_TRUE(tally.seat(0).comparison.own_bomb_deaths == 0);
            if (!reset) ASSERT_TRUE(sim.get_unit(id).hp > 0);
            for (const auto& entry : rig.sent) {
                const auto& c = entry.second;
                if (c.tile_x == 20 && c.tile_y == 12 && c.ants.size() == 1 && c.ants.front() == id)
                    ASSERT_TRUE(reset);
            }
            if (reset) {
                ASSERT_TRUE(!sim.grid().has_bomb_at({20, 12}));
                ASSERT_TRUE(sim.get_player_eggs(0) == 0);
                ASSERT_TRUE(sim.get_player_score(0) == 0);
                size_t fresh = 0;
                for (const auto& a : sim.get_world_state().ants) if (a.player_id == 0 && a.id != id && a.hp == 10) ++fresh;
                ASSERT_TRUE(fresh == 2);
            }
        }
    } TEST_END();

    TEST_CASE("Commander 12. A flower camper attacks a competing scout") {
        sim::SimulationEngine sim;
        start_match(sim, "SMALL", 1, 3);
        const auto drop = BotView::build(sim, 0).flowers().front().drop;
        sim.spawn_unit(0, sim::AntType::Worker, drop);
        const TileCoord enemy{drop.x + 1, drop.y};
        sim.spawn_unit(1, sim::AntType::Worker, enemy);
        Rig rig(sim, 0, Level::Hard, std::make_unique<CommanderBot>(Level::Hard), 1, 1);
        rig.run(3);
        ASSERT_TRUE(!rig.sent.empty());
        const auto& order = rig.sent.front().second;
        ASSERT_TRUE(order.type == CommandType::GroupAttack);
        ASSERT_TRUE(order.tile_x == enemy.x && order.tile_y == enemy.y);
    } TEST_END();

    TEST_CASE("Commander 13. A fortified flank or two recent casualties redirect reinforcements") {
        for (int scenario = 0; scenario < 3; ++scenario) {
            sim::SimulationEngine sim;
            empty_field(sim);
            add_pile(sim, 28, 10, 40, 50);
            add_pile(sim, 12, 14, 30, 5);
            const auto first = sim.spawn_unit(0, sim::AntType::Worker, {26, 10});
            const auto second = sim.spawn_unit(0, sim::AntType::Worker, {26, 11});
            Rig rig(sim, 0, Level::Hard, std::make_unique<CommanderBot>(Level::Hard), 1, 1);
            rig.tick();
            sim.kill_unit(first);
            sim.kill_unit(second);
            if (scenario == 1) {
                sim.spawn_unit(1, sim::AntType::Combat, {28, 9});
                sim.spawn_unit(1, sim::AntType::Combat, {27, 9});
            }
            rig.run(scenario == 2 ? 600 : 50);
            const auto backup = sim.spawn_unit(0, sim::AntType::Worker, {10, 12});
            rig.run(60);
            bool moved = false;
            for (const auto& e : rig.sent) {
                const auto& c = e.second;
                if (c.ants.size() != 1 || c.ants.front() != backup) continue;
                ASSERT_TRUE(pile_of_tile(rig.map(), 2, {c.tile_x, c.tile_y}) == (scenario == 2 ? 0 : 1));
                moved = true;
                break;
            }
            ASSERT_TRUE(moved);
        }
    } TEST_END();

    TEST_CASE("Commander 14. Low food cuts the invasion bridge ahead and raids the richest opponent behind") {
        for (bool ahead : {true, false}) {
            sim::SimulationEngine sim;
            empty_field(sim);
            add_pile(sim, 18, 14, 2, 10);
            sim.set_player_score(0, ahead ? 900 : 100);
            sim.set_player_score(1, 300);
            sim.set_player_score(2, 600);
            for (int y = 0; y < 60; ++y) sim.set_terrain(24, y, sim::TERRAIN_WATER);
            const TileCoord crossing{24, 9};
            sim.grid_mut().set_bridge_at(crossing, 4, 3600);
            sim.spawn_unit(0, sim::AntType::Swimmer, {23, 9});
            sim.spawn_unit(0, sim::AntType::Thief, {12, 42});
            sim.spawn_unit(0, sim::AntType::Combat, {15, 15});
            Rig rig(sim, 0, Level::Hard, std::make_unique<CommanderBot>(Level::Hard), 1, 1);
            rig.run(200);
            ASSERT_TRUE(rig.as<CommanderBot>().goal() == ColonyGoal::Endgame);
            ASSERT_TRUE(!rig.sent.empty());
            const auto& order = rig.sent.front().second;
            ASSERT_TRUE(order.type == CommandType::GroupSpecial);
            const auto expected = ahead ? crossing : rig.map().hill(2).entrance;
            ASSERT_TRUE(order.tile_x == expected.x && order.tile_y == expected.y);
            ASSERT_TRUE(sim.grid().get_cell(crossing).has_completed_bridge() != ahead);
            if (!ahead) ASSERT_TRUE(sim.get_player_score(2) < 600);
        }
    } TEST_END();

    TEST_CASE("Commander 15. Allied harvesters or a fortified frontier leave the home reserve open") {
        for (int scenario = 0; scenario < 3; ++scenario) {
            sim::SimulationEngine sim;
            empty_field(sim);
            sim.set_player_score(0, 300);
            sim.set_player_eggs(0, 0);
            add_pile(sim, 28, 10, 40, 50);
            add_pile(sim, 12, 14, 30, 5);
            sim.spawn_unit(0, sim::AntType::Worker, {10, 12});
            if (scenario == 1) {
                sim.form_alliance(0, 2);
                sim.spawn_unit(2, sim::AntType::Worker, {26, 10});
                sim.spawn_unit(2, sim::AntType::Worker, {26, 11});
            } else if (scenario == 2) {
                sim.spawn_unit(1, sim::AntType::Combat, {27, 10});
                sim.spawn_unit(1, sim::AntType::Combat, {27, 11});
            }
            Rig rig(sim, 0, Level::Hard, std::make_unique<CommanderBot>(Level::Hard), 1, 1);
            rig.run(3);
            ASSERT_TRUE(!rig.sent.empty());
            const auto& order = rig.sent.front().second;
            ASSERT_TRUE(pile_of_tile(rig.map(), 2, {order.tile_x, order.tile_y}) == (scenario ? 1 : 0));
        }
    } TEST_END();

    TEST_CASE("Commander 16. A trailing colony builds across water before stealing points") {
        sim::SimulationEngine sim;
        empty_field(sim);
        sim.set_player_score(1, 600);
        for (int y = 0; y < 60; ++y) sim.set_terrain(24, y, sim::TERRAIN_WATER);
        sim.spawn_unit(0, sim::AntType::Swimmer, {23, 9});
        sim.spawn_unit(0, sim::AntType::Thief, {20, 9});
        Rig rig(sim, 0, Level::Hard, std::make_unique<CommanderBot>(Level::Hard), 1, 1);
        rig.run(1000);
        ASSERT_TRUE(!rig.sent.empty());
        ASSERT_TRUE(rig.sent.front().second.tile_x == 24);
        ASSERT_TRUE(sim.get_player_score(1) < 600);
    } TEST_END();

    TEST_CASE("Commander 17. Hard stages carriers at the doorway with one selection per release") {
        sim::SimulationEngine sim;
        sim.init_test_world(60, 60, 5, 14400 * sim::TICK_MS);
        sim.grid_mut().set_anthill(0, {26, 26});
        sim.grid_mut().set_anthill(1, {4, 4});
        for (int i = 0; i < 6; ++i) {
            const auto id = sim.spawn_unit(0, sim::AntType::Worker, {23 + i, 20});
            sim.set_unit_holding_for_scenario(id, 50);
        }
        Rig rig(sim, 0, Level::Hard, std::make_unique<CommanderBot>(Level::Hard));
        rig.run(600);
        const auto& hill = rig.map().hill(0);
        bool staged = false, entered = false;
        uint64_t prev = 0;
        for (const auto& sent : rig.sent) {
            ASSERT_TRUE(sent.first > prev);
            prev = sent.first;
            const TileCoord t{sent.second.tile_x, sent.second.tile_y};
            staged |= t.y == hill.queue.y && t.chebyshev_dist(hill.queue) <= 1;
            entered |= t == hill.entrance;
        }
        ASSERT_TRUE(staged && entered);
        ASSERT_TRUE(sim.get_player_score(0) >= 200);
        ASSERT_TRUE(rig.as<CommanderBot>().stats().simultaneous_violations == 0);
    } TEST_END();

    TEST_CASE("Commander 18. An isolated worker takes a local hat and an opening releases harvesters") {
        for (bool outer : {false, true}) {
            sim::SimulationEngine sim;
            empty_field(sim);
            for (uint32_t y = 0; y < 60; ++y) sim.grid_mut().place_firewall(20, y, 1);
            add_pile(sim, 27, 12, 20, 5);
            sim.spawn_unit(0, sim::AntType::Worker, {outer ? 22 : 14, 12});
            if (outer) {
                sim.grid_mut().place_bomb(20, 40, 1);
                sim.grid_mut().place_powerup(23, 12, 5);
            }
            Rig rig(sim, 0, Level::Hard, std::make_unique<CommanderBot>(Level::Hard));
            rig.run(40);
            if (outer) {
                ASSERT_TRUE(!rig.sent.empty());
                ASSERT_TRUE(rig.sent.front().second.tile_x == 23 && rig.sent.front().second.tile_y == 12);
            } else {
                ASSERT_TRUE(rig.sent.empty());
                sim.grid_mut().clear_firewall(20, 12);
                rig.run(900);
                ASSERT_TRUE(sim.get_player_score(0) > 0);
            }
        }
    } TEST_END();

    TEST_CASE("Commander 19. A blocked thief takes a useful hat or harvests on this side") {
        for (bool hat : {false, true}) {
            sim::SimulationEngine sim;
            empty_field(sim);
            sim.set_player_score(1, 500);
            for (uint32_t y = 0; y < 60; ++y) sim.grid_mut().place_firewall(30, y, 1);
            sim.spawn_unit(0, sim::AntType::Thief, {15, 12});
            add_pile(sim, 18, 12, 20, 5);
            if (hat) sim.grid_mut().place_powerup(15, 13, 5);
            Rig rig(sim, 0, Level::Hard, std::make_unique<CommanderBot>(Level::Hard));
            rig.tick();
            ASSERT_TRUE(rig.proposed.size() == 1);
            if (hat) ASSERT_TRUE(rig.proposed.front().second.tile_y == 13);
            else ASSERT_TRUE(!harvest_targets(rig, sim, 0, 1).empty());
        }
    } TEST_END();

    TEST_CASE("Commander 20. A worker attacks a stranded adjacent thief") {
        sim::SimulationEngine sim;
        empty_field(sim);
        sim.spawn_unit(0, sim::AntType::Worker, {15, 12});
        sim.spawn_unit(1, sim::AntType::Thief, {16, 12});
        Rig rig(sim, 0, Level::Hard, std::make_unique<CommanderBot>(Level::Hard));
        rig.tick();
        ASSERT_TRUE(rig.proposed_count(CommandType::GroupAttack) == 1);
    } TEST_END();

    TEST_CASE("Commander 21. A healing member leaves two ready fighters to engage distant 187 enemies") {
        sim::SimulationEngine sim;
        sim.set_game_mode(sim::GameMode::Kills187);
        empty_field(sim);
        sim.set_hill_open_187(true);
        const auto hurt = sim.spawn_unit(0, sim::AntType::Worker, {24, 25});
        sim.get_unit(hurt).hp = 1;
        sim.spawn_unit(0, sim::AntType::Worker, {25, 25});
        sim.spawn_unit(0, sim::AntType::Worker, {26, 25});
        sim.spawn_unit(1, sim::AntType::Worker, {40, 25});
        sim.spawn_unit(1, sim::AntType::Worker, {41, 25});
        Rig rig(sim, 0, Level::Hard, std::make_unique<CommanderBot>(Level::Hard));
        rig.run(100);
        ASSERT_TRUE(rig.sent.size() >= 2);
        ASSERT_TRUE(rig.sent.front().second.ants.front() == hurt);
        ASSERT_TRUE(rig.sent[1].second.type == CommandType::GroupAttack);
        ASSERT_TRUE(rig.sent[1].second.ants.size() == 2);
        for (auto id : rig.sent[1].second.ants) ASSERT_TRUE(id != hurt);
    } TEST_END();

    TEST_CASE("Commander 22. A safe heal trip banks nearby food but a pursuer cancels the stop") {
        for (bool chased : {false, true}) {
            sim::SimulationEngine sim;
            empty_field(sim);
            const auto hurt = sim.spawn_unit(0, sim::AntType::Worker, {16, 3});
            sim.get_unit(hurt).hp = 1;
            add_pile(sim, 9, 3, 20, 5);
            if (chased) sim.spawn_unit(1, sim::AntType::Combat, {18, 3});
            Rig rig(sim, 0, Level::Hard, std::make_unique<CommanderBot>(Level::Hard), 1, 1);
            rig.run(400);
            ASSERT_TRUE(!rig.sent.empty());
            const auto& first = rig.sent.front().second;
            const TileCoord goal{first.tile_x, first.tile_y};
            ASSERT_TRUE(first.ants.front() == hurt);
            if (chased) { ASSERT_TRUE(goal == rig.map().hill(0).entrance); }
            else {
                ASSERT_TRUE(goal.x == 9 && goal.y == 3);
                ASSERT_TRUE(sim.get_player_score(0) > 0);
            }
            ASSERT_TRUE(sim.get_unit(hurt).hp > 1);
        }
    } TEST_END();

    TEST_CASE("Commander 23. A pilot takes the far Swimmer and opens a walking route for workers") {
        sim::SimulationEngine sim;
        empty_field(sim);
        for (int y = 0; y < 60; ++y) sim.set_terrain(20, y, sim::TERRAIN_WATER);
        const auto pilot = sim.spawn_unit(0, sim::AntType::Bomber, {18, 10});
        sim.spawn_unit(0, sim::AntType::Worker, {12, 8});
        sim.spawn_unit(0, sim::AntType::Worker, {13, 8});
        sim.grid_mut().place_powerup(23, 10, 5);
        add_pile(sim, 25, 8, 40, 10);
        Rig rig(sim, 0, Level::Hard, std::make_unique<CommanderBot>(Level::Hard), 1, 1);
        rig.run(1800);
        ASSERT_TRUE(sim.get_unit(pilot).type == sim::AntType::Swimmer);
        bool bridge = false;
        std::set<uint32_t> walkers;
        for (const auto& sent : rig.sent) {
            const auto& c = sent.second;
            if (c.ants.empty()) continue;
            if (c.ants.front() == pilot && c.type == CommandType::GroupSpecial && c.tile_x == 20) bridge = true;
            if (bridge && c.type == CommandType::GroupMove && c.tile_x > 20) {
                for (const auto id : c.ants) if (id != pilot) walkers.insert(id);
            }
        }
        ASSERT_TRUE(bridge && walkers.size() == 2);
        ASSERT_TRUE(sim.get_player_score(0) > 0);
    } TEST_END();

    TEST_CASE("Commander 24. Reinforce an outnumbered ally with one nearby group") {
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
        Rig rig(sim, 0, Level::Hard, assisting_commander(), 1, 1);
        rig.tick();
        ASSERT_TRUE(rig.proposed.size() == 1);
        const auto& order = rig.proposed.front().second;
        ASSERT_TRUE(order.type == CommandType::GroupAttack && order.ants.size() == 2);
        ASSERT_TRUE(order.tile_x == 20 && order.tile_y == 10);
    } TEST_END();

    TEST_CASE("Commander 25. Intercept a thief or protect the allied raid approach with fire") {
        for (bool fire : {false, true}) {
            sim::SimulationEngine sim;
            empty_field(sim);
            sim.form_alliance(0, 2);
            sim.set_player_score(2, 500);
            sim.spawn_unit(0, fire ? sim::AntType::Fire : sim::AntType::Worker, {9, 52});
            sim.spawn_unit(1, sim::AntType::Thief, {16, 52});
            Rig rig(sim, 0, Level::Hard, assisting_commander(), 1, 1);
            rig.tick();
            ASSERT_TRUE(rig.proposed.size() == 1);
            const auto& order = rig.proposed.front().second;
            if (fire) {
                ASSERT_TRUE(order.type == CommandType::GroupSpecial && order.tile_x == 8);
                ASSERT_TRUE(order.tile_y >= 51 && order.tile_y <= 53);
            } else {
                ASSERT_TRUE(order.type == CommandType::GroupAttack && order.tile_x == 16 && order.tile_y == 52);
            }
        }
    } TEST_END();

    TEST_CASE("Commander 26. Free utility hats lead back to food and a deposit") {
        for (auto type : {sim::AntType::Fire, sim::AntType::Combat, sim::AntType::Bomber, sim::AntType::Swimmer}) {
            sim::SimulationEngine sim;
            empty_field(sim);
            if (type == sim::AntType::Swimmer) sim.set_terrain(26, 26, sim::TERRAIN_WATER);
            const auto id = sim.spawn_unit(0, sim::AntType::Worker, {11, 10});
            sim.grid_mut().place_powerup(13, 10, static_cast<uint8_t>(type));
            add_pile(sim, 16, 10, 20, 10);
            Rig rig(sim, 0, Level::Hard, std::make_unique<CommanderBot>(Level::Hard), 1, 1);
            rig.run(1100);
            ASSERT_TRUE(sim.get_unit(id).type == type);
            ASSERT_TRUE(sim.get_player_score(0) > 0);
        }
    } TEST_END();

    TEST_CASE("Commander 27. Cover the exit while a thief is inside the allied mound") {
        sim::SimulationEngine sim;
        empty_field(sim);
        sim.form_alliance(0, 2);
        sim.set_player_score(2, 500);
        sim.spawn_unit(0, sim::AntType::Worker, {12, 52});
        sim.spawn_unit(1, sim::AntType::Thief, {7, 52});
        Rig rig(sim, 0, Level::Hard, assisting_commander(), 1, 1);
        rig.tick();
        ASSERT_TRUE(rig.proposed.size() == 1);
        const auto& order = rig.proposed.front().second;
        ASSERT_TRUE(order.type == CommandType::GroupMove && order.tile_x == 8);
    } TEST_END();

    TEST_CASE("Commander 28. A stunned pilot can start a flight immediately") {
        sim::SimulationEngine sim;
        empty_field(sim);
        for (int y = 0; y < 60; ++y) sim.set_terrain(20, y, sim::TERRAIN_WATER);
        const auto id = sim.spawn_unit(0, sim::AntType::Bomber, {18, 10});
        sim.grid_mut().place_powerup(23, 10, 5);
        add_pile(sim, 25, 8, 40, 10);
        Rig rig(sim, 0, Level::Hard, std::make_unique<CommanderBot>(Level::Hard), 1, 1);
        rig.after_sim_tick = [&] { sim.get_unit(id).state = sim::UnitState::Stunned; };
        rig.tick();
        ASSERT_TRUE(rig.proposed.size() == 1);
        ASSERT_TRUE(rig.proposed.front().second.ants.front() == id);
    } TEST_END();

    TEST_CASE("Commander 29. Nearby Swimmer hats have independent claims") {
        sim::SimulationEngine sim;
        empty_field(sim);
        for (int y = 0; y < 60; ++y) sim.set_terrain(20, y, sim::TERRAIN_WATER);
        for (int y : {10, 15}) {
            sim.spawn_unit(0, sim::AntType::Worker, {15, y});
            sim.grid_mut().place_powerup(16, y, 5);
        }
        add_pile(sim, 25, 8, 40, 10);
        Rig rig(sim, 0, Level::Hard, std::make_unique<CommanderBot>(Level::Hard), 1, 1);
        rig.run(55);
        std::set<int> claimed;
        for (const auto& entry : rig.sent) if (entry.second.tile_x == 16) claimed.insert(entry.second.tile_y);
        ASSERT_TRUE(claimed.size() == 2);
    } TEST_END();

    TEST_CASE("Commander 30. Adjacent contact skips a thief protected by the mound") {
        sim::SimulationEngine sim;
        empty_field(sim);
        sim.spawn_unit(0, sim::AntType::Combat, {49, 6});
        sim.spawn_unit(1, sim::AntType::Thief, {50, 6});
        const auto target = sim.spawn_unit(1, sim::AntType::Worker, {48, 6});
        sim.get_unit(target).hp = 2;
        add_pile(sim, 18, 10, 40, 10);
        Rig rig(sim, 0, Level::Hard, std::make_unique<CommanderBot>(Level::Hard), 1, 1);
        rig.tick();
        ASSERT_TRUE(rig.proposed.size() == 1);
        ASSERT_TRUE(rig.proposed.front().second.type == CommandType::GroupAttack);
        ASSERT_TRUE(rig.proposed.front().second.tile_x == 48);
    } TEST_END();

    TEST_CASE("Commander 31. A bridge blocker steps onto land for a loaded thief") {
        sim::SimulationEngine sim;
        empty_field(sim);
        for (int y = 0; y < 60; ++y) sim.set_terrain(20, y, sim::TERRAIN_WATER);
        sim.grid_mut().set_bridge_at({20, 10}, 4, 3600);
        const auto empty = sim.spawn_unit(0, sim::AntType::Worker, {20, 10});
        const auto thief = sim.spawn_unit(0, sim::AntType::Thief, {23, 10});
        sim.set_unit_holding_for_scenario(thief, 50);
        add_pile(sim, 25, 8, 40, 10);
        Rig rig(sim, 0, Level::Hard, std::make_unique<CommanderBot>(Level::Hard), 1, 1);
        rig.tick();
        ASSERT_TRUE(rig.proposed.size() == 1);
        const auto& c = rig.proposed.front().second;
        ASSERT_TRUE(c.type == CommandType::GroupMove && c.ants.front() == empty);
        ASSERT_TRUE(c.tile_x != 20 && !sim.grid().get_cell({c.tile_x, c.tile_y}).has_any_bridge());
    } TEST_END();

    TEST_CASE("Commander 32. Two isolated pilots fly to different Swimmers") {
        sim::SimulationEngine sim;
        empty_field(sim);
        for (int y = 0; y < 60; ++y) {
            sim.set_terrain(20, y, sim::TERRAIN_WATER);
            sim.set_terrain(35, y, sim::TERRAIN_WATER);
        }
        const auto left = sim.spawn_unit(0, sim::AntType::Bomber, {18, 10});
        const auto right = sim.spawn_unit(0, sim::AntType::Bomber, {37, 20});
        sim.grid_mut().place_powerup(23, 10, 5);
        sim.grid_mut().place_powerup(32, 20, 5);
        add_pile(sim, 26, 8, 40, 10);
        Rig rig(sim, 0, Level::Hard, std::make_unique<CommanderBot>(Level::Hard), 1, 1);
        rig.run(900);
        ASSERT_TRUE(sim.get_unit(left).type == sim::AntType::Swimmer);
        ASSERT_TRUE(sim.get_unit(right).type == sim::AntType::Swimmer);
    } TEST_END();

    TEST_CASE("Commander 33. Allied packs pick the enemy both can reach first") {
        for (uint8_t seat : {uint8_t{0}, uint8_t{2}}) {
            sim::SimulationEngine sim;
            sim.set_game_mode(sim::GameMode::Kills187);
            empty_field(sim);
            sim.form_alliance(0, 2);
            for (int x : {15, 16}) {
                sim.spawn_unit(0, sim::AntType::Worker, {x, 10});
                sim.spawn_unit(2, sim::AntType::Worker, {x, 40});
            }
            for (int y : {10, 25, 40}) sim.spawn_unit(1, sim::AntType::Worker, {23, y});
            Rig rig(sim, seat, Level::Hard, std::make_unique<CommanderBot>(Level::Hard), 1, 1);
            rig.tick();
            ASSERT_TRUE(rig.proposed.size() == 1);
            const auto& order = rig.proposed.front().second;
            ASSERT_TRUE(order.type == CommandType::GroupAttack && order.ants.size() == 2);
            ASSERT_TRUE(order.tile_x == 23 && order.tile_y == 25);
        }
    } TEST_END();

    TEST_CASE("Commander 34. A hostile fighter at the allied entrance draws nearby reinforcements") {
        sim::SimulationEngine sim;
        empty_field(sim);
        sim.form_alliance(0, 2);
        sim.spawn_unit(0, sim::AntType::Combat, {21, 52});
        sim.spawn_unit(0, sim::AntType::Combat, {22, 52});
        sim.spawn_unit(0, sim::AntType::Worker, {38, 52});
        sim.spawn_unit(1, sim::AntType::Combat, {10, 52});
        Rig rig(sim, 0, Level::Hard, std::make_unique<CommanderBot>(Level::Hard), 1, 1);
        rig.tick();
        ASSERT_TRUE(rig.proposed.size() == 1);
        const auto& order = rig.proposed.front().second;
        ASSERT_TRUE(order.type == CommandType::GroupAttack && order.ants.size() == 2);
        ASSERT_TRUE(order.tile_x == 10 && order.tile_y == 52);
    } TEST_END();
    TEST_CASE("Commander P16.1 The carrier holding the hill queue goes in before a nearer one") {
        for (const bool honor : {false, true}) {
            QueueScene scene;
            const MapInfo map(scene.sim);
            GateTask::Params p;
            p.honor_queue = honor;
            GateTask gate(1, p);
            AntLedger ledger;
            const auto look = gate_look(scene.sim, gate, ledger, map);
            if (!honor) {
                // StandardBot's rule is unchanged: the cheapest carrier is clicked.
                ASSERT_TRUE(look.entrance == scene.nearer);
                ASSERT_TRUE(gate.queued().empty());
                continue;
            }
            ASSERT_TRUE(look.entrance == scene.queued);
            ASSERT_TRUE(look.moved.count(scene.queued) == 0);
            ASSERT_TRUE(gate.queued() == std::vector<uint32_t>{scene.queued});
        }
    } TEST_END();

    TEST_CASE("Commander P16.2 A queued ant the engine sends in holds the gate and is never moved off the ring") {
        QueueScene scene(true);
        const MapInfo map(scene.sim);
        GateTask::Params p;
        p.honor_queue = true;
        GateTask gate(1, p);
        AntLedger ledger;
        // The entrance is taken: nobody is clicked in, and the queued ant keeps its place.
        auto look = gate_look(scene.sim, gate, ledger, map);
        ASSERT_TRUE(look.entrance == 0 && look.moved.count(scene.queued) == 0);
        ASSERT_TRUE(gate.queued() == std::vector<uint32_t>{scene.queued});
        // The blocker leaves and the queued ant walks in on its own: a click on the
        // nearer carrier would only be redirected to the ring behind it.
        const auto before = BotView::build(scene.sim, 0, &map);   // (a named view: the range of a temporary's member would dangle)
        for (const auto& a : before.mine())
            if (a.tile == map.hill(0).entrance) scene.sim.reset_unit_for_scenario(a.id, sim::AntType::Worker, {40, 40});
        scene.sim.apply_command(command_of(CommandType::GroupMove, 0, {scene.queued}, map.hill(0).entrance.x, map.hill(0).entrance.y));
        for (int i = 0; i < 30; ++i) {
            const auto view = BotView::build(scene.sim, 0, &map);
            const bool walking = std::any_of(view.mine().begin(), view.mine().end(), [&](const AntView& a) {
                return a.id == scene.queued && a.state == sim::UnitState::Walking;
            });
            if (walking) break;
            tick_all(scene.sim, 1);
        }
        look = gate_look(scene.sim, gate, ledger, map);
        ASSERT_TRUE(gate.engine_user() == scene.queued);
        ASSERT_TRUE(look.entrance == 0);
    } TEST_END();

    TEST_CASE("Commander P16.3 Home Cheerios wait while ordinary food is left") {
        for (const uint16_t reserve : {uint16_t{0}, uint16_t{30}}) {
            sim::SimulationEngine sim;
            sim.init_test_world(60, 60, 5, 14400 * sim::TICK_MS);
            sim.grid_mut().set_anthill(0, {26, 26});
            sim.grid_mut().set_anthill(1, {4, 50});
            sim.spawn_unit(1, sim::AntType::Worker, {6, 48});
            add_pile(sim, 27, 21, 10, 30);   // 0: Cheerios beside the hill, nobody else near
            add_pile(sim, 27, 9, 40, 25);    // 1: ordinary food further out
            sim.spawn_unit(0, sim::AntType::Worker, {27, 24});
            HarvestTask::Params p;
            p.reserve_value = reserve;
            const int pick = harvest_pick(sim, p, 2);
            ASSERT_TRUE(pick == (reserve ? 1 : 0));
        }
        // With nothing else left the reserve is eaten.
        sim::SimulationEngine sim;
        sim.init_test_world(60, 60, 5, 14400 * sim::TICK_MS);
        sim.grid_mut().set_anthill(0, {26, 26});
        sim.grid_mut().set_anthill(1, {4, 50});
        sim.spawn_unit(1, sim::AntType::Worker, {6, 48});
        add_pile(sim, 27, 21, 10, 30);
        sim.spawn_unit(0, sim::AntType::Worker, {27, 24});
        HarvestTask::Params p;
        p.reserve_value = 30;
        ASSERT_TRUE(harvest_pick(sim, p, 1) == 0);
    } TEST_END();

    TEST_CASE("Commander P16.4 Equal contested food goes before nearer food only we reach") {
        for (const uint32_t percent : {0u, 300u}) {
            sim::SimulationEngine sim;
            sim.init_test_world(60, 60, 5, 14400 * sim::TICK_MS);
            sim.grid_mut().set_anthill(0, {8, 26});
            sim.grid_mut().set_anthill(1, {48, 26});
            sim.spawn_unit(1, sim::AntType::Worker, {50, 24});
            add_pile(sim, 9, 17, 40, 25);    // 0: our side, nobody else near
            add_pile(sim, 30, 27, 40, 25);   // 1: the center, both hills about as near
            sim.spawn_unit(0, sim::AntType::Worker, {9, 23});
            HarvestTask::Params p;
            p.denial_order = true;
            p.contested_trip_percent = percent;
            const int pick = harvest_pick(sim, p, 2);
            ASSERT_TRUE(pick == (percent ? 1 : 0));
        }
    } TEST_END();

    TEST_CASE("Commander P16.5 Water knockback: strike from the land side or step there first") {
        for (const bool beside : {true, false}) {
            sim::SimulationEngine sim;
            empty_field(sim);
            for (int y = 0; y < 60; ++y)
                for (int x = 31; x <= 36; ++x) sim.set_terrain(x, y, sim::TERRAIN_WATER);
            const auto enemy = sim.spawn_unit(1, sim::AntType::Worker, {30, 20});
            const auto ant = sim.spawn_unit(0, sim::AntType::Combat, beside ? TileCoord{29, 20} : TileCoord{30, 22});
            Rig rig(sim, 0, Level::Hard, std::make_unique<CommanderBot>(Level::Hard), 1, 1);
            rig.tick();
            ASSERT_TRUE(!rig.proposed.empty());
            const auto& order = rig.proposed.front().second;
            ASSERT_TRUE(order.ants == std::vector<uint32_t>{ant});
            const auto& grid = sim.grid();
            if (beside) {
                // Punching east from (29,20) throws the victim into the river (Score play).
                ASSERT_TRUE(order.type == CommandType::GroupAttack && order.tile_x == 30 && order.tile_y == 20);
                ASSERT_TRUE(rig.as<CommanderBot>().stats().drown_strikes == 1);
            } else {
                // From the south the blow would throw it north along the bank: step to a land-side tile.
                ASSERT_TRUE(order.type == CommandType::GroupMove);
                const TileCoord stand{order.tile_x, order.tile_y};
                ASSERT_TRUE(stand.chebyshev_dist({30, 20}) == 1 && stand.x < 31);
                ASSERT_TRUE(kill_shot(grid, {30, 20}, 10, sim::AntType::Worker, stand, sim::AntType::Combat).kind == KillKind::Water);
                ASSERT_TRUE(rig.as<CommanderBot>().stats().drown_aims == 1);
            }
            (void)enemy;
        }
    } TEST_END();

    TEST_CASE("Commander P16.6 Never aim from a tile where another enemy could knock us into water") {
        sim::SimulationEngine sim;
        empty_field(sim);
        for (int y = 0; y < 60; ++y)
            for (int x = 31; x <= 36; ++x) sim.set_terrain(x, y, sim::TERRAIN_WATER);
        sim.spawn_unit(1, sim::AntType::Worker, {30, 20});
        // A guard west of every land-side tile: a punch there would throw us into the river.
        for (int y = 19; y <= 21; ++y) sim.spawn_unit(1, sim::AntType::Combat, {28, y});
        sim.spawn_unit(0, sim::AntType::Combat, {30, 22});
        Rig rig(sim, 0, Level::Hard, std::make_unique<CommanderBot>(Level::Hard), 1, 1);
        rig.tick();
        ASSERT_TRUE(rig.as<CommanderBot>().stats().drown_aims == 0);
    } TEST_END();

    TEST_CASE("Commander P16.7 A ready Combat squad keeps pressing scattered carriers") {
        sim::SimulationEngine world;
        empty_field(world);
        for (int x : {20, 21, 22}) world.spawn_unit(0, sim::AntType::Combat, {x, 20});
        add_pile(world, 12, 12, 100, 25);
        for (const TileCoord t : {TileCoord{30, 30}, TileCoord{40, 12}, TileCoord{12, 40}, TileCoord{34, 22}}) {
            const auto rival = world.spawn_unit(1, sim::AntType::Worker, t);
            world.set_unit_holding_for_scenario(rival, 25);
        }
        Rig rig(world, 0, Level::Hard, std::make_unique<CommanderBot>(Level::Hard), 1, 1);
        uint64_t samples = 0, idle = 0;
        for (int i = 0; i < 900; ++i) {
            rig.tick();
            const auto view = BotView::build(world, 0, &rig.map());
            if (std::none_of(view.others().begin(), view.others().end(), [](const AntView& e) { return e.hp > 0; })) break;
            for (const auto& a : view.mine()) {
                if (a.type != sim::AntType::Combat) continue;
                ++samples;
                if (a.idle() && !view.has_pending_path(a.id)) ++idle;
            }
        }
        ASSERT_TRUE(samples > 0);
        std::printf("    P16.7 combat idle %llu of %llu samples\n", static_cast<unsigned long long>(idle), static_cast<unsigned long long>(samples));
        ASSERT_TRUE(idle * 5 < samples);
        ASSERT_TRUE(rig.as<CommanderBot>().stats().peak_releases_1200 <= 100);
    } TEST_END();
    TEST_CASE("Commander P16.8 The Cheerio reserve switch holds the bank only when enabled") {
        for (const bool hold : {false, true}) {
            sim::SimulationEngine sim;
            empty_field(sim);
            add_pile(sim, 6, 12, 10, 30);    // 0: Cheerios beside our hill (4,4), nobody else near
            add_pile(sim, 6, 30, 40, 25);    // 1: ordinary food further out
            // Three ants: a short-handed colony would take the Cheerios for a hatch.
            for (int x : {5, 6, 7}) sim.spawn_unit(0, sim::AntType::Worker, {x, 10});
            auto bot = std::make_unique<CommanderBot>(Level::Hard);
            bot->set_cheerio_reserve(hold);
            Rig rig(sim, 0, Level::Hard, std::move(bot), 1, 1);
            int pick = -1;
            for (int i = 0; i < 60 && pick < 0; ++i) {
                rig.tick();
                for (const auto& sent : rig.proposed) {
                    if (sent.second.type != CommandType::GroupMove) continue;
                    pick = pile_of_tile(rig.map(), 2, {sent.second.tile_x, sent.second.tile_y});
                    if (pick >= 0) break;
                }
            }
            ASSERT_TRUE(pick == (hold ? 1 : 0));
        }
    } TEST_END();
    TEST_CASE("Commander P17.1 CommanderParams defaults are the Phase 16 constants") {
        for (const Level level : {Level::Easy, Level::Medium, Level::Hard}) {
            const auto p = CommanderParams::for_level(level);
            ASSERT_TRUE(p.goal_economy == 100 && p.goal_defend == 240 && p.goal_raid == 140 && p.raid_min_loot == 50);
            ASSERT_TRUE(p.goal_breach == 160 && p.goal_island == 135 && p.goal_endgame == 180 && p.goal_decisive == 400);
            ASSERT_TRUE(p.challenger_lead_percent == 125 && p.defend_ticks == 240 && p.contested_ticks == 240);
            ASSERT_TRUE(p.contested_fighters == 3 && p.eco_bonus == 55 && p.siege_breach_bonus == 45 && p.siege_bomber_pickup == 3);
            ASSERT_TRUE(p.contested_trip_percent == 300 && p.pack_per_target == 2 && p.pack_crowd == 3);
            ASSERT_TRUE(p.pack_hp_weight == BrawlParams{}.hp_weight && p.pack_regap_ticks == BrawlParams{}.regap_ticks);
            ASSERT_TRUE(p.chase_timeout_ticks == 160 && p.retaliate_ticks == 0 && p.drown_aim_tiles == 1 && p.rejoin_reach == 8);
            ASSERT_TRUE(!p.cheerio_reserve);
        }
        // Tuning keeps the level timing.
        auto tuned = CommanderParams::for_level(Level::Hard);
        tuned.goal_economy = 150;
        tuned.cadence = 1;
        CommanderBot bot(Level::Easy, CommanderStyle::Siege, tuned);
        ASSERT_TRUE(bot.params().goal_economy == 150);
        ASSERT_TRUE(bot.params().cadence == CommanderParams::for_level(Level::Easy).cadence);
        ASSERT_TRUE(bot.style() == CommanderStyle::Siege);
    } TEST_END();
    TEST_CASE("Commander P17.2 Knobs are set by name and refuse bad keys and values") {
        size_t count = 0;
        const CommanderKnob* knobs = commander_knobs(count);
        ASSERT_TRUE(count >= 15);
        std::set<std::string> names;
        for (size_t i = 0; i < count; ++i) names.insert(knobs[i].name);
        ASSERT_TRUE(names.size() == count);
        auto p = CommanderParams::for_level(Level::Hard);
        std::string err;
        ASSERT_TRUE(set_commander_param(p, "pack_crowd", 5, err) && p.pack_crowd == 5);
        ASSERT_TRUE(set_commander_param(p, "cheerio_reserve", 1, err) && p.cheerio_reserve);
        ASSERT_TRUE(!set_commander_param(p, "pack_crowd", 11, err) && p.pack_crowd == 5);
        ASSERT_TRUE(!set_commander_param(p, "goal_raid", -1, err));
        ASSERT_TRUE(!set_commander_param(p, "cadence", 1, err));
        ASSERT_TRUE(!set_commander_param(p, "nope", 1, err) && err.find("nope") != std::string::npos);
        CommanderStyle style = CommanderStyle::Auto;
        for (const char* name : {"auto", "balanced", "raider", "eco", "powerup", "siege", "thief"}) {
            ASSERT_TRUE(parse_commander_style(name, style));
            ASSERT_TRUE(std::string(commander_style_name(style)) == name);
        }
        ASSERT_TRUE(parse_commander_style("SIEGE", style) && style == CommanderStyle::Siege);
        ASSERT_TRUE(!parse_commander_style("wizard", style));
        ASSERT_TRUE(is_commander_kind("commander") && is_commander_kind("commander+pack_crowd=2"));
        ASSERT_TRUE(!is_commander_kind("commanderx") && !is_commander_kind("standard"));
    } TEST_END();
    TEST_CASE("Commander P17.3 The challenger lead is the Phase 16 5/4 rule at 125 percent") {
        for (uint32_t current = 1; current < 300; current += 7) {
            for (uint32_t best = current + 1; best < 400; best += 3) {
                CommanderPlan a, b;
                CommanderPlan::Scores s{};
                s[0] = current;
                a.select(s, 0, 0);
                b.select(s, 0, 0, 125);
                s[2] = best;
                const bool old_rule = !(4ull * best < 5ull * current);
                ASSERT_TRUE(a.select(s, 10, 0) == old_rule);
                ASSERT_TRUE(b.select(s, 10, 0, 125) == old_rule);
            }
        }
        CommanderPlan eager;
        CommanderPlan::Scores s{};
        s[0] = 100;
        eager.select(s, 0, 0, 101);
        s[1] = 101;
        ASSERT_TRUE(eager.select(s, 1, 0, 101));
    } TEST_END();
    TEST_CASE("Commander P18.1 Playbook and Cheerio knobs default off and are set by name") {
        const auto p = CommanderParams::for_level(Level::Hard);
        ASSERT_TRUE(p.playbooks == 0 && p.cheerio_situational == 0 && !p.cheerio_reserve);
        ASSERT_TRUE(p.playbook_fire == 120 && p.playbook_cutoff == 120 && p.playbook_eco == 100 && p.playbook_raid == 100);
        ASSERT_TRUE(p.playbook_stall_ticks == 1200 && p.playbook_pivot_percent == 40 && p.cutoff_trench_tiles == 3);
        size_t count = 0;
        const CommanderKnob* knobs = commander_knobs(count);
        std::set<std::string> names;
        for (size_t i = 0; i < count; ++i) names.insert(knobs[i].name);
        for (const char* name : {"playbooks", "playbook_eco", "playbook_raid", "playbook_fire", "playbook_cutoff", "playbook_stall_ticks",
                                 "playbook_pivot_percent", "fire_base_radius", "fire_min_traffic", "cutoff_min_food", "cutoff_min_detour",
                                 "cutoff_self_percent", "cutoff_trench_tiles", "cheerio_situational", "cheerio_tight_margin", "cheerio_threat_radius"})
            ASSERT_TRUE(names.count(name) == 1);
        auto q = p;
        std::string err;
        ASSERT_TRUE(set_commander_param(q, "playbooks", 1, err) && q.playbooks == 1);
        ASSERT_TRUE(!set_commander_param(q, "playbooks", 2, err));
        ASSERT_TRUE(!set_commander_param(q, "playbook_pivot_percent", 101, err));
        ASSERT_TRUE(set_commander_param(q, "cheerio_situational", 1, err) && q.cheerio_situational == 1);
        ASSERT_TRUE(std::string(playbook_name(Playbook::FireBurn)) == "fire_burn" && std::string(playbook_name(Playbook::Cutoff)) == "cutoff");
    } TEST_END();

    TEST_CASE("Commander P18.2 Fire Base-Burn lights walls at the enemy hill exit, never on our side") {
        sim::SimulationEngine sim;
        empty_field(sim);
        add_pile(sim, 6, 20, 40, 25);     // 0: our food, west
        add_pile(sim, 52, 30, 60, 25);    // 1: the enemy's food, south of its hill (50,4)
        for (const TileCoord t : {TileCoord{51, 26}, TileCoord{53, 27}}) {
            const auto rival = sim.spawn_unit(1, sim::AntType::Worker, t);
            sim.set_unit_holding_for_scenario(rival, 25);
        }
        sim.spawn_unit(0, sim::AntType::Worker, {6, 10});
        const auto torch = sim.spawn_unit(0, sim::AntType::Fire, {30, 10});
        Rig rig(sim, 0, Level::Hard, tuned_commander({{"playbooks", 1}}), 1, 1);
        bool chose = false, lit = false;
        for (int i = 0; i < 2400 && !lit; ++i) {
            rig.tick();
            auto& bot = rig.as<CommanderBot>();
            if (bot.playbook() == Playbook::FireBurn) chose = true;
            for (int y = 0; y < 60 && !lit; ++y)
                for (int x = 30; x < 60 && !lit; ++x) lit = sim.grid().has_fire_at({x, y});
        }
        ASSERT_TRUE(chose);
        ASSERT_TRUE(lit);
        ASSERT_TRUE(rig.as<CommanderBot>().stats().enemy_fires >= 1);
        // Every Ignite click went to the enemy's side: near its exit or its corridor, far from our hill and food.
        size_t ignites = 0;
        for (const auto& sent : rig.sent) {
            if (sent.second.type != CommandType::GroupSpecial || sent.second.ants != std::vector<uint32_t>{torch}) continue;
            const TileCoord t{sent.second.tile_x, sent.second.tile_y};
            // The only ignite on our side is the Phase 8 wall in front of our own thief hole (7,6).
            if (t.chebyshev_dist({7, 6}) <= 2) continue;
            ++ignites;
            ASSERT_TRUE(t.x >= 30 && t.chebyshev_dist({6, 20}) >= 8);
            ASSERT_TRUE(t.chebyshev_dist({51, 3}) <= 12 || t.chebyshev_dist({52, 30}) <= 30);
        }
        ASSERT_TRUE(ignites >= 1);
    } TEST_END();

    TEST_CASE("Commander P18.3 Bomber Food Cut-Off trenches the enemy's only gap, but never our own") {
        for (const bool shared : {false, true}) {
            sim::SimulationEngine sim;
            empty_field(sim);
            gap_wall(sim);
            add_pile(sim, 52, 40, 60, 25);                  // 0: the enemy's food, through the gap
            add_pile(sim, 6, shared ? 40 : 12, 40, 25);    // 1: ours: north of the wall, or also through the gap
            sim.spawn_unit(1, sim::AntType::Worker, {50, 8});
            sim.spawn_unit(0, sim::AntType::Worker, {6, 8});
            const auto bomber = sim.spawn_unit(0, sim::AntType::Bomber, {30, 12});
            Rig rig(sim, 0, Level::Hard, tuned_commander({{"playbooks", 1}}), 1, 1);
            bool chose = false, mined = false;
            for (int i = 0; i < 2400 && !mined; ++i) {
                rig.tick();
                auto& bot = rig.as<CommanderBot>();
                if (bot.playbook() == Playbook::Cutoff) {
                    chose = true;
                    ASSERT_TRUE(in_gap(bot.playbook_site()));
                }
                for (int y = 20; y <= 22; ++y)
                    for (int x = 50; x <= 51; ++x) mined = mined || sim.grid().has_bomb_at({x, y});
            }
            rig.run(40);
            if (!shared) {
                ASSERT_TRUE(chose && mined);
                ASSERT_TRUE(rig.as<CommanderBot>().stats().cutoff_bombs >= 1);
                ASSERT_TRUE(std::any_of(rig.sent.begin(), rig.sent.end(), [&](const auto& s) {
                    return s.second.type == CommandType::GroupSpecial && s.second.ants == std::vector<uint32_t>{bomber} &&
                        in_gap({s.second.tile_x, s.second.tile_y});
                }));
            } else {
                // Anti-self-trap: the gap is our only walk to food too.
                ASSERT_TRUE(!chose && !mined);
                ASSERT_TRUE(rig.as<CommanderBot>().stats().cutoff_bombs == 0);
            }
        }
    } TEST_END();

    TEST_CASE("Commander P18.4 A stalled raid pivots to another playbook; 187 never scores playbooks") {
        sim::SimulationEngine sim;
        empty_field(sim);
        add_pile(sim, 8, 24, 80, 25);
        add_pile(sim, 50, 30, 80, 25);
        sim.spawn_unit(1, sim::AntType::Worker, {52, 10});
        for (int x : {10, 11, 12}) sim.spawn_unit(0, sim::AntType::Combat, {x, 30});
        Rig rig(sim, 0, Level::Hard,
                tuned_commander({{"playbooks", 1}, {"playbook_raid", 200}, {"playbook_stall_ticks", 200}, {"playbook_pivot_percent", 40}}), 1, 1);
        bool raided = false, pivoted = false;
        for (int i = 0; i < 1200 && !pivoted; ++i) {
            rig.tick();
            const auto book = rig.as<CommanderBot>().playbook();
            if (book == Playbook::Raid) raided = true;
            else if (raided) pivoted = true;
        }
        ASSERT_TRUE(raided && pivoted);
        const auto& stats = rig.as<CommanderBot>().stats();
        ASSERT_TRUE(stats.playbook_stalls >= 1 && stats.playbook_switches >= 1);
        ASSERT_TRUE(rig.as<CommanderBot>().playbook() == Playbook::Eco);

        sim::SimulationEngine brawl;
        brawl.set_game_mode(sim::GameMode::Kills187);
        empty_field(brawl);
        for (int x : {10, 11, 12}) brawl.spawn_unit(0, sim::AntType::Combat, {x, 30});
        brawl.spawn_unit(1, sim::AntType::Worker, {52, 10});
        Rig fight(brawl, 0, Level::Hard, tuned_commander({{"playbooks", 1}, {"playbook_stall_ticks", 50}}), 1, 1);
        fight.run(600);
        ASSERT_TRUE(fight.as<CommanderBot>().playbook() == Playbook::Raid);
        ASSERT_TRUE(fight.as<CommanderBot>().stats().playbook_switches == 0);
    } TEST_END();

    TEST_CASE("Commander P18.5 The situational Cheerio reserve holds only under a threat") {
        for (const bool threat : {false, true}) {
            sim::SimulationEngine sim;
            empty_field(sim);
            add_pile(sim, 6, 12, 10, 30);    // 0: Cheerios beside our hill (4,4), nobody else near
            add_pile(sim, 6, 30, 40, 25);    // 1: ordinary food further out
            for (int x : {5, 6, 7}) sim.spawn_unit(0, sim::AntType::Worker, {x, 10});
            // A rival Thief beside our raid tile (7,6), or far away at its own hill.
            sim.spawn_unit(1, sim::AntType::Thief, threat ? TileCoord{12, 7} : TileCoord{52, 10});
            Rig rig(sim, 0, Level::Hard, tuned_commander({{"cheerio_situational", 1}}), 1, 1);
            int pick = -1;
            for (int i = 0; i < 60 && pick < 0; ++i) {
                rig.tick();
                for (const auto& sent : rig.proposed) {
                    if (sent.second.type != CommandType::GroupMove) continue;
                    pick = pile_of_tile(rig.map(), 2, {sent.second.tile_x, sent.second.tile_y});
                    if (pick >= 0) break;
                }
            }
            ASSERT_TRUE(pick == (threat ? 1 : 0));
            ASSERT_TRUE((rig.as<CommanderBot>().stats().cheerio_holds > 0) == threat);
        }
    } TEST_END();

    TEST_CASE("Commander P19.1 Escort and Cut-Off timing knobs have defaults and are set by name") {
        const auto p = CommanderParams::for_level(Level::Hard);
        ASSERT_TRUE(p.fire_escort_min == 1 && p.fire_escort_radius == 4);
        ASSERT_TRUE(p.cutoff_min_tick == 900 && p.cutoff_min_gain == 50 && p.cutoff_threat_radius == 5);
        size_t count = 0;
        const CommanderKnob* knobs = commander_knobs(count);
        std::set<std::string> names;
        for (size_t i = 0; i < count; ++i) names.insert(knobs[i].name);
        for (const char* name : {"fire_escort_min", "fire_escort_radius", "cutoff_min_tick", "cutoff_min_gain", "cutoff_threat_radius"})
            ASSERT_TRUE(names.count(name) == 1);
        auto q = p;
        std::string err;
        ASSERT_TRUE(set_commander_param(q, "fire_escort_min", 0, err) && q.fire_escort_min == 0);
        ASSERT_TRUE(!set_commander_param(q, "fire_escort_min", 5, err));
        ASSERT_TRUE(set_commander_param(q, "cutoff_min_tick", 0, err) && q.cutoff_min_tick == 0);
        ASSERT_TRUE(!set_commander_param(q, "cutoff_min_gain", 1001, err));
    } TEST_END();

    // The P18.2 field with an enemy Combat Ant at its exit (so the route is never clear) and our own
    // Combat Ant far to the south-west. Our Fire Ant starts on our half.
    struct BurnScene {
        sim::SimulationEngine sim;
        uint32_t torch{}, guard{};
        explicit BurnScene(bool own_guard) {
            empty_field(sim);
            add_pile(sim, 6, 20, 40, 25);
            add_pile(sim, 52, 30, 60, 25);
            for (const TileCoord t : {TileCoord{51, 26}, TileCoord{53, 27}}) {
                const auto rival = sim.spawn_unit(1, sim::AntType::Worker, t);
                sim.set_unit_holding_for_scenario(rival, 25);
            }
            sim.spawn_unit(1, sim::AntType::Combat, {46, 14});
            sim.spawn_unit(0, sim::AntType::Worker, {6, 10});
            torch = sim.spawn_unit(0, sim::AntType::Fire, {20, 10});
            if (own_guard) guard = sim.spawn_unit(0, sim::AntType::Combat, {8, 40});
        }
    };

    TEST_CASE("Commander P19.2 Fire Base-Burn waits for its Combat escort before entering enemy ground") {
        for (const int64_t need : {int64_t{1}, int64_t{0}}) {
            BurnScene f(true);
            Rig rig(f.sim, 0, Level::Hard, tuned_commander({{"playbooks", 1}, {"fire_escort_min", need}}), 1, 1);
            size_t deep_ignites = 0, lone_ignites = 0;
            bool chose = false;
            for (int i = 0; i < 3600 && deep_ignites == 0; ++i) {
                const size_t before = rig.proposed.size();
                rig.tick();
                if (rig.as<CommanderBot>().playbook() == Playbook::FireBurn) chose = true;
                for (size_t k = before; k < rig.proposed.size(); ++k) {
                    const auto& c = rig.proposed[k].second;
                    if (c.type != CommandType::GroupSpecial || c.ants != std::vector<uint32_t>{f.torch} || c.tile_x < 30) continue;
                    ++deep_ignites;
                    const auto* guard = snapshot_of(f.sim, f.guard);
                    const auto* torch = snapshot_of(f.sim, f.torch);
                    if (!alive(f.sim, f.guard) || !torch ||
                        TileCoord{guard->tile_x, guard->tile_y}.chebyshev_dist({torch->tile_x, torch->tile_y}) > 4) ++lone_ignites;
                }
            }
            ASSERT_TRUE(chose);
            ASSERT_TRUE(deep_ignites >= 1);
            const auto& stats = rig.as<CommanderBot>().stats();
            if (need) {
                // Escorted: every Ignite click on the enemy's half left with our Combat Ant beside the Fire Ant.
                ASSERT_TRUE(lone_ignites == 0);
            } else {
                // fire_escort_min 0 plays Phase 18: the lone Fire Ant walks in at once.
                ASSERT_TRUE(lone_ignites >= 1);
                ASSERT_TRUE(stats.fire_escort_waits == 0);
            }
        }
    } TEST_END();

    TEST_CASE("Commander P19.3 A lone Fire Ant never walks into a guarded enemy exit") {
        BurnScene f(false);
        // A FireBurn score high enough to be chosen even though no escort can come.
        Rig rig(f.sim, 0, Level::Hard, tuned_commander({{"playbooks", 1}, {"playbook_fire", 250}, {"playbook_eco", 40}}), 1, 1);
        for (int i = 0; i < 2400; ++i) {
            const size_t before = rig.proposed.size();
            rig.tick();
            for (size_t k = before; k < rig.proposed.size(); ++k) {
                const auto& c = rig.proposed[k].second;
                // No Ignite click on the enemy's half while its Combat Ant guards the exit.
                ASSERT_TRUE(!(c.type == CommandType::GroupSpecial && c.ants == std::vector<uint32_t>{f.torch} && c.tile_x >= 30));
            }
        }
        // The Fire Ant held for an escort that never came instead of walking in alone.
        ASSERT_TRUE(rig.as<CommanderBot>().stats().fire_escort_waits >= 1);
        ASSERT_TRUE(rig.as<CommanderBot>().stats().enemy_fires == 0);
    } TEST_END();

    TEST_CASE("Commander P19.4 Bomber Cut-Off waits for the opening economy and aborts from a guarded gap") {
        for (const bool guarded : {false, true}) {
            sim::SimulationEngine sim;
            empty_field(sim);
            gap_wall(sim);
            add_pile(sim, 52, 40, 60, 25);
            add_pile(sim, 6, 12, 40, 25);
            sim.spawn_unit(1, sim::AntType::Worker, {50, 8});
            if (guarded) sim.spawn_unit(1, sim::AntType::Combat, {51, 25});
            sim.spawn_unit(0, sim::AntType::Worker, {6, 8});
            const auto bomber = sim.spawn_unit(0, sim::AntType::Bomber, {30, 12});
            Rig rig(sim, 0, Level::Hard, tuned_commander({{"playbooks", 1}}), 1, 1);
            bool mined = false;
            uint64_t first_cut = 0;
            for (int i = 0; i < 3600 && !mined; ++i) {
                rig.tick();
                if (rig.as<CommanderBot>().playbook() == Playbook::Cutoff && !first_cut) first_cut = sim.current_tick();
                for (int y = 20; y <= 22; ++y)
                    for (int x = 50; x <= 51; ++x) mined = mined || sim.grid().has_bomb_at({x, y});
            }
            const auto& stats = rig.as<CommanderBot>().stats();
            if (!guarded) {
                ASSERT_TRUE(first_cut >= 900);
                ASSERT_TRUE(mined && stats.cutoff_aborts == 0);
            } else {
                // The Bomber turned back home instead of mining under the enemy Combat Ant.
                ASSERT_TRUE(!mined && stats.cutoff_bombs == 0);
                ASSERT_TRUE(stats.cutoff_aborts >= 1);
                ASSERT_TRUE(std::any_of(rig.sent.begin(), rig.sent.end(), [&](const auto& s) {
                    return s.second.type == CommandType::GroupMove && s.second.ants == std::vector<uint32_t>{bomber} && s.second.tile_y < 20;
                }));
            }
        }
    } TEST_END();

    TEST_CASE("Commander P20.1 Team and rush guard knobs have defaults and are set by name") {
        const auto p = CommanderParams::for_level(Level::Hard);
        ASSERT_TRUE(p.team_coord == 1 && p.team_yield_percent == 80 && p.team_pile_crowd == 3 && p.team_defend_radius == 18);
        ASSERT_TRUE(p.team_focus_radius == 5 && p.team_assist_reach == 10 && p.team_worker_fights == 0);
        ASSERT_TRUE(p.rush_guard == 1 && p.rush_window_ticks == 3600 && p.rush_radius == 14 && p.rush_line_radius == 3 && p.rush_defenders == 2);
        size_t count = 0;
        const CommanderKnob* knobs = commander_knobs(count);
        std::set<std::string> names;
        for (size_t i = 0; i < count; ++i) names.insert(knobs[i].name);
        ASSERT_TRUE(names.size() == count);
        for (const char* name : {"team_coord", "team_yield_percent", "team_pile_crowd", "team_defend_radius", "team_focus_radius",
                                 "team_assist_reach", "team_worker_fights", "rush_guard", "rush_window_ticks", "rush_radius",
                                 "rush_line_radius", "rush_defenders"})
            ASSERT_TRUE(names.count(name) == 1);
        auto q = p;
        std::string err;
        ASSERT_TRUE(set_commander_param(q, "team_coord", 0, err) && q.team_coord == 0);
        ASSERT_TRUE(!set_commander_param(q, "team_coord", 2, err));
        ASSERT_TRUE(set_commander_param(q, "rush_guard", 0, err) && q.rush_guard == 0);
        ASSERT_TRUE(!set_commander_param(q, "rush_defenders", 6, err));
    } TEST_END();

    TEST_CASE("Commander P20.2 A pile the ally works from much nearer is left to it") {
        for (const int64_t coord : {int64_t{1}, int64_t{0}}) {
            sim::SimulationEngine sim;
            empty_field(sim);
            sim.form_alliance(0, 2);
            add_pile(sim, 8, 34, 80, 60);     // 0: rich, but beside the ally's hill (4,50), where an ally Worker works
            add_pile(sim, 30, 10, 80, 10);    // 1: poorer, on our side of the field
            sim.spawn_unit(2, sim::AntType::Worker, {9, 36});
            for (int x : {6, 7}) sim.spawn_unit(0, sim::AntType::Worker, {x, 10});
            Rig rig(sim, 0, Level::Hard, tuned_commander({{"team_coord", coord}}), 1, 1);
            int pick = -1;
            for (int i = 0; i < 60 && pick < 0; ++i) {
                rig.tick();
                for (const auto& sent : rig.proposed) {
                    if (sent.second.type != CommandType::GroupMove) continue;
                    pick = pile_of_tile(rig.map(), 2, {sent.second.tile_x, sent.second.tile_y});
                    if (pick >= 0) break;
                }
            }
            // Phase 19 races the ally to the rich pile; Phase 20 takes the food the ally does not work.
            ASSERT_TRUE(pick == (coord ? 1 : 0));
            ASSERT_TRUE((rig.as<CommanderBot>().stats().team_yields > 0) == (coord != 0));
        }
    } TEST_END();

    TEST_CASE("Commander P20.3 Free Combat Ants answer a raid on the ally's hill while ours is quiet") {
        for (const int64_t coord : {int64_t{1}, int64_t{0}}) {
            sim::SimulationEngine sim;
            empty_field(sim);
            sim.form_alliance(0, 2);
            add_pile(sim, 30, 10, 80, 10);
            const auto raider = sim.spawn_unit(1, sim::AntType::Combat, {7, 48});    // at the ally's hill (4,50)
            const auto guard = sim.spawn_unit(0, sim::AntType::Combat, {8, 32});     // 16 tiles away: beyond the Phase 19 assist
            sim.spawn_unit(0, sim::AntType::Worker, {6, 10});
            Rig rig(sim, 0, Level::Hard, tuned_commander({{"team_coord", coord}}), 1, 1);
            bool answered = false;
            for (int i = 0; i < 40 && !answered; ++i) {
                rig.tick();
                const auto* e = snapshot_of(sim, raider);
                for (const auto& sent : rig.proposed) {
                    const auto& c = sent.second;
                    answered = answered || (c.type == CommandType::GroupAttack && e && c.tile_x == e->tile_x && c.tile_y == e->tile_y &&
                                            std::find(c.ants.begin(), c.ants.end(), guard) != c.ants.end());
                }
            }
            ASSERT_TRUE(answered == (coord != 0));
            ASSERT_TRUE((rig.as<CommanderBot>().stats().ally_defenses > 0) == (coord != 0));
        }
        // Our own hill comes first: with an enemy Combat Ant at it, the guard stays.
        sim::SimulationEngine sim;
        empty_field(sim);
        sim.form_alliance(0, 2);
        add_pile(sim, 30, 10, 80, 10);
        sim.spawn_unit(1, sim::AntType::Combat, {7, 48});
        sim.spawn_unit(3, sim::AntType::Combat, {12, 8});
        sim.spawn_unit(0, sim::AntType::Combat, {8, 32});
        sim.spawn_unit(0, sim::AntType::Worker, {6, 10});
        Rig rig(sim, 0, Level::Hard, tuned_commander({}), 1, 1);
        rig.run(40);
        ASSERT_TRUE(rig.as<CommanderBot>().stats().ally_defenses == 0);
    } TEST_END();

    TEST_CASE("Commander P20.4 Workers leave empty enemy Workers at a shared pile alone in team play") {
        for (const int64_t fights : {int64_t{0}, int64_t{1}}) {
            sim::SimulationEngine sim;
            empty_field(sim);
            sim.form_alliance(0, 2);
            add_pile(sim, 27, 10, 80, 25);    // halfway between our hill (4,4) and the rival's (50,4)
            const auto mine = sim.spawn_unit(0, sim::AntType::Worker, {26, 9});
            const auto rival = sim.spawn_unit(1, sim::AntType::Worker, {27, 9});
            Rig rig(sim, 0, Level::Hard, tuned_commander({{"team_worker_fights", fights}}), 1, 1);
            rig.run(12);
            const bool struck = std::any_of(rig.proposed.begin(), rig.proposed.end(), [&](const auto& e) {
                return e.second.type == CommandType::GroupAttack && e.second.ants == std::vector<uint32_t>{mine};
            });
            (void)rival;
            ASSERT_TRUE(struck == (fights != 0));
        }
    } TEST_END();

    TEST_CASE("Commander P20.5 An early Combat rush raises Defend at once, is punished and the Workers keep harvesting") {
        for (const int64_t guard : {int64_t{1}, int64_t{0}}) {
            sim::SimulationEngine sim;
            empty_field(sim);
            add_pile(sim, 30, 30, 200, 10);
            std::vector<uint32_t> workers;
            for (int x : {6, 7}) workers.push_back(sim.spawn_unit(0, sim::AntType::Worker, {x, 10}));
            for (int x : {4, 5}) sim.spawn_unit(0, sim::AntType::Combat, {x, 12});
            // An enemy Combat Ant 12 tiles out, walking at our hill (4,4): too far for the Phase 19 contact alarm.
            const auto rusher = sim.spawn_unit(1, sim::AntType::Combat, {19, 6});
            Command go;
            go.type = CommandType::GroupMove;
            go.issuer = 1;
            go.ants = {rusher};
            go.tile_x = 9;
            go.tile_y = 6;
            sim.apply_command(go);
            Rig rig(sim, 0, Level::Hard, tuned_commander({{"rush_guard", guard}}), 1, 1);
            uint64_t defended_at = 0;
            for (int i = 0; i < 200; ++i) {
                rig.tick();
                if (!defended_at && rig.as<CommanderBot>().goal() == ColonyGoal::Defend) defended_at = sim.current_tick();
            }
            const auto& stats = rig.as<CommanderBot>().stats();
            if (guard) {
                ASSERT_TRUE(stats.rushes == 1);
                ASSERT_TRUE(defended_at > 0);
                ASSERT_TRUE(stats.rush_punishes >= 1);
                // The Workers were never sent at the rusher: they keep the harvest going.
                for (const auto& e : rig.proposed) {
                    if (e.second.type != CommandType::GroupAttack) continue;
                    for (const auto w : workers) ASSERT_TRUE(std::find(e.second.ants.begin(), e.second.ants.end(), w) == e.second.ants.end());
                }
                ASSERT_TRUE(std::any_of(rig.proposed.begin(), rig.proposed.end(), [&](const auto& e) {
                    return e.second.type == CommandType::GroupMove && pile_of_tile(rig.map(), 1, {e.second.tile_x, e.second.tile_y}) == 0;
                }));
            } else {
                ASSERT_TRUE(stats.rushes == 0 && stats.rush_punishes == 0);
            }
        }
    } TEST_END();
}
