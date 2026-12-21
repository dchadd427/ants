#pragma once

#include "ants_app/png_decode.hpp"

#include <ctime>
#include <filesystem>
#include <string>

struct SDL_Window;

namespace ants::app {

std::string screenshot_png(const DecodedImage& frame);

#if !defined(__EMSCRIPTEN__)
// Returns a player-facing confirmation or an error. Never overwrites an existing file.
std::string save_live_screenshot(const DecodedImage& frame, const std::tm& local,
                                 const std::filesystem::path& home, const std::filesystem::path& pref,
                                 const std::filesystem::path& custom = {});
std::string pick_screenshot_folder(SDL_Window* window);
#endif

} // namespace ants::app
