// Unified persistent map cache, live /maps/all catalog client, and async 640x640 HD thumbnail fetcher.
#include "ants_app/map_catalog_client.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <filesystem>
#include <fstream>
#include <unordered_set>
#include <utility>

#include "ants_app/start_menu.hpp"
#include "ants_net/netgame.hpp"
#include "ants_net/protocol.hpp"

namespace ants::app {

namespace {

namespace fs = std::filesystem;

#if !defined(__EMSCRIPTEN__)
constexpr size_t kMaxThumbQueueDepth = 256u;
constexpr int kThumbPermanentRetrySec = 60;
constexpr int kThumbTransientRetrySec = 12;
#endif

std::atomic<uint64_t> g_atomic_write_nonce{0u};

std::string to_lower_ascii(std::string_view s) {
    std::string out;
    out.reserve(s.size());
    for (const char ch : s) {
        out.push_back((ch >= 'A' && ch <= 'Z') ? static_cast<char>(ch - 'A' + 'a') : ch);
    }
    return out;
}

bool is_symlink_path(const fs::path& p) noexcept {
    std::error_code ec;
    const fs::file_status st = fs::symlink_status(p, ec);
    return !ec && fs::is_symlink(st);
}

bool has_symlink_in_cache_chain(const fs::path& cache_dir, const fs::path& subdir, const fs::path& dest) noexcept {
    if (is_symlink_path(cache_dir)) return true;
    if (!subdir.empty() && is_symlink_path(subdir)) return true;
    if (!dest.empty() && is_symlink_path(dest)) return true;
    return false;
}

bool atomic_write_bytes_no_symlink(const fs::path& cache_dir,
                                   const fs::path& dest,
                                   const uint8_t* data,
                                   size_t size,
                                   std::string* error) {
    std::error_code ec;
    const fs::path parent = dest.parent_path();
    if (has_symlink_in_cache_chain(cache_dir, parent == cache_dir ? fs::path{} : parent, dest)) {
        if (error != nullptr) *error = "Refusing to write through a symbolic link in map cache.";
        return false;
    }
    if (!parent.empty()) {
        fs::create_directories(parent, ec);
        if (ec) {
            if (error != nullptr) *error = "Could not create map cache directory.";
            return false;
        }
        if (has_symlink_in_cache_chain(cache_dir, parent == cache_dir ? fs::path{} : parent, dest)) {
            if (error != nullptr) *error = "Refusing to write through a symbolic link in map cache.";
            return false;
        }
    }

    const uint64_t nonce = g_atomic_write_nonce.fetch_add(1u, std::memory_order_relaxed) + 1u;
    const fs::path tmp = parent / (".tmp." + dest.filename().string() + "." + std::to_string(nonce));
    {
        std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
        if (!out) {
            if (error != nullptr) *error = "Could not open temporary file in map cache.";
            return false;
        }
        if (size > 0u && data != nullptr) {
            out.write(reinterpret_cast<const char*>(data), static_cast<std::streamsize>(size));
        }
        out.flush();
        if (!out) {
            out.close();
            fs::remove(tmp, ec);
            if (error != nullptr) *error = "Could not write temporary cache file.";
            return false;
        }
    }

    if (is_symlink_path(dest)) {
        fs::remove(tmp, ec);
        if (error != nullptr) *error = "Refusing to overwrite symbolic link in map cache.";
        return false;
    }

    fs::rename(tmp, dest, ec);
    if (ec) {
        if (is_symlink_path(dest)) {
            std::error_code rm_ec;
            fs::remove(tmp, rm_ec);
            if (error != nullptr) *error = "Refusing to overwrite symbolic link in map cache.";
            return false;
        }
        std::error_code rm_ec;
        fs::remove(dest, rm_ec);
        ec.clear();
        fs::rename(tmp, dest, ec);
        if (ec) {
            fs::remove(tmp, rm_ec);
            if (error != nullptr) *error = "Could not commit atomic map cache write.";
            return false;
        }
    }
    return true;
}

bool ends_with_ascii_ci(std::string_view s, std::string_view suffix) noexcept {
    if (s.size() < suffix.size()) return false;
    const size_t off = s.size() - suffix.size();
    for (size_t i = 0u; i < suffix.size(); ++i) {
        const char a = (s[off + i] >= 'A' && s[off + i] <= 'Z') ? static_cast<char>(s[off + i] - 'A' + 'a') : s[off + i];
        const char b = (suffix[i] >= 'A' && suffix[i] <= 'Z') ? static_cast<char>(suffix[i] - 'A' + 'a') : suffix[i];
        if (a != b) return false;
    }
    return true;
}

bool equals_ascii_ci(std::string_view a, std::string_view b) noexcept {
    if (a.size() != b.size()) return false;
    for (size_t i = 0u; i < a.size(); ++i) {
        const char ca = (a[i] >= 'A' && a[i] <= 'Z') ? static_cast<char>(a[i] - 'A' + 'a') : a[i];
        const char cb = (b[i] >= 'A' && b[i] <= 'Z') ? static_cast<char>(b[i] - 'A' + 'a') : b[i];
        if (ca != cb) return false;
    }
    return true;
}

}  // namespace

std::string format_hash_hex64(uint64_t hash) {
    static constexpr char kHex[] = "0123456789abcdef";
    std::string out(16u, '0');
    for (int i = 15; i >= 0; --i) {
        out[static_cast<size_t>(i)] = kHex[hash & 0xFu];
        hash >>= 4u;
    }
    return out;
}

bool parse_hash_hex64(std::string_view hex, uint64_t& out) noexcept {
    if (hex.size() != 16u) return false;
    uint64_t v = 0u;
    for (const char ch : hex) {
        uint64_t digit = 0u;
        if (ch >= '0' && ch <= '9') {
            digit = static_cast<uint64_t>(ch - '0');
        } else if (ch >= 'a' && ch <= 'f') {
            digit = static_cast<uint64_t>(ch - 'a' + 10);
        } else if (ch >= 'A' && ch <= 'F') {
            digit = static_cast<uint64_t>(ch - 'A' + 10);
        } else {
            return false;
        }
        v = (v << 4u) | digit;
    }
    out = v;
    return true;
}

bool is_official_map_filename(std::string_view filename) noexcept {
    static constexpr std::array<std::string_view, 6> kOfficial = {{
        "tiny.lvl", "small.lvl", "medium.lvl", "gauntlet.lvl", "treasure.lvl", "islands.lvl"
    }};
    for (const std::string_view official : kOfficial) {
        if (equals_ascii_ci(filename, official)) return true;
    }
    return false;
}

std::string map_file_stem(std::string_view filename) {
    if (ends_with_ascii_ci(filename, ".lvl")) {
        return std::string(filename.substr(0u, filename.size() - 4u));
    }
    return std::string(filename);
}

std::string sanitize_catalog_text(std::string_view raw, size_t max_len) {
    std::string out;
    out.reserve(std::min(raw.size(), max_len));
    bool prev_space = true;  // trims leading whitespace
    for (const char ch : raw) {
        const unsigned char u = static_cast<unsigned char>(ch);
        if (u == '\t' || u == '\r' || u == '\n' || u == ' ') {
            if (!prev_space && out.size() < max_len) {
                out.push_back(' ');
                prev_space = true;
            }
            continue;
        }
        if (u < 0x20u || u == 0x7Fu) continue;
        if (out.size() >= max_len) break;
        out.push_back(ch);
        prev_space = false;
    }
    while (!out.empty() && out.back() == ' ') out.pop_back();
    return out;
}

bool is_safe_same_origin_png_path(std::string_view path) noexcept {
    if (path.size() < 6u || path.size() > 256u || path.front() != '/') return false;
    if (!ends_with_ascii_ci(path, ".png")) return false;
    for (size_t i = 0u; i < path.size(); ++i) {
        const unsigned char u = static_cast<unsigned char>(path[i]);
        if (u <= 0x20u || u >= 0x7Fu) return false;
        if (path[i] == '?' || path[i] == '#' || path[i] == '\\') return false;
        if (path[i] == '.' && i + 1u < path.size() && path[i + 1u] == '.') return false;
    }
    return true;
}

std::string thumb_cache_filename(uint64_t hash) {
    if (hash == 0u) return {};
    return format_hash_hex64(hash) + "_640.png";
}

std::string thumb_cache_path(const std::string& cache_dir, uint64_t hash) {
    if (cache_dir.empty() || hash == 0u) return {};
    return (fs::path(cache_dir) / "thumbs" / thumb_cache_filename(hash)).string();
}

bool parse_map_catalog_json(std::string_view json_text, std::vector<RemoteMapInfo>& out, std::string* error) {
    out.clear();
    if (json_text.size() > kMaxCatalogJsonBytes) {
        if (error != nullptr) *error = "Map catalog JSON exceeds 2 MiB limit.";
        return false;
    }
    AppJson root;
    if (!parse_app_json(json_text, root, error)) return false;

    const AppJson* list = nullptr;
    if (root.is_object()) {
        const AppJson* maps = root.find("maps");
        if (maps != nullptr && maps->is_array()) {
            list = maps;
        }
    } else if (root.is_array()) {
        list = &root;
    }
    if (list == nullptr) {
        if (error != nullptr) *error = "Missing maps array in catalog JSON.";
        return false;
    }

    const size_t count = std::min(list->size(), kMaxCatalogEntries);
    out.reserve(count);
    std::unordered_set<std::string> seen;
    seen.reserve(count + 8u);

    for (size_t i = 0u; i < count; ++i) {
        const AppJson& item = list->at(i);
        if (!item.is_object()) continue;

        std::string filename = item.get("file").as_string_or("");
        if (filename.empty()) filename = item.get("name").as_string_or("");
        if (!net::valid_map_name(filename)) continue;

        const std::string low_key = to_lower_ascii(filename);
        if (!seen.insert(low_key).second) continue;

        RemoteMapInfo info;
        info.filename = std::move(filename);

        const std::string hash_hex = item.get("hash").as_string_or("");
        uint64_t parsed_hash = 0u;
        if (parse_hash_hex64(hash_hex, parsed_hash)) {
            info.hash = parsed_hash;
        }

        const int64_t raw_size = item.get("size").as_int_or(0);
        if (raw_size > 0) {
            info.file_size = static_cast<uint64_t>(std::min<int64_t>(raw_size, 64LL * 1024LL * 1024LL));
        }

        const AppJson* width_node = item.find("width");
        if (width_node == nullptr) width_node = item.find("cols");
        const AppJson* height_node = item.find("height");
        if (height_node == nullptr) height_node = item.find("rows");
        info.width = width_node != nullptr
            ? static_cast<int32_t>(std::clamp<int64_t>(width_node->as_int_or(0), 0, 2048))
            : 0;
        info.height = height_node != nullptr
            ? static_cast<int32_t>(std::clamp<int64_t>(height_node->as_int_or(0), 0, 2048))
            : 0;

        info.minutes = static_cast<int32_t>(std::clamp<int64_t>(item.get("minutes").as_int_or(0), 0, 999));
        info.players = static_cast<int32_t>(std::clamp<int64_t>(item.get("players").as_int_or(4), 2, 4));
        info.description = sanitize_catalog_text(item.get("description").as_string_or(""), 240u);
        info.maker = sanitize_catalog_text(item.get("maker").as_string_or(""), 64u);

        std::string kind = item.get("kind").as_string_or("");
        if (kind.empty()) kind = item.get("category").as_string_or("");
        if (kind.empty()) kind = item.get("source").as_string_or("");
        info.kind = to_lower_ascii(sanitize_catalog_text(kind, 32u));

        info.original = item.get("original").as_bool_or(false) ||
                        info.kind == "original" ||
                        is_official_map_filename(info.filename);
        info.is_extended = (info.kind == "extended") || (info.width > 128) || (info.height > 128);
        info.online = item.get("online").as_bool_or(true);

        const std::string thumb = item.get("thumb").as_string_or("");
        if (is_safe_same_origin_png_path(thumb)) {
            info.thumb_path = thumb;
        }

        out.push_back(std::move(info));
    }
    return true;
}

bool load_catalog_cache(const std::string& cache_dir, std::vector<RemoteMapInfo>& out, std::string* error) {
    out.clear();
    if (cache_dir.empty()) {
        if (error != nullptr) *error = "Empty map cache directory.";
        return false;
    }
    const fs::path base(cache_dir);
    const fs::path file = base / "catalog.json";
    if (has_symlink_in_cache_chain(base, {}, file)) {
        if (error != nullptr) *error = "Refusing to read symbolic link catalog.json.";
        return false;
    }
    std::error_code ec;
    const fs::file_status st = fs::symlink_status(file, ec);
    if (ec || !fs::is_regular_file(st)) {
        if (error != nullptr) *error = "Cached catalog.json not found.";
        return false;
    }
    const uintmax_t sz = fs::file_size(file, ec);
    if (ec || sz == 0u || sz > kMaxCatalogJsonBytes) {
        if (error != nullptr) *error = "Cached catalog.json size out of bounds.";
        return false;
    }
    std::ifstream in(file, std::ios::binary);
    if (!in) {
        if (error != nullptr) *error = "Could not open cached catalog.json.";
        return false;
    }
    std::string text(static_cast<size_t>(sz), '\0');
    if (!in.read(&text[0], static_cast<std::streamsize>(text.size()))) {
        if (error != nullptr) *error = "Could not read cached catalog.json.";
        return false;
    }
    return parse_map_catalog_json(text, out, error);
}

bool save_catalog_cache_atomic(const std::string& cache_dir, std::string_view raw_json, std::string* error) {
    if (cache_dir.empty()) {
        if (error != nullptr) *error = "Empty map cache directory.";
        return false;
    }
    if (raw_json.empty() || raw_json.size() > kMaxCatalogJsonBytes) {
        if (error != nullptr) *error = "Map catalog JSON size out of bounds.";
        return false;
    }
    std::vector<RemoteMapInfo> check;
    if (!parse_map_catalog_json(raw_json, check, error)) return false;

    const fs::path base(cache_dir);
    const fs::path file = base / "catalog.json";
    return atomic_write_bytes_no_symlink(
        base, file, reinterpret_cast<const uint8_t*>(raw_json.data()), raw_json.size(), error);
}

std::string lookup_cached_thumb_path(const std::string& cache_dir, uint64_t hash) {
    if (cache_dir.empty() || hash == 0u) return {};
    const fs::path base(cache_dir);
    const fs::path thumbs = base / "thumbs";
    const fs::path file = thumbs / thumb_cache_filename(hash);
    if (has_symlink_in_cache_chain(base, thumbs, file)) return {};
    std::error_code ec;
    const fs::file_status st = fs::symlink_status(file, ec);
    if (ec || !fs::is_regular_file(st)) return {};
    const uintmax_t sz = fs::file_size(file, ec);
    if (ec || sz < 33u || sz > kMapThumbnailMaxBytes) return {};
    return file.string();
}

void prune_thumb_disk_cache(const std::string& cache_dir,
                            size_t max_bytes,
                            size_t max_files,
                            const std::string& keep_filename) {
    if (cache_dir.empty()) return;
    const fs::path base(cache_dir);
    const fs::path thumbs = base / "thumbs";
    if (is_symlink_path(base) || is_symlink_path(thumbs)) return;

    std::error_code ec;
    if (!fs::exists(thumbs, ec) || !fs::is_directory(thumbs, ec)) return;

    struct DiskEntry {
        fs::path path;
        std::string name;
        size_t bytes{0};
        fs::file_time_type mtime{};
    };

    std::vector<DiskEntry> entries;
    size_t total_bytes = 0u;
    size_t total_files = 0u;

    for (const auto& dir_ent : fs::directory_iterator(thumbs, ec)) {
        if (ec) break;
        std::error_code item_ec;
        const fs::file_status st = fs::symlink_status(dir_ent.path(), item_ec);
        if (item_ec || fs::is_symlink(st) || !fs::is_regular_file(st)) continue;
        const std::string name = dir_ent.path().filename().string();
        // Skip active temp files written concurrently by other workers/processes.
        if (name.rfind(".tmp.", 0u) == 0u) continue;
        if (!ends_with_ascii_ci(name, ".png")) continue;
        const uintmax_t sz = fs::file_size(dir_ent.path(), item_ec);
        if (item_ec) continue;
        const auto mt = fs::last_write_time(dir_ent.path(), item_ec);
        total_bytes += static_cast<size_t>(sz);
        ++total_files;
        if (!keep_filename.empty() && name == keep_filename) continue;
        entries.push_back(DiskEntry{dir_ent.path(), name, static_cast<size_t>(sz), mt});
    }

    if (total_bytes <= max_bytes && total_files <= max_files) return;

    std::sort(entries.begin(), entries.end(), [](const DiskEntry& a, const DiskEntry& b) {
        if (a.mtime != b.mtime) return a.mtime < b.mtime;
        return a.name < b.name;
    });

    for (const DiskEntry& e : entries) {
        if (total_bytes <= max_bytes && total_files <= max_files) break;
        std::error_code rm_ec;
        if (fs::remove(e.path, rm_ec) && !rm_ec) {
            total_bytes = (total_bytes >= e.bytes) ? (total_bytes - e.bytes) : 0u;
            if (total_files > 0u) --total_files;
        }
    }
}

bool validate_and_store_thumb_png(const std::string& cache_dir,
                                  uint64_t hash,
                                  const std::vector<uint8_t>& png_bytes,
                                  std::string* out_path,
                                  std::string* error,
                                  size_t max_disk_bytes,
                                  size_t max_disk_files) {
    if (out_path != nullptr) out_path->clear();
    if (cache_dir.empty() || hash == 0u) {
        if (error != nullptr) *error = "Invalid map thumbnail cache parameters.";
        return false;
    }
    int32_t w = 0;
    int32_t h = 0;
    if (!validate_map_thumbnail_png(png_bytes.data(), png_bytes.size(), &w, &h, error)) {
        return false;
    }

    const fs::path base(cache_dir);
    const std::string filename = thumb_cache_filename(hash);
    const fs::path dest = base / "thumbs" / filename;
    if (!atomic_write_bytes_no_symlink(base, dest, png_bytes.data(), png_bytes.size(), error)) {
        return false;
    }
    prune_thumb_disk_cache(cache_dir, max_disk_bytes, max_disk_files, filename);
    if (out_path != nullptr) *out_path = dest.string();
    return true;
}

// ============================================================================
// MapCatalogClient
// ============================================================================

MapCatalogClient::~MapCatalogClient() {
    stop();
}

bool MapCatalogClient::load_from_cache(const std::string& cache_dir) {
    std::vector<RemoteMapInfo> cached;
    std::string err;
    if (!load_catalog_cache(cache_dir, cached, &err)) return false;
    std::lock_guard<std::mutex> lk(mu_);
    cache_dir_ = cache_dir;
    snapshot_.maps = std::move(cached);
    snapshot_.loaded = true;
    snapshot_.from_cache = true;
    ++snapshot_.generation;
    return true;
}

bool MapCatalogClient::start(const std::string& base_url, const std::string& cache_dir, int refresh_interval_ms) {
#if defined(__EMSCRIPTEN__)
    (void)base_url;
    (void)refresh_interval_ms;
    load_from_cache(cache_dir);
    return false;
#else
    HttpBaseUrl parsed;
    std::string why;
    if (!parse_http_base_url(base_url, parsed, why) ||
        !is_http_origin_allowed(parsed) ||
        !is_url_allowed_in_build(format_http_base_url(parsed))) {
        return false;
    }
    stop();

    std::vector<RemoteMapInfo> cached;
    const bool had_cache = load_catalog_cache(cache_dir, cached, nullptr);
    {
        std::lock_guard<std::mutex> lk(mu_);
        base_ = std::move(parsed);
        cache_dir_ = cache_dir;
        refresh_interval_ms_ = std::clamp(refresh_interval_ms, 5000, 600000);
        refresh_requested_ = false;
        consecutive_failures_ = 0u;
        const uint64_t next_gen = snapshot_.generation + (had_cache ? 1u : 0u);
        snapshot_ = MapCatalogSnapshot{};
        snapshot_.running = true;
        snapshot_.loading = true;
        snapshot_.generation = next_gen;
        if (had_cache) {
            snapshot_.maps = std::move(cached);
            snapshot_.loaded = true;
            snapshot_.from_cache = true;
        }
        stop_.store(false, std::memory_order_release);
    }
    worker_ = std::thread([this]() { worker_loop(); });
    return true;
#endif
}

void MapCatalogClient::stop() {
#if !defined(__EMSCRIPTEN__)
    stop_.store(true, std::memory_order_release);
    cv_.notify_all();
    if (worker_.joinable()) worker_.join();
#endif
    std::lock_guard<std::mutex> lk(mu_);
    snapshot_.running = false;
    snapshot_.loading = false;
}

void MapCatalogClient::refresh_now() {
#if !defined(__EMSCRIPTEN__)
    if (stop_.load(std::memory_order_acquire)) return;
    {
        std::lock_guard<std::mutex> lk(mu_);
        refresh_requested_ = true;
        consecutive_failures_ = 0u;
    }
    cv_.notify_all();
#endif
}

MapCatalogSnapshot MapCatalogClient::snapshot() const {
    std::lock_guard<std::mutex> lk(mu_);
    return snapshot_;
}

bool MapCatalogClient::find_by_filename(std::string_view filename, RemoteMapInfo& out) const {
    if (filename.empty()) return false;
    std::lock_guard<std::mutex> lk(mu_);
    for (const RemoteMapInfo& m : snapshot_.maps) {
        if (m.filename == filename) {
            out = m;
            return true;
        }
    }
    for (const RemoteMapInfo& m : snapshot_.maps) {
        if (equals_ascii_ci(m.filename, filename)) {
            out = m;
            return true;
        }
    }
    return false;
}

uint64_t MapCatalogClient::hash_for_filename(std::string_view filename) const {
    RemoteMapInfo info;
    return find_by_filename(filename, info) ? info.hash : 0u;
}

bool MapCatalogClient::running() const noexcept {
    return !stop_.load(std::memory_order_acquire);
}

#if !defined(__EMSCRIPTEN__)
void MapCatalogClient::worker_loop() {
    while (!stop_.load(std::memory_order_acquire)) {
        poll_once();
        if (stop_.load(std::memory_order_acquire)) break;
        std::unique_lock<std::mutex> lk(mu_);
        uint64_t delay_ms = static_cast<uint64_t>(refresh_interval_ms_);
        if (consecutive_failures_ > 0u) {
            static constexpr std::array<uint64_t, 4> kBackoffMs = {{5000u, 15000u, 30000u, 60000u}};
            const size_t idx = std::min<size_t>(static_cast<size_t>(consecutive_failures_ - 1u), kBackoffMs.size() - 1u);
            delay_ms = std::min<uint64_t>(delay_ms, kBackoffMs[idx]);
        }
        cv_.wait_for(lk, std::chrono::milliseconds(delay_ms), [this]() {
            return stop_.load(std::memory_order_acquire) || refresh_requested_;
        });
        refresh_requested_ = false;
    }
}

void MapCatalogClient::poll_once() {
    HttpBaseUrl base_copy;
    std::string cache_copy;
    {
        std::lock_guard<std::mutex> lk(mu_);
        base_copy = base_;
        cache_copy = cache_dir_;
        snapshot_.loading = true;
    }

    HttpRequest req;
    req.method = "GET";
    req.path = base_copy.base_path + "/maps/all";
    req.accept = "application/json";
    req.timeout_ms = kRequestTimeoutMs;
    req.max_body_bytes = kMaxCatalogJsonBytes;
    req.require_tls_for_remote = true;

    const HttpResponse resp = http_request_once(base_copy, req, stop_);
    if (stop_.load(std::memory_order_acquire)) return;

    std::vector<RemoteMapInfo> parsed;
    std::string parse_err;
    const std::string body = resp.ok() ? resp.body_text() : std::string();
    const bool ok = resp.ok() && parse_map_catalog_json(body, parsed, &parse_err);

    if (ok && !cache_copy.empty()) {
        save_catalog_cache_atomic(cache_copy, body, nullptr);
    }

    std::lock_guard<std::mutex> lk(mu_);
    snapshot_.loading = false;
    if (ok) {
        snapshot_.maps = std::move(parsed);
        snapshot_.loaded = true;
        snapshot_.ok = true;
        snapshot_.from_cache = false;
        snapshot_.error.clear();
        ++snapshot_.generation;
        consecutive_failures_ = 0u;
    } else {
        snapshot_.ok = false;
        snapshot_.error = !parse_err.empty() ? parse_err
                        : !resp.error.empty() ? resp.error
                        : std::string("Could not refresh map catalog.");
        if (consecutive_failures_ < 1000u) ++consecutive_failures_;
    }
}
#endif

// ============================================================================
// MapThumbFetcher
// ============================================================================

MapThumbFetcher::~MapThumbFetcher() {
    stop();
}

void MapThumbFetcher::set_cache_dir(const std::string& cache_dir) {
    std::lock_guard<std::mutex> lk(mu_);
    if (cache_dir_ != cache_dir) {
        cache_dir_ = cache_dir;
        entries_.clear();
    }
}

bool MapThumbFetcher::start(const std::string& base_url, const std::string& cache_dir, size_t workers) {
#if defined(__EMSCRIPTEN__)
    (void)base_url;
    (void)workers;
    set_cache_dir(cache_dir);
    return false;
#else
    HttpBaseUrl parsed;
    std::string why;
    if (!parse_http_base_url(base_url, parsed, why) ||
        !is_http_origin_allowed(parsed) ||
        !is_url_allowed_in_build(format_http_base_url(parsed))) {
        return false;
    }
    stop();

    const size_t n_workers = std::clamp<size_t>(workers, 1u, kMaxWorkers);
    {
        std::lock_guard<std::mutex> lk(mu_);
        base_ = std::move(parsed);
        cache_dir_ = cache_dir;
        entries_.clear();
        high_queue_.clear();
        normal_queue_.clear();
        newly_ready_paths_.clear();
        stop_.store(false, std::memory_order_release);
    }
    workers_.reserve(n_workers);
    for (size_t i = 0u; i < n_workers; ++i) {
        workers_.emplace_back([this]() { worker_loop(); });
    }
    return true;
#endif
}

void MapThumbFetcher::stop() {
#if !defined(__EMSCRIPTEN__)
    stop_.store(true, std::memory_order_release);
    cv_.notify_all();
    for (std::thread& t : workers_) {
        if (t.joinable()) t.join();
    }
    workers_.clear();
#endif
    std::lock_guard<std::mutex> lk(mu_);
    high_queue_.clear();
    normal_queue_.clear();
    for (auto it = entries_.begin(); it != entries_.end(); ) {
        if (it->second.state == EntryState::Queued || it->second.state == EntryState::InFlight) {
            it = entries_.erase(it);
        } else {
            ++it;
        }
    }
}

std::string MapThumbFetcher::resolve_or_request(const std::string& filename,
                                                uint64_t hash,
                                                bool high_priority,
                                                const std::string& thumb_url_hint) {
    if (hash == 0u) return {};

    std::string cache_copy;
    {
        std::lock_guard<std::mutex> lk(mu_);
        cache_copy = cache_dir_;
        if (cache_copy.empty()) return {};
        auto it = entries_.find(hash);
        if (it != entries_.end() && it->second.state == EntryState::Ready && !it->second.path.empty()) {
            return it->second.path;
        }
    }

    // Check persistent disk cache (shared with prior runs and Electron client).
    const std::string cached = lookup_cached_thumb_path(cache_copy, hash);
    if (!cached.empty()) {
        // Touch mtime once on first hit in this session so LRU pruning keeps actively viewed thumbnails.
        std::error_code ec;
        fs::last_write_time(fs::path(cached), fs::file_time_type::clock::now(), ec);
        std::lock_guard<std::mutex> lk(mu_);
        TrackEntry& entry = entries_[hash];
        entry.state = EntryState::Ready;
        entry.path = cached;
        return cached;
    }

#if !defined(__EMSCRIPTEN__)
    if (stop_.load(std::memory_order_acquire) || !net::valid_map_name(filename)) {
        return {};
    }

    const auto now = std::chrono::steady_clock::now();
    std::lock_guard<std::mutex> lk(mu_);
    if (stop_.load(std::memory_order_acquire)) return {};

    auto it = entries_.find(hash);
    if (it != entries_.end()) {
        if (it->second.state == EntryState::Ready) return it->second.path;
        if (it->second.state == EntryState::InFlight) return {};
        if (it->second.state == EntryState::Failed && now < it->second.retry_after) return {};
        if (it->second.state == EntryState::Queued) {
            if (high_priority && !it->second.high_priority) {
                // Promote queued normal-priority job to front of high_queue_.
                for (auto qit = normal_queue_.begin(); qit != normal_queue_.end(); ++qit) {
                    if (qit->hash == hash) {
                        Job promoted = std::move(*qit);
                        promoted.high_priority = true;
                        normal_queue_.erase(qit);
                        high_queue_.push_front(std::move(promoted));
                        it->second.high_priority = true;
                        break;
                    }
                }
            }
            return {};
        }
    }

    // Bound queue memory: drop oldest normal-priority item when full.
    if (high_queue_.size() + normal_queue_.size() >= kMaxThumbQueueDepth) {
        if (!normal_queue_.empty()) {
            const uint64_t dropped_hash = normal_queue_.back().hash;
            normal_queue_.pop_back();
            entries_.erase(dropped_hash);
        } else if (!high_priority) {
            return {};
        }
    }

    Job job;
    job.filename = filename;
    job.hash = hash;
    job.thumb_hint = is_safe_same_origin_png_path(thumb_url_hint) ? thumb_url_hint : std::string();
    job.high_priority = high_priority;

    TrackEntry& te = entries_[hash];
    te.state = EntryState::Queued;
    te.high_priority = high_priority;
    te.path.clear();

    if (high_priority) {
        high_queue_.push_front(std::move(job));
    } else {
        normal_queue_.push_back(std::move(job));
    }
    cv_.notify_one();
#else
    (void)filename;
    (void)high_priority;
    (void)thumb_url_hint;
#endif
    return {};
}

std::vector<std::string> MapThumbFetcher::take_ready_paths() {
    std::lock_guard<std::mutex> lk(mu_);
    std::vector<std::string> out;
    out.swap(newly_ready_paths_);
    return out;
}

void MapThumbFetcher::set_disk_quota_for_test(size_t max_bytes, size_t max_files) {
    std::lock_guard<std::mutex> lk(mu_);
    max_disk_bytes_ = max_bytes;
    max_disk_files_ = max_files;
}

bool MapThumbFetcher::running() const noexcept {
    return !stop_.load(std::memory_order_acquire);
}

#if !defined(__EMSCRIPTEN__)
void MapThumbFetcher::worker_loop() {
    while (true) {
        Job job;
        {
            std::unique_lock<std::mutex> lk(mu_);
            cv_.wait(lk, [this]() {
                return stop_.load(std::memory_order_acquire) || !high_queue_.empty() || !normal_queue_.empty();
            });
            if (stop_.load(std::memory_order_acquire)) return;
            if (!high_queue_.empty()) {
                job = std::move(high_queue_.front());
                high_queue_.pop_front();
            } else {
                job = std::move(normal_queue_.front());
                normal_queue_.pop_front();
            }
            auto it = entries_.find(job.hash);
            if (it != entries_.end()) {
                it->second.state = EntryState::InFlight;
            }
        }
        run_job(job);
    }
}

void MapThumbFetcher::run_job(const Job& job) {
    HttpBaseUrl base_copy;
    std::string cache_copy;
    size_t max_bytes = kMaxThumbDiskBytes;
    size_t max_files = kMaxThumbDiskFiles;
    {
        std::lock_guard<std::mutex> lk(mu_);
        base_copy = base_;
        cache_copy = cache_dir_;
        max_bytes = max_disk_bytes_;
        max_files = max_disk_files_;
    }

    // Fast re-check in case another process wrote the file while queued.
    const std::string existing = lookup_cached_thumb_path(cache_copy, job.hash);
    if (!existing.empty()) {
        std::lock_guard<std::mutex> lk(mu_);
        TrackEntry& te = entries_[job.hash];
        te.state = EntryState::Ready;
        te.path = existing;
        newly_ready_paths_.push_back(existing);
        completed_gen_.fetch_add(1u, std::memory_order_release);
        return;
    }

    const std::string stem = map_file_stem(job.filename);
    const std::string encoded_stem = percent_encode_uri_segment(stem);
    if (encoded_stem.empty()) {
        std::lock_guard<std::mutex> lk(mu_);
        TrackEntry& te = entries_[job.hash];
        te.state = EntryState::Failed;
        te.retry_after = std::chrono::steady_clock::now() + std::chrono::seconds(kThumbPermanentRetrySec);
        return;
    }

    std::vector<std::string> candidate_paths;
    candidate_paths.reserve(3u);
    auto add_unique = [&](const std::string& p) {
        if (p.empty()) return;
        for (const std::string& cur : candidate_paths) {
            if (cur == p) return;
        }
        candidate_paths.push_back(p);
    };

    // Primary: HD 640x640 3D preview (clean path, zero query string).
    add_unique(base_copy.base_path + "/maps/previews_3d/" + encoded_stem + ".png");
    // Optional safe same-origin PNG hint from catalog (e.g. custom preview path).
    if (!job.thumb_hint.empty()) {
        if (!base_copy.base_path.empty() && job.thumb_hint.rfind(base_copy.base_path + "/", 0u) == 0u) {
            add_unique(job.thumb_hint);
        } else {
            add_unique(base_copy.base_path + job.thumb_hint);
        }
    }
    // Fallback: 2D classic preview PNG endpoint.
    add_unique(base_copy.base_path + "/maps/previews/" + encoded_stem + ".png");

    bool transport_failed = false;
    for (const std::string& path : candidate_paths) {
        if (stop_.load(std::memory_order_acquire)) return;

        HttpRequest req;
        req.method = "GET";
        req.path = path;
        req.accept = "image/png, */*";
        req.timeout_ms = kRequestTimeoutMs;
        req.max_body_bytes = kMapThumbnailMaxBytes;
        req.require_tls_for_remote = true;
        req.read_error_body = false;

        const HttpResponse resp = http_request_once(base_copy, req, stop_);
        if (stop_.load(std::memory_order_acquire)) return;

        if (resp.err_kind == HttpErrKind::None && resp.status_code == 200) {
            std::string saved_path;
            if (validate_and_store_thumb_png(
                    cache_copy, job.hash, resp.body, &saved_path, nullptr, max_bytes, max_files)) {
                std::lock_guard<std::mutex> lk(mu_);
                TrackEntry& te = entries_[job.hash];
                te.state = EntryState::Ready;
                te.path = saved_path;
                newly_ready_paths_.push_back(saved_path);
                completed_gen_.fetch_add(1u, std::memory_order_release);
                return;
            }
            continue;
        }

        if (resp.status_code == 0) {
            transport_failed = true;
            break;
        }
    }

    std::lock_guard<std::mutex> lk(mu_);
    TrackEntry& te = entries_[job.hash];
    te.state = EntryState::Failed;
    te.retry_after = std::chrono::steady_clock::now() +
                     std::chrono::seconds(transport_failed ? kThumbTransientRetrySec : kThumbPermanentRetrySec);
}
#endif

}  // namespace ants::app
