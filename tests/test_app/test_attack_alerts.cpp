// Unit & integration tests for Issue #239:
//   * Minimap under-attack alert tracking (ring buffer cap 4, 6-tile coalescing, 3.5s visual pulse,
//     8s Spacebar retention, 3s audio throttle, continuous phase without combat stutter);
//   * Ally filtering, enemy exclusion, own/allied hill Thief raid & hostile fire detection, FoW fairness;
//   * Spacebar hotkey camera centering, 2.5s recency cycling, new-alert preemption, selection preservation;
//   * Chat-focused, modal-open, and replay/spectator Spacebar exclusion (replay stays Play/Pause);
//   * Rebindable HotkeyAction::JumpAttackAlert (keyboard + auxiliary mouse button);
//   * Synthesized kAttackAlertSoundId clip & volume/mute respect;
//   * Classic 2D & Modern 3D minimap pulse rendering draw/clip/expiry verification.
// Usage: test_attack_alerts. Exit code 0 when every check passes.

#include <SDL3/SDL.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

#include "ants_app/application.hpp"
#include "ants_app/attack_alerts.hpp"
#include "ants_app/audio_mixer.hpp"
#include "ants_app/hotkeys.hpp"
#include "ants_app/hud.hpp"
#include "ants_app/renderer.hpp"
#include "ants_assets/asset_archive.hpp"
#include "ants_assets/lvl_parser.hpp"
#include "ants_sim/sim_engine.hpp"
#include "ants_test_paths.hpp"

using namespace ants;
using namespace ants::app;

namespace {

int g_assert_count = 0;
int g_test_failures = 0;

template <typename Fn>
void run_test_case(const char* name, Fn&& fn) {
    const int before = g_test_failures;
    std::printf("[RUN ] %s\n", name);
    fn();
    if (g_test_failures == before) {
        std::printf("[PASS] %s\n", name);
    } else {
        std::printf("[FAIL] %s\n", name);
    }
}

}  // namespace

#include "../common/test_assert.hpp"

namespace {

sim::WorldState make_test_world(uint32_t w, uint32_t h, bool fog = false) {
    sim::WorldState world{};
    world.width = w;
    world.height = h;
    world.cells.resize(static_cast<size_t>(w) * static_cast<size_t>(h));
    world.fog_of_war_enabled = fog;
    world.fog_tactical = fog;
    if (fog) {
        world.fog_revealed.assign(static_cast<size_t>(w) * static_cast<size_t>(h), 0u);
        world.fog_visibility.assign(static_cast<size_t>(w) * static_cast<size_t>(h), 0u);
    }
    world.player_alliances.fill(255u);
    world.player_alliance_masks.fill(0u);
    return world;
}

void set_tile_visible(sim::WorldState& world, int32_t tx, int32_t ty, uint8_t vis) {
    if (tx < 0 || ty < 0 || static_cast<uint32_t>(tx) >= world.width || static_cast<uint32_t>(ty) >= world.height) return;
    const size_t idx = static_cast<size_t>(ty) * static_cast<size_t>(world.width) + static_cast<size_t>(tx);
    if (idx < world.fog_visibility.size()) world.fog_visibility[idx] = vis;
    if (idx < world.fog_revealed.size()) world.fog_revealed[idx] = vis > 0u ? 1u : 0u;
}

void set_allies(sim::WorldState& world, uint8_t a, uint8_t b, bool allied) {
    if (a >= sim::MAX_PLAYERS || b >= sim::MAX_PLAYERS) return;
    if (allied) {
        world.player_alliances[a] = b;
        world.player_alliances[b] = a;
        world.player_alliance_masks[a] = static_cast<uint8_t>(world.player_alliance_masks[a] | (1u << b));
        world.player_alliance_masks[b] = static_cast<uint8_t>(world.player_alliance_masks[b] | (1u << a));
    } else {
        world.player_alliances[a] = 255u;
        world.player_alliances[b] = 255u;
        world.player_alliance_masks[a] = static_cast<uint8_t>(world.player_alliance_masks[a] & ~(1u << b));
        world.player_alliance_masks[b] = static_cast<uint8_t>(world.player_alliance_masks[b] & ~(1u << a));
    }
}

assets::AnthillSpawn make_hill(uint8_t team_id, uint16_t x, uint16_t y) {
    assets::AnthillSpawn h{};
    h.tile_id = static_cast<uint16_t>(248u - (team_id & 3u));
    h.x = x;
    h.y = y;
    h.team_id = team_id;
    return h;
}

sim::AntSnapshot make_ant(uint32_t id, uint8_t player, int32_t tx, int32_t ty, uint16_t hp = 10u) {
    sim::AntSnapshot a{};
    a.id = id;
    a.player_id = player;
    a.tile_x = tx;
    a.tile_y = ty;
    a.px = tx * 32 + 16;
    a.py = ty * 32 + 16;
    a.hp = hp;
    a.max_hp = 10u;
    return a;
}

struct RecordedFill {
    int32_t x{0};
    int32_t y{0};
    int32_t w{0};
    int32_t h{0};
    assets::ColorRGBA color{};
    bool clipped{false};
    int32_t clip_x{0};
    int32_t clip_y{0};
    int32_t clip_w{0};
    int32_t clip_h{0};
};

class RecordingRadarRenderer final : public IRenderer {
public:
    void draw_sprite(uint32_t, int32_t, int32_t, bool) override {}
    void draw_named_sprite(const std::string&, int32_t, int32_t, bool) override {}
    void fill_rect(int32_t x, int32_t y, int32_t w, int32_t h, assets::ColorRGBA color) override {
        fills.push_back(RecordedFill{x, y, w, h, color, has_clip, clip_x, clip_y, clip_w, clip_h});
    }
    void draw_rect(int32_t, int32_t, int32_t, int32_t, assets::ColorRGBA) override {}
    void draw_text(const std::string&, int32_t, int32_t, assets::ColorRGBA) override {}
    void set_hud_team(uint8_t) override {}
    void set_clip_rect(int32_t x, int32_t y, int32_t w, int32_t h) override {
        has_clip = true;
        clip_x = x;
        clip_y = y;
        clip_w = w;
        clip_h = h;
    }
    void clear_clip_rect() override { has_clip = false; }

    std::vector<RecordedFill> fills;
    bool has_clip{false};
    int32_t clip_x{0};
    int32_t clip_y{0};
    int32_t clip_w{0};
    int32_t clip_h{0};
};

void test_tracker_record_coalesce_cap_and_expiry() {
    AttackAlertTracker tracker;
    ASSERT_TRUE(tracker.empty());
    ASSERT_FALSE(tracker.has_visible_pulse(1000u));

    // First alert records and allows audio
    ASSERT_TRUE(tracker.record_alert(320, 320, 0u, false, AttackAlertKind::UnitDamaged, 1000u));
    ASSERT_EQ(tracker.count(), 1u);
    const uint64_t first_cluster = tracker.at(0).cluster_id;
    ASSERT_EQ(tracker.at(0).first_ms, 1000u);
    ASSERT_EQ(tracker.at(0).last_event_ms, 1000u);

    // Nearby alert within 6 tiles (192 px) coalesces without growing count, keeps first_ms steady, and throttles audio (<3s)
    ASSERT_FALSE(tracker.record_alert(320 + 160, 320 + 64, 0u, false, AttackAlertKind::UnitDamaged, 1500u));
    ASSERT_EQ(tracker.count(), 1u);
    ASSERT_EQ(tracker.at(0).cluster_id, first_cluster);
    ASSERT_EQ(tracker.at(0).world_x, 480);
    ASSERT_EQ(tracker.at(0).world_y, 384);
    ASSERT_EQ(tracker.at(0).first_ms, 1000u);       // continuous phase (no stutter)
    ASSERT_EQ(tracker.at(0).last_event_ms, 1500u);  // refreshed recency

    // Visual pulse stays visible up to 3.5s after last_event_ms (1500 + 3500 = 5000)
    ASSERT_TRUE(tracker.has_visible_pulse(5000u));
    ASSERT_FALSE(tracker.has_visible_pulse(5001u));

    // Coalescing after pulse finished (>= 3.5s since last_event_ms) while still in 8s retention resets first_ms & plays audio (>= 3s)
    ASSERT_TRUE(tracker.record_alert(490, 390, 0u, false, AttackAlertKind::HillRaided, 5200u));
    ASSERT_EQ(tracker.count(), 1u);
    ASSERT_EQ(tracker.at(0).cluster_id, first_cluster);
    ASSERT_EQ(tracker.at(0).first_ms, 5200u);
    ASSERT_EQ(tracker.at(0).last_event_ms, 5200u);
    ASSERT_TRUE(tracker.at(0).kind == AttackAlertKind::HillRaided);
    ASSERT_TRUE(tracker.has_visible_pulse(5200u));

    // Distinct locations (> 6 tiles apart) push to front and cap at kMaxAttackAlerts (4)
    ASSERT_FALSE(tracker.record_alert(1000, 320, 0u, false, AttackAlertKind::UnitDamaged, 6000u));  // audio throttled
    ASSERT_FALSE(tracker.record_alert(1500, 320, 1u, true, AttackAlertKind::UnitDamaged, 6500u));   // audio throttled
    ASSERT_FALSE(tracker.record_alert(320, 1200, 0u, false, AttackAlertKind::HillFired, 7000u));    // audio throttled
    ASSERT_EQ(tracker.count(), 4u);
    ASSERT_EQ(tracker.at(0).world_y, 1200);
    ASSERT_EQ(tracker.at(3).world_x, 490);  // oldest still retained

    // 5th distinct alert evicts oldest; >= 3s since last audio (5200 -> 8200) re-enables audio
    ASSERT_TRUE(tracker.record_alert(1800, 1500, 0u, false, AttackAlertKind::UnitDamaged, 8200u));
    ASSERT_EQ(tracker.count(), 4u);
    ASSERT_EQ(tracker.at(0).world_x, 1800);
    ASSERT_EQ(tracker.at(3).world_x, 1000);  // (490, 390) evicted

    // Alerts expire strictly after 8s from last_event_ms
    tracker.prune(14000u);  // 14000 - 6000 == 8000 (retained)
    ASSERT_EQ(tracker.count(), 4u);
    tracker.prune(14001u);  // 6000 expired
    ASSERT_EQ(tracker.count(), 3u);
    tracker.prune(16201u);  // all expired (latest was 8200)
    ASSERT_TRUE(tracker.empty());
}

void test_tracker_ally_filtering_fow_and_hill_events() {
    AttackAlertTracker tracker;
    sim::WorldState world = make_test_world(40u, 40u, true);
    world.anthills.push_back(make_hill(0u, 4u, 4u));    // Own hill (team 0)
    world.anthills.push_back(make_hill(1u, 28u, 4u));   // Ally hill (team 1)
    world.anthills.push_back(make_hill(2u, 28u, 28u));  // Enemy hill (team 2)
    set_allies(world, 0u, 1u, true);

    // Reveal vision around own hill (4,4) and allied hill (28,4), leaving enemy hill (28,28) shrouded
    for (int32_t dy = -4; dy <= 7; ++dy) {
        for (int32_t dx = -4; dx <= 7; ++dx) {
            set_tile_visible(world, 4 + dx, 4 + dy, 2u);
            set_tile_visible(world, 28 + dx, 4 + dy, 2u);
        }
    }

    world.ants.push_back(make_ant(1u, 0u, 10, 10, 10u));  // Own ant
    world.ants.push_back(make_ant(2u, 1u, 25, 10, 10u));  // Allied ant
    world.ants.push_back(make_ant(3u, 2u, 12, 10, 10u));  // Visible enemy ant
    world.ants.push_back(make_ant(4u, 2u, 31, 6, 10u));   // Enemy thief near allied hill
    world.ants.push_back(make_ant(5u, 3u, 31, 30, 10u));  // Hidden enemy thief at enemy hill

    // Tick 1: baseline establishes initial HP and hill state with zero alerts
    ASSERT_FALSE(tracker.on_tick(world, 1u, 1000u, 0u));
    ASSERT_TRUE(tracker.empty());

    // Tick 2: Enemy ant (team 2) takes damage -> MUST NOT trigger alert!
    world.ants[2].hp = 7u;
    ASSERT_FALSE(tracker.on_tick(world, 2u, 1050u, 0u));
    ASSERT_TRUE(tracker.empty());

    // Tick 3: Own ant (team 0) takes damage -> triggers alert (is_ally == false)
    world.ants[0].hp = 8u;
    ASSERT_TRUE(tracker.on_tick(world, 3u, 1100u, 0u));
    ASSERT_EQ(tracker.count(), 1u);
    ASSERT_EQ(tracker.at(0).team_id, 0u);
    ASSERT_FALSE(tracker.at(0).is_ally);
    ASSERT_TRUE(tracker.at(0).kind == AttackAlertKind::UnitDamaged);

    // Tick 4: Allied ant (team 1) takes damage -> triggers ally alert (is_ally == true)
    world.ants[1].hp = 9u;
    (void)tracker.on_tick(world, 4u, 4200u, 0u);
    ASSERT_EQ(tracker.count(), 2u);
    ASSERT_EQ(tracker.at(0).team_id, 1u);
    ASSERT_TRUE(tracker.at(0).is_ally);
    ASSERT_EQ(tracker.at(0).world_x, 25 * 32 + 16);

    // Tick 5: Break alliance with team 1 -> subsequent damage on team 1 MUST NOT alert
    set_allies(world, 0u, 1u, false);
    world.ants[1].hp = 6u;
    ASSERT_FALSE(tracker.on_tick(world, 5u, 4250u, 0u));
    ASSERT_EQ(tracker.count(), 2u);
    ASSERT_EQ(tracker.at(0).last_event_ms, 4200u);

    // Restore alliance for hill raid & fire tests
    set_allies(world, 0u, 1u, true);

    // Tick 6: Hidden enemy thief raids enemy hill (28,28) in FoW -> MUST NOT alert (zero FoW leak)
    world.ants[4].action = sim::AntUnit::kActionRaid;
    world.ants[4].target_team_id = 2u;
    ASSERT_FALSE(tracker.on_tick(world, 6u, 4300u, 0u));
    ASSERT_EQ(tracker.count(), 2u);

    // Tick 7: Visible enemy thief raids ALLIED hill (team 1 at 28,4) -> triggers HillRaided at hill center
    world.ants[3].action = sim::AntUnit::kActionRaid;
    world.ants[3].target_team_id = 1u;
    (void)tracker.on_tick(world, 7u, 7500u, 0u);
    ASSERT_EQ(tracker.count(), 3u);
    ASSERT_TRUE(tracker.at(0).kind == AttackAlertKind::HillRaided);
    ASSERT_TRUE(tracker.at(0).is_ally);
    ASSERT_EQ(tracker.at(0).team_id, 1u);
    ASSERT_EQ(tracker.at(0).world_x, 28 * 32 + 64);
    ASSERT_EQ(tracker.at(0).world_y, 4 * 32 + 64);

    // Tick 8: Staying in kActionRaid does not re-trigger every tick
    ASSERT_FALSE(tracker.on_tick(world, 8u, 11000u, 0u));
    ASSERT_EQ(tracker.at(0).last_event_ms, 7500u);

    // Tick 9: Own defensive fire wall next to own hill (4,4) -> MUST NOT alert
    const size_t own_fire_idx = static_cast<size_t>(3u) * world.width + 5u;
    world.cells[own_fire_idx].interactive_id = sim::TILE_FIREWALL;
    world.cells[own_fire_idx].interactive_owner = 0u;
    ASSERT_FALSE(tracker.on_tick(world, 9u, 11050u, 0u));
    ASSERT_EQ(tracker.at(0).last_event_ms, 7500u);

    // Tick 10: Hostile fire wall placed around own hill (tile 6, 8 — within 2 tiles of 4..7 x 4..7) -> triggers HillFired!
    const size_t enemy_fire_idx = static_cast<size_t>(8u) * world.width + 6u;
    world.cells[enemy_fire_idx].interactive_id = sim::TILE_FIREWALL;
    world.cells[enemy_fire_idx].interactive_owner = 2u;
    ASSERT_TRUE(tracker.on_tick(world, 10u, 11100u, 0u));
    ASSERT_TRUE(tracker.at(0).kind == AttackAlertKind::HillFired);
    ASSERT_FALSE(tracker.at(0).is_ally);
    ASSERT_EQ(tracker.at(0).world_x, 6 * 32 + 16);
    ASSERT_EQ(tracker.at(0).world_y, 8 * 32 + 16);

    // Tick 11: Same fire wall stays lit -> does NOT re-trigger
    ASSERT_FALSE(tracker.on_tick(world, 11u, 14500u, 0u));
    ASSERT_EQ(tracker.at(0).last_event_ms, 11100u);

    // Tick jump (>10 ticks, e.g., catch-up/rejoin) resets baselines cleanly with no false alerts
    world.ants[0].hp = 2u;
    ASSERT_FALSE(tracker.on_tick(world, 40u, 16000u, 0u));
    ASSERT_TRUE(tracker.empty());
}

void test_spacebar_cycling_and_preemption() {
    AttackAlertTracker tracker;
    AttackAlert target{};
    ASSERT_FALSE(tracker.next_jump_target(1000u, target));

    tracker.record_alert(100, 100, 0u, false, AttackAlertKind::UnitDamaged, 1000u);  // A
    tracker.record_alert(500, 100, 0u, false, AttackAlertKind::UnitDamaged, 1200u);  // B
    tracker.record_alert(900, 100, 1u, true, AttackAlertKind::HillRaided, 1400u);    // C (newest)
    ASSERT_EQ(tracker.count(), 3u);

    // Rapid presses within 2.5s cycle C -> B -> A -> C
    ASSERT_TRUE(tracker.next_jump_target(1500u, target));
    ASSERT_EQ(target.world_x, 900);
    ASSERT_TRUE(tracker.next_jump_target(2100u, target));
    ASSERT_EQ(target.world_x, 500);
    ASSERT_TRUE(tracker.next_jump_target(2800u, target));
    ASSERT_EQ(target.world_x, 100);
    ASSERT_TRUE(tracker.next_jump_target(3400u, target));
    ASSERT_EQ(target.world_x, 900);

    // Ongoing combat coalescing into C (head cluster_id unchanged) still allows cycling to B!
    tracker.record_alert(920, 110, 1u, true, AttackAlertKind::HillRaided, 3500u);
    ASSERT_TRUE(tracker.next_jump_target(3600u, target));
    ASSERT_EQ(target.world_x, 500);

    // Brand-new distinct alert D arrives at head -> next press jumps directly to D
    tracker.record_alert(1400, 100, 0u, false, AttackAlertKind::UnitDamaged, 3700u);
    ASSERT_TRUE(tracker.next_jump_target(3800u, target));
    ASSERT_EQ(target.world_x, 1400);

    // After > 2.5s quiet gap, next press starts fresh at index 0 (D) again
    ASSERT_TRUE(tracker.next_jump_target(3900u, target));
    ASSERT_EQ(target.world_x, 920);  // cycled to C
    ASSERT_TRUE(tracker.next_jump_target(6500u, target));  // 6500 - 3900 = 2600 > 2500
    ASSERT_EQ(target.world_x, 1400);
}

void test_hud_spacebar_centering_chat_modal_and_replay_exclusion() {
    sim::SimulationEngine sim;
    sim.init_test_world(60u, 60u, 100, 60000);
    const uint32_t my_ant = sim.spawn_unit(0u, sim::AntType::Combat, sim::TileCoord{5, 5});

    HUD hud;
    hud.set_modern_3d_hud(true);
    hud.init(0u, false);
    hud.select_ant(my_ant, false);

    ViewportCamera cam{};
    cam.viewport_w = 640;
    cam.viewport_h = 480;
    cam.center_on(100, 100, 60u, 60u);

    // Seed two distinct alerts on the 60x60 (1920x1920 px) map
    hud.set_attack_alert_clock_ms(1000u);
    hud.record_attack_alert(1200, 900, 0u, false, AttackAlertKind::UnitDamaged);  // older
    hud.set_attack_alert_clock_ms(1400u);
    hud.record_attack_alert(600, 1400, 1u, true, AttackAlertKind::HillRaided);    // newer

    // 1. 3D mode with chat closed: Spacebar centers on newest alert (600, 1400) and keeps ant selection!
    ASSERT_FALSE(hud.chat_takes_text());
    ASSERT_TRUE(hud.handle_key_down(SDLK_SPACE, sim, cam, SDL_KMOD_NONE, false));
    ASSERT_EQ(cam.centre_world_x(), 600);
    ASSERT_EQ(cam.centre_world_y(), 1400);
    ASSERT_EQ(hud.get_selected_ant_id(), my_ant);

    // Held-key repeat MUST NOT rapidly cycle away from (600, 1400)
    ASSERT_TRUE(hud.handle_key_down(SDLK_SPACE, sim, cam, SDL_KMOD_NONE, true));
    ASSERT_EQ(cam.centre_world_x(), 600);
    ASSERT_EQ(cam.centre_world_y(), 1400);

    // Second fresh press within 2.5s cycles to older alert (1200, 900)
    hud.set_attack_alert_clock_ms(2000u);
    ASSERT_TRUE(hud.handle_key_down(SDLK_SPACE, sim, cam, SDL_KMOD_NONE, false));
    ASSERT_EQ(cam.centre_world_x(), 1200);
    ASSERT_EQ(cam.centre_world_y(), 900);

    // 2. Open 3D chat with Enter: Spacebar types ' ' into chat and MUST NOT move camera
    cam.center_on(200, 200, 60u, 60u);
    const int32_t cam_x_before_chat = cam.centre_world_x();
    const int32_t cam_y_before_chat = cam.centre_world_y();
    ASSERT_TRUE(hud.handle_key_down(SDLK_RETURN, sim, cam, SDL_KMOD_NONE, false));
    ASSERT_TRUE(hud.chat_takes_text());
    ASSERT_TRUE(hud.handle_key_down(SDLK_SPACE, sim, cam, SDL_KMOD_NONE, false));
    ASSERT_EQ(hud.get_chat_input(), std::string(" "));
    ASSERT_EQ(cam.centre_world_x(), cam_x_before_chat);
    ASSERT_EQ(cam.centre_world_y(), cam_y_before_chat);
    ASSERT_TRUE(hud.handle_key_down(SDLK_ESCAPE, sim, cam, SDL_KMOD_NONE, false));  // close chat
    ASSERT_FALSE(hud.chat_takes_text());

    // 3. Modal open (Quit dialog): Spacebar MUST NOT move camera
    hud.open_quit_dialog();
    ASSERT_TRUE(hud.is_modal_open());
    ASSERT_TRUE(hud.handle_key_down(SDLK_SPACE, sim, cam, SDL_KMOD_NONE, false));
    ASSERT_EQ(cam.centre_world_x(), cam_x_before_chat);
    ASSERT_EQ(cam.centre_world_y(), cam_y_before_chat);
    hud.close_quit_dialog();

    // 4. Replay / spectator (view_only): Spacebar MUST NOT jump camera
    hud.set_view_only(true);
    ASSERT_TRUE(hud.handle_key_down(SDLK_SPACE, sim, cam, SDL_KMOD_NONE, false));
    ASSERT_EQ(cam.centre_world_x(), cam_x_before_chat);
    ASSERT_EQ(cam.centre_world_y(), cam_y_before_chat);
    hud.set_view_only(false);

    // 5. Rebound hotkey (F4): bare Space does not jump, F4 jumps cleanly
    HotkeyMap custom;
    ASSERT_TRUE(custom.set_from_string(HotkeyAction::JumpAttackAlert, "F4").status == HotkeyBindStatus::Bound);
    hud.set_hotkeys(&custom);
    hud.set_attack_alert_clock_ms(5000u);  // > 2.5s since last jump -> resets to newest (600, 1400)
    ASSERT_FALSE(hud.handle_key_down(SDLK_SPACE, sim, cam, SDL_KMOD_NONE, false));
    ASSERT_EQ(cam.centre_world_x(), cam_x_before_chat);
    ASSERT_TRUE(hud.handle_key_down(SDLK_F4, sim, cam, SDL_KMOD_NONE, false));
    ASSERT_EQ(cam.centre_world_x(), 600);
    ASSERT_EQ(cam.centre_world_y(), 1400);
}

void test_audio_synth_and_application_live_match_integration() {
    // 1. Dedicated synthesized audio cue exists, plays, and respects volume/mute controls
    AudioMixer mixer;
    mixer.set_headless_mode(true);
    ASSERT_GT(mixer.sound_sample_count(kAttackAlertSoundId), 0u);
    std::vector<AudioMixer::SoundStart> starts;
    mixer.set_start_log(&starts);
    const int loud_ch = mixer.play_sfx(kAttackAlertSoundId, 0.55f, 185, false, 0);
    ASSERT_GE(loud_ch, 0);
    ASSERT_EQ(starts.size(), 1u);
    ASSERT_EQ(starts[0].sound_id, kAttackAlertSoundId);
    float loud_l = 0.0f;
    float loud_r = 0.0f;
    ASSERT_TRUE(mixer.channel_volumes(loud_ch, loud_l, loud_r));
    ASSERT_GT(loud_l, 0.0f);
    ASSERT_GT(loud_r, 0.0f);
    const std::vector<int16_t> loud_pcm = mixer.render_frames(512u);
    int32_t peak_loud = 0;
    for (int16_t s : loud_pcm) peak_loud = std::max<int32_t>(peak_loud, std::abs(static_cast<int32_t>(s)));
    ASSERT_GT(peak_loud, 100);

    // Respects Sound Volume == 0 (mute -> zero gain and silent PCM output)
    mixer.stop_all();
    mixer.set_sound_volume(0);
    const int muted_ch = mixer.play_sfx(kAttackAlertSoundId, 0.55f, 185, false, 0);
    ASSERT_GE(muted_ch, 0);
    float muted_l = 1.0f;
    float muted_r = 1.0f;
    ASSERT_TRUE(mixer.channel_volumes(muted_ch, muted_l, muted_r));
    ASSERT_EQ(muted_l, 0.0f);
    ASSERT_EQ(muted_r, 0.0f);
    const std::vector<int16_t> muted_pcm = mixer.render_frames(512u);
    int32_t peak_muted = 0;
    for (int16_t s : muted_pcm) peak_muted = std::max<int32_t>(peak_muted, std::abs(static_cast<int32_t>(s)));
    ASSERT_EQ(peak_muted, 0);
    mixer.stop_all();
    mixer.set_sound_volume(100);

    // 2. End-to-end live headless Application match: real damage records alert + plays throttled audio + Spacebar centers camera
    SDL_SetHint(SDL_HINT_VIDEO_DRIVER, "dummy");
    SDL_SetHint(SDL_HINT_AUDIO_DRIVER, "dummy");

    ApplicationConfig cfg;
    cfg.headless = true;
    cfg.start_in_map_select = false;
    cfg.lan_port = 0;
    cfg.anim_meta_path = std::string(ANTS_SOURCE_DIR) + "/assets/metadata/anim_meta.bin";
    cfg.maps_dir = std::string(ORIGINAL_ASSETS_DIR) + "/Maps";
    cfg.midi_path = std::string(ANTS_SOURCE_DIR) + "/assets/audio/midi/INTRO.MID";
    cfg.default_map_path = std::string(ANTS_SOURCE_DIR) + "/assets/maps/TINY.LVL";
    cfg.random_seed = 239u;

    Application app;
    ASSERT_TRUE(app.init(cfg));
    app.hud().dismiss_match_start_modal();
    app.hud().set_modern_3d_hud(true);

    std::vector<AudioMixer::SoundStart> app_starts;
    app.audio_mixer().set_start_log(&app_starts);

    // Step baseline ticks so alert tracker initializes cleanly
    for (int i = 0; i < 3; ++i) {
        app.update_simulation(0.05f);
    }
    ASSERT_TRUE(app.hud().attack_alerts().empty());

    // Place a friendly ant and an enemy combat ant adjacent on clear ground and order an attack
    const uint32_t gw = app.sim().grid().width();
    const uint32_t gh = app.sim().grid().height();
    sim::TileCoord friendly_tile{static_cast<int32_t>(gw / 2u), static_cast<int32_t>(gh / 2u)};
    sim::TileCoord enemy_tile{friendly_tile.x + 1, friendly_tile.y};
    for (int32_t ty = 3; ty + 3 < static_cast<int32_t>(gh); ++ty) {
        bool found = false;
        for (int32_t tx = 3; tx + 4 < static_cast<int32_t>(gw); ++tx) {
            const auto& c0 = app.sim().grid().get_cell(sim::TileCoord{tx, ty});
            const auto& c1 = app.sim().grid().get_cell(sim::TileCoord{tx + 1, ty});
            if (c0.terrain_type != sim::TERRAIN_WATER && !app.sim().grid().is_solid_object(sim::TileCoord{tx, ty}) &&
                c1.terrain_type != sim::TERRAIN_WATER && !app.sim().grid().is_solid_object(sim::TileCoord{tx + 1, ty}) &&
                !app.sim().grid().has_fire_at(sim::TileCoord{tx, ty}) &&
                !app.sim().grid().has_fire_at(sim::TileCoord{tx + 1, ty})) {
                friendly_tile = sim::TileCoord{tx, ty};
                enemy_tile = sim::TileCoord{tx + 1, ty};
                found = true;
                break;
            }
        }
        if (found) break;
    }

    const uint32_t victim_id = app.sim().spawn_unit(0u, sim::AntType::Worker, friendly_tile);
    const uint32_t attacker_id = app.sim().spawn_unit(1u, sim::AntType::Combat, enemy_tile);
    const int32_t fight_wx = friendly_tile.x * 32 + 16;
    const int32_t fight_wy = friendly_tile.y * 32 + 16;

    // Issue #469: When Attack Alerts is ON and camera is centered on the fight:
    //   - Visual minimap alert pulse STILL records/shows on the minimap
    //   - Alert audio cue (kAttackAlertSoundId) is SUPPRESSED while the camera viewport box covers the fight
    app.renderer().camera().set_zoom(2.0f, app.renderer().camera().viewport_w / 2, app.renderer().camera().viewport_h / 2, gw, gh);
    app.renderer().camera().center_on(fight_wx, fight_wy, gw, gh);
    ASSERT_TRUE(app.renderer().is_world_point_in_camera_viewport(fight_wx, fight_wy));
    app.update_simulation(0.05f);  // baseline sees newly spawned ants

    const auto find_unit_hp = [&](uint32_t uid) -> int32_t {
        for (const auto& u : app.sim().get_world_state().ants) {
            if (u.id == uid) return static_cast<int32_t>(u.hp);
        }
        return -1;
    };
    const int32_t initial_hp = find_unit_hp(victim_id);
    ASSERT_GT(initial_hp, 1);

    sim::AntOrder atk{};
    atk.ant_id = attacker_id;
    atk.type = sim::OrderType::Attack;
    atk.target_x = friendly_tile.x;
    atk.target_y = friendly_tile.y;
    atk.target_entity_id = static_cast<int32_t>(victim_id);
    app.sim().issue_order(atk);
    for (int i = 0; i < 40 && find_unit_hp(victim_id) == initial_hp; ++i) {
        app.update_simulation(0.05f);
    }
    ASSERT_LT(find_unit_hp(victim_id), initial_hp);
    ASSERT_FALSE(app.hud().attack_alerts().empty());
    ASSERT_TRUE(app.hud().attack_alerts().has_visible_pulse(app.hud().attack_alert_clock_ms()));
    for (const auto& s : app_starts) {
        ASSERT_NE(s.sound_id, kAttackAlertSoundId);
    }

    // Panning camera to opposite corner after the witnessed hit must NOT retroactively fire a stale audio cue,
    // and once a fresh hit lands outside the camera viewport box, BOTH visual pulse and audio cue fire!
    const int32_t far_wx = (friendly_tile.x < static_cast<int32_t>(gw / 2u)) ? static_cast<int32_t>(gw) * 32 : 0;
    const int32_t far_wy = (friendly_tile.y < static_cast<int32_t>(gh / 2u)) ? static_cast<int32_t>(gh) * 32 : 0;
    app.renderer().camera().center_on(far_wx, far_wy, gw, gh);
    ASSERT_FALSE(app.renderer().is_world_point_in_camera_viewport(fight_wx, fight_wy));

    const uint32_t v2 = app.sim().spawn_unit(0u, sim::AntType::Worker, friendly_tile);
    const uint32_t attacker2 = app.sim().spawn_unit(1u, sim::AntType::Combat, enemy_tile);
    app.update_simulation(0.05f);  // baseline for v2 while panned away (zero new damage -> still zero alert audio)
    for (const auto& s : app_starts) {
        ASSERT_NE(s.sound_id, kAttackAlertSoundId);
    }

    const int32_t v2_initial_hp = find_unit_hp(v2);
    ASSERT_GT(v2_initial_hp, 1);
    atk.ant_id = attacker2;
    atk.target_entity_id = static_cast<int32_t>(v2);
    app.sim().issue_order(atk);
    for (int i = 0; i < 40 && find_unit_hp(v2) == v2_initial_hp; ++i) {
        app.update_simulation(0.05f);
    }
    ASSERT_LT(find_unit_hp(v2), v2_initial_hp);
    ASSERT_FALSE(app.hud().attack_alerts().empty());

    bool saw_alert_sound = false;
    for (const auto& s : app_starts) {
        if (s.sound_id == kAttackAlertSoundId) {
            saw_alert_sound = true;
            break;
        }
    }
    ASSERT_TRUE(saw_alert_sound);

    // Press Spacebar while panned away -> camera snaps toward the off-screen attack location
    const int32_t alert_wx = app.hud().attack_alerts().at(0).world_x;
    const int32_t alert_wy = app.hud().attack_alerts().at(0).world_y;
    app.renderer().camera().center_on(far_wx, far_wy, gw, gh);

    SDL_KeyboardEvent space_ev{};
    space_ev.type = SDL_EVENT_KEY_DOWN;
    space_ev.key = SDLK_SPACE;
    space_ev.mod = SDL_KMOD_NONE;
    app.handle_key_down(space_ev);

    ViewportCamera expected = app.renderer().camera();
    expected.center_on(alert_wx, alert_wy, gw, gh);
    ASSERT_EQ(app.renderer().camera().centre_world_x(), expected.centre_world_x());
    ASSERT_EQ(app.renderer().camera().centre_world_y(), expected.centre_world_y());

    // Open chat input with Enter -> pressing Spacebar does NOT re-center camera
    SDL_KeyboardEvent enter_ev{};
    enter_ev.type = SDL_EVENT_KEY_DOWN;
    enter_ev.key = SDLK_RETURN;
    app.handle_key_down(enter_ev);
    ASSERT_TRUE(app.hud().chat_takes_text());

    app.renderer().camera().center_on(0, 0, gw, gh);
    const int32_t cx_before = app.renderer().camera().centre_world_x();
    const int32_t cy_before = app.renderer().camera().centre_world_y();
    app.handle_key_down(space_ev);
    ASSERT_EQ(app.renderer().camera().centre_world_x(), cx_before);
    ASSERT_EQ(app.renderer().camera().centre_world_y(), cy_before);

    // Close chat input, toggle Attack Alerts OFF in Settings -> immediately clears active alerts
    // and completely suppresses both visual pulses and audio cues for subsequent off-screen attacks!
    app.handle_key_down(enter_ev);
    ASSERT_FALSE(app.hud().chat_takes_text());
    app.renderer().camera().center_on(far_wx, far_wy, gw, gh);
    ASSERT_TRUE(app.game_menu_set(game_menu::kAttackAlerts, 0, false));
    ASSERT_EQ(app.game_menu_get(game_menu::kAttackAlerts), 0);
    ASSERT_TRUE(app.hud().attack_alerts().empty());

    app_starts.clear();
    const uint32_t v3 = app.sim().spawn_unit(0u, sim::AntType::Worker, friendly_tile);
    const uint32_t attacker3 = app.sim().spawn_unit(1u, sim::AntType::Combat, enemy_tile);
    app.update_simulation(0.05f);
    const int32_t v3_initial_hp = find_unit_hp(v3);
    ASSERT_GT(v3_initial_hp, 1);
    atk.ant_id = attacker3;
    atk.target_entity_id = static_cast<int32_t>(v3);
    app.sim().issue_order(atk);
    for (int i = 0; i < 40 && find_unit_hp(v3) == v3_initial_hp; ++i) {
        app.update_simulation(0.05f);
    }
    ASSERT_LT(find_unit_hp(v3), v3_initial_hp);
    ASSERT_TRUE(app.hud().attack_alerts().empty());
    for (const auto& s : app_starts) {
        ASSERT_NE(s.sound_id, kAttackAlertSoundId);
    }

    // Turning Attack Alerts back ON starts cleanly from current baseline without firing stale historical hits
    ASSERT_TRUE(app.game_menu_set(game_menu::kAttackAlerts, 1, false));
    ASSERT_EQ(app.game_menu_get(game_menu::kAttackAlerts), 1);
    app.update_simulation(0.05f);
    ASSERT_TRUE(app.hud().attack_alerts().empty());

    app.audio_mixer().set_start_log(nullptr);
    app.shutdown();
}

void test_radar_pulse_rendering_2d_and_3d() {
    assets::AssetArchive archive;
    sim::WorldState world = make_test_world(40u, 40u, false);
    ViewportCamera cam{};
    cam.viewport_w = 640;
    cam.viewport_h = 480;

    auto count_radar_clipped_fills = [](const RecordingRadarRenderer& r, const LayoutRect& rect) -> size_t {
        size_t n = 0u;
        for (const auto& f : r.fills) {
            if (f.clipped && f.clip_x == rect.x && f.clip_y == rect.y && f.clip_w == rect.w && f.clip_h == rect.h) {
                ++n;
            }
        }
        return n;
    };

    for (const bool modern_3d : {false, true}) {
        HUD hud;
        hud.set_layout(modern_3d ? ScreenLayout::full_bleed_size(960, 540) : ScreenLayout::classic());
        hud.set_modern_3d_hud(modern_3d);
        hud.init(0u, false);
        const LayoutRect mini = hud.minimap_rect_for_map(40, 40);

        // Baseline render without alerts
        RecordingRadarRenderer base;
        hud.render(base, archive, world, cam);
        const size_t base_radar_fills = count_radar_clipped_fills(base, mini);

        // Record own unit alert + ally hill raid alert
        hud.set_attack_alert_clock_ms(1000u);
        hud.record_attack_alert(200, 200, 0u, false, AttackAlertKind::UnitDamaged);
        hud.record_attack_alert(960, 800, 1u, true, AttackAlertKind::HillRaided);
        hud.set_attack_alert_clock_ms(1600u);

        RecordingRadarRenderer pulsed;
        hud.render(pulsed, archive, world, cam);
        const size_t pulsed_radar_fills = count_radar_clipped_fills(pulsed, mini);
        ASSERT_GT(pulsed_radar_fills, base_radar_fills);

        // After 3.5s pulse expiry (still inside 8s retention), minimap draws zero alert pulse pixels
        hud.set_attack_alert_clock_ms(1000u + kAttackAlertPulseDurationMs + 100u);
        ASSERT_FALSE(hud.attack_alerts().empty());
        ASSERT_FALSE(hud.attack_alerts().has_visible_pulse(hud.attack_alert_clock_ms()));

        RecordingRadarRenderer expired;
        hud.render(expired, archive, world, cam);
        const size_t expired_radar_fills = count_radar_clipped_fills(expired, mini);
        ASSERT_EQ(expired_radar_fills, base_radar_fills);
    }
}

void test_camera_viewport_audio_suppression_and_mixed_fights() {
    // 1. Screen-space viewport box helper checks exact camera viewport bounds [view_x, view_x + view_w) x [view_y, view_y + view_h)
    ASSERT_TRUE(is_screen_point_in_viewport_box(480, 270, 0, 0, 960, 540));
    ASSERT_TRUE(is_screen_point_in_viewport_box(0, 0, 0, 0, 960, 540));
    ASSERT_TRUE(is_screen_point_in_viewport_box(959, 539, 0, 0, 960, 540));
    ASSERT_FALSE(is_screen_point_in_viewport_box(-1, 270, 0, 0, 960, 540));
    ASSERT_FALSE(is_screen_point_in_viewport_box(960, 270, 0, 0, 960, 540));
    ASSERT_FALSE(is_screen_point_in_viewport_box(480, -1, 0, 0, 960, 540));
    ASSERT_FALSE(is_screen_point_in_viewport_box(480, 540, 0, 0, 960, 540));
    ASSERT_FALSE(is_screen_point_in_viewport_box(0, 0, 0, 0, 0, 540));

    // 2. Tracker + ViewportCamera / Camera3D projection:
    //    - On-screen UnitDamaged, HillRaided, and HillFired STILL record visual minimap alert pulses,
    //      while suppressing ONLY the audio cue (and preserving the 3s audio cooldown for off-screen fights!).
    //    - Baselines advance so panning away later does NOT retroactively trigger stale audio cues.
    //    - Off-screen attacks fire BOTH visual minimap pulse and audio cue immediately!
    sim::WorldState world = make_test_world(60u, 60u, false);
    world.anthills.push_back(make_hill(0u, 6u, 6u));    // Own hill near top-left (center 256, 256)
    world.anthills.push_back(make_hill(1u, 48u, 48u));  // Allied hill near bottom-right (center 1600, 1600)
    set_allies(world, 0u, 1u, true);

    world.ants.push_back(make_ant(1u, 0u, 8, 8, 10u));    // On-screen own ant (272, 272)
    world.ants.push_back(make_ant(2u, 0u, 50, 50, 10u));  // Off-screen own ant (1616, 1616)
    world.ants.push_back(make_ant(3u, 2u, 7, 7, 10u));    // Enemy thief at own hill (on-screen)
    world.ants.push_back(make_ant(4u, 2u, 49, 49, 10u));  // Enemy thief at allied hill (off-screen)

    ViewportCamera cam{};
    cam.view_x = 0;
    cam.view_y = 0;
    cam.viewport_w = 640;
    cam.viewport_h = 480;
    cam.center_on(272, 272, 60u, 60u);  // camera origin (0, 0), covers [0..640) x [0..480)

    const auto in_camera_pred = [&](int32_t wx, int32_t wy) noexcept -> bool {
        const render3d::Camera3D c3 = render3d::Camera3D::from_viewport_camera(cam);
        int32_t sx = 0;
        int32_t sy = 0;
        if (!c3.world_to_screen_px(wx, wy, sx, sy)) return false;
        return is_screen_point_in_viewport_box(sx, sy, c3.view.x, c3.view.y, c3.view.w, c3.view.h);
    };

    HUD hud;
    hud.set_modern_3d_hud(true);
    hud.init(0u, false);

    // Baseline tick
    ASSERT_FALSE(hud.observe_attack_alerts(world, 1u, 1000u, in_camera_pred));
    ASSERT_TRUE(hud.attack_alerts().empty());

    // Tick 2: On-screen ant damage + on-screen Thief raid + on-screen hostile hill fire
    //         -> Visual minimap alert pulse IS recorded, audio cue IS suppressed (returns false)!
    world.ants[0].hp = 7u;
    world.ants[2].action = sim::AntUnit::kActionRaid;
    world.ants[2].target_team_id = 0u;
    const size_t near_fire = static_cast<size_t>(5u) * world.width + 5u;
    world.cells[near_fire].interactive_id = sim::TILE_FIREWALL;
    world.cells[near_fire].interactive_owner = 2u;

    ASSERT_FALSE(hud.observe_attack_alerts(world, 2u, 1050u, in_camera_pred));
    ASSERT_FALSE(hud.attack_alerts().empty());
    ASSERT_TRUE(hud.attack_alerts().has_visible_pulse(1050u));

    // Tick 3: Pan camera far away to (1000, 1000) without new damage -> NO retroactive stale audio cue!
    cam.center_on(1000, 1000, 60u, 60u);
    ASSERT_FALSE(hud.observe_attack_alerts(world, 3u, 1100u, in_camera_pred));

    // Tick 4: Re-center on (272, 272); simultaneous ON-SCREEN hit on ant 1 (7 -> 5 HP) + OFF-SCREEN hit on ant 2 (10 -> 8 HP)
    //         -> Both visual pulses are tracked AND off-screen hit plays audio immediately (3s audio cooldown wasn't wasted!)
    cam.center_on(272, 272, 60u, 60u);
    world.ants[0].hp = 5u;
    world.ants[1].hp = 8u;
    ASSERT_TRUE(hud.observe_attack_alerts(world, 4u, 1150u, in_camera_pred));
    ASSERT_EQ(hud.attack_alerts().count(), 2u);
    ASSERT_EQ(hud.attack_alerts().at(0).world_x, 50 * 32 + 16);
    ASSERT_EQ(hud.attack_alerts().at(0).world_y, 50 * 32 + 16);

    // Tick 5: Off-screen Thief raid on allied hill within 3s audio cooldown -> visual alert recorded, audio throttled
    world.ants[3].action = sim::AntUnit::kActionRaid;
    world.ants[3].target_team_id = 1u;
    ASSERT_FALSE(hud.observe_attack_alerts(world, 5u, 2000u, in_camera_pred));
    ASSERT_EQ(hud.attack_alerts().at(0).kind, AttackAlertKind::HillRaided);

    // Tick 6: Off-screen damage after 3s cooldown expires -> audio plays again!
    world.ants[1].hp = 4u;
    ASSERT_TRUE(hud.observe_attack_alerts(world, 6u, 5000u, in_camera_pred));
}

}  // namespace

int main(int argc, char* argv[]) {
    (void)argc;
    (void)argv;

    run_test_case("tracker_record_coalesce_cap_and_expiry", test_tracker_record_coalesce_cap_and_expiry);
    run_test_case("tracker_ally_filtering_fow_and_hill_events", test_tracker_ally_filtering_fow_and_hill_events);
    run_test_case("spacebar_cycling_and_preemption", test_spacebar_cycling_and_preemption);
    run_test_case("hud_spacebar_centering_chat_modal_and_replay_exclusion", test_hud_spacebar_centering_chat_modal_and_replay_exclusion);
    run_test_case("audio_synth_and_application_live_match_integration", test_audio_synth_and_application_live_match_integration);
    run_test_case("radar_pulse_rendering_2d_and_3d", test_radar_pulse_rendering_2d_and_3d);
    run_test_case("camera_viewport_audio_suppression_and_mixed_fights", test_camera_viewport_audio_suppression_and_mixed_fights);

    std::printf("\nTotal assertions: %d, failures: %d\n", g_assert_count, g_test_failures);
    return g_test_failures == 0 ? 0 : 1;
}
