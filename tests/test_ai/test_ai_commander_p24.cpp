// Phase 24 (#703): CommanderBot's contested-midfield-first harvesting (src/ants_ai/commander_midfield.cpp).
#include <algorithm>
#include <cstdio>
#include <set>
#include <string>
#include <vector>

#include "ai_test.hpp"
#include "b41_helpers.hpp"
#include "ants_ai/commander_bot.hpp"

using namespace ai_test;
using namespace ants;
using namespace ants::ai;
using namespace b41;

namespace {

std::unique_ptr<CommanderBot> p24_commander(std::initializer_list<std::pair<const char*, int64_t>> knobs) {
    auto p = CommanderParams::for_level(Level::Hard);
    std::string err;
    for (const auto& k : knobs) {
        if (!set_commander_param(p, k.first, k.second, err)) std::fprintf(stderr, "bad knob %s\n", err.c_str());
    }
    return std::make_unique<CommanderBot>(Level::Hard, CommanderStyle::Balanced, p);
}

// The duel field: our hill at (4, 4), the enemy's at (50, 4). The home pile (16, 20) has a distance ratio of about 47,
// so it is ours alone, and it is worth 10 a unit. The midfield pile (27, 6), halfway between the hills, is worth 6.
// That is too little for Phase 16's contested order (it wants equal or better food), and too little for the denial
// order's points per trip, so Phase 23.1 / #701 sends every Worker home. Per trip, though, it earns more than the
// 50% (midfield_rate_percent) of the home pile's that its two-fold swing is worth.
constexpr uint16_t kMidValue = 6;
struct Scene {
    sim::SimulationEngine sim;
    std::vector<uint32_t> workers;
    explicit Scene(int crew, bool team = false, uint16_t mid_value = kMidValue) {
        empty_field(sim);
        if (team) sim.form_alliance(0, 2);
        add_pile(sim, 16, 20, 200, 10);    // home
        add_pile(sim, 27, 6, 200, mid_value);   // midfield
        for (int i = 0; i < crew; ++i) workers.push_back(sim.spawn_unit(0, sim::AntType::Worker, {6 + i, 9}));
        sim.spawn_unit(1, sim::AntType::Worker, {48, 10});   // the rival plays
        if (team) sim.spawn_unit(2, sim::AntType::Worker, {6, 48});
    }
};

std::unique_ptr<CommanderBot> quiet(int64_t midfield) {
    return p24_commander({{"midfield_first", midfield}, {"bomber_meta", 0}, {"torch_lock", 0}, {"thief_guard", 0}});
}

// The first click of each worker (its tile x), -1 for one never ordered.
std::vector<int> first_clicks(Rig& rig, const std::vector<uint32_t>& ants, int ticks) {
    std::vector<int> x(ants.size(), -1);
    for (int i = 0; i < ticks; ++i) rig.tick();
    for (const auto& sent : rig.proposed) {
        const auto& c = sent.second;
        if (c.type != CommandType::GroupMove && c.type != CommandType::GroupSpecial) continue;
        for (size_t k = 0; k < ants.size(); ++k)
            if (x[k] < 0 && std::find(c.ants.begin(), c.ants.end(), ants[k]) != c.ants.end()) x[k] = c.tile_x;
    }
    return x;
}

bool all_midfield(const std::vector<int>& x) {
    for (const int t : x) if (t < 22) return false;
    return true;
}
bool all_home(const std::vector<int>& x) {
    for (const int t : x) if (t < 0 || t > 20) return false;
    return true;
}

}  // namespace

void run_commander_p24_tests() {
    TEST_CASE("Commander P24.1 Midfield knobs have defaults, are set by name and are bounded") {
        const auto p = CommanderParams::for_level(Level::Hard);
        ASSERT_TRUE(p.midfield_first == 1 && p.midfield_rate_percent == 50);
        size_t count = 0;
        const CommanderKnob* knobs = commander_knobs(count);
        std::set<std::string> names;
        for (size_t i = 0; i < count; ++i) names.insert(knobs[i].name);
        ASSERT_TRUE(names.size() == count && names.count("midfield_first") == 1 && names.count("midfield_rate_percent") == 1);
        auto q = p;
        std::string err;
        ASSERT_TRUE(set_commander_param(q, "midfield_first", 0, err) && q.midfield_first == 0);
        ASSERT_TRUE(set_commander_param(q, "midfield_first", 2, err) && q.midfield_first == 2);
        ASSERT_TRUE(!set_commander_param(q, "midfield_first", 3, err));
        ASSERT_TRUE(set_commander_param(q, "midfield_rate_percent", 200, err));
        ASSERT_TRUE(!set_commander_param(q, "midfield_rate_percent", 201, err));
    } TEST_END();

    TEST_CASE("Commander P24.2 Once the crew is hatched, contested midfield food goes before the safe home food") {
        // 0: midfield_first 2 in a duel: every Worker's first trip is to the midfield pile. 1: midfield_first 0: home.
        // 2: the default 1 in a duel acts like 0. 3: midfield_first 1 with an ally (crew of 4): midfield.
        for (int scene = 0; scene < 4; ++scene) {
            const bool team = scene == 3;
            Scene s(team ? 4 : 3, team);
            const int64_t knob = scene == 0 ? 2 : scene == 1 ? 0 : 1;
            Rig rig(s.sim, 0, Level::Hard, quiet(knob), 1, 1);
            const auto x = first_clicks(rig, s.workers, 60);
            const auto& stats = rig.as<CommanderBot>().stats();
            const bool mid = scene == 0 || scene == 3;
            ASSERT_TRUE(mid ? all_midfield(x) : all_home(x));
            ASSERT_TRUE((stats.midfield_looks > 0) == mid);
        }
    } TEST_END();

    TEST_CASE("Commander P24.3 Before the opening crew is hatched (TINY/SMALL tempo) the harvest is untouched") {
        // Two Workers in a duel (the hatch cap is 3): midfield_first 2 proposes exactly what midfield_first 0 does.
        std::vector<std::vector<std::pair<uint64_t, Command>>> runs;
        for (const int64_t knob : {0, 2}) {
            Scene s(2);
            Rig rig(s.sim, 0, Level::Hard, quiet(knob), 1, 1);
            const auto x = first_clicks(rig, s.workers, 600);
            ASSERT_TRUE(all_home(x));
            ASSERT_TRUE(rig.as<CommanderBot>().stats().midfield_looks == 0);
            runs.push_back(rig.proposed);
        }
        ASSERT_TRUE(runs[0] == runs[1]);
    } TEST_END();

    TEST_CASE("Commander P24.4 Workers leave an enemy-guarded midfield pile to the Combat Ants, and go with an escort") {
        // One enemy Combat Ant stands at the midfield pile: too weak for assess_food to concede the zone (opposition 20
        // of the 30 it needs), yet lethal to a Worker. 0: no escort: the Workers keep the home food and the pile is a
        // hot skip. 1: one of our Combat Ants stands there too: it is escorted, the Workers go midfield. 2: the midfield
        // food is worth 20, so Phase 16's contested order alone would send the Workers to it, into the guard: the hot
        // skip keeps them home.
        for (int scene = 0; scene < 3; ++scene) {
            Scene s(3, false, scene == 2 ? uint16_t{20} : kMidValue);
            s.sim.spawn_unit(1, sim::AntType::Combat, {29, 6});
            if (scene == 1) s.sim.spawn_unit(0, sim::AntType::Combat, {25, 6});
            Rig rig(s.sim, 0, Level::Hard, quiet(2), 1, 1);
            const auto x = first_clicks(rig, s.workers, 40);
            const auto& stats = rig.as<CommanderBot>().stats();
            if (scene != 1) {
                ASSERT_TRUE(all_home(x));
                ASSERT_TRUE(stats.midfield_hot_skips > 0);
            } else {
                ASSERT_TRUE(all_midfield(x));
                ASSERT_TRUE(stats.midfield_looks > 0);
            }
        }
    } TEST_END();

    TEST_CASE("Commander P24.5 A Worker kept off its midfield pile falls through to the harvest at once (zero idle)") {
        // The midfield pile is only an order: a hot skip, a strategy limit or a full pile sends the Worker to the next
        // pile at the same look, never to a wait for a midfield click. 0: six Workers, a guarded pile: all home.
        // 1: six Workers, a free pile: all are ordered, the midfield first, the overflow past its cap to the home food.
        for (int scene = 0; scene < 2; ++scene) {
            Scene s(6);
            if (scene == 0) s.sim.spawn_unit(1, sim::AntType::Combat, {29, 6});
            Rig rig(s.sim, 0, Level::Hard, quiet(2), 1, 1);
            const auto x = first_clicks(rig, s.workers, 40);
            for (const int c : x) ASSERT_TRUE(c >= 0);
            if (scene == 0) ASSERT_TRUE(all_home(x));
            else ASSERT_TRUE(std::count_if(x.begin(), x.end(), [](int c) { return c >= 22; }) > 0);
        }
    } TEST_END();

    TEST_CASE("Commander P24.6 midfield_first 0 plays Phase 23.1 / #701 bit for bit") {
        // A duel at 0 and at 1 (2v2 only) proposes the same orders; a 2v2 at 0 never has a midfield look.
        std::vector<std::vector<std::pair<uint64_t, Command>>> runs;
        for (const int64_t knob : {0, 1}) {
            Scene s(3);
            Rig rig(s.sim, 0, Level::Hard, quiet(knob), 1, 1);
            rig.run(1500);
            ASSERT_TRUE(rig.as<CommanderBot>().stats().midfield_looks == 0);
            runs.push_back(rig.proposed);
        }
        ASSERT_TRUE(!runs[0].empty() && runs[0] == runs[1]);
        Scene t(4, true);
        Rig rig(t.sim, 0, Level::Hard, quiet(0), 1, 1);
        const auto x = first_clicks(rig, t.workers, 1500);
        ASSERT_TRUE(all_home(x) && rig.as<CommanderBot>().stats().midfield_looks == 0);
    } TEST_END();
}
