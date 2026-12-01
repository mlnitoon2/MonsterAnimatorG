#include "mag/animation.hpp"
#include <zlib.h>
#include <algorithm>
#include <array>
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
constexpr std::uint32_t magic = 0x4147414d;
constexpr std::uint32_t maxFrames = 100000, maxSprites = 10000, maxBones = 1024, maxAtlases = 64,
                        maxName = 1024;
static_assert(sizeof(float) == 4 && std::numeric_limits<float>::is_iec559);
void check(bool ok) {
    if (!ok) {
        throw std::invalid_argument("Invalid or oversized MAG animation");
    }
}
struct Writer {
    Bytes data;
    void room(std::size_t count) {
        check(count <= maxPayload - data.size());
    }
    void u8(std::uint8_t v) {
        room(1);
        data.push_back(v);
    }
    void var(std::uint32_t v) {
        while (v >= 128) {
            u8(static_cast<std::uint8_t>(v) | 128);
            v >>= 7;
        }
        u8(static_cast<std::uint8_t>(v));
    }
    void u32(std::uint32_t v) {
        room(4);
        for (unsigned i = 0; i < 32; i += 8) {
            data.push_back(static_cast<std::uint8_t>(v >> i));
        }
    }
    void u64(std::uint64_t v) {
        u32(static_cast<std::uint32_t>(v));
        u32(static_cast<std::uint32_t>(v >> 32));
    }
    void f32(float v) {
        u32(std::bit_cast<std::uint32_t>(v));
    }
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
        for (float v : {p.x, p.y, p.rotation, p.scaleX, p.scaleY, p.opacity}) {
            check(std::isfinite(v) && std::abs(v) <= 1000000);
            f32(v);
        }
        check(p.opacity >= 0 && p.opacity <= 1);
    }
};
struct Reader {
    std::span<const std::uint8_t> bytes;
    std::size_t pos = 0;
    std::size_t left() const {
        return bytes.size() - pos;
    }
    std::uint8_t u8() {
        check(left() >= 1);
        return bytes[pos++];
    }
    std::uint32_t var() {
        std::uint32_t v = 0;
        for (unsigned i = 0; i < 5; ++i) {
            auto b = u8();
            check(i != 4 || b <= 15);
            v |= std::uint32_t(b & 127) << (7 * i);
            if (!(b & 128)) {
                check(i == 0 || b != 0);
                return v;
            }
        }
        check(false);
        return 0;
    }
    std::uint32_t u32() {
        check(left() >= 4);
        std::uint32_t v = 0;
        for (unsigned i = 0; i < 32; i += 8) {
            v |= static_cast<std::uint32_t>(bytes[pos++]) << i;
        }
        return v;
    }
    std::uint64_t u64() {
        const auto lo = u32();
        return lo | (static_cast<std::uint64_t>(u32()) << 32);
    }
    float f32() {
        return std::bit_cast<float>(u32());
    }
    Bytes blob(std::uint32_t limit) {
        const auto n = u32();
        check(n <= limit && n <= left());
        auto part = bytes.subspan(pos, n);
        pos += n;
        return Bytes(part.begin(), part.end());
    }
    std::string name() {
        auto b = blob(maxName);
        return std::string(b.begin(), b.end());
    }
    Pose pose() {
        return {f32(), f32(), f32(), f32(), f32(), f32()};
    }
};
bool validBone(std::uint32_t id, std::size_t size) {
    return id == noBone || id < size;
}
void limits(const Animation& a) {
    check(a.fps > 0 && a.fps <= 240 && a.width > 0 && a.height > 0 && a.width <= 8192 &&
          a.height <= 8192 && a.atlases.size() <= maxAtlases && a.bones.size() <= maxBones &&
          a.sprites.size() <= maxSprites && !a.frames.empty() && a.frames.size() <= maxFrames);
}
using Words = std::array<std::uint32_t, 6>;
Words words(const Pose& p) {
    Words out{};
    unsigned i = 0;
    for (float v : {p.x, p.y, p.rotation, p.scaleX, p.scaleY, p.opacity}) {
        check(std::isfinite(v) && std::abs(v) <= 1000000);
        out[i++] = std::bit_cast<std::uint32_t>(v);
    }
    check(p.opacity >= 0 && p.opacity <= 1);
    return out;
}
Pose fromWords(const Words& w) {
    return {std::bit_cast<float>(w[0]), std::bit_cast<float>(w[1]), std::bit_cast<float>(w[2]),
            std::bit_cast<float>(w[3]), std::bit_cast<float>(w[4]), std::bit_cast<float>(w[5])};
}
void delta(Writer& w, const Words& before, const Words& after) {
    unsigned mask = 0;
    for (unsigned i = 0; i < 6; ++i) {
        if (before[i] != after[i]) {
            mask |= 1u << i;
        }
    }
    check(mask != 0);
    w.u8(static_cast<std::uint8_t>(mask));
    for (unsigned i = 0; i < 6; ++i) {
        if (mask & (1u << i)) {
            w.var(before[i] ^ after[i]);
        }
    }
}
void delta(Reader& r, Words& value) {
    auto mask = r.u8();
    check(mask > 0 && mask < 64);
    for (unsigned i = 0; i < 6; ++i) {
        if (mask & (1u << i)) {
            auto x = r.var();
            check(x != 0);
            value[i] ^= x;
        }
    }
    (void)words(fromWords(value));
}
Bytes payload(const Animation& a) {
    limits(a);
    Writer w;
    w.u64(a.builddate);
    w.u64(a.creationdate);
    w.u32(a.loop ? 1 : 0);
    w.u32(a.fps);
    w.u32(a.width);
    w.u32(a.height);
    for (auto count : {a.atlases.size(), a.bones.size(), a.sprites.size(), a.frames.size()}) {
        w.u32(static_cast<std::uint32_t>(count));
    }
    for (const auto& atlas : a.atlases) {
        check(validAssetPath(atlas.path) && atlas.width > 0 && atlas.height > 0 &&
              atlas.width <= 8192 && atlas.height <= 8192);
        w.name(atlas.path);
        w.u32(atlas.width);
        w.u32(atlas.height);
    }
    for (std::size_t i = 0; i < a.bones.size(); ++i) {
        const auto& b = a.bones[i];
        check(validBone(b.parent, i));
        w.name(b.name);
        w.u32(b.parent);
    }
    for (const auto& s : a.sprites) {
        check(s.atlas < a.atlases.size() && validBone(s.bone, a.bones.size()));
        const auto& t = a.atlases[s.atlas];
        const auto& c = s.crop;
        check(c.width && c.height && c.x <= t.width && c.y <= t.height &&
              c.width <= t.width - c.x && c.height <= t.height - c.y);
        check(std::isfinite(s.pivotX) && std::isfinite(s.pivotY) && std::abs(s.pivotX) <= 1000000 &&
              std::abs(s.pivotY) <= 1000000);
        w.name(s.name);
        w.u32(s.atlas);
        w.u32(s.bone);
        w.u32(c.x);
        w.u32(c.y);
        w.u32(c.width);
        w.u32(c.height);
        w.f32(s.pivotX);
        w.f32(s.pivotY);
    }
    // Initial state: identity bones/sprites and no visible sprites. A frame with
    // no change needs no record. Draw order is independent of channel state.
    std::vector<Words> boneState(a.bones.size(), words(Pose{})),
        spriteState(a.sprites.size(), words(Pose{}));
    std::vector<std::uint32_t> order;
    std::vector<bool> seen(a.sprites.size());
    Writer events;
    std::uint32_t eventCount = 0, previous = 0;
    std::uint64_t expanded = 0;
    for (std::uint32_t i = 0; i < a.frames.size(); ++i) {
        const auto& f = a.frames[i];
        check(f.bones.size() == a.bones.size() && f.sprites.size() <= a.sprites.size());
        expanded += 4 + 24 * f.bones.size() + 28 * f.sprites.size();
        check(expanded <= maxPayload);
        Writer bones, sprites;
        std::uint32_t nb = 0, ns = 0;
        for (std::uint32_t j = 0; j < f.bones.size(); ++j) {
            auto next = words(f.bones[j]);
            if (next == boneState[j]) {
                continue;
            }
            bones.var(j);
            delta(bones, boneState[j], next);
            boneState[j] = next;
            ++nb;
        }
        std::fill(seen.begin(), seen.end(), false);
        std::vector<std::uint32_t> nextOrder;
        for (const auto& s : f.sprites) {
            check(s.sprite < a.sprites.size() && !seen[s.sprite]);
            seen[s.sprite] = true;
            nextOrder.push_back(s.sprite);
            auto next = words(s.pose);
            if (next == spriteState[s.sprite]) {
                continue;
            }
            sprites.var(s.sprite);
            delta(sprites, spriteState[s.sprite], next);
            spriteState[s.sprite] = next;
            ++ns;
        }
        bool changed = nextOrder != order;
        if (!nb && !ns && !changed) {
            continue;
        }
        events.var(i - previous);
        previous = i;
        ++eventCount;
        events.var(nb);
        events.room(bones.data.size());
        events.data.insert(events.data.end(), bones.data.begin(), bones.data.end());
        events.u8(changed ? 1 : 0);
        if (changed) {
            events.var(static_cast<std::uint32_t>(nextOrder.size()));
            for (auto id : nextOrder) {
                events.var(id);
            }
            order = std::move(nextOrder);
        }
        events.var(ns);
        events.room(sprites.data.size());
        events.data.insert(events.data.end(), sprites.data.begin(), sprites.data.end());
    }
    w.u32(eventCount);
    w.room(events.data.size());
    w.data.insert(w.data.end(), events.data.begin(), events.data.end());
    Writer meta;
    if (!a.boneKeys.empty() || !a.spriteKeys.empty()) {
        check(a.boneKeys.size() == a.bones.size() && a.spriteKeys.size() == a.sprites.size());
        meta.u32(static_cast<std::uint32_t>(a.boneKeys.size()));
        meta.u32(static_cast<std::uint32_t>(a.spriteKeys.size()));
        auto writeTracks = [&](const std::vector<KeyTrack>& tracks, bool bone) {
            for (const auto& track : tracks) {
                check(!track.empty() && track.size() <= a.frames.size());
                meta.u32(static_cast<std::uint32_t>(track.size()));
                for (const auto& [frame, p] : track) {
                    check(frame < a.frames.size() && (!bone || p.has_value()));
                    meta.u32(static_cast<std::uint32_t>(frame));
                    meta.u32(p ? 1 : 0);
                    if (p) {
                        meta.pose(*p);
                    }
                    auto c = track.curve(frame);
                    check(static_cast<unsigned>(c.ease) <= 13 &&
                          static_cast<unsigned>(c.direction) <= 3);
                    check(c.x1 >= 0 && c.x1 <= 1 && c.x2 >= 0 && c.x2 <= 1 && std::isfinite(c.y1) &&
                          std::isfinite(c.y2) && std::abs(c.y1) <= 10 && std::abs(c.y2) <= 10);
                    meta.u32(static_cast<std::uint32_t>(c.ease));
                    meta.u32(static_cast<std::uint32_t>(c.direction));
                    meta.f32(c.x1);
                    meta.f32(c.y1);
                    meta.f32(c.x2);
                    meta.f32(c.y2);
                }
            }
        };
        writeTracks(a.boneKeys, true);
        writeTracks(a.spriteKeys, false);
    }
    w.blob(meta.data);
    return std::move(w.data);
}
std::uint64_t now() {
    return static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::seconds>(
                                          std::chrono::system_clock::now().time_since_epoch())
                                          .count());
}
} // namespace

std::vector<std::uint8_t> encodePayload(const Animation& a) {
    return payload(a);
}
std::vector<std::uint8_t> encode(const Animation& a, bool fast) {
    const auto raw = payload(a);
    uLongf size = compressBound(static_cast<uLong>(raw.size()));
    Bytes compressed(size);
    if (compress2(compressed.data(), &size, raw.data(), static_cast<uLong>(raw.size()),
                  fast ? Z_BEST_SPEED : Z_BEST_COMPRESSION) != Z_OK) {
        throw std::runtime_error("Compression failed");
    }
    compressed.resize(size);
    Writer header;
    header.u32(magic);
    header.u32(formatVersion);
    header.u32(static_cast<std::uint32_t>(raw.size()));
    header.u32(static_cast<std::uint32_t>(compressed.size()));
    header.data.insert(header.data.end(), compressed.begin(), compressed.end());
    return std::move(header.data);
}
Animation decode(std::span<const std::uint8_t> bytes) {
    Reader header{bytes};
    const auto signature = header.u32(), version = header.u32();
    check(signature == magic && version == formatVersion);
    const auto rawSize = header.u32(), packedSize = header.u32();
    check(rawSize >= 48 && rawSize <= maxPayload && packedSize == header.left() &&
          packedSize <= compressBound(rawSize));
    Bytes raw(rawSize);
    uLongf out = rawSize;
    uLong in = packedSize;
    check(uncompress2(raw.data(), &out, bytes.data() + 16, &in) == Z_OK && out == rawSize &&
          in == packedSize);
    return decodePayload(raw);
}
Animation decodePayload(std::span<const std::uint8_t> raw) {
    check(raw.size() >= 48 && raw.size() <= maxPayload);
    Reader r{raw};
    Animation a;
    a.builddate = r.u64();
    a.creationdate = r.u64();
    const auto loop = r.u32();
    check(loop <= 1);
    a.loop = loop != 0;
    a.fps = r.u32();
    a.width = r.u32();
    a.height = r.u32();
    const auto na = r.u32(), nb = r.u32(), ns = r.u32(), nf = r.u32();
    check(na <= maxAtlases && nb <= maxBones && ns <= maxSprites && nf > 0 && nf <= maxFrames);
    for (std::uint32_t i = 0; i < na; ++i) {
        Atlas t;
        t.path = r.name();
        t.width = r.u32();
        t.height = r.u32();
        a.atlases.push_back(std::move(t));
    }
    for (std::uint32_t i = 0; i < nb; ++i) {
        a.bones.push_back({r.name(), r.u32()});
    }
    for (std::uint32_t i = 0; i < ns; ++i) {
        Sprite s;
        s.name = r.name();
        s.atlas = r.u32();
        s.bone = r.u32();
        s.crop = {r.u32(), r.u32(), r.u32(), r.u32()};
        s.pivotX = r.f32();
        s.pivotY = r.f32();
        a.sprites.push_back(std::move(s));
    }
    check(std::uint64_t(nf) * (4 + 24ull * nb) <= maxPayload);
    auto count = r.u32();
    check(count <= nf);
    std::vector<Words> boneState(nb, words(Pose{})), spriteState(ns, words(Pose{}));
    std::vector<std::uint32_t> order;
    std::vector<bool> seen(std::max(nb, ns));
    std::uint32_t eventFrame = 0;
    std::uint64_t expanded = 0;
    auto append = [&](std::uint32_t until) {
        while (a.frames.size() < until) {
            expanded += 4 + 24ull * nb + 28ull * order.size();
            check(expanded <= maxPayload);
            Frame f;
            f.bones.reserve(nb);
            f.sprites.reserve(order.size());
            for (const auto& v : boneState) {
                f.bones.push_back(fromWords(v));
            }
            for (auto id : order) {
                f.sprites.push_back({id, fromWords(spriteState[id])});
            }
            a.frames.push_back(std::move(f));
        }
    };
    for (std::uint32_t i = 0; i < count; ++i) {
        auto gap = r.var();
        check((i == 0 || gap > 0) && gap < nf - eventFrame);
        eventFrame += gap;
        append(eventFrame);
        auto changes = r.var();
        check(changes <= nb);
        std::fill(seen.begin(), seen.end(), false);
        for (std::uint32_t j = 0; j < changes; ++j) {
            auto id = r.var();
            check(id < nb && !seen[id]);
            seen[id] = true;
            delta(r, boneState[id]);
        }
        auto changed = r.u8();
        check(changed <= 1);
        if (changed) {
            auto n = r.var();
            check(n <= ns);
            order.clear();
            std::fill(seen.begin(), seen.end(), false);
            for (std::uint32_t j = 0; j < n; ++j) {
                auto id = r.var();
                check(id < ns && !seen[id]);
                seen[id] = true;
                order.push_back(id);
            }
        }
        auto sprites = r.var();
        check(sprites <= ns);
        std::fill(seen.begin(), seen.end(), false);
        for (std::uint32_t j = 0; j < sprites; ++j) {
            auto id = r.var();
            check(id < ns && !seen[id]);
            seen[id] = true;
            delta(r, spriteState[id]);
        }
        check(changes || changed || sprites);
    }
    append(nf);
    {
        auto bytes = r.blob(maxPayload);
        if (!bytes.empty()) {
            Reader m{bytes};
            check(m.u32() == nb && m.u32() == ns);
            auto readTracks = [&](std::vector<KeyTrack>& tracks, std::uint32_t n, bool bone) {
                for (std::uint32_t i = 0; i < n; ++i) {
                    KeyTrack t;
                    const auto count = m.u32();
                    check(count > 0 && count <= nf && count <= m.left() / 32);
                    for (std::uint32_t j = 0; j < count; ++j) {
                        const auto frame = m.u32(), visible = m.u32();
                        check(frame < nf && visible <= 1 && (!bone || visible) &&
                              (t.empty() || frame > t.rbegin()->first));
                        t[frame] = visible ? std::optional<Pose>(m.pose()) : std::nullopt;
                        Curve c;
                        c.ease = static_cast<Ease>(m.u32());
                        c.direction = static_cast<Direction>(m.u32());
                        c.x1 = m.f32();
                        c.y1 = m.f32();
                        c.x2 = m.f32();
                        c.y2 = m.f32();
                        t.curves[frame] = c;
                    }
                    tracks.push_back(std::move(t));
                }
            };
            readTracks(a.boneKeys, nb, true);
            readTracks(a.spriteKeys, ns, false);
            check(m.left() == 0);
        }
    }
    check(r.left() == 0);
    // Apply the same semantic validation as the writer.
    payload(a);
    return a;
}
bool validAssetPath(const std::string& path) {
    if (path.empty() || path.size() > maxName || path.find_first_of("\\:") != std::string::npos) {
        return false;
    }
    for (unsigned char ch : path) {
        if (ch < 32 || ch == 127) {
            return false;
        }
    }
    std::size_t start = 0;
    while (true) {
        const auto end = path.find('/', start);
        const auto part = path.substr(start, end == std::string::npos ? end : end - start);
        if (part.empty() || part == "." || part == "..") {
            return false;
        }
        if (end == std::string::npos) {
            return true;
        }
        start = end + 1;
    }
}
void initialize(Animation& a) {
    if (!a.creationdate) {
        a.creationdate = now();
    }
    if (a.frames.empty()) {
        a.frames.resize(1);
        a.frames[0].bones.resize(a.bones.size());
    }
}
Crop trimCrop(Crop crop, std::span<const std::uint8_t> bgra, std::uint32_t width,
              std::uint32_t height) {
    check(width && height && width <= 8192 && height <= 8192 &&
          bgra.size() == std::size_t(width) * height * 4 && crop.width && crop.height &&
          crop.x <= width && crop.y <= height && crop.width <= width - crop.x &&
          crop.height <= height - crop.y);
    auto left = crop.x + crop.width, top = crop.y + crop.height, right = crop.x, bottom = crop.y;
    bool found = false;
    for (auto y = crop.y; y < crop.y + crop.height; ++y) {
        for (auto x = crop.x; x < crop.x + crop.width; ++x) {
            if (bgra[(std::size_t(y) * width + x) * 4 + 3] != 0) {
                found = true;
                left = std::min(left, x);
                top = std::min(top, y);
                right = std::max(right, x);
                bottom = std::max(bottom, y);
            }
        }
    }
    return found ? Crop{left, top, right - left + 1, bottom - top + 1} : crop;
}
Animation spriteSheet(Atlas atlas, std::uint32_t cw, std::uint32_t ch, std::uint32_t fps,
                      std::uint32_t count, bool loop) {
    check(cw && ch && cw <= atlas.width && ch <= atlas.height && atlas.width % cw == 0 &&
          atlas.height % ch == 0 && fps > 0 && fps <= 240);
    const auto columns = atlas.width / cw, rows = atlas.height / ch;
    if (count == 0) {
        count = columns * rows;
    }
    check(count <= columns * rows && count <= maxSprites);
    Animation a;
    a.creationdate = a.builddate = now();
    a.loop = loop;
    a.width = cw;
    a.height = ch;
    a.fps = fps;
    a.atlases.push_back(std::move(atlas));
    a.bones.push_back({"root", noBone});
    for (std::uint32_t i = 0; i < count; ++i) {
        a.sprites.push_back({"frame_" + std::to_string(i),
                             0,
                             0,
                             {(i % columns) * cw, (i / columns) * ch, cw, ch},
                             0,
                             0});
        a.frames.push_back({{Pose{}}, {{i, Pose{}}}});
    }
    return a;
}
} // namespace mag
