// AI62: Batch 3 bot fairness & hazard awareness tests:
//   #99  Virtual camera / viewport attention point (cam_x, cam_y) per bot seat in BotController
//   #100 Post-kill & idle hazard-edge repositioning + trapped-bomb strategic self-sacrifice for non-Swimmer ants in 187 (BrawlTask) and Highest Score (HazardSafetyTask)

#include <algorithm>
#include <cstdlib>
#include <set>
#include <vector>

#include "ai_test.hpp"
#include "ants_ai/arena.hpp"
#include "ants_ai/hazard_safety.hpp"
#include "ants_ai/standard_bot.hpp"
#include "b41_helpers.hpp"

using namespace ai_test;
using namespace ants;
using namespace ants::ai;
using namespace b41;

namespace {

BotSpec spec_of(uint8_t seat, Level level, const char* kind = "script") {
    BotSpec s;
    s.seat = seat;
    s.kind = kind;
    s.level = level;
    return s;
}

void run_ctl_ticks(sim::SimulationEngine& sim, BotController& c, uint32_t n) {
    for (uint32_t i = 0; i < n; ++i) {
        sim.tick();
        c.on_tick(sim);
        sim.clear_news_events();
        sim.clear_audio_events();
    }
}

LevelPlan hazard_plan(Level level, bool hazard_on) {
    LevelPlan p = peace_plan(level);
    p.idle_jobs = false;
    p.contact_strike = false;
    p.thief_answer = false;
    p.bridge_headon = false;
    p.hazard_reposition = hazard_on;
    return p;
}

}  // namespace

void run_fairness_hazard_tests() {
    TEST_CASE("AI63.1 Virtual Camera Profiles And Initial Focus: Difficulty-Scaled Pan Cooldowns (Hard < Medium < Easy) And Camera Starts Centered On The Seat's Anthill") {
        const Profile hard = profile_for(Level::Hard);
        const Profile med = profile_for(Level::Medium);
        const Profile easy = profile_for(Level::Easy);
        ASSERT_EQ(hard.camera_radius, 22);
        ASSERT_EQ(med.camera_radius, 22);
        ASSERT_EQ(easy.camera_radius, 22);
        ASSERT_TRUE(hard.camera_pan_cooldown > 0u);
        ASSERT_TRUE(hard.camera_pan_cooldown < med.camera_pan_cooldown);
        ASSERT_TRUE(med.camera_pan_cooldown < easy.camera_pan_cooldown);

        sim::SimulationEngine sim;
        build_world(sim, 61);
        RecordingSink sink(sim);
        BotController ctl(sim, 61);
        std::string err;
        ASSERT_TRUE(ctl.add(spec_of(0, Level::Hard, "idle"), sink, err));
        ASSERT_TRUE(ctl.add(spec_of(3, Level::Medium, "idle"), sink, err));
        const HillInfo& h0 = ctl.map().hill(0);
        const HillInfo& h3 = ctl.map().hill(3);
        ASSERT_EQ(ctl.camera(0).x, h0.origin.x + 2);
        ASSERT_EQ(ctl.camera(0).y, h0.origin.y + 2);
        ASSERT_EQ(ctl.camera(3).x, h3.origin.x + 2);
        ASSERT_EQ(ctl.camera(3).y, h3.origin.y + 2);
        ASSERT_EQ(ctl.camera(1).x, -1);
        ASSERT_EQ(ctl.camera(1).y, -1);
    } TEST_END();

    TEST_CASE("AI63.2 Same-Viewport Micro Has Zero Pan Delay: Multiple Nearby Ants Release At Normal Difficulty Reaction Speed With Zero Camera Jumps") {
        sim::SimulationEngine sim;
        empty_field(sim, 62);
        const uint32_t a1 = sim.spawn_unit(0, sim::AntType::Worker, tc(8, 8));
        const uint32_t a2 = sim.spawn_unit(0, sim::AntType::Worker, tc(14, 12));
        const uint32_t a3 = sim.spawn_unit(0, sim::AntType::Worker, tc(10, 15));
        RecordingSink sink(sim);
        BotController ctl(sim, 62);
        ctl.set_start_hold(0);
        const TileCoord initial_cam = tc(ctl.map().hill(0).origin.x + 2, ctl.map().hill(0).origin.y + 2);
        bool sent = false;
        auto bot = std::make_unique<ScriptBot>([&](const BotView&, Orders& o) {
            if (sent) return;
            sent = true;
            o.move({a1}, tc(10, 10), Priority::Urgent);
            o.move({a2}, tc(12, 12), Priority::Urgent);
            o.move({a3}, tc(14, 14), Priority::Urgent);
        });
        ScriptBot* raw = bot.get();
        std::string err;
        ASSERT_TRUE(ctl.add(spec_of(0, Level::Hard), std::move(bot), sink, err));
        run_ctl_ticks(sim, ctl, 40);
        ASSERT_EQ(sink.log.size(), 3u);
        ASSERT_EQ(ctl.stats(0).camera_jumps, 0u);
        ASSERT_EQ(ctl.camera(0).x, initial_cam.x);
        ASSERT_EQ(ctl.camera(0).y, initial_cam.y);
        // All three orders inside the viewport leave on the exact same reaction tick
        ASSERT_EQ(sink.log[0].first, sink.log[1].first);
        ASSERT_EQ(sink.log[1].first, sink.log[2].first);
        const Profile hard = profile_for(Level::Hard);
        const uint32_t spread = hard.reaction_delay * hard.jitter_percent / 100u;
        const uint64_t delay = sink.log[0].first - raw->thought[0];
        ASSERT_TRUE(delay >= hard.reaction_delay - spread && delay <= hard.reaction_delay + spread);
    } TEST_END();

    TEST_CASE("AI63.3 Cross-Map 3-Front Micro Incurs Difficulty-Scaled Camera Pan Cooldown Between Distant Fronts And Moves (cam_x, cam_y)") {
        std::vector<uint64_t> gaps_by_level;
        for (const Level level : {Level::Hard, Level::Medium, Level::Easy}) {
            const Profile p = profile_for(level);
            sim::SimulationEngine sim;
            empty_field(sim, 63);
            const uint32_t front_a = sim.spawn_unit(0, sim::AntType::Worker, tc(8, 8));     // in initial viewport (hill at 4,4 -> cam 6,6)
            const uint32_t front_b = sim.spawn_unit(0, sim::AntType::Worker, tc(50, 8));    // 44 tiles east
            const uint32_t front_c = sim.spawn_unit(0, sim::AntType::Worker, tc(50, 50));   // 42 tiles south of B
            RecordingSink sink(sim);
            BotController ctl(sim, 63);
            ctl.set_start_hold(0);
            bool sent = false;
            auto bot = std::make_unique<ScriptBot>([&](const BotView&, Orders& o) {
                if (sent) return;
                sent = true;
                // Propose B first, then A, then C — all Urgent: A is in-view so A releases first, then camera pans to B, then pans to C.
                o.move({front_b}, tc(48, 10), Priority::Urgent);
                o.move({front_a}, tc(10, 10), Priority::Urgent);
                o.move({front_c}, tc(48, 48), Priority::Urgent);
            });
            std::string err;
            ASSERT_TRUE(ctl.add(spec_of(0, level), std::move(bot), sink, err));
            run_ctl_ticks(sim, ctl, 260);
            ASSERT_EQ(sink.log.size(), 3u);
            ASSERT_EQ(sink.log[0].second.ants[0], front_a);
            ASSERT_EQ(sink.log[1].second.ants[0], front_b);
            ASSERT_EQ(sink.log[2].second.ants[0], front_c);
            const uint64_t gap_ab = sink.log[1].first - sink.log[0].first;
            const uint64_t gap_bc = sink.log[2].first - sink.log[1].first;
            ASSERT_TRUE(gap_ab >= p.camera_pan_cooldown);
            ASSERT_TRUE(gap_bc >= p.camera_pan_cooldown);
            ASSERT_EQ(ctl.stats(0).camera_jumps, 2u);
            ASSERT_EQ(ctl.camera(0).x, 50);
            ASSERT_EQ(ctl.camera(0).y, 50);
            gaps_by_level.push_back(gap_ab);
        }
        ASSERT_TRUE(gaps_by_level[0] < gaps_by_level[1]);
        ASSERT_TRUE(gaps_by_level[1] < gaps_by_level[2]);
    } TEST_END();

    TEST_CASE("AI63.4 No Inchworming: In-View Orders Do Not Shift (cam_x, cam_y), So Stepping Ants Every 16 Tiles Still Triggers A Camera Pan Beyond camera_radius") {
        sim::SimulationEngine sim;
        empty_field(sim, 64);
        const uint32_t a1 = sim.spawn_unit(0, sim::AntType::Worker, tc(10, 8));   // dist 4 from cam (6,6) -> in view
        const uint32_t a2 = sim.spawn_unit(0, sim::AntType::Worker, tc(26, 8));   // dist 20 from cam (6,6) -> in view
        const uint32_t a3 = sim.spawn_unit(0, sim::AntType::Worker, tc(42, 8));   // dist 36 from cam (6,6) -> out of view!
        RecordingSink sink(sim);
        BotController ctl(sim, 64);
        ctl.set_start_hold(0);
        bool sent = false;
        auto bot = std::make_unique<ScriptBot>([&](const BotView&, Orders& o) {
            if (sent) return;
            sent = true;
            o.move({a1}, tc(10, 12), Priority::Urgent);
            o.move({a2}, tc(26, 12), Priority::Urgent);
            o.move({a3}, tc(42, 12), Priority::Urgent);
        });
        std::string err;
        ASSERT_TRUE(ctl.add(spec_of(0, Level::Hard), std::move(bot), sink, err));
        run_ctl_ticks(sim, ctl, 80);
        ASSERT_EQ(sink.log.size(), 3u);
        ASSERT_EQ(sink.log[0].first, sink.log[1].first);
        ASSERT_TRUE(sink.log[2].first >= sink.log[1].first + profile_for(Level::Hard).camera_pan_cooldown);
        ASSERT_EQ(ctl.stats(0).camera_jumps, 1u);
        ASSERT_EQ(ctl.camera(0).x, 42);
        ASSERT_EQ(ctl.camera(0).y, 8);
    } TEST_END();

    TEST_CASE("AI63.5 Non-Spatial HUD Commands (Hatch, AllianceInvite) Never Trigger Camera Jumps Or Wait For A Pan") {
        sim::SimulationEngine sim;
        empty_field(sim, 65);
        const uint32_t far_ant = sim.spawn_unit(0, sim::AntType::Worker, tc(50, 50));
        RecordingSink sink(sim);
        BotController ctl(sim, 65);
        ctl.set_start_hold(0);
        bool sent = false;
        auto bot = std::make_unique<ScriptBot>([&](const BotView&, Orders& o) {
            if (sent) return;
            sent = true;
            o.move({far_ant}, tc(48, 48), Priority::Urgent);
            o.hatch();
            o.invite(1);
        });
        std::string err;
        ASSERT_TRUE(ctl.add(spec_of(0, Level::Hard), std::move(bot), sink, err));
        run_ctl_ticks(sim, ctl, 60);
        ASSERT_EQ(sink.log.size(), 3u);
        ASSERT_EQ(ctl.stats(0).camera_jumps, 1u);
        // Hatch and AllianceInvite release BEFORE the far ant finishes panning!
        ASSERT_TRUE(sink.log[0].second.type == CommandType::Hatch || sink.log[0].second.type == CommandType::AllianceInvite);
        ASSERT_TRUE(sink.log[2].second.type == CommandType::GroupMove);
        ASSERT_TRUE(sink.log[2].first >= sink.log[0].first + profile_for(Level::Hard).camera_pan_cooldown - 1u);
    } TEST_END();

    TEST_CASE("AI63.6 Deterministic Lockstep Replay Parity With Virtual Camera And Hazard Awareness Enabled (Highest Score & 187)") {
        for (const sim::GameMode mode : {sim::GameMode::HighestScore, sim::GameMode::Kills187}) {
            ArenaSpec spec;
            spec.level = &level_of(mode == sim::GameMode::Kills187 ? "TINY" : "MEDIUM");
            spec.seed = 61;
            spec.game_mode = mode;
            spec.max_ticks = 3000;
            spec.record = true;
            for (uint8_t seat = 0; seat < 4; ++seat) {
                BotSpec b;
                b.seat = seat;
                b.level = seat % 2 == 0 ? Level::Hard : Level::Medium;
                spec.bots.push_back(b);
            }
            const ArenaResult run1 = play_match(spec);
            const ArenaResult run2 = play_match(spec);
            ASSERT_TRUE(run1.error.empty() && run2.error.empty());
            ASSERT_EQ(run1.hash, run2.hash);
            ASSERT_EQ(run1.log.size(), run2.log.size());
            const ReplayResult replay = replay_commands(spec, run1);
            ASSERT_TRUE(replay.ok);
            ASSERT_EQ(replay.hash, run1.hash);
        }
    } TEST_END();

    TEST_CASE("AI63.7 187 Mode Post-Kill Hazard-Edge Step-Back: After Knocking An Enemy Into Water, The Non-Swimmer Steps Back Inland Instead Of Camping On The Water's Edge") {
        struct Out {
            int32_t final_x{0};
            int32_t hazard_dist{0};
            uint32_t post_kill{0};
            bool foe_dead{false};
        };
        const auto play = [&](bool rule) {
            sim::SimulationEngine sim;
            sim.set_game_mode(sim::GameMode::Kills187);
            empty_field(sim, 67);
            // Lake along the left edge (x <= 15 is water), plus wall blocking march to distant hills so ant stays in local arena
            for (int y = 0; y < 60; ++y) {
                for (int x = 0; x <= 15; ++x) sim.set_terrain(x, y, sim::TERRAIN_WATER);
                sim.set_terrain(30, y, sim::TERRAIN_OBSTACLE);
            }
            const uint32_t mine = sim.spawn_unit(0, sim::AntType::Worker, tc(17, 20));
            const uint32_t foe = sim.spawn_unit(1, sim::AntType::Worker, tc(16, 20));
            LevelPlan plan = plan_for(Level::Hard);
            plan.hazard_reposition = rule;
            Rig rig(sim, 0, Level::Hard, std::make_unique<StandardBot>(plan), 4, 4);
            rig.run(220);
            Out out;
            out.foe_dead = !alive(sim, foe);
            const sim::AntSnapshot* a = snapshot_of(sim, mine);
            if (a != nullptr) {
                out.final_x = a->tile_x;
                out.hazard_dist = nearest_hazard_dist(sim.grid(), tc(a->tile_x, a->tile_y), sim::AntType::Worker, 4);
            }
            out.post_kill = rig.as<StandardBot>().brawl().post_kill_repositions();
            return out;
        };
        const Out off = play(false);
        ASSERT_TRUE(off.foe_dead);
        ASSERT_TRUE(off.hazard_dist <= 2);                                    // without the rule it camps right on the water's edge
        ASSERT_EQ(off.post_kill, 0u);

        const Out on = play(true);
        ASSERT_TRUE(on.foe_dead);
        ASSERT_TRUE(on.post_kill >= 1u);
        ASSERT_TRUE(on.hazard_dist >= 3);                                     // stepped back onto safe inland ground (3+ tiles clear of water)
        ASSERT_TRUE(on.final_x >= 18);
    } TEST_END();

    TEST_CASE("AI63.8 187 Mode Idle Hazard-Edge Repositioning: Water, Bombs, And Fire Trigger Step-Back For Non-Swimmers; Swimmers Are Exempt And Fire Ants Ignore Fire") {
        // (a) Water edge: Worker steps back, Swimmer stays
        for (const sim::AntType type : {sim::AntType::Worker, sim::AntType::Swimmer}) {
            sim::SimulationEngine sim;
            sim.set_game_mode(sim::GameMode::Kills187);
            empty_field(sim, 68);
            for (int y = 0; y < 60; ++y) {
                for (int x = 0; x <= 15; ++x) sim.set_terrain(x, y, sim::TERRAIN_WATER);
                sim.set_terrain(30, y, sim::TERRAIN_OBSTACLE);                // keep enemy hills unreachable so ant idles
            }
            // Spawn a far unreachable enemy so BrawlTask keeps ant in idle_left
            sim.spawn_unit(1, sim::AntType::Worker, tc(45, 20));
            const uint32_t ant = sim.spawn_unit(0, type, tc(16, 20));
            LevelPlan plan = plan_for(Level::Hard);
            plan.hazard_reposition = true;
            Rig rig(sim, 0, Level::Hard, std::make_unique<StandardBot>(plan), 4, 4);
            rig.run(160);
            const sim::AntSnapshot* a = snapshot_of(sim, ant);
            ASSERT_TRUE(a != nullptr);
            if (type == sim::AntType::Worker) {
                ASSERT_TRUE(nearest_hazard_dist(sim.grid(), tc(a->tile_x, a->tile_y), type, 4) >= 3);
                ASSERT_TRUE(rig.as<StandardBot>().brawl().repositions() >= 1u);
            } else {
                ASSERT_EQ(a->tile_x, 16);
                ASSERT_EQ(rig.as<StandardBot>().brawl().repositions(), 0u);
            }
        }
        // (b) Bomb/mine hazard: idle Worker steps 3+ tiles clear
        {
            sim::SimulationEngine sim;
            sim.set_game_mode(sim::GameMode::Kills187);
            empty_field(sim, 69);
            for (int y = 0; y < 60; ++y) sim.set_terrain(30, y, sim::TERRAIN_OBSTACLE);
            sim.spawn_unit(1, sim::AntType::Worker, tc(45, 20));
            sim.grid_mut().place_bomb(20, 20, 1);
            const uint32_t ant = sim.spawn_unit(0, sim::AntType::Worker, tc(21, 20));
            LevelPlan plan = plan_for(Level::Hard);
            plan.hazard_reposition = true;
            Rig rig(sim, 0, Level::Hard, std::make_unique<StandardBot>(plan), 4, 4);
            rig.run(160);
            const sim::AntSnapshot* a = snapshot_of(sim, ant);
            ASSERT_TRUE(a != nullptr);
            ASSERT_TRUE(nearest_hazard_dist(sim.grid(), tc(a->tile_x, a->tile_y), sim::AntType::Worker, 4) >= 3);
        }
        // (c) Fire wall hazard: Worker steps back, Fire Ant (immune to fire) stays put
        for (const sim::AntType type : {sim::AntType::Worker, sim::AntType::Fire}) {
            sim::SimulationEngine sim;
            sim.set_game_mode(sim::GameMode::Kills187);
            empty_field(sim, 70);
            for (int y = 0; y < 60; ++y) sim.set_terrain(30, y, sim::TERRAIN_OBSTACLE);
            sim.spawn_unit(1, sim::AntType::Worker, tc(45, 20));
            sim.grid_mut().place_firewall(20, 20, 1);
            const uint32_t ant = sim.spawn_unit(0, type, tc(21, 20));
            LevelPlan plan = plan_for(Level::Hard);
            plan.hazard_reposition = true;
            Rig rig(sim, 0, Level::Hard, std::make_unique<StandardBot>(plan), 4, 4);
            rig.run(160);
            const sim::AntSnapshot* a = snapshot_of(sim, ant);
            ASSERT_TRUE(a != nullptr);
            if (type == sim::AntType::Worker) {
                ASSERT_TRUE(nearest_hazard_dist(sim.grid(), tc(a->tile_x, a->tile_y), type, 4) >= 3);
            } else {
                ASSERT_EQ(a->tile_x, 21);
                ASSERT_EQ(a->tile_y, 20);
            }
        }
    } TEST_END();

    TEST_CASE("AI63.9 Highest Score Mode Idle & Post-Kill Hazard-Edge Repositioning: Water, Bombs, And Fire Step Back; Carriers And Swimmers Untouched") {
        // (a) Idle worker on water edge steps back; with rule off it stays
        for (const bool rule : {false, true}) {
            sim::SimulationEngine sim;
            empty_field(sim, 71);
            for (int y = 0; y < 60; ++y) {
                for (int x = 0; x <= 15; ++x) sim.set_terrain(x, y, sim::TERRAIN_WATER);
            }
            const uint32_t ant = sim.spawn_unit(0, sim::AntType::Worker, tc(16, 20));
            Rig rig(sim, 0, Level::Hard, std::make_unique<StandardBot>(hazard_plan(Level::Hard, rule)), 4, 4);
            rig.run(160);
            const sim::AntSnapshot* a = snapshot_of(sim, ant);
            ASSERT_TRUE(a != nullptr);
            if (rule) {
                ASSERT_TRUE(nearest_hazard_dist(sim.grid(), tc(a->tile_x, a->tile_y), sim::AntType::Worker, 4) >= 3);
                ASSERT_TRUE(rig.as<StandardBot>().hazard_safety().repositions() >= 1u);
            } else {
                ASSERT_EQ(a->tile_x, 16);
                ASSERT_EQ(rig.as<StandardBot>().hazard_safety().repositions(), 0u);
            }
        }
        // (b) Idle worker beside bomb and fire steps back; Swimmer beside water stays; carrier with food is untouched by HazardSafetyTask
        {
            sim::SimulationEngine sim;
            empty_field(sim, 72);
            for (int y = 0; y < 60; ++y) {
                for (int x = 0; x <= 15; ++x) sim.set_terrain(x, y, sim::TERRAIN_WATER);
            }
            sim.grid_mut().place_bomb(25, 25, 1);
            sim.grid_mut().place_firewall(35, 35, 1);
            const uint32_t near_bomb = sim.spawn_unit(0, sim::AntType::Worker, tc(26, 25));
            const uint32_t near_fire = sim.spawn_unit(0, sim::AntType::Worker, tc(36, 35));
            const uint32_t swimmer = sim.spawn_unit(0, sim::AntType::Swimmer, tc(16, 30));
            const uint32_t carrier = sim.spawn_unit(0, sim::AntType::Worker, tc(16, 40));
            sim.get_unit(carrier).pick_up_food(1, 25);
            LevelPlan plan = hazard_plan(Level::Hard, true);
            plan.counters = false;
            plan.gate = false;
            Rig rig(sim, 0, Level::Hard, std::make_unique<StandardBot>(plan), 4, 4);
            rig.run(160);
            const sim::AntSnapshot* b = snapshot_of(sim, near_bomb);
            const sim::AntSnapshot* f = snapshot_of(sim, near_fire);
            const sim::AntSnapshot* s = snapshot_of(sim, swimmer);
            ASSERT_TRUE(b != nullptr && f != nullptr && s != nullptr);
            ASSERT_TRUE(nearest_hazard_dist(sim.grid(), tc(b->tile_x, b->tile_y), sim::AntType::Worker, 4) >= 3);
            ASSERT_TRUE(nearest_hazard_dist(sim.grid(), tc(f->tile_x, f->tile_y), sim::AntType::Worker, 4) >= 3);
            ASSERT_EQ(s->tile_x, 16);                                         // Swimmer exempt
            ASSERT_EQ(rig.as<StandardBot>().hazard_safety().repositions(), 2u);   // only near_bomb and near_fire (not swimmer, not carrier)
        }
        // (c) Highest Score post-kill next to water triggers urgent post-kill step-back
        {
            sim::SimulationEngine sim;
            empty_field(sim, 73);
            for (int y = 0; y < 60; ++y) {
                for (int x = 0; x <= 15; ++x) sim.set_terrain(x, y, sim::TERRAIN_WATER);
            }
            // Extra ants inland so team is above fight_reserve
            sim.spawn_unit(0, sim::AntType::Worker, tc(25, 25));
            sim.spawn_unit(0, sim::AntType::Worker, tc(26, 25));
            const uint32_t mine = sim.spawn_unit(0, sim::AntType::Worker, tc(17, 20));
            const uint32_t foe = sim.spawn_unit(1, sim::AntType::Worker, tc(16, 20));
            sim.get_unit(foe).hp = 1;
            LevelPlan plan = hazard_plan(Level::Hard, true);
            plan.contact_strike = true;
            Rig rig(sim, 0, Level::Hard, std::make_unique<StandardBot>(plan), 4, 4);
            rig.run(220);
            ASSERT_FALSE(alive(sim, foe));
            const sim::AntSnapshot* a = snapshot_of(sim, mine);
            ASSERT_TRUE(a != nullptr);
            ASSERT_TRUE(nearest_hazard_dist(sim.grid(), tc(a->tile_x, a->tile_y), sim::AntType::Worker, 4) >= 3);
            ASSERT_TRUE(rig.as<StandardBot>().hazard_safety().post_kill_repositions() >= 1u);
        }
    } TEST_END();

    TEST_CASE("AI63.10 Trapped Behind Bomb Self-Sacrifice (POPcOrN): Low-HP Ant Boxed In With Zero Reachable Paths Detonates Blocking Bomb Instead Of Freezing; Non-Trapped Low-HP Ant Does Not") {
        // (a) 2-HP ant trapped in a 3x3 rock pocket whose only exit is a blocking enemy bomb: after waiting idle it detonates the bomb to clear the corridor
        {
            sim::SimulationEngine sim;
            empty_field(sim, 74);
            // Rock box around (30, 30) with single doorway at (32, 30) plugged by an enemy bomb
            for (int y = 28; y <= 32; ++y) {
                for (int x = 28; x <= 32; ++x) {
                    if (x == 28 || x == 32 || y == 28 || y == 32) {
                        if (x == 32 && y == 30) sim.grid_mut().place_bomb(32, 30, 1);
                        else sim.set_terrain(x, y, sim::TERRAIN_OBSTACLE);
                    }
                }
            }
            const uint32_t trapped = sim.spawn_unit(0, sim::AntType::Worker, tc(30, 30));
            sim.get_unit(trapped).hp = 2;
            LevelPlan plan = hazard_plan(Level::Hard, true);
            plan.counters = false;
            Rig rig(sim, 0, Level::Hard, std::make_unique<StandardBot>(plan), 4, 4);
            rig.run(340);
            ASSERT_TRUE(rig.as<StandardBot>().hazard_safety().sacrifices() >= 1u);
            ASSERT_FALSE(sim.grid().has_bomb_at(tc(32, 30)));                 // blocking bomb was detonated and cleared!
        }
        // (b) Same 2-HP ant beside a bomb on OPEN ground (can reach own hill): steps away from the bomb, NEVER self-sacrifices
        {
            sim::SimulationEngine sim;
            empty_field(sim, 75);
            sim.grid_mut().place_bomb(32, 30, 1);
            const uint32_t open_ant = sim.spawn_unit(0, sim::AntType::Worker, tc(30, 30));
            sim.get_unit(open_ant).hp = 2;
            LevelPlan plan = hazard_plan(Level::Hard, true);
            plan.counters = false;
            Rig rig(sim, 0, Level::Hard, std::make_unique<StandardBot>(plan), 4, 4);
            rig.run(340);
            ASSERT_EQ(rig.as<StandardBot>().hazard_safety().sacrifices(), 0u);
            ASSERT_TRUE(alive(sim, open_ant));
            ASSERT_TRUE(sim.grid().has_bomb_at(tc(32, 30)));
        }
    } TEST_END();
}
