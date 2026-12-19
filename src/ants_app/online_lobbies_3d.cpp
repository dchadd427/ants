#include "ants_app/online_lobbies_3d.hpp"
#include "backyard_3d.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <filesystem>

#include "ants_app/text_layout.hpp"
#include "ants_net/name_rules.hpp"

namespace ants::app::ui_3d {

namespace {

using assets::ColorRGBA;

// Carved slate + gold + emerald + amber + slate palette (Preview 2 v2).
constexpr ColorRGBA kCardBg{36, 32, 23, 232};
constexpr ColorRGBA kSurfaceBg{56, 43, 27, 224};
constexpr ColorRGBA kDeepWell{21, 22, 16, 240};
constexpr ColorRGBA kShadow{4, 7, 10, 186};
constexpr ColorRGBA kBorder{221, 177, 104, 96};
constexpr ColorRGBA kTopGlint{255, 255, 255, 24};

constexpr ColorRGBA kGold{232, 184, 75, 255};          // #e8b84b
constexpr ColorRGBA kEmerald{44, 182, 106, 255};       // #2cb66a
constexpr ColorRGBA kEmeraldHover{58, 204, 122, 255};
constexpr ColorRGBA kEmeraldPress{28, 142, 80, 255};
constexpr ColorRGBA kEmeraldRim{110, 242, 168, 235};
constexpr ColorRGBA kEmeraldBadgeBg{18, 66, 42, 228};

constexpr ColorRGBA kAmber{229, 166, 57, 255};         // #e5a639
constexpr ColorRGBA kAmberBg{58, 42, 16, 224};
constexpr ColorRGBA kSlateRim{122, 140, 162, 160};
constexpr ColorRGBA kSlatePillBg{34, 46, 62, 228};

constexpr ColorRGBA kTextPrimary{244, 247, 250, 255};
constexpr ColorRGBA kTextSecondary{186, 198, 214, 238};
constexpr ColorRGBA kTextMuted{130, 146, 166, 212};
constexpr ColorRGBA kTagWeb{118, 224, 164, 255};
constexpr ColorRGBA kTagDesktop{234, 192, 98, 255};

constexpr std::array<ColorRGBA, 4> kSeatDotColors = {{
    ColorRGBA{56, 208, 118, 255},   // Green
    ColorRGBA{234, 92, 96, 255},    // Red
    ColorRGBA{96, 164, 252, 255},   // Blue
    ColorRGBA{234, 188, 86, 255},   // Gold/Black accent
}};

ColorRGBA with_alpha(ColorRGBA c, uint8_t a) noexcept {
    return ColorRGBA{c.r, c.g, c.b, a};
}

std::string to_lower_ascii(const std::string& s) {
    std::string out;
    out.reserve(s.size());
    for (char ch : s) out.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(ch))));
    return out;
}

std::string strip_lvl_stem(const std::string& map_file) {
    size_t slash = map_file.find_last_of("/\\");
    std::string base = (slash == std::string::npos) ? map_file : map_file.substr(slash + 1u);
    if (base.size() >= 4u) {
        const std::string tail = to_lower_ascii(base.substr(base.size() - 4u));
        if (tail == ".lvl") base.resize(base.size() - 4u);
    }
    return to_lower_ascii(base);
}

bool is_safe_stem(const std::string& stem) noexcept {
    if (stem.empty() || stem.size() > 64u) return false;
    for (char ch : stem) {
        const bool ok = (ch >= 'a' && ch <= 'z') || (ch >= '0' && ch <= '9') || ch == '_' || ch == '-';
        if (!ok) return false;
    }
    return true;
}

std::string trim_code(const std::string& raw) {
    std::string out;
    out.reserve(raw.size());
    for (char ch : raw) {
        if (ch != ' ' && ch != '\t') out.push_back(ch);
    }
    return out;
}

std::string format_mm_ss(uint32_t seconds) {
    const uint32_t mins = seconds / 60u;
    const uint32_t secs = seconds % 60u;
    char buf[24];
    std::snprintf(buf, sizeof(buf), "%02u:%02u", static_cast<unsigned>(mins), static_cast<unsigned>(secs));
    return std::string(buf);
}

void draw_framed_panel(IRenderer& renderer, const LayoutRect& r, ColorRGBA fill, ColorRGBA border) {
    if (r.w <= 2 || r.h <= 2) return;
    renderer.fill_rect(r.x - 1, r.y - 1, r.w + 2, r.h + 2, kShadow);
    renderer.fill_rect(r.x, r.y, r.w, r.h, fill);
    backyard::surface(renderer, r);
    renderer.draw_rect(r.x, r.y, r.w, r.h, border);
    if (r.w > 4) renderer.fill_rect(r.x + 1, r.y + 1, r.w - 2, 1, kTopGlint);
}

void draw_button(IRenderer& renderer, const LayoutRect& r, const std::string& label,
                 ColorRGBA idle, ColorRGBA hover, ColorRGBA press, ColorRGBA border,
                 bool is_hovered, bool is_pressed, FontSize font = FontSize::Px12,
                 ColorRGBA text_col = kTextPrimary) {
    if (r.w <= 2 || r.h <= 2) return;
    const ColorRGBA bg = is_pressed ? press : (is_hovered ? hover : idle);
    renderer.fill_rect(r.x, r.y, r.w, r.h, bg);
    renderer.draw_rect(r.x, r.y, r.w, r.h, (is_hovered || is_pressed) ? border : with_alpha(border, 155));
    if (!is_pressed && r.w > 4) {
        renderer.fill_rect(r.x + 1, r.y + 1, r.w - 2, 1, ColorRGBA{255, 255, 255, is_hovered ? uint8_t{56} : uint8_t{28}});
    }
    const int32_t max_w = std::max(8, r.w - 10);
    const int32_t tw = std::min(max_w, renderer.get_text_width(label, font));
    const int32_t tx = r.x + (r.w - tw) / 2;
    const int32_t ty = r.y + (r.h - font_cell_height(font)) / 2 + (is_pressed ? 1 : 0);
    renderer.draw_text_squeezed(label, tx, ty, text_col, font, max_w);
}

void draw_seat_pip(IRenderer& renderer, int32_t cx, int32_t cy, bool occupied, uint8_t color_idx) {
    const ColorRGBA col = occupied ? kSeatDotColors[static_cast<size_t>(color_idx & 3u)]
                                   : ColorRGBA{64, 78, 96, 175};
    // Crisp pawn/person silhouette (head + shoulders) matching Preview 2 v2.
    renderer.fill_rect(cx - 2, cy - 5, 4, 4, col);
    renderer.fill_rect(cx - 4, cy, 8, 5, col);
    renderer.fill_rect(cx - 3, cy - 1, 6, 1, col);
}

void draw_fallback_thumb(IRenderer& renderer, const LayoutRect& r, const std::string& map_title, bool live) {
    renderer.fill_rect(r.x, r.y, r.w, r.h, live ? ColorRGBA{16, 36, 52, 240} : ColorRGBA{26, 46, 32, 240});
    renderer.fill_rect(r.x + 6, r.y + 6, r.w - 12, r.h - 12,
                       live ? ColorRGBA{28, 72, 102, 210} : ColorRGBA{46, 76, 44, 210});
    renderer.fill_rect(r.x + r.w / 3, r.y + r.h / 3, r.w / 3, r.h / 3,
                       live ? ColorRGBA{168, 154, 96, 210} : ColorRGBA{162, 134, 82, 200});
    renderer.draw_rect(r.x, r.y, r.w, r.h, ColorRGBA{140, 160, 182, 72});
    const int32_t max_w = std::max(12, r.w - 8);
    const int32_t tw = std::min(max_w, renderer.get_text_width(map_title, FontSize::Px10));
    renderer.draw_text_squeezed(map_title, r.x + (r.w - tw) / 2,
                                r.y + (r.h - font_cell_height(FontSize::Px10)) / 2,
                                kTextPrimary, FontSize::Px10, max_w);
}

}  // namespace

// ============================================================================
// Lifecycle & Helpers
// ============================================================================

void OnlineLobbies3D::enter(bool animate) noexcept {
    code_focused_ = false;
    title_focused_ = false;
    title_input_.clear();
    hub_chat_.set_input_focused(false);
    hovered_ = HitTarget{};
    pressed_ = HitTarget{};
    cards_scroll_px_ = 0;
    if (animate) transition_.trigger(1.0f);
    else transition_.snap_complete();
}

void OnlineLobbies3D::set_title_input_text(std::string title) {
    title_input_ = net::sanitize_room_title(title);
}

void OnlineLobbies3D::set_directory(LobbyDirectoryView view) {
    directory_ = std::move(view);
    if (directory_.next_host_slot == 0u) directory_.next_host_slot = 1u;
}

void OnlineLobbies3D::update(float dt_seconds) noexcept {
    const float dt = std::clamp(dt_seconds, 0.0f, 0.25f);
    clock_ms_ += static_cast<double>(dt) * 1000.0;
    transition_.update(dt);
    hub_chat_.update(dt);
}

std::string OnlineLobbies3D::thumbnail_asset_path(const std::string& map_file) const {
    const std::string stem = strip_lvl_stem(map_file);
    if (!is_safe_stem(stem)) return {};
    const std::string rel = "assets/ui_3d/map_previews_3d/preview_" + stem + ".png";
    std::error_code ec;
    if (!data_root_.empty()) {
        std::string out = data_root_;
        if (out.back() != '/' && out.back() != '\\') out.push_back('/');
        out += rel;
        if (std::filesystem::is_regular_file(std::filesystem::path(out), ec) && !ec) {
            return out;
        }
    }
    ec.clear();
    if (std::filesystem::is_regular_file(std::filesystem::path(rel), ec) && !ec) {
        return rel;
    }
    return {};
}

OnlineLobbiesAction OnlineLobbies3D::translate_hub_action(const HubPanelAction& act) {
    OnlineLobbiesAction out{};
    switch (act.kind) {
        case HubPanelActionKind::SendHubChat:
            out.kind = OnlineLobbiesActionKind::SendHubChat;
            out.text = act.text;
            break;
        case HubPanelActionKind::SignInWithDiscord:
            out.kind = OnlineLobbiesActionKind::SignInWithDiscord;
            break;
        case HubPanelActionKind::SignOut:
            out.kind = OnlineLobbiesActionKind::SignOutDiscord;
            break;
        case HubPanelActionKind::ReopenLoginBrowser:
            out.kind = OnlineLobbiesActionKind::ReopenDiscordLogin;
            break;
        case HubPanelActionKind::CancelLogin:
            out.kind = OnlineLobbiesActionKind::CancelDiscordLogin;
            break;
        case HubPanelActionKind::None:
            break;
    }
    return out;
}

LayoutRect OnlineLobbies3D::card_join_rect(const LayoutRect& card_rect) const noexcept {
    const int32_t btn_w = std::clamp(card_rect.w / 7, 68, 86);
    const int32_t btn_h = 30;
    return LayoutRect{card_rect.right() - btn_w - 10, card_rect.y + (card_rect.h - btn_h) / 2, btn_w, btn_h};
}

// ============================================================================
// Responsive Layout Computation (~64% Left Browser | ~34% Right Hub Chat)
// ============================================================================

OnlineLobbies3DLayout OnlineLobbies3D::compute_layout(int32_t canvas_w, int32_t canvas_h,
                                                      const IRenderer* metrics) const noexcept {
    OnlineLobbies3DLayout lay{};
    lay.canvas = LayoutRect{0, 0, canvas_w, canvas_h};
    const int32_t pad = 12;
    const int32_t header_h = 42;
    lay.header_bar = LayoutRect{pad, pad, std::max(320, canvas_w - pad * 2), header_h};

    const int32_t back_w = 64;
    const int32_t ref_w = 74;
    const int32_t btn_h = 26;
    const int32_t btn_y = lay.header_bar.y + (header_h - btn_h) / 2;
    lay.btn_back = LayoutRect{lay.header_bar.right() - back_w - 8, btn_y, back_w, btn_h};
    lay.btn_refresh = LayoutRect{lay.btn_back.x - ref_w - 6, btn_y, ref_w, btn_h};
    lay.discord_pill = hub_chat_.compute_discord_pill(lay.btn_refresh.x - 8, btn_y, btn_h, true, metrics);

    const int32_t body_y = lay.header_bar.bottom() + 10;
    const int32_t body_h = std::max(220, canvas_h - body_y - pad - 12);
    const int32_t body_w = std::max(360, canvas_w - pad * 2);
    const int32_t col_gap = 12;
    const int32_t right_w = std::clamp((body_w * 34) / 100, 240, 380);
    const int32_t left_w = std::max(240, body_w - right_w - col_gap);

    lay.left_col = LayoutRect{pad, body_y, left_w, body_h};
    lay.hub_panel = LayoutRect{pad + left_w + col_gap, body_y, right_w, body_h};

    // Action strip inside left column (Preview 3): [+ Quick Host] [Room title (optional)...] [Public|Private] [Enter code...] [Join]
    const int32_t strip_y = body_y + 2;
    const int32_t strip_h = 32;
    const int32_t host_w = std::clamp((left_w * 19) / 100, 108, 134);
    const int32_t vis_w = 104;
    const int32_t code_join_w = 48;
    const int32_t gaps = 26;
    const int32_t flex_w = std::max(140, left_w - host_w - vis_w - code_join_w - gaps);
    const int32_t code_w = std::clamp((flex_w * 42) / 100, 84, 152);
    const int32_t title_w = std::max(84, flex_w - code_w);

    lay.btn_host_next = LayoutRect{lay.left_col.x, strip_y, host_w, strip_h};
    lay.title_input = LayoutRect{lay.btn_host_next.right() + 6, strip_y, title_w, strip_h};
    const int32_t vis_x = lay.title_input.right() + 6;
    const int32_t half_vis = vis_w / 2;
    lay.btn_vis_public = LayoutRect{vis_x, strip_y + 2, half_vis, strip_h - 4};
    lay.btn_vis_private = LayoutRect{vis_x + half_vis, strip_y + 2, vis_w - half_vis, strip_h - 4};

    lay.btn_code_join = LayoutRect{lay.left_col.right() - code_join_w, strip_y, code_join_w, strip_h};
    lay.code_input = LayoutRect{lay.btn_code_join.x - code_w - 6, strip_y, code_w, strip_h};

    // Section header: OPEN & ACTIVE ROOMS
    lay.section_header = LayoutRect{lay.left_col.x, strip_y + strip_h + 10, left_w, 20};

    // Expanded Scrollable Active Room Cards viewport (NEXT AVAILABLE ROOMS footer removed per Preview 3)
    const int32_t cards_y = lay.section_header.bottom() + 4;
    const int32_t cards_h = std::max(84, lay.left_col.bottom() - cards_y);
    lay.card_h = (canvas_h >= 680) ? 78 : 68;
    lay.card_gap = 8;
    lay.cards_scrollbar = LayoutRect{lay.left_col.right() - 5, cards_y, 5, cards_h};
    lay.cards_viewport = LayoutRect{lay.left_col.x, cards_y, std::max(100, left_w - 9), cards_h};
    return lay;
}

void OnlineLobbies3D::clamp_scroll(const OnlineLobbies3DLayout& lay) noexcept {
    const int32_t n = static_cast<int32_t>(directory_.cards.size());
    const int32_t content_h = (n > 0) ? (n * lay.card_h + (n - 1) * lay.card_gap) : 0;
    const int32_t max_scroll = std::max(0, content_h - lay.cards_viewport.h);
    cards_scroll_px_ = std::clamp(cards_scroll_px_, 0, max_scroll);
}

// ============================================================================
// Input Handling
// ============================================================================

OnlineLobbies3D::HitTarget OnlineLobbies3D::hit_test(int32_t x, int32_t y,
                                                     const OnlineLobbies3DLayout& lay) const noexcept {
    if (lay.btn_back.contains(x, y)) return HitTarget{HitKind::Back, -1};
    if (lay.btn_refresh.contains(x, y)) return HitTarget{HitKind::Refresh, -1};
    if (lay.btn_host_next.contains(x, y)) return HitTarget{HitKind::HostNext, -1};
    if (lay.title_input.contains(x, y)) return HitTarget{HitKind::TitleInput, -1};
    if (lay.btn_vis_public.contains(x, y)) return HitTarget{HitKind::VisPublic, -1};
    if (lay.btn_vis_private.contains(x, y)) return HitTarget{HitKind::VisPrivate, -1};
    if (lay.code_input.contains(x, y)) return HitTarget{HitKind::CodeInput, -1};
    if (lay.btn_code_join.contains(x, y)) return HitTarget{HitKind::CodeJoin, -1};

    if (lay.cards_viewport.contains(x, y)) {
        const int32_t pitch = lay.card_h + lay.card_gap;
        for (size_t i = 0u; i < directory_.cards.size(); ++i) {
            const LobbyCardView& card = directory_.cards[i];
            if (card.kind != LobbyCardKind::OpenPublic) continue;
            const int32_t cy = lay.cards_viewport.y + static_cast<int32_t>(i) * pitch - cards_scroll_px_;
            const LayoutRect cr{lay.cards_viewport.x, cy, lay.cards_viewport.w, lay.card_h};
            if (cr.bottom() < lay.cards_viewport.y || cr.y > lay.cards_viewport.bottom()) continue;
            if (card_join_rect(cr).contains(x, y)) {
                return HitTarget{HitKind::CardJoin, static_cast<int32_t>(i)};
            }
        }
    }
    return HitTarget{};
}

void OnlineLobbies3D::on_mouse_move(int32_t x, int32_t y, int32_t canvas_w, int32_t canvas_h) {
    if (hub_chat_.is_login_modal_open()) {
        hub_chat_.on_modal_mouse_move(x, y, canvas_w, canvas_h);
        return;
    }
    const OnlineLobbies3DLayout lay = compute_layout(canvas_w, canvas_h);
    hovered_ = hit_test(x, y, lay);
    hub_chat_.on_pill_mouse_move(x, y, lay.discord_pill);
    hub_chat_.on_mouse_move(x, y, lay.hub_panel, HubChatPanelStyle::DockedCard);
}

bool OnlineLobbies3D::on_mouse_down(int32_t x, int32_t y, uint8_t button, int32_t canvas_w, int32_t canvas_h) {
    if (hub_chat_.is_login_modal_open()) {
        return hub_chat_.on_modal_mouse_down(x, y, button, canvas_w, canvas_h);
    }
    if (button != SDL_BUTTON_LEFT) return false;
    const OnlineLobbies3DLayout lay = compute_layout(canvas_w, canvas_h);
    clamp_scroll(lay);

    if (hub_chat_.on_pill_mouse_down(x, y, button, lay.discord_pill)) {
        code_focused_ = false;
        title_focused_ = false;
        hub_chat_.set_input_focused(false);
        pressed_ = HitTarget{};
        return true;
    }
    if (lay.hub_panel.contains(x, y)) {
        code_focused_ = false;
        title_focused_ = false;
        pressed_ = HitTarget{};
        return hub_chat_.on_mouse_down(x, y, button, lay.hub_panel, HubChatPanelStyle::DockedCard);
    }

    hub_chat_.set_input_focused(false);
    hovered_ = hit_test(x, y, lay);
    pressed_ = hovered_;
    code_focused_ = (hovered_.kind == HitKind::CodeInput);
    title_focused_ = (hovered_.kind == HitKind::TitleInput);
    return hovered_.kind != HitKind::None;
}

OnlineLobbiesAction OnlineLobbies3D::on_mouse_up(int32_t x, int32_t y, uint8_t button, int32_t canvas_w, int32_t canvas_h) {
    OnlineLobbiesAction act{};
    if (hub_chat_.is_login_modal_open()) {
        return translate_hub_action(hub_chat_.on_modal_mouse_up(x, y, button, canvas_w, canvas_h));
    }
    if (button != SDL_BUTTON_LEFT) return act;
    const OnlineLobbies3DLayout lay = compute_layout(canvas_w, canvas_h);
    clamp_scroll(lay);

    const HubPanelAction pill_act = hub_chat_.on_pill_mouse_up(x, y, button, lay.discord_pill);
    if (pill_act.kind != HubPanelActionKind::None) return translate_hub_action(pill_act);

    const HubPanelAction hub_act = hub_chat_.on_mouse_up(x, y, button, lay.hub_panel, HubChatPanelStyle::DockedCard);
    if (hub_act.kind != HubPanelActionKind::None) return translate_hub_action(hub_act);

    const HitTarget was = pressed_;
    pressed_ = HitTarget{};
    const HitTarget now = hit_test(x, y, lay);
    hovered_ = now;
    if (was.kind == HitKind::None || was != now) return act;

    switch (now.kind) {
        case HitKind::Back:
            act.kind = OnlineLobbiesActionKind::Back;
            return act;
        case HitKind::Refresh:
            act.kind = OnlineLobbiesActionKind::Refresh;
            return act;
        case HitKind::VisPublic:
            host_private_ = false;
            return act;
        case HitKind::VisPrivate:
            host_private_ = true;
            return act;
        case HitKind::HostNext:
            act.kind = OnlineLobbiesActionKind::HostNextAvailable;
            act.slot = std::max<uint32_t>(1u, directory_.next_host_slot);
            act.is_private = host_private_;
            act.text = net::sanitize_room_title(title_input_);
            return act;
        case HitKind::CodeJoin: {
            const std::string cleaned = trim_code(code_input_);
            if (!cleaned.empty()) {
                act.kind = OnlineLobbiesActionKind::JoinWithCode;
                act.text = cleaned;
            }
            return act;
        }
        case HitKind::CardJoin: {
            if (now.index >= 0 && static_cast<size_t>(now.index) < directory_.cards.size()) {
                const LobbyCardView& card = directory_.cards[static_cast<size_t>(now.index)];
                if (card.kind == LobbyCardKind::OpenPublic && !card.room_code.empty()) {
                    act.kind = OnlineLobbiesActionKind::JoinRoom;
                    act.text = card.room_code;
                    act.slot = card.slot_number;
                }
            }
            return act;
        }
        default:
            return act;
    }
}

void OnlineLobbies3D::on_mouse_wheel(int32_t wheel_y, int32_t x, int32_t y, int32_t canvas_w, int32_t canvas_h) {
    if (wheel_y == 0 || hub_chat_.is_login_modal_open()) return;
    const OnlineLobbies3DLayout lay = compute_layout(canvas_w, canvas_h);
    if (hub_chat_.on_mouse_wheel(wheel_y, x, y, lay.hub_panel, HubChatPanelStyle::DockedCard)) {
        return;
    }
    if (lay.cards_viewport.contains(x, y)) {
        cards_scroll_px_ -= wheel_y * 42;
        clamp_scroll(lay);
    }
}

OnlineLobbiesAction OnlineLobbies3D::on_key(SDL_Keycode key, uint16_t modifiers, bool repeat) {
    OnlineLobbiesAction act{};
    if (hub_chat_.is_login_modal_open()) {
        return translate_hub_action(hub_chat_.on_modal_key(key, repeat));
    }
    if (hub_chat_.is_input_focused()) {
        return translate_hub_action(hub_chat_.on_key(key, modifiers, repeat));
    }
    const bool accel = (modifiers & (SDL_KMOD_CTRL | SDL_KMOD_GUI)) != 0;
    if (title_focused_) {
        if (key == SDLK_ESCAPE) {
            title_focused_ = false;
            return act;
        }
        if (key == SDLK_BACKSPACE) {
            if (accel) {
                title_input_.clear();
            } else if (!title_input_.empty()) {
                while (!title_input_.empty()) {
                    const uint8_t b = static_cast<uint8_t>(title_input_.back());
                    title_input_.pop_back();
                    if ((b & 0xC0u) != 0x80u) break;
                }
            }
            return act;
        }
        if (!repeat && (key == SDLK_RETURN || key == SDLK_KP_ENTER)) {
            title_focused_ = false;
            act.kind = OnlineLobbiesActionKind::HostNextAvailable;
            act.slot = std::max<uint32_t>(1u, directory_.next_host_slot);
            act.is_private = host_private_;
            act.text = net::sanitize_room_title(title_input_);
            return act;
        }
        return act;
    }
    if (code_focused_) {
        if (key == SDLK_ESCAPE) {
            code_focused_ = false;
            return act;
        }
        if (key == SDLK_BACKSPACE) {
            if (accel) code_input_.clear();
            else if (!code_input_.empty()) code_input_.pop_back();
            return act;
        }
        if (!repeat && (key == SDLK_RETURN || key == SDLK_KP_ENTER)) {
            const std::string cleaned = trim_code(code_input_);
            if (!cleaned.empty()) {
                act.kind = OnlineLobbiesActionKind::JoinWithCode;
                act.text = cleaned;
            }
            return act;
        }
        return act;
    }
    if (!repeat && key == SDLK_ESCAPE) {
        act.kind = OnlineLobbiesActionKind::Back;
    }
    return act;
}

void OnlineLobbies3D::on_text(const std::string& text) {
    if (hub_chat_.is_login_modal_open()) return;
    if (hub_chat_.on_text(text)) return;
    if (title_focused_) {
        std::vector<uint32_t> cur_pts;
        net::decode_utf8(title_input_, cur_pts);
        std::vector<uint32_t> add_pts;
        if (!net::decode_utf8(text, add_pts)) return;
        for (const uint32_t cp : add_pts) {
            if (!net::is_name_code_point(cp) || cp == '<' || cp == '>') continue;
            if (cur_pts.size() >= net::kMaxRoomTitleChars) break;
            std::string piece;
            net::append_utf8(piece, cp);
            if (title_input_.size() + piece.size() > net::kMaxRoomTitleBytes) break;
            title_input_ += piece;
            cur_pts.push_back(cp);
        }
        return;
    }
    if (!code_focused_) return;
    for (char ch : text) {
        const unsigned char c = static_cast<unsigned char>(ch);
        const bool ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
                        (c >= '0' && c <= '9') || c == '-' || c == '_' || c == ' ';
        if (ok && code_input_.size() < 32u) code_input_.push_back(static_cast<char>(c));
    }
}

// ============================================================================
// Rendering (Matches Preview 2 v2)
// ============================================================================

void OnlineLobbies3D::render(IRenderer& renderer, int32_t canvas_w, int32_t canvas_h,
                             bool has_live_backdrop) const {
    if (canvas_w <= 0 || canvas_h <= 0) return;

    if (!has_live_backdrop) {
        renderer.fill_rect(0, 0, canvas_w, canvas_h, ColorRGBA{10, 18, 16, 255});
    }
    renderer.fill_rect(0, 0, canvas_w, canvas_h, ColorRGBA{6, 10, 14, has_live_backdrop ? uint8_t{152} : uint8_t{168}});

    const OnlineLobbies3DLayout lay = compute_layout(canvas_w, canvas_h, &renderer);
    const int32_t slide_dx = transition_.slide_offset_px();
    const int32_t panel_alpha = transition_.alpha_u8();
    const bool caret_on = (static_cast<uint32_t>(clock_ms_) / 380u) % 2u == 0u;

    renderer.set_origin(slide_dx, 0);
    renderer.set_alpha_scale(panel_alpha);

    // 1. Header Bar: "ONLINE LOBBIES" + "Cross-Play · Desktop & Web" + Discord Pill + Refresh + Back
    draw_framed_panel(renderer, lay.header_bar, kCardBg, with_alpha(kGold, 96));
    const int32_t title_ty = lay.header_bar.y + (lay.header_bar.h - font_cell_height(FontSize::Px20)) / 2;
    renderer.draw_text("ONLINE LOBBIES", lay.header_bar.x + 14, title_ty, kGold, FontSize::Px20);

    const int32_t title_w = renderer.get_text_width("ONLINE LOBBIES", FontSize::Px20);
    const std::string sub_lbl = "Cross-Play \xC2\xB7 Desktop & Web";
    const int32_t sub_x = lay.header_bar.x + 14 + title_w + 12;
    const int32_t sub_max = std::max(0, lay.discord_pill.pill.x - sub_x - 10);
    if (sub_max >= 90) {
        const int32_t sub_w = std::min(sub_max, renderer.get_text_width(sub_lbl, FontSize::Px12) + 18);
        const LayoutRect sub_pill{sub_x, lay.header_bar.y + (lay.header_bar.h - 22) / 2, sub_w, 22};
        renderer.fill_rect(sub_pill.x, sub_pill.y, sub_pill.w, sub_pill.h, ColorRGBA{22, 33, 46, 224});
        renderer.draw_rect(sub_pill.x, sub_pill.y, sub_pill.w, sub_pill.h, kBorder);
        renderer.draw_text_squeezed(sub_lbl, sub_pill.x + 9,
                                    sub_pill.y + (sub_pill.h - font_cell_height(FontSize::Px12)) / 2,
                                    kTextSecondary, FontSize::Px12, sub_pill.w - 16);
    }

    hub_chat_.render_discord_pill(renderer, lay.discord_pill);
    draw_button(renderer, lay.btn_refresh, "Refresh",
                kSurfaceBg, ColorRGBA{34, 48, 64, 240}, ColorRGBA{14, 20, 28, 244}, kBorder,
                hovered_.kind == HitKind::Refresh, pressed_.kind == HitKind::Refresh, FontSize::Px12, kTextPrimary);
    draw_button(renderer, lay.btn_back, "Back",
                kSurfaceBg, ColorRGBA{38, 48, 60, 240}, ColorRGBA{14, 20, 28, 244}, kGold,
                hovered_.kind == HitKind::Back, pressed_.kind == HitKind::Back, FontSize::Px12, kTextPrimary);

    // 2. Left Action Strip (Preview 3: + Quick Host + optional Room title + Public/Private + Join with code)
    draw_button(renderer, lay.btn_host_next, "+ Quick Host",
                kEmerald, kEmeraldHover, kEmeraldPress, kEmeraldRim,
                hovered_.kind == HitKind::HostNext, pressed_.kind == HitKind::HostNext,
                FontSize::Px12, ColorRGBA{255, 255, 255, 255});

    // Optional Room Title input
    renderer.fill_rect(lay.title_input.x, lay.title_input.y, lay.title_input.w, lay.title_input.h, kDeepWell);
    renderer.draw_rect(lay.title_input.x, lay.title_input.y, lay.title_input.w, lay.title_input.h,
                       title_focused_ ? kEmerald : kBorder);
    const int32_t tty = lay.title_input.y + (lay.title_input.h - font_cell_height(FontSize::Px12)) / 2;
    const int32_t tmax = std::max(24, lay.title_input.w - 14);
    if (title_input_.empty() && !title_focused_) {
        renderer.draw_text_squeezed("Room title (optional)...", lay.title_input.x + 8, tty, kTextMuted, FontSize::Px12, tmax);
    } else {
        const std::string shown = title_input_ + ((title_focused_ && caret_on) ? "|" : "");
        renderer.draw_text_squeezed(shown, lay.title_input.x + 8, tty, kTextPrimary, FontSize::Px12, tmax);
    }

    // Segmented [Public | Private] toggle
    const LayoutRect vis_frame{lay.btn_vis_public.x - 2, lay.btn_vis_public.y - 2,
                               lay.btn_vis_public.w + lay.btn_vis_private.w + 4, lay.btn_vis_public.h + 4};
    renderer.fill_rect(vis_frame.x, vis_frame.y, vis_frame.w, vis_frame.h, kCardBg);
    renderer.draw_rect(vis_frame.x, vis_frame.y, vis_frame.w, vis_frame.h, kBorder);
    draw_button(renderer, lay.btn_vis_public, "Public",
                !host_private_ ? kEmerald : kCardBg,
                !host_private_ ? kEmeraldHover : kSurfaceBg,
                kEmeraldPress, !host_private_ ? kEmeraldRim : kBorder,
                hovered_.kind == HitKind::VisPublic, pressed_.kind == HitKind::VisPublic,
                FontSize::Px12, !host_private_ ? ColorRGBA{255, 255, 255, 255} : kTextMuted);
    draw_button(renderer, lay.btn_vis_private, "Private",
                host_private_ ? ColorRGBA{48, 60, 76, 240} : kCardBg,
                host_private_ ? ColorRGBA{60, 74, 92, 244} : kSurfaceBg,
                ColorRGBA{28, 36, 48, 244}, host_private_ ? kGold : kBorder,
                hovered_.kind == HitKind::VisPrivate, pressed_.kind == HitKind::VisPrivate,
                FontSize::Px12, host_private_ ? kTextPrimary : kTextMuted);

    // Inline Join with Code
    renderer.fill_rect(lay.code_input.x, lay.code_input.y, lay.code_input.w, lay.code_input.h, kDeepWell);
    renderer.draw_rect(lay.code_input.x, lay.code_input.y, lay.code_input.w, lay.code_input.h,
                       code_focused_ ? kEmerald : kBorder);
    const int32_t cty = lay.code_input.y + (lay.code_input.h - font_cell_height(FontSize::Px12)) / 2;
    const int32_t cmax = std::max(24, lay.code_input.w - 14);
    if (code_input_.empty() && !code_focused_) {
        renderer.draw_text_squeezed("Enter code...", lay.code_input.x + 8, cty, kTextMuted, FontSize::Px12, cmax);
    } else {
        const std::string shown = code_input_ + ((code_focused_ && caret_on) ? "|" : "");
        renderer.draw_text_squeezed(shown, lay.code_input.x + 8, cty, kTextPrimary, FontSize::Px12, cmax);
    }
    draw_button(renderer, lay.btn_code_join, "Join",
                kEmerald, kEmeraldHover, kEmeraldPress, kEmeraldRim,
                hovered_.kind == HitKind::CodeJoin, pressed_.kind == HitKind::CodeJoin,
                FontSize::Px12, ColorRGBA{255, 255, 255, 255});

    // 3. Section Header: OPEN & ACTIVE ROOMS
    renderer.draw_text("OPEN & ACTIVE ROOMS", lay.section_header.x, lay.section_header.y + 2, kGold, FontSize::Px14);
    const uint32_t active_n = (directory_.active_count > 0u)
        ? directory_.active_count
        : static_cast<uint32_t>(directory_.cards.size());
    const std::string right_meta = !status_notice_.empty()
        ? status_notice_
        : (std::to_string(active_n) + " Active \xC2\xB7 Cross-Play Enabled");
    const int32_t rmw = std::min(lay.section_header.w / 2, renderer.get_text_width(right_meta, FontSize::Px12));
    renderer.draw_text_squeezed(right_meta, lay.section_header.right() - rmw, lay.section_header.y + 4,
                                !status_notice_.empty() ? kGold : kTextMuted, FontSize::Px12, lay.section_header.w / 2);

    // 4. Scrollable Active Room Cards
    renderer.set_clip_rect(lay.cards_viewport.x - 1, lay.cards_viewport.y - 1,
                           lay.cards_viewport.w + 2, lay.cards_viewport.h + 2);

    if (directory_.cards.empty()) {
        const LayoutRect empty_card{lay.cards_viewport.x, lay.cards_viewport.y, lay.cards_viewport.w, 64};
        draw_framed_panel(renderer, empty_card, kCardBg, kBorder);
        const std::string msg = !directory_.error_text.empty()
            ? directory_.error_text
            : (directory_.loading
                ? "Refreshing online lobbies..."
                : "No active rooms right now \xE2\x80\x94 click Quick Host to create one!");
        renderer.draw_text_squeezed(msg, empty_card.x + 16,
                                    empty_card.y + (empty_card.h - font_cell_height(FontSize::Px14)) / 2,
                                    !directory_.error_text.empty() ? ColorRGBA{255, 168, 168, 255} : kTextSecondary,
                                    FontSize::Px14, std::max(40, empty_card.w - 32));
    } else {
        const int32_t pitch = lay.card_h + lay.card_gap;
        for (size_t i = 0u; i < directory_.cards.size(); ++i) {
            const LobbyCardView& card = directory_.cards[i];
            const int32_t cy = lay.cards_viewport.y + static_cast<int32_t>(i) * pitch - cards_scroll_px_;
            const LayoutRect cr{lay.cards_viewport.x, cy, lay.cards_viewport.w, lay.card_h};
            if (cr.bottom() < lay.cards_viewport.y || cr.y > lay.cards_viewport.bottom()) continue;

            const ColorRGBA accent = (card.kind == LobbyCardKind::OpenPublic)
                ? kEmerald
                : ((card.kind == LobbyCardKind::LiveMatch) ? kAmber : kSlateRim);
            const ColorRGBA card_bd = (card.kind == LobbyCardKind::OpenPublic)
                ? with_alpha(kEmerald, 175)
                : ((card.kind == LobbyCardKind::LiveMatch) ? with_alpha(kAmber, 150) : with_alpha(kSlateRim, 118));

            draw_framed_panel(renderer, cr, kCardBg, card_bd);
            renderer.fill_rect(cr.x + 1, cr.y + 1, 4, cr.h - 2, accent);

            // Map Thumbnail (resolve cached/fetched 640x640 HD PNG first, then bundled preview, else fallback box)
            const int32_t thumb_h = cr.h - 12;
            const int32_t thumb_w = std::clamp((thumb_h * 16) / 10, 76, 112);
            const LayoutRect thumb{cr.x + 10, cr.y + 6, thumb_w, thumb_h};
            std::string thumb_path = thumb_resolver_ ? thumb_resolver_(card.map_file) : std::string();
            if (thumb_path.empty()) {
                thumb_path = thumbnail_asset_path(card.map_file);
            }
            if (thumb_path.empty() || !renderer.draw_png_file(thumb_path, thumb.x, thumb.y, thumb.w, thumb.h)) {
                draw_fallback_thumb(renderer, thumb, card.map_title.empty() ? "MAP" : card.map_title,
                                    card.kind == LobbyCardKind::LiveMatch);
            } else {
                renderer.draw_rect(thumb.x, thumb.y, thumb.w, thumb.h, ColorRGBA{221, 177, 104, 96});
            }

            // Right Action Zone & 4 Seat Pips
            const LayoutRect jbtn = card_join_rect(cr);
            const int32_t pips_right = jbtn.x - 10;
            const int32_t pips_w = (card.kind != LobbyCardKind::LiveMatch) ? 62 : 0;
            const int32_t content_right = pips_right - pips_w - 8;

            if (card.kind != LobbyCardKind::LiveMatch) {
                const int32_t pip_y = cr.y + cr.h / 2;
                const int32_t pip_x0 = pips_right - 52;
                for (int s = 0; s < 4; ++s) {
                    const size_t si = static_cast<size_t>(s);
                    draw_seat_pip(renderer, pip_x0 + s * 15, pip_y, card.seat_occupied[si], card.seat_colors[si]);
                }
            }

            if (card.kind == LobbyCardKind::OpenPublic) {
                const bool hov = (hovered_.kind == HitKind::CardJoin && hovered_.index == static_cast<int32_t>(i));
                const bool prs = (pressed_.kind == HitKind::CardJoin && pressed_.index == static_cast<int32_t>(i));
                draw_button(renderer, jbtn, "Join", kEmerald, kEmeraldHover, kEmeraldPress, kEmeraldRim,
                            hov, prs, FontSize::Px14, ColorRGBA{255, 255, 255, 255});
            } else if (card.kind == LobbyCardKind::LockedPrivate) {
                const std::string req = "Code required";
                const int32_t rw = std::min(jbtn.w + 8, renderer.get_text_width(req, FontSize::Px12));
                renderer.draw_text_squeezed(req, cr.right() - rw - 10,
                                            cr.y + (cr.h - font_cell_height(FontSize::Px12)) / 2,
                                            kTextMuted, FontSize::Px12, jbtn.w + 8);
            } else {
                const std::string prog = "In Progress";
                const int32_t pw = std::min(jbtn.w + 8, renderer.get_text_width(prog, FontSize::Px12));
                renderer.draw_text_squeezed(prog, cr.right() - pw - 10,
                                            cr.y + (cr.h - font_cell_height(FontSize::Px12)) / 2,
                                            kTextMuted, FontSize::Px12, jbtn.w + 8);
            }

            // Center Row 1: Custom Room Title (when set on public/live) + [Lobby #N] + Status Pills (Preview 3)
            int32_t tx = thumb.right() + 10;
            const int32_t row1_y = cr.y + 11;
            const bool has_custom_title = (card.kind != LobbyCardKind::LockedPrivate) && !card.room_title.empty();
            const std::string map_disp = card.map_title.empty() ? "TREASURE" : card.map_title;
            const std::string slot_lbl = "Lobby #" + std::to_string(std::max<uint32_t>(1u, card.slot_number));
            const int32_t slot_w = std::min(74, renderer.get_text_width(slot_lbl, FontSize::Px10) + 14);

            if (has_custom_title) {
                const int32_t title_max = std::max(48, content_right - tx - slot_w - 64);
                const int32_t tw = std::min(title_max, renderer.get_text_width(card.room_title, FontSize::Px18));
                renderer.draw_text_squeezed(card.room_title, tx, row1_y - 1, kTextPrimary, FontSize::Px18, std::max(48, tw));
                tx += tw + 8;
                if (tx + slot_w <= content_right) {
                    const LayoutRect slot_pill{tx, row1_y, slot_w, 20};
                    renderer.fill_rect(slot_pill.x, slot_pill.y, slot_pill.w, slot_pill.h, ColorRGBA{28, 38, 52, 232});
                    renderer.draw_rect(slot_pill.x, slot_pill.y, slot_pill.w, slot_pill.h, kBorder);
                    renderer.draw_text_squeezed(slot_lbl, slot_pill.x + 7,
                                                slot_pill.y + (slot_pill.h - font_cell_height(FontSize::Px10)) / 2,
                                                kTextSecondary, FontSize::Px10, slot_pill.w - 10);
                    tx = slot_pill.right() + 6;
                }
            } else {
                const LayoutRect slot_pill{tx, row1_y, slot_w, 20};
                renderer.fill_rect(slot_pill.x, slot_pill.y, slot_pill.w, slot_pill.h, ColorRGBA{28, 38, 52, 232});
                renderer.draw_rect(slot_pill.x, slot_pill.y, slot_pill.w, slot_pill.h, kBorder);
                renderer.draw_text_squeezed(slot_lbl, slot_pill.x + 7,
                                            slot_pill.y + (slot_pill.h - font_cell_height(FontSize::Px10)) / 2,
                                            kTextPrimary, FontSize::Px10, slot_pill.w - 10);
                tx = slot_pill.right() + 8;

                const int32_t map_w = std::min(std::max(36, content_right - tx - 76),
                                               renderer.get_text_width(map_disp, FontSize::Px18));
                renderer.draw_text_squeezed(map_disp, tx, row1_y - 1, kTextPrimary, FontSize::Px18, std::max(36, map_w));
                tx += map_w + 8;
            }

            if (card.kind == LobbyCardKind::OpenPublic && tx + 44 <= content_right) {
                const std::string cap_lbl = std::to_string(static_cast<unsigned>(card.people)) + "/" +
                                            std::to_string(static_cast<unsigned>(std::max<uint8_t>(2u, card.capacity)));
                const int32_t cw = std::min(46, renderer.get_text_width(cap_lbl, FontSize::Px10) + 16);
                const LayoutRect cp{tx, row1_y, cw, 20};
                renderer.fill_rect(cp.x, cp.y, cp.w, cp.h, kEmeraldBadgeBg);
                renderer.draw_rect(cp.x, cp.y, cp.w, cp.h, with_alpha(kEmerald, 185));
                renderer.draw_text_squeezed(cap_lbl, cp.x + 8, cp.y + (cp.h - font_cell_height(FontSize::Px10)) / 2,
                                            kEmeraldRim, FontSize::Px10, cp.w - 10);
                tx = cp.right() + 6;

                if (card.game_mode == 1u && tx + 38 <= content_right) {
                    const LayoutRect m187{tx, row1_y, 38, 20};
                    renderer.fill_rect(m187.x, m187.y, m187.w, m187.h, kAmberBg);
                    renderer.draw_rect(m187.x, m187.y, m187.w, m187.h, with_alpha(kGold, 190));
                    renderer.draw_text("187", m187.x + 9, m187.y + (m187.h - font_cell_height(FontSize::Px10)) / 2,
                                       kGold, FontSize::Px10);
                }
            } else if (card.kind == LobbyCardKind::LockedPrivate && tx + 64 <= content_right) {
                const LayoutRect lp{tx, row1_y, 68, 20};
                renderer.fill_rect(lp.x, lp.y, lp.w, lp.h, kSlatePillBg);
                renderer.draw_rect(lp.x, lp.y, lp.w, lp.h, kSlateRim);
                HubChatPanel3D::draw_lock_icon(renderer, lp.x + 6, lp.y + 4, kTextSecondary);
                renderer.draw_text("Private", lp.x + 20, lp.y + (lp.h - font_cell_height(FontSize::Px10)) / 2,
                                   kTextPrimary, FontSize::Px10);
            } else if (card.kind == LobbyCardKind::LiveMatch && tx + 66 <= content_right) {
                const std::string live_lbl = card.elapsed_seconds > 0u
                    ? ("LIVE \xC2\xB7 " + format_mm_ss(card.elapsed_seconds))
                    : std::string("LIVE");
                const int32_t lw = std::min(std::max(44, content_right - tx),
                                            renderer.get_text_width(live_lbl, FontSize::Px10) + 16);
                const LayoutRect lv{tx, row1_y, lw, 20};
                renderer.fill_rect(lv.x, lv.y, lv.w, lv.h, kAmberBg);
                renderer.draw_rect(lv.x, lv.y, lv.w, lv.h, kAmber);
                renderer.draw_text_squeezed(live_lbl, lv.x + 8, lv.y + (lv.h - font_cell_height(FontSize::Px10)) / 2,
                                            kGold, FontSize::Px10, lv.w - 10);
            }

            // Center Row 2: Host / Mode / Fog / Live summary
            const int32_t row2_x = thumb.right() + 10;
            const int32_t row2_y = cr.bottom() - 23;
            const int32_t row2_max = std::max(40, content_right - row2_x);

            if (card.kind == LobbyCardKind::LiveMatch) {
                std::string summary = !card.live_summary.empty()
                    ? card.live_summary
                    : ("Match in progress \xC2\xB7 " + std::to_string(static_cast<unsigned>(card.people)) + " Players");
                if (has_custom_title) summary = "Map: " + map_disp + " \xC2\xB7 " + summary;
                renderer.draw_text_squeezed(summary, row2_x, row2_y, kTextSecondary, FontSize::Px12, row2_max);
            } else {
                int32_t mx = row2_x;
                const std::string host_prefix = "Host: " + (card.host_name.empty() ? std::string("Player") : card.host_name);
                const int32_t hpw = std::min(row2_max / 2, renderer.get_text_width(host_prefix, FontSize::Px12));
                renderer.draw_text_squeezed(host_prefix, mx, row2_y, kTextSecondary, FontSize::Px12, row2_max / 2);
                mx += hpw + 4;

                const char* ptag = (card.host_platform == HubClientPlatform::Web)
                    ? "[Web]"
                    : ((card.host_platform == HubClientPlatform::Desktop) ? "[Desktop]" : "");
                if (ptag[0] != '\0' && mx + 40 < content_right) {
                    const ColorRGBA pcol = (card.host_platform == HubClientPlatform::Web) ? kTagWeb : kTagDesktop;
                    renderer.draw_text(ptag, mx, row2_y, pcol, FontSize::Px12);
                    mx += renderer.get_text_width(ptag, FontSize::Px12) + 4;
                }

                std::string tail;
                if (has_custom_title) tail += " \xC2\xB7 Map: " + map_disp;
                tail += (card.game_mode == 1u) ? " \xC2\xB7 187 Kills" : " \xC2\xB7 Highest Score";
                if (card.kind == LobbyCardKind::LockedPrivate) {
                    tail += " \xC2\xB7 " + std::to_string(static_cast<unsigned>(card.people)) + "/" +
                            std::to_string(static_cast<unsigned>(std::max<uint8_t>(2u, card.capacity)));
                } else if (card.fog_of_war) {
                    tail += " \xC2\xB7 Fog On";
                } else if (card.minutes > 0u) {
                    tail += " \xC2\xB7 " + std::to_string(card.minutes) + " min";
                }
                if (mx < content_right) {
                    renderer.draw_text_squeezed(tail, mx, row2_y, kTextMuted, FontSize::Px12, content_right - mx);
                }
            }
        }
    }
    renderer.clear_clip_rect();

    // Cards scrollbar
    renderer.fill_rect(lay.cards_scrollbar.x, lay.cards_scrollbar.y, lay.cards_scrollbar.w, lay.cards_scrollbar.h,
                       ColorRGBA{12, 18, 26, 170});
    const int32_t count = static_cast<int32_t>(directory_.cards.size());
    const int32_t total_h = (count > 0) ? (count * lay.card_h + (count - 1) * lay.card_gap) : 0;
    if (total_h > lay.cards_viewport.h && lay.cards_viewport.h > 0) {
        const int32_t thumb_h = std::max(20, (lay.cards_scrollbar.h * lay.cards_viewport.h) / total_h);
        const int32_t max_sc = std::max(1, total_h - lay.cards_viewport.h);
        const int32_t ty = lay.cards_scrollbar.y + ((lay.cards_scrollbar.h - thumb_h) * std::clamp(cards_scroll_px_, 0, max_sc)) / max_sc;
        renderer.fill_rect(lay.cards_scrollbar.x + 1, ty, lay.cards_scrollbar.w - 2, thumb_h, with_alpha(kEmerald, 175));
    }

    // 5. Right Column: Embedded Ants & Uncles Lobby Chat Panel
    hub_chat_.render_panel(renderer, lay.hub_panel, HubChatPanelStyle::DockedCard);

    renderer.set_origin(0, 0);
    renderer.set_alpha_scale(255);

    if (!version_text_.empty()) {
        const int32_t vw = renderer.get_text_width(version_text_, FontSize::Px12);
        const LayoutRect pill{canvas_w - vw - 14, canvas_h - 16, vw + 12, 16};
        renderer.fill_rect(pill.x, pill.y, pill.w, pill.h, ColorRGBA{10, 15, 20, 186});
        renderer.draw_rect(pill.x, pill.y, pill.w, pill.h, ColorRGBA{160, 178, 198, 60});
    }

    // 7. Full-screen Discord Sign-In Handoff Modal overlay when active
    if (hub_chat_.is_login_modal_open()) {
        hub_chat_.render_login_modal(renderer, canvas_w, canvas_h);
    }
}

}  // namespace ants::app::ui_3d
