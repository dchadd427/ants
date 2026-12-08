// Interactive Controls tab (click-to-rebind hotkeys, per-row Reset, Reset Hotkeys) and Master Reset All Settings
// confirmation flow for GameMenuPanel. Split from game_menu_panel.cpp to keep every UI source file compact and modular.

#include "ants_app/game_menu_panel.hpp"

#include <algorithm>
#include <cmath>
#include <memory>

#include "ants_app/unit_pen.hpp"

namespace ants::app {

namespace {

using assets::ColorRGBA;

// Shared layout constants matching game_menu_panel.cpp (720 x 484 logical panel)
constexpr int32_t kInX = 44, kInY = 38, kInR = kMenuPanelW - 44;
constexpr int32_t kWellX = kInX + 140, kWellY = kInY + 52, kWellW = kInR - kWellX;
constexpr int32_t kRowPad = 14, kButtonH = 26;

constexpr int32_t kWellX3D = 180, kWellY3D = 64, kWellW3D = 522;
constexpr int32_t kFootBtnH3D = 30, kBtnH3D = 26;

constexpr ColorRGBA kGlassShadow3D{4, 7, 10, 188};
constexpr ColorRGBA kGlassBorder3D{160, 178, 198, 72};
constexpr ColorRGBA kGlassGlint3D{255, 255, 255, 30};
constexpr ColorRGBA kDivider3D{148, 166, 186, 46};

constexpr ColorRGBA kGold3D{240, 188, 86, 255};
constexpr ColorRGBA kEmeraldIdle3D{22, 138, 74, 244};
constexpr ColorRGBA kEmeraldHover3D{32, 168, 92, 252};
constexpr ColorRGBA kEmeraldPress3D{16, 108, 58, 252};
constexpr ColorRGBA kEmeraldRim3D{112, 244, 168, 235};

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
const ColorRGBA kRule{43, 58, 54, 255};
const ColorRGBA kSteel{60, 110, 98, 255};

LayoutRect clip_rect(const LayoutRect& a, const LayoutRect& b) noexcept {
    const int32_t x0 = std::max(a.x, b.x);
    const int32_t y0 = std::max(a.y, b.y);
    const int32_t x1 = std::min(a.right(), b.right());
    const int32_t y1 = std::min(a.bottom(), b.bottom());
    if (x1 <= x0 || y1 <= y0) return LayoutRect{};
    return LayoutRect{x0, y0, x1 - x0, y1 - y0};
}

struct DrawCtx {
    IRenderer* draw;
    const IRenderer* metrics;
    const GameMenuScale& s;
    UnitMeter meter;
    UnitPen* pen;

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
    void text(const std::string& t, int32_t ux, int32_t base, ColorRGBA c, double em, int align = 0) const {
        if (pen != nullptr) pen->draw(t, s.px(ux), s.py(base), c, em, align);
    }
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
    void strip(int32_t x, int32_t y, int32_t w, int32_t h, const std::string& word, int state, double em = 12.0) const {
        if (draw == nullptr) return;
        fill(x, y, w, h, state == 2 ? ColorRGBA{23, 56, 47, 255} : state == 1 ? ColorRGBA{58, 130, 112, 255} : kSteel);
        outline(x, y, w, h, state == 2 ? kGold : ColorRGBA{8, 20, 16, 255});
        const int32_t base = y + (h + static_cast<int32_t>(std::lround(em * 0.72))) / 2 + (state == 2 ? 1 : 0);
        face(word, x + w / 2, base, state == 2 ? kGold : kCream, em, 1, true);
    }
    void glass_btn(int32_t ux, int32_t uy, int32_t uw, int32_t uh, const std::string& label,
                   bool highlighted, bool hovered, bool pressed, bool primary, bool destructive, double em) const {
        if (draw == nullptr) return;
        ColorRGBA bg = kBtnIdle3D;
        ColorRGBA bd = kGlassBorder3D;
        ColorRGBA fg = kTextPrimary3D;
        if (primary) {
            if (!pressed) fill(ux - 2, uy - 2, uw + 4, uh + 4, ColorRGBA{42, 214, 118, hovered ? uint8_t{64} : uint8_t{36}});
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
        } else if (highlighted) {
            bg = ColorRGBA{44, 34, 14, 236};
            bd = kGold3D;
            fg = kGold3D;
        } else if (hovered) {
            bg = kBtnHover3D;
            bd = ColorRGBA{240, 188, 86, 190};
            fg = ColorRGBA{255, 255, 255, 255};
        }
        fill(ux, uy, uw, uh, bg);
        outline(ux, uy, uw, uh, bd);
        if (!pressed && uw > 4) {
            fill(ux + 1, uy + 1, uw - 2, 1, ColorRGBA{255, 255, 255, primary ? uint8_t{104} : (hovered ? uint8_t{36} : uint8_t{18})});
        }
        const int32_t base = uy + (uh + static_cast<int32_t>(std::lround(em * 0.72))) / 2 + (pressed ? 1 : 0);
        text(label, ux + uw / 2, base, fg, em, 1);
    }
};

std::vector<std::string> wrap_lines(const DrawCtx& t, const std::string& text, int32_t room, double em) {
    std::vector<std::string> lines;
    std::string line;
    size_t pos = 0;
    while (pos < text.size()) {
        size_t end = text.find(' ', pos);
        if (end == std::string::npos) end = text.size();
        const std::string word = text.substr(pos, end - pos);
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

}  // namespace

void GameMenuPanel::cancel_hotkey_capture() noexcept {
    capturing_hotkey_ = -1;
}

bool GameMenuPanel::handle_hotkey_capture_key(int32_t key, bool repeat, uint16_t mod) {
    if (capturing_hotkey_ < 0) return false;
    if (repeat) return true;
    if (key == SDLK_ESCAPE) {
        capturing_hotkey_ = -1;
        hotkey_notice_.clear();
        hotkey_notice_error_ = false;
        return true;
    }
    if (is_modifier_keycode(key)) {
        return true;  // wait for the base key while Ctrl/Alt/Shift/Cmd is held
    }
    const HotkeyChord chord = hotkey_chord_from_sdl(key, mod);
    if (!chord.valid()) {
        hotkey_notice_ = "Reserved key - press another key or Esc to cancel.";
        hotkey_notice_error_ = true;
        return true;
    }
    const std::string formatted = format_hotkey_chord(chord);
    std::string swapped_label;
    const int res = host_.hotkey_set(capturing_hotkey_, formatted, &swapped_label);
    const HotkeyMeta* meta = hotkey_meta_by_id(capturing_hotkey_);
    if (res == 2) {
        capturing_hotkey_ = -1;
        hotkey_notice_ = swapped_label.empty()
            ? ("Bound to " + formatted + " (swapped)")
            : ("Swapped with " + swapped_label);
        hotkey_notice_error_ = false;
    } else if (res == 1) {
        capturing_hotkey_ = -1;
        hotkey_notice_ = std::string(meta != nullptr ? meta->label : "Hotkey") + " set to " + formatted;
        hotkey_notice_error_ = false;
    } else {
        hotkey_notice_ = "Reserved key - press another key or Esc to cancel.";
        hotkey_notice_error_ = true;
    }
    return true;
}

void GameMenuPanel::fire_controls_or_reset(const Item& item) {
    switch (item.part) {
        case Part::HotkeyBind:
            if (capturing_hotkey_ == item.row) {
                cancel_hotkey_capture();
            } else {
                close_dropdown();
                capturing_hotkey_ = item.row;
                hotkey_notice_.clear();
                hotkey_notice_error_ = false;
            }
            break;
        case Part::HotkeyReset: {
            cancel_hotkey_capture();
            if (host_.hotkey_reset(item.row)) {
                const HotkeyMeta* meta = hotkey_meta_by_id(item.row);
                hotkey_notice_ = meta != nullptr
                    ? (std::string("Reset ") + meta->label + " to " + meta->default_chord)
                    : std::string("Hotkey reset to default");
                hotkey_notice_error_ = false;
            }
            break;
        }
        case Part::ResetHotkeys:
            cancel_hotkey_capture();
            if (host_.hotkey_reset_all()) {
                hotkey_notice_ = "All hotkeys reset to defaults.";
                hotkey_notice_error_ = false;
            }
            break;
        case Part::ResetAll:
            close_dropdown();
            cancel_hotkey_capture();
            asking_reset_all_ = true;
            break;
        case Part::ResetAllCancel:
            asking_reset_all_ = false;
            break;
        case Part::ResetAllConfirm:
            asking_reset_all_ = false;
            cancel_hotkey_capture();
            hotkey_notice_.clear();
            hotkey_notice_error_ = false;
            host_.act(game_menu::kActResetAllSettings);
            break;
        default:
            break;
    }
}

int32_t GameMenuPanel::paint_controls_section_2d(IRenderer* renderer, const IRenderer* metrics,
                                                 const LayoutRect& pane, bool hover_blocked,
                                                 std::vector<Item>* items) {
    const GameMenuScale& s = scale_;
    UnitMeter meter(*metrics, s.f);
    std::unique_ptr<UnitPen> pen;
    if (renderer != nullptr) pen = std::make_unique<UnitPen>(*renderer, s.f);
    DrawCtx t{renderer, metrics, s, meter, pen.get()};

    const auto add_clipped = [&](Part part, const LayoutRect& raw, int row) {
        const LayoutRect hit = clip_rect(raw, pane);
        if (items != nullptr && hit.w > 0 && hit.h > 0) items->push_back(Item{part, hit, row, 0});
        return hit;
    };
    const auto over = [&](const LayoutRect& r) { return r.w > 0 && r.h > 0 && r.contains(pointer_x_, pointer_y_); };
    const auto is_pressed = [&](Part part, int row) {
        return pressing_ && pressed_.part == part && pressed_.row == row;
    };

    int32_t y = kWellY + 6 - scroll_;
    const int32_t left = kWellX + kRowPad;
    const int32_t right = kWellX + kWellW - kRowPad;

    // 1. Mouse controls reference
    if (renderer != nullptr) t.text("MOUSE", left, y + 14, kGold, 11.0);
    y += 20;
    size_t mouse_n = 0;
    const game_menu::ControlLine* mouse_lines = game_menu::control_lines(
        watching_ ? game_menu::ControlGroup::MouseWatch : game_menu::ControlGroup::Mouse, mouse_n);
    for (size_t i = 0; i < mouse_n; ++i) {
        if (watching_ && mouse_lines[i].play_only) continue;
        if (renderer != nullptr) {
            t.text(mouse_lines[i].keys, left, y + 14, kCream, 12.5);
            t.text(mouse_lines[i].what, right, y + 14, kDim, 12.0, 2);
        }
        y += 20;
    }
    y += 8;

    // 2. Rebindable Keyboard Hotkeys header + Reset hotkeys button
    if (renderer != nullptr) t.text("KEYBOARD HOTKEYS (CLICK TO REBIND)", left, y + 15, kGold, 11.0);
    const int32_t reset_all_w = 104;
    const LayoutRect reset_all_raw = s.rect(right - reset_all_w, y, reset_all_w, 22);
    const LayoutRect reset_all_hit = add_clipped(Part::ResetHotkeys, reset_all_raw, 0);
    if (renderer != nullptr && reset_all_hit.w > 0 && reset_all_hit.h > 0) {
        const int st = is_pressed(Part::ResetHotkeys, 0) ? 2 : (over(reset_all_hit) && !hover_blocked ? 1 : 0);
        t.strip(right - reset_all_w, y, reset_all_w, 22, "Reset hotkeys", st, 11.5);
    }
    y += 26;

    if (!hotkey_notice_.empty()) {
        if (renderer != nullptr) {
            t.text(hotkey_notice_, left, y + 12,
                   hotkey_notice_error_ ? ColorRGBA{255, 138, 132, 255} : kGold, 11.0);
        }
        y += 18;
    }

    const auto& catalog = hotkey_catalog();
    for (size_t i = 0; i < catalog.size(); ++i) {
        const HotkeyMeta& meta = catalog[i];
        if (watching_ && meta.play_only) continue;
        const int id = static_cast<int>(i);
        const bool capturing = (capturing_hotkey_ == id);
        const std::string chord = host_.hotkey_get(id);
        const bool modified = !chord.empty() && chord != meta.default_chord;

        if (renderer != nullptr) {
            t.text(meta.label, left, y + 15, kCream, 12.5);
        }
        int32_t btn_right = right;
        if (modified && !capturing) {
            const int32_t rst_w = 48;
            const LayoutRect rst_hit = add_clipped(Part::HotkeyReset, s.rect(btn_right - rst_w, y + 1, rst_w, 20), id);
            if (renderer != nullptr && rst_hit.w > 0 && rst_hit.h > 0) {
                const int st = is_pressed(Part::HotkeyReset, id) ? 2 : (over(rst_hit) && !hover_blocked ? 1 : 0);
                t.strip(btn_right - rst_w, y + 1, rst_w, 20, "Reset", st, 10.5);
            }
            btn_right -= rst_w + 5;
        }
        const std::string label = capturing ? std::string("Press a key... (Esc)") : (chord.empty() ? std::string(meta.default_chord) : chord);
        const int32_t bind_w = capturing ? 176 : std::max<int32_t>(92, static_cast<int32_t>(t.width(label, 11.5) / s.f) + 22);
        const LayoutRect bind_hit = add_clipped(Part::HotkeyBind, s.rect(btn_right - bind_w, y + 1, bind_w, 20), id);
        if (renderer != nullptr && bind_hit.w > 0 && bind_hit.h > 0) {
            const int st = (capturing || is_pressed(Part::HotkeyBind, id)) ? 2 : (over(bind_hit) && !hover_blocked ? 1 : 0);
            t.strip(btn_right - bind_w, y + 1, bind_w, 20, label, st, 11.5);
        }
        y += 24;
    }

    y += 6;
    if (renderer != nullptr) {
        t.text(std::string("Fixed: Esc (deselect / menu), Enter (chat). ") + game_menu::controls_note(), left, y + 12, kDim, 10.5);
    }
    y += 20;
    return y - (kWellY + 6 - scroll_);
}

int32_t GameMenuPanel::paint_controls_section_3d(IRenderer* renderer, const IRenderer* metrics,
                                                 const LayoutRect& pane, bool hover_blocked,
                                                 std::vector<Item>* items) {
    const GameMenuScale& s = scale_;
    UnitMeter meter(*metrics, s.f);
    std::unique_ptr<UnitPen> pen;
    if (renderer != nullptr) pen = std::make_unique<UnitPen>(*renderer, s.f);
    DrawCtx t{renderer, metrics, s, meter, pen.get()};

    const auto add_clipped = [&](Part part, const LayoutRect& raw, int row) {
        const LayoutRect hit = clip_rect(raw, pane);
        if (items != nullptr && hit.w > 0 && hit.h > 0) items->push_back(Item{part, hit, row, 0});
        return hit;
    };
    const auto over = [&](const LayoutRect& r) { return r.w > 0 && r.h > 0 && r.contains(pointer_x_, pointer_y_); };
    const auto is_pressed = [&](Part part, int row) {
        return pressing_ && pressed_.part == part && pressed_.row == row;
    };

    int32_t y = kWellY3D + 8 - scroll_;
    const int32_t left = kWellX3D + 16;
    const int32_t right = kWellX3D + kWellW3D - 18;

    // 1. Mouse reference
    if (renderer != nullptr) {
        t.text("MOUSE", left, y + 13, kGold3D, 11.0);
        t.fill(left, y + 17, right - left, 1, kDivider3D);
    }
    y += 23;
    size_t mouse_n = 0;
    const game_menu::ControlLine* mouse_lines = game_menu::control_lines(
        watching_ ? game_menu::ControlGroup::MouseWatch : game_menu::ControlGroup::Mouse, mouse_n);
    for (size_t i = 0; i < mouse_n; ++i) {
        if (watching_ && mouse_lines[i].play_only) continue;
        if (renderer != nullptr) {
            t.text(mouse_lines[i].keys, left, y + 14, kTextPrimary3D, 12.0);
            t.text(mouse_lines[i].what, right, y + 14, kTextSecondary3D, 11.5, 2);
        }
        y += 22;
    }
    y += 10;

    // 2. Rebindable Keyboard Hotkeys header + Reset hotkeys pill
    const int32_t reset_w = 108;
    const LayoutRect reset_hit = add_clipped(Part::ResetHotkeys, s.rect(right - reset_w, y - 2, reset_w, 22), 0);
    if (renderer != nullptr) {
        t.text("KEYBOARD HOTKEYS", left, y + 13, kGold3D, 11.0);
        t.fill(left, y + 23, right - left, 1, kDivider3D);
        if (reset_hit.w > 0 && reset_hit.h > 0) {
            t.glass_btn(right - reset_w, y - 2, reset_w, 22, "Reset hotkeys",
                        false, over(reset_hit) && !hover_blocked, is_pressed(Part::ResetHotkeys, 0), false, false, 11.0);
        }
    }
    y += 28;

    if (!hotkey_notice_.empty()) {
        if (renderer != nullptr) {
            const ColorRGBA bg = hotkey_notice_error_ ? ColorRGBA{64, 20, 26, 220} : ColorRGBA{20, 52, 38, 220};
            const ColorRGBA bd = hotkey_notice_error_ ? kCrimsonRim3D : ColorRGBA{112, 244, 168, 165};
            const ColorRGBA fg = hotkey_notice_error_ ? ColorRGBA{255, 178, 178, 255} : ColorRGBA{176, 250, 208, 255};
            t.fill(left, y, right - left, 22, bg);
            t.outline(left, y, right - left, 22, bd);
            t.text(hotkey_notice_, left + 10, y + 15, fg, 11.0);
        }
        y += 28;
    }

    const auto& catalog = hotkey_catalog();
    bool first_hk = true;
    for (size_t i = 0; i < catalog.size(); ++i) {
        const HotkeyMeta& meta = catalog[i];
        if (watching_ && meta.play_only) continue;
        const int id = static_cast<int>(i);
        const bool capturing = (capturing_hotkey_ == id);
        const std::string chord = host_.hotkey_get(id);
        const bool modified = !chord.empty() && chord != meta.default_chord;

        if (!first_hk && renderer != nullptr) {
            t.fill(left, y, right - left, 1, ColorRGBA{148, 166, 186, 26});
        }
        first_hk = false;

        if (renderer != nullptr) {
            t.text(meta.label, left, y + 18, capturing ? kGold3D : kTextPrimary3D, 12.5);
        }
        int32_t btn_right = right;
        if (modified && !capturing) {
            const int32_t rst_w = 50;
            const LayoutRect rst_hit = add_clipped(Part::HotkeyReset, s.rect(btn_right - rst_w, y + 4, rst_w, 22), id);
            if (renderer != nullptr && rst_hit.w > 0 && rst_hit.h > 0) {
                t.glass_btn(btn_right - rst_w, y + 4, rst_w, 22, "Reset",
                            false, over(rst_hit) && !hover_blocked, is_pressed(Part::HotkeyReset, id), false, false, 10.5);
            }
            btn_right -= rst_w + 6;
        }
        const std::string label = capturing ? std::string("Press a key... (Esc)") : (chord.empty() ? std::string(meta.default_chord) : chord);
        const int32_t bind_w = capturing ? 186 : std::max<int32_t>(96, static_cast<int32_t>(t.width(label, 11.5) / s.f) + 24);
        const LayoutRect bind_hit = add_clipped(Part::HotkeyBind, s.rect(btn_right - bind_w, y + 4, bind_w, 22), id);
        if (renderer != nullptr && bind_hit.w > 0 && bind_hit.h > 0) {
            t.glass_btn(btn_right - bind_w, y + 4, bind_w, 22, label,
                        capturing || modified, over(bind_hit) && !hover_blocked, is_pressed(Part::HotkeyBind, id), false, false, 11.5);
        }
        y += 30;
    }

    y += 8;
    if (renderer != nullptr) {
        t.text(std::string("Fixed: Esc (deselect / menu), Enter (chat). ") + game_menu::controls_note(),
               left, y + 12, kTextMuted3D, 10.5);
    }
    y += 22;
    return y - (kWellY3D + 8 - scroll_);
}

int32_t GameMenuPanel::paint_reset_all_row_2d(IRenderer* renderer, const IRenderer* metrics,
                                              const LayoutRect& pane, int32_t y, bool hover_blocked,
                                              std::vector<Item>* items) {
    const GameMenuScale& s = scale_;
    UnitMeter meter(*metrics, s.f);
    std::unique_ptr<UnitPen> pen;
    if (renderer != nullptr) pen = std::make_unique<UnitPen>(*renderer, s.f);
    DrawCtx t{renderer, metrics, s, meter, pen.get()};

    const int32_t left = kWellX + kRowPad;
    const int32_t right = kWellX + kWellW - kRowPad;
    const int32_t btn_w = 132;
    const std::vector<std::string> hint = wrap_lines(
        t, "Restores audio, video, interface, gameplay, and hotkeys (keeps name & server).",
        right - left - btn_w - 12, 10.0);
    const int32_t height = std::max<int32_t>(48, 26 + static_cast<int32_t>(hint.size()) * 12 + 4);
    const LayoutRect row_rect = s.rect(kWellX, y, kWellW, height);
    const bool shown = row_rect.y < pane.bottom() && row_rect.bottom() > pane.y;

    if (renderer != nullptr && shown) {
        t.fill(kWellX + 10, y, kWellW - 20, 1, kRule);
        t.text("Reset all settings", left, y + 16, ColorRGBA{255, 174, 174, 255}, 14.0);
        for (size_t i = 0; i < hint.size(); ++i) {
            t.text(hint[i], left, y + 31 + static_cast<int32_t>(i) * 12, kDim, 10.0);
        }
    }
    const LayoutRect btn_hit = clip_rect(s.rect(right - btn_w, y + 10, btn_w, kButtonH), pane);
    if (shown && btn_hit.w > 0 && btn_hit.h > 0) {
        if (items != nullptr) items->push_back(Item{Part::ResetAll, btn_hit, 0, 0});
        if (renderer != nullptr) {
            const bool prs = pressing_ && pressed_.part == Part::ResetAll;
            const bool hov = !hover_blocked && btn_hit.contains(pointer_x_, pointer_y_);
            t.strip(right - btn_w, y + 10, btn_w, kButtonH, "Reset all", prs ? 2 : (hov ? 1 : 0), 13.0);
        }
    }
    return height;
}

int32_t GameMenuPanel::paint_reset_all_row_3d(IRenderer* renderer, const IRenderer* metrics,
                                              const LayoutRect& pane, int32_t y, bool hover_blocked,
                                              std::vector<Item>* items) {
    const GameMenuScale& s = scale_;
    UnitMeter meter(*metrics, s.f);
    std::unique_ptr<UnitPen> pen;
    if (renderer != nullptr) pen = std::make_unique<UnitPen>(*renderer, s.f);
    DrawCtx t{renderer, metrics, s, meter, pen.get()};

    const int32_t left = kWellX3D + 16;
    const int32_t right = kWellX3D + kWellW3D - 18;
    const int32_t btn_w = 140;
    const std::vector<std::string> hint = wrap_lines(
        t, "Restores audio, video, interface, gameplay, and hotkeys (keeps name & server).",
        std::max(80, right - left - btn_w - 14), 10.0);
    const int32_t height = std::max<int32_t>(52, 28 + static_cast<int32_t>(hint.size()) * 12 + 6);
    const LayoutRect row_rect = s.rect(kWellX3D, y, kWellW3D, height);
    const bool shown = row_rect.y < pane.bottom() && row_rect.bottom() > pane.y;

    if (renderer != nullptr && shown) {
        t.fill(kWellX3D + 14, y, kWellW3D - 28, 1, ColorRGBA{226, 86, 92, 82});
        t.text("Reset all settings", left, y + 18, ColorRGBA{255, 186, 186, 255}, 13.5);
        for (size_t i = 0; i < hint.size(); ++i) {
            t.text(hint[i], left, y + 33 + static_cast<int32_t>(i) * 12, kTextMuted3D, 10.0);
        }
    }
    const int32_t cy = y + (height - kBtnH3D) / 2;
    const LayoutRect btn_hit = clip_rect(s.rect(right - btn_w, cy, btn_w, kBtnH3D), pane);
    if (shown && btn_hit.w > 0 && btn_hit.h > 0) {
        if (items != nullptr) items->push_back(Item{Part::ResetAll, btn_hit, 0, 0});
        if (renderer != nullptr) {
            const bool prs = pressing_ && pressed_.part == Part::ResetAll;
            const bool hov = !hover_blocked && btn_hit.contains(pointer_x_, pointer_y_);
            t.glass_btn(right - btn_w, cy, btn_w, kBtnH3D, "Reset all", false, hov, prs, false, true, 12.0);
        }
    }
    return height;
}

void GameMenuPanel::paint_reset_all_modal_2d(IRenderer* renderer, const IRenderer* metrics,
                                             std::vector<Item>* items) {
    const GameMenuScale& s = scale_;
    UnitMeter meter(*metrics, s.f);
    std::unique_ptr<UnitPen> pen;
    if (renderer != nullptr) pen = std::make_unique<UnitPen>(*renderer, s.f);
    DrawCtx t{renderer, metrics, s, meter, pen.get()};

    const int32_t cw = 436, ch = 176, cx = (kMenuPanelW - cw) / 2, cyy = (kMenuPanelH - ch) / 2;
    if (renderer != nullptr) {
        t.fill(0, 0, kMenuPanelW, kMenuPanelH, ColorRGBA{0, 0, 0, 140});
        t.fill(cx, cyy, cw, ch, ColorRGBA{5, 9, 12, 255});
        t.outline(cx, cyy, cw, ch, ColorRGBA{179, 38, 46, 255});
        t.outline(cx + 2, cyy + 2, cw - 4, ch - 4, ColorRGBA{179, 38, 46, 255});
        t.face("Reset all settings?", cx + 20, cyy + 36, ColorRGBA{255, 141, 127, 255}, 22.0, 0, false);
        const std::vector<std::string> body = wrap_lines(
            t, "Resets audio, video, interface, gameplay, and all hotkeys to defaults. Your player name and server are kept.",
            cw - 40, 13.5);
        for (size_t i = 0; i < body.size(); ++i) {
            t.text(body[i], cx + 20, cyy + 62 + static_cast<int32_t>(i) * 18, kCream, 13.5);
        }
    }
    const LayoutRect cancel_r = s.rect(cx + 20, cyy + ch - 40, 150, kButtonH);
    const LayoutRect confirm_r = s.rect(cx + cw - 20 - 150, cyy + ch - 40, 150, kButtonH);
    if (items != nullptr) items->clear();
    if (items != nullptr) {
        items->push_back(Item{Part::ResetAllCancel, cancel_r, 0, 0});
        items->push_back(Item{Part::ResetAllConfirm, confirm_r, 0, 0});
    }
    if (renderer != nullptr) {
        const bool c_prs = pressing_ && pressed_.part == Part::ResetAllCancel;
        const bool r_prs = pressing_ && pressed_.part == Part::ResetAllConfirm;
        t.strip(cx + 20, cyy + ch - 40, 150, kButtonH, "Cancel",
                c_prs ? 2 : (cancel_r.contains(pointer_x_, pointer_y_) ? 1 : 0), 14.0);
        t.strip(cx + cw - 20 - 150, cyy + ch - 40, 150, kButtonH, "Reset all",
                r_prs ? 2 : (confirm_r.contains(pointer_x_, pointer_y_) ? 1 : 0), 14.0);
    }
}

void GameMenuPanel::paint_reset_all_modal_3d(IRenderer* renderer, const IRenderer* metrics,
                                             std::vector<Item>* items) {
    const GameMenuScale& s = scale_;
    UnitMeter meter(*metrics, s.f);
    std::unique_ptr<UnitPen> pen;
    if (renderer != nullptr) pen = std::make_unique<UnitPen>(*renderer, s.f);
    DrawCtx t{renderer, metrics, s, meter, pen.get()};

    const int32_t cw = 446, ch = 186, cx = (kMenuPanelW - cw) / 2, cyy = (kMenuPanelH - ch) / 2;
    if (renderer != nullptr) {
        t.fill(0, 0, kMenuPanelW, kMenuPanelH, ColorRGBA{4, 7, 10, 172});
        t.fill(cx - 2, cyy - 2, cw + 4, ch + 4, kGlassShadow3D);
        t.fill(cx, cyy, cw, ch, ColorRGBA{14, 19, 24, 246});
        t.fill(cx + 1, cyy + 1, cw - 2, 42, kCrimsonBg3D);
        t.fill(cx + 14, cyy + 43, cw - 28, 1, ColorRGBA{226, 86, 92, 120});
        t.outline(cx, cyy, cw, ch, kCrimsonRim3D);
        t.fill(cx + 1, cyy + 1, cw - 2, 1, kGlassGlint3D);
        t.text("Reset all settings?", cx + 20, cyy + 29, ColorRGBA{255, 174, 174, 255}, 18.0);
        const std::vector<std::string> body = wrap_lines(
            t, "Resets audio, video, interface, gameplay, and all hotkeys to defaults. Your player name and server are kept.",
            cw - 40, 13.0);
        for (size_t i = 0; i < body.size(); ++i) {
            t.text(body[i], cx + 20, cyy + 68 + static_cast<int32_t>(i) * 18, kTextPrimary3D, 13.0);
        }
        t.text("This applies immediately and overwrites saved settings.", cx + 20, cyy + ch - 56, kTextMuted3D, 11.0);
    }
    const LayoutRect cancel_r = s.rect(cx + 20, cyy + ch - 42, 160, kFootBtnH3D);
    const LayoutRect confirm_r = s.rect(cx + cw - 20 - 150, cyy + ch - 42, 150, kFootBtnH3D);
    if (items != nullptr) {
        items->clear();
        items->push_back(Item{Part::ResetAllCancel, cancel_r, 0, 0});
        items->push_back(Item{Part::ResetAllConfirm, confirm_r, 0, 0});
    }
    if (renderer != nullptr) {
        const bool c_prs = pressing_ && pressed_.part == Part::ResetAllCancel;
        const bool r_prs = pressing_ && pressed_.part == Part::ResetAllConfirm;
        t.glass_btn(cx + 20, cyy + ch - 42, 160, kFootBtnH3D, "Cancel",
                    false, cancel_r.contains(pointer_x_, pointer_y_), c_prs, true, false, 13.0);
        t.glass_btn(cx + cw - 20 - 150, cyy + ch - 42, 150, kFootBtnH3D, "Reset all",
                    false, confirm_r.contains(pointer_x_, pointer_y_), r_prs, false, true, 13.0);
    }
}

}  // namespace ants::app
