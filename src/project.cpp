#include "mag/project.hpp"
#include "mag/editor.hpp"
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
Tint tintAt(const Animation& a, const std::string& name, std::size_t frame) {
    auto it = a.tints.find(name);
    if (it == a.tints.end() || it->second.empty()) {
        return 0xffffff;
    }
    const auto& keys = it->second;
    auto hi = keys.upper_bound(frame);
    if (hi == keys.end()) {
        return keys.rbegin()->second;
    }
    std::size_t from = 0;
    Tint c = 0xffffff;
    if (hi != keys.begin()) {
        auto lo = std::prev(hi);
        from = lo->first;
        c = lo->second;
    }
    double t = double(frame - from) / double(hi->first - from);
    Tint out = 0;
    for (int shift : {0, 8, 16}) {
        out |= Tint(std::lround(
                   std::lerp(double((c >> shift) & 255), double((hi->second >> shift) & 255), t)))
               << shift;
    }
    return out;
}
bool validEmitter(const Emitter& e) {
    return e.rate >= 1 && e.rate <= 120 && e.life >= .05f && e.life <= 12 &&
           e.life * e.rate <= 256 && e.speed >= 0 && e.speed <= 4096 &&
           std::abs(e.direction) <= 360 && e.spread >= 0 && e.spread <= 360 &&
           std::abs(e.gravity) <= 4096 && e.start >= 0 && e.start <= 32 && e.end >= 0 &&
           e.end <= 32 && std::abs(e.spin) <= 1440 && e.opacity >= 0 && e.opacity <= 1;
}
void renameFX(Animation& a, bool bone, const std::string& old, const std::string& name) {
    if (old == name) {
        return;
    }
    auto rename = [&](auto& map) {
        if (auto n = map.extract(old); n) {
            n.key() = name;
            map.insert(std::move(n));
        }
    };
    if (bone) {
        rename(a.emitters);
    } else {
        rename(a.tints);
        for (auto& [_, e] : a.emitters) {
            if (e.sprite == old) {
                e.sprite = name;
            }
        }
    }
}
static bool hasName(const auto& list, const std::string& name) {
    return std::any_of(list.begin(), list.end(), [&](auto& x) { return x.name == name; });
}
void trimFX(Animation& a) {
    for (auto& [_, keys] : a.tints) {
        keys.erase(keys.lower_bound(a.frames.size()), keys.end());
    }
    std::erase_if(a.tints,
                  [&](auto& v) { return v.second.empty() || !hasName(a.sprites, v.first); });
    std::erase_if(a.emitters, [&](auto& v) {
        return !hasName(a.bones, v.first) || !hasName(a.sprites, v.second.sprite);
    });
}
// Analytic, prewarmed, bone-local simulation. No mutable playback state.
std::vector<Particle> particlesAt(const Animation& a, std::size_t frame) {
    std::vector<Particle> out;
    std::size_t base = 0;
    for (auto& [name, e] : a.emitters) {
        auto it = std::find_if(a.sprites.begin(), a.sprites.end(),
                               [&](auto& s) { return s.name == e.sprite; });
        auto b =
            std::find_if(a.bones.begin(), a.bones.end(), [&](auto& x) { return x.name == name; });
        if (b == a.bones.end() || it == a.sprites.end() || !validEmitter(e) || !a.fps) {
            continue;
        }
        int count = int(std::ceil(e.rate * e.life));
        double clock = double(frame) * e.rate / a.fps;
        int tick = int(std::floor(clock));
        for (int i = 0; i < count; ++i) {
            int id = tick - (tick % count - i + count) % count;
            float age = float((clock - id) / e.rate), u = age / e.life;
            if (u >= 1) {
                continue;
            }
            auto rnd = [&](int offset) {
                return float(((std::int64_t(id) + 4096) * offset + int(base) * 17) % 997) / 997.f;
            };
            float angle = (e.direction + e.spread * (rnd(613) - .5f)) * .01745329252f;
            float dist = age * e.speed * (.8f + .4f * rnd(317));
            float scale = std::lerp(e.start, e.end, u);
            out.push_back(
                {std::uint32_t(it - a.sprites.begin()),
                 std::uint32_t(b - a.bones.begin()),
                 base + std::size_t((id % count + count) % count),
                 {dist * std::cos(angle), dist * std::sin(angle) + .5f * e.gravity * age * age,
                  e.spin * age * .01745329252f, scale, scale, e.opacity * (1 - u)}});
        }
        base += count;
    }
    return out;
}

namespace {
using Bytes = std::vector<std::uint8_t>;
constexpr std::uint32_t magic = 0x5847414d, maxProject = 256 * 1024 * 1024, maxClips = 128;
constexpr std::uint32_t sourceMagic = 0x31435253, maxSources = 8192, maxSourcePath = 131072;
constexpr std::size_t maxSourceBlock = 16 * 1024 * 1024;
void check(bool ok, const char* message = "Invalid or oversized MAGX project") {
    if (!ok) {
        throw std::invalid_argument(message);
    }
}
struct Writer {
    Bytes data;
    void u32(std::uint32_t n) {
        check(data.size() <= maxProject - 4);
        for (int i = 0; i < 4; ++i) {
            data.push_back(static_cast<std::uint8_t>(n >> (i * 8)));
        }
    }
    void blob(std::span<const std::uint8_t> b) {
        check(b.size() <= maxProject);
        u32(static_cast<std::uint32_t>(b.size()));
        check(b.size() <= maxProject - data.size());
        data.insert(data.end(), b.begin(), b.end());
    }
    void str(const std::string& s) {
        check(s.size() <= 1024);
        blob({reinterpret_cast<const std::uint8_t*>(s.data()), s.size()});
    }
};
struct Reader {
    std::span<const std::uint8_t> data;
    std::size_t pos = 0;
    std::uint32_t u32() {
        check(data.size() - pos >= 4);
        std::uint32_t n = 0;
        for (int i = 0; i < 4; ++i) {
            n |= std::uint32_t(data[pos++]) << (i * 8);
        }
        return n;
    }
    std::span<const std::uint8_t> blob(std::size_t max) {
        auto n = u32();
        check(n <= max && n <= data.size() - pos);
        auto b = data.subspan(pos, n);
        pos += n;
        return b;
    }
    std::string str() {
        auto b = blob(1024);
        return std::string(b.begin(), b.end());
    }
};
Bytes readFile(const std::filesystem::path& path, std::size_t limit) {
    std::ifstream f(path, std::ios::binary | std::ios::ate);
    auto size = f.tellg();
    check(f && size >= 0 && size <= static_cast<std::streamoff>(limit),
          "File missing or too large");
    Bytes b(static_cast<std::size_t>(size));
    f.seekg(0);
    check(bool(f.read(reinterpret_cast<char*>(b.data()), static_cast<std::streamsize>(b.size()))),
          "File read failed");
    return b;
}
bool validName(const std::string& s) {
    return !s.empty() && s.size() <= 1024 &&
           std::none_of(s.begin(), s.end(), [](unsigned char c) { return c < 32 || c == 127; });
}
bool validSourcePath(const std::string& path) {
    return !path.empty() && path.size() <= maxSourcePath &&
           std::none_of(path.begin(), path.end(),
                        [](unsigned char c) { return c < 32 || c == 127; });
}
struct Mat {
    double a = 1, b = 0, c = 0, d = 1, x = 0, y = 0;
};
Mat local(const Pose& p) {
    double c = std::cos(p.rotation), s = std::sin(p.rotation);
    return {c * p.scaleX, s * p.scaleX, -s * p.scaleY, c * p.scaleY, p.x, p.y};
}
Mat mul(const Mat& p, const Mat& q) {
    return {p.a * q.a + p.c * q.b, p.b * q.a + p.d * q.b,       p.a * q.c + p.c * q.d,
            p.b * q.c + p.d * q.d, p.a * q.x + p.c * q.y + p.x, p.b * q.x + p.d * q.y + p.y};
}
Mat world(const Animation& a, const Frame& f, std::uint32_t id) {
    std::vector<std::uint32_t> chain;
    while (id != noBone) {
        check(chain.size() < a.bones.size(), "Invalid bone hierarchy");
        chain.push_back(id);
        id = a.bones.at(id).parent;
    }
    Mat m;
    for (auto it = chain.rbegin(); it != chain.rend(); ++it) {
        m = mul(m, local(f.bones.at(*it)));
    }
    return m;
}
float nearAngle(double value, float original) {
    return original + static_cast<float>(std::remainder(value - original, 6.283185307179586));
}
std::uint32_t le(std::span<const std::uint8_t> b, std::size_t offset, int n) {
    check(offset <= b.size() && std::size_t(n) <= b.size() - offset, "Truncated WAV");
    std::uint32_t v = 0;
    for (int i = 0; i < n; ++i) {
        v |= std::uint32_t(b[offset + i]) << (8 * i);
    }
    return v;
}
// MAGX stores identical rigs once. Bodies store a header, sparse events and authored keys.
Bytes compressBlock(std::span<const std::uint8_t> raw, bool fast) {
    check(raw.size() <= maxPayload);
    Writer w;
    w.u32(static_cast<std::uint32_t>(raw.size()));
    if (raw.empty()) {
        return w.data;
    }
    uLongf n = compressBound(static_cast<uLong>(raw.size()));
    w.data.resize(4 + n);
    check(compress2(w.data.data() + 4, &n, raw.data(), static_cast<uLong>(raw.size()),
                    fast ? Z_BEST_SPEED : Z_BEST_COMPRESSION) == Z_OK,
          "Compression failed");
    w.data.resize(4 + n);
    return w.data;
}
Bytes decompressBlock(std::span<const std::uint8_t> packed) {
    check(packed.size() >= 4);
    auto n = le(packed, 0, 4);
    check(n <= maxPayload);
    if (n == 0) {
        check(packed.size() == 4);
        return {};
    }
    Bytes raw(n);
    uLongf dest = n;
    uLong source = static_cast<uLong>(packed.size() - 4);
    check(uncompress2(raw.data(), &dest, packed.data() + 4, &source) == Z_OK && dest == n &&
              source == packed.size() - 4,
          "Invalid compressed block");
    return raw;
}
struct Parts {
    Bytes rig, body;
};
Parts splitAnimation(const Animation& a) {
    auto raw = encodePayload(a);
    check(raw.size() >= 48);
    std::size_t end = 48;
    auto skip = [&](std::size_t count, std::size_t tail) {
        for (std::size_t i = 0; i < count; ++i) {
            auto n = le(raw, end, 4);
            end += 4;
            check(n <= raw.size() - end && tail <= raw.size() - end - n);
            end += n + tail;
        }
    };
    skip(a.atlases.size(), 8);
    skip(a.bones.size(), 4);
    skip(a.sprites.size(), 32);
    Parts result;
    result.rig.assign(raw.begin() + 48, raw.begin() + end);
    result.body.assign(raw.begin(), raw.begin() + 48);
    result.body.insert(result.body.end(), raw.begin() + end, raw.end());
    return result;
}
Animation joinAnimation(std::span<const std::uint8_t> rig, std::span<const std::uint8_t> body) {
    check(body.size() >= 48 && rig.size() <= maxPayload - body.size());
    Bytes raw(body.begin(), body.begin() + 48);
    raw.insert(raw.end(), rig.begin(), rig.end());
    raw.insert(raw.end(), body.begin() + 48, body.end());
    return decodePayload(raw);
}
} // namespace

std::string uniqueClipName(const Project& p, std::string name) {
    if (!validName(name)) {
        name = "clip";
    }
    auto used = [&](const std::string& n) {
        return std::any_of(p.clips.begin(), p.clips.end(),
                           [&](const Clip& c) { return c.name == n; });
    };
    if (!used(name)) {
        return name;
    }
    if (name.size() > 1000) {
        name = "clip";
    }
    auto base = name;
    for (unsigned n = 2;; ++n) {
        name = base + "_" + std::to_string(n);
        if (!used(name)) {
            return name;
        }
    }
}
std::uint32_t defaultPoseSource(const Project& p) {
    for (std::uint32_t i = 0; i < p.clips.size(); ++i) {
        if (p.clips[i].name == defaultPoseName) {
            return i;
        }
    }
    for (std::uint32_t i = 0; i < p.clips.size(); ++i) {
        auto name = p.clips[i].name;
        for (auto& c : name) {
            if (c >= 'A' && c <= 'Z') {
                c += 'a' - 'A';
            }
        }
        if (name == "idle" &&
            (!p.clips[i].animation.bones.empty() || !p.clips[i].animation.sprites.empty())) {
            return i;
        }
    }
    return p.active;
}
std::uint32_t ensureDefaultPose(Project& p) {
    auto index = defaultPoseSource(p);
    if (p.clips.at(index).name == defaultPoseName) {
        return index;
    }
    check(p.clips.size() < maxClips, "No room for default pose");
    auto c = p.clips.at(index);
    c.name = defaultPoseName;
    auto& a = c.animation;
    // Restore authored frame zero before snapshotting, so baked constraints are not doubled.
    for (std::uint32_t i = 0; i < a.boneKeys.size(); ++i) {
        bakeTrack(a, {true, i}, a.boneKeys[i]);
    }
    for (std::uint32_t i = 0; i < a.spriteKeys.size(); ++i) {
        bakeTrack(a, {false, i}, a.spriteKeys[i]);
    }
    a.frames.resize(1);
    trimFX(a);
    a.loop = false;
    a.boneKeys.clear();
    a.spriteKeys.clear();
    for (std::uint32_t i = 0; i < a.bones.size(); ++i) {
        a.boneKeys.push_back({{0, poseAt(a, {true, i}, 0)}});
    }
    for (std::uint32_t i = 0; i < a.sprites.size(); ++i) {
        a.spriteKeys.push_back({{0, poseAt(a, {false, i}, 0)}});
    }
    for (auto it = c.ik.begin(); it != c.ik.end();) {
        auto key = it->second.find(0);
        if (key == it->second.end() || !key->second) {
            it = c.ik.erase(it);
        } else {
            auto pose = key->second;
            it->second = KeyTrack{{0, pose}};
            ++it;
        }
    }
    for (auto& mesh : c.meshes) {
        mesh = sampleMesh(mesh, 0);
        mesh.deformationKeys.clear();
    }
    for (auto& control : c.smart) {
        control.keys = {{0, smartValue(control, 0)}};
    }
    p.clips.push_back(std::move(c));
    return static_cast<std::uint32_t>(p.clips.size() - 1);
}
std::vector<std::uint8_t> encodeProject(const Project& p, bool fast) {
    check(!p.clips.empty() && p.clips.size() <= maxClips && p.active < p.clips.size());
    Writer w;
    w.u32(magic);
    w.u32(10);
    w.u32(p.active);
    w.u32(static_cast<std::uint32_t>(p.clips.size()));
    std::vector<Bytes> rigs, bodies;
    std::vector<std::uint32_t> rigIndices;
    std::uint64_t rawTotal = 0;
    for (const auto& c : p.clips) {
        auto parts = splitAnimation(c.animation);
        rawTotal += parts.rig.size() + parts.body.size();
        check(rawTotal <= maxProject);
        auto it = std::find(rigs.begin(), rigs.end(), parts.rig);
        auto id = static_cast<std::uint32_t>(it - rigs.begin());
        if (it == rigs.end()) {
            rigs.push_back(std::move(parts.rig));
        }
        rigIndices.push_back(id);
        bodies.push_back(compressBlock(parts.body, fast));
    }
    w.u32(static_cast<std::uint32_t>(rigs.size()));
    for (const auto& rig : rigs) {
        w.blob(compressBlock(rig, fast));
    }
    std::vector<std::string> names;
    std::size_t clipIndex = 0;
    for (const auto& c : p.clips) {
        check(validName(c.name) && std::find(names.begin(), names.end(), c.name) == names.end());
        names.push_back(c.name);
        check(std::isfinite(c.bpm) && c.bpm >= 20 && c.bpm <= 400);
        w.str(c.name);
        w.u32(std::bit_cast<std::uint32_t>(c.bpm));
        w.u32(rigIndices[clipIndex]);
        w.blob(bodies[clipIndex++]);
        Writer meta;
        meta.u32(c.sharedRig ? 1 : 0);
        check(c.ik.size() <= c.animation.bones.size());
        meta.u32(static_cast<std::uint32_t>(c.ik.size()));
        for (const auto& [tip, keys] : c.ik) {
            check(tip < c.animation.bones.size() && c.animation.bones[tip].parent != noBone &&
                  c.animation.bones[c.animation.bones[tip].parent].parent != noBone &&
                  !keys.empty() && keys.size() <= c.animation.frames.size());
            meta.u32(tip);
            meta.u32(static_cast<std::uint32_t>(keys.size()));
            for (const auto& [frame, pose] : keys) {
                check(frame < c.animation.frames.size());
                meta.u32(static_cast<std::uint32_t>(frame));
                meta.u32(pose ? 1 : 0);
                if (pose) {
                    check(std::isfinite(pose->x) && std::isfinite(pose->y) &&
                          std::abs(pose->x) <= 1000000 && std::abs(pose->y) <= 1000000);
                    meta.u32(std::bit_cast<std::uint32_t>(pose->x));
                    meta.u32(std::bit_cast<std::uint32_t>(pose->y));
                    meta.u32(pose->opacity > 0.5f ? 1 : 0);
                }
                auto curve = keys.curve(frame);
                check(static_cast<unsigned>(curve.ease) <= 13 &&
                      static_cast<unsigned>(curve.direction) <= 3 && curve.x1 >= 0 &&
                      curve.x1 <= 1 && curve.x2 >= 0 && curve.x2 <= 1 && std::isfinite(curve.y1) &&
                      std::isfinite(curve.y2) && std::abs(curve.y1) <= 10 &&
                      std::abs(curve.y2) <= 10);
                meta.u32(static_cast<std::uint32_t>(curve.ease));
                meta.u32(static_cast<std::uint32_t>(curve.direction));
                for (float v : {curve.x1, curve.y1, curve.x2, curve.y2}) {
                    meta.u32(std::bit_cast<std::uint32_t>(v));
                }
            }
        }
        check(c.meshes.size() <= c.animation.sprites.size());
        meta.u32(static_cast<std::uint32_t>(c.meshes.size()));
        std::vector<std::string> meshNames;
        for (const auto& m : c.meshes) {
            check(validMesh(c.animation, m) &&
                      std::find(meshNames.begin(), meshNames.end(), m.sprite) == meshNames.end(),
                  "Invalid mesh binding");
            meshNames.push_back(m.sprite);
            meta.str(m.sprite);
            meta.str(m.firstBone);
            meta.str(m.secondBone);
            meta.str(m.parent);
            meta.u32(m.divisions);
            meta.u32((m.vertical ? 1u : 0u) | (m.rigid ? 2u : 0u) |
                     (m.deformationKeys.empty() ? 0u : 4u));
            for (auto v : m.first) {
                meta.u32(std::bit_cast<std::uint32_t>(v));
            }
            for (auto v : m.second) {
                meta.u32(std::bit_cast<std::uint32_t>(v));
            }
            if (m.rigid) {
                meta.u32(std::bit_cast<std::uint32_t>(m.split));
            }
            auto vertices = m;
            initializeMeshVertices(vertices);
            meta.u32(static_cast<std::uint32_t>(vertices.vertices.size()));
            for (const auto& v : vertices.vertices) {
                for (float n : {v.offsetX, v.offsetY, v.weight}) {
                    meta.u32(std::bit_cast<std::uint32_t>(n));
                }
            }
            if (!m.deformationKeys.empty()) {
                meta.u32(static_cast<std::uint32_t>(m.deformationKeys.size()));
                for (const auto& [frame, points] : m.deformationKeys) {
                    meta.u32(static_cast<std::uint32_t>(frame));
                    for (const auto& v : points) {
                        meta.u32(std::bit_cast<std::uint32_t>(v.offsetX));
                        meta.u32(std::bit_cast<std::uint32_t>(v.offsetY));
                    }
                }
            }
        }
        if (!c.follows.empty()) {
            check(c.follows.size() <= c.animation.sprites.size());
            check(c.animation.spriteKeys.size() == c.animation.sprites.size(),
                  "Follow bindings require authored sprite tracks");
            meta.u32(0x314c4f46);
            meta.u32(static_cast<std::uint32_t>(c.follows.size()));
            std::vector<std::string> seen;
            for (const auto& f : c.follows) {
                check(validFollow(c.animation, f) &&
                          std::find(seen.begin(), seen.end(), f.sprite) == seen.end(),
                      "Invalid follow binding");
                seen.push_back(f.sprite);
                meta.str(f.sprite);
                meta.str(f.bone);
                meta.u32(std::bit_cast<std::uint32_t>(f.referenceX));
                meta.u32(std::bit_cast<std::uint32_t>(f.referenceY));
                meta.u32(f.horizontalOnly ? 1 : 0);
            }
        }
        if (!c.smart.empty()) {
            check(c.smart.size() <= 128 &&
                      c.animation.boneKeys.size() == c.animation.bones.size() &&
                      c.animation.spriteKeys.size() == c.animation.sprites.size(),
                  "Smart bones require authored tracks");
            Writer smart;
            smart.u32(static_cast<std::uint32_t>(c.smart.size()));
            std::vector<std::string> seen;
            for (const auto& control : c.smart) {
                check(validName(control.name) &&
                          std::find(seen.begin(), seen.end(), control.name) == seen.end() &&
                          (!isGlobalSquash(control) ||
                           (control.effects.empty() && control.driverBone.empty())) &&
                          control.effects.size() <= 1024 && !control.keys.empty() &&
                          control.keys.size() <= c.animation.frames.size(),
                      "Invalid smart bone");
                seen.push_back(control.name);
                smart.str(control.name);
                smart.u32(static_cast<std::uint32_t>(control.keys.size()));
                for (const auto& [frame, value] : control.keys) {
                    check(frame < c.animation.frames.size() && std::isfinite(value) && value >= 0 &&
                              value <= 1,
                          "Invalid smart bone key");
                    smart.u32(static_cast<std::uint32_t>(frame));
                    smart.u32(std::bit_cast<std::uint32_t>(value));
                }
                smart.u32(static_cast<std::uint32_t>(control.effects.size()));
                for (const auto& effect : control.effects) {
                    check(validName(effect.target) && effect.visibility <= 3 &&
                              (!effect.bone || effect.visibility == 0) &&
                              (effect.bone
                                   ? std::any_of(
                                         c.animation.bones.begin(), c.animation.bones.end(),
                                         [&](const auto& b) { return b.name == effect.target; })
                                   : std::any_of(
                                         c.animation.sprites.begin(), c.animation.sprites.end(),
                                         [&](const auto& a) { return a.name == effect.target; })),
                          "Invalid smart bone target");
                    smart.u32(effect.bone ? 1 : 0);
                    smart.str(effect.target);
                    smart.u32(effect.visibility);
                    if (effect.visibility == 3) {
                        check(std::isfinite(effect.rangeStart) && std::isfinite(effect.rangeEnd) &&
                                  effect.rangeStart >= 0 && effect.rangeEnd <= 1 &&
                                  effect.rangeStart < effect.rangeEnd,
                              "Invalid smart visibility interval");
                        smart.u32(std::bit_cast<std::uint32_t>(effect.rangeStart));
                        smart.u32(std::bit_cast<std::uint32_t>(effect.rangeEnd));
                    }
                    for (const auto& pose : {effect.delta, effect.reference}) {
                        for (float v : {pose.x, pose.y, pose.rotation, pose.scaleX, pose.scaleY,
                                        pose.opacity}) {
                            check(std::isfinite(v) && std::abs(v) <= 1000000,
                                  "Invalid smart bone pose");
                            smart.u32(std::bit_cast<std::uint32_t>(v));
                        }
                    }
                    check(effect.delta.scaleX >= 0.001f && effect.delta.scaleX <= 10 &&
                              effect.delta.scaleY >= 0.001f && effect.delta.scaleY <= 10 &&
                              effect.delta.opacity >= -1 && effect.delta.opacity <= 1 &&
                              effect.reference.opacity >= 0 && effect.reference.opacity <= 1,
                          "Invalid smart bone effect");
                }
            }
            // Optional driver extension inside SMT1; runtime readers skip the blob.
            if (std::any_of(c.smart.begin(), c.smart.end(),
                            [](const auto& control) { return !control.driverBone.empty(); })) {
                smart.u32(0x31565244); // DRV1
                smart.u32(static_cast<std::uint32_t>(c.smart.size()));
                for (const auto& control : c.smart) {
                    smart.u32(control.driverBone.empty() ? 0 : 1);
                    if (control.driverBone.empty()) {
                        continue;
                    }
                    check(control.driverAxis <= 2 && std::isfinite(control.driverNeutral) &&
                              std::isfinite(control.driverSpan) &&
                              std::abs(control.driverSpan) >= 0.0001f &&
                              std::any_of(
                                  c.animation.bones.begin(), c.animation.bones.end(),
                                  [&](const auto& b) { return b.name == control.driverBone; }),
                          "Invalid smart bone driver");
                    smart.str(control.driverBone);
                    smart.u32(control.driverAxis);
                    smart.u32(std::bit_cast<std::uint32_t>(control.driverNeutral));
                    smart.u32(std::bit_cast<std::uint32_t>(control.driverSpan));
                }
            }
            meta.u32(0x31544d53); // SMT1: editor-only smart bone data
            meta.blob(smart.data);
        }
        if (!c.springs.empty()) {
            check(c.springs.size() <= c.animation.bones.size());
            meta.u32(0x31525053); // SPR1
            meta.u32(static_cast<std::uint32_t>(c.springs.size()));
            std::vector<std::string> seen;
            for (const auto& spring : c.springs) {
                check(validSpring(c.animation, spring) &&
                          std::find(seen.begin(), seen.end(), spring.bone) == seen.end(),
                      "Invalid spring constraint");
                seen.push_back(spring.bone);
                meta.str(spring.bone);
                for (float v : {spring.frequency, spring.damping, spring.maxAngle, spring.length,
                                spring.direction}) {
                    meta.u32(std::bit_cast<std::uint32_t>(v));
                }
            }
        }
        auto& fx = c.animation;
        if (!fx.emitters.empty() || !fx.tints.empty()) {
            meta.u32(0x3158464d); // MFX1
            check(fx.emitters.size() <= 32 && fx.tints.size() <= fx.sprites.size());
            meta.u32(std::uint32_t(fx.emitters.size()));
            for (auto& [bone, e] : fx.emitters) {
                check(hasName(fx.bones, bone) && hasName(fx.sprites, e.sprite) && validEmitter(e),
                      "Invalid particle emitter");
                meta.str(bone);
                meta.str(e.sprite);
                for (float v : {e.rate, e.life, e.speed, e.direction, e.spread, e.gravity, e.start,
                                e.end, e.spin, e.opacity}) {
                    meta.u32(std::bit_cast<std::uint32_t>(v));
                }
            }
            meta.u32(std::uint32_t(fx.tints.size()));
            for (auto& [sprite, keys] : fx.tints) {
                check(hasName(fx.sprites, sprite) && !keys.empty());
                meta.str(sprite);
                meta.u32(std::uint32_t(keys.size()));
                for (auto [f, rgb] : keys) {
                    check(f < fx.frames.size() && rgb <= 0xffffff);
                    meta.u32(std::uint32_t(f));
                    meta.u32(rgb);
                }
            }
        }
        rawTotal += meta.data.size();
        check(rawTotal <= maxProject);
        w.blob(compressBlock(meta.data, fast));
    }
    if (!p.textureSources.empty()) {
        check(p.textureSources.size() <= maxSources, "Too many source paths");
        Writer sources;
        sources.u32(static_cast<std::uint32_t>(p.textureSources.size()));
        for (const auto& [name, path] : p.textureSources) {
            check(validAssetPath(name) && validSourcePath(path), "Invalid texture source path");
            sources.str(name);
            sources.blob({reinterpret_cast<const std::uint8_t*>(path.data()), path.size()});
            check(sources.data.size() <= maxSourceBlock, "Texture source metadata too large");
        }
        check(rawTotal + sources.data.size() <= maxProject);
        w.u32(sourceMagic);
        w.blob(compressBlock(sources.data, fast));
    }
    if (!p.spriteBounds.empty()) {
        check(p.spriteBounds.size() <= 10000, "Too many sprite bounds");
        Writer bounds;
        bounds.u32(static_cast<std::uint32_t>(p.spriteBounds.size()));
        for (const auto& [name, rect] : p.spriteBounds) {
            check(validName(name) && rect[2] > 0 && rect[3] > 0, "Invalid sprite bounds");
            bounds.str(name);
            for (float v : rect) {
                check(std::isfinite(v) && std::abs(v) <= 1000000, "Invalid sprite bounds");
                bounds.u32(std::bit_cast<std::uint32_t>(v));
            }
        }
        w.u32(0x31444e42); // BND1, optional editor-only local sprite bounds
        w.blob(compressBlock(bounds.data, fast));
    }
    return std::move(w.data);
}
Project decodeProject(std::span<const std::uint8_t> b) {
    check(b.size() >= 4 && b.size() <= maxProject);
    Reader r{b};
    check(r.u32() == magic && r.u32() == 10,
          "Unsupported BIN format. This editor accepts MAGX only.");
    Project p;
    p.active = r.u32();
    auto count = r.u32();
    check(count > 0 && count <= maxClips && p.active < count);
    std::vector<Bytes> rigs;
    {
        auto n = r.u32();
        check(n > 0 && n <= count);
        std::uint64_t rigTotal = 0;
        for (unsigned i = 0; i < n; ++i) {
            auto block = r.blob(maxPayload + 1024 * 1024);
            check(block.size() >= 4);
            rigTotal += le(block, 0, 4);
            check(rigTotal <= maxProject);
            rigs.push_back(decompressBlock(block));
        }
    }
    std::uint64_t rawTotal = 0;
    for (unsigned i = 0; i < count; ++i) {
        auto name = r.str();
        float bpm = std::bit_cast<float>(r.u32());
        check(validName(name) && uniqueClipName(p, name) == name && std::isfinite(bpm) &&
              bpm >= 20 && bpm <= 400);
        auto rig = r.u32();
        check(rig < rigs.size());
        auto block = r.blob(maxPayload + 1024 * 1024);
        check(block.size() >= 4);
        rawTotal += rigs[rig].size() + le(block, 0, 4);
        check(rawTotal <= maxProject);
        auto body = decompressBlock(block);
        Clip clip{std::move(name), joinAnimation(rigs[rig], body), bpm};
        auto packedMetadata = r.blob(maxPayload + 1024 * 1024);
        check(packedMetadata.size() >= 4);
        rawTotal += le(packedMetadata, 0, 4);
        check(rawTotal <= maxProject);
        auto metadata = decompressBlock(packedMetadata);
        Reader reader{metadata};
        {
            auto shared = reader.u32();
            check(shared <= 1);
            clip.sharedRig = shared != 0;
            auto count = reader.u32();
            check(count <= clip.animation.bones.size());
            for (unsigned j = 0; j < count; ++j) {
                auto tip = reader.u32(), n = reader.u32();
                check(tip < clip.animation.bones.size() && !clip.ik.contains(tip) && n > 0 &&
                      n <= clip.animation.frames.size());
                KeyTrack keys;
                for (unsigned k = 0; k < n; ++k) {
                    auto frame = reader.u32(), visible = reader.u32();
                    check(frame < clip.animation.frames.size() && visible <= 1 &&
                          (keys.empty() || frame > keys.rbegin()->first));
                    if (visible) {
                        Pose target;
                        target.x = std::bit_cast<float>(reader.u32());
                        target.y = std::bit_cast<float>(reader.u32());
                        auto flip = reader.u32();
                        check(flip <= 1);
                        target.opacity = float(flip);
                        keys[frame] = target;
                    } else {
                        keys[frame] = std::nullopt;
                    }
                    Curve curve;
                    curve.ease = static_cast<Ease>(reader.u32());
                    curve.direction = static_cast<Direction>(reader.u32());
                    curve.x1 = std::bit_cast<float>(reader.u32());
                    curve.y1 = std::bit_cast<float>(reader.u32());
                    curve.x2 = std::bit_cast<float>(reader.u32());
                    curve.y2 = std::bit_cast<float>(reader.u32());
                    keys.curves[frame] = curve;
                }
                clip.ik.emplace(tip, std::move(keys));
            }
        }
        {
            auto count = reader.u32();
            check(count <= clip.animation.sprites.size());
            for (unsigned j = 0; j < count; ++j) {
                MeshBinding m;
                m.sprite = reader.str();
                m.firstBone = reader.str();
                m.secondBone = reader.str();
                m.parent = reader.str();
                m.divisions = reader.u32();
                auto vertical = reader.u32();
                check(vertical <= 7 && ((vertical & 6) != 6));
                m.vertical = (vertical & 1) != 0;
                m.rigid = (vertical & 2) != 0;
                for (auto& v : m.first) {
                    v = std::bit_cast<float>(reader.u32());
                }
                for (auto& v : m.second) {
                    v = std::bit_cast<float>(reader.u32());
                }
                if (m.rigid) {
                    m.split = std::bit_cast<float>(reader.u32());
                }
                {
                    auto n = reader.u32();
                    check(m.divisions >= 2 && m.divisions <= 32 && n == (m.divisions + 1) * 2);
                    m.vertices.resize(n);
                    for (auto& v : m.vertices) {
                        v.offsetX = std::bit_cast<float>(reader.u32());
                        v.offsetY = std::bit_cast<float>(reader.u32());
                        v.weight = std::bit_cast<float>(reader.u32());
                    }
                }
                if (vertical & 4) {
                    auto n = reader.u32();
                    check(n > 0 && n <= clip.animation.frames.size());
                    for (unsigned k = 0; k < n; ++k) {
                        auto frame = reader.u32();
                        check(frame < clip.animation.frames.size() &&
                              (m.deformationKeys.empty() ||
                               frame > m.deformationKeys.rbegin()->first));
                        auto points = m.vertices;
                        for (auto& v : points) {
                            v.offsetX = std::bit_cast<float>(reader.u32());
                            v.offsetY = std::bit_cast<float>(reader.u32());
                        }
                        m.deformationKeys.emplace(frame, std::move(points));
                    }
                }
                check(validMesh(clip.animation, m), "Invalid mesh binding");
                clip.meshes.push_back(std::move(m));
            }
        }
        if (metadata.size() - reader.pos >= 4 && le(metadata, reader.pos, 4) == 0x314c4f46) {
            reader.u32();
            auto n = reader.u32();
            check(n > 0 && n <= clip.animation.sprites.size());
            for (unsigned j = 0; j < n; ++j) {
                FollowBinding f;
                f.sprite = reader.str();
                f.bone = reader.str();
                f.referenceX = std::bit_cast<float>(reader.u32());
                f.referenceY = std::bit_cast<float>(reader.u32());
                auto axis = reader.u32();
                check(axis <= 1);
                f.horizontalOnly = axis != 0;
                check(validFollow(clip.animation, f) &&
                          std::none_of(clip.follows.begin(), clip.follows.end(),
                                       [&](const auto& x) { return x.sprite == f.sprite; }),
                      "Invalid follow binding");
                clip.follows.push_back(std::move(f));
            }
        }
        if (metadata.size() - reader.pos >= 4 && le(metadata, reader.pos, 4) == 0x31544d53) {
            check(reader.u32() == 0x31544d53, "Unknown clip metadata");
            Reader smart{reader.blob(maxPayload)};
            auto n = smart.u32();
            check(n > 0 && n <= 128);
            for (unsigned j = 0; j < n; ++j) {
                SmartControl control;
                control.name = smart.str();
                control.keys.clear();
                auto keys = smart.u32();
                check(keys > 0 && keys <= clip.animation.frames.size());
                for (unsigned k = 0; k < keys; ++k) {
                    auto frame = smart.u32();
                    auto value = std::bit_cast<float>(smart.u32());
                    check(frame < clip.animation.frames.size() &&
                          (control.keys.empty() || frame > control.keys.rbegin()->first));
                    control.keys.emplace(frame, value);
                }
                auto effects = smart.u32();
                check((!isGlobalSquash(control) || effects == 0) && effects <= 1024);
                for (unsigned k = 0; k < effects; ++k) {
                    SmartEffect effect;
                    auto type = smart.u32();
                    check(type <= 1);
                    effect.bone = type != 0;
                    effect.target = smart.str();
                    effect.visibility = smart.u32();
                    if (effect.visibility == 3) {
                        effect.rangeStart = std::bit_cast<float>(smart.u32());
                        effect.rangeEnd = std::bit_cast<float>(smart.u32());
                    }
                    for (auto* pose : {&effect.delta, &effect.reference}) {
                        for (auto* channel : {&pose->x, &pose->y, &pose->rotation, &pose->scaleX,
                                              &pose->scaleY, &pose->opacity}) {
                            *channel = std::bit_cast<float>(smart.u32());
                        }
                    }
                    control.effects.push_back(std::move(effect));
                }
                clip.smart.push_back(std::move(control));
            }
            if (smart.pos != smart.data.size()) {
                check(smart.u32() == 0x31565244 && smart.u32() == n, "Invalid smart drivers");
                for (auto& control : clip.smart) {
                    auto present = smart.u32();
                    check(present <= 1);
                    if (present) {
                        control.driverBone = smart.str();
                        control.driverAxis = smart.u32();
                        control.driverNeutral = std::bit_cast<float>(smart.u32());
                        control.driverSpan = std::bit_cast<float>(smart.u32());
                        check(control.driverAxis <= 2 && std::isfinite(control.driverNeutral) &&
                              std::isfinite(control.driverSpan) &&
                              std::abs(control.driverSpan) >= 0.0001f);
                    }
                }
            }
            check(smart.pos == smart.data.size());
        }
        if (metadata.size() - reader.pos >= 4 && le(metadata, reader.pos, 4) == 0x31525053) {
            reader.u32();
            auto n = reader.u32();
            check(n > 0 && n <= clip.animation.bones.size());
            for (unsigned j = 0; j < n; ++j) {
                SpringBinding spring;
                spring.bone = reader.str();
                for (auto* v : {&spring.frequency, &spring.damping, &spring.maxAngle,
                                &spring.length, &spring.direction}) {
                    *v = std::bit_cast<float>(reader.u32());
                }
                check(validSpring(clip.animation, spring) &&
                          std::none_of(clip.springs.begin(), clip.springs.end(),
                                       [&](const auto& x) { return x.bone == spring.bone; }),
                      "Invalid spring constraint");
                clip.springs.push_back(std::move(spring));
            }
        }
        if (reader.pos < metadata.size()) {
            check(reader.u32() == 0x3158464d);
            auto& fx = clip.animation;
            auto n = reader.u32();
            check(n <= 32);
            while (n--) {
                auto bone = reader.str();
                Emitter e;
                e.sprite = reader.str();
                for (float* v : {&e.rate, &e.life, &e.speed, &e.direction, &e.spread, &e.gravity,
                                 &e.start, &e.end, &e.spin, &e.opacity}) {
                    *v = std::bit_cast<float>(reader.u32());
                }
                check(validEmitter(e) && hasName(fx.bones, bone) && hasName(fx.sprites, e.sprite) &&
                      fx.emitters.emplace(bone, e).second);
            }
            n = reader.u32();
            check(n <= fx.sprites.size());
            while (n--) {
                auto sprite = reader.str();
                auto k = reader.u32();
                check(k && k <= fx.frames.size() && hasName(fx.sprites, sprite) &&
                      !fx.tints.contains(sprite));
                auto& keys = fx.tints[sprite];
                while (k--) {
                    auto f = reader.u32();
                    auto rgb = reader.u32();
                    check(f < fx.frames.size() && rgb <= 0xffffff && keys.emplace(f, rgb).second);
                }
            }
        }
        check(reader.pos == metadata.size());
        p.clips.push_back(std::move(clip));
    }
    if (b.size() - r.pos >= 4 && le(b, r.pos, 4) == sourceMagic) {
        r.u32();
        auto packed = r.blob(maxSourceBlock + 1024 * 1024);
        check(packed.size() >= 4 && le(packed, 0, 4) <= maxSourceBlock &&
              rawTotal + le(packed, 0, 4) <= maxProject);
        auto raw = decompressBlock(packed);
        Reader sources{raw};
        auto count = sources.u32();
        check(count > 0 && count <= maxSources);
        for (unsigned i = 0; i < count; ++i) {
            auto name = sources.str();
            auto bytes = sources.blob(maxSourcePath);
            std::string path(bytes.begin(), bytes.end());
            check(validAssetPath(name) && validSourcePath(path) && !p.textureSources.contains(name),
                  "Invalid texture source directory");
            p.textureSources.emplace(std::move(name), std::move(path));
        }
        check(sources.pos == raw.size());
    }
    if (r.pos != b.size()) {
        check(r.u32() == 0x31444e42, "Unknown project metadata");
        auto raw = decompressBlock(r.blob(16 * 1024 * 1024));
        Reader bounds{raw};
        auto count = bounds.u32();
        check(count > 0 && count <= 10000);
        for (unsigned i = 0; i < count; ++i) {
            auto name = bounds.str();
            SpriteBounds rect{};
            for (auto& v : rect) {
                v = std::bit_cast<float>(bounds.u32());
            }
            check(!p.spriteBounds.contains(name), "Duplicate sprite bounds");
            p.spriteBounds.emplace(std::move(name), rect);
        }
        check(bounds.pos == raw.size());
    }
    check(r.pos == b.size());
    (void)encodeProject(p, true); // Validate editor metadata as well.
    return p;
}
Project importProject(const std::filesystem::path& path) {
    return decodeProject(readFile(path, maxProject));
}
static void bakeIKAndSquash(Animation& a, const std::map<std::uint32_t, KeyTrack>& ik,
                            const std::vector<SmartControl>& smart,
                            const std::vector<FollowBinding>& follows);
void exportProject(const std::filesystem::path& path, const Project& p) {
    auto copy = p;
    auto now = static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::seconds>(
                                              std::chrono::system_clock::now().time_since_epoch())
                                              .count());
    for (auto& c : copy.clips) {
        c.animation.builddate = now;
        if (!c.animation.creationdate) {
            c.animation.creationdate = now;
        }
    }
    for (auto& clip : copy.clips) {
        bakeSmart(clip);
        bakeIKAndSquash(clip.animation, clip.ik, clip.smart, clip.follows);
        if (clip.smart.empty()) {
            bakeFollows(clip.animation, clip.follows);
        } else {
            for (auto& frame : clip.animation.frames) {
                applyFollows(clip.animation, frame, clip.follows);
            }
        }
    }
    auto b = encodeProject(copy);
    std::ofstream f(path, std::ios::binary | std::ios::trunc);
    f.write(reinterpret_cast<const char*>(b.data()), static_cast<std::streamsize>(b.size()));
    f.close();
    check(bool(f), "Could not write combined BIN");
}
static void fitSegment(Pose& joint, const Pose& child, double dx, double dy) {
    double bx = child.x * joint.scaleX, by = child.y * joint.scaleY;
    const double length = std::hypot(bx, by);
    check(length > 1e-5, "IK bones must have nonzero lengths");
    const double distance = std::hypot(dx, dy);
    // Prefer changing length along the limb's dominant axis without changing
    // its thickness. Fall back to uniform scale for very short diagonal limbs.
    if (std::abs(by) >= std::abs(bx) && distance > std::abs(bx)) {
        joint.scaleY *= static_cast<float>(std::sqrt(distance * distance - bx * bx) / std::abs(by));
    } else if (std::abs(bx) > std::abs(by) && distance > std::abs(by)) {
        joint.scaleX *= static_cast<float>(std::sqrt(distance * distance - by * by) / std::abs(bx));
    } else {
        const float scale = static_cast<float>(std::max(distance / length, 1e-5));
        joint.scaleX *= scale;
        joint.scaleY *= scale;
    }
    bx = child.x * joint.scaleX;
    by = child.y * joint.scaleY;
    if (distance > 1e-8) {
        joint.rotation = nearAngle(std::atan2(dy, dx) - std::atan2(by, bx), joint.rotation);
    }
}

static IKResult solveFrame(const Animation& a, const Frame& f, std::uint32_t tip, float targetX,
                           float targetY, bool reverse) {
    check(std::isfinite(targetX) && std::isfinite(targetY), "Invalid IK target");
    auto mid = a.bones.at(tip).parent;
    check(mid != noBone, "Select an end joint with two ancestors");
    auto root = a.bones.at(mid).parent;
    check(root != noBone, "Select an end joint with two ancestors");
    auto p = f.bones.at(root), q = f.bones.at(mid), e = f.bones.at(tip);
    if (a.bones[tip].name.ends_with(" [Single IK]")) {
        // Moho may target an independent one-segment bone. Aim only that
        // segment; never rotate the artificial rig root or its other children.
        auto m = world(a, f, root);
        const double det = m.a * m.d - m.b * m.c;
        check(std::abs(det) > 1e-10, "IK parent transform is singular");
        const double wx = targetX - m.x, wy = targetY - m.y;
        const double dx = (m.d * wx - m.c * wy) / det - q.x,
                     dy = (-m.b * wx + m.a * wy) / det - q.y;
        // Keep the Single IK suffix so earlier editors still aim the segment.
        if (a.bones[tip].name.ends_with(" [Elastic] [Single IK]")) {
            fitSegment(q, e, dx, dy);
            return {p, q, std::hypot(dx, dy) > 1e-8};
        }
        const double bx = e.x * q.scaleX, by = e.y * q.scaleY;
        const double length = std::hypot(bx, by), distance = std::hypot(dx, dy);
        check(length > 1e-5, "IK bone must have nonzero length");
        if (distance > 1e-8) {
            q.rotation = nearAngle(std::atan2(dy, dx) - std::atan2(by, bx), q.rotation);
        }
        return {p, q, std::abs(distance - length) < 1e-4};
    }
    check(std::abs(p.scaleX) > 0.00001f && std::abs(p.scaleY) > 0.00001f,
          "IK upper-bone scale must be nonzero");
    auto m = world(a, f, a.bones[root].parent);
    auto det = m.a * m.d - m.b * m.c;
    check(std::abs(det) > 1e-10, "IK parent transform is singular");
    double wx = targetX - m.x, wy = targetY - m.y;
    double x = (m.d * wx - m.c * wy) / det - p.x, y = (-m.b * wx + m.a * wy) / det - p.y;
    if (p.scaleX < 0 || std::abs(p.scaleX - p.scaleY) >= 0.00001f) {
        // For nonuniform or reflected upper scale, the usual cosine law
        // doesn't apply. Search the chosen bend branch in local coordinates,
        // then rotate the upper bone to aim the resulting endpoint.
        const double bx = e.x * q.scaleX, by = e.y * q.scaleY;
        check(std::hypot(q.x, q.y) > 1e-5 && std::hypot(bx, by) > 1e-5,
              "IK bones must have nonzero lengths");
        const double base = std::atan2(q.y, q.x) - std::atan2(by, bx);
        const double distance = std::hypot(x, y);
        const double pi = 3.141592653589793;
        const double sign = reverse ? -1 : 1;
        auto vector = [&](double t) {
            const double angle = base + sign * t, c = std::cos(angle), s = std::sin(angle);
            return std::pair{p.scaleX * (q.x + c * bx - s * by),
                             p.scaleY * (q.y + s * bx + c * by)};
        };
        auto error = [&](double t) {
            auto [vx, vy] = vector(t);
            return std::hypot(vx, vy) - distance;
        };
        double best = 0, bestError = std::abs(error(0));
        double previous = error(0);
        double preferred = std::abs(std::remainder(q.rotation - base, 2 * pi));
        double closestRoot = std::numeric_limits<double>::infinity();
        constexpr unsigned steps = 96;
        for (unsigned i = 1; i <= steps; ++i) {
            const double t = pi * i / steps, err = error(t);
            if (std::abs(err) < bestError) {
                best = t;
                bestError = std::abs(err);
            }
            if ((previous <= 0 && err >= 0) || (previous >= 0 && err <= 0)) {
                double lo = pi * (i - 1) / steps, hi = t, left = previous;
                for (unsigned k = 0; k < 32; ++k) {
                    double mid = (lo + hi) / 2, value = error(mid);
                    if ((left <= 0 && value >= 0) || (left >= 0 && value <= 0)) {
                        hi = mid;
                    } else {
                        lo = mid;
                        left = value;
                    }
                }
                double rootAngle = (lo + hi) / 2;
                if (std::abs(rootAngle - preferred) < closestRoot) {
                    closestRoot = std::abs(rootAngle - preferred);
                    best = rootAngle;
                    bestError = std::abs(error(best));
                }
            }
            previous = err;
        }
        auto [vx, vy] = vector(best);
        q.rotation = nearAngle(base + sign * best, q.rotation);
        if (distance > 1e-8 && std::hypot(vx, vy) > 1e-8) {
            p.rotation = nearAngle(std::atan2(y, x) - std::atan2(vy, vx), p.rotation);
        }
        return {p, q, bestError < 0.001};
    }
    double ax = q.x * p.scaleX, ay = q.y * p.scaleX, bx = e.x * q.scaleX * p.scaleX,
           by = e.y * q.scaleY * p.scaleX;
    double l1 = std::hypot(ax, ay), l2 = std::hypot(bx, by);
    check(l1 > 1e-5 && l2 > 1e-5, "IK bones must have nonzero lengths");
    double distance = std::hypot(x, y);
    // Opt-in stretch for two-link arm chains. Keep the upper joint (and sleeve)
    // at its authored scale; extend the lower joint along its dominant axis.
    if (a.bones[tip].name.ends_with(" [Stretch IK]") && distance > l1 + l2) {
        const double needed = distance - l1;
        if (std::abs(by) >= std::abs(bx)) {
            q.scaleY *= static_cast<float>(std::sqrt(std::max(0.0, needed * needed - bx * bx)) /
                                           std::abs(by));
            by = e.y * q.scaleY * p.scaleX;
        } else {
            q.scaleX *= static_cast<float>(std::sqrt(std::max(0.0, needed * needed - by * by)) /
                                           std::abs(bx));
            bx = e.x * q.scaleX * p.scaleX;
        }
        l2 = std::hypot(bx, by);
    }
    double clamped = std::clamp(distance, std::abs(l1 - l2), l1 + l2);
    double bend =
        std::acos(std::clamp((clamped * clamped - l1 * l1 - l2 * l2) / (2 * l1 * l2), -1.0, 1.0));
    if (reverse) {
        bend = -bend;
    }
    double direction = distance > 1e-8 ? std::atan2(y, x) : p.rotation + std::atan2(ay, ax);
    double upper = direction - std::atan2(l2 * std::sin(bend), l1 + l2 * std::cos(bend));
    p.rotation = nearAngle(upper - std::atan2(ay, ax), p.rotation);
    q.rotation = nearAngle(bend + std::atan2(ay, ax) - std::atan2(by, bx), q.rotation);
    return {p, q, std::abs(distance - clamped) < 1e-4};
}
IKResult solveIK(const Animation& a, std::size_t frame, std::uint32_t tip, float x, float y,
                 bool reverse) {
    return solveFrame(a, a.frames.at(frame), tip, x, y, reverse);
}
float smartValue(const SmartControl& control, std::size_t frame) {
    auto next = control.keys.upper_bound(frame);
    if (next == control.keys.begin()) {
        return smartNeutral(control);
    }
    auto prev = std::prev(next);
    if (next == control.keys.end() || prev->first == frame) {
        return prev->second;
    }
    const float u = float(frame - prev->first) / float(next->first - prev->first);
    return std::lerp(prev->second, next->second, u * u * (3 - 2 * u));
}

float smartDriverValue(const Animation& a, const Frame& f, const SmartControl& control,
                       std::size_t frame) {
    if (control.driverBone.empty()) {
        return smartValue(control, frame);
    }
    auto it = std::find_if(a.bones.begin(), a.bones.end(),
                           [&](const auto& b) { return b.name == control.driverBone; });
    if (it == a.bones.end() || std::abs(control.driverSpan) < 0.0001f) {
        return 0;
    }
    const auto& p = f.bones.at(it - a.bones.begin());
    const float channel = control.driverAxis == 0   ? p.x
                          : control.driverAxis == 1 ? p.y
                                                    : p.rotation;
    return std::clamp((channel - control.driverNeutral) / control.driverSpan, -1.0f, 1.0f);
}
// A pulse belongs to its peak key, including the approach and release.
// Hash the timeline index directly so evaluation order and playback speed never matter.
static std::size_t randomDialTarget(const SmartControl& dial, std::size_t frame, bool preview) {
    auto next = dial.keys.upper_bound(frame);
    auto seed = frame;
    if (!preview) {
        if (next != dial.keys.begin() && std::prev(next)->second == 1.0f) {
            seed = std::prev(next)->first;
        } else if (next != dial.keys.end() && next->second == 1.0f) {
            seed = next->first;
        } else if (next != dial.keys.begin()) {
            seed = std::prev(next)->first;
        }
    }
    auto x = static_cast<std::uint32_t>(seed) + 0x9e3779b9u;
    x = (x ^ (x >> 16)) * 0x7feb352du;
    x = (x ^ (x >> 15)) * 0x846ca68bu;
    return (x ^ (x >> 16)) % dial.effects.size();
}

void applySmart(const Animation& a, Frame& f, const std::vector<SmartControl>& controls,
                std::size_t frame, int previewControl, float previewValue) {
    // Sample all driver channels before applying effects, avoiding order-dependent feedback.
    std::vector<float> values;
    values.reserve(controls.size());
    for (std::size_t i = 0; i < controls.size(); ++i) {
        values.push_back(static_cast<int>(i) == previewControl
                             ? previewValue
                             : smartDriverValue(a, f, controls[i], frame));
    }
    // Apply neutral switch states first: a different inactive dial should
    // never reset a switch variant shown by an active master/child dial.
    std::vector<std::size_t> order;
    order.reserve(controls.size());
    for (std::size_t i = 0; i < controls.size(); ++i) {
        if (values[i] == 0) {
            order.push_back(i);
        }
    }
    for (std::size_t i = 0; i < controls.size(); ++i) {
        if (values[i] != 0) {
            order.push_back(i);
        }
    }
    for (auto i : order) {
        const auto& control = controls[i];
        if (isGlobalSquash(control)) {
            continue;
        }
        const bool random = control.name.ends_with(" [Random]") && !control.effects.empty();
        const auto selected =
            random ? randomDialTarget(control, frame, static_cast<int>(i) == previewControl) : 0;
        for (std::size_t j = 0; j < control.effects.size(); ++j) {
            const auto& effect = control.effects[j];
            const float amount = random && j != selected ? 0.0f : values[i];
            const float value = std::clamp(
                amount, effect.visibility == 0 && !control.driverBone.empty() ? -1.0f : 0.0f, 1.0f);
            if (value == 0 && effect.visibility == 0) {
                continue;
            }
            Pose* pose = nullptr;
            if (effect.bone) {
                auto it = std::find_if(a.bones.begin(), a.bones.end(),
                                       [&](const auto& b) { return b.name == effect.target; });
                if (it != a.bones.end()) {
                    pose = &f.bones[it - a.bones.begin()];
                }
            } else {
                auto def = std::find_if(a.sprites.begin(), a.sprites.end(),
                                        [&](const auto& s) { return s.name == effect.target; });
                if (def == a.sprites.end()) {
                    continue;
                }
                auto id = static_cast<std::uint32_t>(def - a.sprites.begin());
                auto it = std::find_if(f.sprites.begin(), f.sprites.end(),
                                       [&](const auto& p) { return p.sprite == id; });
                const bool inRange =
                    effect.visibility == 3 && value >= effect.rangeStart &&
                    (value < effect.rangeEnd || (value == 1 && effect.rangeEnd == 1));
                if (effect.visibility == 3 && !inRange) {
                    if (it != f.sprites.end()) {
                        f.sprites.erase(it);
                    }
                    continue;
                }
                if (it == f.sprites.end() && ((effect.visibility == 1 && value > 0) || inRange)) {
                    auto where = std::find_if(f.sprites.begin(), f.sprites.end(),
                                              [&](const auto& p) { return p.sprite > id; });
                    it = f.sprites.insert(where, {id, effect.reference});
                }
                if (it != f.sprites.end()) {
                    pose = &it->pose;
                }
            }
            if (!pose) {
                continue;
            }
            const auto& d = effect.delta;
            pose->x += d.x * value;
            pose->y += d.y * value;
            pose->rotation += d.rotation * value;
            pose->scaleX *= value < 0 ? std::lerp(1.0f, 1.0f / d.scaleX, -value)
                                      : std::lerp(1.0f, d.scaleX, value);
            pose->scaleY *= value < 0 ? std::lerp(1.0f, 1.0f / d.scaleY, -value)
                                      : std::lerp(1.0f, d.scaleY, value);
            if (effect.visibility == 1) {
                pose->opacity = effect.reference.opacity * value;
            } else if (effect.visibility == 3) {
                // Visibility intervals are discrete. A variant hidden by opacity
                // rather than by omission must also be made visible in its interval.
                if (pose->opacity <= 0) {
                    pose->opacity = effect.reference.opacity;
                }
            } else if (effect.visibility == 2) {
                pose->opacity *= 1 - value;
            } else {
                pose->opacity = std::clamp(pose->opacity + d.opacity * value, 0.0f, 1.0f);
            }
        }
    }
}
static float squashFactor(const std::vector<SmartControl>& controls, std::size_t frame,
                          int previewControl, float previewValue) {
    auto control = std::find_if(controls.begin(), controls.end(), isGlobalSquash);
    if (control == controls.end()) {
        return 1.0f;
    }
    const auto index = static_cast<int>(control - controls.begin());
    const float value = index == previewControl ? previewValue : smartValue(*control, frame);
    return globalSquashPercent(std::clamp(value, 0.0f, 1.0f)) / 100.0f;
}
// Follow-bound ground shadows stay unscaled.
void applyGlobalSquash(const Animation& a, Frame& f, const std::vector<SmartControl>& controls,
                       std::size_t frame, const std::vector<FollowBinding>& follows,
                       int previewControl, float previewValue) {
    const float factor = squashFactor(controls, frame, previewControl, previewValue);
    if (std::abs(factor - 1.0f) < 1e-6f) {
        return;
    }
    (void)follows; // All unbound sprites are exempt, whether or not they follow a bone.
    auto shadow = [](std::string name) {
        for (auto& ch : name) {
            if (ch >= 'A' && ch <= 'Z') {
                ch += 'a' - 'A';
            }
        }
        return name.find("shadow") != std::string::npos;
    };
    // Shadow-only branches don't participate in the rig squash. A mixed branch
    // remains deformable; compensate its shadow sprite in the parent's space.
    std::vector<bool> hasShadow(a.bones.size()), hasBody(a.bones.size());
    for (std::size_t i = 0; i < a.bones.size(); ++i) {
        hasShadow[i] = shadow(a.bones[i].name);
    }
    for (const auto& sprite : a.sprites) {
        if (sprite.bone != noBone) {
            if (shadow(sprite.name) || shadow(a.bones[sprite.bone].name)) {
                hasShadow[sprite.bone] = true;
            } else {
                hasBody[sprite.bone] = true;
            }
        }
    }
    for (std::size_t i = a.bones.size(); i-- > 0;) {
        auto parent = a.bones[i].parent;
        if (parent != noBone) {
            hasShadow[parent] = hasShadow[parent] || hasShadow[i];
            hasBody[parent] = hasBody[parent] || hasBody[i];
        }
    }
    auto exempt = [&](std::size_t i) { return hasShadow[i] && !hasBody[i]; };
    auto root = noBone;
    for (std::uint32_t i = 0; i < a.bones.size(); ++i) {
        if (a.bones[i].parent == noBone && !exempt(i)) {
            root = i;
            break;
        }
    }
    if (root == noBone) {
        return;
    }
    const auto before = f;
    const float x = f.bones[root].x, y = f.bones[root].y;
    for (std::size_t i = 0; i < a.bones.size(); ++i) {
        if (a.bones[i].parent == noBone && !exempt(i)) {
            auto& pose = f.bones[i];
            pose.x = x + (pose.x - x) / factor;
            pose.y = y + (pose.y - y) * factor;
            pose.scaleX /= factor;
            pose.scaleY *= factor;
        }
    }
    auto compensate = [&](Pose& pose, std::uint32_t parent) {
        const auto newParent = world(a, f, parent);
        const auto det = newParent.a * newParent.d - newParent.b * newParent.c;
        if (std::abs(det) < 1e-10) {
            return;
        }
        const Mat inv{newParent.d / det,
                      -newParent.b / det,
                      -newParent.c / det,
                      newParent.a / det,
                      (newParent.c * newParent.y - newParent.d * newParent.x) / det,
                      (newParent.b * newParent.x - newParent.a * newParent.y) / det};
        auto m = mul(mul(inv, world(a, before, parent)), local(pose));
        // MAG poses have no shear channel. Preserve the pivot and axis lengths;
        // a sheared, rotated shadow can only be approximated in this model.
        const auto sx = std::hypot(m.a, m.b);
        if (sx < 1e-10) {
            return;
        }
        const auto sign = pose.scaleX < 0 ? -1.0 : 1.0;
        pose.x = static_cast<float>(m.x);
        pose.y = static_cast<float>(m.y);
        pose.rotation = nearAngle(std::atan2(sign * m.b, sign * m.a), pose.rotation);
        pose.scaleX = static_cast<float>(sign * sx);
        pose.scaleY = static_cast<float>((m.a * m.d - m.b * m.c) / (sign * sx));
    };
    for (std::size_t i = 0; i < a.bones.size(); ++i) {
        auto parent = a.bones[i].parent;
        if (parent != noBone && exempt(i) && !exempt(parent)) {
            compensate(f.bones[i], parent);
        }
    }
    for (auto& entry : f.sprites) {
        const auto& sprite = a.sprites[entry.sprite];
        if (sprite.bone != noBone && !exempt(sprite.bone) &&
            (shadow(sprite.name) || shadow(a.bones[sprite.bone].name))) {
            compensate(entry.pose, sprite.bone);
        }
    }
}
void pruneSmart(Clip& clip) {
    for (auto& c : clip.smart) {
        if (!c.driverBone.empty() &&
            std::none_of(clip.animation.bones.begin(), clip.animation.bones.end(),
                         [&](const auto& b) { return b.name == c.driverBone; })) {
            c.driverBone.clear();
        }
        std::erase_if(c.effects, [&](const auto& effect) {
            return effect.bone
                       ? std::none_of(clip.animation.bones.begin(), clip.animation.bones.end(),
                                      [&](const auto& b) { return b.name == effect.target; })
                       : std::none_of(clip.animation.sprites.begin(), clip.animation.sprites.end(),
                                      [&](const auto& s) { return s.name == effect.target; });
        });
        c.keys.erase(c.keys.lower_bound(clip.animation.frames.size()), c.keys.end());
        if (c.keys.empty()) {
            c.keys[0] = smartNeutral(c);
        }
    }
    // An action with no supported targets is still a useful named editable dial.
    // Keep its identity and keys so users can link targets after import or deletion.
}
void bakeSmart(Clip& clip) {
    if (clip.smart.empty()) {
        return;
    }
    auto& a = clip.animation;
    // An inactive clip may already contain exported samples. Rebuild the original
    // authored animation before applying the dial, so save/reopen cannot double it.
    for (std::uint32_t i = 0; i < a.boneKeys.size(); ++i) {
        bakeTrack(a, {true, i}, a.boneKeys[i]);
    }
    for (std::uint32_t i = 0; i < a.spriteKeys.size(); ++i) {
        bakeTrack(a, {false, i}, a.spriteKeys[i]);
    }
    for (std::size_t i = 0; i < a.frames.size(); ++i) {
        applySmart(a, a.frames[i], clip.smart, i);
    }
}
// An explicitly marked root opts a long chain into FABRIK without changing MAGX.
// Ordinary foot IK retains the existing analytic two-link solver.
static std::vector<std::uint32_t> longIKChain(const Animation& a, std::uint32_t tip) {
    std::vector<std::uint32_t> chain;
    for (auto id = tip; id != noBone; id = a.bones.at(id).parent) {
        chain.push_back(id);
        if (a.bones[id].name.ends_with(" [IK chain]")) {
            if (chain.size() < 4) {
                return {};
            }
            std::reverse(chain.begin(), chain.end());
            return chain;
        }
    }
    return {};
}
static void solveLongIK(const Animation& a, Frame& f, const std::vector<std::uint32_t>& chain,
                        float x, float y, bool reverse) {
    struct Point {
        double x, y;
        Point operator+(Point p) const {
            return {x + p.x, y + p.y};
        }
        Point operator-(Point p) const {
            return {x - p.x, y - p.y};
        }
        Point operator*(double n) const {
            return {x * n, y * n};
        }
        double length() const {
            return std::hypot(x, y);
        }
    };
    const auto parent = world(a, f, a.bones[chain.front()].parent);
    const double det = parent.a * parent.d - parent.b * parent.c;
    check(std::abs(det) > 1e-10, "IK parent transform is singular");
    auto toLocal = [&](double wx, double wy) -> Point {
        wx -= parent.x;
        wy -= parent.y;
        return {(parent.d * wx - parent.c * wy) / det, (-parent.b * wx + parent.a * wy) / det};
    };
    std::vector<Point> points;
    for (auto id : chain) {
        const auto m = world(a, f, id);
        points.push_back(toLocal(m.x, m.y));
    }
    const Point target = toLocal(x, y), root = points.front();
    if (!reverse && (points.back() - target).length() < 0.001) {
        return;
    }
    std::vector<double> lengths;
    double total = 0;
    for (std::size_t i = 0; i + 1 < chain.size(); ++i) {
        const auto& pose = f.bones[chain[i]];
        check(pose.scaleX > 0.00001f && std::abs(pose.scaleX - pose.scaleY) < 0.00001f,
              "Long IK requires uniform positive chain-bone scales");
        const double len = (points[i + 1] - points[i]).length();
        check(len > 1e-5, "IK bones must have nonzero lengths");
        lengths.push_back(len);
        total += len;
    }
    auto unit = [](Point p, Point fallback) {
        const double len = p.length();
        return len > 1e-10 ? p * (1.0 / len) : fallback;
    };
    const Point axis = unit(target - root, unit(points.back() - root, {0, -1}));
    const Point side{-axis.y, axis.x};
    const auto original = points;
    if ((target - root).length() >= total - 1e-6) {
        for (std::size_t i = 0; i < lengths.size(); ++i) {
            points[i + 1] = points[i] + axis * lengths[i];
        }
    } else {
        double maxBend = 0;
        for (std::size_t i = 1; i + 1 < points.size(); ++i) {
            const auto offset = points[i] - root;
            const double lateral = offset.x * side.x + offset.y * side.y;
            maxBend = std::max(maxBend, std::abs(lateral));
            if (reverse) {
                points[i] = points[i] - side * (2 * lateral);
            }
        }
        // An initially straight chain cannot fold when target motion is collinear.
        if (maxBend < total * 0.0001) {
            for (std::size_t i = 1; i + 1 < points.size(); ++i) {
                const double t = double(i) / double(points.size() - 1);
                points[i] = points[i] + side * ((reverse ? -1 : 1) * total * 0.05 *
                                                std::sin(3.141592653589793 * t));
            }
        }
        for (unsigned iteration = 0; iteration < 96; ++iteration) {
            points.back() = target;
            for (std::size_t i = lengths.size(); i-- > 0;) {
                const Point fallback = unit(original[i] - original[i + 1], axis * -1);
                points[i] = points[i + 1] + unit(points[i] - points[i + 1], fallback) * lengths[i];
            }
            points.front() = root;
            for (std::size_t i = 0; i < lengths.size(); ++i) {
                const Point fallback = unit(original[i + 1] - original[i], axis);
                points[i + 1] = points[i] + unit(points[i + 1] - points[i], fallback) * lengths[i];
            }
            if ((points.back() - target).length() < 0.01) {
                break;
            }
        }
    }
    // Reconstruct joint rotations in parent order, preserving translations and scale.
    for (std::size_t i = 0; i < lengths.size(); ++i) {
        const auto id = chain[i], child = chain[i + 1];
        const auto m = world(a, f, a.bones[id].parent);
        const double d = m.a * m.d - m.b * m.c;
        check(std::abs(d) > 1e-10, "IK parent transform is singular");
        const auto dir = points[i + 1] - points[i];
        const double wx = parent.a * dir.x + parent.c * dir.y;
        const double wy = parent.b * dir.x + parent.d * dir.y;
        const double lx = (m.d * wx - m.c * wy) / d;
        const double ly = (-m.b * wx + m.a * wy) / d;
        auto& joint = f.bones[id];
        const auto& next = f.bones[child];
        joint.rotation = nearAngle(std::atan2(ly, lx) - std::atan2(next.y, next.x), joint.rotation);
    }
}
// Fit the final segment only when squash/stretch makes an otherwise solved
// endpoint unreachable (or when a chain itself starts at a squashed root).
// Work in its parent's space so rotated/nonuniform ancestors are handled too.
static void preserveIKEndpoint(const Animation& a, Frame& f, std::uint32_t tip, double x,
                               double y) {
    const auto end = world(a, f, tip);
    if (std::hypot(end.x - x, end.y - y) < 0.01) {
        return;
    }
    const auto mid = a.bones.at(tip).parent;
    const auto parent = world(a, f, a.bones.at(mid).parent);
    const double det = parent.a * parent.d - parent.b * parent.c;
    check(std::abs(det) > 1e-10, "IK parent transform is singular");
    auto& joint = f.bones.at(mid);
    const auto& child = f.bones.at(tip);
    const double wx = x - parent.x, wy = y - parent.y;
    const double dx = (parent.d * wx - parent.c * wy) / det - joint.x;
    const double dy = (-parent.b * wx + parent.a * wy) / det - joint.y;
    fitSegment(joint, child, dx, dy);
}

static void applyIKAndSquash(const Animation& a, Frame& f, std::size_t frame,
                             const std::map<std::uint32_t, KeyTrack>& ik,
                             const std::vector<SmartControl>& smart, int previewControl,
                             float previewValue, const std::vector<FollowBinding>& follows) {
    const bool squashed =
        std::abs(squashFactor(smart, frame, previewControl, previewValue) - 1.0f) >= 1e-6f;
    struct Pin {
        std::uint32_t tip;
        std::vector<std::uint32_t> chain;
        Pose target;
        double x, y;
    };
    std::vector<Pin> pins;
    const auto base = squashed && !ik.empty() ? f.bones : std::vector<Pose>{};
    auto solve = [&](std::uint32_t tip, const std::vector<std::uint32_t>& chain, double x, double y,
                     bool reverse) {
        if (!chain.empty()) {
            solveLongIK(a, f, chain, static_cast<float>(x), static_cast<float>(y), reverse);
        } else {
            auto solution =
                solveFrame(a, f, tip, static_cast<float>(x), static_cast<float>(y), reverse);
            const auto mid = a.bones.at(tip).parent, root = a.bones.at(mid).parent;
            f.bones[root] = solution.root;
            f.bones[mid] = solution.middle;
        }
    };
    for (const auto& [tip, keys] : ik) {
        auto next = keys.upper_bound(frame);
        if (next == keys.begin()) {
            continue;
        }
        auto prev = std::prev(next);
        if (!prev->second) {
            continue;
        }
        auto p = *prev->second;
        if (next != keys.end() && next->second) {
            auto sample = sampleSegment(keys, prev, next, frame);
            p.x = sample.x;
            p.y = sample.y;
        }
        auto chain = longIKChain(a, tip);
        solve(tip, chain, p.x, p.y, p.opacity > 0.5f);
        if (squashed) {
            // Preserve the original reach limit for targets already out of reach
            // at neutral scale, rather than snapping them farther when the dial moves.
            const auto end = world(a, f, tip);
            const bool reached = std::hypot(end.x - p.x, end.y - p.y) < 0.02;
            pins.push_back(
                {tip, std::move(chain), p, reached ? p.x : end.x, reached ? p.y : end.y});
        }
    }
    applyGlobalSquash(a, f, smart, frame, follows, previewControl, previewValue);
    for (const auto& pin : pins) {
        const auto mid = a.bones.at(pin.tip).parent;
        const auto root = pin.chain.empty() ? a.bones.at(mid).parent : pin.chain.front();
        if (a.bones.at(root).parent != noBone) {
            // The parent now includes the squash transform. Re-solve from the
            // authored joints, not the previous solution (which may be stretched).
            if (pin.chain.empty()) {
                f.bones[root] = base[root];
                f.bones[mid] = base[mid];
            } else {
                for (std::size_t i = 0; i + 1 < pin.chain.size(); ++i) {
                    f.bones[pin.chain[i]] = base[pin.chain[i]];
                }
            }
            solve(pin.tip, pin.chain, pin.x, pin.y, pin.target.opacity > 0.5f);
        }
        preserveIKEndpoint(a, f, pin.tip, pin.x, pin.y);
    }
}
Frame constrainedFrame(const Animation& a, std::size_t frame,
                       const std::map<std::uint32_t, KeyTrack>& ik,
                       const std::vector<SmartControl>& smart, int previewControl,
                       float previewValue, const std::vector<FollowBinding>& follows) {
    auto f = a.frames.at(frame);
    applySmart(a, f, smart, frame, previewControl, previewValue);
    applyIKAndSquash(a, f, frame, ik, smart, previewControl, previewValue, follows);
    return f;
}
static void bakeIKAndSquash(Animation& a, const std::map<std::uint32_t, KeyTrack>& ik,
                            const std::vector<SmartControl>& smart,
                            const std::vector<FollowBinding>& follows) {
    for (std::size_t i = 0; i < a.frames.size(); ++i) {
        applyIKAndSquash(a, a.frames[i], i, ik, smart, -1, 0, follows);
    }
}
bool validSpring(const Animation& a, const SpringBinding& b) {
    auto it = std::find_if(a.bones.begin(), a.bones.end(),
                           [&](const auto& bone) { return bone.name == b.bone; });
    return it != a.bones.end() && it->parent != noBone &&
           std::count_if(a.bones.begin(), a.bones.end(),
                         [&](const auto& bone) { return bone.name == b.bone; }) == 1 &&
           std::isfinite(b.frequency) && b.frequency >= 0.5f && b.frequency <= 12 &&
           std::isfinite(b.damping) && b.damping >= 0.05f && b.damping <= 2 &&
           std::isfinite(b.maxAngle) && b.maxAngle >= 0 && b.maxAngle <= 1.570797f &&
           std::isfinite(b.length) && b.length >= 1 && b.length <= 8192 &&
           std::isfinite(b.direction) && std::abs(b.direction) <= 6.283186f;
}
SpringTracks evaluateSprings(const Animation& a, const std::map<std::uint32_t, KeyTrack>& ik,
                             const std::vector<SmartControl>& smart,
                             const std::vector<FollowBinding>& follows,
                             const std::vector<SpringBinding>& springs) {
    SpringTracks result;
    if (springs.empty() || a.frames.size() < 2) {
        return result;
    }
    std::vector<std::pair<std::uint32_t, const SpringBinding*>> ordered;
    for (const auto& binding : springs) {
        if (!validSpring(a, binding)) {
            continue;
        }
        auto it = std::find_if(a.bones.begin(), a.bones.end(),
                               [&](const auto& b) { return b.name == binding.bone; });
        ordered.emplace_back(static_cast<std::uint32_t>(it - a.bones.begin()), &binding);
    }
    std::sort(ordered.begin(), ordered.end(),
              [](const auto& x, const auto& y) { return x.first < y.first; });
    // Evaluate authored pose, smart controls and IK first. Cache only bone poses.
    std::vector<Frame> samples;
    samples.reserve(a.frames.size());
    for (std::size_t f = 0; f < a.frames.size(); ++f) {
        auto pose = constrainedFrame(a, f, ik, smart, -1, 0, follows);
        samples.push_back({std::move(pose.bones), {}});
    }
    for (const auto& [id, binding] : ordered) {
        std::vector<SpringSample> input;
        input.reserve(samples.size());
        const auto parent = a.bones[id].parent;
        const double x = binding->length * std::cos(binding->direction);
        const double y = binding->length * std::sin(binding->direction);
        for (const auto& frame : samples) {
            const auto b = world(a, frame, id), p = world(a, frame, parent);
            input.push_back({float(b.x), float(b.y), float(b.a * x + b.c * y + b.x),
                             float(b.b * x + b.d * y + b.y), float(p.a), float(p.b), float(p.c),
                             float(p.d)});
        }
        auto offsets = springOffsets(input, a.fps, a.loop,
                                     {binding->frequency, binding->damping, binding->maxAngle});
        // A spring child sees its parent's evaluated motion.
        for (std::size_t f = 0; f < samples.size(); ++f) {
            samples[f].bones[id].rotation += offsets[f];
        }
        result.emplace_back(id, std::move(offsets));
    }
    return result;
}
void applySprings(Frame& frame, std::size_t index, const SpringTracks& tracks) {
    for (const auto& [bone, offsets] : tracks) {
        if (bone < frame.bones.size() && index < offsets.size()) {
            frame.bones[bone].rotation += offsets[index];
        }
    }
}
void trimIKTrack(KeyTrack& keys, std::size_t count) {
    check(count > 0, "Invalid timeline trim");
    auto next = keys.lower_bound(count);
    if (next == keys.end()) {
        return;
    }
    if (next != keys.begin()) {
        auto previous = std::prev(next);
        if (previous->second && next->second) {
            for (auto frame = previous->first + 1; frame < count; ++frame) {
                auto value = *previous->second;
                auto sample = sampleSegment(keys, previous, next, frame);
                value.x = sample.x;
                value.y = sample.y;
                keys[frame] = value;
                keys.curves[frame] = {};
            }
        }
    }
    keys.erase(keys.lower_bound(count), keys.end());
    keys.curves.erase(keys.curves.lower_bound(count), keys.curves.end());
}
void bakeIK(Animation& a, const std::map<std::uint32_t, KeyTrack>& ik) {
    if (ik.empty()) {
        return;
    }
    for (std::size_t i = 0; i < a.frames.size(); ++i) {
        a.frames[i] = constrainedFrame(a, i, ik);
    }
}
void syncSharedRig(Project& p, std::uint32_t source) {
    auto& src = p.clips.at(source);
    const auto& rig = src.animation;
    // Linked clips retain independent animation. Match by stable name, falling back to
    // same index only for a rename when topology/counts agree.
    for (std::size_t index = 0; index < p.clips.size(); ++index) {
        if (index == source) {
            continue;
        }
        auto& clip = p.clips[index];
        if (!src.sharedRig || !clip.sharedRig) {
            // Older projects often have an unlinked rest clip. Only extend a matching
            // rig here. Never replace an independent clip's layers or constraints.
            auto& dst = clip.animation;
            if (src.name != defaultPoseName || dst.sprites.size() >= rig.sprites.size() ||
                dst.width != rig.width || dst.height != rig.height ||
                dst.atlases.size() > rig.atlases.size() || dst.bones.size() != rig.bones.size() ||
                !std::equal(dst.atlases.begin(), dst.atlases.end(), rig.atlases.begin(),
                            [](const Atlas& a, const Atlas& b) {
                                return a.path == b.path && a.width == b.width &&
                                       a.height == b.height;
                            }) ||
                !std::equal(dst.bones.begin(), dst.bones.end(), rig.bones.begin(),
                            [](const Bone& a, const Bone& b) {
                                return a.name == b.name && a.parent == b.parent;
                            }) ||
                !std::equal(dst.sprites.begin(), dst.sprites.end(), rig.sprites.begin(),
                            [](const Sprite& a, const Sprite& b) { return a.name == b.name; })) {
                continue;
            }
            if (dst.spriteKeys.size() != dst.sprites.size()) {
                dst.spriteKeys.clear();
                for (std::uint32_t i = 0; i < dst.sprites.size(); ++i) {
                    dst.spriteKeys.push_back(captureTrack(dst, {false, i}));
                }
            }
            dst.atlases = rig.atlases;
            while (dst.sprites.size() < rig.sprites.size()) {
                auto id = static_cast<std::uint32_t>(dst.sprites.size());
                dst.sprites.push_back(rig.sprites[id]);
                dst.spriteKeys.push_back({{0, poseAt(rig, {false, id}, 0)}});
                bakeTrack(dst, {false, id}, dst.spriteKeys.back());
            }
            continue;
        }
        clip.springs = src.springs;
        const auto& previous = clip.animation;
        bool identical = previous.width == rig.width && previous.height == rig.height &&
                         previous.atlases.size() == rig.atlases.size() &&
                         previous.bones.size() == rig.bones.size() &&
                         previous.sprites.size() == rig.sprites.size();
        if (identical) {
            for (std::size_t i = 0; i < rig.atlases.size(); ++i) {
                const auto& a = rig.atlases[i];
                const auto& b = previous.atlases[i];
                identical =
                    identical && a.path == b.path && a.width == b.width && a.height == b.height;
            }
            for (std::size_t i = 0; i < rig.bones.size(); ++i) {
                identical = identical && rig.bones[i].name == previous.bones[i].name &&
                            rig.bones[i].parent == previous.bones[i].parent;
            }
            for (std::size_t i = 0; i < rig.sprites.size(); ++i) {
                const auto& a = rig.sprites[i];
                const auto& b = previous.sprites[i];
                identical = identical && a.name == b.name && a.bone == b.bone &&
                            a.atlas == b.atlas && a.pivotX == b.pivotX && a.pivotY == b.pivotY &&
                            a.crop.x == b.crop.x && a.crop.y == b.crop.y &&
                            a.crop.width == b.crop.width && a.crop.height == b.crop.height;
            }
        }
        if (identical) {
            continue;
        }
        auto old = clip.animation;
        auto updated = old;
        auto match = [](const auto& before, const auto& after) {
            std::vector<int> mapping(after.size(), -1);
            std::vector<bool> used(before.size());
            for (std::size_t i = 0; i < after.size(); ++i) {
                for (std::size_t j = 0; j < before.size(); ++j) {
                    if (!used[j] && before[j].name == after[i].name) {
                        mapping[i] = static_cast<int>(j);
                        used[j] = true;
                        break;
                    }
                }
            }
            if (before.size() == after.size()) {
                for (std::size_t i = 0; i < after.size(); ++i) {
                    if (mapping[i] < 0 && !used[i]) {
                        mapping[i] = static_cast<int>(i);
                        used[i] = true;
                    }
                }
            }
            return mapping;
        };
        auto bm = match(old.bones, rig.bones), sm = match(old.sprites, rig.sprites);
        for (std::size_t i = 0; i < bm.size(); ++i) {
            if (bm[i] >= 0) {
                renameFX(updated, true, old.bones[bm[i]].name, rig.bones[i].name);
            }
        }
        for (std::size_t i = 0; i < sm.size(); ++i) {
            if (sm[i] >= 0) {
                renameFX(updated, false, old.sprites[sm[i]].name, rig.sprites[i].name);
            }
        }
        updated.atlases = rig.atlases;
        updated.bones = rig.bones;
        updated.sprites = rig.sprites;
        updated.width = rig.width;
        updated.height = rig.height;
        updated.boneKeys.clear();
        updated.spriteKeys.clear();
        for (std::uint32_t i = 0; i < bm.size(); ++i) {
            if (bm[i] >= 0) {
                updated.boneKeys.push_back(
                    old.boneKeys.size() == old.bones.size()
                        ? old.boneKeys[bm[i]]
                        : captureTrack(old, {true, static_cast<std::uint32_t>(bm[i])}));
            } else {
                updated.boneKeys.push_back({{0, rig.frames.front().bones[i]}});
            }
        }
        for (std::uint32_t i = 0; i < sm.size(); ++i) {
            if (sm[i] >= 0) {
                updated.spriteKeys.push_back(
                    old.spriteKeys.size() == old.sprites.size()
                        ? old.spriteKeys[sm[i]]
                        : captureTrack(old, {false, static_cast<std::uint32_t>(sm[i])}));
            } else {
                updated.spriteKeys.push_back({{0, poseAt(rig, {false, i}, 0)}});
            }
        }
        // Keep existing keyed local transforms. Structural reparenting can change world pose.
        for (auto& frame : updated.frames) {
            frame.bones.assign(rig.bones.size(), Pose{});
            frame.sprites.clear();
        }
        for (std::uint32_t i = 0; i < bm.size(); ++i) {
            bakeTrack(updated, {true, i}, updated.boneKeys[i]);
        }
        for (std::uint32_t i = 0; i < sm.size(); ++i) {
            bakeTrack(updated, {false, i}, updated.spriteKeys[i]);
        }
        std::map<std::uint32_t, KeyTrack> remapped;
        for (std::uint32_t i = 0; i < bm.size(); ++i) {
            if (bm[i] >= 0) {
                auto it = clip.ik.find(static_cast<std::uint32_t>(bm[i]));
                auto mid = rig.bones[i].parent;
                if (it != clip.ik.end() && mid != noBone && rig.bones[mid].parent != noBone) {
                    remapped[i] = it->second;
                }
            }
        }
        clip.animation = std::move(updated);
        clip.ik = std::move(remapped);
        pruneMeshes(clip);
    }
}
namespace {
void ensureTracks(Animation& a) {
    if (a.boneKeys.size() != a.bones.size()) {
        a.boneKeys.clear();
        for (std::uint32_t i = 0; i < a.bones.size(); ++i) {
            a.boneKeys.push_back(captureTrack(a, {true, i}));
        }
    }
    if (a.spriteKeys.size() != a.sprites.size()) {
        a.spriteKeys.clear();
        for (std::uint32_t i = 0; i < a.sprites.size(); ++i) {
            a.spriteKeys.push_back(captureTrack(a, {false, i}));
        }
    }
}
void remapBones(Clip& clip, const std::vector<std::uint32_t>& order) {
    auto& a = clip.animation;
    ensureTracks(a);
    std::vector<std::uint32_t> mapping(a.bones.size(), noBone);
    for (std::uint32_t i = 0; i < order.size(); ++i) {
        mapping.at(order[i]) = i;
    }
    std::vector<Bone> bones;
    std::vector<KeyTrack> tracks;
    for (auto i : order) {
        auto b = a.bones[i];
        if (b.parent != noBone) {
            b.parent = mapping[b.parent];
        }
        bones.push_back(std::move(b));
        tracks.push_back(std::move(a.boneKeys[i]));
    }
    for (auto& f : a.frames) {
        std::vector<Pose> poses;
        poses.reserve(order.size());
        for (auto i : order) {
            poses.push_back(f.bones[i]);
        }
        f.bones = std::move(poses);
    }
    for (auto& s : a.sprites) {
        if (s.bone != noBone) {
            s.bone = mapping[s.bone];
        }
    }
    std::map<std::uint32_t, KeyTrack> ik;
    for (auto& [tip, keys] : clip.ik) {
        if (mapping[tip] != noBone) {
            auto id = mapping[tip], mid = bones[id].parent;
            if (mid != noBone && bones[mid].parent != noBone) {
                ik.emplace(id, std::move(keys));
            }
        }
    }
    clip.ik = std::move(ik);
    a.bones = std::move(bones);
    a.boneKeys = std::move(tracks);
    pruneMeshes(clip);
}
} // namespace
void deleteSprite(Clip& clip, std::uint32_t sprite) {
    auto& a = clip.animation;
    check(sprite < a.sprites.size(), "Invalid sprite");
    ensureTracks(a);
    a.sprites.erase(a.sprites.begin() + sprite);
    a.spriteKeys.erase(a.spriteKeys.begin() + sprite);
    pruneMeshes(clip);
    for (auto& f : a.frames) {
        std::erase_if(f.sprites, [&](const SpritePose& p) { return p.sprite == sprite; });
        for (auto& p : f.sprites) {
            if (p.sprite > sprite) {
                --p.sprite;
            }
        }
    }
}
void deleteBoneSubtree(Clip& clip, std::uint32_t bone) {
    auto& a = clip.animation;
    check(bone < a.bones.size(), "Invalid bone");
    std::vector<bool> removed(a.bones.size());
    std::vector<std::uint32_t> order;
    for (std::uint32_t i = 0; i < a.bones.size(); ++i) {
        auto parent = a.bones[i].parent;
        removed[i] = i == bone || (parent != noBone && removed[parent]);
        if (!removed[i]) {
            order.push_back(i);
        }
    }
    // Bake inherited motion into detached artwork before removing its parents.
    // Preserve sprite indices, crop, pivot, visibility and frame draw order.
    std::vector<bool> detached(a.sprites.size());
    bool hasDetached = false;
    for (std::size_t i = 0; i < a.sprites.size(); ++i) {
        auto parent = a.sprites[i].bone;
        detached[i] = parent != noBone && removed[parent];
        hasDetached = hasDetached || detached[i];
    }
    if (hasDetached) {
        ensureTracks(a);
        for (std::size_t i = 0; i < a.frames.size(); ++i) {
            const auto evaluated = constrainedFrame(a, i, clip.ik);
            std::vector<Mat> transforms(a.bones.size());
            std::vector<float> opacity(a.bones.size(), 1.0f);
            for (std::size_t b = 0; b < a.bones.size(); ++b) {
                const auto parent = a.bones[b].parent;
                transforms[b] = local(evaluated.bones[b]);
                opacity[b] = evaluated.bones[b].opacity;
                if (parent != noBone) {
                    transforms[b] = mul(transforms[parent], transforms[b]);
                    opacity[b] *= opacity[parent];
                }
            }
            for (auto& entry : a.frames[i].sprites) {
                if (!detached[entry.sprite]) {
                    continue;
                }
                const auto parent = a.sprites[entry.sprite].bone;
                auto& pose = entry.pose;
                const auto m = mul(transforms[parent], local(pose));
                const double sx = std::hypot(m.a, m.b), sy = std::hypot(m.c, m.d);
                pose.x = float(m.x);
                pose.y = float(m.y);
                // Pose stores TRS, not shear; preserve the first axis and signed scale.
                if (sx > 1e-9) {
                    pose.rotation = nearAngle(std::atan2(m.b, m.a), pose.rotation);
                    pose.scaleX = float(sx);
                    pose.scaleY = float((m.a * m.d - m.b * m.c) / sx);
                } else {
                    pose.rotation = nearAngle(std::atan2(-m.c, m.d), pose.rotation);
                    pose.scaleX = 0;
                    pose.scaleY = float(sy);
                }
                pose.opacity *= opacity[parent];
            }
        }
        for (std::uint32_t i = 0; i < a.sprites.size(); ++i) {
            if (detached[i]) {
                a.sprites[i].bone = noBone;
                a.spriteKeys[i] = captureTrack(a, {false, i});
            }
        }
    }
    remapBones(clip, order);
}
void reparentBone(Clip& clip, std::uint32_t bone, std::uint32_t parent) {
    auto& a = clip.animation;
    check(bone < a.bones.size() && (parent == noBone || parent < a.bones.size()), "Invalid parent");
    for (auto p = parent; p != noBone; p = a.bones[p].parent) {
        check(p != bone, "Cannot create a bone cycle");
    }
    ensureTracks(a);
    a.bones[bone].parent = parent;
    std::vector<std::uint32_t> order;
    std::vector<bool> done(a.bones.size());
    while (order.size() < a.bones.size()) {
        auto before = order.size();
        for (std::uint32_t i = 0; i < a.bones.size(); ++i) {
            if (!done[i] && (a.bones[i].parent == noBone || done[a.bones[i].parent])) {
                order.push_back(i);
                done[i] = true;
            }
        }
        check(order.size() > before, "Invalid bone hierarchy");
    }
    // Existing IK chain topology may have changed; discard affected constraints.
    for (auto it = clip.ik.begin(); it != clip.ik.end();) {
        auto tip = it->first, mid = a.bones[tip].parent;
        if (tip == bone || mid == bone || mid == noBone || a.bones[mid].parent == noBone ||
            a.bones[mid].parent == bone) {
            it = clip.ik.erase(it);
        } else {
            ++it;
        }
    }
    remapBones(clip, order);
}
void connectRoots(Clip& clip, std::uint32_t root, std::size_t referenceFrame) {
    auto& a = clip.animation;
    check(root < a.bones.size() && a.bones[root].parent == noBone &&
              referenceFrame < a.frames.size(),
          "Select an existing root bone.");
    ensureTracks(a);
    const auto mainName = a.bones[root].name;
    std::vector<std::string> roots;
    for (std::uint32_t i = 0; i < a.bones.size(); ++i) {
        if (i != root && a.bones[i].parent == noBone) {
            roots.push_back(a.bones[i].name);
        }
    }
    auto index = [&](const std::string& name) {
        for (std::uint32_t i = 0; i < a.bones.size(); ++i) {
            if (a.bones[i].name == name) {
                return i;
            }
        }
        throw std::invalid_argument("Missing root bone");
    };
    for (const auto& name : roots) {
        auto id = index(name), parent = index(mainName);
        auto keys = rebaseBoneKeys(a, id, parent, referenceFrame, a.boneKeys[id]);
        bakeTrack(a, {true, id}, keys);
        a.boneKeys[id] = std::move(keys);
        reparentBone(clip, id, parent);
    }
}
// Remove only genuinely redundant, unused connector roots. Never discard a knee,
// an influencing joint, or an authored animated track merely because it is nearby.
std::size_t cleanRootConnectors(Clip& clip, std::uint32_t root, std::size_t referenceFrame) {
    auto& a = clip.animation;
    ensureTracks(a);
    check(root < a.bones.size() && a.bones[root].parent == noBone &&
          referenceFrame < a.frames.size());
    auto master = a.bones[root].name;
    std::size_t removed = 0;
    for (;;) {
        bool changed = false;
        for (std::uint32_t i = 0; i < a.bones.size(); ++i) {
            if (a.bones[i].name == master || a.bones[i].parent != noBone ||
                a.boneKeys[i].size() != 1) {
                continue;
            }
            auto n = a.bones[i].name;
            if (std::any_of(a.sprites.begin(), a.sprites.end(),
                            [&](const auto& s) { return s.bone == i; }) ||
                std::any_of(clip.meshes.begin(), clip.meshes.end(),
                            [&](const auto& m) {
                                return m.firstBone == n || m.secondBone == n || m.parent == n;
                            }) ||
                std::any_of(clip.follows.begin(), clip.follows.end(),
                            [&](const auto& f) { return f.bone == n; }) ||
                !clip.ik.empty()) {
                continue;
            }
            std::uint32_t child = noBone;
            unsigned count = 0;
            for (std::uint32_t j = 0; j < a.bones.size(); ++j) {
                if (a.bones[j].parent == i) {
                    child = j;
                    ++count;
                }
            }
            if (count != 1) {
                continue;
            }
            auto m = std::find_if(a.bones.begin(), a.bones.end(),
                                  [&](const auto& b) { return b.name == master; });
            auto masterId = static_cast<std::uint32_t>(m - a.bones.begin());
            auto r = world(a, a.frames[referenceFrame], masterId),
                 c = world(a, a.frames[referenceFrame], i),
                 d = world(a, a.frames[referenceFrame], child);
            const double tolerance = std::max(1.0, std::min(a.width, a.height) * 0.015);
            if (std::hypot(r.x - c.x, r.y - c.y) > tolerance ||
                std::hypot(c.x - d.x, c.y - d.y) > tolerance) {
                continue;
            }
            auto keys = rebaseBoneKeys(a, child, masterId, referenceFrame, a.boneKeys[child]);
            bakeTrack(a, {true, child}, keys);
            a.boneKeys[child] = std::move(keys);
            reparentBone(clip, child, masterId);
            auto old = std::find_if(a.bones.begin(), a.bones.end(),
                                    [&](const auto& b) { return b.name == n; });
            deleteBoneSubtree(clip, static_cast<std::uint32_t>(old - a.bones.begin()));
            ++removed;
            changed = true;
            break;
        }
        if (!changed) {
            break;
        }
    }
    return removed;
}
std::uint32_t prepareFootChain(Clip& clip, std::uint32_t tip, std::size_t referenceFrame) {
    auto& a = clip.animation;
    ensureTracks(a);
    check(tip < a.bones.size() && referenceFrame < a.frames.size(), "Select a foot joint");
    auto mid = a.bones[tip].parent;
    check(mid != noBone, "Select a child foot joint, not the master.");
    auto upper = a.bones[mid].parent;
    auto tipName = a.bones[tip].name;
    if (tipName.ends_with(" [Single IK]")) {
        check(upper != noBone, "Single IK needs a rig root");
        return tip;
    }
    auto index = [&](const std::string& name) {
        for (std::uint32_t i = 0; i < a.bones.size(); ++i) {
            if (a.bones[i].name == name) {
                return i;
            }
        }
        throw std::invalid_argument("Missing limb joint");
    };
    auto addJoint = [&](const std::string& seed, const std::string& suffix, std::uint32_t parent,
                        Pose pose) {
        check(a.bones.size() < 1024 &&
                  std::uint64_t(a.frames.size()) *
                          (4 + 24 * (a.bones.size() + 1) + 28 * a.sprites.size()) <=
                      maxPayload / 2,
              "Bone limit reached");
        std::string name = (seed.size() > 970 ? std::string("limb") : seed) + suffix, base = name;
        for (unsigned n = 2; std::any_of(a.bones.begin(), a.bones.end(),
                                         [&](const auto& b) { return b.name == name; });
             ++n) {
            name = base + " " + std::to_string(n);
        }
        auto id = static_cast<std::uint32_t>(a.bones.size());
        a.bones.push_back({name, parent});
        a.boneKeys.push_back({{0, pose}});
        for (auto& f : a.frames) {
            f.bones.push_back(pose);
        }
        return id;
    };
    // A foot immediately below the master, or a hip coincident with the master,
    // has only one effective segment. Add a real knee halfway along that segment.
    const auto& reference = a.frames[referenceFrame];
    bool single = upper == noBone || (a.bones[upper].parent == noBone &&
                                      std::hypot(reference.bones[mid].x, reference.bones[mid].y) <
                                          std::max(1.0, std::min(a.width, a.height) * 0.015));
    if (single) {
        auto hip = mid;
        if (upper == noBone) {
            auto id = addJoint(tipName, " IK upper", mid, Pose{});
            reparentBone(clip, tip, id);
            tip = index(tipName);
            hip = a.bones[tip].parent;
        }
        auto end = a.frames[referenceFrame].bones[tip];
        check(std::hypot(end.x, end.y) > 1e-4,
              "Foot and hip overlap; position the foot away from its parent.");
        Pose kneePose;
        kneePose.x = end.x * 0.5f;
        kneePose.y = end.y * 0.5f;
        auto kneeId = addJoint(tipName, " IK knee", hip, kneePose);
        auto keys = rebaseBoneKeys(a, tip, kneeId, referenceFrame, a.boneKeys[tip]);
        bakeTrack(a, {true, tip}, keys);
        a.boneKeys[tip] = std::move(keys);
        reparentBone(clip, tip, kneeId);
        tip = index(tipName);
    } else if (a.bones[upper].parent == noBone) {
        auto oldUpper = a.bones[upper].name, midName = a.bones[mid].name;
        auto newId = addJoint(midName, " IK upper", upper, Pose{});
        auto name = a.bones[newId].name;
        for (auto& m : clip.meshes) {
            if (m.firstBone == oldUpper && m.secondBone == midName) {
                m.firstBone = name;
            }
        }
        reparentBone(clip, mid, newId);
        tip = index(tipName);
    }
    mid = a.bones[tip].parent;
    upper = a.bones[mid].parent;
    for (const auto& [other, keys] : clip.ik) {
        if (other != tip) {
            auto k = a.bones.at(other).parent;
            if (k == noBone) {
                continue;
            }
            auto u = a.bones[k].parent;
            check(
                k != mid && k != upper && u != mid && u != upper,
                "This IK chain shares a rotating bone with another foot. Use separate leg chains.");
        }
    }
    return tip;
}
Pose footTarget(const Animation& a, const Frame& frame, std::uint32_t tip) {
    auto mid = a.bones.at(tip).parent;
    check(mid != noBone, "Foot needs a knee");
    auto upper = a.bones.at(mid).parent;
    check(upper != noBone, "Foot needs an upper joint");
    auto end = world(a, frame, tip);
    const auto& q = frame.bones[mid];
    const auto& e = frame.bones[tip];
    auto lower = local(q);
    double x = lower.a * e.x + lower.c * e.y, y = lower.b * e.x + lower.d * e.y;
    Pose p;
    p.x = float(end.x);
    p.y = float(end.y);
    p.opacity = q.x * y - q.y * x < 0 ? 1.0f : 0.0f;
    return p;
}
KeyTrack moveKeys(const KeyTrack& track, std::size_t first, std::size_t last, int offset,
                  std::size_t frameCount) {
    check(first <= last, "Invalid key range");
    auto out = track;
    auto copied = copyKeys(track, first, last);
    if (copied.empty() || offset == 0) {
        return out;
    }
    for (const auto& [relative, pose] : copied) {
        const auto frame = static_cast<std::int64_t>(first + relative) + offset;
        check(frame >= 0 && frame < static_cast<std::int64_t>(frameCount),
              "Keys would move outside timeline");
        out.erase(first + relative);
        out.curves.erase(first + relative);
    }
    for (const auto& [relative, pose] : copied) {
        auto frame = static_cast<std::size_t>(static_cast<std::int64_t>(first + relative) + offset);
        check(!out.contains(frame), "Destination already contains a key");
        out[frame] = pose;
        out.curves[frame] = copied.curve(relative);
    }
    return out;
}
namespace {
template <class T> std::uint32_t nameIndex(const std::vector<T>& items, const std::string& name) {
    auto id = noBone;
    for (std::uint32_t i = 0; i < items.size(); ++i) {
        if (items[i].name == name) {
            if (id != noBone) {
                return noBone;
            }
            id = i;
        }
    }
    return id;
}
Mat inverseMat(const Mat& m) {
    auto det = m.a * m.d - m.b * m.c;
    check(std::abs(det) > 1e-10, "Singular mesh bind pose");
    return {m.d / det,
            -m.b / det,
            -m.c / det,
            m.a / det,
            (m.c * m.y - m.d * m.x) / det,
            (m.b * m.x - m.a * m.y) / det};
}
std::array<float, 6> packMat(const Mat& m) {
    return {float(m.a), float(m.b), float(m.c), float(m.d), float(m.x), float(m.y)};
}
Mat unpackMat(const std::array<float, 6>& m) {
    return {m[0], m[1], m[2], m[3], m[4], m[5]};
}
} // namespace
bool validMesh(const Animation& a, const MeshBinding& m) {
    auto s = nameIndex(a.sprites, m.sprite), b1 = nameIndex(a.bones, m.firstBone),
         b2 = nameIndex(a.bones, m.secondBone);
    if (s == noBone || b1 == noBone || b2 == noBone || (m.rigid && b1 == b2) || m.divisions < 2 ||
        m.divisions > 32) {
        return false;
    }
    if (m.rigid &&
        (m.divisions != 2 || !std::isfinite(m.split) || m.split < 0.01f || m.split > 0.99f)) {
        return false;
    }
    auto parent = a.sprites[s].bone;
    if ((parent == noBone && !m.parent.empty()) ||
        (parent != noBone && (parent >= a.bones.size() || a.bones[parent].name != m.parent))) {
        return false;
    }
    for (auto v : m.first) {
        if (!std::isfinite(v) || std::abs(v) > 1e6f) {
            return false;
        }
    }
    for (auto v : m.second) {
        if (!std::isfinite(v) || std::abs(v) > 1e6f) {
            return false;
        }
    }
    if (!m.vertices.empty() && m.vertices.size() != (m.divisions + 1) * 2) {
        return false;
    }
    for (const auto& v : m.vertices) {
        if (!std::isfinite(v.offsetX) || !std::isfinite(v.offsetY) || !std::isfinite(v.weight) ||
            std::abs(v.offsetX) > 2 || std::abs(v.offsetY) > 2 || v.weight < 0 || v.weight > 1) {
            return false;
        }
    }
    if (m.rigid && !m.deformationKeys.empty()) {
        return false;
    }
    for (const auto& [frame, points] : m.deformationKeys) {
        if (frame >= a.frames.size() || points.size() != (m.divisions + 1) * 2) {
            return false;
        }
        for (const auto& v : points) {
            if (!std::isfinite(v.offsetX) || !std::isfinite(v.offsetY) || std::abs(v.offsetX) > 2 ||
                std::abs(v.offsetY) > 2) {
                return false;
            }
        }
    }
    return true;
}
MeshBinding sampleMesh(const MeshBinding& m, std::size_t frame) {
    MeshBinding result{m.sprite,    m.firstBone, m.secondBone, m.parent, m.first,   m.second,
                       m.divisions, m.vertical,  m.rigid,      m.split,  m.vertices};
    if (m.deformationKeys.empty()) {
        return result;
    }
    initializeMeshVertices(result);
    auto hi = m.deformationKeys.lower_bound(frame);
    auto lo = hi;
    if (hi == m.deformationKeys.end()) {
        lo = hi = std::prev(hi);
    } else if (hi != m.deformationKeys.begin() && hi->first != frame) {
        lo = std::prev(hi);
    }
    float t = hi == lo ? 0.0f : float(frame - lo->first) / float(hi->first - lo->first);
    t = t * t * (3 - 2 * t);
    for (std::size_t i = 0; i < result.vertices.size(); ++i) {
        result.vertices[i].offsetX = std::lerp(lo->second[i].offsetX, hi->second[i].offsetX, t);
        result.vertices[i].offsetY = std::lerp(lo->second[i].offsetY, hi->second[i].offsetY, t);
    }
    return result;
}
void initializeMeshVertices(MeshBinding& m) {
    check(m.divisions >= 2 && m.divisions <= 32, "Invalid mesh subdivision");
    if (!m.vertices.empty()) {
        return;
    }
    for (unsigned i = 0; i <= m.divisions; ++i) {
        for (unsigned j = 0; j < 2; ++j) {
            m.vertices.push_back({0, 0, float(i) / m.divisions});
        }
    }
}
MeshBinding bindMesh(const Animation& a, std::size_t frame, std::uint32_t sprite,
                     std::uint32_t first, std::uint32_t second, bool vertical,
                     std::uint32_t divisions) {
    return bindMesh(a, a.frames.at(frame), sprite, first, second, vertical, divisions);
}
MeshBinding bindMesh(const Animation& a, const Frame& f, std::uint32_t sprite, std::uint32_t first,
                     std::uint32_t second, bool vertical, std::uint32_t divisions) {
    const auto& s = a.sprites.at(sprite);
    MeshBinding m;
    m.sprite = s.name;
    m.firstBone = a.bones.at(first).name;
    m.secondBone = a.bones.at(second).name;
    m.parent = s.bone == noBone ? "" : a.bones.at(s.bone).name;
    m.vertical = vertical;
    m.divisions = divisions;
    auto parent = world(a, f, s.bone);
    m.first = packMat(mul(inverseMat(world(a, f, first)), parent));
    m.second = packMat(mul(inverseMat(world(a, f, second)), parent));
    initializeMeshVertices(m);
    check(validMesh(a, m), "Mesh requires uniquely named sprite and two distinct bones.");
    return m;
}
MeshBinding bindRigid(const Animation& a, const Frame& frame, std::uint32_t sprite,
                      std::uint32_t first, std::uint32_t second, bool vertical,
                      float overrideSplit) {
    auto m = bindMesh(a, frame, sprite, first, second, vertical, 2);
    const auto& s = a.sprites.at(sprite);
    auto entry = std::find_if(frame.sprites.begin(), frame.sprites.end(),
                              [&](const auto& p) { return p.sprite == sprite; });
    check(entry != frame.sprites.end(), "Select a visible sprite at its rest pose");
    auto inverse = inverseMat(mul(world(a, frame, s.bone), local(entry->pose)));
    auto joint = world(a, frame, second);
    double x = inverse.a * joint.x + inverse.c * joint.y + inverse.x + s.pivotX;
    double y = inverse.b * joint.x + inverse.d * joint.y + inverse.y + s.pivotY;
    m.rigid = true;
    m.split =
        overrideSplit >= 0
            ? overrideSplit
            : std::clamp(float(vertical ? y / s.crop.height : x / s.crop.width), 0.01f, 0.99f);
    check(validMesh(a, m), "Invalid rigid split");
    return m;
}
std::vector<MeshPoint> meshVertices(const Animation& a, const Frame& f, const SpritePose& pose,
                                    const MeshBinding& m) {
    check(validMesh(a, m), "Invalid mesh");
    const auto& s = a.sprites.at(pose.sprite);
    auto p = local(pose.pose);
    auto t1 = mul(mul(world(a, f, nameIndex(a.bones, m.firstBone)), unpackMat(m.first)), p);
    auto t2 = mul(mul(world(a, f, nameIndex(a.bones, m.secondBone)), unpackMat(m.second)), p);
    std::vector<MeshPoint> out;
    if (m.rigid) {
        // Separate quads, including independent vertices along the same UV seam.
        for (unsigned part = 0; part < 2; ++part) {
            const auto& t = part ? t2 : t1;
            for (unsigned row = 0; row < 2; ++row) {
                for (unsigned j = 0; j < 2; ++j) {
                    float along = part ? (row ? 1 : m.split) : (row ? m.split : 0);
                    float u = m.vertical ? float(j) : along, v = m.vertical ? along : float(j);
                    double x = u * s.crop.width - s.pivotX, y = v * s.crop.height - s.pivotY;
                    out.push_back(
                        {float(t.a * x + t.c * y + t.x), float(t.b * x + t.d * y + t.y), u, v});
                }
            }
        }
        return out;
    }
    out.reserve((m.divisions + 1) * 2);
    for (unsigned i = 0; i <= m.divisions; ++i) {
        for (unsigned j = 0; j < 2; ++j) {
            float w = float(i) / m.divisions, u = m.vertical ? float(j) : w,
                  v = m.vertical ? w : float(j);
            auto vertex = m.vertices.empty() ? MeshVertex{0, 0, w} : m.vertices[i * 2 + j];
            w = vertex.weight;
            double x = (u + vertex.offsetX) * s.crop.width - s.pivotX,
                   y = (v + vertex.offsetY) * s.crop.height - s.pivotY;
            out.push_back({float(std::lerp(t1.a * x + t1.c * y + t1.x, t2.a * x + t2.c * y + t2.x,
                                           double(w))),
                           float(std::lerp(t1.b * x + t1.d * y + t1.y, t2.b * x + t2.d * y + t2.y,
                                           double(w))),
                           u, v});
        }
    }
    return out;
}
void moveMeshVertex(const Animation& a, const Frame& f, const SpritePose& pose, MeshBinding& m,
                    std::size_t vertex, float x, float y) {
    check(!m.rigid && validMesh(a, m) && vertex < (m.divisions + 1) * 2 && std::isfinite(x) &&
              std::isfinite(y),
          "Invalid mesh vertex");
    initializeMeshVertices(m);
    auto& v = m.vertices[vertex];
    const auto& s = a.sprites.at(pose.sprite);
    auto localPose = local(pose.pose);
    auto t1 = mul(mul(world(a, f, nameIndex(a.bones, m.firstBone)), unpackMat(m.first)), localPose);
    auto t2 =
        mul(mul(world(a, f, nameIndex(a.bones, m.secondBone)), unpackMat(m.second)), localPose);
    auto blend = [&](double a, double b) { return std::lerp(a, b, double(v.weight)); };
    auto t = inverseMat({blend(t1.a, t2.a), blend(t1.b, t2.b), blend(t1.c, t2.c), blend(t1.d, t2.d),
                         blend(t1.x, t2.x), blend(t1.y, t2.y)});
    double along = double(vertex / 2) / m.divisions, across = double(vertex % 2),
           u = m.vertical ? across : along, uv = m.vertical ? along : across;
    v.offsetX =
        std::clamp(float((t.a * x + t.c * y + t.x + s.pivotX) / s.crop.width - u), -2.0f, 2.0f);
    v.offsetY =
        std::clamp(float((t.b * x + t.d * y + t.y + s.pivotY) / s.crop.height - uv), -2.0f, 2.0f);
}
bool validFollow(const Animation& a, const FollowBinding& f) {
    auto sprite = nameIndex(a.sprites, f.sprite), bone = nameIndex(a.bones, f.bone);
    return sprite != noBone && bone != noBone && a.sprites[sprite].bone == noBone &&
           std::isfinite(f.referenceX) && std::isfinite(f.referenceY) &&
           std::abs(f.referenceX) <= 1e6f && std::abs(f.referenceY) <= 1e6f;
}
FollowBinding bindFollow(const Animation& a, const Frame& frame, std::uint32_t sprite,
                         std::uint32_t bone, bool horizontalOnly) {
    check(sprite < a.sprites.size() && bone < a.bones.size(), "Select a sprite and a body bone");
    auto m = world(a, frame, bone);
    FollowBinding result{a.sprites[sprite].name, a.bones[bone].name, float(m.x), float(m.y),
                         horizontalOnly};
    check(validFollow(a, result), "Follow requires an unbound sprite and uniquely named bone");
    return result;
}
void applyFollows(const Animation& a, Frame& frame, const std::vector<FollowBinding>& follows) {
    for (const auto& f : follows) {
        if (!validFollow(a, f)) {
            continue;
        }
        auto sprite = nameIndex(a.sprites, f.sprite), bone = nameIndex(a.bones, f.bone);
        auto it = std::find_if(frame.sprites.begin(), frame.sprites.end(),
                               [&](const auto& x) { return x.sprite == sprite; });
        if (it == frame.sprites.end()) {
            continue;
        }
        auto m = world(a, frame, bone);
        it->pose.x += float(m.x - f.referenceX);
        if (!f.horizontalOnly) {
            it->pose.y += float(m.y - f.referenceY);
        }
    }
}
void bakeFollows(Animation& a, const std::vector<FollowBinding>& follows) {
    if (follows.empty()) {
        return;
    }
    // Rebuild base keys first so re-exporting a loaded file never doubles the offset.
    for (const auto& f : follows) {
        auto id = nameIndex(a.sprites, f.sprite);
        if (id != noBone && id < a.spriteKeys.size() && !a.spriteKeys[id].empty()) {
            bakeTrack(a, {false, id}, a.spriteKeys[id]);
        }
    }
    for (auto& frame : a.frames) {
        applyFollows(a, frame, follows);
    }
}
void pruneMeshes(Clip& clip) {
    trimFX(clip.animation);
    pruneSmart(clip);
    std::erase_if(clip.springs,
                  [&](const auto& spring) { return !validSpring(clip.animation, spring); });
    std::erase_if(clip.meshes, [&](const auto& m) { return !validMesh(clip.animation, m); });
    std::erase_if(clip.follows, [&](const auto& f) {
        return !validFollow(clip.animation, f) ||
               std::any_of(clip.meshes.begin(), clip.meshes.end(),
                           [&](const auto& m) { return m.sprite == f.sprite; });
    });
}
void mirrorClip(Clip& clip) {
    auto& a = clip.animation;
    ensureTracks(a);
    const bool hadSmart = !clip.smart.empty(), hadIK = !clip.ik.empty();
    if (hadSmart) {
        bakeSmart(clip);
    }
    if (hadSmart || hadIK) {
        bakeIKAndSquash(a, clip.ik, clip.smart, clip.follows);
    }
    if (hadSmart) {
        for (std::uint32_t i = 0; i < a.sprites.size(); ++i) {
            a.spriteKeys[i] = captureTrack(a, {false, i});
        }
    }
    if (hadSmart || hadIK) {
        for (std::uint32_t i = 0; i < a.bones.size(); ++i) {
            a.boneKeys[i] = captureTrack(a, {true, i});
        }
    }
    clip.smart.clear();
    clip.ik.clear();
    auto reflect = [&](KeyTrack& keys) {
        for (auto& [frame, p] : keys) {
            if (p) {
                p->x = a.width - p->x;
                p->rotation = -p->rotation;
                p->scaleX = -p->scaleX;
            }
        }
    };
    for (std::uint32_t i = 0; i < a.bones.size(); ++i) {
        if (a.bones[i].parent == noBone) {
            reflect(a.boneKeys[i]);
            bakeTrack(a, {true, i}, a.boneKeys[i]);
        }
    }
    for (std::uint32_t i = 0; i < a.sprites.size(); ++i) {
        if (a.sprites[i].bone == noBone) {
            reflect(a.spriteKeys[i]);
            bakeTrack(a, {false, i}, a.spriteKeys[i]);
        }
    }
    // Mesh matrices are relative to the original bind-space; root reflection works for
    // bound sprites, but unparented meshes need a fresh bind.
    std::erase_if(clip.meshes, [](const auto& m) { return m.parent.empty(); });
    for (auto& f : clip.follows) {
        f.referenceX = a.width - f.referenceX;
    }
}
Clip retargetClip(const Clip& source, const Clip& target) {
    Clip result = target;
    auto& dst = result.animation;
    auto sourceCopy = source;
    bakeSmart(sourceCopy);
    auto src = std::move(sourceCopy.animation);
    ensureTracks(src);
    if (!source.smart.empty()) {
        for (std::uint32_t i = 0; i < src.bones.size(); ++i) {
            src.boneKeys[i] = captureTrack(src, {true, i});
        }
        for (std::uint32_t i = 0; i < src.sprites.size(); ++i) {
            src.spriteKeys[i] = captureTrack(src, {false, i});
        }
    }
    result.smart.clear();
    ensureTracks(dst);
    check(!src.bones.empty() && !dst.bones.empty(), "Retargeting requires skeletons.");
    check(std::uint64_t(src.frames.size()) *
                  (4 + 24 * dst.bones.size() + 28 * dst.sprites.size()) <=
              maxPayload / 2,
          "Retargeted timeline too large");
    const bool hadSquash = std::any_of(source.smart.begin(), source.smart.end(), isGlobalSquash);
    if (!source.ik.empty() || hadSquash) {
        bakeIKAndSquash(src, source.ik, source.smart, source.follows);
        for (std::uint32_t i = 0; i < src.bones.size(); ++i) {
            src.boneKeys[i] = captureTrack(src, {true, i});
        }
    }
    if (hadSquash) {
        for (std::uint32_t i = 0; i < src.sprites.size(); ++i) {
            src.spriteKeys[i] = captureTrack(src, {false, i});
        }
    }
    auto old = dst;
    dst.frames.assign(src.frames.size(), old.frames.front());
    dst.tints = src.tints;
    dst.emitters = src.emitters;
    trimFX(dst);
    for (auto& mesh : result.meshes) {
        mesh.deformationKeys.erase(mesh.deformationKeys.lower_bound(dst.frames.size()),
                                   mesh.deformationKeys.end());
    }
    dst.fps = src.fps;
    dst.loop = src.loop;
    result.bpm = source.bpm;
    result.ik.clear();
    auto fit = [&](KeyTrack keys) {
        for (auto it = keys.lower_bound(dst.frames.size()); it != keys.end();) {
            it = keys.erase(it);
        }
        keys.curves.erase(keys.curves.lower_bound(dst.frames.size()), keys.curves.end());
        return keys;
    };
    unsigned matched = 0;
    for (std::uint32_t i = 0; i < dst.bones.size(); ++i) {
        auto j = nameIndex(src.bones, dst.bones[i].name);
        if (j != noBone) {
            auto dp = dst.bones[i].parent, sp = src.bones[j].parent;
            if ((dp == noBone) != (sp == noBone) ||
                (dp != noBone && dst.bones[dp].name != src.bones[sp].name)) {
                j = noBone;
            }
        }
        if (j == noBone) {
            dst.boneKeys[i] = {{0, old.frames.front().bones[i]}};
        } else {
            ++matched;
            auto keys = src.boneKeys[j];
            auto a = src.frames.front().bones[j], b = old.frames.front().bones[i];
            double l = std::hypot(a.x, a.y), ratio = l > 1e-5 ? std::hypot(b.x, b.y) / l : 1;
            if (dst.bones[i].parent == noBone) {
                ratio = double(dst.width) / src.width;
            }
            for (auto& [frame, p] : keys) {
                if (p) {
                    p->x = b.x + float((p->x - a.x) * ratio);
                    p->y = b.y + float((p->y - a.y) * ratio);
                    p->rotation = b.rotation + (p->rotation - a.rotation);
                    p->scaleX = b.scaleX * (std::abs(a.scaleX) > 1e-5f ? p->scaleX / a.scaleX : 1);
                    p->scaleY = b.scaleY * (std::abs(a.scaleY) > 1e-5f ? p->scaleY / a.scaleY : 1);
                }
            }
            dst.boneKeys[i] = std::move(keys);
        }
        bakeTrack(dst, {true, i}, dst.boneKeys[i]);
    }
    check(matched > 0, "No compatible named bones.");
    for (std::uint32_t i = 0; i < dst.sprites.size(); ++i) {
        dst.spriteKeys[i] = {{0, poseAt(old, {false, i}, 0)}};
        bakeTrack(dst, {false, i}, dst.spriteKeys[i]);
    }
    // Preserve target's artwork/skin and mesh bindings; only skeletal animation is transferred.
    return result;
}
Waveform readWaveform(const std::filesystem::path& path, const std::filesystem::path& pcm16Output) {
    auto b = readFile(path, 128 * 1024 * 1024);
    check(b.size() >= 12 && le(b, 0, 4) == 0x46464952 && le(b, 8, 4) == 0x45564157,
          "Expected RIFF WAV");
    unsigned channels = 0, rate = 0, bits = 0, align = 0, format = 0;
    std::span<const std::uint8_t> pcm;
    for (std::size_t pos = 12; pos + 8 <= b.size();) {
        auto id = le(b, pos, 4), n = le(b, pos + 4, 4);
        pos += 8;
        check(n <= b.size() - pos, "Truncated WAV chunk");
        if (id == 0x20746d66 && n >= 16) {
            format = le(b, pos, 2);
            channels = le(b, pos + 2, 2);
            rate = le(b, pos + 4, 4);
            align = le(b, pos + 12, 2);
            bits = le(b, pos + 14, 2);
            // WAVE_FORMAT_EXTENSIBLE: accept the standard PCM and IEEE_FLOAT GUIDs.
            if (format == 0xfffe && n >= 40 && le(b, pos + 16, 2) >= 22 &&
                le(b, pos + 28, 4) == 0x00100000 && le(b, pos + 32, 4) == 0xaa000080 &&
                le(b, pos + 36, 4) == 0x719b3800) {
                format = le(b, pos + 24, 4);
            }
        } else if (id == 0x61746164) {
            pcm = std::span<const std::uint8_t>(b).subspan(pos, n);
        }
        pos += n + (n & 1);
    }
    const bool floating = format == 3;
    check((format == 1 || floating) && channels >= 1 && channels <= 8 && rate >= 1000 &&
              rate <= 384000 &&
              (floating ? bits == 32 : (bits == 8 || bits == 16 || bits == 24 || bits == 32)) &&
              align == channels * (bits / 8) && pcm.size() >= align && pcm.size() % align == 0,
          "Use an uncompressed integer PCM or 32-bit float WAV");
    auto frames = pcm.size() / align;
    // Normalize WAVs to a conventional PCM16 stream for the Windows MCI player.
    // The original asset is never modified; callers own the temporary output.
    std::ofstream output;
    auto writeLE = [&](std::uint32_t value, unsigned count) {
        for (unsigned i = 0; i < count; ++i) {
            output.put(static_cast<char>((value >> (8 * i)) & 255));
        }
    };
    if (!pcm16Output.empty()) {
        const auto size = std::uint64_t(frames) * channels * 2;
        check(size <= 128u * 1024u * 1024u - 44u, "Decoded WAV exceeds 128 MiB");
        output.open(pcm16Output, std::ios::binary | std::ios::trunc);
        check(bool(output), "Could not create playback WAV");
        output.write("RIFF", 4);
        writeLE(static_cast<std::uint32_t>(36 + size), 4);
        output.write("WAVEfmt ", 8);
        writeLE(16, 4);
        writeLE(1, 2);
        writeLE(channels, 2);
        writeLE(rate, 4);
        writeLE(rate * channels * 2, 4);
        writeLE(channels * 2, 2);
        writeLE(16, 2);
        output.write("data", 4);
        writeLE(static_cast<std::uint32_t>(size), 4);
    }
    Waveform wave;
    wave.duration = double(frames) / rate;
    auto bins = std::min<std::size_t>(2048, frames);
    wave.peaks.resize(bins);
    for (std::size_t i = 0; i < frames; ++i) {
        float peak = 0;
        for (unsigned ch = 0; ch < channels; ++ch) {
            auto v = le(pcm, i * align + ch * (bits / 8), bits / 8);
            double value;
            if (floating) {
                value = std::bit_cast<float>(v);
                if (!std::isfinite(value)) {
                    value = 0;
                }
                value = std::clamp(value, -1.0, 1.0);
            } else if (bits == 8) {
                value = (double(v) - 128) / 128;
            } else {
                auto sign = std::uint64_t(1) << (bits - 1);
                auto signedV = (v & sign) ? double(v) - double(sign * 2) : double(v);
                value = signedV / double(sign);
            }
            if (output.is_open()) {
                const auto sample = std::clamp(std::lround(value * 32768.0), -32768L, 32767L);
                writeLE(static_cast<std::uint16_t>(sample), 2);
            }
            peak = std::max(peak, static_cast<float>(std::abs(value)));
        }
        auto index = std::min(bins - 1, i * bins / frames);
        wave.peaks[index] = std::max(wave.peaks[index], peak);
    }
    if (output.is_open()) {
        output.close();
        check(bool(output), "Could not write playback WAV");
    }
    return wave;
}
} // namespace mag
