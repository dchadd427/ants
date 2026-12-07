// Custom Colony Colors popover, swatch palette, lock glyph, and dynamic team summary helpers for MapSelect3D.
#include "ants_app/map_select_3d.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <cstring>
#include <string>
#include <vector>

namespace ants::app::ui_3d {

namespace {

using assets::ColorRGBA;

constexpr std::array<const char*, 4> kClassicNames = {{"Green", "Red", "Blue", "Black"}};
constexpr std::array<const char*, 4> kClassicShort = {{"G", "R", "B", "K"}};
constexpr std::array<const char*, 4> kClassicHexUpper = {{"#22C55E", "#EF4444", "#3B82F6", "#3A3F4A"}};

constexpr ColorRGBA kGold{240, 188, 86, 255};
constexpr ColorRGBA kEmeraldRim{112, 244, 168, 235};
constexpr ColorRGBA kTextPrimary{244, 247, 250, 255};
constexpr ColorRGBA kTextSecondary{182, 196, 210, 235};
constexpr ColorRGBA kTextMuted{126, 140, 156, 200};

ColorRGBA with_alpha(ColorRGBA c, uint8_t a) noexcept { return ColorRGBA{c.r, c.g, c.b, a}; }

bool same_rgb(ColorRGBA a, ColorRGBA b) noexcept {
    return a.r == b.r && a.g == b.g && a.b == b.b;
}

bool is_hex_char(char ch) noexcept {
    return (ch >= '0' && ch <= '9') || (ch >= 'a' && ch <= 'f') || (ch >= 'A' && ch <= 'F');
}

char to_upper_hex(char ch) noexcept {
    return (ch >= 'a' && ch <= 'f') ? static_cast<char>(ch - 'a' + 'A') : ch;
}

std::string read_default_clipboard() {
#if !defined(__EMSCRIPTEN__)
    char* text = SDL_GetClipboardText();
    std::string out = text != nullptr ? std::string(text) : std::string();
    if (text != nullptr) SDL_free(text);
    return out;
#else
    return {};
#endif
}

std::string sanitize_pasted_hex(const std::string& raw) {
    std::string out;
    out.reserve(7u);
    for (const char ch : raw) {
        if (ch == '#' && out.empty()) {
            out.push_back('#');
        } else if (is_hex_char(ch)) {
            if (out.empty()) out.push_back('#');
            if (out.size() < 7u) out.push_back(to_upper_hex(ch));
        }
    }
    return out;
}

}  // namespace

std::string MapSelect3D::format_color_hex_upper(ColorRGBA c) {
    static constexpr char kHex[] = "0123456789ABCDEF";
    std::string out(7u, '#');
    out[1] = kHex[(c.r >> 4u) & 0x0Fu];
    out[2] = kHex[c.r & 0x0Fu];
    out[3] = kHex[(c.g >> 4u) & 0x0Fu];
    out[4] = kHex[c.g & 0x0Fu];
    out[5] = kHex[(c.b >> 4u) & 0x0Fu];
    out[6] = kHex[c.b & 0x0Fu];
    return out;
}

std::string MapSelect3D::describe_active_swatch_label(uint8_t seat, const CustomTeamColors& custom) {
    const size_t idx = static_cast<size_t>(seat & 3u);
    if (!custom[idx].has_value()) {
        return std::string("Classic (") + kClassicNames[idx] + ")";
    }
    const ColorRGBA c = *custom[idx];
    for (const CustomColorSwatch& sw : kCustomColorSwatches) {
        if (same_rgb(c, sw.color)) return sw.name;
    }
    return team_colors::color_name(seat, custom);
}

std::string MapSelect3D::seat_short_badge(uint8_t seat, const CustomTeamColors& custom) {
    const size_t idx = static_cast<size_t>(seat & 3u);
    if (!custom[idx].has_value()) return kClassicShort[idx];
    const char* nm = team_colors::color_name(seat, custom);
    if (nm == nullptr || nm[0] == '\0') return kClassicShort[idx];
    if (std::strcmp(nm, "Black") == 0) return "K";
    return std::string(1u, static_cast<char>(std::toupper(static_cast<unsigned char>(nm[0]))));
}

std::string MapSelect3D::format_teams_summary_banner(uint8_t shown_teams, uint8_t active_mask,
                                                     const CustomTeamColors& custom) {
    unsigned active = 0u;
    for (uint8_t s = 0u; s < 4u; ++s) active += (active_mask >> s) & 1u;
    if (active < 3u) return "Need 3+ active seats for teams";
    if (shown_teams == 0u) return {};

    std::vector<uint8_t> t1;
    std::vector<uint8_t> t2;
    for (uint8_t s = 0u; s < 4u; ++s) {
        if (((active_mask >> s) & 1u) == 0u) continue;
        const uint8_t st = sim::seat_team_at(shown_teams, s);
        if (st == sim::kSeatTeam1) t1.push_back(s);
        else if (st == sim::kSeatTeam2) t2.push_back(s);
    }

    auto seat_label = [&](uint8_t s) -> std::string {
        return std::string(team_colors::color_name(s, custom));
    };
    auto pair_str = [&](const std::vector<uint8_t>& v) -> std::string {
        return seat_label(v[0]) + " + " + seat_label(v[1]);
    };

    if (t1.size() == 2u && t2.size() == 2u) {
        return "2v2 active: Team 1 (" + pair_str(t1) + ") vs Team 2 (" + pair_str(t2) + ")";
    }
    if (t1.size() == 2u || t2.size() == 2u) {
        const std::vector<uint8_t>& p = (t1.size() == 2u) ? t1 : t2;
        const std::string tname = (t1.size() == 2u) ? "Team 1" : "Team 2";
        std::vector<uint8_t> solos;
        for (uint8_t s = 0u; s < 4u; ++s) {
            if (((active_mask >> s) & 1u) != 0u && s != p[0] && s != p[1]) solos.push_back(s);
        }
        std::string out = (solos.size() >= 2u ? "2v1v1 active: " : "2v1 active: ") +
                          tname + " (" + pair_str(p) + ")";
        for (const uint8_t s : solos) out += " vs " + seat_label(s);
        return out;
    }
    if (t1.size() == 1u) return "Pick 1 more for Team 1 (or plays FFA)";
    if (t2.size() == 1u) return "Pick 1 more for Team 2 (or plays FFA)";
    return {};
}

void MapSelect3D::draw_lock_icon(IRenderer& renderer, int32_t x, int32_t y, ColorRGBA color) {
    // 7x8 crisp pixel padlock (shackle + body + keyhole).
    renderer.fill_rect(x + 2, y, 3, 1, color);
    renderer.fill_rect(x + 1, y + 1, 1, 2, color);
    renderer.fill_rect(x + 5, y + 1, 1, 2, color);
    renderer.fill_rect(x, y + 3, 7, 5, color);
    renderer.fill_rect(x + 3, y + 5, 1, 2, ColorRGBA{12, 16, 22, 235});
}

void MapSelect3D::draw_palette_button(IRenderer& renderer, const LayoutRect& r, uint8_t seat,
                                      const CustomTeamColors& custom, bool active, bool hovered, bool pressed) {
    if (r.w <= 4 || r.h <= 4) return;
    const size_t idx = static_cast<size_t>(seat & 3u);
    const bool has_custom = custom[idx].has_value();
    const ColorRGBA seat_accent = team_colors::accent(seat, custom);

    ColorRGBA bg = ColorRGBA{18, 25, 34, 226};
    ColorRGBA bd = has_custom ? with_alpha(seat_accent, 210) : ColorRGBA{140, 158, 178, 86};
    if (pressed) {
        bg = ColorRGBA{11, 16, 22, 245};
        bd = kGold;
    } else if (active) {
        bg = ColorRGBA{38, 32, 18, 238};
        bd = kGold;
    } else if (hovered) {
        bg = ColorRGBA{28, 38, 50, 238};
        bd = with_alpha(kGold, 210);
    }
    if (active) {
        renderer.fill_rect(r.x - 1, r.y - 1, r.w + 2, r.h + 2, with_alpha(kGold, 72));
    }
    renderer.fill_rect(r.x, r.y, r.w, r.h, bg);
    renderer.draw_rect(r.x, r.y, r.w, r.h, bd);

    // Compact painter's palette disc + 4 color dabs centered in the button.
    const int32_t cx = r.x + r.w / 2;
    const int32_t cy = r.y + r.h / 2 + (pressed ? 1 : 0);
    const ColorRGBA disc = (active || hovered) ? ColorRGBA{214, 224, 236, 240} : ColorRGBA{176, 188, 204, 220};
    renderer.fill_rect(cx - 5, cy - 4, 10, 8, disc);
    renderer.fill_rect(cx - 6, cy - 2, 12, 5, disc);
    renderer.fill_rect(cx - 3, cy - 5, 7, 1, disc);
    renderer.fill_rect(cx - 3, cy + 4, 6, 1, disc);
    // Thumb cutout on lower right.
    renderer.fill_rect(cx + 2, cy + 1, 2, 2, bg);
    // Four tiny vibrant pigment dabs (top-left uses seat's custom color when active).
    renderer.fill_rect(cx - 4, cy - 2, 2, 2, has_custom ? seat_accent : ColorRGBA{56, 208, 118, 255});
    renderer.fill_rect(cx - 1, cy - 4, 2, 2, ColorRGBA{240, 188, 86, 255});
    renderer.fill_rect(cx + 2, cy - 3, 2, 2, ColorRGBA{236, 72, 153, 255});
    renderer.fill_rect(cx - 3, cy + 1, 2, 2, ColorRGBA{6, 182, 212, 255});
}

void MapSelect3D::set_custom_colors(const CustomTeamColors& colors) noexcept {
    custom_colors_ = colors;
    if (is_color_popover_open() && focus_ != Focus::ColorHex) {
        const size_t si = static_cast<size_t>(color_popover_seat_);
        color_hex_input_ = custom_colors_[si].has_value()
            ? format_color_hex_upper(*custom_colors_[si])
            : std::string(kClassicHexUpper[si]);
        color_hex_invalid_ = false;
    }
}

bool MapSelect3D::can_edit_custom_colors() const noexcept {
    return !locked_ && !lobby_meta_.starting && (!room_.networked || room_.is_host || room_.leader);
}

void MapSelect3D::close_color_popover() noexcept {
    color_popover_seat_ = -1;
    color_hex_select_all_ = false;
    color_hex_invalid_ = false;
    if (focus_ == Focus::ColorHex) focus_ = Focus::None;
}

void MapSelect3D::open_color_popover(uint8_t seat) {
    if (seat >= 4u || !can_edit_custom_colors()) return;
    lighting_menu_open_ = false;
    color_popover_seat_ = static_cast<int32_t>(seat);
    color_hex_input_ = custom_colors_[seat].has_value()
        ? format_color_hex_upper(*custom_colors_[seat])
        : std::string(kClassicHexUpper[seat]);
    color_hex_select_all_ = false;
    color_hex_invalid_ = false;
    if (focus_ != Focus::ColorHex) focus_ = Focus::None;
}

ColorPopoverLayout MapSelect3D::compute_color_popover_layout(const MapSelect3DLayout& lay, uint8_t seat) const noexcept {
    ColorPopoverLayout pop{};
    const size_t si = static_cast<size_t>(seat & 3u);
    const int32_t pop_w = 216;
    const int32_t pop_h = 204;

    int32_t px = lay.right_card.x - pop_w - 8;
    if (px < 12) px = std::max(12, lay.canvas.w - pop_w - 12);
    const int32_t min_y = lay.header_bar.bottom() + 6;
    const int32_t max_y = std::max(min_y, lay.canvas.h - pop_h - 12);
    const int32_t py = std::clamp(lay.seat_rows[si].y - 6, min_y, max_y);

    pop.card = LayoutRect{px, py, pop_w, pop_h};
    pop.btn_close = LayoutRect{pop.card.right() - 26, py + 8, 18, 18};

    const int32_t sw_w = 42;
    const int32_t sw_h = 24;
    const int32_t sw_gap = 6;
    const int32_t grid_w = 4 * sw_w + 3 * sw_gap;
    const int32_t grid_x = px + (pop_w - grid_w) / 2;
    const int32_t grid_y = py + 48;
    for (int i = 0; i < 8; ++i) {
        const int col = i % 4;
        const int row = i / 4;
        pop.swatches[static_cast<size_t>(i)] = LayoutRect{
            grid_x + col * (sw_w + sw_gap),
            grid_y + row * (sw_h + sw_gap),
            sw_w,
            sw_h,
        };
    }

    const int32_t hex_y = py + 130;
    pop.preview_swatch = LayoutRect{grid_x, hex_y, 24, 24};
    pop.hex_input = LayoutRect{pop.preview_swatch.right() + 6, hex_y, grid_w - 30, 24};
    pop.btn_reset = LayoutRect{grid_x, py + 169, grid_w, 26};
    return pop;
}

MapSelect3D::HitTarget MapSelect3D::hit_test_color_popover(int32_t x, int32_t y,
                                                           const MapSelect3DLayout& lay) const noexcept {
    if (!is_color_popover_open()) return HitTarget{};
    const ColorPopoverLayout pop = compute_color_popover_layout(lay, static_cast<uint8_t>(color_popover_seat_));
    if (pop.btn_close.contains(x, y)) return HitTarget{HitKind::PopoverClose, -1, -1};
    for (int i = 0; i < 8; ++i) {
        if (pop.swatches[static_cast<size_t>(i)].contains(x, y)) {
            return HitTarget{HitKind::PopoverSwatch, -1, i};
        }
    }
    if (pop.hex_input.contains(x, y)) return HitTarget{HitKind::PopoverHexInput, -1, -1};
    if (pop.btn_reset.contains(x, y)) return HitTarget{HitKind::PopoverReset, -1, -1};
    if (pop.card.contains(x, y)) return HitTarget{HitKind::PopoverBody, -1, -1};
    return HitTarget{};
}

bool MapSelect3D::apply_popover_hex_text(bool strict_commit, bool& changed_out) {
    changed_out = false;
    if (!is_color_popover_open()) return false;
    ColorRGBA parsed{};
    if (!team_colors::detail::parse_hex_rgb(color_hex_input_, parsed)) {
        if (strict_commit) color_hex_invalid_ = true;
        return false;
    }
    color_hex_invalid_ = false;
    const size_t si = static_cast<size_t>(color_popover_seat_);
    if (!custom_colors_[si].has_value() || !same_rgb(*custom_colors_[si], parsed)) {
        custom_colors_[si] = parsed;
        changed_out = true;
    }
    if (strict_commit) {
        color_hex_input_ = format_color_hex_upper(parsed);
    }
    return true;
}

bool MapSelect3D::handle_color_popover_mouse_down(int32_t x, int32_t y, const MapSelect3DLayout& lay) {
    if (!is_color_popover_open()) return false;
    const HitTarget pop_hit = hit_test_color_popover(x, y, lay);
    if (pop_hit.kind != HitKind::None) {
        hovered_ = pop_hit;
        pressed_ = pop_hit;
        if (pop_hit.kind == HitKind::PopoverHexInput) {
            const bool already_focused = (focus_ == Focus::ColorHex);
            focus_ = Focus::ColorHex;
            color_hex_select_all_ = !already_focused;
        } else {
            focus_ = Focus::None;
            color_hex_select_all_ = false;
        }
        return true;
    }
    // Clicking any seat's palette button lets on_mouse_up toggle closed or switch directly to that seat.
    if (can_edit_custom_colors()) {
        for (int i = 0; i < 4; ++i) {
            if (lay.seat_palette_btns[static_cast<size_t>(i)].contains(x, y)) {
                hovered_ = HitTarget{HitKind::SeatPaletteBtn, i, -1};
                pressed_ = hovered_;
                focus_ = Focus::None;
                color_hex_select_all_ = false;
                return true;
            }
        }
    }
    // Click outside dismisses the popover and swallows that click cleanly.
    close_color_popover();
    pressed_ = HitTarget{};
    hovered_ = hit_test(x, y, lay);
    return true;
}

bool MapSelect3D::handle_color_popover_mouse_up(const HitTarget& now, MapSelect3DAction& out_act) {
    if (now.kind == HitKind::SeatPaletteBtn) {
        if (!can_edit_custom_colors() || now.row_index < 0 || now.row_index >= 4) return true;
        if (color_popover_seat_ == now.row_index) {
            close_color_popover();
        } else {
            open_color_popover(static_cast<uint8_t>(now.row_index));
        }
        return true;
    }
    if (!is_color_popover_open()) return false;
    const uint8_t seat = static_cast<uint8_t>(color_popover_seat_);
    switch (now.kind) {
        case HitKind::PopoverClose:
            close_color_popover();
            return true;
        case HitKind::PopoverSwatch:
            if (now.sub_index >= 0 && now.sub_index < 8) {
                const CustomColorSwatch& sw = kCustomColorSwatches[static_cast<size_t>(now.sub_index)];
                custom_colors_[seat] = sw.color;
                color_hex_input_ = sw.hex;
                color_hex_select_all_ = false;
                color_hex_invalid_ = false;
                custom_colors_dirty_ = false;
                out_act.kind = MapSelect3DActionKind::CustomColorsChanged;
                out_act.seat = seat;
                out_act.text = sw.hex;
            }
            return true;
        case HitKind::PopoverReset: {
            const bool had_override = custom_colors_[seat].has_value();
            custom_colors_[seat].reset();
            custom_colors_dirty_ = false;
            close_color_popover();
            if (had_override) {
                out_act.kind = MapSelect3DActionKind::CustomColorsChanged;
                out_act.seat = seat;
            }
            return true;
        }
        case HitKind::PopoverHexInput:
        case HitKind::PopoverBody:
            return true;
        default:
            return false;
    }
}

bool MapSelect3D::handle_color_popover_key(SDL_Keycode key, uint16_t modifiers, bool repeat,
                                           MapSelect3DAction& out_act) {
    if (!is_color_popover_open()) return false;
    const bool accel = (modifiers & (KMOD_CTRL | KMOD_GUI)) != 0;
    if (!repeat && key == SDLK_ESCAPE) {
        close_color_popover();
        return true;
    }
    if (focus_ != Focus::ColorHex) return false;

    const uint8_t seat = static_cast<uint8_t>(color_popover_seat_);
    if (accel && key == SDLK_a) {
        color_hex_select_all_ = true;
        return true;
    }
    if (accel && key == SDLK_v) {
        const std::string clip = clipboard_get_ ? clipboard_get_() : read_default_clipboard();
        const std::string clean = sanitize_pasted_hex(clip);
        if (!clean.empty()) {
            color_hex_input_ = clean;
            color_hex_select_all_ = false;
            bool changed = false;
            const bool valid = apply_popover_hex_text(true, changed);
            color_hex_invalid_ = !valid;
            if (valid && changed) {
                custom_colors_dirty_ = false;
                out_act.kind = MapSelect3DActionKind::CustomColorsChanged;
                out_act.seat = seat;
                out_act.text = color_hex_input_;
            }
        }
        return true;
    }
    if (key == SDLK_BACKSPACE) {
        if (accel || color_hex_select_all_) {
            color_hex_input_ = "#";
            color_hex_select_all_ = false;
        } else if (!color_hex_input_.empty()) {
            color_hex_input_.pop_back();
        }
        ColorRGBA probe{};
        color_hex_invalid_ = !color_hex_input_.empty() && color_hex_input_ != "#" &&
                             !team_colors::detail::parse_hex_rgb(color_hex_input_, probe);
        return true;
    }
    if (!repeat && (key == SDLK_RETURN || key == SDLK_KP_ENTER)) {
        color_hex_select_all_ = false;
        bool changed = false;
        if (apply_popover_hex_text(true, changed)) {
            focus_ = Focus::None;
            if (changed || custom_colors_dirty_) {
                custom_colors_dirty_ = false;
                out_act.kind = MapSelect3DActionKind::CustomColorsChanged;
                out_act.seat = seat;
                out_act.text = color_hex_input_;
            }
        }
        return true;
    }
    return true;
}

bool MapSelect3D::handle_color_popover_text(const std::string& text) {
    if (!is_color_popover_open() || focus_ != Focus::ColorHex) return false;
    bool mutated = false;
    for (const char ch : text) {
        if (ch == '#') {
            if (color_hex_select_all_ || color_hex_input_.empty()) {
                color_hex_input_ = "#";
                color_hex_select_all_ = false;
                mutated = true;
            }
            continue;
        }
        if (!is_hex_char(ch)) continue;
        if (color_hex_select_all_) {
            color_hex_input_ = "#";
            color_hex_select_all_ = false;
        }
        const size_t max_len = (!color_hex_input_.empty() && color_hex_input_[0] == '#') ? 7u : 6u;
        if (color_hex_input_.size() < max_len) {
            color_hex_input_.push_back(to_upper_hex(ch));
            mutated = true;
        }
    }
    if (mutated) {
        bool changed = false;
        if (apply_popover_hex_text(false, changed)) {
            if (changed) custom_colors_dirty_ = true;
            color_hex_invalid_ = false;
        } else {
            color_hex_invalid_ = false;  // still mid-typing; only flag invalid on Enter or bad length
        }
    }
    return true;
}

void MapSelect3D::render_color_popover(IRenderer& renderer, const MapSelect3DLayout& lay, bool caret_on) const {
    if (!is_color_popover_open() || !can_edit_custom_colors()) return;
    const uint8_t seat = static_cast<uint8_t>(color_popover_seat_);
    const ColorPopoverLayout pop = compute_color_popover_layout(lay, seat);

    // Subtle connector line anchoring the popover to the open seat's row.
    const int32_t link_y = lay.seat_rows[seat].y + lay.seat_rows[seat].h / 2;
    if (link_y >= pop.card.y + 8 && link_y <= pop.card.bottom() - 8 && lay.right_card.x > pop.card.right()) {
        renderer.fill_rect(pop.card.right(), link_y, lay.right_card.x - pop.card.right(), 1, with_alpha(kGold, 165));
    }

    // Drop shadow + dark-glass gold-framed popover card.
    renderer.fill_rect(pop.card.x - 3, pop.card.y - 3, pop.card.w + 6, pop.card.h + 6, ColorRGBA{3, 5, 8, 170});
    renderer.fill_rect(pop.card.x - 1, pop.card.y - 1, pop.card.w + 2, pop.card.h + 2, with_alpha(kGold, 56));
    renderer.fill_rect(pop.card.x, pop.card.y, pop.card.w, pop.card.h, ColorRGBA{12, 17, 23, 246});
    renderer.draw_rect(pop.card.x, pop.card.y, pop.card.w, pop.card.h, with_alpha(kGold, 185));
    renderer.fill_rect(pop.card.x + 1, pop.card.y + 1, pop.card.w - 2, 1, ColorRGBA{255, 255, 255, 36});

    // Title: "<ClassicName> Colony Color" + close button [x].
    const std::string title = std::string(kClassicNames[seat]) + " Colony Color";
    const int32_t title_max_w = std::max(40, pop.btn_close.x - (pop.card.x + 16));
    renderer.draw_text_squeezed(title, pop.card.x + 12, pop.card.y + 10, kTextPrimary, FontSize::Px12, title_max_w);

    const bool close_hov = (hovered_.kind == HitKind::PopoverClose);
    const bool close_prs = (pressed_.kind == HitKind::PopoverClose);
    renderer.fill_rect(pop.btn_close.x, pop.btn_close.y, pop.btn_close.w, pop.btn_close.h,
                       close_prs ? ColorRGBA{12, 17, 22, 245} : (close_hov ? ColorRGBA{46, 28, 32, 238} : ColorRGBA{20, 28, 36, 220}));
    renderer.draw_rect(pop.btn_close.x, pop.btn_close.y, pop.btn_close.w, pop.btn_close.h,
                       close_hov ? ColorRGBA{236, 108, 108, 225} : ColorRGBA{140, 158, 178, 86});
    const int32_t xw = renderer.get_text_width("\xC3\x97", FontSize::Px12);
    renderer.draw_text("\xC3\x97", pop.btn_close.x + (pop.btn_close.w - xw) / 2,
                       pop.btn_close.y + (pop.btn_close.h - font_cell_height(FontSize::Px12)) / 2,
                       close_hov ? ColorRGBA{255, 220, 220, 255} : kTextSecondary, FontSize::Px12);

    // Subtitle: "Colony Palette"
    renderer.draw_text("Colony Palette", pop.swatches[0].x, pop.card.y + 32, kTextMuted, FontSize::Px10);

    // 2x4 grid of the exact Ants & Uncles CUSTOM_COLOR_SWATCHES.
    const std::optional<ColorRGBA>& cur = custom_colors_[seat];
    for (size_t i = 0u; i < 8u; ++i) {
        const LayoutRect& sr = pop.swatches[i];
        const CustomColorSwatch& sw = kCustomColorSwatches[i];
        const bool is_sel = cur.has_value() && same_rgb(*cur, sw.color);
        const bool is_hov = (hovered_.kind == HitKind::PopoverSwatch && hovered_.sub_index == static_cast<int32_t>(i));
        const bool is_prs = (pressed_.kind == HitKind::PopoverSwatch && pressed_.sub_index == static_cast<int32_t>(i));
        if (is_sel) {
            renderer.fill_rect(sr.x - 2, sr.y - 2, sr.w + 4, sr.h + 4, with_alpha(kGold, 110));
        }
        renderer.fill_rect(sr.x, sr.y, sr.w, sr.h, sw.color);
        renderer.fill_rect(sr.x + 2, sr.y + 2, sr.w - 4, 2, ColorRGBA{255, 255, 255, 58});
        const ColorRGBA bd = is_sel ? kGold
                           : (is_prs ? ColorRGBA{255, 255, 255, 255}
                           : (is_hov ? ColorRGBA{255, 244, 210, 240} : ColorRGBA{255, 255, 255, 52}));
        renderer.draw_rect(sr.x, sr.y, sr.w, sr.h, bd);
        if (is_sel) {
            HubChatPanel3D::draw_checkmark_icon(renderer, sr.x + (sr.w - 9) / 2, sr.y + (sr.h - 8) / 2,
                                                ColorRGBA{255, 255, 255, 255});
        }
    }

    // Active color label ("Active: Royal Purple" or "Active: Classic (Green)").
    const int32_t act_y = pop.card.y + 110;
    const std::string prefix = "Active: ";
    renderer.draw_text(prefix, pop.swatches[0].x, act_y, kTextMuted, FontSize::Px10);
    const int32_t pre_w = renderer.get_text_width(prefix, FontSize::Px10);
    const std::string active_lbl = describe_active_swatch_label(seat, custom_colors_);
    const ColorRGBA lbl_col = cur.has_value() ? team_colors::accent(seat, custom_colors_) : kTextSecondary;
    renderer.draw_text_squeezed(active_lbl, pop.swatches[0].x + pre_w, act_y, lbl_col, FontSize::Px10,
                                std::max(32, pop.card.right() - 14 - (pop.swatches[0].x + pre_w)));

    // Preview swatch + editable #RRGGBB hex text field.
    const ColorRGBA preview_col = cur.has_value() ? *cur : team_colors::accent(seat);
    renderer.fill_rect(pop.preview_swatch.x, pop.preview_swatch.y, pop.preview_swatch.w, pop.preview_swatch.h, preview_col);
    renderer.draw_rect(pop.preview_swatch.x, pop.preview_swatch.y, pop.preview_swatch.w, pop.preview_swatch.h,
                       ColorRGBA{255, 255, 255, 140});

    const bool hex_focused = (focus_ == Focus::ColorHex);
    const ColorRGBA hex_bd = color_hex_invalid_ ? ColorRGBA{234, 88, 92, 235}
                           : (hex_focused ? kEmeraldRim : ColorRGBA{140, 158, 178, 90});
    renderer.fill_rect(pop.hex_input.x, pop.hex_input.y, pop.hex_input.w, pop.hex_input.h, ColorRGBA{8, 12, 17, 240});
    renderer.draw_rect(pop.hex_input.x, pop.hex_input.y, pop.hex_input.w, pop.hex_input.h, hex_bd);

    const int32_t hex_tag_w = renderer.get_text_width("HEX", FontSize::Px10);
    const int32_t hex_tag_x = pop.hex_input.right() - hex_tag_w - 6;
    renderer.draw_text("HEX", hex_tag_x, pop.hex_input.y + (pop.hex_input.h - font_cell_height(FontSize::Px10)) / 2,
                       kTextMuted, FontSize::Px10);

    const int32_t hex_max_w = std::max(32, hex_tag_x - (pop.hex_input.x + 12));
    const int32_t hex_ty = pop.hex_input.y + (pop.hex_input.h - font_cell_height(FontSize::Px12)) / 2;
    if (hex_focused && color_hex_select_all_ && !color_hex_input_.empty()) {
        const int32_t sel_w = std::min(hex_max_w, renderer.get_text_width(color_hex_input_, FontSize::Px12) + 4);
        renderer.fill_rect(pop.hex_input.x + 6, pop.hex_input.y + 4, sel_w, pop.hex_input.h - 8, ColorRGBA{36, 128, 80, 130});
    }
    const std::string shown_hex = color_hex_input_ + ((hex_focused && !color_hex_select_all_ && caret_on) ? "|" : "");
    renderer.draw_text_squeezed(shown_hex, pop.hex_input.x + 8, hex_ty, kTextPrimary, FontSize::Px12, hex_max_w);

    // Divider + "Reset to <ClassicName>" button with classic colony dot.
    renderer.fill_rect(pop.btn_reset.x, pop.card.y + 161, pop.btn_reset.w, 1, ColorRGBA{148, 166, 186, 46});
    const bool rst_hov = (hovered_.kind == HitKind::PopoverReset);
    const bool rst_prs = (pressed_.kind == HitKind::PopoverReset);
    const ColorRGBA rst_bg = rst_prs ? ColorRGBA{11, 16, 22, 245}
                           : (rst_hov ? ColorRGBA{30, 42, 54, 238} : ColorRGBA{20, 28, 36, 224});
    const ColorRGBA rst_bd = rst_hov ? with_alpha(kEmeraldRim, 195) : ColorRGBA{140, 158, 178, 86};
    renderer.fill_rect(pop.btn_reset.x, pop.btn_reset.y, pop.btn_reset.w, pop.btn_reset.h, rst_bg);
    renderer.draw_rect(pop.btn_reset.x, pop.btn_reset.y, pop.btn_reset.w, pop.btn_reset.h, rst_bd);

    const std::string rst_lbl = std::string("Reset to ") + kClassicNames[seat];
    const int32_t rlw = std::min(pop.btn_reset.w - 24, renderer.get_text_width(rst_lbl, FontSize::Px12));
    const int32_t total_w = 12 + rlw;
    const int32_t rx = pop.btn_reset.x + (pop.btn_reset.w - total_w) / 2;
    const int32_t rcy = pop.btn_reset.y + pop.btn_reset.h / 2 + (rst_prs ? 1 : 0);
    const ColorRGBA classic_dot = team_colors::accent(seat);
    renderer.fill_rect(rx, rcy - 3, 6, 6, classic_dot);
    renderer.fill_rect(rx + 1, rcy - 4, 4, 8, classic_dot);
    renderer.draw_text_squeezed(rst_lbl, rx + 12,
                                pop.btn_reset.y + (pop.btn_reset.h - font_cell_height(FontSize::Px12)) / 2 + (rst_prs ? 1 : 0),
                                rst_hov ? ColorRGBA{255, 255, 255, 255} : kTextPrimary, FontSize::Px12, pop.btn_reset.w - 24);
}

}  // namespace ants::app::ui_3d
