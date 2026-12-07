// Classic 2D match dialogs frame helper and wide 2D Classic corner Fullscreen button (hud.hpp).
#include <cstddef>
#include <cstdint>
#include <vector>

#include "ants_app/hud.hpp"
#include "ants_app/renderer.hpp"
#include "hud_internal.hpp"

namespace ants::app {

namespace {

struct Rgb {
    int r, g, b;
};

size_t cell(int32_t x, int32_t y, int32_t w) noexcept {
    return static_cast<size_t>(y) * static_cast<size_t>(w) + static_cast<size_t>(x);
}
size_t area(int32_t w, int32_t h) noexcept {
    return static_cast<size_t>(w) * static_cast<size_t>(h);
}

// The picture on the Classic Fullscreen button: two pixels thick, in an 11 x 11 box; four corner brackets (go fullscreen) and their inward twin (leave)
struct Bar {
    int x, y, w, h;
};
constexpr Bar kEnter[8] = {{0, 0, 4, 2}, {0, 0, 2, 4}, {7, 0, 4, 2}, {9, 0, 2, 4}, {0, 9, 4, 2}, {0, 7, 2, 4}, {7, 9, 4, 2}, {9, 7, 2, 4}};
constexpr Bar kLeave[8] = {{0, 2, 4, 2}, {2, 0, 2, 4}, {7, 2, 4, 2}, {7, 0, 2, 4}, {0, 7, 4, 2}, {2, 7, 2, 4}, {7, 7, 4, 2}, {7, 7, 2, 4}};

struct Picture {
    int32_t w{0}, h{0};
    std::vector<Rgb> px;
    Rgb& at(int32_t x, int32_t y) { return px[cell(x, y, w)]; }
};

bool read_sprite(const assets::AssetArchive& assets, const char* name, Picture& out) {
    const int32_t id = assets.find_sprite_id(name);
    if (id < 0) return false;
    const assets::Sprite& s = assets.get_sprite(static_cast<uint32_t>(id));
    out.w = static_cast<int32_t>(s.width);
    out.h = static_cast<int32_t>(s.height);
    out.px.resize(area(out.w, out.h));
    for (int32_t y = 0; y < out.h; ++y) {
        for (int32_t x = 0; x < out.w; ++x) {
            const assets::ColorRGBA& c = assets.get_palette()[s.get_pixel(static_cast<uint32_t>(x), static_cast<uint32_t>(y))];
            out.at(x, y) = Rgb{c.r, c.g, c.b};
        }
    }
    return true;
}

std::vector<uint8_t> opaque(const Picture& p) {
    std::vector<uint8_t> out(area(p.w, p.h) * 4u);
    for (size_t i = 0; i < p.px.size(); ++i) {
        out[i * 4 + 0] = static_cast<uint8_t>(p.px[i].r);
        out[i * 4 + 1] = static_cast<uint8_t>(p.px[i].g);
        out[i * 4 + 2] = static_cast<uint8_t>(p.px[i].b);
        out[i * 4 + 3] = 255;
    }
    return out;
}

}  // namespace

bool ClassicCorner::build(const assets::AssetArchive& assets) {
    ready_ = false;
    Picture bar, panel, up, down, hover;
    if (!read_sprite(assets, "x0y0.bmp", bar) || !read_sprite(assets, "x458y22.bmp", panel) || !read_sprite(assets, "butquitu.bmp", up) || !read_sprite(assets, "butquitd.bmp", down) ||
        !read_sprite(assets, "butquitr.bmp", hover) || bar.w != 640 || bar.h < 22 || panel.w != 182 || panel.h < 9 || up.w != 46 || up.h != 23 || down.w != 47 || down.h != 23 || hover.w != 25 || hover.h != 13) {
        return false;
    }
    // The plate: the 13 columns right of Quit, rows 7 .. 30, laid again and again from the left of the buttons' old places, every second copy mirrored so that no seam shows
    constexpr int32_t kStrip = 13, kRows = 24;
    Picture strip;
    strip.w = kStrip;
    strip.h = kRows;
    strip.px.resize(area(kStrip, kRows));
    for (int32_t y = 0; y < kRows; ++y) {
        for (int32_t x = 0; x < kStrip; ++x) strip.at(x, y) = y + 7 < 22 ? bar.at(626 + x, y + 7) : panel.at(168 + x, y + 7 - 22);
    }
    plate_w_ = 640 - kPlateLeft;
    Picture plate;
    plate.w = plate_w_;
    plate.h = kRows;
    plate.px.resize(area(plate.w, plate.h));
    for (int32_t y = 0; y < kRows; ++y) {
        for (int32_t x = 0; x < plate.w; ++x) {
            const int32_t k = x % (2 * kStrip);
            plate.at(x, y) = strip.at(k < kStrip ? k : 2 * kStrip - 1 - k, y);
        }
    }
    plate_ = opaque(plate);
    // The button: the Quit button's two ends (its first 9 and last 11 columns, where no letter is) with the picture in the letters' own colors
    for (int leave = 0; leave < 2; ++leave) {
        for (int state = 0; state < 3; ++state) {
            Picture b;
            b.w = kButtonW;
            b.h = kButtonH;
            b.px.resize(area(b.w, b.h));
            int32_t ox = 4, oy = 4;
            Rgb ink{251, 251, 255}, shade{0, 0, 0};
            for (int32_t y = 0; y < kButtonH; ++y) {
                for (int32_t x = 0; x < kButtonW; ++x) {
                    if (state == 2) b.at(x, y) = x < 10 ? down.at(x, y) : down.at(37 + (x - 10), y);
                    else b.at(x, y) = x < 9 ? up.at(x, y) : up.at(35 + (x - 9), y);
                }
            }
            if (state == 2) {
                ox = 5;
                oy = 6;
                ink = Rgb{191, 239, 227};
            } else if (state == 1) {
                for (int32_t y = 0; y < 13; ++y) {
                    for (int32_t x = 3; x < 17; ++x) b.at(x, 3 + y) = hover.at(0, y);          // the original's hover lays a lighter label on the face: its ground rows
                }
                shade = Rgb{19, 43, 27};
            }
            const Bar* bars = leave != 0 ? kLeave : kEnter;
            for (int layer = 0; layer < 2; ++layer) {
                const int32_t d = layer == 0 ? 1 : 0;
                const Rgb col = layer == 0 ? shade : ink;
                for (int i = 0; i < 8; ++i) {
                    for (int32_t y = 0; y < bars[i].h; ++y) {
                        for (int32_t x = 0; x < bars[i].w; ++x) b.at(ox + bars[i].x + d + x, oy + bars[i].y + d + y) = col;
                    }
                }
            }
            buttons_[static_cast<size_t>(leave) * 3 + static_cast<size_t>(state)] = opaque(b);
        }
    }
    ready_ = true;
    return true;
}

void HUD::draw_dialog_frame(IRenderer& renderer, const assets::AssetArchive& assets) {
    hud_detail::draw_std_dialog(renderer, assets);
}

bool HUD::fullscreen_button_active() const noexcept {
    return fullscreen_button_.w > 0 && !is_modal_open();
}

// The Classic look's top bar has the three buttons painted in: where they stood the plate is laid again (from the plate's own end columns), and draw_top_button draws them 8 pixels further left
void HUD::draw_top_buttons_corner(IRenderer& renderer, const assets::AssetArchive& assets) {
    if (!top_buttons_moved()) return;
    if (!classic_corner_built_) {
        classic_corner_built_ = true;
        classic_corner_.build(assets);
    }
    if (classic_corner_.ready()) renderer.draw_rgba_blended(layout_.right(ClassicCorner::kPlateLeft), 7, classic_corner_.plate_w(), 24, classic_corner_.plate().data());
}

void HUD::draw_fullscreen_button(IRenderer& renderer, const assets::AssetArchive& assets) {
    if (fullscreen_button_.w <= 0) return;
    const int state = fullscreen_button_.is_pressed ? 2 : (fullscreen_button_.is_hovered ? 1 : 0);
    if (!classic_corner_built_) {
        classic_corner_built_ = true;
        classic_corner_.build(assets);
    }
    if (classic_corner_.ready()) renderer.draw_rgba_blended(fullscreen_button_.x, fullscreen_button_.y, ClassicCorner::kButtonW, ClassicCorner::kButtonH, classic_corner_.button(state, fullscreen_on_).data());
}

}  // namespace ants::app
