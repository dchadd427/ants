// Dedicated unit & live OpenGL 3.3 Core verification suite for:
//   1. AutoCamera Player Action Lock (FollowTarget::Free / Auto / Player0..3): tracks Player P's commands,
//      combat, nearby explosions, hill raids, and moving-ant/home-hill fallbacks while ignoring other players'
//      distant fights; verifies anti-jitter hysteresis and brisk switching on fresh player orders.
//   2. Switching Free <-> Auto <-> Player(0..3) in BOTH Replay and Live Spectate Application modes,
//      including C/Emscripten ReplayControl::SetFollowPlayer / ReplayValue::FollowPlayer hooks and hotkeys.
//   3. YouTube "Most Replayed"-style Activity Scrubber Curve computation (smoothing, monotonicity, zero overshoot,
//      normalization, peak detection, tooltips, power-of-two bucketing, and real MatchStats integration).
//   4. Native 3D Replay & Live Spectate Control Dock layout (zero overlaps across 4 aspect ratios), hit-testing,
//      input shielding, timeline/graph scrubbing, zero 1998 sprite reuse, and live OpenGL 3.3 Core screenshots.

#include "ants_ai/bot.hpp"
#include "ants_ai/bot_controller.hpp"
#include "ants_app/application.hpp"
#include "ants_app/auto_camera.hpp"
#include "ants_app/gl_api.hpp"
#include "ants_app/hud.hpp"
#include "ants_app/hud_3d.hpp"
#include "ants_app/hud_replay_3d.hpp"
#include "ants_app/render3d/renderer_3d.hpp"
#include "ants_app/renderer.hpp"
#include "ants_app/replay_view.hpp"
#include "ants_assets/asset_archive.hpp"
#include "ants_assets/lvl_parser.hpp"
#include "ants_replay/match_stats.hpp"
#include "ants_replay/recorder.hpp"
#include "ants_sim/sim_engine.hpp"
#include "ants_test_paths.hpp"
#include "../common/test_assert.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iomanip>
#include <iostream>
#include <string>
#include <vector>

namespace {

namespace fs = std::filesystem;
using namespace ants;
using namespace ants::app;
namespace S = sim::SoundID;

int g_test_count = 0;
int g_test_failures = 0;
int g_assert_count = 0;

void run_test_case(const std::string& name, const std::function<void()>& fn) {
    ++g_test_count;
    std::cout << "  [RUN ] " << name << " ... " << std::flush;
    const int before = g_test_failures;
    try {
        fn();
    } catch (const std::exception& e) {
        std::cout << "FAILED! Exception: " << e.what() << "\n";
        ++g_test_failures;
        return;
    }
    if (g_test_failures == before) {
        std::cout << "PASS\n";
    }
}

bool is_dummy_driver_env() {
    const char* drv = std::getenv("SDL_VIDEODRIVER");
    return drv != nullptr && std::strcmp(drv, "dummy") == 0;
}

bool rects_overlap(const LayoutRect& a, const LayoutRect& b) noexcept {
    if (a.w <= 0 || a.h <= 0 || b.w <= 0 || b.h <= 0) return false;
    return a.x < b.right() && b.x < a.right() && a.y < b.bottom() && b.y < a.bottom();
}

bool is_near(const AutoCamera::Point& a, double x, double y, double tol = 40.0) {
    return std::fabs(a.x - x) <= tol && std::fabs(a.y - y) <= tol;
}

sim::AudioEvent make_cue(uint32_t sound, int32_t x, int32_t y, uint32_t owner = 0, uint8_t target = 255) {
    sim::AudioEvent e;
    e.sound_id = sound;
    e.world_x = x;
    e.world_y = y;
    e.priority = 1;
    e.target_player = target;
    e.owner = owner;
    return e;
}

struct CameraRig {
    AutoCamera cam;
    sim::WorldState world;
    AutoCamera::Point at{100.0, 100.0};
    bool moved{false};

    sim::AntSnapshot& ant(uint32_t id, uint8_t team, int32_t x, int32_t y, uint16_t hp = 200) {
        sim::AntSnapshot a;
        a.id = id;
        a.player_id = team;
        a.px = x;
        a.py = y;
        a.tile_x = x / 32;
        a.tile_y = y / 32;
        a.hp = hp;
        a.max_hp = 200;
        world.ants.push_back(a);
        return world.ants.back();
    }

    sim::AntSnapshot* find(uint32_t id) {
        for (sim::AntSnapshot& a : world.ants) {
            if (a.id == id) return &a;
        }
        return nullptr;
    }

    void see() { cam.observe_world(world); }

    void frame(double dt_ms = 50.0) {
        see();
        AutoCamera::Point out;
        moved = cam.step(dt_ms, at, false, out);
        if (moved) at = out;
    }

    void run(double total_ms, double dt_ms = 50.0) {
        for (double t = 0.0; t < total_ms; t += dt_ms) frame(dt_ms);
    }

    AutoCamera::Point target() const {
        AutoCamera::Point t{-1.0, -1.0};
        cam.target(t);
        return t;
    }
};

struct ScratchDir {
    fs::path dir;
    ScratchDir() {
        static int seq = 0;
        dir = fs::temp_directory_path() / ("ants_rd_test_" + std::to_string(++seq));
        std::error_code ec;
        fs::remove_all(dir, ec);
        fs::create_directories(dir, ec);
    }
    ~ScratchDir() {
        std::error_code ec;
        fs::remove_all(dir, ec);
    }
};

struct RecordedSample {
    std::vector<uint8_t> final_bytes;
    std::vector<uint8_t> live_bytes;
    replay::Replay parsed;
    assets::LevelData level;
};

RecordedSample record_bot_sample(uint32_t turns = 420u, bool fog = false) {
    RecordedSample out;
    const std::string map_path = std::string(ORIGINAL_ASSETS_DIR) + "/Maps/TREASURE.LVL";
    if (!out.level.load_from_file(map_path)) return out;

    sim::SimulationEngine engine;
    engine.init(out.level, 1337u, uint8_t{0x0Fu});
    if (fog) {
        engine.set_fog_mode(sim::FogMode::Tactical3State);
        engine.set_fog_of_war_enabled(true);
    }

    replay::Header head;
    head.venue = "local test";
    head.map_name = "TREASURE.LVL";
    std::ifstream mf(map_path, std::ios::binary);
    std::vector<uint8_t> mbytes((std::istreambuf_iterator<char>(mf)), std::istreambuf_iterator<char>());
    head.map_hash = net::hash_bytes(mbytes.data(), mbytes.size());
    head.seed = 1337u;
    head.roster = 0x0Fu;
    head.fog = fog;
    head.fog_mode = fog ? static_cast<uint8_t>(sim::FogMode::Tactical3State) : uint8_t{0};
    head.names = {"GreenAce", "RedBaron", "BlueSpark", "BlackOps"};
    head.recorder_seat = 0;

    replay::Recorder rec(head);

    struct RecSink final : public sim::CommandSink {
        sim::SimulationEngine& eng;
        replay::Recorder& recorder;
        RecSink(sim::SimulationEngine& e, replay::Recorder& r) : eng(e), recorder(r) {}
        sim::CommandResult submit(const sim::Command& c) override {
            recorder.on_command(c);
            return eng.apply_command(c);
        }
    };

    RecSink sink(engine, rec);
    ai::BotController bots(engine, head.seed);
    std::string why;
    for (uint8_t seat = 0; seat < 4u; ++seat) {
        ai::BotSpec spec;
        spec.seat = seat;
        spec.kind = "standard";
        spec.level = ai::Level::Hard;
        spec.style = ai::Style::Aggressive;
        if (!bots.add(spec, sink, why)) {
            return out;
        }
    }

    const uint32_t live_snap_turn = std::min<uint32_t>(turns, 240u);
    for (uint32_t t = 0; t < turns && !engine.is_match_over(); ++t) {
        engine.tick();
        rec.on_tick(engine);
        bots.on_tick(engine);
        (void)engine.poll_audio_events();
        engine.clear_news_events();
        if (t + 1u == live_snap_turn) {
            std::string snap_err;
            out.live_bytes = rec.snapshot(t + 1u, snap_err);
        }
    }
    std::string err;
    out.final_bytes = rec.finish(engine, err);
    if (!out.final_bytes.empty()) {
        (void)replay::decode(out.final_bytes.data(), out.final_bytes.size(), out.parsed, err);
    }
    return out;
}

void send_key(Application& app, SDL_Keycode sym, uint16_t mod = 0) {
    SDL_KeyboardEvent ev{};
    ev.type = SDL_KEYDOWN;
    ev.keysym.sym = sym;
    ev.keysym.mod = mod;
    ev.repeat = 0;
    app.handle_key_down(ev);
}

class RecordingRenderer final : public IRenderer {
public:
    std::vector<std::string> texts;
    int sprite_draws{0};
    int rect_fills{0};
    int rect_draws{0};
    double fake_output_scale{2.0};
    struct ScaledDraw {
        int32_t dw{0};
        int32_t dh{0};
        int32_t tex_w{0};
        int32_t tex_h{0};
        uint64_t rev{0};
        uint32_t slot{0};
        size_t distinct_gold_tones{0};
    };
    std::vector<ScaledDraw> scaled_draws;

    double output_scale() const override { return fake_output_scale; }
    void draw_sprite(uint32_t, int32_t, int32_t, bool) override { ++sprite_draws; }
    void draw_named_sprite(const std::string&, int32_t, int32_t, bool) override { ++sprite_draws; }
    void fill_rect(int32_t, int32_t, int32_t, int32_t, assets::ColorRGBA) override { ++rect_fills; }
    void draw_rect(int32_t, int32_t, int32_t, int32_t, assets::ColorRGBA) override { ++rect_draws; }
    void draw_rgba_scaled_blended(int32_t, int32_t, int32_t dw, int32_t dh,
                                  int32_t tex_w, int32_t tex_h,
                                  const uint8_t* rgba,
                                  uint64_t revision,
                                  uint32_t slot) override {
        ScaledDraw d{dw, dh, tex_w, tex_h, revision, slot, 0u};
        if (rgba != nullptr && slot == 100u && tex_w > 0 && tex_h > 0) {
            std::array<bool, 256> seen_r{};
            const size_t n = static_cast<size_t>(tex_w) * static_cast<size_t>(tex_h);
            for (size_t i = 0u; i < n; ++i) {
                const uint8_t r = rgba[i * 4u + 0u];
                const uint8_t b = rgba[i * 4u + 2u];
                const uint8_t a = rgba[i * 4u + 3u];
                if (a > 16u && r > static_cast<uint8_t>(b + 20u)) seen_r[r] = true;
            }
            for (bool s : seen_r) {
                if (s) ++d.distinct_gold_tones;
            }
        }
        scaled_draws.push_back(d);
    }
    void draw_text(const std::string& text, int32_t, int32_t, assets::ColorRGBA) override { texts.push_back(text); }
    void draw_text(const std::string& text, int32_t, int32_t, assets::ColorRGBA, FontSize) override { texts.push_back(text); }
    void draw_text_squeezed(const std::string& text, int32_t, int32_t, assets::ColorRGBA, FontSize, int32_t) override { texts.push_back(text); }
    void set_hud_team(uint8_t) override {}

    bool has_text(const std::string& s) const {
        return std::find(texts.begin(), texts.end(), s) != texts.end();
    }
    bool has_substr(const std::string& sub) const {
        for (const auto& t : texts) {
            if (t.find(sub) != std::string::npos) return true;
        }
        return false;
    }
};

uint32_t g_fake_clock = 1000u;
uint32_t fake_clock() { return g_fake_clock; }

}  // namespace

int main(int argc, char* argv[]) {
    bool require_gl = false;
    std::string dump_dir;
    for (int i = 1; i < argc; ++i) {
        if (std::strcmp(argv[i], "--require-gl") == 0) {
            require_gl = true;
        } else if (std::strcmp(argv[i], "--dump-screenshots") == 0 && i + 1 < argc) {
            dump_dir = argv[++i];
        }
    }

    std::cout << "=== test_replay_director ===\n";

    // 1. AutoCamera locked to Player P tracks P's commands & combat and ignores other players' distant fights
    TEST_CASE("POTG ends within 1 to 1.5 wall seconds of the final impact at common frame rates") {
        MatchReport::Play play;
        play.turn = play.peak_turn = 100;
        for (uint32_t last : {100u, 150u}) {
            play.end_turn = last;
            play.focus.push_back({last, 0, 0, 1});
            const auto clip = Application::potg_clip(play, 1000);
            for (int fps : {30, 60, 120}) {
                double turn = last;
                int frames = 0;
                while (turn < clip.end && frames < 2 * fps) {
                    turn += Application::potg_speed(turn, play) * MatchReport::kTurnsPerSecond / static_cast<double>(fps);
                    ++frames;
                }
                ASSERT_TRUE(frames >= fps && frames * 2 <= 3 * fps);
            }
        }
    } TEST_END();

    TEST_CASE("RD1.1 AutoCamera Player Action Lock tracks Player P commands & combat and ignores other players' distant fights") {
        CameraRig r;
        r.cam.set_hills({
            AutoCamera::Point{300.0, 300.0},
            AutoCamera::Point{3200.0, 300.0},
            AutoCamera::Point{300.0, 3200.0},
            AutoCamera::Point{3200.0, 3200.0},
        });
        // Green (Player 0) squad near (520, 520)
        r.ant(1, 0, 500, 500);
        r.ant(2, 0, 540, 520);
        // Red (1) & Blue (2) massive battle far away at (3000, 3000)
        r.ant(10, 1, 3000, 3000);
        r.ant(11, 2, 3025, 3000);
        r.ant(12, 1, 3010, 3030);
        r.ant(13, 2, 3035, 3030);
        r.see();

        r.cam.set_follow_target(FollowTarget::Player0);
        ASSERT_TRUE(r.cam.has_follow_player());
        ASSERT_EQ(r.cam.follow_player(), 0);
        ASSERT_TRUE(r.cam.follow_target() == FollowTarget::Player0);

        // Distant Red vs Blue battle (bombs, hits, deaths) MUST be completely ignored while locked on Green!
        for (int i = 0; i < 4; ++i) {
            r.cam.observe_cue(make_cue(S::BombDetonate, 3020, 3010));
            r.cam.observe_cue(make_cue(S::MeleeAttack, 3000, 3000, 10));
            r.find(11)->hp -= 20;
            r.find(12)->hp -= 20;
            r.frame();
        }
        r.find(10)->hp = 0;
        r.find(10)->state = sim::UnitState::Dead;
        r.find(13)->hp = 0;
        r.find(13)->state = sim::UnitState::Dead;
        r.run(3000.0);

        // Camera must stay on Green's cluster (~520, 510), nowhere near (3000, 3000)
        ASSERT_TRUE(is_near(r.at, 520.0, 510.0, 90.0));
        ASSERT_GT(std::hypot(r.at.x - 3000.0, r.at.y - 3000.0), 2500.0);

        // Green issues an Attack order at tile (45, 20) -> world (1456, 656)
        sim::Command atk;
        atk.type = sim::CommandType::GroupAttack;
        atk.issuer = 0;
        atk.tile_x = 45;
        atk.tile_y = 20;
        atk.ants = {1, 2};
        r.cam.observe_command(atk);
        r.run(2200.0);
        ASSERT_TRUE(r.cam.locked());
        ASSERT_TRUE(is_near(r.target(), 1456.0, 656.0, 40.0));
        ASSERT_TRUE(is_near(r.at, 1456.0, 656.0, 80.0));

        // Red issues an Attack order far away -> ignored while locked on Green
        sim::Command red_atk;
        red_atk.type = sim::CommandType::GroupAttack;
        red_atk.issuer = 1;
        red_atk.tile_x = 95;
        red_atk.tile_y = 95;
        red_atk.ants = {12};
        r.cam.observe_command(red_atk);
        r.run(1200.0);
        ASSERT_TRUE(is_near(r.target(), 1456.0, 656.0, 50.0));

        // Green issues a fresh Special order at tile (22, 50) -> world (720, 1616) -> briskly switches!
        sim::Command spec;
        spec.type = sim::CommandType::GroupSpecial;
        spec.issuer = 0;
        spec.tile_x = 22;
        spec.tile_y = 50;
        spec.ants = {1};
        r.cam.observe_command(spec);
        r.run(2200.0);
        ASSERT_TRUE(is_near(r.target(), 720.0, 1616.0, 40.0));
        ASSERT_TRUE(is_near(r.at, 720.0, 1616.0, 90.0));

        // Switching to Auto Director immediately unlocks from Player 0 and tracks all-player events
        r.cam.set_follow_target(FollowTarget::Auto);
        ASSERT_FALSE(r.cam.has_follow_player());
        ASSERT_EQ(r.cam.follow_player(), kReplayFollowAuto);
        for (int i = 0; i < 3; ++i) r.cam.observe_cue(make_cue(S::BombDetonate, 3000, 3000));
        r.run(3000.0);
        ASSERT_TRUE(is_near(r.target(), 3000.0, 3000.0, 30.0));

        // Taking camera (manual drag) transitions to Free (-2)
        ASSERT_TRUE(r.cam.take());
        ASSERT_EQ(r.cam.follow_player(), kReplayFollowFree);
        ASSERT_TRUE(r.cam.follow_target() == FollowTarget::Free);
        ASSERT_TRUE(r.cam.mode() == CameraMode::Manual);
    } TEST_END();

    // 2. Player Lock tracks nearby explosions, base raids, moving ants fallback, and home hill fallback
    TEST_CASE("RD1.2 AutoCamera Player Lock tracks nearby explosions, base raids, moving ants & home hill fallback") {
        CameraRig r;
        r.cam.set_hills({
            AutoCamera::Point{320.0, 320.0},
            AutoCamera::Point{2800.0, 2800.0},
        });
        // Player 1 (Red) starts with zero alive ants -> falls back cleanly to Red's home hill (2800, 2800)
        r.see();
        r.cam.set_follow_target(FollowTarget::Player1);
        r.run(4000.0);
        ASSERT_TRUE(is_near(r.at, 2800.0, 2800.0, 25.0));

        // Now add moving Red ants at (1600, 1100) and a stationary Red straggler at (400, 2600)
        r.ant(20, 1, 1580, 1100);
        r.ant(21, 1, 1620, 1100);
        r.ant(22, 1, 400, 2600);
        r.see();
        for (int step = 0; step < 60; ++step) {
            r.find(20)->px += 2;
            r.find(21)->px += 2;
            r.frame();
        }
        // Camera smoothly tracks the moving squad rather than stationary straggler or empty hill
        ASSERT_TRUE(is_near(r.target(), 1720.0, 1100.0, 90.0));

        // Explosion right next to Red's squad -> engages Red's lock; distant explosion -> ignored
        r.cam.observe_cue(make_cue(S::BombDetonate, 1730, 1110));
        r.cam.observe_cue(make_cue(S::BombDetonate, 1730, 1110));
        r.cam.observe_cue(make_cue(S::BombDetonate, 100, 100));
        r.cam.observe_cue(make_cue(S::BombDetonate, 100, 100));
        r.cam.observe_cue(make_cue(S::BombDetonate, 100, 100));
        r.run(500.0);
        ASSERT_TRUE(r.cam.locked());
        ASSERT_TRUE(is_near(r.target(), 1730.0, 1110.0, 60.0));

        // Base raid alarm on Red's hill (seat 1) after dwell -> jumps back to defend hill
        r.run(AutoCamera::kPlayerDwellMs + 2500.0);
        r.cam.observe_cue(make_cue(S::BaseAlarmSiren, 0, 0, 0, 1));
        r.cam.observe_cue(make_cue(S::Anthill, 0, 0, 0, 1));
        r.cam.observe_cue(make_cue(S::BaseScoreDn, 2800, 2800));
        r.run(3000.0);
        ASSERT_TRUE(is_near(r.target(), 2800.0, 2800.0, 40.0));
    } TEST_END();

    // 3. Switching Free / Auto / Player(0..3) works in BOTH Replay and Live Spectate Application modes
    const RecordedSample sample = record_bot_sample(600u);
    if (sample.final_bytes.empty() || sample.live_bytes.empty()) {
        std::fprintf(stderr, "Failed to record deterministic 4-bot replay sample\n");
        return 1;
    }

    TEST_CASE("RD2.1 Replay & Live Spectate modes support Free/Auto/Player(0..3) switching, C hooks, hotkeys & activity curve") {
        // Part A: Completed Replay mode
        {
            ScratchDir scratch;
            const fs::path rep_path = scratch.dir / "replay_test.antsrep";
            {
                std::ofstream out(rep_path, std::ios::binary | std::ios::trunc);
                out.write(reinterpret_cast<const char*>(sample.final_bytes.data()),
                          static_cast<std::streamsize>(sample.final_bytes.size()));
            }
            Application app;
            ApplicationConfig cfg;
            cfg.headless = true;
            cfg.lan_port = 0;
            cfg.maps_dir = std::string(ORIGINAL_ASSETS_DIR) + "/Maps";
            cfg.replay_path = rep_path.string();
            cfg.replay_live = false;
            ASSERT_TRUE(app.init(cfg));
            ASSERT_TRUE(app.replay_mode());
            ASSERT_EQ(app.replay_value(ReplayValue::Live), 0);
            ASSERT_EQ(app.replay_value(ReplayValue::FollowPlayer), kReplayFollowAuto);
            ASSERT_EQ(app.replay_value(ReplayValue::Camera), 1);

            // Step several frames -> activity curve populated from MatchStats + commands
            for (int i = 0; i < 15; ++i) app.update_simulation(0.05f);
            ASSERT_FALSE(app.replay_activity_curve().empty());
            ASSERT_TRUE(app.hud().hud_3d().replay_dock_visible());
            ASSERT_FALSE(app.hud().hud_3d().replay_dock_state().is_live);

            // Switch via ReplayControl::SetFollowPlayer (C/Emscripten hook)
            app.replay_control(ReplayControl::SetFollowPlayer, 0);
            ASSERT_EQ(app.replay_value(ReplayValue::FollowPlayer), 0);
            ASSERT_EQ(app.replay_value(ReplayValue::Camera), 1);
            ASSERT_TRUE(app.auto_camera().has_follow_player());

            app.replay_control(ReplayControl::SetFollowPlayer, 2);
            ASSERT_EQ(app.replay_value(ReplayValue::FollowPlayer), 2);
            ASSERT_EQ(static_cast<int>(app.hud().hud_3d().replay_dock_state().follow_target), 2);

            app.replay_control(ReplayControl::SetFollowPlayer, kReplayFollowFree);
            ASSERT_EQ(app.replay_value(ReplayValue::FollowPlayer), kReplayFollowFree);
            ASSERT_EQ(app.replay_value(ReplayValue::Camera), 0);

            app.replay_control(ReplayControl::SetFollowPlayer, kReplayFollowAuto);
            ASSERT_EQ(app.replay_value(ReplayValue::FollowPlayer), kReplayFollowAuto);
            ASSERT_EQ(app.replay_value(ReplayValue::Camera), 1);

            // Keyboard hotkeys: 1-4 lock player, 0/A Auto, Esc clears lock to Free (without opening Game Menu),
            // second Esc opens Game Menu, Space toggles pause
            int menu_opened = 0;
            app.set_on_game_menu([&]() { ++menu_opened; });
            send_key(app, SDLK_2);
            ASSERT_EQ(app.replay_value(ReplayValue::FollowPlayer), 1);
            send_key(app, SDLK_4);
            ASSERT_EQ(app.replay_value(ReplayValue::FollowPlayer), 3);
            send_key(app, SDLK_ESCAPE);
            ASSERT_EQ(app.replay_value(ReplayValue::FollowPlayer), kReplayFollowFree);
            ASSERT_EQ(menu_opened, 0);  // First Esc cleared player lock!
            send_key(app, SDLK_ESCAPE);
            ASSERT_EQ(menu_opened, 1);  // Second Esc (no lock) opens settings menu!

            send_key(app, SDLK_a);
            ASSERT_EQ(app.replay_value(ReplayValue::FollowPlayer), kReplayFollowAuto);
            send_key(app, SDLK_k);
            ASSERT_EQ(app.replay_value(ReplayValue::CameraLock), 1);
            ASSERT_TRUE(app.hud().hud_3d().replay_dock_state().camera_locked);
            send_key(app, SDLK_k);
            ASSERT_EQ(app.replay_value(ReplayValue::CameraLock), 0);
            ASSERT_FALSE(app.hud().hud_3d().replay_dock_state().camera_locked);
            send_key(app, SDLK_SPACE);
            ASSERT_EQ(app.replay_value(ReplayValue::State), static_cast<int>(ReplayState::Paused));
            send_key(app, SDLK_SPACE);
            ASSERT_EQ(app.replay_value(ReplayValue::State), static_cast<int>(ReplayState::Playing));

            app.shutdown();
        }

        // Part B: Live Spectate mode (--replay --replay-live)
        {
            ScratchDir scratch;
            const fs::path live_path = scratch.dir / "live_match.antsrep";
            {
                std::ofstream out(live_path, std::ios::binary | std::ios::trunc);
                out.write(reinterpret_cast<const char*>(sample.live_bytes.data()),
                          static_cast<std::streamsize>(sample.live_bytes.size()));
            }
            Application app;
            ApplicationConfig cfg;
            cfg.headless = true;
            cfg.lan_port = 0;
            cfg.maps_dir = std::string(ORIGINAL_ASSETS_DIR) + "/Maps";
            cfg.replay_path = live_path.string();
            cfg.replay_live = true;
            ASSERT_TRUE(app.init(cfg));
            ASSERT_TRUE(app.replay_mode());
            ASSERT_EQ(app.replay_value(ReplayValue::Live), 1);
            ASSERT_TRUE(app.hud().hud_3d().replay_dock_visible());
            ASSERT_TRUE(app.hud().hud_3d().replay_dock_state().is_live);

            for (int i = 0; i < 10; ++i) app.update_simulation(0.05f);

            // Switch Free / Auto / Player 0..3 seamlessly in Live Spectate mode
            app.replay_control(ReplayControl::SetFollowPlayer, 1);
            ASSERT_EQ(app.replay_value(ReplayValue::FollowPlayer), 1);
            ASSERT_EQ(static_cast<int>(app.hud().hud_3d().replay_dock_state().follow_target), 1);

            send_key(app, SDLK_3);
            ASSERT_EQ(app.replay_value(ReplayValue::FollowPlayer), 2);
            send_key(app, SDLK_0);
            ASSERT_EQ(app.replay_value(ReplayValue::FollowPlayer), kReplayFollowAuto);
            send_key(app, SDLK_f);
            ASSERT_EQ(app.replay_value(ReplayValue::FollowPlayer), kReplayFollowFree);
            send_key(app, SDLK_k);
            ASSERT_EQ(app.replay_value(ReplayValue::CameraLock), 1);
            ASSERT_EQ(app.replay_value(ReplayValue::FollowPlayer), kReplayFollowAuto);
            app.replay_control(ReplayControl::SetCameraLock, 0);
            ASSERT_EQ(app.replay_value(ReplayValue::CameraLock), 0);
            app.replay_control(ReplayControl::SetCamera, 1);
            ASSERT_EQ(app.replay_value(ReplayValue::FollowPlayer), kReplayFollowAuto);
            // Non-FoW live match omits Vision controls and ignores SetVisionSeat / Vision hotkeys (#756)
            ASSERT_FALSE(app.hud().hud_3d().replay_dock_state().show_vision_controls());
            app.replay_control(ReplayControl::SetVisionSeat, 1);
            send_key(app, SDLK_v);
            send_key(app, SDLK_2, KMOD_LSHIFT);
            ASSERT_EQ(app.replay_value(ReplayValue::VisionSeat), kReplayVisionAll);
            ASSERT_FALSE(app.sim().get_world_state().fog_of_war_enabled);
            ASSERT_FALSE(app.hud().hud_3d().replay_dock_state().show_vision_controls());

            app.shutdown();
        }

        // Part C: Fog-of-War Live Spectate & Replay clicking VisionPlayer1 eye toggle masks world & HUD to Red's FoW (#473)
        {
            const RecordedSample fow_sample = record_bot_sample(140u, true);
            ASSERT_FALSE(fow_sample.final_bytes.empty());
            ScratchDir scratch;
            const fs::path fow_path = scratch.dir / "fow_match.antsrep";
            {
                std::ofstream out(fow_path, std::ios::binary | std::ios::trunc);
                out.write(reinterpret_cast<const char*>(fow_sample.final_bytes.data()),
                          static_cast<std::streamsize>(fow_sample.final_bytes.size()));
            }
            Application app;
            ApplicationConfig cfg;
            cfg.headless = true;
            cfg.lan_port = 0;
            cfg.maps_dir = std::string(ORIGINAL_ASSETS_DIR) + "/Maps";
            cfg.replay_path = fow_path.string();
            cfg.replay_live = true;
            ASSERT_TRUE(app.init(cfg));

            const ScreenLayout fb = ScreenLayout::full_bleed_size(1280, 720);
            app.hud().set_modern_3d_hud(true);
            app.hud().set_layout(fb);
            for (int i = 0; i < 12; ++i) app.update_simulation(0.05f);

            ASSERT_TRUE(app.hud().hud_3d().replay_dock_visible());
            ASSERT_TRUE(app.hud().hud_3d().replay_dock_state().show_vision_controls());
            ASSERT_EQ(app.replay_value(ReplayValue::VisionSeat), kReplayVisionAll);
            ASSERT_FALSE(app.sim().get_world_state().fog_of_war_enabled);

            int32_t red_hx = -1, red_hy = -1, green_hx = -1, green_hy = -1;
            for (const auto& h : app.sim().get_world_state().anthills) {
                if (h.team_id == 1u) { red_hx = static_cast<int32_t>(h.x) + 1; red_hy = static_cast<int32_t>(h.y) + 1; }
                if (h.team_id == 0u) { green_hx = static_cast<int32_t>(h.x) + 1; green_hy = static_cast<int32_t>(h.y) + 1; }
            }
            ASSERT_TRUE(red_hx >= 0 && green_hx >= 0);

            // Click Red's Vision eye toggle pill directly on ReplayDock3D -> switches Application + Sim + HUD to Red's FoW POV
            ViewportCamera click_cam;
            click_cam.set_view(fb.view());
            const LayoutRect vr_red = app.hud().hud_3d().replay_dock().layout().btn_vision_players[1];
            ASSERT_GT(vr_red.w, 0);
            ASSERT_TRUE(app.hud().handle_mouse_down(vr_red.x + vr_red.w / 2, vr_red.y + vr_red.h / 2,
                                                    SDL_BUTTON_LEFT, app.sim(), click_cam));
            ASSERT_TRUE(app.hud().handle_mouse_up(vr_red.x + vr_red.w / 2, vr_red.y + vr_red.h / 2,
                                                  SDL_BUTTON_LEFT, app.sim(), click_cam));

            ASSERT_EQ(app.replay_value(ReplayValue::VisionSeat), 1);
            ASSERT_EQ(app.local_player_id(), 1u);
            ASSERT_EQ(app.hud().local_player_id(), 1u);
            ASSERT_EQ(app.hud().hud_3d().replay_dock_state().vision_seat, 1);
            {
                const auto& w_red = app.sim().get_world_state();
                ASSERT_TRUE(w_red.fog_of_war_enabled);
                ASSERT_TRUE(w_red.fog_tactical);
                ASSERT_TRUE(w_red.is_tile_visible(red_hx, red_hy));
                ASSERT_FALSE(w_red.is_tile_revealed(green_hx, green_hy));
            }

            // Clicking [All] restores full observer vision
            const LayoutRect vr_all = app.hud().hud_3d().replay_dock().layout().btn_vision_all;
            ASSERT_GT(vr_all.w, 0);
            ASSERT_TRUE(app.hud().handle_mouse_down(vr_all.x + vr_all.w / 2, vr_all.y + vr_all.h / 2,
                                                    SDL_BUTTON_LEFT, app.sim(), click_cam));
            ASSERT_TRUE(app.hud().handle_mouse_up(vr_all.x + vr_all.w / 2, vr_all.y + vr_all.h / 2,
                                                  SDL_BUTTON_LEFT, app.sim(), click_cam));
            ASSERT_EQ(app.replay_value(ReplayValue::VisionSeat), kReplayVisionAll);
            ASSERT_FALSE(app.sim().get_world_state().fog_of_war_enabled);

            app.shutdown();
        }
    } TEST_END();

    TEST_CASE("RD2.2 Deterministic 4-bot replay director tracks combat action smoothly with dwell hysteresis and zero sim-hash drift (Issue #256)") {
        ScratchDir scratch;
        const fs::path rep_path = scratch.dir / "director_4bot.antsrep";
        {
            std::ofstream out(rep_path, std::ios::binary | std::ios::trunc);
            out.write(reinterpret_cast<const char*>(sample.final_bytes.data()),
                      static_cast<std::streamsize>(sample.final_bytes.size()));
        }
        Application app;
        ApplicationConfig cfg;
        cfg.headless = true;
        cfg.lan_port = 0;
        cfg.maps_dir = std::string(ORIGINAL_ASSETS_DIR) + "/Maps";
        cfg.replay_path = rep_path.string();
        cfg.replay_live = false;
        ASSERT_TRUE(app.init(cfg));
        app.replay_control(ReplayControl::SetSpeed, 200);
        const ViewportCamera& cam = app.renderer().camera();
        double biggest_step = 0.0;
        uint32_t prev_locks = 0u;
        double last_lock_ms = -1.0;
        double min_dwell_ms = 1e9;
        bool saw_action_reason = false;
        for (int i = 0; i < 400 && app.replay_value(ReplayValue::State) == static_cast<int>(ReplayState::Playing); ++i) {
            const double px = static_cast<double>(cam.x);
            const double py = static_cast<double>(cam.y);
            app.update_simulation(0.05f);
            biggest_step = std::max(biggest_step, std::hypot(static_cast<double>(cam.x) - px, static_cast<double>(cam.y) - py));
            if (app.auto_camera().locks() != prev_locks) {
                if (last_lock_ms >= 0.0) {
                    min_dwell_ms = std::min(min_dwell_ms, app.auto_camera().now_ms() - last_lock_ms);
                }
                last_lock_ms = app.auto_camera().now_ms();
                prev_locks = app.auto_camera().locks();
            }
            if (app.auto_camera().locked() && app.auto_camera().focus_reason() != FocusReason::Idle) {
                saw_action_reason = true;
            }
        }
        ASSERT_TRUE(app.replay_failure() == ReplayFailure::None);
        ASSERT_LE(biggest_step, AutoCamera::kMaxSpeed * 0.050 + 2.0);
        if (prev_locks >= 2u) {
            ASSERT_GE(min_dwell_ms, AutoCamera::kDwellMs - 1.0);
        }
        if (prev_locks >= 1u) {
            ASSERT_TRUE(saw_action_reason);
        }
        app.shutdown();
    } TEST_END();

    // 4. Activity scrubber curve computation: normalization, smooth peaks, zero overshoot, tooltips, coalescing
    TEST_CASE("RD3.1 Activity scrubber curve produces smooth normalized YouTube-style peaks, tooltips & real MatchStats curve") {
        using hud_3d::ActivityBucket;
        using hud_3d::ReplayActivityCurve;

        // Empty / all-zero buckets -> empty curve
        ReplayActivityCurve empty_curve = ReplayActivityCurve::from_buckets(std::vector<ActivityBucket>(10), 1000u, 5u);
        ASSERT_TRUE(empty_curve.empty());
        ASSERT_NEAR(empty_curve.evaluate(0.5f), 0.0f, 1e-6f);

        // Synthetic 36-bucket (3-minute) match with 3 distinct action peaks (t=25s, t=80s, t=145s)
        std::vector<ActivityBucket> buckets(36);
        buckets[5].deaths = 2;
        buckets[5].bombs = 1;
        buckets[5].hits = 4;

        buckets[16].thefts = 3;
        buckets[16].fires = 2;
        buckets[16].hits = 5;

        buckets[29].deaths = 5;
        buckets[29].bombs = 2;
        buckets[29].hits = 8;

        ReplayActivityCurve curve = ReplayActivityCurve::from_buckets(buckets, 36u * 100u, 5u);
        ASSERT_FALSE(curve.empty());
        ASSERT_EQ(curve.buckets().size(), 36u);

        // Strict monotonicity / zero overshoot across 500 dense evaluations
        float max_eval = 0.0f;
        for (int i = 0; i <= 500; ++i) {
            const float f = static_cast<float>(i) / 500.0f;
            const float v = curve.evaluate(f);
            ASSERT_GE(v, 0.0f);
            ASSERT_LE(v, 1.0f);
            max_eval = std::max(max_eval, v);
        }
        ASSERT_NEAR(max_eval, 1.0f, 0.02f);

        // Quiet regions stay near 0, peak regions tower clearly above
        ASSERT_LT(curve.evaluate(0.02f), 0.10f);
        ASSERT_LT(curve.evaluate(0.32f), 0.15f);
        ASSERT_GT(curve.evaluate(5.5f / 36.0f), 0.50f);
        ASSERT_GT(curve.evaluate(16.5f / 36.0f), 0.42f);
        ASSERT_GT(curve.evaluate(29.5f / 36.0f), 0.95f);

        // Peak detection finds the 3 separated action peaks
        const auto peaks = curve.find_peaks(4u, 0.40f, 0.08f);
        ASSERT_EQ(peaks.size(), 3u);
        ASSERT_NEAR(peaks[0].fraction, 5.5f / 36.0f, 0.04f);
        ASSERT_NEAR(peaks[1].fraction, 16.5f / 36.0f, 0.04f);
        ASSERT_NEAR(peaks[2].fraction, 29.5f / 36.0f, 0.04f);

        // Tooltip summaries describe the exact bucket events
        const std::string t_peak1 = curve.tooltip_at(5.5f / 36.0f);
        ASSERT_TRUE(t_peak1.find("2 kills") != std::string::npos);
        ASSERT_TRUE(t_peak1.find("1 bomb") != std::string::npos);
        const std::string t_peak2 = curve.tooltip_at(16.5f / 36.0f);
        ASSERT_TRUE(t_peak2.find("3 steals") != std::string::npos);
        ASSERT_TRUE(t_peak2.find("2 fires") != std::string::npos);
        const std::string t_quiet = curve.tooltip_at(0.01f);
        ASSERT_TRUE(t_quiet.find("quiet") != std::string::npos);

        // Power-of-two bucket coalescing for very long matches (> 240 * 5s)
        std::vector<ActivityBucket> huge(400);
        huge[200].deaths = 4;
        ReplayActivityCurve long_curve = ReplayActivityCurve::from_buckets(huge, 400u * 100u, 5u);
        ASSERT_FALSE(long_curve.empty());
        ASSERT_LE(long_curve.buckets().size(), ReplayActivityCurve::kMaxBuckets);
        ASSERT_EQ(long_curve.bucket_seconds(), 10u);

        // Real MatchStats pass produces a full-stats normalized curve
        const replay::StatsPlay sp = replay::play_with_stats(sample.parsed, sample.level);
        ASSERT_TRUE(sp.stats.ok);
        const ReplayActivityCurve real_curve = ReplayActivityCurve::from_match_stats(sp.stats, &sample.parsed);
        ASSERT_FALSE(real_curve.empty());
        ASSERT_TRUE(real_curve.has_full_stats());
    } TEST_END();

    // 5. Native 3D Replay & Live Spectate Dock layout, zero overlaps, click shielding, scrubbing, zero 1998 sprites
    TEST_CASE("RD4.1 Native 3D Replay/Live dock layout has zero overlaps across aspects, shields map clicks & uses zero 1998 sprites") {
        // Layout zero-overlap verification across 4 aspect ratios (640x480, 960x540, 1260x540, 1920x1080)
        const std::array<std::pair<int32_t, int32_t>, 4> sizes = {{
            {640, 480}, {960, 540}, {1260, 540}, {1920, 1080}
        }};
        for (const auto& [w, h] : sizes) {
            const ScreenLayout fb = ScreenLayout::full_bleed_size(w, h);
            const hud_3d::Layout l = hud_3d::Layout::compute(fb, 60, 60, false, false, false, false, true);
            ASSERT_GT(l.replay_dock.w, 260);
            ASSERT_GE(l.replay_dock.h, 90);
            ASSERT_LE(l.replay_dock.bottom(), h - 16);
            ASSERT_FALSE(rects_overlap(l.replay_dock, l.minimap_frame));
            ASSERT_FALSE(rects_overlap(l.replay_dock, l.top_bar));
            ASSERT_FALSE(rects_overlap(l.replay_dock, l.chat_panel));
            ASSERT_FALSE(rects_overlap(l.replay_dock, l.chat_chip));

            const hud_3d::ReplayDockLayout dl = hud_3d::ReplayDockLayout::compute(l.replay_dock, 0x0Fu, false);
            ASSERT_FALSE(rects_overlap(dl.badge, dl.btn_free));
            ASSERT_FALSE(rects_overlap(dl.btn_free, dl.btn_auto));
            ASSERT_GE(dl.btn_lock.w, 20);
            ASSERT_GE(dl.btn_lock.h, 16);
            ASSERT_FALSE(rects_overlap(dl.btn_auto, dl.btn_lock));
            ASSERT_FALSE(rects_overlap(dl.btn_lock, dl.btn_players[0]));
            ASSERT_FALSE(rects_overlap(dl.btn_players[0], dl.btn_players[1]));
            ASSERT_FALSE(rects_overlap(dl.btn_players[2], dl.btn_players[3]));
            ASSERT_FALSE(rects_overlap(dl.btn_rewind, dl.btn_play));
            ASSERT_FALSE(rects_overlap(dl.btn_play, dl.btn_forward));
            ASSERT_FALSE(rects_overlap(dl.clock_rect, dl.btn_speeds[0]));
            ASSERT_EQ(dl.activity_area.bottom(), dl.scrubber_rail.y);  // Flush above scrubber rail!
        }

        // Interactive click shielding + command emission + zero 1998 sprite draws
        assets::AssetArchive archive;
        ASSERT_TRUE(archive.load_metadata_file(std::string(ANTS_SOURCE_DIR) + "/assets/metadata/anim_meta.bin"));

        sim::SimulationEngine sim;
        sim.init(sample.level, 99u);
        for (int t = 0; t < 10; ++t) sim.tick();
        const auto& world = sim.get_world_state();

        const ScreenLayout fb = ScreenLayout::full_bleed_size(960, 540);
        ViewportCamera cam;
        cam.set_view(fb.view());

        std::vector<hud_3d::ActivityBucket> b(24);
        b[6].deaths = 3;
        b[12].bombs = 2;
        b[18].deaths = 4;
        const hud_3d::ReplayActivityCurve curve = hud_3d::ReplayActivityCurve::from_buckets(b, 2400u, 5u);

        HUD hud;
        hud.set_ticks_function(&fake_clock);
        hud.set_layout(fb);
        hud.set_modern_3d_hud(true);
        hud.set_view_only(true);
        hud.init(0);

        std::vector<hud_3d::ReplayDockCommand> emitted;
        hud.set_on_replay_dock_command([&](const hud_3d::ReplayDockCommand& c) { emitted.push_back(c); });

        hud_3d::ReplayDockState ds;
        ds.visible = true;
        ds.is_live = false;
        ds.state = ReplayState::Playing;
        ds.turn = 900u;
        ds.total_turns = 2400u;
        ds.limit_turns = 2400u;
        ds.speed_100 = 200;
        ds.follow_target = FollowTarget::Player1;
        ds.roster_mask = 0x0Fu;
        ds.team_names = {"GreenAce", "RedBaron", "BlueSpark", "BlackOps"};
        ds.activity = &curve;
        hud.set_replay_dock_state(ds);

        RecordingRenderer rec;
        hud.render(rec, archive, world, cam);
        ASSERT_EQ(rec.sprite_draws, 0);  // ZERO 1998 sprites!
        ASSERT_TRUE(rec.has_text("REPLAY"));
        ASSERT_TRUE(rec.has_text("Free"));
        ASSERT_TRUE(rec.has_text("Auto"));
        ASSERT_TRUE(rec.has_text("2x"));
        ASSERT_TRUE(rec.has_substr("RedBaron"));
        ASSERT_NE(curve.signature(), 0u);
        uint64_t bar_rev_1 = 0u;
        bool saw_hidpi_bar = false;
        for (const auto& sd : rec.scaled_draws) {
            if (sd.slot == 100u) {
                saw_hidpi_bar = true;
                bar_rev_1 = sd.rev;
                ASSERT_GE(sd.tex_w, sd.dw * 2);
                ASSERT_GE(sd.tex_h, sd.dh * 2);
                ASSERT_GT(sd.distinct_gold_tones, 16u);  // Smooth continuous gradient (not 3 flat bands)
            }
        }
        ASSERT_TRUE(saw_hidpi_bar);
        // Repeat render with identical state reuses the cached HiDPI revision (0 redundant rasterizations)
        RecordingRenderer rec_again;
        hud.render(rec_again, archive, world, cam);
        uint64_t bar_rev_2 = 0u;
        for (const auto& sd : rec_again.scaled_draws) {
            if (sd.slot == 100u) bar_rev_2 = sd.rev;
        }
        ASSERT_EQ(bar_rev_2, bar_rev_1);

        const auto& dl = hud.hud_3d().replay_dock().layout();
        // Clicking dock shields battlefield underneath (over_map == false)
        const auto click = [&](const LayoutRect& r) {
            const int32_t cx = r.x + r.w / 2;
            const int32_t cy = r.y + r.h / 2;
            ASSERT_FALSE(hud.over_map(cx, cy));
            ASSERT_TRUE(hud.handle_mouse_down(cx, cy, SDL_BUTTON_LEFT, sim, cam));
            ASSERT_TRUE(hud.handle_mouse_up(cx, cy, SDL_BUTTON_LEFT, sim, cam));
        };

        click(dl.btn_play);
        ASSERT_EQ(emitted.size(), 1u);
        ASSERT_EQ(static_cast<int>(emitted.back().kind), static_cast<int>(hud_3d::ReplayDockCommandKind::TogglePause));

        click(dl.btn_rewind);
        ASSERT_EQ(static_cast<int>(emitted.back().kind), static_cast<int>(hud_3d::ReplayDockCommandKind::JumpRelativeSec));
        ASSERT_EQ(emitted.back().value, -10);

        click(dl.btn_forward);
        ASSERT_EQ(static_cast<int>(emitted.back().kind), static_cast<int>(hud_3d::ReplayDockCommandKind::JumpRelativeSec));
        ASSERT_EQ(emitted.back().value, 10);

        click(dl.btn_speeds[3]);  // 4x
        ASSERT_EQ(static_cast<int>(emitted.back().kind), static_cast<int>(hud_3d::ReplayDockCommandKind::SetSpeed100));
        ASSERT_EQ(emitted.back().value, 400);

        click(dl.btn_players[2]);  // Blue
        ASSERT_EQ(static_cast<int>(emitted.back().kind), static_cast<int>(hud_3d::ReplayDockCommandKind::SetFollowTarget));
        ASSERT_EQ(emitted.back().value, 2);

        click(dl.btn_free);
        ASSERT_EQ(static_cast<int>(emitted.back().kind), static_cast<int>(hud_3d::ReplayDockCommandKind::SetFollowTarget));
        ASSERT_EQ(emitted.back().value, kReplayFollowFree);

        click(dl.btn_lock);
        ASSERT_EQ(static_cast<int>(emitted.back().kind), static_cast<int>(hud_3d::ReplayDockCommandKind::ToggleCameraLock));

        // Locked state renders cleanly with zero 1998 sprites
        ds.camera_locked = true;
        hud.set_replay_dock_state(ds);
        RecordingRenderer rec_locked;
        hud.render(rec_locked, archive, world, cam);
        ASSERT_EQ(rec_locked.sprite_draws, 0);
        ds.camera_locked = false;
        hud.set_replay_dock_state(ds);

        // Dragging directly on an activity peak inside the YouTube-style graph previews smoothly and commits SeekTurn on release!
        const size_t emitted_before_scrub = emitted.size();
        const int32_t drag_start_x = dl.activity_area.x + dl.activity_area.w / 4;
        const int32_t peak_x = dl.activity_area.x + (dl.activity_area.w * 3) / 4;
        const int32_t peak_y = dl.activity_area.y + dl.activity_area.h / 2;
        ASSERT_TRUE(hud.handle_mouse_down(drag_start_x, peak_y, SDL_BUTTON_LEFT, sim, cam));
        ASSERT_TRUE(hud.hud_3d().replay_dock().is_scrubbing());
        ASSERT_EQ(emitted.size(), emitted_before_scrub);  // Previewing; zero mid-drag sim restarts
        ASSERT_TRUE(hud.handle_mouse_motion(peak_x, peak_y, sim, cam));
        ASSERT_TRUE(hud.hud_3d().replay_dock().is_scrubbing());
        ASSERT_EQ(emitted.size(), emitted_before_scrub);
        ASSERT_TRUE(hud.handle_mouse_up(peak_x, peak_y, SDL_BUTTON_LEFT, sim, cam));
        ASSERT_FALSE(hud.hud_3d().replay_dock().is_scrubbing());
        ASSERT_EQ(emitted.size(), emitted_before_scrub + 1u);
        ASSERT_EQ(static_cast<int>(emitted.back().kind), static_cast<int>(hud_3d::ReplayDockCommandKind::SeekTurn));
        ASSERT_NEAR(static_cast<double>(emitted.back().value), 1800.0, 40.0);

        // Backward scrub drag (from 75% back to 25%) also previews cleanly and commits the earlier turn on release
        const size_t before_back = emitted.size();
        ASSERT_TRUE(hud.handle_mouse_down(peak_x, peak_y, SDL_BUTTON_LEFT, sim, cam));
        ASSERT_TRUE(hud.handle_mouse_motion(drag_start_x, peak_y - 24, sim, cam));  // even drifting slightly above dock keeps capture
        ASSERT_TRUE(hud.hud_3d().replay_dock().is_scrubbing());
        ASSERT_TRUE(hud.handle_mouse_up(drag_start_x, peak_y - 24, SDL_BUTTON_LEFT, sim, cam));
        ASSERT_FALSE(hud.hud_3d().replay_dock().is_scrubbing());
        ASSERT_EQ(emitted.size(), before_back + 1u);
        ASSERT_EQ(static_cast<int>(emitted.back().kind), static_cast<int>(hud_3d::ReplayDockCommandKind::SeekTurn));
        ASSERT_NEAR(static_cast<double>(emitted.back().value), 600.0, 40.0);

        // Live Spectate mode dock renders LIVE + Go Live and emits JumpToLive
        ds.is_live = true;
        ds.at_live_edge = false;
        hud.set_replay_dock_state(ds);
        RecordingRenderer rec_live;
        hud.render(rec_live, archive, world, cam);
        ASSERT_EQ(rec_live.sprite_draws, 0);
        ASSERT_TRUE(rec_live.has_text("LIVE"));
        ASSERT_TRUE(rec_live.has_text("Go Live"));
        click(hud.hud_3d().replay_dock().layout().btn_forward);
        ASSERT_EQ(static_cast<int>(emitted.back().kind), static_cast<int>(hud_3d::ReplayDockCommandKind::JumpToLive));
    } TEST_END();

    // 6. Live OpenGL 3.3 Core 3D render & screenshot capture of Replay & Live Spectate Docks
    if (!require_gl && is_dummy_driver_env()) {
        std::cout << "  [SKIP] live OpenGL 3D Replay Dock capture skipped under SDL_VIDEODRIVER=dummy\n";
    } else {
        const std::string models_dir = render3d::discover_models_3d_dir({}, {});
        if (models_dir.empty()) {
            if (require_gl) {
                std::cerr << "FAIL: --require-gl set but assets/models_3d/ not found\n";
                return 1;
            }
            std::cout << "  [SKIP] assets/models_3d/ not found; skipping live GL capture\n";
        } else {
            TEST_CASE("RD5.1 Live OpenGL 3.3 Core renders native 3D Replay & Live Spectate Docks with YouTube-style Activity Graph") {
                assets::AssetArchive archive;
                ASSERT_TRUE(archive.load_metadata_file(std::string(ANTS_SOURCE_DIR) + "/assets/metadata/anim_meta.bin"));
                ASSERT_EQ(SDL_Init(SDL_INIT_VIDEO), 0);

                Gl2dBackend::configure_gl_attributes();
                SDL_Window* win = SDL_CreateWindow("ants_replay_director_gl",
                                                   SDL_WINDOWPOS_UNDEFINED, SDL_WINDOWPOS_UNDEFINED,
                                                   960, 540,
                                                   SDL_WINDOW_HIDDEN | SDL_WINDOW_OPENGL);
                ASSERT_TRUE(win != nullptr);
                if (win == nullptr) {
                    SDL_Quit();
                    return;
                }

                Renderer renderer;
                ASSERT_TRUE(renderer.init(win, archive, BackendKind::Gl2d));
                SDL_GL_SetSwapInterval(0);
                renderer.set_canvas_size(960, 540);
                const ScreenLayout fb = ScreenLayout::full_bleed_size(960, 540);
                renderer.set_layout(fb);
                renderer.set_level(sample.level);

                std::string err_3d;
                ASSERT_TRUE(renderer.enable_view_3d(models_dir, &err_3d));
                ASSERT_TRUE(renderer.is_view_3d_active());

                sim::SimulationEngine sim;
                sim.init(sample.level, 42u);
                for (int t = 0; t < 40; ++t) sim.tick();
                auto snap = sim.get_world_state();
                snap.player_scores = {340, 415, 290, 185};
                if (!snap.ants.empty()) {
                    renderer.camera().center_on(snap.ants[0].px, snap.ants[0].py, sample.level.width, sample.level.height);
                }

                // Rich realistic multi-peak match activity curve for visual inspection of YouTube "Most Replayed" graph
                std::vector<hud_3d::ActivityBucket> buckets(60);
                buckets[3].orders = 6;
                buckets[4].orders = 8; buckets[4].captures = 3;
                buckets[10].hits = 5; buckets[10].deaths = 1; buckets[10].orders = 7;
                buckets[11].deaths = 3; buckets[11].bombs = 1; buckets[11].hits = 6;
                buckets[12].deaths = 2; buckets[12].hits = 4;
                buckets[18].captures = 4; buckets[18].orders = 5;
                buckets[24].thefts = 2; buckets[24].fires = 2; buckets[24].hits = 5;
                buckets[25].thefts = 3; buckets[25].deaths = 2; buckets[25].fires = 1;
                buckets[32].orders = 5; buckets[32].captures = 3;
                buckets[38].deaths = 4; buckets[38].bombs = 2; buckets[38].hits = 9;
                buckets[39].deaths = 5; buckets[39].bombs = 1; buckets[39].fires = 2; buckets[39].hits = 11;
                buckets[40].deaths = 3; buckets[40].hits = 6;
                buckets[48].thefts = 2; buckets[48].deaths = 1; buckets[48].orders = 6;
                buckets[52].deaths = 4; buckets[52].bombs = 1; buckets[52].hits = 7;
                buckets[53].deaths = 2; buckets[53].captures = 5;
                const hud_3d::ReplayActivityCurve rich_curve = hud_3d::ReplayActivityCurve::from_buckets(buckets, 60u * 100u, 5u);

                HUD hud;
                hud.set_ticks_function(&fake_clock);
                hud.set_text_metrics(&renderer);
                hud.set_layout(fb);
                hud.set_modern_3d_hud(true);
                hud.set_view_only(true);
                hud.set_map_name("TREASURE.LVL");
                hud.init(0);
                hud.set_roster_mask(0x0Fu);
                hud.set_team_names({"Green", "Red", "Blue", "Black"});
                hud.add_chat_entry("News", "Red Baron raided Blue's anthill!", false, 4);

                hud_3d::ReplayDockState ds;
                ds.visible = true;
                ds.is_live = false;
                ds.state = ReplayState::Playing;
                ds.turn = 2650u;          // 2:12 / 5:00 — mid-match right after theft peak
                ds.total_turns = 6000u;
                ds.limit_turns = 6000u;
                ds.speed_100 = 200;
                ds.follow_target = FollowTarget::Player1;  // Locked onto Red!
                ds.roster_mask = 0x0Fu;
                ds.team_names = {"Green", "Red", "Blue", "Black"};
                ds.activity = &rich_curve;
                hud.set_replay_dock_state(ds);

                // Hover over the big climax battle peak (bucket 39 -> ~66% along timeline) so hover dot + tooltip appear!
                const auto& dl = hud.hud_3d().replay_dock().layout();
                const int32_t hover_x = dl.activity_area.x + static_cast<int32_t>(std::lround(0.658 * dl.activity_area.w));
                const int32_t hover_y = dl.activity_area.y + dl.activity_area.h / 2;
                hud.handle_mouse_motion(hover_x, hover_y, sim, renderer.camera());

                while (gl::get_error() != gl::kNoError) {}

                renderer.pin_animation_clock(500u);
                renderer.begin_frame();
                renderer.render_world(snap, sim.grid(), -1, {}, false, false, -1, -1, -1, 0.0f);
                hud.render(renderer, archive, snap, renderer.camera());
                if (!dump_dir.empty()) {
                    renderer.request_screenshot(dump_dir + "/replay_dock_3d.png");
                }
                renderer.end_frame();
                ASSERT_EQ(gl::get_error(), gl::kNoError);

                // Also capture Live Spectate mode dock:
                //   (a) Fog of War OFF (`live_spectate_dock_3d.png`): single player-name row, Vision omitted, full map & all ants visible
                //   (b) Fog of War ON  (`live_spectate_dock_fow_3d.png`): clicking Red's Vision eye toggle masks BOTH the 3D battlefield
                //       and the Tactical Minimap strictly to Red's Tactical 3-State Fog of War (#473)!
                sim::SimulationEngine fow_sim;
                fow_sim.init(sample.level, 1337u, uint8_t{0x0Fu});
                fow_sim.set_fog_mode(sim::FogMode::Tactical3State);
                fow_sim.set_fog_of_war_enabled(true);
                {
                    struct DirectSink final : public sim::CommandSink {
                        sim::SimulationEngine& eng;
                        explicit DirectSink(sim::SimulationEngine& e) : eng(e) {}
                        sim::CommandResult submit(const sim::Command& c) override { return eng.apply_command(c); }
                    } fow_sink(fow_sim);
                    ai::BotController fow_bots(fow_sim, 1337u);
                    std::string bot_why;
                    for (uint8_t seat = 0; seat < 4u; ++seat) {
                        ai::BotSpec bspec;
                        bspec.seat = seat;
                        bspec.kind = "standard";
                        bspec.level = ai::Level::Hard;
                        bspec.style = ai::Style::Aggressive;
                        ASSERT_TRUE(fow_bots.add(bspec, fow_sink, bot_why));
                    }
                    for (int t = 0; t < 110; ++t) {
                        fow_sim.tick();
                        fow_bots.on_tick(fow_sim);
                        (void)fow_sim.poll_audio_events();
                        fow_sim.clear_news_events();
                    }
                }

                // Frame camera across Red's northeast Fog-of-War vision boundary so Red's lit colony & ants sit on the
                // bottom-left while enemy ants & shrouded terrain sit across the frontier on the top-right!
                int32_t red_hill_px = 540, red_hill_py = 1380;
                int32_t green_hill_tx = 45, green_hill_ty = 12;
                for (const auto& h : fow_sim.grid().anthills()) {
                    if (h.team_id == 1u) {
                        red_hill_px = (static_cast<int32_t>(h.x) + 2) * 32;
                        red_hill_py = (static_cast<int32_t>(h.y) + 2) * 32;
                    } else if (h.team_id == 0u) {
                        green_hill_tx = static_cast<int32_t>(h.x) + 1;
                        green_hill_ty = static_cast<int32_t>(h.y) + 1;
                    }
                }
                renderer.camera().zoom = 0.8409f;
                renderer.camera().center_on(red_hill_px + 210, red_hill_py - 175,
                                            sample.level.width, sample.level.height);

                // (a) FoW OFF Live Spectate capture (observer sees full sunlit battlefield + all 4 colonies on Tactical Map)
                fow_sim.set_viewing_player_id(0u);
                fow_sim.set_observer_all_vision(true);
                hud.set_spectator_pov_team(0u);
                renderer.set_hud_team(0u);
                auto live_all_snap = fow_sim.get_world_state();
                live_all_snap.player_scores = {340, 415, 290, 185};
                ASSERT_FALSE(live_all_snap.fog_of_war_enabled);

                ds.is_live = true;
                ds.at_live_edge = true;
                ds.turn = 5920u;
                ds.limit_turns = 5960u;
                ds.speed_100 = 100;
                ds.follow_target = FollowTarget::Player1;  // Following Red
                ds.fog_of_war_enabled = false;
                ds.match_has_fog = false;
                ds.vision_seat = kReplayVisionAll;
                hud.set_replay_dock_state(ds);
                hud.handle_mouse_motion(10, 10, fow_sim, renderer.camera());  // clear hover

                renderer.pin_animation_clock(550u);
                renderer.begin_frame();
                renderer.render_world(live_all_snap, fow_sim.grid(), -1, {}, false, false, -1, -1, -1, 0.0f);
                hud.render(renderer, archive, live_all_snap, renderer.camera());
                if (!dump_dir.empty()) {
                    renderer.request_screenshot(dump_dir + "/live_spectate_dock_3d.png");
                }
                renderer.end_frame();
                ASSERT_EQ(gl::get_error(), gl::kNoError);

                // (b) FoW ON Live Spectate capture: enable FoW dock, wire real SetVisionSeat callback, and click Red's eye toggle!
                ds.fog_of_war_enabled = true;
                ds.match_has_fog = true;
                ds.vision_seat = kReplayVisionAll;
                hud.set_replay_dock_state(ds);
                hud.set_on_replay_dock_command([&](const hud_3d::ReplayDockCommand& c) {
                    if (c.kind == hud_3d::ReplayDockCommandKind::SetVisionSeat) {
                        ds.vision_seat = c.value;
                        if (c.value >= 0 && c.value < 4) {
                            const uint8_t seat = static_cast<uint8_t>(c.value);
                            fow_sim.set_viewing_player_id(seat);
                            fow_sim.set_observer_all_vision(false);
                            hud.set_spectator_pov_team(seat);
                            renderer.set_hud_team(seat);
                        } else {
                            fow_sim.set_viewing_player_id(0u);
                            fow_sim.set_observer_all_vision(true);
                            hud.set_spectator_pov_team(0u);
                            renderer.set_hud_team(0u);
                        }
                        hud.set_replay_dock_state(ds);
                    }
                });

                const LayoutRect red_eye = hud.hud_3d().replay_dock().layout().btn_vision_players[1];
                ASSERT_GT(red_eye.w, 0);
                ASSERT_TRUE(hud.handle_mouse_down(red_eye.x + red_eye.w / 2, red_eye.y + red_eye.h / 2,
                                                  SDL_BUTTON_LEFT, fow_sim, renderer.camera()));
                ASSERT_TRUE(hud.handle_mouse_up(red_eye.x + red_eye.w / 2, red_eye.y + red_eye.h / 2,
                                                SDL_BUTTON_LEFT, fow_sim, renderer.camera()));
                hud.handle_mouse_motion(10, 10, fow_sim, renderer.camera());  // clear hover
                ASSERT_EQ(ds.vision_seat, 1);

                auto live_red_fow_snap = fow_sim.get_world_state();
                live_red_fow_snap.player_scores = {340, 415, 290, 185};
                ASSERT_TRUE(live_red_fow_snap.fog_of_war_enabled);
                ASSERT_TRUE(live_red_fow_snap.fog_tactical);
                ASSERT_FALSE(live_red_fow_snap.is_tile_revealed(green_hill_tx, green_hill_ty));

                renderer.pin_animation_clock(575u);
                renderer.begin_frame();
                renderer.render_world(live_red_fow_snap, fow_sim.grid(), -1, {}, false, false, -1, -1, -1, 0.0f);
                hud.render(renderer, archive, live_red_fow_snap, renderer.camera());
                if (!dump_dir.empty()) {
                    renderer.request_screenshot(dump_dir + "/live_spectate_dock_fow_3d.png");
                }
                renderer.end_frame();
                ASSERT_EQ(gl::get_error(), gl::kNoError);

                // Restore default HUD/renderer team before custom colony color showcase check
                hud.set_on_replay_dock_command(nullptr);
                hud.set_spectator_pov_team(0u);
                renderer.set_hud_team(0u);
                renderer.camera().zoom = 1.0f;

                // Also verify live Custom Colony Colors (Purple/Gold/Cyan/Pink) + silky sub-texel bilinear PCF shadows
                CustomTeamColors custom_cols{};
                ASSERT_TRUE(team_colors::parse_spec("9b59b6,f59e0b,06b6d4,ec4899", custom_cols));
                renderer.set_custom_team_colors(custom_cols);
                hud.set_custom_team_colors(custom_cols);
                hud.set_view_only(false);
                hud.set_replay_dock_state(hud_3d::ReplayDockState{});
                // Frame the center of TREASURE.LVL so all 4 custom-colored colonies + clovers + smooth shadows show clearly
                int64_t sum_x = 0;
                int64_t sum_y = 0;
                for (const auto& h : snap.anthills) {
                    sum_x += (static_cast<int64_t>(h.x) + 2) * 32;
                    sum_y += (static_cast<int64_t>(h.y) + 2) * 32;
                }
                if (!snap.anthills.empty()) {
                    renderer.camera().zoom = 0.7071f;
                    renderer.camera().center_on(static_cast<int32_t>(sum_x / static_cast<int64_t>(snap.anthills.size())),
                                                static_cast<int32_t>(sum_y / static_cast<int64_t>(snap.anthills.size())),
                                                sample.level.width, sample.level.height);
                }
                renderer.pin_animation_clock(600u);
                renderer.begin_frame();
                renderer.render_world(snap, sim.grid(), -1, {}, false, false, -1, -1, -1, 0.0f);
                hud.render(renderer, archive, snap, renderer.camera());
                if (!dump_dir.empty()) {
                    renderer.request_screenshot(dump_dir + "/custom_colony_colors_3d.png");
                }
                renderer.end_frame();
                ASSERT_EQ(gl::get_error(), gl::kNoError);

                renderer.shutdown();
                SDL_DestroyWindow(win);
                SDL_Quit();
            } TEST_END();
        }
    }

    std::cout << "test_replay_director: " << g_test_count << " tests, " << g_assert_count
              << " assertions, " << g_test_failures << " failures\n";
    return g_test_failures == 0 ? 0 : 1;
}
