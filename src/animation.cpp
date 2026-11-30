#include "mag/animation.hpp"
#include <zlib.h>
#include <algorithm>
#include <bit>
#include <chrono>
#include <cmath>
#include <fstream>
#include <limits>
#include <stdexcept>
#include <utility>

namespace mag {
namespace {
using Bytes = std::vector<std::uint8_t>;
constexpr std::uint32_t magic = 0x3247414d;
constexpr std::uint32_t maxFrames = 100000, maxSprites = 10000, maxBones = 1024,
                        maxAtlases = 64, maxName = 1024;
constexpr std::uint64_t maxPixels = 64ull * 1024 * 1024;
static_assert(sizeof(float) == 4 && std::numeric_limits<float>::is_iec559);
void check(bool ok) {
    if (!ok)
        throw std::invalid_argument("Invalid or oversized MAG2 animation");
}
struct Writer {
    Bytes data;
    void room(std::size_t count) { check(count <= maxPayload - data.size()); }
    void u32(std::uint32_t v) {
        room(4);
        for (unsigned i = 0; i < 32; i += 8)
            data.push_back(static_cast<std::uint8_t>(v >> i));
    }
    void u64(std::uint64_t v) { u32(static_cast<std::uint32_t>(v)); u32(static_cast<std::uint32_t>(v >> 32)); }
    void f32(float v) { u32(std::bit_cast<std::uint32_t>(v)); }
    void blob(std::span<const std::uint8_t> bytes) {
        check(bytes.size() <= maxPayload);
        u32(static_cast<std::uint32_t>(bytes.size()));
        room(bytes.size());
        data.insert(data.end(), bytes.begin(), bytes.end());
    }
    void name(const std::string& s) {
        check(s.size() <= maxName);
        blob({reinterpret_cast<const std::uint8_t*>(s.data()), s.size()});
    }
    void pose(const Pose& p) {
        for (float v : {p.x,p.y,p.rotation,p.scaleX,p.scaleY,p.opacity}) {
            check(std::isfinite(v) && std::abs(v) <= 1000000);
            f32(v);
        }
        check(p.opacity >= 0 && p.opacity <= 1);
    }
};
struct Reader {
    std::span<const std::uint8_t> bytes;
    std::size_t pos = 0;
    std::size_t left() const { return bytes.size() - pos; }
    std::uint32_t u32() {
        check(left() >= 4);
        std::uint32_t v = 0;
        for (unsigned i = 0; i < 32; i += 8)
            v |= static_cast<std::uint32_t>(bytes[pos++]) << i;
        return v;
    }
    std::uint64_t u64() {
        const auto lo = u32();
        return lo | (static_cast<std::uint64_t>(u32()) << 32);
    }
    float f32() { return std::bit_cast<float>(u32()); }
    Bytes blob(std::uint32_t limit) {
        const auto n = u32();
        check(n <= limit && n <= left());
        auto part = bytes.subspan(pos,n);
        pos += n;
        return Bytes(part.begin(),part.end());
    }
    std::string name() {
        auto b = blob(maxName);
        return std::string(b.begin(),b.end());
    }
    Pose pose() { return {f32(),f32(),f32(),f32(),f32(),f32()}; }
};
std::uint32_t be32(std::span<const std::uint8_t> bytes, std::size_t p) {
    return (std::uint32_t(bytes[p]) << 24) | (std::uint32_t(bytes[p+1]) << 16) |
           (std::uint32_t(bytes[p+2]) << 8) | bytes[p+3];
}
void pngDimensions(std::span<const std::uint8_t> bytes, std::uint32_t& w, std::uint32_t& h) {
    constexpr std::uint8_t sig[]{137,80,78,71,13,10,26,10};
    check(bytes.size() >= 33 && std::equal(std::begin(sig),std::end(sig),bytes.begin()) &&
          be32(bytes,8)==13 && be32(bytes,12)==0x49484452);
    w=be32(bytes,16); h=be32(bytes,20);
    check(w>0 && h>0 && w<=8192 && h<=8192);
}
bool validBone(std::uint32_t id, std::size_t size) { return id==noBone || id<size; }
void limits(const Animation& a) {
    check(a.fps>0 && a.fps<=240 && a.width>0 && a.height>0 && a.width<=8192 &&
          a.height<=8192 && a.atlases.size()<=maxAtlases && a.bones.size()<=maxBones &&
          a.sprites.size()<=maxSprites && !a.frames.empty() && a.frames.size()<=maxFrames);
}
Bytes payload(const Animation& a) {
    limits(a);
    Writer w;
    w.u64(a.builddate); w.u64(a.creationdate); w.u32(a.loop ? 1 : 0);
    w.u32(a.fps); w.u32(a.width); w.u32(a.height);
    for (auto count : {a.atlases.size(),a.bones.size(),a.sprites.size(),a.frames.size()})
        w.u32(static_cast<std::uint32_t>(count));
    std::uint64_t pixels=0;
    for (const auto& atlas : a.atlases) {
        std::uint32_t aw,ah;
        pngDimensions(atlas.png,aw,ah);
        pixels+=std::uint64_t(aw)*ah;
        check(aw==atlas.width && ah==atlas.height && pixels<=maxPixels);
        w.name(atlas.name); w.u32(aw); w.u32(ah); w.blob(atlas.png);
    }
    for (std::size_t i=0;i<a.bones.size();++i) {
        const auto& b=a.bones[i];
        check(validBone(b.parent,i));
        w.name(b.name); w.u32(b.parent);
    }
    for (const auto& s:a.sprites) {
        check(s.atlas<a.atlases.size() && validBone(s.bone,a.bones.size()));
        const auto& t=a.atlases[s.atlas]; const auto& c=s.crop;
        check(c.width && c.height && c.x<=t.width && c.y<=t.height &&
              c.width<=t.width-c.x && c.height<=t.height-c.y);
        check(std::isfinite(s.pivotX) && std::isfinite(s.pivotY) &&
              std::abs(s.pivotX)<=1000000 && std::abs(s.pivotY)<=1000000);
        w.name(s.name); w.u32(s.atlas); w.u32(s.bone);
        w.u32(c.x); w.u32(c.y); w.u32(c.width); w.u32(c.height);
        w.f32(s.pivotX); w.f32(s.pivotY);
    }
    std::vector<bool> seen(a.sprites.size());
    for (const auto& frame:a.frames) {
        check(frame.bones.size()==a.bones.size() && frame.sprites.size()<=a.sprites.size());
        for (const auto& p:frame.bones) w.pose(p);
        w.u32(static_cast<std::uint32_t>(frame.sprites.size()));
        std::fill(seen.begin(),seen.end(),false);
        for (const auto& s:frame.sprites) {
            check(s.sprite<a.sprites.size() && !seen[s.sprite]);
            seen[s.sprite]=true; w.u32(s.sprite); w.pose(s.pose);
        }
    }
    return std::move(w.data);
}
std::uint64_t now() {
    return static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::seconds>(
        std::chrono::system_clock::now().time_since_epoch()).count());
}
} // namespace

std::vector<std::uint8_t> encode(const Animation& a) {
    const auto raw=payload(a);
    uLongf size=compressBound(static_cast<uLong>(raw.size()));
    Bytes compressed(size);
    if (compress2(compressed.data(),&size,raw.data(),static_cast<uLong>(raw.size()),Z_BEST_COMPRESSION)!=Z_OK)
        throw std::runtime_error("Compression failed");
    compressed.resize(size);
    Writer header;
    header.u32(magic); header.u32(formatVersion); header.u32(static_cast<std::uint32_t>(raw.size()));
    header.u32(static_cast<std::uint32_t>(compressed.size()));
    header.data.insert(header.data.end(),compressed.begin(),compressed.end());
    return std::move(header.data);
}
Animation decode(std::span<const std::uint8_t> bytes) {
    Reader header{bytes};
    check(header.u32()==magic && header.u32()==formatVersion);
    const auto rawSize=header.u32(), packedSize=header.u32();
    check(rawSize>=48 && rawSize<=maxPayload && packedSize==header.left() &&
          packedSize<=compressBound(rawSize));
    Bytes raw(rawSize);
    uLongf out=rawSize; uLong in=packedSize;
    check(uncompress2(raw.data(),&out,bytes.data()+16,&in)==Z_OK && out==rawSize && in==packedSize);
    Reader r{raw};
    Animation a;
    a.builddate=r.u64(); a.creationdate=r.u64();
    const auto loop=r.u32(); check(loop<=1); a.loop=loop!=0;
    a.fps=r.u32(); a.width=r.u32(); a.height=r.u32();
    const auto na=r.u32(),nb=r.u32(),ns=r.u32(),nf=r.u32();
    check(na<=maxAtlases && nb<=maxBones && ns<=maxSprites && nf>0 && nf<=maxFrames);
    for (std::uint32_t i=0;i<na;++i) {
        Atlas t; t.name=r.name(); t.width=r.u32(); t.height=r.u32(); t.png=r.blob(maxPayload);
        a.atlases.push_back(std::move(t));
    }
    for (std::uint32_t i=0;i<nb;++i) a.bones.push_back({r.name(),r.u32()});
    for (std::uint32_t i=0;i<ns;++i) {
        Sprite s; s.name=r.name(); s.atlas=r.u32(); s.bone=r.u32();
        s.crop={r.u32(),r.u32(),r.u32(),r.u32()}; s.pivotX=r.f32(); s.pivotY=r.f32();
        a.sprites.push_back(std::move(s));
    }
    check(nf<=r.left()/(4+24*nb));
    for (std::uint32_t i=0;i<nf;++i) {
        Frame f;
        for (std::uint32_t j=0;j<nb;++j) f.bones.push_back(r.pose());
        const auto n=r.u32(); check(n<=ns && n<=r.left()/28);
        for (std::uint32_t j=0;j<n;++j) f.sprites.push_back({r.u32(),r.pose()});
        a.frames.push_back(std::move(f));
    }
    check(r.left()==0);
    // Apply the same semantic validation as the writer.
    payload(a);
    return a;
}
Atlas pngAtlas(std::string name, Bytes bytes) {
    Atlas a; a.name=std::move(name); a.png=std::move(bytes);
    pngDimensions(a.png,a.width,a.height);
    return a;
}
Animation spriteSheet(Atlas atlas,std::uint32_t cw,std::uint32_t ch,std::uint32_t fps,
                      std::uint32_t count,bool loop) {
    check(cw && ch && cw<=atlas.width && ch<=atlas.height &&
          atlas.width%cw==0 && atlas.height%ch==0 && fps>0 && fps<=240);
    const auto columns=atlas.width/cw, rows=atlas.height/ch;
    if (count==0) count=columns*rows;
    check(count<=columns*rows && count<=maxSprites);
    Animation a; a.creationdate=a.builddate=now(); a.loop=loop;
    a.width=cw; a.height=ch; a.fps=fps; a.atlases.push_back(std::move(atlas));
    a.bones.push_back({"root",noBone});
    for (std::uint32_t i=0;i<count;++i) {
        a.sprites.push_back({"frame_"+std::to_string(i),0,0,
                             {(i%columns)*cw,(i/columns)*ch,cw,ch},0,0});
        a.frames.push_back({{Pose{}},{{i,Pose{}}}});
    }
    return a;
}
void exportBin(const std::filesystem::path& path,const Animation& animation) {
    auto a=animation;
    a.builddate=now();
    if (!a.creationdate) a.creationdate=a.builddate;
    const auto bytes=encode(a);
    std::ofstream out(path,std::ios::binary|std::ios::trunc);
    out.write(reinterpret_cast<const char*>(bytes.data()),static_cast<std::streamsize>(bytes.size()));
    out.close();
    if (!out) throw std::runtime_error("Could not write animation file");
}
} // namespace mag
