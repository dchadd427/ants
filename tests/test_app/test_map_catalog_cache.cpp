// Unit & live-loopback tests for Wave 2 / Track 8 Part 2:
//   - Unified persistent `--map-cache` layout (`catalog.json`, `thumbs/<16hex>_640.png`)
//   - `MapCatalogClient` (/maps/all live refresh, cold-boot catalog.json, offline fallback, TLS policy)
//   - `MapThumbFetcher` (priority queue, dedup, /maps/previews_3d -> /maps/previews fallback, percent-encoding, LRU disk quota)
//   - `map_thumbnail` 640px / 2 MiB validation caps while keeping 300px classic default
//   - `Renderer` bounded 48-entry PNG LRU cache, retry-on-new-file, and `Gl2dBackend` mipmaps (GL_LINEAR_MIPMAP_LINEAR)
//   - `MapSelect3D` native GPU square PNG rendering (no 185px box_downscale / non-square distortion), remote catalog
//     browsing without `.lvl` on disk, offline 6-official-map fallback, and `OnlineLobbies3D` HD thumbnail resolution.

#include "ants_app/gl_api.hpp"
#include "ants_app/map_catalog_client.hpp"
#include "ants_app/map_select_3d.hpp"
#include "ants_app/map_thumbnail.hpp"
#include "ants_app/online_lobbies_3d.hpp"
#include "ants_app/png_decode.hpp"
#include "ants_app/png_encode.hpp"
#include "ants_app/render_backend.hpp"
#include "ants_app/renderer.hpp"
#include "ants_assets/asset_archive.hpp"
#include "ants_assets/lvl_parser.hpp"
#include "ants_net/protocol.hpp"
#include "ants_net/tcp.hpp"
#include "ants_test_paths.hpp"
#include "../common/test_assert.hpp"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iomanip>
#include <iostream>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

using namespace ants;
using namespace ants::app;
namespace fs = std::filesystem;

namespace {

int g_test_count = 0;
int g_test_failures = 0;
int g_assert_count = 0;

void run_test_case(const std::string& name, const std::function<void()>& fn) {
    if (const char* filter = std::getenv("ANTS_TEST_FILTER")) {
        if (name.find(filter) == std::string::npos) return;
    }
    ++g_test_count;
    std::cout << "  RUNNING: " << std::left << std::setw(86) << name.substr(0, 86) << " ... " << std::flush;
    const int prev = g_test_failures;
    fn();
    if (g_test_failures == prev) std::cout << "PASS\n";
}

std::vector<uint8_t> make_solid_png(int32_t w, int32_t h, uint8_t r, uint8_t g, uint8_t b) {
    std::vector<uint8_t> rgb(static_cast<size_t>(w) * static_cast<size_t>(h) * 3u);
    for (int32_t y = 0; y < h; ++y) {
        for (int32_t x = 0; x < w; ++x) {
            const size_t i = (static_cast<size_t>(y) * static_cast<size_t>(w) + static_cast<size_t>(x)) * 3u;
            const bool checker = (((x / 4) + (y / 4)) & 1) != 0;
            rgb[i + 0u] = checker ? r : static_cast<uint8_t>(r / 2u);
            rgb[i + 1u] = checker ? g : static_cast<uint8_t>(g / 2u);
            rgb[i + 2u] = checker ? b : static_cast<uint8_t>(b / 2u);
        }
    }
    const std::string encoded = encode_png_rgb(rgb.data(), w, h);
    return std::vector<uint8_t>(encoded.begin(), encoded.end());
}

void write_bytes(const fs::path& p, const std::vector<uint8_t>& bytes) {
    std::error_code ec;
    fs::create_directories(p.parent_path(), ec);
    std::ofstream out(p, std::ios::binary | std::ios::trunc);
    out.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
}

class ScopedTempDir {
public:
    explicit ScopedTempDir(const std::string& tag) {
        const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
        path_ = fs::temp_directory_path() / ("ants_test_" + tag + "_" + std::to_string(stamp));
        std::error_code ec;
        fs::remove_all(path_, ec);
        fs::create_directories(path_, ec);
    }
    ~ScopedTempDir() {
        std::error_code ec;
        fs::remove_all(path_, ec);
    }
    const fs::path& path() const noexcept { return path_; }
    std::string str() const { return path_.string(); }

private:
    fs::path path_;
};

// Loopback HTTP server serving /maps/all, /maps/previews_3d/*.png, and /maps/previews/*.png.
class MockMapServer {
public:
    MockMapServer() : listener_(net::TcpListener::listen(0, true)) {
        if (listener_) {
            worker_ = std::thread([this]() { serve_loop(); });
        }
    }
    ~MockMapServer() {
        stop_.store(true, std::memory_order_release);
        if (worker_.joinable()) worker_.join();
    }

    uint16_t port() const noexcept { return listener_ ? listener_->port() : uint16_t{0}; }

    void set_route(std::string path, std::string content_type, std::vector<uint8_t> body, int delay_ms = 0) {
        std::lock_guard<std::mutex> lk(mu_);
        routes_[std::move(path)] = Route{std::move(content_type), std::move(body), delay_ms};
    }

    void set_drop_all(bool drop) noexcept { drop_all_.store(drop, std::memory_order_release); }

    std::vector<std::string> requested_paths() const {
        std::lock_guard<std::mutex> lk(mu_);
        return requests_;
    }

private:
    struct Route {
        std::string content_type;
        std::vector<uint8_t> body;
        int delay_ms{0};
    };

    void serve_loop() {
        while (!stop_.load(std::memory_order_acquire)) {
            auto stream = listener_->accept_stream();
            if (!stream) {
                std::this_thread::sleep_for(std::chrono::milliseconds(5));
                continue;
            }
            handle_one(*stream);
        }
    }

    void handle_one(net::TcpStream& s) {
        std::string req;
        uint8_t buf[2048];
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(1500);
        while (!stop_.load(std::memory_order_acquire) && std::chrono::steady_clock::now() < deadline) {
            const long n = s.recv(buf, sizeof(buf));
            if (n > 0) {
                req.append(reinterpret_cast<const char*>(buf), static_cast<size_t>(n));
                if (req.find("\r\n\r\n") != std::string::npos) break;
            } else if (n < 0) {
                return;
            } else {
                std::this_thread::sleep_for(std::chrono::milliseconds(2));
            }
        }
        if (drop_all_.load(std::memory_order_acquire)) {
            s.close();
            return;
        }
        std::string path;
        if (req.rfind("GET ", 0u) == 0u) {
            const size_t sp = req.find(' ', 4u);
            if (sp != std::string::npos) path = req.substr(4u, sp - 4u);
        }
        Route found;
        bool has_route = false;
        {
            std::lock_guard<std::mutex> lk(mu_);
            requests_.push_back(path);
            auto it = routes_.find(path);
            if (it != routes_.end()) {
                found = it->second;
                has_route = true;
            }
        }
        if (has_route && found.delay_ms > 0) {
            std::this_thread::sleep_for(std::chrono::milliseconds(found.delay_ms));
        }
        std::string hdr;
        const uint8_t* body_ptr = nullptr;
        size_t body_len = 0u;
        const std::string not_found = "not found";
        if (has_route) {
            hdr = "HTTP/1.1 200 OK\r\nContent-Type: " + found.content_type +
                  "\r\nContent-Length: " + std::to_string(found.body.size()) +
                  "\r\nConnection: close\r\n\r\n";
            body_ptr = found.body.data();
            body_len = found.body.size();
        } else {
            hdr = "HTTP/1.1 404 Not Found\r\nContent-Type: text/plain\r\nContent-Length: " +
                  std::to_string(not_found.size()) + "\r\nConnection: close\r\n\r\n";
            body_ptr = reinterpret_cast<const uint8_t*>(not_found.data());
            body_len = not_found.size();
        }
        auto send_all = [&](const uint8_t* ptr, size_t len) {
            size_t sent = 0u;
            while (sent < len && !stop_.load(std::memory_order_acquire)) {
                const long n = s.send(ptr + sent, len - sent);
                if (n < 0) break;
                if (n > 0) sent += static_cast<size_t>(n);
                else std::this_thread::sleep_for(std::chrono::milliseconds(1));
            }
        };
        send_all(reinterpret_cast<const uint8_t*>(hdr.data()), hdr.size());
        if (body_len > 0u) send_all(body_ptr, body_len);
        s.close();
    }

    std::unique_ptr<net::TcpListener> listener_;
    std::atomic<bool> stop_{false};
    std::atomic<bool> drop_all_{false};
    mutable std::mutex mu_;
    std::unordered_map<std::string, Route> routes_;
    std::vector<std::string> requests_;
    std::thread worker_;
};

class RecordingRenderer final : public IRenderer {
public:
    struct PngCall {
        std::string path;
        int32_t dx{0}, dy{0}, dw{0}, dh{0};
        int32_t sx{0}, sy{0}, sw{0}, sh{0};
    };
    struct RgbaCall {
        int32_t x{0}, y{0}, w{0}, h{0};
    };

    std::vector<PngCall> pngs;
    std::vector<RgbaCall> rgba_images;
    std::vector<std::string> texts;

    void clear() {
        pngs.clear();
        rgba_images.clear();
        texts.clear();
    }
    bool has_text(const std::string& t) const {
        for (const std::string& s : texts) {
            if (s == t) return true;
        }
        return false;
    }

    void draw_sprite(uint32_t, int32_t, int32_t, bool) override {}
    void draw_named_sprite(const std::string&, int32_t, int32_t, bool) override {}
    void fill_rect(int32_t, int32_t, int32_t, int32_t, assets::ColorRGBA) override {}
    void draw_rect(int32_t, int32_t, int32_t, int32_t, assets::ColorRGBA) override {}
    void draw_text(const std::string& text, int32_t, int32_t, assets::ColorRGBA) override { texts.push_back(text); }
    void draw_text(const std::string& text, int32_t, int32_t, assets::ColorRGBA, FontSize) override { texts.push_back(text); }
    void draw_text_squeezed(const std::string& text, int32_t, int32_t, assets::ColorRGBA, FontSize, int32_t) override { texts.push_back(text); }
    void set_hud_team(uint8_t) override {}
    void draw_rgba_image(int32_t x, int32_t y, int32_t w, int32_t h, const uint8_t*) override {
        rgba_images.push_back(RgbaCall{x, y, w, h});
    }
    bool draw_png_file(const std::string& path, int32_t dx, int32_t dy, int32_t dw, int32_t dh,
                       int32_t sx = 0, int32_t sy = 0, int32_t sw = 0, int32_t sh = 0) override {
        pngs.push_back(PngCall{path, dx, dy, dw, dh, sx, sy, sw, sh});
        return true;
    }
};

}  // namespace

int main(int argc, char* argv[]) {
    (void)argc;
    (void)argv;
    std::cout << "=== Map Catalog Cache, Async HD Thumbnails, Mipmaps & LRU ===\n";

    // MC1: catalog.json atomic save/load, hash/size/alias parsing, untrusted text sanitization, >2 MiB cap
    TEST_CASE("MC1 catalog.json atomic save/load, hash/size parsing, untrusted sanitization & 2 MiB cap") {
        ScopedTempDir tmp("mc1");

        const std::string raw =
            R"({"format":2,"maps":[)"
            R"({"file":"TREASURE.LVL","hash":"0123456789abcdef","size":14208,"width":60,"height":60,"minutes":12,"players":4,"original":true,"kind":"classic","description":"Classic\t\ntreasure\u0007 map!","thumb":"/maps/previews_3d/TREASURE.png"},)"
            R"({"name":"Canyon Pass (2v2).lvl","hash":"FEDCBA9876543210","size":22500,"cols":140,"rows":96,"minutes":20,"players":4,"category":"extended","maker":"Maker\nOne","description":"Wide valley","thumb":"/maps/previews_3d/Canyon%20Pass%20(2v2).png?evil=1"},)"
            R"({"file":"../escape.lvl","hash":"1111111111111111","size":100,"width":32,"height":32},)"
            R"({"file":"Community Arena.lvl","hash":"aabbccddeeff0011","size":8192,"width":48,"height":48,"minutes":10,"players":2,"source":"community","thumb":"/maps/previews/Community%20Arena.png"})"
            R"(]})";

        std::vector<RemoteMapInfo> parsed;
        std::string err;
        ASSERT_TRUE(parse_map_catalog_json(raw, parsed, &err));
        // Path traversal entry "../escape.lvl" is strictly rejected by net::valid_map_name.
        ASSERT_EQ(parsed.size(), size_t{3});

        ASSERT_EQ(parsed[0].filename, std::string("TREASURE.LVL"));
        ASSERT_EQ(parsed[0].hash, uint64_t{0x0123456789abcdefULL});
        ASSERT_EQ(parsed[0].file_size, uint64_t{14208});
        ASSERT_EQ(parsed[0].width, 60);
        ASSERT_EQ(parsed[0].height, 60);
        ASSERT_EQ(parsed[0].minutes, 12);
        ASSERT_EQ(parsed[0].players, 4);
        ASSERT_TRUE(parsed[0].original);
        ASSERT_FALSE(parsed[0].is_extended);
        ASSERT_EQ(parsed[0].description, std::string("Classic treasure map!"));
        ASSERT_EQ(parsed[0].thumb_path, std::string("/maps/previews_3d/TREASURE.png"));

        ASSERT_EQ(parsed[1].filename, std::string("Canyon Pass (2v2).lvl"));
        ASSERT_EQ(parsed[1].hash, uint64_t{0xfedcba9876543210ULL});
        ASSERT_EQ(parsed[1].file_size, uint64_t{22500});
        ASSERT_EQ(parsed[1].width, 140);
        ASSERT_EQ(parsed[1].height, 96);
        ASSERT_TRUE(parsed[1].is_extended);
        ASSERT_FALSE(parsed[1].original);
        ASSERT_EQ(parsed[1].maker, std::string("Maker One"));
        // Query string on thumb path is strictly refused!
        ASSERT_TRUE(parsed[1].thumb_path.empty());

        ASSERT_EQ(parsed[2].filename, std::string("Community Arena.lvl"));
        ASSERT_EQ(parsed[2].hash, uint64_t{0xaabbccddeeff0011ULL});
        ASSERT_EQ(parsed[2].thumb_path, std::string("/maps/previews/Community%20Arena.png"));

        // Atomic save and reload round-trip.
        ASSERT_TRUE(save_catalog_cache_atomic(tmp.str(), raw, &err));
        ASSERT_TRUE(fs::is_regular_file(tmp.path() / "catalog.json"));
        std::vector<RemoteMapInfo> reloaded;
        ASSERT_TRUE(load_catalog_cache(tmp.str(), reloaded, &err));
        ASSERT_EQ(reloaded.size(), size_t{3});
        ASSERT_EQ(reloaded[1].hash, uint64_t{0xfedcba9876543210ULL});

        // Reject oversized (> 2 MiB) catalog JSON.
        std::string huge(kMaxCatalogJsonBytes + 64u, ' ');
        ASSERT_FALSE(parse_map_catalog_json(huge, reloaded, &err));
        ASSERT_FALSE(save_catalog_cache_atomic(tmp.str(), huge, &err));
    } TEST_END();

    // MC2: Content-addressed thumbs/<16hex>_640.png validation, 640px / 2 MiB caps, LRU disk eviction, symlink refusal
    TEST_CASE("MC2 thumbs/<hash>_640.png PNG magic/IHDR 640px & 2 MiB validation, LRU eviction & symlinks") {
        ScopedTempDir tmp("mc2");

        const uint64_t h1 = 0x1122334455667788ULL;
        const std::vector<uint8_t> png_640 = make_solid_png(640, 640, 48, 172, 92);
        ASSERT_LE(png_640.size(), kMapThumbnailMaxBytes);

        int32_t vw = 0, vh = 0;
        std::string err;
        ASSERT_TRUE(validate_map_thumbnail_png(png_640.data(), png_640.size(), &vw, &vh, &err));
        ASSERT_EQ(vw, 640);
        ASSERT_EQ(vh, 640);

        // Reject 641x640 PNG (exceeds 640 side cap).
        const std::vector<uint8_t> png_641 = make_solid_png(641, 640, 100, 100, 100);
        ASSERT_FALSE(validate_map_thumbnail_png(png_641.data(), png_641.size(), &vw, &vh, &err));

        // Reject non-PNG bytes.
        const std::vector<uint8_t> junk = {'G', 'I', 'F', '8', '9', 'a', 0, 1, 2, 3, 4, 5, 6, 7, 8, 9,
                                           0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 0, 1, 2, 3, 4, 5, 6, 7, 8};
        ASSERT_FALSE(validate_map_thumbnail_png(junk.data(), junk.size(), &vw, &vh, &err));

        // Reject > 2 MiB PNG payload.
        std::vector<uint8_t> too_big = png_640;
        too_big.resize(kMapThumbnailMaxBytes + 1u, 0u);
        ASSERT_FALSE(validate_map_thumbnail_png(too_big.data(), too_big.size(), &vw, &vh, &err));

        // Store valid 640x640 PNG content-addressed under thumbs/<16hex>_640.png.
        std::string saved;
        ASSERT_TRUE(validate_and_store_thumb_png(tmp.str(), h1, png_640, &saved, &err));
        ASSERT_TRUE(saved.find("1122334455667788_640.png") != std::string::npos);
        ASSERT_EQ(lookup_cached_thumb_path(tmp.str(), h1), saved);

        // Reject storing invalid 641px PNG.
        std::string bad_saved;
        ASSERT_FALSE(validate_and_store_thumb_png(tmp.str(), 0x2222222222222222ULL, png_641, &bad_saved, &err));
        ASSERT_TRUE(lookup_cached_thumb_path(tmp.str(), 0x2222222222222222ULL).empty());

        // Bounded LRU disk eviction: store 6 tiny PNGs with max_files = 3 -> oldest 3 evicted, newest 3 kept.
        ScopedTempDir lru_dir("mc2_lru");
        const std::vector<uint8_t> tiny = make_solid_png(16, 16, 200, 140, 40);
        const auto base_time = fs::file_time_type::clock::now() - std::chrono::seconds(60);
        for (uint64_t i = 1u; i <= 6u; ++i) {
            std::string p;
            ASSERT_TRUE(validate_and_store_thumb_png(lru_dir.str(), i, tiny, &p, &err, 1024u * 1024u, 3u));
            std::error_code ec;
            fs::last_write_time(fs::path(p), base_time + std::chrono::seconds(static_cast<int>(i * 5u)), ec);
        }
        // Final explicit prune with keep_filename = 6 ensures strictly <= 3 files and oldest (1,2,3) removed.
        prune_thumb_disk_cache(lru_dir.str(), 1024u * 1024u, 3u, thumb_cache_filename(6u));
        size_t remaining = 0u;
        for (uint64_t i = 1u; i <= 6u; ++i) {
            if (!lookup_cached_thumb_path(lru_dir.str(), i).empty()) ++remaining;
        }
        ASSERT_LE(remaining, size_t{3});
        ASSERT_FALSE(lookup_cached_thumb_path(lru_dir.str(), 6u).empty());
        ASSERT_TRUE(lookup_cached_thumb_path(lru_dir.str(), 1u).empty());

        // Symlink refusal (when OS permits creating symlinks without admin privilege).
        {
            ScopedTempDir sym_dir("mc2_sym");
            const fs::path decoy = sym_dir.path() / "decoy.png";
            write_bytes(decoy, tiny);
            std::error_code ec;
            fs::create_directories(sym_dir.path() / "thumbs", ec);
            const fs::path sym_target = sym_dir.path() / "thumbs" / thumb_cache_filename(0x9999999999999999ULL);
            fs::create_symlink(decoy, sym_target, ec);
            if (!ec) {
                ASSERT_TRUE(lookup_cached_thumb_path(sym_dir.str(), 0x9999999999999999ULL).empty());
                ASSERT_FALSE(validate_and_store_thumb_png(sym_dir.str(), 0x9999999999999999ULL, tiny, &saved, &err));
            }
        }
    } TEST_END();

    // MC3: make_map_thumbnail supports 640px while preserving 300px default and rejecting >640
    TEST_CASE("MC3 make_map_thumbnail preserves 300px default, supports 640px HD, rejects >640") {
        ASSERT_EQ(kMapThumbnailSide, 300);
        ASSERT_EQ(kMapThumbnailMaxSide, 640);
        ASSERT_EQ(kMapThumbnailMaxBytes, size_t{2u * 1024u * 1024u});

        assets::LevelData lvl;
        ASSERT_TRUE(lvl.load_from_file(std::string(ORIGINAL_ASSETS_DIR) + "/Maps/TREASURE.LVL"));
        std::array<assets::ColorRGBA, 256> pal{};
        for (size_t i = 0u; i < 256u; ++i) {
            pal[i] = assets::ColorRGBA{static_cast<uint8_t>(i), static_cast<uint8_t>(255u - i), 80u, 255u};
        }
        RecordingRenderer rec;
        const MapThumbnail t300 = make_map_thumbnail(rec, lvl, pal);
        ASSERT_TRUE(t300.valid());
        ASSERT_EQ(t300.width, 300);
        ASSERT_EQ(t300.height, 300);

        const MapThumbnail t640 = make_map_thumbnail(rec, lvl, pal, kMapThumbnailMaxSide);
        ASSERT_TRUE(t640.valid());
        ASSERT_EQ(t640.width, 640);
        ASSERT_EQ(t640.height, 640);

        const MapThumbnail t641 = make_map_thumbnail(rec, lvl, pal, 641);
        ASSERT_FALSE(t641.valid());
    } TEST_END();

    // MC4: MapCatalogClient live /maps/all refresh + cold-boot catalog.json + offline fallback + TLS enforcement
    TEST_CASE("MC4 MapCatalogClient cold-boot cache, live /maps/all refresh, offline fallback & TLS guard") {
        ScopedTempDir tmp("mc4");

        // Pre-seed catalog.json for instant cold-boot / offline verification.
        const std::string cached_json =
            R"({"format":2,"maps":[{"file":"OfflineCached.lvl","hash":"000000000000aaaa","size":4096,"width":40,"height":40,"minutes":10,"players":2}]})";
        ASSERT_TRUE(save_catalog_cache_atomic(tmp.str(), cached_json));

        MapCatalogClient client;
        // TLS enforcement: plain http:// to non-loopback host is strictly refused.
        ASSERT_FALSE(client.start("http://beta.playants.org", tmp.str()));
        ASSERT_FALSE(client.running());

        // Instant offline cache load without any server.
        ASSERT_TRUE(client.load_from_cache(tmp.str()));
        {
            const MapCatalogSnapshot snap = client.snapshot();
            ASSERT_TRUE(snap.loaded);
            ASSERT_TRUE(snap.from_cache);
            ASSERT_EQ(snap.maps.size(), size_t{1});
            ASSERT_EQ(snap.maps[0].filename, std::string("OfflineCached.lvl"));
        }

        // Start loopback mock server returning updated /maps/all catalog.
        MockMapServer srv;
        ASSERT_GT(srv.port(), uint16_t{0});
        const std::string live_json =
            R"({"format":2,"maps":[)"
            R"({"file":"TREASURE.LVL","hash":"1111222233334444","size":12345,"width":60,"height":60,"minutes":12,"players":4,"original":true},)"
            R"({"file":"Live Valley.lvl","hash":"5555666677778888","size":9999,"width":80,"height":64,"minutes":15,"players":4,"kind":"classic"})"
            R"(]})";
        srv.set_route("/maps/all", "application/json",
                      std::vector<uint8_t>(live_json.begin(), live_json.end()));

        const std::string base = "http://127.0.0.1:" + std::to_string(srv.port());
        ASSERT_TRUE(client.start(base, tmp.str(), 60000));

        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
        bool refreshed = false;
        while (std::chrono::steady_clock::now() < deadline) {
            const MapCatalogSnapshot snap = client.snapshot();
            if (snap.ok && !snap.from_cache && snap.maps.size() == 2u) {
                refreshed = true;
                break;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(15));
        }
        ASSERT_TRUE(refreshed);
        ASSERT_EQ(client.hash_for_filename("live valley.lvl"), uint64_t{0x5555666677778888ULL});

        // Verify catalog.json on disk was atomically updated with the live catalog.
        std::vector<RemoteMapInfo> disk_maps;
        ASSERT_TRUE(load_catalog_cache(tmp.str(), disk_maps));
        ASSERT_EQ(disk_maps.size(), size_t{2});

        // Server drops connections -> cached live entries stay intact (graceful offline fallback).
        srv.set_drop_all(true);
        client.refresh_now();
        std::this_thread::sleep_for(std::chrono::milliseconds(120));
        ASSERT_EQ(client.snapshot().maps.size(), size_t{2});
        client.stop();
    } TEST_END();

    // MC5: MapThumbFetcher priority, dedup, percent-encoding, /maps/previews_3d -> /maps/previews 404 fallback
    TEST_CASE("MC5 MapThumbFetcher priority queue, percent-encoding, 3D->2D fallback & disk cache reuse") {
        ScopedTempDir tmp("mc5");
        MockMapServer srv;
        ASSERT_GT(srv.port(), uint16_t{0});

        const std::vector<uint8_t> png_a = make_solid_png(64, 64, 40, 200, 90);
        const std::vector<uint8_t> png_b = make_solid_png(64, 64, 220, 140, 40);
        const std::vector<uint8_t> png_c = make_solid_png(64, 64, 80, 120, 230);

        // Map A: special characters in filename, served on primary /maps/previews_3d/
        srv.set_route("/maps/previews_3d/Test%20Players%20Map%20%281%29.png", "image/png", png_a, 25);
        // Map B: missing on /maps/previews_3d/ -> falls back cleanly to /maps/previews/
        srv.set_route("/maps/previews/FallbackMap.png", "image/png", png_b, 10);
        // Map C: high-priority selected map
        srv.set_route("/maps/previews_3d/PrioritySelected.png", "image/png", png_c, 5);

        const std::string base = "http://127.0.0.1:" + std::to_string(srv.port());
        MapThumbFetcher fetcher;
        ASSERT_FALSE(fetcher.start("http://beta.playants.org", tmp.str()));
        ASSERT_TRUE(fetcher.start(base, tmp.str(), 1u));  // 1 worker makes priority ordering deterministic!

        const uint64_t ha = 0xaaaa000000000001ULL;
        const uint64_t hb = 0xbbbb000000000002ULL;
        const uint64_t hc = 0xcccc000000000003ULL;

        // First call enqueues A (normal, immediately picked up by worker with 25ms delay), then B (normal), then C (high!).
        ASSERT_TRUE(fetcher.resolve_or_request("Test Players Map (1).lvl", ha, false).empty());
        ASSERT_TRUE(fetcher.resolve_or_request("FallbackMap.lvl", hb, false).empty());
        ASSERT_TRUE(fetcher.resolve_or_request("FallbackMap.lvl", hb, false).empty());  // dedup
        ASSERT_TRUE(fetcher.resolve_or_request("PrioritySelected.lvl", hc, true).empty());

        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
        while (std::chrono::steady_clock::now() < deadline) {
            if (fetcher.completed_generation() >= 3u) break;
            std::this_thread::sleep_for(std::chrono::milliseconds(15));
        }
        ASSERT_EQ(fetcher.completed_generation(), uint64_t{3});

        const std::string pa = fetcher.resolve_or_request("Test Players Map (1).lvl", ha, false);
        const std::string pb = fetcher.resolve_or_request("FallbackMap.lvl", hb, false);
        const std::string pc = fetcher.resolve_or_request("PrioritySelected.lvl", hc, true);
        ASSERT_FALSE(pa.empty());
        ASSERT_FALSE(pb.empty());
        ASSERT_FALSE(pc.empty());
        ASSERT_EQ(fetcher.take_ready_paths().size(), size_t{3});

        // Verify clean paths (no query strings) and priority: PrioritySelected requested BEFORE FallbackMap!
        const std::vector<std::string> reqs = srv.requested_paths();
        size_t idx_c = reqs.size();
        size_t idx_b_3d = reqs.size();
        size_t idx_b_2d = reqs.size();
        for (size_t i = 0u; i < reqs.size(); ++i) {
            ASSERT_EQ(reqs[i].find('?'), std::string::npos);
            if (reqs[i].find("PrioritySelected.png") != std::string::npos) idx_c = std::min(idx_c, i);
            if (reqs[i] == "/maps/previews_3d/FallbackMap.png") idx_b_3d = std::min(idx_b_3d, i);
            if (reqs[i] == "/maps/previews/FallbackMap.png") idx_b_2d = std::min(idx_b_2d, i);
        }
        ASSERT_LT(idx_c, idx_b_3d);
        ASSERT_LT(idx_b_3d, idx_b_2d);
        fetcher.stop();

        // Cold restart offline: cached thumbs resolve immediately from disk with zero network activity.
        MapThumbFetcher offline_fetcher;
        offline_fetcher.set_cache_dir(tmp.str());
        ASSERT_EQ(offline_fetcher.resolve_or_request("Test Players Map (1).lvl", ha, false), pa);
        ASSERT_EQ(offline_fetcher.resolve_or_request("FallbackMap.lvl", hb, false), pb);
    } TEST_END();

    // MC6: Renderer bounded PNG LRU cache (<= 48), retry-on-new-file, and Gl2dBackend mipmaps
    TEST_CASE("MC6 Renderer bounded 48-entry PNG LRU, retry-on-new-file & Gl2dBackend mipmaps") {
        ScopedTempDir tmp("mc6");
        const std::vector<uint8_t> sample_png = make_solid_png(64, 64, 56, 180, 110);

        if (SDL_Init(SDL_INIT_VIDEO) != 0) {
            ASSERT_TRUE(false);
        } else {
            // Try real OpenGL 3.3 Core window first; gracefully fall back to hidden software window if headless/dummy.
            SDL_Window* win = nullptr;
            bool using_gl = false;
            Renderer renderer;
            assets::AssetArchive dummy_assets;
            const char* drv = std::getenv("SDL_VIDEODRIVER");
            const bool is_dummy = (drv != nullptr && std::strcmp(drv, "dummy") == 0);
            if (!is_dummy) {
                Gl2dBackend::configure_gl_attributes();
                win = SDL_CreateWindow("ants_test_mc6", SDL_WINDOWPOS_UNDEFINED, SDL_WINDOWPOS_UNDEFINED,
                                       640, 480, SDL_WINDOW_OPENGL | SDL_WINDOW_HIDDEN);
                if (win != nullptr && renderer.init(win, dummy_assets, BackendKind::Gl2d)) {
                    using_gl = true;
                } else if (win != nullptr) {
                    SDL_DestroyWindow(win);
                    win = nullptr;
                }
            }
            if (!using_gl) {
                win = SDL_CreateWindow("ants_test_mc6_sw", SDL_WINDOWPOS_UNDEFINED, SDL_WINDOWPOS_UNDEFINED,
                                       640, 480, SDL_WINDOW_HIDDEN);
                ASSERT_TRUE(win != nullptr);
                ASSERT_TRUE(renderer.init(win, dummy_assets, BackendKind::Sdl2d));
            }
            renderer.set_canvas_size(640, 480);

            // 1. Retry-on-new-file: missing file fails first, then succeeds automatically once written to disk!
            const fs::path late_png = tmp.path() / "late_thumb.png";
            renderer.begin_frame();
            ASSERT_FALSE(renderer.draw_png_file(late_png.string(), 10, 10, 200, 200));
            write_bytes(late_png, sample_png);
            ASSERT_TRUE(renderer.draw_png_file(late_png.string(), 10, 10, 200, 200));
            // Also draw shrunk to lobby card size (~90px) using full-image mipmaps.
            ASSERT_TRUE(renderer.draw_png_file(late_png.string(), 240, 10, 96, 60));

            // 2. Bounded LRU texture eviction: draw 60 distinct PNGs -> live GPU cache never exceeds 48!
            for (int i = 0; i < 60; ++i) {
                const fs::path p = tmp.path() / ("lru_" + std::to_string(i) + ".png");
                write_bytes(p, sample_png);
                ASSERT_TRUE(renderer.draw_png_file(p.string(), 0, 0, 64, 64));
                ASSERT_LE(renderer.png_texture_count(), Renderer::kMaxPngTextures);
            }
            ASSERT_EQ(renderer.png_texture_count(), Renderer::kMaxPngTextures);

            // Explicit invalidation drops the entry cleanly.
            const fs::path last_p = tmp.path() / "lru_59.png";
            renderer.invalidate_png_texture(last_p.string());
            ASSERT_EQ(renderer.png_texture_count(), Renderer::kMaxPngTextures - 1u);

            renderer.end_frame();
            if (using_gl) {
                ASSERT_EQ(gl::get_error(), gl::kNoError);
            }

            renderer.shutdown();
            if (win != nullptr) SDL_DestroyWindow(win);
            SDL_Quit();
        }
    } TEST_END();

    // MC7: MapSelect3D native square GPU PNG rendering, remote-only catalog browsing, offline 6-official fallback & OnlineLobbies3D thumb resolver
    TEST_CASE("MC7 MapSelect3D native GPU PNG (no 185px squash), remote browsing, offline 6-map fallback & OnlineLobbies3D") {
        ScopedTempDir tmp("mc7");
        assets::AssetArchive meta;
        ASSERT_TRUE(meta.load_metadata_file("assets/metadata/anim_meta.bin"));

        // 1. Offline 6-official-map fallback with empty Community/Extended dirs & empty cache.
        ui_3d::MapSelect3D ms;
        ms.init(std::string(ORIGINAL_ASSETS_DIR) + "/Maps", "", (tmp.path() / "empty_comm").string(),
                (tmp.path() / "empty_ext").string());
        ms.set_map_cache_dir(tmp.str());
        ms.enter(false);
        ASSERT_EQ(ms.entries_for(ui_3d::MapCategory::Original).size(), size_t{6});
        ASSERT_EQ(ms.entries_for(ui_3d::MapCategory::Community).size(), size_t{0});

        // Official TREASURE.LVL draws native-res GPU PNG centered square via draw_png_file (zero rgba_images box_downscale!).
        ASSERT_TRUE(ms.select_by_filename("TREASURE.LVL"));
        RecordingRenderer rec;
        ms.render(rec, meta, 960, 540);
        ASSERT_EQ(rec.rgba_images.size(), size_t{0});
        ASSERT_EQ(rec.pngs.size(), size_t{1});
        ASSERT_TRUE(rec.pngs[0].path.find("preview_treasure.png") != std::string::npos);
        ASSERT_EQ(rec.pngs[0].dw, rec.pngs[0].dh);  // Centered square: zero non-square double distortion!
        ASSERT_GT(rec.pngs[0].dw, 150);
        ASSERT_EQ(rec.pngs[0].sw, 0);               // Full-image draw triggers hardware mipmaps in Renderer::draw_png_file
        ASSERT_EQ(rec.pngs[0].sh, 0);

        // 2. Merge remote catalog containing a non-square community map whose .lvl is NOT on disk.
        const uint64_t remote_hash = 0xdeadbeefcafebabeULL;
        RemoteMapInfo remote{};
        remote.filename = "Cloud Mesa.lvl";
        remote.hash = remote_hash;
        remote.file_size = 12000u;
        remote.width = 96;
        remote.height = 48;  // non-square map!
        remote.minutes = 15;
        remote.players = 4;
        remote.description = "Remote cloud map";
        ms.merge_remote_catalog({remote}, tmp.str());

        ASSERT_EQ(ms.entries_for(ui_3d::MapCategory::Community).size(), size_t{1});
        ASSERT_TRUE(ms.select_by_filename("Cloud Mesa.lvl"));
        ASSERT_TRUE(ms.selected_map_path().empty());
        ASSERT_EQ(ms.selected_map_filename(), std::string("Cloud Mesa.lvl"));

        // Before HD PNG finishes downloading: shows "Loading preview..." without requiring .lvl on disk.
        rec.clear();
        ms.render(rec, meta, 960, 540);
        ASSERT_EQ(rec.pngs.size(), size_t{0});
        ASSERT_EQ(rec.rgba_images.size(), size_t{0});
        ASSERT_TRUE(rec.has_text("Loading preview..."));

        // Store 640x640 HD PNG into unified cache -> next render draws centered square GPU PNG (NO 96x48 double distortion!).
        const std::vector<uint8_t> hd_png = make_solid_png(640, 640, 64, 180, 120);
        std::string cached_thumb;
        ASSERT_TRUE(validate_and_store_thumb_png(tmp.str(), remote_hash, hd_png, &cached_thumb));

        rec.clear();
        ms.render(rec, meta, 960, 540);
        ASSERT_EQ(rec.rgba_images.size(), size_t{0});
        ASSERT_EQ(rec.pngs.size(), size_t{1});
        ASSERT_EQ(rec.pngs[0].path, cached_thumb);
        ASSERT_EQ(rec.pngs[0].dw, rec.pngs[0].dh);  // Still square despite 96x48 map dims!

        // Clicking Start on remote-only map emits filename so Application can download .lvl on demand.
        const auto lay = ui_3d::MapSelect3DLayout::compute(960, 540);
        ASSERT_TRUE(ms.on_mouse_down(lay.btn_start.x + 12, lay.btn_start.y + 12, SDL_BUTTON_LEFT, 960, 540));
        const auto start_act = ms.on_mouse_up(lay.btn_start.x + 12, lay.btn_start.y + 12, SDL_BUTTON_LEFT, 960, 540);
        ASSERT_EQ(start_act.kind, ui_3d::MapSelect3DActionKind::StartMatch);
        ASSERT_EQ(start_act.text, std::string("Cloud Mesa.lvl"));

        // After on-demand .lvl download lands, mark_local_map_cached upgrades selected_map_path().
        const std::string fake_lvl = (tmp.path() / "Cloud Mesa.lvl").string();
        ms.mark_local_map_cached("Cloud Mesa.lvl", fake_lvl, remote_hash);
        ASSERT_EQ(ms.selected_map_path(), fake_lvl);

        // 3. OnlineLobbies3D resolves community map's HD PNG via thumb_resolver (replacing fallback box!).
        ui_3d::OnlineLobbies3D ol;
        ol.enter(false);
        ui_3d::LobbyDirectoryView dir{};
        ui_3d::LobbyCardView card{};
        card.kind = ui_3d::LobbyCardKind::OpenPublic;
        card.slot_number = 1u;
        card.room_code = "room-1";
        card.map_file = "Cloud Mesa.lvl";
        card.map_title = "Cloud Mesa";
        card.host_name = "Alice";
        dir.cards = {card};
        ol.set_directory(dir);

        // Without resolver -> fallback box drawn (zero PNG calls for unknown community map).
        rec.clear();
        ol.render(rec, 1280, 720, true);
        ASSERT_EQ(rec.pngs.size(), size_t{0});

        // With resolver backed by unified cache -> HD PNG drawn directly!
        ol.set_thumb_resolver([&](const std::string& map_file) -> std::string {
            if (map_file == "Cloud Mesa.lvl") return lookup_cached_thumb_path(tmp.str(), remote_hash);
            return {};
        });
        rec.clear();
        ol.render(rec, 1280, 720, true);
        ASSERT_EQ(rec.pngs.size(), size_t{1});
        ASSERT_EQ(rec.pngs[0].path, cached_thumb);
        ASSERT_EQ(rec.pngs[0].sw, 0);
        ASSERT_EQ(rec.pngs[0].sh, 0);
    } TEST_END();

    std::cout << "test_map_catalog_cache: " << g_test_count << " tests, " << g_assert_count
              << " assertions, " << g_test_failures << " failures\n";
    return g_test_failures == 0 ? 0 : 1;
}
