// Community & network map resolution and automatic download (Application::net_load_match, resolve_local_map_path):
//   - Searches (1) map_select_.get_maps() (Original-Ants/Maps), (2) effective_map_cache_dir() (--map-cache or
//     <settings_dir>/maps_cache), and (3) <data_root>/Community-Maps (exact then case-insensitive match).
//   - When a required map is missing locally (or has a hash mismatch on net_load_match), requests an async download
//     into effective_map_cache_dir() (never modifying Original-Ants/Maps on desktop!) via MapFetcher.
//   - Lockstep never blocks on the download; poll_map_fetch() advances it once per frame and starts or cancels cleanly.

#include <algorithm>
#include <cctype>
#include <chrono>
#include <filesystem>
#include <iostream>
#include <thread>

#include "ants_app/application.hpp"
#include "ants_app/config_store.hpp"
#include "ants_net/protocol.hpp"

namespace ants::app {

namespace {

namespace fs = std::filesystem;

bool same_name_ci(const std::string& a, const std::string& b) noexcept {
    if (a.size() != b.size()) return false;
    for (size_t i = 0; i < a.size(); ++i) {
        const unsigned char ca = static_cast<unsigned char>(a[i]);
        const unsigned char cb = static_cast<unsigned char>(b[i]);
        if (std::tolower(ca) != std::tolower(cb)) return false;
    }
    return true;
}

bool file_matches_hash(const std::string& path, uint64_t expected_hash) {
    std::error_code ec;
    if (!fs::is_regular_file(path, ec) || ec) return false;
    if (expected_hash == 0u) return true;
    uint64_t h = 0u;
    return net::hash_file(path, h) && h == expected_hash;
}

std::string find_in_directory(const std::string& dir, const std::string& name, uint64_t expected_hash) {
    if (dir.empty() || name.empty()) return {};
    std::error_code ec;
    const fs::path base(dir);
    if (!fs::exists(base, ec) || !fs::is_directory(base, ec) || ec) return {};

    // 1. Exact filename match
    const fs::path exact = base / name;
    if (file_matches_hash(exact.string(), expected_hash)) {
        return exact.string();
    }

    // 2. Case-insensitive fallback scan
    for (fs::directory_iterator it(base, ec), end; !ec && it != end; it.increment(ec)) {
        std::error_code fe;
        if (!it->is_regular_file(fe) || fe) continue;
        const std::string fname = it->path().filename().string();
        if (same_name_ci(fname, name) && file_matches_hash(it->path().string(), expected_hash)) {
            return it->path().string();
        }
    }
    return {};
}

}  // namespace

std::string Application::effective_map_cache_dir() const {
    if (!config_.map_cache_dir.empty()) return config_.map_cache_dir;
#if defined(__EMSCRIPTEN__)
    return config_.maps_dir;
#else
    if (!config_.settings_path.empty()) {
        const fs::path parent = fs::path(config_.settings_path).parent_path();
        if (!parent.empty()) return (parent / "maps_cache").string();
    }
    if (!config_store_.location().empty()) {
        const fs::path parent = fs::path(config_store_.location()).parent_path();
        if (!parent.empty()) return (parent / "maps_cache").string();
    }
    if (!config_.headless) {
        const std::string def_loc = ConfigStore::default_location();
        if (!def_loc.empty()) {
            const fs::path parent = fs::path(def_loc).parent_path();
            if (!parent.empty()) return (parent / "maps_cache").string();
        }
        const fs::path root = config_.data_root.empty() ? fs::path(".") : fs::path(config_.data_root);
        return (root / "maps_cache").string();
    }
    // Headless run without --map-cache or --settings (e.g. legacy web-emulation unit tests): write into maps_dir.
    return config_.maps_dir;
#endif
}

std::string Application::effective_map_server_url() const {
    if (!config_.map_server_url.empty()) return config_.map_server_url;
    if (!config_.net_url.empty()) {
        const std::string derived = derive_map_server_url(config_.net_url);
        if (!derived.empty()) return derived;
    }
    if (!config_.server.empty()) {
        const std::string derived = derive_map_server_url(config_.server);
        if (!derived.empty()) return derived;
    }
    return {};
}

void Application::retarget_map_fetcher_for_server(const ServerAddress& server) {
#if defined(__EMSCRIPTEN__)
    (void)server;
#else
    if (map_fetcher_injected_) return;
    std::string base;
    if (!server.tcp) {
        base = derive_map_server_url(server_url(server));
    } else if (!config_.map_server_url.empty()) {
        base = config_.map_server_url;
    } else if (server.host == "127.0.0.1" || server.host == "localhost" || server.host == "::1") {
        base = "http://127.0.0.1:8080";
    }
    if (base.empty()) return;
    if (!map_fetcher_ || map_fetcher_base_url_ != base) {
        map_fetcher_ = make_native_map_fetcher(base);
        map_fetcher_base_url_ = base;
        map_asked_.clear();
        map_asked_failed_ = false;
    }
    if (!config_.headless && map_catalog_base_url_ != base) {
        const std::string cache_dir = effective_map_cache_dir();
        if (!cache_dir.empty()) {
            const bool cat_ok = map_catalog_.start(base, cache_dir);
            const bool thumb_ok = map_thumb_fetcher_.start(base, cache_dir);
            if (cat_ok || thumb_ok) {
                map_catalog_base_url_ = base;
            }
        }
    }
#endif
}

std::vector<std::string> Application::map_search_dirs() const {
    std::vector<std::string> dirs;
    auto push_unique = [&](const std::string& d) {
        if (d.empty()) return;
        for (const auto& existing : dirs) {
            if (existing == d) return;
        }
        dirs.push_back(d);
    };
    push_unique(config_.maps_dir);
    push_unique(effective_map_cache_dir());
    push_unique(config_.data_root + "Community-Maps");
    if (!config_.data_root.empty()) {
        push_unique("Community-Maps");
    }
    return dirs;
}

std::string Application::resolve_local_map_path(const std::string& name_or_path, uint64_t expected_hash) const {
    if (name_or_path.empty()) return {};

    // 0. Explicit path directly on disk (e.g. --map /abs/or/rel/path.lvl)
    if (file_matches_hash(name_or_path, expected_hash)) {
        return name_or_path;
    }

    const std::string file_name = fs::path(name_or_path).filename().string();
    if (file_name.empty()) return {};

    // 1. Original-Ants/Maps (already indexed by map_select_): exact match first, then case-insensitive
    for (const auto& entry : map_select_.get_maps()) {
        if (entry.filename == file_name && file_matches_hash(entry.full_path, expected_hash)) {
            return entry.full_path;
        }
    }
    for (const auto& entry : map_select_.get_maps()) {
        if (same_name_ci(entry.filename, file_name) && file_matches_hash(entry.full_path, expected_hash)) {
            return entry.full_path;
        }
    }

    // 2. Search maps_dir (in case not yet indexed), effective_map_cache_dir(), and <data_root>/Community-Maps
    for (const std::string& dir : map_search_dirs()) {
        const std::string found = find_in_directory(dir, file_name, expected_hash);
        if (!found.empty()) return found;
    }
    return {};
}

bool Application::is_map_fetching(const std::string& map_name) const {
    if (map_name.empty() || !map_fetcher_) return false;
    if (!map_wait_.empty() && same_name_ci(map_wait_, map_name)) return true;
    if (!map_asked_.empty() && same_name_ci(map_asked_, map_name) && !map_asked_failed_) return true;
    return false;
}

bool Application::fetch_map_blocking(const std::string& map_name,
                                     uint64_t expected_hash,
                                     std::string& out_path,
                                     std::string& error_out) {
    out_path.clear();
    error_out.clear();
#if defined(__EMSCRIPTEN__)
    (void)map_name;
    (void)expected_hash;
    error_out = "Blocking map fetch is unavailable on WebAssembly.";
    return false;
#else
    if (!map_fetcher_) {
        error_out = "No map server is configured.";
        return false;
    }
    if (!net::valid_map_name(map_name)) {
        error_out = "Invalid map name \"" + map_name + "\".";
        return false;
    }
    const std::string cache_dir = effective_map_cache_dir();
    if (cache_dir.empty()) {
        error_out = "No writable map cache directory is available.";
        return false;
    }
    map_fetcher_->request(cache_dir, map_name, expected_hash);
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(30000);
    while (std::chrono::steady_clock::now() < deadline) {
        const MapFetcher::Status st = map_fetcher_->status(map_name);
        if (st.state == MapFetcher::State::Ready) {
            out_path = resolve_local_map_path(map_name, expected_hash);
            if (out_path.empty()) {
                out_path = (fs::path(cache_dir) / map_name).string();
            }
            return file_matches_hash(out_path, expected_hash);
        }
        if (st.state == MapFetcher::State::Failed) {
            error_out = st.message.empty() ? ("Automatic map download failed for " + map_name) : st.message;
            std::cerr << "[Application] Automatic map download failed for " << map_name << ": " << error_out << std::endl;
            return false;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    error_out = "Automatic map download timed out for " + map_name;
    std::cerr << "[Application] " << error_out << std::endl;
    return false;
#endif
}

// Start was received: load the map exactly as named, check it is the same file as the host's, initialise the simulation with the shared seed,
// roster and fog option, and report. Every machine does this on the setup screen; the match begins when everybody has reported.
void Application::net_load_match() {
    const net::StartMsg& start = net_->start_info();
    map_wait_.clear();
    const std::string matched = resolve_local_map_path(start.map_name, start.map_hash);
    if (matched.empty() && map_fetcher_ && net::valid_map_name(start.map_name)) {
        // Not present locally with the required hash: download into writable cache dir (never into Original-Ants/Maps on desktop).
        map_asked_failed_ = false;
        map_fetcher_->request(effective_map_cache_dir(), start.map_name, start.map_hash);
        map_wait_ = start.map_name;
        poll_map_fetch();                                                    // (a map that is here already carries on at once)
        return;
    }
    net_finish_load();
}

void Application::net_finish_load() {
    const net::StartMsg& start = net_->start_info();
    std::string path = resolve_local_map_path(start.map_name, start.map_hash);
    if (path.empty()) path = resolve_local_map_path(start.map_name, 0u);
    if (path.empty()) path = effective_map_cache_dir() + "/" + start.map_name;
    uint64_t hash = 0;
    local_player_id_ = net_->my_seat();
    bool ok = net::hash_file(path, hash) && hash == start.map_hash;
    if (!ok) std::cerr << "[Application] The map " << start.map_name << " here is not the host's file" << std::endl;
    ok = ok && load_match(path, start.seed, start.roster, start.fog, start.mode);
    if (ok) {
        if (renderer_) {
            renderer_->set_hud_team(local_player_id_);
            if (start.lighting <= net::kLastLighting) {
                renderer_->set_lighting_preset_3d(static_cast<render3d::LightingPreset>(start.lighting));
            }
        }
        apply_custom_team_colors(team_colors::unpack_wire_colors(start.custom_colors), false);
        apply_team_names(start.names, start.roster);
        sim::apply_start_teams(sim_, start.teams());                         // (protocol 13: the teams of the Start, with the original's own commands, after init and the names and before the first tick: every machine, the referee and a machine that comes back from nothing do the same)
        begin_net_recording();                                               // (the runner's tap, attach_net, tells it every turn from the first, a catch-up's too)
    } else {
        recorder_.reset();
        live_stats_.abandon();
    }
    net_->report_loaded(ok);
}

// Once a frame (pump_network). A Start that waits for its map: carried on when the file is here, failed (the status line says why) when it cannot be had, dropped when the start was cancelled meanwhile.
// In the room before it: the room's map is asked for as soon as the room names it, so that it is here when the Start comes (no hash yet: the Start's asks again with it).
void Application::poll_map_fetch() {
    if (!map_fetcher_ || !net_) return;
    if (!map_wait_.empty()) {
        if (net_->phase() != net::NetGame::Phase::Loading || net_->start_info().map_name != map_wait_) {
            map_wait_.clear();
            return;
        }
        const MapFetcher::Status status = map_fetcher_->status(map_wait_);
        if (status.state == MapFetcher::State::Pending) return;
        const std::string name = map_wait_;
        map_wait_.clear();
        if (status.state == MapFetcher::State::Ready) {
            net_finish_load();
            return;
        }
        std::cerr << "[Application] The map " << name << " could not be fetched: " << status.message << std::endl;
        if (same_name_ci(map_asked_, name)) map_asked_failed_ = true;
        local_player_id_ = net_->my_seat();
        recorder_.reset();
        live_stats_.abandon();
        net_->report_loaded(false, status.message);
        return;
    }
    if (net_->phase() != net::NetGame::Phase::Room) return;
    const std::string& name = net_->room().map_name;
    if (name.empty() || name == map_asked_ || !net::valid_map_name(name)) return;
    if (!resolve_local_map_path(name, 0u).empty()) return;
    map_asked_ = name;
    map_asked_failed_ = false;
    map_fetcher_->request(effective_map_cache_dir(), name, 0u);
}

// ---- Unified persistent map cache, live /maps/all catalog & async 640x640 HD thumbnails --------------------

std::string Application::resolve_map_thumb_for_ui(const std::string& filename, uint64_t hash, bool high_priority,
                                                  const std::string& thumb_url_hint) {
    if (hash == 0u || filename.empty()) return {};
    return map_thumb_fetcher_.resolve_or_request(filename, hash, high_priority, thumb_url_hint);
}

void Application::init_map_catalog_services() {
    const std::string cache_dir = effective_map_cache_dir();
    if (!cache_dir.empty()) {
        map_select_3d_.set_map_cache_dir(cache_dir);
        map_thumb_fetcher_.set_cache_dir(cache_dir);
    }

    map_select_3d_.set_thumb_resolver([this](const ui_3d::MapCatalogEntry& entry, bool high_priority) {
        uint64_t h = entry.hash;
        std::string hint = entry.thumb_url;
        if (h == 0u) {
            RemoteMapInfo info;
            if (map_catalog_.find_by_filename(entry.filename, info)) {
                h = info.hash;
                if (hint.empty()) hint = info.thumb_path;
            }
        }
        return resolve_map_thumb_for_ui(entry.filename, h, high_priority, hint);
    });

    online_lobbies_3d_.set_thumb_resolver([this](const std::string& map_file) {
        if (map_file.empty()) return std::string();
        RemoteMapInfo info;
        uint64_t h = 0u;
        std::string hint;
        if (map_catalog_.find_by_filename(map_file, info)) {
            h = info.hash;
            hint = info.thumb_path;
        }
        if (h == 0u) {
            const std::string local = resolve_local_map_path(map_file, 0u);
            if (!local.empty()) {
                (void)net::hash_file(local, h);
            }
        }
        return resolve_map_thumb_for_ui(map_file, h, false, hint);
    });

    // Load cached catalog.json immediately for instant cold-boot / offline browsing.
    if (!cache_dir.empty() && map_catalog_.load_from_cache(cache_dir)) {
        const MapCatalogSnapshot snap = map_catalog_.snapshot();
        last_map_catalog_gen_ = snap.generation;
        map_select_3d_.merge_remote_catalog(snap.maps, cache_dir);
    }

#if !defined(__EMSCRIPTEN__)
    if (config_.headless) return;
    std::string base = effective_map_server_url();
    if (base.empty() && online_hub_active()) {
        base = online_services_base_url();
    }
    if (base.empty() || cache_dir.empty()) return;

    const bool cat_ok = map_catalog_.start(base, cache_dir);
    const bool thumb_ok = map_thumb_fetcher_.start(base, cache_dir);
    if (cat_ok || thumb_ok) {
        map_catalog_base_url_ = base;
    }
    if (!map_fetcher_ && !map_fetcher_injected_) {
        map_fetcher_ = make_native_map_fetcher(base);
        map_fetcher_base_url_ = base;
    }
#endif
}

void Application::stop_map_catalog_services() {
    map_catalog_.stop();
    map_thumb_fetcher_.stop();
    pending_setup_map_name_.clear();
    pending_setup_map_hash_ = 0u;
    pending_setup_map_net_host_ = false;
    map_catalog_base_url_.clear();
}

void Application::poll_map_catalog_services() {
    // 1. Merge fresh /maps/all catalog entries when background refresh completes.
    const MapCatalogSnapshot snap = map_catalog_.snapshot();
    if (snap.generation != last_map_catalog_gen_) {
        last_map_catalog_gen_ = snap.generation;
        map_select_3d_.merge_remote_catalog(snap.maps, effective_map_cache_dir());
        if (menu_enabled_) {
            for (const auto& entry : snap.maps) native_lobby_.add_map(entry.filename);
        }
    }

    // 2. Invalidate any prior renderer PNG cache misses so freshly fetched 640x640 thumbs render immediately.
    const std::vector<std::string> ready_thumbs = map_thumb_fetcher_.take_ready_paths();
    if (renderer_) {
        for (const std::string& p : ready_thumbs) {
            renderer_->invalidate_png_texture(p);
        }
    }

    // 3. Advance on-demand .lvl download triggered by Start/Host on a remote catalog map.
    if (!pending_setup_map_name_.empty()) {
        if (state_ != AppState::MapSelect || !map_fetcher_) {
            pending_setup_map_name_.clear();
            pending_setup_map_hash_ = 0u;
            pending_setup_map_net_host_ = false;
            map_select_3d_.set_locked(map_select_.is_locked());
            return;
        }
        const MapFetcher::Status st = map_fetcher_->status(pending_setup_map_name_);
        if (st.state == MapFetcher::State::Pending) {
            map_select_3d_.set_notice("Downloading map...");
            return;
        }
        const std::string name = pending_setup_map_name_;
        const uint64_t expected_hash = pending_setup_map_hash_;
        const bool net_host = pending_setup_map_net_host_;
        pending_setup_map_name_.clear();
        pending_setup_map_hash_ = 0u;
        pending_setup_map_net_host_ = false;
        map_select_3d_.set_locked(map_select_.is_locked());

        if (st.state == MapFetcher::State::Ready) {
            std::string path = resolve_local_map_path(name, expected_hash);
            if (path.empty()) path = (fs::path(effective_map_cache_dir()) / name).string();
            uint64_t actual_hash = expected_hash;
            if (actual_hash == 0u) (void)net::hash_file(path, actual_hash);
            map_select_3d_.mark_local_map_cached(name, path, actual_hash);
            map_select_3d_.set_notice(std::string());
            if (net_host && network_active() && net_->is_host()) {
                net_start_from_setup(path);
            } else if (!network_active()) {
                config_.alone = config_.bots.empty();
                start_game(path);
            }
            return;
        }
        const std::string msg = st.message.empty()
            ? ("Could not download map \"" + name + "\".")
            : st.message;
        map_select_3d_.set_notice(msg);
    }
}

void Application::start_map_select_3d_match(const std::string& map_path_or_name) {
    map_select_3d_.set_notice(std::string());
    if (network_active() && !net_->is_host()) {
        if (net_->is_leader()) net_request_start();
        return;
    }

    const ui_3d::MapCatalogEntry* sel = map_select_3d_.selected_entry();
    const std::string filename = (sel != nullptr && !sel->filename.empty())
        ? sel->filename
        : fs::path(map_path_or_name).filename().string();
    uint64_t expected_hash = (sel != nullptr) ? sel->hash : 0u;
    if (expected_hash == 0u && !filename.empty()) {
        expected_hash = map_catalog_.hash_for_filename(filename);
    }

    std::string local_path = resolve_local_map_path(map_path_or_name, expected_hash);
    if (local_path.empty() && !filename.empty()) {
        local_path = resolve_local_map_path(filename, expected_hash);
    }
    if (local_path.empty() && expected_hash != 0u) {
        // Offline local file with different hash: still allow local single-player if exact local file exists and no fetcher.
        if (!map_fetcher_) {
            local_path = resolve_local_map_path(map_path_or_name, 0u);
        }
    }

    if (!local_path.empty()) {
        if (network_active() && net_->is_host()) {
            net_start_from_setup(local_path);
        } else {
            config_.alone = config_.bots.empty();
            start_game(local_path);
        }
        return;
    }

#if !defined(__EMSCRIPTEN__)
    if (!map_fetcher_ && !map_fetcher_injected_) {
        std::string base = effective_map_server_url();
        if (base.empty() && online_hub_active()) base = online_services_base_url();
        if (!base.empty()) {
            map_fetcher_ = make_native_map_fetcher(base);
            map_fetcher_base_url_ = base;
        }
    }
#endif
    if (!map_fetcher_ || !net::valid_map_name(filename)) {
        map_select_3d_.set_notice("Map is not cached locally and no map server is available.");
        return;
    }

    pending_setup_map_name_ = filename;
    pending_setup_map_hash_ = expected_hash;
    pending_setup_map_net_host_ = network_active() && net_->is_host();
    map_select_3d_.set_locked(true);
    map_select_3d_.set_notice("Downloading map...");
    map_fetcher_->request(effective_map_cache_dir(), filename, expected_hash);
}

}  // namespace ants::app
