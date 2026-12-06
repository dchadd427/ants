#pragma once
// Getting a map file that this machine does not have:
// - Web build (__EMSCRIPTEN__): web/map_files.js fetches from the site into the virtual maps folder.
// - Native desktop (!__EMSCRIPTEN__): HttpMapFetcher downloads over HTTP/HTTPS via ants_app/http_client.hpp
//   on a background worker thread, checks FNV-1a 64 hash, and atomically writes into the writable maps cache folder.
// The game never waits inside request() or status(): it asks, polls once a frame, and goes on with the network.
#include <cstdint>
#include <memory>
#include <string>

#include "ants_app/http_client.hpp"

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

/// The browser's fetcher (map_fetch.cpp); null in native builds.
std::unique_ptr<MapFetcher> make_web_map_fetcher();

/// Native desktop HTTP/HTTPS fetcher downloading `<base_url>/maps/files/<encoded_name>` asynchronously via http_client.
/// Returns nullptr on Emscripten or when `base_url` is not a valid http(s):// URL.
std::unique_ptr<MapFetcher> make_native_map_fetcher(const std::string& base_url);

}  // namespace ants::app
