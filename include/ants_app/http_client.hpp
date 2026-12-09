#pragma once

// Reusable native HTTP/HTTPS client (GET & POST over ants_net TcpStream + TlsClient), URL helpers,
// and a lightweight strict JSON value/parser/serializer for ants_app (public, zero private-library dependency).
// On Emscripten, URL/JSON helpers remain available while http_request_once() returns a clean error stub.

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <mutex>
#include <string>
#include <string_view>
#include <vector>

namespace ants::app {

/// Overwrites `len` bytes at `ptr` with zeros using a compiler-barriered wipe (Safe for clearing secrets before free).
void secure_zero(void* ptr, size_t len) noexcept;

/// Securely zeroes and clears a std::string holding secret material (tokens, passes, request buffers).
void wipe_string(std::string& s) noexcept;

/// Securely zeroes and clears a byte vector holding secret material.
void wipe_bytes(std::vector<uint8_t>& v) noexcept;

/// RAII guard that zeroes a std::string on scope exit.
struct ScopedStringWipe {
    std::string& ref;
    ~ScopedStringWipe() noexcept { wipe_string(ref); }
};

/// RAII guard that zeroes a byte vector on scope exit.
struct ScopedBytesWipe {
    std::vector<uint8_t>& ref;
    ~ScopedBytesWipe() noexcept { wipe_bytes(ref); }
};

/// Parsed HTTP/HTTPS base URL (e.g. "https://play.playants.org" or "http://127.0.0.1:8080").
struct HttpBaseUrl {
    bool tls{false};
    std::string host;       // lowercase; IPv6 without brackets
    uint16_t port{80};
    std::string base_path;  // "" or "/prefix" (no trailing slash)
    bool operator==(const HttpBaseUrl& o) const noexcept {
        return tls == o.tls && host == o.host && port == o.port && base_path == o.base_path;
    }
    bool operator!=(const HttpBaseUrl& o) const noexcept { return !(*this == o); }
};

/// Parses an http(s)://HOST[:PORT][/BASE_PATH] URL strictly (rejecting control chars, spaces, userinfo, and unknown schemes).
bool parse_http_base_url(const std::string& text, HttpBaseUrl& out, std::string& why);

/// Formats a parsed HttpBaseUrl back to canonical "http(s)://host[:port][/base_path]" form.
std::string format_http_base_url(const HttpBaseUrl& url);

/// Derives "http(s)://host[:port]" from a "ws(s)://host[:port]/..." URL (returns empty string if not a valid ws/wss URL).
std::string derive_map_server_url(const std::string& ws_url);

/// True when `url` is allowed for authenticated/API traffic: https:// for any host, or http:// strictly for loopback (127.0.0.1, localhost, ::1).
bool is_http_origin_allowed(const HttpBaseUrl& url) noexcept;

/// True when `full_url` belongs to the exact same allowed origin (scheme, host, port, base_path) as `expected_base`, followed by '/'.
bool url_matches_origin(const std::string& full_url, const HttpBaseUrl& expected_base) noexcept;

/// Percent-encodes a single URI path segment (RFC 3986 unreserved characters pass through; spaces/brackets/etc. are %XX encoded).
std::string percent_encode_uri_segment(const std::string& segment);

enum class HttpErrKind : uint8_t {
    None = 0,
    Transient,
    Permanent,
};

struct HttpRequest {
    std::string method{"GET"};                     // "GET" or "POST"
    std::string path{"/"};                         // must begin with '/', no CR/LF or spaces
    std::string accept{"*/*"};                     // Accept header
    std::string content_type;                      // optional Content-Type (defaults to application/json when body non-empty)
    std::string bearer_token;                      // optional Authorization: Bearer <token> (secret, never logged)
    std::string body;                              // optional request body (POST)
    int timeout_ms{15000};                         // total deadline in milliseconds
    size_t max_body_bytes{4u * 1024u * 1024u};     // 4 MiB hard cap
    bool require_tls_for_remote{true};             // reject plain http:// to non-loopback hosts
    bool read_error_body{true};                    // true: read small JSON error body on 4xx/5xx; false: abort immediately on non-200
};

struct HttpResponse {
    int status_code{0};
    std::vector<uint8_t> body;
    HttpErrKind err_kind{HttpErrKind::None};
    std::string error;

    bool ok() const noexcept { return err_kind == HttpErrKind::None && status_code >= 200 && status_code < 300; }
    std::string body_text() const {
        return std::string(reinterpret_cast<const char*>(body.data()), body.size());
    }
};

/// Process-wide leaf mutex serializing ants_net TlsClient & tls_random calls across ants_app threads
/// (vendored ants_mbedtls / tf-psa-crypto is compiled without MBEDTLS_THREADING_C).
std::mutex& app_tls_mutex() noexcept;

/// Performs a single blocking-with-deadline HTTP/HTTPS request over ants_net TcpStream + TlsClient.
/// Never sends Origin, Cookie, or Sec-Fetch-Site headers; checks stop_flag frequently for clean cancellation.
HttpResponse http_request_once(const HttpBaseUrl& base,
                               const HttpRequest& req,
                               const std::atomic<bool>& stop_flag);

/// Convenience wrapper for an HTTP/HTTPS GET request.
HttpResponse http_get_once(const HttpBaseUrl& base,
                           const std::string& request_path,
                           const std::atomic<bool>& stop_flag,
                           int timeout_ms = 25000,
                           bool require_tls_for_remote = true);

// ---- lightweight strict JSON value / parser / serializer (RFC 8259) ----

class AppJson {
public:
    enum class Type : uint8_t { Null, Bool, Int, Double, String, Array, Object };

    AppJson() noexcept = default;

    static AppJson make_null() noexcept { return AppJson(); }
    static AppJson make_bool(bool v) noexcept;
    static AppJson make_int(int64_t v) noexcept;
    static AppJson make_double(double v) noexcept;
    static AppJson make_string(std::string v);
    static AppJson make_array();
    static AppJson make_object();

    Type type() const noexcept { return type_; }
    bool is_null() const noexcept { return type_ == Type::Null; }
    bool is_bool() const noexcept { return type_ == Type::Bool; }
    bool is_int() const noexcept { return type_ == Type::Int; }
    bool is_number() const noexcept { return type_ == Type::Int || type_ == Type::Double; }
    bool is_string() const noexcept { return type_ == Type::String; }
    bool is_array() const noexcept { return type_ == Type::Array; }
    bool is_object() const noexcept { return type_ == Type::Object; }

    bool as_bool_or(bool fallback) const noexcept { return type_ == Type::Bool ? bool_val_ : fallback; }
    int64_t as_int_or(int64_t fallback) const noexcept;
    double as_double_or(double fallback) const noexcept;
    std::string as_string_or(std::string_view fallback) const;
    const std::string& str() const noexcept { return string_val_; }

    size_t size() const noexcept { return values_.size(); }
    bool empty() const noexcept { return values_.empty(); }
    const AppJson& at(size_t index) const noexcept;
    const AppJson* find(std::string_view key) const noexcept;
    const AppJson& get(std::string_view key) const noexcept;
    const std::string& key_at(size_t index) const noexcept;

    bool push_back(AppJson v);
    bool set(std::string key, AppJson v);

    static const AppJson& null_value() noexcept;

private:
    Type type_{Type::Null};
    bool bool_val_{false};
    int64_t int_val_{0};
    double double_val_{0.0};
    std::string string_val_;
    std::vector<std::string> keys_;
    std::vector<AppJson> values_;
};

/// Parses a UTF-8 JSON document (bounded to 4 MiB and 64 levels of nesting).
bool parse_app_json(std::string_view text, AppJson& out, std::string* error = nullptr);

/// Serializes an AppJson value to compact UTF-8 JSON.
std::string to_app_json(const AppJson& value);

}  // namespace ants::app
