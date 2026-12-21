#include "ants_app/screenshot.hpp"
#include "ants_app/png_encode.hpp"

#include <cerrno>
#include <cstdio>

namespace ants::app {

std::string screenshot_png(const DecodedImage& frame) {
    if (frame.width <= 0 || frame.height <= 0) return {};
    const size_t pixels = static_cast<size_t>(frame.width) * static_cast<size_t>(frame.height);
    if (frame.rgba.size() != pixels * 4u) return {};
    std::vector<uint8_t> rgb(pixels * 3u);
    for (size_t i = 0; i < pixels; ++i) {
        rgb[i * 3u] = frame.rgba[i * 4u];
        rgb[i * 3u + 1u] = frame.rgba[i * 4u + 1u];
        rgb[i * 3u + 2u] = frame.rgba[i * 4u + 2u];
    }
    return encode_png_rgb(rgb.data(), frame.width, frame.height);
}

#if !defined(__EMSCRIPTEN__)
namespace fs = std::filesystem;

std::string save_live_screenshot(const DecodedImage& frame, const std::tm& local,
                                 const fs::path& home, const fs::path& pref) {
    const std::string png = screenshot_png(frame);
    char stem[32]{};
    if (png.empty() || !std::strftime(stem, sizeof(stem), "Ants-%Y%m%d-%H%M%S", &local)) {
        return "Screenshot failed";
    }
    for (const char* folder : {"Desktop", "Downloads", ""}) {
        if (*folder && home.empty()) continue;
        const fs::path dir = *folder ? home / folder : pref;
        if (dir.empty()) continue;
        for (unsigned n = 1; n != 0; ++n) {
            const std::string name = std::string(stem) + (n == 1 ? "" : "-" + std::to_string(n)) + ".png";
            const auto path = dir / name;
            // Exclusive creation handles simultaneous captures and multiple game windows.
#if defined(_WIN32)
            std::FILE* file = _wfopen(path.c_str(), L"wbx");
#else
            std::FILE* file = std::fopen(path.c_str(), "wbx");
#endif
            if (!file) {
                if (errno == EEXIST) continue;
                break;
            }
            const bool written = std::fwrite(png.data(), 1, png.size(), file) == png.size();
            if (std::fclose(file) == 0 && written) {
                return std::string("Screenshot saved to ") + (*folder ? folder : "Ants settings folder") + " - " + name;
            }
            std::error_code ignored;
            fs::remove(path, ignored);
            break;
        }
    }
    return "Screenshot failed";
}
#endif

} // namespace ants::app
