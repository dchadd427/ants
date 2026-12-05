#include "ants_app/map_select_3d.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <string>
#include <vector>

#include "ants_app/text_layout.hpp"

namespace ants::app::ui_3d {

namespace {

using assets::ColorRGBA;

// Cohesive dark-glass + warm gold + emerald palette matching StartMenu3D and Hud3D.
constexpr ColorRGBA kGlassCard{14, 19, 24, 214};        // rgba(14, 19, 24, 0.84)
constexpr ColorRGBA kGlassDeep{9, 13, 18, 236};
constexpr ColorRGBA kGlassBorder{160, 178, 198, 72};
constexpr ColorRGBA kGlassTopGlint{255, 255, 255, 28};
constexpr ColorRGBA kGlassShadow{4, 7, 10, 176};
constexpr ColorRGBA kDivider{148, 166, 186, 46};

constexpr ColorRGBA kGold{240, 188, 86, 255};
constexpr ColorRGBA kEmeraldBase{22, 138, 74, 244};
constexpr ColorRGBA kEmeraldHover{32, 168, 92, 252};
constexpr ColorRGBA kEmeraldPress{16, 108, 58, 252};
constexpr ColorRGBA kEmeraldRim{112, 244, 168, 235};
constexpr ColorRGBA kEmeraldGlow{42, 214, 118, 74};
constexpr ColorRGBA kEmeraldRowFill{26, 152, 86, 68};

constexpr ColorRGBA kBtnIdle{20, 28, 36, 214};
constexpr ColorRGBA kBtnHover{32, 44, 56, 236};
constexpr ColorRGBA kBtnPress{11, 16, 22, 244};

constexpr ColorRGBA kTextPrimary{244, 247, 250, 255};
constexpr ColorRGBA kTextSecondary{182, 196, 210, 235};
constexpr ColorRGBA kTextMuted{126, 140, 156, 200};

constexpr std::array<ColorRGBA, 4> kTeamAccent = {{
    ColorRGBA{56, 208, 118, 255},   // Green
    ColorRGBA{234, 78, 86, 255},    // Red
    ColorRGBA{82, 152, 252, 255},   // Blue
    ColorRGBA{176, 184, 198, 255},  // Black
}};

constexpr std::array<ColorRGBA, 4> kTeamCore = {{
    ColorRGBA{44, 188, 102, 255},
    ColorRGBA{222, 62, 72, 255},
    ColorRGBA{66, 136, 244, 255},
    ColorRGBA{54, 60, 72, 255},
}};

constexpr std::array<const char*, 4> kSeatColorNames = {{"Green", "Red", "Blue", "Black"}};

ColorRGBA with_alpha(ColorRGBA c, uint8_t a) noexcept { return ColorRGBA{c.r, c.g, c.b, a}; }

ColorRGBA lerp_color(ColorRGBA a, ColorRGBA b, float t) noexcept {
    const float u = std::clamp(t, 0.0f, 1.0f);
    auto ch = [u](uint8_t x, uint8_t y) -> uint8_t {
        return static_cast<uint8_t>(std::clamp(static_cast<int32_t>(std::lround(x + (y - x) * u)), 0, 255));
    };
    return ColorRGBA{ch(a.r, b.r), ch(a.g, b.g), ch(a.b, b.b), ch(a.a, b.a)};
}

const char* seat_role_label(SeatChoice choice) noexcept {
    switch (choice) {
        case SeatChoice::Empty:  return "Off";
        case SeatChoice::Easy:   return "Bot · Easy";
        case SeatChoice::Medium: return "Bot · Medium";
        case SeatChoice::Hard:   return "Bot · Hard";
    }
    return "Off";
}

ColorRGBA seat_role_color(SeatChoice choice) noexcept {
    switch (choice) {
        case SeatChoice::Empty:  return kTextMuted;
        case SeatChoice::Easy:   return ColorRGBA{112, 232, 162, 255};
        case SeatChoice::Medium: return kGold;
        case SeatChoice::Hard:   return ColorRGBA{244, 118, 108, 255};
    }
    return kTextMuted;
}

void draw_glass_card(IRenderer& renderer, const LayoutRect& r, ColorRGBA fill = kGlassCard, ColorRGBA border = kGlassBorder) {
    if (r.w <= 2 || r.h <= 2) return;
    renderer.fill_rect(r.x - 1, r.y - 1, r.w + 2, r.h + 2, kGlassShadow);
    renderer.fill_rect(r.x + 1, r.bottom(), r.w - 2, 2, ColorRGBA{3, 5, 8, 124});
    renderer.fill_rect(r.x, r.y, r.w, r.h, fill);
    renderer.draw_rect(r.x, r.y, r.w, r.h, border);
    if (r.w > 4) renderer.fill_rect(r.x + 1, r.y + 1, r.w - 2, 1, kGlassTopGlint);
}

void draw_pill_btn(IRenderer& renderer, const LayoutRect& r, const std::string& label,
                   bool active, bool hovered, bool pressed, bool enabled = true,
                   ColorRGBA accent = kEmeraldRim, FontSize font = FontSize::Px12) {
    if (r.w <= 2 || r.h <= 2) return;
    ColorRGBA bg = kBtnIdle;
    ColorRGBA bd = kGlassBorder;
    ColorRGBA tc = kTextPrimary;
    if (!enabled) {
        bg = ColorRGBA{14, 19, 24, 148};
        bd = ColorRGBA{110, 124, 140, 42};
        tc = kTextMuted;
    } else if (pressed) {
        bg = kBtnPress;
        bd = accent;
        tc = accent;
    } else if (active) {
        bg = ColorRGBA{22, 68, 46, 220};
        bd = accent;
        tc = ColorRGBA{255, 255, 255, 255};
    } else if (hovered) {
        bg = kBtnHover;
        bd = with_alpha(accent, 190);
        tc = ColorRGBA{255, 255, 255, 255};
    }
    renderer.fill_rect(r.x, r.y, r.w, r.h, bg);
    renderer.draw_rect(r.x, r.y, r.w, r.h, bd);
    if (enabled && !pressed && r.w > 4) {
        renderer.fill_rect(r.x + 1, r.y + 1, r.w - 2, 1, ColorRGBA{255, 255, 255, hovered ? uint8_t{36} : uint8_t{18}});
    }
    const int32_t max_w = std::max(6, r.w - 10);
    const int32_t tw = std::min(max_w, renderer.get_text_width(label, font));
    const int32_t tx = r.x + (r.w - tw) / 2;
    const int32_t ty = r.y + (r.h - font_cell_height(font)) / 2 + (pressed ? 1 : 0);
    renderer.draw_text_squeezed(label, tx, ty, tc, font, max_w);
}

void draw_team_dot(IRenderer& renderer, int32_t cx, int32_t cy, uint8_t team, bool dimmed) {
    const size_t t = static_cast<size_t>(team & 3u);
    const ColorRGBA rim = dimmed ? ColorRGBA{76, 84, 96, 150} : kTeamAccent[t];
    const ColorRGBA core = dimmed ? ColorRGBA{42, 48, 56, 150} : kTeamCore[t];
    renderer.fill_rect(cx - 3, cy - 4, 6, 8, ColorRGBA{4, 7, 10, 220});
    renderer.fill_rect(cx - 4, cy - 3, 8, 6, ColorRGBA{4, 7, 10, 220});
    renderer.fill_rect(cx - 2, cy - 3, 4, 6, rim);
    renderer.fill_rect(cx - 3, cy - 2, 6, 4, rim);
    renderer.fill_rect(cx - 2, cy - 2, 4, 4, core);
    if (!dimmed) renderer.fill_rect(cx - 1, cy - 2, (t == 3u) ? 1 : 2, 1, ColorRGBA{255, 255, 255, 160});
}

void draw_color_picker_dot(IRenderer& renderer, const LayoutRect& r, uint8_t color_idx,
                           bool is_current, bool hovered, bool pressed, bool enabled) {
    const size_t t = static_cast<size_t>(color_idx & 3u);
    const int32_t cx = r.x + r.w / 2;
    const int32_t cy = r.y + r.h / 2;

    if (!enabled && !is_current) {
        renderer.fill_rect(cx - 3, cy - 4, 6, 8, ColorRGBA{6, 9, 13, 180});
        renderer.fill_rect(cx - 4, cy - 3, 8, 6, ColorRGBA{6, 9, 13, 180});
        renderer.fill_rect(cx - 2, cy - 3, 4, 6, ColorRGBA{68, 76, 86, 130});
        renderer.fill_rect(cx - 3, cy - 2, 6, 4, ColorRGBA{68, 76, 86, 130});
        renderer.fill_rect(cx - 2, cy - 2, 4, 4, ColorRGBA{36, 42, 50, 140});
        return;
    }

    if (is_current) {
        renderer.fill_rect(cx - 7, cy - 8, 14, 16, with_alpha(kGold, 120));
        renderer.fill_rect(cx - 8, cy - 7, 16, 14, with_alpha(kGold, 120));
        renderer.fill_rect(cx - 6, cy - 7, 12, 14, ColorRGBA{255, 250, 232, 255});
        renderer.fill_rect(cx - 7, cy - 6, 14, 12, ColorRGBA{255, 250, 232, 255});
        renderer.fill_rect(cx - 5, cy - 6, 10, 12, ColorRGBA{7, 11, 16, 245});
        renderer.fill_rect(cx - 6, cy - 5, 12, 10, ColorRGBA{7, 11, 16, 245});
    } else if (hovered || pressed) {
        const ColorRGBA ring = pressed ? kGold : ColorRGBA{255, 242, 194, 248};
        renderer.fill_rect(cx - 6, cy - 7, 12, 14, ring);
        renderer.fill_rect(cx - 7, cy - 6, 14, 12, ring);
        renderer.fill_rect(cx - 5, cy - 6, 10, 12, ColorRGBA{7, 11, 16, 245});
        renderer.fill_rect(cx - 6, cy - 5, 12, 10, ColorRGBA{7, 11, 16, 245});
    } else {
        renderer.fill_rect(cx - 5, cy - 6, 10, 12, ColorRGBA{4, 7, 10, 225});
        renderer.fill_rect(cx - 6, cy - 5, 12, 10, ColorRGBA{4, 7, 10, 225});
    }

    const ColorRGBA rim = (is_current || hovered || pressed) ? kTeamAccent[t] : with_alpha(kTeamAccent[t], 220);
    const ColorRGBA core = (is_current || hovered || pressed) ? kTeamCore[t] : with_alpha(kTeamCore[t], 225);
    renderer.fill_rect(cx - 4, cy - 5, 8, 10, rim);
    renderer.fill_rect(cx - 5, cy - 4, 10, 8, rim);
    renderer.fill_rect(cx - 3, cy - 4, 6, 8, core);
    renderer.fill_rect(cx - 4, cy - 3, 8, 6, core);
    renderer.fill_rect(cx - 2, cy - 3, (t == 3u) ? 1 : 2, 1, ColorRGBA{255, 255, 255, (is_current || hovered) ? uint8_t{205} : uint8_t{135}});
    if (is_current || hovered) {
        renderer.fill_rect(cx - 3, cy - 2, 1, 1, ColorRGBA{255, 255, 255, 160});
    }
    if (is_current) {
        renderer.fill_rect(cx - 1, cy - 1, 2, 2, ColorRGBA{255, 255, 255, 238});
    }
}

void draw_emerald_start_btn(IRenderer& renderer, const LayoutRect& r, const std::string& label,
                            float glow, bool pressed, bool enabled, float pulse) {
    if (r.w <= 2 || r.h <= 2) return;
    if (!enabled) {
        renderer.fill_rect(r.x, r.y, r.w, r.h, ColorRGBA{22, 30, 36, 190});
        renderer.draw_rect(r.x, r.y, r.w, r.h, ColorRGBA{110, 124, 140, 64});
        const int32_t max_w = std::max(8, r.w - 16);
        const int32_t tw = std::min(max_w, renderer.get_text_width(label, FontSize::Px14));
        renderer.draw_text_squeezed(label, r.x + (r.w - tw) / 2, r.y + (r.h - font_cell_height(FontSize::Px14)) / 2,
                                    kTextMuted, FontSize::Px14, max_w);
        return;
    }
    const float halo = std::clamp(0.45f + 0.55f * glow + 0.14f * pulse, 0.0f, 1.0f);
    renderer.fill_rect(r.x - 3, r.y - 3, r.w + 6, r.h + 6, with_alpha(kEmeraldGlow, static_cast<uint8_t>(std::lround(44.0f * halo))));
    renderer.fill_rect(r.x - 1, r.y - 1, r.w + 2, r.h + 2, with_alpha(kEmeraldRim, static_cast<uint8_t>(std::lround(96.0f * halo))));

    const ColorRGBA bg = pressed ? kEmeraldPress : lerp_color(kEmeraldBase, kEmeraldHover, glow);
    renderer.fill_rect(r.x, r.y, r.w, r.h, bg);
    if (!pressed && r.h > 8) {
        renderer.fill_rect(r.x + 1, r.y + 1, r.w - 2, r.h / 2 - 1, ColorRGBA{164, 255, 202, static_cast<uint8_t>(std::lround(26.0f + 22.0f * glow))});
    }
    renderer.draw_rect(r.x, r.y, r.w, r.h, pressed ? kEmeraldRim : lerp_color(ColorRGBA{84, 226, 148, 224}, kEmeraldRim, glow));
    renderer.fill_rect(r.x + 1, r.y + 1, r.w - 2, 1, ColorRGBA{218, 255, 232, pressed ? uint8_t{45} : uint8_t{110}});

    const int32_t max_w = std::max(8, r.w - 16);
    const int32_t tw = std::min(max_w, renderer.get_text_width(label, FontSize::Px18));
    const int32_t tx = r.x + (r.w - tw) / 2;
    const int32_t ty = r.y + (r.h - font_cell_height(FontSize::Px18)) / 2 + (pressed ? 1 : 0);
    renderer.draw_text_squeezed(label, tx + 1, ty + 1, ColorRGBA{6, 36, 18, 200}, FontSize::Px18, max_w);
    renderer.draw_text_squeezed(label, tx, ty, ColorRGBA{255, 255, 255, 255}, FontSize::Px18, max_w);
}

}  // namespace

void MapSelect3D::render(IRenderer& renderer, const assets::AssetArchive& archive, int32_t canvas_w, int32_t canvas_h,
                         bool has_live_backdrop) {
    if (canvas_w <= 0 || canvas_h <= 0) return;

    // 1. Live 3D perspective fly-over world gently breathes behind a dark glass vignette (fallback fill in unit tests).
    if (!has_live_backdrop) {
        renderer.fill_rect(0, 0, canvas_w, canvas_h, ColorRGBA{10, 18, 16, 255});
    }
    renderer.fill_rect(0, 0, canvas_w, canvas_h, ColorRGBA{6, 10, 14, has_live_backdrop ? uint8_t{146} : uint8_t{158}});

    const MapSelect3DLayout lay = MapSelect3DLayout::compute(canvas_w, canvas_h);
    last_list_h_ = lay.map_list.h;
    last_row_h_ = lay.map_row_h;
    clamp_scroll(lay.map_list.h, lay.map_row_h);

    const int32_t slide_dx = transition_.slide_offset_px();
    const int32_t panel_alpha = transition_.alpha_u8();
    renderer.set_origin(slide_dx, 0);
    renderer.set_alpha_scale(panel_alpha);

    const bool caret_on = (static_cast<uint32_t>(clock_ms_) / 350u) % 2u == 0u;

    // 2. Top Header Bar: "MATCH SETUP" (gold) + breadcrumb + "Back" button top-right.
    draw_glass_card(renderer, lay.header_bar, kGlassCard, with_alpha(kGold, 96));
    const int32_t head_ty = lay.header_bar.y + (lay.header_bar.h - font_cell_height(FontSize::Px20)) / 2;
    renderer.draw_text("MATCH SETUP", lay.header_bar.x + 14, head_ty, kGold, FontSize::Px20);

    const std::string crumb = room_.networked
        ? (room_.is_host ? "Room Lobby · Host" : (room_.leader ? "Room Lobby · Leader" : "Room Lobby · Guest"))
        : "Single Player";
    const int32_t title_w = renderer.get_text_width("MATCH SETUP", FontSize::Px20);
    const int32_t crumb_x = lay.header_bar.x + 14 + title_w + 14;
    const int32_t crumb_w = std::min(190, renderer.get_text_width(crumb, FontSize::Px12) + 18);
    const LayoutRect crumb_pill{crumb_x, lay.header_bar.y + 9, crumb_w, 20};
    renderer.fill_rect(crumb_pill.x, crumb_pill.y, crumb_pill.w, crumb_pill.h, ColorRGBA{22, 34, 44, 210});
    renderer.draw_rect(crumb_pill.x, crumb_pill.y, crumb_pill.w, crumb_pill.h, ColorRGBA{160, 178, 198, 72});
    renderer.draw_text_squeezed(crumb, crumb_pill.x + 9, crumb_pill.y + 4, kTextSecondary, FontSize::Px12, crumb_pill.w - 14);

    draw_pill_btn(renderer, lay.btn_back, "Back", false,
                  hovered_.kind == HitKind::Back, pressed_.kind == HitKind::Back,
                  true, kGold, FontSize::Px12);

    // 3. Left Column: Map Browser Card (Original | Community | Extended, Search, Scrollable List)
    draw_glass_card(renderer, lay.left_card);
    static constexpr std::array<const char*, 3> kTabLabels = {{"Original", "Community", "Extended"}};
    for (int i = 0; i < 3; ++i) {
        const MapCategory cat = static_cast<MapCategory>(i);
        const bool is_active = (category_ == cat);
        const HitKind hk = static_cast<HitKind>(static_cast<uint8_t>(HitKind::Tab0) + i);
        const LayoutRect& tr = lay.tab_rects[static_cast<size_t>(i)];
        draw_pill_btn(renderer, tr, kTabLabels[static_cast<size_t>(i)], is_active,
                      hovered_.kind == hk, pressed_.kind == hk, true, kEmeraldRim, FontSize::Px12);
        if (is_active) {
            renderer.fill_rect(tr.x + 2, tr.bottom() - 2, tr.w - 4, 2, kEmeraldRim);
        }
    }

    // Live Search box
    renderer.fill_rect(lay.search_box.x, lay.search_box.y, lay.search_box.w, lay.search_box.h, kGlassDeep);
    renderer.draw_rect(lay.search_box.x, lay.search_box.y, lay.search_box.w, lay.search_box.h,
                       focus_ == Focus::Search ? kEmeraldRim : kGlassBorder);
    const int32_t search_ty = lay.search_box.y + (lay.search_box.h - font_cell_height(FontSize::Px12)) / 2;
    const int32_t search_max_w = std::max(16, lay.search_box.w - (search_query_.empty() ? 16 : 32));
    if (search_query_.empty() && focus_ != Focus::Search) {
        renderer.draw_text_squeezed("Search maps...", lay.search_box.x + 8, search_ty, kTextMuted, FontSize::Px12, search_max_w);
    } else {
        const std::string shown = search_query_ + ((focus_ == Focus::Search && caret_on) ? "|" : "");
        renderer.draw_text_squeezed(shown, lay.search_box.x + 8, search_ty, kTextPrimary, FontSize::Px12, search_max_w);
    }
    if (!search_query_.empty()) {
        draw_pill_btn(renderer, lay.search_clear, "x", false,
                      hovered_.kind == HitKind::SearchClear, pressed_.kind == HitKind::SearchClear,
                      true, kGold, FontSize::Px10);
    }

    // Scrollable Map List
    renderer.fill_rect(lay.map_list.x, lay.map_list.y, lay.map_list.w, lay.map_list.h, ColorRGBA{8, 12, 16, 172});
    renderer.draw_rect(lay.map_list.x, lay.map_list.y, lay.map_list.w, lay.map_list.h, ColorRGBA{140, 158, 178, 44});
    renderer.set_clip_rect(lay.map_list.x + 1, lay.map_list.y + 1, std::max(1, lay.map_list.w - 2), std::max(1, lay.map_list.h - 2));

    const auto& cat_list = entries_for(category_);
    if (filtered_indices_.empty()) {
        const std::string empty_msg = (category_ == MapCategory::Extended && search_query_.empty())
            ? "No Extended maps in folder"
            : "No matching maps";
        renderer.draw_text_squeezed(empty_msg, lay.map_list.x + 10, lay.map_list.y + 14, kTextMuted, FontSize::Px12, lay.map_list.w - 20);
    } else {
        const int32_t first_row = std::max(0, scroll_px_ / lay.map_row_h);
        const int32_t vis_rows = (lay.map_list.h / lay.map_row_h) + 2;
        const int32_t last_row = std::min(static_cast<int32_t>(filtered_indices_.size()), first_row + vis_rows);

        for (int32_t idx = first_row; idx < last_row; ++idx) {
            const MapCatalogEntry& entry = cat_list[filtered_indices_[static_cast<size_t>(idx)]];
            const int32_t ry = lay.map_list.y + idx * lay.map_row_h - scroll_px_;
            const LayoutRect row_rect{lay.map_list.x + 2, ry + 1, lay.map_list.w - 4, lay.map_row_h - 2};
            const bool is_sel = (idx == selected_filtered_);
            const bool is_hov = (hovered_.kind == HitKind::MapRow && hovered_.row_index == idx);

            if (is_sel) {
                renderer.fill_rect(row_rect.x, row_rect.y, row_rect.w, row_rect.h, kEmeraldRowFill);
                renderer.draw_rect(row_rect.x, row_rect.y, row_rect.w, row_rect.h, with_alpha(kEmeraldRim, 180));
                renderer.fill_rect(row_rect.x, row_rect.y, 3, row_rect.h, kEmeraldRim);
            } else if (is_hov) {
                renderer.fill_rect(row_rect.x, row_rect.y, row_rect.w, row_rect.h, ColorRGBA{30, 42, 54, 175});
            }

            const std::string badge = std::to_string(entry.width) + "x" + std::to_string(entry.height);
            const int32_t bw = std::min(58, renderer.get_text_width(badge, FontSize::Px10) + 10);
            const LayoutRect badge_r{row_rect.right() - bw - 4, row_rect.y + 4, bw, row_rect.h - 8};
            renderer.fill_rect(badge_r.x, badge_r.y, badge_r.w, badge_r.h,
                               is_sel ? ColorRGBA{16, 72, 44, 220} : ColorRGBA{18, 25, 34, 210});
            renderer.draw_rect(badge_r.x, badge_r.y, badge_r.w, badge_r.h,
                               is_sel ? with_alpha(kEmeraldRim, 140) : ColorRGBA{130, 148, 168, 56});
            const int32_t btx = badge_r.x + (badge_r.w - std::min(badge_r.w - 4, renderer.get_text_width(badge, FontSize::Px10))) / 2;
            const int32_t bty = badge_r.y + (badge_r.h - font_cell_height(FontSize::Px10)) / 2;
            renderer.draw_text_squeezed(badge, btx, bty, is_sel ? kEmeraldRim : kTextMuted, FontSize::Px10, badge_r.w - 4);

            const int32_t name_max_w = std::max(24, badge_r.x - (row_rect.x + 12));
            const int32_t nty = row_rect.y + (row_rect.h - font_cell_height(FontSize::Px12)) / 2;
            renderer.draw_text_squeezed(entry.display_name, row_rect.x + 8, nty,
                                        is_sel ? ColorRGBA{255, 255, 255, 255} : kTextPrimary, FontSize::Px12, name_max_w);
        }
    }
    renderer.clear_clip_rect();

    // Scrollbar track & thumb
    renderer.fill_rect(lay.map_scrollbar.x, lay.map_scrollbar.y, lay.map_scrollbar.w, lay.map_scrollbar.h, ColorRGBA{10, 15, 20, 190});
    const int32_t total_h = static_cast<int32_t>(filtered_indices_.size()) * lay.map_row_h;
    if (total_h > lay.map_list.h && lay.map_list.h > 0) {
        const int32_t thumb_h = std::max(20, (lay.map_scrollbar.h * lay.map_list.h) / total_h);
        const int32_t max_scroll = std::max(1, total_h - lay.map_list.h);
        const int32_t thumb_y = lay.map_scrollbar.y + ((lay.map_scrollbar.h - thumb_h) * scroll_px_) / max_scroll;
        renderer.fill_rect(lay.map_scrollbar.x + 1, thumb_y, lay.map_scrollbar.w - 2, thumb_h, with_alpha(kEmeraldRim, 160));
    }

    // 4. Center Top: Map Preview Card
    draw_glass_card(renderer, lay.preview_card);
    renderer.fill_rect(lay.preview_well.x, lay.preview_well.y, lay.preview_well.w, lay.preview_well.h, kGlassDeep);
    renderer.draw_rect(lay.preview_well.x, lay.preview_well.y, lay.preview_well.w, lay.preview_well.h, ColorRGBA{140, 160, 182, 58});

    const MapCatalogEntry* sel = selected_entry();
    uint32_t shown_minutes = sel ? sel->minutes : 0u;
    uint8_t shown_players = sel ? sel->player_count : uint8_t{4};

    if (sel != nullptr) {
        const int32_t inner = std::max(32, std::min(lay.preview_well.w - 6, lay.preview_well.h - 6));
        if (const MapPreview* pv = preview_for(*sel, inner, renderer, archive); pv != nullptr && pv->valid()) {
            const int32_t px = lay.preview_well.x + (lay.preview_well.w - pv->width) / 2;
            const int32_t py = lay.preview_well.y + (lay.preview_well.h - pv->height) / 2;
            renderer.draw_rgba_image(px, py, pv->width, pv->height, pv->rgba.data());
            renderer.draw_rect(px - 1, py - 1, pv->width + 2, pv->height + 2, ColorRGBA{240, 188, 86, 72});
        }
        for (const auto& slot : previews_) {
            if (slot.path == sel->full_path) {
                if (slot.minutes > 0) shown_minutes = slot.minutes;
                if (slot.players > 0) shown_players = slot.players;
                break;
            }
        }

        const int32_t meta_y = lay.preview_well.bottom() + 8;
        const std::string dims_badge = std::to_string(sel->width) + "x" + std::to_string(sel->height) +
                                       " · " + std::to_string(static_cast<unsigned>(shown_players)) + " Players";
        const int32_t db_w = std::min(150, renderer.get_text_width(dims_badge, FontSize::Px12) + 16);
        const LayoutRect db_r{lay.preview_card.right() - db_w - 10, meta_y + 2, db_w, 22};
        renderer.fill_rect(db_r.x, db_r.y, db_r.w, db_r.h, ColorRGBA{20, 30, 40, 215});
        renderer.draw_rect(db_r.x, db_r.y, db_r.w, db_r.h, with_alpha(kGold, 110));
        renderer.draw_text_squeezed(dims_badge, db_r.x + 8, db_r.y + 5, kTextSecondary, FontSize::Px12, db_r.w - 12);

        const int32_t title_max_w = std::max(40, db_r.x - (lay.preview_card.x + 18));
        renderer.draw_text_squeezed(sel->display_name, lay.preview_card.x + 12, meta_y, kGold, FontSize::Px18, title_max_w);
        if (!sel->description.empty()) {
            renderer.draw_text_squeezed(sel->description, lay.preview_card.x + 12, meta_y + 20, kTextMuted, FontSize::Px12, lay.preview_card.w - 24);
        }
    }

    // 5. Center Bottom: Dedicated ROOM CHAT Card
    draw_glass_card(renderer, lay.chat_card);
    renderer.draw_text("ROOM CHAT", lay.chat_card.x + 10, lay.chat_card.y + 7, kGold, FontSize::Px12);
    renderer.fill_rect(lay.chat_pill_all.x, lay.chat_pill_all.y, lay.chat_pill_all.w, lay.chat_pill_all.h, ColorRGBA{26, 72, 48, 200});
    renderer.draw_rect(lay.chat_pill_all.x, lay.chat_pill_all.y, lay.chat_pill_all.w, lay.chat_pill_all.h, with_alpha(kEmeraldRim, 165));
    const int32_t all_tw = renderer.get_text_width("All", FontSize::Px10);
    renderer.draw_text("All", lay.chat_pill_all.x + (lay.chat_pill_all.w - all_tw) / 2, lay.chat_pill_all.y + 4, kEmeraldRim, FontSize::Px10);

    renderer.fill_rect(lay.chat_feed.x, lay.chat_feed.y, lay.chat_feed.w, lay.chat_feed.h, kGlassDeep);
    renderer.draw_rect(lay.chat_feed.x, lay.chat_feed.y, lay.chat_feed.w, lay.chat_feed.h, ColorRGBA{140, 158, 178, 46});

    renderer.set_clip_rect(lay.chat_feed.x + 2, lay.chat_feed.y + 2, std::max(1, lay.chat_feed.w - 4), std::max(1, lay.chat_feed.h - 4));
    struct RenderedLine {
        std::string text;
        ColorRGBA color;
    };
    std::vector<RenderedLine> wrapped;
    const int32_t feed_inner_w = std::max(40, lay.chat_feed.w - 14);
    for (const RoomChatMessage& msg : chat_messages()) {
        const std::string full = msg.notice || msg.sender.empty() ? msg.text : (msg.sender + ": " + msg.text);
        const ColorRGBA col = msg.notice ? kTextMuted
                            : (msg.team < 4 ? lerp_color(kTeamAccent[msg.team], kTextPrimary, 0.45f) : kTextPrimary);
        for (const std::string& line : wrap_label_text(renderer, full, feed_inner_w, FontSize::Px12)) {
            wrapped.push_back(RenderedLine{line, col});
        }
    }
    const int32_t line_h = 15;
    const int32_t max_lines = std::max(1, (lay.chat_feed.h - 8) / line_h);
    const size_t start_line = wrapped.size() > static_cast<size_t>(max_lines)
        ? (wrapped.size() - static_cast<size_t>(max_lines)) : 0u;
    int32_t cy = lay.chat_feed.bottom() - 4 - static_cast<int32_t>(wrapped.size() - start_line) * line_h;
    for (size_t i = start_line; i < wrapped.size(); ++i) {
        renderer.draw_text_squeezed(wrapped[i].text, lay.chat_feed.x + 7, cy, wrapped[i].color, FontSize::Px12, feed_inner_w);
        cy += line_h;
    }
    renderer.clear_clip_rect();

    // Chat input field + Send button
    renderer.fill_rect(lay.chat_input.x, lay.chat_input.y, lay.chat_input.w, lay.chat_input.h, kGlassDeep);
    renderer.draw_rect(lay.chat_input.x, lay.chat_input.y, lay.chat_input.w, lay.chat_input.h,
                       focus_ == Focus::Chat ? kEmeraldRim : kGlassBorder);
    const int32_t chat_ty = lay.chat_input.y + (lay.chat_input.h - font_cell_height(FontSize::Px12)) / 2;
    const int32_t chat_max_w = std::max(20, lay.chat_input.w - 14);
    if (chat_input_.empty() && focus_ != Focus::Chat) {
        renderer.draw_text_squeezed("Type a message...", lay.chat_input.x + 8, chat_ty, kTextMuted, FontSize::Px12, chat_max_w);
    } else {
        const std::string shown = chat_input_ + ((focus_ == Focus::Chat && caret_on) ? "|" : "");
        renderer.draw_text_squeezed(shown, lay.chat_input.x + 8, chat_ty, kTextPrimary, FontSize::Px12, chat_max_w);
    }
    draw_pill_btn(renderer, lay.chat_send, "Send", !chat_input_.empty(),
                  hovered_.kind == HitKind::ChatSend, pressed_.kind == HitKind::ChatSend,
                  true, kEmeraldRim, FontSize::Px12);

    // 6. Right Column: Match Settings Card (PLAYERS & BOTS + RULES + START MATCH)
    draw_glass_card(renderer, lay.right_card);
    renderer.draw_text("PLAYERS & BOTS", lay.right_card.x + 12, lay.right_card.y + 10, kGold, FontSize::Px12);
    if (!locked_ && !is_guest()) {
        const std::string hint = "Pick color";
        const int32_t hw = renderer.get_text_width(hint, FontSize::Px10);
        renderer.draw_text(hint, lay.right_card.right() - 16 - hw, lay.right_card.y + 11, kTextMuted, FontSize::Px10);
    }
    renderer.fill_rect(lay.right_card.x + 12, lay.right_card.y + 25, lay.right_card.w - 24, 1, kDivider);

    const int32_t swap_target_seat =
        (hovered_.kind == HitKind::SeatColorDot &&
         can_move_seat(static_cast<uint8_t>(hovered_.row_index), static_cast<uint8_t>(hovered_.sub_index)))
            ? hovered_.sub_index : -1;

    for (size_t s = 0; s < 4; ++s) {
        const uint8_t seat = static_cast<uint8_t>(s);
        const LayoutRect& rr = lay.seat_rows[s];
        const LayoutRect& pr = lay.seat_pills[s];
        const HitKind sk = static_cast<HitKind>(static_cast<uint8_t>(HitKind::SeatRow0) + seat);
        const bool picker = shows_color_picker(seat);
        const bool is_local = (!room_.networked && seat == local_seat_) || (room_.networked && seat == room_.my_seat);
        const bool fixed_bot = is_fixed_bot_seat(seat);
        const bool occupied_human = is_occupied_human(seat);
        const bool bot_cycleable = !locked_ && !is_guest() && !picker && !fixed_bot && !occupied_human;
        const bool row_hov = (bot_cycleable && hovered_.kind == sk) ||
                             (picker && hovered_.kind == HitKind::SeatColorDot && hovered_.row_index == static_cast<int32_t>(s));
        const bool is_swap_target = (swap_target_seat == static_cast<int32_t>(s));
        const bool seat_active = is_local || occupied_human || fixed_bot || (seat_choices_[s] != SeatChoice::Empty);

        ColorRGBA row_bg = row_hov ? ColorRGBA{26, 36, 46, 200} : ColorRGBA{12, 18, 24, 186};
        if (is_swap_target) row_bg = lerp_color(row_bg, kTeamCore[s], 0.22f);
        ColorRGBA row_bd = is_local ? with_alpha(kTeamAccent[s], 165) : ColorRGBA{140, 158, 178, 44};
        if (is_swap_target) row_bd = with_alpha(kTeamAccent[s], 225);

        renderer.fill_rect(rr.x, rr.y, rr.w, rr.h, row_bg);
        renderer.draw_rect(rr.x, rr.y, rr.w, rr.h, row_bd);
        draw_team_dot(renderer, rr.x + 13, rr.y + rr.h / 2, seat, !seat_active);

        std::string seat_name = kSeatColorNames[s];
        if (room_.networked && room_.seats[s].occupied && !room_.seats[s].name.empty()) seat_name = room_.seats[s].name;
        else if (is_local && !player_name_.empty()) seat_name = player_name_;

        const int32_t s_ty = rr.y + (rr.h - font_cell_height(FontSize::Px12)) / 2;

        if (picker) {
            const LayoutRect& tray = lay.seat_color_trays[s];
            int32_t name_right = tray.x - 4;
            if (is_local && (tray.x - (rr.x + 24) >= 88)) {
                const LayoutRect tag{tray.x - 34, rr.y + 5, 30, rr.h - 10};
                renderer.fill_rect(tag.x, tag.y, tag.w, tag.h, ColorRGBA{20, 62, 42, 215});
                renderer.draw_rect(tag.x, tag.y, tag.w, tag.h, with_alpha(kEmeraldRim, 165));
                const int32_t yw = std::min(tag.w - 4, renderer.get_text_width("You", FontSize::Px10));
                renderer.draw_text_squeezed("You", tag.x + (tag.w - yw) / 2,
                                            tag.y + (tag.h - font_cell_height(FontSize::Px10)) / 2,
                                            kEmeraldRim, FontSize::Px10, tag.w - 4);
                name_right = tag.x - 4;
            }
            const int32_t s_max_w = std::max(28, name_right - (rr.x + 24));
            renderer.draw_text_squeezed(seat_name, rr.x + 24, s_ty, kTextPrimary, FontSize::Px12, s_max_w);

            const bool tray_hov = (hovered_.kind == HitKind::SeatColorDot && hovered_.row_index == static_cast<int32_t>(s));
            renderer.fill_rect(tray.x, tray.y, tray.w, tray.h, ColorRGBA{8, 13, 19, 224});
            renderer.draw_rect(tray.x, tray.y, tray.w, tray.h,
                               tray_hov ? with_alpha(kGold, 165) : ColorRGBA{140, 160, 182, 72});
            for (size_t c = 0; c < 4; ++c) {
                const uint8_t target = static_cast<uint8_t>(c);
                const bool is_cur = (target == seat);
                const bool dot_enabled = is_cur || can_move_seat(seat, target);
                const bool dot_hov = !is_cur && dot_enabled &&
                                     hovered_.kind == HitKind::SeatColorDot &&
                                     hovered_.row_index == static_cast<int32_t>(s) &&
                                     hovered_.sub_index == static_cast<int32_t>(c);
                const bool dot_prs = !is_cur && dot_enabled &&
                                     pressed_.kind == HitKind::SeatColorDot &&
                                     pressed_.row_index == static_cast<int32_t>(s) &&
                                     pressed_.sub_index == static_cast<int32_t>(c);
                draw_color_picker_dot(renderer, lay.seat_color_dots[s][c], target, is_cur, dot_hov, dot_prs, dot_enabled);
            }
        } else {
            const int32_t s_max_w = std::max(28, pr.x - (rr.x + 28));
            renderer.draw_text_squeezed(seat_name, rr.x + 24, s_ty,
                                        seat_active ? kTextPrimary : kTextMuted, FontSize::Px12, s_max_w);

            std::string pill_txt;
            ColorRGBA pill_col = kTextMuted;
            ColorRGBA pill_bg = ColorRGBA{16, 22, 30, 210};
            ColorRGBA pill_bd = ColorRGBA{130, 148, 168, 56};
            if (is_local) {
                pill_txt = "You";
                pill_col = kEmeraldRim;
                pill_bg = ColorRGBA{20, 62, 42, 210};
                pill_bd = with_alpha(kEmeraldRim, 160);
            } else if (fixed_bot) {
                pill_txt = "Bot";
                pill_col = kGold;
                pill_bg = ColorRGBA{22, 34, 44, 224};
                pill_bd = with_alpha(kGold, 145);
            } else if (occupied_human) {
                pill_txt = (effective_slot_state(seat) == net::SlotState::Host) ? "Host" : "Player";
                pill_col = kGold;
                pill_bg = ColorRGBA{46, 38, 20, 210};
                pill_bd = with_alpha(kGold, 150);
            } else {
                pill_txt = seat_role_label(seat_choices_[s]);
                pill_col = seat_role_color(seat_choices_[s]);
                if (seat_choices_[s] != SeatChoice::Empty) {
                    pill_bg = ColorRGBA{22, 34, 44, 224};
                    pill_bd = with_alpha(pill_col, 145);
                }
            }
            renderer.fill_rect(pr.x, pr.y, pr.w, pr.h, pill_bg);
            renderer.draw_rect(pr.x, pr.y, pr.w, pr.h, (bot_cycleable && row_hov) ? with_alpha(kGold, 175) : pill_bd);
            const int32_t ptw = std::min(pr.w - 8, renderer.get_text_width(pill_txt, FontSize::Px10));
            renderer.draw_text_squeezed(pill_txt, pr.x + (pr.w - ptw) / 2, pr.y + (pr.h - font_cell_height(FontSize::Px10)) / 2,
                                        pill_col, FontSize::Px10, pr.w - 8);
        }
    }

    // RULES section (Mode, Time Limit, Fog of War -- STRICTLY NO 2D Classic toggle!)
    const int32_t rules_head_y = lay.rule_mode_row.y - 22;
    renderer.draw_text("RULES", lay.right_card.x + 12, rules_head_y, kGold, FontSize::Px12);
    renderer.fill_rect(lay.right_card.x + 12, rules_head_y + 15, lay.right_card.w - 24, 1, kDivider);

    // Row 1: Mode
    const int32_t m_ty = lay.rule_mode_row.y + (lay.rule_mode_row.h - font_cell_height(FontSize::Px12)) / 2;
    renderer.draw_text("Mode", lay.rule_mode_row.x, m_ty, kTextSecondary, FontSize::Px12);
    draw_pill_btn(renderer, lay.btn_mode_score, "Highest Score", game_mode_ == 0,
                  hovered_.kind == HitKind::ModeScore, pressed_.kind == HitKind::ModeScore,
                  can_change_rules(), kEmeraldRim, FontSize::Px10);
    draw_pill_btn(renderer, lay.btn_mode_187, "187 Kills", game_mode_ == 1,
                  hovered_.kind == HitKind::Mode187, pressed_.kind == HitKind::Mode187,
                  can_change_rules(), kEmeraldRim, FontSize::Px10);

    // Row 2: Time Limit (both Highest Score and 187 Kills run on the map's match clock, defaulting to 12 min per sim_engine.cpp)
    const int32_t t_ty = lay.rule_time_row.y + (lay.rule_time_row.h - font_cell_height(FontSize::Px12)) / 2;
    renderer.draw_text("Time Limit", lay.rule_time_row.x, t_ty, kTextSecondary, FontSize::Px12);
    const uint32_t display_minutes = (shown_minutes > 0u) ? shown_minutes : 12u;
    const std::string time_txt = std::to_string(display_minutes) + " min";
    const LayoutRect time_pill{lay.btn_mode_score.x, lay.rule_time_row.y + 2,
                               lay.btn_mode_187.right() - lay.btn_mode_score.x, lay.rule_time_row.h - 4};
    renderer.fill_rect(time_pill.x, time_pill.y, time_pill.w, time_pill.h, kGlassDeep);
    renderer.draw_rect(time_pill.x, time_pill.y, time_pill.w, time_pill.h, ColorRGBA{140, 158, 178, 52});
    const int32_t ttw = std::min(time_pill.w - 8, renderer.get_text_width(time_txt, FontSize::Px12));
    renderer.draw_text_squeezed(time_txt, time_pill.x + (time_pill.w - ttw) / 2,
                                time_pill.y + (time_pill.h - font_cell_height(FontSize::Px12)) / 2,
                                kTextPrimary, FontSize::Px12, time_pill.w - 8);

    // Row 3: Fog of War
    const int32_t f_ty = lay.rule_fog_row.y + (lay.rule_fog_row.h - font_cell_height(FontSize::Px12)) / 2;
    renderer.draw_text("Fog of War", lay.rule_fog_row.x, f_ty, kTextSecondary, FontSize::Px12);
    draw_pill_btn(renderer, lay.btn_fog_on, "On", fog_of_war_,
                  hovered_.kind == HitKind::FogOn, pressed_.kind == HitKind::FogOn,
                  can_change_rules(), kEmeraldRim, FontSize::Px12);
    draw_pill_btn(renderer, lay.btn_fog_off, "Off", !fog_of_war_,
                  hovered_.kind == HitKind::FogOff, pressed_.kind == HitKind::FogOff,
                  can_change_rules(), kEmeraldRim, FontSize::Px12);

    // Optional notice/status strip
    if (!notice_.empty()) {
        renderer.fill_rect(lay.notice_box.x, lay.notice_box.y, lay.notice_box.w, lay.notice_box.h, ColorRGBA{42, 22, 24, 210});
        renderer.draw_rect(lay.notice_box.x, lay.notice_box.y, lay.notice_box.w, lay.notice_box.h, ColorRGBA{226, 108, 98, 165});
        renderer.draw_text_squeezed(notice_, lay.notice_box.x + 8,
                                    lay.notice_box.y + (lay.notice_box.h - font_cell_height(FontSize::Px10)) / 2,
                                    ColorRGBA{255, 222, 218, 255}, FontSize::Px10, lay.notice_box.w - 16);
    }

    // Glowing Emerald START MATCH button
    const float pulse = 0.5f + 0.5f * std::sin(pulse_sec_ * 2.4f);
    const std::string start_lbl = is_guest() ? "WAITING FOR HOST..." : (locked_ ? "STARTING..." : "START MATCH");
    draw_emerald_start_btn(renderer, lay.btn_start, start_lbl, start_glow_,
                           pressed_.kind == HitKind::StartMatch, can_start_match(), pulse);

    renderer.set_origin(0, 0);
    renderer.set_alpha_scale(255);
}

}  // namespace ants::app::ui_3d
