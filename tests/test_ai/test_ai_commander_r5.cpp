// AI69: Commander R5 single per-ant order-arbitration gate tests (paired failure-prevention + positive controls).
//   AI69.1 Cage breach with competing walls & caster attacks -> special_pingpong == 0, successful extinguish
//   AI69.2 Moving victim at d <= 2 -> reaim_same_victim == 0, walk_reset_bursts == 0, pursuit progress & hit landed
//   AI69.3 Competing producers (rescue_ally + combat / regroup) -> order_flips == 0; legitimate defensive switch intact
//   AI69.4 Blocked pickup & combat retry spam -> blocked_retry == 0
//   AI69.5 Survival escape (critical heal, drowning shore dodge, bomb dodge, self-defense) interrupts committed ant <= 1 look
//   AI69.6 Duplicate special suppressed; intentional ring extinguish->relight and Bomber defuse->plant still work
//   AI69.7 Close same-victim follow-up (>= 3 consecutive damaging hits <= 40t cadence, HUD 1:15 pattern + prequeue)
//   AI69.8 Route reopening retries promptly AND rejected replacement preserves live prior commitment
//   AI69.9 MudHump, token-row/doorway/expedition timing, AND rejected MudHump transform preserves original order & discards speculative state

#include <algorithm>
#include <array>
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
#include "ants_ai/mud_hump.hpp"
#include "ants_sim/movement_tables.hpp"
#include "b41_helpers.hpp"

using namespace ai_test;
using namespace ants;
using namespace ants::ai;
using namespace b41;

namespace {

class ObservedSink final : public sim::CommandSink {
public:
    ObservedSink(sim::SimulationEngine& sim, MovementObserver& observer) : sim_(sim), observer_(observer) {}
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

struct R5Decision {
    uint64_t tick{};
    std::string step, outcome, reason, cmd, interrupt_reason;
    int32_t x{}, y{};
    std::vector<uint32_t> proposed, admitted;
    bool follow_up{}, urgent{};
};

std::string r5_field(const std::string& line, const char* key) {
    const std::string k = std::string("\"") + key + "\":";
    const size_t p = line.find(k);
    if (p == std::string::npos) return {};
    const size_t b = p + k.size();
    if (b >= line.size()) return {};
    if (line[b] == '"') {
        const size_t e = line.find('"', b + 1);
        return e == std::string::npos ? std::string{} : line.substr(b + 1, e - b - 1);
    }
    if (line[b] == '[') {
        const size_t e = line.find(']', b);
        return e == std::string::npos ? std::string{} : line.substr(b + 1, e - b - 1);
    }
    size_t e = b;
    while (e < line.size() && line[e] != ',' && line[e] != '}') ++e;
    return line.substr(b, e - b);
}

std::vector<uint32_t> r5_ids(const std::string& list) {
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

bool has_id(const std::vector<uint32_t>& ids, uint32_t id) {
    return std::find(ids.begin(), ids.end(), id) != ids.end();
}

std::unique_ptr<CommanderBot> r5_commander(std::initializer_list<std::pair<const char*, int64_t>> knobs = {}) {
    auto p = CommanderParams::for_level(Level::Hard);
    std::string err;
    for (const auto& k : knobs) set_commander_param(p, k.first, k.second, err);
    return std::make_unique<CommanderBot>(Level::Hard, CommanderStyle::Balanced, p);
}

class R5Match {
public:
    explicit R5Match(sim::SimulationEngine& sim, uint64_t seed, std::unique_ptr<CommanderBot> bot = r5_commander())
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
        frames[sim_.current_tick()] = sim_.get_ant_snapshots();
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
    std::vector<R5Decision> decisions(bool admitted_only = false) const {
        std::vector<R5Decision> out;
        for (const std::string& line : trace_.lines()) {
            if (line.find("\"type\":\"decision\"") == std::string::npos) continue;
            R5Decision d;
            d.outcome = r5_field(line, "outcome");
            if (admitted_only && d.outcome != "admitted") continue;
            d.tick = std::stoull(r5_field(line, "tick"));
            d.step = r5_field(line, "step");
            d.reason = r5_field(line, "reason");
            d.cmd = r5_field(line, "cmd");
            d.interrupt_reason = r5_field(line, "interrupt_reason");
            d.x = std::stoi(r5_field(line, "x"));
            d.y = std::stoi(r5_field(line, "y"));
            d.proposed = r5_ids(r5_field(line, "proposed"));
            d.admitted = r5_ids(r5_field(line, "admitted"));
            d.follow_up = r5_field(line, "follow_up") == "true";
            d.urgent = r5_field(line, "priority") == "urgent";
            out.push_back(std::move(d));
        }
        return out;
    }
    const MovementObserver::Seat& seen() const { return observer_.seat(0); }
    const std::vector<std::pair<uint64_t, sim::Command>>& sent() const { return sink_.sent; }
    const CommanderBot& bot() const { return *bot_; }
    std::map<uint64_t, std::vector<sim::AntSnapshot>> frames;

private:
    sim::SimulationEngine& sim_;
    MovementObserver observer_;
    ObservedSink sink_;
    BotController ctl_;
    MemoryBotTraceSink trace_;
    CommanderBot* bot_{nullptr};
    bool ok_{false};
};

void fill_mud(sim::SimulationEngine& sim, TileCoord lo, TileCoord hi) {
    for (int32_t y = lo.y; y <= hi.y; ++y) {
        for (int32_t x = lo.x; x <= hi.x; ++x) {
            const TileCoord t{x, y};
            if (sim.grid().in_bounds(t) && !sim.grid().is_solid_object(t))
                sim.grid_mut().set_terrain_class(x, y, sim::movement::kTerrainMud);
        }
    }
}

sim::Command foe_cmd(CommandType type, uint32_t ant, TileCoord t) {
    return command_of(type, 1, {ant}, t.x, t.y);
}

void build_tight_fire_cage(sim::SimulationEngine& sim, const HillInfo& home, std::vector<TileCoord>& walls_out) {
    // Seal a closed non-east ring around home.starts & home.entrance (radius 2) so ants inside are genuinely caged.
    const int32_t x0 = home.origin.x - 1;
    const int32_t x1 = home.origin.x + 5;
    const int32_t y0 = home.origin.y - 2;
    const int32_t y1 = home.origin.y + 4;
    const auto east = east_tiles(home);
    for (int32_t y = y0; y <= y1; ++y) {
        for (int32_t x = x0; x <= x1; ++x) {
            if (x != x0 && x != x1 && y != y0 && y != y1) continue;
            const TileCoord t{x, y};
            if (!sim.grid().in_bounds(t) || sim.grid().is_solid_object(t)) continue;
            if (t == east[0] || t == east[1] || t == east[2]) continue;
            if (sim.grid().get_cell(t).base_owner_team != 255) continue;
            sim.set_fire_at(t, 6000u);
            walls_out.push_back(t);
        }
    }
}

}  // namespace

void run_commander_r5_tests() {
    TEST_CASE("AI69.1 Cage Breach With Competing Walls And Active Caster: Zero Special Ping-Pong And Successful Extinguish") {
        sim::SimulationEngine sim;
        empty_field(sim, 6901);
        const HillInfo home = MapInfo(sim).hill(0);
        add_pile(sim, 24, 14, 120, 25);
        fill_mud(sim, TileCoord{home.origin.x - 1, home.origin.y - 3}, TileCoord{home.origin.x + 14, home.origin.y + 9});
        const uint32_t fire_ant = sim.spawn_unit(0, sim::AntType::Fire, TileCoord{home.origin.x + 11, home.origin.y + 2});
        sim.spawn_unit(0, sim::AntType::Worker, TileCoord{home.origin.x + 1, home.origin.y - 1});
        // Enemy Fire Ant (cage_caster) stays within 6 tiles of home.entrance while two non-east cage walls burn.
        const uint32_t caster = sim.spawn_unit(1, sim::AntType::Fire, TileCoord{home.origin.x + 6, home.origin.y + 1});
        R5Match m(sim, 6901);
        ASSERT_TRUE(m.ok());
        // Let static_map_open initialize while the map is open.
        m.run(8);
        // Drop a tight fire cage on home.starts (blocking home), then 2 ticks later light a distinct fresh non-east wall
        // so recent_home_fires.back() != cage_breach_tile (reproducing HUD 2:45 Sec 1 <-> Sec 2 alternation).
        std::vector<TileCoord> cage_walls;
        for (const TileCoord s : home.starts) {
            if (sim.grid().in_bounds(s)) {
                sim.set_fire_at(s, 6000u);
                cage_walls.push_back(s);
            }
        }
        m.run(2);
        const TileCoord fresh_wall{home.entrance.x - 1, home.entrance.y + 1};
        if (sim.grid().in_bounds(fresh_wall) && !sim.grid().is_solid_object(fresh_wall)) {
            sim.set_fire_at(fresh_wall, 6000u);
            cage_walls.push_back(fresh_wall);
        }
        m.run(360, [&] {
            // Keep caster hovering near home.entrance so cage_alert stays live during the breach approach.
            if (sim.current_tick() % 24u == 1u && sim.get_unit(caster).hp > 0) {
                const TileCoord hover = (sim.current_tick() / 24u) % 2u == 0u
                    ? TileCoord{home.origin.x + 6, home.origin.y + 1}
                    : TileCoord{home.origin.x + 6, home.origin.y - 1};
                sim.apply_command(foe_cmd(CommandType::GroupMove, caster, hover));
            }
        });
        size_t extinguished = 0;
        for (const TileCoord w : cage_walls) {
            if (!sim.grid().has_fire_at(w)) ++extinguished;
        }
        size_t fire_specials = 0;
        for (const auto& [tick, cmd] : m.sent()) {
            (void)tick;
            if (cmd.type == CommandType::GroupSpecial && has_id(cmd.ants, fire_ant)) ++fire_specials;
        }
        if (std::getenv("R5_DBG")) {
            std::fprintf(stderr, "AI69.1 pingpong=%u repeats=%u flips=%u ext=%zu specials=%zu\n",
                         m.seen().special_pingpong, m.seen().special_repeats, m.seen().order_flips, extinguished, fire_specials);
        }
        ASSERT_EQ(m.seen().special_pingpong, 0u);
        ASSERT_EQ(m.seen().special_repeats, 0u);
        ASSERT_TRUE(fire_specials >= 1u);
        ASSERT_TRUE(extinguished >= 1u);
    } TEST_END();

    TEST_CASE("AI69.2 Moving Victim At d <= 2: Zero Same-Victim Re-Aim Resets, Zero Bursts, Actual Pursuit Progress And Hit Landed") {
        sim::SimulationEngine sim;
        empty_field(sim, 6902);
        const HillInfo home = MapInfo(sim).hill(0);
        sim.set_player_score(0, 400);
        add_pile(sim, 42, 42, 200, 10);
        fill_mud(sim, TileCoord{home.raid.x + 1, home.raid.y - 4}, TileCoord{home.raid.x + 16, home.raid.y + 8});
        const TileCoord start1{home.raid.x + 4, home.raid.y + 1};
        const TileCoord start2{home.raid.x + 4, home.raid.y + 2};
        const uint32_t f1 = sim.spawn_unit(0, sim::AntType::Combat, start1);
        const uint32_t f2 = sim.spawn_unit(0, sim::AntType::Combat, start2);
        const uint32_t victim = sim.spawn_unit(1, sim::AntType::Thief, TileCoord{home.raid.x + 6, home.raid.y + 1});
        const uint16_t hp0 = sim.get_unit(victim).hp;
        R5Match m(sim, 6902);
        ASSERT_TRUE(m.ok());
        // Victim steps 1-2 tiles every 10 ticks while staying ~2 tiles away from our walking Combat pair (1v1 t=2630..2765).
        const std::array<TileCoord, 4> kite{{{home.raid.x + 6, home.raid.y + 2}, {home.raid.x + 7, home.raid.y + 2},
                                             {home.raid.x + 7, home.raid.y}, {home.raid.x + 6, home.raid.y}}};
        size_t step = 0;
        bool left_start = false;
        m.run(360, [&] {
            if (const auto* f = snapshot_of(sim, f1)) {
                if (f->tile_x != start1.x || f->tile_y != start1.y) left_start = true;
            }
            if (const auto* f = snapshot_of(sim, f2)) {
                if (f->tile_x != start2.x || f->tile_y != start2.y) left_start = true;
            }
            if (sim.current_tick() <= 200u && sim.current_tick() % 10u == 1u && sim.get_unit(victim).hp > 0) {
                sim.apply_command(foe_cmd(CommandType::GroupMove, victim, kite[step++ % kite.size()]));
            }
        });
        const auto* v_end = snapshot_of(sim, victim);
        const bool damaged = v_end == nullptr || v_end->hp < hp0;
        if (std::getenv("R5_DBG")) {
            std::fprintf(stderr, "AI69.2 reaim=%u bursts=%u resets=%u left=%d dmg=%d\n",
                         m.seen().reaim_same_victim, m.seen().walk_reset_bursts, m.seen().walk_resets, left_start ? 1 : 0, damaged ? 1 : 0);
        }
        ASSERT_EQ(m.seen().reaim_same_victim, 0u);
        ASSERT_EQ(m.seen().walk_reset_bursts, 0u);
        ASSERT_TRUE(left_start);
        ASSERT_TRUE(damaged);
    } TEST_END();

    TEST_CASE("AI69.3 Competing Producers (rescue_ally + combat / guard_hill): Zero Order Flips While Legitimate Defensive Switches Stay Intact") {
        // (a) Competing producers: rescue_ally (formerly commit=false) vs guard_hill / combat on the same Combat Ant.
        {
            sim::SimulationEngine sim;
            empty_field(sim, 6903);
            const HillInfo home = MapInfo(sim).hill(0);
            sim.set_player_score(0, 400);
            add_pile(sim, 42, 42, 200, 10);
            fill_mud(sim, TileCoord{home.raid.x + 1, home.raid.y - 4}, TileCoord{home.raid.x + 18, home.raid.y + 12});
            const uint32_t c1 = sim.spawn_unit(0, sim::AntType::Combat, TileCoord{home.raid.x + 6, home.raid.y + 3});
            const uint32_t ally_w = sim.spawn_unit(0, sim::AntType::Worker, TileCoord{home.raid.x + 12, home.raid.y + 8});
            const uint32_t attacker = sim.spawn_unit(1, sim::AntType::Worker, TileCoord{home.raid.x + 13, home.raid.y + 8});
            const uint32_t thief = sim.spawn_unit(1, sim::AntType::Thief, TileCoord{home.raid.x + 6, home.raid.y - 2});
            R5Match m(sim, 6903);
            ASSERT_TRUE(m.ok());
            uint8_t next_hp = 9;
            m.run(260, [&] {
                const uint64_t t = sim.current_tick();
                // Trigger rescue_crises periodically while thief oscillates outside doorstep (d=5..7) to tempt guard_hill/combat.
                if (t == 12u || t == 40u || t == 68u || t == 96u) {
                    if (sim.get_unit(ally_w).hp > 4 && sim.get_unit(attacker).hp > 0) {
                        sim.set_unit_hp_for_scenario(ally_w, next_hp);
                        if (next_hp > 5) --next_hp;
                    }
                }
                if (t % 20u == 1u && sim.get_unit(thief).hp > 0) {
                    const TileCoord dest = (t / 20u) % 2u == 0u
                        ? TileCoord{home.raid.x + 5, home.raid.y - 2}
                        : TileCoord{home.raid.x + 7, home.raid.y - 2};
                    sim.apply_command(foe_cmd(CommandType::GroupMove, thief, dest));
                }
            });
            if (std::getenv("R5_DBG")) {
                std::fprintf(stderr, "AI69.3(a) flips=%u bursts=%u unreasoned=%llu c1=%u\n",
                             m.seen().order_flips, m.seen().walk_reset_bursts,
                             static_cast<unsigned long long>(m.bot().stats().unreasoned_interrupts), c1);
            }
            ASSERT_EQ(m.seen().order_flips, 0u);
            ASSERT_EQ(m.seen().walk_reset_bursts, 0u);
            ASSERT_EQ(m.bot().stats().unreasoned_interrupts, 0u);
        }
        // (b) Positive control: legitimate DoorstepRaid switch interrupts a committed non-doorstep walk immediately.
        {
            sim::SimulationEngine sim;
            empty_field(sim, 6913);
            const HillInfo home = MapInfo(sim).hill(0);
            sim.set_player_score(0, 400);
            add_pile(sim, 42, 42, 200, 10);
            fill_mud(sim, TileCoord{home.raid.x + 1, home.raid.y - 3}, TileCoord{home.raid.x + 18, home.raid.y + 6});
            const uint32_t c1 = sim.spawn_unit(0, sim::AntType::Combat, TileCoord{home.raid.x + 7, home.raid.y + 1});
            const uint32_t far_thief = sim.spawn_unit(1, sim::AntType::Thief, TileCoord{home.raid.x + 13, home.raid.y + 1});
            R5Match m(sim, 6913);
            ASSERT_TRUE(m.ok());
            // Let c1 commit to chasing far_thief (d=13 from raid, NOT doorstep).
            m.run(20, [&] {
                if (sim.current_tick() == 1u) {
                    sim.apply_command(foe_cmd(CommandType::GroupMove, far_thief, TileCoord{home.raid.x + 12, home.raid.y + 1}));
                }
            });
            // Now a doorstep Thief appears within 2 tiles of home.raid while c1 is mid-walk!
            const TileCoord door_tile{home.raid.x + 2, home.raid.y};
            const uint32_t door_thief = sim.spawn_unit(1, sim::AntType::Thief, door_tile);
            const uint64_t spawn_tick = sim.current_tick();
            m.run(60);
            bool switched_to_door = false;
            for (const R5Decision& d : m.decisions(true)) {
                if (d.tick >= spawn_tick && d.tick <= spawn_tick + 32u && d.cmd == "attack" && has_id(d.admitted, c1)) {
                    const auto* dt = snapshot_of(sim, door_thief);
                    if (TileCoord{d.x, d.y}.chebyshev_dist(door_tile) <= 2 ||
                        (dt != nullptr && TileCoord{d.x, d.y} == TileCoord{dt->tile_x, dt->tile_y})) {
                        switched_to_door = true;
                        break;
                    }
                }
            }
            ASSERT_TRUE(switched_to_door);
        }
    } TEST_END();

    TEST_CASE("AI69.4 Blocked Pickup And Combat Retry Spam: Bounded 24-Tick Backoff Yields Zero Blocked Retries") {
        sim::SimulationEngine sim;
        empty_field(sim, 6904);
        const HillInfo home = MapInfo(sim).hill(0);
        sim.set_player_score(0, 300);
        add_pile(sim, 26, 14, 100, 25);
        // One Worker stands inside the hill doorway (0 living Fire Ants), with a Fire hat and enemy outside the fire cage.
        sim.spawn_unit(0, sim::AntType::Worker, home.entrance);
        sim.grid_mut().place_powerup(20, 12, 2);   // Fire hat unreachable through the closed fire cage
        sim.spawn_unit(1, sim::AntType::Worker, TileCoord{21, 12});
        R5Match m(sim, 6904);
        ASSERT_TRUE(m.ok());
        // Open start so static_map_open == true, then drop a complete closed fire ring sealing the Worker inside.
        m.run(8);
        std::vector<TileCoord> walls;
        build_tight_fire_cage(sim, home, walls);
        ASSERT_TRUE(walls.size() >= 8u);
        m.run(220);
        if (std::getenv("R5_DBG")) {
            std::fprintf(stderr, "AI69.4 stats.blocked_retry=%llu\n",
                         static_cast<unsigned long long>(m.bot().stats().blocked_retry));
        }
        ASSERT_EQ(m.bot().stats().blocked_retry, 0u);
        // Also verify in the trace that no static block reason repeats on the same ant/tile inside 24 ticks.
        MovementObserver trace_obs;
        for (const R5Decision& d : m.decisions(false)) {
            BotTraceDecision td;
            td.tick = d.tick;
            td.seat = 0;
            td.outcome = d.outcome.c_str();
            td.reason = d.reason.c_str();
            td.type = d.cmd == "move" ? CommandType::GroupMove
                    : d.cmd == "attack" ? CommandType::GroupAttack
                    : d.cmd == "special" ? CommandType::GroupSpecial
                    : CommandType::None;
            td.x = d.x;
            td.y = d.y;
            td.proposed = d.proposed;
            td.admitted = d.admitted;
            td.interrupt_reason = d.interrupt_reason.c_str();
            trace_obs.observe_decision(td);
        }
        ASSERT_EQ(trace_obs.seat(0).blocked_retry, 0u);
    } TEST_END();

    TEST_CASE("AI69.5 Survival Escapes (Critical Heal, Drowning Shore Dodge, Bomb Dodge, Self-Defense) Interrupt Committed Ant Within Next Eligible Look") {
        // (a) Critical heal interrupts a committed walking Combat Ant
        {
            sim::SimulationEngine sim;
            empty_field(sim, 6905);
            const HillInfo home = MapInfo(sim).hill(0);
            add_pile(sim, 42, 42, 200, 10);
            fill_mud(sim, TileCoord{14, 14}, TileCoord{34, 30});
            const uint32_t ant = sim.spawn_unit(0, sim::AntType::Combat, TileCoord{18, 18});
            const uint32_t far_foe = sim.spawn_unit(1, sim::AntType::Worker, TileCoord{28, 22});
            R5Match m(sim, 6905);
            ASSERT_TRUE(m.ok());
            m.run(16, [&] {
                if (sim.current_tick() == 1u) sim.apply_command(foe_cmd(CommandType::GroupMove, far_foe, TileCoord{29, 22}));
            });
            // Drop HP to critical while walking -> step_heal must interrupt promptly toward home.entrance.
            ASSERT_TRUE(sim.set_unit_hp_for_scenario(ant, 2));
            const uint64_t t_hurt = sim.current_tick();
            m.run(24);
            bool healed = false;
            for (const R5Decision& d : m.decisions(true)) {
                if (d.tick >= t_hurt && d.tick <= t_hurt + 16u && d.step == "heal" && has_id(d.admitted, ant)) {
                    healed = true;
                    break;
                }
            }
            ASSERT_TRUE(healed);
        }
        // (b) Drowning shore dodge interrupts a committed walking ant beside water
        {
            sim::SimulationEngine sim;
            empty_field(sim, 6915);
            add_pile(sim, 42, 42, 200, 10);
            // Water pool at x=22..26, y=18..24; our Worker stands at shore (21, 21), enemy Combat Ant at (20, 21) -> knockback lands in water!
            for (int32_t y = 18; y <= 24; ++y)
                for (int32_t x = 22; x <= 26; ++x) sim.set_terrain(x, y, sim::TERRAIN_WATER);
            const uint32_t ant = sim.spawn_unit(0, sim::AntType::Worker, TileCoord{21, 21});
            sim.spawn_unit(1, sim::AntType::Combat, TileCoord{20, 21});
            R5Match m(sim, 6915);
            ASSERT_TRUE(m.ok());
            m.run(24);
            bool dodged = false;
            for (const R5Decision& d : m.decisions(true)) {
                if (d.step == "leash_chases" && d.cmd == "move" && has_id(d.admitted, ant)) {
                    dodged = true;
                    break;
                }
            }
            ASSERT_TRUE(dodged || m.bot().stats().drown_dodges >= 1u);
        }
        // (c) Bomb knockback dodge interrupts a vulnerable committed ant beside an enemy with an enemy bomb on the knockback landing tile
        {
            sim::SimulationEngine sim;
            empty_field(sim, 6925);
            add_pile(sim, 42, 42, 200, 10);
            const uint32_t ant = sim.spawn_unit(0, sim::AntType::Worker, TileCoord{22, 22});
            ASSERT_TRUE(sim.set_unit_hp_for_scenario(ant, 5));
            sim.spawn_unit(1, sim::AntType::Combat, TileCoord{21, 22});
            // Combat Ant knocks east by 4 tiles: (22,22) -> (26,22)
            sim.grid_mut().place_bomb(26u, 22u, 1u);
            R5Match m(sim, 6925);
            ASSERT_TRUE(m.ok());
            m.run(24);
            bool escaped = false;
            for (const R5Decision& d : m.decisions(true)) {
                if ((d.step == "leash_chases" || d.step == "heal" || d.step == "reflexes") && has_id(d.admitted, ant)) {
                    escaped = true;
                    break;
                }
            }
            ASSERT_TRUE(escaped);
        }
        // (d) Self-defense interrupts a committed walking Combat Ant struck by an adjacent enemy
        {
            sim::SimulationEngine sim;
            empty_field(sim, 6935);
            const HillInfo home = MapInfo(sim).hill(0);
            sim.set_player_score(0, 400);
            add_pile(sim, 42, 42, 200, 10);
            fill_mud(sim, TileCoord{home.raid.x + 2, home.raid.y - 2}, TileCoord{home.raid.x + 18, home.raid.y + 8});
            const uint32_t c1 = sim.spawn_unit(0, sim::AntType::Combat, TileCoord{home.raid.x + 5, home.raid.y + 2});
            sim.spawn_unit(1, sim::AntType::Thief, TileCoord{home.raid.x + 14, home.raid.y + 2});
            R5Match m(sim, 6935);
            ASSERT_TRUE(m.ok());
            m.run(14);   // c1 starts walking east toward the Thief
            // Spawn an adjacent enemy Worker and deal a hit to c1 -> retaliate must interrupt within <= 12 ticks!
            const auto* pos = snapshot_of(sim, c1);
            ASSERT_TRUE(pos != nullptr);
            const TileCoord ambusher_tile{pos->tile_x, pos->tile_y + 1};
            sim.spawn_unit(1, sim::AntType::Worker, ambusher_tile);
            ASSERT_TRUE(sim.set_unit_hp_for_scenario(c1, 8));
            const uint64_t hit_tick = sim.current_tick();
            m.run(20);
            bool retaliated = false;
            for (const R5Decision& d : m.decisions(true)) {
                if (d.tick >= hit_tick && d.tick <= hit_tick + 16u && has_id(d.admitted, c1) &&
                    d.cmd == "attack" && TileCoord{d.x, d.y}.chebyshev_dist(ambusher_tile) <= 1) {
                    retaliated = true;
                    break;
                }
            }
            ASSERT_TRUE(retaliated);
        }
    } TEST_END();

    TEST_CASE("AI69.6 Duplicate Special Cast Suppressed While Intentional Ring Extinguish->Relight And Bomber Defuse->Plant Succeed") {
        // (a) Intentional ring extinguish -> relight works cleanly once fire state flips, with zero duplicate unchanged casts
        {
            sim::SimulationEngine sim;
            empty_field(sim, 6906);
            sim.form_alliance(0, 2);
            add_pile(sim, 14, 12, 200, 10);
            sim.spawn_unit(0, sim::AntType::Fire, TileCoord{13, 9});
            sim.spawn_unit(0, sim::AntType::Worker, TileCoord{12, 10});
            sim.spawn_unit(1, sim::AntType::Worker, TileCoord{48, 30});
            sim.spawn_unit(2, sim::AntType::Worker, TileCoord{10, 46});
            const auto ring = east_tiles(MapInfo(sim).hill(0));
            for (size_t i = 0; i < ring.size(); ++i) sim.set_fire_at(ring[i], i == 0 ? 500u : 6000u);
            R5Match m(sim, 6906, r5_commander({{"ring_keep", 1}, {"ally_ring", 0}, {"ring_thefts", 0},
                                               {"bomber_meta", 0}, {"torch_lock", 0}, {"thief_guard", 0}}));
            ASSERT_TRUE(m.ok());
            m.run(800);
            ASSERT_TRUE(m.bot().stats().ring_refreshes >= 1u);
            ASSERT_TRUE(m.bot().stats().ring_lights >= 1u);
            ASSERT_TRUE(sim.grid().has_fire_at(ring[0]));
            ASSERT_TRUE(sim.grid().get_fire_timer(ring[0]) > 2000u);
            ASSERT_EQ(m.seen().special_repeats, 0u);
        }
        // (b) Bomber defuse -> plant works cleanly once bomb state flips, with zero duplicate unchanged casts
        {
            sim::SimulationEngine sim;
            empty_field(sim, 6916);
            const HillInfo home = MapInfo(sim).hill(0);
            add_pile(sim, 22, 16, 200, 10);
            sim.spawn_unit(0, sim::AntType::Bomber, TileCoord{home.entrance.x + 2, home.entrance.y + 3});
            sim.spawn_unit(0, sim::AntType::Worker, TileCoord{home.entrance.x + 4, home.entrance.y + 4});
            sim.spawn_unit(0, sim::AntType::Worker, TileCoord{home.entrance.x + 5, home.entrance.y + 4});
            sim.spawn_unit(1, sim::AntType::Worker, TileCoord{48, 40});
            const TileCoord enemy_bomb{home.entrance.x + 5, home.entrance.y + 2};
            sim.grid_mut().place_bomb(static_cast<uint32_t>(enemy_bomb.x), static_cast<uint32_t>(enemy_bomb.y), 1u);
            R5Match m(sim, 6916, r5_commander({{"torch_lock", 0}, {"thief_guard", 0}}));
            ASSERT_TRUE(m.ok());
            m.run(400);
            ASSERT_TRUE(m.bot().stats().defusals >= 1u);
            ASSERT_FALSE(sim.grid().has_bomb_at(enemy_bomb));
            ASSERT_TRUE(m.bot().stats().perimeter_bombs >= 1u);
            ASSERT_EQ(m.seen().special_repeats, 0u);
        }
        // (c) Duplicate Ignite cast suppression on mud walk (2v1 repair_first double-ignite pattern)
        {
            sim::SimulationEngine sim;
            empty_field(sim, 6926);
            const HillInfo home = MapInfo(sim).hill(0);
            sim.set_player_score(0, 400);
            add_pile(sim, 40, 40, 200, 10);
            fill_mud(sim, TileCoord{home.raid.x, home.raid.y - 2}, TileCoord{home.raid.x + 12, home.raid.y + 6});
            sim.spawn_unit(0, sim::AntType::Fire, TileCoord{home.raid.x + 8, home.raid.y + 1});
            const uint32_t thief = sim.spawn_unit(1, sim::AntType::Thief, home.raid);
            R5Match m(sim, 6926, r5_commander({{"bomber_meta", 0}, {"torch_lock", 0}, {"thief_guard", 0}}));
            ASSERT_TRUE(m.ok());
            // Trigger thefts >= 2 so repair_first activates immediately while the Fire Ant walks across mud to east_tiles.
            m.run(2);
            sim.set_player_score(0, 350);
            m.run(4);
            sim.set_player_score(0, 300);
            m.run(4);
            sim.get_unit(thief).hp = 0;
            sim.get_unit(thief).state = sim::UnitState::Dead;
            sim.mark_world_state_dirty();
            m.run(200);
            if (std::getenv("R5_DBG")) {
                std::fprintf(stderr, "AI69.6(c) special_repeats=%u special_commit_rejects=%llu\n",
                             m.seen().special_repeats, static_cast<unsigned long long>(m.bot().stats().special_commit_rejects));
            }
            ASSERT_EQ(m.seen().special_repeats, 0u);
        }
    } TEST_END();

    TEST_CASE("AI69.7 Close Same-Victim Follow-Up: >= 3 Consecutive Damaging Hits Within <= 40t Cadence (HUD 1:15 Pattern + Prequeue)") {
        // (a) Close same-victim beatdown (HUD 1:15 pattern): >= 3 consecutive damaging hits within <= 40t cadence!
        size_t best_streak = 0;
        for (const uint32_t seed : {6907u, 6917u, 6927u}) {
            sim::SimulationEngine sim;
            empty_field(sim, seed);
            const HillInfo home = MapInfo(sim).hill(0);
            sim.set_player_score(0, 400);
            add_pile(sim, 42, 42, 100, 10);
            // Two Workers beside a doorstep Thief (no 4-tile Combat knockback, ~22t Worker hit clip cadence as in HUD 1:15).
            const TileCoord target_tile{home.raid.x + 2, home.raid.y + 1};
            sim.spawn_unit(0, sim::AntType::Worker, TileCoord{target_tile.x - 1, target_tile.y});
            sim.spawn_unit(0, sim::AntType::Worker, TileCoord{target_tile.x, target_tile.y + 1});
            const uint32_t foe = sim.spawn_unit(1, sim::AntType::Thief, target_tile);
            R5Match m(sim, seed);
            ASSERT_TRUE(m.ok());
            uint16_t prev_hp = sim.get_unit(foe).hp;
            std::vector<uint64_t> hit_ticks;
            m.run(220, [&] {
                const auto* f = snapshot_of(sim, foe);
                const uint16_t cur = f != nullptr ? static_cast<uint16_t>(f->hp) : uint16_t{0};
                if (cur < prev_hp) {
                    hit_ticks.push_back(sim.current_tick());
                    prev_hp = cur;
                }
            });
            size_t run_len = hit_ticks.empty() ? 0u : 1u;
            for (size_t i = 1; i < hit_ticks.size(); ++i) {
                if (hit_ticks[i] - hit_ticks[i - 1] <= 40u) ++run_len;
                else run_len = 1u;
                best_streak = std::max(best_streak, run_len);
            }
            best_streak = std::max(best_streak, run_len);
            if (std::getenv("R5_DBG")) {
                std::fprintf(stderr, "AI69.7(a) seed=%u hits(%zu):", seed, hit_ticks.size());
                for (uint64_t ht : hit_ticks) std::fprintf(stderr, " %llu", (unsigned long long)ht);
                std::fprintf(stderr, "\n");
            }
            ASSERT_EQ(m.seen().walk_reset_bursts, 0u);
            ASSERT_EQ(m.seen().reaim_same_victim, 0u);
        }
        // (b) Open-field 2v1 knockback duel: prequeues fire cleanly, enemy is killed, zero bursts & zero reaim_same_victim!
        size_t prequeues = 0;
        for (const uint32_t seed : {6907u, 6917u, 6927u}) {
            sim::SimulationEngine sim;
            empty_field(sim, seed);
            add_pile(sim, 42, 42, 100, 10);
            sim.spawn_unit(0, sim::AntType::Combat, TileCoord{20, 22});
            sim.spawn_unit(0, sim::AntType::Combat, TileCoord{20, 23});
            const uint32_t foe = sim.spawn_unit(1, sim::AntType::Combat, TileCoord{22, 22});
            R5Match m(sim, seed);
            ASSERT_TRUE(m.ok());
            m.run(320);
            ASSERT_TRUE(snapshot_of(sim, foe) == nullptr);
            for (const R5Decision& d : m.decisions(true)) {
                if (d.cmd != "attack" || !d.follow_up) continue;
                const auto f_it = m.frames.find(d.tick);
                if (f_it == m.frames.end()) continue;
                for (const uint32_t id : d.admitted) {
                    for (const auto& a : f_it->second) {
                        if (a.id == id && a.state == sim::UnitState::Attacking &&
                            TileCoord{a.tile_x, a.tile_y}.chebyshev_dist(TileCoord{d.x, d.y}) >= 2) {
                            ++prequeues;
                        }
                    }
                }
            }
            ASSERT_EQ(m.seen().walk_reset_bursts, 0u);
            ASSERT_EQ(m.seen().reaim_same_victim, 0u);
        }
        if (std::getenv("R5_DBG")) {
            std::fprintf(stderr, "AI69.7 best_streak=%zu prequeues=%zu\n", best_streak, prequeues);
        }
        ASSERT_TRUE(best_streak >= 3u);
        ASSERT_TRUE(prequeues >= 1u);
    } TEST_END();

    TEST_CASE("AI69.8 Route Reopening Retries Promptly AND Rejected Replacement Preserves Live Prior Commitment") {
        // (a) Route reopening: once the fire box around a blocked Fire hat opens, the Worker retries promptly (< 24t backoff)!
        {
            sim::SimulationEngine sim;
            empty_field(sim, 6908);
            const HillInfo home = MapInfo(sim).hill(0);
            sim.set_player_score(0, 100);
            add_pile(sim, 26, 14, 100, 25);
            const uint32_t w = sim.spawn_unit(0, sim::AntType::Worker, TileCoord{home.origin.x + 6, home.origin.y + 2});
            const TileCoord hat{home.origin.x + 11, home.origin.y + 2};
            sim.grid_mut().place_powerup(hat.x, hat.y, 2);
            sim.spawn_unit(1, sim::AntType::Worker, TileCoord{48, 40});
            R5Match m(sim, 6908);
            ASSERT_TRUE(m.ok());
            m.run(1);   // Initializes static_map_open == true.
            // Cage home.starts (fire_caged == true, 0 Fire Ants -> step_cage_breach Sec 3 wants Fire hat) AND box the hat in fire.
            for (const TileCoord s : home.starts) {
                if (sim.grid().in_bounds(s)) sim.set_fire_at(s, 6000u);
            }
            for (int32_t dy = -1; dy <= 1; ++dy) {
                for (int32_t dx = -1; dx <= 1; ++dx) {
                    if (!dx && !dy) continue;
                    sim.set_fire_at(TileCoord{hat.x + dx, hat.y + dy}, 6000u);
                }
            }
            // Run 12 ticks so w hits fire_cage/unreachable and arms the 24-tick backoff (still inside 24t window!).
            m.run(12);
            // Open the west side of the hat box: route reopens -> backoff must invalidate and admit pick_up promptly!
            const uint64_t open_tick = sim.current_tick();
            sim.grid_mut().clear_firewall(static_cast<uint32_t>(hat.x - 1), static_cast<uint32_t>(hat.y));
            m.run(20);
            bool retried_promptly = false;
            for (const R5Decision& d : m.decisions(true)) {
                if (d.tick >= open_tick && d.tick <= open_tick + 16u && has_id(d.admitted, w) &&
                    TileCoord{d.x, d.y} == hat) {
                    retried_promptly = true;
                    break;
                }
            }
            ASSERT_TRUE(retried_promptly);
        }
        // (b) Rejected replacement preserves live prior commitment (pending-vs-sent commit lifecycle).
        {
            sim::SimulationEngine sim;
            empty_field(sim, 6918);
            const HillInfo home = MapInfo(sim).hill(0);
            sim.set_player_score(0, 100);
            add_pile(sim, 42, 42, 200, 10);
            fill_mud(sim, TileCoord{home.raid.x + 1, home.raid.y - 3}, TileCoord{home.raid.x + 18, home.raid.y + 8});
            const uint32_t c1 = sim.spawn_unit(0, sim::AntType::Combat, TileCoord{home.raid.x + 5, home.raid.y + 2});
            const uint32_t t1 = sim.spawn_unit(1, sim::AntType::Thief, TileCoord{home.raid.x + 8, home.raid.y + 2});
            const MapInfo map(sim);
            auto bot = r5_commander();
            MemoryBotTraceSink trace;
            bot->start(BotContext{0, profile_for(Level::Hard), 6918u, &map, &trace});

            // 1. Tick 1: bot commits c1 to attacking t1, and engine confirms Fate::Sent.
            sim.tick();
            Orders o1;
            bot->think(BotView::build(sim, 0, &map), o1);
            ASSERT_TRUE(!o1.intents().empty());
            const sim::Command cmd1 = o1.intents().front().command;
            ASSERT_EQ(cmd1.type, CommandType::GroupAttack);
            ASSERT_TRUE(has_id(cmd1.ants, c1));
            sim.apply_command(cmd1);
            bot->on_command(cmd1, Bot::Fate::Sent, sim.current_tick());
            // Advance until c1 is physically Walking toward t1 (pathmgr answers within ~4-6 ticks).
            for (int i = 0; i < 10 && sim.get_unit(c1).loco_action != sim::AntUnit::kActionWalk; ++i) sim.tick();
            ASSERT_EQ(sim.get_unit(c1).loco_action, sim::AntUnit::kActionWalk);

            // 2. Spawn a doorstep Thief to force a replacement proposal on c1, then REJECT it (Fate::Filtered)!
            const uint32_t t_door = sim.spawn_unit(1, sim::AntType::Thief, TileCoord{home.raid.x + 2, home.raid.y});
            sim.tick();
            Orders o2;
            bot->think(BotView::build(sim, 0, &map), o2);
            ASSERT_TRUE(!o2.intents().empty());
            const sim::Command cmd2 = o2.intents().front().command;
            ASSERT_TRUE(has_id(cmd2.ants, c1));
            // Deliver Fate::Filtered (NOT applied to engine!): live commitment to t1 MUST survive intact!
            bot->on_command(cmd2, Bot::Fate::Filtered, sim.current_tick());

            // 3. Remove t_door cleanly (set_unit_hp_for_scenario clamps hp >= 1) and place a closer NON-doorstep Thief (t2).
            sim.get_unit(t_door).hp = 0;
            sim.get_unit(t_door).state = sim::UnitState::Dead;
            sim.mark_world_state_dirty();
            const TileCoord t2_tile{home.raid.x + 5, home.raid.y + 5};
            sim.spawn_unit(1, sim::AntType::Thief, t2_tile);
            for (int i = 0; i < 4; ++i) sim.tick();
            // Still inside t1's 24-tick commit window: c1's live commitment to t1 survived Fate::Filtered,
            // so c1 must NOT receive ANY competing or redundant re-order here!
            Orders o3;
            bot->think(BotView::build(sim, 0, &map), o3);
            bool reordered_c1 = false;
            for (const Intent& in : o3.intents()) {
                if (has_id(in.command.ants, c1)) reordered_c1 = true;
            }
            if (std::getenv("R5_DBG")) {
                std::fprintf(stderr, "AI69.8(b) o3_intents=%zu reordered_c1=%d\n", o3.intents().size(), reordered_c1 ? 1 : 0);
            }
            (void)t1;
            ASSERT_FALSE(reordered_c1);
        }
    } TEST_END();

    TEST_CASE("AI69.9 MudHump, Token-Row/Doorway/Expedition Timing, And Rejected MudHump Preserves Original Order And Discards Speculative State") {
        // (a) MudHump harvest across an 8-tile mud trench stays fast & clean
        {
            sim::SimulationEngine sim;
            empty_field(sim, 6909);
            const HillInfo hill = MapInfo(sim).hill(0);
            fill_mud(sim, TileCoord{hill.origin.x + 4, 0}, TileCoord{hill.origin.x + 12, static_cast<int32_t>(sim.grid().height()) - 1});
            add_pile(sim, hill.origin.x + 13, hill.origin.y + 1, 20, 50);
            sim.spawn_unit(0, sim::AntType::Worker, TileCoord{hill.origin.x + 4, hill.origin.y + 1});
            R5Match m(sim, 6909);
            ASSERT_TRUE(m.ok());
            m.run(900);
            ASSERT_TRUE(m.bot().mud_hump().chains_emitted() >= 1u);
            ASSERT_TRUE(sim.get_player_score(0) > 0);
            ASSERT_EQ(m.seen().walk_reset_bursts, 0u);
            ASSERT_EQ(m.seen().order_flips, 0u);
            ASSERT_EQ(m.bot().stats().unreasoned_interrupts, 0u);
        }
        // (b) Doorway, token-row, and expedition timing in real ISLANDS & TREASURE matches with replay parity
        for (const char* map_name : {"ISLANDS", "TREASURE"}) {
            ArenaSpec s;
            s.level = &level_of(map_name);
            s.seed = 3u;
            s.max_ticks = 2400;
            s.latency_ticks = 3;
            s.record = true;
            s.bots = {BotSpec{0, "standard", Level::Hard, Style::Random}, BotSpec{1, "standard", Level::Hard, Style::Random}};
            const ArenaResult r = play_match(s);
            ASSERT_TRUE(r.error.empty());
            ASSERT_TRUE(replay_commands(s, r).ok);
            for (const ArenaSeatResult& seat : r.seats) {
                ASSERT_EQ(seat.commander.simultaneous_violations, 0u);
                ASSERT_EQ(seat.unreasoned_interrupts, 0u);
            }
        }
        // (c) Rejected MudHump transformation preserves original authorized move AND discards speculative MudHump state
        {
            sim::SimulationEngine sim;
            empty_field(sim, 6929);
            const HillInfo hill = MapInfo(sim).hill(0);
            fill_mud(sim, TileCoord{hill.origin.x + 4, 0}, TileCoord{hill.origin.x + 12, static_cast<int32_t>(sim.grid().height()) - 1});
            add_pile(sim, hill.origin.x + 13, hill.origin.y + 1, 20, 50);
            const uint32_t w = sim.spawn_unit(0, sim::AntType::Worker, TileCoord{hill.origin.x + 4, hill.origin.y + 1});
            const MapInfo map(sim);
            // Set a tight APM (2 releases/min) and burn 1 release so a 1-click GroupMove fits, while a multi-click MudHump chain exceeds APM!
            auto p = CommanderParams::for_level(Level::Hard);
            p.apm = 2u;
            auto bot = std::make_unique<CommanderBot>(Level::Hard, CommanderStyle::Balanced, p);
            bot->start(BotContext{0, profile_for(Level::Hard), 6929u, &map, nullptr});
            sim.tick();
            // Burn 1 release via a harmless Hatch/Queue command fate so releases.size() == 1 (only 1 click remaining < chain size).
            sim::Command dummy;
            dummy.type = sim::CommandType::SetQueuePoint;
            dummy.issuer = 0;
            dummy.tile_x = static_cast<int16_t>(hill.entrance.x);
            dummy.tile_y = static_cast<int16_t>(hill.entrance.y);
            bot->on_command(dummy, Bot::Fate::Sent, sim.current_tick());
            for (int i = 0; i < 12; ++i) sim.tick();
            Orders out;
            bot->think(BotView::build(sim, 0, &map), out);
            // Original 1-click move must be preserved, multi-click MudHump chain must NOT bypass APM, and speculative chains_emitted stays 0!
            ASSERT_EQ(out.intents().size(), 1u);
            ASSERT_EQ(out.intents().front().command.type, CommandType::GroupMove);
            ASSERT_TRUE(has_id(out.intents().front().command.ants, w));
            ASSERT_EQ(out.intents().front().chain, 0u);
            ASSERT_EQ(bot->mud_hump().chains_emitted(), 0u);
        }
    } TEST_END();
}
