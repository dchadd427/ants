#include "ants_app/data_root.hpp"

#include <algorithm>
#include <filesystem>
#include <system_error>

#if !defined(__EMSCRIPTEN__)
  #include <SDL3/SDL.h>
#endif

namespace ants::app {

namespace fs = std::filesystem;

std::string program_folder() {
#if defined(__EMSCRIPTEN__)
    return {};
#else
    const char* base = SDL_GetBasePath();                 // (SDL3 owns and caches it: not freed)
    if (base == nullptr) return {};
    return std::string(base);
#endif
}

std::string find_data_root(const std::string& working_folder, const std::string& program_dir, std::string* unusable) {
    if (unusable != nullptr) unusable->clear();
    std::error_code ec;
    const fs::path marker = fs::path(kDataMarker);
    auto has_data = [&](const fs::path& dir) -> bool {
        return fs::exists(dir / marker, ec);
    };
    if (has_data(working_folder.empty() ? fs::path(".") : fs::u8path(working_folder))) return {};
    if (program_dir.empty()) return {};
    fs::path here = fs::u8path(program_dir);                      // (SDL's base path is UTF-8: MSVC reads a narrow string as the system's code page, so fs::path(program_dir) would name another folder)
    if (!here.has_filename()) here = here.parent_path();          // ("/x/bin/" names the folder bin: its parent_path is "/x/bin")
    if (here.empty()) return {};
    for (const fs::path& candidate : {here, here.parent_path()}) {
        if (candidate.empty()) continue;
        if (!has_data(candidate)) continue;
        std::string root = (candidate / "").u8string();
#if defined(_WIN32)
        // The limit: the game opens its files by narrow names (std::ifstream, fopen: the system's code page on Windows; SDL and SDL_ttf: UTF-8), and the two read a letter outside ASCII differently. So
        // the folder is found, and a path with such a letter is not used (nothing is half used): the caller tells the player where the game looked.
        if (std::any_of(root.begin(), root.end(), [](char c) { return static_cast<unsigned char>(c) >= 0x80; })) {
            if (unusable != nullptr) *unusable = root;
            return {};
        }
#endif
        return root;
    }
    return {};
}

}  // namespace ants::app
