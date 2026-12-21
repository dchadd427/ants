// Tests of the rules numbers 22 (original's game) and 23 (187): clearing baked Layer-1 solid bits under erased
// absent-team anthill footprints (ants_replay/replay.hpp, docs/ORIGINAL_PROGRAM.md, docs/reverse_engineering/map_loader_fidelity.md):
//   RP21.1  the numbers: what a build plays, which numbers have the rule, what a head may say, what a match is recorded under, what a refusal says, how begin_match sets the engine up
//   RP21.2  recordings under 20 (mode 0) and 21 (mode 187) play to every hash with Blue's erased 4x4 hill cells solid (Worker never enters)
//   RP21.3  the same match recorded under 22 (mode 0) and 23 (mode 187) differs from tick 0: Worker walks straight into Blue's absent 4x4 hill at (21,20) while row 0 stays solid; cross-rule playback fails
//   RP21.4  engine copy in mid-match keeps clear_absent_hill_solid() and plays to identical hashes under both legacy and current rules
#include "ants_replay/player.hpp"
#include "ants_replay/recorder.hpp"
#include "ants_replay/replay.hpp"
#include "ants_sim/sim_engine.hpp"
#include "clear_absent_hill_solid_scenario.hpp"

#include <cstdint>
#include <functional>
#include <iomanip>
#include <iostream>
#include <string>
#include <vector>
#include "../common/test_assert.hpp"

using namespace ants;
using namespace ants::replay;

static int g_test_count = 0;
static int g_test_failures = 0;
static int g_assert_count = 0;

inline void run_test_case(const std::string& name, const std::function<void()>& fn) {
    ++g_test_count;
    std::cout << "  RUNNING: " << std::left << std::setw(110) << name << " ... " << std::flush;
    const int prev = g_test_failures;
    try {
        fn();
    } catch (const std::exception& e) {
        std::cout << "FAILED! Exception: " << e.what() << "\n";
        ++g_test_failures;
        return;
    }
    if (g_test_failures == prev) std::cout << "PASS\n";
}

namespace {

namespace scenario = ants::clear_absent_hill_solid_scenario;
constexpr uint8_t k187 = static_cast<uint8_t>(sim::GameMode::Kills187);

struct Made {
    std::vector<uint8_t> file;
    Replay replay;
    uint32_t turns{0};
    uint64_t hash{0};
    bool over{false};
    bool blue_center_solid{false};
    bool black_row0_solid{false};
    bool black_row1_solid{false};
    sim::TileCoord worker_pos{-1, -1};
    std::string error;
};

Header scenario_head(uint8_t mode, uint16_t rules) {
    Header head;
    head.game_version = "v0.0.0";
    head.build_id = "test";
    head.venue = "local game";
    head.map_name = "SYNTH.LVL";
    head.seed = scenario::kSeed;
    head.roster = scenario::kRoster;
    head.set_mode(mode);
    head.sim_rules = rules;
    return head;
}

Made make(uint8_t mode, uint16_t rules, const assets::LevelData& level) {
    Made m;
    Replay shell;
    shell.head = scenario_head(mode, rules);
    sim::SimulationEngine engine;
    begin_match(engine, shell, level, false);
    m.blue_center_solid = engine.grid().is_solid_object(scenario::kBlueCenter);
    m.black_row0_solid = engine.grid().is_solid_object(scenario::kBlackRow0);
    m.black_row1_solid = engine.grid().is_solid_object(scenario::kBlackRow1);
    Recorder rec(shell.head);
    uint32_t turn = 0;
    for (; turn < 4000 && !engine.is_match_over(); ++turn) {
        for (const sim::Command& c : scenario::orders(engine, turn)) {
            engine.apply_command(c);
            rec.on_command(c);
        }
        engine.tick();
        engine.clear_news_events();
        engine.clear_audio_events();
        rec.on_tick(engine);
    }
    m.turns = turn;
    m.hash = engine.state_hash().total;
    m.over = engine.is_match_over();
    for (const sim::AntSnapshot& a : engine.get_world_state().ants) {
        if (a.hp != 0 && a.player_id == 0 && a.tile_y == 20) {
            m.worker_pos = sim::TileCoord{a.tile_x, a.tile_y};
            break;
        }
    }
    m.file = rec.finish(engine, m.error);
    if (!m.file.empty()) {
        std::string why;
        if (!decode(m.file.data(), m.file.size(), m.replay, why)) m.error = why;
        if (m.error.empty() && m.replay.head.sim_rules != rules) {
            m.replay.head.sim_rules = rules;
            m.file = encode(m.replay, why);
            if (m.file.empty()) m.error = why;
        }
    }
    return m;
}

Replay with_rules(Replay r, uint16_t rules) {
    r.head.sim_rules = rules;
    return r;
}

}  // namespace

int main() {
    std::cout << "=== Rules numbers 22 (original's game) and 23 (187): clear absent-team anthill Layer-1 solid bits ===\n";
    const assets::LevelData level = scenario::level();

    TEST_CASE("RP21.1 This build plays 5, 8, 9, 13, 14, 16, 18, 20 and 22 for the original's game and 6, 7, 10, 11, 12, 15, 17, 19, 21 and 23 for 187; only 22+ clear absent-hill Layer-1 solid bits; a refusal names all nineteen") {
        ASSERT_TRUE(kSimRules == 28 && kSimRulesBeforeAttackIgnoresMateClaims == 25 && kSimRulesBeforeFowRaidHidesFire == 24 && kSimRulesBeforeCantGoHolding == 22 && kSimRulesBeforeClearAbsentHillSolid == 20 && kSimRulesClearAbsentHillSolidFirst == 22 && kSimRulesBeforeOrphanBlock4All == 18 && kSimRulesOrphanBlock4AllFirst == 20 && kSimRulesBeforeFileBombsNeutral == 16 && kSimRulesBeforeOrphanWater == 14 && kSimRulesBeforeCantGo == 13 && kSimRulesBeforeEmptyRecord == 9 && kSimRulesBeforeFireWall == 8 && kSimRulesBeforeLastSide == 5);
        ASSERT_TRUE(kSimRulesMode187 == 29 && kSimRulesMode187BeforeAttackIgnoresMateClaims == 23 && kSimRulesMode187BeforeClearAbsentHillSolid == 21 && kSimRulesMode187BeforeOrphanBlock4All == 19 && kSimRulesMode187BeforeFileBombsNeutral == 17 && kSimRulesMode187BeforeOrphanWater == 15 && kSimRulesMode187BeforeCantGo == 12 && kSimRulesMode187BeforeNoDrops == 11 && kSimRulesMode187BeforeEndFix == 10 && kSimRulesMode187BeforeFireWall == 7 && kSimRulesMode187Heal == 6 && kSimRulesNewest == 29);
        ASSERT_TRUE(sim_rules_for_mode(0) == 28 && sim_rules_for_mode(1) == 29 && sim_rules_for_mode(2) == 0 && sim_rules_for_mode(255) == 0);
        for (uint16_t rules = 0; rules < 31; ++rules) {
            ASSERT_EQ(plays_mode_rules(0, rules), rules == 5 || rules == 8 || rules == 9 || rules == 13 || rules == 14 || rules == 16 || rules == 18 || rules == 20 || rules == 22 || rules == 24 || rules == 25 || rules == 26 || rules == 28);
            ASSERT_EQ(plays_mode_rules(k187, rules), rules == 6 || rules == 7 || rules == 10 || rules == 11 || rules == 12 || rules == 15 || rules == 17 || rules == 19 || rules == 21 || rules == 23 || rules == 27 || rules == 29);
            ASSERT_FALSE(plays_mode_rules(2, rules));
            ASSERT_EQ(clear_absent_hill_solid_rules(rules), rules >= 22);
        }
        ASSERT_EQ(played_rules_text(), std::string("5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17, 18, 19, 20, 21, 22, 23, 24, 25, 26, 27, 28 and 29"));
        Header head;
        head.map_name = "TINY.LVL";
        head.roster = 0x0F;
        for (const uint8_t mode : {uint8_t{0}, k187}) {
            for (uint16_t rules = 1; rules < 31; ++rules) {
                Header h = head;
                h.mode = mode;
                h.sim_rules = rules;
                Replay r;
                r.head = h;
                std::string why;
                const std::vector<uint8_t> bytes = encode(r, why);
                const bool mode_has_it = mode == 0 ? (rules == 5 || rules == 8 || rules == 9 || rules == 13 || rules == 14 || rules == 16 || rules == 18 || rules == 20 || rules == 22 || rules == 24 || rules == 25 || rules == 26 || rules == 28) : (rules == 6 || rules == 7 || rules == 10 || rules == 11 || rules == 12 || rules == 15 || rules == 17 || rules == 19 || rules == 21 || rules == 23 || rules == 27 || rules == 29);
                const bool other_mode_has_it = mode == 0 ? (rules == 6 || rules == 7 || rules == 10 || rules == 11 || rules == 12 || rules == 15 || rules == 17 || rules == 19 || rules == 21 || rules == 23 || rules == 27 || rules == 29) : (rules == 5 || rules == 8 || rules == 9 || rules == 13 || rules == 14 || rules == 16 || rules == 18 || rules == 20 || rules == 22 || rules == 24 || rules == 25 || rules == 26 || rules == 28);
                ASSERT_EQ(plays_here(h), mode_has_it);
                ASSERT_EQ(!bytes.empty(), !other_mode_has_it && (mode == 0 || rules >= 6));
            }
        }
        // begin_match configures clear_absent_hill_solid from the head's rules number in both modes
        for (const uint16_t rules : {uint16_t{5}, uint16_t{8}, uint16_t{9}, uint16_t{13}, uint16_t{14}, uint16_t{16}, uint16_t{18}, uint16_t{20}, uint16_t{22}, uint16_t{24}, uint16_t{25}, uint16_t{26}, uint16_t{28}}) {
            sim::SimulationEngine engine;
            Replay r;
            r.head = scenario_head(0, rules);
            begin_match(engine, r, level, false);
            ASSERT_EQ(engine.clear_absent_hill_solid(), rules >= 22);
            ASSERT_EQ(engine.grid().is_solid_object(scenario::kBlueCenter), rules < 22);
            ASSERT_EQ(engine.grid().is_solid_object(scenario::kBlackRow1), rules < 22);
            ASSERT_TRUE(engine.grid().is_solid_object(scenario::kBlackRow0));
        }
        for (const uint16_t rules : {uint16_t{6}, uint16_t{7}, uint16_t{10}, uint16_t{11}, uint16_t{12}, uint16_t{15}, uint16_t{17}, uint16_t{19}, uint16_t{21}, uint16_t{23}, uint16_t{27}, uint16_t{29}}) {
            sim::SimulationEngine engine;
            Replay r;
            r.head = scenario_head(k187, rules);
            begin_match(engine, r, level, false);
            ASSERT_EQ(engine.clear_absent_hill_solid(), rules >= 22);
            ASSERT_EQ(engine.grid().is_solid_object(scenario::kBlueCenter), rules < 22);
            ASSERT_EQ(engine.grid().is_solid_object(scenario::kBlackRow1), rules < 22);
            ASSERT_TRUE(engine.grid().is_solid_object(scenario::kBlackRow0));
        }
        Header foreign = head;
        foreign.sim_rules = 30;
        ASSERT_FALSE(plays_here(foreign));
        ASSERT_TRUE(rules_refusal(foreign).find("simulation rules 30; this build plays simulation rules 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17, 18, 19, 20, 21, 22, 23, 24, 25, 26, 27, 28 and 29") != std::string::npos);
    } TEST_END();

    TEST_CASE("RP21.2 Recordings under 20 (original's game) and 21 (187) preserve Layer-1 solid bits under erased absent-team hills: Worker is blocked from (21,20) and replay playback matches every hash") {
        const Made old0 = make(0, kSimRulesBeforeClearAbsentHillSolid, level);
        ASSERT_TRUE(old0.error.empty() && !old0.file.empty() && old0.over);
        ASSERT_TRUE(old0.blue_center_solid && old0.black_row0_solid && old0.black_row1_solid);
        ASSERT_TRUE(old0.worker_pos != scenario::kBlueCenter);
        const Outcome p0 = play(old0.replay, level);
        ASSERT_TRUE(p0.ran && p0.ok && p0.complete && p0.hash == old0.hash && p0.hashes_checked >= 2u);

        const Made old187 = make(k187, kSimRulesMode187BeforeClearAbsentHillSolid, level);
        ASSERT_TRUE(old187.error.empty() && !old187.file.empty() && old187.over);
        ASSERT_TRUE(old187.blue_center_solid && old187.black_row0_solid && old187.black_row1_solid);
        ASSERT_TRUE(old187.worker_pos != scenario::kBlueCenter);
        const Outcome p187 = play(old187.replay, level);
        ASSERT_TRUE(p187.ran && p187.ok && p187.complete && p187.hash == old187.hash && p187.hashes_checked >= 2u);
    } TEST_END();

    TEST_CASE("RP21.3 The same match under 22 (original's game) and 23 (187) clears absent-hill Layer-1 solid bits: Worker walks into Blue's absent mound (21,20), row 0 stays solid, and cross-rule playback fails") {
        const Made old0 = make(0, kSimRulesBeforeClearAbsentHillSolid, level);
        const Made now0 = make(0, kSimRules, level);
        ASSERT_TRUE(now0.error.empty() && !now0.file.empty() && now0.over);
        ASSERT_FALSE(now0.blue_center_solid);
        ASSERT_FALSE(now0.black_row1_solid);
        ASSERT_TRUE(now0.black_row0_solid);
        ASSERT_EQ(now0.worker_pos.x, scenario::kBlueCenter.x);
        ASSERT_EQ(now0.worker_pos.y, scenario::kBlueCenter.y);
        ASSERT_TRUE(now0.hash != old0.hash);
        const Outcome p0 = play(now0.replay, level);
        ASSERT_TRUE(p0.ran && p0.ok && p0.complete && p0.hash == now0.hash && p0.hashes_checked >= 2u);

        const Made old187 = make(k187, kSimRulesMode187BeforeClearAbsentHillSolid, level);
        const Made now187 = make(k187, kSimRulesMode187, level);
        ASSERT_TRUE(now187.error.empty() && !now187.file.empty() && now187.over);
        ASSERT_FALSE(now187.blue_center_solid);
        ASSERT_FALSE(now187.black_row1_solid);
        ASSERT_TRUE(now187.black_row0_solid);
        ASSERT_EQ(now187.worker_pos.x, scenario::kBlueCenter.x);
        ASSERT_EQ(now187.worker_pos.y, scenario::kBlueCenter.y);
        ASSERT_TRUE(now187.hash != old187.hash);
        const Outcome p187 = play(now187.replay, level);
        ASSERT_TRUE(p187.ran && p187.ok && p187.complete && p187.hash == now187.hash && p187.hashes_checked >= 2u);

        // Cross-rule playback fails at the first checked hash
        const Outcome old0_as_now = play(with_rules(old0.replay, kSimRules), level);
        ASSERT_TRUE(!old0_as_now.ok && old0_as_now.first_bad_turn > 0u && old0_as_now.first_bad_turn <= 100u);
        const Outcome now0_as_old = play(with_rules(now0.replay, kSimRulesBeforeClearAbsentHillSolid), level);
        ASSERT_TRUE(!now0_as_old.ok && now0_as_old.first_bad_turn > 0u && now0_as_old.first_bad_turn <= 100u);
        const Outcome old187_as_now = play(with_rules(old187.replay, kSimRulesMode187), level);
        ASSERT_TRUE(!old187_as_now.ok && old187_as_now.first_bad_turn > 0u && old187_as_now.first_bad_turn <= 100u);
        const Outcome now187_as_old = play(with_rules(now187.replay, kSimRulesMode187BeforeClearAbsentHillSolid), level);
        ASSERT_TRUE(!now187_as_old.ok && now187_as_old.first_bad_turn > 0u && now187_as_old.first_bad_turn <= 100u);

        // Unknown / wrong-mode rules numbers are not played
        ASSERT_FALSE(play(with_rules(now0.replay, 30), level).ran);
        ASSERT_FALSE(play(with_rules(now0.replay, 23), level).ran);
        ASSERT_FALSE(play(with_rules(now187.replay, 22), level).ran);
    } TEST_END();

    TEST_CASE("RP21.4 Copying a running engine keeps clear_absent_hill_solid() and plays to identical hashes under both legacy and current rules") {
        for (const bool clear_solid : {true, false}) {
            sim::SimulationEngine engine;
            engine.set_clear_absent_hill_solid(clear_solid);
            engine.init(level, scenario::kSeed, scenario::kRoster);
            uint32_t turn = 0;
            for (; turn < 60; ++turn) {
                for (const sim::Command& c : scenario::orders(engine, turn)) engine.apply_command(c);
                engine.tick();
                engine.clear_news_events();
                engine.clear_audio_events();
            }
            sim::SimulationEngine copy(engine);
            ASSERT_EQ(copy.clear_absent_hill_solid(), clear_solid);
            ASSERT_EQ(copy.state_hash().total, engine.state_hash().total);
            for (; turn < 400 && !engine.is_match_over(); ++turn) {
                for (const sim::Command& c : scenario::orders(engine, turn)) {
                    engine.apply_command(c);
                    copy.apply_command(c);
                }
                engine.tick();
                copy.tick();
                engine.clear_news_events();
                engine.clear_audio_events();
                copy.clear_news_events();
                copy.clear_audio_events();
            }
            ASSERT_EQ(copy.state_hash().total, engine.state_hash().total);
        }
    } TEST_END();

    std::cout << "\nSummary: " << g_test_count << " tests, " << g_assert_count << " assertions, " << g_test_failures << " failures.\n";
    return g_test_failures == 0 ? 0 : 1;
}
