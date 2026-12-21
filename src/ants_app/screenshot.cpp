#include "ants_app/screenshot.hpp"
#include "ants_app/png_encode.hpp"

#if defined(_WIN32)
#include <windows.h>
#include <shobjidl.h>
#include <wrl/client.h>
#endif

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

std::string pick_screenshot_folder() {
    std::string result;
#if defined(_WIN32)
    using Microsoft::WRL::ComPtr;
    if (FAILED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED))) return {};
    {
        ComPtr<IFileOpenDialog> dialog;
        ComPtr<IShellItem> item;
        FILEOPENDIALOGOPTIONS flags{};
        PWSTR path = nullptr;
        if (SUCCEEDED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&dialog))) &&
            SUCCEEDED(dialog->GetOptions(&flags)) &&
            SUCCEEDED(dialog->SetOptions(flags | FOS_PICKFOLDERS | FOS_FORCEFILESYSTEM | FOS_NOCHANGEDIR)) &&
            SUCCEEDED(dialog->Show(GetActiveWindow())) &&
            SUCCEEDED(dialog->GetResult(&item)) &&
            SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &path))) {
            result = fs::path(path).u8string();
            CoTaskMemFree(path);
        }
    }
    CoUninitialize();
#else
    // Only fixed commands, never interpolate the user's path into a shell.
#if defined(__APPLE__)
    const char* command = "osascript -e 'POSIX path of (choose folder)' 2>/dev/null";
#else
    const char* command = "if command -v zenity >/dev/null; then zenity --file-selection --directory; "
                          "else kdialog --getexistingdirectory; fi 2>/dev/null";
#endif
    if (auto* pipe = popen(command, "r")) {
        char buffer[512];
        while (std::fgets(buffer, sizeof(buffer), pipe)) result += buffer;
        if (pclose(pipe) != 0) return {};
        if (!result.empty() && result.back() == '\n') result.pop_back();
    }
#endif
    if (result.find_first_of("\r\n\t") != std::string::npos || !fs::u8path(result).is_absolute()) return {};
    return result;
}

std::string save_live_screenshot(const DecodedImage& frame, const std::tm& local,
                                 const fs::path& home, const fs::path& pref, const fs::path& custom) {
    const std::string png = screenshot_png(frame);
    char stem[32]{};
    if (png.empty() || !std::strftime(stem, sizeof(stem), "Ants-%Y%m%d-%H%M%S", &local)) {
        return "Screenshot failed";
    }
    const auto pictures = home.empty() ? fs::path{} : home / "Pictures" / "Ants & Uncles";
    const auto downloads = home.empty() ? fs::path{} : home / "Downloads";
    for (const auto& dir : {custom, pictures, downloads, pref}) {
        if (!dir.is_absolute()) continue;
        std::error_code ec;
        if (dir == custom || dir == pictures) fs::create_directories(dir, ec);
        if (ec || !fs::is_directory(dir, ec)) continue;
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
                const auto display = dir == pictures || dir == downloads ? path.lexically_relative(home) : path;
                return "Screenshot saved to " + display.generic_u8string();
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
