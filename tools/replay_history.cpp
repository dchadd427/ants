// Convert one complete replay with the same engine and ranking rules as Match History.
#include <fstream>
#include <iostream>
#include <string>
#include <vector>

#include "ants_replay/player.hpp"
#include "ants_server/history_record.hpp"
#include "ants_test_paths.hpp"

int main(int argc, char** argv) {
    using namespace ants;
    if (argc < 2 || argc > 3) {
        std::cerr << "usage: replay_history FILE [MAPS_DIRECTORY]\n";
        return 2;
    }
    std::ifstream input(argv[1], std::ios::binary | std::ios::ate);
    const std::streamoff size = input.tellg();
    if (size <= 0 || size > static_cast<std::streamoff>(replay::kMaxFileBytesWithMap)) return 1;
    std::vector<uint8_t> bytes(static_cast<size_t>(size));
    if (!input.seekg(0).read(reinterpret_cast<char*>(bytes.data()), static_cast<std::streamsize>(size))) return 1;
    replay::Replay rep;
    assets::LevelData level;
    std::string error;
    const std::string maps = argc == 3 ? argv[2] : std::string(ORIGINAL_ASSETS_DIR) + "/Maps";
    if (!replay::decode(bytes.data(), bytes.size(), rep, error) || !rep.complete ||
        !replay::load_map_or_embedded(rep, {maps}, level, error)) {
        std::cerr << error << '\n';
        return 1;
    }
    const auto outcome = replay::play(rep, level);
    if (!outcome.ok) {
        std::cerr << outcome.error << '\n';
        return 1;
    }
    const auto record = server::make_history_record("", 0, rep, outcome);
    std::cout << ctl::to_json(server::history_record_to_json(record, false)) << '\n';
    return 0;
}
