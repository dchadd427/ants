// MapFetcher implementations:
//   - Web build (__EMSCRIPTEN__): bridges to window.antsMapFiles (web/map_files.js).
//   - Native desktop (!__EMSCRIPTEN__): background worker using shared ants_app/http_client.hpp
//     with 4 MiB body cap, 25 s timeout, 1 retry, strict map-name validation, FNV-1a 64 hash
//     verification, and atomic cache writes.
#include "ants_app/map_fetch.hpp"

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <deque>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <thread>
#include <unordered_map>
#include <utility>
#include <vector>

#include "ants_app/start_menu.hpp"
#include "ants_net/netgame.hpp"
#include "ants_net/protocol.hpp"

#if defined(__EMSCRIPTEN__)
#include <emscripten.h>

extern "C" {
EM_JS(void, ants_map_request, (const char* folder, const char* name, unsigned hash_high, unsigned hash_low), {
    try {
        var h = (hash_high >>> 0).toString(16).padStart(8, "0") + (hash_low >>> 0).toString(16).padStart(8, "0");
        window.antsMapFiles.request(UTF8ToString(folder), UTF8ToString(name), (hash_high | hash_low) ? h : "");
    } catch (e) { console.error("map request", e); }
});
EM_JS(int, ants_map_status, (const char* name, char* text, int capacity), {
    try {
        var n = UTF8ToString(name), s = window.antsMapFiles.status(n);
        if (s === 2) stringToUTF8(window.antsMapFiles.message(n), text, capacity);
        return s;
    } catch (e) { stringToUTF8("The page cannot fetch maps.", text, capacity); return 2; }
});
}
EM_JS_DEPS(map_fetch, "$UTF8ToString,$stringToUTF8");      // (the runtime functions that the two calls above use: without the line the linker may leave them out)
#endif

namespace ants::app {

namespace {

#if defined(__EMSCRIPTEN__)
class WebMapFetcher final : public MapFetcher {
public:
    void request(const std::string& folder, const std::string& name, uint64_t hash) override {
        ants_map_request(folder.c_str(), name.c_str(), static_cast<unsigned>(hash >> 32), static_cast<unsigned>(hash & 0xFFFFFFFFu));
    }
    Status status(const std::string& name) override {
        char text[512] = {0};
        const int s = ants_map_status(name.c_str(), text, static_cast<int>(sizeof(text)));
        Status out;
        out.state = s == 1 ? State::Ready : s == 2 ? State::Failed : State::Pending;
        if (out.state == State::Failed) out.message = text;
        return out;
    }
};
#else

namespace fs = std::filesystem;

constexpr size_t kMaxMapBodyBytes = 4u * 1024u * 1024u;     // 4 MiB hard cap
constexpr int kAttemptTimeoutMs = 25000;                     // 25 s per attempt
constexpr int kMaxAttempts = 2;                              // initial attempt + 1 retry

bool atomic_write_file(const fs::path& dest, const std::vector<uint8_t>& bytes, uint64_t nonce, std::string& error) {
    std::error_code ec;
    const fs::path dir = dest.parent_path();
    if (!dir.empty()) {
        fs::create_directories(dir, ec);
        if (ec) {
            error = "Could not create map cache folder.";
            return false;
        }
    }
    const fs::path tmp = dir / (".tmp." + dest.filename().string() + "." + std::to_string(nonce));
    {
        std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
        if (!out) {
            error = "Could not open temporary file in map cache folder.";
            return false;
        }
        if (!bytes.empty()) {
            out.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
        }
        out.flush();
        if (!out) {
            out.close();
            fs::remove(tmp, ec);
            error = "Could not write downloaded map to disk.";
            return false;
        }
    }
    fs::rename(tmp, dest, ec);
    if (ec) {
        std::error_code rm_ec;
        fs::remove(dest, rm_ec);
        ec.clear();
        fs::rename(tmp, dest, ec);
        if (ec) {
            fs::remove(tmp, rm_ec);
            error = "Could not move downloaded map into cache folder.";
            return false;
        }
    }
    return true;
}

class HttpMapFetcher final : public MapFetcher {
public:
    explicit HttpMapFetcher(HttpBaseUrl base)
        : base_(std::move(base)),
          worker_([this]() { worker_loop(); }) {}

    ~HttpMapFetcher() override {
        stop_.store(true, std::memory_order_release);
        cv_.notify_all();
        if (worker_.joinable()) worker_.join();
    }

    void request(const std::string& folder, const std::string& name, uint64_t hash) override {
        if (!net::valid_map_name(name)) {
            std::lock_guard<std::mutex> lk(mu_);
            Entry& e = entries_[name];
            e.status.state = State::Failed;
            e.status.message = "Invalid map name \"" + name + "\".";
            e.in_flight = false;
            return;
        }

        // Fast path: check whether a valid matching copy is already present in `folder`.
        const fs::path dest = fs::path(folder) / name;
        std::error_code ec;
        if (fs::is_regular_file(dest, ec) && !ec) {
            const uintmax_t sz = fs::file_size(dest, ec);
            if (!ec && sz > 0u && sz <= kMaxMapBodyBytes) {
                uint64_t existing_hash = 0u;
                if (hash == 0u || (net::hash_file(dest.string(), existing_hash) && existing_hash == hash)) {
                    std::lock_guard<std::mutex> lk(mu_);
                    Entry& e = entries_[name];
                    e.folder = folder;
                    e.expected_hash = hash;
                    e.status.state = State::Ready;
                    e.status.message.clear();
                    e.in_flight = false;
                    return;
                }
            }
        }

        std::lock_guard<std::mutex> lk(mu_);
        Entry& e = entries_[name];
        if (e.in_flight && e.folder == folder) {
            if (hash != 0u) e.expected_hash = hash;
            return;
        }
        e.folder = folder;
        e.expected_hash = hash;
        e.status.state = State::Pending;
        e.status.message.clear();
        e.in_flight = true;
        ++e.generation;
        queue_.push_back(Job{name, folder, e.generation});
        cv_.notify_one();
    }

    Status status(const std::string& name) override {
        std::lock_guard<std::mutex> lk(mu_);
        const auto it = entries_.find(name);
        if (it == entries_.end()) {
            Status s;
            s.state = State::Pending;
            return s;
        }
        return it->second.status;
    }

private:
    struct Entry {
        std::string folder;
        uint64_t expected_hash{0u};
        uint64_t generation{0u};
        bool in_flight{false};
        Status status{};
    };

    struct Job {
        std::string name;
        std::string folder;
        uint64_t generation{0u};
    };

    void worker_loop() {
        while (true) {
            Job job;
            {
                std::unique_lock<std::mutex> lk(mu_);
                cv_.wait(lk, [this]() { return stop_.load(std::memory_order_acquire) || !queue_.empty(); });
                if (stop_.load(std::memory_order_acquire)) return;
                job = std::move(queue_.front());
                queue_.pop_front();
            }
            run_job(job);
        }
    }

    void run_job(const Job& job) {
        const std::string encoded = percent_encode_uri_segment(job.name);
        HttpRequest req;
        req.method = "GET";
        req.path = base_.base_path + "/maps/files/" + encoded;
        req.accept = "application/octet-stream, */*";
        req.timeout_ms = kAttemptTimeoutMs;
        req.max_body_bytes = kMaxMapBodyBytes;
        req.require_tls_for_remote = true;
        req.read_error_body = false;

        HttpResponse resp;
        for (int attempt = 0; attempt < kMaxAttempts && !stop_.load(std::memory_order_acquire); ++attempt) {
            resp = http_request_once(base_, req, stop_);
            if (resp.err_kind == HttpErrKind::None) break;
            if (resp.err_kind == HttpErrKind::Permanent) break;
            if (attempt + 1 < kMaxAttempts) {
                for (int w = 0; w < 20 && !stop_.load(std::memory_order_acquire); ++w) {
                    std::this_thread::sleep_for(std::chrono::milliseconds(15));
                }
            }
        }
        if (stop_.load(std::memory_order_acquire)) return;

        auto finish_fail = [&](const std::string& msg) {
            std::lock_guard<std::mutex> lk(mu_);
            auto it = entries_.find(job.name);
            if (it == entries_.end() || it->second.generation != job.generation) return;
            it->second.in_flight = false;
            it->second.status.state = State::Failed;
            it->second.status.message = msg;
        };

        if (resp.err_kind != HttpErrKind::None || resp.status_code != 200) {
            std::string msg = resp.error;
            if (resp.status_code == 404 || resp.status_code == 410) {
                msg = "The map is not on the server.";
            }
            finish_fail(msg.empty() ? ("Could not download map \"" + job.name + "\" from server.") : msg);
            return;
        }
        if (resp.body.empty()) {
            finish_fail("The map \"" + job.name + "\" on the server is empty.");
            return;
        }

        uint64_t expected_hash = 0u;
        {
            std::lock_guard<std::mutex> lk(mu_);
            auto it = entries_.find(job.name);
            if (it == entries_.end() || it->second.generation != job.generation) return;
            expected_hash = it->second.expected_hash;
        }

        const uint64_t actual_hash = net::hash_bytes(resp.body.data(), resp.body.size());
        if (expected_hash != 0u && actual_hash != expected_hash) {
            finish_fail("The map \"" + job.name + "\" on the server does not match the room's version.");
            return;
        }

        const uint64_t nonce = write_nonce_.fetch_add(1u, std::memory_order_relaxed) + 1u;
        const fs::path dest = fs::path(job.folder) / job.name;
        std::string write_err;
        if (!atomic_write_file(dest, resp.body, nonce, write_err)) {
            finish_fail(write_err);
            return;
        }

        // Re-check latest expected_hash in case request() upgraded hash from 0 -> non-zero while writing.
        std::lock_guard<std::mutex> lk(mu_);
        auto it = entries_.find(job.name);
        if (it == entries_.end() || it->second.generation != job.generation) return;
        it->second.in_flight = false;
        if (it->second.expected_hash != 0u && actual_hash != it->second.expected_hash) {
            std::error_code rm_ec;
            fs::remove(dest, rm_ec);
            it->second.status.state = State::Failed;
            it->second.status.message = "The map \"" + job.name + "\" on the server does not match the room's version.";
            return;
        }
        it->second.status.state = State::Ready;
        it->second.status.message.clear();
    }

    HttpBaseUrl base_;
    std::atomic<bool> stop_{false};
    std::atomic<uint64_t> write_nonce_{0u};
    std::mutex mu_;
    std::condition_variable cv_;
    std::unordered_map<std::string, Entry> entries_;
    std::deque<Job> queue_;
    std::thread worker_;
};

#endif

}  // namespace

std::unique_ptr<MapFetcher> make_web_map_fetcher() {
#if defined(__EMSCRIPTEN__)
    return std::make_unique<WebMapFetcher>();
#else
    return nullptr;
#endif
}

std::unique_ptr<MapFetcher> make_native_map_fetcher(const std::string& base_url) {
#if defined(__EMSCRIPTEN__)
    (void)base_url;
    return nullptr;
#else
    HttpBaseUrl parsed;
    std::string why;
    if (!parse_http_base_url(base_url, parsed, why) || !is_http_origin_allowed(parsed) || !is_url_allowed_in_build(format_http_base_url(parsed))) return nullptr;
    return std::make_unique<HttpMapFetcher>(std::move(parsed));
#endif
}

}  // namespace ants::app
