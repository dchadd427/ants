#include "ants_app/application.hpp"
#include <cstring>
#include <iostream>
#if !defined(__EMSCRIPTEN__)
#include "ants_ai/bot.hpp"
#include "ants_app/lan_list.hpp"
#include "ants_app/version.hpp"
#include "ants_net/protocol.hpp"
#include "ants_net/tcp.hpp"
#endif

#if defined(_WIN32)
// Request the discrete GPU on NVIDIA Optimus and AMD PowerXpress hybrid-graphics laptops.
extern "C" {
__declspec(dllexport) unsigned long NvOptimusEnablement = 0x00000001;
__declspec(dllexport) int AmdPowerXpressRequestHighPerformance = 1;
}
#endif

int main(int argc, char* argv[]) {
#if !defined(__EMSCRIPTEN__)
    ants::net::set_block_loopback_connects(ants::RELEASE_BUILD);
    for (int i = 1; i < argc; ++i) {
        if (std::strcmp(argv[i], "--lan-list") == 0) return ants::app::lan_list_main(argc, argv);     // no window, no assets: only what the network offers
        if (std::strcmp(argv[i], "--version") == 0) {                                                  // no window, no assets: which build and Commander revision this is
            std::cout << "ants " << ants::VERSION_STRING << " build " << ants::BUILD_ID
                      << " [" << ants::ai::kCommanderRevision << "]"
                      << " (network protocol " << ants::net::kProtocolVersion << ")\n";
            return 0;
        }
    }
#endif
#if defined(__EMSCRIPTEN__)
    static ants::app::Application app;
#else
    ants::app::Application app;
#endif
    if (!app.init(argc, argv)) {
        std::cerr << "Failed to initialize Ants Application\n";
        return 1;
    }
    return app.run();
}
