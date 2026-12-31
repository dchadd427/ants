// The settings menu of the desktop game (game_menu_panel.hpp): one walk over the panel that draws it and lists its places, the input, and the rules of what a press does.
#include "ants_app/game_menu_panel.hpp"

#include <algorithm>
#include <cmath>
#include <memory>

#include "ants_app/unit_pen.hpp"
#include "ants_sim/game_strings.hpp"

namespace ants::app {

namespace {

using assets::ColorRGBA;

// The panel's numbers, in units (the panel is 720 x 484): the inside of its frame, the tabs, the well that holds the rows, the foot
constexpr int32_t kInX = 44, kInY = 38, kInR = kMenuPanelW - 44, kInB = kMenuPanelH - 36;
constexpr int32_t kTabW = 118, kTabH = 26, kTabPitch = 34, kTabTop = kInY + 52;
constexpr int32_t kWellX = kInX + 140, kWellY = kInY + 52, kWellW = kInR - kWellX, kWellH = 306;
constexpr int32_t kRowH = 46, kRowPad = 14, kHintLine = 12;
constexpr int32_t kSwitchW = 100, kSliderW = 160, kCycleW = 224, kButtonH = 26;
constexpr int32_t kFootY = kInB - 26;
constexpr int32_t kDropRowH = 26, kDropPadY = 4, kDropMaxVisible = 7;

// Frosted dark-glass 3D UI layout constants (720 x 484 logical units, matching StartMenu3D / MapSelect3D / Hud3D / Scorecard3D)
constexpr int32_t kHeadH3D = 50;
constexpr int32_t kSideX3D = 18, kSideY3D = 64, kSideW3D = 148, kTabH3D = 34, kTabPitch3D = 40;
constexpr int32_t kWellX3D = 180, kWellY3D = 64, kWellW3D = 522, kWellH3D = 352;
constexpr int32_t kFootTop3D = 428, kFootBtnH3D = 30, kFootBtnY3D = 441;
constexpr int32_t kSliderW3D = 170, kThumbW3D = 14, kSwitchW3D = 104, kCycleW3D = 224, kBtnH3D = 26;

constexpr ColorRGBA kVeil3D{6, 10, 14, 156};
constexpr ColorRGBA kGlassCard3D{14, 19, 24, 224};
constexpr ColorRGBA kGlassHead3D{18, 25, 33, 218};
constexpr ColorRGBA kGlassDeep3D{9, 13, 18, 236};
constexpr ColorRGBA kGlassShadow3D{4, 7, 10, 188};
constexpr ColorRGBA kGlassBorder3D{160, 178, 198, 72};
constexpr ColorRGBA kGlassGlint3D{255, 255, 255, 30};
constexpr ColorRGBA kDivider3D{148, 166, 186, 46};

constexpr ColorRGBA kGold3D{240, 188, 86, 255};
constexpr ColorRGBA kGoldRim3D{240, 188, 86, 118};
constexpr ColorRGBA kEmeraldIdle3D{22, 138, 74, 244};
constexpr ColorRGBA kEmeraldHover3D{32, 168, 92, 252};
constexpr ColorRGBA kEmeraldPress3D{16, 108, 58, 252};
constexpr ColorRGBA kEmeraldRim3D{112, 244, 168, 235};
constexpr ColorRGBA kEmeraldActiveBg3D{22, 68, 46, 224};

constexpr ColorRGBA kBtnIdle3D{20, 28, 36, 214};
constexpr ColorRGBA kBtnHover3D{32, 44, 56, 236};
constexpr ColorRGBA kBtnPress3D{11, 16, 22, 244};
constexpr ColorRGBA kCrimsonRim3D{226, 86, 92, 218};
constexpr ColorRGBA kCrimsonBg3D{56, 18, 24, 230};
constexpr ColorRGBA kCrimsonHover3D{82, 24, 32, 242};

constexpr ColorRGBA kTextPrimary3D{244, 247, 250, 255};
constexpr ColorRGBA kTextSecondary3D{184, 196, 210, 235};
constexpr ColorRGBA kTextMuted3D{132, 146, 162, 208};

const ColorRGBA kCream{244, 236, 226, 255};
const ColorRGBA kDim{168, 194, 184, 255};
const ColorRGBA kGold{246, 208, 88, 255};
const ColorRGBA kGround{15, 15, 23, 255};
const ColorRGBA kVeil{0, 0, 0, 150};
const ColorRGBA kTitle{23, 78, 66, 255};
const ColorRGBA kRule{43, 58, 54, 255};
const ColorRGBA kClay{206, 84, 31, 255};
const ColorRGBA kFrame{43, 99, 87, 255};
const ColorRGBA kSteel{60, 110, 98, 255};

/// What measures the text when there is nothing to draw on and no renderer was seen yet (every character 6 px wide: the IRenderer defaults)
class NoMetrics final : public IRenderer {
public:
    void draw_sprite(uint32_t, int32_t, int32_t, bool) override {}
    void draw_named_sprite(const std::string&, int32_t, int32_t, bool) override {}
    void fill_rect(int32_t, int32_t, int32_t, int32_t, assets::ColorRGBA) override {}
    void draw_rect(int32_t, int32_t, int32_t, int32_t, assets::ColorRGBA) override {}
    void draw_text(const std::string&, int32_t, int32_t, assets::ColorRGBA) override {}
    void set_hud_team(uint8_t) override {}
};

/// What measures and draws a line in the panel's units, and the walk's tools
struct Tools {
    IRenderer* draw;                  // null: only measuring
    const IRenderer* metrics;         // what measures
    const GameMenuScale& s;
    UnitMeter meter;
    UnitPen* pen;                     // null with nothing to draw on

    int32_t width(const std::string& text, double em) const { return meter.width(text, em); }

    void fill(int32_t ux, int32_t uy, int32_t uw, int32_t uh, ColorRGBA c) const {
        if (draw == nullptr) return;
        const LayoutRect r = s.rect(ux, uy, uw, uh);
        draw->fill_rect(r.x, r.y, r.w, r.h, c);
    }
    void outline(int32_t ux, int32_t uy, int32_t uw, int32_t uh, ColorRGBA c) const {
        if (draw == nullptr) return;
        const LayoutRect r = s.rect(ux, uy, uw, uh);
        draw->draw_rect(r.x, r.y, r.w, r.h, c);
    }
    /// A line in the game's face; align 0 left, 1 middle, 2 right of `ux`; `base` in units
    void text(const std::string& t, int32_t ux, int32_t base, ColorRGBA c, double em, int align = 0) const {
        if (pen != nullptr) pen->draw(t, s.px(ux), s.py(base), c, em, align);
    }
    /// A line in the windows' face (the titles and the words on the steel), with a shadow when asked
    void face(const std::string& t, int32_t ux, int32_t base, ColorRGBA c, double em, int align, bool shadow) const {
        if (draw == nullptr || t.empty()) return;
        if (!draw->dialog_text_ready()) {
            if (shadow) text(t, ux + 1, base + 1, ColorRGBA{10, 14, 12, 230}, em, align);
            text(t, ux, base, c, em, align);
            return;
        }
        const int32_t em_tenths = s.f > 0 ? static_cast<int32_t>(std::lround(em * s.f * 10.0)) : 100;
        const int32_t w = draw->dialog_text_width(t, em_tenths);
        const int32_t left = align == 0 ? s.px(ux) : align == 1 ? s.px(ux) - w / 2 : s.px(ux) - w;
        if (shadow) draw->draw_dialog_text(t, left + 1, s.py(base) + 1, ColorRGBA{10, 14, 12, 230}, em_tenths);
        draw->draw_dialog_text(t, left, s.py(base), c, em_tenths);
    }
    int32_t face_width(const std::string& t, double em) const {
        const int32_t em_tenths = static_cast<int32_t>(std::lround(em * s.f * 10.0));
        if (metrics->dialog_text_ready()) return metrics->dialog_text_width(t, em_tenths);
        return width(t, em);
    }

    /// The clay panel and its frame
    void panel() const {
        if (draw == nullptr) return;
        fill(0, 0, kMenuPanelW, kMenuPanelH, kClay);
        outline(0, 0, kMenuPanelW, kMenuPanelH, kFrame);
        outline(3, 3, kMenuPanelW - 6, kMenuPanelH - 6, kFrame);
    }
    /// A well round the dark ground
    void well(int32_t x, int32_t y, int32_t w, int32_t h) const {
        fill(x, y, w, h, kGround);
        outline(x - 1, y - 1, w + 2, h + 2, kFrame);
    }
    /// A steel button of the small size (26 high): `state` 0 up, 1 hover, 2 sunk (the chosen one: gold word)
    void strip(int32_t x, int32_t y, int32_t w, const std::string& word, int state, double em = 14.0) const {
        if (draw == nullptr) return;
        fill(x, y, w, kButtonH, state == 2 ? ColorRGBA{23, 56, 47, 255} : state == 1 ? ColorRGBA{58, 130, 112, 255} : kSteel);
        outline(x, y, w, kButtonH, ColorRGBA{8, 20, 16, 255});
        face(word, x + w / 2, y + 17 + (state == 2 ? 1 : 0), state == 2 ? kGold : kCream, em, 1, true);
    }
    /// The two switches of a row: Off (left) or On (right)
    void onoff(int32_t x, int32_t y, bool on, int hover, int pressed) const {   // hover / pressed: 0 none, 1 the Off word, 2 the On word
        (void)pressed;
        if (draw == nullptr) return;
        strip(x, y, 48, "Off", !on ? 2 : (hover == 1 ? 1 : 0), 13.0);
        strip(x + 52, y, 48, "On", on ? 2 : (hover == 2 ? 1 : 0), 13.0);
    }
};

/// The words of a hint wrapped to `room` units: the lines (at most three)
std::string row_hint(GameMenuHost& host, const game_menu::Row& row, const Tools& t, int32_t room) {
    if (row.id != game_menu::kScreenshotFolder) return row.hint;
    const auto path = host.screenshot_folder();
    if (path.empty()) return row.hint;
    // Keep the end of long paths visible without splitting a UTF-8 character.
    size_t start = path.size() > 128 ? path.size() - 128 : 0;
    while (start < path.size()) {
        if ((static_cast<unsigned char>(path[start]) & 0xc0) != 0x80) {
            const auto label = (start ? "..." : "") + path.substr(start);
            if (t.width(label, 10.0) <= t.s.f * room) return label;
        }
        ++start;
    }
    return "...";
}

std::vector<std::string> wrap_hint(const Tools& t, const std::string& hint, int32_t room, double em) {
    std::vector<std::string> lines;
    std::string line;
    size_t pos = 0;
    while (pos < hint.size()) {
        size_t end = hint.find(' ', pos);
        if (end == std::string::npos) end = hint.size();
        const std::string word = hint.substr(pos, end - pos);
        const std::string next = line.empty() ? word : line + " " + word;
        if (!line.empty() && t.width(next, em) > t.s.f * room) {
            lines.push_back(line);
            line = word;
        } else {
            line = next;
        }
        pos = end + 1;
    }
    if (!line.empty()) lines.push_back(line);
    if (lines.size() > 3) {
        lines.resize(3);
        lines.back() += "...";
    }
    return lines;
}

/// Clips a label cleanly to `max_units` logical units with "..." ellipsis (UTF-8 safe).
std::string fit_unit_text(const Tools& t, std::string text, int32_t max_units, double em) {
    if (text.empty() || max_units <= 8) return {};
    const double max_px = static_cast<double>(max_units) * t.s.f;
    if (static_cast<double>(t.width(text, em)) <= max_px) return text;
    while (!text.empty() && static_cast<double>(t.width(text + "...", em)) > max_px) {
        while (!text.empty()) {
            const unsigned char ch = static_cast<unsigned char>(text.back());
            text.pop_back();
            if ((ch & 0xC0u) != 0x80u) break;
        }
    }
    while (!text.empty() && text.back() == ' ') text.pop_back();
    return text.empty() ? std::string("...") : (text + "...");
}

/// Crisp symmetrical 8x4 logical-unit chevron (down when `!up`, up when `up`), centered around `(cx, cy)`.
void draw_chevron(const Tools& t, int32_t cx, int32_t cy, bool up, ColorRGBA col) {
    const int32_t x0 = cx - 4;
    const int32_t y0 = cy - 2;
    for (int32_t k = 0; k < 4; ++k) {
        const int32_t dy = up ? (3 - k) : k;
        t.fill(x0 + k, y0 + dy, 2, 1, col);
        t.fill(x0 + 6 - k, y0 + dy, 2, 1, col);
    }
}

/// Crisp geometric checkmark centered around `(cx, cy)` for the active dropdown option.
void draw_checkmark(const Tools& t, int32_t cx, int32_t cy, ColorRGBA col) {
    t.fill(cx - 3, cy, 2, 1, col);
    t.fill(cx - 2, cy + 1, 2, 1, col);
    t.fill(cx - 1, cy + 2, 2, 1, col);
    t.fill(cx, cy + 1, 2, 1, col);
    t.fill(cx + 1, cy, 2, 1, col);
    t.fill(cx + 2, cy - 1, 2, 1, col);
    t.fill(cx + 3, cy - 2, 2, 1, col);
}

LayoutRect clip_layout_rect(const LayoutRect& a, const LayoutRect& b) noexcept {
    const int32_t x0 = std::max(a.x, b.x);
    const int32_t y0 = std::max(a.y, b.y);
    const int32_t x1 = std::min(a.right(), b.right());
    const int32_t y1 = std::min(a.bottom(), b.bottom());
    if (x1 <= x0 || y1 <= y0) return LayoutRect{};
    return LayoutRect{x0, y0, x1 - x0, y1 - y0};
}

struct OpenDropdownInfo {
    bool valid{false};
    int row{-1};
    int active_idx{0};
    int32_t ux{0};
    int32_t uy{0};
    int32_t uw{0};
    int32_t uh{0};
    std::vector<std::string> opts;
};

struct DropdownOverlayState {
    int& scroll;
    int& highlight;
    int& content_h;
    int& view_h;
    bool& snap_visible;
    LayoutRect& list_rect;
    int32_t pointer_x;
    int32_t pointer_y;
    bool pressing;
    GameMenuPanel::Item pressed;
};

void draw_and_collect_dropdown(const Tools& t,
                               const OpenDropdownInfo& info,
                               bool style_3d,
                               bool question,
                               DropdownOverlayState& st,
                               std::vector<GameMenuPanel::Item>* items) {
    const GameMenuScale& s = t.s;
    const int n = static_cast<int>(info.opts.size());
    const int32_t total_h = n * kDropRowH;
    const int32_t ideal_rows = std::min<int32_t>(n, kDropMaxVisible);
    const int32_t ideal_h = ideal_rows * kDropRowH + kDropPadY * 2;
    const int32_t top_limit = style_3d ? (kHeadH3D + 6) : (kInY + 6);
    const int32_t bot_limit = kMenuPanelH - 8;
    const int32_t avail_below = bot_limit - (info.uy + info.uh + 2);
    const int32_t avail_above = (info.uy - 2) - top_limit;
    const int32_t min_list_h = kDropRowH + kDropPadY * 2;

    int32_t list_h = ideal_h;
    int32_t list_y = info.uy + info.uh + 2;
    if (avail_below >= std::min(ideal_h, 3 * kDropRowH + kDropPadY * 2) || avail_below >= avail_above) {
        list_h = std::min(ideal_h, std::max(min_list_h, avail_below));
        list_y = info.uy + info.uh + 2;
    } else {
        list_h = std::min(ideal_h, std::max(min_list_h, avail_above));
        list_y = info.uy - 2 - list_h;
    }
    if (list_y < top_limit) {
        list_y = top_limit;
        list_h = std::min(list_h, std::max(min_list_h, bot_limit - list_y));
    }
    if (list_y + list_h > bot_limit) {
        list_y = std::max(top_limit, bot_limit - list_h);
        list_h = std::min(list_h, std::max(min_list_h, bot_limit - list_y));
    }

    int32_t max_opt_u = 0;
    for (const std::string& opt : info.opts) {
        const int32_t w_u = (s.f > 0.0)
            ? static_cast<int32_t>(std::ceil(static_cast<double>(t.width(opt, 12.0)) / s.f))
            : 0;
        if (w_u > max_opt_u) max_opt_u = w_u;
    }
    const int32_t min_list_w = std::max<int32_t>(info.uw, 224);
    const int32_t fit_list_w = max_opt_u + 48;
    const int32_t max_list_w = std::min<int32_t>(kMenuPanelW - 16, 300);
    const int32_t list_w = std::min<int32_t>(max_list_w, std::max<int32_t>(min_list_w, fit_list_w));
    const int32_t list_x = std::clamp(info.ux + info.uw - list_w, 8, kMenuPanelW - 8 - list_w);

    const int32_t view_h = std::max<int32_t>(kDropRowH, list_h - kDropPadY * 2);
    st.content_h = total_h;
    st.view_h = view_h;
    if (st.highlight < 0 || st.highlight >= n) {
        st.highlight = std::clamp(info.active_idx, 0, std::max(0, n - 1));
    }
    if (st.snap_visible && st.highlight >= 0) {
        const int32_t item_top = st.highlight * kDropRowH;
        const int32_t item_bot = item_top + kDropRowH;
        if (item_top < st.scroll) st.scroll = item_top;
        else if (item_bot > st.scroll + view_h) st.scroll = item_bot - view_h;
        st.snap_visible = false;
    }
    const int max_scroll = std::max(0, total_h - view_h);
    st.scroll = std::clamp(st.scroll, 0, max_scroll);

    st.list_rect = s.rect(list_x, list_y, list_w, list_h);
    const bool has_scroll = total_h > view_h;
    const int32_t item_w = list_w - (has_scroll ? 12 : 6);
    const LayoutRect list_pane = s.rect(list_x + 1, list_y + kDropPadY, list_w - 2, view_h);

    if (t.draw != nullptr) {
        if (style_3d) {
            t.fill(list_x - 3, list_y - 2, list_w + 6, list_h + 6, ColorRGBA{2, 5, 8, 205});
            t.fill(list_x, list_y, list_w, list_h, ColorRGBA{11, 17, 24, 248});
            t.outline(list_x, list_y, list_w, list_h, ColorRGBA{240, 188, 86, 200});
            t.fill(list_x + 1, list_y + 1, list_w - 2, 1, kGlassGlint3D);
        } else {
            t.fill(list_x - 2, list_y - 2, list_w + 4, list_h + 4, ColorRGBA{0, 0, 0, 190});
            t.fill(list_x, list_y, list_w, list_h, kGround);
            t.outline(list_x, list_y, list_w, list_h, kGold);
        }
        t.draw->set_clip_rect(list_pane.x, list_pane.y, list_pane.w, list_pane.h);
    }

    for (int i = 0; i < n; ++i) {
        const int32_t iy = list_y + kDropPadY + i * kDropRowH - st.scroll;
        const LayoutRect raw_ir = s.rect(list_x + 3, iy + 1, item_w, kDropRowH - 2);
        const LayoutRect hit_ir = clip_layout_rect(raw_ir, list_pane);
        if (hit_ir.w <= 0 || hit_ir.h <= 0) continue;
        if (items != nullptr) {
            items->push_back(GameMenuPanel::Item{GameMenuPanel::Part::DropdownItem, hit_ir, info.row, i});
        }
        if (t.draw == nullptr) continue;

        const bool active = (i == info.active_idx);
        const bool hov = !question && hit_ir.contains(st.pointer_x, st.pointer_y);
        const bool focus = !question && (i == st.highlight);
        const bool hi = hov || focus;
        const bool prs = st.pressing && st.pressed.part == GameMenuPanel::Part::DropdownItem &&
                         st.pressed.row == info.row && st.pressed.word == i;

        if (style_3d) {
            if (prs) {
                t.fill(list_x + 3, iy + 1, item_w, kDropRowH - 2, kBtnPress3D);
                t.outline(list_x + 3, iy + 1, item_w, kDropRowH - 2, kGold3D);
            } else if (active) {
                t.fill(list_x + 3, iy + 1, item_w, kDropRowH - 2, hi ? ColorRGBA{28, 88, 58, 244} : kEmeraldActiveBg3D);
                t.outline(list_x + 3, iy + 1, item_w, kDropRowH - 2, ColorRGBA{240, 188, 86, 185});
                t.fill(list_x + 4, iy + 2, 3, kDropRowH - 4, kGold3D);
            } else if (hi) {
                t.fill(list_x + 3, iy + 1, item_w, kDropRowH - 2, ColorRGBA{32, 46, 62, 242});
                t.outline(list_x + 3, iy + 1, item_w, kDropRowH - 2, ColorRGBA{240, 188, 86, 125});
            }
            const int32_t text_x = list_x + (active ? 13 : 11);
            const int32_t text_max_w = item_w - (active ? 28 : 14);
            const std::string lbl = fit_unit_text(t, info.opts[static_cast<size_t>(i)], text_max_w, 12.0);
            const ColorRGBA fg = prs ? kGold3D : (active ? kGold3D : (hi ? ColorRGBA{255, 255, 255, 255} : kTextPrimary3D));
            t.text(lbl, text_x, iy + 17, fg, 12.0, 0);
            if (active) {
                draw_checkmark(t, list_x + 3 + item_w - 11, iy + kDropRowH / 2, kGold3D);
            }
        } else {
            if (prs || active) {
                t.fill(list_x + 3, iy + 1, item_w, kDropRowH - 2, ColorRGBA{23, 56, 47, 255});
                t.outline(list_x + 3, iy + 1, item_w, kDropRowH - 2, kGold);
            } else if (hi) {
                t.fill(list_x + 3, iy + 1, item_w, kDropRowH - 2, ColorRGBA{46, 98, 86, 255});
            }
            const int32_t text_max_w = item_w - (active ? 24 : 12);
            const std::string lbl = fit_unit_text(t, info.opts[static_cast<size_t>(i)], text_max_w, 12.0);
            t.text(lbl, list_x + 10, iy + 17, active ? kGold : kCream, 12.0, 0);
            if (active) {
                draw_checkmark(t, list_x + 3 + item_w - 10, iy + kDropRowH / 2, kGold);
            }
        }
    }

    if (t.draw != nullptr) {
        t.draw->clear_clip_rect();
        if (has_scroll) {
            const int32_t track_x = list_x + list_w - 6;
            const int32_t track_y = list_y + kDropPadY;
            const int32_t track_h = view_h;
            t.fill(track_x, track_y, 3, track_h, style_3d ? ColorRGBA{160, 178, 198, 32} : kRule);
            const int32_t thumb_h = std::max<int32_t>(18, (track_h * view_h) / std::max<int32_t>(1, total_h));
            const int32_t thumb_y = track_y + ((track_h - thumb_h) * st.scroll) / std::max<int32_t>(1, max_scroll);
            t.fill(track_x, thumb_y, 3, thumb_h, style_3d ? ColorRGBA{240, 188, 86, 190} : kGold);
        }
    }
}

}  // namespace

// ---- the scale ------------------------------------------------------------------------------------------------------------------------------------------------

int32_t GameMenuScale::px(int32_t unit) const noexcept { return x + static_cast<int32_t>(std::lround(static_cast<double>(unit) * f)); }
int32_t GameMenuScale::py(int32_t unit) const noexcept { return y + static_cast<int32_t>(std::lround(static_cast<double>(unit) * f)); }
LayoutRect GameMenuScale::rect(int32_t ux, int32_t uy, int32_t uw, int32_t uh) const noexcept {
    const int32_t x0 = px(ux), y0 = py(uy), x1 = px(ux + uw), y1 = py(uy + uh);
    return LayoutRect{x0, y0, x1 - x0, y1 - y0};
}

GameMenuScale game_menu_scale(int32_t picture_w, int32_t picture_h, double output) noexcept {
    GameMenuScale s;
    const double o = output > 0.0 ? output : 1.0;
    const double raw_k = std::min(static_cast<double>(picture_w) * o / kMenuPanelW,
                                  static_cast<double>(picture_h) * o / kMenuPanelH);
    const int32_t k_fit = static_cast<int32_t>(std::floor(raw_k + 1e-6));
    if (k_fit >= 1) {
        // Keep ~10% breathing room around the modal on HiDPI/Retina displays (e.g. macOS Retina
        // where raw_k can land just above an integer like 3.05 and stretch the menu to ~97% of the window).
        const int32_t k_padded = static_cast<int32_t>(std::floor(raw_k * 0.90 + 1e-6));
        const int32_t k = std::max<int32_t>(1, k_padded);
        s.f = static_cast<double>(k) / o;
    } else {
        s.f = std::max(0.2, std::min(static_cast<double>(picture_w) / kMenuPanelW, static_cast<double>(picture_h) / kMenuPanelH));
    }
    s.x = std::max(0, (picture_w - static_cast<int32_t>(std::lround(kMenuPanelW * s.f))) / 2);
    s.y = std::max(0, (picture_h - static_cast<int32_t>(std::lround(kMenuPanelH * s.f))) / 2);
    return s;
}

// ---- opening, closing and the sections ------------------------------------------------------------------------------------------------------------------------

void GameMenuPanel::build_sections() {
    sections_ = game_menu::sections_for(watching_);
}

std::vector<const game_menu::Row*> GameMenuPanel::panel_rows(game_menu::Section section) const {
    auto rows = game_menu::rows_for(section, watching_, false);
    if (section != game_menu::Section::Video) return rows;
    static constexpr game_menu::Row view{kVideoView, "video_view", game_menu::Section::Video,
        game_menu::Kind::Choice, 0, 1, 0, 0, "Graphics Controls", "", "Simple|Advanced"};
    if (!advanced_video_) {
        rows.erase(std::remove_if(rows.begin(), rows.end(), [](const game_menu::Row* row) {
            return row->id == game_menu::kShadows || row->id == game_menu::kTerrainDetail ||
                   row->id == game_menu::kLighting || row->id == game_menu::kParticles ||
                   row->id == game_menu::kAntSheen || row->id == game_menu::kResolutionScale;
        }), rows.end());
    }
    rows.insert(std::find(rows.begin(), rows.end(), game_menu::find_row(game_menu::kGraphicsQuality)), &view);
    return rows;
}

void GameMenuPanel::open(bool watching) {
    advanced_video_ = host_.get(game_menu::kGraphicsQuality) == 3;
    watching_ = watching;
    build_sections();
    open_ = true;
    tab_ = 0;
    scroll_ = 0;
    asking_ = false;
    asking_reset_all_ = false;
    cancel_hotkey_capture();
    hotkey_notice_.clear();
    hotkey_notice_error_ = false;
    close_dropdown();
    pressing_ = false;
    dragging_ = false;
    outside_press_ = false;
}

void GameMenuPanel::close() {
    if (!open_) return;
    open_ = false;
    close_dropdown();
    pressing_ = false;
    dragging_ = false;
    asking_ = false;
    asking_reset_all_ = false;
    cancel_hotkey_capture();
    if (on_close_) on_close_();
}

void GameMenuPanel::set_picture(int32_t w, int32_t h, double output) {
    picture_w_ = std::max(1, w);
    picture_h_ = std::max(1, h);
    output_ = output > 0.0 ? output : 1.0;
    scale_ = game_menu_scale(picture_w_, picture_h_, output_);
}

void GameMenuPanel::select_tab(int index) {
    if (index < 0 || static_cast<size_t>(index) >= sections_.size()) return;
    tab_ = index;
    scroll_ = 0;
    cancel_hotkey_capture();
    close_dropdown();
}

void GameMenuPanel::close_dropdown() noexcept {
    dropdown_row_ = -1;
    dropdown_scroll_ = 0;
    dropdown_highlight_ = -1;
    dropdown_content_h_ = 0;
    dropdown_view_h_ = 0;
    dropdown_snap_visible_ = false;
    dropdown_list_rect_ = LayoutRect{};
}

void GameMenuPanel::clamp_dropdown_scroll() noexcept {
    const int max_scroll = std::max(0, dropdown_content_h_ - dropdown_view_h_);
    dropdown_scroll_ = std::clamp(dropdown_scroll_, 0, max_scroll);
}

void GameMenuPanel::clamp_scroll() {
    const int32_t visible = style_3d_ ? (kWellH3D - 10) : (kWellH - 8);
    scroll_ = std::clamp(scroll_, 0, std::max(0, content_h_ - visible));
}

// ---- the walk ---------------------------------------------------------------------------------------------------------------------------------------------------

void GameMenuPanel::paint(IRenderer* renderer, std::vector<Item>* items) {
    if (style_3d_) {
        paint_3d(renderer, items);
        return;
    }
    scale_ = game_menu_scale(picture_w_, picture_h_, output_);
    const GameMenuScale& s = scale_;
    static const NoMetrics fallback;
    const IRenderer* metrics = renderer != nullptr ? renderer : (metrics_ != nullptr ? metrics_ : &fallback);
    UnitMeter meter(*metrics, s.f);
    std::unique_ptr<UnitPen> pen;
    if (renderer != nullptr) pen = std::make_unique<UnitPen>(*renderer, s.f);
    Tools t{renderer, metrics, s, meter, pen.get()};
    const auto add = [&](Part part, const LayoutRect& r, int row, int word) {
        if (items != nullptr) items->push_back(Item{part, r, row, word});
    };
    const auto over = [&](const LayoutRect& r) { return r.contains(pointer_x_, pointer_y_); };
    const auto is_pressed = [&](Part part, int row, int word) { return pressing_ && pressed_.part == part && pressed_.row == row && pressed_.word == word; };

    if (renderer != nullptr) {
        renderer->fill_rect(0, 0, picture_w_, picture_h_, kVeil);
        t.panel();
        t.face("Settings", kInX, kInY + 30, kTitle, 30.0, 0, true);
        t.text("Esc closes", kInR, kInY + 26, ColorRGBA{31, 23, 51, 255}, 11.0, 2);
    }
    // the sections, one steel button each
    const bool question = asking_ || asking_reset_all_;
    const bool drop_open = dropdown_row_ >= 0 && !question;
    const bool hover_blocked = question || drop_open;
    for (size_t i = 0; i < sections_.size(); ++i) {
        const int32_t uy = kTabTop + static_cast<int32_t>(i) * kTabPitch;
        const LayoutRect r = s.rect(kInX, uy, kTabW, kTabH);
        add(Part::Tab, r, static_cast<int>(i), 0);
        const int state = static_cast<int>(i) == tab_ ? 2 : (over(r) && !hover_blocked ? 1 : 0);
        t.strip(kInX, uy, kTabW, sections_[i].label, state);
    }
    // the section: its rows (or the list of the controls) in a well, scrolled
    t.well(kWellX, kWellY, kWellW, kWellH);
    const LayoutRect pane = s.rect(kWellX, kWellY + 4, kWellW, kWellH - 8);
    if (renderer != nullptr) renderer->set_clip_rect(pane.x, pane.y, pane.w, pane.h);
    int32_t y = kWellY + 6 - scroll_;
    const int32_t left = kWellX + kRowPad, right = kWellX + kWellW - kRowPad;
    const auto visible = [&](const LayoutRect& r) { return r.y < pane.bottom() && r.bottom() > pane.y; };
    const game_menu::Section section = sections_.empty() ? game_menu::Section::Sound : sections_[static_cast<size_t>(tab_)].section;
    int32_t content = 0;
    OpenDropdownInfo open_drop{};
    if (section == game_menu::Section::Controls) {
        const int32_t controls_h = paint_controls_section_2d(renderer, metrics, pane, hover_blocked, items);
        y += controls_h;
        const auto ctrl_rows = game_menu::rows_for(section, watching_, false);
        if (!ctrl_rows.empty()) {
            y += 6;
            const LayoutRect hdr_rect = s.rect(kWellX, y, kWellW, 24);
            if (renderer != nullptr && visible(hdr_rect)) {
                t.text("MAP & CONTROLLER", left, y + 13, kGold, 11.0);
                t.fill(left, y + 17, right - left, 1, kRule);
            }
            y += 22;
        }
    }
    {
        bool first = true;
        for (const game_menu::Row* row : panel_rows(section)) {
            // what the row needs at its right, to know how much room the words of its hint have
            std::vector<int32_t> word_w;
            int32_t control_w = 0;
            std::vector<std::string> words;
            if (row->kind == game_menu::Kind::Switch) {
                control_w = kSwitchW;
            } else if (row->kind == game_menu::Kind::Slider) {
                control_w = kSliderW + 70;
            } else if (row->kind == game_menu::Kind::Choice) {
                std::string all = row->words;
                size_t pos = 0;
                while (pos <= all.size()) {
                    size_t bar = all.find('|', pos);
                    if (bar == std::string::npos) bar = all.size();
                    words.push_back(all.substr(pos, bar - pos));
                    pos = bar + 1;
                }
                if (row->id == game_menu::kGraphicsQuality && !advanced_video_ && host_.get(row->id) != 3)
                    words.resize(3);
                const int32_t min_choice_w = words.size() >= 5u ? 38 : (words.size() >= 4u ? 48 : 56);
                const int32_t pad_choice_w = words.size() >= 5u ? 14 : (words.size() >= 4u ? 18 : 26);
                for (const std::string& w : words) {
                    word_w.push_back(std::max<int32_t>(min_choice_w, static_cast<int32_t>(t.face_width(w, 13.0) / s.f) + pad_choice_w));
                    control_w += word_w.back() + 6;
                }
            } else if (row->kind == game_menu::Kind::Cycle) {
                control_w = kCycleW;
            } else if (row->kind == game_menu::Kind::Button) {
                control_w = 140;
            } else if (row->kind == game_menu::Kind::Info && std::string(row->key) == "version") {
                const int32_t max_ver_w = std::max<int32_t>(90, right - left - static_cast<int32_t>(t.width(row->label, 14.0) / s.f) - 16);
                control_w = std::clamp<int32_t>(static_cast<int32_t>(t.width(host_.version(), 14.0) / s.f), 90, max_ver_w);
            }
            const bool stacked = row->kind == game_menu::Kind::Choice &&
                t.width(row->label, 14.0) / s.f + control_w + 12 > right - left;
            const int32_t room = stacked ? right - left : std::max(80, right - left - control_w - 12);
            const std::vector<std::string> hint = row->hint[0] != '\0' ? wrap_hint(t, row_hint(host_, *row, t, room), room, 10.0) : std::vector<std::string>{};
            const int32_t height = std::max<int32_t>(kRowH, 26 + static_cast<int32_t>(hint.size()) * kHintLine + 4)
                + (stacked ? kButtonH + 4 : 0);
            const int32_t top = y;
            const LayoutRect row_rect = s.rect(kWellX, top, kWellW, height);
            const bool shown = visible(row_rect);
            if (!first && renderer != nullptr && shown) t.fill(kWellX + 10, top, kWellW - 20, 1, kRule);
            first = false;
            if (renderer != nullptr && shown) {
                t.text(row->label, left, top + 16, kCream, 14.0);
                if ((row->show & game_menu::kShowNew) != 0) {
                    const int32_t nx = left + static_cast<int32_t>(t.width(row->label, 14.0) / s.f) + 6;
                    t.fill(nx, top + 6, 28, 11, kGold);
                    t.text("NEW", nx + 14, top + 15, ColorRGBA{31, 23, 51, 255}, 8.0, 1);
                }
                for (size_t i = 0; i < hint.size(); ++i) t.text(hint[i], left, top + 31 + static_cast<int32_t>(i) * kHintLine, kDim, 10.0);
            }
            const int32_t cy = stacked ? top + height - kButtonH - 6 : top + 10;                           // the controls' top
            const int id = row->id;
            switch (row->kind) {
                case game_menu::Kind::Slider: {
                    const int32_t tx = right - 70 - kSliderW;
                    const LayoutRect track = s.rect(tx, cy, kSliderW, 18);
                    const int32_t value = std::clamp(host_.get(id), row->min, row->max);
                    const int32_t shown_value = dragging_ && pressed_.row == id ? drag_value_ : value;
                    if (shown) add(Part::Slider, track, id, 0);
                    if (renderer != nullptr && shown) {
                        t.fill(tx, cy + 6, kSliderW, 6, ColorRGBA{24, 60, 52, 255});
                        t.fill(tx, cy + 6, static_cast<int32_t>(kSliderW * static_cast<double>(shown_value) / std::max(1, row->max)), 6, ColorRGBA{52, 140, 112, 255});
                        t.outline(tx, cy + 6, kSliderW, 6, ColorRGBA{8, 24, 20, 255});
                        const int32_t thumb_x = tx + static_cast<int32_t>((kSliderW - 49) * static_cast<double>(shown_value) / std::max(1, row->max));
                        t.fill(thumb_x, cy, 49, 18, kSteel);
                        t.outline(thumb_x, cy, 49, 18, ColorRGBA{8, 20, 16, 255});
                        t.text(std::to_string(shown_value), right, cy + 14, kGold, 14.0, 2);
                    }
                    break;
                }
                case game_menu::Kind::Switch: {
                    const int32_t sx = right - kSwitchW;
                    const bool on = host_.get(id) == 1;
                    const LayoutRect off_rect = s.rect(sx, cy, 49, 24), on_rect = s.rect(sx + 51, cy, 49, 24);
                    if (shown) {
                        add(Part::Word, off_rect, id, 0);
                        add(Part::Word, on_rect, id, 1);
                    }
                    if (renderer != nullptr && shown) {
                        const int hover = hover_blocked ? 0 : over(off_rect) ? 1 : over(on_rect) ? 2 : 0;
                        const int down = is_pressed(Part::Word, id, 0) ? 1 : is_pressed(Part::Word, id, 1) ? 2 : 0;
                        t.onoff(sx, cy, on, hover, down);
                    }
                    break;
                }
                case game_menu::Kind::Choice: {
                    const int now = id == kVideoView ? static_cast<int>(advanced_video_) : host_.get(id);
                    int32_t x = right;
                    for (size_t i = words.size(); i-- > 0;) {
                        x -= word_w[i];
                        const LayoutRect r = s.rect(x, cy, word_w[i], kButtonH);
                        if (shown) add(Part::Word, r, id, static_cast<int>(i));
                        if (renderer != nullptr && shown) t.strip(x, cy, word_w[i], words[i], static_cast<int>(i) == now ? 2 : (over(r) && !hover_blocked ? 1 : 0), 13.0);
                        x -= 6;
                    }
                    break;
                }
                case game_menu::Kind::Cycle: {
                    const std::vector<std::string> opts = host_.choices(id);
                    const bool on = host_.enabled(id);
                    const bool interactive = on && opts.size() > 1;
                    const int idx = opts.empty() ? 0 : std::clamp(host_.get(id), 0, static_cast<int>(opts.size()) - 1);
                    const std::string cur = opts.empty() ? "Auto" : opts[static_cast<size_t>(idx)];
                    const int32_t cx = right - kCycleW;
                    const LayoutRect trig_r = clip_layout_rect(s.rect(cx, cy, kCycleW, kButtonH), pane);
                    const bool is_open = (dropdown_row_ == id) && interactive && shown && !question;
                    if (shown && interactive && trig_r.w > 0 && trig_r.h > 0) {
                        add(Part::Dropdown, trig_r, id, 0);
                    }
                    if (is_open) {
                        open_drop = OpenDropdownInfo{true, id, idx, cx, cy, kCycleW, kButtonH, opts};
                    }
                    if (renderer != nullptr && shown) {
                        const bool hov = interactive && !question && (!drop_open || is_open) && over(trig_r);
                        const bool prs = interactive && is_pressed(Part::Dropdown, id, 0);
                        const ColorRGBA bg = !interactive ? ColorRGBA{12, 20, 24, 255}
                                           : (prs || is_open ? ColorRGBA{23, 56, 47, 255}
                                           : (hov ? ColorRGBA{58, 130, 112, 255} : kSteel));
                        const ColorRGBA bd = is_open || prs ? kGold : (interactive ? ColorRGBA{8, 20, 16, 255} : kRule);
                        t.fill(cx, cy, kCycleW, kButtonH, bg);
                        t.outline(cx, cy, kCycleW, kButtonH, bd);
                        const std::string lbl = fit_unit_text(t, cur, kCycleW - 34, 12.0);
                        t.text(lbl, cx + 10, cy + 17, interactive ? (is_open ? kGold : kCream) : kDim, 12.0, 0);
                        draw_chevron(t, cx + kCycleW - 14, cy + kButtonH / 2, is_open, interactive ? (is_open ? kGold : kCream) : kDim);
                    }
                    break;
                }
                case game_menu::Kind::Button: {
                    const bool on = host_.enabled(id);
                    std::string word = row->words;
                    const size_t bar = word.find('|');
                    if (id == game_menu::kFullscreen && bar != std::string::npos) word = host_.fullscreen() ? word.substr(bar + 1) : word.substr(0, bar);
                    const int32_t w = std::max<int32_t>(110, static_cast<int32_t>(t.face_width(word, 13.0) / s.f) + 28);
                    const LayoutRect r = s.rect(right - w, cy, w, kButtonH);
                    if (shown && on) add(Part::Button, r, id, 0);
                    if (renderer != nullptr && shown) t.strip(right - w, cy, w, word, !on ? 0 : (is_pressed(Part::Button, id, 0) ? 2 : (over(r) && !hover_blocked ? 1 : 0)), 13.0);
                    break;
                }
                case game_menu::Kind::Info:
                    if (renderer != nullptr && shown && std::string(row->key) == "version") {
                        const int32_t max_ver_w = std::max<int32_t>(90, right - left - static_cast<int32_t>(t.width(row->label, 14.0) / s.f) - 16);
                        const std::string ver = fit_unit_text(t, host_.version(), max_ver_w, 14.0);
                        t.text(ver, right, top + 16, kDim, 14.0, 2);
                    }
                    break;
            }
            y += height;
        }
        content = y - (kWellY + 6 - scroll_) + 6;
    }
    if (renderer != nullptr) renderer->clear_clip_rect();
    content_h_ = content;
    // the foot: always-visible Reset Defaults + the note and the action buttons
    const bool in_tutorial = (host_.get(game_menu::kFactTutorial) == 1);
    const int32_t reset_w = in_tutorial ? 112 : 116;
    const LayoutRect reset_r = s.rect(kInX, kFootY, reset_w, kButtonH);
    add(Part::ResetAll, reset_r, 0, 0);
    if (renderer != nullptr) {
        t.strip(kInX, kFootY, reset_w, "Reset Defaults", is_pressed(Part::ResetAll, 0, 0) ? 2 : (over(reset_r) && !hover_blocked ? 1 : 0), 12.0);
    }
    const LayoutRect resume = s.rect(kInR - 118 - 8 - 128, kFootY, 118, kButtonH), leave = s.rect(kInR - 128, kFootY, 128, kButtonH);
    if (in_tutorial) {
        const LayoutRect restart = s.rect(kInR - 118 - 8 - 128 - 8 - 118, kFootY, 118, kButtonH);
        const LayoutRect restart_all = s.rect(kInR - 118 - 8 - 128 - 8 - 118 - 8 - 126, kFootY, 126, kButtonH);
        add(Part::RestartTutorial, restart_all, 0, 0);
        add(Part::RestartLesson, restart, 0, 0);
        if (renderer != nullptr) {
            t.strip(kInR - 118 - 8 - 128 - 8 - 118 - 8 - 126, kFootY, 126, "Restart Tutorial", is_pressed(Part::RestartTutorial, 0, 0) ? 2 : (over(restart_all) && !hover_blocked ? 1 : 0), 12.0);
            t.strip(kInR - 118 - 8 - 128 - 8 - 118, kFootY, 118, "Restart Lesson", is_pressed(Part::RestartLesson, 0, 0) ? 2 : (over(restart) && !hover_blocked ? 1 : 0), 12.0);
        }
    }
    add(Part::Resume, resume, 0, 0);
    add(Part::Leave, leave, 0, 0);
    if (renderer != nullptr) {
        if (!in_tutorial) {
            t.text(watching_ ? "Replay keeps playing." : "Game keeps running.", kInX + reset_w + 10, kInB - 8, ColorRGBA{31, 23, 51, 255}, 11.5);
        }
        t.strip(kInR - 118 - 8 - 128, kFootY, 118, "Resume", is_pressed(Part::Resume, 0, 0) ? 2 : (over(resume) && !hover_blocked ? 1 : 0), 15.0);
        t.strip(kInR - 128, kFootY, 128, in_tutorial ? "Exit Tutorial" : "Leave game", is_pressed(Part::Leave, 0, 0) ? 2 : (over(leave) && !hover_blocked ? 1 : 0), 15.0);
    }
    if (dropdown_row_ >= 0 && !question) {
        if (!open_drop.valid) {
            close_dropdown();
        } else {
            DropdownOverlayState ds{dropdown_scroll_, dropdown_highlight_, dropdown_content_h_, dropdown_view_h_,
                                    dropdown_snap_visible_, dropdown_list_rect_, pointer_x_, pointer_y_, pressing_, pressed_};
            draw_and_collect_dropdown(t, open_drop, false, question, ds, items);
        }
    }
    // the question of Leave game, or Master Reset All Settings, in a card of its own
    if (asking_reset_all_) {
        paint_reset_all_modal_2d(renderer, metrics, items);
    } else if (asking_) {
        const int32_t cw = 420, ch = 176, cx = (kMenuPanelW - cw) / 2, cyy = (kMenuPanelH - ch) / 2;
        const game_menu::LeaveWords words = game_menu::leave_words(static_cast<game_menu::LeaveKind>(ask_kind_));
        if (renderer != nullptr) {
            t.fill(0, 0, kMenuPanelW, kMenuPanelH, ColorRGBA{0, 0, 0, 140});
            t.fill(cx, cyy, cw, ch, ColorRGBA{5, 9, 12, 255});
            t.outline(cx, cyy, cw, ch, ColorRGBA{179, 38, 46, 255});
            t.outline(cx + 2, cyy + 2, cw - 4, ch - 4, ColorRGBA{179, 38, 46, 255});
            t.face(words.title, cx + 20, cyy + 36, ColorRGBA{255, 141, 127, 255}, 24.0, 0, false);
            const std::vector<std::string> body = wrap_hint(t, words.body, cw - 40, 14.0);
            for (size_t i = 0; i < body.size(); ++i) t.text(body[i], cx + 20, cyy + 62 + static_cast<int32_t>(i) * 18, kCream, 14.0);
            t.text("The game keeps running while you decide.", cx + 20, cyy + ch - 52, kDim, 11.0);
        }
        const LayoutRect stay = s.rect(cx + 20, cyy + ch - 40, 170, kButtonH), go = s.rect(cx + cw - 20 - 140, cyy + ch - 40, 140, kButtonH);
        if (items != nullptr) items->clear();
        add(Part::Stay, stay, 0, 0);
        add(Part::Go, go, 0, 0);
        if (renderer != nullptr) {
            t.strip(cx + 20, cyy + ch - 40, 170, "Stay in the game", is_pressed(Part::Stay, 0, 0) ? 2 : over(stay) ? 1 : 0, 14.0);
            t.strip(cx + cw - 20 - 140, cyy + ch - 40, 140, words.go, is_pressed(Part::Go, 0, 0) ? 2 : over(go) ? 1 : 0, 14.0);
        }
    }
}

void GameMenuPanel::paint_3d(IRenderer* renderer, std::vector<Item>* items) {
    scale_ = game_menu_scale(picture_w_, picture_h_, output_);
    const GameMenuScale& s = scale_;
    static const NoMetrics fallback;
    const IRenderer* metrics = renderer != nullptr ? renderer : (metrics_ != nullptr ? metrics_ : &fallback);
    UnitMeter meter(*metrics, s.f);
    std::unique_ptr<UnitPen> pen;
    if (renderer != nullptr) pen = std::make_unique<UnitPen>(*renderer, s.f);
    Tools t{renderer, metrics, s, meter, pen.get()};

    const auto add = [&](Part part, const LayoutRect& r, int row, int word) {
        if (items != nullptr) items->push_back(Item{part, r, row, word});
    };
    const auto over = [&](const LayoutRect& r) { return r.contains(pointer_x_, pointer_y_); };
    const auto is_pressed = [&](Part part, int row, int word) {
        return pressing_ && pressed_.part == part && pressed_.row == row && pressed_.word == word;
    };
    const auto draw_glass_btn = [&](int32_t ux, int32_t uy, int32_t uw, int32_t uh, const std::string& label,
                                    bool active, bool hovered, bool pressed, bool primary, bool destructive, double em) {
        if (renderer == nullptr) return;
        ColorRGBA bg = kBtnIdle3D;
        ColorRGBA bd = kGlassBorder3D;
        ColorRGBA fg = kTextPrimary3D;
        if (primary) {
            if (!pressed) t.fill(ux - 2, uy - 2, uw + 4, uh + 4, ColorRGBA{42, 214, 118, hovered ? uint8_t{64} : uint8_t{36}});
            bg = pressed ? kEmeraldPress3D : (hovered ? kEmeraldHover3D : kEmeraldIdle3D);
            bd = pressed ? kEmeraldRim3D : (hovered ? ColorRGBA{164, 255, 202, 245} : ColorRGBA{84, 226, 148, 224});
            fg = ColorRGBA{255, 255, 255, 255};
        } else if (destructive) {
            bg = pressed ? ColorRGBA{38, 12, 16, 244} : (hovered ? kCrimsonHover3D : kCrimsonBg3D);
            bd = pressed ? kCrimsonRim3D : (hovered ? ColorRGBA{255, 134, 138, 240} : ColorRGBA{226, 86, 92, 165});
            fg = hovered ? ColorRGBA{255, 232, 232, 255} : ColorRGBA{248, 198, 198, 255};
        } else if (pressed) {
            bg = kBtnPress3D;
            bd = kGold3D;
            fg = kGold3D;
        } else if (active) {
            bg = kEmeraldActiveBg3D;
            bd = kEmeraldRim3D;
            fg = ColorRGBA{255, 255, 255, 255};
        } else if (hovered) {
            bg = kBtnHover3D;
            bd = ColorRGBA{240, 188, 86, 190};
            fg = ColorRGBA{255, 255, 255, 255};
        }
        t.fill(ux, uy, uw, uh, bg);
        if (primary && !pressed && uh > 8) {
            t.fill(ux + 1, uy + 1, uw - 2, uh / 2 - 1, ColorRGBA{164, 255, 202, hovered ? uint8_t{42} : uint8_t{26}});
        }
        t.outline(ux, uy, uw, uh, bd);
        if (!pressed && uw > 4) {
            t.fill(ux + 1, uy + 1, uw - 2, 1, ColorRGBA{255, 255, 255, primary ? uint8_t{104} : (hovered ? uint8_t{36} : uint8_t{18})});
        }
        const int32_t base = uy + (uh + static_cast<int32_t>(std::lround(em * 0.72))) / 2 + (pressed ? 1 : 0);
        if (primary) t.text(label, ux + uw / 2 + 1, base + 1, ColorRGBA{6, 36, 18, 200}, em, 1);
        t.text(label, ux + uw / 2, base, fg, em, 1);
    };

    const bool question = asking_ || asking_reset_all_;
    const bool drop_open = dropdown_row_ >= 0 && !question;
    const bool hover_blocked = question || drop_open;

    // 1. Backdrop veil & frosted dark-glass modal card
    if (renderer != nullptr) {
        renderer->fill_rect(0, 0, picture_w_, picture_h_, kVeil3D);
        t.fill(-2, -2, kMenuPanelW + 4, kMenuPanelH + 4, kGlassShadow3D);
        t.fill(4, kMenuPanelH, kMenuPanelW - 8, 4, ColorRGBA{3, 5, 8, 130});
        t.fill(0, 0, kMenuPanelW, kMenuPanelH, kGlassCard3D);
        t.outline(0, 0, kMenuPanelW, kMenuPanelH, kGoldRim3D);
        t.fill(1, 1, kMenuPanelW - 2, 1, kGlassGlint3D);

        // Header bar
        t.fill(1, 1, kMenuPanelW - 2, kHeadH3D, kGlassHead3D);
        t.fill(18, kHeadH3D + 1, kMenuPanelW - 36, 1, ColorRGBA{240, 188, 86, 92});
        t.text("SETTINGS", 25, 34, ColorRGBA{4, 8, 12, 200}, 20.0, 0);
        t.text("SETTINGS", 24, 33, kGold3D, 20.0, 0);

        // Context pill next to title
        const bool in_tut = !from_start_menu_ && (host_.get(game_menu::kFactTutorial) == 1);
        const char* ctx_label = from_start_menu_ ? "MAIN MENU" : (in_tut ? "TUTORIAL" : (watching_ ? "WATCHING" : "IN MATCH"));
        const ColorRGBA ctx_bg = (from_start_menu_ || in_tut) ? ColorRGBA{20, 52, 38, 215}
                               : (watching_ ? ColorRGBA{28, 38, 52, 215} : ColorRGBA{52, 40, 18, 215});
        const ColorRGBA ctx_bd = (from_start_menu_ || in_tut) ? ColorRGBA{112, 244, 168, 150}
                               : (watching_ ? ColorRGBA{160, 178, 198, 140} : ColorRGBA{240, 188, 86, 155});
        const ColorRGBA ctx_fg = (from_start_menu_ || in_tut) ? ColorRGBA{172, 250, 204, 255}
                               : (watching_ ? kTextSecondary3D : kGold3D);
        const int32_t ctx_w = static_cast<int32_t>(t.width(ctx_label, 9.5) / s.f) + 16;
        t.fill(142, 16, ctx_w, 19, ctx_bg);
        t.outline(142, 16, ctx_w, 19, ctx_bd);
        t.text(ctx_label, 142 + ctx_w / 2, 29, ctx_fg, 9.5, 1);

        // Compiled build/revision badge directly in the 3D pause menu header whenever a compiled build ID is active.
        const std::string ver_hdr = host_.version();
        if (ver_hdr.find('|') != std::string::npos) {
            const int32_t bx = 142 + ctx_w + 10;
            const int32_t esc_left = kMenuPanelW - 56 - static_cast<int32_t>(t.width("Esc to close", 11.0) / s.f) - 12;
            const int32_t max_bw = esc_left - bx;
            if (max_bw >= 80) {
                const std::string fit = fit_unit_text(t, ver_hdr, max_bw - 14, 10.0);
                const int32_t bw = std::min(max_bw, static_cast<int32_t>(t.width(fit, 10.0) / s.f) + 14);
                t.fill(bx, 16, bw, 19, ColorRGBA{16, 24, 34, 215});
                t.outline(bx, 16, bw, 19, ColorRGBA{160, 178, 198, 95});
                t.text(fit, bx + 7, 29, kTextSecondary3D, 10.0, 0);
            }
        }

        t.text("Esc to close", kMenuPanelW - 56, 30, kTextMuted3D, 11.0, 2);
    }

    // Header close (X) pill
    const LayoutRect close_r = s.rect(kMenuPanelW - 44, 13, 26, 26);
    add(Part::Close, close_r, 0, 0);
    if (renderer != nullptr) {
        const bool hov = over(close_r) && !hover_blocked;
        const bool prs = is_pressed(Part::Close, 0, 0);
        draw_glass_btn(kMenuPanelW - 44, 13, 26, 26, "X", false, hov, prs, false, hov || prs, 12.0);
    }

    // 2. Left navigation sidebar
    for (size_t i = 0; i < sections_.size(); ++i) {
        const int32_t uy = kSideY3D + static_cast<int32_t>(i) * kTabPitch3D;
        const LayoutRect r = s.rect(kSideX3D, uy, kSideW3D, kTabH3D);
        add(Part::Tab, r, static_cast<int>(i), 0);
        if (renderer != nullptr) {
            const bool active = static_cast<int>(i) == tab_;
            const bool hov = over(r) && !hover_blocked;
            const ColorRGBA bg = active ? ColorRGBA{24, 34, 46, 238}
                               : (hov ? kBtnHover3D : ColorRGBA{16, 22, 30, 196});
            const ColorRGBA bd = active ? ColorRGBA{240, 188, 86, 175}
                               : (hov ? ColorRGBA{160, 178, 198, 125} : ColorRGBA{160, 178, 198, 52});
            t.fill(kSideX3D, uy, kSideW3D, kTabH3D, bg);
            t.outline(kSideX3D, uy, kSideW3D, kTabH3D, bd);
            if (active) {
                t.fill(kSideX3D + 1, uy + 1, 3, kTabH3D - 2, kGold3D);
            }
            if (hov || active) {
                t.fill(kSideX3D + 4, uy + 1, kSideW3D - 5, 1, ColorRGBA{255, 255, 255, active ? uint8_t{28} : uint8_t{18}});
            }
            t.text(sections_[i].label, kSideX3D + 15, uy + 22, active ? kGold3D : (hov ? ColorRGBA{255, 255, 255, 255} : kTextSecondary3D), 13.5, 0);
        }
    }

    // 3. Right content well
    if (renderer != nullptr) {
        t.fill(kWellX3D, kWellY3D, kWellW3D, kWellH3D, kGlassDeep3D);
        t.outline(kWellX3D, kWellY3D, kWellW3D, kWellH3D, kGlassBorder3D);
        t.fill(kWellX3D + 1, kWellY3D + 1, kWellW3D - 2, 1, ColorRGBA{255, 255, 255, 18});
    }
    const LayoutRect pane = s.rect(kWellX3D + 2, kWellY3D + 5, kWellW3D - 4, kWellH3D - 10);
    if (renderer != nullptr) renderer->set_clip_rect(pane.x, pane.y, pane.w, pane.h);

    int32_t y = kWellY3D + 8 - scroll_;
    const int32_t left = kWellX3D + 16;
    const int32_t right = kWellX3D + kWellW3D - 18;
    const auto visible = [&](const LayoutRect& r) { return r.y < pane.bottom() && r.bottom() > pane.y; };
    const game_menu::Section section = sections_.empty() ? game_menu::Section::Sound : sections_[static_cast<size_t>(tab_)].section;
    int32_t content = 0;
    OpenDropdownInfo open_drop{};

    if (section == game_menu::Section::Controls) {
        const int32_t controls_h = paint_controls_section_3d(renderer, metrics, pane, hover_blocked, items);
        y += controls_h;
        const auto ctrl_rows = game_menu::rows_for(section, watching_, false);
        if (!ctrl_rows.empty()) {
            y += 8;
            const LayoutRect hdr_rect = s.rect(kWellX3D, y, kWellW3D, 24);
            if (renderer != nullptr && visible(hdr_rect)) {
                t.text("MAP & CONTROLLER", left, y + 13, kGold3D, 11.0);
                t.fill(left, y + 17, right - left, 1, kDivider3D);
            }
            y += 23;
        }
    }
    {
        bool first = true;
        for (const game_menu::Row* row : panel_rows(section)) {
            std::vector<int32_t> word_w;
            int32_t control_w = 0;
            std::vector<std::string> words;
            if (row->kind == game_menu::Kind::Switch) {
                control_w = kSwitchW3D;
            } else if (row->kind == game_menu::Kind::Slider) {
                control_w = kSliderW3D + 44;
            } else if (row->kind == game_menu::Kind::Choice) {
                const std::string all = row->words;
                size_t pos = 0;
                while (pos <= all.size()) {
                    size_t bar = all.find('|', pos);
                    if (bar == std::string::npos) bar = all.size();
                    words.push_back(all.substr(pos, bar - pos));
                    pos = bar + 1;
                }
                if (row->id == game_menu::kGraphicsQuality && !advanced_video_ && host_.get(row->id) != 3)
                    words.resize(3);
                const int32_t min_choice_w = words.size() >= 5u ? 38 : (words.size() >= 4u ? 48 : 56);
                const int32_t pad_choice_w = words.size() >= 5u ? 14 : (words.size() >= 4u ? 18 : 22);
                for (const std::string& w : words) {
                    word_w.push_back(std::max<int32_t>(min_choice_w, static_cast<int32_t>(t.width(w, 12.0) / s.f) + pad_choice_w));
                    control_w += word_w.back() + 4;
                }
            } else if (row->kind == game_menu::Kind::Cycle) {
                control_w = kCycleW3D;
            } else if (row->kind == game_menu::Kind::Button) {
                control_w = 148;
            } else if (row->kind == game_menu::Kind::Info && std::string(row->key) == "version") {
                const int32_t max_ver_w = std::max<int32_t>(96, right - left - static_cast<int32_t>(t.width(row->label, 13.5) / s.f) - 16);
                control_w = std::clamp<int32_t>(static_cast<int32_t>(t.width(host_.version(), 13.0) / s.f), 96, max_ver_w);
            }

            const bool stacked = row->kind == game_menu::Kind::Choice &&
                t.width(row->label, 13.5) / s.f + control_w + 14 > right - left;
            const int32_t room = stacked ? right - left : std::max(80, right - left - control_w - 14);
            const std::vector<std::string> hint = row->hint[0] != '\0'
                ? wrap_hint(t, row_hint(host_, *row, t, room), room, 10.0)
                : std::vector<std::string>{};
            const int32_t height = std::max<int32_t>(48, 28 + static_cast<int32_t>(hint.size()) * kHintLine + 6)
                + (stacked ? kBtnH3D + 4 : 0);
            const int32_t top = y;
            const LayoutRect row_rect = s.rect(kWellX3D, top, kWellW3D, height);
            const bool shown = visible(row_rect);

            if (!first && renderer != nullptr && shown) {
                t.fill(kWellX3D + 14, top, kWellW3D - 28, 1, kDivider3D);
            }
            first = false;

            if (renderer != nullptr && shown) {
                t.text(row->label, left, top + 18, kTextPrimary3D, 13.5);
                if ((row->show & game_menu::kShowNew) != 0) {
                    const int32_t nx = left + static_cast<int32_t>(t.width(row->label, 13.5) / s.f) + 8;
                    t.fill(nx, top + 7, 30, 13, ColorRGBA{52, 40, 16, 232});
                    t.outline(nx, top + 7, 30, 13, ColorRGBA{240, 188, 86, 185});
                    t.text("NEW", nx + 15, top + 17, kGold3D, 8.0, 1);
                }
                for (size_t i = 0; i < hint.size(); ++i) {
                    t.text(hint[i], left, top + 33 + static_cast<int32_t>(i) * kHintLine, kTextMuted3D, 10.0);
                }
            }

            const int32_t cy = stacked ? top + height - kBtnH3D - 6 : top + (height - kBtnH3D) / 2;
            const int id = row->id;
            switch (row->kind) {
                case game_menu::Kind::Slider: {
                    const int32_t tx = right - 38 - kSliderW3D;
                    const int32_t ty = top + (height - 20) / 2;
                    const LayoutRect track = s.rect(tx, ty, kSliderW3D, 20);
                    const int32_t value = std::clamp(host_.get(id), row->min, row->max);
                    const int32_t shown_value = dragging_ && pressed_.row == id ? drag_value_ : value;
                    if (shown) add(Part::Slider, track, id, 0);
                    if (renderer != nullptr && shown) {
                        const double frac = static_cast<double>(shown_value - row->min) / std::max(1, row->max - row->min);
                        const int32_t thumb_x = tx + static_cast<int32_t>(std::lround((kSliderW3D - kThumbW3D) * frac));
                        const int32_t fill_w = std::clamp(thumb_x - tx + kThumbW3D / 2, 0, kSliderW3D);
                        const bool held = dragging_ && pressed_.row == id;
                        const bool hov = !hover_blocked && (held || over(track));

                        t.fill(tx, ty + 7, kSliderW3D, 6, ColorRGBA{20, 30, 40, 240});
                        if (fill_w > 0) {
                            t.fill(tx, ty + 7, fill_w, 6, ColorRGBA{28, 178, 98, 255});
                            t.fill(tx + 1, ty + 7, std::max(0, fill_w - 2), 1, ColorRGBA{112, 244, 168, 190});
                        }
                        t.outline(tx, ty + 7, kSliderW3D, 6, ColorRGBA{160, 178, 198, 70});

                        if (held || hov) {
                            t.fill(thumb_x - 2, ty, kThumbW3D + 4, 20, ColorRGBA{240, 188, 86, held ? uint8_t{90} : uint8_t{52}});
                        }
                        t.fill(thumb_x, ty + 2, kThumbW3D, 16, held ? kGold3D : ColorRGBA{238, 244, 250, 255});
                        t.outline(thumb_x, ty + 2, kThumbW3D, 16, held ? ColorRGBA{255, 242, 196, 255} : kEmeraldRim3D);
                        t.text(std::to_string(shown_value), right, ty + 14, kGold3D, 13.5, 2);
                    }
                    break;
                }
                case game_menu::Kind::Switch: {
                    const int32_t sx = right - kSwitchW3D;
                    const bool on = host_.get(id) == 1;
                    const LayoutRect off_rect = s.rect(sx + 2, cy + 2, 49, kBtnH3D - 4);
                    const LayoutRect on_rect = s.rect(sx + 53, cy + 2, 49, kBtnH3D - 4);
                    if (shown) {
                        add(Part::Word, off_rect, id, 0);
                        add(Part::Word, on_rect, id, 1);
                    }
                    if (renderer != nullptr && shown) {
                        t.fill(sx, cy, kSwitchW3D, kBtnH3D, ColorRGBA{12, 18, 24, 236});
                        t.outline(sx, cy, kSwitchW3D, kBtnH3D, kGlassBorder3D);
                        const bool off_hov = !hover_blocked && over(off_rect);
                        const bool on_hov = !hover_blocked && over(on_rect);
                        const bool off_prs = is_pressed(Part::Word, id, 0);
                        const bool on_prs = is_pressed(Part::Word, id, 1);

                        if (!on) {
                            t.fill(sx + 2, cy + 2, 49, kBtnH3D - 4, off_prs ? kBtnPress3D : ColorRGBA{38, 48, 60, 236});
                            t.outline(sx + 2, cy + 2, 49, kBtnH3D - 4, ColorRGBA{184, 196, 210, 175});
                        } else if (off_hov) {
                            t.fill(sx + 2, cy + 2, 49, kBtnH3D - 4, kBtnHover3D);
                        }
                        if (on) {
                            t.fill(sx + 53, cy + 2, 49, kBtnH3D - 4, on_prs ? kEmeraldPress3D : kEmeraldIdle3D);
                            t.outline(sx + 53, cy + 2, 49, kBtnH3D - 4, kEmeraldRim3D);
                        } else if (on_hov) {
                            t.fill(sx + 53, cy + 2, 49, kBtnH3D - 4, kBtnHover3D);
                        }
                        t.text("Off", sx + 26, cy + 17, !on ? kTextPrimary3D : (off_hov ? kTextPrimary3D : kTextMuted3D), 12.0, 1);
                        t.text("On", sx + 77, cy + 17, on ? ColorRGBA{255, 255, 255, 255} : (on_hov ? kTextPrimary3D : kTextMuted3D), 12.0, 1);
                    }
                    break;
                }
                case game_menu::Kind::Choice: {
                    const int now = id == kVideoView ? static_cast<int>(advanced_video_) : host_.get(id);
                    int32_t x = right;
                    for (size_t i = words.size(); i-- > 0;) {
                        x -= word_w[i];
                        const LayoutRect r = s.rect(x, cy, word_w[i], kBtnH3D);
                        if (shown) add(Part::Word, r, id, static_cast<int>(i));
                        if (renderer != nullptr && shown) {
                            const bool active = static_cast<int>(i) == now;
                            const bool hov = over(r) && !hover_blocked;
                            const bool prs = is_pressed(Part::Word, id, static_cast<int>(i));
                            draw_glass_btn(x, cy, word_w[i], kBtnH3D, words[i], active, hov, prs, false, false, 12.0);
                        }
                        x -= 4;
                    }
                    break;
                }
                case game_menu::Kind::Cycle: {
                    const std::vector<std::string> opts = host_.choices(id);
                    const bool on = host_.enabled(id);
                    const bool interactive = on && opts.size() > 1;
                    const int idx = opts.empty() ? 0 : std::clamp(host_.get(id), 0, static_cast<int>(opts.size()) - 1);
                    const std::string cur = opts.empty() ? "Auto" : opts[static_cast<size_t>(idx)];
                    const int32_t cx = right - kCycleW3D;
                    const LayoutRect trig_r = clip_layout_rect(s.rect(cx, cy, kCycleW3D, kBtnH3D), pane);
                    const bool is_open = (dropdown_row_ == id) && interactive && shown && !question;
                    if (shown && interactive && trig_r.w > 0 && trig_r.h > 0) {
                        add(Part::Dropdown, trig_r, id, 0);
                    }
                    if (is_open) {
                        open_drop = OpenDropdownInfo{true, id, idx, cx, cy, kCycleW3D, kBtnH3D, opts};
                    }
                    if (renderer != nullptr && shown) {
                        const bool hov = interactive && !question && (!drop_open || is_open) && over(trig_r);
                        const bool prs = interactive && is_pressed(Part::Dropdown, id, 0);
                        const ColorRGBA bg = !interactive ? ColorRGBA{12, 18, 24, 148}
                                           : (prs ? kBtnPress3D
                                           : (is_open ? ColorRGBA{20, 30, 42, 246}
                                           : (hov ? kBtnHover3D : ColorRGBA{14, 21, 30, 236})));
                        const ColorRGBA bd = !interactive ? ColorRGBA{120, 134, 150, 44}
                                           : (is_open || prs ? kGold3D
                                           : (hov ? ColorRGBA{240, 188, 86, 190} : kGlassBorder3D));
                        const ColorRGBA fg = !interactive ? kTextMuted3D
                                           : (is_open || prs ? kGold3D
                                           : (hov ? ColorRGBA{255, 255, 255, 255} : kTextPrimary3D));
                        const ColorRGBA chev_col = !interactive ? ColorRGBA{132, 146, 162, 110}
                                                 : (is_open || hov || prs ? kGold3D : kTextSecondary3D);
                        t.fill(cx, cy, kCycleW3D, kBtnH3D, bg);
                        t.outline(cx, cy, kCycleW3D, kBtnH3D, bd);
                        if (interactive && !prs) {
                            t.fill(cx + 1, cy + 1, kCycleW3D - 2, 1, ColorRGBA{255, 255, 255, hov || is_open ? uint8_t{36} : uint8_t{18}});
                        }
                        t.fill(cx + kCycleW3D - 26, cy + 5, 1, kBtnH3D - 10,
                               interactive ? (is_open ? ColorRGBA{240, 188, 86, 120} : kDivider3D) : ColorRGBA{120, 134, 150, 36});
                        const std::string lbl = fit_unit_text(t, cur, kCycleW3D - 38, 12.0);
                        t.text(lbl, cx + 10, cy + 17 + (prs ? 1 : 0), fg, 12.0, 0);
                        draw_chevron(t, cx + kCycleW3D - 13, cy + kBtnH3D / 2 + (prs ? 1 : 0), is_open, chev_col);
                    }
                    break;
                }
                case game_menu::Kind::Button: {
                    const bool on = host_.enabled(id);
                    std::string word = row->words;
                    const size_t bar = word.find('|');
                    if (id == game_menu::kFullscreen && bar != std::string::npos) {
                        word = host_.fullscreen() ? word.substr(bar + 1) : word.substr(0, bar);
                    }
                    const int32_t w = std::max<int32_t>(118, static_cast<int32_t>(t.width(word, 12.0) / s.f) + 28);
                    const LayoutRect r = s.rect(right - w, cy, w, kBtnH3D);
                    if (shown && on) add(Part::Button, r, id, 0);
                    if (renderer != nullptr && shown) {
                        if (!on) {
                            t.fill(right - w, cy, w, kBtnH3D, ColorRGBA{12, 18, 24, 148});
                            t.outline(right - w, cy, w, kBtnH3D, ColorRGBA{120, 134, 150, 44});
                            t.text(word, right - w / 2, cy + 17, kTextMuted3D, 12.0, 1);
                        } else {
                            const bool hov = over(r) && !hover_blocked;
                            const bool prs = is_pressed(Part::Button, id, 0);
                            draw_glass_btn(right - w, cy, w, kBtnH3D, word, false, hov, prs, false, false, 12.0);
                        }
                    }
                    break;
                }
                case game_menu::Kind::Info:
                    if (renderer != nullptr && shown && std::string(row->key) == "version") {
                        const int32_t max_ver_w = std::max<int32_t>(96, right - left - static_cast<int32_t>(t.width(row->label, 13.5) / s.f) - 16);
                        const std::string ver = fit_unit_text(t, host_.version(), max_ver_w, 13.0);
                        t.text(ver, right, top + 18, kGold3D, 13.0, 2);
                    }
                    break;
            }
            y += height;
        }
        content = y - (kWellY3D + 8 - scroll_) + 8;
    }

    if (renderer != nullptr) renderer->clear_clip_rect();
    content_h_ = content;

    // Subtle scrollbar thumb inside the right well when content overflows
    const int32_t visible_h = kWellH3D - 10;
    if (renderer != nullptr && content_h_ > visible_h) {
        const int32_t track_x = kWellX3D + kWellW3D - 7;
        const int32_t track_y = kWellY3D + 6;
        const int32_t track_h = kWellH3D - 12;
        t.fill(track_x, track_y, 3, track_h, ColorRGBA{160, 178, 198, 28});
        const int32_t thumb_h = std::max(24, (track_h * visible_h) / content_h_);
        const int32_t max_scroll = std::max(1, content_h_ - visible_h);
        const int32_t thumb_y = track_y + ((track_h - thumb_h) * std::clamp(scroll_, 0, max_scroll)) / max_scroll;
        t.fill(track_x, thumb_y, 3, thumb_h, ColorRGBA{240, 188, 86, 165});
    }

    // 4. Footer bar (always-visible Reset Defaults across all tabs + context-aware Done / Resume / Leave game)
    if (renderer != nullptr) {
        t.fill(18, kFootTop3D, kMenuPanelW - 36, 1, ColorRGBA{160, 178, 198, 48});
    }
    if (from_start_menu_) {
        const int32_t done_x = kMenuPanelW - 18 - 128;
        const int32_t reset_w = 136;
        const int32_t reset_x = done_x - 10 - reset_w;
        const LayoutRect reset_r = s.rect(reset_x, kFootBtnY3D, reset_w, kFootBtnH3D);
        const LayoutRect done_r = s.rect(done_x, kFootBtnY3D, 128, kFootBtnH3D);
        add(Part::ResetAll, reset_r, 0, 0);
        add(Part::Resume, done_r, 0, 0);
        if (renderer != nullptr) {
            t.text("Changes are saved automatically.", 22, kFootBtnY3D + 19, kTextMuted3D, 11.5);
            const bool rhov = over(reset_r) && !hover_blocked;
            const bool rprs = is_pressed(Part::ResetAll, 0, 0);
            draw_glass_btn(reset_x, kFootBtnY3D, reset_w, kFootBtnH3D, "Reset Defaults",
                           false, rhov, rprs, false, rhov || rprs, 12.0);
            draw_glass_btn(done_x, kFootBtnY3D, 128, kFootBtnH3D, "Done",
                           false, over(done_r) && !hover_blocked, is_pressed(Part::Resume, 0, 0), true, false, 13.5);
        }
    } else {
        const bool in_tut = (host_.get(game_menu::kFactTutorial) == 1);
        const int32_t reset_w = in_tut ? 122 : 128;
        const LayoutRect reset_r = s.rect(18, kFootBtnY3D, reset_w, kFootBtnH3D);
        add(Part::ResetAll, reset_r, 0, 0);
        const int32_t leave_x = kMenuPanelW - 18 - 128;
        const int32_t resume_w = in_tut ? 110 : 118;
        const int32_t resume_x = leave_x - 10 - resume_w;
        const LayoutRect resume_r = s.rect(resume_x, kFootBtnY3D, resume_w, kFootBtnH3D);
        const LayoutRect leave_r = s.rect(leave_x, kFootBtnY3D, 128, kFootBtnH3D);
        if (in_tut) {
            const int32_t restart_x = resume_x - 8 - 120;
            const int32_t restart_all_x = restart_x - 8 - 126;
            const LayoutRect restart_r = s.rect(restart_x, kFootBtnY3D, 120, kFootBtnH3D);
            const LayoutRect restart_all_r = s.rect(restart_all_x, kFootBtnY3D, 126, kFootBtnH3D);
            add(Part::RestartTutorial, restart_all_r, 0, 0);
            add(Part::RestartLesson, restart_r, 0, 0);
            if (renderer != nullptr) {
                draw_glass_btn(restart_all_x, kFootBtnY3D, 126, kFootBtnH3D, "Restart Tutorial",
                               false, over(restart_all_r) && !hover_blocked, is_pressed(Part::RestartTutorial, 0, 0), false, false, 11.5);
                draw_glass_btn(restart_x, kFootBtnY3D, 120, kFootBtnH3D, "Restart Lesson",
                               false, over(restart_r) && !hover_blocked, is_pressed(Part::RestartLesson, 0, 0), false, false, 11.5);
            }
        }
        add(Part::Resume, resume_r, 0, 0);
        add(Part::Leave, leave_r, 0, 0);
        if (renderer != nullptr) {
            const bool rhov = over(reset_r) && !hover_blocked;
            const bool rprs = is_pressed(Part::ResetAll, 0, 0);
            draw_glass_btn(18, kFootBtnY3D, reset_w, kFootBtnH3D, "Reset Defaults",
                           false, rhov, rprs, false, rhov || rprs, 11.5);
            if (!in_tut) {
                t.text(watching_ ? "The replay keeps playing." : "The game keeps running.",
                       18 + reset_w + 12, kFootBtnY3D + 19, kTextMuted3D, 11.0);
            }
            draw_glass_btn(resume_x, kFootBtnY3D, resume_w, kFootBtnH3D, "Resume",
                           false, over(resume_r) && !hover_blocked, is_pressed(Part::Resume, 0, 0), true, false, 13.5);
            draw_glass_btn(leave_x, kFootBtnY3D, 128, kFootBtnH3D, in_tut ? "Exit Tutorial" : "Leave game",
                           false, over(leave_r) && !hover_blocked, is_pressed(Part::Leave, 0, 0), false, true, 13.0);
        }
    }

    // 4b. Floating dropdown overlay for open Kind::Cycle row (rendered ON TOP of rows and footer)
    if (dropdown_row_ >= 0 && !question) {
        if (!open_drop.valid) {
            close_dropdown();
        } else {
            DropdownOverlayState ds{dropdown_scroll_, dropdown_highlight_, dropdown_content_h_, dropdown_view_h_,
                                    dropdown_snap_visible_, dropdown_list_rect_, pointer_x_, pointer_y_, pressing_, pressed_};
            draw_and_collect_dropdown(t, open_drop, true, question, ds, items);
        }
    }

    // 5. Dark-glass crimson-rimmed confirmation modal (Leave game or Master Reset All Settings)
    if (asking_reset_all_) {
        paint_reset_all_modal_3d(renderer, metrics, items);
    } else if (asking_) {
        const int32_t cw = 436, ch = 186, cx = (kMenuPanelW - cw) / 2, cyy = (kMenuPanelH - ch) / 2;
        const game_menu::LeaveWords words = game_menu::leave_words(static_cast<game_menu::LeaveKind>(ask_kind_));
        if (renderer != nullptr) {
            t.fill(0, 0, kMenuPanelW, kMenuPanelH, ColorRGBA{4, 7, 10, 172});
            t.fill(cx - 2, cyy - 2, cw + 4, ch + 4, kGlassShadow3D);
            t.fill(cx, cyy, cw, ch, ColorRGBA{14, 19, 24, 246});
            t.fill(cx + 1, cyy + 1, cw - 2, 42, kCrimsonBg3D);
            t.fill(cx + 14, cyy + 43, cw - 28, 1, ColorRGBA{226, 86, 92, 120});
            t.outline(cx, cyy, cw, ch, kCrimsonRim3D);
            t.fill(cx + 1, cyy + 1, cw - 2, 1, kGlassGlint3D);
            t.text(words.title, cx + 20, cyy + 29, ColorRGBA{255, 174, 174, 255}, 18.0);
            const std::vector<std::string> body = wrap_hint(t, words.body, cw - 40, 13.0);
            for (size_t i = 0; i < body.size(); ++i) {
                t.text(body[i], cx + 20, cyy + 68 + static_cast<int32_t>(i) * 18, kTextPrimary3D, 13.0);
            }
            t.text("The game keeps running while you decide.", cx + 20, cyy + ch - 56, kTextMuted3D, 11.0);
        }
        const LayoutRect stay = s.rect(cx + 20, cyy + ch - 42, 170, kFootBtnH3D);
        const LayoutRect go = s.rect(cx + cw - 20 - 140, cyy + ch - 42, 140, kFootBtnH3D);
        if (items != nullptr) items->clear();
        add(Part::Stay, stay, 0, 0);
        add(Part::Go, go, 0, 0);
        if (renderer != nullptr) {
            draw_glass_btn(cx + 20, cyy + ch - 42, 170, kFootBtnH3D, "Stay in the game",
                           false, over(stay), is_pressed(Part::Stay, 0, 0), true, false, 13.0);
            draw_glass_btn(cx + cw - 20 - 140, cyy + ch - 42, 140, kFootBtnH3D, words.go,
                           false, over(go), is_pressed(Part::Go, 0, 0), false, true, 13.0);
        }
    }
}

void GameMenuPanel::render(IRenderer& renderer, uint32_t now_ms) {
    static_cast<void>(now_ms);
    if (!open_) return;
    metrics_ = &renderer;
    set_picture(picture_w_, picture_h_, renderer.output_scale());
    paint(&renderer, nullptr);
    clamp_scroll();
}

std::vector<GameMenuPanel::Item> GameMenuPanel::items() {
    std::vector<Item> out;
    if (!open_) return out;
    paint(nullptr, &out);
    return out;
}

// ---- the input ----------------------------------------------------------------------------------------------------------------------------------------------------

int GameMenuPanel::item_at(const std::vector<Item>& list, int32_t x, int32_t y) const {
    for (size_t i = list.size(); i-- > 0;) {
        if (list[i].rect.contains(x, y)) return static_cast<int>(i);
    }
    return -1;
}

void GameMenuPanel::slide_to(const Item& item, int32_t x, bool save) {
    const game_menu::Row* row = game_menu::find_row(item.row);
    if (row == nullptr) return;
    const double thumb_w = style_3d_ ? static_cast<double>(kThumbW3D) : 49.0;
    const double half_thumb = style_3d_ ? (thumb_w * 0.5) : 24.0;
    const double span = static_cast<double>(std::max(1, item.rect.w - static_cast<int32_t>(std::lround(thumb_w * scale_.f))));
    const double at = std::clamp((static_cast<double>(x) - static_cast<double>(item.rect.x) - half_thumb * scale_.f) / span, 0.0, 1.0);
    const int32_t value = static_cast<int32_t>(std::lround(at * static_cast<double>(row->max - row->min))) + row->min;
    drag_value_ = value;
    if ((row->show & game_menu::kShowLive) != 0 || save) host_.set(row->id, value, save);
}

void GameMenuPanel::ask_leave() {
    close_dropdown();
    cancel_hotkey_capture();
    asking_reset_all_ = false;
    ask_kind_ = host_.get(game_menu::kFactLeave);
    if (ask_kind_ < 0) ask_kind_ = static_cast<int>(game_menu::LeaveKind::EndsMatch);
    if (!game_menu::leave_needs_confirm(static_cast<game_menu::LeaveKind>(ask_kind_))) {
        close();
        host_.act(game_menu::kActLeave);
        return;
    }
    asking_ = true;
}

void GameMenuPanel::fire(const Item& item) {
    switch (item.part) {
        case Part::Tab:
            select_tab(item.row);
            break;
        case Part::Word: {
            if (item.row == kVideoView) {
                advanced_video_ = item.word == 1;
                break;
            }
            if (item.row == game_menu::kGraphicsQuality && item.word == 3) advanced_video_ = true;
            const game_menu::Row* row = game_menu::find_row(item.row);
            if (row == nullptr) break;
            const int value = row->kind == game_menu::Kind::Switch ? (item.word == 1 ? 1 : 0) : item.word;
            host_.set(row->id, value, true);
            break;
        }
        case Part::Button:
            if (item.row == game_menu::kFullscreen) {
                host_.act(game_menu::kActFullscreen);
            }
            break;
        case Part::Dropdown: {
            if (dropdown_row_ == item.row) {
                close_dropdown();
                break;
            }
            if (!host_.enabled(item.row)) {
                close_dropdown();
                break;
            }
            const std::vector<std::string> opts = host_.choices(item.row);
            if (opts.size() <= 1) {
                close_dropdown();
                break;
            }
            const int n = static_cast<int>(opts.size());
            dropdown_row_ = item.row;
            dropdown_highlight_ = std::clamp(host_.get(item.row), 0, n - 1);
            dropdown_scroll_ = 0;
            dropdown_snap_visible_ = true;
            paint(nullptr, nullptr);
            break;
        }
        case Part::DropdownItem: {
            if (host_.enabled(item.row)) {
                const std::vector<std::string> opts = host_.choices(item.row);
                if (item.word >= 0 && static_cast<size_t>(item.word) < opts.size()) {
                    host_.set(item.row, item.word, true);
                }
            }
            close_dropdown();
            break;
        }
        case Part::Resume:
        case Part::Close:
            close();
            break;
        case Part::Leave:
            ask_leave();
            break;
        case Part::RestartLesson:
            close();
            host_.act(game_menu::kActRestartLesson);
            break;
        case Part::RestartTutorial:
            close();
            host_.act(game_menu::kActRestartTutorial);
            break;
        case Part::Stay:
            asking_ = false;
            break;
        case Part::Go:
            close();
            host_.act(game_menu::kActLeave);
            break;
        case Part::HotkeyBind:
        case Part::HotkeyReset:
        case Part::ResetHotkeys:
        case Part::ResetAll:
        case Part::ResetAllCancel:
        case Part::ResetAllConfirm:
            fire_controls_or_reset(item);
            break;
        case Part::Slider:
            break;
    }
}

bool GameMenuPanel::on_mouse_move(int32_t x, int32_t y) {
    if (!open_) return false;
    pointer_x_ = x;
    pointer_y_ = y;
    if (dragging_ && pressing_) slide_to(pressed_, x, false);
    if (dropdown_row_ >= 0 && !asking_ && !asking_reset_all_ && dropdown_list_rect_.contains(x, y)) {
        const std::vector<Item> list = items();
        const int at = item_at(list, x, y);
        if (at >= 0 && list[static_cast<size_t>(at)].part == Part::DropdownItem &&
            list[static_cast<size_t>(at)].row == dropdown_row_) {
            dropdown_highlight_ = list[static_cast<size_t>(at)].word;
        }
    }
    return true;
}

bool GameMenuPanel::on_mouse_down(int32_t x, int32_t y, uint8_t button) {
    if (!open_) return false;
    pointer_x_ = x;
    pointer_y_ = y;
    const bool modal_up = asking_ || asking_reset_all_;
    if (capturing_hotkey_ >= 0 && !modal_up && hotkey_keycode_for_mouse_button(button) != 0) {
        handle_hotkey_capture_mouse(button, static_cast<uint16_t>(SDL_GetModState()));
        return true;
    }
    if (button != 1) return true;                                       // (SDL_BUTTON_LEFT: only the left button acts for UI)
    const std::vector<Item> list = items();
    const int at = item_at(list, x, y);
    if (dropdown_row_ >= 0 && !modal_up) {
        pressing_ = false;
        dragging_ = false;
        outside_press_ = false;
        if (at >= 0) {
            const Item& hit = list[static_cast<size_t>(at)];
            if (hit.part == Part::DropdownItem || (hit.part == Part::Dropdown && hit.row == dropdown_row_)) {
                pressed_ = hit;
                pressing_ = true;
                return true;
            }
        }
        if (dropdown_list_rect_.contains(x, y)) {
            return true;                                                // padding or scrollbar inside popup: stay open
        }
        close_dropdown();                                               // click outside closes dropdown without closing Settings
        return true;
    }
    outside_press_ = !modal_up && !panel_rect().contains(x, y);
    pressing_ = false;
    dragging_ = false;
    if (at < 0) {
        cancel_hotkey_capture();
        return true;
    }
    const Item& item = list[static_cast<size_t>(at)];
    if (capturing_hotkey_ >= 0 && !(item.part == Part::HotkeyBind && item.row == capturing_hotkey_)) {
        cancel_hotkey_capture();
    }
    pressed_ = item;
    pressing_ = true;
    if (item.part == Part::Slider) {
        dragging_ = true;
        slide_to(item, x, false);
    }
    return true;
}

bool GameMenuPanel::on_mouse_up(int32_t x, int32_t y, uint8_t button) {
    if (!open_) return false;
    pointer_x_ = x;
    pointer_y_ = y;
    if (button != 1) return true;
    if (outside_press_) {
        outside_press_ = false;
        if (!panel_rect().contains(x, y) && !asking_ && !asking_reset_all_) close(); // a press and a release on the dim close the panel, as the page's do
        return true;
    }
    if (!pressing_) return true;
    const Item item = pressed_;
    pressing_ = false;
    if (item.part == Part::Slider) {
        dragging_ = false;
        slide_to(item, x, true);
        return true;
    }
    const std::vector<Item> list = items();
    const int at = item_at(list, x, y);
    if (at >= 0 && list[static_cast<size_t>(at)].part == item.part && list[static_cast<size_t>(at)].row == item.row && list[static_cast<size_t>(at)].word == item.word) fire(item);
    return true;
}

void GameMenuPanel::cancel_press() {
    pressing_ = false;
    outside_press_ = false;
    if (dragging_) {
        dragging_ = false;
        const game_menu::Row* row = game_menu::find_row(pressed_.row);
        if (row != nullptr) host_.set(row->id, drag_value_, true);       // (the value where the drag stood is kept: the thumb is where the sound is)
    }
}

bool GameMenuPanel::on_wheel(int32_t dy) {
    if (!open_ || asking_ || asking_reset_all_) return open_;
    if (dropdown_row_ >= 0) {
        if (dropdown_view_h_ <= 0) paint(nullptr, nullptr);
        if (dropdown_row_ >= 0) {
            dropdown_scroll_ -= dy * kDropRowH;
            dropdown_snap_visible_ = false;
            clamp_dropdown_scroll();
        }
        return true;
    }
    scroll_ -= dy * 24;
    clamp_scroll();
    return true;
}

bool GameMenuPanel::on_key(int32_t key, bool repeat, uint16_t mod) {
    if (!open_) return false;
    if (capturing_hotkey_ >= 0) {
        return handle_hotkey_capture_key(key, repeat, mod);
    }
    constexpr int32_t kEsc = SDLK_ESCAPE, kEnter = SDLK_RETURN, kKpEnter = SDLK_KP_ENTER, kUp = SDLK_UP, kDown = SDLK_DOWN;
    if (key == kEsc) {
        if (repeat) return true;                                          // (a held Esc does not close it)
        if (asking_reset_all_) asking_reset_all_ = false;
        else if (asking_) asking_ = false;
        else if (dropdown_row_ >= 0) close_dropdown();                    // Esc closes an open dropdown without closing Settings
        else close();
        return true;
    }
    if (asking_reset_all_) {
        if ((key == kEnter || key == kKpEnter) && !repeat) asking_reset_all_ = false;      // Cancel is the default
        return true;
    }
    if (asking_) {
        if ((key == kEnter || key == kKpEnter) && !repeat) asking_ = false;                // Stay is the default
        return true;
    }
    if (dropdown_row_ >= 0) {
        const std::vector<std::string> opts = host_.choices(dropdown_row_);
        if (!host_.enabled(dropdown_row_) || opts.size() <= 1) {
            close_dropdown();
            return true;
        }
        const int n = static_cast<int>(opts.size());
        if (key == kUp) {
            if (dropdown_highlight_ < 0) dropdown_highlight_ = std::clamp(host_.get(dropdown_row_), 0, n - 1);
            else if (dropdown_highlight_ > 0) --dropdown_highlight_;
            dropdown_snap_visible_ = true;
            paint(nullptr, nullptr);
            return true;
        }
        if (key == kDown) {
            if (dropdown_highlight_ < 0) dropdown_highlight_ = std::clamp(host_.get(dropdown_row_), 0, n - 1);
            else if (dropdown_highlight_ + 1 < n) ++dropdown_highlight_;
            dropdown_snap_visible_ = true;
            paint(nullptr, nullptr);
            return true;
        }
        if ((key == kEnter || key == kKpEnter) && !repeat) {
            const int pick = std::clamp(dropdown_highlight_ >= 0 ? dropdown_highlight_ : host_.get(dropdown_row_), 0, n - 1);
            host_.set(dropdown_row_, pick, true);
            close_dropdown();
            return true;
        }
        return true;
    }
    if ((key == kEnter || key == kKpEnter) && !repeat) {
        close();                                                          // Resume is the default
    } else if (key == kUp && !repeat) {
        select_tab(tab_ - 1);
    } else if (key == kDown && !repeat) {
        select_tab(tab_ + 1);
    }
    return true;
}

}  // namespace ants::app
