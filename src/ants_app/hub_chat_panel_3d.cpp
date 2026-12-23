#include "ants_app/chat_mentions.hpp"
#include "ants_app/hub_chat_panel_3d.hpp"

#include <algorithm>
#include <array>
#include <cmath>

#include "ants_app/text_layout.hpp"

namespace ants::app::ui_3d {

namespace {

using assets::ColorRGBA;

// Approved dark-glass navy + warm gold + emerald + Discord blurple palette (Previews 1-4).
constexpr ColorRGBA kCardBg{13, 20, 29, 232};          // #0d141d
constexpr ColorRGBA kSurfaceBg{19, 28, 39, 224};       // #131c27
constexpr ColorRGBA kDeepWell{9, 14, 21, 240};         // recessed feed / input well
constexpr ColorRGBA kShadow{4, 7, 10, 186};
constexpr ColorRGBA kBorder{148, 170, 194, 72};
constexpr ColorRGBA kTopGlint{255, 255, 255, 26};
constexpr ColorRGBA kDivider{148, 170, 194, 46};

constexpr ColorRGBA kGold{232, 184, 75, 255};          // #e8b84b
constexpr ColorRGBA kEmerald{44, 182, 106, 255};       // #2cb66a
constexpr ColorRGBA kEmeraldHover{58, 204, 122, 255};
constexpr ColorRGBA kEmeraldPress{28, 142, 80, 255};
constexpr ColorRGBA kEmeraldRim{110, 242, 168, 235};
constexpr ColorRGBA kEmeraldBadgeBg{18, 66, 42, 224};

constexpr ColorRGBA kBlurple{88, 101, 242, 255};       // #5865F2
constexpr ColorRGBA kBlurpleHover{108, 120, 250, 255};
constexpr ColorRGBA kBlurplePress{68, 80, 204, 255};
constexpr ColorRGBA kBlurpleRim{146, 156, 255, 230};
constexpr ColorRGBA kBlurpleText{152, 164, 255, 255};

constexpr ColorRGBA kAmberBg{42, 30, 14, 238};
constexpr ColorRGBA kAmberBorder{232, 184, 75, 205};
constexpr ColorRGBA kAmberText{248, 214, 134, 255};

constexpr ColorRGBA kTextPrimary{244, 247, 250, 255};
constexpr ColorRGBA kTextSecondary{186, 198, 214, 238};
constexpr ColorRGBA kTextMuted{130, 146, 166, 210};

constexpr ColorRGBA kTagWeb{118, 224, 164, 255};
constexpr ColorRGBA kTagDesktop{234, 192, 98, 255};

constexpr std::array<ColorRGBA, 6> kSenderPalette = {{
    ColorRGBA{120, 196, 252, 255},
    ColorRGBA{116, 224, 164, 255},
    ColorRGBA{242, 142, 132, 255},
    ColorRGBA{178, 166, 252, 255},
    ColorRGBA{238, 196, 106, 255},
    ColorRGBA{112, 214, 228, 255},
}};

ColorRGBA with_alpha(ColorRGBA c, uint8_t a) noexcept {
    return ColorRGBA{c.r, c.g, c.b, a};
}

ColorRGBA sender_color_for(const HubChatLineView& msg) noexcept {
    if (msg.is_system) return kTextMuted;
    if (msg.is_mod) return kGold;
    if (msg.is_verified) return kBlurpleText;
    uint32_t h = 2166136261u;
    for (char ch : msg.sender) {
        h ^= static_cast<uint8_t>(ch);
        h *= 16777619u;
    }
    return kSenderPalette[static_cast<size_t>(h % kSenderPalette.size())];
}

const char* platform_tag(HubClientPlatform p) noexcept {
    switch (p) {
        case HubClientPlatform::Web:     return "[Web]";
        case HubClientPlatform::Desktop: return "[Desktop]";
        case HubClientPlatform::Unknown: break;
    }
    return "";
}

ColorRGBA platform_tag_color(HubClientPlatform p) noexcept {
    if (p == HubClientPlatform::Web) return kTagWeb;
    if (p == HubClientPlatform::Desktop) return kTagDesktop;
    return kTextMuted;
}

void draw_glass_box(IRenderer& renderer, const LayoutRect& r, ColorRGBA fill, ColorRGBA border) {
    if (r.w <= 2 || r.h <= 2) return;
    renderer.fill_rect(r.x - 1, r.y - 1, r.w + 2, r.h + 2, kShadow);
    renderer.fill_rect(r.x, r.y, r.w, r.h, fill);
    renderer.draw_rect(r.x, r.y, r.w, r.h, border);
    if (r.w > 4) renderer.fill_rect(r.x + 1, r.y + 1, r.w - 2, 1, kTopGlint);
}

void draw_solid_btn(IRenderer& renderer, const LayoutRect& r, const std::string& label,
                    ColorRGBA base, ColorRGBA hover, ColorRGBA press, ColorRGBA rim,
                    bool is_hovered, bool is_pressed, FontSize font = FontSize::Px12,
                    ColorRGBA text_col = ColorRGBA{255, 255, 255, 255}) {
    if (r.w <= 2 || r.h <= 2) return;
    const ColorRGBA bg = is_pressed ? press : (is_hovered ? hover : base);
    renderer.fill_rect(r.x, r.y, r.w, r.h, bg);
    renderer.draw_rect(r.x, r.y, r.w, r.h, (is_hovered || is_pressed) ? rim : with_alpha(rim, 165));
    if (!is_pressed && r.w > 4) {
        renderer.fill_rect(r.x + 1, r.y + 1, r.w - 2, 1, ColorRGBA{255, 255, 255, is_hovered ? uint8_t{64} : uint8_t{36}});
    }
    const int32_t max_w = std::max(8, r.w - 10);
    const int32_t tw = std::min(max_w, renderer.get_text_width(label, font));
    const int32_t tx = r.x + (r.w - tw) / 2;
    const int32_t ty = r.y + (r.h - font_cell_height(font)) / 2 + (is_pressed ? 1 : 0);
    renderer.draw_text_squeezed(label, tx, ty, text_col, font, max_w);
}

}  // namespace

// ============================================================================
// Crisp Shared Vector Icons (zero emoji tofu boxes)
// ============================================================================

void HubChatPanel3D::draw_discord_badge(IRenderer& renderer, int32_t x, int32_t y, int32_t size, bool on_blurple) {
    if (size < 10) return;
    if (!on_blurple) {
        renderer.fill_rect(x + 1, y, size - 2, size, kBlurple);
        renderer.fill_rect(x, y + 1, size, size - 2, kBlurple);
    }
    // Stylized geometric controller / Clyde silhouette in crisp white.
    const int32_t cx = x + size / 2;
    const int32_t cy = y + size / 2;
    const int32_t hw = std::max(3, (size * 34) / 100);
    const int32_t hh = std::max(2, (size * 24) / 100);
    const ColorRGBA fg{255, 255, 255, 255};
    const ColorRGBA eye = kBlurple;
    renderer.fill_rect(cx - hw + 1, cy - hh, hw * 2 - 2, hh * 2, fg);
    renderer.fill_rect(cx - hw, cy - hh + 1, hw * 2, hh * 2 - 1, fg);
    // Tiny top bridge notch and bottom ear corners.
    renderer.fill_rect(cx - hw, cy + hh - 1, 2, 2, fg);
    renderer.fill_rect(cx + hw - 2, cy + hh - 1, 2, 2, fg);
    // Two eyes.
    const int32_t eye_dx = std::max(2, hw / 2);
    renderer.fill_rect(cx - eye_dx, cy - 1, 2, 2, eye);
    renderer.fill_rect(cx + eye_dx - 1, cy - 1, 2, 2, eye);
}

void HubChatPanel3D::draw_lock_icon(IRenderer& renderer, int32_t x, int32_t y, ColorRGBA color) {
    // 10x12 padlock icon: shackle arch + solid body + keyhole dot.
    renderer.fill_rect(x + 2, y, 6, 1, color);
    renderer.fill_rect(x + 1, y + 1, 1, 4, color);
    renderer.fill_rect(x + 8, y + 1, 1, 4, color);
    renderer.fill_rect(x, y + 5, 10, 7, color);
    renderer.fill_rect(x + 4, y + 7, 2, 3, ColorRGBA{14, 20, 28, 255});
}

void HubChatPanel3D::draw_checkmark_icon(IRenderer& renderer, int32_t x, int32_t y, ColorRGBA color) {
    // Crisp 9x7 checkmark.
    renderer.fill_rect(x, y + 3, 2, 2, color);
    renderer.fill_rect(x + 2, y + 5, 2, 2, color);
    renderer.fill_rect(x + 4, y + 3, 2, 2, color);
    renderer.fill_rect(x + 6, y + 1, 2, 2, color);
    renderer.fill_rect(x + 7, y, 2, 2, color);
}

void HubChatPanel3D::draw_online_dot(IRenderer& renderer, int32_t cx, int32_t cy, ColorRGBA color) {
    renderer.fill_rect(cx - 2, cy - 3, 4, 6, color);
    renderer.fill_rect(cx - 3, cy - 2, 6, 4, color);
    renderer.fill_rect(cx - 1, cy - 2, 1, 1, ColorRGBA{220, 255, 232, 190});
}

void HubChatPanel3D::draw_clock_icon(IRenderer& renderer, int32_t cx, int32_t cy, ColorRGBA color) {
    renderer.draw_rect(cx - 5, cy - 5, 10, 10, color);
    renderer.fill_rect(cx, cy - 3, 1, 4, color);
    renderer.fill_rect(cx, cy, 3, 1, color);
}

void HubChatPanel3D::draw_rate_toast(IRenderer& renderer, const LayoutRect& rect, const std::string& notice) {
    if (rect.w <= 8 || rect.h <= 8 || notice.empty()) return;
    renderer.fill_rect(rect.x, rect.y, rect.w, rect.h, kAmberBg);
    renderer.draw_rect(rect.x, rect.y, rect.w, rect.h, kAmberBorder);
    renderer.fill_rect(rect.x + 1, rect.y + 1, 3, rect.h - 2, kGold);
    draw_clock_icon(renderer, rect.x + 13, rect.y + rect.h / 2, kGold);
    const int32_t ty = rect.y + (rect.h - font_cell_height(FontSize::Px10)) / 2;
    renderer.draw_text_squeezed(notice, rect.x + 23, ty, kAmberText, FontSize::Px10, std::max(12, rect.w - 30));
}

// ============================================================================
// State & Data Management
// ============================================================================

void HubChatPanel3D::set_account(const HubAccountView& account) {
    const bool was_signed_in = account_.signed_in;
    account_ = account;
    retry_set_clock_ms_ = clock_ms_;
    if (!account_.signed_in) {
        input_focused_ = false;
    } else if (!was_signed_in) {
        rate_limiter_.clear_notice();
    }
}

void HubChatPanel3D::set_messages(std::vector<HubChatLineView> messages, bool hidden, uint32_t live_count) {
    if (hidden || active_tab_ != HubChatTab::Chat || chat_scroll_from_bottom_px_ > 0) {
        unread_count_ += live_count;
    }
    messages_ = std::move(messages);
    if (messages_.size() > 200u) {
        messages_.erase(messages_.begin(), messages_.begin() + static_cast<std::ptrdiff_t>(messages_.size() - 200u));
    }
}

void HubChatPanel3D::append_message(HubChatLineView message, bool count_unread) {
    messages_.push_back(std::move(message));
    if (messages_.size() > 200u) messages_.erase(messages_.begin());
    if (count_unread || active_tab_ != HubChatTab::Chat || chat_scroll_from_bottom_px_ > 0) ++unread_count_;
}

void HubChatPanel3D::set_online_players(std::vector<HubOnlinePlayerView> players) {
    online_players_ = std::move(players);
}

uint32_t HubChatPanel3D::effective_online_count() const noexcept {
    if (has_online_override_) return online_count_override_;
    return static_cast<uint32_t>(online_players_.size());
}

void HubChatPanel3D::note_server_error(std::string_view code, uint32_t retry_after_ms) {
    rate_limiter_.note_server_error(code, now_ms(), retry_after_ms);
}

std::string HubChatPanel3D::active_rate_notice() const {
    return rate_limiter_.active_notice(now_ms());
}

void HubChatPanel3D::set_active_tab(HubChatTab tab) noexcept {
    if (active_tab_ == tab) return;
    active_tab_ = tab;
    if (tab == HubChatTab::Chat) {
        clear_unread();
    } else {
        input_focused_ = false;
    }
}

void HubChatPanel3D::update(float dt_seconds) noexcept {
    const float dt = std::clamp(dt_seconds, 0.0f, 0.25f);
    clock_ms_ += static_cast<double>(dt) * 1000.0;
    pulse_sec_ += dt;
}

// ============================================================================
// Responsive Layout Computation
// ============================================================================

HubChatPanelLayout HubChatPanel3D::compute_layout(const LayoutRect& bounds, HubChatPanelStyle style,
                                                  bool signed_in, bool has_toast,
                                                  bool show_offline_bar, HubChatTab tab) noexcept {
    HubChatPanelLayout lay{};
    lay.card = bounds;
    const int32_t pad = (bounds.w >= 320) ? 12 : 8;
    int32_t cur_y = bounds.y;

    if (style == HubChatPanelStyle::DockedCard) {
        const int32_t head_h = (bounds.h >= 340) ? 40 : 34;
        lay.header = LayoutRect{bounds.x, cur_y, bounds.w, head_h};
        cur_y += head_h;

        const int32_t tab_h = 28;
        const int32_t half_w = bounds.w / 2;
        lay.tab_chat = LayoutRect{bounds.x, cur_y, half_w, tab_h};
        lay.tab_online = LayoutRect{bounds.x + half_w, cur_y, bounds.w - half_w, tab_h};
        cur_y += tab_h + 6;
    } else {
        cur_y += 6;
    }

    const int32_t inner_x = bounds.x + pad;
    const int32_t inner_w = std::max(40, bounds.w - pad * 2);

    // Bottom composer or Guest Sign-In Lock area.
    int32_t bottom_edge = bounds.bottom() - 8;
    if (tab == HubChatTab::Chat && signed_in) {
        const bool show_caption = (style == HubChatPanelStyle::DockedCard && bounds.h >= 300);
        if (show_caption) {
            lay.footer_caption = LayoutRect{inner_x, bottom_edge - 14, inner_w, 14};
            bottom_edge = lay.footer_caption.y - 5;
        }
        const int32_t comp_h = (style == HubChatPanelStyle::DockedCard && bounds.h >= 320) ? 30 : 26;
        const int32_t send_w = std::clamp(inner_w / 5, 52, 72);
        const int32_t comp_y = bottom_edge - comp_h;
        lay.composer_input = LayoutRect{inner_x, comp_y, std::max(40, inner_w - send_w - 6), comp_h};
        lay.composer_send = LayoutRect{lay.composer_input.right() + 6, comp_y, send_w, comp_h};
        bottom_edge = comp_y - 6;
    } else if (tab == HubChatTab::Chat) {
        const bool compact_guest = (style == HubChatPanelStyle::EmbeddedInRoom || bounds.h < 240);
        const int32_t lock_h = compact_guest ? 58 : 88;
        const int32_t lock_y = std::max(cur_y + 24, bottom_edge - lock_h);
        lay.guest_box = LayoutRect{inner_x, lock_y, inner_w, std::max(44, bottom_edge - lock_y)};
        const int32_t btn_h = compact_guest ? 24 : 30;
        lay.guest_signin_btn = LayoutRect{lay.guest_box.x + 10, lay.guest_box.bottom() - btn_h - 8,
                                          std::max(60, lay.guest_box.w - 20), btn_h};
        bottom_edge = lay.guest_box.y - 6;
    }

    if (tab == HubChatTab::Chat && has_toast) {
        const int32_t toast_h = 24;
        if (bottom_edge - cur_y > toast_h + 28) {
            lay.toast = LayoutRect{inner_x, bottom_edge - toast_h, inner_w, toast_h};
            bottom_edge = lay.toast.y - 5;
        }
    }

    if (show_offline_bar) {
        const int32_t bar_h = 24;
        if (bottom_edge - cur_y > bar_h + 28) {
            lay.offline_bar = LayoutRect{inner_x, cur_y, inner_w, bar_h};
            const int32_t retry_w = std::clamp(inner_w / 5, 48, 62);
            lay.retry_btn = LayoutRect{lay.offline_bar.right() - retry_w - 4, lay.offline_bar.y + 3, retry_w, bar_h - 6};
            cur_y += bar_h + 4;
        }
    }

    const int32_t feed_h = std::max(28, bottom_edge - cur_y);
    lay.scrollbar = LayoutRect{inner_x + inner_w - 5, cur_y, 5, feed_h};
    lay.feed = LayoutRect{inner_x, cur_y, std::max(30, inner_w - 8), feed_h};
    return lay;
}

DiscordPillLayout HubChatPanel3D::compute_discord_pill(int32_t right_x, int32_t top_y, int32_t height,
                                                       bool compact, const IRenderer* metrics) const noexcept {
    DiscordPillLayout out{};
    out.compact = compact;
    const int32_t h = std::max(24, height);
    auto text_w = [metrics](const std::string& s, FontSize f) -> int32_t {
        return metrics != nullptr ? metrics->get_text_width(s, f) : static_cast<int32_t>(s.size()) * 7;
    };

    if (!account_.signed_in) {
        const std::string lbl = compact ? "Sign in" : "Sign in with Discord";
        const int32_t w = std::clamp(32 + text_w(lbl, FontSize::Px12) + 12, compact ? 84 : 152, 210);
        out.pill = LayoutRect{right_x - w, top_y, w, h};
        return out;
    }

    const std::string name = account_.display_name.empty() ? "Player" : account_.display_name;
    if (compact) {
        const int32_t w = std::clamp(32 + text_w(name, FontSize::Px12) + 14, 92, 168);
        out.pill = LayoutRect{right_x - w, top_y, w, h};
        return out;
    }

    const std::string label = account_.verified ? (name + " \xC2\xB7 Verified") : name;
    const int32_t sign_out_w = 58;
    const int32_t label_w = text_w(label, FontSize::Px12);
    const int32_t check_extra = account_.verified ? 14 : 0;
    const int32_t w = std::clamp(34 + label_w + check_extra + sign_out_w + 18, 176, 300);
    out.pill = LayoutRect{right_x - w, top_y, w, h};
    out.sign_out = LayoutRect{out.pill.right() - sign_out_w - 5, out.pill.y + 4, sign_out_w, h - 8};
    return out;
}

HubLoginModalLayout HubChatPanel3D::compute_login_modal_layout(int32_t canvas_w, int32_t canvas_h) noexcept {
    HubLoginModalLayout lay{};
    const int32_t w = std::min(canvas_w - 24, 396);
    const int32_t h = std::min(canvas_h - 24, 336);
    lay.card = LayoutRect{(canvas_w - w) / 2, (canvas_h - h) / 2, w, h};
    const int32_t pad = 20;
    const int32_t btn_h = 32;
    const int32_t gap = 10;
    const int32_t btn_y = lay.card.bottom() - 56 - btn_h;
    const int32_t btn_w = (w - pad * 2 - gap) / 2;
    lay.btn_reopen = LayoutRect{lay.card.x + pad, btn_y, btn_w, btn_h};
    lay.btn_cancel = LayoutRect{lay.btn_reopen.right() + gap, btn_y, w - pad * 2 - gap - btn_w, btn_h};
    return lay;
}

// ============================================================================
// Input Handling
// ============================================================================

HubChatPanel3D::HitKind HubChatPanel3D::hit_test_panel(int32_t x, int32_t y,
                                                       const HubChatPanelLayout& lay) const noexcept {
    if (lay.tab_chat.w > 0 && lay.tab_chat.contains(x, y)) return HitKind::TabChat;
    if (lay.tab_online.w > 0 && lay.tab_online.contains(x, y)) return HitKind::TabOnline;
    if (!account_.hub_connected && lay.retry_btn.w > 0 && lay.retry_btn.contains(x, y)) return HitKind::RetryReconnect;
    if (active_tab_ == HubChatTab::Chat) {
        if (account_.signed_in) {
            if (lay.composer_input.contains(x, y)) return HitKind::Input;
            if (lay.composer_send.contains(x, y)) return HitKind::Send;
        } else {
            if (lay.guest_signin_btn.contains(x, y)) return HitKind::GuestSignIn;
        }
    }
    return HitKind::None;
}

HubChatPanel3D::HitKind HubChatPanel3D::hit_test_pill(int32_t x, int32_t y,
                                                      const DiscordPillLayout& pill) const noexcept {
    if (!pill.pill.contains(x, y)) return HitKind::None;
    if (account_.signed_in && pill.sign_out.w > 0 && pill.sign_out.contains(x, y)) {
        return HitKind::PillSignOut;
    }
    return HitKind::PillMain;
}

HubPanelAction HubChatPanel3D::submit_current_input() {
    HubPanelAction act{};
    if (!account_.signed_in) {
        rate_limiter_.note_server_error("login", now_ms());
        return act;
    }
    if (input_text_.empty()) return act;
    const ChatRateVerdict v = rate_limiter_.try_send(input_text_, now_ms());
    if (!v.allowed) {
        return act;  // Keep draft text intact; toast renders active_rate_notice() automatically.
    }
    act.kind = HubPanelActionKind::SendHubChat;
    act.text = input_text_;
    input_text_.clear();
    clear_unread();
    return act;
}

void HubChatPanel3D::on_mouse_move(int32_t x, int32_t y, const LayoutRect& bounds, HubChatPanelStyle style) {
    const HubChatPanelLayout lay = compute_layout(bounds, style, account_.signed_in, !active_rate_notice().empty(),
                                                 !account_.hub_connected, active_tab_);
    hovered_panel_ = hit_test_panel(x, y, lay);
}

bool HubChatPanel3D::on_mouse_down(int32_t x, int32_t y, uint8_t button, const LayoutRect& bounds, HubChatPanelStyle style) {
    if (button != SDL_BUTTON_LEFT) return false;
    const HubChatPanelLayout lay = compute_layout(bounds, style, account_.signed_in, !active_rate_notice().empty(),
                                                 !account_.hub_connected, active_tab_);
    hovered_panel_ = hit_test_panel(x, y, lay);
    pressed_panel_ = hovered_panel_;
    if (hovered_panel_ == HitKind::Input || hovered_panel_ == HitKind::Send) {
        input_focused_ = account_.signed_in && (active_tab_ == HubChatTab::Chat);
        return true;
    }
    if (!bounds.contains(x, y)) {
        input_focused_ = false;
        return false;
    }
    if (hovered_panel_ == HitKind::TabChat || hovered_panel_ == HitKind::TabOnline || hovered_panel_ == HitKind::RetryReconnect) {
        input_focused_ = false;
    }
    return hovered_panel_ != HitKind::None;
}

HubPanelAction HubChatPanel3D::on_mouse_up(int32_t x, int32_t y, uint8_t button, const LayoutRect& bounds,
                                           HubChatPanelStyle style) {
    HubPanelAction act{};
    if (button != SDL_BUTTON_LEFT) return act;
    const HubChatPanelLayout lay = compute_layout(bounds, style, account_.signed_in, !active_rate_notice().empty(),
                                                 !account_.hub_connected, active_tab_);
    const HitKind was = pressed_panel_;
    pressed_panel_ = HitKind::None;
    const HitKind now = hit_test_panel(x, y, lay);
    hovered_panel_ = now;
    if (was == HitKind::None || was != now) return act;

    switch (now) {
        case HitKind::TabChat:
            set_active_tab(HubChatTab::Chat);
            return act;
        case HitKind::TabOnline:
            set_active_tab(HubChatTab::OnlinePlayers);
            return act;
        case HitKind::RetryReconnect:
            if (account_.on_retry_reconnect) {
                account_.on_retry_reconnect();
            }
            return act;
        case HitKind::Send:
            input_focused_ = account_.signed_in;
            return submit_current_input();
        case HitKind::GuestSignIn:
            act.kind = HubPanelActionKind::SignInWithDiscord;
            return act;
        default:
            return act;
    }
}

bool HubChatPanel3D::on_mouse_wheel(int32_t wheel_y, int32_t x, int32_t y, const LayoutRect& bounds,
                                    HubChatPanelStyle style) {
    if (wheel_y == 0 || !bounds.contains(x, y)) return false;
    const HubChatPanelLayout lay = compute_layout(bounds, style, account_.signed_in, !active_rate_notice().empty(),
                                                 !account_.hub_connected, active_tab_);
    if (!lay.feed.contains(x, y)) return false;
    if (active_tab_ == HubChatTab::Chat) {
        chat_scroll_from_bottom_px_ = std::clamp(chat_scroll_from_bottom_px_ + wheel_y * 28, 0, last_chat_max_scroll_);
        if (chat_scroll_from_bottom_px_ == 0) clear_unread();
    } else {
        online_scroll_px_ = std::clamp(online_scroll_px_ - wheel_y * 28, 0, last_online_max_scroll_);
    }
    return true;
}

HubPanelAction HubChatPanel3D::on_key(SDL_Keycode key, uint16_t modifiers, bool repeat) {
    HubPanelAction act{};
    if (!input_focused_ || !account_.signed_in || active_tab_ != HubChatTab::Chat) return act;
    const bool accel = (modifiers & (SDL_KMOD_CTRL | SDL_KMOD_GUI)) != 0;
    if (key == SDLK_ESCAPE) {
        input_focused_ = false;
        return act;
    }
    if (key == SDLK_BACKSPACE) {
        if (accel) input_text_.clear();
        else if (!input_text_.empty()) pop_back_char(input_text_);
        return act;
    }
    if (!repeat && (key == SDLK_RETURN || key == SDLK_KP_ENTER)) {
        return submit_current_input();
    }
    return act;
}

bool HubChatPanel3D::on_text(const std::string& text) {
    if (!input_focused_ || !account_.signed_in || active_tab_ != HubChatTab::Chat) return false;
    for (char ch : text) {
        const unsigned char c = static_cast<unsigned char>(ch);
        if (c < 0x20 || c > 0x7E) continue;
        if (input_text_.size() < 280u) input_text_.push_back(static_cast<char>(c));
    }
    return true;
}

void HubChatPanel3D::on_pill_mouse_move(int32_t x, int32_t y, const DiscordPillLayout& pill) noexcept {
    hovered_pill_ = hit_test_pill(x, y, pill);
}

bool HubChatPanel3D::on_pill_mouse_down(int32_t x, int32_t y, uint8_t button, const DiscordPillLayout& pill) noexcept {
    if (button != SDL_BUTTON_LEFT) return false;
    hovered_pill_ = hit_test_pill(x, y, pill);
    pressed_pill_ = hovered_pill_;
    return hovered_pill_ != HitKind::None;
}

HubPanelAction HubChatPanel3D::on_pill_mouse_up(int32_t x, int32_t y, uint8_t button,
                                                const DiscordPillLayout& pill) noexcept {
    HubPanelAction act{};
    if (button != SDL_BUTTON_LEFT) return act;
    const HitKind was = pressed_pill_;
    pressed_pill_ = HitKind::None;
    const HitKind now = hit_test_pill(x, y, pill);
    hovered_pill_ = now;
    if (was == HitKind::None || was != now) return act;

    if (!account_.signed_in && now == HitKind::PillMain) {
        act.kind = HubPanelActionKind::SignInWithDiscord;
    } else if (account_.signed_in && now == HitKind::PillSignOut) {
        act.kind = HubPanelActionKind::SignOut;
    }
    return act;
}

void HubChatPanel3D::on_modal_mouse_move(int32_t x, int32_t y, int32_t canvas_w, int32_t canvas_h) noexcept {
    if (!login_modal_.open) {
        hovered_modal_ = HitKind::None;
        return;
    }
    const HubLoginModalLayout lay = compute_login_modal_layout(canvas_w, canvas_h);
    if (lay.btn_reopen.contains(x, y)) hovered_modal_ = HitKind::ModalReopen;
    else if (lay.btn_cancel.contains(x, y)) hovered_modal_ = HitKind::ModalCancel;
    else hovered_modal_ = HitKind::None;
}

bool HubChatPanel3D::on_modal_mouse_down(int32_t x, int32_t y, uint8_t button,
                                         int32_t canvas_w, int32_t canvas_h) noexcept {
    if (!login_modal_.open) return false;
    if (button != SDL_BUTTON_LEFT) return true;  // Modal captures all clicks.
    on_modal_mouse_move(x, y, canvas_w, canvas_h);
    pressed_modal_ = hovered_modal_;
    return true;
}

HubPanelAction HubChatPanel3D::on_modal_mouse_up(int32_t x, int32_t y, uint8_t button,
                                                 int32_t canvas_w, int32_t canvas_h) noexcept {
    HubPanelAction act{};
    if (!login_modal_.open || button != SDL_BUTTON_LEFT) return act;
    const HitKind was = pressed_modal_;
    pressed_modal_ = HitKind::None;
    on_modal_mouse_move(x, y, canvas_w, canvas_h);
    if (was != HitKind::None && was == hovered_modal_) {
        if (was == HitKind::ModalReopen) act.kind = HubPanelActionKind::ReopenLoginBrowser;
        else if (was == HitKind::ModalCancel) act.kind = HubPanelActionKind::CancelLogin;
    }
    return act;
}

HubPanelAction HubChatPanel3D::on_modal_key(SDL_Keycode key, bool repeat) noexcept {
    HubPanelAction act{};
    if (!login_modal_.open || repeat) return act;
    if (key == SDLK_ESCAPE) {
        act.kind = HubPanelActionKind::CancelLogin;
    }
    return act;
}

// ============================================================================
// Rendering
// ============================================================================

void HubChatPanel3D::render_discord_pill(IRenderer& renderer, const DiscordPillLayout& pill) const {
    const LayoutRect& r = pill.pill;
    if (r.w <= 4 || r.h <= 4) return;

    const bool hov_main = (hovered_pill_ == HitKind::PillMain);
    const bool prs_main = (pressed_pill_ == HitKind::PillMain);

    if (!account_.signed_in) {
        const ColorRGBA bg = prs_main ? kBlurplePress : (hov_main ? kBlurpleHover : kBlurple);
        renderer.fill_rect(r.x - 1, r.y - 1, r.w + 2, r.h + 2, kShadow);
        renderer.fill_rect(r.x, r.y, r.w, r.h, bg);
        renderer.draw_rect(r.x, r.y, r.w, r.h, kBlurpleRim);
        if (!prs_main && r.w > 4) {
            renderer.fill_rect(r.x + 1, r.y + 1, r.w - 2, 1, ColorRGBA{255, 255, 255, 58});
        }
        const int32_t icon_sz = std::min(16, r.h - 8);
        draw_discord_badge(renderer, r.x + 8, r.y + (r.h - icon_sz) / 2, icon_sz, true);
        const std::string lbl = pill.compact ? "Sign in" : "Sign in with Discord";
        const int32_t tx = r.x + 8 + icon_sz + 7;
        const int32_t ty = r.y + (r.h - font_cell_height(FontSize::Px12)) / 2 + (prs_main ? 1 : 0);
        renderer.draw_text_squeezed(lbl, tx, ty, ColorRGBA{255, 255, 255, 255}, FontSize::Px12,
                                    std::max(12, r.right() - tx - 8));
        return;
    }

    draw_glass_box(renderer, r, kCardBg, with_alpha(kBlurpleRim, 118));
    const int32_t icon_sz = std::min(18, r.h - 8);
    draw_discord_badge(renderer, r.x + 7, r.y + (r.h - icon_sz) / 2, icon_sz, false);

    const std::string name = account_.display_name.empty() ? "Player" : account_.display_name;
    const int32_t text_x = r.x + 7 + icon_sz + 7;
    const int32_t text_y = r.y + (r.h - font_cell_height(FontSize::Px12)) / 2;
    const int32_t right_limit = (pill.sign_out.w > 0) ? (pill.sign_out.x - 6) : (r.right() - 8);

    if (!pill.compact && account_.verified) {
        const std::string label = name + " \xC2\xB7 Verified";
        const int32_t max_lw = std::max(20, right_limit - text_x - 14);
        const int32_t lw = std::min(max_lw, renderer.get_text_width(label, FontSize::Px12));
        renderer.draw_text_squeezed(label, text_x, text_y, kTextPrimary, FontSize::Px12, max_lw);
        draw_checkmark_icon(renderer, text_x + lw + 4, r.y + (r.h - 7) / 2, kBlurpleText);
    } else {
        renderer.draw_text_squeezed(name, text_x, text_y, kTextPrimary, FontSize::Px12,
                                    std::max(16, right_limit - text_x));
    }

    if (pill.sign_out.w > 0) {
        const bool hov_so = (hovered_pill_ == HitKind::PillSignOut);
        const bool prs_so = (pressed_pill_ == HitKind::PillSignOut);
        draw_solid_btn(renderer, pill.sign_out, "Sign out",
                       ColorRGBA{28, 38, 50, 224}, ColorRGBA{44, 56, 72, 240}, ColorRGBA{16, 22, 30, 244},
                       kBorder, hov_so, prs_so, FontSize::Px10, kTextSecondary);
    }
}

void HubChatPanel3D::render_panel(IRenderer& renderer, const LayoutRect& bounds, HubChatPanelStyle style) const {
    if (bounds.w <= 20 || bounds.h <= 20) return;
    const std::string toast_text = active_rate_notice();
    const bool show_offline = !account_.hub_connected;
    const HubChatPanelLayout lay = compute_layout(bounds, style, account_.signed_in, !toast_text.empty(), show_offline, active_tab_);
    const bool caret_on = (static_cast<uint32_t>(clock_ms_) / 380u) % 2u == 0u;

    if (style == HubChatPanelStyle::DockedCard) {
        draw_glass_box(renderer, lay.card, kCardBg, kBorder);

        // Header: "ANTS & UNCLES LOBBY" + status pill (emerald online count OR amber Offline/Connecting pill).
        const FontSize head_font = (bounds.w >= 340) ? FontSize::Px18 : FontSize::Px14;
        const int32_t head_ty = lay.header.y + (lay.header.h - font_cell_height(head_font)) / 2;
        const uint32_t online_n = effective_online_count();
        const std::string status_lbl = account_.hub_connected
            ? (std::to_string(online_n) + " Online")
            : ((account_.connection_status == "Connecting...") ? "Connecting" : "Offline");
        const int32_t pill_w = std::clamp(22 + renderer.get_text_width(status_lbl, FontSize::Px10) + 10, 68, 102);
        int32_t badge_right = lay.header.right() - 10;

        if (!account_.signed_in && bounds.w >= 370) {
            const int32_t gw = 72;
            const LayoutRect guest_pill{badge_right - gw, lay.header.y + (lay.header.h - 20) / 2, gw, 20};
            renderer.fill_rect(guest_pill.x, guest_pill.y, guest_pill.w, guest_pill.h, ColorRGBA{28, 38, 50, 220});
            renderer.draw_rect(guest_pill.x, guest_pill.y, guest_pill.w, guest_pill.h, kBorder);
            const int32_t gtw = std::min(guest_pill.w - 8, renderer.get_text_width("Guest Mode", FontSize::Px10));
            renderer.draw_text_squeezed("Guest Mode", guest_pill.x + (guest_pill.w - gtw) / 2,
                                        guest_pill.y + (guest_pill.h - font_cell_height(FontSize::Px10)) / 2,
                                        kTextSecondary, FontSize::Px10, guest_pill.w - 8);
            badge_right = guest_pill.x - 6;
        }

        const LayoutRect online_pill{badge_right - pill_w, lay.header.y + (lay.header.h - 20) / 2, pill_w, 20};
        const ColorRGBA pill_bg = account_.hub_connected ? kEmeraldBadgeBg : kAmberBg;
        const ColorRGBA pill_border = account_.hub_connected ? with_alpha(kEmerald, 175) : kAmberBorder;
        const ColorRGBA pill_dot = account_.hub_connected ? kEmeraldRim : kGold;
        const ColorRGBA pill_text = account_.hub_connected ? kEmeraldRim : kAmberText;
        renderer.fill_rect(online_pill.x, online_pill.y, online_pill.w, online_pill.h, pill_bg);
        renderer.draw_rect(online_pill.x, online_pill.y, online_pill.w, online_pill.h, pill_border);
        draw_online_dot(renderer, online_pill.x + 10, online_pill.y + online_pill.h / 2, pill_dot);
        renderer.draw_text_squeezed(status_lbl, online_pill.x + 18,
                                    online_pill.y + (online_pill.h - font_cell_height(FontSize::Px10)) / 2,
                                    pill_text, FontSize::Px10, std::max(16, online_pill.w - 22));

        const int32_t title_max_w = std::max(40, online_pill.x - (lay.header.x + 12) - 8);
        renderer.draw_text_squeezed("ANTS & UNCLES LOBBY", lay.header.x + 12, head_ty, kGold, head_font, title_max_w);

        // Tabs: [Lobby Chat | Online Players] (compact labels when narrow).
        const bool narrow_tabs = (bounds.w < 310);
        const std::string t0 = narrow_tabs ? "Chat" : "Lobby Chat";
        const std::string t1 = narrow_tabs ? (std::to_string(online_n) + " Online") : "Online Players";
        renderer.fill_rect(lay.tab_chat.x + 1, lay.tab_chat.y, bounds.w - 2, lay.tab_chat.h, ColorRGBA{16, 24, 34, 196});
        renderer.fill_rect(bounds.x + 1, lay.tab_chat.bottom() - 1, bounds.w - 2, 1, kDivider);

        auto draw_tab = [&](const LayoutRect& tr, const std::string& lbl, bool active, bool hov) {
            if (active) {
                renderer.fill_rect(tr.x + 1, tr.y, tr.w - 2, tr.h - 2, ColorRGBA{20, 32, 44, 210});
                renderer.fill_rect(tr.x + 1, tr.bottom() - 2, tr.w - 2, 2, kEmerald);
            } else if (hov) {
                renderer.fill_rect(tr.x + 1, tr.y, tr.w - 2, tr.h - 2, ColorRGBA{24, 35, 48, 175});
            }
            const int32_t max_w = std::max(16, tr.w - 10);
            const int32_t tw = std::min(max_w, renderer.get_text_width(lbl, FontSize::Px12));
            const ColorRGBA col = active ? kEmeraldRim : (hov ? kTextPrimary : kTextMuted);
            renderer.draw_text_squeezed(lbl, tr.x + (tr.w - tw) / 2,
                                        tr.y + (tr.h - font_cell_height(FontSize::Px12)) / 2, col, FontSize::Px12, max_w);
        };
        draw_tab(lay.tab_chat, t0, active_tab_ == HubChatTab::Chat, hovered_panel_ == HitKind::TabChat);
        draw_tab(lay.tab_online, t1, active_tab_ == HubChatTab::OnlinePlayers, hovered_panel_ == HitKind::TabOnline);
    }

    // Offline / Reconnecting status bar + clickable Retry button (shown even when chat history exists).
    if (show_offline && lay.offline_bar.w > 8 && lay.offline_bar.h > 8) {
        renderer.fill_rect(lay.offline_bar.x, lay.offline_bar.y, lay.offline_bar.w, lay.offline_bar.h, kAmberBg);
        renderer.draw_rect(lay.offline_bar.x, lay.offline_bar.y, lay.offline_bar.w, lay.offline_bar.h, kAmberBorder);
        renderer.fill_rect(lay.offline_bar.x + 1, lay.offline_bar.y + 1, 3, lay.offline_bar.h - 2, kGold);
        draw_online_dot(renderer, lay.offline_bar.x + 12, lay.offline_bar.y + lay.offline_bar.h / 2, kGold);

        std::string bar_status;
        if (account_.retry_in_ms > 0u) {
            const double elapsed = (clock_ms_ >= retry_set_clock_ms_) ? (clock_ms_ - retry_set_clock_ms_) : 0.0;
            const double remain = std::max(0.0, static_cast<double>(account_.retry_in_ms) - elapsed);
            const uint32_t rem_sec = static_cast<uint32_t>((remain + 999.0) / 1000.0);
            bar_status = rem_sec > 0u
                ? ("Offline \xC2\xB7 Retrying in " + std::to_string(rem_sec) + "s")
                : "Reconnecting...";
        } else if (!account_.connection_status.empty()) {
            bar_status = account_.connection_status;
        } else {
            bar_status = "Offline \xC2\xB7 Reconnecting...";
        }
        const int32_t text_x = lay.offline_bar.x + 20;
        const int32_t text_max_w = std::max(20, lay.retry_btn.x - text_x - 6);
        const int32_t text_y = lay.offline_bar.y + (lay.offline_bar.h - font_cell_height(FontSize::Px10)) / 2;
        renderer.draw_text_squeezed(bar_status, text_x, text_y, kAmberText, FontSize::Px10, text_max_w);

        draw_solid_btn(renderer, lay.retry_btn, "Retry",
                       ColorRGBA{56, 42, 18, 236}, ColorRGBA{84, 62, 26, 245}, ColorRGBA{38, 28, 12, 245},
                       kGold, hovered_panel_ == HitKind::RetryReconnect, pressed_panel_ == HitKind::RetryReconnect,
                       FontSize::Px10, kAmberText);
    }

    // Feed well
    renderer.fill_rect(lay.feed.x, lay.feed.y, lay.feed.w, lay.feed.h, kDeepWell);
    renderer.draw_rect(lay.feed.x, lay.feed.y, lay.feed.w, lay.feed.h, ColorRGBA{140, 160, 182, 42});
    renderer.set_clip_rect(lay.feed.x + 2, lay.feed.y + 2, std::max(1, lay.feed.w - 4), std::max(1, lay.feed.h - 4));

    if (active_tab_ == HubChatTab::Chat) {
        struct VisualRow {
            std::string timestamp;
            std::string prefix_tag;
            ColorRGBA prefix_tag_col{};
            std::string sender;
            ColorRGBA sender_col{};
            std::string suffix_tag;
            ColorRGBA suffix_tag_col{};
            std::string body;
            ColorRGBA body_col{};
            bool is_continuation{false};
            int32_t extra_gap_after{0};
        };

        std::vector<VisualRow> rows;
        const bool wide_mode = (lay.feed.w >= 300);
        const int32_t pad_x = 8;
        const int32_t inner_w = std::max(40, lay.feed.w - pad_x * 2);

        if (messages_.empty()) {
            const std::string empty_txt = !account_.connection_status.empty()
                ? account_.connection_status
                : (account_.hub_connected ? "Welcome to Ants & Uncles Lobby!" : "Connecting to Ants & Uncles Lobby...");
            for (const std::string& ln : wrap_label_text(renderer, empty_txt, inner_w, FontSize::Px12)) {
                VisualRow vr{};
                vr.body = ln;
                vr.body_col = kTextMuted;
                rows.push_back(std::move(vr));
            }
        } else {
            for (const HubChatLineView& msg : messages_) {
                if (msg.is_system || msg.sender.empty()) {
                    for (const std::string& ln : wrap_label_text(renderer, msg.text, inner_w, FontSize::Px12)) {
                        VisualRow vr{};
                        vr.body = ln;
                        vr.body_col = kTextMuted;
                        rows.push_back(std::move(vr));
                    }
                    if (!rows.empty()) rows.back().extra_gap_after = 3;
                    continue;
                }

                const ColorRGBA scol = sender_color_for(msg);
                const std::string ptag = platform_tag(msg.platform);
                const ColorRGBA pcol = platform_tag_color(msg.platform);

                if (wide_mode) {
                    // Single-line header prefix + wrapped body (Preview 1 v2).
                    int32_t prefix_w = 0;
                    if (!msg.timestamp.empty()) {
                        prefix_w += renderer.get_text_width(msg.timestamp, FontSize::Px10) + 7;
                    }
                    if (msg.is_mod) {
                        prefix_w += renderer.get_text_width("[MOD] ", FontSize::Px12);
                    }
                    const std::string sender_disp = msg.sender + (ptag.empty() ? ": " : " ");
                    prefix_w += renderer.get_text_width(sender_disp, FontSize::Px12);
                    if (!ptag.empty()) {
                        prefix_w += renderer.get_text_width(ptag + ": ", FontSize::Px12);
                    }

                    const int32_t first_w = std::max(56, inner_w - prefix_w);
                    const int32_t cont_indent = msg.timestamp.empty() ? 0 : (renderer.get_text_width(msg.timestamp, FontSize::Px10) + 7);
                    const int32_t cont_w = std::max(56, inner_w - cont_indent);

                    std::vector<std::string> first_wrap = wrap_label_text(renderer, msg.text, first_w, FontSize::Px12);
                    VisualRow first{};
                    first.timestamp = msg.timestamp;
                    if (msg.is_mod) {
                        first.prefix_tag = "[MOD]";
                        first.prefix_tag_col = kGold;
                    }
                    first.sender = msg.sender;
                    first.sender_col = scol;
                    if (!ptag.empty()) {
                        first.suffix_tag = ptag;
                        first.suffix_tag_col = pcol;
                    }
                    first.body = first_wrap.empty() ? std::string() : first_wrap[0];
                    first.body_col = kTextPrimary;
                    rows.push_back(std::move(first));

                    if (first_wrap.size() > 1u) {
                        std::string rest;
                        for (size_t i = 1u; i < first_wrap.size(); ++i) {
                            if (!rest.empty()) rest.push_back(' ');
                            rest += first_wrap[i];
                        }
                        for (const std::string& ln : wrap_label_text(renderer, rest, cont_w, FontSize::Px12)) {
                            VisualRow cont{};
                            cont.timestamp = msg.timestamp;  // used only to preserve indent width
                            cont.body = ln;
                            cont.body_col = kTextPrimary;
                            cont.is_continuation = true;
                            rows.push_back(std::move(cont));
                        }
                    }
                    if (!rows.empty()) rows.back().extra_gap_after = 5;
                } else {
                    // Compact two-line header + wrapped body (Preview 2 v2 narrow column).
                    VisualRow hdr{};
                    if (msg.is_mod) {
                        hdr.prefix_tag = "[MOD]";
                        hdr.prefix_tag_col = kGold;
                    }
                    hdr.sender = msg.sender;
                    hdr.sender_col = scol;
                    if (!ptag.empty()) {
                        hdr.suffix_tag = ptag;
                        hdr.suffix_tag_col = pcol;
                    }
                    rows.push_back(std::move(hdr));

                    for (const std::string& ln : wrap_label_text(renderer, msg.text, inner_w, FontSize::Px12)) {
                        VisualRow body{};
                        body.body = ln;
                        body.body_col = kTextPrimary;
                        body.is_continuation = true;
                        rows.push_back(std::move(body));
                    }
                    if (!rows.empty()) rows.back().extra_gap_after = 6;
                }
            }
        }

        const int32_t line_h = 16;
        int32_t total_h = 8;
        for (const VisualRow& vr : rows) total_h += line_h + vr.extra_gap_after;
        last_chat_max_scroll_ = std::max(0, total_h - lay.feed.h);
        const int32_t scroll_up = std::clamp(chat_scroll_from_bottom_px_, 0, last_chat_max_scroll_);

        int32_t y = (total_h <= lay.feed.h)
            ? (lay.feed.y + 6)
            : (lay.feed.bottom() - total_h + scroll_up + 4);

        for (const VisualRow& vr : rows) {
            if (y + line_h >= lay.feed.y && y <= lay.feed.bottom()) {
                int32_t x = lay.feed.x + pad_x;
                if (wide_mode && !vr.timestamp.empty()) {
                    const int32_t tsw = renderer.get_text_width(vr.timestamp, FontSize::Px10);
                    if (!vr.is_continuation) {
                        renderer.draw_text(vr.timestamp, x, y + 2, kTextMuted, FontSize::Px10);
                    }
                    x += tsw + 7;
                }
                if (!vr.is_continuation) {
                    if (!vr.prefix_tag.empty()) {
                        renderer.draw_text(vr.prefix_tag, x, y, vr.prefix_tag_col, FontSize::Px12);
                        x += renderer.get_text_width(vr.prefix_tag, FontSize::Px12) + 4;
                    }
                    if (!vr.sender.empty()) {
                        const std::string s_txt = (wide_mode && vr.suffix_tag.empty()) ? (vr.sender + ":") : vr.sender;
                        renderer.draw_text(s_txt, x, y, vr.sender_col, FontSize::Px12);
                        x += renderer.get_text_width(s_txt, FontSize::Px12) + 4;
                    }
                    if (!vr.suffix_tag.empty()) {
                        const std::string st = wide_mode ? (vr.suffix_tag + ":") : vr.suffix_tag;
                        renderer.draw_text(st, x, y, vr.suffix_tag_col, FontSize::Px12);
                        x += renderer.get_text_width(st, FontSize::Px12) + 5;
                    }
                }
                if (!vr.body.empty()) {
                    const int32_t rem_w = std::max(24, lay.feed.right() - x - pad_x);
                    draw_chat_line(renderer, vr.body, x, y, vr.body_col, account_.display_name, rem_w);
                }
            }
            y += line_h + vr.extra_gap_after;
        }
    } else {
        // Online Players roster tab
        const int32_t row_h = 26;
        const int32_t total_h = static_cast<int32_t>(online_players_.size()) * row_h + 8;
        last_online_max_scroll_ = std::max(0, total_h - lay.feed.h);
        const int32_t scroll_px = std::clamp(online_scroll_px_, 0, last_online_max_scroll_);

        if (online_players_.empty()) {
            const std::string empty_msg = account_.hub_connected
                ? "No players listed yet"
                : (!account_.connection_status.empty() ? account_.connection_status : "Connecting to Ants & Uncles Lobby...");
            renderer.draw_text_squeezed(empty_msg, lay.feed.x + 10, lay.feed.y + 12, kTextMuted,
                                        FontSize::Px12, std::max(20, lay.feed.w - 20));
        } else {
            int32_t ry = lay.feed.y + 4 - scroll_px;
            for (const HubOnlinePlayerView& p : online_players_) {
                if (ry + row_h >= lay.feed.y && ry <= lay.feed.bottom()) {
                    const LayoutRect rr{lay.feed.x + 4, ry + 1, lay.feed.w - 8, row_h - 2};
                    renderer.fill_rect(rr.x, rr.y, rr.w, rr.h, ColorRGBA{17, 25, 36, 175});
                    draw_online_dot(renderer, rr.x + 10, rr.y + rr.h / 2, kEmerald);

                    int32_t nx = rr.x + 20;
                    const int32_t ty = rr.y + (rr.h - font_cell_height(FontSize::Px12)) / 2;
                    int32_t right_lim = rr.right() - 6;

                    if (!p.activity.empty()) {
                        const int32_t aw = std::min(rr.w / 2, renderer.get_text_width(p.activity, FontSize::Px10) + 10);
                        renderer.draw_text_squeezed(p.activity, right_lim - aw + 4,
                                                    rr.y + (rr.h - font_cell_height(FontSize::Px10)) / 2,
                                                    kTextMuted, FontSize::Px10, std::max(12, aw - 4));
                        right_lim -= aw + 4;
                    }

                    const std::string ptag = p.is_mod ? "[MOD]" : platform_tag(p.platform);
                    if (!ptag.empty()) {
                        const ColorRGBA tcol = p.is_mod ? kGold : platform_tag_color(p.platform);
                        const int32_t tw = renderer.get_text_width(ptag, FontSize::Px10);
                        if (right_lim - nx > tw + 48) {
                            renderer.draw_text(ptag, right_lim - tw, rr.y + (rr.h - font_cell_height(FontSize::Px10)) / 2,
                                               tcol, FontSize::Px10);
                            right_lim -= tw + 6;
                        }
                    }

                    const ColorRGBA ncol = p.is_mod ? kGold : (p.is_verified ? kBlurpleText : kTextPrimary);
                    renderer.draw_text_squeezed(p.name, nx, ty, ncol, FontSize::Px12, std::max(20, right_lim - nx));
                }
                ry += row_h;
            }
        }
    }
    renderer.clear_clip_rect();

    // Scrollbar
    renderer.fill_rect(lay.scrollbar.x, lay.scrollbar.y, lay.scrollbar.w, lay.scrollbar.h, ColorRGBA{12, 18, 26, 175});
    const int32_t max_sc = (active_tab_ == HubChatTab::Chat) ? last_chat_max_scroll_ : last_online_max_scroll_;
    if (max_sc > 0 && lay.feed.h > 0) {
        const int32_t content_h = lay.feed.h + max_sc;
        const int32_t thumb_h = std::max(18, (lay.scrollbar.h * lay.feed.h) / content_h);
        const int32_t track = std::max(1, lay.scrollbar.h - thumb_h);
        const int32_t pos = (active_tab_ == HubChatTab::Chat)
            ? (max_sc - std::clamp(chat_scroll_from_bottom_px_, 0, max_sc))
            : std::clamp(online_scroll_px_, 0, max_sc);
        const int32_t thumb_y = lay.scrollbar.y + (track * pos) / max_sc;
        renderer.fill_rect(lay.scrollbar.x + 1, thumb_y, lay.scrollbar.w - 2, thumb_h, with_alpha(kBorder, 165));
    }

    // Cooldown / Server Error Toast (Preview 4)
    if (!toast_text.empty() && lay.toast.w > 0 && lay.toast.h > 0) {
        draw_rate_toast(renderer, lay.toast, toast_text);
    }

    if (active_tab_ != HubChatTab::Chat) return;

    // Bottom composer or guest sign-in prompt.
    if (account_.signed_in) {
        renderer.fill_rect(lay.composer_input.x, lay.composer_input.y, lay.composer_input.w, lay.composer_input.h, kDeepWell);
        renderer.draw_rect(lay.composer_input.x, lay.composer_input.y, lay.composer_input.w, lay.composer_input.h,
                           input_focused_ ? kEmerald : kBorder);
        const int32_t ity = lay.composer_input.y + (lay.composer_input.h - font_cell_height(FontSize::Px12)) / 2;
        const int32_t imax = std::max(20, lay.composer_input.w - 16);
        if (input_text_.empty() && !input_focused_) {
            renderer.draw_text_squeezed("Message Ants & Uncles lobby...", lay.composer_input.x + 8, ity,
                                        kTextMuted, FontSize::Px12, imax);
        } else {
            const std::string shown = input_text_ + ((input_focused_ && caret_on) ? "|" : "");
            renderer.draw_text_squeezed(shown, lay.composer_input.x + 8, ity, kTextPrimary, FontSize::Px12, imax);
        }

        draw_solid_btn(renderer, lay.composer_send, "Send",
                       kEmerald, kEmeraldHover, kEmeraldPress, kEmeraldRim,
                       hovered_panel_ == HitKind::Send, pressed_panel_ == HitKind::Send, FontSize::Px12);

        if (lay.footer_caption.w > 0 && lay.footer_caption.h > 0) {
            const std::string who = account_.display_name.empty() ? "Player" : account_.display_name;
            const std::string cap = "Signed in as " + who + " via Discord \xC2\xB7 Rate limited (2 msgs/sec)";
            renderer.draw_text_squeezed(cap, lay.footer_caption.x, lay.footer_caption.y, kTextMuted,
                                        FontSize::Px10, lay.footer_caption.w);
        }
    } else if (lay.guest_box.w > 0 && lay.guest_box.h > 0) {
        // Guest lock box with amber-to-blurple accent border matching Preview 4!
        renderer.fill_rect(lay.guest_box.x, lay.guest_box.y, lay.guest_box.w, lay.guest_box.h, ColorRGBA{17, 23, 33, 236});
        renderer.draw_rect(lay.guest_box.x, lay.guest_box.y, lay.guest_box.w, lay.guest_box.h, with_alpha(kBlurpleRim, 170));
        // Warm gold top & left highlight edge for amber/blurple moderation styling.
        renderer.fill_rect(lay.guest_box.x, lay.guest_box.y, lay.guest_box.w, 1, with_alpha(kGold, 200));
        renderer.fill_rect(lay.guest_box.x, lay.guest_box.y, 2, lay.guest_box.h / 2, with_alpha(kGold, 185));

        const bool compact_guest = (lay.guest_box.h < 76);
        const int32_t headline_y = lay.guest_box.y + (compact_guest ? 7 : 10);
        draw_lock_icon(renderer, lay.guest_box.x + 11, headline_y, kGold);
        const std::string headline = "Sign in with Discord to chat in Ants & Uncles Lobby";
        renderer.draw_text_squeezed(headline, lay.guest_box.x + 26, headline_y, kTextPrimary,
                                    FontSize::Px12, std::max(24, lay.guest_box.w - 36));
        if (!compact_guest) {
            const std::string sub = "Required for community moderation \xC2\xB7 Game room chat is always open to guests";
            renderer.draw_text_squeezed(sub, lay.guest_box.x + 11, headline_y + 18, kTextMuted,
                                        FontSize::Px10, std::max(24, lay.guest_box.w - 22));
        }

        const bool hov_si = (hovered_panel_ == HitKind::GuestSignIn);
        const bool prs_si = (pressed_panel_ == HitKind::GuestSignIn);
        const LayoutRect& sb = lay.guest_signin_btn;
        const ColorRGBA sbg = prs_si ? kBlurplePress : (hov_si ? kBlurpleHover : kBlurple);
        renderer.fill_rect(sb.x, sb.y, sb.w, sb.h, sbg);
        renderer.draw_rect(sb.x, sb.y, sb.w, sb.h, kBlurpleRim);
        if (!prs_si && sb.w > 4) {
            renderer.fill_rect(sb.x + 1, sb.y + 1, sb.w - 2, 1, ColorRGBA{255, 255, 255, 62});
        }
        const std::string btn_lbl = "Sign in with Discord";
        const int32_t icon_sz = std::min(16, sb.h - 8);
        const int32_t lbl_w = std::min(std::max(24, sb.w - icon_sz - 24), renderer.get_text_width(btn_lbl, FontSize::Px12));
        const int32_t group_w = icon_sz + 7 + lbl_w;
        const int32_t gx = sb.x + std::max(6, (sb.w - group_w) / 2);
        draw_discord_badge(renderer, gx, sb.y + (sb.h - icon_sz) / 2, icon_sz, true);
        renderer.draw_text_squeezed(btn_lbl, gx + icon_sz + 7,
                                    sb.y + (sb.h - font_cell_height(FontSize::Px12)) / 2 + (prs_si ? 1 : 0),
                                    ColorRGBA{255, 255, 255, 255}, FontSize::Px12, lbl_w + 4);
    }
}

void HubChatPanel3D::render_login_modal(IRenderer& renderer, int32_t canvas_w, int32_t canvas_h) const {
    if (!login_modal_.open || canvas_w <= 0 || canvas_h <= 0) return;

    renderer.fill_rect(0, 0, canvas_w, canvas_h, ColorRGBA{5, 9, 14, 184});

    const HubLoginModalLayout lay = compute_login_modal_layout(canvas_w, canvas_h);
    const LayoutRect& c = lay.card;
    draw_glass_box(renderer, c, kCardBg, with_alpha(kBlurpleRim, 130));
    renderer.fill_rect(c.x + 1, c.y + 1, c.w - 2, 2, with_alpha(kGold, 155));

    // Title centered: "SIGN IN WITH DISCORD"
    const std::string title = "SIGN IN WITH DISCORD";
    const int32_t tw = std::min(c.w - 32, renderer.get_text_width(title, FontSize::Px20));
    renderer.draw_text_squeezed(title, c.x + (c.w - tw) / 2, c.y + 18, kGold, FontSize::Px20, c.w - 32);

    // Discord badge + animated emerald progress ring + status text
    const int32_t hero_y = c.y + 52;
    draw_discord_badge(renderer, c.x + 24, hero_y + 2, 28, false);

    // Crisp animated ring beside Discord icon (8 dots around a 11px radius).
    const int32_t rcx = c.x + 70;
    const int32_t rcy = hero_y + 16;
    const int32_t active_dot = static_cast<int32_t>(std::floor(pulse_sec_ * 8.0f)) & 7;
    constexpr std::array<std::pair<int32_t, int32_t>, 8> kRingOffsets = {{
        {0, -10}, {7, -7}, {10, 0}, {7, 7}, {0, 10}, {-7, 7}, {-10, 0}, {-7, -7}
    }};
    for (int i = 0; i < 8; ++i) {
        const int32_t dist = (i - active_dot + 8) & 7;
        const bool lit = (login_modal_.stage != HubLoginStage::Error) && (dist < 4);
        const ColorRGBA dc = (login_modal_.stage == HubLoginStage::Error)
            ? ColorRGBA{228, 92, 96, 220}
            : (lit ? with_alpha(kEmeraldRim, static_cast<uint8_t>(255 - dist * 48)) : ColorRGBA{42, 58, 72, 180});
        const auto off = kRingOffsets[static_cast<size_t>(i)];
        renderer.fill_rect(rcx + off.first - 2, rcy + off.second - 2, 4, 4, dc);
    }

    const std::string hero_msg = !login_modal_.status_text.empty()
        ? login_modal_.status_text
        : (login_modal_.stage == HubLoginStage::Starting
            ? "Requesting secure one-time login session..."
            : (login_modal_.stage == HubLoginStage::Finalizing
                ? "Verified! Receiving Discord identity..."
                : "Browser opened \xE2\x80\x94 finish signing in with Discord"));
    const int32_t msg_x = c.x + 92;
    const int32_t msg_w = std::max(80, c.right() - msg_x - 20);
    const auto hero_lines = wrap_label_fitted(renderer, hero_msg, msg_w, FontSize::Px14, 2);
    int32_t hy = hero_y + 2;
    for (const std::string& hl : hero_lines) {
        renderer.draw_text_squeezed(hl, msg_x, hy,
                                    login_modal_.stage == HubLoginStage::Error ? ColorRGBA{255, 160, 160, 255} : kTextPrimary,
                                    FontSize::Px14, msg_w);
        hy += 17;
    }

    // Origin pill: "Authenticating via https://play.playants.org"
    const LayoutRect orig_box{c.x + 20, hero_y + 44, c.w - 40, 28};
    renderer.fill_rect(orig_box.x, orig_box.y, orig_box.w, orig_box.h, kDeepWell);
    renderer.draw_rect(orig_box.x, orig_box.y, orig_box.w, orig_box.h, kBorder);
    const std::string origin_txt = "Authenticating via " +
        (login_modal_.auth_origin.empty() ? std::string("https://play.playants.org") : login_modal_.auth_origin);
    const int32_t otw = std::min(orig_box.w - 16, renderer.get_text_width(origin_txt, FontSize::Px12));
    renderer.draw_text_squeezed(origin_txt, orig_box.x + (orig_box.w - otw) / 2,
                                orig_box.y + (orig_box.h - font_cell_height(FontSize::Px12)) / 2,
                                kTextSecondary, FontSize::Px12, orig_box.w - 16);

    // 3 Step indicators (Preview 4)
    const int32_t step_x = c.x + 30;
    int32_t sy = orig_box.bottom() + 18;
    const int32_t step_pitch = 26;
    const int32_t stage_idx = static_cast<int32_t>(login_modal_.stage);
    constexpr std::array<const char*, 3> kStepLabels = {{
        "1. Requested secure one-time login session",
        "2. Complete Discord sign-in in your web browser...",
        "3. Receive verified Discord identity & chat access"
    }};

    renderer.fill_rect(step_x + 5, sy + 12, 2, step_pitch * 2 - 6, ColorRGBA{52, 68, 84, 190});
    for (int i = 0; i < 3; ++i) {
        const int32_t step_num = i + 1;
        const bool done = (stage_idx > step_num && login_modal_.stage != HubLoginStage::Error);
        const bool active = (stage_idx == step_num) || (login_modal_.stage == HubLoginStage::Idle && step_num == 1);
        const int32_t cy_s = sy + 6;
        if (done) {
            renderer.fill_rect(step_x, cy_s - 6, 12, 12, kEmeraldBadgeBg);
            renderer.draw_rect(step_x, cy_s - 6, 12, 12, kEmerald);
            draw_checkmark_icon(renderer, step_x + 2, cy_s - 3, kEmeraldRim);
        } else if (active) {
            renderer.fill_rect(step_x - 1, cy_s - 7, 14, 14, with_alpha(kGold, 64));
            renderer.fill_rect(step_x + 2, cy_s - 4, 8, 8, kGold);
        } else {
            renderer.fill_rect(step_x + 1, cy_s - 5, 10, 10, kDeepWell);
            renderer.draw_rect(step_x + 1, cy_s - 5, 10, 10, kBorder);
        }
        const ColorRGBA sc = done ? kEmeraldRim : (active ? kTextPrimary : kTextMuted);
        renderer.draw_text_squeezed(kStepLabels[static_cast<size_t>(i)], step_x + 20, sy, sc,
                                    FontSize::Px12, std::max(60, c.right() - (step_x + 20) - 20));
        sy += step_pitch;
    }

    // Reopen Browser + Cancel buttons
    draw_solid_btn(renderer, lay.btn_reopen, "Reopen Browser",
                   kSurfaceBg, ColorRGBA{34, 48, 64, 240}, ColorRGBA{14, 20, 28, 244},
                   with_alpha(kBlurpleRim, 190), hovered_modal_ == HitKind::ModalReopen,
                   pressed_modal_ == HitKind::ModalReopen, FontSize::Px12, kTextPrimary);
    draw_solid_btn(renderer, lay.btn_cancel, "Cancel",
                   kSurfaceBg, ColorRGBA{46, 32, 36, 236}, ColorRGBA{14, 20, 28, 244},
                   kBorder, hovered_modal_ == HitKind::ModalCancel,
                   pressed_modal_ == HitKind::ModalCancel, FontSize::Px12, kTextSecondary);

    // Footer DPAPI / OS-encryption security note
    const int32_t foot_y = c.bottom() - 44;
    renderer.fill_rect(c.x + 16, foot_y, c.w - 32, 1, kDivider);
#if defined(_WIN32)
    const std::string line1 = "Stored safely with OS encryption (Windows DPAPI).";
#elif defined(__APPLE__)
    const std::string line1 = "Stored safely with OS encryption (macOS Keychain).";
#else
    const std::string line1 = "Stored safely with OS-protected credential storage.";
#endif
    const std::string line2 = "Ants never sees your Discord password.";
    const int32_t w1 = std::min(c.w - 44, renderer.get_text_width(line1, FontSize::Px10));
    const int32_t w2 = std::min(c.w - 32, renderer.get_text_width(line2, FontSize::Px10));
    const int32_t l1x = c.x + (c.w - (w1 + 14)) / 2;
    draw_lock_icon(renderer, l1x, foot_y + 8, kTextMuted);
    renderer.draw_text_squeezed(line1, l1x + 14, foot_y + 9, kTextMuted, FontSize::Px10, w1 + 4);
    renderer.draw_text_squeezed(line2, c.x + (c.w - w2) / 2, foot_y + 23, kTextMuted, FontSize::Px10, w2 + 4);
}

}  // namespace ants::app::ui_3d
