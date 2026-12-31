// The desktop's drawn settings menu (include/ants_app/game_menu_panel.hpp, src/ants_app/game_menu_panel.cpp; docs/GAME_MENU.md): its size and place at every size of the picture, what each press does (a switch, a
// choice, a slider that is dragged, a button, the tabs, Leave game and its question), the keys, what a click on the dim does, the scroll of the rows, and what it draws in 2D and 3D modes.
// It is part of test_game_menu (test_game_menu.cpp calls test_menu_panel); the game side (what the Application answers) is the other cases of that file.
#include <cmath>
#include <map>

#include "wide_hud_fixtures.hpp"

#include "ants_app/build_label.hpp"
#include "ants_app/game_menu.hpp"
#include "ants_app/game_menu_panel.hpp"

namespace gm = ants::app::game_menu;

namespace {

/// A game that records what it is asked
class FakeHost : public GameMenuHost {
public:
    FakeHost() {
        values[gm::kMaster] = 100;
        values[gm::kMusic] = 65;
        values[gm::kEffects] = 100;
        values[gm::kWeatherVolume] = 50;
        values[gm::kCantGoVolume] = 50;
        values[gm::kMute] = 0;
        values[gm::kDisplayMode] = 0;
        values[gm::kMonitor] = 0;
        values[gm::kResolution] = 0;
        values[gm::kFpsLimit] = 0;
        values[gm::kAntHealth] = 0;
        values[gm::kHealthStyle] = 0;
        values[gm::kHealthChanges] = 1;
        values[gm::kShowFps] = 0;
        values[gm::kShowPing] = 0;
        values[gm::kGraphicsQuality] = gm::kDefaultGraphicsQuality;
        values[gm::kShadows] = 1;
        values[gm::kScroll] = 50;
        values[gm::kZoomEnabled] = 1;
        values[gm::kInputDevice] = 0;
        values[gm::kCursorSize] = 50;
        values[gm::kChatFilter] = 0;
        values[gm::kChat] = 1;
    }
    int get(int what) override {
        if (what == gm::kFactLeave) return leave_kind;
        const auto at = values.find(what);
        return at == values.end() ? -1 : at->second;
    }
    bool set(int id, int value, bool save) override {
        sets.push_back({id, value, save});
        values[id] = value;
        return true;
    }
    bool act(int action) override {
        acts.push_back(action);
        if (action == gm::kActFullscreen) full = !full;
        return true;
    }
    bool fullscreen() override { return full; }
    std::string version() override { return version_override.empty() ? std::string("v9.9.9") : version_override; }
    std::vector<std::string> choices(int id) override {
        if (id == gm::kResolution) return res_choices;
        if (id == gm::kMonitor) return monitor_choices;
        if (id == gm::kInputDevice) return input_device_choices;
        return {};
    }
    bool enabled(int id) override {
        if (id == gm::kResolution) return values[gm::kDisplayMode] != static_cast<int>(gm::DisplayMode::Borderless);
        if (id == gm::kMonitor) return monitor_choices.size() > 1u;
        return true;
    }

    struct Set {
        int id, value;
        bool save;
    };
    std::map<int, int> values;
    std::vector<std::string> res_choices{"3840 x 2160", "2560 x 1440", "1920 x 1080", "1600 x 900", "1440 x 900", "1366 x 768", "1280 x 720", "960 x 540"};
    std::vector<std::string> monitor_choices{"1: Primary Retina", "2: External 4K"};
    std::vector<std::string> input_device_choices{"Keyboard & Mouse", "Auto (Controller)", "Xbox Wireless Controller"};
    std::vector<std::string> aspect_choices{"Auto (Match Display)", "16:9", "16:10", "4:3"};
    std::vector<Set> sets;
    std::vector<int> acts;
    int leave_kind{static_cast<int>(gm::LeaveKind::EndsMatch)};
    bool full{false};
    std::string version_override;
};

using Part = GameMenuPanel::Part;
using Item = GameMenuPanel::Item;

const Item* find_item(const std::vector<Item>& list, Part part, int row = -1, int word = -1) {
    for (const Item& it : list) {
        if (it.part == part && (row == -1 || it.row == row) && (word < 0 || it.word == word)) return &it;
    }
    return nullptr;
}

constexpr uint8_t kLeft = 1;                                           // SDL_BUTTON_LEFT

class PanelSpy : public Spy {
public:
    struct FaceLine {
        std::string text;
        int32_t x{0};
        int32_t baseline{0};
        int32_t em{0};
        bool dialog{false};
    };

    explicit PanelSpy(const assets::AssetArchive& archive) : Spy(archive) {}

    double output_scale() const override { return output; }
    bool dialog_text_ready() const override { return dialog_face; }
    int32_t dialog_text_width(const std::string& text, int32_t em_tenths) const override {
        return static_cast<int32_t>(std::lround(static_cast<double>(text.size()) * static_cast<double>(em_tenths) * 0.055));
    }
    void draw_dialog_text(const std::string& text, int32_t x, int32_t baseline, assets::ColorRGBA, int32_t em_tenths) override {
        lines.push_back(FaceLine{text, x, baseline, em_tenths, true});
    }
    bool face_text_ready() const override { return face_ready; }
    int32_t face_text_width(const std::string& text, int32_t em_tenths) const override {
        return static_cast<int32_t>(std::lround(static_cast<double>(text.size()) * static_cast<double>(em_tenths) * 0.055));
    }
    void draw_face_text(const std::string& text, int32_t x, int32_t baseline, assets::ColorRGBA, int32_t em_tenths) override {
        lines.push_back(FaceLine{text, x, baseline, em_tenths, false});
    }

    double output{1.0};
    bool face_ready{false};
    bool dialog_face{false};
    std::vector<FaceLine> lines;
};

LayoutPoint middle(const LayoutRect& r) { return LayoutPoint{r.x + r.w / 2, r.y + r.h / 2}; }

void click(GameMenuPanel& panel, const LayoutRect& r) {
    const LayoutPoint p = middle(r);
    panel.on_mouse_move(p.x, p.y);
    panel.on_mouse_down(p.x, p.y, kLeft);
    panel.on_mouse_up(p.x, p.y, kLeft);
}

struct Rig {
    FakeHost host;
    GameMenuPanel panel{host};
    int closed{0};
    explicit Rig(bool watching = false, int32_t w = 960, int32_t h = 540, double output = 1.0) {
        panel.set_on_close([this]() { ++closed; });
        panel.set_picture(w, h, output);
        panel.open(watching);
    }
    std::vector<Item> items() { return panel.items(); }
    void tab(int index) {
        const std::vector<Item> list = items();
        click(panel, find_item(list, Part::Tab, index)->rect);
    }
};

}  // namespace

int test_menu_panel(int& checks) {
    g_checks = 0;
    g_failures = 0;
    group("panel", "the desktop's drawn settings menu: its place, its presses, its keys and its drawing");
    assets::AssetArchive arc;
    const bool have_arc = arc.load_metadata_file(std::string(ANTS_SOURCE_DIR) + "/assets/metadata/anim_meta.bin");
    check(have_arc, "the archive is there");
    if (!have_arc) {
        checks += g_checks;
        return g_failures;
    }

    // ---- the place: whole device pixels to a unit, the panel in the middle of the picture at every size, and shrunk to a picture that is too small
    {
        struct Size {
            int32_t w, h;
            double output;
            const char* name;
        };
        const Size sizes[] = {{960, 540, 1.0, "960 x 540"}, {960, 540, 2.0, "1920 x 1080"}, {960, 540, 4.0, "3840 x 2160"}, {960, 540, 4.0 / 3.0, "1280 x 720"}, {1200, 540, 1.0, "1200 x 540"},
                              {1260, 540, 2.0, "3440 x 1440 (21:9)"}, {640, 480, 1.0, "640 x 480"}, {640, 480, 2.0, "1280 x 960"}, {390, 844, 3.0, "a phone upright"}};
        for (const Size& s : sizes) {
            const GameMenuScale sc = game_menu_scale(s.w, s.h, s.output);
            const LayoutRect panel = sc.rect(0, 0, kMenuPanelW, kMenuPanelH);
            check(panel.x >= 0 && panel.y >= 0 && panel.right() <= s.w && panel.bottom() <= s.h, std::string(s.name) + ": the panel is inside the picture");
            check(std::abs((panel.x + panel.w / 2) - s.w / 2) <= 1 && std::abs((panel.y + panel.h / 2) - s.h / 2) <= 1, std::string(s.name) + ": ... and in the middle of it");
            const double device_per_unit = sc.f * s.output;
            const bool whole = std::fabs(device_per_unit - std::round(device_per_unit)) < 1e-6;
            if (s.name == std::string("640 x 480") || s.name == std::string("a phone upright")) check(sc.f < 1.0 / s.output + 1e-9 && sc.f > 0.0, std::string(s.name) + ": too small for one device pixel to the unit: the panel shrinks to the picture");
            else check(whole && device_per_unit >= 1.0, std::string(s.name) + ": a unit is " + std::to_string(static_cast<int>(std::lround(device_per_unit))) + " device pixels");
        }
    }

    // ---- opening: the sections of a match and of a recording, the first one up
    {
        Rig rig;
        check(rig.panel.is_open() && rig.panel.tab() == 0 && !rig.panel.asking(), "open: the first section is up");
        const std::vector<Item> list = rig.items();
        size_t tabs = 0;
        for (const Item& it : list) tabs += it.part == Part::Tab ? 1u : 0u;
        check(tabs == 5 && find_item(list, Part::Resume) != nullptr && find_item(list, Part::Leave) != nullptr,
              "a match: five sections (Sound, Video, Interface, Controls, Game), Resume, and Leave game");
        Rig watch(true);
        size_t watch_tabs = 0;
        for (const Item& it : watch.items()) watch_tabs += it.part == Part::Tab ? 1u : 0u;
        check(watch_tabs == 5, "recordings include Game");
        watch.tab(4);
        check(find_item(watch.items(), Part::Word, gm::kAutoPlayPotg, 0) != nullptr, "Game offers highlight playback in recordings");
        check(rig.items().size() > 0 && Rig().panel.items().size() == list.size(), "the same walk gives the same places");
        GameMenuPanel closed(rig.host);
        check(closed.items().empty() && !closed.on_key(SDLK_ESCAPE, false) && !closed.on_mouse_down(10, 10, kLeft), "a panel that is closed has no places and takes nothing");
    }

    // ---- the Sound section: sliders. Master volume is heard while it is dragged and kept at the release; the original's two at the release only
    {
        Rig rig;
        const std::vector<Item> list = rig.items();
        const Item* master = find_item(list, Part::Slider, gm::kMaster);
        const Item* music = find_item(list, Part::Slider, gm::kMusic);
        const Item* weather = find_item(list, Part::Slider, gm::kWeatherVolume);
        const Item* cant_go = find_item(list, Part::Slider, gm::kCantGoVolume);
        check(master != nullptr && music != nullptr && weather != nullptr && cant_go != nullptr && find_item(list, Part::Word, gm::kMute, 0) != nullptr && find_item(list, Part::Word, gm::kMute, 1) != nullptr, "Sound: five sliders (including Ambient sound and Ant can't-go volume) and Mute's two words");
        if (weather != nullptr) {
            const double unit = rig.panel.scale().f;
            const auto at_share_w = [&](double share) { return weather->rect.x + static_cast<int32_t>(std::lround(24.0 * unit + share * (weather->rect.w - 49.0 * unit))); };
            rig.host.sets.clear();
            const LayoutPoint wpt = middle(weather->rect);
            rig.panel.on_mouse_down(wpt.x, wpt.y, kLeft);
            check(!rig.host.sets.empty() && rig.host.sets.back().id == gm::kWeatherVolume && !rig.host.sets.back().save,
                  "Ambient sound acts live while dragged (save=false)");
            rig.panel.on_mouse_move(at_share_w(0.35), wpt.y);
            check(rig.host.sets.back().id == gm::kWeatherVolume && !rig.host.sets.back().save && rig.host.sets.back().value >= 30 && rig.host.sets.back().value <= 40,
                  "Ambient sound drag tracks pointer live");
            rig.panel.on_mouse_up(at_share_w(0.35), wpt.y, kLeft);
            check(rig.host.sets.back().id == gm::kWeatherVolume && rig.host.sets.back().save,
                  "Ambient sound release persists (save=true)");
            rig.host.sets.clear();
        }
        if (master != nullptr && music != nullptr) {
            // the thumb is 49 units wide and the pointer is its middle: the value 0 is 24 units in from the track's left end, the value 100 is 25 in from its right end
            const double unit = rig.panel.scale().f;
            const auto at_share = [&](const Item* track, double share) { return track->rect.x + static_cast<int32_t>(std::lround(24.0 * unit + share * (track->rect.w - 49.0 * unit))); };
            const LayoutPoint a = middle(master->rect);
            rig.panel.on_mouse_move(a.x, a.y);
            rig.panel.on_mouse_down(a.x, a.y, kLeft);
            check(!rig.host.sets.empty() && rig.host.sets.back().id == gm::kMaster && !rig.host.sets.back().save, "a press on Master volume's track is heard at once, not kept");
            rig.panel.on_mouse_move(at_share(master, 0.25), a.y);
            const int quarter = rig.host.sets.back().value;
            check(quarter >= 20 && quarter <= 30 && !rig.host.sets.back().save, "dragged to the quarter: about 25 of 100, not kept");
            rig.panel.on_mouse_move(master->rect.x - 500, a.y);
            check(rig.host.sets.back().value == 0, "dragged past the left end: 0");
            rig.panel.on_mouse_move(master->rect.right() + 500, a.y);
            check(rig.host.sets.back().value == 100, "dragged past the right end: 100");
            rig.panel.on_mouse_up(at_share(master, 0.5), a.y, kLeft);
            check(rig.host.sets.back().id == gm::kMaster && rig.host.sets.back().save && rig.host.sets.back().value >= 45 && rig.host.sets.back().value <= 55, "the release keeps it where the pointer is: about half");
            rig.host.sets.clear();
            const LayoutPoint m = middle(music->rect);
            rig.panel.on_mouse_down(m.x, m.y, kLeft);
            rig.panel.on_mouse_move(at_share(music, 0.75), m.y);
            check(!rig.host.sets.empty() && rig.host.sets.back().id == gm::kMusic && !rig.host.sets.back().save &&
                  rig.host.sets.back().value >= 70 && rig.host.sets.back().value <= 78, "Music previews the drag without saving");
            rig.host.sets.clear();
            rig.panel.on_mouse_up(at_share(music, 0.75), m.y, kLeft);
            check(rig.host.sets.size() == 1 && rig.host.sets[0].id == gm::kMusic && rig.host.sets[0].save && rig.host.sets[0].value >= 70 && rig.host.sets[0].value <= 78, "...it is taken at the release, about three quarters");
            rig.host.sets.clear();
            rig.panel.on_mouse_down(m.x, m.y, kLeft);
            rig.host.sets.clear();
            rig.panel.cancel_press();
            check(rig.host.sets.size() == 1 && rig.host.sets[0].save, "a drag that the window loses ends where it stands, and keeps that");
        }
        // a switch: a press and a release on the word; a release elsewhere does nothing
        rig.host.sets.clear();
        const std::vector<Item> mute_items = rig.items();
        const Item* off = find_item(mute_items, Part::Word, gm::kMute, 0);
        const Item* on = find_item(mute_items, Part::Word, gm::kMute, 1);
        if (off != nullptr && on != nullptr) {
            check(off->rect.x < on->rect.x, "a switch places Off on the left and On on the right (2D)");
            const LayoutPoint p = middle(on->rect);
            rig.panel.on_mouse_down(p.x, p.y, kLeft);
            rig.panel.on_mouse_up(p.x - 400, p.y + 100, kLeft);
            check(rig.host.sets.empty(), "a switch: a press and a release away from it do nothing");
            click(rig.panel, on->rect);
            check(rig.host.sets.size() == 1 && rig.host.sets[0].id == gm::kMute && rig.host.sets[0].value == 1 && rig.host.sets[0].save, "...and a click on On is the value 1, kept");
            click(rig.panel, off->rect);
            check(rig.host.sets.back().value == 0, "...a click on Off is the value 0");
        }
        {   // 3D panel also places Off on the left (word 0) and On on the right (word 1)
            Rig rig3d;
            rig3d.panel.set_style_3d(true);
            const std::vector<Item> mute3d = rig3d.items();
            const Item* off3 = find_item(mute3d, Part::Word, gm::kMute, 0);
            const Item* on3 = find_item(mute3d, Part::Word, gm::kMute, 1);
            check(off3 != nullptr && on3 != nullptr && off3->rect.x < on3->rect.x, "a switch places Off on the left and On on the right (3D)");
            if (on3 != nullptr && off3 != nullptr) {
                click(rig3d.panel, on3->rect);
                check(rig3d.host.values[gm::kMute] == 1, "3D click on On (right) sets value 1");
                click(rig3d.panel, off3->rect);
                check(rig3d.host.values[gm::kMute] == 0, "3D click on Off (left) sets value 0");
            }
        }
        // the right button does nothing
        rig.host.sets.clear();
        if (on != nullptr) {
            const LayoutPoint p = middle(on->rect);
            rig.panel.on_mouse_down(p.x, p.y, 3);
            rig.panel.on_mouse_up(p.x, p.y, 3);
            check(rig.host.sets.empty(), "the right button acts on nothing");
        }
    }

    // ---- the Video section (Display mode, Resolution stepper, Graphics quality, Shadows) and Interface section (HUD, health, overlays, cursor)
    {
        Rig rig;
        rig.tab(1);
        check(rig.panel.tab() == 1, "a click on Video opens it");
        const std::vector<Item> vlist = rig.items();
        check(find_item(vlist, Part::Word, gm::kDisplayMode, 0) != nullptr && find_item(vlist, Part::Word, gm::kDisplayMode, 1) != nullptr && find_item(vlist, Part::Word, gm::kDisplayMode, 2) != nullptr,
              "Video: Display mode has Windowed, Borderless, Fullscreen");
        check(!find_item(vlist, Part::Word, gm::kGraphicsQuality, 3), "Simple only offers standard presets");
        const Item* advanced = find_item(vlist, Part::Word, GameMenuPanel::kVideoView, 1);
        check(advanced != nullptr, "Video offers Advanced controls");
        if (advanced) click(rig.panel, advanced->rect);
        check(rig.host.sets.empty(), "Changing views leaves the graphics settings alone");
        bool saw_quality = find_item(vlist, Part::Word, gm::kGraphicsQuality, 0) != nullptr;
        bool saw_custom = find_item(vlist, Part::Word, gm::kGraphicsQuality, 3) != nullptr;
        bool saw_shadows = find_item(vlist, Part::Word, gm::kShadows, 0) != nullptr;
        bool saw_fps_limit = find_item(vlist, Part::Word, gm::kFpsLimit, 0) != nullptr && find_item(vlist, Part::Word, gm::kFpsLimit, 4) != nullptr;
        for (int step = 0; step < 24 && (!saw_quality || !saw_custom || !saw_shadows || !saw_fps_limit); ++step) {
            rig.panel.on_wheel(-1);
            const std::vector<Item> scrolled = rig.items();
            if (find_item(scrolled, Part::Word, gm::kGraphicsQuality, 0) != nullptr) saw_quality = true;
            if (find_item(scrolled, Part::Word, gm::kGraphicsQuality, 3) != nullptr) saw_custom = true;
            if (find_item(scrolled, Part::Word, gm::kShadows, 0) != nullptr) saw_shadows = true;
            if (find_item(scrolled, Part::Word, gm::kFpsLimit, 0) != nullptr && find_item(scrolled, Part::Word, gm::kFpsLimit, 4) != nullptr) saw_fps_limit = true;
        }
        rig.panel.on_wheel(100);
        check(saw_quality && saw_custom && saw_shadows && saw_fps_limit, "Video: Graphics quality (including Custom), Shadows, and Frame rate limit are present");
        check(find_item(vlist, Part::Button, gm::kFullscreen) == nullptr && find_item(vlist, Part::Word, gm::kPicture) == nullptr && find_item(vlist, Part::Word, gm::kWebResolution) == nullptr && find_item(vlist, Part::Word, gm::kLockMouse) == nullptr,
              "Video: browser-only Fullscreen, Picture shape, Render resolution and Fullscreen mouse are absent on desktop");
        // Monitor & Resolution Kind::Cycle dropdown selectors (floating list, click/keyboard/wheel, Esc/outside close, Borderless disable)
        const Item* mon_dd = find_item(vlist, Part::Dropdown, gm::kMonitor);
        const Item* res_dd = find_item(vlist, Part::Dropdown, gm::kResolution);
        check(mon_dd != nullptr && res_dd != nullptr, "Video: Monitor and Resolution dropdown triggers are clickable");
        if (mon_dd != nullptr) {
            rig.host.sets.clear();
            click(rig.panel, mon_dd->rect);
            check(rig.panel.open_dropdown_row() == gm::kMonitor, "clicking Monitor dropdown opens its floating list");
            const LayoutRect list_r = rig.panel.dropdown_list_rect();
            const LayoutRect pr = rig.panel.panel_rect();
            check(list_r.w > 0 && list_r.h > 0 && list_r.x >= pr.x && list_r.y >= pr.y && list_r.right() <= pr.right() && list_r.bottom() <= pr.bottom(),
                  "Monitor dropdown popup fits cleanly inside panel bounds");
            const std::vector<Item> open_items = rig.items();
            const Item* mon1 = find_item(open_items, Part::DropdownItem, gm::kMonitor, 1);
            check(mon1 != nullptr, "Monitor dropdown lists second display option");
            if (mon1 != nullptr) {
                click(rig.panel, mon1->rect);
                check(rig.host.sets.size() == 1 && rig.host.sets[0].id == gm::kMonitor && rig.host.sets[0].value == 1 && rig.host.sets[0].save &&
                          rig.panel.open_dropdown_row() == -1,
                      "clicking Monitor option 1 selects Monitor 2, saves, and closes dropdown");
            }
            // Single-monitor host dims & disables Monitor dropdown
            rig.host.monitor_choices = {"1: Primary Retina"};
            check(find_item(rig.items(), Part::Dropdown, gm::kMonitor) == nullptr,
                  "Monitor dropdown is disabled when only 1 monitor is connected");
            rig.host.monitor_choices = {"1: Primary Retina", "2: External 4K"};
        }
        if (res_dd != nullptr) {
            rig.host.sets.clear();
            click(rig.panel, res_dd->rect);
            check(rig.panel.open_dropdown_row() == gm::kResolution, "clicking Resolution dropdown opens its floating list");
            // Wheel scrolling inside long Resolution dropdown list
            const int sc_before = rig.panel.dropdown_scroll();
            rig.panel.on_wheel(-2);
            check(rig.panel.dropdown_scroll() > sc_before, "mouse wheel scrolls long Resolution dropdown list");
            rig.panel.on_wheel(4);
            check(rig.panel.dropdown_scroll() == 0, "scrolling back up clamps dropdown scroll to 0");
            // Keyboard Down + Enter commits highlighted resolution without closing Settings
            rig.panel.on_key(SDLK_DOWN, false);
            check(rig.panel.dropdown_highlight() == 1, "Down arrow advances dropdown highlight to index 1");
            rig.panel.on_key(SDLK_RETURN, false);
            check(rig.panel.is_open() && rig.panel.open_dropdown_row() == -1 &&
                      !rig.host.sets.empty() && rig.host.sets.back().id == gm::kResolution && rig.host.sets.back().value == 1 && rig.host.sets.back().save,
                  "Enter commits highlighted Resolution option and closes dropdown only");
            // Re-open and press Esc: closes dropdown WITHOUT closing the Settings panel
            click(rig.panel, find_item(rig.items(), Part::Dropdown, gm::kResolution)->rect);
            check(rig.panel.open_dropdown_row() == gm::kResolution, "Resolution dropdown re-opens");
            rig.panel.on_key(SDLK_ESCAPE, false);
            check(rig.panel.is_open() && rig.panel.open_dropdown_row() == -1,
                  "Esc closes open dropdown without closing the Settings panel");
            // Re-open and click outside dropdown inside panel: closes dropdown without closing Settings
            click(rig.panel, find_item(rig.items(), Part::Dropdown, gm::kResolution)->rect);
            check(rig.panel.open_dropdown_row() == gm::kResolution, "Resolution dropdown opens for outside-click test");
            const LayoutRect pr = rig.panel.panel_rect();
            rig.panel.on_mouse_down(pr.x + 8, pr.y + 8, kLeft);
            rig.panel.on_mouse_up(pr.x + 8, pr.y + 8, kLeft);
            check(rig.panel.is_open() && rig.panel.open_dropdown_row() == -1,
                  "clicking outside dropdown closes dropdown without closing Settings");
            // 3D style + compact 640x480 containment check + full untruncated "(Native)" label rendering
            PanelSpy spy3d(arc);
            spy3d.face_ready = true;
            Rig small3d(false, 640, 480, 1.0);
            small3d.host.res_choices = {"3840 x 2160 (Native)", "2560 x 1440", "1920 x 1080", "1600 x 900", "1280 x 720"};
            small3d.panel.set_style_3d(true);
            small3d.tab(1);
            // Closed trigger renders full "3840 x 2160 (Native)" without ellipsis
            small3d.panel.render(spy3d, 0);
            bool saw_full_closed = false;
            for (const auto& ln : spy3d.lines) {
                if (ln.text == "3840 x 2160 (Native)") saw_full_closed = true;
            }
            check(std::none_of(spy3d.lines.begin(), spy3d.lines.end(), [](const auto& line) { return line.text == "NEW"; }),
                  "3D tabs and settings have no stale NEW badges");
            check(saw_full_closed, "3D closed Resolution dropdown displays full '3840 x 2160 (Native)' without truncation");

            const std::vector<Item> s_items = small3d.items();
            const Item* sres = find_item(s_items, Part::Dropdown, gm::kResolution);
            check(sres != nullptr, "3D 640x480 Video tab has Resolution dropdown");
            if (sres != nullptr) {
                click(small3d.panel, sres->rect);
                const LayoutRect lr = small3d.panel.dropdown_list_rect();
                const LayoutRect spr = small3d.panel.panel_rect();
                check(small3d.panel.open_dropdown_row() == gm::kResolution && lr.w > 0 && lr.h > 0 &&
                          lr.x >= spr.x && lr.y >= spr.y && lr.right() <= spr.right() && lr.bottom() <= spr.bottom(),
                      "3D Resolution dropdown popup clamps cleanly inside 640x480 panel");

                spy3d.lines.clear();
                small3d.panel.render(spy3d, 0);
                int full_open_count = 0;
                for (const auto& ln : spy3d.lines) {
                    if (ln.text == "3840 x 2160 (Native)") ++full_open_count;
                }
                check(full_open_count >= 2, "3D open Resolution dropdown displays full '3840 x 2160 (Native)' in both trigger and popup list");
            }
        }
        // Switching Display mode to Borderless (word 1) disables Resolution dropdown
        const std::vector<Item> vlist2 = rig.items();
        const Item* borderless = find_item(vlist2, Part::Word, gm::kDisplayMode, 1);
        if (borderless != nullptr) {
            click(rig.panel, borderless->rect);
            check(rig.host.values[gm::kDisplayMode] == 1, "clicking Borderless sets Display mode to 1");
            const std::vector<Item> after = rig.items();
            check(find_item(after, Part::Dropdown, gm::kResolution) == nullptr,
                  "Resolution dropdown is disabled in Borderless mode");
        }

        // Interface tab (index 2): holds HUD, health, overlays, and cursor rows
        rig.tab(2);
        check(rig.panel.tab() == 2, "a click on Interface opens it");
        std::vector<int> seen;
        for (int step = 0; step < 12; ++step) {
            for (const Item& it : rig.items()) {
                if ((it.part == Part::Word || it.part == Part::Slider) && std::find(seen.begin(), seen.end(), it.row) == seen.end()) seen.push_back(it.row);
            }
            rig.panel.on_wheel(-1);
        }

        check(seen == std::vector<int>{gm::kAntHealth, gm::kHealthStyle, gm::kHealthChanges, gm::kShowFps, gm::kShowPing, gm::kCursorSize},
              "Interface contains only the six HUD and cursor settings");
        // a choice: Hurt ants, All ants, Off: the word's index
        rig.panel.on_wheel(100);
        rig.host.sets.clear();
        for (int guard = 0; guard < 12 && find_item(rig.items(), Part::Word, gm::kAntHealth, 2) == nullptr; ++guard) rig.panel.on_wheel(-1);
        const std::vector<Item> health_items = rig.items();
        const Item* off = find_item(health_items, Part::Word, gm::kAntHealth, 2);
        check(off != nullptr, "Ant health has its three words");
        if (off != nullptr) {
            click(rig.panel, off->rect);
            check(rig.host.sets.size() == 1 && rig.host.sets[0].id == gm::kAntHealth && rig.host.sets[0].value == 2 && rig.host.sets[0].save, "a click on the third word is the value 2");
        }
        // Show FPS: On (word 1, right) is the value 1
        rig.host.sets.clear();
        for (int guard = 0; guard < 24 && find_item(rig.items(), Part::Word, gm::kShowFps, 1) == nullptr; ++guard) rig.panel.on_wheel(guard < 12 ? 1 : -1);
        const std::vector<Item> fps_items = rig.items();
        const Item* fps_on = find_item(fps_items, Part::Word, gm::kShowFps, 1);
        check(fps_on != nullptr, "Show FPS has its Off and On");
        if (fps_on != nullptr) {
            click(rig.panel, fps_on->rect);
            check(rig.host.sets.size() == 1 && rig.host.sets[0].id == gm::kShowFps && rig.host.sets[0].value == 1, "a click on Show FPS's On is the value 1");
        }
    }

    // ---- the Controls list, the Game section's switch and its Version
    {
        Rig rig;
        rig.tab(3);
        check(find_item(rig.items(), Part::Slider) == nullptr && find_item(rig.items(), Part::Word) == nullptr && rig.panel.tab() == 3, "Controls: Mouse & Hotkeys sit at the top before scrolling to Controller settings");
        for (int i = 0; i < 30; ++i) rig.panel.on_wheel(-1);
        const std::vector<Item> scrolled_ctrl = rig.items();
        const Item* input_drop = find_item(scrolled_ctrl, Part::Dropdown, gm::kInputDevice);
        check(input_drop != nullptr &&
              find_item(scrolled_ctrl, Part::Slider, gm::kGamepadDeadzone) != nullptr &&
              find_item(scrolled_ctrl, Part::Slider, gm::kGamepadSensitivity) != nullptr &&
              find_item(scrolled_ctrl, Part::Word, gm::kGamepadGlyphs, 0) != nullptr,
              "Controls, scrolled: Input device dropdown plus controller deadzone, sensitivity, and prompts live under Controls (Issues #249, #721)");
        if (input_drop != nullptr) {
            rig.host.sets.clear();
            click(rig.panel, input_drop->rect);
            const Item* auto_opt = find_item(rig.items(), Part::DropdownItem, gm::kInputDevice, 1);
            check(auto_opt != nullptr, "Input device dropdown lists Auto (Controller)");
            if (auto_opt != nullptr) {
                click(rig.panel, auto_opt->rect);
                check(!rig.host.sets.empty() && rig.host.sets.back().id == gm::kInputDevice &&
                      rig.host.sets.back().value == 1 && rig.host.sets.back().save,
                      "Selecting Auto (Controller) in Input device dropdown writes kInputDevice=1");
            }
        }
        rig.tab(2);
        for (int i = 0; i < 30; ++i) rig.panel.on_wheel(-1);
        const std::vector<Item> scrolled_iface = rig.items();
        check(find_item(scrolled_iface, Part::Slider, gm::kGamepadDeadzone) == nullptr &&
              find_item(scrolled_iface, Part::Slider, gm::kGamepadSensitivity) == nullptr &&
              find_item(scrolled_iface, Part::Word, gm::kGamepadGlyphs, 0) == nullptr,
              "Interface no longer contains controller settings");
        rig.tab(4);
        rig.panel.on_wheel(-100);
        const std::vector<Item> list = rig.items();
        check(find_item(list, Part::Word, gm::kChat, 0) != nullptr &&
              find_item(list, Part::Button) == nullptr,
              "Game: Participate in chat switch and Version, with no Start tutorial button");
    }

    // ---- the keys: Esc closes (not a held one), Enter is Resume, Up and Down walk the sections
    {
        Rig rig;
        rig.panel.on_key(SDLK_DOWN, false);
        rig.panel.on_key(SDLK_DOWN, false);
        check(rig.panel.tab() == 2, "Down moves to the next section");
        rig.panel.on_key(SDLK_UP, false);
        rig.panel.on_key(SDLK_UP, false);
        rig.panel.on_key(SDLK_UP, false);
        check(rig.panel.tab() == 0, "Up moves back, and stops at the first");
        for (int i = 0; i < 9; ++i) rig.panel.on_key(SDLK_DOWN, false);
        check(rig.panel.tab() == 4, "...and Down at the last (Game, tab 4)");
        rig.panel.on_key(SDLK_ESCAPE, true);
        check(rig.panel.is_open(), "a held Esc (a repeat) does not close it");
        rig.panel.on_key(SDLK_ESCAPE, false);
        check(!rig.panel.is_open() && rig.closed == 1, "a first Esc does");
        Rig enter;
        enter.panel.on_key(SDLK_RETURN, true);
        check(enter.panel.is_open(), "a held Enter does nothing");
        enter.panel.on_key(SDLK_RETURN, false);
        check(!enter.panel.is_open(), "Enter is Resume, the default button");
        Rig again;
        again.panel.on_key(SDLK_ESCAPE, false);
        again.panel.open(false);
        check(again.panel.is_open() && again.panel.tab() == 0 && again.closed == 1, "opened again it is on its first section");
    }

    // ---- a click on the dim closes it, a drag from inside the panel to the dim does not, Resume closes
    {
        Rig rig;
        const LayoutRect panel = rig.panel.panel_rect();
        rig.panel.on_mouse_down(panel.x + 5, panel.y + 5, kLeft);
        rig.panel.on_mouse_up(panel.x - 20, panel.y - 20, kLeft);
        check(rig.panel.is_open(), "a press inside the panel and a release on the dim leave it up");
        rig.panel.on_mouse_down(panel.x - 20, panel.y - 20, kLeft);
        rig.panel.on_mouse_up(panel.x + 5, panel.y + 5, kLeft);
        check(rig.panel.is_open(), "a press on the dim and a release inside it too");
        rig.panel.on_mouse_down(panel.x - 20, panel.y - 20, kLeft);
        rig.panel.on_mouse_up(panel.x - 20, panel.y - 20, kLeft);
        check(!rig.panel.is_open() && rig.closed == 1, "a press and a release on the dim close it");
        Rig resume;
        click(resume.panel, find_item(resume.items(), Part::Resume)->rect);
        check(!resume.panel.is_open() && resume.host.acts.empty(), "Resume closes it and asks nothing of the game");
    }

    // ---- Leave game: the question of the kind that asks, Stay by default (Enter, Esc), the way out; a recording asks nothing
    {
        for (const gm::LeaveKind kind : {gm::LeaveKind::EndsMatch, gm::LeaveKind::DropOut, gm::LeaveKind::Forfeit, gm::LeaveKind::Held}) {
            Rig rig;
            rig.host.leave_kind = static_cast<int>(kind);
            click(rig.panel, find_item(rig.items(), Part::Leave)->rect);
            check(rig.panel.asking() && rig.panel.is_open() && rig.host.acts.empty(), "Leave game asks first (kind " + std::to_string(static_cast<int>(kind)) + ")");
            const std::vector<Item> q = rig.items();
            check(find_item(q, Part::Stay) != nullptr && find_item(q, Part::Go) != nullptr && find_item(q, Part::Tab) == nullptr && find_item(q, Part::Leave) == nullptr, "...the question has Stay and the way out, and nothing under it takes a click");
            rig.panel.on_key(SDLK_ESCAPE, false);
            check(!rig.panel.asking() && rig.panel.is_open(), "Esc answers Stay: the menu is still there");
            click(rig.panel, find_item(rig.items(), Part::Leave)->rect);
            rig.panel.on_key(SDLK_RETURN, false);
            check(!rig.panel.asking() && rig.panel.is_open(), "Enter answers Stay too");
            click(rig.panel, find_item(rig.items(), Part::Leave)->rect);
            click(rig.panel, find_item(rig.items(), Part::Stay)->rect);
            check(!rig.panel.asking() && rig.host.acts.empty(), "Stay stays");
            click(rig.panel, find_item(rig.items(), Part::Leave)->rect);
            click(rig.panel, find_item(rig.items(), Part::Go)->rect);
            check(!rig.panel.is_open() && rig.host.acts == std::vector<int>{gm::kActLeave}, "the way out closes the menu and is Leave game for the game");
        }
        Rig watch(true);
        watch.host.leave_kind = static_cast<int>(gm::LeaveKind::Watch);
        click(watch.panel, find_item(watch.items(), Part::Leave)->rect);
        check(!watch.panel.is_open() && watch.host.acts == std::vector<int>{gm::kActLeave}, "a recording asks nothing: Leave game leaves");
        Rig dim;
        dim.host.leave_kind = static_cast<int>(gm::LeaveKind::DropOut);
        click(dim.panel, find_item(dim.items(), Part::Leave)->rect);
        const LayoutRect panel = dim.panel.panel_rect();
        dim.panel.on_mouse_down(panel.x - 10, panel.y - 10, kLeft);
        dim.panel.on_mouse_up(panel.x - 10, panel.y - 10, kLeft);
        check(dim.panel.is_open() && dim.panel.asking(), "a click on the dim does not answer the question");
    }

    // ---- the scroll: the rows that the well shows, the rows that it does not are not clickable
    {
        Rig rig;
        rig.tab(3);
        check(find_item(rig.items(), Part::Slider, gm::kScroll) == nullptr, "Map scroll speed starts below the controls reference");
        rig.panel.on_wheel(1);
        check(rig.panel.scroll() == 0, "a wheel up at the top stays at the top");
        bool saw_scroll = false, saw_zoom = false;
        for (int i = 0; i < 32; ++i) {
            rig.panel.on_wheel(-1);
            const auto items = rig.items();
            saw_scroll = saw_scroll || find_item(items, Part::Slider, gm::kScroll) != nullptr;
            saw_zoom = saw_zoom || find_item(items, Part::Word, gm::kZoomEnabled, 0) != nullptr;
        }
        const int bottom = rig.panel.scroll();
        check(bottom > 0 && saw_scroll && saw_zoom, "Controls exposes map scroll speed and zoom while scrolling");
        rig.panel.on_wheel(-1);
        check(rig.panel.scroll() == bottom, "...and no further");
        rig.tab(4);
        check(rig.panel.scroll() == 0, "another section starts at its top");
        const auto game = rig.items();
        const Item* chat_team = find_item(game, Part::Word, gm::kChatFilter, 1);
        check(chat_team != nullptr, "Game offers Team only for Match chat");
        if (chat_team != nullptr) {
            rig.host.sets.clear();
            click(rig.panel, chat_team->rect);
            check(rig.host.sets.size() == 1 && rig.host.sets[0].id == gm::kChatFilter && rig.host.sets[0].value == 1 && rig.host.sets[0].save,
                  "clicking Team only sets kChatFilter to 1 and saves");
        }
        // every place is inside the panel, and a row's places are inside the well
        bool inside = true;
        const LayoutRect panel = rig.panel.panel_rect();
        for (int t = 0; t < 5; ++t) {
            rig.tab(t);
            for (int s = 0; s < 14; ++s) {
                for (const Item& it : rig.items()) inside = inside && it.rect.x >= panel.x && it.rect.y >= panel.y && it.rect.right() <= panel.right() && it.rect.bottom() <= panel.bottom() && it.rect.w > 0 && it.rect.h > 0;
                rig.panel.on_wheel(-1);
            }
        }
        check(inside, "every place of every section, at every scroll, is inside the panel");
    }

    // ---- the drawing
    {
        for (const double output : {1.0, 2.0}) {
            Rig rig;
            PanelSpy spy(arc);
            spy.output = output;
            spy.face_ready = true;
            spy.dialog_face = true;
            rig.panel.set_picture(960, 540, output);
            rig.panel.render(spy, 100);
            const std::string at = std::string(output == 1.0 ? "1x" : "2x") + ": ";
            check(spy.count(Spy::Kind::Fill) > 10 && spy.count(Spy::Kind::Rect) > 5, at + "panel frame, well, buttons and sliders drawn");
            const LayoutRect panel = rig.panel.panel_rect();
            bool texts_in = !spy.lines.empty();
            for (const auto& f : spy.lines) texts_in = texts_in && f.x >= panel.x - 2 && f.x <= panel.right();
            check(texts_in, at + "every line of the windows' face starts inside the panel");
            bool title = false, resume = false;
            for (const auto& f : spy.lines) {
                title = title || f.text == "Settings";
                resume = resume || f.text == "Resume";
            }
            check(title && resume, at + "the title and Resume are in the windows' face");
        }
        {   // fallback text path when dialog/face fonts are unavailable
            Rig rig;
            PanelSpy spy(arc);
            rig.panel.render(spy, 0);
            check(spy.count(Spy::Kind::Fill) > 10 && spy.count(Spy::Kind::Text) > 5, "fallback face: plain rectangles and lines in the original's face");
        }
        {   // a closed panel draws nothing; an open one draws the dim over the whole picture
            Rig rig;
            PanelSpy spy(arc);
            rig.panel.close();
            rig.panel.render(spy, 0);
            check(spy.events.empty(), "a closed panel draws nothing");
            rig.panel.open(false);
            PanelSpy open_spy(arc);
            rig.panel.render(open_spy, 0);
            const auto fills = open_spy.of(Spy::Kind::Fill);
            check(!fills.empty() && fills[0].x == 0 && fills[0].y == 0 && fills[0].w == 960 && fills[0].h == 540 && fills[0].color.a > 100 && fills[0].color.a < 200, "the dim is the first thing drawn, over the whole picture");
        }
        {   // the pane is clipped: a row that the scroll puts half out of the well is cut at its edge, and the clip is given back
            Rig rig;
            rig.tab(2);
            rig.panel.on_wheel(-1);
            PanelSpy spy(arc);
            rig.panel.render(spy, 0);
            check(spy.count(Spy::Kind::Clip) == 1 && spy.count(Spy::Kind::ClearClip) == 1, "the rows are drawn inside one clip of the well");
        }
        {   // the question draws over everything and takes the footer's places away
            Rig rig;
            rig.host.leave_kind = static_cast<int>(gm::LeaveKind::Forfeit);
            click(rig.panel, find_item(rig.items(), Part::Leave)->rect);
            PanelSpy spy(arc);
            spy.face_ready = true;
            spy.dialog_face = true;
            rig.panel.render(spy, 0);
            bool title = false, go = false;
            for (const auto& f : spy.lines) {
                title = title || f.text == "Forfeit and leave?";
                go = go || f.text == "Forfeit";
            }
            check(title && go, "the question says what the game says: \"Forfeit and leave?\" and Forfeit");
        }
        {   // the version row
            Rig rig;
            rig.tab(4);
            rig.items();  // Measure Game before scrolling to the last row.
            rig.panel.on_wheel(-100);
            const auto bottom = rig.items();
            check(find_item(bottom, Part::Word, gm::kScreenshotCursor, 1) != nullptr &&
                      find_item(bottom, Part::Word, gm::kScreenshotFolder, 1) != nullptr,
                  "Game scrolls to the screenshot cursor and folder controls");
            PanelSpy spy(arc);
            rig.panel.render(spy, 0);
            bool version = false;
            for (const Spy::Ev& e : spy.of(Spy::Kind::Text)) version = version || e.name == "v9.9.9";
            check(version, "the Game section shows the version that the game says");
        }
        {   // compiled build/revision label in both 2D and 3D pause menus (full display + overlong right-well clamp)
            const std::string compiled = ants::format_pause_build_label("v0.30.7", "r5-123456789", "Commander R5");
            for (const bool mode3d : {false, true}) {
                Rig rig;
                rig.host.version_override = compiled;
                rig.panel.set_style_3d(mode3d);
                rig.tab(4);
                rig.items();
                rig.panel.on_wheel(-100);
                rig.items();
                PanelSpy spy(arc);
                rig.panel.render(spy, 0);
                const LayoutRect panel = rig.panel.panel_rect();
                bool saw_full = false;
                bool inside_well = true;
                for (const Spy::Ev& e : spy.of(Spy::Kind::Text)) {
                    if (e.name == compiled) {
                        saw_full = true;
                        inside_well = inside_well && e.x >= panel.x && e.x <= panel.right();
                    }
                }
                check(saw_full && inside_well, mode3d ? "3D pause menu renders compiled build label cleanly inside panel"
                                                      : "Classic 2D pause menu renders compiled build label cleanly inside well");
            }
            {   // 3D pause menu header also surfaces compiled build badge immediately on tab 0 without overflowing
                Rig rig;
                rig.host.version_override = compiled;
                rig.panel.set_style_3d(true);
                PanelSpy spy(arc);
                rig.panel.render(spy, 0);
                bool saw_header_badge = false;
                for (const Spy::Ev& e : spy.of(Spy::Kind::Text)) {
                    if (e.name == compiled) saw_header_badge = true;
                }
                check(saw_header_badge, "3D pause menu header shows compiled build label on initial tab");
            }
            {   // overlong build id is safely clipped with ellipsis instead of colliding with the Version label
                Rig rig;
                rig.host.version_override = ants::format_pause_build_label("v0.30.7", "r5-extremely-long-candidate-build-id-0123456789-abcdef0123456789-extra", "Commander R5");
                rig.panel.set_style_3d(true);
                rig.tab(4);
                rig.items();
                rig.panel.on_wheel(-100);
                rig.items();
                PanelSpy spy(arc);
                rig.panel.render(spy, 0);
                bool saw_clipped = false;
                for (const Spy::Ev& e : spy.of(Spy::Kind::Text)) {
                    if (e.name.rfind("v0.30.7 | Commander R5", 0) == 0 && e.name.size() >= 3 && e.name.substr(e.name.size() - 3) == "...") {
                        saw_clipped = true;
                    }
                }
                check(saw_clipped, "overlong pause build label clips safely with ellipsis instead of overflowing");
            }
        }
    }
    checks += g_checks;
    return g_failures;
}
