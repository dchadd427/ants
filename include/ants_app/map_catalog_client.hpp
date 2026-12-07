#pragma once

// Unified persistent map cache (`--map-cache` / `<settings_dir>/maps_cache`),
// live `/maps/all` catalog client (`MapCatalogClient`), and prioritized async
// 640x640 HD thumbnail fetcher (`MapThumbFetcher`).
//
// Cache directory layout (shared 1:1 with map_fetch.cpp and electron-client/src/map_cache.js):
//   <cache_dir>/catalog.json              last-good /maps/all response (atomic temp+rename, <= 2 MiB)
//   <cache_dir>/<MapName>.lvl             on-demand verified .lvl map files (via map_fetch.cpp)
//   <cache_dir>/thumbs/<16hex>_640.png    content-addressed HD thumbnails keyed by FNV-1a 64 hash
//                                         (PNG magic + IHDR <= 640 + <= 2 MiB; bounded 256 MiB / 1000 files)
//
// Pure parsing, hashing, and disk-cache helpers compile on every platform (including Emscripten);
// background HTTP threads are native-only (!__EMSCRIPTEN__).

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <mutex>
#include <string>
#include <string_view>
#include <thread>
#include <unordered_map>
#include <vector>

#include "ants_app/http_client.hpp"
#include "ants_app/map_thumbnail.hpp"

namespace ants::app {

inline constexpr size_t kMaxCatalogJsonBytes = 2u * 1024u * 1024u;     // 2 MiB cap for catalog.json and /maps/all
inline constexpr size_t kMaxCatalogEntries = 4096u;                    // safety cap on untrusted catalog entry count
inline constexpr size_t kMaxThumbDiskBytes = 256u * 1024u * 1024u;     // 256 MiB bounded LRU disk quota
inline constexpr size_t kMaxThumbDiskFiles = 1000u;                    // 1000-file bounded LRU disk quota

/// Metadata for one map advertised by GET /maps/all (or loaded from cached catalog.json).
struct RemoteMapInfo {
    std::string filename;       // validated via net::valid_map_name (e.g. "TREASURE.LVL", "Arena.lvl")
    uint64_t hash{0};           // FNV-1a 64 hash of the .lvl file (0 if omitted by an older server)
    uint64_t file_size{0};      // .lvl byte size (0 if omitted)
    int32_t width{0};           // tile columns ("width" or "cols")
    int32_t height{0};          // tile rows ("height" or "rows")
    int32_t minutes{0};         // default match length in minutes
    int32_t players{4};         // player count (clamped 2..4)
    std::string description;    // sanitized printable text (<= 240 bytes)
    std::string maker;          // sanitized printable text (<= 64 bytes)
    std::string kind;           // lowercased kind/category/source ("classic", "extended", "community", ...)
    std::string thumb_path;     // optional validated same-origin PNG path (starts with '/', ends with ".png", no query)
    bool original{false};       // true for the 6 bundled official maps
    bool is_extended{false};    // true for extended format or dimensions > 128x128
    bool online{true};          // false when disallowed for online lobbies
};

/// Snapshot exposed to the UI thread by MapCatalogClient (mutex-guarded copy, never blocks rendering).
struct MapCatalogSnapshot {
    bool running{false};
    bool loading{false};
    bool loaded{false};
    bool ok{false};
    bool from_cache{false};
    uint64_t generation{0};     // monotonically incremented whenever the catalog updates
    std::string error;
    std::vector<RemoteMapInfo> maps;
};

/// Formats a 64-bit hash as 16 lowercase hexadecimal characters.
std::string format_hash_hex64(uint64_t hash);

/// Parses exactly 16 hexadecimal characters (case-insensitive) into `out`.
bool parse_hash_hex64(std::string_view hex, uint64_t& out) noexcept;

/// True when `filename` matches one of the 6 bundled official `.LVL` filenames (ASCII case-insensitive).
bool is_official_map_filename(std::string_view filename) noexcept;

/// Strips trailing `.lvl` / `.LVL` extension (case-insensitive) from a map filename.
std::string map_file_stem(std::string_view filename);

/// Sanitizes untrusted server text (strips ASCII control chars, collapses whitespace, clamps length).
std::string sanitize_catalog_text(std::string_view raw, size_t max_len);

/// Validates an optional same-origin PNG path hint (starts with '/', no "..", no '?' or '#', ends with ".png").
bool is_safe_same_origin_png_path(std::string_view path) noexcept;

/// Returns `<16-hex-hash>_640.png` (empty when `hash == 0`).
std::string thumb_cache_filename(uint64_t hash);

/// Returns `<cache_dir>/thumbs/<16-hex-hash>_640.png` (empty when `cache_dir` is empty or `hash == 0`).
std::string thumb_cache_path(const std::string& cache_dir, uint64_t hash);

/// Parses `/maps/all` (or `catalog.json`) JSON text into `out`, validating names/hashes and sanitizing untrusted fields.
bool parse_map_catalog_json(std::string_view json_text, std::vector<RemoteMapInfo>& out, std::string* error = nullptr);

/// Loads and parses `<cache_dir>/catalog.json` (refusing symlinks and files > kMaxCatalogJsonBytes).
bool load_catalog_cache(const std::string& cache_dir, std::vector<RemoteMapInfo>& out, std::string* error = nullptr);

/// Validates `raw_json` and writes `<cache_dir>/catalog.json` atomically (temp + rename, refusing symlinks).
bool save_catalog_cache_atomic(const std::string& cache_dir, std::string_view raw_json, std::string* error = nullptr);

/// Validates PNG magic, IHDR dimensions (<= 640x640), and size (<= 2 MiB), writes atomically into
/// `<cache_dir>/thumbs/<16hex>_640.png` (refusing symlinks), and enforces the bounded LRU disk quota.
bool validate_and_store_thumb_png(const std::string& cache_dir,
                                  uint64_t hash,
                                  const std::vector<uint8_t>& png_bytes,
                                  std::string* out_path = nullptr,
                                  std::string* error = nullptr,
                                  size_t max_disk_bytes = kMaxThumbDiskBytes,
                                  size_t max_disk_files = kMaxThumbDiskFiles);

/// Returns the cached thumbnail path `<cache_dir>/thumbs/<16hex>_640.png` if present as a valid regular non-symlink file,
/// else returns an empty string.
std::string lookup_cached_thumb_path(const std::string& cache_dir, uint64_t hash);

/// Enforces the bounded LRU disk quota in `<cache_dir>/thumbs` by removing oldest-mtime PNG files first.
/// Never removes `keep_filename` (if non-empty) and skips symlinks/temp files.
void prune_thumb_disk_cache(const std::string& cache_dir,
                            size_t max_bytes = kMaxThumbDiskBytes,
                            size_t max_files = kMaxThumbDiskFiles,
                            const std::string& keep_filename = {});

/// Non-blocking live server catalog client for GET /maps/all backed by `<cache_dir>/catalog.json`.
class MapCatalogClient {
public:
    static constexpr int kDefaultRefreshIntervalMs = 120000;
    static constexpr int kRequestTimeoutMs = 12000;

    MapCatalogClient() = default;
    ~MapCatalogClient();
    MapCatalogClient(const MapCatalogClient&) = delete;
    MapCatalogClient& operator=(const MapCatalogClient&) = delete;

    /// Synchronously loads `<cache_dir>/catalog.json` into the snapshot (safe offline / cold boot).
    bool load_from_cache(const std::string& cache_dir);

    /// Starts (or restarts) background refreshing of `<base_url>/maps/all` (TLS-enforced for remote hosts,
    /// loopback guarded in release builds). Immediately loads `catalog.json` if present before the first HTTP poll.
    bool start(const std::string& base_url,
               const std::string& cache_dir,
               int refresh_interval_ms = kDefaultRefreshIntervalMs);

    /// Stops background polling and joins the worker thread cleanly.
    void stop();

    /// Triggers an immediate background refresh (no-op if not running).
    void refresh_now();

    /// Thread-safe snapshot copy for the UI thread.
    MapCatalogSnapshot snapshot() const;

    /// Looks up a map entry by filename (exact match first, then ASCII case-insensitive).
    bool find_by_filename(std::string_view filename, RemoteMapInfo& out) const;

    /// Convenience helper returning the catalog FNV-1a 64 hash for `filename` (0 if unknown).
    uint64_t hash_for_filename(std::string_view filename) const;

    bool running() const noexcept;

private:
#if !defined(__EMSCRIPTEN__)
    void worker_loop();
    void poll_once();
#endif

    mutable std::mutex mu_;
    std::condition_variable cv_;
    HttpBaseUrl base_{};
    std::string cache_dir_;
    std::atomic<bool> stop_{true};
    MapCatalogSnapshot snapshot_{};
#if !defined(__EMSCRIPTEN__)
    int refresh_interval_ms_{kDefaultRefreshIntervalMs};
    bool refresh_requested_{false};
    uint32_t consecutive_failures_{0u};
    std::thread worker_;
#endif
};

/// Prioritized, deduplicated, bounded-concurrency async HD map thumbnail fetcher.
/// Downloads `<base>/maps/previews_3d/<encoded-stem>.png` (falling back to `/maps/previews/<encoded-stem>.png`)
/// and validates + stores atomically into `<cache_dir>/thumbs/<16hex>_640.png`.
class MapThumbFetcher {
public:
    static constexpr size_t kDefaultWorkers = 2u;
    static constexpr size_t kMaxWorkers = 3u;
    static constexpr int kRequestTimeoutMs = 15000;

    MapThumbFetcher() = default;
    ~MapThumbFetcher();
    MapThumbFetcher(const MapThumbFetcher&) = delete;
    MapThumbFetcher& operator=(const MapThumbFetcher&) = delete;

    /// Sets the disk cache directory for offline lookups even before/without `start()`.
    void set_cache_dir(const std::string& cache_dir);

    /// Starts (or restarts) the bounded worker pool against `<base_url>` and `<cache_dir>`.
    /// Enforces TLS for remote hosts and build-time loopback rules; returns false if `base_url` is rejected.
    bool start(const std::string& base_url,
               const std::string& cache_dir,
               size_t workers = kDefaultWorkers);

    /// Stops all worker threads and joins them cleanly.
    void stop();

    /// Resolves `<cache_dir>/thumbs/<16hex>_640.png` immediately if present on disk; otherwise enqueues
    /// an async fetch (deduplicated; `high_priority` promotes to the front of the queue) and returns empty string.
    std::string resolve_or_request(const std::string& filename,
                                   uint64_t hash,
                                   bool high_priority = false,
                                   const std::string& thumb_url_hint = {});

    /// Monotonically incremented each time a thumbnail finishes downloading and is stored on disk.
    uint64_t completed_generation() const noexcept {
        return completed_gen_.load(std::memory_order_acquire);
    }

    /// Drains newly stored thumbnail file paths so the renderer can invalidate any cached misses.
    std::vector<std::string> take_ready_paths();

    /// Overrides the disk quota (for deterministic unit testing).
    void set_disk_quota_for_test(size_t max_bytes, size_t max_files);

    bool running() const noexcept;

private:
    enum class EntryState : uint8_t {
        Queued,
        InFlight,
        Ready,
        Failed,
    };

    struct Job {
        std::string filename;
        uint64_t hash{0};
        std::string thumb_hint;
        bool high_priority{false};
    };

    struct TrackEntry {
        EntryState state{EntryState::Queued};
        std::string path;
        std::chrono::steady_clock::time_point retry_after{};
        bool high_priority{false};
    };

#if !defined(__EMSCRIPTEN__)
    void worker_loop();
    void run_job(const Job& job);
#endif

    mutable std::mutex mu_;
    std::condition_variable cv_;
    HttpBaseUrl base_{};
    std::string cache_dir_;
    std::atomic<bool> stop_{true};
    std::atomic<uint64_t> completed_gen_{0u};
    size_t max_disk_bytes_{kMaxThumbDiskBytes};
    size_t max_disk_files_{kMaxThumbDiskFiles};
    std::unordered_map<uint64_t, TrackEntry> entries_;
    std::deque<Job> high_queue_;
    std::deque<Job> normal_queue_;
    std::vector<std::string> newly_ready_paths_;
#if !defined(__EMSCRIPTEN__)
    std::vector<std::thread> workers_;
#endif
};

}  // namespace ants::app
