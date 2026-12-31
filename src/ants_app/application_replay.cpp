// Replays in the application (replay.hpp, docs/REPLAYS.md): the recorder is made when a match begins and watches it: every command that the engine is given and every tick that it runs (a game on this
// computer: LocalSink, update_simulation and confirm_quit; a match of the network: the lock-step runner's tap, attach_net). When the match is over the file is made and the desktop game writes it into the
// `replays` folder beside its settings file. The web page keeps none: the games it plays in rooms are recorded by the game server (docs/REPLAYS.md). Nothing here changes what the engine does.

#include <cmath>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <iostream>

#include "ants_app/application.hpp"
#include "ants_app/potg_overlay_3d.hpp"
#include "ants_app/scorecard_3d.hpp"
#include "ants_app/version.hpp"
#include "ants_replay/player.hpp"

#if defined(__EMSCRIPTEN__)
#include <emscripten.h>
#endif

namespace ants::app {

namespace {

namespace fs = std::filesystem;

/// A match that is left before its end is kept when it ran this long (a minute) or when the player at this machine gave an order in it
constexpr uint32_t kLeftMatchKeptTurns = 60 * net::kTurnsPerSecond;

/// A text for the head of a file: printable ASCII only (a letter outside it, a control character and the byte that a cut leaves of a multi-byte letter each become a '?': the reader refuses any other text), at most `limit` characters
std::string head_text(const std::string& raw, size_t limit) {
    std::string out;
    for (const char c : raw) {
        if (out.size() >= limit) break;
        const unsigned char u = static_cast<unsigned char>(c);
        out.push_back(u >= 0x20 && u <= 0x7E ? c : '?');
    }
    return out;
}

/// What a match's file is called: "ants-TREASURE-20261006-143209.antsrep" (the map, then the computer's date and time when the match ended). The map's name keeps its letters, digits, '_' and '-': whatever
/// a map is called, the name is safe on every system.
std::string replay_file_name(const std::string& map_name, std::time_t when) {
    std::string stem = map_name.size() > 4 ? map_name.substr(0, map_name.size() - 4) : map_name;      // (without ".LVL")
    for (char& c : stem) {
        const bool safe = (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_' || c == '-';          // (ASCII only, whatever the locale)
        if (!safe) c = '_';
    }
    char stamp[32] = {0};
    if (const std::tm* local = std::localtime(&when)) std::strftime(stamp, sizeof(stamp), "%Y%m%d-%H%M%S", local);
    return "ants-" + stem + "-" + stamp + ".antsrep";
}

/// The HUD's orders while a replay is watched: nowhere (a null sink would apply them to the engine, hud.hpp submit_command)
class DiscardSink final : public sim::CommandSink {
public:
    sim::CommandResult submit(const sim::Command&) override { return sim::CommandResult{}; }     // (status Ignored: nothing to do, no ant to answer)
};

// Shared Play of the Game time-remapping constants (20 turns = 1.0 s).
// Kill turns fire at RemoveAnt (after ~34-46 turns of melee swing + knockback flight + death clip),
// while Thief raid turns fire at the start of the 70-turn infiltrate/emerge clip (atcr501).
constexpr uint32_t kPotgPreRollTurns = 58u;               // 2.90 s approach before first beat
constexpr uint32_t kPotgOutroTurns = 42u;                 // 2.10 s hold after final kill/blast beat
constexpr uint32_t kPotgHeistOutroTurns = 92u;            // 4.60 s for pure Thief heist (full 70t dive + 1.1s emerge hold)
constexpr uint32_t kPotgMaxClipTurns = 128u * MatchReport::kTurnsPerSecond;
constexpr double kPotgBeatPreTurns = 30.0;                // 1.50 s before beat (see swing, hit, flight, and death)
constexpr double kPotgBeatPostTurns = 38.0;               // 1.90 s after beat (see full death / thief dive-emerge)
constexpr double kPotgRampTurns = 8.0;                    // 0.40 s smooth cubic Hermite ease
constexpr double kPotgDramaticPreTurns = 20.0;            // 1.00 s before dramatic beat locked at 0.50x
constexpr double kPotgDramaticPostHold = 16.0;            // 0.80 s (1.60 s wall) dramatic 0.50x hold after beat
constexpr double kPotgStandardPostHold = 22.0;            // 1.10 s (1.47 s wall) standard 0.75x hold after beat
constexpr double kPotgLiveAnimRadiusPx = 12.0 * 32.0;     // 12-tile radius matching the 1.65x broadcast frame

double potg_smoothstep(double x) noexcept {
    const double u = std::clamp(x, 0.0, 1.0);
    return u * u * (3.0 - 2.0 * u);
}

/// The centre of each seat's hill, by seat: where a base alarm is
std::vector<AutoCamera::Point> hills_of(const sim::WorldState& world) {
    std::vector<AutoCamera::Point> out(sim::MAX_PLAYERS);
    for (const assets::AnthillSpawn& hill : world.anthills) {
        if (hill.team_id < out.size()) out[hill.team_id] = AutoCamera::Point{(static_cast<double>(hill.x) + 2.0) * 32.0, (static_cast<double>(hill.y) + 2.0) * 32.0};
    }
    return out;
}

/// How many turns a jump plays in one frame (a turn takes a few microseconds; the page shows the progress between frames)
#if defined(__EMSCRIPTEN__)
constexpr uint32_t kJumpTurnsPerFrame = 300;
#else
constexpr uint32_t kJumpTurnsPerFrame = 1500;
#endif
/// The speeds that the page may ask for, times 100 (a quarter of the normal speed to sixteen times it)
constexpr int kMinSpeed100 = 25;
constexpr int kMaxSpeed100 = 1600;

/// The turns that an engine has run
uint32_t turn_of(const sim::SimulationEngine& sim) noexcept { return static_cast<uint32_t>(sim.current_tick()); }

/// True when `later` is the match of `now` with at least as many turns: the same head (the start data and the game that made the file), and everything that `now` holds (the commands, the hashes) at the
/// same places. A copy of a match that is going on only grows; anything else is another match, or a file that cannot be trusted to continue this one.
bool continues(const replay::Replay& now, const replay::Replay& later) {
    const replay::Header& a = now.head;
    const replay::Header& b = later.head;
    if (a.format_version != b.format_version || a.engine_rules != b.engine_rules || a.sim_rules != b.sim_rules || a.game_version != b.game_version || a.build_id != b.build_id || a.venue != b.venue ||
        a.map_name != b.map_name || a.map_hash != b.map_hash || a.seed != b.seed || a.roster != b.roster || a.explored_start != b.explored_start || a.fog != b.fog || a.fog_mode != b.fog_mode || a.mode != b.mode || a.names != b.names || !(a.teams == b.teams) || a.recorder_seat != b.recorder_seat ||
        a.hash_period != b.hash_period) {
        return false;
    }
    if (later.total_turns < now.total_turns || later.commands.size() < now.commands.size() || later.hashes.size() < now.hashes.size()) return false;
    for (size_t i = 0; i < now.commands.size(); ++i) {
        if (now.commands[i].turn != later.commands[i].turn || !(now.commands[i].command == later.commands[i].command)) return false;
    }
    return std::equal(now.hashes.begin(), now.hashes.end(), later.hashes.begin());
}

/// A text for the page's JSON: printable ASCII and, when the whole text is a valid name (protocol 29: UTF-8 of the letters that a name may hold), those letters, with the backslash and the quote escaped
/// (the texts of a file are of that table already: the reader refuses any other); a byte that is none of it becomes a '?'
std::string json_text(const std::string& raw) {
    std::string out = "\"";
    const bool utf8 = net::valid_wire_name(raw, raw.size(), raw.size());
    for (const char c : raw) {
        const unsigned char u = static_cast<unsigned char>(c);
        if (c == '"' || c == '\\') out.push_back('\\');
        out.push_back((u >= 0x20 && u <= 0x7E) || (utf8 && u >= 0x80) ? c : '?');
    }
    out.push_back('"');
    return out;
}

/// Reads a replay file safely up to replay::kMaxFileBytesWithMap without unbounded memory allocation.
std::vector<uint8_t> read_bounded_replay_file(const std::string& path) {
    std::vector<uint8_t> bytes;
    if (path.empty()) return bytes;
    std::error_code ec;
    if (!fs::is_regular_file(path, ec)) return bytes;
    const uintmax_t sz = fs::file_size(path, ec);
    if (ec || sz == 0u || sz > replay::kMaxFileBytesWithMap) return bytes;
    std::ifstream in(path, std::ios::binary);
    if (!in) return bytes;
    bytes.resize(static_cast<size_t>(sz));
    in.read(reinterpret_cast<char*>(bytes.data()), static_cast<std::streamsize>(sz));
    const std::streamsize got = in.gcount();
    if (got <= 0) {
        bytes.clear();
        return bytes;
    }
    bytes.resize(static_cast<size_t>(got));
    char extra = 0;
    if (in.read(&extra, 1)) bytes.clear();  // grew beyond kMaxFileBytesWithMap while reading
    return bytes;
}

}  // namespace

std::string Application::match_over_json(const std::string& room, uint8_t seat, const net::StartMsg& start, const sim::MatchResult& result) {
    std::string out = "{\"room\":" + json_text(room) + ",\"seat\":" + std::to_string(static_cast<unsigned>(seat)) + ",\"map\":" + json_text(start.map_name) +
                      ",\"mode\":" + std::to_string(static_cast<unsigned>(start.mode)) + ",\"names\":[";
    for (uint8_t p = 0; p < sim::MAX_PLAYERS; ++p) out += std::string(p == 0 ? "" : ",") + json_text(((start.roster >> p) & 1u) != 0 ? start.names[p] : std::string());
    out += "],\"rows\":[";
    const std::vector<sim::ResultRow> rows = result.rows(sim::PLAYER_NEUTRAL);
    for (size_t i = 0; i < rows.size(); ++i) {
        const sim::ResultRow& r = rows[i];
        out += std::string(i == 0 ? "" : ",") + "{\"seats\":[" + std::to_string(static_cast<unsigned>(r.first)) +
               (r.has_second() ? "," + std::to_string(static_cast<unsigned>(r.second)) : std::string()) +
               (r.has_third() ? "," + std::to_string(static_cast<unsigned>(r.third)) : std::string()) +
               "],\"score\":" + std::to_string(r.score) + ",\"won\":" + (result.is_winner(r.first) ? "true" : "false") + "}";
    }
    return out + "]}";
}

// The recording of a match begins (an earlier one that was not finished is dropped, and so is the last file).
// Both desktop and web builds record the lightweight turn stream in memory so Play of the Game Watch and Auto-Play
// work across local and online matches; only desktop writes `.antsrep` files to disk (offer_replay).
void Application::begin_recording(replay::Header head) {
    withdraw_replay();
    head.game_version = head_text(std::string(VERSION_STRING), replay::kMaxTextBytes);
    head.build_id = head_text(std::string(BUILD_ID), replay::kMaxTextBytes);
    for (std::string& name : head.names) name = net::clip_wire_name(name);                                // (a name is at most 32 characters of the table: protocol 29)
    recorder_ = std::make_unique<replay::Recorder>(std::move(head));
}

// The Start of a network match, as net_load_match has just applied it: the same data on every machine, so every machine's file holds the same match (the seat that wrote it is the only difference)
void Application::begin_net_recording() {
    recorder_.reset();
    live_stats_.start(sim_);                                                 // (the count of the numbers of the results: from the first turn, with or without a file; the web build keeps none)
    const net::StartMsg& start = net_->start_info();
    replay::Header head;
    head.venue = "network game";
    head.map_name = start.map_name;
    head.map_hash = start.map_hash;
    head.seed = start.seed;
    head.roster = start.roster;
    head.explored_start = start.explored_start;
    head.fog = start.fog;
    head.fog_mode = start.fog ? static_cast<uint8_t>(sim_.fog_mode()) : uint8_t{0};
    head.set_mode(start.mode);
    head.lighting = start.lighting;
    head.custom_colors = start.custom_colors;
    for (uint8_t p = 0; p < sim::MAX_PLAYERS; ++p) head.names[p] = ((start.roster >> p) & 1u) != 0 ? start.names[p] : std::string();
    head.teams = start.teams();
    head.recorder_seat = net_->my_seat() < sim::MAX_PLAYERS ? net_->my_seat() : replay::kNoSeat;
    begin_recording(std::move(head));
}

// The match is over (check_match_over, once for each match) or is left (the player goes back to a menu, the connection is lost, the program ends): the file is made, kept and offered. A match that is left
// is kept when something happened in it, the player at this machine gave an order (the quit is one; the computer players' orders and the other machines' do not count) or a minute went by
// (docs/REPLAYS.md); one that is left at once leaves nothing. A recording that cannot be a file is dropped with a line on the console and the match goes on as it did.
void Application::finish_recording() {
    if (!sim_.is_match_over()) live_stats_.abandon();          // (a match that is left has no results: what was counted is dropped; the report of one that ended stays until the next begins)
    if (!recorder_) return;
    if (!sim_.is_match_over() && recorder_->own_commands() == 0 && recorder_->turns() < kLeftMatchKeptTurns) {
        recorder_.reset();
        return;
    }
    const std::string map_name = recorder_->replay().head.map_name;
    const bool ran = recorder_->turns() != 0;
    std::string error;
    std::vector<uint8_t> bytes = recorder_->finish(sim_, error);
    recorder_.reset();
    if (bytes.empty()) {
        if (ran) std::cerr << "[Application] This match is not kept as a replay: " << error << std::endl;       // (a match that ended before its first tick has nothing to keep)
        return;
    }
    last_replay_ = std::move(bytes);
    last_replay_name_ = replay_file_name(map_name, std::time(nullptr));
    offer_replay();
}

// The desktop game writes the file into the folder `replays` beside the settings file: the folder of --settings, else the per-user application folder (the one that has chat.txt); a run that has no settings
// file (a headless run: the tests') keeps nothing on disk. A file that is there is never replaced: a match that ends in the same second as another one gets "-2" (then "-3" ...), and the name that the
// application reports (last_replay_name) is the one that was written. The folder is never cleaned up: the game deletes nothing from it. The console says where the file went.
void Application::offer_replay() {
#if !defined(__EMSCRIPTEN__)
    constexpr int kMaxSameNameFiles = 10000;      // (how many files of one name a second can have: the next free "-2", "-3" ... is taken)
    const std::string settings = config_store_.location();
    if (settings.empty()) return;
    std::error_code ec;
    const fs::path folder = fs::path(settings).parent_path() / "replays";
    fs::create_directories(folder, ec);
    const std::string stem = last_replay_name_.substr(0, last_replay_name_.size() - 8);            // (without ".antsrep")
    fs::path file = folder / last_replay_name_;
    for (int n = 2; n <= kMaxSameNameFiles && fs::exists(file, ec); ++n) file = folder / (stem + "-" + std::to_string(n) + ".antsrep");
    if (fs::exists(file, ec)) {
        std::cerr << "[Application] The replay of this match could not be saved: every name like " << (folder / last_replay_name_).string() << " is taken" << std::endl;
        return;
    }
    std::ofstream out(file, std::ios::binary | std::ios::trunc);
    if (out) out.write(reinterpret_cast<const char*>(last_replay_.data()), static_cast<std::streamsize>(last_replay_.size()));
    out.close();
    if (!out) {
        fs::remove(file, ec);                                                                 // (a file that stops half way would read as a recording that was cut: none is better)
        std::cerr << "[Application] The replay of this match could not be saved to " << file.string() << std::endl;
        return;
    }
    last_replay_name_ = file.filename().string();
    std::cerr << "[Application] Replay saved: " << file.string() << std::endl;
#endif
}

// A match begins: the file of the last one is let go
void Application::withdraw_replay() {
    last_replay_.clear();
    last_replay_name_.clear();
}

// ------------------------------------------------------------------------------------------------
// Watching a replay (ApplicationConfig::replay_path, docs/REPLAYS.md "Watching"): the game shows the match that a file holds. The engine is set up as the match began (replay::begin_match, without the
// Fog of War: a recording has no point of view, and the fog is no part of any hash), the orders of the file go in at their turns, the HUD's own orders are discarded. The page's bar drives it through
// replay_control. A file that cannot be shown leaves the game idle with a failure that the page tells the player.
// ------------------------------------------------------------------------------------------------

// init: the file is read and checked before anything is opened, so that every way it can fail ends in a failure of the replay, never in a game that does not start
void Application::prepare_replay() {
    replay_mode_ = true;
    const std::vector<uint8_t> bytes = read_bounded_replay_file(config_.replay_path);
    load_replay(bytes);
}

// The bytes of a recording are decoded and checked (the rules, the map, the roster): the file is shown, or replay_failure_ says why not
void Application::load_replay(const std::vector<uint8_t>& bytes) {
    replay_stats_pass_.reset();
    replay_activity_curve_.clear();
    replay_activity_built_turns_ = 0u;
    replay_failure_ = ReplayFailure::None;
    replay_failure_text_.clear();
    replay_file_.reset();
    replay_live_ = false;
    spectator_vision_seat_ = kReplayVisionAll;
    auto replay = std::make_unique<replay::Replay>();
    std::string why;
    if (bytes.empty() || !replay::decode(bytes.data(), bytes.size(), *replay, why)) {
        replay_failure_ = ReplayFailure::Unreadable;
        replay_failure_text_ = bytes.empty() ? std::string("the file is missing, empty or too big") : why;
        return;
    }
    if (!replay::plays_here(replay->head)) {
        const uint16_t needs = replay::sim_rules_of(replay->head);
        const bool older = needs != 0 ? needs < replay::kSimRulesNewest : replay->head.engine_rules < net::kProtocolVersion;
        replay_failure_ = older ? ReplayFailure::Older : ReplayFailure::Newer;
        replay_failure_text_ = replay::rules_refusal(replay->head);
        replay_file_ = std::move(replay);                                  // (its head is shown: the page says who recorded it)
        return;
    }
    std::vector<std::string> dirs = map_search_dirs();
    bool map_ok = replay::load_map_or_embedded(*replay, dirs, replay_level_, why);
    if (!map_ok && replay->embedded_map.empty()) {
        // Try case-insensitive local resolution across Original-Ants/Maps, map_cache_dir, Community-Maps,
        // and if still absent on desktop, auto-download from map server into map_cache_dir.
        std::string resolved = resolve_local_map_path(replay->head.map_name, replay->head.map_hash);
        if (resolved.empty()) {
            std::string dl_err;
            (void)fetch_map_blocking(replay->head.map_name, replay->head.map_hash, resolved, dl_err);
        }
        if (!resolved.empty()) {
            uint64_t disk_hash = 0u;
            if (net::hash_file(resolved, disk_hash) && disk_hash == replay->head.map_hash &&
                replay_level_.load_from_file(resolved, nullptr, assets::LevelLimits::for_play_extended())) {
                map_ok = true;
            }
        }
    }
    if (!map_ok && replay_use_last_match_level_ && has_last_match_raw_level_) {
        replay_level_ = last_match_raw_level_;
        map_ok = true;
    }
    if (!map_ok) {       // (the maps folders, cache, or embedded map)
        replay_failure_ = ReplayFailure::NoMap;
        replay_failure_text_ = why;
        replay_file_ = std::move(replay);
        return;
    }
    const assets::LevelValidation verdict = replay_level_.validate(replay->head.roster, assets::LevelLimits::for_play_extended());
    if (!verdict.playable) {
        replay_failure_ = ReplayFailure::NoMap;
        replay_failure_text_ = "the map cannot be played by the seats of this match: " + verdict.reason();
        replay_file_ = std::move(replay);
        return;
    }
    replay_live_ = config_.replay_live && !replay->complete;               // (a file that is whole is no match that goes on)
    replay_file_ = std::move(replay);
}

ReplayState Application::replay_state() const noexcept {
    if (!replay_mode_) return ReplayState::None;
    if (replay_failure_ != ReplayFailure::None || !replay_file_) return ReplayState::Failed;
    if (replay_jumping_) return ReplayState::Jumping;
    if (replay_cut_) return ReplayState::CutShort;
    if (sim_.is_match_over()) return ReplayState::Ended;
    return replay_paused_ ? ReplayState::Paused : ReplayState::Playing;
}

int Application::replay_value(ReplayValue what) const noexcept {
    switch (what) {
        case ReplayValue::State: return static_cast<int>(replay_state());
        case ReplayValue::Turn: return replay_mode_ ? static_cast<int>(turn_of(sim_)) : 0;
        case ReplayValue::Total: return replay_file_ ? static_cast<int>(replay_file_->total_turns) : 0;
        case ReplayValue::Limit: return static_cast<int>(replay_limit());
        case ReplayValue::Live: return replay_live_ ? 1 : 0;
        case ReplayValue::Complete: return replay_file_ && replay_file_->complete ? 1 : 0;
        case ReplayValue::Speed: return static_cast<int>(replay_speed_ * 100.0f + 0.5f);
        case ReplayValue::JumpPercent: {
            if (!replay_jumping_ || replay_jump_target_ <= replay_jump_from_) return 0;
            const uint32_t done = turn_of(sim_) > replay_jump_from_ ? turn_of(sim_) - replay_jump_from_ : 0;
            return static_cast<int>(std::min<uint64_t>(100, static_cast<uint64_t>(done) * 100 / (replay_jump_target_ - replay_jump_from_)));
        }
        case ReplayValue::Failure: return static_cast<int>(replay_failure_);
        case ReplayValue::JumpTarget: return static_cast<int>(replay_jump_target_);
        case ReplayValue::Camera: return auto_camera_.mode() == CameraMode::Auto ? 1 : 0;
        case ReplayValue::CameraTaken: return camera_taken_;
        case ReplayValue::FollowPlayer: return auto_camera_.follow_player();
        case ReplayValue::CameraLock: return replay_camera_locked_ ? 1 : 0;
        case ReplayValue::VisionSeat: return spectator_vision_seat_;
    }
    return 0;
}

// The match of the file, set up on the engine and the screen; the first turn is next. Also the way back to it (a restart, a jump to an earlier turn): everything of the match that the screen holds is made again.
void Application::start_replay() {
    audio_mixer_.stop_all();
    state_ = AppState::Playing;
    match_started_ = true;
    if (!discard_sink_) discard_sink_ = std::make_unique<DiscardSink>();
    hud_.set_command_sink(discard_sink_.get());
    recorder_.reset();                                                     // (a viewer records nothing)
    live_stats_.reset();                                                   // (and counts nothing: no numbers of an earlier match, which the results of a viewed recording would show)
    withdraw_replay();
    if (!replay_file_ || replay_failure_ != ReplayFailure::None) {
        report_replay_to_page();
        return;
    }
    const replay::Header& head = replay_file_->head;
    const uint8_t roster = head.roster;
    uint8_t seat = 0;
    while (seat < 3 && ((roster >> seat) & 1u) == 0) ++seat;               // (the score line at the top is the first seat's)
    current_level_ = replay_level_;
    if ((roster & 0x0Fu) != 0x0Fu) {
        current_level_ = current_level_.for_roster(roster, replay::clear_absent_hill_solid_rules(replay::sim_rules_of(head)));
    }
    if (!head.fog) {
        spectator_vision_seat_ = kReplayVisionAll;
    }
    replay::begin_match(sim_, *replay_file_, replay_level_, head.fog);
    sim_.set_observer_all_vision(!head.fog || spectator_vision_seat_ == kReplayVisionAll);
    visual_fog_.begin(sim_);
    local_roster_ = roster;
    player_name_ = head.names[seat];
    local_player_name_ = head.names[seat];
    if (renderer_) {
        renderer_->set_level(current_level_);
        if (head.lighting <= net::kLastLighting) {
            renderer_->set_lighting_preset_3d(static_cast<render3d::LightingPreset>(head.lighting));
        }
        apply_match_zoom();
    }
    apply_custom_team_colors(team_colors::unpack_wire_colors(head.custom_colors), false);
    set_local_player(seat);                                                // (the viewing player, the HUD's seat, the view at the start)
    hud_.set_roster_mask(roster);
    scorecard_.set_shown_teams(roster);
    apply_team_names(head.names, roster);
    hud_.set_player_name(head.names[seat]);                                // (an empty name is the color word: apply_team_names leaves the old name when the new one is empty)
    scorecard_.set_local_player_name(head.names[seat]);
    replay_next_ = 0;
    replay_map_dragging_ = false;
    replay_drag_button_ = 0u;
    replay_drag_moved_ = false;
    hud_.set_view_only(true);                                              // (a recording is for looking: nothing can be picked, hud.hpp)
    auto_camera_.reset();                                                  // (the camera's mode stays: it is the viewer's choice)
    auto_camera_.set_hills(hills_of(sim_.get_world_state()));
    sync_replay_camera_guards();
    replay_cut_ = false;
    replay_jumping_ = false;
    replay_jump_from_ = 0;
    replay_jump_target_ = 0;
    hud_.set_on_replay_dock_command([this](const hud_3d::ReplayDockCommand& cmd) { handle_replay_dock_command(cmd); });
    if (replay_activity_curve_.empty() || replay_activity_built_turns_ != replay_file_->total_turns) {
        rebuild_replay_activity_curve(true);
    }
    enter_match(true);                                                     // (the HUD and the scorecard are new, the music starts, no start dialog and no start sound)
    apply_spectator_vision();
    sync_replay_dock_hud();
#if !defined(__EMSCRIPTEN__)
    if (replay_live_ && !config_.headless && !replay_live_initial_jump_done_) {
        replay_live_initial_jump_done_ = true;
        replay_live_poll_accum_ = 0.0f;
        std::error_code ec;
        const uintmax_t sz = fs::file_size(config_.replay_path, ec);
        if (!ec) replay_live_last_size_ = sz;
        const auto mt = fs::last_write_time(config_.replay_path, ec);
        if (!ec) replay_live_last_mtime_ = static_cast<int64_t>(mt.time_since_epoch().count());
        const uint32_t live_edge = replay_limit();
        if (live_edge > 0u) {
            replay_jump_to(live_edge);
        }
    }
#endif
    report_replay_to_page();
}

void Application::report_replay_to_page() {
#if defined(__EMSCRIPTEN__)
    std::string json = "{\"failure\":" + std::to_string(static_cast<int>(replay_failure_)) + ",\"text\":" + json_text(replay_failure_text_) + ",\"version\":" + json_text(std::string(VERSION_STRING)) + ",\"rules\":" + std::to_string(replay::kSimRules);
    if (replay_file_) {
        const replay::Header& head = replay_file_->head;
        json += ",\"map\":" + json_text(head.map_name) + ",\"game\":" + json_text(head.game_version) + ",\"roster\":" + std::to_string(head.roster) +
                ",\"fog\":" + (head.fog ? "true" : "false") +
                ",\"turns\":" + std::to_string(replay_file_->total_turns) + ",\"complete\":" + (replay_file_->complete ? "true" : "false") + ",\"over\":" + (replay_file_->match_over ? "true" : "false") + ",\"names\":[";
        for (uint8_t p = 0; p < sim::MAX_PLAYERS; ++p) json += (p == 0 ? "" : ",") + json_text(head.names[p]);
        json += "]";
    }
    json += "}";
    const std::string script = "try{if(window.antsReplayReport)window.antsReplayReport(" + json + ");}catch(e){}";
    emscripten_run_script(script.c_str());
#endif
}

// The jump or the restart begins again from the first turn: the engine and everything the screen shows of the match are made new
void Application::replay_jump_to(uint32_t turn) {
    if (!replay_file_ || replay_failure_ != ReplayFailure::None) return;
    turn = std::min(turn, replay_limit());
    if (turn < turn_of(sim_)) start_replay();                        // (the match is played from its first turn again, the way a jump back has to go)
    if (turn == turn_of(sim_)) return;
    audio_mixer_.stop_all();
    replay_jumping_ = true;
    replay_jump_from_ = turn_of(sim_);
    replay_jump_target_ = turn;
    tick_accumulator_ = 0.0f;
}

void Application::replay_control(ReplayControl what, int value) {
    if (potg_active_) return; // Skip has its own input path. Dock controls cannot seek or unlock a clip.
    if (!replay_mode_ || !replay_file_ || replay_failure_ != ReplayFailure::None) return;
    switch (what) {
        case ReplayControl::TogglePause: replay_paused_ = !replay_paused_; break;
        case ReplayControl::SetPaused: replay_paused_ = value != 0; break;
        case ReplayControl::SetSpeed: replay_speed_ = static_cast<float>(std::clamp(value, kMinSpeed100, kMaxSpeed100)) / 100.0f; break;
        case ReplayControl::Seek: replay_jump_to(value < 0 ? 0u : static_cast<uint32_t>(value)); break;
        case ReplayControl::Restart:
            replay_paused_ = false;
            start_replay();
            break;
        case ReplayControl::Extend: replay_extend(); break;
        case ReplayControl::LiveOver: replay_live_ = false; break;
        case ReplayControl::SetCamera:
            if (value == 0) replay_camera_locked_ = false;
            auto_camera_.set_mode(value != 0 ? CameraMode::Auto : CameraMode::Manual);
            sync_replay_camera_guards();
            break;
        case ReplayControl::SetFollowPlayer:
            if (value >= 0 && value < static_cast<int>(sim::MAX_PLAYERS)) {
                if (((replay_file_->head.roster >> value) & 1u) != 0) {
                    auto_camera_.set_follow_player(value);
                }
            } else {
                if (value <= kReplayFollowFree) replay_camera_locked_ = false;
                auto_camera_.set_follow_player(value);
            }
            sync_replay_camera_guards();
            break;
        case ReplayControl::SetCameraLock:
            replay_camera_locked_ = (value != 0);
            if (replay_camera_locked_) {
                replay_map_dragging_ = false;
                if (auto_camera_.mode() == CameraMode::Manual) {
                    auto_camera_.set_mode(CameraMode::Auto);
                }
            }
            sync_replay_camera_guards();
            break;
        case ReplayControl::SetVisionSeat:
            if (!replay_file_->head.fog) {
                spectator_vision_seat_ = kReplayVisionAll;
                apply_spectator_vision();
                break;
            }
            if (value >= 0 && value < static_cast<int>(sim::MAX_PLAYERS)) {
                if (((replay_file_->head.roster >> value) & 1u) != 0u) {
                    spectator_vision_seat_ = value;
                    apply_spectator_vision();
                }
            } else {
                spectator_vision_seat_ = kReplayVisionAll;
                apply_spectator_vision();
            }
            break;
    }
    sync_replay_dock_hud();
}

void Application::apply_spectator_vision() {
    if (!replay_mode_ || !replay_file_ || replay_failure_ != ReplayFailure::None) return;
    const uint8_t roster = replay_file_->head.roster;
    if (!replay_file_->head.fog) {
        spectator_vision_seat_ = kReplayVisionAll;
    } else if (spectator_vision_seat_ >= 0 && spectator_vision_seat_ < static_cast<int>(sim::MAX_PLAYERS)) {
        if (((roster >> spectator_vision_seat_) & 1u) == 0u) {
            spectator_vision_seat_ = kReplayVisionAll;
        }
    } else {
        spectator_vision_seat_ = kReplayVisionAll;
    }

    uint8_t default_seat = 0u;
    while (default_seat < 3u && ((roster >> default_seat) & 1u) == 0u) ++default_seat;

    if (spectator_vision_seat_ >= 0) {
        const uint8_t seat = static_cast<uint8_t>(spectator_vision_seat_);
        sim_.set_viewing_player_id(seat);
        sim_.set_observer_all_vision(false);
        local_player_id_ = seat;
        hud_.set_spectator_pov_team(seat);
        if (renderer_) renderer_->set_hud_team(seat);

        // Drop inspection of any enemy ant or enemy hill concealed by this seat's Fog of War.
        const sim::WorldState& world = sim_.get_world_state();
        if (world.fog_of_war_enabled) {
            const uint32_t sel_ant = hud_.get_selected_ant_id();
            if (sel_ant != 0u && hud_.get_selected_base_team_id() < 0) {
                for (const auto& a : world.ants) {
                    if (a.id == sel_ant) {
                        if (a.player_id != seat && !world.are_allies(seat, a.player_id) &&
                            !health::ant_drawn(world, seat, a)) {
                            hud_.clear_selection();
                        }
                        break;
                    }
                }
            }
            const int32_t sel_base = hud_.get_selected_base_team_id();
            if (sel_base >= 0 && sel_base != static_cast<int32_t>(seat) &&
                !world.are_allies(seat, static_cast<uint8_t>(sel_base))) {
                for (const auto& h : world.anthills) {
                    if (static_cast<int32_t>(h.team_id) == sel_base) {
                        const bool visible = world.fog_tactical
                            ? world.is_tile_visible(static_cast<int32_t>(h.x) + 1, static_cast<int32_t>(h.y) + 1)
                            : world.is_tile_revealed(static_cast<int32_t>(h.x) + 1, static_cast<int32_t>(h.y) + 1);
                        if (!visible) hud_.clear_selection();
                        break;
                    }
                }
            }
        }
    } else {
        sim_.set_viewing_player_id(default_seat);
        sim_.set_observer_all_vision(true);
        local_player_id_ = default_seat;
        hud_.set_spectator_pov_team(default_seat);
        if (renderer_) renderer_->set_hud_team(default_seat);
    }
}

// The turns that may be played now: the file's end, and while the game follows a match that goes on, kLiveHoldTurns short of it (the picture would stand still between two copies of the match if it ran up to the newest turn)
uint32_t Application::replay_limit() const noexcept {
    if (!replay_file_) return 0;
    const uint32_t total = replay_file_->total_turns;
    if (!replay_live_) return total;
    return total > kLiveHoldTurns ? total - kLiveHoldTurns : 0;
}

// --replay-live: the page has put a newer copy of the match in the file. It is taken when it is the same match with at least as many turns; a copy that is cut, damaged, another match or shorter changes nothing (the
// page tries again with the next one). A copy that is whole ends the following: the match is over and the game plays on as it would play any recording. What was played stays played: the orders already given are a prefix
// of the new copy's, so replay_next_ is still the place of the next one.
void Application::replay_extend() {
    if (!replay_live_ || !replay_file_ || replay_failure_ != ReplayFailure::None) return;
    const std::vector<uint8_t> bytes = read_bounded_replay_file(config_.replay_path);
    auto later = std::make_unique<replay::Replay>();
    std::string why;
    if (bytes.empty() || !replay::decode(bytes.data(), bytes.size(), *later, why) || !continues(*replay_file_, *later)) return;
    if (later->complete) replay_live_ = false;
    replay_stats_pass_.reset();
    replay_file_ = std::move(later);
#if !defined(__EMSCRIPTEN__)
    rebuild_replay_activity_curve(true);
#endif
    sync_replay_dock_hud();
}

// What a turn of the file does: its orders in the order they stand, then the tick. A turn with a picture is what a frame shows (post_tick); a turn of a jump is only played (the sounds and news are told once at the end).
bool Application::replay_turn(bool picture) {
    const replay::Replay& file = *replay_file_;
    const uint32_t turn = turn_of(sim_);
    if (turn >= replay_limit()) return false;
    for (; replay_next_ < file.commands.size() && file.commands[replay_next_].turn == turn; ++replay_next_) {
        const sim::Command& cmd = file.commands[replay_next_].command;
        if (picture && !potg_active_) auto_camera_.observe_command(cmd);
        sim_.apply_command(cmd);
    }
    sim_.tick();
    const uint32_t done = turn + 1;
    const uint32_t period = file.head.hash_period;
    if (done % period == 0 && done / period <= file.hashes.size() && static_cast<uint32_t>(sim_.state_hash().total & 0xFFFFFFFFu) != file.hashes[done / period - 1]) {
        replay_diverged(done);
        return false;
    }
    if (picture) {
        post_tick();
    } else {
        visual_fog_.record(sim_);
        (void)sim_.poll_audio_events();                                    // (drained: the queue must not grow; the news stay for the chat log)
    }
    return true;
}

void Application::replay_diverged(uint32_t turn) {
    replay_failure_ = ReplayFailure::Diverged;
    replay_failure_text_ = "this replay does not reproduce here: the match differs after " + replay::format_time(turn) + " (turn " + std::to_string(turn) + ")";
    replay_jumping_ = false;
    report_replay_to_page();
}

// The last turn is played: the orders that stand after it (a Quit that ends the match), then either the match is over (the results screen opens in update_results) or the recording stopped before its match did
void Application::replay_ends() {
    const replay::Replay& file = *replay_file_;
    for (; replay_next_ < file.commands.size(); ++replay_next_) sim_.apply_command(file.commands[replay_next_].command);
    if (file.complete && (sim_.state_hash().total != file.final_hash || sim_.is_match_over() != file.match_over)) {
        replay_diverged(file.total_turns);
        return;
    }
    if (!sim_.is_match_over()) replay_cut_ = true;
}

void Application::run_replay(float dt) {
    if (potg_active_) {
        potg_overlay_.anim_time_sec += std::clamp(dt, 0.0f, 0.1f);
    }
    if (!replay_file_ || replay_failure_ != ReplayFailure::None || replay_cut_) {
        if (potg_active_) {
            finish_potg_to_scorecard();
            return;
        }
        sync_replay_dock_hud();
        return;
    }
#if !defined(__EMSCRIPTEN__)
    if (replay_live_ && !config_.headless && !config_.replay_path.empty()) {
        replay_live_poll_accum_ += dt;
        if (replay_live_poll_accum_ >= 1.5f) {
            replay_live_poll_accum_ = 0.0f;
            std::error_code ec;
            const uintmax_t sz = fs::file_size(config_.replay_path, ec);
            const bool have_sz = !ec;
            const auto mt = fs::last_write_time(config_.replay_path, ec);
            const int64_t mtime = !ec ? static_cast<int64_t>(mt.time_since_epoch().count()) : replay_live_last_mtime_;
            if ((have_sz && sz != replay_live_last_size_) || mtime != replay_live_last_mtime_) {
                if (have_sz) replay_live_last_size_ = sz;
                replay_live_last_mtime_ = mtime;
                replay_extend();
            }
        }
    }
#endif
    const replay::Replay& file = *replay_file_;
    step_replay_activity_pass();
    if (replay_jumping_) {
        for (uint32_t n = 0; n < kJumpTurnsPerFrame && turn_of(sim_) < replay_jump_target_; ++n) {
            if (!replay_turn(false)) break;
        }
        if (replay_failure_ != ReplayFailure::None) return;
        if (potg_active_) {
            potg_overlay_.loading = true;
            const uint32_t jump_span = replay_jump_target_ > replay_jump_from_ ? (replay_jump_target_ - replay_jump_from_) : 1u;
            const uint32_t jump_done = turn_of(sim_) > replay_jump_from_ ? (turn_of(sim_) - replay_jump_from_) : 0u;
            potg_overlay_.load_progress = std::clamp(static_cast<float>(jump_done) / static_cast<float>(jump_span), 0.0f, 1.0f);
        }
        if (turn_of(sim_) >= replay_jump_target_) {
            replay_jumping_ = false;
            auto_camera_.reset();                                          // (nobody saw the turns of the jump: the camera starts from what the picture shows now)
            focus_watched_tile();                                          // (Watch: ... on the place of the moment)
            catch_up_backlog_ = true;                                      // (what the turns of the jump made is not told: the sounds are dropped, the news stay in the chat log)
            post_tick();
            tick_accumulator_ = 0.0f;
            if (potg_active_) {
                potg_overlay_.loading = false;
                potg_overlay_.load_progress = 1.0f;
                potg_overlay_.anim_time_sec = 0.0f;
                potg_anim_hold_until_turn_ = 0.0;
                potg_anim_hold_speed_ = 1.0f;
                const double start_turn = static_cast<double>(turn_of(sim_));
                const float start_speed = potg_speed(start_turn, watched_report_.play);
                potg_cam_focus_ = potg_live_focus(watched_report_.play, sim_.get_world_state(), start_turn, start_speed);
                potg_cam_focus_valid_ = true;
            }
            if (!replay_live_ && turn_of(sim_) >= file.total_turns) replay_ends();
        }
        sync_replay_dock_hud();
        return;
    }
    if (replay_paused_ || sim_.is_match_over()) {
        sync_replay_dock_hud();
        return;
    }
    float speed = replay_speed_;
    bool potg_live_drama = false;
    bool potg_live_raid = false;
    if (potg_active_) {
        const double turn = static_cast<double>(turn_of(sim_)) + static_cast<double>(tick_accumulator_) * MatchReport::kTurnsPerSecond;
        const AutoCamera::Point drama_center = potg_cam_focus_valid_
            ? potg_cam_focus_
            : potg_focus(watched_report_.play, turn);
        const sim::WorldState& world_now = sim_.get_world_state();
        potg_live_drama = potg_world_has_drama(world_now, drama_center);
        potg_live_raid = potg_world_has_hero_raid(world_now, watched_report_.play.seat & 3u, drama_center);
        const float base_speed = potg_speed(turn, watched_report_.play, potg_live_drama);
        speed = potg_apply_anim_hold(turn, base_speed, potg_live_drama, potg_live_raid,
                                     potg_anim_hold_until_turn_, potg_anim_hold_speed_);
        potg_overlay_.loading = false;
        potg_overlay_.playback_speed = speed;
        potg_overlay_.slow_motion = speed < 0.90f;
        potg_overlay_.fast_forward = speed >= 1.5f;
    }
    // World rendering and camera tracking share this scaled fraction of a tick.
    tick_accumulator_ += dt * speed;
    while (tick_accumulator_ >= 0.050f) {
        tick_accumulator_ -= 0.050f;
        if (!replay_turn(true) || sim_.is_match_over()) break;
    }
    if (replay_live_ && turn_of(sim_) >= replay_limit()) tick_accumulator_ = 0.0f;       // (waiting for the next copy: the time that passes meanwhile is not owed, or the picture would rush when it comes)
    if (replay_failure_ == ReplayFailure::None && !replay_live_ && turn_of(sim_) >= file.total_turns && !replay_cut_ && !sim_.is_match_over()) replay_ends();
    if (potg_active_) {
        const uint32_t cur = turn_of(sim_);
        const double cur_turn = static_cast<double>(cur) + static_cast<double>(tick_accumulator_) * MatchReport::kTurnsPerSecond;
        const AutoCamera::Point desired = potg_live_focus(watched_report_.play, sim_.get_world_state(), cur_turn, speed);
        if (!potg_cam_focus_valid_) {
            potg_cam_focus_ = desired;
            potg_cam_focus_valid_ = true;
        } else {
            potg_cam_focus_ = potg_smooth_focus(potg_cam_focus_, desired, dt, speed);
        }
        const uint32_t span = (potg_clip_.end > potg_clip_.start) ? (potg_clip_.end - potg_clip_.start) : 1u;
        const uint32_t done = (cur > potg_clip_.start) ? (cur - potg_clip_.start) : 0u;
        potg_overlay_.progress = std::clamp(static_cast<float>(done) / static_cast<float>(span), 0.0f, 1.0f);
        constexpr uint32_t kPotgAnimOutroGraceTurns = 60u;
        const bool anim_hold_active = potg_live_drama || potg_live_raid ||
            (potg_anim_hold_until_turn_ > 0.0 && cur_turn < potg_anim_hold_until_turn_ + 4.0);
        const bool hold_for_anim = anim_hold_active && cur < potg_clip_.end + kPotgAnimOutroGraceTurns;
        if ((cur >= potg_clip_.end && !hold_for_anim) || sim_.is_match_over() || replay_cut_ || replay_failure_ != ReplayFailure::None) {
            finish_potg_to_scorecard();
            return;
        }
    }
    sync_replay_dock_hud();
}

void Application::rebuild_replay_activity_curve(bool start_stats_pass) {
    replay_stats_pass_.reset();
    if (!replay_file_ || replay_failure_ != ReplayFailure::None) {
        replay_activity_curve_.clear();
        replay_activity_built_turns_ = 0u;
        return;
    }
    // Instant command-based curve on frame 1 (zero UI stall), upgraded asynchronously/incrementally by StatsPlayback.
    // Preserve an existing full-stats curve during live-match extensions so long matches never flicker while updating.
    if (replay_activity_curve_.empty() || !replay_activity_curve_.has_full_stats()) {
        replay_activity_curve_ = hud_3d::ReplayActivityCurve::from_commands(*replay_file_);
    }
    replay_activity_built_turns_ = replay_file_->total_turns;
#if defined(__EMSCRIPTEN__)
    // Web replays use the HTML #rbar timeline rather than the native 3D dock activity curve;
    // skip the synchronous StatsPlayback re-simulation so mobile browsers never stall.
    (void)start_stats_pass;
    return;
#else
    if (!start_stats_pass || replay_file_->total_turns == 0u) return;

    replay_stats_level_ = replay_level_;
    const uint8_t roster = replay_file_->head.roster;
    if ((roster & 0x0Fu) != 0x0Fu) {
        replay_stats_level_ = replay_stats_level_.for_roster(roster, replay::clear_absent_hill_solid_rules(replay::sim_rules_of(replay_file_->head)));
    }
    replay_stats_pass_ = std::make_unique<replay::StatsPlayback>(*replay_file_, replay_stats_level_);
    // For short/medium matches (<= 3 minutes), complete the combat stats pass immediately so full peaks appear on frame 1.
    if (replay_file_->total_turns <= 3600u) {
        replay_stats_pass_->advance(replay_file_->total_turns + 1u);
        if (replay_stats_pass_->done()) {
            const replay::StatsPlay sp = replay_stats_pass_->take();
            if (sp.stats.ok) {
                replay_activity_curve_ = hud_3d::ReplayActivityCurve::from_match_stats(sp.stats, replay_file_.get());
            }
            replay_stats_pass_.reset();
        }
    }
#endif
}

void Application::step_replay_activity_pass() {
    if (!replay_stats_pass_ || !replay_file_) return;
    constexpr uint32_t kBudgetTurnsPerFrame = 600u;
    if (replay_stats_pass_->advance(kBudgetTurnsPerFrame) || replay_stats_pass_->done()) {
        const replay::StatsPlay sp = replay_stats_pass_->take();
        if (sp.stats.ok) {
            replay_activity_curve_ = hud_3d::ReplayActivityCurve::from_match_stats(sp.stats, replay_file_.get());
        }
        replay_stats_pass_.reset();
    }
}

void Application::sync_replay_dock_hud() {
#if defined(__EMSCRIPTEN__)
    // Web replays and live spectate use the HTML #rbar timeline overlay; never draw a duplicate native 3D dock underneath it.
    if (hud_.hud_3d().replay_dock_visible()) {
        hud_.set_replay_dock_state(hud_3d::ReplayDockState{});
    }
    return;
#else
    if (!replay_mode_ || !replay_file_ || replay_failure_ != ReplayFailure::None || scorecard_.is_open() || potg_active_) {
        if (hud_.hud_3d().replay_dock_visible()) {
            hud_.set_replay_dock_state(hud_3d::ReplayDockState{});
        }
        return;
    }
    hud_3d::ReplayDockState ds;
    ds.visible = true;
    ds.is_live = replay_live_;
    ds.state = replay_state();
    ds.turn = turn_of(sim_);
    ds.total_turns = replay_file_->total_turns;
    ds.limit_turns = replay_limit();
    ds.jump_target = replay_jump_target_;
    ds.jump_percent = replay_value(ReplayValue::JumpPercent);
    ds.speed_100 = replay_value(ReplayValue::Speed);
    const uint32_t cur_ref = (ds.state == ReplayState::Jumping) ? ds.jump_target : ds.turn;
    const uint32_t live_gap = (ds.limit_turns > cur_ref) ? (ds.limit_turns - cur_ref) : 0u;
    ds.at_live_edge = replay_live_ && ds.state == ReplayState::Playing && live_gap <= 60u;
    ds.follow_target = auto_camera_.follow_target();
    ds.camera_locked = replay_camera_locked_;
    ds.vision_seat = replay_file_->head.fog ? spectator_vision_seat_ : kReplayVisionAll;
    ds.match_has_fog = replay_file_->head.fog;
    ds.fog_of_war_enabled = replay_file_->head.fog && sim_.get_world_state().fog_of_war_enabled;
    ds.roster_mask = replay_file_->head.roster;
    ds.team_names = replay_file_->head.names;
    ds.activity = &replay_activity_curve_;
    hud_.set_replay_dock_state(ds);
#endif
}

void Application::handle_replay_dock_command(const hud_3d::ReplayDockCommand& cmd) {
    if (!replay_mode_ || !replay_file_ || replay_failure_ != ReplayFailure::None) return;
    switch (cmd.kind) {
        case hud_3d::ReplayDockCommandKind::TogglePause:
            replay_control(ReplayControl::TogglePause, 0);
            break;
        case hud_3d::ReplayDockCommandKind::Restart:
            replay_control(ReplayControl::Restart, 0);
            break;
        case hud_3d::ReplayDockCommandKind::SeekTurn:
            replay_control(ReplayControl::Seek, std::max(0, cmd.value));
            break;
        case hud_3d::ReplayDockCommandKind::JumpRelativeSec: {
            const int64_t base = static_cast<int64_t>(replay_jumping_ ? replay_jump_target_ : turn_of(sim_));
            const int64_t delta = static_cast<int64_t>(cmd.value) * static_cast<int64_t>(net::kTurnsPerSecond);
            const int64_t target = std::clamp<int64_t>(base + delta, 0, static_cast<int64_t>(replay_limit()));
            replay_control(ReplayControl::Seek, static_cast<int>(target));
            break;
        }
        case hud_3d::ReplayDockCommandKind::SetSpeed100:
            replay_control(ReplayControl::SetSpeed, cmd.value);
            break;
        case hud_3d::ReplayDockCommandKind::JumpToLive:
            replay_control(ReplayControl::SetPaused, 0);
            replay_control(ReplayControl::SetSpeed, 100);
            replay_control(ReplayControl::Seek, static_cast<int>(replay_limit()));
            break;
        case hud_3d::ReplayDockCommandKind::SetFollowTarget:
            replay_control(ReplayControl::SetFollowPlayer, cmd.value);
            break;
        case hud_3d::ReplayDockCommandKind::ToggleCameraLock:
            replay_control(ReplayControl::SetCameraLock, replay_camera_locked_ ? 0 : 1);
            break;
        case hud_3d::ReplayDockCommandKind::SetVisionSeat:
            replay_control(ReplayControl::SetVisionSeat, cmd.value);
            break;
        case hud_3d::ReplayDockCommandKind::None:
            break;
    }
}

bool Application::handle_replay_key_down(const SDL_KeyboardEvent& key) {
    if (!replay_mode_ || !replay_file_ || replay_failure_ != ReplayFailure::None) return false;
    if (hud_.is_modal_open() || scorecard_.is_open()) return false;
    const bool ctrl_or_gui = (key.mod & SDL_KMOD_CTRL) != 0 || (key.mod & SDL_KMOD_GUI) != 0;
    if (ctrl_or_gui) return false;

    const SDL_Keycode sym = key.key;
    if (sym == SDLK_SPACE) {
        if (key.repeat == 0) {
            const ReplayState st = replay_state();
            if (st == ReplayState::Ended || st == ReplayState::CutShort) {
                replay_control(ReplayControl::Restart, 0);
            } else {
                replay_control(ReplayControl::TogglePause, 0);
            }
        }
        return true;
    }
    if (sym == SDLK_LEFT) {
        handle_replay_dock_command(hud_3d::ReplayDockCommand{hud_3d::ReplayDockCommandKind::JumpRelativeSec, -10});
        return true;
    }
    if (sym == SDLK_RIGHT) {
        handle_replay_dock_command(hud_3d::ReplayDockCommand{hud_3d::ReplayDockCommandKind::JumpRelativeSec, 10});
        return true;
    }
    if (key.repeat == 0) {
        const bool shift = (key.mod & SDL_KMOD_SHIFT) != 0;
        const bool fog_vision = replay_file_->head.fog;
        auto toggle_vision_seat = [&](int seat) {
            const int target = (spectator_vision_seat_ == seat) ? kReplayVisionAll : seat;
            replay_control(ReplayControl::SetVisionSeat, target);
        };
        if (shift && (sym == SDLK_1 || sym == SDLK_KP_1)) {
            if (!fog_vision) return false;
            toggle_vision_seat(0);
            return true;
        }
        if (shift && (sym == SDLK_2 || sym == SDLK_KP_2)) {
            if (!fog_vision) return false;
            toggle_vision_seat(1);
            return true;
        }
        if (shift && (sym == SDLK_3 || sym == SDLK_KP_3)) {
            if (!fog_vision) return false;
            toggle_vision_seat(2);
            return true;
        }
        if (shift && (sym == SDLK_4 || sym == SDLK_KP_4)) {
            if (!fog_vision) return false;
            toggle_vision_seat(3);
            return true;
        }
        if (shift && (sym == SDLK_0 || sym == SDLK_KP_0)) {
            if (!fog_vision) return false;
            replay_control(ReplayControl::SetVisionSeat, kReplayVisionAll);
            return true;
        }
        if (sym == SDLK_V) {
            if (!fog_vision) return false;
            const int follow = auto_camera_.follow_player();
            if (spectator_vision_seat_ >= 0) {
                if (follow >= 0 && follow != spectator_vision_seat_) {
                    replay_control(ReplayControl::SetVisionSeat, follow);
                } else {
                    replay_control(ReplayControl::SetVisionSeat, kReplayVisionAll);
                }
            } else if (follow >= 0) {
                replay_control(ReplayControl::SetVisionSeat, follow);
            } else {
                uint8_t first = 0u;
                while (first < 3u && ((replay_file_->head.roster >> first) & 1u) == 0u) ++first;
                replay_control(ReplayControl::SetVisionSeat, static_cast<int>(first));
            }
            return true;
        }
        if (sym == SDLK_1 || sym == SDLK_KP_1) {
            replay_control(ReplayControl::SetFollowPlayer, 0);
            return true;
        }
        if (sym == SDLK_2 || sym == SDLK_KP_2) {
            replay_control(ReplayControl::SetFollowPlayer, 1);
            return true;
        }
        if (sym == SDLK_3 || sym == SDLK_KP_3) {
            replay_control(ReplayControl::SetFollowPlayer, 2);
            return true;
        }
        if (sym == SDLK_4 || sym == SDLK_KP_4) {
            replay_control(ReplayControl::SetFollowPlayer, 3);
            return true;
        }
        if (sym == SDLK_0 || sym == SDLK_KP_0 || sym == SDLK_A) {
            replay_control(ReplayControl::SetFollowPlayer, static_cast<int>(FollowTarget::Auto));
            return true;
        }
        if (sym == SDLK_F) {
            replay_control(ReplayControl::SetFollowPlayer, static_cast<int>(FollowTarget::Free));
            return true;
        }
        if (sym == SDLK_K) {
            replay_control(ReplayControl::SetCameraLock, replay_camera_locked_ ? 0 : 1);
            return true;
        }
        if (sym == SDLK_L && replay_live_) {
            handle_replay_dock_command(hud_3d::ReplayDockCommand{hud_3d::ReplayDockCommandKind::JumpToLive, 0});
            return true;
        }
        if (sym == SDLK_ESCAPE && auto_camera_.has_follow_player()) {
            replay_control(ReplayControl::SetFollowPlayer, static_cast<int>(FollowTarget::Free));
            return true;
        }
        if (sym == SDLK_ESCAPE && hud_.get_selected_base_team_id() >= 0) {
            hud_.clear_selection();
            return true;
        }
    }
    return false;
}

// The results' Play of the game (scorecard.hpp, set_on_watch): every played match (local or online, desktop or web)
// keeps its lightweight turn stream in memory (`last_replay_`), so Watch and Auto-Play POTG work reliably after any
// finished match while standalone `--replay` viewing keeps Watch disabled.
bool Application::can_watch_play() const noexcept {
    if (watching_own_match_) return replay_file_ != nullptr && replay_failure_ == ReplayFailure::None;      // (the viewer of the match just played: from its end page, Watch jumps again)
    return !replay_mode_ && !last_replay_.empty();
}

bool Application::should_auto_play_potg(const MatchReport& report) const noexcept {
    if (watching_own_match_ || replay_mode_ || tutorial_active()) return false;
    if (config_.headless && !config_.auto_play_potg_in_headless) return false;
    if (!menu_settings_.auto_play_potg) return false;
    return report.ok && report.play.present && can_watch_play();
}

Application::PotgClip Application::potg_clip(const MatchReport::Play& play, uint32_t total) noexcept {
    // Start ~2.9s before the opening beat so brisk pre-roll shows ants approaching/setting up
    // before easing into cinematic slow-mo 1.5s before the first decisive beat.
    // Hold ~2.1s after the final beat (or ~4.4s on pure Thief heists) so death animations and
    // Thief dive-and-emerge loot carries play out completely before returning to the scorecard.
    const uint32_t outro_turns = (play.raids > 0u && play.kills == 0u) ? kPotgHeistOutroTurns : kPotgOutroTurns;
    const uint32_t raw_start = play.turn > kPotgPreRollTurns ? (play.turn - kPotgPreRollTurns) : 0u;
    const uint32_t start = std::min(raw_start, total);
    const uint32_t limit = start + std::min(total - start, kPotgMaxClipTurns);
    const uint32_t last = std::min(limit, std::max({play.turn, play.peak_turn, play.end_turn}));
    return {start, last + std::min(limit - last, outro_turns)};
}

bool Application::potg_world_has_drama(const sim::WorldState& world, AutoCamera::Point focus) noexcept {
    // Detect airborne knockback flights, bomb blasts, water drownings, and live death animations
    // inside the zoomed frame so live impacts & deaths drive dramatic 0.5x slow-motion directly.
    for (const sim::AntSnapshot& ant : world.ants) {
        if (ant.frozen) continue;
        const bool physics_or_death =
            ant.state == sim::UnitState::Knockback ||
            ant.state == sim::UnitState::Drowning ||
            ant.state == sim::UnitState::Burn ||
            ant.state == sim::UnitState::Dead ||
            ant.action == sim::AntUnit::kActionBlast ||
            ant.action == sim::AntUnit::kActionBlown ||
            ant.action == sim::AntUnit::kActionDrown ||
            ant.action == sim::AntUnit::kActionDeath ||
            ant.is_drowning;
        if (!physics_or_death) continue;
        if (std::hypot(static_cast<double>(ant.px) - focus.x, static_cast<double>(ant.py) - focus.y) <= kPotgLiveAnimRadiusPx) {
            return true;
        }
    }
    return false;
}

bool Application::potg_world_has_hero_raid(const sim::WorldState& world, uint8_t hero_seat, AutoCamera::Point focus) noexcept {
    // Detect the featured player's Thief actively diving into / raiding an enemy anthill inside
    // the zoomed frame so slow-mo never speeds up mid-raid before the Thief emerges with points.
    const uint8_t seat = hero_seat & 3u;
    for (const sim::AntSnapshot& ant : world.ants) {
        if (ant.player_id != seat || ant.hp == 0u || ant.state == sim::UnitState::Dead || ant.frozen) {
            continue;
        }
        const bool raiding =
            ant.action == sim::AntUnit::kActionRaid || ant.state == sim::UnitState::Infiltrating;
        if (!raiding) continue;
        if (std::hypot(static_cast<double>(ant.px) - focus.x, static_cast<double>(ant.py) - focus.y) <= kPotgLiveAnimRadiusPx) {
            return true;
        }
    }
    return false;
}

float Application::potg_apply_anim_hold(double turn, float base_speed, bool live_drama, bool live_raid,
                                        double& hold_until_turn, float& hold_speed) noexcept {
    // Animation-driven slow-mo + 1.0s (20-turn) post-animation hold:
    //   - Live knockback/blast/drown/death animations lock dramatic 0.50x slow-mo.
    //   - Live hero Thief raid/infiltration animations lock crisp 0.75x slow-mo through full dive-in.
    //   - After the animation finishes, hold crisp 0.75x slow-mo for a full 1.0s (20 turns, easing
    //     smoothly from 0.50x -> 0.75x over the first 6 turns when leaving dramatic drama) and then
    //     ease smoothly back to base_speed over 8 turns so playback never snaps mid-death or mid-emerge.
    constexpr double kPostAnimHoldTurns = 20.0;
    constexpr double kDramaToHoldEaseTurns = 6.0;
    constexpr double kPostAnimReleaseTurns = 8.0;
    constexpr float kDramaSpeed = 0.50f;
    constexpr float kRaidSpeed = 0.75f;
    constexpr float kTrailingHoldSpeed = 0.75f;

    if (live_drama) {
        hold_until_turn = std::max(hold_until_turn, turn + kPostAnimHoldTurns);
        hold_speed = kDramaSpeed;
        return std::min(base_speed, kDramaSpeed);
    }
    if (live_raid) {
        hold_until_turn = std::max(hold_until_turn, turn + kPostAnimHoldTurns);
        hold_speed = kRaidSpeed;
        return std::min(base_speed, kRaidSpeed);
    }
    if (hold_until_turn <= 0.0 || turn >= hold_until_turn + kPostAnimReleaseTurns) {
        return base_speed;
    }
    const double base_d = static_cast<double>(base_speed);
    const double start_hold = static_cast<double>(std::clamp(hold_speed, kDramaSpeed, kTrailingHoldSpeed));
    const double tail_hold = static_cast<double>(kTrailingHoldSpeed);
    if (turn <= hold_until_turn) {
        const double elapsed = kPostAnimHoldTurns - (hold_until_turn - turn);
        const double ease_u = potg_smoothstep(elapsed / kDramaToHoldEaseTurns);
        const double cap = start_hold + (tail_hold - start_hold) * ease_u;
        return static_cast<float>(std::min(base_d, cap));
    }
    const double release_u = potg_smoothstep((turn - hold_until_turn) / kPostAnimReleaseTurns);
    const double cap = tail_hold + (base_d - tail_hold) * release_u;
    return static_cast<float>(std::min(base_d, cap));
}

float Application::potg_speed(double turn, const MatchReport::Play& play, bool live_physics_drama) noexcept {
    // Dynamic cinema time-remapping with generous pre-hit slow-mo and post-beat aftermath hold:
    //   - Enter slow-mo 1.50s (30 turns, ramp starting at -38 turns) before every beat so the decisive
    //     melee swing/hit, knockback flight, and death all play out clearly in slow motion.
    //   - Hold slow-mo after every beat (~1.47-1.60s wall at 0.75x/0.50x) and release smoothly to 1.0x
    //     across +38 turns (+42 turns on outro) before accelerating so deaths and Thief steals finish
    //     cleanly before fast-forward kicks in.
    //   - Fast-forward dynamically across travel/quiet gaps (3.0x on short gaps up to 6.0x-12.0x across
    //     longer bridges) to keep multi-beat montages crisp.
    constexpr double kStandardBeatSpeed = 0.75;
    constexpr double kDramaticBeatSpeed = 0.50;
    constexpr double kPreRollSpeed = 2.5;
    constexpr double kMinFastSpeed = 3.0;
    constexpr double kMaxFastSpeed = 12.0;
    constexpr double kTargetWallSec = 13.5;
    constexpr double kPreRollWallSec = 0.70;
    constexpr double kOutroTurns = static_cast<double>(kPotgOutroTurns);

    auto beat_core = [](double rel, bool dramatic, double end_turns) noexcept -> double {
        if (dramatic) {
            if (rel < -kPotgDramaticPreTurns) {
                const double span = std::max(1.0, kPotgBeatPreTurns - kPotgDramaticPreTurns);
                const double ease = potg_smoothstep((rel + kPotgBeatPreTurns) / span);
                return kStandardBeatSpeed + (kDramaticBeatSpeed - kStandardBeatSpeed) * ease;
            }
            if (rel <= kPotgDramaticPostHold) return kDramaticBeatSpeed;
            const double span = std::max(1.0, end_turns - kPotgDramaticPostHold);
            const double ease = potg_smoothstep((rel - kPotgDramaticPostHold) / span);
            return kDramaticBeatSpeed + (1.0 - kDramaticBeatSpeed) * ease;
        }
        if (rel <= kPotgStandardPostHold) return kStandardBeatSpeed;
        const double span = std::max(1.0, end_turns - kPotgStandardPostHold);
        const double ease = potg_smoothstep((rel - kPotgStandardPostHold) / span);
        return kStandardBeatSpeed + (1.0 - kStandardBeatSpeed) * ease;
    };

    auto beat_basin = [&](double beat_turn, bool dramatic, double cruise) noexcept -> double {
        const double rel = turn - beat_turn;
        if (rel <= -(kPotgBeatPreTurns + kPotgRampTurns) || rel >= (kPotgBeatPostTurns + kPotgRampTurns)) {
            return cruise;
        }
        if (rel < -kPotgBeatPreTurns) {
            const double ease = potg_smoothstep(((-kPotgBeatPreTurns) - rel) / kPotgRampTurns);
            return kStandardBeatSpeed + (cruise - kStandardBeatSpeed) * ease;
        }
        if (rel <= kPotgBeatPostTurns) {
            return beat_core(rel, dramatic, kPotgBeatPostTurns);
        }
        const double ease = potg_smoothstep((rel - kPotgBeatPostTurns) / kPotgRampTurns);
        return 1.0 + (cruise - 1.0) * ease;
    };

    const auto& events = play.focus;
    const double first_beat = events.empty()
        ? static_cast<double>(play.peak_turn)
        : static_cast<double>(events.front().turn);
    const double last_beat = events.empty()
        ? static_cast<double>(play.peak_turn)
        : static_cast<double>(events.back().turn);
    const bool last_dramatic = !events.empty() && events.back().dramatic;

    // Live mid-air knockback / bomb / drowning physics near camera smoothly pulls playback to 0.5x.
    if (live_physics_drama) {
        return static_cast<float>(kDramaticBeatSpeed);
    }

    // Cinematic outro after the final beat: holds slow-mo long enough to watch the full death/steal
    // and eases smoothly to 1.0x without ever jumping if an earlier dramatic beat overlaps.
    if (turn >= last_beat) {
        double outro_spd = beat_core(turn - last_beat, last_dramatic, kOutroTurns);
        for (const auto& ev : events) {
            const double rel = turn - static_cast<double>(ev.turn);
            if (rel >= 0.0 && rel <= kOutroTurns) {
                outro_spd = std::min(outro_spd, beat_core(rel, ev.dramatic, kOutroTurns));
            }
        }
        return static_cast<float>(outro_spd);
    }

    // Measure merged beat wall-clock time vs non-beat gap turns so travel gaps fast-forward crisply.
    const double tps = static_cast<double>(MatchReport::kTurnsPerSecond);
    constexpr double kStdAvgBeatSpeed = 0.79;
    constexpr double kDramAvgBeatSpeed = 0.65;
    double beat_wall_sec = (kPotgBeatPreTurns + kPotgBeatPostTurns) / (tps * kStdAvgBeatSpeed);
    double gap_turns = 0.0;
    if (events.size() > 1u) {
        beat_wall_sec = 0.0;
        double cur_start = static_cast<double>(events.front().turn) - kPotgBeatPreTurns;
        double cur_end = static_cast<double>(events.front().turn) + kPotgBeatPostTurns;
        bool cur_dramatic = events.front().dramatic;
        for (size_t i = 1u; i < events.size(); ++i) {
            const double s = static_cast<double>(events[i].turn) - kPotgBeatPreTurns;
            const double e = static_cast<double>(events[i].turn) + kPotgBeatPostTurns;
            if (s <= cur_end) {
                cur_end = std::max(cur_end, e);
                cur_dramatic = cur_dramatic || events[i].dramatic;
            } else {
                const double seg_spd = cur_dramatic ? kDramAvgBeatSpeed : kStdAvgBeatSpeed;
                beat_wall_sec += (cur_end - cur_start) / (tps * seg_spd);
                gap_turns += (s - cur_end);
                cur_start = s;
                cur_end = e;
                cur_dramatic = events[i].dramatic;
            }
        }
        const double tail_spd = cur_dramatic ? kDramAvgBeatSpeed : kStdAvgBeatSpeed;
        beat_wall_sec += (cur_end - cur_start) / (tps * tail_spd);
    }

    const double outro_extra_sec = std::max(0.0, (kOutroTurns - kPotgBeatPostTurns) / tps);
    const double fixed_wall_sec = kPreRollWallSec + beat_wall_sec + outro_extra_sec;
    const double gap_wall_budget = std::clamp(kTargetWallSec - fixed_wall_sec, 1.6, 4.8);
    const double raw_fast = gap_turns > 0.0 ? ((gap_turns / tps) / gap_wall_budget) : kMinFastSpeed;
    const double fast_speed = std::clamp(raw_fast, kMinFastSpeed, kMaxFastSpeed);
    const double cruise_speed = (turn < first_beat - kPotgBeatPreTurns) ? kPreRollSpeed : fast_speed;

    // Take the minimum across every beat basin for guaranteed C0 continuity on any beat spacing.
    double spd = cruise_speed;
    if (events.empty()) {
        spd = std::min(spd, beat_basin(first_beat, false, cruise_speed));
    } else {
        for (const auto& ev : events) {
            spd = std::min(spd, beat_basin(static_cast<double>(ev.turn), ev.dramatic, cruise_speed));
        }
    }
    return static_cast<float>(spd);
}

// Interpolate smoothly along the winning seat's chronological local beats across multi-beat RTS chains,
// holding the first and last beat centroids cleanly through pre-roll and outro.
AutoCamera::Point Application::potg_focus(const MatchReport::Play& play, double turn) noexcept {
    if (play.focus.empty()) {
        return {32.0 * static_cast<double>(play.tile_x) + 16.0,
                32.0 * static_cast<double>(play.tile_y) + 16.0};
    }

    const auto& events = play.focus;
    auto centroid_at = [&](uint32_t key_turn) -> AutoCamera::Point {
        double sx = 0.0;
        double sy = 0.0;
        double sw = 0.0;
        for (const auto& ev : events) {
            if (ev.turn != key_turn) continue;
            const double w = static_cast<double>(std::max<int64_t>(1, ev.weight));
            sx += (32.0 * static_cast<double>(ev.x) + 16.0) * w;
            sy += (32.0 * static_cast<double>(ev.y) + 16.0) * w;
            sw += w;
        }
        if (sw <= 0.0) {
            return {32.0 * static_cast<double>(play.tile_x) + 16.0,
                    32.0 * static_cast<double>(play.tile_y) + 16.0};
        }
        return {sx / sw, sy / sw};
    };

    if (turn <= static_cast<double>(events.front().turn)) {
        return centroid_at(events.front().turn);
    }
    if (turn >= static_cast<double>(events.back().turn)) {
        return centroid_at(events.back().turn);
    }

    const auto next = std::lower_bound(events.begin(), events.end(), turn,
        [](const auto& event, double t) { return static_cast<double>(event.turn) < t; });
    if (next == events.begin()) return centroid_at(events.front().turn);
    if (next == events.end()) return centroid_at(events.back().turn);
    if (static_cast<double>(next->turn) == turn) return centroid_at(next->turn);

    const uint32_t t0 = (next - 1)->turn;
    const uint32_t t1 = next->turn;
    const AutoCamera::Point p0 = centroid_at(t0);
    if (t1 <= t0) return p0;
    const AutoCamera::Point p1 = centroid_at(t1);
    const double u = std::clamp((turn - static_cast<double>(t0)) / static_cast<double>(t1 - t0), 0.0, 1.0);
    const double ease = u * u * (3.0 - 2.0 * u);
    return {p0.x + (p1.x - p0.x) * ease, p0.y + (p1.y - p0.y) * ease};
}

AutoCamera::Point Application::potg_live_focus(const MatchReport::Play& play,
                                               const sim::WorldState& world,
                                               double turn,
                                               float playback_speed) noexcept {
    const AutoCamera::Point anchor = potg_focus(play, turn);
    if (world.ants.empty()) return anchor;

    // Across the full slow-mo beat window [-30, +38] turns, keep the beat tile anchored strongly
    // in frame so incoming melee hits, knockback flights, deaths, and Thief raids never drift off-center
    // even if a bomber walked away or the hero ant traded out.
    bool in_beat_impact = false;
    AutoCamera::Point beat_pt = anchor;
    double best_beat_dist = 1.0e9;
    for (const auto& ev : play.focus) {
        const double dt_ev = turn - static_cast<double>(ev.turn);
        const double abs_dt = std::abs(dt_ev);
        if (dt_ev >= -kPotgBeatPreTurns && dt_ev <= kPotgBeatPostTurns && abs_dt < best_beat_dist) {
            best_beat_dist = abs_dt;
            beat_pt = {32.0 * static_cast<double>(ev.x) + 16.0,
                       32.0 * static_cast<double>(ev.y) + 16.0};
            in_beat_impact = true;
        }
    }

    const AutoCamera::Point theater_center = in_beat_impact ? beat_pt : anchor;
    constexpr double kTheaterRadiusPx = 14.0 * 32.0;
    const uint8_t hero_seat = play.seat & 3u;

    double sum_x = 0.0;
    double sum_y = 0.0;
    double sum_w = 0.0;
    double best_hero_w = 0.0;
    AutoCamera::Point best_hero_pt = theater_center;

    for (const sim::AntSnapshot& ant : world.ants) {
        if (ant.player_id != hero_seat || ant.hp == 0u || ant.state == sim::UnitState::Dead || ant.frozen) {
            continue;
        }
        const double ax = static_cast<double>(ant.px);
        const double ay = static_cast<double>(ant.py);
        const double dist = std::hypot(ax - theater_center.x, ay - theater_center.y);
        if (dist > kTheaterRadiusPx) continue;

        double activity = 1.0;
        if (ant.action == sim::AntUnit::kActionAttack || ant.engaged || ant.state == sim::UnitState::Attacking) {
            activity = 12.0;
        } else if (ant.action == sim::AntUnit::kActionPlant ||
                   ant.action == sim::AntUnit::kActionIgnite ||
                   ant.action == sim::AntUnit::kActionRaid ||
                   ant.action == sim::AntUnit::kActionDefuse ||
                   ant.state == sim::UnitState::PlantingBomb ||
                   ant.state == sim::UnitState::DefusingBomb ||
                   ant.state == sim::UnitState::PlacingFire ||
                   ant.state == sim::UnitState::Infiltrating) {
            activity = 10.0;
        } else if (ant.type == sim::AntType::Thief && (ant.is_holding || ant.carried_points > 0)) {
            activity = 9.0;
        } else if (ant.action == sim::AntUnit::kActionHit ||
                   ant.action == sim::AntUnit::kActionBlast ||
                   ant.action == sim::AntUnit::kActionBlown ||
                   ant.action == sim::AntUnit::kActionStun ||
                   ant.state == sim::UnitState::Flinch ||
                   ant.state == sim::UnitState::Knockback ||
                   ant.state == sim::UnitState::Stunned ||
                   ant.state == sim::UnitState::Burn) {
            activity = 7.0;
        } else if (ant.action == sim::AntUnit::kActionWalk ||
                   ant.state == sim::UnitState::Walking ||
                   ant.state == sim::UnitState::Swimming) {
            activity = 3.5;
        }

        const double prox = 1.0 / (1.0 + dist / 160.0);
        const double w = activity * prox;
        sum_x += ax * w;
        sum_y += ay * w;
        sum_w += w;
        if (w > best_hero_w) {
            best_hero_w = w;
            best_hero_pt = {ax, ay};
        }
    }

    if (sum_w <= 0.0) return in_beat_impact ? beat_pt : anchor;

    // Frame nearby enemies actively fighting, flying from a 4-tile punch/blast, drowning, or dying
    // within 6 tiles of the hero ant so both combatants remain centered inside the 1.65x broadcast frame.
    double combat_x = sum_x;
    double combat_y = sum_y;
    double combat_w = sum_w;
    constexpr double kEngagementRadiusPx = 6.0 * 32.0;
    for (const sim::AntSnapshot& ant : world.ants) {
        if (ant.player_id == hero_seat || ant.frozen) continue;
        const bool in_fight = ant.engaged ||
            ant.is_drowning ||
            ant.state == sim::UnitState::Knockback ||
            ant.action == sim::AntUnit::kActionAttack ||
            ant.action == sim::AntUnit::kActionHit ||
            ant.action == sim::AntUnit::kActionBlast ||
            ant.action == sim::AntUnit::kActionBlown ||
            ant.action == sim::AntUnit::kActionDrown ||
            ant.action == sim::AntUnit::kActionDeath;
        if (!in_fight) continue;
        const double ex = static_cast<double>(ant.px);
        const double ey = static_cast<double>(ant.py);
        const double dist_hero = std::hypot(ex - best_hero_pt.x, ey - best_hero_pt.y);
        if (dist_hero > kEngagementRadiusPx) continue;
        const double ew = 0.45 * best_hero_w / (1.0 + dist_hero / 96.0);
        combat_x += ex * ew;
        combat_y += ey * ew;
        combat_w += ew;
    }

    const AutoCamera::Point live_pt{combat_x / combat_w, combat_y / combat_w};
    if (in_beat_impact) {
        return {live_pt.x * 0.60 + beat_pt.x * 0.40, live_pt.y * 0.60 + beat_pt.y * 0.40};
    }
    // During sped-up travel bridges (> 1.5x), lean smoothly toward the cubic Hermite beat path
    // so rapid ant state/action switches at 3x-12x do not whip the camera target back and forth.
    const double ff_u = std::clamp((static_cast<double>(playback_speed) - 1.5) / 3.5, 0.0, 1.0);
    const double live_w = 0.75 - 0.50 * ff_u;  // 0.75 at <= 1.5x -> 0.25 at >= 5.0x
    const double anchor_w = 1.0 - live_w;
    return {live_pt.x * live_w + anchor.x * anchor_w, live_pt.y * live_w + anchor.y * anchor_w};
}

AutoCamera::Point Application::potg_smooth_focus(AutoCamera::Point current, AutoCamera::Point target,
                                                 float dt, float playback_speed) noexcept {
    const double dt_s = std::clamp(static_cast<double>(dt), 0.0, 0.1);
    if (dt_s <= 0.0) return current;
    const double spd = std::clamp(static_cast<double>(playback_speed), 0.5, 12.0);
    // Stabilize sped-up segments (> 1.5x): widen the spatial deadzone and keep gentle damping
    // for small offsets so fast-forward ant oscillation never shakes the camera, while smoothly
    // scaling catch-up stiffness and max pan velocity on genuine cross-map travel (large excess)
    // so the hero/beat never slips out of the 1.65x broadcast frame during 6x-12x bridges.
    const double ff_u = std::clamp((spd - 1.5) / 4.5, 0.0, 1.0);
    const double deadzone = 36.0 + 44.0 * ff_u;  // 1.125 tiles at <= 1.5x -> 2.50 tiles at >= 6x

    const double dx = target.x - current.x;
    const double dy = target.y - current.y;
    const double dist = std::hypot(dx, dy);
    if (dist <= deadzone || dist < 1e-4) return current;

    // Move only on the excess outside the deadzone for C0-continuous velocity with zero boundary pop.
    const double excess = dist - deadzone;
    const double travel_ease = potg_smoothstep((excess - 36.0) / 124.0);

    const double base_stiffness = 3.2 - 1.5 * ff_u;       // 3.2 s^-1 at <= 1.5x -> 1.7 s^-1 at >= 6x (jitter rejection)
    const double travel_stiffness = 4.5 + 3.5 * ff_u;     // up to 8.0 s^-1 at >= 6x on large cross-map pans
    const double stiffness = base_stiffness + (travel_stiffness - base_stiffness) * travel_ease;

    const double base_max_speed = 240.0 - 60.0 * ff_u;    // 240 px/s at <= 1.5x -> 180 px/s at >= 6x (small excess)
    const double speed_scale = std::clamp(spd / 1.5, 1.0, 8.0);
    const double travel_max_speed = 260.0 + 140.0 * speed_scale;  // 400 px/s at <= 1.5x -> 1007 px/s at 8x -> 1380 px/s at 12x
    const double max_speed = base_max_speed + (travel_max_speed - base_max_speed) * travel_ease;

    const double alpha = 1.0 - std::exp(-dt_s * stiffness);
    const double step = std::min(excess * alpha, max_speed * dt_s);
    const double frac = step / dist;
    return {current.x + dx * frac, current.y + dy * frac};
}

bool Application::start_potg_playback(const MatchReport::Play& play, bool auto_triggered) {
    if (!play.present || !can_watch_play()) return false;

    if (!watching_own_match_) {
        const MatchReport report = live_stats_.report().ok ? live_stats_.report() : watched_report_;
        replay_use_last_match_level_ = true;
        load_replay(last_replay_);                                       // (start_replay lets go of last_replay_: the file is decoded before)
        replay_use_last_match_level_ = false;
        if (replay_failure_ != ReplayFailure::None || !replay_file_) {
            replay_file_.reset();
            replay_failure_ = ReplayFailure::None;
            replay_failure_text_.clear();
            return false;
        }
        replay_mode_ = true;
        watching_own_match_ = true;
        if (report.ok) watched_report_ = report;
        config_.label_unnamed_teams = true;                              // (every seat of the match is shown, by its name or its color)
        stop_bots();                                                     // (the computer players of the match are over: a viewer only looks)
        start_replay();
    }
    if (!replay_file_ || replay_failure_ != ReplayFailure::None) return false;

    const auto clip = potg_clip(play, replay_file_->total_turns);
    if (clip.start >= clip.end) return false;

    const uint8_t seat = play.seat & 3u;
    std::string player_name = replay_file_->head.names[seat];
    if (player_name.empty()) player_name = scorecard_.seat_name(seat);
    std::string ko_name;
    if ((play.bonuses & MatchReport::kKnockedOut) != 0u) {
        const uint8_t ko_seat = play.knocked_out & 3u;
        ko_name = replay_file_->head.names[ko_seat];
        if (ko_name.empty()) ko_name = scorecard_.seat_name(ko_seat);
    }

    potg_active_ = true;
    potg_auto_triggered_ = auto_triggered;
    potg_clip_ = clip;
    watched_report_.play = play;
    potg_cam_focus_valid_ = false;
    potg_anim_hold_until_turn_ = 0.0;
    potg_anim_hold_speed_ = 1.0f;
    potg_overlay_ = ui_3d::PotgOverlayState{};
    potg_overlay_.active = true;
    potg_overlay_.auto_triggered = auto_triggered;
    potg_overlay_.team_id = seat;
    potg_overlay_.player_name = std::move(player_name);
    potg_overlay_.summary_line = ui_3d::format_potg_summary(play, ko_name);
    potg_overlay_.clock_label = ui_3d::scorecard_format_clock(play.peak_turn);
    potg_overlay_.progress = 0.0f;
    potg_overlay_.load_progress = 0.0f;
    potg_overlay_.playback_speed = 1.0f;
    potg_overlay_.anim_time_sec = 0.0f;

    watch_focus_ = play.tile_x >= 0 && play.tile_y >= 0;
    watch_focus_x_ = play.tile_x;
    watch_focus_y_ = play.tile_y;
    replay_paused_ = false;
    replay_speed_ = 1.0f;
    replay_camera_locked_ = true;
    auto_camera_.set_mode(CameraMode::Manual);
    sync_replay_camera_guards();
    scorecard_.hide();
    update_picture();
    replay_jump_to(clip.start);
    if (replay_jumping_) {
        potg_overlay_.loading = true;
        potg_overlay_.load_progress = 0.0f;
    } else {
        potg_overlay_.loading = false;
        potg_overlay_.load_progress = 1.0f;
        auto_camera_.reset();
        focus_watched_tile();
        const double start_turn = static_cast<double>(turn_of(sim_));
        const float start_speed = potg_speed(start_turn, watched_report_.play);
        potg_cam_focus_ = potg_live_focus(watched_report_.play, sim_.get_world_state(), start_turn, start_speed);
        potg_cam_focus_valid_ = true;
    }
    sync_replay_dock_hud();
    return true;
}

void Application::finish_potg_to_scorecard() {
    if (potg_active_) {
        replay_camera_locked_ = false;
        sync_replay_camera_guards();
    }
    potg_active_ = false;
    potg_auto_triggered_ = false;
    potg_cam_focus_valid_ = false;
    potg_anim_hold_until_turn_ = 0.0;
    potg_anim_hold_speed_ = 1.0f;
    potg_overlay_.active = false;
    potg_overlay_.loading = false;
    potg_overlay_.skip_hovered = false;
    potg_overlay_.skip_pressed = false;
    replay_paused_ = true;
    replay_jumping_ = false;
    match_over_handled_ = true;
    audio_mixer_.stop_all();
    local_player_id_ = watched_local_seat_;
    open_match_scorecard(watched_match_result_, watched_local_seat_, watched_game_mode_, watched_report_, watched_room_choice_);
    sync_replay_dock_hud();
}

void Application::skip_potg() {
    if (!potg_active_) return;
    finish_potg_to_scorecard();
}

void Application::reset_potg_and_replay_watch() {
    if (potg_active_) {
        replay_camera_locked_ = false;
        sync_replay_camera_guards();
    }
    potg_active_ = false;
    potg_auto_triggered_ = false;
    potg_clip_ = {};
    potg_cam_focus_ = {};
    potg_cam_focus_valid_ = false;
    potg_anim_hold_until_turn_ = 0.0;
    potg_anim_hold_speed_ = 1.0f;
    potg_overlay_ = ui_3d::PotgOverlayState{};
    if (watching_own_match_) {
        watching_own_match_ = false;
        replay_mode_ = false;
        replay_paused_ = false;
        replay_jumping_ = false;
        replay_cut_ = false;
        replay_file_.reset();
        replay_stats_pass_.reset();
        replay_activity_curve_.clear();
        replay_activity_built_turns_ = 0u;
        hud_.set_view_only(false);
        sync_replay_dock_hud();
    }
}

void Application::render_potg_overlay() {
    if (!potg_active_ || !potg_overlay_.active || !renderer_ || scorecard_.is_open()) return;
    potg_overlay_.loading = replay_jumping_;
    if (replay_jumping_) {
        const uint32_t jump_span = replay_jump_target_ > replay_jump_from_ ? (replay_jump_target_ - replay_jump_from_) : 1u;
        const uint32_t jump_done = turn_of(sim_) > replay_jump_from_ ? (turn_of(sim_) - replay_jump_from_) : 0u;
        potg_overlay_.load_progress = std::clamp(static_cast<float>(jump_done) / static_cast<float>(jump_span), 0.0f, 1.0f);
    }
    potg_layout_ = ui_3d::compute_potg_overlay_layout(picture_.w, picture_.h, potg_overlay_.loading);
    ui_3d::render_potg_overlay_3d(*renderer_, potg_overlay_, potg_layout_);
}

bool Application::handle_potg_key_down(const SDL_KeyboardEvent& key) {
    if (!potg_active_ || scorecard_.is_open()) return false;
    if (key.repeat != 0) return true;
    const bool has_mod = (key.mod & (SDL_KMOD_ALT | SDL_KMOD_CTRL | SDL_KMOD_GUI)) != 0;
    const SDL_Keycode sym = key.key;
    if (!has_mod && (sym == SDLK_SPACE || sym == SDLK_ESCAPE || sym == SDLK_RETURN || sym == SDLK_KP_ENTER)) {
        skip_potg();
        return true;
    }
    return !has_mod;
}

bool Application::handle_potg_mouse_motion(int32_t x, int32_t y) {
    if (!potg_active_ || scorecard_.is_open()) return false;
    potg_layout_ = ui_3d::compute_potg_overlay_layout(picture_.w, picture_.h, replay_jumping_);
    const bool hit = ui_3d::potg_overlay_hit_skip(potg_layout_, x, y);
    potg_overlay_.skip_hovered = hit;
    if (!hit) potg_overlay_.skip_pressed = false;
    return true;
}

bool Application::handle_potg_mouse_button(const SDL_MouseButtonEvent& button) {
    if (!potg_active_ || scorecard_.is_open()) return false;
    if (button.button != SDL_BUTTON_LEFT) return true;
    potg_layout_ = ui_3d::compute_potg_overlay_layout(picture_.w, picture_.h, replay_jumping_);
    const bool hit = ui_3d::potg_overlay_hit_skip(potg_layout_, static_cast<int32_t>(button.x), static_cast<int32_t>(button.y));
    potg_overlay_.skip_hovered = hit;
    if (button.type == SDL_EVENT_MOUSE_BUTTON_DOWN) {
        if (hit) {
            potg_overlay_.skip_pressed = true;
            audio_mixer_.play_sfx(sim::SoundID::ButtonClick, 1.0f, 255);
        }
        return true;
    }
    if (button.type == SDL_EVENT_MOUSE_BUTTON_UP) {
        const bool was_pressed = potg_overlay_.skip_pressed;
        potg_overlay_.skip_pressed = false;
        if (was_pressed && hit) {
            skip_potg();
        }
        return true;
    }
    return true;
}

void Application::watch_play(uint32_t turn, int32_t tile_x, int32_t tile_y) {
    if (!can_watch_play()) return;
    const MatchReport& report_ref = watching_own_match_
        ? watched_report_
        : (live_stats_.report().ok ? live_stats_.report() : watched_report_);
    if (report_ref.ok && report_ref.play.present) {
        MatchReport::Play play = report_ref.play;
        if (tile_x >= 0 && tile_y >= 0) {
            play.tile_x = tile_x;
            play.tile_y = tile_y;
        }
        (void)start_potg_playback(play, false);
        return;
    }
    watch_focus_ = tile_x >= 0 && tile_y >= 0;
    watch_focus_x_ = tile_x;
    watch_focus_y_ = tile_y;
    if (watching_own_match_) {                                       // (from the viewer's own end page: the file is loaded, and a jump to an earlier turn starts the match again)
        replay_paused_ = false;
        replay_speed_ = 1.0f;
        replay_camera_locked_ = false;
        auto_camera_.set_mode(CameraMode::Auto);
        sync_replay_camera_guards();
        scorecard_.hide();
        replay_jump_to(turn);
        if (!replay_jumping_) {
            auto_camera_.reset();
            focus_watched_tile();
        }
        sync_replay_dock_hud();
        return;
    }
    const MatchReport report = live_stats_.report();                 // (start_replay lets go of the count: the report is kept for the viewer's end page)
    replay_use_last_match_level_ = true;
    load_replay(last_replay_);                                       // (start_replay lets go of last_replay_: the file is decoded before)
    replay_use_last_match_level_ = false;
    if (replay_failure_ != ReplayFailure::None || !replay_file_) {
        replay_file_.reset();
        replay_failure_ = ReplayFailure::None;
        replay_failure_text_.clear();
        return;
    }
    replay_mode_ = true;
    watching_own_match_ = true;
    watched_report_ = report;
    config_.label_unnamed_teams = true;                              // (every seat of the match is shown, by its name or its color)
    replay_paused_ = false;
    replay_speed_ = 1.0f;
    replay_camera_locked_ = false;
    auto_camera_.set_mode(CameraMode::Auto);
    sync_replay_camera_guards();
    stop_bots();                                                     // (the computer players of the match are over: a viewer only looks)
    scorecard_.hide();
    start_replay();
    replay_jump_to(turn);
    if (!replay_jumping_) {
        auto_camera_.reset();
        focus_watched_tile();
    }
    sync_replay_dock_hud();
}

// The view is put on the action centroid of the Play of the game when the turns before it have been played (the Auto camera, reset by the jump, has no action to look at until the moment comes, and then takes the view where it is)
void Application::focus_watched_tile() {
    if (!watch_focus_) return;
    watch_focus_ = false;
    if (!renderer_) return;
    const int32_t max_tx = std::max<int32_t>(0, static_cast<int32_t>(current_level_.width()) - 1);
    const int32_t max_ty = std::max<int32_t>(0, static_cast<int32_t>(current_level_.height()) - 1);
    const int32_t tx = std::clamp<int32_t>(watch_focus_x_, 0, max_tx);
    const int32_t ty = std::clamp<int32_t>(watch_focus_y_, 0, max_ty);
    renderer_->camera().center_on(tx * 32 + 16, ty * 32 + 16, current_level_.width(), current_level_.height());
}

// Quit and Leave Game: back to the page's list of matches (a native game ends)
void Application::leave_replay() {
#if defined(__EMSCRIPTEN__)
    emscripten_run_script("try{if(window.antsReplayLeave)window.antsReplayLeave();else window.location.assign('/matches');}catch(e){}");
#else
    is_running_ = false;
#endif
}

}  // namespace ants::app
