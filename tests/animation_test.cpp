#include "mag/animation.hpp"
#include <fstream>
#include <stdexcept>

int main(int argc,char** argv) {
    const std::vector<std::uint8_t> png{137,80,78,71,13,10,26,10,0,0,0,13,73,72,68,82,0,0,0,2,0,0,0,1,8,6,0,0,0,244,34,127,138,0,0,0,14,73,68,65,84,120,156,99,248,207,192,240,31,4,1,16,248,3,253,78,149,193,111,0,0,0,0,73,69,78,68,174,66,96,130};
    auto a=mag::spriteSheet(mag::pngAtlas("atlas",png),1,1,24,0,false);
    a.builddate=1700000001; a.creationdate=1700000000;
    a.bones.push_back({"child",0});
    for (auto& frame:a.frames) frame.bones.push_back({2,3,0.1f,1,1,0.5f});
    a.sprites[1].bone=1;
    a.frames[1].sprites[0].pose={4,5,0.2f,2,1,0.75f};
    const auto data=mag::encode(a);
    const auto b=mag::decode(data);
    if (b.builddate!=a.builddate || b.creationdate!=a.creationdate || b.loop ||
        b.frames.size()!=2 || b.bones[1].parent!=0 || b.sprites[1].crop.x!=1 ||
        b.frames[1].sprites[0].pose.x!=4 || b.atlases[0].png!=png || mag::encode(b)!=data)
        return 1;
    for (std::size_t i=0;i<data.size();++i) {
        try { mag::decode(std::span(data).first(i)); return 2; }
        catch(const std::invalid_argument&) {}
    }
    auto bad=data; bad.back()^=1;
    try { mag::decode(bad); return 3; } catch(const std::invalid_argument&) {}
    auto invalid=a; invalid.sprites[0].crop.width=3;
    try { mag::encode(invalid); return 4; } catch(const std::invalid_argument&) {}
    invalid=a; invalid.bones[0].parent=1;
    try { mag::encode(invalid); return 5; } catch(const std::invalid_argument&) {}
    if (argc>1) {
        std::ofstream file(argv[1],std::ios::binary);
        file.write(reinterpret_cast<const char*>(data.data()),static_cast<std::streamsize>(data.size()));
        if (!file) return 6;
    }
    return 0;
}
