#include "ants_app/start_menu_3d.hpp"

#include <algorithm>
#include <cmath>

#include "ants_app/text_layout.hpp"

namespace ants::app::ui_3d {

namespace {

using assets::ColorRGBA;

// Cohesive dark-glass + warm gold + emerald palette matching Hud3D.
constexpr ColorRGBA kGlassCard{14, 19, 24, 224};
constexpr ColorRGBA kGlassDeep{9, 13, 18, 238};
constexpr ColorRGBA kGlassBorder{160, 178, 198, 72};
constexpr ColorRGBA kGlassTopGlint{255, 255, 255, 30};
constexpr ColorRGBA kGlassShadow{4, 7, 10, 188};

constexpr ColorRGBA kGold{240, 188, 86, 255};
constexpr ColorRGBA kEmeraldBase{22, 138, 74, 244};
constexpr ColorRGBA kEmeraldHover{32, 168, 92, 252};
constexpr ColorRGBA kEmeraldPress{16, 108, 58, 252};
constexpr ColorRGBA kEmeraldRim{112, 244, 168, 235};
constexpr ColorRGBA kEmeraldGlow{42, 214, 118, 78};

constexpr ColorRGBA kBtnIdle{14, 19, 24, 214};
constexpr ColorRGBA kBtnHover{26, 36, 46, 236};
constexpr ColorRGBA kBtnPress{10, 14, 19, 244};
constexpr ColorRGBA kCrimsonRim{226, 86, 92, 215};

constexpr ColorRGBA kTextPrimary{244, 247, 250, 255};
constexpr ColorRGBA kTextSecondary{184, 196, 210, 235};
constexpr ColorRGBA kTextMuted{132, 146, 162, 200};

constexpr std::array<ColorRGBA, 4> kTeamAccent = {{
    ColorRGBA{56, 208, 118, 255},
    ColorRGBA{234, 78, 86, 255},
    ColorRGBA{82, 152, 252, 255},
    ColorRGBA{176, 184, 198, 255},
}};

ColorRGBA with_alpha(ColorRGBA c, uint8_t a) noexcept {
    return ColorRGBA{c.r, c.g, c.b, a};
}

ColorRGBA lerp_color(ColorRGBA a, ColorRGBA b, float t) noexcept {
    const float u = std::clamp(t, 0.0f, 1.0f);
    auto ch = [u](uint8_t x, uint8_t y) -> uint8_t {
        return static_cast<uint8_t>(std::clamp(static_cast<int32_t>(std::lround(x + (y - x) * u)), 0, 255));
    };
    return ColorRGBA{ch(a.r, b.r), ch(a.g, b.g), ch(a.b, b.b), ch(a.a, b.a)};
}

void draw_glass_panel(IRenderer& renderer, const LayoutRect& r,
                      ColorRGBA fill = kGlassCard, ColorRGBA border = kGlassBorder) {
    if (r.w <= 2 || r.h <= 2) return;
    renderer.fill_rect(r.x - 1, r.y - 1, r.w + 2, r.h + 2, kGlassShadow);
    renderer.fill_rect(r.x + 2, r.bottom(), r.w - 4, 3, ColorRGBA{3, 5, 8, 130});
    renderer.fill_rect(r.x, r.y, r.w, r.h, fill);
    renderer.draw_rect(r.x, r.y, r.w, r.h, border);
    if (r.w > 4) {
        renderer.fill_rect(r.x + 1, r.y + 1, r.w - 2, 1, kGlassTopGlint);
    }
}

void draw_fallback_backdrop(IRenderer& renderer, int32_t cw, int32_t ch) {
    // Graceful dark forest gradient fallback when no live 3D world was drawn (e.g. headless unit tests).
    renderer.fill_rect(0, 0, cw, ch, ColorRGBA{12, 22, 18, 255});
    renderer.fill_rect(0, 0, cw, ch / 2, ColorRGBA{18, 34, 24, 180});
}

void draw_left_scrim(IRenderer& renderer, int32_t cw, int32_t ch) {
    // Smooth horizontal dark gradient scrim across the left 44% for effortless contrast behind logo + buttons.
    const int32_t scrim_w = std::max(280, (cw * 46) / 100);
    constexpr int32_t kBands = 72;
    for (int32_t i = 0; i < kBands; ++i) {
        const float u = (static_cast<float>(i) + 0.5f) / static_cast<float>(kBands);
        const float inv = 1.0f - u;
        const uint8_t alpha = static_cast<uint8_t>(std::lround(196.0f * inv * inv));
        if (alpha == 0) continue;
        const int32_t bx0 = (scrim_w * i) / kBands;
        const int32_t bx1 = std::min(cw, (scrim_w * (i + 1)) / kBands);
        if (bx1 > bx0) renderer.fill_rect(bx0, 0, bx1 - bx0, ch, ColorRGBA{6, 10, 14, alpha});
    }
    // Subtle bottom edge vignette strip.
    const int32_t bot_h = std::max(36, ch / 10);
    constexpr int32_t kBotBands = 24;
    for (int32_t i = 0; i < kBotBands; ++i) {
        const float u = static_cast<float>(i + 1) / static_cast<float>(kBotBands);
        const uint8_t a = static_cast<uint8_t>(std::lround(96.0f * u * u));
        const int32_t y0 = ch - bot_h + (bot_h * i) / kBotBands;
        const int32_t y1 = ch - bot_h + (bot_h * (i + 1)) / kBotBands;
        if (y1 > y0) renderer.fill_rect(0, y0, cw, y1 - y0, ColorRGBA{4, 7, 10, a});
    }
}

void draw_team_dot(IRenderer& renderer, int32_t cx, int32_t cy, uint8_t team) {
    const ColorRGBA rim = kTeamAccent[static_cast<size_t>(team & 3u)];
    renderer.fill_rect(cx - 4, cy - 5, 8, 10, ColorRGBA{4, 7, 10, 220});
    renderer.fill_rect(cx - 5, cy - 4, 10, 8, ColorRGBA{4, 7, 10, 220});
    renderer.fill_rect(cx - 3, cy - 4, 6, 8, rim);
    renderer.fill_rect(cx - 4, cy - 3, 8, 6, rim);
    renderer.fill_rect(cx - 1, cy - 3, 2, 1, ColorRGBA{255, 255, 255, 165});
}

void draw_primary_button(IRenderer& renderer, const LayoutRect& r, const std::string& label,
                         float glow, bool pressed, float pulse, FontSize font) {
    if (r.w <= 2 || r.h <= 2) return;
    // Outer emerald glow halo.
    const float halo_f = std::clamp(0.45f + 0.55f * glow + 0.14f * pulse, 0.0f, 1.0f);
    const uint8_t outer_a = static_cast<uint8_t>(std::lround(44.0f * halo_f));
    const uint8_t inner_a = static_cast<uint8_t>(std::lround(92.0f * halo_f));
    renderer.fill_rect(r.x - 3, r.y - 3, r.w + 6, r.h + 6, with_alpha(kEmeraldGlow, outer_a));
    renderer.fill_rect(r.x - 1, r.y - 1, r.w + 2, r.h + 2, with_alpha(kEmeraldRim, inner_a));

    const ColorRGBA bg = pressed ? kEmeraldPress : lerp_color(kEmeraldBase, kEmeraldHover, glow);
    renderer.fill_rect(r.x, r.y, r.w, r.h, bg);
    // Subtle lighter emerald upper-half gradient sheen.
    if (!pressed && r.h > 8) {
        const uint8_t sheen_a = static_cast<uint8_t>(std::lround(26.0f + 22.0f * glow));
        renderer.fill_rect(r.x + 1, r.y + 1, r.w - 2, r.h / 2 - 1, ColorRGBA{164, 255, 202, sheen_a});
    }
    renderer.draw_rect(r.x, r.y, r.w, r.h, pressed ? kEmeraldRim : lerp_color(ColorRGBA{78, 224, 144, 220}, kEmeraldRim, glow));
    if (r.w > 4) {
        renderer.fill_rect(r.x + 1, r.y + 1, r.w - 2, 1, ColorRGBA{218, 255, 232, pressed ? uint8_t{45} : uint8_t{110}});
    }

    const int32_t max_w = std::max(8, r.w - 24);
    const int32_t tw = std::min(max_w, renderer.get_text_width(label, font));
    const int32_t th = font_cell_height(font);
    const int32_t tx = r.x + (r.w - tw) / 2;
    const int32_t ty = r.y + (r.h - th) / 2 + (pressed ? 1 : 0);
    renderer.draw_text_squeezed(label, tx + 1, ty + 1, ColorRGBA{6, 36, 18, 200}, font, max_w);
    renderer.draw_text_squeezed(label, tx, ty, ColorRGBA{255, 255, 255, 255}, font, max_w);
}

void draw_glass_menu_button(IRenderer& renderer, const LayoutRect& r, const std::string& label,
                            float glow, bool pressed, bool accent_gold, bool destructive, FontSize font) {
    if (r.w <= 2 || r.h <= 2) return;
    const ColorRGBA accent = accent_gold ? kGold : (destructive ? kCrimsonRim : kGold);
    if (glow > 0.02f && !pressed) {
        const uint8_t halo_a = static_cast<uint8_t>(std::lround(46.0f * glow));
        renderer.fill_rect(r.x - 2, r.y - 2, r.w + 4, r.h + 4, with_alpha(accent, halo_a));
    }
    const ColorRGBA bg = pressed ? kBtnPress : lerp_color(kBtnIdle, kBtnHover, glow);
    const ColorRGBA border = pressed
        ? accent
        : lerp_color(accent_gold ? with_alpha(kGold, 155) : kGlassBorder, with_alpha(accent, 220), glow);
    renderer.fill_rect(r.x, r.y, r.w, r.h, bg);
    renderer.draw_rect(r.x, r.y, r.w, r.h, border);
    // Left vertical accent bar that lights up smoothly on hover/selection.
    if (glow > 0.05f || accent_gold) {
        const uint8_t bar_a = accent_gold ? uint8_t{230} : static_cast<uint8_t>(std::lround(230.0f * glow));
        renderer.fill_rect(r.x + 1, r.y + 1, 3, r.h - 2, with_alpha(accent, bar_a));
    }
    if (!pressed && r.w > 4) {
        const uint8_t glint = static_cast<uint8_t>(std::lround(22.0f + 26.0f * glow));
        renderer.fill_rect(r.x + 1, r.y + 1, r.w - 2, 1, ColorRGBA{255, 255, 255, glint});
    }

    const ColorRGBA text_col = pressed ? accent
                                       : (accent_gold ? kGold : lerp_color(kTextPrimary, ColorRGBA{255, 255, 255, 255}, glow));
    const int32_t max_w = std::max(8, r.w - 28);
    const int32_t th = font_cell_height(font);
    const int32_t tx = r.x + 18;
    const int32_t ty = r.y + (r.h - th) / 2 + (pressed ? 1 : 0);
    renderer.draw_text_squeezed(label, tx, ty, text_col, font, max_w);
}

bool is_primary_sub_button(MenuId id) noexcept {
    return id == MenuId::Host || id == MenuId::Join || id == MenuId::Continue || id == MenuId::EnterRoom;
}

void draw_logo_dirt_particles(IRenderer& renderer, const LogoDirtParticles& particles,
                              const LayoutRect& logo_rect, int32_t max_bottom_y) {
    if (logo_rect.w <= 0 || logo_rect.h <= 0) return;
    for (const LogoParticle& p : particles.particles()) {
        LogoParticleQuad q{};
        if (!particles.evaluate_quad(p, logo_rect, max_bottom_y, q)) continue;
        if (q.kind == LogoParticleKind::DustMote && q.w >= 2 && q.a >= 40u) {
            // Ultra-soft sunlit atmospheric halo behind 2x2 golden dust motes.
            const uint8_t halo_a = static_cast<uint8_t>(std::max<int32_t>(10, static_cast<int32_t>(q.a) / 5));
            renderer.fill_rect(q.x - 1, q.y - 1, q.w + 2, q.h + 2, ColorRGBA{q.r, q.g, q.b, halo_a});
        }
        renderer.fill_rect(q.x, q.y, q.w, q.h, ColorRGBA{q.r, q.g, q.b, q.a});
        if (q.kind == LogoParticleKind::DirtCrumb && q.w >= 3 && q.h >= 3 && q.a >= 48u) {
            const auto lift = [](uint8_t c, int32_t d) -> uint8_t {
                return static_cast<uint8_t>(std::min<int32_t>(255, static_cast<int32_t>(c) + d));
            };
            const uint8_t glint_a = static_cast<uint8_t>((static_cast<int32_t>(q.a) * 65) / 100);
            renderer.fill_rect(q.x, q.y, 1, 1, ColorRGBA{lift(q.r, 34), lift(q.g, 28), lift(q.b, 20), glint_a});
        }
    }
}

}  // namespace

std::string StartMenu3D::asset_path(const char* rel) const {
    if (rel == nullptr) return {};
    return data_root_.empty() ? std::string(rel) : (data_root_ + rel);
}

void StartMenu3D::enter(const StartMenu& menu, bool animate) noexcept {
    last_panel_ = menu.panel();
    hovered_main_ = MainButtonId::Count;
    pressed_main_ = MainButtonId::Count;
    sub_pressed_ = MenuId::None;
    hover_glow_.fill(0.0f);
    selected_main_ = menu.rejoin().has_value() ? MainButtonId::Rejoin : MainButtonId::SinglePlayer;
    main_since_ms_ = clock_ms_;
    logo_particles_.reset(true);
    if (animate) transition_.trigger(-1.0f);
    else transition_.snap_complete();
}

void StartMenu3D::update(float dt_seconds, const StartMenu& menu) noexcept {
    const float dt = std::clamp(dt_seconds, 0.0f, 0.25f);
    clock_ms_ += static_cast<double>(dt) * 1000.0;
    pulse_sec_ += dt;
    transition_.update(dt);
    if (menu.panel() == MenuPanel::Main) {
        logo_particles_.update(dt);
    }

    if (menu.panel() != last_panel_) {
        const float dir = (menu.panel() == MenuPanel::Main) ? -1.0f : 1.0f;
        last_panel_ = menu.panel();
        pressed_main_ = MainButtonId::Count;
        sub_pressed_ = MenuId::None;
        if (menu.panel() == MenuPanel::Main) {
            main_since_ms_ = clock_ms_;
            ensure_valid_main_selection(menu);
        }
        transition_.trigger(dir);
    }

    // Smooth hover/selection glow interpolation (~130 ms response).
    const float rate = dt * 8.0f;
    for (size_t i = 0; i < kMainCount; ++i) {
        const MainButtonId id = static_cast<MainButtonId>(i);
        const bool lit = (menu.panel() == MenuPanel::Main) && (hovered_main_ == id || selected_main_ == id);
        const float target = lit ? 1.0f : 0.0f;
        if (hover_glow_[i] < target) hover_glow_[i] = std::min(target, hover_glow_[i] + rate);
        else if (hover_glow_[i] > target) hover_glow_[i] = std::max(target, hover_glow_[i] - rate);
    }
}

std::vector<MainButtonId> StartMenu3D::visible_main_ids(const StartMenu& menu) const {
    std::vector<MainButtonId> ids;
    ids.reserve(kMainCount);
    if (menu.rejoin().has_value()) ids.push_back(MainButtonId::Rejoin);
    ids.push_back(MainButtonId::SinglePlayer);
    ids.push_back(MainButtonId::HostOnline);
    ids.push_back(MainButtonId::JoinWithCode);
    ids.push_back(MainButtonId::Options);
    ids.push_back(MainButtonId::Quit);
    return ids;
}

void StartMenu3D::ensure_valid_main_selection(const StartMenu& menu) noexcept {
    if (selected_main_ == MainButtonId::Rejoin && !menu.rejoin().has_value()) {
        selected_main_ = MainButtonId::SinglePlayer;
    }
}

void StartMenu3D::compute_main_layout(int32_t canvas_w, int32_t canvas_h, const StartMenu& menu,
                                      LayoutRect& out_logo,
                                      std::vector<MainButtonLayout>& out_buttons,
                                      LayoutRect& out_notice,
                                      LayoutRect& out_version_pill) const {
    out_buttons.clear();
    out_notice = LayoutRect{};

    const int32_t left_x = std::max(28, canvas_w / 22);
    const int32_t stack_w = std::clamp((canvas_w * 26) / 100, 210, 290);
    const int32_t logo_w = std::clamp((canvas_w * 32) / 100, 240, 360);
    const int32_t logo_h = (logo_w * 40) / 100;  // generous container; render() preserves exact natural logo aspect
    const int32_t logo_y = std::max(20, (canvas_h * 7) / 100);
    out_logo = LayoutRect{left_x - 4, logo_y, logo_w, logo_h};

    const bool has_rejoin = menu.rejoin().has_value();
    const int32_t primary_h = std::clamp(canvas_h / 12, 38, 48);
    const int32_t btn_h = std::clamp(canvas_h / 14, 32, 40);
    const int32_t gap = std::clamp(canvas_h / 54, 8, 12);

    int32_t y = out_logo.bottom() + std::clamp(canvas_h / 24, 18, 28);
    const int32_t total_stack_h = (has_rejoin ? (btn_h + gap) : 0) + primary_h + gap + 4 * (btn_h + gap) - gap;
    const int32_t max_bottom = canvas_h - 42;
    if (y + total_stack_h > max_bottom) {
        y = std::max(out_logo.bottom() + 10, max_bottom - total_stack_h);
    }

    if (has_rejoin) {
        const std::string code_label = "Rejoin (" + room_code_display(menu.rejoin()->room) + ")";
        out_buttons.push_back(MainButtonLayout{MainButtonId::Rejoin, LayoutRect{left_x, y, stack_w, btn_h},
                                               code_label, {}, false, true, false});
        y += btn_h + gap;
    }

    out_buttons.push_back(MainButtonLayout{MainButtonId::SinglePlayer, LayoutRect{left_x, y, stack_w, primary_h},
                                           "Single Player", {}, true, false, false});
    y += primary_h + gap + 2;

    out_buttons.push_back(MainButtonLayout{MainButtonId::HostOnline, LayoutRect{left_x, y, stack_w, btn_h},
                                           "Host Online", {}, false, false, false});
    y += btn_h + gap;

    out_buttons.push_back(MainButtonLayout{MainButtonId::JoinWithCode, LayoutRect{left_x, y, stack_w, btn_h},
                                           "Join with Code", {}, false, false, false});
    y += btn_h + gap;

    out_buttons.push_back(MainButtonLayout{MainButtonId::Options, LayoutRect{left_x, y, stack_w, btn_h},
                                           "Options", {}, false, false, false});
    y += btn_h + gap;

    out_buttons.push_back(MainButtonLayout{MainButtonId::Quit, LayoutRect{left_x, y, stack_w, btn_h},
                                           "Quit", {}, false, false, true});
    y += btn_h + gap;

    if (!menu.message().empty()) {
        const int32_t notice_w = std::min(canvas_w - left_x * 2, stack_w + 90);
        out_notice = LayoutRect{left_x, std::min(y + 4, canvas_h - 54), notice_w, 34};
    }

    const int32_t pill_w = 104;
    const int32_t pill_h = 24;
    out_version_pill = LayoutRect{canvas_w - pill_w - 14, canvas_h - pill_h - 12, pill_w, pill_h};
}

void StartMenu3D::compute_subpanel_layout(int32_t canvas_w, int32_t canvas_h, const StartMenu& menu,
                                          LayoutRect& out_card,
                                          std::string& out_title,
                                          std::vector<SubControlLayout>& out_controls,
                                          std::string& out_hint,
                                          std::string& out_server) const {
    out_controls.clear();
    out_title.clear();
    out_hint.clear();
    out_server.clear();

    const std::vector<MenuElement> elems = menu.elements();
    const int32_t card_w = std::clamp((canvas_w * 52) / 100, 420, 540);
    const int32_t pad_x = 24;
    const int32_t inner_w = card_w - pad_x * 2;

    // Collect logical rows from StartMenu::elements() while preserving Tab/control order.
    struct RowEntry {
        MenuElement elem;
        bool has_portrait{false};
        uint8_t portrait_team{0};
    };
    std::vector<RowEntry> rows;
    bool pending_portrait = false;
    uint8_t pending_team = 0;

    for (const MenuElement& e : elems) {
        if (e.kind == MenuKind::Title) {
            out_title = e.text;
            continue;
        }
        if (e.group == MenuGroup::Bottom && e.kind == MenuKind::Text) {
            if (e.text.rfind("Server:", 0) == 0) out_server = e.text;
            else if (out_hint.empty()) out_hint = e.text;
            continue;
        }
        if (e.kind == MenuKind::Portrait) {
            pending_portrait = true;
            pending_team = e.team;
            continue;
        }
        RowEntry entry{e, pending_portrait, pending_team};
        pending_portrait = false;
        rows.push_back(std::move(entry));
    }

    // Measure required vertical height cleanly.
    auto row_height = [](const MenuElement& e) -> int32_t {
        switch (e.kind) {
            case MenuKind::Code:   return 54;
            case MenuKind::Notice: return 34;
            case MenuKind::Text:   return 22;
            case MenuKind::Field:  return 34;
            case MenuKind::Cycler: return 34;
            case MenuKind::Button: return is_primary_sub_button(e.id) ? 40 : 34;
            default:               return 28;
        }
    };

    const int32_t header_h = 50;
    const int32_t footer_h = (!out_server.empty() || !out_hint.empty()) ? 34 : 16;
    int32_t content_h = 0;
    for (size_t i = 0; i < rows.size(); ++i) {
        content_h += row_height(rows[i].elem) + 8;
    }
    const int32_t card_h = std::min(canvas_h - 36, header_h + content_h + footer_h + 10);
    const int32_t card_x = (canvas_w - card_w) / 2;
    const int32_t card_y = (canvas_h - card_h) / 2;
    out_card = LayoutRect{card_x, card_y, card_w, card_h};

    int32_t cur_y = card_y + header_h + 6;
    const int32_t max_y = card_y + card_h - footer_h;
    const int32_t avail_h = std::max(80, max_y - cur_y);
    const float compress = (content_h > avail_h && content_h > 0) ? (static_cast<float>(avail_h) / static_cast<float>(content_h)) : 1.0f;

    for (const RowEntry& r : rows) {
        const int32_t base_h = row_height(r.elem);
        const int32_t h = std::max(20, static_cast<int32_t>(std::floor(static_cast<float>(base_h) * compress)));
        const int32_t gap = std::max(4, static_cast<int32_t>(std::floor(8.0f * compress)));

        SubControlLayout ctrl{};
        ctrl.id = r.elem.id;
        ctrl.kind = r.elem.kind;
        ctrl.rect = LayoutRect{card_x + pad_x, cur_y, inner_w, h};
        ctrl.text = r.elem.text;
        ctrl.value = r.elem.value;
        ctrl.tone = r.elem.tone;
        ctrl.selected = r.elem.selected;
        ctrl.pressed = r.elem.pressed;
        ctrl.caret = r.elem.caret;
        ctrl.all_selected = r.elem.all_selected;
        ctrl.team = r.has_portrait ? r.portrait_team : uint8_t{255};
        ctrl.primary = (r.elem.kind == MenuKind::Button && is_primary_sub_button(r.elem.id));
        out_controls.push_back(std::move(ctrl));
        cur_y += h + gap;
    }
}

void StartMenu3D::open_start_menu_panel(StartMenu& menu, MenuId trigger_id) {
    MenuElement el{};
    if (!menu.find_element(trigger_id, el)) return;
    const int32_t cx = el.rect.x + el.rect.w / 2;
    const int32_t cy = el.rect.y + el.rect.h / 2;
    menu.on_mouse_move(cx, cy);
    menu.on_mouse_down(cx, cy, SDL_BUTTON_LEFT);
    menu.on_mouse_up(cx, cy, SDL_BUTTON_LEFT);
}

StartMenuAction StartMenu3D::activate_main_button(MainButtonId id, StartMenu& menu) {
    switch (id) {
        case MainButtonId::Rejoin:
            open_start_menu_panel(menu, MenuId::Rejoin);
            return StartMenuAction::None;
        case MainButtonId::SinglePlayer:
            return StartMenuAction::EnterSingleMapSelect;
        case MainButtonId::HostOnline:
            open_start_menu_panel(menu, MenuId::HostOnline);
            return StartMenuAction::None;
        case MainButtonId::JoinWithCode:
            open_start_menu_panel(menu, MenuId::JoinWithCode);
            return StartMenuAction::None;
        case MainButtonId::Options:
            return StartMenuAction::OpenOptions;
        case MainButtonId::Quit:
            return StartMenuAction::Quit;
        case MainButtonId::Count:
            break;
    }
    return StartMenuAction::None;
}

bool StartMenu3D::forward_subpanel_mouse(int32_t x, int32_t y, int32_t canvas_w, int32_t canvas_h,
                                         StartMenu& menu, uint8_t event_kind, uint8_t button) {
    LayoutRect card{};
    std::string title, hint, server;
    std::vector<SubControlLayout> controls;
    compute_subpanel_layout(canvas_w, canvas_h, menu, card, title, controls, hint, server);

    MenuId hit = MenuId::None;
    for (const SubControlLayout& c : controls) {
        if (c.id != MenuId::None && c.rect.contains(x, y)) {
            hit = c.id;
            break;
        }
    }

    int32_t tx = -100;
    int32_t ty = -100;
    if (hit != MenuId::None) {
        MenuElement orig{};
        if (menu.find_element(hit, orig)) {
            tx = orig.rect.x + orig.rect.w / 2;
            ty = orig.rect.y + orig.rect.h / 2;
        }
    }

    if (event_kind == 0) {
        menu.on_mouse_move(tx, ty);
        return hit != MenuId::None;
    }
    if (event_kind == 1) {
        menu.on_mouse_move(tx, ty);
        sub_pressed_ = hit;
        return menu.on_mouse_down(tx, ty, button);
    }
    menu.on_mouse_move(tx, ty);
    menu.on_mouse_up(tx, ty, button);
    sub_pressed_ = MenuId::None;
    return hit != MenuId::None;
}

void StartMenu3D::on_mouse_move(int32_t x, int32_t y, int32_t canvas_w, int32_t canvas_h, StartMenu& menu) {
    if (menu.panel() != MenuPanel::Main) {
        forward_subpanel_mouse(x, y, canvas_w, canvas_h, menu, 0, 0);
        return;
    }
    LayoutRect logo{}, notice{}, ver{};
    std::vector<MainButtonLayout> buttons;
    compute_main_layout(canvas_w, canvas_h, menu, logo, buttons, notice, ver);

    hovered_main_ = MainButtonId::Count;
    for (const MainButtonLayout& b : buttons) {
        if (b.rect.contains(x, y)) {
            hovered_main_ = b.id;
            selected_main_ = b.id;
            break;
        }
    }
}

bool StartMenu3D::on_mouse_down(int32_t x, int32_t y, uint8_t button, int32_t canvas_w, int32_t canvas_h, StartMenu& menu) {
    if (menu.panel() != MenuPanel::Main) {
        return forward_subpanel_mouse(x, y, canvas_w, canvas_h, menu, 1, button);
    }
    if (button != SDL_BUTTON_LEFT) return false;

    LayoutRect logo{}, notice{}, ver{};
    std::vector<MainButtonLayout> buttons;
    compute_main_layout(canvas_w, canvas_h, menu, logo, buttons, notice, ver);

    pressed_main_ = MainButtonId::Count;
    for (const MainButtonLayout& b : buttons) {
        if (b.rect.contains(x, y)) {
            hovered_main_ = b.id;
            selected_main_ = b.id;
            pressed_main_ = b.id;
            return true;
        }
    }
    return false;
}

StartMenuAction StartMenu3D::on_mouse_up(int32_t x, int32_t y, uint8_t button, int32_t canvas_w, int32_t canvas_h, StartMenu& menu) {
    if (menu.panel() != MenuPanel::Main) {
        forward_subpanel_mouse(x, y, canvas_w, canvas_h, menu, 2, button);
        return StartMenuAction::None;
    }
    if (button != SDL_BUTTON_LEFT) return StartMenuAction::None;

    const MainButtonId was_pressed = pressed_main_;
    pressed_main_ = MainButtonId::Count;
    if (was_pressed == MainButtonId::Count) return StartMenuAction::None;

    LayoutRect logo{}, notice{}, ver{};
    std::vector<MainButtonLayout> buttons;
    compute_main_layout(canvas_w, canvas_h, menu, logo, buttons, notice, ver);
    for (const MainButtonLayout& b : buttons) {
        if (b.id == was_pressed && b.rect.contains(x, y)) {
            return activate_main_button(was_pressed, menu);
        }
    }
    return StartMenuAction::None;
}

StartMenuAction StartMenu3D::on_key(SDL_Keycode key, uint16_t modifiers, bool repeat, StartMenu& menu) {
    if (menu.panel() != MenuPanel::Main) {
        menu.on_key(key, modifiers, repeat);
        return StartMenuAction::None;
    }

    const std::vector<MainButtonId> ids = visible_main_ids(menu);
    if (ids.empty()) return StartMenuAction::None;
    ensure_valid_main_selection(menu);

    auto find_index = [&]() -> size_t {
        for (size_t i = 0; i < ids.size(); ++i) {
            if (ids[i] == selected_main_) return i;
        }
        return 0;
    };

    if (key == SDLK_UP || (key == SDLK_TAB && (modifiers & KMOD_SHIFT) != 0)) {
        const size_t idx = find_index();
        selected_main_ = ids[(idx + ids.size() - 1) % ids.size()];
        return StartMenuAction::None;
    }
    if (key == SDLK_DOWN || key == SDLK_TAB) {
        const size_t idx = find_index();
        selected_main_ = ids[(idx + 1) % ids.size()];
        return StartMenuAction::None;
    }
    if (repeat) return StartMenuAction::None;

    const bool settled = (clock_ms_ - main_since_ms_) >= static_cast<double>(StartMenu::kSettleMs);
    if (key == SDLK_RETURN || key == SDLK_KP_ENTER || key == SDLK_SPACE) {
        if (!settled) return StartMenuAction::None;
        return activate_main_button(selected_main_, menu);
    }
    if (key == SDLK_ESCAPE) {
        if (!settled) return StartMenuAction::None;
        return StartMenuAction::Quit;
    }
    return StartMenuAction::None;
}

void StartMenu3D::on_text(const std::string& text, StartMenu& menu) {
    if (menu.panel() != MenuPanel::Main) {
        menu.on_text(text);
    }
}

void StartMenu3D::render(IRenderer& renderer, int32_t canvas_w, int32_t canvas_h, const StartMenu& menu,
                         bool has_live_backdrop) const {
    if (canvas_w <= 0 || canvas_h <= 0) return;

    // 1. Live 3D perspective fly-over world is already rendered behind us when has_live_backdrop is true.
    if (!has_live_backdrop) {
        draw_fallback_backdrop(renderer, canvas_w, canvas_h);
    }

    const int32_t slide_dx = transition_.slide_offset_px();
    const int32_t panel_alpha = transition_.alpha_u8();

    if (menu.panel() == MenuPanel::Main) {
        draw_left_scrim(renderer, canvas_w, canvas_h);

        LayoutRect logo{}, notice{}, ver_pill{};
        std::vector<MainButtonLayout> buttons;
        compute_main_layout(canvas_w, canvas_h, menu, logo, buttons, notice, ver_pill);

        renderer.set_origin(slide_dx, 0);
        renderer.set_alpha_scale(panel_alpha);

        // 2. Reimagined 3D "ants!" emblem fitted at its exact natural aspect ratio (strictly zero subtitle / zero 1998 reuse).
        const std::string logo_file = asset_path(kAntsLogoAsset);
        int32_t draw_x = logo.x;
        int32_t draw_y = logo.y;
        int32_t draw_w = logo.w;
        int32_t draw_h = logo.h;
        int32_t iw = 0;
        int32_t ih = 0;
        if (renderer.query_png_size(logo_file, iw, ih) && iw > 0 && ih > 0) {
            const double scale = std::min(static_cast<double>(logo.w) / static_cast<double>(iw),
                                          static_cast<double>(logo.h) / static_cast<double>(ih));
            draw_w = std::max(1, static_cast<int32_t>(std::lround(static_cast<double>(iw) * scale)));
            draw_h = std::max(1, static_cast<int32_t>(std::lround(static_cast<double>(ih) * scale)));
            draw_y = logo.y + (logo.h - draw_h) / 2;
        }
        if (!renderer.draw_png_file(logo_file, draw_x, draw_y, draw_w, draw_h)) {
            // Clean typographic fallback if logo PNG is missing.
            renderer.draw_text("ants!", logo.x + 12, logo.y + 18, kGold, FontSize::Px35);
        }
        if (panel_alpha > 0) {
            const LayoutRect logo_draw{draw_x, draw_y, draw_w, draw_h};
            const int32_t max_particle_y = buttons.empty()
                ? (logo_draw.bottom() + 24)
                : std::max(logo_draw.bottom() + 4, buttons.front().rect.y - 4);
            draw_logo_dirt_particles(renderer, logo_particles_, logo_draw, max_particle_y);
        }

        // 3. Left-third dark-glass button stack.
        const float pulse = 0.5f + 0.5f * std::sin(pulse_sec_ * 2.4f);
        for (const MainButtonLayout& b : buttons) {
            const float glow = hover_glow(b.id);
            const bool is_pressed = (pressed_main_ == b.id);
            if (b.primary) {
                draw_primary_button(renderer, b.rect, b.label, glow, is_pressed, pulse, FontSize::Px18);
            } else {
                draw_glass_menu_button(renderer, b.rect, b.label, glow, is_pressed,
                                       b.accent_gold, b.destructive, FontSize::Px14);
            }
        }

        // Optional status / disconnect notice banner below buttons.
        if (notice.w > 0 && notice.h > 0 && !menu.message().empty()) {
            draw_glass_panel(renderer, notice, ColorRGBA{36, 16, 20, 224}, with_alpha(kCrimsonRim, 185));
            const int32_t ty = notice.y + (notice.h - font_cell_height(FontSize::Px12)) / 2;
            renderer.draw_text_squeezed(menu.message(), notice.x + 12, ty, ColorRGBA{255, 214, 214, 255},
                                        FontSize::Px12, std::max(16, notice.w - 24));
        }

        // Subtle navigation hint bottom-left.
        renderer.draw_text("Up / Down  ·  Enter  ·  Esc", logo.x + 6, canvas_h - 22, kTextMuted, FontSize::Px12);

        renderer.set_origin(0, 0);
        renderer.set_alpha_scale(255);

        // Subtle dark-glass version pill bottom-right aligned cleanly behind CornerPlate's version text.
        if (!version_text_.empty()) {
            const int32_t vw = renderer.get_text_width(version_text_, FontSize::Px12);
            const LayoutRect pill{canvas_w - vw - 14, canvas_h - 16, vw + 12, 16};
            renderer.fill_rect(pill.x, pill.y, pill.w, pill.h, ColorRGBA{10, 15, 20, 186});
            renderer.draw_rect(pill.x, pill.y, pill.w, pill.h, ColorRGBA{160, 178, 198, 60});
        }
        return;
    }

    // Sub-panels (Host Online, Join with Code, Single, Connecting, Room Code):
    // Dim the backdrop cleanly and draw a crisp frosted dark-glass modal card.
    renderer.fill_rect(0, 0, canvas_w, canvas_h, ColorRGBA{6, 10, 14, 156});

    LayoutRect card{};
    std::string title, hint, server;
    std::vector<SubControlLayout> controls;
    compute_subpanel_layout(canvas_w, canvas_h, menu, card, title, controls, hint, server);

    renderer.set_origin(slide_dx, 0);
    renderer.set_alpha_scale(panel_alpha);

    draw_glass_panel(renderer, card, kGlassCard, with_alpha(kGold, 118));

    // Gold header bar with subtle divider.
    renderer.fill_rect(card.x + 1, card.y + 1, card.w - 2, 44, ColorRGBA{18, 25, 33, 215});
    renderer.fill_rect(card.x + 16, card.y + 45, card.w - 32, 1, ColorRGBA{240, 188, 86, 86});
    const int32_t title_y = card.y + (44 - font_cell_height(FontSize::Px20)) / 2;
    renderer.draw_text_squeezed(title.empty() ? "ANTS" : title, card.x + 24, title_y, kGold, FontSize::Px20, card.w - 48);

    const float pulse = 0.5f + 0.5f * std::sin(pulse_sec_ * 2.4f);
    for (const SubControlLayout& c : controls) {
        const LayoutRect& r = c.rect;
        switch (c.kind) {
            case MenuKind::Text: {
                const ColorRGBA col = (c.tone == MenuTone::Bad) ? ColorRGBA{255, 138, 142, 255}
                                    : (c.tone == MenuTone::Dim) ? kTextMuted
                                                                : kTextSecondary;
                const int32_t ty = r.y + (r.h - font_cell_height(FontSize::Px12)) / 2;
                renderer.draw_text_squeezed(c.text, r.x + 2, ty, col, FontSize::Px12, std::max(16, r.w - 4));
                break;
            }
            case MenuKind::Notice: {
                const ColorRGBA bg = (c.tone == MenuTone::Bad) ? ColorRGBA{48, 18, 22, 228} : ColorRGBA{24, 34, 46, 224};
                const ColorRGBA bd = (c.tone == MenuTone::Bad) ? with_alpha(kCrimsonRim, 195) : with_alpha(kGold, 140);
                renderer.fill_rect(r.x, r.y, r.w, r.h, bg);
                renderer.draw_rect(r.x, r.y, r.w, r.h, bd);
                const int32_t ty = r.y + (r.h - font_cell_height(FontSize::Px12)) / 2;
                renderer.draw_text_squeezed(c.text, r.x + 12, ty, kTextPrimary, FontSize::Px12, std::max(16, r.w - 24));
                break;
            }
            case MenuKind::Code: {
                renderer.fill_rect(r.x, r.y, r.w, r.h, kGlassDeep);
                renderer.draw_rect(r.x, r.y, r.w, r.h, with_alpha(kGold, 200));
                const int32_t cw_text = std::min(r.w - 24, renderer.get_text_width(c.text, FontSize::Px27));
                const int32_t cx = r.x + (r.w - cw_text) / 2;
                const int32_t cy = r.y + (r.h - font_cell_height(FontSize::Px27)) / 2;
                renderer.draw_text_squeezed(c.text, cx, cy, kGold, FontSize::Px27, std::max(16, r.w - 24));
                break;
            }
            case MenuKind::Field: {
                const int32_t label_w = std::min(132, r.w / 3);
                const LayoutRect well{r.x + label_w, r.y, r.w - label_w, r.h};
                const int32_t ly = r.y + (r.h - font_cell_height(FontSize::Px14)) / 2;
                const std::string lbl = (c.id == MenuId::Code) ? "Room Code" : "Player Name";
                renderer.draw_text_squeezed(lbl, r.x + 2, ly, kTextSecondary, FontSize::Px14, label_w - 8);

                renderer.fill_rect(well.x, well.y, well.w, well.h, kGlassDeep);
                renderer.draw_rect(well.x, well.y, well.w, well.h, c.selected ? kEmeraldRim : kGlassBorder);
                const int32_t ty = well.y + (well.h - font_cell_height(FontSize::Px14)) / 2;
                if (c.all_selected && !c.text.empty()) {
                    const int32_t sw = std::min(well.w - 16, renderer.get_text_width(c.text, FontSize::Px14));
                    renderer.fill_rect(well.x + 8, well.y + 4, sw + 4, well.h - 8, ColorRGBA{36, 136, 86, 128});
                }
                const std::string shown = c.text + (c.caret ? "|" : "");
                if (!shown.empty()) {
                    renderer.draw_text_squeezed(shown, well.x + 10, ty, kTextPrimary, FontSize::Px14, std::max(12, well.w - 20));
                } else {
                    const std::string ph = (c.id == MenuId::Code) ? "Enter room code..." : "Enter name...";
                    renderer.draw_text_squeezed(ph, well.x + 10, ty, kTextMuted, FontSize::Px14, std::max(12, well.w - 20));
                }
                break;
            }
            case MenuKind::Cycler: {
                const ColorRGBA bg = c.pressed ? kBtnPress : (c.selected ? kBtnHover : kBtnIdle);
                const ColorRGBA bd = c.selected ? with_alpha(kGold, 210) : kGlassBorder;
                renderer.fill_rect(r.x, r.y, r.w, r.h, bg);
                renderer.draw_rect(r.x, r.y, r.w, r.h, bd);
                int32_t text_x = r.x + 12;
                if (c.team < 4) {
                    draw_team_dot(renderer, r.x + 14, r.y + r.h / 2, c.team);
                    text_x = r.x + 28;
                }
                const int32_t ty = r.y + (r.h - font_cell_height(FontSize::Px14)) / 2;
                renderer.draw_text_squeezed(c.text, text_x, ty, kTextSecondary, FontSize::Px14, std::max(40, r.w / 2 - 16));
                const std::string val = "<  " + c.value + "  >";
                const int32_t vw = std::min(r.w / 2, renderer.get_text_width(val, FontSize::Px14));
                renderer.draw_text_squeezed(val, r.right() - vw - 12, ty, c.selected ? kGold : kEmeraldRim, FontSize::Px14, std::max(40, r.w / 2));
                break;
            }
            case MenuKind::Button: {
                if (c.primary) {
                    draw_primary_button(renderer, r, c.text, c.selected ? 1.0f : 0.2f, c.pressed, pulse, FontSize::Px18);
                } else {
                    const bool is_copy_ok = (c.id == MenuId::Copy && menu.copied());
                    draw_glass_menu_button(renderer, r, c.text, c.selected ? 1.0f : 0.0f, c.pressed,
                                           is_copy_ok, c.id == MenuId::Back || c.id == MenuId::Cancel, FontSize::Px14);
                }
                break;
            }
            default:
                break;
        }
    }

    // Footer server + hint line inside card bottom.
    const int32_t foot_y = card.bottom() - 22;
    if (!server.empty()) {
        renderer.draw_text_squeezed(server, card.x + 24, foot_y, kTextMuted, FontSize::Px12, card.w / 2 - 16);
    }
    if (!hint.empty()) {
        const int32_t hw = std::min(card.w / 2, renderer.get_text_width(hint, FontSize::Px12));
        renderer.draw_text_squeezed(hint, card.right() - hw - 24, foot_y, kTextMuted, FontSize::Px12, card.w / 2);
    }

    renderer.set_origin(0, 0);
    renderer.set_alpha_scale(255);
}

}  // namespace ants::app::ui_3d
