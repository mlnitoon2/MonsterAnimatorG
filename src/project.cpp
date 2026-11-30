#include "mag/project.hpp"
#include "mag/editor.hpp"
#include <zlib.h>
#include <algorithm>
#include <bit>
#include <chrono>
#include <cmath>
#include <fstream>
#include <stdexcept>
#include <utility>

namespace mag {
namespace {
using Bytes = std::vector<std::uint8_t>;
constexpr std::uint32_t magic = 0x3747414d, maxProject = 256 * 1024 * 1024, maxClips = 128;
void check(bool ok, const char* message = "Invalid or oversized MAG7 project") {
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
// MAG7 stores each distinct serialized rig once. Clip bodies contain the MAG4
// 48-byte header and frames/metadata, but omit the atlas, bone and sprite definitions.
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
Parts splitAnimation(const Animation& a, bool fast) {
    auto encoded = encode(a, fast);
    Writer block;
    block.u32(le(encoded, 8, 4));
    block.data.insert(block.data.end(), encoded.begin() + 16, encoded.end());
    auto raw = decompressBlock(block.data);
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
    auto packed = compressBlock(raw, true);
    Writer out;
    out.u32(0x3447414d);
    out.u32(4);
    out.u32(static_cast<std::uint32_t>(raw.size()));
    out.u32(static_cast<std::uint32_t>(packed.size() - 4));
    out.data.insert(out.data.end(), packed.begin() + 4, packed.end());
    return decode(out.data);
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
std::vector<std::uint8_t> encodeProject(const Project& p, bool fast) {
    check(!p.clips.empty() && p.clips.size() <= maxClips && p.active < p.clips.size());
    Writer w;
    w.u32(magic);
    w.u32(7);
    w.u32(p.active);
    w.u32(static_cast<std::uint32_t>(p.clips.size()));
    std::vector<Bytes> rigs, bodies;
    std::vector<std::uint32_t> rigIndices;
    std::uint64_t rawTotal = 0;
    for (const auto& c : p.clips) {
        auto parts = splitAnimation(c.animation, fast);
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
        w.u32(c.sharedRig ? 1 : 0);
        check(c.ik.size() <= c.animation.bones.size());
        w.u32(static_cast<std::uint32_t>(c.ik.size()));
        for (const auto& [tip, keys] : c.ik) {
            check(tip < c.animation.bones.size() && c.animation.bones[tip].parent != noBone &&
                  c.animation.bones[c.animation.bones[tip].parent].parent != noBone &&
                  !keys.empty() && keys.size() <= c.animation.frames.size());
            w.u32(tip);
            w.u32(static_cast<std::uint32_t>(keys.size()));
            for (const auto& [frame, pose] : keys) {
                check(frame < c.animation.frames.size());
                w.u32(static_cast<std::uint32_t>(frame));
                w.u32(pose ? 1 : 0);
                if (pose) {
                    check(std::isfinite(pose->x) && std::isfinite(pose->y) &&
                          std::abs(pose->x) <= 1000000 && std::abs(pose->y) <= 1000000);
                    w.u32(std::bit_cast<std::uint32_t>(pose->x));
                    w.u32(std::bit_cast<std::uint32_t>(pose->y));
                    w.u32(pose->opacity > 0.5f ? 1 : 0);
                }
                auto curve = keys.curve(frame);
                check(static_cast<unsigned>(curve.ease) <= 12 &&
                      static_cast<unsigned>(curve.direction) <= 3 && curve.x1 >= 0 &&
                      curve.x1 <= 1 && curve.x2 >= 0 && curve.x2 <= 1 && std::isfinite(curve.y1) &&
                      std::isfinite(curve.y2) && std::abs(curve.y1) <= 10 &&
                      std::abs(curve.y2) <= 10);
                w.u32(static_cast<std::uint32_t>(curve.ease));
                w.u32(static_cast<std::uint32_t>(curve.direction));
                for (float v : {curve.x1, curve.y1, curve.x2, curve.y2}) {
                    w.u32(std::bit_cast<std::uint32_t>(v));
                }
            }
        }
    }
    return std::move(w.data);
}
Project decodeProject(std::span<const std::uint8_t> b, std::string legacyName) {
    check(b.size() >= 4 && b.size() <= maxProject);
    Reader r{b};
    const auto signature = r.u32();
    if (signature != magic && signature != 0x3547414d && signature != 0x3647414d) {
        return {{{validName(legacyName) ? legacyName : "idle", decode(b)}}, 0};
    }
    const auto version = r.u32();
    check((signature == magic && version == 7) || (signature == 0x3647414d && version == 6) ||
          (signature == 0x3547414d && version == 5));
    Project p;
    p.active = r.u32();
    auto count = r.u32();
    check(count > 0 && count <= maxClips && p.active < count);
    std::vector<Bytes> rigs;
    if (version == 7) {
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
        if (version == 5) {
            (void)r.str(); // Legacy audio path intentionally discarded.
        }
        check(validName(name) && uniqueClipName(p, name) == name && std::isfinite(bpm) &&
              bpm >= 20 && bpm <= 400);
        Animation animation;
        if (version == 7) {
            auto rig = r.u32();
            check(rig < rigs.size());
            auto block = r.blob(maxPayload + 1024 * 1024);
            check(block.size() >= 4);
            rawTotal += rigs[rig].size() + le(block, 0, 4);
            check(rawTotal <= maxProject);
            auto body = decompressBlock(block);
            animation = joinAnimation(rigs[rig], body);
        } else {
            auto bytes = r.blob(maxPayload + 1024 * 1024);
            check(bytes.size() >= 16);
            rawTotal += le(bytes, 8, 4);
            check(rawTotal <= maxProject);
            animation = decode(bytes);
        }
        Clip clip{std::move(name), std::move(animation), bpm};
        if (version >= 6) {
            auto shared = r.u32();
            check(shared <= 1);
            clip.sharedRig = shared != 0;
            auto count = r.u32();
            check(count <= clip.animation.bones.size());
            for (unsigned j = 0; j < count; ++j) {
                auto tip = r.u32(), n = r.u32();
                check(tip < clip.animation.bones.size() && !clip.ik.contains(tip) && n > 0 &&
                      n <= clip.animation.frames.size());
                KeyTrack keys;
                for (unsigned k = 0; k < n; ++k) {
                    auto frame = r.u32(), visible = r.u32();
                    check(frame < clip.animation.frames.size() && visible <= 1 &&
                          (keys.empty() || frame > keys.rbegin()->first));
                    if (visible) {
                        Pose target;
                        target.x = std::bit_cast<float>(r.u32());
                        target.y = std::bit_cast<float>(r.u32());
                        auto flip = r.u32();
                        check(flip <= 1);
                        target.opacity = float(flip);
                        keys[frame] = target;
                    } else {
                        keys[frame] = std::nullopt;
                    }
                    Curve curve;
                    curve.ease = static_cast<Ease>(r.u32());
                    curve.direction = static_cast<Direction>(r.u32());
                    curve.x1 = std::bit_cast<float>(r.u32());
                    curve.y1 = std::bit_cast<float>(r.u32());
                    curve.x2 = std::bit_cast<float>(r.u32());
                    curve.y2 = std::bit_cast<float>(r.u32());
                    keys.curves[frame] = curve;
                }
                clip.ik.emplace(tip, std::move(keys));
            }
        }
        p.clips.push_back(std::move(clip));
    }
    check(r.pos == b.size());
    if (version >= 6) {
        (void)encodeProject(p, true); // Validate editor metadata as well.
    }
    return p;
}
Project importProject(const std::filesystem::path& path) {
    auto name = path.stem().u8string();
    return decodeProject(readFile(path, maxProject), std::string(name.begin(), name.end()));
}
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
        bakeIK(clip.animation, clip.ik);
    }
    auto b = encodeProject(copy);
    std::ofstream f(path, std::ios::binary | std::ios::trunc);
    f.write(reinterpret_cast<const char*>(b.data()), static_cast<std::streamsize>(b.size()));
    f.close();
    check(bool(f), "Could not write combined BIN");
}
static IKResult solveFrame(const Animation& a, const Frame& f, std::uint32_t tip, float targetX,
                           float targetY, bool reverse) {
    check(std::isfinite(targetX) && std::isfinite(targetY), "Invalid IK target");
    auto mid = a.bones.at(tip).parent;
    check(mid != noBone, "Select an end joint with two ancestors");
    auto root = a.bones.at(mid).parent;
    check(root != noBone, "Select an end joint with two ancestors");
    auto p = f.bones.at(root), q = f.bones.at(mid), e = f.bones.at(tip);
    check(p.scaleX > 0.00001f && std::abs(p.scaleX - p.scaleY) < 0.00001f,
          "IK requires uniform positive upper-bone scale");
    auto m = world(a, f, a.bones[root].parent);
    auto det = m.a * m.d - m.b * m.c;
    check(std::abs(det) > 1e-10, "IK parent transform is singular");
    double wx = targetX - m.x, wy = targetY - m.y;
    double x = (m.d * wx - m.c * wy) / det - p.x, y = (-m.b * wx + m.a * wy) / det - p.y;
    double ax = q.x * p.scaleX, ay = q.y * p.scaleX, bx = e.x * q.scaleX * p.scaleX,
           by = e.y * q.scaleY * p.scaleX;
    double l1 = std::hypot(ax, ay), l2 = std::hypot(bx, by);
    check(l1 > 1e-5 && l2 > 1e-5, "IK bones must have nonzero lengths");
    double distance = std::hypot(x, y);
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
Frame constrainedFrame(const Animation& a, std::size_t frame,
                       const std::map<std::uint32_t, KeyTrack>& ik) {
    auto f = a.frames.at(frame);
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
            const auto t = easeValue(keys.curve(prev->first),
                                     float(frame - prev->first) / float(next->first - prev->first));
            p.x = std::lerp(p.x, next->second->x, t);
            p.y = std::lerp(p.y, next->second->y, t);
        }
        auto solution = solveFrame(a, f, tip, p.x, p.y, p.opacity > 0.5f);
        auto mid = a.bones.at(tip).parent, root = a.bones.at(mid).parent;
        f.bones[root] = solution.root;
        f.bones[mid] = solution.middle;
    }
    return f;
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
    if (!src.sharedRig) {
        return;
    }
    const auto& rig = src.animation;
    // Linked clips retain independent animation. Match by stable name, falling back to
    // same index only for a rename when topology/counts agree.
    for (std::size_t index = 0; index < p.clips.size(); ++index) {
        if (index == source || !p.clips[index].sharedRig) {
            continue;
        }
        auto& clip = p.clips[index];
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
}
} // namespace
void deleteSprite(Clip& clip, std::uint32_t sprite) {
    auto& a = clip.animation;
    check(sprite < a.sprites.size(), "Invalid sprite");
    ensureTracks(a);
    a.sprites.erase(a.sprites.begin() + sprite);
    a.spriteKeys.erase(a.spriteKeys.begin() + sprite);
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
    for (std::size_t i = a.sprites.size(); i > 0; --i) {
        auto parent = a.sprites[i - 1].bone;
        if (parent != noBone && removed[parent]) {
            deleteSprite(clip, static_cast<std::uint32_t>(i - 1));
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
Waveform readWaveform(const std::filesystem::path& path) {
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
        } else if (id == 0x61746164) {
            pcm = std::span<const std::uint8_t>(b).subspan(pos, n);
        }
        pos += n + (n & 1);
    }
    check(format == 1 && channels >= 1 && channels <= 8 && rate >= 1000 && rate <= 384000 &&
              (bits == 8 || bits == 16 || bits == 24 || bits == 32) &&
              align == channels * (bits / 8) && pcm.size() >= align,
          "Use an uncompressed PCM WAV (8/16/24/32-bit)");
    auto frames = pcm.size() / align;
    Waveform wave;
    wave.duration = double(frames) / rate;
    auto bins = std::min<std::size_t>(2048, frames);
    wave.peaks.resize(bins);
    for (std::size_t i = 0; i < frames; ++i) {
        float peak = 0;
        for (unsigned ch = 0; ch < channels; ++ch) {
            auto v = le(pcm, i * align + ch * (bits / 8), bits / 8);
            double value;
            if (bits == 8) {
                value = (double(v) - 128) / 128;
            } else {
                auto sign = std::uint64_t(1) << (bits - 1);
                auto signedV = (v & sign) ? double(v) - double(sign * 2) : double(v);
                value = signedV / double(sign);
            }
            peak = std::max(peak, static_cast<float>(std::abs(value)));
        }
        auto index = std::min(bins - 1, i * bins / frames);
        wave.peaks[index] = std::max(wave.peaks[index], peak);
    }
    return wave;
}
} // namespace mag
