#pragma once

// All-New 3D Interactive Tutorial Coach Card, two-track Basic/Advanced Jump-to-Lesson drawer,
// transient toast pill, animated marquee guide, and world-projected beacon callouts/off-screen arrow
// (strictly zero 1998 sprite reuse). Matches Hud3D obsidian dark-glass + brushed gold / cyan / emerald
// aesthetics and provides exact pointer shielding (`shields_point`) so UI clicks never order ants.

#include "ants_app/renderer.hpp"
#include "ants_app/screen_layout.hpp"
#include "ants_app/tutorial_mode.hpp"

#include <cstdint>
#include <vector>

namespace ants::app {

enum class TutorialOverlayActionKind : uint8_t {
    None = 0,
    FocusCamera,
    RestartLesson,
    RestartTutorial,
    SkipLesson,
    JumpToLesson,
    ResetSandbox,
    StartPractice187,
    ExitTutorial
};

struct TutorialOverlayAction {
    TutorialOverlayActionKind kind{TutorialOverlayActionKind::None};
    TutorialLessonId target_lesson{TutorialLessonId::SelectAndMove};
};

class TutorialOverlay3D {
public:
    TutorialOverlay3D() = default;

    void reset() noexcept;
    void set_collapsed(bool collapsed) noexcept { collapsed_ = collapsed; if (collapsed_) drawer_open_ = false; }
    bool is_collapsed() const noexcept { return collapsed_; }
    bool is_drawer_open() const noexcept { return drawer_open_; }
    void close_drawer() noexcept { drawer_open_ = false; }
    TutorialTrack drawer_track() const noexcept { return drawer_track_; }

    /// True when (x, y) in canvas/picture pixels lies over the Coach Card, drawer, or edge-arrow pill.
    bool shields_point(int32_t x, int32_t y) const noexcept;
    /// True when (x, y) should suppress map edge-scrolling.
    bool shields_edge_scroll(int32_t x, int32_t y) const noexcept { return shields_point(x, y); }

    /// True when a mouse-down press began inside the overlay (so only overlay-owned releases are consumed).
    bool has_captured_press() const noexcept { return pointer_captured_; }
    /// Input handlers in picture/canvas pixels. Return true when consumed by the overlay.
    bool on_mouse_move(int32_t x, int32_t y, const TutorialHudSnapshot& snap) noexcept;
    bool on_mouse_down(int32_t x, int32_t y, uint8_t button, const TutorialHudSnapshot& snap) noexcept;
    TutorialOverlayAction on_mouse_up(int32_t x, int32_t y, uint8_t button, const TutorialHudSnapshot& snap) noexcept;
    /// Closes the Jump-to-Lesson drawer on Esc before the Esc settings menu opens.
    bool on_escape() noexcept;

    /// Renders world-space marquee guide, beacon callouts, off-screen objective arrow, Coach Card, drawer, and toast.
    /// `bottom_reserve_px` lifts the bottom-center Coach Bar cleanly above bottom-center HUD cards (e.g. Own-Anthill Hatch card).
    void render(IRenderer& renderer,
                const LayoutRect& viewport,
                const ViewportCamera& camera,
                const TutorialHudSnapshot& snap,
                float time_sec,
                int32_t bottom_reserve_px = 0);

    // Layout rects exposed for deterministic unit tests (updated on compute_layout / render).
    LayoutRect card_rect() const noexcept { return card_rect_; }
    LayoutRect drawer_rect() const noexcept { return drawer_open_ ? drawer_rect_ : LayoutRect{}; }
    LayoutRect offscreen_pill_rect() const noexcept { return offscreen_pill_; }
    LayoutRect btn_lessons_rect() const noexcept { return btn_lessons_; }
    LayoutRect btn_collapse_rect() const noexcept { return btn_collapse_; }
    LayoutRect btn_focus_rect() const noexcept { return btn_focus_; }
    LayoutRect btn_restart_rect() const noexcept { return btn_restart_; }
    LayoutRect btn_restart_tutorial_rect() const noexcept { return btn_restart_tutorial_; }
    LayoutRect btn_skip_rect() const noexcept { return btn_skip_; }
    LayoutRect btn_practice_187_rect() const noexcept { return btn_practice_187_; }
    LayoutRect btn_continue_advanced_rect() const noexcept { return btn_continue_advanced_; }
    LayoutRect btn_back_to_basic_rect() const noexcept { return btn_back_to_basic_; }
    LayoutRect btn_exit_rect() const noexcept { return btn_exit_; }
    LayoutRect drawer_tab_basic_rect() const noexcept { return drawer_open_ ? drawer_tab_basic_ : LayoutRect{}; }
    LayoutRect drawer_tab_advanced_rect() const noexcept { return drawer_open_ ? drawer_tab_advanced_ : LayoutRect{}; }
    LayoutRect drawer_sandbox_rect() const noexcept { return drawer_open_ ? drawer_sandbox_ : LayoutRect{}; }
    LayoutRect drawer_restart_tutorial_rect() const noexcept { return drawer_open_ ? drawer_restart_tutorial_ : LayoutRect{}; }
    LayoutRect drawer_187_rect() const noexcept { return drawer_open_ ? drawer_187_ : LayoutRect{}; }
    const std::vector<LayoutRect>& drawer_row_rects() const noexcept { return drawer_rows_; }

    /// Recomputes deterministic hit rectangles (can be called headless with optional renderer metrics).
    void compute_layout(const LayoutRect& viewport,
                        const TutorialHudSnapshot& snap,
                        const IRenderer* metrics = nullptr,
                        int32_t bottom_reserve_px = 0);

private:
    enum class ControlId : uint8_t {
        None = 0,
        LessonsToggle,
        CollapseToggle,
        Focus,
        Restart,
        RestartTutorial,
        Skip,
        ResetSandbox,
        StartPractice187,
        ContinueAdvanced,
        BackToBasic,
        ExitTutorial,
        OffscreenArrow,
        DrawerTabBasic,
        DrawerTabAdvanced,
        DrawerSandbox,
        DrawerRestartTutorial,
        DrawerPractice187,
        DrawerRowBase = 32
    };

    ControlId hit_test(int32_t x, int32_t y, const TutorialHudSnapshot& snap) const noexcept;
    void render_world_callouts(IRenderer& renderer,
                               const LayoutRect& viewport,
                               const ViewportCamera& camera,
                               const TutorialHudSnapshot& snap,
                               float time_sec);

    bool collapsed_{false};
    bool drawer_open_{false};
    TutorialTrack drawer_track_{TutorialTrack::Basic};
    bool pointer_captured_{false};
    int32_t pointer_x_{-1000};
    int32_t pointer_y_{-1000};
    ControlId hovered_{ControlId::None};
    ControlId pressed_{ControlId::None};

    LayoutRect last_viewport_{0, 0, 960, 540};
    int32_t last_bottom_reserve_{0};
    LayoutRect card_rect_{};
    LayoutRect drawer_rect_{};
    LayoutRect toast_rect_{};
    LayoutRect offscreen_pill_{};
    LayoutRect btn_lessons_{};
    LayoutRect btn_collapse_{};
    LayoutRect btn_focus_{};
    LayoutRect btn_restart_{};
    LayoutRect btn_restart_tutorial_{};
    LayoutRect btn_skip_{};
    LayoutRect btn_practice_187_{};
    LayoutRect btn_continue_advanced_{};
    LayoutRect btn_back_to_basic_{};
    LayoutRect btn_exit_{};
    LayoutRect drawer_tab_basic_{};
    LayoutRect drawer_tab_advanced_{};
    LayoutRect drawer_sandbox_{};
    LayoutRect drawer_restart_tutorial_{};
    LayoutRect drawer_187_{};
    std::vector<LayoutRect> drawer_rows_;
    std::vector<TutorialLessonId> drawer_row_lessons_;
    std::vector<std::string> wrapped_objective_;
    std::vector<std::string> wrapped_tip_;
};

}  // namespace ants::app
