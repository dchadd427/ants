#include "ants_app/render3d/gltf_asset.hpp"
#include <cmath>
#include <cassert>
#include <fstream>
#include <iterator>
#include <iostream>
#include <map>
using namespace ants::app::render3d;
int main(int argc,char**argv) {
    size_t total=0,poses=0,strides=0;
    float highest=-1,lowest=10;
    std::map<std::string,int> clips;
    for(int i=1;i<argc;i++){
        std::ifstream in(argv[i],std::ios::binary);
        std::vector<uint8_t> bytes{std::istreambuf_iterator<char>{in},{}};
        BakedGltfCpu mesh;
        std::string msg;
        if(!bake_glb_cpu(bytes.data(),bytes.size(),true,mesh,&msg,30.0f)){std::cerr<<msg;return 1;}
        for (const auto f:mesh.pose_rgba32f) assert(std::isfinite(f));
        for (auto v:mesh.indices)assert(v<mesh.vertices.size());
        for(auto&v:mesh.vertices)assert(v.node_idx<mesh.node_count);
        for(auto&clip:mesh.clips) {
            assert(clip.start_row+clip.frame_count<=mesh.pose_rows && clip.frame_count>1);
            ++clips[clip.name];++total;poses+=clip.frame_count;
            if (clip.key_lower!="walk"&&clip.key_lower!="carrywalk")continue;
            for(uint32_t f=0;f<clip.frame_count;++f) {
                float floor=1e8f;
                auto* row=mesh.pose_rgba32f.data()+size_t(clip.start_row+f)*mesh.node_count*12u;
                for(const auto& v:mesh.vertices){
                    auto m=row+12u*v.node_idx;
                    if(std::fabs(m[4])+std::fabs(m[5])+std::fabs(m[6])<.001f)continue;
                    floor=std::min(floor,m[4]*v.px+m[5]*v.py+m[6]*v.pz+m[7]);
                }
                if(floor<-.004f||floor>.004f)std::cout<<argv[i]<<' '<<clip.name<<' '<<f<<' '<<floor<<'\n';
                lowest=std::min(floor,lowest); highest=std::max(floor,highest);++strides;
            }
        }
    }
    std::cout<<total<<" clips, "<<poses<<" poses, "<<strides<<" steps, floor "<<lowest<<" ... "<<highest<<'\n';
    assert(total==254&&clips["Walk"]==12&&clips["Idle"]==12&&lowest>-.004f&&highest<.004f);
}
