// Application integration tests: suites 1 - 6 and 9 (software surface, camera, HUD and radar, audio mixer, MIDI player, scorecard, gameplay mechanics and options)
#include "app_integration_fixtures.hpp"
#include "ants_app/tactical_ping.hpp"

// ============================================================================
// SUITE 1: 640x480 Software Surface & Compositing
// ============================================================================
void run_suite_1_surface_compositing() {
    TEST_SUITE("Suite 1: 640x480 Software Surface & Pixel Compositing");

    TEST_CASE("1.1 Virtual 640x480 Framebuffer Allocation & Clearing") {
        constexpr uint32_t VIRTUAL_WIDTH = 640;
        constexpr uint32_t VIRTUAL_HEIGHT = 480;
        std::vector<uint32_t> framebuffer(VIRTUAL_WIDTH * VIRTUAL_HEIGHT, 0);

        ASSERT_EQ(framebuffer.size(), 640u * 480u);

        // Fill with magenta color key (0xFF00FF)
        uint32_t magenta_key = 0xFFFF00FF;
        std::fill(framebuffer.begin(), framebuffer.end(), magenta_key);
        ASSERT_EQ(framebuffer[0], magenta_key);
        ASSERT_EQ(framebuffer[640 * 480 - 1], magenta_key);
    } TEST_END();

    TEST_CASE("1.2 HUD Frame Border Rectangles & Clipping") {
        constexpr uint32_t VIRTUAL_WIDTH = 640;
        constexpr uint32_t VIRTUAL_HEIGHT = 480;
        std::vector<uint32_t> fb(VIRTUAL_WIDTH * VIRTUAL_HEIGHT, 0);

        // Helper to draw filled rect with boundary clipping
        auto draw_rect = [&](int rx, int ry, int rw, int rh, uint32_t color) {
            for (int y = ry; y < ry + rh; ++y) {
                if (y < 0 || y >= static_cast<int>(VIRTUAL_HEIGHT)) continue;
                for (int x = rx; x < rx + rw; ++x) {
                    if (x < 0 || x >= static_cast<int>(VIRTUAL_WIDTH)) continue;
                    fb[static_cast<size_t>(y) * VIRTUAL_WIDTH + static_cast<size_t>(x)] = color;
                }
            }
        };

        // Draw top bar: (0, 0, 640, 22)
        draw_rect(0, 0, 640, 22, 0xFF111111);
        // Draw left border: (0, 22, 17, 439)
        draw_rect(0, 22, 17, 439, 0xFF222222);
        // Draw playfield divider: (458, 22, 22, 439)
        draw_rect(458, 22, 22, 439, 0xFF333333);
        // Draw bottom bar: (17, 461, 623, 19)
        draw_rect(17, 461, 623, 19, 0xFF444444);

        ASSERT_EQ(fb[0], 0xFF111111);                      // Top bar origin
        ASSERT_EQ(fb[22 * 640 + 0], 0xFF222222);           // Left border
        ASSERT_EQ(fb[22 * 640 + 458], 0xFF333333);         // Divider
        ASSERT_EQ(fb[461 * 640 + 17], 0xFF444444);         // Bottom bar
        ASSERT_EQ(fb[100 * 640 + 100], 0u);                // Inside playfield (untouched)

        // Test clipping resilience: outside coordinates should not crash
        draw_rect(-50, -50, 100, 100, 0xFF999999);
        draw_rect(630, 470, 50, 50, 0xFF888888);
        ASSERT_EQ(fb[0], 0xFF999999);
        ASSERT_EQ(fb[479 * 640 + 639], 0xFF888888);
    } TEST_END();

    TEST_CASE("1.3 Authentic 4:3 Integer Scaling Matrix") {
        auto compute_integer_scale = [](int win_w, int win_h) -> int {
            int scale_x = win_w / 640;
            int scale_y = win_h / 480;
            return std::max(1, std::min(scale_x, scale_y));
        };

        ASSERT_EQ(compute_integer_scale(640, 480), 1);
        ASSERT_EQ(compute_integer_scale(1280, 960), 2);
        ASSERT_EQ(compute_integer_scale(1920, 1080), 2); // 1080p -> max 2x integer scale with pillarbox
        ASSERT_EQ(compute_integer_scale(1920, 1440), 3); // 3x scale
        ASSERT_EQ(compute_integer_scale(2560, 1440), 3); // 1440p -> max 3x integer scale
        ASSERT_EQ(compute_integer_scale(3840, 2160), 4); // 4K -> 4x scale
    } TEST_END();
}

// ============================================================================
// SUITE 2: Camera Viewport, Panning & Coordinate Transforms
// ============================================================================
void run_suite_2_camera_transforms() {
    TEST_SUITE("Suite 2: Camera Viewport, Panning & Coordinate Transforms");

    TEST_CASE("2.1 World-to-Screen and Screen-to-World Inversion Invariant") {
        ViewportCamera cam;
        cam.x = 200.0f;
        cam.y = 350.0f;

        int32_t test_wx = 350;
        int32_t test_wy = 500;

        int32_t sx = 0, sy = 0;
        cam.world_to_screen(test_wx, test_wy, sx, sy);
        ASSERT_EQ(sx, 16 + (350 - 200)); // 166: the view's origin is the screen pixel (16, 21) (Ants.exe 0x100a32b)
        ASSERT_EQ(sy, 21 + (500 - 350)); // 171

        int32_t back_wx = 0, back_wy = 0;
        bool in_bounds = cam.screen_to_world(sx, sy, back_wx, back_wy);
        ASSERT_TRUE(in_bounds);
        ASSERT_EQ(back_wx, test_wx);
        ASSERT_EQ(back_wy, test_wy);
    } TEST_END();

    TEST_CASE("2.2 Camera Boundary Clamping Across Small/Medium/Large Maps") {
        ViewportCamera cam;

        // 31x31 Map (TINY.LVL) -> 992 x 992 pixels
        cam.x = -100.0f;
        cam.y = -50.0f;
        cam.clamp_to_bounds(31, 31);
        ASSERT_EQ(static_cast<int32_t>(cam.x), 0);
        ASSERT_EQ(static_cast<int32_t>(cam.y), 0);

        cam.x = 2000.0f;
        cam.y = 2000.0f;
        cam.clamp_to_bounds(31, 31);
        ASSERT_EQ(static_cast<int32_t>(cam.x), 31 * 32 - 442); // 992 - 442 = 550: the view is 442 x 440
        ASSERT_EQ(static_cast<int32_t>(cam.y), 31 * 32 - 440); // 992 - 440 = 552

        // 60x60 Map (TREASURE.LVL) -> 1920 x 1920 pixels
        cam.x = 5000.0f;
        cam.y = 5000.0f;
        cam.clamp_to_bounds(60, 60);
        ASSERT_EQ(static_cast<int32_t>(cam.x), 60 * 32 - 442); // 1920 - 442 = 1478
        ASSERT_EQ(static_cast<int32_t>(cam.y), 60 * 32 - 440); // 1920 - 440 = 1480
    } TEST_END();

    TEST_CASE("2.4 The Audio Listener Is The Centre Of The 442 x 440 View (Ants.exe 0x1030249: origin + 221 / + 220)") {
        Application app;
        ApplicationConfig cfg;
        cfg.headless = true;
        cfg.start_in_map_select = false;
        ASSERT_TRUE(app.init(cfg));
        app.renderer().camera().world_x = 100;
        app.renderer().camera().world_y = 200;
        app.update_simulation(0.05f);
        ASSERT_EQ(app.audio_mixer().listener_x(), 100 + 221);
        ASSERT_EQ(app.audio_mixer().listener_y(), 200 + 220);
    } TEST_END();

    TEST_CASE("2.3 Centering Viewport on Simulation Entity") {
        ViewportCamera cam;

        // Entity at tile (30, 30) -> center (30*32+16, 30*32+16) = (976, 976)
        cam.center_on(976, 976, 60, 60);
        ASSERT_EQ(static_cast<int32_t>(cam.x), 976 - 442 / 2); // 976 - 221 = 755
        ASSERT_EQ(static_cast<int32_t>(cam.y), 976 - 440 / 2); // 976 - 220 = 756

        int32_t sx = 0, sy = 0;
        cam.world_to_screen(976, 976, sx, sy);
        // Entity should project directly to center of playfield
        ASSERT_EQ(sx, 16 + 442 / 2);
        ASSERT_EQ(sy, 21 + 440 / 2);
    } TEST_END();
}

// ============================================================================
// SUITE 3: HUD Element Layout, Radar Dots & Selection Card
// ============================================================================
void run_suite_3_hud_and_radar() {
    TEST_SUITE("Suite 3: HUD Element Layout, Radar Dots & Selection Card");

    TEST_CASE("3.1 Authentic Radar Coordinate Projection & Dot Placement") {
        constexpr int32_t RADAR_X = 480;
        constexpr int32_t RADAR_Y = 22;
        constexpr int32_t RADAR_W = 160;
        constexpr int32_t RADAR_H = 104;

        constexpr int32_t MAP_TILES = 60;

        auto tile_to_radar = [&](int32_t tx, int32_t ty, int32_t& rx, int32_t& ry) {
            rx = RADAR_X + (tx * RADAR_W) / MAP_TILES;
            ry = RADAR_Y + (ty * RADAR_H) / MAP_TILES;
        };

        int32_t rx = 0, ry = 0;
        tile_to_radar(0, 0, rx, ry);
        ASSERT_EQ(rx, 480);
        ASSERT_EQ(ry, 22);

        tile_to_radar(30, 30, rx, ry);
        ASSERT_EQ(rx, 480 + 80); // 560
        ASSERT_EQ(ry, 22 + 52);  // 74

        tile_to_radar(59, 59, rx, ry);
        ASSERT_GE(rx, 480);
        ASSERT_LT(rx, 480 + 160);
        ASSERT_GE(ry, 22);
        ASSERT_LT(ry, 22 + 104);
    } TEST_END();

    TEST_CASE("3.2 Radar Team Color Fidelity") {
        // Authentic team palette definitions:
        // Team 0 (Green): RGB(83, 147, 43)
        // Team 1 (Red):   RGB(251, 51, 91)
        // Team 2 (Blue):  RGB(119, 175, 239)
        // Team 3 (Black): RGB(79, 87, 111)
        uint32_t team_colors[4] = {
            0xFF2B9353, // Team 0 (Green)
            0xFF5B33FB, // Team 1 (Red)
            0xFFEFAF77, // Team 2 (Blue)
            0xFF6F574F  // Team 3 (Black)
        };

        ASSERT_NE(team_colors[0], team_colors[1]);
        ASSERT_NE(team_colors[1], team_colors[2]);
        ASSERT_NE(team_colors[2], team_colors[3]);
    } TEST_END();

    TEST_CASE("3.3 Selection Card Health Bar HP Segments") {
        auto compute_hp_color = [](int hp) -> uint32_t {
            if (hp >= 8) return 0xFF00FF00;      // Green (8-10 HP)
            if (hp >= 4) return 0xFF00FFFF;      // Yellow (4-7 HP)
            return 0xFF0000FF;                  // Red (1-3 HP)
        };

        ASSERT_EQ(compute_hp_color(10), 0xFF00FF00); // Full HP -> Green
        ASSERT_EQ(compute_hp_color(8), 0xFF00FF00);
        ASSERT_EQ(compute_hp_color(7), 0xFF00FFFF);  // Damaged -> Yellow
        ASSERT_EQ(compute_hp_color(4), 0xFF00FFFF);
        ASSERT_EQ(compute_hp_color(3), 0xFF0000FF);  // Critical -> Red
        ASSERT_EQ(compute_hp_color(1), 0xFF0000FF);
    } TEST_END();

    TEST_CASE("3.4 Hatch Button Cost Deduction & Egg Stock Logic") {
        SimulationEngine sim;
        sim.init_test_world(60, 60, 42, 12 * 60 * 1000);
        sim.set_player_score(0, 500);
        sim.set_player_eggs(0, 5);

        // Attempt hatch with sufficient score
        bool success = sim.hatch_ant(0, AntType::Worker);
        ASSERT_TRUE(success);
        ASSERT_EQ(sim.get_player_score(0), 300); // 500 - 200 = 300
        ASSERT_EQ(sim.get_player_eggs(0), 4u);

        // Deduct remaining score so score < 200
        sim.set_player_score(0, 150);
        bool fail_no_funds = sim.hatch_ant(0, AntType::Worker);
        ASSERT_FALSE(fail_no_funds);
        ASSERT_EQ(sim.get_player_score(0), 150);
        ASSERT_EQ(sim.get_player_eggs(0), 4u);
    } TEST_END();

    TEST_CASE("3.5 Authentic Team HUD Palettes & Score Background Colors") {
        // Ground-truth COLORREF values from Ants.exe VA 0x100DA90..0x100DAD0
        // COLORREF 0x00bbggrr -> RGBA
        constexpr ColorRGBA SCORE_BG[4] = {
            {  7,  67,  47, 255}, // Team 0 (Green): COLORREF 0x002F4307
            {119,   0,   0, 255}, // Team 1 (Red):   COLORREF 0x00000077
            { 43,  39, 107, 255}, // Team 2 (Blue):  COLORREF 0x006B272B
            { 39,  39,  59, 255}  // Team 3 (Black): COLORREF 0x003B2727
        };

        ASSERT_EQ(SCORE_BG[0].r, 7);
        ASSERT_EQ(SCORE_BG[0].g, 67);
        ASSERT_EQ(SCORE_BG[0].b, 47);

        ASSERT_EQ(SCORE_BG[1].r, 119);
        ASSERT_EQ(SCORE_BG[1].g, 0);
        ASSERT_EQ(SCORE_BG[1].b, 0);

        ASSERT_EQ(SCORE_BG[2].r, 43);
        ASSERT_EQ(SCORE_BG[2].g, 39);
        ASSERT_EQ(SCORE_BG[2].b, 107);

        ASSERT_EQ(SCORE_BG[3].r, 39);
        ASSERT_EQ(SCORE_BG[3].g, 39);
        ASSERT_EQ(SCORE_BG[3].b, 59);

        // Sidebar backing fill colors (Authentic Index 10 from Ants.exe VA 0x100EA70 tables)
        constexpr ColorRGBA SIDEBAR_BG[4] = {
            { 43, 104,  95, 255}, // Team 0 (Green)
            {143,  35,  99, 255}, // Team 1 (Red)
            { 51,  87, 163, 255}, // Team 2 (Blue)
            { 87,  87,  91, 255}  // Team 3 (Black)
        };

        ASSERT_EQ(SIDEBAR_BG[0].r, 43);
        ASSERT_EQ(SIDEBAR_BG[0].g, 104);
        ASSERT_EQ(SIDEBAR_BG[0].b, 95);

        ASSERT_EQ(SIDEBAR_BG[1].r, 143);
        ASSERT_EQ(SIDEBAR_BG[1].g, 35);
        ASSERT_EQ(SIDEBAR_BG[1].b, 99);

        ASSERT_EQ(SIDEBAR_BG[2].r, 51);
        ASSERT_EQ(SIDEBAR_BG[2].g, 87);
        ASSERT_EQ(SIDEBAR_BG[2].b, 163);

        ASSERT_EQ(SIDEBAR_BG[3].r, 87);
        ASSERT_EQ(SIDEBAR_BG[3].g, 87);
        ASSERT_EQ(SIDEBAR_BG[3].b, 91);

        // Score slot rects from Ants.exe VA 0x10021B8..0x1002230
        struct SlotRect {
            int32_t label_left, label_right;
            int32_t box_left, box_right;
            int32_t top, bottom;
        };

        SlotRect top_slot = { 312, 399, 402, 455, 4, 17 };
        ASSERT_EQ(top_slot.box_right - top_slot.box_left + 1, 54);
        ASSERT_EQ(top_slot.bottom - top_slot.top + 1, 14);
        ASSERT_EQ(top_slot.box_left - top_slot.label_right, 3);

        SlotRect bot_slots[3] = {
            {   5, 101, 105, 158, 464, 477 },
            { 163, 251, 254, 307, 464, 477 },
            { 312, 399, 402, 455, 464, 477 }
        };

        for (int i = 0; i < 3; ++i) {
            ASSERT_EQ(bot_slots[i].box_right - bot_slots[i].box_left + 1, 54);
            ASSERT_EQ(bot_slots[i].bottom - bot_slots[i].top + 1, 14);
            ASSERT_GE(bot_slots[i].box_left, bot_slots[i].label_right);
        }
    } TEST_END();
}

// ============================================================================
// SUITE 4: 32-Channel Audio Mixer & Spatial Audio
// ============================================================================
void run_suite_4_audio_mixer() {
    TEST_SUITE("Suite 4: 32-Channel Audio Mixer & Spatial Audio");

    TEST_CASE("4.0 Custom Synthesized Tactical Ping Audio (No ants.chd Required)") {
        constexpr std::array<PingKind, 5> kKinds = {
            PingKind::Danger,
            PingKind::Missing,
            PingKind::Assistance,
            PingKind::Attack,
            PingKind::OnMyWay,
        };
        constexpr std::array<uint32_t, 5> kExpectedIds = {
            kPingSoundDanger,
            kPingSoundMissing,
            kPingSoundAssistance,
            kPingSoundAttack,
            kPingSoundOnMyWay,
        };

        for (size_t i = 0; i < kKinds.size(); ++i) {
            ASSERT_EQ(ping_sound_id(kKinds[i]), kExpectedIds[i]);
            for (size_t j = i + 1; j < kKinds.size(); ++j) {
                ASSERT_NE(ping_sound_id(kKinds[i]), ping_sound_id(kKinds[j]));
            }
        }

        // Out-of-range ping ID must be rejected when no archive is loaded.
        {
            AudioMixer probe;
            probe.set_headless_mode(true);
            ASSERT_EQ(probe.play_sfx(kPingSoundBase + 5u, 1.0f, 200, false, 0), -1);
            ASSERT_EQ(probe.active_channel_count(), 0u);
        }

        std::array<std::vector<int16_t>, 5> waveforms{};
        constexpr size_t kChunkFrames = 441u;      // 10 ms at 44.1 kHz
        constexpr size_t kMaxChunks = 62u;         // 0.62 s ceiling (all pings <= 0.58 s)

        for (size_t k = 0; k < kKinds.size(); ++k) {
            AudioMixer mixer;
            mixer.set_headless_mode(true);
            // Deliberately do NOT call mixer.init(archive) or init_from_directory()!

            const int ch = mixer.play_sfx(ping_sound_id(kKinds[k]), 1.0f, 200, false, 0);
            ASSERT_GE(ch, 0);
            ASSERT_TRUE(mixer.is_channel_active(ch));
            ASSERT_EQ(mixer.active_channel_count(), 1u);

            std::vector<int16_t>& mono = waveforms[k];
            mono.reserve(kChunkFrames * kMaxChunks);

            size_t chunks_active = 0u;
            size_t non_zero_frames = 0u;
            int32_t peak_abs = 0;
            bool finished = false;

            for (size_t c = 0; c < kMaxChunks; ++c) {
                const std::vector<int16_t> pcm = mixer.render_frames(kChunkFrames);
                ASSERT_EQ(pcm.size(), kChunkFrames * 2u);
                for (size_t f = 0; f < kChunkFrames; ++f) {
                    const int16_t l = pcm[f * 2u + 0u];
                    const int16_t r = pcm[f * 2u + 1u];
                    ASSERT_EQ(l, r);  // Non-spatial UI cue: identical stereo channels
                    const int32_t a = std::abs(static_cast<int32_t>(l));
                    ASSERT_LT(a, 32700);  // Headroom margin: zero hard clipping
                    if (a > 0) ++non_zero_frames;
                    if (a > peak_abs) peak_abs = a;
                    mono.push_back(l);
                }
                ++chunks_active;
                if (!mixer.is_channel_active(ch)) {
                    finished = true;
                    break;
                }
            }

            ASSERT_TRUE(finished);
            ASSERT_EQ(mixer.active_channel_count(), 0u);
            ASSERT_GE(chunks_active, 45u);  // >= 0.45 s audible chime
            ASSERT_LE(chunks_active, 60u);  // Finishes cleanly within 0.60 s
            ASSERT_GT(non_zero_frames, 15000u);
            ASSERT_GT(peak_abs, 15000);     // Strong, clean signal level
            ASSERT_EQ(mono.front(), 0);     // Click-free zero onset
            ASSERT_LT(std::abs(static_cast<int32_t>(mono.back())), 128);  // Click-free tail

            // Subsequent frames after finish must be exact silence.
            const std::vector<int16_t> after = mixer.render_frames(256u);
            for (int16_t s : after) {
                ASSERT_EQ(s, 0);
            }
        }

        // All 5 ping waveforms must be mutually distinct.
        for (size_t a = 0; a < waveforms.size(); ++a) {
            for (size_t b = a + 1; b < waveforms.size(); ++b) {
                const size_t n = std::min(waveforms[a].size(), waveforms[b].size());
                ASSERT_GT(n, 18000u);
                size_t diff_count = 0u;
                int32_t max_diff = 0;
                for (size_t i = 0; i < n; ++i) {
                    const int32_t d = std::abs(static_cast<int32_t>(waveforms[a][i]) - static_cast<int32_t>(waveforms[b][i]));
                    if (d > 64) ++diff_count;
                    if (d > max_diff) max_diff = d;
                }
                ASSERT_GT(diff_count, 10000u);
                ASSERT_GT(max_diff, 5000);
            }
        }

        // Moving an AudioMixer while a synthesized ping is playing must remap the clip pointer safely.
        {
            AudioMixer src;
            src.set_headless_mode(true);
            const int ch = src.play_sfx(kPingSoundAttack, 0.75f, 200, false, 0);
            ASSERT_GE(ch, 0);
            (void)src.render_frames(1024u);
            ASSERT_TRUE(src.is_channel_active(ch));

            AudioMixer dst(std::move(src));
            ASSERT_EQ(src.active_channel_count(), 0u);
            ASSERT_TRUE(dst.is_channel_active(ch));
            const std::vector<int16_t> after_move = dst.render_frames(2048u);
            int32_t peak_after_move = 0;
            for (int16_t s : after_move) {
                peak_after_move = std::max(peak_after_move, std::abs(static_cast<int32_t>(s)));
            }
            ASSERT_GT(peak_after_move, 2000);

            AudioMixer assigned;
            assigned.set_headless_mode(true);
            assigned = std::move(dst);
            ASSERT_EQ(dst.active_channel_count(), 0u);
            ASSERT_TRUE(assigned.is_channel_active(ch));
            const std::vector<int16_t> after_assign = assigned.render_frames(2048u);
            int32_t peak_after_assign = 0;
            for (int16_t s : after_assign) {
                peak_after_assign = std::max(peak_after_assign, std::abs(static_cast<int32_t>(s)));
            }
            ASSERT_GT(peak_after_assign, 1000);
        }
    } TEST_END();

    TEST_CASE("4.0b Procedural Rain & Snow Storm Stereo Ambience, Weather Volume, Thunder & CLI Preset Parsing") {
        // 1. CLI & Renderer ambience/lighting preset parsing for all 7 presets including "storm" & "snow"
        ASSERT_EQ(render3d::kLightingPresetCount, 7u);
        render3d::LightingPreset parsed = render3d::LightingPreset::Day;
        ASSERT_TRUE(Renderer::parse_lighting_preset("storm", parsed));
        ASSERT_EQ(parsed, render3d::LightingPreset::Storm);
        ASSERT_TRUE(Renderer::parse_lighting_preset("STORM", parsed));
        ASSERT_EQ(parsed, render3d::LightingPreset::Storm);
        ASSERT_TRUE(Renderer::parse_lighting_preset("snow", parsed));
        ASSERT_EQ(parsed, render3d::LightingPreset::Snow);
        ASSERT_TRUE(Renderer::parse_lighting_preset("winter", parsed));
        ASSERT_EQ(parsed, render3d::LightingPreset::Snow);
        ASSERT_TRUE(Renderer::parse_lighting_preset("snowstorm", parsed));
        ASSERT_EQ(parsed, render3d::LightingPreset::Snow);
        ASSERT_TRUE(Renderer::parse_lighting_preset("snow_storm", parsed));
        ASSERT_EQ(parsed, render3d::LightingPreset::Snow);
        ASSERT_FALSE(Renderer::parse_lighting_preset("tornado", parsed));
        ASSERT_EQ(std::string(Renderer::lighting_preset_id(render3d::LightingPreset::Storm)), "storm");
        ASSERT_EQ(std::string(Renderer::lighting_preset_label(render3d::LightingPreset::Storm)), "Rain Storm");
        ASSERT_EQ(std::string(Renderer::lighting_preset_id(render3d::LightingPreset::Snow)), "snow");
        ASSERT_EQ(std::string(Renderer::lighting_preset_label(render3d::LightingPreset::Snow)), "Snow Storm");

        char a0[] = "ants", a1[] = "--lighting", a2[] = "storm", a3[] = "STORM", a4[] = "blizzard";
        char a5[] = "--ambience", a6[] = "snow", a7[] = "winter";
        char* argv_ok[] = {a0, a1, a2};
        const ApplicationConfig cfg_ok = Application::parse_arguments(3, argv_ok);
        ASSERT_TRUE(cfg_ok.startup_error.empty());
        ASSERT_EQ(cfg_ok.lighting_preset, "storm");
        char* argv_uc[] = {a0, a1, a3};
        const ApplicationConfig cfg_uc = Application::parse_arguments(3, argv_uc);
        ASSERT_TRUE(cfg_uc.startup_error.empty());
        ASSERT_EQ(cfg_uc.lighting_preset, "storm");
        char* argv_snow[] = {a0, a1, a6};
        const ApplicationConfig cfg_snow = Application::parse_arguments(3, argv_snow);
        ASSERT_TRUE(cfg_snow.startup_error.empty());
        ASSERT_EQ(cfg_snow.lighting_preset, "snow");
        char* argv_amb[] = {a0, a5, a7};
        const ApplicationConfig cfg_amb = Application::parse_arguments(3, argv_amb);
        ASSERT_TRUE(cfg_amb.startup_error.empty());
        ASSERT_EQ(cfg_amb.lighting_preset, "snow");
        char* argv_bad[] = {a0, a1, a4};
        const ApplicationConfig cfg_bad = Application::parse_arguments(3, argv_bad);
        ASSERT_FALSE(cfg_bad.startup_error.empty());
        ASSERT_TRUE(cfg_bad.startup_error.find("storm") != std::string::npos);
        ASSERT_TRUE(cfg_bad.startup_error.find("snow") != std::string::npos);

        // 2. AudioMixer procedural stereo rain bed & distant thunder (zero CHD assets, zero SFX channel slots)
        AudioMixer mixer;
        mixer.set_headless_mode(true);
        ASSERT_EQ(mixer.weather_volume(), 50);
        mixer.set_weather_volume(100);
        ASSERT_EQ(mixer.weather_volume(), 100);
        ASSERT_FALSE(mixer.storm_ambience_enabled());
        ASSERT_FALSE(mixer.snow_ambience_enabled());
        for (int16_t s : mixer.render_frames(512u)) ASSERT_EQ(s, 0);

        mixer.set_storm_ambience(true);
        ASSERT_TRUE(mixer.storm_ambience_enabled());
        ASSERT_EQ(mixer.active_channel_count(), 0u);
        const std::vector<int16_t> onset = mixer.render_frames(29400u);  // ~0.67 s fade-in
        ASSERT_LT(std::abs(static_cast<int32_t>(onset[0])), 64);         // click-free zero onset
        ASSERT_LT(std::abs(static_cast<int32_t>(onset[1])), 64);

        auto measure = [&](size_t frames, double& rms_out, int32_t& peak_out, size_t& diff_lr_out) {
            const std::vector<int16_t> pcm = mixer.render_frames(frames);
            double sum_sq = 0.0;
            peak_out = 0;
            diff_lr_out = 0u;
            for (size_t i = 0; i < frames; ++i) {
                const int32_t l = pcm[i * 2u], r = pcm[i * 2u + 1u];
                peak_out = std::max(peak_out, std::max(std::abs(l), std::abs(r)));
                sum_sq += static_cast<double>(l) * l + static_cast<double>(r) * r;
                if (l != r) ++diff_lr_out;
            }
            rms_out = std::sqrt(sum_sq / static_cast<double>(frames * 2u));
        };

        double rain_rms = 0.0; int32_t rain_peak = 0; size_t rain_diff_lr = 0u;
        measure(16384u, rain_rms, rain_peak, rain_diff_lr);
        ASSERT_GT(rain_rms, 120.0);
        ASSERT_LT(rain_peak, 24000);
        ASSERT_GT(rain_diff_lr, 14000u);  // decorrelated stereo rain field
        ASSERT_EQ(mixer.active_channel_count(), 0u);

        mixer.trigger_storm_thunder(0.95f);
        double th_rms = 0.0; int32_t th_peak = 0; size_t th_diff_lr = 0u;
        measure(44100u, th_rms, th_peak, th_diff_lr);
        ASSERT_GT(th_rms, rain_rms * 1.15);
        ASSERT_GT(th_peak, rain_peak);
        ASSERT_LT(th_peak, 30000);

        // Weather volume is completely independent from Sound effects volume (SFX = 0 keeps rain audible!)
        mixer.set_sound_volume(0);
        (void)mixer.render_frames(1024u);
        double sfx0_rms = 0.0; int32_t sfx0_peak = 0; size_t sfx0_diff = 0u;
        measure(8192u, sfx0_rms, sfx0_peak, sfx0_diff);
        ASSERT_GT(sfx0_rms, 100.0);
        mixer.set_sound_volume(100);

        // Weather volume 0 mutes rain & thunder completely; intermediate volume attenuates smoothly
        mixer.set_weather_volume(50);
        ASSERT_EQ(mixer.weather_volume(), 50);
        (void)mixer.render_frames(2048u);
        double half_rms = 0.0; int32_t half_peak = 0; size_t half_diff = 0u;
        measure(8192u, half_rms, half_peak, half_diff);
        ASSERT_GT(half_rms, 15.0);
        ASSERT_LT(half_rms, rain_rms * 0.55);

        mixer.set_weather_volume(0);
        ASSERT_EQ(mixer.weather_volume(), 0);
        (void)mixer.render_frames(1024u);  // allow weather gain smoothing ramp to reach 0
        for (int16_t s : mixer.render_frames(512u)) ASSERT_EQ(s, 0);
        mixer.set_weather_volume(100);
        (void)mixer.render_frames(1024u);

        // Strictly obeys Master / Mute output gain, and smooth fade-out on disable
        mixer.set_output_gain(0.0f);
        (void)mixer.render_frames(1024u);  // allow output-gain smoothing ramp to reach 0
        for (int16_t s : mixer.render_frames(512u)) ASSERT_EQ(s, 0);
        mixer.set_output_gain(1.0f);
        mixer.set_storm_ambience(false);
        ASSERT_FALSE(mixer.storm_ambience_enabled());
        (void)mixer.render_frames(35000u);  // > 0.60 s fade-out
        for (int16_t s : mixer.render_frames(512u)) ASSERT_EQ(s, 0);

        // 3. Procedural Snow Storm winter wind stereo ambience (click-free, independent of SFX, obeys weather & master)
        mixer.set_snow_ambience(true);
        ASSERT_TRUE(mixer.snow_ambience_enabled());
        ASSERT_EQ(mixer.active_channel_count(), 0u);
        const std::vector<int16_t> snow_onset = mixer.render_frames(29400u);  // ~0.67 s fade-in
        ASSERT_LT(std::abs(static_cast<int32_t>(snow_onset[0])), 64);
        ASSERT_LT(std::abs(static_cast<int32_t>(snow_onset[1])), 64);

        double snow_rms = 0.0; int32_t snow_peak = 0; size_t snow_diff_lr = 0u;
        measure(16384u, snow_rms, snow_peak, snow_diff_lr);
        ASSERT_GT(snow_rms, 40.0);
        ASSERT_LT(snow_peak, 20000);
        ASSERT_GT(snow_diff_lr, 12000u);  // stereo whistling breeze
        ASSERT_EQ(mixer.active_channel_count(), 0u);

        // SFX = 0 keeps snow wind audible; weather_volume = 0 silences snow wind; Master/Mute = 0 silences snow wind
        mixer.set_sound_volume(0);
        (void)mixer.render_frames(1024u);
        double snow_sfx0_rms = 0.0; int32_t snow_sfx0_peak = 0; size_t snow_sfx0_diff = 0u;
        measure(8192u, snow_sfx0_rms, snow_sfx0_peak, snow_sfx0_diff);
        ASSERT_GT(snow_sfx0_rms, 30.0);
        mixer.set_sound_volume(100);

        mixer.set_weather_volume(0);
        (void)mixer.render_frames(1024u);
        for (int16_t s : mixer.render_frames(512u)) ASSERT_EQ(s, 0);
        mixer.set_weather_volume(100);
        (void)mixer.render_frames(1024u);

        mixer.set_output_gain(0.0f);
        (void)mixer.render_frames(1024u);
        for (int16_t s : mixer.render_frames(512u)) ASSERT_EQ(s, 0);
        mixer.set_output_gain(1.0f);

        mixer.set_snow_ambience(false);
        ASSERT_FALSE(mixer.snow_ambience_enabled());
        (void)mixer.render_frames(35000u);  // > 0.60 s fade-out
        for (int16_t s : mixer.render_frames(512u)) ASSERT_EQ(s, 0);
    } TEST_END();

    TEST_CASE("4.0c Procedural 5-Preset Backyard Nature Ambience & Live 3D Application Routing") {
        // 1. Default state & out-of-range sanitization
        {
            AudioMixer probe;
            probe.set_headless_mode(true);
            ASSERT_EQ(probe.nature_ambience(), NatureAmbience::None);
            for (int16_t s : probe.render_frames(512u)) ASSERT_EQ(s, 0);
            probe.set_nature_ambience(static_cast<NatureAmbience>(99));
            ASSERT_EQ(probe.nature_ambience(), NatureAmbience::None);
            for (int16_t s : probe.render_frames(512u)) ASSERT_EQ(s, 0);
        }

        // 2. All 5 NatureAmbience modes: click-free onset, finite non-clipping decorrelated stereo,
        //    independent of SFX volume, exact mute on weather_volume==0 & Master/Mute==0, smooth fade-out,
        //    and pairwise distinct soundscapes.
        constexpr std::array<NatureAmbience, 5> kModes = {
            NatureAmbience::Day,
            NatureAmbience::Sunset,
            NatureAmbience::Night,
            NatureAmbience::Twilight,
            NatureAmbience::Overcast,
        };
        std::array<std::vector<int16_t>, 5> steady_buffers{};

        auto analyze_pcm = [](const std::vector<int16_t>& pcm, double& rms_out, int32_t& peak_out, int32_t& max_step_out, size_t& diff_lr_out) {
            const size_t frames = pcm.size() / 2u;
            double sum_sq = 0.0;
            peak_out = 0;
            max_step_out = 0;
            diff_lr_out = 0u;
            int32_t prev_l = 0;
            int32_t prev_r = 0;
            for (size_t i = 0; i < frames; ++i) {
                const int32_t l = pcm[i * 2u + 0u];
                const int32_t r = pcm[i * 2u + 1u];
                peak_out = std::max(peak_out, std::max(std::abs(l), std::abs(r)));
                if (i > 0u) {
                    max_step_out = std::max(max_step_out, std::max(std::abs(l - prev_l), std::abs(r - prev_r)));
                }
                prev_l = l;
                prev_r = r;
                sum_sq += static_cast<double>(l) * l + static_cast<double>(r) * r;
                if (l != r) ++diff_lr_out;
            }
            rms_out = (frames > 0u) ? std::sqrt(sum_sq / static_cast<double>(frames * 2u)) : 0.0;
        };

        for (size_t idx = 0u; idx < kModes.size(); ++idx) {
            const NatureAmbience mode = kModes[idx];
            AudioMixer mixer;
            mixer.set_headless_mode(true);
            ASSERT_EQ(mixer.weather_volume(), 50);
            mixer.set_weather_volume(100);
            ASSERT_EQ(mixer.nature_ambience(), NatureAmbience::None);

            mixer.set_nature_ambience(mode);
            ASSERT_EQ(mixer.nature_ambience(), mode);
            ASSERT_EQ(mixer.active_channel_count(), 0u);

            // Click-free 0.60 s fade-in (~0.67 s rendered)
            const std::vector<int16_t> onset = mixer.render_frames(29400u);
            ASSERT_LT(std::abs(static_cast<int32_t>(onset[0])), 64);
            ASSERT_LT(std::abs(static_cast<int32_t>(onset[1])), 64);
            double onset_rms = 0.0;
            int32_t onset_peak = 0;
            int32_t onset_step = 0;
            size_t onset_diff = 0u;
            analyze_pcm(onset, onset_rms, onset_peak, onset_step, onset_diff);
            ASSERT_TRUE(std::isfinite(onset_rms));
            ASSERT_LT(onset_peak, 18000);
            ASSERT_LT(onset_step, 6000);

            // Steady-state 1.0 s stereo window (total ~1.67 s: breeze + early chirps/crickets/cicadas)
            steady_buffers[idx] = mixer.render_frames(44100u);
            double rms = 0.0;
            int32_t peak = 0;
            int32_t max_step = 0;
            size_t diff_lr = 0u;
            analyze_pcm(steady_buffers[idx], rms, peak, max_step, diff_lr);
            ASSERT_TRUE(std::isfinite(rms));
            ASSERT_GT(rms, 5.0);
            ASSERT_GT(peak, 20);
            ASSERT_LT(peak, 18000);        // subtle headroom, zero clipping
            ASSERT_LT(max_step, 6000);     // no glitches or discontinuities
            ASSERT_GT(diff_lr, 15000u);    // decorrelated stereo soundscape
            ASSERT_EQ(mixer.active_channel_count(), 0u);

            // Independent of SFX volume (sound_volume == 0 leaves nature ambience audible)
            mixer.set_sound_volume(0);
            (void)mixer.render_frames(1024u);
            double sfx0_rms = 0.0;
            int32_t sfx0_peak = 0;
            int32_t sfx0_step = 0;
            size_t sfx0_diff = 0u;
            analyze_pcm(mixer.render_frames(8192u), sfx0_rms, sfx0_peak, sfx0_step, sfx0_diff);
            ASSERT_GT(sfx0_rms, 5.0);
            ASSERT_GT(sfx0_peak, 15);
            mixer.set_sound_volume(100);

            // Ambient sound slider at 0 (weather_volume == 0) completely mutes every nature mode
            mixer.set_weather_volume(0);
            ASSERT_EQ(mixer.weather_volume(), 0);
            (void)mixer.render_frames(1024u);  // allow gain smoothing ramp to reach 0
            for (int16_t s : mixer.render_frames(512u)) ASSERT_EQ(s, 0);
            mixer.set_weather_volume(100);
            (void)mixer.render_frames(1024u);

            // Master volume / Mute (set_output_gain(0.0f)) silences nature ambience
            mixer.set_output_gain(0.0f);
            (void)mixer.render_frames(1024u);  // allow output-gain smoothing ramp to reach 0
            for (int16_t s : mixer.render_frames(512u)) ASSERT_EQ(s, 0);
            mixer.set_output_gain(1.0f);
            (void)mixer.render_frames(1024u);

            // Clean fade-out on disable without spikes, reaching exact silence
            mixer.set_nature_ambience(NatureAmbience::None);
            ASSERT_EQ(mixer.nature_ambience(), NatureAmbience::None);
            const std::vector<int16_t> fade = mixer.render_frames(35000u);  // > 0.60 s fade-out
            double fade_rms = 0.0;
            int32_t fade_peak = 0;
            int32_t fade_step = 0;
            size_t fade_diff = 0u;
            analyze_pcm(fade, fade_rms, fade_peak, fade_step, fade_diff);
            ASSERT_TRUE(std::isfinite(fade_rms));
            ASSERT_LT(fade_peak, 18000);
            ASSERT_LT(fade_step, 6000);
            for (int16_t s : mixer.render_frames(512u)) ASSERT_EQ(s, 0);
        }

        // All 5 nature modes must produce mutually distinct stereo waveforms
        for (size_t a = 0u; a < kModes.size(); ++a) {
            for (size_t b = a + 1u; b < kModes.size(); ++b) {
                const auto& va = steady_buffers[a];
                const auto& vb = steady_buffers[b];
                ASSERT_EQ(va.size(), vb.size());
                size_t diff_samples = 0u;
                int32_t max_diff = 0;
                for (size_t i = 0u; i < va.size(); ++i) {
                    const int32_t d = std::abs(static_cast<int32_t>(va[i]) - static_cast<int32_t>(vb[i]));
                    if (d > 4) ++diff_samples;
                    if (d > max_diff) max_diff = d;
                }
                ASSERT_GT(diff_samples, 15000u);
                ASSERT_GT(max_diff, 15);
            }
        }

        // Smooth crossfades between nature modes never clip or spike and settle to exact silence on None
        {
            AudioMixer xfade;
            xfade.set_headless_mode(true);
            ASSERT_EQ(xfade.weather_volume(), 50);
            xfade.set_weather_volume(100);
            for (const NatureAmbience mode : kModes) {
                xfade.set_nature_ambience(mode);
                const std::vector<int16_t> seg = xfade.render_frames(16384u);
                double rms = 0.0;
                int32_t peak = 0;
                int32_t max_step = 0;
                size_t diff_lr = 0u;
                analyze_pcm(seg, rms, peak, max_step, diff_lr);
                ASSERT_TRUE(std::isfinite(rms));
                ASSERT_GT(rms, 3.0);
                ASSERT_LT(peak, 18000);
                ASSERT_LT(max_step, 6000);
            }
            xfade.set_nature_ambience(NatureAmbience::None);
            (void)xfade.render_frames(35000u);
            for (int16_t s : xfade.render_frames(512u)) ASSERT_EQ(s, 0);
        }

        // 3. Live 3D Application routes all 7 LightingPresets during gameplay and silences on pause/scorecard/Start Menu
        {
            const char* prev_audio = std::getenv("SDL_AUDIO_DRIVER");
            const std::string saved_audio = (prev_audio != nullptr) ? std::string(prev_audio) : std::string();
            const bool had_audio = (prev_audio != nullptr);
            SDL_setenv_unsafe("SDL_AUDIO_DRIVER", "dummy", 1);

            const std::filesystem::path tmp_ini = temp_path_of_this_run("ants_nature_ambience_3d").replace_extension(".ini");
            std::error_code ec;
            std::filesystem::remove(tmp_ini, ec);

            ApplicationConfig cfg;
            cfg.headless = false;
            cfg.gl_backend = true;
            cfg.start_menu = true;
            cfg.start_in_map_select = true;
            cfg.skip_intro = true;
            cfg.fullscreen = false;
            cfg.has_window_size = true;
            cfg.window_w = 640;
            cfg.window_h = 360;
            cfg.lan_port = 0;
            cfg.settings_path = tmp_ini.string();
            cfg.anim_meta_path = std::string(ANTS_SOURCE_DIR) + "/assets/metadata/anim_meta.bin";
            cfg.maps_dir = std::string(ORIGINAL_ASSETS_DIR) + "/Maps";
            cfg.default_map_path = std::string(ORIGINAL_ASSETS_DIR) + "/Maps/TREASURE.LVL";

            const char* vd = std::getenv("SDL_VIDEO_DRIVER");
            const bool dummy_video = (vd != nullptr && std::string(vd) == "dummy");
            if (dummy_video) {
                std::cout << "(skipped under SDL_VIDEO_DRIVER=dummy) ";
                return;
            }
            Application app;
            ASSERT_TRUE(app.init(cfg));
            ASSERT_TRUE(app.renderer().is_view_3d_active());

            if (app.renderer().is_view_3d_active()) {
                // Start Menu must have all ambience off
                ASSERT_EQ(app.state(), AppState::StartMenu);
                app.run_frame_with_delta(0.016f);
                ASSERT_EQ(app.audio_mixer().nature_ambience(), NatureAmbience::None);
                ASSERT_FALSE(app.audio_mixer().storm_ambience_enabled());
                ASSERT_FALSE(app.audio_mixer().snow_ambience_enabled());

                // Enter active 3D gameplay
                ASSERT_TRUE(app.start_game(cfg.default_map_path));
                ASSERT_EQ(app.state(), AppState::Playing);

                // Every non-storm preset maps to its matching NatureAmbience (with storm & snow off)
                const std::array<std::pair<render3d::LightingPreset, NatureAmbience>, 5> kMap = {{
                    {render3d::LightingPreset::Day,      NatureAmbience::Day},
                    {render3d::LightingPreset::Sunset,   NatureAmbience::Sunset},
                    {render3d::LightingPreset::Night,    NatureAmbience::Night},
                    {render3d::LightingPreset::Twilight, NatureAmbience::Twilight},
                    {render3d::LightingPreset::Overcast, NatureAmbience::Overcast},
                }};
                for (const auto& entry : kMap) {
                    app.renderer().set_lighting_preset_3d(entry.first);
                    app.run_frame_with_delta(0.016f);
                    ASSERT_EQ(app.audio_mixer().nature_ambience(), entry.second);
                    ASSERT_FALSE(app.audio_mixer().storm_ambience_enabled());
                    ASSERT_FALSE(app.audio_mixer().snow_ambience_enabled());
                }

                // Storm and Snow presets turn nature ambience off and activate their respective weather audio
                app.renderer().set_lighting_preset_3d(render3d::LightingPreset::Storm);
                app.run_frame_with_delta(0.016f);
                ASSERT_TRUE(app.audio_mixer().storm_ambience_enabled());
                ASSERT_FALSE(app.audio_mixer().snow_ambience_enabled());
                ASSERT_EQ(app.audio_mixer().nature_ambience(), NatureAmbience::None);

                app.renderer().set_lighting_preset_3d(render3d::LightingPreset::Snow);
                app.run_frame_with_delta(0.016f);
                ASSERT_FALSE(app.audio_mixer().storm_ambience_enabled());
                ASSERT_TRUE(app.audio_mixer().snow_ambience_enabled());
                ASSERT_EQ(app.audio_mixer().nature_ambience(), NatureAmbience::None);

                // Back to Day, then verify Pause turns ambience off and Unpause restores it
                app.renderer().set_lighting_preset_3d(render3d::LightingPreset::Day);
                app.run_frame_with_delta(0.016f);
                ASSERT_EQ(app.audio_mixer().nature_ambience(), NatureAmbience::Day);

                SDL_WindowEvent pause_ev{};
                pause_ev.type = SDL_EVENT_WINDOW_MINIMIZED;
                app.handle_window_event(pause_ev);
                app.run_frame_with_delta(0.016f);
                ASSERT_EQ(app.audio_mixer().nature_ambience(), NatureAmbience::None);

                SDL_WindowEvent resume_ev{};
                resume_ev.type = SDL_EVENT_WINDOW_RESTORED;
                app.handle_window_event(resume_ev);
                app.run_frame_with_delta(0.016f);
                ASSERT_EQ(app.audio_mixer().nature_ambience(), NatureAmbience::Day);

                // Scorecard turns ambience off, hiding scorecard restores it
                app.scorecard().show(app.sim().get_world_state().match_result, 0);
                app.run_frame_with_delta(0.016f);
                ASSERT_EQ(app.audio_mixer().nature_ambience(), NatureAmbience::None);

                app.scorecard().hide();
                app.run_frame_with_delta(0.016f);
                ASSERT_EQ(app.audio_mixer().nature_ambience(), NatureAmbience::Day);

                // Returning to Start Menu turns ambience off
                app.back_to_hub();
                ASSERT_EQ(app.state(), AppState::StartMenu);
                app.run_frame_with_delta(0.016f);
                ASSERT_EQ(app.audio_mixer().nature_ambience(), NatureAmbience::None);
            }

            app.shutdown();
            ASSERT_EQ(app.audio_mixer().nature_ambience(), NatureAmbience::None);
            std::filesystem::remove(tmp_ini, ec);
            if (had_audio) {
                SDL_setenv_unsafe("SDL_AUDIO_DRIVER", saved_audio.c_str(), 1);
            } else {
#if !defined(_WIN32)
                unsetenv("SDL_AUDIO_DRIVER");
#endif
            }
        }
    } TEST_END();

    const std::string sfx_dir = std::string(ANTS_SOURCE_DIR) + "/assets/audio/sfx";
    if (!std::filesystem::is_directory(sfx_dir)) {
        std::cout << "  SKIPPED: assets/audio/sfx not found at " << sfx_dir << "\n";
        return;
    }

    TEST_CASE("4.1 32-Channel Saturation Allocation") {
        AudioMixer mixer;
        mixer.set_headless_mode(true);
        mixer.init_from_directory(sfx_dir);

        ASSERT_EQ(mixer.active_channel_count(), 0u);

        // Allocate 32 sounds
        for (uint32_t i = 0; i < 32; ++i) {
            int ch = mixer.play_sfx(0, 1.0f, 10, false);
            ASSERT_GE(ch, 0);
        }
        ASSERT_EQ(mixer.active_channel_count(), 32u);
    } TEST_END();

    TEST_CASE("4.2 Priority Channel Preemption (Sound 58 Preemption)") {
        AudioMixer mixer;
        mixer.set_headless_mode(true);
        mixer.init_from_directory(sfx_dir);

        // Fill all 32 channels with priority 10
        for (uint32_t i = 0; i < 32; ++i) {
            mixer.play_sfx(0, 1.0f, 10, false);
        }
        ASSERT_EQ(mixer.active_channel_count(), 32u);

        // Play lower priority sound (priority 5) -> should be dropped (-1)
        int dropped = mixer.play_sfx(4, 1.0f, 5, false);
        ASSERT_EQ(dropped, -1);
        ASSERT_EQ(mixer.active_channel_count(), 32u);

        // Play critical alarm siren Sound 58 (priority 200) -> must preempt a channel
        int preempted = mixer.play_sfx(58, 1.0f, 200, false);
        ASSERT_GE(preempted, 0);
        ASSERT_LT(preempted, 32);
        ASSERT_TRUE(mixer.is_channel_active(preempted));
    } TEST_END();

    TEST_CASE("4.3 The Sound Law Of The Original: Chebyshev Percent Over 2500 px, Pan On The Far Channel Only, DirectSound Hundredths Of A dB (0x102e8e4, 0x102d803)") {
        // the integer arithmetic of the binary
        ASSERT_EQ(AudioMixer::distance_percent(0, 0), 100);
        ASSERT_EQ(AudioMixer::distance_percent(50, 0), 98);
        ASSERT_EQ(AudioMixer::distance_percent(221, 0), 92);                       // trunc(22100 / 2500) = 8
        ASSERT_EQ(AudioMixer::distance_percent(300, 400), 84);                     // Chebyshev: the larger of the two distances
        ASSERT_EQ(AudioMixer::distance_percent(0, -1000), 60);
        ASSERT_EQ(AudioMixer::distance_percent(800, 0), 68);
        ASSERT_EQ(AudioMixer::distance_percent(2500, 2500), 0);
        ASSERT_EQ(AudioMixer::pan_centibels(0), 0);
        ASSERT_EQ(AudioMixer::pan_centibels(50), 50);                              // 25 per step of 25 px
        ASSERT_EQ(AudioMixer::pan_centibels(221), 200);
        ASSERT_EQ(AudioMixer::pan_centibels(-221), -200);
        ASSERT_EQ(AudioMixer::pan_centibels(2500), 2500);
        ASSERT_EQ(AudioMixer::attenuation_centibels(100, 100), 0);
        ASSERT_EQ(AudioMixer::attenuation_centibels(100, 92), -200);
        ASSERT_EQ(AudioMixer::attenuation_centibels(100, 0), -2500);
        ASSERT_EQ(AudioMixer::attenuation_centibels(50, 100), -1250);              // the option at 50: -12.5 dB for every sound, positional or not
        ASSERT_EQ(AudioMixer::attenuation_centibels(75, 100), -625);
        ASSERT_EQ(AudioMixer::attenuation_centibels(1, 100), -2475);
        ASSERT_EQ(AudioMixer::attenuation_centibels(0, 100), -10000);              // muted
        ASSERT_NEAR(AudioMixer::gain_from_centibels(-200), 0.7943f, 0.0005f);
        ASSERT_NEAR(AudioMixer::gain_from_centibels(-2500), 0.0562f, 0.0005f);
        ASSERT_EQ(AudioMixer::gain_from_centibels(-10000), 0.0f);

        AudioMixer mixer;
        mixer.set_headless_mode(true);
        mixer.init_from_directory(sfx_dir);
        mixer.set_listener_position(500, 500);
        float vl = 0.0f, vr = 0.0f;

        mixer.calculate_spatial_pan(500, 500, 1.0f, vl, vr);                       // centre: no attenuation, no pan
        ASSERT_NEAR(vl, 1.0f, 0.001f);
        ASSERT_NEAR(vr, 1.0f, 0.001f);
        mixer.calculate_spatial_pan(721, 500, 1.0f, vl, vr);                       // 221 px to the right: -2 dB for both channels, the LEFT channel another -2 dB
        ASSERT_NEAR(vr, 0.794f, 0.001f);
        ASSERT_NEAR(vl, 0.631f, 0.001f);
        mixer.calculate_spatial_pan(279, 500, 1.0f, vl, vr);                       // the mirror image: the RIGHT channel is the far one
        ASSERT_NEAR(vl, 0.794f, 0.001f);
        ASSERT_NEAR(vr, 0.631f, 0.001f);
        mixer.calculate_spatial_pan(900, 500, 1.0f, vl, vr);                       // 400 px: -4 dB, far channel -8 dB
        ASSERT_NEAR(vr, 0.631f, 0.001f);
        ASSERT_NEAR(vl, 0.398f, 0.001f);
        mixer.calculate_spatial_pan(500, 1500, 1.0f, vl, vr);                      // 1000 px straight below: -10 dB, no pan: nothing is culled inside the map
        ASSERT_NEAR(vl, 0.316f, 0.001f);
        ASSERT_NEAR(vr, 0.316f, 0.001f);
        mixer.calculate_spatial_pan(1300, 500, 1.0f, vl, vr);                      // 800 px: -8 dB (the old law was silent here)
        ASSERT_NEAR(vr, 0.398f, 0.001f);
        ASSERT_NEAR(vl, 0.158f, 0.001f);
        mixer.calculate_spatial_pan(2500 + 500, 500, 1.0f, vl, vr);                // the edge of the radius: -25 dB, far channel -50 dB
        ASSERT_NEAR(vr, 0.0562f, 0.0005f);
        ASSERT_NEAR(vl, 0.0032f, 0.0005f);
    } TEST_END();

    TEST_CASE("4.3b The Sound Volume Option Enters Every Sound And Follows The Playing Ones; Positional Sounds Follow The Moving View (FUN_0102f777)") {
        AudioMixer mixer;
        mixer.set_headless_mode(true);
        mixer.init_from_directory(sfx_dir);
        mixer.set_listener_position(500, 500);
        ASSERT_EQ(mixer.sound_volume(), 100);

        const int cue = mixer.play_sfx(SoundID::AntStop, 1.0f, 10, false);         // a cue: plain volume, only the option applies
        const int hit = mixer.play_spatial(SoundID::BombDetonate, 721, 500, 10);   // 221 px to the right of the view centre
        ASSERT_GE(cue, 0);
        ASSERT_GE(hit, 0);
        float l = 0.0f, r = 0.0f;
        ASSERT_TRUE(mixer.channel_volumes(cue, l, r));
        ASSERT_NEAR(l, 1.0f, 0.001f);
        ASSERT_NEAR(r, 1.0f, 0.001f);
        ASSERT_TRUE(mixer.channel_volumes(hit, l, r));
        ASSERT_NEAR(l, 0.631f, 0.001f);
        ASSERT_NEAR(r, 0.794f, 0.001f);

        mixer.set_sfx_volume(0.5f);                                                // the slider at 50: -12.5 dB for everything that plays, now
        ASSERT_EQ(mixer.sound_volume(), 50);
        ASSERT_TRUE(mixer.channel_volumes(cue, l, r));
        ASSERT_NEAR(l, 0.237f, 0.001f);
        ASSERT_NEAR(r, 0.237f, 0.001f);
        ASSERT_TRUE(mixer.channel_volumes(hit, l, r));                             // 25 * (50 * 92 / 100 - 100) = -1350: 0.211; the far channel another -2 dB
        ASSERT_NEAR(r, 0.2113f, 0.001f);
        ASSERT_NEAR(l, 0.1679f, 0.001f);

        mixer.set_listener_position(721, 500);                                     // the view moves: the source is at its centre
        ASSERT_TRUE(mixer.channel_volumes(hit, l, r));
        ASSERT_NEAR(l, 0.237f, 0.001f);
        ASSERT_NEAR(r, 0.237f, 0.001f);

        mixer.set_sfx_volume(0.0f);                                                // 0: muted, and nothing new occupies a channel
        ASSERT_TRUE(mixer.channel_volumes(cue, l, r));
        ASSERT_EQ(l, 0.0f);
        ASSERT_EQ(mixer.play_spatial(SoundID::BombDetonate, 721, 500, 10), -1);
    } TEST_END();

    TEST_CASE("4.3c Tracked Sounds: A Stop Event Cuts The Sounds Of Its Owner And Only Those (FUN_0102bdab)") {
        AudioMixer mixer;
        mixer.set_headless_mode(true);
        mixer.init_from_directory(sfx_dir);
        mixer.set_listener_position(400, 400);
        AudioEvent a{SoundID::MeleeAttack, 400, 400, 1, 255};
        a.owner = 7;
        AudioEvent a2{SoundID::FoodHarvest, 400, 410, 1, 255};                   // a second sound of the same sprite (the duplicates of a clip are all tracked)
        a2.owner = 7;
        AudioEvent b{SoundID::MeleeAttack, 420, 400, 1, 255};
        b.owner = 8;
        AudioEvent cue{SoundID::AntStop, 0, 0, 1, 255};                          // a cue: nobody owns it
        mixer.ingest_simulation_events({a, a2, b, cue}, 0);
        ASSERT_EQ(mixer.active_channel_count(), 4u);

        AudioEvent stop;
        stop.sound_id = 0xFFFFFFFFu;
        stop.owner = 7;
        stop.stop = true;
        mixer.ingest_simulation_events({stop}, 0);
        ASSERT_EQ(mixer.active_channel_count(), 2u);                             // the sprite 7's two sounds are cut, the sprite 8's and the cue play on
        mixer.ingest_simulation_events({stop}, 0);                               // nothing of it plays any more: nothing changes
        ASSERT_EQ(mixer.active_channel_count(), 2u);
        stop.owner = 0;
        mixer.ingest_simulation_events({stop}, 0);                               // owner 0 is nobody
        ASSERT_EQ(mixer.active_channel_count(), 2u);
        // events in order: a sound that is started and stopped within one tick does not play; a sound after a stop does
        AudioEvent again = a;
        stop.owner = 7;
        mixer.ingest_simulation_events({a, stop, again}, 0);
        ASSERT_EQ(mixer.active_channel_count(), 3u);
        mixer.stop_owner(8);
        ASSERT_EQ(mixer.active_channel_count(), 2u);
    } TEST_END();

    TEST_CASE("4.4 Ingestion of Simulation Audio Events & Targeted Filtering") {
        AudioMixer mixer;
        mixer.set_headless_mode(true);
        mixer.init_from_directory(sfx_dir);

        std::vector<AudioEvent> events;
        // Broadcast sound: VictoryFanfare
        events.push_back(AudioEvent{SoundID::VictoryFanfare, 0, 0, 2, 255});
        // Targeted alarm: targeted to victim player 1
        events.push_back(AudioEvent{SoundID::BaseAlarmSiren, 100, 100, 2, 1});

        // Player 0 (not the victim) should only receive the broadcast sound
        mixer.ingest_simulation_events(events, 0);
        ASSERT_EQ(mixer.active_channel_count(), 1u);
        mixer.stop_all();

        // Player 1 (the victim) should receive both sounds
        mixer.ingest_simulation_events(events, 1);
        ASSERT_EQ(mixer.active_channel_count(), 2u);
    } TEST_END();

    TEST_CASE("4.4b Ant Can't-Go Volume & Per-Unit Repeat-Ducking (ev.owner 3.5s Sample Clock; 0 Mutes All; UI Refusal Untouched)") {
        AudioMixer mixer;
        mixer.set_headless_mode(true);
        mixer.init_from_directory(sfx_dir, 44100u);
        mixer.set_listener_position(100, 100);
        mixer.set_sound_volume(100);
        ASSERT_EQ(mixer.cant_go_volume(), 50);

        // 1. Default 50%: simultaneous cues from DIFFERENT units (owners 10, 11, 12) each play their own first cue at 1.0f
        std::vector<AudioEvent> multi;
        multi.push_back(AudioEvent{SoundID::CantGo, 100, 100, 1, 255, 10});
        multi.push_back(AudioEvent{SoundID::CantGo, 100, 100, 1, 255, 11});
        multi.push_back(AudioEvent{SoundID::CantGo, 100, 100, 1, 255, 12});
        mixer.ingest_simulation_events(multi, 0);
        ASSERT_EQ(mixer.active_channel_count(), 3u);
        float l0 = 0.0f, r0 = 0.0f, l1 = 0.0f, r1 = 0.0f, l2 = 0.0f, r2 = 0.0f;
        ASSERT_TRUE(mixer.channel_volumes(0, l0, r0));
        ASSERT_TRUE(mixer.channel_volumes(1, l1, r1));
        ASSERT_TRUE(mixer.channel_volumes(2, l2, r2));
        ASSERT_TRUE(std::abs(l0 - 1.0f) < 1e-4f && std::abs(r0 - 1.0f) < 1e-4f);
        ASSERT_TRUE(std::abs(l1 - 1.0f) < 1e-4f && std::abs(r1 - 1.0f) < 1e-4f);
        ASSERT_TRUE(std::abs(l2 - 1.0f) < 1e-4f && std::abs(r2 - 1.0f) < 1e-4f);

        // 2. 1.0s later (inside 3.5s window): SAME unit (owner 10) repeats -> ducks to 0.5f,
        //    while a DIFFERENT new unit (owner 13) plays its first cue at full 1.0f!
        mixer.render_frames(44100u);
        for (uint32_t owner : {10u, 11u, 12u}) mixer.stop_owner(owner);
        ASSERT_EQ(mixer.active_channel_count(), 0u);
        mixer.ingest_simulation_events({
            AudioEvent{SoundID::CantGo, 100, 100, 1, 255, 10},
            AudioEvent{SoundID::CantGo, 100, 100, 1, 255, 13},
        }, 0);
        ASSERT_EQ(mixer.active_channel_count(), 2u);
        ASSERT_TRUE(mixer.channel_volumes(0, l0, r0));
        ASSERT_TRUE(mixer.channel_volumes(1, l1, r1));
        ASSERT_TRUE(std::abs(l0 - 0.5f) < 1e-4f && std::abs(r0 - 0.5f) < 1e-4f);
        ASSERT_TRUE(std::abs(l1 - 1.0f) < 1e-4f && std::abs(r1 - 1.0f) < 1e-4f);
        mixer.stop_owner(10u);
        mixer.stop_owner(13u);

        // 2b. Adjusting cant_go_volume to 35% ducks another repeat from owner 10 to 0.35f immediately
        mixer.set_cant_go_volume(35);
        mixer.ingest_simulation_events({AudioEvent{SoundID::CantGo, 100, 100, 1, 255, 10}}, 0);
        ASSERT_EQ(mixer.active_channel_count(), 1u);
        ASSERT_TRUE(mixer.channel_volumes(0, l0, r0));
        ASSERT_TRUE(std::abs(l0 - 0.35f) < 1e-4f && std::abs(r0 - 0.35f) < 1e-4f);
        mixer.stop_owner(10u);
        mixer.set_cant_go_volume(50);

        // 3. After >= 3.5s quiet gap (154350 frames at 44100 Hz) for owner 10, owner 10 plays at 1.0f again
        mixer.render_frames(154350u);
        mixer.ingest_simulation_events({AudioEvent{SoundID::CantGo, 100, 100, 1, 255, 10}}, 0);
        ASSERT_EQ(mixer.active_channel_count(), 1u);
        ASSERT_TRUE(mixer.channel_volumes(0, l0, r0));
        ASSERT_TRUE(std::abs(l0 - 1.0f) < 1e-4f);
        mixer.stop_all();

        // 4. Setting cant_go_volume == 0 mutes ALL simulation ant CantGo (including 1st cue), allocates no channel,
        //    but leaves non-CantGo sim events and direct UI play_sfx(CantGo) completely untouched!
        mixer.set_cant_go_volume(0);
        mixer.ingest_simulation_events({AudioEvent{SoundID::CantGo, 100, 100, 1, 255, 201}}, 0);
        ASSERT_EQ(mixer.active_channel_count(), 0u);
        mixer.ingest_simulation_events({AudioEvent{SoundID::GeneralReady, 100, 100, 1, 255, 202}}, 0);
        ASSERT_EQ(mixer.active_channel_count(), 1u);
        mixer.stop_all();
        int ui_ch = mixer.play_sfx(SoundID::CantGo, 1.0f, 255, false, 0);
        ASSERT_TRUE(ui_ch >= 0 && mixer.active_channel_count() == 1u);
        ASSERT_TRUE(mixer.channel_volumes(ui_ch, l0, r0) && std::abs(l0 - 1.0f) < 1e-4f);
        mixer.stop_all();

        // 5. Setting cant_go_volume == 100 plays same-unit repeats at full 1.0f
        mixer.set_cant_go_volume(100);
        mixer.ingest_simulation_events({
            AudioEvent{SoundID::CantGo, 100, 100, 1, 255, 301},
            AudioEvent{SoundID::CantGo, 100, 100, 1, 255, 301}
        }, 0);
        ASSERT_EQ(mixer.active_channel_count(), 2u);
        ASSERT_TRUE(mixer.channel_volumes(1, l1, r1) && std::abs(l1 - 1.0f) < 1e-4f);
        mixer.stop_all();

        // 6. Pruning safety: > 256 distinct owners across a match still tracks and ducks cleanly
        mixer.set_cant_go_volume(40);
        for (uint32_t owner = 1000u; owner < 1270u; ++owner) {
            mixer.ingest_simulation_events({AudioEvent{SoundID::CantGo, 100, 100, 1, 255, owner}}, 0);
            mixer.stop_owner(owner);
        }
        mixer.ingest_simulation_events({
            AudioEvent{SoundID::CantGo, 100, 100, 1, 255, 2000u},
            AudioEvent{SoundID::CantGo, 100, 100, 1, 255, 2000u},
        }, 0);
        ASSERT_EQ(mixer.active_channel_count(), 2u);
        ASSERT_TRUE(mixer.channel_volumes(0, l0, r0) && std::abs(l0 - 1.0f) < 1e-4f);
        ASSERT_TRUE(mixer.channel_volumes(1, l1, r1) && std::abs(l1 - 0.4f) < 1e-4f);
    } TEST_END();

    TEST_CASE("4.5 Software PCM Mixing & Non-Zero Dynamic Waveform Output") {
        AudioMixer mixer;
        mixer.set_headless_mode(true);
        mixer.init_from_directory(sfx_dir);

        // Play bombexp.wav (Sound 4, 22050 Hz) and scoreup.wav (Sound 87, 11025 Hz)
        mixer.play_sfx(4, 0.8f, 10, false);
        mixer.play_sfx(87, 0.8f, 10, false);

        // Render 1024 frames of 44.1kHz stereo
        auto pcm = mixer.render_frames(1024);
        ASSERT_EQ(pcm.size(), 1024u * 2u);

        int non_zero_count = 0;
        int16_t max_sample = 0;
        for (int16_t s : pcm) {
            if (s != 0) ++non_zero_count;
            if (std::abs(s) > max_sample) max_sample = static_cast<int16_t>(std::abs(s));
        }

        ASSERT_GT(non_zero_count, 1000);
        ASSERT_GT(max_sample, 5000);
    } TEST_END();

    TEST_CASE("4.5b The settings menu's Master volume and Mute: one gain on the whole mix, reached by a ramp, the two volumes of the options stay, and a muted sound goes on playing") {
        const auto render = [&](AudioMixer& m, size_t frames) {
            m.play_sfx(4, 0.8f, 10, false);
            return m.render_frames(frames);
        };
        AudioMixer plain;
        plain.set_headless_mode(true);
        plain.init_from_directory("assets/audio/sfx");
        const std::vector<int16_t> full = render(plain, 4096);
        AudioMixer half;
        half.set_headless_mode(true);
        half.init_from_directory("assets/audio/sfx");
        half.set_output_gain(0.5f);
        const std::vector<int16_t> halved = render(half, 4096);
        ASSERT_EQ(full.size(), halved.size());
        int16_t loud = 0;
        for (size_t i = 2048 * 2; i < full.size(); ++i) {                            // (past the ramp: 12 ms is about 530 frames)
            ASSERT_TRUE(std::abs(halved[i] - full[i] / 2) <= 2);
            loud = std::max<int16_t>(loud, static_cast<int16_t>(std::abs(full[i])));
        }
        ASSERT_GT(loud, 500);                                                        // (the sound was there to be halved)
        ASSERT_TRUE(std::abs(halved[0]) <= std::abs(full[0]));
        for (size_t f = 20; f < 400; f += 20) ASSERT_TRUE(std::abs(halved[f * 2]) <= std::abs(full[f * 2]) + 2 && std::abs(halved[f * 2]) + 2 >= std::abs(full[f * 2]) / 2);   // (on the ramp: between the old gain and the new)
        ASSERT_EQ(half.sound_volume(), plain.sound_volume());                       // (the original's Sound Volume is not touched)
        ASSERT_NEAR(half.get_music_volume(), plain.get_music_volume(), 0.0001f);     // (nor the Music Volume)

        // the ramp: the first frames are not the new gain at once (no step in the wave)
        AudioMixer steep;
        steep.set_headless_mode(true);
        steep.init_from_directory("assets/audio/sfx");
        steep.set_output_gain(0.0f);
        const std::vector<int16_t> fading = render(steep, 2048);
        int on_the_ramp = 0;
        for (size_t f = 0; f < 400; ++f) {                                           // (the gain falls by 12 ms of the way a frame at a time: 1000 / (12 * 44100) per frame, the same wave scaled by it)
            const double gain = 1.0 - static_cast<double>(f + 1) * 1000.0 / (12.0 * 44100.0);
            const double want = full[f * 2] * gain;
            ASSERT_TRUE(std::abs(fading[f * 2] - want) <= 4.0 + 0.02 * std::abs(want));
            if (std::abs(full[f * 2]) > 200) ++on_the_ramp;
        }
        ASSERT_GT(on_the_ramp, 5);                                                   // (the wave was there to be scaled)
        for (size_t f = 1500; f < 2048; ++f) ASSERT_EQ(fading[f * 2], 0);            // (then it is silent)

        // a muted sound goes on playing: unmuted later, the mix is what the mixer that was never muted has at the same place
        AudioMixer muted;
        muted.set_headless_mode(true);
        muted.init_from_directory("assets/audio/sfx");
        muted.set_output_gain(0.0f);
        muted.play_sfx(4, 0.8f, 10, false);
        const std::vector<int16_t> silent = muted.render_frames(2048);
        for (size_t f = 1500; f < 2048; ++f) ASSERT_EQ(silent[f * 2], 0);
        muted.set_output_gain(1.0f);
        const std::vector<int16_t> back = muted.render_frames(2048);
        const std::vector<int16_t> reference = full;                                  // (4096 frames of the same sound, never muted)
        for (size_t f = 1500; f < 2048; ++f) ASSERT_TRUE(std::abs(back[f * 2] - reference[(2048 + f) * 2]) <= 2);
    } TEST_END();

    TEST_CASE("4.5c Bus Peak Limiter & Soft-Knee Safety Catcher: 1:1 Linear Below 0.85, Zero Hard Clipping With 12 Simultaneous Full-Scale Voices") {
        // (a) Single normal voice <= 0.85 passes through 1:1 linear with exact stereo pan ratio
        {
            AudioMixer a;
            a.set_headless_mode(true);
            a.init_from_directory("assets/audio/sfx", 44100u);
            a.set_listener_position(500, 500);
            const int ch_a = a.play_spatial(SoundID::BombDetonate, 721, 500, 10, 0.70f);
            ASSERT_GE(ch_a, 0);
            float vl = 0.0f, vr = 0.0f;
            ASSERT_TRUE(a.channel_volumes(ch_a, vl, vr));
            ASSERT_TRUE(vl > 0.0f && vr > vl && vr <= 0.85f);
            const auto pcm_a = a.render_frames(2048);

            AudioMixer b;
            b.set_headless_mode(true);
            b.init_from_directory("assets/audio/sfx", 44100u);
            b.set_listener_position(500, 500);
            ASSERT_GE(b.play_spatial(SoundID::BombDetonate, 721, 500, 10, 0.35f), 0);
            const auto pcm_b = b.render_frames(2048);

            double sum_l = 0.0, sum_r = 0.0;
            for (size_t f = 0; f < 2048; ++f) {
                const int16_t la = pcm_a[f * 2 + 0];
                const int16_t ra = pcm_a[f * 2 + 1];
                const int16_t lb = pcm_b[f * 2 + 0];
                const int16_t rb = pcm_b[f * 2 + 1];
                // Exact 1:1 linearity: half event_gain produces exact half output samples
                ASSERT_TRUE(std::abs(la - lb * 2) <= 2);
                ASSERT_TRUE(std::abs(ra - rb * 2) <= 2);
                sum_l += std::fabs(static_cast<double>(la));
                sum_r += std::fabs(static_cast<double>(ra));
            }
            ASSERT_GT(sum_r, 100000.0);
            ASSERT_NEAR(static_cast<float>(sum_l / sum_r), vl / vr, 0.002f);
        }

        // (b) 12 simultaneous full-scale voices stay strictly below +-32767 with zero hard-clipped ceiling samples
        {
            AudioMixer hot;
            hot.set_headless_mode(true);
            hot.init_from_directory("assets/audio/sfx", 44100u);
            for (int i = 0; i < 12; ++i) {
                ASSERT_GE(hot.play_sfx(SoundID::BombDetonate, 1.0f, 10, false), 0);
            }
            ASSERT_EQ(hot.active_channel_count(), 12u);
            const auto pcm = hot.render_frames(4096);
            int32_t max_abs = 0;
            int clipped_count = 0;
            for (int16_t s : pcm) {
                const int32_t a = std::abs(static_cast<int32_t>(s));
                if (a > max_abs) max_abs = a;
                if (a >= 32767) ++clipped_count;
            }
            ASSERT_EQ(clipped_count, 0);
            ASSERT_LT(max_abs, 32767);
            ASSERT_GT(max_abs, 20000);
        }

        // (c) Stereo-linked limiting preserves L/R pan balance even under heavy multi-voice limiting
        {
            AudioMixer pan;
            pan.set_headless_mode(true);
            pan.init_from_directory("assets/audio/sfx", 44100u);
            pan.set_listener_position(500, 500);
            float vl = 0.0f, vr = 0.0f;
            for (int i = 0; i < 10; ++i) {
                const int ch = pan.play_spatial(SoundID::BombDetonate, 721, 500, 10, 1.0f);
                ASSERT_GE(ch, 0);
                if (i == 0) ASSERT_TRUE(pan.channel_volumes(ch, vl, vr));
            }
            const auto pcm = pan.render_frames(4096);
            double sum_l = 0.0, sum_r = 0.0;
            int clipped = 0;
            for (size_t f = 0; f < 4096; ++f) {
                const int32_t l = std::abs(static_cast<int32_t>(pcm[f * 2 + 0]));
                const int32_t r = std::abs(static_cast<int32_t>(pcm[f * 2 + 1]));
                if (l >= 32767 || r >= 32767) ++clipped;
                // Measure steady-state window after initial 1ms transient
                if (f >= 256) {
                    sum_l += static_cast<double>(l);
                    sum_r += static_cast<double>(r);
                }
            }
            ASSERT_EQ(clipped, 0);
            ASSERT_GT(sum_r, 100000.0);
            ASSERT_NEAR(static_cast<float>(sum_l / sum_r), vl / vr, 0.02f);
        }
    } TEST_END();

    TEST_CASE("4.6 Native In-Engine MP3 Background Music Playback & Streaming Mixing") {
        AudioMixer mixer;
        mixer.set_headless_mode(true);
        mixer.init_from_directory(sfx_dir);

        ASSERT_FALSE(mixer.is_music_playing());

        std::string intro_path = std::string(ORIGINAL_ASSETS_DIR) + "/INTRO.mp3";
        bool music_loaded = mixer.play_music(intro_path, true);
        ASSERT_TRUE(music_loaded);
        ASSERT_TRUE(mixer.is_music_playing());

        // Volume control
        mixer.set_music_volume(0.75f);
        ASSERT_NEAR(mixer.get_music_volume(), 0.75f, 0.01f);

        // Render frames with both SFX and MP3 music mixed
        mixer.play_sfx(4, 0.5f, 10, false); // bomb explosion
        auto pcm = mixer.render_frames(1024);
        ASSERT_EQ(pcm.size(), 1024u * 2u);

        int non_zero_count = 0;
        for (int16_t s : pcm) {
            if (s != 0) ++non_zero_count;
        }
        ASSERT_GT(non_zero_count, 500);

        // Pause and resume
        mixer.pause_music();
        ASSERT_FALSE(mixer.is_music_playing());
        mixer.resume_music();
        ASSERT_TRUE(mixer.is_music_playing());

        // Smooth fade out
        mixer.fade_out_music(0.5f);
        mixer.update_music(0.25f);
        ASSERT_TRUE(mixer.is_music_playing());
        mixer.update_music(0.30f); // Completed fade out
        ASSERT_FALSE(mixer.is_music_playing());

        // Stop music
        mixer.stop_music();
        ASSERT_FALSE(mixer.is_music_playing());
    } TEST_END();
}

// ============================================================================
// SUITE 5: AudioToolbox MIDI Lifecycle & Playback
// ============================================================================
void run_suite_5_midi_player() {
    TEST_SUITE("Suite 5: AudioToolbox MIDI Lifecycle & Playback");

    std::string midi_path = std::string(ANTS_SOURCE_DIR) + "/assets/audio/midi/INTRO.MID";

    TEST_CASE("5.1 Loading INTRO.MID & Sequence Properties") {
        MidiPlayer player;
        player.set_headless_mode(false); // Test native AudioToolbox loading
        bool ok = player.load_file(midi_path);
        ASSERT_TRUE(ok);
        ASSERT_TRUE(player.is_loaded());
        ASSERT_EQ(player.get_track_count(), 38u);
        ASSERT_GT(player.get_duration(), 90.0); // ~96.01 beats
    } TEST_END();

    TEST_CASE("5.2 MIDI Playback Lifecycle & Volume Fading") {
        MidiPlayer player;
        player.load_file(midi_path);

        ASSERT_FALSE(player.is_playing());
        player.play(true);
        ASSERT_TRUE(player.is_playing());
        ASSERT_EQ(player.state(), MidiState::Playing);

        player.pause();
        ASSERT_FALSE(player.is_playing());
        ASSERT_EQ(player.state(), MidiState::Paused);

        player.resume();
        ASSERT_TRUE(player.is_playing());

        // Volume control
        player.set_volume(0.6f);
        ASSERT_NEAR(player.get_volume(), 0.6f, 0.01f);

        // Fade out over 0.5s
        player.fade_out(0.5f);
        player.update(0.25f);
        ASSERT_LT(player.get_volume(), 0.6f);

        player.update(0.30f); // Complete fade out
        ASSERT_EQ(player.get_volume(), 0.0f);
        ASSERT_FALSE(player.is_playing());

        player.stop();
        ASSERT_EQ(player.state(), MidiState::Stopped);
    } TEST_END();
}

// ============================================================================
// SUITE 6: Scorecard Modal & Win/Loss Audio Routing
// ============================================================================
void run_suite_6_scorecard_and_audio_routing() {
    TEST_SUITE("Suite 6: Scorecard Modal & Win/Loss Audio Routing");

    TEST_CASE("6.1 Match End After 0:00 Simulation Freeze & Split Audio Routing") {
        SimulationEngine sim;
        sim.init_test_world(60, 60, 999, 100); // 100 ms match (2 ticks to 0:00)

        sim.set_player_score(0, 350); // Winner
        sim.set_player_score(1, 150); // Loser

        // Tick to expiration: CHECKGO ends the match at its first run with a clock below 0 (within 200 ms after 0:00)
        sim.tick();
        sim.tick();
        ASSERT_FALSE(sim.is_match_over());
        ASSERT_TRUE(run_until_over(sim, 8) >= 1);

        ASSERT_TRUE(sim.is_match_over());
        ASSERT_EQ(sim.get_match_time_remaining_ms(), 0u);

        // The simulation queues no sting (it used to, and the results screen played its own on top: the sting was heard twice). The original plays ONE
        // cue per machine when the results rows are built (0x1015a4a); the screen's rule picks it: winner when the local team is the top row
        auto audio_events = sim.poll_audio_events();
        for (const auto& ev : audio_events) {
            ASSERT_TRUE(ev.sound_id != SoundID::VictoryFanfare);
            ASSERT_TRUE(ev.sound_id != SoundID::PlayerDefeat);
        }
        ScorecardModal winner_screen;
        winner_screen.show(sim.get_world_state().match_result, 0);
        ASSERT_EQ(winner_screen.get_audio_to_play(), 0u);                          // the cue plays when the rows are built, 250 ms after the screen opens
        winner_screen.update(0.25f);
        ASSERT_EQ(winner_screen.get_audio_to_play(), SoundID::VictoryFanfare);     // Winner hears Sound 56
        ScorecardModal loser_screen;
        loser_screen.show(sim.get_world_state().match_result, 1);
        loser_screen.update(0.25f);
        ASSERT_EQ(loser_screen.get_audio_to_play(), SoundID::PlayerDefeat);        // Loser hears Sound 42
    } TEST_END();

    TEST_CASE("6.2 Scorecard Modal 4 Discrete Tracked Statistics") {
        SimulationEngine sim;
        sim.init_test_world(60, 60, 100, 60000);

        sim.set_player_score(0, 420);
        sim.record_player_stat(0, StatType::FriendlyLost, 5);
        sim.record_player_stat(0, StatType::EnemyKilled, 14);
        sim.record_player_stat(0, StatType::NewHatched, 22);

        auto stats = sim.get_player_stats(0);
        ASSERT_EQ(sim.get_player_score(0), 420);        // Stat 1: Score
        ASSERT_EQ(stats.friendly_lost, 5u);            // Stat 2: Friendly Lost
        ASSERT_EQ(stats.enemy_killed, 14u);            // Stat 3: Enemy Killed
        ASSERT_EQ(stats.new_hatched, 22u);             // Stat 4: New Hatched

        // Verify ScorecardModal state matches
        ScorecardModal modal;
        modal.show(sim.get_world_state().match_result, 0);
        ASSERT_TRUE(modal.is_open());
        modal.update(0.25f);
        ASSERT_FALSE(modal.is_waiting());
        ASSERT_EQ(modal.get_audio_to_play(), SoundID::VictoryFanfare);
        ASSERT_EQ(modal.rows().size(), 4u);                                         // every team of the match has a row
        ASSERT_EQ(modal.rows()[0].first, 0);                                        // team 0 scored 420
        ASSERT_EQ(modal.rows()[0].numbers[0], "420");
        ASSERT_EQ(modal.rows()[0].numbers[1], "5");
        ASSERT_EQ(modal.rows()[0].numbers[2], "14");
        ASSERT_EQ(modal.rows()[0].numbers[3], "22");
        modal.clear_audio_to_play();
        ASSERT_EQ(modal.get_audio_to_play(), 0u);
        modal.hide();
        ASSERT_FALSE(modal.is_open());
    } TEST_END();

    TEST_CASE("6.3 Scorecard Modal Leave Game Closes Application / Triggers Quit") {
        SimulationEngine sim;
        sim.init_test_world(60, 60, 100, 60000);

        ScorecardModal modal;
        modal.show(sim.get_world_state().match_result, 0);
        ASSERT_TRUE(modal.is_open());

        bool quit_called = false;
        bool replay_called = false;
        modal.set_on_quit([&]() { quit_called = true; });
        modal.set_on_replay([&]() { replay_called = true; });

        // The Leave button is created with the rows (FUN_010155ac): while the screen waits for the scores it is not there
        modal.handle_mouse_motion(550, 20);
        ASSERT_FALSE(modal.is_quit_hovered());
        modal.handle_mouse_down(550, 20);
        modal.handle_mouse_up(550, 20);
        ASSERT_FALSE(quit_called);
        modal.update(0.25f);

        // Hover over Leave Game button at (525, 12)
        modal.handle_mouse_motion(550, 20);
        ASSERT_TRUE(modal.is_quit_hovered());

        // Mouse down on Leave Game button
        modal.handle_mouse_down(550, 20);
        ASSERT_TRUE(modal.is_quit_pressed());

        // Mouse up on Leave Game button
        modal.handle_mouse_up(550, 20);
        ASSERT_FALSE(modal.is_quit_pressed());
        ASSERT_TRUE(quit_called);
        ASSERT_FALSE(replay_called); // Must NOT trigger replay/restart

        // Verify with Application instance: clicking Leave Game on end screen calls quit()
        Application app;
        ApplicationConfig cfg;
        cfg.headless = true;
        cfg.start_in_map_select = false;
        ASSERT_TRUE(app.init(cfg));
        ASSERT_TRUE(app.is_running());

        // Trigger scorecard to show
        ASSERT_EQ(app.state(), AppState::Playing);
        ASSERT_TRUE(app.match_running());                                   // (the page's Menu button asks before it leaves a running match: ants_match_running)
        app.scorecard().show(app.sim().get_world_state().match_result, 0);
        ASSERT_TRUE(app.scorecard().is_open());
        ASSERT_FALSE(app.match_running());                                  // the results are not a running match
        app.scorecard().update(0.25f);                                      // the rows (and the Leave button) appear after 250 ms

        // Click Leave Game button via Application input handler
        SDL_MouseButtonEvent down_ev{};
        down_ev.type = SDL_EVENT_MOUSE_BUTTON_DOWN;
        down_ev.button = SDL_BUTTON_LEFT;
        down_ev.x = 550;
        down_ev.y = 20;
        app.handle_mouse_button(down_ev);

        SDL_MouseButtonEvent up_ev{};
        up_ev.type = SDL_EVENT_MOUSE_BUTTON_UP;
        up_ev.button = SDL_BUTTON_LEFT;
        up_ev.x = 550;
        up_ev.y = 20;
        app.handle_mouse_button(up_ev);

        // Application must have received quit() and stopped running
        ASSERT_FALSE(app.is_running());
    } TEST_END();

    TEST_CASE("6.3b Results Leave: The Left Button Only (FUN_01011206); A Pointer That Rests On It Hovers As Soon As The Rows Are There (The INPUT Task's Poll, FUN_0102653f)") {
        Application app;
        ApplicationConfig cfg;
        cfg.headless = true;
        cfg.start_in_map_select = false;
        ASSERT_TRUE(app.init(cfg));
        app.note_pointer(550, 20);                                                // the pointer rests where the Leave button will be
        app.scorecard().show(app.sim().get_world_state().match_result, 0);
        app.update_results(0.1f);                                                 // waiting for the scores: no button yet
        ASSERT_FALSE(app.scorecard().is_quit_hovered());
        app.update_results(0.2f);                                                 // the rows, and the Leave button under the resting pointer
        ASSERT_TRUE(app.scorecard().is_quit_hovered());
        for (uint8_t b : {static_cast<uint8_t>(SDL_BUTTON_RIGHT), static_cast<uint8_t>(SDL_BUTTON_MIDDLE)}) {
            SDL_MouseButtonEvent ev{};
            ev.type = SDL_EVENT_MOUSE_BUTTON_DOWN;
            ev.button = b;
            ev.x = 550;
            ev.y = 20;
            app.handle_mouse_button(ev);
            ASSERT_FALSE(app.scorecard().is_quit_pressed());                      // another button does not press it ...
            ev.type = SDL_EVENT_MOUSE_BUTTON_UP;
            app.handle_mouse_button(ev);
            ASSERT_TRUE(app.is_running());                                        // ... and does not leave
        }
        SDL_MouseButtonEvent left{};
        left.type = SDL_EVENT_MOUSE_BUTTON_DOWN;
        left.button = SDL_BUTTON_LEFT;
        left.x = 550;
        left.y = 20;
        app.handle_mouse_button(left);
        ASSERT_TRUE(app.scorecard().is_quit_pressed());
        left.type = SDL_EVENT_MOUSE_BUTTON_UP;
        app.handle_mouse_button(left);
        ASSERT_FALSE(app.is_running());
    } TEST_END();

    TEST_CASE("6.4 Quit Dialog Yes With Exactly One Other Side Left Ends The Match (FUN_0101453f): No Exit, The Results Open With The Quitter Last") {
        Application app;
        ApplicationConfig cfg;
        cfg.headless = true;
        cfg.start_in_map_select = false;
        ASSERT_TRUE(app.init(cfg));
        ASSERT_EQ(app.local_player_id(), 0);
        app.sim().drop_player(2);
        app.sim().drop_player(3);
        ASSERT_FALSE(app.sim().is_match_over());                             // two enemies are left: team 0 and team 1
        ASSERT_EQ(app.sim().other_sides(0), 1u);
        app.sim().set_player_score(0, 900);                                  // the quitter's score does not help: its row is the last
        app.sim().set_player_score(1, 50);
        SDL_KeyboardEvent q_ev{};
        q_ev.type = SDL_EVENT_KEY_DOWN;
        q_ev.key = SDLK_Q;
        q_ev.mod = SDL_KMOD_LCTRL;
        app.handle_key_down(q_ev);
        ASSERT_TRUE(app.hud().is_quit_dialog_open());
        SDL_KeyboardEvent y_ev{};
        y_ev.type = SDL_EVENT_KEY_DOWN;
        y_ev.key = SDLK_Y;
        app.handle_key_down(y_ev);
        ASSERT_FALSE(app.hud().is_quit_dialog_open());
        ASSERT_TRUE(app.is_running());                                       // the quit is the end of the match: the results come first
        ASSERT_TRUE(app.sim().is_match_over());
        ASSERT_EQ(app.sim().quitter(), 0);
        ASSERT_TRUE(app.scorecard().is_open());
        const auto rows = app.sim().get_world_state().match_result.rows(0);
        ASSERT_EQ(rows.size(), 2u);
        ASSERT_EQ(rows[0].first, 1);
        ASSERT_EQ(rows[1].first, 0);
        ASSERT_EQ(app.scorecard().get_audio_to_play(), 0u);                  // nothing is pending: the cue plays once, 250 ms after the results opened
    } TEST_END();

    TEST_CASE("6.5 Results Screen Keys (FUN_01015b17): Enter, C, Q And X Leave (Either Case) At Any Time, Even While It Waits; Esc And Every Other Key Do Nothing") {
        const SDL_Keycode leaving[] = {SDLK_RETURN, SDLK_KP_ENTER, SDLK_C, SDLK_Q, SDLK_X};
        const SDL_Keycode staying[] = {SDLK_ESCAPE, SDLK_SPACE, SDLK_A, SDLK_Y, SDLK_N, SDLK_L, SDLK_TAB, SDLK_F1, SDLK_BACKSPACE, SDLK_1, SDLK_UP};
        for (int rows_built = 0; rows_built < 2; ++rows_built) {
            for (SDL_Keycode sym : leaving) {
                for (uint16_t mod : {static_cast<uint16_t>(SDL_KMOD_NONE), static_cast<uint16_t>(SDL_KMOD_LSHIFT), static_cast<uint16_t>(SDL_KMOD_LCTRL)}) {
                    Application app;
                    ApplicationConfig cfg;
                    cfg.headless = true;
                    cfg.start_in_map_select = false;
                    ASSERT_TRUE(app.init(cfg));
                    app.scorecard().show(app.sim().get_world_state().match_result, 0);
                    if (rows_built != 0) app.scorecard().update(0.25f);
                    ASSERT_EQ(app.scorecard().is_waiting(), rows_built == 0);
                    SDL_KeyboardEvent key{};
                    key.type = SDL_EVENT_KEY_DOWN;
                    key.key = sym;
                    key.mod = mod;
                    app.handle_key_down(key);
                    ASSERT_FALSE(app.is_running());                               // Leave = quit()
                }
            }
            for (SDL_Keycode sym : staying) {
                Application app;
                ApplicationConfig cfg;
                cfg.headless = true;
                cfg.start_in_map_select = false;
                ASSERT_TRUE(app.init(cfg));
                app.scorecard().show(app.sim().get_world_state().match_result, 0);
                if (rows_built != 0) app.scorecard().update(0.25f);
                SDL_KeyboardEvent key{};
                key.type = SDL_EVENT_KEY_DOWN;
                key.key = sym;
                app.handle_key_down(key);
                ASSERT_TRUE(app.is_running());
                ASSERT_TRUE(app.scorecard().is_open());
                ASSERT_EQ(app.state(), AppState::Playing);                        // Esc does not send the player to the setup screen
            }
        }
    } TEST_END();

    TEST_CASE("6.6 The Results Cue Plays Once, 250 ms After The Screen Opens, When The Rows Appear (Not When The Match Ends)") {
        Application app;
        ApplicationConfig cfg;
        cfg.headless = true;
        cfg.start_in_map_select = false;
        ASSERT_TRUE(app.init(cfg));
        app.sim().drop_player(1);
        app.sim().drop_player(2);
        app.sim().drop_player(3);                                                // team 0 is alone: the drop-out decides the match
        ASSERT_TRUE(app.sim().is_match_over());
        app.audio_mixer().stop_all();
        ASSERT_EQ(app.audio_mixer().active_channel_count(), 0u);
        app.update_results(0.016f);                                              // the frame that notices the end opens the screen
        ASSERT_TRUE(app.scorecard().is_open());
        ASSERT_TRUE(app.scorecard().is_waiting());
        ASSERT_EQ(app.audio_mixer().active_channel_count(), 0u);                 // no cue yet
        for (int i = 0; i < 10; ++i) app.update_results(0.016f);                 // 176 ms in all
        ASSERT_TRUE(app.scorecard().is_waiting());
        ASSERT_EQ(app.audio_mixer().active_channel_count(), 0u);
        for (int i = 0; i < 6; ++i) app.update_results(0.016f);                  // 272 ms
        ASSERT_FALSE(app.scorecard().is_waiting());
        ASSERT_EQ(app.audio_mixer().active_channel_count(), 1u);                 // one cue: winner.wav
        for (int i = 0; i < 20; ++i) app.update_results(0.016f);
        ASSERT_EQ(app.audio_mixer().active_channel_count(), 1u);                 // still one: nothing plays it again
        ASSERT_EQ(app.scorecard().get_audio_to_play(), 0u);
    } TEST_END();
}


// ============================================================================
// Suite 9: Gameplay Mechanics, Food Schedules, Hangman Pathing & Options Dialog
// ============================================================================
void run_suite_9_gameplay_mechanics_and_options() {
    std::cout << "\n=======================================================\n"
              << " [SUITE] Suite 9: Gameplay Mechanics, Hangman & Options\n"
              << "=======================================================\n";

    TEST_CASE("9.1 Food Objects of TREASURE.LVL: Harvest Takes One Unit Worth The Object's Points") {
        Application app;
        ApplicationConfig cfg;
        cfg.headless = true;
        cfg.default_map_path = "Original-Ants/Maps/TREASURE.LVL";
        cfg.start_in_map_select = false;
        ASSERT_TRUE(app.init(cfg));

        auto& sim_engine = app.sim();
        auto& grid = sim_engine.grid_mut();

        // Every Block 2 entry of the level is a food object that shows its first stage at its anchor
        const auto& objs = grid.food_objects();
        ASSERT_TRUE(!objs.empty());
        for (const FoodObject& o : objs) {
            ASSERT_EQ(o.remaining, o.units);
            ASSERT_TRUE(o.units > 0);
        }

        // A pile with a free tile close to it (not a cell of any pile): a worker put there harvests it
        int32_t obj = -1;
        TileCoord start{-1, -1};
        for (size_t i = 0; i < objs.size() && obj < 0; ++i) {
            const TileCoord anchor{objs[i].col, objs[i].row};
            int32_t best = 99;
            for (int32_t dy = -3; dy <= 3; ++dy) {
                for (int32_t dx = -3; dx <= 3; ++dx) {
                    const TileCoord t{anchor.x + dx, anchor.y + dy};
                    if (!grid.in_bounds(t) || grid.food_object_at_cell(t) >= 0) continue;
                    if (!grid.get_cell(t).is_passable() || grid.get_cell(t).has_food()) continue;
                    const int32_t d = std::max(std::abs(dx), std::abs(dy));
                    if (d < best) { best = d; start = t; }
                }
            }
            if (best < 99) obj = static_cast<int32_t>(i);
        }
        ASSERT_TRUE(obj >= 0);
        const FoodObject& pile = grid.food_objects()[static_cast<size_t>(obj)];
        const TileCoord anchor{pile.col, pile.row};
        const uint16_t units = pile.units;
        const uint16_t value = pile.value;
        ASSERT_TRUE(grid.food_object_at_cell(anchor) >= 0);

        // Order the worker onto the pile; it walks to the pile, plays the grab clip and carries the object's points
        uint32_t ant_id = sim_engine.spawn_unit(0, AntType::Worker, start);
        const auto& ant = sim_engine.get_unit(ant_id);
        ASSERT_FALSE(ant.is_holding());
        sim_engine.clear_news_events();
        sim_engine.issue_move_order(ant_id, anchor);
        ASSERT_TRUE(wait_ms(sim_engine, 20000, [&]() { return ant.is_holding(); }) >= 0);

        ASSERT_EQ(grid.food_objects()[static_cast<size_t>(obj)].remaining, units - 1);
        ASSERT_EQ(ant.carried_points, static_cast<uint32_t>(value));
        ASSERT_EQ(ant.harvest_origin, anchor);
        ASSERT_TRUE(sim_engine.has_news_event(0, 60));   // "Got Food!"
    } TEST_END();

    TEST_CASE("9.2 Anthill Hangman Pathing, Lifecycle & Sound 55") {
        Application app;
        ApplicationConfig cfg;
        cfg.headless = true;
        cfg.default_map_path = "Original-Ants/Maps/SMALL.LVL";
        cfg.start_in_map_select = false;
        ASSERT_TRUE(app.init(cfg));

        auto& sim_engine = app.sim();
        const auto* base = sim_engine.grid().find_anthill(0);
        ASSERT_TRUE(base != nullptr);
        int32_t bx = base->x;
        int32_t by = base->y;

        // Spawn damaged worker carrying food on the waiting tile (bx - 1, by + 3)
        uint32_t ant_id = sim_engine.spawn_unit(0, AntType::Worker, TileCoord{bx - 1, by + 3});
        auto& ant = sim_engine.get_unit(ant_id);
        ant.hp = 4; // Damaged
        ant.pick_up_food(1, 25);
        ant.harvest_origin = TileCoord{15, 15};

        // An order onto the hill is the enter order (order 2): the ant walks to the entrance tile (bx+1, by+1)
        sim_engine.issue_move_order(ant_id, TileCoord{bx + 1, by + 1});
        ASSERT_EQ(ant.orig_order, AntUnit::kOrderHome);

        // Tick movement until the enter clip starts on the entrance tile
        for (int i = 0; i < 90 && ant.state != UnitState::EnteringBase; ++i) {
            sim_engine.tick();
        }
        ASSERT_EQ(static_cast<uint16_t>(ant.state), static_cast<uint16_t>(UnitState::EnteringBase));
        ASSERT_EQ(ant.pos, (TileCoord{bx + 1, by + 1}));

        // Food and health change only when the clip is cleaned up: still carrying and wounded inside the clip
        ASSERT_TRUE(ant.is_holding());
        ASSERT_EQ(ant.hp, 4u);

        // The clip ends: the food scores, the ant is healed to full health and sets out for the food source
        for (int i = 0; i < 200 && ant.state == UnitState::EnteringBase; ++i) {
            sim_engine.tick();
        }
        ASSERT_FALSE(ant.is_holding());
        ASSERT_EQ(ant.hp, ant.max_hp);
        ASSERT_EQ(sim_engine.get_player_score(0), 25);
    } TEST_END();

    TEST_CASE("9.3 Friendly Ant Pathing Around Stationary Ant (No Pushing)") {
        Application app;
        ApplicationConfig cfg;
        cfg.headless = true;
        cfg.default_map_path = "Original-Ants/Maps/SMALL.LVL";
        cfg.start_in_map_select = false;
        ASSERT_TRUE(app.init(cfg));

        auto& sim_engine = app.sim();

        // Spawn stationary ant at (10, 8)
        uint32_t stationary_id = sim_engine.spawn_unit(0, AntType::Combat, TileCoord{10, 8});
        auto& stat_ant = sim_engine.get_unit(stationary_id);
        stat_ant.state = UnitState::Idle;

        // Spawn moving ant at (9, 8) heading to (11, 8)
        uint32_t mover_id = sim_engine.spawn_unit(0, AntType::Worker, TileCoord{9, 8});
        sim_engine.issue_move_order(mover_id, TileCoord{11, 8});

        // Tick simulation
        for (int i = 0; i < 40; ++i) {
            sim_engine.tick();
        }

        // Stationary ant stays anchored at (10, 8) and is NOT pushed
        const auto& mover = sim_engine.get_unit(mover_id);
        ASSERT_EQ(stat_ant.pos.x, 10);
        ASSERT_EQ(stat_ant.pos.y, 8);
        ASSERT_EQ(mover.pos.x, 11);
        ASSERT_EQ(mover.pos.y, 8);
    } TEST_END();

    TEST_CASE("9.4 The Settings Menu's Sliders: The Sound And Music Volume Reach The Mixer And The Player") {
        Application app;
        ApplicationConfig cfg;
        cfg.headless = true;
        cfg.start_in_map_select = false;
        ASSERT_TRUE(app.init(cfg));

        auto& hud = app.hud();
        auto& sim_engine = app.sim();
        ViewportCamera cam;

        // The Sound effects volume row of the menu
        ASSERT_TRUE(app.game_menu_set(game_menu::kEffects, 58));
        ASSERT_EQ(hud.get_sound_volume(), 58);
        ASSERT_EQ(app.audio_mixer().sound_volume(), 58);

        // The Music volume row
        ASSERT_TRUE(app.game_menu_set(game_menu::kMusic, 69));
        ASSERT_EQ(hud.get_music_volume(), 69);
        ASSERT_NEAR(app.midi_player().get_volume(), 0.69f, 0.001f);
        (void)sim_engine;
        (void)cam;
    } TEST_END();

    TEST_CASE("9.5 Frame Rate Counter and Tile Grid Visibility") {
        Application app;
        ApplicationConfig cfg;
        cfg.headless = true;
        cfg.start_in_map_select = false;
        ASSERT_TRUE(app.init(cfg));

        // FPS getter returns non-negative
        ASSERT_TRUE(app.get_current_fps() >= 0.0f);

        // The counter is the real rate, not the rate of a clamped frame: a window drawn four times a second reads 4 (every rate under ten frames a second read "10 FPS" when
        // the frame was cut at 100 ms for the local simulation), one drawn once a second reads 1; a frame counts for at most a second. (A headless application stops after ten
        // frames unless it is taking a screenshot far away: this one does.)
        Application timed;
        ApplicationConfig tcfg = cfg;
        tcfg.screenshot_path = "fps_counter_test.png";
        tcfg.screenshot_frames = 1000000;
        ASSERT_TRUE(timed.init(tcfg));
        for (int i = 0; i < 80; ++i) timed.run_frame_with_delta(0.25f);
        ASSERT_TRUE(timed.get_current_fps() > 3.5f && timed.get_current_fps() < 4.5f);
        for (int i = 0; i < 80; ++i) timed.run_frame_with_delta(1.0f);
        ASSERT_TRUE(timed.get_current_fps() > 0.9f && timed.get_current_fps() < 1.3f);
        for (int i = 0; i < 80; ++i) timed.run_frame_with_delta(5.0f);                   // (a frame of 5 s is counted as the second that the network gets of it)
        ASSERT_TRUE(timed.get_current_fps() > 0.9f && timed.get_current_fps() < 1.3f);
        for (int i = 0; i < 200; ++i) timed.run_frame_with_delta(1.0f / 60.0f);
        ASSERT_TRUE(timed.get_current_fps() > 58.0f && timed.get_current_fps() < 62.0f);

        // The tile grid is off unless --show-grid asks for it (test 8.6): no runtime toggle exists
        ASSERT_FALSE(app.is_tile_grid_visible());
    } TEST_END();

    TEST_CASE("9.6 Ant Type Movement and Ready Voice Confirmations") {
        // Verify authentic voice sound ID mapping across all 6 ant types
        ASSERT_EQ(ants::sim::get_move_voice_sound(ants::sim::AntType::Worker, 0), 17); // gantgo.wav
        ASSERT_EQ(ants::sim::get_move_voice_sound(ants::sim::AntType::Worker, 1), 15); // gantcommand.wav
        ASSERT_EQ(ants::sim::get_move_voice_sound(ants::sim::AntType::Swimmer, 0), 33); // brdggo.wav
        ASSERT_EQ(ants::sim::get_move_voice_sound(ants::sim::AntType::Fire, 0), 23); // firego.wav
        ASSERT_EQ(ants::sim::get_move_voice_sound(ants::sim::AntType::Combat, 0), 29); // combgo2.wav (cue index 20 of the original)
        ASSERT_EQ(ants::sim::get_move_voice_sound(ants::sim::AntType::Combat, 1), 28); // combgo1.wav
        ASSERT_EQ(ants::sim::get_move_voice_sound(ants::sim::AntType::Bomber, 0), 37); // bombgo.wav
        ASSERT_EQ(ants::sim::get_move_voice_sound(ants::sim::AntType::Thief, 0), 19); // theifgo.wav

        ASSERT_EQ(ants::sim::get_ready_voice_sound(ants::sim::AntType::Worker, 0), 13); // gantorders.wav for rand() % 3 == 0 ...
        ASSERT_EQ(ants::sim::get_ready_voice_sound(ants::sim::AntType::Worker, 1), 14); // ... gantrdy.wav for the two other values
        ASSERT_EQ(ants::sim::get_ready_voice_sound(ants::sim::AntType::Worker, 2), 14);
        ASSERT_EQ(ants::sim::get_ready_voice_sound(ants::sim::AntType::Worker, 3), 13);
        ASSERT_EQ(ants::sim::get_ready_voice_sound(ants::sim::AntType::Combat, 0), 27); // combrdy1.wav
        ASSERT_EQ(ants::sim::get_ready_voice_sound(ants::sim::AntType::Combat, 1), 26); // combrdy2.wav

        ASSERT_EQ(ants::sim::get_attack_voice_sound(ants::sim::AntType::Worker, 0), 16); // gantattack.wav
        ASSERT_EQ(ants::sim::get_attack_voice_sound(ants::sim::AntType::Combat, 0), 59); // combat1.wav
        ASSERT_EQ(ants::sim::get_attack_voice_sound(ants::sim::AntType::Combat, 1), 60); // combat2.wav
        ASSERT_EQ(ants::sim::get_ability_voice_sound(ants::sim::AntType::Worker), ants::sim::NoVoice);   // no special voice
        ASSERT_EQ(ants::sim::get_ability_voice_sound(ants::sim::AntType::Combat), ants::sim::NoVoice);
        ASSERT_EQ(ants::sim::get_ability_voice_sound(ants::sim::AntType::Bomber), 39); // bombdo.wav
        ASSERT_EQ(ants::sim::get_ability_voice_sound(ants::sim::AntType::Swimmer), 35); // brdgdo.wav
        ASSERT_EQ(ants::sim::get_ability_voice_sound(ants::sim::AntType::Fire), 25); // firedo.wav
        ASSERT_EQ(ants::sim::get_ability_voice_sound(ants::sim::AntType::Thief), 21); // theifdo.wav

        // Test HUD order triggering sfx callback
        Application app;
        ApplicationConfig cfg;
        cfg.headless = true;
        cfg.default_map_path = "Original-Ants/Maps/TREASURE.LVL";
        cfg.start_in_map_select = false;
        ASSERT_TRUE(app.init(cfg));

        auto& hud = app.hud();
        auto& sim_engine = app.sim();

        uint32_t last_sfx = 0;
        uint32_t last_voice = 0;                                               // the last sound that is not the pedestal click (89)
        hud.set_on_play_sfx([&](uint32_t sid) {
            last_sfx = sid;
            if (sid != SoundID::NavButtonClick) last_voice = sid;
        });

        // Select all friendly ants
        hud.select_all_friendly(sim_engine.get_world_state());
        ASSERT_TRUE(last_sfx == 14 || last_sfx == 13); // gantrdy or gantorders

        // Issue move order via right click on playfield
        ViewportCamera cam;
        hud.handle_mouse_down(100, 100, SDL_BUTTON_RIGHT, sim_engine, cam);
        hud.handle_mouse_up(100, 100, SDL_BUTTON_RIGHT, sim_engine, cam);     // the order is given at the release
        ASSERT_TRUE(last_voice == 17 || last_voice == 15); // gantgo or gantcommand
        ASSERT_EQ(last_sfx, SoundID::NavButtonClick);                          // the flashing move pedestal clicks after the voice (BTNPUSH)
    } TEST_END();

    TEST_CASE("9.6b The Click Of A Pressed Button Is Cut At Its Release (the raised clip replaces the pressed one: StopTracked); A Cue Is Not") {
        Application app;
        ApplicationConfig cfg;
        cfg.headless = true;
        cfg.default_map_path = "Original-Ants/Maps/TREASURE.LVL";
        cfg.start_in_map_select = false;
        ASSERT_TRUE(app.init(cfg));
        const size_t before = app.audio_mixer().active_channel_count();         // (the start voice of the match may be playing: nothing mixes without a device)
        SDL_MouseButtonEvent down{};
        down.type = SDL_EVENT_MOUSE_BUTTON_DOWN;
        down.button = SDL_BUTTON_LEFT;
        down.x = 490;                                                            // the Help button of the top bar
        down.y = 15;
        app.handle_mouse_button(down);
        ASSERT_EQ(app.audio_mixer().active_channel_count(), before + 1);        // buttonclick.wav (277 ms) of the pressed picture
        SDL_MouseButtonEvent up = down;
        up.type = SDL_EVENT_MOUSE_BUTTON_UP;
        app.handle_mouse_button(up);
        ASSERT_EQ(app.audio_mixer().active_channel_count(), before);            // released after a moment: the click stops with the pressed picture
        // the other UI sounds and the cues are not tied to a release
        app.audio_mixer().play_sfx(SoundID::AntStop, 1.0f, 255);
        app.handle_mouse_button(up);
        ASSERT_EQ(app.audio_mixer().active_channel_count(), before + 1);
    } TEST_END();

    // Music transitions and continuous playback across settings and focus changes.
    TEST_CASE("9.8 Music: The Intro Plays Once, Then Random In-Game Pieces Follow, Never The Same Twice In A Row, Also On The Setup Screen (MM_MCINOTIFY 0x100e8cc)") {
        Application app;
        ApplicationConfig cfg;
        cfg.headless = true;
        cfg.start_in_map_select = true;
        ASSERT_TRUE(app.init(cfg));
        auto ends_with = [](const std::string& s, const char* tail) { const std::string t(tail); return s.size() >= t.size() && s.compare(s.size() - t.size(), t.size(), t) == 0; };
        auto& mixer = app.audio_mixer();
        ASSERT_TRUE(mixer.is_music_playing());
        ASSERT_TRUE(ends_with(mixer.music_filepath(), "INTRO.mp3"));
        ASSERT_FALSE(mixer.music_loops());                                       // `play AntsMidi from 0 notify`: once
        std::string previous;
        for (int i = 0; i < 40; ++i) {
            mixer.stop_music();                                                  // the piece ends (nothing advances a stream without an audio device)
            app.midi_player().stop();
            app.update_music(0.016f);
            ASSERT_TRUE(mixer.is_music_playing());
            const std::string now = mixer.music_filepath();
            ASSERT_TRUE(ends_with(now, "ANTS2A.mp3") || ends_with(now, "ANTS2B.mp3") || ends_with(now, "ANTSFUN3.mp3"));
            ASSERT_FALSE(mixer.music_loops());
            if (!previous.empty()) ASSERT_TRUE(now != previous);
            previous = now;
        }
        ASSERT_EQ(static_cast<int>(app.state()), static_cast<int>(AppState::MapSelect));   // the setup screen all the time
    } TEST_END();

    TEST_CASE("9.9 Music: focus loss and regain keep decoding the same track") {
        Application app;
        ApplicationConfig cfg;
        cfg.headless = true;
        cfg.start_in_map_select = true;
        ASSERT_TRUE(app.init(cfg));
        auto& mixer = app.audio_mixer();
        mixer.stop_all(); // Isolate music from UI sound effects.
        const auto track = mixer.music_filepath();
        AudioMixer reference;
        reference.set_music_volume(mixer.get_music_volume());
        ASSERT_TRUE(reference.play_music(track, false));
        // Advance past the lead-in. A restart of even the same file must fail the PCM comparison.
        ASSERT_TRUE(mixer.render_frames(132300) == reference.render_frames(132300));
        SDL_WindowEvent event{};
        event.type = SDL_WINDOWEVENT;
        for (const auto focus : {SDL_WINDOWEVENT_FOCUS_LOST, SDL_WINDOWEVENT_FOCUS_GAINED}) {
            event.event = static_cast<Uint8>(focus);
            app.handle_window_event(event);
            app.update_music(0.016f);
            ASSERT_TRUE(mixer.is_music_playing());
            ASSERT_TRUE(mixer.music_filepath() == track);
            const auto pcm = mixer.render_frames(2048);
            ASSERT_TRUE(std::any_of(pcm.begin(), pcm.end(), [](int16_t s) { return s != 0; }));
            ASSERT_TRUE(pcm == reference.render_frames(2048));
        }
    } TEST_END();

    TEST_CASE("9.9b Music With --audio-focus (Several Games On One Machine): A Window Without The Focus HOLDS Its Music, The Focus Continues The Same Piece; A Piece That Starts Meanwhile Starts Held") {
        Application app;
        ApplicationConfig cfg;
        cfg.headless = true;
        cfg.start_in_map_select = true;
        cfg.audio_follows_focus = true;
        ASSERT_TRUE(app.init(cfg));
        auto& mixer = app.audio_mixer();
        ASSERT_TRUE(mixer.is_music_playing());
        const std::string intro = mixer.music_filepath();
        ASSERT_TRUE(intro.find("INTRO") != std::string::npos);
        app.set_app_active(false);                                                // the focus goes to another game: its music is paused, not closed
        ASSERT_FALSE(mixer.is_music_playing());
        for (int i = 0; i < 20; ++i) app.update_music(0.016f);                    // a held piece has not ended: no new piece starts
        ASSERT_TRUE(mixer.music_filepath() == intro);
        app.set_app_active(true);                                                 // the focus is back: the SAME piece goes on (the original starts a new random one)
        ASSERT_TRUE(mixer.is_music_playing());
        ASSERT_TRUE(mixer.music_filepath() == intro);
        // switching back and forth any number of times never changes the piece
        for (int i = 0; i < 10; ++i) {
            app.set_app_active(false);
            ASSERT_FALSE(mixer.is_music_playing());
            app.set_app_active(true);
            ASSERT_TRUE(mixer.is_music_playing());
            ASSERT_TRUE(mixer.music_filepath() == intro);
        }
        // a match that starts while the window is behind the others: its piece is there, but silent until the window gets the focus
        app.set_app_active(false);
        ASSERT_TRUE(app.start_game("Original-Ants/Maps/TREASURE.LVL"));
        ASSERT_TRUE(mixer.music_filepath().find("INTRO") == std::string::npos);
        const std::string piece = mixer.music_filepath();
        ASSERT_FALSE(mixer.is_music_playing());
        app.update_music(0.016f);
        ASSERT_TRUE(mixer.music_filepath() == piece);
        app.set_app_active(true);
        ASSERT_TRUE(mixer.is_music_playing());
        ASSERT_TRUE(mixer.music_filepath() == piece);
        // the end of the piece still starts the next one (with the focus)
        mixer.stop_music();
        app.midi_player().stop();
        app.update_music(0.016f);
        ASSERT_TRUE(mixer.is_music_playing());
        ASSERT_TRUE(mixer.music_filepath() != piece);
        // the setup screen's intro, started while the window is behind the others, is held too, and the focus plays it
        app.set_app_active(false);
        app.return_to_map_select();
        ASSERT_EQ(static_cast<int>(app.state()), static_cast<int>(AppState::MapSelect));
        ASSERT_TRUE(mixer.music_filepath().find("INTRO") != std::string::npos);
        ASSERT_FALSE(mixer.is_music_playing());
        app.set_app_active(true);
        ASSERT_TRUE(mixer.is_music_playing());
        ASSERT_TRUE(mixer.music_filepath().find("INTRO") != std::string::npos);
    } TEST_END();

    TEST_CASE("9.9c Music In The Web Build: Losing And Getting The Focus (A Tab Switch, A Minimised Window) Neither Stops Nor Restarts The Piece") {
        Application app;
        ApplicationConfig cfg;
        cfg.headless = true;
        cfg.start_in_map_select = true;
        ASSERT_TRUE(app.init(cfg));
        auto& mixer = app.audio_mixer();
        ASSERT_TRUE(app.start_game("Original-Ants/Maps/TREASURE.LVL"));
        const std::string piece = mixer.music_filepath();
        for (int i = 0; i < 10; ++i) {
            app.set_app_active(false);
            ASSERT_TRUE(mixer.is_music_playing());
            app.set_app_active(true);
            ASSERT_TRUE(mixer.is_music_playing());
            ASSERT_TRUE(mixer.music_filepath() == piece);
        }
    } TEST_END();

    TEST_CASE("9.9d Music: A Hidden Page's Wake-up Starts The Next Piece When One Ends; A Shown Page Leaves That To Its Frames") {
        Application app;
        ApplicationConfig cfg;
        cfg.headless = true;
        cfg.start_in_map_select = true;
        ASSERT_TRUE(app.init(cfg));
        auto& mixer = app.audio_mixer();
        ASSERT_TRUE(app.start_game("Original-Ants/Maps/TREASURE.LVL"));
        const std::string first = mixer.music_filepath();
        app.set_page_hidden(true);
        app.background_pump();
        ASSERT_TRUE(mixer.music_filepath() == first);                             // a piece that plays is left alone
        mixer.stop_music();                                                       // the piece has ended
        app.midi_player().stop();
        app.background_pump();
        ASSERT_TRUE(mixer.is_music_playing());
        ASSERT_TRUE(mixer.music_filepath() != first);
        const std::string second = mixer.music_filepath();
        app.set_page_hidden(false);
        ASSERT_TRUE(mixer.music_filepath() == second);                            // showing the page restarts nothing
        mixer.stop_music();
        app.midi_player().stop();
        app.background_pump();
        ASSERT_FALSE(mixer.is_music_playing());
    } TEST_END();

    TEST_CASE("9.10 Music: live gain, mute and release preserve the exact playback position") {
        Application app;
        ApplicationConfig cfg;
        cfg.headless = true;
        cfg.start_in_map_select = true;
        ASSERT_TRUE(app.init(cfg));
        auto& mixer = app.audio_mixer();
        mixer.stop_all(); // Isolate music from UI sound effects.
        const auto track = mixer.music_filepath();
        AudioMixer reference;
        reference.set_music_volume(mixer.get_music_volume());
        ASSERT_TRUE(reference.play_music(track, false));
        // Advance past the lead-in. A restart of even the same file must fail the PCM comparison.
        ASSERT_TRUE(mixer.render_frames(132300) == reference.render_frames(132300));
        for (const int row : {game_menu::kMusic, game_menu::kMaster}) {
            for (const int value : {40, 0, 80}) {
                ASSERT_TRUE(app.game_menu_set(row, value, false));
                const float gain = static_cast<float>(value) / 100.0f;
                if (row == game_menu::kMusic) {
                    ASSERT_NEAR(mixer.get_music_volume(), gain, 0.001f);
                    reference.set_music_volume(gain);
                } else {
                    ASSERT_NEAR(mixer.output_gain(), gain, 0.001f);
                    reference.set_output_gain(gain);
                }
                ASSERT_TRUE(mixer.render_frames(2048) == reference.render_frames(2048));
                ASSERT_TRUE(app.game_menu_set(row, value, true));
                ASSERT_TRUE(mixer.is_music_playing());
                ASSERT_TRUE(mixer.music_filepath() == track);
                const auto pcm = mixer.render_frames(2048);
                ASSERT_TRUE(pcm == reference.render_frames(2048));
                ASSERT_TRUE(std::any_of(pcm.begin(), pcm.end(), [](int16_t s) { return s != 0; }) == (value != 0));
            }
        }
    } TEST_END();

    TEST_CASE("9.11 Music: A Match Start Starts A Random Piece; The End Of The Match Closes The Music At Once And Nothing Starts It Again (0x1022714)") {
        Application app;
        ApplicationConfig cfg;
        cfg.headless = true;
        cfg.start_in_map_select = true;
        ASSERT_TRUE(app.init(cfg));
        auto& mixer = app.audio_mixer();
        ASSERT_TRUE(mixer.music_filepath().find("INTRO") != std::string::npos);   // the setup screen plays the intro
        ASSERT_TRUE(app.start_game("Original-Ants/Maps/TREASURE.LVL"));           // a match start: a random in-game piece replaces it
        ASSERT_TRUE(mixer.is_music_playing());
        ASSERT_TRUE(mixer.music_filepath().find("INTRO") == std::string::npos);
        app.sim().init_test_world(60, 60, 5, 100);                                // a match of 100 ms
        for (int i = 0; i < 100 + 12 && !app.sim().is_match_over(); ++i) app.update_simulation(0.05f);      // (the first 100 steps are the "Get ready" dialog, in which the simulation waits)
        ASSERT_TRUE(app.sim().is_match_over());
        ASSERT_FALSE(mixer.is_music_playing());                                   // closed at once, not faded out over a second
        app.update_music(0.016f);
        ASSERT_FALSE(mixer.is_music_playing());                                   // nothing restarts it
        app.set_app_active(false);
        app.set_app_active(true);
        ASSERT_FALSE(mixer.is_music_playing());                                   // nor does the activation of the program: the device was already closed
    } TEST_END();

    TEST_CASE("9.11b Music: Launching With --map And --play Starts In-Game Music Immediately And Never Overwrites It With INTRO.mp3") {
        Application app;
        ApplicationConfig cfg;
        cfg.headless = true;
        cfg.start_in_map_select = true;
        cfg.start_menu = false;
        cfg.skip_intro = true;
        cfg.play_at_once = true;
        cfg.default_map_path = "Original-Ants/Maps/TREASURE.LVL";
        ASSERT_TRUE(app.init(cfg));
        ASSERT_EQ(static_cast<int>(app.state()), static_cast<int>(AppState::Playing));
        auto& mixer = app.audio_mixer();
        ASSERT_TRUE(mixer.is_music_playing());
        const std::string track = mixer.music_filepath();
        ASSERT_TRUE(track.find("INTRO") == std::string::npos);
        ASSERT_TRUE(track.find("ANTS2A.mp3") != std::string::npos ||
                    track.find("ANTS2B.mp3") != std::string::npos ||
                    track.find("ANTSFUN3.mp3") != std::string::npos);
    } TEST_END();

    TEST_CASE("9.11c Music (#172): Direct --map Desktop Match Starts And Decodes Non-Zero Standalone MP3 Frames; Scorecard Preview Stays Silent") {
        auto count_non_zero_music_samples = [](AudioMixer& mixer) {
            int non_zero = 0;
            for (int block = 0; block < 64; ++block) {                                // ~3.0 s at 44.1 kHz (clears the 2.0 s MIDI lead-in silence on ANTS2A/2B/FUN3)
                const auto pcm = mixer.render_frames(2048);
                for (int16_t s : pcm) {
                    if (s != 0) ++non_zero;
                }
            }
            return non_zero;
        };

        // 1. Verify all 4 standalone MP3 tracks in assets/audio/music/ open and decode non-zero PCM with headless_mode=false (no SFX)
        for (const char* name : {"INTRO.mp3", "ANTS2A.mp3", "ANTS2B.mp3", "ANTSFUN3.mp3"}) {
            AudioMixer mixer;
            mixer.set_headless_mode(false);
            mixer.set_music_volume(0.65f);
            const std::string path = std::string("assets/audio/music/") + name;
            ASSERT_TRUE(mixer.play_music(path, false));
            ASSERT_TRUE(mixer.is_music_playing());
            ASSERT_GT(count_non_zero_music_samples(mixer), 1000);
        }

        // 2. Direct --map match (start_in_map_select = false, as launched by CLI or Electron solo/bot games) starts in-game music immediately
        {
            Application app;
            ApplicationConfig cfg;
            cfg.headless = true;
            cfg.start_in_map_select = false;
            cfg.default_map_path = "assets/maps/TREASURE.LVL";
            ASSERT_TRUE(app.init(cfg));
            ASSERT_EQ(static_cast<int>(app.state()), static_cast<int>(AppState::Playing));
            auto& mixer = app.audio_mixer();
            ASSERT_TRUE(mixer.is_music_playing());
            const std::string track = mixer.music_filepath();
            ASSERT_TRUE(track.find("INTRO") == std::string::npos);
            ASSERT_TRUE(track.find("ANTS2A.mp3") != std::string::npos ||
                        track.find("ANTS2B.mp3") != std::string::npos ||
                        track.find("ANTSFUN3.mp3") != std::string::npos);
            ASSERT_GT(count_non_zero_music_samples(mixer), 1000);
            app.set_app_active(false);
            ASSERT_TRUE(mixer.is_music_playing());
            ASSERT_TRUE(mixer.music_filepath() == track);
            app.set_app_active(true);
            ASSERT_TRUE(mixer.is_music_playing());
        }

        // 3. Scorecard preview (--scorecard) represents an ended match and keeps music closed
        {
            Application app;
            ApplicationConfig cfg;
            cfg.headless = true;
            cfg.start_in_map_select = false;
            cfg.show_scorecard = true;
            cfg.default_map_path = "assets/maps/TREASURE.LVL";
            ASSERT_TRUE(app.init(cfg));
            ASSERT_FALSE(app.audio_mixer().is_music_playing());
        }
    } TEST_END();

    TEST_CASE("9.12 Options: Every Setting Is Written When Its Callback Runs And The Next Start Reads It (FUN_0100c20c, FUN_0100a2c9)") {
        const std::filesystem::path dir = temp_path_of_this_run("ants_test_settings");
        std::filesystem::remove_all(dir);
        std::filesystem::create_directories(dir);
        const std::string file = (dir / "settings.ini").string();
        {
            Application app;
            ApplicationConfig cfg;
            cfg.headless = true;
            cfg.start_in_map_select = false;
            cfg.settings_path = file;
            ASSERT_TRUE(app.init(cfg));
            auto& hud = app.hud();
            ASSERT_EQ(hud.get_sound_volume(), 100);                   // nothing stored yet: the defaults
            ASSERT_EQ(hud.get_music_volume(), 65);
            ASSERT_EQ(hud.get_scroll_speed(), 50);
            ASSERT_TRUE(app.game_menu_set(game_menu::kEffects, 26));           // the rows of the settings menu: Sound effects volume
            ASSERT_TRUE(app.game_menu_set(game_menu::kMusic, 91));             // Music volume
            ASSERT_TRUE(app.game_menu_set(game_menu::kScroll, 15));            // Map scroll speed
            ASSERT_EQ(hud.get_sound_volume(), 26);
            ASSERT_EQ(hud.get_music_volume(), 91);
            ASSERT_EQ(hud.get_scroll_speed(), 15);
            ASSERT_EQ(app.audio_mixer().sound_volume(), 26);
            ASSERT_TRUE(app.game_menu_set(game_menu::kChat, 0));                         // Participate in chat: Off
            hud.set_option(OptionSetting::QuickHelp, 0);                                 // legacy 2D Classic option
            hud.set_quick_chat(1, "Let me be! Now!");                                    // legacy 2D Classic F10 text
            ASSERT_EQ(hud.get_quick_chat_key(1), "Let me be! Now!");
        }
        {
            std::ifstream in(file);
            ASSERT_TRUE(in.good());
            const std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
            ASSERT_TRUE(text.find("Sound Volume=26\n") != std::string::npos);
            ASSERT_TRUE(text.find("Music Volume=91\n") != std::string::npos);
            ASSERT_TRUE(text.find("Scroll Speed=15\n") != std::string::npos);
            ASSERT_TRUE(text.find("Participate In Chat=0\n") != std::string::npos);
            ASSERT_TRUE(text.find("Show Quick Help at Startup=0\n") != std::string::npos);
            ASSERT_TRUE(text.find("Quick Chat F10=Let me be! Now!\n") != std::string::npos);
            ASSERT_TRUE(text.find("Quick Chat F9") == std::string::npos);        // only what a callback wrote is stored
        }
        {
            Application app;                                          // the next start
            ApplicationConfig cfg;
            cfg.headless = true;
            cfg.start_in_map_select = false;
            cfg.settings_path = file;
            ASSERT_TRUE(app.init(cfg));
            auto& hud = app.hud();
            ASSERT_EQ(hud.get_sound_volume(), 26);
            ASSERT_EQ(hud.get_music_volume(), 91);
            ASSERT_EQ(hud.get_scroll_speed(), 15);
            ASSERT_FALSE(hud.is_chat_enabled());
            ASSERT_FALSE(hud.is_quick_help_enabled());
            ASSERT_EQ(hud.get_quick_chat_key(0), "Now you are in for it!");      // not stored: the default
            ASSERT_EQ(hud.get_quick_chat_key(1), "Let me be! Now!");
            ASSERT_EQ(app.audio_mixer().sound_volume(), 26);                     // and applied at the start
            ASSERT_NEAR(app.audio_mixer().get_music_volume(), 0.91f, 0.001f);
            ASSERT_NEAR(app.midi_player().get_volume(), 0.91f, 0.001f);
            ASSERT_EQ(app.game_menu_get(game_menu::kEffects), 26);               // the menu shows what was stored
            ASSERT_EQ(app.game_menu_get(game_menu::kMusic), 91);
            ASSERT_EQ(app.game_menu_get(game_menu::kScroll), 15);
            ASSERT_EQ(app.game_menu_get(game_menu::kChat), 0);
        }
        std::filesystem::remove_all(dir);
    } TEST_END();

    TEST_CASE("9.13 Options: A Headless Run Keeps Its Settings In Memory; An Invalid Stored Value Is The Default (FUN_0102950f)") {
        Application app;
        ApplicationConfig cfg;
        cfg.headless = true;
        cfg.start_in_map_select = false;
        ASSERT_TRUE(app.init(cfg));
        ASSERT_TRUE(app.hud().options().quick_chat[2] == "Attack!");
        ASSERT_TRUE(ConfigStore::default_location().empty() || !std::filesystem::exists(std::filesystem::path(ConfigStore::default_location()).parent_path() / "headless_marker"));

        const std::filesystem::path dir = temp_path_of_this_run("ants_test_settings2");
        std::filesystem::remove_all(dir);
        std::filesystem::create_directories(dir);
        const std::string file = (dir / "settings.ini").string();
        {
            std::ofstream out(file);
            out << "Sound Volume=101\nMusic Volume=abc\nScroll Speed=100\nParticipate In Chat=1\nShow Quick Help at Startup=\nQuick Chat F9=" << std::string(130, 'x') << "\n";
        }
        Application other;
        ApplicationConfig cfg2;
        cfg2.headless = true;
        cfg2.start_in_map_select = false;
        cfg2.settings_path = file;
        ASSERT_TRUE(other.init(cfg2));
        ASSERT_EQ(other.hud().get_sound_volume(), 100);      // 101 is not below the maximum 101 -> default 100
        ASSERT_EQ(other.hud().get_music_volume(), 65);       // not a number -> default 65
        ASSERT_EQ(other.hud().get_scroll_speed(), 50);       // 100 is not below 100 -> default 50
        ASSERT_TRUE(other.hud().is_chat_enabled());          // 1 is not the one valid value (0) of a switch
        ASSERT_TRUE(other.hud().is_quick_help_enabled());    // empty
        ASSERT_EQ(other.hud().get_quick_chat_key(0).size(), 100u);
        {
            std::ofstream out(file, std::ios::trunc);
            out << "Sound Volume=100\nMusic Volume=100\n";
        }
        Application vol100;
        ASSERT_TRUE(vol100.init(cfg2));
        ASSERT_EQ(vol100.hud().get_sound_volume(), 100);
        ASSERT_EQ(vol100.hud().get_music_volume(), 100);     // Music Volume=100 persists cleanly (does not reset to 65)
        std::filesystem::remove_all(dir);
    } TEST_END();

    TEST_CASE("9.14 Startup Quick Help: START! Is The Button Class, The Keys Are Enter Esc C X (FUN_010145d2, FUN_010147c2); The Stored Switch Skips It") {
        Application app;
        ApplicationConfig cfg;
        cfg.headless = true;
        cfg.start_in_map_select = true;
        ASSERT_TRUE(app.init(cfg));
        ASSERT_EQ(app.state(), AppState::MapSelect);
        auto show = [&]() { app.finish_loading(); };

        // the stored option is on: the loading screen leads to the quick help
        show();
        ASSERT_EQ(app.state(), AppState::QuickHelp);
        // clicks elsewhere and the wrong keys do nothing
        app.quick_help_press(300, 200);
        app.quick_help_release(300, 200);
        for (SDL_Keycode k : {SDLK_SPACE, SDLK_M, SDLK_Q, SDLK_S, SDLK_A, SDLK_TAB, SDLK_F1}) {
            app.quick_help_key(k);
            ASSERT_EQ(app.state(), AppState::QuickHelp);
        }
        // the button: captured at the press, acts at the release, leaving cancels for good
        app.quick_help_press(580, 450);
        ASSERT_TRUE(app.quick_help_start_button().pressed());
        ASSERT_EQ(app.state(), AppState::QuickHelp);
        app.quick_help_release(580, 450);
        ASSERT_EQ(app.state(), AppState::MapSelect);

        show();
        app.quick_help_press(580, 450);
        app.quick_help_move(10, 10);
        app.quick_help_move(580, 450);
        app.quick_help_release(580, 450);
        ASSERT_EQ(app.state(), AppState::QuickHelp);
        app.quick_help_press(580, 450);
        app.quick_help_release(300, 200);
        ASSERT_EQ(app.state(), AppState::QuickHelp);
        // the hit test is the rectangle of the picture that shows (0x10112e9): a press must hit the up / hover picture [529, 627) x [437, 464), and every move until the
        // release must stay on the pressed picture [528, 625) x [438, 462): the click zone is the intersection [529, 625) x [438, 462) (docs 5.52)
        ASSERT_TRUE(app.quick_help_start_button().up_rect() == ButtonRect({529, 437, 98, 27}));
        ASSERT_TRUE(app.quick_help_start_button().pressed_rect() == ButtonRect({528, 438, 97, 24}));
        auto zone = [&](int32_t x, int32_t y) {
            show();
            app.quick_help_move(x, y);
            app.quick_help_press(x, y);
            app.quick_help_release(x, y);
            return app.state() == AppState::MapSelect;
        };
        ASSERT_TRUE(zone(529, 438));
        ASSERT_TRUE(zone(624, 461));
        ASSERT_TRUE(zone(580, 450));
        ASSERT_FALSE(zone(528, 450));                                          // the pressed picture only: no capture at all
        ASSERT_FALSE(zone(528, 437));
        ASSERT_FALSE(zone(529, 437));                                          // the up picture only: captured, the move that ends the input run cancels it
        ASSERT_FALSE(zone(625, 450));
        ASSERT_FALSE(zone(529, 462));
        ASSERT_FALSE(zone(626, 463));
        ASSERT_FALSE(zone(627, 450));
        show();
        app.quick_help_move(529, 437);
        app.quick_help_press(529, 437);
        ASSERT_FALSE(app.quick_help_start_button().pressed());                 // a press in a dead strip never shows the pressed picture
        // the keys Enter, Esc, C and X (either case) are the same callback
        for (SDL_Keycode k : {SDLK_RETURN, SDLK_KP_ENTER, SDLK_ESCAPE, SDLK_C, SDLK_X}) {
            show();
            ASSERT_EQ(app.state(), AppState::QuickHelp);
            app.quick_help_key(k);
            ASSERT_EQ(app.state(), AppState::MapSelect);
        }

        // the stored switch "Show Quick Help at Startup" = 0 skips the screen
        app.hud().options().quick_help = false;
        show();
        ASSERT_EQ(app.state(), AppState::MapSelect);
    } TEST_END();

    TEST_CASE("9.14b Quick Help To Setup Screen: The Pointer Is One Global (The New START Is In Hover At Once, Nothing Is Reset); START Is Where The Original Puts It On Each Screen (0x10110a4, 0x102653f)") {
        Application app;
        ApplicationConfig cfg;
        cfg.headless = true;
        cfg.start_in_map_select = true;
        ASSERT_TRUE(app.init(cfg));
        // the setup screen's START: up / hover [526, 624) x [439, 466), pressed [527, 624) x [443, 467)
        ASSERT_TRUE(app.map_select().start_button().up_rect() == ButtonRect({526, 439, 98, 27}));
        ASSERT_TRUE(app.map_select().start_button().pressed_rect() == ButtonRect({527, 443, 97, 24}));
        // pointer on both buttons: the hand-over leaves the new START in the hover picture before any mouse move arrives
        app.finish_loading();
        app.quick_help_move(580, 450);
        app.quick_help_press(580, 450);
        app.quick_help_release(580, 450);
        ASSERT_EQ(app.state(), AppState::MapSelect);
        ASSERT_TRUE(app.map_select().start_button().hovered());
        ASSERT_FALSE(app.map_select().start_button().pressed());
        // pointer on the quick help START only (x = 628, 529 + ... is outside the setup START): the new START is up
        app.finish_loading();
        app.quick_help_move(625, 440);
        app.quick_help_press(625, 440);
        ASSERT_FALSE(app.quick_help_start_button().pressed());                 // (625, 440) is in the up picture only
        app.quick_help_move(530, 437);
        app.quick_help_press(530, 437);
        app.quick_help_release(530, 437);                                      // inside the up picture, outside the pressed one: nothing
        ASSERT_EQ(app.state(), AppState::QuickHelp);
        app.quick_help_move(529, 462);
        ASSERT_TRUE(app.quick_help_start_button().hovered());
        app.quick_help_press(560, 460);
        app.quick_help_release(560, 460);                                      // y = 460 is inside both pictures: fires
        ASSERT_EQ(app.state(), AppState::MapSelect);
        ASSERT_TRUE(app.map_select().start_button().hovered());                // (560, 460) is inside [526, 624) x [439, 466)
        // a pointer outside both buttons: up
        app.finish_loading();
        app.quick_help_move(300, 200);
        app.quick_help_key(SDLK_RETURN);
        ASSERT_EQ(app.state(), AppState::MapSelect);
        ASSERT_FALSE(app.map_select().start_button().hovered());
    } TEST_END();

    TEST_CASE("9.14c Quick Help To Setup Screen, The Original's Own Screens: The Second Click Of A Double Click On START! And A Held Enter Press The Local Game's START As Any Press Does (The Original Has No Double-Click Messages And Passes Key Repeats On); Releases That Began On The Quick Help Start Nothing") {
        {   // the second click of a double click (SDL: clicks 2), over both START buttons: a press on the new screen, the game starts (a local game is the original's screen, not guarded)
            Application app;
            ApplicationConfig cfg;
            cfg.headless = true;
            cfg.start_in_map_select = true;
            ASSERT_TRUE(app.init(cfg));
            const PointerRig rig(app);
            ASSERT_TRUE(rig.window != nullptr);
            app.finish_loading();
            ASSERT_EQ(app.state(), AppState::QuickHelp);
            rig.button(SDL_EVENT_MOUSE_BUTTON_DOWN, 1160, 900, 0, -1, 1);                  // picture (580, 450), the window is twice the picture
            rig.button(SDL_EVENT_MOUSE_BUTTON_UP, 1160, 900, 0, -1, 1);
            rig.deliver();
            ASSERT_EQ(app.state(), AppState::MapSelect);
            ASSERT_EQ(app.mouse_screen_x(), 580);
            ASSERT_EQ(app.mouse_screen_y(), 450);
            ASSERT_FALSE(app.closing_click_pending());                              // nothing is held back on a local game's screen
            rig.button(SDL_EVENT_MOUSE_BUTTON_DOWN, 1160, 900, 0, -1, 2);
            rig.button(SDL_EVENT_MOUSE_BUTTON_UP, 1160, 900, 0, -1, 2);
            rig.deliver();
            ASSERT_EQ(app.state(), AppState::Playing);
            app.shutdown();
        }
        {   // a held Enter: the press closes the quick help, its repeat presses START (the original's key handler does not tell them apart)
            Application app;
            ApplicationConfig cfg;
            cfg.headless = true;
            cfg.start_in_map_select = true;
            ASSERT_TRUE(app.init(cfg));
            const PointerRig rig(app);
            app.finish_loading();
            ASSERT_EQ(app.state(), AppState::QuickHelp);
            rig.key(SDL_EVENT_KEY_DOWN, SDLK_RETURN, false);
            rig.deliver();
            ASSERT_EQ(app.state(), AppState::MapSelect);
            rig.key(SDL_EVENT_KEY_DOWN, SDLK_RETURN, true);
            rig.deliver();
            ASSERT_EQ(app.state(), AppState::Playing);
            app.shutdown();
        }
        {   // a press that began on the quick help and is released after the quick help was closed by a key (the button held, Enter pressed): the release finds nothing pressed on the
            // new START, whatever the machine is, and does nothing; the quick help's own button is let go of
            Application app;
            ApplicationConfig cfg;
            cfg.headless = true;
            cfg.start_in_map_select = true;
            ASSERT_TRUE(app.init(cfg));
            const PointerRig rig(app);
            app.finish_loading();
            rig.button(SDL_EVENT_MOUSE_BUTTON_DOWN, 1160, 900);
            rig.deliver();
            ASSERT_TRUE(app.quick_help_start_button().pressed());
            rig.key(SDL_EVENT_KEY_DOWN, SDLK_RETURN, false);
            rig.deliver();
            ASSERT_EQ(app.state(), AppState::MapSelect);
            ASSERT_FALSE(app.quick_help_start_button().pressed());                  // (the window is gone: nothing stays pressed in it)
            ASSERT_FALSE(app.map_select().start_button().pressed());
            rig.button(SDL_EVENT_MOUSE_BUTTON_UP, 1160, 900);
            rig.deliver();
            ASSERT_EQ(app.state(), AppState::MapSelect);                            // nothing started
            ASSERT_FALSE(app.map_select().start_button().pressed());
            app.shutdown();
        }
    } TEST_END();

    TEST_CASE("9.7 The Chat Box Is Always Active; Enter, [All] And [Team] Send; Hotkey Modifier Isolation") {
        Application app;
        ApplicationConfig cfg;
        cfg.headless = true;
        cfg.default_map_path = "Original-Ants/Maps/TREASURE.LVL";
        cfg.start_in_map_select = false;
        ASSERT_TRUE(app.init(cfg));

        auto& hud = app.hud();
        auto& sim_engine = app.sim();
        ViewportCamera cam;

        // 1. Verify that neither bare nor Ctrl hotkeys trigger any developer shortcut (there are none)
        SDL_KeyboardEvent key_ev{};
        key_ev.type = SDL_EVENT_KEY_DOWN;

        // Bare SDLK_T should not toggle tile grid
        bool initial_grid = app.is_tile_grid_visible();
        key_ev.key = SDLK_T;
        key_ev.mod = 0; // No Ctrl!
        app.handle_key_down(key_ev);
        ASSERT_EQ(app.is_tile_grid_visible(), initial_grid);

        // With Ctrl Ctrl+T does not either: there is no such key in the original
        key_ev.mod = SDL_KMOD_LCTRL;
        app.handle_key_down(key_ev);
        ASSERT_EQ(app.is_tile_grid_visible(), initial_grid);

        // 2. The chat box is always active: the text of the keys (SDL_EVENT_TEXT_INPUT) lands in it without any focus
        ASSERT_TRUE(hud.get_chat_input().empty());
        hud.handle_text_input("Rush the base!");
        ASSERT_EQ(hud.get_chat_input(), "Rush the base!");

        // Backspace removes a character
        key_ev.key = SDLK_BACKSPACE;
        key_ev.mod = 0;
        app.handle_key_down(key_ev);
        ASSERT_EQ(hud.get_chat_input(), "Rush the base");

        // The key event of a printable key is not typed a second time (its text arrives as a text input event)
        key_ev.key = SDLK_X;
        app.handle_key_down(key_ev);
        ASSERT_EQ(hud.get_chat_input(), "Rush the base");

        // Sound callback tracking
        uint32_t played_sound = 0;
        hud.set_on_play_sfx([&](uint32_t sid) {
            played_sound = sid;
        });

        // Enter sends the text (to everybody: the local player has no ally) and clears the box
        key_ev.key = SDLK_RETURN;
        app.handle_key_down(key_ev);
        ASSERT_TRUE(hud.get_chat_input().empty());
        ASSERT_EQ(played_sound, 0u); // Chat sound effect disabled per user request

        // Verify message in chat log (wrapped across lines)
        const auto& log = hud.get_chat_log();
        ASSERT_FALSE(log.empty());
        bool found_msg = false;
        for (const auto& entry : log) {
            if (entry.find("Rush the") != std::string::npos) {
                found_msg = true;
                break;
            }
        }
        ASSERT_TRUE(found_msg);

        // 3. Word Wrapping Test for Long Chat Messages
        size_t log_size_before = log.size();
        hud.handle_text_input("This is a really long chat message that will exceed twenty-two characters per line");
        hud.send_chat_message();
        ASSERT_TRUE(hud.get_chat_input().empty());
        // Should have created multiple wrapped lines
        ASSERT_TRUE(log.size() >= log_size_before + 3);

        // 4. [All] and [Team] send the text at once; [Team] exists only while the local player has an ally
        ASSERT_FALSE(hud.is_on_team());
        hud.set_chat_input("Nobody hears this as a team message");
        size_t lines_before = log.size();
        hud.handle_mouse_down(590, 450, SDL_BUTTON_LEFT, sim_engine, cam);      // the Team button's place: no button without an ally
        hud.handle_mouse_up(590, 450, SDL_BUTTON_LEFT, sim_engine, cam);
        ASSERT_EQ(log.size(), lines_before);
        ASSERT_EQ(hud.get_chat_input(), "Nobody hears this as a team message");

        // [All] sends when it is released on the button (a press that leaves the button and is released elsewhere sends nothing)
        hud.handle_mouse_down(545, 450, SDL_BUTTON_LEFT, sim_engine, cam);
        hud.handle_mouse_motion(300, 300, sim_engine, cam);
        hud.handle_mouse_up(300, 300, SDL_BUTTON_LEFT, sim_engine, cam);
        ASSERT_EQ(log.size(), lines_before);
        hud.handle_mouse_down(545, 450, SDL_BUTTON_LEFT, sim_engine, cam);
        hud.handle_mouse_motion(546, 451, sim_engine, cam);
        ASSERT_EQ(log.size(), lines_before);                                     // the callback runs at the release, not at the press
        hud.handle_mouse_up(546, 451, SDL_BUTTON_LEFT, sim_engine, cam);
        ASSERT_TRUE(log.size() > lines_before);
        ASSERT_TRUE(hud.get_chat_input().empty());

        // Now set on team
        hud.set_on_team(true);
        ASSERT_TRUE(hud.is_on_team());

        // [Team] (579..625, 443..467) sends to the team
        hud.set_player_name("QueenAnt");
        hud.set_chat_input("Teammates defend!");
        hud.handle_mouse_down(590, 450, SDL_BUTTON_LEFT, sim_engine, cam);
        hud.handle_mouse_up(590, 450, SDL_BUTTON_LEFT, sim_engine, cam);
        bool found_team_msg = false;
        for (const auto& entry : log) {
            if (entry.find("QueenAnt (To Teammate):") != std::string::npos) {
                found_team_msg = true;
                break;
            }
        }
        ASSERT_TRUE(found_team_msg);

        // Enter with an ally goes to the team as well
        hud.set_chat_input("Enter is a team message too");
        hud.handle_key_down(SDLK_RETURN, sim_engine, cam);
        bool found_enter_team = false;
        for (size_t li = 0; li + 1 < log.size(); ++li) {
            if (log[li] == "QueenAnt (To Teammate):" && log[li + 1].find("Enter is a team") == 0) found_enter_team = true;
        }
        ASSERT_TRUE(found_enter_team);

        // [All] (532..576, 443..467) sends to everybody even with an ally
        hud.set_chat_input("GG everyone");
        hud.handle_mouse_down(545, 450, SDL_BUTTON_LEFT, sim_engine, cam);
        hud.handle_mouse_up(545, 450, SDL_BUTTON_LEFT, sim_engine, cam);
        // an entry is a header line "QueenAnt:" (in the color of the sender's team) and its body lines
        bool found_all_msg = false;
        for (size_t li = 0; li + 1 < log.size(); ++li) {
            if (log[li] == "QueenAnt:" && log[li + 1] == "GG everyone") {
                found_all_msg = true;
                ASSERT_TRUE(hud.get_chat_line_color(li) <= 3);      // a team color
                ASSERT_EQ(hud.get_chat_line_color(li + 1), 5);      // the body color (7, 11, 15)
                break;
            }
        }
        ASSERT_TRUE(found_all_msg);

        // 5. Escape is not a chat key: it deselects (FUN_01028c44) and leaves the typed text alone
        hud.set_chat_input("Unsent message");
        hud.select_ant(sim_engine.get_world_state().ants.front().id, false);
        key_ev.key = SDLK_ESCAPE;
        app.handle_key_down(key_ev);
        ASSERT_EQ(hud.get_chat_input(), "Unsent message");
        ASSERT_EQ(hud.get_selected_ant_id(), 0u);
        ASSERT_FALSE(hud.is_quit_dialog_open());
    } TEST_END();
}
