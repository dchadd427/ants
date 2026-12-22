#include "ants_app/chat_mentions.hpp"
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

ColorRGBA with_alpha(ColorRGBA c, uint8_t a) noexcept { return ColorRGBA{c.r, c.g, c.b, a}; }

void draw_team_swatch(IRenderer& renderer, const LayoutRect& r, uint8_t color_idx,
                      const CustomTeamColors& custom,
                      bool selected, bool on_other_team, bool locked_full, bool active_seat, bool clickable,
                      bool hovered, bool pressed, ColorRGBA team_accent,
                      void (*lock_fn)(IRenderer&, int32_t, int32_t, ColorRGBA)) {
    if (!active_seat) {
        renderer.fill_rect(r.x, r.y, r.w, r.h, ColorRGBA{14, 19, 25, 165});
        renderer.draw_rect(r.x, r.y, r.w, r.h, ColorRGBA{72, 82, 94, 80});
        return;
    }
    const ColorRGBA seat_core = team_colors::core(color_idx, custom);
    const ColorRGBA seat_accent = team_colors::accent(color_idx, custom);
    const bool dimmed = locked_full || on_other_team || (!selected && !clickable);
    const ColorRGBA fill = selected ? seat_core
                         : (locked_full ? with_alpha(seat_core, 72)
                         : (dimmed ? with_alpha(seat_core, 88) : with_alpha(seat_core, 224)));
    const ColorRGBA bd = selected ? team_accent
                       : (pressed ? kGold : (hovered && clickable ? ColorRGBA{255, 244, 200, 240}
                       : (locked_full ? ColorRGBA{96, 108, 124, 130}
                       : (dimmed ? ColorRGBA{90, 102, 116, 110} : with_alpha(seat_accent, 205)))));
    if (selected) {
        renderer.fill_rect(r.x - 1, r.y - 1, r.w + 2, r.h + 2, with_alpha(team_accent, 95));
    }
    renderer.fill_rect(r.x, r.y, r.w, r.h, fill);
    renderer.draw_rect(r.x, r.y, r.w, r.h, bd);
    if (!dimmed && r.w >= 8) {
        renderer.fill_rect(r.x + 2, r.y + 2, 3, 1, ColorRGBA{255, 255, 255, selected ? uint8_t{195} : uint8_t{120}});
    }
    if (selected) {
        HubChatPanel3D::draw_checkmark_icon(renderer, r.x + (r.w - 9) / 2, r.y + (r.h - 8) / 2,
                                            ColorRGBA{255, 255, 255, 255});
    } else if (locked_full && lock_fn != nullptr) {
        lock_fn(renderer, r.x + (r.w - 7) / 2, r.y + (r.h - 8) / 2, ColorRGBA{204, 214, 226, 215});
    }
}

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
        case SeatChoice::Easy:   return "Bot \xC2\xB7 Easy";
        case SeatChoice::Medium: return "Bot \xC2\xB7 Medium";
        case SeatChoice::Hard:   return "Bot \xC2\xB7 Hard";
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

const char* plan_kind_label(net::PlanKind kind) noexcept {
    switch (kind) {
        case net::PlanKind::Open:   return "Open";
        case net::PlanKind::Easy:   return "Bot \xC2\xB7 Easy";
        case net::PlanKind::Medium: return "Bot \xC2\xB7 Medium";
        case net::PlanKind::Hard:   return "Bot \xC2\xB7 Hard";
        case net::PlanKind::Nobody: return "Closed";
    }
    return "Open";
}

ColorRGBA plan_kind_color(net::PlanKind kind) noexcept {
    switch (kind) {
        case net::PlanKind::Open:   return kTextPrimary;
        case net::PlanKind::Easy:   return ColorRGBA{112, 232, 162, 255};
        case net::PlanKind::Medium: return kGold;
        case net::PlanKind::Hard:   return ColorRGBA{244, 118, 108, 255};
        case net::PlanKind::Nobody: return kTextMuted;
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

void draw_team_dot(IRenderer& renderer, int32_t cx, int32_t cy, uint8_t team, bool dimmed,
                   const CustomTeamColors& custom) {
    const size_t t = static_cast<size_t>(team & 3u);
    const ColorRGBA rim = dimmed ? ColorRGBA{76, 84, 96, 150} : team_colors::accent(team, custom);
    const ColorRGBA core = dimmed ? ColorRGBA{42, 48, 56, 150} : team_colors::core(team, custom);
    const bool classic_black = (t == 3u && !custom[3].has_value());
    renderer.fill_rect(cx - 3, cy - 4, 6, 8, ColorRGBA{4, 7, 10, 220});
    renderer.fill_rect(cx - 4, cy - 3, 8, 6, ColorRGBA{4, 7, 10, 220});
    renderer.fill_rect(cx - 2, cy - 3, 4, 6, rim);
    renderer.fill_rect(cx - 3, cy - 2, 6, 4, rim);
    renderer.fill_rect(cx - 2, cy - 2, 4, 4, core);
    if (!dimmed) renderer.fill_rect(cx - 1, cy - 2, classic_black ? 1 : 2, 1, ColorRGBA{255, 255, 255, 160});
}

void draw_color_picker_dot(IRenderer& renderer, const LayoutRect& r, uint8_t color_idx,
                           const CustomTeamColors& custom,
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

    const ColorRGBA accent_c = team_colors::accent(color_idx, custom);
    const ColorRGBA core_c = team_colors::core(color_idx, custom);
    const bool classic_black = (t == 3u && !custom[3].has_value());
    const ColorRGBA rim = (is_current || hovered || pressed) ? accent_c : with_alpha(accent_c, 220);
    const ColorRGBA core = (is_current || hovered || pressed) ? core_c : with_alpha(core_c, 225);
    renderer.fill_rect(cx - 4, cy - 5, 8, 10, rim);
    renderer.fill_rect(cx - 5, cy - 4, 10, 8, rim);
    renderer.fill_rect(cx - 3, cy - 4, 6, 8, core);
    renderer.fill_rect(cx - 4, cy - 3, 8, 6, core);
    renderer.fill_rect(cx - 2, cy - 3, classic_black ? 1 : 2, 1, ColorRGBA{255, 255, 255, (is_current || hovered) ? uint8_t{205} : uint8_t{135}});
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

    const MapSelect3DLayout lay = current_layout(canvas_w, canvas_h);
    last_list_h_ = lay.map_list.h;
    last_row_h_ = lay.map_row_h;
    clamp_scroll(lay.map_list.h, lay.map_row_h);

    const int32_t slide_dx = transition_.slide_offset_px();
    const int32_t panel_alpha = transition_.alpha_u8();
    renderer.set_origin(slide_dx, 0);
    renderer.set_alpha_scale(panel_alpha);

    const bool caret_on = (static_cast<uint32_t>(clock_ms_) / 350u) % 2u == 0u;

    // 2. Top Header Bar: "MATCH SETUP" (gold) + Lobby #N / Code / Copy / Visibility + Discord Pill + "Back".
    draw_glass_card(renderer, lay.header_bar, kGlassCard, with_alpha(kGold, 96));
    const int32_t head_ty = lay.header_bar.y + (lay.header_bar.h - font_cell_height(FontSize::Px20)) / 2;
    renderer.draw_text("MATCH SETUP", lay.header_bar.x + 14, head_ty, kGold, FontSize::Px20);

    const int32_t title_w = renderer.get_text_width("MATCH SETUP", FontSize::Px20);
    const int32_t crumb_x = lay.header_bar.x + 14 + title_w + 12;

    if (room_.networked && lobby_meta_.lobby) {
        // Lobby #N · Public/Private emerald/slate pill (Preview 3)
        const std::string slot_prefix = (lobby_meta_.lobby_number > 0u)
            ? ("Lobby #" + std::to_string(lobby_meta_.lobby_number))
            : std::string("Room Lobby");
        const std::string lobby_pill_txt = slot_prefix + (lobby_meta_.is_public ? " \xC2\xB7 Public" : " \xC2\xB7 Private");
        const int32_t lp_max = std::max(84, lay.header_code_pill.x - crumb_x - 8);
        const int32_t lp_w = std::min(lp_max, renderer.get_text_width(lobby_pill_txt, FontSize::Px12) + 18);
        const LayoutRect lp{crumb_x, lay.header_bar.y + 7, lp_w, 24};
        const ColorRGBA lp_bg = lobby_meta_.is_public ? ColorRGBA{26, 134, 76, 230} : ColorRGBA{36, 48, 64, 226};
        const ColorRGBA lp_bd = lobby_meta_.is_public ? kEmeraldRim : ColorRGBA{132, 150, 172, 155};
        renderer.fill_rect(lp.x, lp.y, lp.w, lp.h, lp_bg);
        renderer.draw_rect(lp.x, lp.y, lp.w, lp.h, lp_bd);
        renderer.draw_text_squeezed(lobby_pill_txt, lp.x + 9,
                                    lp.y + (lp.h - font_cell_height(FontSize::Px12)) / 2,
                                    ColorRGBA{255, 255, 255, 255}, FontSize::Px12, lp.w - 14);

        // Code: <code> [Copy] pill
        if (!lobby_meta_.room_code.empty()) {
            renderer.fill_rect(lay.header_code_pill.x, lay.header_code_pill.y,
                               lay.header_code_pill.w, lay.header_code_pill.h, kGlassDeep);
            renderer.draw_rect(lay.header_code_pill.x, lay.header_code_pill.y,
                               lay.header_code_pill.w, lay.header_code_pill.h, kGlassBorder);
            const std::string code_txt = "Code: " + lobby_meta_.room_code;
            const int32_t code_max = std::max(28, lay.btn_copy_code.x - lay.header_code_pill.x - 10);
            renderer.draw_text_squeezed(code_txt, lay.header_code_pill.x + 8,
                                        lay.header_code_pill.y + (lay.header_code_pill.h - font_cell_height(FontSize::Px12)) / 2,
                                        kTextSecondary, FontSize::Px12, code_max);
            const bool copied_now = clock_ms_ < copy_feedback_until_ms_;
            draw_pill_btn(renderer, lay.btn_copy_code, copied_now ? "Copied" : "Copy", copied_now,
                          hovered_.kind == HitKind::CopyCode, pressed_.kind == HitKind::CopyCode,
                          true, copied_now ? kEmeraldRim : kGold, FontSize::Px10);
        }

        // Leader-only Visibility: [Public | Private] toggle
        if (leads_server_room()) {
            const int32_t vis_lbl_x = lay.header_code_pill.right() + 10;
            const int32_t vis_ty = lay.header_bar.y + (lay.header_bar.h - font_cell_height(FontSize::Px12)) / 2;
            renderer.draw_text("Visibility", vis_lbl_x, vis_ty, kTextSecondary, FontSize::Px12);
            const bool can_vis = leads_open_lobby();
            draw_pill_btn(renderer, lay.btn_vis_public, "Public", lobby_meta_.is_public,
                          hovered_.kind == HitKind::VisPublic, pressed_.kind == HitKind::VisPublic,
                          can_vis, kEmeraldRim, FontSize::Px10);
            draw_pill_btn(renderer, lay.btn_vis_private, "Private", !lobby_meta_.is_public,
                          hovered_.kind == HitKind::VisPrivate, pressed_.kind == HitKind::VisPrivate,
                          can_vis, kGold, FontSize::Px10);
        }
    } else {
        const std::string crumb = room_.networked
            ? (room_.is_host ? "Room Lobby \xC2\xB7 Host" : (room_.leader ? "Room Lobby \xC2\xB7 Leader" : "Room Lobby \xC2\xB7 Guest"))
            : "Play Offline";
        const int32_t crumb_w = std::min(190, renderer.get_text_width(crumb, FontSize::Px12) + 18);
        const LayoutRect crumb_pill{crumb_x, lay.header_bar.y + 9, crumb_w, 20};
        renderer.fill_rect(crumb_pill.x, crumb_pill.y, crumb_pill.w, crumb_pill.h, ColorRGBA{22, 34, 44, 210});
        renderer.draw_rect(crumb_pill.x, crumb_pill.y, crumb_pill.w, crumb_pill.h, ColorRGBA{160, 178, 198, 72});
        renderer.draw_text_squeezed(crumb, crumb_pill.x + 9, crumb_pill.y + 4, kTextSecondary, FontSize::Px12, crumb_pill.w - 14);
    }

    if (hub_enabled_) {
        hub_chat_.render_discord_pill(renderer, compute_header_discord_pill(lay, &renderer));
    }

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

    // 4. Center Top: Map Preview Card (+ optional lobby Room Title strip)
    draw_glass_card(renderer, lay.preview_card);
    const bool show_room_title = room_.networked && lobby_meta_.lobby;
    const LayoutRect& active_preview_well = show_room_title ? lay.preview_well_lobby : lay.preview_well;
    if (show_room_title) {
        const bool can_edit_title = leads_open_lobby();
        const bool title_focused = can_edit_title && (focus_ == Focus::RoomTitle);
        const bool title_hov = can_edit_title && (hovered_.kind == HitKind::RoomTitleBox);
        const ColorRGBA tb_bg = can_edit_title ? kGlassDeep : ColorRGBA{12, 18, 24, 188};
        const ColorRGBA tb_bd = title_focused ? kEmeraldRim
                              : (title_hov ? with_alpha(kGold, 190) : ColorRGBA{140, 160, 182, 72});
        renderer.fill_rect(lay.room_title_box.x, lay.room_title_box.y, lay.room_title_box.w, lay.room_title_box.h, tb_bg);
        renderer.draw_rect(lay.room_title_box.x, lay.room_title_box.y, lay.room_title_box.w, lay.room_title_box.h, tb_bd);
        const int32_t title_ty = lay.room_title_box.y + (lay.room_title_box.h - font_cell_height(FontSize::Px12)) / 2;
        const int32_t title_max = std::max(24, lay.room_title_box.w - 18);
        if (can_edit_title) {
            if (room_title_input_.empty() && !title_focused) {
                renderer.draw_text_squeezed("Room title (optional)...", lay.room_title_box.x + 9, title_ty,
                                            kTextMuted, FontSize::Px12, title_max);
            } else {
                const std::string shown = room_title_input_ + ((title_focused && caret_on) ? "|" : "");
                renderer.draw_text_squeezed(shown, lay.room_title_box.x + 9, title_ty,
                                            kTextPrimary, FontSize::Px12, title_max);
            }
        } else {
            const std::string fallback = (lobby_meta_.lobby_number > 0u)
                ? ("Lobby #" + std::to_string(lobby_meta_.lobby_number))
                : std::string("Room Lobby");
            const std::string shown = lobby_meta_.room_title.empty() ? fallback : lobby_meta_.room_title;
            renderer.draw_text_squeezed(shown, lay.room_title_box.x + 9, title_ty,
                                        lobby_meta_.room_title.empty() ? kTextMuted : kTextPrimary,
                                        FontSize::Px12, title_max);
        }
    }
    renderer.fill_rect(active_preview_well.x, active_preview_well.y, active_preview_well.w, active_preview_well.h, kGlassDeep);
    renderer.draw_rect(active_preview_well.x, active_preview_well.y, active_preview_well.w, active_preview_well.h, ColorRGBA{140, 160, 182, 58});

    const MapCatalogEntry* sel = selected_entry();
    uint32_t shown_minutes = sel ? sel->minutes : 0u;
    uint8_t shown_players = sel ? sel->player_count : uint8_t{4};

    if (sel != nullptr) {
        const int32_t inner = std::max(32, std::min(active_preview_well.w - 6, active_preview_well.h - 6));
        const std::string png_path = resolve_preview_png_path(*sel, true);
        bool drew_preview = false;
        if (!png_path.empty()) {
            // Render native-res GPU PNG texture (ScaleMode::Linear + hardware mipmaps) centered square
            // inside preview_well, without CPU box_downscale or non-square map_preview_fit distortion.
            const int32_t px = active_preview_well.x + (active_preview_well.w - inner) / 2;
            const int32_t py = active_preview_well.y + (active_preview_well.h - inner) / 2;
            if (renderer.draw_png_file(png_path, px, py, inner, inner)) {
                renderer.draw_rect(px - 1, py - 1, inner + 2, inner + 2, ColorRGBA{240, 188, 86, 72});
                drew_preview = true;
            }
        }
        if (!drew_preview && sel->local_present && !sel->full_path.empty()) {
            if (const MapPreview* pv = preview_for(*sel, inner, renderer, archive); pv != nullptr && pv->valid()) {
                const int32_t px = active_preview_well.x + (active_preview_well.w - pv->width) / 2;
                const int32_t py = active_preview_well.y + (active_preview_well.h - pv->height) / 2;
                renderer.draw_rgba_image(px, py, pv->width, pv->height, pv->rgba.data());
                renderer.draw_rect(px - 1, py - 1, pv->width + 2, pv->height + 2, ColorRGBA{240, 188, 86, 72});
                drew_preview = true;
            }
        }
        if (!drew_preview) {
            const std::string wait_msg = sel->local_present ? "No preview available" : "Loading preview...";
            const int32_t max_w = std::max(24, active_preview_well.w - 16);
            const int32_t tw = std::min(max_w, renderer.get_text_width(wait_msg, FontSize::Px12));
            const int32_t tx = active_preview_well.x + (active_preview_well.w - tw) / 2;
            const int32_t ty = active_preview_well.y + (active_preview_well.h - font_cell_height(FontSize::Px12)) / 2;
            renderer.draw_text_squeezed(wait_msg, tx, ty, kTextMuted, FontSize::Px12, max_w);
        }
        // Warm adjacent list rows at normal priority so browsing stays instant without flooding the fetcher.
        if (thumb_resolver_ && selected_filtered_ >= 0 && !filtered_indices_.empty()) {
            const int32_t lo = std::max<int32_t>(0, selected_filtered_ - 2);
            const int32_t hi = std::min<int32_t>(static_cast<int32_t>(filtered_indices_.size()) - 1, selected_filtered_ + 3);
            for (int32_t idx = lo; idx <= hi; ++idx) {
                if (idx == selected_filtered_) continue;
                (void)thumb_resolver_(cat_list[filtered_indices_[static_cast<size_t>(idx)]], false);
            }
        }
        if (!sel->full_path.empty()) {
            for (const auto& slot : previews_) {
                if (slot.path == sel->full_path) {
                    if (slot.minutes > 0) shown_minutes = slot.minutes;
                    if (slot.players > 0) shown_players = slot.players;
                    break;
                }
            }
        }

        const int32_t meta_y = active_preview_well.bottom() + 8;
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

    // 5. Center Bottom: 2-Tab Chat Card ([Room Chat · Open] | [Ants & Uncles]) or solo ROOM CHAT
    draw_glass_card(renderer, lay.chat_card);
    if (hub_enabled_) {
        const bool on_room = (chat_tab_ == MatchChatTab::Room);
        const LayoutRect& tr = lay.chat_tab_room;
        const LayoutRect& th = lay.chat_tab_hub;

        // Room Chat · Open tab
        const ColorRGBA room_bg = on_room
            ? ColorRGBA{28, 134, 76, 232}
            : (hovered_.kind == HitKind::ChatTabRoom ? ColorRGBA{24, 35, 48, 215} : ColorRGBA{14, 20, 29, 224});
        renderer.fill_rect(tr.x + 1, tr.y + 1, tr.w - 1, tr.h - 1, room_bg);
        if (on_room) renderer.fill_rect(tr.x + 1, tr.bottom() - 2, tr.w - 1, 2, kEmeraldRim);
        const std::string room_lbl = "Room Chat \xC2\xB7 Open";
        const int32_t rlw = std::min(tr.w - 12, renderer.get_text_width(room_lbl, FontSize::Px12));
        if (tr.h >= 30) {
            renderer.draw_text_squeezed(room_lbl, tr.x + (tr.w - rlw) / 2, tr.y + 4,
                                        on_room ? ColorRGBA{255, 255, 255, 255} : kTextSecondary, FontSize::Px12, tr.w - 12);
            const std::string sub = "Everyone can chat";
            const int32_t sw = std::min(tr.w - 12, renderer.get_text_width(sub, FontSize::Px10));
            renderer.draw_text_squeezed(sub, tr.x + (tr.w - sw) / 2, tr.y + 18,
                                        on_room ? ColorRGBA{214, 250, 228, 240} : kTextMuted, FontSize::Px10, tr.w - 12);
        } else {
            renderer.draw_text_squeezed(room_lbl, tr.x + (tr.w - rlw) / 2,
                                        tr.y + (tr.h - font_cell_height(FontSize::Px12)) / 2,
                                        on_room ? ColorRGBA{255, 255, 255, 255} : kTextSecondary, FontSize::Px12, tr.w - 12);
        }

        // Ants & Uncles tab + unread count badge
        const ColorRGBA hub_bg = !on_room
            ? ColorRGBA{28, 134, 76, 232}
            : (hovered_.kind == HitKind::ChatTabHub ? ColorRGBA{24, 35, 48, 215} : ColorRGBA{14, 20, 29, 224});
        renderer.fill_rect(th.x, th.y + 1, th.w - 1, th.h - 1, hub_bg);
        if (!on_room) renderer.fill_rect(th.x, th.bottom() - 2, th.w - 1, 2, kEmeraldRim);
        const uint32_t unread = hub_chat_.unread_count();
        const std::string hub_lbl = "Ants & Uncles";
        const int32_t badge_w = (unread > 0u) ? 20 : 0;
        const int32_t hmax = std::max(32, th.w - 14 - (badge_w > 0 ? badge_w + 5 : 0));
        const int32_t hlw = std::min(hmax, renderer.get_text_width(hub_lbl, FontSize::Px12));
        const int32_t hx = th.x + (th.w - (hlw + (badge_w > 0 ? badge_w + 5 : 0))) / 2;
        const int32_t hy = th.y + (th.h - font_cell_height(FontSize::Px12)) / 2;
        renderer.draw_text_squeezed(hub_lbl, hx, hy, !on_room ? ColorRGBA{255, 255, 255, 255} : kTextSecondary,
                                    FontSize::Px12, hmax);
        if (unread > 0u) {
            const LayoutRect ub{hx + hlw + 5, th.y + (th.h - 16) / 2, badge_w, 16};
            renderer.fill_rect(ub.x, ub.y, ub.w, ub.h, ColorRGBA{36, 178, 98, 244});
            const std::string uc = (unread > 99u) ? "99" : std::to_string(unread);
            const int32_t ucw = std::min(ub.w - 4, renderer.get_text_width(uc, FontSize::Px10));
            renderer.draw_text_squeezed(uc, ub.x + (ub.w - ucw) / 2,
                                        ub.y + (ub.h - font_cell_height(FontSize::Px10)) / 2,
                                        ColorRGBA{255, 255, 255, 255}, FontSize::Px10, ub.w - 4);
        }
        renderer.fill_rect(lay.chat_card.x + 1, tr.bottom() - 1, lay.chat_card.w - 2, 1, kDivider);
    } else {
        renderer.draw_text("ROOM CHAT", lay.chat_card.x + 10, lay.chat_card.y + 7, kGold, FontSize::Px12);
        renderer.fill_rect(lay.chat_pill_all.x, lay.chat_pill_all.y, lay.chat_pill_all.w, lay.chat_pill_all.h, ColorRGBA{26, 72, 48, 200});
        renderer.draw_rect(lay.chat_pill_all.x, lay.chat_pill_all.y, lay.chat_pill_all.w, lay.chat_pill_all.h, with_alpha(kEmeraldRim, 165));
        const int32_t all_tw = renderer.get_text_width("All", FontSize::Px10);
        renderer.draw_text("All", lay.chat_pill_all.x + (lay.chat_pill_all.w - all_tw) / 2, lay.chat_pill_all.y + 4, kEmeraldRim, FontSize::Px10);
    }

    if (hub_enabled_ && chat_tab_ == MatchChatTab::Hub) {
        hub_chat_.render_panel(renderer, lay.chat_hub_body, HubChatPanelStyle::EmbeddedInRoom);
    } else {
        const std::string rate_toast = room_rate_limiter_.active_notice(static_cast<uint64_t>(clock_ms_));
        LayoutRect feed_r = lay.chat_feed;
        if (!rate_toast.empty() && feed_r.h > 48) {
            feed_r.h = std::max(24, lay.chat_rate_toast.y - feed_r.y - 4);
        }

        renderer.fill_rect(feed_r.x, feed_r.y, feed_r.w, feed_r.h, kGlassDeep);
        renderer.draw_rect(feed_r.x, feed_r.y, feed_r.w, feed_r.h, ColorRGBA{140, 158, 178, 46});

        renderer.set_clip_rect(feed_r.x + 2, feed_r.y + 2, std::max(1, feed_r.w - 4), std::max(1, feed_r.h - 4));
        struct RenderedLine {
            std::string text;
            ColorRGBA color;
        };
        std::vector<RenderedLine> wrapped;
        const int32_t feed_inner_w = std::max(40, feed_r.w - 14);
        for (const RoomChatMessage& msg : chat_messages()) {
            const std::string full = msg.notice || msg.sender.empty() ? msg.text : (msg.sender + ": " + msg.text);
            const ColorRGBA col = msg.notice ? kTextMuted
                                : (msg.team < 4 ? lerp_color(team_colors::accent(msg.team, custom_colors_), kTextPrimary, 0.45f) : kTextPrimary);
            for (const std::string& line : wrap_label_text(renderer, full, feed_inner_w, FontSize::Px12)) {
                wrapped.push_back(RenderedLine{line, col});
            }
        }
        const int32_t line_h = 15;
        const int32_t max_lines = std::max(1, (feed_r.h - 8) / line_h);
        const size_t start_line = wrapped.size() > static_cast<size_t>(max_lines)
            ? (wrapped.size() - static_cast<size_t>(max_lines)) : 0u;
        int32_t cy = feed_r.bottom() - 4 - static_cast<int32_t>(wrapped.size() - start_line) * line_h;
        const auto& local_name = room_.my_seat < room_.seats.size() && !room_.seats[room_.my_seat].name.empty()
            ? room_.seats[room_.my_seat].name : player_name_;
        for (size_t i = start_line; i < wrapped.size(); ++i) {
            draw_chat_line(renderer, wrapped[i].text, feed_r.x + 7, cy, wrapped[i].color, local_name, feed_inner_w);
            cy += line_h;
        }
        renderer.clear_clip_rect();

        if (!rate_toast.empty()) {
            HubChatPanel3D::draw_rate_toast(renderer, lay.chat_rate_toast, rate_toast);
        }

        // Chat input field + Send button (always open to guests and signed-in users!)
        renderer.fill_rect(lay.chat_input.x, lay.chat_input.y, lay.chat_input.w, lay.chat_input.h, kGlassDeep);
        renderer.draw_rect(lay.chat_input.x, lay.chat_input.y, lay.chat_input.w, lay.chat_input.h,
                           focus_ == Focus::Chat ? kEmeraldRim : kGlassBorder);
        const int32_t chat_ty = lay.chat_input.y + (lay.chat_input.h - font_cell_height(FontSize::Px12)) / 2;
        const int32_t chat_max_w = std::max(20, lay.chat_input.w - 14);
        if (chat_input_.empty() && focus_ != Focus::Chat) {
            const char* ph = hub_enabled_ ? "Type a room message..." : "Type a message...";
            renderer.draw_text_squeezed(ph, lay.chat_input.x + 8, chat_ty, kTextMuted, FontSize::Px12, chat_max_w);
        } else {
            const std::string shown = chat_input_ + ((focus_ == Focus::Chat && caret_on) ? "|" : "");
            renderer.draw_text_squeezed(shown, lay.chat_input.x + 8, chat_ty, kTextPrimary, FontSize::Px12, chat_max_w);
        }
        draw_pill_btn(renderer, lay.chat_send, "Send", !chat_input_.empty(),
                      hovered_.kind == HitKind::ChatSend, pressed_.kind == HitKind::ChatSend,
                      true, kEmeraldRim, FontSize::Px12);
    }

    // 6. Right Column: Match Settings Card (PLAYERS & BOTS + RULES + START MATCH)
    draw_glass_card(renderer, lay.right_card);
    renderer.draw_text("PLAYERS & BOTS", lay.right_card.x + 12, lay.right_card.y + 10, kGold, FontSize::Px12);
    if (can_edit_custom_colors()) {
        const std::string hint = "Pick color";
        const int32_t hw = renderer.get_text_width(hint, FontSize::Px10);
        renderer.draw_text(hint, lay.right_card.right() - 16 - hw, lay.right_card.y + 11, kTextMuted, FontSize::Px10);
    }
    renderer.fill_rect(lay.right_card.x + 12, lay.right_card.y + 25, lay.right_card.w - 24, 1, kDivider);

    const int32_t swap_target_seat =
        (hovered_.kind == HitKind::SeatColorDot &&
         can_move_seat(static_cast<uint8_t>(hovered_.row_index), static_cast<uint8_t>(hovered_.sub_index)))
            ? hovered_.sub_index : -1;

    const uint8_t active_mask = active_roster_mask();
    const uint8_t shown_teams = sim::mask_seat_teams_to_roster(seat_teams_, active_mask);

    for (size_t s = 0; s < 4; ++s) {
        const uint8_t seat = static_cast<uint8_t>(s);
        const LayoutRect& rr = lay.seat_rows[s];
        const LayoutRect& pr = lay.seat_pills[s];
        const HitKind sk = static_cast<HitKind>(static_cast<uint8_t>(HitKind::SeatRow0) + seat);
        const bool is_lobby = room_.networked && lobby_meta_.lobby;
        const LobbySeatMeta& smeta = lobby_meta_.seats[s];
        const bool picker = shows_color_picker(seat);
        const bool kickable = can_kick_seat(seat);
        const bool is_local = (!room_.networked && seat == local_seat_) || (room_.networked && seat == room_.my_seat);
        const bool fixed_bot = is_fixed_bot_seat(seat);
        const bool occupied_human = is_occupied_human(seat);
        const bool bot_cycleable = is_lobby
            ? (leads_open_lobby() && !occupied_human)
            : (!locked_ && !is_guest() && !picker && !fixed_bot && !occupied_human);
        const bool row_hov = (bot_cycleable && hovered_.kind == sk) ||
                             (picker && hovered_.kind == HitKind::SeatColorDot && hovered_.row_index == static_cast<int32_t>(s));
        const bool is_swap_target = (swap_target_seat == static_cast<int32_t>(s));
        const bool planned_bot = is_lobby && !occupied_human &&
            (smeta.plan == net::PlanKind::Easy || smeta.plan == net::PlanKind::Medium || smeta.plan == net::PlanKind::Hard);
        const bool seat_active = is_local || occupied_human || fixed_bot || planned_bot ||
                                 (!is_lobby && seat_choices_[s] != SeatChoice::Empty);

        const ColorRGBA seat_accent = team_colors::accent(seat, custom_colors_);
        const ColorRGBA seat_core = team_colors::core(seat, custom_colors_);
        const bool has_custom = custom_colors_[s].has_value();

        ColorRGBA row_bg = row_hov ? ColorRGBA{26, 36, 46, 200} : ColorRGBA{12, 18, 24, 186};
        if (has_custom) row_bg = lerp_color(row_bg, seat_core, is_local ? 0.16f : 0.08f);
        if (is_swap_target) row_bg = lerp_color(row_bg, seat_core, 0.22f);
        ColorRGBA row_bd = is_local ? with_alpha(seat_accent, 175)
                         : (planned_bot ? with_alpha(plan_kind_color(smeta.plan), 140)
                         : (has_custom ? with_alpha(seat_accent, 115) : ColorRGBA{140, 158, 178, 44}));
        if (is_swap_target) row_bd = with_alpha(seat_accent, 225);

        renderer.fill_rect(rr.x, rr.y, rr.w, rr.h, row_bg);
        renderer.draw_rect(rr.x, rr.y, rr.w, rr.h, row_bd);
        draw_team_dot(renderer, rr.x + 13, rr.y + rr.h / 2, seat, !seat_active, custom_colors_);

        std::string seat_name = team_colors::color_name(seat, custom_colors_);
        if (room_.networked && room_.seats[s].occupied && !room_.seats[s].name.empty()) seat_name = room_.seats[s].name;
        else if (is_local && !player_name_.empty()) seat_name = player_name_;

        const bool draw_lobby_sub = is_lobby && occupied_human && (smeta.is_web || smeta.is_desktop || smeta.is_leader || smeta.is_ready || smeta.needs_ready);
        const int32_t s_ty = draw_lobby_sub ? (rr.y + 3) : (rr.y + (rr.h - font_cell_height(FontSize::Px12)) / 2);

        auto draw_seat_sub_badges = [&](int32_t right_lim) {
            if (!draw_lobby_sub) return;
            int32_t bx = rr.x + 24;
            const int32_t by = rr.y + 17;
            auto put_tag = [&](const std::string& txt, ColorRGBA bg, ColorRGBA fg, bool with_check) {
                const int32_t extra = with_check ? 11 : 0;
                const int32_t w = renderer.get_text_width(txt, FontSize::Px10) + 8 + extra;
                if (bx + w > right_lim) return;
                renderer.fill_rect(bx, by, w, 12, bg);
                renderer.draw_text(txt, bx + 4, by + 1, fg, FontSize::Px10);
                if (with_check) {
                    HubChatPanel3D::draw_checkmark_icon(renderer, bx + w - 11, by + 2, fg);
                }
                bx += w + 4;
            };
            if (smeta.is_web) {
                put_tag("Web", ColorRGBA{20, 48, 38, 220}, ColorRGBA{128, 232, 174, 255}, false);
            } else if (smeta.is_desktop) {
                put_tag("Desktop", ColorRGBA{34, 42, 54, 220}, kTextSecondary, false);
            }
            if (smeta.is_leader) {
                put_tag("Leader", ColorRGBA{68, 52, 18, 230}, kGold, false);
            } else if (smeta.is_ready) {
                put_tag("Ready", ColorRGBA{22, 92, 54, 230}, kEmeraldRim, true);
            } else if (smeta.needs_ready) {
                put_tag("Not Ready", ColorRGBA{54, 40, 22, 220}, ColorRGBA{236, 186, 108, 255}, false);
            }
        };

        auto draw_seat_team_badge = [&](int32_t name_x, int32_t name_w, int32_t right_lim) {
            if (shown_teams == 0 || !seat_active) return;
            const uint8_t st = sim::seat_team_at(shown_teams, seat);
            const int32_t bx = name_x + name_w + 5;
            if (st == sim::kSeatTeam1 || st == sim::kSeatTeam2) {
                const char* tag = (st == sim::kSeatTeam1) ? "T1" : "T2";
                const int32_t bw = 20;
                if (bx + bw > right_lim) return;
                const int32_t by = s_ty + (font_cell_height(FontSize::Px12) - 13) / 2;
                const ColorRGBA bg = (st == sim::kSeatTeam1) ? ColorRGBA{18, 74, 46, 232} : ColorRGBA{74, 52, 16, 232};
                const ColorRGBA bd = (st == sim::kSeatTeam1) ? kEmeraldRim : kGold;
                renderer.fill_rect(bx, by, bw, 13, bg);
                renderer.draw_rect(bx, by, bw, 13, with_alpha(bd, 210));
                const int32_t tw = renderer.get_text_width(tag, FontSize::Px10);
                renderer.draw_text(tag, bx + (bw - tw) / 2, by + 1, bd, FontSize::Px10);
            } else {
                const int32_t sw = renderer.get_text_width("Solo", FontSize::Px10);
                if (bx + sw > right_lim) return;
                renderer.draw_text("Solo", bx, s_ty + 1, kTextMuted, FontSize::Px10);
            }
        };

        if (picker) {
            const LayoutRect tray = effective_color_tray(seat, lay);
            int32_t name_right = tray.x - 4;
            if (!draw_lobby_sub && is_local && (tray.x - (rr.x + 24) >= 88)) {
                const LayoutRect tag{tray.x - 34, rr.y + 5, 30, rr.h - 10};
                renderer.fill_rect(tag.x, tag.y, tag.w, tag.h, ColorRGBA{20, 62, 42, 215});
                renderer.draw_rect(tag.x, tag.y, tag.w, tag.h, with_alpha(kEmeraldRim, 165));
                const int32_t yw = std::min(tag.w - 4, renderer.get_text_width("You", FontSize::Px10));
                renderer.draw_text_squeezed("You", tag.x + (tag.w - yw) / 2,
                                            tag.y + (tag.h - font_cell_height(FontSize::Px10)) / 2,
                                            kEmeraldRim, FontSize::Px10, tag.w - 4);
                name_right = tag.x - 4;
            }
            const int32_t badge_reserve = (shown_teams != 0 && seat_active) ? 26 : 0;
            const int32_t s_max_w = std::max(24, name_right - (rr.x + 24) - badge_reserve);
            const int32_t actual_nw = std::min(s_max_w, renderer.get_text_width(seat_name, FontSize::Px12));
            renderer.draw_text_squeezed(seat_name, rr.x + 24, s_ty, kTextPrimary, FontSize::Px12, s_max_w);
            draw_seat_team_badge(rr.x + 24, actual_nw, name_right);
            draw_seat_sub_badges(tray.x - 3);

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
                draw_color_picker_dot(renderer, effective_color_dot(seat, target, lay), target, custom_colors_,
                                      is_cur, dot_hov, dot_prs, dot_enabled);
            }

            if (kickable) {
                const LayoutRect& kr = lay.seat_kick_btns[s];
                const bool khov = (hovered_.kind == HitKind::SeatKick && hovered_.row_index == static_cast<int32_t>(s));
                const bool kprs = (pressed_.kind == HitKind::SeatKick && pressed_.row_index == static_cast<int32_t>(s));
                draw_pill_btn(renderer, kr, "\xC3\x97", false, khov, kprs, true, ColorRGBA{232, 92, 96, 235}, FontSize::Px12);
            }
        } else {
            const int32_t badge_reserve = (shown_teams != 0 && seat_active) ? 26 : 0;
            const int32_t s_max_w = std::max(24, pr.x - (rr.x + 28) - badge_reserve);
            const int32_t actual_nw = std::min(s_max_w, renderer.get_text_width(seat_name, FontSize::Px12));
            renderer.draw_text_squeezed(seat_name, rr.x + 24, s_ty,
                                        seat_active ? kTextPrimary : kTextMuted, FontSize::Px12, s_max_w);
            draw_seat_team_badge(rr.x + 24, actual_nw, pr.x - 4);
            draw_seat_sub_badges(pr.x - 4);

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
            } else if (is_lobby) {
                pill_txt = plan_kind_label(smeta.plan);
                pill_col = plan_kind_color(smeta.plan);
                if (smeta.plan != net::PlanKind::Nobody) {
                    pill_bg = ColorRGBA{22, 34, 44, 224};
                    pill_bd = (smeta.plan == net::PlanKind::Open) ? ColorRGBA{130, 148, 168, 96} : with_alpha(pill_col, 155);
                }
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

        if (can_edit_custom_colors()) {
            const bool pal_active = (color_popover_seat_ == static_cast<int32_t>(s));
            const bool pal_hov = (hovered_.kind == HitKind::SeatPaletteBtn && hovered_.row_index == static_cast<int32_t>(s));
            const bool pal_prs = (pressed_.kind == HitKind::SeatPaletteBtn && pressed_.row_index == static_cast<int32_t>(s));
            draw_palette_button(renderer, lay.seat_palette_btns[s], seat, custom_colors_, pal_active, pal_hov, pal_prs);
        }
    }

    // RULES section (Mode, Teams [FFA | Teams], optional Team 1/2 swatches, Time Limit, Fog of War)
    const int32_t rules_head_y = lay.rule_mode_row.y - 20;
    renderer.draw_text("RULES", lay.right_card.x + 12, rules_head_y, kGold, FontSize::Px12);
    renderer.fill_rect(lay.right_card.x + 12, rules_head_y + 14, lay.right_card.w - 24, 1, kDivider);

    // Row 1: Mode
    const int32_t m_ty = lay.rule_mode_row.y + (lay.rule_mode_row.h - font_cell_height(FontSize::Px12)) / 2;
    renderer.draw_text("Mode", lay.rule_mode_row.x, m_ty, kTextSecondary, FontSize::Px12);
    draw_pill_btn(renderer, lay.btn_mode_score, "Highest Score", game_mode_ == 0,
                  hovered_.kind == HitKind::ModeScore, pressed_.kind == HitKind::ModeScore,
                  can_change_rules(), kEmeraldRim, FontSize::Px10);
    draw_pill_btn(renderer, lay.btn_mode_187, "187 Kills", game_mode_ == 1,
                  hovered_.kind == HitKind::Mode187, pressed_.kind == HitKind::Mode187,
                  can_change_rules(), kEmeraldRim, FontSize::Px10);

    // Row 2: Teams clean 2-button toggle [FFA] | [Teams] (Preview 7)
    unsigned active_count = 0;
    for (uint8_t s = 0; s < 4; ++s) active_count += (active_mask >> s) & 1u;
    const bool teams_editable = can_change_rules() && active_count >= 3u;
    const bool teams_expanded = teams_mode_expanded_ || (shown_teams != 0u);

    const int32_t tm_ty = lay.rule_teams_row.y + (lay.rule_teams_row.h - font_cell_height(FontSize::Px12)) / 2;
    renderer.draw_text("Teams", lay.rule_teams_row.x, tm_ty, kTextSecondary, FontSize::Px12);
    draw_pill_btn(renderer, lay.btn_teams_ffa, "FFA", !teams_expanded,
                  hovered_.kind == HitKind::TeamsFfa, pressed_.kind == HitKind::TeamsFfa,
                  can_change_rules(), kEmeraldRim, FontSize::Px12);
    draw_pill_btn(renderer, lay.btn_teams_mode, "Teams", teams_expanded,
                  hovered_.kind == HitKind::TeamsMode, pressed_.kind == HitKind::TeamsMode,
                  can_change_rules(), kEmeraldRim, FontSize::Px12);

    // Rows 3 & 4: Team 1 & Team 2 colony color swatch selector rows (rendered ONLY when Teams mode is active!)
    if (teams_expanded) {
        auto render_team_strip = [&](const LayoutRect& row, const std::array<LayoutRect, 4>& swatches,
                                     uint8_t team_id, const char* label, ColorRGBA accent, HitKind hk) {
            unsigned count = 0;
            std::string pair_abbr;
            for (uint8_t s = 0; s < 4; ++s) {
                if (sim::seat_team_at(shown_teams, s) == team_id) {
                    ++count;
                    if (!pair_abbr.empty()) pair_abbr += " + ";
                    pair_abbr += seat_short_badge(s, custom_colors_);
                }
            }
            unsigned active_cnt = 0u;
            for (uint8_t s = 0; s < 4; ++s) active_cnt += (active_mask >> s) & 1u;
            const unsigned max_team = (active_cnt >= 4u) ? 3u : 2u;
            const bool team_full = (count >= max_team);
            const ColorRGBA strip_bg = (count > 0)
                ? ((team_id == sim::kSeatTeam1) ? ColorRGBA{14, 38, 28, 212} : ColorRGBA{40, 32, 14, 212})
                : ColorRGBA{12, 18, 24, 188};
            const ColorRGBA strip_bd = (count > 0) ? with_alpha(accent, 140) : ColorRGBA{140, 158, 178, 48};
            renderer.fill_rect(row.x, row.y, row.w, row.h, strip_bg);
            renderer.draw_rect(row.x, row.y, row.w, row.h, strip_bd);
            renderer.fill_rect(row.x, row.y, 3, row.h, accent);

            const int32_t top_h = 24;
            const int32_t lbl_y = row.y + (top_h - font_cell_height(FontSize::Px10)) / 2;
            renderer.draw_text(label, row.x + 8, lbl_y, accent, FontSize::Px10);
            const std::string cnt_txt = std::to_string(count) + "/" + std::to_string(max_team);
            const LayoutRect cnt_box{row.x + 50, row.y + 4, 24, top_h - 8};
            renderer.fill_rect(cnt_box.x, cnt_box.y, cnt_box.w, cnt_box.h,
                               team_full ? with_alpha(accent, 44) : ColorRGBA{16, 22, 30, 210});
            renderer.draw_rect(cnt_box.x, cnt_box.y, cnt_box.w, cnt_box.h,
                               team_full ? with_alpha(accent, 165) : ColorRGBA{130, 148, 168, 56});
            const int32_t cw = renderer.get_text_width(cnt_txt, FontSize::Px10);
            renderer.draw_text_squeezed(cnt_txt, cnt_box.x + (cnt_box.w - cw) / 2,
                                        cnt_box.y + (cnt_box.h - font_cell_height(FontSize::Px10)) / 2,
                                        team_full ? accent : kTextMuted, FontSize::Px10, cnt_box.w - 2);

            const uint8_t other_team = (team_id == sim::kSeatTeam1) ? sim::kSeatTeam2 : sim::kSeatTeam1;
            for (uint8_t c = 0; c < 4; ++c) {
                const bool active_seat = ((active_mask >> c) & 1u) != 0;
                const uint8_t cur = sim::seat_team_at(shown_teams, c);
                const bool selected = (cur == team_id);
                const bool on_other = (cur == other_team);
                const bool locked_full = (!selected && active_seat && team_full);
                const bool clickable = teams_editable && active_seat && (selected || !team_full);
                const bool sw_hov = clickable && hovered_.kind == hk && hovered_.sub_index == static_cast<int32_t>(c);
                const bool sw_prs = clickable && pressed_.kind == hk && pressed_.sub_index == static_cast<int32_t>(c);
                draw_team_swatch(renderer, swatches[c], c, custom_colors_, selected, on_other, locked_full,
                                 active_seat, clickable, sw_hov, sw_prs, accent, &MapSelect3D::draw_lock_icon);
            }

            const int32_t right_x = std::max({swatches[0].right(), swatches[1].right(),
                                              swatches[2].right(), swatches[3].right()}) + 6;
            const int32_t right_avail = row.right() - right_x - 4;
            if (right_avail >= 24) {
                const std::string right_txt = !pair_abbr.empty() ? pair_abbr : "Optional";
                const int32_t rtw = std::min(right_avail, renderer.get_text_width(right_txt, FontSize::Px10));
                renderer.draw_text_squeezed(right_txt, row.right() - 5 - rtw, lbl_y,
                                            !pair_abbr.empty() ? accent : kTextMuted, FontSize::Px10, right_avail);
            }

            if (team_full && row.h >= 32) {
                const std::string hint = "Max " + std::to_string(max_team) + " per team \xC2\xB7 Uncheck one to swap";
                const int32_t max_hw = std::max(40, row.w - 24);
                const int32_t hw = std::min(max_hw, renderer.get_text_width(hint, FontSize::Px10));
                const int32_t hx = row.x + (row.w - (hw + 11)) / 2;
                const int32_t hy = row.y + top_h + 1;
                draw_lock_icon(renderer, hx, hy + 1, with_alpha(kGold, 220));
                renderer.draw_text_squeezed(hint, hx + 11, hy, ColorRGBA{218, 186, 114, 225}, FontSize::Px10, max_hw);
            }
        };
        render_team_strip(lay.rule_team1_row, lay.team1_swatches, sim::kSeatTeam1, "Team 1", kEmeraldRim, HitKind::Team1Swatch);
        render_team_strip(lay.rule_team2_row, lay.team2_swatches, sim::kSeatTeam2, "Team 2", kGold, HitKind::Team2Swatch);
    }

    // Row 3: Time Limit (both Highest Score and 187 Kills run on the map's match clock, defaulting to 12 min per sim_engine.cpp)
    const int32_t t_ty = lay.rule_time_row.y + (lay.rule_time_row.h - font_cell_height(FontSize::Px12)) / 2;
    renderer.draw_text("Time Limit", lay.rule_time_row.x, t_ty, kTextSecondary, FontSize::Px12);
    const uint32_t display_minutes = (shown_minutes > 0u) ? shown_minutes : 12u;
    const std::string time_txt = std::to_string(display_minutes) + " min";
    const LayoutRect time_pill{lay.btn_mode_score.x, lay.rule_time_row.y + 1,
                               lay.btn_mode_187.right() - lay.btn_mode_score.x, lay.rule_time_row.h - 2};
    renderer.fill_rect(time_pill.x, time_pill.y, time_pill.w, time_pill.h, kGlassDeep);
    renderer.draw_rect(time_pill.x, time_pill.y, time_pill.w, time_pill.h, ColorRGBA{140, 158, 178, 52});
    const int32_t ttw = std::min(time_pill.w - 8, renderer.get_text_width(time_txt, FontSize::Px12));
    renderer.draw_text_squeezed(time_txt, time_pill.x + (time_pill.w - ttw) / 2,
                                time_pill.y + (time_pill.h - font_cell_height(FontSize::Px12)) / 2,
                                kTextPrimary, FontSize::Px12, time_pill.w - 8);

    // Row 4: Fog of War (Off | On)
    const int32_t f_ty = lay.rule_fog_row.y + (lay.rule_fog_row.h - font_cell_height(FontSize::Px12)) / 2;
    renderer.draw_text("Fog of War", lay.rule_fog_row.x, f_ty, kTextSecondary, FontSize::Px12);
    draw_pill_btn(renderer, lay.btn_fog_off, "Off", !fog_of_war_,
                  hovered_.kind == HitKind::FogOff, pressed_.kind == HitKind::FogOff,
                  can_change_rules(), kEmeraldRim, FontSize::Px12);
    draw_pill_btn(renderer, lay.btn_fog_on, "On", fog_of_war_,
                  hovered_.kind == HitKind::FogOn, pressed_.kind == HitKind::FogOn,
                  can_change_rules(), kEmeraldRim, FontSize::Px12);

    // Row 5: Ambience (local 3D atmosphere selector: Daylight .. Snow Storm)
    const int32_t l_ty = lay.rule_lighting_row.y + (lay.rule_lighting_row.h - font_cell_height(FontSize::Px12)) / 2;
    renderer.draw_text("Ambience", lay.rule_lighting_row.x, l_ty, kTextSecondary, FontSize::Px12);
    {
        const LayoutRect& lb = lay.btn_lighting;
        const bool l_enabled = can_change_lighting();
        const bool lhov = l_enabled && hovered_.kind == HitKind::LightingBtn;
        const bool lprs = l_enabled && pressed_.kind == HitKind::LightingBtn;
        const ColorRGBA lbg = !l_enabled ? ColorRGBA{14, 19, 24, 148}
                            : (lprs ? kBtnPress : (lighting_menu_open_ ? ColorRGBA{28, 38, 48, 240} : (lhov ? kBtnHover : kBtnIdle)));
        const ColorRGBA lbd = !l_enabled ? ColorRGBA{110, 124, 140, 42}
                            : ((lighting_menu_open_ || lprs || lhov) ? kGold : with_alpha(kGold, 130));
        renderer.fill_rect(lb.x, lb.y, lb.w, lb.h, lbg);
        renderer.draw_rect(lb.x, lb.y, lb.w, lb.h, lbd);
        const std::string lbl = Renderer::lighting_preset_label(lighting_preset_);
        const int32_t text_max = std::max(16, lb.w - 22);
        const int32_t lty = lb.y + (lb.h - font_cell_height(FontSize::Px12)) / 2;
        const ColorRGBA ltc = !l_enabled ? kTextMuted : (lighting_menu_open_ ? kGold : kTextPrimary);
        renderer.draw_text_squeezed(lbl, lb.x + 8, lty, ltc, FontSize::Px12, text_max);
        // Compact downward/upward dropdown chevron
        const int32_t cx = lb.right() - 10;
        const int32_t cy = lb.y + lb.h / 2;
        const ColorRGBA chev_col = l_enabled ? kGold : kTextMuted;
        if (l_enabled && lighting_menu_open_) {
            renderer.fill_rect(cx - 1, cy - 2, 2, 1, chev_col);
            renderer.fill_rect(cx - 2, cy - 1, 4, 1, chev_col);
            renderer.fill_rect(cx - 3, cy, 6, 1, chev_col);
        } else {
            renderer.fill_rect(cx - 3, cy - 1, 6, 1, chev_col);
            renderer.fill_rect(cx - 2, cy, 4, 1, chev_col);
            renderer.fill_rect(cx - 1, cy + 1, 2, 1, chev_col);
        }
    }

    // Starting lock banner, notice strip, dynamic teams summary (only when Teams mode is expanded), or lobby readiness indicator
    const std::string teams_banner = teams_expanded
        ? format_teams_summary_banner(shown_teams, active_mask, custom_colors_)
        : std::string();
    if (lobby_meta_.starting) {
        renderer.fill_rect(lay.notice_box.x, lay.notice_box.y, lay.notice_box.w, lay.notice_box.h, ColorRGBA{46, 34, 14, 232});
        renderer.draw_rect(lay.notice_box.x, lay.notice_box.y, lay.notice_box.w, lay.notice_box.h, with_alpha(kGold, 200));
        renderer.draw_text_squeezed(lobby_meta_.readiness_hint.empty() ? "Starting match..." : lobby_meta_.readiness_hint, lay.notice_box.x + 8,
                                    lay.notice_box.y + (lay.notice_box.h - font_cell_height(FontSize::Px10)) / 2,
                                    ColorRGBA{252, 224, 148, 255}, FontSize::Px10, lay.notice_box.w - 16);
    } else if (!notice_.empty()) {
        renderer.fill_rect(lay.notice_box.x, lay.notice_box.y, lay.notice_box.w, lay.notice_box.h, ColorRGBA{42, 22, 24, 210});
        renderer.draw_rect(lay.notice_box.x, lay.notice_box.y, lay.notice_box.w, lay.notice_box.h, ColorRGBA{226, 108, 98, 165});
        renderer.draw_text_squeezed(notice_, lay.notice_box.x + 8,
                                    lay.notice_box.y + (lay.notice_box.h - font_cell_height(FontSize::Px10)) / 2,
                                    ColorRGBA{255, 222, 218, 255}, FontSize::Px10, lay.notice_box.w - 16);
    } else if (!teams_banner.empty()) {
        renderer.fill_rect(lay.notice_box.x, lay.notice_box.y, lay.notice_box.w, lay.notice_box.h, ColorRGBA{14, 34, 28, 212});
        renderer.draw_rect(lay.notice_box.x, lay.notice_box.y, lay.notice_box.w, lay.notice_box.h, with_alpha(kEmeraldRim, 130));
        const int32_t bw = std::min(lay.notice_box.w - 14, renderer.get_text_width(teams_banner, FontSize::Px10));
        renderer.draw_text_squeezed(teams_banner, lay.notice_box.x + (lay.notice_box.w - bw) / 2,
                                    lay.notice_box.y + (lay.notice_box.h - font_cell_height(FontSize::Px10)) / 2,
                                    ColorRGBA{176, 240, 202, 255}, FontSize::Px10, lay.notice_box.w - 14);
    } else if (room_.networked && lobby_meta_.lobby && !lobby_meta_.readiness_hint.empty()) {
        renderer.fill_rect(lay.notice_box.x, lay.notice_box.y, lay.notice_box.w, lay.notice_box.h, ColorRGBA{16, 42, 32, 210});
        renderer.draw_rect(lay.notice_box.x, lay.notice_box.y, lay.notice_box.w, lay.notice_box.h, with_alpha(kEmeraldRim, 130));
        const int32_t hw = std::min(lay.notice_box.w - 14, renderer.get_text_width(lobby_meta_.readiness_hint, FontSize::Px10));
        renderer.draw_text_squeezed(lobby_meta_.readiness_hint, lay.notice_box.x + (lay.notice_box.w - hw) / 2,
                                    lay.notice_box.y + (lay.notice_box.h - font_cell_height(FontSize::Px10)) / 2,
                                    ColorRGBA{166, 236, 194, 255}, FontSize::Px10, lay.notice_box.w - 14);
    }

    // Guests use the same emerald control as the leader.
    const float pulse = 0.5f + 0.5f * std::sin(pulse_sec_ * 2.4f);
    const bool toggle = can_toggle_ready();
    const char* start_lbl = "START MATCH";
    if (locked_ || lobby_meta_.starting) start_lbl = "STARTING...";
    else if (toggle) start_lbl = lobby_meta_.seats[room_.my_seat].is_ready ? "Ready (Click to Unready)" : "Ready Up";
    else if (is_guest()) start_lbl = "WAITING FOR HOST...";
    else if (lobby_meta_.lobby && std::any_of(lobby_meta_.seats.begin(), lobby_meta_.seats.end(),
             [](const LobbySeatMeta& seat) { return seat.needs_ready && !seat.is_ready; })) {
        start_lbl = "NUDGE PLAYERS";
    }
    const float glow = ready_pulsing()
        ? 0.5f + 0.5f * std::cos(static_cast<float>(clock_ms_ - ready_reminder_ms_) * 0.008f) : start_glow_;
    draw_emerald_start_btn(renderer, lay.btn_start, start_lbl, glow,
                           pressed_.kind == HitKind::StartMatch, can_start_match() || toggle, pulse);

    if (ready_pulsing()) {
        const auto gold = lerp_color({255, 159, 15, 255}, {255, 232, 100, 255}, glow);
        const auto& b = lay.btn_start;
        for (int pad = 1; pad <= 9; ++pad) {
            const auto alpha = static_cast<uint8_t>(pad <= 2 ? 255 : static_cast<float>(10 - pad) * (8.0f + 16.0f * glow));
            renderer.draw_rect(b.x - pad, b.y - pad, b.w + 2 * pad, b.h + 2 * pad, with_alpha(gold, alpha));
        }

        const int32_t w = std::min(420, std::max(32, canvas_w - 24));
        const int32_t x = (canvas_w - w) / 2;
        const int32_t y = lay.header_bar.y;
        renderer.fill_rect(x - 3, y - 3, w + 6, 48, ColorRGBA{43, 23, 4, 245});
        renderer.fill_rect(x, y, w, 42, gold);
        renderer.draw_rect(x + 2, y + 2, w - 4, 38, ColorRGBA{255, 248, 189, 220});
        const std::string alert = "Host nudged you - click READY!";
        const int32_t tw = std::min(w - 20, renderer.get_text_width(alert, FontSize::Px20));
        renderer.draw_text_squeezed(alert, x + (w - tw) / 2, y + 11, ColorRGBA{46, 23, 0, 255}, FontSize::Px20, tw);
    }

    // 7. Ambience dropdown popover and Custom Colony Color Popover overlay when active
    if (lighting_menu_open_ && can_change_lighting()) {
        draw_glass_card(renderer, lay.lighting_menu_card, ColorRGBA{12, 17, 24, 246}, kGold);
        for (size_t i = 0; i < lay.lighting_menu_rows.size(); ++i) {
            const LayoutRect& mr = lay.lighting_menu_rows[i];
            const auto preset = static_cast<render3d::LightingPreset>(i);
            const bool is_sel = (preset == lighting_preset_);
            const bool is_hov = (hovered_.kind == HitKind::LightingOption && hovered_.row_index == static_cast<int32_t>(i));
            if (is_sel) {
                renderer.fill_rect(mr.x, mr.y, mr.w, mr.h, ColorRGBA{214, 162, 54, 238});
            } else if (is_hov) {
                renderer.fill_rect(mr.x, mr.y, mr.w, mr.h, ColorRGBA{34, 48, 64, 232});
            }
            const ColorRGBA tc = is_sel ? ColorRGBA{10, 14, 18, 255} : (is_hov ? ColorRGBA{255, 255, 255, 255} : kTextPrimary);
            const int32_t mty = mr.y + (mr.h - font_cell_height(FontSize::Px12)) / 2;
            renderer.draw_text_squeezed(Renderer::lighting_preset_label(preset), mr.x + 8, mty, tc, FontSize::Px12, std::max(16, mr.w - 14));
        }
    }
    render_color_popover(renderer, lay, caret_on);

    renderer.set_origin(0, 0);
    renderer.set_alpha_scale(255);

    // 8. Full-screen Discord Sign-In Handoff Modal overlay when active (Preview 4)
    if (hub_enabled_ && hub_chat_.is_login_modal_open()) {
        hub_chat_.render_login_modal(renderer, canvas_w, canvas_h);
    }
}

}  // namespace ants::app::ui_3d
