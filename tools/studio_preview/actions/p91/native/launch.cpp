#include <mach-o/dyld.h>
#include <unistd.h>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <string>
#include <vector>

int main(int argc, char **argv) {
    namespace fs=std::filesystem;
    uint32_t length=0;
    _NSGetExecutablePath(nullptr,&length);
    std::vector<char> path(length);
    if (_NSGetExecutablePath(path.data(),&length)!=0 || !std::getenv("HOME")) return 1;
    const auto bin=fs::canonical(path.data()).parent_path();
    const auto game=bin.parent_path()/"Resources/Game";
    const auto prefs=fs::path(std::getenv("HOME"))/"Library/Application Support/Ants Studio Preview";
    fs::create_directories(prefs);
    if (!std::freopen((prefs/"preview.log").c_str(),"a",stderr))return 1;
    if (chdir(game.c_str())!=0) { std::perror("Cannot find bundled game assets"); return 1; }
    unsetenv("ANTS_CLASSIC_HUD");
    bool original=false;
    std::vector<std::string> extra;
    for(int i=1;i<argc;++i){
        const std::string arg=argv[i];
        if(arg=="--original") original=true;
        else if(arg.rfind("-psn_",0)!=0) extra.push_back(arg);
    }
    std::vector<std::string> args{(bin/"ants").string(),"--settings",(prefs/"settings.ini").string(),
        "--no-lan","--windowed","--window-size","1280x720","--view","3d","--map",
        original ? "Original-Ants/Maps/TREASURE.LVL" : "Preview.LVL",
        "--zoom","1.25","--select-ant","2","--title","Ants Studio Preview"};
    args.insert(args.end(),extra.begin(),extra.end());
    std::vector<char*> raw;
    for(auto& s:args) raw.push_back(s.data());
    raw.push_back(nullptr);
    execv(raw.front(),raw.data());
    std::perror("Could not launch the game");
    return 1;
}
