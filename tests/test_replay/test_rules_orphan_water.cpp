// Tests of the rules numbers 16 (original's game) and 17 (187): orphaned Block-4 water override (ants_replay/replay.hpp, docs/REPLAYS.md "Which files play: sim_rules",
// docs/ORIGINAL_PROGRAM.md, docs/GAME_REVERSE_ENGINEERING.md 4.5 / 5.37): from 16 (187: 17) an orphaned Block-4 record on water (no Block-1 plant, empty layer 2) does not
// set static_solid; rules numbers 5 to 15 preserve 1998 Ants.exe FUN_01006f0e unconditional Block-4 solidity for bit-identical legacy replay playback.
//   RP19.1  the numbers: what a build plays, which numbers have the rule, what a head may say, what a match is recorded under, what a refusal says, how begin_match sets the engine up
//   RP19.2  recordings under 14 (mode 0) and 15 (mode 187) play to every hash with the orphan water tile solid (no bridge built, Swimmer never enters)
//   RP19.3  the same match recorded under 16 (mode 0) and 17 (mode 187) differs from tick 0: Swimmer builds the bridge and enters (20,20), while planted water (22,20) stays solid; cross-rule playback fails
//   RP19.4  engine copy in mid-match keeps ignore_orphan_water_block4() and plays to identical hashes under both legacy and current rules
#include "ants_replay/player.hpp"
#include "ants_replay/recorder.hpp"
#include "ants_replay/replay.hpp"
#include "ants_sim/sim_engine.hpp"
#include "orphan_water_scenario.hpp"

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

namespace scenario = ants::orphan_water_scenario;
constexpr uint8_t k187 = static_cast<uint8_t>(sim::GameMode::Kills187);

struct Made {
    std::vector<uint8_t> file;
    Replay replay;
    uint32_t turns{0};
    uint64_t hash{0};
    bool over{false};
    bool bridge_built{false};
    bool orphan_solid{false};
    bool planted_solid{false};
    sim::TileCoord swimmer_pos{-1, -1};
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
    m.orphan_solid = engine.grid().is_solid_object(scenario::kOrphanWater);
    m.planted_solid = engine.grid().is_solid_object(scenario::kPlantedWater);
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
    m.bridge_built = engine.grid().get_cell(scenario::kOrphanWater).has_completed_bridge();
    for (const sim::AntSnapshot& a : engine.get_world_state().ants) {
        if (a.hp != 0 && a.player_id == 0 && a.type == sim::AntType::Swimmer) m.swimmer_pos = sim::TileCoord{a.tile_x, a.tile_y};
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
    std::cout << "=== Rules numbers 16 (original's game) and 17 (187): orphaned Block-4 water override ===\n";
    const assets::LevelData level = scenario::level();

    TEST_CASE("RP19.1 This build plays 5, 8, 9, 13, 14, 16, 18 and 20 for the original's game and 6, 7, 10, 11, 12, 15, 17, 19 and 21 for 187; only 16+ ignore orphaned Block-4 water records; a refusal names all seventeen") {
        ASSERT_TRUE(kSimRules == 28 && kSimRulesBeforeAttackIgnoresMateClaims == 25 && kSimRulesBeforeFowRaidHidesFire == 24 && kSimRulesBeforeCantGoHolding == 22 && kSimRulesBeforeClearAbsentHillSolid == 20 && kSimRulesBeforeOrphanBlock4All == 18 && kSimRulesOrphanBlock4AllFirst == 20 && kSimRulesBeforeFileBombsNeutral == 16 && kSimRulesFileBombsNeutralFirst == 18 && kSimRulesBeforeOrphanWater == 14 && kSimRulesOrphanWaterFirst == 16 && kSimRulesBeforeCantGo == 13 && kSimRulesBeforeEmptyRecord == 9 && kSimRulesBeforeFireWall == 8 && kSimRulesBeforeLastSide == 5);
        ASSERT_TRUE(kSimRulesMode187 == 29 && kSimRulesMode187BeforeAttackIgnoresMateClaims == 23 && kSimRulesMode187BeforeClearAbsentHillSolid == 21 && kSimRulesMode187BeforeOrphanBlock4All == 19 && kSimRulesMode187BeforeFileBombsNeutral == 17 && kSimRulesMode187BeforeOrphanWater == 15 && kSimRulesMode187BeforeCantGo == 12 && kSimRulesMode187BeforeNoDrops == 11 && kSimRulesMode187BeforeEndFix == 10 && kSimRulesMode187BeforeFireWall == 7 && kSimRulesMode187Heal == 6 && kSimRulesNewest == 29);
        ASSERT_TRUE(sim_rules_for_mode(0) == 28 && sim_rules_for_mode(1) == 29 && sim_rules_for_mode(2) == 0 && sim_rules_for_mode(255) == 0);
        for (uint16_t rules = 0; rules < 31; ++rules) {
            ASSERT_EQ(plays_mode_rules(0, rules), rules == 5 || rules == 8 || rules == 9 || rules == 13 || rules == 14 || rules == 16 || rules == 18 || rules == 20 || rules == 22 || rules == 24 || rules == 25 || rules == 26 || rules == 28);
            ASSERT_EQ(plays_mode_rules(k187, rules), rules == 6 || rules == 7 || rules == 10 || rules == 11 || rules == 12 || rules == 15 || rules == 17 || rules == 19 || rules == 21 || rules == 23 || rules == 27 || rules == 29);
            ASSERT_FALSE(plays_mode_rules(2, rules));
            ASSERT_EQ(ignore_orphan_water_block4_rules(rules), rules >= 16);
            ASSERT_EQ(file_bombs_neutral_rules(rules), rules >= 18);
            ASSERT_EQ(ignore_orphan_block4_all_rules(rules), rules >= 20);
        }
        ASSERT_EQ(played_rules_text(), std::string("5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17, 18, 19, 20, 21, 22, 23, 24, 25, 26, 27, 28 and 29"));
        Header head;
        head.map_name = "TINY.LVL";
        head.roster = 0x0F;
        ASSERT_EQ(head.sim_rules, 28);
        for (uint16_t rules = 0; rules < 31; ++rules) {
            for (const uint8_t mode : {uint8_t{0}, k187}) {
                Header h = head;
                h.set_mode(mode);
                h.sim_rules = rules;
                Replay r;
                r.head = h;
                std::string error;
                const std::vector<uint8_t> bytes = encode(r, error);
                const bool mode_has_it = mode == 0 ? (rules == 5 || rules == 8 || rules == 9 || rules == 13 || rules == 14 || rules == 16 || rules == 18 || rules == 20 || rules == 22 || rules == 24 || rules == 25 || rules == 26 || rules == 28) : (rules == 6 || rules == 7 || rules == 10 || rules == 11 || rules == 12 || rules == 15 || rules == 17 || rules == 19 || rules == 21 || rules == 23 || rules == 27 || rules == 29);
                const bool other_mode_has_it = mode == 0 ? (rules == 6 || rules == 7 || rules == 10 || rules == 11 || rules == 12 || rules == 15 || rules == 17 || rules == 19 || rules == 21 || rules == 23 || rules == 27 || rules == 29) : (rules == 5 || rules == 8 || rules == 9 || rules == 13 || rules == 14 || rules == 16 || rules == 18 || rules == 20 || rules == 22 || rules == 24 || rules == 25 || rules == 26 || rules == 28);
                ASSERT_EQ(plays_here(h), mode_has_it);
                ASSERT_EQ(!bytes.empty(), !other_mode_has_it && (mode == 0 || rules >= 6));
            }
        }
        // begin_match configures ignore_orphan_water_block4, file_bombs_neutral, and ignore_orphan_block4_all from the head's rules number in both modes
        for (const uint16_t rules : {uint16_t{5}, uint16_t{8}, uint16_t{9}, uint16_t{13}, uint16_t{14}, uint16_t{16}, uint16_t{18}, uint16_t{20}, uint16_t{22}, uint16_t{24}, uint16_t{25}, uint16_t{26}, uint16_t{28}}) {
            sim::SimulationEngine engine;
            Replay r;
            r.head = scenario_head(0, rules);
            begin_match(engine, r, level, false);
            ASSERT_EQ(engine.ignore_orphan_water_block4(), rules >= 16);
            ASSERT_EQ(engine.file_bombs_neutral(), rules >= 18);
            ASSERT_EQ(engine.ignore_orphan_block4_all(), rules >= 20);
            ASSERT_EQ(engine.grid().is_solid_object(scenario::kOrphanWater), rules < 16);
            ASSERT_TRUE(engine.grid().is_solid_object(scenario::kPlantedWater));
        }
        for (const uint16_t rules : {uint16_t{6}, uint16_t{7}, uint16_t{10}, uint16_t{11}, uint16_t{12}, uint16_t{15}, uint16_t{17}, uint16_t{19}, uint16_t{21}, uint16_t{23}, uint16_t{27}, uint16_t{29}}) {
            sim::SimulationEngine engine;
            Replay r;
            r.head = scenario_head(k187, rules);
            begin_match(engine, r, level, false);
            ASSERT_EQ(engine.ignore_orphan_water_block4(), rules >= 16);
            ASSERT_EQ(engine.file_bombs_neutral(), rules >= 18);
            ASSERT_EQ(engine.ignore_orphan_block4_all(), rules >= 20);
            ASSERT_EQ(engine.grid().is_solid_object(scenario::kOrphanWater), rules < 16);
            ASSERT_TRUE(engine.grid().is_solid_object(scenario::kPlantedWater));
        }
        Header foreign = head;
        foreign.sim_rules = 30;
        ASSERT_FALSE(plays_here(foreign));
        ASSERT_TRUE(rules_refusal(foreign).find("simulation rules 30; this build plays simulation rules 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17, 18, 19, 20, 21, 22, 23, 24, 25, 26, 27, 28 and 29") != std::string::npos);
    } TEST_END();

    TEST_CASE("RP19.2 Recordings under 14 (original's game) and 15 (187) keep the orphaned water Block-4 tile solid: no bridge is built, the Swimmer cannot enter, and replay playback matches every hash") {
        const Made old0 = make(0, kSimRulesBeforeOrphanWater, level);
        const Made old187 = make(k187, kSimRulesMode187BeforeOrphanWater, level);
        ASSERT_TRUE(old0.error.empty() && !old0.file.empty() && old0.replay.complete && old0.replay.head.sim_rules == 14);
        ASSERT_TRUE(old187.error.empty() && !old187.file.empty() && old187.replay.complete && old187.replay.head.sim_rules == 15);
        ASSERT_TRUE(old0.orphan_solid && old0.planted_solid && !old0.bridge_built && old0.swimmer_pos != scenario::kOrphanWater);
        ASSERT_TRUE(old187.orphan_solid && old187.planted_solid && !old187.bridge_built && old187.swimmer_pos != scenario::kOrphanWater);
        const Outcome o0 = play(old0.replay, level);
        ASSERT_TRUE(o0.ran && o0.ok && o0.complete && o0.hash == old0.hash && o0.first_bad_turn == 0u);
        const Outcome o187 = play(old187.replay, level);
        ASSERT_TRUE(o187.ran && o187.ok && o187.complete && o187.hash == old187.hash && o187.first_bad_turn == 0u);
        std::string error;
        ASSERT_EQ(encode(old0.replay, error), old0.file);
        ASSERT_EQ(encode(old187.replay, error), old187.file);
    } TEST_END();

    TEST_CASE("RP19.3 The same match under 16 (original's game) and 17 (187) builds the bridge and steps onto (20,20), while (22,20) stays solid; hashes differ from the first checkpoint and cross-rule playback fails") {
        const Made old0 = make(0, kSimRulesBeforeOrphanWater, level);
        const Made now0 = make(0, kSimRules, level);
        const Made old187 = make(k187, kSimRulesMode187BeforeOrphanWater, level);
        const Made now187 = make(k187, kSimRulesMode187, level);

        ASSERT_TRUE(now0.error.empty() && !now0.file.empty() && now0.replay.complete && now0.replay.head.sim_rules == kSimRules);
        ASSERT_TRUE(now187.error.empty() && !now187.file.empty() && now187.replay.complete && now187.replay.head.sim_rules == kSimRulesMode187);
        ASSERT_TRUE(!now0.orphan_solid && now0.planted_solid && now0.bridge_built && now0.swimmer_pos == scenario::kOrphanWater);
        ASSERT_TRUE(!now187.orphan_solid && now187.planted_solid && now187.bridge_built && now187.swimmer_pos == scenario::kOrphanWater);
        ASSERT_TRUE(now0.hash != old0.hash && now0.replay.hashes[0] != old0.replay.hashes[0]);
        ASSERT_TRUE(now187.hash != old187.hash && now187.replay.hashes[0] != old187.replay.hashes[0]);

        const Outcome o0 = play(now0.replay, level);
        ASSERT_TRUE(o0.ran && o0.ok && o0.complete && o0.hash == now0.hash && o0.first_bad_turn == 0u);
        const Outcome o187 = play(now187.replay, level);
        ASSERT_TRUE(o187.ran && o187.ok && o187.complete && o187.hash == now187.hash && o187.first_bad_turn == 0u);

        // Playing 14 under 16 (or 16 under 14, 15 under 17, 17 under 15) diverges at the very first hash checkpoint
        const Outcome old0_as_now = play(with_rules(old0.replay, 16), level);
        ASSERT_TRUE(!old0_as_now.ok && old0_as_now.first_bad_turn > 0u && old0_as_now.first_bad_turn <= 100u);
        const Outcome now0_as_old = play(with_rules(now0.replay, 14), level);
        ASSERT_TRUE(!now0_as_old.ok && now0_as_old.first_bad_turn > 0u && now0_as_old.first_bad_turn <= 100u);
        const Outcome old187_as_now = play(with_rules(old187.replay, 17), level);
        ASSERT_TRUE(!old187_as_now.ok && old187_as_now.first_bad_turn > 0u && old187_as_now.first_bad_turn <= 100u);
        const Outcome now187_as_old = play(with_rules(now187.replay, 15), level);
        ASSERT_TRUE(!now187_as_old.ok && now187_as_old.first_bad_turn > 0u && now187_as_old.first_bad_turn <= 100u);

        // Unknown / wrong-mode rules numbers are not played
        ASSERT_FALSE(play(with_rules(now0.replay, 30), level).ran);
        ASSERT_FALSE(play(with_rules(now0.replay, 17), level).ran);
        ASSERT_FALSE(play(with_rules(now187.replay, 16), level).ran);
    } TEST_END();

    TEST_CASE("RP19.4 A copy of the engine in the middle of the match keeps ignore_orphan_water_block4() and plays to identical hashes under both rules 16 and 14") {
        for (const bool ignore_orphan : {true, false}) {
            sim::SimulationEngine engine;
            engine.set_ignore_orphan_water_block4(ignore_orphan);
            engine.set_ignore_orphan_block4_all(false);
            engine.init(level, scenario::kSeed, scenario::kRoster);
            uint32_t turn = 0;
            for (; turn < 100; ++turn) {
                for (const sim::Command& c : scenario::orders(engine, turn)) engine.apply_command(c);
                engine.tick();
                engine.clear_news_events();
                engine.clear_audio_events();
            }
            sim::SimulationEngine copy(engine);
            ASSERT_EQ(copy.ignore_orphan_water_block4(), ignore_orphan);
            ASSERT_EQ(copy.grid().is_solid_object(scenario::kOrphanWater), !ignore_orphan);
            for (; turn < 400; ++turn) {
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
                ASSERT_TRUE(engine.state_hash() == copy.state_hash());
            }
        }
    } TEST_END();

    std::cout << "\n=======================================================\n"
              << " TEST SUMMARY: Total test cases: " << g_test_count << ", Total assertions: " << g_assert_count << ", Failed: " << g_test_failures << "\n"
              << "=======================================================\n";
    return g_test_failures == 0 ? 0 : 1;
}
