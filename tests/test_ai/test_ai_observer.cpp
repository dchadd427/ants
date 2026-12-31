// AI67: the shared arena observer (include/ants_ai/arena_observer.hpp, Issue #794 Stage 1A) and the read-only CommanderBot provenance.
//   AI67.1 a zero-progress walk-reset loop (the signature of the playtest replays: an order every 8 ticks that cuts the walk of an ant that walks, on one mud tile) is one warning and one burst
//   AI67.2 no false positives: timed mud chain clicks, a real Hard bot that mud-humps, a carrier at its doorway, a hurt ant's escape, a melee chase, a Stop
//   AI67.3 the bank split: a food deposit and a thief's loot are told apart and add up to what ScoreLedger banked, in a hand-made world and in whole arena matches
//   AI67.4 the observer and the provenance only read: CommanderBot and StandardBot matches are the same, bit for bit, with them on and off (latency 0 and 3), and the provenance records are there

#include <algorithm>
#include <memory>
#include <string>
#include <vector>

#include "ai_test.hpp"
#include "ants_ai/arena.hpp"
#include "ants_ai/arena_observer.hpp"
#include "ants_ai/bot_trace.hpp"
#include "ants_ai/mud_hump.hpp"
#include "ants_ai/standard_bot.hpp"
#include "b41_helpers.hpp"

using namespace ai_test;
using namespace ants;
using namespace ants::ai;
using namespace b41;

namespace {

using Exempt = MovementObserver::Exempt;

sim::Command move_of(uint8_t seat, uint32_t ant, TileCoord t, sim::CommandType type = sim::CommandType::GroupMove) {
    sim::Command c;
    c.type = type;
    c.issuer = seat;
    c.tile_x = static_cast<int16_t>(t.x);
    c.tile_y = static_cast<int16_t>(t.y);
    c.ants = {ant};
    return c;
}

void mud_patch(sim::SimulationEngine& sim, TileCoord centre, int32_t r) {
    for (int32_t y = centre.y - r; y <= centre.y + r; ++y) {
        for (int32_t x = centre.x - r; x <= centre.x + r; ++x) {
            if (sim.grid().in_bounds(TileCoord{x, y})) sim.grid_mut().set_terrain_class(x, y, sim::movement::kTerrainMud);
        }
    }
}

/// One order at tick `first`, then `clicks` more every `every` ticks to alternating tiles: what a click loop does
std::vector<TimedCommand> loop_of(uint8_t seat, uint32_t ant, uint64_t first, uint64_t lead, uint64_t every, size_t clicks, TileCoord a, TileCoord b,
                                  sim::CommandType type = sim::CommandType::GroupMove) {
    std::vector<TimedCommand> out;
    out.push_back(TimedCommand{first, move_of(seat, ant, a, type)});
    for (size_t k = 0; k < clicks; ++k) out.push_back(TimedCommand{first + lead + every * k, move_of(seat, ant, k % 2 == 0 ? b : a, type)});
    return out;
}

/// A sink that applies at once with the observer watching (what the arena's DirectSink does)
class ObservedSink final : public sim::CommandSink {
public:
    ObservedSink(sim::SimulationEngine& sim, MovementObserver& observer) : sim_(sim), observer_(observer) {}
    sim::CommandResult submit(const sim::Command& c) override {
        observer_.before_command(sim_, c);
        const sim::CommandResult r = sim_.apply_command(c);
        observer_.after_command(sim_, c);
        return r;
    }

private:
    sim::SimulationEngine& sim_;
    MovementObserver& observer_;
};

ArenaSpec arena_spec(const char* map, uint32_t seed, uint64_t ticks, uint32_t latency, bool standard_bots) {
    ArenaSpec s;
    s.level = &level_of(map);
    s.seed = seed;
    s.max_ticks = ticks;
    s.latency_ticks = latency;
    s.record = true;
    s.bots = {BotSpec{0, "standard", Level::Hard, Style::Random}, BotSpec{1, "standard", Level::Hard, Style::Random}};
    if (standard_bots) s.factory = [](const BotSpec& b) -> std::unique_ptr<Bot> { return std::make_unique<StandardBot>(b.level, b.style); };   // (the registry's "standard" is CommanderBot)
    return s;
}

void require_same_match(const ArenaResult& a, const ArenaResult& b) {
    ASSERT_TRUE(a.error.empty() && b.error.empty());
    ASSERT_EQ(a.hash, b.hash);
    ASSERT_EQ(a.ticks, b.ticks);
    ASSERT_EQ(a.steps, b.steps);
    ASSERT_TRUE(a.checkpoints == b.checkpoints);
    ASSERT_EQ(a.log.size(), b.log.size());
    for (size_t i = 0; i < a.log.size(); ++i) {
        ASSERT_EQ(a.log[i].step, b.log[i].step);
        ASSERT_TRUE(a.log[i].command == b.log[i].command);
    }
    ASSERT_EQ(a.seats.size(), b.seats.size());
    for (size_t s = 0; s < a.seats.size(); ++s) {
        ASSERT_EQ(a.seats[s].score, b.seats[s].score);
        ASSERT_EQ(a.seats[s].banked, b.seats[s].banked);
        ASSERT_EQ(a.seats[s].stats.released, b.seats[s].stats.released);
    }
}

}  // namespace

void run_observer_tests() {
    TEST_CASE("AI67.1 A Zero-Progress Walk-Reset Loop On One Mud Tile Is One Warning And One Burst, Its Rapid Resets Counted, Its Episode Kept") {
        for (const sim::CommandType type : {sim::CommandType::GroupMove, sim::CommandType::GroupAttack}) {
            sim::SimulationEngine sim;
            empty_field(sim, 6600);
            const TileCoord at{24, 24};
            mud_patch(sim, at, 6);
            const uint32_t ant = sim.spawn_unit(1, sim::AntType::Combat, at);
            // (a GroupAttack needs an enemy on its tile: two far ones, as the playtest's Combat Ants chased Thieves that ran)
            const TileCoord e1{36, 30};
            const TileCoord e2{36, 18};
            sim.spawn_unit(0, sim::AntType::Worker, e1);
            sim.spawn_unit(0, sim::AntType::Worker, e2);
            const bool attack = type == sim::CommandType::GroupAttack;
            const std::vector<TimedCommand> cmds = loop_of(1, ant, 2, 12, 8, 5, attack ? e1 : TileCoord{34, 28}, attack ? e2 : TileCoord{34, 20}, type);
            MovementObserver observer;
            BankSplit bank;
            observe_commands(sim, cmds, 120, observer, bank);
            const MovementObserver::Seat& s = observer.seat(1);
            ASSERT_TRUE(s.walk_reset_events >= 4u);
            ASSERT_TRUE(s.walk_resets >= 3u);                                    // the clicks 8 ticks apart on the same tile
            ASSERT_EQ(s.walk_reset_warnings, 1u);                                // one streak, counted once
            ASSERT_EQ(s.walk_reset_bursts, 1u);
            ASSERT_EQ(s.walk_reset_exempt, 0u);
            ASSERT_EQ(observer.episodes().size(), 1u);
            const MovementObserver::Episode& e = observer.episodes().front();
            ASSERT_TRUE(e.ant == ant && e.seat == 1 && e.burst && e.x == at.x && e.y == at.y && e.resets >= 4u);
            ASSERT_TRUE(e.first >= 14u && e.last <= 2u + 12u + 8u * 4u);
            ASSERT_EQ(observer.seat(0).walk_reset_events, 0u);
        }
        // the same clicks 30 ticks apart let the ant cross tiles: progress, no streak
        {
            sim::SimulationEngine sim;
            empty_field(sim, 6601);
            const TileCoord at{24, 24};
            const uint32_t ant = sim.spawn_unit(1, sim::AntType::Combat, at);
            MovementObserver observer;
            BankSplit bank;
            observe_commands(sim, loop_of(1, ant, 2, 30, 30, 5, TileCoord{44, 24}, TileCoord{44, 26}), 220, observer, bank);
            ASSERT_EQ(observer.seat(1).walk_reset_warnings, 0u);
            ASSERT_EQ(observer.seat(1).walk_resets, 0u);
        }
    } TEST_END();

    TEST_CASE("AI67.2 No False Positives: Timed Mud Chains, A Real Hard Mud-Humping Bot, A Doorway Carrier, A Hurt Ant's Escape, A Melee Chase, A Stop") {
        // (a) timed chain clicks: every click lands the moment the ant enters the next mud tile (mud_hump_gap), 8 tiles east
        {
            sim::SimulationEngine sim;
            empty_field(sim, 6610);
            const TileCoord start{16, 20};
            mud_patch(sim, TileCoord{22, 20}, 9);
            const uint32_t ant = sim.spawn_unit(0, sim::AntType::Worker, start);
            MovementObserver observer;
            sim.tick();
            observer.after_tick(sim);
            const TileCoord goal{start.x + 8, start.y};
            const auto click = [&](TileCoord t) {
                const sim::Command c = move_of(0, ant, t);
                observer.before_command(sim, c);
                sim.apply_command(c);
                observer.after_command(sim, c);
            };
            click(goal);
            const uint32_t gap = mud_hump_gap(sim::AntType::Worker, 1, 0, false);
            uint64_t next = sim.current_tick() + gap;
            bool alt = true;
            uint32_t clicks = 0;
            for (int i = 0; i < 300 && sim.get_unit(ant).pos != goal; ++i) {
                sim.tick();
                observer.after_tick(sim);
                if (sim.current_tick() == next) {
                    click(alt ? TileCoord{goal.x + 1, goal.y} : goal);
                    alt = !alt;
                    ++clicks;
                    next = sim.current_tick() + gap;
                }
            }
            ASSERT_TRUE(clicks >= 4u);
            ASSERT_EQ(observer.seat(0).walk_reset_events, 0u);
            ASSERT_EQ(observer.seat(0).walk_resets, 0u);
            ASSERT_EQ(observer.seat(0).walk_reset_warnings, 0u);
        }
        // (b) a real Hard StandardBot that mud-humps its harvest across an 8-tile trench (AI65.3's world)
        {
            sim::SimulationEngine sim;
            empty_field(sim, 6520);
            const HillInfo hill = MapInfo(sim).hill(0);
            for (int32_t y = 0; y < static_cast<int32_t>(sim.grid().height()); ++y) {
                for (int32_t x = hill.origin.x + 4; x <= hill.origin.x + 12; ++x) {
                    if (!sim.grid().is_solid_object(TileCoord{x, y})) sim.grid_mut().set_terrain_class(x, y, sim::movement::kTerrainMud);
                }
            }
            add_pile(sim, hill.origin.x + 13, hill.origin.y + 1, 20, 50);
            sim.spawn_unit(0, sim::AntType::Worker, TileCoord{hill.origin.x + 4, hill.origin.y + 1});
            LevelPlan plan = plan_for(Level::Hard);
            plan.gate = false;
            plan.wall_trigger = WallTrigger::Never;
            MovementObserver observer;
            BankSplit bank;
            bank.start(sim);
            ObservedSink sink(sim, observer);
            BotController ctl(sim, 6520);
            ctl.set_start_hold(0);
            std::string err;
            auto bot = std::make_unique<StandardBot>(plan);
            const StandardBot* bot_ptr = bot.get();
            BotSpec spec;
            spec.seat = 0;
            spec.kind = "standard";
            spec.level = Level::Hard;
            ASSERT_TRUE(ctl.add(spec, std::move(bot), sink, err));
            for (int i = 0; i < 900; ++i) {
                sim.tick();
                bank.sample(sim);
                ctl.on_tick(sim);
                observer.after_tick(sim);
                sim.clear_news_events();
                sim.clear_audio_events();
            }
            ASSERT_TRUE(bot_ptr->mud_hump().chains_emitted() >= 2u);
            ASSERT_TRUE(sim.get_player_score(0) > 0);
            ASSERT_EQ(observer.seat(0).walk_reset_warnings, 0u);
            ASSERT_EQ(observer.seat(0).walk_reset_bursts, 0u);
            ASSERT_EQ(observer.seat(0).walk_resets, 0u);
            ASSERT_EQ(bank.food(0), static_cast<uint32_t>(sim.get_player_score(0)));   // (the harvest is food only)
            ASSERT_EQ(bank.steal(0), 0u);
        }
        // (c) a carrier clicked again and again beside its own hill (the doorway), and (d) a hurt ant clicked again and again towards its hill: both exempt, none counted
        for (const bool carrier : {true, false}) {
            sim::SimulationEngine sim;
            empty_field(sim, carrier ? 6620u : 6621u);
            const HillInfo hill = MapInfo(sim).hill(0);
            const TileCoord at{hill.origin.x + 8, hill.origin.y + 8};
            mud_patch(sim, at, 2);
            const uint32_t ant = sim.spawn_unit(0, sim::AntType::Worker, at);
            if (carrier) {
                sim.get_unit(ant).carried_points = 25;
                sim.get_unit(ant).holding = 1;
            } else {
                sim.get_unit(ant).hp = 3;
            }
            const TileCoord a{hill.origin.x + 5, hill.origin.y + 2};
            const TileCoord b{hill.origin.x + 2, hill.origin.y + 5};
            MovementObserver observer;
            BankSplit bank;
            observe_commands(sim, loop_of(0, ant, 2, 12, 8, 5, a, b), 70, observer, bank);
            const MovementObserver::Seat& s = observer.seat(0);
            ASSERT_EQ(s.walk_reset_events, 0u);
            ASSERT_EQ(s.walk_reset_warnings, 0u);
            ASSERT_TRUE(s.walk_reset_exempt >= 3u);
            ASSERT_TRUE(s.exempt_by[static_cast<size_t>(carrier ? Exempt::Doorway : Exempt::Survival)] >= 3u);
        }
        // (e) a Combat Ant that struck a Worker and chases it at close range: attack clicks at most 2 tiles away while it fights are a melee continuation; and (f) a Stop is never a reset
        {
            sim::SimulationEngine sim;
            empty_field(sim, 6630);
            const uint32_t fighter = sim.spawn_unit(0, sim::AntType::Combat, TileCoord{30, 30});
            const uint32_t victim = sim.spawn_unit(1, sim::AntType::Worker, TileCoord{31, 30});
            MovementObserver observer;
            BankSplit bank;
            bank.start(sim);
            std::vector<TimedCommand> cmds;
            for (uint64_t t = 2; t < 200; t += 8) {
                cmds.push_back(TimedCommand{t, move_of(0, fighter, TileCoord{-1, -1}, sim::CommandType::GroupAttack)});
                sim::Command stop;
                stop.type = sim::CommandType::Stop;
                stop.issuer = 1;
                stop.ants = {victim};
                cmds.push_back(TimedCommand{t + 1, stop});
            }
            // (each attack click names the victim's tile of the moment: resolved in the loop below)
            size_t next = 0;
            for (uint64_t t = 0; t < 220; ++t) {
                for (; next < cmds.size() && cmds[next].tick <= t; ++next) {
                    sim::Command c = cmds[next].command;
                    if (c.type == sim::CommandType::GroupAttack) {
                        const sim::AntUnit& v = sim.get_unit(victim);
                        if (v.hp == 0) continue;
                        c.tile_x = static_cast<int16_t>(v.pos.x);
                        c.tile_y = static_cast<int16_t>(v.pos.y);
                    }
                    observer.before_command(sim, c);
                    sim.apply_command(c);
                    observer.after_command(sim, c);
                }
                sim.tick();
                bank.sample(sim);
                observer.after_tick(sim);
                sim.clear_news_events();
                sim.clear_audio_events();
            }
            ASSERT_EQ(observer.seat(0).walk_reset_warnings, 0u);
            ASSERT_EQ(observer.seat(0).walk_reset_bursts, 0u);
            ASSERT_EQ(observer.seat(1).walk_reset_events, 0u);                   // (the Stops)
        }
    } TEST_END();

    TEST_CASE("AI67.3 The Bank Split Tells Food From A Thief's Loot And Adds Up To What ScoreLedger Banked (Hand-Made World And Whole Arena Matches)") {
        {
            sim::SimulationEngine sim;
            empty_field(sim, 6640);
            const HillInfo hill = MapInfo(sim).hill(0);
            const uint32_t worker = sim.spawn_unit(0, sim::AntType::Worker, TileCoord{hill.origin.x + 6, hill.origin.y + 2});
            sim.get_unit(worker).carried_points = 125;
            sim.get_unit(worker).holding = 1;
            const uint32_t thief = sim.spawn_unit(0, sim::AntType::Thief, TileCoord{hill.origin.x + 2, hill.origin.y + 7});
            sim.get_unit(thief).steal_points(50);
            sim.get_unit(thief).is_thief_steal = true;
            sim.join_base_queue(worker);
            sim.join_base_queue(thief);
            MovementObserver observer;
            BankSplit bank;
            ScoreLedger ledger;
            ledger.start(sim);
            observe_commands(sim, {}, 900, observer, bank, [&](const sim::SimulationEngine& s) {
                ledger.sample(s);
                return true;
            });
            ASSERT_EQ(bank.food(0), 125u);
            ASSERT_EQ(bank.steal(0), 50u);
            ASSERT_EQ(bank.debt(0), 0u);
            ASSERT_EQ(ledger.banked(0), 175u);
            ASSERT_EQ(bank.food(0) + bank.steal(0), ledger.banked(0));
            ASSERT_EQ(sim.get_player_score(0), 175);
        }
        // whole arena matches, CommanderBot and StandardBot: every seat's split adds up to its banked points, and the legacy steal_points agree with steal_banked
        for (const bool standard : {false, true}) {
            const ArenaResult r = play_match(arena_spec("TREASURE", 11u, 6000u, 3u, standard));
            ASSERT_TRUE(r.error.empty());
            uint32_t food = 0;
            for (const ArenaSeatResult& s : r.seats) {
                ASSERT_EQ(s.food_banked + s.steal_banked, s.banked + s.bank_netted);
                ASSERT_EQ(s.steal_banked, s.steal_points);
                food += s.food_banked;
            }
            ASSERT_TRUE(food > 0u);
        }
    } TEST_END();

    TEST_CASE("AI67.4 Observer And Provenance Only Read: CommanderBot And StandardBot Hard Matches Are Bit-Identical With Them On And Off (Latency 0 And 3)") {
        for (const bool standard : {false, true}) {
            for (const uint32_t latency : {0u, 3u}) {
                ArenaSpec off = arena_spec("TREASURE", 7u, 1800u, latency, standard);
                off.observe = false;
                const ArenaResult base = play_match(off);
                ArenaSpec on = off;
                on.observe = true;
                MemoryBotTraceSink sink;
                on.trace = &sink;
                const ArenaResult seen = play_match(on);
                require_same_match(base, seen);
                const ReplayResult rr = replay_commands(on, seen);
                ASSERT_TRUE(rr.ok);
                ArenaSpec observe_only = off;
                observe_only.observe = true;
                require_same_match(base, play_match(observe_only));
                // the observer saw the match (the off run leaves its fields 0)
                uint64_t seen_events = 0;
                for (const ArenaSeatResult& s : base.seats) seen_events += s.walk_reset_events + s.stalls_40t + s.food_banked;
                ASSERT_EQ(seen_events, 0u);
                if (!standard) {
                    size_t decisions = 0;
                    size_t admitted = 0;
                    bool shaped = true;
                    for (const std::string& line : sink.lines()) {
                        if (line.find("\"type\":\"decision\"") == std::string::npos) continue;
                        ++decisions;
                        if (line.find("\"outcome\":\"admitted\"") != std::string::npos) ++admitted;
                        shaped = shaped && line.find("\"step\":\"") != std::string::npos && line.find("\"proposed\":[") != std::string::npos &&
                                 line.find("\"admitted\":[") != std::string::npos && line.find("\"defend_until\":") != std::string::npos && line.find("\"pickup_path\":") != std::string::npos;
                        if (line.find("\"pickup\":true") != std::string::npos) shaped = shaped && line.find("\"pickup_path\":\"\"") == std::string::npos;
                    }
                    ASSERT_TRUE(decisions >= 10u && admitted >= 5u && shaped);
                }
            }
        }
    } TEST_END();
}
