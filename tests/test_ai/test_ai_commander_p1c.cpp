// AI68: CommanderBot Stage 1C / 1C-R2 (Issue #794): one walk-commit and interrupt policy for the chase producers
// (src/ants_ai/commander_policy.cpp), with guard_hill, combat(), pursue(), step_rush_peel(), punish_rush() and hunt()
// all asking it instead of a reissue check each. Every world runs the real Hard bot through the BotController with
// the shared arena observer (arena_observer.hpp) and the read-only decision trace, guard_hill/bomber_meta/torch_lock on.
//   AI68.1 multi-Thief pursuit on mud: no walk-reset burst; interrupts (doorstep, finish, landing, self-defense) win
//   AI68.2 a 280-tick raid: settled HillGuards are not re-posted, at most 2 post clicks per ant, no other producer
//          moves a posted guard, and the guards end within 1 tile of the post (live lease survives idle cleanup)
//   AI68.3 a confirmed leash recall is honored by guard_hill and the lone Defend, except for a real doorstep Thief
//   AI68.4 only the Assemble rally skips ants within 1 tile of the rally tile; Withdraw still sends the pack
//   AI68.5 follow_up audit (switch / continuation / ambiguous) over world (a) and duel seeds 6811..6830: no switch
//          is a follow-up, continuations and knockback landing stages keep their victim
//   AI68.6 a carrying Bomber is never peeled; an empty one only in self-defense or a local last resort; rescue
//          takes the helper and never the Bomber
//   AI68.7 MudHump chains, knockback/flinch prequeue (duel) and Kills187 matches stay clean (replay parity)
//   AI68.8 (1C-R3) a posted HillGuard is no ready rush defender: the peel calls the Worker backup, never the guard
//   AI68.9 (1C-R3) a chaser of a lone looting Thief keeps its walk (no doorstep self-interrupt) and closes in
//   AI68.10 (1C-R3) two Thieves take turns at the doorstep: the switch to the arriving one is immediate, no ping-pong
//   AI68.11 (1C-R4) a cut-off Combat Ant and three Workers against a 24-power rush: no harvester or unreachable ant is
//           credited, so the peel sends all three Workers (30 >= 24), never two (20) on the cut-off ant's strength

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
#include "ants_ai/reach_guard.hpp"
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
    std::vector<uint32_t> admitted, proposed;
    bool follow_up{}, urgent{};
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
        frames[sim_.current_tick()] = sim_.get_ant_snapshots();   // the world as this look reads it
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
            d.proposed = ids_of(field(line, "proposed"));
            d.follow_up = field(line, "follow_up") == "true";
            d.urgent = field(line, "priority") == "urgent";
            out.push_back(d);
        }
        return out;
    }
    std::map<uint64_t, std::vector<sim::AntSnapshot>> frames;   // every ant before each look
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

using Frames = std::map<uint64_t, std::vector<sim::AntSnapshot>>;

/// The ant `id` (or, with a tile, the living ant of another seat on it) as the look at `tick` read the world
const sim::AntSnapshot* seen_at(const Frames& frames, uint64_t tick, uint32_t id, TileCoord t = TileCoord{-1, -1}, uint8_t seat = 0) {
    const auto f = frames.find(tick);
    if (f == frames.end()) return nullptr;
    for (const auto& a : f->second)
        if (t.x < 0 ? a.id == id : (a.player_id != seat && a.hp > 0 && TileCoord{a.tile_x, a.tile_y} == t)) return &a;
    return nullptr;
}

/// Item 6, audited from the decision trace. Each ant's last attack victim is followed: a knockback landing-stage move
/// (a move beside its victim in flight) keeps it, any other move, stop or special marks it moved. A chase producer's
/// Urgent attack is then
///   - a definite switch when an admitted ant never attacked before or last attacked another enemy: never a follow-up;
///   - a definite continuation when every admitted ant last attacked this enemy within 50 ticks (its combo window) with
///     no move between but a landing stage: always a follow-up (also when the producer proposed more ants);
///   - otherwise (same victim, older or after a move) the bot's own chase memory decides: not asserted.
struct FollowAudit {
    size_t follow_ups{}, continuations{}, filtered_continuations{}, switches{}, stagings{}, staged_follow_ups{};
};

void audit_follow_ups(const std::vector<Decision>& ds, const Frames& frames, FollowAudit& out) {
    struct Last { uint32_t victim; uint64_t tick; bool staged, moved; };
    std::map<uint32_t, std::pair<uint64_t, uint32_t>> held;   // a staged ant: (combo window end, its victim)
    std::map<uint32_t, Last> last;
    const auto chase_step = [](const std::string& s) {
        return s == "combat" || s == "guard_hill" || s == "punish_rush" || s == "rush_peel" || s == "hunt" || s == "rescue_ally";
    };
    for (const Decision& d : ds) {
        const TileCoord at{d.x, d.y};
        // A staged Combat Ant keeps its combo victim: economy() holds it off food while that victim, within 6 tiles,
        // is in knockback, flinch or stun or down to 6 HP (commander_economy.cpp). A later order ends the watch.
        const bool harvest_step = d.step == "economy" || d.step == "contest_harvest" || d.step == "pickup" || d.step == "deposit";
        for (const uint32_t id : d.admitted) {
            const auto h = held.find(id);
            if (h == held.end()) continue;
            const auto* a = seen_at(frames, d.tick, id);
            const auto* v = seen_at(frames, d.tick, h->second.second);
            const bool combo_live = d.tick < h->second.first && a != nullptr && v != nullptr && v->hp > 0 &&
                TileCoord{a->tile_x, a->tile_y}.chebyshev_dist(TileCoord{v->tile_x, v->tile_y}) <= 6 &&
                (v->state == sim::UnitState::Knockback || v->state == sim::UnitState::Flinch || v->state == sim::UnitState::Stunned || v->hp <= 6);
            if (harvest_step) ASSERT_FALSE(combo_live);
            held.erase(h);
        }
        if (d.cmd != "attack") {
            for (const uint32_t id : d.admitted) {
                const auto it = last.find(id);
                if (it == last.end()) continue;
                const auto* v = seen_at(frames, d.tick, it->second.victim);
                const bool landing = d.cmd == "move" && v != nullptr && v->state == sim::UnitState::Knockback &&
                                     TileCoord{v->tile_x, v->tile_y}.chebyshev_dist(at) <= 5;
                if (landing) {
                    it->second.tick = d.tick;
                    it->second.staged = true;
                    ++out.stagings;
                    held[id] = {d.tick + 50u, it->second.victim};
                } else {
                    it->second.moved = true;
                }
            }
            continue;
        }
        const auto* foe = seen_at(frames, d.tick, 0, at);
        if (foe == nullptr) continue;
        bool staged = false, switching = false, continuing = true;
        for (const uint32_t id : d.admitted) {
            const auto it = last.find(id);
            switching = switching || it == last.end() || it->second.victim != foe->id;
            continuing = continuing && it != last.end() && it->second.victim == foe->id && !it->second.moved && d.tick <= it->second.tick + 50u;
            staged = staged || (it != last.end() && it->second.staged);
        }
        if (chase_step(d.step) && d.urgent) {
            if (switching) {
                ++out.switches;
                ASSERT_FALSE(d.follow_up);   // a target switch (or a first click) is never one
            } else if (continuing) {
                ++out.continuations;
                if (d.proposed.size() > d.admitted.size()) ++out.filtered_continuations;
                if (staged) ++out.staged_follow_ups;
                ASSERT_TRUE(d.follow_up);   // the surviving attackers all continue: the follow-up lane (and prequeue) stays
            }
        }
        if (d.follow_up) ++out.follow_ups;
        for (const uint32_t id : d.admitted) last[id] = Last{foe->id, d.tick, false, false};
    }
}

/// Stage 1C-R3 doorstep priority, audited from the trace. A Thief is a doorstep raid within 3 tiles of our raid tile, or
/// with loot within 12. Only an ant walking more than 5 tiles from the new Thief is judged (no landing, finish or melee
/// interrupt reaches it there: only the doorstep one). `switches` counts one clicked at a doorstep Thief within the
/// 24-tick walk commit of its sent attack at another Thief that raids no doorstep (the mandatory interrupt). The
/// reverse, pulled off a Thief still at the doorstep onto another, is raider ping-pong: never.
struct DoorAudit {
    size_t switches{}, ping_pong{};
};

/// The admitted attack `d` left the controller for `id` (a refused click commits no walk)
bool sent_attack(const Match& m, const Decision& d, uint32_t id) {
    return std::any_of(m.sent().begin(), m.sent().end(), [&](const auto& s) {
        return s.first >= d.tick && s.first <= d.tick + 30u && s.second.type == CommandType::GroupAttack && s.second.tile_x == d.x &&
               s.second.tile_y == d.y && holds(s.second.ants, id);
    });
}

void audit_doorstep(const Match& m, TileCoord raid, DoorAudit& out) {
    const auto doorstep = [&](const sim::AntSnapshot& t) {
        const int32_t d = TileCoord{t.tile_x, t.tile_y}.chebyshev_dist(raid);
        return t.type == sim::AntType::Thief && t.hp > 0 && (d <= 3 || ((t.is_holding || t.carried_points) && d <= 12));
    };
    const auto sent = [&](const Decision& d, uint32_t id) { return sent_attack(m, d, id); };
    std::map<uint32_t, std::pair<uint64_t, uint32_t>> last;   // ant -> (tick, Thief) of its last sent attack click
    for (const Decision& d : m.admitted()) {
        const auto* foe = d.cmd == "attack" ? seen_at(m.frames, d.tick, 0, TileCoord{d.x, d.y}) : nullptr;
        for (const uint32_t id : d.admitted) {
            const auto it = last.find(id);
            if (foe != nullptr && it != last.end() && it->second.second != foe->id && d.tick < it->second.first + 24u && doorstep(*foe)) {
                const auto* was = seen_at(m.frames, d.tick, it->second.second);
                const auto* a = seen_at(m.frames, d.tick, id);
                if (was != nullptr && was->hp > 0 && was->type == sim::AntType::Thief && a != nullptr &&
                    a->state == sim::UnitState::Walking && TileCoord{a->tile_x, a->tile_y}.chebyshev_dist(TileCoord{d.x, d.y}) > 5)
                    ++(doorstep(*was) ? out.ping_pong : out.switches);
            }
            if (foe != nullptr && foe->type == sim::AntType::Thief && sent(d, id)) last[id] = {d.tick, foe->id};
            else last.erase(id);
        }
    }
}

/// P26.27's duel: two Combat Ants of ours beside one enemy Combat Ant (knockback, flinch, landing stages), a Worker off
void duel_world(sim::SimulationEngine& sim, uint32_t seed) {
    empty_field(sim, seed);
    add_pile(sim, 40, 40, 100, 10);
    sim.spawn_unit(0, sim::AntType::Combat, TileCoord{20, 22});
    sim.spawn_unit(0, sim::AntType::Combat, TileCoord{20, 23});
    sim.spawn_unit(1, sim::AntType::Combat, TileCoord{22, 22});
    sim.spawn_unit(1, sim::AntType::Worker, TileCoord{25, 16});
}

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
        // Stage 1C-R3: no defender ping-pongs between two Thieves both at the doorstep (the switch itself: AI68.10)
        DoorAudit door;
        audit_doorstep(m, home.raid, door);
        ASSERT_EQ(door.ping_pong, 0u);
    } TEST_END();

    TEST_CASE("AI68.2 A Thief On Our Mound: The Combat Ants Take The Exit Post And Hold It Long Past The Generic Idle Cleanup (16 Ticks On Hard): No Click Re-Posts A Settled Guard, No Other Step Pulls A Posted Guard While The Thief Stays") {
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
        const uint64_t raid_ticks = 280;
        m.run(raid_ticks, [&] {
            // the Thief sits on the raid tile (on the mound) all along
            if (sim.get_unit(thief).hp > 0 && TileCoord{sim.get_unit(thief).pos.x, sim.get_unit(thief).pos.y} != home.raid)
                sim.apply_command(order_of(CommandType::GroupMove, thief, home.raid));
        });
        m.dump();
        const auto ds = m.admitted();
        uint64_t post_tick = 0;
        TileCoord post{-1, -1};
        std::map<uint32_t, size_t> post_clicks;
        for (const Decision& d : ds) {
            if (d.step != "guard_hill" || d.cmd != "move") continue;
            if (!post_tick) {
                post_tick = d.tick;
                post = TileCoord{d.x, d.y};
            }
            ASSERT_TRUE((TileCoord{d.x, d.y}) == post);
            ASSERT_TRUE(!d.admitted.empty());
            for (const uint32_t id : d.admitted) {
                ASSERT_TRUE(id == c1 || id == c2);
                ++post_clicks[id];
                // never a second post click for a guard already settled at the post (1 tile)
                const auto* s = seen_at(m.frames, d.tick, id);
                ASSERT_TRUE((s != nullptr && TileCoord{s->tile_x, s->tile_y}.chebyshev_dist(post) > 1));
            }
        }
        ASSERT_TRUE(post_tick > 0 && post_tick + 200u <= raid_ticks);
        ASSERT_TRUE(post_clicks[c1] <= 2u && post_clicks[c2] <= 2u);
        // The bounded lease outlives the idle cleanup: for the whole raid after the post (200+ ticks, idle at the post)
        // no other step (combat, pursue, hunt, the rush peels, economy) sends a posted guard anywhere.
        for (const Decision& d : ds)
            if (d.tick > post_tick && d.step != "guard_hill") ASSERT_FALSE(holds(d.admitted, c1) || holds(d.admitted, c2));
        for (const uint32_t id : {c1, c2}) {
            const auto* s = snapshot_of(sim, id);
            ASSERT_TRUE((s == nullptr || TileCoord{s->tile_x, s->tile_y}.chebyshev_dist(post) <= 1));
        }
        ASSERT_EQ(m.seen().walk_reset_bursts, 0u);
        ASSERT_TRUE(m.bot().stats().thief_guards >= 1u);
    } TEST_END();

    TEST_CASE("AI68.3 Leash And Shun Hold After A Leash Recall: No guard_hill Click And No Lone combat() Click Sends A Recalled Ant Back Within 60 Ticks Unless Its Target Is A Real Doorstep Raid (A Thief Within 3 Tiles Of Our Raid Tile, Or One With Loot Within 12) (Whole TREASURE Matches)") {
        size_t recalls = 0, guards = 0, checked = 0;
        for (const uint32_t seed : {1u, 2u, 3u, 4u, 5u, 6u}) {
            ArenaSpec s;
            s.level = &level_of("TREASURE");
            s.seed = seed;
            s.max_ticks = 6000;
            s.latency_ticks = 3;
            s.bots = {BotSpec{0, "standard", Level::Hard, Style::Random}, BotSpec{1, "standard", Level::Hard, Style::Random}};
            MemoryBotTraceSink trace;
            s.trace = &trace;
            // Only sections 1 and 2 of leash_chases increment chase_leashes. Read it after the look:
            // a shore dodge can move four tiles, and a real recall can fall back to that same shore tile.
            std::array<const CommanderBot*, 2> bots{};
            s.factory = [&](const BotSpec& b) {
                auto bot = std::make_unique<CommanderBot>(b.level);
                bots.at(b.seat) = bot.get();
                return bot;
            };
            struct Look { uint64_t leashes{}; bool defend{}; };
            std::vector<std::array<Look, 2>> looks(static_cast<size_t>(s.max_ticks) + 1u);
            Frames frames;
            s.on_tick = [&](const sim::SimulationEngine& e) {
                frames[e.current_tick()] = e.get_ant_snapshots();
                auto& row = looks.at(static_cast<size_t>(e.current_tick()));
                for (size_t i = 0; i < bots.size(); ++i)
                    row[i] = {bots[i]->stats().chase_leashes, bots[i]->goal() == ColonyGoal::Defend};
            };
            sim::SimulationEngine world;
            start_match(world, "TREASURE", seed, 2);
            const MapInfo map(world);
            const ArenaResult r = play_match(s);
            ASSERT_TRUE(r.error.empty());
            std::map<std::pair<uint32_t, uint32_t>, uint64_t> recalled;   // (seat, ant) -> last confirmed recall tick
            for (const std::string& line : trace.lines()) {
                if (line.find("\"type\":\"decision\"") == std::string::npos || line.find("\"outcome\":\"admitted\"") == std::string::npos) continue;
                const auto seat = static_cast<uint32_t>(std::stoul(field(line, "seat")));
                const uint64_t tick = std::stoull(field(line, "tick"));
                const std::string step = field(line, "step");
                const std::string cmd = field(line, "cmd");
                const auto ants = ids_of(field(line, "admitted"));
                const auto t = static_cast<size_t>(tick);
                const auto& look = looks.at(t).at(seat);
                if (step == "leash_chases" && look.leashes > looks.at(t - 1u).at(seat).leashes) {
                    for (const uint32_t a : ants) recalled[{seat, a}] = tick;
                    if (cmd == "move") ++recalls;   // Audit real stops too, but still require a recall move.
                    continue;
                }
                if (cmd != "attack") continue;
                const bool guard = step == "guard_hill";
                guards += guard;
                const TileCoord at{std::stoi(field(line, "x")), std::stoi(field(line, "y"))};
                const auto* foe = seen_at(frames, tick, 0, at, static_cast<uint8_t>(seat));
                if (foe == nullptr) foe = seen_at(frames, tick - 1, 0, at, static_cast<uint8_t>(seat));
                const auto& home = map.hill(static_cast<uint8_t>(seat));
                const int32_t d = at.chebyshev_dist(home.raid);
                // A squad pursuit can issue to one ant. Lone Defend requires a solo proposal and a home threat.
                const bool lone = step == "combat" && look.defend && ants.size() == 1u &&
                                  ids_of(field(line, "proposed")).size() == 1u && (d <= 8 || at.chebyshev_dist(home.entrance) <= 10);
                const bool doorstep = foe != nullptr && foe->type == sim::AntType::Thief &&
                                      (d <= 3 || ((foe->is_holding || foe->carried_points) && d <= 12));
                for (const uint32_t a : ants) {
                    const auto it = recalled.find({seat, a});
                    if (it == recalled.end() || tick >= it->second + 60u) continue;
                    ++checked;   // (every attack on a recalled ant within its cooldown: only these two must be doorstep)
                    if (guard || lone) ASSERT_TRUE(doorstep);
                }
            }
        }
        if (std::getenv("P1C_DBG")) std::fprintf(stderr, "AI68.3 recalls=%zu guards=%zu checked=%zu\n", recalls, guards, checked);
        ASSERT_TRUE(recalls >= 1u && guards >= 1u);
        ASSERT_TRUE(checked >= 1u);   // the cooldown window was exercised on real clicks (not a vacuous pass)
    } TEST_END();

    TEST_CASE("AI68.4 The Rally Filter Is Assemble-Only: No Assemble Rally Sends An Ant Already Within 1 Tile Of The Rally Tile; The Withdraw Move To The Queue Point Is Not Held To That Rule (Whole TREASURE Matches)") {
        size_t rally_moves = 0, withdraw_moves = 0;
        for (const uint32_t seed : {1u, 2u, 3u, 4u, 5u, 6u}) {
            ArenaSpec s;
            s.level = &level_of("TREASURE");
            s.seed = seed;
            s.max_ticks = 6000;
            s.latency_ticks = 3;
            s.bots = {BotSpec{0, "standard", Level::Hard, Style::Random}, BotSpec{1, "standard", Level::Hard, Style::Random}};
            MemoryBotTraceSink trace;
            s.trace = &trace;
            std::map<uint64_t, std::map<uint32_t, TileCoord>> at;   // every ant's tile after each tick (a look reads it)
            std::map<uint64_t, std::array<TileCoord, 2>> queue;     // each seat's queue point (the Withdraw tile)
            std::map<uint64_t, std::vector<TileCoord>> flying;      // ants in knockback (a pursue() landing stage's prey)
            s.on_tick = [&](const sim::SimulationEngine& e) {
                auto& row = at[e.current_tick()];
                for (const auto& a : e.get_ant_snapshots()) {
                    row[a.id] = TileCoord{a.tile_x, a.tile_y};
                    if (a.state == sim::UnitState::Knockback) flying[e.current_tick()].push_back(TileCoord{a.tile_x, a.tile_y});
                }
                const auto& w = e.get_world_state();
                queue[e.current_tick()] = {w.hill_orders[0].queue, w.hill_orders[1].queue};
            };
            const ArenaResult r = play_match(s);
            ASSERT_TRUE(r.error.empty());
            for (const std::string& line : trace.lines()) {
                if (line.find("\"type\":\"decision\"") == std::string::npos || line.find("\"outcome\":\"admitted\"") == std::string::npos ||
                    field(line, "step") != "combat" || field(line, "cmd") != "move") continue;
                const uint64_t tick = std::stoull(field(line, "tick"));
                const auto seat = static_cast<size_t>(std::stoul(field(line, "seat")));
                const TileCoord to{std::stoi(field(line, "x")), std::stoi(field(line, "y"))};
                const auto it = at.find(tick);
                const auto q = queue.find(tick);
                if (it == at.end() || q == queue.end() || seat > 1u) continue;
                // (Stage 1C-R3: pursue()'s knockback landing stage is a combat move too, beside its prey: no rally)
                const auto fl = flying.find(tick);
                if (fl != flying.end() && std::any_of(fl->second.begin(), fl->second.end(), [&](TileCoord f) { return f.chebyshev_dist(to) <= 5; }))
                    continue;
                const bool withdraw = to == q->second[seat];
                (withdraw ? withdraw_moves : rally_moves) += 1;
                if (withdraw) continue;   // (Withdraw sends its whole pack: Stage 1C filtered it too)
                for (const uint32_t id : ids_of(field(line, "admitted"))) {
                    const auto t = it->second.find(id);
                    if (t != it->second.end()) ASSERT_TRUE(t->second.chebyshev_dist(to) > 1);
                }
            }
        }
        ASSERT_TRUE(rally_moves >= 1u && withdraw_moves >= 1u);
    } TEST_END();

    TEST_CASE("AI68.5 follow_up Only On The Same Committed Victim, Decided By The Surviving Attackers: Continuations Are Follow-Ups (Also When A Mate Was Filtered Out), Switches Never Are, And A Knockback Landing Stage Keeps The Victim") {
        FollowAudit audit;
        // (a) two Combat Ants among a Worker, a Thief and a far Worker: first clicks, switches and continuations
        {
            sim::SimulationEngine sim;
            empty_field(sim, 6805);
            const HillInfo home = MapInfo(sim).hill(0);
            sim.set_player_score(0, 300);
            add_pile(sim, 34, 44, 200, 10);
            sim.spawn_unit(0, sim::AntType::Combat, TileCoord{home.raid.x + 4, home.raid.y + 4});
            sim.spawn_unit(0, sim::AntType::Combat, TileCoord{home.raid.x + 5, home.raid.y + 4});
            sim.spawn_unit(1, sim::AntType::Worker, TileCoord{home.raid.x + 9, home.raid.y + 4});
            sim.spawn_unit(1, sim::AntType::Thief, TileCoord{home.raid.x + 9, home.raid.y + 12});
            sim.spawn_unit(1, sim::AntType::Worker, TileCoord{home.raid.x + 16, home.raid.y + 6});
            Match m(sim, 6805);
            ASSERT_TRUE(m.ok());
            m.run(700);
            audit_follow_ups(m.admitted(), m.frames, audit);
        }
        // (b) P26.27's duel: knockback, flinch and landing stages between the strikes
        for (uint32_t seed = 6811u; seed <= 6830u; ++seed) {
            sim::SimulationEngine sim;
            duel_world(sim, seed);
            Match m(sim, seed);
            ASSERT_TRUE(m.ok());
            m.run(400);
            m.dump();
            audit_follow_ups(m.admitted(), m.frames, audit);
        }
        if (std::getenv("P1C_DBG"))
            std::fprintf(stderr, "AI68.5 follow_ups=%zu continuations=%zu filtered=%zu switches=%zu stagings=%zu staged_follow_ups=%zu\n", audit.follow_ups,
                         audit.continuations, audit.filtered_continuations, audit.switches, audit.stagings, audit.staged_follow_ups);
        ASSERT_TRUE(audit.switches >= 1u);
        ASSERT_TRUE(audit.continuations >= 1u && audit.follow_ups >= 1u);   // the rule is no blanket "never a follow-up"
        ASSERT_TRUE(audit.stagings >= 1u);   // landing stages happened (and kept their combo victim: audit_follow_ups)
    } TEST_END();

    TEST_CASE("AI68.6 A Rush At Our Hill: rush_peel And rescue_ally Never Poach A Bomber Carrying Food Home; An Empty One (On Its Own Bomber Work) Only In Self-Defense Or As The Doorstep Last Resort; The Rescue Goes To The Helper, Never The Nearer Bomber") {
        for (const bool carrying : {true, false}) {
            sim::SimulationEngine sim;
            empty_field(sim, carrying ? 6806 : 6816);
            const HillInfo home = MapInfo(sim).hill(0);
            sim.set_player_score(0, 300);
            add_pile(sim, home.raid.x + 14, home.raid.y + 10, 200, 10);
            const uint32_t bomber = sim.spawn_unit(0, sim::AntType::Bomber, TileCoord{home.raid.x + 7, home.raid.y + 5});
            if (carrying) {
                sim.get_unit(bomber).carried_points = 25;
                sim.get_unit(bomber).holding = 1;
            }
            std::vector<uint32_t> workers;
            for (int i = 0; i < 4; ++i) workers.push_back(sim.spawn_unit(0, sim::AntType::Worker, TileCoord{home.raid.x + 4 + i, home.raid.y + 3}));
            std::vector<uint32_t> rush;
            for (int i = 0; i < 4; ++i) rush.push_back(sim.spawn_unit(1, sim::AntType::Worker, TileCoord{home.raid.x + 6 + i % 2, home.raid.y + 1 + i / 2}));
            Match m(sim, carrying ? 6806 : 6816);
            ASSERT_TRUE(m.ok());
            m.run(300, [&] {
                if (sim.current_tick() % 20 != 1) return;
                for (const uint32_t r : rush)
                    if (sim.get_unit(r).hp > 0) sim.apply_command(order_of(CommandType::GroupMove, r, TileCoord{home.raid.x + 2, home.raid.y + 2}));
            });
            size_t peels = 0, rush_rescues = 0, crisis_rescues = 0, bomber_work = 0;
            for (const Decision& d : m.admitted()) {
                if ((d.step == "bomber_meta" || d.step == "specialists") && holds(d.admitted, bomber)) ++bomber_work;
                if (d.step != "rush_peel" && d.step != "rescue_ally") continue;
                ++(d.step == "rush_peel" ? peels : rush_rescues);
                if (!holds(d.admitted, bomber)) continue;
                // never a Bomber carrying food home; an empty one only defends itself (its attacker beside it) or is the
                // doorstep last resort (the target within 3 tiles of our raid tile, no free local Worker or Combat Ant)
                const auto* b = seen_at(m.frames, d.tick, bomber);
                ASSERT_FALSE(carrying);
                ASSERT_TRUE((b != nullptr && (TileCoord{b->tile_x, b->tile_y}.chebyshev_dist(TileCoord{d.x, d.y}) <= 1 ||
                                              TileCoord{d.x, d.y}.chebyshev_dist(home.raid) <= 3)));
            }
            // P26.26's midfield crisis with the Bomber nearer the attacker than the Combat helper: the rescue goes out,
            // and it is the helper's, never the Bomber's
            {
                sim::SimulationEngine crisis;
                empty_field(crisis, carrying ? 6826 : 6836);
                add_pile(crisis, 12, 16, 120, 10);
                const uint32_t hit = crisis.spawn_unit(0, sim::AntType::Worker, TileCoord{24, 24});
                const uint32_t helper = crisis.spawn_unit(0, sim::AntType::Combat, TileCoord{16, 24});
                const uint32_t b2 = crisis.spawn_unit(0, sim::AntType::Bomber, TileCoord{22, 25});
                if (carrying) {
                    crisis.get_unit(b2).carried_points = 25;
                    crisis.get_unit(b2).holding = 1;
                }
                crisis.spawn_unit(1, sim::AntType::Worker, TileCoord{25, 24});
                Match r(crisis, carrying ? 6826 : 6836);
                ASSERT_TRUE(r.ok());
                r.run(12);
                crisis.set_unit_hp_for_scenario(hit, 8);
                r.run(60);
                for (const Decision& d : r.admitted()) {
                    if (d.step != "rescue_ally") continue;
                    ++crisis_rescues;
                    ASSERT_TRUE(holds(d.admitted, helper));
                    ASSERT_FALSE(holds(d.admitted, b2));
                }
            }
            if (std::getenv("P1C_DBG"))
                std::fprintf(stderr, "AI68.6 carrying=%d peels=%zu rush_rescues=%zu crisis_rescues=%zu bomber_work=%zu\n", carrying ? 1 : 0, peels,
                             rush_rescues, crisis_rescues, bomber_work);
            // (Stage 1C-R3: each sub-case proves its own invariant: the rush is peeled, the crisis gets its own rescue.)
            ASSERT_TRUE(peels >= 1u);
            ASSERT_TRUE(crisis_rescues >= 1u);
            ASSERT_TRUE(carrying || bomber_work >= 1u);   // the empty Bomber is busy on its own site (GoToSite / Plant), not idle
            ASSERT_TRUE(m.bot().stats().rush_peels >= 1u);
            (void)workers;
        }
    } TEST_END();

    TEST_CASE("AI68.7 MudHump Chains, Knockback/Flinch Prequeue And 187 Stay Clean: A Hard Commander Mud-Humps Its Harvest With No Burst; A Striking Combat Ant Prequeues Its Next Blow On A Knocked-Back Or Flinching Victim; Score And 187 Matches Replay, No Violations") {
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
        // (b) the duel: an attack admitted for an ant still striking (Attacking) at a victim 2-5 tiles off in knockback
        // or flinch is the prequeue, and it rides the follow-up lane
        {
            size_t prequeues = 0;
            for (const uint32_t seed : {6815u, 6825u, 6835u}) {
                sim::SimulationEngine sim;
                duel_world(sim, seed);
                Match m(sim, seed);
                ASSERT_TRUE(m.ok());
                m.run(400);
                for (const Decision& d : m.admitted()) {
                    if (d.cmd != "attack") continue;
                    const auto* foe = seen_at(m.frames, d.tick, 0, TileCoord{d.x, d.y});
                    if (foe == nullptr || (foe->state != sim::UnitState::Knockback && foe->state != sim::UnitState::Flinch)) continue;
                    for (const uint32_t id : d.admitted) {
                        const auto* a = seen_at(m.frames, d.tick, id);
                        const int32_t dist = a == nullptr ? 0 : TileCoord{a->tile_x, a->tile_y}.chebyshev_dist(TileCoord{d.x, d.y});
                        if (a == nullptr || a->state != sim::UnitState::Attacking || dist < 2 || dist > 5) continue;
                        ++prequeues;
                        ASSERT_TRUE(d.follow_up);
                    }
                }
                ASSERT_EQ(m.seen().walk_reset_bursts, 0u);
            }
            if (std::getenv("P1C_DBG")) std::fprintf(stderr, "AI68.7 prequeues=%zu\n", prequeues);
            ASSERT_TRUE(prequeues >= 1u);
        }
        // (c) whole matches (Score on TREASURE, 187 on TINY) replay bit-exact with no simultaneous clicks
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

    TEST_CASE("AI68.8 Two Combat Ants And A Free Worker Against A Three-Worker Rush While A Thief Sits On Our Mound: The Posted HillGuard Is No Ready Defender, So rush_peel Calls The Worker Up Beside The Free Combat Ant (Never The Guard)") {
        // (Stage 1C-R3, P1 #4: counted with the guard, 40 power against 24 + 15 was "handled" and the peel returned
        // before the guard was excluded; without it, 20 is not, and the Worker brings the stand to 30 against 24.
        // Stage 1C-R4: give the guard time to take the post before spawning the rush and the two free defenders.)
        sim::SimulationEngine sim;
        empty_field(sim, 6808);
        const HillInfo home = MapInfo(sim).hill(0);
        sim.set_player_score(0, 100);   // A bank to defend, below the cost of hatching another Worker.
        add_pile(sim, 40, 40, 200, 10);
        const uint32_t guard = sim.spawn_unit(0, sim::AntType::Combat, TileCoord{home.raid.x + 4, home.raid.y - 1});
        const uint32_t thief = sim.spawn_unit(1, sim::AntType::Thief, home.raid);
        Match m(sim, 6808);
        ASSERT_TRUE(m.ok());
        const auto keep_thief = [&] {
            if (sim.get_unit(thief).hp > 0 && TileCoord{sim.get_unit(thief).pos.x, sim.get_unit(thief).pos.y} != home.raid)
                sim.apply_command(order_of(CommandType::GroupMove, thief, home.raid));
        };
        m.run(24, keep_thief);
        // the rush holds 6 to 7 tiles out (local enemy strength 24: the Thief on the mound stays out of its 4 tiles)
        const uint32_t free_c = sim.spawn_unit(0, sim::AntType::Combat, TileCoord{home.raid.x + 10, home.raid.y + 9});
        const uint32_t worker = sim.spawn_unit(0, sim::AntType::Worker, TileCoord{home.raid.x + 2, home.raid.y + 9});
        std::vector<std::pair<uint32_t, TileCoord>> rush;
        for (int32_t i = 0; i < 3; ++i) {
            const TileCoord at{home.raid.x + 6 + i % 2, home.raid.y + 4 + i};
            rush.emplace_back(sim.spawn_unit(1, sim::AntType::Worker, at), at);
            ASSERT_TRUE(sim.set_unit_hp_for_scenario(rush.back().first, 8));
        }
        m.run(120, [&] {
            keep_thief();
            for (const auto& r : rush)
                if (sim.get_unit(r.first).hp > 0 && TileCoord{sim.get_unit(r.first).pos.x, sim.get_unit(r.first).pos.y} != r.second &&
                    sim.current_tick() % 8 == 1)
                    sim.apply_command(order_of(CommandType::GroupMove, r.first, r.second));
        });
        m.dump();
        uint64_t posted = 0;
        TileCoord post{-1, -1};
        size_t worker_peels = 0;
        for (const Decision& d : m.admitted()) {
            if (!posted && d.step == "guard_hill" && d.cmd == "move" && holds(d.admitted, guard)) {
                posted = d.tick;
                post = TileCoord{d.x, d.y};
            }
            if (!posted || d.step != "rush_peel") continue;
            ASSERT_FALSE(holds(d.admitted, guard));
            // Check the post and the live Thief during the first 40-tick lease.
            if (d.tick >= posted + 40u || d.cmd != "attack" || !holds(d.admitted, worker)) continue;
            const auto* g = seen_at(m.frames, d.tick, guard);
            const auto* t = seen_at(m.frames, d.tick, thief);
            ASSERT_TRUE((g && g->hp && TileCoord{g->tile_x, g->tile_y}.chebyshev_dist(post) <= 1));
            ASSERT_TRUE((t && t->hp && TileCoord{t->tile_x, t->tile_y}.chebyshev_dist(home.raid) <= 2));
            ASSERT_TRUE(holds(d.admitted, free_c));
            ASSERT_TRUE(std::any_of(m.sent().begin(), m.sent().end(), [&](const auto& s) {
                const auto& c = s.second;
                return s.first >= d.tick && s.first <= d.tick + 30u && c.type == CommandType::GroupAttack &&
                       c.tile_x == d.x && c.tile_y == d.y && holds(c.ants, worker) && holds(c.ants, free_c);
            }));
            ++worker_peels;
        }
        if (std::getenv("P1C_DBG")) std::fprintf(stderr, "AI68.8 posted=%llu worker_peels=%zu rush_peels=%llu\n", (unsigned long long)posted, worker_peels,
                                                 (unsigned long long)m.bot().stats().rush_peels);
        ASSERT_TRUE(posted > 0u);
        ASSERT_TRUE(worker_peels >= 1u);   // the Worker backup the guard was standing in for
    } TEST_END();

    TEST_CASE("AI68.9 A Lone Thief Fleeing Our Hill With Loot: The Defender Already Chasing It Keeps Its Walk (No Doorstep Self-Interrupt Every Look, No Walk-Reset Burst) And Closes In") {
        // (Stage 1C-R3: the MEDIUM seed 1 burst: `foe == victim` made the doorstep rule cut the chaser's own walk each
        // time the looting Thief stepped a tile; melee within 2 tiles still answers at once.)
        sim::SimulationEngine sim;
        empty_field(sim, 6809);
        const HillInfo home = MapInfo(sim).hill(0);
        sim.set_player_score(0, 400);
        add_pile(sim, 40, 40, 200, 10);
        mud_box(sim, TileCoord{home.raid.x + 1, home.raid.y - 3}, TileCoord{home.raid.x + 12, home.raid.y + 6});
        const TileCoord start{home.raid.x + 1, home.raid.y + 1};
        const uint32_t c = sim.spawn_unit(0, sim::AntType::Combat, start);
        const uint32_t thief = sim.spawn_unit(1, sim::AntType::Thief, TileCoord{home.raid.x + 4, home.raid.y});
        sim.get_unit(thief).carried_points = 25;
        sim.get_unit(thief).holding = 1;
        const auto hp0 = sim.get_unit(thief).hp;
        Match m(sim, 6809);
        ASSERT_TRUE(m.ok());
        const std::array<TileCoord, 3> legs{{{home.raid.x + 11, home.raid.y + 1}, {home.raid.x + 8, home.raid.y + 5},
                                            {home.raid.x + 11, home.raid.y - 2}}};
        size_t leg = 0;
        m.run(400, [&] {
            if (sim.current_tick() % 40 != 1 || sim.get_unit(thief).hp == 0) return;
            sim.apply_command(order_of(CommandType::GroupMove, thief, legs[leg++ % legs.size()]));
        });
        m.dump();
        ASSERT_EQ(m.seen().walk_reset_bursts, 0u);
        // no self-interrupt: the walking chaser, more than 2 tiles off, is never re-clicked at its own Thief within the
        // 24-tick commit of its last sent attack click (unless that Thief is in knockback/flinch or down to a finish; a
        // move or other order in between ends that walk)
        size_t self_interrupts = 0;
        uint64_t last_click = 0;
        for (const Decision& d : m.admitted()) {
            if (!holds(d.admitted, c)) continue;
            if (d.cmd != "attack") {
                last_click = 0;
                continue;
            }
            const auto* a = seen_at(m.frames, d.tick, c);
            const auto* v = seen_at(m.frames, d.tick, thief);
            if (last_click != 0 && d.tick < last_click + 24u && a != nullptr && v != nullptr && TileCoord{d.x, d.y} == TileCoord{v->tile_x, v->tile_y} &&
                a->state == sim::UnitState::Walking && TileCoord{a->tile_x, a->tile_y}.chebyshev_dist(TileCoord{v->tile_x, v->tile_y}) > 2 && v->hp > 4 &&
                v->state != sim::UnitState::Knockback && v->state != sim::UnitState::Flinch)
                ++self_interrupts;
            last_click = sent_attack(m, d, c) ? d.tick : 0u;
        }
        if (std::getenv("P1C_DBG")) std::fprintf(stderr, "AI68.9 self_interrupts=%zu\n", self_interrupts);
        ASSERT_EQ(self_interrupts, 0u);
        const auto* s = snapshot_of(sim, c);
        const auto* t = snapshot_of(sim, thief);
        ASSERT_TRUE((s == nullptr || TileCoord{s->tile_x, s->tile_y} != start));
        ASSERT_TRUE(t == nullptr || t->hp < hp0);   // it closed in and struck
    } TEST_END();

    TEST_CASE("AI68.10 Two Thieves Take Turns At Our Doorstep: A Defender Walking At The Departing One Is Sent At The Arriving One At Once (Inside Its 24-Tick Commit), And None Ping-Pongs Between Two Thieves Both At The Doorstep") {
        DoorAudit door;
        for (const uint32_t seed : {6810u, 6820u, 6830u}) {
            sim::SimulationEngine sim;
            empty_field(sim, seed);
            const HillInfo home = MapInfo(sim).hill(0);
            sim.set_player_score(0, 400);
            add_pile(sim, 40, 40, 200, 10);
            // our defenders east of the hill beside A's line; B comes in from the south, away from them
            sim.spawn_unit(0, sim::AntType::Combat, TileCoord{home.raid.x + 7, home.raid.y - 1});
            sim.spawn_unit(0, sim::AntType::Combat, TileCoord{home.raid.x + 7, home.raid.y + 1});
            const uint32_t ta = sim.spawn_unit(1, sim::AntType::Thief, TileCoord{home.raid.x + 5, home.raid.y});
            const uint32_t tb = sim.spawn_unit(1, sim::AntType::Thief, TileCoord{home.raid.x - 1, home.raid.y + 11});
            const int32_t off = static_cast<int32_t>(seed / 10u % 3u);
            const TileCoord a_out{home.raid.x + 14, home.raid.y - 2}, a_in{home.raid.x + 5, home.raid.y};
            const TileCoord b_in{home.raid.x + off, home.raid.y + 2}, b_out{home.raid.x - 1, home.raid.y + 11};
            Match m(sim, seed);
            ASSERT_TRUE(m.ok());
            // A runs off east and back (never within 3 of the raid tile); B walks onto the doorstep, leaves, comes back
            m.run(360, [&] {
                const uint64_t t = sim.current_tick();
                if (t % 60u == 1u && sim.get_unit(ta).hp > 0)
                    sim.apply_command(order_of(CommandType::GroupMove, ta, (t / 60u) % 2u == 0u ? a_out : a_in));
                if ((t == 30u || t == 150u || t == 230u) && sim.get_unit(tb).hp > 0)
                    sim.apply_command(order_of(CommandType::GroupMove, tb, t == 150u ? b_out : b_in));
            });
            m.dump();
            audit_doorstep(m, home.raid, door);
        }
        if (std::getenv("P1C_DBG")) std::fprintf(stderr, "AI68.10 door switches=%zu ping_pong=%zu\n", door.switches, door.ping_pong);
        ASSERT_TRUE(door.switches >= 1u);
        ASSERT_EQ(door.ping_pong, 0u);
    } TEST_END();

    TEST_CASE("AI68.11 A Cut-Off Combat Ant And Three Free Workers Against 24 Power: rush_peel Sends All Three Workers And Rejects A Capped Pair As Undersized") {
        sim::SimulationEngine sim;
        empty_field(sim, 6811);
        const HillInfo home = MapInfo(sim).hill(0);
        add_pile(sim, 40, 40, 200, 10);
        // Three invaders at 7 to 9 tiles trigger a mass rush, outside the six-tile all-in radius.
        const TileCoord lead{home.entrance.x + 7, home.entrance.y + 4};
        const TileCoord box{lead.x + 7, lead.y};
        for (int32_t dy = -1; dy <= 1; ++dy)
            for (int32_t dx = -1; dx <= 1; ++dx)
                if (dx || dy) sim.set_terrain(box.x + dx, box.y + dy, sim::TERRAIN_OBSTACLE);
        const uint32_t boxed = sim.spawn_unit(0, sim::AntType::Combat, box);
        std::vector<uint32_t> workers;
        for (int32_t i = 0; i < 3; ++i) {
            workers.push_back(sim.spawn_unit(0, sim::AntType::Worker, TileCoord{lead.x - 4, lead.y + 6 + i}));
            const uint32_t foe = sim.spawn_unit(1, sim::AntType::Worker, TileCoord{lead.x + i, lead.y + i});
            ASSERT_TRUE(sim.set_unit_hp_for_scenario(foe, 8));
        }
        Match m(sim, 6811);
        ASSERT_TRUE(m.ok());
        m.tick();   // First look, before any order leaves the controller or any ant takes a hit.
        const MapInfo map(sim);
        const BotView view = BotView::build(sim, 0, &map);
        ASSERT_TRUE(view.ally() >= sim::MAX_PLAYERS);
        ASSERT_EQ(view.mine().size(), 4u);
        ASSERT_EQ(view.others().size(), 3u);
        int32_t foes = 0;
        for (const auto& e : view.others()) {
            ASSERT_TRUE(e.type == sim::AntType::Worker && e.hp == 8 && e.tile.chebyshev_dist(lead) <= 4);
            ASSERT_TRUE(e.tile.chebyshev_dist(home.entrance) > 6 && e.tile.chebyshev_dist(home.entrance) <= 10);
            foes += e.hp;
        }
        ASSERT_EQ(foes, 24);
        const auto power_of = [&](const std::vector<uint32_t>& ids) {
            int32_t total = 0;
            for (const auto& a : view.mine())
                if (holds(ids, a.id)) total += static_cast<int32_t>(a.hp) * (a.type == sim::AntType::Combat ? 2 : 1);
            return total;
        };
        for (const auto& a : view.mine()) {
            ASSERT_TRUE(a.hp == 10 && a.idle() && !a.holding && !view.has_pending_path(a.id));
            ASSERT_EQ(a.type, a.id == boxed ? sim::AntType::Combat : sim::AntType::Worker);
        }
        // Reproduce R3's early stop at 40 >= 24 + 15 and verify the real filter leaves exactly 20.
        ASSERT_EQ(power_of({boxed, workers[0], workers[1], workers[2]}), 50);
        Orders old_pack;
        old_pack.attack({boxed, workers[0], workers[1]}, lead);
        ASSERT_EQ(old_pack.intents().size(), 1u);
        ASSERT_EQ(power_of(old_pack.intents().front().command.ants), 40);
        const auto cut = ReachGuard::filter(view, view.seat(), old_pack);
        ASSERT_EQ(cut.size(), 1u);
        ASSERT_EQ(cut.front().ants, std::vector<uint32_t>{boxed});
        ASSERT_EQ(old_pack.intents().size(), 1u);
        ASSERT_EQ(power_of(old_pack.intents().front().command.ants), 20);

        // On the same look, a two-ant cap leaves a reachable Worker unsent. Its 10 power must not
        // reduce the requirement from 24 to 14, even when the early reachability check works.
        auto profile = profile_for(Level::Hard);
        profile.max_ants_per_command = 2u;
        MemoryBotTraceSink trace;
        auto capped = hard_commander();
        capped->start(BotContext{0, profile, 6811u, &map, &trace});
        Orders orders;
        capped->think(view, orders);
        bool undersized = false;
        for (const auto& line : trace.lines()) {
            if (field(line, "step") != "rush_peel" || field(line, "cmd") != "attack") continue;
            const auto proposed = ids_of(field(line, "proposed"));
            ASSERT_EQ(proposed.size(), 2u);
            ASSERT_FALSE(holds(proposed, boxed));
            ASSERT_EQ(power_of(proposed), 20);
            ASSERT_EQ(field(line, "outcome"), "rejected");
            ASSERT_EQ(field(line, "reason"), "undersized");
            undersized = true;
        }
        ASSERT_TRUE(undersized);

        // With the normal Hard profile the same first stand must actually send all three Workers.
        const auto decisions = m.admitted();
        ASSERT_EQ(decisions.size(), 1u);
        const auto& peel = decisions.front();
        ASSERT_EQ(peel.step, "rush_peel");
        ASSERT_EQ(peel.cmd, "attack");
        ASSERT_TRUE((TileCoord{peel.x, peel.y} == lead));
        ASSERT_FALSE(holds(peel.proposed, boxed));
        ASSERT_EQ(peel.admitted.size(), workers.size());
        for (const uint32_t w : workers) ASSERT_TRUE(holds(peel.admitted, w));
        ASSERT_EQ(power_of(peel.admitted), 30);
        for (int32_t i = 0; i < 20 && m.sent().empty(); ++i) m.tick();
        m.dump();
        ASSERT_FALSE(m.sent().empty());
        const auto& sent = m.sent().front().second;
        ASSERT_EQ(sent.type, CommandType::GroupAttack);
        ASSERT_TRUE((TileCoord{sent.tile_x, sent.tile_y} == lead));
        ASSERT_EQ(sent.ants, peel.admitted);
    } TEST_END();
}
