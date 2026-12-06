// MapFetcher implementations:
//   - Web build (__EMSCRIPTEN__): bridges to window.antsMapFiles (web/map_files.js).
//   - Native desktop (!__EMSCRIPTEN__): background HTTP/HTTPS client using ants_net TcpStream + TlsClient
//     with Content-Length & chunked transfer decoding, 4 MiB body cap, 25 s timeout, 1 retry,
//     strict map-name validation, FNV-1a 64 hash verification, and atomic cache writes.
#include "ants_app/map_fetch.hpp"

#include <algorithm>
#include <atomic>
#include <cctype>
#include <charconv>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <cstring>
#include <deque>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <thread>
#include <unordered_map>
#include <vector>

#include "ants_net/address.hpp"
#include "ants_net/netgame.hpp"
#include "ants_net/protocol.hpp"

#if !defined(__EMSCRIPTEN__)
#include "ants_net/tcp.hpp"
#include "ants_net/tls.hpp"
#endif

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

std::string to_lower_ascii(std::string s) {
    for (char& ch : s) {
        if (ch >= 'A' && ch <= 'Z') ch = static_cast<char>(ch - 'A' + 'a');
    }
    return s;
}

#if !defined(__EMSCRIPTEN__)
std::string trim_ascii(const std::string& s) {
    size_t a = 0u;
    while (a < s.size() && (s[a] == ' ' || s[a] == '\t' || s[a] == '\r' || s[a] == '\n')) ++a;
    size_t b = s.size();
    while (b > a && (s[b - 1u] == ' ' || s[b - 1u] == '\t' || s[b - 1u] == '\r' || s[b - 1u] == '\n')) --b;
    return s.substr(a, b - a);
}
#endif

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
constexpr size_t kMaxHeaderBytes = 16u * 1024u;              // 16 KiB header cap
constexpr int kAttemptTimeoutMs = 25000;                     // 25 s per attempt
constexpr int kMaxAttempts = 2;                              // initial attempt + 1 retry

enum class FetchErrKind : uint8_t {
    None = 0,
    Transient,
    Permanent,
};

struct HttpResponse {
    int status_code{0};
    std::vector<uint8_t> body;
    FetchErrKind err_kind{FetchErrKind::None};
    std::string error;
};

struct HeaderParseResult {
    bool ok{false};
    int status_code{0};
    bool chunked{false};
    bool has_content_length{false};
    size_t content_length{0};
    std::string error;
};

HeaderParseResult parse_http_headers(const std::string& header_block) {
    HeaderParseResult res;
    const size_t first_crlf = header_block.find("\r\n");
    const std::string status_line = (first_crlf == std::string::npos) ? header_block : header_block.substr(0u, first_crlf);
    // Expected: HTTP/1.1 200 OK
    if (status_line.size() < 12u || (status_line.compare(0u, 7u, "HTTP/1.") != 0)) {
        res.error = "Invalid HTTP response from map server.";
        return res;
    }
    const size_t sp1 = status_line.find(' ');
    if (sp1 == std::string::npos) {
        res.error = "Malformed HTTP status line from map server.";
        return res;
    }
    size_t code_start = sp1 + 1u;
    while (code_start < status_line.size() && status_line[code_start] == ' ') ++code_start;
    if (code_start + 3u > status_line.size()) {
        res.error = "Truncated HTTP status code from map server.";
        return res;
    }
    int code = 0;
    const auto parsed = std::from_chars(status_line.data() + code_start, status_line.data() + code_start + 3u, code);
    if (parsed.ec != std::errc() || parsed.ptr != status_line.data() + code_start + 3u || code < 100 || code > 599) {
        res.error = "Unrecognized HTTP status code from map server.";
        return res;
    }
    res.status_code = code;

    if (first_crlf != std::string::npos) {
        size_t pos = first_crlf + 2u;
        while (pos < header_block.size()) {
            const size_t next = header_block.find("\r\n", pos);
            const std::string line = (next == std::string::npos) ? header_block.substr(pos) : header_block.substr(pos, next - pos);
            pos = (next == std::string::npos) ? header_block.size() : next + 2u;
            if (line.empty()) continue;
            const size_t colon = line.find(':');
            if (colon == std::string::npos) continue;
            const std::string key = to_lower_ascii(trim_ascii(line.substr(0u, colon)));
            const std::string val = trim_ascii(line.substr(colon + 1u));
            if (key == "content-length") {
                unsigned long long len = 0u;
                const auto cl = std::from_chars(val.data(), val.data() + val.size(), len);
                if (cl.ec != std::errc() || cl.ptr != val.data() + val.size()) {
                    res.error = "Invalid Content-Length header from map server.";
                    return res;
                }
                if (len > kMaxMapBodyBytes) {
                    res.error = "The map file on the server exceeds the 4 MiB limit.";
                    return res;
                }
                res.has_content_length = true;
                res.content_length = static_cast<size_t>(len);
            } else if (key == "transfer-encoding") {
                const std::string low_val = to_lower_ascii(val);
                if (low_val.find("chunked") != std::string::npos) {
                    res.chunked = true;
                }
            }
        }
    }
    res.ok = true;
    return res;
}

// Incremental RFC 7230 chunked transfer decoder with strict size bounds.
class ChunkedDecoder {
public:
    enum class Result : uint8_t { NeedMore, Done, Error };

    Result feed(const uint8_t* data, size_t len, std::vector<uint8_t>& out, std::string& error) {
        buf_.insert(buf_.end(), data, data + len);
        while (true) {
            if (stage_ == Stage::SizeLine) {
                const size_t crlf = find_crlf(offset_);
                if (crlf == std::string::npos) {
                    if (buf_.size() - offset_ > 128u) {
                        error = "Malformed chunk header from map server.";
                        return Result::Error;
                    }
                    compact();
                    return Result::NeedMore;
                }
                std::string line(reinterpret_cast<const char*>(buf_.data() + offset_), crlf - offset_);
                offset_ = crlf + 2u;
                const size_t semi = line.find(';');
                if (semi != std::string::npos) line.resize(semi);
                line = trim_ascii(line);
                if (line.empty() || line.size() > 16u) {
                    error = "Invalid chunk size from map server.";
                    return Result::Error;
                }
                unsigned long long chunk_len = 0u;
                const auto parsed = std::from_chars(line.data(), line.data() + line.size(), chunk_len, 16);
                if (parsed.ec != std::errc() || parsed.ptr != line.data() + line.size()) {
                    error = "Unparseable chunk size from map server.";
                    return Result::Error;
                }
                if (chunk_len == 0u) {
                    stage_ = Stage::Trailers;
                    continue;
                }
                if (chunk_len > kMaxMapBodyBytes || out.size() + static_cast<size_t>(chunk_len) > kMaxMapBodyBytes) {
                    error = "The map file on the server exceeds the 4 MiB limit.";
                    return Result::Error;
                }
                chunk_remaining_ = static_cast<size_t>(chunk_len);
                stage_ = Stage::ChunkData;
            } else if (stage_ == Stage::ChunkData) {
                const size_t avail = buf_.size() - offset_;
                if (avail == 0u) {
                    compact();
                    return Result::NeedMore;
                }
                const size_t take = std::min(avail, chunk_remaining_);
                out.insert(out.end(), buf_.begin() + static_cast<std::ptrdiff_t>(offset_),
                           buf_.begin() + static_cast<std::ptrdiff_t>(offset_ + take));
                offset_ += take;
                chunk_remaining_ -= take;
                if (chunk_remaining_ == 0u) {
                    stage_ = Stage::ChunkCrlf;
                } else {
                    compact();
                    return Result::NeedMore;
                }
            } else if (stage_ == Stage::ChunkCrlf) {
                if (buf_.size() - offset_ < 2u) {
                    compact();
                    return Result::NeedMore;
                }
                if (buf_[offset_] != '\r' || buf_[offset_ + 1u] != '\n') {
                    error = "Corrupt chunk framing from map server.";
                    return Result::Error;
                }
                offset_ += 2u;
                stage_ = Stage::SizeLine;
            } else if (stage_ == Stage::Trailers) {
                // Consume optional trailer headers until the terminating empty CRLF line.
                while (true) {
                    const size_t crlf = find_crlf(offset_);
                    if (crlf == std::string::npos) {
                        if (buf_.size() - offset_ > 4096u) {
                            error = "Oversized chunk trailer from map server.";
                            return Result::Error;
                        }
                        compact();
                        return Result::NeedMore;
                    }
                    const bool empty_line = (crlf == offset_);
                    offset_ = crlf + 2u;
                    if (empty_line) {
                        stage_ = Stage::Finished;
                        return Result::Done;
                    }
                }
            } else {
                return Result::Done;
            }
        }
    }

    bool finished() const noexcept { return stage_ == Stage::Finished; }

private:
    enum class Stage : uint8_t { SizeLine, ChunkData, ChunkCrlf, Trailers, Finished };

    size_t find_crlf(size_t from) const noexcept {
        for (size_t i = from; i + 1u < buf_.size(); ++i) {
            if (buf_[i] == '\r' && buf_[i + 1u] == '\n') return i;
        }
        return std::string::npos;
    }

    void compact() {
        if (offset_ == 0u) return;
        if (offset_ >= buf_.size()) {
            buf_.clear();
        } else if (offset_ > 4096u) {
            buf_.erase(buf_.begin(), buf_.begin() + static_cast<std::ptrdiff_t>(offset_));
        } else {
            return;
        }
        offset_ = 0u;
    }

    Stage stage_{Stage::SizeLine};
    std::vector<uint8_t> buf_;
    size_t offset_{0u};
    size_t chunk_remaining_{0u};
};

// Unified blocking-with-deadline HTTP/HTTPS GET over ants_net TcpStream + TlsClient (executed on worker thread).
HttpResponse http_get_once(const HttpBaseUrl& base,
                           const std::string& request_path,
                           const std::atomic<bool>& stop_flag) {
    HttpResponse resp;
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(kAttemptTimeoutMs);
    auto expired = [&]() { return stop_flag.load(std::memory_order_acquire) || std::chrono::steady_clock::now() >= deadline; };

    std::string connect_addr = net::resolve_host(base.host);
    if (connect_addr.empty()) connect_addr = base.host;

    std::unique_ptr<net::TcpStream> plain;
    std::unique_ptr<net::TlsClient> tls;
    bool primed = false;

    auto open_link = [&](std::string& err_out, bool& transient_out) -> bool {
        plain.reset();
        tls.reset();
        auto stream = net::TcpStream::connect(connect_addr, base.port);
        if (!stream) {
            err_out = "Could not connect to the map server.";
            transient_out = true;
            return false;
        }
        if (base.tls) {
            std::string tls_why;
            tls = net::TlsClient::start(std::move(stream), base.host, net::TlsTrust{}, tls_why);
            if (!tls) {
                err_out = tls_why.empty() ? "Could not start TLS handshake with map server." : tls_why;
                transient_out = false;
                return false;
            }
            while (!expired()) {
                const auto st = tls->advance();
                if (st == net::TlsClient::State::Open) return true;
                if (st == net::TlsClient::State::Failed || st == net::TlsClient::State::Closed) {
                    if (!primed && tls->failure() == net::TlsFailure::Untrusted) {
                        const auto chain = tls->presented_chain();
                        primed = true;
                        if (!chain.empty() && net::prime_system_roots(chain)) {
                            net::reload_system_roots();
                            return false;  // caller retries open_link once with primed roots
                        }
                    }
                    err_out = tls->error().empty() ? "TLS connection to map server failed." : tls->error();
                    transient_out = (tls->failure() == net::TlsFailure::Unreachable || tls->failure() == net::TlsFailure::Broken);
                    return false;
                }
                std::this_thread::sleep_for(std::chrono::milliseconds(2));
            }
            err_out = "Timed out connecting to the map server.";
            transient_out = true;
            return false;
        }

        plain = std::move(stream);
        while (!expired()) {
            const auto st = plain->state();
            if (st == net::TcpStream::State::Open) return true;
            if (st == net::TcpStream::State::Failed || st == net::TcpStream::State::Closed) {
                err_out = "Could not reach the map server.";
                transient_out = true;
                return false;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
        }
        err_out = "Timed out connecting to the map server.";
        transient_out = true;
        return false;
    };

    std::string link_err;
    bool link_transient = true;
    bool connected = open_link(link_err, link_transient);
    if (!connected && primed && link_err.empty() && !expired()) {
        connected = open_link(link_err, link_transient);
    }
    if (!connected) {
        resp.err_kind = link_transient ? FetchErrKind::Transient : FetchErrKind::Permanent;
        resp.error = link_err.empty() ? "Could not reach the map server." : link_err;
        return resp;
    }

    // Compose HTTP/1.1 GET request.
    std::string host_hdr = (base.host.find(':') != std::string::npos) ? ("[" + base.host + "]") : base.host;
    const uint16_t default_port = base.tls ? uint16_t{443} : uint16_t{80};
    if (base.port != default_port) {
        host_hdr += ":" + std::to_string(base.port);
    }
    const std::string req =
        "GET " + request_path + " HTTP/1.1\r\n"
        "Host: " + host_hdr + "\r\n"
        "User-Agent: Ants3D/1.0\r\n"
        "Accept: application/octet-stream, */*\r\n"
        "Accept-Encoding: identity\r\n"
        "Connection: close\r\n"
        "\r\n";

    // Send request completely.
    size_t sent = 0u;
    while (sent < req.size()) {
        if (expired()) {
            resp.err_kind = FetchErrKind::Transient;
            resp.error = "Timed out sending map request to server.";
            return resp;
        }
        const uint8_t* ptr = reinterpret_cast<const uint8_t*>(req.data() + sent);
        const size_t rem = req.size() - sent;
        long n = 0;
        if (tls) {
            n = tls->write(ptr, rem);
            tls->flush();
        } else {
            n = plain->send(ptr, rem);
        }
        if (n < 0) {
            resp.err_kind = FetchErrKind::Transient;
            resp.error = "Connection closed while requesting map from server.";
            return resp;
        }
        if (n > 0) {
            sent += static_cast<size_t>(n);
        } else {
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
    }
    if (tls) {
        while (tls->flush() > 0u) {
            if (expired()) {
                resp.err_kind = FetchErrKind::Transient;
                resp.error = "Timed out flushing map request to server.";
                return resp;
            }
            if (tls->state() == net::TlsClient::State::Failed || tls->state() == net::TlsClient::State::Closed) {
                resp.err_kind = FetchErrKind::Transient;
                resp.error = "Connection broken while sending map request.";
                return resp;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
    }

    // Read response headers + body.
    std::string raw_header;
    bool headers_done = false;
    HeaderParseResult hdr;
    ChunkedDecoder chunked;
    uint8_t chunk_buf[16384];

    auto feed_body = [&](const uint8_t* bytes, size_t count) -> bool {
        if (count == 0u) return true;
        if (hdr.chunked) {
            std::string cerr;
            const auto r = chunked.feed(bytes, count, resp.body, cerr);
            if (r == ChunkedDecoder::Result::Error) {
                resp.err_kind = FetchErrKind::Permanent;
                resp.error = cerr;
                return false;
            }
            return true;
        }
        if (hdr.has_content_length) {
            const size_t need = (resp.body.size() < hdr.content_length) ? (hdr.content_length - resp.body.size()) : 0u;
            const size_t take = std::min(need, count);
            resp.body.insert(resp.body.end(), bytes, bytes + take);
            return true;
        }
        if (resp.body.size() + count > kMaxMapBodyBytes) {
            resp.err_kind = FetchErrKind::Permanent;
            resp.error = "The map file on the server exceeds the 4 MiB limit.";
            return false;
        }
        resp.body.insert(resp.body.end(), bytes, bytes + count);
        return true;
    };

    auto body_complete = [&]() -> bool {
        if (!headers_done) return false;
        if (hdr.chunked) return chunked.finished();
        if (hdr.has_content_length) return resp.body.size() >= hdr.content_length;
        return false;
    };

    while (!expired()) {
        long n = tls ? tls->read(chunk_buf, sizeof(chunk_buf)) : plain->recv(chunk_buf, sizeof(chunk_buf));
        if (n > 0) {
            const size_t got = static_cast<size_t>(n);
            if (!headers_done) {
                raw_header.append(reinterpret_cast<const char*>(chunk_buf), got);
                const size_t end_hdr = raw_header.find("\r\n\r\n");
                if (end_hdr == std::string::npos) {
                    if (raw_header.size() > kMaxHeaderBytes) {
                        resp.err_kind = FetchErrKind::Permanent;
                        resp.error = "Oversized HTTP headers from map server.";
                        return resp;
                    }
                    continue;
                }
                hdr = parse_http_headers(raw_header.substr(0u, end_hdr));
                if (!hdr.ok) {
                    resp.err_kind = FetchErrKind::Permanent;
                    resp.error = hdr.error;
                    return resp;
                }
                resp.status_code = hdr.status_code;
                headers_done = true;
                if (resp.status_code != 200) {
                    // Non-200 status: stop reading body immediately.
                    if (resp.status_code == 404 || resp.status_code == 410) {
                        resp.err_kind = FetchErrKind::Permanent;
                        resp.error = "The map is not on the server.";
                    } else if (resp.status_code >= 500 || resp.status_code == 429) {
                        resp.err_kind = FetchErrKind::Transient;
                        resp.error = "The map server returned HTTP " + std::to_string(resp.status_code) + ".";
                    } else {
                        resp.err_kind = FetchErrKind::Permanent;
                        resp.error = "The map server returned HTTP " + std::to_string(resp.status_code) + ".";
                    }
                    return resp;
                }
                if (hdr.has_content_length) {
                    resp.body.reserve(hdr.content_length);
                }
                const size_t body_start = end_hdr + 4u;
                if (body_start < raw_header.size()) {
                    const uint8_t* tail = reinterpret_cast<const uint8_t*>(raw_header.data() + body_start);
                    if (!feed_body(tail, raw_header.size() - body_start)) return resp;
                }
                raw_header.clear();
                if (body_complete()) return resp;
            } else {
                if (!feed_body(chunk_buf, got)) return resp;
                if (body_complete()) return resp;
            }
        } else if (n < 0) {
            // EOF or error.
            const bool clean_close = tls
                ? (tls->state() == net::TlsClient::State::Closed)
                : (plain->state() == net::TcpStream::State::Closed);
            if (!headers_done) {
                resp.err_kind = FetchErrKind::Transient;
                resp.error = "Map server closed the connection before sending a response.";
                return resp;
            }
            if (hdr.chunked && !chunked.finished()) {
                resp.err_kind = FetchErrKind::Transient;
                resp.error = "Map download ended early (incomplete chunked stream).";
                return resp;
            }
            if (hdr.has_content_length && resp.body.size() < hdr.content_length) {
                resp.err_kind = FetchErrKind::Transient;
                resp.error = "Map download ended early before all bytes arrived.";
                return resp;
            }
            if (!hdr.chunked && !hdr.has_content_length && !clean_close) {
                resp.err_kind = FetchErrKind::Transient;
                resp.error = "Connection reset while downloading map.";
                return resp;
            }
            return resp;
        } else {
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
    }

    resp.err_kind = FetchErrKind::Transient;
    resp.error = "Timed out downloading map from server.";
    return resp;
}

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
        const std::string path = base_.base_path + "/maps/files/" + encoded;

        HttpResponse resp;
        for (int attempt = 0; attempt < kMaxAttempts && !stop_.load(std::memory_order_acquire); ++attempt) {
            resp = http_get_once(base_, path, stop_);
            if (resp.err_kind == FetchErrKind::None) break;
            if (resp.err_kind == FetchErrKind::Permanent) break;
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

        if (resp.err_kind != FetchErrKind::None) {
            finish_fail(resp.error.empty() ? ("Could not download map \"" + job.name + "\" from server.") : resp.error);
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

bool parse_http_base_url(const std::string& text, HttpBaseUrl& out, std::string& why) {
    out = HttpBaseUrl{};
    why.clear();
    if (text.empty() || text.size() > 512u) {
        why = "must be an http:// or https:// URL (at most 512 characters)";
        return false;
    }
    for (const char raw_ch : text) {
        const unsigned char ch = static_cast<unsigned char>(raw_ch);
        if (ch <= 0x20u || ch >= 0x7Fu || ch == '#' || ch == '?') {
            why = "must not contain spaces, control characters, queries or fragments";
            return false;
        }
    }

    const size_t sep = text.find("://");
    if (sep == std::string::npos) {
        why = "must start with http:// or https://";
        return false;
    }
    const std::string scheme = to_lower_ascii(text.substr(0u, sep));
    if (scheme == "https") {
        out.tls = true;
        out.port = 443u;
    } else if (scheme == "http") {
        out.tls = false;
        out.port = 80u;
    } else {
        why = "scheme must be http:// or https://";
        return false;
    }

    const size_t auth_start = sep + 3u;
    const size_t slash = text.find('/', auth_start);
    const std::string authority = (slash == std::string::npos) ? text.substr(auth_start) : text.substr(auth_start, slash - auth_start);
    if (authority.empty() || authority.find('@') != std::string::npos) {
        why = "must contain a valid host without user credentials";
        return false;
    }

    std::string host;
    std::string port_str;
    if (authority.front() == '[') {
        const size_t close = authority.find(']');
        if (close == std::string::npos || close <= 1u) {
            why = "unterminated IPv6 address";
            return false;
        }
        host = authority.substr(1u, close - 1u);
        if (close + 1u < authority.size()) {
            if (authority[close + 1u] != ':') {
                why = "unexpected characters after IPv6 address";
                return false;
            }
            port_str = authority.substr(close + 2u);
        }
    } else {
        const size_t colon = authority.rfind(':');
        if (colon != std::string::npos) {
            if (authority.find(':') != colon) {
                why = "IPv6 addresses must be enclosed in brackets";
                return false;
            }
            host = authority.substr(0u, colon);
            port_str = authority.substr(colon + 1u);
        } else {
            host = authority;
        }
    }

    host = to_lower_ascii(host);
    if (host.empty() || host.size() > 253u) {
        why = "host name is empty or too long";
        return false;
    }
    for (const char ch : host) {
        const bool ok = (ch >= 'a' && ch <= 'z') || (ch >= '0' && ch <= '9') || ch == '.' || ch == '-' || ch == ':';
        if (!ok) {
            why = "host contains an invalid character";
            return false;
        }
    }
    out.host = host;

    if (!port_str.empty()) {
        unsigned long long p = 0u;
        const auto parsed = std::from_chars(port_str.data(), port_str.data() + port_str.size(), p);
        if (parsed.ec != std::errc() || parsed.ptr != port_str.data() + port_str.size() || p < 1u || p > 65535u) {
            why = "port must be between 1 and 65535";
            return false;
        }
        out.port = static_cast<uint16_t>(p);
    }

    if (slash != std::string::npos) {
        std::string bp = text.substr(slash);
        while (!bp.empty() && bp.back() == '/') bp.pop_back();
        out.base_path = std::move(bp);
    }
    return true;
}

std::string format_http_base_url(const HttpBaseUrl& url) {
    if (url.host.empty()) return {};
    std::string out = url.tls ? "https://" : "http://";
    if (url.host.find(':') != std::string::npos) {
        out += "[" + url.host + "]";
    } else {
        out += url.host;
    }
    const uint16_t def_port = url.tls ? uint16_t{443} : uint16_t{80};
    if (url.port != def_port) {
        out += ":" + std::to_string(url.port);
    }
    out += url.base_path;
    return out;
}

std::string derive_map_server_url(const std::string& ws_url) {
    if (ws_url.empty()) return {};
    net::WssUrl parsed;
    std::string why;
    if (!net::parse_wss_url(ws_url, parsed, why)) return {};
    std::string out = parsed.tls ? "https://" : "http://";
    if (parsed.host.find(':') != std::string::npos) {
        out += "[" + parsed.host + "]";
    } else {
        out += parsed.host;
    }
    const uint16_t def_port = parsed.tls ? uint16_t{443} : uint16_t{80};
    if (parsed.port != def_port) {
        out += ":" + std::to_string(parsed.port);
    }
    return out;
}

std::string percent_encode_uri_segment(const std::string& segment) {
    static constexpr char kHex[] = "0123456789ABCDEF";
    std::string out;
    out.reserve(segment.size() + 16u);
    for (const char raw_ch : segment) {
        const unsigned char ch = static_cast<unsigned char>(raw_ch);
        const bool unreserved =
            (ch >= 'A' && ch <= 'Z') ||
            (ch >= 'a' && ch <= 'z') ||
            (ch >= '0' && ch <= '9') ||
            ch == '-' || ch == '_' || ch == '.' || ch == '~';
        if (unreserved) {
            out.push_back(static_cast<char>(ch));
        } else {
            out.push_back('%');
            out.push_back(kHex[(ch >> 4u) & 0x0Fu]);
            out.push_back(kHex[ch & 0x0Fu]);
        }
    }
    return out;
}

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
    if (!parse_http_base_url(base_url, parsed, why)) return nullptr;
    return std::make_unique<HttpMapFetcher>(std::move(parsed));
#endif
}

}  // namespace ants::app
