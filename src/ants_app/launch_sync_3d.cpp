#include "ants_app/launch_sync_3d.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <string>
#include <utility>

#include "ants_app/hub_chat_panel_3d.hpp"
#include "ants_app/text_layout.hpp"
#include "ants_assets/lvl_parser.hpp"
#include "ants_sim/start_teams.hpp"

namespace ants::app::ui_3d {

namespace {

using assets::ColorRGBA;

constexpr ColorRGBA kGlassCard{14, 19, 24, 224};
constexpr ColorRGBA kGlassDeep{9, 13, 18, 240};
constexpr ColorRGBA kGlassBorder{160, 178, 198, 76};
constexpr ColorRGBA kGlassTopGlint{255, 255, 255, 28};
constexpr ColorRGBA kGlassShadow{4, 7, 10, 184};
constexpr ColorRGBA kDivider{148, 166, 186, 48};

constexpr ColorRGBA kGold{240, 188, 86, 255};
constexpr ColorRGBA kEmeraldRim{112, 244, 168, 235};
constexpr ColorRGBA kEmeraldFill{20, 78, 48, 228};
constexpr ColorRGBA kAmberRim{244, 194, 96, 235};
constexpr ColorRGBA kAmberFill{62, 44, 18, 228};
constexpr ColorRGBA kCoralRim{236, 114, 106, 235};
constexpr ColorRGBA kCoralFill{58, 24, 26, 228};

constexpr ColorRGBA kBtnIdle{22, 30, 40, 222};
constexpr ColorRGBA kBtnHover{34, 46, 60, 240};
constexpr ColorRGBA kBtnPress{12, 18, 24, 246};

constexpr ColorRGBA kTextPrimary{244, 247, 250, 255};
constexpr ColorRGBA kTextSecondary{184, 198, 212, 235};
constexpr ColorRGBA kTextMuted{128, 142, 158, 205};

ColorRGBA with_alpha(ColorRGBA c, uint8_t a) noexcept { return ColorRGBA{c.r, c.g, c.b, a}; }

void draw_glass_card(IRenderer& renderer, const LayoutRect& r, ColorRGBA fill, ColorRGBA border) {
    if (r.w <= 2 || r.h <= 2) return;
    renderer.fill_rect(r.x - 1, r.y - 1, r.w + 2, r.h + 2, kGlassShadow);
    renderer.fill_rect(r.x + 1, r.bottom(), r.w - 2, 2, ColorRGBA{3, 5, 8, 128});
    renderer.fill_rect(r.x, r.y, r.w, r.h, fill);
    renderer.draw_rect(r.x, r.y, r.w, r.h, border);
    if (r.w > 4) renderer.fill_rect(r.x + 1, r.y + 1, r.w - 2, 1, kGlassTopGlint);
}

void draw_lock_icon(IRenderer& renderer, int32_t x, int32_t y, ColorRGBA color) {
    // 8x10 crisp padlock glyph matching MapSelect3D aesthetics.
    renderer.fill_rect(x + 2, y, 4, 1, color);
    renderer.fill_rect(x + 1, y + 1, 1, 3, color);
    renderer.fill_rect(x + 6, y + 1, 1, 3, color);
    renderer.fill_rect(x, y + 4, 8, 6, color);
    renderer.fill_rect(x + 3, y + 6, 2, 2, ColorRGBA{10, 14, 20, 255});
}

void draw_team_dot(IRenderer& renderer, int32_t cx, int32_t cy, uint8_t team, bool dimmed,
                   const CustomTeamColors& custom) {
    const size_t t = static_cast<size_t>(team & 3u);
    const ColorRGBA rim = dimmed ? ColorRGBA{76, 84, 96, 150} : team_colors::accent(team, custom);
    const ColorRGBA core = dimmed ? ColorRGBA{42, 48, 56, 150} : team_colors::core(team, custom);
    const bool classic_black = (t == 3u && !custom[3].has_value());
    renderer.fill_rect(cx - 4, cy - 5, 8, 10, ColorRGBA{4, 7, 10, 224});
    renderer.fill_rect(cx - 5, cy - 4, 10, 8, ColorRGBA{4, 7, 10, 224});
    renderer.fill_rect(cx - 3, cy - 4, 6, 8, rim);
    renderer.fill_rect(cx - 4, cy - 3, 8, 6, rim);
    renderer.fill_rect(cx - 3, cy - 3, 6, 6, core);
    if (!dimmed) {
        renderer.fill_rect(cx - 1, cy - 2, classic_black ? 1 : 2, 1, ColorRGBA{255, 255, 255, 165});
    }
}

std::string format_teams_value(uint8_t seat_teams, const CustomTeamColors& custom) {
    if (seat_teams == uint8_t{0}) return "Free-for-All";
    auto list_team = [&](uint8_t tid) {
        std::string out;
        for (uint8_t s = 0; s < uint8_t{4}; ++s) {
            if (sim::seat_team_at(seat_teams, s) != tid) continue;
            if (!out.empty()) out += "+";
            const std::string cname = team_colors::color_name(s, custom);
            out += cname.empty() ? ("P" + std::to_string(static_cast<unsigned>(s) + 1u)) : cname.substr(0, 1);
        }
        return out;
    };
    const std::string t1 = list_team(sim::kSeatTeam1);
    const std::string t2 = list_team(sim::kSeatTeam2);
    if (!t1.empty() && !t2.empty()) return "Teams (" + t1 + " vs " + t2 + ")";
    if (!t1.empty()) return "Teams (" + t1 + ")";
    if (!t2.empty()) return "Teams (" + t2 + ")";
    return "Teams";
}

}  // namespace

LaunchSync3DLayout LaunchSync3DLayout::compute(int32_t canvas_w, int32_t canvas_h) noexcept {
    LaunchSync3DLayout lay{};
    lay.canvas = {0, 0, canvas_w, canvas_h};
    if (canvas_w <= 0 || canvas_h <= 0) return lay;

    const int32_t max_w = std::max(300, canvas_w - 28);
    const int32_t max_h = std::max(280, canvas_h - 28);
    const int32_t card_w = std::min(max_w, std::clamp(canvas_w - 80, 620, 820));
    const int32_t card_h = std::min(max_h, std::clamp(canvas_h - 72, 412, 476));
    lay.card = {(canvas_w - card_w) / 2, (canvas_h - card_h) / 2, card_w, card_h};

    lay.progress_bar = {lay.card.x + 1, lay.card.y + 1, std::max(1, lay.card.w - 2), 4};

    const int32_t pad = 16;
    const int32_t header_h = 62;
    const int32_t footer_h = 46;
    lay.header_bar = {lay.card.x + pad, lay.card.y + 10, lay.card.w - pad * 2, header_h};
    lay.footer_bar = {lay.card.x + pad, lay.card.bottom() - footer_h - 8, lay.card.w - pad * 2, footer_h};

    const int32_t body_y = lay.header_bar.bottom() + 10;
    const int32_t body_h = std::max(140, lay.footer_bar.y - body_y - 10);
    const int32_t col_gap = 16;
    const int32_t inner_w = lay.card.w - pad * 2;
    const int32_t left_w = std::clamp((inner_w - col_gap) * 41 / 100, 210, 320);
    const int32_t right_w = std::max(220, inner_w - col_gap - left_w);

    lay.left_col = {lay.card.x + pad, body_y, left_w, body_h};
    lay.right_col = {lay.left_col.right() + col_gap, body_y, right_w, body_h};

    // Left column: map preview well on top + 4 locked read-only rule rows underneath.
    const int32_t rule_h = 24;
    const int32_t rule_gap = 5;
    const int32_t rules_total_h = 4 * rule_h + 3 * rule_gap;
    const int32_t well_h = std::max(84, body_h - rules_total_h - 12);
    lay.preview_well = {lay.left_col.x, lay.left_col.y, lay.left_col.w, well_h};

    int32_t ry = lay.preview_well.bottom() + 10;
    for (size_t i = 0; i < lay.rule_rows.size(); ++i) {
        lay.rule_rows[i] = {lay.left_col.x, ry, lay.left_col.w, rule_h};
        ry += rule_h + rule_gap;
    }

    // Right column: seats header + 4 spacious seat cards.
    lay.seats_header = {lay.right_col.x, lay.right_col.y, lay.right_col.w, 22};
    const int32_t seats_top = lay.seats_header.bottom() + 8;
    const int32_t seat_gap = 8;
    const int32_t avail_seats_h = std::max(120, lay.right_col.bottom() - seats_top);
    const int32_t seat_h = std::max(36, (avail_seats_h - 3 * seat_gap) / 4);
    int32_t sy = seats_top;
    for (size_t s = 0; s < lay.seat_rows.size(); ++s) {
        lay.seat_rows[s] = {lay.right_col.x, sy, lay.right_col.w, seat_h};
        sy += seat_h + seat_gap;
    }

    const int32_t back_w = 132;
    const int32_t back_h = 30;
    lay.btn_back = {lay.footer_bar.right() - back_w,
                    lay.footer_bar.y + (lay.footer_bar.h - back_h) / 2,
                    back_w, back_h};

    return lay;
}

void LaunchSync3D::enter(bool animate) noexcept {
    back_hovered_ = false;
    back_pressed_ = false;
    if (animate) transition_.trigger(1.0f);
    else transition_.snap_complete();
}

void LaunchSync3D::set_view(const LaunchSyncView& view) {
    view_ = view;
}

void LaunchSync3D::update(float dt_seconds) noexcept {
    const float dt = std::clamp(dt_seconds, 0.0f, 0.1f);
    transition_.update(dt);
    clock_sec_ += dt;
}

void LaunchSync3D::on_mouse_move(int32_t x, int32_t y, int32_t canvas_w, int32_t canvas_h) noexcept {
    const LaunchSync3DLayout lay = LaunchSync3DLayout::compute(canvas_w, canvas_h);
    back_hovered_ = lay.btn_back.contains(x, y);
}

bool LaunchSync3D::on_mouse_down(int32_t x, int32_t y, uint8_t button, int32_t canvas_w, int32_t canvas_h) noexcept {
    if (button != SDL_BUTTON_LEFT) return false;
    const LaunchSync3DLayout lay = LaunchSync3DLayout::compute(canvas_w, canvas_h);
    back_hovered_ = lay.btn_back.contains(x, y);
    back_pressed_ = back_hovered_;
    return back_pressed_;
}

LaunchSyncAction LaunchSync3D::on_mouse_up(int32_t x, int32_t y, uint8_t button, int32_t canvas_w, int32_t canvas_h) noexcept {
    if (button != SDL_BUTTON_LEFT) return LaunchSyncAction::None;
    const LaunchSync3DLayout lay = LaunchSync3DLayout::compute(canvas_w, canvas_h);
    back_hovered_ = lay.btn_back.contains(x, y);
    const bool fire = back_pressed_ && back_hovered_;
    back_pressed_ = false;
    return fire ? LaunchSyncAction::BackToLobby : LaunchSyncAction::None;
}

LaunchSyncAction LaunchSync3D::on_key(SDL_Keycode key, uint16_t /*modifiers*/, bool repeat) noexcept {
    if (!repeat && key == SDLK_ESCAPE) {
        return LaunchSyncAction::BackToLobby;
    }
    return LaunchSyncAction::None;
}

void LaunchSync3D::count_human_progress(const LaunchSyncView& view, uint32_t& connected_out, uint32_t& total_out) noexcept {
    connected_out = 0u;
    total_out = 0u;
    for (const LaunchSyncSeatView& seat : view.seats) {
        if (seat.status == LaunchSeatStatus::Connected) {
            ++connected_out;
            ++total_out;
        } else if (seat.status == LaunchSeatStatus::Loading) {
            ++total_out;
        }
    }
}

std::string LaunchSync3D::format_map_title(const std::string& map_file) {
    if (map_file.empty()) return "LOADING MAP";
    const size_t slash = map_file.find_last_of("/\\");
    std::string stem = (slash == std::string::npos) ? map_file : map_file.substr(slash + 1u);
    if (stem.size() >= 4u) {
        std::string tail = stem.substr(stem.size() - 4u);
        for (char& ch : tail) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
        if (tail == ".lvl") stem.resize(stem.size() - 4u);
    }
    for (char& ch : stem) {
        if (ch == '_' || ch == '-') ch = ' ';
        else ch = static_cast<char>(std::toupper(static_cast<unsigned char>(ch)));
    }
    return stem.empty() ? std::string("LOADING MAP") : stem;
}

const MapPreview* LaunchSync3D::ensure_preview(const std::string& path, int32_t inner,
                                               IRenderer& renderer, const assets::AssetArchive& archive) {
    if (path.empty() || inner <= 8) return nullptr;
    if (cached_preview_path_ == path && cached_preview_inner_ == inner) {
        return cached_preview_.valid() ? &cached_preview_ : nullptr;
    }
    cached_preview_path_ = path;
    cached_preview_inner_ = inner;
    cached_preview_ = MapPreview{};

    assets::LevelData level;
    if (level.load_from_file(path, nullptr, assets::LevelLimits::for_play_extended())) {
        if (!archive.is_metadata_only()) {
            std::string why;
            cached_preview_ = render_map_preview_world(renderer, level, inner, &why);
        }
        if (!cached_preview_.valid()) {
            cached_preview_ = render_map_preview_3d_in_box(level, inner);
        }
        if (!cached_preview_.valid() && !archive.is_metadata_only()) {
            cached_preview_ = render_map_preview_in_box(level, archive.get_palette(), inner);
        }
    }
    return cached_preview_.valid() ? &cached_preview_ : nullptr;
}

void LaunchSync3D::render(IRenderer& renderer, const assets::AssetArchive& archive, int32_t canvas_w, int32_t canvas_h,
                          bool has_live_backdrop) {
    if (canvas_w <= 0 || canvas_h <= 0) return;

    if (!has_live_backdrop) {
        renderer.fill_rect(0, 0, canvas_w, canvas_h, ColorRGBA{10, 18, 16, 255});
    }
    renderer.fill_rect(0, 0, canvas_w, canvas_h, ColorRGBA{6, 10, 14, has_live_backdrop ? uint8_t{152} : uint8_t{164}});

    const LaunchSync3DLayout lay = LaunchSync3DLayout::compute(canvas_w, canvas_h);
    const int32_t slide_dx = transition_.slide_offset_px();
    const int32_t panel_alpha = transition_.alpha_u8();
    renderer.set_origin(slide_dx, 0);
    renderer.set_alpha_scale(panel_alpha);

    const bool is_error_stage = (view_.stage == LaunchSyncStage::Cancelled || view_.stage == LaunchSyncStage::Failed);
    const ColorRGBA card_border = is_error_stage ? with_alpha(kCoralRim, 160) : with_alpha(kGold, 128);
    draw_glass_card(renderer, lay.card, kGlassCard, card_border);

    // Animated top progress bar
    uint32_t connected_humans = 0u;
    uint32_t total_humans = 0u;
    count_human_progress(view_, connected_humans, total_humans);
    renderer.fill_rect(lay.progress_bar.x, lay.progress_bar.y, lay.progress_bar.w, lay.progress_bar.h, ColorRGBA{18, 26, 36, 220});
    if (is_error_stage) {
        renderer.fill_rect(lay.progress_bar.x, lay.progress_bar.y, lay.progress_bar.w, lay.progress_bar.h, with_alpha(kCoralRim, 210));
    } else {
        float ratio = 0.22f;
        if (view_.stage == LaunchSyncStage::LoadingMatch) {
            ratio = 0.90f;
        } else if (total_humans > 0u) {
            ratio = std::clamp(static_cast<float>(connected_humans) / static_cast<float>(total_humans), 0.18f, 1.0f);
        }
        const int32_t fill_w = std::max(12, static_cast<int32_t>(std::lround(static_cast<float>(lay.progress_bar.w) * ratio)));
        renderer.fill_rect(lay.progress_bar.x, lay.progress_bar.y, fill_w, lay.progress_bar.h, kEmeraldRim);
        // Smooth shimmer highlight sweeping along the progress strip while waiting
        if (ratio < 1.0f || view_.stage != LaunchSyncStage::WaitingForPlayers) {
            const float phase = std::fmod(clock_sec_ * 0.55f, 1.0f);
            const int32_t shim_w = std::max(28, lay.progress_bar.w / 6);
            const int32_t shim_x = lay.progress_bar.x + static_cast<int32_t>(std::lround(phase * static_cast<float>(std::max(1, lay.progress_bar.w - shim_w))));
            renderer.fill_rect(shim_x, lay.progress_bar.y, std::min(shim_w, lay.progress_bar.right() - shim_x),
                               lay.progress_bar.h, ColorRGBA{220, 255, 236, 110});
        }
    }

    // Animated ellipsis for active waiting/loading states
    const int32_t dot_step = static_cast<int32_t>(std::floor(clock_sec_ * 2.2f)) % 3;
    const std::string anim_dots = (dot_step == 0) ? "." : ((dot_step == 1) ? ".." : "...");

    // Header: lock icon + headline + subtitle + room/locked pill on right
    const int32_t lock_x = lay.header_bar.x + 2;
    const int32_t title_y = lay.header_bar.y + 8;
    draw_lock_icon(renderer, lock_x, title_y + 5, is_error_stage ? kCoralRim : kGold);

    std::string headline;
    switch (view_.stage) {
        case LaunchSyncStage::Connecting:        headline = "CONNECTING TO MATCH" + anim_dots; break;
        case LaunchSyncStage::WaitingForPlayers: headline = "WAITING FOR PLAYERS TO CONNECT" + anim_dots; break;
        case LaunchSyncStage::LoadingMatch:      headline = "LOADING MATCH" + anim_dots; break;
        case LaunchSyncStage::Cancelled:         headline = "MATCH START CANCELLED"; break;
        case LaunchSyncStage::Failed:            headline = "COULD NOT JOIN MATCH"; break;
    }

    // Right header badge: LOCKED + room code / lobby number
    int32_t right_badge_left = lay.header_bar.right();
    {
        const std::string lock_txt = is_error_stage ? "LOCKED" : "MATCH LOCKED";
        const int32_t lw = renderer.get_text_width(lock_txt, FontSize::Px10) + 22;
        const LayoutRect lock_pill{right_badge_left - lw, lay.header_bar.y + 8, lw, 22};
        renderer.fill_rect(lock_pill.x, lock_pill.y, lock_pill.w, lock_pill.h, is_error_stage ? kCoralFill : ColorRGBA{52, 40, 16, 224});
        renderer.draw_rect(lock_pill.x, lock_pill.y, lock_pill.w, lock_pill.h, is_error_stage ? with_alpha(kCoralRim, 175) : with_alpha(kGold, 175));
        draw_lock_icon(renderer, lock_pill.x + 6, lock_pill.y + 6, is_error_stage ? kCoralRim : kGold);
        renderer.draw_text(lock_txt, lock_pill.x + 17, lock_pill.y + (lock_pill.h - font_cell_height(FontSize::Px10)) / 2,
                           is_error_stage ? kCoralRim : kGold, FontSize::Px10);
        right_badge_left = lock_pill.x - 8;

        if (!view_.room_code.empty() || view_.lobby_number > 0u) {
            const std::string room_lbl = view_.lobby_number > 0u
                ? ("Lobby #" + std::to_string(view_.lobby_number))
                : ("Room " + view_.room_code);
            const int32_t rw = renderer.get_text_width(room_lbl, FontSize::Px10) + 14;
            const LayoutRect room_pill{right_badge_left - rw, lay.header_bar.y + 8, rw, 22};
            renderer.fill_rect(room_pill.x, room_pill.y, room_pill.w, room_pill.h, kGlassDeep);
            renderer.draw_rect(room_pill.x, room_pill.y, room_pill.w, room_pill.h, kGlassBorder);
            renderer.draw_text_squeezed(room_lbl, room_pill.x + 7,
                                        room_pill.y + (room_pill.h - font_cell_height(FontSize::Px10)) / 2,
                                        kTextSecondary, FontSize::Px10, room_pill.w - 10);
            right_badge_left = room_pill.x - 8;
        }
    }

    const int32_t title_x = lock_x + 15;
    const int32_t title_max_w = std::max(120, right_badge_left - title_x - 6);
    renderer.draw_text_squeezed(headline, title_x, title_y, is_error_stage ? kCoralRim : kGold, FontSize::Px20, title_max_w);

    std::string subtitle = view_.status_detail;
    if (subtitle.empty()) {
        if (view_.stage == LaunchSyncStage::LoadingMatch) {
            subtitle = "All players connected - loading map and syncing match start...";
        } else if (view_.stage == LaunchSyncStage::WaitingForPlayers && total_humans > 0u) {
            subtitle = std::to_string(connected_humans) + " of " + std::to_string(total_humans) +
                       " players connected - match will start automatically once everyone loads.";
        } else if (view_.stage == LaunchSyncStage::Connecting) {
            subtitle = "Connecting to game server and locking in match settings...";
        } else if (view_.stage == LaunchSyncStage::Cancelled) {
            subtitle = "The match start was cancelled. Return to the lobby to try again.";
        } else {
            subtitle = "Could not connect to the match.";
        }
    }
    renderer.draw_text_squeezed(subtitle, title_x, lay.header_bar.y + 36,
                                is_error_stage ? ColorRGBA{255, 212, 208, 255} : kTextSecondary,
                                FontSize::Px12, std::max(120, lay.header_bar.w - 18));
    renderer.fill_rect(lay.header_bar.x, lay.header_bar.bottom() - 1, lay.header_bar.w, 1, kDivider);

    // Left Column: Locked Map Preview Well + Locked Rules
    renderer.fill_rect(lay.preview_well.x, lay.preview_well.y, lay.preview_well.w, lay.preview_well.h, kGlassDeep);
    renderer.draw_rect(lay.preview_well.x, lay.preview_well.y, lay.preview_well.w, lay.preview_well.h, with_alpha(kGold, 88));

    const int32_t caption_h = 34;
    const LayoutRect img_area{lay.preview_well.x + 4, lay.preview_well.y + 4,
                              std::max(16, lay.preview_well.w - 8),
                              std::max(16, lay.preview_well.h - caption_h - 8)};
    const int32_t inner = std::max(32, std::min(img_area.w, img_area.h));
    bool drew_preview = false;
    if (!view_.map_preview_png.empty()) {
        const int32_t px = img_area.x + (img_area.w - inner) / 2;
        const int32_t py = img_area.y + (img_area.h - inner) / 2;
        if (renderer.draw_png_file(view_.map_preview_png, px, py, inner, inner)) {
            renderer.draw_rect(px - 1, py - 1, inner + 2, inner + 2, with_alpha(kGold, 80));
            drew_preview = true;
        }
    }
    if (!drew_preview && !view_.map_full_path.empty()) {
        if (const MapPreview* pv = ensure_preview(view_.map_full_path, inner, renderer, archive); pv != nullptr && pv->valid()) {
            const int32_t px = img_area.x + (img_area.w - pv->width) / 2;
            const int32_t py = img_area.y + (img_area.h - pv->height) / 2;
            renderer.draw_rgba_image(px, py, pv->width, pv->height, pv->rgba.data());
            renderer.draw_rect(px - 1, py - 1, pv->width + 2, pv->height + 2, with_alpha(kGold, 80));
            drew_preview = true;
        }
    }
    if (!drew_preview) {
        const std::string placeholder = view_.map_filename.empty() ? "Syncing map..." : "Map ready";
        const int32_t pw = std::min(img_area.w - 12, renderer.get_text_width(placeholder, FontSize::Px12));
        renderer.draw_text_squeezed(placeholder, img_area.x + (img_area.w - pw) / 2,
                                    img_area.y + (img_area.h - font_cell_height(FontSize::Px12)) / 2,
                                    kTextMuted, FontSize::Px12, std::max(24, img_area.w - 12));
    }

    // Map caption bar at bottom of preview well
    const LayoutRect cap_bar{lay.preview_well.x + 1, lay.preview_well.bottom() - caption_h,
                             lay.preview_well.w - 2, caption_h - 1};
    renderer.fill_rect(cap_bar.x, cap_bar.y, cap_bar.w, cap_bar.h, ColorRGBA{12, 18, 26, 232});
    renderer.fill_rect(cap_bar.x, cap_bar.y, cap_bar.w, 1, kDivider);
    const std::string map_title = !view_.map_title.empty() ? view_.map_title : format_map_title(view_.map_filename);
    const uint32_t mins = view_.map_minutes > 0u ? view_.map_minutes : 12u;
    std::string map_meta = std::to_string(mins) + " min";
    if (view_.map_width > 0u && view_.map_height > 0u) {
        map_meta = std::to_string(view_.map_width) + "x" + std::to_string(view_.map_height) + " \xC2\xB7 " + map_meta;
    }
    const int32_t meta_w = renderer.get_text_width(map_meta, FontSize::Px10);
    const int32_t cap_title_max = std::max(40, cap_bar.w - meta_w - 20);
    renderer.draw_text_squeezed(map_title, cap_bar.x + 8,
                                cap_bar.y + (cap_bar.h - font_cell_height(FontSize::Px14)) / 2,
                                kTextPrimary, FontSize::Px14, cap_title_max);
    renderer.draw_text_squeezed(map_meta, cap_bar.right() - meta_w - 8,
                                cap_bar.y + (cap_bar.h - font_cell_height(FontSize::Px10)) / 2,
                                kTextSecondary, FontSize::Px10, std::max(24, meta_w + 2));

    // Read-only locked rules rows
    const std::array<std::pair<const char*, std::string>, 4> rules = {{
        {"Mode", view_.game_mode == uint8_t{1} ? "187 Kills" : "Highest Score"},
        {"Teams", format_teams_value(view_.seat_teams, view_.custom_colors)},
        {"Fog of War", view_.fog_of_war ? "On" : "Off"},
        {"Ambience", Renderer::lighting_preset_label(view_.lighting_preset)},
    }};
    for (size_t i = 0; i < lay.rule_rows.size(); ++i) {
        const LayoutRect& rr = lay.rule_rows[i];
        renderer.fill_rect(rr.x, rr.y, rr.w, rr.h, ColorRGBA{12, 18, 25, 198});
        renderer.draw_rect(rr.x, rr.y, rr.w, rr.h, ColorRGBA{136, 154, 176, 46});
        const int32_t ty = rr.y + (rr.h - font_cell_height(FontSize::Px12)) / 2;
        renderer.draw_text(rules[i].first, rr.x + 8, ty, kTextMuted, FontSize::Px12);
        const int32_t val_max = std::max(40, rr.w - 92);
        const int32_t vw = std::min(val_max, renderer.get_text_width(rules[i].second, FontSize::Px12));
        renderer.draw_text_squeezed(rules[i].second, rr.right() - vw - 8, ty, kTextPrimary, FontSize::Px12, val_max);
    }

    // Right Column: Players & Bots header + all 4 seats with live Connected / Loading status pills
    {
        const int32_t hy = lay.seats_header.y + (lay.seats_header.h - font_cell_height(FontSize::Px12)) / 2;
        renderer.draw_text("PLAYERS & BOTS", lay.seats_header.x, hy, kGold, FontSize::Px12);
        if (total_humans > 0u) {
            const std::string count_txt = std::to_string(connected_humans) + " / " + std::to_string(total_humans) + " Connected";
            const ColorRGBA count_col = (connected_humans >= total_humans) ? kEmeraldRim : kAmberRim;
            const int32_t cw = renderer.get_text_width(count_txt, FontSize::Px12);
            renderer.draw_text_squeezed(count_txt, lay.seats_header.right() - cw, hy, count_col, FontSize::Px12,
                                        std::max(60, lay.seats_header.w / 2));
        }
        renderer.fill_rect(lay.seats_header.x, lay.seats_header.bottom() - 1, lay.seats_header.w, 1, kDivider);
    }

    const float pulse = 0.5f + 0.5f * std::sin(clock_sec_ * 3.6f);
    for (size_t s = 0; s < lay.seat_rows.size(); ++s) {
        const LayoutRect& sr = lay.seat_rows[s];
        const LaunchSyncSeatView& sv = view_.seats[s];
        const uint8_t seat_idx = static_cast<uint8_t>(s);
        const bool is_active = (sv.status != LaunchSeatStatus::Empty && sv.status != LaunchSeatStatus::Closed);
        const ColorRGBA seat_accent = team_colors::accent(seat_idx, view_.custom_colors);

        const ColorRGBA row_bg = sv.is_local ? ColorRGBA{16, 28, 32, 218}
                               : (is_active ? ColorRGBA{12, 18, 25, 208} : ColorRGBA{10, 14, 20, 152});
        const ColorRGBA row_bd = sv.is_local ? with_alpha(seat_accent, 185)
                               : (sv.status == LaunchSeatStatus::Connected ? with_alpha(kEmeraldRim, 118)
                               : (sv.status == LaunchSeatStatus::Loading ? with_alpha(kAmberRim, static_cast<uint8_t>(110 + static_cast<int32_t>(std::lround(75.0f * pulse))))
                               : ColorRGBA{130, 148, 168, 44}));

        renderer.fill_rect(sr.x, sr.y, sr.w, sr.h, row_bg);
        renderer.draw_rect(sr.x, sr.y, sr.w, sr.h, row_bd);
        renderer.fill_rect(sr.x, sr.y, 4, sr.h, is_active ? seat_accent : ColorRGBA{72, 82, 96, 120});

        const int32_t badge_y = sr.y + sr.h / 2;
        draw_team_dot(renderer, sr.x + 18, badge_y - (is_active ? 7 : 0), seat_idx, !is_active, view_.custom_colors);
        if (is_active) {
            const std::string badge = "P" + std::to_string(s + 1);
            renderer.draw_text(badge, sr.x + 18 - renderer.get_text_width(badge, FontSize::Px10) / 2,
                               badge_y + 1, kTextSecondary, FontSize::Px10);
        }

        // Status pill on right edge of seat row
        std::string status_txt;
        ColorRGBA pill_bg{16, 22, 30, 200};
        ColorRGBA pill_bd{120, 136, 154, 64};
        ColorRGBA pill_fg = kTextMuted;
        bool with_check = false;
        switch (sv.status) {
            case LaunchSeatStatus::Connected:
                status_txt = "Ready";
                pill_bg = kEmeraldFill;
                pill_bd = kEmeraldRim;
                pill_fg = kEmeraldRim;
                with_check = true;
                break;
            case LaunchSeatStatus::Loading:
                if (view_.stage == LaunchSyncStage::LoadingMatch) status_txt = "Loading map";
                else if (sv.progress >= 85) status_txt = "Initializing";
                else status_txt = sv.is_web || sv.progress > 0 ? "Downloading" : "Launching";
                pill_bg = kAmberFill;
                pill_bd = with_alpha(kAmberRim, static_cast<uint8_t>(150 + static_cast<int32_t>(std::lround(90.0f * pulse))));
                pill_fg = kAmberRim;
                break;
            case LaunchSeatStatus::BotReady:
                status_txt = "Bot \xC2\xB7 Ready";
                pill_bg = ColorRGBA{24, 34, 46, 224};
                pill_bd = with_alpha(kGold, 150);
                pill_fg = kGold;
                with_check = true;
                break;
            case LaunchSeatStatus::Closed:
                status_txt = "Closed";
                break;
            case LaunchSeatStatus::Empty:
                status_txt = "Empty";
                break;
        }

        const int32_t percent = with_check ? 100 : std::min<int32_t>(sv.progress, 99);
        if (is_active) status_txt += " " + std::to_string(percent) + "%";
        const int32_t pill_w = 104;
        const int32_t pill_h = 24;
        const LayoutRect pill_r{sr.right() - pill_w - 10, sr.y + (sr.h - pill_h) / 2, pill_w, pill_h};
        renderer.fill_rect(pill_r.x, pill_r.y, pill_r.w, pill_r.h, pill_bg);
        renderer.draw_rect(pill_r.x, pill_r.y, pill_r.w, pill_r.h, pill_bd);
        const int32_t check_extra = with_check ? 13 : 0;
        const int32_t max_pill_txt = std::max(24, pill_r.w - 12 - check_extra);
        const int32_t ptw = std::min(max_pill_txt, renderer.get_text_width(status_txt, FontSize::Px10));
        const int32_t total_content_w = ptw + check_extra;
        const int32_t ptx = pill_r.x + (pill_r.w - total_content_w) / 2;
        const int32_t pty = pill_r.y + (pill_r.h - font_cell_height(FontSize::Px10)) / 2;
        renderer.draw_text_squeezed(status_txt, ptx, pty, pill_fg, FontSize::Px10, max_pill_txt);
        if (with_check) {
            HubChatPanel3D::draw_checkmark_icon(renderer, ptx + ptw + 4, pill_r.y + (pill_r.h - 8) / 2, pill_fg);
        }

        if (is_active) {
            const int32_t width = pill_r.w - 4;
            renderer.fill_rect(pill_r.x + 2, pill_r.bottom() - 5, width, 3, kGlassDeep);
            if (percent > 0) renderer.fill_rect(pill_r.x + 2, pill_r.bottom() - 5, width * percent / 100, 3, pill_fg);
        }

        // Seat name + optional (You), T1/T2, and platform/leader/ping sub-badges
        const int32_t name_x = sr.x + 32;
        const int32_t name_right_lim = pill_r.x - 8;
        const bool has_sub = is_active && (sv.is_web || sv.is_desktop || sv.is_leader || sv.ping_ms >= 0);
        const int32_t name_y = has_sub ? (sr.y + std::max(4, (sr.h - 32) / 2))
                                       : (sr.y + (sr.h - font_cell_height(FontSize::Px14)) / 2);

        std::string display_name = !sv.name.empty() ? sv.name : team_colors::color_name(seat_idx, view_.custom_colors);
        int32_t tags_reserve = 0;
        if (sv.is_local) tags_reserve += 36;
        if (sv.team == sim::kSeatTeam1 || sv.team == sim::kSeatTeam2) tags_reserve += 26;
        const int32_t max_name_w = std::max(36, name_right_lim - name_x - tags_reserve);
        const int32_t actual_nw = std::min(max_name_w, renderer.get_text_width(display_name, FontSize::Px14));
        renderer.draw_text_squeezed(display_name, name_x, name_y, is_active ? kTextPrimary : kTextMuted,
                                    FontSize::Px14, max_name_w);

        int32_t tag_x = name_x + actual_nw + 6;
        if (sv.is_local && tag_x + 30 <= name_right_lim) {
            const LayoutRect you_r{tag_x, name_y + 1, 30, 14};
            renderer.fill_rect(you_r.x, you_r.y, you_r.w, you_r.h, ColorRGBA{20, 62, 42, 224});
            renderer.draw_rect(you_r.x, you_r.y, you_r.w, you_r.h, with_alpha(kEmeraldRim, 165));
            const int32_t yw = renderer.get_text_width("You", FontSize::Px10);
            renderer.draw_text("You", you_r.x + (you_r.w - yw) / 2,
                               you_r.y + (you_r.h - font_cell_height(FontSize::Px10)) / 2,
                               kEmeraldRim, FontSize::Px10);
            tag_x += 34;
        }
        if ((sv.team == sim::kSeatTeam1 || sv.team == sim::kSeatTeam2) && tag_x + 22 <= name_right_lim) {
            const char* tlbl = (sv.team == sim::kSeatTeam1) ? "T1" : "T2";
            const ColorRGBA tbg = (sv.team == sim::kSeatTeam1) ? ColorRGBA{18, 74, 46, 232} : ColorRGBA{74, 52, 16, 232};
            const ColorRGBA tbd = (sv.team == sim::kSeatTeam1) ? kEmeraldRim : kGold;
            const LayoutRect tr{tag_x, name_y + 1, 22, 14};
            renderer.fill_rect(tr.x, tr.y, tr.w, tr.h, tbg);
            renderer.draw_rect(tr.x, tr.y, tr.w, tr.h, with_alpha(tbd, 200));
            const int32_t tw = renderer.get_text_width(tlbl, FontSize::Px10);
            renderer.draw_text(tlbl, tr.x + (tr.w - tw) / 2,
                               tr.y + (tr.h - font_cell_height(FontSize::Px10)) / 2,
                               tbd, FontSize::Px10);
        }

        if (has_sub) {
            int32_t bx = name_x;
            const int32_t by = name_y + 19;
            auto put_sub = [&](const std::string& txt, ColorRGBA bg, ColorRGBA fg) {
                const int32_t w = renderer.get_text_width(txt, FontSize::Px10) + 8;
                if (bx + w > name_right_lim) return;
                renderer.fill_rect(bx, by, w, 13, bg);
                renderer.draw_text(txt, bx + 4, by + 1, fg, FontSize::Px10);
                bx += w + 4;
            };
            if (sv.is_web) {
                put_sub("Web", ColorRGBA{20, 48, 38, 220}, ColorRGBA{128, 232, 174, 255});
            } else if (sv.is_desktop) {
                put_sub("Desktop", ColorRGBA{32, 42, 54, 220}, kTextSecondary);
            }
            if (sv.is_leader) {
                put_sub("Leader", ColorRGBA{68, 52, 18, 228}, kGold);
            }
            if (sv.ping_ms >= 0) {
                put_sub(std::to_string(sv.ping_ms) + " ms", ColorRGBA{18, 26, 36, 210}, kTextMuted);
            }
        }
    }

    // Footer: locked settings note + single "Back to Lobby" button
    renderer.fill_rect(lay.footer_bar.x, lay.footer_bar.y, lay.footer_bar.w, 1, kDivider);
    const int32_t foot_ty = lay.footer_bar.y + (lay.footer_bar.h - font_cell_height(FontSize::Px12)) / 2;
    const std::string foot_note = is_error_stage
        ? "Press Esc or click Back to Lobby to return."
        : "Match map, bots, rules, and ambience are locked.";
    draw_lock_icon(renderer, lay.footer_bar.x + 2, foot_ty + 2, is_error_stage ? kCoralRim : kTextMuted);
    renderer.draw_text_squeezed(foot_note, lay.footer_bar.x + 16, foot_ty,
                                is_error_stage ? ColorRGBA{255, 206, 200, 240} : kTextMuted,
                                FontSize::Px12, std::max(80, lay.btn_back.x - lay.footer_bar.x - 24));

    const ColorRGBA btn_bg = back_pressed_ ? kBtnPress
                           : (back_hovered_ ? kBtnHover
                           : (is_error_stage ? ColorRGBA{54, 34, 24, 232} : kBtnIdle));
    const ColorRGBA btn_bd = (back_hovered_ || back_pressed_ || is_error_stage) ? kGold : kGlassBorder;
    const ColorRGBA btn_fg = (back_hovered_ || back_pressed_ || is_error_stage) ? kGold : kTextPrimary;
    renderer.fill_rect(lay.btn_back.x, lay.btn_back.y, lay.btn_back.w, lay.btn_back.h, btn_bg);
    renderer.draw_rect(lay.btn_back.x, lay.btn_back.y, lay.btn_back.w, lay.btn_back.h, btn_bd);
    if (!back_pressed_ && lay.btn_back.w > 4) {
        renderer.fill_rect(lay.btn_back.x + 1, lay.btn_back.y + 1, lay.btn_back.w - 2, 1,
                           ColorRGBA{255, 255, 255, back_hovered_ ? uint8_t{38} : uint8_t{18}});
    }
    const std::string back_lbl = "Back to Lobby";
    const int32_t max_bw = std::max(24, lay.btn_back.w - 12);
    const int32_t bw = std::min(max_bw, renderer.get_text_width(back_lbl, FontSize::Px12));
    renderer.draw_text_squeezed(back_lbl, lay.btn_back.x + (lay.btn_back.w - bw) / 2,
                                lay.btn_back.y + (lay.btn_back.h - font_cell_height(FontSize::Px12)) / 2 + (back_pressed_ ? 1 : 0),
                                btn_fg, FontSize::Px12, max_bw);

    renderer.set_origin(0, 0);
    renderer.set_alpha_scale(255);
}

}  // namespace ants::app::ui_3d
