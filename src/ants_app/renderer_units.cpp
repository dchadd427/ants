// The units of the renderer: software cursor, y-sorted world entities (plants, ants, visual effects, flower
// droppers), and view-container overlays (burn overlays, selection markers, hill brackets, transients, score
// bubbles). All entity selection, Fog-of-War gating, sub-tick clip prediction, and sorting happen in scene_list.cpp;
// this file draws strictly from SceneList.

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <string>
#include <vector>

#include "ants_app/health_marks.hpp"
#include "ants_app/hud_art.hpp"
#include "ants_app/render3d/vfx_3d.hpp"
#include "ants_app/renderer.hpp"

namespace ants::app {

namespace {

// Draws a 4-corner selection bracket animation (ears / hillears) fitted to a 3D world-space box
// and scaled proportionately with camera zoom. Strictly used in 3D view; 2D Classic never calls this.
void draw_fitted_brackets_3d(const ants::assets::AssetArchive& archive,
                             TextureCache& cache,
                             IRenderBackend2D& backend,
                             const LayoutRect& picture,
                             const LayoutPoint& origin,
                             const ants::assets::AnimationSubItem& sub,
                             int32_t sx,
                             int32_t sy,
                             float cx_off,
                             float cy_off,
                             float half_w,
                             float half_h,
                             float zoom,
                             float part_scale) {
    if (sub.frames.empty()) return;
    int32_t ox0 = 0, oy0 = 0, ox1 = 0, oy1 = 0;
    bool have_bounds = false;
    for (const auto& f : sub.frames) {
        if (f.sprite_index >= archive.sprite_count()) continue;
        const auto& sp = archive.get_sprite(f.sprite_index);
        const int32_t fx0 = f.dx;
        const int32_t fy0 = f.dy;
        const int32_t fx1 = f.dx + static_cast<int32_t>(sp.width);
        const int32_t fy1 = f.dy + static_cast<int32_t>(sp.height);
        if (!have_bounds) {
            ox0 = fx0; oy0 = fy0; ox1 = fx1; oy1 = fy1;
            have_bounds = true;
        } else {
            ox0 = std::min(ox0, fx0); oy0 = std::min(oy0, fy0);
            ox1 = std::max(ox1, fx1); oy1 = std::max(oy1, fy1);
        }
    }
    if (!have_bounds) return;

    const float ocx = 0.5f * static_cast<float>(ox0 + ox1);
    const float ocy = 0.5f * static_cast<float>(oy0 + oy1);
    const float left   = static_cast<float>(sx) + (cx_off - half_w) * zoom;
    const float right  = static_cast<float>(sx) + (cx_off + half_w) * zoom;
    const float top    = static_cast<float>(sy) + (cy_off - half_h) * zoom;
    const float bottom = static_cast<float>(sy) + (cy_off + half_h) * zoom;

    for (size_t k = sub.frames.size(); k-- > 0;) {
        const auto& f = sub.frames[k];
        if (f.sprite_index >= archive.sprite_count()) continue;
        const TextureHandle tex = cache.get_sprite_texture(f.sprite_index, false, TEAM_NONE);
        if (!tex) continue;
        const auto& sp = archive.get_sprite(f.sprite_index);
        const float pcx = static_cast<float>(f.dx) + static_cast<float>(sp.width) * 0.5f;
        const float pcy = static_cast<float>(f.dy) + static_cast<float>(sp.height) * 0.5f;
        const int32_t dw = std::max<int32_t>(1, static_cast<int32_t>(std::lround(static_cast<float>(sp.width) * part_scale)));
        const int32_t dh = std::max<int32_t>(1, static_cast<int32_t>(std::lround(static_cast<float>(sp.height) * part_scale)));
        const int32_t px = (pcx < ocx)
            ? static_cast<int32_t>(std::lround(left))
            : (static_cast<int32_t>(std::lround(right)) - dw);
        const int32_t py = (pcy < ocy)
            ? static_cast<int32_t>(std::lround(top))
            : (static_cast<int32_t>(std::lround(bottom)) - dh);
        const SDL_Rect dst{picture.x + origin.x + px, picture.y + origin.y + py, dw, dh};
        backend.copy(tex, nullptr, &dst);
    }
}

}  // namespace

void Renderer::render_software_cursor(CursorType type, int32_t screen_x, int32_t screen_y, uint32_t anim_tick, const hud_art::Art* art) {
    if (!archive_ || !texture_cache_ || !backend_) return;
    (void)anim_tick;

    uint32_t anim_id = 41; // c_normal
    switch (type) {
        case CursorType::Normal:      anim_id = 41; break;
        case CursorType::Select:      anim_id = 42; break;
        case CursorType::Move:        anim_id = 44; break;
        case CursorType::ThiefTarget: anim_id = 43; break;
        case CursorType::Attack:      anim_id = 33; break;
        case CursorType::ScrollN:     anim_id = 51; break;
        case CursorType::ScrollNE:    anim_id = 46; break;
        case CursorType::ScrollE:     anim_id = 45; break;
        case CursorType::ScrollSE:    anim_id = 49; break;
        case CursorType::ScrollS:     anim_id = 48; break;
        case CursorType::ScrollSW:    anim_id = 52; break;
        case CursorType::ScrollW:     anim_id = 50; break;
        case CursorType::ScrollNW:    anim_id = 47; break;
        case CursorType::Food:        anim_id = 54; break;
        default:                      anim_id = 41; break;
    }

    if (anim_id >= archive_->animation_count()) return;
    const auto& anim = archive_->get_animation(anim_id);
    if (anim.subitems.empty()) return;
    if (art != nullptr && art->loaded() && draw_cursor_art(*art, type, anim, screen_x, screen_y)) return;

    size_t sub_idx = 0;
    if (anim.subitems.size() > 1) {
        uint32_t total_dur_ms = 0;
        for (const auto& sub : anim.subitems) {
            total_dur_ms += (sub.val3 > 0) ? sub.val3 : 100u;
        }
        if (total_dur_ms == 0) total_dur_ms = 1000;
        const uint32_t now_ms = SDL_GetTicks() % total_dur_ms;
        uint32_t accum = 0;
        for (size_t i = 0; i < anim.subitems.size(); ++i) {
            const uint32_t dur = (anim.subitems[i].val3 > 0) ? anim.subitems[i].val3 : 100u;
            if (now_ms < accum + dur) {
                sub_idx = i;
                break;
            }
            accum += dur;
            if (i + 1 == anim.subitems.size()) {
                sub_idx = i;
            }
        }
    }

    draw_frame_parts(anim.subitems[sub_idx], screen_x, screen_y);
}

bool Renderer::draw_cursor_art(const hud_art::Art& art, CursorType type, const ants::assets::AnimationSequence& original, int32_t screen_x, int32_t screen_y) {
    if (cursor_art_generation_ != art.generation()) {
        cursor_art_fit_.fill(-1);
        cursor_art_generation_ = art.generation();
    }
    const size_t index = static_cast<size_t>(type);
    if (index >= cursor_art_fit_.size()) return false;
    const hud_art::Animation* replacement = art.find_animation(original.name);
    if (replacement == nullptr) return false;
    int8_t& fit = cursor_art_fit_[index];
    if (fit < 0) {
        std::vector<hud_art::OriginalCursorFrame> frames;
        bool one_part = true;
        for (const auto& sub : original.subitems) {
            if (sub.frames.size() != 1 || sub.frames[0].sprite_index >= archive_->sprite_count()) {
                one_part = false;
                break;
            }
            const auto& part = sub.frames[0];
            const auto& sprite = archive_->get_sprite(part.sprite_index);
            frames.push_back(hud_art::OriginalCursorFrame{static_cast<int32_t>(sub.val3), part.dx, part.dy,
                                                          static_cast<int32_t>(sprite.width),
                                                          static_cast<int32_t>(sprite.height)});
        }
        fit = one_part && hud_art::cursor_fits(art, *replacement, frames) ? 1 : 0;
    }
    if (fit == 0) return false;
    const uint32_t now_ms = anim_clock_pin_ms_ >= 0 ? static_cast<uint32_t>(anim_clock_pin_ms_) : SDL_GetTicks();
    hud_art::draw_all(*this, art, hud_art::cursor_draws(art, *replacement, hud_art::frame_at(*replacement, now_ms), screen_x, screen_y));
    return true;
}

size_t Renderer::get_anim_subitem_by_time(const ants::assets::AnimationSequence& seq, uint32_t now_ms) {
    return scene_list::looping_frame_at(seq, now_ms);
}

bool Renderer::drawn_point(const ants::sim::WorldState& world, const ants::sim::AntSnapshot& engine_ant, int32_t& x, int32_t& y) const {
    if (!health::ant_drawn(world, hud_team_id_, engine_ant)) return false;
    const AntClipPrediction pred = scene_list::predict_ant_clip(engine_ant, archive_, sub_tick_ms_);
    x = engine_ant.px + pred.dx;
    y = engine_ant.py + pred.dy;
    return true;
}

void Renderer::draw_single_ant(const SceneAnt& ant) {
    int32_t sx = 0;
    int32_t sy = 0;
    camera_.world_to_screen(ant.px, ant.py, sx, sy);
    constexpr int32_t kArtMargin = 160;
    const LayoutRect view = world_view();
    if (sx < view.x - kArtMargin || sx > view.x + view.w + kArtMargin ||
        sy < view.y - kArtMargin || sy > view.y + view.h + kArtMargin) {
        return;
    }

    if (ant.frozen) return;

    ants::sim::AntSnapshot clip_query{};
    clip_query.loco_clip = ant.loco_clip;
    clip_query.loco_mirrored = ant.loco_mirrored;
    const ants::assets::AnimationSequence* loco_seq = scene_list::ant_loco_sequence(archive_, clip_query);
    if (loco_seq && !loco_seq->subitems.empty()) {
        const size_t fi = std::min<size_t>(ant.loco_frame, loco_seq->subitems.size() - 1);
        draw_frame_parts(loco_seq->subitems[fi], sx + ant.pred_dx, sy + ant.pred_dy, ant.loco_mirrored,
                         ant_color(ant.player_id));
    }
}

void Renderer::draw_anthill_selection_brackets(int32_t cx, int32_t cy, uint32_t elapsed_ms) {
    if (archive_ && texture_cache_ && 59 < archive_->animation_count()) {
        const auto& ears_seq = archive_->get_animation(59); // hillears
        if (!ears_seq.subitems.empty()) {
            const size_t sub_idx = get_anim_subitem_by_time(ears_seq, elapsed_ms);
            if (view_3d_active_ && backend_) {
                const float z = camera_.zoom;
                const float pscale = std::clamp(z * 0.88f, 0.48f, 1.75f);
                draw_fitted_brackets_3d(*archive_, *texture_cache_, *backend_, picture_, origin_,
                                        ears_seq.subitems[sub_idx], cx, cy,
                                        0.0f, 22.0f, 56.0f, 54.0f, z, pscale);
                return;
            }
            draw_frame_parts(ears_seq.subitems[sub_idx], cx, cy);
            return;
        }
    }

    // Fallback: draw geometry lines around the 128x128 footprint
    if (!backend_) return;
    const int32_t w = 128;
    const int32_t h = 128;
    const int32_t x = cx - w / 2 + picture_.x;
    const int32_t y = cy - h / 2 + picture_.y;
    const Color4u8 green{50, 220, 50, 255};
    auto line = [&](int32_t x1, int32_t y1, int32_t x2, int32_t y2) {
        backend_->draw_line(x1, y1, x2, y2, green, BlendMode::None);
    };
    const int32_t arm = 20;
    const int32_t thick = 3;

    for (int32_t t = 0; t < thick; ++t) {
        line(x + 2, y + t, x + arm, y + t);
        line(x + t, y + 2, x + t, y + arm);
    }
    line(x + 1, y + 1, x + 2, y);
    line(x, y + 2, x + 1, y + 1);

    for (int32_t t = 0; t < thick; ++t) {
        line(x + w - arm, y + t, x + w - 3, y + t);
        line(x + w - 1 - t, y + 2, x + w - 1 - t, y + arm);
    }
    line(x + w - 3, y, x + w - 2, y + 1);
    line(x + w - 2, y + 1, x + w - 1, y + 2);

    for (int32_t t = 0; t < thick; ++t) {
        line(x + 2, y + h - 1 - t, x + arm, y + h - 1 - t);
        line(x + t, y + h - arm, x + t, y + h - 3);
    }
    line(x, y + h - 3, x + 1, y + h - 2);
    line(x + 1, y + h - 2, x + 2, y + h - 1);

    for (int32_t t = 0; t < thick; ++t) {
        line(x + w - arm, y + h - 1 - t, x + w - 3, y + h - 1 - t);
        line(x + w - 1 - t, y + h - arm, x + w - 1 - t, y + h - 3);
    }
    line(x + w - 1, y + h - 3, x + w - 2, y + h - 2);
    line(x + w - 2, y + h - 2, x + w - 3, y + h - 1);
}

void Renderer::draw_score_number(int32_t amount, int32_t world_x, int32_t world_y) {
    if (font_numbers()) {
        deferred_scores_.push_back(ScoreDigit{amount, world_x, world_y});
        return;
    }
    int32_t value = std::clamp(amount < 0 ? -amount : amount, 0, 999999);
    int32_t divisor = 100000;
    bool leading = true;
    bool sign_pending = true;
    int32_t x = world_x;
    while (divisor > 0) {
        const int32_t digit = value / divisor;
        value %= divisor;
        if (digit != 0 || divisor == 1) leading = false;
        if (!leading) {
            if (sign_pending) {
                draw_template_world(amount > 0 ? anim_id_plus_ : anim_id_minus_, x, world_y);
                x += 9;
                sign_pending = false;
            }
            draw_template_world(anim_id_digit_[digit], x, world_y);
        }
        divisor /= 10;
        x += 9;
    }
}

void Renderer::draw_sorted_entities(const SceneList& scene) {
    const LayoutRect view = world_view();

    for (const SceneSortEntry& entry : scene.sorted_entities) {
        switch (entry.kind) {
            case SceneSortKind::Plant: {
                if (!archive_ || !texture_cache_) break;
                const ScenePlant& p = scene.plants[entry.index];
                draw_template_world(p.anim_id, p.px, p.py);
                break;
            }
            case SceneSortKind::Ant: {
                const SceneAnt& sa = scene.ants[entry.index];
                draw_single_ant(sa);
                draw_ant_number(sa);
                break;
            }
            case SceneSortKind::Effect: {
                if (!archive_ || !texture_cache_) break;
                const SceneEffect& se = scene.effects[entry.index];
                if (se.anim_id < 0 || static_cast<size_t>(se.anim_id) >= archive_->animation_count()) break;
                const auto& seq = archive_->get_animation(static_cast<uint32_t>(se.anim_id));
                if (seq.subitems.empty()) break;
                int32_t sx = 0;
                int32_t sy = 0;
                camera_.world_to_screen(se.px, se.py, sx, sy);
                if (sx < view.x - 320 || sx > view.x + view.w + 320 ||
                    sy < view.y - 320 || sy > view.y + view.h + 320) {
                    break;
                }
                const size_t fi = std::min(se.frame, seq.subitems.size() - 1);
                draw_frame_parts(seq.subitems[fi], sx, sy);
                break;
            }
            case SceneSortKind::FlowerDropper: {
                if (!archive_ || !texture_cache_) break;
                const SceneFlowerDropper& fd = scene.flower_droppers[entry.index];
                if (fd.anim_id < 0 || static_cast<size_t>(fd.anim_id) >= archive_->animation_count()) break;
                const auto& seq = archive_->get_animation(static_cast<uint32_t>(fd.anim_id));
                if (seq.subitems.empty()) break;
                int32_t sx = 0;
                int32_t sy = 0;
                camera_.world_to_screen(fd.px, fd.py, sx, sy);
                const size_t fi = std::min(fd.frame, seq.subitems.size() - 1);
                draw_frame_parts(seq.subitems[fi], sx, sy);
                break;
            }
        }
    }
}

void Renderer::draw_scene_effects(const SceneList& scene, bool skip_3d_vfx) {
    if (!archive_ || !texture_cache_) return;
    const LayoutRect view = world_view();
    for (const SceneSortEntry& entry : scene.sorted_entities) {
        if (entry.kind != SceneSortKind::Effect) continue;
        const SceneEffect& se = scene.effects[entry.index];
        if (skip_3d_vfx && render3d::vfx_3d_handles_effect(se.anim_name)) continue;
        if (se.anim_id < 0 || static_cast<size_t>(se.anim_id) >= archive_->animation_count()) continue;
        const auto& seq = archive_->get_animation(static_cast<uint32_t>(se.anim_id));
        if (seq.subitems.empty()) continue;
        int32_t sx = 0;
        int32_t sy = 0;
        camera_.world_to_screen(se.px, se.py, sx, sy);
        if (sx < view.x - 320 || sx > view.x + view.w + 320 ||
            sy < view.y - 320 || sy > view.y + view.h + 320) {
            continue;
        }
        const size_t fi = std::min(se.frame, seq.subitems.size() - 1);
        draw_frame_parts(seq.subitems[fi], sx, sy);
    }
}

int64_t Renderer::overlay_now_ms() const {
    return anim_clock_pin_ms_ >= 0 ? static_cast<int64_t>(anim_clock_pin_ms_) : static_cast<int64_t>(SDL_GetTicks());
}

void Renderer::draw_overlays(const SceneList& scene, bool skip_3d_vfx) {
    const LayoutRect view = world_view();

    for (const SceneOverlayEntry& entry : scene.sorted_overlays) {
        switch (entry.kind) {
            case SceneOverlayKind::Burn: {
                if (skip_3d_vfx || !archive_ || !texture_cache_) break;
                const SceneBurnOverlay& bo = scene.burn_overlays[entry.index];
                if (bo.anim_id < 0 || static_cast<size_t>(bo.anim_id) >= archive_->animation_count()) break;
                const auto& seq = archive_->get_animation(static_cast<uint32_t>(bo.anim_id));
                if (seq.subitems.empty()) break;
                int32_t sx = 0;
                int32_t sy = 0;
                camera_.world_to_screen(bo.px, bo.py, sx, sy);
                if (sx < view.x - 160 || sx > view.x + view.w + 160 ||
                    sy < view.y - 160 || sy > view.y + view.h + 160) {
                    break;
                }
                const size_t fi = std::min(bo.frame, seq.subitems.size() - 1);
                draw_frame_parts(seq.subitems[fi], sx, sy, false, ant_color(bo.player_id));
                break;
            }
            case SceneOverlayKind::SelectionMarker: {
                if (!archive_ || !texture_cache_) break;
                const SceneSelectionMarker& mk = scene.selection_markers[entry.index];
                if (mk.ears_anim_id >= archive_->animation_count()) break;
                const auto& seq = archive_->get_animation(mk.ears_anim_id);
                if (seq.subitems.empty()) break;
                int32_t sx = 0;
                int32_t sy = 0;
                camera_.world_to_screen(mk.px, mk.py, sx, sy);
                const int32_t margin = view_3d_active_
                    ? static_cast<int32_t>(std::ceil(160.0f * std::max(1.0f, camera_.zoom)))
                    : 160;
                if (sx < view.x - margin || sx > view.x + view.w + margin ||
                    sy < view.y - margin || sy > view.y + view.h + margin) {
                    break;
                }
                const size_t fi = std::min(mk.frame, seq.subitems.size() - 1);
                if (view_3d_active_ && skip_3d_vfx && backend_) {
                    bool is_combat = false;
                    bool is_submerged = false;
                    for (const SceneAnt& sa : scene.ants) {
                        if (sa.id == mk.ant_id) {
                            is_combat = (sa.type == ants::sim::AntType::Combat);
                            is_submerged = (sa.is_swimming || sa.state == ants::sim::UnitState::Swimming);
                            break;
                        }
                    }
                    const float z = camera_.zoom;
                    const float cy_off = is_submerged ? -3.0f : (is_combat ? -12.5f : -11.0f);
                    const float half_w = is_submerged ? 16.0f : (is_combat ? 29.0f : 18.5f);
                    const float half_h = is_submerged ? 16.0f : (is_combat ? 28.5f : 25.0f);
                    const float pscale = is_combat
                        ? std::clamp(z * 0.95f, 0.55f, 1.85f)
                        : std::clamp(z * 0.85f, 0.50f, 1.70f);
                    draw_fitted_brackets_3d(*archive_, *texture_cache_, *backend_, picture_, origin_,
                                            seq.subitems[fi], sx, sy,
                                            0.0f, cy_off, half_w, half_h, z, pscale);
                } else {
                    draw_frame_parts(seq.subitems[fi], sx, sy);
                }
                break;
            }
            case SceneOverlayKind::HillBrackets: {
                if (!scene.has_hill_brackets || !archive_) break;
                const SceneHillBrackets& hb = scene.hill_brackets;
                int32_t sx = 0;
                int32_t sy = 0;
                camera_.world_to_screen(hb.px, hb.py, sx, sy);
                const int32_t hmargin = view_3d_active_
                    ? static_cast<int32_t>(std::ceil(128.0f * std::max(1.0f, camera_.zoom)))
                    : 128;
                if (sx >= view.x - hmargin && sx <= view.x + view.w + hmargin &&
                    sy >= view.y - hmargin && sy <= view.y + view.h + hmargin) {
                    draw_anthill_selection_brackets(sx, sy, hb.elapsed_ms);
                }
                break;
            }
            case SceneOverlayKind::Transient: {
                if (!archive_ || !texture_cache_) break;
                const SceneTransientSprite& ts = scene.transient_sprites[entry.index];
                if (skip_3d_vfx && (ts.anim_name == "xmarks" || ts.anim_name == "XMARKS")) break;
                if (ts.anim_id < 0 || static_cast<size_t>(ts.anim_id) >= archive_->animation_count()) break;
                const auto& seq = archive_->get_animation(static_cast<uint32_t>(ts.anim_id));
                if (seq.subitems.empty()) break;
                int32_t sx = 0;
                int32_t sy = 0;
                camera_.world_to_screen(ts.px, ts.py, sx, sy);
                const size_t fi = std::min(ts.frame, seq.subitems.size() - 1);
                draw_frame_parts(seq.subitems[fi], sx, sy);
                break;
            }
            case SceneOverlayKind::ScoreBubble: {
                if (!archive_ || !texture_cache_) break;
                const SceneScoreBubble& sb = scene.score_bubbles[entry.index];
                draw_score_number(sb.amount, sb.x, sb.y);
                break;
            }
        }
    }
}

}  // namespace ants::app
