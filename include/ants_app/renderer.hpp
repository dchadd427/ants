#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <string>
#include <vector>
#include <array>
#include <memory>
#include <unordered_map>
#include <functional>

#include <SDL3/SDL.h>

#ifdef ANTS_ENABLE_SDL_TTF
  #include <SDL3_ttf/SDL_ttf.h>
#endif

#include "ants_app/sdl_platform.hpp"
#include "ants_app/health_changes.hpp"
#include "ants_app/health_marks.hpp"
#include "ants_app/render_backend.hpp"
#include "ants_app/render3d/camera_3d.hpp"
#include "ants_app/scene_list.hpp"
#include "ants_app/screen_layout.hpp"
#include "ants_app/team_colors.hpp"
#include "ants_app/view_zoom.hpp"
#include "ants_assets/asset_archive.hpp"
#include "ants_assets/lvl_parser.hpp"
#include "ants_sim/sim_engine.hpp"

namespace ants::app {

namespace render3d {
class Renderer3D;
namespace gpu {
class Gpu3DWorldRenderer;
}  // namespace gpu
struct PodiumStageParams;
struct AntPortraitRequest;
struct TutorialBeacon3D;
enum class LightingPreset : uint8_t;
enum class GraphicsQuality : uint8_t;
}

/// The size of a text is the original's: a GDI font cell height in pixels. Ants.exe creates its "Franklin Gothic Medium" fonts with `lfHeight` = the
/// height given to the label (FUN_0102b05f); a positive lfHeight is the cell height (ascent + descent), which is also the distance between the lines
/// of a multi-line label. The renderer opens its TrueType font so that its cell height is exactly this number. Heights and where they are used:
/// docs/GAME_REVERSE_ENGINEERING.md 5.14.
enum class FontSize : uint8_t {
    Px10 = 10,   // the remake's own (not an original height): a score label's name that does not fit at 14 or 12 px
    Px12 = 12,   // a label's default (FUN_0102ad16): the status line, the chat log
    Px14 = 14,   // the score bars' player labels, the setup screen's prompt
    Px18 = 18,   // the setup screen's names and map name, the results screen's rows
    Px20 = 20,   // "Waiting for scores..."
    Px24 = 24,   // dialog texts (quit, alliance, notices), "Waiting for others..."
    Px27 = 27,   // the remake's own (not an original height): the smaller headings of the 187 results page, the size of that page's design
    Px35 = 35,   // the start dialog's main text
    Px96 = 96    // the countdown's count (protocol 21: the remake's own, the original has no such label)
};

/// Where a number of IRenderer::draw_number_text stands at the `x` it is given: starting at it (Left), ending at it (Right) or with it in the middle (Centre)
enum class NumberAlign : uint8_t { Left, Right, Centre };

/// The cell height of a font size in pixels (the enumerator's value)
inline constexpr int32_t font_cell_height(FontSize size) noexcept { return static_cast<int32_t>(size); }

/**
 * @brief Authentic 1998 cursor modes reverse-engineered from Ants.exe (0x1026c5c & 0x1027e65).
 */
enum class CursorType : uint8_t {
    Normal = 0,      // Mode 1: c_normal (Anim 41)
    Select = 1,      // Mode 2: c_select (Anim 42)
    Move = 2,        // Mode 3: c_mov1 (Anim 44)
    ThiefTarget = 3, // Mode 4: c_targ1 (Anim 43)
    Target = 3,      // Universal Mode 4 alias: c_targ1 (Anim 43)
    Attack = 4,      // Mode 5: c_attack (Anim 33)
    ScrollN = 5,     // Mode 6 dir 0: CUR_N (Anim 51)
    ScrollNE = 6,    // Mode 6 dir 1: CUR_NE (Anim 46)
    ScrollE = 7,     // Mode 6 dir 2: CUR_E (Anim 45)
    ScrollSE = 8,    // Mode 6 dir 3: CUR_SE (Anim 49)
    ScrollS = 9,     // Mode 6 dir 4: CUR_S (Anim 48)
    ScrollSW = 10,   // Mode 6 dir 5: CUR_SW (Anim 52)
    ScrollW = 11,    // Mode 6 dir 6: CUR_W (Anim 50)
    ScrollNW = 12,   // Mode 6 dir 7: CUR_NW (Anim 47)
    Food = 13,       // Mode 7: c_food (Anim 54)
    Ping = 14        // Tactical ping reticle (3D mode)
};

// Authentic Virtual Canvas Constants: the original's screen (ScreenLayout::classic(); the renderer's own canvas is set with Renderer::set_canvas_size)
constexpr int CANVAS_WIDTH  = ScreenLayout::kClassicWidth;
constexpr int CANVAS_HEIGHT = ScreenLayout::kClassicHeight;

// The map view of the original (Ants.exe: the view window's rectangle (16, 21) - (458, 461) set at 0x100a32b and given to the view at 0x100dcbf, docs 5.44): the world
// pixel (camera.x, camera.y) is at the screen pixel (16, 21), the view is 442 x 440 (the camera's largest origin is the map's size less that). The UI shell drawn on top of it
// has a black border at x = 16 / y = 21 and its hole starts at (17, 22), so the visible area is the same as before v0.0.67 (it used to be placed one pixel right and down).
// These are the CLASSIC view (ScreenLayout::classic().view()); what the renderer, the HUD and the pointer use is the layout they were given (Renderer::set_layout).
constexpr int PLAYFIELD_X = ScreenLayout::kClassicViewX;
constexpr int PLAYFIELD_Y = ScreenLayout::kClassicViewY;
constexpr int PLAYFIELD_W = ScreenLayout::kClassicViewW;
constexpr int PLAYFIELD_H = ScreenLayout::kClassicViewH;


constexpr int TILE_SIZE = 32;

// Color modes accepted by TextureCache::get_sprite_texture (the `team_id` argument).
//   0..3               legacy HUD path: per-team HUD table on palette indices 1..31 plus the +offset ramp shift
//   TEAM_NONE          raw CHD palette. The original never remaps terrain, map objects, effects, plants or cursors.
//   ant_color(player) the original ant blit (Ants.exe FUN_0101b802 -> FUN_0102cfef): the color offset
//                      {0,20,40,60} is added to EVERY non-transparent pixel index, except for images whose name
//                      starts with a digit (lunchboxes, snorkel head, death art), which are never recolored.
constexpr uint8_t TEAM_NONE = 0xFF;
constexpr uint8_t ANT_COLOR_BASE = 0x10;
constexpr uint8_t ant_color(uint8_t player_id) noexcept {
    return static_cast<uint8_t>(ANT_COLOR_BASE + (player_id & 3u));
}

/**
 * @brief Order in which the original draws the parts of one animation frame.
 *
 * Ants.exe FUN_0102b8d7 (Sprite::DrawAt) walks the frame's part list newest-to-oldest, so the LAST part stored in
 * ants.chd is drawn FIRST and the first stored part ends up on top (e.g. shadow.bmp is always the last part).
 * Returns the part indices in drawing order.
 */
inline std::vector<size_t> frame_part_draw_order(size_t part_count) {
    std::vector<size_t> order(part_count);
    for (size_t i = 0; i < part_count; ++i) order[i] = part_count - 1 - i;
    return order;
}

/**
 * @brief Viewport Camera tracking world position with smooth scrolling and bounds clamping.
 *
 * `x`, `y` (and their whole parts `world_x`, `world_y`) are the WORLD point at the view's top left corner. The view is a rectangle of the screen (`view_x`, `view_y`, `viewport_w`,
 * `viewport_h`) and the world it shows is `viewport / zoom` world pixels (view_zoom.hpp; the zoom is 1 unless the player used the wheel): a world pixel is `zoom` screen pixels.
 * At the zoom 1 everything here is what it always was; the origin lies on a grid of one screen pixel at the zoom (half a world pixel at 2, two at 0.5, 0.71 at 1.41).
 */
struct ViewportCamera {
    float x{0.0f}; // Top-left world X in float pixels
    float y{0.0f}; // Top-left world Y in float pixels
    int32_t world_x{0};
    int32_t world_y{0};
    int32_t view_x{PLAYFIELD_X};       // where the view is on the screen: the world pixel (x, y) is at the screen pixel (view_x, view_y)
    int32_t view_y{PLAYFIELD_Y};
    int32_t viewport_w{PLAYFIELD_W};   // the view's size in SCREEN pixels
    int32_t viewport_h{PLAYFIELD_H};
    /// A map that is smaller than the view on an axis (a 16 x 16 map is 512 pixels wide, the 16:9 view 762): true centres the map in the view, with black around it, and the camera stays
    /// fixed on that axis; false (the default) puts it at the view's top left corner. The original's own view is smaller than its smallest map, so nothing of it ever shows there and the
    /// classic camera keeps the old rule (the fingerprints of the classic picture pin it); Renderer::set_layout sets this for every layout that is not the original's.
    bool centre_small_maps{false};
    /// Extra world-pixel overscroll margin past map edges for 3D camera panning into the grassy meadow apron (0 in 2D Classic).
    int32_t overscroll_px{0};
    /// The zoom of the view: screen pixels per world pixel, one of the levels that view_zoom.hpp offers (from the map's limit up to 2; 1 is the original's picture). Everything that converts
    /// between the screen and the world reads it.
    float zoom{zoom::kNormal};

    /// Optional read-only 3D terrain elevation query (world tiles -> height in tiles) wired when 3D elevation is active.
    /// Null in 2D Classic and flat 3D maps so flat picking stays 100% bit-exact with zero overhead.
    using ElevationSamplerFn = float (*)(const void* ctx, float wx_tiles, float wz_tiles) noexcept;
    std::array<sim::MovingPlatform, 3> decks{};
    ElevationSamplerFn elevation_sampler{nullptr};
    const void* elevation_ctx{nullptr};
    zoom::Tilt tilt{};
    zoom::Pitch pitch() const noexcept { return overscroll_px > 0 ? tilt.at(zoom) : zoom::Pitch{}; }
    float zoom_y() const noexcept { return zoom * pitch().scale; }
    void set_tilt(zoom::Tilt next, uint32_t map_w, uint32_t map_h);
    int32_t ant_top_offset(bool combat) const noexcept {
        return static_cast<int32_t>(std::lround((combat ? 38.0f : 32.0f) / pitch().scale));
    }

    bool has_elevation() const noexcept { return elevation_sampler != nullptr; }
    float sample_elevation_tiles(float wx_tiles, float wz_tiles) const noexcept {
        return elevation_sampler != nullptr ? elevation_sampler(elevation_ctx, wx_tiles, wz_tiles) : 0.0f;
    }
    /// Vertical screen-upward shift (in world pixels) induced by terrain height at (wx_px, wy_px).
    int32_t elevation_lift_px(int32_t wx_px, int32_t wy_px) const noexcept;
    /// Height-aware ground intersection at view-relative screen offset (off_x, off_y) -> world pixels (wx, wy).
    void pick_ground_at_offset(int32_t off_x, int32_t off_y, int32_t& wx, int32_t& wy) const noexcept;
    /// Height-aware ground intersection at absolute screen pixel (sx, sy) -> world pixels (wx, wy).
    bool screen_to_world_ground(int32_t sx, int32_t sy, int32_t& wx, int32_t& wy) const noexcept;
    /// Projects world pixels (wx, wy) onto screen pixels including terrain elevation lift.
    bool world_to_screen_elevated(int32_t wx, int32_t wy, int32_t& sx, int32_t& sy) const noexcept;

    /// The view of a layout (ScreenLayout::view()): its origin on the screen and its size
    void set_view(const LayoutRect& view) noexcept {
        view_x = view.x;
        view_y = view.y;
        viewport_w = view.w;
        viewport_h = view.h;
    }

    /// The world that the view shows, in world pixels (rounded up)
    int32_t visible_w() const noexcept { return zoom::visible(viewport_w, zoom); }
    int32_t visible_h() const noexcept { return zoom::visible(viewport_h, zoom_y()); }

    /// The world pixel under the CENTRE of the screen pixel that is `offset` screen pixels right of / below the view's corner (what a click, the cursor and the corners of a rubber band mean). At the
    /// zoom 1 it is the whole origin plus the offset (the input code has always done that sum with `world_x`, which is what the tests of the classic picture set); at another zoom it is
    /// zoom::world_at: the origin plus the offset and half a pixel over the zoom.
    int32_t world_x_at(int32_t offset) const noexcept { return (zoom == zoom::kNormal && overscroll_px == 0) ? world_x + offset : zoom::world_at(static_cast<double>(x), zoom, offset); }
    int32_t world_y_at(int32_t offset) const noexcept { return (zoom == zoom::kNormal && overscroll_px == 0) ? world_y + offset : zoom::world_at(static_cast<double>(y), zoom_y(), offset); }
    /// The origin in screen pixels at the zoom (world pixels times the zoom): the edge scroll's and the minimap's numbers (edge_scroll.hpp). At the zoom 1 it is world_x / world_y.
    int32_t origin_screen_x() const noexcept { return (zoom == zoom::kNormal && overscroll_px == 0) ? world_x : static_cast<int32_t>(std::lround(static_cast<double>(x) * static_cast<double>(zoom))); }
    int32_t origin_screen_y() const noexcept { return (zoom == zoom::kNormal && overscroll_px == 0) ? world_y : static_cast<int32_t>(std::lround(static_cast<double>(y) * static_cast<double>(zoom_y()))); }
    /// The world point in the middle of the view (the sound's listener)
    int32_t centre_world_x() const noexcept { return (zoom == zoom::kNormal && overscroll_px == 0) ? world_x + viewport_w / 2 : static_cast<int32_t>(std::floor(static_cast<double>(x) + zoom::visible_exact(viewport_w, zoom) / 2.0)); }
    int32_t centre_world_y() const noexcept { return (zoom == zoom::kNormal && overscroll_px == 0) ? world_y + viewport_h / 2 : static_cast<int32_t>(std::floor(static_cast<double>(y) + zoom::visible_exact(viewport_h, zoom_y()) / 2.0)); }

    /// Moves the view by whole WORLD pixels (the scroll steps of the original's input task at the zoom 1) and keeps it inside the map.
    void scroll_pixels(int32_t dx, int32_t dy, uint32_t map_w, uint32_t map_h) {
        x += static_cast<float>(dx);
        y += static_cast<float>(dy);
        clamp_to_bounds(map_w, map_h);
    }
    /// Moves the view by whole SCREEN pixels: the edge scroll, the minimap and the keys move it by the same distance on the screen at every zoom (world pixels over the zoom)
    void scroll_screen(int32_t dx, int32_t dy, uint32_t map_w, uint32_t map_h) {
        x += static_cast<float>(dx) / zoom;
        y += static_cast<float>(dy) / zoom_y();
        clamp_to_bounds(map_w, map_h);
    }
    /// Moves the view by continuous fractional SCREEN pixels (smooth 60-144+ Hz 3D edge scrolling and dragging).
    void scroll_screen_f(float dx, float dy, uint32_t map_w, uint32_t map_h) {
        x += dx / zoom;
        y += dy / zoom_y();
        clamp_to_bounds(map_w, map_h);
    }
    /// Puts the origin at a world point (on the grid of the zoom, inside the map): the start view, a test
    void set_origin(double ox, double oy, uint32_t map_w, uint32_t map_h) {
        x = static_cast<float>(ox);
        y = static_cast<float>(oy);
        clamp_to_bounds(map_w, map_h);
    }
    /// Changes the zoom to `level`, keeping the world point under the screen pixel that is (anchor_dx, anchor_dy) from the view's corner under it as far as the map's edges allow
    /// (view_zoom.hpp zoomed). The level must be a zoom (from zoom::kSmallest to zoom::kIn); the Application chooses it among the levels that the view over the map offers.
    void set_zoom(float level, int32_t anchor_dx, int32_t anchor_dy, uint32_t map_w, uint32_t map_h);
    void center_on(int32_t world_px, int32_t world_py, uint32_t map_w = 60, uint32_t map_h = 60);
    void clamp_to_bounds(uint32_t map_w, uint32_t map_h);

    bool world_to_screen(int32_t wx, int32_t wy, int32_t& sx, int32_t& sy) const noexcept;
    bool screen_to_world(int32_t sx, int32_t sy, int32_t& wx, int32_t& wy) const noexcept;
};


/// The whole world of a level drawn once, 1 world pixel per image pixel: tightly packed RGBA8 (alpha 255), width x height pixels (the map's columns x 32 by its rows x 32)
struct WorldImage {
    int32_t width{0};
    int32_t height{0};
    std::vector<uint8_t> rgba;
    bool valid() const noexcept { return width > 0 && height > 0 && rgba.size() == static_cast<size_t>(width) * static_cast<size_t>(height) * 4u; }
};

/// Procedural soft-particle atlas sprite slots (256x64 RGBA8 atlas, 4x 64x64 linear-filtered tiles).
enum class ParticleSprite : uint8_t {
    GlowOrb = 0,      // Hot Gaussian core + velvety radial bloom halo (firefly / sunlit pollen orb)
    SparkleStar = 1,  // Crisp pinched 4-point diamond star glint layered over a soft bloom core
    SoftPebble = 2,   // Antialiased organic 3-lobe rounded pebble with subtle top-left highlight
    EmberHalo = 3,    // Concentrated warm spark core + tight ember glow for button bursts
};

/**
 * @brief Abstract rendering interface for sprite, shape, and text drawing.
 */
class IRenderer {
public:
    virtual ~IRenderer() = default;
    virtual void draw_sprite(uint32_t sprite_id, int32_t x, int32_t y, bool mirrored = false) = 0;
    virtual void draw_named_sprite(const std::string& name, int32_t x, int32_t y, bool mirrored = false) = 0;
    /// A part of a sprite, scaled to a rectangle: the source rectangle (sx, sy, sw, sh) of the sprite fills (x, y, w, h). With the same size it is a plain copy of a part; a source
    /// one pixel wide (high) over a wider (taller) destination repeats that column (row): that is how the frame of the match screen grows (shell_layout.hpp). A renderer that does
    /// not draw sprites (the test renderers that only count calls) may ignore it.
    virtual void draw_sprite_region(uint32_t sprite_id, int32_t x, int32_t y, int32_t w, int32_t h, int32_t sx, int32_t sy, int32_t sw, int32_t sh) {
        (void)sprite_id; (void)x; (void)y; (void)w; (void)h; (void)sx; (void)sy; (void)sw; (void)sh;
    }
    /// Everything that is drawn afterwards is moved by (x, y), until set_origin(0, 0): a window of the original's own 640 x 480 screen (the quick help, a dialog) is drawn
    /// with its own numbers and put where the picture wants it. Not a clip: nothing is cut. A renderer that records its calls sees them as they are given (without the move).
    virtual void set_origin(int32_t x, int32_t y) { (void)x; (void)y; }
    /// Everything that is drawn afterwards (rectangles, text) is laid over what is there with this share of its own opacity, 0 (not at all) .. 255 (as it is), until
    /// set_alpha_scale(255): the countdown card is see-through while the player moves the view. A renderer that records its calls (the test renderers) ignores it.
    virtual void set_alpha_scale(int32_t alpha) { (void)alpha; }
    virtual void fill_rect(int32_t x, int32_t y, int32_t w, int32_t h, ants::assets::ColorRGBA color) = 0;
    virtual void draw_rect(int32_t x, int32_t y, int32_t w, int32_t h, ants::assets::ColorRGBA color) = 0;
    /// Horizontal quadratic-falloff `(1-t)^2` alpha gradient from `color.a` at left to `0` at right (or right->left when `reverse`).
    /// Default 1px-step fallback for mock renderers in unit tests; `Renderer` overrides with a single GPU-filtered ramp draw call.
    virtual void draw_gradient_h(int32_t x, int32_t y, int32_t w, int32_t h, ants::assets::ColorRGBA color, bool reverse = false) {
        if (w <= 0 || h <= 0 || color.a == 0) return;
        for (int32_t i = 0; i < w; ++i) {
            const float u = (static_cast<float>(i) + 0.5f) / static_cast<float>(w);
            const float t = reverse ? u : (1.0f - u);
            const uint8_t a = static_cast<uint8_t>(std::lround(static_cast<float>(color.a) * t * t));
            if (a > 0) fill_rect(x + i, y, 1, h, ants::assets::ColorRGBA{color.r, color.g, color.b, a});
        }
    }
    /// Vertical quadratic-falloff `(1-t)^2` alpha gradient from `color.a` at top to `0` at bottom (or bottom->top when `reverse`).
    /// Default 1px-step fallback for mock renderers in unit tests; `Renderer` overrides with a single GPU-filtered ramp draw call.
    virtual void draw_gradient_v(int32_t x, int32_t y, int32_t w, int32_t h, ants::assets::ColorRGBA color, bool reverse = false) {
        if (w <= 0 || h <= 0 || color.a == 0) return;
        for (int32_t j = 0; j < h; ++j) {
            const float u = (static_cast<float>(j) + 0.5f) / static_cast<float>(h);
            const float t = reverse ? u : (1.0f - u);
            const uint8_t a = static_cast<uint8_t>(std::lround(static_cast<float>(color.a) * t * t));
            if (a > 0) fill_rect(x, y + j, w, 1, ants::assets::ColorRGBA{color.r, color.g, color.b, a});
        }
    }
    /// Draws a soft, linear-filtered sub-pixel particle centered at `(cx, cy)` with half-extents `(rx, ry)`
    /// in logical canvas coordinates, tinted by `color` (modulated by active `alpha_scale` and `origin`).
    /// Default fallback for mock renderers draws an integer-rounded `fill_rect`.
    virtual void draw_soft_particle(float cx, float cy, float rx, float ry,
                                    ants::assets::ColorRGBA color,
                                    ParticleSprite sprite,
                                    bool additive = false) {
        (void)sprite;
        (void)additive;
        if (rx <= 0.0f || ry <= 0.0f || color.a == 0u) return;
        const int32_t w = std::max<int32_t>(1, static_cast<int32_t>(std::lround(rx * 2.0f)));
        const int32_t h = std::max<int32_t>(1, static_cast<int32_t>(std::lround(ry * 2.0f)));
        const int32_t x = static_cast<int32_t>(std::lround(cx - rx));
        const int32_t y = static_cast<int32_t>(std::lround(cy - ry));
        fill_rect(x, y, w, h, color);
    }
    virtual void draw_text(const std::string& text, int32_t x, int32_t y, ants::assets::ColorRGBA color) = 0;
    virtual void draw_text(const std::string& text, int32_t x, int32_t y, ants::assets::ColorRGBA color, FontSize size) {
        (void)size;
        draw_text(text, x, y, color);
    }
    /// The text as draw_text draws it, but never wider than `max_width` pixels: a text that is wider is squeezed horizontally to that width (its height stays). The original counts in the digits of its
    /// own face, which are 8 pixels wide at the size of its labels (docs 5.49); the bundled face has wider ones, and this puts them into the same space. A renderer that cannot squeeze, and
    /// every renderer that only records its calls, draws the text as draw_text does.
    virtual void draw_text_squeezed(const std::string& text, int32_t x, int32_t y, ants::assets::ColorRGBA color, FontSize size, int32_t max_width) {
        (void)max_width;
        draw_text(text, x, y, color, size);
    }
    virtual int32_t get_text_width(const std::string& text, FontSize size = FontSize::Px12) const {
        (void)size;
        return static_cast<int32_t>(text.size()) * 6;
    }
    virtual int32_t get_text_height(FontSize size = FontSize::Px12) const {
        (void)size;
        return 7;
    }
    virtual void set_hud_team(uint8_t team_id) = 0;
    /// A number in the numbers' heavy face (Libre Franklin Black), `ink_h` canvas pixels tall, squeezed to `box_w` when wider, starting at `x`, ending there or centred on it (`align`). `outlined`: with the
    /// thick outline (the results page; `ink_h` then counts the outline of the old drawing, see docs/VIEW_AND_HUD.md), else the plain glyphs (the HUD's score boxes and match clock; `ink_h` is the glyphs' own
    /// height). Returns false when it drew nothing (a renderer that cannot, or the classic numbers): the caller then draws the old way.
    virtual bool draw_number_text(const std::string& text, int32_t x, int32_t y, int32_t box_w, int32_t ink_h, NumberAlign align, ants::assets::ColorRGBA color, bool outlined) {
        (void)text; (void)x; (void)y; (void)box_w; (void)ink_h; (void)align; (void)color; (void)outlined;
        return false;
    }
    /// Crisp native-DPI outlined floating world label (e.g., tutorial waypoint callouts) centered at `(center_x, y)`,
    /// `ink_h` canvas pixels tall, never wider than `max_w`. Returns false if native DPI font rendering is unavailable.
    virtual bool draw_world_label(const std::string& text, int32_t center_x, int32_t y, int32_t max_w, int32_t ink_h, ants::assets::ColorRGBA color) {
        (void)text; (void)center_x; (void)y; (void)max_w; (void)ink_h; (void)color;
        return false;
    }
    /// The face of the new windows' sentences (Libre Baskerville, docs/VIEW_AND_HUD.md "Windows"): true when this renderer has it. Sizes are the letters' em in TENTHS of a canvas pixel (200: 20 px).
    /// A renderer without the face (the test renderers that only record, a build without the face's file) says false and the window's sentences are drawn the original's way.
    virtual bool dialog_text_ready() const { return false; }
    /// The width of a line in canvas pixels (0 when there is no face)
    virtual int32_t dialog_text_width(const std::string& text, int32_t em_tenths) const { (void)text; (void)em_tenths; return 0; }
    /// A line of the face with its first letter's left edge at `x` and its baseline at `baseline`, in `color` with a pale edge below and right (pressed into the clay)
    virtual void draw_dialog_text(const std::string& text, int32_t x, int32_t baseline, ants::assets::ColorRGBA color, int32_t em_tenths) {
        (void)text; (void)x; (void)baseline; (void)color; (void)em_tenths;
    }
    /// The game's own face (Libre Franklin, the one draw_text uses) at any size, for a window that is drawn at a scale of its own (the countdown card): `em_tenths` is the em in tenths of a canvas pixel.
    /// A renderer without it says false and the caller draws with draw_text at the nearest FontSize.
    virtual bool face_text_ready() const { return false; }
    virtual int32_t face_text_width(const std::string& text, int32_t em_tenths) const { (void)text; (void)em_tenths; return 0; }
    /// A line of the face with its first letter's left edge at `x` and its baseline at `baseline`
    virtual void draw_face_text(const std::string& text, int32_t x, int32_t baseline, ants::assets::ColorRGBA color, int32_t em_tenths) {
        (void)text; (void)x; (void)baseline; (void)color; (void)em_tenths;
    }
    /// How many device pixels one canvas pixel is (1 when there is no output to measure): a window that is drawn in a whole number of device pixels to its own unit needs it
    virtual double output_scale() const { return 1.0; }
    /// Restricts everything that is drawn afterwards to a rectangle until clear_clip_rect(): the original draws a label into a surface of the label's own
    /// size, so what sticks out of the box (the half line at the edge of the chat log) is not seen. A renderer without clipping draws it all.
    virtual void set_clip_rect(int32_t x, int32_t y, int32_t w, int32_t h) { (void)x; (void)y; (void)w; (void)h; }
    virtual void clear_clip_rect() {}
    // Blits a tightly packed RGBA8 image of w x h pixels at (x, y) (used by the minimap). The default draws pixel by
    // pixel; Renderer overrides it with a cached streaming texture.
    virtual void draw_rgba_image(int32_t x, int32_t y, int32_t w, int32_t h, const uint8_t* rgba) {
        for (int32_t j = 0; j < h; ++j) {
            for (int32_t i = 0; i < w; ++i) {
                const uint8_t* px = rgba + (static_cast<size_t>(j) * static_cast<size_t>(w) + static_cast<size_t>(i)) * 4u;
                fill_rect(x + i, y + j, 1, 1, ants::assets::ColorRGBA{px[0], px[1], px[2], px[3]});
            }
        }
    }
    /// Cached variant of draw_rgba_image: a nonzero `revision` matching the last uploaded image skips the GPU upload.
    /// Default fallback forwards to draw_rgba_image so mock IRenderers in tests require no changes.
    virtual void draw_rgba_image_cached(int32_t x, int32_t y, int32_t w, int32_t h, const uint8_t* rgba, uint64_t revision) {
        (void)revision;
        draw_rgba_image(x, y, w, h, rgba);
    }
    /// The same for a picture whose pixels may be see-through (alpha 0 .. 255 laid over what is there): the windows' pictures that the game cuts out of the original's bitmaps and the pieces of the original's
    /// corner. The default draws a pixel at a time, as draw_rgba_image's does.
    virtual void draw_rgba_blended(int32_t x, int32_t y, int32_t w, int32_t h, const uint8_t* rgba) {
        for (int32_t j = 0; j < h; ++j) {
            for (int32_t i = 0; i < w; ++i) {
                const uint8_t* px = rgba + (static_cast<size_t>(j) * static_cast<size_t>(w) + static_cast<size_t>(i)) * 4u;
                if (px[3] != 0) fill_rect(x + i, y + j, 1, 1, ants::assets::ColorRGBA{px[0], px[1], px[2], px[3]});
            }
        }
    }
    /// Draws a tightly packed RGBA8 image of `tex_w x tex_h` pixels (typically HiDPI / supersampled)
    /// into logical canvas rectangle `(dx, dy, dw, dh)` with alpha blending and linear filtering.
    /// A nonzero `revision` matching the last uploaded image in `slot` skips the GPU texture upload.
    /// Default fallback for mock/headless renderers is a no-op so unit tests require no overrides.
    virtual void draw_rgba_scaled_blended(int32_t dx, int32_t dy, int32_t dw, int32_t dh,
                                          int32_t tex_w, int32_t tex_h,
                                          const uint8_t* rgba,
                                          uint64_t revision = 0u,
                                          uint32_t slot = 0u) {
        (void)dx; (void)dy; (void)dw; (void)dh;
        (void)tex_w; (void)tex_h; (void)rgba; (void)revision; (void)slot;
    }
    /// Draws a cached 8-bit PNG file scaled from source rect `(sx, sy, sw, sh)` (full image when sw<=0||sh<=0)
    /// into `(dx, dy, dw, dh)` with linear filtering and active alpha_scale. Returns true if drawn.
    virtual bool draw_png_file(const std::string& path,
                               int32_t dx, int32_t dy, int32_t dw, int32_t dh,
                               int32_t sx = 0, int32_t sy = 0, int32_t sw = 0, int32_t sh = 0) {
        (void)path; (void)dx; (void)dy; (void)dw; (void)dh;
        (void)sx; (void)sy; (void)sw; (void)sh;
        return false;
    }
    /// Queries pixel dimensions of a cached 8-bit PNG file (loads once on first query).
    virtual bool query_png_size(const std::string& path, int32_t& out_w, int32_t& out_h) {
        (void)path; out_w = 0; out_h = 0;
        return false;
    }
    /// Invalidates any cached PNG texture or cached miss for `path` (e.g., when a thumbnail finishes downloading).
    virtual void invalidate_png_texture(const std::string& path) { (void)path; }
    /// The whole world of `level` as the game draws it (terrain, objects, plants, hills, food, power-ups, ants: the match screen's view of it, no HUD, no fog, no cursor) into `out`, at the
    /// state of `world` / `grid` (a simulation that was started for the level). A renderer that cannot draw offscreen (the test renderers that only count calls; a device without render
    /// targets) returns false and says why in `why` when it is given; Renderer::render_world_image is the real one. `max_side` > 0 limits the side of the offscreen target (0: what the device allows).
    virtual bool render_world_image(const ants::assets::LevelData& level, const ants::sim::WorldState& world, const ants::sim::Grid& grid, WorldImage& out, std::string* why = nullptr,
                                    int32_t max_side = 0) {
        (void)level; (void)world; (void)grid; (void)out; (void)max_side;
        if (why != nullptr) *why = "this renderer draws no offscreen images";
        return false;
    }
    /// Live 3D showcase helpers (overridden by Renderer when Renderer3D is active; default false in 2D/headless).
    virtual bool render_3d_podium_stage(const render3d::PodiumStageParams& params) {
        (void)params;
        return false;
    }
    virtual bool render_3d_ant_portraits(const std::vector<render3d::AntPortraitRequest>& requests) {
        (void)requests;
        return false;
    }
    /// Renders a crisp, anti-aliased directional chevron arrowhead at native display DPI pointing along unit vector (ux, uy).
    /// Returns true if drawn; mock/headless renderers return false to trigger the logical-canvas fallback.
    virtual bool draw_directional_arrow(float cx, float cy, float ux, float uy, float radius,
                                        ants::assets::ColorRGBA fill, ants::assets::ColorRGBA outline) {
        (void)cx; (void)cy; (void)ux; (void)uy; (void)radius; (void)fill; (void)outline;
        return false;
    }
    /// Draws the real 3D `lunchbox.glb` model inside a HUD badge well using scoped studio lighting
    /// (overridden by Renderer when Renderer3D is active; default no-op in 2D/headless).
    virtual void draw_hud_lunchbox_icon(const LayoutRect& well, float time_sec) {
        (void)well;
        (void)time_sec;
    }
    /// Draws a real 3D power-up model (`1=Bomber, 2=Fire, 3=Thief, 4=Combat, 5=Swimmer`) inside a HUD badge well
    /// using scoped studio lighting (overridden by Renderer when Renderer3D is active; default no-op in 2D/headless).
    virtual void draw_hud_powerup_icon(const LayoutRect& well, uint8_t powerup_type, float time_sec) {
        (void)well;
        (void)powerup_type;
        (void)time_sec;
    }
};

/**
 * @brief Texture cache converting raw paletted CHD sprites to 2D backend textures.
 */
class TextureCache {
public:
    TextureCache(IRenderBackend2D* backend, const ants::assets::AssetArchive& archive);
    ~TextureCache();

    TextureCache(const TextureCache&) = delete;
    TextureCache& operator=(const TextureCache&) = delete;

    TextureHandle get_sprite_texture(uint32_t sprite_id, bool mirrored = false, uint8_t team_id = TEAM_NONE);

    // Pure palette selection for one image under a color mode (see TEAM_NONE / ant_color above). Public so tests
    // can check the original's per-pixel color rule without an SDL renderer.
    static std::array<ants::assets::ColorRGBA, 256> compose_palette(const std::array<ants::assets::ColorRGBA, 256>& base,
                                                                    const std::string& image_name,
                                                                    uint8_t team_id);
    void clear();

private:
    IRenderBackend2D* backend_{nullptr};
    const ants::assets::AssetArchive& archive_;
    std::unordered_map<uint64_t, TextureHandle> textures_; // Key: (sprite_id << 9) | (team_id << 1) | (mirrored ? 1 : 0)
};

/**
 * @brief Hardware-accelerated 2D Renderer managing canvas, viewport, terrain, and sprites.
 */
class Renderer : public IRenderer {
public:
    Renderer();
    ~Renderer() override;

    Renderer(const Renderer&) = delete;
    Renderer& operator=(const Renderer&) = delete;

    bool init(SDL_Window* window,
              const ants::assets::AssetArchive& archive,
              BackendKind backend = BackendKind::Sdl2d);
    void shutdown();

    /// The size of the picture that the window shows (SDL's logical size: it scales to the window with the largest scale that fits, centred, bars where the shapes differ;
    /// the scaling is SDL's, fractional unless the window is a multiple of the canvas, filtered "nearest"). The original's 640 x 480 until it is told otherwise.
    void set_canvas_size(int32_t w, int32_t h);
    /// SDL's logical size applied again (the window changed size: the application asks on every size event)
    void refit_canvas();
    int32_t canvas_w() const noexcept { return canvas_w_; }
    int32_t canvas_h() const noexcept { return canvas_h_; }

    /// Where the picture that the game draws sits in the canvas: its top left corner and its size. Everything the game draws (the HUD, the pages, the world) is in the
    /// picture's own coordinates and lands at that corner plus them; nothing is drawn beyond the picture (the clip is the picture) and the bars around it stay black. The whole
    /// canvas (no corner, no clip) until it is told otherwise, and again after `set_canvas_size`: a match of the classic layout in a bigger canvas is
    /// `CanvasLayout::centred(640, 480)`. The plate of the frame rate is the canvas's, not the picture's: it is drawn with the picture set to the whole canvas.
    void set_picture(const LayoutRect& picture);
    const LayoutRect& picture() const noexcept { return picture_; }

    /// The geometry of the picture (screen_layout.hpp): the map view, which the world is drawn into and clipped to, comes from it; the camera takes it too. The original's
    /// layout until it is told otherwise.
    void set_layout(const ScreenLayout& layout);
    const ScreenLayout& layout() const noexcept { return layout_; }
    /// The part of the map view that a map of map_w x map_h tiles covers with the camera where it is (view and map intersected, in picture pixels): the clip of the world. The whole view for
    /// a map that is as big as the view or bigger.
    LayoutRect map_view_rect(uint32_t map_w, uint32_t map_h) const;
    /// THE ZOOM (view_zoom.hpp). The camera's `zoom` is 1 (the original's picture: the world is drawn straight into the view, exactly as it always was) or another level, from 2 down to the
    /// map's limit. At another zoom the world is drawn at ONE TEXEL PER WORLD PIXEL into an offscreen target that covers the world that the view shows (and a texel more on each side for the
    /// filter), halved as often as the zoom needs (a zoom below 0.5: every halving is the exact average of 2 x 2 texels), and the last level is scaled into the lattice of whole screen pixels
    /// at the zoom (view_zoom.hpp Pass): exactly at 2 (nearest: every world pixel a crisp 2 x 2 square), 1 and 0.5 (the 2 x 2 average) and at every power of two; nearest at every level from 1 up, the linear filter below 1, with
    /// the fractional position of the lattice in between (a renderer that places a rectangle at a fraction of a pixel; SDL's software renderer truncates it). Everything that is in screen space is
    /// drawn afterwards, on the canvas, at its own size: the hit point digits (Ctrl+L), the tile grid overlay, and (by the HUD and the application) the frame, the cursor and the rubber band.
    bool zoomed() const noexcept { return camera_.zoom != zoom::kNormal; }
    /// A test hook: draw the world through the offscreen target at the zoom 1 too (the result must be the picture that the direct path draws, pixel for pixel)
    void set_force_world_target(bool force) noexcept { force_world_target_ = force; }
    /// The most world pixels on one axis that the offscreen target can hold (the device's texture size less the margins of the pass), 0 when the renderer does not say: the limit of the zoom-out
    /// of a map that is bigger than a texture (view_zoom.hpp Fit::max_world)
    int32_t max_world_extent() const noexcept;
    /// A test hook: the device's texture size (texels on a side) as the pass sees it; 0 (the default) is what SDL says, which SDL's software renderer leaves unlimited (max_world_extent() is 0)
    void set_texture_side_for_test(int32_t side) noexcept { texture_side_override_ = side; }
    /// A test hook: the offscreen target cannot be made (what the fall-back to the zoom 1 picture is for); and a count of the world passes that went through the target (the zoom 1
    /// never does, unless it is forced: a test that compares the two paths can see that the pass really took the one it asks for)
    void set_fail_world_target(bool fail) noexcept { fail_world_target_ = fail; }
    /// A test hook for the other failure, the real one: SDL_CreateTexture of a target that is not there yet (or of another size) says no. The failure is then recorded (world_target_error), reported
    /// once, and lasts until retry_world_target() can make the target again.
    void set_fail_world_target_creation(bool fail) noexcept { fail_world_target_creation_ = fail; }
    uint64_t world_target_passes() const noexcept { return world_target_passes_; }
    /// THE OFFSCREEN TARGET CANNOT BE MADE (true while the failure lasts: SDL_CreateTexture / SDL_SetRenderTarget failed, or the test hook above). A zoomed world pass that finds this draws the zoom
    /// 1 picture instead, for that frame; what the player sees must then be what the game says, so the Application reads this every frame (enforce_zoom_limits) and takes the camera to the zoom 1
    /// and offers only that level until it is false again. The failure is reported once (to stderr), when it begins, not at every frame.
    bool world_target_failed() const noexcept { return fail_world_target_ || !world_target_error_.empty(); }
    /// The text of the failure of the target (SDL's own), empty when the last attempt worked; "" for the test hook
    const std::string& world_target_error() const noexcept { return world_target_error_; }
    /// While a real failure lasts the picture is the zoom 1 and no pass tries the target any more, so this is the way back: once every kWorldTargetRetryFrames frames it tries to make the largest
    /// target that a zoom needs (the zoom 0.5's), and clears the failure when that works. Nothing at all when there is no failure.
    void retry_world_target();
    static constexpr int32_t kWorldTargetRetryFrames = 120;
    /// What the pass keeps free of a texture's size (alignment and filter margins): max_world_extent() is the device's texture size less this
    static constexpr int32_t kPassMargin = 64;
    /// The lattice texture is the view and this many pixels more each way (the scaled picture and the fraction of its place)
    static constexpr int32_t kLatticeMargin = 12;

    void set_level(const ants::assets::LevelData& level);
    const SceneLevelCache& scene_level_cache() const noexcept { return scene_cache_; }
    const SceneList& scene_list() const noexcept { return scene_list_; }

    // Frame Lifecycle
    void begin_frame();
    void render_world(const ants::sim::WorldState& world,
                      const ants::sim::Grid& grid,
                      int32_t selected_unit_id,
                      const std::vector<uint32_t>& selected_unit_ids = {},
                      bool show_all_health_bars = false,
                      bool show_tile_grid = false,
                      int32_t mouse_x = -1,
                      int32_t mouse_y = -1,
                      int32_t selected_base_team_id = -1,
                      float sub_tick_time = 0.0f);
    void end_frame();
    /// Requests a synchronous GPU flush on the next backend present() (e.g. after focus/expose/countdown transitions).
    void set_present_sync(bool sync) noexcept { if (backend_) backend_->set_present_sync(sync); }
    void set_opaque_backbuffer_alpha(bool opaque) noexcept { if (backend_) backend_->set_opaque_backbuffer_alpha(opaque); }
    bool opaque_backbuffer_alpha() const noexcept { return backend_ && backend_->opaque_backbuffer_alpha(); }
    bool set_swap_interval(int32_t interval) { return backend_ ? backend_->set_swap_interval(interval) : false; }
    int32_t swap_interval() const noexcept { return backend_ ? backend_->swap_interval() : 0; }

    // Hooks used by the render-parity tests and offscreen harnesses
    // Draws only the static map layers (terrain + layer-2 objects) into the playfield clip; no ants, effects or fog.
    void render_map_layers(const ants::sim::Grid& grid, const ants::sim::WorldState* world = nullptr);
    // Draws all parts of one animation frame at screen position (sx, sy) in the original part order.
    void draw_animation_frame(const ants::assets::AnimationSubItem& sub, int32_t sx, int32_t sy,
                              bool mirrored = false, uint8_t color = TEAM_NONE) {
        draw_frame_parts(sub, sx, sy, mirrored, color);
    }

    // IRenderer Implementation
    void draw_sprite(uint32_t sprite_id, int32_t x, int32_t y, bool mirrored = false) override;
    void draw_named_sprite(const std::string& name, int32_t x, int32_t y, bool mirrored = false) override;
    void draw_sprite_region(uint32_t sprite_id, int32_t x, int32_t y, int32_t w, int32_t h, int32_t sx, int32_t sy, int32_t sw, int32_t sh) override;
    void draw_rgba_blended(int32_t x, int32_t y, int32_t w, int32_t h, const uint8_t* rgba) override;
    void draw_rgba_scaled_blended(int32_t dx, int32_t dy, int32_t dw, int32_t dh,
                                  int32_t tex_w, int32_t tex_h,
                                  const uint8_t* rgba,
                                  uint64_t revision = 0u,
                                  uint32_t slot = 0u) override;
    bool draw_png_file(const std::string& path,
                       int32_t dx, int32_t dy, int32_t dw, int32_t dh,
                       int32_t sx = 0, int32_t sy = 0, int32_t sw = 0, int32_t sh = 0) override;
    bool query_png_size(const std::string& path, int32_t& out_w, int32_t& out_h) override;
    void invalidate_png_texture(const std::string& path) override;
    /// Maximum number of live GPU PNG textures retained in the LRU cache (bounded VRAM).
    static constexpr size_t kMaxPngTextures = 48;
    /// (for tests) Number of live GPU PNG textures currently cached in `png_textures_`.
    size_t png_texture_count() const noexcept;
    void set_origin(int32_t x, int32_t y) override { origin_ = LayoutPoint{x, y}; }
    void set_alpha_scale(int32_t alpha) override { alpha_scale_ = static_cast<uint8_t>(std::clamp(alpha, 0, 255)); }
    int32_t alpha_scale() const noexcept { return alpha_scale_; }
    double output_scale() const override;
    bool face_text_ready() const override;
    int32_t face_text_width(const std::string& text, int32_t em_tenths) const override;
    void draw_face_text(const std::string& text, int32_t x, int32_t baseline, ants::assets::ColorRGBA color, int32_t em_tenths) override;
    const LayoutPoint& origin() const noexcept { return origin_; }
    void fill_rect(int32_t x, int32_t y, int32_t w, int32_t h, ants::assets::ColorRGBA color) override;
    void draw_rect(int32_t x, int32_t y, int32_t w, int32_t h, ants::assets::ColorRGBA color) override;
    void draw_gradient_h(int32_t x, int32_t y, int32_t w, int32_t h, ants::assets::ColorRGBA color, bool reverse = false) override;
    void draw_gradient_v(int32_t x, int32_t y, int32_t w, int32_t h, ants::assets::ColorRGBA color, bool reverse = false) override;
    void draw_soft_particle(float cx, float cy, float rx, float ry,
                            ants::assets::ColorRGBA color,
                            ParticleSprite sprite,
                            bool additive = false) override;
    /// Generates the procedural 256x64 RGBA8 soft-particle atlas (4x 64x64 sprites); exposed for headless testing.
    static constexpr int32_t kParticleAtlasTileSize = 64;
    static constexpr int32_t kParticleAtlasWidth = kParticleAtlasTileSize * 4;
    static constexpr int32_t kParticleAtlasHeight = kParticleAtlasTileSize;
    static std::vector<uint8_t> build_particle_atlas_rgba();
    void draw_text(const std::string& text, int32_t x, int32_t y, ants::assets::ColorRGBA color) override;
    void draw_text(const std::string& text, int32_t x, int32_t y, ants::assets::ColorRGBA color, FontSize size) override;
    void draw_text_squeezed(const std::string& text, int32_t x, int32_t y, ants::assets::ColorRGBA color, FontSize size, int32_t max_width) override;
    int32_t get_text_width(const std::string& text, FontSize size = FontSize::Px12) const override;
    /// The cell height of the size: exactly the original's (the line distance of a label), with or without a TrueType font
    int32_t get_text_height(FontSize size = FontSize::Px12) const override;
    /// The TrueType point size (at the 2x supersampling of draw_text) whose cell height in the 640 x 480 canvas is `cell_px`, for a font whose
    /// ascent + descent is `cell_ratio` em
    static int32_t ttf_point_size(int32_t cell_px, double cell_ratio) noexcept;
    bool dialog_text_ready() const override;
    int32_t dialog_text_width(const std::string& text, int32_t em_tenths) const override;
    void draw_dialog_text(const std::string& text, int32_t x, int32_t baseline, ants::assets::ColorRGBA color, int32_t em_tenths) override;
    /// The file of the windows' face (Libre Baskerville in assets/fonts/); empty or a file that does not open: no face
    void set_dialog_font_path(const std::string& path);
    /// The folder that holds `Original-Ants/` (the bundled fonts) for a game that was unpacked from a download; empty (the default): relative to the working folder. Before init().
    void set_data_root(const std::string& root) { data_root_ = root; }
    const std::string& dialog_font_path() const noexcept { return dialog_path_; }
    void set_hud_team(uint8_t team_id) override { hud_team_id_ = team_id; }
    void set_clip_rect(int32_t x, int32_t y, int32_t w, int32_t h) override;
    void clear_clip_rect() override;
    /// The ant health marks (health_marks.hpp; renderer_health.cpp): which ants wear a bar or a number, and how many picture pixels stand for one CSS pixel of the page (a canvas that is shown
    /// small gets thicker bars). A renderer draws none until it is asked (the application asks every frame). Style Number is the original's own Ctrl+L number: white digits at the ant's lower right.
    /// `scale_digits` false (the native build) keeps the number the original's whatever the density: only the bars follow it
    void set_health_marks(health::Setting setting, double picture_px_per_css = 1.0, bool scale_digits = true);
    health::Setting health_marks() const noexcept { return health_; }
    /// The damage and heal numbers (health_changes.hpp; renderer_health.cpp). `tracker` null is the setting Off: nothing is read, nothing is drawn. `now_ms` is the numbers' own clock (it stops while the match is
    /// paused). They keep one size on every canvas and stand centred on the ant's body.
    void set_health_changes(health::ChangeTracker* tracker, int64_t now_ms);
    /// The numbers' font, the original's fixed system font (the 8 x 15 raster "Fixedsys"): a cell is `kFixedCellW` x `kFixedCellH` pixels; only digits and '-' have glyphs (nothing else is drawn)
    /// `scale` makes every font pixel `scale` x `scale` (the cell grows right and down from (x, y); the phone look, health_marks.hpp: digit_scale). Plain: nothing is drawn round a glyph
    void draw_fixed_text(const std::string& text, int32_t x, int32_t y, ants::assets::ColorRGBA color, int32_t scale = 1);
    /// The numbers (hit points, damage and heal, score) in the game's TrueType font, rasterised at the real output resolution (renderer_numbers.cpp): the hit points and the damage and heal numbers are plain glyphs,
    /// the score numbers that rise from a hill and the results page's have the outline. `classic` true (the default for now) keeps the old drawing (the 8 x 15 raster digits and the archive's digit sprites); it is also
    /// what is drawn when no font was found. A prototype switch.
    void set_classic_numbers(bool classic) noexcept { classic_numbers_ = classic; }
    bool classic_numbers() const noexcept { return classic_numbers_; }
    /// (a test hook) the face's file that the numbers use: empty is no face (the classic numbers are drawn); a file that does not open draws no number
    void set_number_font_path(const std::string& path) { number_path_ = path; font_per_point_ = 0.0; clear_number_pictures(); }
    /// The face's file that the numbers use now (the bundled Libre Franklin Black, else the face that draw_text uses; empty: none)
    const std::string& number_font_path() const noexcept { return number_path_; }
    /// The face of the numbers: the bundled heavy file `black_file` when it opens, else `text_face` (the face that draw_text uses: the Medium on a normal install, with the same outline); empty when there is
    /// no text face either (the classic digits are drawn)
    static std::string choose_number_face(const std::string& text_face, const std::string& black_file);
    /// The font's numbers are the ones drawn now (not the classic switch, and a face was found)
    bool font_numbers() const noexcept { return !classic_numbers_ && !number_path_.empty(); }
    /// A team's score number, a results column's number or a digit of the match clock, in the numbers' face (white or `color`; the thick outline when `outlined`), as tall as `ink_h` canvas pixels
    /// (the outline counted when there is one) and never wider than `box_w` (squeezed to it when wider: the draw_text_squeezed rule); `align` puts it at `x` (starting, ending or centred). false when
    /// the font numbers are off: the caller draws the old way
    bool draw_number_text(const std::string& text, int32_t x, int32_t y, int32_t box_w, int32_t ink_h, NumberAlign align, ants::assets::ColorRGBA color, bool outlined) override;
    bool draw_world_label(const std::string& text, int32_t center_x, int32_t y, int32_t max_w, int32_t ink_h, ants::assets::ColorRGBA color) override;
    bool draw_directional_arrow(float cx, float cy, float ux, float uy, float radius,
                                ants::assets::ColorRGBA fill, ants::assets::ColorRGBA outline) override;
    /// (public for the tests) The output's own pixels: SDL's logical size is switched off while the numbers are drawn (`NativeFrame` keeps what to put back)
    struct NativeFrame {
        double scale{1.0};                         // output pixels per canvas pixel
        int32_t x{0}, y{0};                        // where the canvas starts in the output
        SDL_Rect clip{0, 0, 0, 0};
        bool clipped{false};
        bool on{false};
    };
    NativeFrame begin_native();
    void end_native(const NativeFrame& frame);
    static constexpr int32_t kFixedCellW = 8;
    static constexpr int32_t kFixedCellH = 15;
    void draw_rgba_image(int32_t x, int32_t y, int32_t w, int32_t h, const uint8_t* rgba) override;
    void draw_rgba_image_cached(int32_t x, int32_t y, int32_t w, int32_t h, const uint8_t* rgba, uint64_t revision) override;

    // Camera Accessors
    ViewportCamera& camera() noexcept { return camera_; }

    // Helpers
    bool enable_view_3d(const std::string& override_models_dir = {}, std::string* error_out = nullptr);
    void disable_view_3d() noexcept;
    bool is_view_3d_active() const noexcept { return view_3d_active_; }
    static bool parse_lighting_preset(const std::string& name, render3d::LightingPreset& out) noexcept;
    static const char* lighting_preset_id(render3d::LightingPreset preset) noexcept;
    static const char* lighting_preset_label(render3d::LightingPreset preset) noexcept;
    void set_lighting_preset_3d(render3d::LightingPreset preset) noexcept { lighting_preset_3d_ = preset; }
    bool set_lighting_preset_3d(const std::string& name) noexcept;
    render3d::LightingPreset lighting_preset_3d() const noexcept { return lighting_preset_3d_; }
    void set_storm_seed_3d(uint32_t seed) noexcept { storm_seed_3d_ = seed; }
    uint32_t storm_seed_3d() const noexcept { return storm_seed_3d_; }
    float animation_time_sec() const noexcept { return static_cast<float>(template_now_ms_) * 0.001f; }
    void set_hyperrealism_preview(bool enabled) noexcept;
    bool hyperrealism_preview() const noexcept;
    void set_render_scale_3d(float scale) noexcept;
    float render_scale_3d() const noexcept { return render_scale_3d_; }
    bool load_hyper_photo_assets(const std::string& dir);
    void set_graphics_quality_3d(render3d::GraphicsQuality quality) noexcept { graphics_quality_3d_ = quality; }
    render3d::GraphicsQuality graphics_quality_3d() const noexcept { return graphics_quality_3d_; }
    void set_shadows_3d(bool enabled) noexcept { shadows_enabled_3d_ = enabled; }
    bool shadows_3d() const noexcept { return shadows_enabled_3d_; }
    void set_web_resolution_cap_3d(int32_t target_w, int32_t target_h) noexcept;
    void set_custom_team_colors(const CustomTeamColors& overrides);
    const CustomTeamColors& custom_team_colors() const noexcept { return custom_team_colors_; }
    void set_flyover_camera(const render3d::FlyoverCamera3D& cam) noexcept { flyover_camera_ = cam; }
    void clear_flyover_camera() noexcept { flyover_camera_ = render3d::FlyoverCamera3D{}; }
    const render3d::FlyoverCamera3D& flyover_camera() const noexcept { return flyover_camera_; }
    void set_tutorial_beacons(const std::vector<render3d::TutorialBeacon3D>* beacons) noexcept { tutorial_beacons_ = beacons; }
    render3d::Renderer3D* renderer_3d() noexcept { return renderer_3d_.get(); }
    const render3d::Renderer3D* renderer_3d() const noexcept { return renderer_3d_.get(); }
    /// Epic #339 Stage 2C: the live 3D world on the SDL_GPU RHI (set when the 3D view runs on SdlGpu2dBackend).
    render3d::gpu::Gpu3DWorldRenderer* gpu_world_3d() noexcept { return gpu_world_3d_.get(); }
    const render3d::gpu::Gpu3DWorldRenderer* gpu_world_3d() const noexcept { return gpu_world_3d_.get(); }
    SDL_Renderer* get_sdl_renderer() const noexcept { return backend_ ? backend_->sdl_renderer() : nullptr; }
    IRenderBackend2D* backend() const noexcept { return backend_.get(); }
    BackendKind backend_kind() const noexcept { return backend_ ? backend_->kind() : BackendKind::Sdl2d; }
    bool handles_event_scaling() const noexcept { return backend_ ? backend_->handles_event_scaling() : true; }
    void window_to_logical(float win_x, float win_y, float& log_x, float& log_y) const noexcept {
        if (backend_) backend_->window_to_logical(win_x, win_y, log_x, log_y);
        else { log_x = win_x; log_y = win_y; }
    }
    void logical_to_window(float log_x, float log_y, int32_t& win_x, int32_t& win_y) const noexcept {
        if (backend_) backend_->logical_to_window(log_x, log_y, win_x, win_y);
        else { win_x = static_cast<int32_t>(log_x); win_y = static_cast<int32_t>(log_y); }
    }
    bool get_output_size(int32_t& out_w, int32_t& out_h) const noexcept {
        if (!backend_) { out_w = 0; out_h = 0; return false; }
        backend_->get_output_size(out_w, out_h);
        return out_w > 0 && out_h > 0;
    }
    void request_screenshot(const std::string& path) { pending_screenshot_ = path; }
    bool save_screenshot(const std::string& path);
    /// Captures the live rendered backbuffer right before swap and copies it to the OS clipboard (with optional composited cursor).
    void request_clipboard_screenshot(bool with_cursor = true) noexcept {
        pending_clipboard_screenshot_ = true;
        pending_clipboard_with_cursor_ = with_cursor;
    }
    bool pending_clipboard_screenshot() const noexcept { return pending_clipboard_screenshot_; }
    bool pending_clipboard_with_cursor() const noexcept { return pending_clipboard_with_cursor_; }
    void set_on_clipboard_screenshot(std::function<void(bool, bool)> cb) { on_clipboard_screenshot_ = std::move(cb); }
    bool copy_screenshot_to_clipboard();
    /// IRenderer::render_world_image with the game's own drawing (render_world) into render-target textures: the level is set up as for a new match (set_level), the camera shows a window
    /// of the world, and the pixels are read back. A world that fits the device's texture size (and `max_side`, 0 = no limit of its own; at most 2048) is drawn in one go, a bigger one in
    /// tiles of 1536 pixels with 256 pixels of the neighbours around each (an object is drawn when its anchor is near the view, so that what crosses a seam is drawn by both
    /// tiles). Nothing of the live game changes: the level that the renderer shows, the camera, the layout, the picture and the clip are put back (the preview of a map does not touch a match).
    bool render_world_image(const ants::assets::LevelData& level, const ants::sim::WorldState& world, const ants::sim::Grid& grid, WorldImage& out, std::string* why = nullptr,
                            int32_t max_side = 0) override;
    bool render_3d_podium_stage(const render3d::PodiumStageParams& params) override;
    bool render_3d_ant_portraits(const std::vector<render3d::AntPortraitRequest>& requests) override;
    void draw_hud_lunchbox_icon(const LayoutRect& well, float time_sec) override;
    void draw_hud_powerup_icon(const LayoutRect& well, uint8_t powerup_type, float time_sec) override;
    static size_t get_anim_subitem_by_time(const ants::assets::AnimationSequence& seq, uint32_t now_ms);

    // Template animation clock (terrain, objects). It starts at set_level(); tests can pin it to a fixed ms value.
    void pin_animation_clock(uint32_t ms_since_map_load) noexcept {
        anim_clock_pin_ms_ = static_cast<int64_t>(ms_since_map_load);
        template_now_ms_ = ms_since_map_load;
        ++frame_counter_;
    }
    void unpin_animation_clock() noexcept { anim_clock_pin_ms_ = -1; }

    // Software Cursor & Transient Effects
    void spawn_transient_effect(const std::string& anim_name, int32_t px, int32_t py, bool is_screen_space = false);
    void update_transient_effects(float dt);
    /// The place where the last frame drew an ant of `world`, in world pixels: the engine's place and the frames of its clip that had ended since the tick (what the sprite is
    /// drawn at). False for an ant that the picture does not draw. The renderer draws by it, and the tests measure the path of an ant by it
    bool drawn_point(const ants::sim::WorldState& world, const ants::sim::AntSnapshot& engine_ant, int32_t& x, int32_t& y) const;
    /// The game's own pointer at the click point (screen_x, screen_y): 3D pointers in 3D mode, or the original's sprites in 2D Classic mode.
    void render_software_cursor(CursorType type, int32_t screen_x, int32_t screen_y, uint32_t anim_tick = 0);
    /// Custom 3D OS hardware cursor controls (zero-latency native cursor on desktop; software texture fallback on web/headless).
    void set_hardware_cursor_enabled(bool enabled);
    bool hardware_cursor_enabled() const noexcept { return hw_cursor_allowed_; }
    void set_cursor_size_3d(int slider_val);
    void set_web_gpu_timing_flags(bool show_timings, bool defer_end) noexcept {
        show_gpu_timings_3d_ = show_timings;
        defer_gpu_timer_end_3d_ = defer_end;
    }
    int cursor_size_3d() const noexcept { return cursor_size_3d_; }
    bool uses_hardware_cursor_3d() const noexcept;
    int32_t applied_hardware_cursor_3d() const noexcept { return hw_cursor_applied_; }
    uint64_t software_cursor_draws() const noexcept { return sw_cursor_draw_count_; }
    void apply_hardware_cursor_3d(CursorType type);
    void restore_default_cursor() noexcept;

private:
    void render_terrain_layer1(const SceneList& scene);
    void render_terrain_layer2_structures(const SceneList& scene);
    void render_fog_of_war(const SceneList& scene);
    void draw_sorted_entities(const SceneList& scene);
    void draw_scene_effects(const SceneList& scene, bool skip_3d_vfx = false);
    void draw_overlays(const SceneList& scene, bool skip_3d_vfx = false);
    int64_t overlay_now_ms() const;
    void draw_score_number(int32_t amount, int32_t world_x, int32_t world_y);
    void render_tile_grid(const ants::sim::Grid& grid, int32_t mouse_x, int32_t mouse_y);
    // Draws all parts of one animation frame, last stored part first (original order), at screen position (sx, sy).
    void draw_frame_parts(const ants::assets::AnimationSubItem& sub, int32_t sx, int32_t sy, bool mirrored = false,
                          uint8_t color = TEAM_NONE);
    // Current frame of the shared template of Table-4 animation `anim_id` (all users of an id show the same frame).
    size_t template_frame_index(int32_t anim_id);
    void draw_template_screen(int32_t anim_id, int32_t sx, int32_t sy, uint8_t color = TEAM_NONE);
    void draw_template_world(int32_t anim_id, int32_t world_x, int32_t world_y, uint8_t color = TEAM_NONE);
    const AnimBounds& anim_bounds(int32_t anim_id);
    void draw_single_ant(const SceneAnt& ant);
    void draw_anthill_selection_brackets(int32_t cx, int32_t cy, uint32_t elapsed_ms = 0);
    /// Everything that set_level derives from a level (and the clock that starts with it): render_world_image swaps it out and back, so that drawing another level offscreen leaves the shown
    /// level as it was. A member that set_level writes belongs here.
    struct LevelState {
        uint32_t map_width{0};
        uint32_t map_height{0};
        SceneLevelCache scene_cache{};
        std::vector<AnimBounds> anim_bounds;
        std::vector<uint32_t> anim_frame_stamp;
        std::vector<uint16_t> anim_frame_cache;
        uint32_t map_epoch_ms{0};
        uint32_t template_now_ms{0};
        int32_t anim_id_plus{-1};
        int32_t anim_id_minus{-1};
        int32_t anim_id_digit[10]{-1, -1, -1, -1, -1, -1, -1, -1, -1, -1};
    };
    void swap_level_state(LevelState& other) noexcept;

#ifdef ANTS_ENABLE_SDL_TTF
    struct CachedTextEntry {
        TextureHandle texture{};
        int32_t width{0};
        int32_t height{0};
        uint32_t last_frame{0};
    };

    struct TextCacheKey {
        std::string text;
        uint32_t color{0};
        uint8_t size{0};

        bool operator==(const TextCacheKey& o) const noexcept {
            return color == o.color && size == o.size && text == o.text;
        }
    };

    struct TextCacheKeyHash {
        size_t operator()(const TextCacheKey& k) const noexcept {
            size_t h1 = std::hash<std::string>{}(k.text);
            size_t h2 = std::hash<uint32_t>{}(k.color);
            return h1 ^ (h2 << 1) ^ (static_cast<size_t>(k.size) << 2);
        }
    };

    struct TextWidthKey {
        std::string text;
        int32_t font_key{0};

        bool operator==(const TextWidthKey& o) const noexcept {
            return font_key == o.font_key && text == o.text;
        }
    };

    struct TextWidthKeyHash {
        size_t operator()(const TextWidthKey& k) const noexcept {
            return std::hash<std::string>{}(k.text) ^ (std::hash<int32_t>{}(k.font_key) << 1);
        }
    };

    void evict_oldest_half_text_cache(std::unordered_map<std::string, CachedTextEntry>& cache);
    mutable std::unordered_map<TextWidthKey, int32_t, TextWidthKeyHash> text_width_cache_;
    mutable int8_t dialog_face_ok_{-1};                           // whether that file opens: -1 not asked, 0 no, 1 yes
    mutable std::unordered_map<int32_t, TTF_Font*> dialog_fonts_;  // by em in tenths of a pixel, opened at twice the size (the 2x supersampling of draw_text)
    std::unordered_map<std::string, CachedTextEntry> dialog_cache_;
    TTF_Font* dialog_font(int32_t em_tenths) const;
    void drop_dialog_fonts();
    mutable std::unordered_map<int32_t, TTF_Font*> face_fonts_;    // the game's face at any size (face_text_ready), by em in tenths of a pixel, opened at twice the size
    std::unordered_map<std::string, CachedTextEntry> face_cache_;
    TTF_Font* face_font(int32_t em_tenths) const;
    static constexpr size_t kFontSizes = 9;          // the enumerators of FontSize
    static size_t font_index(FontSize size) noexcept;
    TTF_Font* font_for(FontSize size) const noexcept { return fonts_[font_index(size)]; }
    std::array<TTF_Font*, kFontSizes> fonts_{};
    bool ttf_initialized_{false};
    uint32_t text_frame_counter_{0};
    std::unordered_map<TextCacheKey, CachedTextEntry, TextCacheKeyHash> text_cache_;
#endif

    std::string dialog_path_;                              // the windows' face (set_dialog_font_path)
    std::unique_ptr<IRenderBackend2D> backend_;
    TextureHandle rgba_texture_{};         // streaming texture for draw_rgba_image
    void drop_art_textures();
    std::array<TextureHandle, 12> fixed_glyphs_{};   // draw_fixed_text: '0' .. '9', '-' and '+', built on first use
    std::unordered_map<uint64_t, TextureHandle> blend_textures_;   // draw_rgba_blended: one for each different picture (by what it holds)
    struct ScaledRgbaSlot {
        TextureHandle texture{};
        int32_t w{0};
        int32_t h{0};
        uint64_t rev{0};
    };
    std::unordered_map<uint32_t, ScaledRgbaSlot> scaled_rgba_slots_;   // draw_rgba_scaled_blended: independent cached HiDPI streaming slots
    int32_t rgba_texture_w_{0};
    int32_t rgba_texture_h_{0};
    uint64_t rgba_texture_rev_{0};
    const ants::assets::AssetArchive* archive_{nullptr};
    std::unique_ptr<TextureCache> texture_cache_;
    ViewportCamera camera_;

    uint32_t map_width_{0};
    uint32_t map_height_{0};
    SceneLevelCache scene_cache_{};
    SceneList scene_list_{};
    SceneSelectionClocks selection_clocks_{};
    std::vector<AnimBounds> anim_bounds_;            // lazily filled, indexed by animation id
    std::vector<uint32_t> anim_frame_stamp_;         // per-animation cache of the current template frame
    std::vector<uint16_t> anim_frame_cache_;
    uint32_t frame_counter_{0};
    uint32_t map_epoch_ms_{0};                       // template clocks start when the map is loaded
    uint32_t template_now_ms_{0};                    // ms since map_epoch_ms_ for this frame
    int64_t anim_clock_pin_ms_{-1};                  // >= 0: fixed template clock (tests / harness)
    int32_t anim_id_plus_{-1};
    int32_t anim_id_minus_{-1};
    int32_t anim_id_digit_[10]{-1, -1, -1, -1, -1, -1, -1, -1, -1, -1};
    std::string pending_screenshot_;
    bool pending_clipboard_screenshot_{false};
    bool pending_clipboard_with_cursor_{true};
    std::function<void(bool, bool)> on_clipboard_screenshot_;
    uint8_t hud_team_id_{0};
    health::Setting health_{health::When::Off, health::Style::Bar};
    bool health_thick_{false};
    int32_t digit_scale_{1};          // the number's size on a canvas shown small (health::digit_scale)
    ScreenLayout layout_{ScreenLayout::classic()};
    int32_t canvas_w_{CANVAS_WIDTH};
    int32_t canvas_h_{CANVAS_HEIGHT};
    LayoutRect picture_{0, 0, CANVAS_WIDTH, CANVAS_HEIGHT};
    bool picture_inset_{false};            // the picture is smaller than the canvas: its corner is added to every position and it is the clip
    uint8_t alpha_scale_{255};             // set_alpha_scale: the share of its opacity that what is drawn keeps (255: all of it)
    uint8_t scaled_alpha(uint8_t a) const noexcept { return alpha_scale_ == 255 ? a : static_cast<uint8_t>((static_cast<int32_t>(a) * alpha_scale_ + 127) / 255); }
    /// One copy of a texture whose own opacity is `own_alpha`, kept under the alpha scale (set_alpha_scale): every picture of a window that goes through it is see-through with the rest
    void copy_scaled(TextureHandle tex, const SDL_Rect* src, const SDL_Rect* dst, int32_t own_alpha = 255);
    LayoutPoint origin_{};                 // set_origin: what a window of the original's own screen is moved by (nothing, outside the HUD's pages and dialogs)
    /// A rectangle of the picture's own coordinates as SDL gets it (the picture's corner added, and the origin of a window)
    SDL_Rect placed(int32_t x, int32_t y, int32_t w, int32_t h) const noexcept { return SDL_Rect{x + picture_.x + origin_.x, y + picture_.y + origin_.y, w, h}; }
    /// The width that a text of `w` pixels is copied into while draw_text_squeezed draws it (its own width when no squeeze is asked for or it is narrower)
    int32_t squeezed(int32_t w) const noexcept { return squeeze_width_ > 0 && w > squeeze_width_ ? squeeze_width_ : w; }
    int32_t squeeze_width_{0};
    void restore_clip();

    // The world pass (see zoomed()). While `in_world_target_` the renderer draws into the target: the camera is a camera of zoom 1 whose view is the target (so every position of the world
    // code is a texel), the picture is the whole target, there is no origin, and world_view() is the target. begin_world_target() sets this up (the plan: view_zoom.hpp Pass), end_world_target()
    // puts everything back, halves the target as often as the plan says and puts the last level into the view in whole screen pixels.
    LayoutRect world_view() const noexcept { return in_world_target_ ? target_view_ : layout_.view(); }
    bool begin_world_target(int64_t map_w_px, int64_t map_h_px);
    void end_world_target();
    struct PassTexture {
        TextureHandle texture{};
        int32_t w{0};
        int32_t h{0};
    };
    bool ensure_texture(PassTexture& t, int32_t tw, int32_t th, bool report);   // a target texture of this size (made if there is none or it is another size); false, with world_target_error_ set (and reported when `report`), when it cannot be made
    void destroy_texture(PassTexture& t) noexcept;
    void note_world_target_error(const char* what);     // the error of a failure: reported (once per failure) and kept in world_target_error_
    std::string world_target_error_;
    int32_t world_target_retry_frames_{0};
    bool in_world_target_{false};
    bool force_world_target_{false};
    bool fail_world_target_{false};
    bool fail_world_target_creation_{false};
    int32_t texture_side_override_{0};        // the test hook of set_texture_side_for_test()
    bool software_{false};                    // SDL's software renderer: it truncates the fractional rectangle of a copy (and cuts a scaled copy that a clip cuts with a rounding of its source)
    uint64_t world_target_passes_{0};
    LayoutRect target_view_{};
    std::vector<PassTexture> pass_levels_;    // [0] the world at one texel per world pixel, [k] the same halved k times
    PassTexture lattice_;                     // the last level scaled into whole screen pixels (the view and a few pixels more), the view is cut out of it
    zoom::Pass plan_;                         // the plan of the pass in progress
    struct TargetPass {
        ViewportCamera camera;                 // the camera that was replaced by the pass's own
        LayoutRect picture{};
        bool picture_inset{false};
        LayoutPoint origin{};
    } pass_;
    void draw_health_marks();       // (the bars, the numbers that a zoomed pass kept for the copy, and the damage and heal numbers)
    void draw_bars();
    /// The original's hit point numbers (Show health as: Number) of a zoomed pass: text, not world art, so they are drawn after the copy, at one size, top left at the screen position of the sprite
    struct DeferredDigits {
        std::string text;
        int32_t wx{0};
        int32_t wy{0};
    };
    std::vector<DeferredDigits> deferred_digits_;
    void draw_deferred_digits();
    /// The damage and heal numbers: the tracker (null = Off), its clock and the size they are drawn at. The pictures of "-12" and "+7" are made once (plain white 7 x 10 pixel glyphs) and tinted
    health::ChangeTracker* changes_{nullptr};
    int64_t changes_now_ms_{0};
    struct ChangePicture {
        std::string text;
        TextureHandle texture{};
        int32_t w{0};
        int32_t h{0};
    };
    std::vector<ChangePicture> change_pictures_;
    const ChangePicture* change_picture(const std::string& text);
    // The numbers in the TrueType font (renderer_numbers.cpp)
    bool classic_numbers_{false};                  // (the hidden fallback: the old drawing, chosen by a test or a picture; it is also what is drawn when no face was found)
    std::string data_root_;                        // set_data_root
    std::string ttf_path_;                         // the face that draw_text uses (empty: none was found)
    std::string number_path_;                      // the face of the numbers: the bundled Libre Franklin Black, else ttf_path_ (empty: none was found, the classic numbers are drawn)
    struct NumberPicture {
        std::string text;
        int32_t height_px{0};                      // the wanted height of what shows in output pixels (a plain picture: the digit; an outlined one: the digit and its old one pixel outline)
        int32_t outline_px{0};
        TextureHandle texture{};
        int32_t w{0}, h{0};                        // the texture
        int32_t box_x{0}, box_y{0}, box_w{0}, box_h{0};   // the box of what shows (glyphs, and the outline if there is one) in the texture: the digits' height, the text's width
        uint64_t used{0};                          // when it was made or last asked for (number_tick_): the oldest go first
    };
    std::vector<NumberPicture> number_pictures_;
    struct DigitFont {                             // the face at the size whose digit is `digit_px` tall: the fill, and the same face with an outline (TTF_Font*, kept as void* so that this header needs no SDL_ttf)
        int32_t digit_px{0};
        int32_t outline{0};
        void* fill{nullptr};
        void* edge{nullptr};
        uint64_t used{0};                          // when it was opened or last used (number_tick_)
    };
    std::vector<DigitFont> digit_fonts_;
    double font_per_point_{0.0};                   // the height of a digit per point of the face (measured once)
    const NumberPicture* number_picture(const std::string& text, int32_t height_px, int32_t outline_px);
    void clear_number_pictures();                  // every picture and every face
    void evict_number_pictures();                  // the oldest quarter of the pictures (the faces stay open)
    void evict_number_fonts();                     // the oldest quarter of the faces (their pictures stay)
    void drop_number_fonts();
    uint64_t number_tick_{0};                      // a counter of the cache's uses (the age of a picture or a face)
    size_t number_font_opens_{0};                  // how many times a face was opened for a size (two a size: the fill and the outline)
    /// `x`, `y` are the canvas position of the box of what shows (its left and top edge; a centred one passes the middle); `width_px` > 0 stretches the box to that many output pixels; `shift_px` moves it that many
    /// output pixels right and down; `output_scale` is physical output pixels per logical canvas pixel.
    void draw_number_box(double output_scale, const NumberPicture& pic, double x, double y, bool centre_x, bool centre_y, health::Color color, int32_t alpha, double width_px = 0.0, int32_t shift_px = 0);
    /// The part of an animation's sprites that shows (the pixels that are not the color key), in the animation's own coordinates: the digit sprites' ink, not their cell
    AnimBounds anim_ink(int32_t anim_id);
    std::unordered_map<int32_t, AnimBounds> anim_ink_;
    struct ScoreDigit {
        int32_t amount{0};
        int32_t wx{0};
        int32_t wy{0};
    };
    std::vector<ScoreDigit> deferred_scores_;
    void draw_deferred_scores();
public:
    /// (for the tests) how many number pictures and fonts the cache holds, and its bounds
    size_t number_cache_size() const noexcept { return number_pictures_.size(); }
    size_t number_font_count() const noexcept { return digit_fonts_.size(); }
    size_t number_font_opens() const noexcept { return number_font_opens_; }
    static constexpr size_t kMaxNumberPictures = 512;
    static constexpr size_t kMaxNumberFonts = 64;
    /// (for the tests) the picture of a text drawn as the font numbers draw it: nullptr when there is no face; `box` gets the box of what shows
    bool font_number_box(const std::string& text, int32_t height_px, int32_t outline_px, int32_t& box_w, int32_t& box_h) {
        const NumberPicture* p = number_picture(text, height_px, outline_px);
        if (p == nullptr) return false;
        box_w = p->box_w;
        box_h = p->box_h;
        return true;
    }
private:
    void draw_font_digits(const LayoutRect& view, double zoom);
    void draw_font_changes();

    void draw_health_changes();
    void draw_ant_number(const SceneAnt& ant);
    std::vector<TransientEffect> transient_effects_{};
    uint32_t sub_tick_ms_{0};
    std::unique_ptr<render3d::Renderer3D> renderer_3d_;
    std::unique_ptr<render3d::gpu::Gpu3DWorldRenderer> gpu_world_3d_;
    bool view_3d_active_{false};
    bool gpu_world_3d_ready() const noexcept;
    bool has_3d_overlay_projection() const noexcept;
    render3d::OverlayProjection::Point overlay_ant_point_3d(uint32_t id, int32_t px, int32_t py) const noexcept;
    render3d::OverlayProjection::Point overlay_ground_point_3d(int32_t px, int32_t py) const noexcept;
    void render_world_gpu3d(const ants::sim::WorldState& world, const ants::sim::Grid& grid, const LayoutRect& covered);
    bool in_world_image_{false};
    render3d::LightingPreset lighting_preset_3d_{};
    uint32_t storm_seed_3d_{0u};
    bool hyperrealism_preview_{false};
    float render_scale_3d_{1.0f};
    render3d::GraphicsQuality graphics_quality_3d_{};
    int32_t web_target_w_3d_{0};
    int32_t web_target_h_3d_{0};
    bool show_gpu_timings_3d_{false};
    bool defer_gpu_timer_end_3d_{false};
#if defined(__EMSCRIPTEN__)
    bool shadows_enabled_3d_{false};
#else
    bool shadows_enabled_3d_{true};
#endif
    CustomTeamColors custom_team_colors_{};
    render3d::FlyoverCamera3D flyover_camera_{};
    const std::vector<render3d::TutorialBeacon3D>* tutorial_beacons_{nullptr};
    struct CachedPngTexture {
        TextureHandle texture{};
        int32_t w{0};
        int32_t h{0};
        uint64_t last_used{0};
        uint64_t file_size{0};
        int64_t file_mtime_ns{0};
        bool mipmaps{false};
        bool failed{false};
    };
    std::unordered_map<std::string, CachedPngTexture> png_textures_;
    uint64_t png_texture_tick_{0};
    CachedPngTexture* load_png_texture(const std::string& path);
    void evict_png_textures_if_needed();
    // Lazily-cached 256x1 / 1x256 linear-filtered quadratic alpha ramps: [0]=H fwd, [1]=H rev, [2]=V fwd, [3]=V rev.
    std::array<TextureHandle, 4> gradient_textures_{};
    TextureHandle ensure_gradient_texture(bool vertical, bool reverse);
    void draw_gradient(int32_t x, int32_t y, int32_t w, int32_t h, ants::assets::ColorRGBA color, bool vertical, bool reverse);
    // Lazily-cached 256x64 RGBA8 procedural soft-particle atlas (GlowOrb, SparkleStar, SoftPebble, EmberHalo).
    TextureHandle particle_atlas_tex_{};
    BlendMode particle_atlas_blend_{BlendMode::Blend};
    TextureHandle ensure_particle_atlas_texture();
    // Lazily-cached native-DPI analytic-SDF directional chevron texture (re-uploaded only when angle/size/color changes).
    TextureHandle arrow_tex_{};
    int32_t arrow_tex_size_{0};
    int32_t arrow_angle_q_{0};
    uint32_t arrow_fill_rgba_{0};
    uint32_t arrow_outline_rgba_{0};
    // Custom 3D cursor assets (assets/ui_3d/cursors/*.png): OS hardware cursors on desktop + linear GPU textures on web/headless.
    static constexpr size_t kCursorTypeCount = 15;
    SDL_Window* sdl_window_{nullptr};
    bool hw_cursor_allowed_{false};
    bool cursors_3d_loaded_{false};
    bool hw_cursors_ready_{false};
    int32_t hw_cursor_applied_{-1};
    uint64_t sw_cursor_draw_count_{0};
    int cursor_size_3d_{50};  // 0..99 slider (0 -> 18 px, 50 -> 32 px, 99 -> 64 px @ 1x DPI)
    std::array<SDL_Cursor*, kCursorTypeCount> hw_cursors_3d_{};
    std::array<TextureHandle, kCursorTypeCount> sw_cursors_3d_{};
    void ensure_cursors_3d_loaded();
    void drop_cursors_3d() noexcept;
    bool draw_cursor_3d_texture(CursorType type, int32_t screen_x, int32_t screen_y);
};

} // namespace ants::app
