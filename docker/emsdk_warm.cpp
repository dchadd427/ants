// A small program that the web image's Dockerfile compiles and links twice, before it copies any of the game's files, so that Emscripten makes its system libraries (libc, libc++, the
// allocator, ...) and fetches and builds its ports (SDL3, SDL3_ttf, FreeType, HarfBuzz) in a layer that depends on the Emscripten version and on this file only. A release then does not
// make them again (about 100 seconds of every build). The two builds use the flags of the two programs of CMakeLists.txt and src/ants_app/CMakeLists.txt (tests/scripts/test_docker_layers.py
// keeps them together): WARM_CORE is the second program's, the map core; with the macro unset this file is the game's. Nothing of this is in the image.
#include <algorithm>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <map>
#include <random>
#include <stdexcept>
#include <string>
#include <vector>

#ifdef WARM_CORE

extern "C" int warm_core(int n) {
    try {
        if (n < 0) throw std::runtime_error("negative");
        std::vector<int> v(static_cast<std::size_t>(n) + 1U, 3);
        std::map<int, std::string> m{{n, std::to_string(n)}};
        std::sort(v.begin(), v.end());
        return static_cast<int>(v.size() + m.size());
    } catch (const std::exception& e) {
        return static_cast<int>(std::string(e.what()).size());
    }
}

#else

#include <SDL3/SDL.h>
#include <SDL3_ttf/SDL_ttf.h>
#include <emscripten.h>

int main(int argc, char* argv[]) {
    (void)argv;
    if (!SDL_Init(SDL_INIT_VIDEO | SDL_INIT_AUDIO) || !TTF_Init()) return 1;
    SDL_Window* window = SDL_CreateWindow("warm", 64, 64, 0);
    SDL_Renderer* renderer = SDL_CreateRenderer(window, nullptr);
    TTF_Font* font = TTF_OpenFont("warm.ttf", 12.0f);
    SDL_Surface* text = font ? TTF_RenderText_Blended(font, "warm", 0, SDL_Color{255, 255, 255, 255}) : nullptr;
    SDL_AudioSpec want{SDL_AUDIO_S16, 2, 44100};
    SDL_AudioStream* audio = SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &want, nullptr, nullptr);
    std::mt19937 rng(static_cast<unsigned>(argc));
    std::ofstream out("warm.txt");
    out << std::filesystem::current_path().string() << rng() << std::chrono::steady_clock::now().time_since_epoch().count() << std::endl;
    std::cout << (text != nullptr) << (audio != nullptr) << (renderer != nullptr) << std::endl;
    emscripten_run_script("console.log('warm')");
    SDL_Quit();
    return 0;
}

#endif
