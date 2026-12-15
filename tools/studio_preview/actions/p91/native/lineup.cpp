#include "ants_assets/lvl_writer.hpp"
#include <cstdint>
#include <fstream>
#include <iostream>
using namespace ants::assets;
int main(int argc, char **argv) {
    LevelData initial;
    if (argc!=3 || !initial.load_from_file(argv[1])) return 1;
    auto sample=convert_to_extended(initial);
    if (!sample.ok) return 2;
    auto& lvl=sample.level;
    lvl.description="Studio preview - one of each classic ant";
    int count[4]{};
    for (auto& sp : lvl.anthill_spawns) {
        if (sp.team_id<4) {
            constexpr std::uint8_t order[] = { 0, 2, 4, 1, 5, 3 };
            sp.ant_type=order[count[sp.team_id]++%6];
            if(!sp.team_id) std::cout << int(sp.ant_type) << " @" << sp.x << ',' << sp.y << '\n';
        }
    }
    for (const int n : count) if(n!=6)return 3;
    const auto limits=LevelLimits::for_extended_maps();
    auto data=write_level(lvl, limits);
    if (!data.ok) {std::cerr << data.error;return 4;}
    LevelData check;
    if(!check.load_from_memory(data.bytes.data(),data.bytes.size(),nullptr,limits)|| !same_level(lvl,check))return 5;
    std::ofstream out(argv[2],std::ios::binary);
    out.write(reinterpret_cast<const char*>(data.bytes.data()),static_cast<std::streamsize>(data.bytes.size()));
    return out ? 0 : 6;
}
