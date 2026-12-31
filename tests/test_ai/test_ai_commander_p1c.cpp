// AI68: CommanderBot Stage 1C (Issue #794): one walk-commit and interrupt policy for the chase producers
// (src/ants_ai/commander_policy.cpp), with guard_hill, combat(), pursue(), step_rush_peel(), punish_rush() and hunt()
// all asking it instead of a reissue check each. Every world runs the real Hard bot through the BotController with
// the shared arena observer (arena_observer.hpp) and the read-only decision trace, guard_hill/bomber_meta/torch_lock on.
//   AI68.1 multi-Thief pursuit on mud: no walk-reset burst while the Combat Ants advance and land hits
//   AI68.2 the mound-exit HillGuard post holds across the raid: one admitted post move, no combat/pursue ping-pong
//   AI68.3 guard_hill honors shun/leash after a leash recall; a Thief on the doorstep is still answered
//   AI68.4 the Assemble rally never sends an ant that already stands within 1 tile of the rally tile
//   AI68.5 follow_up only on the same committed victim: the first click at each victim is a plain click
//   AI68.6 a carrying Bomber is not poached by rush_peel / rescue_ally (P26.21's doorstep specialist stays green)
//   AI68.7 MudHump chains, knockback/flinch prequeue and Kills187 matches stay clean (replay parity, no violations)

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include "ai_test.hpp"
#include "ants_ai/arena.hpp"
#include "ants_ai/arena_observer.hpp"
#include "ants_ai/bot_controller.hpp"
#include "ants_ai/bot_trace.hpp"
#include "ants_ai/commander_bot.hpp"
#include "ants_sim/movement_tables.hpp"
#include "b41_helpers.hpp"

using namespace ai_test;
using namespace ants;
using namespace ants::ai;
using namespace b41;

namespace {

/// What the controller sent, recorded at once, with the observer watching (the arena's DirectSink)
class RecordingSink final : public sim::CommandSink {
public:
    RecordingSink(sim::SimulationEngine& sim, MovementObserver& observer) : sim_(sim), observer_(observer) {}
    sim::CommandResult submit(const sim::Command& c) override {
        observer_.before_command(sim_, c);
        const sim::CommandResult r = sim_.apply_command(c);
        observer_.after_command(sim_, c);
        sent.emplace_back(sim_.current_tick(), c);
        return r;
    }
    std::vector<std::pair<uint64_t, sim::Command>> sent;

private:
    sim::SimulationEngine& sim_;
    MovementObserver& observer_;
};

/// One admitted CommanderBot decision, read back from the trace
struct Decision {
    uint64_t tick{};
    std::string step, cmd;
    int32_t x{}, y{};
    std::vector<uint32_t> admitted;
    bool follow_up{};
};

std::string field(const std::string& line, const char* key) {
    const std::string k = std::string("\"") + key + "\":";
    const size_t p = line.find(k);
    if (p == std::string::npos) return {};
    size_t b = p + k.size();
    if (line[b] == '"') {
        const size_t e = line.find('"', b + 1);
        return line.substr(b + 1, e - b - 1);
    }
    if (line[b] == '[') {
        const size_t e = line.find(']', b);
        return line.substr(b + 1, e - b - 1);
    }
    size_t e = b;
    while (e < line.size() && line[e] != ',' && line[e] != '}') ++e;
    return line.substr(b, e - b);
}

std::vector<uint32_t> ids_of(const std::string& list) {
    std::vector<uint32_t> out;
    size_t i = 0;
    while (i < list.size()) {
        size_t e = list.find(',', i);
        if (e == std::string::npos) e = list.size();
        if (e > i) out.push_back(static_cast<uint32_t>(std::stoul(list.substr(i, e - i))));
        i = e + 1;
    }
    return out;
}

std::unique_ptr<CommanderBot> hard_commander(std::initializer_list<std::pair<const char*, int64_t>> knobs = {}) {
    auto p = CommanderParams::for_level(Level::Hard);
    std::string err;
    for (const auto& k : knobs) set_commander_param(p, k.first, k.second, err);
    return std::make_unique<CommanderBot>(Level::Hard, CommanderStyle::Balanced, p);
}

/// The real Hard CommanderBot on seat 0 through the BotController, the observer and the trace (guard_hill, bomber_meta
/// and torch_lock stay on: nothing is disabled to make the worlds pass)
class Match {
public:
    explicit Match(sim::SimulationEngine& sim, uint64_t seed, std::unique_ptr<CommanderBot> bot = hard_commander())
        : sim_(sim), sink_(sim, observer_), ctl_(sim, seed) {
        ctl_.set_start_hold(0);
        ctl_.set_trace_sink(&trace_);
        bot_ = bot.get();
        BotSpec spec;
        spec.seat = 0;
        spec.kind = "commander";
        spec.level = Level::Hard;
        std::string err;
        ok_ = ctl_.add(spec, std::move(bot), sink_, err);
    }
    bool ok() const { return ok_; }
    void tick() {
        sim_.tick();
        ctl_.on_tick(sim_);
        observer_.after_tick(sim_);
        sim_.clear_news_events();
        sim_.clear_audio_events();
    }
    void run(uint64_t n, const std::function<void()>& each = {}) {
        for (uint64_t i = 0; i < n; ++i) {
            tick();
            if (each) each();
        }
    }
    std::vector<Decision> admitted() const {
        std::vector<Decision> out;
        for (const std::string& line : trace_.lines()) {
            if (line.find("\"type\":\"decision\"") == std::string::npos || line.find("\"outcome\":\"admitted\"") == std::string::npos) continue;
            Decision d;
            d.tick = std::stoull(field(line, "tick"));
            d.step = field(line, "step");
            d.cmd = field(line, "cmd");
            d.x = std::stoi(field(line, "x"));
            d.y = std::stoi(field(line, "y"));
            d.admitted = ids_of(field(line, "admitted"));
            d.follow_up = field(line, "follow_up") == "true";
            out.push_back(d);
        }
        return out;
    }
    const MovementObserver::Seat& seen() const { return observer_.seat(0); }
    const std::vector<std::pair<uint64_t, sim::Command>>& sent() const { return sink_.sent; }
    const CommanderBot& bot() const { return *bot_; }
    void dump() const {
        if (!std::getenv("P1C_DBG")) return;
        for (const Decision& d : admitted()) {
            std::fprintf(stderr, "D t=%llu %s %s (%d,%d) fu=%d ants=", (unsigned long long)d.tick, d.step.c_str(), d.cmd.c_str(), d.x, d.y, d.follow_up ? 1 : 0);
            for (auto id : d.admitted) std::fprintf(stderr, "%u ", id);
            std::fprintf(stderr, "\n");
        }
        for (const auto& e : observer_.episodes()) std::fprintf(stderr, "EP seat=%u ant=%u (%d,%d) %llu-%llu n=%u burst=%d\n", e.seat, e.ant, e.x, e.y, (unsigned long long)e.first, (unsigned long long)e.last, e.resets, e.burst ? 1 : 0);
    }

private:
    sim::SimulationEngine& sim_;
    MovementObserver observer_;
    RecordingSink sink_;
    BotController ctl_;
    MemoryBotTraceSink trace_;
    CommanderBot* bot_{nullptr};
    bool ok_{false};
};

bool holds(const std::vector<uint32_t>& ants, uint32_t id) { return std::find(ants.begin(), ants.end(), id) != ants.end(); }

void mud_box(sim::SimulationEngine& sim, TileCoord lo, TileCoord hi) {
    for (int32_t y = lo.y; y <= hi.y; ++y)
        for (int32_t x = lo.x; x <= hi.x; ++x)
            if (sim.grid().in_bounds(TileCoord{x, y}) && !sim.grid().is_solid_object(TileCoord{x, y}))
                sim.grid_mut().set_terrain_class(x, y, sim::movement::kTerrainMud);
}

sim::Command order_of(CommandType type, uint32_t ant, TileCoord t) { return command_of(type, 1, {ant}, t.x, t.y); }

}  // namespace

void run_commander_p1c_tests() {
    TEST_CASE("AI68.1 Two Thieves Kite Over Mud Beside Our Hill: Our Combat Ants Chase With No Walk-Reset Burst, Advance And Land Hits") {
        sim::SimulationEngine sim;
        empty_field(sim, 6801);
        const HillInfo home = MapInfo(sim).hill(0);
        sim.set_player_score(0, 400);
        add_pile(sim, 34, 34, 200, 10);
        mud_box(sim, TileCoord{home.raid.x + 2, home.raid.y - 4}, TileCoord{home.raid.x + 14, home.raid.y + 8});
        const uint32_t c1 = sim.spawn_unit(0, sim::AntType::Combat, TileCoord{home.raid.x + 3, home.raid.y + 2});
        const uint32_t c2 = sim.spawn_unit(0, sim::AntType::Combat, TileCoord{home.raid.x + 3, home.raid.y + 4});
        const uint32_t t1 = sim.spawn_unit(1, sim::AntType::Thief, TileCoord{home.raid.x + 12, home.raid.y});
        const uint32_t t2 = sim.spawn_unit(1, sim::AntType::Thief, TileCoord{home.raid.x + 12, home.raid.y + 5});
        const auto hp1 = sim.get_unit(t1).hp;
        const auto hp2 = sim.get_unit(t2).hp;
        const TileCoord start1{home.raid.x + 3, home.raid.y + 2};
        const TileCoord start2{home.raid.x + 3, home.raid.y + 4};
        Match m(sim, 6801);
        ASSERT_TRUE(m.ok());
        // the Thieves walk in, turn away and come back: a kite, every 48 ticks a new leg
        const std::array<TileCoord, 4> legs{{{home.raid.x + 5, home.raid.y + 1}, {home.raid.x + 11, home.raid.y + 6},
                                            {home.raid.x + 6, home.raid.y + 3}, {home.raid.x + 12, home.raid.y}}};
        size_t leg = 0;
        m.run(600, [&] {
            if (sim.current_tick() % 48 != 1) return;
            const TileCoord a = legs[leg % legs.size()];
            const TileCoord b = legs[(leg + 1) % legs.size()];
            if (sim.get_unit(t1).hp > 0) sim.apply_command(order_of(CommandType::GroupMove, t1, a));
            if (sim.get_unit(t2).hp > 0) sim.apply_command(order_of(CommandType::GroupMove, t2, b));
            ++leg;
        });
        m.dump();
        ASSERT_EQ(m.seen().walk_reset_bursts, 0u);
        ASSERT_TRUE(m.seen().walk_reset_warnings <= 1u);
        // they advanced and fought: both left their start tiles, and a Thief was struck
        const auto* s1 = snapshot_of(sim, c1);
        const auto* s2 = snapshot_of(sim, c2);
        ASSERT_TRUE(s1 == nullptr || (s1->tile_x != start1.x || s1->tile_y != start1.y));
        ASSERT_TRUE(s2 == nullptr || (s2->tile_x != start2.x || s2->tile_y != start2.y));
        const auto* h1 = snapshot_of(sim, t1);
        const auto* h2 = snapshot_of(sim, t2);
        const bool struck = h1 == nullptr || h2 == nullptr || h1->hp < hp1 || h2->hp < hp2;
        ASSERT_TRUE(struck);
    } TEST_END();

    TEST_CASE("AI68.2 A Thief On Our Mound: The Combat Ants Take The Exit Post Once And Hold It (No combat/pursue Ping-Pong), The Admitted Ants Only") {
        sim::SimulationEngine sim;
        empty_field(sim, 6802);
        const HillInfo home = MapInfo(sim).hill(0);
        sim.set_player_score(0, 400);
        add_pile(sim, 34, 34, 200, 10);
        const uint32_t c1 = sim.spawn_unit(0, sim::AntType::Combat, TileCoord{home.raid.x + 7, home.raid.y + 1});
        const uint32_t c2 = sim.spawn_unit(0, sim::AntType::Combat, TileCoord{home.raid.x + 7, home.raid.y + 3});
        const uint32_t thief = sim.spawn_unit(1, sim::AntType::Thief, home.raid);
        Match m(sim, 6802);
        ASSERT_TRUE(m.ok());
        m.run(160, [&] {
            // the Thief sits on the raid tile (on the mound) all along
            if (sim.get_unit(thief).hp > 0 && TileCoord{sim.get_unit(thief).pos.x, sim.get_unit(thief).pos.y} != home.raid)
                sim.apply_command(order_of(CommandType::GroupMove, thief, home.raid));
        });
        m.dump();
        const auto ds = m.admitted();
        uint64_t post_tick = 0;
        size_t posts = 0;
        for (const Decision& d : ds) {
            if (d.step != "guard_hill" || d.cmd != "move") continue;
            ++posts;
            if (!post_tick) post_tick = d.tick;
            ASSERT_TRUE(!d.admitted.empty());
            for (const uint32_t id : d.admitted) ASSERT_TRUE(id == c1 || id == c2);
        }
        ASSERT_TRUE(post_tick > 0);
        ASSERT_TRUE(posts <= 2u);   // one post click (and at most a retry for a member that was not settled)
        // while the Thief stays at the door, combat()/pursue()/hunt never pull the posted defenders off the post
        for (const Decision& d : ds) {
            if (d.tick <= post_tick || d.tick > post_tick + 40u) continue;
            if (d.step == "combat" || d.step == "hunt" || d.step == "economy" || d.step == "contest_harvest")
                ASSERT_FALSE(holds(d.admitted, c1) || holds(d.admitted, c2));
        }
        ASSERT_EQ(m.seen().walk_reset_bursts, 0u);
        ASSERT_TRUE(m.bot().stats().thief_guards >= 1u);
    } TEST_END();

    TEST_CASE("AI68.3 After A Leash Recall guard_hill Honors shun/leash: No Guard Click Sends A Recalled Ant Back Within 60 Ticks Unless The Thief Is On Our Doorstep (Whole TREASURE Matches)") {
        size_t recalls = 0, guards = 0;
        for (const uint32_t seed : {1u, 2u, 3u, 4u, 5u, 6u}) {
            ArenaSpec s;
            s.level = &level_of("TREASURE");
            s.seed = seed;
            s.max_ticks = 6000;
            s.latency_ticks = 3;
            s.bots = {BotSpec{0, "standard", Level::Hard, Style::Random}, BotSpec{1, "standard", Level::Hard, Style::Random}};
            MemoryBotTraceSink trace;
            s.trace = &trace;
            sim::SimulationEngine world;
            start_match(world, "TREASURE", seed, 2);
            const MapInfo map(world);
            const ArenaResult r = play_match(s);
            ASSERT_TRUE(r.error.empty());
            std::map<std::pair<uint32_t, uint32_t>, uint64_t> recalled;   // (seat, ant) -> the tick leash_chases recalled it
            for (const std::string& line : trace.lines()) {
                if (line.find("\"type\":\"decision\"") == std::string::npos || line.find("\"outcome\":\"admitted\"") == std::string::npos) continue;
                const auto seat = static_cast<uint32_t>(std::stoul(field(line, "seat")));
                const uint64_t tick = std::stoull(field(line, "tick"));
                const std::string step = field(line, "step");
                const auto ants = ids_of(field(line, "admitted"));
                if (step == "leash_chases" && field(line, "cmd") != "attack") {
                    for (const uint32_t a : ants) recalled[{seat, a}] = tick;
                    ++recalls;
                    continue;
                }
                if (step != "guard_hill" || field(line, "cmd") != "attack") continue;
                ++guards;
                const TileCoord at{std::stoi(field(line, "x")), std::stoi(field(line, "y"))};
                const bool doorstep = at.chebyshev_dist(map.hill(static_cast<uint8_t>(seat)).raid) <= 12;   // doorstep_raid: <= 3, or a loot carrier within thief_guard_radius (8) + 4
                for (const uint32_t a : ants) {
                    const auto it = recalled.find({seat, a});
                    if (it == recalled.end() || tick >= it->second + 60u) continue;
                    ASSERT_TRUE(doorstep);
                }
            }
        }
        ASSERT_TRUE(recalls >= 1u && guards >= 1u);
    } TEST_END();

    TEST_CASE("AI68.4 The Assemble Rally Never Sends An Ant That Already Stands Within 1 Tile Of The Rally Tile (Whole TREASURE Matches, Every combat() Move Checked)") {
        size_t rally_moves = 0;
        for (const uint32_t seed : {1u, 2u, 3u, 4u}) {
            ArenaSpec s;
            s.level = &level_of("TREASURE");
            s.seed = seed;
            s.max_ticks = 6000;
            s.latency_ticks = 3;
            s.bots = {BotSpec{0, "standard", Level::Hard, Style::Random}, BotSpec{1, "standard", Level::Hard, Style::Random}};
            MemoryBotTraceSink trace;
            s.trace = &trace;
            std::map<uint64_t, std::map<uint32_t, TileCoord>> at;   // every ant's tile after each tick (a look reads it)
            s.on_tick = [&](const sim::SimulationEngine& e) {
                auto& row = at[e.current_tick()];
                for (const auto& a : e.get_ant_snapshots()) row[a.id] = TileCoord{a.tile_x, a.tile_y};
            };
            const ArenaResult r = play_match(s);
            ASSERT_TRUE(r.error.empty());
            for (const std::string& line : trace.lines()) {
                if (line.find("\"type\":\"decision\"") == std::string::npos || line.find("\"outcome\":\"admitted\"") == std::string::npos ||
                    field(line, "step") != "combat" || field(line, "cmd") != "move") continue;
                const uint64_t tick = std::stoull(field(line, "tick"));
                const TileCoord to{std::stoi(field(line, "x")), std::stoi(field(line, "y"))};
                const auto it = at.find(tick);
                if (it == at.end()) continue;
                ++rally_moves;
                for (const uint32_t id : ids_of(field(line, "admitted"))) {
                    const auto t = it->second.find(id);
                    if (t != it->second.end()) ASSERT_TRUE(t->second.chebyshev_dist(to) > 1);
                }
            }
        }
        ASSERT_TRUE(rally_moves >= 1u);
    } TEST_END();

    TEST_CASE("AI68.5 follow_up Only On The Same Committed Victim: The First Click At Each Victim Is A Plain Click, Never A Follow-Up") {
        sim::SimulationEngine sim;
        empty_field(sim, 6805);
        const HillInfo home = MapInfo(sim).hill(0);
        sim.set_player_score(0, 300);
        add_pile(sim, 34, 44, 200, 10);
        const uint32_t c1 = sim.spawn_unit(0, sim::AntType::Combat, TileCoord{home.raid.x + 4, home.raid.y + 4});
        const uint32_t c2 = sim.spawn_unit(0, sim::AntType::Combat, TileCoord{home.raid.x + 5, home.raid.y + 4});
        std::vector<uint32_t> foes;
        foes.push_back(sim.spawn_unit(1, sim::AntType::Worker, TileCoord{home.raid.x + 9, home.raid.y + 4}));
        foes.push_back(sim.spawn_unit(1, sim::AntType::Thief, TileCoord{home.raid.x + 9, home.raid.y + 12}));
        foes.push_back(sim.spawn_unit(1, sim::AntType::Worker, TileCoord{home.raid.x + 16, home.raid.y + 6}));
        Match m(sim, 6805);
        ASSERT_TRUE(m.ok());
        std::map<uint64_t, std::map<uint32_t, TileCoord>> at;   // where each foe stood at each look
        m.run(700, [&] {
            for (const uint32_t id : foes)
                if (const auto* u = snapshot_of(sim, id)) at[sim.current_tick()][id] = TileCoord{u->tile_x, u->tile_y};
        });
        std::map<uint32_t, uint32_t> last_victim;   // our ant -> the victim of its last admitted attack
        size_t attacks = 0, follow_ups = 0, firsts = 0;
        for (const Decision& d : m.admitted()) {
            if (d.cmd != "attack") continue;
            uint32_t victim = 0;
            const auto it = at.find(d.tick);
            if (it != at.end())
                for (const auto& [id, t] : it->second) if (t == TileCoord{d.x, d.y}) victim = id;
            if (victim == 0) continue;
            ++attacks;
            const bool all_same = std::all_of(d.admitted.begin(), d.admitted.end(), [&](uint32_t a) {
                const auto lv = last_victim.find(a);
                return lv != last_victim.end() && lv->second == victim;
            });
            if (d.follow_up) {
                ++follow_ups;
                ASSERT_TRUE(all_same);   // a follow-up click only continues the same committed victim
            }
            if (!all_same) {
                ++firsts;
                ASSERT_FALSE(d.follow_up);   // a target switch (or a first click) is never one
            }
            for (const uint32_t a : d.admitted) last_victim[a] = victim;
        }
        ASSERT_TRUE(attacks >= 2u && firsts >= 1u);
        (void)c1;
        (void)c2;
        (void)follow_ups;
    } TEST_END();

    TEST_CASE("AI68.6 A Rush At Our Hill: rush_peel And rescue_ally Never Poach The Bomber Carrying Food Home (Workers Answer); P26.21's Doorstep Specialist Stays") {
        sim::SimulationEngine sim;
        empty_field(sim, 6806);
        const HillInfo home = MapInfo(sim).hill(0);
        sim.set_player_score(0, 300);
        add_pile(sim, home.raid.x + 14, home.raid.y + 10, 200, 10);
        const uint32_t bomber = sim.spawn_unit(0, sim::AntType::Bomber, TileCoord{home.raid.x + 7, home.raid.y + 5});
        sim.get_unit(bomber).carried_points = 25;
        sim.get_unit(bomber).holding = 1;
        for (int i = 0; i < 4; ++i) sim.spawn_unit(0, sim::AntType::Worker, TileCoord{home.raid.x + 4 + i, home.raid.y + 3});
        std::vector<uint32_t> rush;
        for (int i = 0; i < 4; ++i) rush.push_back(sim.spawn_unit(1, sim::AntType::Worker, TileCoord{home.raid.x + 6 + i % 2, home.raid.y + 1 + i / 2}));
        Match m(sim, 6806);
        ASSERT_TRUE(m.ok());
        m.run(240, [&] {
            if (sim.current_tick() % 20 != 1) return;
            for (const uint32_t r : rush)
                if (sim.get_unit(r).hp > 0) sim.apply_command(order_of(CommandType::GroupMove, r, TileCoord{home.raid.x + 2, home.raid.y + 2}));
        });
        size_t peels = 0;
        for (const Decision& d : m.admitted()) {
            if (d.step != "rush_peel" && d.step != "rescue_ally") continue;
            ++peels;
            ASSERT_FALSE(holds(d.admitted, bomber));
        }
        ASSERT_TRUE(peels >= 1u);
        ASSERT_TRUE(m.bot().stats().rush_peels >= 1u);
    } TEST_END();

    TEST_CASE("AI68.7 MudHump Chains, Knockback Prequeue And 187 Stay Clean: A Hard Commander Mud-Humps Its Harvest With No Burst; Score And 187 Matches Replay, No Violations") {
        // (a) the Hard commander's harvest across an 8-tile mud trench: chains, food, no walk-reset burst
        {
            sim::SimulationEngine sim;
            empty_field(sim, 6807);
            const HillInfo hill = MapInfo(sim).hill(0);
            for (int32_t y = 0; y < static_cast<int32_t>(sim.grid().height()); ++y)
                for (int32_t x = hill.origin.x + 4; x <= hill.origin.x + 12; ++x)
                    if (!sim.grid().is_solid_object(TileCoord{x, y})) sim.grid_mut().set_terrain_class(x, y, sim::movement::kTerrainMud);
            add_pile(sim, hill.origin.x + 13, hill.origin.y + 1, 20, 50);
            sim.spawn_unit(0, sim::AntType::Worker, TileCoord{hill.origin.x + 4, hill.origin.y + 1});
            Match m(sim, 6807);
            ASSERT_TRUE(m.ok());
            m.run(900);
            ASSERT_TRUE(m.bot().mud_hump().chains_emitted() >= 1u);
            ASSERT_TRUE(sim.get_player_score(0) > 0);
            ASSERT_EQ(m.seen().walk_reset_bursts, 0u);
        }
        // (b) whole matches (Score on TREASURE, 187 on TINY) replay bit-exact with no simultaneous clicks
        for (const bool brawl : {false, true}) {
            ArenaSpec s;
            s.level = &level_of(brawl ? "TINY" : "TREASURE");
            s.seed = brawl ? 2u : 3u;
            s.max_ticks = 4000;
            s.latency_ticks = 3;
            s.record = true;
            if (brawl) s.game_mode = sim::GameMode::Kills187;
            s.bots = {BotSpec{0, "standard", Level::Hard, Style::Random}, BotSpec{1, "standard", Level::Hard, Style::Random}};
            const ArenaResult r = play_match(s);
            ASSERT_TRUE(r.error.empty());
            ASSERT_TRUE(replay_commands(s, r).ok);
            for (const ArenaSeatResult& seat : r.seats) ASSERT_EQ(seat.commander.simultaneous_violations, 0u);
        }
    } TEST_END();
}
