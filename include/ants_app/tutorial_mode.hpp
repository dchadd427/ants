#pragma once

// Headless Interactive Tutorial Mode director & Authentic 1998 control hint formatter.
// Drives the two-track offline curriculum on assets/tutorial/TUTORIAL.LVL:
//   * Basic Track (9 core lessons: Select/Move, Food/Hatching, Power-Ups, Combat + Dropped Lunchboxes,
//     Bomber, Fire, Swimmer Island Rescue, Thief Heist, Teammate Pings)
//   * Advanced Tech Track (8 authentic 1998 pro drills: Walk Over PUs, Stand On PU, Guiding Ants to Eat
//     Faster, Lunchbox Duplication, Islands Bomb-Jump Food Round-Trip & 20% Duds, 2v1 Worker Ping-Pong,
//     Mud Humping Chase, Fire In Enemy Base)
//   * Graduation Sandbox & 187 Fight vs Easy Bots practice
// Uses SimulationEngine's scenario-only tutorial hooks (zero changes to normal match rules,
// zero network calls, zero SDL/GL dependencies — 100% unit-testable headless).

#include "ants_app/render3d/tutorial_beacons_3d.hpp"
#include "ants_app/tactical_ping.hpp"
#include "ants_sim/ant_unit.hpp"
#include "ants_sim/group_special.hpp"
#include "ants_sim/sim_engine.hpp"

#include <array>
#include <cstdint>
#include <string>
#include <vector>

namespace ants::app {

class HotkeyMap;

/// Control scheme identifier for Coach Card hints (extensible for future schemes).
enum class TutorialControlScheme : uint8_t {
    Authentic1998 = 0
};

/// Formats mouse/keyboard hint tokens for the active control scheme and live hotkey bindings.
class TutorialHintFormatter {
public:
    explicit TutorialHintFormatter(TutorialControlScheme scheme = TutorialControlScheme::Authentic1998,
                                   const HotkeyMap* hotkeys = nullptr) noexcept
        : scheme_(scheme), hotkeys_(hotkeys) {}

    TutorialControlScheme scheme() const noexcept { return scheme_; }
    void set_scheme(TutorialControlScheme scheme) noexcept { scheme_ = scheme; }
    void set_hotkeys(const HotkeyMap* hotkeys) noexcept { hotkeys_ = hotkeys; }
    const HotkeyMap* hotkeys() const noexcept { return hotkeys_; }

    const char* select_unit() const noexcept;
    const char* box_select() const noexcept;
    const char* move_order() const noexcept;
    const char* harvest_order() const noexcept;
    const char* attack_order() const noexcept;
    const char* special_order() const noexcept;
    const char* paint_drag() const noexcept;
    const char* paint_box() const noexcept;
    const char* paint_edit() const noexcept;
    const char* paint_promote() const noexcept;
    std::string home_hill_key() const;
    std::string select_hill() const;
    std::string stop_order() const;
    std::string health_marks_key() const;
    std::string quick_ping_key() const;
    std::string ping_wheel_key() const;
    const char* deselect_key() const noexcept;

private:
    TutorialControlScheme scheme_{TutorialControlScheme::Authentic1998};
    const HotkeyMap* hotkeys_{nullptr};
};

enum class TutorialTrack : uint8_t {
    Basic = 0,
    Advanced = 1,
    Sandbox = 2
};

enum class TutorialLessonId : uint8_t {
    // Basic Track (9 core lessons: 0..8)
    SelectAndMove = 0,
    FoodAndHatching = 1,
    PowerUpMastery = 2,
    CombatShowcase = 3,
    BomberAnt = 4,
    FireAnt = 5,
    SwimmerAnt = 6,
    ThiefHeist = 7,
    TacticalPings = 8,

    // Advanced Tech Track (8 pro 1998 drills: 9..16)
    AdvWalkOverPowerUp = 9,
    AdvStandOnPowerUp = 10,
    AdvGuideEating = 11,
    AdvLunchboxDup = 12,
    AdvBombJumpFood = 13,
    AdvWorkerPingPong = 14,
    AdvMudHumping = 15,
    AdvFireEnemyBase = 16,

    // Free-Practice Sandbox & Graduation hub (17)
    GraduationSandbox = 17,
    Count = 18
};

inline constexpr uint8_t kTutorialLessonCount = static_cast<uint8_t>(TutorialLessonId::Count);
inline constexpr uint8_t kBasicLessonCount = 9u;
inline constexpr uint8_t kAdvancedFirstIndex = 9u;
inline constexpr uint8_t kAdvancedLessonCount = 8u;
inline constexpr uint32_t kBasicCompleteMask = 0x001FFu;     // bits 0..8
inline constexpr uint32_t kAdvancedCompleteMask = 0x1FE00u;  // bits 9..16

struct TutorialLessonMeta {
    TutorialLessonId id{TutorialLessonId::SelectAndMove};
    TutorialTrack track{TutorialTrack::Basic};
    uint8_t track_index{0};
    const char* short_title{""};
    const char* subtitle{""};
};

const std::array<TutorialLessonMeta, kTutorialLessonCount>& tutorial_lesson_catalog() noexcept;
TutorialTrack tutorial_lesson_track(TutorialLessonId id) noexcept;

struct TutorialControlChip {
    std::string key_badge;
    std::string action_text;
};

enum class TutorialToastTone : uint8_t {
    InfoGold = 0,
    SuccessEmerald = 1,
    WarnCrimson = 2
};

enum class TutorialSfx : uint8_t {
    None = 0,
    StepComplete = 1,
    LessonComplete = 2,
    ToastWarn = 3,
    CantGoLock = 4,
    TrackGraduated = 5
};

enum class TutorialGraduationMode : uint8_t {
    None = 0,
    BasicComplete = 1,
    AdvancedComplete = 2
};

struct TutorialCameraRequest {
    bool requested{false};
    float target_tile_x{0.0f};
    float target_tile_y{0.0f};
    bool snap{false};
};

struct TutorialMarqueeGuide {
    bool active{false};
    int32_t min_tile_x{0};
    int32_t min_tile_y{0};
    int32_t max_tile_x{0};
    int32_t max_tile_y{0};
    std::string caption;
    bool tile_paint{false};  // True for Right-Drag tile paint demo (sweeps tile-center to tile-center)
};

/// Immutable snapshot of tutorial state consumed by TutorialOverlay3D and Renderer3D.
struct TutorialHudSnapshot {
    bool active{false};
    TutorialLessonId lesson{TutorialLessonId::SelectAndMove};
    TutorialTrack track{TutorialTrack::Basic};
    uint8_t lesson_index{0};
    uint8_t lesson_count{kTutorialLessonCount};
    uint8_t track_lesson_index{0};
    uint8_t track_lesson_count{kBasicLessonCount};
    uint8_t step_index{0};
    uint8_t step_count{1};
    uint32_t completed_mask{0};
    bool is_sandbox{false};
    bool basic_graduated{false};
    bool advanced_graduated{false};
    bool graduated{false};
    TutorialGraduationMode graduation_mode{TutorialGraduationMode::None};
    bool celebrating{false};
    std::string title;
    std::string objective;
    std::string tip;
    std::vector<TutorialControlChip> chips;
    std::string toast_text;
    TutorialToastTone toast_tone{TutorialToastTone::InfoGold};
    float toast_alpha{0.0f};
    bool has_primary_beacon{false};
    float primary_beacon_tx{0.0f};
    float primary_beacon_ty{0.0f};
    std::string primary_beacon_label;
    TutorialMarqueeGuide marquee_guide{};
    std::vector<render3d::TutorialBeacon3D> beacons;
};

/// Selection & HUD signals observed by TutorialDirector on each frame/tick.
struct TutorialSelectionView {
    std::vector<uint32_t> selected_ant_ids;
    int32_t selected_base_team_id{-1};
    bool is_multi_select{false};
    // Live multi-tile special paint & queue telemetry (Bomber, Fire Ant, Swimmer):
    bool special_painting{false};
    sim::PaintShape special_paint_shape{sim::PaintShape::Path};
    uint16_t special_paint_preview_count{0};
    sim::GroupSpecialKind special_queue_kind{sim::GroupSpecialKind::None};
    uint16_t special_queue_tile_count{0};
};

/// Pure headless state machine orchestrating Basic (9), Advanced (8), and Graduation Sandbox.
class TutorialDirector {
public:
    TutorialDirector() = default;

    /// Initializes the tutorial on an already-loaded TUTORIAL.LVL simulation and starts Basic Lesson 1.
    void start(sim::SimulationEngine& sim,
               TutorialControlScheme scheme = TutorialControlScheme::Authentic1998,
               const HotkeyMap* hotkeys = nullptr);
    void set_hotkeys(const HotkeyMap* hotkeys) noexcept { hints_.set_hotkeys(hotkeys); }
    void stop() noexcept;

    bool is_active() const noexcept { return active_; }
    TutorialLessonId current_lesson() const noexcept { return lesson_; }
    TutorialTrack current_track() const noexcept { return tutorial_lesson_track(lesson_); }
    uint8_t current_step() const noexcept { return step_; }
    uint32_t completed_mask() const noexcept { return completed_mask_; }
    bool is_sandbox() const noexcept { return lesson_ == TutorialLessonId::GraduationSandbox; }
    bool is_basic_graduated() const noexcept { return (completed_mask_ & kBasicCompleteMask) == kBasicCompleteMask; }
    bool is_advanced_graduated() const noexcept { return (completed_mask_ & kAdvancedCompleteMask) == kAdvancedCompleteMask; }
    TutorialGraduationMode graduation_mode() const noexcept { return graduation_mode_; }

    /// Navigates cleanly to any lesson (0..15) or restarts the active lesson / full tutorial / sandbox.
    void jump_to_lesson(sim::SimulationEngine& sim, TutorialLessonId id, bool snap_camera = false);
    void restart_lesson(sim::SimulationEngine& sim);
    void restart_tutorial(sim::SimulationEngine& sim);
    void skip_lesson(sim::SimulationEngine& sim);
    void request_focus_camera();

    /// Feeds drained simulation events from the most recent tick (called by Application::post_tick).
    void observe_audio_events(const std::vector<sim::AudioEvent>& events);
    void observe_news_events(const std::vector<sim::NewsEvent>& events);
    void observe_cant_go_feedback(uint32_t ant_id, sim::TileCoord pos);
    /// Feeds a local tactical ping emitted by the HUD ping wheel (world coordinates in pixels).
    void notify_tactical_ping(PingKind kind, float world_x, float world_y);

    /// Advances lesson timers, checks step completion & soft-lock safety nets, and refreshes snapshot.
    void update(sim::SimulationEngine& sim,
                const TutorialSelectionView& selection,
                float dt_seconds);

    /// Consumes pending one-shot camera & SFX requests.
    TutorialCameraRequest take_camera_request() noexcept;
    TutorialSfx take_pending_sfx() noexcept;
    /// Optional ant ID to auto-select after a lesson setup/reset (0 = no change).
    uint32_t take_auto_select_ant_id() noexcept;
    bool take_clear_selection_request() noexcept;

    const TutorialHudSnapshot& snapshot() const noexcept { return snapshot_; }
    const std::vector<render3d::TutorialBeacon3D>& beacons() const noexcept { return snapshot_.beacons; }
    const TutorialHintFormatter& hints() const noexcept { return hints_; }
    bool saw_multi_tile_paint() const noexcept { return saw_multi_tile_paint_; }
    bool saw_multi_tile_box() const noexcept { return saw_multi_tile_box_; }

private:
    void evaluate_paint_step(sim::SimulationEngine& sim,
                             const TutorialSelectionView& sel,
                             sim::GroupSpecialKind expected_kind,
                             int32_t placed_count,
                             uint8_t target_mask,
                             int32_t min_complete,
                             int32_t box_cap,
                             const char* path_queue_toast,
                             const char* box_queue_toast,
                             const char* single_tip_toast);
    void setup_lesson(sim::SimulationEngine& sim, TutorialLessonId id, bool snap_camera);
    void setup_current_step(sim::SimulationEngine& sim, bool show_reset_toast, const char* reset_msg);
    void clear_training_units_and_props(sim::SimulationEngine& sim);
    void ensure_anchor_and_clock(sim::SimulationEngine& sim);
    void advance_step(sim::SimulationEngine& sim, const char* toast_msg);
    void complete_lesson(sim::SimulationEngine& sim);
    void show_toast(std::string text, TutorialToastTone tone, float duration_sec = 3.2f);
    void emit_sfx(TutorialSfx sfx) noexcept;
    void rebuild_snapshot(const sim::WorldState& world);

    // Basic Track (9 lessons) + Sandbox
    void setup_lesson_1_select_move(sim::SimulationEngine& sim);
    void setup_lesson_2_food_hatching(sim::SimulationEngine& sim);
    void setup_lesson_3_powerups(sim::SimulationEngine& sim);
    void setup_lesson_4_combat(sim::SimulationEngine& sim);
    void setup_lesson_5_bomber(sim::SimulationEngine& sim);
    void setup_lesson_6_fire(sim::SimulationEngine& sim);
    void setup_lesson_7_swimmer(sim::SimulationEngine& sim);
    void setup_lesson_8_thief(sim::SimulationEngine& sim);
    void setup_lesson_9_tactical_pings(sim::SimulationEngine& sim);
    void setup_lesson_9_step(sim::SimulationEngine& sim);
    void setup_lesson_sandbox(sim::SimulationEngine& sim);

    void tick_lesson_1(sim::SimulationEngine& sim, const TutorialSelectionView& sel);
    void tick_lesson_2(sim::SimulationEngine& sim, const TutorialSelectionView& sel);
    void tick_lesson_3(sim::SimulationEngine& sim, const TutorialSelectionView& sel);
    void tick_lesson_4(sim::SimulationEngine& sim, const TutorialSelectionView& sel, float dt_seconds);
    void tick_lesson_5(sim::SimulationEngine& sim, const TutorialSelectionView& sel);
    void tick_lesson_6(sim::SimulationEngine& sim, const TutorialSelectionView& sel);
    void tick_lesson_7(sim::SimulationEngine& sim, const TutorialSelectionView& sel);
    void tick_lesson_8(sim::SimulationEngine& sim, const TutorialSelectionView& sel);
    void tick_lesson_9_tactical_pings(sim::SimulationEngine& sim, float dt_seconds);
    void tick_lesson_sandbox(sim::SimulationEngine& sim, float dt_seconds);

    // Advanced Tech Track (8 pro 1998 drills — implemented in tutorial_mode_advanced.cpp)
    void setup_adv_current_step(sim::SimulationEngine& sim);
    void setup_adv_1_walk_over(sim::SimulationEngine& sim);
    void setup_adv_2_stand_on(sim::SimulationEngine& sim);
    void setup_adv_3_guide_eating(sim::SimulationEngine& sim);
    void setup_adv_4_lunchbox_dup(sim::SimulationEngine& sim);
    void setup_adv_5_bomb_jump(sim::SimulationEngine& sim);
    void setup_adv_6_ping_pong(sim::SimulationEngine& sim);
    void setup_adv_7_mud_humping(sim::SimulationEngine& sim);
    void setup_adv_8_fire_base(sim::SimulationEngine& sim);

    void tick_adv_1_walk_over(sim::SimulationEngine& sim, float dt_seconds);
    void tick_adv_2_stand_on(sim::SimulationEngine& sim, float dt_seconds);
    void tick_adv_3_guide_eating(sim::SimulationEngine& sim, float dt_seconds);
    void tick_adv_4_lunchbox_dup(sim::SimulationEngine& sim, float dt_seconds);
    void tick_adv_5_bomb_jump(sim::SimulationEngine& sim, float dt_seconds);
    void tick_adv_6_ping_pong(sim::SimulationEngine& sim, float dt_seconds);
    void tick_adv_7_mud_humping(sim::SimulationEngine& sim, float dt_seconds);
    void tick_adv_8_fire_base(sim::SimulationEngine& sim, float dt_seconds);

    TutorialHintFormatter hints_{};
    bool active_{false};
    TutorialLessonId lesson_{TutorialLessonId::SelectAndMove};
    TutorialGraduationMode graduation_mode_{TutorialGraduationMode::None};
    uint8_t step_{0};
    uint32_t completed_mask_{0};

    // Tracked actor IDs for current lesson
    uint32_t anchor_red_id_{0};
    uint32_t anchor_blue_id_{0};
    uint32_t hero_ant_id_{0};
    uint32_t partner_ant_id_{0};        // Second Green Worker in Adv 6a Ping-Pong
    std::vector<uint32_t> squad_ant_ids_;
    std::vector<uint32_t> adv3_blue_ids_;
    uint32_t target_enemy_id_{0};

    // Per-step baseline counters & latched event flags
    uint32_t baseline_eggs_{0};
    bool lesson2_hatch_started_{false};
    uint32_t baseline_green_ants_{0};
    uint32_t baseline_green_score_{0};
    uint32_t baseline_bombs_defused_{0};
    bool saw_cant_go_on_hero_{false};
    bool saw_lesson4_mid_punch_{false};
    bool saw_lunchbox_dropped_{false};
    sim::TileCoord dropped_lunchbox_tile_{0, 0};
    bool saw_enemy_drowned_{false};
    bool saw_bomb_detonated_{false};
    bool saw_bomb_defused_{false};
    bool saw_bridge_completed_{false};
    bool saw_thief_stole_{false};
    bool saw_multi_tile_paint_{false};
    bool saw_multi_tile_box_{false};
    bool saw_box_preview_{false};
    bool warned_single_tile_paint_{false};
    uint8_t paint_step_progress_{0};
    uint8_t paint_target_mask_{0};
    sim::TileCoord lesson7_bridge_tile_{0, 0};
    uint8_t bridge_chain_progress_{0};  // 0..3 for Walk-Over PU1->PU2->PU3

    // Basic 9 (Teammate Pings) latched ping input
    struct PendingPing {
        bool valid{false};
        PingKind kind{PingKind::Danger};
        float tile_x{0.0f};
        float tile_y{0.0f};
    };
    PendingPing pending_ping_{};

    // Advanced drill tracking state
    bool adv3_warned_ring_{false};
    float adv3_warn_cooldown_{0.0f};
    bool adv3_race_started_{false};
    uint32_t adv3_blue_active_entrant_{0};
    std::array<uint32_t, 3> adv3_blue_slot_owner_{{0u, 0u, 0u}};
    float adv3_blue_enter_cooldown_{0.0f};
    int32_t adv3_green_score_{0};
    int32_t adv3_blue_score_{0};
    bool adv5_bomb_planted_{false};
    bool adv5_return_bomb_planted_{false};
    uint32_t adv6_last_attacker_id_{0}; // Worker A (hero) or Worker B (partner) who landed the last valid hit
    uint8_t adv6_last_knock_dir_{8};    // pending_dir (0..7) of the last valid hit (8 = none)
    uint8_t adv6_volley_hits_{0};       // consecutive valid alternating opposing hits (0..10)
    uint8_t adv6_last_enemy_hp_{10};
    uint32_t adv6_last_attack_serial_a_{0};
    uint32_t adv6_last_attack_serial_b_{0};
    bool adv6_mud_order_issued_{false};
    uint8_t adv7_lit_mask_{0};          // bitmask over kAdv7AllRingFireTiles (0..7)

    float step_elapsed_sec_{0.0f};
    float step_dwell_timer_sec_{0.0f};  // sub-step beat (e.g. 2.5s pier drown watch in Lesson 4a)
    float celebrate_timer_sec_{0.0f};
    float softlock_delay_sec_{0.0f};
    float sandbox_respawn_sec_{0.0f};

    // Toast state
    std::string toast_text_;
    TutorialToastTone toast_tone_{TutorialToastTone::InfoGold};
    float toast_timer_sec_{0.0f};
    float toast_duration_sec_{3.2f};

    // Pending one-shot requests for Application
    TutorialCameraRequest pending_camera_{};
    TutorialSfx pending_sfx_{TutorialSfx::None};
    uint32_t pending_select_ant_id_{0};
    bool pending_clear_selection_{false};

    TutorialSelectionView last_selection_{};
    TutorialHudSnapshot snapshot_{};
};

}  // namespace ants::app
