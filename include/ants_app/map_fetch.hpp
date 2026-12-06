#pragma once
// Getting a map file that this machine does not have:
// - Web build (__EMSCRIPTEN__): web/map_files.js fetches from the site into the virtual maps folder.
// - Native desktop (!__EMSCRIPTEN__): HttpMapFetcher downloads over HTTP/HTTPS via ants_net TcpStream + TlsClient
//   on a background worker thread, checks FNV-1a 64 hash, and atomically writes into the writable maps cache folder.
// The game never waits inside request() or status(): it asks, polls once a frame, and goes on with the network.
#include <cstdint>
#include <memory>
#include <string>

namespace ants::app {

class MapFetcher {
public:
    enum class State : uint8_t { Pending, Ready, Failed };
    struct Status {
        State state{State::Pending};
        std::string message;           // Failed: why, in words for the player ("The map X is not on the server ...")
    };

    virtual ~MapFetcher() = default;
    /// Asks for the file `name` to be put into `folder`. `hash` is the FNV-1a 64 that the room's Start names (the file must have it), or 0 when the room named only the map (a head start on the Start).
    /// Asking again for a map that is on its way changes nothing but the hash; asking again after a failure is a new try.
    virtual void request(const std::string& folder, const std::string& name, uint64_t hash) = 0;
    /// Where `name` is. Ready means the file is in the folder and has the hash of the last request that named one.
    virtual Status status(const std::string& name) = 0;
};

/// Parsed HTTP/HTTPS base URL for community map downloads (e.g. "https://beta.playants.org" or "http://127.0.0.1:8080").
struct HttpBaseUrl {
    bool tls{false};
    std::string host;       // lowercase; IPv6 without brackets
    uint16_t port{80};
    std::string base_path;  // "" or "/prefix" (no trailing slash)
};

/// Parses an http(s)://HOST[:PORT][/BASE_PATH] URL strictly (rejecting control chars, spaces, userinfo, and unknown schemes).
bool parse_http_base_url(const std::string& text, HttpBaseUrl& out, std::string& why);

/// Formats a parsed HttpBaseUrl back to canonical "http(s)://host[:port][/base_path]" form.
std::string format_http_base_url(const HttpBaseUrl& url);

/// Derives "http(s)://host[:port]" from a "ws(s)://host[:port]/..." URL (returns empty string if not a valid ws/wss URL).
std::string derive_map_server_url(const std::string& ws_url);

/// Percent-encodes a single URI path segment (RFC 3986 unreserved characters pass through; spaces/brackets/etc. are %XX encoded).
std::string percent_encode_uri_segment(const std::string& segment);

/// The browser's fetcher (map_fetch.cpp); null in native builds.
std::unique_ptr<MapFetcher> make_web_map_fetcher();

/// Native desktop HTTP/HTTPS fetcher downloading `<base_url>/maps/files/<encoded_name>` asynchronously via ants_net.
/// Returns nullptr on Emscripten or when `base_url` is not a valid http(s):// URL.
std::unique_ptr<MapFetcher> make_native_map_fetcher(const std::string& base_url);

}  // namespace ants::app
