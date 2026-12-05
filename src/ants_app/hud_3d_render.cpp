#include "ants_app/hud_3d.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>

#include "ants_app/display_name.hpp"
#include "ants_app/text_layout.hpp"

namespace ants::app::hud_3d {

namespace {

using assets::ColorRGBA;

// Sleek dark translucent glass palette (modern floating RTS HUD aesthetic).
constexpr ColorRGBA kGlassFill{14, 19, 24, 204};        // rgba(14, 19, 24, 0.80)
constexpr ColorRGBA kGlassDeep{9, 13, 18, 224};         // recessed wells / input box
constexpr ColorRGBA kGlassShadow{4, 7, 10, 170};        // crisp outer halo
constexpr ColorRGBA kGlassBorder{160, 178, 198, 66};    // thin frosted glass edge
constexpr ColorRGBA kGlassTopGlint{255, 255, 255, 28};  // subtle inner top highlight
constexpr ColorRGBA kDivider{148, 166, 186, 44};

constexpr ColorRGBA kAmber{240, 188, 86, 255};
constexpr ColorRGBA kTextPrimary{240, 245, 250, 255};
constexpr ColorRGBA kTextSecondary{176, 190, 206, 235};
constexpr ColorRGBA kTextMuted{122, 136, 152, 190};

constexpr ColorRGBA kEmeraldFill{28, 178, 98, 255};
constexpr ColorRGBA kEmeraldSheen{96, 236, 158, 215};
constexpr ColorRGBA kHpMidFill{236, 178, 56, 255};
constexpr ColorRGBA kHpLowFill{226, 74, 78, 255};
constexpr ColorRGBA kAllyBadgeBorder{88, 228, 158, 190};
constexpr ColorRGBA kAllyBadgeText{134, 246, 188, 255};

constexpr ColorRGBA kBtnIdle{22, 30, 38, 210};
constexpr ColorRGBA kBtnHover{34, 46, 58, 232};
constexpr ColorRGBA kBtnPress{12, 18, 24, 240};
constexpr ColorRGBA kBtnActive{52, 42, 22, 228};

// Team accent colors: 0=Green, 1=Red, 2=Blue, 3=Black (high-contrast slate/silver rim on dark glass).
constexpr std::array<ColorRGBA, 4> kTeamAccent = {{
    ColorRGBA{56, 208, 118, 255},   // Green
    ColorRGBA{234, 78, 86, 255},    // Red
    ColorRGBA{82, 152, 252, 255},   // Blue
    ColorRGBA{176, 184, 198, 255},  // Black (bright obsidian-silver accent)
}};

constexpr std::array<ColorRGBA, 4> kTeamCore = {{
    ColorRGBA{44, 188, 102, 255},
    ColorRGBA{222, 62, 72, 255},
    ColorRGBA{66, 136, 244, 255},
    ColorRGBA{54, 60, 72, 255},
}};

constexpr std::array<const char*, 4> kTeamColorNames = {{"Green", "Red", "Blue", "Black"}};

ColorRGBA with_alpha(ColorRGBA c, uint8_t a) noexcept {
    return ColorRGBA{c.r, c.g, c.b, a};
}

/// Draws a sleek dark-glass floating panel with outer drop shadow, thin border, and inner top glint.
void draw_glass_panel(IRenderer& renderer, const LayoutRect& r, ColorRGBA fill = kGlassFill,
                      ColorRGBA border = kGlassBorder) {
    if (r.w <= 2 || r.h <= 2) return;
    renderer.fill_rect(r.x - 1, r.y - 1, r.w + 2, r.h + 2, kGlassShadow);
    renderer.fill_rect(r.x + 1, r.bottom(), r.w - 2, 2, ColorRGBA{3, 5, 8, 120});
    renderer.fill_rect(r.x, r.y, r.w, r.h, fill);
    renderer.draw_rect(r.x, r.y, r.w, r.h, border);
    if (r.w > 4) {
        renderer.fill_rect(r.x + 1, r.y + 1, r.w - 2, 1, kGlassTopGlint);
    }
}

/// Draws a crisp 100% procedural 8-tooth Gear icon button (zero 1998 sprites) that opens the Escape / Game Menu.
void draw_gear_button(IRenderer& renderer, const LayoutRect& r, bool hovered, bool pressed, bool active) {
    if (r.w <= 4 || r.h <= 4) return;
    ColorRGBA bg = kBtnIdle;
    ColorRGBA border = ColorRGBA{148, 166, 186, 56};
    ColorRGBA fg = ColorRGBA{214, 224, 236, 240};
    if (pressed) {
        bg = kBtnPress;
        border = kAmber;
        fg = kAmber;
    } else if (active) {
        bg = kBtnActive;
        border = kAmber;
        fg = kAmber;
    } else if (hovered) {
        bg = kBtnHover;
        border = with_alpha(kAmber, 200);
        fg = ColorRGBA{252, 226, 152, 255};
    }

    renderer.fill_rect(r.x, r.y, r.w, r.h, bg);
    renderer.draw_rect(r.x, r.y, r.w, r.h, border);
    if (!pressed && r.w > 4) {
        renderer.fill_rect(r.x + 1, r.y + 1, r.w - 2, 1,
                           ColorRGBA{255, 255, 255, hovered ? uint8_t{36} : uint8_t{18}});
    }

    const int32_t cx = r.x + r.w / 2;
    const int32_t cy = r.y + r.h / 2 + (pressed ? 1 : 0);

    // Subtle dark drop shadow behind gear silhouette
    const ColorRGBA shadow{4, 7, 10, 160};
    renderer.fill_rect(cx - 4, cy - 3, 9, 8, shadow);
    renderer.fill_rect(cx - 3, cy - 4, 7, 10, shadow);

    // 8 procedural gear teeth (N, S, E, W, NE, NW, SE, SW)
    renderer.fill_rect(cx - 1, cy - 6, 2, 2, fg);   // N
    renderer.fill_rect(cx - 1, cy + 4, 2, 2, fg);   // S
    renderer.fill_rect(cx - 6, cy - 1, 2, 2, fg);   // W
    renderer.fill_rect(cx + 4, cy - 1, 2, 2, fg);   // E
    renderer.fill_rect(cx - 5, cy - 5, 2, 2, fg);   // NW
    renderer.fill_rect(cx + 3, cy - 5, 2, 2, fg);   // NE
    renderer.fill_rect(cx - 5, cy + 3, 2, 2, fg);   // SW
    renderer.fill_rect(cx + 3, cy + 3, 2, 2, fg);   // SE

    // Smooth circular gear ring
    renderer.fill_rect(cx - 3, cy - 4, 6, 8, fg);
    renderer.fill_rect(cx - 4, cy - 3, 8, 6, fg);

    // Center axle cutout
    renderer.fill_rect(cx - 2, cy - 2, 4, 4, bg);
    renderer.draw_rect(cx - 2, cy - 2, 4, 4, ColorRGBA{8, 12, 16, 180});

    // Subtle specular glint on upper-left rim
    renderer.fill_rect(cx - 2, cy - 4, 3, 1, ColorRGBA{255, 255, 255, hovered || active ? uint8_t{120} : uint8_t{72}});
}

/// Draws the unobtrusive translucent corner chip shown while 3D chat is auto-hidden.
void draw_chat_chip(IRenderer& renderer, const LayoutRect& chip, bool chat_writable, bool hovered) {
    if (chip.w <= 4 || chip.h <= 4) return;
    renderer.fill_rect(chip.x - 1, chip.y - 1, chip.w + 2, chip.h + 2, ColorRGBA{4, 7, 10, 72});
    renderer.fill_rect(chip.x, chip.y, chip.w, chip.h,
                       ColorRGBA{14, 19, 24, hovered ? uint8_t{188} : uint8_t{140}});
    renderer.draw_rect(chip.x, chip.y, chip.w, chip.h,
                       hovered ? with_alpha(kAmber, 180) : ColorRGBA{160, 178, 198, 72});
    if (chip.w > 4) {
        renderer.fill_rect(chip.x + 1, chip.y + 1, chip.w - 2, 1, ColorRGBA{255, 255, 255, 22});
    }
    const int32_t px = chip.x + 6;
    const int32_t py = chip.y + (chip.h - 4) / 2;
    renderer.fill_rect(px, py, 5, 4, with_alpha(kAmber, hovered ? uint8_t{230} : uint8_t{175}));
    renderer.fill_rect(px + 1, py + 4, 2, 1, with_alpha(kAmber, hovered ? uint8_t{200} : uint8_t{140}));

    const std::string label = chat_writable ? "Chat [Enter]" : "Chat";
    const int32_t text_x = px + 8;
    const int32_t max_w = std::max(8, chip.right() - 4 - text_x);
    const int32_t tw = std::min(max_w, renderer.get_text_width(label, FontSize::Px10));
    const int32_t ty = chip.y + (chip.h - font_cell_height(FontSize::Px10)) / 2;
    const ColorRGBA col = hovered ? ColorRGBA{244, 248, 252, 240} : ColorRGBA{212, 222, 234, 188};
    renderer.draw_text_squeezed(label, text_x + std::max(0, (max_w - tw) / 2), ty, col, FontSize::Px10, max_w);
}

/// Draws chamfered warm-gold L-brackets at all four corners of a tactical bezel frame.
void draw_corner_brackets(IRenderer& renderer, const LayoutRect& r, int32_t arm,
                          ColorRGBA gold, ColorRGBA glint, ColorRGBA shadow) {
    if (r.w < arm * 2 + 4 || r.h < arm * 2 + 4) return;
    // Top-left
    renderer.fill_rect(r.x - 1, r.y - 1, arm + 2, 3, shadow);
    renderer.fill_rect(r.x - 1, r.y - 1, 3, arm + 2, shadow);
    renderer.fill_rect(r.x + 1, r.y, arm - 1, 2, gold);
    renderer.fill_rect(r.x, r.y + 1, 2, arm - 1, gold);
    renderer.fill_rect(r.x + 1, r.y + 1, 1, 1, glint);
    // Top-right
    renderer.fill_rect(r.right() - arm - 1, r.y - 1, arm + 2, 3, shadow);
    renderer.fill_rect(r.right() - 2, r.y - 1, 3, arm + 2, shadow);
    renderer.fill_rect(r.right() - arm, r.y, arm - 1, 2, gold);
    renderer.fill_rect(r.right() - 2, r.y + 1, 2, arm - 1, gold);
    renderer.fill_rect(r.right() - 2, r.y + 1, 1, 1, glint);
    // Bottom-left
    renderer.fill_rect(r.x - 1, r.bottom() - 2, arm + 2, 3, shadow);
    renderer.fill_rect(r.x - 1, r.bottom() - arm - 1, 3, arm + 2, shadow);
    renderer.fill_rect(r.x + 1, r.bottom() - 2, arm - 1, 2, gold);
    renderer.fill_rect(r.x, r.bottom() - arm, 2, arm - 1, gold);
    renderer.fill_rect(r.x + 1, r.bottom() - 2, 1, 1, glint);
    // Bottom-right
    renderer.fill_rect(r.right() - arm - 1, r.bottom() - 2, arm + 2, 3, shadow);
    renderer.fill_rect(r.right() - 2, r.bottom() - arm - 1, 3, arm + 2, shadow);
    renderer.fill_rect(r.right() - arm, r.bottom() - 2, arm - 1, 2, gold);
    renderer.fill_rect(r.right() - 2, r.bottom() - arm, 2, arm - 1, gold);
    renderer.fill_rect(r.right() - 2, r.bottom() - 2, 1, 1, glint);
}

/// Draws a sleek interactive pill button with hover/press/active amber states.
void draw_glass_button(IRenderer& renderer,
                       const LayoutRect& r,
                       const std::string& label,
                       bool hovered,
                       bool pressed,
                       bool active,
                       bool enabled = true,
                       FontSize font = FontSize::Px12,
                       ColorRGBA accent = kAmber) {
    if (r.w <= 2 || r.h <= 2) return;
    ColorRGBA bg = kBtnIdle;
    ColorRGBA border = kGlassBorder;
    ColorRGBA text_col = kTextPrimary;
    if (!enabled) {
        bg = ColorRGBA{14, 19, 24, 150};
        border = ColorRGBA{110, 124, 140, 42};
        text_col = kTextMuted;
    } else if (pressed) {
        bg = kBtnPress;
        border = accent;
        text_col = accent;
    } else if (active) {
        bg = kBtnActive;
        border = accent;
        text_col = accent;
    } else if (hovered) {
        bg = kBtnHover;
        border = with_alpha(accent, 195);
        text_col = ColorRGBA{255, 255, 255, 255};
    }

    renderer.fill_rect(r.x, r.y, r.w, r.h, bg);
    renderer.draw_rect(r.x, r.y, r.w, r.h, border);
    if (enabled && !pressed && r.w > 4) {
        renderer.fill_rect(r.x + 1, r.y + 1, r.w - 2, 1, ColorRGBA{255, 255, 255, hovered ? uint8_t{40} : uint8_t{20}});
    }

    const int32_t max_w = std::max(4, r.w - 6);
    const int32_t tw = std::min(max_w, renderer.get_text_width(label, font));
    const int32_t th = font_cell_height(font);
    const int32_t tx = r.x + (r.w - tw) / 2;
    const int32_t ty = r.y + (r.h - th) / 2 + (pressed ? 1 : 0);
    renderer.draw_text_squeezed(label, tx, ty, text_col, font, max_w);
}

/// Draws a crisp circular team dot (8x8 octagonal circle with rim & specular glint).
void draw_team_dot(IRenderer& renderer, int32_t cx, int32_t cy, uint8_t team, bool dimmed) {
    const size_t t = static_cast<size_t>(team & 3u);
    ColorRGBA rim = dimmed ? ColorRGBA{76, 84, 96, 150} : kTeamAccent[t];
    ColorRGBA core = dimmed ? ColorRGBA{42, 48, 56, 150} : kTeamCore[t];
    renderer.fill_rect(cx - 3, cy - 4, 6, 8, ColorRGBA{4, 7, 10, 220});
    renderer.fill_rect(cx - 4, cy - 3, 8, 6, ColorRGBA{4, 7, 10, 220});
    renderer.fill_rect(cx - 2, cy - 3, 4, 6, rim);
    renderer.fill_rect(cx - 3, cy - 2, 6, 4, rim);
    renderer.fill_rect(cx - 2, cy - 2, 4, 4, core);
    if (!dimmed) {
        const uint8_t glint_a = (t == 3u) ? uint8_t{105} : uint8_t{165};
        renderer.fill_rect(cx - 1, cy - 2, (t == 3u) ? 1 : 2, 1, ColorRGBA{255, 255, 255, glint_a});
    }
}

/// Draws a crisp geometric class/entity emblem inside the 38x38 selection badge.
void draw_class_emblem(IRenderer& renderer, const LayoutRect& box, int kind, uint8_t team) {
    // kind: 0..5 = AntType (Worker, Bomber, Fire, Thief, Combat, Swimmer), 6 = Squad, 7 = Anthill
    const size_t t = static_cast<size_t>(team & 3u);
    const ColorRGBA accent = kTeamAccent[t];
    renderer.fill_rect(box.x, box.y, box.w, box.h, kGlassDeep);
    renderer.draw_rect(box.x, box.y, box.w, box.h, with_alpha(accent, 180));
    renderer.fill_rect(box.x + 1, box.y + 1, 3, box.h - 2, accent);
    renderer.fill_rect(box.x + 4, box.y + 1, box.w - 5, 1, ColorRGBA{255, 255, 255, 26});

    const int32_t cx = box.x + 2 + (box.w - 2) / 2;
    const int32_t cy = box.y + box.h / 2;

    switch (kind) {
        case 0: {  // Worker: golden harvest crate emblem
            renderer.fill_rect(cx - 7, cy - 5, 14, 10, ColorRGBA{226, 178, 72, 235});
            renderer.draw_rect(cx - 7, cy - 5, 14, 10, ColorRGBA{255, 226, 142, 255});
            renderer.fill_rect(cx - 4, cy - 8, 8, 3, ColorRGBA{242, 204, 108, 255});
            renderer.fill_rect(cx - 2, cy - 2, 4, 4, ColorRGBA{90, 56, 20, 220});
            break;
        }
        case 1: {  // Bomber: dark bomb orb + glowing amber fuse spark
            renderer.fill_rect(cx - 6, cy - 4, 12, 10, ColorRGBA{40, 44, 54, 255});
            renderer.fill_rect(cx - 4, cy - 6, 8, 14, ColorRGBA{40, 44, 54, 255});
            renderer.draw_rect(cx - 5, cy - 5, 10, 12, ColorRGBA{176, 186, 204, 160});
            renderer.fill_rect(cx - 3, cy - 3, 3, 3, ColorRGBA{214, 72, 152, 220});
            renderer.fill_rect(cx + 2, cy - 9, 4, 3, ColorRGBA{248, 210, 88, 255});
            renderer.fill_rect(cx + 4, cy - 11, 3, 3, ColorRGBA{255, 118, 48, 255});
            break;
        }
        case 2: {  // Fire: layered stylized flame
            renderer.fill_rect(cx - 6, cy - 1, 12, 8, ColorRGBA{236, 86, 36, 255});
            renderer.fill_rect(cx - 4, cy - 6, 8, 12, ColorRGBA{246, 134, 42, 255});
            renderer.fill_rect(cx - 2, cy - 10, 4, 12, ColorRGBA{255, 208, 74, 255});
            renderer.fill_rect(cx - 1, cy - 3, 3, 6, ColorRGBA{255, 246, 190, 255});
            break;
        }
        case 3: {  // Thief: sleek crimson-gold mask + eye slits
            renderer.fill_rect(cx - 8, cy - 5, 16, 10, ColorRGBA{36, 40, 50, 255});
            renderer.draw_rect(cx - 8, cy - 5, 16, 10, ColorRGBA{226, 178, 74, 220});
            renderer.fill_rect(cx - 5, cy - 2, 4, 3, ColorRGBA{248, 228, 156, 255});
            renderer.fill_rect(cx + 1, cy - 2, 4, 3, ColorRGBA{248, 228, 156, 255});
            renderer.fill_rect(cx - 4, cy + 4, 8, 2, ColorRGBA{216, 72, 78, 230});
            break;
        }
        case 4: {  // Combat: armored shield crest
            renderer.fill_rect(cx - 7, cy - 8, 14, 11, ColorRGBA{174, 186, 204, 245});
            renderer.fill_rect(cx - 5, cy + 3, 10, 4, ColorRGBA{148, 160, 178, 245});
            renderer.fill_rect(cx - 3, cy + 7, 6, 2, ColorRGBA{124, 136, 154, 245});
            renderer.fill_rect(cx - 5, cy - 6, 10, 9, accent);
            renderer.fill_rect(cx - 1, cy - 6, 2, 11, ColorRGBA{248, 214, 112, 255});
            renderer.fill_rect(cx - 5, cy - 2, 10, 2, ColorRGBA{248, 214, 112, 255});
            break;
        }
        case 5: {  // Swimmer: scuba visor + aqua wave
            renderer.fill_rect(cx - 8, cy - 6, 16, 7, ColorRGBA{244, 198, 56, 255});
            renderer.fill_rect(cx - 6, cy - 4, 12, 4, ColorRGBA{74, 196, 232, 255});
            renderer.fill_rect(cx + 7, cy - 10, 2, 9, ColorRGBA{244, 198, 56, 255});
            renderer.fill_rect(cx - 8, cy + 4, 16, 3, ColorRGBA{58, 168, 226, 230});
            renderer.fill_rect(cx - 5, cy + 7, 10, 2, ColorRGBA{128, 216, 248, 220});
            break;
        }
        case 6: {  // Squad: triple-unit chevron formation
            draw_team_dot(renderer, cx, cy - 5, team, false);
            draw_team_dot(renderer, cx - 6, cy + 4, team, false);
            draw_team_dot(renderer, cx + 6, cy + 4, team, false);
            break;
        }
        default: {  // Anthill: sculpted earthen mound + golden egg
            renderer.fill_rect(cx - 9, cy + 2, 18, 6, ColorRGBA{142, 102, 62, 255});
            renderer.fill_rect(cx - 7, cy - 2, 14, 5, ColorRGBA{168, 122, 74, 255});
            renderer.fill_rect(cx - 4, cy - 5, 8, 4, ColorRGBA{186, 138, 86, 255});
            renderer.fill_rect(cx - 2, cy - 3, 4, 3, ColorRGBA{28, 20, 14, 240});
            renderer.fill_rect(cx - 3, cy - 9, 6, 5, ColorRGBA{246, 214, 118, 255});
            renderer.fill_rect(cx - 2, cy - 10, 4, 2, ColorRGBA{255, 242, 186, 255});
            break;
        }
    }
}

const char* ant_type_title(sim::AntType type) noexcept {
    switch (type) {
        case sim::AntType::Worker:  return "Worker Ant";
        case sim::AntType::Bomber:  return "Bomber Ant";
        case sim::AntType::Fire:    return "Fire Ant";
        case sim::AntType::Thief:   return "Thief Ant";
        case sim::AntType::Combat:  return "Combat Ant";
        case sim::AntType::Swimmer: return "Swimmer Ant";
    }
    return "Ant";
}

const char* ant_state_subtitle(const sim::AntSnapshot& ant) noexcept {
    if (ant.is_holding) return "Carrying Food";
    switch (ant.state) {
        case sim::UnitState::Walking:           return "Moving";
        case sim::UnitState::Attacking:         return "Fighting";
        case sim::UnitState::HarvestingFood:    return "Gathering";
        case sim::UnitState::PlantingBomb:      return "Planting Bomb";
        case sim::UnitState::DefusingBomb:      return "Defusing Bomb";
        case sim::UnitState::PlacingFire:       return "Igniting Fire";
        case sim::UnitState::ExtinguishingFire: return "Extinguishing";
        case sim::UnitState::Infiltrating:      return "Raiding Hill";
        case sim::UnitState::Swimming:          return "Swimming";
        case sim::UnitState::DivingInWater:     return "Diving";
        case sim::UnitState::ExitingWater:      return "Surfacing";
        case sim::UnitState::BuildingBridge:    return "Building Bridge";
        case sim::UnitState::DemolishingBridge: return "Demolishing Bridge";
        case sim::UnitState::Stunned:           return "Stunned";
        case sim::UnitState::Flinch:            return "Under Attack";
        case sim::UnitState::Knockback:         return "Knocked Back";
        case sim::UnitState::Burn:              return "Burning";
        case sim::UnitState::Drowning:          return "Drowning";
        case sim::UnitState::EnteringBase:      return "Entering Hill";
        case sim::UnitState::PoweringUp:        return "Powering Up";
        case sim::UnitState::CantGo:            return "Path Blocked";
        case sim::UnitState::Dead:              return "Fallen";
        case sim::UnitState::Idle:
        case sim::UnitState::GuardIdle:         return "Ready";
    }
    return "Ready";
}

int32_t max_hp_for_ant(const sim::AntSnapshot& ant) noexcept {
    if (ant.max_hp > 0) return static_cast<int32_t>(ant.max_hp);
    return ant.type == sim::AntType::Combat ? 150 : 100;
}

}  // namespace

void render_quick_help_card(IRenderer& renderer, bool return_hovered, bool return_pressed) {
    const LayoutRect card{12, 12, 626, 464};
    draw_glass_panel(renderer, card, ColorRGBA{12, 17, 23, 240}, with_alpha(kAmber, 165));
    draw_corner_brackets(renderer, card, 12, with_alpha(kAmber, 220),
                         ColorRGBA{255, 240, 184, 240}, ColorRGBA{4, 7, 10, 180});

    renderer.draw_text("ANTS! QUICK HELP", card.x + 22, card.y + 18, kAmber, FontSize::Px20);
    renderer.draw_text("Press F1, Esc, or Enter to close", card.right() - 210, card.y + 24, kTextMuted, FontSize::Px12);
    renderer.fill_rect(card.x + 20, card.y + 46, card.w - 40, 1, kDivider);

    struct HelpRow {
        const char* key;
        const char* desc;
    };
    constexpr std::array<HelpRow, 9> kControls = {{
        {"Left Click / Drag",  "Select an ant, anthill, or box-select a squad"},
        {"Right Click",        "Move, gather food, attack enemy, or use special ability"},
        {"Mouse Wheel / Pinch","Zoom smoothly in or out across the entire battlefield"},
        {"Screen Edges",       "Pan the camera smoothly around the map"},
        {"Enter",              "Open Team chat (or send & close / close empty chat)"},
        {"Shift + Enter",      "Open or send All chat to every colony"},
        {"Esc / Gear Icon",    "Deselect units, close chat, or open Settings & Help menu"},
        {"Ctrl + A / H / S",   "Select all ants / Home anthill / Stop selected ants"},
        {"Ctrl + N / P / L",   "Cycle ants (Next / Prev) / Toggle health bars"},
    }};

    int32_t y = card.y + 58;
    renderer.draw_text("CONTROLS & SHORTCUTS", card.x + 22, y, kAmber, FontSize::Px12);
    y += 18;
    for (const auto& row : kControls) {
        renderer.draw_text(row.key, card.x + 24, y, kTextPrimary, FontSize::Px12);
        renderer.draw_text(row.desc, card.x + 178, y, kTextSecondary, FontSize::Px12);
        y += 18;
    }

    y += 8;
    renderer.fill_rect(card.x + 20, y, card.w - 40, 1, kDivider);
    y += 10;
    renderer.draw_text("COLONY ROLES", card.x + 22, y, kAmber, FontSize::Px12);
    y += 18;
    constexpr std::array<HelpRow, 6> kRoles = {{
        {"Worker",  "Harvests food & returns it to your anthill for score and eggs"},
        {"Bomber",  "Plants hidden team bombs and defuses enemy bombs"},
        {"Fire Ant","Ignites firewalls to block paths and extinguishes flames"},
        {"Thief",   "Infiltrates enemy anthills to steal stored food"},
        {"Combat",  "Heavy armored fighter with extra health and melee power"},
        {"Swimmer", "Crosses water, builds wooden bridges, and demolishes enemy bridges"},
    }};
    for (const auto& r : kRoles) {
        renderer.draw_text(r.key, card.x + 24, y, kEmeraldSheen, FontSize::Px12);
        renderer.draw_text(r.desc, card.x + 104, y, kTextSecondary, FontSize::Px12);
        y += 17;
    }

    // Aligned with HUD::quick_help_return_ hit rect (529, 437, 98, 26) in 640x480 window coordinates.
    const LayoutRect ret_btn{529, 437, 98, 26};
    draw_glass_button(renderer, ret_btn, "Return", return_hovered, return_pressed, false,
                      true, FontSize::Px14, kAmber);
}

void Hud3D::render(IRenderer& renderer,
                   const sim::WorldState& world,
                   const RenderParams& params,
                   const std::function<void(const LayoutRect&)>& draw_radar_fn) {
    size_t chat_count = 0u;
    uint32_t newest_chat_ms = 0u;
    if (params.chat_items != nullptr && !params.chat_items->empty()) {
        chat_count = params.chat_items->size();
        for (const ChatItem& item : *params.chat_items) {
            if (item.posted_ms > newest_chat_ms) newest_chat_ms = item.posted_ms;
        }
    }
    sync_chat_activity(params.now_ms, chat_count, newest_chat_ms, !params.chat_input.empty());

    const bool animating_in = entrance_progress_ < 0.999f;
    const float off = animating_in ? (1.0f - std::clamp(entrance_progress_, 0.0f, 1.0f)) : 0.0f;
    const int32_t hud_alpha = animating_in
        ? std::clamp(static_cast<int32_t>(std::lround(255.0f * std::clamp(entrance_progress_, 0.0f, 1.0f))), 0, 255)
        : 255;
    if (animating_in) {
        renderer.set_alpha_scale(hud_alpha);
    }

    // 1. Unified Top-Right League-of-Legends-Style Compact Widget (4 Team Scores | Timer | Procedural Gear Button)
    {
        if (animating_in) renderer.set_origin(0, -static_cast<int32_t>(std::lround(24.0f * off)));
        const LayoutRect& tb = layout_.top_bar;
        draw_glass_panel(renderer, tb, ColorRGBA{12, 17, 22, 214}, ColorRGBA{160, 178, 198, 72});

        for (uint8_t t = 0; t < 4; ++t) {
            const LayoutRect& pr = layout_.team_pills[t];
            const bool exists = ((params.roster_mask >> t) & 1u) != 0;
            const bool dropped = ((world.dropped_mask >> t) & 1u) != 0;
            const bool active_team = exists && !dropped;
            const bool is_local = (t == params.local_team);
            const bool is_ally = (!is_local && local_ally_ < 4 && local_ally_ == t && active_team);

            if (is_local) {
                const ColorRGBA ta = kTeamAccent[t];
                renderer.fill_rect(pr.x, pr.y, pr.w, pr.h, ColorRGBA{ta.r, ta.g, ta.b, 38});
                renderer.draw_rect(pr.x, pr.y, pr.w, pr.h, with_alpha(kAmber, 215));
                renderer.fill_rect(pr.x + 1, pr.y + 1, pr.w - 2, 1, ta);
            } else if (is_ally) {
                renderer.fill_rect(pr.x, pr.y, pr.w, pr.h, ColorRGBA{24, 52, 42, 160});
                renderer.draw_rect(pr.x, pr.y, pr.w, pr.h, kAllyBadgeBorder);
            } else {
                renderer.fill_rect(pr.x, pr.y, pr.w, pr.h,
                                   ColorRGBA{9, 13, 18, active_team ? uint8_t{152} : uint8_t{92}});
                renderer.draw_rect(pr.x, pr.y, pr.w, pr.h,
                                   ColorRGBA{140, 158, 178, active_team ? uint8_t{40} : uint8_t{20}});
            }

            draw_team_dot(renderer, pr.x + 7, pr.y + pr.h / 2, t, !active_team);

            const int32_t score = (t < world.player_scores.size()) ? std::clamp(world.player_scores[t], 0, 999999) : 0;
            const std::string score_str = active_team ? std::to_string(score) : "-";
            const int32_t right_limit = pr.right() - 3;
            const int32_t avail_w = std::max(10, right_limit - (pr.x + 13));
            const int32_t sw = std::min(avail_w, renderer.get_text_width(score_str, FontSize::Px12));
            const int32_t sy = pr.y + (pr.h - font_cell_height(FontSize::Px12)) / 2;
            const ColorRGBA scol = is_local ? ColorRGBA{255, 255, 255, 255}
                                            : (active_team ? kTextPrimary : kTextMuted);
            renderer.draw_text_squeezed(score_str, right_limit - sw, sy, scol, FontSize::Px12, avail_w);
        }

        const int32_t div1_x = layout_.team_pills[3].right() + 4;
        renderer.fill_rect(div1_x, tb.y + 5, 1, tb.h - 10, kDivider);

        const uint32_t total_sec = world.match_time_remaining_ms / 1000u;
        char timer_buf[16];
        std::snprintf(timer_buf, sizeof(timer_buf), "%u:%02u", total_sec / 60u, total_sec % 60u);
        const LayoutRect& tr = layout_.timer_rect;
        const int32_t tw = std::min(tr.w, renderer.get_text_width(timer_buf, FontSize::Px12));
        const int32_t ty = tr.y + (tr.h - font_cell_height(FontSize::Px12)) / 2;
        renderer.draw_text_squeezed(timer_buf, tr.x + (tr.w - tw) / 2, ty, kTextPrimary, FontSize::Px12, tr.w);

        const int32_t div2_x = tr.right() + 4;
        renderer.fill_rect(div2_x, tb.y + 5, 1, tb.h - 10, kDivider);

        draw_gear_button(renderer, layout_.btn_options,
                         hovered_ == Control::Options, pressed_ == Control::Options, params.menu_latched);
    }

    // 2. Bottom-Left Auto-Hiding Translucent Chat Feed + Toggleable LoL-Style Input Bar
    if (chat_visible_) {
        if (animating_in) renderer.set_origin(0, static_cast<int32_t>(std::lround(32.0f * off)));
        if (chat_panel_active()) {
            const float eff_alpha = chat_input_open_ ? 1.0f : chat_alpha_;
            const int32_t chat_scale = std::clamp(
                static_cast<int32_t>(std::lround(static_cast<float>(hud_alpha) * eff_alpha)), 0, 255);
            const bool fade_chat = (chat_scale != hud_alpha);
            if (fade_chat) renderer.set_alpha_scale(chat_scale);

            const bool active_chat = chat_input_open_ || chat_hovered_ || !params.chat_input.empty();
            const uint8_t panel_alpha = active_chat ? uint8_t{208} : uint8_t{168};
            draw_glass_panel(renderer, layout_.chat_panel, ColorRGBA{14, 19, 24, panel_alpha});

            const LayoutRect& feed = layout_.chat_feed;
            if (params.chat_items != nullptr && !params.chat_items->empty()) {
                struct RenderedLine {
                    std::string text;
                    ColorRGBA color;
                };
                const int32_t line_h = font_cell_height(FontSize::Px12) + 1;
                const size_t max_lines = static_cast<size_t>(std::max(1, feed.h / line_h));
                std::vector<RenderedLine> lines;
                const size_t n = params.chat_items->size();
                const size_t start = (n > 8) ? (n - 8) : 0;
                for (size_t idx = start; idx < n; ++idx) {
                    const ChatItem& item = (*params.chat_items)[idx];
                    const uint32_t age_ms = (params.now_ms >= item.posted_ms) ? (params.now_ms - item.posted_ms) : 0u;
                    uint8_t fade = 255;
                    if (!active_chat) {
                        if (age_ms > 20000u) fade = 148;
                        else if (age_ms > 10000u) fade = static_cast<uint8_t>(255u - ((age_ms - 10000u) * 107u) / 10000u);
                    }
                    ColorRGBA hdr_col = kAmber;
                    if (item.color <= 3) {
                        const uint8_t team_idx = static_cast<uint8_t>(3u - (item.color & 3u));
                        hdr_col = kTeamAccent[team_idx];
                    } else if (item.color == 4) {
                        hdr_col = kAmber;
                    }
                    const std::string combined = item.header.empty() ? item.body : (item.header + " " + item.body);
                    const auto wrapped = wrap_label_text(renderer, combined, std::max(40, feed.w - 4), FontSize::Px12);
                    for (size_t li = 0; li < wrapped.size(); ++li) {
                        const ColorRGBA col = (li == 0 && item.color == 4)
                            ? with_alpha(kAmber, fade)
                            : (li == 0 && item.color <= 3 ? with_alpha(hdr_col, fade) : with_alpha(kTextPrimary, fade));
                        lines.push_back(RenderedLine{wrapped[li], col});
                    }
                }
                if (lines.size() > max_lines) {
                    lines.erase(lines.begin(), lines.begin() + static_cast<std::ptrdiff_t>(lines.size() - max_lines));
                }
                renderer.set_clip_rect(feed.x, feed.y, feed.w, feed.h);
                int32_t y = feed.bottom() - static_cast<int32_t>(lines.size()) * line_h;
                for (const auto& rl : lines) {
                    renderer.draw_text(rl.text, feed.x + 2, y, rl.color, FontSize::Px12);
                    y += line_h;
                }
                renderer.clear_clip_rect();
            } else {
                renderer.draw_text("Battlefield comms ready.", feed.x + 4, feed.bottom() - 16, kTextMuted, FontSize::Px12);
            }

            if (params.chat_writable && chat_input_open_) {
                const bool to_team = chat_target_team(params.is_on_team);
                const ColorRGBA channel_accent = to_team ? kAllyBadgeText : kAmber;
                draw_glass_button(renderer, layout_.btn_chat_all, "All",
                                  hovered_ == Control::ChatAll, pressed_ == Control::ChatAll, !to_team,
                                  true, FontSize::Px10, kAmber);
                draw_glass_button(renderer, layout_.btn_chat_team, "Team",
                                  hovered_ == Control::ChatTeam, pressed_ == Control::ChatTeam, to_team,
                                  params.is_on_team, FontSize::Px10, kAllyBadgeText);

                const LayoutRect& inp = layout_.chat_input;
                renderer.fill_rect(inp.x, inp.y, inp.w, inp.h, kGlassDeep);
                renderer.draw_rect(inp.x, inp.y, inp.w, inp.h, with_alpha(channel_accent, 195));
                const int32_t iy = inp.y + (inp.h - font_cell_height(FontSize::Px12)) / 2;
                if (params.chat_input.empty()) {
                    const std::string prompt = to_team ? "Team: Type message..." : "All: Type message...";
                    renderer.draw_text_squeezed(prompt, inp.x + 5, iy, kTextMuted, FontSize::Px12,
                                                std::max(10, inp.w - 10));
                    if (params.chat_caret_visible) {
                        renderer.fill_rect(inp.x + 4, inp.y + 4, 1, inp.h - 8, with_alpha(channel_accent, 215));
                    }
                } else {
                    draw_edit_line(renderer, params.chat_input, inp.x + 5, iy, std::max(10, inp.w - 10),
                                   true, params.chat_caret_visible, kTextPrimary, FontSize::Px12, layout_.canvas.w);
                }
            }
            if (fade_chat) renderer.set_alpha_scale(hud_alpha);
        } else {
            draw_chat_chip(renderer, layout_.chat_chip, params.chat_writable, chip_hovered_);
        }
    }

    // 3. Optional non-interactive status toast (centered cleanly above bottom-center card)
    if (params.status_visible && !params.status_text.empty()) {
        if (animating_in) renderer.set_origin(0, static_cast<int32_t>(std::lround(24.0f * off)));
        const int32_t tw = std::min(300, renderer.get_text_width(params.status_text, FontSize::Px12));
        const int32_t toast_w = tw + 20;
        const int32_t toast_h = 20;
        const int32_t base_y = selection_visible_ ? layout_.selection_card.y : (layout_.canvas.h - 16);
        const LayoutRect toast{(layout_.canvas.w - toast_w) / 2, base_y - toast_h - 6, toast_w, toast_h};
        draw_glass_panel(renderer, toast, ColorRGBA{14, 19, 24, 188}, with_alpha(kAmber, 130));
        renderer.draw_text_squeezed(params.status_text, toast.x + 10,
                                    toast.y + (toast.h - font_cell_height(FontSize::Px12)) / 2,
                                    kAmber, FontSize::Px12, toast_w - 20);
    }

    // 4. Bottom-Center Minimal Selection Card (ONLY visible when 1+ ants or own anthill selected)
    if (selection_visible_) {
        if (animating_in) renderer.set_origin(0, static_cast<int32_t>(std::lround(28.0f * off)));
        const LayoutRect& card = layout_.selection_card;
        draw_glass_panel(renderer, card);

        const LayoutRect badge{card.x + 8, card.y + 8, 38, 38};
        const int32_t info_x = badge.right() + 9;
        const int32_t info_w = std::max(40, card.right() - 10 - info_x);

        if (hatch_visible_) {
            const uint32_t eggs = (params.local_team < world.player_eggs.size())
                ? world.player_eggs[params.local_team] : 0u;
            draw_class_emblem(renderer, badge, 7, params.local_team);

            const std::string title = std::string(kTeamColorNames[params.local_team & 3u]) + " Anthill";
            const std::string sub = (eggs > 0) ? ("Eggs Ready: " + std::to_string(eggs)) : "No Eggs Available";
            renderer.draw_text_squeezed(title, info_x, card.y + 7, kTextPrimary, FontSize::Px14, info_w);
            renderer.draw_text_squeezed(sub, info_x, card.y + 23, eggs > 0 ? kAmber : kTextMuted, FontSize::Px10, info_w);

            const LayoutRect bar{info_x, card.y + 37, info_w, 9};
            renderer.fill_rect(bar.x, bar.y, bar.w, bar.h, kGlassDeep);
            renderer.draw_rect(bar.x, bar.y, bar.w, bar.h, kGlassBorder);
            const uint32_t shown_eggs = std::min<uint32_t>(eggs, 9u);
            const int32_t inner_w = bar.w - 4;
            const int32_t pip_gap = 2;
            const int32_t pip_w = std::max(3, (inner_w - pip_gap * 8) / 9);
            for (uint32_t i = 0; i < 9u; ++i) {
                const int32_t ex = bar.x + 2 + static_cast<int32_t>(i) * (pip_w + pip_gap);
                const ColorRGBA col = (i < shown_eggs) ? kEmeraldFill : ColorRGBA{34, 44, 54, 150};
                renderer.fill_rect(ex, bar.y + 2, pip_w, bar.h - 4, col);
            }

            const bool can_hatch = (eggs > 0);
            const bool hatch_pressed = (pressed_ == Control::Hatch) || (params.now_ms < hatch_flash_until_ms_);
            const LayoutRect& hb = layout_.btn_hatch;
            draw_glass_panel(renderer, hb,
                             !can_hatch ? ColorRGBA{14, 19, 24, 165}
                                        : (hatch_pressed ? kBtnPress : (hovered_ == Control::Hatch ? kBtnHover : kGlassFill)),
                             can_hatch ? (hovered_ == Control::Hatch || hatch_pressed ? kAmber : kEmeraldFill)
                                       : kGlassBorder);
            const int32_t ex = hb.x + hb.w / 2;
            const int32_t ey = hb.y + 17;
            const ColorRGBA egg_col = can_hatch ? kAmber : kTextMuted;
            renderer.fill_rect(ex - 4, ey - 5, 8, 10, egg_col);
            renderer.fill_rect(ex - 5, ey - 2, 10, 6, egg_col);
            renderer.fill_rect(ex - 2, ey - 7, 4, 2, egg_col);
            if (can_hatch) {
                renderer.fill_rect(ex - 2, ey - 4, 2, 3, ColorRGBA{255, 246, 206, 230});
            }
            const int32_t hw = renderer.get_text_width("Hatch", FontSize::Px12);
            renderer.draw_text("Hatch", hb.x + (hb.w - hw) / 2, hb.y + 33 + (hatch_pressed ? 1 : 0),
                               can_hatch ? kTextPrimary : kTextMuted, FontSize::Px12);
        } else {
            std::vector<const sim::AntSnapshot*> sel;
            if (params.selected_ant_ids != nullptr && !params.selected_ant_ids->empty()) {
                for (uint32_t id : *params.selected_ant_ids) {
                    for (const auto& a : world.ants) {
                        if (a.id == id) {
                            sel.push_back(&a);
                            break;
                        }
                    }
                }
            } else if (params.selected_ant_id != 0) {
                for (const auto& a : world.ants) {
                    if (a.id == params.selected_ant_id) {
                        sel.push_back(&a);
                        break;
                    }
                }
            }

            if (!sel.empty()) {
                const bool multi = (sel.size() > 1);
                const sim::AntSnapshot* lead = sel.front();
                const uint8_t unit_team = lead->player_id;
                draw_class_emblem(renderer, badge, multi ? 6 : static_cast<int>(lead->type), unit_team);

                std::string title;
                std::string subtitle;
                int32_t cur_hp = 0;
                int32_t max_hp = 0;
                bool carrying_highlight = false;

                if (!multi) {
                    title = ant_type_title(lead->type);
                    if (unit_team != params.local_team) {
                        title = std::string(kTeamColorNames[unit_team & 3u]) + " " + title;
                    }
                    subtitle = ant_state_subtitle(*lead);
                    carrying_highlight = lead->is_holding;
                    cur_hp = std::max<int32_t>(0, static_cast<int32_t>(lead->hp));
                    max_hp = std::max<int32_t>(1, max_hp_for_ant(*lead));
                } else {
                    title = "Squad (" + std::to_string(sel.size()) + ")";
                    size_t carrying = 0;
                    bool same_type = true;
                    for (const sim::AntSnapshot* a : sel) {
                        if (a->is_holding) ++carrying;
                        if (a->type != lead->type) same_type = false;
                        cur_hp += std::max<int32_t>(0, static_cast<int32_t>(a->hp));
                        max_hp += std::max<int32_t>(1, max_hp_for_ant(*a));
                    }
                    if (carrying > 0) {
                        subtitle = std::to_string(carrying) + " Carrying Food";
                        carrying_highlight = true;
                    } else if (same_type) {
                        subtitle = std::string(ant_type_title(lead->type)) + "s";
                    } else {
                        subtitle = "Mixed Colony Squad";
                    }
                }

                renderer.draw_text_squeezed(title, info_x, card.y + 6, kTextPrimary, FontSize::Px14, info_w);
                renderer.draw_text_squeezed(subtitle, info_x, card.y + 22,
                                            carrying_highlight ? kAmber : kTextSecondary, FontSize::Px10, info_w);

                const LayoutRect bar{info_x, card.y + 36, info_w, 11};
                renderer.fill_rect(bar.x, bar.y, bar.w, bar.h, kGlassDeep);
                const float frac = std::clamp(static_cast<float>(cur_hp) / static_cast<float>(std::max(1, max_hp)), 0.0f, 1.0f);
                const int32_t fill_w = static_cast<int32_t>(static_cast<float>(bar.w - 2) * frac + 0.5f);
                const ColorRGBA hp_col = (frac > 0.50f) ? kEmeraldFill : ((frac > 0.25f) ? kHpMidFill : kHpLowFill);
                if (fill_w > 0) {
                    renderer.fill_rect(bar.x + 1, bar.y + 1, fill_w, bar.h - 2, hp_col);
                    renderer.fill_rect(bar.x + 1, bar.y + 1, fill_w, 2,
                                       (frac > 0.50f) ? kEmeraldSheen : ColorRGBA{255, 255, 255, 70});
                }
                renderer.draw_rect(bar.x, bar.y, bar.w, bar.h, ColorRGBA{168, 192, 184, 96});

                const std::string hp_txt = std::to_string(cur_hp) + " / " + std::to_string(max_hp);
                const int32_t hpw = renderer.get_text_width(hp_txt, FontSize::Px10);
                const int32_t hpx = bar.x + std::max(2, (bar.w - hpw) / 2);
                const int32_t hpy = bar.y + (bar.h - font_cell_height(FontSize::Px10)) / 2;
                renderer.draw_text_squeezed(hp_txt, hpx + 1, hpy + 1, ColorRGBA{4, 10, 8, 225}, FontSize::Px10, bar.w - 4);
                renderer.draw_text_squeezed(hp_txt, hpx, hpy, ColorRGBA{255, 255, 255, 255}, FontSize::Px10, bar.w - 4);
            }
        }
    }

    // 5. Bottom-Right Framed Modern Tactical Minimap (chamfered gold bezel; NO +/- zoom buttons!)
    {
        if (animating_in) {
            const int32_t d = static_cast<int32_t>(std::lround(24.0f * off));
            renderer.set_origin(d, d);
        }
        const LayoutRect& frame = layout_.minimap_frame;
        draw_glass_panel(renderer, frame, ColorRGBA{12, 17, 22, 208}, ColorRGBA{154, 174, 196, 72});

        const LayoutRect& hdr = layout_.minimap_header;
        if (hdr.w > 16 && hdr.h >= 10) {
            renderer.fill_rect(hdr.x, hdr.y, hdr.w, hdr.h, ColorRGBA{8, 12, 17, 205});
            const int32_t pip_y = hdr.y + (hdr.h - 3) / 2;
            renderer.fill_rect(hdr.x + 5, pip_y - 1, 5, 5, ColorRGBA{46, 210, 122, 60});
            renderer.fill_rect(hdr.x + 6, pip_y, 3, 3, kEmeraldFill);
            const int32_t label_x = hdr.x + 13;
            const int32_t label_y = hdr.y + (hdr.h - font_cell_height(FontSize::Px10)) / 2;
            renderer.draw_text_squeezed("TACTICAL MAP", label_x, label_y,
                                        ColorRGBA{204, 214, 226, 215}, FontSize::Px10,
                                        std::max(20, hdr.right() - 6 - label_x));
            renderer.fill_rect(hdr.x + 3, hdr.bottom() - 1, hdr.w - 6, 1, with_alpha(kAmber, 58));
        }

        const LayoutRect& well = layout_.minimap_well;
        renderer.fill_rect(well.x - 2, well.y - 2, well.w + 4, well.h + 4, ColorRGBA{3, 5, 9, 228});
        renderer.fill_rect(well.x, well.y, well.w, well.h, ColorRGBA{7, 11, 16, 255});
        if (draw_radar_fn) {
            draw_radar_fn(layout_.minimap_radar);
        }
        renderer.draw_rect(well.x - 1, well.y - 1, well.w + 2, well.h + 2, ColorRGBA{148, 168, 190, 74});
        if (layout_.minimap_radar.w > 2 && layout_.minimap_radar.h > 2) {
            renderer.draw_rect(layout_.minimap_radar.x, layout_.minimap_radar.y,
                               layout_.minimap_radar.w, layout_.minimap_radar.h,
                               ColorRGBA{196, 212, 228, 56});
        }

        draw_corner_brackets(renderer, frame, 9,
                             with_alpha(kAmber, 218),
                             ColorRGBA{255, 236, 174, 240},
                             ColorRGBA{4, 7, 11, 185});
    }

    if (animating_in) {
        renderer.set_origin(0, 0);
        renderer.set_alpha_scale(255);
    }
}

}  // namespace ants::app::hud_3d
