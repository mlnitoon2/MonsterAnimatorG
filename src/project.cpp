#include "mag/project.hpp"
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
constexpr std::uint32_t magic = 0x3547414d, maxProject = 256 * 1024 * 1024, maxClips = 128;
void check(bool ok, const char* message = "Invalid or oversized MAG5 project") {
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
std::vector<std::uint8_t> encodeProject(const Project& p) {
    check(!p.clips.empty() && p.clips.size() <= maxClips && p.active < p.clips.size());
    Writer w;
    w.u32(magic);
    w.u32(5);
    w.u32(p.active);
    w.u32(static_cast<std::uint32_t>(p.clips.size()));
    std::vector<std::string> names;
    std::uint64_t rawTotal = 0;
    for (const auto& c : p.clips) {
        check(validName(c.name) && std::find(names.begin(), names.end(), c.name) == names.end());
        names.push_back(c.name);
        check(std::isfinite(c.bpm) && c.bpm >= 20 && c.bpm <= 400);
        check(c.audioPath.empty() || validAssetPath(c.audioPath));
        w.str(c.name);
        w.u32(std::bit_cast<std::uint32_t>(c.bpm));
        w.str(c.audioPath);
        auto b = encode(c.animation);
        rawTotal += le(b, 8, 4);
        check(rawTotal <= maxProject);
        w.blob(b);
    }
    return std::move(w.data);
}
Project decodeProject(std::span<const std::uint8_t> b, std::string legacyName) {
    check(b.size() >= 4 && b.size() <= maxProject);
    Reader r{b};
    if (r.u32() != magic) {
        return {{{validName(legacyName) ? legacyName : "idle", decode(b)}}, 0};
    }
    check(r.u32() == 5);
    Project p;
    p.active = r.u32();
    auto count = r.u32();
    check(count > 0 && count <= maxClips && p.active < count);
    std::uint64_t rawTotal = 0;
    for (unsigned i = 0; i < count; ++i) {
        auto name = r.str();
        float bpm = std::bit_cast<float>(r.u32());
        auto audio = r.str();
        check(validName(name) && uniqueClipName(p, name) == name && std::isfinite(bpm) &&
              bpm >= 20 && bpm <= 400);
        check(audio.empty() || validAssetPath(audio));
        auto bytes = r.blob(maxPayload + 1024 * 1024);
        check(bytes.size() >= 16);
        rawTotal += le(bytes, 8, 4);
        check(rawTotal <= maxProject);
        p.clips.push_back({std::move(name), decode(bytes), bpm, std::move(audio)});
    }
    check(r.pos == b.size());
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
    auto b = encodeProject(copy);
    std::ofstream f(path, std::ios::binary | std::ios::trunc);
    f.write(reinterpret_cast<const char*>(b.data()), static_cast<std::streamsize>(b.size()));
    f.close();
    check(bool(f), "Could not write combined BIN");
}
IKResult solveIK(const Animation& a, std::size_t frame, std::uint32_t tip, float targetX,
                 float targetY, bool reverse) {
    check(std::isfinite(targetX) && std::isfinite(targetY), "Invalid IK target");
    auto mid = a.bones.at(tip).parent;
    check(mid != noBone, "Select an end joint with two ancestors");
    auto root = a.bones.at(mid).parent;
    check(root != noBone, "Select an end joint with two ancestors");
    auto& f = a.frames.at(frame);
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
