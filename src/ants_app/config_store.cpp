#include "ants_app/config_store.hpp"

#include <chrono>
#include <cstdio>
#include <exception>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <random>
#include <system_error>
#include <thread>

#include "ants_app/game_menu.hpp"

#if defined(__EMSCRIPTEN__)
  #include <emscripten.h>
#else
  #if defined(__has_include)
    #if __has_include(<SDL.h>)
      #include <SDL.h>
    #elif __has_include(<SDL2/SDL.h>)
      #include <SDL2/SDL.h>
    #endif
  #else
    #include <SDL2/SDL.h>
  #endif
#endif

namespace ants::app {

namespace {

#if defined(__EMSCRIPTEN__)
const char* const kWebStorageKey = "ants.settings";

// The text goes into a JavaScript string literal: the settings hold printable ASCII and line ends only
std::string js_literal(const std::string& text) {
    std::string out;
    for (char c : text) {
        switch (c) {
            case '\\': out += "\\\\"; break;
            case '\'': out += "\\'"; break;
            case '\n': out += "\\n"; break;
            case '\r': break;
            default: out.push_back(c); break;
        }
    }
    return out;
}
#endif

bool printable(char c) { return c >= 0x20 && c <= 0x7e; }

// Native screenshot paths may contain UTF-8. Keep the other settings ASCII-only.
bool setting_byte(const std::string& key, char c) {
    return printable(c) || (key == "screenshot_dir" && static_cast<unsigned char>(c) >= 0x80);
}

std::map<std::string, std::string> parse_ini_map(const std::string& text) {
    std::map<std::string, std::string> out;
    size_t pos = 0;
    while (pos <= text.size()) {
        size_t end = text.find('\n', pos);
        if (end == std::string::npos) end = text.size();
        std::string line = text.substr(pos, end - pos);
        pos = end + 1;
        if (!line.empty() && line.back() == '\r') line.pop_back();
        const size_t eq = line.find('=');
        if (eq == std::string::npos || eq == 0) continue;
        out[line.substr(0, eq)] = line.substr(eq + 1);
    }
    return out;
}

#if !defined(__EMSCRIPTEN__)
// Reads an existing desktop INI file with brief retries for transient Windows sharing locks.
// Sets `existed` to false and returns true when the file does not exist yet.
// Returns false if the path is a directory or exists but cannot be read after retries.
bool read_desktop_ini(const std::string& location, std::string& out_text, bool& existed) {
    out_text.clear();
    existed = false;
    const std::filesystem::path loc_path(location);
    std::error_code ec;
    if (std::filesystem::is_directory(loc_path, ec)) {
        existed = true;
        return false;
    }
    if (!std::filesystem::exists(loc_path, ec)) {
        if (!ec) return true;
    }
    existed = true;
    constexpr int kAttempts = 5;
    for (int attempt = 0; attempt < kAttempts; ++attempt) {
        try {
            std::ifstream in(loc_path, std::ios::binary);
            if (in) {
                std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
                if (!in.bad()) {
                    out_text = std::move(text);
                    return true;
                }
            }
        } catch (const std::exception&) {
            // Fall through to retry/failure check below.
        }
        std::error_code check_ec;
        if (!std::filesystem::exists(loc_path, check_ec) && !check_ec) {
            existed = false;
            return true;
        }
        if (attempt + 1 < kAttempts) {
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }
    }
    return false;
}
#endif

}  // anonymous namespace

std::string ConfigStore::default_folder() {
#if defined(__EMSCRIPTEN__)
    return {};
#else
    char* pref = SDL_GetPrefPath("Ants", "Ants");
    if (pref == nullptr) return {};
    std::string folder = pref;
    SDL_free(pref);
    return folder;
#endif
}

std::string ConfigStore::default_location() {
#if defined(__EMSCRIPTEN__)
    return kWebStorageKey;
#else
    const std::string folder = default_folder();
    return folder.empty() ? std::string() : folder + "settings.ini";
#endif
}

void ConfigStore::parse(const std::string& text) {
    values_ = parse_ini_map(text);
    graphics_quality_explicit_ = values_.find("graphics_quality") != values_.end();
    loaded_from_disk_ = false;
    web_resolution_dirty_ = false;
    aspect_dirty_ = false;
    dirty_keys_.clear();
    erased_keys_.clear();
}

std::string ConfigStore::serialise() const {
    std::string out;
    for (const auto& kv : values_) out += kv.first + "=" + kv.second + "\n";
    return out;
}

std::string ConfigStore::serialise_preserving_web_keys(const std::string& live_storage_text) const {
    if ((web_resolution_dirty_ && aspect_dirty_) || live_storage_text.empty()) {
        return serialise();
    }
    std::string live_web_res;
    std::string live_aspect;
    size_t pos = 0;
    while (pos <= live_storage_text.size()) {
        size_t end = live_storage_text.find('\n', pos);
        if (end == std::string::npos) end = live_storage_text.size();
        std::string line = live_storage_text.substr(pos, end - pos);
        pos = end + 1;
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (!web_resolution_dirty_ && line.rfind("web_resolution=", 0) == 0) {
            live_web_res = line.substr(15);
        } else if (!aspect_dirty_ && line.rfind("aspect=", 0) == 0) {
            live_aspect = line.substr(7);
        }
    }
    const auto clean_val = [](const std::string& raw, size_t max_len) {
        std::string out;
        for (char c : raw) {
            if (printable(c) && out.size() < max_len) out.push_back(c);
        }
        return out;
    };
    const std::string clean_res = clean_val(live_web_res, 24u);
    const std::string clean_aspect = clean_val(live_aspect, 16u);
    if (clean_res.empty() && clean_aspect.empty()) {
        return serialise();
    }
    std::map<std::string, std::string> merged = values_;
    if (!clean_res.empty()) merged["web_resolution"] = clean_res;
    if (!clean_aspect.empty()) merged["aspect"] = clean_aspect;
    std::string payload;
    for (const auto& kv : merged) payload += kv.first + "=" + kv.second + "\n";
    return payload;
}

bool ConfigStore::load() {
    values_.clear();
    graphics_quality_explicit_ = false;
    loaded_from_disk_ = false;
    web_resolution_dirty_ = false;
    aspect_dirty_ = false;
    dirty_keys_.clear();
    erased_keys_.clear();
    if (location_.empty()) return true;
#if defined(__EMSCRIPTEN__)
    const std::string script = "(function(){try{return window.localStorage.getItem('" + js_literal(location_) + "')||'';}catch(e){return '';}})()";
    const char* stored = emscripten_run_script_string(script.c_str());
    parse(stored != nullptr ? stored : "");
    loaded_from_disk_ = true;
    return true;
#else
    std::string text;
    bool existed = false;
    if (!read_desktop_ini(location_, text, existed)) {
        values_.clear();
        return false;
    }
    if (existed) {
        parse(text);
    }
    loaded_from_disk_ = true;
    return true;
#endif
}

bool ConfigStore::save() const {
    if (location_.empty()) return true;
#if defined(__EMSCRIPTEN__)
    std::string live_text;
    if (!web_resolution_dirty_ || !aspect_dirty_) {
        // Preserve any live page-owned `web_resolution=` or `aspect=` written by JS in localStorage.
        const std::string read_script = "(function(){try{return window.localStorage.getItem('" + js_literal(location_) + "')||'';}catch(e){return '';}})()";
        const char* existing = emscripten_run_script_string(read_script.c_str());
        if (existing != nullptr && existing[0] != '\0') {
            live_text = existing;
        }
    }
    const std::string payload = serialise_preserving_web_keys(live_text);
    const std::string script = "try{window.localStorage.setItem('" + js_literal(location_) + "','" + js_literal(payload) + "');}catch(e){}";
    emscripten_run_script(script.c_str());
    web_resolution_dirty_ = false;
    aspect_dirty_ = false;
    dirty_keys_.clear();
    erased_keys_.clear();
    return true;
#else
    // Merge with live on-disk settings.ini so concurrent writes from Electron or another ants.exe
    // window (e.g. fps_limit, graphics_quality, zoom) are never clobbered by a stale snapshot.
    std::string live_text;
    bool existed = false;
    if (!read_desktop_ini(location_, live_text, existed)) {
        return false;
    }
    std::map<std::string, std::string> merged = existed ? parse_ini_map(live_text) : std::map<std::string, std::string>{};
    if (!loaded_from_disk_ || !existed) {
        for (const auto& kv : values_) {
            merged[kv.first] = kv.second;
        }
    } else {
        for (const std::string& key : dirty_keys_) {
            const auto it = values_.find(key);
            if (it != values_.end()) {
                merged[key] = it->second;
            }
        }
    }
    for (const std::string& key : erased_keys_) {
        merged.erase(key);
    }
    std::string payload;
    for (const auto& kv : merged) payload += kv.first + "=" + kv.second + "\n";

    // All at once: the whole file is written next to the final one and then given its name (a replace), so that a program that dies in the middle of a write, or a second window of
    // the same player that reads at that moment, never sees half a file. The name of the temporary file is random: windows that save together do not share it.
    char hex[16];
    std::snprintf(hex, sizeof(hex), "%08x", static_cast<unsigned>(std::random_device()()));
    const std::string tmp = location_ + "." + hex + ".tmp";
    {
        std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
        if (!out) return false;
        out << payload;
        out.close();
        if (!out) {
            std::error_code ignored;
            std::filesystem::remove(tmp, ignored);
            return false;
        }
    }
    std::error_code ec;
    constexpr int kRenameAttempts = 5;
    for (int attempt = 0; attempt < kRenameAttempts; ++attempt) {
        ec.clear();
        std::filesystem::rename(tmp, location_, ec);
        if (!ec) break;
        if (attempt + 1 < kRenameAttempts) {
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }
    }
    if (ec) {
        std::error_code ignored;
        std::filesystem::remove(tmp, ignored);
        return false;
    }
    web_resolution_dirty_ = false;
    aspect_dirty_ = false;
    dirty_keys_.clear();
    erased_keys_.clear();
    return true;
#endif
}

int32_t ConfigStore::get_int(const std::string& key, int32_t def, uint32_t min, uint32_t max) const {
    const auto it = values_.find(key);
    if (it == values_.end()) return def;
    const std::string& s = it->second;
    if (s.empty() || s.size() > 10) return def;
    uint64_t v = 0;
    for (char c : s) {
        if (c < '0' || c > '9') return def;                 // a DWORD has no sign and no text
        v = v * 10 + static_cast<uint64_t>(c - '0');
    }
    if (v > 0xFFFFFFFFull) return def;
    if (v < min || v >= max) return def;                    // FUN_0102950f: min <= value < max (unsigned)
    return static_cast<int32_t>(v);
}

void ConfigStore::set_int(const std::string& key, int32_t value) {
    values_[key] = std::to_string(value);
    dirty_keys_.insert(key);
    erased_keys_.erase(key);
    save();
}

std::string ConfigStore::get_string(const std::string& key, const std::string& def, size_t max_chars) const {
    const auto it = values_.find(key);
    if (it == values_.end()) return def;
    std::string out;
    for (char c : it->second) {
        if (!setting_byte(key, c)) continue;
        if (out.size() >= max_chars) break;
        out.push_back(c);
    }
    return out;
}

void ConfigStore::set_string(const std::string& key, const std::string& value, bool save_now) {
    std::string clean;
    for (char c : value) if (setting_byte(key, c)) clean.push_back(c);
    values_[key] = clean;
    dirty_keys_.insert(key);
    erased_keys_.erase(key);
    if (key == "graphics_quality") graphics_quality_explicit_ = true;
    if (key == "web_resolution") web_resolution_dirty_ = true;
    if (key == "aspect") aspect_dirty_ = true;
    if (save_now) save();
}

bool ConfigStore::erase(const std::string& key, bool save_now) {
    const bool removed = values_.erase(key) > 0u;
    dirty_keys_.erase(key);
    erased_keys_.insert(key);
    if (key == "graphics_quality") graphics_quality_explicit_ = false;
    if (key == "web_resolution") web_resolution_dirty_ = true;
    if (key == "aspect") aspect_dirty_ = true;
    if (removed && save_now) save();
    return removed;
}

std::string ConfigStore::web_resolution() const {
    const std::string raw = get_string("web_resolution", game_menu::kDefaultWebResolution, 24);
    return game_menu::normalize_web_resolution(raw);
}

void ConfigStore::set_web_resolution(const std::string& value, bool save_now) {
    set_string("web_resolution", game_menu::normalize_web_resolution(value), save_now);
}

}  // namespace ants::app
