// The command line of the game (application.hpp, ApplicationConfig): every option of the program, what it sets and which combinations it refuses.

#include <algorithm>
#include <cctype>
#include <charconv>
#include <climits>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <system_error>

#include "ants_app/application.hpp"
#include "ants_app/data_root.hpp"
#include "ants_ai/bot.hpp"
#include "ants_net/address.hpp"

namespace ants::app {

namespace {

// The map file that --room-map names: a name with an extension is the file as it is ("my-map.lvl"), a plain word is the original's file of that name ("treasure" is TREASURE.LVL)
std::string room_map_file(const std::string& text) {
    if (text.find('.') != std::string::npos) return text;
    std::string file;
    for (const char c : text) file.push_back(static_cast<char>(c >= 'a' && c <= 'z' ? c - 'a' + 'A' : c));
    return file + ".LVL";
}

// A whole number out of the text of an option: digits (and a leading minus where `low` is below 0) and nothing else, from `low` to `high`. False for anything else, `out` unchanged: the option is then a
// startup error (refuse_number), never an exception that ends the program.
bool whole_number(const char* text, long long low, long long high, long long& out) {
    const char* end = text + std::strlen(text);
    long long value = 0;
    const std::from_chars_result done = std::from_chars(text, end, value);
    if (done.ec != std::errc() || done.ptr != end || value < low || value > high) return false;
    out = value;
    return true;
}

// The startup error of an option whose number is none (the first error stays the one that is reported)
void refuse_number(ApplicationConfig& cfg, const char* option, const char* text, const char* wants) {
    if (cfg.startup_error.empty()) cfg.startup_error = std::string(option) + " needs " + wants + ", not \"" + text + "\"";
}

} // anonymous namespace

// The data of a game that was unpacked from a download: every path of the data is what a config has by default, behind the folder (a default is read from a fresh config, so that the names exist once
// and a second call cannot put the folder in front twice)
void ApplicationConfig::use_data_root(const std::string& root) {
    const ApplicationConfig defaults{};
    data_root = root;
    anim_meta_path = root + defaults.anim_meta_path;
    maps_dir = root + defaults.maps_dir;
    midi_path = root + defaults.midi_path;
}

ApplicationConfig Application::parse_arguments(int argc, char* argv[]) {
    ApplicationConfig cfg{};
    cfg.aspect = kPlatformDefaultAspect;                                      // 16:9 on a desktop; --aspect and the settings' key win. (A config that is made by hand, as the tests do, is the original's 4:3.)
#if defined(__EMSCRIPTEN__)
    cfg.label_unnamed_teams = false;                                          // no other players in the browser build: no placeholder labels
#endif

    // The desktop start menu (start_menu.hpp) is shown by a native game that is started without a mode: every option that starts something directly (a match, a room, a test run, a
    // screenshot) says so here and skips the menu; the options that only set something up (--name, --settings, --seed, --team-name, --title, the window options ...) do not
    bool mode_given = false;
    bool menu_forced = false;
    bool direct_match = false;                                                 // --map, --open-menu, --scorecard: a match starts at once (the menu cannot come first)
    bool backend_explicit = false;
    for (int i = 1; i < argc; ++i) {
        if (std::strcmp(argv[i], "--headless") == 0) {
            cfg.headless = true;
            cfg.gl_backend = false;
            cfg.gpu_backend = false;
            mode_given = true;
        } else if (std::strcmp(argv[i], "--gl-backend") == 0) {
            cfg.gl_backend = true;
            cfg.gpu_backend = false;
            backend_explicit = true;
        } else if (std::strcmp(argv[i], "--backend") == 0 || std::strncmp(argv[i], "--backend=", 10) == 0 ||
                   std::strcmp(argv[i], "--gpu-backend") == 0 || std::strncmp(argv[i], "--gpu-backend=", 14) == 0) {
            // --gpu-backend sdl-gpu|gl|sdl is the Epic #339 Stage 2B spelling of --backend gpu|gl|sdl.
            const size_t flag_len = (argv[i][2] == 'g') ? 13u : 9u;
            const char* raw = nullptr;
            if (argv[i][flag_len] == '=') {
                raw = argv[i] + flag_len + 1u;
            } else if (i + 1 < argc) {
                raw = argv[++i];
            }
            if (raw == nullptr || *raw == '\0') {
                if (cfg.startup_error.empty()) cfg.startup_error = "--backend needs gpu, gl or sdl";
            } else if (std::strcmp(raw, "gpu") == 0 || std::strcmp(raw, "sdl_gpu") == 0 || std::strcmp(raw, "sdl-gpu") == 0) {
                cfg.gpu_backend = true;
                cfg.gl_backend = false;
                backend_explicit = true;
            } else if (std::strcmp(raw, "gl") == 0) {
                cfg.gl_backend = true;
                cfg.gpu_backend = false;
                backend_explicit = true;
            } else if (std::strcmp(raw, "sdl") == 0) {
                cfg.gl_backend = false;
                cfg.gpu_backend = false;
                backend_explicit = true;
            } else {
                if (cfg.startup_error.empty()) {
                    cfg.startup_error = "--backend needs gpu, gl or sdl, not \"" + std::string(raw) + "\"";
                }
            }
        } else if (std::strcmp(argv[i], "--view") == 0) {
            if (i + 1 >= argc || std::strcmp(argv[i + 1], "3d") != 0) {
                if (cfg.startup_error.empty()) cfg.startup_error = "--view 2d has been retired: Ants runs in 3D mode only";
                if (i + 1 < argc) ++i;
            } else {
                ++i;
            }
        } else if (std::strcmp(argv[i], "--start-sky-phase") == 0) {
            if (i + 1 >= argc) {
                if (cfg.startup_error.empty()) cfg.startup_error = "--start-sky-phase needs a number from 0 to 1";
            } else {
                const char* raw = argv[++i];
                char* end = nullptr;
                const float parsed = std::strtof(raw, &end);
                if (end == raw || *end != '\0' || !std::isfinite(parsed) || parsed < 0.0f || parsed > 1.0f) {
                    if (cfg.startup_error.empty()) {
                        cfg.startup_error = "--start-sky-phase needs a number from 0 to 1, not \"" + std::string(raw) + "\"";
                    }
                } else {
                    cfg.start_sky_phase = parsed;
                    cfg.start_sky_phase_given = true;
                }
            }
        } else if (std::strcmp(argv[i], "--fog") == 0) {
            cfg.fog_of_war = true;
            cfg.fog_mode = sim::FogMode::Tactical3State;
        } else if (std::strcmp(argv[i], "--fog-mode") == 0) {
            if (i + 1 >= argc) {
                if (cfg.startup_error.empty()) cfg.startup_error = "--fog-mode needs off, tactical or classic";
            } else {
                std::string mode_text = argv[++i];
                for (char& ch : mode_text) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
                if (mode_text == "off" || mode_text == "none" || mode_text == "0") {
                    cfg.fog_of_war = false;
                } else if (mode_text == "tactical" || mode_text == "3state" || mode_text == "on" || mode_text == "1") {
                    cfg.fog_of_war = true;
                    cfg.fog_mode = sim::FogMode::Tactical3State;
                } else if (mode_text == "classic" || mode_text == "2state") {
                    cfg.fog_of_war = true;
                    cfg.fog_mode = sim::FogMode::Classic2State;
                } else if (cfg.startup_error.empty()) {
                    cfg.startup_error = "--fog-mode needs off, tactical or classic, not \"" + std::string(argv[i]) + "\"";
                }
            }
        } else if (std::strcmp(argv[i], "--lighting") == 0 || std::strcmp(argv[i], "--ambience") == 0) {
            const char* flag_name = argv[i];
            if (i + 1 >= argc) {
                if (cfg.startup_error.empty()) cfg.startup_error = std::string(flag_name) + " needs day, sunset, night, twilight, overcast, storm or snow";
            } else {
                std::string preset_text = argv[++i];
                for (char& ch : preset_text) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
                render3d::LightingPreset parsed_preset{};
                if (!Renderer::parse_lighting_preset(preset_text, parsed_preset)) {
                    if (cfg.startup_error.empty()) cfg.startup_error = std::string(flag_name) + " needs day, sunset, night, twilight, overcast, storm or snow, not \"" + std::string(argv[i]) + "\"";
                } else {
                    cfg.lighting_preset = Renderer::lighting_preset_id(parsed_preset);
                }
            }
        } else if (std::strcmp(argv[i], "--hyperrealism") == 0) {
            cfg.hyperrealism = true;
        } else if (std::strcmp(argv[i], "--hills") == 0 || std::strcmp(argv[i], "--elevation") == 0 ||
                   std::strcmp(argv[i], "--ramp-demo") == 0 || std::strcmp(argv[i], "--ramps") == 0) {
            // Issue #405: classic/original maps always stay 100% flat; custom elevation is strictly
            // map-scoped to dedicated custom elevation maps (RAMPDEMO.LVL, GRANDCANYON.LVL and VOLCANO.LVL).
            // Accept legacy launcher flags as no-ops so existing launch scripts never fail.
        } else if (std::strcmp(argv[i], "--models-dir") == 0) {
            if (i + 1 < argc) cfg.models_dir = argv[++i];
        } else if (std::strcmp(argv[i], "--photo-dir") == 0) {
            if (i + 1 < argc) cfg.photo_dir = argv[++i];
        } else if (std::strcmp(argv[i], "--render-scale") == 0) {
            if (i + 1 >= argc) {
                if (cfg.startup_error.empty()) cfg.startup_error = "--render-scale needs a number from 0.5 to 1.0";
            } else {
                const char* raw = argv[++i];
                char* end = nullptr;
                const float parsed = std::strtof(raw, &end);
                if (end == raw || *end != '\0' || !std::isfinite(parsed) || parsed < 0.5f || parsed > 1.0f) {
                    if (cfg.startup_error.empty()) {
                        cfg.startup_error = "--render-scale needs a number from 0.5 to 1.0, not \"" + std::string(raw) + "\"";
                    }
                } else {
                    cfg.render_scale = parsed;
                }
            }
        } else if (std::strcmp(argv[i], "--quality") == 0) {
            int32_t parsed_quality = game_menu::kDefaultGraphicsQuality;
            if (i + 1 >= argc || !game_menu::parse_graphics_quality(argv[i + 1], parsed_quality)) {
                if (cfg.startup_error.empty()) cfg.startup_error = "--quality needs low, medium, high or ultra";
                if (i + 1 < argc) ++i;
            } else {
                ++i;
                cfg.graphics_quality = parsed_quality;
                cfg.graphics_quality_given = true;
            }
        } else if (std::strcmp(argv[i], "--no-shadows") == 0) {
            cfg.shadows = false;
            cfg.shadows_given = true;
        } else if (std::strcmp(argv[i], "--shadows") == 0) {
            if (i + 1 >= argc || !parse_switch(argv[i + 1], cfg.shadows)) {
                if (cfg.startup_error.empty()) cfg.startup_error = "--shadows needs on or off";
                if (i + 1 < argc) ++i;
            } else {
                ++i;
                cfg.shadows_given = true;
            }
        } else if (std::strcmp(argv[i], "--adaptive-vsync") == 0) {
            cfg.adaptive_vsync = true;
        } else if (std::strcmp(argv[i], "--fps-limit") == 0) {
            int32_t parsed_fps = game_menu::kDefaultFpsLimit;
            if (i + 1 >= argc || !game_menu::parse_fps_limit(argv[i + 1], parsed_fps)) {
                if (cfg.startup_error.empty()) cfg.startup_error = "--fps-limit needs unlimited, 30, 60, 120 or 144";
                if (i + 1 < argc) ++i;
            } else {
                ++i;
                cfg.fps_limit = parsed_fps;
                cfg.fps_limit_given = true;
            }
        } else if (std::strcmp(argv[i], "--no-zoom") == 0) {
            cfg.zoom_enabled = false;
            cfg.zoom_enabled_given = true;
        } else if (std::strcmp(argv[i], "--zoom-enabled") == 0) {
            if (i + 1 >= argc || !parse_switch(argv[i + 1], cfg.zoom_enabled)) {
                if (cfg.startup_error.empty()) cfg.startup_error = "--zoom-enabled needs on or off";
                if (i + 1 < argc) ++i;
            } else {
                ++i;
                cfg.zoom_enabled_given = true;
            }
        } else if (std::strcmp(argv[i], "--team-colors") == 0) {
            if (i + 1 >= argc) {
                if (cfg.startup_error.empty()) cfg.startup_error = "--team-colors needs 1 to 4 comma-separated 6-digit hex colors (e.g. 9b59b6,f59e0b,06b6d4,ec4899)";
            } else {
                const std::string spec = argv[++i];
                std::string why;
                if (!team_colors::parse_spec(spec, cfg.custom_team_colors, &why)) {
                    if (cfg.startup_error.empty()) cfg.startup_error = "--team-colors " + spec + ": " + why;
                }
            }
        } else if (std::strcmp(argv[i], "--map-server") == 0) {
            if (i + 1 >= argc) {
                if (cfg.startup_error.empty()) cfg.startup_error = "--map-server needs an http:// or https:// URL";
            } else {
                const std::string raw = argv[++i];
                HttpBaseUrl parsed_http;
                std::string why;
                if (!parse_http_base_url(raw, parsed_http, why)) {
                    if (cfg.startup_error.empty()) cfg.startup_error = "--map-server " + raw + ": " + why;
                } else if (!is_http_origin_allowed(parsed_http)) {
                    if (cfg.startup_error.empty()) cfg.startup_error = "--map-server " + raw + ": unencrypted http:// is only allowed for loopback addresses in development builds";
                } else {
                    const std::string normalized = format_http_base_url(parsed_http);
                    if (!is_url_allowed_in_build(normalized)) {
                        if (cfg.startup_error.empty()) cfg.startup_error = "--map-server " + raw + ": only https://play.playants.org is allowed in release builds";
                    } else {
                        cfg.map_server_url = normalized;
                    }
                }
            }
        } else if (std::strcmp(argv[i], "--map-cache") == 0) {
            if (i + 1 >= argc || argv[i + 1][0] == '\0') {
                if (cfg.startup_error.empty()) cfg.startup_error = "--map-cache needs a directory path";
                if (i + 1 < argc) ++i;
            } else {
                cfg.map_cache_dir = argv[++i];
            }
        } else if (std::strcmp(argv[i], "--canyon-demo") == 0 || std::strcmp(argv[i], "--volcano-demo") == 0) {
            cfg.default_map_path = std::strcmp(argv[i], "--volcano-demo") == 0 ? "assets/maps/VOLCANO.LVL"
                                                                                : "assets/maps/GRANDCANYON.LVL";
            cfg.start_in_map_select = false;
            mode_given = direct_match = true;
        } else if (std::strcmp(argv[i], "--map") == 0 && i + 1 < argc) {
            cfg.default_map_path = argv[++i];
            cfg.start_in_map_select = false;
            mode_given = direct_match = true;
        } else if (std::strcmp(argv[i], "--settings") == 0 && i + 1 < argc) {
            cfg.settings_path = argv[++i];
        } else if (std::strcmp(argv[i], "--seed") == 0 && i + 1 < argc) {
            long long seed = 0;
            if (whole_number(argv[++i], 0, 4294967295LL, seed)) cfg.random_seed = static_cast<uint32_t>(seed);
            else refuse_number(cfg, "--seed", argv[i], "a whole number from 0 to 4294967295");
        } else if (std::strcmp(argv[i], "--fullscreen") == 0 || std::strcmp(argv[i], "--borderless") == 0) {
            cfg.fullscreen = true;
            cfg.fullscreen_given = true;
            cfg.display_mode = game_menu::DisplayMode::Borderless;
            cfg.display_mode_given = true;
        } else if (std::strcmp(argv[i], "--windowed") == 0) {
            cfg.fullscreen = false;
            cfg.fullscreen_given = true;
            cfg.display_mode = game_menu::DisplayMode::Windowed;
            cfg.display_mode_given = true;
        } else if (std::strcmp(argv[i], "--display-mode") == 0) {
            game_menu::DisplayMode parsed_mode = game_menu::DisplayMode::Borderless;
            if (i + 1 >= argc || !game_menu::parse_display_mode(argv[i + 1], parsed_mode)) {
                if (cfg.startup_error.empty()) cfg.startup_error = "--display-mode needs windowed, borderless or fullscreen";
                if (i + 1 < argc) ++i;
            } else {
                ++i;
                cfg.display_mode = parsed_mode;
                cfg.display_mode_given = true;
                cfg.fullscreen_given = true;
                cfg.fullscreen = (parsed_mode != game_menu::DisplayMode::Windowed);
            }
        } else if (std::strcmp(argv[i], "--screenshot") == 0 && i + 1 < argc) {
            cfg.screenshot_path = argv[++i];
            mode_given = true;
        } else if (std::strcmp(argv[i], "--frames") == 0 && i + 1 < argc) {
            long long frames = 0;
            if (whole_number(argv[++i], 0, INT_MAX, frames)) cfg.screenshot_frames = static_cast<int>(frames);
            else refuse_number(cfg, "--frames", argv[i], "a whole number of frames");
        } else if (std::strcmp(argv[i], "--select-ant") == 0 && i + 1 < argc) {
            long long ant = 0;
            if (whole_number(argv[++i], -1, INT_MAX, ant)) cfg.select_ant_id = static_cast<int>(ant);
            else refuse_number(cfg, "--select-ant", argv[i], "the number of an ant");
            mode_given = true;
        } else if (std::strcmp(argv[i], "--emote") == 0 && i + 1 < argc) {
            long long kind = 0;
            if (whole_number(argv[++i], 1, 4, kind)) cfg.emote_kind = static_cast<int>(kind);
            else refuse_number(cfg, "--emote", argv[i], "an emote number from 1 to 4");
        } else if (std::strcmp(argv[i], "--emote-lead") == 0 && i + 1 < argc) {
            long long lead = 0;
            if (whole_number(argv[++i], 1, 100000, lead)) cfg.emote_lead_frames = static_cast<int>(lead);
            else refuse_number(cfg, "--emote-lead", argv[i], "a whole number of frames");
        } else if (std::strcmp(argv[i], "--emote-lineup") == 0) {
            cfg.emote_lineup = true;
        } else if (std::strcmp(argv[i], "--select-base") == 0 && i + 1 < argc) {
            long long team = 0;
            if (whole_number(argv[++i], -1, INT_MAX, team)) cfg.select_base_team = static_cast<int>(team);
            else refuse_number(cfg, "--select-base", argv[i], "the number of a team");
            mode_given = true;
        } else if (std::strcmp(argv[i], "--open-menu") == 0) {
            cfg.open_menu = true;
            cfg.start_in_map_select = false;
            mode_given = direct_match = true;
        } else if (std::strcmp(argv[i], "--show-grid") == 0) {
            cfg.show_tile_grid = true;
        } else if (std::strcmp(argv[i], "--map-select") == 0) {
            cfg.start_in_map_select = true;
            mode_given = true;                                                 // "start on the setup screen": today's start, without the menu
        } else if (std::strcmp(argv[i], "--player") == 0 && i + 1 < argc) {
            long long player = 0;
            if (whole_number(argv[++i], 0, 255, player)) cfg.local_player_id = static_cast<uint8_t>(player);
            else refuse_number(cfg, "--player", argv[i], "a number from 0 to 255");
            mode_given = true;
        } else if (std::strcmp(argv[i], "--scorecard") == 0) {
            cfg.show_scorecard = true;
            cfg.start_in_map_select = false;
            mode_given = direct_match = true;
        } else if (std::strcmp(argv[i], "--name") == 0 && i + 1 < argc) {
            cfg.player_name = argv[++i];                                       // this player's name: the room, the HUD, chat, the results
        } else if (std::strcmp(argv[i], "--name-pass") == 0 && i + 1 < argc) {
            cfg.name_pass = argv[++i];                                         // the hub's pass for --name (a page puts it there); a text that is no pass is ignored by the Hello
        } else if (std::strcmp(argv[i], "--team-name") == 0 && i + 2 < argc) {   // --team-name <0-3> <name>, for a local game
            const int team = std::atoi(argv[i + 1]);
            if (team >= 0 && team < 4) cfg.team_names[static_cast<size_t>(team)] = argv[i + 2];
            i += 2;
        } else if (argv[i][0] == '-' && argv[i][1] == 'N' && argv[i][2] >= '0' && argv[i][2] <= '3') {
            cfg.team_names[static_cast<size_t>(argv[i][2] - '0')] = argv[i] + 3;   // the original's -N<team><name>
        } else if (std::strncmp(argv[i], "-pnum=", 6) == 0 || std::strncmp(argv[i], "-pnum:", 6) == 0) {
            const int team = std::atoi(argv[i] + 6);                           // the original's local team (its own spelling has the colon, 0x1047134)
            if (team >= 0 && team < 4) cfg.local_player_id = static_cast<uint8_t>(team);
            mode_given = true;
        } else if (std::strcmp(argv[i], "--host") == 0) {
            cfg.net_role = ApplicationConfig::NetRole::Host;
            mode_given = true;
            if (i + 1 < argc && argv[i + 1][0] >= '0' && argv[i + 1][0] <= '9') {   // an optional port
                long long port = 0;
                if (whole_number(argv[++i], 0, 65535, port)) cfg.net_port = static_cast<uint16_t>(port);
                else refuse_number(cfg, "--host", argv[i], "a port from 0 to 65535, or none");
            }
        } else if (std::strcmp(argv[i], "--join") == 0 && i + 1 < argc) {
            cfg.net_role = ApplicationConfig::NetRole::Join;
            mode_given = true;
            std::string target = argv[++i];                                    // host or host:port
            const size_t colon = target.rfind(':');
            if (colon != std::string::npos && target.find(':') == colon) {
                long long port = 0;
                if (whole_number(target.c_str() + colon + 1, 1, 65535, port)) cfg.net_port = static_cast<uint16_t>(port);
                else refuse_number(cfg, "--join", target.c_str(), "HOST or HOST:PORT with a port from 1 to 65535");
                target.resize(colon);
            }
            if (ants::RELEASE_BUILD) {
                if (cfg.startup_error.empty()) cfg.startup_error = "--join " + target + ": direct TCP joins are disabled in release builds (only wss://play.playants.org/ws is permitted)";
            } else if (net::is_non_canonical_ipv4(target)) {
                if (cfg.startup_error.empty()) cfg.startup_error = "--join " + target + ": non-canonical IPv4 host literals are not allowed";
            }
            cfg.net_address = target;
        } else if (std::strcmp(argv[i], "--join-url") == 0 && i + 1 < argc) {
            cfg.net_role = ApplicationConfig::NetRole::Join;
            mode_given = true;
            cfg.net_url = argv[++i];                                           // through a game server's WebSocket door: wss:// (or loopback-only ws://127.0.0.1 / ws://localhost)
#ifndef __EMSCRIPTEN__
            net::WssUrl parsed_url;                                            // remote hosts require wss://; loopback ws:// is allowed for local dev; the one written form is what the rejoin keys call the server
            std::string url_why;
            if (!net::parse_wss_url(cfg.net_url, parsed_url, url_why)) {
                if (cfg.startup_error.empty()) cfg.startup_error = "--join-url " + cfg.net_url + ": " + url_why;
            } else {
                const std::string normalized = net::wss_url_text(parsed_url);
                if (!is_url_allowed_in_build(normalized)) {
                    if (cfg.startup_error.empty()) cfg.startup_error = "--join-url " + cfg.net_url + ": local/loopback server addresses are disabled in release builds";
                } else {
                    cfg.net_url = normalized;
                }
            }
#else
            if (!is_url_allowed_in_build(cfg.net_url)) {
                if (cfg.startup_error.empty()) cfg.startup_error = "--join-url " + cfg.net_url + ": local/loopback server addresses are disabled in release builds";
            }
#endif
        } else if (std::strcmp(argv[i], "--port") == 0 && i + 1 < argc) {
            long long port = 0;
            if (whole_number(argv[++i], 0, 65535, port)) cfg.net_port = static_cast<uint16_t>(port);
            else refuse_number(cfg, "--port", argv[i], "a port from 0 to 65535");
        } else if (std::strcmp(argv[i], "--loopback") == 0) {
            cfg.net_loopback_only = true;
        } else if (std::strcmp(argv[i], "--lan-port") == 0 && i + 1 < argc) {
            long long port = 0;
            if (whole_number(argv[++i], 0, 65535, port)) cfg.lan_port = static_cast<uint16_t>(port);
            else refuse_number(cfg, "--lan-port", argv[i], "a port from 0 to 65535 (0: not announced)");
        } else if (std::strcmp(argv[i], "--no-lan") == 0) {
            cfg.lan_port = 0;                                                  // the room is not announced on the local network
        } else if (std::strcmp(argv[i], "--room") == 0 && i + 1 < argc) {
            const std::string code = argv[++i];
            if (net::valid_room_code(code)) cfg.net_room = code;               // letters, digits, '_' and '-' (up to 32); anything else is ignored
            mode_given = true;
        } else if (std::strcmp(argv[i], "--token") == 0 && i + 1 < argc) {
            cfg.net_token = argv[++i];
            mode_given = true;
        } else if (std::strcmp(argv[i], "--seat-key") == 0) {
            if (i + 1 >= argc) {
                if (cfg.startup_error.empty()) cfg.startup_error = "--seat-key needs a 32-character hexadecimal seat key";
            } else {
                const std::string hex = argv[++i];
                net::SeatKey parsed_key{};
                if (!rejoin_key_from_hex(hex, parsed_key)) {
                    if (cfg.startup_error.empty()) cfg.startup_error = "--seat-key needs a valid non-zero 32-character hexadecimal seat key";
                } else {
                    cfg.net_seat_key_hex = rejoin_key_hex(parsed_key);
                }
                mode_given = true;
            }
        } else if (std::strcmp(argv[i], "--seat") == 0 && i + 1 < argc) {
            const int seat = std::atoi(argv[++i]);                             // the color to sit in: 0 green, 1 red, 2 blue, 3 black
            if (seat >= 0 && seat < 4) cfg.net_seat = static_cast<uint8_t>(seat);
            mode_given = true;
        } else if (std::strcmp(argv[i], "--launch-sync") == 0) {
            cfg.launch_sync = true;
            mode_given = true;
        } else if (std::strcmp(argv[i], "--start-when") == 0 && i + 1 < argc) {
            const int players = std::atoi(argv[++i]);                          // a test hook: the leader of a server's room presses START once this many players are in
            if (players >= 1 && players <= 4) cfg.net_start_when = static_cast<uint8_t>(players);       // (1: a leader with --fill-bots starts alone)
        } else if (std::strcmp(argv[i], "--room-map") == 0) {                  // the create block of a join (protocol 15): the room that the server makes if it has none of the code
            if (i + 1 >= argc) {
                if (cfg.startup_error.empty()) cfg.startup_error = "--room-map needs a map: one of tiny, small, medium, gauntlet, treasure, islands, or a file name of the server's maps (TREASURE.LVL)";
            } else {
                const std::string file = room_map_file(argv[++i]);
                if (!net::valid_map_name(file)) {
                    if (cfg.startup_error.empty()) cfg.startup_error = "--room-map " + std::string(argv[i]) + ": not a map name (a word like treasure, or a file name that ends in .LVL and has none of / \\ : * ? \" < > | in it)";
                } else {
                    if (!cfg.net_create) cfg.net_create.emplace();
                    cfg.net_create->map_name = file;
                }
            }
        } else if (std::strcmp(argv[i], "--room-seats") == 0) {
            const std::string text = i + 1 < argc ? argv[i + 1] : "";
            const int seats = text.size() == 1 && text[0] >= '2' && text[0] <= '4' ? text[0] - '0' : 0;      // (one digit: "3x" and "2.5" are no number of seats)
            if (i + 1 >= argc || seats == 0) {
                if (cfg.startup_error.empty()) cfg.startup_error = "--room-seats needs 2, 3 or 4";
                if (i + 1 < argc) ++i;
            } else {
                ++i;
                if (!cfg.net_create) cfg.net_create.emplace();
                cfg.net_create->seats = static_cast<uint8_t>(seats);
            }
        } else if (std::strcmp(argv[i], "--room-teams") == 0) {
            LocalTeams teams;
            std::string why;
            if (i + 1 >= argc) {
                if (cfg.startup_error.empty()) cfg.startup_error = "--room-teams needs ffa or two seats like 0+1";
            } else if (!parse_local_teams(argv[++i], teams, why)) {
                if (cfg.startup_error.empty()) cfg.startup_error = "--room-teams " + std::string(argv[i]) + ": " + why;
            } else {
                if (!cfg.net_create) cfg.net_create.emplace();
                cfg.net_create->set_teams(teams);
            }
        } else if (std::strcmp(argv[i], "--room-leader-start") == 0) {         // a full room waits for its leader's START
            if (!cfg.net_create) cfg.net_create.emplace();
            cfg.net_create->flags = static_cast<uint8_t>(cfg.net_create->flags | net::kCreateLeaderStarts);
        } else if (std::strcmp(argv[i], "--platform") == 0) {                  // what this game tells the room about itself (protocol 15)
            if (i + 1 >= argc || !net::parse_platform(argv[i + 1], cfg.net_platform)) {
                if (cfg.startup_error.empty()) cfg.startup_error = "--platform needs windows, macos, linux, android, ios or other (browser-windows, ... for a game in a web page)";
                if (i + 1 < argc) ++i;
            } else {
                ++i;
            }
        } else if (std::strcmp(argv[i], "--fill-bots") == 0) {                // the bots that this player's START seats in the empty seats of its room (protocol 11; a level for each seat since 13)
            if (i + 1 >= argc) {
                if (cfg.startup_error.empty()) cfg.startup_error = "--fill-bots needs none, easy, medium or hard (or four of them, one for each seat: none,none,easy,hard)";
            } else {
                std::string why;
                if (!net::parse_fill_plan(argv[++i], cfg.fill_bots, why) && cfg.startup_error.empty()) cfg.startup_error = "--fill-bots " + std::string(argv[i]) + ": " + why;
            }
        } else if (std::strcmp(argv[i], "--say") == 0 && i + 1 < argc) {
            cfg.net_say = argv[++i];                                           // a test hook: a line to say in the waiting room
        } else if (std::strcmp(argv[i], "--title") == 0 && i + 1 < argc) {
            cfg.title = argv[++i];
        } else if (std::strcmp(argv[i], "--window-pos") == 0 && i + 1 < argc) {
            cfg.has_window_pos = parse_pair(argv[++i], cfg.window_x, cfg.window_y);
        } else if (std::strcmp(argv[i], "--window-size") == 0) {                    // --window-size WxH or W,H (at least 320x240); anything else is refused, as --aspect's is
            int32_t w = 0;
            int32_t h = 0;
            std::string why;
            if (i + 1 >= argc) {
                if (cfg.startup_error.empty()) cfg.startup_error = "--window-size needs WIDTHxHEIGHT or WIDTH,HEIGHT (for example 1280x720)";
            } else if (parse_window_size(argv[++i], w, h, why)) {
                cfg.has_window_size = true;
                cfg.window_w = w;
                cfg.window_h = h;
            } else if (cfg.startup_error.empty()) {
                cfg.startup_error = "--window-size " + why;
            }
        } else if (std::strcmp(argv[i], "--grid") == 0 && i + 1 < argc) {
            if (!parse_grid(argv[++i], cfg.grid_cols, cfg.grid_rows)) cfg.grid_cols = cfg.grid_rows = 0;
        } else if (std::strcmp(argv[i], "--cell") == 0 && i + 1 < argc) {
            cfg.grid_cell = std::max(0, std::atoi(argv[++i]));
        } else if (std::strcmp(argv[i], "--display") == 0 && i + 1 < argc) {
            cfg.display_index = std::max(-1, std::atoi(argv[++i]));
        } else if (std::strcmp(argv[i], "--audio-focus") == 0) {
            cfg.audio_follows_focus = true;
        } else if (std::strcmp(argv[i], "--server") == 0) {                    // the game server of the start menu's Join and Host: wss://HOST[/PATH] or HOST[:PORT]
            ServerAddress parsed;
            std::string why;
            if (i + 1 >= argc) {
                if (cfg.startup_error.empty()) cfg.startup_error = "--server needs HOST[:PORT] or wss://HOST/ws, e.g. --server wss://play.playants.org/ws";
            } else {
                cfg.server = argv[++i];
                if (!parse_server(cfg.server, parsed, why)) {
                    if (cfg.startup_error.empty()) cfg.startup_error = "--server " + cfg.server + ": " + why;
                } else if (!is_server_allowed_in_build(parsed)) {
                    if (cfg.startup_error.empty()) cfg.startup_error = "--server " + cfg.server + ": non-production and local/loopback server addresses are disabled in release builds";
                }
            }
        } else if (std::strcmp(argv[i], "--preview-browser") == 0 || std::strcmp(argv[i], "--preview-room") == 0) {
            cfg.lobby_preview = std::strcmp(argv[i], "--preview-room") == 0 ? 2 : 1;
            menu_forced = true;
        } else if (std::strcmp(argv[i], "--start-menu") == 0) {                // forces the start menu (also headless, with --screenshot: the tests and the screenshots)
            menu_forced = true;
        } else if (std::strcmp(argv[i], "--aspect") == 0) {                      // --aspect NAME: a name of the shape table (canvas_layout.hpp kAspectTable)
            std::string why;
            if (i + 1 >= argc) {
                if (cfg.startup_error.empty()) cfg.startup_error = "--aspect needs " + aspect_names(" or ");
            } else if (parse_aspect(argv[++i], cfg.aspect, why)) {
                cfg.aspect_given = true;
            } else if (cfg.startup_error.empty()) {
                cfg.startup_error = "--aspect " + why;
            }
        } else if (std::strcmp(argv[i], "--show-ping") == 0) {                   // --show-ping on | off: "ping NN ms" in the corner of a network game (latency_corner.hpp)
            if (i + 1 >= argc || !parse_switch(argv[i + 1], cfg.show_ping)) {
                if (cfg.startup_error.empty()) cfg.startup_error = "--show-ping needs on or off";
                if (i + 1 < argc) ++i;
            } else {
                ++i;
                cfg.show_ping_given = true;
            }
        } else if (std::strcmp(argv[i], "--show-fps") == 0) {                    // --show-fps on | off: the frame rate and its graph in the corner of the screen
            if (i + 1 >= argc || !parse_switch(argv[i + 1], cfg.show_fps)) {
                if (cfg.startup_error.empty()) cfg.startup_error = "--show-fps needs on or off";
                if (i + 1 < argc) ++i;
            } else {
                ++i;
                cfg.show_fps_given = true;
            }
        } else if (std::strcmp(argv[i], "--zoom") == 0) {                        // --zoom 0.05 .. 16: the zoom of the map view that a match starts with, the nearest level that its map offers (view_zoom.hpp)
            std::string why;
            if (i + 1 >= argc) {
                if (cfg.startup_error.empty()) cfg.startup_error = "--zoom needs a number from 0.05 to 16";
            } else if (zoom::parse_level(argv[++i], cfg.zoom, why, zoom::kIn3D)) {
                cfg.zoom_given = true;
            } else if (cfg.startup_error.empty()) {
                cfg.startup_error = "--zoom " + why;
            }
        } else if (std::strcmp(argv[i], "--bot") == 0) {                       // a computer player: --bot SEAT[:SPEC], repeatable (docs/BOTS.md)
            mode_given = true;
            ai::BotSpec spec;
            std::string why;
            if (i + 1 >= argc) {
                if (cfg.startup_error.empty()) cfg.startup_error = "--bot needs SEAT[:SPEC], e.g. --bot 1:hard";
            } else if (ai::parse_bot_spec(argv[++i], spec, why)) {
                cfg.bots.push_back(spec);
            } else if (cfg.startup_error.empty()) {
                cfg.startup_error = "--bot " + std::string(argv[i]) + ": " + why;
            }
        } else if (std::strcmp(argv[i], "--bot-trace") == 0) {                 // deterministic JSONL bot decision telemetry (docs/BOT_TACTICS.md)
            if (i + 1 >= argc || argv[i + 1][0] == '\0') {
                if (cfg.startup_error.empty()) cfg.startup_error = "--bot-trace needs a file path";
                if (i + 1 < argc) ++i;
            } else {
                cfg.bot_trace_path = argv[++i];
            }
        } else if (std::strcmp(argv[i], "--teams") == 0) {                     // the teams of a game on this computer: ffa | A+B (docs/BOT_PLAY.md, "Alliances")
            std::string why;
            if (i + 1 >= argc) {
                if (cfg.startup_error.empty()) cfg.startup_error = "--teams needs ffa or two seats like 0+1";
            } else if (!parse_local_teams(argv[++i], cfg.teams, why) && cfg.startup_error.empty()) {
                cfg.startup_error = "--teams " + std::string(argv[i]) + ": " + why;
            }
        } else if (std::strcmp(argv[i], "--game-mode") == 0) {                 // the rules of the games this machine makes: highest-score (the original's) | 187 (ApplicationConfig::game_mode)
            if (i + 1 >= argc) {
                if (cfg.startup_error.empty()) cfg.startup_error = "--game-mode needs highest-score or 187";
            } else if (net::parse_game_mode_name(argv[++i], cfg.game_mode)) {
                cfg.game_mode_given = true;
            } else if (cfg.startup_error.empty()) {
                cfg.startup_error = "--game-mode " + std::string(argv[i]) + ": the game types are highest-score and 187";
            }
        } else if (std::strcmp(argv[i], "--replay") == 0 && i + 1 < argc) {   // the match of a .antsrep file (ApplicationConfig::replay_path)
            cfg.replay_path = argv[++i];
            cfg.start_in_map_select = false;
            mode_given = direct_match = true;
        } else if (std::strcmp(argv[i], "--replay-live") == 0) {               // the file of --replay is a copy of a match that is still going on (ApplicationConfig::replay_live)
            cfg.replay_live = true;
        } else if (std::strcmp(argv[i], "--start-card-seconds") == 0) {        // the countdown card of a game on this computer, in whole seconds (ApplicationConfig::start_card_seconds)
            cfg.start_card_seconds_given = true;
            char* end = nullptr;
            const long n = i + 1 < argc ? std::strtol(argv[i + 1], &end, 10) : -1;
            if (i + 1 >= argc || end == argv[i + 1] || *end != '\0' || n < 0 || n > 60) {
                if (cfg.startup_error.empty()) cfg.startup_error = "--start-card-seconds needs a whole number from 0 to 60";
                if (i + 1 < argc) ++i;
            } else {
                cfg.start_card_seconds = static_cast<uint32_t>(n);
                ++i;
            }
        } else if (std::strcmp(argv[i], "--play") == 0) {                      // the setup screen's own START at its first visit (ApplicationConfig::play_at_once)
            cfg.play_at_once = true;
            mode_given = true;
        } else if (std::strcmp(argv[i], "--alone") == 0) {                     // a game for one: only the local player's seat plays (ApplicationConfig::alone)
            cfg.alone = true;
            mode_given = true;
        } else if (std::strcmp(argv[i], "--tutorial") == 0) {                  // offline 3D Interactive Tutorial on assets/tutorial/TUTORIAL.LVL
            cfg.tutorial = true;
            cfg.start_in_map_select = false;
            mode_given = direct_match = true;
        }
    }
#if !defined(__EMSCRIPTEN__)
    {                                                                                          // (a package's own folder, when the working folder has no data: data_root.hpp)
        std::string unusable;
        if (const std::string root = find_data_root({}, program_folder(), &unusable); !root.empty()) {
            cfg.use_data_root(root);
        } else if (!unusable.empty() && cfg.startup_error.empty()) {
            cfg.startup_error = "The game's data is in " + unusable + ", but a folder name with a letter outside A to Z cannot be used yet (Windows reads such a name in two ways). "
                                "Move the whole game folder to a path with plain letters only, for example C:\\Games\\Ants, and start it there.";
        }
    }
#endif
    if (cfg.tutorial && cfg.startup_error.empty() &&
        (cfg.net_role != ApplicationConfig::NetRole::None || !cfg.net_room.empty() || !cfg.replay_path.empty() || !cfg.bots.empty() || cfg.alone || cfg.play_at_once || cfg.fog_of_war)) {
        cfg.startup_error = "--tutorial runs offline solo training: it cannot be combined with --host, --join, --join-url, --room, --replay, --bot, --alone, --play or --fog.";
    }
    if (!cfg.replay_path.empty() && cfg.startup_error.empty() && (cfg.net_role != ApplicationConfig::NetRole::None || !cfg.bots.empty() || cfg.alone || cfg.play_at_once)) {
        cfg.startup_error = "--replay shows a recorded match: it cannot be combined with --host, --join, --join-url, --bot, --alone or --play.";
    }
    if (cfg.replay_live && cfg.replay_path.empty() && cfg.startup_error.empty()) cfg.startup_error = "--replay-live follows the file of --replay: it needs --replay FILE.";
    if (cfg.game_mode_given && cfg.startup_error.empty()) {      // the mode is the choice of whoever makes the game: this machine for a game of its own and for the room of --host, nobody else's
        if (!cfg.replay_path.empty()) cfg.startup_error = "--game-mode cannot be combined with --replay: the file says which game was played.";
        else if (cfg.net_role == ApplicationConfig::NetRole::Join || !cfg.net_room.empty() || cfg.net_create) cfg.startup_error = "--game-mode is the choice of the room's host: it cannot be used with --join, --join-url, --room or the --room-* options of a room that a server makes.";
    }
    if (cfg.alone && !cfg.bots.empty() && cfg.startup_error.empty()) cfg.startup_error = "--alone cannot be used with --bot: a game for one has no other player.";
    if (cfg.play_at_once) cfg.start_in_map_select = true;                      // (--map names the map; it would start it at once, without the screens and without the START's own path)
    // Interactive launches default to Gl2dBackend unless --backend gpu|sdl was explicitly requested; --headless always locks to Sdl2dBackend.
    if (cfg.headless) {
        cfg.gl_backend = false;
        cfg.gpu_backend = false;
    } else if (!backend_explicit) {
        cfg.gl_backend = true;
        cfg.gpu_backend = false;
    }
#if !defined(__EMSCRIPTEN__)
    // Interactive desktop launches default to a 10-second pre-match countdown card (matching solo server rooms & web) unless overridden.
    if (!cfg.headless && !cfg.start_card_seconds_given && !cfg.tutorial && cfg.startup_error.empty()) {
        cfg.start_card_seconds = 10u;
    }
    if (menu_forced) {
        // The menu comes first and chooses the match: an option that starts a match or a room at once cannot be combined with it, nor can --alone, which decides who plays (the menu's Single player does)
        if ((direct_match || cfg.net_role != ApplicationConfig::NetRole::None) && cfg.startup_error.empty()) {
            cfg.startup_error = "--start-menu cannot be combined with --map, --open-menu, --scorecard, --host, --join or --join-url: they start a match or a room at once";
        } else if (cfg.alone && cfg.startup_error.empty()) {
            cfg.startup_error = "--start-menu cannot be combined with --alone: the menu's Single player chooses who plays.";
        }
        cfg.start_menu = true;
    } else {
        cfg.start_menu = !mode_given;
    }
#else
    (void)mode_given;                                                          // the browser build never shows the menu (its page has its own controls)
    (void)menu_forced;
    (void)direct_match;
#endif
    return cfg;
}

} // namespace ants::app
