// The settings menu that Esc, Ctrl+O and the Options button open (src/ants_app/game_menu.cpp, application_game_menu.cpp; docs/GAME_MENU.md; the page's side is tests/scripts/test_web_game_menu.py, the
// desktop's drawn panel is test_game_menu_panel.cpp):
//   * the one table of rows: ids and names are unique, every text is plain (no markup), the JSON that the page gets is valid for a match and for a recording, in the browser and in the desktop build,
//     and recordings omit chat settings; the Controls list and the Quick Chat texts are in it;
//   * Leave game: what it does in every state (a forfeit with one opponent left, a drop out with more, the match held, a recording) and the words that ask;
//   * the new settings (Master volume, Mute, the ant health marks, Show FPS, Show ping): read with the original's reader, written under their own names, the old hit point numbers read once as Off, and the gain they make;
//   * Esc: it cancels what is open or selected first, and asks for the menu only when there was nothing, only on a first press, never over a dialog that needs its answer;
//   * what the panel changes is the original's options (the same state, stored under the original's names: the four quick chat texts too), and a change of Ctrl+L is remembered;
//   * while the panel is up the game takes no key, text or click, does not scroll at the edges and sees no finger; closing gives the input back after the events that were queued;
//   * Leave game goes through the quit dialog's Yes.
// Usage: test_game_menu. Exit code 0 when every check passes.
#include <SDL3/SDL.h>

#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>

#include "zoom_scene.hpp"

#include "ants_app/application.hpp"
#include "ants_app/config_store.hpp"
#include "ants_app/game_menu.hpp"
#include "ants_app/hud.hpp"
#include "ants_app/screenshot.hpp"
#include "ants_app/render3d/renderer_3d.hpp"
#include "ants_app/screen_controls.hpp"
#include "ants_test_paths.hpp"

using namespace ants;
using namespace ants::app;
using namespace zoomtest;
namespace gm = ants::app::game_menu;

/// The desktop's drawn panel (test_game_menu_panel.cpp): adds its checks to the count and returns the number that failed
int test_menu_panel(int& checks);

namespace {

int g_checks = 0;
int g_failures = 0;

void check(bool ok, const std::string& what) {
    ++g_checks;
    if (!ok) {
        ++g_failures;
        std::fprintf(stderr, "  FAIL: %s\n", what.c_str());
    }
}

// ---- a small strict JSON reader: the page parses what the game says, so the test does too ---------------------------------------------------------------------------------
struct Json {
    const std::string& text;
    size_t at{0};
    explicit Json(const std::string& t) : text(t) {}
    void space() { while (at < text.size() && (text[at] == ' ' || text[at] == '\n')) ++at; }
    bool string_value(std::string* out = nullptr) {
        if (at >= text.size() || text[at] != '"') return false;
        ++at;
        while (at < text.size() && text[at] != '"') {
            if (static_cast<unsigned char>(text[at]) < 0x20) return false;
            if (text[at] == '\\') {
                ++at;
                if (at >= text.size() || (text[at] != '"' && text[at] != '\\' && text[at] != 'n' && text[at] != 'u' && text[at] != '/')) return false;
            }
            if (out != nullptr) out->push_back(text[at]);
            ++at;
        }
        if (at >= text.size()) return false;
        ++at;
        return true;
    }
    bool value() {
        space();
        if (at >= text.size()) return false;
        const char c = text[at];
        if (c == '"') return string_value();
        if (c == '{') {
            ++at;
            space();
            if (at < text.size() && text[at] == '}') { ++at; return true; }
            for (;;) {
                space();
                if (!string_value()) return false;
                space();
                if (at >= text.size() || text[at++] != ':') return false;
                if (!value()) return false;
                space();
                if (at < text.size() && text[at] == ',') { ++at; continue; }
                if (at < text.size() && text[at] == '}') { ++at; return true; }
                return false;
            }
        }
        if (c == '[') {
            ++at;
            space();
            if (at < text.size() && text[at] == ']') { ++at; return true; }
            for (;;) {
                if (!value()) return false;
                space();
                if (at < text.size() && text[at] == ',') { ++at; continue; }
                if (at < text.size() && text[at] == ']') { ++at; return true; }
                return false;
            }
        }
        const size_t start = at;
        while (at < text.size() && (text[at] == '-' || (text[at] >= '0' && text[at] <= '9'))) ++at;
        return at > start;
    }
    bool valid() { const bool ok = value(); space(); return ok && at == text.size(); }
};

std::string read_file(const std::filesystem::path& path) {
    std::ifstream in(path);
    std::stringstream out;
    out << in.rdbuf();
    return out.str();
}

bool has(const std::string& text, const std::string& part) { return text.find(part) != std::string::npos; }

void test_table() {
    std::printf("[table] the one list of rows\n");
    size_t count = 0;
    const gm::Row* rows = gm::rows(count);
    check(count == 43, "forty-three rows");
    const auto* folder = gm::find_row(gm::kScreenshotFolder);
    check(folder && folder->section == gm::Section::Game && folder->kind == gm::Kind::Choice &&
          (folder->show & gm::kShowDesktop) && !(folder->show & gm::kShowWeb) &&
          std::string(folder->words) == "Default|Choose...", "desktop screenshot folder actions");
    const auto* cursor = gm::find_row(gm::kScreenshotCursor);
    check(cursor && cursor->section == gm::Section::Game && cursor->kind == gm::Kind::Switch &&
          cursor->def == 0 && (cursor->show & gm::kShowDesktop) && !(cursor->show & gm::kShowWeb) &&
          std::string(cursor->label) == "Include cursor in screenshots", "desktop-only cursor opt-in");
    for (size_t i = 0; i < count; ++i) {
        const gm::Row& row = rows[i];
        check((row.show & gm::kShowNew) == 0, std::string(row.key) + " has no stale NEW badge");
        check(gm::find_row(row.id) == &row, std::string("row ") + row.key + " is found by its id");
        for (size_t j = i + 1; j < count; ++j) check(row.id != rows[j].id && std::string(row.key) != rows[j].key, std::string("the row ") + row.key + " has an id and a name of its own");
        for (const char* p = row.key; *p != '\0'; ++p) check((*p >= 'a' && *p <= 'z') || *p == '_', std::string("the name ") + row.key + " is lower case letters and _");
        const std::string text = std::string(row.label) + row.hint + row.words;
        bool entity = false;                                   // (every skin puts the words in as text, so a lone "&" is only a word: what begins an entity is markup)
        for (size_t at = text.find('&'); at != std::string::npos; at = text.find('&', at + 1)) entity = entity || (at + 1 < text.size() && text[at + 1] != ' ');
        check(text.find('<') == std::string::npos && text.find('>') == std::string::npos && !entity, std::string("the words of ") + row.key + " carry no markup");
        for (const char c : text) check(static_cast<unsigned char>(c) >= 0x20 && static_cast<unsigned char>(c) < 0x7f, std::string("the words of ") + row.key + " are plain ASCII");
        if (row.kind == gm::Kind::Slider) {
            const int want_min = row.id == gm::kGamepadDeadzone ? GamepadSettings::kMinDeadzone
                               : row.id == gm::kGamepadSensitivity ? GamepadSettings::kMinSensitivity
                               : 0;
            const int want_max = row.id == gm::kGamepadDeadzone ? GamepadSettings::kMaxDeadzone
                               : row.id == gm::kGamepadSensitivity ? GamepadSettings::kMaxSensitivity
                               : (row.section == gm::Section::Sound ? 100 : 99);
            check(row.min == want_min && row.max == want_max && row.def >= row.min && row.def <= row.max,
                  std::string("the slider ") + row.key + " runs " + std::to_string(want_min) + " to " + std::to_string(want_max));
        }
        if (row.kind == gm::Kind::Switch) check(std::string(row.words) == "Off|On", std::string("the switch ") + row.key + " says Off and On");
    }
    {   // the picture row is made from the shape table (canvas_layout.hpp): a choice for each shape, in the table's order, with its words, and the web's default shape
        const gm::Row* picture = gm::find_row(gm::kPicture);
        std::string words;
        for (size_t i = 0; i < kAspectTable.size(); ++i) words += (i > 0 ? "|" : "") + std::string(kAspectTable[i].label);
        check(picture != nullptr && std::string(picture->words) == words && picture->min == 0 && picture->max == static_cast<int>(kAspectTable.size()) - 1 && picture->def == aspect_place(kWebDefaultAspect),
              "the picture row has one word for each row of the shape table, in its order, and the web's default shape as its default");
        check(picture != nullptr && std::string(picture->hint) == "The shape of the picture; the match goes on", "the picture row's hint says what the dropdown does (the page lists the shapes, from its own copy of the table)");
        const gm::Row* wres = gm::find_row(gm::kWebResolution);
        check(wres != nullptr && std::string(wres->key) == "web_resolution" && wres->section == gm::Section::Video && wres->kind == gm::Kind::Choice &&
                  std::string(wres->label) == "Render resolution" &&
                  std::string(wres->hint) == "Sharpness for active shape; Auto uses quality cap" &&
                  (wres->show & gm::kShowWeb) && !(wres->show & gm::kShowDesktop) && (wres->show & gm::kShowWatch) && (wres->show & gm::kShowPage),
              "Render resolution row: web-only page-owned choice in Video");
        size_t pic_at = count, wres_at = count;
        for (size_t i = 0; i < count; ++i) {
            if (rows[i].id == gm::kPicture) pic_at = i;
            if (rows[i].id == gm::kWebResolution) wres_at = i;
        }
        check(pic_at < count && wres_at == pic_at + 1, "Render resolution sits right after Picture shape in Video");
    }
    check(gm::find_row(0) == nullptr && gm::find_row(11) == nullptr && gm::find_row(12) == nullptr && gm::find_row(13) == nullptr && gm::find_row(17) == nullptr && gm::find_row(20) == nullptr && gm::find_row(24) == nullptr && gm::find_row(36) == nullptr && gm::find_row(37) == nullptr && gm::find_row(55) == nullptr && gm::find_row(-1) == nullptr, "no other id is a row (Quick Help, Quick Chat, HUD art, Start tutorial, desktop Aspect ratio, and the original's options window are gone)");
    check(gm::find_row(gm::kMaster)->def == 100 && gm::find_row(gm::kMusic)->def == 65 && gm::find_row(gm::kEffects)->def == 100 && gm::find_row(gm::kWeatherVolume)->def == 50 && gm::find_row(gm::kCantGoVolume)->def == 50 && gm::find_row(gm::kMonitor)->def == 0 && gm::find_row(gm::kScroll)->def == 50, "the defaults are the original's (Master 100, Ambient sound 50, Can't-Go 50, Monitor 0)");
    check(gm::find_row(gm::kScroll)->section == gm::Section::Controls, "Map scroll speed belongs in Controls");
    check(gm::find_row(gm::kAutoPlayPotg)->section == gm::Section::Game &&
              gm::find_row(gm::kTutorialBanner)->section == gm::Section::Game,
          "Highlight playback and the tutorial banner belong in Game");
    {   // Display mode, Monitor & Resolution: desktop-only rows at the top of Video; Frame rate limit in both skins
        const gm::Row* dm = gm::find_row(gm::kDisplayMode);
        check(dm != nullptr && std::string(dm->key) == "display_mode" && dm->section == gm::Section::Video && dm->kind == gm::Kind::Choice &&
                  dm->min == 0 && dm->max == 2 && dm->def == static_cast<int>(gm::DisplayMode::Borderless) && std::string(dm->words) == "Windowed|Borderless|Fullscreen" &&
                  (dm->show & gm::kShowDesktop) && !(dm->show & gm::kShowWeb) && (dm->show & gm::kShowWatch),
              "Display mode row: desktop-only 3-way choice in Video");
        const gm::Row* mon = gm::find_row(gm::kMonitor);
        check(mon != nullptr && std::string(mon->key) == "monitor" && std::string(mon->label) == "Monitor" &&
                  mon->section == gm::Section::Video && mon->kind == gm::Kind::Cycle &&
                  mon->min == 0 && mon->max == 0 && mon->def == 0 &&
                  (mon->show & gm::kShowDesktop) && !(mon->show & gm::kShowWeb) && (mon->show & gm::kShowWatch),
              "Monitor row: desktop-only Cycle selector in Video");
        const gm::Row* res = gm::find_row(gm::kResolution);
        check(res != nullptr && std::string(res->key) == "resolution" && res->section == gm::Section::Video && res->kind == gm::Kind::Cycle &&
                  (res->show & gm::kShowDesktop) && !(res->show & gm::kShowWeb) && (res->show & gm::kShowWatch),
              "Resolution row: desktop-only Cycle selector in Video");
        const gm::Row* fps = gm::find_row(gm::kFpsLimit);
        check(fps != nullptr && std::string(fps->key) == "fps_limit" && fps->section == gm::Section::Video && fps->kind == gm::Kind::Choice &&
                  fps->min == 0 && fps->max == 4 && fps->def == 0 && std::string(fps->words) == "Unlimited|30|60|120|144" &&
                  std::string(fps->hint) == "Cap frame rate (Unlimited uses VSync)" &&
                  (fps->show & gm::kShowDesktop) && (fps->show & gm::kShowWeb) && (fps->show & gm::kShowWatch),
              "Frame rate limit row: 5-way choice in Video (Unlimited, 30, 60, 120, 144), tear-free VSync hint, both skins");
        size_t n_vrows = 0;
        const gm::Row* vall = gm::rows(n_vrows);
        size_t dm_at = n_vrows, mon_at = n_vrows, res_at = n_vrows, sh_at = n_vrows, fps_at = n_vrows, eff_at = n_vrows, wv_at = n_vrows, cg_at = n_vrows;
        for (size_t i = 0; i < n_vrows; ++i) {
            if (vall[i].id == gm::kDisplayMode) dm_at = i;
            if (vall[i].id == gm::kMonitor) mon_at = i;
            if (vall[i].id == gm::kResolution) res_at = i;
            if (vall[i].id == gm::kShadows) sh_at = i;
            if (vall[i].id == gm::kFpsLimit) fps_at = i;
            if (vall[i].id == gm::kEffects) eff_at = i;
            if (vall[i].id == gm::kWeatherVolume) wv_at = i;
            if (vall[i].id == gm::kCantGoVolume) cg_at = i;
        }
        check(dm_at < n_vrows && mon_at == dm_at + 1 && res_at == mon_at + 1 && sh_at < n_vrows && fps_at == sh_at + 6, "Monitor sits right after Display mode, followed by Resolution; Frame rate limit follows the video controls");
        check(eff_at < n_vrows && wv_at == eff_at + 1 && cg_at == wv_at + 1, "Ambient sound sits right after Sound effects and before Ant can't-go volume");
        const gm::Row* wv = gm::find_row(gm::kWeatherVolume);
        check(wv != nullptr && std::string(wv->key) == "weather_volume" && std::string(wv->label) == "Ambient sound" &&
                  std::string(wv->hint) == "Nature, rain, snow wind, and thunder ambience (0 mutes)" &&
                  wv->section == gm::Section::Sound && wv->kind == gm::Kind::Slider &&
                  wv->min == 0 && wv->max == 100 && wv->def == 50 &&
                  (wv->show & gm::kShowDesktop) && (wv->show & gm::kShowWeb) && (wv->show & gm::kShowWatch) &&
                  (wv->show & gm::kShowLive),
              "Ambient sound row: 0..100 live slider in Sound, default 50, in both skins and watch mode");
        const gm::Row* cg = gm::find_row(gm::kCantGoVolume);
        check(cg != nullptr && std::string(cg->key) == "cant_go_volume" && cg->section == gm::Section::Sound && cg->kind == gm::Kind::Slider &&
                  cg->min == 0 && cg->max == 100 && cg->def == 50 &&
                  std::string(cg->hint) == "Volume when a single unit says can't go multiple times in a row (0 mutes)" &&
                  (cg->show & gm::kShowDesktop) && (cg->show & gm::kShowWeb) && (cg->show & gm::kShowWatch) && !(cg->show & gm::kShowLive),
              "Ant can't-go volume row: 0..100 release-applied slider in Sound, default 50, updated per-unit repeat hint");
        const gm::Row* cf = gm::find_row(gm::kChatFilter);
        check(cf != nullptr && std::string(cf->key) == "chat_filter" && std::string(cf->label) == "Match chat" &&
                  std::string(cf->hint) == "Show all match chat or only messages with your team" &&
                  std::string(cf->words) == "All chat|Team only" && cf->section == gm::Section::Game &&
                  cf->kind == gm::Kind::Choice && cf->min == 0 && cf->max == 1 && cf->def == 0 &&
                  !(cf->show & gm::kShowWatch) && (cf->show & gm::kShowWeb) && (cf->show & gm::kShowDesktop),
              "Match chat row: All chat | Team only choice in Game, hidden in Watch/Replay");
        const gm::Row* aa = gm::find_row(gm::kAttackAlerts);
        check(aa != nullptr && std::string(aa->key) == "attack_alerts" && std::string(aa->label) == "Attack alerts" &&
                  std::string(aa->words) == "Off|On" && aa->section == gm::Section::Game &&
                  aa->kind == gm::Kind::Switch && aa->min == 0 && aa->max == 1 && aa->def == 1 &&
                  (aa->show & gm::kShowWatch) && (aa->show & gm::kShowWeb) && (aa->show & gm::kShowDesktop),
              "Attack alerts row: Off | On switch in Game, default On, in both skins and watch mode");
    }
    {   // Damage & heal numbers: one On / Off row in Interface right after "Show health as", on by default, in a match and while watching, in both skins
        const gm::Row* row = gm::find_row(gm::kHealthChanges);
        check(row != nullptr && std::string(row->key) == "health_changes" && std::string(row->label) == "Damage & heal numbers" && row->section == gm::Section::Interface && row->kind == gm::Kind::Switch &&
                  row->def == 1 && row->min == 0 && row->max == 1 && std::string(row->words) == "Off|On" && (row->show & gm::kShowWatch) && (row->show & gm::kShowWeb) && (row->show & gm::kShowDesktop),
              "the Damage & heal numbers row: a switch in Interface, On by default, in both skins and in a recording");
        size_t n_rows = 0;
        const gm::Row* all = gm::rows(n_rows);
        size_t style_at = n_rows, row_at = n_rows;
        for (size_t i = 0; i < n_rows; ++i) {
            if (all[i].id == gm::kHealthStyle) style_at = i;
            if (all[i].id == gm::kHealthChanges) row_at = i;
        }
        check(style_at < n_rows && row_at == style_at + 1, "...right after Show health as");
    }
    {   // Show FPS: one On / Off switch in Interface right after the damage and heal numbers, Off by default, in a match and in a recording (a recording has a corner), in both skins
        const gm::Row* row = gm::find_row(gm::kShowFps);
        check(row != nullptr && std::string(row->key) == "show_fps" && std::string(row->label) == "Show FPS" && row->section == gm::Section::Interface && row->kind == gm::Kind::Switch &&
                  row->def == 0 && row->min == 0 && row->max == 1 && std::string(row->words) == "Off|On" && (row->show & gm::kShowWatch) && (row->show & gm::kShowWeb) && (row->show & gm::kShowDesktop),
              "the Show FPS row: a switch in Interface, Off by default, in both skins, and in a recording");
        size_t n_rows = 0;
        const gm::Row* all = gm::rows(n_rows);
        size_t changes_at = n_rows, row_at = n_rows;
        for (size_t i = 0; i < n_rows; ++i) {
            if (all[i].id == gm::kHealthChanges) changes_at = i;
            if (all[i].id == gm::kShowFps) row_at = i;
        }
        check(changes_at < n_rows && row_at == changes_at + 1, "...right after Damage & heal numbers");
    }
    {   // The same five sections appear in matches and recordings.
        const std::vector<gm::SectionInfo> match = gm::sections_for(false), watch = gm::sections_for(true);
        check(match.size() == 5 && std::string(match[2].id) == "interface" && std::string(match[2].label) == "Interface" && std::string(match[4].id) == "game" && std::string(match[4].label) == "Game" && watch.size() == 5 && watch[4].section == gm::Section::Game,
              "five sections in a match (Interface between Video and Controls, Game last) and five in a recording");
    }
    {   // the Controls list: the mouse, the touch screen and the keys, in the table; a recording leaves out what it ignores; the key that was the original's options window is this menu now
        size_t keys = 0, mouse = 0, watch_mouse = 0, touch = 0;
        const gm::ControlLine* k = gm::control_lines(gm::ControlGroup::Keys, keys);
        gm::control_lines(gm::ControlGroup::Mouse, mouse);
        gm::control_lines(gm::ControlGroup::MouseWatch, watch_mouse);
        gm::control_lines(gm::ControlGroup::Touch, touch);
        bool menu_key = false, options_word = false, quick_removed = true;
        for (size_t i = 0; i < keys; ++i) {
            menu_key = menu_key || (std::string(k[i].keys) == "Ctrl|O" && std::string(k[i].what) == "This menu");
            options_word = options_word || std::string(k[i].what).find("options") != std::string::npos;
            if (std::string(k[i].keys) == "F1" || std::string(k[i].keys).find("F9") != std::string::npos) quick_removed = false;
        }
        check(keys == 10 && mouse == 6 && watch_mouse == 4 && touch == 7 && menu_key && !options_word && quick_removed, "the Controls list: ten keys (no F1 Quick help, no F9-F12 Quick chat), six mouse lines, seven touch lines, and Ctrl+O opens this menu");
        check(std::string(gm::controls_note()) == "On a Mac, Cmd works as Ctrl.", "...and the Mac note");
    }
    {   // Show ping: one On / Off switch in Interface right after Show FPS, Off by default, in a match of a seat and not in a recording, in both skins
        const gm::Row* row = gm::find_row(gm::kShowPing);
        check(row != nullptr && std::string(row->key) == "show_ping" && std::string(row->label) == "Show ping" && row->section == gm::Section::Interface && row->kind == gm::Kind::Switch &&
                  row->def == 0 && row->min == 0 && row->max == 1 && std::string(row->words) == "Off|On" && !(row->show & gm::kShowWatch) && (row->show & gm::kShowWeb) && (row->show & gm::kShowDesktop),
              "the Show ping row: a switch in Interface, Off by default, in both skins, and not in a recording");
        check(row != nullptr && std::string(row->hint).find("in network games") != std::string::npos, "...and its hint says that it is for network games");
        size_t n_rows = 0;
        const gm::Row* all = gm::rows(n_rows);
        size_t changes_at = n_rows, row_at = n_rows;
        for (size_t i = 0; i < n_rows; ++i) {
            if (all[i].id == gm::kShowFps) changes_at = i;
            if (all[i].id == gm::kShowPing) row_at = i;
        }
        check(changes_at < n_rows && row_at == changes_at + 1, "...right after Show FPS");
    }
    {   // Graphics quality & Shadows stay in Video; Map zoom and scroll speed belong in Controls
        const gm::Row* gq = gm::find_row(gm::kGraphicsQuality);
        check(gq != nullptr && std::string(gq->key) == "graphics_quality" && std::string(gq->label) == "Quality Preset" && gq->section == gm::Section::Video && gq->kind == gm::Kind::Choice &&
                  gq->min == 0 && gq->max == 3 && gq->def == gm::kDefaultGraphicsQuality && std::string(gq->words) == "Low|Medium|High|Custom" &&
                  (gq->show & gm::kShowWatch) && (gq->show & gm::kShowWeb) && (gq->show & gm::kShowDesktop),
              "the Graphics quality row: a Low/Medium/High/Custom choice in Video, in both skins and in a recording");
        const gm::Row* sh = gm::find_row(gm::kShadows);
        check(sh != nullptr && std::string(sh->key) == "shadows" && std::string(sh->label) == "Shadows" && sh->section == gm::Section::Video && sh->kind == gm::Kind::Choice &&
                  sh->min == 0 && sh->max == 2 && sh->def == 2 && std::string(sh->words) == "Off|Low|High" &&
                  (sh->show & gm::kShowWatch) && (sh->show & gm::kShowWeb) && (sh->show & gm::kShowDesktop),
              "the Shadows row: a three-level choice in Video, High by default, in both skins and in a recording");
        size_t n_rows = 0;
        const gm::Row* all = gm::rows(n_rows);
        size_t gq_at = n_rows, sh_at = n_rows;
        for (size_t i = 0; i < n_rows; ++i) {
            if (all[i].id == gm::kGraphicsQuality) gq_at = i;
            if (all[i].id == gm::kShadows) sh_at = i;
        }
        check(gq_at < n_rows && sh_at == gq_at + 2, "Visual Style separates Quality Preset and Shadows in Video");
        const gm::Row* zm = gm::find_row(gm::kZoomEnabled);
        check(zm != nullptr && std::string(zm->key) == "zoom_enabled" && std::string(zm->label) == "Map zoom" && zm->section == gm::Section::Controls && zm->kind == gm::Kind::Switch &&
                  zm->min == 0 && zm->max == 1 && zm->def == 1 && std::string(zm->words) == "Off|On" &&
                  (zm->show & gm::kShowWatch) && (zm->show & gm::kShowWeb) && (zm->show & gm::kShowDesktop),
              "the Map zoom row: an Off/On switch in Controls, On by default, in both skins and in a recording");
        const gm::Row* idv = gm::find_row(gm::kInputDevice);
        const gm::Row* dz = gm::find_row(gm::kGamepadDeadzone);
        const gm::Row* sn = gm::find_row(gm::kGamepadSensitivity);
        const gm::Row* gl = gm::find_row(gm::kGamepadGlyphs);
        check(idv != nullptr && std::string(idv->key) == "input_device" &&
                  idv->section == gm::Section::Controls && idv->kind == gm::Kind::Cycle &&
                  idv->def == 0 && (idv->show & gm::kShowWeb) && (idv->show & gm::kShowDesktop) &&
                  (idv->show & gm::kShowWatch),
              "Input device row: Cycle selector in Controls, default Keyboard & Mouse (0), both skins and watch");
        check(dz != nullptr && dz->section == gm::Section::Controls &&
                  sn != nullptr && sn->section == gm::Section::Controls &&
                  gl != nullptr && gl->section == gm::Section::Controls,
              "Controller deadzone, sensitivity, and prompts belong to Section::Controls (not Interface)");
    }
    check((gm::find_row(gm::kMaster)->show & gm::kShowLive) && (gm::find_row(gm::kMusic)->show & gm::kShowLive), "Master and Music volume act while dragged");

    for (const bool watching : {false, true}) {
        for (const bool web : {true, false}) {
            const std::string json = gm::describe_json(watching, web);
            Json reader(json);
            check(reader.valid(), std::string("the JSON is valid (watching ") + (watching ? "yes" : "no") + ", " + (web ? "web" : "desktop") + ")");
            check(has(json, "\"key\":\"master\"") && has(json, "\"key\":\"weather_volume\"") && has(json, "\"key\":\"cant_go_volume\"") && has(json, "\"key\":\"mute\"") && has(json, "\"key\":\"ant_health\"") && has(json, "\"key\":\"ant_health_style\"") && has(json, "\"key\":\"health_changes\"") && !has(json, "\"key\":\"hud_art\"") && has(json, "\"key\":\"graphics_quality\"") && has(json, "\"key\":\"shadows\"") && has(json, "\"key\":\"zoom_enabled\"") && !has(json, "hp_numbers") && has(json, "\"key\":\"scroll\""), "the sound, video and interface rows are there");
            check(has(json, web ? "\"key\":\"graphics_quality\",\"sec\":\"video\",\"kind\":\"choice\",\"label\":\"Quality Preset\",\"hint\":\"Choose a starting point or tune each setting\",\"min\":0,\"max\":3,\"def\":1"
                                : "\"key\":\"graphics_quality\",\"sec\":\"video\",\"kind\":\"choice\",\"label\":\"Quality Preset\",\"hint\":\"Choose a starting point or tune each setting\",\"min\":0,\"max\":3,\"def\":2"),
                  "Graphics quality JSON default is Medium (1) on web and High (2) on desktop, with max 3 (Custom)");
            check(has(json, "\"key\":\"show_ping\"") == !watching, "Show ping is in a match of a seat and not in a recording, in both skins");
            check(has(json, "\"key\":\"chat_filter\"") == !watching, "Match chat filter is in a match and not in a recording, in both skins");
            check(has(json, "\"key\":\"show_fps\""), "Show FPS is in a match and in a recording, in both skins");
            check(!has(json, "\"id\":\"quickchat\"") && !has(json, "quickchat_one") && !has(json, "quickhelp") && !has(json, "options_window"), "Quick Chat, Quick Help, and the original's options window are not in the menu");
            check(has(json, "\"controls\":{\"mouse\":[[\"Left click\",\"Select, order\",0]") && !has(json, "F9|~to|F12") && !has(json, "Quick help") && has(json, "\"note\":\"On a Mac, Cmd works as Ctrl.\""), "the Controls list is in the JSON without Quick help or Quick chat");
            check(has(json, "\"id\":\"controls\"") && has(json, "\"id\":\"sound\"") && has(json, "\"id\":\"video\"") && has(json, "\"id\":\"interface\""), "the Sound, Video, Interface and Controls sections are there");
            check(has(json, "\"key\":\"chat\"") == !watching && has(json, "\"id\":\"game\"") && has(json, "\"key\":\"version\"") == !watching, "Game hides chat participation and Version in recordings");
            check(has(json, "\"key\":\"screenshot_dir\",\"sec\":\"game\"") == !web &&
                  has(json, "\"key\":\"include_cursor_in_screenshots\",\"sec\":\"game\"") == !web,
                  "desktop Game includes both screenshot settings in matches and replays");
            check(has(json, "\"key\":\"picture\"") == web && has(json, "\"key\":\"web_resolution\"") == web && has(json, "\"key\":\"lockmouse\"") == web && has(json, "\"key\":\"fullscreen\"") == web, "Fullscreen, picture shape, render resolution and fullscreen mouse are browser-only rows");
            check(has(json, "\"key\":\"display_mode\"") == !web && has(json, "\"key\":\"monitor\"") == !web && has(json, "\"key\":\"resolution\"") == !web, "Display mode, Monitor and Resolution are desktop-only rows");
            check(has(json, "Forfeit and leave?") && has(json, "You will drop out.") && has(json, "This match ends. Your game is not saved.") && has(json, "Back to the matches") && has(json, "Watching a replay"), "the words of Leave game are in it");
        }
    }
    const std::string match = gm::describe_json(false, true);
    check(has(match, "\"key\":\"master\",\"sec\":\"sound\",\"kind\":\"slider\",\"label\":\"Master volume\""), "Master volume is the first row of the Sound section");
    check(match.find("\"key\":\"master\"") < match.find("\"key\":\"music\"") && match.find("\"key\":\"music\"") < match.find("\"key\":\"effects\"") && match.find("\"key\":\"effects\"") < match.find("\"key\":\"weather_volume\"") && match.find("\"key\":\"weather_volume\"") < match.find("\"key\":\"cant_go_volume\"") && match.find("\"key\":\"cant_go_volume\"") < match.find("\"key\":\"mute\""), "the Sound section is in the order of the picture");
    check(has(match, "\"hint\":\"The original's \\\"Music Volume\\\"\""), "a quote in a text is escaped");
}

// The page's check (tests/scripts/web_game_menu_check.js) draws the rows from these two files, which are what the game says for a match and for a recording (in the browser build). They are the table's picture:
// a change of the table fails here until the files say the same (`test_game_menu --write-fixtures` writes them again), and so the page's check always runs on what the game really gives.
void test_fixtures(bool write) {
    std::printf("[fixtures] what the page's check draws from is what the game says\n");
    const std::string folder = std::string(TEST_DATA_DIR) + "/";
    const std::pair<const char*, bool> files[] = {{"game_menu_match.json", false}, {"game_menu_watch.json", true}};
    for (const auto& file : files) {
        const std::string json = gm::describe_json(file.second, true);
        if (write) {
            std::ofstream out(folder + file.first, std::ios::binary | std::ios::trunc);
            out << json << "\n";
            continue;
        }
        check(read_file(folder + file.first) == json + "\n", std::string(file.first) + " is what the game says (run test_game_menu --write-fixtures after a change of the table)");
    }
}

void test_leave() {
    std::printf("[leave] what Leave game does, and what asks\n");
    using K = gm::LeaveKind;
    check(gm::leave_kind(true, false, true, 3, true) == K::Watch && gm::leave_kind(true, true, false, 0, false) == K::Watch, "a recording or a live match that is watched: back to the list, in every state");
    check(gm::leave_kind(false, true, true, 1, true) == K::Held && gm::leave_kind(false, true, true, 3, true) == K::Held, "a match that is held: the player leaves for good, whatever is left");
    check(gm::leave_kind(false, false, true, 1, true) == K::Forfeit && gm::leave_kind(false, false, false, 1, true) == K::Forfeit, "one opponent left in a running match: a forfeit, on the network and at home");
    check(gm::leave_kind(false, false, true, 2, true) == K::DropOut && gm::leave_kind(false, false, true, 3, true) == K::DropOut, "two or more opponents in a network match: the player drops out");
    check(gm::leave_kind(false, false, false, 2, true) == K::EndsMatch && gm::leave_kind(false, false, false, 0, true) == K::EndsMatch && gm::leave_kind(false, false, true, 0, true) == K::EndsMatch, "a game at home against several, or alone: the match ends");
    check(gm::leave_kind(false, false, true, 1, false) == K::EndsMatch && gm::leave_kind(false, false, false, 1, false) == K::EndsMatch, "a match that is over is no forfeit");
    check(gm::leave_needs_confirm(K::EndsMatch) && gm::leave_needs_confirm(K::DropOut) && gm::leave_needs_confirm(K::Forfeit) && gm::leave_needs_confirm(K::Held) && !gm::leave_needs_confirm(K::Watch) && !gm::leave_needs_confirm(K::Tutorial), "every leave asks except a recording's or tutorial's (nothing is lost): a held match too, as the quit dialog does");
    check(gm::match_is_held(true, true, false, false) && gm::match_is_held(true, false, true, false) && gm::match_is_held(true, false, false, true), "a network match is held by a pause, the catch-up screen or the countdown card, each alone");
    check(!gm::match_is_held(true, false, false, false) && !gm::match_is_held(false, true, true, true), "...and by nothing else; a game at home is never held");
    check(gm::needs_answer(true, false, false, false, false) && gm::needs_answer(false, true, false, false, false), "a dialog of the match or the catch-up screen needs its answer, at home too");
    check(gm::needs_answer(false, false, true, true, false) && gm::needs_answer(false, false, true, false, true), "a vote or a lost link in a network match needs its answer");
    check(!gm::needs_answer(false, false, true, false, false) && !gm::needs_answer(false, false, false, true, true), "...and nothing else does (no vote or lost link is one at home)");
    const std::string json = gm::describe_json(false, true);
    check(has(json, "{\"kind\":4,\"asks\":0}") && has(json, "{\"kind\":5,\"asks\":0}"), "a recording and tutorial say that they ask nothing, and have no words");
    for (const K kind : {K::EndsMatch, K::DropOut, K::Forfeit, K::Held}) check(has(json, "{\"kind\":" + std::to_string(static_cast<int>(kind)) + ",\"asks\":1,\"title\":"), "...and every kind that asks says so");
}

void test_settings() {
    std::printf("[settings] the new settings\n");
    using health::When;
    using health::Style;
    ConfigStore store;
    gm::MenuSettings defaults;
    defaults.load(store);
    check(defaults.master == 100 && !defaults.mute && defaults.ant_health == health::Setting{When::Hurt, Style::Bar}, "an empty file: Master 100, not muted, a bar on hurt ants");
    check(defaults.gain() == 1.0f, "which is the mix as it was");
    check(defaults.health_changes, "the damage and heal numbers are on when the file says nothing");
    check(!defaults.show_ping, "the ping is not shown when the file says nothing");
    gm::MenuSettings s;
    s.master = 37;
    s.mute = true;
    s.ant_health = health::Setting{When::All, Style::Number};
    s.health_changes = false;
    for (const int id : {gm::kMaster, gm::kMute, gm::kAntHealth, gm::kHealthStyle, gm::kHealthChanges}) s.write(store, id);
    check(store.get_string("master", "", 8) == "37" && store.get_string("mute", "", 8) == "on" && store.get_string("ant_health", "", 8) == "all" && store.get_string("ant_health_style", "", 8) == "number",
          "written as master=37, mute=on, ant_health=all, ant_health_style=number");
    check(store.get_string("health_changes", "", 8) == "off", "...and health_changes=off");
    s.write(store, gm::kMusic);
    check(!store.has("Music Volume") && !store.has("music"), "a row that is not one of the five writes nothing");
    gm::MenuSettings back;
    back.load(store);
    check(back.master == 37 && back.mute && back.ant_health == health::Setting{When::All, Style::Number} && !back.health_changes, "and read back");
    for (const bool on : {true, false}) {
        ConfigStore each;
        gm::MenuSettings out;
        out.health_changes = on;
        out.write(each, gm::kHealthChanges);
        gm::MenuSettings in;
        in.health_changes = !on;
        in.load(each);
        check(in.health_changes == on && each.get_string("health_changes", "", 8) == (on ? "on" : "off"), std::string("round trip of health_changes=") + (on ? "on" : "off"));
    }
    for (const std::string odd : {"maybe", "OFF", "0", "", "off "}) {
        ConfigStore each;
        each.set_string("health_changes", odd);
        gm::MenuSettings m;
        m.health_changes = false;
        m.load(each);
        check(m.health_changes, "a value that is not exactly off reads as on: '" + odd + "'");
    }
    {   // Show ping: off unless the file says on; it round-trips under its own name, also through the settings text
        for (const bool on : {true, false}) {
            ConfigStore each;
            gm::MenuSettings out;
            out.show_ping = on;
            out.write(each, gm::kShowPing);
            gm::MenuSettings in;
            in.show_ping = !on;
            in.load(each);
            check(in.show_ping == on && each.get_string("show_ping", "", 8) == (on ? "on" : "off"), std::string("round trip of show_ping=") + (on ? "on" : "off"));
            ConfigStore text;
            text.parse(each.serialise());
            gm::MenuSettings again;
            again.show_ping = !on;
            again.load(text);
            check(again.show_ping == on, std::string("...through the settings text, as the browser keeps it: ") + (on ? "on" : "off"));
        }
        for (const std::string odd : {"On", "ON", "yes", "1", "", "on "}) {
            ConfigStore each;
            each.set_string("show_ping", odd);
            gm::MenuSettings m;
            m.show_ping = true;
            m.load(each);
            check(!m.show_ping, "a value that is not exactly on reads as off: '" + odd + "'");
        }
        check(std::string(gm::MenuSettings::key(gm::kShowPing)) == "show_ping", "the name");
        ConfigStore other;
        gm::MenuSettings writes;
        writes.show_ping = true;
        writes.write(other, gm::kHealthChanges);
        check(!other.has("show_ping"), "another row's write does not write it");
    }
    {   // Unreadable / missing stores and legacy unknown keys (e.g. retired hud_art=classic) load cleanly without throwing or corrupting defaults
        ConfigStore legacy;
        legacy.set_string("hud_art", "classic");
        legacy.set_string("master", "72");
        gm::MenuSettings lm;
        lm.load(legacy);
        check(lm.master == 72 && lm.health_changes && !lm.show_ping, "a legacy hud_art=classic entry in settings.ini is ignored cleanly");
        ConfigStore refused;                                                   // a store that gives nothing: a settings file that is not there (the browser's refused storage reads as an empty text the same way)
        refused.set_location((std::filesystem::temp_directory_path() / "ants_no_such_settings_file.ini").string());
        gm::MenuSettings m;
        m.master = 12;
        refused.load();
        check(refused.values().empty(), "a store that gives nothing has no values");
        m.load(refused);
        check(m.master == 100 && m.health_changes, "...and defaults are loaded");
        ConfigStore folder;                                                    // a folder where the settings file should be: the standard library of Linux throws when it reads one, that of the Mac reads nothing
        folder.set_location(std::filesystem::temp_directory_path().string());
        bool threw = false;
        try {
            folder.load();
        } catch (...) {
            threw = true;
        }
        check(!threw && folder.values().empty(), "a settings path that is a folder gives nothing, and nothing is thrown");
        m.master = 12;
        m.load(folder);
        check(m.master == 100 && m.health_changes, "...and defaults are loaded");
    }
    {   // Graphics quality, web_resolution & Shadows: defaults, explicit tracking, round trips, numeric/case-insensitive parsing, legacy migration, and invalid fallbacks
        check(defaults.graphics_quality == gm::kDefaultGraphicsQuality && !defaults.graphics_quality_explicit && defaults.web_resolution == "auto" && defaults.video.shadows,
              "graphics_quality defaults to platform preset (not explicit), web_resolution defaults to auto, and shadows default on");
        check(std::string(gm::MenuSettings::key(gm::kGraphicsQuality)) == "graphics_quality" &&
                  std::string(gm::MenuSettings::key(gm::kWebResolution)) == "web_resolution" &&
                  std::string(gm::MenuSettings::key(gm::kShadows)) == "shadows",
              "keys for graphics_quality, web_resolution and shadows");
        const std::pair<int32_t, const char*> qualities[] = {{0, "low"}, {1, "medium"}, {2, "high"}, {3, "ultra"}};
        for (const auto& q : qualities) {
            ConfigStore each;
            check(!each.graphics_quality_explicit() && each.web_resolution() == "auto", "fresh ConfigStore has graphics_quality_explicit=false and web_resolution=auto");
            gm::MenuSettings out;
            out.graphics_quality = q.first;
            out.write(each, gm::kGraphicsQuality);
            check(each.get_string("graphics_quality", "", 16) == q.second && each.graphics_quality_explicit(), std::string("writes graphics_quality=") + q.second);
            gm::MenuSettings in;
            in.graphics_quality = (q.first + 1) % 4;
            in.load(each);
            check(in.graphics_quality == q.first && in.graphics_quality_explicit, std::string("round trip of graphics_quality=") + q.second);
        }
        {
            ConfigStore numeric;
            numeric.set_string("graphics_quality", "0");
            numeric.set_string("shadows", "off");
            gm::MenuSettings in;
            in.load(numeric);
            check(in.graphics_quality == 0 && in.graphics_quality_explicit && !in.video.shadows, "numeric graphics_quality=0 and shadows=off load cleanly");
            numeric.set_string("graphics_quality", "1");
            numeric.set_string("shadows", "0");
            in.load(numeric);
            check(in.graphics_quality == 1 && in.graphics_quality_explicit && !in.video.shadows, "numeric graphics_quality=1 and shadows=0 load cleanly");
            numeric.set_string("graphics_quality", "HIGH");
            numeric.set_string("shadows", "on");
            in.load(numeric);
            check(in.graphics_quality == 2 && in.graphics_quality_explicit && in.video.shadows, "case-insensitive graphics_quality=HIGH and shadows=on load cleanly");
            numeric.set_string("graphics_quality", "ULTRA");
            in.load(numeric);
            check(in.graphics_quality == 3 && in.graphics_quality_explicit, "case-insensitive graphics_quality=ULTRA loads as 3");
            numeric.set_string("graphics_quality", "3");
            in.load(numeric);
            check(in.graphics_quality == 3 && in.graphics_quality_explicit, "numeric graphics_quality=3 loads as Ultra");
            numeric.set_string("graphics_quality", "extreme");
            numeric.set_string("shadows", "maybe");
            in.load(numeric);
            check(in.graphics_quality == gm::kDefaultGraphicsQuality && !in.graphics_quality_explicit && in.video.shadows, "invalid graphics_quality and shadows fall back to defaults without explicit flag");
            numeric.parse("web_resolution=2560x1440\n");
            check(!numeric.graphics_quality_explicit() && numeric.web_resolution() == "1440p", "ConfigStore::parse tracks absent graphics_quality and migrates legacy WxH web_resolution");
            in.load(numeric);
            check(in.web_resolution == "1440p" && !in.graphics_quality_explicit, "MenuSettings migrates legacy 2560x1440 to 1440p");
            numeric.set_web_resolution("3840x2160", false);
            in.load(numeric);
            check(in.web_resolution == "2160p", "ConfigStore::set_web_resolution migrates legacy 3840x2160 to 2160p");
            numeric.set_web_resolution("4k", false);
            in.load(numeric);
            check(in.web_resolution == "2160p", "4k alias normalizes to 2160p");
            numeric.set_web_resolution("1280x720", false);
            in.load(numeric);
            check(in.web_resolution == "720p", "legacy 1280x720 migrates to 720p");
            numeric.set_web_resolution("1600x900", false);
            in.load(numeric);
            check(in.web_resolution == "900p", "legacy 1600x900 migrates to 900p");
            numeric.set_web_resolution("1920x1080", false);
            in.load(numeric);
            check(in.web_resolution == "1080p", "legacy 1920x1080 migrates to 1080p");
            numeric.set_web_resolution("auto", false);
            in.load(numeric);
            check(in.web_resolution == "auto", "explicit web_resolution=auto remains selectable");
            numeric.set_string("web_resolution", "bogus", false);
            in.load(numeric);
            check(in.web_resolution == "auto", "invalid web_resolution falls back to auto");
            numeric.set_string("graphics_quality", "ultra", false);
            check(numeric.graphics_quality_explicit(), "set_string graphics_quality marks explicit");
            numeric.erase("graphics_quality", false);
            check(!numeric.graphics_quality_explicit(), "erase graphics_quality clears explicit");
        }
        {   // Web page-owned keys (`aspect` & `web_resolution`) are preserved across C++ saves unless C++ explicitly wrote or erased them
            ConfigStore web_store;
            web_store.parse("aspect=4:3\nweb_resolution=1920x1080\nmaster=100\n");
            // Simulate C++ zoom/volume save while JS updated aspect=auto and web_resolution=2560x1440 in live localStorage
            web_store.set_string("zoom", "1.35", false);
            web_store.set_int("master", 64);
            const std::string live = "aspect=auto\nweb_resolution=2560x1440\nmaster=100\n";
            const std::string preserved = web_store.serialise_preserving_web_keys(live);
            ConfigStore parsed_preserved;
            parsed_preserved.parse(preserved);
            check(parsed_preserved.get_string("aspect", "", 16) == "auto" &&
                      parsed_preserved.get_string("web_resolution", "", 24) == "2560x1440" &&
                      parsed_preserved.get_string("zoom", "", 16) == "1.35" &&
                      parsed_preserved.get_int("master", 0, 0, 101) == 64,
                  "ConfigStore preserves live JS aspect=auto and web_resolution=2560x1440 across unrelated C++ saves");

            // Master Reset erases aspect & web_resolution: dirty guards must prevent resurrecting stale live values
            web_store.erase("aspect", false);
            web_store.erase("web_resolution", false);
            const std::string after_reset = web_store.serialise_preserving_web_keys("aspect=4:3\nweb_resolution=2560x1440\n");
            ConfigStore parsed_reset;
            parsed_reset.parse(after_reset);
            check(!parsed_reset.has("aspect") && !parsed_reset.has("web_resolution"),
                  "ConfigStore aspect_dirty_ and web_resolution_dirty_ prevent resurrecting erased keys on Reset Defaults");

            // Explicit C++ write wins until save() resets dirty flags, after which external JS updates are preserved again
            const std::filesystem::path tmp_ini =
                std::filesystem::temp_directory_path() / ("ants_cfg_web_preserve_" + std::to_string(static_cast<long long>(SDL_GetTicks())) + ".ini");
            web_store.set_location(tmp_ini.string());
            web_store.set_string("aspect", "21:9", false);
            web_store.set_web_resolution("3840x2160", false);
            const std::string explicit_write = web_store.serialise_preserving_web_keys("aspect=4:3\nweb_resolution=1280x720\n");
            ConfigStore parsed_explicit;
            parsed_explicit.parse(explicit_write);
            check(parsed_explicit.get_string("aspect", "", 16) == "21:9" &&
                      parsed_explicit.get_string("web_resolution", "", 24) == "2160p",
                  "explicit C++ writes to aspect and web_resolution override stale live storage while dirty");
            check(web_store.save(), "ConfigStore::save clears dirty flags after persisting");
            const std::string after_save = web_store.serialise_preserving_web_keys("aspect=auto\nweb_resolution=auto\n");
            ConfigStore parsed_after_save;
            parsed_after_save.parse(after_save);
            check(parsed_after_save.get_string("aspect", "", 16) == "auto" &&
                      parsed_after_save.get_string("web_resolution", "", 24) == "auto",
                  "after save() resets dirty guards, subsequent live JS aspect and web_resolution changes are preserved");
            std::error_code ec;
            std::filesystem::remove(tmp_ini, ec);
        }
        for (const bool on : {true, false}) {
            ConfigStore each;
            gm::MenuSettings out;
            out.video.shadows = on;
            out.zoom_enabled = on;
            out.write(each, gm::kShadows);
            out.write(each, gm::kZoomEnabled);
            gm::MenuSettings in;
            in.video.shadows = !on;
            in.zoom_enabled = !on;
            in.load(each);
            check(in.video.shadows == (on ? 1 : 0) && each.get_string("shadows", "", 8) == (on ? "low" : "off"), std::string("round trip of shadows=") + (on ? "on" : "off"));
            check(in.zoom_enabled == on && each.get_string("zoom_enabled", "", 8) == (on ? "on" : "off"), std::string("round trip of zoom_enabled=") + (on ? "on" : "off"));
        }
        for (const int32_t cap : {0, 30, 60, 120, 144}) {
            ConfigStore each;
            gm::MenuSettings out;
            out.fps_limit = cap;
            out.write(each, gm::kFpsLimit);
            gm::MenuSettings in;
            in.fps_limit = (cap == 60 ? 30 : 60);
            in.load(each);
            check(in.fps_limit == cap && each.get_string("fps_limit", "", 16) == gm::fps_limit_word(cap),
                  std::string("round trip of fps_limit=") + gm::fps_limit_word(cap));
        }
    }
    for (const When w : {When::Hurt, When::All, When::Off}) {
        for (const Style st : {Style::Bar, Style::Number}) {
            ConfigStore each;
            gm::MenuSettings out;
            out.ant_health = health::Setting{w, st};
            out.write(each, gm::kAntHealth);
            out.write(each, gm::kHealthStyle);
            gm::MenuSettings in;
            in.load(each);
            check(in.ant_health == out.ant_health, std::string("round trip of ") + health::word(w) + " and " + health::word(st));
        }
    }
    check(std::string(gm::MenuSettings::key(gm::kMaster)) == "master" && std::string(gm::MenuSettings::key(gm::kAntHealth)) == "ant_health" && std::string(gm::MenuSettings::key(gm::kHealthStyle)) == "ant_health_style" &&
              std::string(gm::MenuSettings::key(gm::kHealthChanges)) == "health_changes" && std::string(gm::MenuSettings::key(gm::kMusic)).empty(), "the names");
    for (const std::string bad : {"abc", "-5", "101", "1e2", ""}) {
        ConfigStore broken;
        broken.set_string("master", bad);
        broken.set_string("mute", "yes");
        broken.set_string("ant_health", "maybe");
        broken.set_string("ant_health_style", bad);
        gm::MenuSettings m;
        m.load(broken);
        check(m.master == 100 && !m.mute && m.ant_health == health::Setting{When::Hurt, Style::Bar}, "a value that is not valid is the default: '" + bad + "'");
    }
    // the old Hit point numbers: off stays off, on (and none) is today's default, and a new choice wins over the old key
    {
        ConfigStore old_off;
        old_off.set_string("hp_numbers", "off");
        gm::MenuSettings m;
        m.load(old_off);
        check(m.ant_health == health::Setting{When::Off, Style::Bar}, "the old numbers off: the marks are off");
        ConfigStore old_on;
        old_on.set_string("hp_numbers", "on");
        m.load(old_on);
        check(m.ant_health == health::Setting{When::Hurt, Style::Bar}, "the old numbers on: the new default, a bar on hurt ants");
        ConfigStore both = old_off;
        both.set_string("ant_health", "all");
        m.load(both);
        check(m.ant_health.when == When::All, "a choice of the new row wins over the old key that is still in the file");
        both.set_string("ant_health", "hurt");
        m.load(both);
        check(m.ant_health.when == When::Hurt, "...also when it is the default");
        both.set_string("ant_health", "maybe");
        m.load(both);
        check(m.ant_health.when == When::Hurt, "...and a new key that is no word is the default, not the old key's off");
    }
    ConfigStore edge;
    edge.set_int("master", 0);
    gm::MenuSettings zero;
    zero.load(edge);
    check(zero.master == 0 && zero.gain() == 0.0f, "Master 0 is valid and silent");
    edge.set_int("master", 100);
    zero.load(edge);
    check(zero.master == 100 && zero.gain() == 1.0f, "Master 100 is valid and full volume (1.0f)");
    gm::MenuSettings m2;
    m2.master = 99;
    check(std::abs(m2.gain() - 0.99f) < 1e-6f, "99 is 99 / 100 (0.99f)");
    m2.master = 50;
    check(std::abs(m2.gain() - 0.50f) < 1e-6f, "50 is 50 / 100 (0.50f)");
    m2.mute = true;
    check(m2.gain() == 0.0f, "Mute is silence, whatever Master is");
    {   // cant_go_volume, display_mode (with legacy fullscreen fallback/mirror), and resolution persistence
        check(defaults.cant_go_volume == 50 && defaults.display_mode == gm::DisplayMode::Borderless && !defaults.display_mode_explicit && defaults.resolution.empty(),
              "defaults: cant_go_volume 50, display_mode Borderless (implicit), resolution empty");
        ConfigStore cs;
        gm::MenuSettings out;
        out.cant_go_volume = 0;
        out.display_mode = gm::DisplayMode::Fullscreen;
        out.resolution = "1600x900";
        out.write(cs, gm::kCantGoVolume);
        out.write(cs, gm::kDisplayMode);
        out.write(cs, gm::kResolution);
        check(cs.get_string("cant_go_volume", "", 8) == "0" && cs.get_string("display_mode", "", 16) == "fullscreen" &&
                  cs.get_string("fullscreen", "", 8) == "on" && cs.get_string("resolution", "", 24) == "1600x900",
              "writes cant_go_volume, display_mode (mirroring fullscreen=on), and resolution");
        gm::MenuSettings in;
        in.load(cs);
        check(in.cant_go_volume == 0 && in.display_mode == gm::DisplayMode::Fullscreen && in.display_mode_explicit && in.resolution == "1600x900",
              "round-trips cant_go_volume=0, display_mode=fullscreen, resolution=1600x900");
        out.cant_go_volume = 100;
        out.display_mode = gm::DisplayMode::Windowed;
        out.write(cs, gm::kCantGoVolume);
        out.write(cs, gm::kDisplayMode);
        check(cs.get_string("display_mode", "", 16) == "windowed" && cs.get_string("fullscreen", "", 8) == "off",
              "display_mode=windowed mirrors fullscreen=off");
        in.load(cs);
        check(in.cant_go_volume == 100 && in.display_mode == gm::DisplayMode::Windowed && in.display_mode_explicit, "round-trips cant_go_volume=100 and display_mode=windowed");
        ConfigStore legacy_off;
        legacy_off.set_string("fullscreen", "off");
        gm::MenuSettings leg;
        leg.load(legacy_off);
        check(leg.display_mode == gm::DisplayMode::Windowed && !leg.display_mode_explicit, "legacy fullscreen=off falls back to Windowed (not explicit)");
        ConfigStore invalid_vals;
        invalid_vals.set_string("cant_go_volume", "101");
        invalid_vals.set_string("display_mode", "bogus");
        invalid_vals.set_string("resolution", "320x240");
        gm::MenuSettings inv;
        inv.load(invalid_vals);
        check(inv.cant_go_volume == 50 && inv.display_mode == gm::DisplayMode::Borderless && !inv.display_mode_explicit && inv.resolution.empty(),
              "invalid cant_go_volume=101, display_mode=bogus, resolution=320x240 fall back to defaults");
    }
    {   // chat_filter persistence: defaults to All, round-trips all/team, parses numeric/case-insensitive, falls back to All on invalid
        check(defaults.chat_filter == gm::ChatFilter::All, "chat_filter defaults to All chat");
        check(std::string(gm::MenuSettings::key(gm::kChatFilter)) == "chat_filter", "key for chat_filter");
        for (const gm::ChatFilter f : {gm::ChatFilter::All, gm::ChatFilter::TeamOnly}) {
            ConfigStore each;
            gm::MenuSettings out;
            out.chat_filter = f;
            out.write(each, gm::kChatFilter);
            const std::string want_word = (f == gm::ChatFilter::TeamOnly) ? "team" : "all";
            check(each.get_string("chat_filter", "", 16) == want_word, "writes chat_filter=" + want_word);
            gm::MenuSettings in;
            in.chat_filter = (f == gm::ChatFilter::All) ? gm::ChatFilter::TeamOnly : gm::ChatFilter::All;
            in.load(each);
            check(in.chat_filter == f, "round trip of chat_filter=" + want_word);
        }
        ConfigStore parsed;
        parsed.set_string("chat_filter", "TEAM");
        gm::MenuSettings m;
        m.load(parsed);
        check(m.chat_filter == gm::ChatFilter::TeamOnly, "case-insensitive chat_filter=TEAM loads as TeamOnly");
        parsed.set_string("chat_filter", "1");
        m.load(parsed);
        check(m.chat_filter == gm::ChatFilter::TeamOnly, "numeric chat_filter=1 loads as TeamOnly");
        parsed.set_string("chat_filter", "0");
        m.load(parsed);
        check(m.chat_filter == gm::ChatFilter::All, "numeric chat_filter=0 loads as All");
        parsed.set_string("chat_filter", "friends_only");
        m.chat_filter = gm::ChatFilter::TeamOnly;
        m.load(parsed);
        check(m.chat_filter == gm::ChatFilter::All, "invalid chat_filter falls back to All");
    }
    {   // attack_alerts persistence: defaults to true, round-trips on/off, parses 0/false/case-insensitive
        check(defaults.attack_alerts, "attack_alerts defaults to On");
        check(std::string(gm::MenuSettings::key(gm::kAttackAlerts)) == "attack_alerts", "key for attack_alerts");
        for (const bool on : {true, false}) {
            ConfigStore each;
            gm::MenuSettings out;
            out.attack_alerts = on;
            out.write(each, gm::kAttackAlerts);
            const std::string want_word = on ? "on" : "off";
            check(each.get_string("attack_alerts", "", 8) == want_word, "writes attack_alerts=" + want_word);
            gm::MenuSettings in;
            in.attack_alerts = !on;
            in.load(each);
            check(in.attack_alerts == on, "round trip of attack_alerts=" + want_word);
        }
        for (const char* off_word : {"OFF", "0", "false", "FALSE"}) {
            ConfigStore each;
            each.set_string("attack_alerts", off_word);
            gm::MenuSettings in;
            in.load(each);
            check(!in.attack_alerts, std::string("attack_alerts=") + off_word + " loads as Off");
        }
    }
    {   // weather_volume & monitor persistence: defaults, round-trips, range validation, and invalid fallbacks
        check(defaults.weather_volume == 50 && defaults.monitor == 0, "defaults: weather_volume 50, monitor 0");
        check(std::string(gm::MenuSettings::key(gm::kWeatherVolume)) == "weather_volume" &&
                  std::string(gm::MenuSettings::key(gm::kMonitor)) == "monitor",
              "keys for weather_volume and monitor");
        for (const int32_t wv : {0, 42, 100}) {
            ConfigStore each;
            gm::MenuSettings out;
            out.weather_volume = wv;
            out.write(each, gm::kWeatherVolume);
            check(each.get_string("weather_volume", "", 8) == std::to_string(wv), "writes weather_volume=" + std::to_string(wv));
            gm::MenuSettings in;
            in.weather_volume = (wv == 0) ? 55 : 0;
            in.load(each);
            check(in.weather_volume == wv, "round-trips weather_volume=" + std::to_string(wv));
        }
        for (const int32_t mon : {0, 1, 15}) {
            ConfigStore each;
            gm::MenuSettings out;
            out.monitor = mon;
            out.write(each, gm::kMonitor);
            check(each.get_string("monitor", "", 8) == std::to_string(mon), "writes monitor=" + std::to_string(mon));
            gm::MenuSettings in;
            in.monitor = (mon == 0) ? 3 : 0;
            in.load(each);
            check(in.monitor == mon, "round-trips monitor=" + std::to_string(mon));
        }
        ConfigStore bad_wm;
        bad_wm.set_string("weather_volume", "105");
        bad_wm.set_string("monitor", "16");
        gm::MenuSettings m_bad;
        m_bad.weather_volume = 12;
        m_bad.monitor = 2;
        m_bad.load(bad_wm);
        check(m_bad.weather_volume == 50 && m_bad.monitor == 0, "out-of-range weather_volume=105 and monitor=16 fall back to defaults");
        bad_wm.set_string("weather_volume", "-1");
        bad_wm.set_string("monitor", "-2");
        m_bad.load(bad_wm);
        check(m_bad.weather_volume == 50 && m_bad.monitor == 0, "negative weather_volume and monitor fall back to defaults");
    }
}

// ---- the application -------------------------------------------------------------------------------------------------------------------------------------------------------
void press_key(Application& app, SDL_Keycode key, uint16_t mod = 0, bool repeat = false) {
    SDL_KeyboardEvent e{};
    e.type = SDL_EVENT_KEY_DOWN;
    e.key = key;
    e.mod = mod;
    e.repeat = repeat ? 1 : 0;
    app.handle_key_down(e);
}

void push_key(SDL_Keycode key) {
    SDL_Event e;
    SDL_zero(e);
    e.type = SDL_EVENT_KEY_DOWN;
    e.key.key = key;
    e.key.down = true;
    SDL_PushEvent(&e);
}

DecodedImage read_screenshot_png(const std::filesystem::path& path) {
    std::ifstream file(path, std::ios::binary);
    const std::string bytes((std::istreambuf_iterator<char>(file)), {});
    DecodedImage image;
    check(decode_png_rgba(reinterpret_cast<const uint8_t*>(bytes.data()), bytes.size(), image), "saved file decodes as PNG");
    return image;
}

void test_screenshot_hotkeys() {
    namespace fs = std::filesystem;
    const auto root = fs::temp_directory_path() / ("ants_screenshots_" + std::to_string(SDL_GetPerformanceCounter()));
    const auto pictures = root / "Pictures" / "Ants & Uncles";
    const auto downloads = root / "Downloads";
    const auto pref = root / "prefs";
    fs::create_directories(pref);
    std::tm local{};
    local.tm_year = 126;
    local.tm_mday = 2;
    local.tm_hour = 3;
    local.tm_min = 4;
    local.tm_sec = 5;
    const DecodedImage frame{1, 2, {255, 0, 0, 255, 0, 0, 255, 255}};
    const std::string stem = "Ants-20260102-030405";
    std::ofstream(root / "Pictures") << "blocked";
    check(has(save_live_screenshot(frame, local, root, pref), "prefs/") &&
          fs::exists(pref / (stem + ".png")), "blocked Pictures and Downloads use preferences");
    fs::create_directory(downloads);
    check(has(save_live_screenshot(frame, local, root, pref), "Downloads") &&
          fs::exists(downloads / (stem + ".png")), "blocked Pictures uses Downloads");
    fs::remove(root / "Pictures");
    const auto custom = root / "custom" / fs::u8path(u8"Caf\u00e9 shots");
    check(save_live_screenshot(frame, local, root, pref, custom) ==
              "Screenshot saved to " + (custom / (stem + ".png")).generic_u8string() &&
          fs::exists(custom / (stem + ".png")) && !fs::exists(pictures), "custom folder created first");
    const auto blocked = root / "file";
    std::ofstream(blocked) << "blocked";
    check(save_live_screenshot(frame, local, root, pref, blocked) ==
              "Screenshot saved to Pictures/Ants & Uncles/" + stem + ".png", "blocked custom folder falls back to Pictures");
    fs::remove_all(pictures);
    for (const char* suffix : {".png", "-2.png", "-3.png"}) {
        const auto name = stem + suffix;
        check(save_live_screenshot(frame, local, root, pref) ==
                  "Screenshot saved to Pictures/Ants & Uncles/" + name,
              "toast names the deduplicated file");
        const auto image = read_screenshot_png(pictures / name);
        check(image.width == 1 && image.height == 2 && image.rgba == frame.rgba, "top-down PNG matches source pixels");
        fs::remove(pictures / name);
        // Keep the earlier names occupied through the next save.
        std::ofstream(pictures / name) << "existing";
    }
    check(read_file(pictures / (stem + ".png")) == "existing", "same-second capture never overwrites");
    check(save_live_screenshot({}, local, root, pref) == "Screenshot failed", "failed capture reports an error");

    // Redirect only this test process. Destroying the app joins any outstanding PNG writes.
#if defined(_WIN32)
    const auto* old = _wgetenv(L"USERPROFILE");
    const std::wstring saved = old ? old : L"";
    const bool redirected = _wputenv_s(L"USERPROFILE", root.c_str()) == 0;
#else
    const auto* old = std::getenv("HOME");
    const bool had_home = old != nullptr;
    const std::string saved = old ? old : "";
    const bool redirected = setenv("HOME", root.c_str(), 1) == 0;
#endif
    check(redirected, "temporary screenshot home");
    const auto settings = root / "settings.ini";
    DecodedImage clean;
    for (const auto key : {SDLK_F12, SDLK_F8, SDLK_PRINTSCREEN}) {
        if (!redirected) break;
        const auto destination = key == SDLK_F12 ? pictures : custom;
        fs::remove_all(destination);
        if (key != SDLK_F12) {
            ConfigStore store;
            store.set_location(settings.string());
            store.load();
            gm::MenuSettings prefs;
            prefs.screenshot_dir = custom.u8string();
            prefs.write(store, gm::kScreenshotFolder);
        }
        {
            AppRig rig(Aspect::Wide16x9, 1.0f, false, settings.string(), true, true);
            check(rig.ok, "headless screenshot match");
            if (!rig.ok) break;
            auto& app = rig.app;
            check(app.menu_settings().screenshot_dir == (key == SDLK_F12 ? "" : custom.u8string()),
                  "custom screenshot folder survives a settings reload");
            check(app.game_menu_get(gm::kScreenshotCursor) == (key == SDLK_F12 ? 0 : 1),
                  "cursor defaults off and persists across restarts");
            SDL_Event event{};
            event.type = SDL_EVENT_MOUSE_MOTION;
            event.motion.x = 320;
            event.motion.y = 240;
            SDL_PushEvent(&event);
            if (key != SDLK_F12) {
                if (key == SDLK_F8) {
                    check(app.game_menu_hotkey_set(static_cast<int>(HotkeyAction::Screenshot), "Ctrl+F8") == 1,
                          "screenshot shortcut can be changed");
                }
                check(app.hotkeys().matches(HotkeyAction::Screenshot, SDLK_F8, SDL_KMOD_CTRL),
                      "rebound screenshot shortcut persists across restarts");
                push_key(SDLK_F12);
                push_key(SDLK_F8);
            }
            event = {};
            event.type = SDL_EVENT_KEY_DOWN;
            event.key.key = key;
            if (key == SDLK_F8) event.key.mod = SDL_KMOD_CTRL;
            SDL_PushEvent(&event);
            event.key.repeat = 1;
            SDL_PushEvent(&event);
            event.type = SDL_EVENT_KEY_UP;
            event.key.repeat = 0;
            SDL_PushEvent(&event);
            for (int i = 0; i < 3; ++i) app.run_frame_with_delta(0.0f);
            if (key == SDLK_PRINTSCREEN) {
                check(app.game_menu_set(gm::kScreenshotFolder, 0) && app.menu_settings().screenshot_dir.empty() &&
                      !has(read_file(settings), custom.u8string()), "Default clears the saved custom folder");
            }
            check(app.game_menu_set(gm::kScreenshotCursor, 1) &&
                  has(read_file(settings), "include_cursor_in_screenshots=on"), "cursor switch writes settings");
        }
        std::vector<fs::path> shots;
        if (fs::is_directory(destination)) {
            for (const auto& entry : fs::directory_iterator(destination)) shots.push_back(entry.path());
        }
        check(shots.size() == 1, std::string(SDL_GetKeyName(key)) + ": expected one screenshot, got " +
              std::to_string(shots.size()));
        if (shots.size() != 1) continue;
        auto image = read_screenshot_png(shots.front());
        if (key == SDLK_F12) clean = std::move(image);
        else {
            bool changed = false;
            if (image.width == kWideW && image.height == kWideH && clean.rgba.size() == image.rgba.size()) {
                for (size_t y = 220; y < 280; ++y) {
                    for (size_t x = 300; x < 360; ++x) {
                        const size_t i = (y * 960u + x) * 4u;
                        for (size_t c = 0; c < 3; ++c) changed |= image.rgba[i + c] != clean.rgba[i + c];
                    }
                }
            }
            check(changed, "the cursor changes pixels around the mouse hot spot");
        }
    }
#if defined(_WIN32)
    _wputenv_s(L"USERPROFILE", saved.c_str());
#else
    if (had_home) setenv("HOME", saved.c_str(), 1);
    else unsetenv("HOME");
#endif
    fs::remove_all(root);
}

void push_text(const char* text) {
    SDL_Event e;
    SDL_zero(e);
    e.type = SDL_EVENT_TEXT_INPUT;
    e.text.text = text;                                   // (SDL3's text is a pointer: the callers' literals outlive the event)
    SDL_PushEvent(&e);
}

void test_esc() {
    std::printf("[esc] cancel first, ask for the menu only with nothing to cancel\n");
    AppRig rig(Aspect::Wide16x9, 1.0f, false, std::string(), true, true);
    check(rig.ok, "the match is up");
    if (!rig.ok) return;
    Application& app = rig.app;
    int asked = 0;
    app.set_on_game_menu([&]() { ++asked; });
    check(app.game_menu_get(gm::kFactWhere) == 0 && app.game_menu_get(gm::kFactNeedsAnswer) == 0, "a match, and nothing needs an answer");

    press_key(app, SDLK_ESCAPE);
    check(asked == 1, "Esc with nothing selected asks for the menu");
    press_key(app, SDLK_ESCAPE, 0, true);
    check(asked == 1, "a held Esc (a repeat) does not ask again");

    app.hud().select_base(app.local_player_id());
    check(app.hud().has_selection(), "(a hill is selected)");
    press_key(app, SDLK_ESCAPE);
    check(asked == 1 && !app.hud().has_selection(), "Esc with a selection only deselects");
    press_key(app, SDLK_ESCAPE);
    check(asked == 2, "...and the next one asks");

    const std::vector<uint32_t> own = ants_of(app.sim(), 0);
    if (!own.empty()) {
        app.hud().select_ant(own[0]);
        press_key(app, SDLK_ESCAPE);
        check(asked == 2 && !app.hud().has_selection(), "an ant that is selected is deselected, not asked about");
    }

    if (!own.empty()) {                                        // a pedestal that is latched is something to cancel, even with nothing selected (a latch outlives the selection)
        app.hud().select_ant(own[0]);
        const int32_t dx = app.layout().dx();
        ViewportCamera& cam = app.renderer().camera();
        app.hud().handle_mouse_down(485 + dx, 160, SDL_BUTTON_LEFT, app.sim(), cam);
        app.hud().handle_mouse_up(485 + dx, 160, SDL_BUTTON_LEFT, app.sim(), cam);
        app.hud().clear_selection();
        check(app.hud().is_move_latched() && !app.hud().has_selection(), "(the Move pedestal is latched and nothing is selected)");
        press_key(app, SDLK_ESCAPE);
        check(asked == 2 && !app.hud().is_move_latched(), "Esc lets a latched pedestal go and asks for nothing");
        press_key(app, SDLK_ESCAPE);
        check(asked == 3, "...and the next one asks");
        asked = 2;
    }

    app.hud().open_quit_dialog();
    check(app.game_menu_get(gm::kFactNeedsAnswer) == 1, "the quit dialog needs its answer");
    press_key(app, SDLK_ESCAPE);
    check(asked == 2 && !app.hud().is_quit_dialog_open(), "Esc closes the quit dialog and asks for nothing");
    press_key(app, SDLK_ESCAPE);
    check(asked == 3, "the Esc after it asks");

    app.hud().open_quick_help();
    press_key(app, SDLK_ESCAPE);
    check(asked == 3 && !app.hud().is_quick_help_open(), "Esc closes the quick help and asks for nothing");
    press_key(app, SDLK_O, SDL_KMOD_LCTRL);
    check(asked == 4, "Ctrl+O asks for the menu too (it opened the original's options window before)");
    asked = 3;

    app.request_game_menu();
    check(asked == 4, "the request itself asks when nothing is open");
    app.force_catch_up_screen_for_test(true);
    app.request_game_menu();
    check(asked == 4 && app.game_menu_get(gm::kFactNeedsAnswer) == 1, "not over the catch-up screen of a lost link");
    app.force_catch_up_screen_for_test(false);
    app.scorecard().show(app.sim().get_world_state().match_result, 0);
    app.request_game_menu();
    check(asked == 4 && app.game_menu_get(gm::kFactWhere) == -1, "not over the results");
}

void test_values() {
    std::printf("[values] the panel and the original's options window show the same state\n");
    const std::filesystem::path file = std::filesystem::temp_directory_path() / ("ants_game_menu_" + std::to_string(static_cast<long long>(SDL_GetTicks())) + ".ini");
    {
        AppRig rig(Aspect::Wide16x9, 1.0f, false, file.string(), true, true);
        check(rig.ok, "the match is up");
        if (!rig.ok) return;
        Application& app = rig.app;
        check(app.game_menu_get(gm::kMaster) == 100 && app.game_menu_get(gm::kCantGoVolume) == 50 && app.game_menu_get(gm::kMute) == 0 && app.game_menu_get(gm::kAntHealth) == 0 && app.game_menu_get(gm::kHealthStyle) == 0, "the new settings start as they should: Master 100, Can't-Go 50, no mute, a bar on hurt ants");
        check(app.game_menu_get(gm::kMusic) == 65 && app.game_menu_get(gm::kEffects) == 100 && app.game_menu_get(gm::kScroll) == 50 && app.game_menu_get(gm::kChat) == 1, "the original's start as the original's");
        check(app.game_menu_get(gm::kFullscreen) == -1 && app.game_menu_get(gm::kPicture) == -1 && app.game_menu_get(gm::kWebResolution) == -1 && app.game_menu_get(gm::kLockMouse) == -1 && app.game_menu_get(99) == -1 && app.game_menu_get(0) == -1, "the page's rows and what is no row are not the game's");
        {   // Cant-go volume: 0..100, reaches AudioMixer, plays preview SoundID::CantGo on release when > 0, muted at 0
            std::vector<AudioMixer::SoundStart> starts;
            app.audio_mixer().set_start_log(&starts);
            check(app.audio_mixer().cant_go_volume() == 50, "AudioMixer starts with cant_go_volume 50");
            check(app.game_menu_set(gm::kCantGoVolume, 0, true) && app.game_menu_get(gm::kCantGoVolume) == 0 && app.audio_mixer().cant_go_volume() == 0 && starts.empty(),
                  "cant_go_volume=0 updates mixer and plays no preview sound");
            check(app.game_menu_set(gm::kCantGoVolume, 60, false) && app.game_menu_get(gm::kCantGoVolume) == 60 && starts.empty(),
                  "cant_go_volume drag (save=false) plays no preview yet");
            check(app.game_menu_set(gm::kCantGoVolume, 35, true) && app.game_menu_get(gm::kCantGoVolume) == 35 && app.audio_mixer().cant_go_volume() == 35 &&
                      starts.size() == 1 && starts[0].sound_id == sim::SoundID::CantGo && has(read_file(file), "cant_go_volume=35\n"),
                  "cant_go_volume release (save=true, >0) persists and plays preview SoundID::CantGo");
            app.audio_mixer().set_start_log(nullptr);
        }
        {   // Weather volume: 0..100 live drag + save persistence, independent from Sound Volume (SFX), reaches AudioMixer
            check(app.game_menu_get(gm::kWeatherVolume) == 50 && app.audio_mixer().weather_volume() == 50,
                  "AudioMixer starts with weather_volume 50");
            check(app.game_menu_set(gm::kWeatherVolume, 25, false) && app.game_menu_get(gm::kWeatherVolume) == 25 &&
                      app.audio_mixer().weather_volume() == 25 && !has(read_file(file), "weather_volume=25"),
                  "weather_volume live drag (save=false) updates mixer immediately without writing settings.ini yet");
            check(app.game_menu_set(gm::kWeatherVolume, 0, true) && app.game_menu_get(gm::kWeatherVolume) == 0 &&
                      app.audio_mixer().weather_volume() == 0 && has(read_file(file), "weather_volume=0\n"),
                  "weather_volume=0 reaches AudioMixer and persists");
            check(app.game_menu_set(gm::kWeatherVolume, 62, true) && app.game_menu_get(gm::kWeatherVolume) == 62 &&
                      app.audio_mixer().weather_volume() == 62 && has(read_file(file), "weather_volume=62\n"),
                  "weather_volume=62 reaches AudioMixer and persists");
        }
        {   // Monitor selector: enumerates fallback primary display under dummy driver, disabled with single monitor, persists monitor=0
            const std::vector<std::string> mon_choices = app.game_menu_choices(gm::kMonitor);
            check(!mon_choices.empty() && mon_choices[0].find("1:") == 0u,
                  "Monitor enumerates at least fallback primary display label under dummy driver");
            if (mon_choices.size() <= 1u) {
                check(!app.game_menu_enabled(gm::kMonitor), "Monitor selector is dimmed/disabled when only 1 display is connected");
            }
            check(app.game_menu_get(gm::kMonitor) == 0, "Monitor defaults to primary display index 0");
            check(!app.game_menu_set(gm::kMonitor, -1) && !app.game_menu_set(gm::kMonitor, static_cast<int>(mon_choices.size())),
                  "out-of-range monitor indices are refused");
        }
        {   // Display mode & Resolution: choices, Borderless dimming/lock, Windowed/Fullscreen switching and persistence
            const std::vector<std::string> res_choices = app.game_menu_choices(gm::kResolution);
            check(res_choices.size() >= 3, "Resolution enumerates choices (at least fallback presets in dummy driver)");
            check(app.game_menu_set(gm::kDisplayMode, static_cast<int>(gm::DisplayMode::Borderless)) && !app.game_menu_enabled(gm::kResolution) && !app.game_menu_set(gm::kResolution, 0),
                  "Resolution is disabled and refuses changes in Borderless mode");
            check(app.game_menu_set(gm::kDisplayMode, static_cast<int>(gm::DisplayMode::Windowed)) && app.game_menu_enabled(gm::kResolution) &&
                      has(read_file(file), "display_mode=windowed\n") && has(read_file(file), "fullscreen=off\n"),
                  "Display mode Windowed enables Resolution and persists display_mode=windowed + fullscreen=off");
            check(app.game_menu_set(gm::kResolution, 1) && app.game_menu_get(gm::kResolution) == 1 && has(read_file(file), "resolution="),
                  "Resolution selection succeeds in Windowed mode and persists resolution=WxH");
            check(!app.game_menu_set(gm::kDisplayMode, 3) && !app.game_menu_set(gm::kDisplayMode, -1), "out-of-range display_mode values are refused");
        }

        check(app.game_menu_set(gm::kMaster, 41) && app.game_menu_get(gm::kMaster) == 41, "Master volume is taken");
        check(app.game_menu_set(gm::kMaster, 400) && app.game_menu_get(gm::kMaster) == 100 && app.game_menu_set(gm::kMaster, -4) && app.game_menu_get(gm::kMaster) == 0, "...and held to 0 .. 100");
        check(std::abs(app.audio_mixer().output_gain() - 0.0f) < 1e-6f, "(Master 0 is silence in the mixer)");
        check(app.game_menu_set(gm::kMaster, 77, false) && app.game_menu_get(gm::kMaster) == 77 && !has(read_file(file), "master=77"), "a Master that is dragged is heard at once and not written yet");
        app.game_menu_set(gm::kMaster, 41);
        check(has(read_file(file), "master=41\n"), "...and the release writes it");
        check(std::abs(app.audio_mixer().output_gain() - app.menu_settings().gain()) < 1e-6f && app.audio_mixer().output_gain() > 0.4f, "Master volume reaches the mixer");
        check(app.game_menu_set(gm::kMute, 1) && app.audio_mixer().output_gain() == 0.0f, "Mute silences the mixer");
        check(app.game_menu_set(gm::kMute, 0) && std::abs(app.audio_mixer().output_gain() - app.menu_settings().gain()) < 1e-6f, "...and Off gives Master back");
        check(app.game_menu_set(gm::kMute, 1) && app.game_menu_get(gm::kMute) == 1 && app.game_menu_get(gm::kMaster) == 41, "Mute is on and Master stays where it was");
        check(app.game_menu_get(gm::kMusic) == 65 && app.game_menu_get(gm::kEffects) == 100, "...and so do the original's two volumes");
        check(app.game_menu_set(gm::kScroll, 500) && app.game_menu_get(gm::kScroll) == 99 && app.game_menu_set(gm::kScroll, -3) && app.game_menu_get(gm::kScroll) == 0, "the scroll speed is held to 0 .. 99, as the original's slider is");
        check(app.game_menu_set(gm::kMusic, 100) && app.game_menu_set(gm::kEffects, 100) && app.hud().get_music_volume() == 100 && app.hud().get_sound_volume() == 100, "Music and Effects reach 100");
        check(app.game_menu_set(gm::kMusic, 30) && app.game_menu_set(gm::kEffects, 77) && app.game_menu_set(gm::kScroll, 12), "the original's sliders are taken");
        check(app.hud().get_music_volume() == 30 && app.hud().get_sound_volume() == 77 && app.hud().get_scroll_speed() == 12, "in the options state that the original's window reads");
        check(app.game_menu_set(gm::kChat, 0) && !app.hud().is_chat_enabled(), "the chat switch too");
        check(app.game_menu_set(gm::kAntHealth, 2) && app.hud().ant_health().when == health::When::Off && app.game_menu_get(gm::kAntHealth) == 2, "the ant health marks go off");
        check(app.game_menu_set(gm::kHealthStyle, 1) && app.hud().ant_health().style == health::Style::Number && app.game_menu_get(gm::kHealthStyle) == 1, "...and their look is a number");
        check(!app.game_menu_set(gm::kAntHealth, 3) && !app.game_menu_set(gm::kAntHealth, -1) && !app.game_menu_set(gm::kHealthStyle, 2) && app.game_menu_get(gm::kAntHealth) == 2 && app.game_menu_get(gm::kHealthStyle) == 1,
              "a word that the row does not have is refused, and nothing changes");
        check(has(read_file(file), "ant_health=off\n") && has(read_file(file), "ant_health_style=number\n"), "both are written at once");
        check(app.game_menu_get(gm::kGraphicsQuality) == gm::kDefaultGraphicsQuality &&
                  app.renderer().graphics_quality_3d() == static_cast<render3d::GraphicsQuality>(gm::kDefaultGraphicsQuality),
              "Graphics quality starts at platform default and reaches the renderer");
        check(app.game_menu_set(gm::kGraphicsQuality, 0) && app.game_menu_get(gm::kGraphicsQuality) == 0 &&
                  app.renderer().graphics_quality_3d() == render3d::GraphicsQuality::Low && has(read_file(file), "graphics_quality=low\n"),
              "Graphics quality Low updates the renderer and is written");
        check(!app.game_menu_set(gm::kGraphicsQuality, -1) && !app.game_menu_set(gm::kGraphicsQuality, 4) && app.game_menu_get(gm::kGraphicsQuality) == 0,
              "out-of-range Graphics quality values are refused");
        check(app.game_menu_set(gm::kGraphicsQuality, 3) && app.game_menu_get(gm::kGraphicsQuality) == 3 &&
                  app.renderer().graphics_quality_3d() == render3d::GraphicsQuality::Low && has(read_file(file), "video_custom=1\n"),
              "Custom keeps the base tier");
        for (const int id : {gm::kVisualStyle, gm::kShadows, gm::kTerrainDetail, gm::kLighting,
                             gm::kParticles, gm::kAntSheen, gm::kResolutionScale}) {
            const int hi = gm::find_row(id)->max;
            check(app.game_menu_set(gm::kGraphicsQuality, 2) && app.game_menu_get(id) == hi &&
                  app.game_menu_set(id, 0) && app.game_menu_get(id) == 0 && app.game_menu_get(gm::kGraphicsQuality) == 3 &&
                  !app.game_menu_set(id, hi + 1), "High restores every control and editing any control selects Custom");
        }
        check(app.renderer().video_controls().scaled(1920) == 960, "50 percent scene resolution");
        check(app.game_menu_set(gm::kGraphicsQuality, 1) && app.renderer().graphics_quality_3d() == render3d::GraphicsQuality::Medium && has(read_file(file), "graphics_quality=medium\n"),
              "Graphics quality Medium updates the renderer and is written");
        check(app.renderer().video_controls().scaled(1920) == 1440, "75 percent scene resolution");
        check(app.game_menu_set(gm::kGraphicsQuality, 0), "(Low again, for reload verification)");
        check(app.game_menu_set(gm::kVisualStyle, 1) && app.game_menu_set(gm::kResolutionScale, 2) &&
              app.game_menu_set(gm::kAntSheen, 1) && app.game_menu_set(gm::kTerrainDetail, 2) &&
              app.game_menu_set(gm::kParticles, 1) && app.game_menu_set(gm::kLighting, 2), "mix settings over Low");
        check(app.game_menu_get(gm::kShadows) == 0 && !app.renderer().shadows_3d(), "Low disables dynamic shadows");
        check(app.game_menu_set(gm::kShadows, 0) && app.game_menu_get(gm::kShadows) == 0 && !app.menu_settings().video.shadows && !app.renderer().shadows_3d() && has(read_file(file), "shadows=off\n"),
              "Shadows Off updates the renderer and is written");
        check(!app.game_menu_set(gm::kShadows, -1) && !app.game_menu_set(gm::kShadows, 3) && app.game_menu_get(gm::kShadows) == 0,
              "out-of-range Shadows values are refused");
        check(app.game_menu_set(gm::kShadows, 1) && app.renderer().shadows_3d() && has(read_file(file), "shadows=low\n"),
              "Shadows On updates the renderer and is written");
        check(app.game_menu_set(gm::kShadows, 0), "(Off again, for reload verification)");
        check(app.game_menu_get(gm::kShowPing) == 0 && !app.menu_settings().show_ping, "Show ping starts Off");
        check(app.game_menu_set(gm::kShowPing, 1) && app.game_menu_get(gm::kShowPing) == 1 && app.menu_settings().show_ping && has(read_file(file), "show_ping=on\n"), "...goes on, and that is written");
        check(!app.game_menu_set(gm::kShowPing, 2) && !app.game_menu_set(gm::kShowPing, -1) && app.game_menu_get(gm::kShowPing) == 1, "a word that the row does not have is refused");
        check(app.game_menu_set(gm::kShowPing, 0) && app.game_menu_get(gm::kShowPing) == 0 && has(read_file(file), "show_ping=off\n"), "...and Off is written");
        check(app.game_menu_set(gm::kShowPing, 1), "(On again, for the file)");
        check(app.game_menu_get(gm::kHealthChanges) == 1 && app.menu_settings().health_changes, "the damage and heal numbers start On");
        check(app.game_menu_set(gm::kHealthChanges, 0) && app.game_menu_get(gm::kHealthChanges) == 0 && !app.menu_settings().health_changes && has(read_file(file), "health_changes=off\n"), "...go off, and that is written");
        check(!app.game_menu_set(gm::kHealthChanges, 2) && !app.game_menu_set(gm::kHealthChanges, -1) && app.game_menu_get(gm::kHealthChanges) == 0, "a word that the row does not have is refused");
        check(app.hud().ant_health().when == health::When::Off && app.game_menu_get(gm::kAntHealth) == 2, "the health marks are their own setting: the numbers do not touch them");
        check(!app.game_menu_set(gm::kFullscreen, 1) && !app.game_menu_set(gm::kVersion, 1) && !app.game_menu_set(77, 1), "what is not the game's is refused");
        check(app.game_menu_get(gm::kShowFps) == 0 && !app.menu_settings().show_fps, "Show FPS starts Off");
        check(app.game_menu_set(gm::kShowFps, 1) && app.game_menu_get(gm::kShowFps) == 1 && app.menu_settings().show_fps && has(read_file(file), "show_fps=on\n"), "...goes on, and that is written");
        check(!app.game_menu_set(gm::kShowFps, 2) && !app.game_menu_set(gm::kShowFps, -1) && app.game_menu_get(gm::kShowFps) == 1, "a word that the row does not have is refused");
        check(app.game_menu_set(gm::kShowFps, 0) && app.game_menu_get(gm::kShowFps) == 0 && has(read_file(file), "show_fps=off\n"), "...and Off is written");
        check(app.game_menu_set(gm::kShowFps, 1), "(On again, for the file)");
        {   // Match chat filter: live HUD filtering, News Flash retention, history restoration, and persistence
            check(app.game_menu_get(gm::kChatFilter) == 0 && app.hud().chat_filter() == gm::ChatFilter::All,
                  "Match chat filter starts on All chat");
            app.hud().add_chat_entry("Red", "Public taunt", false, 2);
            app.hud().add_chat_entry("Blue", "Team flank now", true, 1);
            app.hud().add_news_flash(5000u, "Blue captured food!");
            auto has_log = [&](const std::string& needle) {
                for (const std::string& line : app.hud().get_chat_log()) {
                    if (line.find(needle) != std::string::npos) return true;
                }
                return false;
            };
            check(has_log("Public taunt") && has_log("Team flank now") && has_log("Blue captured food!"),
                  "All chat mode displays All chat, Team chat, and News Flashes");
            check(app.game_menu_set(gm::kChatFilter, 1) && app.game_menu_get(gm::kChatFilter) == 1 &&
                      app.hud().chat_filter() == gm::ChatFilter::TeamOnly && has(read_file(file), "chat_filter=team\n"),
                  "switching Match chat to Team only updates HUD live and writes chat_filter=team");
            check(!has_log("Public taunt") && has_log("Team flank now") && has_log("Blue captured food!"),
                  "Team only hides All chat while keeping Team chat and News Flashes visible");
            check(!app.game_menu_set(gm::kChatFilter, -1) && !app.game_menu_set(gm::kChatFilter, 2) &&
                      app.game_menu_get(gm::kChatFilter) == 1,
                  "out-of-range Match chat values are refused");
            const std::string transcript = app.hud().chat_transcript("test");
            check(has(transcript, "Public taunt") && has(transcript, "Team flank now") && has(transcript, "Blue captured food!"),
                  "chat_transcript retains full match history even while Team only filter is active");
            check(app.game_menu_set(gm::kChatFilter, 0) && app.game_menu_get(gm::kChatFilter) == 0 &&
                      app.hud().chat_filter() == gm::ChatFilter::All && has(read_file(file), "chat_filter=all\n"),
                  "switching back to All chat persists chat_filter=all");
            check(has_log("Public taunt") && has_log("Team flank now") && has_log("Blue captured food!"),
                  "switching back to All chat restores previously hidden All chat history");
            check(app.game_menu_set(gm::kChatFilter, 1), "(Team only again, for reload verification)");
        }
        {   // Attack alerts switch: live HUD reset when toggled Off + settings.ini persistence
            check(app.game_menu_get(gm::kTouchSide) == 0 && !app.game_menu_set(gm::kTouchSide, 2) &&
                  app.game_menu_set(gm::kTouchSide, 1, true) && has(read_file(file), "touch_side=1\n"),
                  "Touch side defaults right and saves left");
            check(app.game_menu_get(gm::kAttackAlerts) == 1 && app.menu_settings().attack_alerts,
                  "Attack alerts starts On");
            app.hud().set_attack_alert_clock_ms(1000u);
            app.hud().record_attack_alert(256, 256, 0u, false, AttackAlertKind::UnitDamaged);
            check(!app.hud().attack_alerts().empty(), "live alert recorded before disabling Attack alerts");
            check(app.game_menu_set(gm::kAttackAlerts, 0) && app.game_menu_get(gm::kAttackAlerts) == 0 &&
                      !app.menu_settings().attack_alerts && app.hud().attack_alerts().empty() &&
                      has(read_file(file), "attack_alerts=off\n"),
                  "switching Attack alerts Off immediately clears active alerts and writes attack_alerts=off");
            check(!app.game_menu_set(gm::kAttackAlerts, -1) && !app.game_menu_set(gm::kAttackAlerts, 2) &&
                      app.game_menu_get(gm::kAttackAlerts) == 0,
                  "out-of-range Attack alerts values are refused");
        }
        app.run_frame_with_delta(0.016f);
        press_key(app, SDLK_L, SDL_KMOD_LCTRL);
        check(app.hud().ant_health() == health::Setting{health::When::Hurt, health::Style::Number}, "(Ctrl+L turns the marks on again, with the look that was chosen)");
        app.run_frame_with_delta(0.016f);
        check(app.menu_settings().ant_health.when == health::When::Hurt && has(read_file(file), "ant_health=hurt\n"), "...and the frame after it remembers that");
        press_key(app, SDLK_L, SDL_KMOD_LCTRL);
        app.run_frame_with_delta(0.016f);
        check(app.menu_settings().ant_health.when == health::When::Off, "...and off");
        const std::string saved = read_file(file);
        check(has(saved, "master=41\n") && has(saved, "mute=on\n") && has(saved, "ant_health=off\n") && has(saved, "ant_health_style=number\n") && has(saved, "health_changes=off\n") && has(saved, "show_ping=on\n") && !has(saved, "hud_art=") && !has(saved, "hp_numbers"),
              "the file has master=41, mute=on, ant_health=off, ant_health_style=number, health_changes=off, show_ping=on, and no retired keys");
        check(has(saved, "Music Volume=30\n") && has(saved, "Sound Volume=77\n") && has(saved, "Scroll Speed=12\n") && has(saved, "Participate In Chat=0\n"), "the original's keep their own names");
    }
    {
        AppRig again(Aspect::Wide16x9, 1.0f, false, file.string(), true, true);
        check(again.ok, "the game starts again");
        if (again.ok) {
            Application& app = again.app;
            check(app.game_menu_get(gm::kMaster) == 41 && app.game_menu_get(gm::kMute) == 1 && app.game_menu_get(gm::kAntHealth) == 2 && app.game_menu_get(gm::kHealthStyle) == 1 &&
                      app.hud().ant_health() == health::Setting{health::When::Off, health::Style::Number}, "Master, Mute and the health marks come back");
            check(app.game_menu_get(gm::kHealthChanges) == 0, "...and so does the switch of the damage and heal numbers");
            check(app.game_menu_get(gm::kShowPing) == 1 && app.menu_settings().show_ping, "...and Show ping");
            check(app.game_menu_get(gm::kGraphicsQuality) == 3 && app.renderer().graphics_quality_3d() == render3d::GraphicsQuality::Low, "...and Graphics quality comes back into the renderer");
            const auto& video = app.renderer().video_controls();
            check(video.visual_style == 1 && video.terrain_detail == 2 && video.lighting == 2 &&
                  video.particles == 1 && video.ant_sheen == 1 && video.resolution_scale == 2,
                  "custom controls reach the renderer after reload");
            check(app.game_menu_get(gm::kShadows) == 0 && !app.renderer().shadows_3d(), "...and Shadows Off comes back into the renderer");
            check(app.game_menu_get(gm::kWeatherVolume) == 62 && app.audio_mixer().weather_volume() == 62, "...and Ambient sound comes back into AudioMixer");
            check(app.game_menu_get(gm::kCantGoVolume) == 35 && app.audio_mixer().cant_go_volume() == 35, "...and Ant can't-go volume comes back into AudioMixer");
            check(app.game_menu_get(gm::kChatFilter) == 1 && app.hud().chat_filter() == gm::ChatFilter::TeamOnly, "...and Match chat filter comes back into HUD");
            check(app.game_menu_get(gm::kTouchSide) == 1, "Touch side comes back left");
            check(app.game_menu_get(gm::kAttackAlerts) == 0 && !app.menu_settings().attack_alerts, "...and Attack alerts Off comes back");
            check(app.game_menu_get(gm::kDisplayMode) == static_cast<int>(gm::DisplayMode::Windowed), "...and Display mode comes back");
            check(app.game_menu_get(gm::kMusic) == 30 && app.game_menu_get(gm::kScroll) == 12, "and the original's");
        }
    }
    {   // Reloading Display mode + Resolution from settings.ini without --window-size CLI override
        const QuietStdout quiet;
        SDL_Init(SDL_INIT_VIDEO);
        ApplicationConfig cfg = base_config(Aspect::Wide16x9);
        cfg.has_window_size = false;
        cfg.settings_path = file.string();
        cfg.screenshot_path = "never_written.png";
        cfg.screenshot_frames = 1 << 30;
        Application app;
        const bool ok_res = app.init(cfg);
        check(ok_res && app.game_menu_get(gm::kDisplayMode) == static_cast<int>(gm::DisplayMode::Windowed) &&
                  app.game_menu_get(gm::kResolution) == 1 && app.menu_settings().display_mode_explicit,
              "Display mode + Resolution reload cleanly from settings.ini when --window-size is not passed");
    }
    {   // Volume 100 reload round-trip across kMaster, kMusic, kEffects, kWeatherVolume, kCantGoVolume
        const std::filesystem::path f100 = std::filesystem::temp_directory_path() / ("ants_vol100_" + std::to_string(static_cast<long long>(SDL_GetTicks())) + ".ini");
        {
            AppRig rig(Aspect::Wide16x9, 1.0f, false, f100.string(), true, true);
            check(rig.ok && rig.app.game_menu_set(gm::kMaster, 100) && rig.app.game_menu_set(gm::kMusic, 100) && rig.app.game_menu_set(gm::kEffects, 100) && rig.app.game_menu_set(gm::kWeatherVolume, 100) && rig.app.game_menu_set(gm::kCantGoVolume, 100),
                  "volume sliders save 100");
        }
        {
            AppRig again(Aspect::Wide16x9, 1.0f, false, f100.string(), true, true);
            check(again.ok && again.app.game_menu_get(gm::kMaster) == 100 && again.app.game_menu_get(gm::kMusic) == 100 && again.app.game_menu_get(gm::kEffects) == 100 && again.app.game_menu_get(gm::kWeatherVolume) == 100 && again.app.game_menu_get(gm::kCantGoVolume) == 100,
                  "all five volume sliders reload as 100 without falling back or truncating to 99");
        }
        std::error_code ig;
        std::filesystem::remove(f100, ig);
    }
    std::error_code ignored;
    std::filesystem::remove(file, ignored);
}

void test_show_ping_start() {
    std::printf("[show ping] the settings file and --show-ping\n");
    const auto start = [](Application& app, bool given, bool on, const std::string& settings) {
        const QuietStdout quiet;
        SDL_Init(SDL_INIT_VIDEO);
        ApplicationConfig cfg = base_config(Aspect::Wide16x9);
        cfg.screenshot_path = "never_written.png";
        cfg.screenshot_frames = 1 << 30;
        cfg.show_ping_given = given;
        cfg.show_ping = on;
        cfg.settings_path = settings;
        return app.init(cfg);
    };
    const std::filesystem::path file = std::filesystem::temp_directory_path() / ("ants_show_ping_" + std::to_string(static_cast<long long>(SDL_GetTicks())) + ".ini");
    {
        Application app;
        check(start(app, false, false, std::string()) && !app.menu_settings().show_ping && app.game_menu_get(gm::kShowPing) == 0, "by default the ping is not shown");
    }
    {
        Application app;
        check(start(app, true, true, std::string()) && app.menu_settings().show_ping && app.game_menu_get(gm::kShowPing) == 1, "--show-ping on: shown for this run");
    }
    {
        std::ofstream out(file);
        out << "show_ping=on\n";
    }
    {
        Application app;
        check(start(app, false, false, file.string()) && app.menu_settings().show_ping && app.game_menu_get(gm::kShowPing) == 1, "the settings file says on: shown");
    }
    {
        Application app;
        check(start(app, true, false, file.string()) && !app.menu_settings().show_ping && app.game_menu_get(gm::kShowPing) == 0, "...and --show-ping off says off for this run");
        check(read_file(file) == "show_ping=on\n", "...and the file is not changed by it");
    }
    std::error_code ignored;
    std::filesystem::remove(file, ignored);
    {   // the command line
        std::vector<std::string> args;
        std::vector<char*> st;
        const auto parse = [&](std::vector<std::string> a) {
            args = std::move(a);
            st.clear();
            for (std::string& x : args) st.push_back(x.data());
            st.push_back(nullptr);
            return Application::parse_arguments(static_cast<int>(args.size()), st.data());
        };
        ApplicationConfig c = parse({"ants"});
        check(!c.show_ping && !c.show_ping_given && c.startup_error.empty(), "the command line says nothing: the settings decide, and the default is off");
        c = parse({"ants", "--show-ping", "on"});
        check(c.show_ping && c.show_ping_given && c.startup_error.empty(), "--show-ping on");
        c = parse({"ants", "--show-ping", "off"});
        check(!c.show_ping && c.show_ping_given && c.startup_error.empty(), "--show-ping off");
        c = parse({"ants", "--show-ping", "maybe"});
        check(c.startup_error == "--show-ping needs on or off" && !c.show_ping_given, "--show-ping with another word is refused with the reason");
        c = parse({"ants", "--show-ping"});
        check(c.startup_error == "--show-ping needs on or off", "--show-ping with no word is refused");
        c = parse({"ants", "--show-ping", "on", "--show-ping", "off"});
        check(!c.show_ping && c.show_ping_given, "the last one wins");
    }
}

void test_show_fps_start() {
    std::printf("[show fps] the settings file and --show-fps\n");
    const auto start = [](Application& app, bool given, bool on, const std::string& settings) {
        const QuietStdout quiet;
        SDL_Init(SDL_INIT_VIDEO);
        ApplicationConfig cfg = base_config(Aspect::Wide16x9);
        cfg.screenshot_path = "never_written.png";
        cfg.screenshot_frames = 1 << 30;
        cfg.show_fps_given = given;
        cfg.show_fps = on;
        cfg.settings_path = settings;
        return app.init(cfg);
    };
    const std::filesystem::path file = std::filesystem::temp_directory_path() / ("ants_show_fps_" + std::to_string(static_cast<long long>(SDL_GetTicks())) + ".ini");
    {
        Application app;
        check(start(app, false, false, std::string()) && !app.menu_settings().show_fps && app.game_menu_get(gm::kShowFps) == 0, "by default the frame rate is not shown");
    }
    {
        Application app;
        check(start(app, true, true, std::string()) && app.menu_settings().show_fps && app.game_menu_get(gm::kShowFps) == 1, "--show-fps on: shown for this run");
    }
    {
        std::ofstream out(file);
        out << "show_fps=on\n";
    }
    {
        Application app;
        check(start(app, false, false, file.string()) && app.menu_settings().show_fps && app.game_menu_get(gm::kShowFps) == 1, "the settings file says on: shown");
    }
    {
        Application app;
        check(start(app, true, false, file.string()) && !app.menu_settings().show_fps && app.game_menu_get(gm::kShowFps) == 0, "...and --show-fps off says off for this run");
        check(read_file(file) == "show_fps=on\n", "...and the file is not changed by it");
    }
    std::error_code ignored;
    std::filesystem::remove(file, ignored);
    {   // the command line
        std::vector<std::string> args;
        std::vector<char*> st;
        const auto parse = [&](std::vector<std::string> a) {
            args = std::move(a);
            st.clear();
            for (std::string& x : args) st.push_back(x.data());
            st.push_back(nullptr);
            return Application::parse_arguments(static_cast<int>(args.size()), st.data());
        };
        ApplicationConfig c = parse({"ants"});
        check(!c.show_fps && !c.show_fps_given && c.startup_error.empty(), "the command line says nothing: the settings decide, and the default is off");
        c = parse({"ants", "--show-fps", "on"});
        check(c.show_fps && c.show_fps_given && c.startup_error.empty(), "--show-fps on");
        c = parse({"ants", "--show-fps", "off"});
        check(!c.show_fps && c.show_fps_given && c.startup_error.empty(), "--show-fps off");
        c = parse({"ants", "--show-fps", "maybe"});
        check(c.startup_error == "--show-fps needs on or off" && !c.show_fps_given, "--show-fps with another word is refused with the reason");
        c = parse({"ants", "--show-fps"});
        check(c.startup_error == "--show-fps needs on or off", "--show-fps with no word is refused");
        c = parse({"ants", "--show-fps", "on", "--show-fps", "off"});
        check(!c.show_fps && c.show_fps_given, "the last one wins");
    }
}

void test_graphics_start() {
    std::printf("[graphics] the settings file, --quality, --no-shadows and --shadows\n");
    const auto start = [](Application& app, bool q_given, int32_t q_val, bool s_given, bool s_val, const std::string& settings) {
        const QuietStdout quiet;
        SDL_Init(SDL_INIT_VIDEO);
        ApplicationConfig cfg = base_config(Aspect::Wide16x9);
        cfg.screenshot_path = "never_written.png";
        cfg.screenshot_frames = 1 << 30;
        cfg.graphics_quality_given = q_given;
        cfg.graphics_quality = q_val;
        cfg.shadows_given = s_given;
        cfg.shadows = s_val;
        cfg.settings_path = settings;
        return app.init(cfg);
    };
    const std::filesystem::path file = std::filesystem::temp_directory_path() / ("ants_graphics_" + std::to_string(static_cast<long long>(SDL_GetTicks())) + ".ini");
    {
        std::ofstream out(file);
        out << "graphics_quality=low\nshadows=off\n";
    }
    {
        Application app;
        check(start(app, false, 2, false, true, file.string()) &&
                  app.game_menu_get(gm::kGraphicsQuality) == 0 && app.renderer().graphics_quality_3d() == render3d::GraphicsQuality::Low &&
                  app.game_menu_get(gm::kShadows) == 0 && !app.renderer().shadows_3d(),
              "settings file low/off reaches menu and renderer");
    }
    {
        Application app;
        check(start(app, true, 1, true, true, file.string()) &&
                  app.game_menu_get(gm::kGraphicsQuality) == 1 && app.renderer().graphics_quality_3d() == render3d::GraphicsQuality::Medium &&
                  app.game_menu_get(gm::kShadows) == 1 && app.renderer().shadows_3d(),
              "CLI overrides apply for this run");
        check(read_file(file) == "graphics_quality=low\nshadows=off\n", "...without modifying the settings file");
    }
    std::error_code ignored;
    std::filesystem::remove(file, ignored);
    {   // the command line
        std::vector<std::string> args;
        std::vector<char*> st;
        const auto parse = [&](std::vector<std::string> a) {
            args = std::move(a);
            st.clear();
            for (std::string& x : args) st.push_back(x.data());
            st.push_back(nullptr);
            return Application::parse_arguments(static_cast<int>(args.size()), st.data());
        };
        ApplicationConfig c = parse({"ants"});
        check(c.graphics_quality == gm::kDefaultGraphicsQuality && !c.graphics_quality_given && c.shadows && !c.shadows_given && c.startup_error.empty(),
              "defaults when neither --quality nor --no-shadows is passed");
        c = parse({"ants", "--quality", "low"});
        check(c.graphics_quality == 0 && c.graphics_quality_given && c.startup_error.empty(), "--quality low");
        c = parse({"ants", "--quality", "MEDIUM"});
        check(c.graphics_quality == 1 && c.graphics_quality_given && c.startup_error.empty(), "--quality MEDIUM");
        c = parse({"ants", "--quality", "high"});
        check(c.graphics_quality == 2 && c.graphics_quality_given && c.startup_error.empty(), "--quality high");
        c = parse({"ants", "--quality", "ultra"});
        check(c.graphics_quality == 3 && c.graphics_quality_given && c.startup_error.empty(), "--quality ultra");
        c = parse({"ants", "--quality", "extreme"});
        check(c.startup_error == "--quality needs low, medium, high or ultra" && !c.graphics_quality_given, "--quality with invalid value is refused");
        c = parse({"ants", "--quality"});
        check(c.startup_error == "--quality needs low, medium, high or ultra", "--quality with no value is refused");
        c = parse({"ants", "--no-shadows"});
        check(!c.shadows && c.shadows_given && c.startup_error.empty(), "--no-shadows");
        c = parse({"ants", "--no-shadows", "--shadows", "on"});
        check(c.shadows && c.shadows_given && c.startup_error.empty(), "--shadows on overrides --no-shadows");
        c = parse({"ants", "--shadows", "maybe"});
        check(c.startup_error == "--shadows needs on or off" && !c.shadows_given, "--shadows with invalid value is refused");
        c = parse({"ants", "--no-zoom"});
        check(!c.zoom_enabled && c.zoom_enabled_given && c.startup_error.empty(), "--no-zoom");
        c = parse({"ants", "--no-zoom", "--zoom-enabled", "on"});
        check(c.zoom_enabled && c.zoom_enabled_given && c.startup_error.empty(), "--zoom-enabled on overrides --no-zoom");
        c = parse({"ants", "--zoom-enabled", "maybe"});
        check(c.startup_error == "--zoom-enabled needs on or off" && !c.zoom_enabled_given, "--zoom-enabled with invalid value is refused");
        c = parse({"ants", "--display-mode", "windowed"});
        check(c.display_mode == gm::DisplayMode::Windowed && c.display_mode_given && !c.fullscreen && c.fullscreen_given && c.startup_error.empty(), "--display-mode windowed");
        c = parse({"ants", "--display-mode", "borderless"});
        check(c.display_mode == gm::DisplayMode::Borderless && c.display_mode_given && c.fullscreen && c.fullscreen_given && c.startup_error.empty(), "--display-mode borderless");
        c = parse({"ants", "--display-mode", "FULLSCREEN"});
        check(c.display_mode == gm::DisplayMode::Fullscreen && c.display_mode_given && c.fullscreen && c.fullscreen_given && c.startup_error.empty(), "--display-mode FULLSCREEN");
        c = parse({"ants", "--borderless"});
        check(c.display_mode == gm::DisplayMode::Borderless && c.display_mode_given && c.fullscreen && c.startup_error.empty(), "--borderless");
        c = parse({"ants", "--display-mode", "cinema"});
        check(c.startup_error == "--display-mode needs windowed, borderless or fullscreen" && !c.display_mode_given, "--display-mode invalid value refused");
        c = parse({"ants", "--display-mode"});
        check(c.startup_error == "--display-mode needs windowed, borderless or fullscreen", "--display-mode missing value refused");
    }
}

void test_input() {
    std::printf("[input] the game takes nothing while the panel is up\n");
    AppRig rig(Aspect::Wide16x9, 1.0f, false, std::string(), true, true);
    check(rig.ok, "the match is up");
    if (!rig.ok) return;
    Application& app = rig.app;
    push_text("a");
    app.run_frame_with_delta(0.016f);
    check(app.hud().get_chat_input() == "a", "(a typed letter is the chat line's)");
    app.web_chat_do(0, 0);
    // the map scrolls when the pointer is at the left edge of the screen (the control of the check below)
    const auto edge = [&]() {
        app.renderer().camera().set_origin(450.0, 500.0, app.sim().grid().width(), app.sim().grid().height());
        SDL_MouseMotionEvent m{};
        m.type = SDL_EVENT_MOUSE_MOTION;
        m.x = 0;
        m.y = static_cast<float>(app.layout().view().y + app.layout().view().h / 2);
        app.handle_mouse_motion(m);
        const float before = app.renderer().camera().x;
        for (int i = 0; i < 10; ++i) app.run_frame_with_delta(0.05f);
        return app.renderer().camera().x - before;
    };
    check(edge() < 0.0f, "(the map scrolls left with the pointer on the left edge)");

    const LayoutRect view = app.layout().view();
    app.hud().handle_mouse_down(view.x + 100, view.y + 100, SDL_BUTTON_LEFT, app.sim(), app.renderer().camera());
    check(app.hud().is_dragging(), "(a rubber band is begun with the left button)");
    app.game_menu_set_open(true);
    check(app.game_menu_is_open(), "the panel is up");
    check(!app.hud().is_dragging(), "what the button began before it is let go, without its act");
    push_text("b");
    push_key(SDLK_B);
    push_key(SDLK_ESCAPE);
    push_key(SDLK_L);
    app.run_frame_with_delta(0.016f);
    check(app.hud().get_chat_input().empty(), "no letter reaches the chat line");
    check(app.hud().ant_health() == health::Setting{} && app.game_menu_get(gm::kAntHealth) == 0, "and no hotkey (the marks are as they were)");
    const health::Setting had_marks = app.hud().ant_health();
    push_key(SDLK_L);
    SDL_Event ctrl_l;
    SDL_zero(ctrl_l);
    ctrl_l.type = SDL_EVENT_KEY_DOWN;
    ctrl_l.key.key = SDLK_L;
    ctrl_l.key.mod = SDL_KMOD_LCTRL;
    SDL_PushEvent(&ctrl_l);
    app.run_frame_with_delta(0.016f);
    check(app.hud().ant_health() == had_marks, "Ctrl+L does not turn the marks");

    check(edge() == 0.0f, "the map does not scroll at the edge while the panel is up");
    {   // Pointer motion queued while the panel is up is swallowed by game_menu_takes (stops hover leakage behind web #game-menu)
        const int32_t before_mx = app.mouse_screen_x();
        const int32_t before_my = app.mouse_screen_y();
        SDL_Event mv;
        SDL_zero(mv);
        mv.type = SDL_EVENT_MOUSE_MOTION;
        mv.motion.x = static_cast<float>(before_mx + 47);
        mv.motion.y = static_cast<float>(before_my + 31);
        SDL_PushEvent(&mv);
        app.run_frame_with_delta(0.016f);
        check(app.mouse_screen_x() == before_mx && app.mouse_screen_y() == before_my,
              "queued SDL_EVENT_MOUSE_MOTION is swallowed while the panel is up");
    }
    const auto finger = [&](uint32_t type) {
        SDL_Event e;
        SDL_zero(e);
        e.type = type;
        e.tfinger.type = static_cast<SDL_EventType>(type);
        e.tfinger.timestamp = SDL_GetTicksNS();
        e.tfinger.touchID = 7;
        e.tfinger.fingerID = 1;
        e.tfinger.x = 0.5f;
        e.tfinger.y = 0.5f;
        SDL_PushEvent(&e);
        app.run_frame_with_delta(0.016f);
    };
    finger(SDL_EVENT_FINGER_DOWN);
    check(app.touch().fingers() == 0, "a finger that goes down on the panel is not the game's");
    finger(SDL_EVENT_FINGER_UP);

    app.game_menu_set_open(false);
    check(app.game_menu_is_open(), "closing waits for the events that are queued");
    push_text("c");
    push_key(SDLK_C);
    app.run_frame_with_delta(0.016f);
    check(!app.game_menu_is_open() && app.hud().get_chat_input().empty(), "the key that closed the panel and the ones with it are still the panel's");
    push_text("d");
    app.run_frame_with_delta(0.016f);
    check(app.hud().get_chat_input() == "d", "the next frame's text is the game's again");
    check(edge() < 0.0f, "and the map scrolls at the edge again");
    finger(SDL_EVENT_FINGER_DOWN);
    check(app.touch().fingers() == 1, "(the control: a finger is the game's again)");
    finger(SDL_EVENT_FINGER_UP);

    // a finger that went down on the map before the panel opened is ended when it opens: its lift is not fed while the panel is up, and the next finger must not meet a model that still holds it
    finger(SDL_EVENT_FINGER_DOWN);
    check(app.touch().fingers() == 1, "(a finger is down on the map)");
    app.game_menu_set_open(true);
    app.run_frame_with_delta(0.016f);
    check(app.touch().fingers() == 0, "the panel opens: that finger is ended, not left held");
    finger(SDL_EVENT_FINGER_UP);
    app.game_menu_set_open(false);
    app.run_frame_with_delta(0.016f);
    finger(SDL_EVENT_FINGER_DOWN);
    check(app.touch().fingers() == 1, "closed again: the next finger is the game's and is the only one");
    finger(SDL_EVENT_FINGER_UP);

    // the wheel is the panel's too (it zooms the map otherwise)
    SDL_MouseMotionEvent over{};
    over.type = SDL_EVENT_MOUSE_MOTION;
    over.x = static_cast<float>(view.x + 100);
    over.y = static_cast<float>(view.y + 100);
    app.handle_mouse_motion(over);
    app.run_frame_with_delta(0.016f);
    const auto wheel = [&]() {
        SDL_Event e;
        SDL_zero(e);
        e.type = SDL_EVENT_MOUSE_WHEEL;
        e.wheel.y = 1;
        SDL_PushEvent(&e);
        const float before = app.zoom();
        app.run_frame_with_delta(0.016f);
        return app.zoom() != before;
    };
    check(wheel(), "(the control: the wheel zooms the map)");
    app.game_menu_set_open(true);
    check(!wheel(), "the wheel does not reach the map while the panel is up");
    app.game_menu_set_open(false);
    app.run_frame_with_delta(0.016f);
}

void test_countdown_settings() {
    std::printf("[countdown] Settings menu opens during pre-game countdown and survives live match start\n");
    const QuietStdout quiet;
    SDL_Init(SDL_INIT_VIDEO);
    ApplicationConfig cfg = base_config(Aspect::Wide16x9);
    cfg.start_in_map_select = true;
    cfg.play_at_once = true;
    cfg.start_card_seconds = 2u;
    cfg.screenshot_path = "never_written.png";
    cfg.screenshot_frames = 1 << 30;
    Application app;
    const bool ok = app.init(cfg);
    check(ok, "countdown match initialized");
    if (!ok) return;

    check(app.hud().is_match_countdown_active() && app.sim().current_tick() == 0u,
          "match starts in pre-game countdown at tick 0");
    check(app.game_menu_get(gm::kFactWhere) == 0 && app.game_menu_get(gm::kFactNeedsAnswer) == 0,
          "countdown does not block Settings (kFactWhere == 0, kFactNeedsAnswer == 0)");

    auto close_panel = [&]() {
        push_key(SDLK_ESCAPE);
        app.run_frame_with_delta(0.0f);
    };

    // 1. Esc opens Settings during countdown; repeat Esc when closed does not
    press_key(app, SDLK_ESCAPE, 0, true);
    check(!app.game_menu_is_open(), "held/repeat Esc does not open Settings during countdown");
    press_key(app, SDLK_ESCAPE);
    check(app.game_menu_is_open() && app.hud().is_match_countdown_active(),
          "Esc opens Settings panel during countdown");
    close_panel();
    check(!app.game_menu_is_open(), "Esc closes Settings panel during countdown");

    // 2. Ctrl+O opens Settings during countdown; repeat Ctrl+O does not
    press_key(app, SDLK_O, SDL_KMOD_LCTRL, true);
    check(!app.game_menu_is_open(), "held/repeat Ctrl+O does not open Settings during countdown");
    press_key(app, SDLK_O, SDL_KMOD_LCTRL);
    check(app.game_menu_is_open(), "Ctrl+O opens Settings panel during countdown");
    close_panel();
    check(!app.game_menu_is_open(), "Settings closed after Ctrl+O");

    // 3. 2D Options button click opens Settings; press + drag-off cancels
    {
        const UIButton opt = app.hud().options_button();
        check(opt.w > 0 && opt.h > 0, "2D Options button has valid rect during countdown");
        app.hud().handle_mouse_down(opt.x + opt.w / 2, opt.y + opt.h / 2, SDL_BUTTON_LEFT, app.sim(), app.renderer().camera());
        app.hud().handle_mouse_up(opt.x - 40, opt.y + opt.h + 40, SDL_BUTTON_LEFT, app.sim(), app.renderer().camera());
        check(!app.game_menu_is_open(), "2D Options drag-off cancels without opening Settings");

        app.hud().handle_mouse_down(opt.x + opt.w / 2, opt.y + opt.h / 2, SDL_BUTTON_LEFT, app.sim(), app.renderer().camera());
        app.hud().handle_mouse_up(opt.x + opt.w / 2, opt.y + opt.h / 2, SDL_BUTTON_LEFT, app.sim(), app.renderer().camera());
        check(app.game_menu_is_open(), "2D Options click opens Settings during countdown");
        close_panel();
        check(!app.game_menu_is_open(), "Settings closed after 2D Options click");
    }

    // 4. 3D HUD mode: Gear button click & drag-off cancel, plus 3D chat Esc closes chat first before next Esc opens Settings
    {
        app.hud().set_modern_3d_hud(true);
        const UIButton gear = app.hud().options_button();
        check(gear.w > 0 && gear.h > 0, "3D Gear button has valid rect during countdown");

        app.hud().handle_mouse_down(gear.x + gear.w / 2, gear.y + gear.h / 2, SDL_BUTTON_LEFT, app.sim(), app.renderer().camera());
        app.hud().handle_mouse_up(gear.x - 50, gear.y + gear.h + 50, SDL_BUTTON_LEFT, app.sim(), app.renderer().camera());
        check(!app.game_menu_is_open(), "3D Gear drag-off cancels without opening Settings");

        app.hud().handle_mouse_down(gear.x + gear.w / 2, gear.y + gear.h / 2, SDL_BUTTON_LEFT, app.sim(), app.renderer().camera());
        app.hud().handle_mouse_up(gear.x + gear.w / 2, gear.y + gear.h / 2, SDL_BUTTON_LEFT, app.sim(), app.renderer().camera());
        check(app.game_menu_is_open(), "3D Gear click opens Settings during countdown");
        close_panel();
        check(!app.game_menu_is_open(), "Settings closed after 3D Gear click");

        // Re-enable 3D HUD (run_frame_with_delta resets modern_3d_hud under dummy 2D renderer)
        app.hud().set_modern_3d_hud(true);
        press_key(app, SDLK_RETURN);
        check(app.hud().chat_takes_text(), "Enter opens 3D chat input during countdown");
        app.hud().handle_text_input("glhf");
        check(app.hud().get_chat_input() == "glhf", "3D chat receives text during countdown");
        press_key(app, SDLK_ESCAPE);
        check(!app.game_menu_is_open() && !app.hud().chat_takes_text() && app.hud().get_chat_input().empty(),
              "first Esc closes 3D chat input without opening Settings");
        press_key(app, SDLK_ESCAPE);
        check(app.game_menu_is_open(), "second Esc opens Settings after 3D chat closed");
        close_panel();
        check(!app.game_menu_is_open(), "Settings closed after 3D chat Esc sequence");
        app.hud().set_modern_3d_hud(false);
    }

    // 5. Quit dialog still blocks Settings (kFactNeedsAnswer == 1) and closes open Settings
    {
        app.hud().open_quit_dialog();
        check(app.hud().is_quit_dialog_open() && app.game_menu_get(gm::kFactNeedsAnswer) == 1,
              "Quit dialog during countdown sets kFactNeedsAnswer == 1");
        app.request_game_menu();
        check(!app.game_menu_is_open(), "Settings cannot open while Quit dialog is active during countdown");
        app.hud().close_quit_dialog();
        check(!app.hud().is_quit_dialog_open() && app.game_menu_get(gm::kFactNeedsAnswer) == 0,
              "closing Quit dialog restores kFactNeedsAnswer == 0 during countdown");

        press_key(app, SDLK_ESCAPE);
        check(app.game_menu_is_open(), "Settings opens again after Quit dialog closes");
        app.hud().open_quit_dialog();
        app.run_frame_with_delta(0.0f);
        app.run_frame_with_delta(0.0f);
        check(!app.game_menu_is_open(), "opening Quit dialog during countdown auto-closes open Settings");
        app.hud().close_quit_dialog();
    }

    // 6. Countdown ticks cleanly to live match (sim().current_tick() >= 1) while Settings stays open
    {
        press_key(app, SDLK_O, SDL_KMOD_LCTRL);
        check(app.game_menu_is_open() && app.hud().is_match_countdown_active(),
              "Settings open while countdown is still running");
        for (int i = 0; i < 60 && app.sim().current_tick() == 0u; ++i) {
            app.run_frame_with_delta(0.05f);
        }
        check(!app.hud().is_match_countdown_active(),
              "countdown finishes and dismisses cleanly while Settings is open");
        check(app.sim().current_tick() >= 1u,
              "simulation ticks cleanly into live match (current_tick >= 1) while Settings stays open");
        check(app.game_menu_is_open(),
              "Settings panel remains open across countdown -> live match transition");
    }
}

void test_native_resolution_marking() {
    std::printf("[native res] (Native) resolution dropdown marking, monitor switch refresh, and clean settings.ini persistence\n");
    const std::filesystem::path file = std::filesystem::temp_directory_path() / ("ants_native_res_" + std::to_string(static_cast<long long>(SDL_GetTicks())) + ".ini");
    {
        AppRig rig(Aspect::Wide16x9, 1.0f, false, file.string(), true, true);
        check(rig.ok, "native res: app initialized");
        if (!rig.ok) return;
        Application& app = rig.app;

        // 1. Under SDL_VIDEO_DRIVER=dummy with no probe, fallback presets cover all 18 standard/ultrawide modes and are NOT falsely tagged (Native)
        {
            const std::vector<std::string> dummy_choices = app.game_menu_choices(gm::kResolution);
            bool any_native = false;
            bool has_5120 = false, has_4k = false, has_3440 = false, has_1440p = false, has_1366 = false, has_1280x1024 = false;
            for (const std::string& c : dummy_choices) {
                if (has(c, "(Native)")) any_native = true;
                if (c == "5120 x 1440") has_5120 = true;
                if (c == "3840 x 2160") has_4k = true;
                if (c == "3440 x 1440") has_3440 = true;
                if (c == "2560 x 1440") has_1440p = true;
                if (c == "1366 x 768") has_1366 = true;
                if (c == "1280 x 1024") has_1280x1024 = true;
            }
            check(dummy_choices.size() >= 18 && !any_native && has_5120 && has_4k && has_3440 && has_1440p && has_1366 && has_1280x1024,
                  "dummy driver fallback presets include expanded standard/ultrawide modes and do not falsely mark (Native)");
        }

        // 2. Multi-monitor probe: Retina (1512x982), QHD external (2560x1440), and unknown-desktop monitor (0x0)
        Application::DisplayModeProbe probe;
        probe.monitors.push_back(Application::DisplayModeProbe::MonitorInfo{
            0, "Built-in Retina", SDL_Rect{0, 0, 1512, 982}, 1512, 982, 120,
            {{1512, 982}, {1280, 720}, {1024, 768}}
        });
        probe.monitors.push_back(Application::DisplayModeProbe::MonitorInfo{
            1, "External QHD", SDL_Rect{1512, 0, 2560, 1440}, 2560, 1440, 144,
            {{3840, 2160}, {2560, 1440}, {1920, 1080}, {1280, 720}}
        });
        probe.monitors.push_back(Application::DisplayModeProbe::MonitorInfo{
            2, "Unknown Mode", SDL_Rect{4072, 0, 0, 0}, 0, 0, 60, {}
        });
        app.set_display_probe_for_test(probe);

        // Monitor 0: 1512 x 982 (Native) is marked; others are unmarked; Borderless points to native
        const std::vector<std::string> mon0_choices = app.game_menu_choices(gm::kResolution);
        int mon0_native_idx = -1;
        int mon0_native_count = 0;
        for (size_t i = 0; i < mon0_choices.size(); ++i) {
            if (has(mon0_choices[i], "(Native)")) {
                ++mon0_native_count;
                mon0_native_idx = static_cast<int>(i);
            }
        }
        check(mon0_native_count == 1 && mon0_native_idx >= 0 && mon0_choices[static_cast<size_t>(mon0_native_idx)] == "1512 x 982 (Native)",
              "Monitor 0 marks only 1512 x 982 (Native)");
        check(app.game_menu_set(gm::kDisplayMode, static_cast<int>(gm::DisplayMode::Borderless)) &&
                  app.game_menu_get(gm::kResolution) == mon0_native_idx,
              "Borderless mode selects Monitor 0's native resolution index");

        // Windowed mode: selecting the (Native) entry writes clean "1512x982" without "(Native)" to settings.ini
        check(app.game_menu_set(gm::kDisplayMode, static_cast<int>(gm::DisplayMode::Windowed)),
              "Switch to Windowed mode to select native resolution");
        check(app.game_menu_set(gm::kResolution, mon0_native_idx) &&
                  app.menu_settings().resolution == "1512x982",
              "Selecting 1512 x 982 (Native) stores clean 1512x982 in MenuSettings");
        const std::string ini_mon0 = read_file(file);
        check(has(ini_mon0, "resolution=1512x982\n") && !has(ini_mon0, "(Native)"),
              "settings.ini persists strictly resolution=1512x982 without (Native)");

        // 3. Switch to Monitor 1 -> (Native) immediately moves to 2560 x 1440 (Native)
        check(app.game_menu_set(gm::kMonitor, 1), "Switch to Monitor 1");
        const std::vector<std::string> mon1_choices = app.game_menu_choices(gm::kResolution);
        int mon1_native_idx = -1;
        int mon1_native_count = 0;
        bool has_4k_plain = false;
        bool has_1080p_plain = false;
        for (size_t i = 0; i < mon1_choices.size(); ++i) {
            if (has(mon1_choices[i], "(Native)")) {
                ++mon1_native_count;
                mon1_native_idx = static_cast<int>(i);
            }
            if (mon1_choices[i] == "3840 x 2160") has_4k_plain = true;
            if (mon1_choices[i] == "1920 x 1080") has_1080p_plain = true;
        }
        check(mon1_native_count == 1 && mon1_native_idx >= 0 && mon1_choices[static_cast<size_t>(mon1_native_idx)] == "2560 x 1440 (Native)" &&
                  has_4k_plain && has_1080p_plain,
              "Switching to Monitor 1 moves (Native) exclusively to 2560 x 1440 (Native)");
        check(app.game_menu_set(gm::kResolution, mon1_native_idx) &&
                  app.menu_settings().resolution == "2560x1440",
              "Selecting Monitor 1's (Native) stores clean 2560x1440");
        const std::string ini_mon1 = read_file(file);
        check(has(ini_mon1, "resolution=2560x1440\n") && !has(ini_mon1, "(Native)"),
              "settings.ini persists strictly resolution=2560x1440 without (Native)");

        // 4. Switch to Monitor 2 (unknown desktop mode 0x0) -> fallback presets have zero (Native) tags
        check(app.game_menu_set(gm::kMonitor, 2), "Switch to Monitor 2 (unknown desktop mode)");
        const std::vector<std::string> mon2_choices = app.game_menu_choices(gm::kResolution);
        bool mon2_any_native = false;
        for (const std::string& c : mon2_choices) {
            if (has(c, "(Native)")) mon2_any_native = true;
        }
        check(mon2_choices.size() >= 5 && !mon2_any_native,
              "Monitor with unavailable desktop mode falls back to presets without falsely tagging (Native)");

        app.set_display_probe_for_test(std::nullopt);
    }
    std::error_code ignored;
    std::filesystem::remove(file, ignored);
}

void test_acts() {
    std::printf("[acts] what the panel asks of the game\n");
    {
        AppRig rig(Aspect::Wide16x9, 1.0f, false, std::string(), true, true);
        check(rig.ok, "the match is up");
        if (!rig.ok) return;
        Application& app = rig.app;
        check(app.game_menu_get(gm::kFactLeave) == static_cast<int>(gm::leave_kind(false, false, false, app.sim().other_sides(app.local_player_id()), true)), "Leave game's kind is the model's, from the match as it is");
        check(!app.game_menu_do(2) && !app.hud().is_quick_help_open(), "removed Quick help act 2 does nothing");
        check(app.game_menu_do(gm::kActFullscreen) && app.game_menu_do(gm::kActFullscreen), "...and Fullscreen goes in and out");
        check(!app.game_menu_do(99) && !app.game_menu_do(0), "an act that does not exist does nothing");
        app.game_menu_set_open(true);
        check(app.game_menu_do(gm::kActLeave) && !app.game_menu_is_open(), "Leave game is taken");
        check(!app.is_running() || app.sim().is_match_over(), "...and is the quit dialog's Yes: the program ends, or the match ends for a forfeit");
    }
    {
        AppRig rig(Aspect::Wide16x9, 1.0f, false, std::string(), true, true);
        check(rig.ok, "the match is up (one opponent left)");
        if (!rig.ok) return;
        Application& app = rig.app;
        app.sim().drop_player(2);
        app.sim().drop_player(3);
        check(app.sim().other_sides(app.local_player_id()) == 1 && app.game_menu_get(gm::kFactLeave) == static_cast<int>(gm::LeaveKind::Forfeit), "Leave game's kind is a forfeit");
        app.game_menu_set_open(true);
        check(app.game_menu_do(gm::kActLeave) && !app.game_menu_is_open(), "Leave game is taken");
        check(app.sim().is_match_over() && app.is_running(), "...and is the quit dialog's Yes: the Quit command ends the match (the results are up), the program does not end");
    }
    {
        AppRig rig(Aspect::Wide16x9, 1.0f, false, std::string(), false, true);
        check(rig.ok, "the setup screen is up");
        if (!rig.ok) return;
        check(rig.app.game_menu_get(gm::kFactWhere) == -1 && !rig.app.game_menu_do(gm::kActLeave) && !rig.app.game_menu_do(2), "no match, no menu: nothing is done");
    }
}

}  // namespace

int main(int argc, char* argv[]) {
    const bool write = argc > 1 && std::string(argv[1]) == "--write-fixtures";
    SDL_setenv_unsafe("SDL_VIDEO_DRIVER", "dummy", 1);
    SDL_setenv_unsafe("SDL_AUDIO_DRIVER", "dummy", 1);
    test_fixtures(write);
    if (write) return 0;
    test_table();
    test_leave();
    test_settings();
    test_esc();
    test_values();
    test_native_resolution_marking();
    test_show_ping_start();
    test_show_fps_start();
    test_screenshot_hotkeys();
    test_graphics_start();
    g_failures += test_menu_panel(g_checks);
    test_input();
    test_countdown_settings();
    test_acts();
    std::printf("\ngame menu: %d checks, %d failures\n", g_checks, g_failures);
    return g_failures == 0 ? 0 : 1;
}
